#include "sim/NeuralAxon.hpp"

#include "sim/CampTopology.hpp"
#include "sim/CellConstants.hpp"
#include "sim/NeuronSignal.hpp"
#include "sim/Organism.hpp"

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
  // Through the ordinary write path, at the tick of the axon's last transmission (the death tick
  // for a connected axon, which emitSignals wrote this tick).
  writeAxonSignal(axon, 0, axon.lastReceived.tick);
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
    axon.everJoined = true;  // D220: it was joined (capped, both ends live); its end is left open
    axon.uncappedWorldX = deadNode.worldX;
    axon.uncappedWorldZ = deadNode.worldZ;
    axon.transitArrearsTicks = 0;
  }
}

}  // namespace evolab
