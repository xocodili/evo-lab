#pragma once

#include "engine/core/kinematics/KinematicNodeLookup.hpp"
#include "engine/core/kinematics/KinematicSkeleton.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <span>

namespace engine::core::kinematics {

// A bone between two nodes that closes a loop over the skeleton tree. The tree holds one path
// between any two nodes; a second path is no joint, so FK cannot hold it. Each loop bone is held
// at its rest length by the same projection as a tree edge, in the same sweep (after the tree's
// edges), and with bone colliders on it is a capsule like a tree edge (BodyCollision.hpp).
struct LoopBone {
  std::uint32_t nodeA = 0;
  std::uint32_t nodeB = 0;
  float restLength = 0.0f;
};

struct BoneDistanceConstraintParams {
  int iterationCount = 12;
  // 1 = hard rest-length correction each iteration; lower values soften the chain.
  float stiffness = 1.0f;
  // When set, this node stays fixed while child links relax toward rest length.
  std::uint32_t pinnedNodeId = 0;
  bool hasPinnedNode = false;
  // Bones closing loops over the tree, held in every sweep after the tree's edges. Empty = a
  // tree only (as before loop bones were held).
  std::span<const LoopBone> loops;
  // The solve is the body's own (internal forces): it changes the body's shape, never its turn.
  // When set, solveBonesWithPreparedCollision removes the net rotation the solve made, about the
  // pinned node (else the nodes' centroid): the best-fit (least-squares) turn from the pose it
  // was given to the pose it reached. Without it a sequential projection with a pinned node turns
  // a body whose bones cannot all hold their lengths at once (an over-held frame with one bone
  // contracted) by the same angle every step, a body spinning on its own strain.
  bool holdTurn = false;
  // Excluded volume between a bone's own two nodes (D109): when the body's collision makes them
  // respond to each other, the solve holds the bone at no less than their contact distance
  // (collision has priority over the bone; the bone's own target is unchanged and the bone ends
  // strained against its nodes). Indexed by joint (the edge to that joint's parent) and by loop
  // bone; empty, or 0 for a bone, = no bound. Set by solveBonesWithPreparedCollision from the
  // prepared colliders, not by callers.
  std::span<const float> jointContactLength;
  std::span<const float> loopContactLength;
};

namespace bone_distance_detail {

inline float nodeWeight(std::uint32_t nodeId, const BoneDistanceConstraintParams& params) {
  if (params.hasPinnedNode && nodeId == params.pinnedNodeId) {
    return 0.0f;
  }
  return 1.0f;
}

}  // namespace bone_distance_detail

namespace bone_distance_detail {

// Hold one bone between two nodes at its rest length (the shared projection).
template <typename NodeLike>
void projectBonePair(NodeLike& parentNode, NodeLike& childNode, std::uint32_t parentId,
                     std::uint32_t childId, float restLength, float stiffness,
                     const BoneDistanceConstraintParams& params) {
  const float dx = childNode.worldX - parentNode.worldX;
  const float dz = childNode.worldZ - parentNode.worldZ;
  const float dist = std::hypot(dx, dz);
  if (dist <= 1.0e-6f || restLength <= 0.0f) {
    return;
  }

  const float error = dist - restLength;
  const float correction = error * stiffness;
  const float nx = dx / dist;
  const float nz = dz / dist;

  const float parentWeight = nodeWeight(parentId, params);
  const float childWeight = nodeWeight(childId, params);
  const float weightSum = parentWeight + childWeight;
  if (weightSum <= 1.0e-6f) {
    return;
  }

  const float parentScale = parentWeight / weightSum;
  const float childScale = childWeight / weightSum;

  parentNode.worldX += nx * correction * parentScale;
  parentNode.worldZ += nz * correction * parentScale;
  childNode.worldX -= nx * correction * childScale;
  childNode.worldZ -= nz * correction * childScale;
}

// One Gauss-Seidel sweep over every tree edge, then every loop bone, each held at its rest length
// or, where the collision bounds it (jointContactLength, loopContactLength), at no less than its
// nodes' contact. False if a joint's node is missing from the span (a loop bone with a missing
// node is skipped).
template <typename NodeLike, std::size_t Extent>
bool projectBoneDistanceSweep(const KinematicSkeleton& skeleton, std::span<NodeLike, Extent> nodes,
                              const NodeSpanIndex<NodeLike>& nodeIndex,
                              const BoneDistanceConstraintParams& params) {
  const float stiffness = std::clamp(params.stiffness, 0.0f, 1.0f);
  for (std::size_t jointIndex = 0; jointIndex < skeleton.jointCount(); ++jointIndex) {
    const KinematicSkeleton::Joint& joint = skeleton.joint(jointIndex);
    if (joint.parentIndex < 0) {
      continue;
    }

    const KinematicSkeleton::Joint& parentJoint =
        skeleton.joint(static_cast<std::size_t>(joint.parentIndex));
    const std::size_t parentNodeIndex = nodeIndex.indexOf(parentJoint.nodeId);
    const std::size_t childNodeIndex = nodeIndex.indexOf(joint.nodeId);
    if (parentNodeIndex == kInvalidNodeSpanIndex || childNodeIndex == kInvalidNodeSpanIndex) {
      return false;
    }
    const float contact =
        jointIndex < params.jointContactLength.size() ? params.jointContactLength[jointIndex] : 0.0f;
    projectBonePair(nodes[parentNodeIndex], nodes[childNodeIndex], parentJoint.nodeId,
                    joint.nodeId, std::max(joint.restLength, contact), stiffness, params);
  }
  for (std::size_t l = 0; l < params.loops.size(); ++l) {
    const LoopBone& loop = params.loops[l];
    const std::size_t a = nodeIndex.indexOf(loop.nodeA);
    const std::size_t b = nodeIndex.indexOf(loop.nodeB);
    if (a == kInvalidNodeSpanIndex || b == kInvalidNodeSpanIndex || a == b) {
      continue;
    }
    const float contact = l < params.loopContactLength.size() ? params.loopContactLength[l] : 0.0f;
    projectBonePair(nodes[a], nodes[b], loop.nodeA, loop.nodeB, std::max(loop.restLength, contact),
                    stiffness, params);
  }
  return true;
}

}  // namespace bone_distance_detail

// Position-based rest-length constraints along skeleton tree edges.
// Run after moving a node (e.g. tail stroke) so downstream nodes follow through the chain.
template <typename NodeLike, std::size_t Extent>
bool solveBoneDistanceConstraints(const KinematicSkeleton& skeleton,
                                  std::span<NodeLike, Extent> nodes,
                                  const BoneDistanceConstraintParams& params = {}) {
  if (!skeleton.valid()) {
    return false;
  }

  const NodeSpanIndex<NodeLike> nodeIndex(nodes);
  const int iterations = std::max(1, params.iterationCount);

  for (int iteration = 0; iteration < iterations; ++iteration) {
    if (!bone_distance_detail::projectBoneDistanceSweep(skeleton, nodes, nodeIndex, params)) {
      return false;
    }
  }

  return true;
}

template <typename NodeLike, std::size_t Extent>
float maxBoneLengthError(const KinematicSkeleton& skeleton, std::span<NodeLike, Extent> nodes) {
  if (!skeleton.valid()) {
    return 0.0f;
  }

  const NodeSpanIndex<NodeLike> nodeIndex(nodes);
  float maxError = 0.0f;
  for (std::size_t jointIndex = 0; jointIndex < skeleton.jointCount(); ++jointIndex) {
    const KinematicSkeleton::Joint& joint = skeleton.joint(jointIndex);
    if (joint.parentIndex < 0) {
      continue;
    }

    const KinematicSkeleton::Joint& parentJoint =
        skeleton.joint(static_cast<std::size_t>(joint.parentIndex));
    const std::size_t parentNodeIndex = nodeIndex.indexOf(parentJoint.nodeId);
    const std::size_t childNodeIndex = nodeIndex.indexOf(joint.nodeId);
    if (parentNodeIndex == kInvalidNodeSpanIndex || childNodeIndex == kInvalidNodeSpanIndex) {
      continue;
    }

    const NodeLike& parentNode = nodes[parentNodeIndex];
    const NodeLike& childNode = nodes[childNodeIndex];
    const float dist =
        std::hypot(childNode.worldX - parentNode.worldX, childNode.worldZ - parentNode.worldZ);
    maxError = std::max(maxError, std::abs(dist - joint.restLength));
  }
  return maxError;
}

}  // namespace engine::core::kinematics
