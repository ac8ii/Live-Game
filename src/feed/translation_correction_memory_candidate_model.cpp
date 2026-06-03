#include "feed/translation_correction_memory_candidate_model.h"

#include "core/logging.h"
#include "core/pipeline_diagnostics.h"
#include "feed/translation_correction_memory_candidate_store.h"
#include "feed/translation_correction_model.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QJsonObject>

namespace
{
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

QString normalizedState(const QString &state)
{
    return state.trimmed().toCaseFolded();
}

QString normalizedPrivacyState(const QString &privacyState)
{
    const QString normalized = privacyState.trimmed().toCaseFolded();
    if (normalized == QStringLiteral("rejected"))
    {
        return normalized;
    }
    return TranslationCorrectionModel::normalizedPrivacyState(privacyState);
}

bool scopePassed(const QString &reason)
{
    const QString normalized = reason.trimmed().toCaseFolded();
    return normalized == QStringLiteral("scope_gate_passed_metadata_only")
        || normalized == QStringLiteral("scope_gate_passed");
}

bool phraseIdentityValid(const QString &reason)
{
    const QString normalized = reason.trimmed().toCaseFolded();
    return normalized.isEmpty() || normalized == QStringLiteral("phrase_identity_valid");
}

QString firstIdentityFor(const TranslationCorrectionMemoryCandidate &candidate)
{
    if (!candidate.approvalId.trimmed().isEmpty())
    {
        return candidate.approvalId.trimmed();
    }
    if (!candidate.correctionId.trimmed().isEmpty())
    {
        return candidate.correctionId.trimmed();
    }
    return candidate.phraseIdentityId.trimmed();
}
}

TranslationCorrectionMemoryCandidateResult TranslationCorrectionMemoryCandidateModel::addCandidate(
    TranslationCorrectionMemoryCandidate candidate,
    const bool enabled)
{
    TranslationCorrectionMemoryCandidateResult result;
    normalizeCandidate(&candidate);

    const QString validationError = validateCandidate(candidate, enabled, false);
    if (!validationError.isEmpty())
    {
        result.rejected = true;
        result.reason = validationError;
        emitDiagnostic(QStringLiteral("LIVEGAME_PHASE3_CORRECTION_MEMORY_CANDIDATE_REJECTED"),
                       candidate,
                       result,
                       enabled,
                       result.reason);
        return result;
    }

    candidate.candidateId = makeCandidateId(candidate);
    candidate.metadataOnly = true;
    const int existingIndex = findCandidateIndex(candidate);
    if (existingIndex >= 0)
    {
        if (candidate.createdAtMs <= 0)
        {
            candidate.createdAtMs = m_candidates.at(existingIndex).createdAtMs;
        }
        m_candidates[existingIndex] = candidate;
        result.reason = QStringLiteral("updated_existing_candidate");
    }
    else
    {
        m_candidates.append(candidate);
        result.reason = QStringLiteral("added_new_candidate");
    }
    result.accepted = true;
    result.candidateId = candidate.candidateId;
    emitDiagnostic(QStringLiteral("LIVEGAME_PHASE3_CORRECTION_MEMORY_CANDIDATE_ACCEPTED"),
                   candidate,
                   result,
                   enabled,
                   result.reason);
    return result;
}

TranslationCorrectionMemoryCandidateResult TranslationCorrectionMemoryCandidateModel::revokeCandidate(
    const QString &candidateId,
    const QString &reason,
    const bool enabled)
{
    TranslationCorrectionMemoryCandidateResult result;
    if (!enabled)
    {
        result.rejected = true;
        result.reason = QStringLiteral("feature_flag_disabled");
        emitDiagnostic(QStringLiteral("LIVEGAME_PHASE3_CORRECTION_MEMORY_CANDIDATE_REJECTED"),
                       {},
                       result,
                       false,
                       result.reason);
        return result;
    }

    const int index = findCandidateIndexById(candidateId);
    if (index < 0)
    {
        result.rejected = true;
        result.reason = QStringLiteral("candidate_not_found");
        emitDiagnostic(QStringLiteral("LIVEGAME_PHASE3_CORRECTION_MEMORY_CANDIDATE_REJECTED"),
                       {},
                       result,
                       enabled,
                       result.reason);
        return result;
    }

    TranslationCorrectionMemoryCandidate candidate = m_candidates.at(index);
    candidate.candidateState = QStringLiteral("revoked");
    candidate.candidateReason = reason.trimmed().isEmpty()
        ? QStringLiteral("candidate_revoked")
        : reason.trimmed();
    candidate.updatedAtMs = QDateTime::currentMSecsSinceEpoch();
    candidate.revokedAtMs = candidate.updatedAtMs;
    candidate.metadataOnly = true;
    m_candidates[index] = candidate;
    result.accepted = true;
    result.candidateId = candidate.candidateId;
    result.reason = candidate.candidateReason;
    emitDiagnostic(QStringLiteral("LIVEGAME_PHASE3_CORRECTION_MEMORY_CANDIDATE_REVOKED"),
                   candidate,
                   result,
                   enabled,
                   result.reason);
    return result;
}

