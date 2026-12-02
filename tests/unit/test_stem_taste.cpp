// Passive stem taste (2026-11-25, decisions by Paul: D39, D41, D42).
//
// Every live cell without a specialised receptor (mouth, computer, undifferentiated stem cell)
// tastes the dissolved energon around its own position: omnidirectional, attenuated with
// distance, saturating at one chomp. That reading is the cell's sense in its state byte
// (mixed with fill by stemStateFuelWeight). The perceptor's own sense (D94: a cone, by its own
// cone genes) and the actuator's resistance supersede it. Tasting never ingests: only the mouth
// bites, by contact.
// The radius is a heritable per-cell gene (seed: 2/3 of a nominal bone) and sensing is paid as
// upkeep: kTasteBaseCostPerTick at the seed radius, scaled by (r / r_seed)^2.
//
// [taste]: (1) a cell near food tastes it, cells far from it do not; (2) the perceptor senses by
// its own cone, not by taste; (3) the mouth still tastes and biting does not depend on taste;
// (4) a non-mouth cell touching food never ingests; (5) the seed radius and the per-cell radius;
// (6) the radius gene is inherited (exact with entropy off, jittered with it on); (7) the taste
// cost: 1 unit per tick at the seed, x4 at double the radius, none for A, P paying by its own
// cone genes instead of its inert taste gene (D94), booked in the ledger; (8) taste senses the
// food's worth, not its byte count (D127): each byte counts value / kSunfallMeanByteValue.

#include "harness/FeedbagHarness.hpp"
#include "sim/LocalFrames.hpp"
#include "sim/BarrenWorld.hpp"
#include "sim/CampLocomotionBody.hpp"
#include "sim/CampTopology.hpp"
#include "sim/Capacities.hpp"
#include "sim/CellConstants.hpp"
#include "sim/CellPopulation.hpp"
#include "sim/Energon.hpp"
#include "sim/EnergonReceptor.hpp"
#include "sim/EnergonString.hpp"
#include "sim/Genome.hpp"
#include "sim/SimConfig.hpp"
#include "sim/StemPhysics.hpp"
#include "sim/StemPhysicsConstants.hpp"
#include "sim/Tide.hpp"
#include "sim/WorldConstants.hpp"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <cstdint>
#include <map>
#include <memory>

namespace {

using evolab::NeuronType;

constexpr float kCell = evolab::kWorldCellSize;
constexpr float kHeight = evolab::kTerrainHeightScale;
// Seed taste radius in world units (gen-0 cells are within the chaos jitter of it).
constexpr float kTasteRadius = kCell * evolab::kStemTasteRadiusSeedFactor;
// Largest gen-0 radius (seed plus the gen-0 jitter).
constexpr float kTasteRadiusMax =
    kTasteRadius * (1.0f + evolab::chaosJitterRate(evolab::kEntropyRate));
// Far enough that nothing at the body's other cells tastes it (the body spans at most 3 bones).
constexpr float kFar = 3.0f * kTasteRadiusMax + 4.0f * kCell * evolab::kNominalBoneLengthFactor;
constexpr std::uint8_t kFoodByte = 0xAA;
const std::uint32_t kIds[] = {evolab::kCampPerceptorId, evolab::kCampMouthId,
                              evolab::kCampComputerId, evolab::kCampActuatorId};

evolab::TideConfig stillWater() {
  evolab::TideConfig tide;
  tide.amplitude = 0.0f;
  tide.periodTicks = 0.0f;
  return tide;
}

evolab::EnergonConfig noSunfall() {
  evolab::EnergonConfig config;
  config.supply = 0.0f;
  return config;
}

float halfExtentOf(const evolab::BarrenWorld& world) {
  return static_cast<float>(world.heightmap().resolution - 1) * kCell * 0.5f;
}

// The wet cell farthest from any shore (as in the plumbing clean room), coarse search.
bool seedOpenWaterCamper(evolab::CellPopulation& population, const evolab::BarrenWorld& world) {
  const float half = halfExtentOf(world);
  float bestClear = 0.0f;
  float bestX = 0.0f;
  float bestZ = 0.0f;
  for (float x = -half; x <= half; x += kCell * 2.0f) {
    for (float z = -half; z <= half; z += kCell * 2.0f) {
      if (!world.isWetWorld(x, z, kCell)) {
        continue;
      }
      float clear = 1.0e9f;
      for (int i = 0; i < 16; ++i) {
        const float a = static_cast<float>(i) * 6.2831853f / 16.0f;
        for (float r = kCell; r < 40.0f; r += kCell) {
          const float px = x + std::sin(a) * r;
          const float pz = z + std::cos(a) * r;
          if (std::abs(px) > half || std::abs(pz) > half || !world.isWetWorld(px, pz, kCell)) {
            clear = std::min(clear, r);
            break;
          }
        }
      }
      if (clear > bestClear) {
        bestClear = clear;
        bestX = x;
        bestZ = z;
      }
    }
  }
  population.clear();
  return population.seedCamperAt(world, kCell, kHeight, bestX, bestZ, 42);
}

struct Room {
  evolab::SimConfig config;
  evolab::BarrenWorld world;
  evolab::EnergonField energon;
  evolab::CellPopulation population;
  std::uint32_t camperId = 0;

