#include "engine/core/kinematics/ForwardKinematics.hpp"
#include "engine/core/kinematics/ArticulatedDynamics.hpp"
#include "engine/core/kinematics/BodyCollision.hpp"
#include "engine/core/kinematics/BoneDistanceConstraint.hpp"
#include "engine/core/kinematics/JointConstraint.hpp"
#include "engine/core/kinematics/KinematicLocalPose.hpp"
#include "engine/core/kinematics/KinematicSkeleton.hpp"
#include "engine/core/kinematics/Math.hpp"
#include "engine/core/kinematics/NodeMediumDrag.hpp"

#include "sim/AxonBones.hpp"
#include "sim/BarrenWorld.hpp"
#include "sim/CampTopology.hpp"
#include "sim/OrganismKinematicBirth.hpp"
#include "sim/SimConfig.hpp"
#include "sim/WorldConstants.hpp"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <span>
#include <vector>

namespace {

using engine::core::kinematics::KinematicBone;
using engine::core::kinematics::KinematicLocalPose;
using engine::core::kinematics::KinematicNodePose;
using engine::core::kinematics::KinematicSkeleton;

float edgeLength(const KinematicNodePose& a, const KinematicNodePose& b) {
  return std::hypot(b.worldX - a.worldX, b.worldZ - a.worldZ);
}

std::vector<KinematicBone> nominalTriangleBones() {
  return {
      {1, 3, 1.0f, 0.0f},
      {1, 2, 1.0f, -1.0471976f},
      {2, 3, 1.0f, 0.0f},
  };
}

std::vector<KinematicBone> colinearChainBones(int linkCount, float segmentLength) {
  std::vector<KinematicBone> bones;
  bones.reserve(static_cast<std::size_t>(linkCount));
  for (int link = 0; link < linkCount; ++link) {
    bones.push_back({static_cast<std::uint32_t>(link + 1), static_cast<std::uint32_t>(link + 2),
                     segmentLength, 0.0f});
  }
  return bones;
}

KinematicSkeleton buildColinearChain(int linkCount, float segmentLength) {
  return KinematicSkeleton::buildFromBones(colinearChainBones(linkCount, segmentLength), 1);
}

void solveChainFk(const KinematicSkeleton& skeleton, std::span<KinematicNodePose> nodes,
                  float rootWorldYaw = 0.0f) {
  const KinematicLocalPose pose = KinematicLocalPose::zeros(skeleton.jointCount());
  REQUIRE(engine::core::kinematics::solveForwardKinematics(
      skeleton, pose, rootWorldYaw, nodes, [](float, float) { return 0.0f; }));
}

}  // namespace

// Gen-0 is the kite since 2026-11-27 (D79): its diagonal M-A is the side x sqrt 2,
// straight behind the mouth. Under the torpedo the actuator sat three bones behind (spread > 2.5).
TEST_CASE("camp birth layout expands the gen-0 kite from mouth anchor", "[engine][kinematics][birth][part][gate1]") {
  evolab::BarrenWorld world(42, 128, evolab::makeTideFromConfig(evolab::SimConfig{}));
  evolab::Organism organism =
      evolab::makeCamperOrganism(
          1, 0.0f, 0.0f, 1.0f, 100, 0, evolab::nominalBoneLength(evolab::kWorldCellSize),
          0.25f);  // D177: a 1.0 side has no room to grow (was 1.0)
  evolab::initializeArticulatedSpawnPose(organism, world, evolab::kWorldCellSize,
                                         evolab::kTerrainHeightScale, 0.25f);

  const evolab::SkeletonNode* mouth = organism.findNode(evolab::kCampMouthId);
  const evolab::SkeletonNode* actuator = organism.findNode(evolab::kCampActuatorId);
  REQUIRE(mouth != nullptr);
  REQUIRE(actuator != nullptr);
  REQUIRE(organism.kinematicsBirthApplied_);
  REQUIRE(organism.bodyDynamics.rootWorldYaw == Catch::Approx(0.25f).margin(1e-4f));
  REQUIRE(organism.heading == Catch::Approx(0.25f).margin(1e-4f));

  const float spread = std::hypot(actuator->worldX - mouth->worldX, actuator->worldZ - mouth->worldZ);
  // The diagonal M-A: the side x sqrt 2 (the side nominal since 2026-12-04, D177; was 1).
  REQUIRE(spread == Catch::Approx(std::sqrt(2.0f) * evolab::nominalBoneLength(evolab::kWorldCellSize))
                        .margin(1e-4f));
  // The actuator lies straight behind the mouth (the body frame's forward is the mouth).
  REQUIRE(std::atan2(mouth->worldX - actuator->worldX, mouth->worldZ - actuator->worldZ) ==
          Catch::Approx(0.25f).margin(1e-4f));
  REQUIRE(organism.bodyDynamics.rootVelX == Catch::Approx(0.0f));
  // Every joint at rest, to the bone graph's own angle tolerance (kBoneAngleSnapRad). D203
  // (2026-12-06): the program builds each cell, then wires it, so the body's axons are created in
  // another order; the bone graph takes each pair's reference bone and its sums in axon-id
  // (creation) order (buildBoneGraph), so the A-P, A-C and P-C bones are averaged from their other
  // axon first, and one joint reads -9.5e-7 rad (2^-20, float rounding). Was: exactly 0.
  for (float delta : organism.bodyDynamics.jointYawDelta) {
    REQUIRE(delta == Catch::Approx(0.0f).margin(evolab::kBoneAngleSnapRad));
  }
}

TEST_CASE("kinematic skeleton caches joint depth from root", "[engine][kinematics][part][gate1]") {
  const KinematicSkeleton skeleton = buildColinearChain(3, 1.0f);
  REQUIRE(skeleton.jointDepths().size() == skeleton.jointCount());
  REQUIRE(skeleton.jointDepth(0) == 0);
  REQUIRE(skeleton.jointDepth(1) == 1);
  REQUIRE(skeleton.jointDepth(2) == 2);
  REQUIRE(skeleton.jointDepth(3) == 3);
}

