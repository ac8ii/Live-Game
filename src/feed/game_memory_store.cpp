#include "feed/game_memory_store.h"

#include "core/logging.h"
#include "core/pipeline_diagnostics.h"

#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QSaveFile>
#include <QStandardPaths>

namespace
{
qint64 jsonInteger(const QJsonObject &object, const QString &key)
{
    const QJsonValue value = object.value(key);
    if (value.isDouble())
    {
        return static_cast<qint64>(value.toDouble());
    }
    bool ok = false;
    const qint64 parsed = value.toString().toLongLong(&ok);
    return ok ? parsed : 0;
}

QJsonObject recordToJson(const GameMemoryRecord &record)
{
    QJsonObject object;
    object.insert(QStringLiteral("memoryRecordId"), record.memoryRecordId);
    object.insert(QStringLiteral("candidateId"), record.candidateId);
    object.insert(QStringLiteral("approvalId"), record.approvalId);
    object.insert(QStringLiteral("correctionId"), record.correctionId);
    object.insert(QStringLiteral("phraseIdentityId"), record.phraseIdentityId);
    object.insert(QStringLiteral("phraseScopeKeyHash"), record.phraseScopeKeyHash);
    object.insert(QStringLiteral("gameId"), record.gameId);
    object.insert(QStringLiteral("profileId"), record.profileId);
    object.insert(QStringLiteral("profileKey"), record.profileKey);
    object.insert(QStringLiteral("sourceLanguage"), record.sourceLanguage);
    object.insert(QStringLiteral("targetLanguage"), record.targetLanguage);
    object.insert(QStringLiteral("sourceText"), record.sourceText);
    object.insert(QStringLiteral("correctedTranslatedText"), record.correctedTranslatedText);
    object.insert(QStringLiteral("sourceHash"), record.sourceHash);
    object.insert(QStringLiteral("correctedTranslationHash"), record.correctedTranslationHash);
    object.insert(QStringLiteral("originalTranslationHash"), record.originalTranslationHash);
    object.insert(QStringLiteral("memoryType"), record.memoryType);
    object.insert(QStringLiteral("memoryState"), record.memoryState);
    object.insert(QStringLiteral("createdAtMs"), QString::number(record.createdAtMs));
    object.insert(QStringLiteral("updatedAtMs"), QString::number(record.updatedAtMs));
    object.insert(QStringLiteral("revokedAtMs"), QString::number(record.revokedAtMs));
    object.insert(QStringLiteral("invalidatedAtMs"), QString::number(record.invalidatedAtMs));
    object.insert(QStringLiteral("tombstonedAtMs"), QString::number(record.tombstonedAtMs));
    object.insert(QStringLiteral("provenance"), record.provenance);
    object.insert(QStringLiteral("privacyState"), record.privacyState);
    object.insert(QStringLiteral("ingestionVersion"), record.ingestionVersion);
    object.insert(QStringLiteral("metadataOnlyAuditFields"), record.metadataOnlyAuditFields);
    return object;
}

bool recordFromJson(const QJsonObject &object, GameMemoryRecord *record, QString *error)
{
    if (record == nullptr)
    {
        if (error != nullptr)
        {
            *error = QStringLiteral("null_record");
        }
        return false;
    }

    GameMemoryRecord parsed;
    parsed.memoryRecordId = object.value(QStringLiteral("memoryRecordId")).toString();
    parsed.candidateId = object.value(QStringLiteral("candidateId")).toString();
    parsed.approvalId = object.value(QStringLiteral("approvalId")).toString();
    parsed.correctionId = object.value(QStringLiteral("correctionId")).toString();
    parsed.phraseIdentityId = object.value(QStringLiteral("phraseIdentityId")).toString();
    parsed.phraseScopeKeyHash = object.value(QStringLiteral("phraseScopeKeyHash")).toString();
    parsed.gameId = object.value(QStringLiteral("gameId")).toString();
    parsed.profileId = object.value(QStringLiteral("profileId")).toString();
    parsed.profileKey = object.value(QStringLiteral("profileKey")).toString();
    parsed.sourceLanguage = object.value(QStringLiteral("sourceLanguage")).toString();
    parsed.targetLanguage = object.value(QStringLiteral("targetLanguage")).toString();
    parsed.sourceText = object.value(QStringLiteral("sourceText")).toString();
    parsed.correctedTranslatedText = object.value(QStringLiteral("correctedTranslatedText")).toString();
    parsed.sourceHash = object.value(QStringLiteral("sourceHash")).toString();
    parsed.correctedTranslationHash = object.value(QStringLiteral("correctedTranslationHash")).toString();
    parsed.originalTranslationHash = object.value(QStringLiteral("originalTranslationHash")).toString();
    parsed.memoryType = object.value(QStringLiteral("memoryType")).toString(QStringLiteral("correction_phrase_translation"));
    parsed.memoryState = object.value(QStringLiteral("memoryState")).toString(QStringLiteral("active"));
    parsed.createdAtMs = jsonInteger(object, QStringLiteral("createdAtMs"));
    parsed.updatedAtMs = jsonInteger(object, QStringLiteral("updatedAtMs"));
    parsed.revokedAtMs = jsonInteger(object, QStringLiteral("revokedAtMs"));
    parsed.invalidatedAtMs = jsonInteger(object, QStringLiteral("invalidatedAtMs"));
    parsed.tombstonedAtMs = jsonInteger(object, QStringLiteral("tombstonedAtMs"));
    parsed.provenance = object.value(QStringLiteral("provenance")).toString();
    parsed.privacyState = object.value(QStringLiteral("privacyState")).toString(QStringLiteral("active"));
    parsed.ingestionVersion = object.value(QStringLiteral("ingestionVersion")).toInt(1);
    parsed.metadataOnlyAuditFields = object.value(QStringLiteral("metadataOnlyAuditFields")).toObject();

    if (!GameMemoryModel::isValidPersistedRecord(parsed, error))
    {
        return false;
    }

    *record = parsed;
    return true;
}

void logStoreEvent(const QString &eventName,
                   const GameMemoryStoreResult &result,
                   const QString &operation,
                   const bool enabled,
                   const qint64 durationMs)
{
    QJsonObject fields;
    fields.insert(QStringLiteral("enabled"), enabled);
    fields.insert(QStringLiteral("path"), result.path);
    fields.insert(QStringLiteral("success"), result.success);
    fields.insert(QStringLiteral("reason"), result.reason);
    fields.insert(QStringLiteral("schemaVersion"), result.schemaVersion);
    fields.insert(QStringLiteral("recordCount"), result.recordCount);
    fields.insert(QStringLiteral("bytes"), QString::number(result.bytes));
    fields.insert(QStringLiteral("operation"), operation);
    fields.insert(QStringLiteral("durationMs"), durationMs);
    fields.insert(QStringLiteral("fullTextLogged"), false);
    PipelineDiagnostics::logEvent(eventName, fields);
    logInfo(QStringLiteral("GameMemory"),
            QStringLiteral("%1 enabled=%2 success=%3 reason=%4 schemaVersion=%5 recordCount=%6 bytes=%7 operation=%8 durationMs=%9 path='%10' fullTextLogged=false")
                .arg(eventName,
                     enabled ? QStringLiteral("true") : QStringLiteral("false"),
                     result.success ? QStringLiteral("true") : QStringLiteral("false"),
                     result.reason,
                     QString::number(result.schemaVersion),
                     QString::number(result.recordCount),
                     QString::number(result.bytes),
                     operation,
                     QString::number(durationMs),
                     result.path));
}
}

