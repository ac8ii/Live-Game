#include "stt/speech_to_text_engine.h"

#include <QTimer>

#include "core/logging.h"
#include "core/pipeline_diagnostics.h"
#include "core/source_transcript_quality_gate.h"
#include "core/utility.h"
#include "stt/openai_speech_provider.h"

namespace
{

const QString kLatencyCategory = QStringLiteral("SubtitleTiming");
constexpr int kPerChainMinimumEnqueueSpacingMs = 520;
constexpr qint64 kPerChainGuardStateRetentionMs = 30000;
constexpr int kRateGuardBypassDurationGrowthMs = 480;
constexpr int kRateGuardBypassVoiceGrowthMs = 260;
constexpr int kMinimumInterimVoiceMs = 260;
constexpr int kUsefulInterimVoiceMs = 420;
constexpr int kContinuityRescueVoiceMs = 320;
constexpr double kMinimumInterimVoiceRatio = 0.18;
constexpr double kUsefulInterimRms = 0.008;
constexpr double kUsefulInterimPeak = 0.024;
constexpr qint64 kFinalCoverageSlackMs = 250;

qint64 currentWallClockMs()
{
    return QDateTime::currentMSecsSinceEpoch();
}

bool finalRequestCoversRollingRequest(const SttRequest &finalRequest, const SttRequest &rollingRequest)
{
    const SpeechSegment &finalSegment = finalRequest.segment;
    const SpeechSegment &rollingSegment = rollingRequest.segment;
    if (finalSegment.windowStartMs > 0
        && finalSegment.windowEndMs > finalSegment.windowStartMs
        && rollingSegment.windowStartMs > 0
        && rollingSegment.windowEndMs > rollingSegment.windowStartMs)
    {
        return rollingSegment.windowStartMs >= finalSegment.windowStartMs - kFinalCoverageSlackMs
            && rollingSegment.windowEndMs <= finalSegment.windowEndMs + kFinalCoverageSlackMs;
    }
    if (finalSegment.windowStartSample > 0
        && finalSegment.windowEndSample > finalSegment.windowStartSample
        && rollingSegment.windowStartSample > 0
        && rollingSegment.windowEndSample > rollingSegment.windowStartSample)
    {
        return rollingSegment.windowStartSample >= finalSegment.windowStartSample
            && rollingSegment.windowEndSample <= finalSegment.windowEndSample;
    }
    return false;
}

}

QString SpeechToTextEngine::classifyWindowForProbe(const ClassificationProbeInput &input)
{
    SpeechToTextEngine engine;
    SttRequest request;
    request.segment.interim = input.interim;
    request.segment.finalizationWindow = input.finalizationWindow;
    request.segment.segmentRevision = input.segmentRevision;
    request.segment.durationMs = input.durationMs;
    request.segment.voiceMs = input.voiceMs;
    request.segment.rms = input.rms;
    request.segment.peak = input.peak;

    ChainEnqueueState state;
    state.lastEnqueuedRevision = input.lastEnqueuedRevision;
    state.lastDurationMs = input.lastDurationMs;
    state.lastVoiceMs = input.lastVoiceMs;
    const ChainEnqueueState *statePtr = input.hasChainState ? &state : nullptr;
    return engine.classificationLabel(engine.classifyRequest(request, statePtr));
}

SpeechToTextEngine::BackpressureProbeResult SpeechToTextEngine::runBackpressureProbeForProbe()
{
    SpeechToTextEngine engine;
    BackpressureProbeResult result;
    QObject::connect(&engine, &SpeechToTextEngine::requestDropped, &engine, [&result](const QueueDropEvent &event) {
        result.dropReasons.append(event.reason);
        if (event.reason.startsWith(QStringLiteral("rolling_capacity"), Qt::CaseInsensitive))
        {
            ++result.evictedRollingInterims;
        }
    });

    auto makeRequest = [](const int revision, const bool interim) {
        SttRequest request;
        request.requestId = QStringLiteral("backpressure-probe-%1").arg(revision);
        request.model = QStringLiteral("probe-model");
        request.enqueuedAtMs = revision * 1000LL;
        request.segment.requestId = request.requestId;
        request.segment.logicalSegmentId = QStringLiteral("backpressure-probe-chain");
        request.segment.segmentRevision = revision;
        request.segment.windowSequenceId = revision;
        request.segment.previousWindowSequenceId = revision > 1 ? revision - 1 : 0;
        request.segment.interim = interim;
        request.segment.rollingWindow = true;
        request.segment.finalizationWindow = !interim;
        request.segment.continuation = revision > 1;
        request.segment.hasOverlap = revision > 1;
        request.segment.durationMs = interim ? 2200 : 2600;
        request.segment.voiceMs = interim ? 1700 : 2100;
        request.segment.rms = 0.050;
        request.segment.peak = 0.180;
        request.segment.sampleRate = 16000;
        request.segment.channels = 1;
        return request;
    };

    QString reason;
    for (int revision = 1; revision <= MaxQueueDepth; ++revision)
    {
        engine.tryEnqueueRequest(makeRequest(revision, true), &reason);
    }

    result.admittedFreshRollingInterim = engine.tryEnqueueRequest(makeRequest(MaxQueueDepth + 1, true), &reason);
    result.admittedFinal = engine.tryEnqueueRequest(makeRequest(MaxQueueDepth + 2, false), &reason);
    result.queueDepth = engine.m_queue.size();
    result.finalAtQueueFront = !engine.m_queue.isEmpty()
        && !engine.m_queue.first().segment.interim
        && engine.m_queue.first().segment.segmentRevision == MaxQueueDepth + 2;
    result.droppedFinalRequests = result.admittedFinal ? 0 : 1;
    return result;
}

