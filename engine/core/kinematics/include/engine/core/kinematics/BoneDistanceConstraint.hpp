#pragma once

#include "engine/core/kinematics/KinematicNodeLookup.hpp"
#include "engine/core/kinematics/KinematicSkeleton.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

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

struct BridgeCarry;

struct BoneDistanceConstraintParams {
  int iterationCount = 12;
  // 1 = hard rest-length correction each iteration; lower values soften the chain.
  float stiffness = 1.0f;
  // When set, this node stays fixed while child links relax toward rest length.
  std::uint32_t pinnedNodeId = 0;
  bool hasPinnedNode = false;
  // Each node's inverse-mass share, indexed like the solved nodes span: a bone's correction is
  // shared between its two nodes in proportion, and a node of weight 0 is held fixed (several
  // fixed nodes anchor the solve together; a bone between two fixed nodes is left as it is).
  // Empty = every node 1. The pinned node is 0 whatever this says.
  std::span<const float> nodeWeights;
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
  // Each node's resistance to being moved (its drag, as the body step counts it: D160, D161),
  // indexed like the solved nodes span; empty = 1 at every node. Read only to split a bridge's
  // correction between its two sides (bridges, below).
  std::span<const float> nodeResistance;
  // Bridges (D215 amended, Paul 2026-12-08): a tree edge is a bridge of the bone graph when no
  // loop bone joins its far side (the child's subtree) to the rest of the body. A correction along
  // a bridge moves both sides, each as a rigid piece, as an internal force moves two loosely
  // joined bodies (Newton's third law; overdamped, D159): the near side by
  // R_far / (R_near + R_far) of it and the far side by R_near / (R_near + R_far), R a side's total
  // resistance (nodeResistance), so a light side moves more and a heavy one less. A side holding a
  // node of weight 0 (the pin, a held cell) takes none and the other side all; both: none. No part
  // of a body is then towed through its own free hinges node by node. Only a bridge whose near side
  // holds a loop bone (a part hanging off a loop) is treated so. Set once per solve by
  // solveBonesWithPreparedCollision (prepareBridgeCarry), not by callers; null = a plain sweep.
  const BridgeCarry* bridges = nullptr;
};

// The bridges of one solve (BoneDistanceConstraintParams::bridges). Indexed by joint (the edge to
// the joint's parent): far side begin[j]..begin[j + 1] in farNodes (the far node and every node
// below it), near side nearBegin[j]..nearBegin[j + 1] in nearNodes (every other node of the
// skeleton), as span indices, and each side's share of the correction. A joint whose edge is no
// bridge has empty sides and is projected as any edge.
struct BridgeCarry {
  std::vector<std::uint32_t> begin;
  std::vector<std::size_t> farNodes;
  std::vector<std::uint32_t> nearBegin;
  std::vector<std::size_t> nearNodes;
  std::vector<float> shareNear;
  std::vector<float> shareFar;
};

namespace bone_distance_detail {

// The node's inverse-mass share: 0 if pinned, else its nodeWeights entry (1 when none).
inline float nodeWeight(std::size_t spanIndex, std::uint32_t nodeId,
                        const BoneDistanceConstraintParams& params) {
  if (params.hasPinnedNode && nodeId == params.pinnedNodeId) {
    return 0.0f;
  }
  return spanIndex < params.nodeWeights.size() ? params.nodeWeights[spanIndex] : 1.0f;
}

}  // namespace bone_distance_detail

