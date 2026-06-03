#pragma once

#include <QJsonObject>
#include <QObject>
#include <QAbstractSocket>
#include <QUrl>

#ifndef LIVEGAME_HAS_QT_WEBSOCKETS
#define LIVEGAME_HAS_QT_WEBSOCKETS 0
#endif

#if LIVEGAME_HAS_QT_WEBSOCKETS
#include <QWebSocket>
#endif

#include "streaming/StreamingTypes.hpp"

class StreamingTransport final : public QObject
{
    Q_OBJECT

public:
    explicit StreamingTransport(QObject *parent = nullptr);

    static bool isAvailable();
    static QString backendName();
    StreamingDiagnostics diagnostics() const;

public slots:
    void connectToEndpoint(const QUrl &url, const QJsonObject &headers = {});
    void disconnectFromEndpoint();
    void reconnect();
    void sendJson(const QJsonObject &payload);

signals:
    void connected();
    void disconnected();
    void errorOccurred(StreamingErrorCode code, const QString &message);
    void providerErrorOccurred(const StreamingProviderError &error);
    void receivedJson(const QJsonObject &payload);
    void diagnosticsChanged(const StreamingDiagnostics &diagnostics);

private slots:
    void onConnected();
    void onDisconnected();
    void onTextMessageReceived(const QString &message);
    void onErrorOccurred(QAbstractSocket::SocketError error);

private:
    void setConnectionState(StreamingConnectionState state);
    void recordError(StreamingErrorCode code, const QString &message);
    void recordSocketProviderError(QAbstractSocket::SocketError error, const QString &message);
    void recordSend(qint64 bytes);
    void recordReceive(qint64 bytes);

#if LIVEGAME_HAS_QT_WEBSOCKETS
    QWebSocket m_socket;
#endif
    QUrl m_lastUrl;
    QJsonObject m_lastHeaders;
    StreamingDiagnostics m_diagnostics;
    qint64 m_lastSendAtMs = 0;
    qint64 m_sendIntervalTotalMs = 0;
    quint64 m_sendIntervalCount = 0;
};