  Room()
      : world(config.seed, config.resolution, evolab::Tide(stillWater())),
        energon(42, noSunfall()) {
    REQUIRE(seedOpenWaterCamper(population, world));
    camperId = population.organisms().front().id;
    camper().disableTideAdvection = true;
  }
  // A missing body or cell fails the test (REQUIRE) instead of crashing it.
  evolab::Organism& camper() {
    evolab::Organism* o = population.findByLineage(camperId);
    REQUIRE(o != nullptr);
    return *o;
  }
  evolab::SkeletonNode& cell(std::uint32_t id) {
    evolab::SkeletonNode* n = camper().findNode(id);
    REQUIRE(n != nullptr);
    return *n;
  }
};

// A field holding exactly the given food points, ready for spatial queries.
std::unique_ptr<evolab::EnergonField> fieldWith(const evolab::BarrenWorld& world,
                                                std::initializer_list<std::pair<float, float>> at) {
  auto field = std::make_unique<evolab::EnergonField>(42, noSunfall());
  for (const auto& [x, z] : at) {
    field->injectBlob(evolab::makeWetSunfallBlob(x, z, evolab::kChompFieldBytes, kFoodByte));
  }
  field->prepareSpatialQueries(kCell, halfExtentOf(world), world);
  return field;
}

// Receptors only, with every activation at zero (no perceptor scan spend, no randomness in fill).
void tasteOnce(evolab::Organism& organism, const evolab::EnergonField& field) {
  for (evolab::SkeletonNode& node : organism.nodes) {
    node.activation = 0.0f;
  }
  evolab::Rng rng(1);
  evolab::capacity::runReceptors(organism, field, kCell, 1.0f, rng);
}

std::map<std::uint32_t, std::uint8_t> stateBytes(const evolab::Organism& organism) {
  std::map<std::uint32_t, std::uint8_t> bytes;
  for (const std::uint32_t id : kIds) {
    bytes[id] = evolab::stem::stemStateByte(organism, *organism.findNode(id));
  }
  return bytes;
}

// Bytes left on a blob (0 if it is gone).
int remainingOf(const evolab::EnergonField& field, std::uint32_t blobId) {
  for (const evolab::EnergonBlob& blob : field.blobs()) {
    if (blob.id == blobId) {
      return blob.remaining;
    }
  }
  return 0;
}

float distanceXZ(const evolab::SkeletonNode& a, float x, float z) {
  return std::hypot(a.worldX - x, a.worldZ - z);
}

}  // namespace

