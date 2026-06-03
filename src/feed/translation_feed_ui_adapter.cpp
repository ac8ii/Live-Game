#include "feed/translation_feed_ui_adapter.h"

#include "core/logging.h"
#include "core/pipeline_diagnostics.h"

#include <QDateTime>
#include <QJsonObject>
#include <QSet>

namespace
{
void logUiAdapterEvent(const QString &eventName,
                       const bool enabled,
                       const QString &reason,
                       const int entryCount,
                       const int renderedRows,
                       const QString &consumer,
                       const QString &source)
{
    QJsonObject fields;
    fields.insert(QStringLiteral("enabled"), enabled);
    fields.insert(QStringLiteral("reason"), reason);
    fields.insert(QStringLiteral("entryCount"), entryCount);
    fields.insert(QStringLiteral("renderedRows"), renderedRows);
    fields.insert(QStringLiteral("consumer"), consumer.trimmed().isEmpty() ? QStringLiteral("MainWindow") : consumer.trimmed());
    fields.insert(QStringLiteral("source"), source.trimmed().isEmpty() ? QStringLiteral("backend_snapshot") : source.trimmed());
    fields.insert(QStringLiteral("fullTextLogged"), false);
    PipelineDiagnostics::logEvent(eventName, fields);
    logInfo(QStringLiteral("TranslationFeed"),
            QStringLiteral("%1 enabled=%2 reason=%3 entryCount=%4 renderedRows=%5 consumer=%6 source=%7 fullTextLogged=false")
                .arg(eventName,
                     enabled ? QStringLiteral("true") : QStringLiteral("false"),
                     reason,
                     QString::number(entryCount),
                     QString::number(renderedRows),
                     consumer.trimmed().isEmpty() ? QStringLiteral("MainWindow") : consumer.trimmed(),
                     source.trimmed().isEmpty() ? QStringLiteral("backend_snapshot") : source.trimmed()));
}

QString rowIdentityFor(const TranslationFeedSnapshotEntry &entry)
{
    if (!entry.feedEntryId.trimmed().isEmpty())
    {
        return QStringLiteral("feed:%1").arg(entry.feedEntryId.trimmed().toCaseFolded());
    }
    if (!entry.subtitleUnitId.trimmed().isEmpty())
    {
        return QStringLiteral("unit:%1").arg(entry.subtitleUnitId.trimmed().toCaseFolded());
    }
    if (!entry.logicalRequestId.trimmed().isEmpty())
    {
        return QStringLiteral("logical:%1:%2")
            .arg(entry.logicalRequestId.trimmed().toCaseFolded(), QString::number(entry.sequence));
    }
    return QStringLiteral("text:%1:%2")
        .arg(entry.revisionId.trimmed().toCaseFolded(), QString::number(entry.sequence));
}

QString timestampText(const qint64 timestampMs)
{
    if (timestampMs <= 0)
    {
        return {};
    }
    return QDateTime::fromMSecsSinceEpoch(timestampMs).toString(QStringLiteral("HH:mm:ss"));
}
}

TranslationFeedUiAdapterResult TranslationFeedUiAdapter::buildRows(const TranslationFeedReadbackResult &snapshot,
                                                                   const bool enabled,
                                                                   const QString &consumer) const
{
    TranslationFeedUiAdapterResult result;
    result.enabled = enabled;
    result.consumer = consumer.trimmed().isEmpty() ? QStringLiteral("MainWindow") : consumer.trimmed();
    result.entryCount = snapshot.entries.size();

    if (!enabled)
    {
        result.reason = QStringLiteral("feature_flag_disabled");
        result.source = QStringLiteral("legacy_ui_history");
        logUiAdapterEvent(QStringLiteral("LIVEGAME_PHASE2_FEED_UI_RENDER_SKIPPED"),
                          false,
                          result.reason,
                          result.entryCount,
                          0,
                          result.consumer,
                          result.source);
        return result;
    }

    if (!snapshot.published)
    {
        result.reason = snapshot.reason.trimmed().isEmpty() ? QStringLiteral("snapshot_not_published") : snapshot.reason.trimmed();
        logUiAdapterEvent(QStringLiteral("LIVEGAME_PHASE2_FEED_UI_RENDER_SKIPPED"),
                          true,
                          result.reason,
                          result.entryCount,
                          0,
                          result.consumer,
                          result.source);
        return result;
    }

    QSet<QString> seen;
    result.rows.reserve(snapshot.entries.size());
    for (const TranslationFeedSnapshotEntry &entry : snapshot.entries)
    {
        if (entry.translatedText.trimmed().isEmpty())
        {
            continue;
        }
        const QString identity = rowIdentityFor(entry);
        if (seen.contains(identity))
        {
            continue;
        }
        seen.insert(identity);

        TranslationFeedUiRow row;
        row.feedEntryId = entry.feedEntryId;
        row.translation = entry.translatedText;
        row.source = entry.sourceText;
        row.logicalRequestId = entry.logicalRequestId;
        row.subtitleUnitId = entry.subtitleUnitId;
        row.sequence = entry.sequence;
        row.finalPresentation = entry.finalPresentation;
        row.timestamp = timestampText(entry.timestampMs);
        row.contextTitle = entry.gameId;
        row.profileId = entry.profileId;
        row.profileKey = entry.profileKey;
        row.profileName = entry.profileName;
        row.correctionId = entry.correctionId;
        row.correctionStatus = entry.correctionStatus;
        row.correctionPending = entry.correctionPending;
        row.hasAcceptedCorrection = entry.hasAcceptedCorrection;
        row.correctionReviewState = entry.correctionReviewState;
        row.correctionHistoryEventCount = entry.correctionHistoryEventCount;
        row.correctionLatestEventType = entry.correctionLatestEventType;
        row.correctionLatestEventAtMs = entry.correctionLatestEventAtMs;
        row.correctionHasSupersededHistory = entry.correctionHasSupersededHistory;
        row.correctionMemoryCandidateEligible = entry.correctionMemoryCandidateEligible;
        row.correctionMemoryCandidateBlockedReason = entry.correctionMemoryCandidateBlockedReason;
        result.rows.append(row);
    }

    result.rendered = true;
    result.renderedRows = result.rows.size();
    result.reason = QStringLiteral("backend_snapshot_rows_ready");
    logUiAdapterEvent(QStringLiteral("LIVEGAME_PHASE2_FEED_UI_SNAPSHOT_CONSUMED"),
                      true,
                      result.reason,
                      result.entryCount,
                      result.renderedRows,
                      result.consumer,
                      result.source);
    logUiAdapterEvent(QStringLiteral("LIVEGAME_PHASE2_FEED_UI_RENDERED"),
                      true,
                      result.reason,
                      result.entryCount,
                      result.renderedRows,
                      result.consumer,
                      result.source);
    return result;
}
