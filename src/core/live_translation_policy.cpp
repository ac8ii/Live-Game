#include "core/live_translation_policy.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QRegularExpression>
#include <QSet>

#include "core/pipeline_diagnostics.h"
#include "core/utility.h"

namespace
{

qint64 sourceSequenceFor(const SttResult &result)
{
    if (result.sourceSequenceId > 0)
    {
        return result.sourceSequenceId;
    }
    if (result.windowSequenceId > 0)
    {
        return result.windowSequenceId;
    }
    return result.segmentRevision;
}

qint64 sourceSequenceFor(const TranslationRequest &request)
{
    if (request.sourceSequenceId > 0)
    {
        return request.sourceSequenceId;
    }
    if (request.firstSourceSequenceId > 0)
    {
        return request.firstSourceSequenceId;
    }
    return request.chainSequence;
}

qint64 sourceSequenceFor(const TranslationResult &result)
{
    if (result.sourceSequenceId > 0)
    {
        return result.sourceSequenceId;
    }
    if (result.firstSourceSequenceId > 0)
    {
        return result.firstSourceSequenceId;
    }
    return result.chainSequence;
}

qint64 speechStartFor(const SttResult &result, const qint64 fallbackMs)
{
    if (result.segmentOpenedAtMs > 0)
    {
        return result.segmentOpenedAtMs;
    }
    if (result.windowStartMs > 0)
    {
        return result.windowStartMs;
    }
    return fallbackMs;
}

QString speechEpochSubtitleUnitId(const QString &phraseId)
{
    const QString phrase = phraseId.trimmed();
    if (phrase.isEmpty())
    {
        return QString();
    }
    return phrase.startsWith(QStringLiteral("speech-epoch:"), Qt::CaseInsensitive)
        ? phrase
        : QStringLiteral("speech-epoch:%1").arg(phrase);
}

bool isFillerOnly(const QString &normalized)
{
    const QStringList words = normalized.split(QLatin1Char(' '), Qt::SkipEmptyParts);
    if (words.isEmpty())
    {
        return true;
    }
    static const QSet<QString> fillers{
        QStringLiteral("uh"),
        QStringLiteral("um"),
        QStringLiteral("umm"),
        QStringLiteral("er"),
        QStringLiteral("ah"),
        QStringLiteral("hmm")
    };
    for (const QString &word : words)
    {
        if (!fillers.contains(word))
        {
            return false;
        }
    }
    return true;
}

bool hasLetter(const QString &text)
{
    for (const QChar ch : text)
    {
        if (ch.isLetter())
        {
            return true;
        }
    }
    return false;
}

bool hasVowelLikeLetter(const QString &normalized)
{
    static const QRegularExpression vowelPattern(QStringLiteral("[aeiouyAEIOUY]"));
    return vowelPattern.match(normalized).hasMatch();
}

bool isExplicitSoundText(const QString &normalized)
{
    static const QSet<QString> sounds{
        QStringLiteral("noise"),
        QStringLiteral("background noise"),
        QStringLiteral("static"),
        QStringLiteral("silence"),
        QStringLiteral("inaudible"),
        QStringLiteral("music"),
        QStringLiteral("background music"),
        QStringLiteral("scratch"),
        QStringLiteral("scratching"),
        QStringLiteral("click"),
        QStringLiteral("clicking"),
        QStringLiteral("keyboard"),
        QStringLiteral("keyboard noise"),
        QStringLiteral("beep"),
        QStringLiteral("boom"),
        QStringLiteral("thud")
    };
    if (sounds.contains(normalized))
    {
        return true;
    }
    static const QRegularExpression wrapped(
        QStringLiteral("^\\s*[\\[(]\\s*(?:noise|background noise|static|silence|inaudible|music|background music|scratch|scratching|click|clicking|keyboard|keyboard noise|beep|boom|thud)\\s*[\\])]\\s*$"),
        QRegularExpression::CaseInsensitiveOption);
    return wrapped.match(normalized).hasMatch();
}

QString punctuationInsensitiveSource(const QString &text)
{
    QString normalized = LiveTranslationPolicy::normalizedSourceText(text).toCaseFolded();
    normalized.replace(QRegularExpression(QStringLiteral("[^\\p{L}\\p{N}']+")), QStringLiteral(" "));
    normalized.replace(QRegularExpression(QStringLiteral("\\s+")), QStringLiteral(" "));
    return normalized.trimmed();
}

QStringList sourceWords(const QString &text)
{
    return punctuationInsensitiveSource(text).split(QLatin1Char(' '), Qt::SkipEmptyParts);
}

bool hasSharedPrefixCore(const QStringList &previousWords, const QStringList &candidateWords)
{
    if (previousWords.isEmpty() || candidateWords.isEmpty())
    {
        return false;
    }
    const int required = qMin(previousWords.size(), qMin(candidateWords.size(), 3));
    for (int index = 0; index < required; ++index)
    {
        if (previousWords.at(index) != candidateWords.at(index))
        {
            return false;
        }
    }
    return true;
}

int sharedMeaningfulWordCount(const QStringList &previousWords, const QStringList &candidateWords)
{
    int shared = 0;
    for (const QString &word : previousWords)
    {
        if (word.size() < 3)
        {
            continue;
        }
        if (candidateWords.contains(word))
        {
            ++shared;
        }
    }
    return shared;
}

bool hasRepeatedSymbolDominance(const QString &text)
{
    int lettersOrNumbers = 0;
    int symbols = 0;
    int repeatedRuns = 0;
    QChar previous;
    int runLength = 0;
    for (const QChar ch : text)
    {
        if (ch.isLetterOrNumber())
        {
            ++lettersOrNumbers;
        }
        else if (!ch.isSpace())
        {
            ++symbols;
        }
        if (ch == previous)
        {
            ++runLength;
            if (runLength == 4)
            {
                ++repeatedRuns;
            }
        }
        else
        {
            previous = ch;
            runLength = 1;
        }
    }
    return (symbols >= 4 && symbols > lettersOrNumbers) || repeatedRuns > 0;
}

} // namespace

LiveTranslationPolicy::LiveTranslationPolicy() = default;

void LiveTranslationPolicy::reset()
{
    m_phrases.clear();
    m_phraseByRequestId.clear();
}

const LiveTranslationPolicy::Budgets &LiveTranslationPolicy::budgets() const
{
    return m_budgets;
}

