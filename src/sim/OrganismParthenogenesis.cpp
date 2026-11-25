#include "sim/OrganismParthenogenesis.hpp"

#include "sim/BarrenWorld.hpp"
#include "sim/Capacities.hpp"
#include "sim/CampTopology.hpp"
#include "sim/CellConstants.hpp"
#include "sim/Chaos.hpp"
#include "sim/Energon.hpp"
#include "sim/EnergonInformation.hpp"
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

std::uint32_t maxNodeId(const Organism& organism) {
  std::uint32_t maxId = 0;
  for (const SkeletonNode& node : organism.nodes) {
    maxId = std::max(maxId, node.id);
  }
  return maxId;
}

bool liveCell(const SkeletonNode* node) { return node != nullptr && node->alive; }

// A free socket on the hub, judged in the body frame the bones were written in (judging it by the
// current heading would let a turning body free its sockets).
int freeHubSocket(const Organism& organism, std::uint32_t hubId) {
  for (std::uint8_t slot = 0; slot < kWorldHubSocketCount; ++slot) {
    bool taken = false;
    for (const SkeletonLink& link : organism.links) {
      if (link.parentNodeId == hubId &&
          inferStemHubSlotFromAngle(organism.linkFrameYaw, link.jointAngle) == slot) {
        taken = true;
        break;
      }
    }
    if (!taken) {
      return slot;
    }
  }
  return -1;
}

// Four-type set among a set of live cells.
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

bool hasUnpaidDebt(const Organism& organism) {
  for (const SkeletonNode& node : organism.nodes) {
    if (node.alive && node.debtBytes > 0) {
      return true;
    }
  }
  for (const NeuralAxon& axon : organism.neuralAxons) {
    if (axon.upkeepDebtBytes > 0) {
      return true;
    }
  }
  return false;
}

