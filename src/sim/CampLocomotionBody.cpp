#include "sim/CampLocomotionBody.hpp"

#include "engine/core/kinematics/Math.hpp"

#include "sim/CampTopology.hpp"
#include "sim/CellConstants.hpp"

#include <algorithm>
#include <cmath>

namespace evolab {

namespace {

using engine::core::kinematics::normalizeAngle;

}  // namespace

float campLocomotionBodyYaw(const Organism& organism) {
  if (organism.usesArticulatedLocomotion() || organism.kinematicsBirthApplied_) {
    return organism.bodyDynamics.rootWorldYaw;
  }
  return organism.heading;
}

void seedCampLocomotionBodyYaw(Organism& organism, float worldYaw) {
  organism.bodyDynamics.rootWorldYaw = worldYaw;
  organism.heading = worldYaw;
}

void applyCampBodyTumble(Organism& organism, float signedTumbleTurn) {
  if (!organism.usesArticulatedLocomotion()) {
    organism.heading = normalizeAngle(organism.heading + signedTumbleTurn);
    return;
  }
  organism.bodyDynamics.rootYawRate =
      normalizeAngle(organism.bodyDynamics.rootYawRate + signedTumbleTurn);
}

}  // namespace evolab
