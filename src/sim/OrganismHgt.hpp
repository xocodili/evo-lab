#pragma once

#include "engine/core/random/Random.hpp"

#include "sim/CellConstants.hpp"
#include "sim/Energon.hpp"
#include "sim/Organism.hpp"

#include <cstdint>
#include <vector>

namespace evolab {

// Optional overrides for dock pass (production uses defaults; tests may set them).
struct HgtDockPassOptions {
  // When in [0, 1], replaces the per-tick rate for this pass only: axonDockRate for a graft and
  // the world's entropy rate for a re-dock (both the world's rate, D138).
  float dockRateOverride = -1.0f;
  // When in [0, 1], replaces the autapse fraction of re-docks (the world's entropy rate) for this
  // pass only.
  float autapseRateOverride = -1.0f;
};

// Dock on contact (2026-11-26, axon bones): an open axon's bone ends at its open end (the dead
// cell while it is in the body, else its free tip). A dock or graft candidate is a live cell
// touching the bone's tip region: the last kAxonDockTipFraction of the segment the open end is on
// (openBoneEndSegment: the free tip's stick, or the tree edge reaching the dead cell), measured
// from its far end (contact = core distance within the two collider
// radii plus kContactTouchTolerance, after the tick's exclusion). Of the cells touching it, the
// one nearest the tip is the candidate. kAxonDockTipFraction (1/3) lives in CellConstants.hpp
// (approved by Paul 2026-11-27). It replaced the point-and-radius test (kAxonDockRadiusFactor,
// now unused).

// What one dock pass did (telemetry).
struct HgtDockPassReport {
  int internalDocks = 0;       // re-docks done (D76), autapses included
  int autapses = 0;            // of internalDocks: onto the axon's own live cell
  int redockEvents = 0;        // re-dock draws that fired (before the socket rule)
  int redockNoRoom = 0;        // of redockEvents: no free junction with room, nothing happened
  int internalCandidates = 0;  // open ends whose candidate is a cell of their own body
  int grafts = 0;
  int candidates = 0;  // open ends with a candidate this pass (before the dock rate)
};

// Each open end with a candidate draws once per tick on its own stream. Its candidate is the
// touching live cell nearest its tip, of another body or of its own (never its own live cell):
//   - another body's cell: a graft at axonDockRate (the world's entropy rate), queued and
//     applied after the pass. A graft that takes a donor's last live functional cell kills the
//     donor by the ordinary organism-death rule (stem::settleOrganismDeath): what it still holds
//     is released to `field`.
//   - a cell of its own body: a re-dock (D76, settled by Paul 2026-11-27) at the world's
//     entropy rate. Of those, a further entropy rate (a second draw on the same stream, made
//     only when the first fires) dock onto the axon's own live cell instead: an autapse. Either
//     way the open end goes only into a free junction socket of that cell (type Junction, no
//     axon end in it), the one nearest the direction from the cell to the tip (ties by the
//     organism's handedness, D67).
//     A re-dock onto another cell also needs room for its new bone: the bone from the live cell
//     to that cell may overlap nothing of the body it would respond to (the bone half of the
//     growth-room rule, GrowthPlacement.hpp; no cell is placed). With no such socket nothing
//     happens and nothing is paid. The new bond's bone is seated where its cells are now
//     (seatAxonBone: the rest length is their current distance, the direction measured; a twin
//     takes its pair's bone; passive). The ARRIVING cell, the open axon's live end (the cell
//     that brings the axon), pays the bone price on that seated length (D55;
//     stem::lengthBuildCost, D143; whole bytes by stochastic rounding) up front at contact (D145,
//     2026-11-30; amended by Paul 2026-12-06: until then the cell docked onto paid): what its
//     store holds goes into the bone, held by the axon as structural mass; the rest is its debt
//     (no affordability gate). A graft's arriving cell (the grafted cell, which held the stub)
//     pays the same way, from the store it arrives with, before the move's entropy. A dock needs
//     a live arriving cell: an open axon with no live end is no candidate, and a graft whose
//     donor cell is dead does not happen. An autapse joins no pair, so it adds no bone to the body
//     (the bone graph skips self-loops) and keeps its bone genes.
// `entropyRate`: the world's (D138); every rate above is it (graft: axonDockRate of it).
HgtDockPassReport tickHgtDockPass(std::vector<Organism>& population, EnergonField& field,
                                  float cellSize, float entropyRate,
                                  const engine::core::random::WorldRandom& random,
                                  const HgtDockPassOptions& options = {});

// Open axons with a live end (an axon with both cells dead is not counted).
int countDanglingAxons(const Organism& organism);
int countForeignInsertions(const Organism& recipient, std::size_t baselineAxonCount);

}  // namespace evolab
