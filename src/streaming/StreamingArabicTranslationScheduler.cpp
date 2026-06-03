#include "streaming/StreamingArabicTranslationScheduler.hpp"

#include <QDateTime>
#include <QRegularExpression>
#include <QUuid>
#include <QtGlobal>

#include "core/logging.h"
#include "streaming/StreamingE2EMetrics.hpp"
#include "translation/openai_translator.h"

namespace
{
QString requestPrefix(const bool correction, const bool preview)
{
    if (correction)
    {
        return QStringLiteral("streaming-correction");
    }
    return preview ? QStringLiteral("streaming-stable") : QStringLiteral("streaming-final-suffix");
}

QString sanitizedModelName(QString model)
{
    model = model.trimmed();
    model.replace(QRegularExpression(QStringLiteral("[^A-Za-z0-9_.:/+-]+")), QStringLiteral("_"));
    return model.isEmpty() ? QStringLiteral("<empty>") : model.left(96);
}

QString kindLabel(const StreamingSourceCommitKind kind)
{
    switch (kind)
    {
    case StreamingSourceCommitKind::StableDeltaCommit:
        return QStringLiteral("stable_delta");
    case StreamingSourceCommitKind::FinalSuffixCommit:
        return QStringLiteral("final_suffix");
    case StreamingSourceCommitKind::FinalCorrectionCommit:
        return QStringLiteral("final_correction");
    }
    return QStringLiteral("unknown");
}
}

StreamingArabicTranslationScheduler::StreamingArabicTranslationScheduler(QObject *parent)
    : QObject(parent)
    , m_translator(new OpenAiTranslator(this))
{
    qRegisterMetaType<StreamingArabicTranslationEvent>();
    qRegisterMetaType<StreamingTranslationDiagnostics>();
    qRegisterMetaType<StreamingTranslationConfig>();
    qRegisterMetaType<StreamingSourceCommitEvent>();
    qRegisterMetaType<TranslationRequest>();
    qRegisterMetaType<TranslationResult>();
    qRegisterMetaType<QueueDropEvent>();

    connect(m_translator,
            &OpenAiTranslator::translationReady,
            this,
            &StreamingArabicTranslationScheduler::onTranslationReady);
    connect(m_translator,
            &OpenAiTranslator::requestDropped,
            this,
            &StreamingArabicTranslationScheduler::onRequestDropped);
}

StreamingTranslationDiagnostics StreamingArabicTranslationScheduler::diagnostics() const
{
    return m_diagnostics;
}

void StreamingArabicTranslationScheduler::configure(const StreamingTranslationConfig &config)
{
    m_config = config;
    m_config.enabled = config.enabled;
    m_config.previewDebounceMs = qBound(80, config.previewDebounceMs, 500);
    m_config.minStableChars = qBound(6, config.minStableChars, 80);
    m_config.minStableWords = qBound(1, config.minStableWords, 12);
    m_config.stabilityRepeats = qBound(1, config.stabilityRepeats, 5);
    m_config.finalTimeoutMs = qBound(2000, config.finalTimeoutMs, 20000);
    if (m_config.model.trimmed().isEmpty())
    {
        m_config.model = desiredOpenAiTextModel();
    }
    if (m_translator != nullptr)
    {
        m_translator->setApiKey(m_config.apiKey);
    }
}

void StreamingArabicTranslationScheduler::setEnabled(const bool enabled)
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

void StreamingArabicTranslationScheduler::reset()
{
    m_items.clear();
    m_requests.clear();
    m_staleRequestIds.clear();
    if (m_translator != nullptr)
    {
        m_translator->abortAll();
    }
}

