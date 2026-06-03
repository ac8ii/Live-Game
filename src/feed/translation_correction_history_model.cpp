#include "feed/translation_correction_history_model.h"

#include "core/logging.h"
#include "core/pipeline_diagnostics.h"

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
}

TranslationCorrectionHistoryModel::TranslationCorrectionHistoryModel(QObject *parent)
    : QObject(parent)
{
}

TranslationCorrectionHistoryModel::AppendResult TranslationCorrectionHistoryModel::appendEvent(
    TranslationCorrectionHistoryEvent event,
    const bool flagEnabled)
{
    AppendResult result;
    normalizeEvent(&event);

    if (!flagEnabled)
    {
        result.rejected = true;
        result.reason = QStringLiteral("feature_flag_disabled");
        emitDiagnostic(QStringLiteral("LIVEGAME_PHASE3_CORRECTION_HISTORY_EVENT_REJECTED"),
                       event,
                       result,
                       flagEnabled,
                       result.reason);
        return result;
    }

    if (event.eventType.trimmed().isEmpty())
    {
        result.rejected = true;
        result.reason = QStringLiteral("missing_event_type");
        emitDiagnostic(QStringLiteral("LIVEGAME_PHASE3_CORRECTION_HISTORY_EVENT_REJECTED"),
                       event,
                       result,
                       flagEnabled,
                       result.reason);
        return result;
    }

    if (event.correctionId.trimmed().isEmpty()
        && event.feedEntryId.trimmed().isEmpty()
        && event.subtitleUnitId.trimmed().isEmpty()
        && event.logicalRequestId.trimmed().isEmpty())
    {
        result.rejected = true;
        result.reason = QStringLiteral("missing_correction_identity");
        emitDiagnostic(QStringLiteral("LIVEGAME_PHASE3_CORRECTION_HISTORY_EVENT_REJECTED"),
                       event,
                       result,
                       flagEnabled,
                       result.reason);
        return result;
    }

    event.eventId = makeEventId(event);
    m_events.append(event);

    result.accepted = true;
    result.index = m_events.size() - 1;
    result.eventId = event.eventId;
    result.reason = QStringLiteral("event_appended");
    emitDiagnostic(QStringLiteral("LIVEGAME_PHASE3_CORRECTION_HISTORY_EVENT_APPENDED"),
                   event,
                   result,
                   flagEnabled,
                   result.reason);
    return result;
}

QVector<TranslationCorrectionHistoryEvent> TranslationCorrectionHistoryModel::events() const
{
    return m_events;
}

QVector<TranslationCorrectionHistoryEvent> TranslationCorrectionHistoryModel::eventsForCorrection(const QString &correctionId) const
{
    QVector<TranslationCorrectionHistoryEvent> matches;
    for (const TranslationCorrectionHistoryEvent &event : m_events)
    {
        if (sameId(event.correctionId, correctionId))
        {
            matches.append(event);
        }
    }
    return matches;
}

QVector<TranslationCorrectionHistoryEvent> TranslationCorrectionHistoryModel::eventsForFeedEntry(const QString &feedEntryId) const
{
    QVector<TranslationCorrectionHistoryEvent> matches;
    for (const TranslationCorrectionHistoryEvent &event : m_events)
    {
        if (sameId(event.feedEntryId, feedEntryId))
        {
            matches.append(event);
        }
    }
    return matches;
}

TranslationCorrectionHistoryEvent TranslationCorrectionHistoryModel::latestEventForCorrection(const QString &correctionId) const
{
    TranslationCorrectionHistoryEvent latest;
    bool found = false;
    for (const TranslationCorrectionHistoryEvent &event : m_events)
    {
        if (!sameId(event.correctionId, correctionId))
        {
            continue;
        }
        if (!found || event.createdAtMs > latest.createdAtMs)
        {
            latest = event;
            found = true;
        }
    }
    return latest;
}

int TranslationCorrectionHistoryModel::size() const
{
    return m_events.size();
}

bool TranslationCorrectionHistoryModel::isEmpty() const
{
    return m_events.isEmpty();
}

void TranslationCorrectionHistoryModel::clear()
{
    m_events.clear();
    PipelineDiagnostics::logEvent(QStringLiteral("LIVEGAME_PHASE3_CORRECTION_HISTORY_SUMMARY"),
                                  {
                                      {QStringLiteral("reason"), QStringLiteral("clear_history")},
                                      {QStringLiteral("eventCount"), m_events.size()},
                                      {QStringLiteral("fullTextLogged"), false}
                                  });
    logInfo(QStringLiteral("TranslationCorrection"),
            QStringLiteral("LIVEGAME_PHASE3_CORRECTION_HISTORY_SUMMARY reason=clear_history eventCount=0 fullTextLogged=false"));
}

