#pragma once

#include <QNetworkReply>
#include <QObject>
#include <QQueue>

#include "core/types.h"

class QNetworkAccessManager;
class QTimer;

class GeminiTranslator final : public QObject
{
    Q_OBJECT

public:
    explicit GeminiTranslator(QObject *parent = nullptr);

public slots:
    void setApiKey(const QString &apiKey);
    void enqueueRequest(const TranslationRequest &request);
    void abortAll();

signals:
    void translationReady(const TranslationResult &result);
    void stateChanged(ServiceState state, const QString &detail);
    void requestDropped(const QueueDropEvent &event);

private:
    struct PendingReply
    {
        TranslationRequest request;
        QNetworkReply *reply = nullptr;
        QTimer *timer = nullptr;
    };

    void ensureNetwork();
    bool tryEnqueueRequest(const TranslationRequest &request, QString *reason = nullptr);
    void processNext();
    QByteArray buildRequestBody(const TranslationRequest &request) const;
    TranslationResult buildErrorResult(const TranslationRequest &request, const QString &message, int httpStatus = 0) const;
    TranslationResult parseReply(const TranslationRequest &request, QNetworkReply *reply) const;
    QString extractText(const QJsonObject &root, QString *apiError, QString *finishReason) const;

    QString m_apiKey;
    static constexpr int MaxQueueDepth = 5;
    bool m_busy = false;
    QQueue<TranslationRequest> m_queue;
    PendingReply m_pending;
    QNetworkAccessManager *m_network = nullptr;
};
