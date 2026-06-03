#include "core/dialogue_display_commit_gate.h"

#include <QCryptographicHash>
#include <QRegularExpression>

#include "core/logging.h"

namespace
{

QString fallbackUnitIdFor(const DialogueDisplayCandidate &candidate)
{
    const QString subtitleUnitId = candidate.subtitleUnitId.trimmed();
    if (!subtitleUnitId.isEmpty())
    {
        return subtitleUnitId;
    }

    const QString logicalRequestId = candidate.logicalRequestId.trimmed();
    return logicalRequestId.isEmpty() ? QStringLiteral("dialogue_unit_unknown") : logicalRequestId;
}

}

DialogueDisplayCommitGate::DialogueDisplayCommitGate(QObject *parent)
    : QObject(parent)
{
}

void DialogueDisplayCommitGate::setPublisher(CommittedSubtitlePublisher *publisher)
{
    m_publisher = publisher;
}

void DialogueDisplayCommitGate::setAllowLiveRewrite(const bool allowLiveRewrite)
{
    m_allowLiveRewrite = allowLiveRewrite;
}

void DialogueDisplayCommitGate::reset()
{
    m_committedByUnitId.clear();
    m_committedBySourceHash.clear();
    m_overlayPublishCount = 0;
}

DialogueDisplayCommitResult DialogueDisplayCommitGate::submitCandidate(const DialogueDisplayCandidate &candidate)
{
    DialogueDisplayCandidate sanitized = sanitizedCandidate(candidate);
    const QString dialogueUnitId = sanitized.subtitleUnitId.trimmed();
    sanitized.subtitleUnitId = dialogueUnitId;

    logInfo(QStringLiteral("OutputGate"),
            QStringLiteral("DISPLAY_GATE_LIGHTWEIGHT_GUARD dialogueUnitId=%1 sourceSequenceId=%2 approved=%3")
                .arg(dialogueUnitId.isEmpty() ? QStringLiteral("-") : dialogueUnitId,
                     QString::number(sanitized.sourceSequenceId),
                     sanitized.controllerApprovedForDisplay ? QStringLiteral("true") : QStringLiteral("false")));

    if (dialogueUnitId.isEmpty())
    {
        return reject(sanitized, QStringLiteral("missing_subtitle_unit_id"));
    }

    if (!sanitized.controllerApprovedForDisplay)
    {
        return reject(sanitized, QStringLiteral("missing_controller_display_approval"));
    }

    const QString normalizedText = normalizeDisplayText(sanitized.text);
    if (normalizedText.isEmpty())
    {
        return reject(sanitized, QStringLiteral("empty_output"));
    }

    const QString sourceHash = comparableHash(sanitized.sourceText);
    if (!sourceHash.isEmpty())
    {
        const auto priorIt = m_committedBySourceHash.constFind(sourceHash);
        if (priorIt != m_committedBySourceHash.constEnd() && priorIt->unitId != dialogueUnitId)
        {
            logInfo(QStringLiteral("OutputGate"),
                    QStringLiteral("DISPLAY_GATE_SEMANTIC_REJECTION_DISABLED policy=duplicate_source_variant action=telemetry_only dialogueUnitId=%1 priorUnitId=%2 sourceSequenceId=%3 priorSourceSequenceId=%4 speechEpochId=%5 priorSpeechEpochId=%6")
                        .arg(dialogueUnitId,
                             priorIt->unitId,
                             QString::number(sanitized.sourceSequenceId),
                             QString::number(priorIt->sourceSequenceId),
                             sanitized.speechEpochId.trimmed().isEmpty() ? QStringLiteral("-") : sanitized.speechEpochId.trimmed(),
                             priorIt->speechEpochId.trimmed().isEmpty() ? QStringLiteral("-") : priorIt->speechEpochId.trimmed()));
        }
    }
    if (containsMetaHallucination(normalizedText))
    {
        logInfo(QStringLiteral("OutputGate"),
                QStringLiteral("DISPLAY_GATE_SEMANTIC_REJECTION_DISABLED policy=meta_hallucination action=telemetry_only dialogueUnitId=%1 sourceSequenceId=%2")
                    .arg(dialogueUnitId, QString::number(sanitized.sourceSequenceId)));
    }
    if (hasSpeakerLabelLeak(normalizedText))
    {
        logInfo(QStringLiteral("OutputGate"),
                QStringLiteral("DISPLAY_GATE_SEMANTIC_REJECTION_DISABLED policy=generic_speaker_label action=telemetry_only dialogueUnitId=%1 sourceSequenceId=%2")
                    .arg(dialogueUnitId, QString::number(sanitized.sourceSequenceId)));
    }

    if (!sanitized.progressiveUtteranceId.trimmed().isEmpty())
    {
        const QString patchKind = sanitized.progressivePatchKind.trimmed().toLower();
        logInfo(QStringLiteral("OutputGate"),
                QStringLiteral("COMMIT_GATE_PROGRESSIVE_METADATA_IN dialogueUnitId=%1 utterance_id=%2 revision=%3 patch_kind=%4 stable_prefix_length=%5 mutable_tail_start=%6 append_len=%7 replacement_tail_len=%8 progressive_final=%9")
                    .arg(dialogueUnitId,
                         sanitized.progressiveUtteranceId.trimmed(),
                         QString::number(sanitized.progressiveRevision),
                         patchKind,
                         QString::number(sanitized.stablePrefixLength),
                         QString::number(sanitized.mutableTailStart),
                         QString::number(sanitized.appendSuffix.size()),
                         QString::number(sanitized.replacementTail.size()),
                         sanitized.progressiveFinal ? QStringLiteral("true") : QStringLiteral("false")));
        if ((patchKind == QStringLiteral("append_suffix") && sanitized.appendSuffix.isEmpty())
            || (patchKind == QStringLiteral("replace_tail") && sanitized.replacementTail.isEmpty()))
        {
            logInfo(QStringLiteral("OutputGate"),
                    QStringLiteral("COMMIT_GATE_PROGRESSIVE_METADATA_REJECTED_INVALID dialogueUnitId=%1 utterance_id=%2 revision=%3 patch_kind=%4 reason=missing_patch_payload")
                        .arg(dialogueUnitId,
                             sanitized.progressiveUtteranceId.trimmed(),
                             QString::number(sanitized.progressiveRevision),
                             patchKind));
            return reject(sanitized, QStringLiteral("progressive_invalid_patch_payload"));
        }
        const auto committedIt = m_committedByUnitId.constFind(dialogueUnitId);
        if (committedIt != m_committedByUnitId.constEnd()
            && committedIt->progressiveUtteranceId.compare(sanitized.progressiveUtteranceId, Qt::CaseInsensitive) == 0
            && sanitized.progressiveRevision > 0
            && committedIt->progressiveRevision > 0
            && sanitized.progressiveRevision < committedIt->progressiveRevision)
        {
            logInfo(QStringLiteral("OutputGate"),
                    QStringLiteral("COMMIT_GATE_PROGRESSIVE_METADATA_REJECTED_STALE dialogueUnitId=%1 utterance_id=%2 revision=%3 committed_revision=%4")
                        .arg(dialogueUnitId,
                             sanitized.progressiveUtteranceId.trimmed(),
                             QString::number(sanitized.progressiveRevision),
                             QString::number(committedIt->progressiveRevision)));
            return reject(sanitized, QStringLiteral("progressive_stale_revision"));
        }
        if (committedIt != m_committedByUnitId.constEnd()
            && committedIt->progressiveUtteranceId.compare(sanitized.progressiveUtteranceId, Qt::CaseInsensitive) == 0
            && sanitized.progressiveRevision == committedIt->progressiveRevision
            && sanitized.progressivePatchKind.compare(QStringLiteral("no_change"), Qt::CaseInsensitive) == 0)
        {
            return reject(sanitized, QStringLiteral("progressive_duplicate_revision"));
        }
        logInfo(QStringLiteral("OutputGate"),
                QStringLiteral("COMMIT_GATE_PROGRESSIVE_METADATA_ACCEPTED dialogueUnitId=%1 utterance_id=%2 revision=%3 patch_kind=%4")
                    .arg(dialogueUnitId,
                         sanitized.progressiveUtteranceId.trimmed(),
                         QString::number(sanitized.progressiveRevision),
                         patchKind));
    }

    logInfo(QStringLiteral("OutputGate"),
            QStringLiteral("COMMIT_GATE_ACCEPT dialogueUnitId=%1 sourceSequenceId=%2 resultType=%3 textHash=%4")
                .arg(dialogueUnitId,
                     QString::number(sanitized.sourceSequenceId),
                     sanitized.resultType.trimmed().isEmpty() ? QStringLiteral("final") : sanitized.resultType.trimmed(),
                     comparableHash(normalizedText)));

    if (m_publisher != nullptr)
    {
        if (!sanitized.progressiveUtteranceId.trimmed().isEmpty())
        {
            logInfo(QStringLiteral("OutputGate"),
                    QStringLiteral("COMMIT_GATE_PROGRESSIVE_METADATA_OUT dialogueUnitId=%1 utterance_id=%2 revision=%3 patch_kind=%4 append_len=%5 replacement_tail_len=%6")
                        .arg(dialogueUnitId,
                             sanitized.progressiveUtteranceId.trimmed(),
                             QString::number(sanitized.progressiveRevision),
                             sanitized.progressivePatchKind.trimmed(),
                             QString::number(sanitized.appendSuffix.size()),
                             QString::number(sanitized.replacementTail.size())));
        }
        logInfo(QStringLiteral("OutputGate"),
                QStringLiteral("DISPLAY_GATE_FORWARD_APPROVED_CANDIDATE dialogueUnitId=%1 sourceSequenceId=%2 resultType=%3")
                    .arg(dialogueUnitId,
                         QString::number(sanitized.sourceSequenceId),
                         sanitized.resultType.trimmed().isEmpty() ? QStringLiteral("final") : sanitized.resultType.trimmed()));
        m_publisher->publishCommittedSubtitle(sanitized);
        ++m_overlayPublishCount;
        logInfo(QStringLiteral("OutputGate"),
                QStringLiteral("OVERLAY_PUBLISH_FROM_COMMIT_GATE dialogueUnitId=%1 publishCount=%2")
                    .arg(dialogueUnitId, QString::number(m_overlayPublishCount)));
    }

    CommittedLine committed;
    committed.unitId = dialogueUnitId;
    committed.textHash = comparableHash(normalizedText);
    committed.sourceHash = sourceHash;
    committed.speechEpochId = sanitized.speechEpochId.trimmed();
    committed.sequence = sanitized.sequence;
    committed.sourceSequenceId = sanitized.sourceSequenceId;
    committed.sourceRevision = sanitized.sourceRevision;
    committed.progressiveUtteranceId = sanitized.progressiveUtteranceId.trimmed();
    committed.progressiveRevision = sanitized.progressiveRevision;
    committed.finalPresentation = sanitized.finalPresentation;
    m_committedByUnitId.insert(dialogueUnitId, committed);
    if (!sourceHash.isEmpty())
    {
        m_committedBySourceHash.insert(sourceHash, committed);
    }

    return {true, m_publisher != nullptr, QStringLiteral("committed")};
}

