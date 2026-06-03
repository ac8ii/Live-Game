#include "feed/game_memory_runtime_eligibility_model.h"

#include "core/logging.h"
#include "core/pipeline_diagnostics.h"

#include <QJsonObject>

namespace
{
QString normalized(const QString &value)
{
    return value.trimmed().toCaseFolded();
}

bool sameNormalized(const QString &left, const QString &right)
{
    return !left.trimmed().isEmpty()
        && !right.trimmed().isEmpty()
        && left.trimmed().compare(right.trimmed(), Qt::CaseInsensitive) == 0;
}

void logEligibilityEvent(const QString &eventName,
                         const GameMemoryRuntimeEligibility &eligibility)
{
    if (!eligibility.diagnosticsEnabled)
    {
        return;
    }

    QJsonObject fields;
    fields.insert(QStringLiteral("enabled"), eligibility.enabled);
    fields.insert(QStringLiteral("eligible"), eligibility.eligible);
    fields.insert(QStringLiteral("blocked"), eligibility.blocked);
    fields.insert(QStringLiteral("reason"), eligibility.reason);
    fields.insert(QStringLiteral("memoryRecordId"), eligibility.memoryRecordId);
    fields.insert(QStringLiteral("candidateId"), eligibility.candidateId);
    fields.insert(QStringLiteral("correctionId"), eligibility.correctionId);
    fields.insert(QStringLiteral("phraseIdentityId"), eligibility.phraseIdentityId);
    fields.insert(QStringLiteral("gameId"), eligibility.gameId);
    fields.insert(QStringLiteral("profileId"), eligibility.profileId);
    fields.insert(QStringLiteral("sourceLanguage"), eligibility.sourceLanguage);
    fields.insert(QStringLiteral("targetLanguage"), eligibility.targetLanguage);
    fields.insert(QStringLiteral("memoryState"), eligibility.memoryState);
    fields.insert(QStringLiteral("privacyState"), eligibility.privacyState);
    fields.insert(QStringLiteral("sourceTextLength"), eligibility.sourceTextLength);
    fields.insert(QStringLiteral("correctedTextLength"), eligibility.correctedTextLength);
    fields.insert(QStringLiteral("gameScopeMatched"), eligibility.gameScopeMatched);
    fields.insert(QStringLiteral("profileScopeMatched"), eligibility.profileScopeMatched);
    fields.insert(QStringLiteral("languageScopeMatched"), eligibility.languageScopeMatched);
    fields.insert(QStringLiteral("relatedStatePassed"), eligibility.relatedStatePassed);
    fields.insert(QStringLiteral("phraseIdentityPassed"), eligibility.phraseIdentityPassed);
    fields.insert(QStringLiteral("scopeGatePassed"), eligibility.scopeGatePassed);
    fields.insert(QStringLiteral("conflictFree"), eligibility.conflictFree);
    fields.insert(QStringLiteral("runtimeConsumable"), eligibility.runtimeConsumable);
    fields.insert(QStringLiteral("fullTextLogged"), false);
    PipelineDiagnostics::logEvent(eventName, fields);
    logInfo(QStringLiteral("GameMemoryRuntimeEligibility"),
            QStringLiteral("%1 enabled=%2 eligible=%3 blocked=%4 reason=%5 memoryRecordId=%6 candidateId=%7 correctionId=%8 phraseIdentityId=%9 gameId=%10 profileId=%11 sourceLanguage=%12 targetLanguage=%13 memoryState=%14 privacyState=%15 sourceTextLength=%16 correctedTextLength=%17 gameScopeMatched=%18 profileScopeMatched=%19 languageScopeMatched=%20 runtimeConsumable=%21 fullTextLogged=false")
                .arg(eventName,
                     eligibility.enabled ? QStringLiteral("true") : QStringLiteral("false"),
                     eligibility.eligible ? QStringLiteral("true") : QStringLiteral("false"),
                     eligibility.blocked ? QStringLiteral("true") : QStringLiteral("false"),
                     eligibility.reason.isEmpty() ? QStringLiteral("-") : eligibility.reason,
                     eligibility.memoryRecordId.isEmpty() ? QStringLiteral("-") : eligibility.memoryRecordId,
                     eligibility.candidateId.isEmpty() ? QStringLiteral("-") : eligibility.candidateId,
                     eligibility.correctionId.isEmpty() ? QStringLiteral("-") : eligibility.correctionId,
                     eligibility.phraseIdentityId.isEmpty() ? QStringLiteral("-") : eligibility.phraseIdentityId,
                     eligibility.gameId.isEmpty() ? QStringLiteral("-") : eligibility.gameId,
                     eligibility.profileId.isEmpty() ? QStringLiteral("-") : eligibility.profileId,
                     eligibility.sourceLanguage.isEmpty() ? QStringLiteral("-") : eligibility.sourceLanguage,
                     eligibility.targetLanguage.isEmpty() ? QStringLiteral("-") : eligibility.targetLanguage,
                     eligibility.memoryState.isEmpty() ? QStringLiteral("-") : eligibility.memoryState,
                     eligibility.privacyState.isEmpty() ? QStringLiteral("-") : eligibility.privacyState,
                     QString::number(eligibility.sourceTextLength),
                     QString::number(eligibility.correctedTextLength),
                     eligibility.gameScopeMatched ? QStringLiteral("true") : QStringLiteral("false"),
                     eligibility.profileScopeMatched ? QStringLiteral("true") : QStringLiteral("false"),
                     eligibility.languageScopeMatched ? QStringLiteral("true") : QStringLiteral("false"),
                     eligibility.runtimeConsumable ? QStringLiteral("true") : QStringLiteral("false")));
}

void logSummary(const GameMemoryRuntimeEligibilitySnapshot &snapshot)
{
    if (!snapshot.diagnosticsEnabled)
    {
        return;
    }

    QJsonObject fields;
    fields.insert(QStringLiteral("enabled"), snapshot.enabled);
    fields.insert(QStringLiteral("published"), snapshot.published);
    fields.insert(QStringLiteral("reason"), snapshot.reason);
    fields.insert(QStringLiteral("recordCount"), snapshot.recordCount);
    fields.insert(QStringLiteral("eligibleCount"), snapshot.eligibleCount);
    fields.insert(QStringLiteral("blockedCount"), snapshot.blockedCount);
    fields.insert(QStringLiteral("runtimeConsumable"), false);
    fields.insert(QStringLiteral("fullTextLogged"), false);
    PipelineDiagnostics::logEvent(
        QStringLiteral("LIVEGAME_PHASE4_GAME_MEMORY_RUNTIME_ELIGIBILITY_SUMMARY"),
        fields);
    logInfo(QStringLiteral("GameMemoryRuntimeEligibility"),
            QStringLiteral("LIVEGAME_PHASE4_GAME_MEMORY_RUNTIME_ELIGIBILITY_SUMMARY enabled=%1 published=%2 reason=%3 recordCount=%4 eligibleCount=%5 blockedCount=%6 runtimeConsumable=false fullTextLogged=false")
                .arg(snapshot.enabled ? QStringLiteral("true") : QStringLiteral("false"),
                     snapshot.published ? QStringLiteral("true") : QStringLiteral("false"),
                     snapshot.reason.isEmpty() ? QStringLiteral("-") : snapshot.reason,
                     QString::number(snapshot.recordCount),
                     QString::number(snapshot.eligibleCount),
                     QString::number(snapshot.blockedCount)));
}

void populateCommon(GameMemoryRuntimeEligibility *eligibility,
                    const QString &memoryRecordId,
                    const QString &candidateId,
                    const QString &approvalId,
                    const QString &correctionId,
                    const QString &phraseIdentityId,
                    const QString &gameId,
                    const QString &profileId,
                    const QString &profileKey,
                    const QString &sourceLanguage,
                    const QString &targetLanguage,
                    const QString &memoryState,
                    const QString &privacyState,
                    const QString &memoryType,
                    const int ingestionVersion,
                    const bool hasFullText,
                    const int sourceTextLength,
                    const int correctedTextLength)
{
    if (eligibility == nullptr)
    {
        return;
    }
    eligibility->memoryRecordId = memoryRecordId.trimmed();
    eligibility->candidateId = candidateId.trimmed();
    eligibility->approvalId = approvalId.trimmed();
    eligibility->correctionId = correctionId.trimmed();
    eligibility->phraseIdentityId = phraseIdentityId.trimmed();
    eligibility->gameId = gameId.trimmed();
    eligibility->profileId = profileId.trimmed();
    eligibility->profileKey = profileKey.trimmed();
    eligibility->sourceLanguage = sourceLanguage.trimmed();
    eligibility->targetLanguage = targetLanguage.trimmed();
    eligibility->memoryState = normalized(memoryState);
    eligibility->privacyState = normalized(privacyState);
    eligibility->memoryType = normalized(memoryType);
    eligibility->ingestionVersion = ingestionVersion;
    eligibility->sourceTextLength = sourceTextLength;
    eligibility->correctedTextLength = correctedTextLength;
    eligibility->hasFullText = hasFullText && sourceTextLength > 0 && correctedTextLength > 0;
    eligibility->promptPolicyDefined = false;
    eligibility->runtimeConsumable = false;
}

void applyScopeChecks(GameMemoryRuntimeEligibility *eligibility,
                      const GameMemoryRuntimeScope &scope)
{
    if (eligibility == nullptr)
    {
        return;
    }

    eligibility->gameScopeMatched = !eligibility->gameId.trimmed().isEmpty()
        && sameNormalized(eligibility->gameId, scope.gameId);
    const bool targetMatches = sameNormalized(eligibility->targetLanguage, scope.targetLanguage);
    const bool sourceMatches = scope.sourceLanguage.trimmed().isEmpty()
        || sameNormalized(eligibility->sourceLanguage, scope.sourceLanguage);
    eligibility->languageScopeMatched = targetMatches && sourceMatches;

    if (!scope.profileRequired)
    {
        eligibility->profileScopeMatched = true;
    }
    else
    {
        const bool profileIdMatches = sameNormalized(eligibility->profileId, scope.profileId);
        const bool profileKeyMatches = sameNormalized(eligibility->profileKey, scope.profileKey);
        eligibility->profileScopeMatched = profileIdMatches || profileKeyMatches;
    }
}

QString relatedBlockReason(const GameMemoryRuntimeScope &scope,
                           GameMemoryRuntimeEligibility *eligibility)
{
    const QString candidateState = normalized(scope.candidateState);
    if (!candidateState.isEmpty()
        && candidateState != QStringLiteral("candidate")
        && candidateState != QStringLiteral("active"))
    {
        if (eligibility != nullptr)
        {
            eligibility->relatedStatePassed = false;
        }
        if (candidateState == QStringLiteral("revoked"))
        {
            return QStringLiteral("linked_candidate_revoked");
        }
        if (candidateState == QStringLiteral("invalidated"))
        {
            return QStringLiteral("linked_candidate_invalidated");
        }
        return QStringLiteral("linked_candidate_blocked");
    }

    const QString approvalState = normalized(scope.approvalState);
    if (!approvalState.isEmpty()
        && approvalState != QStringLiteral("approved_for_memory_candidate")
        && approvalState != QStringLiteral("approved"))
    {
        if (eligibility != nullptr)
        {
            eligibility->relatedStatePassed = false;
        }
        if (approvalState == QStringLiteral("revoked"))
        {
            return QStringLiteral("linked_approval_revoked");
        }
        if (approvalState == QStringLiteral("rejected")
            || approvalState == QStringLiteral("rejected_for_memory"))
        {
            return QStringLiteral("linked_approval_rejected");
        }
        return QStringLiteral("linked_approval_blocked");
    }

    const QString correctionStatus = normalized(scope.correctionStatus);
    if (!correctionStatus.isEmpty() && correctionStatus != QStringLiteral("accepted"))
    {
        if (eligibility != nullptr)
        {
            eligibility->relatedStatePassed = false;
        }
        if (correctionStatus == QStringLiteral("archived"))
        {
            return QStringLiteral("linked_correction_archived");
        }
        if (correctionStatus == QStringLiteral("rejected"))
        {
            return QStringLiteral("linked_correction_rejected");
        }
        return QStringLiteral("linked_correction_rejected");
    }

    const QString correctionPrivacyState = normalized(scope.correctionPrivacyState);
    if (!correctionPrivacyState.isEmpty() && correctionPrivacyState != QStringLiteral("active"))
    {
        if (eligibility != nullptr)
        {
            eligibility->relatedStatePassed = false;
        }
        if (correctionPrivacyState == QStringLiteral("deleted"))
        {
            return QStringLiteral("linked_correction_deleted");
        }
        if (correctionPrivacyState == QStringLiteral("redacted"))
        {
            return QStringLiteral("linked_correction_redacted");
        }
        if (correctionPrivacyState == QStringLiteral("archived"))
        {
            return QStringLiteral("linked_correction_archived");
        }
        return QStringLiteral("privacy_state_not_active");
    }

    if (scope.phraseIdentityKnown && !scope.phraseIdentityValid)
    {
        if (eligibility != nullptr)
        {
            eligibility->phraseIdentityPassed = false;
        }
        return QStringLiteral("phrase_identity_invalid");
    }
    if (scope.scopeGateKnown && !scope.scopeGatePassed)
    {
        if (eligibility != nullptr)
        {
            eligibility->scopeGatePassed = false;
        }
        return QStringLiteral("scope_gate_failed");
    }
    if (scope.conflictBlocked)
    {
        if (eligibility != nullptr)
        {
            eligibility->conflictFree = false;
        }
        return QStringLiteral("conflict_blocks_memory");
    }

    if (eligibility != nullptr)
    {
        eligibility->relatedStatePassed = true;
        eligibility->phraseIdentityPassed = true;
        eligibility->scopeGatePassed = true;
        eligibility->conflictFree = true;
    }
    return {};
}

void finalizeEligibility(GameMemoryRuntimeEligibility *eligibility,
                         const GameMemoryRuntimeScope &scope)
{
    if (eligibility == nullptr)
    {
        return;
    }

    eligibility->enabled = scope.enabled;
    eligibility->statePassed = eligibility->memoryState == QStringLiteral("active");
    eligibility->privacyPassed = eligibility->privacyState == QStringLiteral("active");
    applyScopeChecks(eligibility, scope);
    const QString relatedReason = relatedBlockReason(scope, eligibility);

    auto block = [&](const QString &reason) {
        eligibility->eligible = false;
        eligibility->blocked = true;
        eligibility->reason = reason;
    };

    if (!scope.enabled)
    {
        block(QStringLiteral("runtime_memory_disabled"));
    }
    else if (!eligibility->statePassed)
    {
        block(QStringLiteral("memory_state_not_active"));
    }
    else if (!eligibility->privacyPassed)
    {
        block(QStringLiteral("privacy_state_not_active"));
    }
    else if (eligibility->memoryType != QStringLiteral("correction_phrase_translation"))
    {
        block(QStringLiteral("unsupported_memory_type"));
    }
    else if (eligibility->ingestionVersion != 1)
    {
        block(QStringLiteral("unsupported_ingestion_version"));
    }
    else if (!eligibility->hasFullText)
    {
        block(QStringLiteral("full_text_cleared"));
    }
    else if (eligibility->gameId.trimmed().isEmpty())
    {
        block(QStringLiteral("missing_game_scope"));
    }
    else if (!eligibility->gameScopeMatched)
    {
        block(QStringLiteral("game_scope_mismatch"));
    }
    else if (!eligibility->languageScopeMatched)
    {
        block(QStringLiteral("language_scope_mismatch"));
    }
    else if (!eligibility->profileScopeMatched)
    {
        block(QStringLiteral("profile_scope_mismatch"));
    }
    else if (!relatedReason.isEmpty())
    {
        block(relatedReason);
    }
    else
    {
        eligibility->eligible = true;
        eligibility->blocked = false;
        eligibility->reason = QStringLiteral("runtime_consumption_not_enabled");
    }

    eligibility->promptPolicyDefined = false;
    eligibility->runtimeConsumable = false;
}

GameMemoryRuntimeEligibility evaluateAuditEntry(const GameMemoryAuditEntry &entry,
                                                const GameMemoryRuntimeScope &scope)
{
    GameMemoryRuntimeEligibility eligibility;
    populateCommon(&eligibility,
                   entry.memoryRecordId,
                   entry.candidateId,
                   entry.approvalId,
                   entry.correctionId,
                   entry.phraseIdentityId,
                   entry.gameId,
                   entry.profileId,
                   entry.profileKey,
                   entry.sourceLanguage,
                   entry.targetLanguage,
                   entry.memoryState,
                   entry.privacyState,
                   entry.memoryType,
                   entry.ingestionVersion,
                   entry.hasFullText,
                   entry.sourceTextLength,
                   entry.correctedTextLength);
    eligibility.diagnosticsEnabled = scope.diagnosticsEnabled;
    finalizeEligibility(&eligibility, scope);
    logEligibilityEvent(eligibility.blocked
                            ? QStringLiteral("LIVEGAME_PHASE4_GAME_MEMORY_RUNTIME_ELIGIBILITY_BLOCKED")
                            : QStringLiteral("LIVEGAME_PHASE4_GAME_MEMORY_RUNTIME_ELIGIBILITY_EVALUATED"),
                        eligibility);
    return eligibility;
}
}

