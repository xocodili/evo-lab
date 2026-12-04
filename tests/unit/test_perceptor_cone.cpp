// The perceptor's sense cone (2026-11-27, decision by Paul: D94, superseding D82/D82a).
//
// The perceptor is a reshaped taste sense: taste's disc narrowed into a cone fixed to its cell
// (in the body frame; the cell has no rotation of its own): no gaze, no "look where you feed", no
// activation gate. It reads the energon within its range and within its half-angle of its
// direction, at its own position, every tick. The cone gives direction because a moving body
// sweeps it. Every sense pays the same price per area: kTasteBaseCostPerTick x (h r^2) /
// (pi r_taste_seed^2), as upkeep from the perceptor's own store. Direction, half-angle and range
// are heritable per-cell genes (LocusGenes; every cell carries them, only the perceptor reads
// them). Gen-0 seeds (derived): half-angle pi/4; range 2 x the taste seed radius (the taste seed
// disc's area, so it costs 1); direction toward where the placenta is built (pi/8 for the kite).
//
// [perceptor]: (1) food inside the cone is sensed, outside the half-angle or beyond the range is
// not, equal readings at equal distance inside it, the cone turns with the body; (2) the gen-0
// seeds; (3) the cost: 1 at the seed, 1 for a disc at the taste radius, 0.5 at half the
// half-angle, 4 at double the range, paid by the perceptor as upkeep, ledger balanced, drift 0
// over a live run; (4) the three genes round-trip and copy with jitter.

#include "sim/LocalFrames.hpp"
#include "support/GenomeDerived.hpp"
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
#include "sim/StemBinding.hpp"
#include "sim/StemPhysics.hpp"
#include "sim/Tide.hpp"
#include "sim/WorldConstants.hpp"

#include "engine/core/kinematics/Math.hpp"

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
constexpr std::uint8_t kFoodByte = 0xAA;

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

// The wet cell farthest from any shore, coarse search (as in the taste clean room).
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
  evolab::Organism& camper() { return *population.findByLineage(camperId); }
  evolab::SkeletonNode& perceptor() { return *camper().findNode(evolab::kCampPerceptorId); }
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

// The perceptor's energon reading for one receptor pass over `field`.
float senseOnce(evolab::Organism& organism, const evolab::EnergonField& field, float sun = 1.0f) {
  evolab::Rng rng(1);
  evolab::capacity::runReceptors(organism, field, kCell, sun, rng);
  return organism.findNode(evolab::kCampPerceptorId)->perceptIntensity;
}

// Food at `distance` from the perceptor, `turn` from the cone's axis.
std::unique_ptr<evolab::EnergonField> foodAt(const evolab::BarrenWorld& world,
                                             const evolab::SkeletonNode& p, float axis, float turn,
                                             float distance) {
  return fieldWith(world, {{p.worldX + std::sin(axis + turn) * distance,
                            p.worldZ + std::cos(axis + turn) * distance}});
}

constexpr float kPi = 3.14159265f;

}  // namespace

