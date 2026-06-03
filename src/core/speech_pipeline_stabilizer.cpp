#include "core/speech_pipeline_stabilizer.h"

#include "core/logging.h"

#include <QRegularExpression>
#include <QStringList>
#include <QSet>

#include <algorithm>

namespace
{

constexpr int kMaximumOverlapProbeTokens = 36;
constexpr int kMinimumExactOverlapTokens = 2;
constexpr int kMinimumCommitTokens = 3;
constexpr int kMinimumClauseCommitTokens = 5;
constexpr int kStableTailHoldbackTokens = 2;
constexpr int kReducedTailHoldbackTokens = 1;
constexpr int kTolerantBoundaryProbeTokens = 16;
constexpr int kTolerantIncomingProbeTokens = 18;
constexpr int kTolerantMinimumAnchorTokens = 3;
constexpr int kTolerantMaximumSkips = 2;
constexpr int kProgressiveBoundaryProbeTokens = 14;
constexpr int kProgressiveIncomingProbeTokens = 18;
constexpr int kProgressiveMinimumAnchorTokens = 2;
constexpr int kProgressiveMinimumNewTokens = 3;
constexpr int kStrongEvidenceOverlapTokens = 4;
constexpr int kStableProgressCommitTokens = 7;
constexpr qint64 kStableProgressMinimumWaitMs = 1500;
constexpr int kLongClauseCommitTokens = 11;
constexpr qint64 kLongClauseMaximumWaitMs = 2600;
constexpr int kMaximumPendingCandidates = 6;
constexpr qint64 kPendingCandidateMaximumAgeMs = 12000;
const QString kLatencyCategory = QStringLiteral("SubtitleTiming");

}

SpeechPipelineStabilizer::Outcome SpeechPipelineStabilizer::process(const SttResult &result,
                                                                     const QString &normalizedTranscript,
                                                                     const qint64 nowMs)
{
    const QString chainKey = result.logicalSegmentId.trimmed().isEmpty()
        ? result.requestId
        : result.logicalSegmentId.trimmed();
    ChainState &state = m_chains[chainKey];
    prunePendingCandidates(state, nowMs, chainKey);
    if (result.windowSequenceId > 0 && result.windowSequenceId <= state.newestWindowSequenceId)
    {
        ++m_staleRollingResultsRejected;
        Outcome staleOutcome;
        staleOutcome.stale = true;
        staleOutcome.reason = QStringLiteral("stale_window_sequence");
        return staleOutcome;
    }
    state.newestWindowSequenceId = qMax(state.newestWindowSequenceId, result.windowSequenceId);
    if (state.lastCommitAtMs <= 0)
    {
        state.lastCommitAtMs = nowMs;
    }

    const QVector<TokenState> incomingTokens = tokenize(normalizedTranscript);
    if (incomingTokens.isEmpty())
    {
        ++m_unstableCandidatesRejected;
        Outcome emptyOutcome;
        emptyOutcome.reason = QStringLiteral("empty_after_tokenize");
        return emptyOutcome;
    }

    return processChain(state, chainKey, result, incomingTokens, nowMs);
}

void SpeechPipelineStabilizer::reset()
{
    m_chains.clear();
    m_semanticCommitsProduced = 0;
    m_unstableCandidatesRejected = 0;
    m_staleRollingResultsRejected = 0;
}

qint64 SpeechPipelineStabilizer::semanticCommitsProduced() const
{
    return m_semanticCommitsProduced;
}

qint64 SpeechPipelineStabilizer::unstableCandidatesRejected() const
{
    return m_unstableCandidatesRejected;
}

qint64 SpeechPipelineStabilizer::staleRollingResultsRejected() const
{
    return m_staleRollingResultsRejected;
}

QVector<SpeechPipelineStabilizer::TokenState> SpeechPipelineStabilizer::tokenize(const QString &text)
{
    QVector<TokenState> tokens;
    const QStringList parts = text.simplified().split(QLatin1Char(' '), Qt::SkipEmptyParts);
    tokens.reserve(parts.size());
    for (const QString &part : parts)
    {
        const QString normalized = normalizeToken(part);
        if (normalized.isEmpty())
        {
            continue;
        }
        tokens.append(TokenState{part, normalized, 1});
    }
    return tokens;
}