LiveTranslationSourceDecision LiveTranslationPolicy::observeSource(const LiveTranslationSourceInput &input)
{
    LiveTranslationSourceDecision decision;
    const QString phraseId = phraseIdFor(input);
    const QString sourceUnitId = sourceUnitIdFor(input, phraseId);
    const QString sourceGateUnitId = input.sourceUnitId.trimmed().isEmpty()
        ? input.stt.sourceGateUnitId.trimmed()
        : input.sourceUnitId.trimmed();
    const QString normalized = normalizedSourceText(input.sourceText);
    const qint64 nowMs = input.observedAtMs > 0 ? input.observedAtMs : input.stt.completedAtMs;
    const qint64 observedAtMs = nowMs > 0 ? nowMs : QDateTime::currentMSecsSinceEpoch();

    decision.phraseId = phraseId;
    decision.sourceUnitId = sourceUnitId;
    decision.sourceGateUnitId = sourceGateUnitId;
    decision.normalizedSource = normalized;
    decision.sourceKind = inferSourceKind(input);
    decision.sourceLength = normalized.size();

    PhraseState &phrase = stateForPhrase(phraseId, sourceUnitId);
    decision.previousVisibleFinalLength = phrase.final.visibleSourceLength;
    PipelineDiagnostics::logEvent(QStringLiteral("subtitle_unit_assigned"),
                                  {
                                      {QStringLiteral("phrase_id"), phraseId},
                                      {QStringLiteral("source_unit_id"), sourceUnitId},
                                      {QStringLiteral("source_gate_unit_id"), sourceGateUnitId},
                                      {QStringLiteral("sequence_id"), QString::number(sourceSequenceFor(input.stt))}
                                  });
    phrase.state = LiveTranslationPolicyState::Read;
    if (phrase.speechStartMs <= 0)
    {
        phrase.speechStartMs = speechStartFor(input.stt, observedAtMs);
    }
    phrase.latestSourceAvailableMs = observedAtMs;
    phrase.newestSourceSequenceId = qMax(phrase.newestSourceSequenceId, sourceSequenceFor(input.stt));
    phrase.newestRevision = qMax(phrase.newestRevision, input.stt.segmentRevision);

    QString noiseReason;
    if (normalized.isEmpty())
    {
        noiseReason = QStringLiteral("empty_source");
    }
    else if (!input.dialogueAllowed)
    {
        noiseReason = input.dialogueReasons.isEmpty()
            ? QStringLiteral("dialogue_classifier_rejected")
            : input.dialogueReasons.join(QLatin1Char('|'));
    }
    else if (isObviousNoise(normalized, input.stt, &noiseReason))
    {
    }

    if (!noiseReason.isEmpty())
    {
        phrase.state = LiveTranslationPolicyState::Drop;
        phrase.dropped = true;
        phrase.dropReason = noiseReason;
        decision.state = phrase.state;
        decision.reason = noiseReason;
        PipelineDiagnostics::logEvent(QStringLiteral("noise_rejected_before_translation"),
                                      {
                                          {QStringLiteral("phrase_id"), phraseId},
                                          {QStringLiteral("source_unit_id"), sourceUnitId},
                                          {QStringLiteral("sequence_id"), QString::number(sourceSequenceFor(input.stt))},
                                          {QStringLiteral("source_text_length"), normalized.size()},
                                          {QStringLiteral("reason"), noiseReason},
                                          {QStringLiteral("dialogue_class"), input.dialogueClass}
                                      });
        return decision;
    }

    const QString hash = sourceHash(normalized);
    const qint64 sourceSequence = sourceSequenceFor(input.stt);
    const int sourceRevision = input.stt.segmentRevision;
    const LiveTranslationSourceKind sourceKind = decision.sourceKind;
    const bool staleAgainstVisibleFinal = input.finalSource
        && phrase.final.visible
        && !isSameOrNewerSource(sourceSequence,
                                sourceRevision,
                                phrase.final.visibleSourceSequenceId,
                                phrase.final.visibleRevision);
    const bool staleAgainstNewest = input.finalSource
        && phrase.newestSourceSequenceId > 0
        && sourceSequence > 0
        && sourceSequence < phrase.newestSourceSequenceId
        && !isAssemblerLikeSource(sourceKind);
    if (staleAgainstVisibleFinal || staleAgainstNewest)
    {
        decision.state = LiveTranslationPolicyState::StaleIgnore;
        decision.reason = QStringLiteral("stale_final_sequence_blocked");
        PipelineDiagnostics::logEvent(QStringLiteral("live_translation_source_blocked"),
                                      {
                                          {QStringLiteral("phrase_id"), phraseId},
                                          {QStringLiteral("source_unit_id"), sourceUnitId},
                                          {QStringLiteral("sequence_id"), QString::number(sourceSequence)},
                                          {QStringLiteral("source_revision"), QString::number(sourceRevision)},
                                          {QStringLiteral("source_kind"), sourceKindName(sourceKind)},
                                          {QStringLiteral("source_text_length"), normalized.size()},
                                          {QStringLiteral("previous_visible_final_length"), phrase.final.visibleSourceLength},
                                          {QStringLiteral("reason"), decision.reason}
                                      });
        return decision;
    }

    phrase.latestSource = normalized;
    phrase.latestSourceHash = hash;
    phrase.newestSourceSequenceId = qMax(phrase.newestSourceSequenceId, sourceSequence);
    phrase.newestRevision = qMax(phrase.newestRevision, sourceRevision);
    decision.accepted = true;
    auto makeWorkItem = [&](const LiveTranslationLane lane, const QString &reason) {
        LiveTranslationWorkItem item;
        item.lane = lane;
        item.preview = lane == LiveTranslationLane::Preview;
        item.finalRequest = lane == LiveTranslationLane::Final;
        item.phraseId = phraseId;
        item.sourceUnitId = sourceUnitId;
        item.sourceGateUnitId = sourceGateUnitId;
        item.sourceText = normalized;
        item.normalizedSource = normalized;
        item.sourceSequenceId = sourceSequence;
        item.sourceRevision = sourceRevision;
        item.reason = reason;
        item.requestId = QStringLiteral("ltp:%1:%2:%3:%4")
                             .arg(lane == LiveTranslationLane::Preview ? QStringLiteral("preview") : QStringLiteral("final"),
                                  phraseId,
                                  QString::number(item.sourceSequenceId > 0 ? item.sourceSequenceId : input.stt.windowSequenceId),
                                  QString::number(item.sourceRevision));
        PipelineDiagnostics::logEvent(lane == LiveTranslationLane::Preview
                                          ? QStringLiteral("preview_bound_to_subtitle_unit")
                                          : QStringLiteral("final_bound_to_subtitle_unit"),
                                      {
                                          {QStringLiteral("phrase_id"), phraseId},
                                          {QStringLiteral("source_unit_id"), sourceUnitId},
                                          {QStringLiteral("source_gate_unit_id"), sourceGateUnitId},
                                          {QStringLiteral("request_id"), item.requestId},
                                          {QStringLiteral("sequence_id"), QString::number(item.sourceSequenceId)},
                                          {QStringLiteral("source_revision"), QString::number(item.sourceRevision)},
                                          {QStringLiteral("reason"), reason}
                                      });
        return item;
    };

    const int words = wordCount(normalized);
    const bool shortCommand = isShortCommand(normalized);
    const bool semantic = hasSemanticBoundary(normalized);
    const qint64 phraseAgeMs = qMax<qint64>(0, observedAtMs - phrase.speechStartMs);
    const bool duplicatePreviewSource = phrase.preview.lastRequestedSourceHash == hash;
    const bool duplicateFinalRequestedSource = phrase.final.lastRequestedSourceHash == hash;
    const bool exactVisibleFinalDuplicate = phrase.final.visible && phrase.final.visibleSourceHash == hash;
    const bool punctuationOnlyVisibleDuplicate = phrase.final.visible
        && !exactVisibleFinalDuplicate
        && isPunctuationOnlyDuplicate(phrase.final.visibleNormalizedSource, normalized);
    QString fullerFinalReason;
    const bool materiallyFullerVisibleFinal = phrase.final.visible
        && isMateriallyFullerFinal(phrase.final.visibleNormalizedSource, normalized, sourceKind, &fullerFinalReason)
        && isSameOrNewerSource(sourceSequence,
                               sourceRevision,
                               phrase.final.visibleSourceSequenceId,
                               phrase.final.visibleRevision);
    QString activeFullerReason;
    const bool materiallyFullerActiveFinal = phrase.final.requestInFlight
        && isProgressiveContinuationCandidate(phrase.final.activeNormalizedSource, normalized, sourceKind, &activeFullerReason)
        && isSameOrNewerSource(sourceSequence,
                               sourceRevision,
                               phrase.final.activeSourceSequenceId,
                               phrase.final.activeRevision);

    const bool shortCommandPreview = shortCommand && !input.finalSource && input.stt.rollingWindow;
    if (!shortCommandPreview
        && (input.finalSource || phraseAgeMs >= m_budgets.maxPhraseDurationMs || shortCommand))
    {
        QString finalReason = shortCommand ? QStringLiteral("final_first_visible_due")
            : input.finalSource ? QStringLiteral("final_first_visible_due")
            : QStringLiteral("max_phrase_duration");
        bool finalDue = false;
        if (exactVisibleFinalDuplicate || duplicateFinalRequestedSource)
        {
            decision.reason = QStringLiteral("duplicate_exact_final_blocked");
        }
        else if (punctuationOnlyVisibleDuplicate)
        {
            decision.reason = QStringLiteral("duplicate_punctuation_only_blocked");
        }
        else if (phrase.final.visible)
        {
            if (materiallyFullerVisibleFinal)
            {
                finalDue = true;
                finalReason = isAssemblerLikeSource(sourceKind)
                    ? QStringLiteral("assembler_fuller_final_due")
                    : fullerFinalReason;
            }
            else
            {
                decision.reason = QStringLiteral("unrelated_same_lane_final_blocked");
            }
        }
        else if (phrase.final.requestInFlight)
        {
            if (materiallyFullerActiveFinal)
            {
                finalDue = true;
                finalReason = QStringLiteral("final_extension_supersedes_inflight");
            }
            else
            {
                decision.reason = duplicateFinalRequestedSource
                    ? QStringLiteral("duplicate_exact_final_blocked")
                    : QStringLiteral("lane_request_already_in_flight");
            }
        }
        else if (!duplicateFinalRequestedSource)
        {
            finalDue = true;
        }
        else
        {
            decision.reason = QStringLiteral("duplicate_exact_final_blocked");
        }

        decision.shouldRequestFinal = finalDue;
        decision.state = decision.shouldRequestFinal ? LiveTranslationPolicyState::Final : LiveTranslationPolicyState::Wait;
        if (decision.shouldRequestFinal)
        {
            decision.reason = finalReason;
            decision.workItems.append(makeWorkItem(LiveTranslationLane::Final, decision.reason));
        }
        phrase.state = decision.state;
    }
    else if ((shortCommandPreview || words >= 3 || semantic || phraseAgeMs >= m_budgets.previewDurationThresholdMs)
             && !duplicatePreviewSource
             && !phrase.preview.requestInFlight
             && !phrase.final.visible)
    {
        decision.shouldRequestPreview = true;
        decision.state = LiveTranslationPolicyState::Preview;
        decision.reason = shortCommandPreview ? QStringLiteral("command_preview")
                         : semantic ? QStringLiteral("semantic_boundary_preview")
                         : words >= 3 ? QStringLiteral("stable_word_count_preview")
                         : QStringLiteral("duration_threshold_preview");
        decision.workItems.append(makeWorkItem(LiveTranslationLane::Preview, decision.reason));
        phrase.state = decision.state;
    }
    else
    {
        decision.state = LiveTranslationPolicyState::Wait;
        decision.reason = duplicatePreviewSource || duplicateFinalRequestedSource
            ? QStringLiteral("duplicate_exact_final_blocked")
            : QStringLiteral("waiting_for_stable_boundary");
        phrase.state = decision.state;
    }

    if ((decision.reason == QStringLiteral("duplicate_exact_final_blocked")
         || decision.reason == QStringLiteral("duplicate_punctuation_only_blocked")
         || decision.reason == QStringLiteral("unrelated_same_lane_final_blocked"))
        && decision.workItems.isEmpty())
    {
        PipelineDiagnostics::logEvent(QStringLiteral("duplicate_same_unit_source_suppressed"),
                                      {
                                          {QStringLiteral("phrase_id"), phraseId},
                                          {QStringLiteral("source_unit_id"), sourceUnitId},
                                          {QStringLiteral("source_gate_unit_id"), sourceGateUnitId},
                                          {QStringLiteral("sequence_id"), QString::number(sourceSequenceFor(input.stt))},
                                          {QStringLiteral("source_kind"), sourceKindName(sourceKind)},
                                          {QStringLiteral("source_text_length"), normalized.size()},
                                          {QStringLiteral("previous_visible_final_length"), phrase.final.visibleSourceLength},
                                          {QStringLiteral("reason"), decision.reason}
                                      });
    }

    PipelineDiagnostics::logEvent(QStringLiteral("live_phrase_update"),
                                  {
                                      {QStringLiteral("phrase_id"), phraseId},
                                      {QStringLiteral("source_unit_id"), sourceUnitId},
                                      {QStringLiteral("sequence_id"), QString::number(sourceSequenceFor(input.stt))},
                                      {QStringLiteral("source_text_length"), normalized.size()},
                                      {QStringLiteral("previous_visible_final_length"), phrase.final.visibleSourceLength},
                                      {QStringLiteral("state"), stateName(decision.state)},
                                      {QStringLiteral("source_kind"), sourceKindName(sourceKind)},
                                      {QStringLiteral("reason"), decision.reason},
                                      {QStringLiteral("preview_due"), decision.shouldRequestPreview},
                                      {QStringLiteral("final_due"), decision.shouldRequestFinal},
                                      {QStringLiteral("phrase_age_ms"), QString::number(phraseAgeMs)}
                                  });
    return decision;
}