NeuralAxon* findCord(Organism& organism, const BudState& bud) {
  for (NeuralAxon& axon : organism.neuralAxons) {
    if (axon.cord && axon.srcNodeId == bud.hubNodeId && axon.dstNodeId == bud.placentaNodeId &&
        axon.uncappedNodeId == 0) {
      return &axon;
    }
  }
  return nullptr;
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

// Move `units` bytes from one cell's store to another's, as a birth transfer: one conversion,
// so the world entropy rate is lost as heat on the way.
std::uint32_t birthTransfer(Organism& organism, SkeletonNode& from, std::vector<std::uint8_t>& to,
                            std::uint32_t units, Rng& rng) {
  units = std::min<std::uint32_t>(units, static_cast<std::uint32_t>(from.store.size()));
  std::vector<std::uint8_t> payload;
  payload.reserve(units);
  for (std::uint32_t i = 0; i < units; ++i) {
    payload.push_back(from.store.back());
    from.store.pop_back();
  }
  from.ledgerBirthOut += units;
  const std::uint32_t delivered =
      std::min<std::uint32_t>(units, rng.roundStochastic(static_cast<float>(units) * kAxonHopEta));
  organism.ledgerHeat += units - delivered;
  for (std::uint32_t i = 0; i < delivered; ++i) {
    to.push_back(energonHopCoolByte(payload[i], kAxonHopEta));
  }
  return delivered;
}

// What the next build step places: the new cell, one bone to the bud (a plan bone to an
// already built cell, else a bone to the placenta) and the plan's axons between the new cell and
// built cells (plus one placenta -> cell axon if no built cell feeds it).
struct StepPlan {
  bool valid = false;
  std::uint32_t attachNodeId = 0;
  float restLength = 0.0f;
  float jointAngle = 0.0f;
  struct PlannedAxon {
    const AxonGenes* genes = nullptr;  // nullptr: placenta -> new cell axon (seed genes)
    std::uint32_t srcNodeId = 0;       // 0 in src/dst = the new cell
    std::uint32_t dstNodeId = 0;
  };
  std::vector<PlannedAxon> axons;
  std::uint32_t cost = 0;
  std::uint32_t share = 0;
};

StepPlan planNextStep(const Organism& organism, const BudState& bud) {
  StepPlan plan;
  const auto& loci = bud.genome.morphology.loci;
  if (bud.nextLocus >= loci.size()) {
    return plan;
  }
  const StemLocusSpec& locus = loci[bud.nextLocus];
  const float frame = organism.linkFrameYaw;

  // One bone, to the first built cell the plan joins this locus to (oriented outward from the
  // bud so the body stays a tree while attached).
  bool attached = false;
  for (const StemChainRecord& c : bud.genome.morphology.chains) {
    if (attached) {
      break;
    }
    const bool asChild = c.childNodeId == locus.nodeId;
    const bool asParent = c.parentNodeId == locus.nodeId;
    if (!asChild && !asParent) {
      continue;
    }
    const std::uint32_t other = builtNodeForLocus(bud, asChild ? c.parentNodeId : c.childNodeId);
    if (other == 0 || !liveCell(organism.findNode(other))) {
      continue;
    }
    plan.attachNodeId = other;
    plan.restLength = c.restLength > 0.0f ? c.restLength : nominalBoneLength(kWorldCellSize);
    plan.jointAngle = normalizeAngle(frame + c.segmentAngleOffset + (asChild ? 0.0f : kPi));
    attached = true;
  }
  for (const StemBindRecord& b : bud.genome.morphology.binds) {
    if (attached) {
      break;
    }
    const bool asChild = b.peripheralNodeId == locus.nodeId;
    const bool asParent = b.hubNodeId == locus.nodeId;
    if (!asChild && !asParent) {
      continue;
    }
    const std::uint32_t other = builtNodeForLocus(bud, asChild ? b.hubNodeId : b.peripheralNodeId);
    if (other == 0 || !liveCell(organism.findNode(other))) {
      continue;
    }
    plan.attachNodeId = other;
    plan.restLength = b.restLength > 0.0f ? b.restLength : nominalBoneLength(kWorldCellSize);
    plan.jointAngle = normalizeAngle(hubSocketAngleRad(frame, b.hubSlot) + (asChild ? 0.0f : kPi));
    attached = true;
  }
  if (!attached) {
    const SkeletonLink* cordBone = nullptr;
    for (const SkeletonLink& link : organism.links) {
      if (link.parentNodeId == bud.hubNodeId && link.childNodeId == bud.placentaNodeId) {
        cordBone = &link;
        break;
      }
    }
    plan.attachNodeId = bud.placentaNodeId;
    plan.restLength = nominalBoneLength(kWorldCellSize);
    plan.jointAngle = cordBone != nullptr ? cordBone->jointAngle : frame;
  }

  bool fedByBud = false;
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
    plan.axons.push_back(axon);
    fedByBud = fedByBud || in;
  }
  if (!fedByBud) {
    StepPlan::PlannedAxon axon;
    axon.srcNodeId = bud.placentaNodeId;
    axon.dstNodeId = 0;
    plan.axons.push_back(axon);
  }

  // One step cost per thing placed: the cell, its bone, each axon.
  plan.cost = kParthenogenesisStepBasalCost * static_cast<std::uint32_t>(2 + plan.axons.size());
  plan.share = bud.nextLocus < bud.startingShare.size() ? bud.startingShare[bud.nextLocus] : 0;
  plan.valid = true;
  return plan;
}

std::int64_t organismEnergy(const Organism& organism) {
  std::int64_t total = static_cast<std::int64_t>(organism.ledgerHeat) +
                       static_cast<std::int64_t>(organism.ledgerReleasedToField);
  for (const SkeletonNode& node : organism.nodes) {
    total += static_cast<std::int64_t>(node.store.size());
  }
  return total;
}

void eraseNodesAndEdges(Organism& organism, const std::unordered_set<std::uint32_t>& ids) {
  organism.neuralAxons.erase(
      std::remove_if(organism.neuralAxons.begin(), organism.neuralAxons.end(),
                     [&](const NeuralAxon& axon) {
                       return ids.count(axon.srcNodeId) != 0 || ids.count(axon.dstNodeId) != 0;
                     }),
      organism.neuralAxons.end());
  organism.links.erase(std::remove_if(organism.links.begin(), organism.links.end(),
                                      [&](const SkeletonLink& link) {
                                        return ids.count(link.parentNodeId) != 0 ||
                                               ids.count(link.childNodeId) != 0;
                                      }),
                       organism.links.end());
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
}

