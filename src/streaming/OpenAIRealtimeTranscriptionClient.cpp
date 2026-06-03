#include "streaming/OpenAIRealtimeTranscriptionClient.hpp"

#include <QJsonArray>
#include <QJsonDocument>
#include <QDateTime>
#include <QRegularExpression>
#include <QUrlQuery>

#include "core/logging.h"
#include "streaming/StreamingE2EMetrics.hpp"

namespace
{
constexpr int kRequiredSampleRate = 24000;
constexpr int kRequiredChannels = 1;
constexpr int kMaximumPreSessionAudioMs = 500;

QString trimmedOrDefault(QString value, const QString &fallback)
{
    value = value.trimmed();
    return value.isEmpty() ? fallback : value;
}

QString sanitizedProviderMessage(const QString &message)
{
    QString sanitized = message;
    static const QRegularExpression bearerExpression(QStringLiteral("Bearer\\s+[A-Za-z0-9._~+/=-]+"),
                                                     QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression keyExpression(QStringLiteral("sk-[A-Za-z0-9_-]+"));
    sanitized.replace(bearerExpression, QStringLiteral("Bearer <redacted>"));
    sanitized.replace(keyExpression, QStringLiteral("<redacted>"));
    return sanitized.left(240);
}

QString sanitizedLogField(QString value)
{
    value = sanitizedProviderMessage(value.trimmed());
    value.replace(QRegularExpression(QStringLiteral("[\\r\\n\\t]+")), QStringLiteral(" "));
    return value.isEmpty() ? QStringLiteral("-") : value.left(240);
}

void clearClassificationFlags(StreamingProviderError &error)
{
    error.isAuthError = false;
    error.isRateLimit = false;
    error.isModelError = false;
    error.isEndpointError = false;
    error.isSessionUpdateError = false;
    error.isAudioFormatError = false;
    error.isNetworkError = false;
    error.isTlsError = false;
    error.isContentFilterOrRefusal = false;
    error.isTimeout = false;
}

void assignClassification(StreamingProviderError &error, const QString &classification)
{
    error.classification = classification;
    error.isAuthError = classification == QStringLiteral("PROVIDER_AUTH_MISSING")
        || classification == QStringLiteral("PROVIDER_AUTH_INVALID");
    error.isRateLimit = classification == QStringLiteral("PROVIDER_RATE_LIMIT");
    error.isModelError = classification == QStringLiteral("PROVIDER_MODEL_UNAVAILABLE");
    error.isEndpointError = classification == QStringLiteral("PROVIDER_ENDPOINT_INVALID");
    error.isSessionUpdateError = classification == QStringLiteral("PROVIDER_SESSION_UPDATE_REJECTED");
    error.isAudioFormatError = classification == QStringLiteral("PROVIDER_AUDIO_FORMAT_REJECTED");
    error.isNetworkError = classification.startsWith(QStringLiteral("NETWORK_"));
    error.isTlsError = classification == QStringLiteral("NETWORK_TLS_FAILURE");
    error.isContentFilterOrRefusal = classification == QStringLiteral("PROVIDER_CONTENT_FILTER_OR_REFUSAL");
    error.isTimeout = classification == QStringLiteral("PROVIDER_TIMEOUT");
}

StreamingProviderError classifiedProviderError(StreamingProviderError error)
{
    clearClassificationFlags(error);
    error.provider = error.provider.trimmed().isEmpty()
        ? QStringLiteral("openai_realtime_transcription")
        : error.provider.trimmed();
    error.stage = error.stage.trimmed().isEmpty() ? QStringLiteral("connect") : error.stage.trimmed();
    error.type = error.type.trimmed();
    error.code = error.code.trimmed();
    error.message = sanitizedProviderMessage(error.message.trimmed());

    const QString combined = QStringLiteral("%1 %2 %3 %4")
        .arg(error.stage, error.type, error.code, error.message)
        .toCaseFolded();

    if (!error.classification.trimmed().isEmpty())
    {
        assignClassification(error, error.classification.trimmed());
    }
    else if (combined.contains(QStringLiteral("api key is missing"))
             || combined.contains(QStringLiteral("missing_api_key"))
             || combined.contains(QStringLiteral("missing api key")))
    {
        assignClassification(error, QStringLiteral("PROVIDER_AUTH_MISSING"));
    }
    else if (combined.contains(QStringLiteral("invalid_api_key"))
             || combined.contains(QStringLiteral("unauthorized"))
             || combined.contains(QStringLiteral("authentication"))
             || combined.contains(QStringLiteral("401")))
    {
        assignClassification(error, QStringLiteral("PROVIDER_AUTH_INVALID"));
    }
    else if (combined.contains(QStringLiteral("insufficient_quota"))
             || combined.contains(QStringLiteral("quota"))
             || combined.contains(QStringLiteral("billing")))
    {
        assignClassification(error, QStringLiteral("PROVIDER_QUOTA_OR_BILLING"));
    }
    else if (combined.contains(QStringLiteral("rate_limit"))
             || combined.contains(QStringLiteral("rate limit"))
             || combined.contains(QStringLiteral("429")))
    {
        assignClassification(error, QStringLiteral("PROVIDER_RATE_LIMIT"));
    }
    else if (combined.contains(QStringLiteral("model_not_found"))
             || combined.contains(QStringLiteral("model unavailable"))
             || combined.contains(QStringLiteral("does not exist"))
             || combined.contains(QStringLiteral("model")))
    {
        assignClassification(error, QStringLiteral("PROVIDER_MODEL_UNAVAILABLE"));
    }
    else if (combined.contains(QStringLiteral("endpoint"))
             || combined.contains(QStringLiteral("404"))
             || combined.contains(QStringLiteral("not found")))
    {
        assignClassification(error, QStringLiteral("PROVIDER_ENDPOINT_INVALID"));
    }
    else if (error.stage == QStringLiteral("session.update")
             || combined.contains(QStringLiteral("session.update")))
    {
        assignClassification(error, QStringLiteral("PROVIDER_SESSION_UPDATE_REJECTED"));
    }
    else if (error.stage == QStringLiteral("audio.append")
             || combined.contains(QStringLiteral("audio/pcm"))
             || combined.contains(QStringLiteral("audio format"))
             || combined.contains(QStringLiteral("input_audio_buffer")))
    {
        assignClassification(error, QStringLiteral("PROVIDER_AUDIO_FORMAT_REJECTED"));
    }
    else if (combined.contains(QStringLiteral("content_filter"))
             || combined.contains(QStringLiteral("policy"))
             || combined.contains(QStringLiteral("refusal"))
             || combined.contains(QStringLiteral("safety")))
    {
        assignClassification(error, QStringLiteral("PROVIDER_CONTENT_FILTER_OR_REFUSAL"));
    }
    else if (combined.contains(QStringLiteral("timeout"))
             || combined.contains(QStringLiteral("timed out")))
    {
        assignClassification(error, QStringLiteral("PROVIDER_TIMEOUT"));
    }
    else if (combined.contains(QStringLiteral("dns"))
             || combined.contains(QStringLiteral("host not found")))
    {
        assignClassification(error, QStringLiteral("NETWORK_DNS_FAILURE"));
    }
    else if (combined.contains(QStringLiteral("tls"))
             || combined.contains(QStringLiteral("ssl"))
             || combined.contains(QStringLiteral("certificate")))
    {
        assignClassification(error, QStringLiteral("NETWORK_TLS_FAILURE"));
    }
    else if (error.stage == QStringLiteral("websocket.handshake")
             || combined.contains(QStringLiteral("websocket"))
             || combined.contains(QStringLiteral("handshake")))
    {
        assignClassification(error, QStringLiteral("NETWORK_WEBSOCKET_HANDSHAKE_FAILURE"));
    }
    else
    {
        assignClassification(error, QStringLiteral("UNKNOWN_PROVIDER_ERROR"));
    }
    return error;
}
}

OpenAIRealtimeTranscriptionClient::OpenAIRealtimeTranscriptionClient(QObject *parent)
    : QObject(parent)
    , m_transport(new StreamingTransport(this))
{
    connect(m_transport, &StreamingTransport::connected, this, &OpenAIRealtimeTranscriptionClient::onConnected);
    connect(m_transport, &StreamingTransport::disconnected, this, &OpenAIRealtimeTranscriptionClient::onDisconnected);
    connect(m_transport,
            &StreamingTransport::errorOccurred,
            this,
            &OpenAIRealtimeTranscriptionClient::onTransportError);
    connect(m_transport,
            &StreamingTransport::providerErrorOccurred,
            this,
            &OpenAIRealtimeTranscriptionClient::onTransportProviderError);
    connect(m_transport,
            &StreamingTransport::receivedJson,
            this,
            &OpenAIRealtimeTranscriptionClient::onReceivedJson);
    connect(m_transport,
            &StreamingTransport::diagnosticsChanged,
            this,
            &OpenAIRealtimeTranscriptionClient::diagnosticsChanged);
    connect(&m_assembler,
            &TranscriptDeltaAssembler::transcriptUpdated,
            this,
            &OpenAIRealtimeTranscriptionClient::onTranscriptUpdated);
    connect(&m_assembler,
            &TranscriptDeltaAssembler::malformedEvent,
            this,
            &OpenAIRealtimeTranscriptionClient::onAssemblerMalformedEvent);
    connect(&m_assembler,
            &TranscriptDeltaAssembler::providerError,
            this,
            &OpenAIRealtimeTranscriptionClient::onProviderError);
    connect(&m_assembler,
            &TranscriptDeltaAssembler::sessionUpdated,
            this,
            &OpenAIRealtimeTranscriptionClient::onSessionUpdated);
}

bool OpenAIRealtimeTranscriptionClient::transportAvailable()
{
    return StreamingTransport::isAvailable();
}

QString OpenAIRealtimeTranscriptionClient::transportBackendName()
{
    return StreamingTransport::backendName();
}

QJsonObject OpenAIRealtimeTranscriptionClient::sessionUpdatePayload(const OpenAIRealtimeTranscriptionConfig &config)
{
    return QJsonObject{
        {QStringLiteral("type"), QStringLiteral("session.update")},
        {QStringLiteral("session"),
         QJsonObject{
             {QStringLiteral("type"), QStringLiteral("transcription")},
             {QStringLiteral("audio"),
              QJsonObject{
                  {QStringLiteral("input"),
                   QJsonObject{
                       {QStringLiteral("format"),
                        QJsonObject{
                            {QStringLiteral("type"), QStringLiteral("audio/pcm")},
                            {QStringLiteral("rate"), kRequiredSampleRate}
                        }},
                       {QStringLiteral("transcription"),
                        QJsonObject{
                            {QStringLiteral("model"), trimmedOrDefault(config.transcriptionModel, QStringLiteral("gpt-realtime-whisper"))},
                            {QStringLiteral("language"), trimmedOrDefault(config.language, QStringLiteral("en"))}
                        }},
                       {QStringLiteral("turn_detection"),
                        QJsonObject{
                            {QStringLiteral("type"), QStringLiteral("server_vad")},
                            {QStringLiteral("threshold"), qBound(0.05, config.serverVadThreshold, 0.95)},
                            {QStringLiteral("prefix_padding_ms"), qBound(0, config.serverVadPrefixPaddingMs, 1000)},
                            {QStringLiteral("silence_duration_ms"), qBound(200, config.serverVadSilenceDurationMs, 1200)}
                        }}
                   }}
              }}
         }}
    };
}

void OpenAIRealtimeTranscriptionClient::configure(const OpenAIRealtimeTranscriptionConfig &config)
{
    m_config = config;
    m_config.chunkMs = qBound(40, config.chunkMs, 200);
    m_config.serverVadThreshold = qBound(0.05, config.serverVadThreshold, 0.95);
    m_config.serverVadPrefixPaddingMs = qBound(0, config.serverVadPrefixPaddingMs, 1000);
    m_config.serverVadSilenceDurationMs = qBound(200, config.serverVadSilenceDurationMs, 1200);
}

void OpenAIRealtimeTranscriptionClient::start()
{
    m_failedClosed = false;
    m_sessionReady = false;
    m_connected = false;
    clearPreSessionFrames();
    m_itemRanges.clear();
    m_openBufferRange = FrameRange{};
    m_assembler.reset();

    if (!transportAvailable())
    {
        m_failedClosed = true;
        emit errorOccurred(StreamingErrorCode::ProviderUnavailable,
                           QStringLiteral("LIVEGAME_STREAMING_TRANSPORT_UNAVAILABLE reason=missing Qt6WebSockets for active Qt kit; Streaming failed closed"));
        return;
    }
    if (m_config.apiKey.trimmed().isEmpty())
    {
        m_failedClosed = true;
        StreamingProviderError error;
        error.provider = QStringLiteral("openai_realtime_transcription");
        error.stage = QStringLiteral("connect");
        error.type = QStringLiteral("missing_api_key");
        error.code = QStringLiteral("missing_api_key");
        error.message = QStringLiteral("OpenAI API key is missing for Streaming mode.");
        emitProviderError(error);
        emit errorOccurred(StreamingErrorCode::MissingApiKey,
                           QStringLiteral("OpenAI API key is missing for Streaming mode."));
        return;
    }

    QJsonObject headers;
    headers.insert(QStringLiteral("Authorization"), QStringLiteral("Bearer %1").arg(m_config.apiKey.trimmed()));
    m_transport->connectToEndpoint(endpointUrl(), headers);
}

void OpenAIRealtimeTranscriptionClient::stop()
{
    m_failedClosed = true;
    if (m_connected)
    {
        m_transport->sendJson(QJsonObject{{QStringLiteral("type"), QStringLiteral("input_audio_buffer.clear")}});
    }
    clearPreSessionFrames();
    m_itemRanges.clear();
    m_openBufferRange = FrameRange{};
    m_assembler.reset();
    m_sessionReady = false;
    emit sessionReadyChanged(false);
    m_transport->disconnectFromEndpoint();
}

void OpenAIRealtimeTranscriptionClient::sendAudioFrame(const StreamingAudioFrame &frame)
{
    if (m_failedClosed || frame.pcm16.isEmpty())
    {
        return;
    }
    if (frame.sampleRate != kRequiredSampleRate || frame.channels != kRequiredChannels)
    {
        StreamingProviderError error;
        error.provider = QStringLiteral("openai_realtime_transcription");
        error.stage = QStringLiteral("audio.append");
        error.type = QStringLiteral("local_audio_format_rejected");
        error.code = QStringLiteral("invalid_pcm16_24khz_mono");
        error.message = QStringLiteral("Streaming audio frame rejected: expected 24 kHz mono PCM16.");
        error.classification = QStringLiteral("PROVIDER_AUDIO_FORMAT_REJECTED");
        emitProviderError(error);
        emit errorOccurred(StreamingErrorCode::InvalidState,
                           QStringLiteral("Streaming audio frame rejected: expected 24 kHz mono PCM16."));
        return;
    }
    if (!m_connected || !m_sessionReady)
    {
        enqueuePreSessionFrame(frame);
        return;
    }
    sendAudioFrameNow(frame);
}

void OpenAIRealtimeTranscriptionClient::onConnected()
{
    m_connected = true;
    emit connected();
    sendSessionUpdate();
}

void OpenAIRealtimeTranscriptionClient::onDisconnected()
{
    m_connected = false;
    m_sessionReady = false;
    emit sessionReadyChanged(false);
    emit disconnected();
}

void OpenAIRealtimeTranscriptionClient::onTransportError(const StreamingErrorCode code, const QString &message)
{
    m_failedClosed = true;
    clearPreSessionFrames();
    m_sessionReady = false;
    emit sessionReadyChanged(false);
    emit errorOccurred(code, message);
}

void OpenAIRealtimeTranscriptionClient::onReceivedJson(const QJsonObject &payload)
{
    recordCommittedItem(payload);
    m_assembler.handleProviderEvent(payload);
}

void OpenAIRealtimeTranscriptionClient::onTranscriptUpdated(const StreamingTranscriptEvent &event)
{
    const StreamingTranscriptEvent enriched = enrichEvent(event);
    emit transcriptUpdated(enriched);
    if (enriched.isFinal)
    {
        emit streamingSttFinalized(enriched);
    }
}

void OpenAIRealtimeTranscriptionClient::onAssemblerMalformedEvent(const QString &reason)
{
    emit errorOccurred(StreamingErrorCode::InvalidJson,
                       QStringLiteral("OpenAI realtime event ignored: %1").arg(reason.left(180)));
}

void OpenAIRealtimeTranscriptionClient::onProviderError(const StreamingProviderError &error)
{
    m_failedClosed = true;
    clearPreSessionFrames();
    m_sessionReady = false;
    emit sessionReadyChanged(false);
    m_transport->disconnectFromEndpoint();
    StreamingProviderError staged = error;
    if (staged.stage.trimmed().isEmpty())
    {
        staged.stage = m_sessionReady ? QStringLiteral("audio.append") : QStringLiteral("session.update");
    }
    emitProviderError(staged);
    emit errorOccurred(StreamingErrorCode::ProtocolError, staged.message.left(240));
}

void OpenAIRealtimeTranscriptionClient::onTransportProviderError(const StreamingProviderError &error)
{
    emitProviderError(error);
}

void OpenAIRealtimeTranscriptionClient::onSessionUpdated()
{
    m_sessionReady = true;
    emit sessionReadyChanged(true);
    flushPreSessionFrames();
}

QUrl OpenAIRealtimeTranscriptionClient::endpointUrl() const
{
    QUrl url = m_config.endpointBase.isValid()
        ? m_config.endpointBase
        : QUrl(QStringLiteral("wss://api.openai.com/v1/realtime"));
    QUrlQuery query(url);
    if (!query.hasQueryItem(QStringLiteral("model")))
    {
        query.addQueryItem(QStringLiteral("model"), trimmedOrDefault(m_config.connectionModel, QStringLiteral("gpt-realtime")));
    }
    url.setQuery(query);
    return url;
}

void OpenAIRealtimeTranscriptionClient::sendSessionUpdate()
{
    m_transport->sendJson(sessionUpdatePayload(m_config));
}

void OpenAIRealtimeTranscriptionClient::sendAudioFrameNow(const StreamingAudioFrame &frame)
{
    StreamingAudioFrame sentFrame = frame;
    sentFrame.firstAudioSentMs = QDateTime::currentMSecsSinceEpoch();
    recordAppendRange(sentFrame);
    StreamingE2EMetrics::instance().recordAudioSent(sentFrame);
    m_transport->sendJson(QJsonObject{
        {QStringLiteral("type"), QStringLiteral("input_audio_buffer.append")},
        {QStringLiteral("audio"), QString::fromLatin1(sentFrame.pcm16.toBase64())}
    });
}

void OpenAIRealtimeTranscriptionClient::enqueuePreSessionFrame(const StreamingAudioFrame &frame)
{
    m_preSessionFrames.append(frame);
    int totalMs = 0;
    for (const StreamingAudioFrame &queued : std::as_const(m_preSessionFrames))
    {
        totalMs += queued.durationMs;
    }
    while (totalMs > kMaximumPreSessionAudioMs && !m_preSessionFrames.isEmpty())
    {
        totalMs -= m_preSessionFrames.takeFirst().durationMs;
        emit errorOccurred(StreamingErrorCode::SessionNotReady,
                           QStringLiteral("Dropped pre-session streaming audio because session.updated is not ready."));
    }
}

void OpenAIRealtimeTranscriptionClient::flushPreSessionFrames()
{
    const QVector<StreamingAudioFrame> queued = m_preSessionFrames;
    m_preSessionFrames.clear();
    for (const StreamingAudioFrame &frame : queued)
    {
        sendAudioFrameNow(frame);
    }
}

void OpenAIRealtimeTranscriptionClient::clearPreSessionFrames()
{
    m_preSessionFrames.clear();
}

OpenAIRealtimeTranscriptionClient::FrameRange OpenAIRealtimeTranscriptionClient::currentBufferedRange() const
{
    return m_openBufferRange;
}

void OpenAIRealtimeTranscriptionClient::recordAppendRange(const StreamingAudioFrame &frame)
{
    if (m_openBufferRange.firstAudioCaptureMs <= 0)
    {
        m_openBufferRange.firstAudioCaptureMs = frame.firstAudioCaptureMs;
        m_openBufferRange.firstAudioSentMs = frame.firstAudioSentMs;
        m_openBufferRange.pipelineSessionId = frame.pipelineSessionId;
        m_openBufferRange.streamingUtteranceId = frame.streamingUtteranceId;
        m_openBufferRange.traceId = frame.traceId;
        m_openBufferRange.sourceSequenceStart = frame.sourceSequence;
    }
    if (m_openBufferRange.sourceSequenceStart == 0)
    {
        m_openBufferRange.sourceSequenceStart = frame.sourceSequence;
    }
    m_openBufferRange.sourceSequenceEnd = frame.sourceSequenceEnd > 0 ? frame.sourceSequenceEnd : frame.sourceSequence;
}

void OpenAIRealtimeTranscriptionClient::recordCommittedItem(const QJsonObject &payload)
{
    if (payload.value(QStringLiteral("type")).toString() != QStringLiteral("input_audio_buffer.committed"))
    {
        return;
    }
    const QString itemId = payload.value(QStringLiteral("item_id")).toString().trimmed();
    if (itemId.isEmpty())
    {
        return;
    }
    m_itemRanges.insert(itemId, currentBufferedRange());
    m_openBufferRange = FrameRange{};
}

StreamingTranscriptEvent OpenAIRealtimeTranscriptionClient::enrichEvent(StreamingTranscriptEvent event) const
{
    const FrameRange range = m_itemRanges.value(event.itemId);
    event.sourceSequenceStart = range.sourceSequenceStart;
    event.sourceSequenceEnd = range.sourceSequenceEnd;
    event.firstAudioCaptureMs = range.firstAudioCaptureMs;
    event.firstAudioSentMs = range.firstAudioSentMs;
    event.pipelineSessionId = range.pipelineSessionId;
    event.streamingUtteranceId = event.itemId.trimmed().isEmpty() ? range.streamingUtteranceId : event.itemId;
    event.traceId = range.traceId;
    if (event.isDelta && event.firstTranscriptDeltaMs <= 0)
    {
        event.firstTranscriptDeltaMs = event.eventReceivedMs;
    }
    if (event.isFinal && event.finalTranscriptMs <= 0)
    {
        event.finalTranscriptMs = event.eventReceivedMs;
    }
    return event;
}

void OpenAIRealtimeTranscriptionClient::emitProviderError(StreamingProviderError error)
{
    error = classifiedProviderError(error);
    logError(QStringLiteral("Streaming"),
             QStringLiteral("LIVEGAME_STREAMING_PROVIDER_ERROR stage=%1 type=%2 code=%3 classification=%4 message=%5")
                 .arg(sanitizedLogField(error.stage),
                      sanitizedLogField(error.type),
                      sanitizedLogField(error.code),
                      sanitizedLogField(error.classification),
                      sanitizedLogField(error.message)));
    emit providerErrorOccurred(error);
}
