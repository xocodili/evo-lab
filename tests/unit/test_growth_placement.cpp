// Growth placement (2026-11-27, review blocker B1 "grown bodies tear", approved by Paul).
//
// The build plan says where things grow and a cell's routing says where energy goes; a spot only
// counts as somewhere a cell can grow if there is physical room there, and room is decided by the
// collision physics (sim/GrowthPlacement.hpp): no new rule, no new constant. With that:
//   - an empty socket with no room is not available: a drive there moves no energy and fills no
//     sac, and no placenta is built there;
//   - the placenta and every cell a placenta builds sit at least a diameter from every other cell,
//     and the bones hold their rest length through gestation and birth (the exclusion no longer
//     stretches bones: engine BodyCollision.hpp);
//   - a graft seats its cell where the stub runs, away from the toucher, with room, and nothing
//     jumps;
//   - a change of the bone graph (graft, build step, prune) re-measures the joint state from the
//     pose, so the body's shape does not jump;
//   - a build step whose spot is blocked waits, and builds once the spot clears.

#include "support/BudProgram.hpp"
#include "harness/FeedbagHarness.hpp"
#include "sim/AxonBones.hpp"
#include "sim/BarrenWorld.hpp"
#include "sim/BuildProgram.hpp"
#include "sim/CampTopology.hpp"
#include "sim/CellConstants.hpp"
#include "sim/CellPopulation.hpp"
#include "sim/Chaos.hpp"
#include "sim/CollisionRules.hpp"
#include "sim/Energon.hpp"
#include "sim/GrowthPlacement.hpp"
#include "sim/NeuralAxon.hpp"
#include "sim/NeuronStem.hpp"
#include "sim/OrganismHgt.hpp"
#include "sim/OrganismKinematicBirth.hpp"
#include "sim/OrganismParthenogenesis.hpp"
#include "sim/SimConfig.hpp"
#include "sim/StemPhysics.hpp"
#include "sim/Tide.hpp"
#include "sim/WorldBinding.hpp"
#include "sim/WorldConstants.hpp"
#include "support/GenomeDerived.hpp"

#include "engine/core/kinematics/Math.hpp"
#include "support/BuildProvision.hpp"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <map>
#include <optional>
#include <vector>

namespace {

using evolab::NeuronType;
using evolab::RegisterTemplate;

constexpr float kCell = evolab::kWorldCellSize;
constexpr float kHeight = evolab::kTerrainHeightScale;
constexpr float kDiameter = kCell;  // two cells may not be closer, centre to centre
// Contact, give or take float rounding (CollisionRules.hpp kContactTouchTolerance).
constexpr float kTouch = evolab::kContactTouchTolerance;
// Bones "at rest length": the bone tolerance the steric tests use (steric 1, steric 7).
constexpr float kBoneTolerance = 0.05f;
// The largest per-tick change of any pairwise cell distance a graft or a build step may leave. The
// joint state is re-measured from the pose and the new cell is seated where its bone puts it, so
// the change itself moves nothing and what is left is the body's own motion in one tick: a few
// hundredths (a quiet gen-0 camper in the clean room: ~0.001; world runs, quiet ticks: under
// 0.16). Before the fix the review measured 1.9-4.3 on such ticks.
constexpr float kShapeJumpBound = 0.1f;
// A prune can also hand a muscle a new joint: the tree is rebuilt, and a bundle that bent the old
// joint now drives the new one toward its own target in the next PD step (up to the flex limit,
// 0.38 rad, on a 1.27 bone: 0.48). That is the muscle's physics, not a tear; the bound is the
// review's tear threshold, 0.5 (measured: 0.35 on the first tick, then a few hundredths, with or
// without the joint-state re-measure: here the old state's angles are all small).
constexpr float kPruneJumpBound = 0.5f;
constexpr std::uint32_t P = evolab::kCampPerceptorId;
constexpr std::uint32_t M = evolab::kCampMouthId;
constexpr std::uint32_t C = evolab::kCampComputerId;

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

float clearanceRadius(const evolab::BarrenWorld& world, float x, float z) {
  const int res = world.heightmap().resolution;
  const float half = static_cast<float>(res - 1) * kCell * 0.5f;
  float minHit = 1.0e9f;
  for (int i = 0; i < 32; ++i) {
    const float angle = static_cast<float>(i) * 6.2831853f / 32.0f;
    for (float r = kCell * 0.5f; r < 40.0f; r += kCell * 0.5f) {
      const float px = x + std::sin(angle) * r;
      const float pz = z + std::cos(angle) * r;
      if (std::abs(px) > half || std::abs(pz) > half || !world.isWetWorld(px, pz, kCell)) {
        minHit = std::min(minHit, r);
        break;
      }
    }
  }
  return minHit;
}

// The clean room: one fed camper in still water, no sunfall, at the wettest spot.
struct Room {
  evolab::SimConfig config;
  evolab::BarrenWorld world;
  evolab::EnergonField energon;
  evolab::CellPopulation population;
  evolab::harness::FeedbagHarness feedbag;
  std::uint32_t camperId = 0;

