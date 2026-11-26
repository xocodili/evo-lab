#pragma once

#include "engine/core/collision/Collider.hpp"

#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

namespace engine::core::kinematics {

// Reusable workspace for a body's own collision solve (BodyCollision.hpp). Holds the node
// positions at the start of the step, for continuous detection over the step's motion.
// A capsule fixed at one node: node -> node + offset, moved rigidly with the node in the step.
struct BodyStick {
  std::uint32_t nodeId = 0;
  float offsetX = 0.0f;
  float offsetZ = 0.0f;
  // Caller keys for the pair filter (e.g. keyA = the node, keyB = 0 for "no cell").
  std::uint32_t keyA = 0;
  std::uint32_t keyB = 0;
};

inline constexpr std::size_t kNoSecondNode = static_cast<std::size_t>(-1);

struct BodyCollisionScratch {
  // Start pose, by node span index (ids kept to check the span has not changed).
  std::vector<std::uint32_t> startId;
  std::vector<float> startX;
  std::vector<float> startZ;
  bool hasStart = false;
  // The body frame at the start (a node and the body's yaw), when one was recorded: the
  // continuous test then removes the body's rigid motion (see BodyCollisionParams::bodyFrame).
  std::uint32_t startFrameNodeId = 0;
  float startFrameX = 0.0f;
  float startFrameZ = 0.0f;
  float startFrameYaw = 0.0f;
  bool hasStartFrame = false;

  // One circle per skeleton joint present in the span, in joint order; then (when bones are on)
  // one capsule per tree edge and one per stick (BodyCollisionParams).
  std::vector<engine::core::collision::Collider> colliders;
  std::vector<std::size_t> colliderNode;  // node span index of each collider (a capsule's first end)
  std::vector<float> colliderWeight;      // inverse-mass share (0 = pinned)
  // Capsule of a tree edge: its second end's node span index and weight. kNoSecondNode for a
  // circle or a stick.
  std::vector<std::size_t> colliderNode2;
  std::vector<float> colliderWeight2;
  // Stick: the far end's offset from its node (rigid during the step); zero otherwise.
  std::vector<engine::core::collision::Vec2> colliderOffset;
  std::size_t circleCount = 0;
  // Collider pairs that respond (the caller's filter), in (i, j) order: point exclusion.
  std::vector<std::pair<std::uint32_t, std::uint32_t>> pairs;
  // Contacts found over the step's motion: half-space projection along their normals.
  std::vector<engine::core::collision::Contact> contacts;
};

}  // namespace engine::core::kinematics
