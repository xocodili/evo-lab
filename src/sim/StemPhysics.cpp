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

void convey(Organism& organism, Rng& rng) {
  // Simultaneous flows: every axon's flow is computed from the same start-of-phase stores, then
  // all are applied together, so no axon gets first claim because of where it sits in the list.
  const std::size_t axonCount = organism.neuralAxons.size();
  std::vector<SkeletonNode*> srcOf(axonCount, nullptr);
  std::vector<SkeletonNode*> dstOf(axonCount, nullptr);
  std::vector<int> bandwidthOf(axonCount, 1);
  std::vector<double> want(axonCount, 0.0);

  for (std::size_t k = 0; k < axonCount; ++k) {
    NeuralAxon& axon = organism.neuralAxons[k];
    axon.lastCarriedBytes = 0;
    bandwidthOf[k] = axonFeedBandwidth(axon);
    SkeletonNode* src = nullptr;
    SkeletonNode* dst = nullptr;
    if (!axonConnected(organism, axon, src, dst)) {
      continue;
    }
    srcOf[k] = src;
    dstOf[k] = dst;
    const double capS = static_cast<double>(std::max<std::size_t>(1, cellCapacity(organism, *src)));
    const double capD = static_cast<double>(std::max<std::size_t>(1, cellCapacity(organism, *dst)));
    const double fillS = static_cast<double>(src->store.size()) / capS;
    const double fillD = static_cast<double>(dst->store.size()) / capD;
    if (fillS > fillD) {
      // Bytes that would equalise this pair's fill fractions (diffusion down the gradient).
      const double equalise = (fillS - fillD) * capS * capD / (capS + capD);
      want[k] = std::min(equalise, static_cast<double>(bandwidthOf[k]));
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

    // Feed weight tracks its own utilisation (use it or lose it), relaxing to the gene.
    const float utilisation = static_cast<float>(carried) / static_cast<float>(bandwidthOf[k]);
    axon.feedWeight += axon.feedLearnRate * (utilisation - axon.feedWeight);
    axon.feedWeight +=
        (axon.feedWeightGene - axon.feedWeight) / std::max(1.0f, organism.forgetTicks);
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
