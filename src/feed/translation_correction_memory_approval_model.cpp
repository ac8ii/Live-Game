#include "feed/translation_correction_memory_approval_model.h"

#include "core/logging.h"
#include "core/pipeline_diagnostics.h"
#include "feed/translation_correction_memory_approval_store.h"
#include "feed/translation_correction_model.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QJsonArray>
#include <QJsonObject>

namespace
{
constexpr int kMinimumStrongHashLength = 16;

bool sameId(const QString &left, const QString &right)
{
    return !left.trimmed().isEmpty()
        && !right.trimmed().isEmpty()
        && left.compare(right, Qt::CaseInsensitive) == 0;
}

QString sha256Hex(const QString &value)
{
    return QString::fromLatin1(QCryptographicHash::hash(value.toUtf8(), QCryptographicHash::Sha256).toHex());
}

QString normalizedPrivacyState(const TranslationCorrectionMemoryApprovalRequest &request)
{
    if (!request.privacyState.trimmed().isEmpty())
    {
        return TranslationCorrectionModel::normalizedPrivacyState(request.privacyState);
    }
    if (!request.reviewItem.reviewDecision.trimmed().isEmpty())
    {
        const QString decision = request.reviewItem.reviewDecision.trimmed().toCaseFolded();
        if (decision == QStringLiteral("deleted")
            || decision == QStringLiteral("redacted")
            || decision == QStringLiteral("archived"))
        {
            return decision;
        }
    }
    return TranslationCorrectionModel::normalizedPrivacyState(request.correction.privacyState);
}

QString firstIdentityFor(const TranslationCorrectionMemoryApproval &approval)
{
    if (!approval.correctionId.trimmed().isEmpty())
    {
        return approval.correctionId.trimmed();
    }
    if (!approval.reviewItemId.trimmed().isEmpty())
    {
        return approval.reviewItemId.trimmed();
    }
    return approval.phraseIdentityId.trimmed();
}

QString stateEventName(const TranslationCorrectionMemoryApprovalState state)
{
    switch (state)
    {
    case TranslationCorrectionMemoryApprovalState::ApprovedForMemoryCandidate:
        return QStringLiteral("LIVEGAME_PHASE3_CORRECTION_MEMORY_APPROVAL_ACCEPTED");
    case TranslationCorrectionMemoryApprovalState::RejectedForMemory:
        return QStringLiteral("LIVEGAME_PHASE3_CORRECTION_MEMORY_APPROVAL_REJECTED");
    case TranslationCorrectionMemoryApprovalState::Revoked:
        return QStringLiteral("LIVEGAME_PHASE3_CORRECTION_MEMORY_APPROVAL_REVOKED");
    case TranslationCorrectionMemoryApprovalState::Blocked:
        return QStringLiteral("LIVEGAME_PHASE3_CORRECTION_MEMORY_APPROVAL_BLOCKED");
    case TranslationCorrectionMemoryApprovalState::None:
        break;
    }
    return QStringLiteral("LIVEGAME_PHASE3_CORRECTION_MEMORY_APPROVAL_REJECTED");
}

bool hasFeedOrSourceIdentity(const TranslationCorrectionMemoryApprovalRequest &request)
{
    return !request.correction.feedEntryId.trimmed().isEmpty()
        || !request.correction.subtitleUnitId.trimmed().isEmpty()
        || !request.correction.logicalRequestId.trimmed().isEmpty()
        || !request.reviewItem.feedEntryId.trimmed().isEmpty()
        || !request.reviewItem.subtitleUnitId.trimmed().isEmpty()
        || !request.reviewItem.logicalRequestId.trimmed().isEmpty()
        || !request.reviewItem.sourceHash.trimmed().isEmpty()
        || !request.correction.normalizedSourceHash.trimmed().isEmpty();
}

bool sourceHashTooWeak(const QString &hash)
{
    return hash.trimmed().size() < kMinimumStrongHashLength;
}

bool conflictMatchesApprovalRequest(const TranslationCorrectionConflict &conflict,
                                    const TranslationCorrectionMemoryApprovalRequest &request)
{
    if (sameId(conflict.primaryCorrectionId, request.correction.correctionId)
        || sameId(conflict.primaryCorrectionId, request.reviewItem.correctionId)
        || sameId(conflict.feedEntryId, request.correction.feedEntryId)
        || sameId(conflict.feedEntryId, request.reviewItem.feedEntryId)
        || sameId(conflict.logicalRequestId, request.correction.logicalRequestId)
        || sameId(conflict.logicalRequestId, request.reviewItem.logicalRequestId))
    {
        return true;
    }
    for (const QString &relatedId : conflict.relatedCorrectionIds)
    {
        if (sameId(relatedId, request.correction.correctionId)
            || sameId(relatedId, request.reviewItem.correctionId)
            || sameId(relatedId, request.reviewItem.reviewItemId))
        {
            return true;
        }
    }
    return false;
}

QStringList blockingConflictIds(const TranslationCorrectionMemoryApprovalRequest &request)
{
    QStringList ids = request.conflictIds;
    for (const TranslationCorrectionConflict &conflict : request.conflicts.conflicts)
    {
        if (conflict.blocksMemoryCandidate && conflictMatchesApprovalRequest(conflict, request))
        {
            ids.append(conflict.conflictId);
        }
    }
    ids.removeAll(QString());
    ids.removeDuplicates();
    ids.sort(Qt::CaseInsensitive);
    return ids;
}

QString reviewDecisionName(const TranslationCorrectionMemoryApprovalRequest &request)
{
    if (!request.reviewDecision.decision.trimmed().isEmpty())
    {
        return request.reviewDecision.decision.trimmed().toCaseFolded();
    }
    return request.reviewItem.reviewDecision.trimmed().toCaseFolded();
}
}

