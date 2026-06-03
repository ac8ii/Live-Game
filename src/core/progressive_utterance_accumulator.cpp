#include "progressive_utterance_accumulator.h"

#include "logging.h"

#include <QRegularExpression>
#include <QStringList>

namespace
{
QString stripPunctuationForComparison(QString text)
{
    text = ProgressiveUtteranceAccumulator::normalizeSource(text);
    text.remove(QRegularExpression(QStringLiteral("[\\p{P}\\p{S}]")));
    return text.simplified();
}

QStringList wordsFor(const QString &text)
{
    const QString normalized = ProgressiveUtteranceAccumulator::normalizeSource(text);
    if (normalized.isEmpty())
    {
        return {};
    }
    return normalized.split(QLatin1Char(' '), Qt::SkipEmptyParts);
}

int sharedWordCount(const QStringList &a, const QStringList &b)
{
    int shared = 0;
    for (const QString &word : a)
    {
        if (word.size() < 3)
        {
            continue;
        }
        if (b.contains(word))
        {
            ++shared;
        }
    }
    return shared;
}

bool assemblerLike(const LiveTranslationSourceKind kind)
{
    return kind == LiveTranslationSourceKind::AssemblerFinal
        || kind == LiveTranslationSourceKind::MatureSource;
}

QString sourceKindNameForAccum(const LiveTranslationSourceKind kind)
{
    return LiveTranslationPolicy::sourceKindName(kind);
}
}

