#include "ui/nyra/nyra_controller.h"

#include <QtGlobal>

NyraController::NyraController(QObject *parent)
    : QObject(parent)
{
}

NyraState NyraController::state() const
{
    return m_state;
}

qreal NyraController::audioLevel() const
{
    return m_audioLevel;
}

void NyraController::setState(const NyraState state)
{
    if (m_state == state)
    {
        return;
    }
    m_state = state;
    emit stateChanged(m_state);
}

void NyraController::noteIdle()
{
    setAudioLevel(0.0);
    setState(NyraState::Idle);
}

void NyraController::noteListening(const qreal level)
{
    setAudioLevel(level);
    setState(NyraState::Listening);
}

void NyraController::noteTranslating()
{
    setState(NyraState::Translating);
}

void NyraController::noteSpeaking()
{
    setState(NyraState::Speaking);
}

void NyraController::noteHelping()
{
    setState(NyraState::Helping);
}

void NyraController::noteMusicReactive(const qreal level)
{
    setAudioLevel(level);
    setState(NyraState::MusicReactive);
}

void NyraController::noteGameReactive()
{
    setState(NyraState::GameReactive);
}

void NyraController::noteError()
{
    setState(NyraState::Error);
}

void NyraController::setAudioLevel(const qreal level)
{
    const qreal bounded = qBound<qreal>(0.0, level, 1.0);
    if (qFuzzyCompare(m_audioLevel, bounded))
    {
        return;
    }
    m_audioLevel = bounded;
    emit audioLevelChanged(m_audioLevel);
}

