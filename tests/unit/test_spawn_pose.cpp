// Gen-0 rest pose is heading-invariant (2026-11-25).
//
// A bone's SkeletonLink::jointAngle is its direction in the body's link frame; the FK solver
// reads a bind as a turn from the parent bone. When the authored directions were handed to the
// solver unconverted, every joint bent by the spawn heading: straight at heading 0, folded back
// on itself near pi. The spawn heading belongs to the root only, so a gen-0 camper is the same
// kite (since 2026-11-27, D79; before, the colinear torpedo chain M-P-C-A) at every heading, and
// so is a budded child whatever way its parent faces.

#include "support/BudProgram.hpp"
#include "sim/BarrenWorld.hpp"
#include "sim/CampTopology.hpp"
#include "sim/Chaos.hpp"
#include "sim/Energon.hpp"
#include "sim/OrganismKinematicBirth.hpp"
#include "sim/OrganismParthenogenesis.hpp"
#include "sim/SimConfig.hpp"
#include "sim/CellConstants.hpp"
#include "sim/WorldBinding.hpp"
#include "sim/WorldConstants.hpp"

#include "engine/core/kinematics/Math.hpp"
#include "support/BuildProvision.hpp"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <cstdint>
#include <map>
#include <vector>

namespace {

constexpr float kCell = evolab::kWorldCellSize;
constexpr float kHeight = evolab::kTerrainHeightScale;
constexpr float kTwoPi = 6.28318531f;
constexpr float kPoseTol = 2.0e-3f;

struct Point {
  float x = 0.0f;
  float z = 0.0f;
};

float distanceXZ(const evolab::SkeletonNode& a, const evolab::SkeletonNode& b) {
  return std::hypot(b.worldX - a.worldX, b.worldZ - a.worldZ);
}

// Node positions in the body frame: origin at the mouth, turned back by the root's world yaw.
std::map<std::uint32_t, Point> bodyFrameShape(const evolab::Organism& organism) {
  const evolab::SkeletonNode* mouth = organism.findNode(evolab::kCampMouthId);
  REQUIRE(mouth != nullptr);
  const float yaw = organism.bodyDynamics.rootWorldYaw;
  const float c = std::cos(yaw);
  const float s = std::sin(yaw);
  std::map<std::uint32_t, Point> shape;
  for (const evolab::SkeletonNode& node : organism.nodes) {
    if (!node.alive) {
      continue;
    }
    const float dx = node.worldX - mouth->worldX;
    const float dz = node.worldZ - mouth->worldZ;
    // Inverse of the world rotation the FK applies (x += sin(yaw) L, z += cos(yaw) L).
    shape[node.id] = {dx * c - dz * s, dx * s + dz * c};
  }
  return shape;
}

// The gen-0 kite (D79, 2026-11-27; was the torpedo M-P-C-A): every one of its six pairs held at
// its rest length, the sides nominal and the diagonals nominal x sqrt 2 within jitter, and the
// diamond in the body frame: the actuator straight behind the mouth, the perceptor on the -x side
// (socket 5 of the mouth) and the computer on the +x side (socket 3), level with each other.
// `jitters`: how many multiplicative copy errors the bone lengths carry (1 for a gen-0 spawn; 2
// for a budded child: the parent's spawn jitter, then the genome copy's). A side or diagonal the
// factory derives from two jittered bones (the straight line between their cells) is within the
// same relative bound to first order. `otherPairs`: pairs of the body that are not the kite's (a
// parent carrying a complete bud: the cord, the placenta's one feed bone and the child's six).
void requireKite(const evolab::Organism& organism, int jitters = 1, std::size_t otherPairs = 0) {
  const float side = evolab::nominalBoneLength(kCell);
  const float diagonal = side * std::sqrt(2.0f);
  const float bound =
      std::pow(1.0f + evolab::chaosJitterRate(evolab::kEntropyRate), static_cast<float>(jitters)) -
      1.0f;
  const std::uint32_t M = evolab::kCampMouthId;
  const std::uint32_t A = evolab::kCampActuatorId;
  const std::uint32_t P = evolab::kCampPerceptorId;
  const std::uint32_t C = evolab::kCampComputerId;
  const struct {
    std::uint32_t a;
    std::uint32_t b;
    float nominal;
  } pairs[] = {{M, A, diagonal}, {M, P, side}, {M, C, side},
               {A, P, side},     {A, C, side}, {P, C, diagonal}};
  REQUIRE(organism.bonePairs().size() == 6 + otherPairs);
  for (const auto& pair : pairs) {
    INFO("pair " << pair.a << "-" << pair.b);
    const evolab::SkeletonLink* bone = nullptr;
    for (const evolab::SkeletonLink& link : organism.bonePairs()) {
      if ((link.parentNodeId == pair.a && link.childNodeId == pair.b) ||
          (link.parentNodeId == pair.b && link.childNodeId == pair.a)) {
        bone = &link;
      }
    }
    REQUIRE(bone != nullptr);
    const evolab::SkeletonNode* a = organism.findNode(pair.a);
    const evolab::SkeletonNode* b = organism.findNode(pair.b);
    REQUIRE(a != nullptr);
    REQUIRE(b != nullptr);
    CHECK(std::fabs(bone->restLength - pair.nominal) <= pair.nominal * bound * 1.01f + 1.0e-4f);
    // Held: every bone at its rest length, the loop-closing ones too.
    CHECK(distanceXZ(*a, *b) == Catch::Approx(bone->restLength).margin(kPoseTol));
  }
  const std::map<std::uint32_t, Point> shape = bodyFrameShape(organism);
  CHECK(shape.at(A).x == Catch::Approx(0.0f).margin(kPoseTol));
  CHECK(shape.at(A).z < -side);
  CHECK(shape.at(P).x < -0.5f * side);
  CHECK(shape.at(C).x > 0.5f * side);
  CHECK(std::fabs(shape.at(P).z - shape.at(C).z) <= side * bound * 2.0f + kPoseTol);
}

// A gen-0 camper as the population spawns one (factory, gen-0 jitter, birth pose), with the same
// jitter draws at every heading so the bodies can be compared node by node.
evolab::Organism spawnCamper(const evolab::BarrenWorld& world, float heading) {
  evolab::Organism organism = evolab::makeCamperOrganism(
      1, 0.0f, 0.0f, 1.0f, 100, 0, evolab::nominalBoneLength(kCell), heading);
  evolab::Rng rng(7);
  organism.finalizeSpawn(evolab::kEntropyRate, rng);
  evolab::initializeArticulatedSpawnPose(organism, world, kCell, kHeight, organism.heading);
  return organism;
}

std::vector<float> spawnHeadings() {
  std::vector<float> headings;
  for (int i = 0; i < 32; ++i) {
    headings.push_back(kTwoPi * static_cast<float>(i) / 32.0f);
  }
  headings.push_back(3.14159265f - 0.05f);  // where the old fold was worst
  headings.push_back(3.14159265f + 0.05f);
  return headings;
}

}  // namespace

