#pragma once

#include "ui/overlay_host/overlay_widget.h"

#include <QHash>
#include <QStringList>
#include <QVector>

enum class OverlayWidgetRegistrationResult
{
    Registered,
    DuplicateRejected,
    InvalidWidget
};

class OverlayWidgetRegistry final
{
public:
    OverlayWidgetRegistrationResult registerWidget(IOverlayWidget *widget);
    bool unregisterWidget(const QString &widgetId);
    IOverlayWidget *widget(const QString &widgetId) const;
    QVector<IOverlayWidget *> widgetsInRegistrationOrder() const;
    QStringList widgetIdsInRegistrationOrder() const;
    int count() const;
    void clear();

private:
    QHash<QString, IOverlayWidget *> m_widgetsById;
    QVector<QString> m_registrationOrder;
};
