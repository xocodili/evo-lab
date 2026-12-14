#pragma once

// Test-only fixture: prime one camper so it is metabolically able to reproduce.
// Lives in tests, not in sim: the feedbag harness is a food supply only and never touches
// organism state. Reproduction tests that need a quick birth prime the parent explicitly here.

#include "sim/CellConstants.hpp"
#include "sim/BarrenWorld.hpp"
#include "sim/CellPopulation.hpp"
#include "sim/WorldConstants.hpp"
#include "sim/NeuronFuel.hpp"
#include "sim/OrganismParthenogenesis.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace evolab_test {

// Fill the hub to the parthenogenesis requirement plus a margin, within the hub's cap.
inline void primeReproductiveHub(evolab::Organism& organism) {
  const std::size_t required = evolab::estimateParthenogenesisRequiredHubBytes();
  const std::size_t target =
      std::min<std::size_t>(evolab::hubStoreCapBytes(organism),
                            required + evolab::kStemCellReserveUnitBytes / 4u);
  evolab::assignComputerHubFuel(organism, target, 1);
}

// Prime a specific camper: hub to the reproduction requirement, backdated to reproductive age
// (needs advanceWorldForAgedParent before seeding).
inline void primeCamperForReproduction(evolab::Organism& parent, const evolab::BarrenWorld& world) {
  primeReproductiveHub(parent);
  if (world.tickCount() >= evolab::kParthenogenesisMinAgeTicks) {
    parent.createdAtTick = world.tickCount() - evolab::kParthenogenesisMinAgeTicks;
  }
}

// Distance from (x, z) to the nearest dry cell or world edge, sampled on 16 rays.
inline float clearanceFromDryLand(const evolab::BarrenWorld& world, float x, float z) {
  const int res = world.heightmap().resolution;
  const float half = static_cast<float>(res - 1) * evolab::kWorldCellSize * 0.5f;
  float minHit = 1.0e9f;
  for (int i = 0; i < 16; ++i) {
    const float angle = static_cast<float>(i) * 6.2831853f / 16.0f;
    for (float r = evolab::kWorldCellSize * 0.5f; r < 40.0f; r += evolab::kWorldCellSize * 0.5f) {
      const float px = x + std::sin(angle) * r;
      const float pz = z + std::cos(angle) * r;
      if (std::abs(px) > half || std::abs(pz) > half ||
          !world.isWetWorld(px, pz, evolab::kWorldCellSize)) {
        minHit = std::min(minHit, r);
        break;
      }
    }
  }
  return minHit;
}

// Prime the camper sitting in the deepest open water (so tides do not strand it before it is
// old enough to reproduce); returns its id (0 if none).
inline std::uint32_t primeFirstCamperForReproduction(evolab::CellPopulation& population,
                                                     const evolab::BarrenWorld& world) {
  std::uint32_t bestId = 0;
  float bestClear = -1.0f;
  for (const evolab::Organism& candidate : population.organisms()) {
    if (!candidate.alive || !candidate.isCamper()) {
      continue;
    }
    const float clear = clearanceFromDryLand(world, candidate.rootWorldX(), candidate.rootWorldZ());
    if (clear > bestClear) {
      bestClear = clear;
      bestId = candidate.id;
    }
  }
  if (bestId != 0) {
    primeCamperForReproduction(*population.findById(bestId), world);
  }
  return bestId;
}

// Advance the world clock (world only, no organisms yet) so a primed parent can be backdated to
// reproductive age. Call before seeding.
inline void advanceWorldForAgedParent(evolab::BarrenWorld& world) {
  while (world.tickCount() < evolab::kParthenogenesisMinAgeTicks) {
    world.tick();
  }
}

// Ticks to allow for the primed, aged parent to give birth once the population starts ticking.
inline constexpr int kTicksToFirstEligibleBirth = 30;

}  // namespace evolab_test