TEST_CASE("kinematic skeleton builds tree and skips closing bone", "[engine][kinematics][part][gate1]") {
  const KinematicSkeleton skeleton =
      KinematicSkeleton::buildFromBones(nominalTriangleBones(), 1);
  REQUIRE(skeleton.valid());
  REQUIRE(skeleton.jointCount() == 3);
  REQUIRE(skeleton.rootNodeId() == 1);
  REQUIRE(skeleton.hasJoint(2));
  REQUIRE(skeleton.hasJoint(3));
  REQUIRE(skeleton.joint(skeleton.jointIndex(2)).parentIndex == 0);
  REQUIRE(skeleton.joint(skeleton.jointIndex(3)).bindLocalYaw == Catch::Approx(0.0f));
  REQUIRE(skeleton.joint(skeleton.jointIndex(2)).bindLocalYaw ==
          Catch::Approx(-1.0471976f).margin(1e-4f));
}

TEST_CASE("engine forward kinematics places equilateral triangle", "[engine][kinematics][part][gate1]") {
  std::array<KinematicNodePose, 3> nodes = {{
      {1, 0.0f, 0.0f, 0.0f},
      {2, 0.0f, 0.0f, 0.0f},
      {3, 0.0f, 0.0f, 0.0f},
  }};

  REQUIRE(engine::core::kinematics::solveTreeForwardKinematicsFlat(
      std::span(nodes), std::span<const KinematicBone>(nominalTriangleBones()), 1, 0.0f));

  const float side = edgeLength(nodes[0], nodes[1]);
  REQUIRE(side == Catch::Approx(1.0f).margin(0.05f));
  REQUIRE(edgeLength(nodes[0], nodes[2]) == Catch::Approx(side).margin(0.05f));
  REQUIRE(edgeLength(nodes[1], nodes[2]) == Catch::Approx(side).margin(0.05f));
}

TEST_CASE("hierarchical FK composes parent yaw along chain", "[engine][kinematics][part][gate1]") {
  const std::vector<KinematicBone> bones = {
      {1, 2, 1.0f, 1.5707963f},
      {2, 3, 1.0f, 0.0f},
  };
  const KinematicSkeleton skeleton = KinematicSkeleton::buildFromBones(bones, 1);
  std::array<KinematicNodePose, 3> nodes = {{
      {1, 0.0f, 0.0f, 0.0f},
      {2, 0.0f, 0.0f, 0.0f},
      {3, 0.0f, 0.0f, 0.0f},
  }};
  const KinematicLocalPose pose = KinematicLocalPose::zeros(skeleton.jointCount());

  REQUIRE(engine::core::kinematics::solveForwardKinematics(
      skeleton, pose, 0.0f, std::span(nodes), [](float, float) { return 0.0f; }));

  REQUIRE(nodes[1].worldX == Catch::Approx(1.0f).margin(0.05f));
  REQUIRE(nodes[1].worldZ == Catch::Approx(0.0f).margin(0.05f));
  REQUIRE(nodes[2].worldX == Catch::Approx(2.0f).margin(0.05f));
  REQUIRE(nodes[2].worldZ == Catch::Approx(0.0f).margin(0.05f));
}

TEST_CASE("local pose delta rotates joint from bind", "[engine][kinematics][part][gate1]") {
  const std::vector<KinematicBone> bones = {{1, 2, 1.0f, 0.0f}};
  KinematicSkeleton skeleton = KinematicSkeleton::buildFromBones(bones, 1);
  std::array<KinematicNodePose, 2> nodes = {{
      {1, 0.0f, 0.0f, 0.0f},
      {2, 0.0f, 0.0f, 0.0f},
  }};

  KinematicLocalPose pose = KinematicLocalPose::zeros(skeleton.jointCount());
  pose.yawDelta(1) = engine::core::kinematics::kPi / 2.0f;

  REQUIRE(engine::core::kinematics::solveForwardKinematics(
      skeleton, pose, 0.0f, std::span(nodes), [](float, float) { return 0.0f; }));

  REQUIRE(nodes[1].worldX == Catch::Approx(1.0f).margin(0.05f));
  REQUIRE(nodes[1].worldZ == Catch::Approx(0.0f).margin(0.05f));
}

TEST_CASE("joint constraint clamps local yaw", "[engine][kinematics][part][gate1]") {
  engine::core::kinematics::JointConstraint constraint;
  constraint.maxLocalYaw = 0.25f;
  constraint.minLocalYaw = -0.25f;
  REQUIRE(constraint.resolve(0.0f, 2.0f) == Catch::Approx(0.25f));
  REQUIRE(constraint.resolve(0.0f, -2.0f) == Catch::Approx(-0.25f));
  REQUIRE(constraint.resolve(0.0f, 0.1f) == Catch::Approx(0.1f));
}

TEST_CASE("skeleton joint constraint limits solved pose", "[engine][kinematics][part][gate1]") {
  const std::vector<KinematicBone> bones = {{1, 2, 1.0f, 0.0f}};
  KinematicSkeleton skeleton = KinematicSkeleton::buildFromBones(bones, 1);
  skeleton.joint(1).constraint.maxLocalYaw = 0.0f;
  skeleton.joint(1).constraint.minLocalYaw = 0.0f;

  std::array<KinematicNodePose, 2> nodes = {{
      {1, 0.0f, 0.0f, 0.0f},
      {2, 0.0f, 0.0f, 0.0f},
  }};
  KinematicLocalPose pose = KinematicLocalPose::zeros(skeleton.jointCount());
  pose.yawDelta(1) = 1.0f;

  REQUIRE(engine::core::kinematics::solveForwardKinematics(
      skeleton, pose, 0.0f, std::span(nodes), [](float, float) { return 0.0f; }));

  REQUIRE(nodes[1].worldX == Catch::Approx(0.0f).margin(0.05f));
  REQUIRE(nodes[1].worldZ == Catch::Approx(1.0f).margin(0.05f));
}

