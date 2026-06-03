#include "character_lab/character_catalog.h"

#include "character_lab/build_profile.h"
#include "character_lab/character_profile.h"
#include "character_lab/game_profile.h"

#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

#include <utility>

namespace CharacterLab
{

namespace
{
QJsonDocument readJson(const QString &path, QStringList *errors)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
    {
        if (errors != nullptr)
        {
            errors->append(QStringLiteral("Cannot open %1").arg(path));
        }
        return {};
    }
    QJsonParseError parseError;
    const QJsonDocument document = QJsonDocument::fromJson(file.readAll(), &parseError);
    if (parseError.error != QJsonParseError::NoError && errors != nullptr)
    {
        errors->append(QStringLiteral("Invalid JSON in %1: %2").arg(path, parseError.errorString()));
    }
    return document;
}

QJsonArray arrayFromPack(const QJsonDocument &document, const QString &arrayKey)
{
    if (document.isArray())
    {
        return document.array();
    }
    return document.object().value(arrayKey).toArray();
}

QString gameFolder(const QString &gameId)
{
    if (gameId == QStringLiteral("genshin"))
    {
        return QStringLiteral("genshin");
    }
    if (gameId == QStringLiteral("star_rail"))
    {
        return QStringLiteral("star_rail");
    }
    if (gameId == QStringLiteral("wuthering_waves"))
    {
        return QStringLiteral("wuthering_waves");
    }
    if (gameId == QStringLiteral("zzz"))
    {
        return QStringLiteral("zzz");
    }
    return gameId;
}
} // namespace

CatalogLoadResult CharacterCatalog::loadFromDataRoot(const QString &dataRootPath)
{
    CatalogLoadResult result;
    m_games.clear();
    m_characters.clear();
    m_equipment.clear();
    m_gearSets.clear();
    m_teams.clear();
    m_adapterRegistry = GachaGameAdapterRegistry{};

    const QDir root(dataRootPath);
    const QJsonDocument gamesDocument = readJson(root.filePath(QStringLiteral("games.json")), &result.errors);
    for (const QJsonValue &value : arrayFromPack(gamesDocument, QStringLiteral("games")))
    {
        const GameProfile profile = gameProfileFromJson(value.toObject(), &result.errors);
        if (!profile.gameId.isEmpty())
        {
            m_games.insert(profile.gameId, profile);
            m_adapterRegistry.registerProfile(profile);
        }
    }

    for (const GameProfile &profile : std::as_const(m_games))
    {
        const QDir gameDir(root.filePath(gameFolder(profile.gameId)));
        const QJsonDocument characterDocument = readJson(gameDir.filePath(QStringLiteral("characters.json")), &result.errors);
        for (const QJsonValue &value : arrayFromPack(characterDocument, QStringLiteral("characters")))
        {
            const CharacterProfile character = characterProfileFromJson(value.toObject(), &result.errors);
            if (!character.characterId.isEmpty())
            {
                m_characters.insert(key(character.gameId, character.characterId), character);
            }
        }

        const QString equipmentFile = profile.gameId == QStringLiteral("genshin")
            ? QStringLiteral("weapons.json")
            : QStringLiteral("equipment.json");
        const QJsonDocument equipmentDocument = readJson(gameDir.filePath(equipmentFile), &result.errors);
        for (const QJsonValue &value : arrayFromPack(equipmentDocument, profile.gameId == QStringLiteral("genshin") ? QStringLiteral("weapons") : QStringLiteral("equipment")))
        {
            const EquipmentItem item = equipmentItemFromJson(value.toObject(), &result.errors);
            if (!item.equipmentId.isEmpty())
            {
                m_equipment.insert(key(item.gameId, item.equipmentId), item);
            }
        }

        const QJsonDocument gearDocument = readJson(gameDir.filePath(QStringLiteral("gear_sets.json")), &result.errors);
        for (const QJsonValue &value : arrayFromPack(gearDocument, QStringLiteral("gearSets")))
        {
            const GearSet set = gearSetFromJson(value.toObject(), &result.errors);
            if (!set.gearSetId.isEmpty())
            {
                m_gearSets.insert(key(set.gameId, set.gearSetId), set);
            }
        }

        const QJsonDocument teamDocument = readJson(gameDir.filePath(QStringLiteral("teams.json")), &result.errors);
        for (const QJsonValue &value : arrayFromPack(teamDocument, QStringLiteral("teams")))
        {
            const TeamTemplate teamTemplate = teamTemplateFromJson(value.toObject(), &result.errors);
            if (!teamTemplate.teamTemplateId.isEmpty())
            {
                m_teams.insert(key(teamTemplate.gameId, teamTemplate.teamTemplateId), teamTemplate);
            }
        }
    }

    result.errors.append(m_adapterRegistry.validateTerminology());
    result.success = result.errors.isEmpty();
    return result;
}

QVector<GameProfile> CharacterCatalog::games() const
{
    QVector<GameProfile> out;
    for (const GameProfile &game : m_games)
    {
        out.append(game);
    }
    return out;
}

QVector<CharacterProfile> CharacterCatalog::charactersForGame(const QString &gameId) const
{
    QVector<CharacterProfile> out;
    for (const CharacterProfile &character : m_characters)
    {
        if (character.gameId == gameId)
        {
            out.append(character);
        }
    }
    return out;
}

QVector<EquipmentItem> CharacterCatalog::equipmentForGame(const QString &gameId) const
{
    QVector<EquipmentItem> out;
    for (const EquipmentItem &item : m_equipment)
    {
        if (item.gameId == gameId)
        {
            out.append(item);
        }
    }
    return out;
}

QVector<GearSet> CharacterCatalog::gearSetsForGame(const QString &gameId) const
{
    QVector<GearSet> out;
    for (const GearSet &set : m_gearSets)
    {
        if (set.gameId == gameId)
        {
            out.append(set);
        }
    }
    return out;
}

QVector<TeamTemplate> CharacterCatalog::teamsForGame(const QString &gameId) const
{
    QVector<TeamTemplate> out;
    for (const TeamTemplate &teamTemplate : m_teams)
    {
        if (teamTemplate.gameId == gameId)
        {
            out.append(teamTemplate);
        }
    }
    return out;
}

const GameProfile *CharacterCatalog::game(const QString &gameId) const
{
    auto it = m_games.constFind(gameId);
    return it == m_games.cend() ? nullptr : &it.value();
}

const CharacterProfile *CharacterCatalog::character(const QString &gameId, const QString &characterId) const
{
    auto it = m_characters.constFind(key(gameId, characterId));
    return it == m_characters.cend() ? nullptr : &it.value();
}

const EquipmentItem *CharacterCatalog::equipment(const QString &gameId, const QString &equipmentId) const
{
    auto it = m_equipment.constFind(key(gameId, equipmentId));
    return it == m_equipment.cend() ? nullptr : &it.value();
}

const GearSet *CharacterCatalog::gearSet(const QString &gameId, const QString &gearSetId) const
{
    auto it = m_gearSets.constFind(key(gameId, gearSetId));
    return it == m_gearSets.cend() ? nullptr : &it.value();
}

const TeamTemplate *CharacterCatalog::team(const QString &gameId, const QString &teamTemplateId) const
{
    auto it = m_teams.constFind(key(gameId, teamTemplateId));
    return it == m_teams.cend() ? nullptr : &it.value();
}

const GachaGameAdapterRegistry &CharacterCatalog::adapterRegistry() const
{
    return m_adapterRegistry;
}

QString CharacterCatalog::key(const QString &gameId, const QString &id)
{
    return gameId + QLatin1Char(':') + id;
}

} // namespace CharacterLab
