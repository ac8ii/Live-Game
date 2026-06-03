#include "feed/game_memory_read_model.h"

#include "core/logging.h"
#include "core/pipeline_diagnostics.h"

#include <QJsonObject>

namespace
{
QString normalizedState(const QString &state)
{
    return state.trimmed().toCaseFolded();
}

void countEntryState(const GameMemoryAuditEntry &entry, GameMemoryReadbackResult *result)
{
    if (result == nullptr)
    {
        return;
    }

    const QString state = normalizedState(entry.memoryState);
    if (state == QStringLiteral("active"))
    {
        ++result->activeCount;
    }
    else if (state == QStringLiteral("revoked"))
    {
        ++result->revokedCount;
    }
    else if (state == QStringLiteral("invalidated"))
    {
        ++result->invalidatedCount;
    }
    else if (state == QStringLiteral("blocked"))
    {
        ++result->blockedCount;
    }
    else if (state == QStringLiteral("tombstoned"))
    {
        ++result->tombstonedCount;
    }
}

GameMemoryAuditEntry auditEntryFrom(const GameMemoryRecord &record)
{
    GameMemoryAuditEntry entry;
    entry.memoryRecordId = record.memoryRecordId;
    entry.candidateId = record.candidateId;
    entry.approvalId = record.approvalId;
    entry.correctionId = record.correctionId;
    entry.phraseIdentityId = record.phraseIdentityId;
    entry.phraseScopeKeyHash = record.phraseScopeKeyHash;
    entry.gameId = record.gameId;
    entry.profileId = record.profileId;
    entry.profileKey = record.profileKey;
    entry.sourceLanguage = record.sourceLanguage;
    entry.targetLanguage = record.targetLanguage;
    entry.sourceHash = record.sourceHash;
    entry.correctedTranslationHash = record.correctedTranslationHash;
    entry.originalTranslationHash = record.originalTranslationHash;
    entry.memoryType = record.memoryType;
    entry.memoryState = normalizedState(record.memoryState);
    entry.privacyState = record.privacyState;
    entry.ingestionVersion = record.ingestionVersion;
    entry.createdAtMs = record.createdAtMs;
    entry.updatedAtMs = record.updatedAtMs;
    entry.revokedAtMs = record.revokedAtMs;
    entry.invalidatedAtMs = record.invalidatedAtMs;
    entry.tombstonedAtMs = record.tombstonedAtMs;
    entry.sourceTextLength = record.sourceText.size();
    entry.correctedTextLength = record.correctedTranslatedText.size();
    entry.hasFullText = entry.sourceTextLength > 0 || entry.correctedTextLength > 0;
    entry.runtimeConsumable = false;
    entry.runtimeBlockedReason = QStringLiteral("runtime_consumption_not_enabled");
    return entry;
}

void logReadbackEvent(const QString &eventName, const GameMemoryReadbackResult &result)
{
    QJsonObject fields;
    fields.insert(QStringLiteral("enabled"), result.enabled);
    fields.insert(QStringLiteral("published"), result.published);
    fields.insert(QStringLiteral("reason"), result.reason);
    fields.insert(QStringLiteral("recordCount"), result.recordCount);
    fields.insert(QStringLiteral("activeCount"), result.activeCount);
    fields.insert(QStringLiteral("revokedCount"), result.revokedCount);
    fields.insert(QStringLiteral("invalidatedCount"), result.invalidatedCount);
    fields.insert(QStringLiteral("blockedCount"), result.blockedCount);
    fields.insert(QStringLiteral("tombstonedCount"), result.tombstonedCount);
    fields.insert(QStringLiteral("fullTextLogged"), false);
    PipelineDiagnostics::logEvent(eventName, fields);
    logInfo(QStringLiteral("GameMemoryReadback"),
            QStringLiteral("%1 enabled=%2 published=%3 reason=%4 recordCount=%5 activeCount=%6 revokedCount=%7 invalidatedCount=%8 blockedCount=%9 tombstonedCount=%10 fullTextLogged=false")
                .arg(eventName,
                     result.enabled ? QStringLiteral("true") : QStringLiteral("false"),
                     result.published ? QStringLiteral("true") : QStringLiteral("false"),
                     result.reason.isEmpty() ? QStringLiteral("-") : result.reason,
                     QString::number(result.recordCount),
                     QString::number(result.activeCount),
                     QString::number(result.revokedCount),
                     QString::number(result.invalidatedCount),
                     QString::number(result.blockedCount),
                     QString::number(result.tombstonedCount)));
}
}

GameMemoryReadModel::GameMemoryReadModel(const GameMemoryModel *model)
    : m_model(model)
{
}

void GameMemoryReadModel::setModel(const GameMemoryModel *model)
{
    m_model = model;
}

GameMemoryReadbackResult GameMemoryReadModel::snapshot(const bool enabled, const int limit) const
{
    GameMemoryReadbackResult result;
    result.enabled = enabled;

    if (!enabled)
    {
        result.reason = QStringLiteral("feature_flag_disabled");
        logReadbackEvent(QStringLiteral("LIVEGAME_PHASE4_GAME_MEMORY_READBACK_SKIPPED"), result);
        logReadbackEvent(QStringLiteral("LIVEGAME_PHASE4_GAME_MEMORY_READBACK_SUMMARY"), result);
        return result;
    }

    if (m_model == nullptr)
    {
        result.reason = QStringLiteral("model_unavailable");
        logReadbackEvent(QStringLiteral("LIVEGAME_PHASE4_GAME_MEMORY_READBACK_SKIPPED"), result);
        logReadbackEvent(QStringLiteral("LIVEGAME_PHASE4_GAME_MEMORY_READBACK_SUMMARY"), result);
        return result;
    }

    const QVector<GameMemoryRecord> records = m_model->records();
    const int includedCount = limit > 0 ? qMin(limit, records.size()) : records.size();
    result.entries.reserve(includedCount);
    for (int index = 0; index < includedCount; ++index)
    {
        const GameMemoryAuditEntry entry = auditEntryFrom(records.at(index));
        result.entries.append(entry);
        countEntryState(entry, &result);
    }

    result.recordCount = result.entries.size();
    result.published = true;
    result.reason = QStringLiteral("snapshot_published");
    logReadbackEvent(QStringLiteral("LIVEGAME_PHASE4_GAME_MEMORY_READBACK_PUBLISHED"), result);
    logReadbackEvent(QStringLiteral("LIVEGAME_PHASE4_GAME_MEMORY_READBACK_SUMMARY"), result);
    return result;
}
