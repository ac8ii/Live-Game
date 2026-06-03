#pragma once

#include <QJsonObject>
#include <QNetworkReply>
#include <QObject>
#include <QQueue>

#include "core/types.h"

class QNetworkAccessManager;
class QTimer;

class GeminiArabicRefiner final : public QObject
{
    Q_OBJECT

public:
    explicit GeminiArabicRefiner(QObject *parent = nullptr);

public slots:
    void setApiKey(const QString &apiKey);
    void enqueueRequest(const ArabicRefinementRequest &request);
    void abortAll();

signals:
    void refinementReady(const ArabicRefinementResult &result);
    void requestDropped(const QueueDropEvent &event);

private:
    struct PendingReply
    {
        ArabicRefinementRequest request;
        QNetworkReply *reply = nullptr;
        QTimer *timer = nullptr;
    };

    void ensureNetwork();
    bool tryEnqueueRequest(const ArabicRefinementRequest &request, QString *reason = nullptr);
    void processNext();
    QByteArray buildRequestBody(const ArabicRefinementRequest &request) const;
    ArabicRefinementResult buildErrorResult(const ArabicRefinementRequest &request, const QString &message, int httpStatus = 0) const;
    ArabicRefinementResult parseReply(const ArabicRefinementRequest &request, QNetworkReply *reply) const;
    QString extractText(const QJsonObject &root, QString *apiError, QString *finishReason) const;
    QString normalizeOutput(QString text) const;

    QString m_apiKey;
    static constexpr int MaxQueueDepth = 3;
    bool m_busy = false;
    QQueue<ArabicRefinementRequest> m_queue;
    PendingReply m_pending;
    QNetworkAccessManager *m_network = nullptr;
};
