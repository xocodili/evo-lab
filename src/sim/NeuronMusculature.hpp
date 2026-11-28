#pragma once

// The actuator's stroke impulse. The joint-bending muscle that lived here (signal traffic ->
// joint yaw target, +/-0.38 rad flex limits, gain 0.34, stiffness 0.82; D48/D52) retired on
// 2026-11-28 (D60, D77): bones now contract by the energy flowing through their fibres
// (sim/Contraction.hpp), and bending emerges from antagonist bundles.

#include "sim/Organism.hpp"

#include <cstdint>

namespace evolab {

void queueCampStrokeImpulse(Organism& organism, std::uint32_t effectorNodeId, float mechanicalThrust,
                            float intentHeading, float carveScale = 1.0f);

}  // namespace evolab
