#include "core/dialogue_attribution_engine.h"

#include <QDateTime>
#include <QRegularExpression>

#include "core/logging.h"
#include "core/utility.h"

namespace
{

const QString kDialogueAttributionCategory = QStringLiteral("DialogueAttribution");
constexpr qint64 kFallbackContinuationGapMs = 900;

QString comparableFirstWord(const QString &text)
{
    const QString comparable = Utility::normalizeComparableText(text);
    const int separatorIndex = comparable.indexOf(QLatin1Char(' '));
    return separatorIndex < 0 ? comparable : comparable.left(separatorIndex);
}

bool endsWithStrongTerminal(const QString &text)
{
    const QString normalized = Utility::normalizeDisplayText(text);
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

bool endsWithContinuationPunctuation(const QString &text)
{
    const QString normalized = Utility::normalizeDisplayText(text);
    if (normalized.isEmpty())
    {
        return false;
    }

    const QChar last = normalized.back();
    return last == QLatin1Char(',')
        || last == QLatin1Char(':')
        || last == QLatin1Char(';')
        || last == QLatin1Char('-')
        || last == QChar(0x060C)
        || last == QChar(0x061B)
        || last == QChar(0x2013)
        || last == QChar(0x2014)
        || normalized.endsWith(QStringLiteral("..."));
}

bool startsWithContinuationCue(const QString &text)
{
    const QString normalized = Utility::normalizeDisplayText(text);
    if (normalized.isEmpty())
    {
        return false;
    }

    const QChar first = normalized.front();
    if (first.isPunct() && first != QLatin1Char('"') && first != QLatin1Char('\''))
    {
        return true;
    }

    static const QStringList kContinuationWords{
        QStringLiteral("and"),
        QStringLiteral("because"),
        QStringLiteral("but"),
        QStringLiteral("so"),
        QStringLiteral("then"),
        QStringLiteral("while")
    };
    return kContinuationWords.contains(comparableFirstWord(normalized));
}

bool looksLikeSameSpeakerContinuation(const QString &previousText, const QString &currentText)
{
    const QString previous = Utility::normalizeDisplayText(previousText);
    const QString current = Utility::normalizeDisplayText(currentText);
    if (previous.isEmpty() || current.isEmpty())
    {
        return false;
    }

    if (endsWithStrongTerminal(previous))
    {
        return false;
    }

    return endsWithContinuationPunctuation(previous) || startsWithContinuationCue(current);
}

int alternateSlot(const int slot)
{
    return slot == 1 ? 2 : 1;
}

QString slotLabel(const int slot)
{
    return slot == 2 ? QStringLiteral("B") : QStringLiteral("A");
}

QStringList uniqueEvidence(QStringList evidence)
{
    for (QString &item : evidence)
    {
        item = item.trimmed();
    }
    evidence.removeAll(QString());
    evidence.removeDuplicates();
    return evidence;
}

} // namespace

QString speakerEvidenceLabel(const SpeakerEvidence evidence)
{
    switch (evidence)
    {
    case SpeakerEvidence::DiarizationCluster:
        return QStringLiteral("DIARIZATION_CLUSTER");
    case SpeakerEvidence::KnownSpeakerReference:
        return QStringLiteral("KNOWN_SPEAKER_REFERENCE");
    case SpeakerEvidence::VisualSpeakerName:
        return QStringLiteral("VISUAL_SPEAKER_NAME");
    case SpeakerEvidence::ExplicitNameInText:
        return QStringLiteral("EXPLICIT_NAME_IN_TEXT");
    case SpeakerEvidence::GameProfileCastMatch:
        return QStringLiteral("GAME_PROFILE_CAST_MATCH");
    case SpeakerEvidence::PreviousTurnContinuity:
        return QStringLiteral("PREVIOUS_TURN_CONTINUITY");
    case SpeakerEvidence::UserAlias:
        return QStringLiteral("USER_ALIAS");
    case SpeakerEvidence::LowConfidenceHeuristic:
        return QStringLiteral("LOW_CONFIDENCE_HEURISTIC");
    case SpeakerEvidence::ConflictingEvidence:
        return QStringLiteral("CONFLICTING_EVIDENCE");
    }
    return QStringLiteral("UNKNOWN");
}

SpeakerRegistry::Resolution SpeakerRegistry::resolve(const QString &rawClusterId,
                                                     const int speakerSlot,
                                                     const double rawConfidence,
                                                     const QStringList &rawEvidence,
                                                     const QString &sourceText)
{
    const QString clusterId = Utility::normalizeDisplayText(rawClusterId).trimmed().isEmpty()
        ? QStringLiteral("speaker-slot-%1").arg(qMax(1, speakerSlot))
        : Utility::normalizeDisplayText(rawClusterId).trimmed().toCaseFolded();
    Entry &entry = m_entries[clusterId];
    if (entry.clusterId.isEmpty())
    {
        entry.clusterId = clusterId;
        entry.displayLabel = labelForSlot(speakerSlot > 0 ? speakerSlot : m_nextUnknownLabel++);
    }

    QStringList evidence = uniqueEvidence(rawEvidence);
    const QString explicitName = extractExplicitSelfName(sourceText);
    double confidence = qBound(0.0, rawConfidence, 1.0);
    if (!explicitName.isEmpty())
    {
        evidence.append(speakerEvidenceLabel(SpeakerEvidence::ExplicitNameInText));
        evidence = uniqueEvidence(evidence);
        confidence = qMax(confidence, 0.85);
        if (entry.characterName.isEmpty() && entry.pendingCandidateName.isEmpty())
        {
            entry.pendingCandidateName = explicitName;
            entry.auditTrail.append(QStringLiteral("candidate:%1:evidence=EXPLICIT_NAME_IN_TEXT").arg(explicitName));
        }
        else if ((!entry.characterName.isEmpty() && entry.characterName.compare(explicitName, Qt::CaseInsensitive) != 0)
                 || (!entry.pendingCandidateName.isEmpty() && entry.pendingCandidateName.compare(explicitName, Qt::CaseInsensitive) != 0))
        {
            entry.characterName.clear();
            entry.pendingCandidateName.clear();
            ++entry.conflictCount;
            confidence = qMin(confidence, 0.49);
            evidence.append(speakerEvidenceLabel(SpeakerEvidence::ConflictingEvidence));
            evidence = uniqueEvidence(evidence);
            entry.auditTrail.append(QStringLiteral("downgrade:conflicting_explicit_name:%1").arg(explicitName));
        }
    }

    if (confidence >= 0.85 && entry.conflictCount == 0 && !entry.pendingCandidateName.isEmpty() && entry.characterName.isEmpty())
    {
        entry.characterName = entry.pendingCandidateName;
        entry.auditTrail.append(QStringLiteral("assigned:%1:confidence=%2")
                                    .arg(entry.characterName, QString::number(confidence, 'f', 2)));
    }

    entry.confidence = qMax(entry.confidence, confidence);
    entry.evidenceHistory.append(evidence);
    entry.evidenceHistory = uniqueEvidence(entry.evidenceHistory);
    entry.lastSeenAt = QDateTime::currentMSecsSinceEpoch();
    rememberLine(&entry, sourceText);

    Resolution resolution;
    resolution.clusterId = entry.clusterId;
    resolution.displayLabel = entry.displayLabel;
    resolution.characterName = entry.confidence >= 0.85 && entry.conflictCount == 0 ? entry.characterName : QString();
    resolution.confidence = entry.characterName.isEmpty() ? confidence : qMax(confidence, entry.confidence);
    resolution.evidence = entry.evidenceHistory;
    resolution.displaySpeakerPrefix = !resolution.characterName.isEmpty() && resolution.confidence >= 0.85;
    return resolution;
}

void SpeakerRegistry::reset()
{
    m_entries.clear();
    m_nextUnknownLabel = 1;
}

QString SpeakerRegistry::labelForSlot(const int speakerSlot)
{
    const int slot = speakerSlot > 0 ? speakerSlot : m_nextUnknownLabel++;
    return QStringLiteral("speaker-slot-%1").arg(slot);
}

QString SpeakerRegistry::extractExplicitSelfName(const QString &sourceText) const
{
    const QString normalized = Utility::normalizeDisplayText(sourceText);
    static const QRegularExpression kSelfNamePattern(
        QStringLiteral("\\b(?:my\\s+name\\s+is|i\\s+am|i'm)\\s+([A-Z][A-Za-z'\\-]{1,30})\\b"),
        QRegularExpression::CaseInsensitiveOption);
    const QRegularExpressionMatch match = kSelfNamePattern.match(normalized);
    if (!match.hasMatch())
    {
        return {};
    }

    const QString candidate = match.captured(1).trimmed();
    static const QStringList kRejectedSelfIdWords{
        QStringLiteral("Trying"),
        QStringLiteral("Going"),
        QStringLiteral("Here"),
        QStringLiteral("Ready"),
        QStringLiteral("Sorry"),
        QStringLiteral("Fine"),
        QStringLiteral("Sure"),
        QStringLiteral("Still")
    };
    for (const QString &rejected : kRejectedSelfIdWords)
    {
        if (candidate.compare(rejected, Qt::CaseInsensitive) == 0)
        {
            return {};
        }
    }
    return candidate;
}

void SpeakerRegistry::rememberLine(Entry *entry, const QString &sourceText) const
{
    if (entry == nullptr)
    {
        return;
    }
    const QString normalized = Utility::normalizeDisplayText(sourceText);
    if (normalized.isEmpty())
    {
        return;
    }
    entry->recentLines.append(normalized.left(160));
    while (entry->recentLines.size() > 4)
    {
        entry->recentLines.removeFirst();
    }
}

void DialogueMemory::observeTurn(const DialogueTurn &turn)
{
    m_turns.enqueue(turn);
    while (m_turns.size() > 12)
    {
        m_turns.dequeue();
    }
}

QList<DialogueTurn> DialogueMemory::recentTurns() const
{
    return m_turns;
}

void DialogueMemory::reset()
{
    m_turns.clear();
}

DialogueAttributionResult DialogueAttributionEngine::assignTurn(const DialogueAttributionInput &rawInput)
{
    DialogueAttributionInput input = rawInput;
    input.segmentLineageId = normalizeLineageId(input.segmentLineageId);
    input.providerSpeakerId = normalizeProviderSpeakerId(input.providerSpeakerId);
    const QString sourceText = Utility::normalizeDisplayText(input.sourceText);

    const auto existingIt = m_lineageTurns.constFind(input.segmentLineageId);
    if (existingIt != m_lineageTurns.cend())
    {
        const TurnState existing = existingIt.value();
        const bool sameProviderSpeaker = input.providerSpeakerId.isEmpty()
            || existing.speakerId.compare(input.providerSpeakerId, Qt::CaseInsensitive) == 0;
        if (sameProviderSpeaker)
        {
            DialogueAttributionResult result;
            result.turnId = existing.turnId;
            result.segmentLineageId = input.segmentLineageId;
            result.speakerId = existing.speakerId;
            result.speakerSlot = existing.speakerSlot;
            result.newTurn = false;
            result.providerAttributed = existing.providerAttributed;
            result.reason = QStringLiteral("same_segment_lineage");
            const SpeakerRegistry::Resolution speaker = m_speakerRegistry.resolve(
                result.speakerId,
                result.speakerSlot,
                existing.providerAttributed ? 0.72 : 0.46,
                {existing.providerAttributed
                     ? speakerEvidenceLabel(SpeakerEvidence::DiarizationCluster)
                     : speakerEvidenceLabel(SpeakerEvidence::PreviousTurnContinuity)},
                sourceText);
            result.speakerLabel = speaker.displayLabel;
            result.speakerName = speaker.characterName;
            result.speakerConfidence = speaker.confidence;
            result.speakerEvidence = speaker.evidence;
            result.displaySpeakerPrefix = speaker.displaySpeakerPrefix;
            rememberTurn(input, result, sourceText);
            logInfo(kDialogueAttributionCategory,
                    QStringLiteral("NAME_RESOLVER_RESULT speakerClusterId=%1 resolvedSpeakerName=%2 confidence=%3 evidence=%4 displayPrefix=%5")
                        .arg(result.speakerId,
                             result.speakerName.isEmpty() ? QStringLiteral("-") : result.speakerName,
                             QString::number(result.speakerConfidence, 'f', 2),
                             result.speakerEvidence.join(QLatin1Char('|')),
                             result.displaySpeakerPrefix ? QStringLiteral("true") : QStringLiteral("false")));
            logDebug(kDialogueAttributionCategory,
                     QStringLiteral("TURN_ASSIGN lineage=%1 turn=%2 slot=%3 label=%4 name=%5 confidence=%6 provider=%7 new=0 reason=%8 rev=%9")
                         .arg(result.segmentLineageId,
                              result.turnId,
                              QString::number(result.speakerSlot),
                              result.speakerLabel,
                              result.speakerName.isEmpty() ? QStringLiteral("-") : result.speakerName,
                              QString::number(result.speakerConfidence, 'f', 2),
                              input.providerSpeakerId,
                              result.reason)
                         .arg(input.sourceRevision));
            return result;
        }
    }

    DialogueAttributionResult result;
    result.segmentLineageId = input.segmentLineageId;
    result.newTurn = true;
    result.providerAttributed = !input.providerSpeakerId.isEmpty();

    if (result.providerAttributed)
    {
        result.speakerSlot = slotForProviderSpeaker(input.providerSpeakerId);
        result.speakerId = input.providerSpeakerId;
        result.reason = QStringLiteral("provider_speaker_id");
    }
    else
    {
        QString fallbackReason;
        result.speakerSlot = fallbackSlotForNewLineage(input, &fallbackReason);
        result.speakerId = makeFallbackSpeakerId(result.speakerSlot);
        result.reason = fallbackReason;
    }
    result.turnId = makeTurnId(input.segmentLineageId);
    const double confidence = result.providerAttributed
        ? 0.72
        : (result.reason == QStringLiteral("fallback_same_speaker_continuation") ? 0.52 : 0.42);
    QStringList evidence{
        result.providerAttributed
            ? speakerEvidenceLabel(SpeakerEvidence::DiarizationCluster)
            : speakerEvidenceLabel(SpeakerEvidence::LowConfidenceHeuristic)
    };
    if (result.reason == QStringLiteral("fallback_same_speaker_continuation"))
    {
        evidence.append(speakerEvidenceLabel(SpeakerEvidence::PreviousTurnContinuity));
    }
    const SpeakerRegistry::Resolution speaker =
        m_speakerRegistry.resolve(result.speakerId, result.speakerSlot, confidence, evidence, sourceText);
    result.speakerLabel = speaker.displayLabel;
    result.speakerName = speaker.characterName;
    result.speakerConfidence = speaker.confidence;
    result.speakerEvidence = speaker.evidence;
    result.displaySpeakerPrefix = speaker.displaySpeakerPrefix;
    rememberTurn(input, result, sourceText);
    logInfo(kDialogueAttributionCategory,
            QStringLiteral("NAME_RESOLVER_RESULT speakerClusterId=%1 resolvedSpeakerName=%2 confidence=%3 evidence=%4 displayPrefix=%5")
                .arg(result.speakerId,
                     result.speakerName.isEmpty() ? QStringLiteral("-") : result.speakerName,
                     QString::number(result.speakerConfidence, 'f', 2),
                     result.speakerEvidence.join(QLatin1Char('|')),
                     result.displaySpeakerPrefix ? QStringLiteral("true") : QStringLiteral("false")));

    logDebug(kDialogueAttributionCategory,
             QStringLiteral("TURN_ASSIGN lineage=%1 turn=%2 slot=%3 label=%4 name=%5 confidence=%6 provider=%7 new=1 reason=%8 rev=%9")
                 .arg(result.segmentLineageId,
                      result.turnId,
                      QString::number(result.speakerSlot),
                      result.speakerLabel,
                      result.speakerName.isEmpty() ? QStringLiteral("-") : result.speakerName,
                      QString::number(result.speakerConfidence, 'f', 2),
                      input.providerSpeakerId,
                      result.reason)
                 .arg(input.sourceRevision));
    return result;
}

DialogueTurn DialogueAttributionEngine::buildDialogueTurn(const DialogueAttributionResult &attribution,
                                                         const DialogueAttributionInput &input,
                                                         const QString &arabicTranslation,
                                                         const QString &finality)
{
    DialogueTurn turn;
    turn.sequenceId = attribution.turnId;
    turn.sourceStartTimeMs = input.segmentOpenedAtMs;
    turn.sourceEndTimeMs = input.segmentEmittedAtMs > 0 ? input.segmentEmittedAtMs : input.completedAtMs;
    turn.rawTranscript = input.sourceText;
    turn.normalizedTranscript = Utility::normalizeDisplayText(input.sourceText);
    turn.arabicTranslation = Utility::normalizeDisplayText(arabicTranslation);
    turn.speakerClusterId = attribution.speakerId;
    turn.speakerLabel = attribution.speakerLabel;
    turn.speakerName = attribution.speakerName;
    turn.speakerConfidence = attribution.speakerConfidence;
    turn.speakerEvidence = attribution.speakerEvidence;
    turn.isContinuationOfPrevious = attribution.reason == QStringLiteral("fallback_same_speaker_continuation")
        || attribution.reason == QStringLiteral("same_segment_lineage");
    turn.finality = finality.trimmed().isEmpty() ? QStringLiteral("BASE") : finality.trimmed();
    turn.displayText = displayTextForTurn(turn);
    m_dialogueMemory.observeTurn(turn);
    return turn;
}

QString DialogueAttributionEngine::displayTextForTurn(const DialogueTurn &turn) const
{
    const QString translation = Utility::normalizeDisplayText(turn.arabicTranslation);
    if (translation.isEmpty())
    {
        return {};
    }
    const QString speakerPrefix = !turn.speakerName.trimmed().isEmpty() && turn.speakerConfidence >= 0.85
        ? turn.speakerName.trimmed()
        : QString();
    if (speakerPrefix.isEmpty())
    {
        return translation;
    }
    if (translation.startsWith(QStringLiteral("%1:").arg(speakerPrefix), Qt::CaseInsensitive))
    {
        return translation;
    }
    return QStringLiteral("%1: %2").arg(speakerPrefix, translation);
}

void DialogueAttributionEngine::reset()
{
    m_lineageTurns.clear();
    m_providerSpeakerSlots.clear();
    m_speakerRegistry.reset();
    m_dialogueMemory.reset();
    m_lastTurn = TurnState{};
    m_nextTurnNumber = 0;
}

QString DialogueAttributionEngine::normalizeLineageId(const QString &lineageId) const
{
    const QString trimmed = lineageId.trimmed();
    return trimmed.isEmpty() ? QStringLiteral("untracked-lineage") : trimmed;
}

QString DialogueAttributionEngine::normalizeProviderSpeakerId(const QString &speakerId) const
{
    return Utility::normalizeDisplayText(speakerId).trimmed();
}

int DialogueAttributionEngine::slotForProviderSpeaker(const QString &speakerId)
{
    const QString normalized = normalizeProviderSpeakerId(speakerId).toCaseFolded();
    if (normalized.isEmpty())
    {
        return 0;
    }

    const auto it = m_providerSpeakerSlots.constFind(normalized);
    if (it != m_providerSpeakerSlots.cend())
    {
        return it.value();
    }

    const int slot = m_providerSpeakerSlots.size() % 2 == 0 ? 1 : 2;
    m_providerSpeakerSlots.insert(normalized, slot);
    return slot;
}

int DialogueAttributionEngine::fallbackSlotForNewLineage(const DialogueAttributionInput &input, QString *reason) const
{
    if (m_lastTurn.turnId.isEmpty())
    {
        if (reason != nullptr)
        {
            *reason = QStringLiteral("fallback_first_turn");
        }
        return 1;
    }

    const qint64 boundaryMs = input.segmentOpenedAtMs > 0 && m_lastTurn.lastEndedAtMs > 0
        ? input.segmentOpenedAtMs - m_lastTurn.lastEndedAtMs
        : -1;
    const bool sameSpeakerContinuation = boundaryMs >= 0
        && boundaryMs <= kFallbackContinuationGapMs
        && looksLikeSameSpeakerContinuation(m_lastTurn.lastSourceText, input.sourceText);
    if (sameSpeakerContinuation)
    {
        if (reason != nullptr)
        {
            *reason = QStringLiteral("fallback_same_speaker_continuation");
        }
        return m_lastTurn.speakerSlot > 0 ? m_lastTurn.speakerSlot : 1;
    }

    if (reason != nullptr)
    {
        *reason = boundaryMs >= 0 && boundaryMs <= kFallbackContinuationGapMs
            ? QStringLiteral("fallback_new_reply_turn")
            : QStringLiteral("fallback_new_turn");
    }
    return alternateSlot(m_lastTurn.speakerSlot);
}

QString DialogueAttributionEngine::makeFallbackSpeakerId(const int slot) const
{
    return QStringLiteral("Speaker %1").arg(slotLabel(slot));
}

QString DialogueAttributionEngine::makeTurnId(const QString &lineageId)
{
    ++m_nextTurnNumber;
    return QStringLiteral("%1:turn:%2").arg(lineageId, QString::number(m_nextTurnNumber));
}

void DialogueAttributionEngine::rememberTurn(const DialogueAttributionInput &input,
                                             const DialogueAttributionResult &result,
                                             const QString &sourceText)
{
    TurnState state;
    state.segmentLineageId = result.segmentLineageId;
    state.turnId = result.turnId;
    state.speakerId = result.speakerId;
    state.speakerSlot = result.speakerSlot;
    state.latestSourceRevision = qMax(0, input.sourceRevision);
    state.lastSourceText = sourceText;
    state.lastEndedAtMs = input.segmentEmittedAtMs > 0 ? input.segmentEmittedAtMs : input.completedAtMs;
    state.providerAttributed = result.providerAttributed;
    m_lineageTurns.insert(result.segmentLineageId, state);
    m_lastTurn = state;
}