LiveTranslationRequestDecision LiveTranslationPolicy::registerRequest(const TranslationRequest &request)
{
    LiveTranslationRequestDecision decision;
    const QString phraseId = request.speechEpochId.trimmed().isEmpty()
        ? (request.logicalRequestId.trimmed().isEmpty() ? request.requestId.trimmed() : request.logicalRequestId.trimmed())
        : request.speechEpochId.trimmed();
    const QString sourceUnitId = request.subtitleUnitId.trimmed().isEmpty()
        ? phraseId
        : request.subtitleUnitId.trimmed();
    PhraseState &phrase = stateForPhrase(phraseId, sourceUnitId);
    const LiveTranslationLane lane = laneFor(request);
    LaneState &laneState = lane == LiveTranslationLane::Preview ? phrase.preview : phrase.final;
    const QString normalized = normalizedSourceText(request.sourceChunkTexts.isEmpty()
                                                        ? request.preparedText
                                                        : request.sourceChunkTexts.join(QLatin1Char(' ')));
    const QString hash = sourceHash(normalized);
    const qint64 nowMs = request.createdAtMs > 0 ? request.createdAtMs : QDateTime::currentMSecsSinceEpoch();

    decision.phraseId = phraseId;
    decision.sourceUnitId = sourceUnitId;
    if (laneState.requestInFlight)
    {
        if (!hash.isEmpty() && hash == sourceHash(laneState.activeNormalizedSource))
        {
            decision.accepted = false;
            decision.duplicate = true;
            decision.reason = QStringLiteral("duplicate_exact_final_blocked");
            decision.state = LiveTranslationPolicyState::Wait;
            return decision;
        }
        if (isPunctuationOnlyDuplicate(laneState.activeNormalizedSource, normalized))
        {
            decision.accepted = false;
            decision.duplicate = true;
            decision.reason = QStringLiteral("duplicate_punctuation_only_blocked");
            decision.state = LiveTranslationPolicyState::Wait;
            return decision;
        }
        QString extensionReason;
        const bool canSupersedeInFlightFinal = lane == LiveTranslationLane::Final
            && !request.preview
            && !hash.isEmpty()
            && isSameOrNewerSource(sourceSequenceFor(request),
                                   request.sourceRevision,
                                   laneState.activeSourceSequenceId,
                                   laneState.activeRevision)
            && isProgressiveContinuationCandidate(laneState.activeNormalizedSource,
                                                  normalized,
                                                  request.commitKind.compare(QStringLiteral("mature"), Qt::CaseInsensitive) == 0
                                                      ? LiveTranslationSourceKind::MatureSource
                                                      : LiveTranslationSourceKind::RawFinal,
                                                  &extensionReason);
        if (!canSupersedeInFlightFinal)
        {
            decision.accepted = false;
            decision.duplicate = true;
            decision.reason = QStringLiteral("lane_request_already_in_flight");
            decision.state = LiveTranslationPolicyState::Wait;
            return decision;
        }

        PipelineDiagnostics::logEvent(QStringLiteral("final_request_superseded_inflight"),
                                      {
                                          {QStringLiteral("phrase_id"), phraseId},
                                          {QStringLiteral("source_unit_id"), sourceUnitId},
                                          {QStringLiteral("old_request_id"), laneState.activeRequestId},
                                          {QStringLiteral("new_request_id"), request.requestId},
                                          {QStringLiteral("old_sequence_id"), QString::number(laneState.activeSourceSequenceId)},
                                          {QStringLiteral("new_sequence_id"), QString::number(sourceSequenceFor(request))},
                                          {QStringLiteral("old_source_text_length"), laneState.activeSourceLength},
                                          {QStringLiteral("new_source_text_length"), normalized.size()},
                                          {QStringLiteral("reason"), extensionReason.isEmpty()
                                               ? QStringLiteral("translation_pending_latest_supersedes_active")
                                               : extensionReason}
                                      });
    }
    if (request.retryCount <= 0
        && !hash.isEmpty()
        && laneState.lastRequestedSourceHash == hash
        && laneState.lastRequestedAtMs > 0
        && (nowMs - laneState.lastRequestedAtMs) <= m_budgets.requestDuplicateWindowMs)
    {
        decision.accepted = false;
        decision.duplicate = true;
        decision.reason = QStringLiteral("duplicate_source_same_phrase_lane");
        decision.state = LiveTranslationPolicyState::Wait;
        return decision;
    }
    if (lane == LiveTranslationLane::Preview && phrase.final.visible)
    {
        decision.accepted = false;
        decision.stale = true;
        decision.reason = QStringLiteral("preview_after_final");
        decision.state = LiveTranslationPolicyState::StaleIgnore;
        return decision;
    }

    laneState.activeRequestId = request.requestId;
    laneState.activeNormalizedSource = normalized;
    laneState.activeSourceSequenceId = sourceSequenceFor(request);
    laneState.activeRevision = request.sourceRevision;
    laneState.activeSourceLength = normalized.size();
    laneState.lastRequestedAtMs = nowMs;
    laneState.lastRequestedSourceHash = hash;
    laneState.requestInFlight = true;
    if (request.retryCount <= 0)
    {
        laneState.retryCount = 0;
    }
    rememberRequest(request.requestId, phraseId);

    phrase.state = lane == LiveTranslationLane::Preview ? LiveTranslationPolicyState::Preview : LiveTranslationPolicyState::Final;
    decision.accepted = true;
    decision.reason = lane == LiveTranslationLane::Preview ? QStringLiteral("preview_request_registered") : QStringLiteral("final_request_registered");
    decision.state = phrase.state;
    PipelineDiagnostics::logEvent(lane == LiveTranslationLane::Preview
                                      ? QStringLiteral("preview_request_started")
                                      : QStringLiteral("final_request_started"),
                                  {
                                      {QStringLiteral("phrase_id"), phraseId},
                                      {QStringLiteral("source_unit_id"), sourceUnitId},
                                      {QStringLiteral("request_id"), request.requestId},
                                      {QStringLiteral("sequence_id"), QString::number(laneState.activeSourceSequenceId)},
                                      {QStringLiteral("source_text_length"), normalized.size()},
                                      {QStringLiteral("reason"), decision.reason}
                                  });
    return decision;
}

