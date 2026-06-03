#include "feed/translation_correction_review_model.h"

#include "core/logging.h"
#include "core/pipeline_diagnostics.h"

#include <QJsonObject>

namespace
{
bool sameId(const QString &left, const QString &right)
{
    return !left.trimmed().isEmpty()
        && !right.trimmed().isEmpty()
        && left.compare(right, Qt::CaseInsensitive) == 0;
}

int correctionStatusRank(const TranslationCorrectionStatus status)
{
    switch (status)
    {
    case TranslationCorrectionStatus::Accepted:
        return 3;
    case TranslationCorrectionStatus::Draft:
        return 2;
    case TranslationCorrectionStatus::Rejected:
        return 1;
    }
    return 0;
}

int matchPriorityFor(const TranslationFeedEntry &feedEntry, const TranslationCorrectionEntry &correction)
{
    if (sameId(feedEntry.feedEntryId, correction.feedEntryId))
    {
        return 3;
    }
    if (sameId(feedEntry.subtitleUnitId, correction.subtitleUnitId))
    {
        return 2;
    }
    if (sameId(feedEntry.logicalRequestId, correction.logicalRequestId))
    {
        const QString sourceHash = TranslationCorrectionModel::normalizedTextHash(feedEntry.sourceText);
        const QString translationHash = TranslationCorrectionModel::normalizedTextHash(feedEntry.translatedText);
        if ((!sourceHash.isEmpty() && sourceHash == correction.normalizedSourceHash)
            || (!translationHash.isEmpty() && translationHash == correction.normalizedOriginalTranslationHash))
        {
            return 1;
        }
    }
    return 0;
}

QString currentStatusFor(const TranslationCorrectionStatus status)
{
    switch (status)
    {
    case TranslationCorrectionStatus::Accepted:
        return QStringLiteral("accepted_current");
    case TranslationCorrectionStatus::Draft:
        return QStringLiteral("draft_current");
    case TranslationCorrectionStatus::Rejected:
        return QStringLiteral("rejected_current");
    }
    return QStringLiteral("none");
}
}

TranslationCorrectionReviewModel::TranslationCorrectionReviewModel(
    const TranslationCorrectionModel *correctionModel,
    const TranslationCorrectionHistoryModel *historyModel)
    : m_correctionModel(correctionModel)
    , m_historyModel(historyModel)
{
}

void TranslationCorrectionReviewModel::setCorrectionModel(const TranslationCorrectionModel *correctionModel)
{
    m_correctionModel = correctionModel;
}

void TranslationCorrectionReviewModel::setHistoryModel(const TranslationCorrectionHistoryModel *historyModel)
{
    m_historyModel = historyModel;
}

TranslationCorrectionReviewState TranslationCorrectionReviewModel::emptyState(const QString &reason)
{
    TranslationCorrectionReviewState state;
    state.currentStatus = QStringLiteral("none");
    state.reviewStateLabel = QStringLiteral("none");
    state.memoryCandidateBlockedReason = reason.trimmed().isEmpty() ? QStringLiteral("no_correction") : reason.trimmed();
    return state;
}

QString TranslationCorrectionReviewModel::reviewLabelFor(const TranslationCorrectionReviewState &state)
{
    if (!state.hasCorrection)
    {
        return QStringLiteral("none");
    }
    if (state.currentStatus == QStringLiteral("archived_current"))
    {
        return QStringLiteral("archived_current");
    }
    if (state.currentStatus == QStringLiteral("deleted_current"))
    {
        return QStringLiteral("deleted_current");
    }
    if (state.currentStatus == QStringLiteral("redacted_current"))
    {
        return QStringLiteral("redacted_current");
    }
    if (state.currentStatus == QStringLiteral("rejected_current"))
    {
        return QStringLiteral("rejected_current");
    }
    if (state.currentStatus == QStringLiteral("draft_current"))
    {
        return QStringLiteral("draft_current");
    }
    if (state.hasAcceptedCorrection)
    {
        return QStringLiteral("accepted_current");
    }
    return state.currentStatus.trimmed().isEmpty() ? QStringLiteral("none") : state.currentStatus;
}

