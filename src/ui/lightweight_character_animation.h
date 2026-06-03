#pragma once

#include <QObject>

class QElapsedTimer;
class QTimer;

class LightweightCharacterAnimation final : public QObject
{
    Q_OBJECT

public:
    explicit LightweightCharacterAnimation(QObject *parent = nullptr);
    ~LightweightCharacterAnimation() override;

    void setLoopDuration(int loopDurationMs);
    void setFrameInterval(int frameIntervalMs);
    void setEnabled(bool enabled);
    qreal phase() const;

signals:
    void phaseChanged(qreal phase);
    void timingStressChanged(bool timingStressed);

private:
    void restart();
    void advance();
    qint64 currentElapsedNs() const;
    qreal phaseAt(qint64 elapsedNs) const;
    void syncAnchorForPhase(qreal phase, qint64 elapsedNs);
    void updateTimingStress(qint64 elapsedNs);
    void resetTimingStress();

    QTimer *m_timer = nullptr;
    QElapsedTimer *m_elapsed = nullptr;
    int m_loopDurationMs = 7600;
    int m_frameIntervalMs = 96;
    qreal m_phase = 0.0;
    bool m_enabled = true;
    qint64 m_loopAnchorNs = 0;
    qint64 m_lastTickNs = -1;
    int m_lateTickStreak = 0;
    int m_stableTickStreak = 0;
    bool m_timingStressed = false;
};
