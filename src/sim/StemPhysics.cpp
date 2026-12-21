#include "sim/StemPhysics.hpp"
#include "sim/LocalFrames.hpp"

#include "sim/CellConstants.hpp"
#include "sim/Chaos.hpp"
#include "sim/EnergonInformation.hpp"
#include "sim/EnergonBlob.hpp"
#include "sim/NeuralAxon.hpp"
#include "sim/Capacities.hpp"
#include "sim/NeuronSignal.hpp"
#include "sim/OrganismParthenogenesis.hpp"
#include "sim/StemPhysicsConstants.hpp"
#include "sim/AxonBones.hpp"
#include "sim/AxonGrowth.hpp"
#include "sim/GrowthPlacement.hpp"
#include "sim/BarrenWorld.hpp"
#include "sim/CollisionRules.hpp"
#include "sim/ShoreBoundary.hpp"

#include <algorithm>
#include <bit>
#include <array>
#include <cmath>
#include <limits>
#include <numbers>
#include <vector>

namespace evolab::stem {

// --- What wiring and membrane cost (D84, D86, D93) ------------------------------------------

float axonBoneLength(const NeuralAxon& axon) {
  return axon.boneRestLength >= 0.0f ? axon.boneRestLength : nominalBoneLength(kWorldCellSize);
}

float boneLengthRatio(float length) {
  return std::max(0.0f, length) / nominalBoneLength(kWorldCellSize);
}

float frameVolumeShare(float length) {
  // D143, D147: a bone or axon is a capsule of radius kBoneColliderRadius around its length,
  // 2 r L + pi r^2; a cell a disc of radius cellColliderRadius(kWorldCellSize), pi R^2
  // (CollisionRules.hpp). 2D volume is area.
  const float r = kBoneColliderRadius;
  const float cellRadius = cellColliderRadius(kWorldCellSize);
  const float pi = std::numbers::pi_v<float>;
  const float capsule = 2.0f * r * std::max(0.0f, length) + pi * r * r;
  return capsule / (pi * cellRadius * cellRadius);
}

float lengthBuildCost(float length) {
  // D143: volume for volume against a cell's build.
  return static_cast<float>(kParthenogenesisStepBasalCost) * frameVolumeShare(length);
}

float axonBuildCost(const NeuralAxon& axon, float length) {
  // D202 (bore): the length price times capacity / kSignalBits (exactly 1 at the seed layout).
  return lengthBuildCost(length) * axonBoreShare(axon.layout);
}

float axonLengthAtPrice(const NeuralAxon& axon, double units) {
  // axonBuildCost(L) = step cost x bore x (2 r L + pi r^2) / (pi R^2), solved for L.
  const double r = kBoneColliderRadius;
  const double cellRadius = cellColliderRadius(kWorldCellSize);
  const double pi = std::numbers::pi;
  const double perShare = static_cast<double>(kParthenogenesisStepBasalCost) *
                          static_cast<double>(axonBoreShare(axon.layout));
  if (!(perShare > 0.0)) {
    return 0.0f;
  }
  const double share = units / perShare;
  return static_cast<float>((share * pi * cellRadius * cellRadius - pi * r * r) / (2.0 * r));
}

float axonRentPerTick(const NeuralAxon& axon, float entropyRate) {
  // D147: the structure rule, the entropy dial's share of a cell's basal per cell's worth of
  // volume (was D132's entropy rate x basal x length / 1.26); the world's rate (D138).
  // D202 (bore): times capacity / kSignalBits, exactly 1 at the seed layout (an unused bit pays).
  return entropyRate * static_cast<float>(kStemCellBasalCostPerTick) *
         frameVolumeShare(axonBoneLength(axon)) * axonBoreShare(axon.layout);
}

float tankVolumeShare(std::uint64_t bytes) {
  // D157: one cell of storage is kStemCellStorageMaxBytes (Paul 2026-11-30, confirmed by D157).
  return static_cast<float>(static_cast<double>(bytes) /
                            static_cast<double>(kStemCellStorageMaxBytes));
}

float tankBuildCost(std::uint64_t bytes) {
  // D143: volume for volume against a cell's build.
  return static_cast<float>(kParthenogenesisStepBasalCost) * tankVolumeShare(bytes);
}

std::uint32_t tankStructure(std::uint64_t bytes) {
  // tankBuildCost rounded UP to the next unit, in integers (exact, no draw): every byte of tank
  // is paid for (rounding to the nearest unit left a tank's first ~26 bytes free).
  const std::uint64_t perCell = kStemCellStorageMaxBytes;
  return static_cast<std::uint32_t>(
      (bytes * static_cast<std::uint64_t>(kParthenogenesisStepBasalCost) + perCell - 1) / perCell);
}

float tankRentPerTick(const SkeletonNode& node, float entropyRate) {
  // D147's structure rule, on the tank's share of a cell's volume.
  return entropyRate * static_cast<float>(kStemCellBasalCostPerTick) *
         tankVolumeShare(node.tankBytes);
}

std::uint32_t growTankTo(SkeletonNode& node, std::uint64_t bytes) {
  if (bytes <= node.tankBytes) {
    return 0;
  }
  const std::uint32_t before = tankStructure(node.tankBytes);
  node.tankBytes = static_cast<std::uint32_t>(
      std::min<std::uint64_t>(bytes, std::numeric_limits<std::uint32_t>::max()));
  const std::uint32_t units = tankStructure(node.tankBytes) - before;
  node.structuralMass += units;
  node.ledgerStructureIn += units;
  return units;
}

std::uint32_t landInStore(SkeletonNode& node, std::size_t capacity, std::uint32_t arriving) {
  // The store as it will stand with every arriving byte in it, up to the capacity: the tank grows
  // to hold it (never shrinking), so the store never exceeds its tank after a landing, even a
  // store set by hand above its tank.
  const std::uint64_t held = node.store.size();
  const std::uint64_t target =
      std::min<std::uint64_t>(held + arriving, static_cast<std::uint64_t>(capacity));
  if (target <= node.tankBytes) {
    return 0;
  }
  // The growth's price (D157, about 0.019 a byte, rounded up) is never more than the growth.
  // When the store already held more than its tank the growth can exceed the arriving bytes and
  // so can its price: what the arriving bytes cannot pay comes from the store.
  const std::uint32_t price = tankStructure(target) - tankStructure(node.tankBytes);
  node.tankBytes = static_cast<std::uint32_t>(target);
  const std::uint32_t fromArriving = std::min(price, arriving);
  const std::uint64_t fromStore = std::min<std::uint64_t>(price - fromArriving, held);
  node.store.resize(static_cast<std::size_t>(held - fromStore));
  node.ledgerBuiltOut += fromArriving + static_cast<std::uint32_t>(fromStore);
  node.structuralMass += price;
  node.ledgerStructureIn += price;
  return fromArriving;
}

float hopLossRate(float length, float entropyRate) {
  return std::min(1.0f, conversionLossRate(entropyRate) * boneLengthRatio(length));
}

float socketRentPerTick(const SkeletonNode& node, float entropyRate) {
  return static_cast<float>(node.socketTypes.size()) * entropyRate;
}

float cellBasalPerTick(const SkeletonNode& node, float entropyRate) {
  // With the rent of its capacities that are basal (D125, D126: its sockets, gape, resistance
  // receptor, flagella; capacity::specialtyRentPerTick, which alone decides what a cell has).
  return static_cast<float>(kStemCellBasalCostPerTick) +
         capacity::specialtyRentPerTick(node, entropyRate);
}

namespace {

// Every live cell is a cell, whatever its type, including an undifferentiated stem cell (a
// placenta): it pays basal, conveys and learns like any other. A dead cell is not.
bool isCell(const SkeletonNode& node) {
  return node.alive;
}

// D236: a cell that pushes this tick: a live cell, or a dying one (by its frozen drives).
bool isSender(const SkeletonNode& node) {
  return node.alive || node.deathStage == CellDeathStage::Dying;
}

float clamp01f(float v) { return std::clamp(v, 0.0f, 1.0f); }

float jitterSigned(float value, float entropyRate, Rng& rng) {
  const float jitter = signedGeneJitter(entropyRate);
  return value + rng.range(-jitter, jitter);
}

static_assert(kSignalBits == kSignalLevelBits, "a signal's bits are its level's bits (D165)");

// D202 (step 3): sense s of an axon's delivered word as the fraction of its field, level /
// (2^w - 1) at the axon's width (0 for a sense the axon does not carry). At width 1, D165's bit.
float axonSenseFraction(const NeuralAxon& axon, std::size_t s) {
  return levelFraction(fieldLevel(axon.lastReceived.word, axon.layout, s), axon.layout[s]);
}

// D165, D202: an axon's per-sense state is primed by its first delivered signal (each sense's
// recent mean at its fraction, so it reads 0 deviation; each sense's weight at the axon's believe
// weight, its gene at build; traces at rest). Shared by activation and learning, whichever reads
// the axon first.
void primeAxonSenses(NeuralAxon& axon) {
  if (axon.preMeanPrimed) {
    return;
  }
  axon.preMean = static_cast<float>(axon.lastReceived.word);
  axon.preMeanPrimed = true;
  for (std::size_t b = 0; b < kSignalBits; ++b) {
    axon.senseMean[b] = axonSenseFraction(axon, b);
    axon.senseWeight[b] = axon.believeWeight;
    axon.senseEligibility[b] = 0.0f;
  }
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

// Fixed per-tick upkeep the cell must pay: its own basal (with its socket rent, D96) plus every
// outbound connected axon's rent (length-scaled, D86; D86 amended by Paul 2026-12-06: the sending
// cell pays, until then the receiver did; their means, the whole bytes are drawn in payUpkeep).
float fixedUpkeepPerTick(const Organism& organism, const SkeletonNode& node, float entropyRate) {
  float upkeep = cellBasalPerTick(node, entropyRate);
  for (const NeuralAxon& axon : organism.neuralAxons) {
    if (axon.srcNodeId == node.id && axon.uncappedNodeId == 0) {
      upkeep += axonRentPerTick(axon, entropyRate);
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
  axon.senseWeight.fill(0.0f);
  axon.senseEligibility.fill(0.0f);
  axon.senseMean.fill(0.0f);
  axon.lastCarriedBytes = 0;
  axon.lastDeliveredBytes = 0;
  axon.lastBandwidthBytes = 0;
  axon.upkeepDebtBytes = 0;
  axon.transitArrearsTicks = 0;
}

namespace {

// `units` as the bytes every hot release packs: hot bytes (255) and one partial byte, carrying
// the units' value (unitsToFieldValue) exactly.
std::vector<std::uint8_t> hotBytesOfUnits(std::uint64_t units, Rng& rng) {
  std::uint64_t value = unitsToFieldValue(units, rng);
  std::vector<std::uint8_t> bytes;
  while (value >= 255u) {
    bytes.push_back(255);
    value -= 255u;
  }
  if (value > 0u) {
    bytes.push_back(static_cast<std::uint8_t>(value));
  }
  return bytes;
}

}  // namespace

void releaseUnitsToFieldAt(Organism& organism, float x, float y, float z, EnergonField& field,
                           std::uint64_t units, Rng& rng) {
  if (units == 0) {
    return;
  }
  // Value is energy: units carry kStorageUnitFieldValue each (unitsToFieldValue), packed into
  // hot bytes (255) with one partial byte, as one blob at the point (one energon model, Paul
  // 2026-12-14).
  EnergonBlob blob;
  blob.bytes = hotBytesOfUnits(units, rng);
  blob.origin = EnergonOrigin::Fragment;
  blob.x = x;
  blob.z = z;
  blob.y = y;
  blob.grounded = true;
  blob.onWet = true;
  field.injectBlob(std::move(blob));
  organism.ledgerReleasedToField += units;
}

void releaseUnitsToField(Organism& organism, SkeletonNode& node, EnergonField& field,
                         std::uint64_t units, Rng& rng) {
  releaseUnitsToFieldAt(organism, node.worldX, node.worldY, node.worldZ, field, units, rng);
}

// Where an axon's structural mass goes into the water: at its live end, else at either cell of
// it still in the body, else at its open end.
void axonReleasePoint(const Organism& organism, const NeuralAxon& axon, float& x, float& y,
                      float& z) {
  const SkeletonNode* at = organism.findNode(axonLiveEndNodeId(organism, axon));
  if (at == nullptr) {
    at = organism.findNode(axon.srcNodeId);
  }
  if (at == nullptr) {
    at = organism.findNode(axon.dstNodeId);
  }
  if (at != nullptr) {
    x = at->worldX;
    y = at->worldY;
    z = at->worldZ;
    return;
  }
  x = axon.uncappedWorldX;
  z = axon.uncappedWorldZ;
  y = 0.0f;
}

// (D35's one-tick death recycling, recycleDyingStores, was removed by D236, 2026-12-11: a dying
// cell now pushes its store out over ticks by the ordinary push, stem::push.)

}  // namespace

std::uint64_t releaseStoreToField(Organism& organism, SkeletonNode& node, EnergonField& field,
                                  Rng& rng) {
  const std::uint64_t rest = node.store.size();
  if (rest == 0) {
    return 0;
  }
  node.store.clear();
  node.ledgerReleased += rest;
  releaseUnitsToField(organism, node, field, rest, rng);
  return rest;
}

// --- Genes ----------------------------------------------------------------------------------

void seedGenes(Organism& organism, float entropyRate, Rng& rng) {
  organism.eligibilityTicks = chaosJitterFloat(kEligibilityTicksSeed, entropyRate, rng);
  organism.forgetTicks = chaosJitterFloat(kForgetTicksSeed, entropyRate, rng);
  for (SkeletonNode& node : organism.nodes) {
    node.activationBias = clamp01f(jitterSigned(activationBiasSeed(node), entropyRate, rng));
  }
  for (NeuralAxon& axon : organism.neuralAxons) {
    seedAxonGenes(axon, entropyRate, rng);
  }
}

void seedAxonGenes(NeuralAxon& axon, float entropyRate, Rng& rng) {
  axon.believeWeightGene =
      std::clamp(jitterSigned(kBelieveWeightSeed, entropyRate, rng), -1.0f, 1.0f);
  axon.believeLearnRate = chaosJitterFloat(kBelieveLearnRateSeed, entropyRate, rng);
  axon.ruleA = jitterSigned(kRuleASeed, entropyRate, rng);
  axon.ruleB = jitterSigned(kRuleBSeed, entropyRate, rng);
  axon.ruleC = jitterSigned(kRuleCSeed, entropyRate, rng);
  axon.ruleD = jitterSigned(kRuleDSeed, entropyRate, rng);
  axon.feedWeightGene =
      std::clamp(chaosJitterFloat(kFeedWeightSeed, entropyRate, rng), 0.01f, 1.0f);
  axon.feedLearnRate = chaosJitterFloat(kFeedLearnRateSeed, entropyRate, rng);
  resetAxonLearned(axon);
}

// --- Endowment ------------------------------------------------------------------------------

std::uint64_t endowOrganism(Organism& organism, std::uint64_t units) {
  // World ledger (D55): everything given, placed or lost to rounding, is endowment.
  organism.ledgerEndowment += units;
  std::vector<SkeletonNode*> cells;
  std::uint64_t totalCap = 0;
  for (SkeletonNode& node : organism.nodes) {
    if (isCell(node)) {
      cells.push_back(&node);
      totalCap += cellCapacity(organism, node);
    }
  }
  if (cells.empty() || totalCap == 0) {
    organism.ledgerEntropy += units;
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
    // D157 with D117: the endowed store arrives with its tank built, as a born cell's does; the
    // world gives the tank's structure too (endowment and the cell's structure-in).
    organism.ledgerEndowment += growTankTo(*node, node->store.size());
  }
  organism.ledgerEntropy += units > placed ? units - placed : 0;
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
    organism.ledgerEntropy += spent;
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
  // D157: units beyond the tank grow it and pay its price from themselves (ledgerBuiltOut).
  const std::uint32_t tankPrice = landInStore(node, cap, stored);
  node.store.insert(node.store.end(), stored - tankPrice, valueByte);
  node.ledgerIngested += units;
  if (units > stored) {
    node.ledgerDiscarded += units - stored;
    organism.ledgerEntropy += units - stored;
  }
  return stored;
}

std::uint32_t unitsFromFieldBytes(const std::uint8_t* bytes, int count, Rng& rng) {
  std::uint32_t units = 0;
  for (int i = 0; i < count; ++i) {
    units += rng.roundStochastic(static_cast<float>(bytes[i]) * static_cast<float>(kEnergonUnitsPerByte) /
                                 kMeanFieldByteValue);
  }
  return units;
}

std::uint32_t maxUnitsFromFieldByte(std::uint8_t value) {
  return static_cast<std::uint32_t>(std::ceil(static_cast<float>(value) *
                                              static_cast<float>(kEnergonUnitsPerByte) /
                                              kMeanFieldByteValue));
}

// --- Tick phases ----------------------------------------------------------------------------

void beginTick(Organism& organism) {
  for (SkeletonNode& node : organism.nodes) {
    node.ateThisTick = false;
  }
}

void computeActivations(Organism& organism, Rng& rng) {
  for (SkeletonNode& node : organism.nodes) {
    if (!isCell(node)) {
      node.activation = 0.0f;
      continue;
    }
    // D202 (step 3; D165 at width 1): activation = bias + sum over inputs i and senses s of
    //   w[i][s] x (x[i][s] - mean[i][s]) / kSignalBits,
    // x the sense's field as a fraction of its width (level / (2^w - 1)), each sense a line with
    // its own weight (an axon's learned sense weights, D7; the cell's own signal through its
    // heritable self weight on every sense it hears, D148), read against that sense's own recent
    // mean. The 1 / kSignalBits is the number of senses (an input's full swing moves the drive by
    // at most |w|, as one level did before), not a tuned value.
    float drive = node.activationBias;
    const float perBit = 1.0f / static_cast<float>(kSignalBits);
    for (NeuralAxon& axon : organism.neuralAxons) {
      if (axon.dstNodeId != node.id || axon.uncappedNodeId != 0 || !axon.lastReceived.valid) {
        continue;
      }
      primeAxonSenses(axon);
      for (std::size_t b = 0; b < kSignalBits; ++b) {
        drive += axon.senseWeight[b] * (axonSenseFraction(axon, b) - axon.senseMean[b]) * perBit;
      }
    }
    // D148: the cell's own signal, through its heritable self weight (a weight of 0 adds
    // nothing, and is skipped so the drive stays bit for bit what it was, a -0 bias included).
    if (node.selfWeight != 0.0f && node.selfMeanPrimed) {
      for (std::size_t b = 0; b < kSignalBits; ++b) {
        if (!node.lastEmitted.heard(b)) {
          continue;  // D202 (ruling 4): a sense it sends on no axon it does not hear
        }
        drive += node.selfWeight * (node.lastEmitted.fraction(b) - node.selfSenseMean[b]) *
                 perBit;
      }
    }
    node.activation = clamp01f(drive);
  }
  // (The actuator's stroke size, the one typed capacity line here, was retired with the
  // hand-built stroke, D74: the actuator swims by its flagellum socket, which its templates drive.)
  (void)rng;
}

SenseReadings stemSenseReadings(const Organism& organism, const SkeletonNode& node) {
  // D165: the cell's six senses (SenseBit order): fill (own store / capacity), taste (its
  // receptor: stem taste, the actuator's resistance, the perceptor's cone food), touch, acting
  // (its activation this tick), solid (the cone's solid share) and light (0 on a cell without a
  // cone or a light meter).
  const float fill =
      static_cast<float>(node.store.size()) /
      static_cast<float>(std::max<std::size_t>(1, cellCapacity(organism, node)));
  return SenseReadings{fill,
                       capacity::senseDrive(organism, node),
                       node.touchReading,
                       node.activation,
                       capacity::coneSolidReading(node),
                       capacity::lightReading(node)};
}

namespace {
// D165's rule for one sense: its reading on the level scale (lround(reading x 63)) is above 0 and
// at least the cell's own threshold for the sense; touch is yes or no (Paul 2026-12-02): no
// threshold, on when its reading is 1 (in contact).
bool senseOn(const SkeletonNode& node, const SenseReadings& reading, std::size_t b) {
  const long level = std::lround(clamp01f(reading[b]) * static_cast<float>(kSignalLevelMax));
  const bool touch = b == static_cast<std::size_t>(SenseBit::Touch);
  return level > 0 &&
         (touch || level >= static_cast<long>(node.senseThresholds[senseThresholdSlot(b)]));
}

std::uint8_t senseThresholdOf(const SkeletonNode& node, std::size_t b) {
  return b == static_cast<std::size_t>(SenseBit::Touch)
             ? std::uint8_t{0}
             : node.senseThresholds[senseThresholdSlot(b)];
}
}  // namespace

std::uint8_t stemStateByte(const Organism& organism, const SkeletonNode& node) {
  // The 6-bit D165 signal: bit b set when sense b is on. Receivers make of it what they learn to.
  const SenseReadings reading = stemSenseReadings(organism, node);
  std::uint8_t bits = 0;
  for (std::size_t b = 0; b < kSignalBits; ++b) {
    if (senseOn(node, reading, b)) {
      bits = static_cast<std::uint8_t>(bits | (1u << b));
    }
  }
  return bits;
}

SignalLayout emissionWidths(const Organism& organism, const SkeletonNode& node) {
  // D202 (ruling 4): per sense the finest width it has on any of the cell's outbound connected
  // axons (a capped axon to a live cell, as emitSignals writes); 0 where none carries it (Paul's
  // strict ruling 4, 2026-12-06: a sense it sends on no axon, and every sense of a cell with no
  // outbound axon, it neither hears nor emits: no price, no faults). This moves the numbers of a
  // body whose cells lack outbound axons for a while (a child under gestation; AGENT-NOTES).
  SignalLayout widths{};
  for (const NeuralAxon& axon : organism.neuralAxons) {
    if (axon.srcNodeId != node.id || axon.uncappedNodeId != 0) {
      continue;
    }
    const SkeletonNode* dst = organism.findNode(axon.dstNodeId);
    if (dst == nullptr || !isCell(*dst) || !isCell(node)) {
      continue;
    }
    for (std::size_t b = 0; b < kSignalBits; ++b) {
      widths[b] = std::max(widths[b], axon.layout[b]);
    }
  }
  return widths;
}

OwnSignal stemStateSignal(const Organism& organism, const SkeletonNode& node,
                          const SignalLayout& widths) {
  // D202: each sense encoded at its width (senseLevel: level 0 below D165's rule; above it, the
  // reading spread over the levels, linear or logarithmic by sense), Gray-coded.
  const SenseReadings reading = stemSenseReadings(organism, node);
  OwnSignal signal;
  signal.width = widths;
  for (std::size_t b = 0; b < kSignalBits; ++b) {
    const float reading63 = clamp01f(reading[b]) * static_cast<float>(kSignalLevelMax);
    signal.code[b] = grayEncode(
        senseLevel(reading63, senseOn(node, reading, b), senseThresholdOf(node, b), b, widths[b]));
  }
  return signal;
}

void emitSignals(Organism& organism, std::uint64_t simTick, float entropyRate, Rng& rng) {
  // Signal entropy (D165 follow-up, Paul 2026-12-02; replaces D60's +-1 level loss on arrival):
  // each bit a cell's signal flips faults at the entropy rate and keeps its old value
  // (flipWithFaults). The draws come from one stream per cell, keyed by its id (D11: no draw
  // depends on where the cell sits in the list), forked from one seed taken off the organism's
  // tick stream: the same one draw the old per-axon loss streams were forked from, so no other
  // draw of the tick moved. What the cell emits reaches its axons exactly.
  const Rng faultBase(rng());
  for (SkeletonNode& node : organism.nodes) {
    if (!isCell(node)) {
      continue;
    }
    // D202: the cell's own signal at its emission widths (the finest each sense has on its
    // outbound axons); its last signal read at those widths; the faults act on it, per flipping
    // bit (sense order, low bit first: at width 1, D165's bit order).
    const SignalLayout widths = emissionWidths(organism, node);
    const OwnSignal intended = stemStateSignal(organism, node, widths);
    const OwnSignal before = reexpressSignal(node.lastEmitted, widths);
    Rng faultRng = faultBase.fork(node.id);
    const OwnSignal emitted = flipWithFaults(before, intended, entropyRate, faultRng);
    for (NeuralAxon& axon : organism.neuralAxons) {
      SkeletonNode* src = nullptr;
      SkeletonNode* dst = nullptr;
      if (axon.srcNodeId == node.id && axonConnected(organism, axon, src, dst)) {
        writeAxonSignal(axon, packForAxon(emitted, axon.layout), simTick);
      }
    }
    // The price of change (D62/D69): every bit the cell tried to flip against its last signal,
    // a faulted one included (a failure is still paid: that is entropy). A cell born this tick
    // changes from dark, 0, as a dead cell's light goes out to 0 (D66). Paid in payUpkeep.
    node.levelBitsFlipped = static_cast<std::uint8_t>(signalBitsFlipped(before, intended));
    node.lastEmitted = emitted;
    // D148, D165: the recent mean of each sense of the cell's own signal (primed by its first
    // signal, then a running mean over the organism's eligibility window), so next tick's
    // activation reads this signal against it sense by sense as a receiver reads an axon's. A
    // sense it does not hear (D202) is left as it was.
    if (!node.selfMeanPrimed) {
      for (std::size_t b = 0; b < kSignalBits; ++b) {
        node.selfSenseMean[b] = emitted.fraction(b);
      }
      node.selfMeanPrimed = true;
    }
    const float selfWindow = std::max(1.0f, organism.eligibilityTicks);
    for (std::size_t b = 0; b < kSignalBits; ++b) {
      if (emitted.heard(b)) {
        node.selfSenseMean[b] += (emitted.fraction(b) - node.selfSenseMean[b]) / selfWindow;
      }
    }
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

// --- Signal register and push rule v2 (D57) ---------------------------------------------------

SlotReading::SlotReading(std::uint8_t bits) {
  for (std::size_t b = 0; b < kSignalBits; ++b) {
    x[b] = static_cast<float>((bits >> b) & 1u);
  }
  carried = kSignalBitMask;
}

std::optional<SlotReading> ownSlotReading(const OwnSignal& own) {
  SlotReading r;
  for (std::size_t b = 0; b < kSignalBits; ++b) {
    if (own.heard(b)) {
      r.x[b] = own.fraction(b);
      r.carried = static_cast<std::uint8_t>(r.carried | (1u << b));
    }
  }
  if (r.carried == 0) {
    return std::nullopt;  // D202 (ruling 4): it hears nothing of itself
  }
  return r;
}

RegisterInputs registerInputs(const Organism& organism, const SkeletonNode& node) {
  const std::size_t sockets = socketCount(node);
  RegisterInputs inputs(1 + sockets);
  // D202 (ruling 4): the own slot reads what the cell emitted, each sense at its emission width
  // (a sense it sends on no axon is left out; nothing heard: the slot is absent).
  inputs[kRegisterOwnSlot] = ownSlotReading(node.lastEmitted);
  // Per socket: the latest deliveries on the axons into this cell that sit in it. With several
  // (twins, or two neighbours sharing a socket) each sense reads the highest of their fractions
  // (D202; at width 1 the bitwise OR of D165, which was their rounded mean while a signal was a
  // number), so no axon wins by its place in the list. A sense none of them carries is left out.
  std::vector<std::uint64_t> latest(sockets, 0);
  std::vector<bool> any(sockets, false);
  const auto counts = [&](const NeuralAxon& axon) {
    if (axon.dstNodeId != node.id || axon.uncappedNodeId != 0 ||
        axon.dstSocket >= sockets || !axon.lastReceived.valid) {
      return false;
    }
    const SkeletonNode* src = organism.findNode(axon.srcNodeId);
    return src != nullptr && isCell(*src);
  };
  for (const NeuralAxon& axon : organism.neuralAxons) {
    if (!counts(axon)) {
      continue;
    }
    const std::uint8_t s = axon.dstSocket;
    latest[s] = any[s] ? std::max(latest[s], axon.lastReceived.tick) : axon.lastReceived.tick;
    any[s] = true;
  }
  std::vector<SlotReading> reading(sockets);
  for (const NeuralAxon& axon : organism.neuralAxons) {
    if (counts(axon) && axon.lastReceived.tick == latest[axon.dstSocket]) {
      SlotReading& r = reading[axon.dstSocket];
      for (std::size_t b = 0; b < kSignalBits; ++b) {
        const unsigned width = axon.layout[b];
        if (width == 0) {
          continue;
        }
        const float x =
            levelFraction(fieldLevel(axon.lastReceived.word, axon.layout, b), width);
        const bool seen = ((r.carried >> b) & 1u) != 0;
        r.x[b] = seen ? std::max(r.x[b], x) : x;
        r.carried = static_cast<std::uint8_t>(r.carried | (1u << b));
      }
    }
  }
  for (std::size_t s = 0; s < sockets; ++s) {
    if (reading[s].carried != 0) {
      inputs[1 + s] = reading[s];
    }
  }
  return inputs;
}

TemplateMatchCount templateMatchCount(const RegisterTemplate& t, const RegisterInputs& inputs) {
  // D202 step 2: over the present slots and their carried senses, the care sum C = sum c and the
  // disagreement D = sum c |x - e| (c the care weight in level units, careWeight; x the field's
  // fraction of its width; e = expected / 63). At width 1 with converted levels (0, 63) every
  // term is 63 x a whole number, exactly: C = 63 x the cared bits, D = 63 x the disagreeing ones.
  TemplateMatchCount m;
  const double levelMax = static_cast<double>(kSignalLevelMax);
  for (std::size_t i = 0; i < inputs.size() && i < t.expected.size() && i < t.care.size(); ++i) {
    if (!inputs[i].has_value()) {
      continue;
    }
    const SlotReading& in = *inputs[i];
    for (std::size_t b = 0; b < kSignalBits; ++b) {
      const unsigned c = careWeight(t.care[i][b]);
      if (((in.carried >> b) & 1u) == 0 || c == 0) {
        continue;
      }
      const double e = static_cast<double>(t.expected[i][b]) / levelMax;
      m.cared += static_cast<double>(c);
      m.disagreeing += static_cast<double>(c) * std::abs(static_cast<double>(in.x[b]) - e);
    }
  }
  return m;
}

float templateMatch(const RegisterTemplate& t, const RegisterInputs& inputs) {
  return templateMatchCount(t, inputs).match();
}

float TemplateMatchCount::match() const {
  // (C - D) / C, the algebraic form of 1 - D / C that is exact at width 1 (where it is agreeing
  // cared bits / cared bits, D165's float exactly: the double quotient of the same whole numbers,
  // rounded once more to float, is the float quotient). No care: 0.
  return cared > 0.0 ? static_cast<float>((cared - disagreeing) / cared) : 0.0f;
}

int bestTemplate(const EnergyRegister& reg, const RegisterInputs& inputs, float* match) {
  // D202 (D165 at width 1): the highest match wins, compared as fractions (A / C against A' / C',
  // cross-multiplied; exact at width 1, where every term is a whole number); ties go to the
  // earlier template (stack order). No care present scores 0.
  int best = -1;
  TemplateMatchCount bestCount;
  for (std::size_t i = 0; i < reg.templates.size(); ++i) {
    const TemplateMatchCount m = templateMatchCount(reg.templates[i], inputs);
    // m / m.cared > best / best.cared, with 0 / 0 read as 0.
    const double lhs = m.agreeing() * std::max(1.0, bestCount.cared);
    const double rhs = bestCount.agreeing() * std::max(1.0, m.cared);
    if (best < 0 || lhs > rhs) {
      best = static_cast<int>(i);
      bestCount = m;
    }
  }
  if (match != nullptr) {
    *match = bestCount.match();
  }
  return best;
}

std::size_t valveBitsFlipped(const EnergyRegister& reg, int fromTemplate, int toTemplate,
                             std::size_t sockets) {
  // A valve's level while template t wins (D116); closed (0) with no winner (an empty register,
  // or a cell that has not routed yet).
  const auto level = [&](int t, std::size_t s) -> std::uint8_t {
    if (t < 0 || static_cast<std::size_t>(t) >= reg.templates.size()) {
      return 0;
    }
    const SocketLevels& drive = reg.templates[static_cast<std::size_t>(t)].drive;
    return s < drive.size() ? drive[s] : std::uint8_t{0};
  };
  std::size_t flipped = 0;
  for (std::size_t s = 0; s < sockets; ++s) {
    // The rule of a signal level's change: popcount(old XOR new), plain binary.
    flipped += static_cast<std::size_t>(
        signalBitsFlipped(level(fromTemplate, s), level(toTemplate, s)));
  }
  return flipped;
}

void switchOnAtSpawn(Organism& organism) {
  // The body as its first tick will read itself: every cell lit at the level it secretes now,
  // each level delivered along its axons (exactly, as writeAxonConfidence sends: no loss, so no
  // draw). Only the cells' last level and last winner are kept; the axons of the body itself are
  // untouched (its first emitSignals writes them).
  Organism lit = organism;
  for (std::size_t i = 0; i < organism.nodes.size(); ++i) {
    SkeletonNode& node = organism.nodes[i];
    if (!isCell(node)) {
      continue;
    }
    node.lastEmitted = stemStateSignal(organism, node, emissionWidths(organism, node));
    lit.nodes[i].lastEmitted = node.lastEmitted;
  }
  for (NeuralAxon& axon : lit.neuralAxons) {
    SkeletonNode* src = nullptr;
    SkeletonNode* dst = nullptr;
    if (axonConnected(lit, axon, src, dst) && isCell(*src)) {
      writeAxonSignal(axon, packForAxon(src->lastEmitted, axon.layout), organism.createdAtTick);
    }
  }
  for (std::size_t i = 0; i < organism.nodes.size(); ++i) {
    SkeletonNode& node = organism.nodes[i];
    if (!isCell(node)) {
      continue;
    }
    node.lastTemplate =
        bestTemplate(node.energyRegister, registerInputs(lit, lit.nodes[i]), &node.lastMatch);
  }
}

float changeCostThisTick(const SkeletonNode& node, float entropyRate) {
  return static_cast<float>(static_cast<unsigned>(node.levelBitsFlipped) +
                            static_cast<unsigned>(node.valveBitsFlipped)) *
         entropyRate;
}

namespace {

// An outbound, capped axon of `node` to a live cell.
bool outboundToLiveCell(const Organism& organism, const SkeletonNode& node, const NeuralAxon& axon) {
  if (axon.srcNodeId != node.id || axon.uncappedNodeId != 0) {
    return false;
  }
  const SkeletonNode* dst = organism.findNode(axon.dstNodeId);
  return dst != nullptr && isCell(*dst);
}

}  // namespace

std::size_t registerSlotCount(const Organism& organism, const SkeletonNode& node) {
  if (node.energyRegister.templates.empty()) {
    return 0;
  }
  std::vector<bool> wired(socketCount(node), false);
  for (const NeuralAxon& axon : organism.neuralAxons) {
    if (axon.srcSocket < wired.size() && outboundToLiveCell(organism, node, axon)) {
      wired[axon.srcSocket] = true;
    }
  }
  const auto sockets = static_cast<std::size_t>(std::count(wired.begin(), wired.end(), true));
  return node.energyRegister.templates.size() * sockets;
}

namespace {
// The bandwidth a sac is fed at: the placenta's join's (its axon genes; the cord's until
// 2026-12-19): the tissue it lays down becomes the placenta and its join.
int cordFeedBandwidth(const FruitingGenes& fruiting) {
  return std::max(1, static_cast<int>(std::floor(clamp01f(fruiting.join.axon.feedWeightGene) *
                                                 static_cast<float>(kAxonChannelCapacity))));
}
}  // namespace

int sacFeedBandwidth(const Organism& organism) { return cordFeedBandwidth(organism.fruiting); }

int sacFeedBandwidth(const Organism& organism, const SkeletonNode& cell) {
  return cordFeedBandwidth(cellFruitingGenes(organism, cell));
}

std::uint64_t organismSacStore(const Organism& organism) {
  std::uint64_t total = 0;
  for (const BudSac& sac : organism.sacs) {
    total += sac.store.size() + sac.built;  // its loose bytes and its tissue (D146)
  }
  return total;
}

std::uint64_t releaseSac(Organism& organism, std::size_t sacIndex, EnergonField& field,
                         float entropyRate, Rng& rng) {
  if (sacIndex >= organism.sacs.size()) {
    return 0;
  }
  const BudSac sac = std::move(organism.sacs[sacIndex]);
  organism.sacs.erase(organism.sacs.begin() + static_cast<std::ptrdiff_t>(sacIndex));
  const std::uint64_t units = sac.store.size() + sac.built;  // loose bytes and tissue (D146)
  if (units == 0) {
    return 0;
  }
  float x = organism.rootWorldX();
  float y = organism.rootWorldY();
  float z = organism.rootWorldZ();
  if (const SkeletonNode* cell = organism.findNode(sac.cellId)) {
    x = cell->worldX;
    y = cell->worldY;
    z = cell->worldZ;
  }
  return releaseStructureAt(organism, x, y, z, units, field, entropyRate, rng);
}

// --- Emission (D70, D71, D73, D74, D101-D103, D107; 2026-11-29) ------------------------------

float socketWorldYaw(const Organism& organism, const SkeletonNode& node, std::uint8_t socket) {
  // The socket's turn in the link frame (in the cell's own count, D98, D100), turned to the world
  // at the cell (the link frame plus the cell's measured link-to-world rotation).
  return frameTurnToWorldDirection(organism, node.id,
                                   socketLinkTurn(cellSocketFrame(node), socket));
}

void socketPoint(const SkeletonNode& node, float yaw, float& x, float& z) {
  const float r = cellColliderRadius(kWorldCellSize);
  x = node.worldX + std::sin(yaw) * r;
  z = node.worldZ + std::cos(yaw) * r;
}

const RegisterTemplate* winningTemplate(const SkeletonNode& node) {
  if (node.lastTemplate < 0 ||
      static_cast<std::size_t>(node.lastTemplate) >= node.energyRegister.templates.size()) {
    return nullptr;
  }
  return &node.energyRegister.templates[static_cast<std::size_t>(node.lastTemplate)];
}

std::uint8_t emissionPatternByte(const RegisterTemplate* t, std::size_t i) {
  // The darkest byte that exists when there is no pattern (a cell with no winner drives nothing).
  if (t == nullptr) {
    return 1;
  }
  return static_cast<std::uint8_t>(
      std::lround(std::clamp(t->emission[i % kEmissionPatternBytes], 1.0f, 255.0f)));
}

std::vector<std::uint8_t> layTape(SkeletonNode& node, const RegisterTemplate* t,
                                  std::uint64_t units, Rng& rng) {
  // The units' value, a whole number of field value (unitsToFieldValue, as every release), laid
  // as the pattern's bytes from where the cell's cycle stands; the last byte holds what is left of
  // the value (at most its pattern byte), so the bytes carry the value exactly.
  std::vector<std::uint8_t> tape;
  if (units == 0) {
    return tape;
  }
  std::uint64_t value = unitsToFieldValue(units, rng);
  while (value > 0) {
    const std::uint8_t p = emissionPatternByte(t, node.emissionPhase);
    const auto b = static_cast<std::uint8_t>(std::min<std::uint64_t>(p, value));
    tape.push_back(b);
    value -= b;
    node.emissionPhase =
        static_cast<std::uint8_t>((node.emissionPhase + 1) % kEmissionPatternBytes);
  }
  return tape;
}

std::uint64_t organismEmissionUnits(const Organism& organism) {
  std::uint64_t total = 0;
  for (const EmissionParcel& parcel : organism.emissions) {
    total += parcel.units;
  }
  return total;
}

void push(Organism& organism, std::uint64_t simTick, float entropyRate, Rng& rng) {
  const std::size_t nodeCount = organism.nodes.size();
  const auto indexOf = [&](const SkeletonNode* node) {
    return static_cast<std::size_t>(node - organism.nodes.data());
  };

  // 1. Routing: every live cell's best template, from the bytes delivered this tick (set before
  //    this phase) and its own emitted byte, so the routing does not depend on list order.
  std::vector<std::vector<float>> routing(nodeCount);
  for (std::size_t i = 0; i < nodeCount; ++i) {
    SkeletonNode& node = organism.nodes[i];
    routing[i].assign(socketCount(node), 0.0f);
    const int previous = node.lastTemplate;  // last tick's winner: the valves as they are set
    node.lastTemplate = -1;
    node.lastMatch = 0.0f;
    node.valveBitsFlipped = 0;
    if (node.deathStage == CellDeathStage::Dying) {
      // D236: a dying cell pushes by the drives it had when it began dying (frozen; it reads
      // nothing and pays no price of change).
      node.lastTemplate = node.dyingTemplate;
      if (node.dyingTemplate >= 0 &&
          static_cast<std::size_t>(node.dyingTemplate) < node.energyRegister.templates.size()) {
        const RegisterTemplate& t =
            node.energyRegister.templates[static_cast<std::size_t>(node.dyingTemplate)];
        for (std::size_t s = 0; s < routing[i].size() && s < t.drive.size(); ++s) {
          routing[i][s] = valveDrive(t.drive[s]);
        }
      }
      continue;
    }
    if (!isCell(node)) {
      continue;
    }
    float match = 0.0f;
    const int best = bestTemplate(node.energyRegister, registerInputs(organism, node), &match);
    node.lastTemplate = best;
    node.lastMatch = match;
    // The price of change (D62/D116): every valve bit this winner flips (none while the same
    // template keeps winning). Paid in payUpkeep.
    node.valveBitsFlipped = static_cast<std::uint16_t>(std::min<std::size_t>(
        valveBitsFlipped(node.energyRegister, previous, best, routing[i].size()), 0xFFFFu));
    if (best >= 0) {
      const RegisterTemplate& t = node.energyRegister.templates[static_cast<std::size_t>(best)];
      for (std::size_t s = 0; s < routing[i].size() && s < t.drive.size(); ++s) {
        routing[i][s] = valveDrive(t.drive[s]);  // level / 63 (D116)
      }
    }
  }

  // 2. Every flow: on an axon, drive x its bandwidth; into a sac, drive x the sac bandwidth; out
  //    of a vent or into a flagellum, drive x kAxonChannelCapacity units; into an open axon,
  //    drive x its bandwidth. The fill gradient plays no part.
  enum class FlowKind : std::uint8_t { Axon, Sac, Vent, Flagellum, Bleed };
  struct Flow {
    SkeletonNode* from = nullptr;
    SkeletonNode* to = nullptr;  // nullptr: a sac, a vent, a flagellum or an open axon
    std::size_t axon = static_cast<std::size_t>(-1);
    std::uint8_t socket = 0;  // a sac's, vent's or flagellum's socket (an open axon's own)
    int bandwidth = 1;
    double want = 0.0;
    std::uint32_t carried = 0;
    // This flow's own random stream, keyed by what it is (the axon's id, or the sac's, vent's or
    // flagellum's cell and socket), so no draw depends on where the flow sits in a list (D11).
    std::uint64_t key = 0;
    FlowKind kind = FlowKind::Axon;
    // D206, D207: of the push into a growing axon, what its growth share pays for its growth
    // (want, then whole bytes), and whether that covers this tick's whole due (its plan's limit).
    double growWant = 0.0;
    std::uint32_t grow = 0;
    bool completes = false;
  };
  std::vector<Flow> flows;
  const std::size_t axonCount = organism.neuralAxons.size();
  // D206, D207 (axons grow over ticks): what each growing axon owes and may grow this tick,
  // judged on the body as it lies at the start of the push (planAxonGrowth).
  std::vector<AxonGrowthPlan> growth(axonCount);
  bool anyGrowing = false;
  for (std::size_t k = 0; k < axonCount; ++k) {
    // D236: only a live cell builds (a dying one pushes, it does not grow its axons).
    const SkeletonNode* grower = organism.findNode(organism.neuralAxons[k].srcNodeId);
    if (axonGrowing(organism.neuralAxons[k]) && !organism.neuralAxons[k].withdrawing &&
        grower != nullptr && isCell(*grower)) {
      growth[k] = planAxonGrowth(organism, organism.neuralAxons[k], kWorldCellSize);
      anyGrowing = anyGrowing || growth[k].growing;
    }
  }
  std::vector<int> bandwidthOf(axonCount, 1);
  // D218 (Paul 2026-12-08): which axons are joined at both ends for this push (axonConnected);
  // only those learn their feed weight (step 8).
  std::vector<bool> joined(axonCount, false);
  // Which sockets of each cell hold an outbound axon (capped or open), in the cell's own count
  // (D92, D98): a vent or a flagellum acts only with none there (an axon in a socket carries the
  // drive whatever the type, D71).
  std::vector<std::vector<bool>> outboundAt(nodeCount);
  for (std::size_t i = 0; i < nodeCount; ++i) {
    outboundAt[i].assign(socketCount(organism.nodes[i]), false);
  }
  for (std::size_t k = 0; k < axonCount; ++k) {
    NeuralAxon& axon = organism.neuralAxons[k];
    axon.lastCarriedBytes = 0;
    axon.lastDeliveredBytes = 0;
    axon.lastGrowthBytes = 0;
    axon.lastDrive = 0.0f;
    bandwidthOf[k] = axonFeedBandwidth(axon);
    axon.lastBandwidthBytes = static_cast<std::uint32_t>(bandwidthOf[k]);
    if (SkeletonNode* owner = organism.findNode(axon.srcNodeId);
        owner != nullptr && axon.srcSocket < outboundAt[indexOf(owner)].size()) {
      outboundAt[indexOf(owner)][axon.srcSocket] = true;
    }
    if (axon.withdrawing) {
      continue;  // D236: a join being withdrawn carries nothing
    }
    SkeletonNode* src = nullptr;
    SkeletonNode* dst = nullptr;
    const bool connected = axonConnected(organism, axon, src, dst);
    // D236: a dying cell keeps pushing along its capped axons into live cells (its drives frozen).
    const bool dyingSender =
        !connected && axon.uncappedNodeId == 0 &&
        (src = organism.findNode(axon.srcNodeId)) != nullptr &&
        src->deathStage == CellDeathStage::Dying &&
        (dst = organism.findNode(axon.dstNodeId)) != nullptr && isCell(*dst);
    if (connected || dyingSender) {
      if (connected) {
        joined[k] = true;
        axon.everJoined = true;  // D220
      }
      if (axon.srcSocket >= routing[indexOf(src)].size()) {
        continue;
      }
      const float drive = routing[indexOf(src)][axon.srcSocket];
      axon.lastDrive = drive;
      if (drive > 0.0f) {
        flows.push_back({src, dst, k, axon.srcSocket, bandwidthOf[k],
                         static_cast<double>(drive) * static_cast<double>(bandwidthOf[k]), 0,
                         axon.id, FlowKind::Axon});
      }
      continue;
    }
    // A loose axon is an open pipe (D101, D102): an outbound axon of a live cell, open at its far
    // end, carries the drive on its socket x its bandwidth and bleeds it into the water at its tip.
    src = organism.findNode(axon.srcNodeId);
    if (src == nullptr || !isSender(*src) || axon.uncappedNodeId == 0 ||
        axon.uncappedNodeId != axon.dstNodeId || axon.srcSocket >= routing[indexOf(src)].size()) {
      continue;
    }
    const float drive = routing[indexOf(src)][axon.srcSocket];
    axon.lastDrive = drive;
    // D220 (Paul 2026-12-08): an open axon that was never joined is sealed. With nothing to build
    // (complete at its reach, or not growing) it takes no flow at all: its push stays with the
    // sender. A growing one keeps its flow so its growth share can build it (D219, below).
    if (!axon.everJoined && !(growth[k].growing && !growth[k].complete)) {
      continue;
    }
    if (drive > 0.0f) {
      flows.push_back({src, nullptr, k, axon.srcSocket, bandwidthOf[k],
                       static_cast<double>(drive) * static_cast<double>(bandwidthOf[k]), 0,
                       axon.id, FlowKind::Bleed});
    }
  }
  // A drive on an empty socket fills a sac only where a placenta would fit (GrowthPlacement.hpp,
  // 2026-11-27): an empty socket with no room is not somewhere a cell can grow, so the drive
  // there delivers nothing and the energy stays with the sender. A sac already there then leaks
  // away (D70). Every live cell may fruit (D65, 2026-11-27: placentas and cells of a bud in
  // gestation included; valves copy exactly, so whether they do is left to physics and selection).
  //
  // Socket types (D71): what a drive on a socket with no outbound axon does depends on the
  // socket's type. A bud site fills a sac; a vent emits the cell's store into the water as the
  // winning template's tape (D73, D107); a flagellum spends it as work, thrust if wet (D74). A
  // junction with no axon (a planned neighbour not built yet, a broken bond) moves nothing: the
  // energy stays with the sender. (An axon in a socket carries the drive whatever the type, above.)
  // A vent or flagellum has no wire: its bandwidth is one axon channel's, kAxonChannelCapacity.
  const auto socketKey = [](const SkeletonNode& node, std::uint8_t s) {
    return (1ULL << 63) | (static_cast<std::uint64_t>(node.id) << 8) | s;
  };
  for (std::size_t i = 0; i < nodeCount; ++i) {
    SkeletonNode& node = organism.nodes[i];
    if (!isSender(node)) {
      continue;
    }
    for (std::size_t si = 0; si < routing[i].size(); ++si) {
      const auto s = static_cast<std::uint8_t>(si);
      const float drive = routing[i][s];
      if (drive <= 0.0f) {
        continue;
      }
      switch (node.socketTypes[s]) {
        case SocketType::BudSite:
          // Judged and fed by the cell's own plan (D123): its join (one cell width since
          // 2026-12-19) and the join's bandwidth.
          if (socketAvailableForGrowth(organism, node.id, s, placentaBoneLength(organism, node),
                                       kWorldCellSize)) {
            const int sacBandwidth = sacFeedBandwidth(organism, node);
            flows.push_back({&node, nullptr, static_cast<std::size_t>(-1), s, sacBandwidth,
                             static_cast<double>(drive) * static_cast<double>(sacBandwidth), 0,
                             socketKey(node, s), FlowKind::Sac});
          }
          break;
        case SocketType::Junction:
          // No axon here (or only inbound ones): nothing to push along. Moves nothing.
          break;
        case SocketType::Vent:
        case SocketType::Flagellum:
          if (!outboundAt[i][s]) {
            flows.push_back({&node, nullptr, static_cast<std::size_t>(-1), s,
                             static_cast<int>(kAxonChannelCapacity),
                             static_cast<double>(drive) * static_cast<double>(kAxonChannelCapacity),
                             0, socketKey(node, s),
                             node.socketTypes[s] == SocketType::Vent ? FlowKind::Vent
                                                                     : FlowKind::Flagellum});
          }
          break;
      }
    }
  }
  const auto findSac = [&](const SkeletonNode* cell, std::uint8_t socket) -> BudSac* {
    for (BudSac& sac : organism.sacs) {
      if (sac.cellId == cell->id && sac.socket == socket) {
        return &sac;
      }
    }
    return nullptr;
  };

  // 3. Limits from start-of-phase stores: each sender's flows scale to its spendable store (held
  //    less its own one-tick upkeep), each receiver's to its room; proportionally, so no flow
  //    has first claim. The water has no room limit.
  const double sacCapacity =
      std::max(1.0, static_cast<double>(std::lround(organism.fruiting.placenta.storeCapacity)));
  const auto scale = [&](auto sameEnd, auto limitOf) {
    std::vector<bool> done(flows.size(), false);
    for (std::size_t f = 0; f < flows.size(); ++f) {
      if (done[f]) {
        continue;
      }
      double total = 0.0;
      for (std::size_t g = f; g < flows.size(); ++g) {
        if (sameEnd(flows[f], flows[g])) {
          total += flows[g].want;
        }
      }
      const double limit = std::max(0.0, limitOf(flows[f]));
      const double factor = total > limit && total > 0.0 ? limit / total : 1.0;
      for (std::size_t g = f; g < flows.size(); ++g) {
        if (sameEnd(flows[f], flows[g])) {
          flows[g].want *= factor;
          done[g] = true;
        }
      }
    }
  };
  scale([](const Flow& a, const Flow& b) { return a.from == b.from; },
        [&](const Flow& f) {
          // The one-tick reserve is the cell's whole upkeep a tick (Paul 2026-11-30), the same
          // measure as its grace (D133, D134).
          const double reserve = cellUpkeepPerTick(organism, *f.from, entropyRate);
          const double held = static_cast<double>(f.from->store.size());
          return held - reserve;
        });
  // D207 (a heritable growth share): of a growing axon's push, its share (level / 63) builds it,
  // up to what it owes and this tick's lengthening cost; the rest flows on, limited only by the
  // receiver's room; the part of the share its growth does not need stays with the sender (it is
  // neither built nor sent). A complete axon takes no share.
  // D219 (Paul 2026-12-08, a loose cone is a sealed end): a growing axon not yet connected (its
  // flow is the open end's, Bleed) sends nothing on: the part of its push the share does not take
  // stays with the sender, as the share's unused part does. Only its growth leaves the sender.
  // (The push is judged against the sender's store, step 3 above, before the share is applied, as
  // for every growing axon; no byte of it is taken until step 5, which takes only what is built
  // and what flows.)
  // D220 (Paul 2026-12-08): sealed means never joined (NeuralAxon::everJoined), growing or not; a
  // complete never-joined axon has no flow (above). An axon left open by its far cell's death
  // bleeds (D101, D102) even while it grows again: its share builds it and the rest bleeds.
  const auto growingFlow = [&](const Flow& f) {
    return (f.kind == FlowKind::Axon || f.kind == FlowKind::Bleed) && f.axon < axonCount &&
           growth[f.axon].growing && !growth[f.axon].complete;
  };
  for (Flow& f : flows) {
    if (growingFlow(f)) {
      const double offered = axonGrowthShare(organism.neuralAxons[f.axon]) * f.want;
      f.growWant = std::min(offered, growth[f.axon].due);
      f.want = f.kind == FlowKind::Bleed && !organism.neuralAxons[f.axon].everJoined
                   ? 0.0
                   : f.want - offered;
    }
  }
  scale([](const Flow& a, const Flow& b) {
          return a.kind == b.kind && a.to == b.to &&
                 (a.to != nullptr || (a.from == b.from && a.socket == b.socket && a.key == b.key));
        },
        [&](const Flow& f) {
          if (f.kind == FlowKind::Sac) {
            const BudSac* sac = findSac(f.from, f.socket);
            return sacCapacity - static_cast<double>(sac != nullptr ? sac->store.size() : 0);
          }
          if (f.to == nullptr) {
            return std::numeric_limits<double>::max();  // the water has no room limit
          }
          const double cap = static_cast<double>(cellCapacity(organism, *f.to));
          return cap - static_cast<double>(f.to->store.size());
        });

  // 4. Whole bytes: stochastic rounding keeps the expected flow at drive x bandwidth (a small
  //    drive still moves energy). A byte rounded up is taken back if it would take a sender below
  //    empty or a receiver past its capacity. Each flow draws on its own keyed stream.
  const Rng base(rng());
  std::vector<Rng> flowRng;
  flowRng.reserve(flows.size());
  for (const Flow& f : flows) {
    flowRng.push_back(base.fork(f.key));
  }
  for (std::size_t i = 0; i < flows.size(); ++i) {
    Flow& f = flows[i];
    if (growingFlow(f)) {
      // D206, D207: the growth in whole bytes, first. Enough to cover this tick's whole due: the
      // due, stochastically rounded (exact mean); else every byte the share offers it.
      const double due = growth[f.axon].due;
      f.completes = f.growWant >= due;
      const double owed = f.completes ? due : f.growWant;
      const double wholeGrow = std::floor(owed);
      f.grow = static_cast<std::uint32_t>(wholeGrow) +
               flowRng[i].roundStochastic(static_cast<float>(owed - wholeGrow));
      f.grow = std::min<std::uint32_t>(f.grow, static_cast<std::uint32_t>(f.bandwidth));
    }
    const double whole = std::floor(f.want);
    f.carried = static_cast<std::uint32_t>(whole) +
                flowRng[i].roundStochastic(static_cast<float>(f.want - whole));
    f.carried = std::min<std::uint32_t>(f.carried, static_cast<std::uint32_t>(f.bandwidth) - f.grow);
  }
  std::vector<std::size_t> byKey(flows.size());
  for (std::size_t i = 0; i < flows.size(); ++i) {
    byKey[i] = i;
  }
  std::sort(byKey.begin(), byKey.end(),
            [&](std::size_t a, std::size_t b) { return flows[a].key < flows[b].key; });
  const auto trim = [&](auto sameEnd, auto limitOf) {
    std::vector<bool> done(flows.size(), false);
    for (std::size_t f = 0; f < flows.size(); ++f) {
      if (done[f]) {
        continue;
      }
      std::uint64_t total = 0;
      for (std::size_t g = f; g < flows.size(); ++g) {
        if (sameEnd(flows[f], flows[g])) {
          total += flows[g].carried;
          done[g] = true;
        }
      }
      const std::uint64_t limit = limitOf(flows[f]);
      // Taken back in key order (not list order), one byte per flow per round.
      while (total > limit) {
        bool cut = false;
        for (std::size_t g : byKey) {
          if (total <= limit) {
            break;
          }
          if (sameEnd(flows[f], flows[g]) && flows[g].carried > 0) {
            --flows[g].carried;
            --total;
            cut = true;
          }
        }
        if (!cut) {
          break;
        }
      }
    }
  };
  // D206, D207: growth has the first claim on the sender's store (taken back in key order, a byte per
  // flow per round, if the rounding asked for more than the store holds); the flows share the rest.
  std::vector<std::uint64_t> growFrom(nodeCount, 0);
  if (anyGrowing) {
    for (const Flow& f : flows) {
      growFrom[indexOf(f.from)] += f.grow;
    }
    for (std::size_t n = 0; n < nodeCount; ++n) {
      const std::uint64_t limit = organism.nodes[n].store.size();
      while (growFrom[n] > limit) {
        bool cut = false;
        for (std::size_t g : byKey) {
          if (growFrom[n] <= limit) {
            break;
          }
          if (indexOf(flows[g].from) == n && flows[g].grow > 0) {
            --flows[g].grow;
            flows[g].completes = false;
            --growFrom[n];
            cut = true;
          }
        }
        if (!cut) {
          break;
        }
      }
    }
  }
  trim([](const Flow& a, const Flow& b) { return a.from == b.from; },
       [&](const Flow& f) {
         const std::uint64_t held = f.from->store.size();
         const std::uint64_t grown = growFrom[indexOf(f.from)];
         return held > grown ? held - grown : 0;
       });
  trim([](const Flow& a, const Flow& b) { return a.to != nullptr && a.to == b.to; },
       [&](const Flow& f) -> std::uint64_t {
         if (f.to == nullptr) {
           return ~0ULL;
         }
         const std::size_t cap = cellCapacity(organism, *f.to);
         return cap > f.to->store.size() ? cap - f.to->store.size() : 0;
       });

  // 5. Take every payload first (from start-of-phase stores), then deliver. Each hop pays its
  //    wire's hop loss as entropy (the world entropy rate per nominal bone of length, D86); the
  //    sender paid for the bytes that left it.
  //
  //    D146 (Paul 2026-11-30, B with resorption): a sac's tissue is structure and pays the
  //    placenta's upkeep x the fraction built (D125) this tick, on the tissue as it stood at the
  //    start of the tick, stochastically rounded on the sac's own keyed stream. It is paid FIRST
  //    from this tick's inflow into the sac, before any more tissue is laid down; what the inflow
  //    does not cover the tissue pays from itself in step 7 (it digests itself). Spent upkeep is
  //    entropy, as every cell's. The budding cell's store is not charged.
  std::vector<std::uint32_t> sacDue(organism.sacs.size(), 0);
  for (std::size_t i = 0; i < organism.sacs.size(); ++i) {
    const BudSac& sac = organism.sacs[i];
    const SkeletonNode* cell = organism.findNode(sac.cellId);
    if (sac.built == 0 || cell == nullptr) {
      continue;  // no tissue; or its cell is gone (released by the reproduction pass)
    }
    const FruitingGenes& factory = cellFruitingGenes(organism, *cell);
    const double price = std::max<double>(1.0, placentaBuildBytes(factory, entropyRate));
    const double fraction = std::min(1.0, static_cast<double>(sac.built) / price);
    Rng upkeepRng =
        base.fork((1ULL << 61) | (static_cast<std::uint64_t>(sac.cellId) << 8) | sac.socket);
    sacDue[i] = upkeepRng.roundStochastic(
        static_cast<float>(fraction) * placentaUpkeepPerTick(factory, entropyRate));
  }
  for (SkeletonNode& node : organism.nodes) {
    node.dyingMovedBytes = 0;
  }
  std::vector<std::vector<std::uint8_t>> payloads(flows.size());
  for (std::size_t f = 0; f < flows.size(); ++f) {
    Flow& flow = flows[f];
    if (flow.grow > 0) {
      // D206, D207: the growth is paid out of the push (its share), and held as the axon's
      // structure (D55).
      const std::uint32_t held = static_cast<std::uint32_t>(flow.from->store.size());
      if (flow.grow > held) {
        flow.grow = held;
        flow.completes = false;
      }
      tryBuildFromCell(organism, *flow.from, flow.grow);
      organism.neuralAxons[flow.axon].structuralMass += flow.grow;
      organism.neuralAxons[flow.axon].lastGrowthBytes = flow.grow;
    }
    const std::uint32_t carried =
        std::min<std::uint32_t>(flow.carried, static_cast<std::uint32_t>(flow.from->store.size()));
    flow.carried = carried;
    payloads[f].reserve(carried);
    for (std::uint32_t b = 0; b < carried; ++b) {
      payloads[f].push_back(flow.from->store.back());
      flow.from->store.pop_back();
    }
    flow.from->ledgerAxonOut += carried;
    if (flow.from->deathStage == CellDeathStage::Dying) {
      flow.from->dyingMovedBytes += carried + flow.grow;  // D236
    }
    if (flow.axon < axonCount) {
      // What the sender pushed into the socket and that left it: the growth it paid and what
      // flowed on (D206; the fibre's drive and its feed weight's use read it, as before growth).
      // The share's unused part stayed with the sender and is not counted.
      organism.neuralAxons[flow.axon].lastCarriedBytes = carried + flow.grow;
    }
  }
  std::vector<std::size_t> emitting;  // vents, flagella and open axons, delivered below
  for (std::size_t f = 0; f < flows.size(); ++f) {
    const Flow& flow = flows[f];
    const auto carried = static_cast<std::uint32_t>(payloads[f].size());
    if (carried == 0) {
      continue;
    }
    if (flow.kind == FlowKind::Vent || flow.kind == FlowKind::Flagellum ||
        flow.kind == FlowKind::Bleed) {
      emitting.push_back(f);
      continue;
    }
    // The hop loss of the wire's length (D86): the axon's bone, or into a sac the join length the
    // sac becomes (one cell width since 2026-12-19; the cord length before).
    const float eta = 1.0f - hopLossRate(flow.axon < axonCount
                                             ? axonBoneLength(organism.neuralAxons[flow.axon])
                                             : placentaBoneLength(organism, *flow.from),
                                         entropyRate);
    const std::uint32_t delivered = std::min<std::uint32_t>(
        carried, flowRng[f].roundStochastic(static_cast<float>(carried) * eta));
    organism.ledgerEntropy += carried - delivered;
    if (flow.axon < axonCount) {
      organism.neuralAxons[flow.axon].lastDeliveredBytes = delivered;
    }
    std::vector<std::uint8_t>* into = nullptr;
    std::uint32_t upkeep = 0;  // bytes spent on the sac tissue's upkeep, first (D146)
    std::uint32_t laid = 0;    // bytes laid down as a sac's tissue (D146), or a cell's tank (D157)
    if (flow.to != nullptr) {
      into = &flow.to->store;
      flow.to->ledgerAxonIn += delivered;
      flow.to->conveyInBytesTotal += delivered;
      // D157: bytes beyond the receiver's tank grow it and pay its price from themselves. Its
      // room stays its capacity less its store (step 4), so the grown tank holds the rest.
      laid = landInStore(*flow.to, cellCapacity(organism, *flow.to), delivered);
    } else {
      BudSac* sac = findSac(flow.from, flow.socket);
      if (sac == nullptr) {
        BudSac fresh;
        fresh.cellId = flow.from->id;
        fresh.socket = flow.socket;
        fresh.startTick = simTick;
        organism.sacs.push_back(std::move(fresh));
        sac = &organism.sacs.back();
      }
      sac->lastFedTick = simTick;
      into = &sac->store;
      // D146 (Paul 2026-11-30, B with resorption): the tissue's upkeep is paid first from this
      // inflow (spent, entropy).
      const auto sacIndex = static_cast<std::size_t>(sac - organism.sacs.data());
      if (sacIndex < sacDue.size()) {
        upkeep = std::min(delivered, sacDue[sacIndex]);
        sacDue[sacIndex] -= upkeep;
        organism.ledgerEntropy += upkeep;
      }
      // Then the bytes are laid down as placenta tissue as they arrive, until the tissue reaches
      // the placenta's price; building is a conversion and pays the entropy share. Bytes beyond
      // that stay loose.
      // The price is the budding cell's own plan's (cellFruitingGenes), at the world's rate (D138).
      const std::uint64_t price =
          placentaBuildBytes(cellFruitingGenes(organism, *flow.from), entropyRate);
      if (sac->built < price) {
        const double bytesNeeded =
            std::ceil(static_cast<double>(price - sac->built) / (1.0 - entropyRate));
        laid = static_cast<std::uint32_t>(
            std::min<double>(static_cast<double>(delivered - upkeep), bytesNeeded));
        const std::uint32_t heat = std::min<std::uint32_t>(
            laid, flowRng[f].roundStochastic(static_cast<float>(laid) * entropyRate));
        organism.ledgerEntropy += heat;
        sac->built += laid - heat;
      }
    }
    for (std::uint32_t b = upkeep + laid; b < delivered; ++b) {
      into->push_back(energonHopCoolByte(payloads[f][b], eta));
    }
  }

  // 6. Out into the water (D71, D73, D74, D101, D102, D107), each cell's in its own count (its
  //    sockets in order, then by key), so its tape's cycle does not depend on the flow list. A
  //    vent: no wire, no hop; the dial's share (kEntropyRate) is entropy and the rest leaves at
  //    the socket as tape. An open axon: its length's hop loss is entropy, then the dial's share
  //    of what reaches the tip, and the rest leaves there as tape (no pump, no thrust; its blob's
  //    recoil, D239, at release). A
  //    flagellum: every unit is work, entropy; the emission phase gives the stroke its thrust.
  std::sort(emitting.begin(), emitting.end(), [&](std::size_t a, std::size_t b) {
    if (flows[a].from->id != flows[b].from->id) {
      return flows[a].from->id < flows[b].from->id;
    }
    if (flows[a].socket != flows[b].socket) {
      return flows[a].socket < flows[b].socket;
    }
    return flows[a].key < flows[b].key;
  });
  for (const std::size_t f : emitting) {
    const Flow& flow = flows[f];
    SkeletonNode& from = *flow.from;
    const auto carried = static_cast<std::uint32_t>(payloads[f].size());
    EmissionParcel parcel;
    parcel.nodeId = from.id;
    parcel.socket = flow.socket;
    parcel.y = from.worldY;
    if (flow.kind == FlowKind::Flagellum) {
      organism.ledgerEntropy += carried;
      parcel.kind = EmissionKind::Flagellum;
      parcel.work = carried;
      parcel.yaw = socketWorldYaw(organism, from, flow.socket);
      socketPoint(from, parcel.yaw, parcel.x, parcel.z);
      organism.emissions.push_back(std::move(parcel));
      continue;
    }
    std::uint32_t arrived = carried;
    if (flow.kind == FlowKind::Bleed) {
      const NeuralAxon& axon = organism.neuralAxons[flow.axon];
      const float eta = 1.0f - hopLossRate(axonBoneLength(axon), entropyRate);
      arrived = std::min<std::uint32_t>(
          carried, flowRng[f].roundStochastic(static_cast<float>(carried) * eta));
      organism.ledgerEntropy += carried - arrived;
      organism.neuralAxons[flow.axon].lastDeliveredBytes = arrived;
      parcel.kind = EmissionKind::Bleed;
      parcel.axonId = axon.id;
      float tipX = axon.uncappedWorldX;
      float tipZ = axon.uncappedWorldZ;
      if (const SkeletonNode* end = organism.findNode(axon.dstNodeId); end != nullptr) {
        tipX = end->worldX;  // the open end still at its dead cell (the tick it died)
        tipZ = end->worldZ;
      } else {
        freeBoneTipPose(organism, axon, tipX, tipZ);
      }
      parcel.x = tipX;
      parcel.z = tipZ;
      const float dx = tipX - from.worldX;
      const float dz = tipZ - from.worldZ;
      parcel.yaw = dx * dx + dz * dz > 1.0e-12f ? std::atan2(dx, dz)
                                                : socketWorldYaw(organism, from, flow.socket);
    } else {
      parcel.kind = EmissionKind::Tape;
      parcel.yaw = socketWorldYaw(organism, from, flow.socket);
      socketPoint(from, parcel.yaw, parcel.x, parcel.z);
    }
    // The emission's own entropy (D107: every operation, emission included).
    const std::uint32_t dial = std::min<std::uint32_t>(
        arrived, flowRng[f].roundStochastic(static_cast<float>(arrived) * entropyRate));
    organism.ledgerEntropy += dial;
    parcel.units = arrived - dial;
    parcel.tape = layTape(from, winningTemplate(from), parcel.units, flowRng[f]);
    if (parcel.units > 0) {
      organism.emissions.push_back(std::move(parcel));
    }
  }

  // 7. The leaky sac (D70): a sac has no wall and loses kEntropyRate of its loose bytes per tick
  //    into the water at its socket (stochastic rounding on the sac's own keyed stream). Its
  //    tissue (D146) does not leak: it is structure. What of its upkeep this tick's inflow did
  //    not pay (step 5) it takes from itself: the tissue digests itself and the unpaid upkeep
  //    leaves as entropy (Paul 2026-11-30, B with resorption). A weak push shrinks back to the
  //    tissue its inflow can keep (inflow = fraction x upkeep); with no push the tissue wastes
  //    away. An empty sac with no tissue is gone.
  organism.lastSacLeakUnits = 0;
  for (std::size_t i = organism.sacs.size(); i-- > 0;) {
    BudSac& sac = organism.sacs[i];
    SkeletonNode* cell = organism.findNode(sac.cellId);
    if (cell == nullptr) {
      continue;  // dissolved by the reproduction pass (settleBudSacs)
    }
    if (i < sacDue.size() && sacDue[i] > 0) {
      const std::uint64_t digested = std::min<std::uint64_t>(sac.built, sacDue[i]);
      sac.built -= digested;
      organism.ledgerEntropy += digested;
    }
    if (!sac.store.empty()) {
      Rng leakRng = base.fork((1ULL << 62) | (static_cast<std::uint64_t>(sac.cellId) << 8) |
                              sac.socket);
      const std::uint32_t leak = std::min<std::uint32_t>(
          static_cast<std::uint32_t>(sac.store.size()),
          leakRng.roundStochastic(static_cast<float>(sac.store.size()) * entropyRate));
      if (leak > 0) {
        sac.store.erase(sac.store.end() - static_cast<std::ptrdiff_t>(leak), sac.store.end());
        EmissionParcel parcel;
        parcel.kind = EmissionKind::SacLeak;
        parcel.nodeId = cell->id;
        parcel.socket = sac.socket;
        parcel.yaw = socketWorldYaw(organism, *cell, sac.socket);
        socketPoint(*cell, parcel.yaw, parcel.x, parcel.z);
        parcel.y = cell->worldY;
        parcel.units = leak;
        organism.emissions.push_back(std::move(parcel));
        organism.lastSacLeakUnits += leak;
      }
    }
    if (sac.store.empty() && sac.built == 0) {
      organism.sacs.erase(organism.sacs.begin() + static_cast<std::ptrdiff_t>(i));
    }
  }

  // 7b. Growth (D206, D207): every growing axon lengthens to what its structure pays for, once
  //     what it already is is paid (a loose tip that then touches a cell where a bond is allowed
  //     connects, D205), in body order (a junction one axon takes this tick is taken for the
  //     next); an axon at its reach and paid for is complete.
  if (anyGrowing) {
    std::vector<bool> completes(axonCount, false);
    for (const Flow& f : flows) {
      if (growingFlow(f) && f.completes) {
        completes[f.axon] = true;
      }
    }
    for (std::size_t k = 0; k < axonCount; ++k) {
      if (growth[k].growing) {
        NeuralAxon& axon = organism.neuralAxons[k];
        applyAxonGrowth(organism, axon, growth[k], axon.lastGrowthBytes, completes[k],
                        kWorldCellSize);
      }
    }
    updateFreeBoneTips(organism);
    organism.kinematicsSkeletonScratchValid_ = false;
  }

  // 8. Feed-weight learning (D7): every axon's bandwidth follows what it carried. D218 (Paul
  //    2026-12-08): only an axon joined at both ends in this push learns ("how can something
  //    without two ends learn anything? There's no feedback"). A loose axon (a growing cone, an
  //    open axon) keeps its feed weight, neither learning nor relaxing to its gene; a cone starts
  //    learning from the weight it had (its gene's, D206) with the first push after it connects.
  for (std::size_t k = 0; k < axonCount; ++k) {
    if (!joined[k]) {
      continue;
    }
    NeuralAxon& axon = organism.neuralAxons[k];
    updateFeedWeight(axon, axon.lastCarriedBytes, bandwidthOf[k], organism.forgetTicks);
  }

  // 9. D236 (Paul 2026-12-11): a dying cell whose push moved nothing this tick is dead: the
  //    deletion pass sends what it still holds and its structure into the water and removes it.
  for (SkeletonNode& node : organism.nodes) {
    if (node.deathStage == CellDeathStage::Dying && node.dyingMovedBytes == 0) {
      node.deathStage = CellDeathStage::Dead;
    }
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

namespace {

// Who pays an axon's rent (payUpkeep): a capped axon's SENDER, its source cell (D86 amended by
// Paul 2026-12-06: "I thought the rent was paid out of the energon that was being sent along the
// axon, so technically it would be paid out of the sender"; until then its receiver paid). Rent is
// independent of traffic (D202, bore): the source pays it from its store every tick, whatever it
// sends; its arrears, grace and pruning (D133) are on the source's account. Placenta on the mother
// (Paul 2026-12-19): the placenta's join (parent hub -> placenta, one cell width) is paid by the
// hub, the cord (placenta -> the child's first cell) by the placenta. An open axon's live end pays
// (unchanged). 0 with `free` set: an open axon with no live end (dead tissue, costs nothing).
std::uint32_t axonRentPayerId(const Organism& organism, const NeuralAxon& axon, bool& free) {
  free = false;
  if (axon.withdrawing) {
    free = true;  // D236: a join being withdrawn pays no rent
    return 0;
  }
  if (axon.uncappedNodeId == 0) {
    return axon.srcNodeId;
  }
  const std::uint32_t liveEnd = axonLiveEndNodeId(organism, axon);
  free = liveEnd == 0 || organism.findNode(liveEnd) == nullptr;
  return liveEnd;
}

}  // namespace

float cellUpkeepPerTick(const Organism& organism, const SkeletonNode& node,
                        float entropyRate) {
  if (!isCell(node)) {
    return 0.0f;
  }
  float upkeep = cellBasalPerTick(node, entropyRate) +
                 static_cast<float>(registerSlotCount(organism, node)) *
                     registerSlotUpkeepPerTick(entropyRate) +
                 capacity::senseCostPerTick(node);
  for (const NeuralAxon& axon : organism.neuralAxons) {
    bool free = false;
    if (axonRentPayerId(organism, axon, free) == node.id && !free) {
      upkeep += axonRentPerTick(axon, entropyRate);
    }
  }
  return upkeep;
}

float axonGraceBytes(const Organism& organism, const NeuralAxon& axon, float entropyRate) {
  // D133: one tick of its paying cell's whole upkeep x its grace gene, scaled by its length
  // (D95). No payer (dead tissue, or a dead receiver): no grace.
  bool free = false;
  const SkeletonNode* payer = organism.findNode(axonRentPayerId(organism, axon, free));
  if (free || payer == nullptr) {
    return 0.0f;
  }
  return std::max(0.0f, axon.upkeepGraceGene) * cellUpkeepPerTick(organism, *payer, entropyRate) *
         boneLengthRatio(axonBoneLength(axon));
}

float meanUpkeepPerTick(const Organism& organism, float entropyRate) {
  float upkeep = 0.0f;
  for (const SkeletonNode& node : organism.nodes) {
    if (!isCell(node)) {
      continue;
    }
    upkeep += cellBasalPerTick(node, entropyRate) +
              static_cast<float>(registerSlotCount(organism, node)) *
                  registerSlotUpkeepPerTick(entropyRate) +
              capacity::senseCostPerTick(node) +
              tankRentPerTick(node, entropyRate);  // D157: charged first, by payUpkeep
  }
  for (const NeuralAxon& axon : organism.neuralAxons) {
    bool free = false;
    const SkeletonNode* payer = organism.findNode(axonRentPayerId(organism, axon, free));
    if (!free && payer != nullptr && isCell(*payer)) {
      upkeep += axonRentPerTick(axon, entropyRate);
    }
  }
  return upkeep;
}

void payUpkeep(Organism& organism, EnergonField& field, float entropyRate, Rng& rng) {
  // Basal first (cell life; with its socket rent, D93/D96: every socket, wired or sealed, is
  // structural basal), then the register's upkeep (per template per wired socket) and the cell's
  // sensing upkeep (D42 taste; D94 the perceptor's cone, at the same price per area); then each
  // outbound axon's rent, scaled by its length (D86; paid by the sending cell since Paul's
  // amendment of 2026-12-06, axonRentPayerId; the receiver paid until then). Fractional costs
  // are charged by stochastic rounding on the organism's tick stream.
  //
  // The price of change (D62/D69, strict CMOS): kEntropyRate per bit the cell's 6-bit level
  // flipped this tick and per valve bit its winning template flipped (changeCostThisTick), paid by
  // the changing cell after its other upkeep, as entropy; unpaid, it is debt like any other. Each
  // cell's whole bytes are drawn on its own stream keyed by its id (a seed taken off the tick
  // stream only on a tick with a change), so a steady body draws nothing extra.
  std::vector<std::uint32_t> changeDue(organism.nodes.size(), 0);
  bool anyChange = false;
  for (const SkeletonNode& node : organism.nodes) {
    anyChange = anyChange || (isCell(node) && changeCostThisTick(node, entropyRate) > 0.0f);
  }
  if (anyChange) {
    const Rng changeBase(rng());
    for (std::size_t i = 0; i < organism.nodes.size(); ++i) {
      const SkeletonNode& node = organism.nodes[i];
      const float cost = isCell(node) ? changeCostThisTick(node, entropyRate) : 0.0f;
      if (cost > 0.0f) {
        Rng changeRng = changeBase.fork(node.id);
        changeDue[i] = changeRng.roundStochastic(cost);
      }
    }
  }
  for (std::size_t i = 0; i < organism.nodes.size(); ++i) {
    SkeletonNode& node = organism.nodes[i];
    node.levelBitsFlipped = 0;
    node.valveBitsFlipped = 0;
    if (!isCell(node)) {
      continue;
    }
    // D157 (Paul 2026-11-30): the tank's rent (the structure rule, tankRentPerTick), FIRST from
    // the store, as the placenta's tissue pays first (D146). What the store cannot pay the tank
    // pays from itself: its structure digests by the unpaid units (entropy) and it shrinks to the
    // largest tank that structure still is (tankStructure); never debt. Whole bytes by stochastic
    // rounding on a stream forked by the cell's id (fork does not advance the tick stream, so no
    // other draw of the phase moves).
    if (node.tankBytes > 0) {
      Rng tankRng = rng.fork((1ULL << 60) | node.id);
      const std::uint32_t rentDue = tankRng.roundStochastic(tankRentPerTick(node, entropyRate));
      const std::uint32_t unpaid = rentDue - spendFromCell(organism, node, rentDue);
      if (unpaid > 0) {
        const std::uint32_t mass = tankStructure(node.tankBytes);
        const std::uint32_t digested = std::min({unpaid, mass, node.structuralMass});
        node.structuralMass -= digested;
        node.ledgerStructureOut += digested;
        organism.ledgerEntropy += digested;
        // The largest tank whose structure is what is left (tankStructure rounds up, so none
        // once the structure is gone).
        const std::uint64_t left = mass - digested;
        const std::uint64_t perCell = kStemCellStorageMaxBytes;
        const std::uint64_t largest =
            unpaid > mass ? 0
                          : left * perCell /
                                static_cast<std::uint64_t>(kParthenogenesisStepBasalCost);
        node.tankBytes = static_cast<std::uint32_t>(
            std::min<std::uint64_t>(node.tankBytes, largest));
      }
    }
    const std::uint32_t basalDue = rng.roundStochastic(cellBasalPerTick(node, entropyRate));
    const std::size_t slots = registerSlotCount(organism, node);
    const std::uint32_t registerDue =
        slots > 0 ? rng.roundStochastic(static_cast<float>(slots) *
                                              registerSlotUpkeepPerTick(entropyRate)) : 0;
    const float senseCost = capacity::senseCostPerTick(node);
    const std::uint32_t tasteDue = senseCost > 0.0f ? rng.roundStochastic(senseCost) : 0;
    const std::uint32_t due = node.debtBytes + basalDue + registerDue + tasteDue + changeDue[i];
    const std::uint32_t paid = spendFromCell(organism, node, due);
    node.debtBytes = due - paid;
    // Telemetry: debt and basal (socket rent included) are paid first, then the register, then
    // taste, then the price of change.
    const std::uint32_t aheadOfRegister = due - registerDue - tasteDue - changeDue[i];
    const std::uint32_t aheadOfTaste = due - tasteDue - changeDue[i];
    const std::uint32_t aheadOfChange = due - changeDue[i];
    node.registerUpkeepPaidTotal +=
        paid > aheadOfRegister ? std::min(paid, aheadOfTaste) - aheadOfRegister : 0;
    node.tasteUpkeepPaidTotal +=
        paid > aheadOfTaste ? std::min(paid, aheadOfChange) - aheadOfTaste : 0;
    node.changeCostPaidTotal += paid > aheadOfChange ? paid - aheadOfChange : 0;
    // Ticks spent in debt (consecutive); the debt itself is in debtBytes.
    node.basalArrearsTicks =
        node.debtBytes > 0 ? static_cast<std::uint16_t>(std::min(node.basalArrearsTicks + 1, 0xFFFF))
                           : 0;
  }
  for (NeuralAxon& axon : organism.neuralAxons) {
    // D236: whether an axon withers is judged afresh every tick (Paul 2026-12-11: withering is
    // driven by income, and it can be reversed): marked here when its rent is unpaid past grace,
    // acted on by the deletion pass (pruneAxons) this tick.
    axon.transitArrearsTicks = 0;
    bool free = false;
    SkeletonNode* payer = organism.findNode(axonRentPayerId(organism, axon, free));
    if (free) {
      // An open axon with no live end: a bone of dead tissue (both its cells died). It carries
      // nothing and costs nothing; it is deleted with its cells at the end of the tick (D55).
      continue;
    }
    if (payer != nullptr && payer->deathStage == CellDeathStage::Dying) {
      // D236: an axon of a dying cell pays nothing; it goes into the water with its cell.
      continue;
    }
    if (payer == nullptr || !isCell(*payer)) {
      axon.transitArrearsTicks = static_cast<std::uint16_t>(kNeuronBasalGraceTicks);
      continue;
    }
    // Its rent scales with its length (D86); the debt it tolerates is one tick of its payer's
    // whole upkeep x its length ratio x its grace gene (D133, D95).
    const std::uint32_t due =
        axon.upkeepDebtBytes + rng.roundStochastic(axonRentPerTick(axon, entropyRate));
    const std::uint32_t paid = spendFromCell(organism, *payer, due);
    axon.upkeepDebtBytes = due - paid;
    if (axon.upkeepDebtBytes > 0 &&
        static_cast<float>(axon.upkeepDebtBytes) > axonGraceBytes(organism, axon, entropyRate)) {
      axon.transitArrearsTicks = static_cast<std::uint16_t>(kNeuronBasalGraceTicks);
    }
  }
  // Every cell past its grace (D134: its cell grace gene x its whole upkeep a tick,
  // cellUpkeepPerTick; the axons' rule, D133) dies in the same phase (one simultaneous death).
  std::vector<std::uint32_t> dying;
  for (const SkeletonNode& node : organism.nodes) {
    if (isCell(node) && node.debtBytes > 0 &&
        static_cast<float>(node.debtBytes) >
            std::max(0.0f, node.cellGraceGene) * cellUpkeepPerTick(organism, node, entropyRate)) {
      dying.push_back(node.id);
    }
  }
  killCells(organism, dying, field, entropyRate, rng);
}

void learn(Organism& organism, float entropyRate, Rng& rng) {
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
    const float scale = static_cast<float>(fixedUpkeepPerTick(organism, node, entropyRate));
    modulator[i] = std::tanh((delta - node.energyMean) / std::max(1.0f, scale));
    node.energyMean += (delta - node.energyMean) / window;
  }

  for (NeuralAxon& axon : organism.neuralAxons) {
    SkeletonNode* src = nullptr;
    SkeletonNode* dst = nullptr;
    if (!axonConnected(organism, axon, src, dst)) {
      continue;
    }
    if (!axon.lastReceived.valid) {
      continue;
    }
    // D202 (step 3; D165 at width 1): the three-factor rule (D7) on every sense of the delivered
    // signal. Pre: the sense's fraction's deviation from its own recent mean (no fixed centre);
    // one trace and one weight per sense, the axon's rule genes and learn rate shared by its
    // senses. The cost is paid on the weight change as activation reads it (the senses' changes /
    // kSignalBits), one roll for the axon; unaffordable, no sense learns this tick.
    primeAxonSenses(axon);
    axon.preMean += (static_cast<float>(axon.lastReceived.word) - axon.preMean) / window;
    const float post = dst->activation * 2.0f - 1.0f;
    const std::size_t dstIndex = static_cast<std::size_t>(dst - organism.nodes.data());
    std::array<float, kSignalBits> dw{};
    float dwSum = 0.0f;
    for (std::size_t b = 0; b < kSignalBits; ++b) {
      const float x = axonSenseFraction(axon, b);
      const float pre = x - axon.senseMean[b];
      axon.senseMean[b] += (x - axon.senseMean[b]) / window;
      const float local =
          axon.ruleA * pre * post + axon.ruleB * pre + axon.ruleC * post + axon.ruleD;
      axon.senseEligibility[b] = axon.senseEligibility[b] * traceDecay + local;
      dw[b] = axon.believeLearnRate * modulator[dstIndex] * axon.senseEligibility[b] / window;
      dwSum += std::abs(dw[b]);
    }
    axon.eligibility = 0.0f;
    for (const float e : axon.senseEligibility) {
      axon.eligibility += e / static_cast<float>(kSignalBits);  // telemetry: the mean trace
    }
    if (dwSum != 0.0f) {
      const std::uint32_t cost = rng.roundStochastic(dwSum / static_cast<float>(kSignalBits) *
                                                     kLearnCostUnitsPerWeight);
      if (cost > 0 && !trySpendFromCell(organism, *dst, cost)) {
        dw.fill(0.0f);  // cannot afford to learn this tick
      }
    }
    float mean = 0.0f;
    for (std::size_t b = 0; b < kSignalBits; ++b) {
      float& w = axon.senseWeight[b];
      w += dw[b];
      w += (axon.believeWeightGene - w) * forget;
      w = std::clamp(w, -1.0f, 1.0f);
      mean += w / static_cast<float>(kSignalBits);
    }
    axon.believeWeight = mean;  // telemetry: the senses' mean weight
  }
}

void killCell(Organism& organism, SkeletonNode& node, EnergonField& field, float entropyRate,
              Rng& rng) {
  killCells(organism, std::vector<std::uint32_t>{node.id}, field, entropyRate, rng);
}

void killCells(Organism& organism, const std::vector<std::uint32_t>& nodeIds, EnergonField& field,
               float entropyRate, Rng& rng) {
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
  // D236 (Paul 2026-12-11; supersedes D35's one-tick recycling and the burst into the field): the
  // cell begins dying. It keeps its store and its body place; from the next push it pushes its store
  // out by the drives of the template that won its last push (frozen), until a push moves nothing
  // (stem::push), and the deletion pass then removes it. Its light goes out now (D66).
  for (SkeletonNode* node : dying) {
    node->dyingTemplate = node->lastTemplate;
    node->dyingMovedBytes = 0;
    node->deathStage = CellDeathStage::Dying;
  }
  for (SkeletonNode* node : dying) {
    for (NeuralAxon& axon : organism.neuralAxons) {
      if (axon.srcNodeId == node->id) {
        silenceAxonFromDeadCell(axon);
      }
    }
    // Every capped axon INTO the dying cell opens at it (D220: joined, so it bleeds; its maker
    // keeps paying its rent or it withers, D236). The join of a gestating bud's placenta stays
    // capped: the placenta is withdrawn through it (releaseBud; up the cord until 2026-12-19). The
    // cord into a dying child's cell opens like any axon: a torn cord (ruling 2). Its own capped
    // axons into live cells stay capped: it pushes along them while it dies, and they go into the
    // water with it.
    for (NeuralAxon& axon : organism.neuralAxons) {
      if (axon.dstNodeId != node->id || axon.uncappedNodeId != 0 || axon.withdrawing) {
        continue;
      }
      const bool budJoin =
          axon.placentaJoin && std::any_of(organism.buds.begin(), organism.buds.end(),
                                           [&](const BudState& bud) {
                                             return bud.joinAxonId == axon.id;
                                           });
      if (budJoin) {
        continue;
      }
      axon.uncappedNodeId = node->id;
      axon.everJoined = true;
      axon.uncappedWorldX = node->worldX;
      axon.uncappedWorldZ = node->worldZ;
    }
    node->alive = false;
    node->neuron = NeuronType::None;
    node->ateThisTick = false;
    node->lastEmitted = OwnSignal{};
    node->debtBytes = 0;
  }

  settleOrganismDeath(organism, field, entropyRate, rng);
}

bool settleOrganismDeath(Organism& organism, EnergonField& field, float entropyRate, Rng& rng) {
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
  // Its bud sacs decay with it (push v2).
  while (!organism.sacs.empty()) {
    releaseSac(organism, organism.sacs.size() - 1, field, entropyRate, rng);
  }
  // The whole body is tissue that leaves the world of the living (D55): every cell's and every
  // axon's structural mass goes into the water, less the world entropy rate.
  for (SkeletonNode& other : organism.nodes) {
    releaseNodeStructure(organism, other, field, entropyRate, rng);
  }
  for (NeuralAxon& axon : organism.neuralAxons) {
    releaseAxonStructure(organism, axon, field, entropyRate, rng);
  }
  organism.withdrawals.clear();  // D236: a withdrawn placenta's mass went with the rest
  organism.alive = false;
  return true;
}

int ledgerImbalancedNodes(const Organism& organism) {
  int bad = 0;
  for (const SkeletonNode& node : organism.nodes) {
    const long long credit = static_cast<long long>(node.ledgerIngested + node.ledgerAxonIn +
                                                    node.ledgerBirthIn + node.ledgerGraftIn);
    const long long debit = static_cast<long long>(
        node.ledgerAxonOut + node.ledgerSpent + node.ledgerReleased + node.ledgerBirthOut +
        node.ledgerGraftOut + node.ledgerDiscarded + node.ledgerBuiltOut);
    const bool storeBalances = credit - debit == static_cast<long long>(node.store.size());
    const bool structureBalances =
        static_cast<long long>(node.ledgerStructureIn) -
            static_cast<long long>(node.ledgerStructureOut) ==
        static_cast<long long>(node.structuralMass);
    if (!storeBalances || !structureBalances) {
      ++bad;
    }
  }
  return bad;
}

// --- Structural mass (D55) -------------------------------------------------------------------

bool tryBuildFromCell(Organism& /*organism*/, SkeletonNode& builder, std::uint32_t units) {
  if (builder.store.size() < units) {
    return false;
  }
  builder.store.erase(builder.store.end() - static_cast<std::ptrdiff_t>(units), builder.store.end());
  builder.ledgerBuiltOut += units;
  return true;
}

void bookCellStructure(SkeletonNode& cell, std::uint32_t units) {
  cell.structuralMass += units;
  cell.ledgerStructureIn += units;
}

std::uint64_t releaseStructureAt(Organism& organism, float x, float y, float z,
                                 std::uint64_t units, EnergonField& field, float entropyRate,
                                 Rng& rng) {
  if (units == 0) {
    return 0;
  }
  // The shell goes into the water as raw energon at its build cost, less the world entropy
  // rate (entropy). The field conversion then rounds as every release does (unitsToFieldValue).
  const std::uint64_t entropy = std::min<std::uint64_t>(
      units, rng.roundStochastic(static_cast<float>(units) * entropyRate));
  organism.ledgerEntropy += entropy;
  releaseUnitsToFieldAt(organism, x, y, z, field, units - entropy, rng);
  return units;
}

std::uint64_t releaseNodeStructure(Organism& organism, SkeletonNode& node, EnergonField& field,
                                   float entropyRate, Rng& rng, std::uint64_t extraUnits) {
  const std::uint64_t units = node.structuralMass + extraUnits;
  node.ledgerStructureOut += node.structuralMass;
  node.structuralMass = 0;
  return releaseStructureAt(organism, node.worldX, node.worldY, node.worldZ, units, field,
                            entropyRate, rng);
}

std::uint64_t releaseAxonStructure(Organism& organism, NeuralAxon& axon, EnergonField& field,
                                   float entropyRate, Rng& rng) {
  const std::uint64_t units = axon.structuralMass;
  axon.structuralMass = 0;
  if (units == 0) {
    return 0;
  }
  float x = 0.0f;
  float y = 0.0f;
  float z = 0.0f;
  axonReleasePoint(organism, axon, x, y, z);
  return releaseStructureAt(organism, x, y, z, units, field, entropyRate, rng);
}

std::uint64_t organismStructuralMass(const Organism& organism) {
  std::uint64_t total = 0;
  for (const SkeletonNode& node : organism.nodes) {
    total += node.structuralMass;
  }
  for (const NeuralAxon& axon : organism.neuralAxons) {
    total += axon.structuralMass;
  }
  return total;
}

std::int64_t organismEnergy(const Organism& organism) {
  std::int64_t total = static_cast<std::int64_t>(organism.ledgerEntropy) +
                       static_cast<std::int64_t>(organism.ledgerReleasedToField) +
                       static_cast<std::int64_t>(organismStructuralMass(organism)) +
                       static_cast<std::int64_t>(organismSacStore(organism)) +
                       static_cast<std::int64_t>(organismEmissionUnits(organism));
  for (const SkeletonNode& node : organism.nodes) {
    total += static_cast<std::int64_t>(node.store.size());
  }
  return total;
}

std::int64_t organismLedgerDrift(const Organism& organism) {
  return organismEnergy(organism) - static_cast<std::int64_t>(organism.ledgerEndowment) -
         static_cast<std::int64_t>(organism.ledgerFromField);
}

namespace {

// D236: `units` arrive in `to`'s store along a wire of `length` (the ordinary landing: the hop
// loss is entropy, stochastic rounding on `rng`; bytes beyond its tank grow it, landInStore).
// `bytes` holds the arriving bytes' values when they were bytes (a store), else is empty (structure
// taken apart: neutral bytes). Booked as axon in. Returns the units that landed (after the loss).
std::uint32_t landRefund(Organism& organism, SkeletonNode& to, std::uint32_t units,
                         const std::vector<std::uint8_t>& bytes, float length, float entropyRate,
                         Rng& rng) {
  if (units == 0) {
    return 0;
  }
  const float eta = 1.0f - hopLossRate(length, entropyRate);
  const std::uint32_t delivered =
      std::min<std::uint32_t>(units, rng.roundStochastic(static_cast<float>(units) * eta));
  organism.ledgerEntropy += units - delivered;
  const std::uint32_t tankPrice = landInStore(to, cellCapacity(organism, to), delivered);
  for (std::uint32_t i = tankPrice; i < delivered; ++i) {
    const std::uint8_t byte = i < bytes.size() ? bytes[i] : kNeuronConfidenceNeutral;
    to.store.push_back(energonHopCoolByte(byte, eta));
  }
  to.ledgerAxonIn += delivered;
  to.conveyInBytesTotal += delivered;
  organism.retractRefundTotal += delivered;
  organism.lastRetractRefund += delivered;
  return delivered;
}

// The room left in a cell's store (its capacity less what it holds).
std::uint32_t storeRoom(const Organism& organism, const SkeletonNode& node) {
  const std::size_t cap = cellCapacity(organism, node);
  return static_cast<std::uint32_t>(cap > node.store.size() ? cap - node.store.size() : 0);
}

// D236: the bytes a retracting axon can move a tick, kAxonRetractSpeedup x its own bandwidth.
std::uint32_t retractBudget(const NeuralAxon& axon) {
  return static_cast<std::uint32_t>(
      std::floor(kAxonRetractSpeedup * static_cast<float>(axonFeedBandwidth(axon))));
}

// D236: an axon taken apart shortens to what its structure still pays for (growth backwards: the
// build price's inverse, axonLengthAtPrice), never lengthening, never below 0.
void shrinkToStructure(NeuralAxon& axon) {
  if (axon.boneRestLength < 0.0f) {
    return;
  }
  const float paidFor = std::max(
      0.0f, axonLengthAtPrice(axon, static_cast<double>(axon.structuralMass)));
  axon.boneRestLength = std::min(axon.boneRestLength, paidFor);
}

// D236: open an axon's far end where it is (its far cell, live or not, or a free tip it already
// had): it becomes a free stick on its source, open at an id no cell of the body has, as a loose
// axon is, so it can grow again and re-dock (D205-D207) if its maker pays for it.
void detachFarEnd(Organism& organism, NeuralAxon& axon) {
  if (axon.uncappedNodeId != 0 && axon.uncappedNodeId == axon.dstNodeId &&
      organism.findNode(axon.dstNodeId) == nullptr) {
    return;  // already a free stick
  }
  float x = axon.uncappedWorldX;
  float z = axon.uncappedWorldZ;
  if (const SkeletonNode* far = organism.findNode(axon.dstNodeId); far != nullptr) {
    x = far->worldX;
    z = far->worldZ;
  }
  if (axon.uncappedNodeId == 0) {
    axon.everJoined = true;  // D220: it was joined at both ends until now
  }
  const std::uint32_t openId = organism.freshNodeId();
  axon.dstNodeId = openId;
  axon.uncappedNodeId = openId;
  axon.uncappedNeuronTypeRaw = 0;
  axon.dstSocket = kNoSocket;
  axon.boneMuscle = false;
  axon.uncappedWorldX = x;
  axon.uncappedWorldZ = z;
}

}  // namespace

int pruneAxons(Organism& organism, EnergonField& field, float entropyRate, Rng& rng) {
  // D236 (Paul 2026-12-11; supersedes D95/D133's prune into the water): an axon whose rent went
  // unpaid past grace this tick (marked by payUpkeep) withers. Its far end detaches; this tick it
  // refunds to its maker (its source, the cell that grew it) up to kAxonRetractSpeedup x its own
  // bandwidth (axonFeedBandwidth): first what it holds in transit (nothing between phases: the
  // push moves bytes store to store, D11), then its structural mass; the bytes land in the maker's
  // store by the ordinary landing (the hop loss of its length is entropy; at most the maker's room).
  // Its rest length shrinks to what its remaining structure pays for; at 0 structure it is deleted.
  // Re-judged every tick: the tick its maker pays again it stops, keeping its length, and it may
  // grow again (D206, D207: it is marked growing toward its reach) and re-dock (D205).
  // Not affected (today's prune: its structure into the water, the axon deleted): a never-joined
  // growing cone; and an axon whose maker is dead or dying (no refund: the maker cannot take it).
  int removed = 0;
  std::vector<bool> erase(organism.neuralAxons.size(), false);
  bool changed = false;
  for (std::size_t k = 0; k < organism.neuralAxons.size(); ++k) {
    NeuralAxon& axon = organism.neuralAxons[k];
    axon.lastRetractedBytes = 0;
    if (axon.withdrawing || !axonMarkedForPruning(axon)) {
      continue;
    }
    axon.transitArrearsTicks = 0;
    SkeletonNode* maker = organism.findNode(axon.srcNodeId);
    const bool cone = !axon.everJoined && axon.growing;
    if (cone || maker == nullptr || !isCell(*maker)) {
      releaseAxonStructure(organism, axon, field, entropyRate, rng);
      erase[k] = true;
      ++removed;
      continue;
    }
    changed = true;
    detachFarEnd(organism, axon);
    const float length = axonBoneLength(axon);
    const std::uint32_t take = std::min({retractBudget(axon), axon.structuralMass,
                                         storeRoom(organism, *maker)});
    axon.structuralMass -= take;
    axon.lastRetractedBytes = take;
    Rng refundRng = rng.fork((1ULL << 58) | axon.id);
    landRefund(organism, *maker, take, {}, length, entropyRate, refundRng);
    if (axon.structuralMass == 0) {
      erase[k] = true;
      ++removed;
      continue;
    }
    // It keeps its reach (its gene) and is growing again toward it, should its maker pay.
    if (axon.boneReach < 0.0f) {
      axon.boneReach = axonBoneLength(axon);
    }
    axon.growing = true;
    shrinkToStructure(axon);
  }
  if (removed > 0) {
    std::size_t k = 0;
    organism.neuralAxons.erase(std::remove_if(organism.neuralAxons.begin(),
                                              organism.neuralAxons.end(),
                                              [&](const NeuralAxon&) { return erase[k++]; }),
                               organism.neuralAxons.end());
  }
  if (removed > 0 || changed) {
    organism.kinematicsSkeletonScratchValid_ = false;
    updateFreeBoneTips(organism);
  }
  return removed;
}

int withdrawPlacentas(Organism& organism, EnergonField& field, float entropyRate, Rng& rng) {
  int finished = 0;
  for (std::size_t w = organism.withdrawals.size(); w-- > 0;) {
    const PlacentaWithdrawal job = organism.withdrawals[w];
    SkeletonNode* hub = organism.findNode(job.hubNodeId);
    SkeletonNode* placenta = organism.findNode(job.placentaNodeId);
    // Placenta on the mother (2026-12-19): the placenta goes back through its join (up its cord
    // until then); the cord itself was folded into the placenta at release.
    NeuralAxon* join = organism.findNeuralAxonById(job.joinAxonId);
    // What is still held on the placenta's side: the placenta's store and structure, every axon on
    // it but the join (its axons to the bud, the cord among them, folded in at release; none is
    // expected).
    const auto onPlacenta = [&](const NeuralAxon& axon) {
      return axon.id != job.joinAxonId && placenta != nullptr &&
             (axon.srcNodeId == placenta->id || axon.dstNodeId == placenta->id);
    };
    bool done = false;
    if (hub == nullptr || !isCell(*hub)) {
      // The hub is dead or dying: nothing is refunded, everything goes into the water.
      if (placenta != nullptr) {
        const std::uint64_t rest = placenta->store.size();
        placenta->store.clear();
        placenta->ledgerReleased += rest;
        releaseUnitsToField(organism, *placenta, field, rest, rng);
        for (NeuralAxon& axon : organism.neuralAxons) {
          if (onPlacenta(axon)) {
            releaseAxonStructure(organism, axon, field, entropyRate, rng);
          }
        }
        releaseNodeStructure(organism, *placenta, field, entropyRate, rng);
      }
      if (join != nullptr) {
        releaseAxonStructure(organism, *join, field, entropyRate, rng);
      }
      done = true;
    } else {
      std::uint32_t budget = join != nullptr ? retractBudget(*join) : 0;
      const float length = join != nullptr ? axonBoneLength(*join) : 0.0f;
      Rng jobRng = rng.fork((1ULL << 57) | job.joinAxonId);
      std::uint32_t room = storeRoom(organism, *hub);
      if (placenta != nullptr) {
        // Its store first, byte for byte (the bytes ride back through the join).
        const std::uint32_t fromStore = std::min<std::uint32_t>(
            {budget, room, static_cast<std::uint32_t>(placenta->store.size())});
        std::vector<std::uint8_t> bytes;
        bytes.reserve(fromStore);
        for (std::uint32_t i = 0; i < fromStore; ++i) {
          bytes.push_back(placenta->store.back());
          placenta->store.pop_back();
        }
        placenta->ledgerAxonOut += fromStore;
        budget -= fromStore;
        room -= fromStore;
        const std::uint32_t landedStore =
            landRefund(organism, *hub, fromStore, bytes, length, entropyRate, jobRng);
        organism.withdrawRefundTotal += landedStore;
        // Then its structure (its own tissue, its tank and the joins folded into it).
        const std::uint32_t fromStructure =
            std::min<std::uint32_t>({budget, room, placenta->structuralMass});
        placenta->structuralMass -= fromStructure;
        placenta->ledgerStructureOut += fromStructure;
        budget -= fromStructure;
        room -= fromStructure;
        organism.withdrawRefundTotal +=
            landRefund(organism, *hub, fromStructure, {}, length, entropyRate, jobRng);
        const bool joinsLeft =
            std::any_of(organism.neuralAxons.begin(), organism.neuralAxons.end(), onPlacenta);
        if (placenta->store.empty() && placenta->structuralMass == 0 && !joinsLeft) {
          // Nothing is left of it: the join is a free stick on the hub, withdrawn on.
          const std::uint32_t placentaId = placenta->id;
          if (join != nullptr) {
            detachFarEnd(organism, *join);
          }
          organism.nodes.erase(std::remove_if(organism.nodes.begin(), organism.nodes.end(),
                                              [&](const SkeletonNode& node) {
                                                return node.id == placentaId;
                                              }),
                               organism.nodes.end());
          hub = organism.findNode(job.hubNodeId);
          join = organism.findNeuralAxonById(job.joinAxonId);
          placenta = nullptr;
          organism.kinematicStateStale_ = true;
        }
      }
      if (placenta == nullptr && join != nullptr && hub != nullptr) {
        // Then the join's own structure; it shortens with it.
        const std::uint32_t fromCord = std::min<std::uint32_t>({budget, room, join->structuralMass});
        join->structuralMass -= fromCord;
        join->lastRetractedBytes = fromCord;
        organism.withdrawRefundTotal +=
            landRefund(organism, *hub, fromCord, {}, length, entropyRate, jobRng);
        shrinkToStructure(*join);
        done = join->structuralMass == 0;
      } else if (placenta == nullptr && join == nullptr) {
        done = true;
      }
    }
    if (done) {
      const std::uint32_t placentaId = job.placentaNodeId;
      organism.neuralAxons.erase(
          std::remove_if(organism.neuralAxons.begin(), organism.neuralAxons.end(),
                         [&](const NeuralAxon& axon) {
                           return axon.id == job.joinAxonId || axon.srcNodeId == placentaId ||
                                  axon.dstNodeId == placentaId;
                         }),
          organism.neuralAxons.end());
      organism.nodes.erase(std::remove_if(organism.nodes.begin(), organism.nodes.end(),
                                          [&](const SkeletonNode& node) {
                                            return node.id == placentaId;
                                          }),
                           organism.nodes.end());
      organism.withdrawals.erase(organism.withdrawals.begin() + static_cast<std::ptrdiff_t>(w));
      organism.kinematicStateStale_ = true;
      ++finished;
    }
    organism.kinematicsSkeletonScratchValid_ = false;
  }
  if (!organism.withdrawals.empty() || finished > 0) {
    updateFreeBoneTips(organism);
  }
  return finished;
}

DisposalReport disposeDeadCells(Organism& organism, EnergonField& field, float entropyRate,
                                Rng& rng) {
  DisposalReport report;
  std::vector<std::uint32_t> dead;
  for (const SkeletonNode& node : organism.nodes) {
    // D236: a dying cell is still pushing, and a withdrawn placenta goes back through its join
    // (withdrawPlacentas): neither is removed here.
    if (!node.alive && node.deathStage != CellDeathStage::Dying &&
        node.deathStage != CellDeathStage::Withdrawn) {
      dead.push_back(node.id);
    }
  }
  if (dead.empty()) {
    return report;
  }
  const auto isDead = [&](std::uint32_t id) {
    return std::find(dead.begin(), dead.end(), id) != dead.end();
  };
  // D236: a cell that died its staged death takes its own axons into the water with it (its maker
  // is gone: nothing is refunded), whatever their far end. Only a cell set dead outside that path (a
  // graft's placeholder, a test) leaves its axons with a live far end as free sticks, as before.
  const auto diedStaged = [&](std::uint32_t id) {
    const SkeletonNode* node = organism.findNode(id);
    return node != nullptr && isDead(id) && node->deathStage == CellDeathStage::Dead;
  };
  // A removed cell's bud sacs decay with it (push v2).
  for (std::size_t i = organism.sacs.size(); i-- > 0;) {
    if (isDead(organism.sacs[i].cellId)) {
      releaseSac(organism, i, field, entropyRate, rng);
    }
  }
  // Each axon on a removed cell: with a live end left it becomes dangling, open at the removed
  // end, and keeps its bone as a free stick on its live cell (AxonBones.hpp); with no live end
  // left it is deleted, and its structural mass goes into the water with the shell of the first
  // removed cell it was on (one release per removed cell).
  std::vector<std::uint64_t> extra(dead.size(), 0);
  std::vector<bool> removeAxon(organism.neuralAxons.size(), false);
  for (std::size_t k = 0; k < organism.neuralAxons.size(); ++k) {
    NeuralAxon& axon = organism.neuralAxons[k];
    const bool srcDead = isDead(axon.srcNodeId);
    const bool dstDead = isDead(axon.dstNodeId);
    if (!srcDead && !dstDead) {
      continue;
    }
    const std::uint32_t liveEnd = diedStaged(axon.srcNodeId) ? 0 : axonLiveEndNodeId(organism, axon);
    if (liveEnd != 0) {
      if (axon.uncappedNodeId == 0) {
        // Opened at death by transitionAxonsOnNeuronDeath; this only guards a cell marked dead
        // directly (a test): it opens at the removed end.
        axon.uncappedNodeId = srcDead ? axon.srcNodeId : axon.dstNodeId;
        axon.everJoined = true;  // D220: capped until now, so joined; its end is left open
      }
      if (srcDead) {
        silenceAxonFromDeadCell(axon);  // D66: idempotent after a death through killCells
        // Its bone was written in the removed cell's frame (D98): kept as the same direction, in
        // the frame a bone with no source cell is read in (axonBoneLinkTurn: turn 0, right).
        if (const SkeletonNode* src = organism.findNode(axon.srcNodeId)) {
          axon.boneAngle =
              linkToLocalTurn(SocketFrame{}, localToLinkTurn(cellSocketFrame(*src), axon.boneAngle));
        }
      }
      axon.transitArrearsTicks = 0;
      ++report.axonsFreed;
      continue;
    }
    removeAxon[k] = true;
    const std::uint32_t at = srcDead ? axon.srcNodeId : axon.dstNodeId;
    const std::size_t index =
        static_cast<std::size_t>(std::find(dead.begin(), dead.end(), at) - dead.begin());
    extra[index] += axon.structuralMass;
    report.structureReleased += axon.structuralMass;
    axon.structuralMass = 0;
    ++report.axonsRemoved;
  }
  for (std::size_t i = 0; i < dead.size(); ++i) {
    SkeletonNode* node = organism.findNode(dead[i]);
    // What its store still holds goes to the field (D236: a dying cell's last push moved nothing;
    // a cell set dead otherwise, a graft's placeholder, holds none).
    if (!node->store.empty()) {
      const std::uint64_t rest = node->store.size();
      node->store.clear();
      node->ledgerReleased += rest;
      releaseUnitsToField(organism, *node, field, rest, rng);
    }
    report.structureReleased += node->structuralMass;
    releaseNodeStructure(organism, *node, field, entropyRate, rng, extra[i]);
    ++report.cellsRemoved;
  }
  std::size_t k = 0;
  organism.neuralAxons.erase(std::remove_if(organism.neuralAxons.begin(),
                                            organism.neuralAxons.end(),
                                            [&](const NeuralAxon&) { return removeAxon[k++]; }),
                             organism.neuralAxons.end());
  organism.nodes.erase(std::remove_if(organism.nodes.begin(), organism.nodes.end(),
                                      [&](const SkeletonNode& node) { return isDead(node.id); }),
                       organism.nodes.end());
  pruneStemRecords(organism);  // 2026-12-21: a disposed cell's stem records go with it
  for (BudState& bud : organism.buds) {
    for (std::uint32_t& id : bud.builtNodeIds) {
      if (id != 0 && isDead(id)) {
        id = 0;
      }
    }
  }
  organism.kinematicsSkeletonScratchValid_ = false;
  organism.kinematicStateStale_ = true;
  updateFreeBoneTips(organism);
  return report;
}

// --- The emission phase (D70, D73, D74, D101-D103, D107; 2026-11-29) --------------------------

namespace {

// A tape's bytes (D73) into the water as one blob (one energon model, Paul 2026-12-14: one blob a
// producer event), in tape order (byte 0 first), its rim at (x, z) and its centre one radius out
// along `yaw` (out of the cell). Every byte exists (1..255): a tape holds no zero. A vent's tape,
// an open axon's bleed at its tip, a sac's leak at its socket.
EnergonBlob tapeBlobAt(float x, float y, float z, float yaw, const std::vector<std::uint8_t>& tape) {
  const float radius = energonBallRadius(static_cast<int>(tape.size()), kWorldCellSize);
  EnergonBlob blob;
  blob.bytes = tape;
  blob.origin = EnergonOrigin::Fragment;
  blob.x = x + std::sin(yaw) * radius;
  blob.z = z + std::cos(yaw) * radius;
  blob.y = y;
  blob.grounded = true;
  blob.onWet = true;
  return blob;
}

void injectTapeAt(float x, float y, float z, float yaw, EnergonField& field,
                  const std::vector<std::uint8_t>& tape) {
  if (tape.empty()) {
    return;
  }
  field.injectBlob(tapeBlobAt(x, y, z, yaw, tape));
}

// The strand key of an emission (poop, Paul 2026-12-14): a vent tape's or a sac leak's cell and
// socket; an open axon's bleed by its axon (its point is the axon's tip).
struct StrandKey {
  std::uint8_t kind = 0;
  std::uint32_t node = 0;
  std::uint8_t socket = 0xFFu;
};

StrandKey strandKeyOf(const EmissionParcel& parcel) {
  StrandKey k;
  k.kind = static_cast<std::uint8_t>(parcel.kind);
  if (parcel.kind == EmissionKind::Bleed) {
    k.node = parcel.axonId;
    k.socket = 0xFFu;
  } else {
    k.node = parcel.nodeId;
    k.socket = parcel.socket;
  }
  return k;
}

bool strandIs(const EnergonBlob& blob, std::uint32_t organismId, const StrandKey& k) {
  return blob.strandOrganism == organismId && blob.strandKind == k.kind &&
         blob.strandNode == k.node && blob.strandSocket == k.socket;
}

// Poop construction (Paul 2026-12-14): the socket's bytes go onto its attached poop if it has one
// (appended at the end; the rim's offset from the socket point kept as the ball grows: the centre
// moves out along socket -> centre by the radius' growth), else into a new blob as every tape
// (rim at the socket point, centre one radius out along `yaw`), attached at that socket.
// `strands`: the indices in field.blobs() of the organism's attached poops (a new poop's added).
void emitIntoPoop(Organism& organism, const EmissionParcel& parcel,
                  const std::vector<std::uint8_t>& bytes, EnergonField& field,
                  std::vector<std::size_t>& strands, std::uint64_t tick) {
  if (bytes.empty()) {
    return;
  }
  const StrandKey key = strandKeyOf(parcel);
  const std::vector<EnergonBlob>& blobs = field.blobs();
  for (const std::size_t i : strands) {
    if (i >= blobs.size() || !strandIs(blobs[i], organism.id, key)) {
      continue;
    }
    const std::uint32_t id = blobs[i].id;
    const float rOld = blobs[i].radius;
    EnergonBlob* poop = field.appendBytes(id, i, bytes);
    if (poop == nullptr) {
      break;
    }
    float dx = poop->x - parcel.x;
    float dz = poop->z - parcel.z;
    float d = std::sqrt(dx * dx + dz * dz);
    if (!(d > 1.0e-6f)) {
      dx = std::sin(parcel.yaw);
      dz = std::cos(parcel.yaw);
      d = 0.0f;
    } else {
      dx /= d;
      dz /= d;
    }
    poop->strandX = parcel.x;  // display only
    poop->strandZ = parcel.z;
    const float out = d + (poop->radius - rOld);
    poop->x = parcel.x + dx * out;
    poop->z = parcel.z + dz * out;
    return;
  }
  EnergonBlob blob = tapeBlobAt(parcel.x, parcel.y, parcel.z, parcel.yaw, bytes);
  blob.strandOrganism = organism.id;
  blob.strandKind = key.kind;
  blob.strandNode = key.node;
  blob.strandSocket = key.socket;
  blob.strandSince = static_cast<std::uint32_t>(tick);
  blob.strandX = parcel.x;  // display only
  blob.strandZ = parcel.z;
  if (field.injectBlobReturnId(std::move(blob)) != 0) {
    strands.push_back(field.blobs().size() - 1);
    ++field.strandTelemetryMut().made;
  }
}

// `units` as the bytes every hot release packs (hot bytes, 255, and one partial byte, carrying
// unitsToFieldValue exactly, as releaseUnitsToFieldAt), as one blob from (x, z) along `yaw`
// (injectTapeAt). A sac's leak (D70, D118) and a broken bone's holdings (D124). Returns the
// bytes laid (a sac leak's recoil counts them, D239).
std::size_t releaseUnitsAsBlobAt(Organism& organism, float x, float y, float z, float yaw,
                                    EnergonField& field, std::uint64_t units, Rng& rng) {
  if (units == 0) {
    return 0;
  }
  const std::vector<std::uint8_t> bytes = hotBytesOfUnits(units, rng);
  injectTapeAt(x, y, z, yaw, field, bytes);
  organism.ledgerReleasedToField += units;
  return bytes.size();
}

// The recoil of an emission (D239, Paul 2026-12-11): the force that extruded `bytes` bytes into
// the water from (parcel.x, parcel.z) along parcel.yaw is taken by the emitting cell
// (parcel.nodeId), equal and opposite, queued for the next body step like a stroke's thrust
// (ventTapeRecoil). Only while the point the blob leaves from is wet (as the flagellum, D97 (3)),
// and not with the harness's locomotion off. No cost and no wake: the blob just placed is the
// reaction partner; the ledger is unchanged. Returns the force queued.
float queueEmissionRecoil(Organism& organism, const BarrenWorld& world,
                          const EmissionParcel& parcel, std::size_t bytes) {
  if (organism.disableNurseryLocomotion || !world.isWetWorld(parcel.x, parcel.z, kWorldCellSize)) {
    return 0.0f;
  }
  const float recoil = ventTapeRecoil(bytes);
  if (recoil > 0.0f) {
    organism.queuedImpulses.push_back(
        {parcel.nodeId, -std::sin(parcel.yaw) * recoil, -std::cos(parcel.yaw) * recoil});
  }
  return recoil;
}

}  // namespace

void tendStrands(Organism& organism, const BarrenWorld& world, EnergonField& field,
                 std::vector<std::size_t>& strands, float entropyRate, const Rng& base,
                 const ShoreBoundary* shore, float cellSize, float heightScale) {
  // The strand (poop, Paul 2026-12-14): flexible mucus, not bone. Bending and turning are free;
  // only stretch strains it: how far the poop's rim has been carried beyond the socket point
  // (by water this tick, by the body's own motion), over the poop's radius. Two passes over the
  // attached poops, each in blobs() order:
  //  A. (the pose as the body's step, the shove and the shore left it; nothing moves in this
  //     pass, so every strain is read from that one pose)
  //   1. its socket point now (a vent's or a sac's: the cell's socket on its surface; a bleed's:
  //      its axon's tip); the socket gone (cell, axon): the strand is released, nothing drawn;
  //   2. one draw u: the strand breaks if u < rate x strain + rate (D124's bone-break rule on
  //      stretch only, plus the floor of the rate: a still body drops a poop every 1 / rate ticks
  //      on average); u < rate is the floor's share, the rest the strain's.
  //  B. the tether, in the same tick (QA9 B1, M2; Paul 2026-12-14): each kept strand's excess d
  //     (from the socket point where the body is now: an earlier strand's pull this pass moves
  //     it) is closed now, split by drag as two overdamped (D159) bodies on a rope, each end moving
  //     in inverse proportion to its drag:
  //       Dp, the poop's: n x the per-byte drag (D239: kCellWaterDrag x kEnergonSegmentUnitFactor
  //         / kEnergonMaxBytesPerBlob), x kCellLandDragFactor if the poop is dry (D161);
  //       Db, the body's: kCellWaterDrag a cell, x kCellLandDragFactor a dry cell (D159, D161, as
  //         the body step weighs them: every node, wet or dry by the world's own test);
  //     the body moves rigidly d x Dp / (Dp + Db) toward the poop now (a translation of the whole
  //     body, as a shove: stopped at the shore by clipRigidMoveAtShore's rule, moveRigidAtShore),
  //     then the poop closes what is left, d x Db / (Dp + Db) (all of the rest where the shore held
  //     the body: the shore takes that part of the pull, as it takes any body's push). Equal and
  //     opposite: the body's move x Db = the poop's move x Dp = the strand's force. Wet or dry
  //     socket alike (a strand needs no water, unlike a flagellum's recoil). With the harness's
  //     locomotion off (disableNurseryLocomotion: the body takes no force), neither end moves: the
  //     strand stays stretched and its strain is drawn next tick.
  organism.lastStrandPull = 0.0f;
  const std::uint64_t tick = world.tickCount();
  const float byteDrag =
      kCellWaterDrag * kEnergonSegmentUnitFactor / static_cast<float>(kEnergonMaxBytesPerBlob);
  EnergonStrandTelemetry& tel = field.strandTelemetryMut();
  // The socket point of an attached poop on the body's pose now; false: the socket is gone.
  const auto socketOf = [&organism](const EnergonBlob& poop, float& sx, float& sz) {
    if (poop.strandKind == static_cast<std::uint8_t>(EmissionKind::Bleed)) {
      const NeuralAxon* axon = nullptr;
      for (const NeuralAxon& a : organism.neuralAxons) {
        if (a.id == poop.strandNode) {
          axon = &a;
          break;
        }
      }
      const SkeletonNode* sender = axon != nullptr ? organism.findNode(axon->srcNodeId) : nullptr;
      if (sender == nullptr) {
        return false;
      }
      // The tip as the push finds it (an open end still at its dead cell, else the free bone's).
      sx = axon->uncappedWorldX;
      sz = axon->uncappedWorldZ;
      if (const SkeletonNode* end = organism.findNode(axon->dstNodeId); end != nullptr) {
        sx = end->worldX;
        sz = end->worldZ;
      } else {
        freeBoneTipPose(organism, *axon, sx, sz);
      }
      return true;
    }
    const SkeletonNode* cell = organism.findNode(poop.strandNode);
    if (cell == nullptr) {
      return false;
    }
    socketPoint(*cell, socketWorldYaw(organism, *cell, poop.strandSocket), sx, sz);
    return true;
  };
  // Pass A: strain and the shear draw.
  std::size_t keep = 0;
  for (std::size_t s = 0; s < strands.size(); ++s) {
    const std::size_t i = strands[s];
    if (i >= field.blobs().size()) {
      continue;
    }
    EnergonBlob* poop = field.blobById(field.blobs()[i].id, i);
    if (poop == nullptr || poop->strandOrganism != organism.id || poop->empty()) {
      continue;
    }
    float sx = 0.0f;
    float sz = 0.0f;
    if (!socketOf(*poop, sx, sz)) {
      field.releaseStrand(*poop, EnergonField::StrandEnd::AnchorLost, tick);
      continue;
    }
    poop->strandX = sx;  // display only
    poop->strandZ = sz;
    const float dx = poop->x - sx;
    const float dz = poop->z - sz;
    const float dist = std::sqrt(dx * dx + dz * dz);
    const float excess = std::max(0.0f, dist - poop->radius);
    const float strain = poop->radius > 0.0f ? excess / poop->radius : 0.0f;
    Rng stream = base.fork(engine::core::random::derive(
        poop->strandKind,
        engine::core::random::derive(poop->strandNode, poop->strandSocket)));
    const float u = stream.unit();
    ++tel.draws;
    tel.strainSum += static_cast<double>(strain);
    if (u < entropyRate * strain + entropyRate) {
      field.releaseStrand(*poop,
                          u < entropyRate ? EnergonField::StrandEnd::ShearFloor
                                          : EnergonField::StrandEnd::ShearStrain,
                          tick);
      continue;
    }
    strands[keep++] = i;
  }
  strands.resize(keep);
  if (organism.disableNurseryLocomotion) {
    return;
  }
  // Pass B: the tether, split by drag, in the same tick.
  for (const std::size_t i : strands) {
    EnergonBlob* found = field.blobById(field.blobs()[i].id, i);  // kept by pass A: present
    if (found == nullptr) {
      continue;
    }
    EnergonBlob& poop = *found;
    float sx = 0.0f;
    float sz = 0.0f;
    if (!socketOf(poop, sx, sz)) {
      continue;  // cannot happen: a rigid move removes no cell or axon
    }
    float dx = poop.x - sx;
    float dz = poop.z - sz;
    float dist = std::sqrt(dx * dx + dz * dz);
    const float excess = std::max(0.0f, dist - poop.radius);
    if (!(excess > 0.0f) || !(dist > 0.0f)) {
      continue;
    }
    dx /= dist;
    dz /= dist;
    const bool dry = poop.grounded && !poop.onWet;
    const float poopDrag =
        static_cast<float>(poop.size()) * byteDrag * (dry ? kCellLandDragFactor : 1.0f);
    float bodyDrag = 0.0f;
    for (const SkeletonNode& node : organism.nodes) {
      bodyDrag += world.isWetWorld(node.worldX, node.worldZ, cellSize)
                      ? kCellWaterDrag
                      : kCellWaterDrag * kCellLandDragFactor;
    }
    const float bodyShare = excess * poopDrag / (poopDrag + bodyDrag);
    const engine::core::collision::Vec2 moved = moveRigidAtShore(
        organism, shore, {dx * bodyShare, dz * bodyShare}, world, cellSize, heightScale);
    // The poop closes what is left, from the socket point where the body now is.
    if (moved.x != 0.0f || moved.z != 0.0f) {
      socketOf(poop, sx, sz);
      poop.strandX = sx;  // display only
      poop.strandZ = sz;
      dx = poop.x - sx;
      dz = poop.z - sz;
      dist = std::sqrt(dx * dx + dz * dz);
      if (!(dist > 0.0f)) {
        continue;
      }
      dx /= dist;
      dz /= dist;
    }
    const float rest = std::max(0.0f, dist - poop.radius);
    poop.x -= dx * rest;
    poop.z -= dz * rest;
    const float force = rest * poopDrag;  // the strand's pull (the poop's move x its drag)
    organism.lastStrandPull += force;
    tel.tetherForceSum += static_cast<double>(force);
  }
}

float ventTapeRecoil(std::size_t tapeBytes) {
  // D239. Overdamped (D159): a thing of drag k moved a distance d in one tick takes a force d x k
  // (velocity = force / drag), in the units of a stroke's impulse (the body step moves a body of
  // n wet cells by force / (n x kCellWaterDrag)). Per byte emitted: each byte is extruded one byte
  // pitch (kWorldCellSize x kEnergonSegmentUnitFactor) against the drag of its matter,
  // kCellWaterDrag x kEnergonSegmentUnitFactor / kEnergonMaxBytesPerBlob (a cell's drag over a
  // pitch-long run of kEnergonMaxBytesPerBlob bytes, the D239 derivation). Linear in the bytes.
  const float pitch = kWorldCellSize * kEnergonSegmentUnitFactor;
  const float byteDrag =
      kCellWaterDrag * kEnergonSegmentUnitFactor / static_cast<float>(kEnergonMaxBytesPerBlob);
  return pitch * byteDrag * static_cast<float>(tapeBytes);
}

void releaseEmissions(Organism& organism, const BarrenWorld& world, EnergonField& field,
                      Rng& rng, std::vector<std::size_t>* strandsIn) {
  organism.lastFlagellumUnits = 0;
  organism.lastThrustImpulse = 0.0f;
  organism.lastVentRecoil = 0.0f;
  organism.lastBleedRecoil = 0.0f;
  organism.lastSacLeakRecoil = 0.0f;
  organism.lastVentedUnits = 0;
  organism.lastBledUnits = 0;
  organism.lastWakeParcelBlobs = 0;
  organism.lastStrokePaid = false;
  organism.lastStrokeBytesPaid = 0;
  organism.lastIntendedThrust = 0.0f;
  organism.lastMechanicalThrust = 0.0f;
  organism.lastTranslationEntropyLoss = 0.0f;
  if (organism.emissions.empty()) {
    return;
  }
  const std::vector<EmissionParcel> parcels = std::move(organism.emissions);
  organism.emissions.clear();
  const float radius = cellColliderRadius(kWorldCellSize);
  // The organism's attached poops (indices in field.blobs()); found here if the caller has not.
  std::vector<std::size_t> ownStrands;
  if (strandsIn == nullptr) {
    for (std::size_t i = 0; i < field.blobs().size(); ++i) {
      if (field.blobs()[i].strandOrganism == organism.id && !field.blobs()[i].empty()) {
        ownStrands.push_back(i);
      }
    }
  }
  std::vector<std::size_t>& strands = strandsIn != nullptr ? *strandsIn : ownStrands;
  const std::uint64_t tick = world.tickCount();
  for (const EmissionParcel& parcel : parcels) {
    switch (parcel.kind) {
      case EmissionKind::SacLeak: {
        // The bytes every hot release packs (hot bytes, 255, and one partial byte, carrying the
        // units' value, unitsToFieldValue), as one blob from the socket outward.
        // Its recoil (D239, Paul 2026-12-11: sac leaks too) on the sac's cell, away from the
        // socket the leak leaves at.
        // Poop (Paul 2026-12-14): onto the socket's attached poop, or a new one.
        const std::vector<std::uint8_t> leak = hotBytesOfUnits(parcel.units, rng);
        emitIntoPoop(organism, parcel, leak, field, strands, tick);
        organism.ledgerReleasedToField += parcel.units;
        organism.lastSacLeakRecoil += queueEmissionRecoil(organism, world, parcel, leak.size());
        break;
      }
      case EmissionKind::Tape:
      case EmissionKind::Bleed: {
        // The tape carries the units' value exactly (layTape).
        // A vent's tape and an open axon's bleed go onto the socket's attached poop, or a new one
        // (poop, Paul 2026-12-14).
        emitIntoPoop(organism, parcel, parcel.tape, field, strands, tick);
        organism.ledgerReleasedToField += parcel.units;
        (parcel.kind == EmissionKind::Tape ? organism.lastVentedUnits : organism.lastBledUnits) +=
            parcel.units;
        // Their recoil (D239, Paul 2026-12-11: Newton for vents, then for bleeds). A vent's on its
        // cell, away from the socket; an open axon's on its sender (the axon's live end), away
        // from the tip along the axon (parcel.yaw points from the sender to the tip, and the
        // blob lies outward from the tip along it).
        const float recoil = queueEmissionRecoil(organism, world, parcel, parcel.tape.size());
        (parcel.kind == EmissionKind::Tape ? organism.lastVentRecoil : organism.lastBleedRecoil) +=
            recoil;
        break;
      }
      case EmissionKind::Flagellum: {
        // The stroke (D74): its units were spent as work (entropy, at the push). While its socket
        // is wet (D97 (3): thrust only from a wet socket; the socket's own point, where the stroke
        // meets the water), kFlagellumThrustEfficiency of them is thrust away from the socket,
        // queued for the next body step. Equal and opposite (D103): the
        // water takes the same impulse in a wake parcel, one cell of water just behind the socket,
        // which under neutral buoyancy weighs one cell, so a body of n cells that moves d sends
        // the parcel n d backwards, and the free energon within one cell radius behind the socket
        // goes with it. Dry, or with the harness's locomotion off: no thrust, no parcel.
        organism.lastFlagellumUnits += parcel.work;
        organism.lastStrokeBytesPaid += static_cast<std::uint32_t>(parcel.work);
        const float dirX = std::sin(parcel.yaw);
        const float dirZ = std::cos(parcel.yaw);
        const bool wet = world.isWetWorld(parcel.x, parcel.z, kWorldCellSize);
        if (!wet || organism.disableNurseryLocomotion || parcel.work == 0) {
          break;
        }
        const float gross = static_cast<float>(parcel.work) * kActuatorThrustPerStrokeByte;
        const float impulse = gross * kFlagellumThrustEfficiency;
        organism.queuedImpulses.push_back({parcel.nodeId, -dirX * impulse, -dirZ * impulse});
        // Overdamped (D159): the parcel, one cell of water, takes the equal and opposite force
        // through one cell's drag, F / kCellWaterDrag: for a body of n cells that moves
        // d = F / (n x drag), n d, as D103 states it.
        const float parcelMove = impulse / kCellWaterDrag;
        organism.lastWakeParcelBlobs +=
            field.carryFreeEnergonBehind(parcel.x, parcel.z, dirX, dirZ, radius, parcelMove);
        organism.lastThrustImpulse += impulse;
        organism.lastStrokePaid = true;
        organism.lastIntendedThrust += gross;
        organism.lastMechanicalThrust += gross * kFlagellumThrustEfficiency;
        organism.lastTranslationEntropyLoss +=
            static_cast<float>(parcel.work) * (1.0f - kFlagellumThrustEfficiency);
        break;
      }
    }
  }
}

// --- Shearing (D124, 2026-11-29; on the bundle, D204, 2026-12-06; yield, D234, 2026-12-10) -----

namespace {

// The strain of one bundle (the pair edge `link` of the body's bone graph): the distance between
// its two cells against the mean rest length of its seated bones (the edge's rest length, the same
// mean that shapes the body, D56), tension only.
float bundleStrain(const Organism& organism, const SkeletonLink& link) {
  const float rest = link.restLength;
  if (!(rest > 0.0f)) {
    return 0.0f;
  }
  const SkeletonNode* a = organism.findNode(link.parentNodeId);
  const SkeletonNode* b = organism.findNode(link.childNodeId);
  if (a == nullptr || b == nullptr || a == b) {
    return 0.0f;
  }
  const float length = std::hypot(b->worldX - a->worldX, b->worldZ - a->worldZ);
  return std::max(0.0f, length - rest) / rest;
}

bool onLink(const NeuralAxon& axon, const SkeletonLink& link) {
  return (axon.srcNodeId == link.parentNodeId && axon.dstNodeId == link.childNodeId) ||
         (axon.srcNodeId == link.childNodeId && axon.dstNodeId == link.parentNodeId);
}

}  // namespace

float axonBoneStrain(const Organism& organism, const NeuralAxon& axon) {
  if (axon.boneRestLength < 0.0f) {
    return 0.0f;  // not seated: no bone yet (not a fibre of its bundle's mean)
  }
  // A free stick has no cell at its tip, so it is on no pair: its length is its rest by
  // construction (AxonBones.hpp).
  for (const SkeletonLink& link : organism.bonePairs()) {
    if (onLink(axon, link)) {
      return bundleStrain(organism, link);
    }
  }
  return 0.0f;
}

std::uint64_t releaseBrokenAxon(Organism& organism, NeuralAxon& axon, EnergonField& field,
                                Rng& rng) {
  // Its content: none (see StemPhysics.hpp). Its structure: all of it into the water (D124:
  // everything it holds and its structure go into the water as energon), as one blob where the
  // bone was.
  const std::uint64_t units = axon.structuralMass;
  axon.structuralMass = 0;
  axon.upkeepDebtBytes = 0;
  if (units == 0) {
    return 0;
  }
  const SkeletonNode* src = organism.findNode(axon.srcNodeId);
  const SkeletonNode* dst = organism.findNode(axon.dstNodeId);
  float x = 0.0f;
  float y = 0.0f;
  float z = 0.0f;
  float yaw = 0.0f;
  if (src != nullptr && dst != nullptr) {
    yaw = std::atan2(dst->worldX - src->worldX, dst->worldZ - src->worldZ);
    socketPoint(*src, yaw, x, z);
    y = src->worldY;
  } else {
    axonReleasePoint(organism, axon, x, y, z);
  }
  releaseUnitsAsBlobAt(organism, x, y, z, yaw, field, units, rng);
  return units;
}

ShearReport shearBones(Organism& organism, EnergonField& field, float entropyRate,
                       const Rng& base) {
  ShearReport report;
  const std::size_t count = organism.neuralAxons.size();
  if (count == 0) {
    return report;
  }
  // Every strain from the same pose, then one draw per bundle past its yield on the bundle's own
  // stream, keyed by its pair of cells (no draw depends on list order, D105): chance
  // entropyRate x (strain - kBoneYieldStrain) / its seated fibres (D234: it flexes up to its yield,
  // and its fibres share the load). A break takes one fibre of the bundle (its seated axons, by
  // id), chosen uniformly on the same stream (D204).
  std::vector<bool> broken(count, false);
  std::vector<std::pair<std::size_t, Rng>> breaks;  // the broken fibre and its bundle's stream
  const std::vector<SkeletonLink> pairs = organism.bonePairs();
  std::vector<std::size_t> fibres;
  for (const SkeletonLink& link : pairs) {
    const float excess = bundleStrain(organism, link) - kBoneYieldStrain;
    if (!(excess > 0.0f)) {
      continue;  // within its yield: it flexes, no draw
    }
    fibres.clear();
    for (std::size_t k = 0; k < count; ++k) {
      const NeuralAxon& axon = organism.neuralAxons[k];
      if (axon.boneRestLength >= 0.0f && onLink(axon, link)) {
        fibres.push_back(k);
      }
    }
    if (fibres.empty()) {
      continue;  // no seated bone on the pair: nothing to break
    }
    const std::uint32_t lo = std::min(link.parentNodeId, link.childNodeId);
    const std::uint32_t hi = std::max(link.parentNodeId, link.childNodeId);
    Rng stream = base.fork(engine::core::random::derive(lo, hi));
    if (!stream.chance(entropyRate * excess / static_cast<float>(fibres.size()))) {
      continue;
    }
    std::sort(fibres.begin(), fibres.end(), [&](std::size_t a, std::size_t b) {
      return organism.neuralAxons[a].id < organism.neuralAxons[b].id;
    });
    const std::size_t pick =
        fibres[static_cast<std::size_t>(stream.range(0, static_cast<int>(fibres.size()) - 1))];
    broken[pick] = true;
    breaks.emplace_back(pick, stream);
  }
  if (breaks.empty()) {
    return report;
  }
  // Release in axon-id order (the field's injection order is then the body's own, D105).
  std::sort(breaks.begin(), breaks.end(), [&](const auto& a, const auto& b) {
    return organism.neuralAxons[a.first].id < organism.neuralAxons[b.first].id;
  });
  for (auto& [k, stream] : breaks) {
    report.structureReleased += releaseBrokenAxon(organism, organism.neuralAxons[k], field, stream);
    ++report.bonesBroken;
  }
  std::size_t k = 0;
  organism.neuralAxons.erase(std::remove_if(organism.neuralAxons.begin(),
                                            organism.neuralAxons.end(),
                                            [&](const NeuralAxon&) { return broken[k++]; }),
                             organism.neuralAxons.end());
  // The bone graph changed: the next body step takes its joint state from where the cells are.
  organism.kinematicsSkeletonScratchValid_ = false;
  organism.kinematicStateStale_ = true;
  return report;
}

std::uint64_t unitsToFieldValue(std::uint64_t units, Rng& rng) {
  // The one units-to-value rule of every release (vent, bleed, leak, death, prune, shear; the
  // inverse of ingestion's, which rounds the same way): units x kStorageUnitFieldValue, a whole
  // number of field value by stochastic rounding. Every unit is booked released; nothing is entropy
  // at the bridge, and the value is exact in the mean.
  if (units == 0) {
    return 0;
  }
  return rng.roundStochastic(
      static_cast<float>(static_cast<double>(units) * kStorageUnitFieldValue));
}

}  // namespace evolab::stem
