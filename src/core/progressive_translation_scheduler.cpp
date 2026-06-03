#include "progressive_translation_scheduler.h"

#include "core/pipeline_diagnostics.h"
#include "progressive_utterance_accumulator.h"

#include <QJsonObject>
#include <QRegularExpression>

namespace
{
QString normalizedForCoverage(const QString &text)
{
    QString normalized = ProgressiveUtteranceAccumulator::normalizeSource(text);
    normalized.replace(QRegularExpression(QStringLiteral("[\\s\\p{P}]+$")), QString());
    return normalized.trimmed();
}

bool hasIncompleteMarker(const QString &text)
{
    const QString trimmed = text.trimmed();
    return trimmed.endsWith(QStringLiteral("..."))
        || trimmed.endsWith(QChar(0x2026))
        || trimmed.endsWith(QStringLiteral("…"));
}

bool hasSentenceCompletion(const QString &text)
{
    const QString trimmed = text.trimmed();
    return trimmed.endsWith(QLatin1Char('.'))
        || trimmed.endsWith(QLatin1Char('!'))
        || trimmed.endsWith(QLatin1Char('?'))
        || trimmed.endsWith(QChar(0x061F));
}

QStringList meaningfulWords(const QString &text)
{
    return normalizedForCoverage(text).split(QLatin1Char(' '), Qt::SkipEmptyParts);
}
}