void StreamingArabicTranslationScheduler::onSourceCommit(const StreamingSourceCommitEvent &event)
{
    ++m_diagnostics.transcriptEventsReceived;
    emitDiagnostics();

    QString inactiveReason;
    if (!isActiveStreamingCommit(event, &inactiveReason))
    {
        recordStaleDrop(event.itemId, revisionFor(event), 0, inactiveReason);
        return;
    }

    const QString itemId = event.itemId.trimmed();
    if (itemId.isEmpty())
    {
        recordStaleDrop(QStringLiteral("<missing>"), revisionFor(event), 0, QStringLiteral("missing_item_id"));
        return;
    }

    const QString sourceForRequest = event.commitKind == StreamingSourceCommitKind::FinalCorrectionCommit
        ? event.fullStableSourceContext.trimmed()
        : event.newSourceSuffix.trimmed();
    if (!usefulSourceText(sourceForRequest))
    {
        recordStaleDrop(itemId, revisionFor(event), 0, QStringLiteral("empty_commit_source"));
        return;
    }

    ItemState &state = m_items[itemId];
    const int revision = revisionFor(event);
    if (revision < state.activeRevision)
    {
        recordStaleDrop(itemId, revision, state.activeRevision, QStringLiteral("older_revision"));
        return;
    }
    state.activeRevision = qMax(state.activeRevision, revision);
    state.finalReceived = state.finalReceived || event.finalReceived;
    if (!state.activeRequestId.isEmpty())
    {
        markStale(state.activeRequestId);
    }

    startTranslationRequest(event, false);
}

void StreamingArabicTranslationScheduler::onTranslationReady(const TranslationResult &result)
{
    RequestMeta meta = m_requests.take(result.requestId);
    if (meta.itemId.isEmpty())
    {
        return;
    }

    ItemState &state = m_items[meta.itemId];
    if (state.activeRequestId == result.requestId)
    {
        state.activeRequestId.clear();
    }

    const bool stale = m_staleRequestIds.remove(result.requestId)
        || meta.sourceRevision < state.activeRevision;
    if (stale)
    {
        recordStaleDrop(meta.itemId, meta.sourceRevision, state.activeRevision, QStringLiteral("stale_provider_result"));
        emitDiagnostics();
        return;
    }
    if (!result.success)
    {
        recordError(meta.itemId,
                    result.timedOut ? QStringLiteral("timeout") : QStringLiteral("provider_error"),
                    result.error);
        emitDiagnostics();
        return;
    }

    const QString translated = result.text.trimmed();
    if (!meta.correction)
    {
        QString rejectionReason;
        if (!continuationLooksAppendable(meta, translated, &rejectionReason))
        {
            StreamingSourceCommitEvent correctionCommit;
            correctionCommit.itemId = meta.itemId;
            correctionCommit.subtitleUnitId = meta.subtitleUnitId;
            correctionCommit.fullStableSourceContext = meta.fullStableSourceContext;
            correctionCommit.newSourceSuffix = meta.fullStableSourceContext;
            correctionCommit.previousCommittedSourceText = state.committedSourceText;
            correctionCommit.previousCommittedArabicText = state.committedArabicText;
            correctionCommit.commitKind = StreamingSourceCommitKind::FinalCorrectionCommit;
            correctionCommit.sourceRevision = meta.sourceRevision + 1;
            correctionCommit.sequence = meta.sourceRevision + 1;
            correctionCommit.sourceFirstAudioMs = meta.sourceFirstAudioMs;
            correctionCommit.firstAudioSentMs = meta.firstAudioSentMs;
            correctionCommit.firstTranscriptDeltaMs = meta.firstTranscriptDeltaMs;
            correctionCommit.finalTranscriptMs = meta.finalTranscriptMs;
            correctionCommit.transcriptEventMs = meta.transcriptEventMs;
            correctionCommit.pipelineSessionId = meta.pipelineSessionId;
            correctionCommit.pipelineMode = QStringLiteral("StreamingTranscriptAuthority");
            correctionCommit.streamingUtteranceId = meta.streamingUtteranceId;
            correctionCommit.traceId = meta.traceId;
            correctionCommit.correctionSourceText = meta.fullStableSourceContext;
            correctionCommit.correctionReason = rejectionReason;
            correctionCommit.finalReceived = true;
            logWarning(QStringLiteral("Streaming"),
                       QStringLiteral("LIVEGAME_STREAMING_CONTINUATION_REJECTED itemId=%1 reason=%2 action=same_unit_correction")
                           .arg(meta.itemId.left(80), rejectionReason.left(120)));
            startTranslationRequest(correctionCommit, true);
            emitDiagnostics();
            return;
        }
    }

    const QString committedArabic = meta.correction
        ? translated
        : QStringLiteral("%1%2%3")
              .arg(meta.previousCommittedArabicText.trimmed(),
                   meta.previousCommittedArabicText.trimmed().isEmpty() || translated.isEmpty() ? QString() : QStringLiteral(" "),
                   translated)
              .trimmed();

    state.committedSourceText = meta.stableSourceText;
    state.committedArabicText = committedArabic;

    StreamingArabicTranslationEvent event;
    event.sourceItemId = meta.itemId;
    event.subtitleUnitId = meta.subtitleUnitId;
    event.sourceText = meta.sourceText;
    event.stableSourceText = meta.stableSourceText;
    event.fullStableSourceContext = meta.fullStableSourceContext;
    event.newSourceSuffix = meta.newSourceSuffix;
    event.previousCommittedSourceText = meta.previousCommittedSourceText;
    event.previousCommittedArabicText = meta.previousCommittedArabicText;
    event.arabicText = committedArabic;
    event.deltaArabicText = meta.correction ? committedArabic : translated;
    event.isPreview = meta.preview;
    event.isFinal = meta.final || meta.correction;
    event.isCorrection = meta.correction;
    event.sourceRevision = meta.sourceRevision;
    event.sourceFirstAudioMs = meta.sourceFirstAudioMs;
    event.firstAudioSentMs = meta.firstAudioSentMs;
    event.firstTranscriptDeltaMs = meta.firstTranscriptDeltaMs;
    event.finalTranscriptMs = meta.finalTranscriptMs;
    event.transcriptEventMs = meta.transcriptEventMs;
    event.translationStartedMs = result.startedAtMs > 0 ? result.startedAtMs : meta.startedMs;
    event.translationCompletedMs = result.completedAtMs > 0 ? result.completedAtMs : nowMs();
    event.translationProvider = QStringLiteral("OpenAiTranslator(private_streaming_authority)");
    event.pipelineSessionId = meta.pipelineSessionId.trimmed().isEmpty() ? m_config.pipelineSessionId : meta.pipelineSessionId;
    event.streamingUtteranceId = meta.streamingUtteranceId;
    event.traceId = meta.traceId;

    const qint64 latencyMs = qMax<qint64>(0, event.translationCompletedMs - event.translationStartedMs);
    if (meta.preview && !meta.correction)
    {
        ++m_diagnostics.completedPreviewTranslations;
        m_diagnostics.lastPreviewLatencyMs = latencyMs;
        StreamingE2EMetrics::instance().recordArabicReady(event);
        emit arabicPreviewUpdated(event);
    }
    else
    {
        ++m_diagnostics.completedFinalTranslations;
        m_diagnostics.lastFinalLatencyMs = latencyMs;
        StreamingE2EMetrics::instance().recordArabicReady(event);
        emit arabicTranslationFinalized(event);
    }
    logInfo(QStringLiteral("Streaming"),
            QStringLiteral("LIVEGAME_STREAMING_TRANSLATION_RESULT itemId=%1 subtitleUnitId=%2 revision=%3 final=%4 correction=%5 latencyMs=%6")
                .arg(meta.itemId.left(80),
                     meta.subtitleUnitId.left(120),
                     QString::number(meta.sourceRevision),
                     event.isFinal ? QStringLiteral("true") : QStringLiteral("false"),
                     event.isCorrection ? QStringLiteral("true") : QStringLiteral("false"),
                     QString::number(latencyMs)));
    emitDiagnostics();
}

