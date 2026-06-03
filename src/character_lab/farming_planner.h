#pragma once

#include "character_lab/character_lab_types.h"

namespace CharacterLab
{

class FarmingPlanner
{
public:
    FarmingPlan planForBuild(const BuildProfile &build) const;
};

} // namespace CharacterLab
