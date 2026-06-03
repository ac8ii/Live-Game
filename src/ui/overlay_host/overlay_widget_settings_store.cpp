#include "ui/overlay_host/overlay_widget_settings_store.h"

void OverlayWidgetSettingsStore::setGeometryPreference(const QString &widgetId,
                                                       const OverlayWidgetGeometryPreference &preference)
{
    m_geometryPreferences.insert(widgetId.trimmed(), preference);
}

OverlayWidgetGeometryPreference OverlayWidgetSettingsStore::geometryPreference(
    const QString &widgetId,
    const OverlayWidgetGeometryPreference &fallback) const
{
    return m_geometryPreferences.value(widgetId.trimmed(), fallback);
}

void OverlayWidgetSettingsStore::setVisible(const QString &widgetId, const bool visible)
{
    m_visibilityByWidgetId.insert(widgetId.trimmed(), visible);
}

bool OverlayWidgetSettingsStore::visible(const QString &widgetId, const bool fallback) const
{
    return m_visibilityByWidgetId.value(widgetId.trimmed(), fallback);
}

void OverlayWidgetSettingsStore::clear()
{
    m_geometryPreferences.clear();
    m_visibilityByWidgetId.clear();
}

