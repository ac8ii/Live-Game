#include "feed/translation_correction_review_decision_store.h"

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
QJsonObject decisionToJson(const TranslationCorrectionReviewDecision &decision)
{
    QJsonObject object;
    object.insert(QStringLiteral("decisionId"), decision.decisionId);
    object.insert(QStringLiteral("reviewItemId"), decision.reviewItemId);
    object.insert(QStringLiteral("correctionId"), decision.correctionId);
    object.insert(QStringLiteral("feedEntryId"), decision.feedEntryId);
    object.insert(QStringLiteral("subtitleUnitId"), decision.subtitleUnitId);
    object.insert(QStringLiteral("logicalRequestId"), decision.logicalRequestId);
    object.insert(QStringLiteral("decision"), decision.decision);
    object.insert(QStringLiteral("reason"), decision.reason);
    QJsonArray conflictIds;
    for (const QString &conflictId : decision.conflictIds)
    {
        conflictIds.append(conflictId);
    }
    object.insert(QStringLiteral("conflictIds"), conflictIds);
    object.insert(QStringLiteral("blocksMemoryCandidate"), decision.blocksMemoryCandidate);
    object.insert(QStringLiteral("memoryCandidateMetadataOnly"), decision.memoryCandidateMetadataOnly);
    object.insert(QStringLiteral("createdAtMs"), QString::number(decision.createdAtMs));
    object.insert(QStringLiteral("updatedAtMs"), QString::number(decision.updatedAtMs));
    object.insert(QStringLiteral("gameId"), decision.gameId);
    object.insert(QStringLiteral("speakerId"), decision.speakerId);
    object.insert(QStringLiteral("sourceHash"), decision.sourceHash);
    object.insert(QStringLiteral("originalTranslationHash"), decision.originalTranslationHash);
    object.insert(QStringLiteral("correctedTranslationHash"), decision.correctedTranslationHash);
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

bool decisionFromJson(const QJsonObject &object,
                      TranslationCorrectionReviewDecision *decision,
                      QString *error)
{
    if (decision == nullptr)
    {
        if (error != nullptr)
        {
            *error = QStringLiteral("null_decision");
        }
        return false;
    }

    TranslationCorrectionReviewDecision parsed;
    parsed.decisionId = object.value(QStringLiteral("decisionId")).toString();
    parsed.reviewItemId = object.value(QStringLiteral("reviewItemId")).toString();
    parsed.correctionId = object.value(QStringLiteral("correctionId")).toString();
    parsed.feedEntryId = object.value(QStringLiteral("feedEntryId")).toString();
    parsed.subtitleUnitId = object.value(QStringLiteral("subtitleUnitId")).toString();
    parsed.logicalRequestId = object.value(QStringLiteral("logicalRequestId")).toString();
    parsed.decision = object.value(QStringLiteral("decision")).toString();
    parsed.reason = object.value(QStringLiteral("reason")).toString();
    for (const QJsonValue value : object.value(QStringLiteral("conflictIds")).toArray())
    {
        parsed.conflictIds.append(value.toString());
    }
    parsed.blocksMemoryCandidate = object.value(QStringLiteral("blocksMemoryCandidate")).toBool(true);
    parsed.memoryCandidateMetadataOnly = object.value(QStringLiteral("memoryCandidateMetadataOnly")).toBool(true);
    parsed.createdAtMs = jsonInteger(object, QStringLiteral("createdAtMs"));
    parsed.updatedAtMs = jsonInteger(object, QStringLiteral("updatedAtMs"));
    parsed.gameId = object.value(QStringLiteral("gameId")).toString();
    parsed.speakerId = object.value(QStringLiteral("speakerId")).toString();
    parsed.sourceHash = object.value(QStringLiteral("sourceHash")).toString();
    parsed.originalTranslationHash = object.value(QStringLiteral("originalTranslationHash")).toString();
    parsed.correctedTranslationHash = object.value(QStringLiteral("correctedTranslationHash")).toString();

    if (parsed.decision.trimmed().isEmpty()
        || !TranslationCorrectionReviewDecisionModel::isValidDecision(parsed.decision)
        || parsed.decision.trimmed().toCaseFolded() == QStringLiteral("none"))
    {
        if (error != nullptr)
        {
            *error = QStringLiteral("invalid_decision");
        }
        return false;
    }
    if (parsed.reviewItemId.trimmed().isEmpty()
        && parsed.correctionId.trimmed().isEmpty()
        && parsed.feedEntryId.trimmed().isEmpty()
        && parsed.subtitleUnitId.trimmed().isEmpty()
        && parsed.logicalRequestId.trimmed().isEmpty())
    {
        if (error != nullptr)
        {
            *error = QStringLiteral("missing_review_identity");
        }
        return false;
    }

    *decision = parsed;
    return true;
}

void logStoreEvent(const QString &eventName,
                   const TranslationCorrectionReviewDecisionStoreResult &result,
                   const QString &operation,
                   const qint64 durationMs)
{
    QJsonObject fields;
    fields.insert(QStringLiteral("enabled"), true);
    fields.insert(QStringLiteral("path"), result.path);
    fields.insert(QStringLiteral("success"), result.success);
    fields.insert(QStringLiteral("reason"), result.reason);
    fields.insert(QStringLiteral("schemaVersion"), result.schemaVersion);
    fields.insert(QStringLiteral("decisionCount"), result.decisionCount);
    fields.insert(QStringLiteral("bytes"), QString::number(result.bytes));
    fields.insert(QStringLiteral("operation"), operation);
    fields.insert(QStringLiteral("durationMs"), durationMs);
    fields.insert(QStringLiteral("fullTextLogged"), false);
    PipelineDiagnostics::logEvent(eventName, fields);
    logInfo(QStringLiteral("TranslationCorrectionDecision"),
            QStringLiteral("%1 enabled=true success=%2 reason=%3 schemaVersion=%4 decisionCount=%5 bytes=%6 operation=%7 durationMs=%8 path='%9' fullTextLogged=false")
                .arg(eventName,
                     result.success ? QStringLiteral("true") : QStringLiteral("false"),
                     result.reason,
                     QString::number(result.schemaVersion),
                     QString::number(result.decisionCount),
                     QString::number(result.bytes),
                     operation,
                     QString::number(durationMs),
                     result.path));
}
}

