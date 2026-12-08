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
// Bones (optional, boneRadius > 0): every tree edge and every loop bone (LoopBone,
// BoneDistanceConstraint.hpp) is also a capsule of radius boneRadius between its two nodes, and
// each caller stick (a capsule fixed rigidly at one node, e.g. a bone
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
#include <vector>

namespace engine::core::kinematics {

struct BodyCollisionParams {
  // Collider radius of every node (caller geometry, e.g. half a cell diameter). 0 = off.
  float cellRadius = 0.0f;
  std::uint32_t pinnedNodeId = 0;
  bool hasPinnedNode = false;
  // Each node's inverse-mass share, indexed like the nodes span (as
  // BoneDistanceConstraintParams::nodeWeights; pass the same span to both): its colliders take
  // it, so a node of weight 0 is held fixed by the exclusion too. Empty = every node 1; the
  // pinned node is 0 whatever this says.
  std::span<const float> nodeWeights;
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
  // Bones: tree-edge capsules of this radius (keys = parent and child node ids), the loop bones'
  // capsules (keys = their two node ids) and the sticks, with this layer. 0 = no bone colliders.
  float boneRadius = 0.0f;
  std::uint8_t boneLayer = 1;
  std::span<const LoopBone> loopBones;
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
                                     : index < params.nodeWeights.size() ? params.nodeWeights[index]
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
    for (const LoopBone& loop : params.loopBones) {
      const std::size_t ia = nodeIndex.indexOf(loop.nodeA);
      const std::size_t ib = nodeIndex.indexOf(loop.nodeB);
      if (ia == kInvalidNodeSpanIndex || ib == kInvalidNodeSpanIndex || ia == ib) {
        continue;
      }
      const std::size_t ca = findCircle(ia);
      const std::size_t cb = findCircle(ib);
      if (ca >= scratch.circleCount || cb >= scratch.circleCount) {
        continue;
      }
      const col::Collider& a = scratch.colliders[ca];
      const col::Collider& b = scratch.colliders[cb];
      scratch.colliders.push_back(col::Collider::capsule(a.start0, b.start0, a.p0, b.p0,
                                                         params.boneRadius, params.body,
                                                         loop.nodeA, loop.nodeB, params.boneLayer));
      scratch.colliderNode.push_back(ia);
      scratch.colliderWeight.push_back(scratch.colliderWeight[ca]);
      scratch.colliderNode2.push_back(ib);
      scratch.colliderWeight2.push_back(scratch.colliderWeight[cb]);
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

// Put every tree edge back at its length along the direction it points now, from the root
// outward (joints are in tree order: a parent comes before its children): its rest length, or
// where the collision bounds it (contactLength, indexed by joint; empty = none) no less than its
// two nodes' contact. The root stays; each child is set that length from its parent's new
// position along the parent -> child direction measured before the pass, so every bone's
// direction is kept and every subtree moves with its edge. This is the pose the next FK builds
// from the joint state the body step measures (the same directions at those lengths: the caller's
// FK floors each edge at its own nodes' contact too, D216, 2026-12-08; before that FK built a
// contracted edge inside contact and the next solve pushed it back out every tick), so a body
// whose pose ends here does not snap next tick. A node held fixed (weight 0 in nodeWeights,
// indexed like `nodes`; empty = none) stays where it is: its own edge is left at whatever length
// its parent's place gives it, and its subtree is laid from it.
template <typename NodeLike, std::size_t Extent>
void restoreRestLengthsAlongTree(const KinematicSkeleton& skeleton,
                                 std::span<NodeLike, Extent> nodes,
                                 const NodeSpanIndex<NodeLike>& nodeIndex,
                                 std::span<const float> contactLength = {},
                                 std::span<const float> nodeWeights = {}) {
  const std::size_t count = skeleton.jointCount();
  std::vector<float> dirX(count, 0.0f);
  std::vector<float> dirZ(count, 0.0f);
  std::vector<std::size_t> span(count, kInvalidNodeSpanIndex);
  for (std::size_t j = 0; j < count; ++j) {
    span[j] = nodeIndex.indexOf(skeleton.joint(j).nodeId);
  }
  for (std::size_t j = 0; j < count; ++j) {
    const KinematicSkeleton::Joint& joint = skeleton.joint(j);
    if (joint.parentIndex < 0) {
      continue;
    }
    const std::size_t ip = span[static_cast<std::size_t>(joint.parentIndex)];
    const std::size_t ic = span[j];
    if (ip == kInvalidNodeSpanIndex || ic == kInvalidNodeSpanIndex) {
      continue;
    }
    const float dx = nodes[ic].worldX - nodes[ip].worldX;
    const float dz = nodes[ic].worldZ - nodes[ip].worldZ;
    const float length = std::hypot(dx, dz);
    if (length > 1.0e-6f) {
      dirX[j] = dx / length;
      dirZ[j] = dz / length;
    }
  }
  for (std::size_t j = 0; j < count; ++j) {
    const KinematicSkeleton::Joint& joint = skeleton.joint(j);
    if (joint.parentIndex < 0 || joint.restLength <= 0.0f) {
      continue;
    }
    const std::size_t ip = span[static_cast<std::size_t>(joint.parentIndex)];
    const std::size_t ic = span[j];
    if (ip == kInvalidNodeSpanIndex || ic == kInvalidNodeSpanIndex ||
        (dirX[j] == 0.0f && dirZ[j] == 0.0f) ||
        (ic < nodeWeights.size() && nodeWeights[ic] <= 0.0f)) {
      continue;
    }
    const float length =
        std::max(joint.restLength, j < contactLength.size() ? contactLength[j] : 0.0f);
    nodes[ic].worldX = nodes[ip].worldX + dirX[j] * length;
    nodes[ic].worldZ = nodes[ip].worldZ + dirZ[j] * length;
  }
}

// Turn the skeleton's nodes back by the best-fit rotation from (fromX, fromZ) (each node's
// position before a solve, indexed like `nodes`) to where they are now, about the pinned node
// (or, without one, the centroid). The nodes keep their shape; their net turn is the given
// pose's. Sums run in joint order (a stable order when the skeleton is built from stable ids).
template <typename NodeLike, std::size_t Extent>
void removeNetTurn(const KinematicSkeleton& skeleton, std::span<NodeLike, Extent> nodes,
                   const NodeSpanIndex<NodeLike>& nodeIndex, const std::vector<float>& fromX,
                   const std::vector<float>& fromZ, bool hasPinnedNode, std::uint32_t pinnedNodeId) {
  const std::size_t pinned =
      hasPinnedNode ? nodeIndex.indexOf(pinnedNodeId) : kInvalidNodeSpanIndex;
  double nowCx = 0.0;
  double nowCz = 0.0;
  double fromCx = 0.0;
  double fromCz = 0.0;
  std::size_t count = 0;
  for (std::size_t j = 0; j < skeleton.jointCount(); ++j) {
    const std::size_t i = nodeIndex.indexOf(skeleton.joint(j).nodeId);
    if (i == kInvalidNodeSpanIndex) {
      continue;
    }
    nowCx += nodes[i].worldX;
    nowCz += nodes[i].worldZ;
    fromCx += fromX[i];
    fromCz += fromZ[i];
    ++count;
  }
  if (count < 2) {
    return;
  }
  if (pinned != kInvalidNodeSpanIndex) {
    nowCx = nodes[pinned].worldX;
    nowCz = nodes[pinned].worldZ;
    fromCx = fromX[pinned];
    fromCz = fromZ[pinned];
  } else {
    nowCx /= static_cast<double>(count);
    nowCz /= static_cast<double>(count);
    fromCx /= static_cast<double>(count);
    fromCz /= static_cast<double>(count);
  }
  // The turn that best carries the reached pose onto the given one (2D Kabsch).
  double cross = 0.0;
  double dot = 0.0;
  for (std::size_t j = 0; j < skeleton.jointCount(); ++j) {
    const std::size_t i = nodeIndex.indexOf(skeleton.joint(j).nodeId);
    if (i == kInvalidNodeSpanIndex) {
      continue;
    }
    const double qx = nodes[i].worldX - nowCx;
    const double qz = nodes[i].worldZ - nowCz;
    const double px = fromX[i] - fromCx;
    const double pz = fromZ[i] - fromCz;
    cross += qz * px - qx * pz;
    dot += qx * px + qz * pz;
  }
  if (cross == 0.0) {
    return;
  }
  const double turn = std::atan2(cross, dot);
  const double c = std::cos(turn);
  const double s = std::sin(turn);
  for (std::size_t j = 0; j < skeleton.jointCount(); ++j) {
    const std::size_t i = nodeIndex.indexOf(skeleton.joint(j).nodeId);
    if (i == kInvalidNodeSpanIndex || i == pinned) {
      continue;
    }
    const double qx = nodes[i].worldX - nowCx;
    const double qz = nodes[i].worldZ - nowCz;
    nodes[i].worldX = static_cast<float>(nowCx + qx * c + qz * s);
    nodes[i].worldZ = static_cast<float>(nowCz + qz * c - qx * s);
  }
}

// Rest lengths and excluded volume as one position-level solve over prepared colliders: each
// iteration sweeps the bones, then the contacts and pairs, so neither undoes the other.
// boneParams supplies the iteration count (and the pin and the node weights, which the collision
// params should share: a node of weight 0 is held fixed by the bones, the exclusion and the tree
// restore alike). holdTurn turns every node but the pinned one; it is for a solve anchored by its
// pin, not by several fixed nodes.
//
// Excluded volume wins over a bone on the bone's own two nodes (D109, 2026-11-29): when they
// respond to each other (a circle pair of the prepared colliders), every bone sweep holds that
// bone at no less than their contact distance (the sum of the two circles' radii, the collision
// geometry, not a new number), and so does the tree restore below. A bone asked shorter (a
// contracting bone, D77) is stopped by its own nodes' excluded volume and ends strained against
// them; its target is not changed. Its pull is met by the contact on the same line, so it strains
// the rest of the frame no more than a bone asking for contact would.
//
// A jammed body (several cells bound to one spot) can leave the joint solve at a compromise that
// violates both. Until 2026-11-27 it then ran exclusion-only sweeps, so a bone could end the step
// stretched by any amount (the review measured 5.28 against a rest length of 1.27); the next FK
// put it back at rest length and the body snapped (3.9). Now the solve stays joint: when the last
// iteration's exclusion still moved something, it runs up to the same number of further
// bone + exclusion iterations (until the exclusion rests), and then every tree edge is put back at
// its length along its direction (restoreRestLengthsAlongTree; never shorter than its own nodes'
// contact), which is the pose the next FK builds (the caller's FK applies the same contact floor,
// D216). Whatever overlap of other pairs a jam cannot
// resolve stays visible as overlap. (Ending on the exclusion instead, with no restore, was built
// and measured on 2026-11-29: an over-held kite's end pose then differs from the pose the next FK
// builds, and the body cycles between shapes every 4-5 ticks, turning on that cycle; see the
// 2026-11-29 notes.) A body whose exclusion never has the last word (e.g. a free gen-0 torpedo,
// whose exclusion never fires) is solved exactly as before.
//
// A bridge carries its far side (D215, 2026-12-08): a tree edge that no loop bone joins across
// (prepareBridgeCarry) moves every node below its far node with the far node's correction, as FK
// does. Until then the sweep moved only each bone's two end nodes, so a part hanging off a loop by
// an untriangulated chain (a gestating bud on its cord, placenta and feed) was towed back through
// the chain every tick the loop's bones contracted, and the tow ratcheted the part's free hinges
// one way (~1.9 deg a tick, held at ~27 deg only by the D156 hold). The carry is a translation of
// a part no other bone touches: it changes no bone inside the part and none outside it but the
// bridge, so the part's shape no longer depends on where in the sweep its bridge is projected.
// Only a part hanging off a loop is carried: a body with no loop bone (a plain chain) has every
// tree edge at its length after FK and nothing to tow (carrying there was built and measured on
// 2026-12-08: a pinned chain pressed against its own root slid round it, steric 7). A body with
// no bridge above a node (a fully wired kite) is solved bit for bit as before.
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
  // Each bone's own-pair contact bound: the responding circle pair of its two nodes, if any.
  std::vector<float> jointContact;
  std::vector<float> loopContact;
  BoneDistanceConstraintParams params = boneParams;
  if (solveCollision && solveBones) {
    const auto pairContact = [&](std::size_t spanA, std::size_t spanB) -> float {
      for (const auto& [i, k] : scratch.pairs) {
        if (i >= scratch.circleCount || k >= scratch.circleCount) {
          continue;
        }
        const std::size_t ni = scratch.colliderNode[i];
        const std::size_t nk = scratch.colliderNode[k];
        if ((ni == spanA && nk == spanB) || (ni == spanB && nk == spanA)) {
          return scratch.colliders[i].radius + scratch.colliders[k].radius;
        }
      }
      return 0.0f;
    };
    jointContact.assign(skeleton.jointCount(), 0.0f);
    for (std::size_t j = 0; j < skeleton.jointCount(); ++j) {
      const KinematicSkeleton::Joint& joint = skeleton.joint(j);
      if (joint.parentIndex < 0) {
        continue;
      }
      const std::size_t ip =
          nodeIndex.indexOf(skeleton.joint(static_cast<std::size_t>(joint.parentIndex)).nodeId);
      const std::size_t ic = nodeIndex.indexOf(joint.nodeId);
      if (ip != kInvalidNodeSpanIndex && ic != kInvalidNodeSpanIndex) {
        jointContact[j] = pairContact(ip, ic);
      }
    }
    loopContact.assign(boneParams.loops.size(), 0.0f);
    for (std::size_t l = 0; l < boneParams.loops.size(); ++l) {
      const std::size_t ia = nodeIndex.indexOf(boneParams.loops[l].nodeA);
      const std::size_t ib = nodeIndex.indexOf(boneParams.loops[l].nodeB);
      if (ia != kInvalidNodeSpanIndex && ib != kInvalidNodeSpanIndex && ia != ib) {
        loopContact[l] = pairContact(ia, ib);
      }
    }
    params.jointContactLength = jointContact;
    params.loopContactLength = loopContact;
  }
  // The bridges of the bone graph, once per solve (D215): a part hanging off the body by a bridge
  // is carried by the body's corrections, as FK carries it, never towed node by node.
  BridgeCarry carry;
  if (solveBones) {
    prepareBridgeCarry(skeleton, nodeIndex, params, carry);
    params.bridges = &carry;
  }
  int corrected = 0;
  std::vector<float> givenX;
  std::vector<float> givenZ;
  if (boneParams.holdTurn) {
    givenX.resize(nodes.size());
    givenZ.resize(nodes.size());
    for (std::size_t i = 0; i < nodes.size(); ++i) {
      givenX[i] = nodes[i].worldX;
      givenZ[i] = nodes[i].worldZ;
    }
  }
  for (int iteration = 0; iteration < iterations; ++iteration) {
    if (solveBones &&
        !bone_distance_detail::projectBoneDistanceSweep(skeleton, nodes, nodeIndex, params)) {
      return false;
    }
    corrected = solveCollision ? projectPreparedBodyCollision(nodes, scratch) : 0;
    if (!solveBones && corrected == 0) {
      break;
    }
  }
  if (solveCollision && solveBones && corrected > 0) {
    for (int iteration = 0; iteration < iterations && corrected > 0; ++iteration) {
      if (!bone_distance_detail::projectBoneDistanceSweep(skeleton, nodes, nodeIndex, params)) {
        return false;
      }
      corrected = projectPreparedBodyCollision(nodes, scratch);
    }
    // One Gauss-Seidel bone sweep after an exclusion move leaves some error even when the
    // exclusion then rests: the tree's edges are put back at their lengths, each no shorter than
    // its own nodes' contact.
    restoreRestLengthsAlongTree(skeleton, nodes, nodeIndex, std::span<const float>(jointContact),
                                boneParams.nodeWeights);
  }
  if (boneParams.holdTurn) {
    removeNetTurn(skeleton, nodes, nodeIndex, givenX, givenZ, boneParams.hasPinnedNode,
                  boneParams.pinnedNodeId);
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
