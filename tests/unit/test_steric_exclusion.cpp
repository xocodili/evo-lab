// Steric exclusion (excluded volume), 2026-11-26; on engine::core::collision since
// 2026-11-26 (collision-and-axon-bones-v1, step 1).
//
// World physics: no two cells closer than one cell diameter (the world cell size), centre to
// centre, within a body (adjacent and non-adjacent cells) and between bodies: every cell is a
// circle collider of radius half the cell size. Energon is not a body. Solved as hard position
// projections in the bone-constraint iterations (no stiffness), with continuous detection over
// each tick's motion so a cell cannot cross another within one tick.

#include "support/BudProgram.hpp"
#include "engine/core/kinematics/ArticulatedDynamics.hpp"
#include "engine/core/kinematics/BoneDistanceConstraint.hpp"
#include "engine/core/kinematics/ForwardKinematics.hpp"
#include "engine/core/kinematics/KinematicSkeleton.hpp"
#include "engine/core/collision/Collision.hpp"

#include "sim/BarrenWorld.hpp"
#include "sim/CellConstants.hpp"
#include "sim/CellPopulation.hpp"
#include "sim/Chaos.hpp"
#include "sim/CollisionRules.hpp"
#include "sim/Energon.hpp"
#include "sim/OrganismKinematicBirth.hpp"
#include "sim/OrganismParthenogenesis.hpp"
#include "sim/SimConfig.hpp"
#include "sim/StemPhysicsConstants.hpp"
#include "sim/Tide.hpp"
#include "sim/WorldConstants.hpp"
#include "harness/FeedbagHarness.hpp"
#include "support/BuildProvision.hpp"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <optional>
#include <array>
#include <cmath>
#include <iostream>
#include <map>
#include <random>
#include <span>
#include <tuple>
#include <vector>

namespace {

// Fixture (D159, 2026-12-01): a body that swims moves at its real, overdamped speed (about 0.05
// world units a byte of thrust), so a case that shoves bodies itself first holds every flagellum
// (its drives zero): the shove, not the body's own swimming, sets where it goes.
void holdFlagella(evolab::Organism& organism) {
  for (evolab::SkeletonNode& n : organism.nodes) {
    for (std::size_t s = 0; s < n.socketTypes.size(); ++s) {
      if (n.socketTypes[s] != evolab::SocketType::Flagellum) {
        continue;
      }
      for (evolab::RegisterTemplate& t : n.energyRegister.templates) {
        t.drive[s] = 0.0f;
      }
    }
  }
}

namespace kin = engine::core::kinematics;
namespace col = engine::core::collision;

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
  config.supply = 0.0f;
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
    energon.tick(world, 1.0f, kCell, kHeight);
    feedbag.supply(population, energon, kCell, world.tickCount());
    population.tick(world, energon, kCell, kHeight, 1.0f);
  }
};

}  // namespace

TEST_CASE("steric 1: a body forced into a fold keeps every cell a diameter apart",
          "[steric][kinematics][engine][part][gate1]") {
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
    params.cellColliderRadius = steric ? 0.5f * kDiameter : 0.0f;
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

  SECTION("a fold placed in one step (cells already crossed) is a stable jam, not resolved: "
          "bones keep their length, the overlap stays as it was, nothing snaps") {
    // The exception to this case's title, named as one (2026-11-28; QA 2026-11-27 minor 7). A pose
    // that has already passed through itself cannot be untangled by excluding points. Until
    // 2026-11-27 the step ended with exclusion-only sweeps, so this section asserted that the
    // cells ended a diameter apart: they did, on bones stretched by 0.74 (0.91 after a few steps),
    // which the next FK put back at rest length, so the body snapped back every tick. That was
    // the B1 tear (review 2026-11-26 (j)). Now collision and bones are solved together and the
    // bones have the last word: every step ends at rest length, and the overlap the jam cannot
    // undo stays visible as overlap. Asserted: the overlap is real (closer than a diameter: the
    // jam is reported, not hidden), every bone is at rest length on every step, and the closest
    // pair holds still within 0.05 of its first value on every step (no snapping either way).
    auto nodes = freshNodes();
    kin::ArticulatedBodyState state = foldedState();
    float worstBone = 0.0f;
    float firstPair = 0.0f;
    float worstPair = 1.0e30f;
    float bestPair = 0.0f;
    for (int tick = 0; tick < 20; ++tick) {
      runStep(true, true, nodes, state, {});
      worstBone = std::max(worstBone, kin::maxBoneLengthError(skeleton, std::span(nodes)));
      if (tick == 0) {
        firstPair = minPairDistance(nodes);
      }
      worstPair = std::min(worstPair, minPairDistance(nodes));
      bestPair = std::max(bestPair, minPairDistance(nodes));
    }
    INFO("first pair " << firstPair << " closest pair " << worstPair << " widest closest pair "
                       << bestPair << " worst bone " << worstBone);
    CHECK(firstPair < kDiameter - kContactTol);  // a jam: the overlap is there to see
    CHECK(worstBone < 1.0e-3f);
    CHECK(worstPair >= firstPair - 0.05f);
    CHECK(bestPair <= firstPair + 0.05f);
  }
}

