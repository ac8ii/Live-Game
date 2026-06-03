#pragma once

#include <QDateTime>
#include <QHash>
#include <QJsonObject>
#include <QMetaType>
#include <QObject>
#include <QQueue>
#include <QSet>
#include <QString>
#include <QStringList>

enum class ContextAiTaskType
{
    IdentifyGame,
    ClassifyUnknownTerm,
    ResolveAmbiguity,
    ContextualRefineHint
};
Q_DECLARE_METATYPE(ContextAiTaskType)

struct ContextAiResponseMeta
{
    QString taskId;
    ContextAiTaskType type = ContextAiTaskType::IdentifyGame;
    quint64 sessionGeneration = 0;
    bool success = false;
    bool fromCache = false;
    bool timedOut = false;
    QString cacheKey;
    double confidence = 0.0;
    QString rationale;
    QString error;
    QDateTime completedAt;
};
Q_DECLARE_METATYPE(ContextAiResponseMeta)

struct IdentifyGameAiRequest
{
    QString taskId;
    quint64 sessionGeneration = 0;
    QString signatureKey;
    QString processName;
    QString windowTitle;
    QString normalizedSignature;
    QStringList candidateGameIds;
    QStringList candidateDisplayNames;
    int timeoutMs = 1800;
};
Q_DECLARE_METATYPE(IdentifyGameAiRequest)

struct IdentifyGameAiResult
{
    ContextAiResponseMeta meta;
    QString signatureKey;
    QString gameId;
    QString displayName;
};
Q_DECLARE_METATYPE(IdentifyGameAiResult)

struct UnknownTermClassificationRequest
{
    QString taskId;
    quint64 sessionGeneration = 0;
    QString gameId;
    QString gameDisplayName;
    QString term;
    QString surroundingText;
    QStringList protectedTerms;
    QStringList allowedLatinTerms;
    int sightings = 0;
    int timeoutMs = 1800;
};
Q_DECLARE_METATYPE(UnknownTermClassificationRequest)

struct UnknownTermClassificationResult
{
    ContextAiResponseMeta meta;
    QString gameId;
    QString term;
    QString category;
    QStringList protectedTerms;
    QStringList preserveTerms;
    QStringList allowedLatinTerms;
};
Q_DECLARE_METATYPE(UnknownTermClassificationResult)

struct ResolveAmbiguityRequest
{
    QString taskId;
    quint64 sessionGeneration = 0;
    QString gameId;
    QString gameDisplayName;
    QString ambiguityKey;
    QString sourceText;
    QString candidateText;
    QStringList terms;
    QStringList protectedTerms;
    QStringList allowedLatinTerms;
    int timeoutMs = 1800;
};
Q_DECLARE_METATYPE(ResolveAmbiguityRequest)

struct ResolveAmbiguityResult
{
    ContextAiResponseMeta meta;
    QString gameId;
    QString ambiguityKey;
    QString hint;
    QStringList protectedTerms;
    QStringList preserveTerms;
    QStringList allowedLatinTerms;
};
Q_DECLARE_METATYPE(ResolveAmbiguityResult)

struct ContextualRefineHintRequest
{
    QString taskId;
    quint64 sessionGeneration = 0;
    QString gameId;
    QString gameDisplayName;
    QString hintKey;
    QString sourceText;
    QString candidateText;
    QString ambiguityHint;
    QStringList protectedTerms;
    QStringList preserveTerms;
    QStringList allowedLatinTerms;
    int timeoutMs = 1800;
};
Q_DECLARE_METATYPE(ContextualRefineHintRequest)

struct ContextualRefineHintResult
{
    ContextAiResponseMeta meta;
    QString gameId;
    QString hintKey;
    QString hint;
    QStringList protectedTerms;
    QStringList preserveTerms;
    QStringList allowedLatinTerms;
};
Q_DECLARE_METATYPE(ContextualRefineHintResult)

class QNetworkAccessManager;
class QNetworkReply;
class QTimer;

class ContextAiClient final : public QObject
{
    Q_OBJECT

public:
    explicit ContextAiClient(QObject *parent = nullptr);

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
    void identifyGameResolved(const IdentifyGameAiResult &result);
    void unknownTermClassified(const UnknownTermClassificationResult &result);
    void ambiguityResolved(const ResolveAmbiguityResult &result);
    void contextualRefineHintReady(const ContextualRefineHintResult &result);

private:
    struct InternalTask
    {
        QString taskId;
        ContextAiTaskType type = ContextAiTaskType::IdentifyGame;
        quint64 sessionGeneration = 0;
        QString key;
        QString gameId;
        QString gameDisplayName;
        QString primaryText;
        QString secondaryText;
        QStringList terms;
        QStringList candidates;
        QStringList protectedTerms;
        QStringList preserveTerms;
        QStringList allowedLatinTerms;
        QString contextHint;
        int sightings = 0;
        int timeoutMs = 1800;
    };

    struct InternalResult
    {
        QString taskId;
        ContextAiTaskType type = ContextAiTaskType::IdentifyGame;
        bool success = false;
        bool fromCache = false;
        bool timedOut = false;
        QString cacheKey;
        QString gameId;
        QString displayName;
        QString normalizedTerm;
        QString category;
        QString resolvedText;
        QString rationale;
        double confidence = 0.0;
        QStringList protectedTerms;
        QStringList preserveTerms;
        QStringList allowedLatinTerms;
        QString error;
        QDateTime completedAt;
    };

    struct PendingReply
    {
        InternalTask task;
        QNetworkReply *reply = nullptr;
        QTimer *timer = nullptr;
        bool timedOut = false;
    };

    void ensureNetwork();
    void processNext();
    void enqueueTask(const InternalTask &task);
    InternalTask makeTask(const IdentifyGameAiRequest &request) const;
    InternalTask makeTask(const UnknownTermClassificationRequest &request) const;
    InternalTask makeTask(const ResolveAmbiguityRequest &request) const;
    InternalTask makeTask(const ContextualRefineHintRequest &request) const;
    QString buildCacheKey(const InternalTask &task) const;
    bool isWithinCooldown(const QString &cacheKey, ContextAiTaskType type) const;
    int cooldownMs(ContextAiTaskType type) const;
    qint64 cacheTtlMs(ContextAiTaskType type) const;
    QString buildUserPrompt(const InternalTask &task) const;
    QByteArray buildRequestBody(const InternalTask &task) const;
    InternalResult parseReply(const InternalTask &task, QNetworkReply *reply, bool timedOut) const;
    QString extractText(const QJsonObject &root, QString *errorMessage, QString *statusDetail) const;
    QString normalizedJsonText(QString text) const;
    InternalResult parseTaskPayload(const InternalTask &task, const QString &payloadText) const;
    void pruneCache();
    void pruneAttempts();
    void dispatchResult(const InternalTask &task, const InternalResult &result);
    void emitCachedResult(const InternalTask &task, const InternalResult &result);

    QString m_apiKey;
    quint64 m_sessionGeneration = 0;
    bool m_busy = false;
    QQueue<InternalTask> m_queue;
    PendingReply m_pending;
    QNetworkAccessManager *m_network = nullptr;
    QHash<QString, InternalResult> m_cache;
    QHash<QString, QDateTime> m_cacheInsertedAt;
    QHash<QString, QDateTime> m_lastAttempts;
    QSet<QString> m_pendingCacheKeys;
    static constexpr int MaxQueueDepth = 4;
    static constexpr int MaxCacheEntries = 48;
    static constexpr int MaxAttemptEntries = 96;
    static constexpr qint64 AttemptTtlMs = 30LL * 60LL * 1000LL;
};
