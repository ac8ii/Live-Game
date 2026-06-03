#include "feed/translation_correction_conflict_model.h"

#include "core/logging.h"
#include "core/pipeline_diagnostics.h"

#include <QCryptographicHash>
#include <QJsonObject>
#include <QMap>
#include <QSet>

#include <algorithm>

namespace
{
QString sha256Hex(const QString &value)
{
    return QString::fromLatin1(QCryptographicHash::hash(value.toUtf8(), QCryptographicHash::Sha256).toHex());
}

QString normalizedIdFor(const TranslationCorrectionReviewQueueItem &item)
{
    if (!item.correctionId.trimmed().isEmpty())
    {
        return item.correctionId.trimmed();
    }
    if (!item.feedEntryId.trimmed().isEmpty())
    {
        return item.feedEntryId.trimmed();
    }
    if (!item.subtitleUnitId.trimmed().isEmpty())
    {
        return item.subtitleUnitId.trimmed();
    }
    if (!item.logicalRequestId.trimmed().isEmpty())
    {
        return item.logicalRequestId.trimmed();
    }
    return item.reviewItemId.trimmed();
}

bool isAcceptedCurrent(const TranslationCorrectionReviewQueueItem &item)
{
    return !item.rejected
        && !item.archived
        && item.reviewStateLabel == QStringLiteral("accepted_current");
}

bool isDeletedOrRedacted(const TranslationCorrectionReviewQueueItem &item)
{
    return item.reviewStateLabel == QStringLiteral("deleted_current")
        || item.reviewStateLabel == QStringLiteral("redacted_current")
        || item.latestEventType == QStringLiteral("deleted")
        || item.latestEventType == QStringLiteral("redacted")
        || item.memoryCandidateBlockedReason == QStringLiteral("user_deleted_correction")
        || item.memoryCandidateBlockedReason == QStringLiteral("user_redacted_correction")
        || item.reviewDecision == QStringLiteral("deleted")
        || item.reviewDecision == QStringLiteral("redacted");
}

QString groupGameKey(const QString &gameId)
{
    return gameId.trimmed().toCaseFolded();
}

QString makeConflictId(const QString &conflictType,
                       const QString &primaryCorrectionId,
                       QStringList relatedCorrectionIds,
                       const QString &sourceHash,
                       const QString &correctedHash)
{
    relatedCorrectionIds.sort(Qt::CaseInsensitive);
    const QString seed = QStringLiteral("%1|%2|%3|%4|%5")
        .arg(conflictType,
             primaryCorrectionId,
             relatedCorrectionIds.join(QLatin1Char(',')),
             sourceHash,
             correctedHash);
    return QStringLiteral("correction-conflict:%1:%2")
        .arg(conflictType, sha256Hex(seed).left(16));
}

QStringList relatedIdsFor(const QVector<const TranslationCorrectionReviewQueueItem *> &items)
{
    QStringList ids;
    for (const TranslationCorrectionReviewQueueItem *item : items)
    {
        if (item == nullptr)
        {
            continue;
        }
        const QString id = normalizedIdFor(*item);
        if (!id.isEmpty() && !ids.contains(id, Qt::CaseInsensitive))
        {
            ids.append(id);
        }
    }
    ids.sort(Qt::CaseInsensitive);
    return ids;
}

TranslationCorrectionConflict makeConflict(
    const QString &conflictType,
    const QVector<const TranslationCorrectionReviewQueueItem *> &items,
    const QString &reason,
    const bool blocksMemoryCandidate,
    const bool severe)
{
    TranslationCorrectionConflict conflict;
    if (items.isEmpty() || items.constFirst() == nullptr)
    {
        return conflict;
    }

    const TranslationCorrectionReviewQueueItem *primary = items.constFirst();
    conflict.conflictType = conflictType;
    conflict.primaryCorrectionId = normalizedIdFor(*primary);
    conflict.relatedCorrectionIds = relatedIdsFor(items);
    conflict.feedEntryId = primary->feedEntryId;
    conflict.subtitleUnitId = primary->subtitleUnitId;
    conflict.logicalRequestId = primary->logicalRequestId;
    conflict.gameId = primary->gameId;
    conflict.speakerId = primary->speakerId;
    conflict.sourceHash = primary->sourceHash;
    conflict.originalTranslationHash = primary->originalTranslationHash;
    conflict.correctedTranslationHash = primary->correctedTranslationHash;
    conflict.reason = reason;
    conflict.blocksMemoryCandidate = blocksMemoryCandidate;
    conflict.severe = severe;
    conflict.conflictId = makeConflictId(conflict.conflictType,
                                         conflict.primaryCorrectionId,
                                         conflict.relatedCorrectionIds,
                                         conflict.sourceHash,
                                         conflict.correctedTranslationHash);
    return conflict;
}

bool groupHasDifferentCorrectedHashes(const QVector<const TranslationCorrectionReviewQueueItem *> &items)
{
    QSet<QString> hashes;
    for (const TranslationCorrectionReviewQueueItem *item : items)
    {
        if (item == nullptr || item->correctedTranslationHash.trimmed().isEmpty())
        {
            continue;
        }
        hashes.insert(item->correctedTranslationHash.trimmed());
    }
    return hashes.size() > 1;
}

bool groupHasDifferentSourceHashes(const QVector<const TranslationCorrectionReviewQueueItem *> &items)
{
    QSet<QString> hashes;
    for (const TranslationCorrectionReviewQueueItem *item : items)
    {
        if (item == nullptr || item->sourceHash.trimmed().isEmpty())
        {
            continue;
        }
        hashes.insert(item->sourceHash.trimmed());
    }
    return hashes.size() > 1;
}

bool sameGameOrSpeakerRisk(const QVector<const TranslationCorrectionReviewQueueItem *> &items)
{
    QString gameId;
    QString speakerId;
    bool gameSet = false;
    bool speakerSet = false;
    for (const TranslationCorrectionReviewQueueItem *item : items)
    {
        if (item == nullptr)
        {
            continue;
        }
        if (!item->gameId.trimmed().isEmpty())
        {
            if (gameSet && gameId != item->gameId.trimmed().toCaseFolded())
            {
                return false;
            }
            gameSet = true;
            gameId = item->gameId.trimmed().toCaseFolded();
        }
        if (!item->speakerId.trimmed().isEmpty())
        {
            if (speakerSet && speakerId != item->speakerId.trimmed().toCaseFolded())
            {
                return false;
            }
            speakerSet = true;
            speakerId = item->speakerId.trimmed().toCaseFolded();
        }
    }
    return gameSet || speakerSet;
}

void addConflict(TranslationCorrectionConflictSnapshot *snapshot,
                 const TranslationCorrectionConflict &conflict)
{
    if (snapshot == nullptr || conflict.conflictType.trimmed().isEmpty())
    {
        return;
    }
    snapshot->conflicts.append(conflict);
    snapshot->conflictCount = snapshot->conflicts.size();
    if (conflict.severe)
    {
        ++snapshot->severeCount;
    }
    if (conflict.blocksMemoryCandidate)
    {
        ++snapshot->memoryBlockingCount;
    }
}

void logConflictEvent(const QString &eventName,
                      const TranslationCorrectionConflictSnapshot &snapshot,
                      const TranslationCorrectionConflict *conflict,
                      const QString &reason)
{
    QJsonObject fields;
    fields.insert(QStringLiteral("enabled"), snapshot.enabled);
    fields.insert(QStringLiteral("reason"), reason);
    fields.insert(QStringLiteral("conflictCount"), snapshot.conflictCount);
    fields.insert(QStringLiteral("severeCount"), snapshot.severeCount);
    fields.insert(QStringLiteral("memoryBlockingCount"), snapshot.memoryBlockingCount);
    fields.insert(QStringLiteral("fullTextLogged"), false);
    if (conflict != nullptr)
    {
        fields.insert(QStringLiteral("conflictId"), conflict->conflictId);
        fields.insert(QStringLiteral("conflictType"), conflict->conflictType);
        fields.insert(QStringLiteral("primaryCorrectionId"), conflict->primaryCorrectionId);
        fields.insert(QStringLiteral("relatedCorrectionCount"), conflict->relatedCorrectionIds.size());
        fields.insert(QStringLiteral("feedEntryId"), conflict->feedEntryId);
        fields.insert(QStringLiteral("logicalRequestId"), conflict->logicalRequestId);
        fields.insert(QStringLiteral("gameId"), conflict->gameId);
        fields.insert(QStringLiteral("severe"), conflict->severe);
        fields.insert(QStringLiteral("blocksMemoryCandidate"), conflict->blocksMemoryCandidate);
    }
    PipelineDiagnostics::logEvent(eventName, fields);

    QString message = QStringLiteral("%1 enabled=%2 reason=%3 conflictCount=%4 severeCount=%5 memoryBlockingCount=%6 fullTextLogged=false")
        .arg(eventName,
             snapshot.enabled ? QStringLiteral("true") : QStringLiteral("false"),
             reason,
             QString::number(snapshot.conflictCount),
             QString::number(snapshot.severeCount),
             QString::number(snapshot.memoryBlockingCount));
    if (conflict != nullptr)
    {
        message += QStringLiteral(" conflictId=%1 conflictType=%2 primaryCorrectionId=%3 relatedCorrectionCount=%4 feedEntryId=%5 logicalRequestId=%6 gameId=%7 severe=%8 blocksMemoryCandidate=%9")
            .arg(conflict->conflictId.isEmpty() ? QStringLiteral("-") : conflict->conflictId,
                 conflict->conflictType.isEmpty() ? QStringLiteral("-") : conflict->conflictType,
                 conflict->primaryCorrectionId.isEmpty() ? QStringLiteral("-") : conflict->primaryCorrectionId,
                 QString::number(conflict->relatedCorrectionIds.size()),
                 conflict->feedEntryId.isEmpty() ? QStringLiteral("-") : conflict->feedEntryId,
                 conflict->logicalRequestId.isEmpty() ? QStringLiteral("-") : conflict->logicalRequestId,
                 conflict->gameId.isEmpty() ? QStringLiteral("-") : conflict->gameId,
                 conflict->severe ? QStringLiteral("true") : QStringLiteral("false"),
                 conflict->blocksMemoryCandidate ? QStringLiteral("true") : QStringLiteral("false"));
    }
    logInfo(QStringLiteral("TranslationCorrectionConflict"), message);
}
}

