#include "feed/translation_feed_store.h"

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
QJsonObject entryToJson(const TranslationFeedEntry &entry)
{
    QJsonObject object;
    object.insert(QStringLiteral("feedEntryId"), entry.feedEntryId);
    object.insert(QStringLiteral("subtitleUnitId"), entry.subtitleUnitId);
    object.insert(QStringLiteral("revisionId"), entry.revisionId);
    object.insert(QStringLiteral("progressiveUtteranceId"), entry.progressiveUtteranceId);
    object.insert(QStringLiteral("logicalRequestId"), entry.logicalRequestId);
    object.insert(QStringLiteral("sourceText"), entry.sourceText);
    object.insert(QStringLiteral("translatedText"), entry.translatedText);
    object.insert(QStringLiteral("targetLanguage"), entry.targetLanguage);
    object.insert(QStringLiteral("sourceLanguage"), entry.sourceLanguage);
    object.insert(QStringLiteral("timestampMs"), QString::number(entry.timestampMs));
    object.insert(QStringLiteral("sequence"), QString::number(entry.sequence));
    object.insert(QStringLiteral("sourceRevision"), entry.sourceRevision);
    object.insert(QStringLiteral("finalPresentation"), entry.finalPresentation);
    object.insert(QStringLiteral("sourceKind"), entry.sourceKind);
    object.insert(QStringLiteral("requestKind"), entry.requestKind);
    object.insert(QStringLiteral("gameId"), entry.gameId);
    object.insert(QStringLiteral("speakerId"), entry.speakerId);
    object.insert(QStringLiteral("profileId"), entry.profileId);
    object.insert(QStringLiteral("profileKey"), entry.profileKey);
    object.insert(QStringLiteral("profileName"), entry.profileName);
    object.insert(QStringLiteral("textHash"), entry.textHash);
    object.insert(QStringLiteral("normalizedTextHash"), entry.normalizedTextHash);
    object.insert(QStringLiteral("pinned"), entry.pinned);
    object.insert(QStringLiteral("correctionPending"), entry.correctionPending);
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

bool entryFromJson(const QJsonObject &object, TranslationFeedEntry *entry, QString *error)
{
    if (entry == nullptr)
    {
        if (error != nullptr)
        {
            *error = QStringLiteral("null_entry");
        }
        return false;
    }

    TranslationFeedEntry parsed;
    parsed.feedEntryId = object.value(QStringLiteral("feedEntryId")).toString();
    parsed.subtitleUnitId = object.value(QStringLiteral("subtitleUnitId")).toString();
    parsed.revisionId = object.value(QStringLiteral("revisionId")).toString();
    parsed.progressiveUtteranceId = object.value(QStringLiteral("progressiveUtteranceId")).toString();
    parsed.logicalRequestId = object.value(QStringLiteral("logicalRequestId")).toString();
    parsed.sourceText = object.value(QStringLiteral("sourceText")).toString();
    parsed.translatedText = object.value(QStringLiteral("translatedText")).toString();
    parsed.targetLanguage = object.value(QStringLiteral("targetLanguage")).toString();
    parsed.sourceLanguage = object.value(QStringLiteral("sourceLanguage")).toString();
    parsed.timestampMs = jsonInteger(object, QStringLiteral("timestampMs"));
    parsed.sequence = jsonInteger(object, QStringLiteral("sequence"));
    parsed.sourceRevision = object.value(QStringLiteral("sourceRevision")).toInt();
    parsed.finalPresentation = object.value(QStringLiteral("finalPresentation")).toBool();
    parsed.sourceKind = object.value(QStringLiteral("sourceKind")).toString();
    parsed.requestKind = object.value(QStringLiteral("requestKind")).toString();
    parsed.gameId = object.value(QStringLiteral("gameId")).toString();
    parsed.speakerId = object.value(QStringLiteral("speakerId")).toString();
    parsed.profileId = object.value(QStringLiteral("profileId")).toString();
    parsed.profileKey = object.value(QStringLiteral("profileKey")).toString();
    parsed.profileName = object.value(QStringLiteral("profileName")).toString();
    parsed.textHash = object.value(QStringLiteral("textHash")).toString();
    parsed.normalizedTextHash = object.value(QStringLiteral("normalizedTextHash")).toString();
    parsed.pinned = object.value(QStringLiteral("pinned")).toBool();
    parsed.correctionPending = object.value(QStringLiteral("correctionPending")).toBool();

    if (parsed.translatedText.trimmed().isEmpty())
    {
        if (error != nullptr)
        {
            *error = QStringLiteral("empty_translated_text");
        }
        return false;
    }

    *entry = parsed;
    return true;
}

void logStoreEvent(const QString &eventName,
                   const TranslationFeedStoreResult &result,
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
    fields.insert(QStringLiteral("entryCount"), result.entryCount);
    fields.insert(QStringLiteral("bytes"), QString::number(result.bytes));
    fields.insert(QStringLiteral("currentFeedSize"), result.entryCount);
    fields.insert(QStringLiteral("operation"), operation);
    fields.insert(QStringLiteral("durationMs"), durationMs);
    PipelineDiagnostics::logEvent(eventName, fields);
    logInfo(QStringLiteral("TranslationFeed"),
            QStringLiteral("%1 enabled=%2 success=%3 reason=%4 schemaVersion=%5 entryCount=%6 bytes=%7 operation=%8 durationMs=%9 path='%10'")
                .arg(eventName,
                     enabled ? QStringLiteral("true") : QStringLiteral("false"),
                     result.success ? QStringLiteral("true") : QStringLiteral("false"),
                     result.reason,
                     QString::number(result.schemaVersion),
                     QString::number(result.entryCount),
                     QString::number(result.bytes),
                     operation,
                     QString::number(durationMs),
                     result.path));
}
}

