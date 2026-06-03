#pragma once

#include <QHash>
#include <QString>
#include <QVector>

#include "core/types.h"

class SpeechPipelineStabilizer
{
public:
    struct Commit
    {
        QString text;
        QString logicalSegmentId;
        QString reason;
        int sourceRevision = 0;
        qint64 windowSequenceId = 0;
        qint64 windowStartMs = 0;
        qint64 windowEndMs = 0;
    };

    struct Outcome
    {
        QVector<Commit> commits;
        QString stableCommittedText;
        QString candidateUnstableText;
        QString reason;
        int overlapTokens = 0;
        int stableTokens = 0;
        bool stale = false;
        bool churnSuppressed = false;
    };

    Outcome process(const SttResult &result, const QString &normalizedTranscript, qint64 nowMs);
    void reset();

    qint64 semanticCommitsProduced() const;
    qint64 unstableCandidatesRejected() const;
    qint64 staleRollingResultsRejected() const;

private:
    struct TokenState
    {
        QString display;
        QString normalized;
        int seenCount = 0;
    };

    struct MergeDecision
    {
        enum class Strategy
        {
            None,
            ExactOverlap,
            TolerantOverlap,
            ProgressiveAppend
        };

        Strategy strategy = Strategy::None;
        int streamOverlapStart = 0;
        int incomingAppendStart = 0;
        int matchedTokens = 0;
        int skippedTokens = 0;
        bool strongEvidence = false;
        QString reason;
        QVector<int> matchedStreamIndexes;
    };

    struct ChainState
    {
        struct PendingCandidate
        {
            QVector<TokenState> tokens;
            QString text;
            qint64 addedAtMs = 0;
            int sourceRevision = 0;
            qint64 windowSequenceId = 0;
            bool finalizationWindow = false;
        };

        QVector<TokenState> stream;
        QVector<PendingCandidate> pendingCandidates;
        int committedTokenCount = 0;
        int commitIndex = 0;
        qint64 newestWindowSequenceId = 0;
        qint64 lastCommitAtMs = 0;
        QString lastCommitText;
    };

    static QVector<TokenState> tokenize(const QString &text);
    static QString normalizeToken(QString token);
    static QString joinTokens(const QVector<TokenState> &tokens, int begin, int end);
    static MergeDecision findExactOverlap(const QVector<TokenState> &stream,
                                          const QVector<TokenState> &incoming,
                                          int committedTokenCount);
    static MergeDecision findTolerantBoundaryAlignment(const QVector<TokenState> &stream,
                                                       const QVector<TokenState> &incoming,
                                                       int committedTokenCount);
    static MergeDecision findProgressiveAppend(const QVector<TokenState> &stream,
                                               const QVector<TokenState> &incoming,
                                               int committedTokenCount);
    static void applyMergeDecision(ChainState &state,
                                   const QVector<TokenState> &incoming,
                                   const MergeDecision &decision,
                                   bool finalizationWindow);
    static int dynamicTailHoldbackTokens(const SttResult &result,
                                         const MergeDecision &decision,
                                         int stableTokenRun);
    static int chooseCommitEnd(const ChainState &state,
                               const SttResult &result,
                               int stableEndExclusive,
                               qint64 nowMs,
                               const MergeDecision &decision,
                               int tailHoldbackTokens,
                               QString *reason);
    static int trimTrailingFragmentBoundary(const QVector<TokenState> &tokens,
                                            int begin,
                                            int end);
    static bool tokenEndsSentence(const QString &token);
    static bool tokenEndsClause(const QString &token);
    static bool isTrailingFragmentToken(const QString &normalizedToken);
    static bool isLeadingFragmentToken(const QString &normalizedToken);
    static bool isMeaningfulCommitText(const QString &text);
    static bool isNearDuplicateCommit(const QString &previous, const QString &candidate);
    static void prunePendingCandidates(ChainState &state, qint64 nowMs, const QString &chainKey);
    static void addPendingCandidate(ChainState &state,
                                    const QString &chainKey,
                                    const SttResult &result,
                                    const QVector<TokenState> &tokens,
                                    qint64 nowMs,
                                    const QString &reason);
    static bool flushPendingCommit(ChainState &state,
                                   const QString &chainKey,
                                   const SttResult &result,
                                   qint64 nowMs,
                                   const QString &reason,
                                   Commit *commit,
                                   QString *outcomeReason);

    Outcome processChain(ChainState &state,
                         const QString &chainKey,
                         const SttResult &result,
                         const QVector<TokenState> &incomingTokens,
                         qint64 nowMs);

    QHash<QString, ChainState> m_chains;
    qint64 m_semanticCommitsProduced = 0;
    qint64 m_unstableCandidatesRejected = 0;
    qint64 m_staleRollingResultsRejected = 0;
};
