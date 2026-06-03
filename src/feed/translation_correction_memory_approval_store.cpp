#include "feed/translation_correction_memory_approval_store.h"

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

QJsonObject approvalToJson(const TranslationCorrectionMemoryApproval &approval)
{
    QJsonObject object;
    object.insert(QStringLiteral("approvalId"), approval.approvalId);
    object.insert(QStringLiteral("correctionId"), approval.correctionId);
    object.insert(QStringLiteral("reviewItemId"), approval.reviewItemId);
    object.insert(QStringLiteral("phraseIdentityId"), approval.phraseIdentityId);
    object.insert(QStringLiteral("phraseScopeKeyHash"), approval.phraseScopeKeyHash);
    object.insert(QStringLiteral("gameId"), approval.gameId);
    object.insert(QStringLiteral("profileId"), approval.profileId);
    object.insert(QStringLiteral("profileKey"), approval.profileKey);
    object.insert(QStringLiteral("sourceLanguage"), approval.sourceLanguage);
    object.insert(QStringLiteral("targetLanguage"), approval.targetLanguage);
    object.insert(QStringLiteral("approvalState"),
                  TranslationCorrectionMemoryApprovalModel::stateName(approval.approvalState));
    object.insert(QStringLiteral("approvalReason"), approval.approvalReason);
    object.insert(QStringLiteral("approvedAtMs"), QString::number(approval.approvedAtMs));
    object.insert(QStringLiteral("updatedAtMs"), QString::number(approval.updatedAtMs));
    object.insert(QStringLiteral("revokedAtMs"), QString::number(approval.revokedAtMs));
    object.insert(QStringLiteral("approvedBy"), approval.approvedBy);
    object.insert(QStringLiteral("sourceHash"), approval.sourceHash);
    object.insert(QStringLiteral("originalTranslationHash"), approval.originalTranslationHash);
    object.insert(QStringLiteral("correctedTranslationHash"), approval.correctedTranslationHash);
    object.insert(QStringLiteral("conflictIds"), stringListToArray(approval.conflictIds));
    object.insert(QStringLiteral("scopeGateReason"), approval.scopeGateReason);
    object.insert(QStringLiteral("phraseIdentityReason"), approval.phraseIdentityReason);
    object.insert(QStringLiteral("privacyState"), approval.privacyState);
    object.insert(QStringLiteral("metadataOnly"), true);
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

bool approvalFromJson(const QJsonObject &object,
                      TranslationCorrectionMemoryApproval *approval,
                      QString *error)
{
    if (approval == nullptr)
    {
        if (error != nullptr)
        {
            *error = QStringLiteral("null_approval");
        }
        return false;
    }

    TranslationCorrectionMemoryApproval parsed;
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
    parsed.approvalState = TranslationCorrectionMemoryApprovalModel::stateFromName(
        object.value(QStringLiteral("approvalState")).toString());
    parsed.approvalReason = object.value(QStringLiteral("approvalReason")).toString();
    parsed.approvedAtMs = jsonInteger(object, QStringLiteral("approvedAtMs"));
    parsed.updatedAtMs = jsonInteger(object, QStringLiteral("updatedAtMs"));
    parsed.revokedAtMs = jsonInteger(object, QStringLiteral("revokedAtMs"));
    parsed.approvedBy = object.value(QStringLiteral("approvedBy")).toString();
    parsed.sourceHash = object.value(QStringLiteral("sourceHash")).toString();
    parsed.originalTranslationHash = object.value(QStringLiteral("originalTranslationHash")).toString();
    parsed.correctedTranslationHash = object.value(QStringLiteral("correctedTranslationHash")).toString();
    parsed.conflictIds = arrayToStringList(object.value(QStringLiteral("conflictIds")));
    parsed.scopeGateReason = object.value(QStringLiteral("scopeGateReason")).toString();
    parsed.phraseIdentityReason = object.value(QStringLiteral("phraseIdentityReason")).toString();
    parsed.privacyState = object.value(QStringLiteral("privacyState")).toString(QStringLiteral("active"));
    parsed.metadataOnly = object.value(QStringLiteral("metadataOnly")).toBool(false);

    if (!TranslationCorrectionMemoryApprovalModel::isValidPersistedApproval(parsed, error))
    {
        return false;
    }

    *approval = parsed;
    return true;
}

void logStoreEvent(const QString &eventName,
                   const TranslationCorrectionMemoryApprovalStoreResult &result,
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
    fields.insert(QStringLiteral("approvalCount"), result.approvalCount);
    fields.insert(QStringLiteral("bytes"), QString::number(result.bytes));
    fields.insert(QStringLiteral("operation"), operation);
    fields.insert(QStringLiteral("durationMs"), durationMs);
    fields.insert(QStringLiteral("fullTextLogged"), false);
    PipelineDiagnostics::logEvent(eventName, fields);
    logInfo(QStringLiteral("TranslationCorrectionMemoryApproval"),
            QStringLiteral("%1 enabled=%2 success=%3 reason=%4 schemaVersion=%5 approvalCount=%6 bytes=%7 operation=%8 durationMs=%9 path='%10' fullTextLogged=false")
                .arg(eventName,
                     enabled ? QStringLiteral("true") : QStringLiteral("false"),
                     result.success ? QStringLiteral("true") : QStringLiteral("false"),
                     result.reason,
                     QString::number(result.schemaVersion),
                     QString::number(result.approvalCount),
                     QString::number(result.bytes),
                     operation,
                     QString::number(durationMs),
                     result.path));
}
}