ProgressiveUtteranceDecision ProgressiveUtteranceAccumulator::observe(const ProgressiveUtteranceInput &input)
{
    ProgressiveUtteranceDecision decision;
    decision.sourceText = input.sourceText;
    decision.normalizedSourceText = normalizeSource(input.sourceText);
    decision.sourceSequenceId = input.sourceSequenceId;
    decision.sourceRevision = input.sourceRevision;
    decision.sourceKind = input.sourceKind;

    if (!input.dialogueAllowed || decision.normalizedSourceText.isEmpty())
    {
        decision.reason = QStringLiteral("utterance_rejected_unrelated");
        return decision;
    }

    const qint64 nowMs = input.observedAtMs > 0 ? input.observedAtMs : QDateTime::currentMSecsSinceEpoch();
    State *state = stateForHint(input.utteranceIdHint, input.sourceUnitId);
    if (state == nullptr)
    {
        const QString utteranceId = allocateUtteranceId(input.utteranceIdHint, input.sourceUnitId);
        State next;
        next.utteranceId = utteranceId;
        next.utteranceHint = input.utteranceIdHint.trimmed();
        next.sourceUnitId = input.sourceUnitId;
        next.latestSource = input.sourceText;
        next.latestNormalizedSource = decision.normalizedSourceText;
        next.latestSequenceId = input.sourceSequenceId;
        next.latestRevision = input.sourceRevision;
        next.latestKind = input.sourceKind;
        next.startedAtMs = nowMs;
        next.lastUpdateAtMs = nowMs;
        m_states.insert(utteranceId, next);

        decision.accepted = true;
        decision.startsNewUtterance = true;
        decision.shouldTranslate = input.finalSource || decision.normalizedSourceText.split(QLatin1Char(' '), Qt::SkipEmptyParts).size() >= 2;
        decision.utteranceId = utteranceId;
        decision.reason = QStringLiteral("utterance_started");
        decision.boundaryReason = QStringLiteral("none");
        decision.boundaryConfidence = 0.0;
        logInfo(QStringLiteral("SubtitleTiming"),
                QStringLiteral("ACCUM_ACTIVE_UTTERANCE_STARTED utterance_id=%1 source_sequence_id=%2 source_revision=%3 reason=%4")
                    .arg(utteranceId,
                         QString::number(input.sourceSequenceId),
                         QString::number(input.sourceRevision),
                         decision.reason));
        return decision;
    }

    decision.utteranceId = state->utteranceId;
    if (isStale(*state, input.sourceSequenceId, input.sourceRevision))
    {
        decision.stale = true;
        decision.reason = QStringLiteral("utterance_rejected_stale");
        return decision;
    }

    if (state->latestNormalizedSource == decision.normalizedSourceText)
    {
        decision.duplicate = true;
        decision.reason = QStringLiteral("utterance_exact_duplicate_ignored");
        return decision;
    }

    if (punctuationOnlyDuplicate(state->latestNormalizedSource, decision.normalizedSourceText))
    {
        decision.duplicate = true;
        decision.reason = QStringLiteral("utterance_punctuation_only_ignored");
        return decision;
    }

    ProgressiveSentenceBoundaryDecision boundary =
        m_boundaryDetector.decide(ProgressiveSentenceBoundaryInput{
            state->utteranceId,
            state->latestSource,
            input.sourceText,
            normalizedEpochId(state->utteranceHint),
            normalizedEpochId(input.utteranceIdHint),
            input.sourceKind,
            input.finalSource,
            nowMs,
            state->lastUpdateAtMs
        });
    logInfo(QStringLiteral("SubtitleTiming"),
            QStringLiteral("SENTENCE_BOUNDARY_DECISION activeUtteranceId=%1 previousText=%2 newText=%3 shouldStartNewUtterance=%4 shouldFinalizeCurrent=%5 shouldKeepActiveUtterance=%6 reason=%7 confidence=%8 explanation=%9")
                .arg(state->utteranceId,
                     state->latestSource.left(160),
                     input.sourceText.left(160),
                     boundary.shouldStartNewUtterance ? QStringLiteral("true") : QStringLiteral("false"),
                     boundary.shouldFinalizeCurrent ? QStringLiteral("true") : QStringLiteral("false"),
                     boundary.shouldKeepActiveUtterance ? QStringLiteral("true") : QStringLiteral("false"),
                     ProgressiveSentenceBoundaryDetector::reasonName(boundary.reason),
                     QString::number(boundary.confidence, 'f', 2),
                     boundary.explanation));

    if (assemblerLike(input.sourceKind) && input.finalSource && boundary.shouldKeepActiveUtterance)
    {
        logInfo(QStringLiteral("SubtitleTiming"),
                QStringLiteral("ACCUM_SOURCE_BOUNDARY_HINT_DOWNGRADED sourceKind=%1 sourceReason=%2 previousText=%3 newText=%4 final=%5 explanation=%6")
                    .arg(sourceKindNameForAccum(input.sourceKind),
                         QStringLiteral("assembler_or_mature_final"),
                         state->latestSource.left(160),
                         input.sourceText.left(160),
                         input.finalSource ? QStringLiteral("true") : QStringLiteral("false"),
                         boundary.explanation));
    }

    if (boundary.shouldStartNewUtterance
        && boundary.confidence >= 0.75
        && boundary.reason != ProgressiveSentenceBoundaryReason::Unknown)
    {
        return makeBoundaryDecision(state, input, decision.normalizedSourceText, boundary, nowMs);
    }

    if (boundary.shouldStartNewUtterance)
    {
        logInfo(QStringLiteral("SubtitleTiming"),
                QStringLiteral("ACCUM_FALSE_BOUNDARY_AVOIDED utterance_id=%1 source_sequence_id=%2 source_revision=%3 reason=%4 confidence=%5 explanation=%6")
                    .arg(state->utteranceId,
                         QString::number(input.sourceSequenceId),
                         QString::number(input.sourceRevision),
                         ProgressiveSentenceBoundaryDetector::reasonName(boundary.reason),
                         QString::number(boundary.confidence, 'f', 2),
                         boundary.explanation));
    }

    return keepActiveDecision(state, input, decision.normalizedSourceText, boundary, nowMs);
}

void ProgressiveUtteranceAccumulator::finalizeUtterance(const QString &utteranceId)
{
    auto it = m_states.find(utteranceId);
    if (it != m_states.end())
    {
        it->finalized = true;
        logInfo(QStringLiteral("SubtitleTiming"),
                QStringLiteral("ACCUM_ACTIVE_UTTERANCE_FINALIZED utterance_id=%1 reason=explicit_finalize")
                    .arg(utteranceId));
    }
}

