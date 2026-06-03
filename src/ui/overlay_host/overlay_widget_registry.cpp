#include "ui/overlay_host/overlay_widget_registry.h"

OverlayWidgetRegistrationResult OverlayWidgetRegistry::registerWidget(IOverlayWidget *widget)
{
    if (widget == nullptr || widget->widgetId().trimmed().isEmpty())
    {
        return OverlayWidgetRegistrationResult::InvalidWidget;
    }

    const QString widgetId = widget->widgetId().trimmed();
    if (m_widgetsById.contains(widgetId))
    {
        return OverlayWidgetRegistrationResult::DuplicateRejected;
    }

    m_widgetsById.insert(widgetId, widget);
    m_registrationOrder.push_back(widgetId);
    return OverlayWidgetRegistrationResult::Registered;
}

bool OverlayWidgetRegistry::unregisterWidget(const QString &widgetId)
{
    const QString normalizedId = widgetId.trimmed();
    if (!m_widgetsById.remove(normalizedId))
    {
        return false;
    }

    m_registrationOrder.removeAll(normalizedId);
    return true;
}

IOverlayWidget *OverlayWidgetRegistry::widget(const QString &widgetId) const
{
    return m_widgetsById.value(widgetId.trimmed(), nullptr);
}

QVector<IOverlayWidget *> OverlayWidgetRegistry::widgetsInRegistrationOrder() const
{
    QVector<IOverlayWidget *> widgets;
    widgets.reserve(m_registrationOrder.size());
    for (const QString &widgetId : m_registrationOrder)
    {
        IOverlayWidget *registeredWidget = m_widgetsById.value(widgetId, nullptr);
        if (registeredWidget != nullptr)
        {
            widgets.push_back(registeredWidget);
        }
    }
    return widgets;
}

QStringList OverlayWidgetRegistry::widgetIdsInRegistrationOrder() const
{
    QStringList ids;
    ids.reserve(m_registrationOrder.size());
    for (const QString &widgetId : m_registrationOrder)
    {
        if (m_widgetsById.contains(widgetId))
        {
            ids.push_back(widgetId);
        }
    }
    return ids;
}

int OverlayWidgetRegistry::count() const
{
    return m_widgetsById.size();
}

void OverlayWidgetRegistry::clear()
{
    m_widgetsById.clear();
    m_registrationOrder.clear();
}

