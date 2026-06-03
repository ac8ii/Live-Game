#include "character_intelligence/content_registry_loader.h"

#include <QDir>
#include <QFile>
#include <QHash>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSet>

namespace CharacterIntelligence
{

namespace
{

QString valueString(const QJsonObject &object, const QString &key)
{
    return object.value(key).toString().trimmed();
}

QJsonObject localizedName(const QJsonObject &object)
{
    return object.value(QStringLiteral("displayName")).toObject();
}

bool hasDisplayName(const QJsonObject &object)
{
    const QJsonObject displayName = localizedName(object);
    return !displayName.value(QStringLiteral("en")).toString().trimmed().isEmpty();
}

bool isValidVersion(const QString &value)
{
    static const QRegularExpression versionPattern(
        QStringLiteral("^(v)?\\d+(\\.\\d+){1,3}$|^dev-\\d{4}\\.\\d{2}\\.\\d{2}$"));
    return versionPattern.match(value.trimmed()).hasMatch();
}

bool hasSourceMetadata(const QJsonObject &object)
{
    const QJsonObject source = object.value(QStringLiteral("source")).toObject();
    return !source.value(QStringLiteral("sourceType")).toString().trimmed().isEmpty()
        && !source.value(QStringLiteral("reviewState")).toString().trimmed().isEmpty()
        && source.contains(QStringLiteral("confidence"));
}

double sourceConfidence(const QJsonObject &object)
{
    return object.value(QStringLiteral("source")).toObject().value(QStringLiteral("confidence")).toDouble(-1.0);
}

QString sourceType(const QJsonObject &object)
{
    return object.value(QStringLiteral("source")).toObject().value(QStringLiteral("sourceType")).toString().trimmed();
}

QString entityVersion(const QJsonObject &object, const QString &preferredKey)
{
    const QString preferred = valueString(object, preferredKey);
    if (!preferred.isEmpty())
    {
        return preferred;
    }
    return valueString(object, QStringLiteral("contentVersion"));
}

QStringList stringList(const QJsonObject &object, const QString &key)
{
    QStringList out;
    for (const QJsonValue &value : object.value(key).toArray())
    {
        const QString item = value.toString().trimmed();
        if (!item.isEmpty())
        {
            out.append(item);
        }
    }
    return out;
}

} // namespace

QStringList DevelopmentContentRegistryLoadResult::errorMessages() const
{
    QStringList messages;
    for (const DevelopmentContentRegistryValidationIssue &issue : issues)
    {
        if (issue.severity == QStringLiteral("error"))
        {
            messages.append(QStringLiteral("%1:%2 %3")
                                .arg(issue.entityType, issue.entityId, issue.message));
        }
    }
    return messages;
}

DevelopmentContentRegistryLoadResult DevelopmentContentRegistryLoader::loadFromDirectory(const QString &directoryPath) const
{
    DevelopmentContentRegistryLoadResult result;
    const QDir dir(directoryPath);
    if (!dir.exists())
    {
        addIssue(&result.issues,
                 QStringLiteral("registry"),
                 directoryPath,
                 QStringLiteral("Development content registry directory does not exist."));
        return result;
    }

    result.registry.games = readArrayFile(dir.filePath(QStringLiteral("games.sample.json")),
                                          QStringLiteral("games"),
                                          &result.issues);
    result.registry.characters = readArrayFile(dir.filePath(QStringLiteral("characters.sample.json")),
                                               QStringLiteral("characters"),
                                               &result.issues);
    result.registry.builds = readArrayFile(dir.filePath(QStringLiteral("builds.sample.json")),
                                           QStringLiteral("builds"),
                                           &result.issues);
    result.registry.teams = readArrayFile(dir.filePath(QStringLiteral("teams.sample.json")),
                                          QStringLiteral("teams"),
                                          &result.issues);

    validateRegistry(&result);
    result.success = result.errorMessages().isEmpty();
    return result;
}

QJsonArray DevelopmentContentRegistryLoader::readArrayFile(const QString &path,
                                                           const QString &arrayKey,
                                                           QVector<DevelopmentContentRegistryValidationIssue> *issues)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text))
    {
        addIssue(issues,
                 QStringLiteral("file"),
                 path,
                 QStringLiteral("Cannot open development registry file."));
        return {};
    }

    QJsonParseError parseError;
    const QJsonDocument document = QJsonDocument::fromJson(file.readAll(), &parseError);
    if (parseError.error != QJsonParseError::NoError)
    {
        addIssue(issues,
                 QStringLiteral("file"),
                 path,
                 QStringLiteral("Invalid JSON: %1").arg(parseError.errorString()));
        return {};
    }

    if (document.isArray())
    {
        return document.array();
    }

    const QJsonArray array = document.object().value(arrayKey).toArray();
    if (array.isEmpty())
    {
        addIssue(issues,
                 QStringLiteral("file"),
                 path,
                 QStringLiteral("Missing or empty array '%1'.").arg(arrayKey));
    }
    return array;
}