  Room()
      : world(config.seed, config.resolution, evolab::Tide(stillWater())),
        energon(42, noSunfall()) {
    const int res = world.heightmap().resolution;
    const float half = static_cast<float>(res - 1) * kCell * 0.5f;
    float bestClear = 0.0f;
    float bestX = 0.0f;
    float bestZ = 0.0f;
    for (float x = -half; x <= half; x += kCell) {
      for (float z = -half; z <= half; z += kCell) {
        if (!world.isWetWorld(x, z, kCell)) {
          continue;
        }
        const float clear = clearanceRadius(world, x, z);
        if (clear > bestClear) {
          bestClear = clear;
          bestX = x;
          bestZ = z;
        }
      }
    }
    REQUIRE(population.seedCamperAt(world, kCell, kHeight, bestX, bestZ, 42));
    camperId = population.organisms().front().id;
    population.findById(camperId)->disableTideAdvection = true;
    feedbag.attach(camperId);
  }
  evolab::Organism* camper() { return population.findByLineage(camperId); }
  void step() {
    world.tick();
    energon.tick(world, 1.0f, kCell, kHeight);
    feedbag.supply(population, energon, kCell, world.tickCount());
    population.tick(world, energon, kCell, kHeight, 1.0f);
    if (holdContraction) {
      // Fixture (2026-11-28): the flows the push recorded are cleared, so no bone contracts
      // (D77) in the next body step; the case measures the passive frame.
      for (const evolab::Organism& o : population.organisms()) {
        for (evolab::NeuralAxon& axon : population.findById(o.id)->neuralAxons) {
          axon.lastCarriedBytes = 0;
        }
      }
    }
  }
  bool holdContraction = false;
};

// Mutant gene value: the computer drives `socket` at `drive` in every template.
void driveSocket(evolab::Organism& o, std::uint32_t cell, std::uint8_t socket, float drive) {
  for (RegisterTemplate& t : o.findNode(cell)->energyRegister.templates) {
    t.drive[socket] = evolab::valveLevel(drive);  // its level (D116)
  }
}

float closestPair(const evolab::Organism& o) {
  float best = 1.0e30f;
  for (std::size_t i = 0; i < o.nodes.size(); ++i) {
    for (std::size_t k = i + 1; k < o.nodes.size(); ++k) {
      best = std::min(best, std::hypot(o.nodes[i].worldX - o.nodes[k].worldX,
                                       o.nodes[i].worldZ - o.nodes[k].worldZ));
    }
  }
  return best;
}

float worstBoneError(const evolab::Organism& o) {
  float worst = 0.0f;
  for (const evolab::SkeletonLink& link : o.skeletonLinks()) {
    const evolab::SkeletonNode* a = o.findNode(link.parentNodeId);
    const evolab::SkeletonNode* b = o.findNode(link.childNodeId);
    if (a != nullptr && b != nullptr) {
      worst = std::max(worst, std::fabs(std::hypot(a->worldX - b->worldX, a->worldZ - b->worldZ) -
                                        link.restLength));
    }
  }
  return worst;
}

using Pose = std::map<std::uint32_t, std::pair<float, float>>;

Pose poseOf(const evolab::Organism& o) {
  Pose pose;
  for (const evolab::SkeletonNode& n : o.nodes) {
    pose[n.id] = {n.worldX, n.worldZ};
  }
  return pose;
}

// The review's "rigid-invariant shape jump": the largest change of any pairwise distance among
// the cells present in both poses.
float shapeJump(const Pose& before, const evolab::Organism& o) {
  std::vector<std::pair<std::pair<float, float>, std::pair<float, float>>> both;
  for (const evolab::SkeletonNode& n : o.nodes) {
    const auto it = before.find(n.id);
    if (it != before.end()) {
      both.push_back({it->second, {n.worldX, n.worldZ}});
    }
  }
  float worst = 0.0f;
  for (std::size_t i = 0; i < both.size(); ++i) {
    for (std::size_t k = i + 1; k < both.size(); ++k) {
      const float d0 = std::hypot(both[i].first.first - both[k].first.first,
                                  both[i].first.second - both[k].first.second);
      const float d1 = std::hypot(both[i].second.first - both[k].second.first,
                                  both[i].second.second - both[k].second.second);
      worst = std::max(worst, std::fabs(d1 - d0));
    }
  }
  return worst;
}

// Ghost and toucher (as in the graft tests): a dying camper whose live computer sits one nominal
// bone from its dead cells at the origin, so every stub runs from the hub to the origin; and a
// laid-out camper whose mouth touches the stubs' tips at the origin, its body running away (+Z).
void killCell(evolab::Organism& o, std::uint32_t id) {
  evolab::SkeletonNode* node = o.findNode(id);
  evolab::transitionAxonsOnNeuronDeath(o, *node);
  node->alive = false;
  node->neuron = NeuronType::None;
}

evolab::Organism makeGhost() {
  evolab::Organism ghost = evolab::makeCamperOrganism(1, 0.0f, 0.0f, 1.0f, 0, 0,
                                                      evolab::nominalBoneLength(kCell));
  ghost.alive = true;
  evolab::endowCampNodes(ghost, 100000);
  for (evolab::SkeletonNode& node : ghost.nodes) {
    node.worldX = 0.0f;
    node.worldZ = 0.0f;
  }
  killCell(ghost, evolab::kCampPerceptorId);
  killCell(ghost, evolab::kCampMouthId);
  killCell(ghost, evolab::kCampActuatorId);
  ghost.findNode(C)->worldZ = -evolab::nominalBoneLength(kCell);
  return ghost;
}

evolab::Organism makeToucher() {
  evolab::Organism o = evolab::makeCamperOrganism(2, 0.0f, 0.0f, 1.0f, 0, 0,
                                                  evolab::nominalBoneLength(kCell), 3.14159265f);
  o.alive = true;
  evolab::endowCampNodes(o, 100000);
  evolab::layoutNodesFromSkeletonLinks(o);
  return o;
}

}  // namespace

