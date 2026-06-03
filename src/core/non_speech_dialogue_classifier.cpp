#include "core/non_speech_dialogue_classifier.h"

#include <QRegularExpression>
#include <QSet>

#include "core/utility.h"

namespace
{

QString comparable(QString text)
{
    text = Utility::normalizeDisplayText(text).toCaseFolded();
    text.replace(QRegularExpression(QStringLiteral("[^\\p{L}\\p{N}']+")), QStringLiteral(" "));
    text.replace(QRegularExpression(QStringLiteral("\\s+")), QStringLiteral(" "));
    return text.trimmed();
}

QStringList wordsOf(const QString &text)
{
    return comparable(text).split(QLatin1Char(' '), Qt::SkipEmptyParts);
}

bool hasLatinLetter(const QString &text)
{
    for (const QChar ch : text)
    {
        const ushort code = ch.unicode();
        if ((code >= 0x0041 && code <= 0x005A) || (code >= 0x0061 && code <= 0x007A))
        {
            return true;
        }
    }
    return false;
}

bool hasArabicLetter(const QString &text)
{
    for (const QChar ch : text)
    {
        const ushort code = ch.unicode();
        if (code >= 0x0600 && code <= 0x06FF)
        {
            return true;
        }
    }
    return false;
}

bool isExplicitSoundEffectText(const QString &text)
{
    const QString normalized = comparable(text);
    if (normalized.isEmpty())
    {
        return false;
    }

    static const QSet<QString> exactSoundEvents{
        QStringLiteral("noise"),
        QStringLiteral("background noise"),
        QStringLiteral("static"),
        QStringLiteral("silence"),
        QStringLiteral("inaudible"),
        QStringLiteral("music"),
        QStringLiteral("background music"),
        QStringLiteral("applause"),
        QStringLiteral("laughter"),
        QStringLiteral("laughs"),
        QStringLiteral("meow"),
        QStringLiteral("mew"),
        QStringLiteral("meow meow"),
        QStringLiteral("cat meow"),
        QStringLiteral("cat meowing"),
        QStringLiteral("woof"),
        QStringLiteral("woof woof"),
        QStringLiteral("bark"),
        QStringLiteral("barking"),
        QStringLiteral("dog bark"),
        QStringLiteral("dog barking"),
        QStringLiteral("scratch"),
        QStringLiteral("scratching"),
        QStringLiteral("keyboard"),
        QStringLiteral("keyboard noise"),
        QStringLiteral("mouse click"),
        QStringLiteral("clicking"),
        QStringLiteral("click"),
        QStringLiteral("beep"),
        QStringLiteral("boom"),
        QStringLiteral("thud")
    };
    if (exactSoundEvents.contains(normalized))
    {
        return true;
    }

    static const QRegularExpression wrappedSound(
        QStringLiteral("^\\s*[\\[(（(]\\s*(?:noise|background noise|static|silence|inaudible|music|background music|applause|laughter|laughs|meow|mew|cat meow|cat meowing|woof|bark|barking|dog bark|dog barking|scratch|scratching|keyboard|keyboard noise|mouse click|clicking|click|beep|boom|thud)\\s*[\\])）)]\\s*$"),
        QRegularExpression::CaseInsensitiveOption);
    return wrappedSound.match(Utility::normalizeDisplayText(text)).hasMatch();
}

bool isAmbiguousShortDialogue(const QStringList &words)
{
    if (words.isEmpty() || words.size() > 2)
    {
        return false;
    }

    static const QSet<QString> shortDialogueWords{
        QStringLiteral("hi"),
        QStringLiteral("hey"),
        QStringLiteral("hello"),
        QStringLiteral("go"),
        QStringLiteral("move"),
        QStringLiteral("run"),
        QStringLiteral("help"),
        QStringLiteral("wait"),
        QStringLiteral("stop"),
        QStringLiteral("now"),
        QStringLiteral("yes"),
        QStringLiteral("no"),
        QStringLiteral("okay"),
        QStringLiteral("ok"),
        QStringLiteral("here"),
        QStringLiteral("back")
    };

    for (const QString &word : words)
    {
        if (!shortDialogueWords.contains(word))
        {
            return false;
        }
    }
    return true;
}

qint64 inputDurationMs(const SttResult &result)
{
    if (result.sttInputDurationMs > 0)
    {
        return result.sttInputDurationMs;
    }
    if (result.windowEndMs > result.windowStartMs)
    {
        return qMax<qint64>(0, result.windowEndMs - result.windowStartMs);
    }
    if (result.segmentEmittedAtMs > result.segmentOpenedAtMs)
    {
        return qMax<qint64>(0, result.segmentEmittedAtMs - result.segmentOpenedAtMs);
    }
    return 0;
}

double acousticEvidenceScore(const SttResult &result)
{
    const qint64 duration = inputDurationMs(result);
    const double durationScore = duration >= 450 ? 1.0 : (duration > 0 ? 0.45 : 0.0);
    const double voiceRatio = duration > 0 && result.sttInputVoiceMs > 0
        ? static_cast<double>(result.sttInputVoiceMs) / static_cast<double>(duration)
        : result.audioAnalysis.voicedFrameRatio;
    const double voiceScore = qBound(0.0, voiceRatio / 0.34, 1.0);
    const double presenceScore = qBound(0.0, result.audioAnalysis.speechPresenceScore / 0.55, 1.0);
    const double bandScore = qBound(0.0, result.audioAnalysis.speechBandEnergyRatio / 0.36, 1.0);
    const double snrScore = qBound(0.0, (result.audioAnalysis.snrEstimateDb + 2.0) / 14.0, 1.0);
    const double energyRms = result.sttInputRms > 0.0 ? result.sttInputRms : result.audioAnalysis.rmsLevel;
    const double energyPeak = result.sttInputPeak > 0.0 ? result.sttInputPeak : result.audioAnalysis.peakLevel;
    const double energyScore = (energyRms >= 0.010 || energyPeak >= 0.030) ? 1.0 : 0.25;
    double score = (durationScore * 0.12)
        + (voiceScore * 0.26)
        + (presenceScore * 0.26)
        + (bandScore * 0.16)
        + (snrScore * 0.10)
        + (energyScore * 0.10);
    if (result.audioAnalysis.noiseRisk == NoiseRisk::High && result.audioAnalysis.snrEstimateDb < 6.0)
    {
        score -= 0.18;
    }
    if (result.audioAnalysis.silenceRatio >= 0.82 && voiceRatio < 0.16)
    {
        score -= 0.16;
    }
    return qBound(0.0, score, 1.0);
}

double providerConfidenceScore(const SttResult &result)
{
    double score = 0.5;
    if (result.providerTokenLogprobCount > 0)
    {
        if (result.providerAverageTokenLogprob >= -0.55)
        {
            score += 0.28;
        }
        else if (result.providerAverageTokenLogprob < -1.15)
        {
            score -= 0.28;
        }

        if (result.providerMinTokenLogprob < -2.0)
        {
            score -= 0.12;
        }
    }
    if (result.noSpeechProbability >= 0.0)
    {
        if (result.noSpeechProbability >= 0.70)
        {
            score -= 0.30;
        }
        else if (result.noSpeechProbability <= 0.20)
        {
            score += 0.14;
        }
    }
    if (result.avgLogprob != 0.0)
    {
        if (result.avgLogprob < -1.0)
        {
            score -= 0.22;
        }
        else if (result.avgLogprob > -0.55)
        {
            score += 0.12;
        }
    }
    if (result.compressionRatio > 2.4)
    {
        score -= 0.18;
    }
    return qBound(0.0, score, 1.0);
}

bool hasAcousticEvidence(const SttResult &result)
{
    return inputDurationMs(result) > 0
        || result.sttInputVoiceMs > 0
        || result.sttInputRms > 0.0
        || result.sttInputPeak > 0.0
        || result.audioAnalysis.rmsLevel > 0.0
        || result.audioAnalysis.peakLevel > 0.0
        || result.audioAnalysis.speechPresenceScore > 0.0
        || result.audioAnalysis.voicedFrameRatio > 0.0
        || result.audioAnalysis.speechBandEnergyRatio > 0.0
        || result.audioAnalysis.snrEstimateDb != 0.0;
}

bool weakShortEvidence(const double acousticScore, const double providerScore, const SttResult &result)
{
    if (!hasAcousticEvidence(result)
        && result.providerTokenLogprobCount <= 0
        && result.noSpeechProbability < 0.0
        && result.avgLogprob == 0.0)
    {
        return false;
    }
    if (result.providerTokenLogprobCount > 0 || result.noSpeechProbability >= 0.0 || result.avgLogprob != 0.0)
    {
        return acousticScore < 0.58 || providerScore < 0.42;
    }
    return acousticScore < 0.54;
}

} // namespace

