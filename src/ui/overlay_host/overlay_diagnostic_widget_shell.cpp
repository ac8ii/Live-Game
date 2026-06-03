#include "ui/overlay_host/overlay_diagnostic_widget_shell.h"

#include <QLabel>
#include <QVBoxLayout>

#include <utility>

OverlayDiagnosticWidgetShell::OverlayDiagnosticWidgetShell(QString widgetId, QWidget *parent)
    : QWidget(parent)
    , m_widgetId(std::move(widgetId))
{
    m_geometryPreference.anchor = OverlayAnchor::TopRight;
    m_geometryPreference.preferredSize = QSize(260, 72);
    m_geometryPreference.margins = QMargins(28, 28, 28, 28);

    setWindowFlags(Qt::Tool
                   | Qt::FramelessWindowHint
                   | Qt::WindowStaysOnTopHint
                   | Qt::WindowDoesNotAcceptFocus);
    setAttribute(Qt::WA_ShowWithoutActivating, true);
    setAttribute(Qt::WA_TransparentForMouseEvents, true);
    setFocusPolicy(Qt::NoFocus);

    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(12, 8, 12, 8);
    layout->setSpacing(0);

    m_label = new QLabel(QStringLiteral("OverlayHost Diagnostic Shell"), this);
    m_label->setAlignment(Qt::AlignCenter);
    m_label->setAttribute(Qt::WA_TransparentForMouseEvents, true);
    m_label->setFocusPolicy(Qt::NoFocus);
    layout->addWidget(m_label);

    setStyleSheet(QStringLiteral(
        "OverlayDiagnosticWidgetShell {"
        "background: rgba(20, 24, 32, 190);"
        "border: 1px solid rgba(120, 180, 255, 210);"
        "border-radius: 6px;"
        "}"
        "QLabel {"
        "color: rgb(232, 240, 255);"
        "font-size: 12px;"
        "font-weight: 600;"
        "}"));
    hide();
}

QString OverlayDiagnosticWidgetShell::widgetId() const
{
    return m_widgetId;
}

OverlayWidgetType OverlayDiagnosticWidgetShell::widgetType() const
{
    return OverlayWidgetType::DiagnosticShell;
}

OverlayWidgetLayer OverlayDiagnosticWidgetShell::zOrderLayer() const
{
    return OverlayWidgetLayer::Diagnostics;
}

OverlayWidgetGeometryPreference OverlayDiagnosticWidgetShell::geometryPreference() const
{
    return m_geometryPreference;
}

bool OverlayDiagnosticWidgetShell::initialize()
{
    m_initialized = true;
    QWidget::setVisible(false);
    m_visible = false;
    return true;
}

void OverlayDiagnosticWidgetShell::shutdown()
{
    QWidget::hide();
    m_visible = false;
    m_initialized = false;
}

void OverlayDiagnosticWidgetShell::updateGeometry(const QRect &geometry)
{
    QWidget::setGeometry(geometry);
}

void OverlayDiagnosticWidgetShell::setVisible(const bool visible)
{
    m_visible = visible && m_initialized;
    QWidget::setVisible(m_visible);
}

bool OverlayDiagnosticWidgetShell::isVisible() const
{
    return m_visible && QWidget::isVisible();
}

bool OverlayDiagnosticWidgetShell::isInteractive() const
{
    return false;
}

bool OverlayDiagnosticWidgetShell::isClickThrough() const
{
    return true;
}

bool OverlayDiagnosticWidgetShell::inputTransparent() const
{
    return testAttribute(Qt::WA_TransparentForMouseEvents);
}

bool OverlayDiagnosticWidgetShell::noFocusPolicy() const
{
    return focusPolicy() == Qt::NoFocus && (windowFlags() & Qt::WindowDoesNotAcceptFocus);
}

bool OverlayDiagnosticWidgetShell::nonInteractivePolicy() const
{
    return !isInteractive();
}
