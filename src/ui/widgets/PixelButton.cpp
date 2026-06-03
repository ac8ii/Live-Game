#include "ui/widgets/PixelButton.hpp"

#include <QEnterEvent>
#include <QLinearGradient>
#include <QPainter>
#include <QPaintEvent>
#include <QStyleOptionButton>

#include "ui/theme/PixelTheme.hpp"

namespace livegame::ui
{

PixelButton::PixelButton(const QString &text, const Type type, QWidget *parent)
    : QPushButton(text, parent)
    , m_type(type)
{
    setAttribute(Qt::WA_Hover, true);
    setFlat(true);
    setFont(PixelTheme::instance().font(PixelTheme::FontRole::Button));
}

PixelButton::Type PixelButton::buttonType() const
{
    return m_type;
}

void PixelButton::setButtonType(const Type type)
{
    if (m_type == type)
    {
        return;
    }
    m_type = type;
    update();
}

void PixelButton::paintEvent(QPaintEvent *event)
{
    Q_UNUSED(event)

    QStyleOptionButton option;
    initStyleOption(&option);

    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing, false);
    painter.setRenderHint(QPainter::SmoothPixmapTransform, false);

    const QRect target = rect();
    painter.fillRect(target, QColor(0, 0, 0, 0));
    drawPixelButton(painter, target.adjusted(0, 0, -1, -1));

    if (isDown())
    {
        painter.translate(1, 1);
    }

    painter.setFont(font());
    painter.setPen(textColor());
    QRect textRect = target.adjusted(m_type == Type::Start ? 42 : 12, 2, -12, -2);
    if (!icon().isNull())
    {
        const QSize iconExtent = iconSize().isValid() ? iconSize() : QSize(18, 18);
        const QRect iconRect(textRect.left(), textRect.center().y() - iconExtent.height() / 2, iconExtent.width(), iconExtent.height());
        icon().paint(&painter, iconRect, Qt::AlignCenter, isEnabled() ? QIcon::Normal : QIcon::Disabled);
        textRect.setLeft(iconRect.right() + 8);
    }
    painter.drawText(textRect, Qt::AlignCenter | Qt::TextShowMnemonic, text());
}

void PixelButton::enterEvent(QEnterEvent *event)
{
    m_hovered = true;
    QPushButton::enterEvent(event);
    update();
}

void PixelButton::leaveEvent(QEvent *event)
{
    m_hovered = false;
    QPushButton::leaveEvent(event);
    update();
}

QColor PixelButton::textColor() const
{
    const PixelTheme &theme = PixelTheme::instance();
    if (!isEnabled())
    {
        return theme.color(PixelTheme::ColorRole::TextDim);
    }
    if (m_type == Type::Start || isChecked())
    {
        return theme.color(PixelTheme::ColorRole::TextPrimary);
    }
    return m_type == Type::Tool
        ? theme.color(PixelTheme::ColorRole::TextMuted).lighter(112)
        : theme.color(PixelTheme::ColorRole::TextPrimary);
}

void PixelButton::drawPixelButton(QPainter &painter, const QRect &target) const
{
    if (target.isEmpty())
    {
        return;
    }

    const PixelTheme &theme = PixelTheme::instance();
    const int frame = m_type == Type::Start ? 5 : 3;
    const bool active = isChecked() && isEnabled();

    QColor outer = theme.color(PixelTheme::ColorRole::BorderDark);
    QColor mid = active
        ? theme.color(PixelTheme::ColorRole::BorderGold)
        : theme.color(PixelTheme::ColorRole::BorderIron);
    QColor fillTop;
    QColor fillBottom;

    if (!isEnabled())
    {
        fillTop = theme.color(PixelTheme::ColorRole::MainPanel).darker(114);
        fillBottom = theme.color(PixelTheme::ColorRole::PanelDeep);
        mid = theme.color(PixelTheme::ColorRole::BorderIron).darker(122);
    }
    else if (m_type == Type::Start)
    {
        fillTop = theme.color(PixelTheme::ColorRole::ButtonWoodLight).lighter(m_hovered ? 118 : 104);
        fillBottom = theme.color(PixelTheme::ColorRole::ButtonWood).darker(isDown() ? 122 : 104);
        mid = theme.color(PixelTheme::ColorRole::BorderGold);
    }
    else if (active)
    {
        fillTop = theme.color(PixelTheme::ColorRole::RaisedPanel).lighter(m_hovered ? 122 : 112);
        fillBottom = theme.color(PixelTheme::ColorRole::MainPanel);
    }
    else if (m_type == Type::Tool)
    {
        fillTop = theme.color(PixelTheme::ColorRole::RaisedPanel).lighter(m_hovered ? 110 : 100);
        fillBottom = theme.color(PixelTheme::ColorRole::MainPanel).darker(104);
    }
    else
    {
        fillTop = theme.color(PixelTheme::ColorRole::MainPanel).lighter(m_hovered ? 122 : 110);
        fillBottom = theme.color(PixelTheme::ColorRole::PanelDeep).lighter(112);
    }

    painter.fillRect(target, outer);
    QRect r = target.adjusted(frame, frame, -frame, -frame);
    painter.fillRect(r, mid);
    r.adjust(2, 2, -2, -2);

    QLinearGradient fill(r.topLeft(), r.bottomLeft());
    fill.setColorAt(0.0, fillTop);
    fill.setColorAt(1.0, fillBottom);
    painter.fillRect(r, fill);

    painter.fillRect(QRect(r.left(), r.top(), r.width(), 2), QColor(255, 224, 155, m_hovered || active ? 38 : 24));
    painter.fillRect(QRect(r.left(), r.bottom() - 1, r.width(), 2), QColor(0, 0, 0, isDown() ? 88 : 54));

    const int block = m_type == Type::Start ? 8 : 5;
    painter.fillRect(QRect(target.left() + frame, target.top() + frame, block, block), outer);
    painter.fillRect(QRect(target.right() - frame - block + 1, target.top() + frame, block, block), outer);
    painter.fillRect(QRect(target.left() + frame, target.bottom() - frame - block + 1, block, block), outer);
    painter.fillRect(QRect(target.right() - frame - block + 1, target.bottom() - frame - block + 1, block, block), outer);

    if (m_hovered && isEnabled())
    {
        painter.fillRect(r.adjusted(3, 3, -3, -3), QColor(224, 182, 91, m_type == Type::Start ? 22 : 16));
    }

    if (m_type == Type::Start)
    {
        drawStartOrnament(painter, target);
    }
}

void PixelButton::drawStartOrnament(QPainter &painter, const QRect &target) const
{
    const PixelTheme &theme = PixelTheme::instance();
    const int cx = target.left() + 30;
    const int cy = target.center().y();
    const QColor blade = isEnabled() ? theme.color(PixelTheme::ColorRole::TextMuted).lighter(110) : theme.color(PixelTheme::ColorRole::TextDim);
    const QColor hilt = theme.color(PixelTheme::ColorRole::BorderGold);

    painter.fillRect(QRect(cx - 2, cy - 14, 4, 24), blade);
    painter.fillRect(QRect(cx - 1, cy - 18, 2, 4), blade.lighter(122));
    painter.fillRect(QRect(cx - 11, cy + 4, 22, 4), hilt);
    painter.fillRect(QRect(cx - 3, cy + 8, 6, 9), theme.color(PixelTheme::ColorRole::ButtonWood).darker(120));
    painter.fillRect(QRect(cx - 6, cy + 16, 12, 3), hilt.darker(112));
}

} // namespace livegame::ui