LiveTranslationResultDecision LiveTranslationPolicy::observeResult(const TranslationResult &result)
{
    LiveTranslationResultDecision decision;
    PhraseState *phrase = stateForRequest(result.requestId);
    if (phrase == nullptr)
    {
        decision.state = LiveTranslationPolicyState::StaleIgnore;
        decision.stale = true;
        decision.reason = QStringLiteral("unknown_request");
        return decision;
    }

    const LiveTranslationLane lane = laneFor(result);
    LaneState &laneState = lane == LiveTranslationLane::Preview ? phrase->preview : phrase->final;
    decision.phraseId = phrase->phraseId;
    decision.sourceUnitId = phrase->sourceUnitId;

    if (!requestMatchesLane(result, laneState))
    {
        decision.state = LiveTranslationPolicyState::StaleIgnore;
        decision.stale = true;
        decision.reason = QStringLiteral("translation_result_rejected_superseded_by_newer_source");
    }
    else if (!sameOrNewer(result, laneState))
    {
        decision.state = LiveTranslationPolicyState::StaleIgnore;
        decision.stale = true;
        decision.reason = QStringLiteral("older_than_active_lane_source");
    }
    else if (lane == LiveTranslationLane::Preview && phrase->finalVisible)
    {
        decision.state = LiveTranslationPolicyState::StaleIgnore;
        decision.stale = true;
        decision.reason = QStringLiteral("preview_after_visible_final");
    }
    else if (!result.success)
    {
        decision.state = lane == LiveTranslationLane::Preview
            ? LiveTranslationPolicyState::Preview
            : LiveTranslationPolicyState::Final;
        decision.acceptedForDisplay = false;
        decision.finalFailureKeepsPreview = lane == LiveTranslationLane::Final && phrase->previewVisible;
        decision.retryAllowed = isRetryableFailure(result) && laneState.retryCount < 1;
        decision.reason = result.error.trimmed().isEmpty() ? QStringLiteral("translation_failed") : result.error.trimmed();
        if (decision.retryAllowed)
        {
            ++laneState.retryCount;
        }
    }
    else
    {
        decision.state = lane == LiveTranslationLane::Preview
            ? LiveTranslationPolicyState::Preview
            : LiveTranslationPolicyState::Final;
        decision.acceptedForDisplay = true;
        decision.reason = lane == LiveTranslationLane::Preview
            ? QStringLiteral("preview_result_displayable")
            : QStringLiteral("final_result_displayable");
    }

    if (decision.stale)
    {
        PipelineDiagnostics::logEvent(QStringLiteral("stale_translation_ignored"),
                                      {
                                          {QStringLiteral("phrase_id"), phrase->phraseId},
                                          {QStringLiteral("source_unit_id"), phrase->sourceUnitId},
                                          {QStringLiteral("request_id"), result.requestId},
                                          {QStringLiteral("sequence_id"), QString::number(sourceSequenceFor(result))},
                                          {QStringLiteral("reason"), decision.reason},
                                          {QStringLiteral("lane"), laneName(lane)}
                                      });
        PipelineDiagnostics::logEvent(QStringLiteral("stale_result_ignored"),
                                      {
                                          {QStringLiteral("phrase_id"), phrase->phraseId},
                                          {QStringLiteral("source_unit_id"), phrase->sourceUnitId},
                                          {QStringLiteral("request_id"), result.requestId},
                                          {QStringLiteral("sequence_id"), QString::number(sourceSequenceFor(result))},
                                          {QStringLiteral("reason"), decision.reason},
                                          {QStringLiteral("lane"), laneName(lane)}
                                      });
    }
    if (laneState.activeRequestId.compare(result.requestId, Qt::CaseInsensitive) == 0)
    {
        laneState.requestInFlight = false;
        laneState.activeRequestId.clear();
    }
    return decision;
}

