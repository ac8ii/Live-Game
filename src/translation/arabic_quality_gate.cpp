#include "translation/arabic_quality_gate.h"

#include <QRegularExpression>
#include <QSet>
#include <QStringList>
#include <QtGlobal>

#include "core/utility.h"

namespace
{

const QRegularExpression kBlockedMetaLatinPattern(
    QStringLiteral("\\b(?:chatgpt|gpt|openai|assistant|system|developer|model)\\b"),
    QRegularExpression::CaseInsensitiveOption);
const QRegularExpression kGenericSpeakerLabelPattern(
    QString::fromUtf8(u8"(^|[:\\s])(?:الشخصية\\s*[0-9]+|شخصية\\s*[0-9]+|Speaker\\s*[A-Z0-9]+|speaker-slot-[0-9]+|Unknown(?:\\s+speaker)?)(?=[:\\s]|$)"),
    QRegularExpression::CaseInsensitiveOption);
const QRegularExpression kArabicLetterPattern(QStringLiteral("[\\p{Script=Arabic}]"));
const QRegularExpression kLatinTokenPattern(QStringLiteral("\\b[A-Za-z][A-Za-z0-9_+-]*\\b"));
const QRegularExpression kArabicWordPattern(QStringLiteral("[\\p{Script=Arabic}]{2,}"));
const QRegularExpression kFireDisciplineSourcePattern(
    QStringLiteral("\\b(?:hold|cease|stop)\\s+(?:your\\s+)?fire\\b|\\b(?:don't|do not)\\s+fire\\b"),
    QRegularExpression::CaseInsensitiveOption);
const QRegularExpression kConversationalSourcePattern(
    QStringLiteral("\\b(?:i'm|i’ve|i've|i'd|you'd|you're|we're|they're|can't|dont|don't|won't|lets|let's|come on|any idea|i bet|you know|what now|where do we start)\\b"),
    QRegularExpression::CaseInsensitiveOption);

const QSet<QString> &allowedGamingTokens()
{
    static const QSet<QString> tokens{
        QStringLiteral("HP"),
        QStringLiteral("MP"),
        QStringLiteral("XP"),
        QStringLiteral("FP"),
        QStringLiteral("DPS"),
        QStringLiteral("ER"),
        QStringLiteral("EM"),
        QStringLiteral("CR"),
        QStringLiteral("CD"),
        QStringLiteral("AOE"),
        QStringLiteral("CC"),
        QStringLiteral("PVP"),
        QStringLiteral("PVE"),
        QStringLiteral("FPS"),
        QStringLiteral("MS"),
        QStringLiteral("C0"),
        QStringLiteral("C1"),
        QStringLiteral("C2"),
        QStringLiteral("C3"),
        QStringLiteral("C4"),
        QStringLiteral("C5"),
        QStringLiteral("C6")
    };

    return tokens;
}

const QStringList &criticalBrokenPatterns()
{
    static const QStringList patterns{
        QString::fromUtf8(u8"يفوق قدرتنا لدينا"),
        QString::fromUtf8(u8"خارج قدرتنا على الاحتواء")
    };

    return patterns;
}

const QStringList &weakSuspiciousPatterns()
{
    static const QStringList patterns{
        QString::fromUtf8(u8"يفوق المهارة لدينا"),
        QString::fromUtf8(u8"يفوق القدرة لدينا"),
        QString::fromUtf8(u8"أبعد من قدرتنا"),
        QString::fromUtf8(u8"وراء قدرتنا")
    };

    return patterns;
}

void appendUniqueReason(QStringList *reasonCodes, const QString &code)
{
    if (reasonCodes == nullptr || reasonCodes->contains(code))
    {
        return;
    }

    reasonCodes->append(code);
}

void addSignal(ArabicQualityAssessment *assessment,
               const QString &code,
               const int scoreDelta,
               const int criticalSignals,
               const int meaningfulSignals,
               const int supportingSignals)
{
    if (assessment == nullptr)
    {
        return;
    }

    appendUniqueReason(&assessment->reasonCodes, code);
    assessment->score += scoreDelta;
    assessment->criticalSignalCount += criticalSignals;
    assessment->meaningfulSignalCount += meaningfulSignals;
    assessment->supportingSignalCount += supportingSignals;
}

void addLiteralSignal(ArabicQualityAssessment *assessment,
                      const QString &code,
                      const int scoreDelta,
                      const int strongLiteralSignals = 0)
{
    if (assessment == nullptr || assessment->reasonCodes.contains(code))
    {
        return;
    }

    assessment->reasonCodes.append(code);
    assessment->score += scoreDelta;
    ++assessment->literalSignalCount;
    assessment->strongLiteralSignalCount += strongLiteralSignals;
}

bool containsLatinToken(const QString &text)
{
    return kLatinTokenPattern.match(text).hasMatch();
}

bool containsBlockedMetaToken(const QString &text)
{
    const QString normalized = Utility::normalizeDisplayText(text);
    return kBlockedMetaLatinPattern.match(normalized).hasMatch()
        || normalized.contains(QString::fromUtf8(u8"شات جي بي تي"))
        || normalized.contains(QString::fromUtf8(u8"جي بي تي"))
        || normalized.contains(QString::fromUtf8(u8"أوبن إيه آي"))
        || normalized.contains(QString::fromUtf8(u8"الذكاء الاصطناعي"))
        || normalized.contains(QString::fromUtf8(u8"نموذج"))
        || normalized.contains(QString::fromUtf8(u8"مساعد"));
}

bool sourceAllowsMetaToken(const QString &sourceText)
{
    static const QRegularExpression kAiWordPattern(QStringLiteral("\\bai\\b"), QRegularExpression::CaseInsensitiveOption);
    return containsBlockedMetaToken(sourceText)
        || kAiWordPattern.match(sourceText).hasMatch();
}

bool sourceIsHello(const QString &sourceText)
{
    QString normalized = Utility::normalizeComparableText(sourceText);
    normalized.remove(QRegularExpression(QStringLiteral("\\b(?:there|again)\\b")));
    normalized.replace(QRegularExpression(QStringLiteral("\\s+")), QStringLiteral(" "));
    normalized = normalized.trimmed();
    return normalized == QStringLiteral("hello")
        || normalized == QStringLiteral("hi")
        || normalized == QStringLiteral("hey");
}

bool targetIsArabicGreeting(const QString &text)
{
    const QString normalized = Utility::normalizeDisplayText(text);
    return normalized.contains(QString::fromUtf8(u8"مرحب"))
        || normalized.contains(QString::fromUtf8(u8"أهل"))
        || normalized.contains(QString::fromUtf8(u8"اهلا"))
        || normalized.contains(QString::fromUtf8(u8"سلام"));
}

bool sourceMentionsBioAnomalies(const QString &sourceText)
{
    const QString source = Utility::normalizeComparableText(sourceText);
    return source.contains(QStringLiteral("bio anomalies"))
        || source.contains(QStringLiteral("bio anomaly"));
}

bool sourceMentionsOddities(const QString &sourceText)
{
    const QString source = Utility::normalizeComparableText(sourceText);
    return source.contains(QStringLiteral("oddities"))
        || source.contains(QStringLiteral("oddity"))
        || source.contains(QStringLiteral("aka"));
}

bool targetPreservesBioAnomalies(const QString &text)
{
    const QString normalized = Utility::normalizeDisplayText(text);
    return normalized.contains(QString::fromUtf8(u8"شذوذات حيوية"))
        || normalized.contains(QString::fromUtf8(u8"شذوذ حيوي"))
        || normalized.contains(QStringLiteral("bio anomalies"), Qt::CaseInsensitive)
        || normalized.contains(QStringLiteral("bio anomaly"), Qt::CaseInsensitive);
}

bool targetPreservesOddities(const QString &text)
{
    const QString normalized = Utility::normalizeDisplayText(text);
    return normalized.contains(QString::fromUtf8(u8"غرائب"))
        || normalized.contains(QString::fromUtf8(u8"غريبة"))
        || normalized.contains(QStringLiteral("oddities"), Qt::CaseInsensitive)
        || normalized.contains(QStringLiteral("oddity"), Qt::CaseInsensitive);
}

bool sourceMentionsOtherAnomalies(const QString &sourceText)
{
    const QString source = Utility::normalizeComparableText(sourceText);
    return source.contains(QStringLiteral("other types of anomalies"))
        || source.contains(QStringLiteral("types of anomalies"));
}

bool targetPreservesOtherAnomalies(const QString &text)
{
    const QString normalized = Utility::normalizeDisplayText(text);
    const bool hasOtherTypes = normalized.contains(QString::fromUtf8(u8"أنواع أخرى"))
        || normalized.contains(QString::fromUtf8(u8"انواع اخرى"))
        || normalized.contains(QStringLiteral("other types"), Qt::CaseInsensitive);
    const bool hasAnomaly = normalized.contains(QString::fromUtf8(u8"شذوذ"))
        || normalized.contains(QStringLiteral("anomal"), Qt::CaseInsensitive);
    return hasOtherTypes && hasAnomaly;
}

QStringList latinTermsToMaskForRatio(const QStringList &protectedTerms, const QStringList &preservedTerms)
{
    QStringList maskTerms;
    QSet<QString> seen;

    const QStringList combinedTerms = protectedTerms + preservedTerms;
    for (const QString &term : combinedTerms)
    {
        const QString trimmedTerm = term.trimmed();
        if (trimmedTerm.isEmpty() || !containsLatinToken(trimmedTerm))
        {
            continue;
        }

        const QString key = trimmedTerm.toCaseFolded();
        if (!seen.contains(key))
        {
            seen.insert(key);
            maskTerms.append(trimmedTerm);
        }
    }

    return maskTerms;
}

QString maskProtectedTerms(QString text, const QStringList &termsToMask)
{
    for (const QString &term : termsToMask)
    {
        const QString trimmedTerm = term.trimmed();
        if (trimmedTerm.isEmpty())
        {
            continue;
        }

        const QRegularExpression pattern(QRegularExpression::escape(trimmedTerm),
                                         QRegularExpression::CaseInsensitiveOption);
        text.replace(pattern, QStringLiteral(" "));
    }

    return Utility::normalizeDisplayText(text);
}

QSet<QString> protectedLatinTokens(const QStringList &protectedTerms, const QStringList &preservedTerms)
{
    QSet<QString> tokens;

    const QStringList combinedTerms = protectedTerms + preservedTerms;
    for (const QString &term : combinedTerms)
    {
        auto iterator = kLatinTokenPattern.globalMatch(term);
        while (iterator.hasNext())
        {
            tokens.insert(iterator.next().captured().toUpper());
        }
    }

    return tokens;
}

int countLongLatinTokens(const QStringList &tokens)
{
    int count = 0;
    for (const QString &token : tokens)
    {
        if (token.trimmed().size() >= 4)
        {
            ++count;
        }
    }

    return count;
}

QStringList collectUnprotectedLatinTokens(const QString &text, const QSet<QString> &protectedTokens)
{
    QStringList tokens;
    QSet<QString> seen;

    auto iterator = kLatinTokenPattern.globalMatch(text);
    while (iterator.hasNext())
    {
        const QString token = iterator.next().captured();
        const QString upperToken = token.toUpper();
        if (allowedGamingTokens().contains(upperToken) || protectedTokens.contains(upperToken))
        {
            continue;
        }

        if (!seen.contains(upperToken))
        {
            seen.insert(upperToken);
            tokens.append(token);
        }
    }

    return tokens;
}

double arabicCharacterRatio(const QString &text)
{
    int relevantCharacters = 0;
    int arabicCharacters = 0;
    for (const QChar character : text)
    {
        if (!character.isLetter())
        {
            continue;
        }

        ++relevantCharacters;
        if (character.script() == QChar::Script_Arabic)
        {
            ++arabicCharacters;
        }
    }

    if (relevantCharacters == 0)
    {
        return 0.0;
    }

    return static_cast<double>(arabicCharacters) / static_cast<double>(relevantCharacters);
}

int arabicWordCount(const QString &text)
{
    int count = 0;
    const QStringList tokens = Utility::normalizeDisplayText(text).split(QLatin1Char(' '), Qt::SkipEmptyParts);
    for (const QString &token : tokens)
    {
        if (kArabicWordPattern.match(token).hasMatch())
        {
            ++count;
        }
    }

    return count;
}

int countMatchingFragments(const QString &text, const QStringList &fragments)
{
    int count = 0;
    for (const QString &fragment : fragments)
    {
        if (!fragment.isEmpty() && text.contains(fragment))
        {
            ++count;
        }
    }

    return count;
}

bool hasStrongArabicStructure(const int arabicWords, const double arabicRatio)
{
    return arabicWords >= 3 || arabicRatio >= 0.60;
}

bool containsAnyFragment(const QString &text, const QStringList &fragments)
{
    for (const QString &fragment : fragments)
    {
        if (!fragment.isEmpty() && text.contains(fragment))
        {
            return true;
        }
    }

    return false;
}

const QStringList &awkwardLiteralDialoguePatterns()
{
    static const QStringList patterns{
        QString::fromUtf8(u8"كل قطعة من المعلومات"),
        QString::fromUtf8(u8"كل قطعة معلومات"),
        QString::fromUtf8(u8"أود أن أراهن"),
        QString::fromUtf8(u8"أريد أن أراهن"),
        QString::fromUtf8(u8"أرغب في المراهنة")
    };

    return patterns;
}

const QStringList &formalConversationalCues()
{
    static const QStringList cues{
        QString::fromUtf8(u8"أود أن"),
        QString::fromUtf8(u8"أرغب في"),
        QString::fromUtf8(u8"هل لديك أي فكرة"),
        QString::fromUtf8(u8"أي فكرة عن")
    };

    return cues;
}

bool sourceLooksConversational(const QString &sourceText)
{
    const QString trimmedSource = Utility::normalizeDisplayText(sourceText);
    if (trimmedSource.isEmpty())
    {
        return false;
    }

    if ((trimmedSource.contains(QLatin1Char('?')) || trimmedSource.contains(QLatin1Char('!')))
        && trimmedSource.split(QLatin1Char(' '), Qt::SkipEmptyParts).size() <= 12)
    {
        return true;
    }

    return kConversationalSourcePattern.match(trimmedSource).hasMatch();
}

bool sourceContainsCue(const QString &normalizedSource, const QStringList &cues)
{
    for (const QString &cue : cues)
    {
        if (!cue.isEmpty() && normalizedSource.contains(cue))
        {
            return true;
        }
    }

    return false;
}

bool sourceRequestsFireDisciplineCommand(const QString &normalizedSource)
{
    return kFireDisciplineSourcePattern.match(normalizedSource).hasMatch();
}

bool targetLooksLikeLiteralPhysicalFireCommand(const QString &normalizedText)
{
    const bool mentionsBareFire =
        normalizedText.contains(QString::fromUtf8(u8"النار"))
        || normalizedText.contains(QString::fromUtf8(u8"نار"));
    if (!mentionsBareFire)
    {
        return false;
    }

    const bool hasHoldVerb = normalizedText.contains(QString::fromUtf8(u8"أمسك"))
        || normalizedText.contains(QString::fromUtf8(u8"امسك"))
        || normalizedText.contains(QString::fromUtf8(u8"تمسك"))
        || normalizedText.contains(QString::fromUtf8(u8"أبق"))
        || normalizedText.contains(QString::fromUtf8(u8"ابق"))
        || normalizedText.contains(QString::fromUtf8(u8"احتفظ"));
    if (!hasHoldVerb)
    {
        return false;
    }

    const bool hasStopVerb = normalizedText.contains(QString::fromUtf8(u8"أوقف"))
        || normalizedText.contains(QString::fromUtf8(u8"اوقف"))
        || normalizedText.contains(QString::fromUtf8(u8"كف"))
        || normalizedText.contains(QString::fromUtf8(u8"توقف"))
        || normalizedText.contains(QString::fromUtf8(u8"لا تطلق"));
    if (hasStopVerb)
    {
        return false;
    }

    const bool mentionsWeaponFireSense =
        normalizedText.contains(QString::fromUtf8(u8"إطلاق"))
        || normalizedText.contains(QString::fromUtf8(u8"اطلاق"))
        || normalizedText.contains(QString::fromUtf8(u8"أطلق"))
        || normalizedText.contains(QString::fromUtf8(u8"اطلق"))
        || normalizedText.contains(QString::fromUtf8(u8"تطلق"))
        || normalizedText.contains(QString::fromUtf8(u8"النيران"));

    return mentionsWeaponFireSense || mentionsBareFire;
}

bool looksLikeLiteralButUsableCandidate(const ArabicQualityAssessment &assessment,
                                        const bool strongArabicStructure)
{
    return !assessment.hardFailure
        && assessment.criticalSignalCount == 0
        && assessment.meaningfulSignalCount <= 1
        && assessment.supportingSignalCount <= 1
        && strongArabicStructure
        && assessment.arabicRatio >= 0.45
        && assessment.arabicWordCount >= 2
        && assessment.unprotectedLatinTokenCount <= 1
        && assessment.normalizedText.size() <= 96;
}

bool hasSevereRepetitionCorruption(const QString &text)
{
    const QStringList tokens = Utility::normalizeDisplayText(text).split(QLatin1Char(' '), Qt::SkipEmptyParts);
    if (tokens.size() < 3)
    {
        return false;
    }

    int repeatedRun = 1;
    for (int index = 1; index < tokens.size(); ++index)
    {
        const QString &current = tokens.at(index);
        const QString &previous = tokens.at(index - 1);
        const bool arabicRun = kArabicWordPattern.match(current).hasMatch()
            && kArabicWordPattern.match(previous).hasMatch();

        if (arabicRun && current == previous)
        {
            ++repeatedRun;
            if (repeatedRun >= 3)
            {
                return true;
            }
        }
        else
        {
            repeatedRun = 1;
        }
    }

    if (tokens.size() < 6)
    {
        return false;
    }

    for (int index = 0; index + 5 < tokens.size(); ++index)
    {
        const QString &first = tokens.at(index);
        const QString &second = tokens.at(index + 1);
        const bool validPair = kArabicWordPattern.match(first).hasMatch()
            && kArabicWordPattern.match(second).hasMatch();

        if (!validPair)
        {
            continue;
        }

        if (first == tokens.at(index + 2)
            && second == tokens.at(index + 3)
            && first == tokens.at(index + 4)
            && second == tokens.at(index + 5))
        {
            return true;
        }
    }

    return false;
}

}