TEST_CASE("taste 1: a cell near food tastes it; cells far from it do not", "[taste][part][gate1]") {
  using namespace evolab;
  Room room;
  Organism& o = room.camper();
  // D165: the signal's taste bit is set when the reading reaches the seed threshold (32 of 63);
  // only taste changes below, so only that bit can move (was: weights making the byte the sense
  // alone).

  // Carry the computer well away from the rest of the body; food sits on it.
  SkeletonNode& c = room.cell(kCampComputerId);
  c.worldX += kFar;
  const float foodX = c.worldX;
  const float foodZ = c.worldZ;
  for (const std::uint32_t id : kIds) {
    if (id != kCampComputerId) {
      REQUIRE(distanceXZ(room.cell(id), foodX, foodZ) > 2.0f * kTasteRadiusMax);
    }
  }

  auto empty = fieldWith(room.world, {});
  tasteOnce(o, *empty);
  const auto before = stateBytes(o);
  CHECK(c.tasteSalience == 0.0f);

  auto fed = fieldWith(room.world, {{foodX, foodZ}});
  tasteOnce(o, *fed);
  const auto after = stateBytes(o);

  CHECK(c.tasteSalience > 0.5f);
  CHECK(capacity::senseDrive(o, c) == c.tasteSalience);
  CHECK(after.at(kCampComputerId) > before.at(kCampComputerId));
  CHECK(room.cell(kCampMouthId).tasteSalience == 0.0f);
  CHECK(room.cell(kCampPerceptorId).tasteSalience == 0.0f);
  CHECK(room.cell(kCampActuatorId).tasteSalience == 0.0f);
  for (const std::uint32_t id : kIds) {
    if (id != kCampComputerId) {
      CHECK(after.at(id) == before.at(id));
    }
  }
  CHECK(o.lastTasteSalience == c.tasteSalience);

  // Graded with distance: food at half the radius tastes weaker than food on the cell.
  auto halfway =
      fieldWith(room.world, {{foodX + 0.5f * capacity::tasteRadius(c, kCell), foodZ}});
  tasteOnce(o, *halfway);
  CHECK(c.tasteSalience > 0.0f);
  const float halfTaste = c.tasteSalience;
  tasteOnce(o, *fed);
  CHECK(halfTaste < c.tasteSalience);

  SECTION("the actuator reads its resistance, not taste") {
    SkeletonNode& a = room.cell(kCampActuatorId);
    a.worldX -= kFar;
    auto atA = fieldWith(room.world, {{a.worldX, a.worldZ}});
    tasteOnce(o, *atA);
    CHECK(a.tasteSalience == 0.0f);
    CHECK(capacity::senseDrive(o, a) == a.actuatorResistance);
  }
}

TEST_CASE("taste 2: the perceptor senses by its own cone, not by passive taste", "[taste][part][gate1]") {
  using namespace evolab;
  // Since D94 the perceptor is a reshaped taste: a cone fixed to the cell (its direction a turn
  // from the body's forward axis), by its own cone genes. It does not taste: its tasteSalience
  // stays 0; food in its cone beyond any taste radius is sensed, food beside the cone (in taste
  // range, where a tasting cell reads it) is not.
  Room room;
  Organism& o = room.camper();
  SkeletonNode& p = room.cell(kCampPerceptorId);
  const float axis = campLocomotionBodyYaw(o) + senseConeLinkTurn(p);  // through its frame (D98)
  const float pRange = capacity::senseConeRange(p, kCell);
  REQUIRE(pRange > 1.5f * kTasteRadiusMax);
  REQUIRE(p.senseConeHalfAngle < 1.5707963f);
  const float d = 0.5f * kTasteRadius;  // inside both the cone's reach and the taste radius
  const float aheadX = p.worldX + std::sin(axis) * d;
  const float aheadZ = p.worldZ + std::cos(axis) * d;
  const float besideX = p.worldX + std::sin(axis + 1.5707963f) * d;
  const float besideZ = p.worldZ + std::cos(axis + 1.5707963f) * d;

  auto senseWith = [&](const EnergonField& field) {
    Rng rng(3);
    capacity::runReceptors(o, field, kCell, 1.0f, rng);
    return capacity::senseDrive(o, p);
  };

  auto empty = fieldWith(room.world, {});
  const float s0 = senseWith(*empty);
  CHECK(p.perceptIntensity == 0.0f);
  CHECK(p.tasteSalience == 0.0f);

  auto beside = fieldWith(room.world, {{besideX, besideZ}});
  // Food beside the perceptor is in taste range: a tasting cell there would read it.
  REQUIRE(energonReceptorIntensity(*beside, p.worldX, p.worldZ, kTasteRadius, 0.0f, 3.14159265f,
                                   true) > 0.0f);
  // Put the mouth (a tasting cell) where the perceptor is, so it is offered the same food.
  SkeletonNode& m = room.cell(kCampMouthId);
  m.worldX = p.worldX;
  m.worldZ = p.worldZ;
  const float sBeside = senseWith(*beside);
  CHECK(p.perceptIntensity == 0.0f);
  CHECK(p.tasteSalience == 0.0f);
  CHECK(sBeside == s0);
  CHECK(m.tasteSalience > 0.0f);  // the mouth, a tasting cell, reads it

  auto ahead = fieldWith(room.world, {{aheadX, aheadZ}});
  const float sAhead = senseWith(*ahead);
  CHECK(p.perceptIntensity > 0.0f);
  CHECK(p.tasteSalience == 0.0f);
  if (o.perceptorLightWeight < 1.0f) {
    CHECK(sAhead > s0);
  }

  // Beyond any taste radius, inside the cone's range: sensed, by its own gene.
  const float far = 0.5f * (kTasteRadiusMax + pRange);
  auto beyondTaste =
      fieldWith(room.world, {{p.worldX + std::sin(axis) * far, p.worldZ + std::cos(axis) * far}});
  senseWith(*beyondTaste);
  CHECK(p.perceptIntensity > 0.0f);
  CHECK(p.tasteSalience == 0.0f);
}

