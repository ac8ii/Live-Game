#include "feed/translation_correction_review_queue_model.h"

#include "core/logging.h"
#include "core/pipeline_diagnostics.h"
#include "feed/translation_correction_memory_approval_model.h"
#include "feed/translation_correction_memory_candidate_model.h"
#include "feed/translation_correction_phrase_identity_model.h"
#include "feed/translation_correction_review_decision_model.h"
#include "feed/translation_correction_review_model.h"

#include <QCryptographicHash>
#include <QJsonObject>

#include <algorithm>

namespace
{
QString sha256Hex(const QString &value)
{
    return QString::fromLatin1(QCryptographicHash::hash(value.toUtf8(), QCryptographicHash::Sha256).toHex());
}

QString firstIdentityFor(const TranslationCorrectionEntry &correction)
{
    if (!correction.correctionId.trimmed().isEmpty())
    {
        return correction.correctionId.trimmed();
    }
    if (!correction.feedEntryId.trimmed().isEmpty())
    {
        return correction.feedEntryId.trimmed();
    }
    if (!correction.subtitleUnitId.trimmed().isEmpty())
    {
        return correction.subtitleUnitId.trimmed();
    }
    return correction.logicalRequestId.trimmed();
}

QString makeReviewItemId(const TranslationCorrectionEntry &correction)
{
    const QString identity = firstIdentityFor(correction);
    if (identity.isEmpty())
    {
        return {};
    }
    return QStringLiteral("correction-review:%1").arg(sha256Hex(identity.toCaseFolded()).left(16));
}

bool hasReviewIdentity(const TranslationCorrectionEntry &correction)
{
    return !correction.feedEntryId.trimmed().isEmpty()
        || !correction.subtitleUnitId.trimmed().isEmpty()
        || !correction.logicalRequestId.trimmed().isEmpty()
        || !correction.normalizedSourceHash.trimmed().isEmpty();
}

qint64 sortTimestampFor(const TranslationCorrectionReviewQueueItem &item)
{
    return std::max(item.updatedAtMs, item.latestEventAtMs);
}

void logQueueEvent(const QString &eventName,
                   const TranslationCorrectionReviewQueueSnapshot &snapshot,
                   const TranslationCorrectionReviewQueueItem *item,
                   const QString &reason)
{
    QJsonObject fields;
    fields.insert(QStringLiteral("enabled"), snapshot.enabled);
    fields.insert(QStringLiteral("reason"), reason);
    fields.insert(QStringLiteral("totalCount"), snapshot.totalCount);
    fields.insert(QStringLiteral("activeCount"), snapshot.activeCount);
    fields.insert(QStringLiteral("blockedCount"), snapshot.blockedCount);
    fields.insert(QStringLiteral("rejectedCount"), snapshot.rejectedCount);
    fields.insert(QStringLiteral("archivedCount"), snapshot.archivedCount);
    fields.insert(QStringLiteral("supersededHistoryCount"), snapshot.supersededHistoryCount);
    fields.insert(QStringLiteral("fullTextLogged"), false);
    if (item != nullptr)
    {
        fields.insert(QStringLiteral("correctionId"), item->correctionId);
        fields.insert(QStringLiteral("feedEntryId"), item->feedEntryId);
        fields.insert(QStringLiteral("reviewItemId"), item->reviewItemId);
        fields.insert(QStringLiteral("currentStatus"), item->currentStatus);
        fields.insert(QStringLiteral("reviewStateLabel"), item->reviewStateLabel);
        fields.insert(QStringLiteral("memoryCandidateEligible"), item->memoryCandidateEligible);
        fields.insert(QStringLiteral("memoryCandidateBlockedReason"), item->memoryCandidateBlockedReason);
        fields.insert(QStringLiteral("decisionId"), item->decisionId);
        fields.insert(QStringLiteral("reviewDecision"), item->reviewDecision);
        fields.insert(QStringLiteral("hasReviewDecision"), item->hasReviewDecision);
        fields.insert(QStringLiteral("blocksMemoryCandidate"), item->reviewDecisionBlocksMemoryCandidate);
        fields.insert(QStringLiteral("memoryCandidateMetadataOnly"), item->reviewDecisionMemoryCandidateMetadataOnly);
        fields.insert(QStringLiteral("conflictCount"), item->reviewDecisionConflictCount);
        fields.insert(QStringLiteral("approvalId"), item->approvalId);
        fields.insert(QStringLiteral("approvalState"), item->approvalState);
        fields.insert(QStringLiteral("hasMemoryApproval"), item->hasMemoryApproval);
        fields.insert(QStringLiteral("approvalBlocksMemoryCandidate"), item->approvalBlocksMemoryCandidate);
        fields.insert(QStringLiteral("approvalMetadataOnly"), item->approvalMetadataOnly);
        fields.insert(QStringLiteral("memoryApprovalCandidateAllowed"), item->memoryApprovalCandidateAllowed);
        fields.insert(QStringLiteral("memoryCandidateId"), item->memoryCandidateId);
        fields.insert(QStringLiteral("memoryCandidateState"), item->memoryCandidateState);
        fields.insert(QStringLiteral("hasMemoryCandidate"), item->hasMemoryCandidate);
        fields.insert(QStringLiteral("memoryCandidateActive"), item->memoryCandidateActive);
        fields.insert(QStringLiteral("memoryCandidateMetadataOnly"), item->memoryCandidateMetadataOnly);
    }
    PipelineDiagnostics::logEvent(eventName, fields);

    QString message = QStringLiteral("%1 enabled=%2 reason=%3 totalCount=%4 activeCount=%5 blockedCount=%6 rejectedCount=%7 archivedCount=%8 supersededHistoryCount=%9 fullTextLogged=false")
        .arg(eventName,
             snapshot.enabled ? QStringLiteral("true") : QStringLiteral("false"),
             reason,
             QString::number(snapshot.totalCount),
             QString::number(snapshot.activeCount),
             QString::number(snapshot.blockedCount),
             QString::number(snapshot.rejectedCount),
             QString::number(snapshot.archivedCount),
             QString::number(snapshot.supersededHistoryCount));
    if (item != nullptr)
    {
        message += QStringLiteral(" correctionId=%1 feedEntryId=%2 reviewItemId=%3 currentStatus=%4 reviewStateLabel=%5 memoryCandidateEligible=%6 memoryCandidateBlockedReason=%7")
            .arg(item->correctionId.isEmpty() ? QStringLiteral("-") : item->correctionId,
                 item->feedEntryId.isEmpty() ? QStringLiteral("-") : item->feedEntryId,
                 item->reviewItemId.isEmpty() ? QStringLiteral("-") : item->reviewItemId,
                 item->currentStatus.isEmpty() ? QStringLiteral("-") : item->currentStatus,
                 item->reviewStateLabel.isEmpty() ? QStringLiteral("-") : item->reviewStateLabel,
                 item->memoryCandidateEligible ? QStringLiteral("true") : QStringLiteral("false"),
                 item->memoryCandidateBlockedReason.isEmpty() ? QStringLiteral("-") : item->memoryCandidateBlockedReason);
        if (item->hasReviewDecision)
        {
            message += QStringLiteral(" decisionId=%1 reviewDecision=%2 hasReviewDecision=true blocksMemoryCandidate=%3 memoryCandidateMetadataOnly=%4 conflictCount=%5")
                .arg(item->decisionId.isEmpty() ? QStringLiteral("-") : item->decisionId,
                     item->reviewDecision.isEmpty() ? QStringLiteral("-") : item->reviewDecision,
                     item->reviewDecisionBlocksMemoryCandidate ? QStringLiteral("true") : QStringLiteral("false"),
                     item->reviewDecisionMemoryCandidateMetadataOnly ? QStringLiteral("true") : QStringLiteral("false"),
                     QString::number(item->reviewDecisionConflictCount));
        }
        if (item->hasMemoryApproval)
        {
            message += QStringLiteral(" approvalId=%1 approvalState=%2 hasMemoryApproval=true approvalBlocksMemoryCandidate=%3 approvalMetadataOnly=%4 memoryApprovalCandidateAllowed=%5")
                .arg(item->approvalId.isEmpty() ? QStringLiteral("-") : item->approvalId,
                     item->approvalState.isEmpty() ? QStringLiteral("-") : item->approvalState,
                     item->approvalBlocksMemoryCandidate ? QStringLiteral("true") : QStringLiteral("false"),
                     item->approvalMetadataOnly ? QStringLiteral("true") : QStringLiteral("false"),
                     item->memoryApprovalCandidateAllowed ? QStringLiteral("true") : QStringLiteral("false"));
        }
        if (item->hasMemoryCandidate)
        {
            message += QStringLiteral(" memoryCandidateId=%1 memoryCandidateState=%2 hasMemoryCandidate=true memoryCandidateActive=%3 memoryCandidateMetadataOnly=%4")
                .arg(item->memoryCandidateId.isEmpty() ? QStringLiteral("-") : item->memoryCandidateId,
                     item->memoryCandidateState.isEmpty() ? QStringLiteral("-") : item->memoryCandidateState,
                     item->memoryCandidateActive ? QStringLiteral("true") : QStringLiteral("false"),
                     item->memoryCandidateMetadataOnly ? QStringLiteral("true") : QStringLiteral("false"));
        }
    }
    logInfo(QStringLiteral("TranslationCorrectionQueue"), message);
}

TranslationCorrectionReviewDecision decisionForItem(
    const TranslationCorrectionReviewDecisionModel *decisionModel,
    const TranslationCorrectionReviewQueueItem &item)
{
    if (decisionModel == nullptr)
    {
        return {};
    }
    TranslationCorrectionReviewDecision decision =
        decisionModel->decisionForReviewItem(item.reviewItemId);
    if (decision.decisionId.trimmed().isEmpty()
        && (decision.decision.trimmed().isEmpty()
            || decision.decision.trimmed().toCaseFolded() == QStringLiteral("none")))
    {
        decision = decisionModel->decisionForCorrection(item.correctionId);
    }
    return decision;
}

void joinDecision(TranslationCorrectionReviewQueueItem *item,
                  const TranslationCorrectionReviewDecision &decision,
                  int *joinedCount)
{
    if (item == nullptr)
    {
        return;
    }
    if (decision.decisionId.trimmed().isEmpty()
        && (decision.decision.trimmed().isEmpty()
            || decision.decision.trimmed().toCaseFolded() == QStringLiteral("none")))
    {
        return;
    }

    item->hasReviewDecision = true;
    item->decisionId = decision.decisionId;
    item->reviewDecision = decision.decision.trimmed().isEmpty()
        ? QStringLiteral("none")
        : decision.decision.trimmed().toCaseFolded();
    item->reviewDecisionReason = decision.reason;
    item->reviewDecisionAtMs = decision.updatedAtMs > 0 ? decision.updatedAtMs : decision.createdAtMs;
    item->reviewDecisionBlocksMemoryCandidate = decision.blocksMemoryCandidate;
    item->reviewDecisionMemoryCandidateMetadataOnly = decision.memoryCandidateMetadataOnly;
    item->reviewDecisionConflictCount = decision.conflictIds.size();
    if (item->reviewDecision == QStringLiteral("archived"))
    {
        item->archived = true;
        item->active = false;
        item->blocked = false;
    }
    if (item->reviewDecision == QStringLiteral("deleted")
        || item->reviewDecision == QStringLiteral("redacted"))
    {
        item->active = false;
        item->blocked = true;
        item->memoryCandidateEligible = false;
        item->memoryCandidateBlockedReason = item->reviewDecision == QStringLiteral("deleted")
            ? QStringLiteral("user_deleted_correction")
            : QStringLiteral("user_redacted_correction");
    }
    if (item->reviewDecision == QStringLiteral("blocked")
        || item->reviewDecision == QStringLiteral("memory_rejected"))
    {
        item->active = false;
        item->blocked = true;
    }
    if (joinedCount != nullptr)
    {
        ++(*joinedCount);
    }
}

void logDecisionJoinEvent(const QString &eventName,
                          const bool enabled,
                          const QString &reason,
                          const TranslationCorrectionReviewQueueItem *item,
                          const int joinedCount,
                          const int queueItemCount)
{
    QJsonObject fields;
    fields.insert(QStringLiteral("enabled"), enabled);
    fields.insert(QStringLiteral("reason"), reason);
    fields.insert(QStringLiteral("joinedCount"), joinedCount);
    fields.insert(QStringLiteral("queueItemCount"), queueItemCount);
    fields.insert(QStringLiteral("fullTextLogged"), false);
    if (item != nullptr)
    {
        fields.insert(QStringLiteral("decisionId"), item->decisionId);
        fields.insert(QStringLiteral("reviewItemId"), item->reviewItemId);
        fields.insert(QStringLiteral("correctionId"), item->correctionId);
        fields.insert(QStringLiteral("feedEntryId"), item->feedEntryId);
        fields.insert(QStringLiteral("reviewDecision"), item->reviewDecision);
        fields.insert(QStringLiteral("hasReviewDecision"), item->hasReviewDecision);
        fields.insert(QStringLiteral("blocksMemoryCandidate"), item->reviewDecisionBlocksMemoryCandidate);
        fields.insert(QStringLiteral("memoryCandidateMetadataOnly"), item->reviewDecisionMemoryCandidateMetadataOnly);
    }
    PipelineDiagnostics::logEvent(eventName, fields);

    QString message = QStringLiteral("%1 enabled=%2 reason=%3 joinedCount=%4 queueItemCount=%5 fullTextLogged=false")
        .arg(eventName,
             enabled ? QStringLiteral("true") : QStringLiteral("false"),
             reason,
             QString::number(joinedCount),
             QString::number(queueItemCount));
    if (item != nullptr)
    {
        message += QStringLiteral(" decisionId=%1 reviewItemId=%2 correctionId=%3 feedEntryId=%4 reviewDecision=%5 hasReviewDecision=%6 blocksMemoryCandidate=%7 memoryCandidateMetadataOnly=%8")
            .arg(item->decisionId.isEmpty() ? QStringLiteral("-") : item->decisionId,
                 item->reviewItemId.isEmpty() ? QStringLiteral("-") : item->reviewItemId,
                 item->correctionId.isEmpty() ? QStringLiteral("-") : item->correctionId,
                 item->feedEntryId.isEmpty() ? QStringLiteral("-") : item->feedEntryId,
                 item->reviewDecision.isEmpty() ? QStringLiteral("-") : item->reviewDecision,
                 item->hasReviewDecision ? QStringLiteral("true") : QStringLiteral("false"),
                 item->reviewDecisionBlocksMemoryCandidate ? QStringLiteral("true") : QStringLiteral("false"),
                 item->reviewDecisionMemoryCandidateMetadataOnly ? QStringLiteral("true") : QStringLiteral("false"));
    }
    logInfo(QStringLiteral("TranslationCorrectionQueue"), message);
}

TranslationCorrectionMemoryApproval approvalForItem(
    const TranslationCorrectionMemoryApprovalModel *approvalModel,
    const TranslationCorrectionReviewQueueItem &item)
{
    if (approvalModel == nullptr)
    {
        return {};
    }
    TranslationCorrectionMemoryApproval approval =
        approvalModel->approvalForReviewItemId(item.reviewItemId);
    if (approval.approvalId.trimmed().isEmpty())
    {
        approval = approvalModel->approvalForCorrectionId(item.correctionId);
    }
    return approval;
}

bool approvalStateBlocksMemoryCandidate(const TranslationCorrectionMemoryApprovalState state)
{
    return state == TranslationCorrectionMemoryApprovalState::RejectedForMemory
        || state == TranslationCorrectionMemoryApprovalState::Revoked
        || state == TranslationCorrectionMemoryApprovalState::Blocked;
}

bool hasQueueBlockerForApproval(const TranslationCorrectionReviewQueueItem &item)
{
    return !item.active
        || item.blocked
        || item.rejected
        || item.archived
        || item.reviewDecisionBlocksMemoryCandidate
        || !item.phraseIdentityBlockedReason.trimmed().isEmpty()
        || !item.memoryCandidateEligible
        || (!item.memoryCandidateBlockedReason.trimmed().isEmpty()
            && item.memoryCandidateBlockedReason != QStringLiteral("eligible_metadata_only"));
}

void markMissingApprovalBlock(TranslationCorrectionReviewQueueItem *item)
{
    if (item == nullptr)
    {
        return;
    }
    item->hasMemoryApproval = false;
    item->approvalState = QStringLiteral("none");
    item->approvalMetadataOnly = true;
    item->approvalBlocksMemoryCandidate = false;
    item->memoryApprovalCandidateAllowed = false;
    if (item->active
        && item->memoryCandidateEligible
        && (item->memoryCandidateBlockedReason.trimmed().isEmpty()
            || item->memoryCandidateBlockedReason == QStringLiteral("eligible_metadata_only")))
    {
        item->active = false;
        item->blocked = true;
        item->memoryCandidateEligible = false;
        item->memoryCandidateBlockedReason = QStringLiteral("missing_memory_approval");
    }
}

void joinApproval(TranslationCorrectionReviewQueueItem *item,
                  const TranslationCorrectionMemoryApproval &approval,
                  int *joinedCount)
{
    if (item == nullptr)
    {
        return;
    }
    if (approval.approvalId.trimmed().isEmpty()
        || approval.approvalState == TranslationCorrectionMemoryApprovalState::None)
    {
        markMissingApprovalBlock(item);
        return;
    }

    item->hasMemoryApproval = true;
    item->approvalId = approval.approvalId;
    item->approvalState = TranslationCorrectionMemoryApprovalModel::stateName(approval.approvalState);
    item->approvalReason = approval.approvalReason;
    item->approvalUpdatedAtMs = approval.updatedAtMs;
    item->approvalRevokedAtMs = approval.revokedAtMs;
    item->approvalMetadataOnly = approval.metadataOnly;
    item->approvalConflictCount = approval.conflictIds.size();
    item->approvalBlocksMemoryCandidate =
        !approval.metadataOnly || approvalStateBlocksMemoryCandidate(approval.approvalState);

    if (item->approvalBlocksMemoryCandidate)
    {
        item->active = false;
        item->blocked = true;
        item->memoryCandidateEligible = false;
        if (approval.approvalState == TranslationCorrectionMemoryApprovalState::RejectedForMemory)
        {
            item->memoryCandidateBlockedReason = QStringLiteral("memory_approval_rejected");
        }
        else if (approval.approvalState == TranslationCorrectionMemoryApprovalState::Revoked)
        {
            item->memoryCandidateBlockedReason = QStringLiteral("memory_approval_revoked");
        }
        else if (approval.approvalState == TranslationCorrectionMemoryApprovalState::Blocked)
        {
            item->memoryCandidateBlockedReason = QStringLiteral("memory_approval_blocked");
        }
        else
        {
            item->memoryCandidateBlockedReason = QStringLiteral("memory_approval_not_metadata_only");
        }
    }

    item->memoryApprovalCandidateAllowed =
        approval.approvalState == TranslationCorrectionMemoryApprovalState::ApprovedForMemoryCandidate
        && approval.metadataOnly
        && !item->approvalBlocksMemoryCandidate
        && !hasQueueBlockerForApproval(*item);

    if (joinedCount != nullptr)
    {
        ++(*joinedCount);
    }
}

void logApprovalJoinEvent(const QString &eventName,
                          const bool enabled,
                          const QString &reason,
                          const TranslationCorrectionReviewQueueItem *item,
                          const int joinedCount,
                          const int queueItemCount)
{
    QJsonObject fields;
    fields.insert(QStringLiteral("enabled"), enabled);
    fields.insert(QStringLiteral("reason"), reason);
    fields.insert(QStringLiteral("joinedCount"), joinedCount);
    fields.insert(QStringLiteral("queueItemCount"), queueItemCount);
    fields.insert(QStringLiteral("fullTextLogged"), false);
    if (item != nullptr)
    {
        fields.insert(QStringLiteral("approvalId"), item->approvalId);
        fields.insert(QStringLiteral("approvalState"), item->approvalState);
        fields.insert(QStringLiteral("reviewItemId"), item->reviewItemId);
        fields.insert(QStringLiteral("correctionId"), item->correctionId);
        fields.insert(QStringLiteral("feedEntryId"), item->feedEntryId);
        fields.insert(QStringLiteral("hasMemoryApproval"), item->hasMemoryApproval);
        fields.insert(QStringLiteral("approvalBlocksMemoryCandidate"), item->approvalBlocksMemoryCandidate);
        fields.insert(QStringLiteral("approvalMetadataOnly"), item->approvalMetadataOnly);
        fields.insert(QStringLiteral("memoryApprovalCandidateAllowed"), item->memoryApprovalCandidateAllowed);
    }
    PipelineDiagnostics::logEvent(eventName, fields);

    QString message = QStringLiteral("%1 enabled=%2 reason=%3 joinedCount=%4 queueItemCount=%5 fullTextLogged=false")
        .arg(eventName,
             enabled ? QStringLiteral("true") : QStringLiteral("false"),
             reason,
             QString::number(joinedCount),
             QString::number(queueItemCount));
    if (item != nullptr)
    {
        message += QStringLiteral(" approvalId=%1 approvalState=%2 reviewItemId=%3 correctionId=%4 feedEntryId=%5 hasMemoryApproval=%6 approvalBlocksMemoryCandidate=%7 approvalMetadataOnly=%8 memoryApprovalCandidateAllowed=%9")
            .arg(item->approvalId.isEmpty() ? QStringLiteral("-") : item->approvalId,
                 item->approvalState.isEmpty() ? QStringLiteral("-") : item->approvalState,
                 item->reviewItemId.isEmpty() ? QStringLiteral("-") : item->reviewItemId,
                 item->correctionId.isEmpty() ? QStringLiteral("-") : item->correctionId,
                 item->feedEntryId.isEmpty() ? QStringLiteral("-") : item->feedEntryId,
                 item->hasMemoryApproval ? QStringLiteral("true") : QStringLiteral("false"),
                 item->approvalBlocksMemoryCandidate ? QStringLiteral("true") : QStringLiteral("false"),
                 item->approvalMetadataOnly ? QStringLiteral("true") : QStringLiteral("false"),
                 item->memoryApprovalCandidateAllowed ? QStringLiteral("true") : QStringLiteral("false"));
    }
    logInfo(QStringLiteral("TranslationCorrectionQueue"), message);
}

TranslationCorrectionMemoryCandidate candidateForItem(
    const TranslationCorrectionMemoryCandidateModel *candidateModel,
    const TranslationCorrectionReviewQueueItem &item)
{
    if (candidateModel == nullptr)
    {
        return {};
    }
    TranslationCorrectionMemoryCandidate candidate =
        candidateModel->candidateForApprovalId(item.approvalId);
    if (candidate.candidateId.trimmed().isEmpty())
    {
        candidate = candidateModel->candidateForPhraseIdentityId(item.phraseIdentityId);
    }
    return candidate;
}

QString candidateBlockReason(const QString &state, const bool metadataOnly)
{
    if (!metadataOnly)
    {
        return QStringLiteral("memory_candidate_not_metadata_only");
    }
    if (state == QStringLiteral("revoked"))
    {
        return QStringLiteral("memory_candidate_revoked");
    }
    if (state == QStringLiteral("invalidated"))
    {
        return QStringLiteral("memory_candidate_invalidated");
    }
    if (state == QStringLiteral("blocked"))
    {
        return QStringLiteral("memory_candidate_blocked");
    }
    return {};
}

void joinCandidate(TranslationCorrectionReviewQueueItem *item,
                   const TranslationCorrectionMemoryCandidate &candidate,
                   int *joinedCount)
{
    if (item == nullptr || candidate.candidateId.trimmed().isEmpty())
    {
        return;
    }

    const QString state = candidate.candidateState.trimmed().toCaseFolded();
    item->hasMemoryCandidate = true;
    item->memoryCandidateId = candidate.candidateId;
    item->memoryCandidateState = state.isEmpty() ? QStringLiteral("none") : state;
    item->memoryCandidateReason = candidate.candidateReason;
    item->memoryCandidateUpdatedAtMs = candidate.updatedAtMs;
    item->memoryCandidateRevokedAtMs = candidate.revokedAtMs;
    item->memoryCandidateInvalidatedAtMs = candidate.invalidatedAtMs;
    item->memoryCandidateMetadataOnly = candidate.metadataOnly;
    item->memoryCandidateActive = state == QStringLiteral("candidate") && candidate.metadataOnly;
    item->memoryCandidateRevoked = state == QStringLiteral("revoked");
    item->memoryCandidateInvalidated = state == QStringLiteral("invalidated");

    const QString blocker = candidateBlockReason(state, candidate.metadataOnly);
    if (!blocker.isEmpty())
    {
        item->active = false;
        item->blocked = true;
        item->memoryCandidateEligible = false;
        item->memoryCandidateBlockedReason = blocker;
    }

    if (joinedCount != nullptr)
    {
        ++(*joinedCount);
    }
}

void logCandidateJoinEvent(const QString &eventName,
                           const bool enabled,
                           const QString &reason,
                           const TranslationCorrectionReviewQueueItem *item,
                           const int joinedCount,
                           const int queueItemCount)
{
    QJsonObject fields;
    fields.insert(QStringLiteral("enabled"), enabled);
    fields.insert(QStringLiteral("reason"), reason);
    fields.insert(QStringLiteral("joinedCount"), joinedCount);
    fields.insert(QStringLiteral("queueItemCount"), queueItemCount);
    fields.insert(QStringLiteral("fullTextLogged"), false);
    if (item != nullptr)
    {
        fields.insert(QStringLiteral("candidateId"), item->memoryCandidateId);
        fields.insert(QStringLiteral("candidateState"), item->memoryCandidateState);
        fields.insert(QStringLiteral("approvalId"), item->approvalId);
        fields.insert(QStringLiteral("correctionId"), item->correctionId);
        fields.insert(QStringLiteral("reviewItemId"), item->reviewItemId);
        fields.insert(QStringLiteral("phraseIdentityId"), item->phraseIdentityId);
        fields.insert(QStringLiteral("feedEntryId"), item->feedEntryId);
        fields.insert(QStringLiteral("hasMemoryCandidate"), item->hasMemoryCandidate);
        fields.insert(QStringLiteral("memoryCandidateActive"), item->memoryCandidateActive);
        fields.insert(QStringLiteral("memoryCandidateMetadataOnly"), item->memoryCandidateMetadataOnly);
    }
    PipelineDiagnostics::logEvent(eventName, fields);

    QString message = QStringLiteral("%1 enabled=%2 reason=%3 joinedCount=%4 queueItemCount=%5 fullTextLogged=false")
        .arg(eventName,
             enabled ? QStringLiteral("true") : QStringLiteral("false"),
             reason,
             QString::number(joinedCount),
             QString::number(queueItemCount));
    if (item != nullptr)
    {
        message += QStringLiteral(" candidateId=%1 candidateState=%2 approvalId=%3 correctionId=%4 reviewItemId=%5 phraseIdentityId=%6 feedEntryId=%7 hasMemoryCandidate=%8 memoryCandidateActive=%9 memoryCandidateMetadataOnly=%10")
            .arg(item->memoryCandidateId.isEmpty() ? QStringLiteral("-") : item->memoryCandidateId,
                 item->memoryCandidateState.isEmpty() ? QStringLiteral("-") : item->memoryCandidateState,
                 item->approvalId.isEmpty() ? QStringLiteral("-") : item->approvalId,
                 item->correctionId.isEmpty() ? QStringLiteral("-") : item->correctionId,
                 item->reviewItemId.isEmpty() ? QStringLiteral("-") : item->reviewItemId,
                 item->phraseIdentityId.isEmpty() ? QStringLiteral("-") : item->phraseIdentityId,
                 item->feedEntryId.isEmpty() ? QStringLiteral("-") : item->feedEntryId,
                 item->hasMemoryCandidate ? QStringLiteral("true") : QStringLiteral("false"),
                 item->memoryCandidateActive ? QStringLiteral("true") : QStringLiteral("false"),
                 item->memoryCandidateMetadataOnly ? QStringLiteral("true") : QStringLiteral("false"));
    }
    logInfo(QStringLiteral("TranslationCorrectionQueue"), message);
}
}

