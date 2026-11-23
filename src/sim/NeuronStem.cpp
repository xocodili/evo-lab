#include "sim/NeuronStem.hpp"
#include "sim/StemPhysics.hpp"

#include "sim/CampTopology.hpp"
#include "sim/CellConstants.hpp"
#include "sim/Chaos.hpp"
#include "sim/EnergonString.hpp"
#include "sim/WorldConstants.hpp"

#include "engine/core/kinematics/Math.hpp"

#include <algorithm>
#include <cmath>
#include <random>
#include <cstdint>

namespace evolab {

namespace {

float effectiveStemBindRate(const StemBindAttempt& attempt) {
  if (attempt.bindRateOverride >= 0.0f && attempt.bindRateOverride <= 1.0f) {
    return attempt.bindRateOverride;
  }
  return kStemBindRateDefault;
}

// Bind cost is paid by whichever cell can afford it (no cell type named).
bool tryPayStemBindCost(Organism& organism, std::uint32_t cost) {
  if (cost == 0) {
    return true;
  }
  SkeletonNode* payer = nullptr;
  for (SkeletonNode& node : organism.nodes) {
    if (node.alive && (payer == nullptr || node.store.size() > payer->store.size())) {
      payer = &node;
    }
  }
  return payer != nullptr && stem::trySpendFromCell(organism, *payer, cost);
}

}  // namespace

namespace {

}  // namespace

bool stemGlueMatches(std::uint8_t glueA, std::uint8_t glueB) {
  return glueA == kStemGlueLabel && glueB == kStemGlueLabel;
}

std::uint8_t inferStemHubSlotFromAngle(float heading, float jointAngle) {
  using engine::core::kinematics::normalizeAngle;
  float bestDelta = 1e9f;
  std::uint8_t bestSlot = 0;
  for (std::uint8_t slot = 0; slot < kWorldHubSocketCount; ++slot) {
    const float expected = hubSocketAngleRad(heading, slot);
    const float delta = std::fabs(normalizeAngle(jointAngle - expected));
    if (delta < bestDelta) {
      bestDelta = delta;
      bestSlot = slot;
    }
  }
  return bestSlot;
}

bool hubSlotTaken(const Organism& organism, std::uint32_t hubNodeId, std::uint8_t slot) {
  for (const SkeletonLink& link : organism.links) {
    if (link.parentNodeId != hubNodeId) {
      continue;
    }
    if (inferStemHubSlotFromAngle(organism.heading, link.jointAngle) == slot) {
      return true;
    }
  }
  return false;
}

int nextFreeHubSlot(const Organism& organism, std::uint32_t hubNodeId) {
  for (std::uint8_t slot = 0; slot < kWorldHubSocketCount; ++slot) {
    if (!hubSlotTaken(organism, hubNodeId, slot)) {
      return static_cast<int>(slot);
    }
  }
  return -1;
}

StemBindResult tryStemBindPeripheralToHub(Organism& organism, std::uint32_t hubNodeId,
                                          std::uint32_t peripheralNodeId, std::uint8_t hubSlot,
                                          float restLength, float heading,
                                          const StemBindAttempt& attempt, Rng& rng,
                                          Organism* payer) {
  StemBindResult result;
  if (!stemGlueMatches(kStemGlueLabel, kStemGlueLabel)) {
    return result;
  }
  if (hubSlot >= kWorldHubSocketCount || hubSlotTaken(organism, hubNodeId, hubSlot)) {
    return result;
  }
  const SkeletonNode* hub = organism.findNode(hubNodeId);
  const SkeletonNode* peripheral = organism.findNode(peripheralNodeId);
  if (hub == nullptr || peripheral == nullptr || !hub->alive || !peripheral->alive) {
    return result;
  }
  if (hub->id == peripheral->id) {
    return result;
  }
  for (const SkeletonLink& link : organism.links) {
    if (link.parentNodeId == hubNodeId && link.childNodeId == peripheralNodeId) {
      return result;
    }
  }

  if (attempt.requireEntropy && !chaosBernoulli(effectiveStemBindRate(attempt), rng)) {
    return result;
  }
  if (attempt.requirePayment && payer != nullptr &&
      !tryPayStemBindCost(*payer, attempt.bindCostBytes)) {
    return result;
  }

  SkeletonLink link;
  link.parentNodeId = hubNodeId;
  link.childNodeId = peripheralNodeId;
  link.restLength = restLength;
  link.jointAngle = hubSocketAngleRad(heading, hubSlot);
  link.energyEta = 0.0f;
  link.muscleBundle = true;
  organism.links.push_back(link);

  StemBindRecord record;
  record.hubNodeId = hubNodeId;
  record.peripheralNodeId = peripheralNodeId;
  record.hubSlot = hubSlot;
  record.peripheralFace = static_cast<std::uint8_t>(StemFace::North);
  record.restLength = restLength;
  record.muscleBundle = true;
  organism.stemAssembly.binds.push_back(record);

  result.ok = true;
  result.record = record;
  return result;
}

StemChainBindResult tryStemBindChainSegment(Organism& organism, std::uint32_t parentNodeId,
                                            std::uint32_t childNodeId, float segmentAngleOffset,
                                            float restLength, float heading,
                                            const StemBindAttempt& attempt, Rng& rng,
                                            Organism* payer) {
  StemChainBindResult result;
  if (!stemGlueMatches(kStemGlueLabel, kStemGlueLabel)) {
    return result;
  }
  const SkeletonNode* parent = organism.findNode(parentNodeId);
  const SkeletonNode* child = organism.findNode(childNodeId);
  if (parent == nullptr || child == nullptr || !parent->alive || !child->alive) {
    return result;
  }
  if (parent->id == child->id) {
    return result;
  }
  for (const SkeletonLink& link : organism.links) {
    if (link.parentNodeId == parentNodeId && link.childNodeId == childNodeId) {
      result.ok = true;
      return result;
    }
  }

  if (attempt.requireEntropy && !chaosBernoulli(effectiveStemBindRate(attempt), rng)) {
    return result;
  }
  if (attempt.requirePayment && payer != nullptr &&
      !tryPayStemBindCost(*payer, attempt.bindCostBytes)) {
    return result;
  }

  using engine::core::kinematics::normalizeAngle;
  SkeletonLink link;
  link.parentNodeId = parentNodeId;
  link.childNodeId = childNodeId;
  link.restLength = restLength;
  link.jointAngle = normalizeAngle(heading + segmentAngleOffset);
  link.energyEta = 0.0f;
  link.muscleBundle = true;
  organism.links.push_back(link);

  StemChainRecord record;
  record.parentNodeId = parentNodeId;
  record.childNodeId = childNodeId;
  record.segmentAngleOffset = segmentAngleOffset;
  record.restLength = restLength;
  record.muscleBundle = true;
  organism.stemAssembly.chains.push_back(record);

  result.ok = true;
  result.record = record;
  return result;
}

SkeletonNode* findNeuronNode(Organism& organism, NeuronType type, bool requireAlive) {
  for (SkeletonNode& node : organism.nodes) {
    if (node.neuron != type) {
      continue;
    }
    if (requireAlive && !node.alive) {
      continue;
    }
    return &node;
  }
  return nullptr;
}

const SkeletonNode* findNeuronNode(const Organism& organism, NeuronType type,
                                   bool requireAlive) {
  return findNeuronNode(const_cast<Organism&>(organism), type, requireAlive);
}

void consumeFuelBack(std::vector<std::uint8_t>& storage, std::size_t count) {
  if (count == 0 || storage.empty()) {
    return;
  }
  const std::size_t removeCount = std::min(storage.size(), count);
  storage.erase(storage.end() - static_cast<std::ptrdiff_t>(removeCount), storage.end());
}

}  // namespace evolab

namespace evolab {

void endowCampNodes(Organism& organism, std::size_t storageBytes) {
  for (SkeletonNode& node : organism.nodes) {
    node.store.clear();
  }
  stem::endowOrganism(organism, storageBytes);
}

}  // namespace evolab
