#include "core/source_transcript_quality_gate.h"

#include <QRegularExpression>

#include "core/utility.h"

namespace
{
QString comparable(QString text)
{
    text = text.toCaseFolded();
    text.replace(QRegularExpression(QStringLiteral("[^\\p{L}\\p{N}']+")), QStringLiteral(" "));
    text.replace(QRegularExpression(QStringLiteral("\\s+")), QStringLiteral(" "));
    return text.trimmed();
}

QStringList wordsOf(const QString &text)
{
    const QString normalized = comparable(text);
    return normalized.split(QLatin1Char(' '), Qt::SkipEmptyParts);
}

bool hasAdjacentPhraseLoop(const QStringList &words, int *loopWords = nullptr)
{
    for (int length = 2; length <= 8; ++length)
    {
        if (words.size() < length * 2)
        {
            continue;
        }
        for (int start = 0; start + (length * 2) <= words.size(); ++start)
        {
            bool same = true;
            for (int offset = 0; offset < length; ++offset)
            {
                if (words.at(start + offset) != words.at(start + length + offset))
                {
                    same = false;
                    break;
                }
            }
            if (same)
            {
                if (loopWords != nullptr)
                {
                    *loopWords = length;
                }
                return true;
            }
        }
    }
    return false;
}

bool mostlyPunctuationOrSymbols(const QString &text)
{
    if (text.trimmed().isEmpty())
    {
        return false;
    }
    int alphaNumeric = 0;
    int punctuation = 0;
    for (const QChar ch : text)
    {
        if (ch.isLetterOrNumber())
        {
            ++alphaNumeric;
        }
        else if (!ch.isSpace())
        {
            ++punctuation;
        }
    }
    return punctuation >= 6 && punctuation > alphaNumeric;
}

bool unexpectedMixedScript(const QString &text, const QString &languageHint)
{
    const QString hint = languageHint.trimmed().toLower();
    if (!hint.isEmpty() && hint != QStringLiteral("en") && hint != QStringLiteral("english"))
    {
        return false;
    }

    int latin = 0;
    int arabic = 0;
    for (const QChar ch : text)
    {
        const ushort code = ch.unicode();
        if ((code >= 0x0041 && code <= 0x005A) || (code >= 0x0061 && code <= 0x007A))
        {
            ++latin;
        }
        else if (code >= 0x0600 && code <= 0x06FF)
        {
            ++arabic;
        }
    }
    return latin >= 4 && arabic >= 4;
}

bool hasNoiseMarkerDominance(const QString &text)
{
    static const QRegularExpression markerPattern(
        QStringLiteral("\\b(?:music|noise|inaudible|background|applause|explosion|sound|silence|static)\\b"),
        QRegularExpression::CaseInsensitiveOption);
    const QStringList words = wordsOf(text);
    if (words.isEmpty())
    {
        return false;
    }
    int markers = 0;
    auto it = markerPattern.globalMatch(text);
    while (it.hasNext())
    {
        it.next();
        ++markers;
    }
    return markers >= 2 && markers * 2 >= words.size();
}

} // namespace

SourceTranscriptQualityDecision SourceTranscriptQualityGate::evaluate(const QString &text,
                                                                      const SttResult &result,
                                                                      const QString &languageHint)
{
    SourceTranscriptQualityDecision decision;
    decision.text = Utility::normalizeDisplayText(text);
    if (decision.text.isEmpty())
    {
        decision.confidence = result.audioAnalysis.speechPresenceScore >= 0.45
            ? SourceConfidence::Low
            : SourceConfidence::Corrupted;
        decision.needsRescue = result.audioAnalysis.speechPresenceScore >= 0.45;
        decision.suppressTranslation = true;
        decision.reasons.append(QStringLiteral("empty_transcript"));
        return decision;
    }

    const QStringList words = wordsOf(decision.text);
    int loopWords = 0;
    if (hasAdjacentPhraseLoop(words, &loopWords))
    {
        decision.reasons.append(QStringLiteral("adjacent_phrase_loop_%1_words").arg(loopWords));
        decision.needsRescue = true;
        decision.confidence = SourceConfidence::Low;
    }
    if (mostlyPunctuationOrSymbols(decision.text))
    {
        decision.reasons.append(QStringLiteral("punctuation_or_symbol_spam"));
        decision.needsRescue = true;
        decision.confidence = SourceConfidence::Corrupted;
    }
    if (unexpectedMixedScript(decision.text, languageHint))
    {
        decision.reasons.append(QStringLiteral("unexpected_mixed_latin_arabic_source"));
        decision.needsRescue = true;
        decision.confidence = SourceConfidence::Low;
    }
    if (hasNoiseMarkerDominance(decision.text))
    {
        decision.reasons.append(QStringLiteral("noise_marker_dominance"));
        decision.needsRescue = true;
        decision.confidence = SourceConfidence::Corrupted;
    }

    const bool tooShortForEvidence = words.size() <= 1
        && result.audioAnalysis.speechPresenceScore >= 0.62
        && result.windowEndMs > result.windowStartMs
        && (result.windowEndMs - result.windowStartMs) >= 900;
    if (tooShortForEvidence)
    {
        decision.reasons.append(QStringLiteral("too_short_for_strong_speech_evidence"));
        decision.needsRescue = true;
        if (decision.confidence == SourceConfidence::High || decision.confidence == SourceConfidence::Medium)
        {
            decision.confidence = SourceConfidence::Low;
        }
    }

    if (result.audioAnalysis.noiseRisk == NoiseRisk::High && decision.confidence == SourceConfidence::High)
    {
        decision.confidence = SourceConfidence::Medium;
        decision.reasons.append(QStringLiteral("high_noise_risk"));
    }

    if (decision.confidence == SourceConfidence::Corrupted)
    {
        decision.suppressTranslation = true;
    }
    else if (decision.confidence == SourceConfidence::Low
             && (words.size() <= 1 || mostlyPunctuationOrSymbols(decision.text)))
    {
        decision.suppressTranslation = true;
    }

    if (decision.reasons.isEmpty())
    {
        decision.reasons.append(QStringLiteral("accepted"));
    }
    return decision;
}

QString SourceTranscriptQualityGate::sourceConfidenceLabel(const SourceConfidence confidence)
{
    switch (confidence)
    {
    case SourceConfidence::High:
        return QStringLiteral("high");
    case SourceConfidence::Medium:
        return QStringLiteral("medium");
    case SourceConfidence::Low:
        return QStringLiteral("low");
    case SourceConfidence::Corrupted:
        return QStringLiteral("corrupted");
    }
    return QStringLiteral("unknown");
}
