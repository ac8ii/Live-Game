#include "ui/widgets/LiveGameSurface.hpp"

#include <QLinearGradient>
#include <QPainter>
#include <QPainterPath>
#include <QPaintEvent>
#include <QPixmap>

#include "ui/theme/LiveGameDesignTokens.hpp"

namespace livegame::ui
{

namespace
{

int radiusForRole(const LiveGameSurface::Role role)
{
    switch (role)
    {
    case LiveGameSurface::Role::Canvas:
        return LiveGameDesignTokens::radiusExtraLarge();
    case LiveGameSurface::Role::AppBar:
    case LiveGameSurface::Role::Footer:
        return LiveGameDesignTokens::radiusLarge();
    case LiveGameSurface::Role::Context:
        return LiveGameDesignTokens::radiusMedium();
    case LiveGameSurface::Role::Rail:
    case LiveGameSurface::Role::Workspace:
    case LiveGameSurface::Role::TranslationFeed:
    case LiveGameSurface::Role::Elevated:
    case LiveGameSurface::Role::Surface:
    default:
        return LiveGameDesignTokens::radiusLarge();
    }
}

QColor startForRole(const LiveGameSurface::Role role)
{
    switch (role)
    {
    case LiveGameSurface::Role::Canvas:
        return LiveGameDesignTokens::canvas();
    case LiveGameSurface::Role::AppBar:
        return mixColors(LiveGameDesignTokens::surface2(), LiveGameDesignTokens::canvas(), 0.18);
    case LiveGameSurface::Role::Rail:
    case LiveGameSurface::Role::Workspace:
    case LiveGameSurface::Role::TranslationFeed:
        return LiveGameDesignTokens::surface1();
    case LiveGameSurface::Role::Context:
    case LiveGameSurface::Role::Elevated:
        return LiveGameDesignTokens::surface2();
    case LiveGameSurface::Role::Footer:
        return mixColors(LiveGameDesignTokens::surface1(), LiveGameDesignTokens::canvas(), 0.28);
    case LiveGameSurface::Role::Surface:
    default:
        return LiveGameDesignTokens::surface1();
    }
}

QColor endForRole(const LiveGameSurface::Role role)
{
    switch (role)
    {
    case LiveGameSurface::Role::Canvas:
        return QColor(QStringLiteral("#0B0D12"));
    case LiveGameSurface::Role::Context:
    case LiveGameSurface::Role::Elevated:
        return mixColors(LiveGameDesignTokens::surface2(), LiveGameDesignTokens::canvas(), 0.18);
    case LiveGameSurface::Role::Footer:
        return mixColors(LiveGameDesignTokens::canvas(), LiveGameDesignTokens::surface1(), 0.28);
    case LiveGameSurface::Role::AppBar:
    case LiveGameSurface::Role::Rail:
    case LiveGameSurface::Role::Workspace:
    case LiveGameSurface::Role::TranslationFeed:
    case LiveGameSurface::Role::Surface:
    default:
        return mixColors(LiveGameDesignTokens::surface1(), LiveGameDesignTokens::canvas(), 0.12);
    }
}

} // namespace

LiveGameSurface::LiveGameSurface(const Role role, QWidget *parent)
    : QFrame(parent)
    , m_role(role)
{
    setFrameShape(QFrame::NoFrame);
    setAttribute(Qt::WA_StyledBackground, false);
    setAttribute(Qt::WA_NoSystemBackground, true);
    setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Preferred);
}

LiveGameSurface::Role LiveGameSurface::role() const
{
    return m_role;
}

void LiveGameSurface::setRole(const Role role)
{
    if (m_role == role)
    {
        return;
    }
    m_role = role;
    update();
}

void LiveGameSurface::paintEvent(QPaintEvent *event)
{
    Q_UNUSED(event)

    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing, true);

    const QRectF bounds = rect().adjusted(0.5, 0.5, -0.5, -0.5);
    if (bounds.isEmpty())
    {
        return;
    }

    const qreal radius = radiusForRole(m_role);
    QPainterPath path;
    path.addRoundedRect(bounds, radius, radius);

    QLinearGradient fill(bounds.topLeft(), bounds.bottomLeft());
    fill.setColorAt(0.0, startForRole(m_role));
    fill.setColorAt(1.0, endForRole(m_role));
    painter.fillPath(path, fill);

    if (m_role == Role::Canvas)
    {
        static const QPixmap noiseTexture(QStringLiteral(":/ui/official/surfaces/surface_noise.svg"));
        if (!noiseTexture.isNull())
        {
            painter.save();
            painter.setClipPath(path);
            painter.setOpacity(0.12);
            painter.drawTiledPixmap(rect(), noiseTexture);
            painter.restore();
        }

        QLinearGradient light(bounds.topLeft(), bounds.topRight());
        light.setColorAt(0.0, withAlpha(LiveGameDesignTokens::brand(), 0.10));
        light.setColorAt(0.42, QColor(255, 255, 255, 0));
        painter.fillPath(path, light);
    }

    if (m_role == Role::Context)
    {
        QLinearGradient accent(bounds.topLeft(), bounds.topRight());
        accent.setColorAt(0.0, withAlpha(LiveGameDesignTokens::brand(), 0.16));
        accent.setColorAt(0.55, QColor(255, 255, 255, 0));
        painter.fillPath(path, accent);
    }

    QColor border = LiveGameDesignTokens::borderSubtle();
    if (m_role == Role::AppBar || m_role == Role::Context)
    {
        border = mixColors(LiveGameDesignTokens::borderSubtle(), LiveGameDesignTokens::borderStrong(), 0.22);
    }
    painter.setPen(QPen(withAlpha(border, m_role == Role::Canvas ? 0.48 : 0.78), 1));
    painter.drawPath(path);

    if (m_role == Role::AppBar || m_role == Role::Workspace || m_role == Role::TranslationFeed)
    {
        painter.setPen(QPen(withAlpha(QColor(QStringLiteral("#FFFFFF")), 0.035), 1));
        painter.drawLine(QPointF(bounds.left() + radius, bounds.top() + 1.0),
                         QPointF(bounds.right() - radius, bounds.top() + 1.0));
    }
}

} // namespace livegame::ui
