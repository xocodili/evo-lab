// Steric exclusion (excluded volume), 2026-11-26.
//
// World physics: no two live cells closer than one cell diameter (the world cell size), centre
// to centre, within a body (adjacent and non-adjacent cells) and between bodies. Energon is not
// a body. Solved as a hard position projection in the bone-constraint iterations (no stiffness).

#include "engine/core/kinematics/ArticulatedDynamics.hpp"
#include "engine/core/kinematics/BoneDistanceConstraint.hpp"
#include "engine/core/kinematics/ForwardKinematics.hpp"
#include "engine/core/kinematics/KinematicSkeleton.hpp"
#include "engine/core/kinematics/StericExclusion.hpp"

#include "sim/BarrenWorld.hpp"
#include "sim/CellConstants.hpp"
#include "sim/CellPopulation.hpp"
#include "sim/Energon.hpp"
#include "sim/OrganismParthenogenesis.hpp"
#include "sim/SimConfig.hpp"
#include "sim/StemPhysicsConstants.hpp"
#include "sim/Tide.hpp"
#include "sim/WorldConstants.hpp"
#include "harness/FeedbagHarness.hpp"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <iostream>
#include <map>
#include <random>
#include <span>
#include <vector>

namespace {

namespace kin = engine::core::kinematics;

constexpr float kCell = evolab::kWorldCellSize;
constexpr float kHeight = evolab::kTerrainHeightScale;
// Float rounding of a projection that ends exactly on the diameter.
constexpr float kContactTol = 1.0e-3f;

template <typename NodeRange>
float minPairDistance(const NodeRange& nodes) {
  float best = 1.0e30f;
  for (std::size_t i = 0; i < nodes.size(); ++i) {
    for (std::size_t j = i + 1; j < nodes.size(); ++j) {
      best = std::min(best, std::hypot(nodes[j].worldX - nodes[i].worldX,
                                       nodes[j].worldZ - nodes[i].worldZ));
    }
  }
  return best;
}

float minLiveCellDistance(const evolab::Organism& organism) {
  float best = 1.0e30f;
  for (std::size_t i = 0; i < organism.nodes.size(); ++i) {
    for (std::size_t j = i + 1; j < organism.nodes.size(); ++j) {
      const evolab::SkeletonNode& a = organism.nodes[i];
      const evolab::SkeletonNode& b = organism.nodes[j];
      if (a.alive && b.alive) {
        best = std::min(best, std::hypot(b.worldX - a.worldX, b.worldZ - a.worldZ));
      }
    }
  }
  return best;
}

float minCrossOrganismDistance(const std::vector<evolab::Organism>& organisms) {
  float best = 1.0e30f;
  for (std::size_t a = 0; a < organisms.size(); ++a) {
    for (std::size_t b = a + 1; b < organisms.size(); ++b) {
      for (const evolab::SkeletonNode& n : organisms[a].nodes) {
        for (const evolab::SkeletonNode& m : organisms[b].nodes) {
          if (n.alive && m.alive) {
            best = std::min(best, std::hypot(m.worldX - n.worldX, m.worldZ - n.worldZ));
          }
        }
      }
    }
  }
  return best;
}

evolab::TideConfig stillWater() {
  evolab::TideConfig tide;
  tide.amplitude = 0.0f;
  tide.periodTicks = 0.0f;
  return tide;
}

evolab::EnergonConfig noSunfall() {
  evolab::EnergonConfig config;
  config.spawnRateMax = 0.0f;
  return config;
}

// Still water, no sunfall: the open-water site with the most clearance (test_budding pattern).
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
    energon.tick(world, 1.0f, kCell, kHeight, 1);
    feedbag.supply(population, energon, kCell, world.tickCount());
    population.tick(world, energon, kCell, kHeight, 1.0f);
  }
};

}  // namespace

