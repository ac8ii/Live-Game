#include "streaming/StreamingTransport.hpp"

#include <QDateTime>
#include <QJsonDocument>
#include <QJsonParseError>
#include <QNetworkRequest>

namespace
{

QString socketClassification(const QAbstractSocket::SocketError error)
{
    switch (error)
    {
    case QAbstractSocket::HostNotFoundError:
        return QStringLiteral("NETWORK_DNS_FAILURE");
    case QAbstractSocket::SslHandshakeFailedError:
        return QStringLiteral("NETWORK_TLS_FAILURE");
    case QAbstractSocket::SocketTimeoutError:
        return QStringLiteral("PROVIDER_TIMEOUT");
    case QAbstractSocket::ConnectionRefusedError:
    case QAbstractSocket::RemoteHostClosedError:
    case QAbstractSocket::ProxyConnectionRefusedError:
    case QAbstractSocket::ProxyConnectionClosedError:
    case QAbstractSocket::ProxyNotFoundError:
    case QAbstractSocket::ProxyAuthenticationRequiredError:
        return QStringLiteral("NETWORK_WEBSOCKET_HANDSHAKE_FAILURE");
    default:
        return QStringLiteral("UNKNOWN_PROVIDER_ERROR");
    }
}

} // namespace

bool StreamingTransport::isAvailable()
{
    return LIVEGAME_HAS_QT_WEBSOCKETS != 0;
}

QString StreamingTransport::backendName()
{
#if LIVEGAME_HAS_QT_WEBSOCKETS
    return QStringLiteral("QtWebSockets");
#else
    return QStringLiteral("Unavailable");
#endif
}

StreamingTransport::StreamingTransport(QObject *parent)
    : QObject(parent)
{
#if LIVEGAME_HAS_QT_WEBSOCKETS
    connect(&m_socket, &QWebSocket::connected, this, &StreamingTransport::onConnected);
    connect(&m_socket, &QWebSocket::disconnected, this, &StreamingTransport::onDisconnected);
    connect(&m_socket, &QWebSocket::textMessageReceived, this, &StreamingTransport::onTextMessageReceived);
    connect(&m_socket,
            qOverload<QAbstractSocket::SocketError>(&QWebSocket::errorOccurred),
            this,
            &StreamingTransport::onErrorOccurred);
#endif
}

StreamingDiagnostics StreamingTransport::diagnostics() const
{
    return m_diagnostics;
}

void StreamingTransport::connectToEndpoint(const QUrl &url, const QJsonObject &headers)
{
#if LIVEGAME_HAS_QT_WEBSOCKETS
    if (!url.isValid() || url.scheme().isEmpty())
    {
        recordError(StreamingErrorCode::InvalidState, QStringLiteral("Invalid streaming endpoint URL."));
        return;
    }

    m_lastUrl = url;
    m_lastHeaders = headers;
    QNetworkRequest request(url);
    for (auto it = headers.constBegin(); it != headers.constEnd(); ++it)
    {
        const QString headerName = it.key().trimmed();
        if (headerName.isEmpty())
        {
            continue;
        }
        request.setRawHeader(headerName.toUtf8(), it.value().toString().toUtf8());
    }

    setConnectionState(StreamingConnectionState::Connecting);
    m_socket.open(request);
#else
    Q_UNUSED(url);
    Q_UNUSED(headers);
    recordError(StreamingErrorCode::ProviderUnavailable,
                QStringLiteral("Qt WebSockets is not installed in this Qt runtime."));
#endif
}

void StreamingTransport::disconnectFromEndpoint()
{
#if LIVEGAME_HAS_QT_WEBSOCKETS
    if (m_socket.state() == QAbstractSocket::UnconnectedState)
    {
        setConnectionState(StreamingConnectionState::Disconnected);
        return;
    }
    m_socket.close();
#else
    setConnectionState(StreamingConnectionState::Disconnected);
#endif
}

void StreamingTransport::reconnect()
{
#if LIVEGAME_HAS_QT_WEBSOCKETS
    if (!m_lastUrl.isValid())
    {
        recordError(StreamingErrorCode::InvalidState, QStringLiteral("No previous streaming endpoint to reconnect."));
        return;
    }
    setConnectionState(StreamingConnectionState::Reconnecting);
    ++m_diagnostics.reconnectCount;
    emit diagnosticsChanged(m_diagnostics);
    m_socket.close();
    connectToEndpoint(m_lastUrl, m_lastHeaders);
#else
    recordError(StreamingErrorCode::ProviderUnavailable,
                QStringLiteral("Qt WebSockets is not installed in this Qt runtime."));
#endif
}

