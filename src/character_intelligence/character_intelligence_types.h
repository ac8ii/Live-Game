#pragma once

#include <QDateTime>
#include <QHash>
#include <QMetaType>
#include <QString>
#include <QStringList>
#include <QVector>

namespace CharacterIntelligence
{

enum class CharacterIntelligenceProviderMode
{
    Mock,
    DevelopmentRegistry,
    Cloud
};

struct LocalizedText
{
    QString defaultLocale = QStringLiteral("en");
    QHash<QString, QString> values;

    QString display(const QString &preferredLocale = QString()) const;
};

struct SourceMetadata
{
    QString sourceType;
    QString sourceId;
    QString sourceVersion;
    QString schemaVersion;
    QString patchVersion;
    QString syncRevision;
    QString generatedAtIso;
    double confidence = 0.0;
    bool mockData = false;
};

struct CharacterIntelligenceProviderStatus
{
    CharacterIntelligenceProviderMode mode = CharacterIntelligenceProviderMode::Mock;
    QString modeId;
    LocalizedText displayName;
    bool configured = true;
    QString contentVersion;
    QString patchVersion;
    double confidence = 0.0;
    QString message;
    SourceMetadata source;
};

struct GameAdapterInfo
{
    QString adapterId;
    QString gameId;
    QString adapterVersion;
    LocalizedText displayName;
    QStringList supportedStatSystemIds;
    QStringList supportedEquipmentSystemIds;
    QStringList supportedRoleSystemIds;
    QStringList accountSnapshotCapabilityIds;
    SourceMetadata source;
};

struct GameProfile
{
    QString gameId;
    LocalizedText displayName;
    QString publisherId;
    QString currentPatchId;
    QStringList supportedLocaleIds;
    QStringList statSystemIds;
    QStringList equipmentSystemIds;
    QStringList roleSystemIds;
    GameAdapterInfo adapter;
    SourceMetadata source;
};

struct CharacterAssetProfile
{
    QString characterId;
    QString gameId;
    QString iconUrl;
    QString portraitUrl;
    QString fullBodyRenderUrl;
    QString splashArtUrl;
    QString elementIconUrl;
    QString roleIconUrl;
    QString rarityVisualId;
    QString themeColorPrimary;
    QString themeColorSecondary;
    QString backgroundStyleId;
    QString assetVersion;
    QString assetSource;
    double assetConfidence = 0.0;
    QString licenseState;
    QString fallbackDisplayMode;
    LocalizedText visualLabel;
    QHash<QString, QString> metadata;
    SourceMetadata source;
};

struct CharacterIdentity
{
    QString characterId;
    QString gameId;
    LocalizedText displayName;
    QStringList aliasIds;
    QStringList roleIds;
    QStringList tagIds;
    QHash<QString, QString> gameAttributes;
    QString releasePatchId;
    CharacterAssetProfile assetProfile;
    SourceMetadata source;
};

struct CharacterCombatProfile
{
    QString characterId;
    QString gameId;
    QString primaryRoleId;
    QStringList secondaryRoleIds;
    QStringList damageTypeIds;
    QStringList resourceTypeIds;
    QStringList contentModeIds;
    QStringList scalingStatIds;
    LocalizedText summary;
    SourceMetadata source;
};

struct EquipmentRecommendation
{
    QString equipmentSystemId;
    QString slotId;
    QString itemId;
    LocalizedText displayName;
    QString rankId;
    QString acquisitionTypeId;
    LocalizedText reason;
    bool accountOwned = false;
    SourceMetadata source;
};

struct StatRecommendation
{
    QString statSystemId;
    QString statId;
    LocalizedText displayName;
    QString priorityId;
    QString targetExpression;
    LocalizedText reason;
    SourceMetadata source;
};

struct TeamRecommendation
{
    QString teamId;
    LocalizedText displayName;
    QStringList characterIds;
    QStringList roleIds;
    QStringList contentModeIds;
    QStringList synergyTagIds;
    LocalizedText strategySummary;
    SourceMetadata source;
};

struct UpgradePriority
{
    QString upgradeSystemId;
    QString upgradeId;
    LocalizedText displayName;
    QString priorityId;
    int order = 0;
    LocalizedText reason;
    SourceMetadata source;
};

struct BuildVariant
{
    QString variantId;
    QString gameId;
    QString characterId;
    QString buildSystemId;
    QString roleId;
    QString contentModeId;
    LocalizedText displayName;
    LocalizedText summary;
    QVector<EquipmentRecommendation> equipment;
    QVector<StatRecommendation> statPriorities;
    QVector<TeamRecommendation> teams;
    QVector<UpgradePriority> upgradePriorities;
    QStringList warningIds;
    double confidence = 0.0;
    SourceMetadata source;
};

struct CharacterBuildProfile
{
    CharacterIdentity identity;
    CharacterCombatProfile combatProfile;
    QVector<BuildVariant> variants;
    SourceMetadata source;
};

struct AccountSnapshotSummary
{
    QString accountSnapshotId;
    QString gameId;
    QString accountRegionId;
    QString accountLevelBandId;
    QDateTime capturedAt;
    bool mockPreview = false;
    QStringList ownedCharacterIds;
    QStringList ownedEquipmentIds;
    QHash<QString, QString> accountTraits;
    SourceMetadata source;
};

struct EvaluationMetric
{
    QString metricId;
    QString categoryId;
    LocalizedText displayName;
    double score = 0.0;
    bool available = true;
    QString statusId;
    LocalizedText explanation;
    SourceMetadata source;
};

struct DetectedBuildIssue
{
    QString issueId;
    QString metricId;
    QString severityId;
    LocalizedText summary;
    LocalizedText recommendation;
    double confidence = 0.0;
    SourceMetadata source;
};

struct BuildStrength
{
    QString strengthId;
    QString metricId;
    LocalizedText summary;
    double confidence = 0.0;
    SourceMetadata source;
};

struct BuildWeakness
{
    QString weaknessId;
    QString metricId;
    LocalizedText summary;
    double confidence = 0.0;
    SourceMetadata source;
};

struct RecommendationImpact
{
    QString impactId;
    QString impactLevelId;
    double estimatedScoreDelta = 0.0;
    LocalizedText displayName;
    LocalizedText explanation;
    double confidence = 0.0;
    SourceMetadata source;
};

struct BuildEvaluationResult
{
    bool success = false;
    QString evaluationScopeId;
    bool accountPersonalized = false;
    double buildHealthScore = 0.0;
    double combatReadinessScore = 0.0;
    double statStabilityScore = 0.0;
    double resourceStabilityScore = -1.0;
    double teamCompatibilityScore = -1.0;
    double investmentEfficiencyScore = 0.0;
    QVector<EvaluationMetric> metrics;
    QVector<DetectedBuildIssue> detectedIssues;
    QVector<BuildStrength> strengths;
    QVector<BuildWeakness> weaknesses;
    double confidence = 0.0;
    QString dataVersionUsed;
    SourceMetadata source;
};

struct UpgradePriorityPlanItem
{
    int rank = 0;
    QString targetId;
    QString targetTypeId;
    LocalizedText displayName;
    LocalizedText reason;
    RecommendationImpact expectedImpact;
    QString costLevelId;
    QString urgencyId;
    LocalizedText accountDependency;
    bool accountPersonalized = false;
    double confidence = 0.0;
    SourceMetadata source;
};

struct UpgradePriorityPlan
{
    QString planId;
    QString analysisScopeId;
    bool accountPersonalized = false;
    QVector<UpgradePriorityPlanItem> items;
    double confidence = 0.0;
    QString dataVersionUsed;
    SourceMetadata source;
};

struct CharacterAnalysisRequest
{
    QString requestId;
    QString characterId;
    QString preferredLocale = QStringLiteral("en");
    QString desiredRoleId;
    QString contentModeId;
    bool hasAccountSnapshot = false;
    AccountSnapshotSummary accountSnapshot;
};

struct CharacterAnalysisResult
{
    QString requestId;
    bool success = false;
    QString errorCode;
    QString errorMessage;
    CharacterIdentity character;
    CharacterCombatProfile combatProfile;
    BuildVariant recommendedVariant;
    QString analysisScopeId;
    bool accountPersonalized = false;
    QString dataVersionUsed;
    BuildEvaluationResult evaluation;
    UpgradePriorityPlan upgradePlan;
    QString buildHealthTierId;
    double buildHealthScore = 0.0;
    double confidence = 0.0;
    QStringList personalizedActionIds;
    QStringList warnings;
    LocalizedText strategicExplanation;
    SourceMetadata source;
};

LocalizedText localized(const QString &english, const QString &arabic = QString());
SourceMetadata mockSource(const QString &patchVersion, const QString &sourceId = QString());
QString providerModeId(CharacterIntelligenceProviderMode mode);
LocalizedText providerModeDisplayName(CharacterIntelligenceProviderMode mode);

} // namespace CharacterIntelligence