// The child: its live cells (with their stores, under their locus ids), the plan's bones among
// them, the bud's axons among them, its own genes and root.
Organism makeChild(const Organism& parent, const BudState& bud, std::uint32_t childId,
                   std::uint64_t simTick, Rng& rng) {
  Organism child;
  child.id = childId;
  child.createdAtTick = simTick;
  child.alive = true;
  applyOrganismGenes(child, bud.genome.organism);
  // Experiment switches of the harness (not genes): a clean-room parent has a clean-room child.
  child.disableTideAdvection = parent.disableTideAdvection;
  child.disableNurseryLocomotion = parent.disableNurseryLocomotion;
  child.disableTerrainThreatScan = parent.disableTerrainThreatScan;

  std::unordered_map<std::uint32_t, std::uint32_t> toLocus;  // parent node id -> locus id
  const auto& loci = bud.genome.morphology.loci;
  for (std::size_t i = 0; i < loci.size(); ++i) {
    const SkeletonNode* node = parent.findNode(bud.builtNodeIds[i]);
    if (!liveCell(node)) {
      continue;
    }
    SkeletonNode cell = *node;
    cell.id = loci[i].nodeId;
    resetLedger(cell);
    cell.registerUpkeepPaidTotal = 0;
    cell.ledgerBirthIn = cell.store.size();  // born with the store it holds
    cell.ateThisTick = false;
    child.nodes.push_back(cell);
    toLocus[node->id] = cell.id;
  }
  const auto liveLocus = [&](std::uint32_t locusId) { return child.findNode(locusId) != nullptr; };
  // Register slots follow the cells to their locus ids; slots on the placenta (or anything not
  // moving to the child) are dropped.
  for (SkeletonNode& cell : child.nodes) {
    remapRegisterSlots(cell.energyRegister, toLocus);
  }

  const float yawSource =
      parent.kinematicsBirthApplied_ ? parent.bodyDynamics.rootWorldYaw : parent.heading;
  child.heading = chaosJitterHeading(yawSource, rng);
  child.linkFrameYaw = normalizeAngle(child.heading);
  for (const StemChainRecord& record : bud.genome.morphology.chains) {
    if (liveLocus(record.parentNodeId) && liveLocus(record.childNodeId)) {
      child.stemAssembly.chains.push_back(record);
      child.links.push_back(buildBone(record, child.linkFrameYaw));
    }
  }
  for (const StemBindRecord& record : bud.genome.morphology.binds) {
    if (liveLocus(record.hubNodeId) && liveLocus(record.peripheralNodeId)) {
      child.stemAssembly.binds.push_back(record);
      child.links.push_back(buildBone(record, child.linkFrameYaw));
    }
  }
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
    child.neuralAxons.push_back(moved);
  }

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
  return child;
}

}  // namespace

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

bool computerHasBud(const Organism& organism, std::uint32_t computerId) {
  return std::any_of(organism.buds.begin(), organism.buds.end(),
                     [&](const BudState& bud) { return bud.hubNodeId == computerId; });
}

bool nodeInBud(const Organism& organism, std::uint32_t nodeId) {
  const std::vector<std::uint32_t> ids = budNodeIds(organism);
  return std::find(ids.begin(), ids.end(), nodeId) != ids.end();
}

// --- 1. Initiation --------------------------------------------------------------------------

bool budInitiationEligible(const Organism& organism, const SkeletonNode& computer,
                           const BarrenWorld& world, float cellSize, std::uint64_t /*simTick*/,
                           const ParthenogenesisPassOptions& options) {
  if (!organism.alive || !computer.alive || computer.neuron != NeuronType::Computer ||
      nodeInBud(organism, computer.id)) {
    return false;
  }
  if (!options.skipStoreCapacityGate &&
      computer.store.size() < capacity::storeCapacity(organism, computer)) {
    return false;
  }
  // The sac is the clock (D34): one bud per computer at a time, no refractory period.
  if (computerHasBud(organism, computer.id)) {
    return false;
  }
  if (!world.isWetWorld(computer.worldX, computer.worldZ, cellSize)) {
    return false;
  }
  if (hasUnpaidDebt(organism) || freeHubSocket(organism, computer.id) < 0) {
    return false;
  }
  const std::vector<std::uint32_t> inBud = budNodeIds(organism);
  const std::unordered_set<std::uint32_t> without(inBud.begin(), inBud.end());
  if (!hasFourTypes(organism, nullptr, &without)) {
    return false;
  }
  return true;
}

