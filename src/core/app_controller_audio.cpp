#include "core/app_controller.h"

#include <QDateTime>
#include <QMetaObject>
#include <QMutexLocker>

#include "audio/speech_segmenter.h"
#include "audio/wasapi_loopback_capture.h"
#include "core/logging.h"
#include "core/pipeline_diagnostics.h"
#include "stt/speech_to_text_engine.h"
#include "streaming/LiveStreamingEngine.hpp"
#include "streaming/StreamingE2EMetrics.hpp"
#include "translation/openai_arabic_refiner.h"
#include "translation/openai_translator.h"

void AppController::onAudioStatusChanged(const ServiceState state, const QString &detail)
{
    m_sessionState->setAudioStatus(state, detail);
    if (state == ServiceState::Running)
    {
        m_audioOperational = true;
        m_sessionState->setRunning(true);
        m_sessionState->setAudioActive(true);
    }
    else if (state == ServiceState::Starting)
    {
        m_audioOperational = false;
        m_sessionState->setRunning(false);
        m_sessionState->setAudioActive(false);
        m_sessionState->setAudioActivity(AudioActivitySnapshot{});
    }
    else
    {
        m_audioOperational = false;
        m_sessionState->setRunning(false);
        m_sessionState->setAudioActive(false);
        m_sessionState->setAudioActivity(AudioActivitySnapshot{});
        if (state == ServiceState::Stopped)
        {
            m_startRequested = false;
            m_sessionState->setPipelineRequested(false);
        }
    }

    refreshRuntimeStatus();
}

void AppController::onAudioError(const QString &message)
{
    recordDiagnostic(DiagnosticEventKind::Fallback,
                     DiagnosticEventSeverity::Warning,
                     QStringLiteral("Audio capture issue: %1").arg(message.trimmed()));
    refreshRuntimeStatus();
    logError(QStringLiteral("Audio"), message);
}

void AppController::onAudioActivityChanged(const AudioActivitySnapshot &activity)
{
    AudioActivitySnapshot normalized = activity;
    if (!m_startRequested || !m_audioOperational || m_sessionState->audioState() != ServiceState::Running)
    {
        normalized = AudioActivitySnapshot{};
    }

    m_sessionState->setAudioActivity(normalized);
    logLivePipelineDiagnostics(QStringLiteral("audio_activity"), &normalized, nullptr, nullptr);
}

void AppController::onAudioDeviceChanged(const QString &deviceName)
{
    m_currentAudioDeviceName = deviceName;
    m_sessionState->setCurrentDeviceName(deviceName);
    refreshRuntimeStatus();
    logInfo(QStringLiteral("Audio"), QStringLiteral("Active audio source: %1").arg(deviceName));
}

