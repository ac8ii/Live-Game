#pragma once

#include "character_lab/character_lab_types.h"

#include <QString>

namespace CharacterLab
{

class GameAdapter
{
public:
    virtual ~GameAdapter() = default;

    virtual QString gameId() const = 0;
    virtual QString characterLabel() const = 0;
    virtual QString equipmentLabel() const = 0;
    virtual QString gearSetLabel() const = 0;
    virtual QString teamLabel() const = 0;
    virtual QString adapterType() const = 0;
};

class ProfileGameAdapter final : public GameAdapter
{
public:
    explicit ProfileGameAdapter(GameProfile profile);

    QString gameId() const override;
    QString characterLabel() const override;
    QString equipmentLabel() const override;
    QString gearSetLabel() const override;
    QString teamLabel() const override;
    QString adapterType() const override;
    const GameProfile &profile() const;

private:
    GameProfile m_profile;
};

} // namespace CharacterLab
