#include "ui/widgets/PixelPanel.hpp"

#include <QLinearGradient>
#include <QPainter>
#include <QPaintEvent>

#include "ui/theme/PixelTheme.hpp"

namespace livegame::ui
{

PixelPanel::PixelPanel(const Type type, QWidget *parent)
    : QFrame(parent)
    , m_type(type)
{
    setFrameShape(QFrame::NoFrame);
    setAttribute(Qt::WA_StyledBackground, false);
    setAttribute(Qt::WA_NoSystemBackground, true);
}

PixelPanel::Type PixelPanel::panelType() const
{
    return m_type;
}

void PixelPanel::setPanelType(const Type type)
{
    if (m_type == type)
    {
        return;
    }
    m_type = type;
    update();
}

void PixelPanel::paintEvent(QPaintEvent *event)
{
    Q_UNUSED(event)

    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing, false);
    painter.setRenderHint(QPainter::SmoothPixmapTransform, false);

    const QRect target = rect();
    if (target.isEmpty())
    {
        return;
    }

    switch (m_type)
    {
    case Type::ParchmentCard:
        paintParchment(painter, target, false);
        break;
    case Type::TranslationLog:
        paintParchment(painter, target, true);
        break;
    case Type::Footer:
        paintFooter(painter, target);
        break;
    case Type::Banner:
        paintBanner(painter, target);
        break;
    case Type::Dark:
    case Type::Sidebar:
    case Type::Main:
    case Type::DarkCard:
        paintPanel(painter, target);
        break;
    }
}

void PixelPanel::paintPanel(QPainter &painter, const QRect &target) const
{
    const PixelTheme &theme = PixelTheme::instance();

    QColor fill = theme.color(PixelTheme::ColorRole::MainPanel);
    int border = 4;
    if (m_type == Type::Sidebar)
    {
        fill = theme.color(PixelTheme::ColorRole::SidebarBackground);
        border = 5;
    }
    else if (m_type == Type::DarkCard)
    {
        fill = theme.color(PixelTheme::ColorRole::RaisedPanel);
        border = 3;
    }
    else if (m_type == Type::Dark)
    {
        fill = theme.color(PixelTheme::ColorRole::PanelDeep);
        border = 3;
    }

    drawPixelFrame(painter,
                   target,
                   fill,
                   theme.color(PixelTheme::ColorRole::BorderDark),
                   theme.color(PixelTheme::ColorRole::BorderGold),
                   border);

    const QRect inner = target.adjusted(border + 2, border + 2, -border - 2, -border - 2);
    if (!inner.isEmpty())
    {
        QLinearGradient shade(inner.topLeft(), inner.bottomRight());
        shade.setColorAt(0.0, QColor(255, 255, 255, m_type == Type::DarkCard ? 13 : 8));
        shade.setColorAt(0.55, QColor(0, 0, 0, 0));
        shade.setColorAt(1.0, QColor(0, 0, 0, m_type == Type::Main ? 34 : 22));
        painter.fillRect(inner, shade);
        drawDither(painter, inner.adjusted(2, 2, -2, -2), theme.color(PixelTheme::ColorRole::BorderGold), 18, m_type == Type::Main ? 10 : 7);
    }
}

void PixelPanel::paintParchment(QPainter &painter, const QRect &target, const bool translationLog) const
{
    const PixelTheme &theme = PixelTheme::instance();
    const int border = translationLog ? 6 : 4;

    drawPixelFrame(painter,
                   target,
                   theme.color(PixelTheme::ColorRole::ParchmentBase),
                   theme.color(PixelTheme::ColorRole::BorderDark),
                   theme.color(PixelTheme::ColorRole::BorderGold),
                   border);

    QRect inner = target.adjusted(border + 5, border + 5, -border - 5, -border - 5);
    if (!translationLog)
    {
        inner = target.adjusted(border + 3, border + 3, -border - 3, -border - 3);
    }
    if (inner.isEmpty())
    {
        return;
    }

    QLinearGradient paper(inner.topLeft(), inner.bottomLeft());
    paper.setColorAt(0.0, theme.color(PixelTheme::ColorRole::ParchmentSoft));
    paper.setColorAt(0.58, theme.color(PixelTheme::ColorRole::ParchmentBase));
    paper.setColorAt(1.0, theme.color(PixelTheme::ColorRole::ParchmentShadow).lighter(118));
    painter.fillRect(inner, paper);

    painter.fillRect(inner.adjusted(3, 3, -3, -3), QColor(36, 23, 14, translationLog ? 18 : 22));
    drawDither(painter, inner.adjusted(8, 8, -8, -8), QColor(36, 23, 14), 19, translationLog ? 14 : 11);

    painter.setPen(QColor(36, 23, 14, 74));
    painter.drawRect(inner.adjusted(1, 1, -2, -2));
}