TranslationCorrectionReviewState TranslationCorrectionReviewModel::reviewStateForCorrection(
    const TranslationCorrectionEntry &correction,
    const bool enabled) const
{
    if (!enabled)
    {
        TranslationCorrectionReviewState skipped = emptyState(QStringLiteral("feature_flag_disabled"));
        emitDiagnostic(QStringLiteral("LIVEGAME_PHASE3_CORRECTION_REVIEW_STATE_SKIPPED"),
                       false,
                       skipped.memoryCandidateBlockedReason,
                       skipped);
        return skipped;
    }

    if (correction.correctionId.trimmed().isEmpty()
        && correction.feedEntryId.trimmed().isEmpty()
        && correction.subtitleUnitId.trimmed().isEmpty()
        && correction.logicalRequestId.trimmed().isEmpty())
    {
        TranslationCorrectionReviewState none = emptyState(QStringLiteral("no_correction"));
        emitDiagnostic(QStringLiteral("LIVEGAME_PHASE3_CORRECTION_REVIEW_STATE_SKIPPED"),
                       true,
                       none.memoryCandidateBlockedReason,
                       none);
        return none;
    }

    TranslationCorrectionReviewState state;
    state.hasCorrection = true;
    state.correctionId = correction.correctionId;
    state.feedEntryId = correction.feedEntryId;
    state.subtitleUnitId = correction.subtitleUnitId;
    state.logicalRequestId = correction.logicalRequestId;
    state.currentStatus = currentStatusFor(correction.status);
    state.hasAcceptedCorrection = correction.status == TranslationCorrectionStatus::Accepted;
    if (TranslationCorrectionModel::isDeleted(correction))
    {
        state.currentStatus = QStringLiteral("deleted_current");
        state.hasAcceptedCorrection = false;
    }
    else if (TranslationCorrectionModel::isRedacted(correction))
    {
        state.currentStatus = QStringLiteral("redacted_current");
        state.hasAcceptedCorrection = false;
    }
    else if (TranslationCorrectionModel::isArchived(correction))
    {
        state.currentStatus = QStringLiteral("archived_current");
        state.hasAcceptedCorrection = false;
    }

    const QVector<TranslationCorrectionHistoryEvent> events = matchingEventsFor(correction);
    populateHistory(&state, events);
    if (state.latestEventType == QStringLiteral("deleted"))
    {
        state.currentStatus = QStringLiteral("deleted_current");
        state.hasAcceptedCorrection = false;
    }
    else if (state.latestEventType == QStringLiteral("redacted"))
    {
        state.currentStatus = QStringLiteral("redacted_current");
        state.hasAcceptedCorrection = false;
    }
    else if (state.latestEventType == QStringLiteral("archived"))
    {
        state.currentStatus = QStringLiteral("archived_current");
        state.hasAcceptedCorrection = false;
    }
    else if (state.latestEventType == QStringLiteral("rejected"))
    {
        state.currentStatus = QStringLiteral("rejected_current");
        state.hasAcceptedCorrection = false;
    }
    state.reviewStateLabel = reviewLabelFor(state);
    populateMemoryEligibility(&state, correction);

    emitDiagnostic(QStringLiteral("LIVEGAME_PHASE3_CORRECTION_REVIEW_STATE_BUILT"),
                   true,
                   QStringLiteral("review_state_built"),
                   state);
    emitDiagnostic(QStringLiteral("LIVEGAME_PHASE3_CORRECTION_REVIEW_STATE_EXPOSED"),
                   true,
                   QStringLiteral("review_state_exposed"),
                   state);
    return state;
}

TranslationCorrectionReviewState TranslationCorrectionReviewModel::reviewStateForFeedEntry(
    const TranslationFeedEntry &feedEntry,
    const bool enabled) const
{
    if (!enabled)
    {
        TranslationCorrectionReviewState skipped = emptyState(QStringLiteral("feature_flag_disabled"));
        skipped.feedEntryId = feedEntry.feedEntryId;
        skipped.subtitleUnitId = feedEntry.subtitleUnitId;
        skipped.logicalRequestId = feedEntry.logicalRequestId;
        emitDiagnostic(QStringLiteral("LIVEGAME_PHASE3_CORRECTION_REVIEW_STATE_SKIPPED"),
                       false,
                       skipped.memoryCandidateBlockedReason,
                       skipped);
        return skipped;
    }

    const TranslationCorrectionEntry correction = bestCorrectionForFeedEntry(feedEntry);
    if (correction.correctionId.trimmed().isEmpty()
        && correction.feedEntryId.trimmed().isEmpty()
        && correction.subtitleUnitId.trimmed().isEmpty()
        && correction.logicalRequestId.trimmed().isEmpty())
    {
        TranslationCorrectionReviewState none = emptyState(QStringLiteral("no_correction"));
        none.feedEntryId = feedEntry.feedEntryId;
        none.subtitleUnitId = feedEntry.subtitleUnitId;
        none.logicalRequestId = feedEntry.logicalRequestId;
        emitDiagnostic(QStringLiteral("LIVEGAME_PHASE3_CORRECTION_REVIEW_STATE_SKIPPED"),
                       true,
                       none.memoryCandidateBlockedReason,
                       none);
        return none;
    }

    return reviewStateForCorrection(correction, enabled);
}

