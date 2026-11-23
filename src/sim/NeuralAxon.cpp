#include "sim/NeuralAxon.hpp"

#include "sim/CampTopology.hpp"
#include "sim/CellConstants.hpp"
#include "sim/Chaos.hpp"
#include "sim/NeuronSignal.hpp"
#include "sim/Organism.hpp"

#include <algorithm>
#include <cmath>

namespace evolab {

bool axonMarkedForPruning(const NeuralAxon& axon) {
  return axon.transitArrearsTicks >= kNeuronBasalGraceTicks;
}

bool axonIsDangling(const NeuralAxon& axon) {
  return axon.uncappedNodeId != 0;
}

bool axonEndpointLive(const Organism& organism, const NeuralAxon& axon, bool isSrc) {
  const std::uint32_t nodeId = isSrc ? axon.srcNodeId : axon.dstNodeId;
  if (axon.uncappedNodeId == nodeId) {
    return false;
  }
  const SkeletonNode* node = organism.findNode(nodeId);
  return node != nullptr && node->alive;
}

std::uint32_t axonLiveEndNodeId(const Organism& organism, const NeuralAxon& axon) {
  if (axonEndpointLive(organism, axon, true)) {
    return axon.srcNodeId;
  }
  if (axonEndpointLive(organism, axon, false)) {
    return axon.dstNodeId;
  }
  return 0;
}

void axonUncappedWorldPos(const Organism& organism, const NeuralAxon& axon, float& wx, float& wz) {
  if (axon.uncappedNodeId != 0) {
    const SkeletonNode* node = organism.findNode(axon.uncappedNodeId);
    if (node != nullptr) {
      wx = node->worldX;
      wz = node->worldZ;
      return;
    }
  }
  wx = axon.uncappedWorldX;
  wz = axon.uncappedWorldZ;
}

void transitionAxonsOnNeuronDeath(Organism& organism, const SkeletonNode& deadNode) {
  for (auto it = organism.neuralAxons.begin(); it != organism.neuralAxons.end();) {
    NeuralAxon& axon = *it;
    const bool touchesDead =
        axon.srcNodeId == deadNode.id || axon.dstNodeId == deadNode.id;
    if (!touchesDead) {
      ++it;
      continue;
    }

    const std::uint32_t otherId =
        axon.srcNodeId == deadNode.id ? axon.dstNodeId : axon.srcNodeId;
    const SkeletonNode* other = organism.findNode(otherId);
    if (other == nullptr || !other->alive || axon.uncappedNodeId != 0) {
      it = organism.neuralAxons.erase(it);
      continue;
    }

    axon.uncappedNodeId = deadNode.id;
    axon.uncappedWorldX = deadNode.worldX;
    axon.uncappedWorldZ = deadNode.worldZ;
    axon.transitArrearsTicks = 0;
    ++it;
  }
}

void resetAxonShortTermState(NeuralAxon& axon) {
  axon.stpResource = 1.0f;
  axon.stpFacilitation = axon.stpUse;
  axon.stpLastEfficacy = 1.0f;
  axon.stpLastTick = 0;
  axon.stpPrimed = false;
}

void jitterAxonShortTermGenes(NeuralAxon& axon, Rng& rng) {
  axon.stpUse = std::clamp(chaosJitterFloat(axon.stpUse, rng), 1.0e-4f, 1.0f);
  axon.stpRecoveryTicks = std::max(chaosJitterFloat(axon.stpRecoveryTicks, rng), 1.0e-2f);
  axon.stpFacilitationTicks = std::max(chaosJitterFloat(axon.stpFacilitationTicks, rng), 1.0e-2f);
  resetAxonShortTermState(axon);
}

std::uint8_t transmitThroughShortTermPlasticity(NeuralAxon& axon, std::uint8_t sentByte,
                                                std::uint64_t simTick) {
  const float use = std::max(axon.stpUse, 1.0e-4f);
  const float elapsed =
      axon.stpPrimed && simTick > axon.stpLastTick ? static_cast<float>(simTick - axon.stpLastTick)
                                                   : (axon.stpPrimed ? 0.0f : 1.0e6f);
  // Recover toward rest since the last transmission: x -> 1, u -> U.
  const float recoverD = std::exp(-elapsed / std::max(axon.stpRecoveryTicks, 1.0e-2f));
  const float recoverF = std::exp(-elapsed / std::max(axon.stpFacilitationTicks, 1.0e-2f));
  const float x = 1.0f - (1.0f - axon.stpResource) * recoverD;
  const float u = use + (axon.stpFacilitation - use) * recoverF;

  // Efficacy is release relative to rest (u x / U): 1 at rest, < 1 depressed, > 1 facilitated.
  const float efficacy = u * x / use;
  const float activity = confidenceToUnit(sentByte);
  const float delivered = std::clamp(static_cast<float>(sentByte) * efficacy, 0.0f,
                                     static_cast<float>(kNeuronConfidenceMax));

  // Use: release depletes resource; activity facilitates the next release.
  axon.stpResource = std::clamp(x - u * x * activity, 0.0f, 1.0f);
  axon.stpFacilitation = std::clamp(u + use * (1.0f - u) * activity, 0.0f, 1.0f);
  axon.stpLastEfficacy = efficacy;
  axon.stpLastTick = simTick;
  axon.stpPrimed = true;
  return static_cast<std::uint8_t>(std::lround(delivered));
}

void seedAxonPhysicalGenes(NeuralAxon& axon, Rng& rng) {
  axon.etaEnergy = chaosJitterFloat(kDefaultNeuralAxonEta, rng);
  axon.stpUse = kAxonStpUseSeed;
  axon.stpRecoveryTicks = kAxonStpRecoveryTicksSeed;
  axon.stpFacilitationTicks = kAxonStpFacilitationTicksSeed;
  jitterAxonShortTermGenes(axon, rng);
}

}  // namespace evolab
