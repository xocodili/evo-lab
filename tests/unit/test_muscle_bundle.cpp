// Joint-bend measurement (2026-11-26 fibre-bundle audit; the muscle retired 2026-11-28).
//
// The joint-bending muscle (campAxonBundleTension -> muscle PD target, flex limits
// applyCampJointFlexLimits) retired with D60/D77: bones contract by the energy through their
// fibres instead (tests/unit/test_contraction.cpp). Its cases 1 (twins in the tension), 2 (every
// muscle bone driven) and 4 (bend under traffic and return) went with it. Case 3 is kept: it
// pins the measurement of a joint bound near +/-pi (a wrapped angle measured the short way round
// within a limit arc), which the engine still does for any limited joint.

#include "engine/core/kinematics/ArticulatedDynamics.hpp"
#include "engine/core/kinematics/ForwardKinematics.hpp"
#include "engine/core/kinematics/KinematicSkeleton.hpp"
#include "engine/core/kinematics/Math.hpp"
#include "engine/core/kinematics/WorldPoseSync.hpp"

#include "sim/NeuronSignal.hpp"
#include "sim/BarrenWorld.hpp"
#include "sim/CampTopology.hpp"
#include "sim/CellConstants.hpp"
#include "sim/CellPopulation.hpp"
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
  // A limit arc about each bind (a fixture: the retired muscle's was +/-0.38 rad), so the arc of
  // the bind-pi joint straddles +/-pi.
  for (std::size_t j = 1; j < skeleton.jointCount(); ++j) {
    kin::KinematicSkeleton::Joint& joint = skeleton.joint(j);
    joint.constraint.minLocalYaw = joint.bindLocalYaw - 0.38f;
    joint.constraint.maxLocalYaw = joint.bindLocalYaw + 0.38f;
  }
  return skeleton;
}

std::array<kin::KinematicNodePose, 4> chainNodes() {
  return {{{2, 0, 0, 0}, {1, 0, 0, 0}, {3, 0, 0, 0}, {4, 0, 0, 0}}};
}

}  // namespace

TEST_CASE("muscle bundle 3: a bend from a bind near pi is measured the short way round",
          "[kinematics][muscle-bundle][part][gate1]") {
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
