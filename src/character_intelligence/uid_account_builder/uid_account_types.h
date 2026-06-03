#pragma once

#include <QDateTime>
#include <QHash>
#include <QMetaType>
#include <QString>
#include <QStringList>
#include <QVariantMap>
#include <QVector>

#include <optional>

namespace CharacterIntelligence
{

enum class AccountVisibilityState
{
    Unknown,
    Public,
    Partial,
    Private,
    NotFound,
    UnsupportedGame,
    ResolverUnavailable,
    RateLimited,
    Error
};

enum class AccountCoverageState
{
    Unknown,
    PublicShowcase,
    Partial,
    Complete,
    DevFixture
};

enum class RetainedGameContextState
{
    NoGameDetected,
    GameForeground,
    GameRunningInBackground,
    GameLostPendingGrace,
    GameClosed,
    UnsupportedGame
};

struct RetainedGameContext
{
    QString gameId;
    QString gameDisplayName;
    quint32 processId = 0;
    QString executableName;
    QString windowTitle;
    quintptr windowHandle = 0;
    QDateTime firstDetectedAt;
    QDateTime lastSeenAt;
    QDateTime lastValidatedAt;
    double confidence = 0.0;
    RetainedGameContextState state = RetainedGameContextState::NoGameDetected;

    bool hasGame() const;
};

struct DetectedGameContext
{
    QString gameId;
    QString gameName;
    quint32 processId = 0;
    QString executableName;
    QString windowTitle;
    quintptr windowHandle = 0;
    RetainedGameContextState retainedState = RetainedGameContextState::NoGameDetected;
    bool detected = false;
    bool supported = false;
    double confidence = 0.0;
    QString sourceSummary;

    bool usableForUid() const;
};

struct GameAccountUid
{
    QString gameId;
    QString uid;
    QString regionOrServer;
};

struct ResolverSourceMetadata
{
    QString sourceId;
    QString sourceVersion;
    QString schemaVersion;
    QString resolvedAtIso;
    QString expiresAtIso;
    int ttlSeconds = 0;
    bool cacheHit = false;
    bool completeAccountCoverage = false;
    AccountCoverageState coverageState = AccountCoverageState::Unknown;
    double confidence = 0.0;
    QStringList warnings;
    QVariantMap metadata;
};

struct ResolvedStatBlock
{
    QHash<QString, double> values;
    QHash<QString, QString> labels;
    QVariantMap metadata;
};

struct ResolvedEquipmentItem
{
    QString equipmentType = QStringLiteral("unknown");
    QString slot;
    QString name;
    std::optional<int> level;
    std::optional<int> rarity;
    QString mainStat;
    ResolvedStatBlock subStats;
    QVariantMap metadata;
};

struct ResolvedTeamInfo
{
    QString teamId;
    QStringList teammateCharacterIds;
    QStringList teammateDisplayNames;
    QStringList roleTags;
    double synergyScore = -1.0;
    QVariantMap metadata;
};

struct ResolvedCharacterBuild
{
    ResolvedStatBlock stats;
    QVector<ResolvedEquipmentItem> equipment;
    QString buildName;
    QStringList buildTags;
    QVariantMap metadata;
};

struct ResolvedAccountCharacter
{
    QString characterId;
    QString displayName;
    QString localizedDisplayName;
    std::optional<int> level;
    std::optional<int> rarity;
    QStringList roleTags;
    QStringList elementOrTypeTags;
    ResolvedStatBlock stats;
    QVector<ResolvedEquipmentItem> equipment;
    std::optional<ResolvedTeamInfo> teamInfo;
    QVariantMap buildMetadata;
    double confidence = 0.0;
    QStringList warnings;
};

struct ResolvedGameAccount
{
    QString accountId;
    QString gameId;
    QString uid;
    QString displayName;
    std::optional<int> accountLevel;
    QString regionOrServer;
    AccountVisibilityState visibilityState = AccountVisibilityState::Unknown;
    AccountCoverageState coverageState = AccountCoverageState::Unknown;
    QVector<ResolvedAccountCharacter> availableCharacters;
    ResolverSourceMetadata source;
    double confidence = 0.0;
    QStringList warnings;
};

struct AccountResolveRequest
{
    DetectedGameContext context;
    GameAccountUid accountUid;
    QString preferredLocale = QStringLiteral("ar");
};

struct AccountResolveResult
{
    bool success = false;
    AccountVisibilityState visibilityState = AccountVisibilityState::Unknown;
    ResolvedGameAccount account;
    QString userMessageAr;
    QString diagnosticMessage;
};

struct AccountCharacterScore
{
    double overallScore = -1.0;
    double statBalanceScore = -1.0;
    double equipmentQualityScore = -1.0;
    double investmentEfficiencyScore = -1.0;
    double teamFitScore = -1.0;
};

struct UpgradeRecommendation
{
    int rank = 0;
    QString titleAr;
    QString reasonAr;
    QString targetId;
};

struct BuildRecommendation
{
    QString titleAr;
    QString summaryAr;
    QStringList recommendedStatsAr;
    QStringList statPrioritiesAr;
    QVector<UpgradeRecommendation> upgradePriorities;
};

struct TeamFitRecommendation
{
    bool available = false;
    double score = -1.0;
    QString summaryAr;
    QStringList roleNotesAr;
};

struct CharacterBuildEvaluation
{
    bool success = false;
    QString accountId;
    QString characterId;
    QString characterDisplayName;
    AccountCharacterScore score;
    QString readinessAr;
    QString mainIssueAr;
    QString bestNextActionAr;
    BuildRecommendation recommendedBuild;
    TeamFitRecommendation teamFit;
    QStringList currentStatsAr;
    QStringList currentEquipmentAr;
    QStringList warningsAr;
    double confidence = 0.0;
};

QString accountVisibilityStateId(AccountVisibilityState state);
QString accountCoverageStateId(AccountCoverageState state);
QString retainedGameContextStateId(RetainedGameContextState state);
QString accountVisibilityMessageAr(AccountVisibilityState state);
QString normalizeUid(QString uid);
bool isValidUidFormat(const QString &uid);
QString displayNameForCharacter(const ResolvedAccountCharacter &character);

} // namespace CharacterIntelligence

Q_DECLARE_METATYPE(CharacterIntelligence::AccountVisibilityState)
Q_DECLARE_METATYPE(CharacterIntelligence::AccountCoverageState)
Q_DECLARE_METATYPE(CharacterIntelligence::RetainedGameContextState)
Q_DECLARE_METATYPE(CharacterIntelligence::RetainedGameContext)
Q_DECLARE_METATYPE(CharacterIntelligence::DetectedGameContext)
Q_DECLARE_METATYPE(CharacterIntelligence::GameAccountUid)
Q_DECLARE_METATYPE(CharacterIntelligence::AccountResolveRequest)
Q_DECLARE_METATYPE(CharacterIntelligence::AccountResolveResult)
Q_DECLARE_METATYPE(CharacterIntelligence::ResolvedGameAccount)
Q_DECLARE_METATYPE(CharacterIntelligence::ResolvedAccountCharacter)
Q_DECLARE_METATYPE(CharacterIntelligence::CharacterBuildEvaluation)