TEST_CASE("engine translateNodesXZ moves every node equally", "[engine][kinematics][part][gate1]") {
  std::array<KinematicNodePose, 2> nodes = {{
      {1, 1.0f, 0.0f, 2.0f},
      {2, 4.0f, 0.0f, -1.0f},
  }};

  engine::core::kinematics::translateNodesXZ(std::span(nodes), 0.5f, -1.25f);

  REQUIRE(nodes[0].worldX == Catch::Approx(1.5f));
  REQUIRE(nodes[0].worldZ == Catch::Approx(0.75f));
  REQUIRE(nodes[1].worldX == Catch::Approx(4.5f));
  REQUIRE(nodes[1].worldZ == Catch::Approx(-2.25f));
}

TEST_CASE("axial impulse at root propagates to distal node with bone constraints",
          "[engine][kinematics][dynamics][part][gate1]") {
  const KinematicSkeleton skeleton = buildColinearChain(3, 1.0f);
  std::array<KinematicNodePose, 4> nodes = {{
      {1, 0.0f, 0.0f, 0.0f},
      {2, 0.0f, 0.0f, 0.0f},
      {3, 0.0f, 0.0f, 0.0f},
      {4, 0.0f, 0.0f, 0.0f},
  }};
  solveChainFk(skeleton, std::span(nodes));

  const float noseZBefore = nodes[3].worldZ;

  engine::core::kinematics::ArticulatedBodyState state =
      engine::core::kinematics::ArticulatedBodyState::zeros(skeleton.jointCount());
  engine::core::kinematics::ExternalImpulse impulse;
  impulse.nodeId = 1;
  impulse.impulseX = 0.0f;
  impulse.impulseZ = 0.05f;

  engine::core::kinematics::ArticulatedStepParams params;
  params.linearDrag = 0.0f;
  params.invMass = 1.0f;
  params.solveBoneConstraints = true;
  params.boneConstraintIterations = 16;

  REQUIRE(engine::core::kinematics::stepArticulatedBody(
      skeleton, state, std::span(nodes),
      std::span<const engine::core::kinematics::MuscleCommand>{},
      std::span<const engine::core::kinematics::ExternalImpulse>(&impulse, 1), params,
      [](float, float) { return 0.0f; }));

  REQUIRE(nodes[0].worldZ == Catch::Approx(0.05f).margin(1e-4f));
  REQUIRE(nodes[3].worldZ == Catch::Approx(noseZBefore + 0.05f).margin(0.06f));
  REQUIRE(engine::core::kinematics::maxBoneLengthError(skeleton, std::span(nodes)) ==
          Catch::Approx(0.0f).margin(0.02f));
}

TEST_CASE("medium drag without impulse still restores bone lengths when constraints enabled",
          "[engine][kinematics][dynamics][part][gate1]") {
  const KinematicSkeleton skeleton = buildColinearChain(3, 1.0f);
  std::array<KinematicNodePose, 4> nodes = {{
      {1, 0.0f, 0.0f, 0.0f},
      {2, 0.0f, 0.0f, 0.0f},
      {3, 0.0f, 0.0f, 0.0f},
      {4, 0.0f, 0.0f, 0.0f},
  }};
  solveChainFk(skeleton, std::span(nodes));

  engine::core::kinematics::ArticulatedBodyState state =
      engine::core::kinematics::ArticulatedBodyState::zeros(skeleton.jointCount());

  engine::core::kinematics::ArticulatedStepParams params;
  params.mediumVelX = 0.18f;
  params.mediumVelZ = 0.0f;
  params.nodeLinearDrag = 0.45f;
  params.linearDrag = 0.0f;
  params.yawDamping = 0.0f;
  params.solveBoneConstraints = true;
  params.boneConstraintIterations = 16;

  REQUIRE(engine::core::kinematics::stepArticulatedBody(
      skeleton, state, std::span(nodes),
      std::span<const engine::core::kinematics::MuscleCommand>{},
      std::span<const engine::core::kinematics::ExternalImpulse>{}, params,
      [](float, float) { return 0.0f; }));

  REQUIRE(engine::core::kinematics::maxBoneLengthError(skeleton, std::span(nodes)) ==
          Catch::Approx(0.0f).margin(0.03f));
}

TEST_CASE("world pose sync keeps camp chain stable across consecutive drag ticks",
          "[engine][kinematics][dynamics][part][gate1]") {
  const KinematicSkeleton skeleton = buildColinearChain(3, 1.0f);
  std::array<KinematicNodePose, 4> nodes = {{
      {1, 0.0f, 0.0f, 0.0f},
      {2, 0.0f, 0.0f, 0.0f},
      {3, 0.0f, 0.0f, 0.0f},
      {4, 0.0f, 0.0f, 0.0f},
  }};
  solveChainFk(skeleton, std::span(nodes));

  engine::core::kinematics::ArticulatedBodyState state =
      engine::core::kinematics::ArticulatedBodyState::zeros(skeleton.jointCount());

  engine::core::kinematics::ArticulatedStepParams params;
  params.mediumVelX = 0.12f;
  params.mediumVelZ = -0.04f;
  params.nodeLinearDrag = 0.35f;
  params.linearDrag = 0.0f;
  params.yawDamping = 0.0f;
  params.solveBoneConstraints = true;
  params.boneConstraintIterations = 16;

  const float noseZBefore = nodes[3].worldZ;
  float prevNoseZ = noseZBefore;
  float maxTickJump = 0.0f;
  for (int tick = 0; tick < 8; ++tick) {
    REQUIRE(engine::core::kinematics::stepArticulatedBody(
        skeleton, state, std::span(nodes),
        std::span<const engine::core::kinematics::MuscleCommand>{},
        std::span<const engine::core::kinematics::ExternalImpulse>{}, params,
        [](float, float) { return 0.0f; }));
    maxTickJump = std::max(maxTickJump, std::abs(nodes[3].worldZ - prevNoseZ));
    prevNoseZ = nodes[3].worldZ;
  }

  REQUIRE(maxTickJump < 0.35f);
  REQUIRE(engine::core::kinematics::maxBoneLengthError(skeleton, std::span(nodes)) ==
          Catch::Approx(0.0f).margin(0.04f));
}