void DevelopmentContentRegistryLoader::validateRegistry(DevelopmentContentRegistryLoadResult *result)
{
    if (result == nullptr)
    {
        return;
    }

    QSet<QString> gameIds;
    QSet<QString> characterIds;

    for (const QJsonValue &value : result->registry.games)
    {
        const QJsonObject game = value.toObject();
        const QString gameId = valueString(game, QStringLiteral("gameId"));
        if (gameId.isEmpty())
        {
            addIssue(&result->issues, QStringLiteral("GameProfile"), QString(), QStringLiteral("Missing gameId."));
            continue;
        }
        gameIds.insert(gameId);
        if (!hasDisplayName(game))
        {
            addIssue(&result->issues, QStringLiteral("GameProfile"), gameId, QStringLiteral("Missing English localized displayName."));
        }
        if (valueString(game, QStringLiteral("adapterId")).isEmpty())
        {
            addIssue(&result->issues, QStringLiteral("GameProfile"), gameId, QStringLiteral("Missing adapterId."));
        }
        if (!isValidVersion(valueString(game, QStringLiteral("contentVersion"))))
        {
            addIssue(&result->issues, QStringLiteral("GameProfile"), gameId, QStringLiteral("Invalid contentVersion."));
        }
        if (!hasSourceMetadata(game) || sourceConfidence(game) < 0.0 || sourceConfidence(game) > 1.0)
        {
            addIssue(&result->issues, QStringLiteral("GameProfile"), gameId, QStringLiteral("Missing or invalid source metadata."));
        }
        if (sourceType(game).isEmpty())
        {
            addIssue(&result->issues, QStringLiteral("GameProfile"), gameId, QStringLiteral("Missing source type."));
        }
    }

    QHash<QString, int> charactersPerGame;
    for (const QJsonValue &value : result->registry.characters)
    {
        const QJsonObject character = value.toObject();
        const QString characterId = valueString(character, QStringLiteral("characterId"));
        const QString gameId = valueString(character, QStringLiteral("gameId"));
        if (characterId.isEmpty())
        {
            addIssue(&result->issues, QStringLiteral("CharacterProfile"), QString(), QStringLiteral("Missing characterId."));
            continue;
        }
        characterIds.insert(characterId);
        charactersPerGame[gameId] += 1;
        if (gameId.isEmpty() || !gameIds.contains(gameId))
        {
            addIssue(&result->issues, QStringLiteral("CharacterProfile"), characterId, QStringLiteral("Missing or unknown gameId."));
        }
        if (!hasDisplayName(character))
        {
            addIssue(&result->issues, QStringLiteral("CharacterProfile"), characterId, QStringLiteral("Missing English localized displayName."));
        }
        if (stringList(character, QStringLiteral("roles")).isEmpty())
        {
            addIssue(&result->issues, QStringLiteral("CharacterProfile"), characterId, QStringLiteral("Missing roles."));
        }
        if (!isValidVersion(entityVersion(character, QStringLiteral("profileVersion"))))
        {
            addIssue(&result->issues, QStringLiteral("CharacterProfile"), characterId, QStringLiteral("Invalid profileVersion."));
        }
        if (!hasSourceMetadata(character) || sourceConfidence(character) < 0.0 || sourceConfidence(character) > 1.0)
        {
            addIssue(&result->issues, QStringLiteral("CharacterProfile"), characterId, QStringLiteral("Missing or invalid source metadata."));
        }
    }

    for (const QString &gameId : gameIds)
    {
        if (charactersPerGame.value(gameId) < 2)
        {
            addIssue(&result->issues, QStringLiteral("CharacterProfile"), gameId, QStringLiteral("Expected at least 2 characters for game."));
        }
    }

    for (const QJsonValue &value : result->registry.builds)
    {
        const QJsonObject build = value.toObject();
        const QString buildId = valueString(build, QStringLiteral("buildId"));
        const QString characterId = valueString(build, QStringLiteral("characterId"));
        if (buildId.isEmpty())
        {
            addIssue(&result->issues, QStringLiteral("BuildProfile"), QString(), QStringLiteral("Missing buildId."));
            continue;
        }
        if (characterId.isEmpty() || !characterIds.contains(characterId))
        {
            addIssue(&result->issues, QStringLiteral("BuildProfile"), buildId, QStringLiteral("Build references missing character."));
        }
        if (!isValidVersion(entityVersion(build, QStringLiteral("contentVersion"))))
        {
            addIssue(&result->issues, QStringLiteral("BuildProfile"), buildId, QStringLiteral("Invalid contentVersion."));
        }
        if (!hasSourceMetadata(build) || sourceConfidence(build) < 0.0 || sourceConfidence(build) > 1.0)
        {
            addIssue(&result->issues, QStringLiteral("BuildProfile"), buildId, QStringLiteral("Missing or invalid source metadata."));
        }
        if (build.value(QStringLiteral("equipmentRecommendations")).toArray().isEmpty())
        {
            addIssue(&result->issues, QStringLiteral("BuildProfile"), buildId, QStringLiteral("Missing equipmentRecommendations."));
        }
        if (build.value(QStringLiteral("statPriorities")).toArray().isEmpty())
        {
            addIssue(&result->issues, QStringLiteral("BuildProfile"), buildId, QStringLiteral("Missing statPriorities."));
        }
        if (build.value(QStringLiteral("upgradePriorities")).toArray().isEmpty())
        {
            addIssue(&result->issues, QStringLiteral("BuildProfile"), buildId, QStringLiteral("Missing upgradePriorities."));
        }
    }

    for (const QJsonValue &value : result->registry.teams)
    {
        const QJsonObject team = value.toObject();
        const QString teamId = valueString(team, QStringLiteral("teamId"));
        const QString gameId = valueString(team, QStringLiteral("gameId"));
        if (teamId.isEmpty())
        {
            addIssue(&result->issues, QStringLiteral("TeamProfile"), QString(), QStringLiteral("Missing teamId."));
            continue;
        }
        if (gameId.isEmpty() || !gameIds.contains(gameId))
        {
            addIssue(&result->issues, QStringLiteral("TeamProfile"), teamId, QStringLiteral("Missing or unknown gameId."));
        }
        if (!hasDisplayName(team))
        {
            addIssue(&result->issues, QStringLiteral("TeamProfile"), teamId, QStringLiteral("Missing English localized displayName."));
        }
        for (const QString &memberId : stringList(team, QStringLiteral("members")))
        {
            if (!characterIds.contains(memberId))
            {
                addIssue(&result->issues, QStringLiteral("TeamProfile"), teamId, QStringLiteral("Team references missing character %1.").arg(memberId));
            }
        }
        if (!isValidVersion(entityVersion(team, QStringLiteral("contentVersion"))))
        {
            addIssue(&result->issues, QStringLiteral("TeamProfile"), teamId, QStringLiteral("Invalid contentVersion."));
        }
        if (!hasSourceMetadata(team) || sourceConfidence(team) < 0.0 || sourceConfidence(team) > 1.0)
        {
            addIssue(&result->issues, QStringLiteral("TeamProfile"), teamId, QStringLiteral("Missing or invalid source metadata."));
        }
    }
}

void DevelopmentContentRegistryLoader::addIssue(QVector<DevelopmentContentRegistryValidationIssue> *issues,
                                                const QString &entityType,
                                                const QString &entityId,
                                                const QString &message)
{
    if (issues == nullptr)
    {
        return;
    }
    DevelopmentContentRegistryValidationIssue issue;
    issue.severity = QStringLiteral("error");
    issue.entityType = entityType;
    issue.entityId = entityId;
    issue.message = message;
    issues->append(issue);
}

} // namespace CharacterIntelligence
