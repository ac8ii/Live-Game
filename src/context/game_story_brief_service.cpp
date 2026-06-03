#include "context/game_story_brief_service.h"

#include <QMetaObject>
#include <QTimer>
#include <QUuid>

#include "core/openai_model_config.h"
#include "core/utility.h"

namespace
{

QString defaultStoryBriefModel()
{
    return activeOpenAiTextModelOrDesired();
}

}

GameStoryBriefService::GameStoryBriefService(QObject *parent)
    : QObject(parent)
{
    qRegisterMetaType<GameStoryBriefFailureReason>();
    qRegisterMetaType<GameStoryBriefRequest>();
    qRegisterMetaType<GameStoryBriefResult>();
}

GameStoryBriefService::~GameStoryBriefService()
{
    stop();
}

bool GameStoryBriefService::isAvailable() const
{
    return !m_apiKey.trimmed().isEmpty();
}

QString GameStoryBriefService::requestBrief(const QString &gameId, const QString &gameTitle)
{
    GameStoryBriefResult result;
    result.requestId = QUuid::createUuid().toString(QUuid::WithoutBraces);
    result.gameId = gameId.trimmed();
    result.gameTitle = gameTitle.trimmed();
    result.cacheKey = cacheKeyForGame(result.gameId, result.gameTitle);
    result.completedAt = QDateTime::currentDateTimeUtc();

    if (result.gameTitle.isEmpty() || result.cacheKey.isEmpty())
    {
        result.failureReason = GameStoryBriefFailureReason::InvalidResponse;
        result.error = QStringLiteral("missing_game_identity");
        emitImmediateResult(result);
        return result.requestId;
    }

    const auto cachedIt = m_cache.constFind(result.cacheKey);
    if (cachedIt != m_cache.cend())
    {
        GameStoryBriefResult cached = cachedIt.value();
        cached.requestId = result.requestId;
        cached.fromCache = true;
        emitImmediateResult(cached);
        return cached.requestId;
    }

    if (!isAvailable())
    {
        result.failureReason = GameStoryBriefFailureReason::MissingApiKey;
        result.error = QStringLiteral("missing_api_key");
        emitImmediateResult(result);
        return result.requestId;
    }

    ensureWorkerStarted();

    QStringList &waiters = m_waitingRequestIds[result.cacheKey];
    waiters.append(result.requestId);

    if (m_inFlightCacheKeys.contains(result.cacheKey))
    {
        return result.requestId;
    }

    m_inFlightCacheKeys.insert(result.cacheKey);

    GameStoryBriefRequest request;
    request.requestId = result.requestId;
    request.cacheKey = result.cacheKey;
    request.gameId = result.gameId;
    request.gameTitle = result.gameTitle;
    request.model = m_model;
    emit requestBriefRequested(request);

    return result.requestId;
}

bool GameStoryBriefService::hasCachedBrief(const QString &gameId, const QString &gameTitle) const
{
    return m_cache.contains(cacheKeyForGame(gameId, gameTitle));
}

GameStoryBriefResult GameStoryBriefService::cachedBrief(const QString &gameId, const QString &gameTitle) const
{
    return m_cache.value(cacheKeyForGame(gameId, gameTitle));
}

void GameStoryBriefService::setApiKey(const QString &apiKey)
{
    m_apiKey = apiKey.trimmed();
    ensureWorkerStarted();
    emit setApiKeyRequested(m_apiKey);
}

void GameStoryBriefService::setModel(const QString &model)
{
    m_model = normalizedModel(model);
    ensureWorkerStarted();
    emit setModelRequested(m_model);
}

void GameStoryBriefService::stop()
{
    m_waitingRequestIds.clear();
    m_inFlightCacheKeys.clear();

    if (m_client != nullptr && m_workerThread.isRunning())
    {
        QMetaObject::invokeMethod(m_client, &GameStoryBriefClient::abortAll, Qt::BlockingQueuedConnection);
    }

    if (m_workerThread.isRunning())
    {
        m_workerThread.quit();
        m_workerThread.wait();
    }

    m_client = nullptr;
}

void GameStoryBriefService::handleClientResult(const GameStoryBriefResult &result)
{
    m_inFlightCacheKeys.remove(result.cacheKey);

    if (result.success)
    {
        m_cache.insert(result.cacheKey, result);
    }

    const QStringList requestIds = m_waitingRequestIds.take(result.cacheKey);
    if (requestIds.isEmpty())
    {
        emit briefReady(result);
        return;
    }

    for (const QString &requestId : requestIds)
    {
        GameStoryBriefResult dispatched = result;
        dispatched.requestId = requestId;
        emit briefReady(dispatched);
    }
}

void GameStoryBriefService::ensureWorkerStarted()
{
    if (m_client != nullptr)
    {
        return;
    }

    m_client = new GameStoryBriefClient();
    m_client->moveToThread(&m_workerThread);

    connect(&m_workerThread, &QThread::finished, m_client, &QObject::deleteLater);
    connect(m_client, &QObject::destroyed, this, [this]() {
        m_client = nullptr;
    });

    connect(this,
            &GameStoryBriefService::setApiKeyRequested,
            m_client,
            &GameStoryBriefClient::setApiKey,
            Qt::QueuedConnection);
    connect(this,
            &GameStoryBriefService::setModelRequested,
            m_client,
            &GameStoryBriefClient::setModel,
            Qt::QueuedConnection);
    connect(this,
            &GameStoryBriefService::requestBriefRequested,
            m_client,
            &GameStoryBriefClient::requestBrief,
            Qt::QueuedConnection);
    connect(this,
            &GameStoryBriefService::abortAllRequested,
            m_client,
            &GameStoryBriefClient::abortAll,
            Qt::QueuedConnection);

    connect(m_client,
            &GameStoryBriefClient::briefGenerated,
            this,
            &GameStoryBriefService::handleClientResult,
            Qt::QueuedConnection);

    m_workerThread.setObjectName(QStringLiteral("GameStoryBriefWorker"));
    m_workerThread.start();

    emit setApiKeyRequested(m_apiKey);
    emit setModelRequested(m_model);
}

QString GameStoryBriefService::cacheKeyForGame(const QString &gameId, const QString &gameTitle) const
{
    const QString normalizedGameId = Utility::normalizeComparableText(gameId);
    if (!normalizedGameId.isEmpty())
    {
        return QStringLiteral("game:%1").arg(normalizedGameId);
    }

    const QString normalizedTitle = Utility::normalizeComparableText(gameTitle);
    return normalizedTitle.isEmpty() ? QString() : QStringLiteral("title:%1").arg(normalizedTitle);
}

void GameStoryBriefService::emitImmediateResult(const GameStoryBriefResult &result)
{
    QTimer::singleShot(0, this, [this, result]() {
        emit briefReady(result);
    });
}

QString GameStoryBriefService::normalizedModel(const QString &model) const
{
    Q_UNUSED(model);
    return activeOpenAiTextModelOrDesired();
}