Q_DECLARE_METATYPE(CharacterIntelligence::CharacterIntelligenceProviderMode)
Q_DECLARE_METATYPE(CharacterIntelligence::CharacterIntelligenceProviderStatus)
Q_DECLARE_METATYPE(CharacterIntelligence::GameProfile)
Q_DECLARE_METATYPE(CharacterIntelligence::CharacterAssetProfile)
Q_DECLARE_METATYPE(CharacterIntelligence::CharacterIdentity)
Q_DECLARE_METATYPE(CharacterIntelligence::CharacterBuildProfile)
Q_DECLARE_METATYPE(CharacterIntelligence::BuildVariant)
Q_DECLARE_METATYPE(CharacterIntelligence::EvaluationMetric)
Q_DECLARE_METATYPE(CharacterIntelligence::DetectedBuildIssue)
Q_DECLARE_METATYPE(CharacterIntelligence::BuildEvaluationResult)
Q_DECLARE_METATYPE(CharacterIntelligence::UpgradePriorityPlanItem)
Q_DECLARE_METATYPE(CharacterIntelligence::UpgradePriorityPlan)
Q_DECLARE_METATYPE(CharacterIntelligence::CharacterAnalysisRequest)
Q_DECLARE_METATYPE(CharacterIntelligence::CharacterAnalysisResult)
Q_DECLARE_METATYPE(QVector<CharacterIntelligence::GameProfile>)
Q_DECLARE_METATYPE(QVector<CharacterIntelligence::CharacterIdentity>)
Q_DECLARE_METATYPE(QVector<CharacterIntelligence::BuildVariant>)
