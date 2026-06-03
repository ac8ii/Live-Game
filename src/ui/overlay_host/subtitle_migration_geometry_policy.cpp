#include "ui/overlay_host/subtitle_migration_geometry_policy.h"

QRect SubtitleMigrationGeometryPolicy::protectedSubtitleArea(const QRect &targetRect)
{
    if (!targetRect.isValid() || targetRect.isEmpty())
    {
        return {};
    }
    const int bandHeight = qMin(220, qMax(1, targetRect.height()));
    return QRect(targetRect.left(),
                 targetRect.bottom() - bandHeight + 1,
                 targetRect.width(),
                 bandHeight);
}

SubtitleMigrationGeometryPolicyResult SubtitleMigrationGeometryPolicy::selectSafeGeometry(
    const SubtitleMigrationGeometryPolicyRequest &request) const
{
    SubtitleMigrationGeometryPolicyResult result;
    result.protectedSubtitleArea = protectedSubtitleArea(request.targetRect);

    if (!request.targetRect.isValid() || request.targetRect.isEmpty())
    {
        result.reason = QStringLiteral("invalid_target_geometry");
        return result;
    }
    if (!request.screenRect.isValid() || request.screenRect.isEmpty())
    {
        result.reason = QStringLiteral("invalid_screen_geometry");
        return result;
    }
    if (!request.preferredSize.isValid() || request.preferredSize.isEmpty())
    {
        result.reason = QStringLiteral("invalid_preferred_size");
        return result;
    }

    OverlayLayoutContext context;
    context.targetWindowRect = request.targetRect;
    context.screenGeometry = request.screenRect;
    context.devicePixelRatio = request.devicePixelRatio > 0.0 ? request.devicePixelRatio : 1.0;
    OverlayWidgetLayoutManager layoutManager;

    for (const OverlayAnchor anchor : candidateAnchors())
    {
        OverlayWidgetDescriptor descriptor;
        descriptor.id = QStringLiteral("subtitle_migration_geometry_policy");
        descriptor.type = OverlayWidgetType::DiagnosticSubtitleShell;
        descriptor.layer = OverlayWidgetLayer::Diagnostics;
        descriptor.geometry.anchor = anchor;
        descriptor.geometry.preferredSize = request.preferredSize;
        descriptor.geometry.margins = request.margins;
        descriptor.clickThrough = true;
        descriptor.interactiveAllowed = false;

        const OverlayLayoutResult layout = layoutManager.computeGeometry(descriptor, context);
        if (!layout.valid || layout.geometry.isEmpty())
        {
            continue;
        }
        if (!request.screenRect.intersects(layout.geometry))
        {
            continue;
        }
        if (result.protectedSubtitleArea.isValid()
            && layout.geometry.intersects(result.protectedSubtitleArea))
        {
            continue;
        }

        result.valid = true;
        result.repaired = layout.repaired;
        result.anchor = anchor;
        result.geometry = layout.geometry;
        result.reason = layout.repaired
            ? QStringLiteral("safe_geometry_repaired")
            : QStringLiteral("safe_geometry_selected");
        return result;
    }

    result.reason = QStringLiteral("no_safe_geometry_outside_protected_subtitle_area");
    return result;
}

QVector<OverlayAnchor> SubtitleMigrationGeometryPolicy::candidateAnchors()
{
    return {
        OverlayAnchor::TopRight,
        OverlayAnchor::RightSide,
        OverlayAnchor::CenterOverlay
    };
}
