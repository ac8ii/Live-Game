#include "character_intelligence/manual_account_importer.h"

#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QJsonValue>

namespace CharacterIntelligence
{

namespace
{

QString stringValue(const QJsonObject &object, const QString &key)
{
    const QJsonValue value = object.value(key);
    if (value.isString())
    {
        return value.toString().trimmed();
    }
    if (value.isDouble())
    {
        return QString::number(value.toDouble());
    }
    if (value.isBool())
    {
        return value.toBool() ? QStringLiteral("true") : QStringLiteral("false");
    }
    return {};
}

LocalizedText localizedValue(const QJsonValue &value)
{
    if (value.isObject())
    {
        LocalizedText text;
        text.defaultLocale = QStringLiteral("en");
        const QJsonObject object = value.toObject();
        for (auto it = object.constBegin(); it != object.constEnd(); ++it)
        {
            if (it.value().isString())
            {
                text.values.insert(it.key().toLower(), it.value().toString());
            }
        }
        return text;
    }
    if (value.isString())
    {
        return localized(value.toString());
    }
    return {};
}

QStringList stringListValue(const QJsonObject &object, const QString &key)
{
    QStringList values;
    const QJsonValue value = object.value(key);
    if (value.isArray())
    {
        const QJsonArray array = value.toArray();
        for (const QJsonValue &item : array)
        {
            if (item.isString())
            {
                values.append(item.toString().trimmed());
            }
        }
    }
    else if (value.isString())
    {
        values.append(value.toString().trimmed());
    }
    values.removeAll(QString());
    values.removeDuplicates();
    return values;
}

QString jsonString(const QJsonValue &value)
{
    if (value.isString())
    {
        return value.toString();
    }
    if (value.isDouble())
    {
        return QString::number(value.toDouble());
    }
    if (value.isBool())
    {
        return value.toBool() ? QStringLiteral("true") : QStringLiteral("false");
    }
    if (value.isObject())
    {
        return QString::fromUtf8(QJsonDocument(value.toObject()).toJson(QJsonDocument::Compact));
    }
    if (value.isArray())
    {
        return QString::fromUtf8(QJsonDocument(value.toArray()).toJson(QJsonDocument::Compact));
    }
    return {};
}

QHash<QString, QString> metadataValue(const QJsonObject &object)
{
    QHash<QString, QString> metadata;
    for (auto it = object.constBegin(); it != object.constEnd(); ++it)
    {
        const QString value = jsonString(it.value());
        if (!value.trimmed().isEmpty())
        {
            metadata.insert(it.key(), value);
        }
    }
    return metadata;
}

QHash<QString, double> numericMap(const QJsonObject &object, QHash<QString, QString> *expressions = nullptr)
{
    QHash<QString, double> values;
    for (auto it = object.constBegin(); it != object.constEnd(); ++it)
    {
        if (it.value().isDouble())
        {
            values.insert(it.key(), it.value().toDouble());
            continue;
        }
        if (it.value().isString())
        {
            bool ok = false;
            const double number = it.value().toString().toDouble(&ok);
            if (ok)
            {
                values.insert(it.key(), number);
            }
            else if (expressions != nullptr)
            {
                expressions->insert(it.key(), it.value().toString());
            }
        }
        else if (expressions != nullptr)
        {
            expressions->insert(it.key(), jsonString(it.value()));
        }
    }
    return values;
}

SourceMetadata sourceValue(const QJsonObject &object, const QString &fallbackSourceId)
{
    SourceMetadata source;
    source.sourceType = stringValue(object, QStringLiteral("sourceType"));
    source.sourceId = stringValue(object, QStringLiteral("sourceId"));
    source.sourceVersion = stringValue(object, QStringLiteral("sourceVersion"));
    source.schemaVersion = stringValue(object, QStringLiteral("schemaVersion"));
    source.patchVersion = stringValue(object, QStringLiteral("patchVersion"));
    source.syncRevision = stringValue(object, QStringLiteral("syncRevision"));
    source.generatedAtIso = stringValue(object, QStringLiteral("generatedAtIso"));
    if (source.sourceId.trimmed().isEmpty())
    {
        source.sourceId = fallbackSourceId;
    }
    if (object.value(QStringLiteral("confidence")).isDouble())
    {
        source.confidence = object.value(QStringLiteral("confidence")).toDouble();
    }
    source.mockData = source.sourceType == QStringLiteral("DEV_SAMPLE")
        || source.sourceType == QStringLiteral("MOCK")
        || source.sourceType == QStringLiteral("MOCK_DATA");
    return source;
}

CharacterStatBlock statBlockValue(const QJsonObject &object,
                                  const QString &fallbackGameId,
                                  const QString &fallbackCharacterId,
                                  const SourceMetadata &fallbackSource)
{
    CharacterStatBlock stats;
    stats.characterId = stringValue(object, QStringLiteral("characterId"));
    if (stats.characterId.trimmed().isEmpty())
    {
        stats.characterId = fallbackCharacterId;
    }
    stats.gameId = stringValue(object, QStringLiteral("gameId"));
    if (stats.gameId.trimmed().isEmpty())
    {
        stats.gameId = fallbackGameId;
    }
    stats.statSystemId = stringValue(object, QStringLiteral("statSystemId"));

    const QJsonObject numericSource = object.value(QStringLiteral("numericStats")).isObject()
        ? object.value(QStringLiteral("numericStats")).toObject()
        : object;
    stats.numericStats = numericMap(numericSource, &stats.statExpressions);
    stats.metadata = object.value(QStringLiteral("metadata")).isObject()
        ? metadataValue(object.value(QStringLiteral("metadata")).toObject())
        : QHash<QString, QString>{};
    stats.source = object.value(QStringLiteral("source")).isObject()
        ? sourceValue(object.value(QStringLiteral("source")).toObject(), QStringLiteral("manual_import.stats.%1").arg(stats.characterId))
        : fallbackSource;
    return stats;
}

OwnedCharacter ownedCharacterValue(const QJsonObject &object, const AccountSnapshot &snapshot)
{
    OwnedCharacter character;
    character.characterId = stringValue(object, QStringLiteral("characterId"));
    character.gameId = stringValue(object, QStringLiteral("gameId"));
    if (character.gameId.trimmed().isEmpty())
    {
        character.gameId = snapshot.gameId;
    }
    character.displayName = localizedValue(object.value(QStringLiteral("displayName")));
    character.roleIds = stringListValue(object, QStringLiteral("roles"));
    if (character.roleIds.isEmpty())
    {
        character.roleIds = stringListValue(object, QStringLiteral("roleIds"));
    }
    character.levelBandId = stringValue(object, QStringLiteral("levelBandId"));
    character.investmentLevelId = stringValue(object, QStringLiteral("investmentLevelId"));
    character.selected = object.value(QStringLiteral("selected")).toBool(false)
        || character.characterId == snapshot.selectedCharacterId;
    character.metadata = object.value(QStringLiteral("metadata")).isObject()
        ? metadataValue(object.value(QStringLiteral("metadata")).toObject())
        : QHash<QString, QString>{};
    character.source = object.value(QStringLiteral("source")).isObject()
        ? sourceValue(object.value(QStringLiteral("source")).toObject(), QStringLiteral("manual_import.character.%1").arg(character.characterId))
        : snapshot.source;
    if (object.value(QStringLiteral("stats")).isObject())
    {
        character.stats = statBlockValue(object.value(QStringLiteral("stats")).toObject(),
                                         character.gameId,
                                         character.characterId,
                                         character.source);
    }
    return character;
}

OwnedEquipment ownedEquipmentValue(const QJsonObject &object, const AccountSnapshot &snapshot)
{
    OwnedEquipment equipment;
    equipment.equipmentId = stringValue(object, QStringLiteral("equipmentId"));
    equipment.gameId = stringValue(object, QStringLiteral("gameId"));
    if (equipment.gameId.trimmed().isEmpty())
    {
        equipment.gameId = snapshot.gameId;
    }
    equipment.equipmentSystemId = stringValue(object, QStringLiteral("equipmentSystemId"));
    equipment.slotId = stringValue(object, QStringLiteral("slotId"));
    equipment.itemId = stringValue(object, QStringLiteral("itemId"));
    equipment.displayName = localizedValue(object.value(QStringLiteral("displayName")));
    equipment.levelBandId = stringValue(object, QStringLiteral("levelBandId"));
    equipment.refinementRankId = stringValue(object, QStringLiteral("refinementRankId"));
    equipment.equippedCharacterId = stringValue(object, QStringLiteral("equippedCharacterId"));
    if (object.value(QStringLiteral("statValues")).isObject())
    {
        equipment.statValues = numericMap(object.value(QStringLiteral("statValues")).toObject());
    }
    equipment.metadata = object.value(QStringLiteral("metadata")).isObject()
        ? metadataValue(object.value(QStringLiteral("metadata")).toObject())
        : QHash<QString, QString>{};
    equipment.source = object.value(QStringLiteral("source")).isObject()
        ? sourceValue(object.value(QStringLiteral("source")).toObject(), QStringLiteral("manual_import.equipment.%1").arg(equipment.itemId))
        : snapshot.source;
    return equipment;
}

OwnedGearPiece ownedGearValue(const QJsonObject &object, const AccountSnapshot &snapshot)
{
    OwnedGearPiece gear;
    gear.gearPieceId = stringValue(object, QStringLiteral("gearPieceId"));
    gear.gameId = stringValue(object, QStringLiteral("gameId"));
    if (gear.gameId.trimmed().isEmpty())
    {
        gear.gameId = snapshot.gameId;
    }
    gear.gearSystemId = stringValue(object, QStringLiteral("gearSystemId"));
    gear.slotId = stringValue(object, QStringLiteral("slotId"));
    gear.setId = stringValue(object, QStringLiteral("setId"));
    gear.itemId = stringValue(object, QStringLiteral("itemId"));
    gear.displayName = localizedValue(object.value(QStringLiteral("displayName")));
    gear.equippedCharacterId = stringValue(object, QStringLiteral("equippedCharacterId"));
    if (object.value(QStringLiteral("statValues")).isObject())
    {
        gear.statValues = numericMap(object.value(QStringLiteral("statValues")).toObject());
    }
    gear.metadata = object.value(QStringLiteral("metadata")).isObject()
        ? metadataValue(object.value(QStringLiteral("metadata")).toObject())
        : QHash<QString, QString>{};
    gear.source = object.value(QStringLiteral("source")).isObject()
        ? sourceValue(object.value(QStringLiteral("source")).toObject(), QStringLiteral("manual_import.gear.%1").arg(gear.gearPieceId))
        : snapshot.source;
    return gear;
}

OwnedResource ownedResourceValue(const QJsonObject &object, const AccountSnapshot &snapshot)
{
    OwnedResource resource;
    resource.resourceId = stringValue(object, QStringLiteral("resourceId"));
    resource.gameId = stringValue(object, QStringLiteral("gameId"));
    if (resource.gameId.trimmed().isEmpty())
    {
        resource.gameId = snapshot.gameId;
    }
    resource.displayName = localizedValue(object.value(QStringLiteral("displayName")));
    if (object.value(QStringLiteral("quantity")).isDouble())
    {
        resource.quantity = object.value(QStringLiteral("quantity")).toDouble();
    }
    else
    {
        resource.quantityExpression = stringValue(object, QStringLiteral("quantity"));
    }
    resource.metadata = object.value(QStringLiteral("metadata")).isObject()
        ? metadataValue(object.value(QStringLiteral("metadata")).toObject())
        : QHash<QString, QString>{};
    resource.source = object.value(QStringLiteral("source")).isObject()
        ? sourceValue(object.value(QStringLiteral("source")).toObject(), QStringLiteral("manual_import.resource.%1").arg(resource.resourceId))
        : snapshot.source;
    return resource;
}

AccountTeam teamValue(const QJsonObject &object, const AccountSnapshot &snapshot)
{
    AccountTeam team;
    team.teamId = stringValue(object, QStringLiteral("teamId"));
    team.gameId = stringValue(object, QStringLiteral("gameId"));
    if (team.gameId.trimmed().isEmpty())
    {
        team.gameId = snapshot.gameId;
    }
    team.displayName = localizedValue(object.value(QStringLiteral("displayName")));
    team.characterIds = stringListValue(object, QStringLiteral("characterIds"));
    if (team.characterIds.isEmpty())
    {
        team.characterIds = stringListValue(object, QStringLiteral("members"));
    }
    team.roleIds = stringListValue(object, QStringLiteral("roleIds"));
    if (team.roleIds.isEmpty())
    {
        team.roleIds = stringListValue(object, QStringLiteral("roles"));
    }
    team.contentModeIds = stringListValue(object, QStringLiteral("contentModeIds"));
    team.metadata = object.value(QStringLiteral("metadata")).isObject()
        ? metadataValue(object.value(QStringLiteral("metadata")).toObject())
        : QHash<QString, QString>{};
    team.source = object.value(QStringLiteral("source")).isObject()
        ? sourceValue(object.value(QStringLiteral("source")).toObject(), QStringLiteral("manual_import.team.%1").arg(team.teamId))
        : snapshot.source;
    return team;
}

AccountPreferenceProfile preferencesValue(const QJsonObject &object)
{
    AccountPreferenceProfile preferences;
    preferences.preferredRoleIds = stringListValue(object, QStringLiteral("preferredRoleIds"));
    preferences.preferredContentModeIds = stringListValue(object, QStringLiteral("preferredContentModeIds"));
    preferences.investmentBudgetId = stringValue(object, QStringLiteral("investmentBudgetId"));
    preferences.riskToleranceId = stringValue(object, QStringLiteral("riskToleranceId"));
    preferences.avoidUpgradeTargetIds = stringListValue(object, QStringLiteral("avoidUpgradeTargetIds"));
    preferences.metadata = object.value(QStringLiteral("metadata")).isObject()
        ? metadataValue(object.value(QStringLiteral("metadata")).toObject())
        : QHash<QString, QString>{};
    return preferences;
}

SnapshotValidationIssue importError(const QString &message)
{
    SnapshotValidationIssue issue;
    issue.issueId = QStringLiteral("manual_import_error");
    issue.severityId = QStringLiteral("error");
    issue.fieldPath = QStringLiteral("json");
    issue.message = localized(message);
    issue.blocking = true;
    return issue;
}

} // namespace

SnapshotImportResult ManualAccountImporter::importFromFile(const QString &filePath,
                                                           const QStringList &knownCharacterIds) const
{
    SnapshotImportResult result;
    result.filePath = filePath;
    QFile file(filePath);
    if (!file.open(QIODevice::ReadOnly))
    {
        result.errorMessage = QStringLiteral("Unable to open account snapshot JSON: %1").arg(file.errorString());
        result.validation.errors.append(importError(result.errorMessage));
        return result;
    }
    return importFromJsonBytes(file.readAll(), filePath, knownCharacterIds);
}

SnapshotImportResult ManualAccountImporter::importFromJsonBytes(const QByteArray &jsonBytes,
                                                                const QString &sourceLabel,
                                                                const QStringList &knownCharacterIds) const
{
    SnapshotImportResult result;
    result.filePath = sourceLabel;

    QJsonParseError parseError;
    const QJsonDocument document = QJsonDocument::fromJson(jsonBytes, &parseError);
    if (parseError.error != QJsonParseError::NoError || !document.isObject())
    {
        result.errorMessage = QStringLiteral("Malformed account snapshot JSON: %1").arg(parseError.errorString());
        result.validation.errors.append(importError(result.errorMessage));
        return result;
    }

    const QJsonObject root = document.object();
    AccountSnapshot snapshot;
    snapshot.accountSnapshotId = stringValue(root, QStringLiteral("accountSnapshotId"));
    snapshot.gameId = stringValue(root, QStringLiteral("gameId"));
    snapshot.selectedCharacterId = stringValue(root, QStringLiteral("selectedCharacterId"));
    snapshot.accountRegionId = stringValue(root, QStringLiteral("accountRegionId"));
    snapshot.accountLevelBandId = stringValue(root, QStringLiteral("accountLevelBandId"));
    snapshot.patchVersion = stringValue(root, QStringLiteral("patchVersion"));
    snapshot.contentVersion = stringValue(root, QStringLiteral("contentVersion"));
    snapshot.capturedAt = QDateTime::fromString(stringValue(root, QStringLiteral("capturedAt")), Qt::ISODate);
    snapshot.source = root.value(QStringLiteral("source")).isObject()
        ? sourceValue(root.value(QStringLiteral("source")).toObject(), QStringLiteral("manual_import.account_snapshot"))
        : SourceMetadata{};
    if (snapshot.source.patchVersion.trimmed().isEmpty())
    {
        snapshot.source.patchVersion = snapshot.patchVersion;
    }
    snapshot.metadata = root.value(QStringLiteral("metadata")).isObject()
        ? metadataValue(root.value(QStringLiteral("metadata")).toObject())
        : QHash<QString, QString>{};

    const QJsonArray ownedCharacters = root.value(QStringLiteral("ownedCharacters")).toArray();
    for (const QJsonValue &value : ownedCharacters)
    {
        if (value.isObject())
        {
            snapshot.ownedCharacters.append(ownedCharacterValue(value.toObject(), snapshot));
        }
    }

    const QJsonArray ownedEquipment = root.value(QStringLiteral("ownedEquipment")).toArray();
    for (const QJsonValue &value : ownedEquipment)
    {
        if (value.isObject())
        {
            snapshot.ownedEquipment.append(ownedEquipmentValue(value.toObject(), snapshot));
        }
    }

    const QJsonArray ownedGear = root.value(QStringLiteral("ownedGear")).toArray();
    for (const QJsonValue &value : ownedGear)
    {
        if (value.isObject())
        {
            snapshot.ownedGear.append(ownedGearValue(value.toObject(), snapshot));
        }
    }

    const QJsonArray resources = root.value(QStringLiteral("ownedResources")).toArray();
    for (const QJsonValue &value : resources)
    {
        if (value.isObject())
        {
            snapshot.ownedResources.append(ownedResourceValue(value.toObject(), snapshot));
        }
    }

    const QJsonArray statBlocks = root.value(QStringLiteral("statBlocks")).toArray();
    for (const QJsonValue &value : statBlocks)
    {
        if (value.isObject())
        {
            snapshot.statBlocks.append(statBlockValue(value.toObject(), snapshot.gameId, snapshot.selectedCharacterId, snapshot.source));
        }
    }

    const QJsonArray teams = root.value(QStringLiteral("teams")).toArray();
    for (const QJsonValue &value : teams)
    {
        if (value.isObject())
        {
            snapshot.teams.append(teamValue(value.toObject(), snapshot));
        }
    }

    if (root.value(QStringLiteral("preferences")).isObject())
    {
        snapshot.preferences = preferencesValue(root.value(QStringLiteral("preferences")).toObject());
    }

    AccountSnapshotValidator validator;
    result.validation = validator.validate(snapshot, knownCharacterIds);
    result.snapshot = result.validation.normalizedSnapshot;
    result.source = result.snapshot.source;
    result.success = result.validation.valid;
    if (!result.success && !result.validation.errors.isEmpty())
    {
        result.errorMessage = result.validation.errors.first().message.display();
    }
    return result;
}

} // namespace CharacterIntelligence