void StreamingArabicTranslationScheduler::onRequestDropped(const QueueDropEvent &event)
{
    RequestMeta meta = m_requests.take(event.requestId);
    if (meta.itemId.isEmpty())
    {
        return;
    }
    m_staleRequestIds.remove(event.requestId);
    StreamingE2EMetrics::instance().recordFailedTranslationEvent();
    recordError(meta.itemId, QStringLiteral("request_dropped"), event.reason);
}

void StreamingArabicTranslationScheduler::startTranslationRequest(const StreamingSourceCommitEvent &event,
                                                                  const bool correctionOverride)
{
    const QString itemId = event.itemId.trimmed();
    if (m_config.apiKey.trimmed().isEmpty())
    {
        recordError(itemId, QStringLiteral("missing_api_key"), QStringLiteral("Streaming Arabic translation requires the existing OpenAI API key."));
        return;
    }

    ItemState &state = m_items[itemId];
    const bool correction = correctionOverride || event.commitKind == StreamingSourceCommitKind::FinalCorrectionCommit;
    const bool preview = !correction && event.commitKind == StreamingSourceCommitKind::StableDeltaCommit;
    const QString sourceText = correction ? event.fullStableSourceContext.trimmed() : event.newSourceSuffix.trimmed();
    const QString requestId = QStringLiteral("%1-%2-r%3-%4")
        .arg(requestPrefix(correction, preview),
             itemId.left(32),
             QString::number(revisionFor(event)),
             QUuid::createUuid().toString(QUuid::WithoutBraces));
    TranslationRequest request = buildTranslationRequest(requestId, event, sourceText, preview, correction);

    RequestMeta meta;
    meta.itemId = itemId;
    meta.subtitleUnitId = event.subtitleUnitId.trimmed().isEmpty()
        ? QStringLiteral("stt-item:%1").arg(itemId)
        : event.subtitleUnitId.trimmed();
    meta.sourceText = sourceText;
    meta.stableSourceText = event.fullStableSourceContext.trimmed();
    meta.fullStableSourceContext = event.fullStableSourceContext.trimmed();
    meta.newSourceSuffix = event.newSourceSuffix.trimmed();
    meta.previousCommittedSourceText = event.previousCommittedSourceText.trimmed().isEmpty()
        ? state.committedSourceText
        : event.previousCommittedSourceText.trimmed();
    meta.previousCommittedArabicText = event.previousCommittedArabicText.trimmed().isEmpty()
        ? state.committedArabicText
        : event.previousCommittedArabicText.trimmed();
    meta.preview = preview;
    meta.final = correction || event.commitKind == StreamingSourceCommitKind::FinalSuffixCommit;
    meta.correction = correction;
    meta.sourceRevision = revisionFor(event);
    meta.sourceFirstAudioMs = event.sourceFirstAudioMs;
    meta.firstAudioSentMs = event.firstAudioSentMs;
    meta.firstTranscriptDeltaMs = event.firstTranscriptDeltaMs;
    meta.finalTranscriptMs = event.finalTranscriptMs;
    meta.transcriptEventMs = event.transcriptEventMs;
    meta.startedMs = nowMs();
    meta.pipelineSessionId = event.pipelineSessionId;
    meta.streamingUtteranceId = event.streamingUtteranceId;
    meta.traceId = event.traceId;
    meta.commitKind = event.commitKind;
    m_requests.insert(requestId, meta);
    state.activeRequestId = requestId;

    StreamingTranscriptEvent metricEvent;
    metricEvent.itemId = itemId;
    metricEvent.sourceRevision = meta.sourceRevision;
    metricEvent.sequence = event.sequence;
    metricEvent.firstAudioCaptureMs = event.sourceFirstAudioMs;
    metricEvent.firstAudioSentMs = event.firstAudioSentMs;
    metricEvent.firstTranscriptDeltaMs = event.firstTranscriptDeltaMs;
    metricEvent.finalTranscriptMs = event.finalTranscriptMs;
    metricEvent.eventReceivedMs = event.transcriptEventMs;
    metricEvent.pipelineSessionId = event.pipelineSessionId;
    metricEvent.streamingUtteranceId = event.streamingUtteranceId;
    metricEvent.traceId = event.traceId;
    StreamingE2EMetrics::instance().recordArabicRequest(metricEvent, preview, meta.startedMs);

    if (preview)
    {
        ++m_diagnostics.previewRequestsStarted;
    }
    else
    {
        ++m_diagnostics.finalRequestsStarted;
    }
    emitDiagnostics();
    logInfo(QStringLiteral("Streaming"),
            QStringLiteral("LIVEGAME_STREAMING_TRANSLATION_REQUEST itemId=%1 subtitleUnitId=%2 revision=%3 kind=%4 sourceChars=%5 contextChars=%6 previousArabicChars=%7")
                .arg(itemId.left(80),
                     meta.subtitleUnitId.left(120),
                     QString::number(meta.sourceRevision),
                     kindLabel(event.commitKind),
                     QString::number(sourceText.size()),
                     QString::number(meta.fullStableSourceContext.size()),
                     QString::number(meta.previousCommittedArabicText.size())));
    logInfo(QStringLiteral("Streaming"),
            QStringLiteral("LIVEGAME_STREAMING_TRANSLATION_MODEL model=%1 source=%2")
                .arg(sanitizedModelName(request.model),
                     request.modelExplicitlyProvided ? QStringLiteral("streamingTranslation")
                                                     : QStringLiteral("globalFallback")));
    m_translator->enqueueRequest(request);
}

