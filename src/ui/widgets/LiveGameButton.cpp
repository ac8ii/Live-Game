#include "ui/widgets/LiveGameButton.hpp"

#include <QEnterEvent>
#include <QIcon>
#include <QPainter>
#include <QPainterPath>
#include <QPaintEvent>
#include <QStyleOptionButton>

#include "ui/theme/LiveGameDesignTokens.hpp"

namespace livegame::ui
{

namespace
{

int radiusForRole(const LiveGameButton::Role role)
{
    switch (role)
    {
    case LiveGameButton::Role::Primary:
        return LiveGameDesignTokens::radiusMedium();
    case LiveGameButton::Role::Segment:
    case LiveGameButton::Role::Tab:
    case LiveGameButton::Role::Ghost:
    case LiveGameButton::Role::Secondary:
    default:
        return LiveGameDesignTokens::radiusSmall();
    }
}

} // namespace

LiveGameButton::LiveGameButton(const QString &text, const Role role, QWidget *parent)
    : QPushButton(text, parent)
    , m_role(role)
{
    setAttribute(Qt::WA_Hover, true);
    setFlat(true);
    setCursor(Qt::PointingHandCursor);
    setFont(LiveGameDesignTokens::uiFont(role == Role::Primary ? 14 : 13, QFont::DemiBold));
    setFocusPolicy(Qt::StrongFocus);
}

LiveGameButton::Role LiveGameButton::role() const
{
    return m_role;
}

void LiveGameButton::setRole(const Role role)
{
    if (m_role == role)
    {
        return;
    }
    m_role = role;
    setFont(LiveGameDesignTokens::uiFont(role == Role::Primary ? 14 : 13, QFont::DemiBold));
    update();
}

void LiveGameButton::enterEvent(QEnterEvent *event)
{
    m_hovered = true;
    QPushButton::enterEvent(event);
    update();
}

void LiveGameButton::leaveEvent(QEvent *event)
{
    m_hovered = false;
    QPushButton::leaveEvent(event);
    update();
}

void LiveGameButton::paintEvent(QPaintEvent *event)
{
    Q_UNUSED(event)

    QStyleOptionButton option;
    initStyleOption(&option);

    const bool pressed = isDown();
    const bool selected = isChecked();
    const bool enabled = isEnabled();

    QColor fill = LiveGameDesignTokens::surface2();
    QColor fillEnd = mixColors(fill, LiveGameDesignTokens::canvas(), 0.10);
    QColor border = LiveGameDesignTokens::borderSubtle();
    QColor textColor = LiveGameDesignTokens::textSecondary();

    if (m_role == Role::Primary)
    {
        fill = enabled ? LiveGameDesignTokens::brand() : LiveGameDesignTokens::surface3();
        fillEnd = enabled ? mixColors(LiveGameDesignTokens::brand(), QColor(QStringLiteral("#4E46D9")), 0.45) : fill;
        border = enabled ? mixColors(LiveGameDesignTokens::brand(), QColor(QStringLiteral("#FFFFFF")), 0.18)
                         : LiveGameDesignTokens::borderSubtle();
        textColor = enabled ? QColor(QStringLiteral("#FFFFFF")) : LiveGameDesignTokens::textTertiary();
    }
    else if (selected)
    {
        fill = LiveGameDesignTokens::surface3();
        fillEnd = mixColors(LiveGameDesignTokens::surface3(), LiveGameDesignTokens::brand(), 0.08);
        border = mixColors(LiveGameDesignTokens::borderStrong(), LiveGameDesignTokens::brand(), 0.28);
        textColor = LiveGameDesignTokens::textPrimary();
    }
    else if (m_role == Role::Ghost)
    {
        fill = QColor(0, 0, 0, 0);
        fillEnd = fill;
        border = QColor(0, 0, 0, 0);
        textColor = LiveGameDesignTokens::textSecondary();
    }

    if (m_hovered && enabled)
    {
        fill = m_role == Role::Primary ? LiveGameDesignTokens::brandHover()
                                       : mixColors(fill, LiveGameDesignTokens::surface3(), 0.38);
        border = m_role == Role::Primary ? mixColors(LiveGameDesignTokens::brandHover(), QColor(QStringLiteral("#FFFFFF")), 0.20)
                                         : mixColors(border, LiveGameDesignTokens::borderStrong(), 0.38);
        textColor = m_role == Role::Primary ? QColor(QStringLiteral("#FFFFFF")) : LiveGameDesignTokens::textPrimary();
    }
    if (pressed && enabled)
    {
        fill = mixColors(fill, LiveGameDesignTokens::canvas(), 0.16);
        fillEnd = mixColors(fillEnd, LiveGameDesignTokens::canvas(), 0.18);
    }
    if (!enabled)
    {
        textColor = LiveGameDesignTokens::textTertiary();
        border = withAlpha(LiveGameDesignTokens::borderSubtle(), 0.55);
    }

    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing, true);
    const QRectF bounds = rect().adjusted(0.5, 0.5, -0.5, -0.5);
    const qreal radius = radiusForRole(m_role);
    QPainterPath path;
    path.addRoundedRect(bounds, radius, radius);

    QLinearGradient gradient(bounds.topLeft(), bounds.bottomLeft());
    gradient.setColorAt(0.0, fill);
    gradient.setColorAt(1.0, fillEnd);
    painter.fillPath(path, gradient);

    painter.setPen(QPen(withAlpha(border, border.alphaF()), 1));
    painter.drawPath(path);

    if (hasFocus() && enabled)
    {
        painter.setPen(QPen(withAlpha(LiveGameDesignTokens::brand(), 0.80), 1));
        painter.drawRoundedRect(bounds.adjusted(2, 2, -2, -2), radius - 2, radius - 2);
    }

    QRect textRect = rect().adjusted(12, 2, -12, -2);
    if (!icon().isNull())
    {
        const QSize iconExtent = iconSize().isValid() ? iconSize() : QSize(18, 18);
        const QRect iconRect(textRect.left(),
                             textRect.center().y() - iconExtent.height() / 2,
                             iconExtent.width(),
                             iconExtent.height());
        icon().paint(&painter, iconRect, Qt::AlignCenter, enabled ? QIcon::Normal : QIcon::Disabled);
        textRect.setLeft(iconRect.right() + 8);
    }

    painter.setFont(font());
    painter.setPen(textColor);
    painter.drawText(textRect, Qt::AlignCenter | Qt::TextShowMnemonic, text());
}

} // namespace livegame::ui