TranslationCorrectionMemoryApprovalModel::TranslationCorrectionMemoryApprovalModel(
    TranslationCorrectionMemoryApprovalOptions options)
    : m_options(options)
{
}

void TranslationCorrectionMemoryApprovalModel::setOptions(
    const TranslationCorrectionMemoryApprovalOptions &options)
{
    m_options = options;
}

TranslationCorrectionMemoryApprovalOptions TranslationCorrectionMemoryApprovalModel::options() const
{
    return m_options;
}

TranslationCorrectionMemoryApprovalResult TranslationCorrectionMemoryApprovalModel::approveForMemoryCandidate(
    TranslationCorrectionMemoryApprovalRequest request)
{
    request.explicitApprovalAction = true;
    return upsertApproval(request, TranslationCorrectionMemoryApprovalState::ApprovedForMemoryCandidate);
}

TranslationCorrectionMemoryApprovalResult TranslationCorrectionMemoryApprovalModel::rejectForMemory(
    TranslationCorrectionMemoryApprovalRequest request)
{
    request.explicitApprovalAction = true;
    return upsertApproval(request, TranslationCorrectionMemoryApprovalState::RejectedForMemory);
}

TranslationCorrectionMemoryApprovalResult TranslationCorrectionMemoryApprovalModel::revokeApproval(
    TranslationCorrectionMemoryApprovalRequest request)
{
    request.explicitApprovalAction = true;
    return upsertApproval(request, TranslationCorrectionMemoryApprovalState::Revoked);
}

TranslationCorrectionMemoryApprovalResult TranslationCorrectionMemoryApprovalModel::blockApproval(
    TranslationCorrectionMemoryApprovalRequest request)
{
    request.explicitApprovalAction = true;
    return upsertApproval(request, TranslationCorrectionMemoryApprovalState::Blocked);
}