void TranslationCorrectionHistoryModel::normalizeEvent(TranslationCorrectionHistoryEvent *event) const
{
    if (event == nullptr)
    {
        return;
    }
    event->eventId = event->eventId.trimmed();
    event->correctionId = event->correctionId.trimmed();
    event->feedEntryId = event->feedEntryId.trimmed();
    event->subtitleUnitId = event->subtitleUnitId.trimmed();
    event->revisionId = event->revisionId.trimmed();
    event->progressiveUtteranceId = event->progressiveUtteranceId.trimmed();
    event->logicalRequestId = event->logicalRequestId.trimmed();
    event->eventType = event->eventType.trimmed().toCaseFolded();
    event->previousStatus = event->previousStatus.trimmed().toCaseFolded();
    event->newStatus = event->newStatus.trimmed().toCaseFolded();
    event->previousCorrectedHash = event->previousCorrectedHash.trimmed();
    event->newCorrectedHash = event->newCorrectedHash.trimmed();
    event->gameId = event->gameId.trimmed();
    event->speakerId = event->speakerId.trimmed();
    event->sourceLanguage = event->sourceLanguage.trimmed();
    event->targetLanguage = event->targetLanguage.trimmed();
    event->note = event->note.trimmed();
    if (event->createdAtMs <= 0)
    {
        event->createdAtMs = QDateTime::currentMSecsSinceEpoch();
    }
}

QString TranslationCorrectionHistoryModel::makeEventId(const TranslationCorrectionHistoryEvent &event) const
{
    if (!event.eventId.trimmed().isEmpty())
    {
        return event.eventId.trimmed();
    }
    const QString identity = !event.correctionId.trimmed().isEmpty()
        ? event.correctionId.trimmed()
        : !event.feedEntryId.trimmed().isEmpty()
            ? event.feedEntryId.trimmed()
            : !event.subtitleUnitId.trimmed().isEmpty()
                ? event.subtitleUnitId.trimmed()
                : event.logicalRequestId.trimmed();
    const QString seed = QStringLiteral("%1|%2|%3|%4|%5|%6")
        .arg(identity.toCaseFolded(),
             event.eventType,
             event.previousStatus,
             event.newStatus,
             event.newCorrectedHash,
             QString::number(event.createdAtMs));
    return QStringLiteral("correction-history:%1:%2")
        .arg(event.eventType, sha256Hex(seed).left(16));
}

void TranslationCorrectionHistoryModel::emitDiagnostic(const QString &eventName,
                                                       const TranslationCorrectionHistoryEvent &event,
                                                       const AppendResult &result,
                                                       const bool flagEnabled,
                                                       const QString &reason) const
{
    QJsonObject fields;
    fields.insert(QStringLiteral("eventId"), event.eventId);
    fields.insert(QStringLiteral("eventType"), event.eventType);
    fields.insert(QStringLiteral("correctionId"), event.correctionId);
    fields.insert(QStringLiteral("feedEntryId"), event.feedEntryId);
    fields.insert(QStringLiteral("subtitleUnitId"), event.subtitleUnitId);
    fields.insert(QStringLiteral("logicalRequestId"), event.logicalRequestId);
    fields.insert(QStringLiteral("previousStatus"), event.previousStatus);
    fields.insert(QStringLiteral("newStatus"), event.newStatus);
    fields.insert(QStringLiteral("eventCount"), m_events.size());
    fields.insert(QStringLiteral("success"), result.accepted);
    fields.insert(QStringLiteral("reason"), reason);
    fields.insert(QStringLiteral("flagEnabled"), flagEnabled);
    fields.insert(QStringLiteral("fullTextLogged"), false);
    PipelineDiagnostics::logEvent(eventName, fields);
    logInfo(QStringLiteral("TranslationCorrection"),
            QStringLiteral("%1 eventId=%2 eventType=%3 correctionId=%4 feedEntryId=%5 subtitleUnitId=%6 logicalRequestId=%7 previousStatus=%8 newStatus=%9 eventCount=%10 success=%11 reason=%12 flagEnabled=%13 fullTextLogged=false")
                .arg(eventName,
                     event.eventId.isEmpty() ? QStringLiteral("-") : event.eventId,
                     event.eventType.isEmpty() ? QStringLiteral("-") : event.eventType,
                     event.correctionId.isEmpty() ? QStringLiteral("-") : event.correctionId,
                     event.feedEntryId.isEmpty() ? QStringLiteral("-") : event.feedEntryId,
                     event.subtitleUnitId.isEmpty() ? QStringLiteral("-") : event.subtitleUnitId,
                     event.logicalRequestId.isEmpty() ? QStringLiteral("-") : event.logicalRequestId,
                     event.previousStatus.isEmpty() ? QStringLiteral("-") : event.previousStatus,
                     event.newStatus.isEmpty() ? QStringLiteral("-") : event.newStatus,
                     QString::number(m_events.size()),
                     result.accepted ? QStringLiteral("true") : QStringLiteral("false"),
                     reason,
                     flagEnabled ? QStringLiteral("true") : QStringLiteral("false")));
}
