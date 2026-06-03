#include "core/app_controller.h"

#include <QMetaObject>
#include <QThread>

#include "audio/speech_segmenter.h"
#include "audio/wasapi_loopback_capture.h"
#include "core/logging.h"
#include "core/pipeline_diagnostics.h"
#include "stt/speech_to_text_engine.h"
#if LIVEGAME_EXPERIMENTAL_REALTIME_STT
#include "stt/realtime_transcription_client.h"
#endif
#include "streaming/LiveStreamingEngine.hpp"
#include "streaming/StreamingE2EMetrics.hpp"
#include "translation/openai_arabic_refiner.h"
#include "translation/openai_translator.h"
#include "ui/overlay_window.h"
#include "visual/openai_vision_text_extractor.h"
#include "visual/visual_capture_service.h"
void AppController::initializeWorkers()
{
    m_generalAudioCapture = new WasapiLoopbackCapture;
    m_generalAudioCapture->setGeneralModeFrontendEnabled(true);
    m_segmenter = new SpeechSegmenter;
    m_sttEngine = new SpeechToTextEngine;
#if LIVEGAME_EXPERIMENTAL_REALTIME_STT
    m_realtimeSttClient = new RealtimeTranscriptionClient;
#endif
    m_liveStreamingEngine = new LiveStreamingEngine;
    m_translator = new OpenAiTranslator;
    m_arabicRefiner = new OpenAiArabicRefiner;
    m_visualCaptureService = new VisualCaptureService(this);
    m_visualTextExtractor = new OpenAiVisionTextExtractor(this);

    m_generalAudioCapture->moveToThread(&m_audioThread);
    m_segmenter->moveToThread(&m_audioThread);
    m_sttEngine->moveToThread(&m_sttThread);
#if LIVEGAME_EXPERIMENTAL_REALTIME_STT
    m_realtimeSttClient->moveToThread(&m_sttThread);
#endif
    m_liveStreamingEngine->moveToThread(&m_sttThread);
    m_translator->moveToThread(&m_translationThread);
    m_arabicRefiner->moveToThread(&m_refinementThread);

    connect(&m_audioThread, &QThread::finished, m_generalAudioCapture, &QObject::deleteLater);
    connect(&m_audioThread, &QThread::finished, m_segmenter, &QObject::deleteLater);
    connect(&m_sttThread, &QThread::finished, m_sttEngine, &QObject::deleteLater);
#if LIVEGAME_EXPERIMENTAL_REALTIME_STT
    connect(&m_sttThread, &QThread::finished, m_realtimeSttClient, &QObject::deleteLater);
#endif
    connect(&m_sttThread, &QThread::finished, m_liveStreamingEngine, &QObject::deleteLater);
    connect(&m_translationThread, &QThread::finished, m_translator, &QObject::deleteLater);
    connect(&m_refinementThread, &QThread::finished, m_arabicRefiner, &QObject::deleteLater);

    connect(m_generalAudioCapture, &WasapiLoopbackCapture::audioDeviceChanged, m_segmenter, &SpeechSegmenter::setCurrentDeviceName);
    connect(m_generalAudioCapture, &WasapiLoopbackCapture::audioDeviceChanged, this, &AppController::onAudioDeviceChanged);
    connect(m_generalAudioCapture, &WasapiLoopbackCapture::statusChanged, this, &AppController::onAudioStatusChanged);
    connect(m_generalAudioCapture, &WasapiLoopbackCapture::errorOccurred, this, &AppController::onAudioError);

    connect(this, &AppController::segmenterSettingsChanged, m_segmenter, &SpeechSegmenter::applySettings);
    connect(this,
            &AppController::gameModeOnsetBackfillChanged,
            m_segmenter,
            &SpeechSegmenter::setExtendedOnsetBackfillEnabled);
    connect(this, &AppController::segmenterResetRequested, m_segmenter, &SpeechSegmenter::resetForSession);
    connect(m_segmenter, &SpeechSegmenter::audioActivityChanged, this, &AppController::onAudioActivityChanged);
    connect(m_segmenter,
            &SpeechSegmenter::segmentReady,
            this,
            &AppController::onSpeechSegmentReady,
            Qt::QueuedConnection);

    connect(this, &AppController::speechApiKeyChanged, m_sttEngine, &SpeechToTextEngine::setApiKey);
    connect(this, &AppController::transcriptionRequested, m_sttEngine, &SpeechToTextEngine::enqueueRequest);
    connect(m_sttEngine, &SpeechToTextEngine::stateChanged, this, &AppController::onSttStateChanged);
    connect(m_sttEngine,
            &SpeechToTextEngine::transcriptionReady,
            this,
            &AppController::onTranscriptionReady,
            Qt::QueuedConnection);
    connect(m_sttEngine, &SpeechToTextEngine::requestDropped, this, &AppController::onSttRequestDropped);

#if LIVEGAME_EXPERIMENTAL_REALTIME_STT
    connect(m_realtimeSttClient, &RealtimeTranscriptionClient::stateChanged, this, &AppController::onSttStateChanged);
    connect(m_realtimeSttClient,
            &RealtimeTranscriptionClient::transcriptionReady,
            this,
            &AppController::onRealtimeTranscriptionReady,
            Qt::QueuedConnection);
    connect(m_realtimeSttClient,
            &RealtimeTranscriptionClient::sessionFailed,
            this,
            &AppController::onRealtimeSessionFailed,
            Qt::QueuedConnection);
#endif

    connect(m_liveStreamingEngine, &LiveStreamingEngine::errorOccurred, this, [this](const StreamingErrorCode, const QString &message) {
        logWarning(QStringLiteral("Streaming"),
                   QStringLiteral("Streaming pipeline error: %1").arg(message.left(180)));
    });
    connect(m_liveStreamingEngine, &LiveStreamingEngine::diagnosticsChanged, this, [this](const StreamingDiagnostics &diagnostics) {
        PipelineDiagnostics::logEvent(QStringLiteral("streaming_diagnostics"),
                                      {
                                          {QStringLiteral("frames_accepted"), QString::number(diagnostics.framesAccepted)},
                                          {QStringLiteral("frames_sent"), QString::number(diagnostics.framesSent)},
                                          {QStringLiteral("messages_sent"), QString::number(diagnostics.messagesSent)},
                                          {QStringLiteral("messages_received"), QString::number(diagnostics.messagesReceived)},
                                          {QStringLiteral("bytes_sent"), QString::number(diagnostics.bytesSent)},
                                          {QStringLiteral("bytes_received"), QString::number(diagnostics.bytesReceived)},
                                          {QStringLiteral("last_error"), diagnostics.lastError.left(120)}
                                      });
    });
    connect(m_liveStreamingEngine, &LiveStreamingEngine::transcriptUpdated, this, [](const StreamingTranscriptEvent &event) {
        PipelineDiagnostics::logEvent(QStringLiteral("streaming_transcript_event"),
                                      {
                                          {QStringLiteral("provider"), event.provider},
                                          {QStringLiteral("item_id"), event.itemId.left(80)},
                                          {QStringLiteral("is_delta"), event.isDelta ? QStringLiteral("true") : QStringLiteral("false")},
                                          {QStringLiteral("is_final"), event.isFinal ? QStringLiteral("true") : QStringLiteral("false")},
                                          {QStringLiteral("content_index"), QString::number(event.contentIndex)},
                                          {QStringLiteral("text_chars"), QString::number(event.text.size())},
                                          {QStringLiteral("delta_chars"), QString::number(event.delta.size())}
                                      });
    });
    connect(m_liveStreamingEngine, &LiveStreamingEngine::streamingSttFinalized, this, [](const StreamingTranscriptEvent &event) {
        PipelineDiagnostics::logEvent(QStringLiteral("streaming_stt_finalized"),
                                      {
                                          {QStringLiteral("provider"), event.provider},
                                          {QStringLiteral("item_id"), event.itemId.left(80)},
                                          {QStringLiteral("text_chars"), QString::number(event.text.size())},
                                          {QStringLiteral("source_sequence_start"), QString::number(event.sourceSequenceStart)},
                                          {QStringLiteral("source_sequence_end"), QString::number(event.sourceSequenceEnd)}
                                      });
    });
    connect(m_liveStreamingEngine, &LiveStreamingEngine::arabicPreviewUpdated, this, [](const StreamingArabicTranslationEvent &event) {
        PipelineDiagnostics::logEvent(QStringLiteral("streaming_arabic_preview"),
                                      {
                                          {QStringLiteral("item_id"), event.sourceItemId.left(80)},
                                          {QStringLiteral("source_revision"), QString::number(event.sourceRevision)},
                                          {QStringLiteral("source_chars"), QString::number(event.stableSourceText.size())},
                                          {QStringLiteral("arabic_chars"), QString::number(event.arabicText.size())},
                                          {QStringLiteral("latency_ms"), QString::number(qMax<qint64>(0, event.translationCompletedMs - event.translationStartedMs))}
                                      });
    });
    connect(m_liveStreamingEngine, &LiveStreamingEngine::arabicTranslationFinalized, this, [](const StreamingArabicTranslationEvent &event) {
        PipelineDiagnostics::logEvent(QStringLiteral("streaming_arabic_final"),
                                      {
                                          {QStringLiteral("item_id"), event.sourceItemId.left(80)},
                                          {QStringLiteral("source_revision"), QString::number(event.sourceRevision)},
                                          {QStringLiteral("source_chars"), QString::number(event.sourceText.size())},
                                          {QStringLiteral("arabic_chars"), QString::number(event.arabicText.size())},
                                          {QStringLiteral("latency_ms"), QString::number(qMax<qint64>(0, event.translationCompletedMs - event.translationStartedMs))}
                                      });
    });
    connect(m_liveStreamingEngine,
            &LiveStreamingEngine::streamingTranscriptAuthorityDiagnosticsChanged,
            this,
            [](const StreamingTranscriptAuthorityDiagnostics &diagnostics) {
                PipelineDiagnostics::logEvent(QStringLiteral("streaming_transcript_authority_diagnostics"),
                                              {
                                                  {QStringLiteral("observed_deltas"), QString::number(diagnostics.observedDeltas)},
                                                  {QStringLiteral("stable_prefix_promotions"), QString::number(diagnostics.stablePrefixPromotions)},
                                                  {QStringLiteral("final_reconciliations"), QString::number(diagnostics.finalReconciliations)},
                                                  {QStringLiteral("final_suffix_promotions"), QString::number(diagnostics.finalSuffixPromotions)},
                                                  {QStringLiteral("correction_events"), QString::number(diagnostics.correctionEvents)},
                                                  {QStringLiteral("empty_suppressed"), QString::number(diagnostics.emptySuppressedEvents)},
                                                  {QStringLiteral("suspected_truncations"), QString::number(diagnostics.suspectedTruncations)}
                                              });
            });
    connect(m_liveStreamingEngine,
            &LiveStreamingEngine::streamingTranslationDiagnosticsChanged,
            this,
            [](const StreamingTranslationDiagnostics &diagnostics) {
                PipelineDiagnostics::logEvent(QStringLiteral("streaming_translation_diagnostics"),
                                              {
                                                  {QStringLiteral("transcript_events"), QString::number(diagnostics.transcriptEventsReceived)},
                                                  {QStringLiteral("preview_started"), QString::number(diagnostics.previewRequestsStarted)},
                                                  {QStringLiteral("final_started"), QString::number(diagnostics.finalRequestsStarted)},
                                                  {QStringLiteral("stale_dropped"), QString::number(diagnostics.staleRequestsDropped)},
                                                  {QStringLiteral("failed"), QString::number(diagnostics.failedRequests)},
                                                  {QStringLiteral("completed_preview"), QString::number(diagnostics.completedPreviewTranslations)},
                                                  {QStringLiteral("completed_final"), QString::number(diagnostics.completedFinalTranslations)},
                                                  {QStringLiteral("last_error"), diagnostics.lastError.left(120)}
                                              });
            });
    connect(m_liveStreamingEngine, &LiveStreamingEngine::streamingOverlayLineReady, this, [this](const StreamingOverlayLine &line) {
        if (!streamingPipelineActive())
        {
            logWarning(QStringLiteral("Streaming"),
                       QStringLiteral("LIVEGAME_STREAMING_OVERLAY_DISABLED reason=pipeline_not_streaming"));
            return;
        }
        const qint64 latencyMs = line.overlayPublishedMs >= line.translationCompletedMs
            ? line.overlayPublishedMs - line.translationCompletedMs
            : 0;
        logInfo(QStringLiteral("Streaming"),
                QStringLiteral("LIVEGAME_STREAMING_OVERLAY_LINE_READY itemId=%1 final=%2 chars=%3 latencyMs=%4")
                    .arg(line.sourceItemId.left(80),
                         line.isFinal ? QStringLiteral("true") : QStringLiteral("false"),
                         QString::number(line.arabicText.size()),
                         QString::number(latencyMs)));
        if (m_overlayWindow == nullptr)
        {
            logWarning(QStringLiteral("Streaming"),
                       QStringLiteral("LIVEGAME_STREAMING_OVERLAY_DISABLED reason=missing_overlay_window"));
            StreamingE2EMetrics::instance().recordFailedOverlayEvent();
            return;
        }
        if (!routeStreamingOverlayLine(line))
        {
            logWarning(QStringLiteral("Streaming"),
                       QStringLiteral("LIVEGAME_STREAMING_OVERLAY_DISABLED reason=overlay_route_failed"));
            StreamingE2EMetrics::instance().recordFailedOverlayEvent();
            return;
        }
        StreamingE2EMetrics::instance().recordOverlayPublished(line);
        logInfo(QStringLiteral("Streaming"),
                QStringLiteral("LIVEGAME_E2E_OVERLAY_WINDOW_COUNT count=1"));
        logInfo(QStringLiteral("Streaming"),
                QStringLiteral("LIVEGAME_E2E_OVERLAY_FLAGS clickThrough=%1 topmost=%2 noFocus=%3")
                    .arg(m_overlayWindow->testAttribute(Qt::WA_TransparentForMouseEvents) ? QStringLiteral("true") : QStringLiteral("false"),
                         (m_overlayWindow->windowFlags() & Qt::WindowStaysOnTopHint) ? QStringLiteral("true") : QStringLiteral("false"),
                         (m_overlayWindow->windowFlags() & Qt::WindowDoesNotAcceptFocus) ? QStringLiteral("true") : QStringLiteral("false")));
        logInfo(QStringLiteral("Streaming"),
                QStringLiteral("LIVEGAME_STREAMING_OVERLAY_PUBLISHED itemId=%1 final=%2 chars=%3")
                    .arg(line.sourceItemId.left(80),
                         line.isFinal ? QStringLiteral("true") : QStringLiteral("false"),
                         QString::number(line.arabicText.size())));
    });
    connect(m_liveStreamingEngine,
            &LiveStreamingEngine::streamingOverlayDiagnosticsChanged,
            this,
            [](const StreamingOverlayDiagnostics &diagnostics) {
                PipelineDiagnostics::logEvent(QStringLiteral("streaming_overlay_diagnostics"),
                                              {
                                                  {QStringLiteral("preview_received"), QString::number(diagnostics.previewLinesReceived)},
                                                  {QStringLiteral("final_received"), QString::number(diagnostics.finalLinesReceived)},
                                                  {QStringLiteral("preview_published"), QString::number(diagnostics.previewLinesPublished)},
                                                  {QStringLiteral("final_published"), QString::number(diagnostics.finalLinesPublished)},
                                                  {QStringLiteral("stale_dropped"), QString::number(diagnostics.staleOverlayEventsDropped)},
                                                  {QStringLiteral("replace_count"), QString::number(diagnostics.overlayReplaceCount)},
                                                  {QStringLiteral("commit_count"), QString::number(diagnostics.overlayCommitCount)},
                                                  {QStringLiteral("last_error"), diagnostics.lastError.left(120)}
                                              });
            });

    connect(this, &AppController::translatorApiKeyChanged, m_translator, &OpenAiTranslator::setApiKey);
    connect(this, &AppController::translationRequested, m_translator, &OpenAiTranslator::enqueueRequest);
    connect(m_translator, &OpenAiTranslator::stateChanged, this, &AppController::onTranslationStateChanged);
    connect(m_translator, &OpenAiTranslator::translationReady, this, &AppController::onTranslationReady);
    connect(m_translator, &OpenAiTranslator::requestDropped, this, &AppController::onTranslationRequestDropped);

    connect(this, &AppController::refinementApiKeyChanged, m_arabicRefiner, &OpenAiArabicRefiner::setApiKey);
    connect(this, &AppController::arabicRefinementRequested, m_arabicRefiner, &OpenAiArabicRefiner::enqueueRequest);
    connect(m_arabicRefiner, &OpenAiArabicRefiner::refinementReady, this, &AppController::onArabicRefinementReady);
    connect(m_arabicRefiner, &OpenAiArabicRefiner::requestDropped, this, &AppController::onArabicRefinementRequestDropped);

    connect(m_visualCaptureService,
            &VisualCaptureService::frameReady,
            this,
            &AppController::onVisualFrameReady,
            Qt::QueuedConnection);
    connect(m_visualTextExtractor,
            &OpenAiVisionTextExtractor::extractionReady,
            this,
            &AppController::onVisualTextExtracted,
            Qt::QueuedConnection);

    m_audioThread.setObjectName(QStringLiteral("LiveGameAudioThread"));
    m_sttThread.setObjectName(QStringLiteral("LiveGameSttThread"));
    m_translationThread.setObjectName(QStringLiteral("LiveGameTranslationThread"));
    m_refinementThread.setObjectName(QStringLiteral("LiveGameArabicRefinementThread"));
    m_audioThread.start();
    m_sttThread.start();
    m_translationThread.start();
    m_refinementThread.start();
}

