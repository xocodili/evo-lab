#pragma once

// engine::core::collision — resolution helpers. Standard library only.
//
// Hard position projections (no stiffness, no velocity): the caller chooses which contacts to
// resolve and with which weights. A weight is an inverse-mass share; 0 = pinned. Points are any
// type with float worldX / worldZ members (a node of the caller's body).

#include "engine/core/collision/Collider.hpp"
#include "engine/core/collision/Geometry.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <span>
#include <vector>

namespace engine::core::collision {

// Point exclusion: push a and b apart along their current separation to exactly minDistance
// (centre to centre). Coincident points separate along +X / -X (deterministic, by argument
// order). Returns true if they were moved.
template <typename PointLike>
bool projectMinDistance(PointLike& a, PointLike& b, float weightA, float weightB,
                        float minDistance) {
  const float weightSum = weightA + weightB;
  if (weightSum <= 0.0f) {
    return false;
  }
  const float dx = b.worldX - a.worldX;
  const float dz = b.worldZ - a.worldZ;
  const float distSq = dx * dx + dz * dz;
  if (distSq >= minDistance * minDistance) {
    return false;
  }
  const float dist = std::sqrt(distSq);
  if (dist <= 1.0e-6f) {
    a.worldX -= minDistance * (weightA / weightSum);
    b.worldX += minDistance * (weightB / weightSum);
    return true;
  }
  const float overlap = minDistance - dist;
  const float nx = dx / dist;
  const float nz = dz / dist;
  const float shareA = weightA / weightSum;
  const float shareB = weightB / weightSum;
  a.worldX -= nx * overlap * shareA;
  a.worldZ -= nz * overlap * shareA;
  b.worldX += nx * overlap * shareB;
  b.worldZ += nz * overlap * shareB;
  return true;
}

// Half-space projection along a fixed contact normal (from a to b): afterwards
// dot(b - a, normal) >= minSeparation. This is what keeps a pair on the side it met from: a
// cell that swept across another within the step is put back on its side of the contact, not
// pushed further through. Returns true if they were moved.
template <typename PointLike>
bool projectAlongNormal(PointLike& a, PointLike& b, float weightA, float weightB, Vec2 normal,
                        float minSeparation) {
  const float weightSum = weightA + weightB;
  if (weightSum <= 0.0f) {
    return false;
  }
  const float separation =
      (b.worldX - a.worldX) * normal.x + (b.worldZ - a.worldZ) * normal.z;
  const float correction = minSeparation - separation;
  if (correction <= 0.0f) {
    return false;
  }
  const float shareA = correction * weightA / weightSum;
  const float shareB = correction * weightB / weightSum;
  a.worldX -= normal.x * shareA;
  a.worldZ -= normal.z * shareA;
  b.worldX += normal.x * shareB;
  b.worldZ += normal.z * shareB;
  return true;
}

// One side of a contact for the general projection: the material point is
// sum(bary[k] * point[k]) + offset over `count` points (1 for a circle; 2 for a capsule's ends
// with bary = {1 - param, param}). weight[k] is each point's inverse-mass share (0 = pinned).
// `offset` places the material point off its point rigidly (a stick fixed at one point: a
// capsule whose far end is not a point of its own moves with its near end).
template <typename PointLike>
struct ContactSide {
  PointLike* point[2] = {nullptr, nullptr};
  float bary[2] = {1.0f, 0.0f};
  float weight[2] = {1.0f, 0.0f};
  int count = 1;
  Vec2 offset{};