void AppController::startAudioCaptureForSelectedMode()
{
    stopAudioCapture();

    const AudioInputMode selectedMode = m_settings.audioInputMode;
    PipelineMode selectedPipelineMode = m_settings.pipelineMode;
    if (selectedPipelineMode == PipelineMode::Streaming)
    {
        selectedPipelineMode = PipelineMode::StreamingTranscriptAuthority;
        m_settings.pipelineMode = selectedPipelineMode;
    }
    if (selectedPipelineMode == PipelineMode::StreamingTranscriptAuthority
        && !LiveStreamingEngine::streamingTransportAvailable())
    {
        logError(QStringLiteral("Streaming"),
                 QStringLiteral("LIVEGAME_STREAMING_AUTHORITY_UNAVAILABLE reason=transport_unavailable fallback=LegacyBatch"));
        selectedPipelineMode = PipelineMode::LegacyBatch;
        m_settings.pipelineMode = PipelineMode::LegacyBatch;
    }
    if (selectedPipelineMode == PipelineMode::StreamingTranscriptAuthority
        && m_settings.openAiApiKey.trimmed().isEmpty())
    {
        logError(QStringLiteral("Streaming"),
                 QStringLiteral("LIVEGAME_STREAMING_AUTHORITY_UNAVAILABLE reason=missing_openai_api_key fallback=LegacyBatch"));
        selectedPipelineMode = PipelineMode::LegacyBatch;
        m_settings.pipelineMode = PipelineMode::LegacyBatch;
    }
    emit gameModeOnsetBackfillChanged(false);
    logInfo(QStringLiteral("STT"),
            QStringLiteral("STT_MODE_SELECTED requested_mode=%1 backend=canonical_wasapi_loopback provider=%2 process_specific_capture=disabled")
                .arg(audioInputModeLabel(selectedMode),
                     selectedPipelineMode == PipelineMode::StreamingTranscriptAuthority ? QStringLiteral("streaming_authority") : QStringLiteral("batch")));
    logInfo(QStringLiteral("Audio"),
            QStringLiteral("[AUDIO_SOURCE_REGISTERED] source_id=general_desktop_loopback type=loopback sample_rate=0 channel_count=1 buffer_size=dynamic device_name='default render endpoint'"));
    logInfo(QStringLiteral("Audio"),
            QStringLiteral("CANONICAL_AUDIO_SOURCE_STARTED source=WASAPI_LOOPBACK"));
    PipelineDiagnostics::logEvent(QStringLiteral("AudioCaptureStarted"),
                                  {
                                      {QStringLiteral("stage"), QStringLiteral("AudioCaptureStarted")},
                                      {QStringLiteral("segmentSeq"), 0},
                                      {QStringLiteral("timestamp"), QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs)},
                                      {QStringLiteral("durationMs"), 0},
                                      {QStringLiteral("inputBytes"), 0},
                                      {QStringLiteral("outputBytes"), 0},
                                      {QStringLiteral("success"), true},
                                      {QStringLiteral("reason"), QStringLiteral("WASAPI_LOOPBACK")}
                                  });
    if (m_segmenter != nullptr)
    {
        QMetaObject::invokeMethod(m_segmenter,
                                  "setGeneralModeFrontendDiagnosticsEnabled",
                                  Qt::QueuedConnection,
                                  Q_ARG(bool, selectedPipelineMode == PipelineMode::LegacyBatch));
    }

    if (m_generalAudioCapture != nullptr && m_segmenter != nullptr)
    {
        disconnect(m_generalAudioCapture, &WasapiLoopbackCapture::audioChunkReady, m_segmenter, &SpeechSegmenter::processAudioChunk);
    }
    if (m_generalAudioCapture != nullptr && m_liveStreamingEngine != nullptr)
    {
        disconnect(m_generalAudioCapture, &WasapiLoopbackCapture::audioChunkReady, m_liveStreamingEngine, &LiveStreamingEngine::acceptAudioChunk);
    }

    if (selectedPipelineMode == PipelineMode::LegacyBatch)
    {
        if (m_liveStreamingEngine != nullptr)
        {
            QMetaObject::invokeMethod(m_liveStreamingEngine, "setEnabled", Qt::QueuedConnection, Q_ARG(bool, false));
        }
        if (m_generalAudioCapture != nullptr && m_segmenter != nullptr)
        {
            connect(m_generalAudioCapture,
                    &WasapiLoopbackCapture::audioChunkReady,
                    m_segmenter,
                    &SpeechSegmenter::processAudioChunk,
                    Qt::QueuedConnection);
            logInfo(QStringLiteral("STT"), QStringLiteral("STT_PROVIDER_ACTIVE provider=batch realtime_path=disabled pipeline_mode=LegacyBatch"));
        }
    }
    else
    {
        if (!LiveStreamingEngine::streamingTransportAvailable())
        {
            const QString reason =
                QStringLiteral("LIVEGAME_STREAMING_TRANSPORT_UNAVAILABLE reason=missing Qt6WebSockets for active Qt kit; Streaming failed closed and LegacyBatch was not silently activated");
            logError(QStringLiteral("Streaming"), reason);
            logInfo(QStringLiteral("Controller"), QStringLiteral("LIVEGAME_PIPELINE_MODE=Streaming"));
            logInfo(QStringLiteral("Controller"), QStringLiteral("LIVEGAME_ACTIVE_AUDIO_OWNER=none"));
            logInfo(QStringLiteral("Controller"), QStringLiteral("LIVEGAME_ACTIVE_STT_OWNER=none"));
            logInfo(QStringLiteral("Controller"), QStringLiteral("LIVEGAME_ACTIVE_TRANSLATION_OWNER=none"));
            logInfo(QStringLiteral("Controller"), QStringLiteral("LIVEGAME_ACTIVE_OVERLAY_OWNER=none"));
            if (m_liveStreamingEngine != nullptr)
            {
                QMetaObject::invokeMethod(m_liveStreamingEngine, "setEnabled", Qt::QueuedConnection, Q_ARG(bool, false));
            }
            m_sessionState->setAudioStatus(ServiceState::Stopped, QStringLiteral("Streaming transport unavailable"));
            m_sessionState->setSttStatus(ServiceState::Stopped, QStringLiteral("Streaming transport unavailable"));
            m_sessionState->setTranslationStatus(ServiceState::Stopped, QStringLiteral("Streaming failed closed: real WebSocket transport unavailable"));
            m_sessionState->setAudioActive(false);
            m_sessionState->setRunning(false);
            m_sessionState->setPipelineRequested(false);
            recordDiagnostic(DiagnosticEventKind::Session,
                             DiagnosticEventSeverity::Warning,
                             reason);
            refreshRuntimeStatus();
            return;
        }
        if (m_settings.openAiApiKey.trimmed().isEmpty())
        {
            const QString reason = QStringLiteral("Streaming mode requires the existing OpenAI API key setting.");
            logError(QStringLiteral("Streaming"), reason);
            logInfo(QStringLiteral("Controller"), QStringLiteral("LIVEGAME_PIPELINE_MODE=Streaming"));
            logInfo(QStringLiteral("Controller"), QStringLiteral("LIVEGAME_ACTIVE_AUDIO_OWNER=none"));
            logInfo(QStringLiteral("Controller"), QStringLiteral("LIVEGAME_ACTIVE_STT_OWNER=none"));
            logInfo(QStringLiteral("Controller"), QStringLiteral("LIVEGAME_ACTIVE_TRANSLATION_OWNER=none"));
            logInfo(QStringLiteral("Controller"), QStringLiteral("LIVEGAME_ACTIVE_OVERLAY_OWNER=none"));
            if (m_liveStreamingEngine != nullptr)
            {
                QMetaObject::invokeMethod(m_liveStreamingEngine, "setEnabled", Qt::QueuedConnection, Q_ARG(bool, false));
            }
            m_sessionState->setAudioStatus(ServiceState::Stopped, QStringLiteral("Streaming OpenAI API key missing"));
            m_sessionState->setSttStatus(ServiceState::Stopped, QStringLiteral("Streaming OpenAI API key missing"));
            m_sessionState->setTranslationStatus(ServiceState::Stopped, QStringLiteral("Streaming failed closed: OpenAI API key missing"));
            m_sessionState->setAudioActive(false);
            m_sessionState->setRunning(false);
            m_sessionState->setPipelineRequested(false);
            recordDiagnostic(DiagnosticEventKind::Session,
                             DiagnosticEventSeverity::Warning,
                             reason);
            refreshRuntimeStatus();
            return;
        }
        if (m_sttEngine != nullptr && m_sttThread.isRunning())
        {
            QMetaObject::invokeMethod(m_sttEngine, &SpeechToTextEngine::abortAll, Qt::QueuedConnection);
        }
        if (m_translator != nullptr && m_translationThread.isRunning())
        {
            QMetaObject::invokeMethod(m_translator, &OpenAiTranslator::abortAll, Qt::QueuedConnection);
        }
        if (m_arabicRefiner != nullptr && m_refinementThread.isRunning())
        {
            QMetaObject::invokeMethod(m_arabicRefiner, &OpenAiArabicRefiner::abortAll, Qt::QueuedConnection);
        }
        if (m_liveStreamingEngine != nullptr)
        {
            QMetaObject::invokeMethod(m_liveStreamingEngine, "setEnabled", Qt::QueuedConnection, Q_ARG(bool, true));
        }
        if (m_generalAudioCapture != nullptr && m_liveStreamingEngine != nullptr)
        {
            connect(m_generalAudioCapture,
                    &WasapiLoopbackCapture::audioChunkReady,
                    m_liveStreamingEngine,
                    &LiveStreamingEngine::acceptAudioChunk,
                    Qt::QueuedConnection);
            const bool overlayPublicationEnabled = m_overlayWindow != nullptr;
            logInfo(QStringLiteral("Streaming"),
                    QStringLiteral("STREAMING_PIPELINE_ACTIVE mode=replacement provider=openai_realtime_transcription backend=%1 translation_owner=StreamingArabicTranslationScheduler legacy_speech_segmenter_live_audio=disabled overlay_publication=%2 overlay_condition=OverlayWindow_available")
                        .arg(LiveStreamingEngine::streamingTransportBackendName(),
                             overlayPublicationEnabled ? QStringLiteral("enabled") : QStringLiteral("disabled")));
        }
        if (m_segmenter != nullptr)
        {
            QMetaObject::invokeMethod(m_segmenter, "resetForSession", Qt::QueuedConnection);
        }
    }
    logPipelineOwnership();

    logInfo(QStringLiteral("Audio"),
            QStringLiteral("[AUDIO_SOURCE_SUMMARY] total_sources=1 active_sources=1 primary_selected_source=general_desktop_loopback"));
    logInfo(QStringLiteral("Audio"),
            QStringLiteral("[AUDIO_MODE] requested_mode=%1 backend=canonical_wasapi_loopback detail=broad_desktop_loopback")
                .arg(audioInputModeLabel(selectedMode)));
    logInfo(QStringLiteral("Audio"),
            QStringLiteral("[AUDIO_BACKEND_SELECTED] selected_mode=%1 backend=general_desktop_loopback exclusive=1 process_specific_capture=disabled")
                .arg(audioInputModeLabel(selectedMode)));
    m_sessionState->setAudioStatus(ServiceState::Starting,
                                   QStringLiteral("Starting WASAPI loopback audio capture"));
    if (m_generalAudioCapture != nullptr)
    {
        QMetaObject::invokeMethod(m_generalAudioCapture, &WasapiLoopbackCapture::start, Qt::QueuedConnection);
    }
}