TranslationCorrectionEntry TranslationCorrectionReviewModel::bestCorrectionForFeedEntry(
    const TranslationFeedEntry &feedEntry) const
{
    if (m_correctionModel == nullptr)
    {
        return {};
    }

    TranslationCorrectionEntry best;
    int bestPriority = 0;
    bool found = false;
    for (const TranslationCorrectionEntry &correction : m_correctionModel->corrections())
    {
        const int priority = matchPriorityFor(feedEntry, correction);
        if (priority <= 0)
        {
            continue;
        }
        if (!found
            || priority > bestPriority
            || (priority == bestPriority
                && correctionStatusRank(correction.status) > correctionStatusRank(best.status))
            || (priority == bestPriority
                && correctionStatusRank(correction.status) == correctionStatusRank(best.status)
                && correction.updatedAtMs > best.updatedAtMs))
        {
            best = correction;
            bestPriority = priority;
            found = true;
        }
    }
    return best;
}

QVector<TranslationCorrectionHistoryEvent> TranslationCorrectionReviewModel::matchingEventsFor(
    const TranslationCorrectionEntry &correction) const
{
    QVector<TranslationCorrectionHistoryEvent> matches;
    if (m_historyModel == nullptr)
    {
        return matches;
    }
    for (const TranslationCorrectionHistoryEvent &event : m_historyModel->events())
    {
        if (sameId(event.correctionId, correction.correctionId)
            || sameId(event.feedEntryId, correction.feedEntryId)
            || sameId(event.subtitleUnitId, correction.subtitleUnitId)
            || sameId(event.logicalRequestId, correction.logicalRequestId))
        {
            matches.append(event);
        }
    }
    return matches;
}

void TranslationCorrectionReviewModel::populateHistory(
    TranslationCorrectionReviewState *state,
    const QVector<TranslationCorrectionHistoryEvent> &events) const
{
    if (state == nullptr)
    {
        return;
    }
    state->eventCount = events.size();
    state->hasHistory = !events.isEmpty();
    for (const TranslationCorrectionHistoryEvent &event : events)
    {
        const QString eventType = event.eventType.trimmed().toCaseFolded();
        if (eventType == QStringLiteral("accepted"))
        {
            ++state->acceptedCount;
        }
        else if (eventType == QStringLiteral("superseded"))
        {
            ++state->supersededCount;
            state->hasSupersededHistory = true;
        }
        else if (eventType == QStringLiteral("rejected"))
        {
            ++state->rejectedCount;
        }
        else if (eventType == QStringLiteral("archived"))
        {
            ++state->archivedCount;
        }

        if (event.createdAtMs >= state->latestEventAtMs)
        {
            state->latestEventAtMs = event.createdAtMs;
            state->latestEventType = eventType;
        }
    }
}

