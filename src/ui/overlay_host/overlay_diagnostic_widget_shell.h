#pragma once

#include "ui/overlay_host/overlay_widget.h"

#include <QWidget>

class QLabel;

class OverlayDiagnosticWidgetShell final : public QWidget, public IOverlayWidget
{
public:
    explicit OverlayDiagnosticWidgetShell(QString widgetId, QWidget *parent = nullptr);
    ~OverlayDiagnosticWidgetShell() override = default;

    QString widgetId() const override;
    OverlayWidgetType widgetType() const override;
    OverlayWidgetLayer zOrderLayer() const override;
    OverlayWidgetGeometryPreference geometryPreference() const override;

    bool initialize() override;
    void shutdown() override;
    void updateGeometry(const QRect &geometry) override;
    void setVisible(bool visible) override;
    bool isVisible() const override;
    bool isInteractive() const override;
    bool isClickThrough() const override;

    bool inputTransparent() const;
    bool noFocusPolicy() const;
    bool nonInteractivePolicy() const;

private:
    QString m_widgetId;
    OverlayWidgetGeometryPreference m_geometryPreference;
    QLabel *m_label = nullptr;
    bool m_initialized = false;
    bool m_visible = false;
};