void ProgressiveUtteranceAccumulator::reset()
{
    m_states.clear();
    m_generatedId = 0;
}

QString ProgressiveUtteranceAccumulator::normalizeSource(const QString &text)
{
    return text.toLower().simplified();
}

bool ProgressiveUtteranceAccumulator::punctuationOnlyDuplicate(const QString &previous, const QString &candidate)
{
    return !previous.trimmed().isEmpty()
        && stripPunctuationForComparison(previous) == stripPunctuationForComparison(candidate);
}

bool ProgressiveUtteranceAccumulator::materiallyExtendsSource(const QString &previous, const QString &candidate)
{
    const QString prev = normalizeSource(previous);
    const QString next = normalizeSource(candidate);
    if (prev.isEmpty() || next.isEmpty() || prev == next || next.size() <= prev.size())
    {
        return false;
    }
    if (next.startsWith(prev + QLatin1Char(' ')) || next.startsWith(prev))
    {
        return next.size() >= prev.size() + 4;
    }
    const QStringList previousWords = wordsFor(prev);
    const QStringList candidateWords = wordsFor(next);
    if (candidateWords.size() < previousWords.size() + 2)
    {
        return false;
    }
    const int shared = sharedWordCount(previousWords, candidateWords);
    return shared >= qMin(2, previousWords.size()) && next.size() >= prev.size() + 10;
}

bool ProgressiveUtteranceAccumulator::likelySameUtterance(const QString &previous,
                                                          const QString &candidate,
                                                          const LiveTranslationSourceKind sourceKind)
{
    const QString prev = normalizeSource(previous);
    const QString next = normalizeSource(candidate);
    if (prev.isEmpty() || next.isEmpty())
    {
        return false;
    }
    if (prev == next || punctuationOnlyDuplicate(prev, next))
    {
        return true;
    }
    if (materiallyExtendsSource(prev, next))
    {
        return true;
    }
    const ProgressiveSentenceBoundaryDecision boundary =
        ProgressiveSentenceBoundaryDetector().decide(ProgressiveSentenceBoundaryInput{
            QString(),
            previous,
            candidate,
            QStringLiteral("same"),
            QStringLiteral("same"),
            sourceKind,
            false,
            0,
            0
        });
    if (boundary.shouldKeepActiveUtterance && boundary.confidence >= 0.70)
    {
        return true;
    }
    if (assemblerLike(sourceKind) && next.size() > prev.size() + 12)
    {
        const QStringList previousWords = wordsFor(prev);
        const QStringList candidateWords = wordsFor(next);
        const int shared = sharedWordCount(previousWords, candidateWords);
        return shared > 0 || previousWords.size() <= 2;
    }
    return false;
}

ProgressiveUtteranceAccumulator::State *ProgressiveUtteranceAccumulator::stateForHint(const QString &hint,
                                                                                      const QString &sourceUnitId)
{
    const QString trimmedHint = hint.trimmed();
    const QString normalizedHint = normalizedEpochId(trimmedHint);
    if (!trimmedHint.isEmpty())
    {
        auto it = m_states.find(trimmedHint);
        if (it != m_states.end())
        {
            return &(*it);
        }
        auto epochIt = m_states.find(QStringLiteral("speech-epoch:%1").arg(trimmedHint));
        if (epochIt != m_states.end())
        {
            return &(*epochIt);
        }
        for (auto stateIt = m_states.begin(); stateIt != m_states.end(); ++stateIt)
        {
            if (!stateIt->finalized && normalizedEpochId(stateIt->utteranceHint).compare(normalizedHint, Qt::CaseInsensitive) == 0)
            {
                return &(*stateIt);
            }
        }
    }
    const QString trimmedSourceUnit = sourceUnitId.trimmed();
    if (!trimmedSourceUnit.isEmpty())
    {
        auto it = m_states.find(trimmedSourceUnit);
        if (it != m_states.end())
        {
            return &(*it);
        }
    }
    return nullptr;
}