bool initiateBud(Organism& organism, std::uint32_t computerId, float cellSize,
                 std::uint64_t simTick, Rng& rng, const ParthenogenesisPassOptions& options) {
  SkeletonNode* hub = organism.findNode(computerId);
  if (!liveCell(hub) || organism.nodes.size() + 1 >= kOrganismCellCeiling) {
    return false;
  }
  // The cord binds to a free hub socket (world binding grammar).
  const int slot = freeHubSocket(organism, computerId);
  if (slot < 0) {
    return false;
  }

  BudState bud;
  bud.hubNodeId = computerId;
  bud.startTick = simTick;
  // The genome is read off the parent's own body (not any bud on it) and copied with entropy.
  // A sexual version would recombine two extracted genomes here, before the copy.
  const Genome germline = extractGenome(organism, budNodeIds(organism));
  bud.genome = copyGenomeWithEntropy(germline, rng, options.copyRates);
  if (bud.genome.morphology.loci.empty()) {
    return false;
  }

  // Placing the placenta is one build step: a cell, a bone and an axon, paid by the hub.
  const std::uint32_t cost = kParthenogenesisStepBasalCost * 3u;
  if (!stem::trySpendFromCell(organism, *hub, cost)) {
    return false;
  }

  // Each cell's starting share: the child's endowment water-filled across its cells by capacity.
  {
    Organism sizing = buildBodyFromGenome(bud.genome);
    stem::endowOrganism(sizing, kParthenogenesisChildEndowmentBytes);
    for (const StemLocusSpec& locus : bud.genome.morphology.loci) {
      const SkeletonNode* cell = sizing.findNode(locus.nodeId);
      bud.startingShare.push_back(
          cell != nullptr ? static_cast<std::uint32_t>(cell->store.size()) : 0u);
    }
    bud.builtNodeIds.assign(bud.genome.morphology.loci.size(), 0u);
  }

  const float restLength = nominalBoneLength(cellSize);
  const float angle = hubSocketAngleRad(organism.linkFrameYaw, static_cast<std::uint8_t>(slot));
  SkeletonNode placenta;
  placenta.id = maxNodeId(organism) + 1;
  placenta.neuron = NeuronType::None;  // undifferentiated stem cell
  placenta.alive = true;
  placenta.worldX = hub->worldX + std::sin(angle) * restLength;
  placenta.worldZ = hub->worldZ + std::cos(angle) * restLength;
  placenta.worldY = hub->worldY;
  bud.placentaNodeId = placenta.id;

  SkeletonLink cordBone;
  cordBone.parentNodeId = computerId;
  cordBone.childNodeId = placenta.id;
  cordBone.restLength = restLength;
  cordBone.jointAngle = angle;
  cordBone.energyEta = 0.0f;
  cordBone.muscleBundle = false;

  NeuralAxon cord = makeDevelopmentalAxon(computerId, placenta.id);
  stem::seedAxonGenes(cord, rng);
  cord.cord = true;

  organism.nodes.push_back(placenta);
  organism.links.push_back(cordBone);
  organism.neuralAxons.push_back(cord);
  organism.buds.push_back(std::move(bud));
  organism.kinematicsSkeletonScratchValid_ = false;
  return true;
}

// --- 2. Cord pump ---------------------------------------------------------------------------