TEST_CASE("spawn pose: a gen-0 camper is the kite at every spawn heading",
          "[kinematics][birth][spawn-pose][part][gate1]") {
  evolab::BarrenWorld world(42, 128, evolab::makeTideFromConfig(evolab::SimConfig{}));
  const evolab::Organism reference = spawnCamper(world, 0.0f);
  requireKite(reference);
  const std::map<std::uint32_t, Point> referenceShape = bodyFrameShape(reference);

  for (float heading : spawnHeadings()) {
    INFO("spawn heading " << heading);
    const evolab::Organism organism = spawnCamper(world, heading);
    requireKite(organism);

    // The same body, turned: identical shape in the body frame.
    const std::map<std::uint32_t, Point> shape = bodyFrameShape(organism);
    REQUIRE(shape.size() == referenceShape.size());
    for (const auto& [id, p] : shape) {
      INFO("node " << id);
      CHECK(p.x == Catch::Approx(referenceShape.at(id).x).margin(kPoseTol));
      CHECK(p.z == Catch::Approx(referenceShape.at(id).z).margin(kPoseTol));
    }

    // The genome holds the body-frame shape, not the facing: the build plan's records (M -> A,
    // M -> P, M -> C, D85) point along the mouth's sockets 4, 5 and 3 at every heading (the
    // torpedo's chain records all pointed forward, 0).
    REQUIRE(organism.stemAssembly.chains.size() == 3);
    const std::uint8_t sockets[] = {4, 5, 3};
    for (std::size_t i = 0; i < 3; ++i) {
      const evolab::StemChainRecord& record = organism.stemAssembly.chains[i];
      CHECK(record.parentNodeId == evolab::kCampMouthId);
      CHECK(std::fabs(engine::core::kinematics::normalizeAngle(
                record.segmentAngleOffset - evolab::hubSocketAngleRad(0.0f, sockets[i]))) <=
            1.0e-5f);
    }

    // The rest pose the solver rebuilds every tick is the same: a few unpowered ticks keep it.
    evolab::Organism moving = organism;
    for (int t = 0; t < 5; ++t) {
      moving.updateKinematics(world, kCell, kHeight);
    }
    requireKite(moving);
  }
}

