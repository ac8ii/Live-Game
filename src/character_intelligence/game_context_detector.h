#pragma once

#include "character_intelligence/livegame_context_state.h"
#include "context/game_detector.h"
#include "context/game_registry.h"

#include <QString>
#include <QVector>

namespace CharacterIntelligence
{

class GameContextDetector final
{
public:
    bool loadRegistry(const QString &registryPath, QString *errorMessage = nullptr);
    void setProviderMatchProfiles(const QVector<GameContextMatchProfile> &profiles);
    LiveGameContextState detectCurrentContext();
    void reset();

private:
    LiveGameContextState stateFromRegistryMatch(const GameDetectionResult &detection,
                                                const GameRegistryMatch &match) const;
    LiveGameContextState stateFromProviderProfiles(const GameDetectionResult &detection) const;
    LiveGameContextState unsupportedState(const GameDetectionResult &detection) const;

    GameDetector m_detector;
    GameRegistry m_registry;
    QVector<GameContextMatchProfile> m_providerProfiles;
};

} // namespace CharacterIntelligence
