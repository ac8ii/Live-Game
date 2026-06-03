#include "context/game_context_orchestrator.h"

#include <algorithm>
#include <limits>
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFileInfo>
#include <QMetaObject>
#include <QRegularExpression>
#include <QSet>
#include <QStringList>
#include <QVector>
#include <QtGlobal>

#include "core/logging.h"
#include "core/utility.h"

namespace
{

const QString kGameContextCategory = QStringLiteral("GameContext");
const QRegularExpression kLatinTokenPattern(QStringLiteral("\\b[A-Za-z][A-Za-z0-9_+-]{2,}\\b"));
constexpr qint64 kAiGameResultTtlMs = 20LL * 60LL * 1000LL;
constexpr qint64 kAiHintResultTtlMs = 30LL * 60LL * 1000LL;
constexpr qint64 kHeldContextGraceMs = 12LL * 1000LL;
constexpr qint64 kWeakContradictionGraceMs = 4LL * 1000LL;
constexpr qint64 kLocalDetectionStableMs = 750;
constexpr double kMinimumHeldContextConfidence = 0.52;
constexpr int kMaxAiGameResults = 24;
constexpr int kMaxAiHintResults = 64;
const QSet<QString> kCommonEnglishTokens{
    QStringLiteral("about"),
    QStringLiteral("after"),
    QStringLiteral("again"),
    QStringLiteral("before"),
    QStringLiteral("could"),
    QStringLiteral("from"),
    QStringLiteral("have"),
    QStringLiteral("into"),
    QStringLiteral("just"),
    QStringLiteral("know"),
    QStringLiteral("like"),
    QStringLiteral("more"),
    QStringLiteral("need"),
    QStringLiteral("that"),
    QStringLiteral("their"),
    QStringLiteral("there"),
    QStringLiteral("these"),
    QStringLiteral("this"),
    QStringLiteral("those"),
    QStringLiteral("what"),
    QStringLiteral("when"),
    QStringLiteral("where"),
    QStringLiteral("with"),
    QStringLiteral("your")
};

QStringList uniqueSortedTerms(QStringList terms)
{
    for (QString &term : terms)
    {
        term = term.trimmed();
    }

    terms.removeAll(QString());
    terms.removeDuplicates();
    terms.sort(Qt::CaseInsensitive);
    return terms;
}

int contextualTermMatchIndex(const QString &sourceText,
                             const QString &candidateText,
                             const QString &term)
{
    const QString trimmedTerm = term.trimmed();
    if (trimmedTerm.isEmpty())
    {
        return -1;
    }

    const int sourceIndex = sourceText.indexOf(trimmedTerm, 0, Qt::CaseInsensitive);
    if (sourceIndex >= 0)
    {
        return sourceIndex;
    }

    const QString normalizedTerm = Utility::normalizeComparableText(trimmedTerm);
    if (!normalizedTerm.isEmpty())
    {
        const QString normalizedSource = QStringLiteral(" %1 ").arg(Utility::normalizeComparableText(sourceText));
        if (normalizedSource.contains(QStringLiteral(" %1 ").arg(normalizedTerm)))
        {
            return sourceText.size() + 1000;
        }
    }

    const int candidateIndex = candidateText.indexOf(trimmedTerm, 0, Qt::CaseInsensitive);
    if (candidateIndex >= 0)
    {
        return sourceText.size() + 2000 + candidateIndex;
    }

    if (!normalizedTerm.isEmpty())
    {
        const QString normalizedCandidate = QStringLiteral(" %1 ").arg(Utility::normalizeComparableText(candidateText));
        if (normalizedCandidate.contains(QStringLiteral(" %1 ").arg(normalizedTerm)))
        {
            return sourceText.size() + candidateText.size() + 3000;
        }
    }

    return -1;
}

QStringList relevantContextTermsForHint(const QString &sourceText,
                                        const QString &candidateText,
                                        const QStringList &terms,
                                        const int maxTerms = 8)
{
    struct MatchedTerm
    {
        int index = -1;
        QString term;
    };

    QVector<MatchedTerm> matchedTerms;
    for (const QString &term : uniqueSortedTerms(terms))
    {
        const int matchIndex = contextualTermMatchIndex(sourceText, candidateText, term);
        if (matchIndex >= 0)
        {
            matchedTerms.append(MatchedTerm{matchIndex, term});
        }
    }

    std::sort(matchedTerms.begin(), matchedTerms.end(), [](const MatchedTerm &left, const MatchedTerm &right) {
        if (left.index == right.index)
        {
            if (left.term.size() == right.term.size())
            {
                return left.term.compare(right.term, Qt::CaseInsensitive) < 0;
            }

            return left.term.size() > right.term.size();
        }

        return left.index < right.index;
    });

    QStringList relevantTerms;
    QSet<QString> seen;
    for (const MatchedTerm &matched : matchedTerms)
    {
        const QString key = matched.term.toCaseFolded();
        if (seen.contains(key))
        {
            continue;
        }

        seen.insert(key);
        relevantTerms.append(matched.term);
        if (maxTerms > 0 && relevantTerms.size() >= maxTerms)
        {
            break;
        }
    }

    return relevantTerms;
}

QString limitedJoinedTerms(QStringList terms, const int maxTerms = 8)
{
    terms = uniqueSortedTerms(terms);
    if (terms.size() > maxTerms)
    {
        terms = terms.mid(0, maxTerms);
    }

    return terms.join(QStringLiteral(", "));
}

QString resolvedContextSource(const GameRegistryMatch &match, const QString &fallback)
{
    const QString reason = match.reason.trimmed();
    return reason.isEmpty() ? fallback : QStringLiteral("%1:%2").arg(fallback, reason);
}

bool shouldActivateLocalMatch(const GameRegistryMatch &match)
{
    if (!match.isValid())
    {
        return false;
    }

    if (match.strongExecutableMatch)
    {
        return true;
    }

    if (match.genericExecutableMatch)
    {
        return match.exactTitleMatch
            || (match.titleFragmentMatchCount > 0 && match.aliasMatch);
    }

    if (match.exactTitleMatch)
    {
        return true;
    }

    return match.titleFragmentMatchCount >= 2
        && (match.aliasMatch || match.tokenAliasMatch);
}

QString normalizedExecutableIdentity(QString text)
{
    text = QFileInfo(text.trimmed()).fileName();
    if (text.endsWith(QStringLiteral(".exe"), Qt::CaseInsensitive))
    {
        text.chop(4);
    }

    text = text.toCaseFolded();
    text.replace(QRegularExpression(QStringLiteral("[^\\p{L}\\p{N}]+")), QStringLiteral(" "));
    return text.simplified();
}

bool isGenericExecutableIdentity(const QString &normalizedExecutable)
{
    static const QStringList genericExecutables{
        QStringLiteral("client"),
        QStringLiteral("client shipping"),
        QStringLiteral("client win64 shipping"),
        QStringLiteral("game"),
        QStringLiteral("game shipping"),
        QStringLiteral("game win64 shipping"),
        QStringLiteral("launcher"),
        QStringLiteral("shipping"),
        QStringLiteral("start"),
        QStringLiteral("start protected game")
    };

    if (normalizedExecutable.isEmpty())
    {
        return false;
    }

    if (genericExecutables.contains(normalizedExecutable))
    {
        return true;
    }

    return normalizedExecutable.contains(QStringLiteral("shipping"))
        && (normalizedExecutable.contains(QStringLiteral("client"))
            || normalizedExecutable.contains(QStringLiteral("game"))
            || normalizedExecutable.contains(QStringLiteral("launcher"))
            || normalizedExecutable.contains(QStringLiteral("start")));
}

QString preferredExecutableIdentityName(const QString &executablePath)
{
    const QFileInfo executableInfo(executablePath.trimmed());
    const QString executableBaseName = executableInfo.completeBaseName().trimmed();
    if (executableBaseName.isEmpty())
    {
        return QString();
    }

    if (!isGenericExecutableIdentity(normalizedExecutableIdentity(executableBaseName)))
    {
        return executableBaseName;
    }

    const QString parentDirectoryName = QFileInfo(executableInfo.absolutePath()).fileName().trimmed();
    return parentDirectoryName.isEmpty() ? executableBaseName : parentDirectoryName;
}

QString humanReadableIdentityName(const QString &rawName)
{
    QString displayName = rawName.trimmed();
    if (displayName.isEmpty())
    {
        return QString();
    }

    displayName.replace(QRegularExpression(QStringLiteral("[-_]+")), QStringLiteral(" "));
    QString splitName;
    splitName.reserve(displayName.size() + 8);
    for (int index = 0; index < displayName.size(); ++index)
    {
        const QChar current = displayName.at(index);
        const QChar previous = index > 0 ? displayName.at(index - 1) : QChar();
        const QChar next = index + 1 < displayName.size() ? displayName.at(index + 1) : QChar();
        const bool boundaryBeforeUpper =
            index > 0
            && current.isUpper()
            && ((previous.isLower() || previous.isDigit())
                || (previous.isUpper() && next.isLower()));
        if (boundaryBeforeUpper && !splitName.endsWith(QLatin1Char(' ')))
        {
            splitName.append(QLatin1Char(' '));
        }
        splitName.append(current);
    }
    displayName = splitName;
    displayName = Utility::normalizeDisplayText(displayName);

    QStringList words = displayName.split(QLatin1Char(' '), Qt::SkipEmptyParts);
    for (QString &word : words)
    {
        if (!word.isEmpty() && word == word.toCaseFolded())
        {
            word[0] = word.at(0).toUpper();
        }
    }

    return words.join(QLatin1Char(' '));
}

QString stableExecutableIdentityPath(const QString &executablePath)
{
    QFileInfo executableInfo(executablePath.trimmed());
    QString resolvedPath = executableInfo.canonicalFilePath();
    if (resolvedPath.isEmpty())
    {
        resolvedPath = executableInfo.absoluteFilePath();
    }
    if (resolvedPath.isEmpty())
    {
        resolvedPath = executablePath.trimmed();
    }

    return QDir::cleanPath(QDir::toNativeSeparators(resolvedPath)).toCaseFolded();
}

QString genericGameIdForExecutablePath(const QString &executablePath)
{
    const QString rawIdentityName = preferredExecutableIdentityName(executablePath);
    QString slug = Utility::normalizeComparableText(rawIdentityName);
    slug.replace(QLatin1Char(' '), QLatin1Char('_'));
    if (slug.isEmpty())
    {
        slug = QStringLiteral("game");
    }

    const QString stablePath = stableExecutableIdentityPath(executablePath);
    if (stablePath.isEmpty())
    {
        return QString();
    }

    const QString hash = QString::fromLatin1(
        QCryptographicHash::hash(stablePath.toUtf8(), QCryptographicHash::Sha1).toHex().left(8));
    return QStringLiteral("generic_%1_%2").arg(slug, hash);
}

bool sameExecutablePath(const QString &left, const QString &right)
{
    const QString leftPath = stableExecutableIdentityPath(left);
    const QString rightPath = stableExecutableIdentityPath(right);
    return !leftPath.isEmpty() && !rightPath.isEmpty() && leftPath == rightPath;
}

bool isSelfExecutablePath(const QString &path)
{
    const QString candidatePath = path.trimmed();
    if (candidatePath.isEmpty())
    {
        return false;
    }

    const QString applicationPath = QCoreApplication::applicationFilePath().trimmed();
    return !applicationPath.isEmpty() && sameExecutablePath(candidatePath, applicationPath);
}

bool isKnownNonGameProcessName(const QString &processName)
{
    static const QStringList blockedProcesses{
        QStringLiteral("livegame.exe"),
        QStringLiteral("explorer.exe"),
        QStringLiteral("searchhost.exe"),
        QStringLiteral("textinputhost.exe"),
        QStringLiteral("shellexperiencehost.exe"),
        QStringLiteral("chrome.exe"),
        QStringLiteral("msedge.exe"),
        QStringLiteral("firefox.exe"),
        QStringLiteral("brave.exe"),
        QStringLiteral("opera.exe"),
        QStringLiteral("opera_gx.exe"),
        QStringLiteral("vivaldi.exe"),
        QStringLiteral("iexplore.exe"),
        QStringLiteral("applicationframehost.exe")
    };
    return blockedProcesses.contains(processName.trimmed().toCaseFolded());
}

QString titleTokenForLog(const QString &title)
{
    const QString normalized = Utility::normalizeDisplayText(title);
    if (normalized.isEmpty())
    {
        return QStringLiteral("-");
    }

    const QString hash = QString::fromLatin1(
        QCryptographicHash::hash(normalized.toUtf8(), QCryptographicHash::Sha1).toHex().left(10));
    QString preview = normalized.left(48);
    if (normalized.size() > preview.size())
    {
        preview.append(QStringLiteral("..."));
    }
    return QStringLiteral("%1:%2").arg(hash, preview);
}

QString processTokenForLog(const GameDetectionResult &detection)
{
    const QString processName = detection.processName.trimmed();
    if (!processName.isEmpty())
    {
        return processName;
    }
    const QString executableName = QFileInfo(detection.executablePath).fileName().trimmed();
    return executableName.isEmpty() ? QStringLiteral("-") : executableName;
}

QString localCandidateKey(const GameDetectionResult &detection, const GameRegistryMatch &match, const QString &fallbackReason)
{
    if (match.isValid())
    {
        return QStringLiteral("registry:%1:%2").arg(match.gameId, QString::number(detection.processId));
    }

    const QString executablePath = stableExecutableIdentityPath(detection.executablePath);
    if (!executablePath.isEmpty())
    {
        return QStringLiteral("generic:%1:%2").arg(executablePath, fallbackReason);
    }

    if (detection.processId != 0)
    {
        return QStringLiteral("pid:%1:%2").arg(QString::number(detection.processId), fallbackReason);
    }

    return QString();
}

void logLocalDetectionEvent(const QString &eventName,
                            const GameDetectionResult &detection,
                            const double confidence,
                            const QString &reason)
{
    logInfo(kGameContextCategory,
            QStringLiteral("%1 pid=%2 exe=%3 title=%4 confidence=%5 reason=%6 fullscreen=%7 visible=%8 create_ms=%9")
                .arg(eventName,
                     QString::number(detection.processId),
                     processTokenForLog(detection),
                     titleTokenForLog(detection.windowTitle),
                     QString::number(confidence, 'f', 2),
                     reason.trimmed().isEmpty() ? QStringLiteral("-") : reason.trimmed(),
                     detection.fullscreenLike ? QStringLiteral("true") : QStringLiteral("false"),
                     detection.visible ? QStringLiteral("true") : QStringLiteral("false"),
                     QString::number(detection.processCreationTimeMs)));
}

bool isContradictoryMatch(const GameContextSnapshot &activeSnapshot, const GameRegistryMatch &match)
{
    return !activeSnapshot.activeGameId.trimmed().isEmpty()
        && match.isValid()
        && activeSnapshot.activeGameId.compare(match.gameId, Qt::CaseInsensitive) != 0;
}

qint64 contextAgeMs(const QDateTime &lastStrongContextAt, const QDateTime &nowUtc)
{
    if (!lastStrongContextAt.isValid())
    {
        return std::numeric_limits<qint64>::max();
    }

    return qMax<qint64>(0, lastStrongContextAt.msecsTo(nowUtc));
}

double decayedHeldConfidence(const double baseConfidence, const qint64 ageMs, const qint64 holdWindowMs)
{
    if (holdWindowMs <= 0)
    {
        return qBound(0.0, baseConfidence, 1.0);
    }

    const double boundedBase = qBound(kMinimumHeldContextConfidence, baseConfidence, 1.0);
    const double progress = qBound(0.0, static_cast<double>(ageMs) / static_cast<double>(holdWindowMs), 1.0);
    return boundedBase - ((boundedBase - kMinimumHeldContextConfidence) * progress);
}

bool shouldSeedRuntimeMemory(const RuntimeTermSnapshot &snapshot)
{
    return snapshot.protectedTerms.isEmpty()
        && snapshot.preserveTerms.isEmpty()
        && snapshot.allowedLatinTerms.isEmpty();
}

bool containsComparableTerm(const QStringList &terms, const QString &candidate)
{
    const QString normalizedCandidate = Utility::normalizeComparableText(candidate);
    if (normalizedCandidate.isEmpty())
    {
        return false;
    }

    for (const QString &term : terms)
    {
        if (Utility::normalizeComparableText(term) == normalizedCandidate)
        {
            return true;
        }
    }

    return false;
}

bool snapshotsEquivalent(const GameContextSnapshot &left, const GameContextSnapshot &right)
{
    return left.activeGameId == right.activeGameId
        && left.activeGameDisplayName == right.activeGameDisplayName
        && left.contextSource == right.contextSource
        && left.profileLoaded == right.profileLoaded
        && left.profileSupportTier == right.profileSupportTier
        && left.profileQualityLabel == right.profileQualityLabel
        && left.profileVersion == right.profileVersion
        && left.recommendedMode == right.recommendedMode
        && qFuzzyCompare(left.detectionConfidence + 1.0, right.detectionConfidence + 1.0)
        && left.detectedAt == right.detectedAt
        && left.protectedTerms == right.protectedTerms
        && left.preserveTerms == right.preserveTerms
        && left.allowedLatinTerms == right.allowedLatinTerms
        && left.speakerAliases == right.speakerAliases
        && left.targetProcessId == right.targetProcessId
        && left.targetExecutablePath == right.targetExecutablePath
        && left.targetWindowHandle == right.targetWindowHandle
        && left.targetWindowRect == right.targetWindowRect;
}

bool tokenLooksPotentiallyImportant(const QString &token)
{
    const QString trimmed = token.trimmed();
    if (trimmed.size() < 3)
    {
        return false;
    }

    const QString normalized = Utility::normalizeComparableText(trimmed);
    if (normalized.isEmpty() || kCommonEnglishTokens.contains(normalized))
    {
        return false;
    }

    const bool hasUpper = trimmed != trimmed.toLower();
    const bool hasDigit = trimmed.contains(QRegularExpression(QStringLiteral("\\d")));
    const bool hasPunctuation = trimmed.contains(QLatin1Char('-')) || trimmed.contains(QLatin1Char('+'));
    if (!hasUpper && !hasDigit && !hasPunctuation && trimmed.size() < 6)
    {
        return false;
    }

    if (trimmed.size() <= 3 && trimmed == trimmed.toUpper())
    {
        return false;
    }

    return true;
}

const QSet<QString> kGenericGameplayLabelTerms{
    QStringLiteral("ability"),
    QStringLiteral("aggro"),
    QStringLiteral("boss"),
    QStringLiteral("buff"),
    QStringLiteral("build"),
    QStringLiteral("cooldown"),
    QStringLiteral("damage"),
    QStringLiteral("debuff"),
    QStringLiteral("echo"),
    QStringLiteral("guard counter"),
    QStringLiteral("healer"),
    QStringLiteral("hud"),
    QStringLiteral("incantation"),
    QStringLiteral("intro skill"),
    QStringLiteral("loot"),
    QStringLiteral("menu"),
    QStringLiteral("normal attack"),
    QStringLiteral("npc"),
    QStringLiteral("outro skill"),
    QStringLiteral("party"),
    QStringLiteral("poise"),
    QStringLiteral("quest"),
    QStringLiteral("raid"),
    QStringLiteral("skill"),
    QStringLiteral("sorcery"),
    QStringLiteral("stamina"),
    QStringLiteral("support"),
    QStringLiteral("tank"),
    QStringLiteral("ui"),
    QStringLiteral("ultimate")
};

bool containsLatinCharacters(const QString &text)
{
    static const QRegularExpression pattern(QStringLiteral("[A-Za-z]"));
    return pattern.match(text).hasMatch();
}

bool isGenericGameplayLabel(const QString &term)
{
    return kGenericGameplayLabelTerms.contains(Utility::normalizeComparableText(term));
}

bool isAllowedLatinShorthand(const QString &term)
{
    const QString trimmed = term.trimmed();
    if (trimmed.isEmpty() || trimmed.contains(QLatin1Char(' ')) || trimmed.size() > 8)
    {
        return false;
    }

    static const QRegularExpression allowedPattern(QStringLiteral("^[A-Za-z0-9_+-]+$"));
    static const QRegularExpression digitPattern(QStringLiteral("\\d"));
    if (!containsLatinCharacters(trimmed) || !allowedPattern.match(trimmed).hasMatch())
    {
        return false;
    }

    return digitPattern.match(trimmed).hasMatch() || trimmed == trimmed.toUpper();
}

QStringList filterGenericGameplayLabels(QStringList terms)
{
    QStringList filteredTerms;
    for (const QString &term : terms)
    {
        const QString trimmed = term.trimmed();
        if (!trimmed.isEmpty() && !isGenericGameplayLabel(trimmed))
        {
            filteredTerms.append(trimmed);
        }
    }

    return uniqueSortedTerms(filteredTerms);
}

QStringList filterAllowedLatinTerms(QStringList terms)
{
    QStringList filteredTerms;
    for (const QString &term : terms)
    {
        const QString trimmed = term.trimmed();
        if (trimmed.isEmpty() || isGenericGameplayLabel(trimmed))
        {
            continue;
        }

        if (isAllowedLatinShorthand(trimmed))
        {
            filteredTerms.append(trimmed);
        }
    }

    return uniqueSortedTerms(filteredTerms);
}

template <typename TValue>
void pruneTimedCache(QHash<QString, TValue> *values,
                     QHash<QString, QDateTime> *insertedAt,
                     const qint64 ttlMs,
                     const int maxEntries)
{
    if (values == nullptr || insertedAt == nullptr)
    {
        return;
    }

    const QDateTime now = QDateTime::currentDateTimeUtc();
    for (auto it = values->begin(); it != values->end();)
    {
        const auto timestampIt = insertedAt->constFind(it.key());
        const bool expired = timestampIt == insertedAt->cend()
            || timestampIt.value().msecsTo(now) > ttlMs;
        if (expired)
        {
            insertedAt->remove(it.key());
            it = values->erase(it);
        }
        else
        {
            ++it;
        }
    }

    while (values->size() > maxEntries && !insertedAt->isEmpty())
    {
        auto oldest = insertedAt->begin();
        for (auto it = insertedAt->begin(); it != insertedAt->end(); ++it)
        {
            if (it.value() < oldest.value())
            {
                oldest = it;
            }
        }

        values->remove(oldest.key());
        insertedAt->erase(oldest);
    }
}

}

