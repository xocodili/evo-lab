#include "sim/Capacities.hpp"

#include "engine/core/kinematics/Math.hpp"
#include "engine/core/kinematics/WorldPoseSync.hpp"
#include "sim/BarrenWorld.hpp"
#include "sim/CampLocomotionBody.hpp"
#include "sim/CampTopology.hpp"
#include "sim/CellConstants.hpp"
#include "sim/Chaos.hpp"
#include "sim/Energon.hpp"
#include "sim/EnergonReceptor.hpp"
#include "sim/EnergonString.hpp"
#include "sim/NeuronMusculature.hpp"
#include "sim/NeuronSignal.hpp"
#include "sim/Organism.hpp"
#include "sim/StemPhysics.hpp"
#include "sim/TideAdvection.hpp"

#include <algorithm>
#include <cmath>
#include <random>
#include <span>

namespace evolab::capacity {

namespace {

float clamp01f(float v) { return std::clamp(v, 0.0f, 1.0f); }

bool isLiveCell(const SkeletonNode& node) {
  return node.alive && node.neuron != NeuronType::None;
}

// --- Perceptor ------------------------------------------------------------------------------

// Dim light shortens the receptor's reach.
float diurnalRadiusScale(float sunIntensity) {
  const float sun = clamp01f(sunIntensity);
  return kPerceptDiurnalRadiusFloor + (1.0f - kPerceptDiurnalRadiusFloor) * sun;
}

void mirrorPerceptor(Organism& organism, const SkeletonNode& perceptor) {
  organism.lastPerceptConfidence = perceptor.lastEmittedByte;
  organism.lastPerceptDiurnalConfidence = perceptor.perceptDiurnalConfidence;
  organism.lastPerceptSunIntensity = perceptor.perceptSunIntensity;
  organism.lastPerceptIntensity = perceptor.perceptIntensity;
  organism.lastPerceptScanPaid = true;  // it senses every tick; the cost is its upkeep
  organism.lastPerceptBytesPaid = 0;    // nothing is spent here (see senseCostPerTick)
}

// The perceptor is a reshaped taste (D94): the energon intensity in its cone, at its own
// position, every tick (attenuated with distance, saturating at one chomp; dry-land energon
// included, it is a photoreceptor). The cone is fixed to the cell: its direction is a turn from
// the body's forward axis (the cell has no rotation of its own), so the body's own movement
// sweeps it. Its cost is upkeep (senseCostPerTick, charged in stem::payUpkeep), not paid here.
void sense(Organism& organism, SkeletonNode& perceptor, const EnergonField& energon,
           float cellSize, float sunIntensity) {
  perceptor.perceptDiurnalConfidence = diurnalLightConfidence(sunIntensity);
  perceptor.perceptSunIntensity = sunIntensity;
  const float range = senseConeRange(perceptor, cellSize) * diurnalRadiusScale(sunIntensity);
  const float direction = campLocomotionBodyYaw(organism) + perceptor.senseConeDirection;
  perceptor.perceptIntensity =
      energonReceptorIntensity(energon, perceptor.worldX, perceptor.worldZ, range, direction,
                               std::clamp(perceptor.senseConeHalfAngle, 0.0f, 3.14159265f));
  mirrorPerceptor(organism, perceptor);
}

// --- Stem: passive taste --------------------------------------------------------------------

// A cell with a specialised receptor reads that instead of tasting: the perceptor's sense (light
// plus energon in its cone) and the actuator's resistance supersede passive taste.
bool hasSpecialisedReceptor(const SkeletonNode& node) {
  return node.neuron == NeuronType::Perceptor || node.neuron == NeuronType::Actuator;
}

// Every other live cell (mouth, computer, undifferentiated stem cell) tastes the dissolved
// energon within its own heritable radius: omnidirectional, attenuated with distance, saturating
// at one chomp. Its cost is upkeep (tasteCostPerTick, charged in stem::payUpkeep), not paid
// here. Tasting never ingests.
void taste(Organism& organism, SkeletonNode& cell, const EnergonField& energon, float cellSize) {
  cell.tasteSalience = energonReceptorIntensity(energon, cell.worldX, cell.worldZ,
                                                tasteRadius(cell, cellSize), 0.0f, 3.14159265f,
                                                true);
  organism.lastTasteSalience = std::max(organism.lastTasteSalience, cell.tasteSalience);
}

// --- Mouth ----------------------------------------------------------------------------------

enum class ContactKind : std::uint8_t { None, Food, EmptyString };

struct Contact {
  ContactKind kind = ContactKind::None;
  std::uint32_t blobId = 0;
};

Contact findContact(const EnergonField& field, float wx, float wz, float radius) {
  Contact best;
  float bestDistSq = radius * radius;
  bool foundFood = false;
  field.forEachBlobNear(wx, wz, radius, [&](const EnergonBlob& blob) {
    if (!blob.grounded || !blob.onWet) {
      return;
    }
    float t = 0.0f;
    const float distSq = energonPointSegmentDistanceSq(wx, wz, blob, t);
    if (distSq > bestDistSq) {
      return;
    }
    if (blob.remaining > 0) {
      bestDistSq = distSq;
      best = {ContactKind::Food, blob.id};
      foundFood = true;
    } else if (!foundFood) {
      bestDistSq = distSq;
      best = {ContactKind::EmptyString, blob.id};
    }
  });
  return best;
}

void payOrOwe(Organism& organism, SkeletonNode& node, std::uint32_t units) {
  if (units > 0 && !stem::trySpendFromCell(organism, node, units)) {
    node.debtBytes += units;
  }
}

// The largest chomp whose bytes, after the chew tax, fit in the mouth's room at their highest
// possible yield. The span can shift near the string end, so each size is peeked on its own.
int bytesThatFit(const Organism& organism, const SkeletonNode& mouth, const EnergonField& field,
                 std::uint32_t blobId) {
  const std::size_t cap = storeCapacity(organism, mouth);
  const std::size_t room = cap > mouth.store.size() ? cap - mouth.store.size() : 0;
  std::uint8_t candidate[kEnergonMaxBytesPerBlob]{};
  for (int n = static_cast<int>(kChompFieldBytes); n > 0; --n) {
    const int count = field.peekBite(blobId, mouth.worldX, mouth.worldZ, n, candidate);
    if (count <= 0) {
      return 0;
    }
    if (count < n) {
      n = count + 1;  // the string is shorter than n: try its full length next
      continue;
    }
    std::size_t net = 0;
    for (int i = 0; i < count; ++i) {
      const std::uint32_t gross = stem::maxUnitsFromFieldByte(candidate[i]);
      net += gross > kBiteCost ? gross - kBiteCost : 0;
    }
    if (net <= room) {
      return count;
    }
  }
  return 0;
}

void bite(Organism& organism, SkeletonNode& mouth, EnergonField& field, float cellSize,
          Rng& rng) {
  const Contact contact =
      findContact(field, mouth.worldX, mouth.worldZ, cellSize * kMouthContactRadiusFactor);
  if (contact.kind == ContactKind::None) {
    return;
  }
  organism.lastMouthHadFoodContact = contact.kind == ContactKind::Food;
  field.setMouthAnchor(contact.blobId, organism.id, mouth.id, mouth.worldX, mouth.worldZ);

  organism.lastMouthBiteDrive = mouth.activation;
  if (!chaosBernoulli(mouth.activation, rng)) {
    organism.lastMouthFeedSuppressed = true;
    return;
  }
  if (contact.kind == ContactKind::EmptyString) {
    payOrOwe(organism, mouth, kEmptyStringMasticationCost);
    return;
  }
  // Size the bite by the actual value of the bytes it would take, so the store never overflows
  // (a fixed per-byte average spilled the excess of rich bytes as heat).
  const int fit = bytesThatFit(organism, mouth, field, contact.blobId);
  if (fit <= 0) {
    return;
  }
  const auto result = field.biteAt(contact.blobId, mouth.worldX, mouth.worldZ, fit);
  if (!result.tookByte || result.byteCount == 0) {
    return;
  }
  // Value is energy: each field byte yields units by its own value; mastication costs
  // kBiteCost per field byte (heat). A cold byte can cost more than it yields.
  std::uint32_t shortfall = 0;
  for (int i = 0; i < result.byteCount; ++i) {
    const std::uint32_t gross = stem::unitsFromFieldBytes(&result.bytes[i], 1, rng);
    organism.ledgerFromField += gross;  // world ledger (D55): what the bite took from the field
    if (gross >= kBiteCost) {
      organism.ledgerHeat += kBiteCost;
      stem::creditIngested(organism, mouth, result.bytes[i], gross - kBiteCost);
    } else {
      organism.ledgerHeat += gross;
      shortfall += kBiteCost - gross;
    }
  }
  payOrOwe(organism, mouth, shortfall);
  mouth.ateThisTick = true;
}

// --- Actuator -------------------------------------------------------------------------------

float resistanceReading(float actualDisplacement, float intendedDisplacement) {
  if (intendedDisplacement <= 1.0e-6f) {
    return 0.5f;
  }
  const float ratio = std::max(actualDisplacement, 0.0f) / intendedDisplacement;
  return ratio / (1.0f + ratio);
}

SkeletonNode* firstLiveActuator(Organism& organism) {
  for (SkeletonNode& node : organism.nodes) {
    if (node.alive && node.neuron == NeuronType::Actuator) {
      return &node;
    }
  }
  return nullptr;
}

void tumble(Organism& organism, Rng& rng) {
  if (!chaosBernoulli(organism.tumbleRateFactor * kActuatorTumbleRate, rng)) {
    return;
  }
  const float rightProb =
      0.5f + 0.5f * std::clamp(organism.tumbleChiralityBias, -kTumbleChiralityBiasMax,
                               kTumbleChiralityBiasMax);
  const float sign = chaosBernoulli(rightProb, rng) ? 1.0f : -1.0f;
  applyCampBodyTumble(organism, sign * organism.tumbleTurnFactor * kActuatorTumbleTurn);
  organism.lastTumbled = true;
}

void stroke(Organism& organism, SkeletonNode& actuator) {
  const std::uint32_t bytes = actuator.pendingStrokeBytes;
  if (bytes == 0 || !organism.lastInWater || !stem::trySpendFromCell(organism, actuator, bytes)) {
    return;
  }
  organism.lastStrokePaid = true;
  organism.lastStrokeBytesPaid = bytes;
  const float grossThrust = static_cast<float>(bytes) * kActuatorThrustPerStrokeByte;
  const float mechanicalThrust = grossThrust * kActuatorTranslationEta;
  organism.lastIntendedThrust = grossThrust;
  organism.lastMechanicalThrust = mechanicalThrust;
  organism.lastTranslationEntropyLoss = static_cast<float>(bytes) * (1.0f - kActuatorTranslationEta);
  const float yaw = campLocomotionBodyYaw(organism);
  if (organism.usesArticulatedLocomotion()) {
    queueCampStrokeImpulse(organism, actuator.id, mechanicalThrust, yaw,
                           clamp01f(actuator.activation));
  } else {
    engine::core::kinematics::translateNodesXZ(std::span(organism.nodes),
                                               std::sin(yaw) * mechanicalThrust,
                                               std::cos(yaw) * mechanicalThrust);
  }
}

void drift(Organism& organism, SkeletonNode& root, const BarrenWorld& world, float cellSize,
           float halfExtent) {
  organism.lastTideVelX = 0.0f;
  organism.lastTideVelZ = 0.0f;
  if (organism.disableTideAdvection || !organism.lastInWater) {
    return;
  }
  const AdvectionVelocity velocity =
      shoreAdvection(world, root.worldX, root.worldZ, cellSize, halfExtent);
  float targetX = root.worldX;
  float targetZ = root.worldZ;
  applyShoreAdvection(targetX, targetZ, velocity, halfExtent, cellSize * 0.25f);
  organism.lastTideVelX = targetX - root.worldX;
  organism.lastTideVelZ = targetZ - root.worldZ;
  if (!organism.usesArticulatedLocomotion()) {
    for (SkeletonNode& node : organism.nodes) {
      node.worldX += organism.lastTideVelX;
      node.worldZ += organism.lastTideVelZ;
    }
  }
}

}  // namespace

// --- Store ----------------------------------------------------------------------------------

std::size_t storeCapacity(const Organism& organism, const SkeletonNode& node) {
  switch (node.neuron) {
    case NeuronType::Computer:
      return std::max<std::size_t>(
          kStemCellBasalCostPerTick,
          static_cast<std::size_t>(std::lround(static_cast<float>(kComputerHubStoreMaxBytes) *
                                               organism.hubStoreCapFactor)));
    case NeuronType::None:
      // An undifferentiated stem cell's own capacity: the placenta's is a gene of the bud's
      // genome (D33); any other stem cell keeps the default kStemCellStorageMaxBytes.
      return std::max<std::size_t>(kStemCellBasalCostPerTick, node.stemStoreCapacity);
    case NeuronType::Mouth: {
      // Symmorphosis (Weibel, Taylor & Hoppeler 1991): intake is matched to what the mouth can
      // pass on. The mouth holds (and so can bite) as much as its live outbound axons can drain
      // in one tick, by their learned feed weight. Never smaller than an ordinary peripheral.
      const std::size_t peripheral = std::max<std::size_t>(
          kMouthConveyReserveBytes,
          static_cast<std::size_t>(std::lround(static_cast<float>(kNeuronStoreMaxBytes) *
                                               organism.peripheralStoreCapFactor)));
      return std::max(peripheral, stem::outboundDrainCapacity(organism, node));
    }
    default:
      return std::max<std::size_t>(
          kMouthConveyReserveBytes,
          static_cast<std::size_t>(std::lround(static_cast<float>(kNeuronStoreMaxBytes) *
                                               organism.peripheralStoreCapFactor)));
  }
}

// --- Receptors ------------------------------------------------------------------------------

bool stemTastes(const SkeletonNode& node) {
  return node.alive && !hasSpecialisedReceptor(node);
}

float tasteRadius(const SkeletonNode& node, float cellSize) {
  return cellSize * std::max(0.0f, node.tasteRadiusFactor);
}

float tasteCostPerTick(float tasteRadiusFactor) {
  return senseAreaCostPerTick(tasteRadiusFactor, 3.14159265f);
}

float senseAreaCostPerTick(float radiusFactor, float halfAngle) {
  constexpr float kPiRad = 3.14159265f;
  const float relative = std::max(0.0f, radiusFactor) / kStemTasteRadiusSeedFactor;
  const float sector = std::clamp(halfAngle, 0.0f, kPiRad) / kPiRad;
  return kTasteBaseCostPerTick * sector * std::pow(relative, kTasteCostRadiusExponent);
}

float senseConeRange(const SkeletonNode& node, float cellSize) {
  return cellSize * std::max(0.0f, node.senseConeRangeFactor);
}

float senseCostPerTick(const SkeletonNode& node) {
  if (stemTastes(node)) {
    return tasteCostPerTick(node.tasteRadiusFactor);
  }
  if (node.alive && node.neuron == NeuronType::Perceptor) {
    return senseAreaCostPerTick(node.senseConeRangeFactor, node.senseConeHalfAngle);
  }
  return 0.0f;  // the actuator's resistance reading is free (it reads its own stroke)
}

float senseDrive(const Organism& organism, const SkeletonNode& node) {
  switch (node.neuron) {
    case NeuronType::Perceptor: {
      // Light and energon intensity both raise the state; the balance is heritable.
      const float lightWeight = clamp01f(organism.perceptorLightWeight);
      const float lightUnit = confidenceToUnit(node.perceptDiurnalConfidence);
      return clamp01f(lightWeight * lightUnit + (1.0f - lightWeight) * node.perceptIntensity);
    }
    case NeuronType::Actuator:
      return clamp01f(node.actuatorResistance);
    default:
      // Every other cell's receptor is passive stem taste.
      return clamp01f(node.tasteSalience);
  }
}

void runReceptors(Organism& organism, const EnergonField& energon, float cellSize,
                  float sunIntensity, Rng& /*rng*/) {
  organism.lastTasteSalience = 0.0f;
  organism.lastPerceptScanPaid = false;
  organism.lastPerceptBytesPaid = 0;
  for (SkeletonNode& node : organism.nodes) {
    if (!node.alive) {
      continue;
    }
    if (stemTastes(node)) {
      taste(organism, node, energon, cellSize);  // M, C and undifferentiated cells (not P, A)
      continue;
    }
    node.tasteSalience = 0.0f;  // a specialised receptor supersedes taste: no stale reading
    if (node.neuron == NeuronType::Perceptor) {
      sense(organism, node, energon, cellSize, sunIntensity);
    }
  }
}

// --- Effectors ------------------------------------------------------------------------------

void runIngestion(Organism& organism, EnergonField& energon, float cellSize, Rng& rng) {
  organism.lastMouthBiteDrive = 0.0f;
  organism.lastMouthFeedSuppressed = false;
  organism.lastMouthHadFoodContact = false;
  for (SkeletonNode& node : organism.nodes) {
    if (isLiveCell(node) && node.neuron == NeuronType::Mouth) {
      bite(organism, node, energon, cellSize, rng);
    }
  }
}

void runLocomotion(Organism& organism, const BarrenWorld& world, float cellSize,
                   float heightScale, float halfExtent, Rng& rng) {
  // The root by its rule before anything moves it (a root cell that died this tick hands over
  // to the next by ensureKinematicRootNodeId; drift and the stroke's travel act on that cell).
  ensureKinematicRootNodeId(organism);
  SkeletonNode* root = organism.findNode(organism.rootNodeId);
  if (root == nullptr) {
    return;
  }
  organism.lastStrokePaid = false;
  organism.lastTumbled = false;
  organism.lastIntendedThrust = 0.0f;
  organism.lastMechanicalThrust = 0.0f;
  organism.lastTranslationEntropyLoss = 0.0f;
  organism.lastStrokeBytesPaid = 0;

  SkeletonNode* actuator = firstLiveActuator(organism);
  const SkeletonNode& probe = actuator != nullptr ? *actuator : *root;
  organism.lastInWater = world.isWetWorld(probe.worldX, probe.worldZ, cellSize);
  organism.lastTideDelta = world.waterLevelDelta();
  const float startX = root->worldX;
  const float startZ = root->worldZ;

  if (actuator != nullptr && !organism.disableNurseryLocomotion) {
    tumble(organism, rng);
    stroke(organism, *actuator);
  }
  drift(organism, *root, world, cellSize, halfExtent);

  organism.updateKinematics(world, cellSize, heightScale);
  organism.finalizeKinematicsBoundary(world, cellSize, heightScale, halfExtent);
  organism.landAdjacent = organismLandAdjacent(world, root->worldX, root->worldZ, cellSize);

  // Actuator receptor: how far the body went for the stroke it paid for (read next tick).
  const float dx = root->worldX - startX;
  const float dz = root->worldZ - startZ;
  organism.lastDisplacement = std::sqrt(dx * dx + dz * dz);
  if (actuator != nullptr && organism.lastStrokePaid) {
    actuator->actuatorResistance =
        resistanceReading(organism.lastDisplacement, organism.lastMechanicalThrust);
  }
}

}  // namespace evolab::capacity
