// The shore as a collision boundary (D97, 2026-11-28; claude/design/shore-collider-v1.md).
//
// World physics: the waterline is a wall that moves with the tide and only blocks. A cell's own
// move is stopped at the waterline and slides along it; the wall never displaces a cell (when
// the tide goes out over it, it is left where it is, stranded). The current acts on each wet
// cell and reaches the rest of the body through its bones; a dry cell feels none. Thrust needs
// water at the flagellum's own socket (D97 (3); fx 2026-11-30: was the actuator's cell, and the
// thrust was scaled by the body's wet share), so a half-stranded body whose flagellum is in the
// water can drag itself off, paying its stroke.

#include "engine/core/collision/GridDistanceField.hpp"

#include "sim/BarrenWorld.hpp"
#include "sim/Capacities.hpp"
#include "sim/CampTopology.hpp"
#include "sim/CellConstants.hpp"
#include "sim/CellPopulation.hpp"
#include "sim/Chaos.hpp"
#include "sim/CollisionRules.hpp"
#include "sim/DayCycle.hpp"
#include "sim/Energon.hpp"
#include "sim/Organism.hpp"
#include "sim/OrganismKinematicBirth.hpp"
#include "sim/ShoreBoundary.hpp"
#include "sim/StemPhysics.hpp"
#include "sim/SimConfig.hpp"
#include "sim/Tide.hpp"
#include "sim/TideAdvection.hpp"
#include "sim/WorldConstants.hpp"
#include "support/WorldStateHash.hpp"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <map>
#include <optional>
#include <utility>
#include <vector>