TEST_CASE("steric 2: the cross-body broad phase finds exactly the brute-force contacts",
          "[steric][kinematics][engine][part][gate1]") {
  std::mt19937 rng(7);
  std::uniform_real_distribution<float> pos(-12.0f, 12.0f);
  std::vector<kin::KinematicNodePose> nodes(240);
  constexpr float kDiameter = 1.2f;
  for (std::size_t i = 0; i < nodes.size(); ++i) {
    nodes[i] = {static_cast<std::uint32_t>(i + 1), pos(rng), 0.0f, pos(rng)};
  }
  auto colliders = [&]() {
    std::vector<col::Collider> out;
    for (std::size_t i = 0; i < nodes.size(); ++i) {
      const col::Vec2 p{nodes[i].worldX, nodes[i].worldZ};
      out.push_back(col::Collider::circle(p, p, 0.5f * kDiameter,
                                          static_cast<std::uint32_t>(i / 4)));  // 60 bodies of 4
    }
    return out;
  };
  std::size_t brute = 0;
  for (std::size_t i = 0; i < nodes.size(); ++i) {
    for (std::size_t j = i + 1; j < nodes.size(); ++j) {
      if (i / 4 != j / 4 &&
          std::hypot(nodes[j].worldX - nodes[i].worldX, nodes[j].worldZ - nodes[i].worldZ) <
              kDiameter) {
        ++brute;
      }
    }
  }
  REQUIRE(brute > 0);
  col::ContactScratch scratch;
  col::CollectParams params;
  params.detection = col::Detection::Discrete;
  params.cellSize = kDiameter;
  std::vector<col::Collider> list = colliders();
  CHECK(col::collectContacts(std::span<const col::Collider>(list), col::DifferentBodies{}, params,
                             scratch) == brute);

  // Resolving them leaves no pair of different bodies closer than a diameter (dense random
  // packing needs a few sweeps; new contacts made by a push are collected again).
  for (int round = 0; round < 64; ++round) {
    list = colliders();
    if (col::collectContacts(std::span<const col::Collider>(list), col::DifferentBodies{}, params,
                             scratch) == 0) {
      break;
    }
    for (int sweep = 0; sweep < 16; ++sweep) {
      int corrected = 0;
      for (const col::Contact& contact : scratch.contacts) {
        corrected += col::projectMinDistance(nodes[contact.a], nodes[contact.b], 1.0f, 1.0f,
                                             kDiameter)
                         ? 1
                         : 0;
      }
      if (corrected == 0) {
        break;
      }
    }
  }
  float worst = 1.0e30f;
  for (std::size_t i = 0; i < nodes.size(); ++i) {
    for (std::size_t j = i + 1; j < nodes.size(); ++j) {
      if (i / 4 != j / 4) {
        worst = std::min(worst, std::hypot(nodes[j].worldX - nodes[i].worldX,
                                           nodes[j].worldZ - nodes[i].worldZ));
      }
    }
  }
  CHECK(worst >= kDiameter - kContactTol);
}

