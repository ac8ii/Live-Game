#include "character_lab/character_profile.h"

#include <QJsonArray>

namespace CharacterLab
{

namespace
{
QStringList stringListFromJson(const QJsonValue &value)
{
    QStringList result;
    const QJsonArray array = value.toArray();
    for (const QJsonValue &entry : array)
    {
        const QString text = entry.toString().trimmed();
        if (!text.isEmpty())
        {
            result.append(text);
        }
    }
    return result;
}

QString requiredString(const QJsonObject &object, const QString &key, const QString &typeName, QStringList *errors)
{
    const QString value = object.value(key).toString();
    if (value.trimmed().isEmpty() && errors != nullptr)
    {
        errors->append(QStringLiteral("%1 missing %2").arg(typeName, key));
    }
    return value;
}
} // namespace

CharacterProfile characterProfileFromJson(const QJsonObject &object, QStringList *errors)
{
    CharacterProfile profile;
    profile.characterId = requiredString(object, QStringLiteral("characterId"), QStringLiteral("CharacterProfile"), errors);
    profile.gameId = requiredString(object, QStringLiteral("gameId"), QStringLiteral("CharacterProfile"), errors);
    profile.displayName = requiredString(object, QStringLiteral("displayName"), QStringLiteral("CharacterProfile"), errors);
    profile.rarity = object.value(QStringLiteral("rarity")).toInt();
    profile.elementOrAttribute = requiredString(object, QStringLiteral("elementOrAttribute"), QStringLiteral("CharacterProfile"), errors);
    profile.weaponOrClass = requiredString(object, QStringLiteral("weaponOrClass"), QStringLiteral("CharacterProfile"), errors);
    profile.factionOrRegion = object.value(QStringLiteral("factionOrRegion")).toString();
    profile.roles = stringListFromJson(object.value(QStringLiteral("roles")));
    profile.tags = stringListFromJson(object.value(QStringLiteral("tags")));
    profile.releasePatch = object.value(QStringLiteral("releasePatch")).toString();
    profile.dataStatus = object.value(QStringLiteral("dataStatus")).toString();
    return profile;
}

EquipmentItem equipmentItemFromJson(const QJsonObject &object, QStringList *errors)
{
    EquipmentItem item;
    item.equipmentId = requiredString(object, QStringLiteral("equipmentId"), QStringLiteral("EquipmentItem"), errors);
    item.gameId = requiredString(object, QStringLiteral("gameId"), QStringLiteral("EquipmentItem"), errors);
    item.displayName = requiredString(object, QStringLiteral("displayName"), QStringLiteral("EquipmentItem"), errors);
    item.equipmentType = requiredString(object, QStringLiteral("equipmentType"), QStringLiteral("EquipmentItem"), errors);
    item.rarity = object.value(QStringLiteral("rarity")).toInt();
    item.compatibleTags = stringListFromJson(object.value(QStringLiteral("compatibleTags")));
    item.statTags = stringListFromJson(object.value(QStringLiteral("statTags")));
    item.premium = object.value(QStringLiteral("premium")).toBool(false)
        || item.compatibleTags.contains(QStringLiteral("premium"), Qt::CaseInsensitive)
        || item.statTags.contains(QStringLiteral("premium"), Qt::CaseInsensitive);
    return item;
}

GearSet gearSetFromJson(const QJsonObject &object, QStringList *errors)
{
    GearSet set;
    set.gearSetId = requiredString(object, QStringLiteral("gearSetId"), QStringLiteral("GearSet"), errors);
    set.gameId = requiredString(object, QStringLiteral("gameId"), QStringLiteral("GearSet"), errors);
    set.displayName = requiredString(object, QStringLiteral("displayName"), QStringLiteral("GearSet"), errors);
    set.setType = requiredString(object, QStringLiteral("setType"), QStringLiteral("GearSet"), errors);
    set.effects = stringListFromJson(object.value(QStringLiteral("effects")));
    set.compatibleTags = stringListFromJson(object.value(QStringLiteral("compatibleTags")));
    return set;
}

} // namespace CharacterLab
