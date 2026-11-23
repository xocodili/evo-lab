#pragma once

#include "engine/core/kinematics/ArticulatedDynamics.hpp"
#include "engine/core/kinematics/KinematicSkeleton.hpp"
#include "sim/Organism.hpp"

#include <vector>

namespace evolab {

std::vector<engine::core::kinematics::MuscleCommand> buildMuscleCommands(
    const Organism& organism, const engine::core::kinematics::KinematicSkeleton& skeleton);

void applyCampJointFlexLimits(engine::core::kinematics::KinematicSkeleton& skeleton);

float campAxonBundleTension(const Organism& organism, std::uint32_t parentId,
                            std::uint32_t childId);

void queueCampStrokeImpulse(Organism& organism, std::uint32_t effectorNodeId, float mechanicalThrust,
                            float intentHeading, float carveScale = 1.0f);

}  // namespace evolab