TEST_CASE("perceptor 1: the cone senses within its range and half-angle, fixed to the body",
          "[perceptor][part][gate1]") {
  using namespace evolab;
  Room room;
  Organism& o = room.camper();
  SkeletonNode& p = room.perceptor();
  // Explicit genes: an off-axis cone (direction 0.3 rad in the perceptor's own frame, D98; its
  // axis through that frame), pi/4 half-angle, the gen-0 range.
  p.senseConeDirection = 0.3f;
  p.senseConeHalfAngle = kPi / 4.0f;
  p.senseConeRangeFactor = senseConeRangeSeedFactor(kPi / 4.0f);
  const float h = p.senseConeHalfAngle;
  const float range = capacity::senseConeRange(p, kCell);
  REQUIRE(range == Catch::Approx(kCell * p.senseConeRangeFactor));
  const float axis = campLocomotionBodyYaw(o) + senseConeLinkTurn(p);

  SECTION("inside is sensed; outside the half-angle, behind or beyond the range is not") {
    CHECK(senseOnce(o, *foodAt(room.world, p, axis, 0.0f, 0.9f * range)) > 0.0f);
    CHECK(senseOnce(o, *foodAt(room.world, p, axis, 0.8f * h, 0.9f * range)) > 0.0f);
    CHECK(senseOnce(o, *foodAt(room.world, p, axis, -0.8f * h, 0.9f * range)) > 0.0f);
    CHECK(senseOnce(o, *foodAt(room.world, p, axis, 1.2f * h, 0.5f * range)) == 0.0f);
    CHECK(senseOnce(o, *foodAt(room.world, p, axis, -1.2f * h, 0.5f * range)) == 0.0f);
    CHECK(senseOnce(o, *foodAt(room.world, p, axis, kPi, 0.5f * range)) == 0.0f);
    CHECK(senseOnce(o, *foodAt(room.world, p, axis, 0.0f, 1.1f * range)) == 0.0f);
    CHECK(p.tasteSalience == 0.0f);  // its own sense, not taste
    // A longer range brings the far food in; a zero range senses nothing; a half-angle of pi is
    // taste's full disc (behind is sensed).
    p.senseConeRangeFactor *= 2.0f;
    CHECK(senseOnce(o, *foodAt(room.world, p, axis, 0.0f, 1.1f * range)) > 0.0f);
    p.senseConeRangeFactor = 0.0f;
    CHECK(senseOnce(o, *fieldWith(room.world, {{p.worldX, p.worldZ}})) == 0.0f);
    p.senseConeRangeFactor = senseConeRangeSeedFactor(kPi / 4.0f);
    p.senseConeHalfAngle = kPi;
    CHECK(senseOnce(o, *foodAt(room.world, p, axis, kPi, 0.5f * range)) > 0.0f);
  }

  SECTION("equal readings at equal distance anywhere inside the cone, and no more than the cone") {
    const float d = 0.5f * range;
    const float turns[] = {0.0f, 0.5f * h, -0.5f * h, 0.9f * h, -0.9f * h};
    const float r0 = senseOnce(o, *foodAt(room.world, p, axis, 0.0f, d));
    CHECK(r0 > 0.0f);
    for (const float turn : turns) {
      INFO("turn from the axis " << turn);
      auto field = foodAt(room.world, p, axis, turn, d);
      const float reading = senseOnce(o, *field);
      CHECK(reading == Catch::Approx(r0).epsilon(1e-4));
      // Only what the cone holds: the same as a plain cone sample (no gradient or bearing).
      CHECK(reading == Catch::Approx(energonReceptorIntensity(*field, p.worldX, p.worldZ, range,
                                                              axis, h)));
    }
    // Graded with distance: nearer food reads stronger.
    CHECK(senseOnce(o, *foodAt(room.world, p, axis, 0.0f, 0.25f * range)) > r0);
  }

  SECTION("the cone is fixed to the body: turning the body sweeps it") {
    auto onAxis = foodAt(room.world, p, axis, 0.0f, 0.5f * range);
    CHECK(senseOnce(o, *onAxis) > 0.0f);
    seedCampLocomotionBodyYaw(o, campLocomotionBodyYaw(o) + 2.0f * h);
    CHECK(senseOnce(o, *onAxis) == 0.0f);  // the food is now outside the cone
    const float turnedAxis = campLocomotionBodyYaw(o) + senseConeLinkTurn(p);
    CHECK(senseOnce(o, *foodAt(room.world, p, turnedAxis, 0.0f, 0.5f * range)) > 0.0f);
  }

  SECTION("dim light shortens the reach (night radius floor), it does not narrow the cone") {
    REQUIRE(kPerceptDiurnalRadiusFloor < 0.5f);
    auto half = foodAt(room.world, p, axis, 0.0f, 0.5f * range);
    CHECK(senseOnce(o, *half, 1.0f) > 0.0f);
    CHECK(senseOnce(o, *half, 0.0f) == 0.0f);
    auto close = foodAt(room.world, p, axis, 0.8f * h, 0.2f * range);
    CHECK(senseOnce(o, *close, 0.0f) > 0.0f);
  }

  SECTION("it senses with any activation and any store") {
    auto fed = foodAt(room.world, p, axis, 0.0f, 0.2f * range);
    p.activation = 0.0f;
    CHECK(senseOnce(o, *fed) > 0.0f);
    stem::spendFromCell(o, p, static_cast<std::uint32_t>(p.store.size()));
    REQUIRE(p.store.empty());
    CHECK(senseOnce(o, *fed) > 0.0f);
  }

  SECTION("its sense reaches its state byte") {
    if (o.perceptorLightWeight < 1.0f) {
      senseOnce(o, *fieldWith(room.world, {}));
      const float s0 = capacity::senseDrive(o, p);
      senseOnce(o, *foodAt(room.world, p, axis, 0.0f, 0.3f * range));
      CHECK(capacity::senseDrive(o, p) > s0);
    }
  }
}

