// Fibre-bundle mechanics audit (2026-11-26).
//
// The axons that cross a bone are that bone's bundle of muscle fibres: their traffic bends the
// joint (campAxonBundleTension -> muscle PD target), the bend is bounded around the bind angle
// (applyCampJointFlexLimits) and returns toward bind when the traffic stops. Regressions for
// three bugs found by the audit: twin axons dropped from the tension, the actuator bone never
// receiving a muscle command (bone looked up by FK child only), and a bend from a bind near
// +/-pi snapping to the opposite flex limit (wrapped angle clamped unwrapped).

#include "engine/core/kinematics/ArticulatedDynamics.hpp"
#include "engine/core/kinematics/ForwardKinematics.hpp"
#include "engine/core/kinematics/KinematicSkeleton.hpp"
#include "engine/core/kinematics/Math.hpp"
#include "engine/core/kinematics/WorldPoseSync.hpp"

#include "sim/BarrenWorld.hpp"
#include "sim/CampTopology.hpp"
#include "sim/CellConstants.hpp"
#include "sim/CellPopulation.hpp"
#include "sim/NeuronMusculature.hpp"
#include "sim/SimConfig.hpp"
#include "sim/WorldConstants.hpp"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <set>
#include <span>
#include <vector>

namespace {

namespace kin = engine::core::kinematics;

constexpr float kCell = evolab::kWorldCellSize;
constexpr float kHeight = evolab::kTerrainHeightScale;

evolab::NeuralAxon deliveredAxon(std::uint32_t src, std::uint32_t dst, bool active) {
  evolab::NeuralAxon axon;
  axon.srcNodeId = src;
  axon.dstNodeId = dst;
  axon.believeWeight = 1.0f;
  axon.lastReceived.valid = active;
  axon.lastReceived.byte = evolab::kNeuronConfidenceMax;
  return axon;
}

evolab::Organism twoCellBody() {
  evolab::Organism organism;
  organism.alive = true;
  for (std::uint32_t id : {1u, 2u}) {
    evolab::SkeletonNode node;
    node.id = id;
    node.alive = true;
    node.lastEmittedByte = evolab::kNeuronConfidenceNeutral;  // equal states: no state term
    organism.nodes.push_back(node);
  }
  return organism;
}

// Torpedo-like chain as the sim builds it from the mouth root: the first bone points back
// along the root's facing (bind pi), the rest run straight on (bind 0).
kin::KinematicSkeleton mouthRootChain() {
  const float bone = evolab::nominalBoneLength(kCell);
  const std::vector<kin::KinematicBone> bones = {
      {2, 1, bone, kin::kPi},
      {1, 3, bone, 0.0f},
      {3, 4, bone, 0.0f},
  };
  kin::KinematicSkeleton skeleton = kin::KinematicSkeleton::buildFromBones(bones, 2);
  evolab::applyCampJointFlexLimits(skeleton);
  return skeleton;
}

std::array<kin::KinematicNodePose, 4> chainNodes() {
  return {{{2, 0, 0, 0}, {1, 0, 0, 0}, {3, 0, 0, 0}, {4, 0, 0, 0}}};
}

float measuredBend(const kin::KinematicSkeleton& skeleton,
                   std::span<const kin::KinematicNodePose> nodes, std::size_t jointIndex,
                   float rootWorldYaw) {
  // World direction of each bone, then the turn from its parent bone, relative to bind.
  auto find = [&](std::uint32_t id) {
    return *std::find_if(nodes.begin(), nodes.end(), [id](const auto& n) { return n.id == id; });
  };
  std::vector<float> worldYaw(skeleton.jointCount(), rootWorldYaw);
  for (std::size_t j = 1; j < skeleton.jointCount(); ++j) {
    const auto& joint = skeleton.joint(j);
    const auto& parent = find(skeleton.joint(static_cast<std::size_t>(joint.parentIndex)).nodeId);
    const auto& child = find(joint.nodeId);
    worldYaw[j] = std::atan2(child.worldX - parent.worldX, child.worldZ - parent.worldZ);
  }
  const auto& joint = skeleton.joint(jointIndex);
  return kin::normalizeAngle(worldYaw[jointIndex] -
                             worldYaw[static_cast<std::size_t>(joint.parentIndex)] -
                             joint.bindLocalYaw);
}

}  // namespace