void LiveTranslationPolicy::markDisplayed(const TranslationResult &result, const bool displayed, const qint64 displayedAtMs)
{
    PhraseState *phrase = stateForRequest(result.requestId);
    if (phrase == nullptr || !displayed)
    {
        return;
    }
    const LiveTranslationLane lane = laneFor(result);
    LaneState &laneState = lane == LiveTranslationLane::Preview ? phrase->preview : phrase->final;
    const bool finalSupersedesPreview = lane == LiveTranslationLane::Final && phrase->previewVisible;
    laneState.visible = true;
    if (lane == LiveTranslationLane::Preview)
    {
        phrase->previewVisible = true;
    }
    else
    {
        phrase->finalVisible = true;
        const QString visibleSource = normalizedSourceText(result.sourceChunkTexts.isEmpty()
                                                               ? laneState.activeNormalizedSource
                                                               : result.sourceChunkTexts.join(QLatin1Char(' ')));
        laneState.visibleNormalizedSource = visibleSource;
        laneState.visibleSourceHash = sourceHash(visibleSource);
        laneState.visibleSourceLength = visibleSource.size();
        laneState.visibleSourceSequenceId = sourceSequenceFor(result);
        laneState.visibleRevision = result.sourceRevision;
        phrase->preview.requestInFlight = false;
        phrase->preview.activeRequestId.clear();
    }

    const qint64 speechToDisplayMs = phrase->speechStartMs > 0 && displayedAtMs >= phrase->speechStartMs
        ? displayedAtMs - phrase->speechStartMs
        : -1;
    PipelineDiagnostics::logEvent(lane == LiveTranslationLane::Preview
                                      ? QStringLiteral("preview_displayed")
                                      : QStringLiteral("final_displayed"),
                                  {
                                      {QStringLiteral("phrase_id"), phrase->phraseId},
                                      {QStringLiteral("source_unit_id"), phrase->sourceUnitId},
                                      {QStringLiteral("request_id"), result.requestId},
                                      {QStringLiteral("sequence_id"), QString::number(sourceSequenceFor(result))},
                                      {QStringLiteral("source_text_length"), laneState.visibleSourceLength},
                                      {QStringLiteral("displayed_at_ms"), QString::number(displayedAtMs)},
                                      {QStringLiteral("speech_to_display_ms"), QString::number(speechToDisplayMs)}
                                  });
    if (finalSupersedesPreview)
    {
        PipelineDiagnostics::logEvent(QStringLiteral("final_superseded_preview_same_unit"),
                                      {
                                          {QStringLiteral("phrase_id"), phrase->phraseId},
                                          {QStringLiteral("source_unit_id"), phrase->sourceUnitId},
                                          {QStringLiteral("request_id"), result.requestId},
                                          {QStringLiteral("sequence_id"), QString::number(sourceSequenceFor(result))},
                                          {QStringLiteral("displayed_at_ms"), QString::number(displayedAtMs)}
                                      });
    }
}