std::uint32_t pumpCord(Organism& organism, BudState& bud, Rng& rng) {
  SkeletonNode* hub = organism.findNode(bud.hubNodeId);
  SkeletonNode* placenta = organism.findNode(bud.placentaNodeId);
  NeuralAxon* cord = findCord(organism, bud);
  if (!liveCell(hub) || !liveCell(placenta) || cord == nullptr) {
    return 0;
  }
  cord->lastCarriedBytes = 0;
  const int bandwidth = stem::axonFeedBandwidth(*cord);
  // Effort from the hub's own fill only.
  const double hubCap =
      static_cast<double>(std::max<std::size_t>(1, capacity::storeCapacity(organism, *hub)));
  const float fill = static_cast<float>(static_cast<double>(hub->store.size()) / hubCap);
  const float effort = std::clamp(organism.pumpGain * fill, 0.0f, 1.0f);
  std::uint32_t bytes = std::min<std::uint32_t>(
      static_cast<std::uint32_t>(bandwidth),
      rng.roundStochastic(effort * static_cast<float>(bandwidth)));
  const std::size_t placentaCap = capacity::storeCapacity(organism, *placenta);
  const std::size_t room =
      placentaCap > placenta->store.size() ? placentaCap - placenta->store.size() : 0;
  bytes = std::min<std::uint32_t>(bytes, static_cast<std::uint32_t>(room));
  // Never more than the hub can spend: the bytes plus their work.
  const auto held = static_cast<std::uint32_t>(hub->store.size());
  std::uint32_t work = rng.roundStochastic(static_cast<float>(bytes) * kPumpWorkPerByte);
  if (bytes + work > held) {
    bytes = static_cast<std::uint32_t>(std::floor(static_cast<double>(held) /
                                                  (1.0 + static_cast<double>(kPumpWorkPerByte))));
    work = std::min<std::uint32_t>(held - bytes,
                                   rng.roundStochastic(static_cast<float>(bytes) * kPumpWorkPerByte));
  }
  if (bytes > 0) {
    std::vector<std::uint8_t> payload;
    payload.reserve(bytes);
    for (std::uint32_t i = 0; i < bytes; ++i) {
      payload.push_back(hub->store.back());
      hub->store.pop_back();
    }
    hub->ledgerAxonOut += bytes;
    const std::uint32_t delivered = std::min<std::uint32_t>(
        bytes, rng.roundStochastic(static_cast<float>(bytes) * kAxonHopEta));
    organism.ledgerHeat += bytes - delivered;
    for (std::uint32_t i = 0; i < delivered; ++i) {
      placenta->store.push_back(energonHopCoolByte(payload[i], kAxonHopEta));
    }
    placenta->ledgerAxonIn += delivered;
    placenta->conveyInBytesTotal += delivered;
    stem::spendFromCell(organism, *hub, work);  // the pump's work (heat)
  }
  cord->lastCarriedBytes = bytes;
  stem::updateFeedWeight(*cord, bytes, bandwidth, organism.forgetTicks);
  return bytes;
}

// --- 3. Provisioning and build --------------------------------------------------------------

std::uint32_t nextBuildStepNeed(const Organism& organism, const BudState& bud) {
  const StepPlan plan = planNextStep(organism, bud);
  return plan.valid ? plan.cost + plan.share : 0;
}