TEST_CASE("muscle PD bends joint toward target yaw delta", "[engine][kinematics][dynamics][part][gate1]") {
  const std::vector<KinematicBone> bones = {{1, 2, 1.0f, 0.0f}};
  KinematicSkeleton skeleton = KinematicSkeleton::buildFromBones(bones, 1);
  std::array<KinematicNodePose, 2> nodes = {{
      {1, 0.0f, 0.0f, 0.0f},
      {2, 0.0f, 0.0f, 0.0f},
  }};

  engine::core::kinematics::ArticulatedBodyState state =
      engine::core::kinematics::ArticulatedBodyState::zeros(skeleton.jointCount());
  engine::core::kinematics::MuscleCommand muscle;
  muscle.jointIndex = 1;
  muscle.targetYawDelta = 0.35f;
  muscle.stiffness = 0.45f;
  muscle.damping = 0.1f;

  for (int tick = 0; tick < 40; ++tick) {
    REQUIRE(engine::core::kinematics::stepArticulatedBody(
        skeleton, state, std::span(nodes),
        std::span<const engine::core::kinematics::MuscleCommand>(&muscle, 1),
        std::span<const engine::core::kinematics::ExternalImpulse>{},
        engine::core::kinematics::ArticulatedStepParams{}, [](float, float) { return 0.0f; }));
  }

  REQUIRE(state.jointYawDelta[1] == Catch::Approx(0.35f).margin(0.08f));
  REQUIRE(nodes[1].worldX == Catch::Approx(std::sin(0.35f)).margin(0.12f));
}

TEST_CASE("rootWorldYaw lives in body state and integrates from rootYawRate",
          "[engine][kinematics][dynamics][part][gate1]") {
  const KinematicSkeleton skeleton = buildColinearChain(2, 1.0f);
  std::array<KinematicNodePose, 3> nodes = {{
      {1, 0.0f, 0.0f, 0.0f},
      {2, 0.0f, 0.0f, 0.0f},
      {3, 0.0f, 0.0f, 0.0f},
  }};
  solveChainFk(skeleton, std::span(nodes));

  engine::core::kinematics::ArticulatedBodyState state =
      engine::core::kinematics::ArticulatedBodyState::zeros(skeleton.jointCount());
  state.rootYawRate = 0.05f;

  engine::core::kinematics::ArticulatedStepParams params;
  params.linearDrag = 0.0f;
  params.yawDamping = 0.0f;

  REQUIRE(engine::core::kinematics::stepArticulatedBody(
      skeleton, state, std::span(nodes),
      std::span<const engine::core::kinematics::MuscleCommand>{},
      std::span<const engine::core::kinematics::ExternalImpulse>{}, params,
      [](float, float) { return 0.0f; }));

  REQUIRE(state.rootWorldYaw == Catch::Approx(0.05f).margin(1e-4f));

  REQUIRE(engine::core::kinematics::solveForwardKinematicsFromBodyState(
      skeleton, state, std::span(nodes), [](float, float) { return 0.0f; }));
  REQUIRE(nodes[2].worldZ == Catch::Approx(2.0f).margin(0.08f));
}

TEST_CASE("engine forward kinematics uses height callback per node", "[engine][kinematics][part][gate1]") {
  std::array<KinematicNodePose, 2> nodes = {{
      {1, 0.0f, 0.0f, 0.0f},
      {2, 0.0f, 0.0f, 0.0f},
  }};
  const std::vector<KinematicBone> bones = {{1, 2, 2.0f, 0.0f}};

  const bool ok = engine::core::kinematics::solveTreeForwardKinematics(
      std::span(nodes), std::span<const KinematicBone>(bones), 1, 0.0f,
      [](float x, float z) { return (x + z) * 10.0f; });
  REQUIRE(ok);
  REQUIRE(nodes[0].worldY == Catch::Approx(0.0f));
  REQUIRE(nodes[1].worldZ == Catch::Approx(2.0f));
  REQUIRE(nodes[1].worldY == Catch::Approx(20.0f));
}

TEST_CASE("bone distance constraints restore link lengths after root push on straight chain",
          "[engine][kinematics][bone-constraint][part][gate1]") {
  constexpr int kLinkCount = 3;
  constexpr float kSegment = 1.0f;
  const KinematicSkeleton skeleton = buildColinearChain(kLinkCount, kSegment);

  std::array<KinematicNodePose, 4> nodes = {{
      {1, 0.0f, 0.0f, 0.0f},
      {2, 0.0f, 0.0f, 0.0f},
      {3, 0.0f, 0.0f, 0.0f},
      {4, 0.0f, 0.0f, 0.0f},
  }};
  solveChainFk(skeleton, std::span(nodes));

  const float noseZBefore = nodes[3].worldZ;
  constexpr float kPush = 0.45f;
  nodes[0].worldZ += kPush;

  engine::core::kinematics::BoneDistanceConstraintParams params;
  params.pinnedNodeId = 1;
  params.hasPinnedNode = true;
  params.iterationCount = 16;
  REQUIRE(engine::core::kinematics::solveBoneDistanceConstraints(skeleton, std::span(nodes),
                                                                   params));

  REQUIRE(engine::core::kinematics::maxBoneLengthError(skeleton, std::span(nodes)) ==
          Catch::Approx(0.0f).margin(0.02f));
  REQUIRE(nodes[3].worldZ == Catch::Approx(noseZBefore + kPush).margin(0.06f));
  REQUIRE(nodes[0].worldZ == Catch::Approx(kPush).margin(1e-4f));
}

