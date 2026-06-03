#include "ui/overlay_host/overlay_widget_layout_manager.h"

#include <algorithm>

OverlayLayoutResult OverlayWidgetLayoutManager::computeGeometry(const OverlayWidgetDescriptor &descriptor,
                                                                const OverlayLayoutContext &context) const
{
    const QRect contentArea = contentAreaFor(context, descriptor.geometry);
    if (!contentArea.isValid() || contentArea.isEmpty())
    {
        return {{}, false, false, QStringLiteral("invalid_content_area")};
    }

    const QSize size = normalizedSize(descriptor.geometry.preferredSize, contentArea);
    const QRect initial = anchoredRect(descriptor.geometry.anchor, size, contentArea);
    const QRect repaired = repairedInto(initial, contentArea);
    const bool targetWasClipped = context.targetWindowRect.isValid()
        && context.screenGeometry.isValid()
        && !context.screenGeometry.contains(context.targetWindowRect);
    const bool sizeWasClipped = descriptor.geometry.preferredSize.isValid()
        && descriptor.geometry.preferredSize != size;
    const bool wasRepaired = repaired != initial || targetWasClipped || sizeWasClipped;

    return {repaired, repaired.isValid() && !repaired.isEmpty(), wasRepaired,
            wasRepaired ? QStringLiteral("repaired_into_safe_area") : QStringLiteral("computed")};
}

QRect OverlayWidgetLayoutManager::contentAreaFor(const OverlayLayoutContext &context,
                                                 const OverlayWidgetGeometryPreference &preference)
{
    QRect base = context.targetWindowRect.isValid() && !context.targetWindowRect.isEmpty()
        ? context.targetWindowRect
        : context.screenGeometry;

    if (context.screenGeometry.isValid() && !context.screenGeometry.isEmpty())
    {
        base = base.intersected(context.screenGeometry);
    }

    const QMargins combinedMargins(preference.margins.left() + context.safeMargins.left(),
                                   preference.margins.top() + context.safeMargins.top(),
                                   preference.margins.right() + context.safeMargins.right(),
                                   preference.margins.bottom() + context.safeMargins.bottom());
    return base.marginsRemoved(combinedMargins);
}

QSize OverlayWidgetLayoutManager::normalizedSize(const QSize &preferredSize, const QRect &contentArea)
{
    const int width = std::clamp(preferredSize.isValid() ? preferredSize.width() : 420, 1, contentArea.width());
    const int height = std::clamp(preferredSize.isValid() ? preferredSize.height() : 160, 1, contentArea.height());
    return QSize(width, height);
}

QRect OverlayWidgetLayoutManager::anchoredRect(const OverlayAnchor anchor, const QSize &size, const QRect &contentArea)
{
    switch (anchor)
    {
    case OverlayAnchor::BottomCenter:
        return QRect(contentArea.center().x() - size.width() / 2,
                     contentArea.bottom() - size.height() + 1,
                     size.width(),
                     size.height());
    case OverlayAnchor::RightSide:
        return QRect(contentArea.right() - size.width() + 1,
                     contentArea.center().y() - size.height() / 2,
                     size.width(),
                     size.height());
    case OverlayAnchor::TopRight:
        return QRect(contentArea.right() - size.width() + 1,
                     contentArea.top(),
                     size.width(),
                     size.height());
    case OverlayAnchor::CenterOverlay:
        return QRect(contentArea.center().x() - size.width() / 2,
                     contentArea.center().y() - size.height() / 2,
                     size.width(),
                     size.height());
    }

    return QRect(contentArea.topLeft(), size);
}

QRect OverlayWidgetLayoutManager::repairedInto(const QRect &rect, const QRect &contentArea)
{
    QRect repaired = rect;
    if (repaired.left() < contentArea.left())
    {
        repaired.moveLeft(contentArea.left());
    }
    if (repaired.top() < contentArea.top())
    {
        repaired.moveTop(contentArea.top());
    }
    if (repaired.right() > contentArea.right())
    {
        repaired.moveRight(contentArea.right());
    }
    if (repaired.bottom() > contentArea.bottom())
    {
        repaired.moveBottom(contentArea.bottom());
    }
    return repaired.intersected(contentArea);
}
