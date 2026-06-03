#include "feed/translation_correction_model.h"

#include "core/logging.h"
#include "core/pipeline_diagnostics.h"
#include "core/utility.h"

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

QString eventNameForKind(const TranslationCorrectionModel::ChangeKind kind)
{
    switch (kind)
    {
    case TranslationCorrectionModel::ChangeKind::Added:
        return QStringLiteral("LIVEGAME_PHASE3_CORRECTION_ADDED");
    case TranslationCorrectionModel::ChangeKind::Updated:
        return QStringLiteral("LIVEGAME_PHASE3_CORRECTION_UPDATED");
    case TranslationCorrectionModel::ChangeKind::PrivacyUpdated:
        return QStringLiteral("LIVEGAME_PHASE3_CORRECTION_PRIVACY_ACTION_APPLIED");
    case TranslationCorrectionModel::ChangeKind::Rejected:
        return QStringLiteral("LIVEGAME_PHASE3_CORRECTION_REJECTED");
    }
    return QStringLiteral("LIVEGAME_PHASE3_CORRECTION_REJECTED");
}

bool samePrivacyIdentity(const TranslationCorrectionEntry &correction,
                         const TranslationCorrectionPrivacyActionRequest &request)
{
    return sameId(correction.correctionId, request.correctionId)
        || sameId(correction.feedEntryId, request.feedEntryId)
        || sameId(correction.subtitleUnitId, request.subtitleUnitId)
        || sameId(correction.logicalRequestId, request.logicalRequestId);
}
}

TranslationCorrectionModel::TranslationCorrectionModel(QObject *parent)
    : QObject(parent)
{
}

TranslationCorrectionModel::AddResult TranslationCorrectionModel::addOrUpdateCorrection(TranslationCorrectionEntry correction,
                                                                                        const bool flagEnabled)
{
    AddResult result;
    normalizeCorrection(&correction);

    if (!flagEnabled)
    {
        result.rejected = true;
        result.reason = QStringLiteral("feature_flag_disabled");
        emitDiagnostic(ChangeKind::Rejected, correction, result, flagEnabled, result.reason);
        return result;
    }

    if (correction.correctedTranslatedText.trimmed().isEmpty()
        && !isPrivacyInactive(correction))
    {
        result.rejected = true;
        result.reason = QStringLiteral("empty_corrected_translation");
        emitDiagnostic(ChangeKind::Rejected, correction, result, flagEnabled, result.reason);
        return result;
    }

    if (correction.feedEntryId.trimmed().isEmpty()
        && correction.subtitleUnitId.trimmed().isEmpty()
        && correction.logicalRequestId.trimmed().isEmpty())
    {
        result.rejected = true;
        result.reason = QStringLiteral("missing_feed_identity");
        emitDiagnostic(ChangeKind::Rejected, correction, result, flagEnabled, result.reason);
        return result;
    }

    const int updateIndex = findUpdateIndex(correction);
    if (updateIndex >= 0)
    {
        TranslationCorrectionEntry updated = correction;
        if (updated.correctionId.trimmed().isEmpty())
        {
            updated.correctionId = m_corrections.at(updateIndex).correctionId;
        }
        if (updated.createdAtMs <= 0)
        {
            updated.createdAtMs = m_corrections.at(updateIndex).createdAtMs;
        }
        if (updated.updatedAtMs < updated.createdAtMs)
        {
            updated.updatedAtMs = QDateTime::currentMSecsSinceEpoch();
        }
        m_corrections[updateIndex] = updated;
        result.accepted = true;
        result.updated = true;
        result.index = updateIndex;
        result.correctionId = updated.correctionId;
        result.reason = QStringLiteral("updated_existing_correction");
        emitDiagnostic(ChangeKind::Updated, updated, result, flagEnabled, result.reason);
        return result;
    }

    correction.correctionId = makeCorrectionId(correction);
    m_corrections.append(correction);
    result.accepted = true;
    result.added = true;
    result.index = m_corrections.size() - 1;
    result.correctionId = correction.correctionId;
    result.reason = QStringLiteral("added_new_correction");
    emitDiagnostic(ChangeKind::Added, correction, result, flagEnabled, result.reason);
    return result;
}