QString ProgressiveUtteranceAccumulator::allocateUtteranceId(const QString &hint, const QString &sourceUnitId)
{
    const QString trimmedHint = hint.trimmed();
    if (!trimmedHint.isEmpty() && !m_states.contains(trimmedHint))
    {
        return trimmedHint.startsWith(QStringLiteral("speech-epoch:"))
            ? trimmedHint
            : QStringLiteral("speech-epoch:%1").arg(trimmedHint);
    }
    const QString trimmedSourceUnit = sourceUnitId.trimmed();
    if (!trimmedSourceUnit.isEmpty() && !m_states.contains(trimmedSourceUnit))
    {
        return trimmedSourceUnit;
    }
    ++m_generatedId;
    return QStringLiteral("progressive-utterance:%1").arg(m_generatedId);
}

bool ProgressiveUtteranceAccumulator::isStale(const State &state, const qint64 sequenceId, const int revision) const
{
    if (sequenceId > 0 && state.latestSequenceId > 0 && sequenceId < state.latestSequenceId)
    {
        return true;
    }
    return sequenceId == state.latestSequenceId
        && revision > 0
        && state.latestRevision > 0
        && revision < state.latestRevision;
}

ProgressiveUtteranceDecision ProgressiveUtteranceAccumulator::makeBoundaryDecision(State *state,
                                                                                   const ProgressiveUtteranceInput &input,
                                                                                   const QString &normalized,
                                                                                   const ProgressiveSentenceBoundaryDecision &boundary,
                                                                                   const qint64 nowMs)
{
    ProgressiveUtteranceDecision decision;
    const QString previousUtteranceId = state != nullptr ? state->utteranceId : QString();
    if (state != nullptr)
    {
        state->finalized = true;
        logInfo(QStringLiteral("SubtitleTiming"),
                QStringLiteral("ACCUM_ACTIVE_UTTERANCE_FINALIZED utterance_id=%1 source_sequence_id=%2 source_revision=%3 reason=%4 confidence=%5")
                    .arg(previousUtteranceId,
                         QString::number(input.sourceSequenceId),
                         QString::number(input.sourceRevision),
                         ProgressiveSentenceBoundaryDetector::reasonName(boundary.reason),
                         QString::number(boundary.confidence, 'f', 2)));
    }

    const QString boundaryId = allocateUtteranceId(input.utteranceIdHint + QStringLiteral(":next"), input.sourceUnitId + QStringLiteral(":next"));
    State next;
    next.utteranceId = boundaryId;
    next.utteranceHint = input.utteranceIdHint.trimmed();
    next.sourceUnitId = input.sourceUnitId;
    next.latestSource = input.sourceText;
    next.latestNormalizedSource = normalized;
    next.latestSequenceId = input.sourceSequenceId;
    next.latestRevision = input.sourceRevision;
    next.latestKind = input.sourceKind;
    next.startedAtMs = nowMs;
    next.lastUpdateAtMs = nowMs;
    m_states.insert(boundaryId, next);
    decision.accepted = true;
    decision.startsNewUtterance = true;
    decision.shouldTranslate = true;
    decision.utteranceId = boundaryId;
    decision.sourceText = input.sourceText;
    decision.normalizedSourceText = normalized;
    decision.sourceSequenceId = input.sourceSequenceId;
    decision.sourceRevision = input.sourceRevision;
    decision.sourceKind = input.sourceKind;
    decision.reason = QStringLiteral("utterance_boundary_%1").arg(ProgressiveSentenceBoundaryDetector::reasonName(boundary.reason));
    decision.boundaryReason = ProgressiveSentenceBoundaryDetector::reasonName(boundary.reason);
    decision.boundaryExplanation = boundary.explanation;
    decision.boundaryConfidence = boundary.confidence;
    logInfo(QStringLiteral("SubtitleTiming"),
            QStringLiteral("ACCUM_NEW_BOUNDARY_ACCEPTED previous_utterance_id=%1 new_utterance_id=%2 source_sequence_id=%3 source_revision=%4 reason=%5 confidence=%6 explanation=%7")
                .arg(previousUtteranceId.isEmpty() ? QStringLiteral("-") : previousUtteranceId,
                     boundaryId,
                     QString::number(input.sourceSequenceId),
                     QString::number(input.sourceRevision),
                     ProgressiveSentenceBoundaryDetector::reasonName(boundary.reason),
                     QString::number(boundary.confidence, 'f', 2),
                     boundary.explanation));
    return decision;
}

