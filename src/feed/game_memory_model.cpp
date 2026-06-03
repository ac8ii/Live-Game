#include "feed/game_memory_model.h"

#include "core/logging.h"
#include "core/pipeline_diagnostics.h"
#include "feed/game_memory_store.h"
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

QString normalizedMemoryType(const QString &memoryType)
{
    return memoryType.trimmed().toCaseFolded();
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

QString firstIdentityFor(const GameMemoryRecord &record)
{
    if (!record.candidateId.trimmed().isEmpty())
    {
        return record.candidateId.trimmed();
    }
    if (!record.approvalId.trimmed().isEmpty())
    {
        return record.approvalId.trimmed();
    }
    if (!record.correctionId.trimmed().isEmpty())
    {
        return record.correctionId.trimmed();
    }
    return record.phraseIdentityId.trimmed();
}
}

GameMemoryModelResult GameMemoryModel::addRecord(GameMemoryRecord record, const bool enabled)
{
    GameMemoryModelResult result;
    normalizeRecord(&record);

    const QString validationError = validateRecord(record, enabled, false);
    if (!validationError.isEmpty())
    {
        result.rejected = true;
        result.reason = validationError;
        emitDiagnostic(QStringLiteral("LIVEGAME_PHASE4_GAME_MEMORY_RECORD_REJECTED"),
                       record,
                       result,
                       enabled,
                       result.reason);
        return result;
    }

    record.memoryRecordId = makeMemoryRecordId(record);
    const int existingIndex = findRecordIndex(record);
    if (existingIndex >= 0)
    {
        if (record.createdAtMs <= 0)
        {
            record.createdAtMs = m_records.at(existingIndex).createdAtMs;
        }
        m_records[existingIndex] = record;
        result.reason = QStringLiteral("updated_existing_memory_record");
    }
    else
    {
        m_records.append(record);
        result.reason = QStringLiteral("added_new_memory_record");
    }

    result.accepted = true;
    result.memoryRecordId = record.memoryRecordId;
    emitDiagnostic(QStringLiteral("LIVEGAME_PHASE4_GAME_MEMORY_RECORD_ACCEPTED"),
                   record,
                   result,
                   enabled,
                   result.reason);
    emitSummary();
    return result;
}

GameMemoryModelResult GameMemoryModel::revokeRecord(const QString &memoryRecordId,
                                                    const QString &reason,
                                                    const bool enabled)
{
    return updateRecordState(memoryRecordId,
                             QStringLiteral("revoked"),
                             QStringLiteral("LIVEGAME_PHASE4_GAME_MEMORY_RECORD_REVOKED"),
                             reason,
                             false,
                             enabled);
}

GameMemoryModelResult GameMemoryModel::invalidateRecord(const QString &memoryRecordId,
                                                        const QString &reason,
                                                        const bool enabled)
{
    return updateRecordState(memoryRecordId,
                             QStringLiteral("invalidated"),
                             QStringLiteral("LIVEGAME_PHASE4_GAME_MEMORY_RECORD_INVALIDATED"),
                             reason,
                             false,
                             enabled);
}

GameMemoryModelResult GameMemoryModel::tombstoneRecord(const QString &memoryRecordId,
                                                       const QString &reason,
                                                       const bool clearFullText,
                                                       const bool enabled)
{
    return updateRecordState(memoryRecordId,
                             QStringLiteral("tombstoned"),
                             QStringLiteral("LIVEGAME_PHASE4_GAME_MEMORY_RECORD_TOMBSTONED"),
                             reason,
                             clearFullText,
                             enabled);
}

GameMemoryModelResult GameMemoryModel::importRecordFromStore(GameMemoryRecord record)
{
    GameMemoryModelResult result;
    normalizeRecord(&record);

    QString error;
    if (!isValidPersistedRecord(record, &error))
    {
        result.rejected = true;
        result.reason = error;
        emitDiagnostic(QStringLiteral("LIVEGAME_PHASE4_GAME_MEMORY_RECORD_REJECTED"),
                       record,
                       result,
                       true,
                       result.reason);
        return result;
    }

    const int existingIndex = findRecordIndex(record);
    if (existingIndex >= 0)
    {
        m_records[existingIndex] = record;
    }
    else
    {
        m_records.append(record);
    }
    result.accepted = true;
    result.memoryRecordId = record.memoryRecordId;
    result.reason = QStringLiteral("loaded_memory_record");
    return result;
}

