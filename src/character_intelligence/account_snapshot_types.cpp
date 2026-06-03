#include "character_intelligence/account_snapshot_types.h"

namespace CharacterIntelligence
{

AccountSnapshotSummary summarizeAccountSnapshot(const AccountSnapshot &snapshot)
{
    AccountSnapshotSummary summary;
    summary.accountSnapshotId = snapshot.accountSnapshotId;
    summary.gameId = snapshot.gameId;
    summary.accountRegionId = snapshot.accountRegionId;
    summary.accountLevelBandId = snapshot.accountLevelBandId;
    summary.capturedAt = snapshot.capturedAt;
    summary.mockPreview = snapshot.source.mockData;
    summary.source = snapshot.source;

    for (const OwnedCharacter &character : snapshot.ownedCharacters)
    {
        if (!character.characterId.trimmed().isEmpty())
        {
            summary.ownedCharacterIds.append(character.characterId.trimmed());
        }
    }
    for (const OwnedEquipment &equipment : snapshot.ownedEquipment)
    {
        if (!equipment.itemId.trimmed().isEmpty())
        {
            summary.ownedEquipmentIds.append(equipment.itemId.trimmed());
        }
        if (!equipment.equipmentId.trimmed().isEmpty())
        {
            summary.ownedEquipmentIds.append(equipment.equipmentId.trimmed());
        }
    }
    for (const OwnedGearPiece &gear : snapshot.ownedGear)
    {
        if (!gear.itemId.trimmed().isEmpty())
        {
            summary.ownedEquipmentIds.append(gear.itemId.trimmed());
        }
        if (!gear.gearPieceId.trimmed().isEmpty())
        {
            summary.ownedEquipmentIds.append(gear.gearPieceId.trimmed());
        }
    }

    summary.ownedCharacterIds.removeDuplicates();
    summary.ownedEquipmentIds.removeDuplicates();
    summary.accountTraits.insert(QStringLiteral("selectedCharacterId"), snapshot.selectedCharacterId);
    summary.accountTraits.insert(QStringLiteral("contentVersion"), snapshot.contentVersion);
    summary.accountTraits.insert(QStringLiteral("patchVersion"), snapshot.patchVersion);
    summary.accountTraits.insert(QStringLiteral("snapshotSourceType"), snapshot.source.sourceType);
    return summary;
}

} // namespace CharacterIntelligence