QString SpeechPipelineStabilizer::normalizeToken(QString token)
{
    token = token.normalized(QString::NormalizationForm_KC).toCaseFolded().trimmed();
    static const QRegularExpression punctuation(QStringLiteral("^[\\p{P}\\p{S}]+|[\\p{P}\\p{S}]+$"));
    token.remove(punctuation);
    return token.trimmed();
}

QString SpeechPipelineStabilizer::joinTokens(const QVector<TokenState> &tokens, const int begin, const int end)
{
    QStringList parts;
    for (int index = qMax(0, begin); index < end && index < tokens.size(); ++index)
    {
        parts.append(tokens.at(index).display);
    }
    return parts.join(QLatin1Char(' ')).simplified();
}

SpeechPipelineStabilizer::MergeDecision SpeechPipelineStabilizer::findExactOverlap(const QVector<TokenState> &stream,
                                                                                   const QVector<TokenState> &incoming,
                                                                                   const int committedTokenCount)
{
    MergeDecision decision;
    const int maxOverlap = std::min({kMaximumOverlapProbeTokens,
                                     static_cast<int>(stream.size()) - committedTokenCount,
                                     static_cast<int>(incoming.size())});
    for (int overlap = maxOverlap; overlap >= kMinimumExactOverlapTokens; --overlap)
    {
        bool matches = true;
        const int streamOffset = stream.size() - overlap;
        for (int index = 0; index < overlap; ++index)
        {
            if (stream.at(streamOffset + index).normalized != incoming.at(index).normalized)
            {
                matches = false;
                break;
            }
        }
        if (!matches)
        {
            continue;
        }

        decision.strategy = MergeDecision::Strategy::ExactOverlap;
        decision.streamOverlapStart = streamOffset;
        decision.incomingAppendStart = overlap;
        decision.matchedTokens = overlap;
        decision.strongEvidence = overlap >= kStrongEvidenceOverlapTokens;
        decision.reason = QStringLiteral("exact_overlap");
        decision.matchedStreamIndexes.reserve(overlap);
        for (int index = streamOffset; index < stream.size(); ++index)
        {
            decision.matchedStreamIndexes.append(index);
        }
        return decision;
    }
    return decision;
}

SpeechPipelineStabilizer::MergeDecision SpeechPipelineStabilizer::findTolerantBoundaryAlignment(
    const QVector<TokenState> &stream,
    const QVector<TokenState> &incoming,
    const int committedTokenCount)
{
    MergeDecision best;
    const int streamStartMin = qMax(committedTokenCount, stream.size() - kTolerantBoundaryProbeTokens);
    const int incomingLimit = qMin(incoming.size(), kTolerantIncomingProbeTokens);
    for (int streamStart = streamStartMin; streamStart < stream.size(); ++streamStart)
    {
        for (int incomingStart = 0; incomingStart < qMin(4, incomingLimit); ++incomingStart)
        {
            int streamIndex = streamStart;
            int incomingIndex = incomingStart;
            int matched = 0;
            int skipped = incomingStart;
            QVector<int> matchedIndexes;

            while (streamIndex < stream.size()
                   && incomingIndex < incomingLimit
                   && skipped <= kTolerantMaximumSkips)
            {
                if (stream.at(streamIndex).normalized == incoming.at(incomingIndex).normalized)
                {
                    matchedIndexes.append(streamIndex);
                    ++matched;
                    ++streamIndex;
                    ++incomingIndex;
                    continue;
                }
                if ((streamIndex + 1) < stream.size()
                    && stream.at(streamIndex + 1).normalized == incoming.at(incomingIndex).normalized)
                {
                    ++streamIndex;
                    ++skipped;
                    continue;
                }
                if ((incomingIndex + 1) < incomingLimit
                    && stream.at(streamIndex).normalized == incoming.at(incomingIndex + 1).normalized)
                {
                    ++incomingIndex;
                    ++skipped;
                    continue;
                }
                break;
            }

            if (matched < kTolerantMinimumAnchorTokens || matchedIndexes.isEmpty())
            {
                continue;
            }
            if (best.strategy != MergeDecision::Strategy::None
                && (matched < best.matchedTokens
                    || (matched == best.matchedTokens && skipped >= best.skippedTokens)))
            {
                continue;
            }

            best.strategy = MergeDecision::Strategy::TolerantOverlap;
            best.streamOverlapStart = matchedIndexes.first();
            best.incomingAppendStart = incomingIndex;
            best.matchedTokens = matched;
            best.skippedTokens = skipped;
            best.strongEvidence = matched >= kStrongEvidenceOverlapTokens && skipped <= 1;
            best.reason = QStringLiteral("tolerant_overlap");
            best.matchedStreamIndexes = matchedIndexes;
        }
    }
    return best;
}