TEST_CASE("growth 1: a socket without room is never used for a placenta, and a drive into it "
          "moves no energy",
          "[growth][fruiting][part][.aspire]") {
  Room room;
  evolab::Organism& camper = *room.camper();
  // Socket types (D71, 2026-11-27): only a bud site fills a sac or holds a cord, and the gen-0
  // computer's forward socket (north, the body frame's socket 0) is a vent. A mutant gene value:
  // it is made a bud site too, so what is tested here is still the room rule (a bud site without
  // room). Since D98 the computer counts from M, so the sockets are read in its own count
  // (socketFacing; the literals were the body frame's 0, 1, 2, 3, 4).
  const auto bodySocket = [&](std::uint8_t k) {
    return evolab::testsupport::socketFacing(camper, C, k);
  };
  const std::uint8_t kNoRoom = bodySocket(0);
  camper.findNode(C)->socketTypes[kNoRoom] = evolab::SocketType::BudSite;
  // The gen-0 kite's computer (D79): A south-west, P west, M north-west. Its north socket is
  // empty, but a placenta one cord length out there would sit 0.96 from M: no room. (The
  // torpedo's case was socket 1, 0.96 from P.)
  const float cord = evolab::placentaBoneLength(camper);
  REQUIRE(evolab::socketEmpty(camper, C, kNoRoom));
  CHECK_FALSE(evolab::socketAvailableForGrowth(camper, C, kNoRoom, cord, kCell));
  float x = 0.0f;
  float z = 0.0f;
  evolab::socketGrowthSpot(camper, C, kNoRoom, cord, x, z);
  const evolab::SkeletonNode& m = *camper.findNode(M);
  const float toM = std::hypot(x - m.worldX, z - m.worldZ);
  INFO("north socket spot to M " << toM);
  CHECK(toM < kDiameter);
  // The outward sockets have room, the perpendicular one (east, the bud site) among them (the H
  // of the cord). The torpedo's were 2 and 6; the kite's west holds P, and south is 0.96 from A.
  CHECK(evolab::socketAvailableForGrowth(camper, C, bodySocket(1), cord, kCell));
  CHECK(evolab::socketAvailableForGrowth(camper, C, bodySocket(2), cord, kCell));
  CHECK(evolab::socketAvailableForGrowth(camper, C, bodySocket(3), cord, kCell));
  CHECK_FALSE(evolab::socketAvailableForGrowth(camper, C, bodySocket(4), cord, kCell));

  SECTION("a drive on it fills no sac and leaves every store as it was without the drive") {
    Room control;
    driveSocket(*room.camper(), C, kNoRoom, 1.0f);
    // The world ledger on every tick (until 2026-11-28 only after the last).
    std::int64_t driftAbs = 0;
    for (int t = 0; t < 2000; ++t) {
      room.step();
      control.step();
      driftAbs += std::abs(room.population.energyAudit().drift());
      REQUIRE(room.camper()->sacs.empty());
      REQUIRE(room.camper()->buds.empty());
    }
    // A drive on a socket with no room delivers nothing: the run is the control's, store for
    // store (the routing differs only on that socket, which carries nothing).
    const evolab::Organism& a = *room.camper();
    const evolab::Organism& b = *control.camper();
    REQUIRE(a.nodes.size() == b.nodes.size());
    for (std::size_t i = 0; i < a.nodes.size(); ++i) {
      INFO("node " << a.nodes[i].id);
      CHECK(a.nodes[i].store.size() == b.nodes[i].store.size());
      CHECK(a.nodes[i].ledgerAxonOut == b.nodes[i].ledgerAxonOut);
    }
    CHECK(driftAbs == 0);
  }

  SECTION("a sac left at it is unfed and leaks away into the water (D70)") {
    evolab::BudSac sac;
    sac.cellId = C;
    sac.socket = kNoRoom;
    // Its 10 units are taken from the hub's store, so the world audit still balances.
    evolab::SkeletonNode& hubCell = *room.camper()->findNode(C);
    REQUIRE(hubCell.store.size() > 10u);
    sac.store.assign(hubCell.store.end() - 10, hubCell.store.end());
    hubCell.store.resize(hubCell.store.size() - 10);
    sac.startTick = room.world.tickCount();
    sac.lastFedTick = room.world.tickCount();
    room.camper()->sacs.push_back(sac);
    driveSocket(*room.camper(), C, kNoRoom, 1.0f);  // the drive is there; the room is not
    // Since D70 (2026-11-29) the sac has no wall: it leaks kEntropyRate of what it holds a tick
    // (0.3 of 10 units, stochastically rounded), so it shrinks and is gone; no unfed-decay rule
    // (was: it held its 10 units for the forgetting time, then decayed).
    int goneAt = -1;
    std::size_t last = 10;
    std::int64_t driftAbs = 0;  // every tick (until 2026-11-28 only after the last)
    for (int t = 1; t <= 3000 && goneAt < 0; ++t) {
      room.step();
      driftAbs += std::abs(room.population.energyAudit().drift());
      CHECK(room.population.lastReproductionReport().sacsDecayed == 0);
      if (room.camper()->sacs.empty()) {
        goneAt = t;
      } else {
        const std::size_t now = room.camper()->sacs.front().store.size();
        CHECK(now <= last);  // never fed, only leaking
        last = now;
      }
      CHECK(room.camper()->buds.empty());
    }
    std::cout << "[growth 1] sac of 10 leakedAwayAfter=" << goneAt << '\n';
    CHECK(goneAt > 0);
    CHECK(driftAbs == 0);
  }

  SECTION("the forced start's scan from the exit-socket gene skips it: the cord leaves at 90") {
    evolab::Organism mother = *room.camper();
    REQUIRE(mother.fruiting.cord.exitSocket == 0);  // the genome's seed, unchanged
    evolab::Rng rng(5);
    evolab::ParthenogenesisPassOptions options;
    options.forceBudStart = true;
    REQUIRE(evolab::budInitiationEligible(mother, *mother.findNode(C), room.world, kCell, 0,
                                          options));
    REQUIRE(evolab::initiateBud(mother, C, kCell, 0, evolab::kEntropyRate, rng, options));
    const evolab::NeuralAxon* cordAxon = mother.findNeuralAxonById(mother.buds.front().cordAxonId);
    REQUIRE(cordAxon != nullptr);
    const float degrees =
        evolab::axonBoneLinkTurn(mother, *cordAxon, cordAxon->srcNodeId) * 180.0f / 3.14159265f;
    std::cout << "[growth 1] gen-0 cord socket=" << static_cast<int>(cordAxon->srcSocket)
              << " angle from body axis=" << degrees << " deg\n";
    // Expected: the first bud site with room, scanning up from the exit-socket gene (socket 0
    // here is a bud site without room; gen-0's own bud site is socket 2). Derived from the body
    // (2026-11-28; was a literal 2).
    std::uint8_t expected = evolab::kNoSocket;
    const evolab::Organism& before = *room.camper();
    for (std::uint8_t k = 0; k < evolab::kRegisterSocketCount && expected == evolab::kNoSocket;
         ++k) {
      const std::uint8_t s = static_cast<std::uint8_t>((before.fruiting.cord.exitSocket + k) %
                                                       evolab::kRegisterSocketCount);
      if (before.findNode(C)->socketTypes[s] == evolab::SocketType::BudSite &&
          evolab::socketEmpty(before, C, s) &&
          evolab::socketAvailableForGrowth(before, C, s, evolab::placentaBoneLength(before),
                                           kCell)) {
        expected = s;
      }
    }
    REQUIRE(expected != evolab::kNoSocket);
    CHECK(expected != kNoRoom);
    CHECK(cordAxon->srcSocket == expected);
    CHECK(std::fabs(degrees - 90.0f) < 1.0e-3f);
    const evolab::SkeletonNode& placenta = *mother.findNode(mother.buds.front().placentaNodeId);
    for (const evolab::SkeletonNode& n : mother.nodes) {
      if (n.id != placenta.id) {
        CHECK(std::hypot(n.worldX - placenta.worldX, n.worldZ - placenta.worldZ) >=
              kDiameter - kTouch);
      }
    }
  }
}

