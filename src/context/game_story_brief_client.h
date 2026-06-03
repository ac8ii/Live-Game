#pragma once

#include <QByteArray>
#include <QDateTime>
#include <QJsonObject>
#include <QMetaType>
#include <QObject>
#include <QQueue>
#include <QString>

#include "core/openai_model_config.h"

enum class GameStoryBriefFailureReason
{
    None,
    MissingApiKey,
    NetworkError,
    Timeout,
    EmptyResponse,
    InvalidResponse
};
Q_DECLARE_METATYPE(GameStoryBriefFailureReason)

struct GameStoryBriefRequest
{
    QString requestId;
    QString cacheKey;
    QString gameId;
    QString gameTitle;
    QString model = desiredOpenAiTextModel();
    int timeoutMs = 14000;
};
Q_DECLARE_METATYPE(GameStoryBriefRequest)

struct GameStoryBriefResult
{
    QString requestId;
    QString cacheKey;
    QString gameId;
    QString gameTitle;
    bool success = false;
    bool fromCache = false;
    GameStoryBriefFailureReason failureReason = GameStoryBriefFailureReason::None;
    QString briefText;
    QString error;
    QDateTime completedAt;
};
Q_DECLARE_METATYPE(GameStoryBriefResult)

class QNetworkAccessManager;
class QNetworkReply;
class QTimer;

class GameStoryBriefClient final : public QObject
{
    Q_OBJECT

public:
    explicit GameStoryBriefClient(QObject *parent = nullptr);

public slots:
    void setApiKey(const QString &apiKey);
    void setModel(const QString &model);
    void requestBrief(const GameStoryBriefRequest &request);
    void abortAll();

signals:
    void briefGenerated(const GameStoryBriefResult &result);

private:
    struct PendingReply
    {
        GameStoryBriefRequest request;
        QNetworkReply *reply = nullptr;
        QTimer *timer = nullptr;
        bool timedOut = false;
    };

    void ensureNetwork();
    void processNext();
    QByteArray buildRequestBody(const GameStoryBriefRequest &request) const;
    QString buildPrompt(const GameStoryBriefRequest &request) const;
    GameStoryBriefResult parseReply(const GameStoryBriefRequest &request,
                                    QNetworkReply *reply,
                                    bool timedOut) const;
    QString extractText(const QJsonObject &root, QString *errorMessage, QString *statusDetail) const;
    QString normalizedJsonText(QString text) const;
    bool isBriefUsable(const QString &brief, const QString &gameTitle = QString()) const;
    QString normalizedModel() const;

    QString m_apiKey;
    QString m_model = desiredOpenAiTextModel();
    bool m_busy = false;
    QQueue<GameStoryBriefRequest> m_queue;
    PendingReply m_pending;
    QNetworkAccessManager *m_network = nullptr;

    static constexpr int MaxQueueDepth = 3;
};
