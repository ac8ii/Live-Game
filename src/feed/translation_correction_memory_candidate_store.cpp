#include "feed/translation_correction_memory_candidate_store.h"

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
QJsonArray stringListToArray(const QStringList &values)
{
    QJsonArray array;
    for (const QString &value : values)
    {
        array.append(value);
    }
    return array;
}

QStringList arrayToStringList(const QJsonValue &value)
{
    QStringList values;
    for (const QJsonValue item : value.toArray())
    {
        values.append(item.toString());
    }
    return values;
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

QJsonObject candidateToJson(const TranslationCorrectionMemoryCandidate &candidate)
{
    QJsonObject object;
    object.insert(QStringLiteral("candidateId"), candidate.candidateId);
    object.insert(QStringLiteral("approvalId"), candidate.approvalId);
    object.insert(QStringLiteral("correctionId"), candidate.correctionId);
    object.insert(QStringLiteral("reviewItemId"), candidate.reviewItemId);
    object.insert(QStringLiteral("phraseIdentityId"), candidate.phraseIdentityId);
    object.insert(QStringLiteral("phraseScopeKeyHash"), candidate.phraseScopeKeyHash);
    object.insert(QStringLiteral("gameId"), candidate.gameId);
    object.insert(QStringLiteral("profileId"), candidate.profileId);
    object.insert(QStringLiteral("profileKey"), candidate.profileKey);
    object.insert(QStringLiteral("sourceLanguage"), candidate.sourceLanguage);
    object.insert(QStringLiteral("targetLanguage"), candidate.targetLanguage);
    object.insert(QStringLiteral("sourceHash"), candidate.sourceHash);
    object.insert(QStringLiteral("originalTranslationHash"), candidate.originalTranslationHash);
    object.insert(QStringLiteral("correctedTranslationHash"), candidate.correctedTranslationHash);
    object.insert(QStringLiteral("candidateState"), candidate.candidateState);
    object.insert(QStringLiteral("candidateReason"), candidate.candidateReason);
    object.insert(QStringLiteral("conflictIds"), stringListToArray(candidate.conflictIds));
    object.insert(QStringLiteral("scopeGateReason"), candidate.scopeGateReason);
    object.insert(QStringLiteral("phraseIdentityReason"), candidate.phraseIdentityReason);
    object.insert(QStringLiteral("approvalState"), candidate.approvalState);
    object.insert(QStringLiteral("privacyState"), candidate.privacyState);
    object.insert(QStringLiteral("createdAtMs"), QString::number(candidate.createdAtMs));
    object.insert(QStringLiteral("updatedAtMs"), QString::number(candidate.updatedAtMs));
    object.insert(QStringLiteral("revokedAtMs"), QString::number(candidate.revokedAtMs));
    object.insert(QStringLiteral("invalidatedAtMs"), QString::number(candidate.invalidatedAtMs));
    object.insert(QStringLiteral("metadataOnly"), true);
    return object;
}

bool candidateFromJson(const QJsonObject &object,
                       TranslationCorrectionMemoryCandidate *candidate,
                       QString *error)
{
    if (candidate == nullptr)
    {
        if (error != nullptr)
        {
            *error = QStringLiteral("null_candidate");
        }
        return false;
    }

    TranslationCorrectionMemoryCandidate parsed;
    parsed.candidateId = object.value(QStringLiteral("candidateId")).toString();
    parsed.approvalId = object.value(QStringLiteral("approvalId")).toString();
    parsed.correctionId = object.value(QStringLiteral("correctionId")).toString();
    parsed.reviewItemId = object.value(QStringLiteral("reviewItemId")).toString();
    parsed.phraseIdentityId = object.value(QStringLiteral("phraseIdentityId")).toString();
    parsed.phraseScopeKeyHash = object.value(QStringLiteral("phraseScopeKeyHash")).toString();
    parsed.gameId = object.value(QStringLiteral("gameId")).toString();
    parsed.profileId = object.value(QStringLiteral("profileId")).toString();
    parsed.profileKey = object.value(QStringLiteral("profileKey")).toString();
    parsed.sourceLanguage = object.value(QStringLiteral("sourceLanguage")).toString();
    parsed.targetLanguage = object.value(QStringLiteral("targetLanguage")).toString();
    parsed.sourceHash = object.value(QStringLiteral("sourceHash")).toString();
    parsed.originalTranslationHash = object.value(QStringLiteral("originalTranslationHash")).toString();
    parsed.correctedTranslationHash = object.value(QStringLiteral("correctedTranslationHash")).toString();
    parsed.candidateState = object.value(QStringLiteral("candidateState")).toString(QStringLiteral("candidate"));
    parsed.candidateReason = object.value(QStringLiteral("candidateReason")).toString();
    parsed.conflictIds = arrayToStringList(object.value(QStringLiteral("conflictIds")));
    parsed.scopeGateReason = object.value(QStringLiteral("scopeGateReason")).toString();
    parsed.phraseIdentityReason = object.value(QStringLiteral("phraseIdentityReason")).toString();
    parsed.approvalState = object.value(QStringLiteral("approvalState")).toString();
    parsed.privacyState = object.value(QStringLiteral("privacyState")).toString(QStringLiteral("active"));
    parsed.createdAtMs = jsonInteger(object, QStringLiteral("createdAtMs"));
    parsed.updatedAtMs = jsonInteger(object, QStringLiteral("updatedAtMs"));
    parsed.revokedAtMs = jsonInteger(object, QStringLiteral("revokedAtMs"));
    parsed.invalidatedAtMs = jsonInteger(object, QStringLiteral("invalidatedAtMs"));
    parsed.metadataOnly = object.value(QStringLiteral("metadataOnly")).toBool(false);

    if (!TranslationCorrectionMemoryCandidateModel::isValidPersistedCandidate(parsed, error))
    {
        return false;
    }

    *candidate = parsed;
    return true;
}

void logStoreEvent(const QString &eventName,
                   const TranslationCorrectionMemoryCandidateStoreResult &result,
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
    fields.insert(QStringLiteral("candidateCount"), result.candidateCount);
    fields.insert(QStringLiteral("bytes"), QString::number(result.bytes));
    fields.insert(QStringLiteral("operation"), operation);
    fields.insert(QStringLiteral("durationMs"), durationMs);
    fields.insert(QStringLiteral("fullTextLogged"), false);
    PipelineDiagnostics::logEvent(eventName, fields);
    logInfo(QStringLiteral("TranslationCorrectionMemoryCandidate"),
            QStringLiteral("%1 enabled=%2 success=%3 reason=%4 schemaVersion=%5 candidateCount=%6 bytes=%7 operation=%8 durationMs=%9 path='%10' fullTextLogged=false")
                .arg(eventName,
                     enabled ? QStringLiteral("true") : QStringLiteral("false"),
                     result.success ? QStringLiteral("true") : QStringLiteral("false"),
                     result.reason,
                     QString::number(result.schemaVersion),
                     QString::number(result.candidateCount),
                     QString::number(result.bytes),
                     operation,
                     QString::number(durationMs),
                     result.path));
}
}