void TranslationCorrectionReviewModel::populateMemoryEligibility(
    TranslationCorrectionReviewState *state,
    const TranslationCorrectionEntry &correction) const
{
    if (state == nullptr)
    {
        return;
    }
    state->isMemoryCandidateEligible = false;

    if (!state->hasCorrection)
    {
        state->memoryCandidateBlockedReason = QStringLiteral("no_correction");
        return;
    }
    if (!state->hasAcceptedCorrection || state->currentStatus != QStringLiteral("accepted_current"))
    {
        if (state->currentStatus == QStringLiteral("deleted_current"))
        {
            state->memoryCandidateBlockedReason = QStringLiteral("user_deleted_correction");
        }
        else if (state->currentStatus == QStringLiteral("redacted_current"))
        {
            state->memoryCandidateBlockedReason = QStringLiteral("user_redacted_correction");
        }
        else if (state->currentStatus == QStringLiteral("archived_current"))
        {
            state->memoryCandidateBlockedReason = QStringLiteral("archived_correction");
        }
        else
        {
            state->memoryCandidateBlockedReason = QStringLiteral("not_accepted_current");
        }
        return;
    }
    if (state->latestEventType == QStringLiteral("deleted"))
    {
        state->memoryCandidateBlockedReason = QStringLiteral("user_deleted_correction");
        return;
    }
    if (state->latestEventType == QStringLiteral("redacted"))
    {
        state->memoryCandidateBlockedReason = QStringLiteral("user_redacted_correction");
        return;
    }
    if (state->latestEventType == QStringLiteral("archived")
        || state->latestEventType == QStringLiteral("rejected"))
    {
        state->memoryCandidateBlockedReason = QStringLiteral("inactive_review_state");
        return;
    }
    if (correction.gameId.trimmed().isEmpty())
    {
        state->memoryCandidateBlockedReason = QStringLiteral("missing_game_scope");
        return;
    }
    const bool hasSourceIdentity =
        !correction.normalizedSourceHash.trimmed().isEmpty()
        || !correction.logicalRequestId.trimmed().isEmpty()
        || !correction.feedEntryId.trimmed().isEmpty()
        || !correction.subtitleUnitId.trimmed().isEmpty();
    if (!hasSourceIdentity)
    {
        state->memoryCandidateBlockedReason = QStringLiteral("missing_source_identity");
        return;
    }

    state->isMemoryCandidateEligible = true;
    state->memoryCandidateBlockedReason = QStringLiteral("eligible_metadata_only");
}

void TranslationCorrectionReviewModel::emitDiagnostic(const QString &eventName,
                                                      const bool enabled,
                                                      const QString &reason,
                                                      const TranslationCorrectionReviewState &state) const
{
    QJsonObject fields;
    fields.insert(QStringLiteral("enabled"), enabled);
    fields.insert(QStringLiteral("correctionId"), state.correctionId);
    fields.insert(QStringLiteral("feedEntryId"), state.feedEntryId);
    fields.insert(QStringLiteral("subtitleUnitId"), state.subtitleUnitId);
    fields.insert(QStringLiteral("logicalRequestId"), state.logicalRequestId);
    fields.insert(QStringLiteral("currentStatus"), state.currentStatus);
    fields.insert(QStringLiteral("latestEventType"), state.latestEventType);
    fields.insert(QStringLiteral("eventCount"), state.eventCount);
    fields.insert(QStringLiteral("hasSupersededHistory"), state.hasSupersededHistory);
    fields.insert(QStringLiteral("memoryCandidateEligible"), state.isMemoryCandidateEligible);
    fields.insert(QStringLiteral("memoryCandidateBlockedReason"), state.memoryCandidateBlockedReason);
    fields.insert(QStringLiteral("reason"), reason);
    fields.insert(QStringLiteral("fullTextLogged"), false);
    PipelineDiagnostics::logEvent(eventName, fields);
    logInfo(QStringLiteral("TranslationCorrection"),
            QStringLiteral("%1 enabled=%2 correctionId=%3 feedEntryId=%4 subtitleUnitId=%5 logicalRequestId=%6 currentStatus=%7 latestEventType=%8 eventCount=%9 hasSupersededHistory=%10 memoryCandidateEligible=%11 memoryCandidateBlockedReason=%12 reason=%13 fullTextLogged=false")
                .arg(eventName,
                     enabled ? QStringLiteral("true") : QStringLiteral("false"),
                     state.correctionId.isEmpty() ? QStringLiteral("-") : state.correctionId,
                     state.feedEntryId.isEmpty() ? QStringLiteral("-") : state.feedEntryId,
                     state.subtitleUnitId.isEmpty() ? QStringLiteral("-") : state.subtitleUnitId,
                     state.logicalRequestId.isEmpty() ? QStringLiteral("-") : state.logicalRequestId,
                     state.currentStatus,
                     state.latestEventType.isEmpty() ? QStringLiteral("-") : state.latestEventType,
                     QString::number(state.eventCount),
                     state.hasSupersededHistory ? QStringLiteral("true") : QStringLiteral("false"),
                     state.isMemoryCandidateEligible ? QStringLiteral("true") : QStringLiteral("false"),
                     state.memoryCandidateBlockedReason,
                     reason));
}