TranslationCorrectionMemoryCandidateResult TranslationCorrectionMemoryCandidateModel::invalidateCandidate(
    const QString &candidateId,
    const QString &reason,
    const bool enabled)
{
    TranslationCorrectionMemoryCandidateResult result;
    if (!enabled)
    {
        result.rejected = true;
        result.reason = QStringLiteral("feature_flag_disabled");
        emitDiagnostic(QStringLiteral("LIVEGAME_PHASE3_CORRECTION_MEMORY_CANDIDATE_REJECTED"),
                       {},
                       result,
                       false,
                       result.reason);
        return result;
    }

    const int index = findCandidateIndexById(candidateId);
    if (index < 0)
    {
        result.rejected = true;
        result.reason = QStringLiteral("candidate_not_found");
        emitDiagnostic(QStringLiteral("LIVEGAME_PHASE3_CORRECTION_MEMORY_CANDIDATE_REJECTED"),
                       {},
                       result,
                       enabled,
                       result.reason);
        return result;
    }

    TranslationCorrectionMemoryCandidate candidate = m_candidates.at(index);
    candidate.candidateState = QStringLiteral("invalidated");
    candidate.candidateReason = reason.trimmed().isEmpty()
        ? QStringLiteral("candidate_invalidated")
        : reason.trimmed();
    candidate.updatedAtMs = QDateTime::currentMSecsSinceEpoch();
    candidate.invalidatedAtMs = candidate.updatedAtMs;
    candidate.metadataOnly = true;
    m_candidates[index] = candidate;
    result.accepted = true;
    result.candidateId = candidate.candidateId;
    result.reason = candidate.candidateReason;
    emitDiagnostic(QStringLiteral("LIVEGAME_PHASE3_CORRECTION_MEMORY_CANDIDATE_INVALIDATED"),
                   candidate,
                   result,
                   enabled,
                   result.reason);
    return result;
}

TranslationCorrectionMemoryCandidateResult TranslationCorrectionMemoryCandidateModel::importCandidateFromStore(
    TranslationCorrectionMemoryCandidate candidate)
{
    TranslationCorrectionMemoryCandidateResult result;
    normalizeCandidate(&candidate);

    QString error;
    if (!isValidPersistedCandidate(candidate, &error))
    {
        result.rejected = true;
        result.reason = error;
        emitDiagnostic(QStringLiteral("LIVEGAME_PHASE3_CORRECTION_MEMORY_CANDIDATE_REJECTED"),
                       candidate,
                       result,
                       true,
                       result.reason);
        return result;
    }

    const int existingIndex = findCandidateIndex(candidate);
    if (existingIndex >= 0)
    {
        m_candidates[existingIndex] = candidate;
    }
    else
    {
        m_candidates.append(candidate);
    }
    result.accepted = true;
    result.candidateId = candidate.candidateId;
    result.reason = QStringLiteral("loaded_candidate_metadata");
    return result;
}

TranslationCorrectionMemoryCandidateStoreResult TranslationCorrectionMemoryCandidateModel::loadFromStore(
    const TranslationCorrectionMemoryCandidateStore &store)
{
    return store.load(this);
}

TranslationCorrectionMemoryCandidateStoreResult TranslationCorrectionMemoryCandidateModel::saveToStore(
    const TranslationCorrectionMemoryCandidateStore &store,
    const bool enabled) const
{
    return store.save(*this, enabled);
}

QVector<TranslationCorrectionMemoryCandidate> TranslationCorrectionMemoryCandidateModel::candidates() const
{
    return m_candidates;
}

TranslationCorrectionMemoryCandidate TranslationCorrectionMemoryCandidateModel::candidateForApprovalId(
    const QString &approvalId) const
{
    for (const TranslationCorrectionMemoryCandidate &candidate : m_candidates)
    {
        if (sameId(candidate.approvalId, approvalId))
        {
            return candidate;
        }
    }
    return {};
}

