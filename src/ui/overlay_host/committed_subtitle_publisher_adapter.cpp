#include "ui/overlay_host/committed_subtitle_publisher_adapter.h"

#include <QStringList>

CommittedSubtitlePublisherAdapter::CommittedSubtitlePublisherAdapter(CommittedSubtitlePublisher *target)
    : m_target(target)
{
}

void CommittedSubtitlePublisherAdapter::setTarget(CommittedSubtitlePublisher *target)
{
    m_target = target;
}

CommittedSubtitlePublisher *CommittedSubtitlePublisherAdapter::target() const
{
    return m_target;
}

void CommittedSubtitlePublisherAdapter::publishCommittedSubtitle(const DialogueDisplayCandidate &candidate)
{
    const QString before = candidateSignature(candidate);
    if (m_target != nullptr)
    {
        m_target->publishCommittedSubtitle(candidate);
        ++m_forwardCount;
    }
    const QString after = candidateSignature(candidate);
    if (before != after)
    {
        ++m_mutationCount;
    }
}

int CommittedSubtitlePublisherAdapter::forwardCount() const
{
    return m_forwardCount;
}

int CommittedSubtitlePublisherAdapter::mutationCount() const
{
    return m_mutationCount;
}

QString CommittedSubtitlePublisherAdapter::candidateSignature(const DialogueDisplayCandidate &candidate)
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