TranslationCorrectionReviewDecisionStore::TranslationCorrectionReviewDecisionStore(QString path)
    : m_path(path.trimmed().isEmpty() ? defaultStorePath() : path.trimmed())
{
}

QString TranslationCorrectionReviewDecisionStore::path() const
{
    return m_path;
}

TranslationCorrectionReviewDecisionStoreResult TranslationCorrectionReviewDecisionStore::save(
    const TranslationCorrectionReviewDecisionModel &model) const
{
    QElapsedTimer timer;
    timer.start();

    TranslationCorrectionReviewDecisionStoreResult result;
    result.path = m_path;
    result.schemaVersion = kSchemaVersion;
    result.decisionCount = model.size();

    QJsonArray decisions;
    for (const TranslationCorrectionReviewDecision &decision : model.decisions())
    {
        decisions.append(decisionToJson(decision));
    }

    const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
    QJsonObject root;
    root.insert(QStringLiteral("schema_version"), kSchemaVersion);
    root.insert(QStringLiteral("created_at_ms"), nowMs);
    root.insert(QStringLiteral("updated_at_ms"), nowMs);
    root.insert(QStringLiteral("decisions"), decisions);

    const QByteArray payload = QJsonDocument(root).toJson(QJsonDocument::Indented);
    result.bytes = payload.size();

    QDir directory(QFileInfo(m_path).absolutePath());
    if (!directory.exists() && !directory.mkpath(QStringLiteral(".")))
    {
        result.reason = QStringLiteral("directory_create_failed");
        logStoreEvent(QStringLiteral("LIVEGAME_PHASE3_CORRECTION_REVIEW_DECISION_STORE_ERROR"), result, QStringLiteral("save"), timer.elapsed());
        return result;
    }

    QSaveFile file(m_path);
    if (!file.open(QIODevice::WriteOnly))
    {
        result.reason = QStringLiteral("open_failed");
        logStoreEvent(QStringLiteral("LIVEGAME_PHASE3_CORRECTION_REVIEW_DECISION_STORE_ERROR"), result, QStringLiteral("save"), timer.elapsed());
        return result;
    }
    if (file.write(payload) != payload.size())
    {
        result.reason = QStringLiteral("write_failed");
        logStoreEvent(QStringLiteral("LIVEGAME_PHASE3_CORRECTION_REVIEW_DECISION_STORE_ERROR"), result, QStringLiteral("save"), timer.elapsed());
        return result;
    }
    if (!file.commit())
    {
        result.reason = QStringLiteral("commit_failed");
        logStoreEvent(QStringLiteral("LIVEGAME_PHASE3_CORRECTION_REVIEW_DECISION_STORE_ERROR"), result, QStringLiteral("save"), timer.elapsed());
        return result;
    }

    result.success = true;
    result.reason = QStringLiteral("saved");
    result.bytes = QFileInfo(m_path).size();
    logStoreEvent(QStringLiteral("LIVEGAME_PHASE3_CORRECTION_REVIEW_DECISION_STORE_SAVE"), result, QStringLiteral("save"), timer.elapsed());
    return result;
}

