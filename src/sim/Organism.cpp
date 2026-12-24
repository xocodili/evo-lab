#include "sim/Organism.hpp"

#include "sim/AxonBones.hpp"
#include "sim/WorldBinding.hpp"

#include "engine/core/kinematics/Math.hpp"

#include "sim/BarrenWorld.hpp"
#include "sim/CampTopology.hpp"
#include "sim/Capacities.hpp"
#include "sim/CellConstants.hpp"
#include "sim/Chaos.hpp"
#include "sim/GenomeIO.hpp"
#include "sim/NeuralAxon.hpp"
#include "sim/StemPhysics.hpp"
#include "sim/StemPhysicsConstants.hpp"
#include "sim/StemBinding.hpp"

#include <algorithm>
#include <cmath>
#include <unordered_set>
namespace evolab {

SkeletonNode* Organism::findNode(std::uint32_t nodeId) {
  for (SkeletonNode& node : nodes) {
    if (node.id == nodeId) {
      return &node;
    }
  }
  return nullptr;
}

const SkeletonNode* Organism::findNode(std::uint32_t nodeId) const {
  for (const SkeletonNode& node : nodes) {
    if (node.id == nodeId) {
      return &node;
    }
  }
  return nullptr;
}

NeuralAxon* Organism::findNeuralAxon(std::uint32_t srcNodeId, std::uint32_t dstNodeId) {
  for (NeuralAxon& axon : neuralAxons) {
    if (axon.srcNodeId == srcNodeId && axon.dstNodeId == dstNodeId) {
      return &axon;
    }
  }
  return nullptr;
}

const NeuralAxon* Organism::findNeuralAxon(std::uint32_t srcNodeId,
                                           std::uint32_t dstNodeId) const {
  for (const NeuralAxon& axon : neuralAxons) {
    if (axon.srcNodeId == srcNodeId && axon.dstNodeId == dstNodeId) {
      return &axon;
    }
  }
  return nullptr;
}

NeuralAxon* Organism::findNeuralAxonById(std::uint32_t axonId) {
  if (axonId == 0) {
    return nullptr;
  }
  for (NeuralAxon& axon : neuralAxons) {
    if (axon.id == axonId) {
      return &axon;
    }
  }
  return nullptr;
}

const NeuralAxon* Organism::findNeuralAxonById(std::uint32_t axonId) const {
  if (axonId == 0) {
    return nullptr;
  }
  for (const NeuralAxon& axon : neuralAxons) {
    if (axon.id == axonId) {
      return &axon;
    }
  }
  return nullptr;
}

NeuralAxon& Organism::addNeuralAxon(NeuralAxon axon) {
  for (const NeuralAxon& existing : neuralAxons) {
    lastAxonId = std::max(lastAxonId, existing.id);
  }
  axon.id = ++lastAxonId;
  seatAxonBone(*this, axon);  // an axon is also a bone (AxonBones.hpp)
  seatAxonSockets(*this, axon);  // each end in a socket of its cell (push v2, D57)
  neuralAxons.push_back(std::move(axon));
  return neuralAxons.back();
}

void Organism::ensureUniqueAxonIds() {
  for (const NeuralAxon& axon : neuralAxons) {
    lastAxonId = std::max(lastAxonId, axon.id);
  }
  std::unordered_set<std::uint32_t> seen;
  for (NeuralAxon& axon : neuralAxons) {
    if (axon.id == 0 || !seen.insert(axon.id).second) {
      axon.id = ++lastAxonId;
      seen.insert(axon.id);
    }
  }
  for (NeuralAxon& axon : neuralAxons) {
    seatAxonBone(*this, axon);  // placed directly without a bone
  }
  for (NeuralAxon& axon : neuralAxons) {
    seatAxonSockets(*this, axon);  // placed directly without sockets
  }
}

std::uint32_t Organism::freshNodeId() const {
  std::uint32_t maxId = 0;
  for (const SkeletonNode& node : nodes) {
    maxId = std::max(maxId, node.id);
  }
  for (const NeuralAxon& axon : neuralAxons) {
    maxId = std::max({maxId, axon.srcNodeId, axon.dstNodeId, axon.uncappedNodeId});
  }
  return maxId + 1;
}

float Organism::rootWorldX() const {
  if (const SkeletonNode* root = findNode(rootNodeId)) {
    return root->worldX;
  }
  return 0.0f;
}

float Organism::rootWorldY() const {
  if (const SkeletonNode* root = findNode(rootNodeId)) {
    return root->worldY;
  }
  return 0.0f;
}

float Organism::rootWorldZ() const {
  if (const SkeletonNode* root = findNode(rootNodeId)) {
    return root->worldZ;
  }
  return 0.0f;
}

int Organism::mouthCount() const {
  int count = 0;
  for (const SkeletonNode& node : nodes) {
    if (node.neuron == NeuronType::Mouth) {
      ++count;
    }
  }
  return count;
}

bool Organism::hasMouthNeurons() const {
  return mouthCount() > 0;
}

int Organism::perceptorCount() const {
  int count = 0;
  for (const SkeletonNode& node : nodes) {
    if (node.neuron == NeuronType::Perceptor) {
      ++count;
    }
  }
  return count;
}

bool Organism::hasPerceptorNeurons() const {
  return perceptorCount() > 0;
}

int Organism::actuatorCount() const {
  int count = 0;
  for (const SkeletonNode& node : nodes) {
    if (node.neuron == NeuronType::Actuator) {
      ++count;
    }
  }
  return count;
}

bool Organism::hasLiveActuatorNeurons() const {
  for (const SkeletonNode& node : nodes) {
    if (node.alive && node.neuron == NeuronType::Actuator) {
      return true;
    }
  }
  return false;
}

bool Organism::hasLiveFunctionalNeurons() const {
  if (!alive) {
    return false;
  }
  for (const SkeletonNode& node : nodes) {
    if (!node.alive) {
      continue;
    }
    // A placenta alone keeps no body alive (today's rule, kept: until 2026-12-24 because it had no
    // type; not a ruling on the type).
    if (isBodyCellType(node.neuron)) {
      return true;
    }
    if (node.id == rootNodeId && nodes.size() == 1) {
      return true;
    }
  }
  return false;
}

bool Organism::hasActuatorNeurons() const {
  return actuatorCount() > 0;
}

bool Organism::isCamper() const {
  // A camper is a body with all four cell types alive (integrator, 2026-11-29: until then it also
  // required all 12 developmental axons and exactly four cells, organismHasCampTopology, so every
  // body read 0 once bonds could shear).
  return organismHasCampNeuronFloor(*this);
}

bool Organism::hasNeuralAxons() const {
  return !neuralAxons.empty();
}

void Organism::finalizeSpawn(float entropyRate, Rng& rng) {
  heading = chaosJitterHeading(heading, entropyRate, rng);
  tumbleRateFactor = chaosJitterFloat(kDefaultTumbleRateFactor, entropyRate, rng);
  tumbleTurnFactor = chaosJitterFloat(kDefaultTumbleTurnFactor, entropyRate, rng);
  // Signed gene with seed 0: additive jitter (multiplicative jitter cannot move a zero seed).
  const float signedJitter = signedGeneJitter(entropyRate);
  tumbleChiralityBias = std::clamp(
      kDefaultTumbleChiralityBias + rng.range(-signedJitter, signedJitter),
      -kTumbleChiralityBiasMax, kTumbleChiralityBiasMax);
  peripheralStoreCapFactor =
      clampWalletCapFactor(chaosJitterFloat(kDefaultPeripheralStoreCapFactor, entropyRate, rng));
  hubStoreCapFactor =
      clampWalletCapFactor(chaosJitterFloat(kDefaultHubStoreCapFactor, entropyRate, rng));
  perceptorLightWeight =
      std::clamp(chaosJitterFloat(kPerceptorLightWeightSeed, entropyRate, rng), 0.0f, 1.0f);
  // Gen-0 bone jitter, drawn per assembly bone in assembly order (each was one bone before the
  // bones moved onto the axons): the rest length is jittered; the angle and the retired energy
  // eta draws are kept (and their values dropped, as the spawn re-pose dropped the angle) so
  // every later draw is unchanged. A body built by its program is then built again by it, as if
  // born (D185, D187: its bones are the program's, never the records'), from its plan with the
  // jittered lengths (rejitterProgramBody); any other body's bones are re-seated from the records.
  {
    using engine::core::kinematics::normalizeAngle;
    for (StemChainRecord& record : stemAssembly.chains) {
      const float length =
          record.restLength > 0.0f ? record.restLength : nominalBoneLength(kWorldCellSize);
      record.restLength = chaosJitterFloat(length, entropyRate, rng);
      (void)chaosJitterFloat(normalizeAngle(linkFrameYaw + record.segmentAngleOffset), entropyRate,
                             rng);
      (void)chaosJitterFloat(0.0f, entropyRate, rng);
    }
    for (StemBindRecord& record : stemAssembly.binds) {
      const float length =
          record.restLength > 0.0f ? record.restLength : nominalBoneLength(kWorldCellSize);
      record.restLength = chaosJitterFloat(length, entropyRate, rng);
      (void)chaosJitterFloat(hubSocketAngleRad(linkFrameYaw, record.hubSlot), entropyRate, rng);
      (void)chaosJitterFloat(0.0f, entropyRate, rng);
    }
    if (!rejitterProgramBody(*this) &&
        (!stemAssembly.chains.empty() || !stemAssembly.binds.empty())) {
      seatAxonBonesFromAssembly(*this);
    }
  }
  // D194 (no draws): gen-0's adult store ceilings, each computer's, actuator's and perceptor's
  // capacity by the legacy rule of the cap factors jittered above (capacity::legacyStoreCeiling),
  // so a gen-0 body holds exactly what it held before the ceiling was a gene. Its plan (below)
  // carries them as its adult SET ceilings, its recipes the gestation ceilings
  // (rewriteGeneralProgram). Set after the program's re-build above, which lays in the plan's.
  for (SkeletonNode& node : nodes) {
    if (capacity::hasOwnStoreCeiling(node.neuron) && node.neuron != NeuronType::Mouth) {
      node.storeCeiling = static_cast<std::uint32_t>(capacity::legacyStoreCeiling(
          node.neuron, peripheralStoreCapFactor, hubStoreCapFactor));
    }
  }
  stem::seedGenes(*this, entropyRate, rng);
  // Gen-0 seed of the per-cell type-dependent genes (state-byte fuel weight, energy register;
  // the register's routing reads which cell types sit in which socket, seated above).
  for (SkeletonNode& node : nodes) {
    seedGen0CellGenes(*this, node, entropyRate, rng);
  }
  // D195 (no draws): gen-0's mouth's adult store ceiling, its capacity by its legacy rule
  // (capacity::legacyMouthCeiling: symmorphosis) on the body as spawned, every axon's feed weight
  // at its gene (seeded just above), so gen-0's mouth starts with the capacity it had before its
  // ceiling was a gene. Set before the starting stores are water-filled by capacity (below).
  for (SkeletonNode& node : nodes) {
    if (node.neuron == NeuronType::Mouth) {
      node.storeCeiling = static_cast<std::uint32_t>(capacity::legacyMouthCeiling(*this, node));
    }
  }
  // Gen-0 seed of the fruiting factory genes (D33; no draws): build order and starting stores.
  seedGen0FruitingGenes(*this);
  // Gen-0 seed of the axons' grace gene (D95, D133): its gene seed (axonGenesAtSeed, 3),
  // jittered like the other positive axon genes, each on a stream forked from the spawn stream by
  // the axon's id (fork does not advance it), so no other draw of the spawn moved.
  for (NeuralAxon& axon : neuralAxons) {
    Rng graceRng = rng.fork(axon.id);
    axon.upkeepGraceGene = chaosJitterFloat(axon.upkeepGraceGene, entropyRate, graceRng);
  }
  // D165: every cell's sense thresholds are their seed (SkeletonNode's default, no spawn jitter).
  // D121: every real gene the spawn seeded and jittered, held to 6 decimals (no draws), before
  // anything reads them (the plan, the endowment's prices), as spawnOrganismFromGenome holds them.
  holdBodyGeneDecimals(*this);
  // Its cells' plan (D53, D123): the genome its seeds made, read off the body as seeded, one
  // shared copy in every cell. No draws. D181: the seeded values are the values it lives on (its
  // adult values), so they are read as the body holds them, and a body built by the general rule's
  // program (gen-0) has that program written again on its own tree (rewriteGeneralProgram): its
  // setters lay in these adult values and its recipes hold the gestation values, so its children
  // are built on the gestation values and switched to these at birth.
  Genome seeded = extractGenome(*this, {}, SetterRead::Body);
  if (!seeded.program.empty()) {
    (void)rewriteGeneralProgram(seeded);
  }
  const auto plan = std::make_shared<const Genome>(std::move(seeded));
  for (SkeletonNode& node : nodes) {
    node.plan = plan;
  }
  // Endowed as if born (D117): a body built by its program books what the as-if-born build of its
  // plan books, as a body spawned from that plan does (D187); any other, endowGen0Structure.
  if (!endowProgramBodyAsIfBorn(*this, entropyRate)) {
    endowGen0Structure(entropyRate);
  }
  // Spawned, not built: the body starts switched on (D120; no draws).
  stem::switchOnAtSpawn(*this);
}

void Organism::endowGen0Structure(float entropyRate) {
  // Gen-0 endowment (D55, 2026-11-26; D117, Paul 2026-11-29: gen-0 is endowed as if it had been
  // born). A gen-0 body is not built, so the world gives it, item by item, the structure a
  // placenta books building the same body (tryBuildStep, OrganismParthenogenesis.cpp):
  //   - each live cell: the flat step cost (kParthenogenesisStepBasalCost) and its capacities
  //     (D125, D126: sockets, gape, sense, resistance, flagella, the register its plan wires;
  //     capacity::specialtyBuildCost), held by the cell;
  //   - each axon with a live source: its length price on the length it is seated with (D143,
  //     stem::lengthBuildCost(stem::axonBoneLength)), held by the axon;
  //   - each cell the build places off a built cell (every cell after the first of the build
  //     order; the first hangs off the placenta, whose feed axon a child does not keep): its bone,
  //     the length price of the plan's rest length (planBuildAttach, on the body's carried plan),
  //     held by the first plan axon on that edge (the build's bone carrier).
  // All of it is booked as endowment (the world gave it) and as each item's structure (a cell's
  // structure-in), on top of the store its factory placed. Whole units: the build rounds each
  // item stochastically on its pass's stream; here there is no stream (a body spawned from a
  // genome takes no draws, and a gen-0 spawn's draws must not move), so each item takes the
  // floor or ceiling of its price by cumulative rounding in a fixed order (cells, then axons, in
  // body order): the body's total is its exact price rounded to the nearest unit, the build
  // path's mean. No draws, no constants.
  // The plan its cells carry (one at gen-0, D123): the bones of the build steps and the register
  // each cell's plan wires.
  const SkeletonNode* planned = nullptr;
  for (const SkeletonNode& node : nodes) {
    if (planned == nullptr && node.alive && node.plan != nullptr) {
      planned = &node;
    }
  }
  const Genome plan = planned != nullptr ? *planned->plan : extractGenome(*this);
  std::vector<double> cellPrice(nodes.size(), 0.0);
  std::vector<double> axonPrice(neuralAxons.size(), 0.0);
  for (std::size_t i = 0; i < nodes.size(); ++i) {
    if (nodes[i].alive) {
      // Its step cost and its capacities (D125, D126), as a placenta prices them.
      cellPrice[i] = static_cast<double>(kParthenogenesisStepBasalCost) +
                     static_cast<double>(capacity::specialtyBuildCost(
                         nodes[i], capacity::plannedRegisterSlots(plan, nodes[i].id, nodes[i]),
                         entropyRate));
    }
  }
  const auto liveSource = [&](const NeuralAxon& axon) {
    const SkeletonNode* src = findNode(axon.srcNodeId);
    return src != nullptr && src->alive;
  };
  for (std::size_t k = 0; k < neuralAxons.size(); ++k) {
    if (liveSource(neuralAxons[k]) && !neuralAxons[k].placentaJoin) {
      axonPrice[k] = static_cast<double>(
          stem::axonBuildCost(neuralAxons[k], stem::axonBoneLength(neuralAxons[k])));  // D202
    }
  }
  // The bones of the build steps, on that plan.
  std::unordered_set<std::uint32_t> built;
  for (std::uint32_t id : plan.fruiting.buildOrder) {
    const SkeletonNode* cell = findNode(id);
    if (cell == nullptr || !cell->alive) {
      continue;
    }
    const BuildAttach attach = planBuildAttach(plan, id, [&](std::uint32_t locusId) -> std::uint32_t {
      return built.count(locusId) != 0 ? locusId : 0u;
    });
    built.insert(id);
    if (!attach.found) {
      continue;  // the first cell: its bone is the placenta's feed axon
    }
    const float rest =
        attach.restLength > 0.0f ? attach.restLength : nominalBoneLength(kWorldCellSize);
    // The build's bone carrier: the first plan axon on the edge (genome order), here the body's
    // axon on that pair.
    for (const AxonGenes& genes : plan.axons) {
      const bool onEdge = genes.srcLocusId != genes.dstLocusId &&
                          ((genes.srcLocusId == id && genes.dstLocusId == attach.attachLocusId) ||
                           (genes.dstLocusId == id && genes.srcLocusId == attach.attachLocusId));
      if (!onEdge) {
        continue;
      }
      for (std::size_t k = 0; k < neuralAxons.size(); ++k) {
        const NeuralAxon& axon = neuralAxons[k];
        if (axon.uncappedNodeId == 0 && axon.srcNodeId == genes.srcLocusId &&
            axon.dstNodeId == genes.dstLocusId) {
          axonPrice[k] += static_cast<double>(stem::lengthBuildCost(rest));
          break;
        }
      }
      break;
    }
  }
  double exact = 0.0;
  std::uint64_t booked = 0;
  const auto units = [&](double price) {
    exact += price;
    const auto total = static_cast<std::uint64_t>(std::llround(exact));
    const std::uint64_t u = total - booked;
    booked = total;
    return static_cast<std::uint32_t>(u);
  };
  for (std::size_t i = 0; i < nodes.size(); ++i) {
    if (cellPrice[i] > 0.0) {
      const std::uint32_t u = units(cellPrice[i]);
      nodes[i].structuralMass += u;
      nodes[i].ledgerStructureIn += u;
      ledgerEndowment += u;
    }
  }
  for (std::size_t k = 0; k < neuralAxons.size(); ++k) {
    if (axonPrice[k] > 0.0) {
      const std::uint32_t u = units(axonPrice[k]);
      neuralAxons[k].structuralMass += u;
      ledgerEndowment += u;
    }
  }
}

void Organism::pruneNeuralAxons() {
  neuralAxons.erase(std::remove_if(neuralAxons.begin(), neuralAxons.end(), axonMarkedForPruning),
                    neuralAxons.end());
}

bool Organism::allLocalStoresEmpty() const {
  for (const SkeletonNode& node : nodes) {
    if (!node.store.empty()) {
      return false;
    }
  }
  return true;
}

std::size_t Organism::totalFuelBytes() const {
  std::size_t total = 0;
  for (const SkeletonNode& node : nodes) {
    if (node.alive) {
      total += node.store.size();
    }
  }
  return total;
}

// Pedigree (D263): bookkeeping only.
std::uint32_t cellLineageOrganismId(const Organism& organism, const SkeletonNode& node) {
  if (node.lineageOrganismId != 0) {
    return node.lineageOrganismId;
  }
  for (const BudState& bud : organism.buds) {
    const bool inBud =
        node.id == bud.placentaNodeId ||
        std::find(bud.builtNodeIds.begin(), bud.builtNodeIds.end(), node.id) !=
            bud.builtNodeIds.end();
    if (inBud && node.id != 0) {
      const SkeletonNode* hub = organism.findNode(bud.hubNodeId);
      if (hub != nullptr && hub != &node && hub->lineageOrganismId != 0) {
        return hub->lineageOrganismId;
      }
      return organism.id;
    }
  }
  return organism.id;
}

void stampCellLineage(Organism& organism) {
  // Resolved against the cells as they are (a hub with none reads as the organism, as it is stamped).
  std::vector<std::uint32_t> resolved(organism.nodes.size(), 0);
  for (std::size_t i = 0; i < organism.nodes.size(); ++i) {
    resolved[i] = cellLineageOrganismId(organism, organism.nodes[i]);
  }
  for (std::size_t i = 0; i < organism.nodes.size(); ++i) {
    SkeletonNode& node = organism.nodes[i];
    if (node.lineageOrganismId == 0) {
      node.lineageOrganismId = resolved[i];
    }
  }
}

}  // namespace evolab
