#pragma once

#include "character_intelligence/account_snapshot_types.h"

#include <optional>

namespace CharacterIntelligence
{

struct BuildEvaluationInput
{
    CharacterBuildProfile profile;
    BuildVariant selectedVariant;
    std::optional<AccountSnapshotSummary> accountSnapshot;
    std::optional<AccountSnapshot> accountSnapshotDetail;
    CharacterIntelligenceProviderStatus providerStatus;
    QString preferredLocale = QStringLiteral("en");
};

class BuildEvaluationEngine final
{
public:
    BuildEvaluationResult evaluate(const BuildEvaluationInput &input) const;
};

} // namespace CharacterIntelligence