TranslationCorrectionMemoryCandidateStore::TranslationCorrectionMemoryCandidateStore(QString path)
    : m_path(path.trimmed().isEmpty() ? defaultStorePath() : path.trimmed())
{
}

QString TranslationCorrectionMemoryCandidateStore::path() const
{
    return m_path;
}

TranslationCorrectionMemoryCandidateStoreResult TranslationCorrectionMemoryCandidateStore::save(
    const TranslationCorrectionMemoryCandidateModel &model,
    const bool enabled) const
{
    QElapsedTimer timer;
    timer.start();

    TranslationCorrectionMemoryCandidateStoreResult result;
    result.path = m_path;
    result.schemaVersion = kSchemaVersion;
    result.candidateCount = model.size();

    if (!enabled)
    {
        result.success = true;
        result.reason = QStringLiteral("feature_flag_disabled");
        logStoreEvent(QStringLiteral("LIVEGAME_PHASE3_CORRECTION_MEMORY_CANDIDATE_STORE_SAVE"),
                      result,
                      QStringLiteral("save"),
                      false,
                      timer.elapsed());
        return result;
    }

    QJsonArray candidates;
    for (const TranslationCorrectionMemoryCandidate &candidate : model.candidates())
    {
        candidates.append(candidateToJson(candidate));
    }

    const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
    QJsonObject root;
    root.insert(QStringLiteral("schema_version"), kSchemaVersion);
    root.insert(QStringLiteral("created_at_ms"), nowMs);
    root.insert(QStringLiteral("updated_at_ms"), nowMs);
    root.insert(QStringLiteral("candidates"), candidates);

    const QByteArray payload = QJsonDocument(root).toJson(QJsonDocument::Indented);
    result.bytes = payload.size();

    QDir directory(QFileInfo(m_path).absolutePath());
    if (!directory.exists() && !directory.mkpath(QStringLiteral(".")))
    {
        result.reason = QStringLiteral("directory_create_failed");
        logStoreEvent(QStringLiteral("LIVEGAME_PHASE3_CORRECTION_MEMORY_CANDIDATE_STORE_ERROR"),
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
        logStoreEvent(QStringLiteral("LIVEGAME_PHASE3_CORRECTION_MEMORY_CANDIDATE_STORE_ERROR"),
                      result,
                      QStringLiteral("save"),
                      true,
                      timer.elapsed());
        return result;
    }
    if (file.write(payload) != payload.size())
    {
        result.reason = QStringLiteral("write_failed");
        logStoreEvent(QStringLiteral("LIVEGAME_PHASE3_CORRECTION_MEMORY_CANDIDATE_STORE_ERROR"),
                      result,
                      QStringLiteral("save"),
                      true,
                      timer.elapsed());
        return result;
    }
    if (!file.commit())
    {
        result.reason = QStringLiteral("commit_failed");
        logStoreEvent(QStringLiteral("LIVEGAME_PHASE3_CORRECTION_MEMORY_CANDIDATE_STORE_ERROR"),
                      result,
                      QStringLiteral("save"),
                      true,
                      timer.elapsed());
        return result;
    }

    result.success = true;
    result.reason = QStringLiteral("saved");
    result.bytes = QFileInfo(m_path).size();
    logStoreEvent(QStringLiteral("LIVEGAME_PHASE3_CORRECTION_MEMORY_CANDIDATE_STORE_SAVE"),
                  result,
                  QStringLiteral("save"),
                  true,
                  timer.elapsed());
    return result;
}

TranslationCorrectionMemoryCandidateStoreResult TranslationCorrectionMemoryCandidateStore::load(
    TranslationCorrectionMemoryCandidateModel *model) const
{
    QElapsedTimer timer;
    timer.start();

    TranslationCorrectionMemoryCandidateStoreResult result;
    result.path = m_path;
    result.schemaVersion = kSchemaVersion;

    if (model == nullptr)
    {
        result.reason = QStringLiteral("null_model");
        logStoreEvent(QStringLiteral("LIVEGAME_PHASE3_CORRECTION_MEMORY_CANDIDATE_STORE_ERROR"),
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
        logStoreEvent(QStringLiteral("LIVEGAME_PHASE3_CORRECTION_MEMORY_CANDIDATE_STORE_LOAD"),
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
        logStoreEvent(QStringLiteral("LIVEGAME_PHASE3_CORRECTION_MEMORY_CANDIDATE_STORE_ERROR"),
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
        logStoreEvent(QStringLiteral("LIVEGAME_PHASE3_CORRECTION_MEMORY_CANDIDATE_STORE_ERROR"),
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
        logStoreEvent(QStringLiteral("LIVEGAME_PHASE3_CORRECTION_MEMORY_CANDIDATE_STORE_ERROR"),
                      result,
                      QStringLiteral("load"),
                      true,
                      timer.elapsed());
        return result;
    }

    const QJsonValue candidatesValue = root.value(QStringLiteral("candidates"));
    if (!candidatesValue.isArray())
    {
        result.success = true;
        result.reason = QStringLiteral("candidates_not_array");
        logStoreEvent(QStringLiteral("LIVEGAME_PHASE3_CORRECTION_MEMORY_CANDIDATE_STORE_ERROR"),
                      result,
                      QStringLiteral("load"),
                      true,
                      timer.elapsed());
        return result;
    }

    int acceptedCount = 0;
    for (const QJsonValue value : candidatesValue.toArray())
    {
        if (!value.isObject())
        {
            continue;
        }
        TranslationCorrectionMemoryCandidate candidate;
        QString candidateError;
        if (!candidateFromJson(value.toObject(), &candidate, &candidateError))
        {
            continue;
        }
        const TranslationCorrectionMemoryCandidateResult addResult =
            model->importCandidateFromStore(candidate);
        if (addResult.accepted)
        {
            ++acceptedCount;
        }
    }

    result.success = true;
    result.reason = QStringLiteral("loaded");
    result.candidateCount = acceptedCount;
    logStoreEvent(QStringLiteral("LIVEGAME_PHASE3_CORRECTION_MEMORY_CANDIDATE_STORE_LOAD"),
                  result,
                  QStringLiteral("load"),
                  true,
                  timer.elapsed());
    return result;
}

QString TranslationCorrectionMemoryCandidateStore::defaultStorePath()
{
    const QString appDataPath = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    return QDir(appDataPath).filePath(QStringLiteral("translation_feed/correction_memory_candidates_v1.json"));
}