GameMemoryRuntimeEligibility GameMemoryRuntimeEligibilityModel::evaluateRecord(
    const GameMemoryRecord &record,
    const GameMemoryRuntimeScope &scope) const
{
    GameMemoryRuntimeEligibility eligibility;
    populateCommon(&eligibility,
                   record.memoryRecordId,
                   record.candidateId,
                   record.approvalId,
                   record.correctionId,
                   record.phraseIdentityId,
                   record.gameId,
                   record.profileId,
                   record.profileKey,
                   record.sourceLanguage,
                   record.targetLanguage,
                   record.memoryState,
                   record.privacyState,
                   record.memoryType,
                   record.ingestionVersion,
                   !record.sourceText.isEmpty() || !record.correctedTranslatedText.isEmpty(),
                   record.sourceText.size(),
                   record.correctedTranslatedText.size());
    eligibility.diagnosticsEnabled = scope.diagnosticsEnabled;
    finalizeEligibility(&eligibility, scope);
    logEligibilityEvent(eligibility.blocked
                            ? QStringLiteral("LIVEGAME_PHASE4_GAME_MEMORY_RUNTIME_ELIGIBILITY_BLOCKED")
                            : QStringLiteral("LIVEGAME_PHASE4_GAME_MEMORY_RUNTIME_ELIGIBILITY_EVALUATED"),
                        eligibility);
    return eligibility;
}

