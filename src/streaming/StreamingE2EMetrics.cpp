#include "streaming/StreamingE2EMetrics.hpp"

#include <QDateTime>
#include <QJsonArray>
#include <QtGlobal>
#include <algorithm>
#include <cmath>

#include "core/logging.h"

namespace
{
QString pendingItemId()
{
    return QStringLiteral("<pending>");
}

QString normalizedId(QString value, const QString &fallback)
{
    value = value.trimmed();
    return value.isEmpty() ? fallback : value;
}
}

StreamingE2EMetrics &StreamingE2EMetrics::instance()
{
    static StreamingE2EMetrics metrics;
    return metrics;
}

void StreamingE2EMetrics::reset()
{
    QMutexLocker<QMutex> locker(&m_mutex);
    m_activeSessionId.clear();
    m_tracesById.clear();
    m_metrics.clear();
    m_totalUtterances = 0;
    m_completedUtterances = 0;
    m_staleEventsDropped = 0;
    m_duplicateOwnerErrors = 0;
    m_overlayReplaceCount = 0;
    m_previewToFinalReplaceCount = 0;
    m_failedSttEvents = 0;
    m_failedTranslationEvents = 0;
    m_failedOverlayEvents = 0;
}

void StreamingE2EMetrics::beginSession(const QString &pipelineSessionId)
{
    QMutexLocker<QMutex> locker(&m_mutex);
    m_activeSessionId = pipelineSessionId.trimmed();
}

void StreamingE2EMetrics::recordAudioCaptured(const StreamingAudioFrame &frame)
{
    const qint64 eventMs = frame.firstAudioCaptureMs > 0 ? frame.firstAudioCaptureMs : nowMs();
    const QString traceId = normalizedId(frame.traceId, fallbackTraceId(frame.pipelineSessionId, pendingItemId(), frame.sourceSequence));
    {
        QMutexLocker<QMutex> locker(&m_mutex);
        UtteranceTrace &trace = traceForLocked(traceId);
        applyIdentityLocked(trace,
                            frame.pipelineSessionId,
                            frame.streamingUtteranceId,
                            pendingItemId(),
                            0);
        if (trace.firstAudioCaptureMs <= 0)
        {
            trace.firstAudioCaptureMs = eventMs;
        }
    }
    logStage(QStringLiteral("LIVEGAME_E2E_AUDIO_CAPTURED"),
             frame.pipelineSessionId,
             pendingItemId(),
             0,
             traceId,
             eventMs,
             eventMs);
}

void StreamingE2EMetrics::recordAudioSent(const StreamingAudioFrame &frame)
{
    const qint64 eventMs = frame.firstAudioSentMs > 0 ? frame.firstAudioSentMs : nowMs();
    const QString traceId = normalizedId(frame.traceId, fallbackTraceId(frame.pipelineSessionId, pendingItemId(), frame.sourceSequence));
    {
        QMutexLocker<QMutex> locker(&m_mutex);
        UtteranceTrace &trace = traceForLocked(traceId);
        applyIdentityLocked(trace,
                            frame.pipelineSessionId,
                            frame.streamingUtteranceId,
                            pendingItemId(),
                            0);
        if (trace.firstAudioCaptureMs <= 0)
        {
            trace.firstAudioCaptureMs = frame.firstAudioCaptureMs;
        }
        if (trace.firstAudioSentMs <= 0)
        {
            trace.firstAudioSentMs = eventMs;
        }
    }
    logStage(QStringLiteral("LIVEGAME_E2E_AUDIO_SENT"),
             frame.pipelineSessionId,
             pendingItemId(),
             0,
             traceId,
             frame.firstAudioCaptureMs,
             eventMs);
}

