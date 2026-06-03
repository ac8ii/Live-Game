#include "ui/overlay_host/overlay_widget_descriptor.h"

QString overlayWidgetTypeName(const OverlayWidgetType type)
{
    switch (type)
    {
    case OverlayWidgetType::Subtitle:
        return QStringLiteral("subtitle");
    case OverlayWidgetType::FeedMini:
        return QStringLiteral("feed_mini");
    case OverlayWidgetType::QuestAssist:
        return QStringLiteral("quest_assist");
    case OverlayWidgetType::Nyra:
        return QStringLiteral("nyra");
    case OverlayWidgetType::DiagnosticShell:
        return QStringLiteral("diagnostic_shell");
    case OverlayWidgetType::DiagnosticSubtitleShell:
        return QStringLiteral("diagnostic_subtitle_shell");
    case OverlayWidgetType::Debug:
        return QStringLiteral("debug");
    case OverlayWidgetType::Probe:
        return QStringLiteral("probe");
    }
    return QStringLiteral("unknown");
}

QString overlayWidgetLayerName(const OverlayWidgetLayer layer)
{
    switch (layer)
    {
    case OverlayWidgetLayer::FeedMini:
        return QStringLiteral("feed_mini");
    case OverlayWidgetLayer::QuestAssist:
        return QStringLiteral("quest_assist");
    case OverlayWidgetLayer::Diagnostics:
        return QStringLiteral("diagnostics");
    case OverlayWidgetLayer::Subtitle:
        return QStringLiteral("subtitle");
    case OverlayWidgetLayer::Debug:
        return QStringLiteral("debug");
    }
    return QStringLiteral("unknown");
}

QString overlayAnchorName(const OverlayAnchor anchor)
{
    switch (anchor)
    {
    case OverlayAnchor::BottomCenter:
        return QStringLiteral("bottom_center");
    case OverlayAnchor::RightSide:
        return QStringLiteral("right_side");
    case OverlayAnchor::TopRight:
        return QStringLiteral("top_right");
    case OverlayAnchor::CenterOverlay:
        return QStringLiteral("center_overlay");
    }
    return QStringLiteral("unknown");
}