GameMemoryRuntimeEligibilitySnapshot GameMemoryRuntimeEligibilityModel::evaluateSnapshot(
    const GameMemoryReadbackResult &readback,
    const GameMemoryRuntimeScope &scope) const
{
    GameMemoryRuntimeEligibilitySnapshot snapshot;
    snapshot.enabled = scope.enabled;
    snapshot.diagnosticsEnabled = scope.diagnosticsEnabled;

    if (!scope.enabled)
    {
        snapshot.reason = QStringLiteral("runtime_memory_disabled");
        for (const GameMemoryAuditEntry &entry : readback.entries)
        {
            GameMemoryRuntimeEligibility eligibility = evaluateAuditEntry(entry, scope);
            snapshot.entries.append(eligibility);
            ++snapshot.blockedCount;
        }
        snapshot.recordCount = snapshot.entries.size();
        logSummary(snapshot);
        return snapshot;
    }

    if (!readback.published)
    {
        snapshot.reason = readback.reason.trimmed().isEmpty()
            ? QStringLiteral("readback_not_published")
            : readback.reason.trimmed();
        logSummary(snapshot);
        return snapshot;
    }

    snapshot.entries.reserve(readback.entries.size());
    for (const GameMemoryAuditEntry &entry : readback.entries)
    {
        const GameMemoryRuntimeEligibility eligibility = evaluateAuditEntry(entry, scope);
        snapshot.entries.append(eligibility);
        if (eligibility.eligible)
        {
            ++snapshot.eligibleCount;
        }
        else
        {
            ++snapshot.blockedCount;
        }
    }

    snapshot.recordCount = snapshot.entries.size();
    snapshot.published = true;
    snapshot.reason = QStringLiteral("runtime_eligibility_snapshot_published");
    logSummary(snapshot);
    return snapshot;
}