GameMemoryStore::GameMemoryStore(QString path)
    : m_path(path.trimmed().isEmpty() ? defaultStorePath() : path.trimmed())
{
}

QString GameMemoryStore::path() const
{
    return m_path;
}

GameMemoryStoreResult GameMemoryStore::save(const GameMemoryModel &model,
                                            const bool enabled) const
{
    QElapsedTimer timer;
    timer.start();

    GameMemoryStoreResult result;
    result.path = m_path;
    result.schemaVersion = kSchemaVersion;
    result.recordCount = model.size();

    if (!enabled)
    {
        result.success = true;
        result.reason = QStringLiteral("feature_flag_disabled");
        logStoreEvent(QStringLiteral("LIVEGAME_PHASE4_GAME_MEMORY_STORE_SAVE"),
                      result,
                      QStringLiteral("save"),
                      false,
                      timer.elapsed());
        return result;
    }

    QJsonArray records;
    for (const GameMemoryRecord &record : model.records())
    {
        records.append(recordToJson(record));
    }

    const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
    QJsonObject root;
    root.insert(QStringLiteral("schema_version"), kSchemaVersion);
    root.insert(QStringLiteral("created_at_ms"), nowMs);
    root.insert(QStringLiteral("updated_at_ms"), nowMs);
    root.insert(QStringLiteral("records"), records);

    const QByteArray payload = QJsonDocument(root).toJson(QJsonDocument::Indented);
    result.bytes = payload.size();

    QDir directory(QFileInfo(m_path).absolutePath());
    if (!directory.exists() && !directory.mkpath(QStringLiteral(".")))
    {
        result.reason = QStringLiteral("directory_create_failed");
        logStoreEvent(QStringLiteral("LIVEGAME_PHASE4_GAME_MEMORY_STORE_ERROR"),
                      result,
                      QStringLiteral("save"),
                      true,
                      timer.elapsed());
        return result;
    }

    QSaveFile file(m_path);
    if (!file.open(QIODevice::WriteOnly))
    {
        result.reason = QStringLiteral("open_failed");
        logStoreEvent(QStringLiteral("LIVEGAME_PHASE4_GAME_MEMORY_STORE_ERROR"),
                      result,
                      QStringLiteral("save"),
                      true,
                      timer.elapsed());
        return result;
    }
    if (file.write(payload) != payload.size())
    {
        result.reason = QStringLiteral("write_failed");
        logStoreEvent(QStringLiteral("LIVEGAME_PHASE4_GAME_MEMORY_STORE_ERROR"),
                      result,
                      QStringLiteral("save"),
                      true,
                      timer.elapsed());
        return result;
    }
    if (!file.commit())
    {
        result.reason = QStringLiteral("commit_failed");
        logStoreEvent(QStringLiteral("LIVEGAME_PHASE4_GAME_MEMORY_STORE_ERROR"),
                      result,
                      QStringLiteral("save"),
                      true,
                      timer.elapsed());
        return result;
    }

    result.success = true;
    result.reason = QStringLiteral("saved");
    result.bytes = QFileInfo(m_path).size();
    logStoreEvent(QStringLiteral("LIVEGAME_PHASE4_GAME_MEMORY_STORE_SAVE"),
                  result,
                  QStringLiteral("save"),
                  true,
                  timer.elapsed());
    return result;
}

