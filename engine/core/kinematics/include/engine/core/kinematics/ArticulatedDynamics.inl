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

// The overdamped body's weights: each node's drag factor (params.nodeDragFactors, empty = 1 at
// every node; 0 = no drag); when none drags, every node weighs 1 (the whole mass is the centre).
template <typename NodeLike, std::size_t Extent>
std::vector<double> dragWeights(const KinematicSkeleton& skeleton, std::span<NodeLike, Extent> nodes,
                                const NodeSpanIndex<NodeLike>& nodeIndex,
                                const ArticulatedStepParams& params, std::size_t& dragging) {
  std::vector<double> w(nodes.size(), 0.0);
  const bool perNode = params.nodeDragFactors.size() == nodes.size();
  dragging = 0;
  for (std::size_t j = 0; j < skeleton.jointCount(); ++j) {
    const std::size_t i = nodeIndex.indexOf(skeleton.joint(j).nodeId);
    if (i == kInvalidNodeSpanIndex) {
      continue;
    }
    const double factor = perNode ? static_cast<double>(params.nodeDragFactors[i]) : 1.0;
    if (factor > 0.0) {
      w[i] = factor;
      ++dragging;
    }
  }
  if (dragging == 0) {
    for (std::size_t j = 0; j < skeleton.jointCount(); ++j) {
      const std::size_t i = nodeIndex.indexOf(skeleton.joint(j).nodeId);
      if (i != kInvalidNodeSpanIndex) {
        w[i] = 1.0;
      }
    }
  }
  return w;
}

// Turn every joint node by `turn` (yaw convention: direction (sin, cos) in XZ, a positive turn
// runs north -> east) about (cx, cz), then translate by (tx, tz). Joint order (stable).
template <typename NodeLike, std::size_t Extent>
void moveRigid(const KinematicSkeleton& skeleton, std::span<NodeLike, Extent> nodes,
               const NodeSpanIndex<NodeLike>& nodeIndex, double cx, double cz, double turn,
               double tx, double tz) {
  const double c = std::cos(turn);
  const double s = std::sin(turn);
  for (std::size_t j = 0; j < skeleton.jointCount(); ++j) {
    const std::size_t i = nodeIndex.indexOf(skeleton.joint(j).nodeId);
    if (i == kInvalidNodeSpanIndex) {
      continue;
    }
    const double rx = nodes[i].worldX - cx;
    const double rz = nodes[i].worldZ - cz;
    // A yaw turn t takes (sin a, cos a) to (sin(a + t), cos(a + t)).
    nodes[i].worldX = static_cast<float>(cx + rx * c + rz * s + tx);
    nodes[i].worldZ = static_cast<float>(cz - rx * s + rz * c + tz);
  }
}

// Internal forces never move or turn the body: carry the reached pose back onto the start pose's
// drag centre and best-fit heading (2D Kabsch about the weighted centres), keeping its shape.
template <typename NodeLike, std::size_t Extent>
void removeInternalMotion(const KinematicSkeleton& skeleton, std::span<NodeLike, Extent> nodes,
                          const NodeSpanIndex<NodeLike>& nodeIndex, const std::vector<double>& w,
                          const std::vector<float>& fromX, const std::vector<float>& fromZ) {
  double sw = 0.0, nowCx = 0.0, nowCz = 0.0, fromCx = 0.0, fromCz = 0.0;
  for (std::size_t j = 0; j < skeleton.jointCount(); ++j) {
    const std::size_t i = nodeIndex.indexOf(skeleton.joint(j).nodeId);
    if (i == kInvalidNodeSpanIndex || w[i] == 0.0) {
      continue;
    }
    sw += w[i];
    nowCx += w[i] * nodes[i].worldX;
    nowCz += w[i] * nodes[i].worldZ;
    fromCx += w[i] * fromX[i];
    fromCz += w[i] * fromZ[i];
  }
  if (sw <= 0.0) {
    return;
  }
  nowCx /= sw;
  nowCz /= sw;
  fromCx /= sw;
  fromCz /= sw;
  double cross = 0.0;
  double dot = 0.0;
  for (std::size_t j = 0; j < skeleton.jointCount(); ++j) {
    const std::size_t i = nodeIndex.indexOf(skeleton.joint(j).nodeId);
    if (i == kInvalidNodeSpanIndex || w[i] == 0.0) {
      continue;
    }
    const double qx = nodes[i].worldX - nowCx;
    const double qz = nodes[i].worldZ - nowCz;
    const double px = fromX[i] - fromCx;
    const double pz = fromZ[i] - fromCz;
    // Yaw from q to p (positive north -> east): sin = q x p in this convention.
    cross += qz * px - qx * pz;
    dot += qx * px + qz * pz;
  }
  const double turn = (cross == 0.0 && dot == 0.0) ? 0.0 : std::atan2(cross, dot);
  moveRigid(skeleton, nodes, nodeIndex, nowCx, nowCz, turn, fromCx - nowCx, fromCz - nowCz);
}