GameContextOrchestrator::GameContextOrchestrator(QObject *parent)
    : QObject(parent)
{
    m_detectionWorker = new QObject;
    m_detectionWorker->moveToThread(&m_detectionThread);
    connect(&m_detectionThread, &QThread::finished, m_detectionWorker, &QObject::deleteLater);
    m_detectionThread.setObjectName(QStringLiteral("GameDetectionWorker"));
    m_detectionThread.start();

    m_profileManager.setRegistry(&m_registry);
    m_refreshTimer.setInterval(750);
    m_refreshTimer.setSingleShot(false);
    m_backgroundIntelligence.start();
    m_backgroundIntelligence.setSessionGeneration(m_sessionGeneration);

    connect(&m_refreshTimer, &QTimer::timeout, this, &GameContextOrchestrator::refreshActiveGame);
    connect(&m_backgroundIntelligence,
            &BackgroundIntelligenceService::identifyGameResolved,
            this,
            &GameContextOrchestrator::onIdentifyGameResolved);
    connect(&m_backgroundIntelligence,
            &BackgroundIntelligenceService::unknownTermClassified,
            this,
            &GameContextOrchestrator::onUnknownTermClassified);
    connect(&m_backgroundIntelligence,
            &BackgroundIntelligenceService::ambiguityResolved,
            this,
            &GameContextOrchestrator::onAmbiguityResolved);
    connect(&m_backgroundIntelligence,
            &BackgroundIntelligenceService::contextualRefineHintReady,
            this,
            &GameContextOrchestrator::onContextualRefineHintReady);
}