TEST_CASE("spawn pose: a budded child is the kite whatever its parent's facing",
          "[kinematics][birth][spawn-pose][budding][part][gate1]") {
  evolab::BarrenWorld world(42, 128, evolab::makeTideFromConfig(evolab::SimConfig{}));
  evolab::EnergonConfig energonConfig;
  energonConfig.supply = 0.0f;
  evolab::EnergonField energon(42, energonConfig);

  int births = 0;
  for (float heading : {0.0f, 1.3f, 3.1f, 4.7f}) {
    // The parent has turned since its birth: its current yaw is not its link frame.
    for (float turned : {0.0f, 2.0f}) {
      INFO("parent spawn heading " << heading << ", turned by " << turned);
      evolab::Organism parent = spawnCamper(world, heading);
      parent.bodyDynamics.rootWorldYaw = parent.bodyDynamics.rootWorldYaw + turned;
      parent.heading = parent.bodyDynamics.rootWorldYaw;

      // The hub pays the placenta's build (D143 prices): a spawn endowment of 100 leaves the
      // computer 99 bytes, so it is topped up as provisionForBuild provisions the placenta (read
      // off the parent, with its margin), booked as a birth credit so the ledger balances.
      evolab::SkeletonNode* hub = parent.findNode(parent.computerNodeId);
      REQUIRE(hub != nullptr);
      const std::size_t topUp = evolab::testsupport::provisionForBuild(parent);
      hub->store.insert(hub->store.end(), topUp, evolab::kNeuronConfidenceNeutral);
      hub->ledgerBirthIn += topUp;
      evolab::Rng rng(11);
      // The copy's structural dial 0 (jitter at the world's): since D180 (2026-12-04) the program
      // mutates at the structural dial (about 85% of world-rate copies change it, and most changed
      // programs do not build the kite); this test is about the child's pose, not its program.
      evolab::ParthenogenesisPassOptions jitterOnly;
      jitterOnly.copyRates =
          evolab::GenomeCopyRates{evolab::chaosJitterRate(evolab::kEntropyRate), 0.0f};
      REQUIRE(evolab::initiateBud(parent, parent.computerNodeId, kCell, 0, evolab::kEntropyRate,
                                  rng, jitterOnly));
      REQUIRE(parent.buds.size() == 1);
      evolab::SkeletonNode* placenta = parent.findNode(parent.buds.front().placentaNodeId);
      REQUIRE(placenta != nullptr);
      placenta->store.assign(evolab::kParthenogenesisChildEndowmentBytes +
          evolab::testsupport::provisionForBuild(parent),
          evolab::kNeuronConfidenceNeutral);
      placenta->ledgerBirthIn += placenta->store.size();
      while (!evolab::budPlanComplete(parent.buds.front())) {
        bool blocked = false;
        const bool grown =
            evolab::testsupport::growNextBudCell(parent, 0, evolab::kEntropyRate, rng, &blocked);
        INFO("cells grown " << parent.buds.front().nextStep << ", the GROW fizzled " << blocked
                            << ", head at instruction " << parent.buds.front().builder.head.pc);
        REQUIRE(grown);
      }
      REQUIRE(evolab::testsupport::buildBudToLaunch(parent, 0, evolab::kEntropyRate, rng));  // D177: wired by its program
      // The attached bud hangs off the hub; the parent's own kite keeps its shape. Its other
      // pairs: the cord, the placenta's one feed bone into the child's M (D89) and the child's
      // six (was requireKite(parent), never reached while no kite bud could be built).
      parent.syncKinematicsPose(world, kCell, kHeight);
      requireKite(parent, 1, 8);

      std::vector<evolab::Organism> newborns;
      std::uint32_t nextId = 500;
      const evolab::BudReleaseResult result =
          evolab::releaseBud(parent, 0, newborns, energon, world, kCell, kHeight, 0, nextId, rng);
      if (!result.born) {
        continue;  // the cut failed at the world rate; nothing to check
      }
      REQUIRE(newborns.size() == 1);
      // Two copy errors on its bones: the parent's spawn jitter and the genome copy's (each of a
      // pair's axons carries its own since 2026-11-26; the edge is their mean).
      requireKite(newborns.front(), 2);
      ++births;
    }
  }
  REQUIRE(births > 0);
}