TEST_CASE("growth 2: fruiting in the clean room places every new cell a diameter clear, bones "
          "at rest length through gestation and birth",
          "[growth][fruiting][kinematics][part][.aspire]") {
  Room room;
  // Mutant gene values (not tuned constants, as push 8): the computer drives its empty socket 2
  // and the bud's computer starts with a small store, so a birth comes within a few hundred
  // ticks. The copy is exact (the plan is the parent's), so what is measured is placement and
  // gestation, not a copy error (a duplicated locus is now seated by geometry, D67: see the
  // research log 2026-11-27 (d) and test_handedness.cpp).
  // The computer's bud site, read off its socket types (gen-0: socket 2; was a literal 2).
  const std::uint8_t site = evolab::testsupport::budSiteSocket(*room.camper(), C);
  REQUIRE(site != evolab::kNoSocket);
  driveSocket(*room.camper(), C, site, 1.0f);
  room.camper()->findNode(C)->startingStoreGene = 20000.0f;
  evolab::ParthenogenesisPassOptions options;
  options.copyRates = evolab::GenomeCopyRates{0.0f, 0.0f};
  room.population.setReproductionOptions(options);

  std::optional<std::uint64_t> placentaAt;
  std::optional<std::uint64_t> bornAt;
  std::uint32_t childId = 0;
  int steps = 0;
  int blocked = 0;
  float worstPairParent = 1.0e30f;
  float worstPairChild = 1.0e30f;
  float worstBone = 0.0f;
  float worstStepJump = 0.0f;
  float worstPlacementGap = 1.0e30f;
  // The world ledger on every tick, through gestation and birth (until 2026-11-28 only after the
  // last tick, and only if a birth came: it sat after the REQUIREs).
  std::int64_t driftAbs = 0;
  int auditTicks = 0;
  for (int t = 0; t < 4000 && (!bornAt || room.world.tickCount() < *bornAt + 300); ++t) {
    const evolab::Organism* before = room.camper();
    REQUIRE(before != nullptr);
    const Pose pose = poseOf(*before);
    const std::size_t nodesBefore = before->nodes.size();
    room.step();
    driftAbs += std::abs(room.population.energyAudit().drift());
    ++auditTicks;
    REQUIRE(room.camper() != nullptr);  // the parent is alive (was dereferenced unchecked)
    const evolab::Organism& parent = *room.camper();
    const evolab::ReproductionPassReport& report = room.population.lastReproductionReport();
    if (!bornAt) {
      steps += report.buildSteps;  // the parent's bud (after the birth the child fruits too)
    }
    blocked += report.buildStepsBlocked;
    if (!placentaAt && !parent.buds.empty()) {
      placentaAt = room.world.tickCount();
    }
    if (parent.nodes.size() > nodesBefore) {
      // A tick that added cells: each new cell, after the tick's own physics, sits clear.
      for (const evolab::SkeletonNode& n : parent.nodes) {
        if (pose.count(n.id) != 0) {
          continue;
        }
        for (const evolab::SkeletonNode& other : parent.nodes) {
          if (other.id != n.id) {
            worstPlacementGap = std::min(
                worstPlacementGap,
                std::hypot(n.worldX - other.worldX, n.worldZ - other.worldZ));
          }
        }
      }
      if (report.buildSteps > 0) {
        worstStepJump = std::max(worstStepJump, shapeJump(pose, parent));
      }
    }
    worstPairParent = std::min(worstPairParent, closestPair(parent));
    worstBone = std::max(worstBone, worstBoneError(parent));
    if (report.births > 0 && !bornAt) {
      bornAt = room.world.tickCount();
      for (const evolab::Organism& o : room.population.organisms()) {
        if (o.id != room.camperId) {
          childId = o.id;
        }
      }
    }
    if (childId != 0) {
      const evolab::Organism* child = room.population.findById(childId);
      if (child != nullptr) {
        worstPairChild = std::min(worstPairChild, closestPair(*child));
        worstBone = std::max(worstBone, worstBoneError(*child));
      }
    }
  }
  std::cout << "[growth 2] placenta=" << (placentaAt ? static_cast<long long>(*placentaAt) : -1)
            << " birth=" << (bornAt ? static_cast<long long>(*bornAt) : -1)
            << " stepsBeforeBirth=" << steps
            << " blockedStepTicks=" << blocked << " closestPairParent=" << worstPairParent
            << " closestPairChild=" << worstPairChild << " closestNewCell=" << worstPlacementGap
            << " worstBone=" << worstBone << " worstStepTickShapeJump=" << worstStepJump
            << " auditDrift=" << driftAbs << " over " << auditTicks << " ticks\n";
  CHECK(driftAbs == 0);
  REQUIRE(placentaAt.has_value());
  REQUIRE(bornAt.has_value());
  CHECK(steps == 4);
  CHECK(worstPlacementGap >= kDiameter - kTouch);
  CHECK(worstPairParent >= kDiameter - kTouch);
  CHECK(worstPairChild >= kDiameter - kTouch);
  CHECK(worstBone < kBoneTolerance);
  CHECK(worstStepJump < kShapeJumpBound);
}