SpeechToTextEngine::SpeechToTextEngine(QObject *parent)
    : QObject(parent)
    , m_provider(new OpenAiSpeechProvider(this))
{
    connect(m_provider, &OpenAiSpeechProvider::transcriptionFinished, this, [this](const SttResult &providerResult) {
        SttResult result = providerResult;
        const qint64 sttDurationMs = (result.startedAtMs > 0 && result.completedAtMs >= result.startedAtMs)
            ? (result.completedAtMs - result.startedAtMs)
            : -1;
        const qint64 totalPipelineMs = (result.segmentOpenedAtMs > 0 && result.completedAtMs >= result.segmentOpenedAtMs)
            ? (result.completedAtMs - result.segmentOpenedAtMs)
            : -1;
        logInfo(kLatencyCategory,
                 QStringLiteral("STT_DONE chain=%1 rev=%2 seq=%3 final=%4 rolling=%5 success=%6 outcome=%7 model='%8' text_chars=%9 stt_ms=%10 open_to_done_ms=%11 queued=%12 inflight=%13")
                     .arg(result.logicalSegmentId)
                     .arg(result.segmentRevision)
                     .arg(result.windowSequenceId)
                     .arg(result.finalResult ? 1 : 0)
                     .arg(result.rollingWindow ? 1 : 0)
                     .arg(result.success ? 1 : 0)
                     .arg(static_cast<int>(result.outcome))
                     .arg(result.model)
                     .arg(result.text.size())
                     .arg(sttDurationMs)
                     .arg(totalPipelineMs)
                     .arg(m_queue.size())
                     .arg(0));
        if (result.rollingWindow)
        {
            logInfo(kLatencyCategory,
                    QStringLiteral("[ROLLING_STT_RESULT_RECEIVED] speech_epoch_id=%1 window_sequence_id=%2 latency_ms=%3 text_len=%4 finalization_window=%5")
                        .arg(result.logicalSegmentId,
                             QString::number(result.windowSequenceId),
                             QString::number(sttDurationMs),
                             QString::number(result.text.size()),
                             result.finalizationWindow ? QStringLiteral("true") : QStringLiteral("false")));
        }
        PipelineDiagnostics::logEvent(QStringLiteral("stt_done"),
                                      {
                                          {QStringLiteral("sequence_id"), QString::number(result.windowSequenceId)},
                                          {QStringLiteral("parent_sequence_id"), QString::number(result.previousWindowSequenceId)},
                                          {QStringLiteral("duration_ms"), static_cast<int>(sttDurationMs)},
                                          {QStringLiteral("audio_ms"), static_cast<int>(qMax<qint64>(0, result.windowEndMs - result.windowStartMs))},
                                          {QStringLiteral("source_text_length"), result.text.size()},
                                          {QStringLiteral("queue_depth"), m_queue.size()},
                                          {QStringLiteral("reason"), result.success ? QStringLiteral("success") : QStringLiteral("failure")}
                                      });
        PipelineDiagnostics::logEvent(result.success ? QStringLiteral("TranscriptionSucceeded")
                                                     : QStringLiteral("TranscriptionFailed"),
                                      {
                                          {QStringLiteral("stage"), result.success ? QStringLiteral("TranscriptionSucceeded")
                                                                                  : QStringLiteral("TranscriptionFailed")},
                                          {QStringLiteral("segmentSeq"), QString::number(result.windowSequenceId)},
                                          {QStringLiteral("timestamp"), QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs)},
                                          {QStringLiteral("durationMs"), static_cast<int>(sttDurationMs)},
                                          {QStringLiteral("inputBytes"), result.rawResponse.size()},
                                          {QStringLiteral("outputBytes"), Utility::normalizeDisplayText(result.text).size()},
                                          {QStringLiteral("success"), result.success},
                                          {QStringLiteral("reason"), result.success ? QStringLiteral("success") : result.error.left(120)}
                                      });
        logDebug(kLatencyCategory,
                 QStringLiteral("STT_REQUEST_DONE chain=%1 rev=%2 seq=%3 final=%4 rolling=%5 success=%6 outcome=%7 stt_ms=%8")
                     .arg(result.logicalSegmentId)
                     .arg(result.segmentRevision)
                     .arg(result.windowSequenceId)
                     .arg(result.finalResult ? 1 : 0)
                     .arg(result.rollingWindow ? 1 : 0)
                     .arg(result.success ? 1 : 0)
                     .arg(static_cast<int>(result.outcome))
                     .arg(sttDurationMs));
        logDebug(kLatencyCategory,
                 QStringLiteral("[STT] result_received chain=%1 rev=%2 final=%3 success=%4 outcome=%5")
                     .arg(result.logicalSegmentId)
                     .arg(result.segmentRevision)
                     .arg(result.finalResult ? 1 : 0)
                     .arg(result.success ? 1 : 0)
                     .arg(static_cast<int>(result.outcome)));

        if (m_preemptedRequestIds.remove(result.requestId))
        {
            logInfo(kLatencyCategory,
                    QStringLiteral("STT_STALE_ROLLING_RESULT_IGNORED request=%1 chain=%2 rev=%3 seq=%4 outcome=%5 reason=preempted_for_final")
                        .arg(result.requestId,
                             result.logicalSegmentId,
                             QString::number(result.segmentRevision),
                             QString::number(result.windowSequenceId),
                             QString::number(static_cast<int>(result.outcome))));
            m_rescueParents.remove(result.requestId);
            m_busy = false;
            m_activeRequest = SttRequest{};
            emit stateChanged(ServiceState::Running, QStringLiteral("Superseded rolling STT ignored"));
            processNext();
            return;
        }

        if (result.rescueAttempt)
        {
            const SttResult firstCandidate = m_rescueParents.take(result.parentRequestId);
            if (!firstCandidate.requestId.trimmed().isEmpty())
            {
                const SttResult selected = selectBestTranscriptCandidate(firstCandidate, result);
                const qint64 addedLatencyMs = qMax<qint64>(0, result.completedAtMs - firstCandidate.completedAtMs);
                PipelineDiagnostics::logEvent(QStringLiteral("stt_rescue_done"),
                                              {
                                                  {QStringLiteral("sequence_id"), QString::number(result.windowSequenceId)},
                                                  {QStringLiteral("parent_sequence_id"), QString::number(result.previousWindowSequenceId)},
                                                  {QStringLiteral("duration_ms"), static_cast<int>(addedLatencyMs)},
                                                  {QStringLiteral("audio_ms"), static_cast<int>(qMax<qint64>(0, result.windowEndMs - result.windowStartMs))},
                                                  {QStringLiteral("source_text_length"), selected.text.size()},
                                                  {QStringLiteral("queue_depth"), m_queue.size()},
                                                  {QStringLiteral("reason"), selected.sttCandidateSelectionReason},
                                                  {QStringLiteral("accepted_rescue"), selected.requestId == result.requestId}
                                              });
                result = selected;
            }
        }
        else if (shouldRunRescue(result, m_activeRequest))
        {
            SttRequest rescueRequest = buildRescueRequest(result, m_activeRequest);
            if (!rescueRequest.requestId.trimmed().isEmpty())
            {
                m_rescueParents.insert(result.requestId, result);
                m_activeRequest = rescueRequest;
                PipelineDiagnostics::logEvent(QStringLiteral("stt_rescue_start"),
                                              {
                                                  {QStringLiteral("sequence_id"), QString::number(result.windowSequenceId)},
                                                  {QStringLiteral("parent_sequence_id"), QString::number(result.previousWindowSequenceId)},
                                                  {QStringLiteral("duration_ms"), 0},
                                                  {QStringLiteral("audio_ms"), static_cast<int>(qMax<qint64>(0, result.windowEndMs - result.windowStartMs))},
                                                  {QStringLiteral("source_text_length"), result.text.size()},
                                                  {QStringLiteral("queue_depth"), m_queue.size()},
                                                  {QStringLiteral("reason"), rescueRequest.sourceQualityReasons.join(QLatin1Char(','))}
                                              });
                QTimer::singleShot(0, m_provider, [this, rescueRequest]() {
                    if (!m_busy || m_activeRequest.requestId != rescueRequest.requestId)
                    {
                        return;
                    }
                    m_provider->transcribe(rescueRequest);
                });
                return;
            }
        }

        if (result.finalResult)
        {
            const QString chainKey = result.logicalSegmentId.trimmed().toCaseFolded();
            if (!chainKey.isEmpty())
            {
                m_chainEnqueueStates.remove(chainKey);
            }
        }

        m_busy = false;
        m_activeRequest = SttRequest{};
        if (result.success)
        {
            emit stateChanged(ServiceState::Running, QStringLiteral("Transcript ready"));
        }
        else if (result.outcome == SttOutcome::NoSpeechDetected)
        {
            emit stateChanged(ServiceState::Running, QStringLiteral("No speech detected"));
        }
        else if (result.outcome == SttOutcome::EmptyTranscript)
        {
            emit stateChanged(ServiceState::Running, QStringLiteral("Empty transcript"));
        }
        else if (result.outcome == SttOutcome::TimedOut)
        {
            emit stateChanged(ServiceState::Running, QStringLiteral("Speech segment timed out"));
        }
        else if (result.outcome == SttOutcome::Cancelled)
        {
            emit stateChanged(ServiceState::Stopped, QStringLiteral("Speech-to-text stopped"));
        }
        else if (!result.error.trimmed().isEmpty())
        {
            emit stateChanged(ServiceState::Error, result.error);
        }

        if (result.rollingWindow)
        {
            logInfo(kLatencyCategory,
                    QStringLiteral("[ROLLING_STT_EMITTED_TO_APP] speech_epoch_id=%1 window_sequence_id=%2 segment_revision=%3 text_len=%4 finalization_window=%5")
                        .arg(result.logicalSegmentId,
                             QString::number(result.windowSequenceId),
                             QString::number(result.segmentRevision),
                             QString::number(result.text.size()),
                             result.finalizationWindow ? QStringLiteral("true") : QStringLiteral("false")));
        }
        emit transcriptionReady(result);
        processNext();
    });
}

SpeechToTextEngine::~SpeechToTextEngine() = default;

void SpeechToTextEngine::setApiKey(const QString &apiKey)
{
    m_provider->setApiKey(apiKey);
}