void AppController::stopAudioCapture()
{
    if (!m_audioThread.isRunning())
    {
        return;
    }

    if (m_generalAudioCapture != nullptr)
    {
        QMetaObject::invokeMethod(m_generalAudioCapture, &WasapiLoopbackCapture::stop, Qt::QueuedConnection);
    }
    if (m_generalAudioCapture != nullptr && m_segmenter != nullptr)
    {
        disconnect(m_generalAudioCapture, &WasapiLoopbackCapture::audioChunkReady, m_segmenter, &SpeechSegmenter::processAudioChunk);
    }
    if (m_generalAudioCapture != nullptr && m_liveStreamingEngine != nullptr)
    {
        disconnect(m_generalAudioCapture, &WasapiLoopbackCapture::audioChunkReady, m_liveStreamingEngine, &LiveStreamingEngine::acceptAudioChunk);
    }
    if (m_liveStreamingEngine != nullptr && m_sttThread.isRunning())
    {
        QMetaObject::invokeMethod(m_liveStreamingEngine, "setEnabled", Qt::QueuedConnection, Q_ARG(bool, false));
    }
}

bool AppController::legacyBatchPipelineActive() const
{
    QMutexLocker<QRecursiveMutex> locker(&m_controllerDispatchMutex);
    return m_settings.pipelineMode == PipelineMode::LegacyBatch;
}

