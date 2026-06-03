#include "streaming/LiveStreamingEngine.hpp"

#include <QDateTime>
#include <QUuid>

#include "core/logging.h"
#include "streaming/StreamingE2EMetrics.hpp"

LiveStreamingEngine::LiveStreamingEngine(QObject *parent)
    : QObject(parent)
    , m_client(new OpenAIRealtimeTranscriptionClient(this))
    , m_transcriptAuthority(new StreamingTranscriptAuthority(this))
    , m_translationScheduler(new StreamingArabicTranslationScheduler(this))
    , m_overlayModel(new StreamingOverlaySubtitleModel(this))
{
    qRegisterMetaType<StreamingConnectionState>();
    qRegisterMetaType<StreamingErrorCode>();
    qRegisterMetaType<StreamingAudioFrame>();
    qRegisterMetaType<StreamingDiagnostics>();
    qRegisterMetaType<StreamingProviderError>();
    qRegisterMetaType<StreamingTranscriptEvent>();
    qRegisterMetaType<StreamingTranscriptState>();
    qRegisterMetaType<LiveTranscriptUnit>();
    qRegisterMetaType<StreamingSourceCommitKind>();
    qRegisterMetaType<StreamingSourceCommitEvent>();
    qRegisterMetaType<StreamingTranscriptAuthorityDiagnostics>();
    qRegisterMetaType<StreamingArabicTranslationEvent>();
    qRegisterMetaType<StreamingTranslationDiagnostics>();
    qRegisterMetaType<StreamingOverlayLine>();
    qRegisterMetaType<StreamingOverlayDiagnostics>();
    qRegisterMetaType<OpenAIRealtimeTranscriptionConfig>();
    qRegisterMetaType<StreamingTranslationConfig>();
    qRegisterMetaType<StreamingOverlayConfig>();

    connect(m_client, &OpenAIRealtimeTranscriptionClient::connected, this, &LiveStreamingEngine::connected);
    connect(m_client, &OpenAIRealtimeTranscriptionClient::disconnected, this, &LiveStreamingEngine::disconnected);
    connect(m_client, &OpenAIRealtimeTranscriptionClient::errorOccurred, this, &LiveStreamingEngine::onClientError);
    connect(m_client,
            &OpenAIRealtimeTranscriptionClient::providerErrorOccurred,
            this,
            &LiveStreamingEngine::providerErrorOccurred);
    connect(m_client,
            &OpenAIRealtimeTranscriptionClient::diagnosticsChanged,
            this,
            &LiveStreamingEngine::onTransportDiagnosticsChanged);
    connect(m_client,
            &OpenAIRealtimeTranscriptionClient::transcriptUpdated,
            this,
            &LiveStreamingEngine::onTranscriptUpdated);
    connect(m_client,
            &OpenAIRealtimeTranscriptionClient::streamingSttFinalized,
            this,
            &LiveStreamingEngine::onStreamingSttFinalized);

    connect(m_transcriptAuthority,
            &StreamingTranscriptAuthority::sourceCommitReady,
            m_translationScheduler,
            &StreamingArabicTranslationScheduler::onSourceCommit);
    connect(m_transcriptAuthority,
            &StreamingTranscriptAuthority::diagnosticsChanged,
            this,
            &LiveStreamingEngine::streamingTranscriptAuthorityDiagnosticsChanged);
    connect(m_translationScheduler,
            &StreamingArabicTranslationScheduler::arabicPreviewUpdated,
            this,
            &LiveStreamingEngine::arabicPreviewUpdated);
    connect(m_translationScheduler,
            &StreamingArabicTranslationScheduler::arabicPreviewUpdated,
            m_transcriptAuthority,
            &StreamingTranscriptAuthority::onArabicTranslationEvent);
    connect(m_translationScheduler,
            &StreamingArabicTranslationScheduler::arabicPreviewUpdated,
            m_overlayModel,
            &StreamingOverlaySubtitleModel::onArabicTranslationEvent);
    connect(m_translationScheduler,
            &StreamingArabicTranslationScheduler::arabicTranslationFinalized,
            this,
            &LiveStreamingEngine::arabicTranslationFinalized);
    connect(m_translationScheduler,
            &StreamingArabicTranslationScheduler::arabicTranslationFinalized,
            m_transcriptAuthority,
            &StreamingTranscriptAuthority::onArabicTranslationEvent);
    connect(m_translationScheduler,
            &StreamingArabicTranslationScheduler::arabicTranslationFinalized,
            m_overlayModel,
            &StreamingOverlaySubtitleModel::onArabicTranslationEvent);
    connect(m_translationScheduler,
            &StreamingArabicTranslationScheduler::streamingTranslationDiagnosticsChanged,
            this,
            &LiveStreamingEngine::streamingTranslationDiagnosticsChanged);
    connect(m_overlayModel,
            &StreamingOverlaySubtitleModel::streamingOverlayLineReady,
            this,
            &LiveStreamingEngine::streamingOverlayLineReady);
    connect(m_overlayModel,
            &StreamingOverlaySubtitleModel::streamingOverlayDiagnosticsChanged,
            this,
            &LiveStreamingEngine::streamingOverlayDiagnosticsChanged);
}

