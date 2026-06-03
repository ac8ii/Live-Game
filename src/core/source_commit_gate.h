#pragma once

#include <QHash>
#include <QString>
#include <QStringList>
#include <QVector>

#include "core/continuous_speech_source_assembler.h"

class SourceCommitGate
{
public:
    enum class State
    {
        Observed,
        Provisional,
        HoldForSupersede,
        Mature,
        Superseded,
        SuppressedDuplicate,
        TimeoutFlushed,
        Translated
    };

    struct MatureSource
    {
        QString text;
        QString requestId;
        QString gateUnitId;
        QString candidateId;
        QString sourceChainId;
        QString normalizedHash;
        QString reason;
        QString supersededCandidateId;
        int sourceRevision = 0;
        qint64 windowSequenceId = 0;
        qint64 windowStartMs = 0;
        qint64 windowEndMs = 0;
        qint64 segmentOpenedAtMs = 0;
        qint64 segmentEmittedAtMs = 0;
        qint64 completedAtMs = 0;
        qint64 holdMs = 0;
        qint64 ageMs = 0;
        int riskScore = 0;
        int continuityScore = 0;
        bool sourceFinalization = false;
        bool timeoutFlushed = false;
        bool continuation = false;
        bool hasOverlap = false;
        qint64 previousWindowSequenceId = 0;
        int overlapRemovedChars = 0;
    };

    struct Event
    {
        QString name;
        QString chainId;
        qint64 windowSequenceId = 0;
        QString candidateId;
        QString parentCandidateId;
        int sourceLength = 0;
        QString normalizedHash;
        State state = State::Observed;
        int riskScore = 0;
        int continuityScore = 0;
        qint64 holdMs = 0;
        qint64 ageMs = 0;
        QString reason;
        int finalTextLength = 0;
    };

    struct Outcome
    {
        QVector<MatureSource> matureSources;
        QVector<Event> events;
        bool hasPending = false;
    };

    Outcome processCommit(const ContinuousSpeechSourceAssembler::Commit &commit, qint64 nowMs);
    Outcome flushExpired(qint64 nowMs);
    void reset();
    qint64 nextFlushDueMs() const;
    bool isSupersededCandidate(const QString &candidateId) const;

    static QString stateName(State state);

private:
    struct PendingCandidate
    {
        ContinuousSpeechSourceAssembler::Commit commit;
        QString candidateId;
        QString gateUnitId;
        QString normalized;
        QString normalizedHash;
        qint64 addedAtMs = 0;
        qint64 holdUntilMs = 0;
        int riskScore = 0;
        int continuityScore = 0;
    };

    struct RecentTranslation
    {
        QString text;
        QString normalized;
        QString sourceChainId;
        QString gateUnitId;
        QString candidateId;
        qint64 translatedAtMs = 0;
        qint64 windowSequenceId = 0;
        qint64 windowEndMs = 0;
    };

    static QString normalizedText(const QString &text);
    static QStringList normalizedTokens(const QString &text);
    static QString normalizedHash(const QString &normalized);
    static bool isShortValidUtterance(const QString &normalized);
    static bool startsWithConnector(const QString &normalized);
    static bool endsAsContinuation(const QString &text);
    static bool isMeaningful(const QString &text);
    static int riskScoreFor(const ContinuousSpeechSourceAssembler::Commit &commit);
    static int continuityScoreFor(const PendingCandidate &pending,
                                  const ContinuousSpeechSourceAssembler::Commit &incoming,
                                  qint64 nowMs);
    static bool coversAndExtends(const PendingCandidate &pending,
                                 const ContinuousSpeechSourceAssembler::Commit &incoming,
                                 int continuityScore);
    static bool isRelated(const PendingCandidate &pending,
                          const ContinuousSpeechSourceAssembler::Commit &incoming,
                          int continuityScore,
                          qint64 nowMs);
    static bool isCleanFastPath(const ContinuousSpeechSourceAssembler::Commit &commit, int riskScore);
    static bool isUnsafeFragment(const QString &text);
    static bool isBoundedSafeCommit(const ContinuousSpeechSourceAssembler::Commit &commit);
    static bool isSemanticallySafeBoundedText(const QString &text);
    static bool isPunctuationOnly(const QString &text);
    static bool isFillerOnly(const QString &normalized);
    static bool isStrictSuffixFragment(const QString &candidateNormalized, const QString &fullerNormalized);
    static bool shouldFlushTimeoutAsMature(const PendingCandidate &pending);
    static qint64 holdMsForRisk(int riskScore);

    Event makeEvent(const QString &name,
                    const ContinuousSpeechSourceAssembler::Commit &commit,
                    const QString &candidateId,
                    const QString &parentCandidateId,
                    State state,
                    int riskScore,
                    int continuityScore,
                    qint64 holdMs,
                    qint64 ageMs,
                    const QString &reason,
                    int finalTextLength) const;
    MatureSource makeMatureSource(const PendingCandidate &candidate,
                                  qint64 nowMs,
                                  const QString &reason,
                                  bool timeoutFlushed,
                                  const QString &supersededCandidateId = QString());
    MatureSource makeMatureSource(const ContinuousSpeechSourceAssembler::Commit &commit,
                                  const QString &candidateId,
                                  const QString &gateUnitId,
                                  qint64 nowMs,
                                  int riskScore,
                                  int continuityScore,
                                  const QString &reason,
                                  bool timeoutFlushed,
                                  const QString &supersededCandidateId = QString());
    void rememberTranslated(const ContinuousSpeechSourceAssembler::Commit &commit,
                            const QString &gateUnitId,
                            const QString &candidateId,
                            qint64 nowMs);
    bool recentlyTranslatedDuplicate(const ContinuousSpeechSourceAssembler::Commit &commit,
                                     const QString &normalized,
                                     qint64 nowMs,
                                     qint64 *ageMs = nullptr) const;
    bool recentlyTranslatedRelatedFragment(const ContinuousSpeechSourceAssembler::Commit &commit,
                                           const QString &normalized,
                                           qint64 nowMs,
                                           RecentTranslation *recentOut = nullptr,
                                           qint64 *ageMs = nullptr) const;
    bool hasPriorTranslatedOccurrence(const ContinuousSpeechSourceAssembler::Commit &commit,
                                      const QString &normalized,
                                      qint64 nowMs,
                                      qint64 *ageMs = nullptr) const;
    void prune(qint64 nowMs);

    QVector<PendingCandidate> m_pending;
    QHash<QString, RecentTranslation> m_recentTranslated;
    QHash<QString, qint64> m_supersededCandidates;
    qint64 m_candidateIndex = 0;
    qint64 m_gateUnitIndex = 0;
};
