#pragma once

#include <QObject>
#include <QThread>

#include "context/context_ai_client.h"

class BackgroundIntelligenceService final : public QObject
{
    Q_OBJECT

public:
    explicit BackgroundIntelligenceService(QObject *parent = nullptr);
    ~BackgroundIntelligenceService() override;

    void start();
    void stop();
    bool isAvailable() const;

public slots:
    void setApiKey(const QString &apiKey);
    void setSessionGeneration(quint64 generation);
    void resetSession();
    void enqueueIdentifyGame(const IdentifyGameAiRequest &request);
    void enqueueUnknownTermClassification(const UnknownTermClassificationRequest &request);
    void enqueueAmbiguityResolution(const ResolveAmbiguityRequest &request);
    void enqueueContextualRefineHint(const ContextualRefineHintRequest &request);
    void abortAll();

signals:
    void setApiKeyRequested(const QString &apiKey);
    void setSessionGenerationRequested(quint64 generation);
    void resetSessionRequested();
    void enqueueIdentifyGameRequested(const IdentifyGameAiRequest &request);
    void enqueueUnknownTermClassificationRequested(const UnknownTermClassificationRequest &request);
    void enqueueAmbiguityResolutionRequested(const ResolveAmbiguityRequest &request);
    void enqueueContextualRefineHintRequested(const ContextualRefineHintRequest &request);
    void abortAllRequested();

    void identifyGameResolved(const IdentifyGameAiResult &result);
    void unknownTermClassified(const UnknownTermClassificationResult &result);
    void ambiguityResolved(const ResolveAmbiguityResult &result);
    void contextualRefineHintReady(const ContextualRefineHintResult &result);

private:
    void ensureWorkerStarted();

    QThread m_workerThread;
    ContextAiClient *m_client = nullptr;
    QString m_apiKey;
    quint64 m_sessionGeneration = 0;
};