SpeechPipelineStabilizer::MergeDecision SpeechPipelineStabilizer::findProgressiveAppend(
    const QVector<TokenState> &stream,
    const QVector<TokenState> &incoming,
    const int committedTokenCount)
{
    MergeDecision decision;
    const int streamStart = qMax(0, stream.size() - kProgressiveBoundaryProbeTokens);
    const int incomingLimit = qMin(incoming.size(), kProgressiveIncomingProbeTokens);
    int incomingIndex = 0;
    int matched = 0;
    int lastIncomingAnchor = -1;
    int anchorsFromCommittedOnly = 0;
    QVector<int> matchedIndexes;

    for (int streamIndex = streamStart; streamIndex < stream.size() && incomingIndex < incomingLimit; ++streamIndex)
    {
        for (int probe = incomingIndex; probe < incomingLimit; ++probe)
        {
            if (stream.at(streamIndex).normalized != incoming.at(probe).normalized)
            {
                continue;
            }
            matchedIndexes.append(streamIndex);
            ++matched;
            if (streamIndex < committedTokenCount)
            {
                ++anchorsFromCommittedOnly;
            }
            lastIncomingAnchor = probe;
            incomingIndex = probe + 1;
            break;
        }
    }

    if (matched < kProgressiveMinimumAnchorTokens || lastIncomingAnchor < 0)
    {
        return decision;
    }
    if (anchorsFromCommittedOnly == matched && matched < kTolerantMinimumAnchorTokens)
    {
        return decision;
    }

    const int appendStart = lastIncomingAnchor + 1;
    const int newTokenCount = incoming.size() - appendStart;
    if (newTokenCount < kProgressiveMinimumNewTokens)
    {
        return decision;
    }

    decision.strategy = MergeDecision::Strategy::ProgressiveAppend;
    decision.streamOverlapStart = stream.size();
    decision.incomingAppendStart = appendStart;
    decision.matchedTokens = matched;
    decision.strongEvidence = matched >= kTolerantMinimumAnchorTokens;
    decision.reason = QStringLiteral("progressive_append_seed");
    decision.matchedStreamIndexes = matchedIndexes;
    return decision;
}

void SpeechPipelineStabilizer::applyMergeDecision(ChainState &state,
                                                  const QVector<TokenState> &incoming,
                                                  const MergeDecision &decision,
                                                  const bool finalizationWindow)
{
    if (decision.strategy == MergeDecision::Strategy::ExactOverlap
        || decision.strategy == MergeDecision::Strategy::TolerantOverlap)
    {
        for (int index = state.committedTokenCount;
             index < decision.streamOverlapStart && index < state.stream.size();
             ++index)
        {
            state.stream[index].seenCount = qMax(state.stream.at(index).seenCount, 2);
        }
    }

    for (const int streamIndex : decision.matchedStreamIndexes)
    {
        if (streamIndex >= state.committedTokenCount && streamIndex < state.stream.size())
        {
            state.stream[streamIndex].seenCount = qMax(state.stream.at(streamIndex).seenCount + 1, 2);
        }
    }

    for (int index = qMax(0, decision.incomingAppendStart); index < incoming.size(); ++index)
    {
        TokenState token = incoming.at(index);
        if (finalizationWindow)
        {
            token.seenCount = qMax(token.seenCount, 2);
        }
        state.stream.append(token);
    }
}