GameContextOrchestrator::~GameContextOrchestrator()
{
    m_detectionRequestGeneration++;
    m_detectionInFlight = false;
    m_detectionRefreshPending = false;
    m_detectionThread.quit();
    m_detectionThread.wait();
}

bool GameContextOrchestrator::initialize(const QString &registryPath, QString *errorMessage)
{
    m_registryPath = registryPath.trimmed();
    const bool loaded = m_registry.loadFromFile(m_registryPath, errorMessage);
    if (!loaded)
    {
        return false;
    }

    m_profileManager.setRegistry(&m_registry);
    return true;
}

void GameContextOrchestrator::setSecondaryApiKey(const QString &apiKey)
{
    m_backgroundIntelligence.setApiKey(apiKey);
}

void GameContextOrchestrator::setProductPolicy(const ProductBehaviorPolicy &policy)
{
    m_productPolicy = policy;
}

void GameContextOrchestrator::start()
{
    if (m_refreshTimer.isActive())
    {
        return;
    }

    m_backgroundIntelligence.start();
    refreshActiveGame();
    m_refreshTimer.start();
}

void GameContextOrchestrator::stop()
{
    m_refreshTimer.stop();
    ++m_detectionRequestGeneration;
    m_detectionInFlight = false;
    m_detectionRefreshPending = false;
    m_backgroundIntelligence.abortAll();
}