bool LiveStreamingEngine::streamingTransportAvailable()
{
    return OpenAIRealtimeTranscriptionClient::transportAvailable();
}

QString LiveStreamingEngine::streamingTransportBackendName()
{
    return OpenAIRealtimeTranscriptionClient::transportBackendName();
}

StreamingDiagnostics LiveStreamingEngine::diagnostics() const
{
    return m_diagnostics;
}

bool LiveStreamingEngine::enabled() const
{
    return m_enabled;
}

void LiveStreamingEngine::configure(const OpenAIRealtimeTranscriptionConfig &config)
{
    m_config = config;
    m_config.chunkMs = qBound(40, config.chunkMs, 200);
    m_normalizer.configure(24000, m_config.chunkMs);
    if (m_client != nullptr)
    {
        m_client->configure(m_config);
    }
}

void LiveStreamingEngine::configureTranslation(const StreamingTranslationConfig &config)
{
    m_translationConfig = config;
    if (!m_pipelineSessionId.isEmpty())
    {
        m_translationConfig.pipelineSessionId = m_pipelineSessionId;
    }
    if (m_translationScheduler != nullptr)
    {
        m_translationScheduler->configure(m_translationConfig);
    }
    if (m_transcriptAuthority != nullptr)
    {
        StablePrefixSettings settings;
        settings.minStableChars = m_translationConfig.minStableChars;
        settings.minStableWords = m_translationConfig.minStableWords;
        settings.stabilityRepeats = m_translationConfig.stabilityRepeats;
        settings.previewDebounceMs = m_translationConfig.previewDebounceMs;
        m_transcriptAuthority->configure(settings);
    }
}

void LiveStreamingEngine::configureOverlay(const StreamingOverlayConfig &config)
{
    m_overlayConfig = config;
    if (!m_pipelineSessionId.isEmpty())
    {
        m_overlayConfig.pipelineSessionId = m_pipelineSessionId;
    }
    if (m_overlayModel != nullptr)
    {
        m_overlayModel->configure(m_overlayConfig);
    }
}

void LiveStreamingEngine::setEnabled(const bool enabled)
{
    if (m_enabled == enabled)
    {
        return;
    }
    m_enabled = enabled;
    m_acceptingAudio = false;
    if (m_enabled)
    {
        if (!streamingTransportAvailable())
        {
            m_enabled = false;
            emit errorOccurred(StreamingErrorCode::ProviderUnavailable,
                               QStringLiteral("LIVEGAME_STREAMING_TRANSPORT_UNAVAILABLE reason=missing Qt6WebSockets for active Qt kit; Streaming failed closed"));
            emitDiagnostics();
            return;
        }
        m_pipelineSessionId = QUuid::createUuid().toString(QUuid::WithoutBraces);
        StreamingE2EMetrics::instance().reset();
        StreamingE2EMetrics::instance().beginSession(m_pipelineSessionId);
        m_translationConfig.pipelineSessionId = m_pipelineSessionId;
        m_translationConfig.pipelineMode = QStringLiteral("StreamingTranscriptAuthority");
        m_overlayConfig.pipelineSessionId = m_pipelineSessionId;
        m_overlayConfig.pipelineMode = QStringLiteral("StreamingTranscriptAuthority");
        if (m_transcriptAuthority != nullptr)
        {
            m_transcriptAuthority->reset();
        }
        if (m_translationScheduler != nullptr)
        {
            m_translationScheduler->configure(m_translationConfig);
            m_translationScheduler->setEnabled(m_translationConfig.enabled);
        }
        if (m_overlayModel != nullptr)
        {
            m_overlayModel->configure(m_overlayConfig);
            m_overlayModel->setEnabled(m_overlayConfig.enabled);
        }
        if (m_overlayConfig.enabled)
        {
            logInfo(QStringLiteral("Streaming"),
                    QStringLiteral("LIVEGAME_STREAMING_OVERLAY_ENABLED session=%1").arg(m_pipelineSessionId));
        }
        else
        {
            logInfo(QStringLiteral("Streaming"),
                    QStringLiteral("LIVEGAME_STREAMING_OVERLAY_DISABLED reason=configuration_disabled"));
        }
        if (m_client != nullptr)
        {
            m_client->configure(m_config);
            m_client->start();
        }
        m_acceptingAudio = true;
    }
    else
    {
        m_normalizer.reset();
        m_pipelineSessionId.clear();
        if (m_translationScheduler != nullptr)
        {
            m_translationScheduler->setEnabled(false);
        }
        if (m_transcriptAuthority != nullptr)
        {
            m_transcriptAuthority->reset();
        }
        if (m_overlayModel != nullptr)
        {
            m_overlayModel->setEnabled(false);
        }
        logInfo(QStringLiteral("Streaming"),
                QStringLiteral("LIVEGAME_STREAMING_OVERLAY_DISABLED reason=engine_disabled"));
        if (m_client != nullptr)
        {
            m_client->stop();
        }
    }
    emitDiagnostics();
}

