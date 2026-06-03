#include "ui/nyra/nyra_motion_engine.h"

#include <QtMath>
#include <QtGlobal>

#include <cmath>

NyraMotionEngine::NyraMotionEngine(QObject *parent)
    : QObject(parent)
    , m_timer(new QTimer(this))
{
    m_elapsed.start();
    m_timer->setInterval(33);
    m_timer->setTimerType(Qt::CoarseTimer);
    connect(m_timer, &QTimer::timeout, this, &NyraMotionEngine::tick);
    startTimerIfNeeded();
}

NyraMotionEngine::~NyraMotionEngine()
{
    if (m_timer != nullptr)
    {
        m_timer->stop();
    }
}

void NyraMotionEngine::startTimerIfNeeded()
{
    if (m_timer != nullptr && !m_timer->isActive())
    {
        m_timer->start();
    }
}

void NyraMotionEngine::setState(const NyraState state)
{
    m_state = state;
}

void NyraMotionEngine::setAudioLevel(const qreal level)
{
    m_audioLevel = qBound<qreal>(0.0, level, 1.0);
}

void NyraMotionEngine::setMotionIntensity(const qreal intensity)
{
    m_motionIntensity = qBound<qreal>(0.35, intensity, 1.6);
}

qreal NyraMotionEngine::breath() const
{
    return m_breath;
}

qreal NyraMotionEngine::pulse() const
{
    return m_pulse;
}

qreal NyraMotionEngine::ringRotation() const
{
    return m_ringRotation;
}

qreal NyraMotionEngine::signalLevel() const
{
    return m_signalLevel;
}

void NyraMotionEngine::tick()
{
    const qreal seconds = static_cast<qreal>(m_elapsed.elapsed()) / 1000.0;
    qreal tempo = 1.0;
    qreal lift = 0.0;
    switch (m_state)
    {
    case NyraState::Listening:
        tempo = 1.28;
        lift = 0.18;
        break;
    case NyraState::Translating:
        tempo = 1.52;
        lift = 0.28;
        break;
    case NyraState::Speaking:
        tempo = 1.85;
        lift = 0.34;
        break;
    case NyraState::Helping:
        tempo = 1.18;
        lift = 0.22;
        break;
    case NyraState::MusicReactive:
        tempo = 1.38 + (m_audioLevel * 0.72);
        lift = 0.20 + (m_audioLevel * 0.28);
        break;
    case NyraState::GameReactive:
        tempo = 1.24;
        lift = 0.16;
        break;
    case NyraState::Error:
        tempo = 0.82;
        lift = 0.24;
        break;
    case NyraState::Idle:
    default:
        break;
    }

    const qreal scaled = seconds * tempo * m_motionIntensity;
    m_breath = 0.5 + (qSin(scaled * 2.1) * 0.5);
    m_pulse = qBound<qreal>(0.0, 0.34 + lift + (qAbs(qSin(scaled * 3.6)) * 0.34), 1.0);
    m_ringRotation = std::fmod(scaled * 26.0, 360.0);
    const qreal targetSignal = qBound<qreal>(0.0, qMax(m_audioLevel, lift), 1.0);
    m_signalLevel += (targetSignal - m_signalLevel) * 0.18;
    emit frameChanged();
}