void GameContextOrchestrator::resetSession()
{
    ++m_sessionGeneration;
    ++m_detectionRequestGeneration;
    m_detectionInFlight = false;
    m_detectionRefreshPending = false;
    m_backgroundIntelligence.setSessionGeneration(m_sessionGeneration);
    m_backgroundIntelligence.resetSession();
    m_runtimeMemory.clear();
    m_detector.reset();
    m_lastDetection = GameDetectionResult{};
    m_lastMatch = GameRegistryMatch{};
    m_pendingStableDetection = GameDetectionResult{};
    m_pendingStableMatch = GameRegistryMatch{};
    m_pendingStableCandidateKey.clear();
    m_pendingStableFirstSeenAt = QDateTime{};
    m_profileManager.clearActiveProfile();
    m_activeSnapshot = GameContextSnapshot{};
    m_aiGameResults.clear();
    m_aiGameResultInsertedAt.clear();
    m_ambiguityResults.clear();
    m_ambiguityResultInsertedAt.clear();
    m_refineHintResults.clear();
    m_refineHintInsertedAt.clear();
    m_aiTaskCounter = 0;
}

QString GameContextOrchestrator::activeGameId() const
{
    return m_activeSnapshot.activeGameId;
}

QString GameContextOrchestrator::activeGameDisplayName() const
{
    return m_activeSnapshot.activeGameDisplayName;
}

QString GameContextOrchestrator::foregroundProcessName() const
{
    return m_lastDetection.processName;
}

QString GameContextOrchestrator::foregroundExecutablePath() const
{
    return m_lastDetection.executablePath;
}

QString GameContextOrchestrator::foregroundWindowTitle() const
{
    return m_lastDetection.windowTitle;
}

quint32 GameContextOrchestrator::foregroundProcessId() const
{
    return m_lastDetection.processId;
}

bool GameContextOrchestrator::hasActiveProfile() const
{
    return m_activeSnapshot.profileLoaded;
}

QStringList GameContextOrchestrator::protectedTerms() const
{
    return m_activeSnapshot.protectedTerms;
}

QStringList GameContextOrchestrator::preserveTerms() const
{
    return m_activeSnapshot.preserveTerms;
}

QStringList GameContextOrchestrator::allowedLatinTerms() const
{
    return m_activeSnapshot.allowedLatinTerms;
}

QString GameContextOrchestrator::contextSource() const
{
    return m_activeSnapshot.contextSource;
}

GameContextSnapshot GameContextOrchestrator::snapshot() const
{
    return m_activeSnapshot;
}

void GameContextOrchestrator::observeSourceText(const QString &gameId,
                                                const QString &gameDisplayName,
                                                const QString &sourceText,
                                                const QStringList &protectedTerms,
                                                const QStringList &allowedLatinTerms)
{
    pruneAiMetadataCaches();
    maybeObserveUnknownTerms(gameId, gameDisplayName, sourceText, protectedTerms, allowedLatinTerms);
}

void GameContextOrchestrator::observeRefinementCandidate(const QString &gameId,
                                                         const QString &gameDisplayName,
                                                         const QString &sourceText,
                                                         const QString &candidateText,
                                                         const QStringList &protectedTerms,
                                                         const QStringList &preserveTerms,
                                                         const QStringList &allowedLatinTerms)
{
    pruneAiMetadataCaches();
    maybeRequestAmbiguityResolution(gameId,
                                    gameDisplayName,
                                    sourceText,
                                    candidateText,
                                    protectedTerms,
                                    allowedLatinTerms);
    maybeRequestContextualRefineHint(gameId,
                                     gameDisplayName,
                                     sourceText,
                                     candidateText,
                                     protectedTerms,
                                     preserveTerms,
                                     allowedLatinTerms);
}

QString GameContextOrchestrator::buildRefinementContextHint(const QString &gameId,
                                                            const QString &gameDisplayName,
                                                            const QString &sourceText,
                                                            const QString &candidateText,
                                                            const QStringList &protectedTerms,
                                                            const QStringList &preserveTerms,
                                                            const QStringList &allowedLatinTerms)
{
    pruneAiMetadataCaches();

    QStringList lines;
    if (!gameDisplayName.trimmed().isEmpty())
    {
        lines.append(QStringLiteral("Active game: %1").arg(gameDisplayName.trimmed()));
    }

    const RuntimeTermSnapshot runtimeSnapshot = m_runtimeMemory.snapshotForGame(gameId);
    const QString normalizedSourceText = Utility::normalizeDisplayText(sourceText);
    const QString normalizedCandidateText = Utility::normalizeDisplayText(candidateText);
    const QStringList mergedProtectedTerms = relevantContextTermsForHint(
        normalizedSourceText,
        normalizedCandidateText,
        uniqueSortedTerms(runtimeSnapshot.protectedTerms + protectedTerms));
    const QStringList mergedPreserveTerms = relevantContextTermsForHint(
        normalizedSourceText,
        normalizedCandidateText,
        uniqueSortedTerms(runtimeSnapshot.preserveTerms + preserveTerms));
    const QStringList mergedAllowedLatinTerms = relevantContextTermsForHint(
        normalizedSourceText,
        normalizedCandidateText,
        filterAllowedLatinTerms(runtimeSnapshot.allowedLatinTerms + allowedLatinTerms));

    if (!mergedProtectedTerms.isEmpty())
    {
        lines.append(QStringLiteral("Protected terms: %1").arg(limitedJoinedTerms(mergedProtectedTerms)));
    }
    if (!mergedPreserveTerms.isEmpty())
    {
        lines.append(QStringLiteral("Preserve source terms: %1").arg(limitedJoinedTerms(mergedPreserveTerms)));
    }
    if (!mergedAllowedLatinTerms.isEmpty())
    {
        lines.append(QStringLiteral("Allowed Latin terms: %1").arg(limitedJoinedTerms(mergedAllowedLatinTerms)));
    }

    const auto ambiguityIt = m_ambiguityResults.constFind(ambiguityKey(gameId, sourceText, candidateText));
    if (ambiguityIt != m_ambiguityResults.cend() && ambiguityIt->meta.success && !ambiguityIt->hint.trimmed().isEmpty())
    {
        lines.append(QStringLiteral("Meaning hint: %1").arg(ambiguityIt->hint.trimmed()));
    }

    const auto refineIt = m_refineHintResults.constFind(refinementHintKey(gameId, sourceText, candidateText));
    if (refineIt != m_refineHintResults.cend() && refineIt->meta.success && !refineIt->hint.trimmed().isEmpty())
    {
        lines.append(QStringLiteral("Refinement hint: %1").arg(refineIt->hint.trimmed()));
    }

    return lines.join(QLatin1Char('\n')).trimmed();
}

