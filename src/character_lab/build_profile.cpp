#include "character_lab/build_profile.h"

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

BuildProfile buildProfileFromJson(const QJsonObject &object,
                                  const QString &fallbackSourceType,
                                  const QString &fallbackLastUpdated,
                                  QStringList *errors)
{
    BuildProfile build;
    build.buildId = requiredString(object, QStringLiteral("buildId"), QStringLiteral("BuildProfile"), errors);
    build.gameId = requiredString(object, QStringLiteral("gameId"), QStringLiteral("BuildProfile"), errors);
    build.characterId = requiredString(object, QStringLiteral("characterId"), QStringLiteral("BuildProfile"), errors);
    build.role = requiredString(object, QStringLiteral("role"), QStringLiteral("BuildProfile"), errors);
    build.recommendationStatus = requiredString(object, QStringLiteral("recommendationStatus"), QStringLiteral("BuildProfile"), errors);
    build.patchVersion = requiredString(object, QStringLiteral("patchVersion"), QStringLiteral("BuildProfile"), errors);
    build.sourceType = object.value(QStringLiteral("sourceType")).toString(fallbackSourceType);
    build.lastUpdated = object.value(QStringLiteral("lastUpdated")).toString(fallbackLastUpdated);
    build.recommendedEquipmentIds = stringListFromJson(object.value(QStringLiteral("recommendedEquipmentIds")));
    build.alternativeEquipmentIds = stringListFromJson(object.value(QStringLiteral("alternativeEquipmentIds")));
    build.recommendedGearSetIds = stringListFromJson(object.value(QStringLiteral("recommendedGearSetIds")));
    build.mainStatPriority = stringListFromJson(object.value(QStringLiteral("mainStatPriority")));
    build.subStatPriority = stringListFromJson(object.value(QStringLiteral("subStatPriority")));
    build.skillPriority = stringListFromJson(object.value(QStringLiteral("skillPriority")));
    build.teamTemplateIds = stringListFromJson(object.value(QStringLiteral("teamTemplateIds")));
    build.explanationKeyPoints = stringListFromJson(object.value(QStringLiteral("explanationKeyPoints")));
    build.warnings = stringListFromJson(object.value(QStringLiteral("warnings")));
    if (build.sourceType.isEmpty() && errors != nullptr)
    {
        errors->append(QStringLiteral("BuildProfile %1 missing sourceType").arg(build.buildId));
    }
    if (build.lastUpdated.isEmpty() && errors != nullptr)
    {
        errors->append(QStringLiteral("BuildProfile %1 missing lastUpdated").arg(build.buildId));
    }
    return build;
}

TeamTemplate teamTemplateFromJson(const QJsonObject &object, QStringList *errors)
{
    TeamTemplate team;
    team.teamTemplateId = requiredString(object, QStringLiteral("teamTemplateId"), QStringLiteral("TeamTemplate"), errors);
    team.gameId = requiredString(object, QStringLiteral("gameId"), QStringLiteral("TeamTemplate"), errors);
    team.displayName = requiredString(object, QStringLiteral("displayName"), QStringLiteral("TeamTemplate"), errors);
    team.characterIds = stringListFromJson(object.value(QStringLiteral("characterIds")));
    team.requiredRoles = stringListFromJson(object.value(QStringLiteral("requiredRoles")));
    team.synergyTags = stringListFromJson(object.value(QStringLiteral("synergyTags")));
    team.contentModes = stringListFromJson(object.value(QStringLiteral("contentModes")));
    team.notes = stringListFromJson(object.value(QStringLiteral("notes")));
    return team;
}

FarmingPlan farmingPlanFromBuild(const BuildProfile &build)
{
    FarmingPlan plan;
    plan.characterId = build.characterId;
    plan.gameId = build.gameId;
    plan.prioritySteps = QStringList{
        QStringLiteral("Raise the character level and core ascension first."),
        QStringLiteral("Upgrade the highest-impact skill priority: %1.").arg(build.skillPriority.value(0, QStringLiteral("core skill"))),
        QStringLiteral("Farm the recommended gear set after basic character upgrades are stable."),
    };
    plan.resourceWarnings = build.warnings;
    plan.weeklyFocus = QStringList{
        QStringLiteral("Spend limited weekly resources only after confirming this build status: %1.").arg(build.recommendationStatus),
    };
    plan.lowValueWarnings = QStringList{
        QStringLiteral("Avoid over-farming perfect sub-stats before equipment and main stats are usable."),
    };
    return plan;
}

} // namespace CharacterLab