ProgressiveTranslationDecision ProgressiveTranslationScheduler::observeSource(const ProgressiveSourceRevision &revision)
{
    ProgressiveTranslationDecision decision;
    decision.utteranceId = revision.utteranceId;
    decision.sourceText = revision.sourceText;
    decision.sourceSequenceId = revision.sourceSequenceId;
    decision.sourceRevision = revision.sourceRevision;

    if (revision.utteranceId.trimmed().isEmpty() || revision.normalizedSourceText.trimmed().isEmpty())
    {
        decision.ignored = true;
        decision.reason = QStringLiteral("translation_result_rejected_stale");
        return decision;
    }

    State &state = m_states[revision.utteranceId];
    const QString candidateRequestId = makeRequestId(revision);
    const bool alreadyDispatchedBeforeDecision =
        state.lastDispatchedRequestIds.contains(candidateRequestId, Qt::CaseInsensitive);
    const auto logDispatchDecision = [&state,
                                      &revision,
                                      candidateRequestId,
                                      alreadyDispatchedBeforeDecision](const ProgressiveTranslationDecision &loggedDecision) {
        if (!PipelineDiagnostics::duplicateTextAuditEnabled())
        {
            return;
        }
        QJsonObject fields;
        fields.insert(QStringLiteral("utterance_id"), revision.utteranceId);
        fields.insert(QStringLiteral("source_unit_id"), QString());
        fields.insert(QStringLiteral("source_revision"), revision.sourceRevision);
        fields.insert(QStringLiteral("source_maturity"), revision.sourceMaturity);
        fields.insert(QStringLiteral("segment_ids"), QString());
        fields.insert(QStringLiteral("translation_request_id"),
                      loggedDecision.requestId.trimmed().isEmpty() ? candidateRequestId : loggedDecision.requestId);
        fields.insert(QStringLiteral("request_id"),
                      loggedDecision.requestId.trimmed().isEmpty() ? candidateRequestId : loggedDecision.requestId);
        fields.insert(QStringLiteral("display_unit_id"), QString());
        fields.insert(QStringLiteral("overlay_unit_id"), QString());
        fields.insert(QStringLiteral("patch_kind"), QString());
        fields.insert(QStringLiteral("request_kind"), revision.requestKind);
        fields.insert(QStringLiteral("decision"),
                      loggedDecision.dispatch ? QStringLiteral("dispatch")
                          : loggedDecision.storedPendingLatest ? QStringLiteral("store_pending")
                          : loggedDecision.ignored ? QStringLiteral("ignore")
                          : loggedDecision.stale ? QStringLiteral("stale")
                          : QStringLiteral("none"));
        fields.insert(QStringLiteral("reason"), loggedDecision.reason);
        fields.insert(QStringLiteral("active_request_id"), state.activeRequestId);
        fields.insert(QStringLiteral("latest_requested_revision"), state.latestRequestedRevision);
        fields.insert(QStringLiteral("pending_latest_revision"), state.pending ? state.pendingRevision.sourceRevision : -1);
        fields.insert(QStringLiteral("pending_final_revision"),
                      state.pending && finalEligible(state.pendingRevision) ? state.pendingRevision.sourceRevision : -1);
        fields.insert(QStringLiteral("already_dispatched_same_revision"), alreadyDispatchedBeforeDecision);
        PipelineDiagnostics::addDuplicateAuditTextFields(&fields, QStringLiteral("text"), revision.sourceText);
        PipelineDiagnostics::logDuplicateTextEvent(QStringLiteral("TRANSLATION_SCHEDULER_DISPATCH_DECISION"), fields);
        if (alreadyDispatchedBeforeDecision && loggedDecision.dispatch)
        {
            QJsonObject duplicate;
            duplicate.insert(QStringLiteral("duplicate_class"), QStringLiteral("DUP-SCHEDULER-DISPATCH"));
            duplicate.insert(QStringLiteral("first_stage"), QStringLiteral("scheduler"));
            duplicate.insert(QStringLiteral("utterance_id"), revision.utteranceId);
            duplicate.insert(QStringLiteral("source_revision"), revision.sourceRevision);
            duplicate.insert(QStringLiteral("translation_request_id"),
                             loggedDecision.requestId.trimmed().isEmpty() ? candidateRequestId : loggedDecision.requestId);
            duplicate.insert(QStringLiteral("display_unit_id"), QString());
            duplicate.insert(QStringLiteral("overlay_unit_id"), QString());
            duplicate.insert(QStringLiteral("evidence"), QStringLiteral("scheduler dispatched a request id/revision already recorded in lastDispatchedRequestIds"));
            PipelineDiagnostics::logDuplicateTextEvent(QStringLiteral("DUPLICATE_TEXT_DETECTED"), duplicate);
        }
    };
    if (state.latestDisplayedSequenceId > 0
        && revision.sourceSequenceId > 0
        && revision.sourceSequenceId < state.latestDisplayedSequenceId)
    {
        decision.stale = true;
        decision.reason = QStringLiteral("translation_result_rejected_older_than_displayed_revision");
        logDispatchDecision(decision);
        return decision;
    }

    if (!state.active)
    {
        state.active = true;
        state.activeRevision = revision;
        state.activeRequestId = makeRequestId(revision);
        markDispatched(state, revision, state.activeRequestId);
        decision.dispatch = true;
        decision.requestId = state.activeRequestId;
        decision.reason = finalEligible(revision)
            ? QStringLiteral("translation_final_eligible_dispatched")
            : QStringLiteral("translation_dispatched_initial_revision");
        logDispatchDecision(decision);
        return decision;
    }

    if (!newerThan(revision, state.activeRevision)
        || !materiallyExpandsCoverage(revision, state.activeRevision))
    {
        decision.ignored = true;
        decision.reason = QStringLiteral("translation_source_not_material_expansion");
        logDispatchDecision(decision);
        return decision;
    }

    if (state.pending && finalEligible(state.pendingRevision) && !finalEligible(revision))
    {
        decision.ignored = true;
        decision.suppressedByPendingFinal = true;
        decision.reason = QStringLiteral("translation_preview_dispatch_suppressed_by_pending_final");
        logDispatchDecision(decision);
        return decision;
    }

    if (!state.pending
        || newerThan(revision, state.pendingRevision)
        || (finalEligible(revision) && !finalEligible(state.pendingRevision)))
    {
        state.pending = true;
        state.pendingRevision = revision;
        decision.storedPendingLatest = true;
        decision.storedFinalEligible = finalEligible(revision);
        decision.requestId = makeRequestId(revision);
        decision.reason = decision.storedFinalEligible
            ? QStringLiteral("translation_final_eligible_stored")
            : QStringLiteral("translation_pending_latest_supersedes_active");
    }
    else
    {
        decision.ignored = true;
        decision.reason = QStringLiteral("translation_coalesced_pending_latest");
    }
    logDispatchDecision(decision);
    return decision;
}