void StreamingE2EMetrics::recordTranscriptEvent(const StreamingTranscriptEvent &event)
{
    const qint64 eventMs = event.eventReceivedMs > 0 ? event.eventReceivedMs : nowMs();
    const QString traceId = normalizedId(event.traceId, fallbackTraceId(event.pipelineSessionId, event.itemId, event.sequence));
    const QString utteranceId = normalizedId(event.streamingUtteranceId, event.itemId);
    {
        QMutexLocker<QMutex> locker(&m_mutex);
        UtteranceTrace &trace = traceForLocked(traceId);
        applyIdentityLocked(trace,
                            event.pipelineSessionId,
                            utteranceId,
                            event.itemId,
                            event.sourceRevision);
        if (trace.firstAudioCaptureMs <= 0)
        {
            trace.firstAudioCaptureMs = event.firstAudioCaptureMs;
        }
        if (trace.firstAudioSentMs <= 0)
        {
            trace.firstAudioSentMs = event.firstAudioSentMs;
        }
        if (event.isDelta && trace.firstTranscriptDeltaMs <= 0)
        {
            trace.firstTranscriptDeltaMs = event.firstTranscriptDeltaMs > 0 ? event.firstTranscriptDeltaMs : eventMs;
            addMetricLocked(QStringLiteral("audioCaptureToFirstTranscriptDeltaMs"),
                            elapsedMs(trace.firstAudioCaptureMs, trace.firstTranscriptDeltaMs));
        }
        if (event.isFinal)
        {
            trace.finalTranscriptMs = event.finalTranscriptMs > 0 ? event.finalTranscriptMs : eventMs;
            addMetricLocked(QStringLiteral("audioCaptureToFinalTranscriptMs"),
                            elapsedMs(trace.firstAudioCaptureMs, trace.finalTranscriptMs));
        }
    }
    logStage(event.isFinal ? QStringLiteral("LIVEGAME_E2E_TRANSCRIPT_FINAL")
                           : QStringLiteral("LIVEGAME_E2E_TRANSCRIPT_DELTA"),
             event.pipelineSessionId,
             event.itemId,
             event.sourceRevision,
             traceId,
             event.firstAudioCaptureMs,
             eventMs);
}

void StreamingE2EMetrics::recordArabicRequest(const StreamingTranscriptEvent &event,
                                              const bool preview,
                                              const qint64 requestMs)
{
    const qint64 eventMs = requestMs > 0 ? requestMs : nowMs();
    const QString traceId = normalizedId(event.traceId, fallbackTraceId(event.pipelineSessionId, event.itemId, event.sequence));
    const QString utteranceId = normalizedId(event.streamingUtteranceId, event.itemId);
    {
        QMutexLocker<QMutex> locker(&m_mutex);
        UtteranceTrace &trace = traceForLocked(traceId);
        applyIdentityLocked(trace,
                            event.pipelineSessionId,
                            utteranceId,
                            event.itemId,
                            event.sourceRevision);
        if (trace.firstAudioCaptureMs <= 0)
        {
            trace.firstAudioCaptureMs = event.firstAudioCaptureMs;
        }
        if (preview && trace.firstArabicPreviewRequestMs <= 0)
        {
            trace.firstArabicPreviewRequestMs = eventMs;
        }
        if (!preview)
        {
            trace.finalArabicRequestMs = eventMs;
        }
    }
    logStage(preview ? QStringLiteral("LIVEGAME_E2E_ARABIC_PREVIEW_REQUEST")
                     : QStringLiteral("LIVEGAME_E2E_ARABIC_FINAL_REQUEST"),
             event.pipelineSessionId,
             event.itemId,
             event.sourceRevision,
             traceId,
             event.firstAudioCaptureMs,
             eventMs);
}