void GameContextOrchestrator::refreshActiveGame()
{
    if (m_detectionWorker == nullptr || !m_detectionThread.isRunning())
    {
        handleDetectedGame(m_detector.detectForegroundGame());
        return;
    }

    if (m_detectionInFlight)
    {
        m_detectionRefreshPending = true;
        return;
    }

    m_detectionInFlight = true;
    const quint64 requestGeneration = ++m_detectionRequestGeneration;
    QMetaObject::invokeMethod(m_detectionWorker, [this, requestGeneration]() {
        GameDetector detector;
        const GameDetectionResult detection = detector.detectForegroundGame();
        QMetaObject::invokeMethod(this, [this, requestGeneration, detection]() {
            if (requestGeneration != m_detectionRequestGeneration)
            {
                return;
            }

            m_detectionInFlight = false;
            const bool runPendingRefresh = m_detectionRefreshPending && m_refreshTimer.isActive();
            m_detectionRefreshPending = false;
            handleDetectedGame(detection);
            if (runPendingRefresh)
            {
                refreshActiveGame();
            }
        }, Qt::QueuedConnection);
    }, Qt::QueuedConnection);
}

void GameContextOrchestrator::handleDetectedGame(const GameDetectionResult &detection)
{
    pruneAiMetadataCaches();

    m_lastDetection = detection;
    logLocalDetectionEvent(QStringLiteral("LG_GAME_DETECT_LOCAL_SCAN"),
                           detection,
                           detection.confidence,
                           detection.rejected ? detection.rejectionReason : QStringLiteral("foreground_window"));
    logLocalDetectionEvent(QStringLiteral("LG_GAME_DETECT_NO_AI_CALL"),
                           detection,
                           detection.confidence,
                           QStringLiteral("local_game_identity_only"));
    logInfo(kGameContextCategory,
            QStringLiteral("detection_snapshot pid=%1 process='%2' title='%3' hwnd='0x%4' rect='%5,%6 %7x%8' confidence=%9 signature='%10'")
                .arg(QString::number(detection.processId),
                     detection.processName,
                     detection.windowTitle,
                     QString::number(detection.windowHandle, 16),
                     QString::number(detection.windowRect.x()),
                     QString::number(detection.windowRect.y()),
                     QString::number(detection.windowRect.width()),
                     QString::number(detection.windowRect.height()),
                     QString::number(detection.confidence, 'f', 2),
                     detection.normalizedSignature));

    if (detection.rejected)
    {
        logLocalDetectionEvent(QStringLiteral("LG_GAME_DETECT_REJECT"),
                               detection,
                               detection.confidence,
                               detection.rejectionReason);
    }

    if (!detection.isValid())
    {
        m_lastMatch = GameRegistryMatch{};
        if (shouldHoldActiveContext(detection, m_lastMatch))
        {
            refreshHeldContext(detection, m_lastMatch, QStringLiteral("holding:none"));
            return;
        }

        clearActiveGame(QStringLiteral("none"));
        return;
    }

    const GameRegistryMatch match = m_registry.resolve(detection);
    m_lastMatch = match;
    logInfo(kGameContextCategory,
            QStringLiteral("registry_match gameId='%1' display='%2' confidence=%3 reason='%4' strongExe=%5 genericExe=%6 titleFragments=%7 alias=%8")
                .arg(match.gameId,
                     match.displayName,
                     QString::number(match.confidence, 'f', 2),
                     match.reason,
                     match.strongExecutableMatch ? QStringLiteral("true") : QStringLiteral("false"),
                     match.genericExecutableMatch ? QStringLiteral("true") : QStringLiteral("false"),
                     QString::number(match.titleFragmentMatchCount),
                     (match.aliasMatch || match.tokenAliasMatch) ? QStringLiteral("true") : QStringLiteral("false")));

    if (shouldActivateLocalMatch(match))
    {
        const QString candidateKey = localCandidateKey(detection, match, match.reason);
        if (shouldWaitForStableLocalCandidate(detection, match, candidateKey, resolvedContextSource(match, QStringLiteral("local-heuristic"))))
        {
            return;
        }
        activateGame(match, resolvedContextSource(match, QStringLiteral("local-heuristic")));
        return;
    }

    if (shouldHoldActiveContext(detection, match))
    {
        refreshHeldContext(detection,
                           match,
                           match.isValid()
                               ? QStringLiteral("holding:low_confidence")
                               : QStringLiteral("holding:unresolved"));
        return;
    }

    if (shouldActivateGenericGame(detection, match))
    {
        const QString candidateKey = localCandidateKey(detection, match, QStringLiteral("local-generic"));
        if (shouldWaitForStableLocalCandidate(detection, match, candidateKey, QStringLiteral("local-generic")))
        {
            return;
        }
        activateGenericGame(detection);
        return;
    }

    logLocalDetectionEvent(QStringLiteral("LG_GAME_DETECT_REJECT"),
                           detection,
                           match.isValid() ? match.confidence : detection.confidence,
                           match.isValid() ? QStringLiteral("low_confidence_local_match") : QStringLiteral("unresolved_local_only"));
    clearActiveGame(match.isValid() ? QStringLiteral("low_confidence") : QStringLiteral("unresolved"));
}

void GameContextOrchestrator::onIdentifyGameResolved(const IdentifyGameAiResult &result)
{
    Q_UNUSED(result);
    logInfo(kGameContextCategory,
            QStringLiteral("LG_GAME_DETECT_NO_AI_CALL pid=0 exe=- title=- confidence=0.00 reason=ignored_legacy_identify_game_result"));
}

void GameContextOrchestrator::onUnknownTermClassified(const UnknownTermClassificationResult &result)
{
    if (!result.meta.success
        || !isCurrentSessionGeneration(result.meta.sessionGeneration)
        || result.gameId.trimmed().isEmpty())
    {
        return;
    }

    absorbAiTerms(result.gameId,
                  result.protectedTerms,
                  result.preserveTerms,
                  result.allowedLatinTerms,
                  result.meta.confidence);
}

void GameContextOrchestrator::onAmbiguityResolved(const ResolveAmbiguityResult &result)
{
    if (!result.meta.success || !isCurrentSessionGeneration(result.meta.sessionGeneration))
    {
        return;
    }

    pruneAiMetadataCaches();
    m_ambiguityResults.insert(result.ambiguityKey, result);
    m_ambiguityResultInsertedAt.insert(result.ambiguityKey, QDateTime::currentDateTimeUtc());
    absorbAiTerms(result.gameId,
                  result.protectedTerms,
                  result.preserveTerms,
                  result.allowedLatinTerms,
                  result.meta.confidence);
}

void GameContextOrchestrator::onContextualRefineHintReady(const ContextualRefineHintResult &result)
{
    if (!result.meta.success || !isCurrentSessionGeneration(result.meta.sessionGeneration))
    {
        return;
    }

    pruneAiMetadataCaches();
    m_refineHintResults.insert(result.hintKey, result);
    m_refineHintInsertedAt.insert(result.hintKey, QDateTime::currentDateTimeUtc());
    absorbAiTerms(result.gameId,
                  result.protectedTerms,
                  result.preserveTerms,
                  result.allowedLatinTerms,
                  result.meta.confidence);
}

QString GameContextOrchestrator::nextTaskId(const QString &prefix)
{
    return QStringLiteral("%1-%2").arg(prefix).arg(++m_aiTaskCounter);
}

void GameContextOrchestrator::pruneAiMetadataCaches()
{
    pruneTimedCache(&m_aiGameResults, &m_aiGameResultInsertedAt, kAiGameResultTtlMs, kMaxAiGameResults);
    pruneTimedCache(&m_ambiguityResults, &m_ambiguityResultInsertedAt, kAiHintResultTtlMs, kMaxAiHintResults);
    pruneTimedCache(&m_refineHintResults, &m_refineHintInsertedAt, kAiHintResultTtlMs, kMaxAiHintResults);
}

