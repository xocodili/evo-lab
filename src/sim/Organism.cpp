#include "sim/NeuronFuel.hpp"
#include "sim/Organism.hpp"

#include "sim/BarrenWorld.hpp"
#include "sim/CellConstants.hpp"
#include "sim/Chaos.hpp"
#include "sim/OrganismComputer.hpp"
#include "sim/Energon.hpp"
#include "sim/NeuronTick.hpp"
#include "sim/NeuralAxon.hpp"
#include "sim/OrganismHgt.hpp"
#include "sim/OrganismInternal.hpp"
#include "sim/OrganismMouth.hpp"
#include "sim/EnergonConveyance.hpp"
#include "sim/NeuronTrust.hpp"
#include "sim/OrganismComputer.hpp"
#include "sim/OrganismPerceptor.hpp"
#include "sim/Chaos.hpp"
#include "sim/NeuronFuel.hpp"
#include "sim/NeuronStem.hpp"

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

void Organism::advectRoot(const BarrenWorld& world, const EnergonField& energon, float cellSize,
                          float heightScale, float halfExtent) {
  const OrganismTickContext ctx{world, energon, cellSize, heightScale, halfExtent,
                                world.tickCount()};
  runOrganismAdvect(*this, ctx);
}

void Organism::metabolise(const BarrenWorld& /*world*/, float /*cellSize*/,
                          float /*heightScale*/) {
  if (!alive) {
    return;
  }
  // Vital basal metabolism runs in tickNeuronViability (OrganismDetail).
  // Articulated kinematics runs once per tick in finalizeAdvectPose (NeuronTick).
}

void Organism::tickAxonTransitBasal() {
  evolab::tickAxonTransitBasal(*this);
}

void Organism::tickNeuronViability(EnergonField& field) {
  organism_detail::tickNeuronViability(*this, field);
}

void Organism::feed(EnergonField& field, float cellSize, std::uint64_t simTick) {
  if (!alive) {
    return;
  }

  for (SkeletonNode& node : nodes) {
    node.ateThisTick = false;
  }
  lastMouthBiteDrive = 0.0f;
  lastMouthFeedSuppressed = false;
  lastMouthHadFoodContact = false;

  const float radius = cellSize * kMouthContactRadiusFactor;
  const bool campPhases = organismUsesCampNeuronPhases(*this);
  for (SkeletonNode& node : nodes) {
    if (!node.alive || node.neuron != NeuronType::Mouth) {
      continue;
    }
    const FeedIntent* mouthFeedIntent = nullptr;
    FeedIntent feedIntent{};
    if (campPhases) {
      const MouthInteroception mouthInteroception =
          gatherMouthInteroception(*this, node.id, node, simTick);
      feedIntent = computeCampFeedIntent(mouthInteroception);
      node.mouthChewPaused = feedIntent.mouthChewPaused;
      lastMouthBiteDrive = feedIntent.biteDrive;
      lastMouthFeedSuppressed = feedIntent.feedSuppressed;
      mouthFeedIntent = &feedIntent;
    }
    organism_detail::tickMouthNode(*this, node, field, node.worldX, node.worldZ, radius, simTick,
                                   mouthFeedIntent);

    if (campPhases) {
      MouthTrustEvent trustEvent;
      trustEvent.hadFoodContact = lastMouthHadFoodContact;
      trustEvent.ate = node.ateThisTick;
      trustEvent.feedSuppressed = feedIntent.feedSuppressed;
      applyCampMouthTrustLearning(*this, node.id, trustEvent, simTick);
    }
  }
}

void Organism::runDigestAndComputer(EnergonField& field, std::uint64_t simTick) {
  if (!alive || !organismUsesCampNeuronPhases(*this)) {
    return;
  }
  digestMouthToComputer(*this);
  // Test harness convenience: runs full C without fresh mini-C. Production tick order is
  // digest → preAdvect taste → tickCoordinatorPhase → tickComputerPhase (see CellPopulation).
  tickComputerPhase(*this, field, simTick);
}

void Organism::perceive(const BarrenWorld& world, const EnergonField& energon, float cellSize,
                        float halfExtent, const std::vector<Organism>& population,
                        std::uint64_t simTick, float sunIntensity) {
  runPerceptorPhase(*this, world, energon, cellSize, halfExtent, population, simTick,
                    sunIntensity);
}