int SpeechPipelineStabilizer::dynamicTailHoldbackTokens(const SttResult &result,
                                                        const MergeDecision &decision,
                                                        const int stableTokenRun)
{
    if (result.finalizationWindow)
    {
        return 0;
    }
    if (decision.strongEvidence
        && stableTokenRun >= kStableProgressCommitTokens
        && decision.strategy != MergeDecision::Strategy::ProgressiveAppend)
    {
        return kReducedTailHoldbackTokens;
    }
    return kStableTailHoldbackTokens;
}

int SpeechPipelineStabilizer::trimTrailingFragmentBoundary(const QVector<TokenState> &tokens,
                                                           const int begin,
                                                           int end)
{
    end = qBound(begin, end, tokens.size());
    while (end > begin && isTrailingFragmentToken(tokens.at(end - 1).normalized))
    {
        --end;
    }
    return end;
}

int SpeechPipelineStabilizer::chooseCommitEnd(const ChainState &state,
                                              const SttResult &result,
                                              const int stableEndExclusive,
                                              const qint64 nowMs,
                                              const MergeDecision &decision,
                                              const int tailHoldbackTokens,
                                              QString *reason)
{
    const auto reasonPrefix = [&decision]() {
        switch (decision.strategy)
        {
        case MergeDecision::Strategy::ExactOverlap:
            return QStringLiteral("exact");
        case MergeDecision::Strategy::TolerantOverlap:
            return QStringLiteral("tolerant");
        case MergeDecision::Strategy::ProgressiveAppend:
            return QStringLiteral("progressive");
        case MergeDecision::Strategy::None:
            return QStringLiteral("unknown");
        }
        return QStringLiteral("unknown");
    };

    if (!result.finalizationWindow)
    {
        if (reason != nullptr)
        {
            *reason = QStringLiteral("%1_waiting_for_finalization").arg(reasonPrefix());
        }
        return state.committedTokenCount;
    }

    for (int index = stableEndExclusive - 1; index >= state.committedTokenCount; --index)
    {
        const int tokenCount = index - state.committedTokenCount + 1;
        if (tokenCount < kMinimumCommitTokens || isTrailingFragmentToken(state.stream.at(index).normalized))
        {
            if (!(result.finalizationWindow && tokenCount <= 2 && tokenEndsSentence(state.stream.at(index).display)))
            {
                continue;
            }
        }
        if (tokenEndsSentence(state.stream.at(index).display))
        {
            if (reason != nullptr)
            {
                *reason = QStringLiteral("%1_sentence_punctuation").arg(reasonPrefix());
            }
            return index + 1;
        }
        if (tokenCount >= kMinimumClauseCommitTokens && tokenEndsClause(state.stream.at(index).display))
        {
            if (reason != nullptr)
            {
                *reason = QStringLiteral("%1_clause_punctuation").arg(reasonPrefix());
            }
            return index + 1;
        }
    }

    const int stableTokenCount = stableEndExclusive - state.committedTokenCount;
    const qint64 waitMs = nowMs - state.lastCommitAtMs;
    if (result.finalizationWindow && stableTokenCount >= kMinimumClauseCommitTokens)
    {
        if (reason != nullptr)
        {
            *reason = QStringLiteral("finalization_window_confirmed");
        }
        return trimTrailingFragmentBoundary(state.stream, state.committedTokenCount, stableEndExclusive);
    }
    if (stableTokenCount >= kLongClauseCommitTokens && waitMs >= kLongClauseMaximumWaitMs)
    {
        const int commitEnd = trimTrailingFragmentBoundary(state.stream, state.committedTokenCount, stableEndExclusive);
        if (commitEnd > state.committedTokenCount)
        {
            if (reason != nullptr)
            {
                *reason = QStringLiteral("bounded_long_clause");
            }
            return commitEnd;
        }
    }
    if (stableTokenCount >= kStableProgressCommitTokens && waitMs >= kStableProgressMinimumWaitMs)
    {
        const int commitEnd = trimTrailingFragmentBoundary(state.stream, state.committedTokenCount, stableEndExclusive);
        if (commitEnd > state.committedTokenCount)
        {
            if (reason != nullptr)
            {
                *reason = tailHoldbackTokens < kStableTailHoldbackTokens
                    ? QStringLiteral("%1_stable_progress_holdback_reduced").arg(reasonPrefix())
                    : QStringLiteral("%1_stable_progress").arg(reasonPrefix());
            }
            return commitEnd;
        }
    }

    return state.committedTokenCount;
}

