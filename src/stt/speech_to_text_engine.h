#pragma once

#include <QHash>
#include <QObject>
#include <QQueue>
#include <QSet>
#include <QStringList>

#include "core/types.h"

class OpenAiSpeechProvider;

class SpeechToTextEngine final : public QObject
{
    Q_OBJECT

public:
    explicit SpeechToTextEngine(QObject *parent = nullptr);
    ~SpeechToTextEngine() override;

    struct ClassificationProbeInput
    {
        bool interim = true;
        bool finalizationWindow = false;
        int segmentRevision = 0;
        qint64 durationMs = 0;
        int voiceMs = 0;
        double rms = 0.0;
        double peak = 0.0;
        bool hasChainState = false;
        int lastEnqueuedRevision = 0;
        qint64 lastDurationMs = 0;
        int lastVoiceMs = 0;
    };
    static QString classifyWindowForProbe(const ClassificationProbeInput &input);

    struct BackpressureProbeResult
    {
        bool admittedFreshRollingInterim = false;
        bool admittedFinal = false;
        bool finalAtQueueFront = false;
        int queueDepth = 0;
        int evictedRollingInterims = 0;
        int droppedFinalRequests = 0;
        QStringList dropReasons;
    };
    static BackpressureProbeResult runBackpressureProbeForProbe();

public slots:
    void setApiKey(const QString &apiKey);
    void enqueueRequest(const SttRequest &request);
    void abortAll();

signals:
    void transcriptionReady(const SttResult &result);
    void stateChanged(ServiceState state, const QString &detail);
    void requestDropped(const QueueDropEvent &event);

private:
    struct ChainEnqueueState
    {
        qint64 lastEnqueuedAtMs = 0;
        int lastEnqueuedRevision = 0;
        qint64 lastDurationMs = 0;
        int lastVoiceMs = 0;
    };

    enum class SttWindowClass
    {
        InterimWeak,
        InterimUseful,
        FinalCandidate,
        FinalChainClose,
        Stale,
        Duplicate
    };

    bool tryEnqueueRequest(const SttRequest &request, QString *reason = nullptr);
    void dropQueuedRequest(int index, const QString &reason);
    bool isSameLogicalSegment(const SttRequest &left, const SttRequest &right) const;
    bool requestIsOlder(const SttRequest &candidate, const SttRequest &incoming) const;
    QString normalizedChainKey(const SttRequest &request) const;
    bool shouldBypassRateGuard(const ChainEnqueueState &state,
                               const SttRequest &request,
                               qint64 *durationGrowthMs = nullptr,
                               int *voiceGrowthMs = nullptr) const;
    double segmentVoiceRatio(const SpeechSegment &segment) const;
    SttWindowClass classifyRequest(const SttRequest &request,
                                   const ChainEnqueueState *state = nullptr) const;
    QString classificationLabel(SttWindowClass windowClass) const;
    bool isFinalWorthy(SttWindowClass windowClass) const;
    bool shouldDropWeakInterimRequest(const SttRequest &request,
                                      const ChainEnqueueState *state,
                                      QString *reason = nullptr) const;
    void rememberAllowedEnqueue(const QString &chainKey, const SttRequest &request);
    void pruneRateGuardState(qint64 nowMs);
    qint64 queuedBufferedAudioMs() const;
    bool shouldRunRescue(const SttResult &result, const SttRequest &request) const;
    SttRequest buildRescueRequest(const SttResult &result, const SttRequest &request) const;
    SttResult selectBestTranscriptCandidate(const SttResult &first, const SttResult &rescue) const;
    int transcriptQualityScore(const SttResult &result, const QString &languageHint) const;
    void processNext();

    static constexpr int MaxQueueDepth = 18;
    static constexpr qint64 MaxBufferedAudioMs = 45000;
    bool m_busy = false;
    QQueue<SttRequest> m_queue;
    QHash<QString, ChainEnqueueState> m_chainEnqueueStates;
    QHash<QString, SttResult> m_rescueParents;
    QSet<QString> m_preemptedRequestIds;
    SttRequest m_activeRequest;
    OpenAiSpeechProvider *m_provider = nullptr;
    qint64 m_sttRollingDroppedCoveredByFinal = 0;
    qint64 m_sttRollingDroppedCapacityPossibleLoss = 0;
    qint64 m_sttFinalRejectedCapacity = 0;
    qint64 m_sttFinalAdmittedAfterPreemption = 0;
    qint64 m_sttBufferedAudioLimitDrops = 0;
};
