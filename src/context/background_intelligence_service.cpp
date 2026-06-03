#include "context/background_intelligence_service.h"

#include <QMetaObject>

BackgroundIntelligenceService::BackgroundIntelligenceService(QObject *parent)
    : QObject(parent)
{
}

BackgroundIntelligenceService::~BackgroundIntelligenceService()
{
    stop();
}

void BackgroundIntelligenceService::start()
{
    ensureWorkerStarted();
}

void BackgroundIntelligenceService::stop()
{
    if (m_client != nullptr && m_workerThread.isRunning())
    {
        QMetaObject::invokeMethod(m_client, &ContextAiClient::abortAll, Qt::BlockingQueuedConnection);
        QMetaObject::invokeMethod(m_client, &ContextAiClient::resetSession, Qt::BlockingQueuedConnection);
    }

    if (m_workerThread.isRunning())
    {
        m_workerThread.quit();
        m_workerThread.wait();
    }

    m_client = nullptr;
}

bool BackgroundIntelligenceService::isAvailable() const
{
    return !m_apiKey.trimmed().isEmpty();
}

void BackgroundIntelligenceService::setApiKey(const QString &apiKey)
{
    m_apiKey = apiKey.trimmed();
    ensureWorkerStarted();
    emit setApiKeyRequested(m_apiKey);
}

void BackgroundIntelligenceService::setSessionGeneration(const quint64 generation)
{
    m_sessionGeneration = generation;
    ensureWorkerStarted();
    emit setSessionGenerationRequested(m_sessionGeneration);
}

void BackgroundIntelligenceService::resetSession()
{
    ensureWorkerStarted();
    emit resetSessionRequested();
}

void BackgroundIntelligenceService::enqueueIdentifyGame(const IdentifyGameAiRequest &request)
{
    ensureWorkerStarted();
    emit enqueueIdentifyGameRequested(request);
}

void BackgroundIntelligenceService::enqueueUnknownTermClassification(const UnknownTermClassificationRequest &request)
{
    ensureWorkerStarted();
    emit enqueueUnknownTermClassificationRequested(request);
}

void BackgroundIntelligenceService::enqueueAmbiguityResolution(const ResolveAmbiguityRequest &request)
{
    ensureWorkerStarted();
    emit enqueueAmbiguityResolutionRequested(request);
}

void BackgroundIntelligenceService::enqueueContextualRefineHint(const ContextualRefineHintRequest &request)
{
    ensureWorkerStarted();
    emit enqueueContextualRefineHintRequested(request);
}

void BackgroundIntelligenceService::abortAll()
{
    if (m_client == nullptr)
    {
        return;
    }

    emit abortAllRequested();
}

void BackgroundIntelligenceService::ensureWorkerStarted()
{
    if (m_client != nullptr)
    {
        return;
    }

    m_client = new ContextAiClient();
    m_client->moveToThread(&m_workerThread);

    connect(&m_workerThread, &QThread::finished, m_client, &QObject::deleteLater);
    connect(m_client, &QObject::destroyed, this, [this]() {
        m_client = nullptr;
    });

    connect(this,
            &BackgroundIntelligenceService::setApiKeyRequested,
            m_client,
            &ContextAiClient::setApiKey,
            Qt::QueuedConnection);
    connect(this,
            &BackgroundIntelligenceService::setSessionGenerationRequested,
            m_client,
            &ContextAiClient::setSessionGeneration,
            Qt::QueuedConnection);
    connect(this,
            &BackgroundIntelligenceService::resetSessionRequested,
            m_client,
            &ContextAiClient::resetSession,
            Qt::QueuedConnection);
    connect(this,
            &BackgroundIntelligenceService::enqueueIdentifyGameRequested,
            m_client,
            &ContextAiClient::enqueueIdentifyGame,
            Qt::QueuedConnection);
    connect(this,
            &BackgroundIntelligenceService::enqueueUnknownTermClassificationRequested,
            m_client,
            &ContextAiClient::enqueueUnknownTermClassification,
            Qt::QueuedConnection);
    connect(this,
            &BackgroundIntelligenceService::enqueueAmbiguityResolutionRequested,
            m_client,
            &ContextAiClient::enqueueAmbiguityResolution,
            Qt::QueuedConnection);
    connect(this,
            &BackgroundIntelligenceService::enqueueContextualRefineHintRequested,
            m_client,
            &ContextAiClient::enqueueContextualRefineHint,
            Qt::QueuedConnection);
    connect(this,
            &BackgroundIntelligenceService::abortAllRequested,
            m_client,
            &ContextAiClient::abortAll,
            Qt::QueuedConnection);

    connect(m_client,
            &ContextAiClient::identifyGameResolved,
            this,
            &BackgroundIntelligenceService::identifyGameResolved,
            Qt::QueuedConnection);
    connect(m_client,
            &ContextAiClient::unknownTermClassified,
            this,
            &BackgroundIntelligenceService::unknownTermClassified,
            Qt::QueuedConnection);
    connect(m_client,
            &ContextAiClient::ambiguityResolved,
            this,
            &BackgroundIntelligenceService::ambiguityResolved,
            Qt::QueuedConnection);
    connect(m_client,
            &ContextAiClient::contextualRefineHintReady,
            this,
            &BackgroundIntelligenceService::contextualRefineHintReady,
            Qt::QueuedConnection);

    m_workerThread.setObjectName(QStringLiteral("BackgroundIntelligenceWorker"));
    m_workerThread.start();

    emit setApiKeyRequested(m_apiKey);
    emit setSessionGenerationRequested(m_sessionGeneration);
}
