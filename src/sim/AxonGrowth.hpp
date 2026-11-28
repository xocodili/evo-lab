#pragma once

// Axons grow by ray cast at placement (D99, 2026-11-28, Paul).
//
// When an axon is placed (a fruiting build step, OrganismParthenogenesis.cpp; gen-0 assembly,
// StemBinding.cpp), it grows from its source cell along its planned direction (its bone gene, a
// turn in the source's local frame, D98, read at the cell as it lies) up to its heritable bone
// length gene, its reach. The growing axon is the bone's collider: a capsule of
// kBoneColliderRadius from the source's centre, its tip swept out to the reach
// (engine::core::collision::intersectSwept against each cell's circle). The first thing it hits
// decides:
//   - its target: a bond as planned (its genes as they are);
//   - another cell: a bond there if a junction faces it: the socket of that cell nearest the ray's
//     incoming direction (the turn opposite the ray, in that cell's count) must be a Junction with
//     room (empty, socketEmpty, and the new bone clear, newBoneClear: the rule a re-dock uses,
//     D76). The bond's bone is seated where its cells are (seatAxonBone). So a duplicate blocked
//     by its original ends wired into it. With no such junction it stops at that cell's surface:
//     a loose axon, its open tip touching the cell (a re-dock, D76, may take it later);
//   - nothing: a loose axon of its full reach, its tip open.
// A loose axon is an open axon (NeuralAxon::uncappedNodeId) whose open end is an id no cell of
// the body has: its bone is a free stick of the length grown, rigid on its source (AxonBones.hpp).
// It pays rent by length (D86), runs up debt and is pruned past its heritable grace (D95).
//
// What is hit: the live cells of the same body, the source excepted (dead cells still in the body
// do not stop it; bones of one body never respond to each other, D80, and a free stick touches
// nothing of its own body, D55). During gestation the bud is part of its parent's body, so the
// parent's cells and the placenta count too. Cells of other bodies are not seen: placement is a
// body's own act (its room test, GrowthPlacement.hpp, is judged on its own body too), and a bond
// into another body would be a graft, which only the dock pass makes.
//
// Cost (D84): the caller prices the length actually grown (stem::axonBoneLength after growth: the
// planned rest length for a bond as planned, the seated length for a bond to another cell, the
// grown length for a loose axon). No new constants: the reach is the bone gene, the radius the
// bone collider's.

#include "sim/Genome.hpp"

#include <cstdint>
#include <vector>

namespace evolab {

class Organism;
struct NeuralAxon;

enum class AxonGrowthOutcome : std::uint8_t {
  Target = 0,     // reached its planned target: a bond as planned
  OtherCell = 1,  // hit another cell with a facing junction with room: a bond there
  Surface = 2,    // hit another cell with no facing junction with room: loose, its tip there
  Nothing = 3,    // met nothing within its reach: loose, its full reach
};

struct AxonGrowthResult {
  AxonGrowthOutcome outcome = AxonGrowthOutcome::Nothing;
  std::uint32_t hitNodeId = 0;        // the cell hit (Target, OtherCell, Surface)
  std::uint8_t hitSocket = kNoSocket;  // OtherCell: the junction it bonds into
  float grownLength = 0.0f;           // Surface / Nothing: the stick's length (source to tip)
  bool grown = true;                  // growGenomeAtPlan: false for an axon it did not place
  bool loose() const {
    return outcome == AxonGrowthOutcome::Surface || outcome == AxonGrowthOutcome::Nothing;
  }
};

// The ray cast alone (no change to anything): from `srcId` along the link-frame turn `linkTurn`
// (measured at the source as it lies: frameTurnToWorldDirection) up to `reach`. `targetId` is the
// planned target (0: none, an unended axon gene, D102).
AxonGrowthResult castAxonRay(const Organism& body, std::uint32_t srcId, float linkTurn,
                             float reach, std::uint32_t targetId, float cellSize);

// Grow `axon` (its source, bone genes and source socket set; dstNodeId its planned target, or 0
// for an unended gene) in `body`, which already holds its source, and rewrite it by the outcome:
// a bond as planned is left as it is; a bond to another cell takes that cell as its destination,
// the facing junction as its socket and the bone where the cells are (passive); a loose axon is
// open at a fresh id of `body` (Organism::freshNodeId: the caller adds it before growing the
// next), its rest length the length grown, its tip pose written, no destination socket.
AxonGrowthResult growAxon(const Organism& body, NeuralAxon& axon, float cellSize);

// The body a genome grows into at its planned geometry (gen-0 assembly; tests and probes): the
// cells at their planned layout (plannedLayout, from the first cell of the build order, no
// placenta), placed in build order, each step growing the genome's axons between the new cell and
// the cells already placed, and the new cell's unended axon genes, by ray cast (D99). `outcomes`
// (optional) gets one result per genome axon, in genome order (an axon whose cells are not both
// in the laid-out piece is not grown). Cells and axons
// get the genome's ids; loose ends get ids above every locus id (an unplaced cell keeps its
// own). No draws. (`grown` false: not placed.)
Organism growGenomeAtPlan(const Genome& genome, std::vector<AxonGrowthResult>* outcomes = nullptr,
                          float cellSize = kWorldCellSize);

}  // namespace evolab
