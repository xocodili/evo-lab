#include "sim/Organism.hpp"

#include "sim/BarrenWorld.hpp"
#include "sim/CampTopology.hpp"
#include "sim/CellConstants.hpp"
#include "sim/Chaos.hpp"
#include "sim/NeuralAxon.hpp"
#include "sim/StemPhysics.hpp"
#include "sim/StemPhysicsConstants.hpp"

#include <algorithm>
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
  senseRadiusFactor = chaosJitterFloat(kPerceptorSenseRadiusFactor, rng);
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
  pumpGain = chaosJitterFloat(kPumpGainSeed, rng);
  for (SkeletonLink& link : links) {
    link.restLength = chaosJitterFloat(link.restLength, rng);
    link.jointAngle = chaosJitterFloat(link.jointAngle, rng);
    link.energyEta = chaosJitterFloat(link.energyEta, rng);
  }
  stem::seedGenes(*this, rng);
  // Gen-0 seed of the per-cell type-dependent genes (state-byte fuel weight, energy register).
  for (SkeletonNode& node : nodes) {
    seedGen0CellGenes(node, rng);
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
