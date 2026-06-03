#include "ui/quest_assist_localizer.h"

#include <QCryptographicHash>
#include <QList>
#include <QPair>
#include <QRegularExpression>
#include <QTimer>

#include "core/logging.h"
#include "core/utility.h"
#include "ui/quest_assist_arabic_text_guard.h"

namespace
{

QString category()
{
    return QStringLiteral("QuestAssist");
}

bool hasArabic(const QString &text)
{
    static const QRegularExpression arabicPattern(QStringLiteral("[\\x{0600}-\\x{06FF}]"));
    return text.contains(arabicPattern);
}

QString sourceComparable(const QuestAssistSourceText &source)
{
    QStringList parts;
    const QString title = Utility::normalizeComparableText(source.missionTitle);
    const QString objective = Utility::normalizeComparableText(source.objective);
    const QString nextStep = Utility::normalizeComparableText(source.nextStep);
    const QString hint = Utility::normalizeComparableText(source.hint);
    if (!title.isEmpty())
    {
        parts.append(QStringLiteral("title=") + title);
    }
    if (!objective.isEmpty())
    {
        parts.append(QStringLiteral("objective=") + objective);
    }
    if (!nextStep.isEmpty())
    {
        parts.append(QStringLiteral("next=") + nextStep);
    }
    if (!hint.isEmpty())
    {
        parts.append(QStringLiteral("hint=") + hint);
    }
    return parts.join(QLatin1Char('\n'));
}

QString transliterateProperPhrase(const QString &text)
{
    return QuestAssistArabicTextGuard::transliterateLatinPhrase(text);
}

QString localizeInstitutionPhrase(const QString &phrase)
{
    const QString trimmed = Utility::normalizeDisplayText(phrase);
    static const QRegularExpression academyPattern(QStringLiteral("^(.+?)\\s+Academy$"),
                                                   QRegularExpression::CaseInsensitiveOption);
    const QRegularExpressionMatch academyMatch = academyPattern.match(trimmed);
    if (academyMatch.hasMatch())
    {
        return QString::fromUtf8(u8"أكاديمية %1").arg(transliterateProperPhrase(academyMatch.captured(1)));
    }

    static const QRegularExpression guildPattern(QStringLiteral("^(.+?)\\s+Guild$"),
                                                 QRegularExpression::CaseInsensitiveOption);
    const QRegularExpressionMatch guildMatch = guildPattern.match(trimmed);
    if (guildMatch.hasMatch())
    {
        return QString::fromUtf8(u8"نقابة %1").arg(transliterateProperPhrase(guildMatch.captured(1)));
    }

    static const QRegularExpression templePattern(QStringLiteral("^(.+?)\\s+Temple$"),
                                                  QRegularExpression::CaseInsensitiveOption);
    const QRegularExpressionMatch templeMatch = templePattern.match(trimmed);
    if (templeMatch.hasMatch())
    {
        return QString::fromUtf8(u8"معبد %1").arg(transliterateProperPhrase(templeMatch.captured(1)));
    }

    return transliterateProperPhrase(trimmed);
}

QString localizeKnownObjectiveLine(const QString &line)
{
    const QString trimmed = Utility::normalizeDisplayText(line);
    if (trimmed.compare(QStringLiteral("Follow the yellow quest marker to the destination"), Qt::CaseInsensitive) == 0)
    {
        return QString::fromUtf8(u8"اتبع علامة المهمة الصفراء للوصول إلى الموقع");
    }
    if (trimmed.compare(QStringLiteral("Roaming Till the End"), Qt::CaseInsensitive) == 0)
    {
        return QString::fromUtf8(u8"التجوال حتى النهاية");
    }
    if (trimmed.compare(QStringLiteral("Roaming Until the End"), Qt::CaseInsensitive) == 0)
    {
        return QString::fromUtf8(u8"التجوال حتى النهاية");
    }
    return {};
}

QString localizeLine(QString line)
{
    line = Utility::normalizeDisplayText(line);
    if (line.isEmpty())
    {
        return {};
    }
    if (hasArabic(line) && !QuestAssistArabicTextGuard::containsLatin(line))
    {
        return QuestAssistArabicTextGuard::normalizeVisibleArabic(line);
    }

    const QString known = localizeKnownObjectiveLine(line);
    if (!known.isEmpty())
    {
        return known;
    }

    static const QList<QPair<QRegularExpression, QString>> verbPatterns = {
        {QRegularExpression(QStringLiteral("^Find\\s+(.+)$"), QRegularExpression::CaseInsensitiveOption),
         QString::fromUtf8(u8"ابحث عن %1")},
        {QRegularExpression(QStringLiteral("^Head\\s+to\\s+(.+)$"), QRegularExpression::CaseInsensitiveOption),
         QString::fromUtf8(u8"اتجه إلى %1")},
        {QRegularExpression(QStringLiteral("^Go\\s+to\\s+(.+)$"), QRegularExpression::CaseInsensitiveOption),
         QString::fromUtf8(u8"توجه إلى %1")},
        {QRegularExpression(QStringLiteral("^Return\\s+to\\s+(.+)$"), QRegularExpression::CaseInsensitiveOption),
         QString::fromUtf8(u8"عد إلى %1")},
        {QRegularExpression(QStringLiteral("^Talk\\s+to\\s+(.+)$"), QRegularExpression::CaseInsensitiveOption),
         QString::fromUtf8(u8"تحدث إلى %1")}
    };

    for (const auto &pattern : verbPatterns)
    {
        const QRegularExpressionMatch match = pattern.first.match(line);
        if (match.hasMatch())
        {
            return pattern.second.arg(localizeInstitutionPhrase(match.captured(1)));
        }
    }

    static const QRegularExpression reachedBeforeSunset(QStringLiteral("^(.+?)\\s+and\\s+(.+?)\\s+reached\\s+(.+?)\\s+before\\s+sunset$"),
                                                        QRegularExpression::CaseInsensitiveOption);
    const QRegularExpressionMatch reachedMatch = reachedBeforeSunset.match(line);
    if (reachedMatch.hasMatch())
    {
        return QString::fromUtf8(u8"وصل %1 و%2 إلى %3 قبل غروب الشمس")
            .arg(transliterateProperPhrase(reachedMatch.captured(1)),
                 transliterateProperPhrase(reachedMatch.captured(2)),
                 localizeInstitutionPhrase(reachedMatch.captured(3)));
    }

    static const QRegularExpression returnedAfterBattle(QStringLiteral("^(.+?)\\s+returned\\s+to\\s+(.+?)\\s+after\\s+the\\s+battle$"),
                                                        QRegularExpression::CaseInsensitiveOption);
    const QRegularExpressionMatch returnedMatch = returnedAfterBattle.match(line);
    if (returnedMatch.hasMatch())
    {
        return QString::fromUtf8(u8"عادت %1 إلى %2 بعد المعركة")
            .arg(transliterateProperPhrase(returnedMatch.captured(1)),
                 localizeInstitutionPhrase(returnedMatch.captured(2)));
    }

    static const QRegularExpression simpleGo(QStringLiteral("^(Reach|Visit|Enter|Leave|Collect|Defeat|Investigate)\\s+(.+)$"),
                                             QRegularExpression::CaseInsensitiveOption);
    const QRegularExpressionMatch simpleMatch = simpleGo.match(line);
    if (simpleMatch.hasMatch())
    {
        const QString verb = simpleMatch.captured(1).toCaseFolded();
        QString arabicVerb = QString::fromUtf8(u8"اتجه إلى");
        if (verb == QStringLiteral("collect"))
        {
            arabicVerb = QString::fromUtf8(u8"اجمع");
        }
        else if (verb == QStringLiteral("defeat"))
        {
            arabicVerb = QString::fromUtf8(u8"اهزم");
        }
        else if (verb == QStringLiteral("investigate"))
        {
            arabicVerb = QString::fromUtf8(u8"تحقق من");
        }
        else if (verb == QStringLiteral("enter"))
        {
            arabicVerb = QString::fromUtf8(u8"ادخل");
        }
        else if (verb == QStringLiteral("leave"))
        {
            arabicVerb = QString::fromUtf8(u8"غادر");
        }
        return QStringLiteral("%1 %2").arg(arabicVerb, localizeInstitutionPhrase(simpleMatch.captured(2)));
    }

    return transliterateProperPhrase(line);
}

QString fallbackForField(const QString &fieldName)
{
    if (fieldName == QStringLiteral("title"))
    {
        return QString::fromUtf8(u8"مهمة متاحة");
    }
    if (fieldName == QStringLiteral("objective"))
    {
        return QString::fromUtf8(u8"راجع هدف المهمة داخل اللعبة");
    }
    if (fieldName == QStringLiteral("next"))
    {
        return QString::fromUtf8(u8"واصل التقدم نحو العلامة");
    }
    return QString::fromUtf8(u8"استخدم علامة المهمة كمرشد");
}

QString guardField(const QString &text, const QString &fieldName, bool *usedFallback)
{
    const QuestAssistArabicGuardResult guarded =
        QuestAssistArabicTextGuard::guardVisibleField(text, fallbackForField(fieldName));
    if (guarded.latinDetected)
    {
        logInfo(category(),
                QStringLiteral("QUEST_ASSIST_ARABIC_GUARD_LATIN_DETECTED field='%1'")
                    .arg(fieldName));
    }
    if (guarded.repaired)
    {
        logInfo(category(),
                QStringLiteral("QUEST_ASSIST_ARABIC_GUARD_REPAIRED field='%1'")
                    .arg(fieldName));
    }
    if (guarded.failed)
    {
        logWarning(category(),
                   QStringLiteral("QUEST_ASSIST_ARABIC_GUARD_FAILED field='%1'")
                       .arg(fieldName));
        if (usedFallback != nullptr)
        {
            *usedFallback = true;
        }
    }
    return guarded.text;
}

} // namespace