TranslationRequest StreamingArabicTranslationScheduler::buildTranslationRequest(const QString &requestId,
                                                                               const StreamingSourceCommitEvent &event,
                                                                               const QString &sourceText,
                                                                               const bool preview,
                                                                               const bool correction) const
{
    const qint64 createdAtMs = nowMs();
    TranslationRequestBuildInput input;
    input.requestId = requestId;
    input.logicalRequestId = event.itemId;
    input.turnId = event.itemId;
    input.segmentLineageId = m_config.pipelineSessionId;
    input.sourceRevision = revisionFor(event);
    input.sequence = event.sequence > 0 ? event.sequence : event.sourceSequenceEnd;
    input.earlyPreview = preview;
    input.createdAtMs = createdAtMs;
    input.segmentOpenedAtMs = event.sourceFirstAudioMs;
    input.segmentEmittedAtMs = event.transcriptEventMs;
    input.windowEndMs = event.transcriptEventMs;
    input.sttCompletedAtMs = event.transcriptEventMs;
    input.subtitleUnitId = event.subtitleUnitId.trimmed().isEmpty()
        ? QStringLiteral("stt-item:%1").arg(event.itemId)
        : event.subtitleUnitId.trimmed();
    input.sourceGateLogicalUnitId = event.itemId;
    input.revisionId = QStringLiteral("%1-r%2").arg(event.itemId, QString::number(revisionFor(event)));
    input.revisionKind = correction ? QStringLiteral("streaming_correction") : (preview ? QStringLiteral("streaming_stable_delta") : QStringLiteral("streaming_final_suffix"));
    input.sourceMaturity = correction ? QStringLiteral("final_correction") : (preview ? QStringLiteral("stable_prefix_suffix") : QStringLiteral("completed_transcript_suffix"));
    input.speechEpochId = m_config.pipelineSessionId;
    input.sourceSequenceId = event.sourceSequenceEnd > 0 ? static_cast<qint64>(event.sourceSequenceEnd) : event.sequence;
    input.commitKind = kindLabel(event.commitKind);
    input.isBounded = preview;
    input.targetLanguage = QStringLiteral("Arabic");
    const QString configuredModel = m_config.model.trimmed();
    input.model = configuredModel.isEmpty() ? desiredOpenAiTextModel() : configuredModel;
    input.modelExplicitlyProvided = !configuredModel.isEmpty();
    input.timeoutMs = preview ? qBound(1200, m_config.finalTimeoutMs / 2, 5000) : m_config.finalTimeoutMs;
    input.context = m_contextBuilder.buildPreparedContext(sourceText, m_config.gameContext);
    input.intelligence.gameContext = m_config.gameContext;
    TranslationRequest request = m_contextBuilder.buildTranslationRequest(input);
    request.streamingFullStableSourceContext = event.fullStableSourceContext.trimmed();
    request.streamingNewSourceSuffix = event.newSourceSuffix.trimmed();
    request.streamingPreviousCommittedSourceText = event.previousCommittedSourceText.trimmed();
    request.streamingPreviousCommittedArabicText = event.previousCommittedArabicText.trimmed();
    request.streamingContinuationRequest = !correction;
    request.streamingCorrectionRequest = correction;
    request.preview = preview;
    request.resultType = correction ? QStringLiteral("streaming_correction") : (preview ? QStringLiteral("streaming_stable_delta") : QStringLiteral("streaming_final_suffix"));
    return request;
}

