#pragma once

#include <QString>
#include <QVector>

#include "audio/game_audio_session_tracker.h"
#include "context/intelligence_context.h"

struct GameAudioBindCandidate
{
    quint32 processId = 0;
    quint32 treeRootProcessId = 0;
    QString executablePath;
    QString reason;
    int score = 0;
    bool hasActiveSession = false;
    bool withinTargetTree = false;
    bool targetProcessMatch = false;
};

struct GameAudioTargetSelection
{
    bool valid = false;
    quint32 processId = 0;
    quint32 treeRootProcessId = 0;
    QString executablePath;
    QString reason;
    bool hasActiveRenderSessions = false;
    bool usedAncestor = false;
    QVector<GameAudioBindCandidate> candidates;
};

class GameAudioTargetResolver final
{
public:
    GameAudioTargetSelection resolve(const GameContextSnapshot &snapshot,
                                     const QVector<GameAudioSessionInfo> &sessions) const;
};
