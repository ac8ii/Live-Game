#include "character_lab/game_adapter.h"

#include <utility>

namespace CharacterLab
{

ProfileGameAdapter::ProfileGameAdapter(GameProfile profile)
    : m_profile(std::move(profile))
{
}

QString ProfileGameAdapter::gameId() const
{
    return m_profile.gameId;
}

QString ProfileGameAdapter::characterLabel() const
{
    return m_profile.characterLabel;
}

QString ProfileGameAdapter::equipmentLabel() const
{
    return m_profile.equipmentLabel;
}

QString ProfileGameAdapter::gearSetLabel() const
{
    return m_profile.gearSetLabel;
}

QString ProfileGameAdapter::teamLabel() const
{
    return m_profile.teamLabel;
}

QString ProfileGameAdapter::adapterType() const
{
    return m_profile.adapterType;
}

const GameProfile &ProfileGameAdapter::profile() const
{
    return m_profile;
}

} // namespace CharacterLab