QString TranslationCorrectionMemoryApprovalModel::validateApprovalRequest(
    const TranslationCorrectionMemoryApprovalRequest &request,
    const TranslationCorrectionMemoryApprovalState targetState) const
{
    if (!m_options.enabled)
    {
        return QStringLiteral("feature_flag_disabled");
    }
    if (!request.explicitApprovalAction)
    {
        return QStringLiteral("missing_explicit_approval_action");
    }
    if (targetState == TranslationCorrectionMemoryApprovalState::None)
    {
        return QStringLiteral("neutral_state_is_not_approval");
    }
    if (request.correction.correctionId.trimmed().isEmpty()
        && request.reviewItem.correctionId.trimmed().isEmpty())
    {
        return QStringLiteral("missing_correction");
    }

    const QString privacyState = normalizedPrivacyState(request);
    const QString decision = reviewDecisionName(request);
    const bool deleted = TranslationCorrectionModel::isDeleted(request.correction)
        || privacyState == QStringLiteral("deleted")
        || decision == QStringLiteral("deleted");
    const bool redacted = TranslationCorrectionModel::isRedacted(request.correction)
        || privacyState == QStringLiteral("redacted")
        || decision == QStringLiteral("redacted");
    const bool archived = TranslationCorrectionModel::isArchived(request.correction)
        || privacyState == QStringLiteral("archived")
        || decision == QStringLiteral("archived")
        || request.reviewItem.archived
        || request.reviewItem.reviewStateLabel == QStringLiteral("archived_current");
    const bool rejected = request.correction.status == TranslationCorrectionStatus::Rejected
        || request.reviewItem.rejected
        || request.reviewItem.reviewStateLabel == QStringLiteral("rejected_current")
        || request.reviewItem.currentStatus == QStringLiteral("rejected_current");

    if (deleted)
    {
        return targetState == TranslationCorrectionMemoryApprovalState::Revoked
            ? QString()
            : QStringLiteral("user_deleted_correction");
    }
    if (redacted)
    {
        return targetState == TranslationCorrectionMemoryApprovalState::Revoked
            ? QString()
            : QStringLiteral("user_redacted_correction");
    }
    if (archived)
    {
        return targetState == TranslationCorrectionMemoryApprovalState::Blocked
            ? QString()
            : QStringLiteral("archived_correction");
    }
    if (rejected)
    {
        return targetState == TranslationCorrectionMemoryApprovalState::RejectedForMemory
            ? QString()
            : QStringLiteral("rejected_correction");
    }

    if (targetState == TranslationCorrectionMemoryApprovalState::RejectedForMemory)
    {
        return {};
    }
    if (targetState == TranslationCorrectionMemoryApprovalState::Revoked)
    {
        return {};
    }
    if (targetState == TranslationCorrectionMemoryApprovalState::Blocked)
    {
        if (!request.approvalReason.trimmed().isEmpty()
            || !request.conflictIds.isEmpty()
            || !blockingConflictIds(request).isEmpty())
        {
            return {};
        }
        return QStringLiteral("missing_block_reason");
    }

    if (request.correction.status != TranslationCorrectionStatus::Accepted
        || request.reviewItem.reviewStateLabel != QStringLiteral("accepted_current")
        || request.reviewItem.currentStatus != QStringLiteral("accepted_current")
        || !request.reviewItem.active)
    {
        return QStringLiteral("not_accepted_current");
    }
    if (!hasFeedOrSourceIdentity(request))
    {
        return QStringLiteral("missing_source_identity");
    }
    if (!request.phraseIdentity.valid
        || request.phraseIdentity.phraseIdentityId.trimmed().isEmpty())
    {
        return request.phraseIdentity.reason.trimmed().isEmpty()
            ? QStringLiteral("invalid_phrase_identity")
            : request.phraseIdentity.reason.trimmed();
    }
    if (request.correction.gameId.trimmed().isEmpty()
        && request.reviewItem.gameId.trimmed().isEmpty()
        && request.scopeGate.gameId.trimmed().isEmpty())
    {
        return QStringLiteral("missing_game_scope");
    }
    const bool hasProfileScope =
        !request.correction.profileId.trimmed().isEmpty()
        || !request.correction.profileKey.trimmed().isEmpty()
        || !request.reviewItem.profileId.trimmed().isEmpty()
        || !request.reviewItem.profileKey.trimmed().isEmpty()
        || request.scopeGate.hasProfileScope;
    if (m_options.profileRequired && !hasProfileScope)
    {
        return QStringLiteral("missing_profile_scope");
    }
    if (!blockingConflictIds(request).isEmpty())
    {
        return QStringLiteral("conflict_blocks_memory");
    }
    const bool hasReviewDecision =
        request.reviewItem.hasReviewDecision
        || !request.reviewDecision.decisionId.trimmed().isEmpty()
        || (!decision.isEmpty() && decision != QStringLiteral("none"));
    if (hasReviewDecision
        && (request.reviewDecision.blocksMemoryCandidate
            || request.reviewItem.reviewDecisionBlocksMemoryCandidate
            || decision == QStringLiteral("blocked")))
    {
        return QStringLiteral("review_decision_blocks_memory");
    }
    if (decision == QStringLiteral("memory_rejected"))
    {
        return QStringLiteral("review_decision_rejects_future_memory");
    }
    if (request.correction.correctedTranslatedText.trimmed().isEmpty())
    {
        return QStringLiteral("empty_corrected_translation");
    }
    const QString sourceHash = !request.reviewItem.sourceHash.trimmed().isEmpty()
        ? request.reviewItem.sourceHash.trimmed()
        : request.correction.normalizedSourceHash.trimmed();
    if (sourceHashTooWeak(sourceHash))
    {
        return QStringLiteral("weak_source_hash");
    }
    if (!request.reviewItem.memoryCandidateEligible)
    {
        return request.reviewItem.memoryCandidateBlockedReason.trimmed().isEmpty()
            ? QStringLiteral("memory_candidate_ineligible")
            : request.reviewItem.memoryCandidateBlockedReason.trimmed();
    }
    if (!request.scopeGate.passed || request.scopeGate.blocked)
    {
        return request.scopeGate.reason.trimmed().isEmpty()
            ? QStringLiteral("scope_gate_not_passed")
            : request.scopeGate.reason.trimmed();
    }
    return {};
}

