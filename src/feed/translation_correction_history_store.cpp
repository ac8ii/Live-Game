#include "feed/translation_correction_history_store.h"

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
QJsonObject eventToJson(const TranslationCorrectionHistoryEvent &event)
{
    QJsonObject object;
    object.insert(QStringLiteral("eventId"), event.eventId);
    object.insert(QStringLiteral("correctionId"), event.correctionId);
    object.insert(QStringLiteral("feedEntryId"), event.feedEntryId);
    object.insert(QStringLiteral("subtitleUnitId"), event.subtitleUnitId);
    object.insert(QStringLiteral("revisionId"), event.revisionId);
    object.insert(QStringLiteral("progressiveUtteranceId"), event.progressiveUtteranceId);
    object.insert(QStringLiteral("logicalRequestId"), event.logicalRequestId);
    object.insert(QStringLiteral("eventType"), event.eventType);
    object.insert(QStringLiteral("previousStatus"), event.previousStatus);
    object.insert(QStringLiteral("newStatus"), event.newStatus);
    object.insert(QStringLiteral("previousCorrectedHash"), event.previousCorrectedHash);
    object.insert(QStringLiteral("newCorrectedHash"), event.newCorrectedHash);
    object.insert(QStringLiteral("createdAtMs"), QString::number(event.createdAtMs));
    object.insert(QStringLiteral("gameId"), event.gameId);
    object.insert(QStringLiteral("speakerId"), event.speakerId);
    object.insert(QStringLiteral("sourceLanguage"), event.sourceLanguage);
    object.insert(QStringLiteral("targetLanguage"), event.targetLanguage);
    object.insert(QStringLiteral("note"), event.note);
    return object;
}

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

bool eventFromJson(const QJsonObject &object, TranslationCorrectionHistoryEvent *event)
{
    if (event == nullptr)
    {
        return false;
    }

    TranslationCorrectionHistoryEvent parsed;
    parsed.eventId = object.value(QStringLiteral("eventId")).toString();
    parsed.correctionId = object.value(QStringLiteral("correctionId")).toString();
    parsed.feedEntryId = object.value(QStringLiteral("feedEntryId")).toString();
    parsed.subtitleUnitId = object.value(QStringLiteral("subtitleUnitId")).toString();
    parsed.revisionId = object.value(QStringLiteral("revisionId")).toString();
    parsed.progressiveUtteranceId = object.value(QStringLiteral("progressiveUtteranceId")).toString();
    parsed.logicalRequestId = object.value(QStringLiteral("logicalRequestId")).toString();
    parsed.eventType = object.value(QStringLiteral("eventType")).toString();
    parsed.previousStatus = object.value(QStringLiteral("previousStatus")).toString();
    parsed.newStatus = object.value(QStringLiteral("newStatus")).toString();
    parsed.previousCorrectedHash = object.value(QStringLiteral("previousCorrectedHash")).toString();
    parsed.newCorrectedHash = object.value(QStringLiteral("newCorrectedHash")).toString();
    parsed.createdAtMs = jsonInteger(object, QStringLiteral("createdAtMs"));
    parsed.gameId = object.value(QStringLiteral("gameId")).toString();
    parsed.speakerId = object.value(QStringLiteral("speakerId")).toString();
    parsed.sourceLanguage = object.value(QStringLiteral("sourceLanguage")).toString();
    parsed.targetLanguage = object.value(QStringLiteral("targetLanguage")).toString();
    parsed.note = object.value(QStringLiteral("note")).toString();

    if (parsed.eventType.trimmed().isEmpty())
    {
        return false;
    }
    if (parsed.correctionId.trimmed().isEmpty()
        && parsed.feedEntryId.trimmed().isEmpty()
        && parsed.subtitleUnitId.trimmed().isEmpty()
        && parsed.logicalRequestId.trimmed().isEmpty())
    {
        return false;
    }

    *event = parsed;
    return true;
}

