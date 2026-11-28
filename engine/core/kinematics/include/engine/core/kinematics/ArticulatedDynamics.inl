#pragma once

#include "engine/core/kinematics/ForwardKinematics.hpp"
#include "engine/core/kinematics/BoneDistanceConstraint.hpp"
#include "engine/core/kinematics/KinematicNodeLookup.hpp"
#include "engine/core/kinematics/NodeMediumDrag.hpp"
#include "engine/core/kinematics/BodyCollision.hpp"
#include "engine/core/kinematics/WorldPoseSync.hpp"
#include "engine/core/kinematics/Math.hpp"

#include <algorithm>
#include <cmath>

namespace engine::core::kinematics {

namespace articulated_detail {

template <typename NodeLike, std::size_t Extent, typename HeightAtXZ>
bool fkFromState(const KinematicSkeleton& skeleton, ArticulatedBodyState& state,
                 std::span<NodeLike, Extent> nodes, const NodeSpanIndex<NodeLike>& nodeIndex,
                 HeightAtXZ&& heightAtXZ) {
  if (!skeleton.valid() || state.jointYawDelta.size() != skeleton.jointCount()) {
    return false;
  }

  return solveForwardKinematicsFromDeltas(
      skeleton, std::span<const float>(state.jointYawDelta), state.rootWorldYaw, nodes,
      std::forward<HeightAtXZ>(heightAtXZ), state.fkScratch, nodeIndex);
}

}  // namespace articulated_detail

template <typename NodeLike, std::size_t Extent, typename HeightAtXZ>
bool solveForwardKinematicsFromBodyState(const KinematicSkeleton& skeleton,
                                         ArticulatedBodyState& state,
                                         std::span<NodeLike, Extent> nodes,
                                         HeightAtXZ&& heightAtXZ) {
  const NodeSpanIndex<NodeLike> nodeIndex(nodes);
  return articulated_detail::fkFromState(skeleton, state, nodes, nodeIndex,
                                         std::forward<HeightAtXZ>(heightAtXZ));
}

template <typename NodeLike, std::size_t Extent>
bool resolveSpineAxisAtNode(const KinematicSkeleton& skeleton, std::span<NodeLike, Extent> nodes,
                            const NodeSpanIndex<NodeLike>& nodeIndex, std::uint32_t nodeId,
                            float& axisX, float& axisZ) {
  const std::size_t nodeIndexInSpan = nodeIndex.indexOf(nodeId);
  if (nodeIndexInSpan == kInvalidNodeSpanIndex) {
    return false;
  }

  const NodeLike& node = nodes[nodeIndexInSpan];

  for (std::size_t jointIndex = 0; jointIndex < skeleton.jointCount(); ++jointIndex) {
    const KinematicSkeleton::Joint& joint = skeleton.joint(jointIndex);
    if (joint.parentIndex < 0) {
      continue;
    }

    const KinematicSkeleton::Joint& parentJoint =
        skeleton.joint(static_cast<std::size_t>(joint.parentIndex));
    if (parentJoint.nodeId != nodeId) {
      continue;
    }

    const std::size_t childIndex = nodeIndex.indexOf(joint.nodeId);
    if (childIndex == kInvalidNodeSpanIndex) {
      continue;
    }

    const NodeLike& child = nodes[childIndex];
    axisX = child.worldX - node.worldX;
    axisZ = child.worldZ - node.worldZ;
    const float len = std::hypot(axisX, axisZ);
    if (len <= 1.0e-6f) {
      return false;
    }

    axisX /= len;
    axisZ /= len;
    return true;
  }

  for (std::size_t jointIndex = 0; jointIndex < skeleton.jointCount(); ++jointIndex) {
    const KinematicSkeleton::Joint& joint = skeleton.joint(jointIndex);
    if (joint.nodeId != nodeId || joint.parentIndex < 0) {
      continue;
    }

    const KinematicSkeleton::Joint& parentJoint =
        skeleton.joint(static_cast<std::size_t>(joint.parentIndex));
    const std::size_t parentIndex = nodeIndex.indexOf(parentJoint.nodeId);
    if (parentIndex == kInvalidNodeSpanIndex) {
      continue;
    }

    const NodeLike& parent = nodes[parentIndex];
    axisX = node.worldX - parent.worldX;
    axisZ = node.worldZ - parent.worldZ;
    const float len = std::hypot(axisX, axisZ);
    if (len <= 1.0e-6f) {
      return false;
    }

    axisX /= len;
    axisZ /= len;
    return true;
  }

  return false;
}

template <typename NodeLike, std::size_t Extent>
bool resolveSpineAxisAtNode(const KinematicSkeleton& skeleton, std::span<NodeLike, Extent> nodes,
                            std::uint32_t nodeId, float& axisX, float& axisZ) {
  const NodeSpanIndex<NodeLike> nodeIndex(nodes);
  return resolveSpineAxisAtNode(skeleton, nodes, nodeIndex, nodeId, axisX, axisZ);
}

template <typename NodeLike, std::size_t Extent, typename HeightAtXZ>
bool stepArticulatedBody(const KinematicSkeleton& skeleton, ArticulatedBodyState& state,
                         std::span<NodeLike, Extent> nodes, std::span<const MuscleCommand> muscles,
                         std::span<const ExternalImpulse> impulses,
                         const ArticulatedStepParams& params, HeightAtXZ&& heightAtXZ) {
  if (!skeleton.valid()) {
    return false;
  }

  state.ensureJointCount(skeleton.jointCount());

  const std::size_t rootJointIndex = skeleton.jointIndex(skeleton.rootNodeId());
  if (rootJointIndex >= skeleton.jointCount()) {
    return false;
  }

  const NodeSpanIndex<NodeLike> nodeIndex(nodes);
  const std::size_t rootNodeIndex = nodeIndex.indexOf(skeleton.rootNodeId());
  if (rootNodeIndex == kInvalidNodeSpanIndex) {
    return false;
  }

  // Where every node starts the step: the continuous collision test sweeps from here.
  captureBodyStartPose(nodes, state.collisionScratch);
  setBodyStartFrame(nodes, nodeIndex, skeleton.rootNodeId(), state.rootWorldYaw,
                    state.collisionScratch);

  for (const MuscleCommand& muscle : muscles) {
    if (muscle.jointIndex >= skeleton.jointCount()) {
      continue;
    }

    const KinematicSkeleton::Joint& joint = skeleton.joint(muscle.jointIndex);
    if (joint.parentIndex < 0) {
      continue;
    }

    float& yaw = state.jointYawDelta[muscle.jointIndex];
    float& yawVel = state.jointYawVel[muscle.jointIndex];
    const float accel =
        muscle.stiffness * (muscle.targetYawDelta - yaw) - muscle.damping * yawVel;
    yawVel += accel;
    yaw += yawVel;

    const float bind = joint.bindLocalYaw;
    const float minDelta = joint.constraint.minLocalYaw - bind;
    const float maxDelta = joint.constraint.maxLocalYaw - bind;
    yaw = std::clamp(yaw, minDelta, maxDelta);
    if (yaw <= minDelta || yaw >= maxDelta) {
      yawVel *= 0.5f;
    }
  }

  if (!articulated_detail::fkFromState(skeleton, state, nodes, nodeIndex,
                                       std::forward<HeightAtXZ>(heightAtXZ))) {
    return false;
  }
  // The joint state re-poses the body at its bones' lengths for this step. When those changed
  // (a bone contracting or relaxing) the re-pose is a change of shape, and like the bone solve it
  // turns the body by nothing: its net turn from where the body started the step is taken out
  // about the root, and the joint state is measured from that pose.
  if (params.holdTurnInBoneSolve && state.collisionScratch.hasStart &&
      state.collisionScratch.startX.size() == nodes.size()) {
    bool sameNodes = true;
    for (std::size_t i = 0; i < nodes.size() && sameNodes; ++i) {
      sameNodes = state.collisionScratch.startId[i] == nodes[i].id;
    }
    if (sameNodes) {
      removeNetTurn(skeleton, nodes, nodeIndex, state.collisionScratch.startX,
                    state.collisionScratch.startZ, true, skeleton.rootNodeId());
      syncJointYawDeltasFromWorld(skeleton, nodes, state);
    }
  }

  NodeLike& rootNode = nodes[rootNodeIndex];

  state.rootVelX += params.mediumVelX;
  state.rootVelZ += params.mediumVelZ;

  const float linearRetention = std::max(0.0f, 1.0f - params.linearDrag);
  const float yawRetention = std::max(0.0f, 1.0f - params.yawDamping);
  state.rootVelX *= linearRetention;
  state.rootVelZ *= linearRetention;
  state.rootYawRate *= yawRetention;

  rootNode.worldX += state.rootVelX;
  rootNode.worldZ += state.rootVelZ;
  state.rootWorldYaw = normalizeAngle(state.rootWorldYaw + state.rootYawRate);

  if (!articulated_detail::fkFromState(skeleton, state, nodes, nodeIndex,
                                       std::forward<HeightAtXZ>(heightAtXZ))) {
    return false;
  }

  bool worldPoseDeformed = false;
  if (params.nodeLinearDrag > 0.0f) {
    if (params.nodeMediumVelX.size() == nodes.size() &&
        params.nodeMediumVelZ.size() == nodes.size()) {
      applyPerNodeMediumDrag(skeleton, nodes, nodeIndex, params.nodeMediumVelX,
                             params.nodeMediumVelZ, params.nodeLinearDrag,
                             params.nodeDragDepthGain);
    } else {
      applyPerNodeMediumDrag(skeleton, nodes, nodeIndex, params.mediumVelX, params.mediumVelZ,
                             params.nodeLinearDrag, params.nodeDragDepthGain);
    }
    worldPoseDeformed = true;
  }

  const float rootX = rootNode.worldX;
  const float rootZ = rootNode.worldZ;

  for (const ExternalImpulse& impulse : impulses) {
    const std::size_t impulseNodeIndex = nodeIndex.indexOf(impulse.nodeId);
    if (impulseNodeIndex == kInvalidNodeSpanIndex) {
      continue;
    }

    float axisX = 0.0f;
    float axisZ = 0.0f;
    NodeLike& target = nodes[impulseNodeIndex];
    if (resolveSpineAxisAtNode(skeleton, nodes, nodeIndex, impulse.nodeId, axisX, axisZ)) {
      const float axial = impulse.impulseX * axisX + impulse.impulseZ * axisZ;
      const float displacement = axial * params.invMass;
      target.worldX += axisX * displacement;
      target.worldZ += axisZ * displacement;
      worldPoseDeformed = true;

      const float lateralX = impulse.impulseX - axisX * axial;
      const float lateralZ = impulse.impulseZ - axisZ * axial;
      const float leverX = target.worldX - rootX;
      const float leverZ = target.worldZ - rootZ;
      state.rootYawRate += (leverX * lateralZ - leverZ * lateralX) * params.invInertia;
    } else {
      state.rootVelX += impulse.impulseX * params.invMass;
      state.rootVelZ += impulse.impulseZ * params.invMass;
      worldPoseDeformed = true;

      const float leverX = target.worldX - rootX;
      const float leverZ = target.worldZ - rootZ;
      state.rootYawRate +=
          (leverX * impulse.impulseZ - leverZ * impulse.impulseX) * params.invInertia;
    }
  }

  const bool solveBones = params.solveBoneConstraints && skeleton.jointCount() >= 2;
  const bool solveCollision = params.cellColliderRadius > 0.0f && skeleton.jointCount() >= 2;
  if (solveBones || solveCollision) {
    BoneDistanceConstraintParams boneParams;
    boneParams.iterationCount = std::max(1, params.boneConstraintIterations);
    boneParams.stiffness = std::clamp(params.boneConstraintStiffness, 0.0f, 1.0f);
    boneParams.holdTurn = params.holdTurnInBoneSolve;
    BodyCollisionParams collisionParams;
    collisionParams.cellRadius = solveCollision ? params.cellColliderRadius : 0.0f;
    collisionParams.detection = params.continuousCollision
                                    ? engine::core::collision::Detection::Continuous
                                    : engine::core::collision::Detection::Discrete;
    collisionParams.pairFilter = params.collisionPairFilter;
    collisionParams.boneRadius = solveCollision ? params.boneColliderRadius : 0.0f;
    collisionParams.boneLayer = params.boneColliderLayer;
    collisionParams.sticks = params.boneSticks;
    collisionParams.loopBones = params.loopBones;
    boneParams.loops = params.loopBones;
    // Sweep the change of shape only: the body's own turn and travel this step are rigid.
    collisionParams.bodyFrame = true;
    collisionParams.frameYaw = state.rootWorldYaw;
    if (params.pinKinematicRootDuringBones) {
      boneParams.pinnedNodeId = skeleton.rootNodeId();
      boneParams.hasPinnedNode = true;
      collisionParams.pinnedNodeId = skeleton.rootNodeId();
      collisionParams.hasPinnedNode = true;
    }
    solveBonesWithCollision(skeleton, nodes, nodeIndex, boneParams, collisionParams,
                            state.collisionScratch, solveBones);
    worldPoseDeformed = true;
  }

  refreshNodeWorldY(skeleton, nodes, nodeIndex, std::forward<HeightAtXZ>(heightAtXZ));
  if (worldPoseDeformed) {
    syncJointYawDeltasFromWorld(skeleton, nodes, state);
  }

  return true;
}

}  // namespace engine::core::kinematics
