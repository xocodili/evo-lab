#include "sim/OrganismHgt.hpp"
#include "sim/StemPhysics.hpp"

#include "sim/CampTopology.hpp"
#include "sim/CellConstants.hpp"
#include "sim/Chaos.hpp"
#include "sim/NeuralAxon.hpp"
#include "sim/NeuronStem.hpp"
#include "sim/StemBinding.hpp"

#include <cmath>
#include <random>

namespace evolab {

namespace {

float distSqXZ(float ax, float az, float bx, float bz) {
  const float dx = ax - bx;
  const float dz = az - bz;
  return dx * dx + dz * dz;
}

bool compatibleDockTarget(const NeuralAxon& axon, const Organism& recipient,
                          const SkeletonNode& target, std::uint32_t liveEndId) {
  if (!target.alive || target.neuron == NeuronType::None) {
    return false;
  }
  if (target.id == liveEndId) {
    return false;
  }
  if (recipient.neuralAxons.size() >= kAxonChannelCapacity) {
    return false;
  }
  if (!stemGlueMatches(kStemGlueLabel, kStemGlueLabel)) {
    return false;
  }
  // Type-blind: an open axon end may dock onto any live cell.
  return true;
}

bool tryPayInsertionCost(Organism& organism, SkeletonNode& node) {
  return stem::trySpendFromCell(organism, node, kHgtInsertionCostBytes);
}

// The recipient's live cell nearest the open end (any type), excluding the dock cell itself.
const SkeletonNode* findClosestLiveCell(const Organism& organism, std::uint32_t excludeId,
                                        float refX, float refZ) {
  const SkeletonNode* closest = nullptr;
  float closestDistSq = 0.0f;
  for (const SkeletonNode& node : organism.nodes) {
    if (!node.alive || node.neuron == NeuronType::None || node.id == excludeId) {
      continue;
    }
    const float distSq = distSqXZ(refX, refZ, node.worldX, node.worldZ);
    if (closest == nullptr || distSq < closestDistSq) {
      closest = &node;
      closestDistSq = distSq;
    }
  }
  return closest;
}

bool completeInternalDock(Organism& organism, NeuralAxon& axon, std::uint32_t dockNodeId) {
  if (axon.uncappedNodeId == axon.srcNodeId) {
    axon.srcNodeId = dockNodeId;
  } else if (axon.uncappedNodeId == axon.dstNodeId) {
    axon.dstNodeId = dockNodeId;
  } else {
    return false;
  }
  axon.uncappedNodeId = 0;
  axon.uncappedNeuronTypeRaw = 0;
  axon.transitArrearsTicks = 0;
  return true;
}

NeuralAxon cloneAxonMotif(const NeuralAxon& stub, std::uint32_t newSrc, std::uint32_t newDst) {
  NeuralAxon edge = stub;
  edge.srcNodeId = newSrc;
  edge.dstNodeId = newDst;
  edge.uncappedNodeId = 0;
  edge.uncappedNeuronTypeRaw = 0;
  edge.transitArrearsTicks = 0;
  edge.pendingSend = {};
  edge.lastReceived = {};
  edge.lastSentByte = 0;
  resetAxonShortTermState(edge);
  return edge;
}

void retireForeignDonorStub(NeuralAxon& stub) {
  stub.uncappedNodeId = 0;
  stub.uncappedNeuronTypeRaw = 0;
  stub.transitArrearsTicks = kNeuronBasalGraceTicks;
  stub.believeWeight = 0.0f;
  stub.feedWeight = 0.01f;
}

bool completeForeignDock(Organism& donor, NeuralAxon& stub, Organism& recipient,
                         std::uint32_t dockNodeId, float uncappedX, float uncappedZ) {
  const std::uint32_t liveEndId = axonLiveEndNodeId(donor, stub);
  const SkeletonNode* liveEnd = donor.findNode(liveEndId);
  SkeletonNode* dockNode = recipient.findNode(dockNodeId);
  if (liveEnd == nullptr || dockNode == nullptr) {
    return false;
  }

  const SkeletonNode* recipientLive =
      findClosestLiveCell(recipient, dockNodeId, uncappedX, uncappedZ);
  if (recipientLive == nullptr) {
    return false;
  }

  const bool uncappedIsSrc = stub.uncappedNodeId == stub.srcNodeId;
  const std::uint32_t newSrc = uncappedIsSrc ? dockNodeId : recipientLive->id;
  const std::uint32_t newDst = uncappedIsSrc ? recipientLive->id : dockNodeId;

  if (recipient.findNeuralAxon(newSrc, newDst) != nullptr) {
    return false;
  }

  if (!tryPayInsertionCost(recipient, *dockNode)) {
    return false;
  }

  recipient.neuralAxons.push_back(cloneAxonMotif(stub, newSrc, newDst));
  retireForeignDonorStub(stub);
  return true;
}

float effectiveDockRate(const HgtDockPassOptions& options) {
  if (options.dockRateOverride >= 0.0f && options.dockRateOverride <= 1.0f) {
    return options.dockRateOverride;
  }
  return kAxonDockRate;
}

struct DockCandidate {
  Organism* recipient = nullptr;
  SkeletonNode* node = nullptr;
  float distSq = 0.0f;
};

bool tryUncappedDock(Organism& owner, NeuralAxon& axon, Organism& recipient,
                     SkeletonNode& dockTarget, float uncappedX, float uncappedZ) {
  const std::uint32_t liveEndId = axonLiveEndNodeId(owner, axon);
  if (liveEndId == 0 ||
      !compatibleDockTarget(axon, recipient, dockTarget, liveEndId)) {
    return false;
  }

  if (&owner == &recipient) {
    const std::uint32_t newSrc =
        axon.uncappedNodeId == axon.srcNodeId ? dockTarget.id : axon.srcNodeId;
    const std::uint32_t newDst =
        axon.uncappedNodeId == axon.dstNodeId ? dockTarget.id : axon.dstNodeId;
    if (owner.findNeuralAxon(newSrc, newDst) != nullptr) {
      return false;
    }
    if (!tryPayInsertionCost(owner, dockTarget)) {
      return false;
    }
    return completeInternalDock(owner, axon, dockTarget.id);
  }

  return completeForeignDock(owner, axon, recipient, dockTarget.id, uncappedX, uncappedZ);
}

std::uint64_t axonDockSalt(const NeuralAxon& axon) {
  return (static_cast<std::uint64_t>(axon.srcNodeId) << 32) |
         static_cast<std::uint64_t>(axon.dstNodeId);
}

}  // namespace

void tickHgtDockPass(std::vector<Organism>& population, float cellSize,
                     const engine::core::random::WorldRandom& random,
                     const HgtDockPassOptions& options) {
  const float dockRadius = cellSize * kAxonDockRadiusFactor;
  const float dockRadiusSq = dockRadius * dockRadius;
  const float dockRate = effectiveDockRate(options);

  for (Organism& owner : population) {
    if (!owner.alive) {
      continue;
    }

    for (NeuralAxon& axon : owner.neuralAxons) {
      if (!axonIsDangling(axon)) {
        continue;
      }

      const std::uint32_t liveEndId = axonLiveEndNodeId(owner, axon);
      if (liveEndId == 0) {
        continue;
      }

      float uncappedX = 0.0f;
      float uncappedZ = 0.0f;
      axonUncappedWorldPos(owner, axon, uncappedX, uncappedZ);

      DockCandidate best;
      for (Organism& recipient : population) {
        if (!recipient.alive) {
          continue;
        }

        for (SkeletonNode& node : recipient.nodes) {
          if (!node.alive || node.neuron == NeuronType::None) {
            continue;
          }
          if (!compatibleDockTarget(axon, recipient, node, liveEndId)) {
            continue;
          }
          const float distSq = distSqXZ(uncappedX, uncappedZ, node.worldX, node.worldZ);
          if (distSq > dockRadiusSq) {
            continue;
          }
          if (best.recipient == nullptr || distSq < best.distSq) {
            best.recipient = &recipient;
            best.node = &node;
            best.distSq = distSq;
          }
        }
      }

      if (best.recipient == nullptr || best.node == nullptr) {
        continue;
      }

      Rng rng = random.stream(engine::core::random::derive(
          static_cast<std::uint64_t>(owner.id) ^ axonDockSalt(axon), kChaosSaltHgtDock));
      if (!chaosBernoulli(dockRate, rng)) {
        continue;
      }

      tryUncappedDock(owner, axon, *best.recipient, *best.node, uncappedX, uncappedZ);
    }
  }
}

int countDanglingAxons(const Organism& organism) {
  int count = 0;
  for (const NeuralAxon& axon : organism.neuralAxons) {
    if (axonIsDangling(axon)) {
      ++count;
    }
  }
  return count;
}

int countForeignInsertions(const Organism& recipient, std::size_t baselineAxonCount) {
  if (recipient.neuralAxons.size() <= baselineAxonCount) {
    return 0;
  }
  return static_cast<int>(recipient.neuralAxons.size() - baselineAxonCount);
}

}  // namespace evolab
