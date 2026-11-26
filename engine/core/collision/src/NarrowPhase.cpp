#include "engine/core/collision/NarrowPhase.hpp"

#include <algorithm>
#include <cmath>

namespace engine::core::collision {

namespace {

constexpr float kDegenerateDistance = 1.0e-6f;

// A fallback normal for touching cores: perpendicular to a capsule's segment when there is one
// (the shortest way out of a line), otherwise +X (deterministic).
Vec2 fallbackNormal(ShapeKind kindA, Vec2 a0, Vec2 a1, ShapeKind kindB, Vec2 b0, Vec2 b1) {
  Vec2 axis{0.0f, 0.0f};
  if (kindA == ShapeKind::Capsule && lengthSq(a1 - a0) > 1.0e-12f) {
    axis = a1 - a0;
  } else if (kindB == ShapeKind::Capsule && lengthSq(b1 - b0) > 1.0e-12f) {
    axis = b1 - b0;
  }
  const float len = length(axis);
  if (len <= 1.0e-6f) {
    return {1.0f, 0.0f};
  }
  return {-axis.z / len, axis.x / len};
}

Contact contactFromSeparation(const CoreSeparation& sep, float radiusA, float radiusB) {
  Contact c;
  c.toi = 1.0f;
  c.normal = sep.normal;
  c.point = sep.pointA + sep.normal * radiusA;
  c.depth = radiusA + radiusB - sep.distance;
  c.paramA = sep.paramA;
  c.paramB = sep.paramB;
  return c;
}

CoreSeparation separationAt(const Collider& a, const Collider& b, float t) {
  return coreSeparation(a.kind, lerp(a.start0, a.p0, t), lerp(a.start1, a.p1, t), b.kind,
                        lerp(b.start0, b.p0, t), lerp(b.start1, b.p1, t));
}

float maxEndTravel(const Collider& c) {
  return std::max(length(c.p0 - c.start0), length(c.p1 - c.start1));
}

}  // namespace

CoreSeparation coreSeparation(ShapeKind kindA, Vec2 a0, Vec2 a1, ShapeKind kindB, Vec2 b0,
                              Vec2 b1) {
  CoreSeparation sep;
  if (kindA == ShapeKind::Circle && kindB == ShapeKind::Circle) {
    sep.pointA = a0;
    sep.pointB = b0;
  } else if (kindA == ShapeKind::Circle) {
    sep.paramB = closestParamOnSegment(b0, b1, a0);
    sep.pointA = a0;
    sep.pointB = lerp(b0, b1, sep.paramB);
  } else if (kindB == ShapeKind::Circle) {
    sep.paramA = closestParamOnSegment(a0, a1, b0);
    sep.pointA = lerp(a0, a1, sep.paramA);
    sep.pointB = b0;
  } else {
    closestParamsSegmentSegment(a0, a1, b0, b1, sep.paramA, sep.paramB);
    sep.pointA = lerp(a0, a1, sep.paramA);
    sep.pointB = lerp(b0, b1, sep.paramB);
  }
  const Vec2 d = sep.pointB - sep.pointA;
  sep.distance = length(d);
  if (sep.distance <= kDegenerateDistance) {
    sep.degenerate = true;
    sep.normal = fallbackNormal(kindA, a0, a1, kindB, b0, b1);
  } else {
    sep.normal = d * (1.0f / sep.distance);
  }
  return sep;
}

bool circleCircle(Vec2 centreA, float radiusA, Vec2 centreB, float radiusB, Contact& out) {
  const CoreSeparation sep =
      coreSeparation(ShapeKind::Circle, centreA, centreA, ShapeKind::Circle, centreB, centreB);
  if (sep.distance >= radiusA + radiusB) {
    return false;
  }
  out = contactFromSeparation(sep, radiusA, radiusB);
  return true;
}

bool circleCapsule(Vec2 centre, float radiusCircle, Vec2 seg0, Vec2 seg1, float radiusCapsule,
                   Contact& out) {
  const CoreSeparation sep =
      coreSeparation(ShapeKind::Circle, centre, centre, ShapeKind::Capsule, seg0, seg1);
  if (sep.distance >= radiusCircle + radiusCapsule) {
    return false;
  }
  out = contactFromSeparation(sep, radiusCircle, radiusCapsule);
  return true;
}

bool capsuleCapsule(Vec2 a0, Vec2 a1, float radiusA, Vec2 b0, Vec2 b1, float radiusB,
                    Contact& out) {
  const CoreSeparation sep =
      coreSeparation(ShapeKind::Capsule, a0, a1, ShapeKind::Capsule, b0, b1);
  if (sep.distance >= radiusA + radiusB) {
    return false;
  }
  out = contactFromSeparation(sep, radiusA, radiusB);
  return true;
}

bool intersectAtEnd(const Collider& a, const Collider& b, Contact& out) {
  const CoreSeparation sep = coreSeparation(a.kind, a.p0, a.p1, b.kind, b.p0, b.p1);
  if (sep.distance >= a.radius + b.radius) {
    return false;
  }
  out = contactFromSeparation(sep, a.radius, b.radius);
  return true;
}

bool sweptCircleCircleToi(Vec2 a0, Vec2 a1, Vec2 b0, Vec2 b1, float contactDistance,
                          float& toi) {
  const Vec2 r0 = b0 - a0;
  const Vec2 delta = (b1 - b0) - (a1 - a0);
  const float c = lengthSq(r0) - contactDistance * contactDistance;
  if (c < 0.0f) {
    toi = 0.0f;
    return true;
  }
  const float qa = lengthSq(delta);
  const float qb = 2.0f * dot(r0, delta);
  if (qa <= 1.0e-12f || qb >= 0.0f) {
    return false;  // no relative motion, or moving apart
  }
  const float disc = qb * qb - 4.0f * qa * c;
  if (disc < 0.0f) {
    return false;  // closest approach stays outside contact
  }
  const float t = (-qb - std::sqrt(disc)) / (2.0f * qa);
  if (t < 0.0f || t > 1.0f) {
    return false;
  }
  toi = t;
  return true;
}

bool intersectSwept(const Collider& a, const Collider& b, Contact& out) {
  const float contactDistance = a.radius + b.radius;
  const CoreSeparation startSep = separationAt(a, b, 0.0f);

  float toi = 0.0f;
  CoreSeparation hitSep = startSep;
  if (startSep.distance < contactDistance) {
    toi = 0.0f;
    if (startSep.degenerate) {
      // Cores on one spot at the start: the side is undefined there, so take the end pose's.
      const CoreSeparation endSep = separationAt(a, b, 1.0f);
      if (!endSep.degenerate) {
        hitSep.normal = endSep.normal;
        hitSep.paramA = endSep.paramA;
        hitSep.paramB = endSep.paramB;
      }
    }
  } else if (a.kind == ShapeKind::Circle && b.kind == ShapeKind::Circle) {
    if (!sweptCircleCircleToi(a.start0, a.p0, b.start0, b.p0, contactDistance, toi)) {
      return false;
    }
    hitSep = separationAt(a, b, toi);
  } else {
    const float speed = maxEndTravel(a) + maxEndTravel(b);
    if (speed <= 1.0e-9f) {
      return false;  // neither moves and they start apart
    }
    const float tolerance = 1.0e-5f + 1.0e-4f * contactDistance;
    float t = 0.0f;
    bool hit = false;
    for (int iteration = 0; iteration < 64; ++iteration) {
      const CoreSeparation sep = separationAt(a, b, t);
      const float gap = sep.distance - contactDistance;
      if (gap <= tolerance) {
        hit = true;
        hitSep = sep;
        break;
      }
      t += gap / speed;
      if (t > 1.0f) {
        break;
      }
    }
    if (!hit) {
      // Either the step ended apart, or the advance did not converge in its budget; in the
      // second case check the end pose so an overlap is never missed.
      const CoreSeparation endSep = separationAt(a, b, 1.0f);
      if (t <= 1.0f && endSep.distance < contactDistance) {
        t = 1.0f;
        hitSep = endSep;
        hit = true;
      }
      if (!hit) {
        return false;
      }
    }
    toi = std::min(t, 1.0f);
  }

  out = Contact{};
  out.toi = toi;
  out.normal = hitSep.normal;
  out.paramA = hitSep.paramA;
  out.paramB = hitSep.paramB;
  out.point = hitSep.pointA + hitSep.normal * a.radius;
  const Vec2 qA = materialPoint(a.kind, a.p0, a.p1, out.paramA);
  const Vec2 qB = materialPoint(b.kind, b.p0, b.p1, out.paramB);
  out.depth = contactDistance - dot(qB - qA, out.normal);
  return true;
}

}  // namespace engine::core::collision
