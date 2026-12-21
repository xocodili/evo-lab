#pragma once

#include "engine/core/random/Random.hpp"

#include "sim/CellConstants.hpp"
#include "sim/Energon.hpp"
#include "sim/Organism.hpp"
#include "sim/OrganismParthenogenesis.hpp"

#include <cstdint>
#include <vector>

namespace evolab {

class BarrenWorld;

// Optional overrides for dock pass (production uses defaults; tests may set them).
struct HgtDockPassOptions {
  // When in [0, 1], replaces the per-tick rate for this pass only: axonDockRate for a fusion and
  // the world's entropy rate for a re-dock (both the world's rate, D138).
  float dockRateOverride = -1.0f;
  // When in [0, 1], replaces the autapse fraction of re-docks (the world's entropy rate) for this
  // pass only.
  float autapseRateOverride = -1.0f;
};

// Dock on contact (2026-11-26, axon bones): an open axon's bone ends at its open end (the dead
// cell while it is in the body, else its free tip). A dock or fusion candidate is a live cell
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
  int candidates = 0;  // open ends with a candidate this pass (before the dock rate)
  // Fusion (HGT, D259, Paul 2026-12-19): draws on another body's cell that fired, and what came
  // of them. Each fired draw is exactly one of: a fusion, no free junction on the touched cell,
  // no room for the bond's bone, the joined body past the cell ceiling, or no longer two bodies
  // (an earlier fusion this pass already joined them) or no longer a loose end (stale).
  int fusionEvents = 0;
  int fusions = 0;
  int fusionNoSocket = 0;
  int fusionNoRoom = 0;
  int fusionCeiling = 0;
  int fusionStale = 0;
  // The books of the bodies the fusions ended (D129): both of each pair's, as a split's.
  EndedOrganismBooks endedBooks;
  // Energy moved by the fusions that is not accounted for (must be zero).
  std::int64_t energyDrift = 0;
};

// Each open end with a candidate draws once per tick on its own stream. Its candidate is the
// touching live cell nearest its tip, of another body or of its own (never its own live cell):
//   - another body's cell: a fusion (HGT is fusion, D259, Paul 2026-12-19; it replaced the
//     one-cell graft of D22 and D24) at axonDockRate (the world's entropy rate). Fired draws are
//     queued and applied after the pass, in (organism id, axon id) order, so chains in one tick
//     (A + B, then C + D, or (A + B) + E) resolve the same way every run. The open end goes into
//     the free junction socket of the touched cell nearest the direction from the cell to the tip
//     (the re-dock's socket rule, D76, D101); with none nothing happens and nothing is paid. Its
//     bond's bone is built at contact (D145): seated where the two cells are (D205: rest length
//     the distance it spans), the re-dock's room rule for a new bone, priced by
//     stem::lengthBuildCost on that length and paid by the ARRIVING cell (the loose axon's live
//     end; D145 as amended by Paul 2026-12-06, as a re-dock), what its store cannot pay becoming
//     its debt. The two bodies become one, C: no cell moves between
//     bodies; every cell, axon, bone, bud, sac, withdrawal, emission and colony axon of both goes
//     into C (the owner's ids kept, the other body's node and axon ids moved up past the owner's;
//     their attached poops and mouth-held blobs follow). Both bodies end (D129): their books go
//     to `report.endedBooks`, the world ledger's; C takes a new id from `nextOrganismId`, records
//     both parents and OrganismOrigin::Fusion at `simTick`, and starts its own books. Every cell
//     keeps its uid and its plan (D123): C carries both plans and each computer buds from its
//     own. C's body-wide genes and pose (link frame, root yaw) are the docking body's; the other
//     body's cells keep their place, the frame turns of its cells re-expressed in C's link frame.
//     C's root is re-chosen by the existing rule (ensureKinematicRootNodeId) and its joint state
//     measured from where the cells are (adoptKinematicStateFromWorldPose, as a split piece).
//     The new axon is an ordinary axon: the push decides what flows on it. C splits again only by
//     the ordinary shear and death rules (D204, D55).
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
//     (no affordability gate). A dock needs a live arriving cell: an open axon with no live end
//     is no candidate. An autapse joins no pair, so it adds no bone to the body (the bone graph
//     skips self-loops) and keeps its bone genes.
// `world` gives the entropy rate (D138; every rate above is it, a fusion's axonDockRate of it)
// and the tick's random streams.
HgtDockPassReport tickHgtDockPass(std::vector<Organism>& population, EnergonField& field,
                                  const BarrenWorld& world, float cellSize, float heightScale,
                                  std::uint64_t simTick, std::uint32_t& nextOrganismId,
                                  const HgtDockPassOptions& options = {});

// Open axons with a live end (an axon with both cells dead is not counted).
int countDanglingAxons(const Organism& organism);

}  // namespace evolab
