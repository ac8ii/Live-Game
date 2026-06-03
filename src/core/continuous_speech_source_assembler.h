#pragma once

#include <QHash>
#include <QString>
#include <QStringList>
#include <QVector>

#include "core/types.h"

class ContinuousSpeechSourceAssembler
{
public:
    struct Commit
    {
        QString text;
        QString requestId;
        QString logicalSegmentId;
        QString sourceChainId;
        QString normalizedHash;
        QString reason;
        int sourceRevision = 0;
        qint64 windowSequenceId = 0;
        qint64 windowStartMs = 0;
        qint64 windowEndMs = 0;
        qint64 segmentOpenedAtMs = 0;
        qint64 segmentEmittedAtMs = 0;
        qint64 completedAtMs = 0;
        qint64 holdMs = 0;
        bool sourceFinalization = false;
        bool continuation = false;
        bool hasOverlap = false;
        qint64 previousWindowSequenceId = 0;
        int overlapRemovedChars = 0;
    };

    struct Outcome
    {
        QVector<Commit> commits;
        QString reason;
        int pendingCount = 0;
        int continuityScore = 0;
        bool held = false;
        bool duplicateSuppressed = false;
        bool unsafeSuppressed = false;
    };

    Outcome process(const SttResult &result, const QString &sourceText, qint64 nowMs);
    QVector<Commit> flushExpired(qint64 nowMs);
    void reset();

    qint64 pendingInterimWaits() const;
    qint64 pendingInterimResolved() const;
    qint64 pendingInterimExpired() const;
    qint64 pendingInterimLost() const;

private:
    struct PendingCandidate
    {
        QString text;
        QString requestId;
        QString normalized;
        QString chainId;
        qint64 windowSequenceId = 0;
        qint64 windowStartMs = 0;
        qint64 windowEndMs = 0;
        qint64 segmentOpenedAtMs = 0;
        qint64 segmentEmittedAtMs = 0;
        qint64 completedAtMs = 0;
        qint64 addedAtMs = 0;
        int sourceRevision = 0;
        bool finalization = false;
        bool continuation = false;
        bool hasOverlap = false;
        qint64 previousWindowSequenceId = 0;
        int overlapRemovedChars = 0;
    };

    struct RecentCommit
    {
        QString text;
        QString chainId;
        qint64 committedAtMs = 0;
        qint64 windowSequenceId = 0;
        qint64 windowEndMs = 0;
    };

    struct HeldCandidateState
    {
        QString rawText;
        QString normalized;
        QString chainId;
        QString lastNoCommitReason;
        QString relationToLastCommittedText;
        qint64 firstSeenMs = 0;
        qint64 lastSeenMs = 0;
        int recurrenceCount = 0;
        bool overlap = false;
        bool continuation = false;
        bool churn = false;
        bool riskyFragment = false;
    };

    static QString normalizedText(const QString &text);
    static QStringList normalizedTokens(const QString &text);
    static QString normalizedHash(const QString &normalized);
    static bool isShortValidUtterance(const QString &normalized);
    static bool startsWithConnector(const QString &normalized);
    static bool endsAsContinuation(const QString &text);
    static bool isRiskyFragment(const QString &text);
    static bool isMeaningful(const QString &text);
    static bool isPunctuationOnly(const QString &text);
    static bool isFillerOnly(const QString &normalized);
    static bool hasDuplicatePhrasePattern(const QString &text);
    static bool hasBrokenOverlapPhrase(const QString &text);
    static bool isSemanticallySafeBoundedCandidate(const QString &text);
    static bool isBoundedHoldReason(const QString &reason);
    static QString boundedReasonFor(const QString &reason, bool riskyFragment);
    static int continuityScore(const PendingCandidate &left, const PendingCandidate &right, qint64 nowMs);
    static QString mergeTexts(const QString &left, const QString &right);
    static bool nearDuplicate(const QString &left, const QString &right);

    void prune(qint64 nowMs);
    bool recentlyCommittedDuplicate(const PendingCandidate &candidate, qint64 nowMs, qint64 *ageMs = nullptr) const;
    bool hasPriorCommittedOccurrence(const PendingCandidate &candidate, qint64 nowMs, qint64 *ageMs = nullptr) const;
    bool stripLeadingCommittedTail(PendingCandidate *candidate, qint64 nowMs);
    bool stripProvenBoundaryOverlap(PendingCandidate *candidate, qint64 nowMs);
    void rememberCommitted(const PendingCandidate &candidate, qint64 nowMs);
    Commit makeCommit(const PendingCandidate &candidate, const QString &reason, qint64 nowMs);
    Commit makeBoundedCommit(const PendingCandidate &candidate,
                             const QString &emittedText,
                             const QString &reason,
                             qint64 nowMs);
    bool maybeEmitBoundedCommit(const PendingCandidate &candidate,
                                const QString &holdReason,
                                qint64 nowMs,
                                int continuityScore,
                                Outcome *outcome);
    void removePendingDuplicate(const PendingCandidate &candidate);
    void resetHeldCandidate();
    QString progressDeltaText(const PendingCandidate &candidate) const;
    QString relationToLastCommittedText(const QString &normalized) const;

    QVector<PendingCandidate> m_pending;
    QHash<QString, RecentCommit> m_recentCommitted;
    HeldCandidateState m_heldCandidate;
    QString m_lastCommittedSourceContextNormalized;
    QString m_lastEmittedBoundedNormalized;
    qint64 m_lastSuccessfulCommitMs = 0;
    qint64 m_lastBoundedCommitMs = 0;
    int m_commitIndex = 0;
    qint64 m_pendingInterimWaits = 0;
    qint64 m_pendingInterimResolved = 0;
    qint64 m_pendingInterimExpired = 0;
    qint64 m_pendingInterimLost = 0;
};
