// A body's own excluded volume at the shore, and non-finite input (2026-11-28, research log
// 2026-11-28 (d)).
//
// World physics (D47): no two cells closer than one diameter, within one organism too. The shore
// (D97) stops a cell's own move at the waterline; until 2026-11-28 it stopped each cell on its
// own, with only the bones between the stops, so two cells of one body driven into a concave
// shore corner ended on one spot (seed 42, tick 2,579: a grafted computer and the perceptor at
// the same corner point). Now the body's own exclusion is solved with the shore, and a move the
// shore cannot stop without pressing two of its cells together is jammed (the body keeps its
// start shape, its root's travel clipped rigidly).
//
// Bug detection: a non-finite position or query is a bug, never physics. The engine's field and
// broad phase answer and terminate on it (and assert in a debug build); the population records
// the first non-finite cell position (tick, organism, cell, pass) instead of crashing.

#include "engine/core/collision/GridDistanceField.hpp"
#include "engine/core/collision/SpatialHash.hpp"

#include "harness/FeedbagHarness.hpp"
#include "sim/BarrenWorld.hpp"
#include "sim/CampTopology.hpp"
#include "sim/Capacities.hpp"
#include "sim/CellConstants.hpp"
#include "sim/CellPopulation.hpp"
#include "sim/Chaos.hpp"
#include "sim/CollisionRules.hpp"
#include "sim/DayCycle.hpp"
#include "sim/Energon.hpp"
#include "sim/Organism.hpp"
#include "sim/OrganismKinematicBirth.hpp"
#include "sim/ShoreBoundary.hpp"
#include "sim/SimConfig.hpp"
#include "sim/Tide.hpp"
#include "sim/WorldConstants.hpp"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <limits>
#include <optional>
#include <string>
#include <vector>

namespace {

namespace col = engine::core::collision;

constexpr float kCell = evolab::kWorldCellSize;
constexpr float kHeight = evolab::kTerrainHeightScale;
// Float rounding of a projection that ends exactly on contact or on the waterline (world units).
constexpr float kTol = 2.0e-3f;

evolab::TideConfig stillWater() {
  evolab::TideConfig tide;
  tide.amplitude = 0.0f;
  tide.periodTicks = 0.0f;
  return tide;
}

float halfExtentOf(const evolab::BarrenWorld& world) {
  return static_cast<float>(world.heightmap().resolution - 1) * kCell * 0.5f;
}

// A concave shore corner: a wet grid cell with dry land on two sides (sx along x, sz along z) and
// on the diagonal between them, and open water behind it (a wet block of `wet` cells each way).
struct Corner {
  float x = 0.0f;  // the corner cell's centre: where a circle stopped by both walls sits
  float z = 0.0f;
  float sx = 0.0f;
  float sz = 0.0f;
};

std::optional<Corner> findConcaveCorner(const evolab::BarrenWorld& world, int wet) {
  const int res = world.heightmap().resolution;
  const float half = halfExtentOf(world);
  const int signs[2] = {1, -1};
  for (int z = wet + 2; z < res - wet - 2; ++z) {
    for (int x = wet + 2; x < res - wet - 2; ++x) {
      for (const int sx : signs) {
        for (const int sz : signs) {
          if (world.isWet(x + sx, z) || world.isWet(x, z + sz) || world.isWet(x + sx, z + sz)) {
            continue;
          }
          bool ok = true;
          for (int i = 0; i < wet && ok; ++i) {
            for (int j = 0; j < wet && ok; ++j) {
              ok = world.isWet(x - i * sx, z - j * sz);
            }
          }
          if (!ok) {
            continue;
          }
          Corner corner;
          corner.x = -half + (static_cast<float>(x) + 0.5f) * kCell;
          corner.z = -half + (static_cast<float>(z) + 0.5f) * kCell;
          corner.sx = static_cast<float>(sx);
          corner.sz = static_cast<float>(sz);
          return corner;
        }
      }
    }
  }
  return std::nullopt;
}

// A gen-0 kite centred at (cx, cz), facing yaw, built as the population builds one.
evolab::Organism makeKite(const evolab::BarrenWorld& world, float cx, float cz, float yaw) {
  evolab::Rng rng = evolab::chaosSpawnRng(7, evolab::kChaosSaltCamper);
  evolab::Organism organism =
      evolab::makeCamperOrganism(1, cx, cz, 0.0f, 400, world.tickCount(),
                                 evolab::nominalBoneLength(kCell), yaw);
  organism.finalizeSpawn(evolab::kEntropyRate, rng);
  evolab::initializeArticulatedSpawnPose(organism, world, kCell, kHeight, yaw);
  float mx = 0.0f;
  float mz = 0.0f;
  for (const evolab::SkeletonNode& n : organism.nodes) {
    mx += n.worldX;
    mz += n.worldZ;
  }
  mx /= static_cast<float>(organism.nodes.size());
  mz /= static_cast<float>(organism.nodes.size());
  for (evolab::SkeletonNode& n : organism.nodes) {
    n.worldX += cx - mx;
    n.worldZ += cz - mz;
  }
  organism.tumbleRateFactor = 0.0f;
  return organism;
}

float pairDistance(const evolab::Organism& o, std::size_t i, std::size_t j) {
  return std::hypot(o.nodes[i].worldX - o.nodes[j].worldX, o.nodes[i].worldZ - o.nodes[j].worldZ);
}

float minOwnPairDistance(const evolab::Organism& o) {
  float best = std::numeric_limits<float>::infinity();
  for (std::size_t i = 0; i < o.nodes.size(); ++i) {
    for (std::size_t j = i + 1; j < o.nodes.size(); ++j) {
      best = std::min(best, pairDistance(o, i, j));
    }
  }
  return best;
}

// The headless debug world (src/app/SmokeTest.cpp: runHeadlessDebugSession) for seed 42: 60
// campers, the vents at the seed supply, one harness-fed camper.
struct DebugWorld {
  evolab::SimConfig config;
  evolab::BarrenWorld world;
  evolab::DayCycle dayCycle;
  evolab::EnergonField energon;
  evolab::CellPopulation cells;
  evolab::harness::FeedbagHarness feedbag;
  static evolab::EnergonConfig energonConfig(const evolab::SimConfig& config) {
    evolab::EnergonConfig e;
    e.maxBytes = evolab::energonByteCap(std::max(4000, config.camperCount * 100));
    return e;
  }
  DebugWorld()
      : world(config.seed, config.resolution, evolab::makeTideFromConfig(config)),
        dayCycle(static_cast<float>(evolab::kTicksPerDay)),
        energon(config.seed, energonConfig(config)) {
    cells.seedCampers(world, kCell, kHeight, config.camperCount, config.seed);
    feedbag.attachFirstCamper(cells);
  }
  void step() {
    world.tick();
    const float sun = dayCycle.sunIntensity(world.tickCount());
    energon.tick(world, kCell, kHeight);
    feedbag.supply(cells, energon, kCell, world.tickCount());
    cells.tick(world, energon, kCell, kHeight, sun);
  }
};

}  // namespace

