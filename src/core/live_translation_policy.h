#pragma once

#include <QHash>
#include <QString>
#include <QStringList>
#include <QVector>

#include "core/types.h"

enum class LiveTranslationPolicyState
{
    Read,
    Preview,
    Wait,
    Final,
    Drop,
    StaleIgnore
};

enum class LiveTranslationLane
{
    Preview,
    Final
};

enum class LiveTranslationSourceKind
{
    Unknown,
    Preview,
    RawFinal,
    RollingFinal,
    AssemblerFinal,
    MatureSource
};

struct LiveTranslationWorkItem
{
    LiveTranslationLane lane = LiveTranslationLane::Preview;
    QString requestId;
    QString phraseId;
    QString sourceUnitId;
    QString sourceGateUnitId;
    QString sourceText;
    QString normalizedSource;
    qint64 sourceSequenceId = 0;
    int sourceRevision = 0;
    bool preview = true;
    bool finalRequest = false;
    bool retry = false;
    int retryCount = 0;
    QString reason;
};

struct LiveTranslationSourceInput
{
    QString phraseId;
    QString sourceUnitId;
    QString sourceText;
    SttResult stt;
    bool finalSource = false;
    bool dialogueAllowed = true;
    QString dialogueClass;
    QStringList dialogueReasons;
    qint64 observedAtMs = 0;
    LiveTranslationSourceKind sourceKind = LiveTranslationSourceKind::Unknown;
};

struct LiveTranslationSourceDecision
{
    LiveTranslationPolicyState state = LiveTranslationPolicyState::Wait;
    bool accepted = false;
    bool shouldRequestPreview = false;
    bool shouldRequestFinal = false;
    QString reason;
    QString phraseId;
    QString sourceUnitId;
    QString sourceGateUnitId;
    QString normalizedSource;
    LiveTranslationSourceKind sourceKind = LiveTranslationSourceKind::Unknown;
    int sourceLength = 0;
    int previousVisibleFinalLength = 0;
    QVector<LiveTranslationWorkItem> workItems;
};

struct LiveTranslationRequestDecision
{
    LiveTranslationPolicyState state = LiveTranslationPolicyState::Wait;
    bool accepted = false;
    bool duplicate = false;
    bool stale = false;
    QString reason;
    QString phraseId;
    QString sourceUnitId;
};

struct LiveTranslationResultDecision
{
    LiveTranslationPolicyState state = LiveTranslationPolicyState::Wait;
    bool acceptedForDisplay = false;
    bool stale = false;
    bool finalFailureKeepsPreview = false;
    bool retryAllowed = false;
    QString reason;
    QString phraseId;
    QString sourceUnitId;
};

class LiveTranslationPolicy final
{
public:
    struct Budgets
    {
        qint64 firstUsefulPreviewTargetMs = 2500;
        qint64 typicalFinalTargetMs = 4500;
        qint64 warningLatencyMs = 5000;
        qint64 criticalLatencyMs = 6000;
        qint64 p0LatencyMs = 10000;
        qint64 previewDurationThresholdMs = 1200;
        qint64 maxPhraseDurationMs = 5200;
        qint64 requestDuplicateWindowMs = 30000;
    };

    LiveTranslationPolicy();

    void reset();
    const Budgets &budgets() const;

    LiveTranslationSourceDecision observeSource(const LiveTranslationSourceInput &input);
    LiveTranslationRequestDecision registerRequest(const TranslationRequest &request);
    LiveTranslationResultDecision observeResult(const TranslationResult &result);
    void markDisplayed(const TranslationResult &result, bool displayed, qint64 displayedAtMs);

    static QString stateName(LiveTranslationPolicyState state);
    static QString laneName(LiveTranslationLane lane);
    static QString sourceKindName(LiveTranslationSourceKind kind);
    static QString normalizedSourceText(const QString &text);
    static bool isShortCommand(const QString &text);
    static bool isObviousNoise(const QString &text, const SttResult &result, QString *reason = nullptr);
    static bool isRetryableFailure(const TranslationResult &result);

private:
    struct LaneState
    {
        QString activeRequestId;
        QString activeNormalizedSource;
        QString lastRequestedSourceHash;
        qint64 lastRequestedAtMs = 0;
        qint64 activeSourceSequenceId = 0;
        int activeRevision = 0;
        int activeSourceLength = 0;
        QString visibleNormalizedSource;
        QString visibleSourceHash;
        qint64 visibleSourceSequenceId = 0;
        int visibleRevision = 0;
        int visibleSourceLength = 0;
        int retryCount = 0;
        bool visible = false;
        bool requestInFlight = false;
    };

    struct PhraseState
    {
        QString phraseId;
        QString sourceUnitId;
        QString latestSource;
        QString latestSourceHash;
        qint64 speechStartMs = 0;
        qint64 latestSourceAvailableMs = 0;
        qint64 newestSourceSequenceId = 0;
        int newestRevision = 0;
        LiveTranslationPolicyState state = LiveTranslationPolicyState::Read;
        LaneState preview;
        LaneState final;
        bool finalVisible = false;
        bool previewVisible = false;
        bool dropped = false;
        QString dropReason;
    };

    PhraseState &stateForPhrase(const QString &phraseId, const QString &sourceUnitId);
    PhraseState *stateForRequest(const QString &requestId);
    const PhraseState *stateForRequest(const QString &requestId) const;
    static QString sourceHash(const QString &normalizedText);
    static int wordCount(const QString &normalizedText);
    static bool hasTerminalBoundary(const QString &text);
    static bool hasSemanticBoundary(const QString &text);
    static LiveTranslationSourceKind inferSourceKind(const LiveTranslationSourceInput &input);
    static bool isAssemblerLikeSource(LiveTranslationSourceKind kind);
    static bool isSameOrNewerSource(qint64 candidateSequence,
                                    int candidateRevision,
                                    qint64 baselineSequence,
                                    int baselineRevision);
    static bool isPunctuationOnlyDuplicate(const QString &previous, const QString &candidate);
    static bool isMateriallyFullerFinal(const QString &previous,
                                        const QString &candidate,
                                        LiveTranslationSourceKind kind,
                                        QString *reason = nullptr);
    static bool isProgressiveContinuationCandidate(const QString &previous,
                                                   const QString &candidate,
                                                   LiveTranslationSourceKind kind,
                                                   QString *reason = nullptr);
    static QString phraseIdFor(const LiveTranslationSourceInput &input);
    static QString sourceUnitIdFor(const LiveTranslationSourceInput &input, const QString &phraseId);
    static LiveTranslationLane laneFor(const TranslationRequest &request);
    static LiveTranslationLane laneFor(const TranslationResult &result);
    static bool sameOrNewer(const TranslationResult &result, const LaneState &lane);
    static bool requestMatchesLane(const TranslationResult &result, const LaneState &lane);
    void rememberRequest(const QString &requestId, const QString &phraseId);

    Budgets m_budgets;
    QHash<QString, PhraseState> m_phrases;
    QHash<QString, QString> m_phraseByRequestId;
};
