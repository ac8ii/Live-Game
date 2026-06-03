#include "streaming/StreamingTranscriptAuthority.hpp"

#include <QDateTime>
#include <QRegularExpression>
#include <QtGlobal>

#include "core/logging.h"

StreamingTranscriptAuthority::StreamingTranscriptAuthority(QObject *parent)
    : QObject(parent)
{
    qRegisterMetaType<LiveTranscriptUnit>();
    qRegisterMetaType<StreamingSourceCommitKind>();
    qRegisterMetaType<StreamingSourceCommitEvent>();
    qRegisterMetaType<StreamingTranscriptAuthorityDiagnostics>();
}

StreamingTranscriptAuthorityDiagnostics StreamingTranscriptAuthority::diagnostics() const
{
    return m_diagnostics;
}

LiveTranscriptUnit StreamingTranscriptAuthority::unitForItem(const QString &itemId) const
{
    return m_units.value(itemId);
}

void StreamingTranscriptAuthority::configure(const StablePrefixSettings &settings)
{
    m_detector.configure(settings);
}

void StreamingTranscriptAuthority::reset()
{
    m_units.clear();
    m_detector.reset();
    m_diagnostics = StreamingTranscriptAuthorityDiagnostics{};
}

void StreamingTranscriptAuthority::onTranscriptEvent(const StreamingTranscriptEvent &event)
{
    const qint64 observedMs = nowMs();
    if (event.itemId.trimmed().isEmpty())
    {
        ++m_diagnostics.malformedEvents;
        m_diagnostics.lastError = QStringLiteral("missing_item_id");
        emitDiagnostics();
        return;
    }
    if (!usefulText(event.text) && !usefulText(event.delta))
    {
        recordEmptySuppressed(event, QStringLiteral("empty_transcript_event"));
        return;
    }
    if (event.isFinal)
    {
        handleFinal(event, observedMs);
        return;
    }
    handleDelta(event, observedMs);
}

void StreamingTranscriptAuthority::onArabicTranslationEvent(const StreamingArabicTranslationEvent &event)
{
    const QString itemId = event.sourceItemId.trimmed();
    if (itemId.isEmpty())
    {
        return;
    }
    LiveTranscriptUnit &unit = m_units[itemId];
    if (unit.itemId.isEmpty())
    {
        unit.itemId = itemId;
    }
    if (!event.stableSourceText.trimmed().isEmpty())
    {
        unit.committedSourceText = event.stableSourceText.trimmed();
        unit.translatedStableChars = qMax(unit.translatedStableChars, unit.committedSourceText.size());
    }
    if (!event.arabicText.trimmed().isEmpty())
    {
        unit.committedArabicText = event.arabicText.trimmed();
    }
}

LiveTranscriptUnit &StreamingTranscriptAuthority::unitForEvent(const StreamingTranscriptEvent &event)
{
    LiveTranscriptUnit &unit = m_units[event.itemId];
    if (unit.itemId.isEmpty())
    {
        unit.itemId = event.itemId;
        unit.speechEpochId = event.pipelineSessionId;
        unit.sequence = event.sequence;
    }
    unit.sequence = qMax(unit.sequence, event.sequence);
    unit.sourceRevision = qMax(unit.sourceRevision, event.sourceRevision);
    if (unit.firstDeltaMs <= 0 && (event.firstTranscriptDeltaMs > 0 || event.eventReceivedMs > 0))
    {
        unit.firstDeltaMs = event.firstTranscriptDeltaMs > 0 ? event.firstTranscriptDeltaMs : event.eventReceivedMs;
    }
    return unit;
}

void StreamingTranscriptAuthority::handleDelta(const StreamingTranscriptEvent &event, const qint64 observedMs)
{
    ++m_diagnostics.observedDeltas;
    LiveTranscriptUnit &unit = unitForEvent(event);
    unit.fullObservedText = event.text.trimmed();
    unit.lastDeltaMs = observedMs;
    logInfo(QStringLiteral("Streaming"),
            QStringLiteral("STREAM_AUTH_DELTA_OBSERVED itemId=%1 revision=%2 chars=%3")
                .arg(event.itemId.left(80),
                     QString::number(event.sourceRevision),
                     QString::number(unit.fullObservedText.size())));

    const StablePrefixResult stable = m_detector.observe(event, observedMs);
    if (!stable.eligible || !usefulText(stable.stableText))
    {
        unit.unstableSuffixText = unit.fullObservedText.mid(qMin(unit.stablePrefixText.size(), unit.fullObservedText.size())).trimmed();
        emitDiagnostics();
        return;
    }

    const QString stableText = stable.stableText.trimmed();
    if (stableText.size() < unit.translatedStableChars)
    {
        recordTruncationSuspect(event, QStringLiteral("stable_prefix_shrank"));
        return;
    }
    const QString newSuffix = stableText.mid(unit.translatedStableChars).trimmed();
    unit.stablePrefixText = stableText;
    unit.unstableSuffixText = unit.fullObservedText.mid(qMin(stableText.size(), unit.fullObservedText.size())).trimmed();
    if (!usefulText(newSuffix))
    {
        emitDiagnostics();
        return;
    }
    emitStableCommit(unit,
                     event,
                     stableText,
                     newSuffix,
                     StreamingSourceCommitKind::StableDeltaCommit,
                     observedMs);
}

