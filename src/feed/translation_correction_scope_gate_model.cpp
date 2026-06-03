#include "feed/translation_correction_scope_gate_model.h"

#include "core/logging.h"
#include "core/pipeline_diagnostics.h"

#include <QJsonObject>

namespace
{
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

bool sameId(const QString &left, const QString &right)
{
    return !left.trimmed().isEmpty()
        && !right.trimmed().isEmpty()
        && left.compare(right, Qt::CaseInsensitive) == 0;
}

bool isDeletedOrRedacted(const TranslationCorrectionReviewQueueItem &item)
{
    return item.reviewStateLabel == QStringLiteral("deleted_current")
        || item.reviewStateLabel == QStringLiteral("redacted_current")
        || item.latestEventType == QStringLiteral("deleted")
        || item.latestEventType == QStringLiteral("redacted")
        || item.memoryCandidateBlockedReason == QStringLiteral("user_deleted_correction")
        || item.memoryCandidateBlockedReason == QStringLiteral("user_redacted_correction")
        || item.reviewDecision == QStringLiteral("deleted")
        || item.reviewDecision == QStringLiteral("redacted");
}

bool hasSourceIdentity(const TranslationCorrectionReviewQueueItem &item)
{
    return !item.sourceHash.trimmed().isEmpty()
        || !item.logicalRequestId.trimmed().isEmpty()
        || !item.correctionId.trimmed().isEmpty();
}

bool conflictMatchesItem(const TranslationCorrectionConflict &conflict,
                         const TranslationCorrectionReviewQueueItem &item)
{
    const QString itemId = normalizedItemId(item);
    if (sameId(conflict.primaryCorrectionId, itemId)
        || sameId(conflict.primaryCorrectionId, item.correctionId)
        || sameId(conflict.feedEntryId, item.feedEntryId)
        || sameId(conflict.logicalRequestId, item.logicalRequestId))
    {
        return true;
    }
    for (const QString &relatedId : conflict.relatedCorrectionIds)
    {
        if (sameId(relatedId, itemId)
            || sameId(relatedId, item.correctionId)
            || sameId(relatedId, item.feedEntryId)
            || sameId(relatedId, item.logicalRequestId))
        {
            return true;
        }
    }
    return false;
}

void populateIdentity(TranslationCorrectionScopeGateResult *result,
                      const TranslationCorrectionReviewQueueItem &item)
{
    if (result == nullptr)
    {
        return;
    }
    result->correctionId = item.correctionId;
    result->reviewItemId = item.reviewItemId;
    result->feedEntryId = item.feedEntryId;
    result->gameId = item.gameId;
    result->speakerId = item.speakerId;
    result->profileId = item.profileId;
    result->profileKey = item.profileKey;
    result->hasGameScope = !item.gameId.trimmed().isEmpty();
    result->hasProfileScope = !result->profileId.trimmed().isEmpty()
        || !result->profileKey.trimmed().isEmpty();
    result->profileScopeKnown = item.profileScopeKnown || result->hasProfileScope;
    result->trustedScope = result->hasGameScope
        && (!result->profileRequired || result->hasProfileScope);
}

void finishBlocked(TranslationCorrectionScopeGateResult *result,
                   const QString &reason)
{
    if (result == nullptr)
    {
        return;
    }
    result->passed = false;
    result->blocked = true;
    result->reason = reason;
}

void finishPassed(TranslationCorrectionScopeGateResult *result)
{
    if (result == nullptr)
    {
        return;
    }
    result->passed = true;
    result->blocked = false;
    result->reason = QStringLiteral("scope_gate_passed_metadata_only");
}

void logGateEvent(const QString &eventName,
                  const TranslationCorrectionScopeGateResult &result)
{
    QJsonObject fields;
    fields.insert(QStringLiteral("enabled"), result.enabled);
    fields.insert(QStringLiteral("passed"), result.passed);
    fields.insert(QStringLiteral("blocked"), result.blocked);
    fields.insert(QStringLiteral("reason"), result.reason);
    fields.insert(QStringLiteral("correctionId"), result.correctionId);
    fields.insert(QStringLiteral("reviewItemId"), result.reviewItemId);
    fields.insert(QStringLiteral("feedEntryId"), result.feedEntryId);
    fields.insert(QStringLiteral("gameId"), result.gameId);
    fields.insert(QStringLiteral("hasGameScope"), result.hasGameScope);
    fields.insert(QStringLiteral("hasProfileScope"), result.hasProfileScope);
    fields.insert(QStringLiteral("profileRequired"), result.profileRequired);
    fields.insert(QStringLiteral("profileScopeKnown"), result.profileScopeKnown);
    fields.insert(QStringLiteral("trustedScope"), result.trustedScope);
    fields.insert(QStringLiteral("privacyBlocked"), result.privacyBlocked);
    fields.insert(QStringLiteral("conflictBlocked"), result.conflictBlocked);
    fields.insert(QStringLiteral("decisionBlocked"), result.decisionBlocked);
    fields.insert(QStringLiteral("fullTextLogged"), false);
    PipelineDiagnostics::logEvent(eventName, fields);

    logInfo(QStringLiteral("TranslationCorrectionScopeGate"),
            QStringLiteral("%1 enabled=%2 passed=%3 blocked=%4 reason=%5 correctionId=%6 reviewItemId=%7 feedEntryId=%8 gameId=%9 hasGameScope=%10 hasProfileScope=%11 profileRequired=%12 trustedScope=%13 privacyBlocked=%14 conflictBlocked=%15 decisionBlocked=%16 fullTextLogged=false")
                .arg(eventName,
                     result.enabled ? QStringLiteral("true") : QStringLiteral("false"),
                     result.passed ? QStringLiteral("true") : QStringLiteral("false"),
                     result.blocked ? QStringLiteral("true") : QStringLiteral("false"),
                     result.reason.isEmpty() ? QStringLiteral("-") : result.reason,
                     result.correctionId.isEmpty() ? QStringLiteral("-") : result.correctionId,
                     result.reviewItemId.isEmpty() ? QStringLiteral("-") : result.reviewItemId,
                     result.feedEntryId.isEmpty() ? QStringLiteral("-") : result.feedEntryId,
                     result.gameId.isEmpty() ? QStringLiteral("-") : result.gameId,
                     result.hasGameScope ? QStringLiteral("true") : QStringLiteral("false"),
                     result.hasProfileScope ? QStringLiteral("true") : QStringLiteral("false"),
                     result.profileRequired ? QStringLiteral("true") : QStringLiteral("false"),
                     result.trustedScope ? QStringLiteral("true") : QStringLiteral("false"),
                     result.privacyBlocked ? QStringLiteral("true") : QStringLiteral("false"),
                     result.conflictBlocked ? QStringLiteral("true") : QStringLiteral("false"),
                     result.decisionBlocked ? QStringLiteral("true") : QStringLiteral("false")));
}

void logFinalState(const TranslationCorrectionScopeGateResult &result)
{
    logGateEvent(QStringLiteral("LIVEGAME_PHASE3_CORRECTION_SCOPE_GATE_EVALUATED"),
                 result);
    logGateEvent(result.passed
                     ? QStringLiteral("LIVEGAME_PHASE3_CORRECTION_SCOPE_GATE_PASSED")
                     : QStringLiteral("LIVEGAME_PHASE3_CORRECTION_SCOPE_GATE_BLOCKED"),
                 result);
    logGateEvent(QStringLiteral("LIVEGAME_PHASE3_CORRECTION_SCOPE_GATE_SUMMARY"),
                 result);
}
}

