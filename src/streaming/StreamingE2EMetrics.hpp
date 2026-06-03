#pragma once

#include <QHash>
#include <QJsonObject>
#include <QList>
#include <QMutex>
#include <QString>
#include <QStringList>

#include "streaming/StreamingTypes.hpp"

class StreamingE2EMetrics final
{
public:
    struct UtteranceTrace
    {
        QString pipelineSessionId;
        QString streamingUtteranceId;
        QString sourceItemId;
        QString traceId;
        int sourceRevision = 0;
        qint64 firstAudioCaptureMs = 0;
        qint64 firstAudioSentMs = 0;
        qint64 firstTranscriptDeltaMs = 0;
        qint64 finalTranscriptMs = 0;
        qint64 firstArabicPreviewRequestMs = 0;
        qint64 firstArabicPreviewReadyMs = 0;
        qint64 finalArabicRequestMs = 0;
        qint64 finalArabicReadyMs = 0;
        qint64 firstOverlayPublishMs = 0;
        qint64 finalOverlayPublishMs = 0;
        bool completed = false;
    };

    static StreamingE2EMetrics &instance();

    void reset();
    void beginSession(const QString &pipelineSessionId);
    void recordAudioCaptured(const StreamingAudioFrame &frame);
    void recordAudioSent(const StreamingAudioFrame &frame);
    void recordTranscriptEvent(const StreamingTranscriptEvent &event);
    void recordArabicRequest(const StreamingTranscriptEvent &event, bool preview, qint64 requestMs);
    void recordArabicReady(const StreamingArabicTranslationEvent &event);
    void recordOverlayPublished(const StreamingOverlayLine &line);
    void recordStaleEvent(const QString &stage);
    void recordDuplicateOwner(const QString &component, const QStringList &owners);
    void recordFailedSttEvent();
    void recordFailedTranslationEvent();
    void recordFailedOverlayEvent();
    void recordOverlayReplace(bool previewToFinal);

    QJsonObject snapshotJson() const;

private:
    struct MetricBucket
    {
        QList<qint64> values;
    };

    StreamingE2EMetrics() = default;

    UtteranceTrace &traceForLocked(const QString &traceId);
    void applyIdentityLocked(UtteranceTrace &trace,
                             const QString &sessionId,
                             const QString &utteranceId,
                             const QString &itemId,
                             int revision);
    void logStage(const QString &stage,
                  const QString &sessionId,
                  const QString &itemId,
                  int revision,
                  const QString &traceId,
                  qint64 firstAudioMs,
                  qint64 eventMs) const;
    void addMetricLocked(const QString &name, qint64 value);
    QJsonObject summaryForLocked(const QString &name) const;
    static QString fallbackTraceId(const QString &sessionId, const QString &itemId, quint64 sequence);
    static qint64 nowMs();
    static qint64 elapsedMs(qint64 firstAudioMs, qint64 eventMs);

    mutable QMutex m_mutex;
    QString m_activeSessionId;
    QHash<QString, UtteranceTrace> m_tracesById;
    QHash<QString, MetricBucket> m_metrics;
    int m_totalUtterances = 0;
    int m_completedUtterances = 0;
    int m_staleEventsDropped = 0;
    int m_duplicateOwnerErrors = 0;
    int m_overlayReplaceCount = 0;
    int m_previewToFinalReplaceCount = 0;
    int m_failedSttEvents = 0;
    int m_failedTranslationEvents = 0;
    int m_failedOverlayEvents = 0;
};
