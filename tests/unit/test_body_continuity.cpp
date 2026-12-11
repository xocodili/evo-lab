// Body continuity, 2026-11-26 (d).
//
// 1. Abscission continuity: a released child keeps the bud's cells where they physically were.
//    Its root yaw and joint state are measured from that pose; the heading jitter orients only
//    its genome frame. A failed cut releases nothing and moves nothing.
// 2. A dying cell keeps its bones: until it is dispersed, a dead cell and its bones stay in the
//    kinematic skeleton (posed, held at bone length, excluded, carried by the body). Its bones
//    are passive. A body whose root cell dies is re-rooted by ensureKinematicRootNodeId's rule
//    without a jump.

#include "support/StagedDeath.hpp"
#include "support/BudProgram.hpp"
#include "engine/core/kinematics/Math.hpp"

#include "sim/AxonBones.hpp"
#include "sim/BarrenWorld.hpp"
#include "sim/CampTopology.hpp"
#include "sim/CellConstants.hpp"
#include "sim/CellPopulation.hpp"
#include "sim/Chaos.hpp"
#include "sim/Energon.hpp"
#include "sim/Genome.hpp"
#include "sim/Contraction.hpp"
#include "sim/OrganismKinematicBirth.hpp"
#include "sim/OrganismParthenogenesis.hpp"
#include "sim/SimConfig.hpp"
#include "sim/StemPhysics.hpp"
#include "sim/Tide.hpp"
#include "sim/WorldConstants.hpp"
#include "harness/FeedbagHarness.hpp"
#include "support/BuildProvision.hpp"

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

namespace kin = engine::core::kinematics;

constexpr float kCell = evolab::kWorldCellSize;
constexpr float kHeight = evolab::kTerrainHeightScale;
constexpr float kContactTol = 1.0e-3f;
constexpr float kReleaseTol = 1.0e-5f;

using PoseMap = std::map<std::uint32_t, std::pair<float, float>>;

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

// Still water, no sunfall, at the open-water site with the most clearance (test_steric pattern).
struct StillTank {
  evolab::SimConfig config;
  evolab::BarrenWorld world;
  evolab::EnergonField energon;
  evolab::CellPopulation population;
  evolab::harness::FeedbagHarness feedbag;
  float siteX = 0.0f;
  float siteZ = 0.0f;

  StillTank()
      : world(config.seed, config.resolution, evolab::Tide(stillWater())),
        energon(42, noSunfall()) {
    const int res = world.heightmap().resolution;
    const float half = static_cast<float>(res - 1) * kCell * 0.5f;
    float bestClear = 0.0f;
    for (float x = -half; x <= half; x += kCell) {
      for (float z = -half; z <= half; z += kCell) {
        if (!world.isWetWorld(x, z, kCell)) {
          continue;
        }
        float clear = 1.0e9f;
        for (int i = 0; i < 16; ++i) {
          const float angle = static_cast<float>(i) * 6.2831853f / 16.0f;
          for (float r = kCell; r < 30.0f; r += kCell) {
            const float px = x + std::sin(angle) * r;
            const float pz = z + std::cos(angle) * r;
            if (std::abs(px) > half || std::abs(pz) > half || !world.isWetWorld(px, pz, kCell)) {
              clear = std::min(clear, r);
              break;
            }
          }
        }
        if (clear > bestClear) {
          bestClear = clear;
          siteX = x;
          siteZ = z;
        }
      }
    }
  }