TEST_CASE("growth 3: a graft seats the grafted cell clear of the recipient, at its bone, and "
          "nothing jumps",
          "[growth][hgt][graft][kinematics][part][gate1]") {
  evolab::SimConfig config;
  evolab::BarrenWorld world(config.seed, config.resolution, evolab::Tide(stillWater()));
  std::vector<evolab::Organism> population{makeGhost(), makeToucher()};
  // The toucher is a body in the world: its joint state measured from where its cells are.
  population[1].adoptKinematicStateFromWorldPose(world, kCell, kHeight);
  const evolab::SkeletonNode& donorHub = *population[0].findNode(C);
  const float donorX = donorHub.worldX;
  const float donorZ = donorHub.worldZ;
  const Pose before = poseOf(population[1]);
  const std::size_t nodesBefore = population[1].nodes.size();

  engine::core::random::WorldRandom random(42);
  random.beginTick(1);
  evolab::HgtDockPassOptions options;
  options.dockRateOverride = 1.0f;
  evolab::EnergonField field(42);
  evolab::tickHgtDockPass(population, field, kCell, evolab::kEntropyRate, random, options);
  evolab::Organism& recipient = population[1];
  REQUIRE(recipient.nodes.size() == nodesBefore + 1);
  const evolab::SkeletonNode& grafted = recipient.nodes.back();
  CHECK(grafted.neuron == NeuronType::Computer);
  // Seated where the stub runs: one rest length from the touching mouth, toward where the donor
  // cell was (it barely moves: it was there).
  const evolab::SkeletonNode& mouth = *recipient.findNode(M);
  const evolab::NeuralAxon* join = recipient.findNeuralAxon(grafted.id, M) != nullptr
                                       ? recipient.findNeuralAxon(grafted.id, M)
                                       : recipient.findNeuralAxon(M, grafted.id);
  REQUIRE(join != nullptr);
  CHECK(std::fabs(std::hypot(grafted.worldX - mouth.worldX, grafted.worldZ - mouth.worldZ) -
                  join->boneRestLength) < 1.0e-4f);
  const float moved = std::hypot(grafted.worldX - donorX, grafted.worldZ - donorZ);
  CHECK(moved < 0.05f);
  for (const evolab::SkeletonNode& n : recipient.nodes) {
    if (n.id != grafted.id) {
      CHECK(std::hypot(n.worldX - grafted.worldX, n.worldZ - grafted.worldZ) >=
            kDiameter - kTouch);
    }
  }
  // The bone's direction is the one it was seated in: the kinematic edge's bind direction at
  // the mouth, mapped to the world, points at the grafted cell.
  const float bind =
      evolab::frameTurnToWorldDirection(recipient, M, evolab::axonBoneLinkTurn(recipient, *join, M));
  const float actual = std::atan2(grafted.worldX - mouth.worldX, grafted.worldZ - mouth.worldZ);
  CHECK(std::fabs(engine::core::kinematics::normalizeAngle(bind - actual)) < 1.0e-3f);
  // Nothing of the recipient moved in the graft itself, and its next steps do not jump.
  CHECK(shapeJump(before, recipient) == 0.0f);
  float worstJump = 0.0f;
  float worstBone = 0.0f;
  float worstPair = 1.0e30f;
  for (int t = 0; t < 50; ++t) {
    const Pose pose = poseOf(recipient);
    recipient.updateKinematics(world, kCell, kHeight);
    worstJump = std::max(worstJump, shapeJump(pose, recipient));
    worstBone = std::max(worstBone, worstBoneError(recipient));
    worstPair = std::min(worstPair, closestPair(recipient));
  }
  std::cout << "[growth 3] graftedMoved=" << moved << " worstTickShapeJump=" << worstJump
            << " worstBone=" << worstBone << " closestPair=" << worstPair << '\n';
  CHECK(worstJump < kShapeJumpBound);
  CHECK(worstBone < kBoneTolerance);
  CHECK(worstPair >= kDiameter - kTouch);
}

