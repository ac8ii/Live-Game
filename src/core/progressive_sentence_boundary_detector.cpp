#include "progressive_sentence_boundary_detector.h"

#include "progressive_utterance_accumulator.h"

#include <QRegularExpression>
#include <QStringList>

namespace
{
QString stripTerminalForBoundary(QString text)
{
    text = ProgressiveUtteranceAccumulator::normalizeSource(text);
    text.replace(QRegularExpression(QStringLiteral("[.?!]+$")), QString());
    text.replace(QRegularExpression(QStringLiteral("[\\p{P}\\p{S}]")), QStringLiteral(" "));
    return text.simplified();
}

QStringList wordsForBoundary(const QString &text)
{
    const QString normalized = stripTerminalForBoundary(text);
    return normalized.split(QLatin1Char(' '), Qt::SkipEmptyParts);
}

bool wordsArePrefix(const QStringList &prefix, const QStringList &full)
{
    if (prefix.isEmpty() || prefix.size() > full.size())
    {
        return false;
    }
    for (int i = 0; i < prefix.size(); ++i)
    {
        if (prefix.at(i) != full.at(i))
        {
            return false;
        }
    }
    return true;
}

int orderedSharedWords(const QStringList &previousWords, const QStringList &candidateWords)
{
    int shared = 0;
    int start = 0;
    for (const QString &word : previousWords)
    {
        if (word.size() < 3)
        {
            continue;
        }
        for (int i = start; i < candidateWords.size(); ++i)
        {
            if (candidateWords.at(i) == word)
            {
                ++shared;
                start = i + 1;
                break;
            }
        }
    }
    return shared;
}

bool hasTerminalPunctuation(const QString &text)
{
    const QString trimmed = text.trimmed();
    return trimmed.endsWith(QLatin1Char('.'))
        || trimmed.endsWith(QLatin1Char('?'))
        || trimmed.endsWith(QLatin1Char('!'));
}

bool isEllipsisAt(const QString &text, const int index)
{
    return index >= 0
        && index + 2 < text.size()
        && text.at(index) == QLatin1Char('.')
        && text.at(index + 1) == QLatin1Char('.')
        && text.at(index + 2) == QLatin1Char('.');
}

bool looksLikeAbbreviation(const QString &text, const int terminalIndex)
{
    int start = terminalIndex - 1;
    while (start >= 0 && text.at(start).isLetter())
    {
        --start;
    }
    const QString token = text.mid(start + 1, terminalIndex - start - 1).toLower();
    static const QStringList abbreviations = {
        QStringLiteral("mr"),
        QStringLiteral("mrs"),
        QStringLiteral("ms"),
        QStringLiteral("dr"),
        QStringLiteral("prof"),
        QStringLiteral("sr"),
        QStringLiteral("jr"),
        QStringLiteral("st"),
        QStringLiteral("vs"),
        QStringLiteral("etc")
    };
    return abbreviations.contains(token);
}

bool nextSentenceStartsClearly(const QString &text, const int afterTerminal)
{
    int i = afterTerminal;
    while (i < text.size() && text.at(i).isSpace())
    {
        ++i;
    }
    return i < text.size() && (text.at(i).isUpper() || text.at(i).isDigit() || text.at(i) == QLatin1Char('"'));
}
}