TranslationCorrectionMemoryApprovalResult TranslationCorrectionMemoryApprovalModel::importApprovalFromStore(
    TranslationCorrectionMemoryApproval approval)
{
    TranslationCorrectionMemoryApprovalResult result;
    normalizeApproval(&approval);
    QString error;
    if (!isValidPersistedApproval(approval, &error))
    {
        result.rejected = true;
        result.reason = error;
        emitDiagnostic(QStringLiteral("LIVEGAME_PHASE3_CORRECTION_MEMORY_APPROVAL_REJECTED"),
                       approval,
                       result,
                       result.reason);
        return result;
    }

    const int existingIndex = findApprovalIndex(approval);
    if (existingIndex >= 0)
    {
        m_approvals[existingIndex] = approval;
    }
    else
    {
        m_approvals.append(approval);
    }
    result.accepted = true;
    result.approvalId = approval.approvalId;
    result.correctionId = approval.correctionId;
    result.approvalState = approval.approvalState;
    result.reason = QStringLiteral("loaded_approval_metadata");
    return result;
}

TranslationCorrectionMemoryApprovalResult TranslationCorrectionMemoryApprovalModel::invalidateForCorrection(
    const TranslationCorrectionEntry &correction,
    const QString &reason)
{
    TranslationCorrectionMemoryApprovalResult result;
    const int index = findApprovalIndexForCorrection(correction.correctionId);
    if (index < 0)
    {
        result.rejected = true;
        result.correctionId = correction.correctionId;
        result.reason = QStringLiteral("approval_not_found");
        return result;
    }

    TranslationCorrectionMemoryApproval updated = m_approvals.at(index);
    updated.approvalState = TranslationCorrectionMemoryApprovalState::Revoked;
    updated.approvalReason = reason.trimmed().isEmpty()
        ? (TranslationCorrectionModel::isDeleted(correction)
               ? QStringLiteral("user_deleted_correction")
               : TranslationCorrectionModel::isRedacted(correction)
                   ? QStringLiteral("user_redacted_correction")
                   : QStringLiteral("approval_invalidated"))
        : reason.trimmed();
    updated.updatedAtMs = QDateTime::currentMSecsSinceEpoch();
    updated.revokedAtMs = updated.updatedAtMs;
    updated.privacyState = TranslationCorrectionModel::normalizedPrivacyState(correction.privacyState);
    updated.metadataOnly = true;
    m_approvals[index] = updated;

    result.accepted = true;
    result.approvalId = updated.approvalId;
    result.correctionId = updated.correctionId;
    result.approvalState = updated.approvalState;
    result.reason = updated.approvalReason;
    emitDiagnostic(QStringLiteral("LIVEGAME_PHASE3_CORRECTION_MEMORY_APPROVAL_REVOKED"),
                   updated,
                   result,
                   result.reason);
    return result;
}

TranslationCorrectionMemoryApprovalStoreResult TranslationCorrectionMemoryApprovalModel::loadFromStore(
    const TranslationCorrectionMemoryApprovalStore &store)
{
    return store.load(this);
}

TranslationCorrectionMemoryApprovalStoreResult TranslationCorrectionMemoryApprovalModel::saveToStore(
    const TranslationCorrectionMemoryApprovalStore &store) const
{
    return store.save(*this);
}

TranslationCorrectionMemoryApproval TranslationCorrectionMemoryApprovalModel::approvalForCorrectionId(
    const QString &correctionId) const
{
    for (const TranslationCorrectionMemoryApproval &approval : m_approvals)
    {
        if (sameId(approval.correctionId, correctionId))
        {
            return approval;
        }
    }
    return {};
}

TranslationCorrectionMemoryApproval TranslationCorrectionMemoryApprovalModel::approvalForReviewItemId(
    const QString &reviewItemId) const
{
    for (const TranslationCorrectionMemoryApproval &approval : m_approvals)
    {
        if (sameId(approval.reviewItemId, reviewItemId))
        {
            return approval;
        }
    }
    return {};
}

TranslationCorrectionMemoryApproval TranslationCorrectionMemoryApprovalModel::approvalForApprovalId(
    const QString &approvalId) const
{
    for (const TranslationCorrectionMemoryApproval &approval : m_approvals)
    {
        if (sameId(approval.approvalId, approvalId))
        {
            return approval;
        }
    }
    return {};
}

QVector<TranslationCorrectionMemoryApproval> TranslationCorrectionMemoryApprovalModel::approvals() const
{
    return m_approvals;
}

