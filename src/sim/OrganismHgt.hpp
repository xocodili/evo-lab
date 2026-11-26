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

// Dock on contact (2026-11-26, axon bones): an open axon's bone ends at its open end (the dead
// cell while it is in the body, else its free tip). A dock or graft candidate is a live cell
// touching the bone's tip region: the last kAxonDockTipFraction of the segment the open end is on
// (openBoneEndSegment: the free tip's stick, or the tree edge reaching the dead cell), measured
// from its far end (contact = core distance within the two collider
// radii plus kContactTouchTolerance, after the tick's exclusion). Of the cells touching it, the
// one nearest the tip is the candidate. NEW CONSTANT awaiting Paul's approval: the brief's
// "last third". (It replaces the point-and-radius test, kAxonDockRadiusFactor, now unused.)
inline constexpr float kAxonDockTipFraction = 1.0f / 3.0f;

// What one dock pass did (telemetry).
struct HgtDockPassReport {
  int internalDocks = 0;
  int grafts = 0;
  int candidates = 0;  // open ends with a candidate this pass (before the dock rate)
};

// Each open end with a candidate docks at kAxonDockRate per tick: onto a cell of its own body
// (internal dock; never its own live cell), or onto another body's cell (a graft, queued and
// applied after the pass). A graft that takes a donor's last live functional cell kills the donor
// by the ordinary organism-death rule (stem::settleOrganismDeath): what it still holds is
// released to `field`.
HgtDockPassReport tickHgtDockPass(std::vector<Organism>& population, EnergonField& field,
                                  float cellSize, const engine::core::random::WorldRandom& random,
                                  const HgtDockPassOptions& options = {});

// Open axons with a live end (an axon with both cells dead is not counted).
int countDanglingAxons(const Organism& organism);
int countForeignInsertions(const Organism& recipient, std::size_t baselineAxonCount);

}  // namespace evolab