TEST_CASE("steric 1: a body forced into a fold keeps every cell a diameter apart",
          "[steric][kinematics][engine]") {
  // Five-cell chain, bones a little longer than a diameter (as a camper's 1.05 cell sizes).
  constexpr float kDiameter = 1.0f;
  constexpr float kBone = 1.05f;
  std::vector<kin::KinematicBone> bones;
  for (std::uint32_t i = 1; i <= 4; ++i) {
    bones.push_back({i, i + 1, kBone, 0.0f});
  }
  const kin::KinematicSkeleton skeleton = kin::KinematicSkeleton::buildFromBones(bones, 1);

  // A hard fold: every joint turned 2.6 rad, which stacks cells 1/4 and 2/5 nearly on one spot.
  auto foldedState = [&]() {
    kin::ArticulatedBodyState state = kin::ArticulatedBodyState::zeros(skeleton.jointCount());
    for (std::size_t j = 2; j < skeleton.jointCount(); ++j) {
      state.jointYawDelta[j] = 2.6f;
    }
    return state;
  };
  auto runStep = [&](bool steric, bool pinRoot, std::array<kin::KinematicNodePose, 5>& nodes,
                     kin::ArticulatedBodyState& state, std::span<const kin::MuscleCommand> muscles) {
    kin::ArticulatedStepParams params;
    params.linearDrag = 0.0f;
    params.yawDamping = 0.0f;
    params.pinKinematicRootDuringBones = pinRoot;
    params.stericMinDistance = steric ? kDiameter : 0.0f;
    REQUIRE(kin::stepArticulatedBody(skeleton, state, std::span(nodes), muscles,
                                     std::span<const kin::ExternalImpulse>{}, params,
                                     [](float, float) { return 0.0f; }));
  };
  auto freshNodes = []() {
    std::array<kin::KinematicNodePose, 5> nodes{};
    for (std::uint32_t i = 0; i < 5; ++i) {
      nodes[i].id = i + 1;
    }
    return nodes;
  };

  std::vector<kin::MuscleCommand> foldMuscles;
  for (std::size_t j = 2; j < skeleton.jointCount(); ++j) {
    foldMuscles.push_back({j, 2.6f, 0.01f, 0.2f});  // a slow curl (a few hundredths rad/tick)
  }

  SECTION("without exclusion the muscles fold the body through itself (the test can fail)") {
    auto nodes = freshNodes();
    kin::ArticulatedBodyState state = kin::ArticulatedBodyState::zeros(skeleton.jointCount());
    float worst = 1.0e30f;
    for (int tick = 0; tick < 500; ++tick) {
      runStep(false, true, nodes, state, foldMuscles);
      worst = std::min(worst, minPairDistance(nodes));
    }
    CHECK(worst < 0.6f * kDiameter);
  }

  for (const bool pinRoot : {true, false}) {
    SECTION(pinRoot ? "muscles drive a fold, root pinned" : "muscles drive a fold, root free") {
      // From straight, muscles drive every joint toward a 2.6 rad turn for 500 ticks: the body
      // curls until its cells touch and never closer than a diameter; its bones keep length.
      auto nodes = freshNodes();
      kin::ArticulatedBodyState state = kin::ArticulatedBodyState::zeros(skeleton.jointCount());
      float worst = 1.0e30f;
      float worstBone = 0.0f;
      for (int tick = 0; tick < 500; ++tick) {
        runStep(true, pinRoot, nodes, state, foldMuscles);
        worst = std::min(worst, minPairDistance(nodes));
        worstBone = std::max(worstBone, kin::maxBoneLengthError(skeleton, std::span(nodes)));
      }
      INFO("worst pair " << worst << " worst bone error " << worstBone);
      CHECK(worst >= kDiameter - kContactTol);
      CHECK(worstBone < 0.05f);
      // It is folded: the chain's ends came within two diameters of each other.
      CHECK(std::hypot(nodes[4].worldX - nodes[0].worldX, nodes[4].worldZ - nodes[0].worldZ) <
            2.0f * kDiameter);
      if (pinRoot) {
        CHECK(nodes[0].worldX == 0.0f);
        CHECK(nodes[0].worldZ == 0.0f);
      }
    }
  }

  SECTION("a fold placed in one step (cells already crossed) still ends a diameter apart") {
    // A pose that has already passed through itself cannot be untangled by excluding points
    // (bones may end the step stretched); the exclusion itself still holds.
    auto nodes = freshNodes();
    kin::ArticulatedBodyState state = foldedState();
    runStep(true, true, nodes, state, {});
    CHECK(minPairDistance(nodes) >= kDiameter - kContactTol);
  }
}

