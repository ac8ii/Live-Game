#pragma once

#include <QMetaType>

enum class NyraState
{
    Idle,
    Listening,
    Translating,
    Speaking,
    Helping,
    MusicReactive,
    GameReactive,
    Error
};
Q_DECLARE_METATYPE(NyraState)