void Organism::transferEnergy(EnergonField& field, float cellSize, std::uint64_t simTick) {
  (void)field;
  (void)cellSize;
  if (!alive) {
    return;
  }

  if (organismUsesCampNeuronPhases(*this) && hasNeuralAxons()) {
    conveyCampEnergon(*this, field, simTick);
    return;
  }

  if (hasNeuralAxons()) {
    return;
  }

  SkeletonNode* root = findNode(rootNodeId);
  if (root == nullptr) {
    return;
  }

  for (const SkeletonLink& link : links) {
    if (link.energyEta <= 0.0f) {
      continue;
    }
    SkeletonNode* child = findNode(link.childNodeId);
    SkeletonNode* parent = findNode(link.parentNodeId);
    if (child == nullptr || parent == nullptr || child->store.empty()) {
      continue;
    }

    const std::size_t moveCount =
        std::max<std::size_t>(1, static_cast<std::size_t>(static_cast<float>(child->store.size()) *
                                                          link.energyEta));
    const std::size_t actualMove = std::min(moveCount, child->store.size());

    if (parent->id == rootNodeId) {
      for (std::size_t i = 0; i < actualMove; ++i) {
        if (parent->store.size() >= kStemCellStorageMaxBytes) {
          break;
        }
        parent->store.push_back(child->store.back());
        child->store.pop_back();
      }
    } else {
      for (std::size_t i = 0; i < actualMove; ++i) {
        if (parent->store.size() >= kMouthLocalStoreMaxBytes) {
          break;
        }
        parent->store.push_back(child->store.back());
        child->store.pop_back();
      }
    }
  }
}

void Organism::signal(EnergonField& field, std::uint64_t simTick) {
  if (!alive || neuralAxons.empty()) {
    return;
  }
  organism_detail::runMouthSignalPhase(*this, field, simTick);
}

void Organism::transferColony() {}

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

void Organism::emitPreAdvectSignals(std::uint64_t simTick) {
  emitCampPreAdvectSignals(*this, simTick);
}

bool Organism::hasNeuralAxons() const {
  return !neuralAxons.empty();
}

void Organism::finalizeSpawn(std::mt19937& rng) {
  for (NeuralAxon& axon : neuralAxons) {
    initializeDevelopmentalAxonTrust(axon, rng);
  }

  heading = chaosJitterHeading(heading, rng);

  senseRadiusFactor = chaosJitterFloat(kPerceptorSenseRadiusFactor, rng);
  tumbleRateFactor = chaosJitterFloat(kDefaultTumbleRateFactor, rng);
  tumbleTurnFactor = chaosJitterFloat(kDefaultTumbleTurnFactor, rng);
  tumbleChiralityBias = std::clamp(chaosJitterFloat(kDefaultTumbleChiralityBias, rng),
                                   -kTumbleChiralityBiasMax, kTumbleChiralityBiasMax);
  peripheralStoreCapFactor =
      clampWalletCapFactor(chaosJitterFloat(kDefaultPeripheralStoreCapFactor, rng));
  hubStoreCapFactor = clampWalletCapFactor(chaosJitterFloat(kDefaultHubStoreCapFactor, rng));
  equilibriumExportStartUnit =
      std::clamp(chaosJitterFloat(kStemEquilibriumExportStartUnit, rng),
                 kStemEquilibriumExportStartMin, kStemEquilibriumExportStartMax);
  stemStateFuelWeight = std::clamp(chaosJitterFloat(kStemStateFuelWeightSeed, rng), 0.0f, 1.0f);
  perceptorLightWeight = std::clamp(chaosJitterFloat(kPerceptorLightWeightSeed, rng), 0.0f, 1.0f);
  jitterCloacaPaletteBytes(*this, rng);

  for (SkeletonLink& link : links) {
    link.restLength = chaosJitterFloat(link.restLength, rng);
    link.jointAngle = chaosJitterFloat(link.jointAngle, rng);
    link.energyEta = chaosJitterFloat(link.energyEta, rng);
  }

  if (isCamper()) {
    for (SkeletonNode& node : nodes) {
      if (node.neuron == NeuronType::Computer) {
        for (std::size_t i = 0; i < 7; ++i) {
          const int jitter = static_cast<int>(chaosBernoulli(0.5f, rng) ? 1 : -1);
          const int next = static_cast<int>(node.computerRegister[i]) + jitter;
          node.computerRegister[i] = static_cast<std::uint8_t>(
              std::clamp(next, 0, static_cast<int>(kNeuronConfidenceMax)));
        }
        guardComputerNodeRegister(node);
      }
      const int coordJitter = static_cast<int>(chaosBernoulli(0.5f, rng) ? 1 : -1);
      const int coordNext = static_cast<int>(node.coordinatorRegister[0]) + coordJitter;
      node.coordinatorRegister[0] = static_cast<std::uint8_t>(
          std::clamp(coordNext, 0, static_cast<int>(kNeuronConfidenceMax)));
    }
  } else {
    for (SkeletonNode& node : nodes) {
      const int coordJitter = static_cast<int>(chaosBernoulli(0.5f, rng) ? 1 : -1);
      const int coordNext = static_cast<int>(node.coordinatorRegister[0]) + coordJitter;
      node.coordinatorRegister[0] = static_cast<std::uint8_t>(
          std::clamp(coordNext, 0, static_cast<int>(kNeuronConfidenceMax)));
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
  return totalOrganismFuelBytes(*this);
}

std::size_t Organism::computerHubFuelBytes() const {
  return evolab::computerHubFuelBytes(*this);
}

}  // namespace evolab