TEST_CASE("perceptor 2: the gen-0 seeds: a quarter disc at taste's price, toward the placenta",
          "[perceptor][part][gate1]") {
  using namespace evolab;
  using engine::core::kinematics::normalizeAngle;
  const float r = chaosJitterRate(kEntropyRate);
  const float tasteSeed = kCell * kStemTasteRadiusSeedFactor;  // 0.84

  // The derived seeds: range = taste seed radius x sqrt(pi / h) = 2 x 0.84 at h = pi/4.
  CHECK(kPerceptorFocusHalfAngle == Catch::Approx(kPi / 4.0f));
  CHECK(kCell * senseConeRangeSeedFactor(kPerceptorFocusHalfAngle) ==
        Catch::Approx(2.0f * tasteSeed));
  CHECK(kCell * senseConeRangeSeedFactor(kPerceptorFocusHalfAngle) == Catch::Approx(1.68f));
  CHECK(LocusGenes{}.senseConeHalfAngle == kPerceptorFocusHalfAngle);
  CHECK(LocusGenes{}.senseConeRangeFactor == senseConeRangeSeedFactor(kPerceptorFocusHalfAngle));
  CHECK(SkeletonNode{}.senseConeHalfAngle == LocusGenes{}.senseConeHalfAngle);
  CHECK(SkeletonNode{}.senseConeRangeFactor == LocusGenes{}.senseConeRangeFactor);

  // The direction, derived independently from the gen-0 kite genome: the placenta one bond
  // forward of the mouth, the perceptor at its bone from the mouth.
  const Genome kite = gen0KiteGenome();
  float expected = 0.0f;
  bool found = false;
  const GenomeFrames kiteFrames = genomeFrames(kite);
  for (const AxonGenes& a : kite.axons) {
    if (a.srcLocusId == kCampMouthId && a.dstLocusId == kCampPerceptorId) {
      // The bone through the mouth's frame (D98).
      const float turn =
          localToLinkTurn(locusSocketFrame(kite, kiteFrames, kCampMouthId),
                          evolab::testsupport::geneBoneTurn(kite, a));  // D185: its socket's
      const float px = std::sin(turn) * a.boneRestLength;
      const float pz = std::cos(turn) * a.boneRestLength;
      const float bond = nominalBoneLength(kCell);
      expected = std::atan2(0.0f - px, bond - pz);
      found = true;
    }
  }
  REQUIRE(found);
  CHECK(expected == Catch::Approx(kPi / 8.0f).margin(1e-5));  // 22.5 degrees east of forward

  Room room;
  Organism& o = room.camper();
  const SkeletonNode& p = room.perceptor();
  // The seeded body: its own (jittered) bones give nearly the same bearing; the gene adds its
  // additive jitter. Since D98 the seed and the gene are written in the perceptor's own frame
  // (its socket 0 toward M, counted clockwise): read through that frame here.
  const SocketFrame pf = cellSocketFrame(p);
  CHECK(std::abs(normalizeAngle(localToLinkTurn(pf, gen0SenseConeDirection(o, p)) - expected)) <=
        0.03f);
  CHECK(std::abs(normalizeAngle(senseConeLinkTurn(p) - expected)) <= 0.03f + r + 1e-5f);
  CHECK(localToLinkTurn(cellSocketFrame(*o.findNode(kCampMouthId)),
                        gen0SenseConeDirection(o, *o.findNode(kCampMouthId))) == 0.0f);
  CHECK(p.senseConeHalfAngle >= kPerceptorFocusHalfAngle * (1.0f - r) - 1e-6f);
  CHECK(p.senseConeHalfAngle <= kPerceptorFocusHalfAngle * (1.0f + r) + 1e-6f);
  const float rangeSeed = senseConeRangeSeedFactor(kPerceptorFocusHalfAngle);
  CHECK(p.senseConeRangeFactor >= rangeSeed * (1.0f - r) - 1e-6f);
  CHECK(p.senseConeRangeFactor <= rangeSeed * (1.0f + r) + 1e-6f);
  // Every cell carries the genes (only the perceptor reads them).
  for (const SkeletonNode& n : o.nodes) {
    CHECK(n.senseConeHalfAngle > 0.0f);
    CHECK(n.senseConeRangeFactor > 0.0f);
  }

  // In the world: the cone's axis points from the perceptor to where the placenta is built (one
  // bone forward of the mouth), within the jitter and the spawn pose.
  const SkeletonNode& m = *o.findNode(kCampMouthId);
  const float yaw = campLocomotionBodyYaw(o);
  const float bond = nominalBoneLength(kCell);
  const float placentaX = m.worldX + std::sin(yaw) * bond;
  const float placentaZ = m.worldZ + std::cos(yaw) * bond;
  const float toPlacenta = std::atan2(placentaX - p.worldX, placentaZ - p.worldZ);
  CHECK(std::abs(normalizeAngle(toPlacenta - (yaw + senseConeLinkTurn(p)))) < 0.1f);
}