TranslationCorrectionPrivacyActionResult TranslationCorrectionModel::applyPrivacyAction(
    const TranslationCorrectionPrivacyActionRequest &request,
    const bool flagEnabled)
{
    TranslationCorrectionPrivacyActionResult result;
    result.action = request.action.trimmed().toCaseFolded();

    emitPrivacyDiagnostic(QStringLiteral("LIVEGAME_PHASE3_CORRECTION_PRIVACY_ACTION_REQUESTED"),
                          request,
                          result,
                          flagEnabled);

    if (!flagEnabled)
    {
        result.rejected = true;
        result.reason = QStringLiteral("feature_flag_disabled");
        emitPrivacyDiagnostic(QStringLiteral("LIVEGAME_PHASE3_CORRECTION_PRIVACY_ACTION_REJECTED"),
                              request,
                              result,
                              flagEnabled);
        return result;
    }

    if (result.action != QStringLiteral("archive")
        && result.action != QStringLiteral("delete")
        && result.action != QStringLiteral("redact"))
    {
        result.rejected = true;
        result.reason = result.action.isEmpty()
            ? QStringLiteral("missing_privacy_action")
            : QStringLiteral("invalid_privacy_action");
        emitPrivacyDiagnostic(QStringLiteral("LIVEGAME_PHASE3_CORRECTION_PRIVACY_ACTION_REJECTED"),
                              request,
                              result,
                              flagEnabled);
        return result;
    }

    const int index = findPrivacyActionIndex(request);
    if (index < 0)
    {
        result.rejected = true;
        result.reason = QStringLiteral("correction_not_found");
        emitPrivacyDiagnostic(QStringLiteral("LIVEGAME_PHASE3_CORRECTION_PRIVACY_ACTION_REJECTED"),
                              request,
                              result,
                              flagEnabled);
        return result;
    }

    TranslationCorrectionEntry updated = m_corrections.at(index);
    const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
    result.correctionId = updated.correctionId;
    result.feedEntryId = updated.feedEntryId;
    result.subtitleUnitId = updated.subtitleUnitId;
    result.logicalRequestId = updated.logicalRequestId;

    if (result.action == QStringLiteral("archive"))
    {
        updated.privacyState = QStringLiteral("archived");
    }
    else if (result.action == QStringLiteral("delete"))
    {
        updated.deleted = true;
        updated.deletedAtMs = nowMs;
        updated.privacyState = QStringLiteral("deleted");
        updated.originalSourceText.clear();
        updated.originalTranslatedText.clear();
        updated.correctedTranslatedText.clear();
        updated.note.clear();
    }
    else if (result.action == QStringLiteral("redact"))
    {
        updated.redacted = true;
        updated.redactedAtMs = nowMs;
        updated.privacyState = QStringLiteral("redacted");
        updated.originalSourceText.clear();
        updated.originalTranslatedText.clear();
        updated.correctedTranslatedText.clear();
        updated.note.clear();
    }

    updated.updatedAtMs = qMax(updated.updatedAtMs, nowMs);
    normalizeCorrection(&updated);
    m_corrections[index] = updated;

    result.success = true;
    result.correctionUpdated = true;
    result.reason = QStringLiteral("privacy_action_applied");
    result.privacyState = updated.privacyState;
    emitPrivacyDiagnostic(QStringLiteral("LIVEGAME_PHASE3_CORRECTION_PRIVACY_ACTION_APPLIED"),
                          request,
                          result,
                          flagEnabled);
    if (result.action == QStringLiteral("delete")
        || result.action == QStringLiteral("redact"))
    {
        emitPrivacyDiagnostic(QStringLiteral("LIVEGAME_PHASE3_CORRECTION_PRIVACY_TEXT_REDACTED"),
                              request,
                              result,
                              flagEnabled);
    }

    AddResult updateResult;
    updateResult.accepted = true;
    updateResult.updated = true;
    updateResult.index = index;
    updateResult.correctionId = updated.correctionId;
    updateResult.reason = result.reason;
    emitDiagnostic(ChangeKind::PrivacyUpdated, updated, updateResult, flagEnabled, result.reason);
    return result;
}

TranslationCorrectionPrivacyActionResult TranslationCorrectionModel::archiveCorrection(
    const TranslationCorrectionPrivacyActionRequest &request,
    const bool flagEnabled)
{
    TranslationCorrectionPrivacyActionRequest archiveRequest = request;
    archiveRequest.action = QStringLiteral("archive");
    return applyPrivacyAction(archiveRequest, flagEnabled);
}