TEST_CASE("integrity 1: the shore keeps a body's cells a diameter apart when it stops a body "
          "folding and turning into a concave corner",
          "[shore][steric][locomotion][part][gate1]") {
  evolab::SimConfig config;
  evolab::BarrenWorld world(config.seed, config.resolution, evolab::Tide(stillWater()));
  const std::optional<Corner> found = findConcaveCorner(world, 8);
  REQUIRE(found.has_value());
  const Corner corner = *found;
  evolab::ShoreBoundary shore;
  REQUIRE(shore.update(world, kCell));
  const float diameter = 2.0f * evolab::cellColliderRadius(kCell);
  const float radius = evolab::cellColliderRadius(kCell);
  // The diagonal into the corner.
  const float ux = corner.sx / std::sqrt(2.0f);
  const float uz = corner.sz / std::sqrt(2.0f);

  // The worst the shore pass did over every case, and how many it jammed.
  float worstShortfall = 0.0f;
  int cases = 0;
  int coincidences = 0;
  const std::uint64_t jamsBefore = shore.jamCount();
  for (const float yaw : {0.0f, 0.7f, 1.6f, 2.5f, -2.2f}) {
    for (const float turn : {-0.9f, -0.4f, 0.0f, 0.4f, 0.9f}) {
      for (const float travel : {1.5f, 2.5f, 3.5f, 5.0f}) {
        evolab::Organism kite = makeKite(world, corner.x - ux * 3.2f, corner.z - uz * 3.2f, yaw);
        evolab::NodeStartPose start;
        start.capture(kite);
        bool clearAtStart = true;
        for (const evolab::SkeletonNode& n : kite.nodes) {
          clearAtStart = clearAtStart && shore.field().distance({n.worldX, n.worldZ}) > radius;
        }
        REQUIRE(clearAtStart);
        // The body's own step: a turn about its centre and a travel into the corner, rigid, so
        // it keeps its cells apart (as the body step's own solve does); the shore must stop it.
        float cx = 0.0f;
        float cz = 0.0f;
        for (const evolab::SkeletonNode& n : kite.nodes) {
          cx += n.worldX / static_cast<float>(kite.nodes.size());
          cz += n.worldZ / static_cast<float>(kite.nodes.size());
        }
        const float c = std::cos(turn);
        const float s = std::sin(turn);
        for (evolab::SkeletonNode& n : kite.nodes) {
          const float lx = n.worldX - cx;
          const float lz = n.worldZ - cz;
          n.worldX = cx + lx * c + lz * s + ux * travel;
          n.worldZ = cz + lz * c - lx * s + uz * travel;
        }
        evolab::NodeStartPose moved;
        moved.capture(kite);
        evolab::resolveShoreContacts(kite, shore, start, world, kCell, kHeight);
        ++cases;
        INFO("yaw " << yaw << " turn " << turn << " travel " << travel);
        for (std::size_t i = 0; i < kite.nodes.size(); ++i) {
          const evolab::SkeletonNode& n = kite.nodes[i];
          REQUIRE(std::isfinite(n.worldX));
          REQUIRE(std::isfinite(n.worldZ));
          // The shore holds: every cell a radius off the waterline (each started clear of it).
          CHECK(shore.field().distance({n.worldX, n.worldZ}) - radius >= -kTol);
          for (std::size_t j = i + 1; j < kite.nodes.size(); ++j) {
            const float d = pairDistance(kite, i, j);
            const float allowed =
                std::min(diameter, std::hypot(moved.x[i] - moved.x[j], moved.z[i] - moved.z[j]));
            worstShortfall = std::max(worstShortfall, allowed - d);
            coincidences += d < 0.5f * diameter ? 1 : 0;
            // No pair closer than a diameter (or than the body's own step left it).
            CHECK(d >= allowed - kTol);
          }
        }
      }
    }
  }
  std::cout << "[integrity 1] corner=(" << corner.x << ", " << corner.z << ") cases=" << cases
            << " jams=" << shore.jamCount() - jamsBefore << " worstShortfall=" << worstShortfall
            << " pairsUnderHalfDiameter=" << coincidences << '\n';
  CHECK(coincidences == 0);
  CHECK(shore.jamCount() > jamsBefore);  // the corner jams some of these moves
}