TEST_CASE("growth 3b: a graft with no room for the cell does not happen that tick",
          "[growth][hgt][graft][part][gate1]") {
  std::vector<evolab::Organism> population{makeGhost(), makeToucher()};
  // A cell of the toucher's own body sits where the grafted cell would be seated.
  evolab::Organism& toucher = population[1];
  evolab::SkeletonNode& a = *toucher.findNode(evolab::kCampActuatorId);
  a.worldX = 0.0f;
  a.worldZ = -evolab::nominalBoneLength(kCell);
  const std::uint64_t storeBefore = toucher.findNode(M)->store.size();
  engine::core::random::WorldRandom random(42);
  random.beginTick(1);
  evolab::HgtDockPassOptions options;
  options.dockRateOverride = 1.0f;
  evolab::EnergonField field(42);
  const evolab::HgtDockPassReport report =
      evolab::tickHgtDockPass(population, field, kCell, evolab::kEntropyRate, random, options);
  CHECK(report.grafts == 0);
  CHECK(population[1].nodes.size() == 4u);
  CHECK(population[1].findNode(M)->store.size() == storeBefore);  // no insertion paid
  CHECK(population[0].findNode(C)->alive);                         // the donor keeps its cell
}

TEST_CASE("growth 4: a change of the bone graph re-measures the joint state; the shape does not "
          "jump",
          "[growth][kinematics][part][gate1]") {
  SECTION("prune: both chain axons M <-> P removed, M hangs on its long-range wire to C") {
    Room room;
    room.holdContraction = true;
    for (int t = 0; t < 300; ++t) {
      room.step();  // swimming and bending
    }
    evolab::Organism& o = *room.camper();
    const auto treeOf = [&]() {
      std::vector<std::pair<std::uint32_t, std::uint32_t>> tree;
      for (const evolab::SkeletonLink& link : o.skeletonLinks()) {
        tree.push_back({link.parentNodeId, link.childNodeId});
      }
      return tree;
    };
    const auto treeBefore = treeOf();
    // The graph change a prune makes (here without its ledger: the shape is what is measured).
    o.neuralAxons.erase(std::remove_if(o.neuralAxons.begin(), o.neuralAxons.end(),
                                       [](const evolab::NeuralAxon& a) {
                                         return (a.srcNodeId == M && a.dstNodeId == P) ||
                                                (a.srcNodeId == P && a.dstNodeId == M);
                                       }),
                        o.neuralAxons.end());
    REQUIRE(treeOf() != treeBefore);  // same joint count, another tree
    REQUIRE(o.skeletonLinks().size() == treeBefore.size());
    float worstJump = 0.0f;
    float worstBone = 0.0f;
    for (int t = 0; t < 50; ++t) {
      const evolab::Organism& now = *room.camper();
      const Pose pose = poseOf(now);
      room.step();
      worstJump = std::max(worstJump, shapeJump(pose, *room.camper()));
      worstBone = std::max(worstBone, worstBoneError(*room.camper()));
    }
    std::cout << "[growth 4 prune] worstTickShapeJump=" << worstJump << " worstBone=" << worstBone
              << '\n';
    CHECK(worstJump < kPruneJumpBound);
    CHECK(worstBone < kBoneTolerance);
  }

  SECTION("build steps: the parent's shape on every build-step tick (gestation as growth 2)") {
    Room room;
    room.holdContraction = true;
    driveSocket(*room.camper(), C, evolab::testsupport::budSiteSocket(*room.camper(), C), 1.0f);
    room.camper()->findNode(C)->startingStoreGene = 20000.0f;
    evolab::testsupport::writeBodyIntoPlan(*room.camper());  // the edits are the plan's (D53)
    evolab::ParthenogenesisPassOptions options;
    options.copyRates = evolab::GenomeCopyRates{0.0f, 0.0f};
    room.population.setReproductionOptions(options);
    float worstJump = 0.0f;
    int stepTicks = 0;
    for (int t = 0; t < 4000 && stepTicks < 4; ++t) {
      // The parent's own four cells (the bud's cells are new every step).
      Pose core;
      for (const evolab::SkeletonNode& n : room.camper()->nodes) {
        if (n.id <= 4) {
          core[n.id] = {n.worldX, n.worldZ};
        }
      }
      room.step();
      if (room.population.lastReproductionReport().buildSteps > 0) {
        ++stepTicks;
        worstJump = std::max(worstJump, shapeJump(core, *room.camper()));
      }
    }
    // D213 (Paul 2026-12-08): a WIRE holds the head until its axon is fully grown. The kite's
    // program runs GROW M, GROW A, then the actuator's first WIRE: the actuator (a small gestation
    // tank) never paid its cone while the cone's open end bled (1 - share) of its push, so the head
    // waited there and only two GROWs were built in the 4000 ticks (was 4 of 4 before D213).
    // D219 (Paul 2026-12-08, a loose cone is a sealed end): the unshared push stays with the
    // actuator, the cone completes, GROW P is built and the head waits on the next WIRE (pc 11):
    // three GROWs.
    const evolab::Organism& after = *room.camper();
    const bool held = !after.buds.empty() && after.buds.front().builder.wireHoldAxon != 0;
    const int heldPc = held ? after.buds.front().builder.head.pc : -1;
    std::cout << "[growth 4 build] stepTicks=" << stepTicks << " worstTickShapeJump=" << worstJump
              << " held on WIRE " << held << " (pc " << heldPc << ")\n";
    REQUIRE(stepTicks == 3);
    REQUIRE(held);
    CHECK(after.buds.front().genome.program[static_cast<std::size_t>(heldPc)].op ==
          evolab::build::Op::Wire);
    CHECK(worstJump < kShapeJumpBound);
  }
}

