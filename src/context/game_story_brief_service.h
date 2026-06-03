#pragma once

#include <QHash>
#include <QObject>
#include <QSet>
#include <QStringList>
#include <QThread>

#include "core/openai_model_config.h"
#include "context/game_story_brief_client.h"

class GameStoryBriefService final : public QObject
{
    Q_OBJECT

public:
    explicit GameStoryBriefService(QObject *parent = nullptr);
    ~GameStoryBriefService() override;

    bool isAvailable() const;
    QString requestBrief(const QString &gameId, const QString &gameTitle);
    bool hasCachedBrief(const QString &gameId, const QString &gameTitle) const;
    GameStoryBriefResult cachedBrief(const QString &gameId, const QString &gameTitle) const;

public slots:
    void setApiKey(const QString &apiKey);
    void setModel(const QString &model);
    void stop();

signals:
    void setApiKeyRequested(const QString &apiKey);
    void setModelRequested(const QString &model);
    void requestBriefRequested(const GameStoryBriefRequest &request);
    void abortAllRequested();

    void briefReady(const GameStoryBriefResult &result);

private slots:
    void handleClientResult(const GameStoryBriefResult &result);

private:
    void ensureWorkerStarted();
    QString cacheKeyForGame(const QString &gameId, const QString &gameTitle) const;
    void emitImmediateResult(const GameStoryBriefResult &result);
    QString normalizedModel(const QString &model) const;

    QThread m_workerThread;
    GameStoryBriefClient *m_client = nullptr;
    QString m_apiKey;
    QString m_model = desiredOpenAiTextModel();
    QHash<QString, GameStoryBriefResult> m_cache;
    QHash<QString, QStringList> m_waitingRequestIds;
    QSet<QString> m_inFlightCacheKeys;
};