SchedulerAdvance ProgressiveTranslationScheduler::observeTerminal(const TranslationTerminalMeta &meta,
                                                                  const TranslationTerminalOutcome outcome)
{
    SchedulerAdvance advance;
    advance.previousRequestId = meta.requestId;
    advance.utteranceId = meta.utteranceId;

    auto it = m_states.find(meta.utteranceId);
    if (it == m_states.end())
    {
        advance.nonActiveTerminal = true;
        advance.reason = QStringLiteral("translation_terminal_ignored_non_active");
        return advance;
    }

    State &state = *it;
    if (rememberBounded(state.lastTerminalRequestIds, meta.requestId))
    {
        advance.duplicateTerminal = true;
        advance.reason = QStringLiteral("translation_terminal_duplicate_ignored");
        return advance;
    }

    advance.hadPendingLatest = state.pending;
    advance.hadPendingFinal = state.pending && finalEligible(state.pendingRevision);

    if (!state.active || state.activeRequestId.compare(meta.requestId, Qt::CaseInsensitive) != 0)
    {
        advance.nonActiveTerminal = true;
        advance.reason = QStringLiteral("translation_terminal_ignored_non_active");
        return advance;
    }

    const ProgressiveSourceRevision completedRevision = state.activeRevision;
    state.active = false;
    state.activeRequestId.clear();

    if (outcome == TranslationTerminalOutcome::CompletedFresh)
    {
        state.latestDisplayedSequenceId = qMax(state.latestDisplayedSequenceId, meta.sourceSequenceId);
        state.latestDisplayedRevision = qMax(state.latestDisplayedRevision, meta.sourceRevision);
    }

    if (!state.pending)
    {
        advance.reason = QStringLiteral("translation_no_pending_after_terminal");
        return advance;
    }

    const ProgressiveSourceRevision pending = state.pendingRevision;
    const QString pendingRequestId = makeRequestId(pending);
    if (state.lastDispatchedRequestIds.contains(pendingRequestId)
        || !materiallyExpandsCoverage(pending, completedRevision))
    {
        state.pending = false;
        advance.reason = QStringLiteral("translation_source_not_material_expansion");
        if (PipelineDiagnostics::duplicateTextAuditEnabled())
        {
            QJsonObject fields;
            fields.insert(QStringLiteral("utterance_id"), meta.utteranceId);
            fields.insert(QStringLiteral("source_unit_id"), meta.sourceUnitId);
            fields.insert(QStringLiteral("source_revision"), pending.sourceRevision);
            fields.insert(QStringLiteral("source_maturity"), pending.sourceMaturity);
            fields.insert(QStringLiteral("translation_request_id"), pendingRequestId);
            fields.insert(QStringLiteral("request_id"), pendingRequestId);
            fields.insert(QStringLiteral("request_kind"), pending.requestKind);
            fields.insert(QStringLiteral("decision"), QStringLiteral("ignore"));
            fields.insert(QStringLiteral("reason"), advance.reason);
            fields.insert(QStringLiteral("active_request_id"), state.activeRequestId);
            fields.insert(QStringLiteral("latest_requested_revision"), state.latestRequestedRevision);
            fields.insert(QStringLiteral("pending_latest_revision"), pending.sourceRevision);
            fields.insert(QStringLiteral("pending_final_revision"), finalEligible(pending) ? pending.sourceRevision : -1);
            fields.insert(QStringLiteral("already_dispatched_same_revision"),
                          state.lastDispatchedRequestIds.contains(pendingRequestId, Qt::CaseInsensitive));
            PipelineDiagnostics::addDuplicateAuditTextFields(&fields, QStringLiteral("text"), pending.sourceText);
            PipelineDiagnostics::logDuplicateTextEvent(QStringLiteral("TRANSLATION_SCHEDULER_DISPATCH_DECISION"), fields);
        }
        return advance;
    }

    state.pending = false;
    state.active = true;
    state.activeRevision = pending;
    state.activeRequestId = pendingRequestId;
    markDispatched(state, pending, pendingRequestId);

    advance.shouldDispatch = true;
    advance.dispatchedFinal = finalEligible(pending);
    advance.nextRequestId = pendingRequestId;
    advance.nextSourceText = pending.sourceText;
    advance.nextSourceRevision = pending.sourceRevision;
    advance.nextSourceSequenceId = pending.sourceSequenceId;
    advance.reason = advance.dispatchedFinal
        ? QStringLiteral("translation_pending_final_after_terminal")
        : QStringLiteral("translation_scheduler_pending_after_active");
    if (PipelineDiagnostics::duplicateTextAuditEnabled())
    {
        QJsonObject fields;
        fields.insert(QStringLiteral("utterance_id"), meta.utteranceId);
        fields.insert(QStringLiteral("source_unit_id"), meta.sourceUnitId);
        fields.insert(QStringLiteral("source_revision"), pending.sourceRevision);
        fields.insert(QStringLiteral("source_maturity"), pending.sourceMaturity);
        fields.insert(QStringLiteral("translation_request_id"), pendingRequestId);
        fields.insert(QStringLiteral("request_id"), pendingRequestId);
        fields.insert(QStringLiteral("request_kind"), pending.requestKind);
        fields.insert(QStringLiteral("decision"), QStringLiteral("dispatch"));
        fields.insert(QStringLiteral("reason"), advance.reason);
        fields.insert(QStringLiteral("active_request_id"), state.activeRequestId);
        fields.insert(QStringLiteral("latest_requested_revision"), state.latestRequestedRevision);
        fields.insert(QStringLiteral("pending_latest_revision"), -1);
        fields.insert(QStringLiteral("pending_final_revision"), -1);
        fields.insert(QStringLiteral("already_dispatched_same_revision"), false);
        PipelineDiagnostics::addDuplicateAuditTextFields(&fields, QStringLiteral("text"), pending.sourceText);
        PipelineDiagnostics::logDuplicateTextEvent(QStringLiteral("TRANSLATION_SCHEDULER_DISPATCH_DECISION"), fields);
    }
    return advance;
}

