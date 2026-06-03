#include "ui/lightweight_character_animation.h"

#include <QElapsedTimer>
#include <QTimer>

#include <cmath>

namespace
{

constexpr int kMinimumFrameIntervalMs = 20;
constexpr int kMaximumFrameIntervalMs = 250;
constexpr int kLateTickThresholdMs = 12;
constexpr int kStableTickThresholdMs = 6;
constexpr int kStressEnterLateTickCount = 4;
constexpr int kStressExitStableTickCount = 18;
constexpr qreal kLateTickMultiplier = 1.8;
constexpr qreal kStableTickMultiplier = 1.35;
constexpr qint64 kNsecsPerMsec = 1000000LL;

}

LightweightCharacterAnimation::LightweightCharacterAnimation(QObject *parent)
    : QObject(parent)
{
    m_timer = new QTimer(this);
    m_timer->setTimerType(Qt::PreciseTimer);
    m_timer->setSingleShot(false);
    m_elapsed = new QElapsedTimer;
    m_elapsed->start();

    connect(m_timer, &QTimer::timeout, this, [this]() { advance(); });
    restart();
}

LightweightCharacterAnimation::~LightweightCharacterAnimation()
{
    delete m_elapsed;
}

void LightweightCharacterAnimation::setLoopDuration(const int loopDurationMs)
{
    const int clampedDuration = qMax(2200, loopDurationMs);
    if (m_loopDurationMs == clampedDuration)
    {
        return;
    }

    m_phase = phase();
    m_loopDurationMs = clampedDuration;
    restart();
}

void LightweightCharacterAnimation::setFrameInterval(const int frameIntervalMs)
{
    const int clampedInterval = qBound(kMinimumFrameIntervalMs, frameIntervalMs, kMaximumFrameIntervalMs);
    if (m_frameIntervalMs == clampedInterval)
    {
        return;
    }

    m_frameIntervalMs = clampedInterval;
    if (m_enabled)
    {
        m_timer->start(m_frameIntervalMs);
    }
}

void LightweightCharacterAnimation::setEnabled(const bool enabled)
{
    if (m_enabled == enabled)
    {
        return;
    }

    if (!enabled)
    {
        m_phase = phase();
        m_enabled = false;
        m_timer->stop();
        m_lastTickNs = -1;
        resetTimingStress();
        return;
    }

    m_enabled = true;
    restart();
}

qreal LightweightCharacterAnimation::phase() const
{
    if (!m_enabled)
    {
        return m_phase;
    }

    return phaseAt(currentElapsedNs());
}

void LightweightCharacterAnimation::restart()
{
    if (m_elapsed == nullptr)
    {
        return;
    }

    if (!m_elapsed->isValid())
    {
        m_elapsed->start();
    }

    syncAnchorForPhase(m_phase, currentElapsedNs());
    m_lastTickNs = -1;
    resetTimingStress();

    if (!m_enabled)
    {
        return;
    }

    m_timer->start(m_frameIntervalMs);
    advance();
}

void LightweightCharacterAnimation::advance()
{
    if (!m_enabled || m_elapsed == nullptr || m_loopDurationMs <= 0)
    {
        return;
    }

    const qint64 elapsedNs = currentElapsedNs();
    updateTimingStress(elapsedNs);

    const qreal nextPhase = phaseAt(elapsedNs);
    if (qFuzzyCompare(m_phase + 1.0, nextPhase + 1.0))
    {
        return;
    }

    m_phase = nextPhase;
    emit phaseChanged(m_phase);
}

qint64 LightweightCharacterAnimation::currentElapsedNs() const
{
    if (m_elapsed == nullptr || !m_elapsed->isValid())
    {
        return 0;
    }

    return m_elapsed->nsecsElapsed();
}

qreal LightweightCharacterAnimation::phaseAt(const qint64 elapsedNs) const
{
    const qint64 loopDurationNs = static_cast<qint64>(qMax(1, m_loopDurationMs)) * kNsecsPerMsec;
    if (loopDurationNs <= 0)
    {
        return 0.0;
    }

    qint64 offsetNs = (elapsedNs - m_loopAnchorNs) % loopDurationNs;
    if (offsetNs < 0)
    {
        offsetNs += loopDurationNs;
    }

    return static_cast<qreal>(offsetNs) / static_cast<qreal>(loopDurationNs);
}

void LightweightCharacterAnimation::syncAnchorForPhase(const qreal phase, const qint64 elapsedNs)
{
    qreal normalizedPhase = std::fmod(phase, 1.0);
    if (normalizedPhase < 0.0)
    {
        normalizedPhase += 1.0;
    }
    const qint64 loopDurationNs = static_cast<qint64>(qMax(1, m_loopDurationMs)) * kNsecsPerMsec;
    m_loopAnchorNs = elapsedNs - static_cast<qint64>(normalizedPhase * static_cast<qreal>(loopDurationNs));
}

void LightweightCharacterAnimation::updateTimingStress(const qint64 elapsedNs)
{
    if (m_lastTickNs < 0)
    {
        m_lastTickNs = elapsedNs;
        return;
    }

    const qint64 actualDeltaNs = qMax<qint64>(0, elapsedNs - m_lastTickNs);
    m_lastTickNs = elapsedNs;

    const qint64 expectedDeltaNs = static_cast<qint64>(qMax(kMinimumFrameIntervalMs, m_frameIntervalMs)) * kNsecsPerMsec;
    const qint64 lateThresholdNs = qMax<qint64>(expectedDeltaNs + (static_cast<qint64>(kLateTickThresholdMs) * kNsecsPerMsec),
                                                static_cast<qint64>(expectedDeltaNs * kLateTickMultiplier));
    const qint64 stableThresholdNs = qMax<qint64>(expectedDeltaNs + (static_cast<qint64>(kStableTickThresholdMs) * kNsecsPerMsec),
                                                  static_cast<qint64>(expectedDeltaNs * kStableTickMultiplier));

    if (actualDeltaNs > lateThresholdNs)
    {
        ++m_lateTickStreak;
        m_stableTickStreak = 0;
    }
    else
    {
        m_lateTickStreak = qMax(0, m_lateTickStreak - 1);
        ++m_stableTickStreak;
    }

    if (!m_timingStressed && m_lateTickStreak >= kStressEnterLateTickCount)
    {
        m_timingStressed = true;
        emit timingStressChanged(true);
        return;
    }

    if (m_timingStressed && m_stableTickStreak >= kStressExitStableTickCount && actualDeltaNs <= stableThresholdNs)
    {
        m_timingStressed = false;
        emit timingStressChanged(false);
    }
}

void LightweightCharacterAnimation::resetTimingStress()
{
    m_lateTickStreak = 0;
    m_stableTickStreak = 0;

    if (!m_timingStressed)
    {
        return;
    }

    m_timingStressed = false;
    emit timingStressChanged(false);
}