TranslationCorrectionScopeGateResult TranslationCorrectionScopeGateModel::evaluateQueueItem(
    const TranslationCorrectionReviewQueueItem &item,
    const bool enabled) const
{
    TranslationCorrectionConflictSnapshot emptyConflicts;
    emptyConflicts.enabled = enabled;
    return evaluateWithConflicts(item, emptyConflicts, enabled);
}

TranslationCorrectionScopeGateResult TranslationCorrectionScopeGateModel::evaluateWithConflicts(
    const TranslationCorrectionReviewQueueItem &item,
    const TranslationCorrectionConflictSnapshot &conflicts,
    const bool enabled) const
{
    TranslationCorrectionScopeGateResult result;
    result.enabled = enabled;
    populateIdentity(&result, item);

    if (!enabled)
    {
        finishBlocked(&result, QStringLiteral("feature_flag_disabled"));
        logFinalState(result);
        return result;
    }

    if (normalizedItemId(item).isEmpty())
    {
        finishBlocked(&result, QStringLiteral("missing_review_identity"));
        logFinalState(result);
        return result;
    }

    if (isDeletedOrRedacted(item))
    {
        result.privacyBlocked = true;
        finishBlocked(&result, QStringLiteral("deleted_or_redacted"));
        logFinalState(result);
        return result;
    }

    if (item.rejected
        || item.archived
        || item.reviewStateLabel == QStringLiteral("rejected_current")
        || item.reviewStateLabel == QStringLiteral("archived_current")
        || item.latestEventType == QStringLiteral("rejected")
        || item.latestEventType == QStringLiteral("archived"))
    {
        if (item.archived || item.reviewStateLabel == QStringLiteral("archived_current"))
        {
            result.privacyBlocked = true;
        }
        finishBlocked(&result, QStringLiteral("inactive_correction_state"));
        logFinalState(result);
        return result;
    }

    if (item.reviewDecisionBlocksMemoryCandidate)
    {
        result.decisionBlocked = true;
        finishBlocked(&result, QStringLiteral("review_decision_blocks_memory"));
        logFinalState(result);
        return result;
    }

    if (item.hasMemoryApproval && item.approvalBlocksMemoryCandidate)
    {
        result.decisionBlocked = true;
        finishBlocked(&result, QStringLiteral("memory_approval_blocks_memory"));
        logFinalState(result);
        return result;
    }

    if (item.hasMemoryCandidate
        && (!item.memoryCandidateMetadataOnly
            || item.memoryCandidateState == QStringLiteral("revoked")
            || item.memoryCandidateState == QStringLiteral("invalidated")
            || item.memoryCandidateState == QStringLiteral("blocked")))
    {
        result.decisionBlocked = true;
        if (!item.memoryCandidateMetadataOnly)
        {
            finishBlocked(&result, QStringLiteral("memory_candidate_not_metadata_only"));
        }
        else if (item.memoryCandidateState == QStringLiteral("revoked"))
        {
            finishBlocked(&result, QStringLiteral("memory_candidate_revoked"));
        }
        else if (item.memoryCandidateState == QStringLiteral("invalidated"))
        {
            finishBlocked(&result, QStringLiteral("memory_candidate_invalidated"));
        }
        else
        {
            finishBlocked(&result, QStringLiteral("memory_candidate_blocked"));
        }
        logFinalState(result);
        return result;
    }

    for (const TranslationCorrectionConflict &conflict : conflicts.conflicts)
    {
        if (!conflict.blocksMemoryCandidate || !conflictMatchesItem(conflict, item))
        {
            continue;
        }
        result.conflictBlocked = true;
        if (conflict.conflictType == QStringLiteral("missing_game_scope"))
        {
            finishBlocked(&result, QStringLiteral("missing_game_scope"));
        }
        else if (conflict.conflictType == QStringLiteral("missing_source_identity"))
        {
            finishBlocked(&result, QStringLiteral("missing_source_identity"));
        }
        else
        {
            finishBlocked(&result, QStringLiteral("conflict_blocks_memory"));
        }
        logFinalState(result);
        return result;
    }

    if (!result.hasGameScope)
    {
        finishBlocked(&result, QStringLiteral("missing_game_scope"));
        logFinalState(result);
        return result;
    }

    if (!hasSourceIdentity(item))
    {
        finishBlocked(&result, QStringLiteral("missing_source_identity"));
        logFinalState(result);
        return result;
    }

    if (!item.phraseIdentityBlockedReason.trimmed().isEmpty())
    {
        const QString reason = item.phraseIdentityBlockedReason.trimmed();
        if (reason == QStringLiteral("missing_source_identity"))
        {
            finishBlocked(&result, QStringLiteral("missing_source_identity"));
        }
        else if (reason == QStringLiteral("missing_game_scope"))
        {
            finishBlocked(&result, QStringLiteral("missing_game_scope"));
        }
        else if (reason == QStringLiteral("deleted_or_redacted"))
        {
            result.privacyBlocked = true;
            finishBlocked(&result, QStringLiteral("deleted_or_redacted"));
        }
        else
        {
            finishBlocked(&result, QStringLiteral("unstable_phrase_identity"));
        }
        logFinalState(result);
        return result;
    }

    if (!item.memoryCandidateEligible
        || (item.memoryCandidateBlockedReason != QStringLiteral("eligible_metadata_only")
            && !item.memoryCandidateBlockedReason.trimmed().isEmpty()))
    {
        if (item.memoryCandidateBlockedReason == QStringLiteral("missing_game_scope"))
        {
            finishBlocked(&result, QStringLiteral("missing_game_scope"));
        }
        else if (item.memoryCandidateBlockedReason == QStringLiteral("missing_source_identity"))
        {
            finishBlocked(&result, QStringLiteral("missing_source_identity"));
        }
        else if (item.memoryCandidateBlockedReason == QStringLiteral("user_deleted_correction")
                 || item.memoryCandidateBlockedReason == QStringLiteral("user_redacted_correction")
                 || item.memoryCandidateBlockedReason == QStringLiteral("archived_correction"))
        {
            result.privacyBlocked = true;
            finishBlocked(&result, QStringLiteral("deleted_or_redacted"));
        }
        else if (item.memoryCandidateBlockedReason == QStringLiteral("missing_memory_approval"))
        {
            result.decisionBlocked = true;
            finishBlocked(&result, QStringLiteral("missing_memory_approval"));
        }
        else if (item.memoryCandidateBlockedReason == QStringLiteral("memory_approval_rejected")
                 || item.memoryCandidateBlockedReason == QStringLiteral("memory_approval_revoked")
                 || item.memoryCandidateBlockedReason == QStringLiteral("memory_approval_blocked")
                 || item.memoryCandidateBlockedReason == QStringLiteral("memory_approval_not_metadata_only"))
        {
            result.decisionBlocked = true;
            finishBlocked(&result, QStringLiteral("memory_approval_blocks_memory"));
        }
        else if (item.memoryCandidateBlockedReason == QStringLiteral("memory_candidate_revoked")
                 || item.memoryCandidateBlockedReason == QStringLiteral("memory_candidate_invalidated")
                 || item.memoryCandidateBlockedReason == QStringLiteral("memory_candidate_blocked")
                 || item.memoryCandidateBlockedReason == QStringLiteral("memory_candidate_not_metadata_only"))
        {
            result.decisionBlocked = true;
            finishBlocked(&result, item.memoryCandidateBlockedReason);
        }
        else
        {
            finishBlocked(&result, QStringLiteral("not_memory_candidate_metadata"));
        }
        logFinalState(result);
        return result;
    }

    if (!item.active)
    {
        finishBlocked(&result, QStringLiteral("inactive_correction_state"));
        logFinalState(result);
        return result;
    }

    finishPassed(&result);
    logFinalState(result);
    return result;
}
