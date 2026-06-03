#include "stt/realtime_transcription_client.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QJsonArray>
#include <QJsonDocument>
#if LIVEGAME_HAS_QT_WEBSOCKETS
#include <QNetworkRequest>
#endif

#include "core/logging.h"
#include "core/pipeline_diagnostics.h"
#include "core/utility.h"

namespace
{
const QString kRealtimeEndpoint = QStringLiteral("wss://api.openai.com/v1/realtime?intent=transcription");
const QString kLatencyCategory = QStringLiteral("SubtitleTiming");

qint64 nowMs()
{
    return QDateTime::currentMSecsSinceEpoch();
}

QString safeTextForDiag(const QString &text)
{
    const QString normalized = Utility::normalizeDisplayText(text);
    if (liveGameAuditTextDiagnosticsEnabled())
    {
        return normalized.left(240);
    }
    return QStringLiteral("<redacted len=%1 hash=%2>")
        .arg(normalized.size())
        .arg(QString::fromLatin1(QCryptographicHash::hash(normalized.toUtf8(), QCryptographicHash::Sha1)
                                     .toHex()
                                     .left(12)));
}

void readLogprobs(const QJsonObject &object, int *count, double *average, double *minimum)
{
    const QJsonArray logprobs = object.value(QStringLiteral("logprobs")).toArray();
    if (logprobs.isEmpty())
    {
        return;
    }

    double sum = 0.0;
    double minValue = 0.0;
    int seen = 0;
    for (const QJsonValue &value : logprobs)
    {
        const QJsonObject token = value.toObject();
        const double logprob = token.value(QStringLiteral("logprob")).toDouble(0.0);
        if (seen == 0 || logprob < minValue)
        {
            minValue = logprob;
        }
        sum += logprob;
        ++seen;
    }
    if (seen > 0)
    {
        *count = seen;
        *average = sum / static_cast<double>(seen);
        *minimum = minValue;
    }
}

} // namespace

RealtimeTranscriptionClient::RealtimeTranscriptionClient(QObject *parent)
    : QObject(parent)
{
#if LIVEGAME_HAS_QT_WEBSOCKETS
    connect(&m_socket, &QWebSocket::connected, this, &RealtimeTranscriptionClient::onConnected);
    connect(&m_socket, &QWebSocket::disconnected, this, &RealtimeTranscriptionClient::onDisconnected);
    connect(&m_socket,
            &QWebSocket::textMessageReceived,
            this,
            &RealtimeTranscriptionClient::onTextMessageReceived);
    connect(&m_socket,
            qOverload<QAbstractSocket::SocketError>(&QWebSocket::errorOccurred),
            this,
            &RealtimeTranscriptionClient::onErrorOccurred);
#endif
}

RealtimeServerEvent RealtimeTranscriptionClient::parseServerEvent(const QByteArray &payload)
{
    RealtimeServerEvent event;
    QJsonParseError parseError;
    const QJsonDocument document = QJsonDocument::fromJson(payload, &parseError);
    if (!document.isObject())
    {
        event.type = QStringLiteral("parse_error");
        event.errorMessage = parseError.errorString();
        return event;
    }

    const QJsonObject root = document.object();
    event.raw = root;
    event.type = root.value(QStringLiteral("type")).toString();
    event.eventId = root.value(QStringLiteral("event_id")).toString();
    event.itemId = root.value(QStringLiteral("item_id")).toString();
    event.previousItemId = root.value(QStringLiteral("previous_item_id")).toString();
    event.contentIndex = root.value(QStringLiteral("content_index")).toInt(0);
    event.delta = root.value(QStringLiteral("delta")).toString();
    event.transcript = root.value(QStringLiteral("transcript")).toString();
    if (event.type == QStringLiteral("error"))
    {
        const QJsonObject error = root.value(QStringLiteral("error")).toObject();
        event.errorMessage = error.value(QStringLiteral("message")).toString();
        if (event.errorMessage.isEmpty())
        {
            event.errorMessage = root.value(QStringLiteral("message")).toString();
        }
    }
    readLogprobs(root, &event.logprobCount, &event.averageLogprob, &event.minLogprob);
    return event;
}