  std::uint32_t seedAt(float x, float z, std::uint64_t seed) {
    REQUIRE(population.seedCamperAt(world, kCell, kHeight, x, z, seed));
    evolab::Organism* organism = population.findById(population.organisms().back().id);
    organism->disableTideAdvection = true;
    return organism->id;
  }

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

PoseMap poseOf(const evolab::Organism& organism) {
  PoseMap pose;
  for (const evolab::SkeletonNode& node : organism.nodes) {
    pose[node.id] = {node.worldX, node.worldZ};
  }
  return pose;
}

float worstMove(const PoseMap& before, const evolab::Organism& after) {
  float worst = 0.0f;
  for (const evolab::SkeletonNode& node : after.nodes) {
    const auto it = before.find(node.id);
    if (it != before.end()) {
      worst = std::max(worst, std::hypot(node.worldX - it->second.first,
                                         node.worldZ - it->second.second));
    }
  }
  return worst;
}

// Every pair of nodes of the body, dead ones included.
float minNodeDistance(const evolab::Organism& organism) {
  float best = 1.0e30f;
  for (std::size_t i = 0; i < organism.nodes.size(); ++i) {
    for (std::size_t j = i + 1; j < organism.nodes.size(); ++j) {
      const evolab::SkeletonNode& a = organism.nodes[i];
      const evolab::SkeletonNode& b = organism.nodes[j];
      best = std::min(best, std::hypot(b.worldX - a.worldX, b.worldZ - a.worldZ));
    }
  }
  return best;
}

// Largest |distance - rest length| over the body's bones.
float worstBoneError(const evolab::Organism& organism) {
  float worst = 0.0f;
  for (const evolab::SkeletonLink& link : organism.skeletonLinks()) {
    const evolab::SkeletonNode* a = organism.findNode(link.parentNodeId);
    const evolab::SkeletonNode* b = organism.findNode(link.childNodeId);
    REQUIRE(a != nullptr);
    REQUIRE(b != nullptr);
    worst = std::max(worst, std::abs(std::hypot(b->worldX - a->worldX, b->worldZ - a->worldZ) -
                                     link.restLength));
  }
  return worst;
}

// A parent on the move (stroke along the spine at its actuator and a steady turn), as the body
// step sees it each tick.
void driveParent(evolab::Organism& parent, const evolab::BarrenWorld& world) {
  const evolab::SkeletonNode* mouth = parent.findNode(parent.rootNodeId);
  const evolab::SkeletonNode* actuator = parent.findNode(evolab::kCampActuatorId);
  REQUIRE(mouth != nullptr);
  REQUIRE(actuator != nullptr);
  const float sx = mouth->worldX - actuator->worldX;
  const float sz = mouth->worldZ - actuator->worldZ;
  const float len = std::hypot(sx, sz);
  parent.pendingImpulseNodeId = actuator->id;
  parent.pendingImpulseX = sx / len * 0.05f;
  parent.pendingImpulseZ = sz / len * 0.05f;
  parent.bodyDynamics.rootYawRate = 0.004f;
  parent.updateKinematics(world, kCell, kHeight);
}

// A parent with a complete bud on its cord, dragged and turned through gestation so the bud is
// carried at whatever pose the body physics gave it (not its rest pose). Empty if the copy's plan
// could not be gestated (the bud did not start, or a build step could not be placed).
std::optional<evolab::Organism> tryGestatedParent(StillTank& tank, std::uint64_t copySalt) {
  const std::uint32_t id = tank.seedAt(tank.siteX, tank.siteZ, 42);
  evolab::Organism parent = *tank.population.findById(id);
  evolab::Rng rng = evolab::chaosSpawnRng(7, copySalt);
  if (!evolab::initiateBud(parent, parent.computerNodeId, kCell, 1, evolab::kEntropyRate, rng,
                           {})) {
    return std::nullopt;
  }
  evolab::SkeletonNode* placenta = parent.findNode(parent.buds.front().placentaNodeId);
  REQUIRE(placenta != nullptr);
  placenta->store.assign(evolab::kParthenogenesisChildEndowmentBytes +
      evolab::testsupport::provisionForBuild(parent),
      evolab::kNeuronConfidenceNeutral);
  placenta->ledgerBirthIn += placenta->store.size();
  const std::size_t steps = parent.buds.front().genome.fruiting.buildOrder.size();
  while (parent.buds.front().nextStep + 1 < steps) {
    if (!evolab::testsupport::growNextBudCell(parent, 0, evolab::kEntropyRate, rng)) {
      return std::nullopt;
    }
  }
  for (int t = 0; t < 300; ++t) {
    driveParent(parent, tank.world);
  }
  if (!evolab::testsupport::growNextBudCell(parent, 0, evolab::kEntropyRate, rng) ||
      !evolab::budPlanComplete(parent.buds.front())) {
    return std::nullopt;
  }
  // D177: the program wires the bud after its last GROW (its WIRE loop), to its launch.
  if (!evolab::testsupport::buildBudToLaunch(parent, 0, evolab::kEntropyRate, rng)) {
    return std::nullopt;
  }
  for (int t = 0; t < 5; ++t) {  // the last cell is carried a few ticks too
    driveParent(parent, tank.world);
  }
  return parent;
}

// The first copy stream from `copySalt` on whose copy gestates. Since D180 (2026-12-04) the
// program mutates at the structural dial (about 85% of world-rate copies change it), and a
// changed program may not build the kite; until then salt 99's copy always did.
evolab::Organism gestatedParent(StillTank& tank, std::uint64_t copySalt = 99) {
  std::optional<evolab::Organism> parent;
  for (std::uint64_t salt = copySalt; salt < copySalt + 100 && !parent.has_value(); ++salt) {
    parent = tryGestatedParent(tank, salt);
  }
  REQUIRE(parent.has_value());
  return *parent;
}

// Locus id -> the bud cell's position on the parent.
PoseMap budPoseByLocus(const evolab::Organism& parent) {
  PoseMap pose;
  const evolab::BudState& bud = parent.buds.front();
  for (std::size_t i = 0; i < bud.builtNodeIds.size(); ++i) {
    if (const evolab::SkeletonNode* node = parent.findNode(bud.builtNodeIds[i])) {
      pose[bud.genome.morphology.loci[i].nodeId] = {node->worldX, node->worldZ};
    }
  }
  return pose;
}

}  // namespace