NonSpeechDialogueDecision NonSpeechDialogueClassifier::classify(const QString &text,
                                                                const SttResult &result,
                                                                const QString &languageHint)
{
    NonSpeechDialogueDecision decision;
    decision.acousticScore = acousticEvidenceScore(result);
    decision.providerConfidenceScore = providerConfidenceScore(result);

    const QString normalized = Utility::normalizeDisplayText(text);
    const QStringList words = wordsOf(normalized);
    if (normalized.isEmpty())
    {
        decision.evidenceClass = NonSpeechDialogueEvidenceClass::NonSpeechEvent;
        decision.allowTranslation = false;
        decision.reasons.append(QStringLiteral("empty_transcript"));
        return decision;
    }

    if (isExplicitSoundEffectText(normalized))
    {
        decision.evidenceClass = NonSpeechDialogueEvidenceClass::SoundEffectText;
        decision.allowTranslation = false;
        decision.reasons.append(QStringLiteral("explicit_sound_effect_text"));
        return decision;
    }

    const QString hint = languageHint.trimmed().toLower();
    const bool englishHint = hint.isEmpty() || hint == QStringLiteral("en") || hint == QStringLiteral("english");
    const bool shortText = words.size() <= 2 || normalized.size() <= 10;
    const bool shortNoExpectedScript = englishHint && shortText && !hasLatinLetter(normalized) && !hasArabicLetter(normalized);
    if (shortNoExpectedScript && weakShortEvidence(decision.acousticScore, decision.providerConfidenceScore, result))
    {
        decision.evidenceClass = NonSpeechDialogueEvidenceClass::NonSpeechEvent;
        decision.allowTranslation = false;
        decision.reasons.append(QStringLiteral("short_non_dialogue_script_low_evidence"));
        return decision;
    }

    if (isAmbiguousShortDialogue(words))
    {
        decision.evidenceClass = NonSpeechDialogueEvidenceClass::UncertainShort;
        if (weakShortEvidence(decision.acousticScore, decision.providerConfidenceScore, result))
        {
            decision.allowTranslation = false;
            decision.reasons.append(QStringLiteral("uncertain_short_low_acoustic_or_stt_evidence"));
            return decision;
        }
        decision.reasons.append(QStringLiteral("uncertain_short_strong_evidence"));
        return decision;
    }

    if (decision.acousticScore < 0.34 && decision.providerConfidenceScore < 0.38 && shortText)
    {
        decision.evidenceClass = NonSpeechDialogueEvidenceClass::NonSpeechEvent;
        decision.allowTranslation = false;
        decision.reasons.append(QStringLiteral("short_low_acoustic_and_provider_evidence"));
        return decision;
    }

    decision.evidenceClass = NonSpeechDialogueEvidenceClass::SpeechDialogue;
    decision.allowTranslation = true;
    decision.reasons.append(QStringLiteral("speech_dialogue_evidence"));
    return decision;
}

QString NonSpeechDialogueClassifier::classLabel(const NonSpeechDialogueEvidenceClass evidenceClass)
{
    switch (evidenceClass)
    {
    case NonSpeechDialogueEvidenceClass::SpeechDialogue:
        return QStringLiteral("SPEECH_DIALOGUE");
    case NonSpeechDialogueEvidenceClass::NonSpeechEvent:
        return QStringLiteral("NON_SPEECH_EVENT");
    case NonSpeechDialogueEvidenceClass::UncertainShort:
        return QStringLiteral("UNCERTAIN_SHORT");
    case NonSpeechDialogueEvidenceClass::SoundEffectText:
        return QStringLiteral("SOUND_EFFECT_TEXT");
    }
    return QStringLiteral("UNKNOWN");
}