void logStoreEvent(const QString &eventName,
                   const TranslationCorrectionHistoryStoreResult &result,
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
    fields.insert(QStringLiteral("eventCount"), result.eventCount);
    fields.insert(QStringLiteral("bytes"), QString::number(result.bytes));
    fields.insert(QStringLiteral("operation"), operation);
    fields.insert(QStringLiteral("durationMs"), durationMs);
    fields.insert(QStringLiteral("fullTextLogged"), false);
    PipelineDiagnostics::logEvent(eventName, fields);
    logInfo(QStringLiteral("TranslationCorrection"),
            QStringLiteral("%1 enabled=%2 success=%3 reason=%4 schemaVersion=%5 eventCount=%6 bytes=%7 operation=%8 durationMs=%9 path='%10' fullTextLogged=false")
                .arg(eventName,
                     enabled ? QStringLiteral("true") : QStringLiteral("false"),
                     result.success ? QStringLiteral("true") : QStringLiteral("false"),
                     result.reason,
                     QString::number(result.schemaVersion),
                     QString::number(result.eventCount),
                     QString::number(result.bytes),
                     operation,
                     QString::number(durationMs),
                     result.path));
}
}

TranslationCorrectionHistoryStore::TranslationCorrectionHistoryStore(QString path)
    : m_path(path.trimmed().isEmpty() ? defaultStorePath() : path.trimmed())
{
}

QString TranslationCorrectionHistoryStore::path() const
{
    return m_path;
}

TranslationCorrectionHistoryStoreResult TranslationCorrectionHistoryStore::save(
    const TranslationCorrectionHistoryModel &model) const
{
    QElapsedTimer timer;
    timer.start();

    TranslationCorrectionHistoryStoreResult result;
    result.path = m_path;
    result.schemaVersion = kSchemaVersion;
    result.eventCount = model.size();

    QJsonArray events;
    for (const TranslationCorrectionHistoryEvent &event : model.events())
    {
        events.append(eventToJson(event));
    }

    const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
    QJsonObject root;
    root.insert(QStringLiteral("schema_version"), kSchemaVersion);
    root.insert(QStringLiteral("created_at_ms"), nowMs);
    root.insert(QStringLiteral("updated_at_ms"), nowMs);
    root.insert(QStringLiteral("events"), events);

    const QByteArray payload = QJsonDocument(root).toJson(QJsonDocument::Indented);
    result.bytes = payload.size();

    QDir directory(QFileInfo(m_path).absolutePath());
    if (!directory.exists() && !directory.mkpath(QStringLiteral(".")))
    {
        result.reason = QStringLiteral("directory_create_failed");
        logStoreEvent(QStringLiteral("LIVEGAME_PHASE3_CORRECTION_HISTORY_STORE_ERROR"), result, QStringLiteral("save"), true, timer.elapsed());
        return result;
    }

    QSaveFile file(m_path);
    if (!file.open(QIODevice::WriteOnly))
    {
        result.reason = QStringLiteral("open_failed");
        logStoreEvent(QStringLiteral("LIVEGAME_PHASE3_CORRECTION_HISTORY_STORE_ERROR"), result, QStringLiteral("save"), true, timer.elapsed());
        return result;
    }
    if (file.write(payload) != payload.size())
    {
        result.reason = QStringLiteral("write_failed");
        logStoreEvent(QStringLiteral("LIVEGAME_PHASE3_CORRECTION_HISTORY_STORE_ERROR"), result, QStringLiteral("save"), true, timer.elapsed());
        return result;
    }
    if (!file.commit())
    {
        result.reason = QStringLiteral("commit_failed");
        logStoreEvent(QStringLiteral("LIVEGAME_PHASE3_CORRECTION_HISTORY_STORE_ERROR"), result, QStringLiteral("save"), true, timer.elapsed());
        return result;
    }

    result.success = true;
    result.reason = QStringLiteral("saved");
    result.bytes = QFileInfo(m_path).size();
    logStoreEvent(QStringLiteral("LIVEGAME_PHASE3_CORRECTION_HISTORY_STORE_SAVE"), result, QStringLiteral("save"), true, timer.elapsed());
    return result;
}