TEST_CASE("steric 2: the cross-body broad phase finds exactly the brute-force contacts",
          "[steric][kinematics][engine]") {
  std::mt19937 rng(7);
  std::uniform_real_distribution<float> pos(-12.0f, 12.0f);
  std::vector<kin::KinematicNodePose> nodes(240);
  std::vector<kin::StericParticle<kin::KinematicNodePose>> particles;
  for (std::size_t i = 0; i < nodes.size(); ++i) {
    nodes[i] = {static_cast<std::uint32_t>(i + 1), pos(rng), 0.0f, pos(rng)};
    particles.push_back({&nodes[i], static_cast<std::uint32_t>(i / 4)});  // 60 bodies of 4
  }
  constexpr float kDiameter = 1.2f;
  std::size_t brute = 0;
  for (std::size_t i = 0; i < nodes.size(); ++i) {
    for (std::size_t j = i + 1; j < nodes.size(); ++j) {
      if (particles[i].body != particles[j].body &&
          std::hypot(nodes[j].worldX - nodes[i].worldX, nodes[j].worldZ - nodes[i].worldZ) <
              kDiameter) {
        ++brute;
      }
    }
  }
  REQUIRE(brute > 0);
  kin::StericBroadPhaseScratch scratch;
  CHECK(kin::collectCrossBodyStericContacts(std::span(particles), kDiameter, scratch) == brute);

  // Resolving them leaves no pair of different bodies closer than a diameter (dense random
  // packing needs a few sweeps; new contacts made by a push are collected again).
  for (int round = 0; round < 64; ++round) {
    kin::CrossBodyStericParams params;
    params.minDistance = kDiameter;
    params.iterationCount = 16;
    if (kin::resolveCrossBodyStericExclusion(std::span(particles), params, scratch) == 0) {
      break;
    }
  }
  CHECK(kin::minCrossBodyDistance(
            std::span<const kin::StericParticle<kin::KinematicNodePose>>(particles)) >=
        kDiameter - kContactTol);
}

TEST_CASE("steric 3: two campers pushed together separate to at least a diameter",
          "[steric][kinematics]") {
  StillTank tank;
  const std::uint32_t a = tank.seedAt(tank.siteX, tank.siteZ, 42);
  const std::uint32_t b = tank.seedAt(tank.siteX + 8.0f * kCell, tank.siteZ, 43);
  REQUIRE(tank.population.organisms().size() == 2);
  REQUIRE(minCrossOrganismDistance(tank.population.organisms()) > kCell);

  // Push b at a, 0.1 world units a tick for 150 ticks (it travels well past a's position), as
  // a rigid shove of its whole body before each tick.
  float worstCross = 1.0e30f;
  float worstIntra = 1.0e30f;
  float closestCentres = 1.0e30f;
  for (int t = 0; t < 150; ++t) {
    evolab::Organism* pushed = tank.population.findById(b);
    const evolab::Organism* target = tank.population.findById(a);
    REQUIRE(pushed != nullptr);
    REQUIRE(target != nullptr);
    const float dx = target->rootWorldX() - pushed->rootWorldX();
    const float dz = target->rootWorldZ() - pushed->rootWorldZ();
    const float len = std::max(1.0e-6f, std::hypot(dx, dz));
    closestCentres = std::min(closestCentres, len);
    for (evolab::SkeletonNode& node : pushed->nodes) {
      node.worldX += dx / len * 0.1f;
      node.worldZ += dz / len * 0.1f;
    }
    tank.step();
    worstCross = std::min(worstCross, minCrossOrganismDistance(tank.population.organisms()));
    for (const evolab::Organism& organism : tank.population.organisms()) {
      worstIntra = std::min(worstIntra, minLiveCellDistance(organism));
    }
  }
  std::cout << "[steric 3] closestRoots=" << closestCentres << " worstCross=" << worstCross
            << " worstIntra=" << worstIntra << '\n';
  CHECK(closestCentres < 2.0f * kCell);  // they were pressed together
  CHECK(worstCross >= kCell - kContactTol);
  CHECK(worstIntra >= kCell - kContactTol);
}