GameMemoryStoreResult GameMemoryModel::loadFromStore(const GameMemoryStore &store,
                                                     const bool enabled)
{
    return store.load(this, enabled);
}

GameMemoryStoreResult GameMemoryModel::saveToStore(const GameMemoryStore &store,
                                                   const bool enabled) const
{
    return store.save(*this, enabled);
}

QVector<GameMemoryRecord> GameMemoryModel::records() const
{
    return m_records;
}

GameMemoryRecord GameMemoryModel::recordForId(const QString &memoryRecordId) const
{
    const int index = findRecordIndexById(memoryRecordId);
    return index >= 0 ? m_records.at(index) : GameMemoryRecord();
}

GameMemoryRecord GameMemoryModel::recordForCandidateId(const QString &candidateId) const
{
    for (const GameMemoryRecord &record : m_records)
    {
        if (sameId(record.candidateId, candidateId))
        {
            return record;
        }
    }
    return {};
}

GameMemoryRecord GameMemoryModel::recordForPhraseIdentityId(const QString &phraseIdentityId) const
{
    for (const GameMemoryRecord &record : m_records)
    {
        if (sameId(record.phraseIdentityId, phraseIdentityId))
        {
            return record;
        }
    }
    return {};
}

int GameMemoryModel::size() const
{
    return m_records.size();
}

bool GameMemoryModel::isEmpty() const
{
    return m_records.isEmpty();
}

void GameMemoryModel::clear()
{
    m_records.clear();
    emitSummary();
}

bool GameMemoryModel::isValidMemoryState(const QString &state)
{
    const QString normalized = normalizedState(state);
    return normalized == QStringLiteral("active")
        || normalized == QStringLiteral("revoked")
        || normalized == QStringLiteral("invalidated")
        || normalized == QStringLiteral("blocked")
        || normalized == QStringLiteral("tombstoned");
}

bool GameMemoryModel::isValidMemoryType(const QString &memoryType)
{
    return normalizedMemoryType(memoryType) == QStringLiteral("correction_phrase_translation");
}