TranslationCorrectionReviewDecisionStoreResult TranslationCorrectionReviewDecisionStore::load(
    TranslationCorrectionReviewDecisionModel *model) const
{
    QElapsedTimer timer;
    timer.start();

    TranslationCorrectionReviewDecisionStoreResult result;
    result.path = m_path;
    result.schemaVersion = kSchemaVersion;

    if (model == nullptr)
    {
        result.reason = QStringLiteral("null_model");
        logStoreEvent(QStringLiteral("LIVEGAME_PHASE3_CORRECTION_REVIEW_DECISION_STORE_ERROR"), result, QStringLiteral("load"), timer.elapsed());
        return result;
    }

    QFile file(m_path);
    if (!file.exists())
    {
        result.success = true;
        result.reason = QStringLiteral("missing_file");
        logStoreEvent(QStringLiteral("LIVEGAME_PHASE3_CORRECTION_REVIEW_DECISION_STORE_LOAD"), result, QStringLiteral("load"), timer.elapsed());
        return result;
    }
    if (!file.open(QIODevice::ReadOnly))
    {
        result.reason = QStringLiteral("open_failed");
        result.bytes = QFileInfo(m_path).size();
        logStoreEvent(QStringLiteral("LIVEGAME_PHASE3_CORRECTION_REVIEW_DECISION_STORE_ERROR"), result, QStringLiteral("load"), timer.elapsed());
        return result;
    }

    const QByteArray payload = file.readAll();
    result.bytes = payload.size();

    QJsonParseError parseError;
    const QJsonDocument document = QJsonDocument::fromJson(payload, &parseError);
    if (parseError.error != QJsonParseError::NoError || !document.isObject())
    {
        result.reason = QStringLiteral("invalid_json");
        logStoreEvent(QStringLiteral("LIVEGAME_PHASE3_CORRECTION_REVIEW_DECISION_STORE_ERROR"), result, QStringLiteral("load"), timer.elapsed());
        return result;
    }

    const QJsonObject root = document.object();
    const int schemaVersion = root.value(QStringLiteral("schema_version")).toInt();
    result.schemaVersion = schemaVersion;
    if (schemaVersion != kSchemaVersion)
    {
        result.reason = QStringLiteral("unsupported_schema_version");
        logStoreEvent(QStringLiteral("LIVEGAME_PHASE3_CORRECTION_REVIEW_DECISION_STORE_ERROR"), result, QStringLiteral("load"), timer.elapsed());
        return result;
    }

    const QJsonValue decisionsValue = root.value(QStringLiteral("decisions"));
    if (!decisionsValue.isArray())
    {
        result.reason = QStringLiteral("decisions_not_array");
        logStoreEvent(QStringLiteral("LIVEGAME_PHASE3_CORRECTION_REVIEW_DECISION_STORE_ERROR"), result, QStringLiteral("load"), timer.elapsed());
        return result;
    }

    int acceptedCount = 0;
    for (const QJsonValue value : decisionsValue.toArray())
    {
        if (!value.isObject())
        {
            continue;
        }
        TranslationCorrectionReviewDecision decision;
        QString decisionError;
        if (!decisionFromJson(value.toObject(), &decision, &decisionError))
        {
            continue;
        }
        const TranslationCorrectionReviewDecisionResult addResult =
            model->addOrUpdateDecision(decision, true);
        if (addResult.accepted)
        {
            ++acceptedCount;
        }
    }

    result.success = true;
    result.reason = QStringLiteral("loaded");
    result.decisionCount = acceptedCount;
    logStoreEvent(QStringLiteral("LIVEGAME_PHASE3_CORRECTION_REVIEW_DECISION_STORE_LOAD"), result, QStringLiteral("load"), timer.elapsed());
    return result;
}

QString TranslationCorrectionReviewDecisionStore::defaultStorePath()
{
    const QString appDataPath = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    return QDir(appDataPath).filePath(QStringLiteral("translation_feed/correction_review_decisions_v1.json"));
}