TEST_CASE("growth 5: built with growth complete, a GROW whose spot is blocked fizzles: nothing is "
          "built, only the instruction price is paid, and the head moves on (D173, 2026-12-04; a "
          "world build waits for room since D208, growth 5b)",
          "[growth][fruiting][part][gate1]") {
  Room room;
  evolab::Organism mother = *room.camper();
  evolab::Rng rng(3);
  evolab::ParthenogenesisPassOptions options;
  options.forceBudStart = true;
  options.copyRates = evolab::GenomeCopyRates{0.0f, 0.0f};
  REQUIRE(evolab::initiateBud(mother, C, kCell, 0, evolab::kEntropyRate, rng, options));
  evolab::SkeletonNode& placenta = *mother.findNode(mother.buds.front().placentaNodeId);
  placenta.store.assign(evolab::kParthenogenesisChildEndowmentBytes +
      evolab::testsupport::provisionForBuild(mother),
      evolab::kNeuronConfidenceNeutral);
  placenta.ledgerBirthIn += placenta.store.size();
  // The first step hangs P off the placenta, one nominal bone further along the cord.
  const evolab::NeuralAxon& cord = *mother.findNeuralAxonById(mother.buds.front().cordAxonId);
  const float along = evolab::frameTurnToWorldDirection(
      mother, placenta.id, evolab::axonBoneLinkTurn(mother, cord, cord.srcNodeId));
  const float spotX = placenta.worldX + std::sin(along) * evolab::nominalBoneLength(kCell);
  const float spotZ = placenta.worldZ + std::cos(along) * evolab::nominalBoneLength(kCell);
  // An obstacle of the body's own: a cell on the spot.
  evolab::SkeletonNode obstacle;
  obstacle.id = 900;
  obstacle.neuron = NeuronType::None;
  obstacle.alive = true;
  obstacle.worldX = spotX + 0.3f;
  obstacle.worldZ = spotZ;
  mother.nodes.push_back(obstacle);
  mother.kinematicsSkeletonScratchValid_ = false;
  // D177 (2026-12-04): the bud is built by its program. Built with growth complete (as if born:
  // growNextBudCell's default, no ticks pass), a GROW with no room at its spot fizzles
  // (BuildMachine::prepareGrow: nothing changes; it pays the instruction price only) and the head
  // goes on. In the world's build it waits for room (D208, 2026-12-07: growth 5b).
  const std::size_t storeBefore = mother.findNode(placenta.id)->store.size();
  const std::size_t nodesBefore = mother.nodes.size();
  const std::uint64_t entropyBefore = mother.ledgerEntropy;
  bool blocked = false;
  CHECK_FALSE(evolab::testsupport::growNextBudCell(mother, 0, evolab::kEntropyRate, rng, &blocked));
  CHECK(blocked);  // the GROW of the first cell (the mouth) fizzled
  CHECK(mother.nodes.size() == nodesBefore);
  CHECK(mother.buds.front().nextStep == 0u);
  // Two instructions executed (PTR, the fizzled GROW): each paid its instruction price, entropy.
  const std::size_t paid = storeBefore - mother.findNode(placenta.id)->store.size();
  CHECK(paid == mother.ledgerEntropy - entropyBefore);
  CHECK(paid <= 2u * static_cast<std::size_t>(std::ceil(
                         evolab::build::BuildMachine::instructionPrice(evolab::kEntropyRate))));
  CHECK(mother.buds.front().builder.executed == 2);
  // The spot clears, but the head has gone on: no later instruction grows the first cell (the
  // kite program grows it once, from the placenta), so the bud is never built; its placenta pays
  // instruction prices and then its rent until it runs dry (D146).
  mother.findNode(900)->worldX = spotX + 5.0f;
  evolab::testsupport::buildBudToLaunch(mother, 0, evolab::kEntropyRate, rng);
  CHECK(mother.nodes.size() == nodesBefore);
  CHECK(mother.buds.front().nextStep == 0u);
  CHECK(evolab::stem::ledgerImbalancedNodes(mother) == 0);
}