TEST_CASE("steric 3: two campers pushed together separate to at least a diameter",
          "[steric][kinematics][part][gate1]") {
  StillTank tank;
  const std::uint32_t a = tank.seedAt(tank.siteX, tank.siteZ, 42);
  const std::uint32_t b = tank.seedAt(tank.siteX + 8.0f * kCell, tank.siteZ, 43);
  holdFlagella(*tank.population.findById(a));
  holdFlagella(*tank.population.findById(b));
  REQUIRE(tank.population.organisms().size() == 2);
  REQUIRE(minCrossOrganismDistance(tank.population.organisms()) > kCell);

  // Push b at a, 0.1 world units a tick for 150 ticks (it travels well past a's position), as
  // a rigid shove of its whole body before each tick.
  const float aStartX = tank.population.findById(a)->rootWorldX();
  const float aStartZ = tank.population.findById(a)->rootWorldZ();
  const float pushX0 = aStartX - tank.population.findById(b)->rootWorldX();
  const float pushZ0 = aStartZ - tank.population.findById(b)->rootWorldZ();
  const float pushLen0 = std::hypot(pushX0, pushZ0);
  bool contactAtEnd = false;
  float worstCross = 1.0e30f;
  float worstIntra = 1.0e30f;
  float closestCentres = 1.0e30f;
  int contactTicks = 0;
  int firstContact = -1;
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
    contactAtEnd = tank.population.lastStericReport().contactPairs > 0;
    if (contactAtEnd) {
      ++contactTicks;
      firstContact = firstContact < 0 ? t : firstContact;
    }
    worstCross = std::min(worstCross, minCrossOrganismDistance(tank.population.organisms()));
    for (const evolab::Organism& organism : tank.population.organisms()) {
      worstIntra = std::min(worstIntra, minLiveCellDistance(organism));
    }
  }
  const int pressTicks = firstContact < 0 ? 0 : 150 - firstContact;
  // How far b's root got along the original push line, measured from a's starting centre.
  const evolab::Organism* pushedEnd = tank.population.findById(b);
  REQUIRE(pushedEnd != nullptr);
  const float pastCentre = ((pushedEnd->rootWorldX() - aStartX) * pushX0 +
                            (pushedEnd->rootWorldZ() - aStartZ) * pushZ0) /
                           pushLen0;
  std::cout << "[steric 3] closestRoots=" << closestCentres << " contactTicks=" << contactTicks
            << " firstContact=" << firstContact << " pressTicks=" << pressTicks
            << " pastCentre=" << pastCentre << " contactAtEnd=" << contactAtEnd
            << " worstCross=" << worstCross << " worstIntra=" << worstIntra << '\n';
  // They were pressed together. Until 2026-11-26 this read closestRoots < 2 cells (how close the
  // two roots get depends on how b slides round a, which continuous detection changed); then
  // only "in contact on 50 of 150 ticks", which a glancing pass also meets (audit 2026-11-27).
  // Since 2026-11-28 the pressure itself (audit 2026-11-27): once they touch, the shove keeps
  // them in contact on a majority of the remaining push ticks, for at least 30 ticks; and at the
  // end b is still held against a or has been pushed past a's starting centre line (slid round
  // it), so the separation below is held against pressure, not reached by drifting apart.
  REQUIRE(firstContact >= 0);
  CHECK(pressTicks >= 30);
  CHECK(contactTicks * 2 > pressTicks);
  CHECK((contactAtEnd || pastCentre > 0.0f));
  CHECK(worstCross >= kCell - kContactTol);
  CHECK(worstIntra >= kCell - kContactTol);
}

