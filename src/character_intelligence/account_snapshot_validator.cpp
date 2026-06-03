#include "character_intelligence/account_snapshot_validator.h"

namespace CharacterIntelligence
{

namespace
{

SnapshotValidationIssue makeIssue(const QString &issueId,
                                  const QString &severityId,
                                  const QString &fieldPath,
                                  const QString &message,
                                  const bool blocking)
{
    SnapshotValidationIssue issue;
    issue.issueId = issueId;
    issue.severityId = severityId;
    issue.fieldPath = fieldPath;
    issue.message = localized(message);
    issue.blocking = blocking;
    return issue;
}

bool hasIdentity(const OwnedCharacter &character)
{
    return !character.characterId.trimmed().isEmpty() || !character.displayName.display().trimmed().isEmpty();
}

bool containsCharacter(const QVector<OwnedCharacter> &characters, const QString &characterId)
{
    if (characterId.trimmed().isEmpty())
    {
        return false;
    }
    for (const OwnedCharacter &character : characters)
    {
        if (character.characterId == characterId)
        {
            return true;
        }
    }
    return false;
}

bool referencesKnownCharacter(const QString &characterId,
                              const QVector<OwnedCharacter> &ownedCharacters,
                              const QStringList &knownCharacterIds)
{
    if (characterId.trimmed().isEmpty())
    {
        return false;
    }
    if (characterId.startsWith(QStringLiteral("flex.")))
    {
        return true;
    }
    return containsCharacter(ownedCharacters, characterId) || knownCharacterIds.contains(characterId);
}

void normalizeSource(SourceMetadata &source, const SourceMetadata &fallback)
{
    if (source.sourceType.trimmed().isEmpty())
    {
        source.sourceType = fallback.sourceType;
    }
    if (source.sourceId.trimmed().isEmpty())
    {
        source.sourceId = fallback.sourceId;
    }
    if (source.sourceVersion.trimmed().isEmpty())
    {
        source.sourceVersion = fallback.sourceVersion;
    }
    if (source.schemaVersion.trimmed().isEmpty())
    {
        source.schemaVersion = fallback.schemaVersion;
    }
    if (source.patchVersion.trimmed().isEmpty())
    {
        source.patchVersion = fallback.patchVersion;
    }
    if (source.syncRevision.trimmed().isEmpty())
    {
        source.syncRevision = fallback.syncRevision;
    }
    if (source.confidence <= 0.0)
    {
        source.confidence = fallback.confidence;
    }
    source.mockData = source.mockData || fallback.mockData;
}

} // namespace

SnapshotValidationResult AccountSnapshotValidator::validate(const AccountSnapshot &snapshot,
                                                            const QStringList &knownCharacterIds) const
{
    SnapshotValidationResult result;
    result.normalizedSnapshot = snapshot;
    AccountSnapshot &normalized = result.normalizedSnapshot;

    if (normalized.gameId.trimmed().isEmpty())
    {
        result.errors.append(makeIssue(QStringLiteral("missing_game_id"),
                                       QStringLiteral("error"),
                                       QStringLiteral("gameId"),
                                       QStringLiteral("Account snapshot is missing gameId."),
                                       true));
    }

    if (normalized.source.sourceType.trimmed().isEmpty())
    {
        result.errors.append(makeIssue(QStringLiteral("missing_source_type"),
                                       QStringLiteral("error"),
                                       QStringLiteral("source.sourceType"),
                                       QStringLiteral("Account snapshot source metadata is missing sourceType."),
                                       true));
    }
    if (normalized.source.sourceVersion.trimmed().isEmpty())
    {
        result.errors.append(makeIssue(QStringLiteral("missing_source_version"),
                                       QStringLiteral("error"),
                                       QStringLiteral("source.sourceVersion"),
                                       QStringLiteral("Account snapshot source metadata is missing sourceVersion."),
                                       true));
    }
    if (normalized.source.schemaVersion.trimmed().isEmpty())
    {
        result.warnings.append(makeIssue(QStringLiteral("missing_schema_version"),
                                         QStringLiteral("warning"),
                                         QStringLiteral("source.schemaVersion"),
                                         QStringLiteral("Account snapshot source metadata is missing schemaVersion."),
                                         false));
    }
    if (normalized.source.confidence <= 0.0)
    {
        result.warnings.append(makeIssue(QStringLiteral("missing_source_confidence"),
                                         QStringLiteral("warning"),
                                         QStringLiteral("source.confidence"),
                                         QStringLiteral("Account snapshot source confidence is missing or zero."),
                                         false));
    }

    if (normalized.patchVersion.trimmed().isEmpty() && normalized.source.patchVersion.trimmed().isEmpty())
    {
        result.errors.append(makeIssue(QStringLiteral("missing_patch_version"),
                                       QStringLiteral("error"),
                                       QStringLiteral("patchVersion"),
                                       QStringLiteral("Account snapshot is missing patch/content patch version."),
                                       true));
    }
    if (normalized.contentVersion.trimmed().isEmpty())
    {
        result.errors.append(makeIssue(QStringLiteral("missing_content_version"),
                                       QStringLiteral("error"),
                                       QStringLiteral("contentVersion"),
                                       QStringLiteral("Account snapshot is missing contentVersion."),
                                       true));
    }

    if (normalized.patchVersion.trimmed().isEmpty())
    {
        normalized.patchVersion = normalized.source.patchVersion;
    }
    if (normalized.source.patchVersion.trimmed().isEmpty())
    {
        normalized.source.patchVersion = normalized.patchVersion;
    }

    if (normalized.selectedCharacterId.trimmed().isEmpty())
    {
        result.warnings.append(makeIssue(QStringLiteral("missing_selected_character"),
                                         QStringLiteral("warning"),
                                         QStringLiteral("selectedCharacterId"),
                                         QStringLiteral("No selectedCharacterId was provided; personalized analysis will require a selected character match."),
                                         false));
    }
    else if (!referencesKnownCharacter(normalized.selectedCharacterId, normalized.ownedCharacters, knownCharacterIds))
    {
        result.errors.append(makeIssue(QStringLiteral("selected_character_unresolved"),
                                       QStringLiteral("error"),
                                       QStringLiteral("selectedCharacterId"),
                                       QStringLiteral("selectedCharacterId cannot be resolved to an owned or known character."),
                                       true));
    }

    for (int i = 0; i < normalized.ownedCharacters.size(); ++i)
    {
        OwnedCharacter &character = normalized.ownedCharacters[i];
        if (character.gameId.trimmed().isEmpty())
        {
            character.gameId = normalized.gameId;
        }
        normalizeSource(character.source, normalized.source);
        normalizeSource(character.stats.source, character.source);
        if (character.stats.gameId.trimmed().isEmpty())
        {
            character.stats.gameId = normalized.gameId;
        }
        if (character.stats.characterId.trimmed().isEmpty())
        {
            character.stats.characterId = character.characterId;
        }
        if (!hasIdentity(character))
        {
            result.errors.append(makeIssue(QStringLiteral("owned_character_missing_identity"),
                                           QStringLiteral("error"),
                                           QStringLiteral("ownedCharacters[%1]").arg(i),
                                           QStringLiteral("Owned character is missing both characterId and displayName."),
                                           true));
        }
        if (!character.stats.statExpressions.isEmpty())
        {
            result.warnings.append(makeIssue(QStringLiteral("non_numeric_character_stat"),
                                             QStringLiteral("warning"),
                                             QStringLiteral("ownedCharacters[%1].stats").arg(i),
                                             QStringLiteral("Some character stat values were not numeric and were preserved as expressions."),
                                             false));
        }
    }

    for (int i = 0; i < normalized.statBlocks.size(); ++i)
    {
        CharacterStatBlock &stats = normalized.statBlocks[i];
        if (stats.gameId.trimmed().isEmpty())
        {
            stats.gameId = normalized.gameId;
        }
        normalizeSource(stats.source, normalized.source);
        if (stats.characterId.trimmed().isEmpty())
        {
            result.warnings.append(makeIssue(QStringLiteral("stat_block_missing_character"),
                                             QStringLiteral("warning"),
                                             QStringLiteral("statBlocks[%1].characterId").arg(i),
                                             QStringLiteral("Stat block has no characterId and will only be used as generic account data."),
                                             false));
        }
        if (stats.numericStats.isEmpty())
        {
            result.warnings.append(makeIssue(QStringLiteral("stat_block_without_numeric_values"),
                                             QStringLiteral("warning"),
                                             QStringLiteral("statBlocks[%1].numericStats").arg(i),
                                             QStringLiteral("Stat block contains no numeric stat values."),
                                             false));
        }
        if (!stats.statExpressions.isEmpty())
        {
            result.warnings.append(makeIssue(QStringLiteral("non_numeric_stat_block_value"),
                                             QStringLiteral("warning"),
                                             QStringLiteral("statBlocks[%1].statExpressions").arg(i),
                                             QStringLiteral("Some stat values were not numeric and were preserved as expressions."),
                                             false));
        }
    }

    for (int i = 0; i < normalized.ownedEquipment.size(); ++i)
    {
        OwnedEquipment &equipment = normalized.ownedEquipment[i];
        if (equipment.gameId.trimmed().isEmpty())
        {
            equipment.gameId = normalized.gameId;
        }
        normalizeSource(equipment.source, normalized.source);
        if (equipment.equipmentSystemId.trimmed().isEmpty() || equipment.slotId.trimmed().isEmpty())
        {
            result.errors.append(makeIssue(QStringLiteral("equipment_missing_structure"),
                                           QStringLiteral("error"),
                                           QStringLiteral("ownedEquipment[%1]").arg(i),
                                           QStringLiteral("Owned equipment is missing equipmentSystemId or slotId."),
                                           true));
        }
        if (equipment.itemId.trimmed().isEmpty() && equipment.equipmentId.trimmed().isEmpty())
        {
            result.errors.append(makeIssue(QStringLiteral("equipment_missing_identifier"),
                                           QStringLiteral("error"),
                                           QStringLiteral("ownedEquipment[%1]").arg(i),
                                           QStringLiteral("Owned equipment is missing itemId/equipmentId."),
                                           true));
        }
    }

    for (int i = 0; i < normalized.ownedGear.size(); ++i)
    {
        OwnedGearPiece &gear = normalized.ownedGear[i];
        if (gear.gameId.trimmed().isEmpty())
        {
            gear.gameId = normalized.gameId;
        }
        normalizeSource(gear.source, normalized.source);
        if (gear.gearSystemId.trimmed().isEmpty() || gear.slotId.trimmed().isEmpty())
        {
            result.errors.append(makeIssue(QStringLiteral("gear_missing_structure"),
                                           QStringLiteral("error"),
                                           QStringLiteral("ownedGear[%1]").arg(i),
                                           QStringLiteral("Owned gear piece is missing gearSystemId or slotId."),
                                           true));
        }
        if (gear.itemId.trimmed().isEmpty() && gear.gearPieceId.trimmed().isEmpty())
        {
            result.errors.append(makeIssue(QStringLiteral("gear_missing_identifier"),
                                           QStringLiteral("error"),
                                           QStringLiteral("ownedGear[%1]").arg(i),
                                           QStringLiteral("Owned gear piece is missing itemId/gearPieceId."),
                                           true));
        }
    }

    for (int i = 0; i < normalized.teams.size(); ++i)
    {
        AccountTeam &team = normalized.teams[i];
        if (team.gameId.trimmed().isEmpty())
        {
            team.gameId = normalized.gameId;
        }
        normalizeSource(team.source, normalized.source);
        if (team.characterIds.isEmpty())
        {
            result.warnings.append(makeIssue(QStringLiteral("team_without_members"),
                                             QStringLiteral("warning"),
                                             QStringLiteral("teams[%1].characterIds").arg(i),
                                             QStringLiteral("Account team contains no characterIds."),
                                             false));
        }
        for (const QString &characterId : team.characterIds)
        {
            if (!referencesKnownCharacter(characterId, normalized.ownedCharacters, knownCharacterIds))
            {
                result.warnings.append(makeIssue(QStringLiteral("team_member_unresolved"),
                                                 QStringLiteral("warning"),
                                                 QStringLiteral("teams[%1].characterIds").arg(i),
                                                 QStringLiteral("Account team references a character that is not owned or known: %1").arg(characterId),
                                                 false));
            }
        }
    }

    result.valid = result.errors.isEmpty();
    return result;
}

} // namespace CharacterIntelligence
