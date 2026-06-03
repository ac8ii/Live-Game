#include "character_lab/game_profile.h"

namespace CharacterLab
{

namespace
{
QString requiredString(const QJsonObject &object, const QString &key, QStringList *errors)
{
    const QString value = object.value(key).toString();
    if (value.trimmed().isEmpty() && errors != nullptr)
    {
        errors->append(QStringLiteral("GameProfile missing %1").arg(key));
    }
    return value;
}
} // namespace

GameProfile gameProfileFromJson(const QJsonObject &object, QStringList *errors)
{
    GameProfile profile;
    profile.gameId = requiredString(object, QStringLiteral("gameId"), errors);
    profile.displayName = requiredString(object, QStringLiteral("displayName"), errors);
    profile.supported = object.value(QStringLiteral("supported")).toBool(false);
    profile.adapterType = requiredString(object, QStringLiteral("adapterType"), errors);
    profile.characterLabel = requiredString(object, QStringLiteral("characterLabel"), errors);
    profile.equipmentLabel = requiredString(object, QStringLiteral("equipmentLabel"), errors);
    profile.gearSetLabel = requiredString(object, QStringLiteral("gearSetLabel"), errors);
    profile.teamLabel = requiredString(object, QStringLiteral("teamLabel"), errors);
    profile.patchVersion = requiredString(object, QStringLiteral("patchVersion"), errors);
    return profile;
}

QJsonObject gameProfileToJson(const GameProfile &profile)
{
    return QJsonObject{
        {QStringLiteral("gameId"), profile.gameId},
        {QStringLiteral("displayName"), profile.displayName},
        {QStringLiteral("supported"), profile.supported},
        {QStringLiteral("adapterType"), profile.adapterType},
        {QStringLiteral("characterLabel"), profile.characterLabel},
        {QStringLiteral("equipmentLabel"), profile.equipmentLabel},
        {QStringLiteral("gearSetLabel"), profile.gearSetLabel},
        {QStringLiteral("teamLabel"), profile.teamLabel},
        {QStringLiteral("patchVersion"), profile.patchVersion},
    };
}

} // namespace CharacterLab
