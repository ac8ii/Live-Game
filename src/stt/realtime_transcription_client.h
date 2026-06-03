#pragma once

#include <QHash>
#include <QJsonObject>
#include <QObject>
#include <QString>
#include <QUrl>

#ifndef LIVEGAME_HAS_QT_WEBSOCKETS
#define LIVEGAME_HAS_QT_WEBSOCKETS 0
#endif

#if LIVEGAME_HAS_QT_WEBSOCKETS
#include <QWebSocket>
#endif

#include "core/types.h"
#include "stt/realtime_audio_converter.h"

struct RealtimeTranscriptionConfig
{
    QString apiKey;
    QString model = QStringLiteral("gpt-4o-mini-transcribe");
    QString language = QStringLiteral("en");
    QString promptHint;
    double vadThreshold = 0.5;
    int prefixPaddingMs = 300;
    int silenceDurationMs = 400;
    QString noiseReduction = QStringLiteral("near_field");
    int chunkMs = 40;
    int maxQueuedChunks = 25;
};
Q_DECLARE_METATYPE(RealtimeTranscriptionConfig)

struct RealtimeServerEvent
{
    QString type;
    QString eventId;
    QString itemId;
    QString previousItemId;
    int contentIndex = 0;
    QString delta;
    QString transcript;
    QString errorMessage;
    int logprobCount = 0;
    double averageLogprob = 0.0;
    double minLogprob = 0.0;
    QJsonObject raw;
};
Q_DECLARE_METATYPE(RealtimeServerEvent)

class RealtimeTranscriptionClient final : public QObject
{
    Q_OBJECT

public:
    explicit RealtimeTranscriptionClient(QObject *parent = nullptr);

    static RealtimeServerEvent parseServerEvent(const QByteArray &payload);
    static QJsonObject sessionUpdatePayload(const RealtimeTranscriptionConfig &config);

public slots:
    void configure(const RealtimeTranscriptionConfig &config);
    void startSession();
    void stopSession();
    void appendAudioChunk(const AudioChunk &chunk);

signals:
    void stateChanged(ServiceState state, const QString &detail);
    void transcriptionReady(const SttResult &result);
    void serverEventReceived(const RealtimeServerEvent &event);
    void speechStarted(const QString &itemId, qint64 atMs);
    void speechStopped(const QString &itemId, qint64 atMs);
    void audioCommitted(const QString &itemId, const QString &previousItemId, qint64 atMs);
    void sessionFailed(const QString &reason);

private slots:
    void onConnected();
    void onDisconnected();
    void onTextMessageReceived(const QString &message);
#if LIVEGAME_HAS_QT_WEBSOCKETS
    void onErrorOccurred(QAbstractSocket::SocketError error);
#endif

private:
    void sendSessionUpdate();
    void sendQueuedAudio();
    void handleServerEvent(const RealtimeServerEvent &event);
    SttResult resultForEvent(const RealtimeServerEvent &event, bool finalResult);
    QString currentOrPendingItemId() const;

    RealtimeTranscriptionConfig m_config;
#if LIVEGAME_HAS_QT_WEBSOCKETS
    QWebSocket m_socket;
#endif
    RealtimeAudioConverter m_converter;
    QVector<RealtimePcmChunk> m_pendingAudio;
    QHash<QString, QString> m_transcriptByItemId;
    QHash<QString, int> m_revisionByItemId;
    QHash<QString, qint64> m_speechStartedAtByItemId;
    QHash<QString, QString> m_previousItemByItemId;
    qint64 m_sequenceCounter = 0;
    qint64 m_sessionStartedAtMs = 0;
    bool m_connected = false;
};