void SpeechToTextEngine::enqueueRequest(const SttRequest &request)
{
    SttRequest timedRequest = request;
    timedRequest.enqueuedAtMs = currentWallClockMs();

    QString reason;
    const QString chainKey = normalizedChainKey(timedRequest);
    const auto stateIt = chainKey.isEmpty()
        ? m_chainEnqueueStates.cend()
        : m_chainEnqueueStates.constFind(chainKey);
    const ChainEnqueueState *classificationState = stateIt != m_chainEnqueueStates.cend() ? &(*stateIt) : nullptr;
    const SttWindowClass windowClass = classifyRequest(timedRequest, classificationState);
    const QString classLabel = classificationLabel(windowClass);
    const double voiceRatio = segmentVoiceRatio(timedRequest.segment);
    if (tryEnqueueRequest(timedRequest, &reason))
    {
        logInfo(kLatencyCategory,
                QStringLiteral("STT_ENQUEUE request=%1 chain=%2 rev=%3 seq=%4 final=%5 rolling=%6 class=%7 action=enqueue model='%8' wav_bytes=%9 duration_ms=%10 voice_ms=%11 voice_ratio=%12 rms=%13 peak=%14 queue_depth=%15")
                    .arg(timedRequest.requestId,
                         timedRequest.segment.logicalSegmentId,
                         QString::number(timedRequest.segment.segmentRevision),
                         QString::number(timedRequest.segment.windowSequenceId),
                         timedRequest.segment.interim ? QStringLiteral("0") : QStringLiteral("1"),
                         timedRequest.segment.rollingWindow ? QStringLiteral("1") : QStringLiteral("0"),
                         classLabel,
                         timedRequest.model,
                         QString::number(timedRequest.segment.wavData.size()),
                         QString::number(timedRequest.segment.durationMs),
                         QString::number(timedRequest.segment.voiceMs),
                         QString::number(voiceRatio, 'f', 3),
                         QString::number(timedRequest.segment.rms, 'f', 5),
                         QString::number(timedRequest.segment.peak, 'f', 5),
                         QString::number(m_queue.size())));
        PipelineDiagnostics::logEvent(QStringLiteral("stt_enqueue"),
                                      {
                                          {QStringLiteral("sequence_id"), QString::number(timedRequest.segment.windowSequenceId)},
                                          {QStringLiteral("parent_sequence_id"), QString::number(timedRequest.segment.previousWindowSequenceId)},
                                          {QStringLiteral("chain_id"), timedRequest.segment.logicalSegmentId},
                                          {QStringLiteral("rolling_window"), timedRequest.segment.rollingWindow},
                                          {QStringLiteral("interim"), timedRequest.segment.interim},
                                          {QStringLiteral("final"), !timedRequest.segment.interim},
                                          {QStringLiteral("duration_ms"), static_cast<int>(timedRequest.segment.durationMs)},
                                          {QStringLiteral("audio_ms"), static_cast<int>(timedRequest.segment.durationMs)},
                                          {QStringLiteral("queue_depth"), m_queue.size()},
                                          {QStringLiteral("reason"), classLabel}
                                      });
        if (!m_busy)
        {
            processNext();
        }
    }
    else
    {
        logInfo(kLatencyCategory,
                QStringLiteral("STT_DROP request=%1 chain=%2 rev=%3 seq=%4 final=%5 rolling=%6 class=%7 harmful=%8 action=drop model='%9' reason='%10' duration_ms=%11 voice_ms=%12 voice_ratio=%13 rms=%14 peak=%15 queue_depth=%16")
                    .arg(timedRequest.requestId,
                         timedRequest.segment.logicalSegmentId,
                         QString::number(timedRequest.segment.segmentRevision),
                         QString::number(timedRequest.segment.windowSequenceId),
                         timedRequest.segment.interim ? QStringLiteral("0") : QStringLiteral("1"),
                         timedRequest.segment.rollingWindow ? QStringLiteral("1") : QStringLiteral("0"),
                         classLabel,
                         isFinalWorthy(windowClass) ? QStringLiteral("1") : QStringLiteral("0"),
                         timedRequest.model,
                         reason,
                         QString::number(timedRequest.segment.durationMs),
                         QString::number(timedRequest.segment.voiceMs),
                         QString::number(voiceRatio, 'f', 3),
                         QString::number(timedRequest.segment.rms, 'f', 5),
                         QString::number(timedRequest.segment.peak, 'f', 5),
                         QString::number(m_queue.size())));
        PipelineDiagnostics::logEvent(QStringLiteral("queue_backpressure"),
                                      {
                                          {QStringLiteral("sequence_id"), QString::number(timedRequest.segment.windowSequenceId)},
                                          {QStringLiteral("parent_sequence_id"), QString::number(timedRequest.segment.previousWindowSequenceId)},
                                          {QStringLiteral("duration_ms"), static_cast<int>(timedRequest.segment.durationMs)},
                                          {QStringLiteral("audio_ms"), static_cast<int>(timedRequest.segment.durationMs)},
                                          {QStringLiteral("queue_depth"), m_queue.size()},
                                          {QStringLiteral("reason"), reason}
                                      });
    }
}

void SpeechToTextEngine::abortAll()
{
    m_queue.clear();
    m_chainEnqueueStates.clear();
    m_rescueParents.clear();
    m_preemptedRequestIds.clear();
    m_activeRequest = SttRequest{};
    m_sttRollingDroppedCoveredByFinal = 0;
    m_sttRollingDroppedCapacityPossibleLoss = 0;
    m_sttFinalRejectedCapacity = 0;
    m_sttFinalAdmittedAfterPreemption = 0;
    m_sttBufferedAudioLimitDrops = 0;
    m_provider->abortAll();
    m_busy = false;
    emit stateChanged(ServiceState::Stopped, QStringLiteral("Speech-to-text stopped"));
}