TEST_CASE("continuity 1: at a clean cut the child's cells stay where the bud's cells were",
          "[kinematics][budding][spawn-pose][abscission][part][.aspire]") {
  // Every genome-copy stream 1..8 at the world's copy rates, none hand-picked (until 2026-11-28 a
  // hand-picked list of four: stream 2 was dropped when it gave a non-viable plan). A copy whose
  // plan cannot be gestated at rest (a blocked step: hand 5 measures how often, and why) or whose
  // child the cut does not release is counted and printed, not skipped silently; the claim needs
  // at least the four released children the hand-picked list gave, every one checked.
  constexpr std::uint64_t kStreams = 8;
  int fourCells = 0;
  int releasedStreams = 0;
  int notGestated = 0;
  int notReleased = 0;
  for (std::uint64_t copySalt = 1; copySalt <= kStreams; ++copySalt) {
    INFO("genome copy stream " << copySalt);
    StillTank tank;
    const std::optional<evolab::Organism> gestated = tryGestatedParent(tank, copySalt);
    if (!gestated.has_value()) {
      ++notGestated;
      std::cout << "[continuity 1] copy=" << copySalt << " plan could not be gestated\n";
      continue;
    }
    const evolab::Organism& parent = *gestated;
    const PoseMap budPose = budPoseByLocus(parent);
    const evolab::Genome budGenome = parent.buds.front().genome;

    // The cut fails at the world rate; take the first release stream that cuts clean.
    bool released = false;
    for (std::uint64_t seed = 1; seed < 400 && !released; ++seed) {
      evolab::Organism mother = parent;
      std::vector<evolab::Organism> newborns;
      std::uint32_t nextId = 500;
      evolab::Rng rng(seed);
      const evolab::BudReleaseResult result = evolab::releaseBud(
          mother, 0, newborns, tank.energon, tank.world, kCell, kHeight, 0, nextId, rng);
      if (!result.born) {
        continue;
      }
      released = true;
      REQUIRE(newborns.size() == 1);
      evolab::Organism child = newborns.front();
      INFO("release stream " << seed);

      // At release: every cell exactly where it was the tick before.
      REQUIRE(child.nodes.size() == budPose.size());
      for (const evolab::SkeletonNode& node : child.nodes) {
        INFO("locus " << node.id);
        const auto& before = budPose.at(node.id);
        CHECK(std::abs(node.worldX - before.first) <= kReleaseTol);
        CHECK(std::abs(node.worldZ - before.second) <= kReleaseTol);
      }

      // What is heritable is the plan: every bone is the genome's in the genome frame (the
      // jittered heading), whatever pose the cells are in. Since 2026-11-26 the bones are the
      // axons' bone genes: each edge is the mean of the genome's axons on its pair.
      evolab::Organism planned = evolab::buildBodyFromGenome(budGenome);
      planned.linkFrameYaw = child.linkFrameYaw;
      REQUIRE(child.skeletonLinks().size() == planned.skeletonLinks().size());
      for (const evolab::SkeletonLink& link : child.skeletonLinks()) {
        bool found = false;
        for (const evolab::SkeletonLink& plan : planned.skeletonLinks()) {
          if (plan.parentNodeId == link.parentNodeId && plan.childNodeId == link.childNodeId) {
            CHECK(link.restLength == Catch::Approx(plan.restLength).margin(1.0e-5f));
            CHECK(std::abs(engine::core::kinematics::normalizeAngle(link.jointAngle -
                                                                    plan.jointAngle)) <= 1.0e-5f);
            CHECK(link.muscleBundle == plan.muscleBundle);
            found = true;
          }
        }
        CHECK(found);
      }
      CHECK(child.stemAssembly.chains.size() == budGenome.morphology.chains.size());

      // Ledgers balance on both sides of the cut.
      CHECK(evolab::stem::ledgerImbalancedNodes(child) == 0);
      CHECK(evolab::stem::ledgerImbalancedNodes(mother) == 0);

      // For comparison: how far the old re-layout (rest pose around the mouth, jittered
      // heading) would have moved the same child.
      evolab::Organism relaid = child;
      evolab::initializeArticulatedSpawnPose(relaid, tank.world, kCell, kHeight,
                                             relaid.linkFrameYaw);
      // The child is born bent as the bud was: its joint state is the bud's pose.
      float bendSum = 0.0f;
      for (float delta : child.bodyDynamics.jointYawDelta) {
        bendSum += std::abs(delta);
      }
      float chainLength = 0.0f;
      for (const evolab::SkeletonLink& link : child.skeletonLinks()) {
        chainLength += link.restLength;
      }

      // After release it moves only by its own body step (no impulse, no current here): the
      // birth bend relaxes under the joint physics, tick by tick, and the body stays well formed.
      float worstTick = 0.0f;
      float lateTick = 0.0f;
      for (int t = 0; t < 400; ++t) {
        const PoseMap before = poseOf(child);
        child.updateKinematics(tank.world, kCell, kHeight);
        const float moved = worstMove(before, child);
        worstTick = std::max(worstTick, moved);
        if (t >= 300) {
          lateTick = std::max(lateTick, moved);
        }
      }
      std::cout << "[continuity 1] copy=" << copySalt << " cells=" << child.nodes.size()
                << " relayoutWouldMove=" << worstMove(budPose, relaid)
                << " birthBendSum=" << bendSum << " worstTickAfter=" << worstTick
                << " lateTick=" << lateTick << " boneError=" << worstBoneError(child)
                << " minPair=" << minNodeDistance(child) << '\n';
      CHECK(worstBoneError(child) < 0.01f);
      CHECK(minNodeDistance(child) >= kCell - kContactTol);
      if (child.nodes.size() == 4) {
        ++fourCells;
        // No tick moves a cell further than unwinding the whole birth bend at once would, and
        // the bend has relaxed to rest by the end.
        CHECK(worstTick <= bendSum * chainLength + 1.0e-3f);
        CHECK(lateTick < 1.0e-3f);
      }
    }
    if (released) {
      ++releasedStreams;
    } else {
      ++notReleased;
      std::cout << "[continuity 1] copy=" << copySalt
                << " no clean cut in 399 release streams (the child is not released)\n";
    }
  }
  std::cout << "[continuity 1] streams=" << kStreams << " released=" << releasedStreams
            << " notGestated=" << notGestated << " notReleased=" << notReleased
            << " fourCellChildren=" << fourCells << '\n';
  CHECK(releasedStreams >= 4);
  CHECK(fourCells >= 3);
}

