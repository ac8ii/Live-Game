#include "character_lab/farming_planner.h"

#include "character_lab/build_profile.h"

namespace CharacterLab
{

FarmingPlan FarmingPlanner::planForBuild(const BuildProfile &build) const
{
    return farmingPlanFromBuild(build);
}

} // namespace CharacterLab
