#pragma once

#include <QByteArray>
#include <QDateTime>
#include <QHash>
#include <QJsonObject>
#include <QMetaType>
#include <QObject>
#include <QQueue>
#include <QSet>
#include <QString>
#include <QStringList>

#include "context/quest_help_flow.h"
#include "context/game_profile_manager.h"
#include "context/game_registry.h"
#include "context/quest_objective_extractor.h"
#include "core/openai_model_config.h"
#include "core/types.h"
#include "translation/gaming_context_engine.h"
#include "translation/proper_noun_engine.h"
#include "translation/translation_context_builder.h"

enum class QuestHelpFailureReason
{
    None,
    InsufficientContext,
    MissingApiKey,
    NetworkError,
    Timeout,
    EmptyResponse,
    InvalidResponse
};
Q_DECLARE_METATYPE(QuestHelpFailureReason)

enum class QuestHelpResultMode
{
    None,
    FullStructuredSuccess,
    PartialStructuredSuccess,
    GroundedFallbackSuccess,
    HardFailure
};
Q_DECLARE_METATYPE(QuestHelpResultMode)

struct QuestHelpRequest
{
    QString requestId;
    QString cacheKey;
    QString questStableSignature;
    QString questSignature;
    QString gameId;
    QString gameTitle;
    QByteArray questScreenImagePng;
    QString questScreenImageHash;
    QString visualFingerprint;
    QString weakSelectedQuestTitleHint;
    QString weakSelectedLocationHint;
    QString weakCurrentObjectiveHint;
    QString weakDescriptionHint;
    QString provisionalQuestSignature;
    QString visibleTextHint;
    QString questTitle;
    QString objectiveText;
    QString locationText;
    QString descriptionText;
    QString extractionMode;
    QString sourceRegionFamily;
    QString screenMode;
    QStringList regionIds;
    QStringList contextLines;
    qint64 ocrGeneration = 0;
    int ocrQualityScore = 0;
    QDateTime ocrCapturedAt;
    QString model = desiredOpenAiTextModel();
    int timeoutMs = 12000;
    bool autoTriggered = false;
};
Q_DECLARE_METATYPE(QuestHelpRequest)

struct QuestHelpResult
{
    QString requestId;
    QString cacheKey;
    QString questStableSignature;
    QString questSignature;
    QString gameId;
    QString gameTitle;
    QString questTitle;
    QString objectiveText;
    QString locationText;
    QString descriptionText;
    QString selectedQuestTitle;
    QString selectedLocation;
    QString selectedObjective;
    QString selectedDescription;
    bool success = false;
    bool fromCache = false;
    bool usedGroundedFallback = false;
    bool autoTriggered = false;
    QuestHelpResultMode resultMode = QuestHelpResultMode::None;
    QuestHelpQualityTier qualityTier = QuestHelpQualityTier::None;
    QuestHelpFailureReason failureReason = QuestHelpFailureReason::None;
    QString questTitleArabic;
    QString currentObjectiveArabic;
    QString shortExplanationArabic;
    QString briefContextArabic;
    QString nextStepArabic;
    QString destinationOrTargetArabic;
    QString locationArabic;
    QString descriptionArabic;
    QString visibleSourceSummary;
    QString confidence;
    QString explanationText;
    QString explanationConfidence;
    QStringList explanationQualitySignals;
    QString rawModelText;
    QString error;
    QString structuredFailureReason;
    QString structuredFailureDetail;
    bool usedRecoveryMode = false;
    QStringList recoveryFieldsFound;
    QDateTime completedAt;
};
Q_DECLARE_METATYPE(QuestHelpResult)

class QNetworkAccessManager;
class QNetworkReply;
class QTimer;
class OpenAiTranslator;

class QuestHelpClient final : public QObject
{
    Q_OBJECT

public:
    explicit QuestHelpClient(QObject *parent = nullptr);

public slots:
    void setApiKey(const QString &apiKey);
    void setModel(const QString &model);
    void requestQuestHelp(const QuestHelpRequest &request);
    void abortAll();

signals:
    void questHelpGenerated(const QuestHelpResult &result);

private:
    struct PendingReply
    {
        QuestHelpRequest request;
        QNetworkReply *reply = nullptr;
        QTimer *timer = nullptr;
        bool timedOut = false;
    };

    struct PendingFieldTranslation
    {
        QString questRequestId;
        QString fieldName;
        PreparedTranslationContext context;
        bool primary = false;
    };

    struct PendingTranslationBatch
    {
        QuestHelpRequest request;
        QuestHelpResult visionResult;
        QString qualityTier;
        QSet<QString> pendingRequestIds;
        QHash<QString, QString> translatedFields;
        QHash<QString, QString> fieldFailures;
    };

    void ensureNetwork();
    void processNext();
    QByteArray buildRequestBody(const QuestHelpRequest &request) const;
    QString buildPrompt(const QuestHelpRequest &request) const;
    QuestHelpResult parseVisionReply(const QuestHelpRequest &request,
                                     QNetworkReply *reply,
                                     bool timedOut) const;
    QuestHelpResult parseReply(const QuestHelpRequest &request,
                               QNetworkReply *reply,
                               bool timedOut) const;
    bool enqueueTranslationStage(const QuestHelpRequest &request, const QuestHelpResult &visionResult);
    TranslationRequest buildQuestTranslationRequest(const QuestHelpRequest &request,
                                                    const QuestHelpResult &visionResult,
                                                    const QString &fieldName,
                                                    const QString &sourceText,
                                                    PendingFieldTranslation *field);
    GameContextSnapshot buildGameContextSnapshot(const QuestHelpRequest &request);
    void handleQuestTranslationReady(const TranslationResult &translationResult);
    void finishTranslationBatch(const QString &questRequestId);
    void failTranslationBatch(const QString &questRequestId, const QString &reason);
    QString extractText(const QJsonObject &root, QString *errorMessage, QString *statusDetail) const;
    QString normalizedJsonText(QString text) const;
    bool isAnchorEchoValid(const QString &expected, const QString &echo) const;
    QString normalizedModel() const;
    void transitionRequestState(const QString &requestId,
                                QuestHelpFlowState state,
                                const QString &event,
                                const QString &reason = QString(),
                                const QString &cacheKey = QString(),
                                const QString &gameId = QString(),
                                const QString &layout = QString()) const;

    QString m_apiKey;
    QString m_model = desiredOpenAiTextModel();
    bool m_busy = false;
    QQueue<QuestHelpRequest> m_queue;
    PendingReply m_pending;
    QNetworkAccessManager *m_network = nullptr;
    OpenAiTranslator *m_translator = nullptr;
    GamingContextEngine m_contextEngine;
    ProperNounEngine m_properNounEngine;
    TranslationContextBuilder m_translationContextBuilder;
    GameRegistry m_gameRegistry;
    GameProfileManager m_profileManager;
    QHash<QString, PendingFieldTranslation> m_pendingFieldTranslations;
    QHash<QString, PendingTranslationBatch> m_pendingTranslationBatches;
    mutable QHash<QString, QuestHelpFlowState> m_requestStates;

    static constexpr int MaxQueueDepth = 3;
};