void PixelPanel::paintFooter(QPainter &painter, const QRect &target) const
{
    const PixelTheme &theme = PixelTheme::instance();
    painter.fillRect(target, theme.color(PixelTheme::ColorRole::PanelDeep));
    painter.fillRect(target.adjusted(0, 0, 0, -target.height() + 3), theme.color(PixelTheme::ColorRole::BorderGold).darker(108));
    painter.fillRect(target.adjusted(0, 3, 0, -target.height() + 5), theme.color(PixelTheme::ColorRole::BorderDark));

    const int y = target.bottom() - 10;
    for (int x = target.left() + 16; x < target.right(); x += 58)
    {
        painter.fillRect(QRect(x, y, 38, 3), theme.color(PixelTheme::ColorRole::BorderIron));
        painter.fillRect(QRect(x + 39, y - 2, 7, 7), theme.color(PixelTheme::ColorRole::BorderGold));
        painter.fillRect(QRect(x + 41, y, 3, 3), theme.color(PixelTheme::ColorRole::PanelDeep));
    }
}

void PixelPanel::paintBanner(QPainter &painter, const QRect &target) const
{
    const PixelTheme &theme = PixelTheme::instance();
    painter.fillRect(target, Qt::transparent);

    QRect banner = target.adjusted(10, 10, -10, -18);
    if (banner.height() < 28)
    {
        banner = target.adjusted(6, 6, -6, -6);
    }

    drawPixelFrame(painter,
                   banner,
                   theme.color(PixelTheme::ColorRole::AccentCrimson),
                   theme.color(PixelTheme::ColorRole::BorderDark),
                   theme.color(PixelTheme::ColorRole::BorderGold),
                   4);

    const QRect cloth = banner.adjusted(8, 8, -8, -8);
    painter.fillRect(cloth, theme.color(PixelTheme::ColorRole::AccentCrimson).lighter(118));
    painter.fillRect(cloth.adjusted(0, cloth.height() / 2, 0, 0), QColor(38, 12, 12, 72));
    drawDither(painter, cloth, QColor(20, 8, 8), 14, 18);

    const int notchWidth = qMin(44, cloth.width() / 4);
    const QRect notch(cloth.center().x() - notchWidth / 2, cloth.bottom() - 1, notchWidth, 9);
    painter.fillRect(notch, theme.color(PixelTheme::ColorRole::AccentCrimson).darker(116));
    painter.fillRect(QRect(notch.left(), notch.top(), 4, notch.height()), theme.color(PixelTheme::ColorRole::BorderDark));
    painter.fillRect(QRect(notch.right() - 3, notch.top(), 4, notch.height()), theme.color(PixelTheme::ColorRole::BorderDark));
}

void PixelPanel::drawPixelFrame(QPainter &painter,
                                const QRect &target,
                                const QColor &fill,
                                const QColor &edge,
                                const QColor &highlight,
                                const int thickness) const
{
    if (target.isEmpty())
    {
        return;
    }

    painter.fillRect(target, edge);
    QRect r = target.adjusted(thickness, thickness, -thickness, -thickness);
    if (r.isEmpty())
    {
        return;
    }
    painter.fillRect(r, highlight.darker(128));
    r.adjust(thickness / 2 + 1, thickness / 2 + 1, -thickness / 2 - 1, -thickness / 2 - 1);
    if (r.isEmpty())
    {
        return;
    }
    painter.fillRect(r, fill);

    const int corner = qMax(8, thickness * 3);
    painter.fillRect(QRect(target.left(), target.top(), corner, thickness), highlight);
    painter.fillRect(QRect(target.left(), target.top(), thickness, corner), highlight.darker(112));
    painter.fillRect(QRect(target.right() - corner + 1, target.top(), corner, thickness), highlight.darker(118));
    painter.fillRect(QRect(target.left(), target.bottom() - thickness + 1, corner, thickness), edge.lighter(132));
    painter.fillRect(QRect(target.right() - corner + 1, target.bottom() - thickness + 1, corner, thickness), edge.lighter(126));

    const int block = qMax(4, thickness + 2);
    painter.fillRect(QRect(target.left() + thickness, target.top() + thickness, block, block), edge);
    painter.fillRect(QRect(target.right() - thickness - block + 1, target.top() + thickness, block, block), edge);
    painter.fillRect(QRect(target.left() + thickness, target.bottom() - thickness - block + 1, block, block), edge);
    painter.fillRect(QRect(target.right() - thickness - block + 1, target.bottom() - thickness - block + 1, block, block), edge);
}

void PixelPanel::drawDither(QPainter &painter, const QRect &target, const QColor &color, const int step, const int alpha) const
{
    if (target.isEmpty() || step <= 0 || alpha <= 0)
    {
        return;
    }

    QColor pixel = color;
    pixel.setAlpha(alpha);
    for (int y = target.top(); y <= target.bottom(); y += step)
    {
        for (int x = target.left() + ((y / step) % 2) * (step / 2); x <= target.right(); x += step)
        {
            painter.fillRect(QRect(x, y, 2, 2), pixel);
        }
    }
}

} // namespace livegame::ui
