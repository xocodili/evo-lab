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

bool isCell(const SkeletonNode& node) {
  return node.alive && node.neuron != NeuronType::None;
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

void resetCellRuntime(SkeletonNode& node) {
  node.activation = 0.0f;
  node.debtBytes = 0;
  node.energyMean = 0.0f;
  node.energyMeanPrimed = false;
  node.pendingStrokeBytes = 0;
  node.ledgerIngested = 0;
  node.ledgerAxonIn = 0;
  node.ledgerAxonOut = 0;
  node.ledgerSpent = 0;
  node.ledgerReleased = 0;
  node.ledgerBirthIn = 0;
  node.ledgerBirthOut = 0;
  node.ledgerDiscarded = 0;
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
  const auto releasedUnits =
      static_cast<std::uint64_t>(std::floor(releasedValue / kStorageUnitFieldValue));
  organism.ledgerHeat += units > releasedUnits ? units - releasedUnits : 0;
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
}

void inheritGenes(Organism& child, Rng& rng) {
  child.eligibilityTicks = std::max(1.0f, chaosJitterFloat(child.eligibilityTicks, rng));
  child.forgetTicks = std::max(1.0f, chaosJitterFloat(child.forgetTicks, rng));
  child.ledgerHeat = 0;
  for (SkeletonNode& node : child.nodes) {
    node.activationBias = clamp01f(jitterSigned(node.activationBias, rng));
    resetCellRuntime(node);
    node.ledgerBirthIn = node.store.size();  // endowment already placed at clone time
  }
  for (NeuralAxon& axon : child.neuralAxons) {
    axon.believeWeightGene = std::clamp(jitterSigned(axon.believeWeightGene, rng), -1.0f, 1.0f);
    axon.believeLearnRate = std::max(0.0f, chaosJitterFloat(axon.believeLearnRate, rng));
    axon.ruleA = jitterSigned(axon.ruleA, rng);
    axon.ruleB = jitterSigned(axon.ruleB, rng);
    axon.ruleC = jitterSigned(axon.ruleC, rng);
    axon.ruleD = jitterSigned(axon.ruleD, rng);
    axon.feedWeightGene = std::clamp(chaosJitterFloat(axon.feedWeightGene, rng), 0.01f, 1.0f);
    axon.feedLearnRate = std::clamp(chaosJitterFloat(axon.feedLearnRate, rng), 0.0f, 1.0f);
    axon.etaEnergy = std::clamp(chaosJitterFloat(axon.etaEnergy, rng), 0.0f, 1.0f);
    jitterAxonShortTermGenes(axon, rng);
    resetAxonShortTermState(axon);
    axon.lastReceived = {};
    axon.lastSentByte = 0;
    resetAxonLearned(axon);
  }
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

int fieldBytesThatFit(const Organism& organism, const SkeletonNode& mouth) {
  const std::size_t cap = cellCapacity(organism, mouth);
  const std::size_t room = cap > mouth.store.size() ? cap - mouth.store.size() : 0;
  // A mean field byte yields kEnergonUnitsPerByte units; bite no more than the mouth can hold.
  return static_cast<int>(room / kEnergonUnitsPerByte);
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
  const float weight = clamp01f(organism.stemStateFuelWeight);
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

void convey(Organism& organism, Rng& rng) {
  for (NeuralAxon& axon : organism.neuralAxons) {
    axon.lastCarriedBytes = 0;
    SkeletonNode* srcPtr = nullptr;
    SkeletonNode* dstPtr = nullptr;
    if (!axonConnected(organism, axon, srcPtr, dstPtr)) {
      continue;
    }
    SkeletonNode& src = *srcPtr;
    SkeletonNode& dst = *dstPtr;
    const double capS = static_cast<double>(std::max<std::size_t>(1, cellCapacity(organism, src)));
    const double capD = static_cast<double>(std::max<std::size_t>(1, cellCapacity(organism, dst)));
    const double fillS = static_cast<double>(src.store.size()) / capS;
    const double fillD = static_cast<double>(dst.store.size()) / capD;
    // At least one byte: an idle axon narrows but never closes, so it can widen again when a
    // gradient returns (a closed axon could never show the utilisation needed to reopen).
    const int bandwidth = std::max(
        1, static_cast<int>(std::floor(clamp01f(axon.feedWeight) *
                                       static_cast<float>(kAxonChannelCapacity))));

    int carried = 0;
    if (fillS > fillD) {
      // Bytes that would equalise the two fill fractions (diffusion down the gradient).
      const double equalise = (fillS - fillD) * capS * capD / (capS + capD);
      const std::uint32_t reserve = fixedUpkeepPerTick(organism, src);
      const int spendable =
          src.store.size() > reserve ? static_cast<int>(src.store.size() - reserve) : 0;
      carried = std::min({static_cast<int>(std::floor(equalise)), spendable, bandwidth});
    }

    if (carried > 0) {
      std::array<std::uint8_t, kAxonChannelCapacity> payload{};
      for (int i = 0; i < carried; ++i) {
        payload[static_cast<std::size_t>(i)] = src.store.back();
        src.store.pop_back();
      }
      src.ledgerAxonOut += static_cast<std::uint64_t>(carried);
      const std::uint32_t delivered = std::min<std::uint32_t>(
          static_cast<std::uint32_t>(carried),
          rng.roundStochastic(static_cast<float>(carried) * clamp01f(axon.etaEnergy)));
      organism.ledgerHeat += static_cast<std::uint64_t>(carried) - delivered;
      for (std::uint32_t i = 0; i < delivered; ++i) {
        dst.store.push_back(energonHopCoolByte(payload[i], axon.etaEnergy));
      }
      dst.ledgerAxonIn += delivered;
      dst.conveyInBytesTotal += delivered;
      axon.lastCarriedBytes = static_cast<std::uint32_t>(carried);
    }

    // Feed weight tracks its own utilisation (use it or lose it), relaxing to the gene.
    const float utilisation = static_cast<float>(carried) / static_cast<float>(bandwidth);
    axon.feedWeight += axon.feedLearnRate * (utilisation - axon.feedWeight);
    axon.feedWeight += (axon.feedWeightGene - axon.feedWeight) / std::max(1.0f, organism.forgetTicks);
    axon.feedWeight = std::clamp(axon.feedWeight, 0.01f, 1.0f);
  }
}

void payUpkeep(Organism& organism, EnergonField& field, Rng& rng) {
  // Basal first (cell life), then each inbound axon's upkeep (paid by the receiving cell).
  for (SkeletonNode& node : organism.nodes) {
    if (!isCell(node)) {
      continue;
    }
    const std::uint32_t due = node.debtBytes + kStemCellBasalCostPerTick;
    const std::uint32_t paid = spendFromCell(organism, node, due);
    node.debtBytes = due - paid;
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
  for (SkeletonNode& node : organism.nodes) {
    if (isCell(node) &&
        node.debtBytes > kNeuronBasalGraceTicks * kStemCellBasalCostPerTick) {
      killCell(organism, node, field, rng);
    }
  }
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
  if (!node.alive) {
    return;
  }
  const std::uint64_t units = node.store.size();
  node.store.clear();
  node.ledgerReleased += units;
  releaseUnitsToField(organism, node, field, units, rng);
  transitionAxonsOnNeuronDeath(organism, node);
  node.alive = false;
  node.neuron = NeuronType::None;
  node.ateThisTick = false;
  node.lastEmittedByte = 0;
  node.debtBytes = 0;

  if (!organism.hasLiveFunctionalNeurons()) {
    for (SkeletonNode& other : organism.nodes) {
      if (!other.store.empty()) {
        const std::uint64_t rest = other.store.size();
        other.store.clear();
        other.ledgerReleased += rest;
        releaseUnitsToField(organism, other, field, rest, rng);
      }
    }
    organism.alive = false;
  }
}

int ledgerImbalancedNodes(const Organism& organism) {
  int bad = 0;
  for (const SkeletonNode& node : organism.nodes) {
    const long long credit = static_cast<long long>(node.ledgerIngested + node.ledgerAxonIn +
                                                    node.ledgerBirthIn);
    const long long debit =
        static_cast<long long>(node.ledgerAxonOut + node.ledgerSpent + node.ledgerReleased +
                               node.ledgerBirthOut + node.ledgerDiscarded);
    if (credit - debit != static_cast<long long>(node.store.size())) {
      ++bad;
    }
  }
  return bad;
}

}  // namespace evolab::stem