TEST_CASE("continuity 2: a failed cut releases nothing and moves nothing",
          "[kinematics][budding][spawn-pose][abscission][part][gate1]") {
  StillTank tank;
  const evolab::Organism parent = gestatedParent(tank);

  for (std::uint64_t seed = 1; seed < 4000; ++seed) {
    evolab::Organism colony = parent;
    std::vector<evolab::Organism> newborns;
    std::uint32_t nextId = 500;
    evolab::Rng rng(seed);
    const evolab::BudReleaseResult result = evolab::releaseBud(
        colony, 0, newborns, tank.energon, tank.world, kCell, kHeight, 0, nextId, rng);
    if (!result.colony) {
      continue;
    }
    INFO("release stream " << seed);
    CHECK(newborns.empty());
    CHECK(colony.nodes.size() == parent.nodes.size());
    // At the cut: no cell moved.
    for (std::size_t i = 0; i < colony.nodes.size(); ++i) {
      CHECK(colony.nodes[i].worldX == parent.nodes[i].worldX);
      CHECK(colony.nodes[i].worldZ == parent.nodes[i].worldZ);
    }
    CHECK(evolab::stem::ledgerImbalancedNodes(colony) == 0);
    // Over the next ticks the colony moves exactly as the body would have without the cut (the
    // bud's bookkeeping ended; its skeleton and joint state did not change).
    evolab::Organism control = parent;
    float worst = 0.0f;
    for (int t = 0; t < 50; ++t) {
      driveParent(colony, tank.world);
      driveParent(control, tank.world);
      for (std::size_t i = 0; i < colony.nodes.size(); ++i) {
        worst = std::max(worst, std::hypot(colony.nodes[i].worldX - control.nodes[i].worldX,
                                           colony.nodes[i].worldZ - control.nodes[i].worldZ));
      }
    }
    std::cout << "[continuity 2] stream=" << seed << " colonyVsUncut=" << worst << '\n';
    CHECK(worst <= kReleaseTol);
    return;
  }
  FAIL("no failed cut in 4000 streams");
}

