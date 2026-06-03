#pragma once

#include "ui/overlay_host/overlay_widget_descriptor.h"
#include "ui/overlay_host/overlay_widget_layout_manager.h"

#include <QString>
#include <QVector>

struct SubtitleMigrationGeometryPolicyRequest
{
    QRect targetRect;
    QRect screenRect;
    QSize preferredSize = QSize(560, 120);
    QMargins margins = QMargins(32, 32, 32, 32);
    qreal devicePixelRatio = 1.0;
};

struct SubtitleMigrationGeometryPolicyResult
{
    bool valid = false;
    bool repaired = false;
    OverlayAnchor anchor = OverlayAnchor::TopRight;
    QRect geometry;
    QRect protectedSubtitleArea;
    QString reason;
};

class SubtitleMigrationGeometryPolicy final
{
public:
    SubtitleMigrationGeometryPolicyResult selectSafeGeometry(
        const SubtitleMigrationGeometryPolicyRequest &request) const;

    static QRect protectedSubtitleArea(const QRect &targetRect);

private:
    static QVector<OverlayAnchor> candidateAnchors();
};
