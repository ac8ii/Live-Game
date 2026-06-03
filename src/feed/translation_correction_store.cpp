#include "feed/translation_correction_store.h"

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
QJsonObject correctionToJson(const TranslationCorrectionEntry &correction)
{
    QJsonObject object;
    object.insert(QStringLiteral("correctionId"), correction.correctionId);
    object.insert(QStringLiteral("feedEntryId"), correction.feedEntryId);
    object.insert(QStringLiteral("subtitleUnitId"), correction.subtitleUnitId);
    object.insert(QStringLiteral("revisionId"), correction.revisionId);
    object.insert(QStringLiteral("progressiveUtteranceId"), correction.progressiveUtteranceId);
    object.insert(QStringLiteral("logicalRequestId"), correction.logicalRequestId);
    object.insert(QStringLiteral("originalSourceText"), correction.originalSourceText);
    object.insert(QStringLiteral("originalTranslatedText"), correction.originalTranslatedText);
    object.insert(QStringLiteral("correctedTranslatedText"), correction.correctedTranslatedText);
    object.insert(QStringLiteral("targetLanguage"), correction.targetLanguage);
    object.insert(QStringLiteral("sourceLanguage"), correction.sourceLanguage);
    object.insert(QStringLiteral("createdAtMs"), QString::number(correction.createdAtMs));
    object.insert(QStringLiteral("updatedAtMs"), QString::number(correction.updatedAtMs));
    object.insert(QStringLiteral("gameId"), correction.gameId);
    object.insert(QStringLiteral("speakerId"), correction.speakerId);
    object.insert(QStringLiteral("profileId"), correction.profileId);
    object.insert(QStringLiteral("profileKey"), correction.profileKey);
    object.insert(QStringLiteral("profileName"), correction.profileName);
    object.insert(QStringLiteral("profileScopeKnown"), correction.profileScopeKnown);
    object.insert(QStringLiteral("normalizedSourceHash"), correction.normalizedSourceHash);
    object.insert(QStringLiteral("normalizedOriginalTranslationHash"), correction.normalizedOriginalTranslationHash);
    object.insert(QStringLiteral("normalizedCorrectedTranslationHash"), correction.normalizedCorrectedTranslationHash);
    object.insert(QStringLiteral("status"), TranslationCorrectionModel::statusName(correction.status));
    object.insert(QStringLiteral("note"), correction.note);
    object.insert(QStringLiteral("redacted"), correction.redacted);
    object.insert(QStringLiteral("deleted"), correction.deleted);
    object.insert(QStringLiteral("redactedAtMs"), QString::number(correction.redactedAtMs));
    object.insert(QStringLiteral("deletedAtMs"), QString::number(correction.deletedAtMs));
    object.insert(QStringLiteral("privacyState"), correction.privacyState);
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

bool correctionFromJson(const QJsonObject &object, TranslationCorrectionEntry *correction, QString *error)
{
    if (correction == nullptr)
    {
        if (error != nullptr)
        {
            *error = QStringLiteral("null_correction");
        }
        return false;
    }

    TranslationCorrectionEntry parsed;
    parsed.correctionId = object.value(QStringLiteral("correctionId")).toString();
    parsed.feedEntryId = object.value(QStringLiteral("feedEntryId")).toString();
    parsed.subtitleUnitId = object.value(QStringLiteral("subtitleUnitId")).toString();
    parsed.revisionId = object.value(QStringLiteral("revisionId")).toString();
    parsed.progressiveUtteranceId = object.value(QStringLiteral("progressiveUtteranceId")).toString();
    parsed.logicalRequestId = object.value(QStringLiteral("logicalRequestId")).toString();
    parsed.originalSourceText = object.value(QStringLiteral("originalSourceText")).toString();
    parsed.originalTranslatedText = object.value(QStringLiteral("originalTranslatedText")).toString();
    parsed.correctedTranslatedText = object.value(QStringLiteral("correctedTranslatedText")).toString();
    parsed.targetLanguage = object.value(QStringLiteral("targetLanguage")).toString();
    parsed.sourceLanguage = object.value(QStringLiteral("sourceLanguage")).toString();
    parsed.createdAtMs = jsonInteger(object, QStringLiteral("createdAtMs"));
    parsed.updatedAtMs = jsonInteger(object, QStringLiteral("updatedAtMs"));
    parsed.gameId = object.value(QStringLiteral("gameId")).toString();
    parsed.speakerId = object.value(QStringLiteral("speakerId")).toString();
    parsed.profileId = object.value(QStringLiteral("profileId")).toString();
    parsed.profileKey = object.value(QStringLiteral("profileKey")).toString();
    parsed.profileName = object.value(QStringLiteral("profileName")).toString();
    parsed.profileScopeKnown = object.value(QStringLiteral("profileScopeKnown")).toBool(false);
    parsed.normalizedSourceHash = object.value(QStringLiteral("normalizedSourceHash")).toString();
    parsed.normalizedOriginalTranslationHash = object.value(QStringLiteral("normalizedOriginalTranslationHash")).toString();
    parsed.normalizedCorrectedTranslationHash = object.value(QStringLiteral("normalizedCorrectedTranslationHash")).toString();
    parsed.status = TranslationCorrectionModel::statusFromName(object.value(QStringLiteral("status")).toString());
    parsed.note = object.value(QStringLiteral("note")).toString();
    parsed.redacted = object.value(QStringLiteral("redacted")).toBool(false);
    parsed.deleted = object.value(QStringLiteral("deleted")).toBool(false);
    parsed.redactedAtMs = jsonInteger(object, QStringLiteral("redactedAtMs"));
    parsed.deletedAtMs = jsonInteger(object, QStringLiteral("deletedAtMs"));
    parsed.privacyState = object.value(QStringLiteral("privacyState")).toString(QStringLiteral("active"));

    if (parsed.correctedTranslatedText.trimmed().isEmpty()
        && !TranslationCorrectionModel::isPrivacyInactive(parsed))
    {
        if (error != nullptr)
        {
            *error = QStringLiteral("empty_corrected_translation");
        }
        return false;
    }
    if (parsed.feedEntryId.trimmed().isEmpty()
        && parsed.subtitleUnitId.trimmed().isEmpty()
        && parsed.logicalRequestId.trimmed().isEmpty())
    {
        if (error != nullptr)
        {
            *error = QStringLiteral("missing_feed_identity");
        }
        return false;
    }

    *correction = parsed;
    return true;
}

void logStoreEvent(const QString &eventName,
                   const TranslationCorrectionStoreResult &result,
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
    fields.insert(QStringLiteral("correctionCount"), result.correctionCount);
    fields.insert(QStringLiteral("bytes"), QString::number(result.bytes));
    fields.insert(QStringLiteral("operation"), operation);
    fields.insert(QStringLiteral("durationMs"), durationMs);
    fields.insert(QStringLiteral("fullTextLogged"), false);
    PipelineDiagnostics::logEvent(eventName, fields);
    logInfo(QStringLiteral("TranslationCorrection"),
            QStringLiteral("%1 enabled=%2 success=%3 reason=%4 schemaVersion=%5 correctionCount=%6 bytes=%7 operation=%8 durationMs=%9 path='%10' fullTextLogged=false")
                .arg(eventName,
                     enabled ? QStringLiteral("true") : QStringLiteral("false"),
                     result.success ? QStringLiteral("true") : QStringLiteral("false"),
                     result.reason,
                     QString::number(result.schemaVersion),
                     QString::number(result.correctionCount),
                     QString::number(result.bytes),
                     operation,
                     QString::number(durationMs),
                     result.path));
}
}