bool SpeechToTextEngine::tryEnqueueRequest(const SttRequest &request, QString *reason)
{
    const qint64 nowMs = request.enqueuedAtMs > 0 ? request.enqueuedAtMs : currentWallClockMs();
    pruneRateGuardState(nowMs);

    const QString chainKey = normalizedChainKey(request);
    const bool incomingFinalRequest = !request.segment.interim;
    bool preemptedRollingForFinal = false;
    auto hasOlderQueuedSameChainRequest = [&]() {
        for (const SttRequest &queued : m_queue)
        {
            if (isSameLogicalSegment(queued, request) && requestIsOlder(queued, request))
            {
                return true;
            }
        }

        return false;
    };
    const bool hasOlderActiveSameChainRequest = m_busy
        && isSameLogicalSegment(m_activeRequest, request)
        && requestIsOlder(m_activeRequest, request);
    if (!chainKey.isEmpty())
    {
        const bool finalRequest = incomingFinalRequest;
        const auto stateIt = m_chainEnqueueStates.constFind(chainKey);
        const ChainEnqueueState *chainState = stateIt != m_chainEnqueueStates.cend() ? &(*stateIt) : nullptr;
        QString weakInterimReason;
        const SttWindowClass windowClass = classifyRequest(request, chainState);
        logDebug(kLatencyCategory,
                 QStringLiteral("STT_WINDOW_CLASS request=%1 chain=%2 rev=%3 seq=%4 class=%5 duration_ms=%6 voice_ms=%7 voice_ratio=%8 rms=%9 peak=%10")
                     .arg(request.requestId,
                          request.segment.logicalSegmentId,
                          QString::number(request.segment.segmentRevision),
                          QString::number(request.segment.windowSequenceId),
                          classificationLabel(windowClass),
                          QString::number(request.segment.durationMs),
                          QString::number(request.segment.voiceMs),
                          QString::number(segmentVoiceRatio(request.segment), 'f', 3),
                          QString::number(request.segment.rms, 'f', 5),
                          QString::number(request.segment.peak, 'f', 5)));
        if (!finalRequest && shouldDropWeakInterimRequest(request, chainState, &weakInterimReason))
        {
            logInfo(kLatencyCategory,
                    QStringLiteral("WEAK_SPEECH_ALLOWED_TO_STT layer=stt request=%1 chain=%2 rev=%3 seq=%4 reason=%5 voice_ms=%6 segment_ms=%7 voice_ratio=%8")
                        .arg(request.requestId,
                             request.segment.logicalSegmentId,
                             QString::number(request.segment.segmentRevision),
                             QString::number(request.segment.windowSequenceId),
                             weakInterimReason,
                             QString::number(request.segment.voiceMs),
                             QString::number(request.segment.durationMs),
                             QString::number(segmentVoiceRatio(request.segment), 'f', 3)));
            logDebug(kLatencyCategory,
                     QStringLiteral("[STT] weak_interim_metadata_only chain=%1 rev=%2 reason=%3 voice_ms=%4 segment_ms=%5 voice_ratio=%6")
                         .arg(request.segment.logicalSegmentId)
                         .arg(request.segment.segmentRevision)
                         .arg(weakInterimReason)
                         .arg(request.segment.voiceMs)
                         .arg(request.segment.durationMs)
                         .arg(segmentVoiceRatio(request.segment), 0, 'f', 3));
        }
        if (finalRequest)
        {
            logDebug(kLatencyCategory,
                     QStringLiteral("[STT] enqueue_final chain=%1 rev=%2 reason=final")
                         .arg(request.segment.logicalSegmentId)
                         .arg(request.segment.segmentRevision));
        }
        else if (stateIt != m_chainEnqueueStates.cend())
        {
            const qint64 spacingMs = nowMs - stateIt->lastEnqueuedAtMs;
            if (spacingMs >= 0 && spacingMs < kPerChainMinimumEnqueueSpacingMs)
            {
                qint64 durationGrowthMs = 0;
                int voiceGrowthMs = 0;
                const bool hasMeaningfulContinuationGrowth =
                    request.segment.segmentRevision > stateIt->lastEnqueuedRevision
                    && (request.segment.durationMs > stateIt->lastDurationMs
                        || request.segment.voiceMs > stateIt->lastVoiceMs);
                const bool refreshingOutstandingSameChain =
                    hasMeaningfulContinuationGrowth
                    && (hasOlderQueuedSameChainRequest() || hasOlderActiveSameChainRequest);
                if (shouldBypassRateGuard(stateIt.value(), request, &durationGrowthMs, &voiceGrowthMs))
                {
                    logDebug(kLatencyCategory,
                             QStringLiteral("[STT] enqueue_interim chain=%1 rev=%2 reason=material_growth spacing_ms=%3 duration_growth_ms=%4 voice_growth_ms=%5")
                                 .arg(request.segment.logicalSegmentId)
                                 .arg(request.segment.segmentRevision)
                                 .arg(spacingMs)
                                 .arg(durationGrowthMs)
                                 .arg(voiceGrowthMs));
                }
                else if (refreshingOutstandingSameChain)
                {
                    logDebug(kLatencyCategory,
                             QStringLiteral("[STT] enqueue_interim chain=%1 rev=%2 reason=refresh_outstanding_same_chain spacing_ms=%3")
                                 .arg(request.segment.logicalSegmentId)
                                 .arg(request.segment.segmentRevision)
                                 .arg(spacingMs));
                }
                else
                {
                    logDebug(kLatencyCategory,
                             QStringLiteral("[STT] enqueue_interim chain=%1 rev=%2 reason=rate_guard_metadata_only spacing_ms=%3")
                                 .arg(request.segment.logicalSegmentId)
                                 .arg(request.segment.segmentRevision)
                                 .arg(spacingMs));
                }
            }
            else
            {
                logDebug(kLatencyCategory,
                         QStringLiteral("[STT] enqueue_interim chain=%1 rev=%2 reason=spacing_ok")
                             .arg(request.segment.logicalSegmentId)
                             .arg(request.segment.segmentRevision));
            }
        }
        else
        {
            logDebug(kLatencyCategory,
                     QStringLiteral("[STT] enqueue_interim chain=%1 rev=%2 reason=first_for_chain")
                         .arg(request.segment.logicalSegmentId)
                         .arg(request.segment.segmentRevision));
        }
    }

    for (int index = m_queue.size() - 1; index >= 0; --index)
    {
        if (!request.segment.rollingWindow
            && !m_queue.at(index).segment.rollingWindow
            && isSameLogicalSegment(m_queue.at(index), request)
            && requestIsOlder(m_queue.at(index), request))
        {
            logDebug(kLatencyCategory,
                     QStringLiteral("[STT] replaced_interim chain=%1 dropped_rev=%2 replacement_rev=%3 replacement_final=%4")
                         .arg(request.segment.logicalSegmentId)
                         .arg(m_queue.at(index).segment.segmentRevision)
                         .arg(request.segment.segmentRevision)
                         .arg(request.segment.interim ? 0 : 1));
            dropQueuedRequest(index, QStringLiteral("Superseded by fresher speech segment"));
        }
    }

    if (m_busy && isSameLogicalSegment(m_activeRequest, request) && requestIsOlder(m_activeRequest, request))
    {
        logDebug(kLatencyCategory,
                 QStringLiteral("[STT] kept_active_until_final chain=%1 active_rev=%2 queued_rev=%3")
                     .arg(request.segment.logicalSegmentId)
                     .arg(m_activeRequest.segment.segmentRevision)
                     .arg(request.segment.segmentRevision));
    }

    const bool sameChainOlderActiveRequest = m_busy
        && isSameLogicalSegment(m_activeRequest, request)
        && requestIsOlder(m_activeRequest, request);
    const qint64 activeDurationGrowthMs = qMax<qint64>(0, request.segment.durationMs - m_activeRequest.segment.durationMs);
    const int activeVoiceGrowthMs = qMax(0, request.segment.voiceMs - m_activeRequest.segment.voiceMs);
    if (sameChainOlderActiveRequest
        && m_activeRequest.segment.interim
        && incomingFinalRequest)
    {
        if (m_activeRequest.segment.rollingWindow && !m_preemptedRequestIds.contains(m_activeRequest.requestId))
        {
            m_preemptedRequestIds.insert(m_activeRequest.requestId);
            preemptedRollingForFinal = true;
            const bool coveredByFinal = finalRequestCoversRollingRequest(request, m_activeRequest);
            if (coveredByFinal)
            {
                ++m_sttRollingDroppedCoveredByFinal;
            }
            else
            {
                ++m_sttRollingDroppedCapacityPossibleLoss;
            }
            logInfo(kLatencyCategory,
                    QStringLiteral("STT_PREEMPT_ROLLING_FOR_FINAL request=%1 preempted_request=%2 chain=%3 active=1 active_rev=%4 final_rev=%5 active_seq=%6 final_seq=%7 reason=final_priority classification=%8 covered_by_final=%9 counters_covered=%10 counters_possible_loss=%11")
                        .arg(request.requestId,
                             m_activeRequest.requestId,
                             request.segment.logicalSegmentId,
                             QString::number(m_activeRequest.segment.segmentRevision),
                             QString::number(request.segment.segmentRevision),
                             QString::number(m_activeRequest.segment.windowSequenceId),
                             QString::number(request.segment.windowSequenceId),
                             coveredByFinal ? QStringLiteral("covered_by_final") : QStringLiteral("possible_interim_loss"),
                             coveredByFinal ? QStringLiteral("true") : QStringLiteral("false"),
                             QString::number(m_sttRollingDroppedCoveredByFinal),
                             QString::number(m_sttRollingDroppedCapacityPossibleLoss)));
        }
        else
        {
            logDebug(kLatencyCategory,
                     QStringLiteral("STT_ABORT_ACTIVE chain=%1 active_rev=%2 replacement_rev=%3 replacement_final=%4 duration_growth_ms=%5 voice_growth_ms=%6")
                         .arg(request.segment.logicalSegmentId)
                         .arg(m_activeRequest.segment.segmentRevision)
                         .arg(request.segment.segmentRevision)
                         .arg(incomingFinalRequest ? 1 : 0)
                         .arg(activeDurationGrowthMs)
                         .arg(activeVoiceGrowthMs));
        }
        m_provider->abortAll();
    }
    else if (sameChainOlderActiveRequest && m_activeRequest.segment.interim && request.segment.interim)
    {
        logDebug(kLatencyCategory,
                 QStringLiteral("[STT] kept_active_until_final chain=%1 active_rev=%2 queued_rev=%3 duration_growth_ms=%4 voice_growth_ms=%5")
                     .arg(request.segment.logicalSegmentId)
                     .arg(m_activeRequest.segment.segmentRevision)
                     .arg(request.segment.segmentRevision)
                     .arg(activeDurationGrowthMs)
                     .arg(activeVoiceGrowthMs));
    }

    auto findOldestQueuedInterimIndex = [&](const bool weakOnly) {
        for (int index = 0; index < m_queue.size(); ++index)
        {
            if (!m_queue.at(index).segment.interim || m_queue.at(index).segment.rollingWindow)
            {
                continue;
            }
            if (!weakOnly || classifyRequest(m_queue.at(index)) == SttWindowClass::InterimWeak)
            {
                return index;
            }
        }

        return -1;
    };
    if (incomingFinalRequest)
    {
        for (int index = m_queue.size() - 1; index >= 0; --index)
        {
            const SttRequest &queued = m_queue.at(index);
            if (queued.segment.interim
                && queued.segment.rollingWindow
                && isSameLogicalSegment(queued, request))
            {
                preemptedRollingForFinal = true;
                const bool coveredByFinal = finalRequestCoversRollingRequest(request, queued);
                if (coveredByFinal)
                {
                    ++m_sttRollingDroppedCoveredByFinal;
                }
                else
                {
                    ++m_sttRollingDroppedCapacityPossibleLoss;
                }
                const QString dropReason = coveredByFinal
                    ? QStringLiteral("rolling_capacity_preempted_for_final_covered_by_final")
                    : QStringLiteral("rolling_capacity_preempted_for_final_possible_interim_loss");
                logInfo(kLatencyCategory,
                        QStringLiteral("STT_PREEMPT_ROLLING_FOR_FINAL request=%1 preempted_request=%2 chain=%3 active=0 queued_index=%4 rolling_rev=%5 final_rev=%6 rolling_seq=%7 final_seq=%8 reason=final_priority classification=%9 covered_by_final=%10 counters_covered=%11 counters_possible_loss=%12")
                            .arg(request.requestId,
                                 queued.requestId,
                                 request.segment.logicalSegmentId,
                                 QString::number(index),
                                 QString::number(queued.segment.segmentRevision),
                                 QString::number(request.segment.segmentRevision),
                                 QString::number(queued.segment.windowSequenceId),
                                 QString::number(request.segment.windowSequenceId),
                                 coveredByFinal ? QStringLiteral("covered_by_final") : QStringLiteral("possible_interim_loss"),
                                 coveredByFinal ? QStringLiteral("true") : QStringLiteral("false"),
                                 QString::number(m_sttRollingDroppedCoveredByFinal),
                                 QString::number(m_sttRollingDroppedCapacityPossibleLoss)));
                dropQueuedRequest(index, dropReason);
            }
        }
    }

    auto findOldestQueuedRollingInterimIndex = [&]() {
        for (int index = 0; index < m_queue.size(); ++index)
        {
            const SttRequest &queued = m_queue.at(index);
            if (!queued.segment.interim
                || !queued.segment.rollingWindow)
            {
                continue;
            }

            return index;
        }

        return -1;
    };

    while (m_queue.size() >= MaxQueueDepth)
    {
        if (m_queue.isEmpty())
        {
            break;
        }

        const int rollingInterimIndex = findOldestQueuedRollingInterimIndex();
        if (rollingInterimIndex >= 0)
        {
            if (incomingFinalRequest)
            {
                ++m_sttRollingDroppedCapacityPossibleLoss;
            }
            dropQueuedRequest(rollingInterimIndex,
                              incomingFinalRequest
                                  ? QStringLiteral("rolling_capacity_evicted_under_backpressure_actual_possible_loss")
                                  : QStringLiteral("rolling_capacity_evicted_under_backpressure_superseded_by_newer_rolling"));
            continue;
        }

        int interimIndex = findOldestQueuedInterimIndex(true);
        if (interimIndex < 0)
        {
            interimIndex = findOldestQueuedInterimIndex(false);
        }
        if (interimIndex >= 0)
        {
            const QString interimDropReason = request.segment.interim
                ? QStringLiteral("Dropped queued interim speech segment to preserve STT queue capacity")
                : QStringLiteral("Dropped queued interim speech segment to admit a final transcript update");
            dropQueuedRequest(interimIndex, interimDropReason);
            continue;
        }

        if (request.segment.interim)
        {
            break;
        }

        break;
    }

    if (m_queue.size() >= MaxQueueDepth)
    {
        const QString dropReason = incomingFinalRequest
            ? QStringLiteral("Speech-to-text queue is full; final-worthy request preserved from silent eviction but could not be admitted")
            : QStringLiteral("Speech-to-text queue is full");
        if (reason != nullptr)
        {
            *reason = dropReason;
        }

        if (request.segment.rollingWindow && request.segment.interim)
        {
            logInfo(kLatencyCategory,
                    QStringLiteral("STT_ROLLING_DROPPED_FOR_CAPACITY request=%1 chain=%2 rev=%3 seq=%4 reason=max_queue_depth queue_depth=%5")
                        .arg(request.requestId,
                             request.segment.logicalSegmentId,
                             QString::number(request.segment.segmentRevision),
                             QString::number(request.segment.windowSequenceId),
                             QString::number(m_queue.size())));
        }
        if (incomingFinalRequest)
        {
            ++m_sttFinalRejectedCapacity;
            logError(kLatencyCategory,
                     QStringLiteral("STT_FINAL_REJECTED_FOR_CAPACITY request=%1 chain=%2 rev=%3 seq=%4 queue_depth=%5 buffered_audio_ms=%6 final_duration_ms=%7 counters_final_rejected=%8")
                         .arg(request.requestId,
                              request.segment.logicalSegmentId,
                              QString::number(request.segment.segmentRevision),
                              QString::number(request.segment.windowSequenceId),
                              QString::number(m_queue.size()),
                              QString::number(queuedBufferedAudioMs()),
                              QString::number(request.segment.durationMs),
                              QString::number(m_sttFinalRejectedCapacity)));
            PipelineDiagnostics::logEvent(QStringLiteral("stt_final_rejected_capacity"),
                                          {
                                              {QStringLiteral("sequence_id"), QString::number(request.segment.windowSequenceId)},
                                              {QStringLiteral("chain_id"), request.segment.logicalSegmentId},
                                              {QStringLiteral("queue_depth"), m_queue.size()},
                                              {QStringLiteral("buffered_audio_ms"), queuedBufferedAudioMs()},
                                              {QStringLiteral("duration_ms"), static_cast<int>(request.segment.durationMs)},
                                              {QStringLiteral("reason"), QStringLiteral("STT_FINAL_REJECTED_FOR_CAPACITY")}
                                          });
        }
        emit requestDropped(QueueDropEvent{
            request.requestId,
            QStringLiteral("stt"),
            dropReason,
            QDateTime::currentDateTimeUtc()
        });
        return false;
    }

    const qint64 bufferedAudioMs = queuedBufferedAudioMs();
    if (bufferedAudioMs + qMax<qint64>(0, request.segment.durationMs) > MaxBufferedAudioMs)
    {
        ++m_sttBufferedAudioLimitDrops;
        const QString dropReason = QStringLiteral("Speech-to-text buffered audio bound reached; request rejected with diagnostics");
        if (reason != nullptr)
        {
            *reason = dropReason;
        }
        if (request.segment.rollingWindow && request.segment.interim)
        {
            logInfo(kLatencyCategory,
                    QStringLiteral("STT_ROLLING_DROPPED_FOR_CAPACITY request=%1 chain=%2 rev=%3 seq=%4 reason=max_buffered_audio_ms queue_depth=%5 buffered_audio_ms=%6 max_buffered_audio_ms=%7")
                        .arg(request.requestId,
                             request.segment.logicalSegmentId,
                             QString::number(request.segment.segmentRevision),
                             QString::number(request.segment.windowSequenceId),
                             QString::number(m_queue.size()),
                             QString::number(bufferedAudioMs),
                             QString::number(MaxBufferedAudioMs)));
        }
        PipelineDiagnostics::logEvent(QStringLiteral("queue_backpressure"),
                                      {
                                          {QStringLiteral("sequence_id"), QString::number(request.segment.windowSequenceId)},
                                          {QStringLiteral("parent_sequence_id"), QString::number(request.segment.previousWindowSequenceId)},
                                          {QStringLiteral("chain_id"), request.segment.logicalSegmentId},
                                          {QStringLiteral("rolling_window"), request.segment.rollingWindow},
                                          {QStringLiteral("interim"), request.segment.interim},
                                          {QStringLiteral("final"), !request.segment.interim},
                                          {QStringLiteral("duration_ms"), static_cast<int>(request.segment.durationMs)},
                                          {QStringLiteral("audio_ms"), static_cast<int>(request.segment.durationMs)},
                                          {QStringLiteral("queue_depth"), m_queue.size()},
                                          {QStringLiteral("reason"), QStringLiteral("stt_buffered_audio_ms_bound")},
                                          {QStringLiteral("buffered_audio_ms"), bufferedAudioMs},
                                          {QStringLiteral("max_buffered_audio_ms"), MaxBufferedAudioMs}
                                      });
        emit requestDropped(QueueDropEvent{
            request.requestId,
            QStringLiteral("stt"),
            dropReason,
            QDateTime::currentDateTimeUtc()
        });
        return false;
    }

    int insertIndex = m_queue.size();
    if (!request.segment.interim
        || (sameChainOlderActiveRequest && incomingFinalRequest))
    {
        for (int index = 0; index < m_queue.size(); ++index)
        {
            if (m_queue.at(index).segment.interim)
            {
                insertIndex = index;
                break;
            }
        }
    }

    if (insertIndex >= 0 && insertIndex < m_queue.size())
    {
        m_queue.insert(insertIndex, request);
    }
    else
    {
        m_queue.enqueue(request);
    }
    if (!chainKey.isEmpty())
    {
        rememberAllowedEnqueue(chainKey, request);
    }
    if (incomingFinalRequest)
    {
        if (preemptedRollingForFinal)
        {
            ++m_sttFinalAdmittedAfterPreemption;
        }
        logInfo(kLatencyCategory,
                QStringLiteral("STT_FINAL_PRIORITY_ADMITTED request=%1 chain=%2 rev=%3 seq=%4 queue_depth=%5 insert_index=%6 active_preempted=%7 admitted_after_preemption=%8 counters_final_after_preemption=%9")
                    .arg(request.requestId,
                         request.segment.logicalSegmentId,
                         QString::number(request.segment.segmentRevision),
                         QString::number(request.segment.windowSequenceId),
                         QString::number(m_queue.size()),
                         QString::number(insertIndex),
                         m_preemptedRequestIds.isEmpty() ? QStringLiteral("0") : QStringLiteral("1"),
                         preemptedRollingForFinal ? QStringLiteral("true") : QStringLiteral("false"),
                         QString::number(m_sttFinalAdmittedAfterPreemption)));
    }
    return true;
}