namespace {

struct DeadCellRun {
  float worstBone = 0.0f;
  float worstPair = 1.0e30f;
  float worstTick = 0.0f;
  float deletionTick = 0.0f;  // the largest move of a cell on the tick the dead cell is deleted
  float travelled = 0.0f;
  int ticks = 0;
  int skeletonChecks = 0;
  int missingJoints = 0;
  int freeSticks = 0;  // dangling axons with a free tip after the deletion
  int anotherCellDiedTick = -1;  // the run ends when a second cell dies (the body is starving)
  int firstUnposedTick = -1;     // the first tick the body step left no skeleton to check
};

// Kill one cell of a fed gen-0 camper in still water and let it live. Since D55 (2026-11-26) the
// dead cell is deleted at the end of the tick it died in: from then on the body is its three
// live cells, the dead cell's axons dangle from them as free sticks, and every tick every bone
// is at its length, every pair of cells a diameter apart, and nothing jumps.
// `hubAlwaysFeeds`: the computer keeps only its first ("hungry") template (a mutant gene value),
// so it feeds every neighbour every tick. Push v2 (2026-11-26): with the gen-0 pair, a computer
// left with two neighbours reads the mouth's taste-heavy byte as "full" and stops feeding the
// actuator, which starves within ~35 ticks of the perceptor's death; this run is about the body,
// so it keeps the actuator fed.
DeadCellRun runWithDeadCell(std::uint32_t deadId, int ticks, std::uint32_t& rootAfter,
                            bool hubAlwaysFeeds = false) {
  StillTank tank;
  // The passive frame: the case is about the dead cell, not contraction (D77), whose strain
  // would move the bones off their rest lengths (2026-11-28).
  tank.holdContraction = true;
  const std::uint32_t id = tank.seedAt(tank.siteX, tank.siteZ, 42);
  tank.feedbag.attach(id);
  for (int t = 0; t < 20; ++t) {
    tank.step();
  }
  evolab::Organism* camper = tank.population.findById(id);
  REQUIRE(camper != nullptr);
  evolab::SkeletonNode* victim = camper->findNode(deadId);
  REQUIRE(victim != nullptr);
  evolab::Rng rng(5);
  // D236 (2026-12-11): the cell's staged death ends at once (as if its first push moved nothing),
  // so it is deleted at the end of this tick, as every dead cell was before D236.
  evolab::testsupport::killAndEndDeath(*camper, {deadId}, tank.energon, evolab::kEntropyRate, rng);
  REQUIRE(!camper->findNode(deadId)->alive);
  REQUIRE(camper->alive);
  if (hubAlwaysFeeds) {
    auto& templates = camper->findNode(evolab::kCampComputerId)->energyRegister.templates;
    templates.resize(1);
  }
  REQUIRE(camper->nodes.size() == 4);  // still there until the tick's deletion pass

  DeadCellRun run;
  const float startX = camper->rootWorldX();
  const float startZ = camper->rootWorldZ();
  for (int t = 0; t < ticks; ++t) {
    const PoseMap before = poseOf(*camper);
    tank.step();
    camper = tank.population.findById(id);
    if (camper == nullptr) {
      break;  // starved: the run ends with the body
    }
    REQUIRE(camper->findNode(deadId) == nullptr);  // the dead cell was deleted (D55)
    if (camper->nodes.size() != 3) {
      // Another cell died and was deleted too: the body is starving. The run ends with the
      // three-cell body (2026-11-28; before, a REQUIRE that only a mutant fixture could meet).
      run.anotherCellDiedTick = t;
      break;
    }
    if (t == 0) {
      run.deletionTick = worstMove(before, *camper);
      for (const evolab::NeuralAxon& axon : camper->neuralAxons) {
        run.freeSticks += evolab::axonHasFreeTip(*camper, axon) ? 1 : 0;
      }
    }
    if (!camper->kinematicsSkeletonScratchValid_ && run.firstUnposedTick < 0) {
      run.firstUnposedTick = t;
    }
    if (camper->kinematicsSkeletonScratchValid_) {
      ++run.skeletonChecks;
      for (const evolab::SkeletonNode& node : camper->nodes) {
        if (!camper->kinematicsSkeletonScratch_.hasJoint(node.id)) {
          ++run.missingJoints;  // a cell the body step never posed this tick
        }
      }
    }
    run.worstTick = std::max(run.worstTick, worstMove(before, *camper));
    run.worstBone = std::max(run.worstBone, worstBoneError(*camper));
    run.worstPair = std::min(run.worstPair, minNodeDistance(*camper));
    run.travelled = std::max(
        run.travelled, std::hypot(camper->rootWorldX() - startX, camper->rootWorldZ() - startZ));
    ++run.ticks;
    rootAfter = camper->rootNodeId;
  }
  return run;
}

}  // namespace