bool GameMemoryModel::isValidPersistedRecord(const GameMemoryRecord &record, QString *error)
{
    GameMemoryModel model;
    const QString validationError = model.validateRecord(record, true, true);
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

QString GameMemoryModel::validateRecord(const GameMemoryRecord &record,
                                        const bool enabled,
                                        const bool persisted) const
{
    if (!enabled)
    {
        return QStringLiteral("feature_flag_disabled");
    }
    if (record.candidateId.trimmed().isEmpty())
    {
        return QStringLiteral("missing_candidate_id");
    }
    if (record.approvalId.trimmed().isEmpty())
    {
        return QStringLiteral("missing_approval_id");
    }
    if (record.correctionId.trimmed().isEmpty())
    {
        return QStringLiteral("missing_correction_id");
    }
    if (record.phraseIdentityId.trimmed().isEmpty())
    {
        return QStringLiteral("missing_phrase_identity");
    }
    if (record.gameId.trimmed().isEmpty())
    {
        return QStringLiteral("missing_game_scope");
    }
    if (record.sourceLanguage.trimmed().isEmpty()
        || record.targetLanguage.trimmed().isEmpty())
    {
        return QStringLiteral("missing_language_scope");
    }
    if (record.sourceHash.trimmed().isEmpty())
    {
        return QStringLiteral("missing_source_hash");
    }
    if (record.correctedTranslationHash.trimmed().isEmpty())
    {
        return QStringLiteral("missing_corrected_translation_hash");
    }
    if (!isValidMemoryType(record.memoryType))
    {
        return QStringLiteral("unsupported_memory_type");
    }
    if (!isValidMemoryState(record.memoryState))
    {
        return QStringLiteral("invalid_memory_state");
    }
    if (record.ingestionVersion < 1)
    {
        return QStringLiteral("invalid_ingestion_version");
    }
    if (persisted && record.memoryRecordId.trimmed().isEmpty())
    {
        return QStringLiteral("missing_memory_record_id");
    }

    const QString state = normalizedState(record.memoryState);
    const QString privacyState = normalizedPrivacyState(record.privacyState);
    if (!persisted && state != QStringLiteral("active"))
    {
        return QStringLiteral("memory_record_must_start_active");
    }
    if (state == QStringLiteral("active") && privacyState != QStringLiteral("active"))
    {
        return QStringLiteral("privacy_state_not_active");
    }
    if (state == QStringLiteral("active")
        && (record.sourceText.trimmed().isEmpty()
            || record.correctedTranslatedText.trimmed().isEmpty()))
    {
        return QStringLiteral("missing_full_text");
    }
    if (!persisted
        && record.correctedTranslatedText.trimmed().isEmpty())
    {
        return QStringLiteral("empty_corrected_translation");
    }

    return {};
}

void GameMemoryModel::normalizeRecord(GameMemoryRecord *record) const
{
    if (record == nullptr)
    {
        return;
    }
    record->memoryRecordId = record->memoryRecordId.trimmed();
    record->candidateId = record->candidateId.trimmed();
    record->approvalId = record->approvalId.trimmed();
    record->correctionId = record->correctionId.trimmed();
    record->phraseIdentityId = record->phraseIdentityId.trimmed();
    record->phraseScopeKeyHash = record->phraseScopeKeyHash.trimmed();
    record->gameId = record->gameId.trimmed();
    record->profileId = record->profileId.trimmed();
    record->profileKey = record->profileKey.trimmed();
    record->sourceLanguage = record->sourceLanguage.trimmed();
    record->targetLanguage = record->targetLanguage.trimmed();
    record->sourceHash = record->sourceHash.trimmed();
    record->correctedTranslationHash = record->correctedTranslationHash.trimmed();
    record->originalTranslationHash = record->originalTranslationHash.trimmed();
    record->memoryType = normalizedMemoryType(record->memoryType);
    if (record->memoryType.isEmpty())
    {
        record->memoryType = QStringLiteral("correction_phrase_translation");
    }
    record->memoryState = normalizedState(record->memoryState);
    if (record->memoryState.isEmpty())
    {
        record->memoryState = QStringLiteral("active");
    }
    record->provenance = record->provenance.trimmed();
    record->privacyState = normalizedPrivacyState(record->privacyState);
    const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
    if (record->createdAtMs <= 0)
    {
        record->createdAtMs = nowMs;
    }
    if (record->updatedAtMs <= 0)
    {
        record->updatedAtMs = record->createdAtMs;
    }
    if (record->memoryState == QStringLiteral("revoked") && record->revokedAtMs <= 0)
    {
        record->revokedAtMs = record->updatedAtMs;
    }
    if (record->memoryState == QStringLiteral("invalidated") && record->invalidatedAtMs <= 0)
    {
        record->invalidatedAtMs = record->updatedAtMs;
    }
    if (record->memoryState == QStringLiteral("tombstoned") && record->tombstonedAtMs <= 0)
    {
        record->tombstonedAtMs = record->updatedAtMs;
    }
}

int GameMemoryModel::findRecordIndex(const GameMemoryRecord &record) const
{
    for (int index = 0; index < m_records.size(); ++index)
    {
        const GameMemoryRecord &existing = m_records.at(index);
        if (sameId(existing.memoryRecordId, record.memoryRecordId)
            || sameId(existing.candidateId, record.candidateId))
        {
            return index;
        }
    }
    return -1;
}

int GameMemoryModel::findRecordIndexById(const QString &memoryRecordId) const
{
    for (int index = 0; index < m_records.size(); ++index)
    {
        if (sameId(m_records.at(index).memoryRecordId, memoryRecordId))
        {
            return index;
        }
    }
    return -1;
}

QString GameMemoryModel::makeMemoryRecordId(const GameMemoryRecord &record) const
{
    if (!record.memoryRecordId.trimmed().isEmpty())
    {
        return record.memoryRecordId.trimmed();
    }
    const QString seed = QStringLiteral("%1|%2|%3|%4")
        .arg(firstIdentityFor(record).toCaseFolded(),
             record.phraseIdentityId,
             record.sourceHash,
             record.correctedTranslationHash);
    return QStringLiteral("game-memory:%1").arg(sha256Hex(seed).left(24));
}

GameMemoryModelResult GameMemoryModel::updateRecordState(const QString &memoryRecordId,
                                                         const QString &state,
                                                         const QString &eventName,
                                                         const QString &reason,
                                                         const bool clearFullText,
                                                         const bool enabled)
{
    GameMemoryModelResult result;
    if (!enabled)
    {
        result.rejected = true;
        result.reason = QStringLiteral("feature_flag_disabled");
        emitDiagnostic(QStringLiteral("LIVEGAME_PHASE4_GAME_MEMORY_RECORD_REJECTED"),
                       {},
                       result,
                       false,
                       result.reason);
        return result;
    }

    const int index = findRecordIndexById(memoryRecordId);
    if (index < 0)
    {
        result.rejected = true;
        result.reason = QStringLiteral("memory_record_not_found");
        emitDiagnostic(QStringLiteral("LIVEGAME_PHASE4_GAME_MEMORY_RECORD_REJECTED"),
                       {},
                       result,
                       enabled,
                       result.reason);
        return result;
    }

    GameMemoryRecord record = m_records.at(index);
    record.memoryState = normalizedState(state);
    record.updatedAtMs = QDateTime::currentMSecsSinceEpoch();
    if (record.memoryState == QStringLiteral("revoked"))
    {
        record.revokedAtMs = record.updatedAtMs;
    }
    else if (record.memoryState == QStringLiteral("invalidated"))
    {
        record.invalidatedAtMs = record.updatedAtMs;
    }
    else if (record.memoryState == QStringLiteral("tombstoned"))
    {
        record.tombstonedAtMs = record.updatedAtMs;
        if (clearFullText)
        {
            record.sourceText.clear();
            record.correctedTranslatedText.clear();
        }
    }
    if (!reason.trimmed().isEmpty())
    {
        record.metadataOnlyAuditFields.insert(QStringLiteral("stateChangeReason"), reason.trimmed());
    }
    m_records[index] = record;

    result.accepted = true;
    result.memoryRecordId = record.memoryRecordId;
    result.reason = reason.trimmed().isEmpty()
        ? QStringLiteral("memory_record_state_updated")
        : reason.trimmed();
    emitDiagnostic(eventName, record, result, enabled, result.reason);
    emitSummary();
    return result;
}

void GameMemoryModel::emitDiagnostic(const QString &eventName,
                                     const GameMemoryRecord &record,
                                     const GameMemoryModelResult &result,
                                     const bool enabled,
                                     const QString &reason) const
{
    QJsonObject fields;
    fields.insert(QStringLiteral("enabled"), enabled);
    fields.insert(QStringLiteral("memoryRecordId"),
                  result.memoryRecordId.isEmpty() ? record.memoryRecordId : result.memoryRecordId);
    fields.insert(QStringLiteral("candidateId"), record.candidateId);
    fields.insert(QStringLiteral("approvalId"), record.approvalId);
    fields.insert(QStringLiteral("correctionId"), record.correctionId);
    fields.insert(QStringLiteral("phraseIdentityId"), record.phraseIdentityId);
    fields.insert(QStringLiteral("gameId"), record.gameId);
    fields.insert(QStringLiteral("profileId"), record.profileId);
    fields.insert(QStringLiteral("memoryType"), record.memoryType);
    fields.insert(QStringLiteral("memoryState"), record.memoryState);
    fields.insert(QStringLiteral("privacyState"), record.privacyState);
    fields.insert(QStringLiteral("sourceTextLength"), record.sourceText.size());
    fields.insert(QStringLiteral("correctedTextLength"), record.correctedTranslatedText.size());
    fields.insert(QStringLiteral("recordCount"), m_records.size());
    fields.insert(QStringLiteral("success"), result.accepted);
    fields.insert(QStringLiteral("reason"), reason);
    fields.insert(QStringLiteral("fullTextLogged"), false);
    PipelineDiagnostics::logEvent(eventName, fields);
    logInfo(QStringLiteral("GameMemory"),
            QStringLiteral("%1 enabled=%2 memoryRecordId=%3 candidateId=%4 approvalId=%5 correctionId=%6 phraseIdentityId=%7 gameId=%8 profileId=%9 memoryType=%10 memoryState=%11 privacyState=%12 sourceTextLength=%13 correctedTextLength=%14 recordCount=%15 success=%16 reason=%17 fullTextLogged=false")
                .arg(eventName,
                     enabled ? QStringLiteral("true") : QStringLiteral("false"),
                     fields.value(QStringLiteral("memoryRecordId")).toString().isEmpty()
                         ? QStringLiteral("-")
                         : fields.value(QStringLiteral("memoryRecordId")).toString(),
                     record.candidateId.isEmpty() ? QStringLiteral("-") : record.candidateId,
                     record.approvalId.isEmpty() ? QStringLiteral("-") : record.approvalId,
                     record.correctionId.isEmpty() ? QStringLiteral("-") : record.correctionId,
                     record.phraseIdentityId.isEmpty() ? QStringLiteral("-") : record.phraseIdentityId,
                     record.gameId.isEmpty() ? QStringLiteral("-") : record.gameId,
                     record.profileId.isEmpty() ? QStringLiteral("-") : record.profileId,
                     record.memoryType.isEmpty() ? QStringLiteral("-") : record.memoryType,
                     record.memoryState.isEmpty() ? QStringLiteral("-") : record.memoryState,
                     record.privacyState.isEmpty() ? QStringLiteral("-") : record.privacyState,
                     QString::number(record.sourceText.size()),
                     QString::number(record.correctedTranslatedText.size()),
                     QString::number(m_records.size()),
                     result.accepted ? QStringLiteral("true") : QStringLiteral("false"),
                     reason.isEmpty() ? QStringLiteral("-") : reason));
}

void GameMemoryModel::emitSummary() const
{
    int activeCount = 0;
    int revokedCount = 0;
    int invalidatedCount = 0;
    int blockedCount = 0;
    int tombstonedCount = 0;
    for (const GameMemoryRecord &record : m_records)
    {
        const QString state = normalizedState(record.memoryState);
        if (state == QStringLiteral("active"))
        {
            ++activeCount;
        }
        else if (state == QStringLiteral("revoked"))
        {
            ++revokedCount;
        }
        else if (state == QStringLiteral("invalidated"))
        {
            ++invalidatedCount;
        }
        else if (state == QStringLiteral("blocked"))
        {
            ++blockedCount;
        }
        else if (state == QStringLiteral("tombstoned"))
        {
            ++tombstonedCount;
        }
    }

    QJsonObject fields;
    fields.insert(QStringLiteral("recordCount"), m_records.size());
    fields.insert(QStringLiteral("activeCount"), activeCount);
    fields.insert(QStringLiteral("revokedCount"), revokedCount);
    fields.insert(QStringLiteral("invalidatedCount"), invalidatedCount);
    fields.insert(QStringLiteral("blockedCount"), blockedCount);
    fields.insert(QStringLiteral("tombstonedCount"), tombstonedCount);
    fields.insert(QStringLiteral("fullTextLogged"), false);
    PipelineDiagnostics::logEvent(QStringLiteral("LIVEGAME_PHASE4_GAME_MEMORY_SUMMARY"), fields);
    logInfo(QStringLiteral("GameMemory"),
            QStringLiteral("LIVEGAME_PHASE4_GAME_MEMORY_SUMMARY recordCount=%1 activeCount=%2 revokedCount=%3 invalidatedCount=%4 blockedCount=%5 tombstonedCount=%6 fullTextLogged=false")
                .arg(QString::number(m_records.size()),
                     QString::number(activeCount),
                     QString::number(revokedCount),
                     QString::number(invalidatedCount),
                     QString::number(blockedCount),
                     QString::number(tombstonedCount)));
}