void SpeechToTextEngine::dropQueuedRequest(const int index, const QString &reason)
{
    if (index < 0 || index >= m_queue.size())
    {
        return;
    }

    const SttRequest dropped = m_queue.takeAt(index);
    const SttWindowClass windowClass = classifyRequest(dropped);
    const double voiceRatio = segmentVoiceRatio(dropped.segment);
    if (dropped.segment.rollingWindow
        && dropped.segment.interim
        && reason.startsWith(QStringLiteral("rolling_capacity"), Qt::CaseInsensitive))
    {
        logInfo(kLatencyCategory,
                QStringLiteral("STT_ROLLING_DROPPED_FOR_CAPACITY request=%1 chain=%2 rev=%3 seq=%4 reason=%5 queue_depth=%6")
                    .arg(dropped.requestId,
                         dropped.segment.logicalSegmentId,
                         QString::number(dropped.segment.segmentRevision),
                         QString::number(dropped.segment.windowSequenceId),
                         reason,
                         QString::number(m_queue.size())));
    }
    logInfo(kLatencyCategory,
            QStringLiteral("STT_DROP request=%1 chain=%2 rev=%3 seq=%4 final=%5 rolling=%6 class=%7 harmful=%8 action=evict model='%9' reason='%10' duration_ms=%11 voice_ms=%12 voice_ratio=%13 rms=%14 peak=%15 queue_depth=%16")
                .arg(dropped.requestId,
                     dropped.segment.logicalSegmentId,
                     QString::number(dropped.segment.segmentRevision),
                     QString::number(dropped.segment.windowSequenceId),
                     dropped.segment.interim ? QStringLiteral("0") : QStringLiteral("1"),
                     dropped.segment.rollingWindow ? QStringLiteral("1") : QStringLiteral("0"),
                     classificationLabel(windowClass),
                     isFinalWorthy(windowClass) ? QStringLiteral("1") : QStringLiteral("0"),
                     dropped.model,
                     reason,
                     QString::number(dropped.segment.durationMs),
                     QString::number(dropped.segment.voiceMs),
                     QString::number(voiceRatio, 'f', 3),
                     QString::number(dropped.segment.rms, 'f', 5),
                     QString::number(dropped.segment.peak, 'f', 5),
                     QString::number(m_queue.size())));
    emit requestDropped(QueueDropEvent{
        dropped.requestId,
        QStringLiteral("stt"),
        reason,
        QDateTime::currentDateTimeUtc()
    });
    PipelineDiagnostics::logEvent(QStringLiteral("queue_drop_detected"),
                                  {
                                      {QStringLiteral("sequence_id"), QString::number(dropped.segment.windowSequenceId)},
                                      {QStringLiteral("parent_sequence_id"), QString::number(dropped.segment.previousWindowSequenceId)},
                                      {QStringLiteral("chain_id"), dropped.segment.logicalSegmentId},
                                      {QStringLiteral("rolling_window"), dropped.segment.rollingWindow},
                                      {QStringLiteral("interim"), dropped.segment.interim},
                                      {QStringLiteral("final"), !dropped.segment.interim},
                                      {QStringLiteral("duration_ms"), static_cast<int>(dropped.segment.durationMs)},
                                      {QStringLiteral("audio_ms"), static_cast<int>(dropped.segment.durationMs)},
                                      {QStringLiteral("queue_depth"), m_queue.size()},
                                      {QStringLiteral("reason"), reason}
                                  });
}