void StreamingE2EMetrics::recordArabicReady(const StreamingArabicTranslationEvent &event)
{
    const qint64 eventMs = event.translationCompletedMs > 0 ? event.translationCompletedMs : nowMs();
    const QString traceId = normalizedId(event.traceId, fallbackTraceId(event.pipelineSessionId, event.sourceItemId, event.sourceRevision));
    {
        QMutexLocker<QMutex> locker(&m_mutex);
        UtteranceTrace &trace = traceForLocked(traceId);
        applyIdentityLocked(trace,
                            event.pipelineSessionId,
                            event.streamingUtteranceId,
                            event.sourceItemId,
                            event.sourceRevision);
        if (trace.firstAudioCaptureMs <= 0)
        {
            trace.firstAudioCaptureMs = event.sourceFirstAudioMs;
        }
        if (trace.firstAudioSentMs <= 0)
        {
            trace.firstAudioSentMs = event.firstAudioSentMs;
        }
        if (trace.firstTranscriptDeltaMs <= 0)
        {
            trace.firstTranscriptDeltaMs = event.firstTranscriptDeltaMs;
        }
        if (trace.finalTranscriptMs <= 0)
        {
            trace.finalTranscriptMs = event.finalTranscriptMs;
        }
        if (event.isPreview && trace.firstArabicPreviewReadyMs <= 0)
        {
            trace.firstArabicPreviewReadyMs = eventMs;
            addMetricLocked(QStringLiteral("audioCaptureToFirstArabicPreviewMs"),
                            elapsedMs(trace.firstAudioCaptureMs, trace.firstArabicPreviewReadyMs));
            addMetricLocked(QStringLiteral("transcriptDeltaToPreviewArabicMs"),
                            elapsedMs(trace.firstTranscriptDeltaMs, trace.firstArabicPreviewReadyMs));
        }
        if (event.isFinal)
        {
            trace.finalArabicReadyMs = eventMs;
            addMetricLocked(QStringLiteral("audioCaptureToFinalArabicMs"),
                            elapsedMs(trace.firstAudioCaptureMs, trace.finalArabicReadyMs));
            addMetricLocked(QStringLiteral("finalTranscriptToFinalArabicMs"),
                            elapsedMs(trace.finalTranscriptMs, trace.finalArabicReadyMs));
        }
    }
    logStage(event.isFinal ? QStringLiteral("LIVEGAME_E2E_ARABIC_FINAL_READY")
                           : QStringLiteral("LIVEGAME_E2E_ARABIC_PREVIEW_READY"),
             event.pipelineSessionId,
             event.sourceItemId,
             event.sourceRevision,
             traceId,
             event.sourceFirstAudioMs,
             eventMs);
}

void StreamingE2EMetrics::recordOverlayPublished(const StreamingOverlayLine &line)
{
    const qint64 eventMs = line.overlayPublishedMs > 0 ? line.overlayPublishedMs : nowMs();
    const QString traceId = normalizedId(line.traceId, fallbackTraceId(line.pipelineSessionKey, line.sourceItemId, line.sourceRevision));
    bool completeNow = false;
    {
        QMutexLocker<QMutex> locker(&m_mutex);
        UtteranceTrace &trace = traceForLocked(traceId);
        applyIdentityLocked(trace,
                            line.pipelineSessionKey,
                            line.streamingUtteranceId,
                            line.sourceItemId,
                            line.sourceRevision);
        if (trace.firstAudioCaptureMs <= 0)
        {
            trace.firstAudioCaptureMs = line.firstAudioMs;
        }
        if (trace.firstAudioSentMs <= 0)
        {
            trace.firstAudioSentMs = line.firstAudioSentMs;
        }
        if (trace.firstTranscriptDeltaMs <= 0)
        {
            trace.firstTranscriptDeltaMs = line.firstTranscriptDeltaMs;
        }
        if (trace.finalTranscriptMs <= 0)
        {
            trace.finalTranscriptMs = line.finalTranscriptMs;
        }
        if (line.isPreview && trace.firstOverlayPublishMs <= 0)
        {
            trace.firstOverlayPublishMs = eventMs;
            addMetricLocked(QStringLiteral("audioCaptureToFirstOverlayPreviewMs"),
                            elapsedMs(trace.firstAudioCaptureMs, trace.firstOverlayPublishMs));
            addMetricLocked(QStringLiteral("arabicReadyToOverlayPublishMs"),
                            elapsedMs(line.translationCompletedMs, trace.firstOverlayPublishMs));
        }
        if (line.isFinal)
        {
            trace.finalOverlayPublishMs = eventMs;
            addMetricLocked(QStringLiteral("audioCaptureToFinalOverlayMs"),
                            elapsedMs(trace.firstAudioCaptureMs, trace.finalOverlayPublishMs));
            addMetricLocked(QStringLiteral("arabicReadyToOverlayPublishMs"),
                            elapsedMs(line.translationCompletedMs, trace.finalOverlayPublishMs));
            if (!trace.completed)
            {
                trace.completed = true;
                ++m_completedUtterances;
                completeNow = true;
            }
        }
    }
    logStage(line.isFinal ? QStringLiteral("LIVEGAME_E2E_OVERLAY_FINAL_PUBLISHED")
                          : QStringLiteral("LIVEGAME_E2E_OVERLAY_PREVIEW_PUBLISHED"),
             line.pipelineSessionKey,
             line.sourceItemId,
             line.sourceRevision,
             traceId,
             line.firstAudioMs,
             eventMs);
    if (completeNow)
    {
        logStage(QStringLiteral("LIVEGAME_E2E_UTTERANCE_COMPLETE"),
                 line.pipelineSessionKey,
                 line.sourceItemId,
                 line.sourceRevision,
                 traceId,
                 line.firstAudioMs,
                 eventMs);
    }
}

