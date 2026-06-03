#pragma once

#include "ui/overlay_host/overlay_widget_descriptor.h"

class IOverlayWidget
{
public:
    virtual ~IOverlayWidget() = default;

    virtual QString widgetId() const = 0;
    virtual OverlayWidgetType widgetType() const = 0;
    virtual OverlayWidgetLayer zOrderLayer() const = 0;
    virtual OverlayWidgetGeometryPreference geometryPreference() const = 0;

    virtual bool initialize() = 0;
    virtual void shutdown() = 0;
    virtual void updateGeometry(const QRect &geometry) = 0;
    virtual void setVisible(bool visible) = 0;
    virtual bool isVisible() const = 0;
    virtual bool isInteractive() const = 0;
    virtual bool isClickThrough() const = 0;
};

