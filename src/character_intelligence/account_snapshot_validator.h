#pragma once

#include "character_intelligence/account_snapshot_types.h"

namespace CharacterIntelligence
{

class AccountSnapshotValidator final
{
public:
    SnapshotValidationResult validate(const AccountSnapshot &snapshot,
                                      const QStringList &knownCharacterIds = {}) const;
};

} // namespace CharacterIntelligence
