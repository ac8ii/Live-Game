#include "feed/translation_correction_memory_text_resolver.h"

#include "core/logging.h"
#include "core/pipeline_diagnostics.h"
#include "feed/translation_correction_memory_approval_model.h"

#include <QJsonObject>

namespace
{
bool sameId(const QString &left, const QString &right)
{
    return !left.trimmed().isEmpty()
        && !right.trimmed().isEmpty()
        && left.compare(right, Qt::CaseInsensitive) == 0;
}

QString normalizedState(const QString &state)
{
    return state.trimmed().toCaseFolded();
}

void populateCandidateMetadata(TranslationCorrectionMemoryTextResolutionResult *result,
                               const TranslationCorrectionMemoryCandidate &candidate)
{
    if (result == nullptr)
    {
        return;
    }
    result->candidateId = candidate.candidateId;
    result->approvalId = candidate.approvalId;
    result->correctionId = candidate.correctionId;
    result->phraseIdentityId = candidate.phraseIdentityId;
    result->gameId = candidate.gameId;
    result->profileId = candidate.profileId;
    result->sourceLanguage = candidate.sourceLanguage;
    result->targetLanguage = candidate.targetLanguage;
    result->sourceHash = candidate.sourceHash;
    result->originalTranslationHash = candidate.originalTranslationHash;
    result->correctedTranslationHash = candidate.correctedTranslationHash;
    result->candidateMetadataOnly = candidate.metadataOnly;
}

TranslationCorrectionEntry correctionForCandidate(const TranslationCorrectionMemoryCandidate &candidate,
                                                  const TranslationCorrectionModel &correctionModel)
{
    for (const TranslationCorrectionEntry &correction : correctionModel.corrections())
    {
        if (sameId(correction.correctionId, candidate.correctionId))
        {
            return correction;
        }
    }
    return {};
}

TranslationCorrectionMemoryApproval approvalForCandidate(
    const TranslationCorrectionMemoryCandidate &candidate,
    const TranslationCorrectionMemoryApprovalModel *approvalModel)
{
    if (approvalModel == nullptr)
    {
        return {};
    }
    TranslationCorrectionMemoryApproval approval =
        approvalModel->approvalForApprovalId(candidate.approvalId);
    if (approval.approvalId.trimmed().isEmpty())
    {
        approval = approvalModel->approvalForCorrectionId(candidate.correctionId);
    }
    return approval;
}

bool hasCorrectionIdentity(const TranslationCorrectionEntry &correction)
{
    return !correction.correctionId.trimmed().isEmpty()
        || !correction.feedEntryId.trimmed().isEmpty()
        || !correction.subtitleUnitId.trimmed().isEmpty()
        || !correction.logicalRequestId.trimmed().isEmpty();
}

QString normalizedItemId(const TranslationCorrectionReviewQueueItem &item)
{
    if (!item.correctionId.trimmed().isEmpty())
    {
        return item.correctionId.trimmed();
    }
    if (!item.feedEntryId.trimmed().isEmpty())
    {
        return item.feedEntryId.trimmed();
    }
    if (!item.subtitleUnitId.trimmed().isEmpty())
    {
        return item.subtitleUnitId.trimmed();
    }
    if (!item.logicalRequestId.trimmed().isEmpty())
    {
        return item.logicalRequestId.trimmed();
    }
    return item.reviewItemId.trimmed();
}

bool conflictMatches(const TranslationCorrectionConflict &conflict,
                     const TranslationCorrectionMemoryCandidate &candidate,
                     const TranslationCorrectionReviewQueueItem *queueItem)
{
    if (sameId(conflict.primaryCorrectionId, candidate.correctionId)
        || sameId(conflict.feedEntryId, queueItem == nullptr ? QString() : queueItem->feedEntryId)
        || sameId(conflict.logicalRequestId, queueItem == nullptr ? QString() : queueItem->logicalRequestId))
    {
        return true;
    }
    if (queueItem != nullptr)
    {
        const QString itemId = normalizedItemId(*queueItem);
        if (sameId(conflict.primaryCorrectionId, itemId))
        {
            return true;
        }
    }
    for (const QString &relatedId : conflict.relatedCorrectionIds)
    {
        if (sameId(relatedId, candidate.correctionId)
            || (queueItem != nullptr && sameId(relatedId, normalizedItemId(*queueItem))))
        {
            return true;
        }
    }
    return false;
}

bool hasBlockingConflict(const TranslationCorrectionMemoryCandidate &candidate,
                         const TranslationCorrectionReviewQueueItem *queueItem,
                         const TranslationCorrectionConflictSnapshot *conflicts)
{
    if (conflicts == nullptr)
    {
        return false;
    }
    for (const TranslationCorrectionConflict &conflict : conflicts->conflicts)
    {
        if (conflict.blocksMemoryCandidate && conflictMatches(conflict, candidate, queueItem))
        {
            return true;
        }
    }
    return false;
}

bool candidateHashesMatchCorrection(const TranslationCorrectionMemoryCandidate &candidate,
                                    const TranslationCorrectionEntry &correction)
{
    const QString sourceHash = correction.normalizedSourceHash.trimmed().isEmpty()
        ? TranslationCorrectionModel::normalizedTextHash(correction.originalSourceText)
        : correction.normalizedSourceHash.trimmed();
    const QString originalHash = correction.normalizedOriginalTranslationHash.trimmed().isEmpty()
        ? TranslationCorrectionModel::normalizedTextHash(correction.originalTranslatedText)
        : correction.normalizedOriginalTranslationHash.trimmed();
    const QString correctedHash = correction.normalizedCorrectedTranslationHash.trimmed().isEmpty()
        ? TranslationCorrectionModel::normalizedTextHash(correction.correctedTranslatedText)
        : correction.normalizedCorrectedTranslationHash.trimmed();

    if (!candidate.sourceHash.trimmed().isEmpty()
        && candidate.sourceHash.trimmed() != sourceHash)
    {
        return false;
    }
    if (!candidate.correctedTranslationHash.trimmed().isEmpty()
        && candidate.correctedTranslationHash.trimmed() != correctedHash)
    {
        return false;
    }
    if (!candidate.originalTranslationHash.trimmed().isEmpty()
        && candidate.originalTranslationHash.trimmed() != originalHash)
    {
        return false;
    }
    return true;
}

void clearResolvedText(TranslationCorrectionMemoryTextResolutionResult *result)
{
    if (result == nullptr)
    {
        return;
    }
    result->sourceText.clear();
    result->originalTranslatedText.clear();
    result->correctedTranslatedText.clear();
}

TranslationCorrectionMemoryTextResolutionResult blockedResult(
    TranslationCorrectionMemoryTextResolutionResult result,
    const QString &reason)
{
    result.success = false;
    result.blocked = true;
    result.reason = reason;
    clearResolvedText(&result);
    return result;
}

void emitResolutionDiagnostic(const TranslationCorrectionMemoryTextResolutionResult &result)
{
    const QString eventName = result.success
        ? QStringLiteral("LIVEGAME_PHASE3_MEMORY_TEXT_RESOLUTION_ALLOWED")
        : QStringLiteral("LIVEGAME_PHASE3_MEMORY_TEXT_RESOLUTION_BLOCKED");
    QJsonObject fields;
    fields.insert(QStringLiteral("enabled"), result.enabled);
    fields.insert(QStringLiteral("success"), result.success);
    fields.insert(QStringLiteral("blocked"), result.blocked);
    fields.insert(QStringLiteral("reason"), result.reason);
    fields.insert(QStringLiteral("candidateId"), result.candidateId);
    fields.insert(QStringLiteral("approvalId"), result.approvalId);
    fields.insert(QStringLiteral("correctionId"), result.correctionId);
    fields.insert(QStringLiteral("phraseIdentityId"), result.phraseIdentityId);
    fields.insert(QStringLiteral("gameId"), result.gameId);
    fields.insert(QStringLiteral("profileId"), result.profileId);
    fields.insert(QStringLiteral("hashMatched"), result.hashMatched);
    fields.insert(QStringLiteral("privacySafe"), result.privacySafe);
    fields.insert(QStringLiteral("phraseIdentityValid"), result.phraseIdentityValid);
    fields.insert(QStringLiteral("scopeGatePassed"), result.scopeGatePassed);
    fields.insert(QStringLiteral("conflictFree"), result.conflictFree);
    fields.insert(QStringLiteral("sourceTextLength"), result.sourceText.size());
    fields.insert(QStringLiteral("correctedTextLength"), result.correctedTranslatedText.size());
    fields.insert(QStringLiteral("fullTextLogged"), false);
    PipelineDiagnostics::logEvent(eventName, fields);
    PipelineDiagnostics::logEvent(QStringLiteral("LIVEGAME_PHASE3_MEMORY_TEXT_RESOLUTION_SUMMARY"), fields);

    logInfo(QStringLiteral("TranslationCorrectionMemoryTextResolver"),
            QStringLiteral("%1 enabled=%2 success=%3 blocked=%4 reason=%5 candidateId=%6 approvalId=%7 correctionId=%8 phraseIdentityId=%9 gameId=%10 profileId=%11 hashMatched=%12 privacySafe=%13 phraseIdentityValid=%14 scopeGatePassed=%15 conflictFree=%16 sourceTextLength=%17 correctedTextLength=%18 fullTextLogged=false")
                .arg(eventName,
                     result.enabled ? QStringLiteral("true") : QStringLiteral("false"),
                     result.success ? QStringLiteral("true") : QStringLiteral("false"),
                     result.blocked ? QStringLiteral("true") : QStringLiteral("false"),
                     result.reason.isEmpty() ? QStringLiteral("-") : result.reason,
                     result.candidateId.isEmpty() ? QStringLiteral("-") : result.candidateId,
                     result.approvalId.isEmpty() ? QStringLiteral("-") : result.approvalId,
                     result.correctionId.isEmpty() ? QStringLiteral("-") : result.correctionId,
                     result.phraseIdentityId.isEmpty() ? QStringLiteral("-") : result.phraseIdentityId,
                     result.gameId.isEmpty() ? QStringLiteral("-") : result.gameId,
                     result.profileId.isEmpty() ? QStringLiteral("-") : result.profileId,
                     result.hashMatched ? QStringLiteral("true") : QStringLiteral("false"),
                     result.privacySafe ? QStringLiteral("true") : QStringLiteral("false"),
                     result.phraseIdentityValid ? QStringLiteral("true") : QStringLiteral("false"),
                     result.scopeGatePassed ? QStringLiteral("true") : QStringLiteral("false"),
                     result.conflictFree ? QStringLiteral("true") : QStringLiteral("false"),
                     QString::number(result.sourceText.size()),
                     QString::number(result.correctedTranslatedText.size())));
    logInfo(QStringLiteral("TranslationCorrectionMemoryTextResolver"),
            QStringLiteral("LIVEGAME_PHASE3_MEMORY_TEXT_RESOLUTION_SUMMARY enabled=%1 success=%2 blocked=%3 reason=%4 candidateId=%5 approvalId=%6 correctionId=%7 phraseIdentityId=%8 gameId=%9 profileId=%10 hashMatched=%11 privacySafe=%12 phraseIdentityValid=%13 scopeGatePassed=%14 conflictFree=%15 sourceTextLength=%16 correctedTextLength=%17 fullTextLogged=false")
                .arg(result.enabled ? QStringLiteral("true") : QStringLiteral("false"),
                     result.success ? QStringLiteral("true") : QStringLiteral("false"),
                     result.blocked ? QStringLiteral("true") : QStringLiteral("false"),
                     result.reason.isEmpty() ? QStringLiteral("-") : result.reason,
                     result.candidateId.isEmpty() ? QStringLiteral("-") : result.candidateId,
                     result.approvalId.isEmpty() ? QStringLiteral("-") : result.approvalId,
                     result.correctionId.isEmpty() ? QStringLiteral("-") : result.correctionId,
                     result.phraseIdentityId.isEmpty() ? QStringLiteral("-") : result.phraseIdentityId,
                     result.gameId.isEmpty() ? QStringLiteral("-") : result.gameId,
                     result.profileId.isEmpty() ? QStringLiteral("-") : result.profileId,
                     result.hashMatched ? QStringLiteral("true") : QStringLiteral("false"),
                     result.privacySafe ? QStringLiteral("true") : QStringLiteral("false"),
                     result.phraseIdentityValid ? QStringLiteral("true") : QStringLiteral("false"),
                     result.scopeGatePassed ? QStringLiteral("true") : QStringLiteral("false"),
                     result.conflictFree ? QStringLiteral("true") : QStringLiteral("false"),
                     QString::number(result.sourceText.size()),
                     QString::number(result.correctedTranslatedText.size())));
}
}