bool DialogueDisplayCommitGate::hasCommitted(const QString &dialogueUnitId) const
{
    return m_committedByUnitId.contains(dialogueUnitId.trimmed());
}

int DialogueDisplayCommitGate::committedCount() const
{
    return m_committedByUnitId.size();
}

int DialogueDisplayCommitGate::overlayPublishCount() const
{
    return m_overlayPublishCount;
}

QStringList DialogueDisplayCommitGate::committedDialogueUnitIds() const
{
    return m_committedByUnitId.keys();
}

QString DialogueDisplayCommitGate::normalizeDisplayText(const QString &text)
{
    QString normalized = text.simplified();
    normalized.replace(QChar(0x00A0), QLatin1Char(' '));
    return normalized.simplified();
}

QString DialogueDisplayCommitGate::comparableHash(const QString &text)
{
    const QString normalized = normalizeDisplayText(text).toCaseFolded();
    if (normalized.isEmpty())
    {
        return {};
    }

    return QString::fromLatin1(QCryptographicHash::hash(normalized.toUtf8(), QCryptographicHash::Sha1).toHex());
}

bool DialogueDisplayCommitGate::isGenericSpeakerLabel(const QString &text)
{
    const QString normalized = normalizeDisplayText(text);
    const QString folded = normalized.toCaseFolded();
    return folded.isEmpty()
        || folded == QStringLiteral("unknown")
        || folded == QStringLiteral("unknown speaker")
        || folded.startsWith(QStringLiteral("speaker "))
        || folded.startsWith(QStringLiteral("speaker-"))
        || folded.startsWith(QStringLiteral("speaker_slot"))
        || folded.startsWith(QStringLiteral("speaker-slot"))
        || normalized.startsWith(QString::fromUtf8(u8"الشخصية "))
        || normalized.startsWith(QString::fromUtf8(u8"الشخصية:"))
        || normalized.startsWith(QString::fromUtf8(u8"شخصية "));
}

