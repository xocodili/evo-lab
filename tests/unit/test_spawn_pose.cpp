// Gen-0 rest pose is heading-invariant (2026-11-25).
//
// A bone's SkeletonLink::jointAngle is its direction in the body's link frame; the FK solver
// reads a bind as a turn from the parent bone. When the authored directions were handed to the
// solver unconverted, every joint bent by the spawn heading: straight at heading 0, folded back
// on itself near pi. The spawn heading belongs to the root only, so a gen-0 camper is the same
// colinear torpedo chain M-P-C-A at every heading, and so is a budded child whatever way its
// parent faces.

#include "sim/BarrenWorld.hpp"
#include "sim/CampTopology.hpp"
#include "sim/Chaos.hpp"
#include "sim/Energon.hpp"
#include "sim/OrganismKinematicBirth.hpp"
#include "sim/OrganismParthenogenesis.hpp"
#include "sim/SimConfig.hpp"
#include "sim/CellConstants.hpp"
#include "sim/WorldConstants.hpp"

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

// M-P-C-A: each bone at its rest length (nominal within jitter), the ends one chain apart.
// `jitters`: how many multiplicative copy errors the bone lengths carry (1 for a gen-0 spawn; 2
// for a budded child: the parent's spawn jitter, then the genome copy's).
void requireStraightTorpedo(const evolab::Organism& organism, int jitters = 1) {
  const float nominal = evolab::nominalBoneLength(kCell);
  float chainLength = 0.0f;
  for (const auto& edge : evolab::kCampTorpedoChainLinks) {
    const evolab::SkeletonNode* parent = organism.findNode(edge.first);
    const evolab::SkeletonNode* child = organism.findNode(edge.second);
    REQUIRE(parent != nullptr);
    REQUIRE(child != nullptr);
    const evolab::SkeletonLink* bone = nullptr;
    for (const evolab::SkeletonLink& link : organism.skeletonLinks()) {
      if (link.parentNodeId == edge.first && link.childNodeId == edge.second) {
        bone = &link;
      }
    }
    REQUIRE(bone != nullptr);
    const float bound = std::pow(1.0f + evolab::kChaosJitterRate, static_cast<float>(jitters)) - 1.0f;
    CHECK(std::fabs(bone->restLength - nominal) <= nominal * bound + 1.0e-4f);
    CHECK(distanceXZ(*parent, *child) == Catch::Approx(bone->restLength).margin(kPoseTol));
    chainLength += bone->restLength;
  }
  const evolab::SkeletonNode* mouth = organism.findNode(evolab::kCampMouthId);
  const evolab::SkeletonNode* actuator = organism.findNode(evolab::kCampActuatorId);
  REQUIRE(mouth != nullptr);
  REQUIRE(actuator != nullptr);
  CHECK(distanceXZ(*mouth, *actuator) == Catch::Approx(chainLength).margin(kPoseTol));
}

// A gen-0 camper as the population spawns one (factory, gen-0 jitter, birth pose), with the same
// jitter draws at every heading so the bodies can be compared node by node.
evolab::Organism spawnCamper(const evolab::BarrenWorld& world, float heading) {
  evolab::Organism organism = evolab::makeCamperOrganism(
      1, 0.0f, 0.0f, 1.0f, 100, 0, evolab::nominalBoneLength(kCell), heading);
  evolab::Rng rng(7);
  organism.finalizeSpawn(rng);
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

TEST_CASE("spawn pose: a gen-0 camper is a colinear torpedo chain at every spawn heading",
          "[kinematics][birth][spawn-pose]") {
  evolab::BarrenWorld world(42, 128, evolab::makeTideFromConfig(evolab::SimConfig{}));
  const evolab::Organism reference = spawnCamper(world, 0.0f);
  requireStraightTorpedo(reference);
  const std::map<std::uint32_t, Point> referenceShape = bodyFrameShape(reference);

  for (float heading : spawnHeadings()) {
    INFO("spawn heading " << heading);
    const evolab::Organism organism = spawnCamper(world, heading);
    requireStraightTorpedo(organism);

    // The same body, turned: identical shape in the body frame.
    const std::map<std::uint32_t, Point> shape = bodyFrameShape(organism);
    REQUIRE(shape.size() == referenceShape.size());
    for (const auto& [id, p] : shape) {
      INFO("node " << id);
      CHECK(p.x == Catch::Approx(referenceShape.at(id).x).margin(kPoseTol));
      CHECK(p.z == Catch::Approx(referenceShape.at(id).z).margin(kPoseTol));
    }

    // The genome holds the body-frame shape, not the facing.
    for (const evolab::StemChainRecord& record : organism.stemAssembly.chains) {
      CHECK(record.segmentAngleOffset == Catch::Approx(0.0f).margin(1.0e-5f));
    }

    // The rest pose the solver rebuilds every tick is the same: a few unpowered ticks keep it.
    evolab::Organism moving = organism;
    for (int t = 0; t < 5; ++t) {
      moving.updateKinematics(world, kCell, kHeight);
    }
    requireStraightTorpedo(moving);
  }
}

TEST_CASE("spawn pose: a budded child is a colinear torpedo chain whatever its parent's facing",
          "[kinematics][birth][spawn-pose][budding]") {
  evolab::BarrenWorld world(42, 128, evolab::makeTideFromConfig(evolab::SimConfig{}));
  evolab::EnergonConfig energonConfig;
  energonConfig.spawnRateMax = 0.0f;
  evolab::EnergonField energon(42, energonConfig);

  int births = 0;
  for (float heading : {0.0f, 1.3f, 3.1f, 4.7f}) {
    // The parent has turned since its birth: its current yaw is not its link frame.
    for (float turned : {0.0f, 2.0f}) {
      INFO("parent spawn heading " << heading << ", turned by " << turned);
      evolab::Organism parent = spawnCamper(world, heading);
      parent.bodyDynamics.rootWorldYaw = parent.bodyDynamics.rootWorldYaw + turned;
      parent.heading = parent.bodyDynamics.rootWorldYaw;

      evolab::Rng rng(11);
      REQUIRE(evolab::initiateBud(parent, parent.computerNodeId, kCell, 0, rng));
      REQUIRE(parent.buds.size() == 1);
      evolab::SkeletonNode* placenta = parent.findNode(parent.buds.front().placentaNodeId);
      REQUIRE(placenta != nullptr);
      placenta->store.assign(evolab::kParthenogenesisChildEndowmentBytes + 10000u,
                             evolab::kNeuronConfidenceNeutral);
      placenta->ledgerBirthIn += placenta->store.size();
      while (!evolab::budPlanComplete(parent.buds.front())) {
        REQUIRE(evolab::tryBuildStep(parent, 0, rng));
      }
      // The attached bud hangs off the hub; the parent's own chain stays straight.
      parent.syncKinematicsPose(world, kCell, kHeight);
      requireStraightTorpedo(parent);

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
      requireStraightTorpedo(newborns.front(), 2);
      ++births;
    }
  }
  REQUIRE(births > 0);
}
