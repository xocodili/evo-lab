#pragma once

#include "engine/core/random/Random.hpp"

#include "sim/Energon.hpp"
#include "sim/Organism.hpp"

#include <cstdint>
#include <vector>

namespace evolab {

// Optional overrides for dock pass (production uses defaults; tests may set dockRateOverride).
struct HgtDockPassOptions {
  // When in [0, 1], replaces kAxonDockRate for this pass only.
  float dockRateOverride = -1.0f;
};

// A graft that takes a donor's last live functional cell kills the donor by the ordinary
// organism-death rule (stem::settleOrganismDeath): what it still holds is released to `field`.
void tickHgtDockPass(std::vector<Organism>& population, EnergonField& field, float cellSize,
                     const engine::core::random::WorldRandom& random,
                     const HgtDockPassOptions& options = {});

int countDanglingAxons(const Organism& organism);
int countForeignInsertions(const Organism& recipient, std::size_t baselineAxonCount);

}  // namespace evolab