QJsonObject RealtimeTranscriptionClient::sessionUpdatePayload(const RealtimeTranscriptionConfig &config)
{
    QJsonObject transcription{
        {QStringLiteral("model"), config.model.trimmed().isEmpty() ? QStringLiteral("gpt-4o-mini-transcribe") : config.model.trimmed()},
        {QStringLiteral("language"), config.language.trimmed().isEmpty() ? QStringLiteral("en") : config.language.trimmed()},
        {QStringLiteral("prompt"), config.promptHint.left(300)}
    };
    QJsonObject turnDetection{
        {QStringLiteral("type"), QStringLiteral("server_vad")},
        {QStringLiteral("threshold"), config.vadThreshold},
        {QStringLiteral("prefix_padding_ms"), qBound(0, config.prefixPaddingMs, 1000)},
        {QStringLiteral("silence_duration_ms"), qBound(200, config.silenceDurationMs, 1200)}
    };

    QJsonObject root{
        {QStringLiteral("type"), QStringLiteral("transcription_session.update")},
        {QStringLiteral("input_audio_format"), QStringLiteral("pcm16")},
        {QStringLiteral("input_audio_transcription"), transcription},
        {QStringLiteral("turn_detection"), turnDetection},
        {QStringLiteral("include"), QJsonArray{QStringLiteral("item.input_audio_transcription.logprobs")}}
    };
    if (config.noiseReduction.trimmed().isEmpty()
        || config.noiseReduction.compare(QStringLiteral("null"), Qt::CaseInsensitive) == 0)
    {
        root.insert(QStringLiteral("input_audio_noise_reduction"), QJsonValue::Null);
    }
    else
    {
        root.insert(QStringLiteral("input_audio_noise_reduction"),
                    QJsonObject{{QStringLiteral("type"), config.noiseReduction.trimmed()}});
    }
    return root;
}

void RealtimeTranscriptionClient::configure(const RealtimeTranscriptionConfig &config)
{
    m_config = config;
    m_converter = RealtimeAudioConverter(24000, config.chunkMs);
}

void RealtimeTranscriptionClient::startSession()
{
    if (m_config.apiKey.trimmed().isEmpty())
    {
        emit sessionFailed(QStringLiteral("missing_openai_api_key"));
        emit stateChanged(ServiceState::Error, QStringLiteral("OPENAI_API_KEY is missing."));
        PipelineDiagnostics::logEvent(QStringLiteral("realtime_session_failed"),
                                      {{QStringLiteral("reason"), QStringLiteral("missing_openai_api_key")}});
        return;
    }

    m_pendingAudio.clear();
    m_transcriptByItemId.clear();
    m_revisionByItemId.clear();
    m_speechStartedAtByItemId.clear();
    m_previousItemByItemId.clear();
    m_converter.reset();
    m_sequenceCounter = 0;
    m_sessionStartedAtMs = nowMs();
#if LIVEGAME_HAS_QT_WEBSOCKETS
    QNetworkRequest request(QUrl(kRealtimeEndpoint));
    request.setRawHeader("Authorization", QByteArray("Bearer ") + m_config.apiKey.trimmed().toUtf8());
    request.setRawHeader("OpenAI-Beta", "realtime=v1");
    m_socket.open(request);
    emit stateChanged(ServiceState::Starting, QStringLiteral("Connecting Realtime STT"));
#else
    const QString reason = QStringLiteral("qt_websockets_missing");
    emit sessionFailed(reason);
    emit stateChanged(ServiceState::Error, QStringLiteral("Qt WebSockets is not installed."));
    PipelineDiagnostics::logEvent(QStringLiteral("realtime_session_failed"),
                                  {{QStringLiteral("reason"), reason}});
#endif
}