TranslationCorrectionMemoryCandidate TranslationCorrectionMemoryCandidateModel::candidateForPhraseIdentityId(
    const QString &phraseIdentityId) const
{
    for (const TranslationCorrectionMemoryCandidate &candidate : m_candidates)
    {
        if (sameId(candidate.phraseIdentityId, phraseIdentityId))
        {
            return candidate;
        }
    }
    return {};
}

TranslationCorrectionMemoryCandidate TranslationCorrectionMemoryCandidateModel::candidateForCandidateId(
    const QString &candidateId) const
{
    const int index = findCandidateIndexById(candidateId);
    return index >= 0 ? m_candidates.at(index) : TranslationCorrectionMemoryCandidate();
}

QJsonObject TranslationCorrectionMemoryCandidateModel::metadataSummary() const
{
    QJsonObject summary;
    int activeCount = 0;
    int revokedCount = 0;
    int blockedCount = 0;
    int invalidatedCount = 0;
    for (const TranslationCorrectionMemoryCandidate &candidate : m_candidates)
    {
        const QString state = normalizedState(candidate.candidateState);
        if (state == QStringLiteral("candidate"))
        {
            ++activeCount;
        }
        else if (state == QStringLiteral("revoked"))
        {
            ++revokedCount;
        }
        else if (state == QStringLiteral("blocked"))
        {
            ++blockedCount;
        }
        else if (state == QStringLiteral("invalidated"))
        {
            ++invalidatedCount;
        }
    }
    summary.insert(QStringLiteral("candidateCount"), m_candidates.size());
    summary.insert(QStringLiteral("activeCount"), activeCount);
    summary.insert(QStringLiteral("revokedCount"), revokedCount);
    summary.insert(QStringLiteral("blockedCount"), blockedCount);
    summary.insert(QStringLiteral("invalidatedCount"), invalidatedCount);
    summary.insert(QStringLiteral("metadataOnly"), true);
    summary.insert(QStringLiteral("fullTextLogged"), false);
    PipelineDiagnostics::logEvent(QStringLiteral("LIVEGAME_PHASE3_CORRECTION_MEMORY_CANDIDATE_SUMMARY"), summary);
    logInfo(QStringLiteral("TranslationCorrectionMemoryCandidate"),
            QStringLiteral("LIVEGAME_PHASE3_CORRECTION_MEMORY_CANDIDATE_SUMMARY candidateCount=%1 activeCount=%2 revokedCount=%3 blockedCount=%4 invalidatedCount=%5 metadataOnly=true fullTextLogged=false")
                .arg(QString::number(m_candidates.size()),
                     QString::number(activeCount),
                     QString::number(revokedCount),
                     QString::number(blockedCount),
                     QString::number(invalidatedCount)));
    return summary;
}

int TranslationCorrectionMemoryCandidateModel::size() const
{
    return m_candidates.size();
}

bool TranslationCorrectionMemoryCandidateModel::isEmpty() const
{
    return m_candidates.isEmpty();
}

void TranslationCorrectionMemoryCandidateModel::clear()
{
    m_candidates.clear();
    metadataSummary();
}

bool TranslationCorrectionMemoryCandidateModel::isValidCandidateState(const QString &state)
{
    const QString normalized = normalizedState(state);
    return normalized == QStringLiteral("candidate")
        || normalized == QStringLiteral("revoked")
        || normalized == QStringLiteral("blocked")
        || normalized == QStringLiteral("invalidated");
}

bool TranslationCorrectionMemoryCandidateModel::isValidPersistedCandidate(
    const TranslationCorrectionMemoryCandidate &candidate,
    QString *error)
{
    TranslationCorrectionMemoryCandidateModel model;
    const QString validationError = model.validateCandidate(candidate, true, true);
    if (!validationError.isEmpty())
    {
        if (error != nullptr)
        {
            *error = validationError;
        }
        return false;
    }
    return true;
}

