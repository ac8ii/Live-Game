#pragma once

#include <QHash>
#include <QObject>
#include <QUrl>
#include <QVector>

#include "streaming/StreamingTransport.hpp"
#include "streaming/TranscriptDeltaAssembler.hpp"

struct OpenAIRealtimeTranscriptionConfig
{
    QString apiKey;
    QUrl endpointBase = QUrl(QStringLiteral("wss://api.openai.com/v1/realtime"));
    QString connectionModel = QStringLiteral("gpt-realtime");
    QString transcriptionModel = QStringLiteral("gpt-realtime-whisper");
    QString language = QStringLiteral("en");
    int chunkMs = 100;
    double serverVadThreshold = 0.5;
    int serverVadPrefixPaddingMs = 300;
    int serverVadSilenceDurationMs = 500;
};
Q_DECLARE_METATYPE(OpenAIRealtimeTranscriptionConfig)

class OpenAIRealtimeTranscriptionClient final : public QObject
{
    Q_OBJECT

public:
    explicit OpenAIRealtimeTranscriptionClient(QObject *parent = nullptr);

    static bool transportAvailable();
    static QString transportBackendName();
    static QJsonObject sessionUpdatePayload(const OpenAIRealtimeTranscriptionConfig &config);

public slots:
    void configure(const OpenAIRealtimeTranscriptionConfig &config);
    void start();
    void stop();
    void sendAudioFrame(const StreamingAudioFrame &frame);

signals:
    void connected();
    void disconnected();
    void errorOccurred(StreamingErrorCode code, const QString &message);
    void providerErrorOccurred(const StreamingProviderError &error);
    void transcriptUpdated(const StreamingTranscriptEvent &event);
    void streamingSttFinalized(const StreamingTranscriptEvent &event);
    void diagnosticsChanged(const StreamingDiagnostics &diagnostics);
    void sessionReadyChanged(bool ready);

private slots:
    void onConnected();
    void onDisconnected();
    void onTransportError(StreamingErrorCode code, const QString &message);
    void onReceivedJson(const QJsonObject &payload);
    void onTranscriptUpdated(const StreamingTranscriptEvent &event);
    void onAssemblerMalformedEvent(const QString &reason);
    void onProviderError(const StreamingProviderError &error);
    void onTransportProviderError(const StreamingProviderError &error);
    void onSessionUpdated();

private:
    struct FrameRange
    {
        quint64 sourceSequenceStart = 0;
        quint64 sourceSequenceEnd = 0;
        qint64 firstAudioCaptureMs = 0;
        qint64 firstAudioSentMs = 0;
        QString pipelineSessionId;
        QString streamingUtteranceId;
        QString traceId;
    };

    QUrl endpointUrl() const;
    void sendSessionUpdate();
    void sendAudioFrameNow(const StreamingAudioFrame &frame);
    void enqueuePreSessionFrame(const StreamingAudioFrame &frame);
    void flushPreSessionFrames();
    void clearPreSessionFrames();
    FrameRange currentBufferedRange() const;
    void recordAppendRange(const StreamingAudioFrame &frame);
    void recordCommittedItem(const QJsonObject &payload);
    StreamingTranscriptEvent enrichEvent(StreamingTranscriptEvent event) const;
    void emitProviderError(StreamingProviderError error);

    StreamingTransport *m_transport = nullptr;
    TranscriptDeltaAssembler m_assembler;
    OpenAIRealtimeTranscriptionConfig m_config;
    QVector<StreamingAudioFrame> m_preSessionFrames;
    QHash<QString, FrameRange> m_itemRanges;
    FrameRange m_openBufferRange;
    bool m_connected = false;
    bool m_sessionReady = false;
    bool m_failedClosed = false;
};
