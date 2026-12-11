#pragma once

// Staged death in test fixtures (D236, Paul 2026-12-11).
//
// Since D236 a killed cell dies in stages: it is dead for every check at once, keeps its store and
// pushes it out over ticks by its frozen drives, and is deleted on the tick its push moves nothing.
// A fixture that only needs a cell gone uses endDeathNow: the cell's staged death ends as a dying
// cell whose push moved nothing ends (CellDeathStage::Dead), so the deletion pass removes it, what
// it still holds going into the water and its own axons with it.

#include "sim/Energon.hpp"
#include "sim/Organism.hpp"
#include "sim/StemPhysics.hpp"

#include <cstdint>
#include <vector>

namespace evolab::testsupport {

// End every dying cell's staged death now (as if its first push moved nothing).
inline void endDeathNow(Organism& organism) {
  for (SkeletonNode& node : organism.nodes) {
    if (node.deathStage == CellDeathStage::Dying) {
      node.deathStage = CellDeathStage::Dead;
    }
  }
}

// Kill the cells (stem::killCells, one simultaneous death) and end their staged death now.
inline void killAndEndDeath(Organism& organism, const std::vector<std::uint32_t>& ids,
                            EnergonField& field, float entropyRate, Rng& rng) {
  stem::killCells(organism, ids, field, entropyRate, rng);
  endDeathNow(organism);
}

}  // namespace evolab::testsupport
