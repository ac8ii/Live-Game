#pragma once

#include <QObject>

#include "ui/nyra/nyra_state.h"

class NyraController final : public QObject
{
    Q_OBJECT

public:
    explicit NyraController(QObject *parent = nullptr);

    NyraState state() const;
    qreal audioLevel() const;

public slots:
    void setState(NyraState state);
    void noteIdle();
    void noteListening(qreal level = 0.0);
    void noteTranslating();
    void noteSpeaking();
    void noteHelping();
    void noteMusicReactive(qreal level = 0.0);
    void noteGameReactive();
    void noteError();

signals:
    void stateChanged(NyraState state);
    void audioLevelChanged(qreal level);

private:
    void setAudioLevel(qreal level);

    NyraState m_state = NyraState::Idle;
    qreal m_audioLevel = 0.0;
};