TEST_CASE("bone distance constraints propagate tail push to nose on bent four-link chain",
          "[engine][kinematics][bone-constraint][part][gate1]") {
  const std::vector<KinematicBone> bones = {
      {1, 2, 1.0f, 0.0f},
      {2, 3, 1.0f, 0.0f},
      {3, 4, 1.0f, 0.0f},
  };
  KinematicSkeleton skeleton = KinematicSkeleton::buildFromBones(bones, 1);
  skeleton.joint(skeleton.jointIndex(2)).constraint.maxLocalYaw = 0.55f;
  skeleton.joint(skeleton.jointIndex(2)).constraint.minLocalYaw = -0.55f;
  skeleton.joint(skeleton.jointIndex(3)).constraint.maxLocalYaw = 0.55f;
  skeleton.joint(skeleton.jointIndex(3)).constraint.minLocalYaw = -0.55f;

  std::array<KinematicNodePose, 4> nodes = {{
      {1, 0.0f, 0.0f, 0.0f},
      {2, 0.0f, 0.0f, 0.0f},
      {3, 0.0f, 0.0f, 0.0f},
      {4, 0.0f, 0.0f, 0.0f},
  }};

  KinematicLocalPose pose = KinematicLocalPose::zeros(skeleton.jointCount());
  pose.yawDelta(2) = 0.35f;
  pose.yawDelta(3) = -0.25f;
  REQUIRE(engine::core::kinematics::solveForwardKinematics(
      skeleton, pose, 0.0f, std::span(nodes), [](float, float) { return 0.0f; }));

  const float noseZBefore = nodes[3].worldZ;
  const float noseXBefore = nodes[3].worldX;
  constexpr float kPush = 0.35f;
  nodes[0].worldZ += kPush;

  engine::core::kinematics::BoneDistanceConstraintParams params;
  params.pinnedNodeId = 1;
  params.hasPinnedNode = true;
  params.iterationCount = 24;
  REQUIRE(engine::core::kinematics::solveBoneDistanceConstraints(skeleton, std::span(nodes),
                                                                   params));

  REQUIRE(engine::core::kinematics::maxBoneLengthError(skeleton, std::span(nodes)) ==
          Catch::Approx(0.0f).margin(0.03f));
  const float noseDisp =
      std::hypot(nodes[3].worldX - noseXBefore, nodes[3].worldZ - noseZBefore);
  REQUIRE(noseDisp > kPush * 0.3f);
  REQUIRE(nodes[3].worldZ > noseZBefore);
}

TEST_CASE("per-node medium drag displaces nose more than mid chain on cross flow",
          "[engine][kinematics][medium-drag][part][gate1]") {
  constexpr int kLinkCount = 3;
  constexpr float kSegment = 1.0f;
  const KinematicSkeleton skeleton = buildColinearChain(kLinkCount, kSegment);

  std::array<KinematicNodePose, 4> nodes = {{
      {1, 0.0f, 0.0f, 0.0f},
      {2, 0.0f, 0.0f, 0.0f},
      {3, 0.0f, 0.0f, 0.0f},
      {4, 0.0f, 0.0f, 0.0f},
  }};
  solveChainFk(skeleton, std::span(nodes));

  const float midXBefore = nodes[1].worldX;
  const float noseXBefore = nodes[3].worldX;

  engine::core::kinematics::applyPerNodeMediumDrag(skeleton, std::span(nodes), 0.25f, 0.0f, 0.5f,
                                                     0.35f);

  engine::core::kinematics::BoneDistanceConstraintParams params;
  params.pinnedNodeId = 1;
  params.hasPinnedNode = true;
  params.iterationCount = 16;
  REQUIRE(engine::core::kinematics::solveBoneDistanceConstraints(skeleton, std::span(nodes),
                                                                   params));

  const float midDisp = std::abs(nodes[1].worldX - midXBefore);
  const float noseDisp = std::abs(nodes[3].worldX - noseXBefore);
  REQUIRE(noseDisp > midDisp);
  REQUIRE(nodes[0].worldX == Catch::Approx(0.0f).margin(1e-4f));
}

TEST_CASE("bone distance constraints work on minimal two-link chain",
          "[engine][kinematics][bone-constraint][part][gate1]") {
  const KinematicSkeleton skeleton = buildColinearChain(1, 1.25f);
  std::array<KinematicNodePose, 2> nodes = {{
      {1, 0.0f, 0.0f, 0.0f},
      {2, 0.0f, 0.0f, 0.0f},
  }};
  solveChainFk(skeleton, std::span(nodes));

  nodes[0].worldZ += 0.2f;
  engine::core::kinematics::BoneDistanceConstraintParams params;
  params.pinnedNodeId = 1;
  params.hasPinnedNode = true;
  REQUIRE(engine::core::kinematics::solveBoneDistanceConstraints(skeleton, std::span(nodes),
                                                                   params));

  REQUIRE(engine::core::kinematics::maxBoneLengthError(skeleton, std::span(nodes)) ==
          Catch::Approx(0.0f).margin(0.02f));
  REQUIRE(edgeLength(nodes[0], nodes[1]) == Catch::Approx(1.25f).margin(0.02f));
  REQUIRE(nodes[1].worldZ == Catch::Approx(0.2f + 1.25f).margin(0.05f));
}