void RealtimeTranscriptionClient::stopSession()
{
    m_pendingAudio.clear();
    m_converter.reset();
#if LIVEGAME_HAS_QT_WEBSOCKETS
    if (m_socket.state() != QAbstractSocket::UnconnectedState)
    {
        m_socket.close();
    }
#endif
    m_connected = false;
    emit stateChanged(ServiceState::Stopped, QStringLiteral("Realtime STT stopped"));
}

void RealtimeTranscriptionClient::appendAudioChunk(const AudioChunk &chunk)
{
    const QVector<RealtimePcmChunk> converted = m_converter.append(chunk);
    for (const RealtimePcmChunk &pcm : converted)
    {
        if (!m_connected)
        {
            PipelineDiagnostics::logEvent(QStringLiteral("realtime_audio_chunk_dropped_backpressure"),
                                          {
                                              {QStringLiteral("reason"), QStringLiteral("websocket_not_connected")},
                                              {QStringLiteral("chunk_duration_ms"), pcm.durationMs},
                                              {QStringLiteral("chunk_bytes"), pcm.pcm16.size()}
                                          });
            continue;
        }
        m_pendingAudio.append(pcm);
        while (m_pendingAudio.size() > qMax(1, m_config.maxQueuedChunks))
        {
            m_pendingAudio.removeFirst();
            PipelineDiagnostics::logEvent(QStringLiteral("realtime_audio_chunk_dropped_backpressure"),
                                          {
                                              {QStringLiteral("reason"), QStringLiteral("queue_depth_limit")},
                                              {QStringLiteral("queue_depth"), m_pendingAudio.size()}
                                          });
        }
    }
    sendQueuedAudio();
}

void RealtimeTranscriptionClient::onConnected()
{
    m_connected = true;
    emit stateChanged(ServiceState::Running, QStringLiteral("Realtime STT connected"));
    PipelineDiagnostics::logEvent(QStringLiteral("realtime_session_started"),
                                  {
                                      {QStringLiteral("model"), m_config.model},
                                      {QStringLiteral("language"), m_config.language},
                                      {QStringLiteral("chunk_ms"), m_config.chunkMs},
                                      {QStringLiteral("vad_threshold"), m_config.vadThreshold},
                                      {QStringLiteral("silence_duration_ms"), m_config.silenceDurationMs},
                                      {QStringLiteral("noise_reduction"), m_config.noiseReduction}
                                  });
    sendSessionUpdate();
    sendQueuedAudio();
}

void RealtimeTranscriptionClient::onDisconnected()
{
    const bool wasConnected = m_connected;
    m_connected = false;
    emit stateChanged(ServiceState::Stopped, QStringLiteral("Realtime STT disconnected"));
    if (wasConnected)
    {
        PipelineDiagnostics::logEvent(QStringLiteral("realtime_session_failed"),
                                      {{QStringLiteral("reason"), QStringLiteral("websocket_disconnected")}});
    }
}

void RealtimeTranscriptionClient::onTextMessageReceived(const QString &message)
{
    handleServerEvent(parseServerEvent(message.toUtf8()));
}

#if LIVEGAME_HAS_QT_WEBSOCKETS
void RealtimeTranscriptionClient::onErrorOccurred(QAbstractSocket::SocketError)
{
    const QString reason = m_socket.errorString();
    PipelineDiagnostics::logEvent(QStringLiteral("realtime_session_failed"),
                                  {{QStringLiteral("reason"), reason.left(160)}});
    emit sessionFailed(reason);
    emit stateChanged(ServiceState::Error, reason);
}
#endif

void RealtimeTranscriptionClient::sendSessionUpdate()
{
#if LIVEGAME_HAS_QT_WEBSOCKETS
    if (!m_connected)
    {
        return;
    }
    m_socket.sendTextMessage(QString::fromUtf8(QJsonDocument(sessionUpdatePayload(m_config)).toJson(QJsonDocument::Compact)));
#endif
}

