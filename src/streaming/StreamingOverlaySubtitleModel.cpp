#include "streaming/StreamingOverlaySubtitleModel.hpp"

#include <QDateTime>
#include <QRegularExpression>
#include <QtGlobal>

#include "core/logging.h"
#include "streaming/StreamingE2EMetrics.hpp"

StreamingOverlaySubtitleModel::StreamingOverlaySubtitleModel(QObject *parent)
    : QObject(parent)
{
    qRegisterMetaType<StreamingOverlayLine>();
    qRegisterMetaType<StreamingOverlayDiagnostics>();
    qRegisterMetaType<StreamingOverlayConfig>();
    qRegisterMetaType<StreamingArabicTranslationEvent>();
}

StreamingOverlayDiagnostics StreamingOverlaySubtitleModel::diagnostics() const
{
    return m_diagnostics;
}

void StreamingOverlaySubtitleModel::configure(const StreamingOverlayConfig &config)
{
    m_config = config;
    m_config.minPreviewDwellMs = qBound(300, config.minPreviewDwellMs, 2000);
    m_config.minFinalDwellMs = qBound(800, config.minFinalDwellMs, 4000);
    m_config.maxFinalDwellMs = qBound(2000, config.maxFinalDwellMs, 8000);
}

void StreamingOverlaySubtitleModel::setEnabled(const bool enabled)
{
    if (m_enabled == enabled)
    {
        return;
    }
    m_enabled = enabled;
    if (!m_enabled)
    {
        reset();
    }
}

void StreamingOverlaySubtitleModel::reset()
{
    m_items.clear();
}

void StreamingOverlaySubtitleModel::onArabicTranslationEvent(const StreamingArabicTranslationEvent &event)
{
    if (event.isFinal)
    {
        ++m_diagnostics.finalLinesReceived;
    }
    else
    {
        ++m_diagnostics.previewLinesReceived;
    }
    emitDiagnostics();

    QString reason;
    if (!activeForEvent(event, &reason))
    {
        recordStaleDrop(event.sourceItemId, event.sourceRevision, 0, reason);
        return;
    }

    const QString itemId = event.sourceItemId.trimmed();
    const QString unitKey = event.subtitleUnitId.trimmed().isEmpty() ? itemId : event.subtitleUnitId.trimmed();
    if (itemId.isEmpty() || unitKey.isEmpty())
    {
        recordStaleDrop(QStringLiteral("<missing>"), event.sourceRevision, 0, QStringLiteral("missing_item_id"));
        return;
    }

    const QString text = event.arabicText.trimmed();
    if (!usefulArabicText(text))
    {
        recordStaleDrop(itemId, event.sourceRevision, 0, QStringLiteral("empty_arabic_text"));
        return;
    }

    ItemState &state = m_items[unitKey];
    if (event.sourceRevision < state.activeRevision)
    {
        recordStaleDrop(itemId, event.sourceRevision, state.activeRevision, QStringLiteral("older_revision"));
        return;
    }
    if (state.finalPublished && !event.isFinal)
    {
        recordStaleDrop(itemId, event.sourceRevision, state.activeRevision, QStringLiteral("late_preview_after_final"));
        return;
    }

    const bool replacing = event.isCorrection || (!state.currentText.isEmpty() && state.currentText != text);
    const bool previewToFinal = !state.finalPublished && event.isFinal;
    state.activeRevision = qMax(state.activeRevision, event.sourceRevision);
    state.finalPublished = state.finalPublished || event.isFinal;

    StreamingOverlayLine line;
    line.sourceItemId = itemId;
    line.subtitleUnitId = unitKey;
    line.arabicText = text;
    line.previewText = event.isPreview ? text : QString();
    line.finalText = event.isFinal ? text : QString();
    line.isPreview = event.isPreview;
    line.isFinal = event.isFinal;
    line.sourceRevision = event.sourceRevision;
    line.pipelineSessionKey = m_config.pipelineSessionId;
    line.pipelineSessionId = sessionNumericId(m_config.pipelineSessionId);
    line.firstAudioMs = event.sourceFirstAudioMs;
    line.firstAudioSentMs = event.firstAudioSentMs;
    line.firstTranscriptDeltaMs = event.firstTranscriptDeltaMs;
    line.finalTranscriptMs = event.finalTranscriptMs;
    line.translationCompletedMs = event.translationCompletedMs;
    line.overlayPublishedMs = nowMs();
    line.minimumDwellMs = event.isFinal ? m_config.minFinalDwellMs : m_config.minPreviewDwellMs;
    line.displayMode = event.isFinal ? QStringLiteral("streaming_final") : QStringLiteral("streaming_preview");
    line.streamingUtteranceId = event.streamingUtteranceId;
    line.traceId = event.traceId;

    if (event.isFinal)
    {
        ++m_diagnostics.finalLinesPublished;
        ++m_diagnostics.overlayCommitCount;
        logInfo(QStringLiteral("Streaming"),
                QStringLiteral("LIVEGAME_STREAMING_OVERLAY_FINAL_PUBLISH itemId=%1 revision=%2 chars=%3")
                    .arg(itemId.left(80), QString::number(event.sourceRevision), QString::number(text.size())));
    }
    else
    {
        ++m_diagnostics.previewLinesPublished;
        logInfo(QStringLiteral("Streaming"),
                QStringLiteral("LIVEGAME_STREAMING_OVERLAY_PREVIEW_PUBLISH itemId=%1 revision=%2 chars=%3")
                    .arg(itemId.left(80), QString::number(event.sourceRevision), QString::number(text.size())));
    }
    if (replacing || previewToFinal)
    {
        ++m_diagnostics.overlayReplaceCount;
        StreamingE2EMetrics::instance().recordOverlayReplace(previewToFinal);
        logInfo(QStringLiteral("Streaming"),
                QStringLiteral("LIVEGAME_STREAMING_OVERLAY_REPLACE itemId=%1 revision=%2 previewToFinal=%3")
                    .arg(itemId.left(80),
                         QString::number(event.sourceRevision),
                         previewToFinal ? QStringLiteral("true") : QStringLiteral("false")));
        logInfo(QStringLiteral("Streaming"),
                QStringLiteral("LIVEGAME_E2E_OVERLAY_REPLACE_IN_PLACE itemId=%1 previewToFinal=%2")
                    .arg(itemId.left(80),
                         previewToFinal ? QStringLiteral("true") : QStringLiteral("false")));
    }

    state.currentText = text;
    m_diagnostics.lastPublishLatencyMs = line.overlayPublishedMs >= line.translationCompletedMs
        ? line.overlayPublishedMs - line.translationCompletedMs
        : 0;
    emit streamingOverlayLineReady(line);
    emitDiagnostics();
}

