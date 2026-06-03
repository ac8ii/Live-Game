#include "ui/overlay_host/overlay_subtitle_shadow_observer.h"

#include "ui/overlay_host/overlay_host.h"
#include "ui/overlay_host/overlay_subtitle_shadow_copy_bridge.h"

#include <QStringList>
#include <utility>

void OverlaySubtitleShadowObserver::setDiagnosticShadowModeEnabled(const bool enabled)
{
    m_enabled = enabled;
}

bool OverlaySubtitleShadowObserver::diagnosticShadowModeEnabled() const
{
    return m_enabled;
}

void OverlaySubtitleShadowObserver::setDeliveryTarget(OverlayHost *host, QString widgetId)
{
    m_host = host;
    m_widgetId = std::move(widgetId);
}

void OverlaySubtitleShadowObserver::clearDeliveryTarget()
{
    m_host = nullptr;
    m_widgetId.clear();
}

OverlaySubtitleShadowObserverResult OverlaySubtitleShadowObserver::observeCommittedSubtitleCandidate(
    const DialogueDisplayCandidate &candidate)
{
    OverlaySubtitleShadowObserverResult result;
    if (!m_enabled)
    {
        ++m_droppedBecauseDisabledCount;
        result.droppedBecauseDisabled = true;
        return result;
    }

    const QString before = candidateSignature(candidate);
    ++m_observedCount;
    m_lastObservedUtteranceId = candidate.progressiveUtteranceId;
    m_lastObservedRevision = static_cast<int>(candidate.progressiveRevision);
    m_lastObservedPatchKind = candidate.progressivePatchKind;
    result.observed = true;

    OverlaySubtitleShadowCopyBridge bridge;
    const OverlayStagedCommittedSubtitleCopy copy = bridge.createShadowCopy(candidate);
    ++m_copiedCount;
    result.copied = true;

    if (m_host != nullptr && !m_widgetId.trimmed().isEmpty())
    {
        result.delivered = m_host->deliverDiagnosticShadowSubtitleCopy(m_widgetId, copy);
    }
    if (result.delivered)
    {
        ++m_deliveredCount;
        m_lastDeliveredText = copy.text;
    }
    else
    {
        ++m_deliveryFailureCount;
        result.deliveryFailed = true;
    }

    result.sourceUnchanged = candidateSignature(candidate) == before && !bridge.sourceMutationDetected();
    if (!result.sourceUnchanged)
    {
        m_sourceMutationDetected = true;
    }
    return result;
}

int OverlaySubtitleShadowObserver::observedCount() const
{
    return m_observedCount;
}

int OverlaySubtitleShadowObserver::copiedCount() const
{
    return m_copiedCount;
}

int OverlaySubtitleShadowObserver::deliveredCount() const
{
    return m_deliveredCount;
}

int OverlaySubtitleShadowObserver::droppedBecauseDisabledCount() const
{
    return m_droppedBecauseDisabledCount;
}

int OverlaySubtitleShadowObserver::deliveryFailureCount() const
{
    return m_deliveryFailureCount;
}

bool OverlaySubtitleShadowObserver::sourceMutationDetected() const
{
    return m_sourceMutationDetected;
}

int OverlaySubtitleShadowObserver::publisherForwardCount() const
{
    return m_publisherForwardCount;
}

bool OverlaySubtitleShadowObserver::rewiredCommitGate() const
{
    return m_rewiredCommitGate;
}

QString OverlaySubtitleShadowObserver::lastObservedUtteranceId() const
{
    return m_lastObservedUtteranceId;
}

int OverlaySubtitleShadowObserver::lastObservedRevision() const
{
    return m_lastObservedRevision;
}

QString OverlaySubtitleShadowObserver::lastObservedPatchKind() const
{
    return m_lastObservedPatchKind;
}

QString OverlaySubtitleShadowObserver::lastDeliveredText() const
{
    return m_lastDeliveredText;
}

QString OverlaySubtitleShadowObserver::candidateSignature(const DialogueDisplayCandidate &candidate)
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