TEST_CASE("integrity 2: the shore field, the sweep and the broad phase answer and terminate on "
          "non-finite input",
          "[shore][collision][engine][part][gate1]") {
#ifndef NDEBUG
  SKIP("a non-finite query asserts in a debug build (it is a caller's bug)");
#else
  std::vector<std::uint8_t> mask(400, 0u);
  for (int z = 0; z < 20; ++z) {
    for (int x = 10; x < 20; ++x) {
      mask[static_cast<std::size_t>(z * 20 + x)] = 1u;
    }
  }
  col::GridDistanceField field;
  field.build(20, 20, 0.0f, 0.0f, 1.0f, mask);
  const float nan = std::numeric_limits<float>::quiet_NaN();
  const float inf = std::numeric_limits<float>::infinity();
  const col::Vec2 bad[] = {{nan, 5.0f}, {5.0f, nan}, {nan, nan}, {inf, 5.0f}, {-inf, -inf}};
  for (const col::Vec2 p : bad) {
    const col::GridDistanceField::Sample sample = field.sample(p);
    CHECK_FALSE(std::isnan(sample.distance));
    CHECK(std::isfinite(sample.normal.x));
    CHECK(std::isfinite(sample.normal.z));
    CHECK_FALSE(std::isnan(field.distance(p)));
    (void)field.solidAt(p);
    col::FieldSweepParams params;
    params.radius = 0.5f;
    const col::FieldSweep from = col::sweepCircle(field, p, {5.0f, 5.0f}, params);
    CHECK_FALSE(from.blocked);
    const col::FieldSweep to = col::sweepCircle(field, {5.0f, 5.0f}, p, params);
    CHECK_FALSE(to.blocked);
  }
  // A point exactly on the boundary still has a normal (no recursion), away from the solid.
  const col::GridDistanceField::Sample onEdge = field.sample({10.0f, 5.5f});
  CHECK(onEdge.distance == 0.0f);
  CHECK(onEdge.normal.x < 0.0f);
  // A finite move far longer than float resolution of its own parameter still ends.
  col::FieldSweepParams params;
  params.radius = 0.5f;
  const col::FieldSweep huge = col::sweepCircle(field, {5.0f, 5.0f}, {5.0f, 4.0e7f}, params);
  CHECK(std::isfinite(huge.end.x));
  // The broad phase: a box with a NaN or infinite bound overlaps nothing, and the rest pair up.
  std::vector<col::Aabb> boxes(4);
  boxes[0] = {0.0f, 0.0f, 1.0f, 1.0f};
  boxes[1] = {0.5f, 0.5f, 1.5f, 1.5f};
  boxes[2] = {nan, 0.0f, 1.0f, 1.0f};
  boxes[3] = {0.0f, 0.0f, nan, nan};
  col::SpatialHashScratch scratch;
  const std::size_t pairs = col::findOverlappingPairs(boxes, 1.0f, scratch);
  CHECK(pairs == 1);
  REQUIRE(!scratch.pairs.empty());
  CHECK(scratch.pairs.front() == std::pair<std::uint32_t, std::uint32_t>{0u, 1u});
#endif
}