void StreamingE2EMetrics::recordStaleEvent(const QString &stage)
{
    Q_UNUSED(stage);
    QMutexLocker<QMutex> locker(&m_mutex);
    ++m_staleEventsDropped;
}

void StreamingE2EMetrics::recordDuplicateOwner(const QString &component, const QStringList &owners)
{
    Q_UNUSED(component);
    Q_UNUSED(owners);
    QMutexLocker<QMutex> locker(&m_mutex);
    ++m_duplicateOwnerErrors;
}

void StreamingE2EMetrics::recordFailedSttEvent()
{
    QMutexLocker<QMutex> locker(&m_mutex);
    ++m_failedSttEvents;
}

void StreamingE2EMetrics::recordFailedTranslationEvent()
{
    QMutexLocker<QMutex> locker(&m_mutex);
    ++m_failedTranslationEvents;
}

void StreamingE2EMetrics::recordFailedOverlayEvent()
{
    QMutexLocker<QMutex> locker(&m_mutex);
    ++m_failedOverlayEvents;
}

void StreamingE2EMetrics::recordOverlayReplace(const bool previewToFinal)
{
    QMutexLocker<QMutex> locker(&m_mutex);
    ++m_overlayReplaceCount;
    if (previewToFinal)
    {
        ++m_previewToFinalReplaceCount;
    }
}

QJsonObject StreamingE2EMetrics::snapshotJson() const
{
    QMutexLocker<QMutex> locker(&m_mutex);
    QJsonArray utterances;
    for (const UtteranceTrace &trace : m_tracesById)
    {
        utterances.append(QJsonObject{
            {QStringLiteral("pipelineSessionId"), trace.pipelineSessionId},
            {QStringLiteral("streamingUtteranceId"), trace.streamingUtteranceId},
            {QStringLiteral("sourceItemId"), trace.sourceItemId},
            {QStringLiteral("sourceRevision"), trace.sourceRevision},
            {QStringLiteral("traceId"), trace.traceId},
            {QStringLiteral("firstAudioCaptureMs"), trace.firstAudioCaptureMs},
            {QStringLiteral("firstAudioSentMs"), trace.firstAudioSentMs},
            {QStringLiteral("firstTranscriptDeltaMs"), trace.firstTranscriptDeltaMs},
            {QStringLiteral("finalTranscriptMs"), trace.finalTranscriptMs},
            {QStringLiteral("firstArabicPreviewRequestMs"), trace.firstArabicPreviewRequestMs},
            {QStringLiteral("firstArabicPreviewReadyMs"), trace.firstArabicPreviewReadyMs},
            {QStringLiteral("finalArabicRequestMs"), trace.finalArabicRequestMs},
            {QStringLiteral("finalArabicReadyMs"), trace.finalArabicReadyMs},
            {QStringLiteral("firstOverlayPublishMs"), trace.firstOverlayPublishMs},
            {QStringLiteral("finalOverlayPublishMs"), trace.finalOverlayPublishMs},
            {QStringLiteral("completed"), trace.completed}
        });
    }

    QJsonObject summaries;
    for (auto it = m_metrics.constBegin(); it != m_metrics.constEnd(); ++it)
    {
        summaries.insert(it.key(), summaryForLocked(it.key()));
    }

    return QJsonObject{
        {QStringLiteral("activeSessionId"), m_activeSessionId},
        {QStringLiteral("totalUtterances"), m_totalUtterances},
        {QStringLiteral("completedUtterances"), m_completedUtterances},
        {QStringLiteral("staleEventsDropped"), m_staleEventsDropped},
        {QStringLiteral("duplicateOwnerErrors"), m_duplicateOwnerErrors},
        {QStringLiteral("overlayReplaceCount"), m_overlayReplaceCount},
        {QStringLiteral("previewToFinalReplaceCount"), m_previewToFinalReplaceCount},
        {QStringLiteral("failedSttEvents"), m_failedSttEvents},
        {QStringLiteral("failedTranslationEvents"), m_failedTranslationEvents},
        {QStringLiteral("failedOverlayEvents"), m_failedOverlayEvents},
        {QStringLiteral("latencySummary"), summaries},
        {QStringLiteral("utterances"), utterances}
    };
}

