#include "feed/translation_correction_privacy_action_model.h"

#include "core/logging.h"
#include "core/pipeline_diagnostics.h"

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

TranslationCorrectionEntry correctionForResult(const TranslationCorrectionModel &model,
                                               const TranslationCorrectionPrivacyActionResult &result)
{
    for (const TranslationCorrectionEntry &correction : model.corrections())
    {
        if (sameId(correction.correctionId, result.correctionId)
            || sameId(correction.feedEntryId, result.feedEntryId)
            || sameId(correction.subtitleUnitId, result.subtitleUnitId)
            || sameId(correction.logicalRequestId, result.logicalRequestId))
        {
            return correction;
        }
    }
    return {};
}

void logPrivacySummary(const TranslationCorrectionPrivacyActionResult &result)
{
    QJsonObject fields;
    fields.insert(QStringLiteral("action"), result.action);
    fields.insert(QStringLiteral("correctionId"), result.correctionId);
    fields.insert(QStringLiteral("feedEntryId"), result.feedEntryId);
    fields.insert(QStringLiteral("subtitleUnitId"), result.subtitleUnitId);
    fields.insert(QStringLiteral("logicalRequestId"), result.logicalRequestId);
    fields.insert(QStringLiteral("privacyState"), result.privacyState);
    fields.insert(QStringLiteral("correctionUpdated"), result.correctionUpdated);
    fields.insert(QStringLiteral("historyEventAdded"), result.historyEventAdded);
    fields.insert(QStringLiteral("decisionInvalidated"), result.decisionInvalidated);
    fields.insert(QStringLiteral("saved"), result.saved);
    fields.insert(QStringLiteral("reason"), result.reason);
    fields.insert(QStringLiteral("success"), result.success);
    fields.insert(QStringLiteral("fullTextLogged"), false);
    PipelineDiagnostics::logEvent(QStringLiteral("LIVEGAME_PHASE3_CORRECTION_PRIVACY_SUMMARY"), fields);
    logInfo(QStringLiteral("TranslationCorrection"),
            QStringLiteral("LIVEGAME_PHASE3_CORRECTION_PRIVACY_SUMMARY action=%1 correctionId=%2 feedEntryId=%3 privacyState=%4 correctionUpdated=%5 historyEventAdded=%6 decisionInvalidated=%7 saved=%8 reason=%9 success=%10 fullTextLogged=false")
                .arg(result.action.isEmpty() ? QStringLiteral("-") : result.action,
                     result.correctionId.isEmpty() ? QStringLiteral("-") : result.correctionId,
                     result.feedEntryId.isEmpty() ? QStringLiteral("-") : result.feedEntryId,
                     result.privacyState.isEmpty() ? QStringLiteral("-") : result.privacyState,
                     result.correctionUpdated ? QStringLiteral("true") : QStringLiteral("false"),
                     result.historyEventAdded ? QStringLiteral("true") : QStringLiteral("false"),
                     result.decisionInvalidated ? QStringLiteral("true") : QStringLiteral("false"),
                     result.saved ? QStringLiteral("true") : QStringLiteral("false"),
                     result.reason.isEmpty() ? QStringLiteral("-") : result.reason,
                     result.success ? QStringLiteral("true") : QStringLiteral("false")));
}
}

TranslationCorrectionPrivacyActionResult TranslationCorrectionPrivacyActionModel::apply(
    const TranslationCorrectionPrivacyActionRequest &request,
    TranslationCorrectionModel *correctionModel,
    TranslationCorrectionHistoryModel *historyModel,
    TranslationCorrectionReviewDecisionModel *decisionModel,
    const bool enabled) const
{
    TranslationCorrectionPrivacyActionResult result;
    if (correctionModel == nullptr)
    {
        result.rejected = true;
        result.action = request.action.trimmed().toCaseFolded();
        result.reason = QStringLiteral("correction_model_unavailable");
        return result;
    }

    result = correctionModel->applyPrivacyAction(request, enabled);
    if (!result.success)
    {
        logPrivacySummary(result);
        return result;
    }

    const TranslationCorrectionEntry correction = correctionForResult(*correctionModel, result);
    if (historyModel != nullptr)
    {
        const TranslationCorrectionHistoryModel::AppendResult appendResult =
            historyModel->appendEvent(makeHistoryEvent(request, result, correction), enabled);
        result.historyEventAdded = appendResult.accepted;
    }

    if (decisionModel != nullptr)
    {
        TranslationCorrectionPrivacyActionRequest decisionRequest = request;
        decisionRequest.action = result.action;
        decisionRequest.correctionId = result.correctionId;
        decisionRequest.feedEntryId = result.feedEntryId;
        decisionRequest.subtitleUnitId = result.subtitleUnitId;
        decisionRequest.logicalRequestId = result.logicalRequestId;
        const TranslationCorrectionReviewDecisionResult decisionResult =
            decisionModel->invalidateDecisionForPrivacyAction(decisionRequest, enabled);
        result.decisionInvalidated = decisionResult.accepted;
    }

    logPrivacySummary(result);
    return result;
}

TranslationCorrectionHistoryEvent TranslationCorrectionPrivacyActionModel::makeHistoryEvent(
    const TranslationCorrectionPrivacyActionRequest &request,
    const TranslationCorrectionPrivacyActionResult &result,
    const TranslationCorrectionEntry &correction) const
{
    TranslationCorrectionHistoryEvent event;
    event.correctionId = result.correctionId;
    event.feedEntryId = result.feedEntryId.isEmpty() ? request.feedEntryId.trimmed() : result.feedEntryId;
    event.subtitleUnitId = result.subtitleUnitId.isEmpty() ? request.subtitleUnitId.trimmed() : result.subtitleUnitId;
    event.revisionId = correction.revisionId;
    event.progressiveUtteranceId = correction.progressiveUtteranceId;
    event.logicalRequestId = result.logicalRequestId.isEmpty() ? request.logicalRequestId.trimmed() : result.logicalRequestId;
    event.eventType = result.action.trimmed().toCaseFolded() == QStringLiteral("delete")
        ? QStringLiteral("deleted")
        : result.action.trimmed().toCaseFolded() == QStringLiteral("redact")
            ? QStringLiteral("redacted")
            : QStringLiteral("archived");
    event.previousStatus = TranslationCorrectionModel::statusName(correction.status);
    event.newStatus = result.privacyState;
    event.previousCorrectedHash = correction.normalizedCorrectedTranslationHash;
    event.newCorrectedHash = correction.normalizedCorrectedTranslationHash;
    event.createdAtMs = QDateTime::currentMSecsSinceEpoch();
    event.gameId = correction.gameId;
    event.speakerId = correction.speakerId;
    event.sourceLanguage = correction.sourceLanguage;
    event.targetLanguage = correction.targetLanguage;
    event.note = QStringLiteral("privacy_action_%1").arg(event.eventType);
    return event;
}