TranslationCorrectionStore::TranslationCorrectionStore(QString path)
    : m_path(path.trimmed().isEmpty() ? defaultStorePath() : path.trimmed())
{
}

QString TranslationCorrectionStore::path() const
{
    return m_path;
}

TranslationCorrectionStoreResult TranslationCorrectionStore::save(const TranslationCorrectionModel &model) const
{
    QElapsedTimer timer;
    timer.start();

    TranslationCorrectionStoreResult result;
    result.path = m_path;
    result.schemaVersion = kSchemaVersion;
    result.correctionCount = model.size();

    QJsonArray corrections;
    for (const TranslationCorrectionEntry &correction : model.corrections())
    {
        corrections.append(correctionToJson(correction));
    }

    const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
    QJsonObject root;
    root.insert(QStringLiteral("schema_version"), kSchemaVersion);
    root.insert(QStringLiteral("created_at_ms"), nowMs);
    root.insert(QStringLiteral("updated_at_ms"), nowMs);
    root.insert(QStringLiteral("corrections"), corrections);

    const QByteArray payload = QJsonDocument(root).toJson(QJsonDocument::Indented);
    result.bytes = payload.size();

    QDir directory(QFileInfo(m_path).absolutePath());
    if (!directory.exists() && !directory.mkpath(QStringLiteral(".")))
    {
        result.reason = QStringLiteral("directory_create_failed");
        logStoreEvent(QStringLiteral("LIVEGAME_PHASE3_CORRECTION_STORE_ERROR"), result, QStringLiteral("save"), true, timer.elapsed());
        return result;
    }

    QSaveFile file(m_path);
    if (!file.open(QIODevice::WriteOnly))
    {
        result.reason = QStringLiteral("open_failed");
        logStoreEvent(QStringLiteral("LIVEGAME_PHASE3_CORRECTION_STORE_ERROR"), result, QStringLiteral("save"), true, timer.elapsed());
        return result;
    }
    if (file.write(payload) != payload.size())
    {
        result.reason = QStringLiteral("write_failed");
        logStoreEvent(QStringLiteral("LIVEGAME_PHASE3_CORRECTION_STORE_ERROR"), result, QStringLiteral("save"), true, timer.elapsed());
        return result;
    }
    if (!file.commit())
    {
        result.reason = QStringLiteral("commit_failed");
        logStoreEvent(QStringLiteral("LIVEGAME_PHASE3_CORRECTION_STORE_ERROR"), result, QStringLiteral("save"), true, timer.elapsed());
        return result;
    }

    result.success = true;
    result.reason = QStringLiteral("saved");
    result.bytes = QFileInfo(m_path).size();
    logStoreEvent(QStringLiteral("LIVEGAME_PHASE3_CORRECTION_STORE_SAVE"), result, QStringLiteral("save"), true, timer.elapsed());
    return result;
}

