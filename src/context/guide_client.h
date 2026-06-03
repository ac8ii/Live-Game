#pragma once

#include <QObject>
#include <QQueue>

#include "core/openai_model_config.h"
#include "context/guide_types.h"

class QNetworkAccessManager;
class QNetworkReply;
class QTimer;

class UiGuideClient final : public QObject
{
    Q_OBJECT

public:
    explicit UiGuideClient(QObject *parent = nullptr);

public slots:
    void setApiKey(const QString &apiKey);
    void setModel(const QString &model);
    void requestAnalysis(const UiGuideAnalysisRequest &request);
    void abortAll();

signals:
    void analysisReady(const UiGuideAnalysisResult &result);

private:
    struct PendingReply
    {
        UiGuideAnalysisRequest request;
        QNetworkReply *reply = nullptr;
        QTimer *timer = nullptr;
        bool timedOut = false;
    };

    void ensureNetwork();
    void processNext();
    QByteArray buildRequestBody(const UiGuideAnalysisRequest &request) const;
    QString buildPrompt(const UiGuideAnalysisRequest &request) const;
    UiGuideAnalysisResult parseReply(const UiGuideAnalysisRequest &request,
                                     QNetworkReply *reply,
                                     bool timedOut) const;
    QString extractText(const QJsonObject &root, QString *errorMessage, QString *statusDetail) const;
    QString normalizedJsonText(QString text) const;
    QString normalizedModel(const UiGuideAnalysisRequest &request) const;
    UiGuideAnalysisResult makeErrorResult(const UiGuideAnalysisRequest &request,
                                          const QString &error,
                                          bool timedOut = false) const;

    QString m_apiKey;
    QString m_model = desiredOpenAiTextModel();
    bool m_busy = false;
    QQueue<UiGuideAnalysisRequest> m_queue;
    PendingReply m_pending;
    QNetworkAccessManager *m_network = nullptr;

    static constexpr int MaxQueueDepth = 2;
};