bool DialogueDisplayCommitGate::containsMetaHallucination(const QString &text)
{
    const QString folded = normalizeDisplayText(text).toCaseFolded();
    return folded.contains(QStringLiteral("chatgpt"))
        || folded.contains(QStringLiteral("chat gpt"))
        || folded.contains(QStringLiteral("gpt"))
        || folded.contains(QString::fromUtf8(u8"شات جي بي تي"))
        || folded.contains(QString::fromUtf8(u8"تشات جي بي تي"));
}

bool DialogueDisplayCommitGate::hasSpeakerLabelLeak(const QString &text)
{
    static const QRegularExpression genericPrefix(
        QString::fromUtf8(u8"^\\s*(?:Speaker\\s*[0-9A-Za-z_-]+|Unknown(?:\\s+speaker)?|speaker-slot-[0-9]+|الشخصية\\s*[0-9]+|شخصية\\s*[0-9]+)\\s*[:：-]"),
        QRegularExpression::CaseInsensitiveOption);
    return genericPrefix.match(text).hasMatch();
}

DialogueDisplayCommitResult DialogueDisplayCommitGate::reject(const DialogueDisplayCandidate &candidate,
                                                              const QString &reason) const
{
    logWarning(QStringLiteral("OutputGate"),
               QStringLiteral("COMMIT_GATE_REJECT dialogueUnitId=%1 sourceSequenceId=%2 reason=%3")
                   .arg(fallbackUnitIdFor(candidate),
                        QString::number(candidate.sourceSequenceId),
                        reason));
    return {false, false, reason};
}

DialogueDisplayCandidate DialogueDisplayCommitGate::sanitizedCandidate(const DialogueDisplayCandidate &candidate) const
{
    DialogueDisplayCandidate sanitized = candidate;
    sanitized.text = normalizeDisplayText(sanitized.text);
    sanitized.sourceText = normalizeDisplayText(sanitized.sourceText);
    if (isGenericSpeakerLabel(sanitized.speakerId))
    {
        sanitized.speakerId.clear();
        sanitized.speakerSlot = 0;
        sanitized.dialogueMetadataValidated = false;
    }
    return sanitized;
}