TEST_CASE("taste 3: the mouth still tastes, and biting does not depend on taste", "[taste][part][gate1]") {
  using namespace evolab;

  SECTION("food at the mouth raises its taste, which is its sense") {
    Room room;
    Organism& o = room.camper();
    SkeletonNode& m = room.cell(kCampMouthId);
    auto fed = fieldWith(room.world, {{m.worldX, m.worldZ}});
    tasteOnce(o, *fed);
    CHECK(m.tasteSalience > 0.5f);
    CHECK(capacity::senseDrive(o, m) == m.tasteSalience);
  }

  SECTION("the same bite with the taste reading at 0 and at 1") {
    Room roomA;
    Room roomB;
    std::uint64_t ingested[2] = {0, 0};
    std::size_t store[2] = {0, 0};
    int left[2] = {0, 0};
    Room* rooms[2] = {&roomA, &roomB};
    for (int k = 0; k < 2; ++k) {
      Organism& o = rooms[k]->camper();
      SkeletonNode& m = *o.findNode(kCampMouthId);
      EnergonField& field = rooms[k]->energon;
      const std::uint32_t blob = field.injectBlobReturnId(
          makeWetSunfallBlob(m.worldX, m.worldZ, kChompFieldBytes, kFoodByte));
      field.prepareSpatialQueries(kCell, halfExtentOf(rooms[k]->world), rooms[k]->world);
      m.activation = 1.0f;
      m.tasteSalience = k == 0 ? 0.0f : 1.0f;
      const std::uint64_t before = m.ledgerIngested;
      Rng rng(11);
      capacity::runIngestion(o, field, kCell, rng);
      ingested[k] = m.ledgerIngested - before;
      store[k] = m.store.size();
      left[k] = remainingOf(field, blob);
    }
    CHECK(ingested[0] > 0);
    CHECK(ingested[0] == ingested[1]);
    CHECK(store[0] == store[1]);
    CHECK(left[0] == left[1]);
  }

  SECTION("fed at the mouth for 600 ticks: it tastes, eats, and the ledger balances") {
    Room room;
    harness::FeedbagHarness feedbag(harness::FoodSchedule{});
    feedbag.attach(room.camperId);
    float maxTaste = 0.0f;
    int imbalanced = 0;
    for (int t = 0; t < 600 && room.camper().alive; ++t) {
      room.world.tick();
      room.energon.tick(room.world, 1.0f, kCell, kHeight);
      feedbag.supply(room.population, room.energon, kCell, room.world.tickCount());
      room.population.tick(room.world, room.energon, kCell, kHeight, 1.0f);
      maxTaste = std::max(maxTaste, room.cell(kCampMouthId).tasteSalience);
      imbalanced += stem::ledgerImbalancedNodes(room.camper());
    }
    CHECK(maxTaste > 0.5f);
    CHECK(room.cell(kCampMouthId).ledgerIngested > 0);
    CHECK(room.cell(kCampMouthId).tasteUpkeepPaidTotal > 0);  // the taste cost is live
    CHECK(imbalanced == 0);
  }
}