namespace bone_distance_detail {

// Hold one bone between two nodes at its rest length (the shared projection).
template <typename NodeLike>
void projectBonePair(NodeLike& parentNode, NodeLike& childNode, std::size_t parentIndex,
                     std::size_t childIndex, std::uint32_t parentId, std::uint32_t childId,
                     float restLength, float stiffness, const BoneDistanceConstraintParams& params) {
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

  const float parentWeight = nodeWeight(parentIndex, parentId, params);
  const float childWeight = nodeWeight(childIndex, childId, params);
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
    const float restLength = std::max(joint.restLength, contact);
    const BridgeCarry* bridges = params.bridges;
    if (bridges != nullptr && jointIndex + 1 < bridges->begin.size() &&
        bridges->begin[jointIndex] < bridges->begin[jointIndex + 1]) {
      // A bridge: both sides move, each rigidly, by their shares of the correction (D215).
      const float dx = nodes[childNodeIndex].worldX - nodes[parentNodeIndex].worldX;
      const float dz = nodes[childNodeIndex].worldZ - nodes[parentNodeIndex].worldZ;
      const float dist = std::hypot(dx, dz);
      if (dist <= 1.0e-6f || restLength <= 0.0f) {
        continue;
      }
      const float correction = (dist - restLength) * stiffness;
      const float nearX = dx / dist * correction * bridges->shareNear[jointIndex];
      const float nearZ = dz / dist * correction * bridges->shareNear[jointIndex];
      const float farX = dx / dist * correction * bridges->shareFar[jointIndex];
      const float farZ = dz / dist * correction * bridges->shareFar[jointIndex];
      for (std::size_t c = bridges->nearBegin[jointIndex]; c < bridges->nearBegin[jointIndex + 1];
           ++c) {
        nodes[bridges->nearNodes[c]].worldX += nearX;
        nodes[bridges->nearNodes[c]].worldZ += nearZ;
      }
      for (std::size_t c = bridges->begin[jointIndex]; c < bridges->begin[jointIndex + 1]; ++c) {
        nodes[bridges->farNodes[c]].worldX -= farX;
        nodes[bridges->farNodes[c]].worldZ -= farZ;
      }
      continue;
    }
    projectBonePair(nodes[parentNodeIndex], nodes[childNodeIndex], parentNodeIndex,
                    childNodeIndex, parentJoint.nodeId, joint.nodeId, restLength, stiffness,
                    params);
  }
  for (std::size_t l = 0; l < params.loops.size(); ++l) {
    const LoopBone& loop = params.loops[l];
    const std::size_t a = nodeIndex.indexOf(loop.nodeA);
    const std::size_t b = nodeIndex.indexOf(loop.nodeB);
    if (a == kInvalidNodeSpanIndex || b == kInvalidNodeSpanIndex || a == b) {
      continue;
    }
    const float contact = l < params.loopContactLength.size() ? params.loopContactLength[l] : 0.0f;
    projectBonePair(nodes[a], nodes[b], a, b, loop.nodeA, loop.nodeB,
                    std::max(loop.restLength, contact), stiffness, params);
  }
  return true;
}

}  // namespace bone_distance_detail