TranslationCorrectionStoreResult TranslationCorrectionStore::load(TranslationCorrectionModel *model) const
{
    QElapsedTimer timer;
    timer.start();

    TranslationCorrectionStoreResult result;
    result.path = m_path;
    result.schemaVersion = kSchemaVersion;

    if (model == nullptr)
    {
        result.reason = QStringLiteral("null_model");
        logStoreEvent(QStringLiteral("LIVEGAME_PHASE3_CORRECTION_STORE_ERROR"), result, QStringLiteral("load"), true, timer.elapsed());
        return result;
    }

    QFile file(m_path);
    if (!file.exists())
    {
        result.success = true;
        result.reason = QStringLiteral("missing_file");
        logStoreEvent(QStringLiteral("LIVEGAME_PHASE3_CORRECTION_STORE_LOAD"), result, QStringLiteral("load"), true, timer.elapsed());
        return result;
    }
    if (!file.open(QIODevice::ReadOnly))
    {
        result.reason = QStringLiteral("open_failed");
        result.bytes = QFileInfo(m_path).size();
        logStoreEvent(QStringLiteral("LIVEGAME_PHASE3_CORRECTION_STORE_ERROR"), result, QStringLiteral("load"), true, timer.elapsed());
        return result;
    }

    const QByteArray payload = file.readAll();
    result.bytes = payload.size();

    QJsonParseError parseError;
    const QJsonDocument document = QJsonDocument::fromJson(payload, &parseError);
    if (parseError.error != QJsonParseError::NoError || !document.isObject())
    {
        result.reason = QStringLiteral("invalid_json");
        logStoreEvent(QStringLiteral("LIVEGAME_PHASE3_CORRECTION_STORE_ERROR"), result, QStringLiteral("load"), true, timer.elapsed());
        return result;
    }

    const QJsonObject root = document.object();
    const int schemaVersion = root.value(QStringLiteral("schema_version")).toInt();
    result.schemaVersion = schemaVersion;
    if (schemaVersion != kSchemaVersion)
    {
        result.reason = QStringLiteral("unsupported_schema_version");
        logStoreEvent(QStringLiteral("LIVEGAME_PHASE3_CORRECTION_STORE_ERROR"), result, QStringLiteral("load"), true, timer.elapsed());
        return result;
    }

    const QJsonValue correctionsValue = root.value(QStringLiteral("corrections"));
    if (!correctionsValue.isArray())
    {
        result.reason = QStringLiteral("corrections_not_array");
        logStoreEvent(QStringLiteral("LIVEGAME_PHASE3_CORRECTION_STORE_ERROR"), result, QStringLiteral("load"), true, timer.elapsed());
        return result;
    }

    int acceptedCount = 0;
    for (const QJsonValue value : correctionsValue.toArray())
    {
        if (!value.isObject())
        {
            continue;
        }
        TranslationCorrectionEntry correction;
        QString correctionError;
        if (!correctionFromJson(value.toObject(), &correction, &correctionError))
        {
            continue;
        }
        const TranslationCorrectionModel::AddResult addResult = model->addOrUpdateCorrection(correction, true);
        if (addResult.accepted)
        {
            ++acceptedCount;
        }
    }

    result.success = true;
    result.reason = QStringLiteral("loaded");
    result.correctionCount = acceptedCount;
    logStoreEvent(QStringLiteral("LIVEGAME_PHASE3_CORRECTION_STORE_LOAD"), result, QStringLiteral("load"), true, timer.elapsed());
    return result;
}

QString TranslationCorrectionStore::defaultStorePath()
{
    const QString appDataPath = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    return QDir(appDataPath).filePath(QStringLiteral("translation_feed/corrections_v1.json"));
}