// Per-node weights in the bone solve (D210, 2026-12-07): a node of weight 0 is held fixed by the
// bone sweep, the exclusion and the tree restore alike, so several nodes can anchor one solve
// (the shore holds every cell it stopped). Empty weights are the solve as before, bit for bit.
TEST_CASE("bone solve holds every node of weight 0 fixed",
          "[engine][kinematics][bone-constraint][part][gate1]") {
  namespace kin = engine::core::kinematics;
  const KinematicSkeleton skeleton = buildColinearChain(3, 1.2f);  // 1-2-3-4, root 1
  const std::array<KinematicNodePose, 4> given = {{
      {1, 0.0f, 0.0f, 0.0f},
      {2, 0.1f, 0.0f, 0.5f},  // on top of 1
      {3, 0.0f, 0.0f, 2.0f},
      {4, 0.0f, 0.0f, 3.0f},  // the chain cannot reach its rest: 3 bones of 1.2 over 3.0
  }};

  SECTION("empty weights are all ones, bit for bit; the pin is 0 whatever the weights say") {
    const std::vector<float> ones(4, 1.0f);
    std::array<KinematicNodePose, 4> a = given;
    std::array<KinematicNodePose, 4> b = given;
    kin::BoneDistanceConstraintParams params;
    params.iterationCount = 16;
    params.pinnedNodeId = 1;
    params.hasPinnedNode = true;
    REQUIRE(kin::solveBoneDistanceConstraints(skeleton, std::span(a), params));
    params.nodeWeights = ones;
    REQUIRE(kin::solveBoneDistanceConstraints(skeleton, std::span(b), params));
    for (std::size_t i = 0; i < a.size(); ++i) {
      CHECK(a[i].worldX == b[i].worldX);
      CHECK(a[i].worldZ == b[i].worldZ);
    }
    CHECK(b[0].worldX == given[0].worldX);
    CHECK(b[0].worldZ == given[0].worldZ);
  }

  SECTION("bones alone: both ends held, the free cells take every correction") {
    const std::vector<float> weights = {0.0f, 1.0f, 1.0f, 0.0f};
    std::array<KinematicNodePose, 4> nodes = given;
    nodes[3].worldZ = 3.4f;  // reachable: the free cells can hold every bone at its rest
    const float endZ = nodes[3].worldZ;
    kin::BoneDistanceConstraintParams params;
    params.iterationCount = 64;
    params.nodeWeights = weights;
    REQUIRE(kin::solveBoneDistanceConstraints(skeleton, std::span(nodes), params));
    CHECK(nodes[0].worldX == given[0].worldX);
    CHECK(nodes[0].worldZ == given[0].worldZ);
    CHECK(nodes[3].worldX == given[3].worldX);
    CHECK(nodes[3].worldZ == endZ);
    CHECK(kin::maxBoneLengthError(skeleton, std::span(nodes)) < 1.0e-3f);
  }

  SECTION("bones, exclusion and the tree restore: the held cells never move") {
    const std::vector<float> weights = {0.0f, 1.0f, 1.0f, 0.0f};
    std::array<KinematicNodePose, 4> nodes = given;
    kin::BoneDistanceConstraintParams boneParams;
    boneParams.iterationCount = 16;
    boneParams.nodeWeights = weights;
    kin::BodyCollisionParams collisionParams;
    collisionParams.cellRadius = 0.6f;  // contact 1.2: every pair responds (no filter)
    collisionParams.detection = engine::core::collision::Detection::Discrete;
    collisionParams.nodeWeights = weights;
    kin::BodyCollisionScratch scratch;
    const kin::NodeSpanIndex<KinematicNodePose> index{std::span(nodes)};
    kin::prepareBodyCollision(skeleton, std::span(nodes), index, collisionParams, scratch);
    REQUIRE(scratch.colliderWeight.size() == 4);
    CHECK(scratch.colliderWeight[0] == 0.0f);
    CHECK(scratch.colliderWeight[1] == 1.0f);
    CHECK(scratch.colliderWeight[3] == 0.0f);
    REQUIRE(kin::solveBonesWithPreparedCollision(skeleton, std::span(nodes), index, boneParams,
                                                 scratch, true));
    CHECK(nodes[0].worldX == given[0].worldX);
    CHECK(nodes[0].worldZ == given[0].worldZ);
    CHECK(nodes[3].worldX == given[3].worldX);
    CHECK(nodes[3].worldZ == given[3].worldZ);
    // The free cells are out of every overlap (the held pair 1-4 is 3.0 apart).
    for (std::size_t i = 0; i < nodes.size(); ++i) {
      for (std::size_t k = i + 1; k < nodes.size(); ++k) {
        CHECK(edgeLength(nodes[i], nodes[k]) > 1.2f - 1.0e-3f);
      }
    }
  }

  SECTION("the tree restore lays a held node's subtree from where it is") {
    std::array<KinematicNodePose, 4> nodes = {{
        {1, 0.0f, 0.0f, 0.0f},
        {2, 0.0f, 0.0f, 1.5f},
        {3, 0.0f, 0.0f, 3.0f},
        {4, 0.0f, 0.0f, 4.0f},
    }};
    const kin::NodeSpanIndex<KinematicNodePose> index{std::span(nodes)};
    std::array<KinematicNodePose, 4> free = nodes;
    kin::restoreRestLengthsAlongTree(skeleton, std::span(free), index);
    CHECK(free[1].worldZ == Catch::Approx(1.2f));  // without weights: every edge at its rest
    CHECK(free[3].worldZ == Catch::Approx(3.6f));
    const std::vector<float> weights = {1.0f, 1.0f, 0.0f, 1.0f};
    kin::restoreRestLengthsAlongTree(skeleton, std::span(nodes), index, {}, weights);
    CHECK(nodes[1].worldZ == Catch::Approx(1.2f));
    CHECK(nodes[2].worldZ == 3.0f);                    // held: stays
    CHECK(nodes[3].worldZ == Catch::Approx(4.2f));     // laid from the held node at its rest
  }
}