QuestAssistLocalizer::QuestAssistLocalizer(QObject *parent)
    : QObject(parent)
{
    qRegisterMetaType<QuestAssistSourceText>("QuestAssistSourceText");
    qRegisterMetaType<QuestAssistLocalizedText>("QuestAssistLocalizedText");
    qRegisterMetaType<QuestAssistLocalizeError>("QuestAssistLocalizeError");
}

QString QuestAssistLocalizer::fingerprintFor(const QuestAssistSourceText &source) const
{
    const QString comparable = sourceComparable(normalizeSource(source));
    if (comparable.isEmpty())
    {
        return {};
    }
    return QString::fromLatin1(QCryptographicHash::hash(comparable.toUtf8(), QCryptographicHash::Sha256).toHex());
}

std::optional<QuestAssistLocalizedText> QuestAssistLocalizer::cached(const QString &fingerprint) const
{
    const auto it = m_cache.constFind(fingerprint.trimmed());
    if (it == m_cache.cend())
    {
        return std::nullopt;
    }
    QuestAssistLocalizedText hit = it.value();
    hit.fromCache = true;
    return hit;
}

QuestAssistLocalizedText QuestAssistLocalizer::localizeSynchronouslyForProbe(const QuestAssistSourceText &source) const
{
    return localizeNow(normalizeSource(source));
}

