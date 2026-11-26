#pragma once

// engine::core::collision — colliders and contacts. Standard library only.
//
// A collider is a shape at the start and at the end of one step of motion (a tick). The motion
// in between is taken as linear in every defining point (the centre of a circle, both ends of
// a capsule's segment). A static collider has start == end.

#include "engine/core/collision/Geometry.hpp"

#include <cstdint>

namespace engine::core::collision {

enum class ShapeKind : std::uint8_t {
  Circle = 0,   // a disc: centre p0, radius
  Capsule = 1,  // a segment [p0, p1] swept by radius
};

struct Collider {
  ShapeKind kind = ShapeKind::Circle;
  // End of the motion (where the shape is now).
  Vec2 p0;
  Vec2 p1;  // capsule only (a circle keeps p1 == p0)
  // Start of the motion.
  Vec2 start0;
  Vec2 start1;
  float radius = 0.0f;
  // Caller data, opaque to the engine; a pair filter reads it to decide which pairs respond.
  std::uint32_t body = 0;  // grouping (e.g. one articulated body)
  std::uint32_t keyA = 0;  // e.g. a circle's node id, or a capsule's first end node id
  std::uint32_t keyB = 0;  // e.g. a capsule's second end node id
  std::uint8_t layer = 0;  // caller class (e.g. cell / bone)

  static Collider circle(Vec2 start, Vec2 end, float radius, std::uint32_t body = 0,
                         std::uint32_t key = 0, std::uint8_t layer = 0) {
    Collider c;
    c.kind = ShapeKind::Circle;
    c.p0 = end;
    c.p1 = end;
    c.start0 = start;
    c.start1 = start;
    c.radius = radius;
    c.body = body;
    c.keyA = key;
    c.keyB = key;
    c.layer = layer;
    return c;
  }

  static Collider capsule(Vec2 startA, Vec2 startB, Vec2 endA, Vec2 endB, float radius,
                          std::uint32_t body = 0, std::uint32_t keyA = 0, std::uint32_t keyB = 0,
                          std::uint8_t layer = 0) {
    Collider c;
    c.kind = ShapeKind::Capsule;
    c.p0 = endA;
    c.p1 = endB;
    c.start0 = startA;
    c.start1 = startB;
    c.radius = radius;
    c.body = body;
    c.keyA = keyA;
    c.keyB = keyB;
    c.layer = layer;
    return c;
  }
};

// One touching pair. The engine reports contacts; it resolves nothing by policy.
struct Contact {
  std::uint32_t a = 0;  // collider indices into the span the contacts were collected from
  std::uint32_t b = 0;
  // Time of impact as a fraction of the motion: 0 = touching or overlapping at the start;
  // 1 for a discrete (end-pose only) test.
  float toi = 1.0f;
  // Unit normal from a to b at the time of impact: the side b was on when they met.
  Vec2 normal{1.0f, 0.0f};
  // Contact point at the time of impact (on a's surface).
  Vec2 point;
  // Penetration at the end of the motion measured along `normal` between the two material
  // points that met: radiusA + radiusB - dot(qB - qA, normal). > 0 = needs correction.
  float depth = 0.0f;
  // Where on each shape the material point lies: 0 for a circle; the segment parameter in
  // [0, 1] for a capsule (0 = p0 end, 1 = p1 end).
  float paramA = 0.0f;
  float paramB = 0.0f;
};

// Swept bounds of a collider over its motion, inflated by its radius.
inline Aabb sweptBounds(const Collider& c) {
  const float minX = std::min(std::min(c.p0.x, c.p1.x), std::min(c.start0.x, c.start1.x));
  const float maxX = std::max(std::max(c.p0.x, c.p1.x), std::max(c.start0.x, c.start1.x));
  const float minZ = std::min(std::min(c.p0.z, c.p1.z), std::min(c.start0.z, c.start1.z));
  const float maxZ = std::max(std::max(c.p0.z, c.p1.z), std::max(c.start0.z, c.start1.z));
  return {minX - c.radius, minZ - c.radius, maxX + c.radius, maxZ + c.radius};
}

// Bounds at the end of the motion only.
inline Aabb endBounds(const Collider& c) {
  return {std::min(c.p0.x, c.p1.x) - c.radius, std::min(c.p0.z, c.p1.z) - c.radius,
          std::max(c.p0.x, c.p1.x) + c.radius, std::max(c.p0.z, c.p1.z) + c.radius};
}

}  // namespace engine::core::collision
