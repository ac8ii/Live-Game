#pragma once

#include <QHash>
#include <QString>
#include <QStringList>

struct ProgressiveSourceRevision
{
    QString utteranceId;
    QString sourceText;
    QString normalizedSourceText;
    qint64 sourceSequenceId = 0;
    int sourceRevision = 0;
    bool finalSource = false;
    QString sourceMaturity;
    QString requestKind;
};

struct ProgressiveTranslationDecision
{
    bool dispatch = false;
    bool storedPendingLatest = false;
    bool storedFinalEligible = false;
    bool suppressedByPendingFinal = false;
    bool ignored = false;
    bool stale = false;
    QString requestId;
    QString utteranceId;
    QString sourceText;
    qint64 sourceSequenceId = 0;
    int sourceRevision = 0;
    QString reason;
};

enum class TranslationTerminalOutcome
{
    CompletedFresh,
    SupersededByNewerSource,
    TimedOut,
    ProviderError,
    Cancelled,
    EmptyOrInvalidResult,
    IncompleteProviderResult
};

struct TranslationTerminalMeta
{
    QString utteranceId;
    QString requestId;
    QString sourceUnitId;
    int sourceRevision = -1;
    QString chainId;
    qint64 completedAtMs = 0;
    qint64 sourceSequenceId = 0;
};

struct SchedulerAdvance
{
    bool shouldDispatch = false;
    bool duplicateTerminal = false;
    bool nonActiveTerminal = false;
    bool hadPendingLatest = false;
    bool hadPendingFinal = false;
    bool dispatchedFinal = false;
    QString reason;
    QString previousRequestId;
    QString nextRequestId;
    QString utteranceId;
    int nextSourceRevision = -1;
    qint64 nextSourceSequenceId = 0;
    QString nextSourceText;
};

struct ProgressiveTranslationResultDecision
{
    bool display = false;
    bool dispatchPendingLatest = false;
    bool rejected = false;
    QString pendingRequestId;
    QString pendingSourceText;
    qint64 pendingSourceSequenceId = 0;
    int pendingSourceRevision = 0;
    QString reason;
};

class ProgressiveTranslationScheduler
{
public:
    ProgressiveTranslationDecision observeSource(const ProgressiveSourceRevision &revision);
    SchedulerAdvance observeTerminal(const TranslationTerminalMeta &meta,
                                      TranslationTerminalOutcome outcome);
    ProgressiveTranslationResultDecision observeResult(const QString &utteranceId,
                                                       const QString &requestId,
                                                       qint64 sourceSequenceId,
                                                       int sourceRevision);
    void reset();
    static QString terminalOutcomeName(TranslationTerminalOutcome outcome);

private:
    struct State
    {
        bool active = false;
        QString activeRequestId;
        ProgressiveSourceRevision activeRevision;
        bool pending = false;
        ProgressiveSourceRevision pendingRevision;
        qint64 latestDisplayedSequenceId = 0;
        int latestDisplayedRevision = 0;
        qint64 latestRequestedSequenceId = 0;
        int latestRequestedRevision = 0;
        QString latestRequestedNormalizedText;
        QStringList lastTerminalRequestIds;
        QStringList lastDispatchedRequestIds;
    };

    static QString makeRequestId(const ProgressiveSourceRevision &revision);
    static bool newerThan(const ProgressiveSourceRevision &candidate, const ProgressiveSourceRevision &previous);
    static bool materiallyFuller(const ProgressiveSourceRevision &candidate, const ProgressiveSourceRevision &previous);
    static bool materiallyExpandsCoverage(const ProgressiveSourceRevision &candidate,
                                          const ProgressiveSourceRevision &previous);
    static bool finalEligible(const ProgressiveSourceRevision &revision);
    static bool rememberBounded(QStringList &values, const QString &value, int limit = 32);
    static void markDispatched(State &state,
                               const ProgressiveSourceRevision &revision,
                               const QString &requestId);

    QHash<QString, State> m_states;
};