bool SpeechToTextEngine::isSameLogicalSegment(const SttRequest &left, const SttRequest &right) const
{
    return !left.segment.logicalSegmentId.trimmed().isEmpty()
        && left.segment.logicalSegmentId.compare(right.segment.logicalSegmentId, Qt::CaseInsensitive) == 0;
}

bool SpeechToTextEngine::requestIsOlder(const SttRequest &candidate, const SttRequest &incoming) const
{
    if (!isSameLogicalSegment(candidate, incoming))
    {
        return false;
    }

    if (candidate.segment.segmentRevision != incoming.segment.segmentRevision)
    {
        return candidate.segment.segmentRevision < incoming.segment.segmentRevision;
    }

    return candidate.segment.interim && !incoming.segment.interim;
}

QString SpeechToTextEngine::normalizedChainKey(const SttRequest &request) const
{
    return request.segment.logicalSegmentId.trimmed().toCaseFolded();
}

bool SpeechToTextEngine::shouldBypassRateGuard(const ChainEnqueueState &state,
                                               const SttRequest &request,
                                               qint64 *durationGrowthMs,
                                               int *voiceGrowthMs) const
{
    const qint64 durationGrowth = qMax<qint64>(0, request.segment.durationMs - state.lastDurationMs);
    const int voiceGrowth = qMax(0, request.segment.voiceMs - state.lastVoiceMs);
    if (durationGrowthMs != nullptr)
    {
        *durationGrowthMs = durationGrowth;
    }
    if (voiceGrowthMs != nullptr)
    {
        *voiceGrowthMs = voiceGrowth;
    }

    return request.segment.segmentRevision > state.lastEnqueuedRevision
        && (durationGrowth >= kRateGuardBypassDurationGrowthMs
            || voiceGrowth >= kRateGuardBypassVoiceGrowthMs);
}