void RealtimeTranscriptionClient::sendQueuedAudio()
{
#if LIVEGAME_HAS_QT_WEBSOCKETS
    if (!m_connected)
    {
        return;
    }
    while (!m_pendingAudio.isEmpty())
    {
        const RealtimePcmChunk chunk = m_pendingAudio.takeFirst();
        QJsonObject payload{
            {QStringLiteral("type"), QStringLiteral("input_audio_buffer.append")},
            {QStringLiteral("audio"), QString::fromLatin1(chunk.pcm16.toBase64())}
        };
        m_socket.sendTextMessage(QString::fromUtf8(QJsonDocument(payload).toJson(QJsonDocument::Compact)));
        PipelineDiagnostics::logEvent(QStringLiteral("realtime_audio_chunk_sent"),
                                      {
                                          {QStringLiteral("chunk_duration_ms"), chunk.durationMs},
                                          {QStringLiteral("chunk_bytes"), chunk.pcm16.size()},
                                          {QStringLiteral("queue_depth"), m_pendingAudio.size()},
                                          {QStringLiteral("source_sequence"), QString::number(chunk.sourceSequence)}
                                      });
    }
#endif
}

void RealtimeTranscriptionClient::handleServerEvent(const RealtimeServerEvent &event)
{
    emit serverEventReceived(event);
    if (event.type == QStringLiteral("parse_error"))
    {
        emit sessionFailed(event.errorMessage);
        return;
    }
    if (event.type == QStringLiteral("error"))
    {
        emit sessionFailed(event.errorMessage);
        PipelineDiagnostics::logEvent(QStringLiteral("realtime_session_failed"),
                                      {{QStringLiteral("reason"), event.errorMessage.left(160)}});
        return;
    }
    if (event.type == QStringLiteral("input_audio_buffer.speech_started"))
    {
        const QString itemId = event.itemId.trimmed();
        if (!itemId.isEmpty())
        {
            m_speechStartedAtByItemId.insert(itemId, nowMs());
        }
        PipelineDiagnostics::logEvent(QStringLiteral("realtime_speech_started"),
                                      {{QStringLiteral("item_id"), itemId}});
        emit speechStarted(itemId, nowMs());
        return;
    }
    if (event.type == QStringLiteral("input_audio_buffer.speech_stopped"))
    {
        PipelineDiagnostics::logEvent(QStringLiteral("realtime_speech_stopped"),
                                      {{QStringLiteral("item_id"), event.itemId}});
        emit speechStopped(event.itemId, nowMs());
        return;
    }
    if (event.type == QStringLiteral("input_audio_buffer.committed"))
    {
        if (!event.itemId.trimmed().isEmpty())
        {
            m_previousItemByItemId.insert(event.itemId.trimmed(), event.previousItemId.trimmed());
        }
        PipelineDiagnostics::logEvent(QStringLiteral("realtime_audio_committed"),
                                      {
                                          {QStringLiteral("item_id"), event.itemId},
                                          {QStringLiteral("previous_item_id"), event.previousItemId}
                                      });
        emit audioCommitted(event.itemId, event.previousItemId, nowMs());
        return;
    }
    if (event.type == QStringLiteral("conversation.item.input_audio_transcription.delta"))
    {
        const QString itemId = event.itemId.trimmed();
        if (!itemId.isEmpty())
        {
            m_transcriptByItemId[itemId].append(event.delta);
            PipelineDiagnostics::logEvent(QStringLiteral("realtime_transcript_delta"),
                                          {
                                              {QStringLiteral("item_id"), itemId},
                                              {QStringLiteral("content_index"), event.contentIndex},
                                              {QStringLiteral("delta_text"), safeTextForDiag(event.delta)},
                                              {QStringLiteral("delta_text_length"), event.delta.size()},
                                              {QStringLiteral("revision"), m_revisionByItemId.value(itemId) + 1}
                                          });
            emit transcriptionReady(resultForEvent(event, false));
        }
        return;
    }
    if (event.type == QStringLiteral("conversation.item.input_audio_transcription.completed"))
    {
        const QString itemId = event.itemId.trimmed();
        if (!itemId.isEmpty())
        {
            m_transcriptByItemId[itemId] = event.transcript;
            PipelineDiagnostics::logEvent(QStringLiteral("realtime_transcript_completed"),
                                          {
                                              {QStringLiteral("item_id"), itemId},
                                              {QStringLiteral("content_index"), event.contentIndex},
                                              {QStringLiteral("transcript_text"), safeTextForDiag(event.transcript)},
                                              {QStringLiteral("transcript_text_length"), event.transcript.size()}
                                          });
            emit transcriptionReady(resultForEvent(event, true));
        }
    }
}

