#pragma once

// engine::core::collision — planar (XZ) geometry primitives. Standard library only.

#include <algorithm>
#include <cmath>

namespace engine::core::collision {

// A point or vector in the XZ plane.
struct Vec2 {
  float x = 0.0f;
  float z = 0.0f;
};

inline Vec2 operator+(Vec2 a, Vec2 b) { return {a.x + b.x, a.z + b.z}; }
inline Vec2 operator-(Vec2 a, Vec2 b) { return {a.x - b.x, a.z - b.z}; }
inline Vec2 operator*(Vec2 a, float s) { return {a.x * s, a.z * s}; }
inline Vec2 operator*(float s, Vec2 a) { return {a.x * s, a.z * s}; }
inline float dot(Vec2 a, Vec2 b) { return a.x * b.x + a.z * b.z; }
// z-component of the 3D cross product (a.x, 0, a.z) x ... taken in the plane: a.x * b.z - a.z * b.x.
inline float cross(Vec2 a, Vec2 b) { return a.x * b.z - a.z * b.x; }
inline float lengthSq(Vec2 a) { return dot(a, a); }
inline float length(Vec2 a) { return std::sqrt(dot(a, a)); }
inline Vec2 lerp(Vec2 a, Vec2 b, float t) { return {a.x + (b.x - a.x) * t, a.z + (b.z - a.z) * t}; }

// Axis-aligned box in the XZ plane.
struct Aabb {
  float minX = 0.0f;
  float minZ = 0.0f;
  float maxX = 0.0f;
  float maxZ = 0.0f;
};

inline bool overlaps(const Aabb& a, const Aabb& b) {
  return a.minX <= b.maxX && b.minX <= a.maxX && a.minZ <= b.maxZ && b.minZ <= a.maxZ;
}

// Parameter s in [0, 1] of the point of segment [a, b] closest to p (a degenerate segment gives 0).
inline float closestParamOnSegment(Vec2 a, Vec2 b, Vec2 p) {
  const Vec2 ab = b - a;
  const float lenSq = lengthSq(ab);
  if (lenSq <= 1.0e-12f) {
    return 0.0f;
  }
  return std::clamp(dot(p - a, ab) / lenSq, 0.0f, 1.0f);
}

// Closest points between segments [p1, q1] and [p2, q2] (Ericson, Real-Time Collision
// Detection, 5.1.9): writes the parameters s (on the first) and t (on the second), each in
// [0, 1]. Crossing segments give their intersection; parallel ones a valid pair of the closest.
inline void closestParamsSegmentSegment(Vec2 p1, Vec2 q1, Vec2 p2, Vec2 q2, float& s, float& t) {
  constexpr float kEps = 1.0e-12f;
  const Vec2 d1 = q1 - p1;
  const Vec2 d2 = q2 - p2;
  const Vec2 r = p1 - p2;
  const float a = dot(d1, d1);
  const float e = dot(d2, d2);
  const float f = dot(d2, r);
  if (a <= kEps && e <= kEps) {
    s = 0.0f;
    t = 0.0f;
    return;
  }
  if (a <= kEps) {
    s = 0.0f;
    t = std::clamp(f / e, 0.0f, 1.0f);
    return;
  }
  const float c = dot(d1, r);
  if (e <= kEps) {
    t = 0.0f;
    s = std::clamp(-c / a, 0.0f, 1.0f);
    return;
  }
  const float b = dot(d1, d2);
  const float denom = a * e - b * b;
  s = denom > kEps ? std::clamp((b * f - c * e) / denom, 0.0f, 1.0f) : 0.0f;
  t = (b * s + f) / e;
  if (t < 0.0f) {
    t = 0.0f;
    s = std::clamp(-c / a, 0.0f, 1.0f);
  } else if (t > 1.0f) {
    t = 1.0f;
    s = std::clamp((b - c) / a, 0.0f, 1.0f);
  }
}

}  // namespace engine::core::collision