TEST_CASE("continuity 3: a camper whose perceptor dies loses the cell and keeps its shape",
          "[kinematics][steric][dead-cell][part][gate2]") {
  // Changed with D55 (2026-11-26): the dead perceptor used to stay, held at its bones; now it is
  // deleted the tick it dies. The gen-0 body (the kite since 2026-11-27; the torpedo before) is
  // wired every cell to every other, so M is still joined to C and A: one body of three cells, not
  // a split. The three axons into P (M->P, C->P, A->P) dangle as free sticks; P's own three went
  // into the water with it (D236; until D236 all six dangled).
  //
  // "Keeps its shape" on every tick it lives: every bone at its length, every pair of cells a
  // diameter apart, every live cell posed, and nothing jumps. A jump is a cell moving more than
  // a cell radius (half a diameter) in one tick: two cells closing faster than that can pass each
  // other between ticks. Until 2026-11-28 the per-tick move (worstTick) was computed and printed
  // but not asserted (QA 2026-11-27 minor 4: it was 1.34, more than a diameter).
  auto checkShape = [](const DeadCellRun& run, std::uint32_t root) {
    CHECK(run.ticks >= 1);
    CHECK(root == evolab::kCampMouthId);       // the live mouth stays the root
    INFO("first tick with no skeleton to check " << run.firstUnposedTick);
    // The body step posed the body on every tick but at most one (the tick the dead cell is
    // deleted rebuilds the skeleton after the step, so its cache is not valid then).
    CHECK(run.skeletonChecks >= run.ticks - 1);
    CHECK(run.missingJoints == 0);             // M, C and A posed every tick
    CHECK(run.freeSticks == 3);
    CHECK(run.worstBone < 0.01f);              // M-C and C-A at bone length
    CHECK(run.worstPair >= kCell - kContactTol);  // every pair of cells a diameter apart
    CHECK(run.deletionTick < 0.25f * kCell);      // deleting the cell moves nothing far
    CHECK(run.worstTick < 0.5f * kCell);          // nothing jumps on any tick
  };

  SECTION("gen-0 genes: the shape holds on every tick the body lives") {
    // Until 2026-11-28 the only run used a mutant computer (below) and required 3,000 ticks of
    // life. With its gen-0 genes the body may starve once the perceptor is gone; the run then
    // ends with the body, and the shape is asserted over the ticks it lived.
    std::uint32_t root = 0;
    const DeadCellRun run = runWithDeadCell(evolab::kCampPerceptorId, 4000, root);
    std::cout << "[continuity 3 gen-0] ticks=" << run.ticks << " travelled=" << run.travelled
              << " worstBone=" << run.worstBone << " worstPair=" << run.worstPair
              << " worstTick=" << run.worstTick << " deletionTick=" << run.deletionTick
              << " freeSticks=" << run.freeSticks << " root=" << root
              << " anotherCellDiedTick=" << run.anotherCellDiedTick
              << " firstUnposedTick=" << run.firstUnposedTick << '\n';
    checkShape(run, root);
  }

  SECTION("a computer that always feeds (mutant: its hungry template alone) keeps the body "
          "fed: it travels and keeps its shape") {
    // The computer keeps only its first ("hungry") template, so it feeds every neighbour every
    // tick and the actuator keeps stroking: the body moves, so the shape is tested in motion.
    std::uint32_t root = 0;
    const DeadCellRun run = runWithDeadCell(evolab::kCampPerceptorId, 4000, root, true);
    std::cout << "[continuity 3 fed] ticks=" << run.ticks << " travelled=" << run.travelled
              << " worstBone=" << run.worstBone << " worstPair=" << run.worstPair
              << " worstTick=" << run.worstTick << " deletionTick=" << run.deletionTick
              << " freeSticks=" << run.freeSticks << " root=" << root
              << " anotherCellDiedTick=" << run.anotherCellDiedTick
              << " firstUnposedTick=" << run.firstUnposedTick << '\n';
    CHECK(run.ticks >= 3000);
    checkShape(run, root);
    CHECK(run.travelled > 2.0f * kCell);  // the body moved
  }
}

