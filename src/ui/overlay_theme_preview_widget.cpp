#include "ui/overlay_theme_preview_widget.h"

#include <QFont>
#include <QPainter>
#include <QTextOption>

#include "ui/overlay_theme.h"

namespace
{

QString previewText()
{
    return QStringLiteral("معاينة حية للنص المترجم داخل المشهد الحالي.");
}

} // namespace

OverlayThemePreviewWidget::OverlayThemePreviewWidget(QWidget *parent)
    : QWidget(parent)
{
    setMinimumHeight(150);
}

void OverlayThemePreviewWidget::applySettings(const AppSettings &settings)
{
    m_settings = settings;
    update();
}

QSize OverlayThemePreviewWidget::sizeHint() const
{
    return QSize(320, 156);
}

void OverlayThemePreviewWidget::paintEvent(QPaintEvent *event)
{
    Q_UNUSED(event);

    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing, true);

    painter.fillRect(rect(), QColor(13, 17, 26));

    const OverlayTheme theme = OverlayThemeManager::resolve(m_settings);
    const QRectF panelRect = rect().adjusted(18.0, 22.0, -18.0, -22.0);
    const QMargins margins = OverlayThemeManager::chromeMarginsFor(theme, static_cast<int>(panelRect.width()), 2);
    OverlayThemeManager::paintPanel(&painter, panelRect, theme, margins);
    const QRectF textRect = panelRect.adjusted(margins.left(),
                                               margins.top(),
                                               -margins.right(),
                                               -margins.bottom());

    QFont font(QStringLiteral("Segoe UI"));
    font.setPointSize(qBound(18, OverlayThemeManager::resolvedOverlayFontSize(m_settings) - 4, 34));
    font.setWeight(static_cast<QFont::Weight>(theme.fontWeight));
    painter.setFont(font);

    QTextOption option;
    option.setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    option.setWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
    option.setTextDirection(Qt::RightToLeft);

    if (theme.textShadowEnabled)
    {
        painter.setPen(theme.textShadowColor);
        painter.drawText(textRect.translated(1.0, 1.0), previewText(), option);
    }

    painter.setPen(theme.textColor);
    painter.drawText(textRect, previewText(), option);
}