void StreamingTranscriptAuthority::handleFinal(const StreamingTranscriptEvent &event, const qint64 observedMs)
{
    LiveTranscriptUnit &unit = unitForEvent(event);
    const QString finalText = event.text.trimmed();
    unit.fullObservedText = finalText;
    unit.finalText = finalText;
    unit.finalReceived = true;
    unit.finalMs = event.finalTranscriptMs > 0 ? event.finalTranscriptMs : observedMs;
    ++m_diagnostics.finalReconciliations;
    logInfo(QStringLiteral("Streaming"),
            QStringLiteral("STREAM_AUTH_FINAL_RECONCILED itemId=%1 revision=%2 chars=%3")
                .arg(event.itemId.left(80),
                     QString::number(event.sourceRevision),
                     QString::number(finalText.size())));

    if (!usefulText(finalText))
    {
        recordEmptySuppressed(event, QStringLiteral("empty_final_transcript"));
        return;
    }

    if (!finalCompatibleWithCommitted(unit, finalText))
    {
        emitStableCommit(unit,
                         event,
                         finalText,
                         finalText,
                         StreamingSourceCommitKind::FinalCorrectionCommit,
                         observedMs,
                         QStringLiteral("final_corrected_committed_prefix"));
        return;
    }

    if (finalText.size() < unit.translatedStableChars)
    {
        recordTruncationSuspect(event, QStringLiteral("final_shorter_than_committed_prefix"));
        emitStableCommit(unit,
                         event,
                         finalText,
                         finalText,
                         StreamingSourceCommitKind::FinalCorrectionCommit,
                         observedMs,
                         QStringLiteral("final_truncated_committed_prefix"));
        return;
    }

    const QString newSuffix = finalText.mid(unit.translatedStableChars).trimmed();
    unit.stablePrefixText = finalText;
    unit.unstableSuffixText.clear();
    if (!usefulText(newSuffix))
    {
        emitDiagnostics();
        return;
    }
    emitStableCommit(unit,
                     event,
                     finalText,
                     newSuffix,
                     StreamingSourceCommitKind::FinalSuffixCommit,
                     observedMs);
}

