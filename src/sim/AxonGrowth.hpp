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
//   - its target: a bond as planned (its genes as they are, but its rest length, below);
//   - another cell: a bond there if a junction faces it: the socket of that cell nearest the ray's
//     incoming direction (the turn opposite the ray, in that cell's count) must be a Junction with
//     room (empty, socketEmpty, and the new bone clear, newBoneClear: the rule a re-dock uses,
//     D76). The bond's bone direction is seated where its cells are (seatAxonBone). So a
//     duplicate blocked by its original ends wired into it. With no such junction it stops at that cell's surface:
//     a loose axon, its open tip touching the cell (a re-dock, D76, may take it later);
//   - nothing: a loose axon of its full reach, its tip open.
// Grow until touch (D205, Paul 2026-12-06): the reach is how far it can grow, not the length it
// keeps. A bond (its target, or another cell's facing junction) takes as its bone's rest length the
// distance it actually spans: its two cells' centre-to-centre distance at the moment it connects
// (spannedRestLength). It touched the cell's edge, so nothing pulled it: it is born at rest, not
// stretched to its gene length. Its reach stays its gene (NeuralAxon::boneReach, read back by
// extractGenome), so a body still reads back as its plan. Until D205 a bond as planned kept its gene length and a bond to
// another cell took its pair's mean (seatAxonBone). No tolerance: a reach that falls short of the
// cell's edge is a loose axon, as before.
// A loose axon is an open axon (NeuralAxon::uncappedNodeId) whose open end is an id no cell of
// the body has: its bone is a free stick of the length grown, rigid on its source (AxonBones.hpp).
// It pays rent by length (D86), runs up debt and is pruned past its heritable grace (D95).
//
// What is hit: the live cells of the same body, the source excepted (dead cells still in the body
// do not stop it; bones of one body never respond to each other, D80, and a free stick touches
// nothing of its own body, D55). During gestation the bud is part of its parent's body, so the
// parent's cells and the placenta count too. Cells of other bodies are not seen: placement is a
// body's own act (its room test, GrowthPlacement.hpp, is judged on its own body too), and a bond
// into another body would be a fusion (HGT, D259), which only the dock pass makes.
//
// Cost (D84): the caller prices the length actually grown (stem::axonBoneLength after growth: the
// spanned length for a bond, D205, the grown length for a loose axon). No new constants: the reach is the bone gene, the radius the
// bone collider's.

#include "sim/Genome.hpp"

#include <cstdint>
#include <vector>

namespace evolab {

class Organism;
struct NeuralAxon;
struct SkeletonNode;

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
  // Any hit (Target, OtherCell, Surface): the length from the source at which its tip touched.
  float hitLength = 0.0f;
  bool grown = true;                  // growGenomeAtPlan: false for an axon it did not place
  bool loose() const {
    return outcome == AxonGrowthOutcome::Surface || outcome == AxonGrowthOutcome::Nothing;
  }
};

// A bond's rest length (D205): the centre-to-centre distance between cells `srcId` and `dstId`
// as they lie in `body` (the body's plane, XZ, as every bone is measured); `fallback` if either is
// not in the body or they are on one spot.
float spannedRestLength(const Organism& body, std::uint32_t srcId, std::uint32_t dstId,
                        float fallback);

// The ray cast alone (no change to anything): from `srcId` along the link-frame turn `linkTurn`
// (measured at the source as it lies: frameTurnToWorldDirection) up to `reach`. `targetId` is the
// planned target (0: none, an unended axon gene, D102). `start` (D206, a growing tip): only the
// new segment from `start` to `reach` along the ray is swept (the stick already grown is not cast
// again); 0 sweeps from the source, as at placement.
AxonGrowthResult castAxonRay(const Organism& body, std::uint32_t srcId, float linkTurn,
                             float reach, std::uint32_t targetId, float cellSize,
                             float start = 0.0f);

