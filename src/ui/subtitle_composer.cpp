#include "ui/subtitle_composer.h"

#include "core/utility.h"

namespace
{

QString normalized(const QString &text)
{
    return Utility::normalizeDisplayText(text);
}

} // namespace

bool SubtitleComposer::canCompose(const SubtitleComposerInput &input) const
{
    return input.speakerSlot > 0
        && !input.turnId.trimmed().isEmpty()
        && !normalized(input.text).isEmpty();
}

ComposedSubtitleUnit SubtitleComposer::compose(const SubtitleComposerInput &input)
{
    ComposedSubtitleUnit unit;
    if (!canCompose(input))
    {
        return unit;
    }

    const SubtitleVisualSlot inputSlot = slotFromInput(input);
    unit.updatedExistingSlot = false;
    if (m_primary.active && isSameTurn(m_primary, input))
    {
        m_primary = inputSlot;
        unit.updatedExistingSlot = true;
    }
    else if (m_secondary.active && isSameTurn(m_secondary, input))
    {
        m_secondary = inputSlot;
        unit.updatedExistingSlot = true;
    }
    else if (m_primary.active && isSameSpeakerSlot(m_primary, input))
    {
        m_primary = inputSlot;
        unit.updatedExistingSlot = true;
    }
    else if (m_secondary.active && isSameSpeakerSlot(m_secondary, input))
    {
        m_secondary = inputSlot;
        unit.updatedExistingSlot = true;
    }
    else if (m_primary.active
             && m_primary.speakerSlot > 0
             && input.speakerSlot > 0
             && m_primary.speakerSlot == input.speakerSlot)
    {
        m_primary = inputSlot;
    }
    else if (m_secondary.active
             && m_secondary.speakerSlot > 0
             && input.speakerSlot > 0
             && m_secondary.speakerSlot == input.speakerSlot)
    {
        m_secondary = inputSlot;
    }
    else if (!m_primary.active)
    {
        m_primary = inputSlot;
    }
    else if (!m_secondary.active)
    {
        m_secondary = inputSlot;
    }
    else
    {
        m_primary = m_secondary;
        m_secondary = inputSlot;
    }

    const QList<SubtitleVisualSlot> visualSlots = activeSlotsInDisplayOrder();
    QStringList lines;
    lines.reserve(visualSlots.size());
    for (const SubtitleVisualSlot &slot : visualSlots)
    {
        lines.append(normalized(slot.text));
    }

    unit.text = lines.join(QLatin1Char('\n'));
    unit.renderedText = renderFrameText(visualSlots);
    unit.subtitleUnitId = inputSlot.subtitleUnitId;
    unit.logicalRequestId = inputSlot.logicalRequestId;
    unit.turnId = inputSlot.turnId;
    unit.segmentLineageId = inputSlot.segmentLineageId;
    unit.speakerId = inputSlot.speakerId;
    unit.speakerSlot = inputSlot.speakerSlot;
    unit.slotCount = visualSlots.size();
    unit.multiSpeakerFrame = visualSlots.size() > 1;
    Q_ASSERT(unit.logicalRequestId == inputSlot.logicalRequestId);
    Q_ASSERT(unit.turnId == inputSlot.turnId);
    Q_ASSERT(unit.speakerSlot == inputSlot.speakerSlot);
    return unit;
}

void SubtitleComposer::reset()
{
    m_primary = SubtitleVisualSlot{};
    m_secondary = SubtitleVisualSlot{};
}

void SubtitleComposer::expireFrame()
{
    reset();
}

void SubtitleComposer::setSpeakerAccentsEnabled(const bool enabled)
{
    m_speakerAccentsEnabled = enabled;
}

SubtitleComposer::SubtitleVisualSlot SubtitleComposer::slotFromInput(const SubtitleComposerInput &input)
{
    SubtitleVisualSlot slot;
    slot.text = normalized(input.text);
    slot.subtitleUnitId = input.subtitleUnitId.trimmed();
    slot.logicalRequestId = input.logicalRequestId.trimmed();
    slot.turnId = input.turnId.trimmed();
    slot.segmentLineageId = input.segmentLineageId.trimmed();
    slot.speakerId = input.speakerId.trimmed();
    slot.speakerSlot = input.speakerSlot;
    slot.sequence = input.sequence;
    slot.sourceRevision = input.sourceRevision;
    slot.provisional = input.provisional;
    slot.updatedAtMs = input.updatedAtMs;
    slot.active = !slot.text.isEmpty();
    return slot;
}

bool SubtitleComposer::isSameTurn(const SubtitleVisualSlot &slot, const SubtitleComposerInput &input)
{
    if (isSameSubtitleUnit(slot, input))
    {
        return true;
    }

    return slot.active
        && !slot.turnId.trimmed().isEmpty()
        && slot.turnId.compare(input.turnId.trimmed(), Qt::CaseInsensitive) == 0;
}

bool SubtitleComposer::isSameSubtitleUnit(const SubtitleVisualSlot &slot, const SubtitleComposerInput &input)
{
    return slot.active
        && !slot.subtitleUnitId.trimmed().isEmpty()
        && !input.subtitleUnitId.trimmed().isEmpty()
        && slot.subtitleUnitId.compare(input.subtitleUnitId.trimmed(), Qt::CaseInsensitive) == 0;
}

bool SubtitleComposer::isSameSpeakerSlot(const SubtitleVisualSlot &slot, const SubtitleComposerInput &input)
{
    const QString inputLineage = input.segmentLineageId.trimmed();
    const bool compatibleLineage = slot.segmentLineageId.trimmed().isEmpty()
        || inputLineage.isEmpty()
        || slot.segmentLineageId.compare(inputLineage, Qt::CaseInsensitive) == 0;
    return slot.active
        && slot.speakerSlot > 0
        && input.speakerSlot > 0
        && slot.speakerSlot == input.speakerSlot
        && compatibleLineage;
}

QString SubtitleComposer::accentColorForSlot(const int speakerSlot)
{
    return speakerSlot == 2 ? QStringLiteral("#f0c36a") : QStringLiteral("#7cc7ff");
}

QString SubtitleComposer::renderLine(const SubtitleVisualSlot &slot) const
{
    const QString escapedText = normalized(slot.text).toHtmlEscaped();
    if (!m_speakerAccentsEnabled || slot.speakerSlot <= 0)
    {
        return escapedText;
    }

    return QStringLiteral("<span style=\"color:%1; font-weight:700;\">&#9474;</span>&nbsp;<span>%2</span>")
        .arg(accentColorForSlot(slot.speakerSlot), escapedText);
}

QString SubtitleComposer::renderFrameText(const QList<SubtitleVisualSlot> &visualSlots) const
{
    QStringList lines;
    lines.reserve(visualSlots.size());
    for (const SubtitleVisualSlot &slot : visualSlots)
    {
        const QString renderedLine = renderLine(slot);
        if (!renderedLine.isEmpty())
        {
            lines.append(renderedLine);
        }
    }

    return lines.join(QStringLiteral("<br/>"));
}

QList<SubtitleComposer::SubtitleVisualSlot> SubtitleComposer::activeSlotsInDisplayOrder() const
{
    QList<SubtitleVisualSlot> visualSlots;
    if (m_primary.active)
    {
        visualSlots.append(m_primary);
    }
    if (m_secondary.active
        && (!m_primary.active
            || m_secondary.turnId.compare(m_primary.turnId, Qt::CaseInsensitive) != 0))
    {
        visualSlots.append(m_secondary);
    }
    return visualSlots;
}
