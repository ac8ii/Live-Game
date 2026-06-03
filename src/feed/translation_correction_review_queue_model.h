#pragma once

#include "feed/translation_correction_history_model.h"
#include "feed/translation_correction_model.h"

#include <QString>
#include <QVector>

class TranslationCorrectionReviewDecisionModel;
class TranslationCorrectionMemoryApprovalModel;
class TranslationCorrectionMemoryCandidateModel;

struct TranslationCorrectionReviewQueueItem
{
    QString reviewItemId;
    QString correctionId;
    QString feedEntryId;
    QString subtitleUnitId;
    QString logicalRequestId;
    QString currentStatus;
    QString reviewStateLabel;
    QString latestEventType;
    qint64 latestEventAtMs = 0;
    int eventCount = 0;
    bool hasSupersededHistory = false;
    QString sourceLanguage;
    QString targetLanguage;
    QString gameId;
    QString speakerId;
    QString profileId;
    QString profileKey;
    QString profileName;
    bool profileScopeKnown = false;
    QString sourceHash;
    QString originalTranslationHash;
    QString correctedTranslationHash;
    bool memoryCandidateEligible = false;
    QString memoryCandidateBlockedReason;
    QString reviewDecision = QStringLiteral("none");
    qint64 createdAtMs = 0;
    qint64 updatedAtMs = 0;
    bool active = false;
    bool blocked = false;
    bool rejected = false;
    bool archived = false;
    QString decisionId;
    QString reviewDecisionReason;
    qint64 reviewDecisionAtMs = 0;
    bool reviewDecisionBlocksMemoryCandidate = false;
    bool reviewDecisionMemoryCandidateMetadataOnly = true;
    int reviewDecisionConflictCount = 0;
    bool hasReviewDecision = false;
    QString phraseIdentityId;
    QString phraseScopeKey;
    bool phraseIdentityValid = false;
    QString phraseIdentityBlockedReason;
    QString approvalId;
    QString approvalState = QStringLiteral("none");
    QString approvalReason;
    qint64 approvalUpdatedAtMs = 0;
    qint64 approvalRevokedAtMs = 0;
    bool approvalBlocksMemoryCandidate = false;
    bool approvalMetadataOnly = true;
    int approvalConflictCount = 0;
    bool hasMemoryApproval = false;
    bool memoryApprovalCandidateAllowed = false;
    QString memoryCandidateId;
    QString memoryCandidateState = QStringLiteral("none");
    QString memoryCandidateReason;
    qint64 memoryCandidateUpdatedAtMs = 0;
    qint64 memoryCandidateRevokedAtMs = 0;
    qint64 memoryCandidateInvalidatedAtMs = 0;
    bool hasMemoryCandidate = false;
    bool memoryCandidateActive = false;
    bool memoryCandidateRevoked = false;
    bool memoryCandidateInvalidated = false;
    bool memoryCandidateMetadataOnly = true;
};

struct TranslationCorrectionReviewQueueSnapshot
{
    bool enabled = false;
    QString reason;
    int totalCount = 0;
    int activeCount = 0;
    int blockedCount = 0;
    int rejectedCount = 0;
    int archivedCount = 0;
    int supersededHistoryCount = 0;
    QVector<TranslationCorrectionReviewQueueItem> items;
};

class TranslationCorrectionReviewQueueModel final
{
public:
    TranslationCorrectionReviewQueueSnapshot buildSnapshot(
        const TranslationCorrectionModel &correctionModel,
        const TranslationCorrectionHistoryModel &historyModel,
        bool enabled) const;
    TranslationCorrectionReviewQueueSnapshot buildSnapshot(
        const TranslationCorrectionModel &correctionModel,
        const TranslationCorrectionHistoryModel &historyModel,
        const TranslationCorrectionReviewDecisionModel *decisionModel,
        bool enabled) const;
    TranslationCorrectionReviewQueueSnapshot buildSnapshot(
        const TranslationCorrectionModel &correctionModel,
        const TranslationCorrectionHistoryModel &historyModel,
        const TranslationCorrectionReviewDecisionModel *decisionModel,
        const TranslationCorrectionMemoryApprovalModel *approvalModel,
        bool enabled) const;
    TranslationCorrectionReviewQueueSnapshot buildSnapshot(
        const TranslationCorrectionModel &correctionModel,
        const TranslationCorrectionHistoryModel &historyModel,
        const TranslationCorrectionReviewDecisionModel *decisionModel,
        const TranslationCorrectionMemoryApprovalModel *approvalModel,
        const TranslationCorrectionMemoryCandidateModel *candidateModel,
        bool enabled) const;
};