TEST_CASE("continuity 4: when the root cell dies the body is re-rooted by the rule, no jump",
          "[kinematics][steric][dead-cell][part][gate2]") {
  // The mouth is the root. Dead, the root goes to the first live node in body order
  // (ensureKinematicRootNodeId: live mouth, else the current root if alive, else the first live
  // node): the actuator, second in the gen-0 kite's node order M, A, P, C (D85, 2026-11-27; the
  // torpedo's order was P, M, C, A, so it was the perceptor).
  //
  // A topology test (Paul 2026-12-02), not a behaviour test: how long a mouthless body lives
  // and where it swims are not asserted (until 2026-12-02 it required 1,000 ticks of life and
  // 500 posed ticks over a 3,000-tick free swim). A short run past the deletion is enough, in
  // the passive frame (runWithDeadCell holds contraction).
  std::uint32_t root = 0;
  const DeadCellRun run = runWithDeadCell(evolab::kCampMouthId, 200, root);
  std::cout << "[continuity 4] ticks=" << run.ticks << " travelled=" << run.travelled
            << " worstBone=" << run.worstBone << " worstPair=" << run.worstPair
            << " worstTick=" << run.worstTick << " root=" << root << '\n';
  REQUIRE(run.ticks >= 1);  // the body outlived the deletion tick, so the re-root was exercised
  CHECK(root == evolab::kCampActuatorId);
  CHECK(run.skeletonChecks >= run.ticks - 1);  // posed every tick but the deletion's (as in 3)
  CHECK(run.missingJoints == 0);
  CHECK(run.worstTick < 0.5f * kCell);  // nothing jumps on any tick (as in 3)
  CHECK(run.worstBone < 0.01f);
  CHECK(run.worstPair >= kCell - kContactTol);
  CHECK(run.deletionTick < 0.25f * kCell);  // the root's deletion is no jump either

  // The re-rooting step itself: the same body on the same tick, with its mouth alive and with
  // it dead. The new root's joint state is measured from where the cells are (joint velocities
  // start at rest), so the body takes an ordinary step, not a jump.
  StillTank tank;
  tank.holdContraction = true;  // the passive frame, as above
  const std::uint32_t id = tank.seedAt(tank.siteX, tank.siteZ, 42);
  tank.feedbag.attach(id);
  for (int t = 0; t < 200; ++t) {
    tank.step();
  }
  evolab::Organism alive = *tank.population.findById(id);
  evolab::Organism dead = alive;
  evolab::Rng rng(5);
  evolab::stem::killCell(dead, *dead.findNode(evolab::kCampMouthId), tank.energon,
                         evolab::kEntropyRate, rng);
  // For comparison: the same death with the old joint state kept (as if the state had been
  // written against the new root already), which is what the body did before.
  evolab::Organism stale = dead;
  stale.kinematicStateRootId_ = evolab::kCampActuatorId;
  const PoseMap before = poseOf(alive);
  alive.updateKinematics(tank.world, kCell, kHeight);
  dead.updateKinematics(tank.world, kCell, kHeight);
  stale.updateKinematics(tank.world, kCell, kHeight);
  const float moveStale = worstMove(before, stale);
  CHECK(alive.rootNodeId == evolab::kCampMouthId);
  CHECK(dead.rootNodeId == evolab::kCampActuatorId);
  const float moveAlive = worstMove(before, alive);
  const float moveDead = worstMove(before, dead);
  std::cout << "[continuity 4] re-root step: moveAlive=" << moveAlive << " moveDead=" << moveDead
            << " moveStale=" << moveStale
            << " boneError=" << worstBoneError(dead) << '\n';
  // An ordinary step's size (the live body's own step is ~0.1), not a jump of a bone length.
  // The kept old state happens to suit this tree (mouth path and authored path order the
  // joints alike here), so it is printed, not compared.
  CHECK(moveDead < 0.25f * kCell);
  CHECK(worstBoneError(dead) < 0.01f);

  // The same with the dead mouth deleted first (D55): the root is re-chosen by the rule and the
  // joint state is measured from where the cells are, so the step is again an ordinary one.
  evolab::Organism deleted = alive;
  // D236: its staged death ends at once (as if its first push moved nothing), so it is deleted.
  evolab::testsupport::killAndEndDeath(deleted, {evolab::kCampMouthId}, tank.energon,
                                       evolab::kEntropyRate, rng);
  const evolab::stem::DisposalReport disposed =
      evolab::stem::disposeDeadCells(deleted, tank.energon, evolab::kEntropyRate, rng);
  evolab::ensureKinematicRootNodeId(deleted);
  REQUIRE(disposed.cellsRemoved == 1);
  REQUIRE(deleted.findNode(evolab::kCampMouthId) == nullptr);
  CHECK(deleted.rootNodeId == evolab::kCampActuatorId);
  deleted.updateKinematics(tank.world, kCell, kHeight);
  const float moveDeleted = worstMove(before, deleted);
  std::cout << "[continuity 4] deleted root: move=" << moveDeleted
            << " boneError=" << worstBoneError(deleted) << '\n';
  // The body lost a cell and the dead cell's drag: an ordinary step, not a jump of a bone length
  // (1.26). (Until 2026-11-28 its unmuscled joints also relaxed by the joint constraint's
  // passive return; joints are free since the joint muscle retired, D60/D77.)
  CHECK(moveDeleted < 0.5f * kCell);
  CHECK(worstBoneError(deleted) < 0.01f);
}

