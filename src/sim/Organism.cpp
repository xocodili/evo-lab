#include "sim/Organism.hpp"

#include "sim/AxonBones.hpp"
#include "sim/WorldBinding.hpp"

#include "engine/core/kinematics/Math.hpp"

#include "sim/BarrenWorld.hpp"
#include "sim/CampTopology.hpp"
#include "sim/CellConstants.hpp"
#include "sim/Chaos.hpp"
#include "sim/NeuralAxon.hpp"
#include "sim/StemPhysics.hpp"
#include "sim/StemPhysicsConstants.hpp"

#include <algorithm>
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
    if (node.neuron != NeuronType::None) {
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
  return organismHasCampTopology(*this);
}

bool Organism::hasNeuralAxons() const {
  return !neuralAxons.empty();
}

void Organism::finalizeSpawn(Rng& rng) {
  heading = chaosJitterHeading(heading, rng);
  tumbleRateFactor = chaosJitterFloat(kDefaultTumbleRateFactor, rng);
  tumbleTurnFactor = chaosJitterFloat(kDefaultTumbleTurnFactor, rng);
  // Signed gene with seed 0: additive jitter (multiplicative jitter cannot move a zero seed).
  tumbleChiralityBias = std::clamp(
      kDefaultTumbleChiralityBias + rng.range(-kSignedGeneJitter, kSignedGeneJitter),
      -kTumbleChiralityBiasMax, kTumbleChiralityBiasMax);
  peripheralStoreCapFactor =
      clampWalletCapFactor(chaosJitterFloat(kDefaultPeripheralStoreCapFactor, rng));
  hubStoreCapFactor = clampWalletCapFactor(chaosJitterFloat(kDefaultHubStoreCapFactor, rng));
  perceptorLightWeight = std::clamp(chaosJitterFloat(kPerceptorLightWeightSeed, rng), 0.0f, 1.0f);
  // Gen-0 bone jitter, drawn per assembly bone in assembly order (each was one bone before the
  // bones moved onto the axons): the rest length is jittered; the angle and the retired energy
  // eta draws are kept (and their values dropped, as the spawn re-pose dropped the angle) so
  // every later draw is unchanged. Every axon's bone is then re-seated from the records.
  {
    using engine::core::kinematics::normalizeAngle;
    for (StemChainRecord& record : stemAssembly.chains) {
      const float length =
          record.restLength > 0.0f ? record.restLength : nominalBoneLength(kWorldCellSize);
      record.restLength = chaosJitterFloat(length, rng);
      (void)chaosJitterFloat(normalizeAngle(linkFrameYaw + record.segmentAngleOffset), rng);
      (void)chaosJitterFloat(0.0f, rng);
    }
    for (StemBindRecord& record : stemAssembly.binds) {
      const float length =
          record.restLength > 0.0f ? record.restLength : nominalBoneLength(kWorldCellSize);
      record.restLength = chaosJitterFloat(length, rng);
      (void)chaosJitterFloat(hubSocketAngleRad(linkFrameYaw, record.hubSlot), rng);
      (void)chaosJitterFloat(0.0f, rng);
    }
    if (!stemAssembly.chains.empty() || !stemAssembly.binds.empty()) {
      seatAxonBonesFromAssembly(*this);
    }
  }
  stem::seedGenes(*this, rng);
  // Gen-0 seed of the per-cell type-dependent genes (state-byte fuel weight, energy register;
  // the register's routing reads which cell types sit in which socket, seated above).
  for (SkeletonNode& node : nodes) {
    seedGen0CellGenes(*this, node, rng);
  }
  // Gen-0 seed of the fruiting factory genes (D33; no draws): build order and starting stores.
  seedGen0FruitingGenes(*this);
  // Gen-0 seed of the axons' grace gene (D95, 2026-11-27): seed 1, jittered like the other
  // positive axon genes, each on a stream forked from the spawn stream by the axon's id (fork
  // does not advance it), so no other draw of the spawn moved.
  for (NeuralAxon& axon : neuralAxons) {
    Rng graceRng = rng.fork(axon.id);
    axon.upkeepGraceGene = chaosJitterFloat(axon.upkeepGraceGene, graceRng);
  }
  endowGen0Structure();
}

void Organism::endowGen0Structure() {
  // Gen-0 endowment (D55, 2026-11-26). A gen-0 body is not built, so nothing paid for its cells:
  // each live cell is given the structural mass a built cell holds (the step cost of placing
  // one cell, kParthenogenesisStepBasalCost), on top of the store its factory placed (booked as
  // endowment by the factory). Both are the energy the world gave the body when it was seeded.
  // Gen-0 axons were not paid for and hold none. No draws.
  for (SkeletonNode& node : nodes) {
    if (node.alive) {
      node.structuralMass += kParthenogenesisStepBasalCost;
      node.ledgerStructureIn += kParthenogenesisStepBasalCost;
      ledgerEndowment += kParthenogenesisStepBasalCost;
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

}  // namespace evolab