TranslationCorrectionMemoryTextResolutionResult TranslationCorrectionMemoryTextResolver::resolve(
    const TranslationCorrectionMemoryCandidate &candidate,
    const TranslationCorrectionModel &correctionModel,
    const TranslationCorrectionMemoryApprovalModel *approvalModel,
    const TranslationCorrectionReviewQueueItem *queueItem,
    const TranslationCorrectionConflictSnapshot *conflicts,
    const bool enabled) const
{
    TranslationCorrectionMemoryTextResolutionResult result;
    result.enabled = enabled;
    populateCandidateMetadata(&result, candidate);

    auto finishBlocked = [&](const QString &reason) {
        TranslationCorrectionMemoryTextResolutionResult blocked = blockedResult(result, reason);
        emitResolutionDiagnostic(blocked);
        return blocked;
    };
    auto finishAllowed = [&]() {
        result.success = true;
        result.blocked = false;
        result.reason = QStringLiteral("text_resolution_allowed");
        emitResolutionDiagnostic(result);
        return result;
    };

    if (!enabled)
    {
        return finishBlocked(QStringLiteral("feature_flag_disabled"));
    }
    if (candidate.candidateId.trimmed().isEmpty())
    {
        return finishBlocked(QStringLiteral("missing_candidate_id"));
    }
    if (normalizedState(candidate.candidateState) != QStringLiteral("candidate"))
    {
        return finishBlocked(QStringLiteral("candidate_not_active"));
    }
    if (!candidate.metadataOnly)
    {
        return finishBlocked(QStringLiteral("candidate_not_metadata_only"));
    }
    if (candidate.approvalId.trimmed().isEmpty())
    {
        return finishBlocked(QStringLiteral("missing_approval_id"));
    }

    const TranslationCorrectionMemoryApproval approval = approvalForCandidate(candidate, approvalModel);
    if (approval.approvalId.trimmed().isEmpty())
    {
        return finishBlocked(QStringLiteral("approval_missing"));
    }
    if (!sameId(approval.approvalId, candidate.approvalId)
        || !sameId(approval.correctionId, candidate.correctionId))
    {
        return finishBlocked(QStringLiteral("approval_candidate_mismatch"));
    }
    if (approval.approvalState != TranslationCorrectionMemoryApprovalState::ApprovedForMemoryCandidate)
    {
        return finishBlocked(QStringLiteral("approval_not_approved_for_memory_candidate"));
    }
    if (!approval.metadataOnly)
    {
        return finishBlocked(QStringLiteral("approval_not_metadata_only"));
    }

    const TranslationCorrectionEntry correction = correctionForCandidate(candidate, correctionModel);
    if (!hasCorrectionIdentity(correction))
    {
        return finishBlocked(QStringLiteral("correction_missing"));
    }
    if (!sameId(correction.correctionId, candidate.correctionId))
    {
        return finishBlocked(QStringLiteral("correction_id_mismatch"));
    }

    result.correctionAccepted = correction.status == TranslationCorrectionStatus::Accepted;
    result.privacySafe = !TranslationCorrectionModel::isPrivacyInactive(correction);
    result.correctionActive = result.correctionAccepted && result.privacySafe;
    if (!result.correctionAccepted)
    {
        return finishBlocked(correction.status == TranslationCorrectionStatus::Rejected
                                 ? QStringLiteral("correction_rejected")
                                 : QStringLiteral("correction_not_accepted"));
    }
    if (TranslationCorrectionModel::isDeleted(correction)
        || TranslationCorrectionModel::isRedacted(correction))
    {
        result.privacySafe = false;
        return finishBlocked(QStringLiteral("deleted_or_redacted"));
    }
    if (TranslationCorrectionModel::isArchived(correction))
    {
        result.privacySafe = false;
        return finishBlocked(QStringLiteral("correction_archived"));
    }
    if (correction.originalSourceText.trimmed().isEmpty()
        || correction.correctedTranslatedText.trimmed().isEmpty())
    {
        return finishBlocked(QStringLiteral("correction_text_missing"));
    }

    result.hashMatched = candidateHashesMatchCorrection(candidate, correction);
    if (!result.hashMatched)
    {
        return finishBlocked(QStringLiteral("hash_mismatch"));
    }

    result.phraseIdentityValid =
        !candidate.phraseIdentityId.trimmed().isEmpty()
        && (queueItem == nullptr
            || (queueItem->phraseIdentityValid
                && sameId(queueItem->phraseIdentityId, candidate.phraseIdentityId)));
    if (!result.phraseIdentityValid)
    {
        return finishBlocked(candidate.phraseIdentityId.trimmed().isEmpty()
                                 ? QStringLiteral("missing_phrase_identity")
                                 : QStringLiteral("invalid_phrase_identity"));
    }
    if (candidate.gameId.trimmed().isEmpty()
        || correction.gameId.trimmed().isEmpty()
        || !sameId(candidate.gameId, correction.gameId))
    {
        return finishBlocked(QStringLiteral("missing_or_mismatched_game_scope"));
    }

    result.scopeGatePassed = true;
    if (queueItem != nullptr)
    {
        if (!sameId(queueItem->correctionId, candidate.correctionId))
        {
            result.scopeGatePassed = false;
            return finishBlocked(QStringLiteral("queue_correction_mismatch"));
        }
        if (queueItem->approvalBlocksMemoryCandidate
            || queueItem->reviewDecisionBlocksMemoryCandidate
            || (queueItem->hasMemoryCandidate && !queueItem->memoryCandidateActive)
            || !queueItem->memoryCandidateMetadataOnly)
        {
            result.scopeGatePassed = false;
            return finishBlocked(QStringLiteral("queue_metadata_blocks_memory"));
        }
        if (!queueItem->memoryCandidateEligible
            || (!queueItem->memoryCandidateBlockedReason.trimmed().isEmpty()
                && queueItem->memoryCandidateBlockedReason != QStringLiteral("eligible_metadata_only")))
        {
            result.scopeGatePassed = false;
            return finishBlocked(queueItem->memoryCandidateBlockedReason.trimmed().isEmpty()
                                     ? QStringLiteral("scope_gate_not_passed")
                                     : queueItem->memoryCandidateBlockedReason.trimmed());
        }
        if (!queueItem->active || queueItem->rejected || queueItem->archived)
        {
            result.scopeGatePassed = false;
            return finishBlocked(QStringLiteral("inactive_queue_item"));
        }
    }

    result.conflictFree = !hasBlockingConflict(candidate, queueItem, conflicts);
    if (!result.conflictFree)
    {
        return finishBlocked(QStringLiteral("conflict_blocks_memory"));
    }

    result.sourceText = correction.originalSourceText;
    result.originalTranslatedText = correction.originalTranslatedText;
    result.correctedTranslatedText = correction.correctedTranslatedText;
    return finishAllowed();
}