double SpeechToTextEngine::segmentVoiceRatio(const SpeechSegment &segment) const
{
    if (segment.durationMs <= 0 || segment.voiceMs <= 0)
    {
        return 0.0;
    }

    return qBound(0.0,
                  static_cast<double>(segment.voiceMs) / static_cast<double>(segment.durationMs),
                  1.0);
}

SpeechToTextEngine::SttWindowClass SpeechToTextEngine::classifyRequest(const SttRequest &request,
                                                                        const ChainEnqueueState *state) const
{
    if (!request.segment.interim)
    {
        return request.segment.finalizationWindow
            ? SttWindowClass::FinalChainClose
            : SttWindowClass::FinalCandidate;
    }

    if (state != nullptr && request.segment.segmentRevision <= state->lastEnqueuedRevision)
    {
        return SttWindowClass::Duplicate;
    }

    const double voiceRatio = segmentVoiceRatio(request.segment);
    const bool enoughAbsoluteVoice = request.segment.voiceMs >= kUsefulInterimVoiceMs;
    const bool enoughRatio = voiceRatio >= kMinimumInterimVoiceRatio;
    const bool enoughLevel = request.segment.rms >= kUsefulInterimRms || request.segment.peak >= kUsefulInterimPeak;
    if (request.segment.voiceMs < kMinimumInterimVoiceMs)
    {
        return SttWindowClass::InterimWeak;
    }
    if (!enoughRatio && !enoughLevel)
    {
        return SttWindowClass::InterimWeak;
    }
    if (state != nullptr && request.segment.segmentRevision > state->lastEnqueuedRevision)
    {
        const qint64 durationGrowth = qMax<qint64>(0, request.segment.durationMs - state->lastDurationMs);
        const int voiceGrowth = qMax(0, request.segment.voiceMs - state->lastVoiceMs);
        const bool continuityRescue = request.segment.voiceMs >= kContinuityRescueVoiceMs
            && enoughLevel
            && (durationGrowth >= (kRateGuardBypassDurationGrowthMs / 3)
                || voiceGrowth >= (kRateGuardBypassVoiceGrowthMs / 3));
        if (durationGrowth < (kRateGuardBypassDurationGrowthMs / 2)
            && voiceGrowth < (kRateGuardBypassVoiceGrowthMs / 2)
            && !enoughAbsoluteVoice
            && !continuityRescue)
        {
            return SttWindowClass::InterimWeak;
        }
    }

    return SttWindowClass::InterimUseful;
}

QString SpeechToTextEngine::classificationLabel(const SttWindowClass windowClass) const
{
    switch (windowClass)
    {
    case SttWindowClass::InterimWeak:
        return QStringLiteral("interim_weak");
    case SttWindowClass::InterimUseful:
        return QStringLiteral("interim_useful");
    case SttWindowClass::FinalCandidate:
        return QStringLiteral("final_candidate");
    case SttWindowClass::FinalChainClose:
        return QStringLiteral("final_chain_close");
    case SttWindowClass::Stale:
        return QStringLiteral("stale");
    case SttWindowClass::Duplicate:
        return QStringLiteral("duplicate");
    }

    return QStringLiteral("unknown");
}

bool SpeechToTextEngine::isFinalWorthy(const SttWindowClass windowClass) const
{
    return windowClass == SttWindowClass::FinalCandidate
        || windowClass == SttWindowClass::FinalChainClose;
}

bool SpeechToTextEngine::shouldDropWeakInterimRequest(const SttRequest &request,
                                                      const ChainEnqueueState *state,
                                                      QString *reason) const
{
    if (!request.segment.interim)
    {
        return false;
    }

    if (classifyRequest(request, state) != SttWindowClass::InterimWeak)
    {
        if (reason != nullptr)
        {
            *reason = QStringLiteral("usable_interim");
        }
        return false;
    }

    const double voiceRatio = segmentVoiceRatio(request.segment);
    if (request.segment.voiceMs < kMinimumInterimVoiceMs)
    {
        if (reason != nullptr)
        {
            *reason = QStringLiteral("voice_ms_below_minimum");
        }
        return true;
    }

    if (voiceRatio < kMinimumInterimVoiceRatio)
    {
        if (reason != nullptr)
        {
            *reason = QStringLiteral("voice_ratio_below_minimum");
        }
        return true;
    }

    if (state != nullptr && request.segment.segmentRevision > state->lastEnqueuedRevision)
    {
        const qint64 durationGrowth = qMax<qint64>(0, request.segment.durationMs - state->lastDurationMs);
        const int voiceGrowth = qMax(0, request.segment.voiceMs - state->lastVoiceMs);
        if (durationGrowth < kRateGuardBypassDurationGrowthMs
            && voiceGrowth < kRateGuardBypassVoiceGrowthMs)
        {
            if (reason != nullptr)
            {
                *reason = QStringLiteral("growth_below_minimum");
            }
            return true;
        }
    }

    if (reason != nullptr)
    {
        *reason = QStringLiteral("usable_interim");
    }
    return false;
}

void SpeechToTextEngine::rememberAllowedEnqueue(const QString &chainKey, const SttRequest &request)
{
    ChainEnqueueState &state = m_chainEnqueueStates[chainKey];
    state.lastEnqueuedAtMs = request.enqueuedAtMs > 0 ? request.enqueuedAtMs : currentWallClockMs();
    state.lastEnqueuedRevision = request.segment.segmentRevision;
    state.lastDurationMs = request.segment.durationMs;
    state.lastVoiceMs = request.segment.voiceMs;
}

void SpeechToTextEngine::pruneRateGuardState(const qint64 nowMs)
{
    for (auto it = m_chainEnqueueStates.begin(); it != m_chainEnqueueStates.end();)
    {
        if (it->lastEnqueuedAtMs <= 0 || (nowMs - it->lastEnqueuedAtMs) > kPerChainGuardStateRetentionMs)
        {
            it = m_chainEnqueueStates.erase(it);
        }
        else
        {
            ++it;
        }
    }
}

qint64 SpeechToTextEngine::queuedBufferedAudioMs() const
{
    qint64 totalMs = 0;
    if (m_busy)
    {
        totalMs += qMax<qint64>(0, m_activeRequest.segment.durationMs);
    }
    for (const SttRequest &queued : m_queue)
    {
        totalMs += qMax<qint64>(0, queued.segment.durationMs);
    }
    return totalMs;
}

bool SpeechToTextEngine::shouldRunRescue(const SttResult &result, const SttRequest &request) const
{
    if (request.rescueAttempt)
    {
        return false;
    }
    if (request.segment.voiceFocusedWavData.isEmpty() && request.segment.voiceFocusedLightWavData.isEmpty())
    {
        return false;
    }

    const SourceTranscriptQualityDecision decision =
        SourceTranscriptQualityGate::evaluate(result.text, result, request.languageHint);
    const bool highNoise = result.audioAnalysis.noiseRisk == NoiseRisk::High;
    const bool tooShort = result.text.trimmed().size() <= 4
        && result.audioAnalysis.speechPresenceScore >= 0.50
        && result.windowEndMs > result.windowStartMs
        && (result.windowEndMs - result.windowStartMs) >= 800;
    return highNoise || tooShort || decision.needsRescue;
}