QString LiveTranslationPolicy::stateName(const LiveTranslationPolicyState state)
{
    switch (state)
    {
    case LiveTranslationPolicyState::Read:
        return QStringLiteral("READ");
    case LiveTranslationPolicyState::Preview:
        return QStringLiteral("PREVIEW");
    case LiveTranslationPolicyState::Wait:
        return QStringLiteral("WAIT");
    case LiveTranslationPolicyState::Final:
        return QStringLiteral("FINAL");
    case LiveTranslationPolicyState::Drop:
        return QStringLiteral("DROP");
    case LiveTranslationPolicyState::StaleIgnore:
        return QStringLiteral("STALE_IGNORE");
    }
    return QStringLiteral("UNKNOWN");
}

QString LiveTranslationPolicy::laneName(const LiveTranslationLane lane)
{
    return lane == LiveTranslationLane::Preview ? QStringLiteral("preview") : QStringLiteral("final");
}

QString LiveTranslationPolicy::sourceKindName(const LiveTranslationSourceKind kind)
{
    switch (kind)
    {
    case LiveTranslationSourceKind::Preview:
        return QStringLiteral("preview");
    case LiveTranslationSourceKind::RawFinal:
        return QStringLiteral("raw_final");
    case LiveTranslationSourceKind::RollingFinal:
        return QStringLiteral("rolling_final");
    case LiveTranslationSourceKind::AssemblerFinal:
        return QStringLiteral("assembler_final");
    case LiveTranslationSourceKind::MatureSource:
        return QStringLiteral("mature_source");
    case LiveTranslationSourceKind::Unknown:
        break;
    }
    return QStringLiteral("unknown");
}

QString LiveTranslationPolicy::normalizedSourceText(const QString &text)
{
    QString normalized = Utility::normalizeDisplayText(text).normalized(QString::NormalizationForm_KC);
    normalized.replace(QRegularExpression(QStringLiteral("\\s+")), QStringLiteral(" "));
    return normalized.trimmed();
}

bool LiveTranslationPolicy::isShortCommand(const QString &text)
{
    const QString normalized = normalizedSourceText(text).toCaseFolded();
    static const QSet<QString> commands{
        QStringLiteral("help"),
        QStringLiteral("help me"),
        QStringLiteral("open the door"),
        QStringLiteral("stop"),
        QStringLiteral("run"),
        QStringLiteral("go"),
        QStringLiteral("go now"),
        QStringLiteral("move"),
        QStringLiteral("move now"),
        QStringLiteral("wait"),
        QStringLiteral("hold fire"),
        QStringLiteral("hold your fire")
    };
    QString comparable = normalized;
    comparable.replace(QRegularExpression(QStringLiteral("[^\\p{L}\\p{N}']+")), QStringLiteral(" "));
    comparable.replace(QRegularExpression(QStringLiteral("\\s+")), QStringLiteral(" "));
    return commands.contains(comparable.trimmed());
}

bool LiveTranslationPolicy::isObviousNoise(const QString &text, const SttResult &result, QString *reason)
{
    const QString normalized = normalizedSourceText(text).toCaseFolded();
    auto reject = [reason](const QString &value) {
        if (reason != nullptr)
        {
            *reason = value;
        }
        return true;
    };
    if (normalized.isEmpty())
    {
        return reject(QStringLiteral("empty_source"));
    }
    if (isShortCommand(normalized))
    {
        return false;
    }
    if (isExplicitSoundText(normalized))
    {
        return reject(QStringLiteral("explicit_sound_effect_text"));
    }
    if (isFillerOnly(normalized))
    {
        return reject(QStringLiteral("filler_only"));
    }
    if (hasRepeatedSymbolDominance(text))
    {
        return reject(QStringLiteral("repeated_symbol_or_punctuation_noise"));
    }

    const QStringList words = normalized.split(QLatin1Char(' '), Qt::SkipEmptyParts);
    const qint64 durationMs = result.sttInputDurationMs > 0
        ? result.sttInputDurationMs
        : qMax<qint64>(0, result.windowEndMs - result.windowStartMs);
    const double voiceRatio = durationMs > 0 && result.sttInputVoiceMs > 0
        ? static_cast<double>(result.sttInputVoiceMs) / static_cast<double>(durationMs)
        : result.audioAnalysis.voicedFrameRatio;
    const bool weakAcoustic = result.audioAnalysis.speechPresenceScore > 0.0
        && result.audioAnalysis.speechPresenceScore < 0.28
        && voiceRatio < 0.18;
    const bool weakProvider = (result.noSpeechProbability >= 0.70)
        || (result.providerTokenLogprobCount > 0 && result.providerAverageTokenLogprob < -1.25);
    if (words.size() <= 8
        && weakAcoustic
        && !hasTerminalBoundary(normalized)
        && durationMs > 0
        && durationMs < 1500
        && result.sttInputVoiceMs >= 0
        && result.sttInputVoiceMs < 160)
    {
        return reject(QStringLiteral("plausible_text_low_acoustic_confidence"));
    }
    if (words.size() <= 2 && (weakAcoustic || weakProvider))
    {
        return reject(QStringLiteral("short_low_speech_evidence"));
    }
    if (words.size() <= 8
        && weakAcoustic
        && weakProvider
        && durationMs > 0
        && durationMs < 900
        && result.sttInputVoiceMs >= 0
        && result.sttInputVoiceMs < 90)
    {
        return reject(QStringLiteral("plausible_text_low_acoustic_and_provider_confidence"));
    }
    if (!hasLetter(normalized))
        {
        return reject(QStringLiteral("no_letter_content"));
    }
    if (words.size() == 1
        && normalized.size() >= 4
        && !hasVowelLikeLetter(normalized)
        && result.providerTokenLogprobCount > 0
        && result.providerAverageTokenLogprob < -0.85)
    {
        return reject(QStringLiteral("no_vowel_low_confidence_token"));
    }
    return false;
}

