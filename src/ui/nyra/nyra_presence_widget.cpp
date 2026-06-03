#include "ui/nyra/nyra_presence_widget.h"

#include <QConicalGradient>
#include <QFont>
#include <QLinearGradient>
#include <QPaintEvent>
#include <QPainter>
#include <QPainterPath>
#include <QRadialGradient>
#include <QtMath>

#include "ui/nyra/nyra_controller.h"

namespace
{

QColor alpha(QColor color, const qreal amount)
{
    color.setAlphaF(qBound<qreal>(0.0, amount, 1.0));
    return color;
}

QColor mixColor(const QColor &a, const QColor &b, const qreal t)
{
    const qreal bounded = qBound<qreal>(0.0, t, 1.0);
    return QColor::fromRgbF(a.redF() + ((b.redF() - a.redF()) * bounded),
                            a.greenF() + ((b.greenF() - a.greenF()) * bounded),
                            a.blueF() + ((b.blueF() - a.blueF()) * bounded),
                            a.alphaF() + ((b.alphaF() - a.alphaF()) * bounded));
}

} // namespace

NyraPresenceWidget::NyraPresenceWidget(QWidget *parent)
    : QFrame(parent)
    , m_motion(new NyraMotionEngine(this))
    , m_identity(NyraIdentityPack::defaultPack())
{
    setObjectName(QStringLiteral("nyraPresenceWidget"));
    setFrameShape(QFrame::NoFrame);
    setMinimumSize(280, 240);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    connect(m_motion, &NyraMotionEngine::frameChanged, this, [this]() {
        if (!isVisible())
        {
            return;
        }
        update();
    });
}

void NyraPresenceWidget::bindController(NyraController *controller)
{
    if (controller == nullptr)
    {
        return;
    }
    setState(controller->state());
    setAudioLevel(controller->audioLevel());
    connect(controller, &NyraController::stateChanged, this, &NyraPresenceWidget::setState);
    connect(controller, &NyraController::audioLevelChanged, this, &NyraPresenceWidget::setAudioLevel);
}

void NyraPresenceWidget::setState(const NyraState state)
{
    if (m_state == state)
    {
        return;
    }
    applyState(state);
    if (isVisible())
    {
        update();
    }
}

void NyraPresenceWidget::setAudioLevel(const qreal level)
{
    if (m_motion != nullptr)
    {
        m_motion->setAudioLevel(level);
    }
}

