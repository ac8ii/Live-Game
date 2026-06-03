#pragma once

#include <QElapsedTimer>
#include <QObject>
#include <QTimer>

#include "ui/nyra/nyra_state.h"

class NyraMotionEngine final : public QObject
{
    Q_OBJECT

public:
    explicit NyraMotionEngine(QObject *parent = nullptr);
    ~NyraMotionEngine() override;

    void setState(NyraState state);
    void setAudioLevel(qreal level);
    void setMotionIntensity(qreal intensity);

    qreal breath() const;
    qreal pulse() const;
    qreal ringRotation() const;
    qreal signalLevel() const;

signals:
    void frameChanged();

private:
    void startTimerIfNeeded();
    void tick();

    QTimer *m_timer = nullptr;
    QElapsedTimer m_elapsed;
    NyraState m_state = NyraState::Idle;
    qreal m_audioLevel = 0.0;
    qreal m_motionIntensity = 1.0;
    qreal m_breath = 0.0;
    qreal m_pulse = 0.0;
    qreal m_ringRotation = 0.0;
    qreal m_signalLevel = 0.0;
};
