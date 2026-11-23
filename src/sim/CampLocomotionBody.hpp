#pragma once

#include "sim/Organism.hpp"

namespace evolab {

// Integrated body yaw for articulated campers; diagnostic heading fallback otherwise.
float campLocomotionBodyYaw(const Organism& organism);

// Seed both body state and diagnostic heading (spawn / test harness only).
void seedCampLocomotionBodyYaw(Organism& organism, float worldYaw);


// Run-and-tumble reorientation event on the integrated body.
void applyCampBodyTumble(Organism& organism, float signedTumbleTurn);

}  // namespace evolab
