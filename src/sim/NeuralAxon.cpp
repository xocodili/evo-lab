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

void silenceAxonFromDeadCell(NeuralAxon& axon) {
  // Through the ordinary write path, so the short-term state sees a 0 sent: a 0 is delivered as
  // exactly 0 whatever the efficacy, and with no activity it neither depletes nor facilitates.
  // It is written at the tick of the axon's last transmission (the death tick for a connected
  // axon, which emitSignals wrote this tick), so no recovery time is credited either.
  writeAxonConfidence(axon, 0, axon.stpPrimed ? axon.stpLastTick : axon.lastReceived.tick);
}

void transitionAxonsOnNeuronDeath(Organism& organism, const SkeletonNode& deadNode) {
  // Every axon is also a bone (2026-11-26, AxonBones.hpp), and a dying cell keeps its bones
  // until it is deleted at the end of its tick (D55, stem::disposeDeadCells, which then frees
  // its axons or deletes them): no axon on the cell is removed here. A capped axon opens
  // at the dead cell (as before); one already open (its other end died first) stays, a bone of
  // dead tissue with no live end, which carries nothing and costs nothing (stem::payUpkeep).
  // A dead cell's light goes out (D66, 2026-11-27): every outbound axon of it carries 0 from
  // this moment, open or not, so no receiver reads the last byte it sent alive, now or after
  // the cell is deleted (nothing writes a dangling axon again).
  for (NeuralAxon& axon : organism.neuralAxons) {
    if (axon.srcNodeId == deadNode.id) {
      silenceAxonFromDeadCell(axon);
    }
  }
  for (NeuralAxon& axon : organism.neuralAxons) {
    if ((axon.srcNodeId != deadNode.id && axon.dstNodeId != deadNode.id) ||
        axon.uncappedNodeId != 0) {
      continue;
    }
    axon.uncappedNodeId = deadNode.id;
    axon.uncappedWorldX = deadNode.worldX;
    axon.uncappedWorldZ = deadNode.worldZ;
    axon.transitArrearsTicks = 0;
  }
}

void resetAxonShortTermState(NeuralAxon& axon) {
  axon.stpResource = 1.0f;
  axon.stpFacilitation = axon.stpUse;
  axon.stpLastEfficacy = 1.0f;
  axon.stpLastTick = 0;
  axon.stpPrimed = false;
}

void jitterAxonShortTermGenes(NeuralAxon& axon, float entropyRate, Rng& rng) {
  axon.stpUse = std::clamp(chaosJitterFloat(axon.stpUse, entropyRate, rng), 1.0e-4f, 1.0f);
  axon.stpRecoveryTicks =
      std::max(chaosJitterFloat(axon.stpRecoveryTicks, entropyRate, rng), 1.0e-2f);
  axon.stpFacilitationTicks =
      std::max(chaosJitterFloat(axon.stpFacilitationTicks, entropyRate, rng), 1.0e-2f);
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
                                     static_cast<float>(kSignalLevelMax));

  // Use: release depletes resource; activity facilitates the next release.
  axon.stpResource = std::clamp(x - u * x * activity, 0.0f, 1.0f);
  axon.stpFacilitation = std::clamp(u + use * (1.0f - u) * activity, 0.0f, 1.0f);
  axon.stpLastEfficacy = efficacy;
  axon.stpLastTick = simTick;
  axon.stpPrimed = true;
  return static_cast<std::uint8_t>(std::lround(delivered));
}

void seedAxonPhysicalGenes(NeuralAxon& axon, float entropyRate, Rng& rng) {
  axon.stpUse = kAxonStpUseSeed;
  axon.stpRecoveryTicks = kAxonStpRecoveryTicksSeed;
  axon.stpFacilitationTicks = kAxonStpFacilitationTicksSeed;
  jitterAxonShortTermGenes(axon, entropyRate, rng);
}

}  // namespace evolab