bool StreamingArabicTranslationScheduler::isActiveStreamingCommit(const StreamingSourceCommitEvent &event, QString *reason) const
{
    if (!m_enabled || !m_config.enabled)
    {
        if (reason != nullptr)
        {
            *reason = QStringLiteral("scheduler_disabled");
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
    if (!event.pipelineMode.trimmed().isEmpty()
        && event.pipelineMode != QStringLiteral("StreamingTranscriptAuthority"))
    {
        if (reason != nullptr)
        {
            *reason = QStringLiteral("event_not_streaming_authority");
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

bool StreamingArabicTranslationScheduler::usefulSourceText(const QString &text) const
{
    static const QRegularExpression useful(QStringLiteral("[\\p{L}\\p{N}]"));
    return text.trimmed().contains(useful);
}

bool StreamingArabicTranslationScheduler::usefulArabicText(const QString &text) const
{
    static const QRegularExpression useful(QStringLiteral("[\\x{0600}-\\x{06FF}\\p{L}\\p{N}]"));
    return text.trimmed().contains(useful);
}

bool StreamingArabicTranslationScheduler::continuationLooksAppendable(const RequestMeta &meta,
                                                                      const QString &arabicText,
                                                                      QString *reason) const
{
    if (!usefulArabicText(arabicText))
    {
        if (reason != nullptr)
        {
            *reason = QStringLiteral("empty_arabic_continuation");
        }
        return false;
    }
    const QString previous = normalizedComparable(meta.previousCommittedArabicText);
    const QString current = normalizedComparable(arabicText);
    if (!previous.isEmpty() && (current == previous || current.startsWith(previous) || current.contains(previous)))
    {
        if (reason != nullptr)
        {
            *reason = QStringLiteral("continuation_replayed_previous_arabic");
        }
        return false;
    }
    const QString sourceComparable = normalizedComparable(meta.fullStableSourceContext);
    if (!sourceComparable.isEmpty() && normalizedComparable(arabicText) == sourceComparable)
    {
        if (reason != nullptr)
        {
            *reason = QStringLiteral("continuation_echoed_source");
        }
        return false;
    }
    return true;
}

void StreamingArabicTranslationScheduler::markStale(const QString &requestId)
{
    if (!requestId.trimmed().isEmpty())
    {
        m_staleRequestIds.insert(requestId);
    }
}

void StreamingArabicTranslationScheduler::recordStaleDrop(const QString &itemId,
                                                          const int eventRevision,
                                                          const int activeRevision,
                                                          const QString &reason)
{
    ++m_diagnostics.staleRequestsDropped;
    StreamingE2EMetrics::instance().recordStaleEvent(QStringLiteral("translation:%1").arg(reason));
    logInfo(QStringLiteral("Streaming"),
            QStringLiteral("LIVEGAME_STREAMING_TRANSLATION_STALE_DROPPED itemId=%1 eventRevision=%2 activeRevision=%3 reason=%4")
                .arg(itemId.left(80),
                     QString::number(eventRevision),
                     QString::number(activeRevision),
                     reason.left(120)));
    emitDiagnostics();
}

void StreamingArabicTranslationScheduler::recordError(const QString &itemId,
                                                      const QString &code,
                                                      const QString &message)
{
    ++m_diagnostics.failedRequests;
    StreamingE2EMetrics::instance().recordFailedTranslationEvent();
    m_diagnostics.lastError = sanitized(message);
    logWarning(QStringLiteral("Streaming"),
               QStringLiteral("LIVEGAME_STREAMING_TRANSLATION_ERROR itemId=%1 code=%2 message=%3")
                   .arg(itemId.left(80), code.left(80), m_diagnostics.lastError.left(160)));
    emitDiagnostics();
}

void StreamingArabicTranslationScheduler::emitDiagnostics()
{
    emit streamingTranslationDiagnosticsChanged(m_diagnostics);
}

int StreamingArabicTranslationScheduler::revisionFor(const StreamingSourceCommitEvent &event)
{
    if (event.sourceRevision > 0)
    {
        return event.sourceRevision;
    }
    return static_cast<int>(qMax<qint64>(1, event.sequence));
}

qint64 StreamingArabicTranslationScheduler::nowMs()
{
    return QDateTime::currentMSecsSinceEpoch();
}

QString StreamingArabicTranslationScheduler::sanitized(const QString &message)
{
    QString sanitizedMessage = message;
    static const QRegularExpression bearerExpression(QStringLiteral("Bearer\\s+[A-Za-z0-9._~+/=-]+"),
                                                     QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression keyExpression(QStringLiteral("sk-[A-Za-z0-9_-]+"));
    sanitizedMessage.replace(bearerExpression, QStringLiteral("Bearer <redacted>"));
    sanitizedMessage.replace(keyExpression, QStringLiteral("<redacted>"));
    return sanitizedMessage.left(240);
}

QString StreamingArabicTranslationScheduler::normalizedComparable(QString text)
{
    text = text.normalized(QString::NormalizationForm_KC).toCaseFolded();
    text.replace(QRegularExpression(QStringLiteral("[\\p{P}\\p{S}]+")), QStringLiteral(" "));
    text.replace(QRegularExpression(QStringLiteral("\\s+")), QStringLiteral(" "));
    return text.trimmed();
}