SttRequest SpeechToTextEngine::buildRescueRequest(const SttResult &result, const SttRequest &request) const
{
    SttRequest rescue = request;
    rescue.requestId = QStringLiteral("%1:rescue").arg(request.requestId);
    rescue.parentRequestId = result.requestId;
    rescue.rescueAttempt = true;
    rescue.sttCandidateCount = 2;
    rescue.startedAtMs = 0;
    rescue.enqueuedAtMs = request.enqueuedAtMs;
    rescue.audioProcessingMode = request.audioProcessingMode == AudioProcessingMode::Raw
        ? AudioProcessingMode::VoiceFocused
        : AudioProcessingMode::VoiceFocusedLight;
    if (rescue.audioProcessingMode == AudioProcessingMode::VoiceFocused
        && rescue.segment.voiceFocusedWavData.isEmpty()
        && !rescue.segment.voiceFocusedLightWavData.isEmpty())
    {
        rescue.audioProcessingMode = AudioProcessingMode::VoiceFocusedLight;
    }
    if (rescue.audioProcessingMode == AudioProcessingMode::VoiceFocusedLight
        && rescue.segment.voiceFocusedLightWavData.isEmpty())
    {
        return {};
    }
    if (rescue.audioProcessingMode == AudioProcessingMode::VoiceFocused
        && rescue.segment.voiceFocusedWavData.isEmpty())
    {
        return {};
    }

    const SourceTranscriptQualityDecision decision =
        SourceTranscriptQualityGate::evaluate(result.text, result, request.languageHint);
    rescue.sourceQualityReasons = decision.reasons;
    rescue.sourceConfidence = decision.confidence;
    rescue.sttCandidateSelectionReason = QStringLiteral("rescue_requested");
    return rescue;
}

int SpeechToTextEngine::transcriptQualityScore(const SttResult &result, const QString &languageHint) const
{
    int score = result.success ? 100 : 0;
    const SourceTranscriptQualityDecision decision =
        SourceTranscriptQualityGate::evaluate(result.text, result, languageHint);
    if (decision.confidence == SourceConfidence::Medium)
    {
        score -= 16;
    }
    else if (decision.confidence == SourceConfidence::Low)
    {
        score -= 38;
    }
    else if (decision.confidence == SourceConfidence::Corrupted)
    {
        score -= 70;
    }
    if (decision.needsRescue)
    {
        score -= 16;
    }
    if (result.text.trimmed().isEmpty())
    {
        score -= 60;
    }
    if (result.audioAnalysis.speechPresenceScore >= 0.55 && result.text.trimmed().size() <= 4)
    {
        score -= 25;
    }
    score += qMin(18, qMax(0, result.text.trimmed().size() / 12));
    return score;
}

SttResult SpeechToTextEngine::selectBestTranscriptCandidate(const SttResult &first, const SttResult &rescue) const
{
    const QString languageHint = m_activeRequest.languageHint;
    const int firstScore = transcriptQualityScore(first, languageHint);
    const int rescueScore = transcriptQualityScore(rescue, languageHint);
    SttResult selected = rescueScore > firstScore ? rescue : first;
    const SourceTranscriptQualityDecision selectedDecision =
        SourceTranscriptQualityGate::evaluate(selected.text, selected, languageHint);
    selected.sttCandidateCount = 2;
    selected.sttCandidateSelectionReason = rescueScore > firstScore
        ? QStringLiteral("rescue_selected_score_%1_vs_%2").arg(rescueScore).arg(firstScore)
        : QStringLiteral("first_pass_selected_score_%1_vs_%2").arg(firstScore).arg(rescueScore);
    selected.sourceConfidence = selectedDecision.confidence;
    selected.sourceQualityReasons = selectedDecision.reasons;
    return selected;
}

void SpeechToTextEngine::processNext()
{
    if (m_busy)
    {
        return;
    }

    if (m_queue.isEmpty())
    {
        emit stateChanged(ServiceState::Idle, QStringLiteral("Speech-to-text idle"));
        return;
    }

    m_busy = true;
    m_activeRequest = m_queue.dequeue();
    m_activeRequest.startedAtMs = currentWallClockMs();
    emit stateChanged(ServiceState::Running, QStringLiteral("Transcribing speech segment"));
    const qint64 queueWaitMs = (m_activeRequest.enqueuedAtMs > 0
                                && m_activeRequest.startedAtMs >= m_activeRequest.enqueuedAtMs)
        ? (m_activeRequest.startedAtMs - m_activeRequest.enqueuedAtMs)
        : -1;
    const qint64 openToStartMs = (m_activeRequest.segment.openedAtMs > 0
                                  && m_activeRequest.startedAtMs >= m_activeRequest.segment.openedAtMs)
        ? (m_activeRequest.startedAtMs - m_activeRequest.segment.openedAtMs)
        : -1;
    logInfo(kLatencyCategory,
             QStringLiteral("STT_START chain=%1 rev=%2 seq=%3 final=%4 rolling=%5 model='%6' queue_wait_ms=%7 open_to_start_ms=%8 queued=%9 inflight=%10")
                  .arg(m_activeRequest.segment.logicalSegmentId)
                  .arg(m_activeRequest.segment.segmentRevision)
                  .arg(m_activeRequest.segment.windowSequenceId)
                  .arg(m_activeRequest.segment.interim ? 0 : 1)
                  .arg(m_activeRequest.segment.rollingWindow ? 1 : 0)
                  .arg(m_activeRequest.model)
                  .arg(queueWaitMs)
                  .arg(openToStartMs)
                  .arg(m_queue.size())
                  .arg(1));
    if (m_activeRequest.segment.rollingWindow)
    {
        logInfo(kLatencyCategory,
                QStringLiteral("[ROLLING_STT_REQUEST_STARTED] speech_epoch_id=%1 window_sequence_id=%2 queued_age_ms=%3")
                    .arg(m_activeRequest.segment.logicalSegmentId,
                         QString::number(m_activeRequest.segment.windowSequenceId),
                         QString::number(queueWaitMs)));
    }
    PipelineDiagnostics::logEvent(QStringLiteral("stt_start"),
                                  {
                                      {QStringLiteral("sequence_id"), QString::number(m_activeRequest.segment.windowSequenceId)},
                                      {QStringLiteral("parent_sequence_id"), QString::number(m_activeRequest.segment.previousWindowSequenceId)},
                                      {QStringLiteral("duration_ms"), static_cast<int>(queueWaitMs)},
                                      {QStringLiteral("audio_ms"), static_cast<int>(m_activeRequest.segment.durationMs)},
                                      {QStringLiteral("queue_depth"), m_queue.size()},
                                      {QStringLiteral("reason"), m_activeRequest.segment.finalizationWindow ? QStringLiteral("finalization") : QStringLiteral("rolling")}
                                  });
    PipelineDiagnostics::logEvent(QStringLiteral("TranscriptionRequestStarted"),
                                  {
                                      {QStringLiteral("stage"), QStringLiteral("TranscriptionRequestStarted")},
                                      {QStringLiteral("segmentSeq"), QString::number(m_activeRequest.segment.windowSequenceId)},
                                      {QStringLiteral("timestamp"), QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs)},
                                      {QStringLiteral("durationMs"), static_cast<int>(queueWaitMs)},
                                      {QStringLiteral("inputBytes"), m_activeRequest.segment.wavData.size()},
                                      {QStringLiteral("outputBytes"), 0},
                                      {QStringLiteral("success"), true},
                                      {QStringLiteral("reason"), m_activeRequest.segment.finalizationWindow ? QStringLiteral("finalization") : QStringLiteral("rolling")}
                                  });
    logDebug(kLatencyCategory,
             QStringLiteral("STT_REQUEST_START chain=%1 rev=%2 seq=%3 final=%4 rolling=%5 wav_bytes=%6")
                 .arg(m_activeRequest.segment.logicalSegmentId)
                 .arg(m_activeRequest.segment.segmentRevision)
                 .arg(m_activeRequest.segment.windowSequenceId)
                 .arg(m_activeRequest.segment.interim ? 0 : 1)
                 .arg(m_activeRequest.segment.rollingWindow ? 1 : 0)
                 .arg(m_activeRequest.segment.wavData.size()));

    const SttRequest requestToRun = m_activeRequest;
    QTimer::singleShot(0, m_provider, [this, requestToRun]() {
        if (!m_busy || m_activeRequest.requestId != requestToRun.requestId)
        {
            return;
        }

        m_provider->transcribe(requestToRun);
    });
}

