#pragma once

#include <QHash>
#include <QString>
#include <QStringList>
#include <QVector>

namespace CharacterLab
{

struct GameProfile
{
    QString gameId;
    QString displayName;
    bool supported = false;
    QString adapterType;
    QString characterLabel;
    QString equipmentLabel;
    QString gearSetLabel;
    QString teamLabel;
    QString patchVersion;
};

struct CharacterProfile
{
    QString characterId;
    QString gameId;
    QString displayName;
    int rarity = 0;
    QString elementOrAttribute;
    QString weaponOrClass;
    QString factionOrRegion;
    QStringList roles;
    QStringList tags;
    QString releasePatch;
    QString dataStatus;
};

struct EquipmentItem
{
    QString equipmentId;
    QString gameId;
    QString displayName;
    QString equipmentType;
    int rarity = 0;
    QStringList compatibleTags;
    QStringList statTags;
    bool premium = false;
};

struct GearSet
{
    QString gearSetId;
    QString gameId;
    QString displayName;
    QString setType;
    QStringList effects;
    QStringList compatibleTags;
};

struct BuildProfile
{
    QString buildId;
    QString gameId;
    QString characterId;
    QString role;
    QString recommendationStatus;
    QString patchVersion;
    QString sourceType;
    QString lastUpdated;
    QStringList recommendedEquipmentIds;
    QStringList alternativeEquipmentIds;
    QStringList recommendedGearSetIds;
    QStringList mainStatPriority;
    QStringList subStatPriority;
    QStringList skillPriority;
    QStringList teamTemplateIds;
    QStringList explanationKeyPoints;
    QStringList warnings;
};

struct TeamTemplate
{
    QString teamTemplateId;
    QString gameId;
    QString displayName;
    QStringList characterIds;
    QStringList requiredRoles;
    QStringList synergyTags;
    QStringList contentModes;
    QStringList notes;
};

struct FarmingPlan
{
    QString characterId;
    QString gameId;
    QStringList prioritySteps;
    QStringList resourceWarnings;
    QStringList weeklyFocus;
    QStringList lowValueWarnings;
};

struct RecommendationContext
{
    QString desiredRole;
    QString contentMode;
    bool beginnerMode = false;
    bool freeToPlayMode = false;
    QStringList ownedCharacterIds;
    QStringList ownedEquipmentIds;
    QStringList ownedGearSetIds;
};

struct RecommendationResult
{
    bool success = false;
    QString errorCode;
    QString errorMessage;
    BuildProfile selectedBuild;
    double score = 0.0;
    double confidence = 0.0;
    QStringList reasons;
    QStringList warnings;
    QVector<BuildProfile> alternatives;
    QStringList selectedEquipmentIds;
    QStringList selectedGearSetIds;
    QStringList selectedTeamTemplateIds;
};

struct CatalogLoadResult
{
    bool success = false;
    QStringList errors;
    QStringList warnings;
};

} // namespace CharacterLab