TranslationCorrectionPrivacyActionResult TranslationCorrectionModel::deleteCorrection(
    const TranslationCorrectionPrivacyActionRequest &request,
    const bool flagEnabled)
{
    TranslationCorrectionPrivacyActionRequest deleteRequest = request;
    deleteRequest.action = QStringLiteral("delete");
    return applyPrivacyAction(deleteRequest, flagEnabled);
}

TranslationCorrectionPrivacyActionResult TranslationCorrectionModel::redactCorrection(
    const TranslationCorrectionPrivacyActionRequest &request,
    const bool flagEnabled)
{
    TranslationCorrectionPrivacyActionRequest redactRequest = request;
    redactRequest.action = QStringLiteral("redact");
    return applyPrivacyAction(redactRequest, flagEnabled);
}

TranslationCorrectionEntry TranslationCorrectionModel::correctionForFeedEntry(const QString &feedEntryId) const
{
    for (const TranslationCorrectionEntry &correction : m_corrections)
    {
        if (sameId(correction.feedEntryId, feedEntryId))
        {
            return correction;
        }
    }
    return {};
}

QVector<TranslationCorrectionEntry> TranslationCorrectionModel::correctionsForLogicalRequest(const QString &logicalRequestId) const
{
    QVector<TranslationCorrectionEntry> matches;
    for (const TranslationCorrectionEntry &correction : m_corrections)
    {
        if (sameId(correction.logicalRequestId, logicalRequestId))
        {
            matches.append(correction);
        }
    }
    return matches;
}

QVector<TranslationCorrectionEntry> TranslationCorrectionModel::corrections() const
{
    return m_corrections;
}

void TranslationCorrectionModel::clearSessionDrafts()
{
    auto it = m_corrections.begin();
    while (it != m_corrections.end())
    {
        if (it->status == TranslationCorrectionStatus::Draft)
        {
            it = m_corrections.erase(it);
        }
        else
        {
            ++it;
        }
    }

    PipelineDiagnostics::logEvent(QStringLiteral("LIVEGAME_PHASE3_CORRECTION_SUMMARY"),
                                  {
                                      {QStringLiteral("reason"), QStringLiteral("clear_session_drafts")},
                                      {QStringLiteral("correctionCount"), m_corrections.size()},
                                      {QStringLiteral("fullTextLogged"), false}
                                  });
    logInfo(QStringLiteral("TranslationCorrection"),
            QStringLiteral("LIVEGAME_PHASE3_CORRECTION_SUMMARY reason=clear_session_drafts correctionCount=%1 fullTextLogged=false")
                .arg(QString::number(m_corrections.size())));
}

int TranslationCorrectionModel::size() const
{
    return m_corrections.size();
}

bool TranslationCorrectionModel::isEmpty() const
{
    return m_corrections.isEmpty();
}

QString TranslationCorrectionModel::statusName(const TranslationCorrectionStatus status)
{
    switch (status)
    {
    case TranslationCorrectionStatus::Draft:
        return QStringLiteral("draft");
    case TranslationCorrectionStatus::Accepted:
        return QStringLiteral("accepted");
    case TranslationCorrectionStatus::Rejected:
        return QStringLiteral("rejected");
    }
    return QStringLiteral("draft");
}

TranslationCorrectionStatus TranslationCorrectionModel::statusFromName(const QString &statusName)
{
    const QString normalized = statusName.trimmed().toCaseFolded();
    if (normalized == QStringLiteral("accepted"))
    {
        return TranslationCorrectionStatus::Accepted;
    }
    if (normalized == QStringLiteral("rejected"))
    {
        return TranslationCorrectionStatus::Rejected;
    }
    return TranslationCorrectionStatus::Draft;
}

QString TranslationCorrectionModel::normalizedTextHash(const QString &text)
{
    return sha256Hex(Utility::normalizeComparableText(Utility::normalizeDisplayText(text)));
}

QString TranslationCorrectionModel::normalizedPrivacyState(const QString &privacyState)
{
    const QString normalized = privacyState.trimmed().toCaseFolded();
    if (normalized == QStringLiteral("archived")
        || normalized == QStringLiteral("deleted")
        || normalized == QStringLiteral("redacted"))
    {
        return normalized;
    }
    return QStringLiteral("active");
}