TEST_CASE("integrity 3: the population reports the first non-finite cell position (tick, "
          "organism, cell, pass) instead of crashing",
          "[steric][locomotion][part][gate1]") {
#ifndef NDEBUG
  SKIP("a non-finite query asserts in a debug build (it is a caller's bug)");
#else
  evolab::SimConfig config;
  evolab::BarrenWorld world(config.seed, config.resolution, evolab::makeTideFromConfig(config));
  evolab::EnergonConfig energonConfig;
  energonConfig.maxBytes = evolab::energonByteCap(400);
  evolab::EnergonField energon(config.seed, energonConfig);
  evolab::CellPopulation cells;
  cells.seedCampers(world, kCell, kHeight, 6, config.seed);
  cells.nonFiniteWatch().setReportToStderr(false);
  REQUIRE(cells.organisms().size() >= 2);
  for (int t = 0; t < 5; ++t) {
    world.tick();
    energon.tick(world, kCell, kHeight);
    cells.tick(world, energon, kCell, kHeight, 1.0f);
  }
  CHECK_FALSE(cells.nonFiniteWatch().first().found);
  // A bug elsewhere leaves one cell nowhere.
  const std::uint32_t victimId = cells.organisms()[1].id;
  evolab::Organism* victim = cells.findById(victimId);
  REQUIRE(victim != nullptr);
  const std::uint32_t cellId = victim->nodes.back().id;
  victim->nodes.back().worldX = std::numeric_limits<float>::quiet_NaN();
  for (int t = 0; t < 20; ++t) {
    world.tick();
    energon.tick(world, kCell, kHeight);
    cells.tick(world, energon, kCell, kHeight, 1.0f);
  }
  const evolab::NonFiniteReport& first = cells.nonFiniteWatch().first();
  REQUIRE(first.found);
  CHECK(first.tick == 6);
  CHECK(first.organismId == victimId);
  CHECK(first.nodeId == cellId);
  CHECK(std::string(first.pass) == "start of tick");
  CHECK(cells.nonFiniteWatch().eventCount() >= 1);
#endif
}

TEST_CASE("integrity 4: the seed-42 headless world runs 6,000 ticks with every cell position "
          "finite and no two cells of one body on one spot",
          "[shore][steric][law][gate3]") {
  DebugWorld w;
  const float diameter = 2.0f * evolab::cellColliderRadius(kCell);
  constexpr int kTicks = 6000;
  float minOwn = std::numeric_limits<float>::infinity();
  std::int64_t driftAbs = 0;
  int births = 0;
  for (int t = 0; t < kTicks; ++t) {
    w.step();
    births += w.cells.lastReproductionReport().births;
    driftAbs += std::abs(w.cells.energyAudit().drift());
    for (const evolab::Organism& o : w.cells.organisms()) {
      minOwn = std::min(minOwn, minOwnPairDistance(o));
    }
  }
  const evolab::NonFiniteReport& first = w.cells.nonFiniteWatch().first();
  std::cout << "[integrity 4] ticks=" << kTicks << " alive=" << w.cells.organisms().size()
            << " births=" << births << " drift=" << driftAbs
            << " minOwnCellDistance=" << minOwn << " jams=" << w.cells.shore().jamCount()
            << " nonFinite=" << w.cells.nonFiniteWatch().eventCount() << '\n';
  if (first.found) {
    FAIL("first non-finite: tick " << first.tick << " organism " << first.organismId << " cell "
                                   << first.nodeId << " after '" << first.pass << "'");
  }
  CHECK(driftAbs == 0);
  // No two cells of one body on one spot (the shore put two exactly on each other before
  // 2026-11-28). The body step can still leave a jammed body overlapping (bones last, by design
  // since 2026-11-27), so this is a bound on coincidence, not D47's full diameter.
  CHECK(minOwn > 0.1f * diameter);
}