TEST_CASE("taste 4: a non-mouth cell touching food never ingests", "[taste][part][gate1]") {
  using namespace evolab;

  SECTION("receptors and ingestion with food on every cell but the mouth") {
    Room room;
    Organism& o = room.camper();
    SkeletonNode& m = room.cell(kCampMouthId);
    m.worldX += kFar;  // the mouth well away from all food
    auto field = std::make_unique<EnergonField>(42, noSunfall());
    std::map<std::uint32_t, std::uint32_t> blobAt;
    for (const std::uint32_t id : kIds) {
      if (id != kCampMouthId) {
        const SkeletonNode& n = room.cell(id);
        blobAt[id] = field->injectBlobReturnId(
            makeWetSunfallBlob(n.worldX, n.worldZ, kChompFieldBytes, kFoodByte));
      }
    }
    field->prepareSpatialQueries(kCell, halfExtentOf(room.world), room.world);
    std::map<std::uint32_t, std::size_t> storeBefore;
    for (SkeletonNode& n : o.nodes) {
      n.activation = 1.0f;
      storeBefore[n.id] = n.store.size();
    }
    Rng rng(5);
    capacity::runReceptors(o, *field, kCell, 1.0f, rng);
    capacity::runIngestion(o, *field, kCell, rng);
    CHECK(room.cell(kCampComputerId).tasteSalience > 0.5f);  // it tastes what it touches
    for (const auto& [id, blobId] : blobAt) {
      const SkeletonNode& n = room.cell(id);
      CHECK(n.ledgerIngested == 0);
      CHECK_FALSE(n.ateThisTick);
      CHECK(n.store.size() == storeBefore[id]);  // no receptor spends (sensing is upkeep)
      CHECK(remainingOf(*field, blobId) == kChompFieldBytes);
    }
    CHECK(m.ledgerIngested == 0);
  }

  // The gen-0 body is compact (C sits within the mouth's reach), so the mouth may bite this food
  // too; whatever it does, no other cell ever ingests.
  SECTION("600 ticks with food kept on the computer and the actuator") {
    Room room;
    float maxComputerTaste = 0.0f;
    int imbalanced = 0;
    int placed = 0;
    for (int t = 0; t < 600 && room.camper().alive; ++t) {
      room.world.tick();
      room.energon.tick(room.world, 1.0f, kCell, kHeight);
      room.energon.prepareSpatialQueries(kCell, halfExtentOf(room.world), room.world);
      for (const std::uint32_t id : {kCampComputerId, kCampActuatorId}) {
        const SkeletonNode& n = room.cell(id);
        if (!n.alive) {
          continue;
        }
        bool touching = false;
        room.energon.forEachBlobNear(n.worldX, n.worldZ, kCell * kMouthContactRadiusFactor,
                                     [&](const EnergonBlob& b) { touching |= b.remaining > 0; });
        if (!touching) {
          room.energon.injectBlob(
              makeWetSunfallBlob(n.worldX, n.worldZ, kChompFieldBytes, kFoodByte));
          ++placed;
        }
      }
      room.population.tick(room.world, room.energon, kCell, kHeight, 1.0f);
      maxComputerTaste = std::max(maxComputerTaste, room.cell(kCampComputerId).tasteSalience);
      imbalanced += stem::ledgerImbalancedNodes(room.camper());
      for (const std::uint32_t id : kIds) {
        if (id != kCampMouthId) {
          REQUIRE(room.cell(id).ledgerIngested == 0);
        }
      }
    }
    CHECK(placed > 0);
    CHECK(maxComputerTaste > 0.5f);
    CHECK(imbalanced == 0);
  }
}

TEST_CASE("taste 5: the radius is a per-cell gene seeded at 2/3 of a bone", "[taste][part][gate1]") {
  using namespace evolab;
  // The seed: 2/3 of a nominal bone, so two adjacent cells' discs overlap by 1/3 of a bone.
  const float bone = nominalBoneLength(kCell);
  CHECK(kTasteRadius == Catch::Approx(bone * 2.0f / 3.0f));
  CHECK(2.0f * kTasteRadius - bone == Catch::Approx(bone / 3.0f));
  CHECK(SkeletonNode{}.tasteRadiusFactor == kStemTasteRadiusSeedFactor);
  CHECK(LocusGenes{}.tasteRadiusFactor == kStemTasteRadiusSeedFactor);

  Room room;
  Organism& o = room.camper();
  // Gen-0 cells carry the seed with the gen-0 jitter, like every other per-cell gene.
  for (const SkeletonNode& n : o.nodes) {
    CHECK(n.tasteRadiusFactor >=
          kStemTasteRadiusSeedFactor * (1.0f - chaosJitterRate(kEntropyRate)) - 1e-6f);
    CHECK(n.tasteRadiusFactor <=
          kStemTasteRadiusSeedFactor * (1.0f + chaosJitterRate(kEntropyRate)) + 1e-6f);
  }

  // The cell's own gene sets its reach: food just inside the radius is tasted, just outside
  // is not, and doubling the gene brings the outside food in.
  SkeletonNode& c = room.cell(kCampComputerId);
  c.worldX += kFar;
  c.tasteRadiusFactor = kStemTasteRadiusSeedFactor;
  auto inside = fieldWith(room.world, {{c.worldX + 0.9f * kTasteRadius, c.worldZ}});
  auto outside = fieldWith(room.world, {{c.worldX + 1.1f * kTasteRadius, c.worldZ}});
  tasteOnce(o, *inside);
  CHECK(c.tasteSalience > 0.0f);
  tasteOnce(o, *outside);
  CHECK(c.tasteSalience == 0.0f);
  c.tasteRadiusFactor = 2.0f * kStemTasteRadiusSeedFactor;
  tasteOnce(o, *outside);
  CHECK(c.tasteSalience > 0.0f);
  // A zero radius tastes nothing (the gene's only bound is >= 0).
  c.tasteRadiusFactor = 0.0f;
  auto onIt = fieldWith(room.world, {{c.worldX, c.worldZ}});
  tasteOnce(o, *onIt);
  CHECK(c.tasteSalience == 0.0f);
}