void LiveStreamingEngine::acceptAudioChunk(const AudioChunk &chunk)
{
    if (!m_enabled || !m_acceptingAudio)
    {
        return;
    }

    const qint64 startedAtMs = QDateTime::currentMSecsSinceEpoch();
    QVector<StreamingAudioFrame> frames = m_normalizer.appendCapturedFrame(chunk);
    if (frames.isEmpty())
    {
        return;
    }

    m_diagnostics.framesAccepted += static_cast<quint64>(frames.size());
    if (m_client != nullptr)
    {
        for (StreamingAudioFrame &frame : frames)
        {
            frame.pipelineSessionId = m_pipelineSessionId;
            frame.streamingUtteranceId = QStringLiteral("pending-%1").arg(frame.sourceSequence);
            frame.traceId = QStringLiteral("%1:%2").arg(m_pipelineSessionId, QString::number(frame.sourceSequence));
            StreamingE2EMetrics::instance().recordAudioCaptured(frame);
            m_client->sendAudioFrame(frame);
        }
    }
    emit latencySample(QStringLiteral("streaming_normalize"),
                       qMax<qint64>(0, QDateTime::currentMSecsSinceEpoch() - startedAtMs));
    emitDiagnostics();
}

void LiveStreamingEngine::connectTransport(const QUrl &url)
{
    Q_UNUSED(url);
    emit errorOccurred(StreamingErrorCode::InvalidState,
                       QStringLiteral("Direct transport control is disabled; configure and enable LiveStreamingEngine instead."));
}

void LiveStreamingEngine::disconnectTransport()
{
    if (m_client != nullptr)
    {
        m_client->stop();
    }
}

void LiveStreamingEngine::onTransportDiagnosticsChanged(const StreamingDiagnostics &diagnostics)
{
    m_diagnostics.connectionState = diagnostics.connectionState;
    m_diagnostics.framesSent = diagnostics.framesSent;
    m_diagnostics.messagesSent = diagnostics.messagesSent;
    m_diagnostics.messagesReceived = diagnostics.messagesReceived;
    m_diagnostics.bytesSent = diagnostics.bytesSent;
    m_diagnostics.bytesReceived = diagnostics.bytesReceived;
    m_diagnostics.reconnectCount = diagnostics.reconnectCount;
    m_diagnostics.lastError = diagnostics.lastError;
    m_diagnostics.averageSendIntervalMs = diagnostics.averageSendIntervalMs;
    emitDiagnostics();
}

void LiveStreamingEngine::onClientError(const StreamingErrorCode code, const QString &message)
{
    if (code != StreamingErrorCode::SessionNotReady && code != StreamingErrorCode::InvalidJson)
    {
        m_acceptingAudio = false;
    }
    if (code == StreamingErrorCode::InvalidJson || code == StreamingErrorCode::ProtocolError)
    {
        StreamingE2EMetrics::instance().recordFailedSttEvent();
    }
    m_diagnostics.lastError = message.left(240);
    emitDiagnostics();
    emit errorOccurred(code, m_diagnostics.lastError);
}

void LiveStreamingEngine::onTranscriptUpdated(const StreamingTranscriptEvent &event)
{
    StreamingTranscriptEvent enriched = enrichTranscriptEvent(event);
    if (!enriched.isFinal)
    {
        StreamingE2EMetrics::instance().recordTranscriptEvent(enriched);
    }
    if (!enriched.isFinal && m_transcriptAuthority != nullptr)
    {
        m_transcriptAuthority->onTranscriptEvent(enriched);
    }
    emit transcriptUpdated(enriched);
}

void LiveStreamingEngine::onStreamingSttFinalized(const StreamingTranscriptEvent &event)
{
    StreamingTranscriptEvent enriched = enrichTranscriptEvent(event);
    StreamingE2EMetrics::instance().recordTranscriptEvent(enriched);
    if (m_transcriptAuthority != nullptr)
    {
        m_transcriptAuthority->onTranscriptEvent(enriched);
    }
    emit streamingSttFinalized(enriched);
}

void LiveStreamingEngine::emitDiagnostics()
{
    emit diagnosticsChanged(m_diagnostics);
}

StreamingTranscriptEvent LiveStreamingEngine::enrichTranscriptEvent(StreamingTranscriptEvent event)
{
    if (event.sourceRevision <= 0)
    {
        event.sourceRevision = static_cast<int>(qMax<qint64>(1, event.sequence));
    }
    if (event.pipelineSessionId.isEmpty())
    {
        event.pipelineSessionId = m_pipelineSessionId;
    }
    if (event.streamingUtteranceId.isEmpty())
    {
        event.streamingUtteranceId = event.itemId;
    }
    if (event.traceId.isEmpty())
    {
        event.traceId = QStringLiteral("%1:%2")
            .arg(event.pipelineSessionId,
                 event.itemId.isEmpty() ? QString::number(event.sequence) : event.itemId);
    }
    event.pipelineMode = QStringLiteral("StreamingTranscriptAuthority");
    return event;
}
