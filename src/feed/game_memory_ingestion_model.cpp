#include "feed/game_memory_ingestion_model.h"

#include "core/logging.h"
#include "core/pipeline_diagnostics.h"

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

QString normalizedState(const QString &state)
{
    return state.trimmed().toCaseFolded();
}

bool hasRecordIdentity(const GameMemoryRecord &record)
{
    return !record.memoryRecordId.trimmed().isEmpty()
        || !record.candidateId.trimmed().isEmpty()
        || !record.phraseIdentityId.trimmed().isEmpty();
}

bool activeRecordForSamePhraseExists(const GameMemoryModel &memoryModel,
                                     const TranslationCorrectionMemoryCandidate &candidate)
{
    const GameMemoryRecord phraseRecord =
        memoryModel.recordForPhraseIdentityId(candidate.phraseIdentityId);
    if (!hasRecordIdentity(phraseRecord))
    {
        return false;
    }
    return normalizedState(phraseRecord.memoryState) == QStringLiteral("active")
        && !sameId(phraseRecord.candidateId, candidate.candidateId);
}

GameMemoryIngestionResult baseResultFor(const TranslationCorrectionMemoryCandidate &candidate)
{
    GameMemoryIngestionResult result;
    result.candidateId = candidate.candidateId;
    result.approvalId = candidate.approvalId;
    result.correctionId = candidate.correctionId;
    result.phraseIdentityId = candidate.phraseIdentityId;
    result.gameId = candidate.gameId;
    result.profileId = candidate.profileId;
    return result;
}

GameMemoryRecord makeMemoryRecord(const TranslationCorrectionMemoryCandidate &candidate,
                                  const TranslationCorrectionMemoryTextResolutionResult &resolution)
{
    GameMemoryRecord record;
    record.candidateId = candidate.candidateId;
    record.approvalId = candidate.approvalId;
    record.correctionId = candidate.correctionId;
    record.phraseIdentityId = candidate.phraseIdentityId;
    record.phraseScopeKeyHash = candidate.phraseScopeKeyHash;
    record.gameId = candidate.gameId;
    record.profileId = candidate.profileId;
    record.profileKey = candidate.profileKey;
    record.sourceLanguage = resolution.sourceLanguage.trimmed().isEmpty()
        ? candidate.sourceLanguage
        : resolution.sourceLanguage;
    record.targetLanguage = resolution.targetLanguage.trimmed().isEmpty()
        ? candidate.targetLanguage
        : resolution.targetLanguage;
    record.sourceText = resolution.sourceText;
    record.correctedTranslatedText = resolution.correctedTranslatedText;
    record.sourceHash = resolution.sourceHash.trimmed().isEmpty()
        ? candidate.sourceHash
        : resolution.sourceHash;
    record.correctedTranslationHash = resolution.correctedTranslationHash.trimmed().isEmpty()
        ? candidate.correctedTranslationHash
        : resolution.correctedTranslationHash;
    record.originalTranslationHash = resolution.originalTranslationHash.trimmed().isEmpty()
        ? candidate.originalTranslationHash
        : resolution.originalTranslationHash;
    record.memoryType = QStringLiteral("correction_phrase_translation");
    record.memoryState = QStringLiteral("active");
    const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
    record.createdAtMs = nowMs;
    record.updatedAtMs = nowMs;
    record.provenance = QStringLiteral("controlled_correction_memory_ingestion");
    record.privacyState = QStringLiteral("active");
    record.ingestionVersion = 1;
    record.metadataOnlyAuditFields.insert(QStringLiteral("candidateStateAtIngestion"),
                                          candidate.candidateState);
    record.metadataOnlyAuditFields.insert(QStringLiteral("approvalStateAtIngestion"),
                                          candidate.approvalState);
    record.metadataOnlyAuditFields.insert(QStringLiteral("scopeGateReason"),
                                          candidate.scopeGateReason);
    record.metadataOnlyAuditFields.insert(QStringLiteral("phraseIdentityReason"),
                                          candidate.phraseIdentityReason);
    record.metadataOnlyAuditFields.insert(QStringLiteral("conflictCount"),
                                          candidate.conflictIds.size());
    return record;
}
}