TEST_CASE("steric 4: a gen-0 torpedo at rest is unchanged by the exclusion",
          "[steric][kinematics]") {
  StillTank tank;
  const std::uint32_t id = tank.seedAt(tank.siteX, tank.siteZ, 42);
  evolab::Organism& camper = *tank.population.findById(id);
  // Rest pose: bones of ~1.05 cell sizes, so no pair of cells is in contact.
  CHECK(minLiveCellDistance(camper) > kCell);

  camper.updateKinematics(tank.world, kCell, kHeight);
  REQUIRE(camper.kinematicsSkeletonScratchValid_);
  const kin::KinematicSkeleton skeleton = camper.kinematicsSkeletonScratch_;

  // The same body step with and without the exclusion: bit-identical poses and joint state.
  auto stepCopy = [&](float stericMinDistance) {
    evolab::Organism copy = camper;
    kin::ArticulatedStepParams params;
    params.linearDrag = evolab::kBodyLinearDrag;
    params.nodeLinearDrag = evolab::kBodyNodeLinearDrag;
    params.nodeDragDepthGain = evolab::kBodyNodeDragDepthGain;
    params.yawDamping = evolab::kBodyYawDamping;
    params.invMass = evolab::kBodyInvMass;
    params.invInertia = evolab::kBodyInvInertia;
    params.boneConstraintIterations = evolab::kBoneDistanceConstraintIterations;
    params.stericMinDistance = stericMinDistance;
    for (int t = 0; t < 200; ++t) {
      REQUIRE(kin::stepArticulatedBody(skeleton, copy.bodyDynamics, std::span(copy.nodes),
                                       std::span<const kin::MuscleCommand>{},
                                       std::span<const kin::ExternalImpulse>{}, params,
                                       [](float, float) { return 0.0f; }));
    }
    return copy;
  };
  const evolab::Organism with = stepCopy(kCell);
  const evolab::Organism without = stepCopy(0.0f);
  for (std::size_t i = 0; i < with.nodes.size(); ++i) {
    CHECK(with.nodes[i].worldX == without.nodes[i].worldX);
    CHECK(with.nodes[i].worldZ == without.nodes[i].worldZ);
  }
  CHECK(with.bodyDynamics.jointYawDelta == without.bodyDynamics.jointYawDelta);

  // A lone camper living in the tank never meets another body.
  for (int t = 0; t < 300; ++t) {
    tank.step();
    CHECK(tank.population.lastStericReport().contactPairs == 0);
  }
}

TEST_CASE("steric 5: the mouth still bites food it touches", "[steric][kinematics][taste]") {
  StillTank tank;
  const std::uint32_t id = tank.seedAt(tank.siteX, tank.siteZ, 42);
  // A second camper parked against the first: bodies in contact must not block the bite.
  tank.seedAt(tank.siteX + 0.6f, tank.siteZ - 0.4f, 43);
  tank.feedbag.attach(id);
  int biteTicks = 0;
  std::uint64_t ingestedBefore = 0;
  for (const evolab::SkeletonNode& node : tank.population.findById(id)->nodes) {
    ingestedBefore += node.ledgerIngested;
  }
  for (int t = 0; t < 200; ++t) {
    tank.step();
    const evolab::Organism* camper = tank.population.findById(id);
    REQUIRE(camper != nullptr);
    for (const evolab::SkeletonNode& node : camper->nodes) {
      if (node.ateThisTick) {
        ++biteTicks;
        break;
      }
    }
  }
  std::uint64_t ingestedAfter = 0;
  for (const evolab::SkeletonNode& node : tank.population.findById(id)->nodes) {
    ingestedAfter += node.ledgerIngested;
  }
  std::cout << "[steric 5] biteTicks=" << biteTicks << " ingested=" << (ingestedAfter - ingestedBefore)
            << '\n';
  CHECK(biteTicks > 0);
  CHECK(ingestedAfter > ingestedBefore);
}