QJsonObject TranslationCorrectionMemoryApprovalModel::metadataSummary() const
{
    QJsonObject summary;
    int approvedCount = 0;
    int rejectedCount = 0;
    int revokedCount = 0;
    int blockedCount = 0;
    for (const TranslationCorrectionMemoryApproval &approval : m_approvals)
    {
        switch (approval.approvalState)
        {
        case TranslationCorrectionMemoryApprovalState::ApprovedForMemoryCandidate:
            ++approvedCount;
            break;
        case TranslationCorrectionMemoryApprovalState::RejectedForMemory:
            ++rejectedCount;
            break;
        case TranslationCorrectionMemoryApprovalState::Revoked:
            ++revokedCount;
            break;
        case TranslationCorrectionMemoryApprovalState::Blocked:
            ++blockedCount;
            break;
        case TranslationCorrectionMemoryApprovalState::None:
            break;
        }
    }
    summary.insert(QStringLiteral("enabled"), m_options.enabled);
    summary.insert(QStringLiteral("approvalCount"), m_approvals.size());
    summary.insert(QStringLiteral("approvedCount"), approvedCount);
    summary.insert(QStringLiteral("rejectedCount"), rejectedCount);
    summary.insert(QStringLiteral("revokedCount"), revokedCount);
    summary.insert(QStringLiteral("blockedCount"), blockedCount);
    summary.insert(QStringLiteral("metadataOnly"), true);
    summary.insert(QStringLiteral("fullTextLogged"), false);
    PipelineDiagnostics::logEvent(QStringLiteral("LIVEGAME_PHASE3_CORRECTION_MEMORY_APPROVAL_SUMMARY"), summary);
    logInfo(QStringLiteral("TranslationCorrectionMemoryApproval"),
            QStringLiteral("LIVEGAME_PHASE3_CORRECTION_MEMORY_APPROVAL_SUMMARY enabled=%1 approvalCount=%2 approvedCount=%3 rejectedCount=%4 revokedCount=%5 blockedCount=%6 metadataOnly=true fullTextLogged=false")
                .arg(m_options.enabled ? QStringLiteral("true") : QStringLiteral("false"),
                     QString::number(m_approvals.size()),
                     QString::number(approvedCount),
                     QString::number(rejectedCount),
                     QString::number(revokedCount),
                     QString::number(blockedCount)));
    return summary;
}

int TranslationCorrectionMemoryApprovalModel::size() const
{
    return m_approvals.size();
}

bool TranslationCorrectionMemoryApprovalModel::isEmpty() const
{
    return m_approvals.isEmpty();
}

void TranslationCorrectionMemoryApprovalModel::clear()
{
    m_approvals.clear();
    metadataSummary();
}

QString TranslationCorrectionMemoryApprovalModel::stateName(
    const TranslationCorrectionMemoryApprovalState state)
{
    switch (state)
    {
    case TranslationCorrectionMemoryApprovalState::None:
        return QStringLiteral("none");
    case TranslationCorrectionMemoryApprovalState::ApprovedForMemoryCandidate:
        return QStringLiteral("approved_for_memory_candidate");
    case TranslationCorrectionMemoryApprovalState::RejectedForMemory:
        return QStringLiteral("rejected_for_memory");
    case TranslationCorrectionMemoryApprovalState::Revoked:
        return QStringLiteral("revoked");
    case TranslationCorrectionMemoryApprovalState::Blocked:
        return QStringLiteral("blocked");
    }
    return QStringLiteral("none");
}

TranslationCorrectionMemoryApprovalState TranslationCorrectionMemoryApprovalModel::stateFromName(
    const QString &stateName)
{
    const QString normalized = stateName.trimmed().toCaseFolded();
    if (normalized == QStringLiteral("approved_for_memory_candidate"))
    {
        return TranslationCorrectionMemoryApprovalState::ApprovedForMemoryCandidate;
    }
    if (normalized == QStringLiteral("rejected_for_memory"))
    {
        return TranslationCorrectionMemoryApprovalState::RejectedForMemory;
    }
    if (normalized == QStringLiteral("revoked"))
    {
        return TranslationCorrectionMemoryApprovalState::Revoked;
    }
    if (normalized == QStringLiteral("blocked"))
    {
        return TranslationCorrectionMemoryApprovalState::Blocked;
    }
    return TranslationCorrectionMemoryApprovalState::None;
}