TranslationCorrectionConflictSnapshot TranslationCorrectionConflictModel::detectConflicts(
    const TranslationCorrectionReviewQueueSnapshot &queue,
    const bool enabled) const
{
    TranslationCorrectionConflictSnapshot snapshot;
    snapshot.enabled = enabled;
    if (!enabled)
    {
        snapshot.reason = QStringLiteral("feature_flag_disabled");
        logConflictEvent(QStringLiteral("LIVEGAME_PHASE3_CORRECTION_CONFLICT_SCAN_SKIPPED"),
                         snapshot,
                         nullptr,
                         snapshot.reason);
        return snapshot;
    }

    snapshot.reason = QStringLiteral("conflict_scan_completed");

    QMap<QString, QVector<const TranslationCorrectionReviewQueueItem *>> bySource;
    QMap<QString, QVector<const TranslationCorrectionReviewQueueItem *>> byFeedEntry;
    QMap<QString, QVector<const TranslationCorrectionReviewQueueItem *>> byLogicalRequest;
    QMap<QString, QVector<const TranslationCorrectionReviewQueueItem *>> byCorrectedHash;

    for (const TranslationCorrectionReviewQueueItem &item : queue.items)
    {
        if (item.sourceHash.trimmed().isEmpty()
            && item.feedEntryId.trimmed().isEmpty()
            && item.logicalRequestId.trimmed().isEmpty()
            && item.correctedTranslationHash.trimmed().isEmpty())
        {
            continue;
        }

        if (isAcceptedCurrent(item) && item.hasSupersededHistory && item.memoryCandidateEligible)
        {
            TranslationCorrectionConflict conflict =
                makeConflict(QStringLiteral("superseded_memory_candidate"),
                             {&item},
                             QStringLiteral("superseded_history_requires_review_before_memory"),
                             true,
                             true);
            addConflict(&snapshot, conflict);
            logConflictEvent(QStringLiteral("LIVEGAME_PHASE3_CORRECTION_CONFLICT_DETECTED"),
                             snapshot,
                             &snapshot.conflicts.last(),
                             conflict.reason);
        }
        if (item.memoryCandidateBlockedReason == QStringLiteral("missing_game_scope"))
        {
            TranslationCorrectionConflict conflict =
                makeConflict(QStringLiteral("missing_game_scope"),
                             {&item},
                             QStringLiteral("game_scope_required_before_memory_candidate"),
                             true,
                             false);
            addConflict(&snapshot, conflict);
            logConflictEvent(QStringLiteral("LIVEGAME_PHASE3_CORRECTION_CONFLICT_DETECTED"),
                             snapshot,
                             &snapshot.conflicts.last(),
                             conflict.reason);
        }
        if (item.memoryCandidateBlockedReason == QStringLiteral("missing_source_identity"))
        {
            TranslationCorrectionConflict conflict =
                makeConflict(QStringLiteral("missing_source_identity"),
                             {&item},
                             QStringLiteral("source_identity_required_before_memory_candidate"),
                             true,
                             false);
            addConflict(&snapshot, conflict);
            logConflictEvent(QStringLiteral("LIVEGAME_PHASE3_CORRECTION_CONFLICT_DETECTED"),
                             snapshot,
                             &snapshot.conflicts.last(),
                             conflict.reason);
        }
        if (item.memoryCandidateBlockedReason == QStringLiteral("user_deleted_correction")
            || item.memoryCandidateBlockedReason == QStringLiteral("user_redacted_correction")
            || item.reviewDecision == QStringLiteral("deleted")
            || item.reviewDecision == QStringLiteral("redacted"))
        {
            TranslationCorrectionConflict conflict =
                makeConflict(QStringLiteral("privacy_state_blocks_memory"),
                             {&item},
                             item.memoryCandidateBlockedReason == QStringLiteral("user_redacted_correction")
                                 || item.reviewDecision == QStringLiteral("redacted")
                                 ? QStringLiteral("redacted_correction_blocks_memory_candidate")
                                 : QStringLiteral("deleted_correction_blocks_memory_candidate"),
                             true,
                             false);
            addConflict(&snapshot, conflict);
            logConflictEvent(QStringLiteral("LIVEGAME_PHASE3_CORRECTION_CONFLICT_DETECTED"),
                             snapshot,
                             &snapshot.conflicts.last(),
                             conflict.reason);
        }
        if (item.hasReviewDecision
            && item.reviewDecisionBlocksMemoryCandidate
            && (item.reviewDecision == QStringLiteral("blocked")
                || item.reviewDecision == QStringLiteral("memory_rejected")))
        {
            TranslationCorrectionConflict conflict =
                makeConflict(QStringLiteral("review_decision_blocks_memory"),
                             {&item},
                             item.reviewDecision == QStringLiteral("memory_rejected")
                                 ? QStringLiteral("review_decision_rejects_future_memory")
                                 : QStringLiteral("review_decision_blocks_future_memory"),
                             true,
                             false);
            addConflict(&snapshot, conflict);
            logConflictEvent(QStringLiteral("LIVEGAME_PHASE3_CORRECTION_CONFLICT_DETECTED"),
                             snapshot,
                             &snapshot.conflicts.last(),
                             conflict.reason);
        }
        if (item.hasMemoryApproval && item.approvalBlocksMemoryCandidate)
        {
            TranslationCorrectionConflict conflict =
                makeConflict(QStringLiteral("memory_approval_blocks_memory"),
                             {&item},
                             item.approvalState == QStringLiteral("rejected_for_memory")
                                 ? QStringLiteral("memory_approval_rejects_future_memory")
                                 : item.approvalState == QStringLiteral("revoked")
                                     ? QStringLiteral("memory_approval_revoked_future_memory")
                                     : QStringLiteral("memory_approval_blocks_future_memory"),
                             true,
                             false);
            addConflict(&snapshot, conflict);
            logConflictEvent(QStringLiteral("LIVEGAME_PHASE3_CORRECTION_CONFLICT_DETECTED"),
                             snapshot,
                             &snapshot.conflicts.last(),
                             conflict.reason);
        }
        if (!item.hasMemoryApproval
            && item.memoryCandidateBlockedReason == QStringLiteral("missing_memory_approval"))
        {
            TranslationCorrectionConflict conflict =
                makeConflict(QStringLiteral("missing_memory_approval"),
                             {&item},
                             QStringLiteral("explicit_memory_approval_required_before_candidate"),
                             true,
                             false);
            addConflict(&snapshot, conflict);
            logConflictEvent(QStringLiteral("LIVEGAME_PHASE3_CORRECTION_CONFLICT_DETECTED"),
                             snapshot,
                             &snapshot.conflicts.last(),
                             conflict.reason);
        }
        if (item.hasMemoryCandidate
            && (!item.memoryCandidateMetadataOnly
                || item.memoryCandidateState == QStringLiteral("revoked")
                || item.memoryCandidateState == QStringLiteral("invalidated")
                || item.memoryCandidateState == QStringLiteral("blocked")))
        {
            const QString conflictType = !item.memoryCandidateMetadataOnly
                ? QStringLiteral("memory_candidate_not_metadata_only")
                : item.memoryCandidateState == QStringLiteral("revoked")
                    ? QStringLiteral("memory_candidate_revoked")
                    : item.memoryCandidateState == QStringLiteral("invalidated")
                        ? QStringLiteral("memory_candidate_invalidated")
                        : QStringLiteral("memory_candidate_blocked");
            const QString reason = conflictType == QStringLiteral("memory_candidate_revoked")
                ? QStringLiteral("memory_candidate_revoked_blocks_future_ingestion")
                : conflictType == QStringLiteral("memory_candidate_invalidated")
                    ? QStringLiteral("memory_candidate_invalidated_blocks_future_ingestion")
                    : conflictType == QStringLiteral("memory_candidate_blocked")
                        ? QStringLiteral("memory_candidate_blocked_blocks_future_ingestion")
                        : QStringLiteral("memory_candidate_non_metadata_record_blocks_future_ingestion");
            TranslationCorrectionConflict conflict =
                makeConflict(conflictType,
                             {&item},
                             reason,
                             true,
                             false);
            addConflict(&snapshot, conflict);
            logConflictEvent(QStringLiteral("LIVEGAME_PHASE3_CORRECTION_CONFLICT_DETECTED"),
                             snapshot,
                             &snapshot.conflicts.last(),
                             conflict.reason);
        }

        if (isDeletedOrRedacted(item))
        {
            continue;
        }

        if (isAcceptedCurrent(item) && !item.sourceHash.trimmed().isEmpty())
        {
            const QString sourceKey = QStringLiteral("%1|%2|%3")
                .arg(item.sourceHash.trimmed(),
                     item.targetLanguage.trimmed().toCaseFolded(),
                     groupGameKey(item.gameId));
            bySource[sourceKey].append(&item);
        }
        if (!item.feedEntryId.trimmed().isEmpty())
        {
            byFeedEntry[item.feedEntryId.trimmed().toCaseFolded()].append(&item);
        }
        if (!item.logicalRequestId.trimmed().isEmpty())
        {
            byLogicalRequest[item.logicalRequestId.trimmed().toCaseFolded()].append(&item);
        }
        if (!item.correctedTranslationHash.trimmed().isEmpty())
        {
            byCorrectedHash[item.correctedTranslationHash.trimmed()].append(&item);
        }
    }

    for (const QVector<const TranslationCorrectionReviewQueueItem *> &items : bySource)
    {
        if (items.size() > 1 && groupHasDifferentCorrectedHashes(items))
        {
            TranslationCorrectionConflict conflict =
                makeConflict(QStringLiteral("same_source_different_corrections"),
                             items,
                             QStringLiteral("same_source_hash_has_divergent_corrected_hashes"),
                             true,
                             true);
            addConflict(&snapshot, conflict);
            logConflictEvent(QStringLiteral("LIVEGAME_PHASE3_CORRECTION_CONFLICT_DETECTED"),
                             snapshot,
                             &snapshot.conflicts.last(),
                             conflict.reason);
        }
    }

    for (const QVector<const TranslationCorrectionReviewQueueItem *> &items : byFeedEntry)
    {
        if (items.size() > 1 && groupHasDifferentCorrectedHashes(items))
        {
            TranslationCorrectionConflict conflict =
                makeConflict(QStringLiteral("same_feed_entry_divergent_corrections"),
                             items,
                             QStringLiteral("same_feed_entry_has_divergent_corrected_hashes"),
                             true,
                             true);
            addConflict(&snapshot, conflict);
            logConflictEvent(QStringLiteral("LIVEGAME_PHASE3_CORRECTION_CONFLICT_DETECTED"),
                             snapshot,
                             &snapshot.conflicts.last(),
                             conflict.reason);
        }
    }

    for (const QVector<const TranslationCorrectionReviewQueueItem *> &items : byLogicalRequest)
    {
        if (items.size() > 1 && groupHasDifferentCorrectedHashes(items))
        {
            TranslationCorrectionConflict conflict =
                makeConflict(QStringLiteral("same_logical_request_conflict"),
                             items,
                             QStringLiteral("same_logical_request_has_divergent_corrected_hashes"),
                             true,
                             true);
            addConflict(&snapshot, conflict);
            logConflictEvent(QStringLiteral("LIVEGAME_PHASE3_CORRECTION_CONFLICT_DETECTED"),
                             snapshot,
                             &snapshot.conflicts.last(),
                             conflict.reason);
        }
    }

    for (const QVector<const TranslationCorrectionReviewQueueItem *> &items : byCorrectedHash)
    {
        if (items.size() > 1 && groupHasDifferentSourceHashes(items))
        {
            const bool blocksMemory = sameGameOrSpeakerRisk(items);
            TranslationCorrectionConflict conflict =
                makeConflict(QStringLiteral("corrected_hash_cross_source_conflict"),
                             items,
                             QStringLiteral("same_corrected_hash_seen_for_different_source_hashes"),
                             blocksMemory,
                             false);
            addConflict(&snapshot, conflict);
            logConflictEvent(QStringLiteral("LIVEGAME_PHASE3_CORRECTION_CONFLICT_DETECTED"),
                             snapshot,
                             &snapshot.conflicts.last(),
                             conflict.reason);
        }
    }

    std::sort(snapshot.conflicts.begin(),
              snapshot.conflicts.end(),
              [](const TranslationCorrectionConflict &left,
                 const TranslationCorrectionConflict &right) {
                  if (left.severe != right.severe)
                  {
                      return left.severe && !right.severe;
                  }
                  if (left.blocksMemoryCandidate != right.blocksMemoryCandidate)
                  {
                      return left.blocksMemoryCandidate && !right.blocksMemoryCandidate;
                  }
                  if (left.conflictType != right.conflictType)
                  {
                      return left.conflictType < right.conflictType;
                  }
                  return left.conflictId < right.conflictId;
              });
    snapshot.conflictCount = snapshot.conflicts.size();
    snapshot.severeCount = 0;
    snapshot.memoryBlockingCount = 0;
    for (const TranslationCorrectionConflict &conflict : snapshot.conflicts)
    {
        if (conflict.severe)
        {
            ++snapshot.severeCount;
        }
        if (conflict.blocksMemoryCandidate)
        {
            ++snapshot.memoryBlockingCount;
        }
    }

    logConflictEvent(QStringLiteral("LIVEGAME_PHASE3_CORRECTION_CONFLICT_SUMMARY"),
                     snapshot,
                     nullptr,
                     snapshot.reason);
    return snapshot;
}
