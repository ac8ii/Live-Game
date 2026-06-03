#include "character_lab/build_catalog.h"

#include "character_lab/build_profile.h"

#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSet>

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

QString gameFolder(const QString &gameId)
{
    return gameId;
}

bool validStatus(const QString &status)
{
    static const QSet<QString> statuses{
        QStringLiteral("recommended"),
        QStringLiteral("community_meta"),
        QStringLiteral("livegame_suggested"),
        QStringLiteral("needs_review"),
        QStringLiteral("experimental"),
    };
    return statuses.contains(status);
}
} // namespace

CatalogLoadResult BuildCatalog::loadFromDataRoot(const QString &dataRootPath, const CharacterCatalog &characterCatalog)
{
    CatalogLoadResult result;
    m_builds.clear();

    const QDir root(dataRootPath);
    for (const GameProfile &game : characterCatalog.games())
    {
        const QJsonDocument document = readJson(QDir(root.filePath(gameFolder(game.gameId))).filePath(QStringLiteral("builds.json")), &result.errors);
        const QJsonObject object = document.object();
        const QString sourceType = object.value(QStringLiteral("sourceType")).toString();
        const QString lastUpdated = object.value(QStringLiteral("lastUpdated")).toString();
        for (const QJsonValue &value : object.value(QStringLiteral("builds")).toArray())
        {
            const BuildProfile buildProfile = buildProfileFromJson(value.toObject(), sourceType, lastUpdated, &result.errors);
            if (buildProfile.buildId.isEmpty())
            {
                continue;
            }
            if (characterCatalog.character(buildProfile.gameId, buildProfile.characterId) == nullptr)
            {
                result.errors.append(QStringLiteral("Build %1 references missing character %2/%3")
                                         .arg(buildProfile.buildId, buildProfile.gameId, buildProfile.characterId));
            }
            if (buildProfile.patchVersion.isEmpty())
            {
                result.errors.append(QStringLiteral("Build %1 missing patchVersion").arg(buildProfile.buildId));
            }
            if (!validStatus(buildProfile.recommendationStatus))
            {
                result.errors.append(QStringLiteral("Build %1 has invalid recommendationStatus %2")
                                         .arg(buildProfile.buildId, buildProfile.recommendationStatus));
            }
            for (const QString &equipmentId : buildProfile.recommendedEquipmentIds + buildProfile.alternativeEquipmentIds)
            {
                if (characterCatalog.equipment(buildProfile.gameId, equipmentId) == nullptr)
                {
                    result.errors.append(QStringLiteral("Build %1 references missing equipment %2")
                                             .arg(buildProfile.buildId, equipmentId));
                }
            }
            for (const QString &gearSetId : buildProfile.recommendedGearSetIds)
            {
                if (characterCatalog.gearSet(buildProfile.gameId, gearSetId) == nullptr)
                {
                    result.errors.append(QStringLiteral("Build %1 references missing gear set %2")
                                             .arg(buildProfile.buildId, gearSetId));
                }
            }
            for (const QString &teamTemplateId : buildProfile.teamTemplateIds)
            {
                if (characterCatalog.team(buildProfile.gameId, teamTemplateId) == nullptr)
                {
                    result.errors.append(QStringLiteral("Build %1 references missing team %2")
                                             .arg(buildProfile.buildId, teamTemplateId));
                }
            }
            m_builds.insert(key(buildProfile.gameId, buildProfile.buildId), buildProfile);
        }
    }

    result.success = result.errors.isEmpty();
    return result;
}

QVector<BuildProfile> BuildCatalog::buildsForGame(const QString &gameId) const
{
    QVector<BuildProfile> out;
    for (const BuildProfile &buildProfile : m_builds)
    {
        if (buildProfile.gameId == gameId)
        {
            out.append(buildProfile);
        }
    }
    return out;
}

QVector<BuildProfile> BuildCatalog::buildsForCharacter(const QString &gameId, const QString &characterId) const
{
    QVector<BuildProfile> out;
    for (const BuildProfile &buildProfile : m_builds)
    {
        if (buildProfile.gameId == gameId && buildProfile.characterId == characterId)
        {
            out.append(buildProfile);
        }
    }
    return out;
}

const BuildProfile *BuildCatalog::build(const QString &gameId, const QString &buildId) const
{
    auto it = m_builds.constFind(key(gameId, buildId));
    return it == m_builds.cend() ? nullptr : &it.value();
}

QString BuildCatalog::key(const QString &gameId, const QString &id)
{
    return gameId + QLatin1Char(':') + id;
}

} // namespace CharacterLab
