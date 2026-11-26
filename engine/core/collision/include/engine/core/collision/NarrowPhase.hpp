#pragma once

// engine::core::collision — narrow phase: circle-circle, circle-capsule, capsule-capsule, at a
// pose (discrete) and over a step of linear motion (continuous). Standard library only.

#include "engine/core/collision/Collider.hpp"
#include "engine/core/collision/Geometry.hpp"

namespace engine::core::collision {

// Closest approach of two shape cores (a circle's centre, a capsule's segment) at one pose.
struct CoreSeparation {
  float distance = 0.0f;   // between the cores (radii not subtracted)
  Vec2 normal{1.0f, 0.0f};  // unit, from a's core point to b's
  Vec2 pointA;              // closest point on a's core
  Vec2 pointB;              // closest point on b's core
  float paramA = 0.0f;      // segment parameter of pointA (0 for a circle)
  float paramB = 0.0f;
  bool degenerate = false;  // cores touch (distance ~0): `normal` is a fallback, not measured
};

CoreSeparation coreSeparation(ShapeKind kindA, Vec2 a0, Vec2 a1, ShapeKind kindB, Vec2 b0,
                              Vec2 b1);

// The material point of a shape at a segment parameter (a circle's centre for a circle).
inline Vec2 materialPoint(ShapeKind kind, Vec2 p0, Vec2 p1, float param) {
  return kind == ShapeKind::Circle ? p0 : lerp(p0, p1, param);
}

// Discrete tests at one pose. On overlap (core distance < rA + rB) fill `out` (toi = 1,
// depth = overlap, indices left 0) and return true.
bool circleCircle(Vec2 centreA, float radiusA, Vec2 centreB, float radiusB, Contact& out);
bool circleCapsule(Vec2 centre, float radiusCircle, Vec2 seg0, Vec2 seg1, float radiusCapsule,
                   Contact& out);
bool capsuleCapsule(Vec2 a0, Vec2 a1, float radiusA, Vec2 b0, Vec2 b1, float radiusB,
                    Contact& out);

// Discrete test of two colliders at their end poses (any shape pair).
bool intersectAtEnd(const Collider& a, const Collider& b, Contact& out);

// First time t in [0, 1] at which two circles moving linearly (a0 -> a1, b0 -> b1) come within
// `contactDistance` of each other, centre to centre. False when they start apart and never get
// that close in the step. (Starting closer than contactDistance is reported as t = 0.)
bool sweptCircleCircleToi(Vec2 a0, Vec2 a1, Vec2 b0, Vec2 b1, float contactDistance, float& toi);

// Continuous test over the colliders' motion (start -> end): reports the first touch. Circle
// pairs are solved exactly; pairs with a capsule by conservative advancement (each material
// point of a linearly moving segment moves no faster than its faster end, so a step of
// gap / (maxSpeedA + maxSpeedB) can never pass through contact). A pair that overlaps at the
// start is reported at toi = 0 with the start pose's normal. Returns false when the shapes never
// touch in the step.
bool intersectSwept(const Collider& a, const Collider& b, Contact& out);

}  // namespace engine::core::collision