GameMemoryIngestionResult GameMemoryIngestionModel::ingestCandidate(
    const QString &candidateId,
    const TranslationCorrectionMemoryCandidateModel &candidateModel,
    const TranslationCorrectionMemoryApprovalModel &approvalModel,
    const TranslationCorrectionModel &correctionModel,
    const TranslationCorrectionReviewQueueItem *queueItem,
    const TranslationCorrectionConflictSnapshot *conflicts,
    GameMemoryModel *memoryModel,
    GameMemoryStore *memoryStore,
    const bool enabled) const
{
    auto finishRejected = [&](GameMemoryIngestionResult result,
                              const QString &reason,
                              const int sourceTextLength = 0,
                              const int correctedTextLength = 0) {
        result.accepted = false;
        result.rejected = true;
        result.reason = reason;
        emitDiagnostic(QStringLiteral("LIVEGAME_PHASE4_GAME_MEMORY_INGESTION_REJECTED"),
                       result,
                       sourceTextLength,
                       correctedTextLength,
                       enabled);
        return result;
    };

    auto finishAccepted = [&](GameMemoryIngestionResult result,
                              const int sourceTextLength,
                              const int correctedTextLength) {
        result.accepted = true;
        result.rejected = false;
        if (result.reason.trimmed().isEmpty())
        {
            result.reason = QStringLiteral("memory_ingestion_accepted");
        }
        emitDiagnostic(QStringLiteral("LIVEGAME_PHASE4_GAME_MEMORY_INGESTION_ACCEPTED"),
                       result,
                       sourceTextLength,
                       correctedTextLength,
                       enabled);
        return result;
    };

    GameMemoryIngestionResult emptyResult;
    emptyResult.candidateId = candidateId.trimmed();
    if (!enabled)
    {
        return finishRejected(emptyResult, QStringLiteral("feature_flag_disabled"));
    }
    if (memoryModel == nullptr)
    {
        return finishRejected(emptyResult, QStringLiteral("memory_model_unavailable"));
    }

    const TranslationCorrectionMemoryCandidate candidate =
        candidateModel.candidateForCandidateId(candidateId);
    if (candidate.candidateId.trimmed().isEmpty())
    {
        return finishRejected(emptyResult, QStringLiteral("candidate_not_found"));
    }

    GameMemoryIngestionResult result = baseResultFor(candidate);
    if (normalizedState(candidate.candidateState) != QStringLiteral("candidate"))
    {
        return finishRejected(result, QStringLiteral("candidate_not_active"));
    }
    if (!candidate.metadataOnly)
    {
        return finishRejected(result, QStringLiteral("candidate_not_metadata_only"));
    }
    if (candidate.approvalId.trimmed().isEmpty()
        || candidate.correctionId.trimmed().isEmpty()
        || candidate.phraseIdentityId.trimmed().isEmpty()
        || candidate.gameId.trimmed().isEmpty())
    {
        return finishRejected(result, QStringLiteral("candidate_missing_required_metadata"));
    }

    if (hasRecordIdentity(memoryModel->recordForCandidateId(candidate.candidateId)))
    {
        return finishRejected(result, QStringLiteral("memory_record_already_exists"));
    }
    if (activeRecordForSamePhraseExists(*memoryModel, candidate))
    {
        return finishRejected(result, QStringLiteral("active_memory_for_phrase_exists"));
    }

    const TranslationCorrectionMemoryApproval approval =
        approvalModel.approvalForApprovalId(candidate.approvalId);
    if (approval.approvalId.trimmed().isEmpty())
    {
        return finishRejected(result, QStringLiteral("approval_missing"));
    }
    if (approval.approvalState != TranslationCorrectionMemoryApprovalState::ApprovedForMemoryCandidate)
    {
        return finishRejected(result, QStringLiteral("approval_not_approved_for_memory_candidate"));
    }
    if (!approval.metadataOnly)
    {
        return finishRejected(result, QStringLiteral("approval_not_metadata_only"));
    }

    const TranslationCorrectionMemoryTextResolver resolver;
    const TranslationCorrectionMemoryTextResolutionResult resolution =
        resolver.resolve(candidate, correctionModel, &approvalModel, queueItem, conflicts, enabled);
    result.textResolved = resolution.success;
    if (!resolution.success)
    {
        return finishRejected(result,
                              resolution.reason.trimmed().isEmpty()
                                  ? QStringLiteral("text_resolution_failed")
                                  : resolution.reason);
    }

    GameMemoryRecord record = makeMemoryRecord(candidate, resolution);
    const GameMemoryModelResult addResult = memoryModel->addRecord(record, enabled);
    if (!addResult.accepted)
    {
        return finishRejected(result,
                              addResult.reason.trimmed().isEmpty()
                                  ? QStringLiteral("memory_model_rejected_record")
                                  : addResult.reason,
                              resolution.sourceText.size(),
                              resolution.correctedTranslatedText.size());
    }

    result.memoryRecordId = addResult.memoryRecordId;
    result.recordCreated = true;
    result.reason = QStringLiteral("memory_ingestion_accepted");

    if (memoryStore != nullptr)
    {
        const GameMemoryStoreResult saveResult = memoryModel->saveToStore(*memoryStore, enabled);
        result.storeSaved = saveResult.success && saveResult.reason == QStringLiteral("saved");
        if (!result.storeSaved)
        {
            return finishRejected(result,
                                  QStringLiteral("store_save_failed"),
                                  resolution.sourceText.size(),
                                  resolution.correctedTranslatedText.size());
        }
    }

    return finishAccepted(result,
                          resolution.sourceText.size(),
                          resolution.correctedTranslatedText.size());
}

