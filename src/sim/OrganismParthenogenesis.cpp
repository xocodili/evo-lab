#include "sim/OrganismParthenogenesis.hpp"

#include "sim/AxonBones.hpp"
#include "sim/AxonGrowth.hpp"

#include "sim/BarrenWorld.hpp"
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

bool liveCell(const SkeletonNode* node) { return node != nullptr && node->alive; }

// A bud site of the hub available for growth (2026-11-27: empty, and a placenta one cord length
// out there would overlap nothing of the body, GrowthPlacement.hpp; socket types, D71: only a bud
// site can hold a sac or a cord). The scan starts at `first` (the cord's exit-socket gene) and
// goes upward, cyclic. Used only by the test-only forced bud start; a natural bud starts at the
// socket its sac was pushed into.
int freeHubSocket(const Organism& organism, std::uint32_t hubId, std::uint8_t first,
                  float cordLength, float cellSize) {
  const SkeletonNode* hub = organism.findNode(hubId);
  if (hub == nullptr) {
    return -1;
  }
  const std::size_t count = socketCount(*hub);
  for (std::size_t k = 0; k < count; ++k) {
    const auto slot = static_cast<std::uint8_t>((first + k) % count);
    if (hub->socketTypes[slot] == SocketType::BudSite &&
        socketAvailableForGrowth(organism, hubId, slot, cordLength, cellSize)) {
      return slot;
    }
  }
  return -1;
}

// The placenta's build cost: one build step (a cell, a bone and the cord axon), held as
// structural mass (D55): the flat step cost in the placenta; the cord axon and its bone, each
// priced by the cord's length (D143, 2026-11-30: stem::lengthBuildCost, each about 14% of a
// cell's build at the nominal 1.26), in the cord axon.
float cordBuildCost(float cordLength) {
  return 2.0f * stem::lengthBuildCost(cordLength);
}
// The cord's length in a factory's genes (nominal if never set).
float factoryCordLength(const FruitingGenes& factory) {
  return factory.cord.restLength > 0.0f ? factory.cord.restLength
                                        : nominalBoneLength(kWorldCellSize);
}