TEST_CASE("perceptor 3: every sense pays the same price per area, as upkeep, ledger balanced",
          "[perceptor][part][gate1]") {
  using namespace evolab;
  Room room;
  const float seedH = kPerceptorFocusHalfAngle;
  const float seedR = senseConeRangeSeedFactor(kPerceptorFocusHalfAngle);

  SECTION("the price: 1 at the seed, 1 for a disc at the taste radius, 0.5, 4") {
    CHECK(capacity::senseAreaCostPerTick(seedR, seedH) == Catch::Approx(kTasteBaseCostPerTick));
    CHECK(capacity::senseAreaCostPerTick(kStemTasteRadiusSeedFactor, kPi) ==
          kTasteBaseCostPerTick);
    CHECK(capacity::senseAreaCostPerTick(kStemTasteRadiusSeedFactor, kPi) ==
          capacity::tasteCostPerTick(kStemTasteRadiusSeedFactor));
    CHECK(capacity::senseAreaCostPerTick(seedR, 0.5f * seedH) ==
          Catch::Approx(0.5f * kTasteBaseCostPerTick));
    CHECK(capacity::senseAreaCostPerTick(2.0f * seedR, seedH) ==
          Catch::Approx(4.0f * kTasteBaseCostPerTick));
    // Narrower buys further at the same price.
    CHECK(capacity::senseAreaCostPerTick(senseConeRangeSeedFactor(0.25f * seedH), 0.25f * seedH) ==
          Catch::Approx(kTasteBaseCostPerTick));
    CHECK(capacity::senseAreaCostPerTick(0.0f, seedH) == 0.0f);
    CHECK(capacity::senseAreaCostPerTick(seedR, 0.0f) == 0.0f);

    Organism o = room.camper();
    SkeletonNode& p = *o.findNode(kCampPerceptorId);
    p.senseConeHalfAngle = seedH;
    p.senseConeRangeFactor = seedR;
    CHECK(capacity::senseCostPerTick(p) == Catch::Approx(kTasteBaseCostPerTick));
    // Its inert taste gene, its direction and its activation do not enter.
    p.tasteRadiusFactor = 3.0f * kStemTasteRadiusSeedFactor;
    p.senseConeDirection = 1.0f;
    p.activation = 1.0f;
    CHECK(capacity::senseCostPerTick(p) == Catch::Approx(kTasteBaseCostPerTick));
    // The cone genes are no other cell's bill.
    for (const std::uint32_t id : {kCampMouthId, kCampComputerId, kCampActuatorId}) {
      SkeletonNode& n = *o.findNode(id);
      n.senseConeRangeFactor = 5.0f;
      CHECK(capacity::senseCostPerTick(n) ==
            (capacity::stemTastes(n) ? capacity::tasteCostPerTick(n.tasteRadiusFactor) : 0.0f));
    }
  }

  SECTION("sensing spends nothing in the receptor pass; the bill is upkeep") {
    Organism& o = room.camper();
    SkeletonNode& p = room.perceptor();
    p.activation = 1.0f;
    const std::size_t store = p.store.size();
    const std::uint64_t spent = p.ledgerSpent;
    CHECK(senseOnce(o, *fieldWith(room.world, {{p.worldX, p.worldZ}})) > 0.5f);
    CHECK(p.store.size() == store);
    CHECK(p.ledgerSpent == spent);
  }

  SECTION("upkeep from its own store: 1 per tick (disc at taste radius), 4 at double, ~1 seed") {
    constexpr int kTicks = 2000;
    struct Case {
      float halfAngle;
      float range;
      std::uint64_t expected;
      std::uint64_t slack;
    };
    const Case cases[] = {
        {kPi, kStemTasteRadiusSeedFactor, kTicks, 0},
        {kPi, 2.0f * kStemTasteRadiusSeedFactor, 4u * kTicks, 0},
        {seedH, seedR, kTicks, 2},  // 1 to float precision
    };
    for (const Case& c : cases) {
      Organism o = room.camper();
      SkeletonNode& p0 = *o.findNode(kCampPerceptorId);
      p0.senseConeHalfAngle = c.halfAngle;
      p0.senseConeRangeFactor = c.range;
      for (SkeletonNode& n : o.nodes) {
        const std::size_t add = static_cast<std::size_t>(kTicks) * 12u;
        n.store.insert(n.store.end(), add, kNeuronConfidenceNeutral);
        n.ledgerBirthIn += add;
      }
      std::map<std::uint32_t, std::uint64_t> sensePaid;
      std::map<std::uint32_t, std::uint64_t> spent;
      for (const SkeletonNode& n : o.nodes) {
        sensePaid[n.id] = n.tasteUpkeepPaidTotal;
        spent[n.id] = n.ledgerSpent;
      }
      const std::uint64_t heat = o.ledgerEntropy;
      Rng rng(11);
      for (int t = 0; t < kTicks; ++t) {
        stem::payUpkeep(o, room.energon, evolab::kEntropyRate, rng);
        REQUIRE(stem::ledgerImbalancedNodes(o) == 0);
      }
      const SkeletonNode& p = *o.findNode(kCampPerceptorId);
      INFO("half-angle " << c.halfAngle << " range " << c.range);
      const std::uint64_t paid = p.tasteUpkeepPaidTotal - sensePaid[p.id];
      CHECK(paid + c.slack >= c.expected);
      CHECK(paid <= c.expected + c.slack);
      CHECK(p.debtBytes == 0);
      CHECK(o.findNode(kCampActuatorId)->tasteUpkeepPaidTotal == sensePaid[kCampActuatorId]);
      std::uint64_t spentTotal = 0;
      for (const SkeletonNode& n : o.nodes) {
        spentTotal += n.ledgerSpent - spent[n.id];
      }
      CHECK(o.ledgerEntropy - heat == spentTotal);  // every unit paid is heat
    }
  }

  SECTION("an unpaid bill becomes the perceptor's debt") {
    Organism o = room.camper();
    SkeletonNode& p = *o.findNode(kCampPerceptorId);
    p.senseConeHalfAngle = kPi;
    p.senseConeRangeFactor = 2.0f * kStemTasteRadiusSeedFactor;  // 4 per tick
    p.debtBytes = 0;
    stem::spendFromCell(o, p, static_cast<std::uint32_t>(p.store.size()));
    REQUIRE(p.store.empty());
    Rng rng(5);
    stem::payUpkeep(o, room.energon, evolab::kEntropyRate, rng);
    CHECK(p.debtBytes >= kStemCellBasalCostPerTick + 4u);
    CHECK(stem::ledgerImbalancedNodes(o) == 0);
  }

  SECTION("a live run: ledger drift 0 every tick, the perceptor senses and pays") {
    Organism& o = room.camper();
    SkeletonNode& p = room.perceptor();
    const std::uint64_t before = p.tasteUpkeepPaidTotal;
    // Food in the perceptor's cone.
    const float axis = campLocomotionBodyYaw(o) + senseConeLinkTurn(p);
    const float d = 0.6f * capacity::senseConeRange(p, kCell);
    room.energon.injectBlob(makeWetSunfallBlob(p.worldX + std::sin(axis) * d,
                                               p.worldZ + std::cos(axis) * d, kChompFieldBytes,
                                               kFoodByte));
    int drifting = 0;
    int imbalanced = 0;
    int sensed = 0;
    int ticks = 0;
    for (int t = 0; t < 300 && room.camper().alive; ++t) {
      room.world.tick();
      room.energon.tick(room.world, 1.0f, kCell, kHeight);
      room.population.tick(room.world, room.energon, kCell, kHeight, 1.0f);
      const Organism* c = room.population.findById(room.camperId);
      if (c == nullptr) {
        break;
      }
      ++ticks;
      drifting += stem::organismLedgerDrift(*c) != 0 ? 1 : 0;
      imbalanced += stem::ledgerImbalancedNodes(*c);
      sensed += c->lastPerceptIntensity > 0.0f ? 1 : 0;
    }
    REQUIRE(ticks > 100);
    CHECK(drifting == 0);
    CHECK(imbalanced == 0);
    CHECK(sensed > 0);
    CHECK(room.perceptor().tasteUpkeepPaidTotal > before);
  }
}

