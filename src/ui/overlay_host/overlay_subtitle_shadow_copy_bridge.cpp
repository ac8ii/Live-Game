#include "ui/overlay_host/overlay_subtitle_shadow_copy_bridge.h"

#include <QDateTime>
#include <QStringList>

OverlayStagedCommittedSubtitleCopy OverlaySubtitleShadowCopyBridge::createShadowCopy(
    const DialogueDisplayCandidate &candidate)
{
    const QString before = candidateSignature(candidate);

    OverlayStagedCommittedSubtitleCopy copy;
    copy.text = candidate.text;
    copy.sourceText = candidate.sourceText;
    copy.utteranceId = candidate.progressiveUtteranceId;
    copy.revision = static_cast<int>(candidate.progressiveRevision);
    copy.final = candidate.finalPresentation || candidate.progressiveFinal;
    copy.displayDurationMs = 0;
    copy.copiedPatchKind = candidate.progressivePatchKind;
    copy.diagnosticSourceMarker = QStringLiteral("staged_committed_copy");
    copy.copiedFromCommitTimestampMs = QDateTime::currentMSecsSinceEpoch();
    copy.diagnosticOnly = true;
    copy.immutableCopyOnly = true;

    ++m_shadowCopyCreatedCount;
    if (candidateSignature(candidate) != before)
    {
        m_sourceMutationDetected = true;
    }
    return copy;
}

int OverlaySubtitleShadowCopyBridge::shadowCopyCreatedCount() const
{
    return m_shadowCopyCreatedCount;
}

int OverlaySubtitleShadowCopyBridge::runtimePublisherForwardCount() const
{
    return m_runtimePublisherForwardCount;
}

bool OverlaySubtitleShadowCopyBridge::rewiredCommitGate() const
{
    return m_rewiredCommitGate;
}

bool OverlaySubtitleShadowCopyBridge::sourceMutationDetected() const
{
    return m_sourceMutationDetected;
}

QString OverlaySubtitleShadowCopyBridge::candidateSignature(const DialogueDisplayCandidate &candidate)
{
    return QStringList{
        candidate.text,
        candidate.sourceText,
        candidate.logicalRequestId,
        candidate.subtitleUnitId,
        candidate.revisionId,
        candidate.revisionKind,
        candidate.sourceMaturity,
        candidate.supersedesRevisionId,
        candidate.turnId,
        candidate.segmentLineageId,
        candidate.speakerId,
        QString::number(candidate.speakerSlot),
        candidate.dialogueMetadataValidated ? QStringLiteral("1") : QStringLiteral("0"),
        QString::number(candidate.sequence),
        QString::number(candidate.sourceRevision),
        candidate.finalPresentation ? QStringLiteral("1") : QStringLiteral("0"),
        QString::number(static_cast<int>(candidate.source)),
        QString::number(static_cast<int>(candidate.visualTextType)),
        candidate.visualRegionId,
        QString::number(candidate.visualRevision),
        candidate.visualSourceTextHash,
        candidate.controllerApprovedProvisional ? QStringLiteral("1") : QStringLiteral("0"),
        candidate.controllerApprovedForDisplay ? QStringLiteral("1") : QStringLiteral("0"),
        candidate.speechEpochId,
        QString::number(candidate.sourceSequenceId),
        candidate.commitKind,
        candidate.resultType,
        candidate.progressiveUtteranceId,
        QString::number(candidate.progressiveRevision),
        QString::number(candidate.stablePrefixLength),
        QString::number(candidate.mutableTailStart),
        candidate.progressivePatchKind,
        candidate.appendSuffix,
        candidate.replacementTail,
        candidate.progressiveFinal ? QStringLiteral("1") : QStringLiteral("0"),
        QString::number(static_cast<int>(candidate.progressivePatchScope)),
        candidate.progressiveChainId,
        candidate.paragraphOwnerKey,
        QString::number(candidate.baseRevision),
        QString::number(candidate.baseLogicalHash),
        QString::number(candidate.stablePrefixGraphemes),
        candidate.joiner
    }.join(QLatin1Char('|'));
}