ArabicQualityAssessment ArabicQualityGate::assess(const QString &sourceText,
                                                  const QString &arabicText,
                                                  const QStringList &protectedTerms,
                                                  const QStringList &preservedTerms) const
{
    ArabicQualityAssessment assessment;
    assessment.normalizedText = Utility::normalizeDisplayText(arabicText);
    assessment.maskedText = maskProtectedTerms(assessment.normalizedText,
                                               latinTermsToMaskForRatio(protectedTerms, preservedTerms));

    if (assessment.normalizedText.isEmpty())
    {
        assessment.decision = ArabicQualityDecision::TechnicalInvalid;
        assessment.score = 100;
        assessment.hardFailure = true;
        assessment.reasonCodes = {QStringLiteral("empty_output")};
        assessment.reason = QStringLiteral("empty_output");
        return assessment;
    }

    if (!assessment.normalizedText.contains(kArabicLetterPattern)
        && !Utility::normalizeComparableText(assessment.maskedText).isEmpty())
    {
        assessment.decision = ArabicQualityDecision::TechnicalInvalid;
        assessment.score = 100;
        assessment.hardFailure = true;
        assessment.reasonCodes = {QStringLiteral("no_arabic_script")};
        assessment.reason = QStringLiteral("no_arabic_script");
        return assessment;
    }

    if (!sourceAllowsMetaToken(sourceText) && containsBlockedMetaToken(assessment.normalizedText))
    {
        assessment.decision = ArabicQualityDecision::TechnicalInvalid;
        assessment.score = 100;
        assessment.hardFailure = true;
        assessment.reasonCodes = {QStringLiteral("blocked_meta_contamination")};
        assessment.reason = QStringLiteral("blocked_meta_contamination");
        return assessment;
    }

    if (kGenericSpeakerLabelPattern.match(assessment.normalizedText).hasMatch())
    {
        assessment.decision = ArabicQualityDecision::TechnicalInvalid;
        assessment.score = 100;
        assessment.hardFailure = true;
        assessment.reasonCodes = {QStringLiteral("generic_speaker_label_leak")};
        assessment.reason = QStringLiteral("generic_speaker_label_leak");
        return assessment;
    }

    if (sourceIsHello(sourceText) && !targetIsArabicGreeting(assessment.normalizedText))
    {
        assessment.decision = ArabicQualityDecision::TechnicalInvalid;
        assessment.score = 100;
        assessment.hardFailure = true;
        assessment.reasonCodes = {QStringLiteral("hello_not_greeting")};
        assessment.reason = QStringLiteral("hello_not_greeting");
        return assessment;
    }

    if (sourceMentionsBioAnomalies(sourceText) && !targetPreservesBioAnomalies(assessment.normalizedText))
    {
        assessment.decision = ArabicQualityDecision::TechnicalInvalid;
        assessment.score = 100;
        assessment.hardFailure = true;
        assessment.reasonCodes = {QStringLiteral("missing_bio_anomalies_anchor")};
        assessment.reason = QStringLiteral("missing_bio_anomalies_anchor");
        return assessment;
    }

    if (sourceMentionsOddities(sourceText) && !targetPreservesOddities(assessment.normalizedText))
    {
        assessment.decision = ArabicQualityDecision::TechnicalInvalid;
        assessment.score = 100;
        assessment.hardFailure = true;
        assessment.reasonCodes = {QStringLiteral("missing_oddities_anchor")};
        assessment.reason = QStringLiteral("missing_oddities_anchor");
        return assessment;
    }

    if (sourceMentionsOtherAnomalies(sourceText) && !targetPreservesOtherAnomalies(assessment.normalizedText))
    {
        assessment.decision = ArabicQualityDecision::TechnicalInvalid;
        assessment.score = 100;
        assessment.hardFailure = true;
        assessment.reasonCodes = {QStringLiteral("missing_other_anomalies_anchor")};
        assessment.reason = QStringLiteral("missing_other_anomalies_anchor");
        return assessment;
    }

    assessment.arabicRatio = arabicCharacterRatio(assessment.maskedText);
    assessment.arabicWordCount = arabicWordCount(assessment.maskedText);
    const QString normalizedSourceEarly = Utility::normalizeComparableText(sourceText);

    if (!normalizedSourceEarly.isEmpty()
        && Utility::normalizeComparableText(assessment.normalizedText) == normalizedSourceEarly)
    {
        assessment.decision = ArabicQualityDecision::ArtifactRiskButDisplayable;
        assessment.score = qMax(assessment.score, 80);
        assessment.reasonCodes = {QStringLiteral("echoed_english_source")};
        assessment.reason = QStringLiteral("echoed_english_source");
        return assessment;
    }

    const bool comberArrivalTrap = normalizedSourceEarly.contains(QStringLiteral("are you the comber"))
        && (assessment.normalizedText.contains(QString::fromUtf8(u8"المشط"))
            || assessment.normalizedText.contains(QString::fromUtf8(u8"مشط")));
    if (comberArrivalTrap)
    {
        addSignal(&assessment,
                  QStringLiteral("bad_literal_comber_arrival"),
                  80,
                  1,
                  0,
                  0);
        appendUniqueReason(&assessment.reasonCodes, QStringLiteral("artifact_risk_but_displayable"));
    }

    const bool goodzTrap = normalizedSourceEarly.contains(QStringLiteral("goodz"))
        && (assessment.normalizedText.contains(QString::fromUtf8(u8"جودز"))
            || assessment.normalizedText.contains(QStringLiteral("goodz"), Qt::CaseInsensitive));
    if (goodzTrap)
    {
        addSignal(&assessment,
                  QStringLiteral("bad_literal_goodz"),
                  80,
                  1,
                  0,
                  0);
        appendUniqueReason(&assessment.reasonCodes, QStringLiteral("artifact_risk_but_displayable"));
    }

    const QSet<QString> protectedTokensForTrap = protectedLatinTokens(protectedTerms, preservedTerms);
    const bool tapconProtected = protectedTokensForTrap.contains(QStringLiteral("TAPCON"));
    const bool tapconTrap = !tapconProtected
        && normalizedSourceEarly.contains(QStringLiteral("tapcon"))
        && (assessment.normalizedText.contains(QString::fromUtf8(u8"تابكون"))
            || assessment.normalizedText.contains(QStringLiteral("tapcon"), Qt::CaseInsensitive));
    if (tapconTrap)
    {
        addSignal(&assessment,
                  QStringLiteral("bad_literal_tapcon"),
                  80,
                  1,
                  0,
                  0);
        appendUniqueReason(&assessment.reasonCodes, QStringLiteral("artifact_risk_but_displayable"));
    }

    const int criticalPatternMatches = countMatchingFragments(assessment.normalizedText, criticalBrokenPatterns());
    if (criticalPatternMatches > 0)
    {
        addSignal(&assessment,
                  QStringLiteral("critical_broken_literal"),
                  60,
                  1,
                  0,
                  0);
    }

    const int weakPatternMatches = countMatchingFragments(assessment.normalizedText, weakSuspiciousPatterns());
    if (weakPatternMatches > 0)
    {
        addSignal(&assessment,
                  QStringLiteral("suspicious_literal"),
                  12 * qMin(weakPatternMatches, 2),
                  0,
                  qMin(weakPatternMatches, 2),
                  0);
    }

    if (hasSevereRepetitionCorruption(assessment.normalizedText))
    {
        addSignal(&assessment,
                  QStringLiteral("severe_repetition_corruption"),
                  50,
                  1,
                  0,
                  0);
    }

    const bool strongArabicStructure = hasStrongArabicStructure(assessment.arabicWordCount, assessment.arabicRatio);
    const bool lowArabicRatioSupporting = assessment.maskedText.size() > 18
        && assessment.arabicRatio > 0.0
        && assessment.arabicRatio < 0.33
        && !strongArabicStructure;
    if (lowArabicRatioSupporting)
    {
        addSignal(&assessment,
                  QStringLiteral("low_arabic_ratio_supporting"),
                  8,
                  0,
                  0,
                  1);
    }

    const QStringList unexpectedLatinTokens =
        collectUnprotectedLatinTokens(assessment.normalizedText, protectedLatinTokens(protectedTerms, preservedTerms));
    assessment.unprotectedLatinTokenCount = unexpectedLatinTokens.size();
    const int longUnexpectedLatinTokenCount = countLongLatinTokens(unexpectedLatinTokens);

    if (!unexpectedLatinTokens.isEmpty())
    {
        const bool meaningfulLeakage = longUnexpectedLatinTokenCount > 0
            || assessment.unprotectedLatinTokenCount >= 2;
        if (meaningfulLeakage)
        {
            const int latinScore = 14
                + (qMin(longUnexpectedLatinTokenCount, 2) * 4)
                + (qMax(assessment.unprotectedLatinTokenCount - 1, 0) * 3);
            addSignal(&assessment,
                      QStringLiteral("unexpected_unprotected_latin"),
                      latinScore,
                      0,
                      1,
                      1);
        }
        else
        {
            addSignal(&assessment,
                      QStringLiteral("minor_unprotected_latin"),
                      6,
                      0,
                      0,
                      1);
        }
    }

    const bool latinCountIsHigh = assessment.unprotectedLatinTokenCount >= 3;
    const bool latinContextIsSuspicious = lowArabicRatioSupporting
        || weakPatternMatches > 0
        || assessment.arabicWordCount < 2
        || assessment.criticalSignalCount > 0;
    if (latinCountIsHigh || (longUnexpectedLatinTokenCount > 0 && latinContextIsSuspicious))
    {
        const int latinScore = 18 + (qMin(assessment.unprotectedLatinTokenCount, 5) * 4);
        addSignal(&assessment,
                  QStringLiteral("excessive_unprotected_latin"),
                  latinScore,
                  0,
                  1,
                  0);
    }

    const QString normalizedSource = Utility::normalizeComparableText(sourceText);
    const bool conversationalSource = sourceLooksConversational(sourceText);
    const bool shortDialogueLike = assessment.arabicWordCount >= 2
        && assessment.arabicWordCount <= 12
        && assessment.normalizedText.size() <= 96;
    const bool literalCandidateContext =
        looksLikeLiteralButUsableCandidate(assessment, strongArabicStructure) && shortDialogueLike;

    if (literalCandidateContext)
    {
        const bool pieceOfInfoLiteral = assessment.normalizedText.contains(QString::fromUtf8(u8"كل قطعة"))
            && (assessment.normalizedText.contains(QString::fromUtf8(u8"معلومات"))
                || assessment.normalizedText.contains(QString::fromUtf8(u8"المعلومات"))
                || assessment.normalizedText.contains(QString::fromUtf8(u8"دليل"))
                || assessment.normalizedText.contains(QString::fromUtf8(u8"الأدلة")));
        const bool awkwardLiteralPhrase = pieceOfInfoLiteral
            || containsAnyFragment(assessment.normalizedText, awkwardLiteralDialoguePatterns());
        if (awkwardLiteralPhrase)
        {
            addLiteralSignal(&assessment, QStringLiteral("awkward_literal_phrase"), 10, 1);
        }

        const bool sourceHasAnyIdeaCue = normalizedSource.contains(QStringLiteral("any idea"));
        const bool targetHasAnyIdeaCue = assessment.normalizedText.contains(QString::fromUtf8(u8"أي فكرة"))
            || assessment.normalizedText.contains(QString::fromUtf8(u8"هل لديك أي فكرة"));
        if (sourceHasAnyIdeaCue && targetHasAnyIdeaCue)
        {
            addLiteralSignal(&assessment, QStringLiteral("literal_dialogue_structure"), 8, 1);
        }

        const bool sourceHasBetCue = sourceContainsCue(normalizedSource,
                                                       {QStringLiteral("i bet"),
                                                        QStringLiteral("id bet"),
                                                        QStringLiteral("i d bet"),
                                                        QStringLiteral("would bet")});
        const bool targetHasStiffBetCue = assessment.normalizedText.contains(QString::fromUtf8(u8"أود أن أراهن"))
            || assessment.normalizedText.contains(QString::fromUtf8(u8"أريد أن أراهن"))
            || assessment.normalizedText.contains(QString::fromUtf8(u8"أرغب في المراهنة"));
        if (sourceHasBetCue && targetHasStiffBetCue)
        {
            addLiteralSignal(&assessment, QStringLiteral("stiff_conversational_rendering"), 8, 1);
        }

        if (conversationalSource
            && containsAnyFragment(assessment.normalizedText, formalConversationalCues()))
        {
            addLiteralSignal(&assessment, QStringLiteral("stiff_conversational_rendering"), 6);
        }
    }

    if (shortDialogueLike
        && sourceRequestsFireDisciplineCommand(normalizedSource)
        && targetLooksLikeLiteralPhysicalFireCommand(assessment.normalizedText))
    {
        addSignal(&assessment,
                  QStringLiteral("tactical_fire_discipline_literalism"),
                  48,
                  1,
                  0,
                  0);
    }

    const bool brokenOrSuspicious = assessment.criticalSignalCount > 0
        || assessment.meaningfulSignalCount >= 2
        || (assessment.meaningfulSignalCount == 1 && assessment.supportingSignalCount >= 1);
    if (brokenOrSuspicious)
    {
        assessment.decision = assessment.reasonCodes.contains(QStringLiteral("artifact_risk_but_displayable"))
            ? ArabicQualityDecision::ArtifactRiskButDisplayable
            : ArabicQualityDecision::WeakButDisplayable;
    }
    else if (looksLikeLiteralButUsableCandidate(assessment, strongArabicStructure)
             && (assessment.strongLiteralSignalCount >= 1 || assessment.literalSignalCount >= 2))
    {
        assessment.decision = ArabicQualityDecision::LiteralButDisplayable;
        appendUniqueReason(&assessment.reasonCodes, QStringLiteral("literal_but_displayable"));
    }
    else
    {
        assessment.decision = ArabicQualityDecision::Clean;
        if (!assessment.reasonCodes.isEmpty()
            || assessment.unprotectedLatinTokenCount > 0
            || lowArabicRatioSupporting)
        {
            appendUniqueReason(&assessment.reasonCodes, QStringLiteral("borderline_mixed_but_accepted"));
        }
    }

    if (assessment.reasonCodes.isEmpty())
    {
        assessment.reasonCodes.append(QStringLiteral("natural_enough"));
    }
    else if (assessment.decision == ArabicQualityDecision::WeakButDisplayable
             || assessment.decision == ArabicQualityDecision::ArtifactRiskButDisplayable)
    {
        appendUniqueReason(&assessment.reasonCodes, QStringLiteral("displayed_with_warning"));
    }

    assessment.reason = assessment.reasonCodes.join(QStringLiteral(", "));
    return assessment;
}

bool ArabicQualityGate::isSafeAcceptedForConsistencyReuse(const ArabicQualityAssessment &assessment) const
{
    if (assessment.hardFailure
        || assessment.decision == ArabicQualityDecision::TechnicalInvalid
        || assessment.criticalSignalCount > 0
        || assessment.unprotectedLatinTokenCount > 0)
    {
        return false;
    }

    return !assessment.reasonCodes.contains(QStringLiteral("critical_broken_literal"))
        && !assessment.reasonCodes.contains(QStringLiteral("severe_repetition_corruption"))
        && !assessment.reasonCodes.contains(QStringLiteral("excessive_unprotected_latin"));
}
