#include "sim/Capacities.hpp"
#include "sim/LocalFrames.hpp"
#include "sim/NonFiniteWatch.hpp"
#include "sim/OrganismParthenogenesis.hpp"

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
#include "sim/EnergonBlob.hpp"
#include "sim/NeuronSignal.hpp"
#include "sim/Organism.hpp"
#include "sim/ShoreBoundary.hpp"
#include "sim/AxonBones.hpp"
#include "sim/CollisionRules.hpp"
#include "sim/LocalFrames.hpp"
#include "sim/StemPhysics.hpp"
#include "sim/StemPhysicsConstants.hpp"
#include "sim/TideAdvection.hpp"

#include <algorithm>
#include <cmath>
#include <random>
#include <span>
#include <unordered_map>
#include <vector>

namespace evolab::capacity {

namespace {

float clamp01f(float v) { return std::clamp(v, 0.0f, 1.0f); }

bool isLiveCell(const SkeletonNode& node) {
  return node.alive && isBodyCellType(node.neuron);
}

// --- Perceptor ------------------------------------------------------------------------------

// Dim light shortens the receptor's reach.
float diurnalRadiusScale(float sunIntensity) {
  const float sun = clamp01f(sunIntensity);
  return kPerceptDiurnalRadiusFloor + (1.0f - kPerceptDiurnalRadiusFloor) * sun;
}

void mirrorPerceptor(Organism& organism, const SkeletonNode& perceptor) {
  organism.lastPerceptConfidence = perceptor.lastEmitted.onBits();  // D202: its senses on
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

// Every other live cell (mouth, computer, placenta) tastes the dissolved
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

enum class ContactKind : std::uint8_t { None, Food, EmptyBlob };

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
    const float distSq = energonRimDistanceSq(wx, wz, blob);
    if (distSq > bestDistSq) {
      return;
    }
    if (!blob.empty()) {
      bestDistSq = distSq;
      best = {ContactKind::Food, blob.id};
      foundFood = true;
    } else if (!foundFood) {
      bestDistSq = distSq;
      best = {ContactKind::EmptyBlob, blob.id};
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
// possible yield. A blob shorter than the bite gives what it has, so each size is peeked on its own.
int bytesThatFit(const Organism& organism, const SkeletonNode& mouth, const EnergonField& field,
                 std::uint32_t blobId) {
  const std::size_t cap = storeCapacity(organism, mouth);
  const std::size_t room = cap > mouth.store.size() ? cap - mouth.store.size() : 0;
  std::uint8_t candidate[kEnergonMaxBytesPerBlob]{};
  for (int n = biteBytes(mouth); n > 0; --n) {
    const int count = field.peekBite(blobId, n, candidate);
    if (count <= 0) {
      return 0;
    }
    if (count < n) {
      n = count + 1;  // the blob is shorter than n: try its full length next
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
  if (contact.kind == ContactKind::EmptyBlob) {
    payOrOwe(organism, mouth, kEmptyStringMasticationCost);
    return;
  }
  // Size the bite by the actual value of the bytes it would take, so the store never overflows
  // (a fixed per-byte average spilled the excess of rich bytes as entropy).
  const int fit = bytesThatFit(organism, mouth, field, contact.blobId);
  if (fit <= 0) {
    return;
  }
  const auto result = field.biteAt(contact.blobId, fit);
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
// (shoreAdvection, as for energon), none on a dry cell. The overdamped body step (D159) takes each
// cell's own flow for its drag: the body moves with the mean flow over all its cells and turns by
// the flow's torque about its centre. The world's energy: free.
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

std::size_t legacyStoreCeiling(NeuronType kind, float peripheralStoreCapFactor,
                               float hubStoreCapFactor) {
  if (kind == NeuronType::Computer) {
    return std::max<std::size_t>(
        kStemCellBasalCostPerTick,
        static_cast<std::size_t>(std::lround(static_cast<float>(kComputerHubStoreMaxBytes) *
                                             hubStoreCapFactor)));
  }
  return std::max<std::size_t>(
      kMouthConveyReserveBytes,
      static_cast<std::size_t>(std::lround(static_cast<float>(kNeuronStoreMaxBytes) *
                                           peripheralStoreCapFactor)));
}

bool hasOwnStoreCeiling(NeuronType kind) {
  // D194: the computer, actuator and perceptor; D195 (Paul 2026-12-05): the mouth too.
  return kind == NeuronType::Computer || kind == NeuronType::Actuator ||
         kind == NeuronType::Perceptor || kind == NeuronType::Mouth;
}

std::size_t legacyMouthCeiling(const Organism& organism, const SkeletonNode& mouth) {
  // The mouth's capacity before D195, symmorphosis (Weibel, Taylor & Hoppeler 1991): as much as
  // its live outbound axons drain in one tick by their learned feed weight, never smaller than an
  // ordinary peripheral (the legacy peripheral rule).
  const std::size_t peripheral = legacyStoreCeiling(
      NeuronType::Mouth, organism.peripheralStoreCapFactor, organism.hubStoreCapFactor);
  return std::max(peripheral, stem::outboundDrainCapacity(organism, mouth));
}

std::size_t storeCapacity(const Organism& organism, const SkeletonNode& node) {
  switch (node.neuron) {
    case NeuronType::Placenta:
    case NeuronType::None:
      // The placenta's tank is a gene of the bud's genome (D33); a blank cell keeps the default
      // kStemCellStorageMaxBytes.
      return std::max<std::size_t>(kStemCellBasalCostPerTick, node.placentaStoreCapacity);
    default:
      // D194, D195 (Paul 2026-12-05): every cell (the computer, actuator, perceptor and mouth)
      // holds up to its own store ceiling, a recipe gene carried as cell state (the gestation
      // value while a child is built, the adult value after the program's SET ceiling). A cell
      // with none (0: no recipe ceiling built it, a hand-built body) keeps its legacy rule: the
      // mouth symmorphosis (legacyMouthCeiling), the others the organism's cap factors.
      if (node.storeCeiling > 0) {
        return node.storeCeiling;
      }
      if (node.neuron == NeuronType::Mouth) {
        return legacyMouthCeiling(organism, node);
      }
      return legacyStoreCeiling(node.neuron, organism.peripheralStoreCapFactor,
                                organism.hubStoreCapFactor);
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
  if (!node.alive) {
    return 0.0f;
  }
  if (stemTastes(node)) {
    return tasteCostPerTick(node.tasteRadiusFactor);
  }
  if (node.neuron == NeuronType::Perceptor) {
    return senseAreaCostPerTick(node.senseConeRangeFactor, node.senseConeHalfAngle);
  }
  // The actuator's resistance receptor is priced as a seed sense (D125) but charged in its basal
  // (specialtySize: resistance; specialtyRentPerTick), not here. Touch (D162 (1)) is a cheap
  // specialty in every live cell's basal (specialtySize: touch), never charged as a sense.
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
  if (node.readHead) {
    // The placenta's read head (Paul 2026-12-24), at the same price as the resistance receptor.
    size.readHead = tasteCostPerTick(kStemTasteRadiusSeedFactor) / kTasteBaseCostPerTick;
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
  // D162 (4): the light meter, a cheap specialty (the entropy rate of a cell, as a flagellum).
  if (node.alive && hasLightMeter(node.neuron)) {
    size.light = entropyRate;
  }
  // D162 (1): touch, every live cell, at the same cheap-specialty price.
  if (node.alive) {
    size.touch = entropyRate;
  }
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
  const AxonGenes& feed = plan.fruiting.placenta.cord;
  if (feed.srcLocusId == locusId && feed.srcSocket != 0 && feed.srcSocket < count) {
    wired[feed.srcSocket] = true;
  }
  const auto sockets = static_cast<std::size_t>(std::count(wired.begin(), wired.end(), true));
  return node.energyRegister.templates.size() * sockets;
}

float senseDrive(const Organism& organism, const SkeletonNode& node) {
  switch (node.neuron) {
    case NeuronType::Perceptor:
      // The cone's food by worth (D127). Its light and its solid share are inputs of their own
      // (lightReading, coneSolidReading), each by its own weight in the state byte (D162).
      return clamp01f(node.perceptIntensity);
    case NeuronType::Actuator:
      return clamp01f(node.actuatorResistance);
    default:
      // Every other cell's receptor is passive stem taste.
      return clamp01f(node.tasteSalience);
  }
}

bool hasLightMeter(NeuronType type) { return type == NeuronType::Perceptor; }

float lightReading(const SkeletonNode& node) {
  if (!node.alive || !hasLightMeter(node.neuron)) {
    return 0.0f;
  }
  return confidenceToUnit(node.perceptDiurnalConfidence);
}

float coneSolidReading(const SkeletonNode& node) {
  if (!node.alive || node.neuron != NeuronType::Perceptor) {
    return 0.0f;
  }
  return clamp01f(node.coneSolidShare);
}

namespace {

namespace col = engine::core::collision;

// Every collider of the live bodies at their pose now, bucketed on a grid of the world cell
// size, for the contact senses (senseContacts). A cell's circle and each bone's capsule (a free
// tip's too), as the cross-body pass builds them.
struct ContactWorld {
  struct Shape {
    std::uint32_t body = 0;   // index into the population
    std::uint32_t nodeId = 0;  // a cell's id (0 for a bone)
    bool bone = false;
    col::Vec2 a;
    col::Vec2 b;
    float radius = 0.0f;
  };
  std::vector<Shape> shapes;
  std::unordered_map<std::int64_t, std::vector<std::uint32_t>> buckets;
  float bucketSize = 1.0f;

  static std::int64_t key(int ix, int iz) {
    return (static_cast<std::int64_t>(ix) << 32) ^ static_cast<std::uint32_t>(iz);
  }
  int cellOf(float v) const { return static_cast<int>(std::floor(v / bucketSize)); }

  void add(const Shape& shape) {
    const auto index = static_cast<std::uint32_t>(shapes.size());
    shapes.push_back(shape);
    const float r = shape.radius;
    const int x0 = cellOf(std::min(shape.a.x, shape.b.x) - r);
    const int x1 = cellOf(std::max(shape.a.x, shape.b.x) + r);
    const int z0 = cellOf(std::min(shape.a.z, shape.b.z) - r);
    const int z1 = cellOf(std::max(shape.a.z, shape.b.z) + r);
    for (int ix = x0; ix <= x1; ++ix) {
      for (int iz = z0; iz <= z1; ++iz) {
        buckets[key(ix, iz)].push_back(index);
      }
    }
  }

  // Every shape whose bucket a disc of `reach` around p touches, each once (in index order).
  template <typename F>
  void near(col::Vec2 p, float reach, std::vector<std::uint32_t>& seen, F&& f) const {
    seen.clear();
    for (int ix = cellOf(p.x - reach); ix <= cellOf(p.x + reach); ++ix) {
      for (int iz = cellOf(p.z - reach); iz <= cellOf(p.z + reach); ++iz) {
        const auto it = buckets.find(key(ix, iz));
        if (it != buckets.end()) {
          seen.insert(seen.end(), it->second.begin(), it->second.end());
        }
      }
    }
    std::sort(seen.begin(), seen.end());
    seen.erase(std::unique(seen.begin(), seen.end()), seen.end());
    for (const std::uint32_t i : seen) {
      f(shapes[i]);
    }
  }
};

float pointShapeDistance(col::Vec2 p, const ContactWorld::Shape& s) {
  const col::CoreSeparation sep = col::coreSeparation(
      col::ShapeKind::Circle, p, p, s.bone ? col::ShapeKind::Capsule : col::ShapeKind::Circle,
      s.a, s.b);
  return sep.distance;
}

}  // namespace

void senseContacts(std::vector<Organism>& population, const ShoreBoundary* shore, float cellSize,
                   float sunIntensity) {
  const float cellRadius = cellColliderRadius(cellSize);
  const bool land = shore != nullptr && shore->valid();
  ContactWorld world;
  world.bucketSize = cellSize;
  std::vector<BoneSegment> segments;
  for (std::size_t b = 0; b < population.size(); ++b) {
    const Organism& organism = population[b];
    if (!organism.alive) {
      continue;
    }
    const auto body = static_cast<std::uint32_t>(b);
    for (const SkeletonNode& node : organism.nodes) {
      const col::Vec2 p{node.worldX, node.worldZ};
      world.add({body, node.id, false, p, p, cellRadius});
    }
    collectBoneSegments(organism, segments);
    for (const BoneSegment& seg : segments) {
      world.add({body, 0, true, {seg.ax, seg.az}, {seg.bx, seg.bz}, kBoneColliderRadius});
    }
  }
  const float reach = cellRadius + std::max(cellRadius, kBoneColliderRadius) + kContactTouchTolerance;
  std::vector<std::uint32_t> seen;
  for (std::size_t b = 0; b < population.size(); ++b) {
    Organism& organism = population[b];
    if (!organism.alive) {
      continue;
    }
    const auto body = static_cast<std::uint32_t>(b);
    const std::vector<SkeletonLink>& bonded = organism.bonePairs();
    const auto isBonded = [&](std::uint32_t x, std::uint32_t y) {
      for (const SkeletonLink& link : bonded) {
        if ((link.parentNodeId == x && link.childNodeId == y) ||
            (link.parentNodeId == y && link.childNodeId == x)) {
          return true;
        }
      }
      return false;
    };
    for (SkeletonNode& node : organism.nodes) {
      node.touchReading = 0.0f;
      node.coneSolidShare = 0.0f;
      if (!node.alive) {
        continue;
      }
      const col::Vec2 p{node.worldX, node.worldZ};
      int contacts = 0;
      if (land && shore->field().distance(p) < cellRadius + kContactTouchTolerance) {
        ++contacts;
      }
      world.near(p, reach, seen, [&](const ContactWorld::Shape& s) {
        if (s.body == body && (s.bone || s.nodeId == node.id || isBonded(node.id, s.nodeId))) {
          return;  // its own bones, itself, a bonded neighbour
        }
        if (pointShapeDistance(p, s) < cellRadius + s.radius + kContactTouchTolerance) {
          ++contacts;
        }
      });
      // Touch is yes or no (Paul 2026-12-02): in hard contact with anything, or not; not how many.
      node.touchReading = contacts > 0 ? 1.0f : 0.0f;

      if (node.neuron != NeuronType::Perceptor) {
        continue;
      }
      // The cone's solid share: the cone it samples food over this tick (sense), on a polar grid.
      const float range = senseConeRange(node, cellSize) * diurnalRadiusScale(sunIntensity);
      const float halfAngle = std::clamp(node.senseConeHalfAngle, 0.0f, 3.14159265f);
      if (range <= 1.0e-6f || halfAngle <= 0.0f) {
        continue;
      }
      const float heading = campLocomotionBodyYaw(organism) + senseConeLinkTurn(node);
      const float step = kSubstepTravelRadii * cellRadius;
      const int rings = std::max(1, static_cast<int>(std::ceil(range / step)));
      const float dr = range / static_cast<float>(rings);
      float area = 0.0f;
      float solid = 0.0f;
      for (int i = 0; i < rings; ++i) {
        const float rho = (static_cast<float>(i) + 0.5f) * dr;
        const int arcs =
            std::max(1, static_cast<int>(std::ceil(2.0f * halfAngle * rho / step)));
        const float dTheta = 2.0f * halfAngle / static_cast<float>(arcs);
        const float w = rho * dTheta * dr;
        for (int j = 0; j < arcs; ++j) {
          const float theta = heading - halfAngle + (static_cast<float>(j) + 0.5f) * dTheta;
          const col::Vec2 q{p.x + rho * std::sin(theta), p.z + rho * std::cos(theta)};
          bool blocked = land && shore->field().distance(q) < 0.0f;
          if (!blocked) {
            world.near(q, std::max(cellRadius, kBoneColliderRadius), seen,
                       [&](const ContactWorld::Shape& s) {
                         if (!blocked && s.body != body &&
                             pointShapeDistance(q, s) < s.radius) {
                           blocked = true;
                         }
                       });
          }
          area += w;
          solid += blocked ? w : 0.0f;
        }
      }
      node.coneSolidShare = area > 0.0f ? clamp01f(solid / area) : 0.0f;
    }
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
      taste(organism, node, energon, cellSize);  // M, C and the placenta (not P, A)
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
      // A gestating child's mouth is anchored to its feed source, the placenta (Paul, 2026-12-17):
      // until birth it takes only what the placenta feeds it and never bites free food.
      if (!organism.buds.empty() && nodeInBud(organism, node.id)) {
        continue;
      }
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
  NodeStartPose start;  // the shore's sweep start, and the stuck sense's (the drag centre's move)
  start.capture(organism);

  // The flagella's thrust queued by last tick's emission phase (D74): a body without the
  // articulated step takes it as a rigid move; the articulated step applies it as impulses.
  if (!organism.usesArticulatedLocomotion()) {
    // Overdamped (D159): net force / total drag, every cell's.
    for (const Organism::QueuedImpulse& impulse : organism.queuedImpulses) {
      const float totalDrag = static_cast<float>(organism.nodes.size()) * kCellWaterDrag;
      engine::core::kinematics::translateNodesXZ(std::span(organism.nodes),
                                                 impulse.x / totalDrag, impulse.z / totalDrag);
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
  // The thrust's unobstructed displacement (D159): net force / total drag, every cell's.
  const std::size_t dragCells = organism.nodes.size();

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

  // Telemetry: the root's travel this tick.
  const float dx = root->worldX - startX;
  const float dz = root->worldZ - startZ;
  organism.lastDisplacement = std::sqrt(dx * dx + dz * dz);
  if (actuator != nullptr && organism.lastStrokePaid) {
    // Actuator receptor, the stuck sense (D163): how far the body went for the thrust its
    // flagella paid for (queued by last tick's emission phase; read next tick). Like with like:
    // the drag-weighted centre's actual travel against the centre's move the paid thrust gives
    // unobstructed (D159, net force / total drag), so an unobstructed swim reads 0.5 however the
    // body turns (the root's travel on a turning body is not the centre's). The weights are the
    // body step's own (its drag factors this tick); a body without that step moves rigidly, so
    // every cell's travel is the same and equal weights give it.
    const engine::core::kinematics::ArticulatedBodyState::ExternalMove& external =
        organism.bodyDynamics.lastExternalMove;
    bool stepWeights = external.weight.size() == organism.nodes.size() &&
                       external.ids.size() == organism.nodes.size();
    for (std::size_t i = 0; i < organism.nodes.size() && stepWeights; ++i) {
      stepWeights = external.ids[i] == organism.nodes[i].id;
    }
    double sum = 0.0;
    double cdx = 0.0;
    double cdz = 0.0;
    for (std::size_t i = 0; i < organism.nodes.size(); ++i) {
      const double w = stepWeights ? external.weight[i] : 1.0;
      sum += w;
      cdx += w * (static_cast<double>(organism.nodes[i].worldX) - start.x[i]);
      cdz += w * (static_cast<double>(organism.nodes[i].worldZ) - start.z[i]);
    }
    const float centreTravel =
        sum > 0.0 ? static_cast<float>(std::hypot(cdx, cdz) / sum) : organism.lastDisplacement;
    const float intended =
        dragCells > 0 ? organism.lastMechanicalThrust /
                            (static_cast<float>(dragCells) * kCellWaterDrag)
                      : 0.0f;
    actuator->actuatorResistance = resistanceReading(centreTravel, intended);
  }
}

}  // namespace evolab::capacity
