#pragma once

#include <QMargins>
#include <QRect>
#include <QSize>
#include <QString>

enum class OverlayWidgetType
{
    Subtitle,
    FeedMini,
    QuestAssist,
    Nyra,
    DiagnosticShell,
    DiagnosticSubtitleShell,
    Debug,
    Probe
};

enum class OverlayWidgetLayer
{
    FeedMini = 100,
    QuestAssist = 200,
    Diagnostics = 250,
    Subtitle = 300,
    Debug = 1000
};

enum class OverlayAnchor
{
    BottomCenter,
    RightSide,
    TopRight,
    CenterOverlay
};

struct OverlayWidgetGeometryPreference
{
    OverlayAnchor anchor = OverlayAnchor::BottomCenter;
    QSize preferredSize = QSize(420, 160);
    QMargins margins = QMargins(24, 24, 24, 24);
};

struct OverlayWidgetDescriptor
{
    QString id;
    OverlayWidgetType type = OverlayWidgetType::Probe;
    OverlayWidgetLayer layer = OverlayWidgetLayer::FeedMini;
    OverlayWidgetGeometryPreference geometry;
    bool defaultVisible = false;
    bool clickThrough = true;
    bool interactiveAllowed = false;
};

QString overlayWidgetTypeName(OverlayWidgetType type);
QString overlayWidgetLayerName(OverlayWidgetLayer layer);
QString overlayAnchorName(OverlayAnchor anchor);
