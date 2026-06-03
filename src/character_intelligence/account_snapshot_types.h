#pragma once

#include "character_intelligence/character_intelligence_types.h"

#include <QHash>
#include <QJsonObject>
#include <QMetaType>
#include <QString>
#include <QStringList>
#include <QVector>

namespace CharacterIntelligence
{

struct CharacterStatBlock
{
    QString characterId;
    QString gameId;
    QString statSystemId;
    QHash<QString, double> numericStats;
    QHash<QString, QString> statExpressions;
    QHash<QString, QString> metadata;
    SourceMetadata source;
};

struct OwnedCharacter
{
    QString characterId;
    QString gameId;
    LocalizedText displayName;
    QStringList roleIds;
    QString levelBandId;
    QString investmentLevelId;
    bool selected = false;
    CharacterStatBlock stats;
    QHash<QString, QString> metadata;
    SourceMetadata source;
};

struct OwnedEquipment
{
    QString equipmentId;
    QString gameId;
    QString equipmentSystemId;
    QString slotId;
    QString itemId;
    LocalizedText displayName;
    QString levelBandId;
    QString refinementRankId;
    QString equippedCharacterId;
    QHash<QString, double> statValues;
    QHash<QString, QString> metadata;
    SourceMetadata source;
};

struct OwnedGearPiece
{
    QString gearPieceId;
    QString gameId;
    QString gearSystemId;
    QString slotId;
    QString setId;
    QString itemId;
    LocalizedText displayName;
    QString equippedCharacterId;
    QHash<QString, double> statValues;
    QHash<QString, QString> metadata;
    SourceMetadata source;
};

struct OwnedResource
{
    QString resourceId;
    QString gameId;
    LocalizedText displayName;
    double quantity = 0.0;
    QString quantityExpression;
    QHash<QString, QString> metadata;
    SourceMetadata source;
};

struct AccountTeam
{
    QString teamId;
    QString gameId;
    LocalizedText displayName;
    QStringList characterIds;
    QStringList roleIds;
    QStringList contentModeIds;
    QHash<QString, QString> metadata;
    SourceMetadata source;
};

struct AccountPreferenceProfile
{
    QStringList preferredRoleIds;
    QStringList preferredContentModeIds;
    QString investmentBudgetId;
    QString riskToleranceId;
    QStringList avoidUpgradeTargetIds;
    QHash<QString, QString> metadata;
};

struct AccountSnapshot
{
    QString accountSnapshotId;
    QString gameId;
    QString selectedCharacterId;
    QString accountRegionId;
    QString accountLevelBandId;
    QString patchVersion;
    QString contentVersion;
    QDateTime capturedAt;
    QVector<OwnedCharacter> ownedCharacters;
    QVector<OwnedEquipment> ownedEquipment;
    QVector<OwnedGearPiece> ownedGear;
    QVector<OwnedResource> ownedResources;
    QVector<CharacterStatBlock> statBlocks;
    QVector<AccountTeam> teams;
    AccountPreferenceProfile preferences;
    QHash<QString, QString> metadata;
    SourceMetadata source;
};

struct SnapshotValidationIssue
{
    QString issueId;
    QString severityId;
    QString fieldPath;
    LocalizedText message;
    bool blocking = false;
};

struct SnapshotValidationResult
{
    bool valid = false;
    QVector<SnapshotValidationIssue> errors;
    QVector<SnapshotValidationIssue> warnings;
    AccountSnapshot normalizedSnapshot;
};

struct SnapshotImportResult
{
    bool success = false;
    QString filePath;
    QString errorMessage;
    AccountSnapshot snapshot;
    SnapshotValidationResult validation;
    SourceMetadata source;
};

AccountSnapshotSummary summarizeAccountSnapshot(const AccountSnapshot &snapshot);

} // namespace CharacterIntelligence

Q_DECLARE_METATYPE(CharacterIntelligence::AccountSnapshot)
Q_DECLARE_METATYPE(CharacterIntelligence::SnapshotValidationIssue)
Q_DECLARE_METATYPE(CharacterIntelligence::SnapshotValidationResult)
Q_DECLARE_METATYPE(CharacterIntelligence::SnapshotImportResult)
Q_DECLARE_METATYPE(QVector<CharacterIntelligence::SnapshotValidationIssue>)