void StreamingTranscriptAuthority::emitStableCommit(LiveTranscriptUnit &unit,
                                                    const StreamingTranscriptEvent &event,
                                                    const QString &fullStableText,
                                                    const QString &newSuffix,
                                                    const StreamingSourceCommitKind kind,
                                                    const qint64 observedMs,
                                                    const QString &correctionReason)
{
    StreamingSourceCommitEvent commit;
    commit.itemId = event.itemId;
    commit.subtitleUnitId = subtitleUnitIdFor(event.itemId);
    commit.fullStableSourceContext = fullStableText.trimmed();
    commit.newSourceSuffix = newSuffix.trimmed();
    commit.previousCommittedSourceText = unit.committedSourceText.trimmed();
    commit.previousCommittedArabicText = unit.committedArabicText.trimmed();
    commit.commitKind = kind;
    commit.sourceRevision = event.sourceRevision > 0 ? event.sourceRevision : unit.sourceRevision;
    commit.sequence = event.sequence;
    commit.sourceSequenceStart = event.sourceSequenceStart;
    commit.sourceSequenceEnd = event.sourceSequenceEnd;
    commit.sourceFirstAudioMs = event.firstAudioCaptureMs;
    commit.firstAudioSentMs = event.firstAudioSentMs;
    commit.firstTranscriptDeltaMs = event.firstTranscriptDeltaMs > 0 ? event.firstTranscriptDeltaMs : unit.firstDeltaMs;
    commit.finalTranscriptMs = event.finalTranscriptMs;
    commit.transcriptEventMs = event.eventReceivedMs > 0 ? event.eventReceivedMs : observedMs;
    commit.stablePromotionMs = observedMs;
    commit.finalReconciliationMs = kind == StreamingSourceCommitKind::StableDeltaCommit ? 0 : observedMs;
    commit.pipelineSessionId = event.pipelineSessionId;
    commit.pipelineMode = event.pipelineMode;
    commit.streamingUtteranceId = event.streamingUtteranceId;
    commit.traceId = event.traceId;
    commit.correctionSourceText = kind == StreamingSourceCommitKind::FinalCorrectionCommit ? fullStableText.trimmed() : QString();
    commit.correctionReason = correctionReason;
    commit.finalReceived = unit.finalReceived || event.isFinal;

    if (!usefulText(commit.newSourceSuffix))
    {
        recordEmptySuppressed(event, QStringLiteral("empty_commit_suffix"));
        return;
    }

    if (kind == StreamingSourceCommitKind::StableDeltaCommit)
    {
        ++m_diagnostics.stablePrefixPromotions;
        logInfo(QStringLiteral("Streaming"),
                QStringLiteral("STREAM_AUTH_STABLE_PREFIX_PROMOTED itemId=%1 revision=%2 suffixChars=%3 stableChars=%4")
                    .arg(event.itemId.left(80),
                         QString::number(commit.sourceRevision),
                         QString::number(commit.newSourceSuffix.size()),
                         QString::number(commit.fullStableSourceContext.size())));
    }
    else if (kind == StreamingSourceCommitKind::FinalSuffixCommit)
    {
        ++m_diagnostics.finalSuffixPromotions;
        logInfo(QStringLiteral("Streaming"),
                QStringLiteral("STREAM_AUTH_FINAL_SUFFIX_PROMOTED itemId=%1 revision=%2 suffixChars=%3")
                    .arg(event.itemId.left(80),
                         QString::number(commit.sourceRevision),
                         QString::number(commit.newSourceSuffix.size())));
    }
    else
    {
        ++m_diagnostics.correctionEvents;
        logInfo(QStringLiteral("Streaming"),
                QStringLiteral("STREAM_AUTH_CORRECTION_EMITTED itemId=%1 revision=%2 reason=%3 chars=%4")
                    .arg(event.itemId.left(80),
                         QString::number(commit.sourceRevision),
                         correctionReason.left(120),
                         QString::number(commit.newSourceSuffix.size())));
    }

    unit.stablePrefixText = fullStableText.trimmed();
    unit.committedSourceText = fullStableText.trimmed();
    unit.translatedStableChars = fullStableText.trimmed().size();
    emit sourceCommitReady(commit);
    emitDiagnostics();
}

bool StreamingTranscriptAuthority::usefulText(const QString &text) const
{
    static const QRegularExpression useful(QStringLiteral("[\\p{L}\\p{N}]"));
    return text.trimmed().contains(useful);
}

bool StreamingTranscriptAuthority::finalCompatibleWithCommitted(const LiveTranscriptUnit &unit, const QString &finalText) const
{
    const QString committed = unit.committedSourceText.trimmed();
    if (committed.isEmpty())
    {
        return true;
    }
    if (finalText.startsWith(committed))
    {
        return true;
    }
    return normalizedComparable(finalText).startsWith(normalizedComparable(committed));
}

void StreamingTranscriptAuthority::recordEmptySuppressed(const StreamingTranscriptEvent &event, const QString &reason)
{
    ++m_diagnostics.emptySuppressedEvents;
    m_diagnostics.lastError = reason;
    logInfo(QStringLiteral("Streaming"),
            QStringLiteral("STREAM_AUTH_EMPTY_SUPPRESSED itemId=%1 revision=%2 reason=%3")
                .arg(event.itemId.left(80),
                     QString::number(event.sourceRevision),
                     reason.left(120)));
    emitDiagnostics();
}

void StreamingTranscriptAuthority::recordTruncationSuspect(const StreamingTranscriptEvent &event, const QString &reason)
{
    ++m_diagnostics.suspectedTruncations;
    m_diagnostics.lastError = reason;
    logWarning(QStringLiteral("Streaming"),
               QStringLiteral("STREAM_AUTH_TRUNCATION_SUSPECT itemId=%1 revision=%2 reason=%3")
                   .arg(event.itemId.left(80),
                        QString::number(event.sourceRevision),
                        reason.left(120)));
    emitDiagnostics();
}

void StreamingTranscriptAuthority::emitDiagnostics()
{
    emit diagnosticsChanged(m_diagnostics);
}

QString StreamingTranscriptAuthority::subtitleUnitIdFor(const QString &itemId)
{
    return QStringLiteral("stt-item:%1").arg(itemId.trimmed());
}

QString StreamingTranscriptAuthority::normalizedComparable(QString text)
{
    text = text.normalized(QString::NormalizationForm_KC).toCaseFolded();
    text.replace(QRegularExpression(QStringLiteral("[^\\p{L}\\p{N}]+")), QStringLiteral(" "));
    text.replace(QRegularExpression(QStringLiteral("\\s+")), QStringLiteral(" "));
    return text.trimmed();
}

qint64 StreamingTranscriptAuthority::nowMs()
{
    return QDateTime::currentMSecsSinceEpoch();
}