bool TranslationCorrectionMemoryApprovalModel::isValidPersistedApproval(
    const TranslationCorrectionMemoryApproval &approval,
    QString *error)
{
    if (!approval.metadataOnly)
    {
        if (error != nullptr)
        {
            *error = QStringLiteral("approval_not_metadata_only");
        }
        return false;
    }
    if (approval.approvalId.trimmed().isEmpty())
    {
        if (error != nullptr)
        {
            *error = QStringLiteral("missing_approval_id");
        }
        return false;
    }
    if (approval.correctionId.trimmed().isEmpty())
    {
        if (error != nullptr)
        {
            *error = QStringLiteral("missing_correction_id");
        }
        return false;
    }
    if (approval.approvalState == TranslationCorrectionMemoryApprovalState::None)
    {
        if (error != nullptr)
        {
            *error = QStringLiteral("neutral_state_is_not_persisted");
        }
        return false;
    }
    if (approval.sourceHash.trimmed().isEmpty()
        && approval.reviewItemId.trimmed().isEmpty()
        && approval.phraseIdentityId.trimmed().isEmpty())
    {
        if (error != nullptr)
        {
            *error = QStringLiteral("missing_metadata_identity");
        }
        return false;
    }
    return true;
}

TranslationCorrectionMemoryApprovalResult TranslationCorrectionMemoryApprovalModel::upsertApproval(
    TranslationCorrectionMemoryApprovalRequest request,
    const TranslationCorrectionMemoryApprovalState targetState)
{
    TranslationCorrectionMemoryApprovalResult result;
    TranslationCorrectionMemoryApproval approval = makeApproval(request, targetState);
    const QString validationError = validateApprovalRequest(request, targetState);
    if (!validationError.isEmpty())
    {
        result.rejected = true;
        result.correctionId = approval.correctionId;
        result.approvalState = targetState;
        result.reason = validationError;
        approval.approvalReason = validationError;
        emitDiagnostic(stateEventName(targetState), approval, result, result.reason);
        return result;
    }

    normalizeApproval(&approval);
    approval.approvalId = makeApprovalId(approval);
    const int existingIndex = findApprovalIndex(approval);
    if (existingIndex >= 0)
    {
        if (approval.approvedAtMs <= 0)
        {
            approval.approvedAtMs = m_approvals.at(existingIndex).approvedAtMs;
        }
        m_approvals[existingIndex] = approval;
        result.reason = QStringLiteral("updated_existing_approval");
    }
    else
    {
        m_approvals.append(approval);
        result.reason = QStringLiteral("added_new_approval");
    }
    result.accepted = true;
    result.approvalId = approval.approvalId;
    result.correctionId = approval.correctionId;
    result.approvalState = approval.approvalState;
    emitDiagnostic(stateEventName(targetState), approval, result, result.reason);
    return result;
}

TranslationCorrectionMemoryApproval TranslationCorrectionMemoryApprovalModel::makeApproval(
    const TranslationCorrectionMemoryApprovalRequest &request,
    const TranslationCorrectionMemoryApprovalState targetState) const
{
    TranslationCorrectionMemoryApproval approval;
    approval.correctionId = !request.correction.correctionId.trimmed().isEmpty()
        ? request.correction.correctionId.trimmed()
        : request.reviewItem.correctionId.trimmed();
    approval.reviewItemId = request.reviewItem.reviewItemId.trimmed().isEmpty()
        ? request.reviewDecision.reviewItemId.trimmed()
        : request.reviewItem.reviewItemId.trimmed();
    approval.phraseIdentityId = request.phraseIdentity.phraseIdentityId.trimmed();
    const QString phraseScopeKey = request.phraseIdentity.phraseScopeKey.trimmed().isEmpty()
        ? request.reviewItem.phraseScopeKey.trimmed()
        : request.phraseIdentity.phraseScopeKey.trimmed();
    approval.phraseScopeKeyHash = phraseScopeKey.isEmpty() ? QString() : sha256Hex(phraseScopeKey).left(16);
    approval.gameId = !request.correction.gameId.trimmed().isEmpty()
        ? request.correction.gameId.trimmed()
        : request.reviewItem.gameId.trimmed();
    approval.profileId = !request.correction.profileId.trimmed().isEmpty()
        ? request.correction.profileId.trimmed()
        : request.reviewItem.profileId.trimmed();
    approval.profileKey = !request.correction.profileKey.trimmed().isEmpty()
        ? request.correction.profileKey.trimmed()
        : request.reviewItem.profileKey.trimmed();
    approval.sourceLanguage = !request.correction.sourceLanguage.trimmed().isEmpty()
        ? request.correction.sourceLanguage.trimmed()
        : request.reviewItem.sourceLanguage.trimmed();
    approval.targetLanguage = !request.correction.targetLanguage.trimmed().isEmpty()
        ? request.correction.targetLanguage.trimmed()
        : request.reviewItem.targetLanguage.trimmed();
    approval.approvalState = targetState;
    approval.approvalReason = request.approvalReason.trimmed();
    const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
    approval.updatedAtMs = nowMs;
    if (targetState == TranslationCorrectionMemoryApprovalState::ApprovedForMemoryCandidate)
    {
        approval.approvedAtMs = nowMs;
    }
    if (targetState == TranslationCorrectionMemoryApprovalState::Revoked)
    {
        approval.revokedAtMs = nowMs;
    }
    approval.approvedBy = request.approvedBy.trimmed();
    approval.sourceHash = !request.reviewItem.sourceHash.trimmed().isEmpty()
        ? request.reviewItem.sourceHash.trimmed()
        : request.correction.normalizedSourceHash.trimmed();
    approval.originalTranslationHash = !request.reviewItem.originalTranslationHash.trimmed().isEmpty()
        ? request.reviewItem.originalTranslationHash.trimmed()
        : request.correction.normalizedOriginalTranslationHash.trimmed();
    approval.correctedTranslationHash = !request.reviewItem.correctedTranslationHash.trimmed().isEmpty()
        ? request.reviewItem.correctedTranslationHash.trimmed()
        : request.correction.normalizedCorrectedTranslationHash.trimmed();
    approval.conflictIds = blockingConflictIds(request);
    approval.scopeGateReason = request.scopeGate.reason.trimmed();
    approval.phraseIdentityReason = request.phraseIdentity.reason.trimmed();
    approval.privacyState = normalizedPrivacyState(request);
    approval.metadataOnly = true;
    return approval;
}