ProgressiveTranslationResultDecision ProgressiveTranslationScheduler::observeResult(const QString &utteranceId,
                                                                                    const QString &requestId,
                                                                                    const qint64 sourceSequenceId,
                                                                                    const int sourceRevision)
{
    ProgressiveTranslationResultDecision decision;
    TranslationTerminalMeta meta;
    meta.utteranceId = utteranceId;
    meta.requestId = requestId;
    meta.sourceSequenceId = sourceSequenceId;
    meta.sourceRevision = sourceRevision;
    const SchedulerAdvance advance = observeTerminal(meta, TranslationTerminalOutcome::CompletedFresh);
    if (advance.duplicateTerminal || advance.nonActiveTerminal)
    {
        decision.rejected = true;
        decision.reason = advance.reason;
        return decision;
    }
    decision.display = true;
    decision.reason = advance.shouldDispatch
        ? QStringLiteral("translation_scheduler_pending_after_active")
        : QStringLiteral("translation_scheduler_idle");
    if (advance.shouldDispatch)
    {
        decision.dispatchPendingLatest = true;
        decision.pendingRequestId = advance.nextRequestId;
        decision.pendingSourceText = advance.nextSourceText;
        decision.pendingSourceSequenceId = advance.nextSourceSequenceId;
        decision.pendingSourceRevision = advance.nextSourceRevision;
    }
    return decision;
}

void ProgressiveTranslationScheduler::reset()
{
    m_states.clear();
}

QString ProgressiveTranslationScheduler::makeRequestId(const ProgressiveSourceRevision &revision)
{
    return QStringLiteral("prog:%1:rev:%2").arg(revision.utteranceId,
                                                QString::number(revision.sourceRevision > 0
                                                    ? revision.sourceRevision
                                                    : revision.sourceSequenceId));
}

bool ProgressiveTranslationScheduler::newerThan(const ProgressiveSourceRevision &candidate,
                                                const ProgressiveSourceRevision &previous)
{
    if (candidate.sourceSequenceId != previous.sourceSequenceId)
    {
        return candidate.sourceSequenceId > previous.sourceSequenceId;
    }
    return candidate.sourceRevision > previous.sourceRevision;
}

bool ProgressiveTranslationScheduler::materiallyFuller(const ProgressiveSourceRevision &candidate,
                                                       const ProgressiveSourceRevision &previous)
{
    return materiallyExpandsCoverage(candidate, previous);
}

