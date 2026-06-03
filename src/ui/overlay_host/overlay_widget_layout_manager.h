#pragma once

#include "ui/overlay_host/overlay_widget_descriptor.h"

#include <QString>

struct OverlayLayoutContext
{
    QRect targetWindowRect;
    QRect screenGeometry;
    QMargins safeMargins = QMargins(16, 16, 16, 16);
    qreal devicePixelRatio = 1.0;
};

struct OverlayLayoutResult
{
    QRect geometry;
    bool valid = false;
    bool repaired = false;
    QString reason;
};

class OverlayWidgetLayoutManager final
{
public:
    OverlayLayoutResult computeGeometry(const OverlayWidgetDescriptor &descriptor,
                                        const OverlayLayoutContext &context) const;

private:
    static QRect contentAreaFor(const OverlayLayoutContext &context,
                                const OverlayWidgetGeometryPreference &preference);
    static QSize normalizedSize(const QSize &preferredSize, const QRect &contentArea);
    static QRect anchoredRect(OverlayAnchor anchor, const QSize &size, const QRect &contentArea);
    static QRect repairedInto(const QRect &rect, const QRect &contentArea);
};

