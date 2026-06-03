#include "ui/widgets/MedievalPanel.hpp"

#include <QDebug>
#include <QLinearGradient>
#include <QPainter>
#include <QPaintEvent>
#include <QSet>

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

void drawQuietIronFrame(QPainter &painter,
                        const QRect &target,
                        const QColor &outer,
                        const QColor &inner,
                        const QColor &highlight,
                        const int outerWidth = 2)
{
    if (target.isEmpty())
    {
        return;
    }

    painter.setPen(QPen(outer, outerWidth));
    painter.drawRect(target.adjusted(outerWidth / 2, outerWidth / 2, -outerWidth / 2 - 1, -outerWidth / 2 - 1));
    painter.setPen(QPen(inner, 1));
    painter.drawRect(target.adjusted(8, 8, -9, -9));
    painter.setPen(QPen(highlight, 1));
    painter.drawLine(target.left() + 14, target.top() + 8, target.right() - 14, target.top() + 8);
}

} // namespace

MedievalPanel::MedievalPanel(const Type type, QWidget *parent)
    : QFrame(parent)
    , m_type(type)
{
    m_sliceMargins = defaultMargins(type);
    setFrameShape(QFrame::NoFrame);
    setAttribute(Qt::WA_StyledBackground, false);
    setAttribute(Qt::WA_NoSystemBackground, true);
}

MedievalPanel::Type MedievalPanel::panelType() const
{
    return m_type;
}

void MedievalPanel::setPanelType(const Type type)
{
    if (m_type == type)
    {
        return;
    }
    m_type = type;
    m_sliceMargins = defaultMargins(type);
    update();
}

void MedievalPanel::setSliceMargins(const QMargins &margins)
{
    if (m_sliceMargins == margins)
    {
        return;
    }
    m_sliceMargins = margins;
    update();
}

void MedievalPanel::paintEvent(QPaintEvent *event)
{
    Q_UNUSED(event)

    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing, true);

    const QRect target = rect();
    const QPixmap panel = MedievalTheme::instance().pixmap(assetName());
    paintCleanSurface(painter, target);

    static QSet<int> assetDrawLogged;
    const int typeKey = static_cast<int>(m_type);
    if (!assetDrawLogged.contains(typeKey))
    {
        assetDrawLogged.insert(typeKey);
        qInfo().noquote() << QStringLiteral("MEDIEVAL_ASSET_DRAW role=%1 mode='full_nine_slice'")
                                  .arg(assetName());
    }
    painter.save();
    drawNineSlice(painter, target.adjusted(0, 0, -1, -1), panel, m_sliceMargins);
    painter.restore();

    if (m_type == Type::Footer || m_type == Type::TopBanner)
    {
        painter.setPen(QPen(uiColor("#CFA258", 120), 1));
        painter.drawLine(target.left() + 28, target.bottom() - 8, target.right() - 28, target.bottom() - 8);
        return;
    }

    if (m_type == Type::DarkCard || m_type == Type::ParchmentCard)
    {
        painter.setPen(QPen(m_type == Type::ParchmentCard ? uiColor("#5E3A20", 120) : uiColor("#CFA258", 58), 1));
        painter.drawRect(target.adjusted(12, 12, -13, -13));
    }
}

QString MedievalPanel::assetName() const
{
    switch (m_type)
    {
    case Type::Dark:
        return QStringLiteral("panel.dark");
    case Type::Stone:
        return QStringLiteral("panel.stone");
    case Type::Parchment:
    case Type::ParchmentCard:
        return QStringLiteral("panel.parchment");
    case Type::DarkCard:
        return QStringLiteral("panel.activity");
    case Type::TranslationLog:
        return QStringLiteral("panel.translationLog");
    case Type::Sidebar:
        return QStringLiteral("panel.sidebar");
    case Type::Main:
        return QStringLiteral("panel.main");
    case Type::Footer:
        return QStringLiteral("decoration.bottomFooter");
    case Type::TopBanner:
        return QStringLiteral("decoration.topBanner");
    }
    return QStringLiteral("panel.dark");
}

QColor MedievalPanel::fallbackFill() const
{
    const MedievalTheme &theme = MedievalTheme::instance();
    switch (m_type)
    {
    case Type::Parchment:
    case Type::ParchmentCard:
        return theme.color(MedievalTheme::ColorRole::Parchment);
    case Type::DarkCard:
    case Type::Sidebar:
    case Type::Stone:
    case Type::Main:
    case Type::TranslationLog:
    case Type::Dark:
    case Type::Footer:
    case Type::TopBanner:
        return theme.color(MedievalTheme::ColorRole::PanelDark);
    }
    return theme.color(MedievalTheme::ColorRole::PanelDark);
}