bool tryBuildStep(Organism& organism, std::size_t budIndex, Rng& rng) {
  if (budIndex >= organism.buds.size()) {
    return false;
  }
  BudState& bud = organism.buds[budIndex];
  SkeletonNode* placenta = organism.findNode(bud.placentaNodeId);
  if (!liveCell(placenta)) {
    return false;
  }
  const StepPlan plan = planNextStep(organism, bud);
  if (!plan.valid || placenta->store.size() < plan.cost + plan.share ||
      organism.nodes.size() + 1 >= kOrganismCellCeiling ||
      organism.neuralAxons.size() + plan.axons.size() > kOrganismAxonCeiling) {
    return false;
  }
  const SkeletonNode* attach = organism.findNode(plan.attachNodeId);
  if (!liveCell(attach)) {
    return false;
  }

  const StemLocusSpec& locus = bud.genome.morphology.loci[bud.nextLocus];
  SkeletonNode cell = buildCell(bud.genome, locus, maxNodeId(organism) + 1);
  // Register slots: the genome keys them by locus id; in the parent's body the bud's cells have
  // other ids. The new cell keeps its slots on loci already built (re-keyed to their cells);
  // every built cell gains its genome slot on the new cell. Slots on loci not built yet are
  // added when those loci are built.
  {
    std::unordered_map<std::uint32_t, std::uint32_t> builtIds;
    const auto& loci = bud.genome.morphology.loci;
    for (std::size_t i = 0; i < bud.nextLocus && i < bud.builtNodeIds.size(); ++i) {
      if (bud.builtNodeIds[i] != 0) {
        builtIds[loci[i].nodeId] = bud.builtNodeIds[i];
      }
    }
    remapRegisterSlots(cell.energyRegister, builtIds);
    for (const auto& [builtLocus, builtNode] : builtIds) {
      SkeletonNode* other = organism.findNode(builtNode);
      const LocusGenes* genes = genomeLocusGenes(bud.genome, builtLocus);
      if (!liveCell(other) || genes == nullptr) {
        continue;
      }
      auto& mine = other->energyRegister.templates;
      const auto& planned = genes->energyRegister.templates;
      for (std::size_t t = 0; t < mine.size() && t < planned.size(); ++t) {
        for (const GateSlot& slot : planned[t].slots) {
          if (slot.neighbourId != locus.nodeId) {
            continue;
          }
          GateSlot keyed = slot;
          keyed.neighbourId = cell.id;
          auto& slots = mine[t].slots;
          slots.erase(std::remove_if(slots.begin(), slots.end(),
                                     [&](const GateSlot& g) { return g.neighbourId == cell.id; }),
                      slots.end());
          slots.push_back(keyed);
        }
      }
    }
  }
  cell.worldX = attach->worldX + std::sin(plan.jointAngle) * plan.restLength;
  cell.worldZ = attach->worldZ + std::cos(plan.jointAngle) * plan.restLength;
  cell.worldY = attach->worldY;

  stem::spendFromCell(organism, *placenta, plan.cost);
  cell.ledgerBirthIn = birthTransfer(organism, *placenta, cell.store, plan.share, rng);
  cell.storeBytesPriorTick = cell.store.size();

  SkeletonLink bone;
  bone.parentNodeId = plan.attachNodeId;
  bone.childNodeId = cell.id;
  bone.restLength = plan.restLength;
  bone.jointAngle = plan.jointAngle;
  bone.energyEta = 0.0f;
  bone.muscleBundle = false;  // passive while attached; the plan's muscles are built at birth

  for (const StepPlan::PlannedAxon& planned : plan.axons) {
    const std::uint32_t src = planned.srcNodeId != 0 ? planned.srcNodeId : cell.id;
    const std::uint32_t dst = planned.dstNodeId != 0 ? planned.dstNodeId : cell.id;
    if (planned.genes != nullptr) {
      organism.neuralAxons.push_back(buildAxon(*planned.genes, src, dst));
    } else {
      NeuralAxon feed = makeDevelopmentalAxon(src, dst);
      stem::seedAxonGenes(feed, rng);
      organism.neuralAxons.push_back(feed);
    }
  }
  bud.builtNodeIds[bud.nextLocus] = cell.id;
  ++bud.nextLocus;
  organism.links.push_back(bone);
  organism.nodes.push_back(std::move(cell));
  organism.kinematicsSkeletonScratchValid_ = false;
  return true;
}

// --- 4./5. Abscission and release -----------------------------------------------------------