bool SpeechPipelineStabilizer::tokenEndsSentence(const QString &token)
{
    return token.endsWith(QLatin1Char('.'))
        || token.endsWith(QLatin1Char('!'))
        || token.endsWith(QLatin1Char('?'));
}

bool SpeechPipelineStabilizer::tokenEndsClause(const QString &token)
{
    return token.endsWith(QLatin1Char(','))
        || token.endsWith(QLatin1Char(';'))
        || token.endsWith(QLatin1Char(':'));
}

bool SpeechPipelineStabilizer::isTrailingFragmentToken(const QString &normalizedToken)
{
    static const QSet<QString> trailingFragments = {
        QStringLiteral("and"), QStringLiteral("or"), QStringLiteral("but"), QStringLiteral("because"),
        QStringLiteral("so"), QStringLiteral("if"), QStringLiteral("when"), QStringLiteral("while"),
        QStringLiteral("that"), QStringLiteral("to"), QStringLiteral("of"), QStringLiteral("for"),
        QStringLiteral("with"), QStringLiteral("from"), QStringLiteral("in"), QStringLiteral("on"),
        QStringLiteral("at"), QStringLiteral("the"), QStringLiteral("a"), QStringLiteral("an")
    };
    return trailingFragments.contains(normalizedToken);
}

bool SpeechPipelineStabilizer::isLeadingFragmentToken(const QString &normalizedToken)
{
    static const QSet<QString> leadingFragments = {
        QStringLiteral("and"), QStringLiteral("or"), QStringLiteral("but"), QStringLiteral("because"),
        QStringLiteral("so"), QStringLiteral("to"), QStringLiteral("of"), QStringLiteral("for"),
        QStringLiteral("with"), QStringLiteral("from"), QStringLiteral("in"), QStringLiteral("on"),
        QStringLiteral("at")
    };
    return leadingFragments.contains(normalizedToken);
}

bool SpeechPipelineStabilizer::isMeaningfulCommitText(const QString &text)
{
    const QVector<TokenState> tokens = tokenize(text);
    if (tokens.size() < kMinimumCommitTokens)
    {
        return !tokens.isEmpty() && tokens.size() <= 2 && tokenEndsSentence(tokens.last().display);
    }
    if (!tokens.isEmpty()
        && isLeadingFragmentToken(tokens.first().normalized)
        && tokens.size() < kLongClauseCommitTokens)
    {
        return false;
    }
    return true;
}

bool SpeechPipelineStabilizer::isNearDuplicateCommit(const QString &previous, const QString &candidate)
{
    const QString left = previous.simplified().toCaseFolded();
    const QString right = candidate.simplified().toCaseFolded();
    return !left.isEmpty() && (left == right || left.contains(right) || right.contains(left));
}

void SpeechPipelineStabilizer::prunePendingCandidates(ChainState &state,
                                                      const qint64 nowMs,
                                                      const QString &chainKey)
{
    int removed = 0;
    while (!state.pendingCandidates.isEmpty()
           && (state.pendingCandidates.size() > kMaximumPendingCandidates
               || (nowMs - state.pendingCandidates.front().addedAtMs) > kPendingCandidateMaximumAgeMs))
    {
        state.pendingCandidates.removeFirst();
        ++removed;
    }
    if (removed > 0)
    {
        logInfo(kLatencyCategory,
                QStringLiteral("STABILIZER_PENDING_FLUSH chain=%1 action=drop reason=stale_or_capacity count=%2 remaining=%3")
                    .arg(chainKey)
                    .arg(removed)
                    .arg(state.pendingCandidates.size()));
    }
}