void GameMemoryIngestionModel::emitDiagnostic(const QString &eventName,
                                              const GameMemoryIngestionResult &result,
                                              const int sourceTextLength,
                                              const int correctedTextLength,
                                              const bool enabled) const
{
    QJsonObject fields;
    fields.insert(QStringLiteral("enabled"), enabled);
    fields.insert(QStringLiteral("accepted"), result.accepted);
    fields.insert(QStringLiteral("rejected"), result.rejected);
    fields.insert(QStringLiteral("reason"), result.reason);
    fields.insert(QStringLiteral("memoryRecordId"), result.memoryRecordId);
    fields.insert(QStringLiteral("candidateId"), result.candidateId);
    fields.insert(QStringLiteral("approvalId"), result.approvalId);
    fields.insert(QStringLiteral("correctionId"), result.correctionId);
    fields.insert(QStringLiteral("phraseIdentityId"), result.phraseIdentityId);
    fields.insert(QStringLiteral("gameId"), result.gameId);
    fields.insert(QStringLiteral("profileId"), result.profileId);
    fields.insert(QStringLiteral("textResolved"), result.textResolved);
    fields.insert(QStringLiteral("recordCreated"), result.recordCreated);
    fields.insert(QStringLiteral("storeSaved"), result.storeSaved);
    fields.insert(QStringLiteral("sourceTextLength"), sourceTextLength);
    fields.insert(QStringLiteral("correctedTextLength"), correctedTextLength);
    fields.insert(QStringLiteral("fullTextLogged"), false);
    PipelineDiagnostics::logEvent(eventName, fields);
    PipelineDiagnostics::logEvent(QStringLiteral("LIVEGAME_PHASE4_GAME_MEMORY_INGESTION_SUMMARY"), fields);
    logInfo(QStringLiteral("GameMemoryIngestion"),
            QStringLiteral("%1 enabled=%2 accepted=%3 rejected=%4 reason=%5 memoryRecordId=%6 candidateId=%7 approvalId=%8 correctionId=%9 phraseIdentityId=%10 gameId=%11 profileId=%12 textResolved=%13 recordCreated=%14 storeSaved=%15 sourceTextLength=%16 correctedTextLength=%17 fullTextLogged=false")
                .arg(eventName,
                     enabled ? QStringLiteral("true") : QStringLiteral("false"),
                     result.accepted ? QStringLiteral("true") : QStringLiteral("false"),
                     result.rejected ? QStringLiteral("true") : QStringLiteral("false"),
                     result.reason.isEmpty() ? QStringLiteral("-") : result.reason,
                     result.memoryRecordId.isEmpty() ? QStringLiteral("-") : result.memoryRecordId,
                     result.candidateId.isEmpty() ? QStringLiteral("-") : result.candidateId,
                     result.approvalId.isEmpty() ? QStringLiteral("-") : result.approvalId,
                     result.correctionId.isEmpty() ? QStringLiteral("-") : result.correctionId,
                     result.phraseIdentityId.isEmpty() ? QStringLiteral("-") : result.phraseIdentityId,
                     result.gameId.isEmpty() ? QStringLiteral("-") : result.gameId,
                     result.profileId.isEmpty() ? QStringLiteral("-") : result.profileId,
                     result.textResolved ? QStringLiteral("true") : QStringLiteral("false"),
                     result.recordCreated ? QStringLiteral("true") : QStringLiteral("false"),
                     result.storeSaved ? QStringLiteral("true") : QStringLiteral("false"),
                     QString::number(sourceTextLength),
                     QString::number(correctedTextLength)));
    logInfo(QStringLiteral("GameMemoryIngestion"),
            QStringLiteral("LIVEGAME_PHASE4_GAME_MEMORY_INGESTION_SUMMARY enabled=%1 accepted=%2 rejected=%3 reason=%4 memoryRecordId=%5 candidateId=%6 approvalId=%7 correctionId=%8 phraseIdentityId=%9 gameId=%10 profileId=%11 textResolved=%12 recordCreated=%13 storeSaved=%14 sourceTextLength=%15 correctedTextLength=%16 fullTextLogged=false")
                .arg(enabled ? QStringLiteral("true") : QStringLiteral("false"),
                     result.accepted ? QStringLiteral("true") : QStringLiteral("false"),
                     result.rejected ? QStringLiteral("true") : QStringLiteral("false"),
                     result.reason.isEmpty() ? QStringLiteral("-") : result.reason,
                     result.memoryRecordId.isEmpty() ? QStringLiteral("-") : result.memoryRecordId,
                     result.candidateId.isEmpty() ? QStringLiteral("-") : result.candidateId,
                     result.approvalId.isEmpty() ? QStringLiteral("-") : result.approvalId,
                     result.correctionId.isEmpty() ? QStringLiteral("-") : result.correctionId,
                     result.phraseIdentityId.isEmpty() ? QStringLiteral("-") : result.phraseIdentityId,
                     result.gameId.isEmpty() ? QStringLiteral("-") : result.gameId,
                     result.profileId.isEmpty() ? QStringLiteral("-") : result.profileId,
                     result.textResolved ? QStringLiteral("true") : QStringLiteral("false"),
                     result.recordCreated ? QStringLiteral("true") : QStringLiteral("false"),
                     result.storeSaved ? QStringLiteral("true") : QStringLiteral("false"),
                     QString::number(sourceTextLength),
                     QString::number(correctedTextLength)));
}