QString TranslationCorrectionMemoryCandidateModel::validateCandidate(
    const TranslationCorrectionMemoryCandidate &candidate,
    const bool enabled,
    const bool persisted) const
{
    if (!enabled)
    {
        return QStringLiteral("feature_flag_disabled");
    }
    if (!candidate.metadataOnly)
    {
        return QStringLiteral("candidate_not_metadata_only");
    }
    if (candidate.approvalId.trimmed().isEmpty())
    {
        return QStringLiteral("missing_approval_id");
    }
    if (candidate.correctionId.trimmed().isEmpty())
    {
        return QStringLiteral("missing_correction_id");
    }
    if (candidate.phraseIdentityId.trimmed().isEmpty())
    {
        return QStringLiteral("missing_phrase_identity");
    }
    if (candidate.gameId.trimmed().isEmpty())
    {
        return QStringLiteral("missing_game_scope");
    }
    if (candidate.sourceHash.trimmed().isEmpty()
        && candidate.phraseScopeKeyHash.trimmed().isEmpty())
    {
        return QStringLiteral("missing_source_or_phrase_scope_hash");
    }
    if (!isValidCandidateState(candidate.candidateState))
    {
        return QStringLiteral("invalid_candidate_state");
    }
    if (candidate.candidateId.trimmed().isEmpty() && persisted)
    {
        return QStringLiteral("missing_candidate_id");
    }

    const QString privacyState = normalizedPrivacyState(candidate.privacyState);
    if (privacyState == QStringLiteral("deleted")
        || privacyState == QStringLiteral("redacted")
        || privacyState == QStringLiteral("archived")
        || privacyState == QStringLiteral("rejected"))
    {
        return QStringLiteral("privacy_state_blocks_memory_candidate");
    }

    const QString state = normalizedState(candidate.candidateState);
    if (!persisted && state != QStringLiteral("candidate"))
    {
        return QStringLiteral("candidate_must_start_as_candidate");
    }
    if (state == QStringLiteral("candidate"))
    {
        if (candidate.approvalState.trimmed().toCaseFolded()
            != QStringLiteral("approved_for_memory_candidate"))
        {
            return QStringLiteral("approval_not_approved_for_memory_candidate");
        }
        if (!candidate.conflictIds.isEmpty())
        {
            return QStringLiteral("conflict_blocks_memory");
        }
        if (!scopePassed(candidate.scopeGateReason))
        {
            return candidate.scopeGateReason.trimmed().isEmpty()
                ? QStringLiteral("scope_gate_not_passed")
                : candidate.scopeGateReason.trimmed();
        }
        if (!phraseIdentityValid(candidate.phraseIdentityReason))
        {
            return candidate.phraseIdentityReason.trimmed().isEmpty()
                ? QStringLiteral("invalid_phrase_identity")
                : candidate.phraseIdentityReason.trimmed();
        }
    }

    return {};
}

void TranslationCorrectionMemoryCandidateModel::normalizeCandidate(
    TranslationCorrectionMemoryCandidate *candidate) const
{
    if (candidate == nullptr)
    {
        return;
    }
    candidate->candidateId = candidate->candidateId.trimmed();
    candidate->approvalId = candidate->approvalId.trimmed();
    candidate->correctionId = candidate->correctionId.trimmed();
    candidate->reviewItemId = candidate->reviewItemId.trimmed();
    candidate->phraseIdentityId = candidate->phraseIdentityId.trimmed();
    candidate->phraseScopeKeyHash = candidate->phraseScopeKeyHash.trimmed();
    candidate->gameId = candidate->gameId.trimmed();
    candidate->profileId = candidate->profileId.trimmed();
    candidate->profileKey = candidate->profileKey.trimmed();
    candidate->sourceLanguage = candidate->sourceLanguage.trimmed();
    candidate->targetLanguage = candidate->targetLanguage.trimmed();
    candidate->sourceHash = candidate->sourceHash.trimmed();
    candidate->originalTranslationHash = candidate->originalTranslationHash.trimmed();
    candidate->correctedTranslationHash = candidate->correctedTranslationHash.trimmed();
    candidate->candidateState = normalizedState(candidate->candidateState);
    if (candidate->candidateState.isEmpty())
    {
        candidate->candidateState = QStringLiteral("candidate");
    }
    candidate->candidateReason = candidate->candidateReason.trimmed();
    candidate->scopeGateReason = candidate->scopeGateReason.trimmed();
    candidate->phraseIdentityReason = candidate->phraseIdentityReason.trimmed();
    candidate->approvalState = candidate->approvalState.trimmed().toCaseFolded();
    candidate->privacyState = normalizedPrivacyState(candidate->privacyState);
    for (QString &conflictId : candidate->conflictIds)
    {
        conflictId = conflictId.trimmed();
    }
    candidate->conflictIds.removeAll(QString());
    candidate->conflictIds.removeDuplicates();
    candidate->conflictIds.sort(Qt::CaseInsensitive);
    const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
    if (candidate->createdAtMs <= 0)
    {
        candidate->createdAtMs = nowMs;
    }
    if (candidate->updatedAtMs <= 0)
    {
        candidate->updatedAtMs = candidate->createdAtMs;
    }
    if (candidate->candidateState == QStringLiteral("revoked") && candidate->revokedAtMs <= 0)
    {
        candidate->revokedAtMs = candidate->updatedAtMs;
    }
    if (candidate->candidateState == QStringLiteral("invalidated") && candidate->invalidatedAtMs <= 0)
    {
        candidate->invalidatedAtMs = candidate->updatedAtMs;
    }
}