TranslationCorrectionReviewQueueSnapshot TranslationCorrectionReviewQueueModel::buildSnapshot(
    const TranslationCorrectionModel &correctionModel,
    const TranslationCorrectionHistoryModel &historyModel,
    const bool enabled) const
{
    return buildSnapshot(correctionModel, historyModel, nullptr, enabled);
}

TranslationCorrectionReviewQueueSnapshot TranslationCorrectionReviewQueueModel::buildSnapshot(
    const TranslationCorrectionModel &correctionModel,
    const TranslationCorrectionHistoryModel &historyModel,
    const TranslationCorrectionReviewDecisionModel *decisionModel,
    const bool enabled) const
{
    return buildSnapshot(correctionModel, historyModel, decisionModel, nullptr, enabled);
}

TranslationCorrectionReviewQueueSnapshot TranslationCorrectionReviewQueueModel::buildSnapshot(
    const TranslationCorrectionModel &correctionModel,
    const TranslationCorrectionHistoryModel &historyModel,
    const TranslationCorrectionReviewDecisionModel *decisionModel,
    const TranslationCorrectionMemoryApprovalModel *approvalModel,
    const bool enabled) const
{
    return buildSnapshot(correctionModel, historyModel, decisionModel, approvalModel, nullptr, enabled);
}