// The placenta as its factory genes build it (D33): an undifferentiated stem cell with the
// placenta's per-cell genes and socket types, and the plan's junctions on its cord and feed
// sockets (D71, D122). placeBudAt builds this cell; its price is read off it (D128).
SkeletonNode placentaCell(const FruitingGenes& factory) {
  SkeletonNode placenta;
  placenta.neuron = NeuronType::None;  // undifferentiated stem cell
  placenta.alive = true;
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
  // socket its cord ends in and the socket toward the child's first cell, the only cell it feeds
  // (D89; plannedPlacentaSockets). The feed junction carries nothing until that cell exists (an
  // empty junction moves nothing); the feed axon is then seated in it.
  placenta.socketTypes = factory.placenta.cell.socketTypes;
  const PlacentaSockets planned = placentaSocketsOf(factory);
  if (planned.cord < placenta.socketTypes.size()) {
    placenta.socketTypes[planned.cord] = SocketType::Junction;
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

// The most the placenta can cost in whole bytes (each fraction rounded up): what must be there
// before it is built, so the draws of the fractions never decide whether it is built. Its step
// cost, the cord (by its length) and its capacities (D128).
std::uint32_t placentaBuildCeiling(const FruitingGenes& factory, float entropyRate) {
  return kParthenogenesisStepBasalCost +
         static_cast<std::uint32_t>(std::ceil(cordBuildCost(factoryCordLength(factory)))) +
         static_cast<std::uint32_t>(std::ceil(placentaCapacityCost(factory, entropyRate)));
}
// The cord's and the placenta's capacities' structural mass in whole bytes: each cost by
// stochastic rounding (exact mean), on a stream forked from the pass's by the site, the cord's
// draw first (so it is the draw it was before D128), so no other draw of the pass moves.
struct PlacentaMass {
  std::uint32_t cord = 0;
  std::uint32_t capacities = 0;
  // D146: tissue the sac laid down beyond the drawn price (its ceiling's rounding, or a copy that
  // came out cheaper than the body's own factory genes), held by the placenta as structure.
  std::uint32_t surplus = 0;
};
PlacentaMass drawPlacentaMass(const FruitingGenes& factory, const Rng& rng, std::uint32_t cellId,
                              std::uint8_t socket, float entropyRate) {
  Rng costRng = rng.fork((static_cast<std::uint64_t>(cellId) << 8) | socket);
  PlacentaMass mass;
  mass.cord = costRng.roundStochastic(cordBuildCost(factoryCordLength(factory)));
  const float capacities = placentaCapacityCost(factory, entropyRate);
  mass.capacities = capacities > 0.0f ? costRng.roundStochastic(capacities) : 0u;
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

// The bud's own cord, by its axon id (a wire is never identified by its end cells).
NeuralAxon* findCord(Organism& organism, const BudState& bud) {
  NeuralAxon* axon = organism.findNeuralAxonById(bud.cordAxonId);
  if (axon == nullptr || !axon->cord || axon->uncappedNodeId != 0 ||
      axon->srcNodeId != bud.hubNodeId || axon->dstNodeId != bud.placentaNodeId) {
    return nullptr;
  }
  return axon;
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

// The locus the next build step places, in the genome's build order (D33), or nullptr.
const StemLocusSpec* nextStepLocus(const BudState& bud) {
  const auto& order = bud.genome.fruiting.buildOrder;
  return bud.nextStep < order.size() ? genomeLocus(bud.genome, order[bud.nextStep]) : nullptr;
}

std::uint32_t builtNodeForLocus(const BudState& bud, std::uint32_t locusId) {
  const auto& loci = bud.genome.morphology.loci;
  for (std::size_t i = 0; i < loci.size() && i < bud.builtNodeIds.size(); ++i) {
    if (loci[i].nodeId == locusId) {
      return bud.builtNodeIds[i];
    }
  }
  return 0;
}

// Move `units` bytes from one cell's store to another's, as a birth transfer: one hop along a
// wire of `length`, so that wire's hop loss (D86) is lost as entropy on the way.
std::uint32_t birthTransfer(Organism& organism, SkeletonNode& from, std::vector<std::uint8_t>& to,
                            std::uint32_t units, float length, float entropyRate, Rng& rng) {
  const float eta = 1.0f - stem::hopLossRate(length, entropyRate);
  units = std::min<std::uint32_t>(units, static_cast<std::uint32_t>(from.store.size()));
  std::vector<std::uint8_t> payload;
  payload.reserve(units);
  for (std::uint32_t i = 0; i < units; ++i) {
    payload.push_back(from.store.back());
    from.store.pop_back();
  }
  from.ledgerBirthOut += units;
  const std::uint32_t delivered =
      std::min<std::uint32_t>(units, rng.roundStochastic(static_cast<float>(units) * eta));
  organism.ledgerEntropy += units - delivered;
  for (std::uint32_t i = 0; i < delivered; ++i) {
    to.push_back(energonHopCoolByte(payload[i], eta));
  }
  return delivered;
}

// The child's frame (D88, 2026-11-27, Paul: "the child grows back from its mouth"): the turn
// from the parent's link frame to the frame the child's genome is written in. The child's first
// cell hangs off the placenta along the cord, and the child's north (turn 0: its first cell's
// socket 0, the mouth's direction on the kite) points from that cell back to the placenta, so its
// body grows away from the placenta and the parent. One geometric rule from the cord, no gene:
// the cord's bone direction (hub -> placenta, a turn from the parent's frame) turned by pi. Since
// D98 this is the local-frame rule: the placenta counts from its cord, the first cell from the
// placenta (its socket 0 faces it), so the child's genome frame sits at this turn.
float cordLinkTurn(const Organism& organism, const BudState& bud) {
  const NeuralAxon* cord = organism.findNeuralAxonById(bud.cordAxonId);
  return cord != nullptr ? axonBoneLinkTurn(organism, *cord, cord->srcNodeId) : 0.0f;
}

// The direction the child's first cell hangs off the placenta (D122, Paul 2026-11-29: built
// according to the plan): the placenta's planned feed socket as the placenta lies (a turn from the
// parent's link frame). With the gen-0 seed (socket 4 of 8) that is straight along the cord; a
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
    feed = cordLinkTurn(organism, bud);  // nothing is built off a placenta with no feed socket
  }
  return normalizeAngle(feed + kPi);
}

// What the next build step places: the new cell, one bone to the bud (a plan bone to an
// already built cell, else the placenta's feed axon) and the plan's axons between the new cell
// and built cells. The placenta feeds only the cell it attaches to, the first of the build order
// (D89, 2026-11-27): one placenta -> cell feed axon on that step, no return axon, and no feed or
// return axon to any other cell (the child's own axons push the energy on).
struct StepPlan {
  bool valid = false;
  std::uint32_t attachNodeId = 0;
  float restLength = 0.0f;
  // The new cell's bone direction off the attach cell, a turn from the parent's link frame (the
  // world direction is measured at the attach cell when it is placed: frameTurnToWorldDirection).
  // Off a built cell it is the genome's turn in the child's frame plus frameTurn (D88).
  float turn = 0.0f;
  // Placenta attach: the feed axon's bone direction (along its planned socket, D122), a turn from
  // the frame.
  float feedTurn = 0.0f;
  // The child's frame (childFrameTurn): every plan axon's bone is the genome's turned by it.
  float frameTurn = 0.0f;
  struct PlannedAxon {
    const AxonGenes* genes = nullptr;  // nullptr: placenta -> new cell axon (seed genes)
    std::uint32_t srcNodeId = 0;       // 0 in src/dst = the new cell
    std::uint32_t dstNodeId = 0;
    // An unended axon gene of the new cell (D102: no target; it grows to its reach, D99).
    bool unended = false;
    // Its bone's rest length as planned (D84 prices it): the gene; the placenta's feed axon
    // nominal along the cord (D89: it only feeds the first cell, which hangs off the placenta).
    // The build prices the length the axon is actually seated with.
    float length = 0.0f;
  };
  std::vector<PlannedAxon> axons;
  // The plan axon that carries the step's bone (the first on the edge the cell is placed off).
  std::size_t boneCarrier = static_cast<std::size_t>(-1);
  // The most the step can cost in whole bytes (D84: stepAxonCosts rounded up, plus the cell).
  std::uint32_t cost = 0;
  std::uint32_t share = 0;
};

// What each plan axon costs to build (D84), a fraction of bytes, for axon bone lengths
// `lengths`: stem::lengthBuildCost (D143), and the bone carrier the step's bone
// (the plan's rest length) on top. Held as that axon's structural mass once drawn in whole bytes.
std::vector<float> stepAxonCosts(const StepPlan& plan, const std::vector<float>& lengths) {
  std::vector<float> costs(plan.axons.size(), 0.0f);
  for (std::size_t j = 0; j < plan.axons.size() && j < lengths.size(); ++j) {
    costs[j] = stem::lengthBuildCost(lengths[j]);
    if (j == plan.boneCarrier) {
      costs[j] += stem::lengthBuildCost(plan.restLength);
    }
  }
  return costs;
}

// The most a step with these axon costs can take in whole bytes: the cell's flat step cost and
// every axon's cost rounded up. A step is built only when this is there, so whether it is built
// never depends on the draw of the fractions (the mean paid stays exact).
std::uint32_t stepCostCeiling(const std::vector<float>& costs) {
  std::uint32_t total = kParthenogenesisStepBasalCost;
  for (float c : costs) {
    total += static_cast<std::uint32_t>(std::ceil(c));
  }
  return total;
}

StepPlan planNextStep(const Organism& organism, const BudState& bud, float entropyRate) {
  StepPlan plan;
  const StemLocusSpec* next = nextStepLocus(bud);
  if (next == nullptr) {
    return plan;
  }
  const StemLocusSpec& locus = *next;
  plan.frameTurn = childFrameTurn(organism, bud);

  // Where the new cell goes (planBuildAttach, Genome.hpp: the rule the gen-0 factory shares):
  // off the built cell whose plan edge is shortest, along that edge (in the child's frame, D88).
  // With no plan axon to a built cell it hangs off the placenta (the feed axon's bone, D122: its
  // gene's rest length, along the placenta's planned feed socket): the first cell of the build
  // order. A placenta with no planned feed socket builds nothing.
  {
    const BuildAttach attach =
        planBuildAttach(bud.genome, locus.nodeId, [&](std::uint32_t locusId) -> std::uint32_t {
          const std::uint32_t node = builtNodeForLocus(bud, locusId);
          return node != 0 && liveCell(organism.findNode(node)) ? node : 0u;
        });
    if (attach.found) {
      plan.attachNodeId = attach.attachNodeId;
      plan.restLength =
          attach.restLength > 0.0f ? attach.restLength : nominalBoneLength(kWorldCellSize);
      plan.turn = normalizeAngle(attach.turn + plan.frameTurn);
    } else {
      plan.attachNodeId = bud.placentaNodeId;
      plan.restLength = placentaFeedLength(bud.genome);
      if (!feedLinkTurn(organism, bud, plan.turn)) {
        return plan;  // not valid: the plan has no feed bond to hang the cell from
      }
      plan.feedTurn = plan.turn;
    }
  }

  for (const AxonGenes& genes : bud.genome.axons) {
    const bool out = genes.srcLocusId == locus.nodeId;
    const bool in = genes.dstLocusId == locus.nodeId;
    if (out == in) {
      continue;  // unrelated, or a self-loop
    }
    const std::uint32_t other = builtNodeForLocus(bud, out ? genes.dstLocusId : genes.srcLocusId);
    if (other == 0 || !liveCell(organism.findNode(other))) {
      continue;
    }
    StepPlan::PlannedAxon axon;
    axon.genes = &genes;
    axon.srcNodeId = out ? 0 : other;
    axon.dstNodeId = out ? other : 0;
    axon.length =
        genes.boneRestLength >= 0.0f ? genes.boneRestLength : nominalBoneLength(kWorldCellSize);
    plan.axons.push_back(axon);
  }
  // The new cell's unended axon genes (D102): each grows from its socket by ray cast (D99).
  for (const AxonGenes& genes : bud.genome.axons) {
    if (genes.srcLocusId != locus.nodeId || genes.dstLocusId != 0) {
      continue;
    }
    StepPlan::PlannedAxon axon;
    axon.genes = &genes;
    axon.unended = true;
    axon.length =
        genes.boneRestLength >= 0.0f ? genes.boneRestLength : nominalBoneLength(kWorldCellSize);
    plan.axons.push_back(axon);
  }
  if (plan.attachNodeId == bud.placentaNodeId) {
    // The placenta feeds only the child's mouth (D89, 2026-11-27, Paul; supersedes push v2's
    // feed and return axon to every cell, D57): one feed axon (placenta -> cell, the placenta's
    // feed-axon genes) into the cell it attaches to, the first of the build order, whatever its
    // type. It is that cell's bone to the bud: its gene's length along its planned socket (D122;
    // D84 prices that length).
    StepPlan::PlannedAxon feed;  // genes nullptr: the placenta's feed-axon gene
    feed.srcNodeId = bud.placentaNodeId;
    feed.dstNodeId = 0;
    feed.length = plan.restLength;
    plan.axons.push_back(feed);
  }
  for (std::size_t j = 0; j < plan.axons.size(); ++j) {
    if (!plan.axons[j].unended && (plan.axons[j].srcNodeId == plan.attachNodeId ||
                                   plan.axons[j].dstNodeId == plan.attachNodeId)) {
      plan.boneCarrier = j;
      break;
    }
  }

  // One step cost per thing placed (D84): the cell the flat step cost, its bone and each axon
  // by length. The plan's figure is the most it can take; the build prices the seated lengths.
  {
    std::vector<float> lengths;
    for (const StepPlan::PlannedAxon& axon : plan.axons) {
      lengths.push_back(axon.length);
    }
    plan.cost = stepCostCeiling(stepAxonCosts(plan, lengths));
  }
  // The new cell's starting store: its locus's gene (D33), not a fixed endowment split.
  const LocusGenes* genes = genomeLocusGenes(bud.genome, locus.nodeId);
  // Its capacities (D125, D126: sockets, gape, sense, resistance, flagella, registers), priced
  // by size on top of the cell (rounded up here, as the axons).
  {
    const SkeletonNode probe = buildCell(bud.genome, locus, locus.nodeId);
    plan.cost += static_cast<std::uint32_t>(std::ceil(capacity::specialtyBuildCost(
        probe, capacity::plannedRegisterSlots(bud.genome, locus.nodeId, probe), entropyRate)));
  }
  plan.share = genes != nullptr ? static_cast<std::uint32_t>(
                                      std::lround(std::max(0.0f, genes->startingStore)))
                                : 0u;
  // D157 (Paul 2026-11-30): the cell launches with only the tank that holds what arrives, paid by
  // the placenta in this step; the most it can cost is the tank of the whole share (the feed's hop
  // loss leaves less: stem::tankStructure, exact, no draw).
  plan.cost += stem::tankStructure(plan.share);
  plan.valid = true;
  return plan;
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
  child.origin = OrganismOrigin::Birth;
  child.originTick = simTick;
  // Its cells carry the plan they were built from (D53, D123: the bud's, whole; a cell that died
  // in gestation, a bond that grew loose or into another cell stay out of it).

  std::unordered_map<std::uint32_t, std::uint32_t> toLocus;  // parent node id -> locus id
  const auto& loci = bud.genome.morphology.loci;
  const GenomeFrames childFrames = genomeFrames(bud.genome);
  for (std::size_t i = 0; i < loci.size(); ++i) {
    const SkeletonNode* node = parent.findNode(bud.builtNodeIds[i]);
    if (!liveCell(node)) {
      continue;
    }
    SkeletonNode cell = *node;
    cell.id = loci[i].nodeId;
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
    if (axon.cord || axon.uncappedNodeId != 0 || src == toLocus.end() || dst == toLocus.end()) {
      continue;
    }
    NeuralAxon moved = axon;
    moved.srcNodeId = src->second;
    moved.dstNodeId = dst->second;
    // Its muscle gene, passive while attached, is the genome's (any plan axon on the edge).
    moved.boneMuscle = std::any_of(bud.genome.axons.begin(), bud.genome.axons.end(),
                                   [&](const AxonGenes& g) {
                                     return g.srcLocusId == moved.srcNodeId &&
                                            g.dstLocusId == moved.dstNodeId && g.boneMuscle;
                                   });
    child.neuralAxons.push_back(moved);  // keeps its id: each twin stays its own wire
  }
  // Its loose axons (D99: grown in gestation to nothing, or stopped at a surface) go with it, open
  // at an id none of its cells has.
  for (const NeuralAxon& axon : parent.neuralAxons) {
    const auto src = toLocus.find(axon.srcNodeId);
    if (axon.cord || src == toLocus.end() || axon.uncappedNodeId == 0 ||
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
    if (src == nullptr || dst == nullptr || !src->alive || !dst->alive) {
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
// physical room for the placenta one cord length out: GrowthPlacement.hpp, 2026-11-27), and in
// water, the only site condition left. The callers check the cell ceiling. Removed 2026-11-27
// (D65): the "who may fruit" exclusion (stem::cellCanFruit) and the organism-wide checks (no
// unpaid debt in the body, the four-type set outside the buds). The four-type set stays only as
// the newborn's viability floor (D30, releaseBud).
bool budSiteEligible(const Organism& organism, const SkeletonNode& cell, std::uint8_t socket,
                     const BarrenWorld& world, float cellSize, float cordLength) {
  if (!organism.alive || !cell.alive || socket >= socketCount(cell) ||
      cell.socketTypes[socket] != SocketType::BudSite) {
    return false;  // only a bud site builds a placenta (D71)
  }
  if (!socketAvailableForGrowth(organism, cell.id, socket, cordLength, cellSize)) {
    return false;
  }
  return world.isWetWorld(cell.worldX, cell.worldZ, cellSize);
}

// The bud's genome (D53, QA B-1; D123, 2026-11-29): the plan the budding cell carries (the genome
// it was built from), copied with entropy; never a plan read off the body (until 2026-11-29 it was
// extractGenome of the body, so growth outcomes were written back into the germline in about a
// quarter of copies), and not an organism-wide plan (a colony's halves and a grafted cell bud
// their own). A sexual version would recombine two carried plans here, before the copy.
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
    const auto read = std::make_shared<const Genome>(extractGenome(organism, buds));
    for (SkeletonNode& node : organism.nodes) {
      if (node.plan == nullptr && std::find(buds.begin(), buds.end(), node.id) == buds.end()) {
        node.plan = read;
      }
    }
  }
  // The budding cell's own plan (D123), not the organism's: a grafted cell buds its donor's.
  GenomeCopyReport report;
  const Genome& source = *organism.findNode(cellId)->plan;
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

// Build the factory (D33) at `socket` of `hubId` from the bud's genome: the placenta and its cord
// (an axon with its bone) there. The caller checked the site and paid the build cost (the flat
// step cost and `mass.capacities` for the placenta, D128, and `mass.cord` for the cord, D84); the
// placenta starts with `placentaStore` (booked as its birth credit).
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
  // The genome builds its own factory (D33): cord and placenta come from the bud's genome.
  const FruitingGenes& factory = bud.genome.fruiting;
  bud.builtNodeIds.assign(bud.genome.morphology.loci.size(), 0u);

  const float restLength =
      factory.cord.restLength > 0.0f ? factory.cord.restLength : nominalBoneLength(cellSize);
  // One cord length out in the socket's direction at the hub as the hub actually lies (its
  // measured link-to-world turn; before 2026-11-27 the body's world rotation was left out, so a
  // turned body put its placenta off the socket).
  float placentaX = 0.0f;
  float placentaZ = 0.0f;
  socketGrowthSpot(organism, hubId, socket, restLength, placentaX, placentaZ);
  SkeletonNode placenta = placentaCell(factory);
  placenta.id = organism.freshNodeId();
  // Its step cost and its capacities (D128), held as its structural mass (D55).
  stem::bookCellStructure(placenta,
                          kParthenogenesisStepBasalCost + mass.capacities + mass.surplus);  // D146
  placenta.plan = bud.plan;  // built from the bud's plan, it carries it (D123)
  // It counts from its cord (D98): its socket 0 faces the hub, back along the cord, in the bud
  // genome's hand. So the plan's sockets (cord 0, the feed socket its plan gives, D122) are its
  // own whatever bud site the cord leaves, and the feed drive seeded on the feed socket stays on
  // it through any socket-count change (QA M1, M-1).
  const float cordTurn = socketLinkTurn(cellSocketFrame(*hub), socket);
  setCellSocketFrame(placenta,
                     SocketFrame{normalizeAngle(cordTurn + kPi), bud.genome.organism.handedness});
  PlacentaSockets planned;
  plannedPlacentaSockets(bud.genome, planned);
  bud.placentaFeedSocket = planned.feed;
  placenta.stemStoreCapacity = static_cast<std::uint32_t>(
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

  // The cord is an axon with its bone, like any other (2026-11-26): the cord length gene, the
  // socket's direction, passive. Its hub end sits in that socket; it carries what the hub's
  // register drives there (push v2).
  NeuralAxon cord = buildAxon(factory.cord.axon, hubId, placenta.id);
  cord.cord = true;
  cord.boneRestLength = restLength;
  // Along the socket, in the hub's own frame (its own count, D100).
  cord.boneAngle = socketLocalTurn(socket, socketCount(*hub));
  cord.boneMuscle = false;
  cord.srcSocket = socket;
  cord.dstSocket = planned.cord;  // the plan's (kNoSocket: seated at the placenta by addNeuralAxon)
  cord.structuralMass = mass.cord;  // the axon and its bone, priced by the cord's length (D84)

  organism.nodes.push_back(std::move(placenta));
  bud.cordAxonId = organism.addNeuralAxon(cord).id;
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
  const float cordLength = placentaBoneLength(organism);
  const int slot = freeHubSocket(organism, computer.id, organism.fruiting.cord.exitSocket,
                                 cordLength, cellSize);
  return slot >= 0 && budSiteEligible(organism, computer, static_cast<std::uint8_t>(slot), world,
                                      cellSize, cordLength);
}

bool initiateBud(Organism& organism, std::uint32_t computerId, float cellSize,
                 std::uint64_t simTick, float entropyRate, Rng& rng,
                 const ParthenogenesisPassOptions& options) {
  SkeletonNode* hub = organism.findNode(computerId);
  if (!liveCell(hub) || organism.nodes.size() + 1 >= kOrganismCellCeiling) {
    return false;
  }
  // The cord binds to the first bud site available for growth from the body's exit-socket gene
  // upward, judged with the body's cord length, as a sac is (2026-11-27 (e): picked before the
  // copy, so the copy knows where the placenta will be; before, it was picked after the copy with
  // the bud genome's exit-socket gene). The bud genome's own cord length is checked after.
  const int slot = freeHubSocket(organism, computerId, organism.fruiting.cord.exitSocket,
                                 placentaBoneLength(organism), cellSize);
  if (slot < 0) {
    return false;
  }
  bool unseated = false;
  Genome genome = budGenome(organism, computerId, entropyRate, rng, options,
                            PlacentaPlan{true, static_cast<std::uint8_t>(slot)}, unseated);
  if (genome.morphology.loci.empty()) {
    return false;
  }
  const float cordLength = genome.fruiting.cord.restLength > 0.0f
                               ? genome.fruiting.cord.restLength
                               : nominalBoneLength(cellSize);
  if (!socketAvailableForGrowth(organism, computerId, static_cast<std::uint8_t>(slot), cordLength,
                                cellSize)) {
    return false;
  }
  // Test-only start: the hub pays the build cost directly, held as structural mass (D55), priced
  // by the bud genome's cord length (D84) and its placenta's capacities (D128); the most it can
  // cost must be there.
  if (hub->store.size() < placentaBuildCeiling(genome.fruiting, entropyRate)) {
    return false;
  }
  const PlacentaMass mass =
      drawPlacentaMass(genome.fruiting, rng, computerId, static_cast<std::uint8_t>(slot),
                       entropyRate);
  if (!stem::tryBuildFromCell(organism, *hub,
                              kParthenogenesisStepBasalCost + mass.cord + mass.capacities)) {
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
  // its cord length; D128: its capacities) must be in the sac, as tissue laid down and loose bytes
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
  // The placenta grows on the bud genome's own cord length (a copy of the body's, jittered):
  // there must be room for it at that length too, or the sac waits.
  const float cordLength = genome.fruiting.cord.restLength > 0.0f
                               ? genome.fruiting.cord.restLength
                               : nominalBoneLength(cellSize);
  if (!socketAvailableForGrowth(organism, sac.cellId, sac.socket, cordLength, cellSize)) {
    return false;
  }
  // Priced by that cord length (D84) and the placenta's capacities (D128): the most it can cost
  // must be in the sac (tissue and loose bytes, D146).
  if (held < placentaBuildCeiling(genome.fruiting, entropyRate)) {
    return false;
  }
  PlacentaMass mass =
      drawPlacentaMass(genome.fruiting, rng, sac.cellId, sac.socket, entropyRate);
  const std::uint64_t buildCost = kParthenogenesisStepBasalCost + mass.cord + mass.capacities;
  // D146: the tissue the sac laid down is the placenta and its cord; loose bytes make up any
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

// --- 2. Cord ----------------------------------------------------------------------------------
// The cord has no pump of its own (push v2): it is an outbound axon of the hub in the hub's
// socket, and carries the hub's drive on that socket x its bandwidth in stem::push, like any axon.

// --- 3. Provisioning and build --------------------------------------------------------------

std::uint32_t nextBuildStepNeed(const Organism& organism, const BudState& bud,
                                float entropyRate) {
  const StepPlan plan = planNextStep(organism, bud, entropyRate);
  return plan.valid ? plan.cost + plan.share : 0;
}

bool tryBuildStep(Organism& organism, std::size_t budIndex, float entropyRate, Rng& rng,
                  bool* blocked) {
  if (blocked != nullptr) {
    *blocked = false;
  }
  if (budIndex >= organism.buds.size()) {
    return false;
  }
  BudState& bud = organism.buds[budIndex];
  SkeletonNode* placenta = organism.findNode(bud.placentaNodeId);
  if (!liveCell(placenta)) {
    return false;
  }
  const StepPlan plan = planNextStep(organism, bud, entropyRate);
  if (!plan.valid || placenta->store.size() < plan.cost + plan.share ||
      organism.nodes.size() + 1 >= kOrganismCellCeiling ||
      organism.neuralAxons.size() + plan.axons.size() > kOrganismAxonCeiling) {
    return false;
  }
  const SkeletonNode* attach = organism.findNode(plan.attachNodeId);
  if (!liveCell(attach)) {
    return false;
  }

  const StemLocusSpec& locus = *nextStepLocus(bud);
  const std::size_t index = locusIndex(bud.genome, locus.nodeId);
  if (index >= bud.builtNodeIds.size()) {
    return false;
  }
  // Where the plan puts it: one rest length off the attach cell along the plan's direction, at
  // the attach cell as it actually lies.
  const float direction = frameTurnToWorldDirection(organism, attach->id, plan.turn);
  const float cellX = attach->worldX + std::sin(direction) * plan.restLength;
  const float cellZ = attach->worldZ + std::cos(direction) * plan.restLength;
  const float cellY = attach->worldY;
  const std::uint32_t cellId = organism.freshNodeId();
  const std::uint32_t placentaId = bud.placentaNodeId;

  // The cell's bones are its axons (2026-11-26): each plan axon carries its bone genes, written in
  // its source cell's frame (D98: built as they are; the cells carry the child's frame, D88); the
  // placenta's feed axon has the placenta -> first-cell bone
  // (nominal, along the cord; not genes). In the parent's body they are passive, as the bud's
  // bones were: the plan's muscles are built at birth (makeChild reads them from the genome), and
  // a colony's child stays passive. The step's cost is held as structural mass (D55): the flat
  // step cost in the cell, each axon's length-priced cost in that axon, and the bone's in the
  // first axon on the edge the cell is placed off (bones are axons; D84).
  //
  // One plan axon as it is about to be placed in `target` (which holds the new cell): its genes,
  // its ends, its sockets (the feed axon's seated where it lands), not yet grown.
  const auto plannedAxon = [&](const Organism& target, std::size_t j) {
    const StepPlan::PlannedAxon& planned = plan.axons[j];
    const std::uint32_t src = planned.srcNodeId != 0 ? planned.srcNodeId : cellId;
    const std::uint32_t dst =
        planned.unended ? 0u : (planned.dstNodeId != 0 ? planned.dstNodeId : cellId);
    // A plan axon carries its genes; the placenta's feed axon the placenta's feed-axon gene.
    NeuralAxon axon = buildAxon(
        planned.genes != nullptr ? *planned.genes : bud.genome.fruiting.placenta.feedAxon, src,
        dst);
    if (planned.genes == nullptr) {
      // The feed axon (D122): its bone is its gene's rest length along its planned socket, in the
      // placenta's own count (placenta -> cell); its sockets are seated below.
      axon.srcSocket = kNoSocket;
      axon.dstSocket = kNoSocket;
      axon.boneRestLength = plan.restLength;
      axon.boneAngle = 0.0f;
      if (const SkeletonNode* p = target.findNode(placentaId)) {
        axon.boneAngle = socketLocalTurn(bud.placentaFeedSocket, socketCount(*p));
      }
    }
    // A plan axon's bone is written in its source cell's frame (D98): it is built as it is.
    axon.boneMuscle = false;
    if (planned.genes == nullptr) {
      // The feed axon's sockets (build plans, D71). At the placenta: the plan's feed socket, a
      // junction since the placenta was built. At the new cell: the free socket nearest the
      // bone in the child's frame (D88: the socket facing the placenta, socket 0 on the kite's
      // M), where free also leaves out every socket the cell's own planned bonds will occupy
      // (junctions kept for neighbours not built yet), ties along its count (D98). An axon
      // in a socket carries flow whatever the socket's type (D71).
      const std::uint8_t plannedSocket = bud.placentaFeedSocket;
      bool heldByOther = false;
      const SkeletonNode* built = target.findNode(cellId);
      const SkeletonNode* placentaCell = target.findNode(placentaId);
      const LocusGenes* cellGenes = genomeLocusGenes(bud.genome, locus.nodeId);
      const std::size_t cellCount = built != nullptr      ? socketCount(*built)
                                    : cellGenes != nullptr ? socketCount(*cellGenes)
                                                           : kRegisterSocketCount;
      SocketMask cellTaken(cellCount, false);
      for (const NeuralAxon& a : target.neuralAxons) {
        if (a.srcNodeId == placentaId && a.dstNodeId != dst && a.srcSocket == plannedSocket) {
          heldByOther = true;
        }
        if (a.dstNodeId == placentaId && a.srcNodeId != dst && a.dstSocket == plannedSocket) {
          heldByOther = true;
        }
        if (a.srcNodeId == cellId && a.srcSocket < cellCount) {
          cellTaken[a.srcSocket] = true;
        }
        if (a.dstNodeId == cellId && a.dstSocket < cellCount) {
          cellTaken[a.dstSocket] = true;
        }
      }
      if (placentaCell != nullptr && plannedSocket < socketCount(*placentaCell) && !heldByOther) {
        axon.srcSocket = plannedSocket;
      }
      for (const AxonGenes& g : bud.genome.axons) {
        if (g.srcLocusId == g.dstLocusId) {
          continue;
        }
        if (g.srcLocusId == locus.nodeId && g.srcSocket < cellCount) {
          cellTaken[g.srcSocket] = true;
        }
        if (g.dstLocusId == locus.nodeId && g.dstSocket < cellCount) {
          cellTaken[g.dstSocket] = true;
        }
      }
      axon.dstSocket = nearestFreeSocket(
          built != nullptr ? linkToLocalTurn(cellSocketFrame(*built),
                                             axonBoneLinkTurn(target, axon, cellId))
                           : 0.0f,
          cellCount, &cellTaken);
    }
    return axon;
  };
  // The axons on the attachment pair are the cell's seat (D67 stands for the cell itself: its
  // bone to the cell it is placed off); every other axon grows by ray cast (D99).
  const auto onSeat = [&](std::size_t j) {
    const StepPlan::PlannedAxon& planned = plan.axons[j];
    return !planned.unended &&
           (planned.srcNodeId == plan.attachNodeId || planned.dstNodeId == plan.attachNodeId);
  };
  // Add a placed axon to `target`; the feed axon makes its placenta socket a junction.
  const auto addPlaced = [&](Organism& target, std::size_t j, NeuralAxon axon) {
    const NeuralAxon& added = target.addNeuralAxon(std::move(axon));
    if (plan.axons[j].genes == nullptr) {
      // A socket of the placenta toward a cell it builds is a junction (build plans).
      if (SkeletonNode* p = target.findNode(placentaId)) {
        const std::uint8_t at = axonEndSocket(added, placentaId);
        if (at < p->socketTypes.size()) {
          p->socketTypes[at] = SocketType::Junction;
        }
      }
    }
    target.kinematicsSkeletonScratchValid_ = false;
    return added;
  };

  // Its register is indexed by its own sockets (push v2), so it needs no re-keying; its plan
  // axons carry their sockets from the genome.
  SkeletonNode cell = buildCell(bud.genome, locus, cellId);
  // Its frame (D98): the genome's frame of its locus, in the child's frame (D88).
  {
    const SocketFrame genomeFrame =
        locusSocketFrame(bud.genome, genomeFrames(bud.genome), locus.nodeId);
    setCellSocketFrame(cell, SocketFrame{normalizeAngle(plan.frameTurn + genomeFrame.turn),
                                         genomeFrame.hand});
  }
  cell.worldX = cellX;
  cell.worldZ = cellZ;
  cell.worldY = cellY;
  cell.plan = bud.plan;  // a cell built by a placenta carries its bud's plan (D123)

  // Room (GrowthPlacement.hpp) for the cell itself (D67): the cell and its seat (its bones to
  // the cell it is placed off) in place, against every collider of the body as it is. With no
  // room the step waits until the spot clears; nothing is paid. Then, on the same trial, every
  // other axon grows by ray cast (D99, AxonGrowth.hpp) in plan order: its target, another cell
  // with a facing junction, or a loose axon. The step is priced on the lengths the axons are
  // placed with (D84: a bond as planned its rest length gene, a bond to another cell its seated
  // length, a loose axon the length it grew; a feed axon off a built cell is seated where the
  // cells are). Until 2026-11-28 every plan bone was put in place as planned and the step waited
  // while any of them overlapped anything.
  std::vector<NeuralAxon> placed(plan.axons.size());
  std::vector<float> seatedLengths(plan.axons.size(), 0.0f);
  float feedLength = nominalBoneLength(kWorldCellSize);
  {
    Organism trial = organism;
    trial.nodes.push_back(cell);
    trial.kinematicsSkeletonScratchValid_ = false;
    for (std::size_t j = 0; j < plan.axons.size(); ++j) {
      if (onSeat(j)) {
        placed[j] = addPlaced(trial, j, plannedAxon(trial, j));
      }
    }
    if (!newCellClear(trial, cellId, kWorldCellSize)) {
      if (blocked != nullptr) {
        *blocked = true;
      }
      return false;
    }
    for (std::size_t j = 0; j < plan.axons.size(); ++j) {
      if (!onSeat(j)) {
        NeuralAxon axon = plannedAxon(trial, j);
        if (axon.srcNodeId != axon.dstNodeId) {
          growAxon(trial, axon, kWorldCellSize);
        }
        placed[j] = addPlaced(trial, j, std::move(axon));
      }
    }
    for (std::size_t j = 0; j < plan.axons.size(); ++j) {
      seatedLengths[j] = stem::axonBoneLength(placed[j]);
      if (plan.axons[j].genes == nullptr && placed[j].srcNodeId == placentaId) {
        feedLength = seatedLengths[j];  // the birth transfer's wire
      }
    }
  }
  const std::vector<float> axonCosts = stepAxonCosts(plan, seatedLengths);
  // Its capacities (D125, D126; D112's gape among them): kParthenogenesisStepBasalCost x their
  // size (capacity::specialtySize, the register the plan wires), on top of the cell's own step
  // cost.
  const float capacityCost = capacity::specialtyBuildCost(
      cell, capacity::plannedRegisterSlots(bud.genome, locus.nodeId, cell), entropyRate);
  // D157: the most the tank that holds its starting store can cost (exact, no draw).
  const std::uint32_t tankMass = stem::tankStructure(plan.share);
  if (placenta->store.size() < stepCostCeiling(axonCosts) +
                                   static_cast<std::uint32_t>(std::ceil(capacityCost)) + tankMass +
                                   plan.share) {
    return false;
  }
  // Whole bytes by stochastic rounding (exact mean), on a stream forked from the pass's by the
  // new cell, so no other draw of the pass moves.
  std::vector<std::uint32_t> masses(axonCosts.size(), 0u);
  std::uint32_t cost = kParthenogenesisStepBasalCost;
  std::uint32_t capacityMass = 0;
  {
    Rng costRng = rng.fork(cellId);
    for (std::size_t j = 0; j < axonCosts.size(); ++j) {
      masses[j] = costRng.roundStochastic(axonCosts[j]);
      cost += masses[j];
    }
    // The capacities last on the same stream (no axon's draw moved), where the gape was drawn.
    capacityMass = capacityCost > 0.0f ? costRng.roundStochastic(capacityCost) : 0u;
    cost += capacityMass;
  }

  stem::tryBuildFromCell(organism, *placenta, cost);
  // The cell and its capacities (D125), held as its structural mass (D55).
  stem::bookCellStructure(cell, kParthenogenesisStepBasalCost + capacityMass);
  cell.ledgerBirthIn =
      birthTransfer(organism, *placenta, cell.store, plan.share, feedLength, entropyRate, rng);
  // Its tank (D157, Paul 2026-11-30): only what it holds at launch (its starting store as it
  // arrived), nothing built for the empty part; the placenta pays it in this step (at most
  // tankMass, which the check above left in its store), held as the cell's structure.
  {
    const std::uint32_t tankPaid = stem::tankStructure(cell.store.size());
    stem::tryBuildFromCell(organism, *placenta, tankPaid);
    stem::growTankTo(cell, cell.store.size());
  }
  cell.storeBytesPriorTick = cell.store.size();
  // The step as the trial grew it, in plan order (each axon a fresh id of this body; its
  // structural mass the cost it was priced at).
  organism.nodes.push_back(std::move(cell));
  for (std::size_t j = 0; j < plan.axons.size(); ++j) {
    NeuralAxon axon = placed[j];
    axon.id = 0;
    axon.structuralMass = masses[j];  // the bone carrier's has the bone
    addPlaced(organism, j, std::move(axon));
  }
  organism.kinematicsSkeletonScratchValid_ = false;
  BudState& built = organism.buds[budIndex];
  built.builtNodeIds[index] = cellId;
  ++built.nextStep;
  return true;
}

// --- 4./5. Abscission and release -----------------------------------------------------------

BudReleaseResult releaseBud(Organism& parent, std::size_t budIndex, std::vector<Organism>& newborns,
                            EnergonField& field, const BarrenWorld& world, float cellSize,
                            float heightScale, std::uint64_t simTick,
                            std::uint32_t& nextOrganismId, Rng& rng, Rng* tissueRng) {
  const float entropyRate = world.entropyRate();  // the world's (D138)
  BudReleaseResult result;
  // Structural mass released here draws on its own stream when the pass gives one, so the bud's
  // own draws (heading, cut) are those it had before structure was booked.
  Rng& tissue = tissueRng != nullptr ? *tissueRng : rng;
  if (budIndex >= parent.buds.size()) {
    return result;
  }
  const BudState bud = parent.buds[budIndex];
  parent.buds.erase(parent.buds.begin() + static_cast<std::ptrdiff_t>(budIndex));

  std::unordered_set<std::uint32_t> budCells;
  for (std::uint32_t id : bud.builtNodeIds) {
    if (id != 0) {
      budCells.insert(id);
    }
  }
  const bool planComplete = budPlanComplete(bud);
  const bool placentaAlive = liveCell(parent.findNode(bud.placentaNodeId));
  // Viability: an executed plan and the four-type set. Nothing else.
  const bool viable = planComplete && placentaAlive && hasFourTypes(parent, &budCells, nullptr);

  if (viable) {
    Organism child = makeChild(parent, bud, nextOrganismId, simTick, entropyRate, rng);
    // The cut between the parent and the placenta: passive, fails at the world entropy rate.
    result.cutFailed = rng.chance(abscissionFailRate(entropyRate));
    if (result.cutFailed) {
      // Failed cut: a colony (2026-11-26, Paul; supersedes D28's dead-placenta outcome). Nothing
      // is released. The placenta stays alive as living tissue, the cord stays a one-way
      // cord, and the complete child stays bonded to the parent through the placenta: the body
      // now carries both CAMP sets plus the placenta. Only the bud's bookkeeping ends, so either
      // computer can fruit again; the cord keeps carrying the hub's drive on its socket (push
      // v2), and a placenta that dies later is reabsorbed (D45) by
      // reabsorbDeadColonyPlacentas.
      result.colony = true;
      parent.kinematicsSkeletonScratchValid_ = false;
      return result;
    }
    result.born = true;
    result.childId = child.id;
    ++nextOrganismId;
    // Abscission continuity: the child's cells stay exactly where the bud's cells were. Its
    // genome frame (linkFrameYaw, the jittered heading makeChild drew) only orients the plan;
    // its root yaw and joint state are measured from the pose it has, bent or straight, and
    // whatever bend it carries relaxes under the ordinary joint physics. No re-layout.
    child.adoptKinematicStateFromWorldPose(world, cellSize, heightScale);
    child.landAdjacent =
        organismLandAdjacent(world, child.rootWorldX(), child.rootWorldZ(), cellSize);
    newborns.push_back(std::move(child));
    parent.offspringSpawnedCount += 1;
    parent.lastParthenogenesisSpawned = true;
    parent.lastParthenogenesisSuccessTick = simTick;
    parent.parthenogenesisCelebrationStartTick = simTick;
    parent.parthenogenesisBirthHeading = parent.heading;
  } else {
    // Not born: the bud dies attached, by the ordinary death path (D35: each dying cell first
    // passes its store to its live neighbours, the rest bursts into the field). The bud's cells
    // die together (their live neighbour is the placenta), then the placenta, still on its cord
    // (its live neighbour is the hub). The cut below then only removes a dead placenta.
    std::vector<std::uint32_t> dying(budCells.begin(), budCells.end());
    std::sort(dying.begin(), dying.end());
    stem::killCells(parent, dying, field, entropyRate, rng);
    if (SkeletonNode* placenta = parent.findNode(bud.placentaNodeId); liveCell(placenta)) {
      stem::killCell(parent, *placenta, field, entropyRate, rng);
    }
  }
  // The bud's cells (moved or dead) leave the parent with every axon and bone on them, including
  // the placenta's joins to the bud. No bud cell id is left behind. What moved to the child (its
  // live cells and the axons between them) keeps its structural mass; the rest is released.
  {
    const auto movedCell = [&](const SkeletonNode& node) { return result.born && node.alive; };
    const auto movedAxon = [&](const NeuralAxon& axon) {
      const SkeletonNode* src = parent.findNode(axon.srcNodeId);
      const SkeletonNode* dst = parent.findNode(axon.dstNodeId);
      // A loose axon of a bud cell (D99) moves with its cell (makeChild).
      const bool loose = axon.uncappedNodeId != 0 && axon.uncappedNodeId == axon.dstNodeId &&
                         budCells.count(axon.srcNodeId) != 0 && liveCell(src) &&
                         axonHasFreeTip(parent, axon);
      return result.born && !axon.cord &&
             (loose || (axon.uncappedNodeId == 0 && budCells.count(axon.srcNodeId) != 0 &&
                        budCells.count(axon.dstNodeId) != 0 && liveCell(src) && liveCell(dst)));
    };
    releaseRemovedTissue(parent, budCells, movedCell, movedAxon, field, entropyRate, tissue);
  }
  eraseNodesAndEdges(parent, budCells);

  // The cut between the parent and the placenta: passive, fails at the world entropy rate (a
  // viable bud drew it above). With no live child the outcome is the same either way.
  if (!viable) {
    result.cutFailed = rng.chance(abscissionFailRate(entropyRate));
  }
  std::unordered_set<std::uint32_t> placentaOnly{bud.placentaNodeId};
  if (viable || !result.cutFailed) {
    // Clean cut: cord and cord bone go first, then the placenta dies cut free (no live
    // neighbour, so its whole store bursts into the field as food).
    for (NeuralAxon& axon : parent.neuralAxons) {
      if (axon.srcNodeId == bud.placentaNodeId || axon.dstNodeId == bud.placentaNodeId) {
        stem::releaseAxonStructure(parent, axon, field, entropyRate, tissue);
      }
    }
    parent.neuralAxons.erase(
        std::remove_if(parent.neuralAxons.begin(), parent.neuralAxons.end(),
                       [&](const NeuralAxon& axon) {
                         return axon.srcNodeId == bud.placentaNodeId ||
                                axon.dstNodeId == bud.placentaNodeId;
                       }),
        parent.neuralAxons.end());
    if (SkeletonNode* placenta = parent.findNode(bud.placentaNodeId); liveCell(placenta)) {
      stem::killCell(parent, *placenta, field, entropyRate, rng);
    }
  }
  // No dead placenta is left on the parent (D45): the host reabsorbs it (node, cord bone and
  // cord axon are removed), so the socket is free again and no open end remains. A placenta that
  // died before this call (starved, or killed above with a non-viable bud) already passed what
  // it could up the cord (D35 death recycling) when it died. Its structural mass and its cord's
  // go into the water (D55).
  releaseRemovedTissue(parent, placentaOnly, field, entropyRate, tissue);
  eraseNodesAndEdges(parent, placentaOnly);
  parent.kinematicsSkeletonScratchValid_ = false;
  return result;
}

// --- Colonies (failed cuts) -----------------------------------------------------------------

bool cordInBud(const Organism& organism, const NeuralAxon& axon) {
  return std::any_of(organism.buds.begin(), organism.buds.end(),
                     [&](const BudState& bud) { return bud.cordAxonId == axon.id; });
}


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

int reabsorbDeadColonyPlacentas(Organism& organism, std::vector<Organism>& newborns,
                                const BarrenWorld& world, float cellSize, float heightScale,
                                std::uint64_t simTick, std::uint32_t& nextOrganismId,
                                EnergonField& field, Rng& rng, EndedOrganismBooks& ended) {
  const float entropyRate = world.entropyRate();  // the world's (D138)
  // A colony placenta: an undifferentiated cell at the end of a cord that is no bud's. Dead, it
  // already passed what it could to its live neighbours (D35) when it died; the host now removes
  // it with its bones and axons (D45).
  std::unordered_set<std::uint32_t> dead;
  for (const NeuralAxon& axon : organism.neuralAxons) {
    if (!axon.cord || cordInBud(organism, axon)) {
      continue;
    }
    const SkeletonNode* placenta = organism.findNode(axon.dstNodeId);
    if (placenta != nullptr && !placenta->alive && placenta->neuron == NeuronType::None) {
      dead.insert(placenta->id);
    }
  }
  if (dead.empty()) {
    return 0;
  }
  releaseRemovedTissue(organism, dead, field, entropyRate, rng);
  eraseNodesAndEdges(organism, dead);
  // The placenta held the two bodies together.
  const int split = splitBodyIntoPieces(organism, newborns, world, cellSize, heightScale, simTick,
                                        nextOrganismId, field, rng, ended,
                                        OrganismOrigin::ColonySeparation);
  organism.kinematicStateStale_ = true;
  assignRootAndComputer(organism);
  organism.kinematicsSkeletonScratchValid_ = false;
  return split;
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
      // the bud dies, D99): the bud is released unborn (its cells and placenta die).
      if (!liveCell(organism.findNode(bud.placentaNodeId)) || bud.unseatedCell) {
        const BudReleaseResult released = releaseBud(organism, b, newborns, field, world, cellSize,
                                                     heightScale, simTick, nextOrganismId, rng,
                                                     &tissueRng);
        ++report.budsReleased;
        report.failedCuts += released.cutFailed ? 1 : 0;
        continue;
      }
      bool stepBlocked = false;
      report.buildSteps += tryBuildStep(organism, b, entropyRate, rng, &stepBlocked) ? 1 : 0;
      report.buildStepsBlocked += stepBlocked ? 1 : 0;
      if (budPlanComplete(organism.buds[b])) {
        const BudReleaseResult released = releaseBud(organism, b, newborns, field, world, cellSize,
                                                     heightScale, simTick, nextOrganismId, rng,
                                                     &tissueRng);
        report.births += released.born ? 1 : 0;
        report.colonies += released.colony ? 1 : 0;
        report.budsReleased += released.born || released.colony ? 0 : 1;
        report.failedCuts += released.cutFailed ? 1 : 0;
        continue;
      }
      ++b;
    }
    if (!organism.alive) {
      continue;
    }
    // Colonies (failed cuts): a dead colony placenta is reabsorbed and, if that leaves the body
    // in pieces, each piece without the root leaves as an organism.
    report.coloniesSplit += reabsorbDeadColonyPlacentas(organism, newborns, world, cellSize,
                                                        heightScale, simTick, nextOrganismId,
                                                        field, tissueRng, report.endedBooks);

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
      if (axon.cord) {
        report.cordBytes += axon.lastCarriedBytes;  // carried by this tick's push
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
    report.axonsPruned += stem::pruneAxons(organism, field, entropyRate, rng);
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
                                                report.endedBooks);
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