  static ContactSide circle(PointLike& p, float weight) {
    ContactSide side;
    side.point[0] = &p;
    side.weight[0] = weight;
    return side;
  }
  static ContactSide capsule(PointLike& end0, PointLike& end1, float param, float weight0,
                             float weight1) {
    ContactSide side;
    side.point[0] = &end0;
    side.point[1] = &end1;
    side.bary[0] = 1.0f - param;
    side.bary[1] = param;
    side.weight[0] = weight0;
    side.weight[1] = weight1;
    side.count = 2;
    return side;
  }
  // A stick fixed at p: its material point at `param` along the offset (p + param * tipOffset).
  static ContactSide stick(PointLike& p, Vec2 tipOffset, float param, float weight) {
    ContactSide side;
    side.point[0] = &p;
    side.weight[0] = weight;
    side.offset = tipOffset * param;
    return side;
  }
  Vec2 materialPoint() const {
    Vec2 q = offset;
    for (int k = 0; k < count; ++k) {
      q.x += bary[k] * point[k]->worldX;
      q.z += bary[k] * point[k]->worldZ;
    }
    return q;
  }
  float generalisedWeight() const {
    float w = 0.0f;
    for (int k = 0; k < count; ++k) {
      w += bary[k] * bary[k] * weight[k];
    }
    return w;
  }
  void move(Vec2 normal, float lambda) {
    for (int k = 0; k < count; ++k) {
      const float s = lambda * bary[k] * weight[k];
      point[k]->worldX += normal.x * s;
      point[k]->worldZ += normal.z * s;
    }
  }
};

// Half-space projection between two contact sides (any shape pair): the material points end
// at least minSeparation apart along the normal; the correction is shared by generalised
// inverse mass (a capsule's ends by their barycentric share of the contact point). For two
// circles this equals projectAlongNormal.
//
// Bounded (D217, 2026-12-08): no point moves by more than the overlap being resolved (the
// correction). The generalised-mass share moves a capsule's end by lambda * bary * weight, and
// with the near end held (weight 0) and the other party held too, lambda = correction / t^2 for
// a contact at t from the held end: the free end was flung correction / t (6.7, 71 and 290
// world units were measured at the shore). Now the projection is the same minimum-weighted-
// motion solution with each point's move capped at the correction: a point that reaches the cap
// stops there, and the rest of the separation is taken by the points that can still move, on
// either side, in proportion to their generalised weight (the same KKT solution, with the caps
// as bounds). A held point (weight 0) never moves. What the points cannot take within their caps
// is left unresolved: a contact on a held capsule's held end, against a held party, moves the
// free end by at most the overlap and leaves the rest (no fling). When no cap binds (every
// circle pair, and every capsule contact whose ends both move freely enough), the result is the
// unbounded projection, bit for bit.
template <typename PointLike>
bool projectContactSides(ContactSide<PointLike>& a, ContactSide<PointLike>& b, Vec2 normal,
                         float minSeparation) {
  const float weightSum = a.generalisedWeight() + b.generalisedWeight();
  if (weightSum <= 0.0f) {
    return false;
  }
  const float separation = dot(b.materialPoint() - a.materialPoint(), normal);
  const float correction = minSeparation - separation;
  if (correction <= 0.0f) {
    return false;
  }
  const float lambda = correction / weightSum;
  // Each point's rate of motion per unit lambda (bary * weight); the move is lambda * rate.
  float rate[4] = {0.0f, 0.0f, 0.0f, 0.0f};
  float bary[4] = {0.0f, 0.0f, 0.0f, 0.0f};
  bool capped = false;
  for (int k = 0; k < a.count; ++k) {
    bary[k] = std::max(0.0f, a.bary[k]);
    rate[k] = bary[k] * std::max(0.0f, a.weight[k]);
    capped = capped || lambda * rate[k] > correction;
  }
  for (int k = 0; k < b.count; ++k) {
    bary[2 + k] = std::max(0.0f, b.bary[k]);
    rate[2 + k] = bary[2 + k] * std::max(0.0f, b.weight[k]);
    capped = capped || lambda * rate[2 + k] > correction;
  }
  if (!capped) {
    a.move(normal, -lambda);
    b.move(normal, lambda);
    return true;
  }
  // Water-filling over the caps: raise lambda; a point stops at the correction when lambda
  // reaches correction / rate. The separation gained is sum(bary * min(lambda * rate,
  // correction)), piecewise linear and rising in lambda; find where it equals the correction.
  // At most 4 points: take them in order of their caps (ties by index, so the result does not
  // depend on anything but the sides).
  int order[4] = {0, 1, 2, 3};
  std::sort(order, order + 4, [&](int i, int j) {
    // Points that never move (rate 0) go last: their cap is infinite.
    const bool mi = rate[i] > 0.0f;
    const bool mj = rate[j] > 0.0f;
    if (mi != mj) {
      return mi;
    }
    if (!mi) {
      return i < j;
    }
    if (rate[i] != rate[j]) {
      return rate[i] > rate[j];  // the fastest point reaches its cap first
    }
    return i < j;
  });
  float gainedAtCap = 0.0f;  // separation from the points already at their caps
  float freeWeight = 0.0f;   // sum(bary * rate) of the points not yet at their caps
  for (int k = 0; k < 4; ++k) {
    freeWeight += bary[k] * rate[k];
  }
  float solved = -1.0f;  // lambda; negative = every moving point is at its cap
  for (int s = 0; s < 4; ++s) {
    const int k = order[s];
    if (rate[k] <= 0.0f) {
      break;
    }
    const float lambdaCap = correction / rate[k];
    // With the points before s at their caps and the rest free, the lambda that resolves it.
    const float trial = freeWeight > 0.0f ? (correction - gainedAtCap) / freeWeight : 0.0f;
    if (trial <= lambdaCap) {
      solved = trial;
      break;
    }
    gainedAtCap += bary[k] * correction;
    freeWeight -= bary[k] * rate[k];
  }
  float move[4];
  for (int k = 0; k < 4; ++k) {
    move[k] = solved < 0.0f ? (rate[k] > 0.0f ? correction : 0.0f)
                            : std::min(solved * rate[k], correction);
  }
  bool moved = false;
  for (int k = 0; k < a.count; ++k) {
    a.point[k]->worldX -= normal.x * move[k];
    a.point[k]->worldZ -= normal.z * move[k];
    moved = moved || move[k] > 0.0f;
  }
  for (int k = 0; k < b.count; ++k) {
    b.point[k]->worldX += normal.x * move[2 + k];
    b.point[k]->worldZ += normal.z * move[2 + k];
    moved = moved || move[2 + k] > 0.0f;
  }
  return moved;
}

// --- Rigid response between bodies ---------------------------------------------------------

// Float rounding left by a projection that ends exactly on contact; not worth another shove.
inline constexpr float kRigidContactSlop = 1.0e-6f;

// Which direction a rigid contact pushes along.
enum class RigidContactNormal : std::uint8_t {
  Contact = 0,            // the contact's normal (e.g. from the time of impact): keeps sides
  CurrentSeparation = 1,  // the two points' separation as it is when the contact is solved
                          // (position-only exclusion; coincident points part along +X)
};

struct RigidBodyScratch {
  std::vector<std::uint32_t> bodyBegin;
  std::vector<std::uint32_t> bodyEnd;
};

// One Gauss-Seidel sweep in which each contact moves the two bodies it joins as wholes (every
// point of each body by the same translation), along the contact normal, so a contact never
// changes a body's own shape. The correction is shared by inverse point count (a body's mass is
// its point count). points[i] is the point of the circle colliders[i]; colliders[i].body is its
// body, and each body's points must be contiguous. Returns contacts corrected; bodies moved are
// flagged in bodyTouched when given (indexed by body).
template <typename PointLike>
int projectContactsRigidBodies(std::span<PointLike* const> points,
                               std::span<const Collider> colliders,
                               std::span<const Contact> contacts, RigidBodyScratch& scratch,
                               std::vector<bool>* bodyTouched = nullptr,
                               RigidContactNormal normalMode = RigidContactNormal::Contact) {
  std::uint32_t bodyCount = 0;
  for (const Collider& collider : colliders) {
    bodyCount = std::max(bodyCount, collider.body + 1);
  }
  scratch.bodyBegin.assign(bodyCount, 0u);
  scratch.bodyEnd.assign(bodyCount, 0u);
  for (std::uint32_t i = static_cast<std::uint32_t>(colliders.size()); i-- > 0;) {
    scratch.bodyBegin[colliders[i].body] = i;
  }
  for (std::uint32_t i = 0; i < colliders.size(); ++i) {
    scratch.bodyEnd[colliders[i].body] = i + 1;
  }

  int corrected = 0;
  for (const Contact& contact : contacts) {
    const Collider& ca = colliders[contact.a];
    const Collider& cb = colliders[contact.b];
    const PointLike& pa = *points[contact.a];
    const PointLike& pb = *points[contact.b];
    Vec2 normal = contact.normal;
    float correction = 0.0f;
    if (normalMode == RigidContactNormal::CurrentSeparation) {
      const float minDistance = ca.radius + cb.radius;
      const float dx = pb.worldX - pa.worldX;
      const float dz = pb.worldZ - pa.worldZ;
      const float distSq = dx * dx + dz * dz;
      if (distSq >= minDistance * minDistance) {
        continue;
      }
      const float dist = std::sqrt(distSq);
      normal = dist <= 1.0e-6f ? Vec2{1.0f, 0.0f} : Vec2{dx / dist, dz / dist};
      correction = minDistance - dist;
    } else {
      const float separation = (pb.worldX - pa.worldX) * normal.x + (pb.worldZ - pa.worldZ) * normal.z;
      correction = ca.radius + cb.radius - separation;
      if (correction <= kRigidContactSlop) {
        continue;
      }
    }
    const float countA = static_cast<float>(scratch.bodyEnd[ca.body] - scratch.bodyBegin[ca.body]);
    const float countB = static_cast<float>(scratch.bodyEnd[cb.body] - scratch.bodyBegin[cb.body]);
    const float invA = 1.0f / std::max(1.0f, countA);
    const float invB = 1.0f / std::max(1.0f, countB);
    const float shareA = correction * invA / (invA + invB);
    const float shareB = correction * invB / (invA + invB);
    for (std::uint32_t i = scratch.bodyBegin[ca.body]; i < scratch.bodyEnd[ca.body]; ++i) {
      points[i]->worldX -= normal.x * shareA;
      points[i]->worldZ -= normal.z * shareA;
    }
    for (std::uint32_t i = scratch.bodyBegin[cb.body]; i < scratch.bodyEnd[cb.body]; ++i) {
      points[i]->worldX += normal.x * shareB;
      points[i]->worldZ += normal.z * shareB;
    }
    ++corrected;
    if (bodyTouched != nullptr) {
      if (ca.body < bodyTouched->size()) {
        (*bodyTouched)[ca.body] = true;
      }
      if (cb.body < bodyTouched->size()) {
        (*bodyTouched)[cb.body] = true;
      }
    }
  }
  return corrected;
}

}  // namespace engine::core::collision