TEST_CASE("taste 6: the radius gene is inherited, exactly without entropy, jittered with it",
          "[taste][part][gate1]") {
  using namespace evolab;
  Room room;
  Organism& parent = room.camper();
  // Distinct values per cell, so a mix-up of loci shows.
  float v = 0.5f;
  for (SkeletonNode& n : parent.nodes) {
    n.tasteRadiusFactor = v;
    v += 0.25f;
  }
  const Genome germline = extractGenome(parent);
  REQUIRE(germline.loci.size() == 4);
  for (const LocusGenes& locus : germline.loci) {
    CHECK(locus.tasteRadiusFactor == parent.findNode(locus.locusId)->tasteRadiusFactor);
  }

  SECTION("entropy off: the copy and the body built from it carry the same radii") {
    Rng rng(1);
    const Genome copy = copyGenomeWithEntropy(germline, rng, GenomeCopyRates{0.0f, 0.0f});
    REQUIRE(copy.loci.size() == germline.loci.size());
    for (std::size_t k = 0; k < copy.loci.size(); ++k) {
      CHECK(copy.loci[k].tasteRadiusFactor == germline.loci[k].tasteRadiusFactor);
    }
    const Organism body = buildBodyFromGenome(copy);
    for (const SkeletonNode& n : body.nodes) {
      CHECK(n.tasteRadiusFactor == parent.findNode(n.id)->tasteRadiusFactor);
    }
  }

  SECTION("entropy on: multiplicative jitter within the world's rate, and never below 0") {
    const float r = chaosJitterRate(kEntropyRate);
    Genome withZero = germline;
    withZero.loci.front().tasteRadiusFactor = 0.0f;
    int varied = 0;
    int outOfBounds = 0;
    for (int i = 0; i < 200; ++i) {
      Rng rng(static_cast<std::uint64_t>(i) + 7);
      const Genome c = copyGenomeWithEntropy(withZero, rng, GenomeCopyRates{r, 0.0f});
      REQUIRE(c.loci.size() == withZero.loci.size());
      for (std::size_t k = 0; k < c.loci.size(); ++k) {
        const float q = c.loci[k].tasteRadiusFactor;
        const float p = withZero.loci[k].tasteRadiusFactor;
        outOfBounds += q >= p * (1.0f - r) - 1e-6f && q <= p * (1.0f + r) + 1e-6f && q >= 0.0f
                           ? 0
                           : 1;
        varied += q != p ? 1 : 0;
      }
    }
    CHECK(outOfBounds == 0);
    CHECK(varied > 500);  // 3 non-zero loci x 200 copies
  }
}