TranslationCorrectionMemoryApprovalStore::TranslationCorrectionMemoryApprovalStore(QString path)
    : m_path(path.trimmed().isEmpty() ? defaultStorePath() : path.trimmed())
{
}

QString TranslationCorrectionMemoryApprovalStore::path() const
{
    return m_path;
}

TranslationCorrectionMemoryApprovalStoreResult TranslationCorrectionMemoryApprovalStore::save(
    const TranslationCorrectionMemoryApprovalModel &model) const
{
    QElapsedTimer timer;
    timer.start();

    TranslationCorrectionMemoryApprovalStoreResult result;
    result.path = m_path;
    result.schemaVersion = kSchemaVersion;
    result.approvalCount = model.size();

    if (!model.options().enabled)
    {
        result.success = true;
        result.reason = QStringLiteral("feature_flag_disabled");
        logStoreEvent(QStringLiteral("LIVEGAME_PHASE3_CORRECTION_MEMORY_APPROVAL_STORE_SAVE"),
                      result,
                      QStringLiteral("save"),
                      false,
                      timer.elapsed());
        return result;
    }

    QJsonArray approvals;
    for (const TranslationCorrectionMemoryApproval &approval : model.approvals())
    {
        approvals.append(approvalToJson(approval));
    }

    const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
    QJsonObject root;
    root.insert(QStringLiteral("schema_version"), kSchemaVersion);
    root.insert(QStringLiteral("created_at_ms"), nowMs);
    root.insert(QStringLiteral("updated_at_ms"), nowMs);
    root.insert(QStringLiteral("approvals"), approvals);

    const QByteArray payload = QJsonDocument(root).toJson(QJsonDocument::Indented);
    result.bytes = payload.size();

    QDir directory(QFileInfo(m_path).absolutePath());
    if (!directory.exists() && !directory.mkpath(QStringLiteral(".")))
    {
        result.reason = QStringLiteral("directory_create_failed");
        logStoreEvent(QStringLiteral("LIVEGAME_PHASE3_CORRECTION_MEMORY_APPROVAL_STORE_ERROR"),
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
        logStoreEvent(QStringLiteral("LIVEGAME_PHASE3_CORRECTION_MEMORY_APPROVAL_STORE_ERROR"),
                      result,
                      QStringLiteral("save"),
                      true,
                      timer.elapsed());
        return result;
    }
    if (file.write(payload) != payload.size())
    {
        result.reason = QStringLiteral("write_failed");
        logStoreEvent(QStringLiteral("LIVEGAME_PHASE3_CORRECTION_MEMORY_APPROVAL_STORE_ERROR"),
                      result,
                      QStringLiteral("save"),
                      true,
                      timer.elapsed());
        return result;
    }
    if (!file.commit())
    {
        result.reason = QStringLiteral("commit_failed");
        logStoreEvent(QStringLiteral("LIVEGAME_PHASE3_CORRECTION_MEMORY_APPROVAL_STORE_ERROR"),
                      result,
                      QStringLiteral("save"),
                      true,
                      timer.elapsed());
        return result;
    }

    result.success = true;
    result.reason = QStringLiteral("saved");
    result.bytes = QFileInfo(m_path).size();
    logStoreEvent(QStringLiteral("LIVEGAME_PHASE3_CORRECTION_MEMORY_APPROVAL_STORE_SAVE"),
                  result,
                  QStringLiteral("save"),
                  true,
                  timer.elapsed());
    return result;
}

TranslationCorrectionMemoryApprovalStoreResult TranslationCorrectionMemoryApprovalStore::load(
    TranslationCorrectionMemoryApprovalModel *model) const
{
    QElapsedTimer timer;
    timer.start();

    TranslationCorrectionMemoryApprovalStoreResult result;
    result.path = m_path;
    result.schemaVersion = kSchemaVersion;

    if (model == nullptr)
    {
        result.reason = QStringLiteral("null_model");
        logStoreEvent(QStringLiteral("LIVEGAME_PHASE3_CORRECTION_MEMORY_APPROVAL_STORE_ERROR"),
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
        logStoreEvent(QStringLiteral("LIVEGAME_PHASE3_CORRECTION_MEMORY_APPROVAL_STORE_LOAD"),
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
        logStoreEvent(QStringLiteral("LIVEGAME_PHASE3_CORRECTION_MEMORY_APPROVAL_STORE_ERROR"),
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
        logStoreEvent(QStringLiteral("LIVEGAME_PHASE3_CORRECTION_MEMORY_APPROVAL_STORE_ERROR"),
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
        logStoreEvent(QStringLiteral("LIVEGAME_PHASE3_CORRECTION_MEMORY_APPROVAL_STORE_ERROR"),
                      result,
                      QStringLiteral("load"),
                      true,
                      timer.elapsed());
        return result;
    }

    const QJsonValue approvalsValue = root.value(QStringLiteral("approvals"));
    if (!approvalsValue.isArray())
    {
        result.success = true;
        result.reason = QStringLiteral("approvals_not_array");
        logStoreEvent(QStringLiteral("LIVEGAME_PHASE3_CORRECTION_MEMORY_APPROVAL_STORE_ERROR"),
                      result,
                      QStringLiteral("load"),
                      true,
                      timer.elapsed());
        return result;
    }

    int acceptedCount = 0;
    for (const QJsonValue value : approvalsValue.toArray())
    {
        if (!value.isObject())
        {
            continue;
        }
        TranslationCorrectionMemoryApproval approval;
        QString approvalError;
        if (!approvalFromJson(value.toObject(), &approval, &approvalError))
        {
            continue;
        }
        const TranslationCorrectionMemoryApprovalResult addResult =
            model->importApprovalFromStore(approval);
        if (addResult.accepted)
        {
            ++acceptedCount;
        }
    }

    result.success = true;
    result.reason = QStringLiteral("loaded");
    result.approvalCount = acceptedCount;
    logStoreEvent(QStringLiteral("LIVEGAME_PHASE3_CORRECTION_MEMORY_APPROVAL_STORE_LOAD"),
                  result,
                  QStringLiteral("load"),
                  true,
                  timer.elapsed());
    return result;
}

QString TranslationCorrectionMemoryApprovalStore::defaultStorePath()
{
    const QString appDataPath = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    return QDir(appDataPath).filePath(QStringLiteral("translation_feed/correction_memory_approvals_v1.json"));
}