ProgressiveUtteranceDecision ProgressiveUtteranceAccumulator::keepActiveDecision(State *state,
                                                                                 const ProgressiveUtteranceInput &input,
                                                                                 const QString &normalized,
                                                                                 const ProgressiveSentenceBoundaryDecision &boundary,
                                                                                 const qint64 nowMs)
{
    ProgressiveUtteranceDecision decision;
    decision.sourceText = input.sourceText;
    decision.normalizedSourceText = normalized;
    decision.sourceSequenceId = input.sourceSequenceId;
    decision.sourceRevision = input.sourceRevision;
    decision.sourceKind = input.sourceKind;
    decision.utteranceId = state->utteranceId;
    decision.accepted = true;

    const bool extended = materiallyExtendsSource(state->latestNormalizedSource, normalized);
    const bool tailCorrection = !extended
        && !punctuationOnlyDuplicate(state->latestNormalizedSource, normalized)
        && state->latestNormalizedSource != normalized;

    state->latestSource = input.sourceText;
    state->latestNormalizedSource = normalized;
    state->latestSequenceId = input.sourceSequenceId;
    state->latestRevision = input.sourceRevision;
    state->latestKind = input.sourceKind;
    state->lastUpdateAtMs = nowMs;
    state->finalized = false;

    decision.shouldTranslate = input.finalSource || extended || tailCorrection;
    decision.finalized = false;
    decision.boundaryReason = ProgressiveSentenceBoundaryDetector::reasonName(boundary.reason);
    decision.boundaryExplanation = boundary.explanation;
    decision.boundaryConfidence = boundary.confidence;
    if (extended)
    {
        decision.reason = QStringLiteral("utterance_extended_by_source");
        logInfo(QStringLiteral("SubtitleTiming"),
                QStringLiteral("ACCUM_ACTIVE_UTTERANCE_EXTENDED utterance_id=%1 source_sequence_id=%2 source_revision=%3 source_length=%4 boundary_reason=%5 confidence=%6")
                    .arg(state->utteranceId,
                         QString::number(input.sourceSequenceId),
                         QString::number(input.sourceRevision),
                         QString::number(normalized.size()),
                         decision.boundaryReason,
                         QString::number(boundary.confidence, 'f', 2)));
    }
    else
    {
        decision.reason = tailCorrection
            ? QStringLiteral("utterance_tail_corrected")
            : QStringLiteral("utterance_updated_same_sentence");
        logInfo(QStringLiteral("SubtitleTiming"),
                QStringLiteral("ACCUM_ACTIVE_UTTERANCE_TAIL_CORRECTED utterance_id=%1 source_sequence_id=%2 source_revision=%3 source_length=%4 boundary_reason=%5 confidence=%6")
                    .arg(state->utteranceId,
                         QString::number(input.sourceSequenceId),
                         QString::number(input.sourceRevision),
                         QString::number(normalized.size()),
                         decision.boundaryReason,
                         QString::number(boundary.confidence, 'f', 2)));
    }
    return decision;
}

QString ProgressiveUtteranceAccumulator::normalizedEpochId(const QString &id)
{
    QString normalized = id.trimmed();
    if (normalized.startsWith(QStringLiteral("speech-epoch:"), Qt::CaseInsensitive))
    {
        normalized = normalized.mid(QStringLiteral("speech-epoch:").size());
    }
    return normalized;
}
