#pragma once

// A body's own excluded volume, solved with its bones (replaces StericExclusion.hpp,
// 2026-11-26). Detection is engine::core::collision; this header only maps a skeleton's nodes
// onto circle colliders and interleaves the projections with the bone-length sweeps.
//
// Every skeleton node is a circle of radius cellRadius. Which pairs respond is the caller's
// pair filter (null = every pair of the body's nodes, adjacent and not). Two projections run in
// each constraint iteration, after the bone sweep:
//   1. contacts found over the step's motion (continuous detection, start pose -> pose before
//      the solve): a half-space projection along the contact normal, so a node that swept
//      across another within the step is put back on the side it met from;
//   2. point exclusion over every responding pair (no two nodes closer than the sum of radii),
//      which also catches contacts the bone sweep itself makes.
// Bones (optional, boneRadius > 0): every tree edge is also a capsule of radius boneRadius
// between its two nodes, and each caller stick (a capsule fixed rigidly at one node, e.g. a bone
// whose far end is no node) is one too. A pair with a capsule is solved the same two ways, on
// the shapes' material points (a capsule's correction shared by its ends by contact position;
// a stick's carried whole by its node). Pairs of circles are solved exactly as before.

#include "engine/core/collision/Contacts.hpp"
#include "engine/core/collision/Resolve.hpp"
#include "engine/core/kinematics/BodyCollisionScratch.hpp"
#include "engine/core/kinematics/BoneDistanceConstraint.hpp"
#include "engine/core/kinematics/KinematicNodeLookup.hpp"
#include "engine/core/kinematics/KinematicSkeleton.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <span>