void QuestAssistLocalizer::requestSingleShot(const QuestAssistSourceText &source)
{
    if (m_shuttingDown)
    {
        emit localizedFailed(QString(), QuestAssistLocalizeError::CancelledShutdown, QStringLiteral("shutdown"));
        return;
    }

    const QuestAssistSourceText normalized = normalizeSource(source);
    const QString fingerprint = fingerprintFor(normalized);
    logInfo(category(),
            QStringLiteral("QUEST_ASSIST_LOCALIZE_REQUESTED fingerprint='%1' source='%2'")
                .arg(fingerprint.left(16), normalized.sourceTag));
    if (fingerprint.isEmpty())
    {
        emit localizedFailed(fingerprint, QuestAssistLocalizeError::EmptyInput, QStringLiteral("empty_source"));
        return;
    }

    if (const std::optional<QuestAssistLocalizedText> hit = cached(fingerprint))
    {
        logInfo(category(),
                QStringLiteral("QUEST_ASSIST_LOCALIZE_CACHE_HIT fingerprint='%1'")
                    .arg(fingerprint.left(16)));
        emit localizedReady(*hit);
        return;
    }

    if (!m_inflightFingerprint.isEmpty() && m_inflightFingerprint == fingerprint)
    {
        emit localizedFailed(fingerprint, QuestAssistLocalizeError::BusyDuplicate, QStringLiteral("duplicate_inflight"));
        return;
    }

    m_inflightFingerprint = fingerprint;
    QTimer::singleShot(0, this, [this, normalized, fingerprint]() {
        if (m_shuttingDown)
        {
            m_inflightFingerprint.clear();
            emit localizedFailed(fingerprint, QuestAssistLocalizeError::CancelledShutdown, QStringLiteral("shutdown"));
            return;
        }

        logInfo(category(),
                QStringLiteral("QUEST_ASSIST_LOCALIZE_STARTED fingerprint='%1'")
                    .arg(fingerprint.left(16)));
        logInfo(category(),
                QStringLiteral("QUEST_ASSIST_LOCALIZE_MODEL_USED model='local_context_rules_v1' isolated='quest_assist_only'"));

        QuestAssistLocalizedText localized = localizeNow(normalized);
        localized.fingerprint = fingerprint;
        m_cache.insert(fingerprint, localized);
        m_inflightFingerprint.clear();
        logInfo(category(),
                QStringLiteral("QUEST_ASSIST_LOCALIZE_READY fingerprint='%1' fallback=%2")
                    .arg(fingerprint.left(16),
                         localized.usedFallback ? QStringLiteral("true") : QStringLiteral("false")));
        emit localizedReady(localized);
    });
}