StreamingE2EMetrics::UtteranceTrace &StreamingE2EMetrics::traceForLocked(const QString &traceId)
{
    UtteranceTrace &trace = m_tracesById[traceId];
    if (trace.traceId.isEmpty())
    {
        trace.traceId = traceId;
        ++m_totalUtterances;
    }
    return trace;
}

void StreamingE2EMetrics::applyIdentityLocked(UtteranceTrace &trace,
                                              const QString &sessionId,
                                              const QString &utteranceId,
                                              const QString &itemId,
                                              const int revision)
{
    const QString normalizedSession = normalizedId(sessionId, m_activeSessionId);
    if (!normalizedSession.isEmpty())
    {
        trace.pipelineSessionId = normalizedSession;
    }
    if (!utteranceId.trimmed().isEmpty())
    {
        trace.streamingUtteranceId = utteranceId.trimmed();
    }
    if (!itemId.trimmed().isEmpty() && itemId != pendingItemId())
    {
        trace.sourceItemId = itemId.trimmed();
    }
    if (revision > 0)
    {
        trace.sourceRevision = revision;
    }
}

void StreamingE2EMetrics::logStage(const QString &stage,
                                   const QString &sessionId,
                                   const QString &itemId,
                                   const int revision,
                                   const QString &traceId,
                                   const qint64 firstAudioMs,
                                   const qint64 eventMs) const
{
    logInfo(QStringLiteral("Streaming"),
            QStringLiteral("%1 session=%2 itemId=%3 revision=%4 traceId=%5 elapsedMs=%6")
                .arg(stage,
                     normalizedId(sessionId, QStringLiteral("<none>")).left(80),
                     normalizedId(itemId, pendingItemId()).left(80),
                     QString::number(revision),
                     normalizedId(traceId, QStringLiteral("<none>")).left(120),
                     QString::number(elapsedMs(firstAudioMs, eventMs))));
}

void StreamingE2EMetrics::addMetricLocked(const QString &name, const qint64 value)
{
    if (value >= 0)
    {
        m_metrics[name].values.append(value);
    }
}

QJsonObject StreamingE2EMetrics::summaryForLocked(const QString &name) const
{
    QList<qint64> values = m_metrics.value(name).values;
    if (values.isEmpty())
    {
        return QJsonObject{
            {QStringLiteral("count"), 0},
            {QStringLiteral("average"), 0},
            {QStringLiteral("p50"), 0},
            {QStringLiteral("p75"), 0},
            {QStringLiteral("p90"), 0},
            {QStringLiteral("p95"), 0},
            {QStringLiteral("worst"), 0}
        };
    }
    std::sort(values.begin(), values.end());
    const auto percentile = [&values](const double p) -> qint64 {
        if (values.isEmpty())
        {
            return 0;
        }
        const int index = qBound(0,
                                 static_cast<int>(std::ceil((p / 100.0) * values.size())) - 1,
                                 values.size() - 1);
        return values.at(index);
    };
    qint64 total = 0;
    for (const qint64 value : values)
    {
        total += value;
    }
    return QJsonObject{
        {QStringLiteral("count"), values.size()},
        {QStringLiteral("average"), values.isEmpty() ? 0 : static_cast<double>(total) / static_cast<double>(values.size())},
        {QStringLiteral("p50"), percentile(50.0)},
        {QStringLiteral("p75"), percentile(75.0)},
        {QStringLiteral("p90"), percentile(90.0)},
        {QStringLiteral("p95"), percentile(95.0)},
        {QStringLiteral("worst"), values.last()}
    };
}

QString StreamingE2EMetrics::fallbackTraceId(const QString &sessionId, const QString &itemId, const quint64 sequence)
{
    return QStringLiteral("%1:%2:%3")
        .arg(normalizedId(sessionId, QStringLiteral("no-session")),
             normalizedId(itemId, pendingItemId()),
             QString::number(sequence));
}

qint64 StreamingE2EMetrics::nowMs()
{
    return QDateTime::currentMSecsSinceEpoch();
}

qint64 StreamingE2EMetrics::elapsedMs(const qint64 firstAudioMs, const qint64 eventMs)
{
    if (firstAudioMs <= 0 || eventMs <= 0 || eventMs < firstAudioMs)
    {
        return 0;
    }
    return eventMs - firstAudioMs;
}