void SpeechPipelineStabilizer::addPendingCandidate(ChainState &state,
                                                   const QString &chainKey,
                                                   const SttResult &result,
                                                   const QVector<TokenState> &tokens,
                                                   const qint64 nowMs,
                                                   const QString &reason)
{
    const QString text = joinTokens(tokens, 0, tokens.size());
    if (text.trimmed().isEmpty())
    {
        return;
    }

    ChainState::PendingCandidate pending;
    pending.tokens = tokens;
    pending.text = text;
    pending.addedAtMs = nowMs;
    pending.sourceRevision = result.segmentRevision;
    pending.windowSequenceId = result.windowSequenceId;
    pending.finalizationWindow = result.finalizationWindow;
    state.pendingCandidates.append(pending);
    while (state.pendingCandidates.size() > kMaximumPendingCandidates)
    {
        state.pendingCandidates.removeFirst();
    }

    logInfo(kLatencyCategory,
            QStringLiteral("STABILIZER_PENDING_ADD chain=%1 seq=%2 rev=%3 finalization=%4 reason='%5' text_chars=%6 pending_count=%7")
                .arg(chainKey)
                .arg(result.windowSequenceId)
                .arg(result.segmentRevision)
                .arg(result.finalizationWindow ? 1 : 0)
                .arg(reason)
                .arg(text.size())
                .arg(state.pendingCandidates.size()));
}

bool SpeechPipelineStabilizer::flushPendingCommit(ChainState &state,
                                                  const QString &chainKey,
                                                  const SttResult &result,
                                                  const qint64 nowMs,
                                                  const QString &reason,
                                                  Commit *commit,
                                                  QString *outcomeReason)
{
    const int begin = qBound(0, state.committedTokenCount, state.stream.size());
    const QString commitText = joinTokens(state.stream, begin, state.stream.size());
    if (!isMeaningfulCommitText(commitText))
    {
        logInfo(kLatencyCategory,
                QStringLiteral("STABILIZER_PENDING_FLUSH chain=%1 action=drop reason=too_weak flush_reason='%2' pending_count=%3 text_chars=%4")
                    .arg(chainKey)
                    .arg(reason)
                    .arg(state.pendingCandidates.size())
                    .arg(commitText.size()));
        state.pendingCandidates.clear();
        if (outcomeReason != nullptr)
        {
            *outcomeReason = QStringLiteral("too_weak");
        }
        return false;
    }
    if (isNearDuplicateCommit(state.lastCommitText, commitText))
    {
        logInfo(kLatencyCategory,
                QStringLiteral("STABILIZER_PENDING_FLUSH chain=%1 action=drop reason=duplicate flush_reason='%2' pending_count=%3 text_chars=%4")
                    .arg(chainKey)
                    .arg(reason)
                    .arg(state.pendingCandidates.size())
                    .arg(commitText.size()));
        state.pendingCandidates.clear();
        if (outcomeReason != nullptr)
        {
            *outcomeReason = QStringLiteral("duplicate");
        }
        return false;
    }

    ++state.commitIndex;
    Commit flushed;
    flushed.text = commitText;
    flushed.logicalSegmentId = QStringLiteral("%1:semantic:%2").arg(chainKey).arg(state.commitIndex);
    flushed.reason = QStringLiteral("pending_flush_%1").arg(reason);
    flushed.sourceRevision = state.commitIndex;
    flushed.windowSequenceId = result.windowSequenceId;
    flushed.windowStartMs = result.windowStartMs;
    flushed.windowEndMs = result.windowEndMs;
    if (commit != nullptr)
    {
        *commit = flushed;
    }

    state.committedTokenCount = state.stream.size();
    state.lastCommitAtMs = nowMs;
    state.lastCommitText = commitText;
    state.pendingCandidates.clear();

    logInfo(kLatencyCategory,
            QStringLiteral("STABILIZER_PENDING_FLUSH chain=%1 action=commit reason='%2' text_chars=%3")
                .arg(chainKey)
                .arg(flushed.reason)
                .arg(commitText.size()));
    if (outcomeReason != nullptr)
    {
        *outcomeReason = flushed.reason;
    }
    return true;
}

