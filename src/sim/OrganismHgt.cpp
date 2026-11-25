#include "sim/OrganismHgt.hpp"
#include "sim/StemPhysics.hpp"

#include "sim/CampTopology.hpp"
#include "sim/CellConstants.hpp"
#include "sim/Chaos.hpp"
#include "sim/NeuralAxon.hpp"
#include "sim/NeuronStem.hpp"
#include "sim/StemBinding.hpp"

#include <algorithm>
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
  if (recipient.neuralAxons.size() >= kOrganismAxonCeiling) {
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

// A docked or grafted axon is an ordinary energy axon, whatever it was before: a former cord (an
// open cord left by a failed cut) no longer has a pump, so it must be moved by convey like any
// other. Its cord-only telemetry is cleared; the register sync gives both ends ordinary gate
// slots for each other on the next convey.
void becomeOrdinaryEnergyAxon(NeuralAxon& axon) {
  axon.cord = false;
  axon.lastGate = 1.0f;
  axon.lastCarriedBytes = 0;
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
  becomeOrdinaryEnergyAxon(axon);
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
  becomeOrdinaryEnergyAxon(edge);
  return edge;
}

// A literal graft (horizontal transfer of a cell): the donor cell that holds the stub's live end
// moves, whole, onto the recipient. It keeps its store, genes and debt; the stub becomes the axon
// joining it to the recipient cell it touched. The recipient's touching cell pays the insertion,
// and the move itself is a conversion, so the grafted store pays the world entropy rate as heat.
struct GraftRequest {
  std::size_t donorIndex = 0;
  std::size_t recipientIndex = 0;
  std::uint32_t stubSrc = 0;
  std::uint32_t stubDst = 0;
  std::uint32_t dockNodeId = 0;
};

bool applyGraft(std::vector<Organism>& population, EnergonField& field,
                const GraftRequest& request, const engine::core::random::WorldRandom& random) {
  Organism& donor = population[request.donorIndex];
  Organism& recipient = population[request.recipientIndex];
  if (!donor.alive || !recipient.alive || &donor == &recipient) {
    return false;
  }
  NeuralAxon* stub = donor.findNeuralAxon(request.stubSrc, request.stubDst);
  if (stub == nullptr || !axonIsDangling(*stub)) {
    return false;  // already used, or rewired earlier in this pass
  }
  const std::uint32_t liveEndId = axonLiveEndNodeId(donor, *stub);
  SkeletonNode* donorCell = donor.findNode(liveEndId);
  SkeletonNode* dockNode = recipient.findNode(request.dockNodeId);
  if (donorCell == nullptr || !donorCell->alive || donorCell->neuron == NeuronType::None ||
      dockNode == nullptr || !dockNode->alive || dockNode->neuron == NeuronType::None) {
    return false;
  }
  if (recipient.nodes.size() >= kOrganismCellCeiling ||
      recipient.neuralAxons.size() >= kOrganismAxonCeiling) {
    return false;
  }
  if (!tryPayInsertionCost(recipient, *dockNode)) {
    return false;
  }

  const bool liveEndIsSrc = stub->srcNodeId == liveEndId;
  const NeuralAxon stubCopy = *stub;
  const std::uint32_t newId = [&] {
    std::uint32_t maxId = 0;
    for (const SkeletonNode& node : recipient.nodes) {
      maxId = std::max(maxId, node.id);
    }
    return maxId + 1;
  }();

  // The cell, as it is. Its store moves with it (booked as graft out / graft in).
  SkeletonNode grafted = *donorCell;
  grafted.id = newId;
  grafted.ledgerIngested = 0;
  grafted.ledgerAxonIn = 0;
  grafted.ledgerAxonOut = 0;
  grafted.ledgerSpent = 0;
  grafted.ledgerReleased = 0;
  grafted.ledgerBirthIn = 0;
  grafted.ledgerBirthOut = 0;
  grafted.ledgerDiscarded = 0;
  grafted.ledgerGraftOut = 0;
  grafted.ledgerGraftIn = grafted.store.size();
  grafted.ateThisTick = false;
  // Its register slots were keyed by the donor's cell ids, which mean other cells (or nothing) in
  // the recipient: they are dropped, and its new neighbours start at the template defaults.
  remapRegisterSlots(grafted.energyRegister, {});
  grafted.registerUpkeepPaidTotal = 0;

  // The donor loses the cell: its slot stays as a dead placeholder so the donor's other axons
  // on it follow the ordinary death rules (dangling if their far end lives, else removed).
  donorCell->ledgerGraftOut += donorCell->store.size();
  donorCell->store.clear();
  donorCell->debtBytes = 0;
  donor.neuralAxons.erase(
      std::remove_if(donor.neuralAxons.begin(), donor.neuralAxons.end(),
                     [&](const NeuralAxon& axon) {
                       return axon.srcNodeId == stubCopy.srcNodeId &&
                              axon.dstNodeId == stubCopy.dstNodeId;
                     }),
      donor.neuralAxons.end());
  transitionAxonsOnNeuronDeath(donor, *donorCell);
  donorCell->alive = false;
  donorCell->neuron = NeuronType::None;

  // Attach: a bone from the touching cell, and the stub as the joining axon.
  Rng rng = random.stream(engine::core::random::derive(
      (static_cast<std::uint64_t>(recipient.id) << 32) ^ newId, kChaosSaltHgtDock));
  SkeletonLink bone;
  bone.parentNodeId = dockNode->id;
  bone.childNodeId = newId;
  bone.restLength = recipient.links.empty() ? nominalBoneLength(kWorldCellSize)
                                            : recipient.links.front().restLength;
  bone.jointAngle = rng.signedUnit() * 3.14159265f;
  recipient.links.push_back(bone);
  recipient.nodes.push_back(grafted);
  recipient.neuralAxons.push_back(liveEndIsSrc ? cloneAxonMotif(stubCopy, newId, request.dockNodeId)
                                               : cloneAxonMotif(stubCopy, request.dockNodeId, newId));
  recipient.kinematicsSkeletonScratchValid_ = false;

  // Entropy of the move: the world rate of the grafted store is lost as heat.
  SkeletonNode& placed = recipient.nodes.back();
  const auto loss = static_cast<std::uint32_t>(
      rng.roundStochastic(static_cast<float>(placed.store.size()) * kConversionLossRate));
  if (loss > 0) {
    stem::trySpendFromCell(recipient, placed, std::min<std::uint32_t>(
                                                  loss, static_cast<std::uint32_t>(placed.store.size())));
  }

  // The donor lost a cell, so the organism-death rule applies to it as on any other death path:
  // left with no live functional cell, it is dead and what its nodes still hold goes to the field.
  stem::settleOrganismDeath(donor, field, rng);
  return true;
}

float effectiveDockRate(const HgtDockPassOptions& options) {
  if (options.dockRateOverride >= 0.0f && options.dockRateOverride <= 1.0f) {
    return options.dockRateOverride;
  }
  return kAxonDockRate;
}

struct DockCandidate {
  std::size_t recipientIndex = 0;
  Organism* recipient = nullptr;
  SkeletonNode* node = nullptr;
  float distSq = 0.0f;
};

// Internal docks (an organism reconnecting its own open end) apply now. Foreign contact is
// queued as a graft and applied after the pass, because a graft changes the donor's and the
// recipient's cell and axon lists.
bool tryUncappedDock(Organism& owner, NeuralAxon& axon, Organism& recipient,
                     SkeletonNode& dockTarget, std::vector<GraftRequest>& grafts,
                     std::size_t ownerIndex, std::size_t recipientIndex) {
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

  GraftRequest request;
  request.donorIndex = ownerIndex;
  request.recipientIndex = recipientIndex;
  request.stubSrc = axon.srcNodeId;
  request.stubDst = axon.dstNodeId;
  request.dockNodeId = dockTarget.id;
  grafts.push_back(request);
  return true;
}

std::uint64_t axonDockSalt(const NeuralAxon& axon) {
  return (static_cast<std::uint64_t>(axon.srcNodeId) << 32) |
         static_cast<std::uint64_t>(axon.dstNodeId);
}

}  // namespace

void tickHgtDockPass(std::vector<Organism>& population, EnergonField& field, float cellSize,
                     const engine::core::random::WorldRandom& random,
                     const HgtDockPassOptions& options) {
  const float dockRadius = cellSize * kAxonDockRadiusFactor;
  const float dockRadiusSq = dockRadius * dockRadius;
  const float dockRate = effectiveDockRate(options);

  std::vector<GraftRequest> grafts;
  for (std::size_t ownerIndex = 0; ownerIndex < population.size(); ++ownerIndex) {
    Organism& owner = population[ownerIndex];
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
      for (std::size_t recipientIndex = 0; recipientIndex < population.size(); ++recipientIndex) {
        Organism& recipient = population[recipientIndex];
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
            best.recipientIndex = recipientIndex;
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

      tryUncappedDock(owner, axon, *best.recipient, *best.node, grafts, ownerIndex,
                      best.recipientIndex);
    }
  }
  for (const GraftRequest& graft : grafts) {
    applyGraft(population, field, graft, random);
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
