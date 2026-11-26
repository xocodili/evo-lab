#include "sim/StemPhysics.hpp"

#include "sim/CellConstants.hpp"
#include "sim/Chaos.hpp"
#include "sim/EnergonInformation.hpp"
#include "sim/EnergonString.hpp"
#include "sim/NeuralAxon.hpp"
#include "sim/Capacities.hpp"
#include "sim/NeuronSignal.hpp"
#include "sim/StemPhysicsConstants.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

namespace evolab::stem {

namespace {

// Every live cell is a cell, whatever its type, including an undifferentiated stem cell (a
// placenta): it pays basal, conveys and learns like any other. A dead cell is not.
bool isCell(const SkeletonNode& node) {
  return node.alive;
}

float clamp01f(float v) { return std::clamp(v, 0.0f, 1.0f); }

float jitterSigned(float value, Rng& rng) {
  return value + rng.range(-kSignedGeneJitter, kSignedGeneJitter);
}

// The delivered byte relative to the axon's own recent mean (no fixed decode centre).
float signalDeviation(const NeuralAxon& axon) {
  const auto byte = static_cast<float>(axon.lastReceived.byte);
  const float baseline = axon.preMeanPrimed ? axon.preMean : byte;
  return (byte - baseline) / static_cast<float>(kNeuronConfidenceMax);
}

// Both ends of a capped axon, if both are live cells.
bool axonConnected(Organism& organism, const NeuralAxon& axon, SkeletonNode*& src,
                   SkeletonNode*& dst) {
  if (axon.uncappedNodeId != 0) {
    return false;
  }
  src = organism.findNode(axon.srcNodeId);
  dst = organism.findNode(axon.dstNodeId);
  return src != nullptr && dst != nullptr && isCell(*src) && isCell(*dst);
}

// Fixed per-tick upkeep the cell must pay: its own basal plus every inbound connected axon.
std::uint32_t fixedUpkeepPerTick(const Organism& organism, const SkeletonNode& node) {
  std::uint32_t upkeep = kStemCellBasalCostPerTick;
  for (const NeuralAxon& axon : organism.neuralAxons) {
    if (axon.dstNodeId == node.id && axon.uncappedNodeId == 0) {
      upkeep += kAxonTransitBasalCostPerTick;
    }
  }
  return upkeep;
}

float activationBiasSeed(const SkeletonNode& node) {
  // Gen-0 seed only (authored starting point). Evolution moves the gene from here.
  switch (node.neuron) {
    case NeuronType::Perceptor:
      return kActivationBiasSeedPerceptor;
    case NeuronType::Mouth:
      return kActivationBiasSeedMouth;
    case NeuronType::Actuator:
      return kActivationBiasSeedActuator;
    default:
      return kActivationBiasSeedOther;
  }
}

void resetAxonLearned(NeuralAxon& axon) {
  axon.believeWeight = axon.believeWeightGene;
  axon.feedWeight = axon.feedWeightGene;
  axon.eligibility = 0.0f;
  axon.preMean = 0.0f;
  axon.preMeanPrimed = false;
  axon.lastCarriedBytes = 0;
  axon.upkeepDebtBytes = 0;
  axon.transitArrearsTicks = 0;
}

void releaseUnitsToField(Organism& organism, SkeletonNode& node, EnergonField& field,
                         std::uint64_t units, Rng& rng) {
  if (units == 0) {
    return;
  }
  // Value is energy: units carry kStorageUnitFieldValue each. Pack into hot bytes (255) with
  // one partial byte; the rounding remainder is heat.
  const double totalValue = static_cast<double>(units) * kStorageUnitFieldValue;
  std::vector<std::uint8_t> bytes;
  double remaining = totalValue;
  while (remaining >= 255.0) {
    bytes.push_back(255);
    remaining -= 255.0;
  }
  if (remaining >= 1.0) {
    bytes.push_back(static_cast<std::uint8_t>(std::floor(remaining)));
  }
  std::size_t offset = 0;
  while (offset < bytes.size()) {
    const int chunk =
        static_cast<int>(std::min<std::size_t>(bytes.size() - offset, kEnergonMaxBytesPerBlob));
    EnergonBlob blob;
    energonBlobAssignBytes(blob, bytes.data() + offset, chunk);
    blob.initialBytes = static_cast<std::uint8_t>(chunk);
    blob.origin = EnergonOrigin::Fragment;
    blob.x = node.worldX;
    blob.z = node.worldZ;
    blob.y = node.worldY;
    blob.grounded = true;
    blob.onWet = true;
    energonAssignGroundedTtl(blob, field.config(), true, 1.0f);
    if (chunk > 1) {
      energonBlobLayoutSegment(blob, kWorldCellSize, rng.range(0.0f, kTwoPi));
    } else {
      energonBlobInitPoint(blob);
    }
    field.injectBlob(blob);
    offset += static_cast<std::size_t>(chunk);
  }
  double releasedValue = 0.0;
  for (std::uint8_t b : bytes) {
    releasedValue += b;
  }
  const auto releasedUnits = std::min<std::uint64_t>(
      units, static_cast<std::uint64_t>(std::floor(releasedValue / kStorageUnitFieldValue)));
  organism.ledgerHeat += units - releasedUnits;
  organism.ledgerReleasedToField += releasedUnits;
}

// Death recycling (D35): every dying cell's last act, all at once. Each passes its store over
// every connected axon (either direction) whose other end is a live cell that is not dying too:
// at most the axon's bandwidth, at most the receiver's room, never more than it holds. The
// share is a progressive fill from the same start-of-phase stores: every axon's flow rises in
// proportion to its bandwidth until its own bandwidth, its sender's store or its receiver's
// room runs out, and the others keep rising; so no neighbour gets first claim and only what
// truly cannot be passed is left for the field. Each passed byte pays the hop loss as heat.
void recycleDyingStores(Organism& organism, const std::vector<SkeletonNode*>& dying, Rng& rng) {
  const auto isDying = [&](const SkeletonNode* node) {
    return std::find(dying.begin(), dying.end(), node) != dying.end();
  };
  const std::size_t axonCount = organism.neuralAxons.size();
  std::vector<SkeletonNode*> fromOf(axonCount, nullptr);
  std::vector<SkeletonNode*> toOf(axonCount, nullptr);
  std::vector<double> bandwidthOf(axonCount, 0.0);
  std::vector<SkeletonNode*> senders;
  std::vector<SkeletonNode*> receivers;
  for (std::size_t k = 0; k < axonCount; ++k) {
    SkeletonNode* src = nullptr;
    SkeletonNode* dst = nullptr;
    if (!axonConnected(organism, organism.neuralAxons[k], src, dst)) {
      continue;
    }
    const bool srcDying = isDying(src);
    const bool dstDying = isDying(dst);
    if (srcDying == dstDying) {
      continue;  // no death on this axon, or both ends dying (no live receiver)
    }
    SkeletonNode* from = srcDying ? src : dst;
    SkeletonNode* to = srcDying ? dst : src;
    if (from->store.empty()) {
      continue;
    }
    fromOf[k] = from;
    toOf[k] = to;
    bandwidthOf[k] = static_cast<double>(axonFeedBandwidth(organism.neuralAxons[k]));
    if (std::find(senders.begin(), senders.end(), from) == senders.end()) {
      senders.push_back(from);
    }
    if (std::find(receivers.begin(), receivers.end(), to) == receivers.end()) {
      receivers.push_back(to);
    }
  }
  if (senders.empty()) {
    return;
  }

  // Limits at each end (start-of-phase): what a sender holds, a receiver's room.
  std::vector<double> senderLeft(senders.size());
  for (std::size_t i = 0; i < senders.size(); ++i) {
    senderLeft[i] = static_cast<double>(senders[i]->store.size());
  }
  std::vector<double> receiverLeft(receivers.size());
  for (std::size_t i = 0; i < receivers.size(); ++i) {
    const std::size_t cap = cellCapacity(organism, *receivers[i]);
    const std::size_t held = receivers[i]->store.size();
    receiverLeft[i] = static_cast<double>(cap > held ? cap - held : 0);
  }
  const auto senderIndex = [&](std::size_t k) {
    return static_cast<std::size_t>(std::find(senders.begin(), senders.end(), fromOf[k]) -
                                    senders.begin());
  };
  const auto receiverIndex = [&](std::size_t k) {
    return static_cast<std::size_t>(std::find(receivers.begin(), receivers.end(), toOf[k]) -
                                    receivers.begin());
  };

  // Progressive fill: all active axons rise together (flow = level x bandwidth) until a limit
  // binds; the axons on that limit stop, the rest continue. At most one round per limit.
  constexpr double kEps = 1.0e-9;
  std::vector<double> want(axonCount, 0.0);
  std::vector<bool> active(axonCount, false);
  for (std::size_t k = 0; k < axonCount; ++k) {
    active[k] = fromOf[k] != nullptr;
  }
  for (std::size_t round = 0; round <= axonCount + senders.size() + receivers.size(); ++round) {
    std::vector<double> senderRate(senders.size(), 0.0);
    std::vector<double> receiverRate(receivers.size(), 0.0);
    bool anyActive = false;
    for (std::size_t k = 0; k < axonCount; ++k) {
      if (!active[k]) {
        continue;
      }
      anyActive = true;
      senderRate[senderIndex(k)] += bandwidthOf[k];
      receiverRate[receiverIndex(k)] += bandwidthOf[k];
    }
    if (!anyActive) {
      break;
    }
    double step = 1.0e300;
    for (std::size_t k = 0; k < axonCount; ++k) {
      if (active[k]) {
        step = std::min(step, (bandwidthOf[k] - want[k]) / bandwidthOf[k]);
      }
    }
    for (std::size_t i = 0; i < senders.size(); ++i) {
      if (senderRate[i] > 0.0) {
        step = std::min(step, senderLeft[i] / senderRate[i]);
      }
    }
    for (std::size_t i = 0; i < receivers.size(); ++i) {
      if (receiverRate[i] > 0.0) {
        step = std::min(step, receiverLeft[i] / receiverRate[i]);
      }
    }
    step = std::max(0.0, step);
    for (std::size_t k = 0; k < axonCount; ++k) {
      if (active[k]) {
        const double add = step * bandwidthOf[k];
        want[k] += add;
        senderLeft[senderIndex(k)] -= add;
        receiverLeft[receiverIndex(k)] -= add;
      }
    }
    for (std::size_t k = 0; k < axonCount; ++k) {
      if (active[k] && (want[k] >= bandwidthOf[k] - kEps || senderLeft[senderIndex(k)] <= kEps ||
                        receiverLeft[receiverIndex(k)] <= kEps)) {
        active[k] = false;
      }
    }
  }

  // Whole bytes: each axon carries the floor of its share; each sender's leftover whole bytes go
  // to its axons with the largest fractional shares (ties by axon order), within each axon's
  // bandwidth and each receiver's remaining room.
  std::vector<std::size_t> carry(axonCount, 0);
  std::vector<std::size_t> roomLeft(receivers.size());
  for (std::size_t i = 0; i < receivers.size(); ++i) {
    const std::size_t cap = cellCapacity(organism, *receivers[i]);
    const std::size_t held = receivers[i]->store.size();
    roomLeft[i] = cap > held ? cap - held : 0;
  }
  for (std::size_t k = 0; k < axonCount; ++k) {
    if (fromOf[k] != nullptr) {
      carry[k] = static_cast<std::size_t>(std::floor(want[k] + kEps));
      roomLeft[receiverIndex(k)] -= std::min(roomLeft[receiverIndex(k)], carry[k]);
    }
  }
  for (std::size_t i = 0; i < senders.size(); ++i) {
    double share = 0.0;
    std::size_t floors = 0;
    std::vector<std::size_t> mine;
    for (std::size_t k = 0; k < axonCount; ++k) {
      if (fromOf[k] == senders[i]) {
        share += want[k];
        floors += carry[k];
        mine.push_back(k);
      }
    }
    const std::size_t target =
        std::min(senders[i]->store.size(), static_cast<std::size_t>(std::floor(share + kEps)));
    std::size_t extras = target > floors ? target - floors : 0;
    std::stable_sort(mine.begin(), mine.end(), [&](std::size_t a, std::size_t b) {
      return want[a] - std::floor(want[a] + kEps) > want[b] - std::floor(want[b] + kEps);
    });
    for (std::size_t k : mine) {
      if (extras == 0) {
        break;
      }
      const std::size_t r = receiverIndex(k);
      if (roomLeft[r] > 0 && static_cast<double>(carry[k] + 1) <= bandwidthOf[k]) {
        ++carry[k];
        --roomLeft[r];
        --extras;
      }
    }
  }

  // Take every payload first (from start-of-phase stores), then deliver.
  std::vector<std::vector<std::uint8_t>> payloads(axonCount);
  for (std::size_t k = 0; k < axonCount; ++k) {
    if (fromOf[k] == nullptr || carry[k] == 0) {
      continue;
    }
    SkeletonNode& from = *fromOf[k];
    const std::size_t carried = std::min(carry[k], from.store.size());
    for (std::size_t i = 0; i < carried; ++i) {
      payloads[k].push_back(from.store.back());
      from.store.pop_back();
    }
    from.ledgerAxonOut += carried;
  }
  for (std::size_t k = 0; k < axonCount; ++k) {
    const auto carried = static_cast<std::uint32_t>(payloads[k].size());
    if (carried == 0) {
      continue;
    }
    SkeletonNode& to = *toOf[k];
    const std::uint32_t delivered = std::min<std::uint32_t>(
        carried, rng.roundStochastic(static_cast<float>(carried) * kAxonHopEta));
    organism.ledgerHeat += carried - delivered;
    for (std::uint32_t i = 0; i < delivered; ++i) {
      to.store.push_back(energonHopCoolByte(payloads[k][i], kAxonHopEta));
    }
    to.ledgerAxonIn += delivered;
    to.conveyInBytesTotal += delivered;
  }
}

}  // namespace

// --- Genes ----------------------------------------------------------------------------------

void seedGenes(Organism& organism, Rng& rng) {
  organism.eligibilityTicks = chaosJitterFloat(kEligibilityTicksSeed, rng);
  organism.forgetTicks = chaosJitterFloat(kForgetTicksSeed, rng);
  for (SkeletonNode& node : organism.nodes) {
    node.activationBias = clamp01f(jitterSigned(activationBiasSeed(node), rng));
  }
  for (NeuralAxon& axon : organism.neuralAxons) {
    seedAxonGenes(axon, rng);
  }
}

void seedAxonGenes(NeuralAxon& axon, Rng& rng) {
  seedAxonPhysicalGenes(axon, rng);
  axon.believeWeightGene = std::clamp(jitterSigned(kBelieveWeightSeed, rng), -1.0f, 1.0f);
  axon.believeLearnRate = chaosJitterFloat(kBelieveLearnRateSeed, rng);
  axon.ruleA = jitterSigned(kRuleASeed, rng);
  axon.ruleB = jitterSigned(kRuleBSeed, rng);
  axon.ruleC = jitterSigned(kRuleCSeed, rng);
  axon.ruleD = jitterSigned(kRuleDSeed, rng);
  axon.feedWeightGene = std::clamp(chaosJitterFloat(kFeedWeightSeed, rng), 0.01f, 1.0f);
  axon.feedLearnRate = chaosJitterFloat(kFeedLearnRateSeed, rng);
  resetAxonLearned(axon);
}

// --- Endowment ------------------------------------------------------------------------------

std::uint64_t endowOrganism(Organism& organism, std::uint64_t units) {
  std::vector<SkeletonNode*> cells;
  std::uint64_t totalCap = 0;
  for (SkeletonNode& node : organism.nodes) {
    if (isCell(node)) {
      cells.push_back(&node);
      totalCap += cellCapacity(organism, node);
    }
  }
  if (cells.empty() || totalCap == 0) {
    organism.ledgerHeat += units;
    return 0;
  }
  const double fill = std::min(1.0, static_cast<double>(units) / static_cast<double>(totalCap));
  std::uint64_t placed = 0;
  for (SkeletonNode* node : cells) {
    const std::size_t cap = cellCapacity(organism, *node);
    std::size_t target = static_cast<std::size_t>(std::floor(fill * static_cast<double>(cap)));
    target = std::min(target, cap);
    if (node->store.size() < target) {
      const std::size_t add = target - node->store.size();
      node->store.insert(node->store.end(), add, kNeuronConfidenceNeutral);
      node->ledgerBirthIn += add;
      placed += add;
    }
  }
  organism.ledgerHeat += units > placed ? units - placed : 0;
  return placed;
}

// --- Booked store operations ----------------------------------------------------------------

std::size_t cellCapacity(const Organism& organism, const SkeletonNode& node) {
  return capacity::storeCapacity(organism, node);
}

std::uint32_t spendFromCell(Organism& organism, SkeletonNode& node, std::uint32_t units) {
  const auto spent = static_cast<std::uint32_t>(std::min<std::size_t>(units, node.store.size()));
  if (spent > 0) {
    node.store.erase(node.store.end() - static_cast<std::ptrdiff_t>(spent), node.store.end());
    node.ledgerSpent += spent;
    organism.ledgerHeat += spent;
  }
  return spent;
}

bool trySpendFromCell(Organism& organism, SkeletonNode& node, std::uint32_t units) {
  if (node.store.size() < units) {
    return false;
  }
  spendFromCell(organism, node, units);
  return true;
}

std::uint32_t creditIngested(Organism& organism, SkeletonNode& node, std::uint8_t valueByte,
                             std::uint32_t units) {
  const std::size_t cap = cellCapacity(organism, node);
  const std::size_t room = cap > node.store.size() ? cap - node.store.size() : 0;
  const auto stored = static_cast<std::uint32_t>(std::min<std::size_t>(room, units));
  node.store.insert(node.store.end(), stored, valueByte);
  node.ledgerIngested += units;
  if (units > stored) {
    node.ledgerDiscarded += units - stored;
    organism.ledgerHeat += units - stored;
  }
  return stored;
}

std::uint32_t unitsFromFieldBytes(const std::uint8_t* bytes, int count, Rng& rng) {
  std::uint32_t units = 0;
  for (int i = 0; i < count; ++i) {
    units += rng.roundStochastic(static_cast<float>(bytes[i]) * static_cast<float>(kEnergonUnitsPerByte) /
                                 kSunfallMeanByteValue);
  }
  return units;
}

std::uint32_t maxUnitsFromFieldByte(std::uint8_t value) {
  return static_cast<std::uint32_t>(std::ceil(static_cast<float>(value) *
                                              static_cast<float>(kEnergonUnitsPerByte) /
                                              kSunfallMeanByteValue));
}

// --- Tick phases ----------------------------------------------------------------------------

void beginTick(Organism& organism) {
  for (SkeletonNode& node : organism.nodes) {
    node.pendingStrokeBytes = 0;
    node.ateThisTick = false;
  }
}

void computeActivations(Organism& organism, Rng& rng) {
  for (SkeletonNode& node : organism.nodes) {
    if (!isCell(node)) {
      node.activation = 0.0f;
      continue;
    }
    float drive = node.activationBias;
    for (const NeuralAxon& axon : organism.neuralAxons) {
      if (axon.dstNodeId != node.id || axon.uncappedNodeId != 0 || !axon.lastReceived.valid ||
          !isNeuronConfidenceByte(axon.lastReceived.byte)) {
        continue;
      }
      drive += axon.believeWeight * signalDeviation(axon);
    }
    node.activation = clamp01f(drive);
    // Capacity: actuator stroke size follows activation.
    if (node.neuron == NeuronType::Actuator) {
      node.pendingStrokeBytes = rng.roundStochastic(node.activation * static_cast<float>(kActuatorStrokeCostPerTick));
    }
  }
}

std::uint8_t stemStateByte(const Organism& organism, const SkeletonNode& node) {
  // The cell's blind secretion of its own state: own fill and own receptor reading, mixed by a
  // heritable weight. Receivers make of it what they learn to.
  const float fill =
      static_cast<float>(node.store.size()) /
      static_cast<float>(std::max<std::size_t>(1, cellCapacity(organism, node)));
  const float weight = clamp01f(node.stemStateFuelWeight);
  const float state = clamp01f(clamp01f(fill) * weight +
                               capacity::senseDrive(organism, node) * (1.0f - weight));
  return static_cast<std::uint8_t>(std::lround(state * static_cast<float>(kNeuronConfidenceMax)));
}

void emitSignals(Organism& organism, std::uint64_t simTick) {
  for (SkeletonNode& node : organism.nodes) {
    if (!isCell(node)) {
      continue;
    }
    const std::uint8_t byte = stemStateByte(organism, node);
    for (NeuralAxon& axon : organism.neuralAxons) {
      SkeletonNode* src = nullptr;
      SkeletonNode* dst = nullptr;
      if (axon.srcNodeId == node.id && axonConnected(organism, axon, src, dst)) {
        writeAxonConfidence(axon, byte, simTick);
      }
    }
    node.lastEmittedByte = byte;
  }
}

int axonFeedBandwidth(const NeuralAxon& axon) {
  // At least one byte: an idle axon narrows but never closes, so it can widen again when a
  // gradient returns (a closed axon could never show the utilisation needed to reopen).
  return std::max(1, static_cast<int>(std::floor(clamp01f(axon.feedWeight) *
                                                 static_cast<float>(kAxonChannelCapacity))));
}

std::size_t outboundDrainCapacity(const Organism& organism, const SkeletonNode& node) {
  std::size_t drain = 0;
  for (const NeuralAxon& axon : organism.neuralAxons) {
    if (axon.srcNodeId != node.id || axonIsDangling(axon)) {
      continue;
    }
    const SkeletonNode* dst = organism.findNode(axon.dstNodeId);
    if (dst == nullptr || !isCell(*dst)) {
      continue;
    }
    drain += static_cast<std::size_t>(axonFeedBandwidth(axon));
  }
  return drain;
}

// --- Energy gates ----------------------------------------------------------------------------

float gateInputOnTemplateScale(std::uint8_t receivedByte) {
  return static_cast<float>(receivedByte) * kGateByteScale / static_cast<float>(kNeuronConfidenceMax);
}

float gateSlotValue(const GateSlot& slot, std::optional<float> input) {
  float match = 0.0f;
  if (input.has_value()) {
    const float z = (*input - slot.preferred) / std::max(1.0e-3f, slot.width);
    match = std::exp(-z * z);
  }
  return 1.0f / (1.0f + std::exp(-(slot.sign * match + slot.bias)));
}

namespace {

const GateSlot& slotFor(const GateTemplate& t, std::uint32_t neighbourId) {
  for (const GateSlot& slot : t.slots) {
    if (slot.neighbourId == neighbourId) {
      return slot;
    }
  }
  return t.defaults;
}

}  // namespace

float registerGate(const EnergyRegister& reg, std::uint32_t neighbourId,
                   std::optional<std::uint8_t> receivedByte) {
  if (reg.templates.empty()) {
    return 1.0f;
  }
  if (!receivedByte.has_value()) {
    return gateSlotValue(slotFor(reg.templates.front(), neighbourId), std::nullopt);
  }
  const float input = gateInputOnTemplateScale(*receivedByte);
  const GateSlot* best = nullptr;
  float bestDistance = 0.0f;
  for (const GateTemplate& t : reg.templates) {
    const GateSlot& slot = slotFor(t, neighbourId);
    const float distance = std::abs(input - slot.preferred) / std::max(1.0e-3f, slot.width);
    if (best == nullptr || distance < bestDistance) {
      best = &slot;
      bestDistance = distance;
    }
  }
  return gateSlotValue(*best, input);
}

std::optional<std::uint8_t> receivedFrom(const Organism& organism, std::uint32_t cellId,
                                         std::uint32_t neighbourId) {
  // Duplicate axons from the same neighbour (a copy error) all deliver in the same tick: the
  // reading is the mean of the latest deliveries, so no axon wins by its place in the list.
  bool any = false;
  std::uint64_t latestTick = 0;
  for (const NeuralAxon& axon : organism.neuralAxons) {
    if (axon.srcNodeId != neighbourId || axon.dstNodeId != cellId || axon.cord ||
        axon.uncappedNodeId != 0 || !axon.lastReceived.valid ||
        !isNeuronConfidenceByte(axon.lastReceived.byte)) {
      continue;
    }
    latestTick = any ? std::max(latestTick, axon.lastReceived.tick) : axon.lastReceived.tick;
    any = true;
  }
  if (!any) {
    return std::nullopt;
  }
  int sum = 0;
  int count = 0;
  for (const NeuralAxon& axon : organism.neuralAxons) {
    if (axon.srcNodeId == neighbourId && axon.dstNodeId == cellId && !axon.cord &&
        axon.uncappedNodeId == 0 && axon.lastReceived.valid &&
        isNeuronConfidenceByte(axon.lastReceived.byte) && axon.lastReceived.tick == latestTick) {
      sum += axon.lastReceived.byte;
      ++count;
    }
  }
  return static_cast<std::uint8_t>(std::lround(static_cast<float>(sum) / static_cast<float>(count)));
}

std::size_t registerSlotCount(const EnergyRegister& reg) {
  std::size_t count = 0;
  for (const GateTemplate& t : reg.templates) {
    count += t.slots.size();
  }
  return count;
}

void syncEnergyRegisters(Organism& organism) {
  for (SkeletonNode& node : organism.nodes) {
    if (!isCell(node) || node.energyRegister.templates.empty()) {
      continue;
    }
    // A slot gates only this cell's own outbound flow, so its neighbours are the cells it has a
    // capped, non-cord axon to. An inbound-only neighbour (its axon to this cell survives, this
    // cell's axon to it does not) has nothing to gate.
    std::vector<std::uint32_t> neighbours;
    for (const NeuralAxon& axon : organism.neuralAxons) {
      if (axon.cord || axon.uncappedNodeId != 0 || axon.srcNodeId != node.id) {
        continue;
      }
      const std::uint32_t other = axon.dstNodeId;
      const SkeletonNode* otherNode = other != 0 && other != node.id ? organism.findNode(other)
                                                                     : nullptr;
      if (otherNode != nullptr && isCell(*otherNode) &&
          std::find(neighbours.begin(), neighbours.end(), other) == neighbours.end()) {
        neighbours.push_back(other);
      }
    }
    for (GateTemplate& t : node.energyRegister.templates) {
      std::vector<GateSlot> kept;
      for (const GateSlot& slot : t.slots) {
        // A slot is kept (with its learned state) only while this cell still has a capped,
        // non-cord axon out to that live neighbour. A neighbour no longer wired outbound (e.g.
        // the axon lost to a deletion in the genome copy, even if the reverse axon survives) is
        // no neighbour: its slot would gate nothing and still pay upkeep every tick.
        const bool wired =
            std::find(neighbours.begin(), neighbours.end(), slot.neighbourId) != neighbours.end();
        const bool duplicate =
            std::any_of(kept.begin(), kept.end(),
                        [&](const GateSlot& k) { return k.neighbourId == slot.neighbourId; });
        if (wired && !duplicate) {
          kept.push_back(slot);
        }
      }
      for (std::uint32_t id : neighbours) {
        if (std::none_of(kept.begin(), kept.end(),
                         [&](const GateSlot& k) { return k.neighbourId == id; })) {
          GateSlot fresh = t.defaults;
          fresh.neighbourId = id;
          kept.push_back(fresh);
        }
      }
      t.slots = std::move(kept);
    }
  }
}

void convey(Organism& organism, Rng& rng) {
  // Simultaneous flows: every axon's flow is computed from the same start-of-phase stores, then
  // all are applied together, so no axon gets first claim because of where it sits in the list.
  // Gates are read from this tick's delivered bytes (set before this phase), not from stores, so
  // they are order-independent too.
  syncEnergyRegisters(organism);
  const std::size_t axonCount = organism.neuralAxons.size();
  std::vector<SkeletonNode*> srcOf(axonCount, nullptr);
  std::vector<SkeletonNode*> dstOf(axonCount, nullptr);
  std::vector<int> bandwidthOf(axonCount, 1);
  std::vector<double> want(axonCount, 0.0);

  for (std::size_t k = 0; k < axonCount; ++k) {
    NeuralAxon& axon = organism.neuralAxons[k];
    if (axon.cord) {
      continue;  // a cord moves energy only by its pump
    }
    axon.lastCarriedBytes = 0;
    axon.lastGate = 1.0f;
    bandwidthOf[k] = axonFeedBandwidth(axon);
    SkeletonNode* src = nullptr;
    SkeletonNode* dst = nullptr;
    if (!axonConnected(organism, axon, src, dst)) {
      continue;
    }
    srcOf[k] = src;
    dstOf[k] = dst;
    // The sender's gate towards this receiver, from the byte the receiver last delivered to it.
    const float gate = clamp01f(registerGate(src->energyRegister, dst->id,
                                             receivedFrom(organism, src->id, dst->id)));
    axon.lastGate = gate;
    const double capS = static_cast<double>(std::max<std::size_t>(1, cellCapacity(organism, *src)));
    const double capD = static_cast<double>(std::max<std::size_t>(1, cellCapacity(organism, *dst)));
    const double fillS = static_cast<double>(src->store.size()) / capS;
    const double fillD = static_cast<double>(dst->store.size()) / capD;
    if (fillS > fillD) {
      // Bytes that would equalise this pair's fill fractions (diffusion down the gradient).
      const double equalise = (fillS - fillD) * capS * capD / (capS + capD);
      want[k] = std::min(equalise, static_cast<double>(bandwidthOf[k]) * static_cast<double>(gate));
    }
  }

  // A source cannot send more than it holds above its own one-tick upkeep; a destination cannot
  // take more than its room. Both limits scale that cell's flows down proportionally.
  const auto scaleBy = [&](auto endOf, auto limitOf) {
    for (std::size_t k = 0; k < axonCount; ++k) {
      SkeletonNode* cell = endOf(k);
      if (cell == nullptr || want[k] <= 0.0) {
        continue;
      }
      double total = 0.0;
      for (std::size_t j = 0; j < axonCount; ++j) {
        if (endOf(j) == cell) {
          total += want[j];
        }
      }
      const double limit = limitOf(*cell);
      if (total > limit) {
        const double factor = total > 0.0 ? limit / total : 0.0;
        for (std::size_t j = 0; j < axonCount; ++j) {
          if (endOf(j) == cell) {
            want[j] *= factor;
          }
        }
      }
    }
  };
  scaleBy([&](std::size_t k) { return srcOf[k]; },
          [&](const SkeletonNode& cell) {
            const double reserve = fixedUpkeepPerTick(organism, cell);
            const double held = static_cast<double>(cell.store.size());
            return held > reserve ? held - reserve : 0.0;
          });
  scaleBy([&](std::size_t k) { return dstOf[k]; },
          [&](const SkeletonNode& cell) {
            const double cap = static_cast<double>(cellCapacity(organism, cell));
            const double held = static_cast<double>(cell.store.size());
            return cap > held ? cap - held : 0.0;
          });

  // Take every payload first (from start-of-phase stores), then deliver.
  std::vector<std::vector<std::uint8_t>> payloads(axonCount);
  for (std::size_t k = 0; k < axonCount; ++k) {
    if (srcOf[k] == nullptr || want[k] <= 0.0) {
      continue;
    }
    SkeletonNode& src = *srcOf[k];
    const int carried = std::min<int>(
        static_cast<int>(std::floor(want[k])), static_cast<int>(src.store.size()));
    for (int i = 0; i < carried; ++i) {
      payloads[k].push_back(src.store.back());
      src.store.pop_back();
    }
    src.ledgerAxonOut += static_cast<std::uint64_t>(carried);
    organism.neuralAxons[k].lastCarriedBytes = static_cast<std::uint32_t>(carried);
  }
  for (std::size_t k = 0; k < axonCount; ++k) {
    NeuralAxon& axon = organism.neuralAxons[k];
    if (axon.cord) {
      continue;
    }
    const auto carried = static_cast<std::uint32_t>(payloads[k].size());
    if (carried > 0) {
      SkeletonNode& dst = *dstOf[k];
      const std::uint32_t delivered = std::min<std::uint32_t>(
          carried, rng.roundStochastic(static_cast<float>(carried) * kAxonHopEta));
      organism.ledgerHeat += carried - delivered;
      for (std::uint32_t i = 0; i < delivered; ++i) {
        dst.store.push_back(energonHopCoolByte(payloads[k][i], kAxonHopEta));
      }
      dst.ledgerAxonIn += delivered;
      dst.conveyInBytesTotal += delivered;
    }

    updateFeedWeight(axon, carried, bandwidthOf[k], organism.forgetTicks);
  }
}

void updateFeedWeight(NeuralAxon& axon, std::uint32_t carried, int bandwidth, float forgetTicks) {
  // Feed weight tracks its own utilisation (use it or lose it), relaxing to the gene.
  const float utilisation =
      static_cast<float>(carried) / static_cast<float>(std::max(1, bandwidth));
  axon.feedWeight += axon.feedLearnRate * (utilisation - axon.feedWeight);
  axon.feedWeight += (axon.feedWeightGene - axon.feedWeight) / std::max(1.0f, forgetTicks);
  axon.feedWeight = std::clamp(axon.feedWeight, 0.01f, 1.0f);
}

void payUpkeep(Organism& organism, EnergonField& field, Rng& rng) {
  // Basal first (cell life) with the register's upkeep (per slot per template) and, for a cell
  // that stem-tastes, its taste upkeep (D42); then each inbound axon's upkeep (paid by the
  // receiving cell). Fractional costs are charged by stochastic rounding.
  for (SkeletonNode& node : organism.nodes) {
    if (!isCell(node)) {
      continue;
    }
    const std::size_t slots = registerSlotCount(node.energyRegister);
    const std::uint32_t registerDue =
        slots > 0 ? rng.roundStochastic(static_cast<float>(slots) * kGateSlotUpkeepPerTick) : 0;
    const std::uint32_t tasteDue =
        capacity::stemTastes(node)
            ? rng.roundStochastic(capacity::tasteCostPerTick(node.tasteRadiusFactor))
            : 0;
    const std::uint32_t due = node.debtBytes + kStemCellBasalCostPerTick + registerDue + tasteDue;
    const std::uint32_t paid = spendFromCell(organism, node, due);
    node.debtBytes = due - paid;
    // Telemetry: debt and basal are paid first, then the register, then taste.
    const std::uint32_t aheadOfRegister = due - registerDue - tasteDue;
    const std::uint32_t aheadOfTaste = due - tasteDue;
    node.registerUpkeepPaidTotal +=
        paid > aheadOfRegister ? std::min(paid, aheadOfTaste) - aheadOfRegister : 0;
    node.tasteUpkeepPaidTotal += paid > aheadOfTaste ? paid - aheadOfTaste : 0;
    // Ticks spent in debt (consecutive); the debt itself is in debtBytes.
    node.basalArrearsTicks =
        node.debtBytes > 0 ? static_cast<std::uint16_t>(std::min(node.basalArrearsTicks + 1, 0xFFFF))
                           : 0;
  }
  for (NeuralAxon& axon : organism.neuralAxons) {
    SkeletonNode* payer = nullptr;
    if (axon.uncappedNodeId == 0) {
      payer = organism.findNode(axon.dstNodeId);
    } else {
      const std::uint32_t liveEnd = axonLiveEndNodeId(organism, axon);
      payer = liveEnd != 0 ? organism.findNode(liveEnd) : nullptr;
    }
    if (payer == nullptr || !isCell(*payer)) {
      axon.transitArrearsTicks = static_cast<std::uint16_t>(kNeuronBasalGraceTicks);
      continue;
    }
    const std::uint32_t due = axon.upkeepDebtBytes + kAxonTransitBasalCostPerTick;
    const std::uint32_t paid = spendFromCell(organism, *payer, due);
    axon.upkeepDebtBytes = due - paid;
    if (axon.upkeepDebtBytes > kNeuronBasalGraceTicks * kAxonTransitBasalCostPerTick) {
      axon.transitArrearsTicks = static_cast<std::uint16_t>(kNeuronBasalGraceTicks);
    }
  }
  // Every cell past the grace amount dies in the same phase (one simultaneous death).
  std::vector<std::uint32_t> dying;
  for (const SkeletonNode& node : organism.nodes) {
    if (isCell(node) &&
        node.debtBytes > kNeuronBasalGraceTicks * kStemCellBasalCostPerTick) {
      dying.push_back(node.id);
    }
  }
  killCells(organism, dying, field, rng);
}

void learn(Organism& organism, Rng& rng) {
  const float window = std::max(1.0f, organism.eligibilityTicks);
  const float traceDecay = std::exp(-1.0f / window);
  const float forget = 1.0f / std::max(1.0f, organism.forgetTicks);

  // Modulator per cell: this tick's own energy change against its own recent mean change. A
  // steadily draining cell reads 0, not "always losing"; only surprise moves the weights.
  std::vector<float> modulator(organism.nodes.size(), 0.0f);
  for (std::size_t i = 0; i < organism.nodes.size(); ++i) {
    SkeletonNode& node = organism.nodes[i];
    if (!isCell(node)) {
      continue;
    }
    const float delta =
        static_cast<float>(node.store.size()) - static_cast<float>(node.storeBytesPriorTick);
    if (!node.energyMeanPrimed) {
      node.energyMean = 0.0f;
      node.energyMeanPrimed = true;  // first tick: no baseline yet, no learning signal
      continue;
    }
    const float scale = static_cast<float>(fixedUpkeepPerTick(organism, node));
    modulator[i] = std::tanh((delta - node.energyMean) / std::max(1.0f, scale));
    node.energyMean += (delta - node.energyMean) / window;
  }

  for (NeuralAxon& axon : organism.neuralAxons) {
    SkeletonNode* src = nullptr;
    SkeletonNode* dst = nullptr;
    if (!axonConnected(organism, axon, src, dst)) {
      continue;
    }
    if (!axon.lastReceived.valid || !isNeuronConfidenceByte(axon.lastReceived.byte)) {
      continue;
    }
    // Pre: the delivered byte's deviation from this axon's own recent mean (no fixed centre).
    const auto byte = static_cast<float>(axon.lastReceived.byte);
    if (!axon.preMeanPrimed) {
      axon.preMean = byte;
      axon.preMeanPrimed = true;
    }
    const float pre = (byte - axon.preMean) / static_cast<float>(kNeuronConfidenceMax);
    axon.preMean += (byte - axon.preMean) / window;

    const float post = dst->activation * 2.0f - 1.0f;
    const float local = axon.ruleA * pre * post + axon.ruleB * pre + axon.ruleC * post + axon.ruleD;
    axon.eligibility = axon.eligibility * traceDecay + local;

    const std::size_t dstIndex = static_cast<std::size_t>(dst - organism.nodes.data());
    float dw = axon.believeLearnRate * modulator[dstIndex] * axon.eligibility / window;
    if (dw != 0.0f) {
      const std::uint32_t cost = rng.roundStochastic(std::abs(dw) * kLearnCostUnitsPerWeight);
      if (cost > 0 && !trySpendFromCell(organism, *dst, cost)) {
        dw = 0.0f;  // cannot afford to learn this tick
      }
    }
    axon.believeWeight += dw;
    axon.believeWeight += (axon.believeWeightGene - axon.believeWeight) * forget;
    axon.believeWeight = std::clamp(axon.believeWeight, -1.0f, 1.0f);
  }
}

void killCell(Organism& organism, SkeletonNode& node, EnergonField& field, Rng& rng) {
  killCells(organism, std::vector<std::uint32_t>{node.id}, field, rng);
}

void killCells(Organism& organism, const std::vector<std::uint32_t>& nodeIds, EnergonField& field,
               Rng& rng) {
  std::vector<SkeletonNode*> dying;
  for (std::uint32_t id : nodeIds) {
    SkeletonNode* node = organism.findNode(id);
    if (node != nullptr && isCell(*node) &&
        std::find(dying.begin(), dying.end(), node) == dying.end()) {
      dying.push_back(node);
    }
  }
  if (dying.empty()) {
    return;
  }
  // Last act, before any axon is detached: pass the store to live neighbours (D35).
  recycleDyingStores(organism, dying, rng);
  for (SkeletonNode* node : dying) {
    // What could not be passed bursts into the field.
    const std::uint64_t units = node->store.size();
    node->store.clear();
    node->ledgerReleased += units;
    releaseUnitsToField(organism, *node, field, units, rng);
    transitionAxonsOnNeuronDeath(organism, *node);
    node->alive = false;
    node->neuron = NeuronType::None;
    node->ateThisTick = false;
    node->lastEmittedByte = 0;
    node->debtBytes = 0;
  }

  settleOrganismDeath(organism, field, rng);
}

bool settleOrganismDeath(Organism& organism, EnergonField& field, Rng& rng) {
  if (organism.hasLiveFunctionalNeurons()) {
    return false;
  }
  for (SkeletonNode& other : organism.nodes) {
    if (!other.store.empty()) {
      const std::uint64_t rest = other.store.size();
      other.store.clear();
      other.ledgerReleased += rest;
      releaseUnitsToField(organism, other, field, rest, rng);
    }
  }
  organism.alive = false;
  return true;
}

int ledgerImbalancedNodes(const Organism& organism) {
  int bad = 0;
  for (const SkeletonNode& node : organism.nodes) {
    const long long credit = static_cast<long long>(node.ledgerIngested + node.ledgerAxonIn +
                                                    node.ledgerBirthIn + node.ledgerGraftIn);
    const long long debit =
        static_cast<long long>(node.ledgerAxonOut + node.ledgerSpent + node.ledgerReleased +
                               node.ledgerBirthOut + node.ledgerGraftOut + node.ledgerDiscarded);
    if (credit - debit != static_cast<long long>(node.store.size())) {
      ++bad;
    }
  }
  return bad;
}

}  // namespace evolab::stem