void TranslationCorrectionMemoryApprovalModel::normalizeApproval(
    TranslationCorrectionMemoryApproval *approval) const
{
    if (approval == nullptr)
    {
        return;
    }
    approval->approvalId = approval->approvalId.trimmed();
    approval->correctionId = approval->correctionId.trimmed();
    approval->reviewItemId = approval->reviewItemId.trimmed();
    approval->phraseIdentityId = approval->phraseIdentityId.trimmed();
    approval->phraseScopeKeyHash = approval->phraseScopeKeyHash.trimmed();
    approval->gameId = approval->gameId.trimmed();
    approval->profileId = approval->profileId.trimmed();
    approval->profileKey = approval->profileKey.trimmed();
    approval->sourceLanguage = approval->sourceLanguage.trimmed();
    approval->targetLanguage = approval->targetLanguage.trimmed();
    approval->approvalReason = approval->approvalReason.trimmed();
    approval->approvedBy = approval->approvedBy.trimmed();
    approval->sourceHash = approval->sourceHash.trimmed();
    approval->originalTranslationHash = approval->originalTranslationHash.trimmed();
    approval->correctedTranslationHash = approval->correctedTranslationHash.trimmed();
    approval->scopeGateReason = approval->scopeGateReason.trimmed();
    approval->phraseIdentityReason = approval->phraseIdentityReason.trimmed();
    approval->privacyState = TranslationCorrectionModel::normalizedPrivacyState(approval->privacyState);
    approval->metadataOnly = true;
    for (QString &conflictId : approval->conflictIds)
    {
        conflictId = conflictId.trimmed();
    }
    approval->conflictIds.removeAll(QString());
    approval->conflictIds.removeDuplicates();
    approval->conflictIds.sort(Qt::CaseInsensitive);
    const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
    if (approval->updatedAtMs <= 0)
    {
        approval->updatedAtMs = nowMs;
    }
    if (approval->approvalState == TranslationCorrectionMemoryApprovalState::ApprovedForMemoryCandidate
        && approval->approvedAtMs <= 0)
    {
        approval->approvedAtMs = approval->updatedAtMs;
    }
    if (approval->approvalState == TranslationCorrectionMemoryApprovalState::Revoked
        && approval->revokedAtMs <= 0)
    {
        approval->revokedAtMs = approval->updatedAtMs;
    }
}

int TranslationCorrectionMemoryApprovalModel::findApprovalIndex(
    const TranslationCorrectionMemoryApproval &approval) const
{
    for (int index = 0; index < m_approvals.size(); ++index)
    {
        const TranslationCorrectionMemoryApproval &existing = m_approvals.at(index);
        if (sameId(existing.approvalId, approval.approvalId)
            || sameId(existing.correctionId, approval.correctionId))
        {
            return index;
        }
    }
    return -1;
}

int TranslationCorrectionMemoryApprovalModel::findApprovalIndexForCorrection(
    const QString &correctionId) const
{
    for (int index = 0; index < m_approvals.size(); ++index)
    {
        if (sameId(m_approvals.at(index).correctionId, correctionId))
        {
            return index;
        }
    }
    return -1;
}

