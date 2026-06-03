#include "feed/translation_feed_read_model.h"

#include "core/logging.h"
#include "core/pipeline_diagnostics.h"
#include "feed/translation_correction_review_model.h"

#include <QJsonObject>

namespace
{
void logReadbackEvent(const QString &eventName,
                      const bool enabled,
                      const QString &reason,
                      const QString &consumer,
                      const int currentFeedSize,
                      const int snapshotSize)
{
    QJsonObject fields;
    fields.insert(QStringLiteral("enabled"), enabled);
    fields.insert(QStringLiteral("entryCount"), currentFeedSize);
    fields.insert(QStringLiteral("reason"), reason);
    fields.insert(QStringLiteral("currentFeedSize"), currentFeedSize);
    fields.insert(QStringLiteral("snapshotSize"), snapshotSize);
    fields.insert(QStringLiteral("consumer"), consumer.trimmed().isEmpty() ? QStringLiteral("unspecified") : consumer.trimmed());
    fields.insert(QStringLiteral("fullTextLogged"), false);
    PipelineDiagnostics::logEvent(eventName, fields);
    logInfo(QStringLiteral("TranslationFeed"),
            QStringLiteral("%1 enabled=%2 reason=%3 currentFeedSize=%4 snapshotSize=%5 consumer=%6 fullTextLogged=false")
                .arg(eventName,
                     enabled ? QStringLiteral("true") : QStringLiteral("false"),
                     reason,
                     QString::number(currentFeedSize),
                     QString::number(snapshotSize),
                     consumer.trimmed().isEmpty() ? QStringLiteral("unspecified") : consumer.trimmed()));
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

struct CorrectionMatch
{
    TranslationCorrectionEntry correction;
    int priority = 0;
    bool valid = false;
};

int matchPriorityFor(const TranslationFeedEntry &feedEntry, const TranslationCorrectionEntry &correction)
{
    if (!feedEntry.feedEntryId.trimmed().isEmpty()
        && feedEntry.feedEntryId.trimmed().compare(correction.feedEntryId.trimmed(), Qt::CaseInsensitive) == 0)
    {
        return 3;
    }
    if (!feedEntry.subtitleUnitId.trimmed().isEmpty()
        && feedEntry.subtitleUnitId.trimmed().compare(correction.subtitleUnitId.trimmed(), Qt::CaseInsensitive) == 0)
    {
        return 2;
    }
    if (!feedEntry.logicalRequestId.trimmed().isEmpty()
        && feedEntry.logicalRequestId.trimmed().compare(correction.logicalRequestId.trimmed(), Qt::CaseInsensitive) == 0)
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

bool betterCorrectionMatch(const CorrectionMatch &candidate, const CorrectionMatch &current)
{
    if (!current.valid)
    {
        return candidate.valid;
    }
    if (candidate.priority != current.priority)
    {
        return candidate.priority > current.priority;
    }
    const int candidateStatusRank = correctionStatusRank(candidate.correction.status);
    const int currentStatusRank = correctionStatusRank(current.correction.status);
    if (candidateStatusRank != currentStatusRank)
    {
        return candidateStatusRank > currentStatusRank;
    }
    return candidate.correction.updatedAtMs > current.correction.updatedAtMs;
}

CorrectionMatch bestCorrectionFor(const TranslationFeedEntry &feedEntry, const TranslationCorrectionModel *correctionModel)
{
    CorrectionMatch best;
    if (correctionModel == nullptr)
    {
        return best;
    }
    for (const TranslationCorrectionEntry &correction : correctionModel->corrections())
    {
        if (TranslationCorrectionModel::isPrivacyInactive(correction))
        {
            continue;
        }
        const int priority = matchPriorityFor(feedEntry, correction);
        if (priority <= 0)
        {
            continue;
        }
        CorrectionMatch candidate;
        candidate.correction = correction;
        candidate.priority = priority;
        candidate.valid = true;
        if (betterCorrectionMatch(candidate, best))
        {
            best = candidate;
        }
    }
    return best;
}

void logCorrectionReadbackEvent(const QString &eventName,
                                const bool enabled,
                                const QString &reason,
                                const TranslationFeedSnapshotEntry &entry,
                                const int joinedCount,
                                const int feedEntryCount)
{
    QJsonObject fields;
    fields.insert(QStringLiteral("enabled"), enabled);
    fields.insert(QStringLiteral("feedEntryId"), entry.feedEntryId);
    fields.insert(QStringLiteral("subtitleUnitId"), entry.subtitleUnitId);
    fields.insert(QStringLiteral("logicalRequestId"), entry.logicalRequestId);
    fields.insert(QStringLiteral("correctionId"), entry.correctionId);
    fields.insert(QStringLiteral("correctionStatus"), entry.correctionStatus);
    fields.insert(QStringLiteral("correctionPending"), entry.correctionPending);
    fields.insert(QStringLiteral("hasAcceptedCorrection"), entry.hasAcceptedCorrection);
    fields.insert(QStringLiteral("reason"), reason);
    fields.insert(QStringLiteral("joinedCount"), joinedCount);
    fields.insert(QStringLiteral("feedEntryCount"), feedEntryCount);
    fields.insert(QStringLiteral("fullTextLogged"), false);
    PipelineDiagnostics::logEvent(eventName, fields);
    logInfo(QStringLiteral("TranslationCorrection"),
            QStringLiteral("%1 enabled=%2 reason=%3 feedEntryId=%4 subtitleUnitId=%5 logicalRequestId=%6 correctionId=%7 correctionStatus=%8 correctionPending=%9 hasAcceptedCorrection=%10 joinedCount=%11 feedEntryCount=%12 fullTextLogged=false")
                .arg(eventName,
                     enabled ? QStringLiteral("true") : QStringLiteral("false"),
                     reason,
                     entry.feedEntryId,
                     entry.subtitleUnitId,
                     entry.logicalRequestId,
                     entry.correctionId,
                     entry.correctionStatus,
                     entry.correctionPending ? QStringLiteral("true") : QStringLiteral("false"),
                     entry.hasAcceptedCorrection ? QStringLiteral("true") : QStringLiteral("false"),
                     QString::number(joinedCount),
                     QString::number(feedEntryCount)));
}

void logCorrectionReviewSummary(const bool enabled,
                                const QString &reason,
                                const int exposedCount,
                                const int feedEntryCount)
{
    QJsonObject fields;
    fields.insert(QStringLiteral("enabled"), enabled);
    fields.insert(QStringLiteral("reason"), reason);
    fields.insert(QStringLiteral("eventCount"), exposedCount);
    fields.insert(QStringLiteral("feedEntryCount"), feedEntryCount);
    fields.insert(QStringLiteral("fullTextLogged"), false);
    PipelineDiagnostics::logEvent(QStringLiteral("LIVEGAME_PHASE3_CORRECTION_REVIEW_SUMMARY"), fields);
    logInfo(QStringLiteral("TranslationCorrection"),
            QStringLiteral("LIVEGAME_PHASE3_CORRECTION_REVIEW_SUMMARY enabled=%1 reason=%2 eventCount=%3 feedEntryCount=%4 fullTextLogged=false")
                .arg(enabled ? QStringLiteral("true") : QStringLiteral("false"),
                     reason,
                     QString::number(exposedCount),
                     QString::number(feedEntryCount)));
}
}

TranslationFeedReadModel::TranslationFeedReadModel(const TranslationFeedModel *model,
                                                   const TranslationCorrectionModel *correctionModel,
                                                   const TranslationCorrectionHistoryModel *correctionHistoryModel)
    : m_model(model)
    , m_correctionModel(correctionModel)
    , m_correctionHistoryModel(correctionHistoryModel)
{
}

void TranslationFeedReadModel::setModel(const TranslationFeedModel *model)
{
    m_model = model;
}

void TranslationFeedReadModel::setCorrectionModel(const TranslationCorrectionModel *correctionModel)
{
    m_correctionModel = correctionModel;
}

void TranslationFeedReadModel::setCorrectionHistoryModel(const TranslationCorrectionHistoryModel *correctionHistoryModel)
{
    m_correctionHistoryModel = correctionHistoryModel;
}

TranslationFeedReadbackResult TranslationFeedReadModel::snapshot(const bool enabled,
                                                                 const QString &consumer,
                                                                 const int limit,
                                                                 const bool correctionsEnabled) const
{
    TranslationFeedReadbackResult result;
    result.enabled = enabled;
    result.consumer = consumer.trimmed().isEmpty() ? QStringLiteral("unspecified") : consumer.trimmed();

    if (!enabled)
    {
        result.reason = QStringLiteral("feature_flag_disabled");
        logReadbackEvent(QStringLiteral("LIVEGAME_PHASE2_FEED_READBACK_SKIPPED"),
                         false,
                         result.reason,
                         result.consumer,
                         0,
                         0);
        return result;
    }

    if (m_model == nullptr)
    {
        result.reason = QStringLiteral("model_unavailable");
        logReadbackEvent(QStringLiteral("LIVEGAME_PHASE2_FEED_READBACK_SKIPPED"),
                         true,
                         result.reason,
                         result.consumer,
                         0,
                         0);
        return result;
    }

    result.currentFeedSize = m_model->size();
    logReadbackEvent(QStringLiteral("LIVEGAME_PHASE2_FEED_READBACK_REQUESTED"),
                     true,
                     QStringLiteral("snapshot_requested"),
                     result.consumer,
                     result.currentFeedSize,
                     0);

    const QVector<TranslationFeedEntry> sourceEntries = limit > 0
        ? m_model->recentEntries(limit)
        : m_model->entries();
    result.entries.reserve(sourceEntries.size());
    int joinedCorrectionCount = 0;
    int exposedReviewStateCount = 0;
    for (const TranslationFeedEntry &entry : sourceEntries)
    {
        TranslationFeedSnapshotEntry snapshotEntry = snapshotEntryFrom(entry);
        if (correctionsEnabled && m_correctionModel != nullptr)
        {
            const CorrectionMatch match = bestCorrectionFor(entry, m_correctionModel);
            if (match.valid)
            {
                snapshotEntry.correctionId = match.correction.correctionId;
                snapshotEntry.correctionStatus = TranslationCorrectionModel::statusName(match.correction.status);
                snapshotEntry.correctionPending = snapshotEntry.correctionPending
                    || match.correction.status == TranslationCorrectionStatus::Draft;
                snapshotEntry.hasAcceptedCorrection = match.correction.status == TranslationCorrectionStatus::Accepted;
                snapshotEntry.correctedTranslatedText = match.correction.correctedTranslatedText;
                snapshotEntry.correctedTextLength = match.correction.correctedTranslatedText.size();
                snapshotEntry.correctedTextHash = match.correction.normalizedCorrectedTranslationHash;
                ++joinedCorrectionCount;
                logCorrectionReadbackEvent(QStringLiteral("LIVEGAME_PHASE3_CORRECTION_READBACK_JOINED"),
                                           true,
                                           QStringLiteral("matched_correction"),
                                           snapshotEntry,
                                           joinedCorrectionCount,
                                           sourceEntries.size());
                logCorrectionReadbackEvent(QStringLiteral("LIVEGAME_PHASE3_CORRECTION_STATE_EXPOSED"),
                                           true,
                                           QStringLiteral("snapshot_entry_state_exposed"),
                                           snapshotEntry,
                                           joinedCorrectionCount,
                                           sourceEntries.size());
            }

            TranslationCorrectionReviewModel reviewModel(m_correctionModel, m_correctionHistoryModel);
            const TranslationCorrectionReviewState reviewState =
                reviewModel.reviewStateForFeedEntry(entry, true);
            if (reviewState.hasCorrection)
            {
                snapshotEntry.correctionReviewState = reviewState.reviewStateLabel;
                snapshotEntry.correctionHistoryEventCount = reviewState.eventCount;
                snapshotEntry.correctionLatestEventType = reviewState.latestEventType;
                snapshotEntry.correctionLatestEventAtMs = reviewState.latestEventAtMs;
                snapshotEntry.correctionHasSupersededHistory = reviewState.hasSupersededHistory;
                snapshotEntry.correctionMemoryCandidateEligible = reviewState.isMemoryCandidateEligible;
                snapshotEntry.correctionMemoryCandidateBlockedReason = reviewState.memoryCandidateBlockedReason;
                ++exposedReviewStateCount;
            }
        }
        result.entries.append(snapshotEntry);
    }

    if (!correctionsEnabled)
    {
        logCorrectionReadbackEvent(QStringLiteral("LIVEGAME_PHASE3_CORRECTION_READBACK_SKIPPED"),
                                   false,
                                   QStringLiteral("feature_flag_disabled"),
                                   TranslationFeedSnapshotEntry{},
                                   0,
                                   sourceEntries.size());
    }
    else if (m_correctionModel == nullptr)
    {
        logCorrectionReadbackEvent(QStringLiteral("LIVEGAME_PHASE3_CORRECTION_READBACK_SKIPPED"),
                                   true,
                                   QStringLiteral("correction_model_unavailable"),
                                   TranslationFeedSnapshotEntry{},
                                   0,
                                   sourceEntries.size());
    }
    logCorrectionReadbackEvent(QStringLiteral("LIVEGAME_PHASE3_CORRECTION_READBACK_SUMMARY"),
                               correctionsEnabled && m_correctionModel != nullptr,
                               correctionsEnabled && m_correctionModel != nullptr
                                   ? QStringLiteral("correction_readback_complete")
                                   : QStringLiteral("correction_readback_skipped"),
                               TranslationFeedSnapshotEntry{},
                               joinedCorrectionCount,
                               sourceEntries.size());
    logCorrectionReviewSummary(correctionsEnabled && m_correctionModel != nullptr,
                               correctionsEnabled && m_correctionModel != nullptr
                                   ? QStringLiteral("review_readback_complete")
                                   : QStringLiteral("review_readback_skipped"),
                               exposedReviewStateCount,
                               sourceEntries.size());

    result.published = true;
    result.reason = QStringLiteral("snapshot_published");
    logReadbackEvent(QStringLiteral("LIVEGAME_PHASE2_FEED_SNAPSHOT_PUBLISHED"),
                     true,
                     result.reason,
                     result.consumer,
                     result.currentFeedSize,
                     result.entries.size());
    return result;
}

TranslationFeedSnapshotEntry TranslationFeedReadModel::snapshotEntryFrom(const TranslationFeedEntry &entry)
{
    TranslationFeedSnapshotEntry snapshot;
    snapshot.feedEntryId = entry.feedEntryId;
    snapshot.subtitleUnitId = entry.subtitleUnitId;
    snapshot.revisionId = entry.revisionId;
    snapshot.logicalRequestId = entry.logicalRequestId;
    snapshot.sourceText = entry.sourceText;
    snapshot.translatedText = entry.translatedText;
    snapshot.targetLanguage = entry.targetLanguage;
    snapshot.timestampMs = entry.timestampMs;
    snapshot.sequence = entry.sequence;
    snapshot.sourceRevision = entry.sourceRevision;
    snapshot.finalPresentation = entry.finalPresentation;
    snapshot.gameId = entry.gameId;
    snapshot.speakerId = entry.speakerId;
    snapshot.profileId = entry.profileId;
    snapshot.profileKey = entry.profileKey;
    snapshot.profileName = entry.profileName;
    snapshot.pinned = entry.pinned;
    snapshot.correctionPending = entry.correctionPending;
    return snapshot;
}
