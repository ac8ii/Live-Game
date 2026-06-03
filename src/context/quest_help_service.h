#pragma once

#include <QHash>
#include <QObject>
#include <QThread>

#include "context/quest_help_flow.h"
#include "context/quest_help_client.h"
#include "core/openai_model_config.h"

class QuestHelpService final : public QObject
{
    Q_OBJECT

public:
    explicit QuestHelpService(QObject *parent = nullptr);
    ~QuestHelpService() override;

    bool isAvailable() const;
    QString requestQuestHelp(const QuestOcrEvidence &evidence, const QStringList &contextLines);

public slots:
    void setApiKey(const QString &apiKey);
    void setModel(const QString &model);
    void stop();

signals:
    void setApiKeyRequested(const QString &apiKey);
    void setModelRequested(const QString &model);
    void requestQuestHelpRequested(const QuestHelpRequest &request);
    void abortAllRequested();

    void questHelpReady(const QuestHelpResult &result);

private slots:
    void handleClientResult(const QuestHelpResult &result);

private:
    struct InFlightRequest
    {
        QString requestId;
        QString reuseKey;
        QString cacheKey;
        QString questSignature;
        QString gameId;
        QString gameTitle;
        QString layout;
        QDateTime startedAt;
        int timeoutMs = 0;
    };

    void ensureWorkerStarted();
    void transitionRequestState(const QString &requestId,
                                QuestHelpFlowState state,
                                const QString &event,
                                const QString &reason = QString(),
                                const QString &cacheKey = QString(),
                                const QString &layout = QString(),
                                const QString &gameId = QString());
    QString requestIdForEvidence(const QuestOcrEvidence &evidence) const;
    QString sanitizedLocationText(const QString &locationText, const QString &objectiveText) const;
    QString reuseKeyForRequest(const QString &questSignature, const QString &cacheKey) const;
    void expireInflightRequests(const QDateTime &now);
    QString cacheKeyForEvidence(const QuestOcrEvidence &evidence, const QStringList &contextLines) const;
    QStringList normalizedContextLines(const QStringList &contextLines) const;
    void emitImmediateResult(const QuestHelpResult &result);
    QString normalizedModel(const QString &model) const;

    QThread m_workerThread;
    QuestHelpClient *m_client = nullptr;
    QString m_apiKey;
    QString m_model = desiredOpenAiTextModel();
    QHash<QString, QuestHelpFlowState> m_requestStates;
    QHash<QString, QuestHelpResult> m_cache;
    QHash<QString, QuestHelpResult> m_semanticCache;
    QHash<QString, QuestHelpResult> m_requestTemplates;
    QHash<QString, QStringList> m_waitingRequestIds;
    QHash<QString, InFlightRequest> m_inFlightRequests;
    QHash<QString, QString> m_inFlightReuseKeysByRequestId;

    static constexpr int InFlightTtlMs = 18000;
};