bool LiveTranslationPolicy::isRetryableFailure(const TranslationResult &result)
{
    const QString error = result.error.toCaseFolded();
    return result.timedOut
        || error.contains(QStringLiteral("timed out"))
        || error.contains(QStringLiteral("incomplete: max_output_tokens"))
        || error.contains(QStringLiteral("max_output_tokens"));
}

LiveTranslationPolicy::PhraseState &LiveTranslationPolicy::stateForPhrase(const QString &phraseId,
                                                                           const QString &sourceUnitId)
{
    const QString key = phraseId.trimmed().isEmpty() ? QStringLiteral("phrase:unknown") : phraseId.trimmed();
    PhraseState &state = m_phrases[key];
    if (state.phraseId.isEmpty())
    {
        state.phraseId = key;
    }
    if (state.sourceUnitId.isEmpty())
    {
        state.sourceUnitId = sourceUnitId.trimmed().isEmpty() ? key : sourceUnitId.trimmed();
    }
    return state;
}

LiveTranslationPolicy::PhraseState *LiveTranslationPolicy::stateForRequest(const QString &requestId)
{
    const QString phraseId = m_phraseByRequestId.value(requestId.trimmed());
    if (phraseId.isEmpty())
    {
        return nullptr;
    }
    auto it = m_phrases.find(phraseId);
    return it == m_phrases.end() ? nullptr : &it.value();
}

const LiveTranslationPolicy::PhraseState *LiveTranslationPolicy::stateForRequest(const QString &requestId) const
{
    const QString phraseId = m_phraseByRequestId.value(requestId.trimmed());
    if (phraseId.isEmpty())
    {
        return nullptr;
    }
    auto it = m_phrases.constFind(phraseId);
    return it == m_phrases.cend() ? nullptr : &it.value();
}

QString LiveTranslationPolicy::sourceHash(const QString &normalizedText)
{
    if (normalizedText.trimmed().isEmpty())
    {
        return QString();
    }
    return QString::fromLatin1(QCryptographicHash::hash(normalizedText.toCaseFolded().toUtf8(),
                                                        QCryptographicHash::Sha1)
                                   .toHex()
                                   .left(16));
}

int LiveTranslationPolicy::wordCount(const QString &normalizedText)
{
    return normalizedText.split(QLatin1Char(' '), Qt::SkipEmptyParts).size();
}

bool LiveTranslationPolicy::hasTerminalBoundary(const QString &text)
{
    const QString normalized = normalizedSourceText(text);
    if (normalized.isEmpty())
    {
        return false;
    }
    const QChar last = normalized.back();
    return last == QLatin1Char('.')
        || last == QLatin1Char('!')
        || last == QLatin1Char('?')
        || last == QChar(0x061F)
        || last == QChar(0x2026);
}

bool LiveTranslationPolicy::hasSemanticBoundary(const QString &text)
{
    const QString normalized = normalizedSourceText(text);
    return hasTerminalBoundary(normalized)
        || normalized.contains(QStringLiteral("..."))
        || normalized.contains(QChar(0x2026))
        || normalized.contains(QLatin1Char(','))
        || normalized.contains(QLatin1Char(';'))
        || normalized.contains(QLatin1Char(':'));
}

LiveTranslationSourceKind LiveTranslationPolicy::inferSourceKind(const LiveTranslationSourceInput &input)
{
    if (input.sourceKind != LiveTranslationSourceKind::Unknown)
    {
        return input.sourceKind;
    }

    const QString commitKind = input.stt.commitKind.trimmed().toCaseFolded();
    const QString maturity = input.stt.sourceMaturity.trimmed().toCaseFolded();
    if (commitKind == QStringLiteral("mature") || maturity == QStringLiteral("mature"))
    {
        return LiveTranslationSourceKind::MatureSource;
    }
    const bool assemblerDirect = input.stt.requestId.contains(QStringLiteral(":source:"), Qt::CaseInsensitive)
        || (!input.stt.rollingWindow
            && input.stt.finalizationWindow
            && (commitKind == QStringLiteral("final") || maturity == QStringLiteral("final")));
    if (assemblerDirect)
    {
        return LiveTranslationSourceKind::AssemblerFinal;
    }
    if (input.stt.rollingWindow && (input.finalSource || input.stt.finalizationWindow))
    {
        return LiveTranslationSourceKind::RollingFinal;
    }
    if (input.finalSource || input.stt.finalResult)
    {
        return LiveTranslationSourceKind::RawFinal;
    }
    return LiveTranslationSourceKind::Preview;
}

bool LiveTranslationPolicy::isAssemblerLikeSource(const LiveTranslationSourceKind kind)
{
    return kind == LiveTranslationSourceKind::AssemblerFinal
        || kind == LiveTranslationSourceKind::MatureSource;
}

bool LiveTranslationPolicy::isSameOrNewerSource(const qint64 candidateSequence,
                                                const int candidateRevision,
                                                const qint64 baselineSequence,
                                                const int baselineRevision)
{
    if (candidateSequence > 0 && baselineSequence > 0 && candidateSequence < baselineSequence)
    {
        return false;
    }
    if (candidateRevision > 0 && baselineRevision > 0 && candidateRevision < baselineRevision)
    {
        return false;
    }
    return true;
}

bool LiveTranslationPolicy::isPunctuationOnlyDuplicate(const QString &previous, const QString &candidate)
{
    const QString previousComparable = punctuationInsensitiveSource(previous);
    const QString candidateComparable = punctuationInsensitiveSource(candidate);
    return !previousComparable.isEmpty()
        && previousComparable == candidateComparable;
}