ProgressiveSentenceBoundaryDecision
ProgressiveSentenceBoundaryDetector::decide(const ProgressiveSentenceBoundaryInput &input) const
{
    ProgressiveSentenceBoundaryDecision decision;
    decision.previousText = input.previousText;
    decision.newText = input.newText;
    decision.activeUtteranceId = input.activeUtteranceId;

    const QString previous = ProgressiveUtteranceAccumulator::normalizeSource(input.previousText);
    const QString candidate = ProgressiveUtteranceAccumulator::normalizeSource(input.newText);
    if (previous.isEmpty() || candidate.isEmpty())
    {
        decision.shouldKeepActiveUtterance = true;
        decision.reason = ProgressiveSentenceBoundaryReason::None;
        decision.confidence = 0.0;
        decision.explanation = QStringLiteral("empty_previous_or_candidate_keeps_active_state");
        return decision;
    }

    const QString previousEpoch = input.previousEpochId.trimmed();
    const QString candidateEpoch = input.newEpochId.trimmed();
    const bool sameEpoch = previousEpoch.isEmpty()
        || candidateEpoch.isEmpty()
        || previousEpoch.compare(candidateEpoch, Qt::CaseInsensitive) == 0;

    const QString previousStripped = stripTerminalForBoundary(previous);
    const QString candidateStripped = stripTerminalForBoundary(candidate);
    const QStringList previousWords = wordsForBoundary(previous);
    const QStringList candidateWords = wordsForBoundary(candidate);

    if (previousStripped == candidateStripped
        || wordsArePrefix(previousWords, candidateWords)
        || wordsArePrefix(candidateWords, previousWords)
        || candidateStripped.startsWith(previousStripped + QLatin1Char(' '))
        || candidateStripped.contains(previousStripped))
    {
        decision.shouldKeepActiveUtterance = true;
        decision.reason = ProgressiveSentenceBoundaryReason::None;
        decision.confidence = 0.96;
        decision.explanation = QStringLiteral("same_epoch_prefix_or_containment_growth_keeps_active_utterance");
        return decision;
    }

    const int sharedOrdered = orderedSharedWords(previousWords, candidateWords);
    const int comparableWords = qMax(1, qMin(previousWords.size(), candidateWords.size()));
    const double overlapRatio = static_cast<double>(sharedOrdered) / static_cast<double>(comparableWords);
    if (sameEpoch && (overlapRatio >= 0.45 || sharedOrdered >= 2))
    {
        decision.shouldKeepActiveUtterance = true;
        decision.reason = ProgressiveSentenceBoundaryReason::None;
        decision.confidence = qMin(0.95, 0.70 + overlapRatio * 0.25);
        decision.explanation = QStringLiteral("same_epoch_strong_lexical_overlap_treated_as_tail_correction");
        return decision;
    }

    if (!sameEpoch)
    {
        decision.shouldStartNewUtterance = true;
        decision.shouldFinalizeCurrent = true;
        decision.shouldKeepActiveUtterance = false;
        decision.reason = ProgressiveSentenceBoundaryReason::SourceEpochChanged;
        decision.confidence = 0.90;
        decision.explanation = QStringLiteral("source_epoch_changed_without_same_sentence_overlap");
        return decision;
    }

    if (input.finalSource
        && hasTerminalPunctuation(previous)
        && hasTerminalPunctuation(candidate)
        && overlapRatio < 0.25
        && !previousWords.isEmpty()
        && candidateWords.size() >= 2)
    {
        decision.shouldStartNewUtterance = true;
        decision.shouldFinalizeCurrent = true;
        decision.shouldKeepActiveUtterance = false;
        decision.reason = ProgressiveSentenceBoundaryReason::SemanticComplete;
        decision.confidence = 0.76;
        decision.explanation = QStringLiteral("same_epoch_complete_unrelated_sentences_exceed_boundary_threshold");
        return decision;
    }

    decision.shouldKeepActiveUtterance = true;
    decision.reason = ProgressiveSentenceBoundaryReason::Unknown;
    decision.confidence = 0.40;
    decision.explanation = QStringLiteral("uncertain_boundary_keeps_active_utterance_to_avoid_false_split");
    return decision;
}

QString ProgressiveSentenceBoundaryDetector::reasonName(const ProgressiveSentenceBoundaryReason reason)
{
    switch (reason)
    {
    case ProgressiveSentenceBoundaryReason::None: return QStringLiteral("none");
    case ProgressiveSentenceBoundaryReason::Silence: return QStringLiteral("silence");
    case ProgressiveSentenceBoundaryReason::Punctuation: return QStringLiteral("punctuation");
    case ProgressiveSentenceBoundaryReason::SemanticComplete: return QStringLiteral("semantic_complete");
    case ProgressiveSentenceBoundaryReason::SpeakerReset: return QStringLiteral("speaker_reset");
    case ProgressiveSentenceBoundaryReason::Timeout: return QStringLiteral("timeout");
    case ProgressiveSentenceBoundaryReason::SourceEpochChanged: return QStringLiteral("source_epoch_changed");
    case ProgressiveSentenceBoundaryReason::MultiSentenceSplit: return QStringLiteral("multi_sentence_split");
    case ProgressiveSentenceBoundaryReason::Unknown:
    default: return QStringLiteral("unknown");
    }
}

QVector<QString> ProgressiveSentenceBoundaryDetector::splitCompleteSentences(const QString &text)
{
    QVector<QString> sentences;
    const QString trimmed = text.trimmed();
    if (trimmed.isEmpty())
    {
        return sentences;
    }

    int start = 0;
    for (int i = 0; i < trimmed.size(); ++i)
    {
        const QChar ch = trimmed.at(i);
        if (ch != QLatin1Char('.') && ch != QLatin1Char('?') && ch != QLatin1Char('!'))
        {
            continue;
        }
        if (ch == QLatin1Char('.') && (isEllipsisAt(trimmed, i) || looksLikeAbbreviation(trimmed, i)))
        {
            if (isEllipsisAt(trimmed, i))
            {
                i += 2;
            }
            continue;
        }
        if (i + 1 < trimmed.size() && !trimmed.at(i + 1).isSpace())
        {
            continue;
        }
        if (i + 1 < trimmed.size() && !nextSentenceStartsClearly(trimmed, i + 1))
        {
            continue;
        }
        const QString sentence = trimmed.mid(start, i - start + 1).trimmed();
        if (!sentence.isEmpty())
        {
            sentences.append(sentence);
        }
        start = i + 1;
        while (start < trimmed.size() && trimmed.at(start).isSpace())
        {
            ++start;
        }
    }

    const QString remainder = trimmed.mid(start).trimmed();
    if (!remainder.isEmpty())
    {
        sentences.append(remainder);
    }
    if (sentences.size() <= 1)
    {
        sentences.clear();
    }
    return sentences;
}

bool ProgressiveSentenceBoundaryDetector::hasMultipleCompleteSentences(const QString &text)
{
    return splitCompleteSentences(text).size() > 1;
}