TEST_CASE("continuity 5: a dead cell's bones do not contract",
          "[kinematics][contraction][dead-cell][part][gate1]") {
  // Until 2026-11-28: "a dead cell's bones carry no muscle command" (the joint muscle, retired
  // with D60/D77). Now a bone contracts by the energy through its fibres, and a dead cell neither
  // pushes nor is pushed to, so its fibres carry nothing and its bones hold their rest lengths:
  // no rule names the dead cell.
  StillTank tank;
  const std::uint32_t id = tank.seedAt(tank.siteX, tank.siteZ, 42);
  evolab::Organism& camper = *tank.population.findById(id);
  evolab::Rng rng(5);
  // D236 (2026-12-11): a killed cell first dies in stages, pushing its store out along its own
  // fibres by its frozen drives (so they carry and contract like any fibre with flow); here its
  // staged death is over (Dead: its last push moved nothing) and it waits for the deletion pass.
  evolab::testsupport::killAndEndDeath(camper, {evolab::kCampPerceptorId}, tank.energon,
                                       evolab::kEntropyRate, rng);
  // Every live cell drives every socket at full: whatever can flow, flows.
  for (evolab::SkeletonNode& node : camper.nodes) {
    for (evolab::RegisterTemplate& t : node.energyRegister.templates) {
      std::fill(t.drive.begin(), t.drive.end(), evolab::valveLevel(1.0f));
    }
  }
  evolab::stem::push(camper, 1, evolab::kEntropyRate, rng);
  // Since D101/D102 (venting, 2026-11-29) an axon of a live cell whose far end died is an open
  // pipe: what its cell pushes into it bleeds at its tip (here the dead cell, still in the body
  // until the tick's disposal), so its fibre carries and contracts like any fibre with flow. The
  // dead cell's own fibres carry nothing and do not contract; a bone pair whose only fibres are
  // the dead cell's holds its rest length. (Until 2026-11-29 no axon touching the dead cell
  // carried, and every bone pair on it held its rest length.)
  bool liveFlow = false;
  bool bled = false;
  for (const evolab::NeuralAxon& axon : camper.neuralAxons) {
    if (axon.srcNodeId == evolab::kCampPerceptorId) {
      CHECK(axon.lastCarriedBytes == 0);
      CHECK(evolab::fibreContraction(axon) == 0.0f);
    } else if (axon.dstNodeId == evolab::kCampPerceptorId) {
      bled = bled || axon.lastCarriedBytes > 0;
    } else {
      liveFlow = liveFlow || axon.lastCarriedBytes > 0;
    }
  }
  CHECK(liveFlow);  // the live cells' bones do carry (and contract)
  CHECK(bled);      // and the pipes into the dead cell bleed there
  bool bleedAtDeadCell = false;
  for (const evolab::EmissionParcel& p : camper.emissions) {
    bleedAtDeadCell = bleedAtDeadCell || (p.kind == evolab::EmissionKind::Bleed &&
                                          p.x == camper.findNode(evolab::kCampPerceptorId)->worldX);
  }
  CHECK(bleedAtDeadCell);
  for (const evolab::SkeletonLink& link : camper.bonePairs()) {
    if (link.parentNodeId != evolab::kCampPerceptorId &&
        link.childNodeId != evolab::kCampPerceptorId) {
      continue;
    }
    bool liveFibreFlows = false;
    for (const evolab::NeuralAxon& axon : camper.neuralAxons) {
      const bool onPair = (axon.srcNodeId == link.parentNodeId && axon.dstNodeId == link.childNodeId) ||
                          (axon.srcNodeId == link.childNodeId && axon.dstNodeId == link.parentNodeId);
      liveFibreFlows = liveFibreFlows || (onPair && evolab::fibreContraction(axon) > 0.0f);
    }
    if (!liveFibreFlows) {
      CHECK(evolab::bondTargetLength(camper, link.parentNodeId, link.childNodeId,
                                     link.restLength) == link.restLength);
    }
  }
}