bool TranslationCorrectionModel::isArchived(const TranslationCorrectionEntry &correction)
{
    return normalizedPrivacyState(correction.privacyState) == QStringLiteral("archived");
}

bool TranslationCorrectionModel::isDeleted(const TranslationCorrectionEntry &correction)
{
    return correction.deleted
        || normalizedPrivacyState(correction.privacyState) == QStringLiteral("deleted");
}

bool TranslationCorrectionModel::isRedacted(const TranslationCorrectionEntry &correction)
{
    return correction.redacted
        || normalizedPrivacyState(correction.privacyState) == QStringLiteral("redacted");
}

bool TranslationCorrectionModel::isPrivacyInactive(const TranslationCorrectionEntry &correction)
{
    return isArchived(correction) || isDeleted(correction) || isRedacted(correction);
}

int TranslationCorrectionModel::findUpdateIndex(const TranslationCorrectionEntry &correction) const
{
    for (int index = 0; index < m_corrections.size(); ++index)
    {
        const TranslationCorrectionEntry &existing = m_corrections.at(index);
        if (sameId(existing.correctionId, correction.correctionId))
        {
            return index;
        }
        if (correction.status == TranslationCorrectionStatus::Accepted
            && existing.status == TranslationCorrectionStatus::Accepted
            && sameId(existing.feedEntryId, correction.feedEntryId))
        {
            return index;
        }
        if (correction.status == TranslationCorrectionStatus::Accepted
            && existing.status == TranslationCorrectionStatus::Accepted
            && correction.feedEntryId.trimmed().isEmpty()
            && existing.feedEntryId.trimmed().isEmpty()
            && sameId(existing.subtitleUnitId, correction.subtitleUnitId))
        {
            return index;
        }
    }
    return -1;
}

int TranslationCorrectionModel::findPrivacyActionIndex(
    const TranslationCorrectionPrivacyActionRequest &request) const
{
    for (int index = 0; index < m_corrections.size(); ++index)
    {
        if (samePrivacyIdentity(m_corrections.at(index), request))
        {
            return index;
        }
    }
    return -1;
}

void TranslationCorrectionModel::normalizeCorrection(TranslationCorrectionEntry *correction) const
{
    if (correction == nullptr)
    {
        return;
    }

    correction->correctionId = correction->correctionId.trimmed();
    correction->feedEntryId = correction->feedEntryId.trimmed();
    correction->subtitleUnitId = correction->subtitleUnitId.trimmed();
    correction->revisionId = correction->revisionId.trimmed();
    correction->progressiveUtteranceId = correction->progressiveUtteranceId.trimmed();
    correction->logicalRequestId = correction->logicalRequestId.trimmed();
    correction->originalSourceText = Utility::normalizeDisplayText(correction->originalSourceText);
    correction->originalTranslatedText = Utility::normalizeDisplayText(correction->originalTranslatedText);
    correction->correctedTranslatedText = Utility::normalizeDisplayText(correction->correctedTranslatedText);
    correction->targetLanguage = correction->targetLanguage.trimmed();
    correction->sourceLanguage = correction->sourceLanguage.trimmed();
    correction->gameId = correction->gameId.trimmed();
    correction->speakerId = correction->speakerId.trimmed();
    correction->profileId = correction->profileId.trimmed();
    correction->profileKey = correction->profileKey.trimmed();
    correction->profileName = Utility::normalizeDisplayText(correction->profileName);
    correction->profileScopeKnown = !correction->profileId.isEmpty() || !correction->profileKey.isEmpty();
    correction->note = correction->note.trimmed();
    correction->privacyState = normalizedPrivacyState(correction->privacyState);
    if (correction->deleted)
    {
        correction->privacyState = QStringLiteral("deleted");
    }
    else if (correction->redacted)
    {
        correction->privacyState = QStringLiteral("redacted");
    }
    if (correction->privacyState == QStringLiteral("deleted"))
    {
        correction->deleted = true;
    }
    if (correction->privacyState == QStringLiteral("redacted"))
    {
        correction->redacted = true;
    }
    if (isDeleted(*correction) || isRedacted(*correction))
    {
        correction->originalSourceText.clear();
        correction->originalTranslatedText.clear();
        correction->correctedTranslatedText.clear();
        correction->note.clear();
    }
    const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
    if (correction->createdAtMs <= 0)
    {
        correction->createdAtMs = nowMs;
    }
    if (correction->updatedAtMs <= 0)
    {
        correction->updatedAtMs = correction->createdAtMs;
    }
    const bool inactive = isPrivacyInactive(*correction);
    if (!inactive || !correction->originalSourceText.trimmed().isEmpty() || correction->normalizedSourceHash.trimmed().isEmpty())
    {
        correction->normalizedSourceHash = normalizedTextHash(correction->originalSourceText);
    }
    if (!inactive
        || !correction->originalTranslatedText.trimmed().isEmpty()
        || correction->normalizedOriginalTranslationHash.trimmed().isEmpty())
    {
        correction->normalizedOriginalTranslationHash = normalizedTextHash(correction->originalTranslatedText);
    }
    if (!inactive
        || !correction->correctedTranslatedText.trimmed().isEmpty()
        || correction->normalizedCorrectedTranslationHash.trimmed().isEmpty())
    {
        correction->normalizedCorrectedTranslationHash = normalizedTextHash(correction->correctedTranslatedText);
    }
}