SpeechPipelineStabilizer::Outcome SpeechPipelineStabilizer::processChain(ChainState &state,
                                                                         const QString &chainKey,
                                                                         const SttResult &result,
                                                                         const QVector<TokenState> &incomingTokens,
                                                                         const qint64 nowMs)
{
    Outcome outcome;
    prunePendingCandidates(state, nowMs, chainKey);
    if (state.stream.isEmpty())
    {
        state.stream = incomingTokens;
        if (result.finalizationWindow)
        {
            const QString commitText = joinTokens(state.stream, 0, state.stream.size());
            if (isMeaningfulCommitText(commitText))
            {
                ++state.commitIndex;
                Commit commit;
                commit.text = commitText;
                commit.logicalSegmentId = QStringLiteral("%1:semantic:%2").arg(chainKey).arg(state.commitIndex);
                commit.reason = QStringLiteral("finalization_seed_commit");
                commit.sourceRevision = state.commitIndex;
                commit.windowSequenceId = result.windowSequenceId;
                commit.windowStartMs = result.windowStartMs;
                commit.windowEndMs = result.windowEndMs;
                outcome.commits.append(commit);

                state.committedTokenCount = state.stream.size();
                state.lastCommitAtMs = nowMs;
                state.lastCommitText = commitText;
                ++m_semanticCommitsProduced;
                outcome.reason = commit.reason;
                outcome.stableTokens = state.committedTokenCount;
                outcome.stableCommittedText = commitText;
                return outcome;
            }

            ++m_unstableCandidatesRejected;
            outcome.reason = QStringLiteral("finalization_seed_too_small");
            outcome.candidateUnstableText = commitText;
            addPendingCandidate(state, chainKey, result, incomingTokens, nowMs, outcome.reason);
            return outcome;
        }
        outcome.reason = QStringLiteral("seed_candidate");
        outcome.candidateUnstableText = joinTokens(state.stream, state.committedTokenCount, state.stream.size());
        addPendingCandidate(state, chainKey, result, incomingTokens, nowMs, QStringLiteral("waiting_for_continuation"));
        ++m_unstableCandidatesRejected;
        return outcome;
    }

    MergeDecision decision = findExactOverlap(state.stream, incomingTokens, state.committedTokenCount);
    if (decision.strategy == MergeDecision::Strategy::None)
    {
        decision = findTolerantBoundaryAlignment(state.stream, incomingTokens, state.committedTokenCount);
    }
    if (decision.strategy == MergeDecision::Strategy::None)
    {
        decision = findProgressiveAppend(state.stream, incomingTokens, state.committedTokenCount);
    }

    outcome.overlapTokens = decision.matchedTokens;
    if (decision.strategy == MergeDecision::Strategy::None)
    {
        QVector<TokenState> committedPrefix;
        committedPrefix.reserve(state.committedTokenCount + incomingTokens.size());
        for (int index = 0; index < state.committedTokenCount && index < state.stream.size(); ++index)
        {
            committedPrefix.append(state.stream.at(index));
        }
        state.stream = committedPrefix + incomingTokens;
        outcome.reason = QStringLiteral("true_churn_incompatible_boundary");
        outcome.churnSuppressed = true;
        outcome.candidateUnstableText = joinTokens(state.stream, state.committedTokenCount, state.stream.size());
        addPendingCandidate(state, chainKey, result, incomingTokens, nowMs, QStringLiteral("superseded_incompatible_boundary"));
        if (result.finalizationWindow)
        {
            Commit flushed;
            QString flushReason;
            if (flushPendingCommit(state, chainKey, result, nowMs, QStringLiteral("final_incompatible_boundary"), &flushed, &flushReason))
            {
                outcome.commits.append(flushed);
                ++m_semanticCommitsProduced;
                outcome.reason = flushReason;
                outcome.stableCommittedText = joinTokens(state.stream, 0, state.committedTokenCount);
                outcome.candidateUnstableText.clear();
                return outcome;
            }
            outcome.reason = QStringLiteral("final_incompatible_boundary_%1").arg(flushReason);
        }
        ++m_unstableCandidatesRejected;
        return outcome;
    }

    if (!state.pendingCandidates.isEmpty())
    {
        logInfo(kLatencyCategory,
                QStringLiteral("STABILIZER_PENDING_MERGE chain=%1 seq=%2 rev=%3 strategy=%4 matched_tokens=%5 pending_count=%6")
                    .arg(chainKey)
                    .arg(result.windowSequenceId)
                    .arg(result.segmentRevision)
                    .arg(decision.reason)
                    .arg(decision.matchedTokens)
                    .arg(state.pendingCandidates.size()));
    }

    applyMergeDecision(state, incomingTokens, decision, result.finalizationWindow);

    int rawStableEndExclusive = state.committedTokenCount;
    while (rawStableEndExclusive < state.stream.size() && state.stream.at(rawStableEndExclusive).seenCount >= 2)
    {
        ++rawStableEndExclusive;
    }
    const int rawStableTokenRun = rawStableEndExclusive - state.committedTokenCount;
    const int tailHoldbackTokens = dynamicTailHoldbackTokens(result, decision, rawStableTokenRun);
    const int stableEndExclusive = qMax(state.committedTokenCount,
                                        rawStableEndExclusive - tailHoldbackTokens);
    outcome.stableTokens = qMax(0, stableEndExclusive - state.committedTokenCount);
    outcome.stableCommittedText = joinTokens(state.stream, 0, state.committedTokenCount);
    outcome.candidateUnstableText = joinTokens(state.stream, stableEndExclusive, state.stream.size());

    QString reason;
    const int commitEndExclusive = chooseCommitEnd(state,
                                                   result,
                                                   stableEndExclusive,
                                                   nowMs,
                                                   decision,
                                                   tailHoldbackTokens,
                                                   &reason);

    if (commitEndExclusive <= state.committedTokenCount)
    {
        if (result.finalizationWindow)
        {
            Commit flushed;
            QString flushReason;
            if (flushPendingCommit(state, chainKey, result, nowMs, QStringLiteral("final_candidate_not_ready"), &flushed, &flushReason))
            {
                outcome.commits.append(flushed);
                ++m_semanticCommitsProduced;
                outcome.reason = flushReason;
                outcome.stableCommittedText = joinTokens(state.stream, 0, state.committedTokenCount);
                outcome.candidateUnstableText.clear();
                return outcome;
            }
            outcome.reason = QStringLiteral("%1_candidate_not_semantically_ready_%2").arg(decision.reason, flushReason);
        }
        else
        {
            addPendingCandidate(state,
                                chainKey,
                                result,
                                state.stream.mid(state.committedTokenCount),
                                nowMs,
                                QStringLiteral("waiting_for_continuation"));
            outcome.reason = QStringLiteral("%1_candidate_not_semantically_ready_waiting_for_continuation").arg(decision.reason);
        }
        ++m_unstableCandidatesRejected;
        return outcome;
    }

    const QString commitText = joinTokens(state.stream, state.committedTokenCount, commitEndExclusive);
    if (!isMeaningfulCommitText(commitText) || isNearDuplicateCommit(state.lastCommitText, commitText))
    {
        addPendingCandidate(state,
                            chainKey,
                            result,
                            state.stream.mid(state.committedTokenCount, commitEndExclusive - state.committedTokenCount),
                            nowMs,
                            isMeaningfulCommitText(commitText) ? QStringLiteral("duplicate") : QStringLiteral("too_weak"));
        ++m_unstableCandidatesRejected;
        outcome.reason = isMeaningfulCommitText(commitText)
            ? QStringLiteral("duplicate")
            : QStringLiteral("too_weak");
        return outcome;
    }

    ++state.commitIndex;
    Commit commit;
    commit.text = commitText;
    commit.logicalSegmentId = QStringLiteral("%1:semantic:%2").arg(chainKey).arg(state.commitIndex);
    commit.reason = reason;
    commit.sourceRevision = state.commitIndex;
    commit.windowSequenceId = result.windowSequenceId;
    commit.windowStartMs = result.windowStartMs;
    commit.windowEndMs = result.windowEndMs;
    outcome.commits.append(commit);

    state.committedTokenCount = commitEndExclusive;
    state.lastCommitAtMs = nowMs;
    state.lastCommitText = commitText;
    state.pendingCandidates.clear();
    ++m_semanticCommitsProduced;
    outcome.reason = reason;
    outcome.stableCommittedText = joinTokens(state.stream, 0, state.committedTokenCount);
    outcome.candidateUnstableText = joinTokens(state.stream, state.committedTokenCount, state.stream.size());
    return outcome;
}