bool StreamingOverlaySubtitleModel::activeForEvent(const StreamingArabicTranslationEvent &event, QString *reason) const
{
    if (!m_enabled || !m_config.enabled)
    {
        if (reason != nullptr)
        {
            *reason = QStringLiteral("streaming_overlay_disabled");
        }
        return false;
    }
    if (m_config.pipelineMode != QStringLiteral("StreamingTranscriptAuthority"))
    {
        if (reason != nullptr)
        {
            *reason = QStringLiteral("pipeline_not_streaming_authority");
        }
        return false;
    }
    if (!m_config.pipelineSessionId.trimmed().isEmpty()
        && !event.pipelineSessionId.trimmed().isEmpty()
        && event.pipelineSessionId != m_config.pipelineSessionId)
    {
        if (reason != nullptr)
        {
            *reason = QStringLiteral("session_mismatch");
        }
        return false;
    }
    return true;
}

bool StreamingOverlaySubtitleModel::usefulArabicText(const QString &text) const
{
    const QString trimmed = text.trimmed();
    if (trimmed.isEmpty())
    {
        return false;
    }
    static const QRegularExpression useful(QStringLiteral("[\\p{L}\\p{N}]"));
    return trimmed.contains(useful);
}

void StreamingOverlaySubtitleModel::recordStaleDrop(const QString &itemId,
                                                    const int eventRevision,
                                                    const int activeRevision,
                                                    const QString &reason)
{
    ++m_diagnostics.staleOverlayEventsDropped;
    StreamingE2EMetrics::instance().recordStaleEvent(QStringLiteral("overlay:%1").arg(reason));
    m_diagnostics.lastError = reason.left(180);
    logInfo(QStringLiteral("Streaming"),
            QStringLiteral("LIVEGAME_STREAMING_OVERLAY_STALE_DROPPED itemId=%1 eventRevision=%2 activeRevision=%3 reason=%4")
                .arg(itemId.left(80),
                     QString::number(eventRevision),
                     QString::number(activeRevision),
                     reason.left(120)));
    emitDiagnostics();
}

void StreamingOverlaySubtitleModel::emitDiagnostics()
{
    emit streamingOverlayDiagnosticsChanged(m_diagnostics);
}

qint64 StreamingOverlaySubtitleModel::nowMs()
{
    return QDateTime::currentMSecsSinceEpoch();
}

qint64 StreamingOverlaySubtitleModel::sessionNumericId(const QString &sessionId)
{
    qint64 hash = 1469598103934665603LL;
    const QByteArray bytes = sessionId.toUtf8();
    for (const char c : bytes)
    {
        hash ^= static_cast<unsigned char>(c);
        hash *= 1099511628211LL;
    }
    return hash < 0 ? -hash : hash;
}