TranslationFeedStore::TranslationFeedStore(QString path)
    : m_path(path.trimmed().isEmpty() ? defaultStorePath() : path.trimmed())
{
}

QString TranslationFeedStore::path() const
{
    return m_path;
}

TranslationFeedStoreResult TranslationFeedStore::save(const TranslationFeedModel &model) const
{
    QElapsedTimer timer;
    timer.start();

    TranslationFeedStoreResult result;
    result.path = m_path;
    result.schemaVersion = kSchemaVersion;
    result.entryCount = model.size();

    QJsonArray entries;
    for (const TranslationFeedEntry &entry : model.entries())
    {
        entries.append(entryToJson(entry));
    }

    const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
    QJsonObject root;
    root.insert(QStringLiteral("schema_version"), kSchemaVersion);
    root.insert(QStringLiteral("created_at_ms"), nowMs);
    root.insert(QStringLiteral("updated_at_ms"), nowMs);
    root.insert(QStringLiteral("entries"), entries);

    const QByteArray payload = QJsonDocument(root).toJson(QJsonDocument::Indented);
    result.bytes = payload.size();

    QDir directory(QFileInfo(m_path).absolutePath());
    if (!directory.exists() && !directory.mkpath(QStringLiteral(".")))
    {
        result.success = false;
        result.reason = QStringLiteral("directory_create_failed");
        logStoreEvent(QStringLiteral("LIVEGAME_PHASE2_FEED_STORE_ERROR"), result, QStringLiteral("save"), true, timer.elapsed());
        return result;
    }

    QSaveFile file(m_path);
    if (!file.open(QIODevice::WriteOnly))
    {
        result.success = false;
        result.reason = QStringLiteral("open_failed");
        logStoreEvent(QStringLiteral("LIVEGAME_PHASE2_FEED_STORE_ERROR"), result, QStringLiteral("save"), true, timer.elapsed());
        return result;
    }
    if (file.write(payload) != payload.size())
    {
        result.success = false;
        result.reason = QStringLiteral("write_failed");
        logStoreEvent(QStringLiteral("LIVEGAME_PHASE2_FEED_STORE_ERROR"), result, QStringLiteral("save"), true, timer.elapsed());
        return result;
    }
    if (!file.commit())
    {
        result.success = false;
        result.reason = QStringLiteral("commit_failed");
        logStoreEvent(QStringLiteral("LIVEGAME_PHASE2_FEED_STORE_ERROR"), result, QStringLiteral("save"), true, timer.elapsed());
        return result;
    }

    result.success = true;
    result.reason = QStringLiteral("saved");
    result.bytes = QFileInfo(m_path).size();
    logStoreEvent(QStringLiteral("LIVEGAME_PHASE2_FEED_STORE_SAVE"), result, QStringLiteral("save"), true, timer.elapsed());
    return result;
}