// --- Axons grow over ticks, as struts (D206, Paul 2026-12-06; D207, Paul 2026-12-07) ----------
// Neural scaffolding. An axon still being built (NeuralAxon::growing: a GROW's joining bone born at
// the touching distance, a WIRE's growth cone, in a world build) grows towards its reach
// (NeuralAxon::boneReach, its gene). Each tick its sending cell pushes into its socket as into any
// axon (drive x bandwidth, D57; stem::push). D207, a heritable growth share (AxonGenes::growthShare,
// a level 0..63, share = level / 63): of that push the share builds the axon, the rest flows on to
// its target (limited only by the receiver's room; a cone's open end bleeds it into the water, as
// any open axon), and the part of the share its growth does not need this tick stays with the
// sender. What builds it is booked as its structure, whole bytes by stochastic rounding.
// It pays for what it already is before it lengthens: what it owes is the build price
// (stem::axonBuildCost: D143 by volume, D202 bore) of its current rest length less the structure
// it holds; that covers the 1.2 bone a GROW is born with, a cone's start (length 0: its end caps)
// and the jump from a cone's tip to the span when it connects (D205). The share pays what it owes
// first, then lengthening: its rest length is the length its structure pays for
// (stem::axonLengthAtPrice), up to this tick's limit, never shrinking. An undriven socket builds
// nothing. It is complete when it is at (or past) its reach and paid for the length it is (a loose
// axon: its tip touching nothing); a complete axon takes no share: everything flows.
//   - A loose axon (a growth cone, WIRE): its tip extends along its socket's direction; each tick
//     the swept new segment is ray cast (castAxonRay from its tip). On touching a cell where WIRE's
//     bond rule allows a bond (wireBondSocket: the facing junction empty or held only by axons of
//     the same pair, D174, and the bone clear) it connects there, its rest length the span at
//     contact (D205), and grows on as a bond. Touching a cell where no bond is allowed, its tip
//     stops at the surface (it pays for no length it cannot grow) and waits there, still growing.
//   - A bonded axon (a GROW's joining bone, a cone that connected): its rest length lengthens
//     towards its reach and the body's bone solve pushes its cells apart (shape from the bundle's
//     mean, D56; shear on the bundle, D204). It stops at its reach.
// Bodies built as if born (gen-0, file spawns, D187) are built with growth complete and fully
// paid (endowed): none of their axons is growing.

// The reach of a growing axon (its gene): boneReach when set, else its rest length.
float axonReach(const NeuralAxon& axon);
// True while it is being built (NeuralAxon::growing; a seated, non-cord axon with a reach set).
bool axonGrowing(const NeuralAxon& axon);
// D207: its growth share, level / 63.
double axonGrowthShare(const NeuralAxon& axon);
// D207: what it owes for the length it already is: the build price of its rest length less the
// structure it holds (>= 0).
double axonStructureOwed(const NeuralAxon& axon);

// What one growing axon may grow this tick, before anything is paid (planAxonGrowth).
struct AxonGrowthPlan {
  bool growing = false;   // axonGrowing
  bool grows = false;     // it can lengthen this tick: limit above its rest length
  bool complete = false;  // already complete (at its reach, nothing owed, touching nothing)
  float limit = 0.0f;     // the length it may reach this tick (its reach, or a loose tip's contact)
  double owed = 0.0;      // what it owes for its rest length (axonStructureOwed)
  double due = 0.0;       // the price of `limit` less the structure it holds (>= 0): owed first
  bool touches = false;   // loose: its tip touches a cell at `limit`
  std::uint32_t hitNodeId = 0;
};
AxonGrowthPlan planAxonGrowth(const Organism& body, const NeuralAxon& axon, float cellSize);

// The facing socket of `hit` where WIRE's bond rule (D174, WireRoom::SharePair) lets an axon from
// `src` arriving along world direction `direction` bond: the socket of `hit` nearest the incoming
// direction is a junction held by no axon end but those between `src` and `hit`, and the bone
// between them is clear (newBoneClear). kNoSocket: no bond.
std::uint8_t wireBondSocket(const Organism& body, const SkeletonNode& src, const SkeletonNode& hit,
                            float direction, float cellSize);

// Apply one tick of growth to `axon` (`paid` whole units paid for it this tick, already booked as
// its structure): its rest length (a loose axon's tip) becomes the length its structure pays for
// (all of `plan.limit` when `completes`: the push covered the whole due), never shrinking; it is
// marked complete when it is; a loose tip that then touches a cell where a bond is allowed
// connects (D205: rest = the span at contact). True if it connected.
bool applyAxonGrowth(Organism& body, NeuralAxon& axon, const AxonGrowthPlan& plan,
                     std::uint32_t paid, bool completes, float cellSize);

// Grow `axon` (its source, bone genes and source socket set; dstNodeId its planned target, or 0
// for an unended gene) in `body`, which already holds its source, and rewrite it by the outcome:
// a bond as planned keeps its genes but takes the spanned rest length (D205); a bond to another
// cell takes that cell as its destination, the facing junction as its socket, the bone's
// direction where the cells are (passive) and the spanned rest length (D205); a loose axon is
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