void GameContextOrchestrator::maybeObserveUnknownTerms(const QString &gameId,
                                                       const QString &gameDisplayName,
                                                       const QString &sourceText,
                                                       const QStringList &protectedTerms,
                                                       const QStringList &allowedLatinTerms)
{
    const QString normalizedGameId = gameId.trimmed();
    if (!shouldAttemptAi()
        || !m_productPolicy.contextAssist.allowUnknownTermClassification
        || normalizedGameId.isEmpty())
    {
        return;
    }

    const RuntimeTermSnapshot runtimeSnapshot = m_runtimeMemory.snapshotForGame(normalizedGameId);
    const QStringList mergedProtectedTerms = uniqueSortedTerms(runtimeSnapshot.protectedTerms + protectedTerms);
    const QStringList mergedAllowedLatinTerms = filterAllowedLatinTerms(runtimeSnapshot.allowedLatinTerms
                                                                        + allowedLatinTerms);

    const QStringList unknownTerms = extractUnknownLatinTerms(normalizedGameId,
                                                              sourceText,
                                                              mergedProtectedTerms,
                                                              mergedAllowedLatinTerms);
    if (unknownTerms.isEmpty())
    {
        return;
    }

    int queuedTasks = 0;
    for (const QString &term : unknownTerms)
    {
        m_runtimeMemory.noteUnknownTermOccurrence(normalizedGameId, term);
        const int sightings = m_runtimeMemory.unknownTermSightings(normalizedGameId, term);
        if (sightings < m_productPolicy.contextAssist.unknownTermSightingsThreshold || queuedTasks >= 1)
        {
            continue;
        }

        UnknownTermClassificationRequest request;
        request.taskId = nextTaskId(QStringLiteral("classify-term"));
        request.sessionGeneration = m_sessionGeneration;
        request.gameId = normalizedGameId;
        request.gameDisplayName = gameDisplayName.trimmed();
        request.term = term;
        request.surroundingText = sourceText;
        request.protectedTerms = mergedProtectedTerms;
        request.allowedLatinTerms = mergedAllowedLatinTerms;
        request.sightings = sightings;
        request.timeoutMs = 1700;
        m_backgroundIntelligence.enqueueUnknownTermClassification(request);
        ++queuedTasks;
    }
}

void GameContextOrchestrator::maybeRequestAmbiguityResolution(const QString &gameId,
                                                              const QString &gameDisplayName,
                                                              const QString &sourceText,
                                                              const QString &candidateText,
                                                              const QStringList &protectedTerms,
                                                              const QStringList &allowedLatinTerms)
{
    const QString normalizedGameId = gameId.trimmed();
    if (!shouldAttemptAi()
        || !m_productPolicy.contextAssist.allowAmbiguityResolution
        || normalizedGameId.isEmpty())
    {
        return;
    }

    const QString key = ambiguityKey(normalizedGameId, sourceText, candidateText);
    if (key.isEmpty() || m_ambiguityResults.contains(key))
    {
        return;
    }

    const RuntimeTermSnapshot runtimeSnapshot = m_runtimeMemory.snapshotForGame(normalizedGameId);
    const QStringList mergedProtectedTerms = uniqueSortedTerms(runtimeSnapshot.protectedTerms + protectedTerms);
    const QStringList mergedAllowedLatinTerms = filterAllowedLatinTerms(runtimeSnapshot.allowedLatinTerms
                                                                        + allowedLatinTerms);

    const QStringList unknownTerms = extractUnknownLatinTerms(normalizedGameId,
                                                              sourceText,
                                                              mergedProtectedTerms,
                                                              mergedAllowedLatinTerms);
    QStringList repeatedUnknownTerms;
    for (const QString &term : unknownTerms)
    {
        if (m_runtimeMemory.unknownTermSightings(normalizedGameId, term)
            >= qMax(2, m_productPolicy.contextAssist.unknownTermSightingsThreshold - 1))
        {
            repeatedUnknownTerms.append(term);
        }
    }

    repeatedUnknownTerms = uniqueSortedTerms(repeatedUnknownTerms);
    if (repeatedUnknownTerms.isEmpty())
    {
        return;
    }

    ResolveAmbiguityRequest request;
    request.taskId = nextTaskId(QStringLiteral("resolve-ambiguity"));
    request.sessionGeneration = m_sessionGeneration;
    request.gameId = normalizedGameId;
    request.gameDisplayName = gameDisplayName.trimmed();
    request.ambiguityKey = key;
    request.sourceText = sourceText;
    request.candidateText = candidateText;
    request.terms = repeatedUnknownTerms.mid(0, 2);
    request.protectedTerms = mergedProtectedTerms;
    request.allowedLatinTerms = mergedAllowedLatinTerms;
    request.timeoutMs = 1700;
    m_backgroundIntelligence.enqueueAmbiguityResolution(request);
}

void GameContextOrchestrator::maybeRequestContextualRefineHint(const QString &gameId,
                                                               const QString &gameDisplayName,
                                                               const QString &sourceText,
                                                               const QString &candidateText,
                                                               const QStringList &protectedTerms,
                                                               const QStringList &preserveTerms,
                                                               const QStringList &allowedLatinTerms)
{
    const QString normalizedGameId = gameId.trimmed();
    if (!shouldAttemptAi()
        || !m_productPolicy.contextAssist.allowContextualRefineHint
        || normalizedGameId.isEmpty())
    {
        return;
    }

    const QString key = refinementHintKey(normalizedGameId, sourceText, candidateText);
    if (key.isEmpty() || m_refineHintResults.contains(key))
    {
        return;
    }

    const RuntimeTermSnapshot runtimeSnapshot = m_runtimeMemory.snapshotForGame(normalizedGameId);
    const QStringList mergedProtectedTerms = uniqueSortedTerms(runtimeSnapshot.protectedTerms + protectedTerms);
    const QStringList mergedPreserveTerms = uniqueSortedTerms(runtimeSnapshot.preserveTerms + preserveTerms);
    const QStringList mergedAllowedLatinTerms = filterAllowedLatinTerms(runtimeSnapshot.allowedLatinTerms
                                                                        + allowedLatinTerms);

    const QString ambiguityHint = m_ambiguityResults.value(ambiguityKey(normalizedGameId, sourceText, candidateText)).hint.trimmed();
    const int contextualTermCount = protectedTerms.size() + preserveTerms.size() + allowedLatinTerms.size();
    if (ambiguityHint.isEmpty()
        && contextualTermCount < m_productPolicy.contextAssist.minContextualTermsForHint)
    {
        return;
    }

    ContextualRefineHintRequest request;
    request.taskId = nextTaskId(QStringLiteral("refine-hint"));
    request.sessionGeneration = m_sessionGeneration;
    request.gameId = normalizedGameId;
    request.gameDisplayName = gameDisplayName.trimmed();
    request.hintKey = key;
    request.sourceText = sourceText;
    request.candidateText = candidateText;
    request.ambiguityHint = ambiguityHint;
    request.protectedTerms = mergedProtectedTerms;
    request.preserveTerms = mergedPreserveTerms;
    request.allowedLatinTerms = mergedAllowedLatinTerms;
    request.timeoutMs = 1700;
    m_backgroundIntelligence.enqueueContextualRefineHint(request);
}

void GameContextOrchestrator::absorbAiTerms(const QString &gameId,
                                            const QStringList &protectedTerms,
                                            const QStringList &preserveTerms,
                                            const QStringList &allowedLatinTerms,
                                            const double confidence)
{
    const QString normalizedGameId = gameId.trimmed();
    if (normalizedGameId.isEmpty() || confidence < 0.82)
    {
        return;
    }

    const QStringList sanitizedProtectedTerms = filterGenericGameplayLabels(protectedTerms);
    const QStringList sanitizedPreserveTerms = filterGenericGameplayLabels(preserveTerms);
    const QStringList sanitizedAllowedLatinTerms = filterAllowedLatinTerms(allowedLatinTerms);

    if (!sanitizedProtectedTerms.isEmpty())
    {
        m_runtimeMemory.observeProtectedTerms(normalizedGameId, sanitizedProtectedTerms, confidence, true, 2);
    }
    if (!sanitizedPreserveTerms.isEmpty())
    {
        m_runtimeMemory.observePreserveTerms(normalizedGameId, sanitizedPreserveTerms, confidence, true, 2);
    }
    if (!sanitizedAllowedLatinTerms.isEmpty())
    {
        m_runtimeMemory.observeAllowedLatinTerms(normalizedGameId, sanitizedAllowedLatinTerms, confidence, true, 2);
    }

    if (normalizedGameId.compare(m_activeSnapshot.activeGameId, Qt::CaseInsensitive) == 0)
    {
        const GameContextSnapshot before = m_activeSnapshot;
        rebuildActiveSnapshot();
        if (!snapshotsEquivalent(before, m_activeSnapshot))
        {
            emit activeContextChanged(m_activeSnapshot);
        }
    }
}