TranslationCorrectionReviewQueueSnapshot TranslationCorrectionReviewQueueModel::buildSnapshot(
    const TranslationCorrectionModel &correctionModel,
    const TranslationCorrectionHistoryModel &historyModel,
    const TranslationCorrectionReviewDecisionModel *decisionModel,
    const TranslationCorrectionMemoryApprovalModel *approvalModel,
    const TranslationCorrectionMemoryCandidateModel *candidateModel,
    const bool enabled) const
{
    TranslationCorrectionReviewQueueSnapshot snapshot;
    snapshot.enabled = enabled;
    if (!enabled)
    {
        snapshot.reason = QStringLiteral("feature_flag_disabled");
        logQueueEvent(QStringLiteral("LIVEGAME_PHASE3_CORRECTION_REVIEW_QUEUE_SKIPPED"),
                      snapshot,
                      nullptr,
                      snapshot.reason);
        logDecisionJoinEvent(QStringLiteral("LIVEGAME_PHASE3_CORRECTION_REVIEW_DECISION_JOIN_SKIPPED"),
                             false,
                             snapshot.reason,
                             nullptr,
                             0,
                             0);
        if (approvalModel != nullptr)
        {
            logApprovalJoinEvent(QStringLiteral("LIVEGAME_PHASE3_CORRECTION_MEMORY_APPROVAL_JOIN_SKIPPED"),
                                 false,
                                 snapshot.reason,
                                 nullptr,
                                 0,
                                 0);
        }
        if (candidateModel != nullptr)
        {
            logCandidateJoinEvent(QStringLiteral("LIVEGAME_PHASE3_CORRECTION_MEMORY_CANDIDATE_JOIN_SKIPPED"),
                                  false,
                                  snapshot.reason,
                                  nullptr,
                                  0,
                                  0);
        }
        return snapshot;
    }

    snapshot.reason = QStringLiteral("queue_built");
    TranslationCorrectionReviewModel reviewModel(&correctionModel, &historyModel);
    for (const TranslationCorrectionEntry &correction : correctionModel.corrections())
    {
        const bool correctionPrivacyInactive = TranslationCorrectionModel::isPrivacyInactive(correction);
        if ((!correctionPrivacyInactive && correction.correctedTranslatedText.trimmed().isEmpty())
            || firstIdentityFor(correction).isEmpty())
        {
            continue;
        }

        const TranslationCorrectionReviewState reviewState =
            reviewModel.reviewStateForCorrection(correction, true);

        TranslationCorrectionReviewQueueItem item;
        item.reviewItemId = makeReviewItemId(correction);
        item.correctionId = correction.correctionId;
        item.feedEntryId = correction.feedEntryId;
        item.subtitleUnitId = correction.subtitleUnitId;
        item.logicalRequestId = correction.logicalRequestId;
        item.currentStatus = reviewState.currentStatus;
        item.reviewStateLabel = reviewState.reviewStateLabel;
        item.latestEventType = reviewState.latestEventType;
        item.latestEventAtMs = reviewState.latestEventAtMs;
        item.eventCount = reviewState.eventCount;
        item.hasSupersededHistory = reviewState.hasSupersededHistory;
        item.sourceLanguage = correction.sourceLanguage;
        item.targetLanguage = correction.targetLanguage;
        item.gameId = correction.gameId;
        item.speakerId = correction.speakerId;
        item.profileId = correction.profileId;
        item.profileKey = correction.profileKey;
        item.profileName = correction.profileName;
        item.profileScopeKnown = correction.profileScopeKnown
            || !correction.profileId.trimmed().isEmpty()
            || !correction.profileKey.trimmed().isEmpty();
        item.sourceHash = correction.normalizedSourceHash;
        item.originalTranslationHash = correction.normalizedOriginalTranslationHash;
        item.correctedTranslationHash = correction.normalizedCorrectedTranslationHash;
        item.memoryCandidateEligible = reviewState.isMemoryCandidateEligible;
        item.memoryCandidateBlockedReason = reviewState.memoryCandidateBlockedReason;
        item.createdAtMs = correction.createdAtMs;
        item.updatedAtMs = correction.updatedAtMs;
        TranslationCorrectionPhraseIdentityModel phraseIdentityModel;
        const TranslationCorrectionPhraseIdentity phraseIdentity =
            phraseIdentityModel.buildForCorrection(correction, true);
        item.phraseIdentityId = phraseIdentity.phraseIdentityId;
        item.phraseScopeKey = phraseIdentity.phraseScopeKey;
        item.phraseIdentityValid = phraseIdentity.valid;
        item.phraseIdentityBlockedReason = phraseIdentity.valid ? QString() : phraseIdentity.reason;
        item.rejected = reviewState.reviewStateLabel == QStringLiteral("rejected_current")
            || correction.status == TranslationCorrectionStatus::Rejected;
        item.archived = reviewState.reviewStateLabel == QStringLiteral("archived_current")
            || reviewState.latestEventType == QStringLiteral("archived");
        const bool privacyInactive =
            reviewState.reviewStateLabel == QStringLiteral("deleted_current")
            || reviewState.reviewStateLabel == QStringLiteral("redacted_current")
            || reviewState.latestEventType == QStringLiteral("deleted")
            || reviewState.latestEventType == QStringLiteral("redacted");

        const bool acceptedCurrent = reviewState.reviewStateLabel == QStringLiteral("accepted_current")
            && correction.status == TranslationCorrectionStatus::Accepted
            && !item.rejected
            && !item.archived
            && !privacyInactive;
        const bool reviewableIdentity = hasReviewIdentity(correction);
        item.active = acceptedCurrent
            && reviewState.isMemoryCandidateEligible
            && reviewableIdentity;
        item.blocked = !item.active && !item.rejected && !item.archived;
        if (item.blocked && item.memoryCandidateBlockedReason.trimmed().isEmpty())
        {
            item.memoryCandidateBlockedReason = reviewableIdentity
                ? QStringLiteral("not_active_review_item")
                : QStringLiteral("missing_source_identity");
        }

        int joinedCount = 0;
        if (decisionModel != nullptr)
        {
            const TranslationCorrectionReviewDecision decision =
                decisionForItem(decisionModel, item);
            joinDecision(&item, decision, &joinedCount);
        }
        int approvalJoinedCount = 0;
        if (approvalModel != nullptr)
        {
            const TranslationCorrectionMemoryApproval approval =
                approvalForItem(approvalModel, item);
            joinApproval(&item, approval, &approvalJoinedCount);
        }
        int candidateJoinedCount = 0;
        if (candidateModel != nullptr)
        {
            const TranslationCorrectionMemoryCandidate candidate =
                candidateForItem(candidateModel, item);
            joinCandidate(&item, candidate, &candidateJoinedCount);
        }

        snapshot.items.append(item);
        const TranslationCorrectionReviewQueueItem &storedItem = snapshot.items.constLast();
        if (storedItem.active)
        {
            ++snapshot.activeCount;
        }
        if (storedItem.blocked)
        {
            ++snapshot.blockedCount;
        }
        if (storedItem.rejected)
        {
            ++snapshot.rejectedCount;
        }
        if (storedItem.archived)
        {
            ++snapshot.archivedCount;
        }
        if (storedItem.hasSupersededHistory)
        {
            ++snapshot.supersededHistoryCount;
        }
        snapshot.totalCount = snapshot.items.size();
        logQueueEvent(QStringLiteral("LIVEGAME_PHASE3_CORRECTION_REVIEW_QUEUE_ITEM_CLASSIFIED"),
                      snapshot,
                      &snapshot.items.last(),
                      QStringLiteral("item_classified"));
        if (joinedCount > 0)
        {
            logDecisionJoinEvent(QStringLiteral("LIVEGAME_PHASE3_CORRECTION_REVIEW_DECISION_JOINED"),
                                 true,
                                 QStringLiteral("decision_joined"),
                                 &snapshot.items.last(),
                                 joinedCount,
                                 snapshot.items.size());
        }
        if (approvalModel != nullptr)
        {
            logApprovalJoinEvent(approvalJoinedCount > 0
                                     ? QStringLiteral("LIVEGAME_PHASE3_CORRECTION_MEMORY_APPROVAL_JOINED")
                                     : QStringLiteral("LIVEGAME_PHASE3_CORRECTION_MEMORY_APPROVAL_JOIN_SKIPPED"),
                                 true,
                                 approvalJoinedCount > 0
                                     ? QStringLiteral("approval_joined")
                                     : QStringLiteral("memory_approval_not_found"),
                                 &snapshot.items.last(),
                                 approvalJoinedCount,
                                 snapshot.items.size());
        }
        if (candidateModel != nullptr)
        {
            logCandidateJoinEvent(candidateJoinedCount > 0
                                      ? QStringLiteral("LIVEGAME_PHASE3_CORRECTION_MEMORY_CANDIDATE_JOINED")
                                      : QStringLiteral("LIVEGAME_PHASE3_CORRECTION_MEMORY_CANDIDATE_JOIN_SKIPPED"),
                                  true,
                                  candidateJoinedCount > 0
                                      ? QStringLiteral("candidate_joined")
                                      : QStringLiteral("memory_candidate_not_found"),
                                  &snapshot.items.last(),
                                  candidateJoinedCount,
                                  snapshot.items.size());
        }
    }

    std::sort(snapshot.items.begin(),
              snapshot.items.end(),
              [](const TranslationCorrectionReviewQueueItem &left,
                 const TranslationCorrectionReviewQueueItem &right) {
                  const qint64 leftTimestamp = sortTimestampFor(left);
                  const qint64 rightTimestamp = sortTimestampFor(right);
                  if (leftTimestamp != rightTimestamp)
                  {
                      return leftTimestamp > rightTimestamp;
                  }
                  const QString leftKey = !left.correctionId.isEmpty()
                      ? left.correctionId
                      : !left.feedEntryId.isEmpty() ? left.feedEntryId : left.reviewItemId;
                  const QString rightKey = !right.correctionId.isEmpty()
                      ? right.correctionId
                      : !right.feedEntryId.isEmpty() ? right.feedEntryId : right.reviewItemId;
                  return leftKey < rightKey;
              });

    snapshot.totalCount = snapshot.items.size();
    int joinedCount = 0;
    for (const TranslationCorrectionReviewQueueItem &item : snapshot.items)
    {
        if (item.hasReviewDecision)
        {
            ++joinedCount;
        }
    }
    logDecisionJoinEvent(QStringLiteral("LIVEGAME_PHASE3_CORRECTION_REVIEW_DECISION_JOIN_SUMMARY"),
                         true,
                         decisionModel == nullptr ? QStringLiteral("decision_model_unavailable") : QStringLiteral("decision_join_completed"),
                         nullptr,
                         joinedCount,
                         snapshot.items.size());
    int approvalJoinedCount = 0;
    for (const TranslationCorrectionReviewQueueItem &item : snapshot.items)
    {
        if (item.hasMemoryApproval)
        {
            ++approvalJoinedCount;
        }
    }
    if (approvalModel != nullptr)
    {
        logApprovalJoinEvent(QStringLiteral("LIVEGAME_PHASE3_CORRECTION_MEMORY_APPROVAL_JOIN_SUMMARY"),
                             true,
                             QStringLiteral("approval_join_completed"),
                             nullptr,
                             approvalJoinedCount,
                             snapshot.items.size());
    }
    int candidateJoinedCount = 0;
    for (const TranslationCorrectionReviewQueueItem &item : snapshot.items)
    {
        if (item.hasMemoryCandidate)
        {
            ++candidateJoinedCount;
        }
    }
    if (candidateModel != nullptr)
    {
        logCandidateJoinEvent(QStringLiteral("LIVEGAME_PHASE3_CORRECTION_MEMORY_CANDIDATE_JOIN_SUMMARY"),
                              true,
                              QStringLiteral("candidate_join_completed"),
                              nullptr,
                              candidateJoinedCount,
                              snapshot.items.size());
    }
    logQueueEvent(QStringLiteral("LIVEGAME_PHASE3_CORRECTION_REVIEW_QUEUE_BUILT"),
                  snapshot,
                  nullptr,
                  snapshot.reason);
    logQueueEvent(QStringLiteral("LIVEGAME_PHASE3_CORRECTION_REVIEW_QUEUE_SUMMARY"),
                  snapshot,
                  nullptr,
                  snapshot.reason);
    return snapshot;
}