void QuestAssistLocalizer::cancelInflight()
{
    m_inflightFingerprint.clear();
}

void QuestAssistLocalizer::beginShutdown()
{
    m_shuttingDown = true;
    cancelInflight();
}

QuestAssistSourceText QuestAssistLocalizer::normalizeSource(const QuestAssistSourceText &source) const
{
    QuestAssistSourceText normalized = source;
    normalized.missionTitle = Utility::normalizeDisplayText(normalized.missionTitle);
    normalized.objective = Utility::normalizeDisplayText(normalized.objective);
    normalized.nextStep = Utility::normalizeDisplayText(normalized.nextStep);
    normalized.hint = Utility::normalizeDisplayText(normalized.hint);
    normalized.sourceTag = normalized.sourceTag.trimmed().isEmpty()
        ? QStringLiteral("safe_source")
        : normalized.sourceTag.trimmed();
    normalized.gameId = normalized.gameId.trimmed();
    normalized.locale = normalized.locale.trimmed().isEmpty()
        ? QStringLiteral("ar")
        : normalized.locale.trimmed();
    normalized.observedAt = normalized.observedAt.isValid()
        ? normalized.observedAt
        : QDateTime::currentDateTimeUtc();
    return normalized;
}

QuestAssistLocalizedText QuestAssistLocalizer::localizeNow(const QuestAssistSourceText &source) const
{
    QuestAssistLocalizedText localized;
    localized.fingerprint = fingerprintFor(source);
    localized.usedModel = QStringLiteral("local_context_rules_v1");

    bool usedFallback = false;
    localized.missionTitleArabic = guardField(localizeLine(source.missionTitle), QStringLiteral("title"), &usedFallback);
    localized.objectiveArabic = guardField(localizeLine(source.objective), QStringLiteral("objective"), &usedFallback);
    localized.nextStepArabic = guardField(localizeLine(source.nextStep), QStringLiteral("next"), &usedFallback);
    localized.hintArabic = guardField(localizeLine(source.hint), QStringLiteral("hint"), &usedFallback);

    if (localized.missionTitleArabic.isEmpty() && !localized.objectiveArabic.isEmpty())
    {
        localized.missionTitleArabic = localized.objectiveArabic;
    }
    if (localized.objectiveArabic.isEmpty() && !localized.missionTitleArabic.isEmpty())
    {
        localized.objectiveArabic = localized.missionTitleArabic;
    }
    if (localized.missionTitleArabic.isEmpty() && localized.objectiveArabic.isEmpty())
    {
        localized.missionTitleArabic = QString::fromUtf8(u8"مهمة متاحة");
        localized.objectiveArabic = QString::fromUtf8(u8"راجع هدف المهمة داخل اللعبة");
        usedFallback = true;
    }

    localized.usedFallback = usedFallback;
    return localized;
}