bool AppController::streamingPipelineActive() const
{
    QMutexLocker<QRecursiveMutex> locker(&m_controllerDispatchMutex);
    return m_settings.pipelineMode == PipelineMode::StreamingTranscriptAuthority
        || m_settings.pipelineMode == PipelineMode::Streaming;
}

void AppController::logPipelineOwnership() const
{
    PipelineMode mode = PipelineMode::LegacyBatch;
    {
        QMutexLocker<QRecursiveMutex> locker(&m_controllerDispatchMutex);
        mode = m_settings.pipelineMode;
    }

    QStringList audioOwners;
    QStringList sttOwners;
    QStringList translationOwners;
    QStringList overlayOwners;
    if (mode == PipelineMode::Streaming || mode == PipelineMode::StreamingTranscriptAuthority)
    {
        audioOwners << QStringLiteral("LiveStreamingEngine");
        sttOwners << QStringLiteral("OpenAIRealtimeTranscriptionClient");
        translationOwners << QStringLiteral("StreamingTranscriptAuthority,StreamingArabicTranslationScheduler");
        overlayOwners << QStringLiteral("StreamingOverlaySubtitleModel");
    }
    else
    {
        audioOwners << QStringLiteral("SpeechSegmenter");
        sttOwners << QStringLiteral("SpeechToTextEngine");
        translationOwners << QStringLiteral("OpenAiTranslator");
        overlayOwners << QStringLiteral("DialogueDisplayCommitGate");
    }

    logInfo(QStringLiteral("Controller"), QStringLiteral("LIVEGAME_PIPELINE_MODE=%1").arg(pipelineModeLabel(mode)));
    logInfo(QStringLiteral("Controller"), QStringLiteral("PIPELINE_AUTHORITY mode=%1").arg(pipelineModeLabel(mode)));
    logInfo(QStringLiteral("Controller"), QStringLiteral("LIVEGAME_ACTIVE_AUDIO_OWNER=%1").arg(audioOwners.join(QLatin1Char(','))));
    logInfo(QStringLiteral("Controller"), QStringLiteral("LIVEGAME_ACTIVE_STT_OWNER=%1").arg(sttOwners.join(QLatin1Char(','))));
    logInfo(QStringLiteral("Controller"), QStringLiteral("LIVEGAME_ACTIVE_TRANSLATION_OWNER=%1").arg(translationOwners.join(QLatin1Char(','))));
    logInfo(QStringLiteral("Controller"), QStringLiteral("LIVEGAME_ACTIVE_OVERLAY_OWNER=%1").arg(overlayOwners.join(QLatin1Char(','))));

    if (audioOwners.size() > 1)
    {
        logDuplicatePipelineOwner(QStringLiteral("audio"), audioOwners);
    }
    if (sttOwners.size() > 1)
    {
        logDuplicatePipelineOwner(QStringLiteral("stt"), sttOwners);
    }
    if (translationOwners.size() > 1)
    {
        logDuplicatePipelineOwner(QStringLiteral("translation"), translationOwners);
    }
    if (overlayOwners.size() > 1)
    {
        logDuplicatePipelineOwner(QStringLiteral("overlay"), overlayOwners);
    }
}

void AppController::logDuplicatePipelineOwner(const QString &component, const QStringList &owners) const
{
    StreamingE2EMetrics::instance().recordDuplicateOwner(component, owners);
    logError(QStringLiteral("Controller"),
             QStringLiteral("LIVEGAME_PIPELINE_DUPLICATE_OWNER_ERROR component=%1 owners=%2")
                 .arg(component, owners.join(QLatin1Char(','))));
}
