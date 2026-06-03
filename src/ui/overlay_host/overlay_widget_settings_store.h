#pragma once

#include "ui/overlay_host/overlay_widget_descriptor.h"

#include <QHash>

class OverlayWidgetSettingsStore final
{
public:
    void setGeometryPreference(const QString &widgetId, const OverlayWidgetGeometryPreference &preference);
    OverlayWidgetGeometryPreference geometryPreference(const QString &widgetId,
                                                       const OverlayWidgetGeometryPreference &fallback) const;

    void setVisible(const QString &widgetId, bool visible);
    bool visible(const QString &widgetId, bool fallback) const;

    void clear();

private:
    QHash<QString, OverlayWidgetGeometryPreference> m_geometryPreferences;
    QHash<QString, bool> m_visibilityByWidgetId;
};