int TranslationCorrectionMemoryCandidateModel::findCandidateIndex(
    const TranslationCorrectionMemoryCandidate &candidate) const
{
    for (int index = 0; index < m_candidates.size(); ++index)
    {
        const TranslationCorrectionMemoryCandidate &existing = m_candidates.at(index);
        if (sameId(existing.candidateId, candidate.candidateId)
            || sameId(existing.approvalId, candidate.approvalId)
            || sameId(existing.correctionId, candidate.correctionId))
        {
            return index;
        }
    }
    return -1;
}

int TranslationCorrectionMemoryCandidateModel::findCandidateIndexById(const QString &candidateId) const
{
    for (int index = 0; index < m_candidates.size(); ++index)
    {
        if (sameId(m_candidates.at(index).candidateId, candidateId))
        {
            return index;
        }
    }
    return -1;
}

QString TranslationCorrectionMemoryCandidateModel::makeCandidateId(
    const TranslationCorrectionMemoryCandidate &candidate) const
{
    if (!candidate.candidateId.trimmed().isEmpty())
    {
        return candidate.candidateId.trimmed();
    }
    const QString seed = QStringLiteral("%1|%2|%3|%4")
        .arg(firstIdentityFor(candidate).toCaseFolded(),
             candidate.phraseIdentityId,
             candidate.sourceHash,
             candidate.correctedTranslationHash);
    return QStringLiteral("correction-memory-candidate:%1").arg(sha256Hex(seed).left(24));
}

void TranslationCorrectionMemoryCandidateModel::emitDiagnostic(
    const QString &eventName,
    const TranslationCorrectionMemoryCandidate &candidate,
    const TranslationCorrectionMemoryCandidateResult &result,
    const bool enabled,
    const QString &reason) const
{
    QJsonObject fields;
    fields.insert(QStringLiteral("enabled"), enabled);
    fields.insert(QStringLiteral("candidateId"),
                  result.candidateId.isEmpty() ? candidate.candidateId : result.candidateId);
    fields.insert(QStringLiteral("approvalId"), candidate.approvalId);
    fields.insert(QStringLiteral("correctionId"), candidate.correctionId);
    fields.insert(QStringLiteral("phraseIdentityId"), candidate.phraseIdentityId);
    fields.insert(QStringLiteral("gameId"), candidate.gameId);
    fields.insert(QStringLiteral("profileId"), candidate.profileId);
    fields.insert(QStringLiteral("candidateState"), candidate.candidateState);
    fields.insert(QStringLiteral("reason"), reason);
    fields.insert(QStringLiteral("conflictCount"), candidate.conflictIds.size());
    fields.insert(QStringLiteral("metadataOnly"), true);
    fields.insert(QStringLiteral("candidateCount"), m_candidates.size());
    fields.insert(QStringLiteral("success"), result.accepted);
    fields.insert(QStringLiteral("fullTextLogged"), false);
    PipelineDiagnostics::logEvent(eventName, fields);
    logInfo(QStringLiteral("TranslationCorrectionMemoryCandidate"),
            QStringLiteral("%1 enabled=%2 candidateId=%3 approvalId=%4 correctionId=%5 phraseIdentityId=%6 gameId=%7 profileId=%8 candidateState=%9 reason=%10 conflictCount=%11 metadataOnly=true candidateCount=%12 success=%13 fullTextLogged=false")
                .arg(eventName,
                     enabled ? QStringLiteral("true") : QStringLiteral("false"),
                     fields.value(QStringLiteral("candidateId")).toString().isEmpty()
                         ? QStringLiteral("-")
                         : fields.value(QStringLiteral("candidateId")).toString(),
                     candidate.approvalId.isEmpty() ? QStringLiteral("-") : candidate.approvalId,
                     candidate.correctionId.isEmpty() ? QStringLiteral("-") : candidate.correctionId,
                     candidate.phraseIdentityId.isEmpty() ? QStringLiteral("-") : candidate.phraseIdentityId,
                     candidate.gameId.isEmpty() ? QStringLiteral("-") : candidate.gameId,
                     candidate.profileId.isEmpty() ? QStringLiteral("-") : candidate.profileId,
                     candidate.candidateState.isEmpty() ? QStringLiteral("-") : candidate.candidateState,
                     reason.isEmpty() ? QStringLiteral("-") : reason,
                     QString::number(candidate.conflictIds.size()),
                     QString::number(m_candidates.size()),
                     result.accepted ? QStringLiteral("true") : QStringLiteral("false")));
}