TEST_CASE("taste 7: sensing is paid as upkeep, by tasting cells only, booked in the ledger",
          "[taste][part][gate1]") {
  using namespace evolab;
  // The cost function: 1 unit per tick at the seed, by area (x4 at double the radius).
  CHECK(capacity::tasteCostPerTick(kStemTasteRadiusSeedFactor) == 1.0f);
  CHECK(capacity::tasteCostPerTick(2.0f * kStemTasteRadiusSeedFactor) == 4.0f);
  CHECK(capacity::tasteCostPerTick(0.5f * kStemTasteRadiusSeedFactor) == Catch::Approx(0.25f));
  CHECK(capacity::tasteCostPerTick(0.0f) == 0.0f);
  CHECK(capacity::tasteCostPerTick(-1.0f) == 0.0f);

  Room room;
  Organism o = room.camper();
  o.findNode(kCampMouthId)->tasteRadiusFactor = 2.0f * kStemTasteRadiusSeedFactor;
  o.findNode(kCampComputerId)->tasteRadiusFactor = kStemTasteRadiusSeedFactor;
  // Large taste genes on P and A: inert, they do not taste and must not pay by them. P pays for
  // its own cone by its cone genes (D94), set here to a full disc at the taste seed radius: the
  // same area as taste's seed disc, so exactly 1 unit per tick.
  o.findNode(kCampPerceptorId)->tasteRadiusFactor = 3.0f * kStemTasteRadiusSeedFactor;
  o.findNode(kCampActuatorId)->tasteRadiusFactor = 3.0f * kStemTasteRadiusSeedFactor;
  o.findNode(kCampPerceptorId)->senseConeHalfAngle = 3.14159265f;
  o.findNode(kCampPerceptorId)->senseConeRangeFactor = kStemTasteRadiusSeedFactor;
  CHECK(capacity::stemTastes(*o.findNode(kCampMouthId)));
  CHECK(capacity::stemTastes(*o.findNode(kCampComputerId)));
  CHECK_FALSE(capacity::stemTastes(*o.findNode(kCampPerceptorId)));
  CHECK_FALSE(capacity::stemTastes(*o.findNode(kCampActuatorId)));

  constexpr int kTicks = 2000;
  // Stores deep enough that no cell runs short (booked as a birth credit).
  for (SkeletonNode& n : o.nodes) {
    const std::size_t add = static_cast<std::size_t>(kTicks) * 12u;
    n.store.insert(n.store.end(), add, kNeuronConfidenceNeutral);
    n.ledgerBirthIn += add;
  }
  std::map<std::uint32_t, std::uint64_t> spentBefore;
  std::map<std::uint32_t, std::uint64_t> regBefore;
  std::map<std::uint32_t, std::uint64_t> tasteBefore;
  for (const SkeletonNode& n : o.nodes) {
    spentBefore[n.id] = n.ledgerSpent;
    regBefore[n.id] = n.registerUpkeepPaidTotal;
    tasteBefore[n.id] = n.tasteUpkeepPaidTotal;
  }
  const std::uint64_t heatBefore = o.ledgerEntropy;
  Rng rng(11);
  for (int t = 0; t < kTicks; ++t) {
    stem::payUpkeep(o, room.energon, evolab::kEntropyRate, rng);
  }
  CHECK(stem::ledgerImbalancedNodes(o) == 0);

  const auto tastePaid = [&](std::uint32_t id) {
    return o.findNode(id)->tasteUpkeepPaidTotal - tasteBefore[id];
  };
  CHECK(tastePaid(kCampComputerId) == static_cast<std::uint64_t>(kTicks));       // 1 per tick
  CHECK(tastePaid(kCampMouthId) == static_cast<std::uint64_t>(kTicks) * 4u);     // x4 at 2r
  CHECK(tastePaid(kCampPerceptorId) == static_cast<std::uint64_t>(kTicks));     // its sense, 1/tick
  CHECK(tastePaid(kCampActuatorId) == 0);

  std::uint64_t spentTotal = 0;
  for (const SkeletonNode& n : o.nodes) {
    REQUIRE(n.alive);
    CHECK(n.debtBytes == 0);
    // Inbound axon rent scales with length (D86) and every socket pays rent (D93), both
    // fractions paid by stochastic rounding: per tick at least their floors, at most their
    // ceilings, and in the mean exactly their sum.
    double axonRent = 0.0;
    std::uint64_t rentFloor = 0;
    std::uint64_t rentCeil = 0;
    for (const NeuralAxon& a : o.neuralAxons) {
      if (a.dstNodeId == n.id && a.uncappedNodeId == 0) {
        const float r = stem::axonRentPerTick(a, evolab::kEntropyRate);
        axonRent += r;
        rentFloor += static_cast<std::uint64_t>(std::floor(r));
        rentCeil += static_cast<std::uint64_t>(std::ceil(r));
      }
    }
    // The basal capacities' rent (D125, D126: sockets, D93; the mouth's gape, D112; the
    // actuator's resistance receptor and flagellum): all basal.
    const float socketRent = capacity::specialtyRentPerTick(n, evolab::kEntropyRate);
    rentFloor += static_cast<std::uint64_t>(std::floor(socketRent));
    rentCeil += static_cast<std::uint64_t>(std::ceil(socketRent));
    const std::uint64_t spent = n.ledgerSpent - spentBefore[n.id];
    spentTotal += spent;
    // Booked as spend: basal + socket rent + inbound axon rent + register + sensing (taste or the
    // perceptor's cone, checked exactly above), nothing else.
    const std::uint64_t rest = spent - (n.registerUpkeepPaidTotal - regBefore[n.id]) - tastePaid(n.id);
    CHECK(rest >= static_cast<std::uint64_t>(kTicks) * (kStemCellBasalCostPerTick + rentFloor));
    CHECK(rest <= static_cast<std::uint64_t>(kTicks) * (kStemCellBasalCostPerTick + rentCeil));
    CHECK(static_cast<double>(rest) / kTicks ==
          Catch::Approx(kStemCellBasalCostPerTick + axonRent + socketRent).margin(0.06));
  }
  CHECK(o.ledgerEntropy - heatBefore == spentTotal);

  SECTION("an unpaid taste cost becomes debt, like the other upkeep") {
    Organism poor = room.camper();
    SkeletonNode& c = *poor.findNode(kCampComputerId);
    c.tasteRadiusFactor = 2.0f * kStemTasteRadiusSeedFactor;
    c.debtBytes = 0;
    stem::spendFromCell(poor, c, static_cast<std::uint32_t>(c.store.size()));  // booked
    REQUIRE(c.store.empty());
    Rng rng2(5);
    stem::payUpkeep(poor, room.energon, evolab::kEntropyRate, rng2);
    // Basal + 4 taste owed by the cell (the inbound axons' upkeep is tracked on the axons).
    CHECK(c.debtBytes >= kStemCellBasalCostPerTick + 4u);
    CHECK(stem::ledgerImbalancedNodes(poor) == 0);
  }
}