bool ProgressiveTranslationScheduler::materiallyExpandsCoverage(const ProgressiveSourceRevision &candidate,
                                                               const ProgressiveSourceRevision &previous)
{
    const QString previousNormalized = ProgressiveUtteranceAccumulator::normalizeSource(previous.normalizedSourceText);
    const QString candidateNormalized = ProgressiveUtteranceAccumulator::normalizeSource(candidate.normalizedSourceText);
    if (previousNormalized == candidateNormalized)
    {
        return finalEligible(candidate) && !finalEligible(previous);
    }
    if (finalEligible(candidate) && !finalEligible(previous))
    {
        return true;
    }
    const QStringList previousWords = meaningfulWords(previous.sourceText.isEmpty()
        ? previous.normalizedSourceText
        : previous.sourceText);
    const QStringList candidateWords = meaningfulWords(candidate.sourceText.isEmpty()
        ? candidate.normalizedSourceText
        : candidate.sourceText);
    if (previousWords == candidateWords)
    {
        return false;
    }
    if (candidateNormalized.size() >= previousNormalized.size() + 12)
    {
        return true;
    }
    if (previousNormalized.size() > 0
        && candidateNormalized.size() * 100 >= previousNormalized.size() * 125)
    {
        return true;
    }
    if (candidateWords.size() > previousWords.size())
    {
        return true;
    }
    if (hasIncompleteMarker(previous.sourceText) && newerThan(candidate, previous))
    {
        return true;
    }
    if (!hasSentenceCompletion(previous.sourceText) && hasSentenceCompletion(candidate.sourceText))
    {
        return true;
    }
    if (ProgressiveUtteranceAccumulator::materiallyExtendsSource(previousNormalized, candidateNormalized))
    {
        return true;
    }
    if (ProgressiveUtteranceAccumulator::likelySameUtterance(previousNormalized,
                                                            candidateNormalized,
                                                            LiveTranslationSourceKind::Unknown))
    {
        return true;
    }
    return candidateNormalized.size() >= qMax(4, previousNormalized.size() / 2);
}

bool ProgressiveTranslationScheduler::finalEligible(const ProgressiveSourceRevision &revision)
{
    if (revision.finalSource)
    {
        return true;
    }
    const QString maturity = revision.sourceMaturity.trimmed().toCaseFolded();
    const QString kind = revision.requestKind.trimmed().toCaseFolded();
    return maturity.contains(QStringLiteral("final"))
        || maturity.contains(QStringLiteral("mature"))
        || kind.contains(QStringLiteral("final"))
        || kind.contains(QStringLiteral("mature"));
}

bool ProgressiveTranslationScheduler::rememberBounded(QStringList &values, const QString &value, const int limit)
{
    const QString key = value.trimmed();
    if (key.isEmpty())
    {
        return false;
    }
    if (values.contains(key, Qt::CaseInsensitive))
    {
        return true;
    }
    values.append(key);
    while (values.size() > limit)
    {
        values.removeFirst();
    }
    return false;
}

void ProgressiveTranslationScheduler::markDispatched(State &state,
                                                     const ProgressiveSourceRevision &revision,
                                                     const QString &requestId)
{
    rememberBounded(state.lastDispatchedRequestIds, requestId);
    state.latestRequestedSequenceId = qMax(state.latestRequestedSequenceId, revision.sourceSequenceId);
    state.latestRequestedRevision = qMax(state.latestRequestedRevision, revision.sourceRevision);
    state.latestRequestedNormalizedText =
        ProgressiveUtteranceAccumulator::normalizeSource(revision.normalizedSourceText);
}

QString ProgressiveTranslationScheduler::terminalOutcomeName(const TranslationTerminalOutcome outcome)
{
    switch (outcome)
    {
    case TranslationTerminalOutcome::CompletedFresh:
        return QStringLiteral("CompletedFresh");
    case TranslationTerminalOutcome::SupersededByNewerSource:
        return QStringLiteral("SupersededByNewerSource");
    case TranslationTerminalOutcome::TimedOut:
        return QStringLiteral("TimedOut");
    case TranslationTerminalOutcome::ProviderError:
        return QStringLiteral("ProviderError");
    case TranslationTerminalOutcome::Cancelled:
        return QStringLiteral("Cancelled");
    case TranslationTerminalOutcome::EmptyOrInvalidResult:
        return QStringLiteral("EmptyOrInvalidResult");
    case TranslationTerminalOutcome::IncompleteProviderResult:
        return QStringLiteral("IncompleteProviderResult");
    }
    return QStringLiteral("Unknown");
}
