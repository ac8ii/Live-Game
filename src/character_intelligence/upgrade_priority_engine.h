#pragma once

#include "character_intelligence/account_snapshot_types.h"

#include <optional>

namespace CharacterIntelligence
{

struct UpgradePriorityInput
{
    CharacterBuildProfile profile;
    BuildVariant selectedVariant;
    BuildEvaluationResult evaluation;
    std::optional<AccountSnapshotSummary> accountSnapshot;
    std::optional<AccountSnapshot> accountSnapshotDetail;
    CharacterIntelligenceProviderStatus providerStatus;
    QString preferredLocale = QStringLiteral("en");
};

class UpgradePriorityEngine final
{
public:
    UpgradePriorityPlan buildPlan(const UpgradePriorityInput &input) const;
};

} // namespace CharacterIntelligence