TEST_CASE("perceptor 4: the cone genes round-trip, exactly without entropy, jittered with it",
          "[perceptor][part][gate1]") {
  using namespace evolab;
  Room room;
  Organism& parent = room.camper();
  // Distinct values per cell, so a mix-up of loci shows; the perceptor at a full disc (the
  // half-angle's upper guard).
  // Real genes held to 6 decimals, as every gene is (D121; were the raw values).
  float v = 0.1f;
  for (SkeletonNode& n : parent.nodes) {
    n.senseConeDirection = geneDecimal(v - 0.25f);
    n.senseConeHalfAngle = geneDecimal(0.3f + v);
    n.senseConeRangeFactor = geneDecimal(1.0f + v);
    v += 0.2f;
  }
  parent.findNode(kCampPerceptorId)->senseConeHalfAngle = geneDecimal(kPi);
  const Genome germline = extractGenome(parent);
  REQUIRE(germline.loci.size() == 4);
  // The direction is written in the cell's own frame (D98). The read genome may count P or C
  // from A (the spawn's rest-length jitter decides which side they hang off), so it is compared
  // as a direction of the body (it was compared to the bit).
  const GenomeFrames germFrames = genomeFrames(germline);
  for (const LocusGenes& locus : germline.loci) {
    const SkeletonNode& n = *parent.findNode(locus.locusId);
    CHECK(std::abs(engine::core::kinematics::normalizeAngle(
              localToLinkTurn(locusSocketFrame(germline, germFrames, locus.locusId),
                              locus.senseConeDirection) -
              senseConeLinkTurn(n))) <= 1.0e-5f);
    CHECK(locus.senseConeHalfAngle == n.senseConeHalfAngle);
    CHECK(locus.senseConeRangeFactor == n.senseConeRangeFactor);
  }

  SECTION("entropy off: the copy and the body built from it carry the same cone") {
    Rng rng(1);
    const Genome copy = copyGenomeWithEntropy(germline, rng, GenomeCopyRates{0.0f, 0.0f});
    REQUIRE(copy.loci.size() == germline.loci.size());
    const Organism body = buildBodyFromGenome(copy);
    for (const SkeletonNode& n : body.nodes) {
      const SkeletonNode& q = *parent.findNode(n.id);
      CHECK(n.senseConeDirection == genomeLocusGenes(copy, n.id)->senseConeDirection);
      CHECK(genomeLocusGenes(copy, n.id)->senseConeDirection ==
            genomeLocusGenes(germline, n.id)->senseConeDirection);
      CHECK(std::abs(engine::core::kinematics::normalizeAngle(senseConeLinkTurn(n) -
                                                              senseConeLinkTurn(q))) <= 1.0e-5f);
      CHECK(n.senseConeHalfAngle == q.senseConeHalfAngle);
      CHECK(n.senseConeRangeFactor == q.senseConeRangeFactor);
    }
  }

  SECTION("entropy on: direction additive, half-angle and range multiplicative, guarded") {
    const float r = chaosJitterRate(kEntropyRate);
    int varied[3] = {0, 0, 0};
    int outOfBounds = 0;
    for (int i = 0; i < 200; ++i) {
      Rng rng(static_cast<std::uint64_t>(i) + 7);
      // Read in the germline's frames (D98: a copy that re-hangs P or C re-counts it).
      const Genome c = testsupport::inSourceFrames(
          copyGenomeWithEntropy(germline, rng, GenomeCopyRates{r, 0.0f}), germline);
      REQUIRE(c.loci.size() == germline.loci.size());
      for (std::size_t k = 0; k < c.loci.size(); ++k) {
        const LocusGenes& q = c.loci[k];
        const LocusGenes& g = germline.loci[k];
        outOfBounds += std::abs(q.senseConeDirection - g.senseConeDirection) <= r + 1e-5f ? 0 : 1;
        outOfBounds += q.senseConeHalfAngle >= g.senseConeHalfAngle * (1.0f - r) - 1e-5f &&
                               q.senseConeHalfAngle <=
                                   std::min(kPi, g.senseConeHalfAngle * (1.0f + r)) + 1e-5f
                           ? 0
                           : 1;
        outOfBounds += q.senseConeRangeFactor >= g.senseConeRangeFactor * (1.0f - r) - 1e-5f &&
                               q.senseConeRangeFactor <= g.senseConeRangeFactor * (1.0f + r) + 1e-5f
                           ? 0
                           : 1;
        varied[0] += q.senseConeDirection != g.senseConeDirection ? 1 : 0;
        varied[1] += q.senseConeHalfAngle != g.senseConeHalfAngle ? 1 : 0;
        varied[2] += q.senseConeRangeFactor != g.senseConeRangeFactor ? 1 : 0;
      }
      if (i == 0) {
        // The child's bill follows its own genes.
        const Organism body = buildBodyFromGenome(c);
        const SkeletonNode* bp = body.findNode(kCampPerceptorId);
        REQUIRE(bp != nullptr);
        CHECK(capacity::senseCostPerTick(*bp) ==
              Catch::Approx(capacity::senseAreaCostPerTick(bp->senseConeRangeFactor,
                                                           bp->senseConeHalfAngle)));
      }
    }
    CHECK(outOfBounds == 0);
    CHECK(varied[0] > 700);  // 4 loci x 200 copies
    CHECK(varied[1] > 500);  // the full-disc locus is often held at pi by the guard
    CHECK(varied[2] > 700);
  }
}