TEST_CASE("steric 4: a gen-0 camper at rest is unchanged by the exclusion",
          "[steric][kinematics][part][gate1]") {
  StillTank tank;
  const std::uint32_t id = tank.seedAt(tank.siteX, tank.siteZ, 42);
  evolab::Organism& camper = *tank.population.findById(id);
  // Rest pose: bones of ~1.05 cell sizes, so no pair of cells is in contact.
  CHECK(minLiveCellDistance(camper) > kCell);

  camper.updateKinematics(tank.world, kCell, kHeight);
  REQUIRE(camper.kinematicsSkeletonScratchValid_);
  const kin::KinematicSkeleton skeleton = camper.kinematicsSkeletonScratch_;

  // The same body step with and without the exclusion: bit-identical poses and joint state.
  auto stepCopy = [&](float cellColliderRadius) {
    evolab::Organism copy = camper;
    kin::ArticulatedStepParams params;
    params.cellDrag = evolab::kCellWaterDrag;  // the overdamped body step (D159)
    params.boneConstraintIterations = evolab::kBoneDistanceConstraintIterations;
    params.cellColliderRadius = cellColliderRadius;
    params.collisionPairFilter = &evolab::organismCollisionFilter();
    for (int t = 0; t < 200; ++t) {
      REQUIRE(kin::stepArticulatedBody(skeleton, copy.bodyDynamics, std::span(copy.nodes),
                                       std::span<const kin::MuscleCommand>{},
                                       std::span<const kin::ExternalImpulse>{}, params,
                                       [](float, float) { return 0.0f; }));
    }
    return copy;
  };
  const evolab::Organism with = stepCopy(evolab::cellColliderRadius(kCell));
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

TEST_CASE("steric 5: the mouth still bites food it touches", "[steric][kinematics][taste][part][gate1]") {
  StillTank tank;
  const std::uint32_t id = tank.seedAt(tank.siteX, tank.siteZ, 42);
  // A second camper parked against the first: bodies in contact must not block the bite.
  tank.seedAt(tank.siteX + 0.6f, tank.siteZ - 0.4f, 43);
  tank.feedbag.attach(id);
  int biteTicks = 0;
  // What its mouth took from the field (the organism's world ledger, D55): it outlives the mouth.
  // (fx 2026-11-30: was the sum of the cells' ledgerIngested at the end, which loses the mouth's
  // when the mouth dies and is deleted: since the merge of 2026-11-29 the mouth here bites a
  // string of cold vent pellets, value-1 bytes from the vents, at kBiteCost a byte, which puts it
  // past its grace in one tick, about tick 15.)
  const std::uint64_t ingestedBefore = tank.population.findById(id)->ledgerFromField;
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
  const evolab::Organism& after = *tank.population.findById(id);
  const std::uint64_t ingestedAfter = after.ledgerFromField;
  const bool mouthAlive = std::any_of(after.nodes.begin(), after.nodes.end(), [](const auto& n) {
    return n.alive && n.neuron == evolab::NeuronType::Mouth;
  });
  std::cout << "[steric 5] biteTicks=" << biteTicks << " ingested=" << (ingestedAfter - ingestedBefore)
            << " mouthAlive=" << mouthAlive << '\n';
  CHECK(biteTicks > 0);
  CHECK(ingestedAfter > ingestedBefore);
}

TEST_CASE("steric 6: through gestation the parent drags its bud and they never overlap",
          "[steric][kinematics][budding][part][.aspire]") {
  for (int extraTicks = 0; extraTicks < 20; ++extraTicks) {
    StillTank tank;
    const std::uint32_t id = tank.seedAt(tank.siteX, tank.siteZ, 42);
    evolab::Organism& parent = *tank.population.findById(id);

    // Start a bud and build every step but the last (test_budding's fixture pattern), so the bud
    // stays attached on its cord while the parent moves.
    evolab::Rng rng = evolab::chaosSpawnRng(7, 99);
    // The copy's structural dial 0 (jitter at the world's): since D180 (2026-12-04) the program
    // mutates at the structural dial and most changed programs do not build the kite; this test
    // is about the dragged bud, not the program.
    evolab::ParthenogenesisPassOptions jitterOnly;
    jitterOnly.copyRates =
        evolab::GenomeCopyRates{evolab::chaosJitterRate(evolab::kEntropyRate), 0.0f};
    REQUIRE(evolab::initiateBud(parent, parent.computerNodeId, kCell, 1, evolab::kEntropyRate, rng,
                                jitterOnly));
    evolab::SkeletonNode* placenta = parent.findNode(parent.buds.front().placentaNodeId);
    REQUIRE(placenta != nullptr);
    placenta->store.assign(evolab::kParthenogenesisChildEndowmentBytes +
        evolab::testsupport::provisionForBuild(parent),
        evolab::kNeuronConfidenceNeutral);
    placenta->ledgerBirthIn += placenta->store.size();
    const std::size_t steps = parent.buds.front().genome.fruiting.buildOrder.size();
    REQUIRE(steps >= 2);
    while (parent.buds.front().nextStep + 1 < steps) {
      REQUIRE(evolab::testsupport::growNextBudCell(parent, 0, evolab::kEntropyRate, rng));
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
      for (const evolab::SkeletonLink& link : parent.skeletonLinks()) {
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
    // The parent's frame before the tick (its mouth and yaw): the jump is measured net of the
    // body's own rigid motion over the tick (a tumble on that tick turns the whole body, bud
    // included, by up to ~0.7 rad: 2.2 at the bud for the draw this build makes).
    const evolab::SkeletonNode* mouthBefore = parent.findNode(parent.rootNodeId);
    REQUIRE(mouthBefore != nullptr);
    const float frameX = mouthBefore->worldX;
    const float frameZ = mouthBefore->worldZ;
    const float frameYaw = parent.bodyDynamics.rootWorldYaw;
    const auto& bud = parent.buds.front();
    for (std::size_t i = 0; i < bud.builtNodeIds.size(); ++i) {
      if (const evolab::SkeletonNode* node = parent.findNode(bud.builtNodeIds[i])) {
        lastPose[bud.genome.morphology.loci[i].nodeId] = {node->worldX, node->worldZ};
      }
    }
    // The cut fails at the world entropy rate and then makes a colony (nothing is released).
    // Until 2026-11-28 a failed cut ended the case with a WARN, so the abscission half could be
    // skipped silently. Now the whole fixture is rebuilt with the world clock advanced by 1, 2,
    // ... ticks before the cut tick (the world's tick seed draws the cut; nothing else in the
    // still tank moves), and the first that cuts clean is measured: the half always runs.
    for (int k = 0; k < extraTicks; ++k) {
      tank.world.tick();
    }
    tank.step();
    if (tank.population.lastReproductionReport().births != 1) {
      continue;  // a failed cut: a colony; draw the cut again
    }
    StillTank& born = tank;
    const evolab::Organism* child = nullptr;
    for (const evolab::Organism& organism : born.population.organisms()) {
      if (organism.id != id) {
        child = &organism;
      }
    }
    REQUIRE(child != nullptr);
    const evolab::Organism* after = born.population.findById(id);
    REQUIRE(after != nullptr);
    const evolab::SkeletonNode* mouthAfter = after->findNode(after->rootNodeId);
    REQUIRE(mouthAfter != nullptr);
    const float turn = after->bodyDynamics.rootWorldYaw - frameYaw;
    const float c = std::cos(turn);
    const float sn = std::sin(turn);
    float worstJump = 0.0f;     // in the world
    float worstInFrame = 0.0f;  // net of the parent's rigid motion over the tick
    for (const evolab::SkeletonNode& node : child->nodes) {
      const auto it = lastPose.find(node.id);
      if (it != lastPose.end()) {
        worstJump = std::max(worstJump, std::hypot(node.worldX - it->second.first,
                                                   node.worldZ - it->second.second));
        const float lx = it->second.first - frameX;
        const float lz = it->second.second - frameZ;
        const float carriedX = mouthAfter->worldX + lx * c + lz * sn;
        const float carriedZ = mouthAfter->worldZ + lz * c - lx * sn;
        worstInFrame = std::max(worstInFrame,
                                std::hypot(node.worldX - carriedX, node.worldZ - carriedZ));
      }
    }
    std::cout << "[steric 6] abscission worstJump=" << worstJump << " inBodyFrame=" << worstInFrame
              << " parentTumbled=" << after->lastTumbled << " extraTicks=" << extraTicks << '\n';
    CHECK(worstInFrame < kCell);
    // A newborn keeps the bud's pose, which the parent's solve kept a diameter apart; its own
    // body step keeps it so.
    const std::uint32_t childId = child->id;
    born.step();
    child = born.population.findById(childId);
    REQUIRE(child != nullptr);
    CHECK(minLiveCellDistance(*child) >= kCell - kContactTol);
    return;
  }
  FAIL("no clean cut in 20 draws of the cut (each fails with p = 3%)");
}

TEST_CASE("steric 7: a joint swung across a neighbour in one tick stays on its side (purse)",
          "[steric][kinematics][engine][part][gate1]") {
  // Five-cell chain (bones 1.05, diameter 1.0, as steric 1), root pinned, curled so that cell 5
  // lies beside cell 1. A hard muscle (stiffness 1, no damping) then turns the last joint by
  // +1.16 rad in one tick, which swings cell 5 about cell 4 straight across cell 1: the body
  // folding through itself and snapping shut "like a purse". Excluding positions only at the
  // end of the tick then holds cell 5 on the wrong side of cell 1.
  constexpr float kDiameter = 1.0f;
  std::vector<kin::KinematicBone> bones;
  for (std::uint32_t i = 1; i <= 4; ++i) {
    bones.push_back({i, i + 1, 1.05f, 0.0f});
  }
  const kin::KinematicSkeleton skeleton = kin::KinematicSkeleton::buildFromBones(bones, 1);

  // Which side of the line cell 4 -> cell 1 cell 5 is on (the swing's pivot is cell 4).
  auto side = [](const std::array<kin::KinematicNodePose, 5>& n) {
    return (n[0].worldX - n[3].worldX) * (n[4].worldZ - n[3].worldZ) -
           (n[0].worldZ - n[3].worldZ) * (n[4].worldX - n[3].worldX);
  };
  auto run = [&](bool continuous, int extraTicks, std::array<kin::KinematicNodePose, 5>& nodes,
                 float& startSide, float& worstPair) {
    for (std::uint32_t i = 0; i < 5; ++i) {
      nodes[i] = {};
      nodes[i].id = i + 1;
    }
    kin::ArticulatedBodyState state = kin::ArticulatedBodyState::zeros(skeleton.jointCount());
    state.jointYawDelta[2] = 1.28f;
    state.jointYawDelta[3] = 0.65f;
    state.jointYawDelta[4] = 1.44f;
    kin::ArticulatedStepParams params;
    params.linearDrag = 0.0f;
    params.yawDamping = 0.0f;
    params.cellColliderRadius = 0.5f * kDiameter;
    params.continuousCollision = continuous;
    const auto flat = [](float, float) { return 0.0f; };
    // Pose the curl (FK from the joint state; nothing in contact).
    REQUIRE(kin::stepArticulatedBody(skeleton, state, std::span(nodes),
                                     std::span<const kin::MuscleCommand>{},
                                     std::span<const kin::ExternalImpulse>{}, params, flat));
    REQUIRE(minPairDistance(nodes) > 1.04f * kDiameter);  // bones 1.05, nothing closer
    startSide = side(nodes);
    const std::vector<kin::MuscleCommand> swing{{4, state.jointYawDelta[4] + 1.16f, 1.0f, 0.0f}};
    worstPair = 1.0e30f;
    for (int tick = 0; tick <= extraTicks; ++tick) {
      REQUIRE(kin::stepArticulatedBody(skeleton, state, std::span(nodes),
                                       std::span<const kin::MuscleCommand>(swing),
                                       std::span<const kin::ExternalImpulse>{}, params, flat));
      worstPair = std::min(worstPair, minPairDistance(nodes));
    }
  };

  std::array<kin::KinematicNodePose, 5> nodes{};
  float startSide = 0.0f;
  float worstPair = 0.0f;

  SECTION("end pose only: cell 5 ends on the wrong side of cell 1 (the test can fail)") {
    run(false, 0, nodes, startSide, worstPair);
    CHECK(startSide * side(nodes) < 0.0f);
    CHECK(worstPair >= kDiameter - kContactTol);  // the point exclusion itself holds
  }
  SECTION("continuous: cell 5 stops against cell 1 on the side it came from") {
    run(true, 0, nodes, startSide, worstPair);
    INFO("start side " << startSide << " end side " << side(nodes));
    CHECK(startSide * side(nodes) > 0.0f);
    CHECK(worstPair >= kDiameter - kContactTol);
    CHECK(kin::maxBoneLengthError(skeleton, std::span(nodes)) < 0.05f);
    CHECK(nodes[0].worldX == 0.0f);  // root pinned
    CHECK(nodes[0].worldZ == 0.0f);
  }
  SECTION("continuous: the muscle keeps pulling for 60 ticks and the purse stays open") {
    run(true, 60, nodes, startSide, worstPair);
    CHECK(startSide * side(nodes) > 0.0f);
    CHECK(worstPair >= kDiameter - kContactTol);
  }
}

TEST_CASE("steric 8: two campers driven through each other in one tick do not jam",
          "[steric][kinematics][part][gate1]") {
  StillTank tank;
  const std::uint32_t a = tank.seedAt(tank.siteX, tank.siteZ, 42);
  const std::uint32_t b = tank.seedAt(tank.siteX + 6.0f * kCell, tank.siteZ, 43);
  REQUIRE(minCrossOrganismDistance(tank.population.organisms()) > kCell);

  auto centre = [](const evolab::Organism& o) {
    float x = 0.0f;
    float z = 0.0f;
    for (const evolab::SkeletonNode& n : o.nodes) {
      x += n.worldX;
      z += n.worldZ;
    }
    const float count = static_cast<float>(o.nodes.size());
    return std::pair<float, float>{x / count, z / count};
  };
  const auto [ax, az] = centre(*tank.population.findById(a));
  const auto [bx, bz] = centre(*tank.population.findById(b));
  const float len = std::hypot(ax - bx, az - bz);
  const float ux = (ax - bx) / len;  // from b toward a
  const float uz = (az - bz) / len;

  // b driven at a at a reachable speed: the physical top speed, a full flagellum's 0.48 units a
  // tick (D159). Until 2026-12-02 the scenario imposed twice the gap (13.4 units) in one tick,
  // about 28 times anything a body can reach. Each tick's travel is imposed for that step only
  // (overdamped, D159: no momentum), every tick until b has had travel enough to pass through a
  // twice over; the sweep must stop it against a or let it slide by, never through: no tick
  // leaves the two overlapping, and no tick carries b further along its path than its own travel
  // (a tunnel through a would be a jump of a's width). Over the run b may slide all the way past
  // a's flank, so how far past a's centre it ends is printed, not asserted (it was, for the one
  // tick of the old scenario).
  evolab::Organism* pushed = tank.population.findById(b);
  constexpr float kTopSpeed = 0.48f;  // D159's measured full-flagellum swim, units a tick
  const int pushTicks = static_cast<int>(std::ceil(2.0f * len / kTopSpeed));
  std::size_t swept = 0;
  std::size_t crossings = 0;
  int worstSubsteps = 0;
  float worstSide = 1.0e30f;
  float worstAfterTick = 1.0e30f;
  float worstAdvance = 0.0f;  // b's centre along its path in one tick
  for (int t = 0; t < pushTicks; ++t) {
    const auto [bx0, bz0] = centre(*tank.population.findById(b));
    pushed = tank.population.findById(b);
    pushed->bodyDynamics.rootVelX = ux * kTopSpeed;
    pushed->bodyDynamics.rootVelZ = uz * kTopSpeed;
    tank.step();
    const auto [ax1, az1] = centre(*tank.population.findById(a));
    const auto [bx1, bz1] = centre(*tank.population.findById(b));
    // How far b's centre is back from a's along b's path: b may slide along a's flank, so a
    // little past a's centre is not a crossing; more than a cell past is.
    worstSide = std::min(worstSide, (bx1 - ax1) * -ux + (bz1 - az1) * -uz);
    worstAdvance = std::max(worstAdvance, (bx1 - bx0) * ux + (bz1 - bz0) * uz);
    worstAfterTick = std::min(worstAfterTick, minCrossOrganismDistance(tank.population.organisms()));
    swept += tank.population.lastStericReport().sweptContacts;
    crossings += tank.population.lastStericReport().crossings;
    worstSubsteps = std::max(worstSubsteps, tank.population.lastStericReport().substeps);
  }
  std::cout << "[steric 8] gap=" << len << " pushTicks=" << pushTicks
            << " worstSide=" << worstSide << " worstAdvance=" << worstAdvance
            << " minCross=" << worstAfterTick << " swept=" << swept
            << " crossings=" << crossings << " worstSubsteps=" << worstSubsteps << '\n';
  CHECK(swept > 0);  // contacts met during the motion: the sweep was exercised
  // The sub-step count is clamped at kMaxCrossBodySubsteps (CollisionRules.hpp). At the clamp a
  // sub-step is longer than half the thinnest meeting pair's radius, so the guarantee the pass is
  // built on (no shape can pass another within a sub-step) would not hold; at a reachable speed
  // it must stay below it.
  CHECK(worstSubsteps < evolab::kMaxCrossBodySubsteps);
  CHECK(worstAdvance <= kTopSpeed + kContactTol);  // never further than its own travel: no jump
  CHECK(worstAfterTick >= kCell - kContactTol);

  // The velocity left over keeps b pressing on a (then both swim on); no tick lets them
  // overlap.
  float worst = 1.0e30f;
  for (int t = 0; t < 100; ++t) {
    tank.step();
    worst = std::min(worst, minCrossOrganismDistance(tank.population.organisms()));
  }
  CHECK(worst >= kCell - kContactTol);
}

TEST_CASE("steric 10: three bodies in a mutual contact resolve identically under all six "
          "orderings",
          "[steric][kinematics][order][part][gate1]") {
  // Three gen-0 kites at the corners of a triangle, each moved toward the centre in one tick, so
  // that every pair of them ends in contact. The cross-body pass is run on the six orderings of
  // the population, and on each with every body's cells and axons in reverse order too: every
  // cell must end at the same place to the bit, and the pass report must be the same (law 2 at
  // the part level; 2026-11-28, the pass made simultaneous). Two travels: one that ends in
  // overlap after a few sub-steps and one sub-stepped through bone crossings, both below the
  // sub-step clamp (so the no-tunnelling bound holds).
  StillTank tank;
  const std::array<std::uint32_t, 3> ids{7u, 3u, 12u};  // not in corner order
  constexpr float kStartRadius = 2.4f;
  struct Body {
    evolab::Organism organism;
    float dirX = 0.0f;  // unit, toward the centre
    float dirZ = 0.0f;
  };
  std::vector<Body> bodies;
  for (std::size_t k = 0; k < ids.size(); ++k) {
    const float angle = 0.3f + static_cast<float>(k) * 6.2831853f / 3.0f;
    const float x = tank.siteX + std::sin(angle) * kStartRadius;
    const float z = tank.siteZ + std::cos(angle) * kStartRadius;
    const float yaw = 0.7f * static_cast<float>(k) + 0.2f;
    evolab::Organism organism = evolab::makeCamperOrganism(
        ids[k], x, z, 1.0f, 100000, 0, evolab::nominalBoneLength(kCell), yaw);
    organism.alive = true;
    evolab::Rng rng(5 + k);
    organism.finalizeSpawn(evolab::kEntropyRate, rng);
    evolab::initializeArticulatedSpawnPose(organism, tank.world, kCell, kHeight, yaw);
    bodies.push_back({organism, -std::sin(angle), -std::cos(angle)});
  }

  using Pose = std::map<std::pair<std::uint32_t, std::uint32_t>, std::pair<float, float>>;
  struct Outcome {
    Pose pose;
    std::tuple<std::size_t, std::size_t, std::size_t, int, int> report;
    bool operator==(const Outcome& other) const {
      return pose == other.pose && report == other.report;
    }
  };
  // Every pair of bodies has a cell pair closer than a diameter (at the end pose, before the
  // pass), and the closest cross-body pair after it.
  bool mutualContact = true;
  float worstAfter = 1.0e30f;
  const auto run = [&](const std::array<std::size_t, 3>& order, bool reverseInside,
                       float travel) {
    std::vector<evolab::Organism> population;
    for (const std::size_t k : order) {
      population.push_back(bodies[k].organism);
      if (reverseInside) {
        std::reverse(population.back().nodes.begin(), population.back().nodes.end());
        std::reverse(population.back().neuralAxons.begin(), population.back().neuralAxons.end());
      }
    }
    evolab::PopulationStericScratch scratch;
    evolab::capturePopulationStartPose(population, scratch);
    for (std::size_t i = 0; i < population.size(); ++i) {
      const Body& body = bodies[order[i]];
      for (evolab::SkeletonNode& node : population[i].nodes) {
        node.worldX += body.dirX * travel;
        node.worldZ += body.dirZ * travel;
      }
    }
    for (std::size_t i = 0; i < population.size(); ++i) {
      for (std::size_t j = i + 1; j < population.size(); ++j) {
        mutualContact = mutualContact &&
                        minCrossOrganismDistance({population[i], population[j]}) < kCell;
      }
    }
    const evolab::PopulationStericReport report =
        evolab::resolvePopulationStericExclusion(population, tank.world, kCell, kHeight, scratch);
    worstAfter = std::min(worstAfter, minCrossOrganismDistance(population));
    Outcome out;
    for (const evolab::Organism& organism : population) {
      for (const evolab::SkeletonNode& node : organism.nodes) {
        out.pose[{organism.id, node.id}] = {node.worldX, node.worldZ};
      }
    }
    out.report = {report.contactPairs, report.sweptContacts, report.crossings, report.substeps,
                  report.bodiesMoved};
    return out;
  };

  for (const float travel : {1.1f, 1.4f}) {
    mutualContact = true;
    worstAfter = 1.0e30f;
    const Outcome reference = run({0, 1, 2}, false, travel);
    int orderings = 0;
    int same = 0;
    std::array<std::size_t, 3> order{0, 1, 2};
    do {
      for (const bool reverseInside : {false, true}) {
        ++orderings;
        same += run(order, reverseInside, travel) == reference ? 1 : 0;
      }
    } while (std::next_permutation(order.begin(), order.end()));
    const int substeps = std::get<3>(reference.report);
    std::cout << "[steric 10] travel=" << travel << " contacts=" << std::get<0>(reference.report)
              << " crossings=" << std::get<2>(reference.report) << " substeps=" << substeps
              << " bodiesMoved=" << std::get<4>(reference.report) << " mutualContact="
              << mutualContact << " same=" << same << "/" << orderings
              << " worstAfter=" << worstAfter << '\n';
    REQUIRE(mutualContact);
    CHECK(std::get<4>(reference.report) == 3);
    CHECK(orderings == 12);
    CHECK(same == orderings);
    CHECK(worstAfter >= kCell - kContactTol);
    CHECK(substeps > 1);
    CHECK(substeps < evolab::kMaxCrossBodySubsteps);
  }
}

TEST_CASE("steric 9: collision response rules (pair classes)", "[steric][collision][part][gate1]") {
  using evolab::ColliderClass;
  const auto cell = [](std::uint32_t body, std::uint32_t id) {
    return col::Collider::circle({}, {}, 0.6f, body, id,
                                 static_cast<std::uint8_t>(ColliderClass::Cell));
  };
  const auto bone = [](std::uint32_t body, std::uint32_t end0, std::uint32_t end1) {
    return col::Collider::capsule({}, {}, {}, {}, evolab::kBoneColliderRadius, body, end0, end1,
                                  static_cast<std::uint8_t>(ColliderClass::Bone));
  };
  CHECK(evolab::cellColliderRadius(evolab::kWorldCellSize) == 0.6f);
  CHECK(evolab::kBoneColliderRadius == 0.06f);

  // Within one organism.
  CHECK(evolab::collidersRespond(cell(0, 1), cell(0, 2)));        // cell-cell solid
  CHECK_FALSE(evolab::collidersRespond(bone(0, 1, 2), cell(0, 1)));  // own end cell
  CHECK_FALSE(evolab::collidersRespond(cell(0, 2), bone(0, 1, 2)));
  CHECK(evolab::collidersRespond(bone(0, 1, 2), cell(0, 3)));     // another cell: solid
  CHECK_FALSE(evolab::collidersRespond(bone(0, 1, 2), bone(0, 2, 3)));  // share cell 2
  // Bones of one body pass over each other (D80, 2026-11-27): until then two bones sharing no
  // cell were solid against each other.
  CHECK_FALSE(evolab::collidersRespond(bone(0, 1, 2), bone(0, 3, 4)));  // share none: pass over
  CHECK_FALSE(evolab::collidersRespond(bone(0, 1, 3), bone(0, 2, 4)));  // the kite's diagonals
  // Between organisms everything is solid, even with matching ids.
  CHECK(evolab::collidersRespond(bone(0, 1, 2), cell(1, 1)));
  CHECK(evolab::collidersRespond(bone(0, 1, 2), bone(1, 2, 3)));
  CHECK(evolab::collidersRespond(cell(0, 1), cell(1, 1)));
  // The cross-body pass leaves pairs of one organism to that organism's own step.
  CHECK_FALSE(evolab::CrossOrganismCollisionFilter{}(cell(0, 1), cell(0, 2)));
  CHECK(evolab::CrossOrganismCollisionFilter{}(cell(0, 1), cell(1, 2)));
  CHECK_FALSE(evolab::CrossOrganismCollisionFilter{}(bone(0, 1, 2), cell(0, 1)));
}