// The bridges of the bone graph (the skeleton's tree edges and `params.loops`), their two sides
// and the sides' shares of a correction (D215 amended; BoneDistanceConstraintParams::bridges). A
// tree edge is crossed when a loop bone's tree path runs through it (the loop joins its far side
// to the rest); an uncrossed edge is a bridge when its near side (the rest of the body) holds a
// loop bone: a part hanging off a loop. A body with no loop bone has none (FK holds every tree
// edge at its length; its sweep corrects only what the collision moved, as before). Shares: a
// side holding a node of weight 0 (`params.nodeWeights`, the pin) takes none and the other all
// (both: none); else each side takes the other's share of the total resistance
// (`params.nodeResistance`, 1 a node when empty; two sides of no resistance split by node count).
// A loop bone with a node missing from the span is no bone in the sweep and counts for nothing;
// one whose node is outside the skeleton crosses the whole path from its other node to the root.
// The result depends on the graph, the weights and the resistances alone: a crossing is an OR
// over the loops, every walk and every sum runs in joint order and child order, so it is the same
// for any order of the loop list and from run to run.
template <typename NodeLike>
void prepareBridgeCarry(const KinematicSkeleton& skeleton, const NodeSpanIndex<NodeLike>& nodeIndex,
                        const BoneDistanceConstraintParams& params, BridgeCarry& carry) {
  const std::size_t count = skeleton.jointCount();
  carry.begin.assign(count + 1, 0);
  carry.nearBegin.assign(count + 1, 0);
  carry.farNodes.clear();
  carry.nearNodes.clear();
  carry.shareNear.assign(count, 0.0f);
  carry.shareFar.assign(count, 0.0f);
  if (count < 3 || params.loops.empty()) {
    return;  // no edge with a node below its far node, or no loop to hang off
  }
  const auto parentOf = [&](std::size_t j) -> std::size_t {
    const int p = skeleton.joint(j).parentIndex;
    return p < 0 || static_cast<std::size_t>(p) >= count ? count : static_cast<std::size_t>(p);
  };
  std::vector<char> crossed(count, 0);
  std::vector<std::size_t> mark(count, static_cast<std::size_t>(-1));  // the walk that stamped it
  std::size_t walk = 0;
  std::size_t loopCount = 0;
  std::vector<std::size_t> loopsInside(count, 0);
  // Cross every tree edge on the path between two nodes: stamp a's path to the root; b's walk up
  // stops at the first stamped joint (the meeting joint); the edges walked on both sides below it
  // are crossed. Each walk is bounded by the joint count.
  const auto crossPath = [&](std::uint32_t idA, std::uint32_t idB) -> std::size_t {
    std::size_t ja = skeleton.jointIndex(idA);
    std::size_t jb = skeleton.jointIndex(idB);
    if ((ja >= count && jb >= count) || ja == jb) {
      return ja == jb ? ja : count;
    }
    if (ja >= count) {
      std::swap(ja, jb);  // the node outside the skeleton stands at the root: jb = count
    }
    ++walk;
    std::size_t j = ja;
    for (std::size_t s = 0; j < count && s <= count; ++s, j = parentOf(j)) {
      mark[j] = walk;
    }
    std::size_t meet = count;
    j = jb;
    for (std::size_t s = 0; j < count && s <= count; ++s, j = parentOf(j)) {
      if (mark[j] == walk) {
        meet = j;
        break;
      }
      crossed[j] = 1;
    }
    j = ja;
    for (std::size_t s = 0; j < count && j != meet && s <= count; ++s, j = parentOf(j)) {
      crossed[j] = 1;
    }
    return meet;
  };
  for (const LoopBone& loop : params.loops) {
    const std::size_t a = nodeIndex.indexOf(loop.nodeA);
    const std::size_t b = nodeIndex.indexOf(loop.nodeB);
    if (a == kInvalidNodeSpanIndex || b == kInvalidNodeSpanIndex || a == b) {
      continue;
    }
    ++loopCount;
    // The loop lies inside the subtree of its meeting joint and of every joint above it.
    std::size_t j = crossPath(loop.nodeA, loop.nodeB);
    for (std::size_t s = 0; j < count && s <= count; ++s, j = parentOf(j)) {
      ++loopsInside[j];
    }
  }
  // Each joint's children, in joint order.
  std::vector<std::uint32_t> childBegin(count + 1, 0);
  for (std::size_t k = 0; k < count; ++k) {
    const std::size_t p = parentOf(k);
    if (p < count) {
      ++childBegin[p + 1];
    }
  }
  for (std::size_t k = 0; k < count; ++k) {
    childBegin[k + 1] += childBegin[k];
  }
  std::vector<std::size_t> children(childBegin[count]);
  std::vector<std::uint32_t> fill(childBegin.begin(), childBegin.end() - 1);
  for (std::size_t k = 0; k < count; ++k) {
    const std::size_t p = parentOf(k);
    if (p < count) {
      children[fill[p]++] = k;
    }
  }
  // Each node's resistance and whether it is held (weight 0), by joint.
  std::vector<double> resistance(count, 0.0);
  std::vector<char> held(count, 0);
  std::vector<std::size_t> spanOf(count, kInvalidNodeSpanIndex);
  for (std::size_t k = 0; k < count; ++k) {
    const std::uint32_t id = skeleton.joint(k).nodeId;
    const std::size_t i = nodeIndex.indexOf(id);
    spanOf[k] = i;
    if (i == kInvalidNodeSpanIndex) {
      continue;
    }
    resistance[k] = i < params.nodeResistance.size()
                        ? std::max(0.0, static_cast<double>(params.nodeResistance[i]))
                        : 1.0;
    held[k] = bone_distance_detail::nodeWeight(i, id, params) <= 0.0f ? 1 : 0;
  }
  std::vector<std::size_t> stack;
  std::vector<std::size_t> farSide;
  std::vector<std::size_t> onFar(count, count);  // the bridge that last stamped it
  for (std::size_t j = 0; j < count; ++j) {
    carry.begin[j] = static_cast<std::uint32_t>(carry.farNodes.size());
    carry.nearBegin[j] = static_cast<std::uint32_t>(carry.nearNodes.size());
    if (parentOf(j) >= count || crossed[j] || loopsInside[j] >= loopCount) {
      continue;  // no bridge, or no loop on its near side to hang off
    }
    // The far side, depth first from the far node (joint order among children).
    farSide.assign(1, j);
    stack.assign(children.begin() + childBegin[j], children.begin() + childBegin[j + 1]);
    for (std::size_t s = 0; !stack.empty() && s <= count; ++s) {
      const std::size_t k = stack.back();
      stack.pop_back();
      farSide.push_back(k);
      stack.insert(stack.end(), children.begin() + childBegin[k], children.begin() + childBegin[k + 1]);
    }
    double farResistance = 0.0;
    double nearResistance = 0.0;
    bool farHeld = false;
    bool nearHeld = false;
    std::size_t farCount = 0;
    for (const std::size_t k : farSide) {
      onFar[k] = j;
    }
    for (std::size_t k = 0; k < count; ++k) {  // joint order: sums in a fixed order
      if (spanOf[k] == kInvalidNodeSpanIndex) {
        continue;
      }
      if (onFar[k] == j) {
        farResistance += resistance[k];
        farHeld = farHeld || held[k];
        ++farCount;
      } else {
        nearResistance += resistance[k];
        nearHeld = nearHeld || held[k];
      }
    }
    const std::size_t nearCount = count - farCount;
    float shareNear = 0.0f;
    float shareFar = 0.0f;
    if (farHeld && nearHeld) {
      // Both sides held: the bone is left as it is.
    } else if (nearHeld) {
      shareFar = 1.0f;
    } else if (farHeld) {
      shareNear = 1.0f;
    } else if (nearResistance + farResistance > 0.0) {
      shareNear = static_cast<float>(farResistance / (nearResistance + farResistance));
      shareFar = static_cast<float>(nearResistance / (nearResistance + farResistance));
    } else {
      shareNear = static_cast<float>(farCount) / static_cast<float>(farCount + nearCount);
      shareFar = static_cast<float>(nearCount) / static_cast<float>(farCount + nearCount);
    }
    carry.shareNear[j] = shareNear;
    carry.shareFar[j] = shareFar;
    for (const std::size_t k : farSide) {
      if (spanOf[k] != kInvalidNodeSpanIndex) {
        carry.farNodes.push_back(spanOf[k]);
      }
    }
    for (std::size_t k = 0; k < count; ++k) {
      if (onFar[k] != j && spanOf[k] != kInvalidNodeSpanIndex) {
        carry.nearNodes.push_back(spanOf[k]);
      }
    }
  }
  carry.begin[count] = static_cast<std::uint32_t>(carry.farNodes.size());
  carry.nearBegin[count] = static_cast<std::uint32_t>(carry.nearNodes.size());
}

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
