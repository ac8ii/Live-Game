#pragma once

#include <QByteArray>
#include <QHash>
#include <QJsonObject>
#include <QNetworkReply>
#include <QObject>
#include <QQueue>

#include "core/types.h"

class QNetworkAccessManager;
class QTimer;

class OpenAiTranslator final : public QObject
{
    Q_OBJECT

public:
    explicit OpenAiTranslator(QObject *parent = nullptr);

public slots:
    void setApiKey(const QString &apiKey);
    void enqueueRequest(const TranslationRequest &request);
    void abortAll();

#if LIVEGAME_ENABLE_PHASE1C_R2_PROBE_HOOK
public:
    QByteArray probeBuildRequestBody(const TranslationRequest &request) const;
#endif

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
        bool timedOut = false;
        qint64 firstResponseAtMs = 0;
        qint64 completedAtMs = 0;
    };

    void ensureNetwork();
    bool tryEnqueueRequest(TranslationRequest request, QString *reason = nullptr);
    void dropQueuedRequest(int index, const QString &reason);
    bool isSameLogicalChain(const TranslationRequest &left, const TranslationRequest &right) const;
    bool requestIsOlder(const TranslationRequest &candidate, const TranslationRequest &incoming) const;
    int evictionIndex(const TranslationRequest &incoming) const;
    bool canCoalesce(const TranslationRequest &left, const TranslationRequest &right) const;
    bool tryCoalesceQueuedFinal(TranslationRequest *request);
    int requestPriority(const TranslationRequest &request) const;
    int nextQueuedRequestIndex() const;
    bool finalRequestWaiting() const;
    bool previewSupersededByFinalAvailable(const TranslationRequest &preview) const;
    void abortOldestActivePreviewForFinal();
    bool isLivePreviewRequest(const TranslationRequest &request) const;
    bool livePreviewInFlight() const;
    int activeLivePreviewCountForEpoch(const QString &speechEpochId) const;
    QString activeLivePreviewRequestId() const;
    bool canStartPendingLivePreviewHedge(const TranslationRequest &pending,
                                         QString *oldRequestId = nullptr,
                                         qint64 *oldSequenceId = nullptr,
                                         qint64 *oldAgeMs = nullptr) const;
    void enqueueOrReplacePendingLivePreview(const TranslationRequest &request, const QString &routeReason);
    bool startPendingLivePreviewIfPossible(const QString &reason);
    void startLivePreviewRequest(const TranslationRequest &request, const QString &reason, qint64 pendingAgeMs = 0);
    void processQueue();
    void startRequest(const TranslationRequest &request);
    QByteArray buildRequestBody(const TranslationRequest &request) const;
    TranslationResult buildErrorResult(const TranslationRequest &request, const QString &message, int httpStatus = 0) const;
    TranslationResult parseReply(const TranslationRequest &request, QNetworkReply *reply, bool timedOut) const;
    QString extractText(const QJsonObject &root, QString *apiError, QString *statusDetail) const;
    QString normalizeOutput(QString text) const;

    QString m_apiKey;
    static constexpr int MaxConcurrentRequests = 2;
    static constexpr int MaxOutstandingRequests = 8;
    static constexpr int MaxCoalescedChunks = 4;
    static constexpr int MaxCoalescedSourceChars = 1200;
    static constexpr qint64 LivePreviewProviderSoftTimeoutMs = 2200;
    QQueue<TranslationRequest> m_queue;
    QHash<QString, PendingReply> m_activeReplies;
    bool m_hasPendingLivePreview = false;
    TranslationRequest m_pendingLivePreview;
    QNetworkAccessManager *m_network = nullptr;
};