QString GameContextOrchestrator::detectionSignatureKey(const GameDetectionResult &detection) const
{
    return Utility::normalizeComparableText(
        QStringLiteral("%1 %2 %3")
            .arg(detection.processName.trimmed(),
                 detection.windowTitle.trimmed(),
                 detection.normalizedSignature.trimmed()));
}

QString GameContextOrchestrator::ambiguityKey(const QString &gameId,
                                              const QString &sourceText,
                                              const QString &candidateText) const
{
    return Utility::normalizeComparableText(
        QStringLiteral("%1 | %2 | %3")
            .arg(gameId.trimmed(),
                 sourceText.trimmed(),
                 candidateText.trimmed()));
}

QString GameContextOrchestrator::refinementHintKey(const QString &gameId,
                                                   const QString &sourceText,
                                                   const QString &candidateText) const
{
    return Utility::normalizeComparableText(
        QStringLiteral("%1 -> %2 -> %3")
            .arg(gameId.trimmed(),
                 sourceText.trimmed(),
                 candidateText.trimmed()));
}

QStringList GameContextOrchestrator::candidateDisplayNames() const
{
    QStringList names;
    names.reserve(m_registry.entries().size());
    for (const GameRegistryEntry &entry : m_registry.entries())
    {
        names.append(entry.displayName);
    }

    return names;
}

QStringList GameContextOrchestrator::extractUnknownLatinTerms(const QString &gameId,
                                                              const QString &sourceText,
                                                              const QStringList &protectedTerms,
                                                              const QStringList &allowedLatinTerms) const
{
    QStringList candidates;
    QSet<QString> seen;

    const RuntimeTermSnapshot runtimeSnapshot = m_runtimeMemory.snapshotForGame(gameId.trimmed());
    const QStringList protectedKnownTerms = uniqueSortedTerms(runtimeSnapshot.protectedTerms + protectedTerms);
    const QStringList preservedKnownTerms = uniqueSortedTerms(runtimeSnapshot.preserveTerms);
    const QStringList allowedKnownTerms = filterAllowedLatinTerms(runtimeSnapshot.allowedLatinTerms
                                                                  + allowedLatinTerms);

    QRegularExpressionMatchIterator it = kLatinTokenPattern.globalMatch(sourceText);
    while (it.hasNext())
    {
        const QString token = it.next().captured(0).trimmed();
        if (!tokenLooksPotentiallyImportant(token))
        {
            continue;
        }

        if (containsComparableTerm(protectedKnownTerms, token)
            || containsComparableTerm(preservedKnownTerms, token)
            || containsComparableTerm(allowedKnownTerms, token))
        {
            continue;
        }

        const QString normalized = Utility::normalizeComparableText(token);
        if (normalized.isEmpty() || seen.contains(normalized))
        {
            continue;
        }

        seen.insert(normalized);
        candidates.append(token);
    }

    return uniqueSortedTerms(candidates);
}

bool GameContextOrchestrator::shouldAttemptAi() const
{
    return m_backgroundIntelligence.isAvailable();
}

bool GameContextOrchestrator::shouldActivateGenericGame(const GameDetectionResult &detection,
                                                        const GameRegistryMatch &match) const
{
    Q_UNUSED(match);

    if (!detection.isValid()
        || detection.processId == 0
        || detection.windowHandle == 0
        || !detection.windowRect.isValid())
    {
        return false;
    }

    const QString executablePath = detection.executablePath.trimmed();
    if (executablePath.isEmpty())
    {
        return false;
    }

    const QString processName = QFileInfo(executablePath).fileName().trimmed();
    if (isSelfExecutablePath(executablePath) || isKnownNonGameProcessName(processName))
    {
        return false;
    }

    return !genericGameIdForExecutablePath(executablePath).isEmpty();
}

bool GameContextOrchestrator::shouldWaitForStableLocalCandidate(const GameDetectionResult &detection,
                                                                const GameRegistryMatch &match,
                                                                const QString &candidateKey,
                                                                const QString &reason)
{
    if (candidateKey.trimmed().isEmpty())
    {
        logLocalDetectionEvent(QStringLiteral("LG_GAME_DETECT_REJECT"),
                               detection,
                               match.isValid() ? match.confidence : detection.confidence,
                               QStringLiteral("empty_candidate_key"));
        return true;
    }

    const QDateTime nowUtc = QDateTime::currentDateTimeUtc();
    if (candidateKey != m_pendingStableCandidateKey)
    {
        m_pendingStableCandidateKey = candidateKey;
        m_pendingStableDetection = detection;
        m_pendingStableMatch = match;
        m_pendingStableFirstSeenAt = nowUtc;
        logLocalDetectionEvent(QStringLiteral("LG_GAME_DETECT_CANDIDATE"),
                               detection,
                               match.isValid() ? match.confidence : detection.confidence,
                               QStringLiteral("%1:first_seen").arg(reason));
        return true;
    }

    const qint64 stableForMs = m_pendingStableFirstSeenAt.isValid()
        ? m_pendingStableFirstSeenAt.msecsTo(nowUtc)
        : 0;
    m_pendingStableDetection = detection;
    m_pendingStableMatch = match;

    if (stableForMs < kLocalDetectionStableMs)
    {
        logLocalDetectionEvent(QStringLiteral("LG_GAME_DETECT_CANDIDATE"),
                               detection,
                               match.isValid() ? match.confidence : detection.confidence,
                               QStringLiteral("%1:stable_for_%2ms").arg(reason, QString::number(stableForMs)));
        return true;
    }

    logLocalDetectionEvent(QStringLiteral("LG_GAME_DETECT_STABLE"),
                           detection,
                           match.isValid() ? match.confidence : detection.confidence,
                           QStringLiteral("%1:stable_for_%2ms").arg(reason, QString::number(stableForMs)));
    return false;
}

void GameContextOrchestrator::activateGame(const GameRegistryMatch &match, const QString &sourceLabel)
{
    QString profileError;
    const GameProfile *profile = m_profileManager.activateProfile(match.gameId, &profileError);
    if (profile == nullptr && !profileError.trimmed().isEmpty())
    {
        logWarning(kGameContextCategory,
                   QStringLiteral("Profile load failed for %1: %2").arg(match.gameId, profileError));
    }

    const GameContextSnapshot before = m_activeSnapshot;

    m_activeSnapshot.activeGameId = match.gameId;
    m_activeSnapshot.activeGameDisplayName = match.displayName;
    m_activeSnapshot.contextSource = sourceLabel;
    m_activeSnapshot.profileLoaded = profile != nullptr;
    m_activeSnapshot.detectionConfidence = qBound(0.0, match.confidence, 1.0);
    m_activeSnapshot.detectedAt = m_lastDetection.detectedAt;
    m_activeSnapshot.targetProcessId = m_lastDetection.processId;
    m_activeSnapshot.targetExecutablePath = m_lastDetection.executablePath.trimmed();
    m_activeSnapshot.targetWindowHandle = m_lastDetection.windowHandle;
    m_activeSnapshot.targetWindowRect = m_lastDetection.windowRect;
    m_lastStrongContextAt = QDateTime::currentDateTimeUtc();

    if (profile != nullptr)
    {
        const RuntimeTermSnapshot existingRuntimeSnapshot = m_runtimeMemory.snapshotForGame(match.gameId);
        if (shouldSeedRuntimeMemory(existingRuntimeSnapshot))
        {
            m_runtimeMemory.observeProtectedTerms(match.gameId, profile->contextProtectedTerms(), 0.98);
            m_runtimeMemory.observePreserveTerms(match.gameId, profile->contextPreserveTerms(), 0.98);
            m_runtimeMemory.observeAllowedLatinTerms(match.gameId, profile->mergedAllowedLatinTerms(), 0.98);
        }
    }

    rebuildActiveSnapshot();
    const bool changed = !snapshotsEquivalent(before, m_activeSnapshot);

    if (changed)
    {
        logInfo(kGameContextCategory,
                QStringLiteral("Active game set to %1 (%2).")
                    .arg(m_activeSnapshot.activeGameDisplayName, m_activeSnapshot.contextSource));
        emit activeContextChanged(m_activeSnapshot);
    }
}

