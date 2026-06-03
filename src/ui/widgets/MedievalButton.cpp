#include "ui/widgets/MedievalButton.hpp"

#include <QEnterEvent>
#include <QLinearGradient>
#include <QPainter>
#include <QPainterPath>
#include <QPaintEvent>
#include <QStyleOptionButton>

#include "ui/theme/MedievalTheme.hpp"
#include "ui/theme/NineSlicePainter.hpp"

namespace livegame::ui
{

namespace
{

QColor uiColor(const char *hex, const int alpha = 255)
{
    QColor color(QString::fromLatin1(hex));
    color.setAlpha(alpha);
    return color;
}

} // namespace

MedievalButton::MedievalButton(const QString &text, const Type type, QWidget *parent)
    : QPushButton(text, parent)
    , m_type(type)
{
    m_sliceMargins = (type == Type::Start)
        ? QMargins(214, 86, 214, 84)
        : QMargins(120, 96, 120, 96);
    setAttribute(Qt::WA_Hover, true);
    setFlat(true);
    setFont(MedievalTheme::instance().font(MedievalTheme::FontRole::ButtonFont));
}

MedievalButton::Type MedievalButton::buttonType() const
{
    return m_type;
}

void MedievalButton::setButtonType(const Type type)
{
    if (m_type == type)
    {
        return;
    }
    m_type = type;
    m_sliceMargins = (type == Type::Start)
        ? QMargins(214, 86, 214, 84)
        : QMargins(120, 96, 120, 96);
    update();
}

void MedievalButton::setSliceMargins(const QMargins &margins)
{
    if (m_sliceMargins == margins)
    {
        return;
    }
    m_sliceMargins = margins;
    update();
}

void MedievalButton::paintEvent(QPaintEvent *event)
{
    Q_UNUSED(event)

    QStyleOptionButton option;
    initStyleOption(&option);

    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing, false);

    const QRect target = rect();
    painter.fillRect(target, QColor(0, 0, 0, 0));

    const MedievalTheme &theme = MedievalTheme::instance();
    const QPixmap frame = theme.pixmap(assetName());
    if (!frame.isNull())
    {
        const int horizontalMargin = m_type == Type::Start ? 74 : 58;
        const int verticalMargin = m_type == Type::Start ? 36 : 38;
        drawNineSlice(painter,
                      target.adjusted(0, 0, -1, -1),
                      frame,
                      QMargins(horizontalMargin, verticalMargin, horizontalMargin, verticalMargin));
    }

    if (m_hovered && isEnabled())
    {
        QColor glow = uiColor("#FFD37A");
        glow.setAlpha(m_type == Type::Start ? 24 : 12);
        painter.fillRect(target.adjusted(7, 8, -7, -8), glow);
    }

    if (isChecked() && isEnabled() && (m_type == Type::Mode || m_type == Type::Tool || m_type == Type::Small))
    {
        QColor selected = uiColor("#D5AE62");
        selected.setAlpha(m_type == Type::Mode ? 22 : 12);
        painter.fillRect(target.adjusted(8, 8, -8, -8), selected);
    }

    if (isDown())
    {
        painter.translate(1, 1);
    }

    painter.setFont(font());
    painter.setPen(textColor());
    QRect textRect = target.adjusted(12, 2, -12, -2);
    if (!icon().isNull())
    {
        const QSize iconExtent = iconSize().isValid() ? iconSize() : QSize(18, 18);
        const QRect iconRect(textRect.left(), textRect.center().y() - iconExtent.height() / 2, iconExtent.width(), iconExtent.height());
        icon().paint(&painter, iconRect, Qt::AlignCenter, isEnabled() ? QIcon::Normal : QIcon::Disabled);
        textRect.setLeft(iconRect.right() + 8);
    }
    painter.drawText(textRect, Qt::AlignCenter | Qt::TextShowMnemonic, text());
}

void MedievalButton::enterEvent(QEnterEvent *event)
{
    m_hovered = true;
    QPushButton::enterEvent(event);
    update();
}

void MedievalButton::leaveEvent(QEvent *event)
{
    m_hovered = false;
    QPushButton::leaveEvent(event);
    update();
}

QString MedievalButton::assetName() const
{
    if (!isEnabled())
    {
        return m_type == Type::Start ? QStringLiteral("button.start.disabled") : QStringLiteral("button.small.pressed");
    }

    if (m_type == Type::Mode)
    {
        if (isChecked())
        {
            return QStringLiteral("button.mode.active");
        }
        return m_hovered ? QStringLiteral("button.mode.hover") : QStringLiteral("button.mode.idle");
    }

    if (m_type == Type::Start)
    {
        if (isDown())
        {
            return QStringLiteral("button.start.pressed");
        }
        return m_hovered ? QStringLiteral("button.start.hover") : QStringLiteral("button.start.idle");
    }

    if (isDown())
    {
        return QStringLiteral("button.small.pressed");
    }
    return m_hovered ? QStringLiteral("button.small.hover") : QStringLiteral("button.small.idle");
}

QColor MedievalButton::textColor() const
{
    const MedievalTheme &theme = MedievalTheme::instance();
    if (!isEnabled())
    {
        return theme.color(MedievalTheme::ColorRole::TextDim);
    }
    if (isChecked() || m_type == Type::Start)
    {
        return theme.color(MedievalTheme::ColorRole::TextPrimary);
    }
    if (m_type == Type::Mode || m_type == Type::Small)
    {
        return theme.color(MedievalTheme::ColorRole::TextPrimary);
    }
    return theme.color(MedievalTheme::ColorRole::TextMuted).lighter(112);
}

} // namespace livegame::ui