void NyraPresenceWidget::paintEvent(QPaintEvent *event)
{
    Q_UNUSED(event)

    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing, true);

    const QRectF bounds = rect().adjusted(1.0, 1.0, -1.0, -1.0);
    if (bounds.isEmpty())
    {
        return;
    }

    const qreal breath = m_motion != nullptr ? m_motion->breath() : 0.5;
    const qreal pulse = m_motion != nullptr ? m_motion->pulse() : 0.5;
    const qreal rotation = m_motion != nullptr ? m_motion->ringRotation() : 0.0;
    const qreal signal = m_motion != nullptr ? m_motion->signalLevel() : 0.0;

    QPainterPath shell;
    shell.addRoundedRect(bounds, 26.0, 26.0);
    QLinearGradient base(bounds.topLeft(), bounds.bottomRight());
    base.setColorAt(0.0, QColor(12, 18, 34, 238));
    base.setColorAt(0.48, QColor(8, 12, 28, 234));
    base.setColorAt(1.0, QColor(5, 7, 17, 242));
    painter.fillPath(shell, base);

    painter.save();
    painter.setClipPath(shell);
    painter.setCompositionMode(QPainter::CompositionMode_Screen);
    QRadialGradient aura(bounds.center().x(),
                         bounds.top() + (bounds.height() * 0.42),
                         bounds.width() * (0.54 + pulse * 0.11));
    aura.setColorAt(0.0, alpha(m_identity.glowColor, 0.20 + pulse * 0.16));
    aura.setColorAt(0.42, alpha(m_identity.secondaryColor, 0.055 + signal * 0.065));
    aura.setColorAt(1.0, QColor(0, 0, 0, 0));
    painter.fillRect(bounds, aura);

    QLinearGradient horizon(bounds.left(), bounds.center().y(), bounds.right(), bounds.center().y());
    horizon.setColorAt(0.0, QColor(255, 255, 255, 0));
    horizon.setColorAt(0.50, alpha(m_identity.primaryColor, 0.06 + pulse * 0.05));
    horizon.setColorAt(1.0, QColor(255, 255, 255, 0));
    painter.fillRect(QRectF(bounds.left(), bounds.center().y() - 46.0, bounds.width(), 92.0), horizon);
    painter.restore();

    const QPointF center(bounds.center().x(), bounds.top() + bounds.height() * 0.48);
    const qreal coreSize = qMin(bounds.width(), bounds.height()) * (0.45 + breath * 0.025);
    const QRectF orbit(center.x() - coreSize * 0.5,
                       center.y() - coreSize * 0.5,
                       coreSize,
                       coreSize);

    painter.save();
    painter.translate(center);
    painter.rotate(rotation);
    painter.translate(-center);
    QConicalGradient ring(orbit.center(), -30.0);
    ring.setColorAt(0.00, alpha(m_identity.primaryColor, 0.96));
    ring.setColorAt(0.27, alpha(m_identity.secondaryColor, 0.12));
    ring.setColorAt(0.52, alpha(m_identity.accentColor, 0.72));
    ring.setColorAt(0.78, alpha(m_identity.primaryColor, 0.10));
    ring.setColorAt(1.00, alpha(m_identity.primaryColor, 0.96));
    painter.setPen(QPen(QBrush(ring), 4.0, Qt::SolidLine, Qt::RoundCap));
    painter.setBrush(Qt::NoBrush);
    painter.drawArc(orbit, 22 * 16, 286 * 16);
    painter.setPen(QPen(alpha(m_identity.secondaryColor, 0.36), 1.2));
    painter.drawEllipse(orbit.adjusted(16.0, 16.0, -16.0, -16.0));
    painter.restore();

    QRadialGradient core(center, coreSize * 0.32);
    core.setColorAt(0.0, alpha(m_identity.accentColor, 0.92));
    core.setColorAt(0.26, alpha(m_identity.primaryColor, 0.52));
    core.setColorAt(1.0, alpha(m_identity.secondaryColor, 0.04));
    painter.setPen(Qt::NoPen);
    painter.setBrush(core);
    painter.drawEllipse(QRectF(center.x() - coreSize * 0.22,
                               center.y() - coreSize * 0.22,
                               coreSize * 0.44,
                               coreSize * 0.44));

    painter.setPen(QPen(alpha(mixColor(m_identity.primaryColor, QColor(255, 255, 255), 0.24), 0.30), 1.0));
    for (int i = 0; i < 7; ++i)
    {
        const qreal y = bounds.top() + bounds.height() * (0.22 + i * 0.07);
        const qreal inset = 36.0 + i * 7.0 + (signal * 10.0);
        painter.drawLine(QPointF(bounds.left() + inset, y),
                         QPointF(bounds.left() + inset + 18.0 + (pulse * 22.0), y));
    }

    painter.setPen(QPen(alpha(mixColor(m_identity.primaryColor, QColor(255, 255, 255), 0.18), 0.30), 1.0));
    painter.drawPath(shell);
}

void NyraPresenceWidget::applyState(const NyraState state)
{
    m_state = state;
    switch (state)
    {
    case NyraState::MusicReactive:
        m_identity = NyraIdentityPack::musicPack();
        break;
    case NyraState::GameReactive:
    case NyraState::Translating:
    case NyraState::Speaking:
    case NyraState::Listening:
        m_identity = NyraIdentityPack::gamePack();
        break;
    case NyraState::Helping:
        m_identity = NyraIdentityPack::questHelpPack();
        break;
    case NyraState::Error:
        m_identity = NyraIdentityPack::errorPack();
        break;
    case NyraState::Idle:
    default:
        m_identity = NyraIdentityPack::defaultPack();
        break;
    }
    if (m_motion != nullptr)
    {
        m_motion->setState(state);
        m_motion->setMotionIntensity(m_identity.motionIntensity);
    }
}

QString NyraPresenceWidget::stateLabel() const
{
    switch (m_state)
    {
    case NyraState::Listening:
        return QStringLiteral("Listening to the game");
    case NyraState::Translating:
        return QStringLiteral("Focusing translation flow");
    case NyraState::Speaking:
        return QStringLiteral("Presenting the last line");
    case NyraState::Helping:
        return QStringLiteral("Assistant tools engaged");
    case NyraState::MusicReactive:
        return QStringLiteral("Reacting to music");
    case NyraState::GameReactive:
        return QStringLiteral("Game context active");
    case NyraState::Error:
        return QStringLiteral("Attention needed");
    case NyraState::Idle:
    default:
        return QStringLiteral("Idle presence ready");
    }
}