QMargins MedievalPanel::defaultMargins(const Type type) const
{
    switch (type)
    {
    case Type::Parchment:
    case Type::ParchmentCard:
        return QMargins(74, 66, 74, 70);
    case Type::Footer:
        return QMargins(54, 24, 54, 24);
    case Type::TopBanner:
        return QMargins(54, 24, 54, 24);
    case Type::Dark:
    case Type::DarkCard:
    case Type::Stone:
        return QMargins(82, 60, 82, 60);
    case Type::TranslationLog:
    case Type::Sidebar:
        return QMargins(84, 84, 84, 84);
    case Type::Main:
        return QMargins(118, 96, 118, 96);
    }
    return QMargins(24, 24, 24, 24);
}

QMargins MedievalPanel::targetFrameMargins() const
{
    switch (m_type)
    {
    case Type::Parchment:
    case Type::ParchmentCard:
    case Type::TranslationLog:
        return QMargins(18, 20, 18, 20);
    case Type::Sidebar:
    case Type::Main:
        return QMargins(16, 14, 16, 14);
    case Type::Dark:
    case Type::DarkCard:
    case Type::Stone:
        return QMargins(12, 12, 12, 12);
    case Type::Footer:
        return QMargins(10, 6, 10, 6);
    case Type::TopBanner:
        return QMargins(0, 0, 0, 0);
    }
    return QMargins(12, 12, 12, 12);
}

void MedievalPanel::paintCleanSurface(QPainter &painter, const QRect &target) const
{
    if (target.isEmpty())
    {
        return;
    }

    const MedievalTheme &theme = MedievalTheme::instance();
    if (m_type == Type::Parchment || m_type == Type::ParchmentCard)
    {
        painter.fillRect(target, uiColor("#15110D"));
        return;
    }

    if (m_type == Type::Footer)
    {
        QLinearGradient footer(target.topLeft(), target.bottomLeft());
        footer.setColorAt(0.0, uiColor("#15110D"));
        footer.setColorAt(1.0, uiColor("#070504"));
        painter.fillRect(target, footer);
        return;
    }

    if (m_type == Type::TopBanner)
    {
        painter.fillRect(target, QColor(0, 0, 0, 0));
        return;
    }

    QLinearGradient panel(target.topLeft(), target.bottomLeft());
    if (m_type == Type::Main)
    {
        panel.setColorAt(0.0, uiColor("#21170F"));
        panel.setColorAt(0.45, uiColor("#15110D"));
        panel.setColorAt(1.0, uiColor("#070504"));
    }
    else if (m_type == Type::Sidebar)
    {
        panel.setColorAt(0.0, uiColor("#24170E"));
        panel.setColorAt(0.52, uiColor("#15100C"));
        panel.setColorAt(1.0, uiColor("#070504"));
    }
    else if (m_type == Type::DarkCard)
    {
        panel.setColorAt(0.0, uiColor("#241811"));
        panel.setColorAt(0.55, uiColor("#15110D"));
        panel.setColorAt(1.0, uiColor("#070504"));
    }
    else
    {
        panel.setColorAt(0.0, theme.color(MedievalTheme::ColorRole::PanelDark).lighter(112));
        panel.setColorAt(0.55, uiColor("#15110D"));
        panel.setColorAt(1.0, theme.color(MedievalTheme::ColorRole::PanelDeep));
    }
    painter.fillRect(target, panel);

    QColor veil = QColor(QStringLiteral("#000000"));
    veil.setAlpha(m_type == Type::Main ? 20 : 14);
    painter.fillRect(target.adjusted(8, 8, -8, -8), veil);

    if (m_type == Type::Main)
    {
        painter.fillRect(target.adjusted(20, 20, -20, -20), uiColor("#CFA258", 4));
    }
}

void MedievalPanel::paintDecorativePixmap(QPainter &painter, const QRect &target, const QPixmap &pixmap) const
{
    if (target.isEmpty() || pixmap.isNull())
    {
        return;
    }

    const QSize sourceSize = pixmap.deviceIndependentSize().toSize();
    if (sourceSize.isEmpty())
    {
        return;
    }

    painter.save();
    painter.setRenderHint(QPainter::SmoothPixmapTransform, true);

    if (m_type == Type::Footer)
    {
        const int drawHeight = qMax(8, qMin(target.height() / 3, 14));
        const QSize scaledSize(qMax(1, qRound(sourceSize.width() * (drawHeight / qreal(sourceSize.height())))), drawHeight);
        const QPixmap scaled = pixmap.scaled(scaledSize, Qt::KeepAspectRatio, Qt::SmoothTransformation);
        const int y = target.bottom() - scaled.height() + 1;
        for (int x = target.left(); x < target.right(); x += qMax(1, scaled.width()))
        {
            painter.drawPixmap(QPoint(x, y), scaled);
        }
        painter.restore();
        return;
    }

    const QSize maxSize(qMax(1, target.width() - 6), qMax(1, target.height() - 4));
    const QPixmap scaled = pixmap.scaled(maxSize, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    const QPoint topLeft(target.center().x() - scaled.width() / 2, target.center().y() - scaled.height() / 2);
    painter.drawPixmap(topLeft, scaled);
    painter.restore();
}

} // namespace livegame::ui
