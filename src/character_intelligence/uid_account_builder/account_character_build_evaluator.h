#pragma once

#include "character_intelligence/uid_account_builder/uid_account_types.h"

namespace CharacterIntelligence
{

class AccountCharacterBuildEvaluator final
{
public:
    CharacterBuildEvaluation evaluate(const ResolvedGameAccount &account,
                                      const ResolvedAccountCharacter &character) const;
};

} // namespace CharacterIntelligence