TEST_CASE("muscle bundle 1: twin axons are fibres of one bundle, each counted",
          "[kinematics][muscle-bundle]") {
  SECTION("one active fibre") {
    evolab::Organism body = twoCellBody();
    body.addNeuralAxon(deliveredAxon(1, 2, true));
    CHECK(evolab::campAxonBundleTension(body, 1, 2) == Catch::Approx(0.35f));
  }
  SECTION("a silent first twin no longer hides an active second one") {
    evolab::Organism body = twoCellBody();
    body.addNeuralAxon(deliveredAxon(1, 2, false));
    body.addNeuralAxon(deliveredAxon(1, 2, true));
    REQUIRE(body.neuralAxons.size() == 2);
    CHECK(evolab::campAxonBundleTension(body, 1, 2) == Catch::Approx(0.35f * 0.5f));
  }
  SECTION("twins carrying the same traffic pull like one fibre (no fibre-count strength yet)") {
    evolab::Organism body = twoCellBody();
    body.addNeuralAxon(deliveredAxon(1, 2, true));
    body.addNeuralAxon(deliveredAxon(1, 2, true));
    body.addNeuralAxon(deliveredAxon(1, 2, true));
    CHECK(evolab::campAxonBundleTension(body, 1, 2) == Catch::Approx(0.35f));
  }
  SECTION("traffic the other way pulls the other way") {
    evolab::Organism body = twoCellBody();
    body.addNeuralAxon(deliveredAxon(2, 1, true));
    body.addNeuralAxon(deliveredAxon(2, 1, true));
    CHECK(evolab::campAxonBundleTension(body, 1, 2) == Catch::Approx(-0.35f));
  }
}

TEST_CASE("muscle bundle 2: every muscle bone of the gen-0 body is driven",
          "[kinematics][muscle-bundle]") {
  evolab::SimConfig config;
  evolab::BarrenWorld world(config.seed, config.resolution);
  evolab::CellPopulation population;
  population.seedCampers(world, kCell, kHeight, 1, config.seed);
  REQUIRE(population.organisms().size() == 1);
  evolab::Organism& camper = *population.findById(population.organisms().front().id);
  camper.updateKinematics(world, kCell, kHeight);
  REQUIRE(camper.kinematicsSkeletonScratchValid_);
  const kin::KinematicSkeleton& skeleton = camper.kinematicsSkeletonScratch_;
  REQUIRE(skeleton.rootNodeId() == evolab::kCampMouthId);

  const std::vector<kin::MuscleCommand> commands = evolab::buildMuscleCommands(camper, skeleton);
  std::set<std::uint32_t> driven;
  for (const kin::MuscleCommand& command : commands) {
    driven.insert(skeleton.joint(command.jointIndex).nodeId);
  }
  // The FK tree is rooted at the mouth, whichever way each link was written: each joint's bone is
  // found either way. The gen-0 kite's tree is three of its four sides, all muscles (D79,
  // 2026-11-27; the torpedo's was its chain M -> P -> C -> A): every non-root cell's joint is
  // driven.
  CHECK(driven == std::set<std::uint32_t>{evolab::kCampPerceptorId, evolab::kCampComputerId,
                                          evolab::kCampActuatorId});
}

TEST_CASE("muscle bundle 3: a bend from a bind near pi is measured the short way round",
          "[kinematics][muscle-bundle]") {
  const kin::KinematicSkeleton skeleton = mouthRootChain();
  REQUIRE(std::abs(std::abs(skeleton.joint(1).bindLocalYaw) - kin::kPi) < 1.0e-5f);
  for (const float bend : {-0.2f, -0.05f, 0.05f, 0.2f}) {
    auto nodes = chainNodes();
    kin::ArticulatedBodyState state = kin::ArticulatedBodyState::zeros(skeleton.jointCount());
    // Pose the body with the bend applied directly to world positions (no constraint stiffness).
    // Pose the body with the bend placed directly in world space (root yaw 0, root at 0).
    const float bone = skeleton.joint(1).restLength;
    const float dir = kin::kPi + bend;  // bone M->P points back along the facing, turned by bend
    nodes[1] = {1, std::sin(dir) * bone, 0.0f, std::cos(dir) * bone};
    nodes[2] = {3, nodes[1].worldX + std::sin(dir) * bone, 0.0f, nodes[1].worldZ + std::cos(dir) * bone};
    nodes[3] = {4, nodes[2].worldX + std::sin(dir) * bone, 0.0f, nodes[2].worldZ + std::cos(dir) * bone};
    kin::syncJointYawDeltasFromWorld(skeleton, std::span(nodes), state);
    INFO("bend " << bend);
    CHECK(state.jointYawDelta[1] == Catch::Approx(bend).margin(1.0e-4f));
  }
}