SttResult RealtimeTranscriptionClient::resultForEvent(const RealtimeServerEvent &event, const bool finalResult)
{
    const QString itemId = event.itemId.trimmed();
    const QString text = finalResult ? event.transcript : m_transcriptByItemId.value(itemId);
    const int revision = m_revisionByItemId.value(itemId) + 1;
    m_revisionByItemId.insert(itemId, revision);
    const qint64 sequence = ++m_sequenceCounter;
    const qint64 receivedAtMs = nowMs();
    const qint64 speechStartedAt = m_speechStartedAtByItemId.value(itemId, m_sessionStartedAtMs);

    SttResult result;
    result.requestId = QStringLiteral("rt:%1:%2:%3")
                           .arg(itemId.isEmpty() ? QStringLiteral("unknown") : itemId)
                           .arg(finalResult ? QStringLiteral("final") : QStringLiteral("delta"))
                           .arg(revision);
    result.logicalSegmentId = itemId;
    result.speechEpochId = itemId;
    result.sourceGateUnitId = QStringLiteral("rt-unit:%1").arg(itemId);
    result.sourceGateCandidateId = QStringLiteral("%1:%2:%3").arg(itemId).arg(event.contentIndex).arg(revision);
    result.segmentRevision = revision;
    result.windowSequenceId = sequence;
    result.sourceSequenceId = sequence;
    result.previousWindowSequenceId = sequence > 1 ? sequence - 1 : 0;
    result.rollingWindow = !finalResult;
    result.finalizationWindow = finalResult;
    result.finalResult = finalResult;
    result.success = true;
    result.outcome = SttOutcome::Success;
    result.text = Utility::normalizeDisplayText(text);
    result.model = m_config.model;
    result.segmentOpenedAtMs = speechStartedAt;
    result.windowStartMs = speechStartedAt;
    result.windowEndMs = receivedAtMs;
    result.segmentEmittedAtMs = receivedAtMs;
    result.completedAtMs = receivedAtMs;
    result.providerAverageTokenLogprob = event.averageLogprob;
    result.providerMinTokenLogprob = event.minLogprob;
    result.providerTokenLogprobCount = event.logprobCount;
    result.sttInputDurationMs = qMax<qint64>(0, receivedAtMs - speechStartedAt);
    result.sttInputVoiceMs = static_cast<int>(result.sttInputDurationMs);
    result.audioAnalysis.speechPresenceScore = result.sttInputDurationMs >= 180 ? 0.65 : 0.20;
    result.audioAnalysis.voicedFrameRatio = result.sttInputDurationMs >= 180 ? 0.55 : 0.10;
    result.commitKind = finalResult ? QStringLiteral("realtime_completed") : QStringLiteral("realtime_delta");
    result.sourceMaturity = finalResult ? QStringLiteral("final") : QStringLiteral("preview");
    result.isPreview = !finalResult;
    result.isBounded = finalResult;
    return result;
}

QString RealtimeTranscriptionClient::currentOrPendingItemId() const
{
    if (!m_speechStartedAtByItemId.isEmpty())
    {
        return m_speechStartedAtByItemId.constBegin().key();
    }
    return QString();
}