BudReleaseResult releaseBud(Organism& parent, std::size_t budIndex, std::vector<Organism>& newborns,
                            EnergonField& field, const BarrenWorld& world, float cellSize,
                            float heightScale, std::uint64_t simTick,
                            std::uint32_t& nextOrganismId, Rng& rng) {
  BudReleaseResult result;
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
  const bool planComplete = bud.nextLocus >= bud.genome.morphology.loci.size();
  const bool placentaAlive = liveCell(parent.findNode(bud.placentaNodeId));
  // Viability: an executed plan and the four-type set. Nothing else.
  const bool viable = planComplete && placentaAlive && hasFourTypes(parent, &budCells, nullptr);

  if (viable) {
    Organism child = makeChild(parent, bud, nextOrganismId, simTick, rng);
    result.born = true;
    result.childId = child.id;
    ++nextOrganismId;
    initializeArticulatedSpawnPose(child, world, cellSize, heightScale, child.heading);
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
    stem::killCells(parent, dying, field, rng);
    if (SkeletonNode* placenta = parent.findNode(bud.placentaNodeId); liveCell(placenta)) {
      stem::killCell(parent, *placenta, field, rng);
    }
  }
  // The bud's cells (moved or dead) leave the parent with every axon and bone on them, including
  // the placenta's joins to the bud. No bud cell id is left behind.
  eraseNodesAndEdges(parent, budCells);

  // The cut between the parent and the placenta: passive, fails at the world entropy rate.
  result.cutFailed = rng.chance(kAbscissionFailRate);
  if (!result.cutFailed) {
    std::unordered_set<std::uint32_t> placentaOnly{bud.placentaNodeId};
    // Cord and cord bone go first, so the death leaves no open end; then the placenta dies cut
    // free (no live neighbour, so its whole store bursts into the field).
    parent.neuralAxons.erase(
        std::remove_if(parent.neuralAxons.begin(), parent.neuralAxons.end(),
                       [&](const NeuralAxon& axon) {
                         return axon.srcNodeId == bud.placentaNodeId ||
                                axon.dstNodeId == bud.placentaNodeId;
                       }),
        parent.neuralAxons.end());
    if (SkeletonNode* placenta = parent.findNode(bud.placentaNodeId); liveCell(placenta)) {
      stem::killCell(parent, *placenta, field, rng);
    }
    eraseNodesAndEdges(parent, placentaOnly);
  } else if (SkeletonNode* placenta = parent.findNode(bud.placentaNodeId); liveCell(placenta)) {
    // Failed cut: the placenta dies attached (passing what it can back up the cord to the hub);
    // the ordinary death rules leave its cord open.
    stem::killCell(parent, *placenta, field, rng);
  }
  parent.kinematicsSkeletonScratchValid_ = false;
  return result;
}

// --- The pass -------------------------------------------------------------------------------

ReproductionPassReport tickParthenogenesisPass(std::vector<Organism>& population,
                                               EnergonField& field, const BarrenWorld& world,
                                               float cellSize, float heightScale,
                                               std::uint64_t simTick,
                                               std::uint32_t& nextOrganismId,
                                               const ParthenogenesisPassOptions& options) {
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

    for (std::size_t b = 0; b < organism.buds.size();) {
      const BudState& bud = organism.buds[b];
      if (!liveCell(organism.findNode(bud.placentaNodeId))) {
        const BudReleaseResult released = releaseBud(organism, b, newborns, field, world, cellSize,
                                                     heightScale, simTick, nextOrganismId, rng);
        ++report.budsReleased;
        report.failedCuts += released.cutFailed ? 1 : 0;
        continue;
      }
      report.pumpedBytes += pumpCord(organism, organism.buds[b], rng);
      report.buildSteps += tryBuildStep(organism, b, rng) ? 1 : 0;
      if (organism.buds[b].nextLocus >= organism.buds[b].genome.morphology.loci.size()) {
        const BudReleaseResult released = releaseBud(organism, b, newborns, field, world, cellSize,
                                                     heightScale, simTick, nextOrganismId, rng);
        report.births += released.born ? 1 : 0;
        report.budsReleased += released.born ? 0 : 1;
        report.failedCuts += released.cutFailed ? 1 : 0;
        continue;
      }
      ++b;
    }
    if (!organism.alive) {
      continue;
    }

    // Every qualifying computer may bud; all are judged on the same start-of-pass state.
    std::vector<std::uint32_t> starters;
    for (const SkeletonNode& node : organism.nodes) {
      if (node.neuron == NeuronType::Computer &&
          budInitiationEligible(organism, node, world, cellSize, simTick, options)) {
        starters.push_back(node.id);
      }
    }
    if (!starters.empty()) {
      Rng initRng = world.random().stream(engine::core::random::derive(
          engine::core::random::derive(organism.id, kChaosSaltParthenogenesis), kSaltInitiation));
      for (std::uint32_t id : starters) {
        report.budsStarted += initiateBud(organism, id, cellSize, simTick, initRng, options) ? 1 : 0;
      }
    }
  }

  std::int64_t energyAfter = 0;
  for (const Organism& organism : population) {
    energyAfter += organismEnergy(organism);
  }
  for (const Organism& child : newborns) {
    energyAfter += organismEnergy(child);
  }
  report.energyDrift = energyAfter - energyBefore;

  for (Organism& child : newborns) {
    population.push_back(std::move(child));
  }
  return report;
}

}  // namespace evolab