namespace engine::core::kinematics {

struct BodyCollisionParams {
  // Collider radius of every node (caller geometry, e.g. half a cell diameter). 0 = off.
  float cellRadius = 0.0f;
  std::uint32_t pinnedNodeId = 0;
  bool hasPinnedNode = false;
  // Continuous: contacts over the motion from the captured start pose. Discrete: the pose only
  // (point exclusion alone), and the start pose is ignored.
  engine::core::collision::Detection detection = engine::core::collision::Detection::Continuous;
  // Caller policy: which node pairs respond. Null = every pair.
  const engine::core::collision::PairFilter* pairFilter = nullptr;
  // Body frame: when the start pose recorded a frame (setBodyStartFrame), the start pose is
  // carried rigidly into the current frame (that node's current position, frameYaw) before the
  // sweep, so the test sees only the body's change of shape. A whole body turning or
  // translating cannot put it through itself, and its chord (straight-line) path would; with
  // the frame removed, only joint motion is swept. Yaw convention: direction (sin, cos) in XZ.
  bool bodyFrame = false;
  float frameYaw = 0.0f;
  // Caller data written onto the colliders (for the filter).
  std::uint32_t body = 0;
  std::uint8_t layer = 0;
  // Bones: tree-edge capsules of this radius (keys = parent and child node ids) and the sticks,
  // with this layer. 0 = no bone colliders.
  float boneRadius = 0.0f;
  std::uint8_t boneLayer = 1;
  std::span<const BodyStick> sticks;
};

// Record where the body's nodes are at the start of the step (before anything moves them).
template <typename NodeLike, std::size_t Extent>
void captureBodyStartPose(std::span<NodeLike, Extent> nodes, BodyCollisionScratch& scratch) {
  scratch.startId.resize(nodes.size());
  scratch.startX.resize(nodes.size());
  scratch.startZ.resize(nodes.size());
  for (std::size_t i = 0; i < nodes.size(); ++i) {
    scratch.startId[i] = nodes[i].id;
    scratch.startX[i] = nodes[i].worldX;
    scratch.startZ[i] = nodes[i].worldZ;
  }
  scratch.hasStart = true;
}

// Record the body frame at the start of the step: a node of the body and the body's yaw.
template <typename NodeLike, std::size_t Extent>
void setBodyStartFrame(std::span<NodeLike, Extent> nodes, const NodeSpanIndex<NodeLike>& nodeIndex,
                       std::uint32_t frameNodeId, float frameYaw, BodyCollisionScratch& scratch) {
  const std::size_t index = nodeIndex.indexOf(frameNodeId);
  scratch.hasStartFrame = index != kInvalidNodeSpanIndex;
  if (!scratch.hasStartFrame) {
    return;
  }
  scratch.startFrameNodeId = frameNodeId;
  scratch.startFrameX = nodes[index].worldX;
  scratch.startFrameZ = nodes[index].worldZ;
  scratch.startFrameYaw = frameYaw;
}

// Build the colliders (start pose -> current pose), the responding pairs and, for continuous
// detection, the contacts over the motion. A node with no recorded start (or a changed span)
// is taken as not having moved. Returns the contact count.
template <typename NodeLike, std::size_t Extent>
std::size_t prepareBodyCollision(const KinematicSkeleton& skeleton,
                                 std::span<NodeLike, Extent> nodes,
                                 const NodeSpanIndex<NodeLike>& nodeIndex,
                                 const BodyCollisionParams& params,
                                 BodyCollisionScratch& scratch) {
  namespace col = engine::core::collision;
  scratch.colliders.clear();
  scratch.colliderNode.clear();
  scratch.colliderWeight.clear();
  scratch.colliderNode2.clear();
  scratch.colliderWeight2.clear();
  scratch.colliderOffset.clear();
  scratch.circleCount = 0;
  scratch.pairs.clear();
  scratch.contacts.clear();
  if (!skeleton.valid() || params.cellRadius <= 0.0f) {
    return 0;
  }
  const bool continuous = params.detection == col::Detection::Continuous;
  // Rigid map of the start pose into the current body frame (identity without a frame).
  float cosD = 1.0f;
  float sinD = 0.0f;
  float fromX = 0.0f;
  float fromZ = 0.0f;
  float toX = 0.0f;
  float toZ = 0.0f;
  if (continuous && params.bodyFrame && scratch.hasStartFrame) {
    const std::size_t frameIndex = nodeIndex.indexOf(scratch.startFrameNodeId);
    if (frameIndex != kInvalidNodeSpanIndex) {
      const float delta = params.frameYaw - scratch.startFrameYaw;
      cosD = std::cos(delta);
      sinD = std::sin(delta);
      fromX = scratch.startFrameX;
      fromZ = scratch.startFrameZ;
      toX = nodes[frameIndex].worldX;
      toZ = nodes[frameIndex].worldZ;
    }
  }
  for (std::size_t j = 0; j < skeleton.jointCount(); ++j) {
    const std::uint32_t id = skeleton.joint(j).nodeId;
    const std::size_t index = nodeIndex.indexOf(id);
    if (index == kInvalidNodeSpanIndex) {
      continue;
    }
    const col::Vec2 end{nodes[index].worldX, nodes[index].worldZ};
    col::Vec2 start = end;
    if (continuous && scratch.hasStart && index < scratch.startId.size() &&
        scratch.startId[index] == id) {
      const float lx = scratch.startX[index] - fromX;
      const float lz = scratch.startZ[index] - fromZ;
      // Turning a vector by delta in the (sin, cos) yaw convention.
      start = {toX + lx * cosD + lz * sinD, toZ + lz * cosD - lx * sinD};
    }
    scratch.colliders.push_back(
        col::Collider::circle(start, end, params.cellRadius, params.body, id, params.layer));
    scratch.colliderNode.push_back(index);
    scratch.colliderWeight.push_back(params.hasPinnedNode && id == params.pinnedNodeId ? 0.0f
                                                                                       : 1.0f);
    scratch.colliderNode2.push_back(kNoSecondNode);
    scratch.colliderWeight2.push_back(0.0f);
    scratch.colliderOffset.push_back({});
  }
  scratch.circleCount = scratch.colliders.size();
  if (params.boneRadius > 0.0f) {
    // The circle of each node gives its start and end (same mapping as above).
    auto findCircle = [&](std::size_t nodeSpanIndex) -> std::size_t {
      for (std::size_t c = 0; c < scratch.circleCount; ++c) {
        if (scratch.colliderNode[c] == nodeSpanIndex) {
          return c;
        }
      }
      return scratch.circleCount;
    };
    for (std::size_t j = 0; j < skeleton.jointCount(); ++j) {
      const KinematicSkeleton::Joint& joint = skeleton.joint(j);
      if (joint.parentIndex < 0) {
        continue;
      }
      const std::uint32_t parentId =
          skeleton.joint(static_cast<std::size_t>(joint.parentIndex)).nodeId;
      const std::size_t ip = nodeIndex.indexOf(parentId);
      const std::size_t ic = nodeIndex.indexOf(joint.nodeId);
      if (ip == kInvalidNodeSpanIndex || ic == kInvalidNodeSpanIndex) {
        continue;
      }
      const std::size_t cp = findCircle(ip);
      const std::size_t cc = findCircle(ic);
      if (cp >= scratch.circleCount || cc >= scratch.circleCount) {
        continue;
      }
      const col::Collider& a = scratch.colliders[cp];
      const col::Collider& b = scratch.colliders[cc];
      scratch.colliders.push_back(col::Collider::capsule(a.start0, b.start0, a.p0, b.p0,
                                                         params.boneRadius, params.body, parentId,
                                                         joint.nodeId, params.boneLayer));
      scratch.colliderNode.push_back(ip);
      scratch.colliderWeight.push_back(scratch.colliderWeight[cp]);
      scratch.colliderNode2.push_back(ic);
      scratch.colliderWeight2.push_back(scratch.colliderWeight[cc]);
      scratch.colliderOffset.push_back({});
    }
    for (const BodyStick& stick : params.sticks) {
      const std::size_t in = nodeIndex.indexOf(stick.nodeId);
      if (in == kInvalidNodeSpanIndex) {
        continue;
      }
      const std::size_t cn = findCircle(in);
      if (cn >= scratch.circleCount) {
        continue;
      }
      const col::Collider& a = scratch.colliders[cn];
      const col::Vec2 offset{stick.offsetX, stick.offsetZ};
      scratch.colliders.push_back(col::Collider::capsule(a.start0, a.start0 + offset, a.p0,
                                                         a.p0 + offset, params.boneRadius,
                                                         params.body, stick.keyA, stick.keyB,
                                                         params.boneLayer));
      scratch.colliderNode.push_back(in);
      scratch.colliderWeight.push_back(scratch.colliderWeight[cn]);
      scratch.colliderNode2.push_back(kNoSecondNode);
      scratch.colliderWeight2.push_back(0.0f);
      scratch.colliderOffset.push_back(offset);
    }
  }
  const col::PairFilterRef responds{params.pairFilter};
  const std::uint32_t count = static_cast<std::uint32_t>(scratch.colliders.size());
  for (std::uint32_t i = 0; i < count; ++i) {
    for (std::uint32_t k = i + 1; k < count; ++k) {
      if (!responds(scratch.colliders[i], scratch.colliders[k])) {
        continue;
      }
      scratch.pairs.emplace_back(i, k);
      if (!continuous) {
        continue;
      }
      col::Contact contact;
      if (col::intersectSwept(scratch.colliders[i], scratch.colliders[k], contact)) {
        contact.a = i;
        contact.b = k;
        scratch.contacts.push_back(contact);
      }
    }
  }
  return scratch.contacts.size();
}

namespace body_collision_detail {

// The contact side of collider c at segment parameter `param` (circle: its node).
template <typename NodeLike, std::size_t Extent>
engine::core::collision::ContactSide<NodeLike> sideOf(std::span<NodeLike, Extent> nodes,
                                                      const BodyCollisionScratch& scratch,
                                                      std::size_t c, float param) {
  namespace col = engine::core::collision;
  NodeLike& first = nodes[scratch.colliderNode[c]];
  if (scratch.colliderNode2[c] != kNoSecondNode) {
    return col::ContactSide<NodeLike>::capsule(first, nodes[scratch.colliderNode2[c]], param,
                                               scratch.colliderWeight[c],
                                               scratch.colliderWeight2[c]);
  }
  if (scratch.colliders[c].kind == col::ShapeKind::Capsule) {
    return col::ContactSide<NodeLike>::stick(first, scratch.colliderOffset[c], param,
                                             scratch.colliderWeight[c]);
  }
  return col::ContactSide<NodeLike>::circle(first, scratch.colliderWeight[c]);
}

// Collider c's core where its nodes are now.
template <typename NodeLike, std::size_t Extent>
void coreNow(std::span<NodeLike, Extent> nodes, const BodyCollisionScratch& scratch,
             std::size_t c, engine::core::collision::Vec2& p0,
             engine::core::collision::Vec2& p1) {
  const NodeLike& first = nodes[scratch.colliderNode[c]];
  p0 = {first.worldX, first.worldZ};
  if (scratch.colliderNode2[c] != kNoSecondNode) {
    const NodeLike& second = nodes[scratch.colliderNode2[c]];
    p1 = {second.worldX, second.worldZ};
  } else {
    p1 = p0 + scratch.colliderOffset[c];
  }
}

}  // namespace body_collision_detail

// One sweep of both projections over the prepared colliders. Returns pairs corrected.
template <typename NodeLike, std::size_t Extent>
int projectPreparedBodyCollision(std::span<NodeLike, Extent> nodes,
                                 const BodyCollisionScratch& scratch) {
  namespace col = engine::core::collision;
  namespace detail = body_collision_detail;
  const std::size_t circles = scratch.circleCount;
  int corrected = 0;
  for (const col::Contact& contact : scratch.contacts) {
    const col::Collider& a = scratch.colliders[contact.a];
    const col::Collider& b = scratch.colliders[contact.b];
    if (contact.a < circles && contact.b < circles) {
      if (col::projectAlongNormal(nodes[scratch.colliderNode[contact.a]],
                                  nodes[scratch.colliderNode[contact.b]],
                                  scratch.colliderWeight[contact.a],
                                  scratch.colliderWeight[contact.b], contact.normal,
                                  a.radius + b.radius)) {
        ++corrected;
      }
      continue;
    }
    col::ContactSide<NodeLike> sa = detail::sideOf(nodes, scratch, contact.a, contact.paramA);
    col::ContactSide<NodeLike> sb = detail::sideOf(nodes, scratch, contact.b, contact.paramB);
    if (col::projectContactSides(sa, sb, contact.normal, a.radius + b.radius)) {
      ++corrected;
    }
  }
  for (const auto& [i, k] : scratch.pairs) {
    if (i < circles && k < circles) {
      if (col::projectMinDistance(nodes[scratch.colliderNode[i]], nodes[scratch.colliderNode[k]],
                                  scratch.colliderWeight[i], scratch.colliderWeight[k],
                                  scratch.colliders[i].radius + scratch.colliders[k].radius)) {
        ++corrected;
      }
      continue;
    }
    col::Vec2 a0;
    col::Vec2 a1;
    col::Vec2 b0;
    col::Vec2 b1;
    detail::coreNow(nodes, scratch, i, a0, a1);
    detail::coreNow(nodes, scratch, k, b0, b1);
    const float minDistance = scratch.colliders[i].radius + scratch.colliders[k].radius;
    const col::CoreSeparation sep = col::coreSeparation(scratch.colliders[i].kind, a0, a1,
                                                        scratch.colliders[k].kind, b0, b1);
    if (sep.distance >= minDistance) {
      continue;
    }
    col::ContactSide<NodeLike> sa = detail::sideOf(nodes, scratch, i, sep.paramA);
    col::ContactSide<NodeLike> sb = detail::sideOf(nodes, scratch, k, sep.paramB);
    if (col::projectContactSides(sa, sb, sep.normal, minDistance)) {
      ++corrected;
    }
  }
  return corrected;
}

// Rest lengths and excluded volume as one position-level solve over prepared colliders: each
// iteration sweeps the bones, then the contacts and pairs, so neither undoes the other and the
// exclusion has the last word. boneParams supplies the iteration count (and the pin, which the
// collision params should share).
template <typename NodeLike, std::size_t Extent>
bool solveBonesWithPreparedCollision(const KinematicSkeleton& skeleton,
                                     std::span<NodeLike, Extent> nodes,
                                     const NodeSpanIndex<NodeLike>& nodeIndex,
                                     const BoneDistanceConstraintParams& boneParams,
                                     const BodyCollisionScratch& scratch, bool solveBones) {
  if (!skeleton.valid()) {
    return false;
  }
  const bool solveCollision = !scratch.pairs.empty() || !scratch.contacts.empty();
  const int iterations = std::max(1, boneParams.iterationCount);
  for (int iteration = 0; iteration < iterations; ++iteration) {
    if (solveBones &&
        !bone_distance_detail::projectBoneDistanceSweep(skeleton, nodes, nodeIndex, boneParams)) {
      return false;
    }
    const int corrected = solveCollision ? projectPreparedBodyCollision(nodes, scratch) : 0;
    if (!solveBones && corrected == 0) {
      break;
    }
  }
  // A jammed body (several cells bound to one spot) can leave the joint solve at a compromise
  // that violates both: the exclusion is hard, so finish with exclusion-only sweeps (a bone may
  // then end the step stretched; the next FK restores its length).
  if (solveCollision && solveBones) {
    for (int iteration = 0; iteration < iterations; ++iteration) {
      if (projectPreparedBodyCollision(nodes, scratch) == 0) {
        break;
      }
    }
  }
  return true;
}

// prepareBodyCollision + solveBonesWithPreparedCollision.
template <typename NodeLike, std::size_t Extent>
bool solveBonesWithCollision(const KinematicSkeleton& skeleton, std::span<NodeLike, Extent> nodes,
                             const NodeSpanIndex<NodeLike>& nodeIndex,
                             const BoneDistanceConstraintParams& boneParams,
                             const BodyCollisionParams& collisionParams,
                             BodyCollisionScratch& scratch, bool solveBones) {
  prepareBodyCollision(skeleton, nodes, nodeIndex, collisionParams, scratch);
  return solveBonesWithPreparedCollision(skeleton, nodes, nodeIndex, boneParams, scratch,
                                         solveBones);
}

}  // namespace engine::core::kinematics
