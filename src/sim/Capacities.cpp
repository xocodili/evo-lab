#include "sim/Capacities.hpp"
#include "sim/LocalFrames.hpp"
#include "sim/NonFiniteWatch.hpp"

#include "engine/core/kinematics/ForwardKinematics.hpp"
#include "engine/core/kinematics/Math.hpp"
#include "engine/core/kinematics/WorldPoseSync.hpp"
#include "sim/BarrenWorld.hpp"
#include "sim/CampLocomotionBody.hpp"
#include "sim/CampTopology.hpp"
#include "sim/CellConstants.hpp"
#include "sim/Chaos.hpp"
#include "sim/Energon.hpp"
#include "sim/Genome.hpp"
#include "sim/EnergonReceptor.hpp"
#include "sim/EnergonString.hpp"
#include "sim/NeuronSignal.hpp"
#include "sim/Organism.hpp"
#include "sim/ShoreBoundary.hpp"
#include "sim/StemPhysics.hpp"
#include "sim/StemPhysicsConstants.hpp"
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
// included, it is a photoreceptor). The cone is fixed to the cell: its direction is a turn in
// the cell's local frame (D98; the cell has no rotation of its own), so the body's own movement
// sweeps it. Its cost is upkeep (senseCostPerTick, charged in stem::payUpkeep), not paid here.
void sense(Organism& organism, SkeletonNode& perceptor, const EnergonField& energon,
           float cellSize, float sunIntensity) {
  perceptor.perceptDiurnalConfidence = diurnalLightConfidence(sunIntensity);
  perceptor.perceptSunIntensity = sunIntensity;
  const float range = senseConeRange(perceptor, cellSize) * diurnalRadiusScale(sunIntensity);
  const float direction = campLocomotionBodyYaw(organism) + senseConeLinkTurn(perceptor);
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
  for (int n = biteBytes(mouth); n > 0; --n) {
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
  // (a fixed per-byte average spilled the excess of rich bytes as entropy).
  const int fit = bytesThatFit(organism, mouth, field, contact.blobId);
  if (fit <= 0) {
    return;
  }
  const auto result = field.biteAt(contact.blobId, mouth.worldX, mouth.worldZ, fit);
  if (!result.tookByte || result.byteCount == 0) {
    return;
  }
  // Value is energy: each field byte yields units by its own value; mastication costs
  // kBiteCost per field byte (entropy). A cold byte can cost more than it yields.
  std::uint32_t shortfall = 0;
  for (int i = 0; i < result.byteCount; ++i) {
    const std::uint32_t gross = stem::unitsFromFieldBytes(&result.bytes[i], 1, rng);
    organism.ledgerFromField += gross;  // world ledger (D55): what the bite took from the field
    if (gross >= kBiteCost) {
      organism.ledgerEntropy += kBiteCost;
      stem::creditIngested(organism, mouth, result.bytes[i], gross - kBiteCost);
    } else {
      organism.ledgerEntropy += gross;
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

// The body's live actuator with the lowest cell id (a stable key, as findPrimaryMouthNode's;
// until 2026-11-28 the first in the cell list, so a body's own cell order chose it: D105).
SkeletonNode* firstLiveActuator(Organism& organism) {
  SkeletonNode* best = nullptr;
  for (SkeletonNode& node : organism.nodes) {
    if (node.alive && node.neuron == NeuronType::Actuator && (best == nullptr || node.id < best->id)) {
      best = &node;
    }
  }
  return best;
}

// The hand-built stroke and the tumble are retired (D74, D107, 2026-11-29): the actuator swims by
// its flagellum socket, which its templates drive (stem::push, stem::releaseEmissions), and the
// thrust the emission phase queues is applied in the body step. The tumble (a random turn of the
// body at the heritable tumbleRateFactor x a tumble rate (0.07) per tick, by up to a turn of 0.85
// (both constants deleted unused, 2026-11-30), paid by nothing and driven by no drive) was a
// hand-authored reflex; its
// genes stay in the genome, inert.

// The current acts on each wet cell (D97): a drag toward the flow where that cell is
// (shoreAdvection, as for energon), none on a dry cell. The body step takes each cell's own flow
// for its cells' drag and the mean over every cell (the resultant on the whole mass) for its
// floating base; the bones carry it to the rest of the body. The world's energy: free.
void drift(Organism& organism, const BarrenWorld& world, float cellSize, float halfExtent) {
  organism.lastTideVelX = 0.0f;
  organism.lastTideVelZ = 0.0f;
  organism.nodeTideVelX.clear();
  organism.nodeTideVelZ.clear();
  if (organism.disableTideAdvection || organism.nodes.empty()) {
    return;
  }
  const std::size_t count = organism.nodes.size();
  organism.nodeTideVelX.assign(count, 0.0f);
  organism.nodeTideVelZ.assign(count, 0.0f);
  float sumX = 0.0f;
  float sumZ = 0.0f;
  for (std::size_t i = 0; i < count; ++i) {
    const SkeletonNode& node = organism.nodes[i];
    if (!world.isWetWorld(node.worldX, node.worldZ, cellSize)) {
      continue;
    }
    const AdvectionVelocity velocity =
        shoreAdvection(world, node.worldX, node.worldZ, cellSize, halfExtent);
    float targetX = node.worldX;
    float targetZ = node.worldZ;
    applyShoreAdvection(targetX, targetZ, velocity, halfExtent, cellSize * 0.25f);
    organism.nodeTideVelX[i] = targetX - node.worldX;
    organism.nodeTideVelZ[i] = targetZ - node.worldZ;
    sumX += organism.nodeTideVelX[i];
    sumZ += organism.nodeTideVelZ[i];
  }
  organism.lastTideVelX = sumX / static_cast<float>(count);
  organism.lastTideVelZ = sumZ / static_cast<float>(count);
  if (!organism.usesArticulatedLocomotion()) {
    // No dynamics: the body is posed from its root and takes the resultant as a whole.
    for (SkeletonNode& node : organism.nodes) {
      node.worldX += organism.lastTideVelX;
      node.worldZ += organism.lastTideVelZ;
    }
    organism.nodeTideVelX.clear();
    organism.nodeTideVelZ.clear();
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

int biteBytes(const SkeletonNode& node) {
  return static_cast<int>(
      std::lround(std::clamp(node.biteBytesGene, kBiteBytesMin, kBiteBytesMax)));
}

namespace {

// The gape against its nominal (D112): biteBytes / kChompFieldBytes for a cell that bites (the
// mouth), 0 for every other cell (it carries the gene inert).
float gapeRatio(const SkeletonNode& node) {
  if (node.neuron != NeuronType::Mouth) {
    return 0.0f;
  }
  return static_cast<float>(biteBytes(node)) / static_cast<float>(kChompFieldBytes);
}

// D147: a gape is a bone of cartilage, the seed (32) one nominal bone, scaled by gape / 32, in
// cell-equivalents (SpecialtySize::gape; no entropy-priced part).
float gapeSize(const SkeletonNode& node) {
  return gapeRatio(node) * stem::frameVolumeShare(nominalBoneLength(kWorldCellSize));
}

}  // namespace

float biteRentPerTick(const SkeletonNode& node, float entropyRate) {
  // D147: a frame, by the structure rule (SpecialtySize::basal), at the world's rate (D138).
  return static_cast<float>(kStemCellBasalCostPerTick) * entropyRate * gapeSize(node);
}

float biteBuildCost(const SkeletonNode& node) {
  // D147: one nominal bone's build x gape / 32.
  return static_cast<float>(kParthenogenesisStepBasalCost) * gapeSize(node);
}

float senseCostPerTick(const SkeletonNode& node) {
  if (stemTastes(node)) {
    return tasteCostPerTick(node.tasteRadiusFactor);
  }
  if (node.alive && node.neuron == NeuronType::Perceptor) {
    return senseAreaCostPerTick(node.senseConeRangeFactor, node.senseConeHalfAngle);
  }
  // The actuator's resistance receptor is priced as a seed sense (D125) but charged in its basal
  // (specialtySize: resistance; specialtyRentPerTick), not here.
  return 0.0f;
}

SpecialtySize specialtySize(const SkeletonNode& node, std::size_t registerSlots,
                            float entropyRate) {
  SpecialtySize size;
  // The unit is the cell (D125): its basal a tick.
  const auto rentUnit = static_cast<float>(kStemCellBasalCostPerTick);
  size.sockets = static_cast<float>(node.socketTypes.size()) * entropyRate / rentUnit;
  // D147: a gape is a bone of cartilage, the seed (32) one nominal bone, scaled by gape / 32.
  size.gape = gapeSize(node);
  size.sense = senseCostPerTick(node) / kTasteBaseCostPerTick;
  if (node.neuron == NeuronType::Actuator) {
    // A seed sense: the taste disc at its seed radius.
    size.resistance = tasteCostPerTick(kStemTasteRadiusSeedFactor) / kTasteBaseCostPerTick;
  }
  const auto flagella = std::count(node.socketTypes.begin(), node.socketTypes.end(),
                                   SocketType::Flagellum);
  // D136 (Paul 2026-11-29): a flagellum is an axon-like machine, cheap to build and cheap to keep;
  // its real cost is the energy it burns while swimming (its thrust, paid by the flow that drives
  // it, stem::push / releaseEmissions). Each flagellum socket is the entropy dial's share of a
  // cell (S = kEntropyRate, like a socket or a register slot): build kEntropyRate x
  // kParthenogenesisStepBasalCost (198, D143), upkeep kEntropyRate x kStemCellBasalCostPerTick
  // (0.03, an axon's at nominal under D132). Was a bone at nominal (S = 1, D125: build 8, upkeep 1).
  size.flagella = static_cast<float>(flagella) * entropyRate;
  size.registers =
      static_cast<float>(registerSlots) * registerSlotUpkeepPerTick(entropyRate) / rentUnit;
  return size;
}

float specialtyBuildCost(const SkeletonNode& node, std::size_t registerSlots, float entropyRate) {
  return static_cast<float>(kParthenogenesisStepBasalCost) *
         specialtySize(node, registerSlots, entropyRate).total();
}

float specialtyRentPerTick(const SkeletonNode& node, float entropyRate) {
  return static_cast<float>(kStemCellBasalCostPerTick) *
         specialtySize(node, 0, entropyRate).basal(entropyRate);
}

std::size_t plannedRegisterSlots(const Genome& plan, std::uint32_t locusId,
                                 const SkeletonNode& node) {
  const std::size_t count = node.socketTypes.size();
  std::vector<bool> wired(count, false);
  for (const AxonGenes& a : plan.axons) {
    if (a.srcLocusId == locusId && a.dstLocusId != 0 && a.dstLocusId != locusId &&
        a.srcSocket < count) {
      wired[a.srcSocket] = true;
    }
  }
  // The placenta's one planned bond (D122, D128): its feed-axon gene leaves locus 0 at its feed
  // socket (0, the cord's, is no feed).
  const AxonGenes& feed = plan.fruiting.placenta.feedAxon;
  if (feed.srcLocusId == locusId && feed.srcSocket != 0 && feed.srcSocket < count) {
    wired[feed.srcSocket] = true;
  }
  const auto sockets = static_cast<std::size_t>(std::count(wired.begin(), wired.end(), true));
  return node.energyRegister.templates.size() * sockets;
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
                   float heightScale, float halfExtent, Rng& rng, const ShoreBoundary* shore,
                   NonFiniteWatch* watch) {
  // The root by its rule before anything moves it (a root cell that died this tick hands over
  // to the next by ensureKinematicRootNodeId; drift and the stroke's travel act on that cell).
  ensureKinematicRootNodeId(organism);
  SkeletonNode* root = organism.findNode(organism.rootNodeId);
  if (root == nullptr) {
    return;
  }
  organism.lastTumbled = false;

  // No body state from one probe cell (D97): lastInWater is the actuator's own cell (telemetry; a
  // flagellum's thrust is gated on its own cell, stem::releaseEmissions). Every cell feels the
  // current by its own wetness, and the shore stops the move cell by cell.
  SkeletonNode* actuator = firstLiveActuator(organism);
  const SkeletonNode& probe = actuator != nullptr ? *actuator : *root;
  organism.lastInWater = world.isWetWorld(probe.worldX, probe.worldZ, cellSize);
  organism.lastTideDelta = world.waterLevelDelta();
  const float startX = root->worldX;
  const float startZ = root->worldZ;
  NodeStartPose start;
  if (shore != nullptr) {
    start.capture(organism);
  }

  // The flagella's thrust queued by last tick's emission phase (D74): a body without the
  // articulated step takes it as a rigid move; the articulated step applies it as impulses.
  if (!organism.usesArticulatedLocomotion()) {
    for (const Organism::QueuedImpulse& impulse : organism.queuedImpulses) {
      engine::core::kinematics::translateNodesXZ(std::span(organism.nodes),
                                                 impulse.x * kBodyInvMass, impulse.z * kBodyInvMass);
    }
    organism.queuedImpulses.clear();
  }
  (void)rng;
  drift(organism, world, cellSize, halfExtent);
  // A bug detector (NonFiniteWatch.hpp): which of the body's own passes left a cell non-finite.
  const auto watchAfter = [&](const char* pass) {
    if (watch != nullptr) {
      watch->check(organism, world.tickCount(), pass);
    }
  };
  watchAfter("locomotion: thrust and drift");

  organism.updateKinematics(world, cellSize, heightScale);
  organism.queuedImpulses.clear();  // applied (or, with no skeleton to step, lost with the tick)
  watchAfter("locomotion: body step");
  organism.finalizeKinematicsBoundary(world, cellSize, heightScale, halfExtent);
  watchAfter("locomotion: map edge");
  if (shore != nullptr) {
    resolveShoreContacts(organism, *shore, start, world, cellSize, heightScale);
    watchAfter("locomotion: shore");
  }
  organism.landAdjacent = organismLandAdjacent(world, root->worldX, root->worldZ, cellSize);

  // Actuator receptor: how far the body went for the thrust its flagella paid for (queued by last
  // tick's emission phase; read next tick).
  const float dx = root->worldX - startX;
  const float dz = root->worldZ - startZ;
  organism.lastDisplacement = std::sqrt(dx * dx + dz * dz);
  if (actuator != nullptr && organism.lastStrokePaid) {
    actuator->actuatorResistance =
        resistanceReading(organism.lastDisplacement, organism.lastMechanicalThrust);
  }
}

}  // namespace evolab::capacity