TEST_CASE("muscle bundle 4: joints bend under traffic and return to bind, no drift",
          "[kinematics][muscle-bundle]") {
  const kin::KinematicSkeleton skeleton = mouthRootChain();
  auto nodes = chainNodes();
  kin::ArticulatedBodyState state = kin::ArticulatedBodyState::zeros(skeleton.jointCount());
  kin::ArticulatedStepParams params;
  params.linearDrag = evolab::kBodyLinearDrag;
  params.nodeLinearDrag = evolab::kBodyNodeLinearDrag;
  params.nodeDragDepthGain = evolab::kBodyNodeDragDepthGain;
  params.yawDamping = evolab::kBodyYawDamping;
  params.boneConstraintIterations = evolab::kBoneDistanceConstraintIterations;
  params.cellColliderRadius = 0.5f * kCell;
  const auto flat = [](float, float) { return 0.0f; };

  // Full tension (the clamp), opposite signs either side of the bind-pi joint.
  const float target = evolab::kAxonBundleFlexGain;
  auto commands = [&](float scale) {
    std::vector<kin::MuscleCommand> muscles;
    for (std::size_t j = 1; j < skeleton.jointCount(); ++j) {
      const float sign = j == 1 ? -1.0f : 1.0f;
      muscles.push_back({j, sign * target * scale, evolab::kAxonBundleFlexStiffness,
                         evolab::kMusclePdDamping});
    }
    return muscles;
  };
  auto run = [&](int ticks, auto scaleAt) {
    float maxAbs = 0.0f;
    for (int t = 0; t < ticks; ++t) {
      const std::vector<kin::MuscleCommand> muscles = commands(scaleAt(t));
      REQUIRE(kin::stepArticulatedBody(skeleton, state, std::span(nodes),
                                       std::span<const kin::MuscleCommand>(muscles),
                                       std::span<const kin::ExternalImpulse>{}, params, flat));
      for (std::size_t j = 1; j < skeleton.jointCount(); ++j) {
        maxAbs = std::max(maxAbs, std::abs(measuredBend(skeleton, nodes, j, state.rootWorldYaw)));
      }
    }
    return maxAbs;
  };

  run(600, [](int) { return 1.0f; });
  for (std::size_t j = 1; j < skeleton.jointCount(); ++j) {
    const float sign = j == 1 ? -1.0f : 1.0f;
    const float bend = measuredBend(skeleton, nodes, j, state.rootWorldYaw);
    INFO("joint " << j << " bend " << bend);
    // The pose reaches most of the target (the joint constraint's stiffness holds it a little
    // short) and on the commanded side, the bind-pi joint included.
    CHECK(sign * bend > 0.75f * target);
    CHECK(sign * bend <= target + 1.0e-3f);
  }

  run(600, [](int) { return 0.0f; });
  for (std::size_t j = 1; j < skeleton.jointCount(); ++j) {
    CHECK(std::abs(measuredBend(skeleton, nodes, j, state.rootWorldYaw)) < 1.0e-3f);
  }

  // Thousands of ticks of oscillating traffic: bounded by the flex limit, back to bind after.
  const float maxAbs = run(6000, [](int t) { return std::sin(static_cast<float>(t) / 37.0f); });
  CHECK(maxAbs <= evolab::kAxonBundleMaxFlexRad + 1.0e-3f);
  run(600, [](int) { return 0.0f; });
  for (std::size_t j = 1; j < skeleton.jointCount(); ++j) {
    CHECK(std::abs(measuredBend(skeleton, nodes, j, state.rootWorldYaw)) < 1.0e-3f);
    CHECK(std::abs(state.jointYawVel[j]) < 1.0e-3f);
  }
  CHECK(kin::maxBoneLengthError(skeleton, std::span(nodes)) < 1.0e-3f);
}