TEST_CASE("taste 8: taste senses the food's worth, not its byte count (D127)",
          "[taste][part][gate1]") {
  using namespace evolab;
  Room room;
  SkeletonNode& m = room.cell(kCampMouthId);
  const float r = capacity::tasteRadius(m, kCell);
  // Every string here is a point at the same spot inside the mouth's radius (same attenuation).
  const float atX = m.worldX + 0.25f * r;
  const float atZ = m.worldZ;
  const float attenuation = 0.75f;
  auto stringOf = [&](int count, auto byteAt) {
    EnergonBlob blob = makeWetSunfallBlob(atX, atZ, count, 1);
    for (int i = 0; i < count; ++i) {
      blob.bytes[i] = static_cast<std::uint8_t>(byteAt(i));
    }
    return blob;
  };
  auto reading = [&](const EnergonBlob& blob) {
    auto field = std::make_unique<EnergonField>(42, noSunfall());
    field->injectBlob(blob);
    field->prepareSpatialQueries(kCell, halfExtentOf(room.world), room.world);
    const float taste =
        energonReceptorIntensity(*field, m.worldX, m.worldZ, r, 0.0f, 3.14159265f, true);
    // The mouth's own taste and the perceptor's cone call the same reading.
    tasteOnce(room.camper(), *field);
    CHECK(m.tasteSalience == taste);
    return taste;
  };
  // The weighted sum behind a reading: intensity = 1 - exp(-sum / chomp).
  auto sumOf = [](float intensity) {
    return -std::log(1.0 - static_cast<double>(intensity)) * static_cast<double>(kChompFieldBytes);
  };

  // An average sunfall string (bytes 127 and 128, mean kSunfallMeanByteValue) reads as a byte
  // count did before: each byte counts 1.
  const float average = reading(stringOf(kChompFieldBytes, [](int i) { return 127 + (i % 2); }));
  CHECK(sumOf(average) == Catch::Approx(kChompFieldBytes * attenuation).epsilon(1e-4));
  // A value-1 waste pellet of the same length reads about 1/127 of it.
  const float pellet = reading(stringOf(kChompFieldBytes, [](int) { return 1; }));
  CHECK(pellet > 0.0f);
  CHECK(sumOf(pellet) / sumOf(average) == Catch::Approx(1.0 / kSunfallMeanByteValue).epsilon(1e-3));
  // Byte count alone no longer changes the reading: the same worth in 64, 32 or 1 bytes reads the
  // same, and 64 value-1 bytes read far below 32 average bytes.
  const float pellet64 = reading(stringOf(kEnergonMaxBytesPerBlob, [](int) { return 1; }));
  const float twos32 = reading(stringOf(32, [](int) { return 2; }));
  const float one64 = reading(stringOf(1, [](int) { return 64; }));
  CHECK(pellet64 == Catch::Approx(twos32).epsilon(1e-5));
  CHECK(pellet64 == Catch::Approx(one64).epsilon(1e-5));
  CHECK(sumOf(pellet64) == Catch::Approx(2.0 * sumOf(pellet)).epsilon(1e-3));
  CHECK(sumOf(pellet64) / sumOf(average) ==
        Catch::Approx(2.0 / kSunfallMeanByteValue).epsilon(1e-3));  // twice the bytes, not 64x
  CHECK(pellet64 < average);
  // Rich bytes read more than average ones of the same count.
  CHECK(reading(stringOf(kChompFieldBytes, [](int) { return 255; })) > average);
}