TEST_CASE("steric 6: through gestation the parent drags its bud and they never overlap",
          "[steric][kinematics][budding]") {
  StillTank tank;
  const std::uint32_t id = tank.seedAt(tank.siteX, tank.siteZ, 42);
  evolab::Organism& parent = *tank.population.findById(id);

  // Start a bud and build every step but the last (test_budding's fixture pattern), so the bud
  // stays attached on its cord while the parent moves.
  evolab::Rng rng = evolab::chaosSpawnRng(7, 99);
  REQUIRE(evolab::initiateBud(parent, parent.computerNodeId, kCell, 1, rng, {}));
  evolab::SkeletonNode* placenta = parent.findNode(parent.buds.front().placentaNodeId);
  REQUIRE(placenta != nullptr);
  placenta->store.assign(evolab::kParthenogenesisChildEndowmentBytes + 10000u,
                         evolab::kNeuronConfidenceNeutral);
  placenta->ledgerBirthIn += placenta->store.size();
  const std::size_t steps = parent.buds.front().genome.fruiting.buildOrder.size();
  REQUIRE(steps >= 2);
  while (parent.buds.front().nextStep + 1 < steps) {
    REQUIRE(evolab::tryBuildStep(parent, 0, rng));
  }
  REQUIRE(!evolab::budPlanComplete(parent.buds.front()));
  const std::uint32_t placentaId = parent.buds.front().placentaNodeId;
  std::vector<std::uint32_t> budCells{placentaId};
  for (std::uint32_t cell : parent.buds.front().builtNodeIds) {
    if (cell != 0) {
      budCells.push_back(cell);
    }
  }
  REQUIRE(budCells.size() >= 3);

  // Every bud cell, the placenta and the cord bone are in the parent's kinematic skeleton.
  parent.updateKinematics(tank.world, kCell, kHeight);
  REQUIRE(parent.kinematicsSkeletonScratchValid_);
  for (std::uint32_t cell : budCells) {
    CHECK(parent.kinematicsSkeletonScratch_.hasJoint(cell));
  }

  // Drive the parent: a stroke at its actuator along the spine and a steady turn.
  const evolab::SkeletonNode* hub = parent.findNode(parent.computerNodeId);
  REQUIRE(hub != nullptr);
  std::map<std::uint32_t, float> hubDistance;
  for (std::uint32_t cell : budCells) {
    const evolab::SkeletonNode* node = parent.findNode(cell);
    hubDistance[cell] = std::hypot(node->worldX - hub->worldX, node->worldZ - hub->worldZ);
  }
  const float startX = hub->worldX;
  const float startZ = hub->worldZ;
  const float startYaw = parent.bodyDynamics.rootWorldYaw;
  float worstPair = 1.0e30f;
  float worstFollow = 0.0f;
  float worstCord = 0.0f;
  for (int t = 0; t < 300; ++t) {
    const evolab::SkeletonNode* mouth = parent.findNode(parent.rootNodeId);
    const evolab::SkeletonNode* actuator = parent.findNode(4);
    REQUIRE(mouth != nullptr);
    REQUIRE(actuator != nullptr);
    const float sx = mouth->worldX - actuator->worldX;
    const float sz = mouth->worldZ - actuator->worldZ;
    const float len = std::hypot(sx, sz);
    parent.pendingImpulseNodeId = actuator->id;
    parent.pendingImpulseX = sx / len * 0.05f;
    parent.pendingImpulseZ = sz / len * 0.05f;
    parent.bodyDynamics.rootYawRate = 0.004f;
    parent.updateKinematics(tank.world, kCell, kHeight);

    worstPair = std::min(worstPair, minLiveCellDistance(parent));
    hub = parent.findNode(parent.computerNodeId);
    for (std::uint32_t cell : budCells) {
      const evolab::SkeletonNode* node = parent.findNode(cell);
      const float d = std::hypot(node->worldX - hub->worldX, node->worldZ - hub->worldZ);
      worstFollow = std::max(worstFollow, std::abs(d - hubDistance[cell]));
    }
    const evolab::SkeletonNode* cordEnd = parent.findNode(placentaId);
    for (const evolab::SkeletonLink& link : parent.links) {
      if (link.parentNodeId == parent.computerNodeId && link.childNodeId == placentaId) {
        worstCord = std::max(worstCord, std::abs(std::hypot(cordEnd->worldX - hub->worldX,
                                                            cordEnd->worldZ - hub->worldZ) -
                                                 link.restLength));
      }
    }
  }
  const float travelled = std::hypot(hub->worldX - startX, hub->worldZ - startZ);
  const float turned = std::abs(kin::normalizeAngle(parent.bodyDynamics.rootWorldYaw - startYaw));
  std::cout << "[steric 6] travelled=" << travelled << " turned=" << turned
            << " worstPair=" << worstPair << " worstFollow=" << worstFollow
            << " worstCord=" << worstCord << '\n';
  CHECK(travelled > 5.0f * kCell);
  CHECK(turned > 0.3f);
  CHECK(worstPair >= kCell - kContactTol);  // parent and bud never overlap
  CHECK(worstFollow < 0.5f * kCell);        // the bud keeps its place on the body: dragged
  CHECK(worstCord < 0.05f);                 // through the cord bone, held at its rest length

  // Abscission: the last step and the cut. No cell of the child jumps by a cell or more. The
  // child keeps the bud's pose at release (docs/RESEARCH-LOG.md 2026-11-26 (d); exact continuity
  // is test_body_continuity's); what is printed here is one whole tick, the parent's motion and
  // the last build step included.
  std::map<std::uint32_t, std::pair<float, float>> lastPose;  // locus id -> position
  const auto& bud = parent.buds.front();
  for (std::size_t i = 0; i < bud.builtNodeIds.size(); ++i) {
    if (const evolab::SkeletonNode* node = parent.findNode(bud.builtNodeIds[i])) {
      lastPose[bud.genome.morphology.loci[i].nodeId] = {node->worldX, node->worldZ};
    }
  }
  tank.step();
  if (tank.population.lastReproductionReport().births != 1) {
    // The cut fails at the world entropy rate and then makes a colony (nothing is released).
    WARN("no birth on the last step (failed cut: colony); abscission continuity not measured");
    return;
  }
  const evolab::Organism* child = nullptr;
  for (const evolab::Organism& organism : tank.population.organisms()) {
    if (organism.id != id) {
      child = &organism;
    }
  }
  REQUIRE(child != nullptr);
  float worstJump = 0.0f;
  for (const evolab::SkeletonNode& node : child->nodes) {
    const auto it = lastPose.find(node.id);
    if (it != lastPose.end()) {
      worstJump = std::max(worstJump, std::hypot(node.worldX - it->second.first,
                                                 node.worldZ - it->second.second));
    }
  }
  std::cout << "[steric 6] abscission worstJump=" << worstJump << '\n';
  CHECK(worstJump < kCell);
  // A newborn keeps the bud's pose, which the parent's solve kept a diameter apart; its own
  // body step keeps it so.
  const std::uint32_t childId = child->id;
  tank.step();
  child = tank.population.findById(childId);
  REQUIRE(child != nullptr);
  CHECK(minLiveCellDistance(*child) >= kCell - kContactTol);
}