namespace {

namespace col = engine::core::collision;

constexpr float kCell = evolab::kWorldCellSize;
constexpr float kHeight = evolab::kTerrainHeightScale;
// Float rounding of a stop that ends exactly on the waterline (the sweep's tolerance and its
// bisection), world units.
constexpr float kTol = 2.0e-3f;

// --- Engine: a straight wall --------------------------------------------------------------------

// 20 x 20 unit cells from the origin, solid for x >= wallColumn.
col::GridDistanceField straightWall(int wallColumn) {
  std::vector<std::uint8_t> mask(400, 0u);
  for (int z = 0; z < 20; ++z) {
    for (int x = wallColumn; x < 20; ++x) {
      mask[static_cast<std::size_t>(z * 20 + x)] = 1u;
    }
  }
  col::GridDistanceField field;
  field.build(20, 20, 0.0f, 0.0f, 1.0f, mask);
  return field;
}

col::FieldSweepParams circle(float radius) {
  col::FieldSweepParams params;
  params.radius = radius;
  return params;
}

// --- Sim: a shoreline in a seeded world ---------------------------------------------------------

float halfExtentOf(const evolab::BarrenWorld& world) {
  return static_cast<float>(world.heightmap().resolution - 1) * kCell * 0.5f;
}

// A straight stretch of shore: wet for `wetDepth` cells on the sea side, dry for `dryDepth` on
// the land side, over `span` rows either side; the wall point and the landward direction u
// (one of the four axes) and the along-shore direction v.
struct ShoreSite {
  float wallX = 0.0f;
  float wallZ = 0.0f;
  float ux = 0.0f;
  float uz = 0.0f;
  float vx = 0.0f;
  float vz = 0.0f;
};

std::optional<ShoreSite> findStraightShore(const evolab::BarrenWorld& world, int wetDepth,
                                           int dryDepth, int span) {
  const int res = world.heightmap().resolution;
  const float half = halfExtentOf(world);
  const int dirs[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
  const int margin = std::max(wetDepth, dryDepth) + span + 2;
  for (int z = margin; z < res - margin; ++z) {
    for (int x = margin; x < res - margin; ++x) {
      for (const auto& d : dirs) {
        const int ux = d[0];
        const int uz = d[1];
        const int vx = -uz;
        const int vz = ux;
        bool ok = true;
        for (int s = -span; s <= span && ok; ++s) {
          for (int k = -wetDepth; k < dryDepth && ok; ++k) {
            const int gx = x + ux * k + vx * s;
            const int gz = z + uz * k + vz * s;
            ok = world.isWet(gx, gz) == (k < 0);
          }
        }
        if (!ok) {
          continue;
        }
        // Centres of the last wet and first dry cell; the wall is midway.
        const float cx = -half + (static_cast<float>(x) + 0.5f) * kCell;
        const float cz = -half + (static_cast<float>(z) + 0.5f) * kCell;
        ShoreSite site;
        site.ux = static_cast<float>(ux);
        site.uz = static_cast<float>(uz);
        site.vx = static_cast<float>(vx);
        site.vz = static_cast<float>(vz);
        site.wallX = cx - site.ux * 0.5f * kCell;
        site.wallZ = cz - site.uz * 0.5f * kCell;
        return site;
      }
    }
  }
  return std::nullopt;
}

evolab::TideConfig stillWater() {
  evolab::TideConfig tide;
  tide.amplitude = 0.0f;
  tide.periodTicks = 0.0f;
  return tide;
}

// A gen-0 kite centred at (cx, cz), facing yaw, built as the population builds one; tumble off
// (its turns are a draw), stores as built.
evolab::Organism makeKite(const evolab::BarrenWorld& world, float cx, float cz, float yaw,
                          std::uint32_t id = 1) {
  evolab::Rng rng = evolab::chaosSpawnRng(7, evolab::kChaosSaltCamper);
  evolab::Organism organism =
      evolab::makeCamperOrganism(id, cx, cz, 0.0f, 400, world.tickCount(),
                                 evolab::nominalBoneLength(kCell), yaw);
  organism.finalizeSpawn(evolab::kEntropyRate, rng);
  evolab::initializeArticulatedSpawnPose(organism, world, kCell, kHeight, yaw);
  // Centre the body on (cx, cz).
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

evolab::SkeletonNode& actuatorOf(evolab::Organism& organism) {
  for (evolab::SkeletonNode& n : organism.nodes) {
    if (n.neuron == evolab::NeuronType::Actuator) {
      return n;
    }
  }
  FAIL("no actuator");
  return organism.nodes.front();
}

const evolab::SkeletonNode& mouthOf(const evolab::Organism& organism) {
  return *evolab::findPrimaryMouthNode(organism);
}

float centreAlong(const evolab::Organism& organism, float ax, float az) {
  float sum = 0.0f;
  for (const evolab::SkeletonNode& n : organism.nodes) {
    sum += n.worldX * ax + n.worldZ * az;
  }
  return sum / static_cast<float>(organism.nodes.size());
}

int dryCells(const evolab::Organism& organism, const evolab::BarrenWorld& world) {
  int dry = 0;
  for (const evolab::SkeletonNode& n : organism.nodes) {
    dry += world.isWetWorld(n.worldX, n.worldZ, kCell) ? 0 : 1;
  }
  return dry;
}

// The actuator's flagellum socket (D74), read off its socket types (never a literal).
std::uint8_t flagellumSocket(const evolab::SkeletonNode& cell) {
  for (std::size_t s = 0; s < cell.socketTypes.size(); ++s) {
    if (cell.socketTypes[s] == evolab::SocketType::Flagellum) {
      return static_cast<std::uint8_t>(s);
    }
  }
  FAIL("no flagellum socket");
  return 0;
}

// One locomotion tick with `units` driven into the actuator's flagellum (D74, 2026-11-29: was a
// hand-built stroke of that many bytes). The units leave its store (topped up, so it is never
// short: these tests ask how far it goes, not how it is paid for) as work, entropy (D107), as the
// push books them; the emission phase turns them into thrust, and the body step applies it.
void locomote(evolab::Organism& organism, const evolab::BarrenWorld& world,
              const evolab::ShoreBoundary* shore, std::uint32_t units, evolab::Rng& rng) {
  evolab::SkeletonNode& actuator = actuatorOf(organism);
  if (actuator.store.size() < 200) {
    actuator.store.insert(actuator.store.end(), 200, static_cast<std::uint8_t>(128));
    actuator.ledgerBirthIn += 200;
  }
  if (units > 0) {
    evolab::EmissionParcel parcel;
    parcel.kind = evolab::EmissionKind::Flagellum;
    parcel.nodeId = actuator.id;
    parcel.socket = flagellumSocket(actuator);
    parcel.yaw = evolab::stem::socketWorldYaw(organism, actuator, parcel.socket);
    evolab::stem::socketPoint(actuator, parcel.yaw, parcel.x, parcel.z);
    parcel.work = units;
    actuator.store.erase(actuator.store.end() - static_cast<std::ptrdiff_t>(units),
                         actuator.store.end());
    actuator.ledgerAxonOut += units;
    organism.ledgerEntropy += units;
    organism.emissions.push_back(parcel);
  }
  evolab::EnergonField water(1);
  evolab::stem::releaseEmissions(organism, world, water, rng);
  evolab::capacity::runLocomotion(organism, world, kCell, kHeight, halfExtentOf(world), rng,
                                  shore);
}

// The retired stroke's 12 bytes at its efficiency (0.12) gave the push 72 units give at the
// flagellum's (0.02): the same thrust.
constexpr std::uint32_t kStroke = 72;

// How far a kite goes per stroke in open water, at steady state (the reference a wall may only
// take from).
float freeStrokeTravel(const evolab::BarrenWorld& world, float cx, float cz, float yaw) {
  evolab::Organism kite = makeKite(world, cx, cz, yaw);
  kite.disableTideAdvection = true;
  evolab::Rng rng = evolab::chaosSpawnRng(11, 1);
  float travel = 0.0f;
  for (int t = 0; t < 30; ++t) {
    const float x0 = mouthOf(kite).worldX;
    const float z0 = mouthOf(kite).worldZ;
    locomote(kite, world, nullptr, kStroke, rng);
    travel = std::max(travel, std::hypot(mouthOf(kite).worldX - x0, mouthOf(kite).worldZ - z0));
  }
  return travel;
}

}  // namespace

TEST_CASE("shore 1: a circle swimming into the shore stops at the waterline and slides, "
          "gaining nothing from it",
          "[shore][collision][engine][part][gate1]") {
  const col::GridDistanceField field = straightWall(10);
  REQUIRE(field.distance({5.0f, 5.0f}) == Catch::Approx(5.0f));
  REQUIRE(field.distance({11.5f, 5.0f}) == Catch::Approx(-1.5f));
  const float r = 0.6f;

  SECTION("one move: stopped where the circle touches, the rest slides along the wall") {
    const col::FieldSweep sweep = col::sweepCircle(field, {8.0f, 5.0f}, {11.0f, 6.0f}, circle(r));
    CHECK(sweep.blocked);
    CHECK(sweep.end.x == Catch::Approx(10.0f - r).margin(kTol));
    CHECK(sweep.end.z == Catch::Approx(6.0f).margin(kTol));  // all of the tangential part
    CHECK(sweep.normal.x == Catch::Approx(-1.0f).margin(1e-4f));
    CHECK(col::length(sweep.end - col::Vec2{8.0f, 5.0f}) <=
          col::length(col::Vec2{3.0f, 1.0f}) + 1e-5f);
  }

  SECTION("pushed into it tick after tick: it stays on the waterline, never bounces back") {
    col::Vec2 p{7.0f, 2.0f};
    const col::Vec2 push{0.3f, 0.1f};
    float tangential = 0.0f;
    for (int t = 0; t < 100; ++t) {
      const col::FieldSweep sweep = col::sweepCircle(field, p, p + push, circle(r));
      // No displacement from the boundary: never farther than the circle's own move, never
      // more of it along the wall than it asked for, never back out to sea.
      CHECK(col::length(sweep.end - p) <= col::length(push) + 1e-5f);
      CHECK(sweep.end.z - p.z <= push.z + 1e-5f);
      CHECK(sweep.end.x >= p.x - 1e-5f);
      CHECK(sweep.end.x <= 10.0f - r + kTol);
      tangential += sweep.end.z - p.z;
      p = sweep.end;
    }
    CHECK(p.x == Catch::Approx(10.0f - r).margin(kTol));
    CHECK(tangential == Catch::Approx(100.0f * push.z).margin(0.01f));
  }

  SECTION("a move that would pass through a thin spit is stopped at its near side") {
    std::vector<std::uint8_t> mask(400, 0u);
    for (int z = 0; z < 20; ++z) {
      mask[static_cast<std::size_t>(z * 20 + 10)] = 1u;  // one cell wide
    }
    col::GridDistanceField spit;
    spit.build(20, 20, 0.0f, 0.0f, 1.0f, mask);
    const col::FieldSweep sweep = col::sweepCircle(spit, {7.0f, 5.0f}, {14.0f, 5.0f}, circle(r));
    CHECK(sweep.blocked);
    CHECK(sweep.end.x == Catch::Approx(10.0f - r).margin(kTol));
  }

  SECTION("a point on the waterline itself: distance 0, the normal out of the land") {
    // On the wall the nearest feature is the point itself, so the normal comes from central
    // differences of the distance; along a straight edge both points of the along-edge
    // difference are on the wall too. Until 2026-11-28 distance() called sample(), and the two
    // recursed into each other without end there (a stack overflow).
    const col::GridDistanceField::Sample s = field.sample({10.0f, 5.5f});
    CHECK(s.distance == Catch::Approx(0.0f).margin(1e-6f));
    CHECK(s.normal.x == Catch::Approx(-1.0f).margin(1e-4f));
    CHECK(s.normal.z == Catch::Approx(0.0f).margin(1e-4f));
    CHECK(field.distance({10.0f, 5.5f}) == s.distance);
  }

  SECTION("the field only rebuilds when the mask changed") {
    col::GridDistanceField f = straightWall(10);
    std::vector<std::uint8_t> same(f.mask().begin(), f.mask().end());
    CHECK_FALSE(f.update(20, 20, 0.0f, 0.0f, 1.0f, same));
    same[0] = 1u;
    CHECK(f.update(20, 20, 0.0f, 0.0f, 1.0f, same));
  }
}

TEST_CASE("shore 2: the tide going out over a circle leaves it where it is",
          "[shore][collision][engine][part][gate1]") {
  const float r = 0.6f;
  const col::Vec2 p{9.0f, 5.0f};
  REQUIRE(straightWall(10).distance(p) - r > 0.0f);  // wet, clear of the wall at high water
  const col::GridDistanceField ebb = straightWall(8);  // the water went out past it
  REQUIRE(ebb.distance(p) < 0.0f);

  // Nothing moves it: the wall that now covers it does not push it anywhere.
  CHECK(col::sweepCircle(ebb, p, p, circle(r)).end.x == p.x);
  CHECK(col::sweepCircle(ebb, p, p, circle(r)).end.z == p.z);
  // Deeper onto land: stopped where it is.
  const col::FieldSweep deeper = col::sweepCircle(ebb, p, {9.5f, 5.0f}, circle(r));
  CHECK(deeper.blocked);
  CHECK(deeper.end.x == Catch::Approx(9.0f).margin(kTol));
  // Back toward the water: free.
  const col::FieldSweep back = col::sweepCircle(ebb, p, {8.5f, 5.0f}, circle(r));
  CHECK_FALSE(back.blocked);
  CHECK(back.end.x == 8.5f);
  // Along its own depth: free; partly deeper: only the along part.
  CHECK_FALSE(col::sweepCircle(ebb, p, {9.0f, 5.5f}, circle(r)).blocked);
  const col::FieldSweep slide = col::sweepCircle(ebb, p, {9.4f, 5.5f}, circle(r));
  CHECK(slide.end.x == Catch::Approx(9.0f).margin(kTol));
  CHECK(slide.end.z == Catch::Approx(5.5f).margin(kTol));
}

TEST_CASE("shore 3: a kite swimming at the shore stops at the waterline and slides, gaining "
          "no displacement from it",
          "[shore][locomotion][part][gate1]") {
  evolab::SimConfig config;
  evolab::BarrenWorld world(config.seed, config.resolution, evolab::Tide(stillWater()));
  const std::optional<ShoreSite> found = findStraightShore(world, 10, 3, 4);
  REQUIRE(found.has_value());
  const ShoreSite site = *found;
  evolab::ShoreBoundary shore;
  REQUIRE(shore.update(world, kCell));
  CHECK_FALSE(shore.update(world, kCell));  // still water: no rebuild

  for (const float angle : {0.0f, 0.6f}) {  // head-on, and 0.6 rad off the normal
    INFO("angle off the shore normal " << angle);
    // Heading: into the shore (u), turned toward v.
    const float hx = site.ux * std::cos(angle) + site.vx * std::sin(angle);
    const float hz = site.uz * std::cos(angle) + site.vz * std::sin(angle);
    const float yaw = std::atan2(hx, hz);
    const float cx = site.wallX - site.ux * 4.0f;
    const float cz = site.wallZ - site.uz * 4.0f;
    const float free = freeStrokeTravel(world, cx - site.ux * 6.0f, cz - site.uz * 6.0f, yaw);
    REQUIRE(free > 0.0f);

    evolab::Organism kite = makeKite(world, cx, cz, yaw);
    kite.disableTideAdvection = true;
    REQUIRE(dryCells(kite, world) == 0);
    evolab::Rng rng = evolab::chaosSpawnRng(11, 1);
    const float wallU = site.wallX * site.ux + site.wallZ * site.uz;
    const float wallV = site.wallX * site.vx + site.wallZ * site.vz;
    bool touched = false;
    float alongAfterTouch = 0.0f;
    for (int t = 0; t < 100; ++t) {
      std::vector<float> u0;
      for (const evolab::SkeletonNode& n : kite.nodes) {
        u0.push_back(n.worldX * site.ux + n.worldZ * site.uz);
      }
      const float x0 = mouthOf(kite).worldX;
      const float z0 = mouthOf(kite).worldZ;
      const float v0 = centreAlong(kite, site.vx, site.vz);
      locomote(kite, world, &shore, kStroke, rng);
      const float step = std::hypot(mouthOf(kite).worldX - x0, mouthOf(kite).worldZ - z0);
      CHECK(step <= free + kTol);  // the wall only takes motion away
      // Whether every cell is still on the straight stretch (4 rows either side of the site):
      // beyond it the shore bends, and sliding along it may lead off the stretch's normal.
      bool onStretch = true;
      for (const evolab::SkeletonNode& n : kite.nodes) {
        onStretch = onStretch && std::abs(n.worldX * site.vx + n.worldZ * site.vz - wallV) <=
                                     3.0f * kCell;
      }
      for (std::size_t i = 0; i < kite.nodes.size(); ++i) {
        const evolab::SkeletonNode& n = kite.nodes[i];
        const float u = n.worldX * site.ux + n.worldZ * site.uz;
        // Every cell stays a cell radius off the waterline, so every cell stays wet.
        CHECK(shore.field().distance({n.worldX, n.worldZ}) - evolab::cellColliderRadius(kCell) >=
              -kTol);
        CHECK(world.isWetWorld(n.worldX, n.worldZ, kCell));
        if (touched && onStretch) {
          CHECK(u >= u0[i] - 0.05f);  // no bounce off the wall
        }
      }
      const bool touching =
          mouthOf(kite).worldX * site.ux + mouthOf(kite).worldZ * site.uz >=
          wallU - evolab::cellColliderRadius(kCell) - kTol;
      if (touched) {
        alongAfterTouch += centreAlong(kite, site.vx, site.vz) - v0;
      }
      touched = touched || touching;
    }
    std::cout << "[shore 3] angle=" << angle << " freeStroke=" << free
              << " slidAfterTouch=" << alongAfterTouch << " stops=" << shore.stopCount() << '\n';
    CHECK(touched);
    CHECK(shore.stopCount() > 0);
    if (angle > 0.0f) {
      // It slides along the shore, by no more than its own along-shore push.
      INFO("slid " << alongAfterTouch);
      CHECK(alongAfterTouch > 1.0f);
    }
  }
}

TEST_CASE("shore 4: a dry actuator gives no thrust", "[shore][locomotion][part][gate1]") {
  evolab::SimConfig config;
  evolab::BarrenWorld world(config.seed, config.resolution, evolab::Tide(stillWater()));
  const std::optional<ShoreSite> found = findStraightShore(world, 10, 3, 4);
  REQUIRE(found.has_value());
  const ShoreSite site = *found;
  evolab::ShoreBoundary shore;
  shore.update(world, kCell);
  // Facing the sea with its tail (the actuator) on land.
  const float yaw = std::atan2(-site.ux, -site.uz);
  evolab::Organism kite =
      makeKite(world, site.wallX - site.ux * 0.3f, site.wallZ - site.uz * 0.3f, yaw);
  kite.disableTideAdvection = true;
  const evolab::SkeletonNode& actuator = actuatorOf(kite);
  REQUIRE_FALSE(world.isWetWorld(actuator.worldX, actuator.worldZ, kCell));
  REQUIRE(world.isWetWorld(mouthOf(kite).worldX, mouthOf(kite).worldZ, kCell));
  evolab::Rng rng = evolab::chaosSpawnRng(11, 1);
  std::vector<std::pair<float, float>> before;
  for (const evolab::SkeletonNode& n : kite.nodes) {
    before.emplace_back(n.worldX, n.worldZ);
  }
  locomote(kite, world, &shore, kStroke, rng);
  for (int t = 0; t < 50; ++t) {
    locomote(kite, world, &shore, kStroke, rng);
    CHECK_FALSE(kite.lastStrokePaid);
    CHECK_FALSE(kite.lastInWater);
    // A dry flagellum still spends what it is driven (D74, D107: work, entropy), with no thrust
    // (was: a dry stroke spent nothing).
    CHECK(kite.lastFlagellumUnits == kStroke);
    CHECK(kite.lastThrustImpulse == 0.0f);
    CHECK(kite.queuedImpulses.empty());
  }
  for (std::size_t i = 0; i < kite.nodes.size(); ++i) {
    CHECK(std::hypot(kite.nodes[i].worldX - before[i].first,
                     kite.nodes[i].worldZ - before[i].second) < 1e-3f);
  }
}

TEST_CASE("shore 5: a half-stranded kite drags itself off with its wet cells, at a cost",
          "[shore][locomotion][part][gate1]") {
  evolab::SimConfig config;
  evolab::BarrenWorld world(config.seed, config.resolution, evolab::Tide(stillWater()));
  const std::optional<ShoreSite> found = findStraightShore(world, 10, 3, 4);
  REQUIRE(found.has_value());
  const ShoreSite site = *found;
  evolab::ShoreBoundary shore;
  shore.update(world, kCell);
  // Along the shore, turned 0.45 rad out to sea; one side cell on land.
  const float out = 0.45f;
  const float hx = site.vx * std::cos(out) - site.ux * std::sin(out);
  const float hz = site.vz * std::cos(out) - site.uz * std::sin(out);
  const float yaw = std::atan2(hx, hz);
  const float free = freeStrokeTravel(world, site.wallX - site.ux * 8.0f,
                                      site.wallZ - site.uz * 8.0f, yaw);
  // Its flagellum's socket in the water (D97 (3): thrust only from a wet socket; fx 2026-11-30: was
  // the actuator's centre, at 0.6 from the wall, where the socket itself was on land): the
  // nearest spot out from 0.6 with one cell on land and the socket wet.
  const auto socketWet = [&](evolab::Organism& o) {
    evolab::SkeletonNode& a = actuatorOf(o);
    const std::uint8_t s = flagellumSocket(a);
    float x = 0.0f;
    float z = 0.0f;
    evolab::stem::socketPoint(a, evolab::stem::socketWorldYaw(o, a, s), x, z);
    return world.isWetWorld(x, z, kCell);
  };
  float back = 0.6f;
  evolab::Organism kite =
      makeKite(world, site.wallX - site.ux * back, site.wallZ - site.uz * back, yaw);
  while (back < 1.2f && !(dryCells(kite, world) == 1 && socketWet(kite))) {
    back += 0.02f;
    kite = makeKite(world, site.wallX - site.ux * back, site.wallZ - site.uz * back, yaw);
  }
  INFO("back " << back);
  REQUIRE(dryCells(kite, world) == 1);
  REQUIRE(socketWet(kite));
  REQUIRE(world.isWetWorld(actuatorOf(kite).worldX, actuatorOf(kite).worldZ, kCell));
  kite.disableTideAdvection = true;
  std::size_t dryIndex = 0;
  for (std::size_t i = 0; i < kite.nodes.size(); ++i) {
    if (!world.isWetWorld(kite.nodes[i].worldX, kite.nodes[i].worldZ, kCell)) {
      dryIndex = i;
    }
  }
  float worstShare = 0.0f;
  evolab::Rng rng = evolab::chaosSpawnRng(11, 1);
  int ticksHalfStranded = 0;
  int freedAt = -1;
  float dryU = kite.nodes[dryIndex].worldX * site.ux + kite.nodes[dryIndex].worldZ * site.uz;
  for (int t = 0; t < 300 && freedAt < 0; ++t) {
    const int dry = dryCells(kite, world);
    const float x0 = mouthOf(kite).worldX;
    const float z0 = mouthOf(kite).worldZ;
    locomote(kite, world, &shore, kStroke, rng);
    const float step = std::hypot(mouthOf(kite).worldX - x0, mouthOf(kite).worldZ - z0);
    if (dry == 1) {
      ++ticksHalfStranded;
      // No gain from the shore: the same stroke goes no farther than in open water. (fx 2026-11-30:
      // was "goes only the wet share as far", step <= 0.75 x free, the wet-share glide of the
      // flagellum's thrust, which D97 (3) does not have; QA 2026-11-29 minor 2.)
      worstShare = std::max(worstShare, step / free);
      CHECK(step <= free + kTol);
      CHECK(kite.lastStrokePaid == socketWet(kite));
    }
    // The dry cell is dragged by the bones, never deeper onto land.
    const evolab::SkeletonNode& d = kite.nodes[dryIndex];
    const float u = d.worldX * site.ux + d.worldZ * site.uz;
    CHECK(u <= dryU + kTol);
    dryU = std::min(dryU, u);
    if (dryCells(kite, world) == 0) {
      freedAt = t;
    }
  }
  std::cout << "[shore 5] halfStrandedTicks=" << ticksHalfStranded << " freedAt=" << freedAt
            << " freeStroke=" << free << " back=" << back << " maxStepShare=" << worstShare
            << '\n';
  CHECK(ticksHalfStranded > 0);
  CHECK(freedAt >= 0);  // it pulled itself off
}

TEST_CASE("shore 6: the tide going out over a still kite leaves it where it is; a rising tide "
          "floats it",
          "[shore][tide][locomotion][part][gate1]") {
  evolab::SimConfig config;
  evolab::BarrenWorld world(config.seed, config.resolution, evolab::makeTideFromConfig(config));
  const float period = world.tide().config().periodTicks;
  // From high slack, the ebb: find a wet spot that dries within the ebb.
  while (static_cast<float>(world.tickCount()) < period * 0.25f) {
    world.tick();
  }
  evolab::ShoreBoundary shore;
  shore.update(world, kCell);
  const int res = world.heightmap().resolution;
  const float half = halfExtentOf(world);
  const float lowLevel = world.tide().minLevel();
  std::optional<std::pair<float, float>> spot;
  for (int z = 8; z < res - 8 && !spot; ++z) {
    for (int x = 8; x < res - 8 && !spot; ++x) {
      bool ok = true;
      for (int dz = -2; dz <= 2 && ok; ++dz) {
        for (int dx = -2; dx <= 2 && ok; ++dx) {
          const float h = world.heightAt(x + dx, z + dz);
          // Draining to the sea (no basin, so never impounded), and dry at low water.
          ok = world.isWet(x + dx, z + dz) && h > lowLevel + 1.0f &&
               world.spillHeightAt(x + dx, z + dz) <= h + 1.0e-4f;
        }
      }
      if (ok) {
        spot = std::make_pair(-half + (static_cast<float>(x) + 0.5f) * kCell,
                              -half + (static_cast<float>(z) + 0.5f) * kCell);
      }
    }
  }
  REQUIRE(spot.has_value());
  evolab::Organism kite = makeKite(world, spot->first, spot->second, 0.3f);
  kite.disableTideAdvection = true;  // part one: no current, only the wall moving over it
  REQUIRE(dryCells(kite, world) == 0);
  std::vector<std::pair<float, float>> before;
  for (const evolab::SkeletonNode& n : kite.nodes) {
    before.emplace_back(n.worldX, n.worldZ);
  }
  evolab::Rng rng = evolab::chaosSpawnRng(11, 1);
  int strandedAt = -1;
  int t = 0;
  for (; static_cast<float>(world.tickCount()) < period * 0.75f; ++t) {
    world.tick();
    shore.update(world, kCell);
    locomote(kite, world, &shore, 0, rng);
    if (strandedAt < 0 && dryCells(kite, world) == static_cast<int>(kite.nodes.size())) {
      strandedAt = t;
    }
  }
  REQUIRE(strandedAt >= 0);
  CHECK(shore.rebuildCount() > 1);
  for (std::size_t i = 0; i < kite.nodes.size(); ++i) {
    CHECK(kite.nodes[i].worldX == Catch::Approx(before[i].first).margin(1e-4f));
    CHECK(kite.nodes[i].worldZ == Catch::Approx(before[i].second).margin(1e-4f));
  }

  // Part two: the current on, through the flood. While every cell is dry nothing moves it;
  // once the water is back over it, the current carries it.
  kite.disableTideAdvection = false;
  float movedWhileDry = 0.0f;
  float movedWhileWet = 0.0f;
  int wetTicks = 0;
  for (; static_cast<float>(world.tickCount()) < period * 1.25f; ++t) {
    world.tick();
    shore.update(world, kCell);
    const int dry = dryCells(kite, world);
    const float x0 = kite.nodes[0].worldX;
    const float z0 = kite.nodes[0].worldZ;
    locomote(kite, world, &shore, 0, rng);
    const float moved = std::hypot(kite.nodes[0].worldX - x0, kite.nodes[0].worldZ - z0);
    if (dry == static_cast<int>(kite.nodes.size())) {
      movedWhileDry += moved;
    } else if (dry == 0) {
      movedWhileWet += moved;
      ++wetTicks;
    }
  }
  std::cout << "[shore 6] strandedAt=" << strandedAt << " movedWhileDry=" << movedWhileDry
            << " wetTicks=" << wetTicks << " movedWhileWet=" << movedWhileWet << '\n';
  CHECK(movedWhileDry < 1e-3f);
  CHECK(wetTicks > 0);
  CHECK(movedWhileWet > 0.5f);  // afloat: the flood carries it
  CHECK(dryCells(kite, world) == 0);
}

TEST_CASE("shore 7: the ebb carries a wet kite seaward through its bones, and every cell with it",
          "[shore][tide][locomotion][part][gate1]") {
  evolab::SimConfig config;
  evolab::BarrenWorld world(config.seed, config.resolution, evolab::makeTideFromConfig(config));
  const float period = world.tide().config().periodTicks;
  // To the strongest ebb.
  while (static_cast<float>(world.tickCount()) < period * 0.5f) {
    world.tick();
  }
  REQUIRE(world.waterLevelDelta() < 0.0f);
  evolab::ShoreBoundary shore;
  shore.update(world, kCell);
  const float half = halfExtentOf(world);
  const int res = world.heightmap().resolution;
  std::optional<std::pair<float, float>> spot;
  for (int z = 8; z < res - 8 && !spot; ++z) {
    for (int x = 8; x < res - 8 && !spot; ++x) {
      bool ok = true;
      for (int dz = -2; dz <= 2 && ok; ++dz) {
        for (int dx = -2; dx <= 2 && ok; ++dx) {
          ok = world.isWet(x + dx, z + dz) && world.isHydraulicallyConnected(x + dx, z + dz);
        }
      }
      if (!ok) {
        continue;
      }
      const float wx = -half + (static_cast<float>(x) + 0.5f) * kCell;
      const float wz = -half + (static_cast<float>(z) + 0.5f) * kCell;
      if (evolab::shoreAdvection(world, wx, wz, kCell, half).active) {
        spot = std::make_pair(wx, wz);
      }
    }
  }
  REQUIRE(spot.has_value());
  const evolab::AdvectionVelocity flow =
      evolab::shoreAdvection(world, spot->first, spot->second, kCell, half);
  evolab::Organism kite = makeKite(world, spot->first, spot->second, 1.1f);
  REQUIRE(dryCells(kite, world) == 0);
  std::vector<std::pair<float, float>> before;
  for (const evolab::SkeletonNode& n : kite.nodes) {
    before.emplace_back(n.worldX, n.worldZ);
  }
  const float depth0 = world.depthAtWorld(spot->first, spot->second, kCell);
  evolab::Rng rng = evolab::chaosSpawnRng(11, 1);
  for (int t = 0; t < 10; ++t) {
    world.tick();
    shore.update(world, kCell);
    locomote(kite, world, &shore, 0, rng);
  }
  const float fx = flow.vx / std::hypot(flow.vx, flow.vz);
  const float fz = flow.vz / std::hypot(flow.vx, flow.vz);
  for (std::size_t i = 0; i < kite.nodes.size(); ++i) {
    const float along = (kite.nodes[i].worldX - before[i].first) * fx +
                        (kite.nodes[i].worldZ - before[i].second) * fz;
    INFO("cell " << i << " carried " << along);
    CHECK(along > 0.1f);
  }
  // The bones held: every pair at its rest length.
  for (const evolab::SkeletonLink& link : kite.bonePairs()) {
    const evolab::SkeletonNode* a = kite.findNode(link.parentNodeId);
    const evolab::SkeletonNode* b = kite.findNode(link.childNodeId);
    CHECK(std::hypot(b->worldX - a->worldX, b->worldZ - a->worldZ) ==
          Catch::Approx(link.restLength).margin(0.05f));
  }
  std::cout << "[shore 7] depth at start " << depth0 << " at the kite's centre now "
            << world.depthAtWorld(kite.nodes[0].worldX, kite.nodes[0].worldZ, kCell) << '\n';
}

TEST_CASE("shore 8: a world with the shore: ledger drift 0 every tick, the same seed twice gives "
          "the same world, and the shore stops cells",
          "[shore][law][gate3]") {
  struct World {
    evolab::SimConfig config;
    evolab::BarrenWorld world;
    evolab::DayCycle dayCycle;
    evolab::EnergonField energon;
    evolab::CellPopulation cells;
    static evolab::EnergonConfig energonConfig() {
      evolab::EnergonConfig e;
      e.supply = evolab::kSupplySeed;
      e.maxBytes = evolab::energonByteCap(4000);
      return e;
    }
    World()
        : world(config.seed, config.resolution, evolab::makeTideFromConfig(config)),
          dayCycle(static_cast<float>(evolab::kTicksPerDay)),
          energon(config.seed, energonConfig()) {
      cells.seedCampers(world, kCell, kHeight, 24, config.seed);
    }
    void step() {
      world.tick();
      const float sun = dayCycle.sunIntensity(world.tickCount());
      energon.tick(world, kCell, kHeight);
      cells.tick(world, energon, kCell, kHeight, sun);
    }
  };
  World a;
  World b;
  std::int64_t driftAbs = 0;
  int diverged = 0;
  constexpr int kTicks = 1500;
  for (int t = 0; t < kTicks; ++t) {
    a.step();
    b.step();
    driftAbs += std::abs(a.cells.energyAudit().drift());
    if (t % 10 == 9 || t == kTicks - 1) {
      diverged += evolab::testsupport::worldStateHash(a.cells, a.energon) ==
                          evolab::testsupport::worldStateHash(b.cells, b.energon)
                      ? 0
                      : 1;
    }
  }
  std::cout << "[shore 8] ticks=" << kTicks << " stops=" << a.cells.shore().stopCount()
            << " rebuilds=" << a.cells.shore().rebuildCount()
            << " alive=" << a.cells.liveCamperCount() << " drift=" << driftAbs
            << " diverged=" << diverged << '\n';
  CHECK(driftAbs == 0);
  CHECK(diverged == 0);
  CHECK(a.cells.shore().stopCount() > 0);
}

TEST_CASE("shore 9: a shove into the shore is clipped the same whatever the order of the body's "
          "cells",
          "[shore][collision][order][part][gate1]") {
  // Kites a little off the shore at sites along the coast (straight stretches, corners and bays
  // alike), shoved rigidly (as the cross-body pass shoves them) part way onto land, head-on and
  // at two slants. The clip is run on each kite as built and on the same kite with its cells (and
  // start pose) in reverse order: every cell, found by its id, must end at the same place to the
  // bit (2026-11-28, the clip made simultaneous: every cell judged against the same move, the
  // strictest allowance taken). The shove is rigid (every cell moved by one vector) and takes no
  // cell deeper onto land than it started.
  evolab::SimConfig config;
  evolab::BarrenWorld world(config.seed, config.resolution, evolab::Tide(stillWater()));
  evolab::ShoreBoundary shore;
  REQUIRE(shore.update(world, kCell));
  const float radius = evolab::cellColliderRadius(kCell);
  const int res = world.heightmap().resolution;
  const float half = halfExtentOf(world);

  using Pose = std::map<std::uint32_t, std::pair<float, float>>;
  const auto clip = [&](const evolab::Organism& built, col::Vec2 shove, bool reverseCells,
                        bool& clipped) {
    evolab::Organism kite = built;
    if (reverseCells) {
      std::reverse(kite.nodes.begin(), kite.nodes.end());
    }
    evolab::NodeStartPose start;
    start.capture(kite);
    for (evolab::SkeletonNode& n : kite.nodes) {
      n.worldX += shove.x;
      n.worldZ += shove.z;
    }
    clipped = evolab::clipRigidMoveAtShore(kite, shore, start, shove, world, kCell, kHeight);
    Pose pose;
    for (std::size_t i = 0; i < kite.nodes.size(); ++i) {
      const evolab::SkeletonNode& n = kite.nodes[i];
      pose[n.id] = {n.worldX, n.worldZ};
      // No cell deeper onto land than it started (a cell radius off the waterline, or where it
      // was if it started closer).
      const float before = shore.field().distance({start.x[i], start.z[i]}) - radius;
      CHECK(shore.field().distance({n.worldX, n.worldZ}) - radius >=
            std::min(0.0f, before) - kTol);
      CHECK(n.worldX - start.x[i] ==
            Catch::Approx(kite.nodes[0].worldX - start.x[0]).margin(1.0e-5));
      CHECK(n.worldZ - start.z[i] ==
            Catch::Approx(kite.nodes[0].worldZ - start.z[0]).margin(1.0e-5));
    }
    return pose;
  };

  // Coast sites: a wet grid cell with a dry neighbour (the landward direction u), every 7th
  // found, up to 40, each with a kite 2.4 off the wall wholly in the water.
  const int dirs[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
  int found = 0;
  int sites = 0;
  int cases = 0;
  int clippedCases = 0;
  int same = 0;
  for (int z = 4; z < res - 4 && sites < 40; ++z) {
    for (int x = 4; x < res - 4 && sites < 40; ++x) {
      if (!world.isWet(x, z)) {
        continue;
      }
      int land = -1;
      for (int d = 0; d < 4 && land < 0; ++d) {
        land = world.isWet(x + dirs[d][0], z + dirs[d][1]) ? -1 : d;
      }
      if (land < 0 || found++ % 7 != 0) {
        continue;
      }
      const float ux = static_cast<float>(dirs[land][0]);
      const float uz = static_cast<float>(dirs[land][1]);
      const float wallX = -half + (static_cast<float>(x) + 0.5f + 0.5f * ux) * kCell;
      const float wallZ = -half + (static_cast<float>(z) + 0.5f + 0.5f * uz) * kCell;
      const float yaw = std::atan2(ux, uz) + 0.4f;  // the kite turned off the shove
      const evolab::Organism built = makeKite(world, wallX - ux * 2.4f, wallZ - uz * 2.4f, yaw);
      if (dryCells(built, world) != 0) {
        continue;
      }
      ++sites;
      for (const float angle : {0.0f, 0.5f, -1.0f}) {
        const float hx = ux * std::cos(angle) - uz * std::sin(angle);
        const float hz = uz * std::cos(angle) + ux * std::sin(angle);
        const col::Vec2 shove{hx * 2.5f, hz * 2.5f};
        bool clippedBuilt = false;
        bool clippedReversed = false;
        const Pose asBuilt = clip(built, shove, false, clippedBuilt);
        const Pose reversed = clip(built, shove, true, clippedReversed);
        ++cases;
        clippedCases += clippedBuilt ? 1 : 0;
        CHECK(clippedBuilt == clippedReversed);
        same += asBuilt == reversed ? 1 : 0;
      }
    }
  }
  std::cout << "[shore 9] sites=" << sites << " cases=" << cases << " clipped=" << clippedCases
            << " same=" << same << '\n';
  CHECK(sites >= 20);
  CHECK(clippedCases >= cases / 2);  // the shoves reach the shore
  CHECK(same == cases);
}

TEST_CASE("shore 10: the shore stops a swimming body as a whole (D159, D97 (4)): at real speeds "
          "no bone leaves its rest, the body never folds through itself, no cell goes deeper "
          "onto land, and the wall gives no motion",
          "[shore][locomotion][part][gate1]") {
  // Kites swimming at the coast at sites along it (straight stretches, corners and bays alike),
  // head-on and at two slants, at about the gen-0 flagellum's top drive (11 units a tick, level
  // 63) and at kStroke (72, far above what an actuator can pay). The body's rigid move is stopped
  // at its first cell's contact and the rest slides; its change of shape (none here: no fibre
  // carries energy) is all that is stopped cell by cell. Until 2026-12-01 every cell was stopped
  // on its own, and a fast kite folded through itself at the waterline (a mirror flip).
  evolab::SimConfig config;
  evolab::BarrenWorld world(config.seed, config.resolution, evolab::Tide(stillWater()));
  evolab::ShoreBoundary shore;
  REQUIRE(shore.update(world, kCell));
  const float radius = evolab::cellColliderRadius(kCell);
  const int res = world.heightmap().resolution;
  const float half = halfExtentOf(world);
  // Which way round the diamond is (mouth, perceptor, computer): the sign of its area.
  const auto handedness = [](const evolab::Organism& o) {
    const evolab::SkeletonNode* m = nullptr;
    const evolab::SkeletonNode* p = nullptr;
    const evolab::SkeletonNode* c = nullptr;
    for (const evolab::SkeletonNode& n : o.nodes) {
      m = n.neuron == evolab::NeuronType::Mouth ? &n : m;
      p = n.neuron == evolab::NeuronType::Perceptor ? &n : p;
      c = n.neuron == evolab::NeuronType::Computer ? &n : c;
    }
    const float cross = (p->worldX - m->worldX) * (c->worldZ - m->worldZ) -
                        (p->worldZ - m->worldZ) * (c->worldX - m->worldX);
    return cross > 0.0f ? 1 : -1;
  };
  const int dirs[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
  int found = 0;
  int sites = 0;
  int touchedRuns = 0;
  float worstBone = 0.0f;
  float worstDepth = 0.0f;
  float worstGain = 0.0f;
  float closestCells = 1.0e9f;
  int flips = 0;
  for (int z = 4; z < res - 4 && sites < 12; ++z) {
    for (int x = 4; x < res - 4 && sites < 12; ++x) {
      if (!world.isWet(x, z)) {
        continue;
      }
      int land = -1;
      for (int d = 0; d < 4 && land < 0; ++d) {
        land = world.isWet(x + dirs[d][0], z + dirs[d][1]) ? -1 : d;
      }
      if (land < 0 || found++ % 23 != 0) {
        continue;
      }
      const float ux = static_cast<float>(dirs[land][0]);
      const float uz = static_cast<float>(dirs[land][1]);
      const float wallX = -half + (static_cast<float>(x) + 0.5f + 0.5f * ux) * kCell;
      const float wallZ = -half + (static_cast<float>(z) + 0.5f + 0.5f * uz) * kCell;
      bool siteUsed = false;
      for (const float angle : {0.0f, 0.6f, -1.0f}) {
        const float hx = ux * std::cos(angle) - uz * std::sin(angle);
        const float hz = uz * std::cos(angle) + ux * std::sin(angle);
        const float yaw = std::atan2(hx, hz);
        const evolab::Organism built = makeKite(world, wallX - ux * 3.0f, wallZ - uz * 3.0f, yaw);
        if (dryCells(built, world) != 0) {
          continue;
        }
        siteUsed = true;
        for (const std::uint32_t units : {11u, kStroke}) {
          INFO("site " << x << "," << z << " angle " << angle << " units " << units);
          evolab::Organism kite = built;
          kite.disableTideAdvection = true;
          // The free stroke: the same push in open water (overdamped: the same every tick).
          evolab::Organism freeKite = built;
          freeKite.disableTideAdvection = true;
          evolab::Rng freeRng = evolab::chaosSpawnRng(11, 1);
          float free = 0.0f;
          for (int t = 0; t < 3; ++t) {
            const evolab::Organism was = freeKite;
            locomote(freeKite, world, nullptr, units, freeRng);
            for (std::size_t i = 0; i < freeKite.nodes.size(); ++i) {
              free = std::max(free, std::hypot(freeKite.nodes[i].worldX - was.nodes[i].worldX,
                                               freeKite.nodes[i].worldZ - was.nodes[i].worldZ));
            }
          }
          const int hand = handedness(kite);
          evolab::Rng rng = evolab::chaosSpawnRng(11, 1);
          const std::uint64_t stops0 = shore.stopCount();
          for (int t = 0; t < 40; ++t) {
            std::vector<float> floor;
            for (const evolab::SkeletonNode& n : kite.nodes) {
              floor.push_back(std::min(0.0f, shore.field().distance({n.worldX, n.worldZ}) - radius));
            }
            float maxStep = 0.0f;
            std::vector<std::pair<float, float>> before;
            for (const evolab::SkeletonNode& n : kite.nodes) {
              before.emplace_back(n.worldX, n.worldZ);
            }
            locomote(kite, world, &shore, units, rng);
            for (std::size_t i = 0; i < kite.nodes.size(); ++i) {
              const evolab::SkeletonNode& n = kite.nodes[i];
              maxStep = std::max(maxStep, std::hypot(n.worldX - before[i].first,
                                                     n.worldZ - before[i].second));
              worstDepth = std::max(
                  worstDepth, floor[i] - (shore.field().distance({n.worldX, n.worldZ}) - radius));
              for (std::size_t j = i + 1; j < kite.nodes.size(); ++j) {
                closestCells = std::min(closestCells,
                                        std::hypot(n.worldX - kite.nodes[j].worldX,
                                                   n.worldZ - kite.nodes[j].worldZ));
              }
            }
            // The wall gives no motion: no cell goes farther than the free stroke takes one.
            worstGain = std::max(worstGain, maxStep - free);
            for (const evolab::SkeletonLink& bone : kite.bonePairs()) {
              const evolab::SkeletonNode* a = kite.findNode(bone.parentNodeId);
              const evolab::SkeletonNode* b = kite.findNode(bone.childNodeId);
              worstBone = std::max(worstBone, std::abs(std::hypot(a->worldX - b->worldX,
                                                                  a->worldZ - b->worldZ) -
                                                       bone.restLength));
            }
            flips += handedness(kite) != hand ? 1 : 0;
          }
          touchedRuns += shore.stopCount() > stops0 ? 1 : 0;
        }
      }
      sites += siteUsed ? 1 : 0;
    }
  }
  std::cout << "[shore 10] sites=" << sites << " touchedRuns=" << touchedRuns
            << " worstBone=" << worstBone << " worstDepth=" << worstDepth
            << " closestCells=" << closestCells << " flips=" << flips
            << " worstGain=" << worstGain << '\n';
  CHECK(sites >= 8);
  CHECK(touchedRuns >= sites);  // the kites reach the shore
  CHECK(worstBone < 1.0e-3f);   // the body is stopped whole: no bone pulled off its rest
  CHECK(flips == 0);            // never folds through itself
  CHECK(worstDepth < kTol);     // no cell deeper onto land than it was
  CHECK(closestCells >= 2.0f * radius - kTol);
  CHECK(worstGain < kTol);
}