QString TranslationCorrectionMemoryApprovalModel::makeApprovalId(
    const TranslationCorrectionMemoryApproval &approval) const
{
    if (!approval.approvalId.trimmed().isEmpty())
    {
        return approval.approvalId.trimmed();
    }
    const QString identity = firstIdentityFor(approval);
    const QString seed = QStringLiteral("%1|%2|%3|%4")
        .arg(identity.toCaseFolded(),
             approval.phraseIdentityId,
             approval.sourceHash,
             approval.correctedTranslationHash);
    return QStringLiteral("correction-memory-approval:%1")
        .arg(sha256Hex(seed).left(24));
}

void TranslationCorrectionMemoryApprovalModel::emitDiagnostic(
    const QString &eventName,
    const TranslationCorrectionMemoryApproval &approval,
    const TranslationCorrectionMemoryApprovalResult &result,
    const QString &reason) const
{
    QJsonObject fields;
    fields.insert(QStringLiteral("enabled"), m_options.enabled);
    fields.insert(QStringLiteral("approvalId"), result.approvalId.isEmpty() ? approval.approvalId : result.approvalId);
    fields.insert(QStringLiteral("correctionId"), approval.correctionId);
    fields.insert(QStringLiteral("reviewItemId"), approval.reviewItemId);
    fields.insert(QStringLiteral("phraseIdentityId"), approval.phraseIdentityId);
    fields.insert(QStringLiteral("phraseScopeKeyHash"), approval.phraseScopeKeyHash);
    fields.insert(QStringLiteral("gameId"), approval.gameId);
    fields.insert(QStringLiteral("profileId"), approval.profileId);
    fields.insert(QStringLiteral("profileKey"), approval.profileKey);
    fields.insert(QStringLiteral("sourceLanguage"), approval.sourceLanguage);
    fields.insert(QStringLiteral("targetLanguage"), approval.targetLanguage);
    fields.insert(QStringLiteral("approvalState"), stateName(result.approvalState));
    fields.insert(QStringLiteral("approvalReason"), reason);
    fields.insert(QStringLiteral("conflictIds"), QJsonArray::fromStringList(approval.conflictIds));
    fields.insert(QStringLiteral("scopeGateReason"), approval.scopeGateReason);
    fields.insert(QStringLiteral("phraseIdentityReason"), approval.phraseIdentityReason);
    fields.insert(QStringLiteral("privacyState"), approval.privacyState);
    fields.insert(QStringLiteral("metadataOnly"), true);
    fields.insert(QStringLiteral("success"), result.accepted);
    fields.insert(QStringLiteral("approvalCount"), m_approvals.size());
    fields.insert(QStringLiteral("fullTextLogged"), false);
    PipelineDiagnostics::logEvent(eventName, fields);
    logInfo(QStringLiteral("TranslationCorrectionMemoryApproval"),
            QStringLiteral("%1 enabled=%2 approvalId=%3 correctionId=%4 reviewItemId=%5 phraseIdentityId=%6 phraseScopeKeyHash=%7 gameId=%8 sourceLanguage=%9 targetLanguage=%10 approvalState=%11 reason=%12 conflictCount=%13 privacyState=%14 metadataOnly=true success=%15 approvalCount=%16 fullTextLogged=false")
                .arg(eventName,
                     m_options.enabled ? QStringLiteral("true") : QStringLiteral("false"),
                     fields.value(QStringLiteral("approvalId")).toString().isEmpty()
                         ? QStringLiteral("-")
                         : fields.value(QStringLiteral("approvalId")).toString(),
                     approval.correctionId.isEmpty() ? QStringLiteral("-") : approval.correctionId,
                     approval.reviewItemId.isEmpty() ? QStringLiteral("-") : approval.reviewItemId,
                     approval.phraseIdentityId.isEmpty() ? QStringLiteral("-") : approval.phraseIdentityId,
                     approval.phraseScopeKeyHash.isEmpty() ? QStringLiteral("-") : approval.phraseScopeKeyHash,
                     approval.gameId.isEmpty() ? QStringLiteral("-") : approval.gameId,
                     approval.sourceLanguage.isEmpty() ? QStringLiteral("-") : approval.sourceLanguage,
                     approval.targetLanguage.isEmpty() ? QStringLiteral("-") : approval.targetLanguage,
                     stateName(result.approvalState),
                     reason.isEmpty() ? QStringLiteral("-") : reason,
                     QString::number(approval.conflictIds.size()),
                     approval.privacyState.isEmpty() ? QStringLiteral("-") : approval.privacyState,
                     result.accepted ? QStringLiteral("true") : QStringLiteral("false"),
                     QString::number(m_approvals.size())));
}