void GameContextOrchestrator::activateGenericGame(const GameDetectionResult &detection)
{
    const QString executablePath = detection.executablePath.trimmed();
    const QString gameId = genericGameIdForExecutablePath(executablePath);
    const QString displayName = humanReadableIdentityName(preferredExecutableIdentityName(executablePath));
    if (gameId.isEmpty() || displayName.isEmpty())
    {
        return;
    }

    m_profileManager.clearActiveProfile();

    const GameContextSnapshot before = m_activeSnapshot;

    m_activeSnapshot.activeGameId = gameId;
    m_activeSnapshot.activeGameDisplayName = displayName;
    m_activeSnapshot.contextSource = QStringLiteral("local-generic");
    m_activeSnapshot.profileLoaded = false;
    m_activeSnapshot.detectionConfidence = qBound(0.0, detection.confidence, 1.0);
    m_activeSnapshot.detectedAt = detection.detectedAt.isValid()
        ? detection.detectedAt
        : m_lastDetection.detectedAt;
    m_activeSnapshot.targetProcessId = detection.processId;
    m_activeSnapshot.targetExecutablePath = executablePath;
    m_activeSnapshot.targetWindowHandle = detection.windowHandle;
    m_activeSnapshot.targetWindowRect = detection.windowRect;
    m_lastStrongContextAt = QDateTime::currentDateTimeUtc();

    rebuildActiveSnapshot();
    const bool changed = !snapshotsEquivalent(before, m_activeSnapshot);

    if (changed)
    {
        logInfo(kGameContextCategory,
                QStringLiteral("Active game set to %1 (%2).")
                    .arg(m_activeSnapshot.activeGameDisplayName, m_activeSnapshot.contextSource));
        emit activeContextChanged(m_activeSnapshot);
    }
}

void GameContextOrchestrator::refreshHeldContext(const GameDetectionResult &detection,
                                                 const GameRegistryMatch &match,
                                                 const QString &sourceLabel)
{
    if (m_activeSnapshot.activeGameId.trimmed().isEmpty())
    {
        return;
    }

    const GameContextSnapshot before = m_activeSnapshot;
    const QDateTime nowUtc = QDateTime::currentDateTimeUtc();
    const bool contradictoryMatch = isContradictoryMatch(m_activeSnapshot, match);
    const qint64 holdWindowMs = contradictoryMatch ? kWeakContradictionGraceMs : kHeldContextGraceMs;
    const qint64 ageMs = contextAgeMs(m_lastStrongContextAt, nowUtc);

    m_activeSnapshot.contextSource = contradictoryMatch
        ? QStringLiteral("holding:contradictory")
        : sourceLabel;
    m_activeSnapshot.detectionConfidence = decayedHeldConfidence(before.detectionConfidence, ageMs, holdWindowMs);
    m_activeSnapshot.detectedAt = detection.detectedAt.isValid() ? detection.detectedAt : before.detectedAt;

    const bool sameGameIdentity = match.isValid()
        && match.gameId.compare(before.activeGameId, Qt::CaseInsensitive) == 0;
    if (sameGameIdentity && detection.processId != 0)
    {
        m_activeSnapshot.targetProcessId = detection.processId;
    }
    if (sameGameIdentity && !detection.executablePath.trimmed().isEmpty())
    {
        m_activeSnapshot.targetExecutablePath = detection.executablePath.trimmed();
    }
    m_activeSnapshot.targetWindowHandle = 0;
    m_activeSnapshot.targetWindowRect = QRect();

    if (!snapshotsEquivalent(before, m_activeSnapshot))
    {
        emit activeContextChanged(m_activeSnapshot);
    }
}

bool GameContextOrchestrator::shouldHoldActiveContext(const GameDetectionResult &detection,
                                                      const GameRegistryMatch &match) const
{
    if (m_activeSnapshot.activeGameId.trimmed().isEmpty() || !m_lastStrongContextAt.isValid())
    {
        return false;
    }

    const bool contradictoryMatch = isContradictoryMatch(m_activeSnapshot, match);
    const qint64 holdWindowMs = contradictoryMatch ? kWeakContradictionGraceMs : kHeldContextGraceMs;
    const qint64 ageMs = contextAgeMs(m_lastStrongContextAt, QDateTime::currentDateTimeUtc());
    if (ageMs >= holdWindowMs)
    {
        return false;
    }

    if (!detection.isValid())
    {
        return true;
    }

    if (!match.isValid())
    {
        return true;
    }

    return true;
}

void GameContextOrchestrator::clearActiveGame(const QString &sourceLabel)
{
    if (m_activeSnapshot.activeGameId.isEmpty() && m_activeSnapshot.contextSource == sourceLabel)
    {
        return;
    }

    if (!m_activeSnapshot.activeGameId.isEmpty())
    {
        logInfo(kGameContextCategory,
                QStringLiteral("Cleared active game context (%1).").arg(sourceLabel));
    }

    m_profileManager.clearActiveProfile();
    m_lastStrongContextAt = QDateTime{};

    GameContextSnapshot clearedSnapshot;
    clearedSnapshot.contextSource = sourceLabel;
    m_activeSnapshot = clearedSnapshot;
    emit activeContextChanged(m_activeSnapshot);
}

void GameContextOrchestrator::rebuildActiveSnapshot()
{
    const GameProfile *profile = m_profileManager.activeProfile();
    const RuntimeTermSnapshot runtimeSnapshot = m_runtimeMemory.snapshotForGame(m_activeSnapshot.activeGameId);

    QStringList protectedTerms = runtimeSnapshot.protectedTerms;
    QStringList preserveTerms = runtimeSnapshot.preserveTerms;
    QStringList allowedLatinTerms = runtimeSnapshot.allowedLatinTerms;

    if (profile != nullptr)
    {
        protectedTerms += profile->contextProtectedTerms();
        preserveTerms += profile->contextPreserveTerms();
        allowedLatinTerms += profile->mergedAllowedLatinTerms();
        m_activeSnapshot.profileSupportTier = profile->supportTier;
        m_activeSnapshot.profileQualityLabel = profile->profileQualityLabel;
        m_activeSnapshot.profileVersion = profile->profileVersion;
        m_activeSnapshot.recommendedMode = profile->recommendedMode;
        m_activeSnapshot.speakerAliases = profile->speakerAliases;
        if (m_activeSnapshot.activeGameDisplayName.trimmed().isEmpty())
        {
            m_activeSnapshot.activeGameDisplayName = profile->displayName;
        }
    }
    else
    {
        m_activeSnapshot.profileSupportTier.clear();
        m_activeSnapshot.profileQualityLabel.clear();
        m_activeSnapshot.profileVersion.clear();
        m_activeSnapshot.recommendedMode.clear();
        m_activeSnapshot.speakerAliases.clear();
    }

    m_activeSnapshot.protectedTerms = uniqueSortedTerms(protectedTerms);
    m_activeSnapshot.preserveTerms = uniqueSortedTerms(preserveTerms);
    m_activeSnapshot.allowedLatinTerms = filterAllowedLatinTerms(allowedLatinTerms);
    m_activeSnapshot.profileLoaded = profile != nullptr;
}

bool GameContextOrchestrator::isCurrentSessionGeneration(const quint64 generation) const
{
    return generation == m_sessionGeneration;
}