// The overdamped step (ArticulatedStepParams::cellDrag), entered after the joint state has
// re-posed the body (FK) for this step.
template <typename NodeLike, std::size_t Extent, typename HeightAtXZ>
bool stepOverdamped(const KinematicSkeleton& skeleton, ArticulatedBodyState& state,
                    std::span<NodeLike, Extent> nodes, const NodeSpanIndex<NodeLike>& nodeIndex,
                    std::span<const ExternalImpulse> impulses, const ArticulatedStepParams& params,
                    HeightAtXZ&& heightAtXZ) {
  // (1) Internal: bones and excluded volume (root pinned only as the solver's anchor; the pin's
  // frame is taken out below with everything else the internal forces did to the whole body).
  // The re-pose at this step's bone lengths is internal too: its net move and turn are taken out
  // first, so the continuous test (start pose carried in the body frame) sweeps shape only.
  std::size_t dragging = 0;
  const std::vector<double> w = dragWeights(skeleton, nodes, nodeIndex, params, dragging);
  const BodyCollisionScratch& start = state.collisionScratch;
  bool sameNodes = start.hasStart && start.startX.size() == nodes.size();
  for (std::size_t i = 0; i < nodes.size() && sameNodes; ++i) {
    sameNodes = start.startId[i] == nodes[i].id;
  }
  if (sameNodes) {
    removeInternalMotion(skeleton, nodes, nodeIndex, w, start.startX, start.startZ);
  }
  const bool solveBones = params.solveBoneConstraints && skeleton.jointCount() >= 2;
  const bool solveCollision = params.cellColliderRadius > 0.0f && skeleton.jointCount() >= 2;
  if (solveBones || solveCollision) {
    BoneDistanceConstraintParams boneParams;
    boneParams.iterationCount = std::max(1, params.boneConstraintIterations);
    boneParams.stiffness = std::clamp(params.boneConstraintStiffness, 0.0f, 1.0f);
    boneParams.holdTurn = false;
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
    collisionParams.bodyFrame = true;
    collisionParams.frameYaw = state.rootWorldYaw;
    boneParams.pinnedNodeId = skeleton.rootNodeId();
    boneParams.hasPinnedNode = true;
    collisionParams.pinnedNodeId = skeleton.rootNodeId();
    collisionParams.hasPinnedNode = true;
    // A bridge's correction splits by each side's drag (D215 amended): the step's own weights.
    const std::vector<float> resistance(w.begin(), w.end());
    boneParams.nodeResistance = resistance;
    solveBonesWithCollision(skeleton, nodes, nodeIndex, boneParams, collisionParams,
                            state.collisionScratch, solveBones);
  }
  if (sameNodes) {
    removeInternalMotion(skeleton, nodes, nodeIndex, w, start.startX, start.startZ);
  }

  // (2) External: the overdamped balance, about the drag centre of the reached pose.
  double cx = 0.0;
  double cz = 0.0;
  double sw = 0.0;
  for (std::size_t j = 0; j < skeleton.jointCount(); ++j) {
    const std::size_t i = nodeIndex.indexOf(skeleton.joint(j).nodeId);
    if (i == kInvalidNodeSpanIndex || w[i] == 0.0) {
      continue;
    }
    sw += w[i];
    cx += w[i] * nodes[i].worldX;
    cz += w[i] * nodes[i].worldZ;
  }
  double vx = 0.0;
  double vz = 0.0;
  double turn = 0.0;
  if (sw > 0.0 && dragging > 0) {
    cx /= sw;
    cz /= sw;
    const double drag = params.cellDrag;
    const bool perNodeMedium = params.nodeMediumVelX.size() == nodes.size() &&
                               params.nodeMediumVelZ.size() == nodes.size();
    const auto mediumAt = [&](std::size_t i, double& ux, double& uz) {
      ux = perNodeMedium ? params.nodeMediumVelX[i] : params.mediumVelX;
      uz = perNodeMedium ? params.nodeMediumVelZ[i] : params.mediumVelZ;
    };
    double fx = 0.0;
    double fz = 0.0;
    double torque = 0.0;  // yaw convention: positive north -> east, r x F = rz Fx - rx Fz
    for (const ExternalImpulse& impulse : impulses) {
      const std::size_t i = nodeIndex.indexOf(impulse.nodeId);
      if (i == kInvalidNodeSpanIndex) {
        continue;
      }
      fx += impulse.impulseX;
      fz += impulse.impulseZ;
      torque += (nodes[i].worldZ - cz) * impulse.impulseX - (nodes[i].worldX - cx) * impulse.impulseZ;
    }
    double meanUx = 0.0;
    double meanUz = 0.0;
    for (std::size_t j = 0; j < skeleton.jointCount(); ++j) {
      const std::size_t i = nodeIndex.indexOf(skeleton.joint(j).nodeId);
      if (i == kInvalidNodeSpanIndex || w[i] == 0.0) {
        continue;
      }
      double ux = 0.0;
      double uz = 0.0;
      mediumAt(i, ux, uz);
      meanUx += w[i] * ux;
      meanUz += w[i] * uz;
    }
    meanUx /= sw;
    meanUz /= sw;
    double rotationalDrag = 0.0;
    double mediumTorque = 0.0;
    for (std::size_t j = 0; j < skeleton.jointCount(); ++j) {
      const std::size_t i = nodeIndex.indexOf(skeleton.joint(j).nodeId);
      if (i == kInvalidNodeSpanIndex || w[i] == 0.0) {
        continue;
      }
      const double rx = nodes[i].worldX - cx;
      const double rz = nodes[i].worldZ - cz;
      double ux = 0.0;
      double uz = 0.0;
      mediumAt(i, ux, uz);
      rotationalDrag += drag * w[i] * (rx * rx + rz * rz);
      mediumTorque += drag * w[i] * (rz * (ux - meanUx) - rx * (uz - meanUz));
    }
    vx = fx / (sw * drag) + meanUx;
    vz = fz / (sw * drag) + meanUz;
    if (rotationalDrag > 0.0) {
      turn = (torque + mediumTorque) / rotationalDrag;
    }
  } else {
    // No dragging node: the centre for an imposed motion is the whole mass.
    cx = 0.0;
    cz = 0.0;
    std::size_t n = 0;
    for (std::size_t j = 0; j < skeleton.jointCount(); ++j) {
      const std::size_t i = nodeIndex.indexOf(skeleton.joint(j).nodeId);
      if (i != kInvalidNodeSpanIndex) {
        cx += nodes[i].worldX;
        cz += nodes[i].worldZ;
        ++n;
      }
    }
    if (n > 0) {
      cx /= static_cast<double>(n);
      cz /= static_cast<double>(n);
    }
  }
  // A motion imposed for this step only (no momentum carries over).
  vx += state.rootVelX;
  vz += state.rootVelZ;
  turn += state.rootYawRate;
  state.rootVelX = 0.0f;
  state.rootVelZ = 0.0f;
  state.rootYawRate = 0.0f;
  // The external move, kept for a caller's external contact (ArticulatedBodyState::ExternalMove).
  ArticulatedBodyState::ExternalMove& external = state.lastExternalMove;
  external.fresh = true;
  external.ids.resize(nodes.size());
  external.shapeX.resize(nodes.size());
  external.shapeZ.resize(nodes.size());
  for (std::size_t i = 0; i < nodes.size(); ++i) {
    external.ids[i] = nodes[i].id;
    external.shapeX[i] = nodes[i].worldX;
    external.shapeZ[i] = nodes[i].worldZ;
  }
  external.weight = w;
  external.turn = turn;
  if (vx != 0.0 || vz != 0.0 || turn != 0.0) {
    moveRigid(skeleton, nodes, nodeIndex, cx, cz, turn, vx, vz);
    state.rootWorldYaw = normalizeAngle(state.rootWorldYaw + static_cast<float>(turn));
  }
  refreshNodeWorldY(skeleton, nodes, nodeIndex, std::forward<HeightAtXZ>(heightAtXZ));
  syncJointYawDeltasFromWorld(skeleton, nodes, state);
  return true;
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
  state.lastExternalMove.fresh = false;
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
  if (params.cellDrag > 0.0f) {
    return articulated_detail::stepOverdamped(skeleton, state, nodes, nodeIndex, impulses, params,
                                              std::forward<HeightAtXZ>(heightAtXZ));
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
    // A bridge's correction splits by each side's drag (D215 amended), as the step counts it.
    if (params.nodeDragFactors.size() == nodes.size()) {
      boneParams.nodeResistance = params.nodeDragFactors;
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
