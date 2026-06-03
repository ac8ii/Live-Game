#include "context/quest_help_service.h"

#include <QCryptographicHash>
#include <QMetaObject>
#include <QRegularExpression>
#include <QSet>
#include <QTimer>
#include <QUuid>

#include "core/logging.h"
#include "core/openai_model_config.h"
#include "core/utility.h"

namespace
{

QString defaultQuestHelpModel()
{
    return activeOpenAiTextModelOrDesired();
}

constexpr int kQuestHelpMaxContextLines = 4;
constexpr int kQuestHelpMaxContextLineLength = 140;
const QSet<QString> kIncompleteTitleTailTokens{
    QStringLiteral("and"),
    QStringLiteral("or"),
    QStringLiteral("of"),
    QStringLiteral("the"),
    QStringLiteral("to"),
    QStringLiteral("for"),
    QStringLiteral("with"),
    QStringLiteral("in"),
    QStringLiteral("at"),
    QStringLiteral("from"),
    QStringLiteral("into"),
    QStringLiteral("onto"),
    QStringLiteral("upon"),
    QStringLiteral("within"),
    QStringLiteral("inside"),
    QStringLiteral("outside"),
    QStringLiteral("و"),
    QStringLiteral("في"),
    QStringLiteral("من"),
    QStringLiteral("إلى"),
    QStringLiteral("الى")
};

const QSet<QString> kMenuNoiseTokens{
    QStringLiteral("quest"),
    QStringLiteral("quests"),
    QStringLiteral("world"),
    QStringLiteral("mission"),
    QStringLiteral("missions"),
    QStringLiteral("commission"),
    QStringLiteral("commissions"),
    QStringLiteral("reward"),
    QStringLiteral("rewards"),
    QStringLiteral("map"),
    QStringLiteral("event"),
    QStringLiteral("events"),
    QStringLiteral("details"),
    QStringLiteral("navigation"),
    QStringLiteral("navigate"),
    QStringLiteral("track"),
    QStringLiteral("tracked"),
    QStringLiteral("reputation"),
    QStringLiteral("guide"),
    QStringLiteral("guides")
};
const QSet<QString> kEnglishObjectiveLeadVerbs{
    QStringLiteral("talk"),
    QStringLiteral("speak"),
    QStringLiteral("meet"),
    QStringLiteral("go"),
    QStringLiteral("head"),
    QStringLiteral("reach"),
    QStringLiteral("travel"),
    QStringLiteral("proceed"),
    QStringLiteral("visit"),
    QStringLiteral("return"),
    QStringLiteral("report"),
    QStringLiteral("follow"),
    QStringLiteral("collect"),
    QStringLiteral("gather"),
    QStringLiteral("pick"),
    QStringLiteral("obtain"),
    QStringLiteral("get"),
    QStringLiteral("bring"),
    QStringLiteral("deliver"),
    QStringLiteral("use"),
    QStringLiteral("open"),
    QStringLiteral("activate"),
    QStringLiteral("turn"),
    QStringLiteral("investigate"),
    QStringLiteral("inspect"),
    QStringLiteral("examine"),
    QStringLiteral("check"),
    QStringLiteral("explore"),
    QStringLiteral("find"),
    QStringLiteral("look"),
    QStringLiteral("search"),
    QStringLiteral("seek"),
    QStringLiteral("locate"),
    QStringLiteral("defeat"),
    QStringLiteral("kill"),
    QStringLiteral("slay"),
    QStringLiteral("eliminate"),
    QStringLiteral("destroy"),
    QStringLiteral("complete"),
    QStringLiteral("enter"),
    QStringLiteral("unlock"),
    QStringLiteral("rescue"),
    QStringLiteral("assist"),
    QStringLiteral("help")
};
const QSet<QString> kArabicObjectiveLeadVerbs{
    QStringLiteral("تحدث"),
    QStringLiteral("تكلم"),
    QStringLiteral("قابل"),
    QStringLiteral("التق"),
    QStringLiteral("اذهب"),
    QStringLiteral("توجه"),
    QStringLiteral("اتجه"),
    QStringLiteral("ارجع"),
    QStringLiteral("عد"),
    QStringLiteral("اتبع"),
    QStringLiteral("اجمع"),
    QStringLiteral("احصل"),
    QStringLiteral("أحضر"),
    QStringLiteral("احضر"),
    QStringLiteral("سلم"),
    QStringLiteral("سلّم"),
    QStringLiteral("استخدم"),
    QStringLiteral("افتح"),
    QStringLiteral("فعل"),
    QStringLiteral("فعّل"),
    QStringLiteral("تحقق"),
    QStringLiteral("افحص"),
    QStringLiteral("استكشف"),
    QStringLiteral("ابحث"),
    QStringLiteral("اعثر"),
    QStringLiteral("اهزم"),
    QStringLiteral("اقتل"),
    QStringLiteral("دمر"),
    QStringLiteral("دمّر"),
    QStringLiteral("أكمل"),
    QStringLiteral("اكمل"),
    QStringLiteral("ادخل"),
    QStringLiteral("ساعد"),
    QStringLiteral("أنقذ"),
    QStringLiteral("انقذ")
};

bool titleLooksIncomplete(const QString &text);
bool looksObjectivePlausible(const QString &text);

int wordCount(const QString &text)
{
    const QString normalized = Utility::normalizeDisplayText(text);
    return normalized.isEmpty() ? 0 : normalized.count(QLatin1Char(' ')) + 1;
}

bool containsAnyLetter(const QString &text)
{
    static const QRegularExpression pattern(QStringLiteral("[\\p{L}]"));
    return pattern.match(text).hasMatch();
}

int alphaCount(const QString &text)
{
    int count = 0;
    for (const QChar ch : text)
    {
        if (ch.isLetter())
        {
            ++count;
        }
    }
    return count;
}

int digitCount(const QString &text)
{
    int count = 0;
    for (const QChar ch : text)
    {
        if (ch.isDigit())
        {
            ++count;
        }
    }
    return count;
}

bool looksLikeDistanceNoise(const QString &text)
{
    const QString normalized = Utility::normalizeDisplayText(text);
    if (normalized.isEmpty())
    {
        return false;
    }

    static const QRegularExpression compactPattern(QStringLiteral("^\\d{2,6}\\s*(?:m|km|ft|yd)$"),
                                                   QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression embeddedPattern(QStringLiteral("^\\d{2,6}[A-Za-z]$"));
    return compactPattern.match(normalized).hasMatch() || embeddedPattern.match(normalized).hasMatch();
}

bool looksLikeMenuNoiseText(const QString &text)
{
    const QString normalized = Utility::normalizeComparableText(text);
    if (normalized.isEmpty())
    {
        return false;
    }

    if (kMenuNoiseTokens.contains(normalized))
    {
        return true;
    }
    if (normalized == QStringLiteral("world quests")
        || normalized == QStringLiteral("quest list")
        || normalized == QStringLiteral("event details")
        || normalized == QStringLiteral("mission list"))
    {
        return true;
    }
    return false;
}

bool looksTitleLikePhrase(const QString &text)
{
    const QString normalized = Utility::normalizeDisplayText(text);
    const QStringList words = normalized.split(QRegularExpression(QStringLiteral("\\s+")), Qt::SkipEmptyParts);
    if (words.isEmpty() || words.size() > 8)
    {
        return false;
    }

    int titleCaseWords = 0;
    for (const QString &word : words)
    {
        if (!word.isEmpty() && word.front().isUpper())
        {
            ++titleCaseWords;
        }
    }
    return titleCaseWords >= qMax(2, words.size() - 1);
}

bool looksQuestTitlePlausible(const QString &text)
{
    const QString normalized = Utility::normalizeDisplayText(text);
    if (normalized.isEmpty())
    {
        return false;
    }
    if (looksLikeDistanceNoise(normalized) || looksLikeMenuNoiseText(normalized))
    {
        return false;
    }
    if (!containsAnyLetter(normalized))
    {
        return false;
    }

    const int letters = alphaCount(normalized);
    const int digits = digitCount(normalized);
    if (letters <= 1 || digits > letters)
    {
        return false;
    }

    if (normalized.size() < 3)
    {
        return false;
    }

    return !titleLooksIncomplete(normalized);
}

QString betterObjectiveCandidate(const QString &primary, const QString &raw)
{
    const QString normalizedPrimary = Utility::normalizeDisplayText(primary);
    const QString normalizedRaw = Utility::normalizeDisplayText(raw);
    if (normalizedRaw.isEmpty())
    {
        return normalizedPrimary;
    }

    const bool primaryPlausible = looksObjectivePlausible(normalizedPrimary);
    const bool rawPlausible = looksObjectivePlausible(normalizedRaw);
    if (primaryPlausible && !rawPlausible)
    {
        return normalizedPrimary;
    }
    if (!primaryPlausible && rawPlausible)
    {
        return normalizedRaw;
    }

    const QString comparablePrimary = Utility::normalizeComparableText(normalizedPrimary);
    const QString comparableRaw = Utility::normalizeComparableText(normalizedRaw);
    if (normalizedPrimary.isEmpty() && rawPlausible)
    {
        return normalizedRaw;
    }

    return normalizedPrimary;
}

bool objectiveHasLeadingActionVerb(const QString &text)
{
    const QString normalized = Utility::normalizeDisplayText(text);
    const QStringList words = normalized.split(QRegularExpression(QStringLiteral("\\s+")), Qt::SkipEmptyParts);
    if (words.isEmpty())
    {
        return false;
    }

    QString lead = words.front();
    lead.remove(QRegularExpression(QStringLiteral("^[^\\p{L}]+|[^\\p{L}]+$")));
    if (lead.isEmpty())
    {
        return false;
    }

    const QString comparableLead = Utility::normalizeComparableText(lead);
    if (kEnglishObjectiveLeadVerbs.contains(comparableLead))
    {
        return true;
    }

    for (const QString &verb : kArabicObjectiveLeadVerbs)
    {
        if (lead.compare(verb, Qt::CaseInsensitive) == 0)
        {
            return true;
        }
    }

    return false;
}

bool looksObjectivePlausible(const QString &text)
{
    const QString normalized = Utility::normalizeDisplayText(text);
    if (normalized.isEmpty())
    {
        return false;
    }
    if (looksLikeDistanceNoise(normalized) || looksLikeMenuNoiseText(normalized))
    {
        return false;
    }
    if (!containsAnyLetter(normalized))
    {
        return false;
    }

    const QStringList words = normalized.split(QRegularExpression(QStringLiteral("\\s+")), Qt::SkipEmptyParts);
    if (words.isEmpty())
    {
        return false;
    }
    if (titleLooksIncomplete(normalized))
    {
        return false;
    }
    if (looksTitleLikePhrase(normalized) && !objectiveHasLeadingActionVerb(normalized))
    {
        return false;
    }

    const int letters = alphaCount(normalized);
    const int digits = digitCount(normalized);
    if (letters <= 2 || digits > letters)
    {
        return false;
    }

    return objectiveHasLeadingActionVerb(normalized) || words.size() >= 4;
}

bool isSupportedQuestHelpScreenMode(const QuestScreenMode mode)
{
    return mode == QuestScreenMode::QuestJournal
        || mode == QuestScreenMode::QuestDetailsPanel
        || mode == QuestScreenMode::MenuSidePanel
        || mode == QuestScreenMode::GenericTextPanel;
}

bool titleLooksIncomplete(const QString &text)
{
    const QString normalized = Utility::normalizeDisplayText(text);
    if (normalized.isEmpty())
    {
        return false;
    }

    if (normalized.endsWith(QLatin1Char('-'))
        || normalized.endsWith(QLatin1Char(':'))
        || normalized.endsWith(QLatin1Char('/'))
        || normalized.endsWith(QLatin1Char('&')))
    {
        return true;
    }

    const QStringList words = normalized.split(QRegularExpression(QStringLiteral("\\s+")), Qt::SkipEmptyParts);
    if (words.isEmpty())
    {
        return false;
    }

    QString lastWord = words.back();
    lastWord.remove(QRegularExpression(QStringLiteral("^[^\\p{L}\\p{N}]+|[^\\p{L}\\p{N}]+$")));
    if (lastWord.isEmpty())
    {
        return true;
    }

    return kIncompleteTitleTailTokens.contains(lastWord.toCaseFolded());
}

QString bestQuestTitleText(const QuestOcrEvidence &evidence)
{
    const QString primary = Utility::normalizeDisplayText(evidence.questTitle);
    const QString raw = Utility::normalizeDisplayText(evidence.rawQuestTitle);
    const bool primaryIncomplete = titleLooksIncomplete(primary);
    const bool rawIncomplete = titleLooksIncomplete(raw);
    const QString normalizedLocation = Utility::normalizeDisplayText(evidence.location);
    const QString normalizedObjective = Utility::normalizeDisplayText(evidence.objective);

    if (!raw.isEmpty())
    {
        const QString normalizedPrimary = Utility::normalizeComparableText(primary);
        const QString normalizedRaw = Utility::normalizeComparableText(raw);
        const bool rawLooksPolluted = raw.contains(QLatin1Char('\n'))
            || raw.contains(QStringLiteral(" O "))
            || raw.contains(QLatin1Char(','))
            || raw.contains(QStringLiteral(" - "))
            || (!normalizedLocation.isEmpty() && raw.contains(normalizedLocation, Qt::CaseInsensitive));
        const bool rawMatchesOtherField =
            (!normalizedLocation.isEmpty()
             && QuestObjectiveExtractor::looksEquivalent(normalizedRaw,
                                                         Utility::normalizeComparableText(normalizedLocation)))
            || (!normalizedObjective.isEmpty()
                && QuestObjectiveExtractor::looksEquivalent(normalizedRaw,
                                                            Utility::normalizeComparableText(normalizedObjective)));
        const bool rawPlausible = looksQuestTitlePlausible(raw)
            && wordCount(raw) <= 9
            && !rawMatchesOtherField;
        const bool rawLooksMoreComplete = !rawLooksPolluted
            && rawPlausible
            && (primary.isEmpty()
                || (primaryIncomplete && !rawIncomplete)
                || (normalizedPrimary.size() >= 8
                    && normalizedRaw.startsWith(normalizedPrimary)
                    && raw.size() >= primary.size() + 3));
        if (rawLooksMoreComplete)
        {
            return raw;
        }
    }

    return primary;
}

QString bestObjectiveText(const QuestOcrEvidence &evidence)
{
    return betterObjectiveCandidate(evidence.objective, evidence.rawObjective);
}

QString captureCacheKeyForFields(const QString &gameId,
                                 const QString &questScreenImageHash,
                                 const QString &visibleTextHint)
{
    QByteArray payload;
    payload.append(Utility::normalizeComparableText(gameId).toUtf8());
    payload.append('\n');
    payload.append(Utility::normalizeComparableText(questScreenImageHash).toUtf8());
    payload.append('\n');
    payload.append(Utility::normalizeComparableText(visibleTextHint).toUtf8());
    return QString::fromLatin1(QCryptographicHash::hash(payload, QCryptographicHash::Sha256).toHex());
}

const QRegularExpression kQuestFieldLatinPattern(QStringLiteral("[A-Za-z]"));
const QRegularExpression kQuestFieldArabicPattern(QStringLiteral("[\\p{Script=Arabic}]"));

int questResultModeRank(const QuestHelpResultMode mode)
{
    switch (mode)
    {
    case QuestHelpResultMode::FullStructuredSuccess:
        return 4;
    case QuestHelpResultMode::PartialStructuredSuccess:
        return 3;
    case QuestHelpResultMode::GroundedFallbackSuccess:
        return 2;
    case QuestHelpResultMode::HardFailure:
        return 1;
    case QuestHelpResultMode::None:
        break;
    }

    return 0;
}

int questResultQualityTierRank(const QuestHelpQualityTier tier)
{
    switch (tier)
    {
    case QuestHelpQualityTier::TierA:
        return 3;
    case QuestHelpQualityTier::TierB:
        return 2;
    case QuestHelpQualityTier::TierC:
        return 1;
    case QuestHelpQualityTier::None:
        break;
    }

    return 0;
}

QString normalizedQuestField(const QString &text)
{
    return Utility::normalizeDisplayText(text);
}

bool questFieldHasMixedScripts(const QString &text)
{
    const QString normalized = normalizedQuestField(text);
    if (normalized.isEmpty())
    {
        return false;
    }

    return kQuestFieldLatinPattern.match(normalized).hasMatch()
        && kQuestFieldArabicPattern.match(normalized).hasMatch();
}

QString questResultTitle(const QuestHelpResult &result)
{
    const QString translatedTitle = normalizedQuestField(result.questTitleArabic);
    if (!translatedTitle.isEmpty())
    {
        return translatedTitle;
    }

    const QString originalTitle = normalizedQuestField(result.questTitle);
    if (!originalTitle.isEmpty())
    {
        return originalTitle;
    }

    return normalizedQuestField(result.selectedQuestTitle);
}

QString questResultObjective(const QuestHelpResult &result)
{
    const QString translatedObjective = normalizedQuestField(result.currentObjectiveArabic);
    if (!translatedObjective.isEmpty())
    {
        return translatedObjective;
    }

    const QString originalObjective = normalizedQuestField(result.objectiveText);
    if (!originalObjective.isEmpty())
    {
        return originalObjective;
    }

    return normalizedQuestField(result.selectedObjective);
}

QString questResultDescription(const QuestHelpResult &result)
{
    const QString translatedDescription = normalizedQuestField(result.descriptionArabic);
    if (!translatedDescription.isEmpty())
    {
        return translatedDescription;
    }

    const QString originalDescription = normalizedQuestField(result.descriptionText);
    if (!originalDescription.isEmpty())
    {
        return originalDescription;
    }

    return normalizedQuestField(result.selectedDescription);
}

QString questResultExplanation(const QuestHelpResult &result)
{
    const QString explanation = normalizedQuestField(result.shortExplanationArabic);
    if (!explanation.isEmpty())
    {
        return explanation;
    }

    return normalizedQuestField(result.briefContextArabic);
}

int questStructuredFieldCount(const QuestHelpResult &result)
{
    int count = 0;
    if (!questResultTitle(result).isEmpty())
    {
        ++count;
    }
    if (!questResultObjective(result).isEmpty())
    {
        ++count;
    }
    if (!questResultDescription(result).isEmpty())
    {
        ++count;
    }
    if (!questResultExplanation(result).isEmpty())
    {
        ++count;
    }
    return count;
}

int questResultStrengthScore(const QuestHelpResult &result)
{
    if (!result.success)
    {
        return -1000;
    }

    const QString title = questResultTitle(result);
    const QString objective = questResultObjective(result);
    const QString description = questResultDescription(result);
    const QString explanation = questResultExplanation(result);

    int score = questResultModeRank(result.resultMode) * 100;
    score += questResultQualityTierRank(result.qualityTier) * 25;
    score += title.isEmpty() ? 0 : 20;
    score += objective.isEmpty() ? 0 : 28;
    score += description.isEmpty() ? 0 : 30;
    score += explanation.isEmpty() ? 0 : 18;

    if (result.usedGroundedFallback)
    {
        score -= 8;
    }
    if (questFieldHasMixedScripts(title))
    {
        score -= 8;
    }
    if (questFieldHasMixedScripts(objective))
    {
        score -= 16;
    }
    if (questFieldHasMixedScripts(description))
    {
        score -= 18;
    }
    if (questFieldHasMixedScripts(explanation))
    {
        score -= 16;
    }
    if (questSemanticFieldsLookEquivalent(objective, description))
    {
        score -= 28;
    }
    if (questSemanticFieldsLookEquivalent(description, explanation))
    {
        score -= 24;
    }
    if (questSemanticFieldsLookEquivalent(objective, explanation))
    {
        score -= 18;
    }

    return score;
}

bool shouldReplaceCachedQuestResult(const QuestHelpResult &current,
                                    const QuestHelpResult &incoming,
                                    QString *reason = nullptr)
{
    if (!current.success)
    {
        return true;
    }

    const int currentScore = questResultStrengthScore(current);
    const int incomingScore = questResultStrengthScore(incoming);
    if (incomingScore > currentScore)
    {
        return true;
    }
    if (incomingScore < currentScore)
    {
        if (reason != nullptr)
        {
            *reason = QStringLiteral("lower_quality_cached_result");
        }
        return false;
    }

    if (questStructuredFieldCount(incoming) < questStructuredFieldCount(current)
        || (!questResultTitle(current).isEmpty() && questResultTitle(incoming).isEmpty())
        || (!questResultObjective(current).isEmpty() && questResultObjective(incoming).isEmpty())
        || (!questResultDescription(current).isEmpty() && questResultDescription(incoming).isEmpty()))
    {
        if (reason != nullptr)
        {
            *reason = QStringLiteral("equal_quality_missing_structured_fields");
        }
        return false;
    }

    return true;
}

} // namespace

QuestHelpService::QuestHelpService(QObject *parent)
    : QObject(parent)
{
    qRegisterMetaType<QuestHelpFailureReason>();
    qRegisterMetaType<QuestHelpResultMode>();
    qRegisterMetaType<QuestHelpQualityTier>();
    qRegisterMetaType<QuestHelpRequest>();
    qRegisterMetaType<QuestHelpResult>();
}

QuestHelpService::~QuestHelpService()
{
    stop();
}

bool QuestHelpService::isAvailable() const
{
    return !m_apiKey.trimmed().isEmpty();
}

QString QuestHelpService::requestQuestHelp(const QuestOcrEvidence &evidence,
                                           const QStringList &contextLines)
{
    const QString requestId = requestIdForEvidence(evidence).isEmpty()
        ? QUuid::createUuid().toString(QUuid::WithoutBraces)
        : requestIdForEvidence(evidence);
    const QStringList normalizedLines = normalizedContextLines(contextLines);
    const QString layout = QuestObjectiveExtractor::screenModeName(evidence.screenMode);

    QuestHelpResult result;
    result.requestId = requestId;
    result.autoTriggered = requestId.startsWith(QStringLiteral("quest_auto_"));
    result.gameId = evidence.gameId.trimmed();
    result.gameTitle = evidence.gameTitle.trimmed();
    result.questTitle = Utility::normalizeDisplayText(bestQuestTitleText(evidence));
    result.objectiveText = Utility::normalizeDisplayText(bestObjectiveText(evidence));
    result.locationText = sanitizedLocationText(evidence.location, result.objectiveText);
    result.descriptionText = Utility::normalizeDisplayText(evidence.description);
    result.questStableSignature = evidence.provisionalQuestStableSignature.trimmed();
    result.questSignature = evidence.provisionalQuestSignature.trimmed();
    result.completedAt = QDateTime::currentDateTimeUtc();
    result.cacheKey = cacheKeyForEvidence(evidence, normalizedLines);
    const QString reuseKey = reuseKeyForRequest(result.questSignature, result.cacheKey);

    const bool hadInflightBeforeExpire = m_inFlightRequests.contains(reuseKey);
    expireInflightRequests(QDateTime::currentDateTimeUtc());
    const bool restartingExpiredInflight = hadInflightBeforeExpire && !m_inFlightRequests.contains(reuseKey);

    m_requestTemplates.insert(result.requestId, result);

    if (result.gameTitle.isEmpty())
    {
        result.failureReason = QuestHelpFailureReason::InvalidResponse;
        result.resultMode = QuestHelpResultMode::HardFailure;
        result.error = QStringLiteral("app_game_not_latched");
        transitionRequestState(result.requestId,
                               QuestHelpFlowState::ExplanationFailed,
                               QStringLiteral("gating_failed"),
                               result.error,
                               result.cacheKey,
                               layout,
                               result.gameId);
        logWarning(QStringLiteral("QuestHelp"),
                   QStringLiteral("request_finished component='QuestHelpService' requestId='%1' gameId='%2' success=false stage='service' reason='%3'")
                       .arg(result.requestId, result.gameId, result.error));
        emitImmediateResult(result);
        return result.requestId;
    }

    if (evidence.questScreenImagePng.isEmpty()
        || evidence.questScreenImageHash.trimmed().isEmpty()
        || !evidence.captureRect.isValid())
    {
        result.failureReason = QuestHelpFailureReason::InsufficientContext;
        result.resultMode = QuestHelpResultMode::HardFailure;
        result.error = evidence.rejectionReason.trimmed().isEmpty()
            ? QStringLiteral("quest_evidence_too_weak")
            : evidence.rejectionReason.trimmed();
        transitionRequestState(result.requestId,
                               QuestHelpFlowState::OcrRejected,
                               QStringLiteral("ocr_rejected"),
                               result.error,
                               result.cacheKey,
                               layout,
                               result.gameId);
        logWarning(QStringLiteral("QuestHelp"),
                   QStringLiteral("reject_pre_model component='QuestHelpService' requestId='%1' gameId='%2' layout='%3' family='%4' cacheKey='%5' hash='%6' visible_hint_len=%7 reason='%8'")
                       .arg(result.requestId,
                            result.gameId,
                            layout,
                            evidence.regionFamilyId,
                            result.cacheKey,
                            evidence.questScreenImageHash,
                            QString::number(evidence.visibleTextHint.size()),
                            result.error));
        logWarning(QStringLiteral("QuestHelp"),
                   QStringLiteral("request_finished component='QuestHelpService' requestId='%1' gameId='%2' success=false stage='service' reason='%3'")
                       .arg(result.requestId, result.gameId, result.error));
        emitImmediateResult(result);
        return result.requestId;
    }
    if (!evidence.valid)
    {
        logInfo(QStringLiteral("QuestHelp"),
                QStringLiteral("weak_ocr_image_accepted component='QuestHelpService' requestId='%1' gameId='%2' reason='%3' image_bytes=%4")
                    .arg(result.requestId,
                         result.gameId,
                         evidence.rejectionReason.trimmed().isEmpty()
                             ? QStringLiteral("local_ocr_weak")
                             : evidence.rejectionReason.trimmed(),
                         QString::number(evidence.questScreenImagePng.size())));
    }

    const auto cachedIt = m_cache.constFind(result.cacheKey);
    if (cachedIt != m_cache.cend())
    {
        QuestHelpResult cached = cachedIt.value();
        cached.requestId = result.requestId;
        cached.cacheKey = result.cacheKey;
        cached.questStableSignature = result.questStableSignature;
        cached.autoTriggered = result.autoTriggered;
        cached.fromCache = true;
        cached.completedAt = QDateTime::currentDateTimeUtc();
        transitionRequestState(cached.requestId,
                               QuestHelpFlowState::DisplayingResult,
                               QStringLiteral("explanation_ready"),
                               QStringLiteral("cache_hit"),
                               cached.cacheKey,
                               layout,
                               cached.gameId);
        logInfo(QStringLiteral("QuestHelp"),
                QStringLiteral("request_finished component='QuestHelpService' requestId='%1' gameId='%2' success=true stage='service' reason='cache_hit'")
                    .arg(cached.requestId, cached.gameId));
        emitImmediateResult(cached);
        return cached.requestId;
    }

    if (!result.questSignature.isEmpty())
    {
        const auto semanticCachedIt = m_semanticCache.constFind(result.questSignature);
        if (semanticCachedIt != m_semanticCache.cend())
        {
            QuestHelpResult cached = semanticCachedIt.value();
            cached.requestId = result.requestId;
            cached.cacheKey = result.cacheKey;
            cached.questStableSignature = result.questStableSignature;
            cached.questSignature = result.questSignature;
            cached.autoTriggered = result.autoTriggered;
            cached.fromCache = true;
            cached.completedAt = QDateTime::currentDateTimeUtc();
            transitionRequestState(cached.requestId,
                                   QuestHelpFlowState::DisplayingResult,
                                   QStringLiteral("explanation_ready"),
                                   QStringLiteral("semantic_cache_hit"),
                                   cached.cacheKey,
                                   layout,
                                   cached.gameId);
            logInfo(QStringLiteral("QuestHelp"),
                    QStringLiteral("request_finished component='QuestHelpService' requestId='%1' gameId='%2' success=true stage='service' reason='semantic_cache_hit'")
                        .arg(cached.requestId, cached.gameId));
            emitImmediateResult(cached);
            return cached.requestId;
        }
    }

    if (!isAvailable())
    {
        result.failureReason = QuestHelpFailureReason::MissingApiKey;
        result.resultMode = QuestHelpResultMode::HardFailure;
        result.error = QStringLiteral("missing_api_key");
        transitionRequestState(result.requestId,
                               QuestHelpFlowState::ExplanationFailed,
                               QStringLiteral("gating_failed"),
                               result.error,
                               result.cacheKey,
                               layout,
                               result.gameId);
        logWarning(QStringLiteral("QuestHelp"),
                   QStringLiteral("request_finished component='QuestHelpService' requestId='%1' gameId='%2' success=false stage='service' reason='%3'")
                       .arg(result.requestId, result.gameId, result.error));
        emitImmediateResult(result);
        return result.requestId;
    }

    ensureWorkerStarted();

    QStringList &waiters = m_waitingRequestIds[reuseKey];
    if (!waiters.contains(result.requestId))
    {
        waiters.append(result.requestId);
    }

    const auto inflightIt = m_inFlightRequests.constFind(reuseKey);
    if (inflightIt != m_inFlightRequests.cend())
    {
        transitionRequestState(result.requestId,
                               QuestHelpFlowState::AnalyzingCurrentQuest,
                               QStringLiteral("inflight_attached"),
                               QStringLiteral("wait_for_existing_inflight"),
                               result.cacheKey,
                               inflightIt->layout,
                               result.gameId);
        logInfo(QStringLiteral("QuestHelp"),
                QStringLiteral("in_flight_reused component='QuestHelpService' requestId='%1' gameId='%2' cacheKey='%3' auto_triggered=%4")
                    .arg(result.requestId,
                         result.gameId,
                         inflightIt->cacheKey,
                         result.autoTriggered ? QStringLiteral("true")
                                              : QStringLiteral("false")));
        return result.requestId;
    }

    QuestHelpRequest request;
    request.requestId = result.requestId;
    request.cacheKey = result.cacheKey;
    request.questStableSignature = result.questStableSignature;
    request.questSignature = result.questSignature;
    request.gameId = result.gameId;
    request.gameTitle = result.gameTitle;
    request.questScreenImagePng = evidence.questScreenImagePng;
    request.questScreenImageHash = evidence.questScreenImageHash;
    request.visualFingerprint = evidence.visualFingerprint;
    request.weakSelectedQuestTitleHint = result.questTitle;
    request.weakSelectedLocationHint = result.locationText;
    request.weakCurrentObjectiveHint = result.objectiveText;
    request.weakDescriptionHint = result.descriptionText;
    request.provisionalQuestSignature = evidence.provisionalQuestSignature;
    request.visibleTextHint = evidence.visibleTextHint;
    request.questTitle = result.questTitle;
    request.objectiveText = result.objectiveText;
    request.locationText = result.locationText;
    request.descriptionText = result.descriptionText;
    request.extractionMode = layout;
    request.sourceRegionFamily = evidence.regionFamilyId;
    request.screenMode = layout;
    request.regionIds = evidence.acceptedRegionIds;
    request.contextLines = normalizedLines;
    request.ocrGeneration = evidence.generation;
    request.ocrQualityScore = evidence.qualityScore;
    request.ocrCapturedAt = evidence.capturedAt;
    request.model = m_model;
    request.timeoutMs = 30000;
    request.autoTriggered = result.autoTriggered;

    if (restartingExpiredInflight)
    {
        transitionRequestState(result.requestId,
                               QuestHelpFlowState::AnalyzingCurrentQuest,
                               QStringLiteral("inflight_restarted"),
                               QStringLiteral("restart_after_expiry"),
                               result.cacheKey,
                               layout,
                               result.gameId);
    }

    transitionRequestState(result.requestId,
                           QuestHelpFlowState::AnalyzingCurrentQuest,
                           QStringLiteral("explanation_request_enqueued"),
                           QString(),
                           result.cacheKey,
                           layout,
                           result.gameId);
    logInfo(QStringLiteral("QuestHelp"),
            QStringLiteral("vision_accepted component='QuestHelpService' requestId='%1' gameId='%2' layout='%3' family='%4' cacheKey='%5' hash='%6' visible_hint_len=%7 capture='%8,%9 %10x%11'")
                .arg(request.requestId,
                     request.gameId,
                     request.extractionMode,
                     request.sourceRegionFamily,
                     request.cacheKey,
                     request.questScreenImageHash,
                     QString::number(request.visibleTextHint.size()),
                     QString::number(evidence.captureRect.x()),
                      QString::number(evidence.captureRect.y()),
                      QString::number(evidence.captureRect.width()),
                      QString::number(evidence.captureRect.height())));
    logInfo(QStringLiteral("QuestHelp"),
            QStringLiteral("ocr_triggered component='QuestHelpService' requestId='%1' gameId='%2' signature='%3' reason='quest_signature_changed_or_initial' semantic_image=true image_bytes=%4")
                .arg(request.requestId,
                     request.gameId,
                     request.questSignature,
                     QString::number(request.questScreenImagePng.size())));

    InFlightRequest inFlight;
    inFlight.requestId = request.requestId;
    inFlight.reuseKey = reuseKey;
    inFlight.cacheKey = request.cacheKey;
    inFlight.questSignature = request.questSignature;
    inFlight.gameId = request.gameId;
    inFlight.gameTitle = request.gameTitle;
    inFlight.layout = request.extractionMode;
    inFlight.startedAt = QDateTime::currentDateTimeUtc();
    inFlight.timeoutMs = request.timeoutMs;
    m_inFlightRequests.insert(reuseKey, inFlight);
    m_inFlightReuseKeysByRequestId.insert(request.requestId, reuseKey);

    emit requestQuestHelpRequested(request);

    QTimer::singleShot(InFlightTtlMs, this, [this]() {
        expireInflightRequests(QDateTime::currentDateTimeUtc());
    });

    return result.requestId;
}

void QuestHelpService::setApiKey(const QString &apiKey)
{
    m_apiKey = apiKey.trimmed();
    ensureWorkerStarted();
    emit setApiKeyRequested(m_apiKey);
}

void QuestHelpService::setModel(const QString &model)
{
    m_model = normalizedModel(model);
    ensureWorkerStarted();
    emit setModelRequested(m_model);
}

void QuestHelpService::stop()
{
    m_cache.clear();
    m_semanticCache.clear();
    m_waitingRequestIds.clear();
    m_inFlightRequests.clear();
    m_inFlightReuseKeysByRequestId.clear();
    m_requestTemplates.clear();
    m_requestStates.clear();

    if (m_client != nullptr && m_workerThread.isRunning())
    {
        QMetaObject::invokeMethod(m_client, &QuestHelpClient::abortAll, Qt::BlockingQueuedConnection);
    }

    if (m_workerThread.isRunning())
    {
        m_workerThread.quit();
        m_workerThread.wait();
    }

    m_client = nullptr;
}

void QuestHelpService::handleClientResult(const QuestHelpResult &result)
{
    const QString reuseKey = m_inFlightReuseKeysByRequestId.take(result.requestId);
    const auto inflightIt = m_inFlightRequests.find(reuseKey.isEmpty()
                                                        ? reuseKeyForRequest(result.questSignature, result.cacheKey)
                                                        : reuseKey);
    if (inflightIt == m_inFlightRequests.end())
    {
        logWarning(QStringLiteral("QuestHelp"),
                   QStringLiteral("ui_drop component='QuestHelpService' requestId='%1' gameId='%2' cacheKey='%3' reason='missing_inflight_entry'")
                       .arg(result.requestId, result.gameId, result.cacheKey));
        return;
    }

    if (inflightIt->requestId != result.requestId)
    {
        logWarning(QStringLiteral("QuestHelp"),
                   QStringLiteral("ui_drop component='QuestHelpService' requestId='%1' gameId='%2' cacheKey='%3' reason='stale_inflight_result' activeRequestId='%4'")
                       .arg(result.requestId, result.gameId, result.cacheKey, inflightIt->requestId));
        return;
    }

    const InFlightRequest inflight = inflightIt.value();
    m_inFlightRequests.erase(inflightIt);

    logInfo(QStringLiteral("QuestHelp"),
            QStringLiteral("explanation_result_received component='QuestHelpService' requestId='%1' gameId='%2' layout='%3' cacheKey='%4' success=%5 reason='%6' fallback=%7 auto_triggered=%8 quality_tier='%9'")
                .arg(result.requestId,
                     result.gameId,
                     inflight.layout,
                     result.cacheKey,
                     result.success ? QStringLiteral("true") : QStringLiteral("false"),
                     result.error,
                     result.usedGroundedFallback ? QStringLiteral("true") : QStringLiteral("false"),
                     result.autoTriggered ? QStringLiteral("true") : QStringLiteral("false"),
                     questHelpQualityTierName(result.qualityTier)));

    if (result.success)
    {
        QString retainReason;
        const auto cacheIt = m_cache.constFind(result.cacheKey);
        if (cacheIt == m_cache.cend()
            || shouldReplaceCachedQuestResult(cacheIt.value(), result, &retainReason))
        {
            m_cache.insert(result.cacheKey, result);
        }
        else
        {
            logInfo(QStringLiteral("QuestHelp"),
                    QStringLiteral("result_retained component='QuestHelpService' requestId='%1' gameId='%2' cacheKey='%3' replaced_previous=false reason='%4'")
                        .arg(result.requestId, result.gameId, result.cacheKey, retainReason));
        }
        if (!result.questSignature.trimmed().isEmpty())
        {
            const QString semanticKey = result.questSignature.trimmed();
            const auto semanticIt = m_semanticCache.constFind(semanticKey);
            if (semanticIt == m_semanticCache.cend()
                || shouldReplaceCachedQuestResult(semanticIt.value(), result, &retainReason))
            {
                m_semanticCache.insert(semanticKey, result);
            }
            else
            {
                logInfo(QStringLiteral("QuestHelp"),
                        QStringLiteral("result_retained component='QuestHelpService' requestId='%1' gameId='%2' cacheKey='%3' replaced_previous=false reason='%4' semantic=true")
                            .arg(result.requestId, result.gameId, result.cacheKey, retainReason));
            }
        }
    }

    const QStringList requestIds = m_waitingRequestIds.take(inflight.reuseKey);
    if (requestIds.isEmpty())
    {
        logWarning(QStringLiteral("QuestHelp"),
                   QStringLiteral("ui_drop component='QuestHelpService' requestId='%1' gameId='%2' cacheKey='%3' reason='no_waiters'")
                       .arg(result.requestId, result.gameId, result.cacheKey));
        m_requestTemplates.remove(result.requestId);
        m_requestStates.remove(result.requestId);
        return;
    }

    for (const QString &requestId : requestIds)
    {
        QuestHelpResult dispatched = result;
        const QuestHelpResult templateResult = m_requestTemplates.value(requestId);
        dispatched.requestId = requestId;
        if (!templateResult.requestId.trimmed().isEmpty())
        {
            dispatched.autoTriggered = templateResult.autoTriggered;
            if (!templateResult.cacheKey.trimmed().isEmpty())
            {
                dispatched.cacheKey = templateResult.cacheKey;
            }
            if (dispatched.questStableSignature.trimmed().isEmpty()
                && !templateResult.questStableSignature.trimmed().isEmpty())
            {
                dispatched.questStableSignature = templateResult.questStableSignature;
            }
            if (dispatched.questSignature.trimmed().isEmpty()
                && !templateResult.questSignature.trimmed().isEmpty())
            {
                dispatched.questSignature = templateResult.questSignature;
            }
        }
        transitionRequestState(requestId,
                               result.success ? QuestHelpFlowState::DisplayingResult
                                              : QuestHelpFlowState::ExplanationFailed,
                               result.success ? QStringLiteral("explanation_ready")
                                              : QStringLiteral("explanation_failed"),
                               result.error,
                               dispatched.cacheKey,
                               inflight.layout,
                               dispatched.gameId);
        emit questHelpReady(dispatched);
        logInfo(QStringLiteral("QuestHelp"),
                QStringLiteral("request_finished component='QuestHelpService' requestId='%1' gameId='%2' success=%3 stage='service' reason='%4'")
                    .arg(requestId,
                         dispatched.gameId,
                         dispatched.success ? QStringLiteral("true") : QStringLiteral("false"),
                         dispatched.error));
        m_requestTemplates.remove(requestId);
        m_requestStates.remove(requestId);
    }
}

void QuestHelpService::ensureWorkerStarted()
{
    if (m_client != nullptr)
    {
        return;
    }

    m_client = new QuestHelpClient();
    m_client->moveToThread(&m_workerThread);

    connect(&m_workerThread, &QThread::finished, m_client, &QObject::deleteLater);
    connect(m_client, &QObject::destroyed, this, [this]() {
        m_client = nullptr;
    });

    connect(this,
            &QuestHelpService::setApiKeyRequested,
            m_client,
            &QuestHelpClient::setApiKey,
            Qt::QueuedConnection);
    connect(this,
            &QuestHelpService::setModelRequested,
            m_client,
            &QuestHelpClient::setModel,
            Qt::QueuedConnection);
    connect(this,
            &QuestHelpService::requestQuestHelpRequested,
            m_client,
            &QuestHelpClient::requestQuestHelp,
            Qt::QueuedConnection);
    connect(this,
            &QuestHelpService::abortAllRequested,
            m_client,
            &QuestHelpClient::abortAll,
            Qt::QueuedConnection);

    connect(m_client,
            &QuestHelpClient::questHelpGenerated,
            this,
            &QuestHelpService::handleClientResult,
            Qt::QueuedConnection);

    m_workerThread.setObjectName(QStringLiteral("QuestHelpWorker"));
    m_workerThread.start();

    emit setApiKeyRequested(m_apiKey);
    emit setModelRequested(m_model);
}

void QuestHelpService::transitionRequestState(const QString &requestId,
                                              const QuestHelpFlowState state,
                                              const QString &event,
                                              const QString &reason,
                                              const QString &cacheKey,
                                              const QString &layout,
                                              const QString &gameId)
{
    const QString normalizedRequestId = requestId.trimmed();
    if (!normalizedRequestId.isEmpty())
    {
        m_requestStates.insert(normalizedRequestId, state);
    }

    const QString message =
        QStringLiteral("%1 component='QuestHelpService' requestId='%2' gameId='%3' state='%4' layout='%5' cacheKey='%6' reason='%7'")
            .arg(event.trimmed().isEmpty() ? QStringLiteral("state_transition") : event.trimmed(),
                 normalizedRequestId,
                 gameId.trimmed(),
                 questHelpFlowStateName(state),
                 layout.trimmed(),
                 cacheKey.trimmed(),
                 reason.trimmed());
    if (state == QuestHelpFlowState::OcrRejected || state == QuestHelpFlowState::ExplanationFailed)
    {
        logWarning(QStringLiteral("QuestHelp"), message);
    }
    else
    {
        logInfo(QStringLiteral("QuestHelp"), message);
    }
}

QString QuestHelpService::requestIdForEvidence(const QuestOcrEvidence &evidence) const
{
    const QString direct = evidence.requestId.trimmed();
    if (!direct.isEmpty())
    {
        return direct;
    }

    return evidence.questHelpRequestId.trimmed();
}

QString QuestHelpService::sanitizedLocationText(const QString &locationText,
                                                const QString &objectiveText) const
{
    const QString normalizedLocation = Utility::normalizeDisplayText(locationText);
    const QString comparableLocation = Utility::normalizeComparableText(normalizedLocation);
    const QString comparableObjective = Utility::normalizeComparableText(objectiveText);
    if (!comparableLocation.isEmpty()
        && !comparableObjective.isEmpty()
        && QuestObjectiveExtractor::looksEquivalent(comparableLocation, comparableObjective))
    {
        return {};
    }

    return normalizedLocation;
}

QString QuestHelpService::reuseKeyForRequest(const QString &questSignature,
                                             const QString &cacheKey) const
{
    if (!questSignature.trimmed().isEmpty())
    {
        return QStringLiteral("semantic:%1").arg(questSignature.trimmed());
    }

    return cacheKey.trimmed().isEmpty()
        ? QString()
        : QStringLiteral("capture:%1").arg(cacheKey.trimmed());
}

void QuestHelpService::expireInflightRequests(const QDateTime &now)
{
    QStringList expiredReuseKeys;
    for (auto it = m_inFlightRequests.cbegin(); it != m_inFlightRequests.cend(); ++it)
    {
        if (!it->startedAt.isValid())
        {
            continue;
        }

        if (it->startedAt.msecsTo(now) >= InFlightTtlMs)
        {
            expiredReuseKeys.append(it.key());
        }
    }

    for (const QString &reuseKey : expiredReuseKeys)
    {
        const auto inflightIt = m_inFlightRequests.find(reuseKey);
        if (inflightIt == m_inFlightRequests.end())
        {
            continue;
        }

        const InFlightRequest inflight = inflightIt.value();
        m_inFlightRequests.erase(inflightIt);
        m_inFlightReuseKeysByRequestId.remove(inflight.requestId);

        logWarning(QStringLiteral("QuestHelp"),
                   QStringLiteral("inflight_expired component='QuestHelpService' requestId='%1' gameId='%2' layout='%3' cacheKey='%4' reason='ttl_exceeded'")
                       .arg(inflight.requestId, inflight.gameId, inflight.layout, inflight.cacheKey));

        const QStringList requestIds = m_waitingRequestIds.take(reuseKey);
        for (const QString &requestId : requestIds)
        {
            QuestHelpResult expired = m_requestTemplates.value(requestId);
            expired.requestId = requestId;
            expired.cacheKey = expired.cacheKey.trimmed().isEmpty() ? inflight.cacheKey : expired.cacheKey;
            expired.gameId = expired.gameId.trimmed().isEmpty() ? inflight.gameId : expired.gameId;
            expired.gameTitle = expired.gameTitle.trimmed().isEmpty() ? inflight.gameTitle : expired.gameTitle;
            expired.success = false;
            expired.fromCache = false;
            expired.resultMode = QuestHelpResultMode::HardFailure;
            expired.failureReason = QuestHelpFailureReason::Timeout;
            expired.error = QStringLiteral("request_expired_retry_needed");
            expired.completedAt = now;

            transitionRequestState(requestId,
                                   QuestHelpFlowState::ExplanationFailed,
                                   QStringLiteral("explanation_failed"),
                                   expired.error,
                                   expired.cacheKey,
                                   inflight.layout,
                                   expired.gameId);
            logWarning(QStringLiteral("QuestHelp"),
                       QStringLiteral("request_finished component='QuestHelpService' requestId='%1' gameId='%2' success=false stage='service' reason='%3'")
                           .arg(requestId, expired.gameId, expired.error));
            emitImmediateResult(expired);
        }
    }
}

QString QuestHelpService::cacheKeyForEvidence(const QuestOcrEvidence &evidence,
                                              const QStringList &contextLines) const
{
    Q_UNUSED(contextLines);

    const QString cacheKey = captureCacheKeyForFields(evidence.gameId,
                                                      evidence.questScreenImageHash,
                                                      evidence.visibleTextHint);
    return cacheKey.isEmpty()
        ? QString()
        : QStringLiteral("quest_capture:%1").arg(cacheKey);
}

QStringList QuestHelpService::normalizedContextLines(const QStringList &contextLines) const
{
    QStringList normalized;
    QStringList seen;

    for (const QString &line : contextLines)
    {
        QString candidate = Utility::normalizeDisplayText(line);
        if (candidate.isEmpty())
        {
            continue;
        }

        if (candidate.size() > kQuestHelpMaxContextLineLength)
        {
            candidate = candidate.left(kQuestHelpMaxContextLineLength).trimmed();
        }

        const QString comparable = Utility::normalizeComparableText(candidate);
        if (comparable.isEmpty() || seen.contains(comparable))
        {
            continue;
        }

        seen.append(comparable);
        normalized.append(candidate);
        if (normalized.size() >= kQuestHelpMaxContextLines)
        {
            break;
        }
    }

    return normalized;
}

void QuestHelpService::emitImmediateResult(const QuestHelpResult &result)
{
    QTimer::singleShot(0, this, [this, result]() {
        emit questHelpReady(result);
        m_requestTemplates.remove(result.requestId);
        m_requestStates.remove(result.requestId);
    });
}

QString QuestHelpService::normalizedModel(const QString &model) const
{
    Q_UNUSED(model);
    return activeOpenAiTextModelOrDesired();
}