GameMemoryStoreResult GameMemoryStore::load(GameMemoryModel *model,
                                            const bool enabled) const
{
    QElapsedTimer timer;
    timer.start();

    GameMemoryStoreResult result;
    result.path = m_path;
    result.schemaVersion = kSchemaVersion;

    if (!enabled)
    {
        result.success = true;
        result.reason = QStringLiteral("feature_flag_disabled");
        logStoreEvent(QStringLiteral("LIVEGAME_PHASE4_GAME_MEMORY_STORE_LOAD"),
                      result,
                      QStringLiteral("load"),
                      false,
                      timer.elapsed());
        return result;
    }
    if (model == nullptr)
    {
        result.reason = QStringLiteral("null_model");
        logStoreEvent(QStringLiteral("LIVEGAME_PHASE4_GAME_MEMORY_STORE_ERROR"),
                      result,
                      QStringLiteral("load"),
                      true,
                      timer.elapsed());
        return result;
    }

    QFile file(m_path);
    if (!file.exists())
    {
        result.success = true;
        result.reason = QStringLiteral("missing_file");
        logStoreEvent(QStringLiteral("LIVEGAME_PHASE4_GAME_MEMORY_STORE_LOAD"),
                      result,
                      QStringLiteral("load"),
                      true,
                      timer.elapsed());
        return result;
    }
    if (!file.open(QIODevice::ReadOnly))
    {
        result.reason = QStringLiteral("open_failed");
        result.bytes = QFileInfo(m_path).size();
        logStoreEvent(QStringLiteral("LIVEGAME_PHASE4_GAME_MEMORY_STORE_ERROR"),
                      result,
                      QStringLiteral("load"),
                      true,
                      timer.elapsed());
        return result;
    }

    const QByteArray payload = file.readAll();
    result.bytes = payload.size();

    QJsonParseError parseError;
    const QJsonDocument document = QJsonDocument::fromJson(payload, &parseError);
    if (parseError.error != QJsonParseError::NoError || !document.isObject())
    {
        result.success = true;
        result.reason = QStringLiteral("invalid_json");
        logStoreEvent(QStringLiteral("LIVEGAME_PHASE4_GAME_MEMORY_STORE_ERROR"),
                      result,
                      QStringLiteral("load"),
                      true,
                      timer.elapsed());
        return result;
    }

    const QJsonObject root = document.object();
    const int schemaVersion = root.value(QStringLiteral("schema_version")).toInt();
    result.schemaVersion = schemaVersion;
    if (schemaVersion != kSchemaVersion)
    {
        result.success = true;
        result.reason = QStringLiteral("unsupported_schema_version");
        logStoreEvent(QStringLiteral("LIVEGAME_PHASE4_GAME_MEMORY_STORE_ERROR"),
                      result,
                      QStringLiteral("load"),
                      true,
                      timer.elapsed());
        return result;
    }

    const QJsonValue recordsValue = root.value(QStringLiteral("records"));
    if (!recordsValue.isArray())
    {
        result.success = true;
        result.reason = QStringLiteral("records_not_array");
        logStoreEvent(QStringLiteral("LIVEGAME_PHASE4_GAME_MEMORY_STORE_ERROR"),
                      result,
                      QStringLiteral("load"),
                      true,
                      timer.elapsed());
        return result;
    }

    int acceptedCount = 0;
    for (const QJsonValue value : recordsValue.toArray())
    {
        if (!value.isObject())
        {
            continue;
        }
        GameMemoryRecord record;
        QString recordError;
        if (!recordFromJson(value.toObject(), &record, &recordError))
        {
            continue;
        }
        const GameMemoryModelResult addResult = model->importRecordFromStore(record);
        if (addResult.accepted)
        {
            ++acceptedCount;
        }
    }

    result.success = true;
    result.reason = QStringLiteral("loaded");
    result.recordCount = acceptedCount;
    logStoreEvent(QStringLiteral("LIVEGAME_PHASE4_GAME_MEMORY_STORE_LOAD"),
                  result,
                  QStringLiteral("load"),
                  true,
                  timer.elapsed());
    return result;
}

QString GameMemoryStore::defaultStorePath()
{
    const QString appDataPath = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    return QDir(appDataPath).filePath(QStringLiteral("translation_feed/game_memory_v1.json"));
}