QString TranslationCorrectionModel::makeCorrectionId(const TranslationCorrectionEntry &correction) const
{
    if (!correction.correctionId.trimmed().isEmpty())
    {
        return correction.correctionId.trimmed();
    }
    const QString identity = !correction.feedEntryId.trimmed().isEmpty()
        ? correction.feedEntryId.trimmed()
        : !correction.subtitleUnitId.trimmed().isEmpty()
            ? correction.subtitleUnitId.trimmed()
            : correction.logicalRequestId.trimmed();
    return QStringLiteral("correction:%1:%2")
        .arg(identity.toCaseFolded(), correction.normalizedCorrectedTranslationHash.left(16));
}

void TranslationCorrectionModel::emitDiagnostic(const ChangeKind kind,
                                                const TranslationCorrectionEntry &correction,
                                                const AddResult &result,
                                                const bool flagEnabled,
                                                const QString &reason) const
{
    const QString eventName = eventNameForKind(kind);
    QJsonObject fields;
    fields.insert(QStringLiteral("correctionId"), correction.correctionId);
    fields.insert(QStringLiteral("feedEntryId"), correction.feedEntryId);
    fields.insert(QStringLiteral("subtitleUnitId"), correction.subtitleUnitId);
    fields.insert(QStringLiteral("logicalRequestId"), correction.logicalRequestId);
    fields.insert(QStringLiteral("targetLanguage"), correction.targetLanguage);
    fields.insert(QStringLiteral("status"), statusName(correction.status));
    fields.insert(QStringLiteral("privacyState"), correction.privacyState);
    fields.insert(QStringLiteral("redacted"), correction.redacted);
    fields.insert(QStringLiteral("deleted"), correction.deleted);
    fields.insert(QStringLiteral("originalLength"), correction.originalTranslatedText.size());
    fields.insert(QStringLiteral("correctedLength"), correction.correctedTranslatedText.size());
    fields.insert(QStringLiteral("normalizedSourceHash"), correction.normalizedSourceHash);
    fields.insert(QStringLiteral("normalizedCorrectedTranslationHash"), correction.normalizedCorrectedTranslationHash);
    fields.insert(QStringLiteral("reason"), reason);
    fields.insert(QStringLiteral("success"), result.accepted);
    fields.insert(QStringLiteral("correctionCount"), m_corrections.size());
    fields.insert(QStringLiteral("flagEnabled"), flagEnabled);
    fields.insert(QStringLiteral("fullTextLogged"), false);
    PipelineDiagnostics::logEvent(eventName, fields);
    logInfo(QStringLiteral("TranslationCorrection"),
            QStringLiteral("%1 correctionId=%2 feedEntryId=%3 subtitleUnitId=%4 logicalRequestId=%5 targetLanguage=%6 status=%7 privacyState=%8 originalLength=%9 correctedLength=%10 reason=%11 success=%12 correctionCount=%13 flagEnabled=%14 fullTextLogged=false")
                .arg(eventName,
                     correction.correctionId.isEmpty() ? QStringLiteral("-") : correction.correctionId,
                     correction.feedEntryId.isEmpty() ? QStringLiteral("-") : correction.feedEntryId,
                     correction.subtitleUnitId.isEmpty() ? QStringLiteral("-") : correction.subtitleUnitId,
                     correction.logicalRequestId.isEmpty() ? QStringLiteral("-") : correction.logicalRequestId,
                     correction.targetLanguage.isEmpty() ? QStringLiteral("-") : correction.targetLanguage,
                     statusName(correction.status),
                     correction.privacyState,
                     QString::number(correction.originalTranslatedText.size()),
                     QString::number(correction.correctedTranslatedText.size()),
                     reason,
                     result.accepted ? QStringLiteral("true") : QStringLiteral("false"),
                     QString::number(m_corrections.size()),
                     flagEnabled ? QStringLiteral("true") : QStringLiteral("false")));
}