// A correction along a bridge moves both sides, each as a rigid piece (D215 amended, Paul
// 2026-12-08): a tree edge that no loop bone joins across splits its correction between the part
// hanging off it and the rest of the body inversely to each side's total resistance (drag), as an
// internal force moves two loosely joined bodies in an overdamped world; a side holding a fixed
// node takes none. Until then the sweep moved only each bone's two end nodes, so a part hanging
// off a loop was towed through its own free hinges (a gestating bud's mouth bent ~27 deg on its
// feed). A chain joined back to the body, or a body with no loop bone, is solved as before.
TEST_CASE("bone solve moves both sides of a bridge rigidly, shares by resistance",
          "[engine][kinematics][bone-constraint][part][gate1]") {
  namespace kin = engine::core::kinematics;
  // Root 1 with the loop 1-2-3 (tree edges 1-2, 1-3; loop bone 2-3), and the bent chain 3-4-5-6
  // hanging off node 3.
  const std::array<KinematicNodePose, 6> given = {{
      {1, 0.0f, 0.0f, 0.0f},
      {2, 1.2f, 0.0f, 0.0f},
      {3, 0.6f, 0.0f, 1.0392305f},
      {4, 0.6f, 0.0f, 2.2392305f},
      {5, 1.4f, 0.0f, 3.1f},
      {6, 2.4f, 0.0f, 3.4f},
  }};
  const std::vector<KinematicBone> bones = {
      {1, 2, 1.2f, 0.0f},
      {1, 3, 1.2f, 0.0f},
      {3, 4, edgeLength(given[2], given[3]), 0.0f},
      {4, 5, edgeLength(given[3], given[4]), 0.0f},
      {5, 6, edgeLength(given[4], given[5]), 0.0f},
  };
  const KinematicSkeleton skeleton = KinematicSkeleton::buildFromBones(bones, 1);
  REQUIRE(skeleton.jointCount() == 6);
  const auto turnOf = [](const KinematicNodePose& a, const KinematicNodePose& b) {
    return std::atan2(b.worldZ - a.worldZ, b.worldX - a.worldX);
  };
  const auto angleAt = [](const KinematicNodePose& a, const KinematicNodePose& m,
                          const KinematicNodePose& b) {
    const float t = std::atan2(b.worldZ - m.worldZ, b.worldX - m.worldX) -
                    std::atan2(a.worldZ - m.worldZ, a.worldX - m.worldX);
    return std::atan2(std::sin(t), std::cos(t));
  };
  const kin::BodyCollisionScratch noCollision;  // bones alone
  const std::vector<kin::LoopBone> loops = {{2, 3, 1.2f}};  // at its length

  SECTION("the bridges, their two sides and the sides' shares") {
    kin::BoneDistanceConstraintParams params;
    params.loops = loops;
    std::array<KinematicNodePose, 6> nodes = given;
    const kin::NodeSpanIndex<KinematicNodePose> index{std::span(nodes)};
    kin::BridgeCarry carry;
    const auto far = [&](std::uint32_t id) {
      const std::size_t j = skeleton.jointIndex(id);
      std::vector<std::size_t> v(carry.farNodes.begin() + carry.begin[j],
                                 carry.farNodes.begin() + carry.begin[j + 1]);
      std::sort(v.begin(), v.end());
      return v;
    };
    const auto nearCount = [&](std::uint32_t id) {
      const std::size_t j = skeleton.jointIndex(id);
      return carry.nearBegin[j + 1] - carry.nearBegin[j];
    };
    const auto shares = [&](std::uint32_t id) {
      const std::size_t j = skeleton.jointIndex(id);
      return std::pair<float, float>{carry.shareNear[j], carry.shareFar[j]};
    };
    kin::prepareBridgeCarry(skeleton, index, params, carry);
    CHECK(far(2).empty());  // 1-2 and 1-3: crossed by the loop bone 2-3
    CHECK(far(3).empty());
    CHECK(far(4) == std::vector<std::size_t>{3, 4, 5});  // 3-4: far side 4, 5, 6
    CHECK(nearCount(4) == 3u);
    CHECK(far(5) == std::vector<std::size_t>{4, 5});
    CHECK(far(6) == std::vector<std::size_t>{5});  // a leaf: its far side is its node
    CHECK(nearCount(6) == 5u);
    // Equal resistance: each side moves by the other's share of the total.
    CHECK(shares(4).first == Catch::Approx(0.5f));
    CHECK(shares(4).second == Catch::Approx(0.5f));
    CHECK(shares(6).first == Catch::Approx(1.0f / 6.0f));
    CHECK(shares(6).second == Catch::Approx(5.0f / 6.0f));
    // A heavier far side moves less.
    const std::vector<float> resistance = {1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 4.0f};
    params.nodeResistance = resistance;
    kin::prepareBridgeCarry(skeleton, index, params, carry);
    CHECK(shares(6).first == Catch::Approx(4.0f / 9.0f));
    CHECK(shares(6).second == Catch::Approx(5.0f / 9.0f));
    CHECK(shares(4).first == Catch::Approx(6.0f / 9.0f));
    // A held side takes none: the pin (near), a held far cell, both.
    params.pinnedNodeId = 1;
    params.hasPinnedNode = true;
    kin::prepareBridgeCarry(skeleton, index, params, carry);
    CHECK(shares(4) == std::pair<float, float>{0.0f, 1.0f});
    params.hasPinnedNode = false;
    const std::vector<float> weights = {1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 0.0f};  // 6 held
    params.nodeWeights = weights;
    kin::prepareBridgeCarry(skeleton, index, params, carry);
    CHECK(shares(4) == std::pair<float, float>{1.0f, 0.0f});
    params.hasPinnedNode = true;
    kin::prepareBridgeCarry(skeleton, index, params, carry);
    CHECK(shares(4) == std::pair<float, float>{0.0f, 0.0f});
    // The same with the loop listed twice in another order (the graph alone decides).
    params.hasPinnedNode = false;
    params.nodeWeights = {};
    params.nodeResistance = {};
    kin::prepareBridgeCarry(skeleton, index, params, carry);
    const std::vector<std::size_t> farBefore = carry.farNodes;
    const std::vector<float> nearShares = carry.shareNear;
    const std::vector<kin::LoopBone> twice = {{3, 2, 1.2f}, {2, 3, 1.2f}};
    params.loops = twice;
    kin::prepareBridgeCarry(skeleton, index, params, carry);
    CHECK(carry.farNodes == farBefore);
    CHECK(carry.shareNear == nearShares);
  }

  SECTION("a stretched bridge moves both sides rigidly; the resistance-weighted centre stays") {
    // 3-4 stretched by 0.3 along its own line: the chain 4-5-6 moved out as one piece.
    std::array<KinematicNodePose, 6> start = given;
    const float ux = (given[3].worldX - given[2].worldX) / edgeLength(given[2], given[3]);
    const float uz = (given[3].worldZ - given[2].worldZ) / edgeLength(given[2], given[3]);
    for (std::size_t i = 3; i < 6; ++i) {
      start[i].worldX += 0.3f * ux;
      start[i].worldZ += 0.3f * uz;
    }
    const std::vector<float> resistance = {1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 3.0f};  // near 3, far 5
    kin::BoneDistanceConstraintParams params;
    params.iterationCount = 16;
    params.loops = loops;
    params.nodeResistance = resistance;
    std::array<KinematicNodePose, 6> nodes = start;
    const kin::NodeSpanIndex<KinematicNodePose> index{std::span(nodes)};
    REQUIRE(kin::solveBonesWithPreparedCollision(skeleton, std::span(nodes), index, params,
                                                 noCollision, true));
    CHECK(kin::maxBoneLengthError(skeleton, std::span(nodes)) < 1.0e-4f);
    for (std::size_t i = 0; i < 3; ++i) {  // the near side: 0.3 x 5/8 toward the far side
      CHECK(nodes[i].worldX - start[i].worldX == Catch::Approx(0.1875f * ux).margin(1.0e-4));
      CHECK(nodes[i].worldZ - start[i].worldZ == Catch::Approx(0.1875f * uz).margin(1.0e-4));
    }
    for (std::size_t i = 3; i < 6; ++i) {  // the far side: 0.3 x 3/8 back
      CHECK(nodes[i].worldX - start[i].worldX == Catch::Approx(-0.1125f * ux).margin(1.0e-4));
      CHECK(nodes[i].worldZ - start[i].worldZ == Catch::Approx(-0.1125f * uz).margin(1.0e-4));
    }
    double cx = 0.0;
    double cz = 0.0;
    for (std::size_t i = 0; i < 6; ++i) {
      cx += resistance[i] * (nodes[i].worldX - start[i].worldX);
      cz += resistance[i] * (nodes[i].worldZ - start[i].worldZ);
    }
    CHECK(std::abs(cx) < 1.0e-4);
    CHECK(std::abs(cz) < 1.0e-4);
    // A far side holding a fixed node stays; the near side takes the whole correction.
    const std::vector<float> weights = {1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 0.0f};
    params.nodeWeights = weights;
    std::array<KinematicNodePose, 6> held = start;
    REQUIRE(kin::solveBonesWithPreparedCollision(skeleton, std::span(held), index, params,
                                                 noCollision, true));
    for (std::size_t i = 3; i < 6; ++i) {
      CHECK(held[i].worldX == start[i].worldX);
      CHECK(held[i].worldZ == start[i].worldZ);
    }
    CHECK(held[0].worldX - start[0].worldX == Catch::Approx(0.3f * ux).margin(1.0e-4));
    CHECK(edgeLength(held[2], held[3]) == Catch::Approx(edgeLength(given[2], given[3])).margin(1.0e-4));
  }

  SECTION("the loop's correction carries the chain: its bones keep their turns, it is not bent") {
    const std::vector<kin::LoopBone> contracted = {{2, 3, 0.9f}};
    kin::BoneDistanceConstraintParams params;
    params.iterationCount = 16;
    params.loops = contracted;
    params.pinnedNodeId = 1;
    params.hasPinnedNode = true;
    std::array<KinematicNodePose, 6> carried = given;
    const kin::NodeSpanIndex<KinematicNodePose> index{std::span(carried)};
    REQUIRE(kin::solveBonesWithPreparedCollision(skeleton, std::span(carried), index, params,
                                                 noCollision, true));
    CHECK(edgeLength(carried[1], carried[2]) == Catch::Approx(0.9f).margin(0.02f));
    CHECK(carried[2].worldX != given[2].worldX);  // the loop moved the chain's anchor
    CHECK(kin::maxBoneLengthError(skeleton, std::span(carried)) < 0.02f);
    CHECK(turnOf(carried[3], carried[4]) == Catch::Approx(turnOf(given[3], given[4])).margin(1.0e-4));
    CHECK(turnOf(carried[4], carried[5]) == Catch::Approx(turnOf(given[4], given[5])).margin(1.0e-4));
    CHECK(angleAt(carried[3], carried[4], carried[5]) ==
          Catch::Approx(angleAt(given[3], given[4], given[5])).margin(1.0e-4));
    // The same solve towing node by node (the plain sweep, as before D215) bends the chain.
    std::array<KinematicNodePose, 6> towed = given;
    REQUIRE(kin::solveBoneDistanceConstraints(skeleton, std::span(towed), params));
    CHECK(std::abs(angleAt(towed[3], towed[4], towed[5]) - angleAt(given[3], given[4], given[5])) >
          0.01f);  // 1.9 deg on this build
    CHECK(std::abs(turnOf(towed[4], towed[5]) - turnOf(given[4], given[5])) > 0.01f);  // 1.3 deg
  }

  SECTION("a chain joined back to the body, or a body with no loop, is solved as before") {
    const std::vector<kin::LoopBone> closed = {{2, 3, 0.9f}, {6, 2, 3.0f}};
    for (int which = 0; which < 2; ++which) {
      kin::BoneDistanceConstraintParams params;
      params.iterationCount = 16;
      params.pinnedNodeId = 1;
      params.hasPinnedNode = true;
      if (which == 0) {
        params.loops = closed;  // no tree edge is a bridge
      }  // which == 1: no loop bone at all (a plain tree; 1-3 stretched to move something)
      std::array<KinematicNodePose, 6> a = given;
      if (which == 1) {
        a[2].worldX += 0.3f;
      }
      std::array<KinematicNodePose, 6> b = a;
      const kin::NodeSpanIndex<KinematicNodePose> index{std::span(a)};
      REQUIRE(kin::solveBonesWithPreparedCollision(skeleton, std::span(a), index, params,
                                                   noCollision, true));
      REQUIRE(kin::solveBoneDistanceConstraints(skeleton, std::span(b), params));
      for (std::size_t i = 0; i < a.size(); ++i) {
        CHECK(a[i].worldX == b[i].worldX);
        CHECK(a[i].worldZ == b[i].worldZ);
      }
    }
  }
}