bool LiveTranslationPolicy::isMateriallyFullerFinal(const QString &previous,
                                                    const QString &candidate,
                                                    const LiveTranslationSourceKind kind,
                                                    QString *reason)
{
    const QString previousNormalized = normalizedSourceText(previous);
    const QString candidateNormalized = normalizedSourceText(candidate);
    auto setReason = [reason](const QString &value) {
        if (reason != nullptr)
        {
            *reason = value;
        }
    };
    if (previousNormalized.isEmpty() || candidateNormalized.isEmpty())
    {
        setReason(QStringLiteral("unrelated_same_lane_final_blocked"));
        return false;
    }
    if (sourceHash(previousNormalized) == sourceHash(candidateNormalized)
        || isPunctuationOnlyDuplicate(previousNormalized, candidateNormalized))
    {
        setReason(QStringLiteral("duplicate_exact_final_blocked"));
        return false;
    }
    if (candidateNormalized.size() < previousNormalized.size())
    {
        setReason(QStringLiteral("unrelated_same_lane_final_blocked"));
        return false;
    }

    const QString previousComparable = punctuationInsensitiveSource(previousNormalized);
    const QString candidateComparable = punctuationInsensitiveSource(candidateNormalized);
    const QStringList previousWords = sourceWords(previousNormalized);
    const QStringList candidateWords = sourceWords(candidateNormalized);
    const int addedWords = candidateWords.size() - previousWords.size();
    const int addedChars = candidateComparable.size() - previousComparable.size();
    const bool shortPrevious = previousWords.size() <= 2;
    const bool meaningfulAddition = addedWords >= 2
        || (shortPrevious && addedWords >= 1 && addedChars >= 5)
        || addedChars >= 14;

    if (!meaningfulAddition)
    {
        setReason(QStringLiteral("duplicate_punctuation_only_blocked"));
        return false;
    }

    if (candidateComparable.startsWith(previousComparable)
        && (candidateComparable.size() == previousComparable.size()
            || candidateComparable.mid(previousComparable.size()).startsWith(QLatin1Char(' '))))
    {
        setReason(QStringLiteral("final_extension_due"));
        return true;
    }

    if (hasSharedPrefixCore(previousWords, candidateWords))
    {
        setReason(isAssemblerLikeSource(kind)
                      ? QStringLiteral("assembler_fuller_final_due")
                      : QStringLiteral("final_materially_fuller_due"));
        return true;
    }

    if (isAssemblerLikeSource(kind)
        && ((previousWords.size() >= 2
             && candidateWords.size() >= previousWords.size() + 2
             && candidateComparable.contains(previousComparable))
            || (previousWords.size() <= 4
                && candidateWords.size() >= previousWords.size() + 3
                && sharedMeaningfulWordCount(previousWords, candidateWords) >= 1)))
    {
        setReason(QStringLiteral("assembler_fuller_final_due"));
        return true;
    }

    setReason(QStringLiteral("unrelated_same_lane_final_blocked"));
    return false;
}

bool LiveTranslationPolicy::isProgressiveContinuationCandidate(const QString &previous,
                                                               const QString &candidate,
                                                               const LiveTranslationSourceKind kind,
                                                               QString *reason)
{
    if (isMateriallyFullerFinal(previous, candidate, kind, reason))
    {
        return true;
    }

    auto setReason = [reason](const QString &value) {
        if (reason != nullptr)
        {
            *reason = value;
        }
    };
    const QString previousComparable = punctuationInsensitiveSource(previous);
    const QString candidateComparable = punctuationInsensitiveSource(candidate);
    const QStringList previousWords = sourceWords(previous);
    const QStringList candidateWords = sourceWords(candidate);
    if (previousComparable.isEmpty()
        || candidateComparable.isEmpty()
        || candidateComparable.size() <= previousComparable.size() + 10
        || candidateWords.size() < previousWords.size() + 2)
    {
        setReason(QStringLiteral("unrelated_same_lane_final_blocked"));
        return false;
    }

    const bool shortUnstableActive = previousWords.size() <= 4 || previousComparable.size() <= 18;
    const int shared = sharedMeaningfulWordCount(previousWords, candidateWords);
    if (shortUnstableActive && (isAssemblerLikeSource(kind) || shared >= 1))
    {
        setReason(isAssemblerLikeSource(kind)
                      ? QStringLiteral("assembler_fuller_final_due")
                      : QStringLiteral("final_materially_fuller_due"));
        return true;
    }

    setReason(QStringLiteral("unrelated_same_lane_final_blocked"));
    return false;
}

QString LiveTranslationPolicy::phraseIdFor(const LiveTranslationSourceInput &input)
{
    if (!input.phraseId.trimmed().isEmpty())
    {
        return input.phraseId.trimmed();
    }
    if (!input.stt.speechEpochId.trimmed().isEmpty())
    {
        return input.stt.speechEpochId.trimmed();
    }
    if (!input.stt.logicalSegmentId.trimmed().isEmpty())
    {
        return input.stt.logicalSegmentId.trimmed();
    }
    return input.stt.requestId.trimmed().isEmpty() ? QStringLiteral("phrase:unknown") : input.stt.requestId.trimmed();
}

QString LiveTranslationPolicy::sourceUnitIdFor(const LiveTranslationSourceInput &input, const QString &phraseId)
{
    if (!input.stt.speechEpochId.trimmed().isEmpty())
    {
        return speechEpochSubtitleUnitId(input.stt.speechEpochId);
    }
    return speechEpochSubtitleUnitId(phraseId);
}

LiveTranslationLane LiveTranslationPolicy::laneFor(const TranslationRequest &request)
{
    return request.preview ? LiveTranslationLane::Preview : LiveTranslationLane::Final;
}

LiveTranslationLane LiveTranslationPolicy::laneFor(const TranslationResult &result)
{
    return result.preview ? LiveTranslationLane::Preview : LiveTranslationLane::Final;
}

bool LiveTranslationPolicy::sameOrNewer(const TranslationResult &result, const LaneState &lane)
{
    const qint64 sequence = sourceSequenceFor(result);
    if (sequence > 0 && lane.activeSourceSequenceId > 0 && sequence < lane.activeSourceSequenceId)
    {
        return false;
    }
    if (result.sourceRevision > 0 && lane.activeRevision > 0 && result.sourceRevision < lane.activeRevision)
    {
        return false;
    }
    return true;
}

bool LiveTranslationPolicy::requestMatchesLane(const TranslationResult &result, const LaneState &lane)
{
    return !lane.activeRequestId.trimmed().isEmpty()
        && lane.activeRequestId.compare(result.requestId, Qt::CaseInsensitive) == 0;
}

void LiveTranslationPolicy::rememberRequest(const QString &requestId, const QString &phraseId)
{
    if (!requestId.trimmed().isEmpty())
    {
        m_phraseByRequestId.insert(requestId.trimmed(), phraseId.trimmed());
    }
}
