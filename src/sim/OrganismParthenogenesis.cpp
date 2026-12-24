#include "sim/OrganismParthenogenesis.hpp"

#include "sim/AxonBones.hpp"
#include "sim/AxonGrowth.hpp"

#include "sim/BarrenWorld.hpp"
#include "sim/BuildProgram.hpp"
#include "sim/GenomeIO.hpp"
#include "sim/Capacities.hpp"
#include "sim/CampTopology.hpp"
#include "sim/CellConstants.hpp"
#include "sim/Chaos.hpp"
#include "sim/Energon.hpp"
#include "sim/EnergonInformation.hpp"
#include "sim/GrowthPlacement.hpp"
#include "sim/LocalFrames.hpp"
#include "sim/NeuralAxon.hpp"
#include "sim/NeuronStem.hpp"
#include "sim/OrganismKinematicBirth.hpp"
#include "sim/StemPhysics.hpp"
#include "sim/WorldBinding.hpp"
#include "sim/WorldConstants.hpp"

#include "engine/core/kinematics/Math.hpp"

#include <algorithm>
#include <cmath>
#include <unordered_map>
#include <unordered_set>

namespace evolab {

namespace {

using engine::core::kinematics::normalizeAngle;

constexpr float kPi = 3.14159265f;

// Separate draws for the separate events of one organism's pass.
constexpr std::uint64_t kSaltBudTick = 1;
constexpr std::uint64_t kSaltInitiation = 2;
// Releases of structural mass (D55) in the pass: their own stream, so no other draw moves.
constexpr std::uint64_t kSaltTissue = 3;
// The builder head's cost draws (D173), a fork of the pass's stream per bud: a stream key.
constexpr std::uint64_t kSaltBuildCost = 4;

bool liveCell(const SkeletonNode* node) { return node != nullptr && node->alive; }

// A bud site of the hub available for growth (2026-11-27: empty, and a placenta one join length
// out there (2026-12-19: one cell width) would overlap nothing of the body, GrowthPlacement.hpp;
// socket types, D71: only a bud site can hold a sac or a join). The scan starts at `first` (the
// join's exit-socket gene) and goes upward, cyclic. Used only by the test-only forced bud start; a
// natural bud starts at the socket its sac was pushed into.
int freeHubSocket(const Organism& organism, std::uint32_t hubId, std::uint8_t first,
                  float joinLength, float cellSize) {
  const SkeletonNode* hub = organism.findNode(hubId);
  if (hub == nullptr) {
    return -1;
  }
  const std::size_t count = socketCount(*hub);
  for (std::size_t k = 0; k < count; ++k) {
    const auto slot = static_cast<std::uint8_t>((first + k) % count);
    if (hub->socketTypes[slot] == SocketType::BudSite &&
        socketAvailableForGrowth(organism, hubId, slot, joinLength, cellSize)) {
      return slot;
    }
  }
  return -1;
}

// The placenta's build cost: one build step (a cell, a bone and the join axon), held as
// structural mass (D55): the flat step cost in the placenta; the join axon and its bone, each
// priced by the join's length (D143, 2026-11-30: stem::lengthBuildCost), in the join axon. Since
// 2026-12-19 the join is one cell width (placentaJoinLength, no gene; before, the long cord on its
// length gene). D202 (bore): the join axon's part times its capacity / kSignalBits (its genes'
// layout), its bone's not. The cord (placenta -> the child's first cell) is not part of it: the
// placenta's builder head grows it with that cell (GROW), paid by the placenta.
float joinBuildCost(const SignalLayout& joinLayout) {
  const float length = stem::lengthBuildCost(placentaJoinLength());
  return length * axonBoreShare(joinLayout) + length;
}

// The placenta as its factory genes build it (D33): a cell of its own type with the
// placenta's per-cell genes and socket types, and the plan's junctions on its cord and feed
// sockets (D71, D122). placeBudAt builds this cell; its price is read off it (D128).
SkeletonNode placentaCell(const FruitingGenes& factory) {
  SkeletonNode placenta;
  placenta.neuron = NeuronType::Placenta;  // the fifth type (Paul 2026-12-24)
  placenta.alive = true;
  placenta.readHead = true;  // its organ, until its bud ends (Paul 2026-12-24)
  placenta.activationBias = factory.placenta.cell.activationBias;
  placenta.tasteRadiusFactor = factory.placenta.cell.tasteRadiusFactor;
  placenta.senseConeDirection = factory.placenta.cell.senseConeDirection;  // D94: carried, inert
  placenta.senseConeHalfAngle = factory.placenta.cell.senseConeHalfAngle;
  placenta.senseConeRangeFactor = factory.placenta.cell.senseConeRangeFactor;
  placenta.biteBytesGene = factory.placenta.cell.biteBytes;  // carried, inert (not a mouth)
  placenta.cellGraceGene = factory.placenta.cell.cellGraceGene;  // D134: its own debt tolerance
  placenta.selfWeight = factory.placenta.cell.selfWeight;  // D148: every cell alike (D5)
  placenta.senseThresholds = factory.placenta.cell.senseThresholds;  // D165: every cell alike (D5)
  placenta.energyRegister = factory.placenta.cell.energyRegister;
  // Its socket types (D71): the genome's placenta genes, and the build plan's junctions: the
  // socket its join to the mother ends in and the socket toward the child's first cell, the only
  // cell it feeds (D89; plannedPlacentaSockets). The feed junction carries nothing until that cell
  // exists (an empty junction moves nothing); the cord is then seated in it.
  placenta.socketTypes = factory.placenta.cell.socketTypes;
  const PlacentaSockets planned = placentaSocketsOf(factory);
  if (planned.join < placenta.socketTypes.size()) {
    placenta.socketTypes[planned.join] = SocketType::Junction;
  }
  if (planned.feed < placenta.socketTypes.size()) {
    placenta.socketTypes[planned.feed] = SocketType::Junction;
  }
  return placenta;
}

// The placenta's capacities (D128, Paul 2026-11-29: the placenta pays for its specialties like
// every other cell): kParthenogenesisStepBasalCost x their size (capacity::specialtySize: its
// sockets, its taste disc, its register slots on the one bond its plan wires, its feed), on top of
// its step cost and the cord, held as its structure.
float placentaCapacityCost(const FruitingGenes& factory, float entropyRate) {
  const SkeletonNode placenta = placentaCell(factory);
  Genome plan;
  plan.fruiting = factory;
  return capacity::specialtyBuildCost(placenta, capacity::plannedRegisterSlots(plan, 0, placenta),
                                      entropyRate);
}

// The read head's strand (Paul 2026-12-24): made whole with the placenta, a unit a byte.
std::uint32_t strandUnits(const FruitingGenes& factory) {
  return static_cast<std::uint32_t>(std::max<std::int32_t>(0, factory.placenta.headStrand));
}

// The most the placenta can cost in whole bytes (each fraction rounded up): what must be there
// before it is built, so the draws of the fractions never decide whether it is built. Its step
// cost, the join (one cell width) and its capacities (D128).
std::uint32_t placentaBuildCeiling(const FruitingGenes& factory, float entropyRate) {
  return kParthenogenesisStepBasalCost +
         static_cast<std::uint32_t>(std::ceil(joinBuildCost(factory.join.axon.layout))) +
         static_cast<std::uint32_t>(std::ceil(placentaCapacityCost(factory, entropyRate))) +
         strandUnits(factory);
}
// The join's and the placenta's capacities' structural mass in whole bytes: each cost by
// stochastic rounding (exact mean), on a stream forked from the pass's by the site, the join's
// draw first (the cord's draw until 2026-12-19), so no other draw of the pass moves.
struct PlacentaMass {
  std::uint32_t join = 0;
  std::uint32_t capacities = 0;
  std::uint32_t strand = 0;  // the read head's strand, a unit a byte (2026-12-24)
  // D146: tissue the sac laid down beyond the drawn price (its ceiling's rounding, or a copy that
  // came out cheaper than the body's own factory genes), held by the placenta as structure.
  std::uint32_t surplus = 0;
};
PlacentaMass drawPlacentaMass(const FruitingGenes& factory, const Rng& rng, std::uint32_t cellId,
                              std::uint8_t socket, float entropyRate) {
  Rng costRng = rng.fork((static_cast<std::uint64_t>(cellId) << 8) | socket);
  PlacentaMass mass;
  mass.join = costRng.roundStochastic(joinBuildCost(factory.join.axon.layout));
  const float capacities = placentaCapacityCost(factory, entropyRate);
  mass.capacities = capacities > 0.0f ? costRng.roundStochastic(capacities) : 0u;
  mass.strand = strandUnits(factory);
  return mass;
}

// Four-type set among a set of live cells. Used only for the newborn's viability floor (D30): a
// child released without all four types is non-viable.
bool hasFourTypes(const Organism& organism, const std::unordered_set<std::uint32_t>* only,
                  const std::unordered_set<std::uint32_t>* without) {
  bool p = false;
  bool m = false;
  bool c = false;
  bool a = false;
  for (const SkeletonNode& node : organism.nodes) {
    if (!node.alive || (only != nullptr && only->count(node.id) == 0) ||
        (without != nullptr && without->count(node.id) != 0)) {
      continue;
    }
    p = p || node.neuron == NeuronType::Perceptor;
    m = m || node.neuron == NeuronType::Mouth;
    c = c || node.neuron == NeuronType::Computer;
    a = a || node.neuron == NeuronType::Actuator;
  }
  return p && m && c && a;
}

// The bud's own join (hub -> placenta), by its axon id (a wire is never identified by its end
// cells): null once it is gone (sheared, D257) or no longer joins the hub to the placenta.
const NeuralAxon* findJoin(const Organism& organism, const BudState& bud) {
  const NeuralAxon* axon = organism.findNeuralAxonById(bud.joinAxonId);
  if (axon == nullptr || !axon->placentaJoin || axon->uncappedNodeId != 0 ||
      axon->srcNodeId != bud.hubNodeId || axon->dstNodeId != bud.placentaNodeId) {
    return nullptr;
  }
  return axon;
}

// A torn cord (Paul 2026-12-19, ruling 2): the bud's cord was grown (cordAxonId set) and no longer
// joins the placenta to a cell of the bud: it is gone (sheared, D124/D234; withered away), open
// (its far cell died, D236; it withered, D133: pruning detaches its far end first), or its ends
// moved. A cord not grown yet is not torn.
CordTear cordTear(const Organism& organism, const BudState& bud) {
  if (bud.cordAxonId == 0) {
    return CordTear::None;
  }
  const NeuralAxon* axon = organism.findNeuralAxonById(bud.cordAxonId);
  if (axon == nullptr) {
    return CordTear::Gone;
  }
  const bool joined =
      axon->uncappedNodeId == 0 && axon->srcNodeId == bud.placentaNodeId &&
      std::find(bud.builtNodeIds.begin(), bud.builtNodeIds.end(), axon->dstNodeId) !=
          bud.builtNodeIds.end();
  if (joined) {
    return CordTear::None;
  }
  // Opened at its far cell (D236: still that cell's id, deleted or not), or detached from it (a
  // withering axon's far end moves to a fresh id, D133).
  const bool atBudCell = std::find(bud.builtNodeIds.begin(), bud.builtNodeIds.end(),
                                   axon->dstNodeId) != bud.builtNodeIds.end();
  return axon->uncappedNodeId != 0 && axon->uncappedNodeId == axon->dstNodeId && atBudCell
             ? CordTear::CellDied
             : CordTear::Detached;
}

// Index of a locus in the genome's morphology (the index of builtNodeIds), or npos.
std::size_t locusIndex(const Genome& genome, std::uint32_t locusId) {
  const auto& loci = genome.morphology.loci;
  for (std::size_t i = 0; i < loci.size(); ++i) {
    if (loci[i].nodeId == locusId) {
      return i;
    }
  }
  return static_cast<std::size_t>(-1);
}

// The child's frame (D88, 2026-11-27, Paul: "the child grows back from its mouth"): the turn
// from the parent's link frame to the frame the child's genome is written in. The child's first
// cell hangs off the placenta along the cord, and the child's north (turn 0: its first cell's
// socket 0, the mouth's direction on the kite) points from that cell back to the placenta, so its
// body grows away from the placenta and the parent. Fallback only (a placenta with no feed
// socket): the join's bone direction (hub -> placenta, a turn from the parent's frame) turned by
// pi. Since D98 this is the local-frame rule: the placenta counts from its join, the first cell
// from the placenta (its socket 0 faces it), so the child's genome frame sits at this turn.
float joinLinkTurn(const Organism& organism, const BudState& bud) {
  const NeuralAxon* join = organism.findNeuralAxonById(bud.joinAxonId);
  return join != nullptr ? axonBoneLinkTurn(organism, *join, join->srcNodeId) : 0.0f;
}

// The direction the child's first cell hangs off the placenta (D122, Paul 2026-11-29: built
// according to the plan): the placenta's planned feed socket (the cord's) as the placenta lies (a
// turn from the parent's link frame). With the gen-0 seed (socket 1 of 2, 2026-12-24; 4 of 8 before) that is straight on
// from the join, away from the mother; a
// socket-count change that moved the feed socket swings the child with it, like any limb (D100).
// A placenta with no planned feed socket has no direction to build its first cell along.
bool feedLinkTurn(const Organism& organism, const BudState& bud, float& turn) {
  const SkeletonNode* placenta = organism.findNode(bud.placentaNodeId);
  if (placenta == nullptr || bud.placentaFeedSocket >= socketCount(*placenta)) {
    return false;
  }
  turn = socketLinkTurn(cellSocketFrame(*placenta), bud.placentaFeedSocket);
  return true;
}

// The child's frame faces back along the feed (D88, D98: its first cell counts from the
// placenta). Until 2026-11-29 (D122) it was the cord's direction turned by pi.
float childFrameTurn(const Organism& organism, const BudState& bud) {
  float feed = 0.0f;
  if (!feedLinkTurn(organism, bud, feed)) {
    feed = joinLinkTurn(organism, bud);  // nothing is built off a placenta with no feed socket
  }
  return normalizeAngle(feed + kPi);
}

using stem::organismEnergy;

void eraseNodesAndEdges(Organism& organism, const std::unordered_set<std::uint32_t>& ids) {
  organism.neuralAxons.erase(
      std::remove_if(organism.neuralAxons.begin(), organism.neuralAxons.end(),
                     [&](const NeuralAxon& axon) {
                       return ids.count(axon.srcNodeId) != 0 || ids.count(axon.dstNodeId) != 0;
                     }),
      organism.neuralAxons.end());
  organism.nodes.erase(std::remove_if(organism.nodes.begin(), organism.nodes.end(),
                                      [&](const SkeletonNode& node) {
                                        return ids.count(node.id) != 0;
                                      }),
                       organism.nodes.end());
  // 2026-12-21 (memory audit, ARK 7 gen 2 w1): the stem-assembly records of the cells that left go
  // with them. A split copies the whole body into each piece and only trimmed cells and axons, so
  // every piece kept every record, and a fusion appends the partner's: the records doubled on each
  // fuse-and-split cycle (177 -> 1.2 million for about 215 cells by day 22; 6 GB by day 55).
  pruneStemRecords(organism);
  organism.kinematicsSkeletonScratchValid_ = false;
}

void resetLedger(SkeletonNode& node) {
  node.ledgerIngested = 0;
  node.ledgerAxonIn = 0;
  node.ledgerAxonOut = 0;
  node.ledgerSpent = 0;
  node.ledgerReleased = 0;
  node.ledgerBirthIn = 0;
  node.ledgerBirthOut = 0;
  node.ledgerGraftIn = 0;
  node.ledgerGraftOut = 0;
  node.ledgerDiscarded = 0;
  node.ledgerBuiltOut = 0;
  node.ledgerStructureIn = 0;
  node.ledgerStructureOut = 0;
}

// Tissue that leaves a body without going on as tissue elsewhere (D55): the structural mass of
// every removed node and of every axon on one goes into the water, less the world entropy rate.
// `kept` says which removed nodes go on (a born child's cells) and `keptAxon` which axons do (the
// child's own wiring); their mass moves with them.
template <typename KeptNode, typename KeptAxon>
void releaseRemovedTissue(Organism& organism, const std::unordered_set<std::uint32_t>& ids,
                          KeptNode kept, KeptAxon keptAxon, EnergonField& field, float entropyRate,
                          Rng& rng) {
  for (NeuralAxon& axon : organism.neuralAxons) {
    if ((ids.count(axon.srcNodeId) != 0 || ids.count(axon.dstNodeId) != 0) && !keptAxon(axon)) {
      stem::releaseAxonStructure(organism, axon, field, entropyRate, rng);
    }
  }
  for (SkeletonNode& node : organism.nodes) {
    if (ids.count(node.id) != 0 && !kept(node)) {
      // D236: a cell that died its staged death this tick may still hold the store its last
      // (empty) push left; it goes into the water with its shell, as the deletion pass does.
      stem::releaseStoreToField(organism, node, field, rng);
      stem::releaseNodeStructure(organism, node, field, entropyRate, rng);
    }
  }
}

void releaseRemovedTissue(Organism& organism, const std::unordered_set<std::uint32_t>& ids,
                          EnergonField& field, float entropyRate, Rng& rng) {
  releaseRemovedTissue(
      organism, ids, [](const SkeletonNode&) { return false; },
      [](const NeuralAxon&) { return false; }, field, entropyRate, rng);
}

// The child: its live cells (with their stores, under their locus ids), the plan's bones among
// them, the bud's axons among them, its own genes and root.
Organism makeChild(const Organism& parent, const BudState& bud, std::uint32_t childId,
                   std::uint64_t simTick, float entropyRate, Rng& rng) {
  Organism child;
  child.id = childId;
  child.createdAtTick = simTick;
  child.alive = true;
  applyOrganismGenes(child, bud.genome.organism);
  // Experiment switches of the harness (not genes): a clean-room parent has a clean-room child.
  child.disableTideAdvection = parent.disableTideAdvection;
  child.disableNurseryLocomotion = parent.disableNurseryLocomotion;
  child.disableTerrainThreatScan = parent.disableTerrainThreatScan;

  // The factory genes pass on with the rest of the genome: the child's own fruiting uses them.
  child.fruiting = bud.genome.fruiting;
  child.parentOrganismId = parent.id;  // its origin (D129)
  // D263 pedigree (bookkeeping only): the creature that originally owned the budding computer, the
  // hub's line; with the hub gone, its placenta's (a bud cell carries its hub's line), else the
  // body's own.
  {
    const SkeletonNode* hub = parent.findNode(bud.hubNodeId);
    const SkeletonNode* placenta = parent.findNode(bud.placentaNodeId);
    child.pedigreeParentOrganismId =
        hub != nullptr        ? cellLineageOrganismId(parent, *hub)
        : placenta != nullptr ? cellLineageOrganismId(parent, *placenta)
                              : parent.id;
  }
  child.origin = OrganismOrigin::Birth;
  child.originTick = simTick;
  // Its cells carry the plan they were built from (D53, D123: the bud's, whole; a cell that died
  // in gestation, a bond that grew loose or into another cell stay out of it).

  std::unordered_map<std::uint32_t, std::uint32_t> toLocus;  // parent node id -> locus id
  const auto& loci = bud.genome.morphology.loci;
  const GenomeFrames childFrames = genomeFrames(bud.genome);
  for (std::size_t i = 0; i < loci.size(); ++i) {
    const SkeletonNode* node = parent.findNode(bud.builtNodeIds[i]);
    // D236: every bud cell goes with the child, a dying one too (it goes on dying there).
    if (node == nullptr || (!node->alive && node->deathStage == CellDeathStage::None)) {
      continue;
    }
    SkeletonNode cell = *node;
    cell.id = loci[i].nodeId;
    cell.lineageOrganismId = childId;  // D263: a child's cells are the child's
    // The child's frame is its own link frame now (D88): each cell takes its genome frame (D98).
    setCellSocketFrame(cell, locusSocketFrame(bud.genome, childFrames, loci[i].nodeId));
    resetLedger(cell);
    cell.registerUpkeepPaidTotal = 0;
    cell.changeCostPaidTotal = 0;
    cell.ledgerBirthIn = cell.store.size();  // born with the store it holds
    cell.ledgerStructureIn = cell.structuralMass;  // and the structure it was built with
    cell.ateThisTick = false;
    child.nodes.push_back(cell);
    toLocus[node->id] = cell.id;
  }
  const auto liveLocus = [&](std::uint32_t locusId) { return child.findNode(locusId) != nullptr; };
  // Registers are indexed by socket (push v2): they move with their cells unchanged.

  // The genome frame: the frame the plan's bone directions are written in, with the heading
  // jitter. The child grew in its own frame (D88: turned by childFrameTurn from the parent's),
  // so its frame is the parent's turned by it: its forward points back to where the placenta
  // was. It orients the plan only; the cells keep the bud's pose at release (releaseBud).
  const float frameTurn = childFrameTurn(parent, bud);
  const float yawSource =
      parent.kinematicsBirthApplied_ ? parent.bodyDynamics.rootWorldYaw : parent.heading;
  child.heading = chaosJitterHeading(normalizeAngle(yawSource + frameTurn), entropyRate, rng);
  child.linkFrameYaw = normalizeAngle(child.heading);
  // The child's bones are its axons (moved below with their bone genes: each is written in its
  // source cell's local frame, D98, so it moves unchanged; only the cells' frames are re-based).
  for (const StemLocusSpec& locus : loci) {
    if (liveLocus(locus.nodeId)) {
      child.stemAssembly.loci.push_back(locus);
    }
  }
  for (const NeuralAxon& axon : parent.neuralAxons) {
    const auto src = toLocus.find(axon.srcNodeId);
    const auto dst = toLocus.find(axon.dstNodeId);
    // D236: an axon open at one of the bud's own cells (a dying one) moves too, open there.
    const bool openAtBudCell = axon.uncappedNodeId != 0 &&
                               (axon.uncappedNodeId == axon.srcNodeId ||
                                axon.uncappedNodeId == axon.dstNodeId);
    if (axon.placentaJoin || (axon.uncappedNodeId != 0 && !openAtBudCell) || src == toLocus.end() ||
        dst == toLocus.end()) {
      continue;
    }
    NeuralAxon moved = axon;
    moved.srcNodeId = src->second;
    moved.dstNodeId = dst->second;
    if (openAtBudCell) {
      moved.uncappedNodeId = axon.uncappedNodeId == axon.srcNodeId ? src->second : dst->second;
    }
    // Its muscle gene is the one it was built with: its axon recipe's (D179: an axon's heritable
    // properties come from the instruction that builds it). Until 2026-12-04 it was read off the
    // genome's axon genes on the pair (the old builder built bud bones passive).
    child.neuralAxons.push_back(moved);  // keeps its id: each twin stays its own wire
  }
  // Its loose axons (D99: grown in gestation to nothing, or stopped at a surface) go with it, open
  // at an id none of its cells has.
  for (const NeuralAxon& axon : parent.neuralAxons) {
    const auto src = toLocus.find(axon.srcNodeId);
    if (axon.placentaJoin || src == toLocus.end() || axon.uncappedNodeId == 0 ||
        axon.uncappedNodeId != axon.dstNodeId || !axonHasFreeTip(parent, axon)) {
      continue;
    }
    NeuralAxon moved = axon;
    moved.srcNodeId = src->second;
    moved.dstNodeId = child.freshNodeId();
    moved.uncappedNodeId = moved.dstNodeId;
    moved.boneMuscle = false;
    child.neuralAxons.push_back(moved);
  }
  child.ensureUniqueAxonIds();

  if (const SkeletonNode* mouth = findPrimaryMouthNode(child)) {
    child.rootNodeId = mouth->id;
  }
  for (const SkeletonNode& node : child.nodes) {
    if (node.neuron == NeuronType::Computer) {
      child.computerNodeId = node.id;
      if (child.rootNodeId == 0) {
        child.rootNodeId = node.id;
      }
      break;
    }
  }
  if (child.rootNodeId == 0 && !child.nodes.empty()) {
    child.rootNodeId = child.nodes.front().id;
  }
  // Build order on the cells the child has (one that died in gestation is dropped).
  std::vector<std::uint32_t> order;
  for (std::uint32_t id : child.fruiting.buildOrder) {
    if (liveLocus(id)) {
      order.push_back(id);
    }
  }
  child.fruiting.buildOrder = std::move(order);
  return child;
}

}  // namespace

SkeletonNode placentaCellOf(const FruitingGenes& factory) { return placentaCell(factory); }

bool releaseBudAsIfBorn(Organism& standIn, std::size_t budIndex, std::uint32_t childId,
                        std::uint64_t simTick, Organism& child) {
  if (budIndex >= standIn.buds.size()) {
    return false;
  }
  const BudState& bud = standIn.buds[budIndex];
  std::unordered_set<std::uint32_t> budCells;
  for (std::uint32_t id : bud.builtNodeIds) {
    if (id != 0) {
      budCells.insert(id);
    }
  }
  // releaseBud's viability: an executed plan and the four-type set. Nothing else.
  const bool viable = budPlanComplete(bud) && liveCell(standIn.findNode(bud.placentaNodeId)) &&
                      hasFourTypes(standIn, &budCells, nullptr);
  if (!viable) {
    return false;
  }
  // No parent: no heading jitter (a spawn takes no draws; rate 0 draws nothing), no cut.
  Rng none(0);
  child = makeChild(standIn, bud, childId, simTick, 0.0f, none);
  // The stand-in placenta and its feed axon go with the bud: nothing is reabsorbed or released.
  std::unordered_set<std::uint32_t> gone = budCells;
  gone.insert(bud.placentaNodeId);
  standIn.buds.erase(standIn.buds.begin() + static_cast<std::ptrdiff_t>(budIndex));
  eraseNodesAndEdges(standIn, gone);
  return true;
}

std::uint32_t placentaBuildBytes(const FruitingGenes& factory, float entropyRate) {
  return placentaBuildCeiling(factory, entropyRate);
}

float placentaUpkeepPerTick(const FruitingGenes& factory, float entropyRate) {
  // The placenta cell as its factory genes build it, priced as every cell is (D125, D128): its
  // basal with its specialties' rent, its sense, and the register its plan wires.
  const SkeletonNode placenta = placentaCell(factory);
  Genome plan;
  plan.fruiting = factory;
  const std::size_t slots = capacity::plannedRegisterSlots(plan, 0, placenta);
  return stem::cellBasalPerTick(placenta, entropyRate) + capacity::senseCostPerTick(placenta) +
         static_cast<float>(slots) * registerSlotUpkeepPerTick(entropyRate);
}

// --- Legacy validity checks -----------------------------------------------------------------

bool axonGraphLegal(const Organism& organism) {
  if (organism.neuralAxons.size() > kOrganismAxonCeiling) {
    return false;
  }
  for (const NeuralAxon& axon : organism.neuralAxons) {
    if (axon.uncappedNodeId != 0) {
      continue;
    }
    const SkeletonNode* src = organism.findNode(axon.srcNodeId);
    const SkeletonNode* dst = organism.findNode(axon.dstNodeId);
    if (src == nullptr || dst == nullptr) {
      return false;
    }
    // D236: a dying cell keeps its own capped axons into live cells (it pushes along them).
    const bool srcOk = src->alive || src->deathStage == CellDeathStage::Dying;
    if (!srcOk || !dst->alive) {
      return false;
    }
  }
  return true;
}

bool campGenotypeValid(const Organism& organism) {
  return organism.alive && organismHasCampNeuronFloor(organism) && axonGraphLegal(organism);
}

bool campSpawnMorphologyValid(const Organism& organism) {
  return campGenotypeValid(organism) && organismHasCampDevelopmentalAxons(organism) &&
         (organismHasCampTorpedoChain(organism) || organismHasCampHubArms(organism));
}

// --- Bud membership -------------------------------------------------------------------------

std::vector<std::uint32_t> budNodeIds(const Organism& organism) {
  std::vector<std::uint32_t> ids;
  for (const BudState& bud : organism.buds) {
    ids.push_back(bud.placentaNodeId);
    for (std::uint32_t id : bud.builtNodeIds) {
      if (id != 0) {
        ids.push_back(id);
      }
    }
  }
  return ids;
}

const Genome* fruitingPlan(const Organism& organism) {
  // The plan of the cell that would fruit (D123): the first live cell with a bud site, outside any
  // bud on the body (node order), then the computer, then any live cell with a plan.
  const std::vector<std::uint32_t> buds = budNodeIds(organism);
  const auto own = [&](const SkeletonNode& node) {
    return node.alive && node.plan != nullptr &&
           std::find(buds.begin(), buds.end(), node.id) == buds.end();
  };
  for (const SkeletonNode& node : organism.nodes) {
    if (own(node) && std::find(node.socketTypes.begin(), node.socketTypes.end(),
                               SocketType::BudSite) != node.socketTypes.end()) {
      return node.plan.get();
    }
  }
  if (const SkeletonNode* hub = organism.findNode(organism.computerNodeId); hub && own(*hub)) {
    return hub->plan.get();
  }
  for (const SkeletonNode& node : organism.nodes) {
    if (own(node)) {
      return node.plan.get();
    }
  }
  return nullptr;
}

Genome carriedGenome(const Organism& organism) {
  if (const Genome* plan = fruitingPlan(organism)) {
    return *plan;
  }
  // A body assembled outside the spawn and birth paths (tests) was never given a plan: its own
  // body (not any bud on it) is its plan.
  return extractGenome(organism, budNodeIds(organism));
}

std::uint32_t organismGeneration(const Organism& organism) {
  const Genome* plan = fruitingPlan(organism);
  return plan != nullptr ? plan->lineage.generation : 0u;
}

bool budPlanComplete(const BudState& bud) {
  return bud.nextStep >= bud.genome.fruiting.buildOrder.size();
}

bool computerHasBud(const Organism& organism, std::uint32_t computerId) {
  return std::any_of(organism.buds.begin(), organism.buds.end(),
                     [&](const BudState& bud) { return bud.hubNodeId == computerId; });
}

bool nodeInBud(const Organism& organism, std::uint32_t nodeId) {
  const std::vector<std::uint32_t> ids = budNodeIds(organism);
  return std::find(ids.begin(), ids.end(), nodeId) != ids.end();
}

// --- 1. Initiation --------------------------------------------------------------------------

namespace {

// The conditions a cell must meet to build a placenta at one of its empty sockets: a live cell
// (any: placentas and bud cells included), the socket still available for growth (empty, with
// physical room for the placenta one join length out, one cell width since 2026-12-19:
// GrowthPlacement.hpp, 2026-11-27), and in
// water, the only site condition left. The callers check the cell ceiling. Removed 2026-11-27
// (D65): the "who may fruit" exclusion (stem::cellCanFruit) and the organism-wide checks (no
// unpaid debt in the body, the four-type set outside the buds). The four-type set stays only as
// the newborn's viability floor (D30, releaseBud).
bool budSiteEligible(const Organism& organism, const SkeletonNode& cell, std::uint8_t socket,
                     const BarrenWorld& world, float cellSize, float joinLength) {
  if (!organism.alive || !cell.alive || socket >= socketCount(cell) ||
      cell.socketTypes[socket] != SocketType::BudSite) {
    return false;  // only a bud site builds a placenta (D71)
  }
  if (!socketAvailableForGrowth(organism, cell.id, socket, joinLength, cellSize)) {
    return false;
  }
  return world.isWetWorld(cell.worldX, cell.worldZ, cellSize);
}

// The bud's genome (D53, QA B-1; D123, 2026-11-29): the plan the budding cell carries (the genome
// it was built from), copied with entropy; never a plan read off the body (until 2026-11-29 it was
// extractGenome of the body, so growth outcomes were written back into the germline in about a
// quarter of copies), and not an organism-wide plan (a colony's halves and a fused body's two
// sides bud their own). A sexual version would recombine two carried plans here, before the copy.
// With the bud site known, the copy judges room with the factory's placenta in the child's planned
// layout (2026-11-27 (e), point 5b).
// A new cell the copy could not seat (no socket with room, D67) dooms the bud (D99, Q24):
// `unseated` is set and the bud, once built, dies in the next pass (tickParthenogenesisPass).
Genome budGenome(Organism& organism, std::uint32_t cellId, float entropyRate, Rng& rng,
                 const ParthenogenesisPassOptions& options, const PlacentaPlan& placenta,
                 bool& unseated) {
  SkeletonNode* cell = organism.findNode(cellId);
  if (cell == nullptr) {
    return Genome{};
  }
  if (cell->plan == nullptr) {
    // Cells never given a plan (assembled by hand, tests): their body, read once, is their plan.
    const std::vector<std::uint32_t> buds = budNodeIds(organism);
    // Read with its program (D177: the program is the only builder; convertToProgramGenome, the
    // rule a file of a format before the program is read by).
    Genome body = extractGenome(organism, buds);
    convertToProgramGenome(body);
    const auto read = std::make_shared<const Genome>(std::move(body));
    for (SkeletonNode& node : organism.nodes) {
      if (node.plan == nullptr && std::find(buds.begin(), buds.end(), node.id) == buds.end()) {
        node.plan = read;
      }
    }
  }
  // The budding cell's own plan (D123), not the organism's: in a fused body (D259) each computer
  // buds from its own.
  GenomeCopyReport report;
  const Genome* carried = organism.findNode(cellId)->plan.get();
  // A plan carried from before the program (none written: a body spawned from a program-less
  // genome) is given its program as a file of that format is (D177: the old builder is gone).
  Genome converted;
  if (carried->program.empty()) {
    converted = *carried;
    convertToProgramGenome(converted);
    carried = &converted;
  }
  const Genome& source = *carried;
  // The copy's entropy: the world's (D138), unless a test overrides it.
  const GenomeCopyRates rates =
      options.copyRates.has_value() ? *options.copyRates : worldCopyRates(entropyRate);
  Genome genome = copyGenomeWithEntropy(source, rng, rates, placenta, &report);
  // Its lineage (D129): one generation on from the budding cell's plan, that plan its parent; its
  // own world id is given by the world's identity pass (Identity.hpp).
  genome.lineage = PlanLineage{source.lineage.generation + 1, 0, source.lineage.planId};
  unseated = report.lociUnseated > 0;
  normaliseBuildOrder(genome);
  return genome;
}

// Build the factory (D33) at `socket` of `hubId` from the bud's genome: the placenta and its join
// to the hub (an axon with its bone, one cell width: the placenta grows out of the mother, Paul
// 2026-12-19). The caller checked the site and paid the build cost (the flat step cost and
// `mass.capacities` for the placenta, D128, and `mass.join` for the join, D84); the placenta
// starts with `placentaStore` (booked as its birth credit). The cord (placenta -> the child's
// first cell) is grown later by the placenta's builder head, with that cell (BuildProgram GROW).
void placeBudAt(Organism& organism, std::uint32_t hubId, std::uint8_t socket, Genome genome,
                float cellSize, std::uint64_t simTick, std::vector<std::uint8_t> placentaStore,
                PlacentaMass mass, bool unseated) {
  SkeletonNode* hub = organism.findNode(hubId);
  BudState bud;
  bud.unseatedCell = unseated;
  bud.hubNodeId = hubId;
  bud.startTick = simTick;
  bud.genome = std::move(genome);
  bud.plan = std::make_shared<const Genome>(bud.genome);  // the zygote (D123)
  // The parts library its placenta's builder head reads (D173): the zygote's recipes.
  bud.library = std::make_shared<const build::PartsLibrary>(build::partsLibraryFromGenome(bud.genome));
  // The genome builds its own factory (D33): join and placenta come from the bud's genome.
  const FruitingGenes& factory = bud.genome.fruiting;
  bud.builtNodeIds.assign(bud.genome.morphology.loci.size(), 0u);

  // The join: one cell width, touching (Paul 2026-12-19; no gene, the world's cell).
  (void)cellSize;
  const float restLength = placentaJoinLength();
  // One join length out in the socket's direction at the hub as the hub actually lies (its
  // measured link-to-world turn; before 2026-11-27 the body's world rotation was left out, so a
  // turned body put its placenta off the socket).
  float placentaX = 0.0f;
  float placentaZ = 0.0f;
  socketGrowthSpot(organism, hubId, socket, restLength, placentaX, placentaZ);
  SkeletonNode placenta = placentaCell(factory);
  placenta.id = organism.freshNodeId();
  // Its step cost and its capacities (D128), held as its structural mass (D55).
  stem::bookCellStructure(placenta,
                          kParthenogenesisStepBasalCost + mass.capacities + mass.surplus +  // D146
                              mass.strand);
  placenta.plan = bud.plan;  // built from the bud's plan, it carries it (D123)
  // It counts from its join (D98): its socket 0 faces the hub, back along the join, in the bud
  // genome's hand. So the plan's sockets (join 0, the feed socket its plan gives, D122, where the
  // cord leaves) are its own whatever bud site the join leaves, and the feed drive seeded on the
  // feed socket stays on it through any socket-count change (QA M1, M-1).
  const float joinTurn = socketLinkTurn(cellSocketFrame(*hub), socket);
  setCellSocketFrame(placenta,
                     SocketFrame{normalizeAngle(joinTurn + kPi), bud.genome.organism.handedness});
  PlacentaSockets planned;
  plannedPlacentaSockets(bud.genome, planned);
  bud.placentaFeedSocket = planned.feed;
  bud.headStrand = factory.placenta.headStrand;
  placenta.placentaStoreCapacity = static_cast<std::uint32_t>(
      std::max(1L, std::lround(factory.placenta.storeCapacity)));
  placenta.worldX = placentaX;
  placenta.worldZ = placentaZ;
  placenta.worldY = hub->worldY;
  placenta.ledgerBirthIn = placentaStore.size();
  // D157: its starting store lands like any arrival: beyond its (empty) tank it grows the tank up
  // to the placenta's capacity and pays its price from itself (ledgerBuiltOut, its structure).
  {
    const std::uint32_t tankPrice = stem::landInStore(
        placenta, capacity::storeCapacity(organism, placenta),
        static_cast<std::uint32_t>(placentaStore.size()));
    placentaStore.erase(placentaStore.begin(),
                        placentaStore.begin() + static_cast<std::ptrdiff_t>(tankPrice));
  }
  placenta.store = std::move(placentaStore);
  placenta.storeBytesPriorTick = placenta.store.size();
  bud.placentaNodeId = placenta.id;

  // The join is an axon with its bone, like any other (2026-11-26): one cell width (2026-12-19),
  // the socket's direction, passive, complete (it never grows). Its hub end sits in that socket;
  // it carries what the hub's register drives there (push v2), paid by the hub (the sender, D86).
  // Its bone shears like any bone (D234): a sheared join ends the pregnancy (D257).
  NeuralAxon join = buildAxon(factory.join.axon, hubId, placenta.id);
  join.placentaJoin = true;
  join.boneRestLength = restLength;
  // Along the socket, in the hub's own frame (its own count, D100).
  join.boneAngle = socketLocalTurn(socket, socketCount(*hub));
  join.boneMuscle = false;
  join.srcSocket = socket;
  join.dstSocket = planned.join;  // the plan's (kNoSocket: seated at the placenta by addNeuralAxon)
  join.structuralMass = mass.join;  // the axon and its bone, priced by the join's length (D84)

  organism.nodes.push_back(std::move(placenta));
  bud.joinAxonId = organism.addNeuralAxon(join).id;
  bud.cordAxonId = 0;  // grown with the child's first cell (BuildMachine::commitGrow)
  organism.buds.push_back(std::move(bud));
  organism.kinematicsSkeletonScratchValid_ = false;
}

}  // namespace

bool budInitiationEligible(const Organism& organism, const SkeletonNode& computer,
                           const BarrenWorld& world, float cellSize, std::uint64_t /*simTick*/,
                           const ParthenogenesisPassOptions& options) {
  // Test-only forced start (factory tests): a computer with no bud of its own, at the first free
  // socket from its exit-socket gene. There is no natural trigger any more (push v2): a natural
  // bud starts only from a sac (tryBuildPlacentaFromSac).
  if (!options.forceBudStart || computer.neuron != NeuronType::Computer ||
      computerHasBud(organism, computer.id)) {
    return false;
  }
  const float joinLength = placentaJoinLength();
  const int slot = freeHubSocket(organism, computer.id, organism.fruiting.join.exitSocket,
                                 joinLength, cellSize);
  return slot >= 0 && budSiteEligible(organism, computer, static_cast<std::uint8_t>(slot), world,
                                      cellSize, joinLength);
}

bool initiateBud(Organism& organism, std::uint32_t computerId, float cellSize,
                 std::uint64_t simTick, float entropyRate, Rng& rng,
                 const ParthenogenesisPassOptions& options) {
  SkeletonNode* hub = organism.findNode(computerId);
  if (!liveCell(hub) || organism.nodes.size() + 1 >= kOrganismCellCeiling) {
    return false;
  }
  // The join binds to the first bud site available for growth from the body's exit-socket gene
  // upward, judged with the join's length (one cell width), as a sac is (2026-11-27 (e): picked
  // before the copy, so the copy knows where the placenta will be; before, it was picked after the
  // copy with the bud genome's exit-socket gene).
  const int slot = freeHubSocket(organism, computerId, organism.fruiting.join.exitSocket,
                                 placentaJoinLength(), cellSize);
  if (slot < 0) {
    return false;
  }
  bool unseated = false;
  Genome genome = budGenome(organism, computerId, entropyRate, rng, options,
                            PlacentaPlan{true, static_cast<std::uint8_t>(slot)}, unseated);
  if (genome.morphology.loci.empty()) {
    return false;
  }
  // (Until 2026-12-19 the bud genome's own cord length was checked here; the join has none.)
  // Test-only start: the hub pays the build cost directly, held as structural mass (D55), priced
  // by the join (D84) and its placenta's capacities (D128); the most it can cost must be there.
  if (hub->store.size() < placentaBuildCeiling(genome.fruiting, entropyRate)) {
    return false;
  }
  const PlacentaMass mass =
      drawPlacentaMass(genome.fruiting, rng, computerId, static_cast<std::uint8_t>(slot),
                       entropyRate);
  if (!stem::tryBuildFromCell(organism, *hub,
                              kParthenogenesisStepBasalCost + mass.join + mass.capacities +
                                  mass.strand)) {
    return false;
  }
  placeBudAt(organism, computerId, static_cast<std::uint8_t>(slot), std::move(genome), cellSize,
             simTick, {}, mass, unseated);
  return true;
}

bool tryBuildPlacentaFromSac(Organism& organism, std::size_t sacIndex, const BarrenWorld& world,
                             float cellSize, std::uint64_t simTick, Rng& rng,
                             const ParthenogenesisPassOptions& options) {
  const float entropyRate = world.entropyRate();  // the world's (D138)
  if (sacIndex >= organism.sacs.size()) {
    return false;
  }
  const BudSac& sac = organism.sacs[sacIndex];
  const SkeletonNode* cell = organism.findNode(sac.cellId);
  // The most the placenta can cost by the budding cell's own factory genes (D123: its plan's; D84:
  // its join; D128: its capacities) must be in the sac, as tissue laid down and loose bytes
  // (D146); the bud genome's own are priced below, after the copy.
  const std::uint64_t held = sac.built + sac.store.size();
  if (!liveCell(cell) ||
      held < placentaBuildCeiling(cellFruitingGenes(organism, *cell), entropyRate) ||
      organism.nodes.size() + 1 >= kOrganismCellCeiling ||
      !budSiteEligible(organism, *cell, sac.socket, world, cellSize,
                       placentaBoneLength(organism, *cell))) {
    return false;
  }
  bool unseated = false;
  Genome genome =
      budGenome(organism, sac.cellId, entropyRate, rng, options, PlacentaPlan{true, sac.socket},
                unseated);
  if (genome.morphology.loci.empty()) {
    return false;
  }
  // (Until 2026-12-19 the placenta grew on the bud genome's own cord length, checked for room
  // here; the join is one cell width, judged above.) Priced by the join (D84) and the placenta's
  // capacities (D128): the most it can cost must be in the sac (tissue and loose bytes, D146).
  if (held < placentaBuildCeiling(genome.fruiting, entropyRate)) {
    return false;
  }
  PlacentaMass mass =
      drawPlacentaMass(genome.fruiting, rng, sac.cellId, sac.socket, entropyRate);
  const std::uint64_t buildCost =
      kParthenogenesisStepBasalCost + mass.join + mass.capacities + mass.strand;
  // D146: the tissue the sac laid down is the placenta and its join; loose bytes make up any
  // shortfall, and tissue beyond the price stays the placenta's structure. The rest of the loose
  // bytes is the placenta's store.
  BudSac taken = std::move(organism.sacs[sacIndex]);
  organism.sacs.erase(organism.sacs.begin() + static_cast<std::ptrdiff_t>(sacIndex));
  const std::uint64_t fromStore = buildCost > taken.built ? buildCost - taken.built : 0;
  mass.surplus = static_cast<std::uint32_t>(taken.built > buildCost ? taken.built - buildCost : 0);
  std::vector<std::uint8_t> rest(taken.store.begin() + static_cast<std::ptrdiff_t>(fromStore),
                                 taken.store.end());
  placeBudAt(organism, taken.cellId, taken.socket, std::move(genome), cellSize, simTick,
             std::move(rest), mass, unseated);
  return true;
}

int settleBudSacs(Organism& organism, EnergonField& field, std::uint64_t simTick,
                  float entropyRate, Rng& rng) {
  // An unfed sac no longer decays by a rule of its own (forgetTicks): it leaks away (D70,
  // stem::push). Only a sac whose cell or socket is gone is dissolved here.
  (void)simTick;
  int released = 0;
  for (std::size_t i = organism.sacs.size(); i-- > 0;) {
    const BudSac& sac = organism.sacs[i];
    const SkeletonNode* cell = organism.findNode(sac.cellId);
    const bool gone = !liveCell(cell) || !socketEmpty(organism, sac.cellId, sac.socket) ||
                      cell->socketTypes[sac.socket] != SocketType::BudSite;
    if (gone) {
      stem::releaseSac(organism, i, field, entropyRate, rng);
      ++released;
    }
  }
  return released;
}

// --- 2. Join and cord ------------------------------------------------------------------------
// Neither has a pump of its own (push v2). The join is an outbound axon of the hub in its bud
// site, carrying the hub's drive on that socket x its bandwidth in stem::push, like any axon; the
// cord is an outbound axon of the placenta in its feed socket, carrying the placenta's drive there.

// --- 3. Provisioning and build --------------------------------------------------------------

// The build is the placenta's builder head running the bud's program, one instruction a tick
// (D173, D177; build::stepBud, BuildProgram.hpp, called from the pass below). Removed 2026-12-04:
// the old builder (tryBuildStep, planNextStep and its step plan, nextBuildStepNeed,
// birthTransfer), which placed one locus a step in the genome's build order off the built cell
// with the shortest planned bone (planBuildAttach's guess, D177) with all its plan axons at once.

// --- 4./5. Abscission and release -----------------------------------------------------------

const char* budEndReasonName(BudEndReason reason) {
  switch (reason) {
    case BudEndReason::Birth: return "birth";
    case BudEndReason::PlacentaDied: return "placenta_died";
    case BudEndReason::Unseated: return "unseated";
    case BudEndReason::JoinUnpaid: return "join_unpaid";
    case BudEndReason::JoinSheared: return "join_sheared";
    case BudEndReason::CordTorn: return "cord_torn";
    case BudEndReason::TimedOut: return "timed_out";
    case BudEndReason::HubDied: return "hub_died";
  }
  return "unknown";
}

BudReleaseResult releaseBud(Organism& parent, std::size_t budIndex, std::vector<Organism>& newborns,
                            EnergonField& field, const BarrenWorld& world, float cellSize,
                            float heightScale, std::uint64_t simTick,
                            std::uint32_t& nextOrganismId, Rng& rng, Rng* tissueRng,
                            BudEndReason reason) {
  const float entropyRate = world.entropyRate();  // the world's (D138)
  BudReleaseResult result;
  result.reason = reason;
  // Ruling 2 (Paul 2026-12-19): a torn cord releases the child early, whatever it has built, with
  // no viability check and no kill ("born dying": it lives or dies by physics).
  const bool torn = reason == BudEndReason::CordTorn;
  // Structural mass released here draws on its own stream when the pass gives one, so the bud's
  // own draws (heading, cut) are those it had before structure was booked.
  Rng& tissue = tissueRng != nullptr ? *tissueRng : rng;
  if (budIndex >= parent.buds.size()) {
    return result;
  }
  const BudState bud = parent.buds[budIndex];
  parent.buds.erase(parent.buds.begin() + static_cast<std::ptrdiff_t>(budIndex));
  // The read head goes with its bud, whatever ended it (Paul 2026-12-24): a colony's leftover
  // placenta has no program to run, so it neither has the organ nor pays its rent. What it was
  // built from stays the placenta's structure.
  if (SkeletonNode* organ = parent.findNode(bud.placentaNodeId)) {
    organ->readHead = false;
  }

  std::unordered_set<std::uint32_t> budCells;
  for (std::uint32_t id : bud.builtNodeIds) {
    if (id != 0) {
      budCells.insert(id);
    }
  }
  const bool planComplete = budPlanComplete(bud);
  // Viability: an executed plan and the four-type set among the bud's live cells. D236: the
  // placenta's state no longer enters (it dies whatever the trigger, below).
  const bool viable = planComplete && hasFourTypes(parent, &budCells, nullptr);
  const bool anyBudCell = std::any_of(budCells.begin(), budCells.end(), [&](std::uint32_t id) {
    return parent.findNode(id) != nullptr;
  });

  // The child's heading draw comes first and the cut's second, as before D236: the child is made
  // (and discarded on a failed cut) on a copy of the stream, then remade from the same draws once
  // the placenta's joins have been dealt with.
  const Rng beforeChild = rng;
  if (viable || anyBudCell) {
    (void)makeChild(parent, bud, nextOrganismId, simTick, entropyRate, rng);
  }
  // The cut between the parent and the placenta: passive, fails at the world entropy rate. (Drawn
  // on a torn cord too, so the stream is as on every release; nothing is left there to cut.)
  result.cutFailed = rng.chance(abscissionFailRate(entropyRate)) && !torn;
  if (viable && result.cutFailed) {
    // Failed cut: a colony (2026-11-26, Paul; supersedes D28's dead-placenta outcome). Nothing
    // is released. The placenta stays alive as living tissue, the cord stays a one-way
    // cord, and the complete child stays bonded to the parent through the placenta: the body
    // now carries both CAMP sets plus the placenta. Only the bud's bookkeeping ends, so either
    // computer can fruit again; the cord keeps carrying the hub's drive on its socket (push
    // v2), and a placenta that dies later is a dead cell like any other: the
    // deletion pass removes it and splits the body it held together.
    result.colony = true;
    parent.kinematicsSkeletonScratchValid_ = false;
    return result;
  }

  // The child, the bud's cells, is released at once on every trigger (a clean birth, the
  // placenta's death, the hub unable to pay the join, a sheared join, a torn cord, the read head's
  // timeout), however far its build has got. Every bond between it and the placenta opens at the
  // side that leaves: a bud cell's joins into the placenta go with the child as free sticks (they
  // wither only if their cell stops paying, D236 rule 1), and the placenta's own axons to the bud,
  // first of them the cord, which the child lets go of at its mouth (birth, ruling 3), stay on the
  // placenta, open. (Until 2026-12-24 the placenta's were folded into its structure and went back
  // into the mother with it, D236.)
  if (SkeletonNode* placenta = parent.findNode(bud.placentaNodeId)) {
    for (NeuralAxon& axon : parent.neuralAxons) {
      const bool ofChild =
          axon.dstNodeId == placenta->id && budCells.count(axon.srcNodeId) != 0;
      const bool ofPlacenta =
          axon.srcNodeId == placenta->id && budCells.count(axon.dstNodeId) != 0;
      if (!ofChild && !ofPlacenta) {
        continue;
      }
      if (axon.uncappedNodeId == 0) {
        axon.everJoined = true;  // D220: joined until now
      }
      const SkeletonNode* left = parent.findNode(axon.dstNodeId);
      axon.uncappedWorldX = left != nullptr ? left->worldX : axon.uncappedWorldX;
      axon.uncappedWorldZ = left != nullptr ? left->worldZ : axon.uncappedWorldZ;
      const std::uint32_t openId = parent.freshNodeId();
      axon.dstNodeId = openId;
      axon.uncappedNodeId = openId;
      axon.uncappedNeuronTypeRaw = 0;
      axon.dstSocket = kNoSocket;
      axon.boneMuscle = false;
    }
    updateFreeBoneTips(parent);
  }

  if (viable || anyBudCell) {
    Rng childRng = beforeChild;
    Organism child = makeChild(parent, bud, nextOrganismId, simTick, entropyRate, childRng);
    ++nextOrganismId;
    result.childId = child.id;
    if (viable || torn) {
      result.born = viable;
      result.releasedEarly = !viable;
      // Abscission continuity: the child's cells stay exactly where the bud's cells were. Its
      // genome frame (linkFrameYaw, the jittered heading makeChild drew) only orients the plan;
      // its root yaw and joint state are measured from the pose it has, bent or straight, and
      // whatever bend it carries relaxes under the ordinary joint physics. No re-layout.
      child.adoptKinematicStateFromWorldPose(world, cellSize, heightScale);
      child.landAdjacent =
          organismLandAdjacent(world, child.rootWorldX(), child.rootWorldZ(), cellSize);
      if (viable) {
        parent.offspringSpawnedCount += 1;
        parent.lastParthenogenesisSpawned = true;
        parent.lastParthenogenesisSuccessTick = simTick;
        // The viewer's fireworks (Paul 2026-12-24): only for a birth the build program finished
        // (BIRTH executed), not for a complete child let go early (a timeout, a dead placenta).
        if (reason == BudEndReason::Birth) {
          parent.parthenogenesisCelebrationStartTick = simTick;
          parent.parthenogenesisBirthHeading = parent.heading;
        }
      }
      // A torn cord's incomplete child (ruling 2) is released as it is, cells dying or not, and
      // none is killed. Only the organism-death rule applies, as to any body that has lost cells
      // (and to the parent below: no husks): with no live differentiated cell it is dead.
      if (!viable && !child.hasLiveFunctionalNeurons()) {
        Rng deathRng = tissue.fork(engine::core::random::derive(child.id, kSaltTissue));
        stem::settleOrganismDeath(child, field, entropyRate, deathRng);
      }
    } else {
      result.killed = true;
      // Not viable: released as a separate body, where its cells die by the staged death (D236;
      // Paul: "the parent can only hope... they get to eat their corpse"). With no live
      // differentiated cell left it is dead by the organism-death rule at once, and what it holds
      // goes into the water (settleOrganismDeath).
      std::vector<std::uint32_t> all;
      for (const SkeletonNode& node : child.nodes) {
        if (node.alive) {
          all.push_back(node.id);
        }
      }
      std::sort(all.begin(), all.end());
      Rng deathRng = tissue.fork(engine::core::random::derive(child.id, kSaltTissue));
      stem::killCells(child, all, field, entropyRate, deathRng);
      if (child.alive) {
        stem::settleOrganismDeath(child, field, entropyRate, deathRng);
      }
    }
    newborns.push_back(std::move(child));
  }

  // The bud's cells leave the parent with every axon among them (and their free sticks); an axon
  // from one of them to another cell of the parent is cut, its structure into the water (D55).
  {
    const auto movedCell = [&](const SkeletonNode& node) {
      return node.alive || node.deathStage != CellDeathStage::None;
    };
    const auto movedAxon = [&](const NeuralAxon& axon) {
      const SkeletonNode* src = parent.findNode(axon.srcNodeId);
      const bool loose = axon.uncappedNodeId != 0 && axon.uncappedNodeId == axon.dstNodeId &&
                         budCells.count(axon.srcNodeId) != 0 && src != nullptr &&
                         movedCell(*src) && axonHasFreeTip(parent, axon);
      return !axon.placentaJoin && (loose || (budCells.count(axon.srcNodeId) != 0 &&
                                      budCells.count(axon.dstNodeId) != 0));
    };
    releaseRemovedTissue(parent, budCells, movedCell, movedAxon, field, entropyRate, tissue);
  }
  eraseNodesAndEdges(parent, budCells);

  // The pregnancy is over and the placenta dies like any cell (Paul 2026-12-24: one rule set for every
  // cell type, no exception; supersedes D236's withdrawal into the mother): it pushes its store out
  // by its frozen drives along its own axons and sockets, and then what is left, its structure and its
  // own axons go into the water (stem::killCells, stem::push, stem::disposeDeadCells). Nothing goes
  // back to the mother but by her own mouth. The join is part of the placenta (Paul 2026-12-19,
  // 2026-12-24): open at the dying cell, it goes into the water with it, and her bud site is free.
  if (SkeletonNode* placenta = parent.findNode(bud.placentaNodeId);
      placenta != nullptr && placenta->alive) {
    stem::killCell(parent, *placenta, field, entropyRate, tissue);
  }
  parent.kinematicsSkeletonScratchValid_ = false;
  // The parent's own death check (Paul, 2026-12-15: no husks). While the bud gestated, its
  // placenta and cells counted as the parent's live cells, so a parent whose own body died kept
  // living through them. With the bud and placenta gone, a parent with no live differentiated
  // cell left is dead by the organism-death rule, as on every other death path.
  if (parent.alive) {
    stem::settleOrganismDeath(parent, field, entropyRate, tissue);
  }
  return result;
}

// --- Pieces ----------------------------------------------------------------------------------
// (A colony's leftover placenta that dies is a dead cell like any other: stem::disposeDeadCells
// removes it and the body it held together splits, splitBodyIntoPieces. Until 2026-12-24 a rule of
// its own did both, reabsorbDeadColonyPlacentas, D45.)

namespace {

// Bodies held together by bones: the node ids of each connected piece.
std::vector<std::vector<std::uint32_t>> bodyPieces(const Organism& organism) {
  std::unordered_map<std::uint32_t, std::vector<std::uint32_t>> adjacent;
  for (const SkeletonLink& link : organism.skeletonLinks()) {
    adjacent[link.parentNodeId].push_back(link.childNodeId);
    adjacent[link.childNodeId].push_back(link.parentNodeId);
  }
  std::unordered_set<std::uint32_t> seen;
  std::vector<std::vector<std::uint32_t>> pieces;
  for (const SkeletonNode& node : organism.nodes) {
    if (seen.count(node.id) != 0) {
      continue;
    }
    std::vector<std::uint32_t> piece;
    std::vector<std::uint32_t> open{node.id};
    seen.insert(node.id);
    while (!open.empty()) {
      const std::uint32_t id = open.back();
      open.pop_back();
      piece.push_back(id);
      for (std::uint32_t next : adjacent[id]) {
        if (seen.insert(next).second) {
          open.push_back(next);
        }
      }
    }
    pieces.push_back(std::move(piece));
  }
  return pieces;
}

void assignRootAndComputer(Organism& organism) {
  const auto live = [&](std::uint32_t id) { return liveCell(organism.findNode(id)); };
  if (!live(organism.computerNodeId)) {
    organism.computerNodeId = 0;
    for (const SkeletonNode& node : organism.nodes) {
      if (node.alive && node.neuron == NeuronType::Computer) {
        organism.computerNodeId = node.id;
        break;
      }
    }
  }
  if (organism.findNode(organism.rootNodeId) == nullptr) {
    organism.rootNodeId = 0;
    if (const SkeletonNode* mouth = findPrimaryMouthNode(organism)) {
      organism.rootNodeId = mouth->id;
    } else if (organism.computerNodeId != 0) {
      organism.rootNodeId = organism.computerNodeId;
    } else if (!organism.nodes.empty()) {
      organism.rootNodeId = organism.nodes.front().id;
    }
  }
}

}  // namespace

void EndedOrganismBooks::takeFrom(Organism& organism) {
  entropy += organism.ledgerEntropy;
  toField += organism.ledgerReleasedToField;
  endowment += organism.ledgerEndowment;
  fromField += organism.ledgerFromField;
  organism.ledgerEntropy = 0;
  organism.ledgerReleasedToField = 0;
  organism.ledgerEndowment = 0;
  organism.ledgerFromField = 0;
}

void EndedOrganismBooks::add(const EndedOrganismBooks& other) {
  entropy += other.entropy;
  toField += other.toField;
  endowment += other.endowment;
  fromField += other.fromField;
}

int splitBodyIntoPieces(Organism& organism, std::vector<Organism>& newborns,
                        const BarrenWorld& world, float cellSize, float heightScale,
                        std::uint64_t simTick, std::uint32_t& nextOrganismId,
                        EnergonField& field, Rng& rng, EndedOrganismBooks& ended,
                        OrganismOrigin kind) {
  const float entropyRate = world.entropyRate();  // the world's (D138)
  // A body in two pieces is two bodies: every piece without the root leaves as an organism of
  // its own, with the cells (stores, ledgers, genes), bones and axons it holds and the organism
  // genes of the body. Axons between pieces (none: an axon is a bone, so it would join them)
  // are cut. Energy moves with the cells; none is made or lost. A piece of dead cells only is
  // discarded (its stores went with its deaths).
  // Any split ends the old organism (D129, Paul 2026-11-29): every piece that goes on, the root's
  // included, is a new organism with a new id, in piece order (no piece privileged), recording
  // the organism it came from, how and when, and starting its own books (its createdAtTick, the
  // cumulative ledgers, its offspring count; the old organism's books go to `ended`, the world
  // ledger's). A body that only sheds dead tissue goes on as itself.
  int split = 0;
  const std::vector<std::vector<std::uint32_t>> pieces = bodyPieces(organism);
  if (pieces.size() <= 1) {
    return 0;
  }
  // D263: every cell keeps the creature it was made for before the old id ends (bookkeeping).
  stampCellLineage(organism);
  const std::uint32_t oldId = organism.id;
  std::uint32_t rootNewId = 0;
  {
    for (const std::vector<std::uint32_t>& piece : pieces) {
      if (std::find(piece.begin(), piece.end(), organism.rootNodeId) != piece.end()) {
        rootNewId = nextOrganismId++;
        continue;
      }
      const std::unordered_set<std::uint32_t> ids(piece.begin(), piece.end());
      const bool anyLive = std::any_of(piece.begin(), piece.end(), [&](std::uint32_t id) {
        return liveCell(organism.findNode(id));
      });
      Organism part = organism;  // organism genes, harness switches, fruiting genes
      part.id = nextOrganismId++;
      part.createdAtTick = simTick;
      part.parentOrganismId = oldId;
      part.origin = kind;
      part.originTick = simTick;
      part.ledgerEntropy = 0;
      part.emissions.clear();       // what is on its way to the water stays with the body it left
      part.queuedImpulses.clear();  // and so does the thrust its flagella queued
      part.ledgerReleasedToField = 0;
      part.ledgerEndowment = 0;
      part.ledgerFromField = 0;
      part.colonyAxons.clear();
      part.offspringSpawnedCount = 0;
      std::unordered_set<std::uint32_t> notInPart;
      for (const SkeletonNode& node : organism.nodes) {
        if (ids.count(node.id) == 0) {
          notInPart.insert(node.id);
        }
      }
      eraseNodesAndEdges(part, notInPart);
      part.buds.erase(std::remove_if(part.buds.begin(), part.buds.end(),
                                     [&](const BudState& b) { return ids.count(b.hubNodeId) == 0; }),
                      part.buds.end());
      organism.buds.erase(
          std::remove_if(organism.buds.begin(), organism.buds.end(),
                         [&](const BudState& b) { return ids.count(b.hubNodeId) != 0; }),
          organism.buds.end());
      // Bud sacs go with their cells (push v2).
      part.sacs.erase(std::remove_if(part.sacs.begin(), part.sacs.end(),
                                     [&](const BudSac& sac) { return ids.count(sac.cellId) == 0; }),
                      part.sacs.end());
      if (!anyLive) {
        part.sacs.clear();
        for (std::size_t i = organism.sacs.size(); i-- > 0;) {
          if (ids.count(organism.sacs[i].cellId) != 0) {
            stem::releaseSac(organism, i, field, entropyRate, rng);
          }
        }
      }
      organism.sacs.erase(
          std::remove_if(organism.sacs.begin(), organism.sacs.end(),
                         [&](const BudSac& sac) { return ids.count(sac.cellId) != 0; }),
          organism.sacs.end());
      if (!anyLive) {
        // Dead tissue only: nothing leaves, and its structural mass goes into the water (D55).
        // Since dead cells are deleted the tick they die this is only a colony's piece cut off
        // in the tick its cells died.
        releaseRemovedTissue(organism, ids, field, entropyRate, rng);
      }
      eraseNodesAndEdges(organism, ids);
      if (!anyLive) {
        continue;
      }
      part.computerNodeId = 0;
      part.rootNodeId = 0;
      assignRootAndComputer(part);
      // No teleport (as abscission since 2026-11-26 (d)): the piece keeps every cell where it
      // was, and its root yaw and joint state are measured from that pose. Was a re-layout at
      // rest (initializeArticulatedSpawnPose). Its link frame is the body's, which its bones'
      // directions are written in.
      part.adoptKinematicStateFromWorldPose(world, cellSize, heightScale);
      part.landAdjacent = organismLandAdjacent(world, part.rootWorldX(), part.rootWorldZ(), cellSize);
      newborns.push_back(std::move(part));
      ++split;
    }
  }
  if (split > 0 && rootNewId != 0) {
    organism.id = rootNewId;
    organism.parentOrganismId = oldId;
    organism.origin = kind;
    organism.originTick = simTick;
    // Reset alike (D129: no piece privileged), as every other piece above.
    organism.createdAtTick = simTick;
    organism.offspringSpawnedCount = 0;
    ended.takeFrom(organism);
  }
  assignRootAndComputer(organism);
  organism.kinematicsSkeletonScratchValid_ = false;
  organism.kinematicStateStale_ = true;  // it lost nodes: the next step measures from the pose
  return split;
}

// --- The pass -------------------------------------------------------------------------------

ReproductionPassReport tickParthenogenesisPass(std::vector<Organism>& population,
                                               EnergonField& field, const BarrenWorld& world,
                                               float cellSize, float heightScale,
                                               std::uint64_t simTick,
                                               std::uint32_t& nextOrganismId,
                                               const ParthenogenesisPassOptions& options) {
  const float entropyRate = world.entropyRate();  // the world's (D138)
  ReproductionPassReport report;
  std::int64_t energyBefore = 0;
  for (const Organism& organism : population) {
    energyBefore += organismEnergy(organism);
  }

  std::vector<Organism> newborns;
  for (Organism& organism : population) {
    organism.lastParthenogenesisSpawned = false;
    if (!organism.alive) {
      continue;
    }
    Rng rng = world.random().stream(engine::core::random::derive(
        engine::core::random::derive(organism.id, kChaosSaltParthenogenesis), kSaltBudTick));
    Rng tissueRng = world.random().stream(engine::core::random::derive(
        engine::core::random::derive(organism.id, kChaosSaltParthenogenesis), kSaltTissue));

    for (std::size_t b = 0; b < organism.buds.size();) {
      const BudState& bud = organism.buds[b];
      // A dead placenta, or a copy that could not seat a new cell (D67: the duplication fails and
      // the bud dies, D99): the bud is released. D236: so is a bud whose hub could not pay its
      // join's rent this tick (payUpkeep marked the join): the child is released at once, born if
      // viable, and the placenta dies (killCells).
      // A sheared join (Paul 2026-12-19, D257 re-pointed): every bud is made with its join, so a
      // join gone is a join broken. The pregnancy ends here, before the dead-tissue pass would split
      // the placenta off alive as an organism of its own.
      // A torn cord (Paul 2026-12-19, ruling 2): the cord, once grown, no longer joins the placenta
      // to the child (sheared, withered, or open at a dead cell). The child is released early as
      // it is, not checked and not killed; the placenta dies like any cell. It takes precedence: the
      // child's fate is the cord's.
      const NeuralAxon* budJoin = organism.findNeuralAxonById(bud.joinAxonId);
      const bool joinGone = budJoin == nullptr;
      const bool joinUnpaid =
          budJoin != nullptr && budJoin->placentaJoin && axonMarkedForPruning(*budJoin);
      const bool placentaDead = !liveCell(organism.findNode(bud.placentaNodeId));
      const CordTear tear = cordTear(organism, bud);
      const bool torn = tear != CordTear::None;
      if (placentaDead || bud.unseatedCell || joinUnpaid || joinGone || torn) {
        const BudEndReason reason = torn           ? BudEndReason::CordTorn
                                    : placentaDead ? BudEndReason::PlacentaDied
                                    : bud.unseatedCell ? BudEndReason::Unseated
                                    : joinGone     ? BudEndReason::JoinSheared
                                                   : BudEndReason::JoinUnpaid;
        BudEnd end{organism.id, bud.hubNodeId, bud.placentaNodeId, bud.startTick, {}};
        // The budding cell died and was deleted, and the placenta left with the child when the body
        // split: no cord tore. A label only: the release runs as it did.
        const bool hubDied = torn && organism.findNode(bud.hubNodeId) == nullptr &&
                             organism.findNode(bud.placentaNodeId) == nullptr;
        const BudReleaseResult released = releaseBud(organism, b, newborns, field, world, cellSize,
                                                     heightScale, simTick, nextOrganismId, rng,
                                                     &tissueRng, reason);
        report.births += released.born ? 1 : 0;
        report.budsReleased += released.born ? 0 : 1;
        report.budsReleasedEarly += released.releasedEarly ? 1 : 0;
        report.failedCuts += released.cutFailed ? 1 : 0;
        end.result = released;
        end.tear = tear;
        if (hubDied) {
          end.result.reason = BudEndReason::HubDied;
          end.tear = CordTear::None;
        }
        report.budEnds.push_back(end);
        continue;
      }
      const BudEnd ending{organism.id, bud.hubNodeId, bud.placentaNodeId, bud.startTick, {}};
      // The books of a bud the head itself ended, by BIRTH or by its timeout.
      const auto bookHeadsEnd = [&](const BudReleaseResult& released) {
        report.births += released.born ? 1 : 0;
        report.colonies += released.colony ? 1 : 0;
        report.budsReleased += released.born || released.colony ? 0 : 1;
        report.failedCuts += released.cutFailed ? 1 : 0;
        BudEnd end = ending;
        end.result = released;
        report.budEnds.push_back(end);
      };
      // One instruction of the bud's program a tick, paid from its placenta (D173, D177). Birth
      // happens only when the program executes BIRTH (releaseBud: the clean cut, the colony on a
      // failed cut, D50, or an unviable bud's death); there is no birth "when the plan is
      // complete" any more (D85's path, removed 2026-12-04). A head that never reaches BIRTH
      // keeps its placenta paying rent until it runs dry and dies, and the bud is released above
      // the next tick (D146: entropy is the halting condition).
      build::Gestation gestation;
      gestation.newborns = &newborns;
      gestation.field = &field;
      gestation.world = &world;
      gestation.heightScale = heightScale;
      gestation.simTick = simTick;
      gestation.nextOrganismId = &nextOrganismId;
      gestation.rng = &rng;
      gestation.tissueRng = &tissueRng;
      // The cost draws: a stream of this bud's (its placenta), forked by the executed
      // instruction's serial inside the machine (no other draw of the pass moves).
      const Rng costRng = rng.fork(engine::core::random::derive(bud.placentaNodeId, kSaltBuildCost));
      build::decayHeadStrand(organism, b, entropyRate, costRng);
      const build::BudStep stepped =
          build::stepBud(organism, b, entropyRate, costRng, &gestation);
      report.buildStepsNoRoom += stepped.noRoom ? 1 : 0;
      if (stepped.outcome == build::StepOutcome::Executed) {
        ++report.instructions;
        report.buildSteps += stepped.op == build::Op::Grow && !stepped.fizzled ? 1 : 0;
        report.buildStepsBlocked += stepped.op == build::Op::Grow && stepped.fizzled ? 1 : 0;
      } else if (stepped.outcome == build::StepOutcome::Waited) {
        // D208: a GROW waiting for room, and D213: a WIRE waiting for its axon to grow, are
        // counted apart from a payment wait. Each pays the instruction price (Paul 2026-12-24).
        report.waitUnits += stepped.waitPaid;
        ++(stepped.growthWait ? report.instructionGrowthWaits
           : stepped.noRoom   ? report.instructionRoomWaits
                              : report.instructionWaits);
      }
      if (stepped.birth) {
        bookHeadsEnd(stepped.release);
        continue;  // the bud is gone
      }
      if (stepped.succeeded) {
        build::restoreHeadStrand(organism, b);
      }
      if (organism.buds[b].headStrand == 0) {
        // The strand is gone (Paul 2026-12-24): the head has gone too long without a command done
        // and snips. BIRTH's own path: the viability rule, the cut, the placenta's death.
        const BudReleaseResult released =
            releaseBud(organism, b, newborns, field, world, cellSize, heightScale, simTick,
                       nextOrganismId, rng, &tissueRng, BudEndReason::TimedOut);
        ++report.budsTimedOut;
        bookHeadsEnd(released);
        continue;
      }
      ++b;
    }
    if (!organism.alive) {
      continue;
    }
    // Bud sacs (push v2): a sac whose socket is no longer empty or whose cell is gone is dissolved
    // (an unfed one leaks away, D70, stem::push); a sac that holds the placenta's build cost at an
    // eligible site builds the placenta there.
    report.sacsDecayed += settleBudSacs(organism, field, simTick, entropyRate, tissueRng);
    {
      Rng initRng = world.random().stream(engine::core::random::derive(
          engine::core::random::derive(organism.id, kChaosSaltParthenogenesis), kSaltInitiation));
      for (std::size_t i = 0; i < organism.sacs.size();) {
        if (tryBuildPlacentaFromSac(organism, i, world, cellSize, simTick, initRng, options)) {
          ++report.budsStarted;
          ++report.sacsBuilt;
          continue;
        }
        ++i;
      }
      // Test-only forced start (factory tests), judged on the state after the sac builds.
      std::vector<std::uint32_t> starters;
      for (const SkeletonNode& node : organism.nodes) {
        if (budInitiationEligible(organism, node, world, cellSize, simTick, options)) {
          starters.push_back(node.id);
        }
      }
      for (std::uint32_t id : starters) {
        report.budsStarted +=
            initiateBud(organism, id, cellSize, simTick, entropyRate, initRng, options) ? 1 : 0;
      }
    }
    for (const NeuralAxon& axon : organism.neuralAxons) {
      if (axon.placentaJoin) {
        report.joinBytes += axon.lastCarriedBytes;  // carried by this tick's push
      }
    }
    for (const BudState& bud : organism.buds) {
      if (const NeuralAxon* cord =
              bud.cordAxonId != 0 ? organism.findNeuralAxonById(bud.cordAxonId) : nullptr) {
        report.cordBytes += cord->lastCarriedBytes;
      }
    }
    for (const BudSac& sac : organism.sacs) {
      report.sacUnits += sac.store.size() + sac.built;  // with its tissue (D146)
    }
  }

  std::int64_t energyAfter = 0;
  for (const Organism& organism : population) {
    energyAfter += organismEnergy(organism);
  }
  for (const Organism& child : newborns) {
    energyAfter += organismEnergy(child);
  }
  energyAfter += report.endedBooks.energy();
  report.energyDrift = energyAfter - energyBefore;

  for (Organism& child : newborns) {
    population.push_back(std::move(child));
  }
  return report;
}

// --- Dead-cell deletion (D55) -----------------------------------------------------------------

namespace {
// The deletion pass's own stream per organism (D55).
constexpr std::uint64_t kSaltTissueDisposal = 0x7155D15CULL;

// A colony's placenta, its staged death over (the deletion pass removes it this tick): it still
// holds its child, by an axon of its own joined to another cell. (A placenta whose pregnancy ended
// has let its child go, releaseBud.) A record only: what the pieces it held together are called.
bool colonyPlacentaGoing(const Organism& organism) {
  return std::any_of(organism.neuralAxons.begin(), organism.neuralAxons.end(),
                     [&](const NeuralAxon& axon) {
                       const SkeletonNode* src = organism.findNode(axon.srcNodeId);
                       return axon.uncappedNodeId == 0 && src != nullptr && isPlacenta(*src) &&
                              src->deathStage == CellDeathStage::Dead &&
                              axon.dstNodeId != src->id &&
                              organism.findNode(axon.dstNodeId) != nullptr;
                     });
}
}  // namespace

TissueDisposalPassReport disposeDeadTissuePass(std::vector<Organism>& population,
                                               EnergonField& field, const BarrenWorld& world,
                                               float cellSize, float heightScale,
                                               std::uint64_t simTick,
                                               std::uint32_t& nextOrganismId) {
  TissueDisposalPassReport report;
  const float entropyRate = world.entropyRate();  // the world's (D138)
  std::int64_t energyBefore = 0;
  for (const Organism& organism : population) {
    energyBefore += organismEnergy(organism);
  }
  std::vector<Organism> pieces;
  for (Organism& organism : population) {
    if (!organism.alive) {
      continue;
    }
    Rng rng = world.random().stream(engine::core::random::derive(organism.id, kSaltTissueDisposal));
    // D236: withering axons retract (pruneAxons), refunding their makers, before the dead cells are
    // deleted.
    organism.lastRetractRefund = 0;
    report.axonsPruned += stem::pruneAxons(organism, field, entropyRate, rng);
    const OrganismOrigin splitKind = colonyPlacentaGoing(organism)
                                         ? OrganismOrigin::ColonySeparation
                                         : OrganismOrigin::Split;
    const stem::DisposalReport disposed = stem::disposeDeadCells(organism, field, entropyRate, rng);
    report.cellsRemoved += disposed.cellsRemoved;
    report.axonsFreed += disposed.axonsFreed;
    report.axonsRemoved += disposed.axonsRemoved;
    report.structureReleased += disposed.structureReleased;
    // The kinematic root, if it was deleted, is re-chosen by the existing rule; the piece that
    // holds it is the body that stays (splitBodyIntoPieces).
    if (disposed.cellsRemoved > 0) {
      ensureKinematicRootNodeId(organism);
    }
    if (organism.nodes.size() > 1) {
      report.piecesSplit += splitBodyIntoPieces(organism, pieces, world, cellSize, heightScale,
                                                simTick, nextOrganismId, field, rng,
                                                report.endedBooks, splitKind);
    }
  }
  std::int64_t energyAfter = 0;
  for (const Organism& organism : population) {
    energyAfter += organismEnergy(organism);
  }
  for (Organism& piece : pieces) {
    energyAfter += organismEnergy(piece);
    population.push_back(std::move(piece));
  }
  energyAfter += report.endedBooks.energy();
  report.energyDrift = energyAfter - energyBefore;
  return report;
}

}  // namespace evolab