void TranslationCorrectionModel::emitPrivacyDiagnostic(
    const QString &eventName,
    const TranslationCorrectionPrivacyActionRequest &request,
    const TranslationCorrectionPrivacyActionResult &result,
    const bool flagEnabled) const
{
    QJsonObject fields;
    fields.insert(QStringLiteral("action"), result.action.isEmpty() ? request.action.trimmed().toCaseFolded() : result.action);
    fields.insert(QStringLiteral("correctionId"), result.correctionId.isEmpty() ? request.correctionId.trimmed() : result.correctionId);
    fields.insert(QStringLiteral("feedEntryId"), result.feedEntryId.isEmpty() ? request.feedEntryId.trimmed() : result.feedEntryId);
    fields.insert(QStringLiteral("subtitleUnitId"), result.subtitleUnitId.isEmpty() ? request.subtitleUnitId.trimmed() : result.subtitleUnitId);
    fields.insert(QStringLiteral("logicalRequestId"), result.logicalRequestId.isEmpty() ? request.logicalRequestId.trimmed() : result.logicalRequestId);
    fields.insert(QStringLiteral("privacyState"), result.privacyState);
    fields.insert(QStringLiteral("correctionUpdated"), result.correctionUpdated);
    fields.insert(QStringLiteral("historyEventAdded"), result.historyEventAdded);
    fields.insert(QStringLiteral("decisionInvalidated"), result.decisionInvalidated);
    fields.insert(QStringLiteral("saved"), result.saved);
    fields.insert(QStringLiteral("reason"), result.reason);
    fields.insert(QStringLiteral("flagEnabled"), flagEnabled);
    fields.insert(QStringLiteral("success"), result.success);
    fields.insert(QStringLiteral("fullTextLogged"), false);
    PipelineDiagnostics::logEvent(eventName, fields);
    logInfo(QStringLiteral("TranslationCorrection"),
            QStringLiteral("%1 action=%2 correctionId=%3 feedEntryId=%4 subtitleUnitId=%5 logicalRequestId=%6 privacyState=%7 correctionUpdated=%8 historyEventAdded=%9 decisionInvalidated=%10 saved=%11 reason=%12 flagEnabled=%13 success=%14 fullTextLogged=false")
                .arg(eventName,
                     fields.value(QStringLiteral("action")).toString(),
                     fields.value(QStringLiteral("correctionId")).toString().isEmpty()
                         ? QStringLiteral("-")
                         : fields.value(QStringLiteral("correctionId")).toString(),
                     fields.value(QStringLiteral("feedEntryId")).toString().isEmpty()
                         ? QStringLiteral("-")
                         : fields.value(QStringLiteral("feedEntryId")).toString(),
                     fields.value(QStringLiteral("subtitleUnitId")).toString().isEmpty()
                         ? QStringLiteral("-")
                         : fields.value(QStringLiteral("subtitleUnitId")).toString(),
                     fields.value(QStringLiteral("logicalRequestId")).toString().isEmpty()
                         ? QStringLiteral("-")
                         : fields.value(QStringLiteral("logicalRequestId")).toString(),
                     result.privacyState.isEmpty() ? QStringLiteral("-") : result.privacyState,
                     result.correctionUpdated ? QStringLiteral("true") : QStringLiteral("false"),
                     result.historyEventAdded ? QStringLiteral("true") : QStringLiteral("false"),
                     result.decisionInvalidated ? QStringLiteral("true") : QStringLiteral("false"),
                     result.saved ? QStringLiteral("true") : QStringLiteral("false"),
                     result.reason.isEmpty() ? QStringLiteral("-") : result.reason,
                     flagEnabled ? QStringLiteral("true") : QStringLiteral("false"),
                     result.success ? QStringLiteral("true") : QStringLiteral("false")));
}
