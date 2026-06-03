#pragma once

#include "character_intelligence/account_snapshot_validator.h"

namespace CharacterIntelligence
{

class ManualAccountImporter final
{
public:
    SnapshotImportResult importFromFile(const QString &filePath,
                                        const QStringList &knownCharacterIds = {}) const;
    SnapshotImportResult importFromJsonBytes(const QByteArray &jsonBytes,
                                             const QString &sourceLabel,
                                             const QStringList &knownCharacterIds = {}) const;
};

} // namespace CharacterIntelligence