TranslationFeedStoreResult TranslationFeedStore::load(TranslationFeedModel *model) const
{
    QElapsedTimer timer;
    timer.start();

    TranslationFeedStoreResult result;
    result.path = m_path;
    result.schemaVersion = kSchemaVersion;

    if (model == nullptr)
    {
        result.success = false;
        result.reason = QStringLiteral("null_model");
        logStoreEvent(QStringLiteral("LIVEGAME_PHASE2_FEED_STORE_ERROR"), result, QStringLiteral("load"), true, timer.elapsed());
        return result;
    }

    QFile file(m_path);
    if (!file.exists())
    {
        result.success = true;
        result.reason = QStringLiteral("missing_file");
        logStoreEvent(QStringLiteral("LIVEGAME_PHASE2_FEED_STORE_LOAD"), result, QStringLiteral("load"), true, timer.elapsed());
        return result;
    }
    if (!file.open(QIODevice::ReadOnly))
    {
        result.success = false;
        result.reason = QStringLiteral("open_failed");
        result.bytes = QFileInfo(m_path).size();
        logStoreEvent(QStringLiteral("LIVEGAME_PHASE2_FEED_STORE_ERROR"), result, QStringLiteral("load"), true, timer.elapsed());
        return result;
    }

    const QByteArray payload = file.readAll();
    result.bytes = payload.size();

    QJsonParseError parseError;
    const QJsonDocument document = QJsonDocument::fromJson(payload, &parseError);
    if (parseError.error != QJsonParseError::NoError || !document.isObject())
    {
        result.success = false;
        result.reason = QStringLiteral("invalid_json");
        logStoreEvent(QStringLiteral("LIVEGAME_PHASE2_FEED_STORE_IGNORED"), result, QStringLiteral("load"), true, timer.elapsed());
        return result;
    }

    const QJsonObject root = document.object();
    const int schemaVersion = root.value(QStringLiteral("schema_version")).toInt();
    result.schemaVersion = schemaVersion;
    if (schemaVersion != kSchemaVersion)
    {
        result.success = false;
        result.reason = QStringLiteral("unsupported_schema_version");
        logStoreEvent(QStringLiteral("LIVEGAME_PHASE2_FEED_STORE_IGNORED"), result, QStringLiteral("load"), true, timer.elapsed());
        return result;
    }

    const QJsonValue entriesValue = root.value(QStringLiteral("entries"));
    if (!entriesValue.isArray())
    {
        result.success = false;
        result.reason = QStringLiteral("entries_not_array");
        logStoreEvent(QStringLiteral("LIVEGAME_PHASE2_FEED_STORE_IGNORED"), result, QStringLiteral("load"), true, timer.elapsed());
        return result;
    }

    model->clearSession();
    int acceptedCount = 0;
    for (const QJsonValue value : entriesValue.toArray())
    {
        if (!value.isObject())
        {
            continue;
        }
        TranslationFeedEntry entry;
        QString entryError;
        if (!entryFromJson(value.toObject(), &entry, &entryError))
        {
            continue;
        }
        const TranslationFeedModel::AppendResult appendResult = model->appendOrUpdate(entry, true);
        if (appendResult.accepted)
        {
            ++acceptedCount;
        }
    }

    result.success = true;
    result.reason = QStringLiteral("loaded");
    result.entryCount = acceptedCount;
    logStoreEvent(QStringLiteral("LIVEGAME_PHASE2_FEED_STORE_LOAD"), result, QStringLiteral("load"), true, timer.elapsed());
    return result;
}

QString TranslationFeedStore::defaultStorePath()
{
    const QString appDataPath = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    return QDir(appDataPath).filePath(QStringLiteral("translation_feed/feed_v1.json"));
}
