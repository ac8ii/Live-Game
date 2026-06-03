#pragma once

#include <QHash>
#include <QNetworkReply>
#include <QQueue>

#include "visual/visual_text_extractor.h"

class QNetworkAccessManager;
class QTimer;

class OpenAiVisionTextExtractor final : public IVisualTextExtractor
{
    Q_OBJECT

public:
    explicit OpenAiVisionTextExtractor(QObject *parent = nullptr);

public slots:
    void setApiKey(const QString &apiKey) override;
    void extractText(const VisualTextExtractionRequest &request) override;
    void abortAll();

private:
    struct PendingReply
    {
        VisualTextExtractionRequest request;
        QNetworkReply *reply = nullptr;
        QTimer *timer = nullptr;
        bool timedOut = false;
    };

    void ensureNetwork();
    void processQueue();
    void startRequest(const VisualTextExtractionRequest &request);
    QByteArray buildRequestBody(const VisualTextExtractionRequest &request) const;
    VisualTextExtractionResult parseReply(const VisualTextExtractionRequest &request, QNetworkReply *reply, bool timedOut) const;
    VisualTextExtractionResult errorResult(const VisualTextExtractionRequest &request, const QString &reason) const;

    QString m_apiKey;
    QQueue<VisualTextExtractionRequest> m_queue;
    QHash<QString, PendingReply> m_active;
    QNetworkAccessManager *m_network = nullptr;
    static constexpr int MaxConcurrentRequests = 1;
    static constexpr int MaxQueuedRequests = 2;
};