// QA 2026-12-02: when the shore jammed a body's change of shape, the fallback moved the whole
// body by its root's travel from the tick's start to the internal solve's pose, so the body's
// own forces moved a jammed body (D159: they never do). Now a jammed body keeps its start pose
// and moves only by the external step. A kite pressed into a concave corner, then left to
// contract with no external force: on every tick the shore jams it, its drag centre (every cell
// wet: the plain mean) stays where it was. (On the other ticks the wall may stop part of a
// change of shape, D97 (4), and the body push off it: printed, not asserted.)
TEST_CASE("integrity 5: a body jammed in a concave corner is not moved by its own forces",
          "[shore][steric][locomotion][law][gate1]") {
  evolab::SimConfig config;
  evolab::BarrenWorld world(config.seed, config.resolution, evolab::Tide(stillWater()));
  const std::optional<Corner> found = findConcaveCorner(world, 8);
  REQUIRE(found.has_value());
  const Corner corner = *found;
  evolab::ShoreBoundary shore;
  REQUIRE(shore.update(world, kCell));
  const float ux = corner.sx / std::sqrt(2.0f);
  const float uz = corner.sz / std::sqrt(2.0f);
  const float half = halfExtentOf(world);
  float worstCreep = 0.0f;   // over the whole free run
  float worstJamMove = 0.0f;  // the centre's move on a tick the shore jammed the body
  std::uint64_t jams = 0;
  for (const float yaw : {0.0f, 0.7f, 1.6f, 2.5f, -2.2f}) {
    evolab::Organism kite = makeKite(world, corner.x - ux * 2.4f, corner.z - uz * 2.4f, yaw);
    kite.disableTideAdvection = true;
    evolab::Rng rng(11);
    const auto contract = [&](int t) {
      for (evolab::NeuralAxon& axon : kite.neuralAxons) {
        axon.lastBandwidthBytes = 64;
        axon.lastCarriedBytes = static_cast<std::uint32_t>((axon.id * 23 + t * 7) % 65);
      }
    };
    const auto centre = [&](float& x, float& z) {
      x = 0.0f;
      z = 0.0f;
      for (const evolab::SkeletonNode& n : kite.nodes) {
        x += n.worldX / static_cast<float>(kite.nodes.size());
        z += n.worldZ / static_cast<float>(kite.nodes.size());
      }
    };
    // Pressed into the corner (an imposed external motion), contracting.
    for (int t = 0; t < 60; ++t) {
      contract(t);
      kite.bodyDynamics.rootVelX = 0.3f * ux;
      kite.bodyDynamics.rootVelZ = 0.3f * uz;
      evolab::capacity::runLocomotion(kite, world, kCell, kHeight, half, rng, &shore);
    }
    // Then no external force: only its own.
    float x0 = 0.0f;
    float z0 = 0.0f;
    centre(x0, z0);
    const std::uint64_t jamsBefore = shore.jamCount();
    float px = x0;
    float pz = z0;
    for (int t = 60; t < 360; ++t) {
      contract(t);
      const std::uint64_t jamsAtTick = shore.jamCount();
      evolab::capacity::runLocomotion(kite, world, kCell, kHeight, half, rng, &shore);
      float x = 0.0f;
      float z = 0.0f;
      centre(x, z);
      worstCreep = std::max(worstCreep, std::hypot(x - x0, z - z0));
      if (shore.jamCount() > jamsAtTick) {
        worstJamMove = std::max(worstJamMove, std::hypot(x - px, z - pz));
      }
      px = x;
      pz = z;
    }
    jams += shore.jamCount() - jamsBefore;
  }
  std::cout << "[integrity 5] jams with no external force " << jams
            << ", worst drag-centre move on a jammed tick " << worstJamMove
            << ", worst creep over the run " << worstCreep << '\n';
  CHECK(jams > 0);  // the scenario exercises the jam fallback
  CHECK(worstJamMove < kTol);
}