TEST_CASE("growth 5b: in the world's build a GROW whose spot is blocked waits until it fits: "
          "nothing paid, the head stays, counted as a room wait; once the spot clears it grows "
          "(D208)",
          "[growth][fruiting][part][gate1]") {
  Room room;
  evolab::Organism mother = *room.camper();
  evolab::Rng rng(3);
  evolab::ParthenogenesisPassOptions options;
  options.forceBudStart = true;
  options.copyRates = evolab::GenomeCopyRates{0.0f, 0.0f};
  REQUIRE(evolab::initiateBud(mother, C, kCell, 0, evolab::kEntropyRate, rng, options));
  evolab::SkeletonNode& placenta = *mother.findNode(mother.buds.front().placentaNodeId);
  placenta.store.assign(evolab::kParthenogenesisChildEndowmentBytes +
      evolab::testsupport::provisionForBuild(mother),
      evolab::kNeuronConfidenceNeutral);
  placenta.ledgerBirthIn += placenta.store.size();
  const evolab::NeuralAxon& cord = *mother.findNeuralAxonById(mother.buds.front().cordAxonId);
  const float along = evolab::frameTurnToWorldDirection(
      mother, placenta.id, evolab::axonBoneLinkTurn(mother, cord, cord.srcNodeId));
  const float spotX = placenta.worldX + std::sin(along) * evolab::nominalBoneLength(kCell);
  const float spotZ = placenta.worldZ + std::cos(along) * evolab::nominalBoneLength(kCell);
  evolab::SkeletonNode obstacle;
  obstacle.id = 900;
  obstacle.neuron = NeuronType::None;
  obstacle.alive = true;
  obstacle.worldX = spotX + 0.3f;
  obstacle.worldZ = spotZ;
  mother.nodes.push_back(obstacle);
  mother.kinematicsSkeletonScratchValid_ = false;
  const std::uint32_t placentaId = placenta.id;
  const std::int64_t drift = evolab::stem::organismLedgerDrift(mother);
  // The program's first instruction (PTR) runs; then the GROW of the first cell finds no room.
  namespace b = evolab::build;
  REQUIRE(b::stepBud(mother, 0, evolab::kEntropyRate, rng, nullptr, false).outcome ==
          b::StepOutcome::Executed);
  const int pc = mother.buds.front().builder.head.pc;
  const std::size_t nodesBefore = mother.nodes.size();
  const std::size_t storeBefore = mother.findNode(placentaId)->store.size();
  for (int k = 0; k < 3; ++k) {
    const b::BudStep step = b::stepBud(mother, 0, evolab::kEntropyRate, rng, nullptr, false);
    CHECK(step.outcome == b::StepOutcome::Waited);
    CHECK(step.op == b::Op::Grow);
    CHECK(step.noRoom);
    CHECK_FALSE(step.fizzled);
  }
  CHECK(mother.buds.front().builder.head.pc == pc);  // the head stays on the GROW
  CHECK(mother.buds.front().builder.roomWaits == 3);
  CHECK(mother.buds.front().builder.waits == 0);  // not payment waits
  CHECK(mother.buds.front().builder.executed == 1);
  CHECK(mother.buds.front().builder.fizzled == 0);
  CHECK(mother.nodes.size() == nodesBefore);
  CHECK(mother.findNode(placentaId)->store.size() == storeBefore);  // nothing paid
  // The spot clears: the GROW runs, its cell placed touching the placenta (D206).
  mother.findNode(900)->worldX = spotX + 5.0f;
  const b::BudStep grown = b::stepBud(mother, 0, evolab::kEntropyRate, rng, nullptr, false);
  CHECK(grown.outcome == b::StepOutcome::Executed);
  CHECK_FALSE(grown.noRoom);
  REQUIRE(mother.nodes.size() == nodesBefore + 1);
  const evolab::SkeletonNode& m = mother.nodes.back();
  const evolab::SkeletonNode* p = mother.findNode(placentaId);
  CHECK(std::fabs(std::hypot(m.worldX - p->worldX, m.worldZ - p->worldZ) -
                  2.0f * evolab::cellColliderRadius(kCell)) < 1e-4f);
  CHECK(mother.buds.front().builder.roomWaits == 3);
  CHECK(evolab::stem::ledgerImbalancedNodes(mother) == 0);
  CHECK(evolab::stem::organismLedgerDrift(mother) == drift);
}