TranslationCorrectionHistoryStoreResult TranslationCorrectionHistoryStore::load(
    TranslationCorrectionHistoryModel *model) const
{
    QElapsedTimer timer;
    timer.start();

    TranslationCorrectionHistoryStoreResult result;
    result.path = m_path;
    result.schemaVersion = kSchemaVersion;

    if (model == nullptr)
    {
        result.reason = QStringLiteral("null_model");
        logStoreEvent(QStringLiteral("LIVEGAME_PHASE3_CORRECTION_HISTORY_STORE_ERROR"), result, QStringLiteral("load"), true, timer.elapsed());
        return result;
    }

    QFile file(m_path);
    if (!file.exists())
    {
        result.success = true;
        result.reason = QStringLiteral("missing_file");
        logStoreEvent(QStringLiteral("LIVEGAME_PHASE3_CORRECTION_HISTORY_STORE_LOAD"), result, QStringLiteral("load"), true, timer.elapsed());
        return result;
    }
    if (!file.open(QIODevice::ReadOnly))
    {
        result.reason = QStringLiteral("open_failed");
        result.bytes = QFileInfo(m_path).size();
        logStoreEvent(QStringLiteral("LIVEGAME_PHASE3_CORRECTION_HISTORY_STORE_ERROR"), result, QStringLiteral("load"), true, timer.elapsed());
        return result;
    }

    const QByteArray payload = file.readAll();
    result.bytes = payload.size();

    QJsonParseError parseError;
    const QJsonDocument document = QJsonDocument::fromJson(payload, &parseError);
    if (parseError.error != QJsonParseError::NoError || !document.isObject())
    {
        result.reason = QStringLiteral("invalid_json");
        logStoreEvent(QStringLiteral("LIVEGAME_PHASE3_CORRECTION_HISTORY_STORE_ERROR"), result, QStringLiteral("load"), true, timer.elapsed());
        return result;
    }

    const QJsonObject root = document.object();
    const int schemaVersion = root.value(QStringLiteral("schema_version")).toInt();
    result.schemaVersion = schemaVersion;
    if (schemaVersion != kSchemaVersion)
    {
        result.reason = QStringLiteral("unsupported_schema_version");
        logStoreEvent(QStringLiteral("LIVEGAME_PHASE3_CORRECTION_HISTORY_STORE_ERROR"), result, QStringLiteral("load"), true, timer.elapsed());
        return result;
    }

    const QJsonValue eventsValue = root.value(QStringLiteral("events"));
    if (!eventsValue.isArray())
    {
        result.reason = QStringLiteral("events_not_array");
        logStoreEvent(QStringLiteral("LIVEGAME_PHASE3_CORRECTION_HISTORY_STORE_ERROR"), result, QStringLiteral("load"), true, timer.elapsed());
        return result;
    }

    int acceptedCount = 0;
    for (const QJsonValue value : eventsValue.toArray())
    {
        if (!value.isObject())
        {
            continue;
        }
        TranslationCorrectionHistoryEvent event;
        if (!eventFromJson(value.toObject(), &event))
        {
            continue;
        }
        const TranslationCorrectionHistoryModel::AppendResult appendResult = model->appendEvent(event, true);
        if (appendResult.accepted)
        {
            ++acceptedCount;
        }
    }

    result.success = true;
    result.reason = QStringLiteral("loaded");
    result.eventCount = acceptedCount;
    logStoreEvent(QStringLiteral("LIVEGAME_PHASE3_CORRECTION_HISTORY_STORE_LOAD"), result, QStringLiteral("load"), true, timer.elapsed());
    return result;
}

QString TranslationCorrectionHistoryStore::defaultStorePath()
{
    const QString appDataPath = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    return QDir(appDataPath).filePath(QStringLiteral("translation_feed/correction_history_v1.json"));
}