void AppController::shutdownWorkers()
{
    stopVisualTextCapture();
    if (m_visualTextExtractor != nullptr)
    {
        m_visualTextExtractor->abortAll();
    }
    stopAudioCapture();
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

    m_audioThread.quit();
    m_sttThread.quit();
    m_translationThread.quit();
    m_refinementThread.quit();
    if (!m_audioThread.wait(800))
    {
        logWarning(QStringLiteral("Controller"), QStringLiteral("Timed out waiting for audio worker thread to stop."));
    }
    if (!m_sttThread.wait(800))
    {
        logWarning(QStringLiteral("Controller"), QStringLiteral("Timed out waiting for STT worker thread to stop."));
    }
    if (!m_translationThread.wait(800))
    {
        logWarning(QStringLiteral("Controller"), QStringLiteral("Timed out waiting for translation worker thread to stop."));
    }
    if (!m_refinementThread.wait(800))
    {
        logWarning(QStringLiteral("Controller"), QStringLiteral("Timed out waiting for Arabic refinement worker thread to stop."));
    }
    logInfo(QStringLiteral("Controller"), QStringLiteral("APP_STOP_THREADS_JOINED"));
    logInfo(QStringLiteral("Controller"), QStringLiteral("APP_SHUTDOWN_COMPLETE source=app_controller_workers"));
}
