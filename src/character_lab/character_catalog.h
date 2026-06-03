#pragma once

#include "character_lab/character_lab_types.h"
#include "character_lab/gacha_game_adapter_registry.h"

#include <QHash>
#include <QString>

namespace CharacterLab
{

class CharacterCatalog
{
public:
    CatalogLoadResult loadFromDataRoot(const QString &dataRootPath);

    QVector<GameProfile> games() const;
    QVector<CharacterProfile> charactersForGame(const QString &gameId) const;
    QVector<EquipmentItem> equipmentForGame(const QString &gameId) const;
    QVector<GearSet> gearSetsForGame(const QString &gameId) const;
    QVector<TeamTemplate> teamsForGame(const QString &gameId) const;

    const GameProfile *game(const QString &gameId) const;
    const CharacterProfile *character(const QString &gameId, const QString &characterId) const;
    const EquipmentItem *equipment(const QString &gameId, const QString &equipmentId) const;
    const GearSet *gearSet(const QString &gameId, const QString &gearSetId) const;
    const TeamTemplate *team(const QString &gameId, const QString &teamTemplateId) const;

    const GachaGameAdapterRegistry &adapterRegistry() const;

private:
    static QString key(const QString &gameId, const QString &id);

    QHash<QString, GameProfile> m_games;
    QHash<QString, CharacterProfile> m_characters;
    QHash<QString, EquipmentItem> m_equipment;
    QHash<QString, GearSet> m_gearSets;
    QHash<QString, TeamTemplate> m_teams;
    GachaGameAdapterRegistry m_adapterRegistry;
};

} // namespace CharacterLab