void StreamingTransport::sendJson(const QJsonObject &payload)
{
#if LIVEGAME_HAS_QT_WEBSOCKETS
    if (m_socket.state() != QAbstractSocket::ConnectedState)
    {
        recordError(StreamingErrorCode::InvalidState, QStringLiteral("Streaming transport is not connected."));
        return;
    }

    const QByteArray bytes = QJsonDocument(payload).toJson(QJsonDocument::Compact);
    m_socket.sendTextMessage(QString::fromUtf8(bytes));
    recordSend(bytes.size());
#else
    Q_UNUSED(payload);
    recordError(StreamingErrorCode::ProviderUnavailable,
                QStringLiteral("Qt WebSockets is not installed in this Qt runtime."));
#endif
}

void StreamingTransport::onConnected()
{
    setConnectionState(StreamingConnectionState::Connected);
    emit connected();
}

void StreamingTransport::onDisconnected()
{
    setConnectionState(StreamingConnectionState::Disconnected);
    emit disconnected();
}

void StreamingTransport::onTextMessageReceived(const QString &message)
{
    recordReceive(message.toUtf8().size());
    QJsonParseError parseError;
    const QJsonDocument document = QJsonDocument::fromJson(message.toUtf8(), &parseError);
    if (!document.isObject())
    {
        recordError(StreamingErrorCode::InvalidJson, parseError.errorString());
        return;
    }
    emit receivedJson(document.object());
}

void StreamingTransport::onErrorOccurred(QAbstractSocket::SocketError)
{
#if LIVEGAME_HAS_QT_WEBSOCKETS
    const QAbstractSocket::SocketError socketError = m_socket.error();
    const QString message = m_socket.errorString().left(240);
    recordSocketProviderError(socketError, message);
    recordError(StreamingErrorCode::TransportError, message);
#else
    recordError(StreamingErrorCode::ProviderUnavailable,
                QStringLiteral("Qt WebSockets is not installed in this Qt runtime."));
#endif
}

void StreamingTransport::setConnectionState(const StreamingConnectionState state)
{
    if (m_diagnostics.connectionState == state)
    {
        return;
    }
    m_diagnostics.connectionState = state;
    emit diagnosticsChanged(m_diagnostics);
}

void StreamingTransport::recordError(const StreamingErrorCode code, const QString &message)
{
    m_diagnostics.lastError = message.left(240);
    emit diagnosticsChanged(m_diagnostics);
    emit errorOccurred(code, m_diagnostics.lastError);
}

void StreamingTransport::recordSocketProviderError(const QAbstractSocket::SocketError error, const QString &message)
{
    StreamingProviderError providerError;
    providerError.provider = QStringLiteral("openai_realtime_transcription");
    providerError.stage = m_diagnostics.connectionState == StreamingConnectionState::Connected
        ? QStringLiteral("connect")
        : QStringLiteral("websocket.handshake");
    providerError.type = QStringLiteral("qt_socket_error");
    providerError.code = QString::number(static_cast<int>(error));
    providerError.message = message.left(240);
    providerError.classification = socketClassification(error);
    providerError.isNetworkError = providerError.classification.startsWith(QStringLiteral("NETWORK_"));
    providerError.isTlsError = providerError.classification == QStringLiteral("NETWORK_TLS_FAILURE");
    providerError.isTimeout = providerError.classification == QStringLiteral("PROVIDER_TIMEOUT");
    emit providerErrorOccurred(providerError);
}

void StreamingTransport::recordSend(const qint64 bytes)
{
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    if (m_lastSendAtMs > 0 && now >= m_lastSendAtMs)
    {
        m_sendIntervalTotalMs += now - m_lastSendAtMs;
        ++m_sendIntervalCount;
        m_diagnostics.averageSendIntervalMs =
            static_cast<double>(m_sendIntervalTotalMs) / static_cast<double>(qMax<quint64>(quint64(1), m_sendIntervalCount));
    }
    m_lastSendAtMs = now;
    ++m_diagnostics.framesSent;
    ++m_diagnostics.messagesSent;
    m_diagnostics.bytesSent += static_cast<quint64>(qMax<qint64>(0, bytes));
    emit diagnosticsChanged(m_diagnostics);
}

void StreamingTransport::recordReceive(const qint64 bytes)
{
    ++m_diagnostics.messagesReceived;
    m_diagnostics.bytesReceived += static_cast<quint64>(qMax<qint64>(0, bytes));
    emit diagnosticsChanged(m_diagnostics);
}
