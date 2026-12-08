// engine::core::collision (2026-11-26): narrow phase, broad phase, capsule geometry, continuous
// detection and the resolution helpers. Engine only: no simulation types.

#include "engine/core/collision/Collision.hpp"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <random>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace {

namespace col = engine::core::collision;
using Catch::Approx;

struct Point {
  float worldX = 0.0f;
  float worldZ = 0.0f;
};

// Brute-force closest distance between two segments by dense sampling (reference).
float sampledSegmentDistance(col::Vec2 a0, col::Vec2 a1, col::Vec2 b0, col::Vec2 b1) {
  float best = 1.0e30f;
  constexpr int kSamples = 400;
  for (int i = 0; i <= kSamples; ++i) {
    const col::Vec2 p = col::lerp(a0, a1, static_cast<float>(i) / kSamples);
    const float s = col::closestParamOnSegment(b0, b1, p);
    best = std::min(best, col::length(col::lerp(b0, b1, s) - p));
  }
  for (int i = 0; i <= kSamples; ++i) {
    const col::Vec2 p = col::lerp(b0, b1, static_cast<float>(i) / kSamples);
    const float s = col::closestParamOnSegment(a0, a1, p);
    best = std::min(best, col::length(col::lerp(a0, a1, s) - p));
  }
  return best;
}

// First sampled time the two colliders' cores come within contact distance (reference).
float sampledToi(const col::Collider& a, const col::Collider& b, int samples = 20000) {
  for (int i = 0; i <= samples; ++i) {
    const float t = static_cast<float>(i) / static_cast<float>(samples);
    const col::CoreSeparation sep = col::coreSeparation(
        a.kind, col::lerp(a.start0, a.p0, t), col::lerp(a.start1, a.p1, t), b.kind,
        col::lerp(b.start0, b.p0, t), col::lerp(b.start1, b.p1, t));
    if (sep.distance <= a.radius + b.radius) {
      return t;
    }
  }
  return 2.0f;
}

}  // namespace

TEST_CASE("collision 1: circle-circle", "[collision][engine][part][gate1]") {
  col::Contact c;
  SECTION("overlapping: depth, normal from a to b, point on a's surface") {
    REQUIRE(col::circleCircle({0.0f, 0.0f}, 0.6f, {1.0f, 0.0f}, 0.6f, c));
    CHECK(c.depth == Approx(0.2f));
    CHECK(c.normal.x == Approx(1.0f));
    CHECK(c.normal.z == Approx(0.0f).margin(1e-6));
    CHECK(c.point.x == Approx(0.6f));
    CHECK(c.toi == 1.0f);
  }
  SECTION("apart, and exactly touching, are not contacts") {
    CHECK_FALSE(col::circleCircle({0.0f, 0.0f}, 0.6f, {0.0f, 1.3f}, 0.6f, c));
    CHECK_FALSE(col::circleCircle({0.0f, 0.0f}, 0.5f, {0.0f, 1.0f}, 0.5f, c));
  }
  SECTION("coincident centres take a deterministic fallback normal") {
    REQUIRE(col::circleCircle({2.0f, 3.0f}, 0.6f, {2.0f, 3.0f}, 0.6f, c));
    CHECK(c.depth == Approx(1.2f));
    CHECK(col::length(c.normal) == Approx(1.0f));
  }
}

TEST_CASE("collision 2: circle-capsule", "[collision][engine][part][gate1]") {
  col::Contact c;
  SECTION("against the side: normal perpendicular to the segment, parameter along it") {
    REQUIRE(col::circleCapsule({1.0f, 0.5f}, 0.6f, {0.0f, 0.0f}, {4.0f, 0.0f}, 0.06f, c));
    // a is the circle: normal points from the circle to the capsule's core (-Z).
    CHECK(c.normal.x == Approx(0.0f).margin(1e-6));
    CHECK(c.normal.z == Approx(-1.0f));
    CHECK(c.depth == Approx(0.66f - 0.5f));
    CHECK(c.paramB == Approx(0.25f));
  }
  SECTION("against an end cap: the end is the closest point") {
    REQUIRE(col::circleCapsule({4.5f, 0.2f}, 0.6f, {0.0f, 0.0f}, {4.0f, 0.0f}, 0.06f, c));
    CHECK(c.paramB == Approx(1.0f));
    CHECK(c.depth == Approx(0.66f - std::hypot(0.5f, 0.2f)));
  }
  SECTION("clear of the capsule") {
    CHECK_FALSE(col::circleCapsule({2.0f, 0.7f}, 0.6f, {0.0f, 0.0f}, {4.0f, 0.0f}, 0.06f, c));
  }
}

TEST_CASE("collision 3: capsule-capsule", "[collision][engine][part][gate1]") {
  col::Contact c;
  SECTION("parallel, overlapping by thickness") {
    REQUIRE(col::capsuleCapsule({0.0f, 0.0f}, {2.0f, 0.0f}, 0.06f, {0.5f, 0.1f}, {2.5f, 0.1f},
                                0.06f, c));
    CHECK(c.depth == Approx(0.02f).margin(1e-5));
    CHECK(c.normal.z == Approx(1.0f));
  }
  SECTION("end of one near the middle of the other") {
    REQUIRE(col::capsuleCapsule({0.0f, 0.0f}, {2.0f, 0.0f}, 0.06f, {1.0f, 0.1f}, {1.0f, 2.0f},
                                0.06f, c));
    CHECK(c.paramA == Approx(0.5f));
    CHECK(c.paramB == Approx(0.0f));
    CHECK(c.depth == Approx(0.02f).margin(1e-5));
  }
  SECTION("crossing segments: touching cores, a unit fallback normal across the first") {
    REQUIRE(col::capsuleCapsule({0.0f, 0.0f}, {2.0f, 0.0f}, 0.06f, {1.0f, -1.0f}, {1.0f, 1.0f},
                                0.06f, c));
    CHECK(c.depth == Approx(0.12f));
    CHECK(std::abs(c.normal.z) == Approx(1.0f));
  }
  SECTION("apart") {
    CHECK_FALSE(col::capsuleCapsule({0.0f, 0.0f}, {2.0f, 0.0f}, 0.06f, {0.0f, 0.2f},
                                    {2.0f, 0.2f}, 0.06f, c));
  }
}

TEST_CASE("collision 4: capsule geometry matches a sampled reference", "[collision][engine][part][gate1]") {
  std::mt19937 rng(11);
  std::uniform_real_distribution<float> pos(-3.0f, 3.0f);
  for (int trial = 0; trial < 500; ++trial) {
    const col::Vec2 a0{pos(rng), pos(rng)};
    const col::Vec2 a1 = trial % 7 == 0 ? a0 : col::Vec2{pos(rng), pos(rng)};  // some points
    const col::Vec2 b0{pos(rng), pos(rng)};
    const col::Vec2 b1 = trial % 5 == 0 ? col::Vec2{b0.x + 2.0f * (a1.x - a0.x),
                                                    b0.z + 2.0f * (a1.z - a0.z)}  // parallel
                                        : col::Vec2{pos(rng), pos(rng)};
    float s = 0.0f;
    float t = 0.0f;
    col::closestParamsSegmentSegment(a0, a1, b0, b1, s, t);
    REQUIRE(s >= 0.0f);
    REQUIRE(s <= 1.0f);
    REQUIRE(t >= 0.0f);
    REQUIRE(t <= 1.0f);
    const float distance = col::length(col::lerp(b0, b1, t) - col::lerp(a0, a1, s));
    INFO("trial " << trial);
    CHECK(distance <= sampledSegmentDistance(a0, a1, b0, b1) + 1.0e-4f);
    CHECK(distance >= sampledSegmentDistance(a0, a1, b0, b1) - 2.0e-2f);
  }
  // Point on segment.
  CHECK(col::closestParamOnSegment({0.0f, 0.0f}, {2.0f, 0.0f}, {0.5f, 3.0f}) == Approx(0.25f));
  CHECK(col::closestParamOnSegment({0.0f, 0.0f}, {2.0f, 0.0f}, {-1.0f, 0.0f}) == 0.0f);
  CHECK(col::closestParamOnSegment({0.0f, 0.0f}, {2.0f, 0.0f}, {9.0f, 0.0f}) == 1.0f);
}

TEST_CASE("collision 5: the spatial-hash broad phase finds exactly the brute-force pairs",
          "[collision][engine][part][gate1]") {
  std::mt19937 rng(7);
  std::uniform_real_distribution<float> pos(-12.0f, 12.0f);
  std::uniform_real_distribution<float> move(-1.5f, 1.5f);
  for (int trial = 0; trial < 40; ++trial) {
    std::vector<col::Collider> colliders;
    for (std::uint32_t i = 0; i < 240; ++i) {
      const col::Vec2 start{pos(rng), pos(rng)};
      const float speed = static_cast<float>(trial % 4);  // static .. fast
      const col::Vec2 end{start.x + move(rng) * speed, start.z + move(rng) * speed};
      if (i % 10 == 9) {
        const col::Vec2 tail{start.x + move(rng), start.z + move(rng)};
        colliders.push_back(col::Collider::capsule(start, tail, end, tail, 0.06f, i / 4));
      } else {
        colliders.push_back(col::Collider::circle(start, end, 0.6f, i / 4, i));
      }
    }
    if (trial == 3) {
      // One very fast mover: its swept box covers more cells than kMaxCellsPerBox.
      colliders[0] = col::Collider::circle({-60.0f, -60.0f}, {60.0f, 60.0f}, 0.6f, 999, 0);
    }
    std::vector<col::Aabb> boxes;
    for (const col::Collider& c : colliders) {
      boxes.push_back(col::sweptBounds(c));
    }
    col::SpatialHashScratch hash;
    std::vector<std::pair<std::uint32_t, std::uint32_t>> brute;
    col::findOverlappingPairs(std::span<const col::Aabb>(boxes), 1.2f, hash);
    col::findOverlappingPairsBruteForce(std::span<const col::Aabb>(boxes), brute);
    INFO("trial " << trial);
    REQUIRE(!brute.empty());
    CHECK(hash.pairs == brute);  // same pairs, same (sorted) order, each once
    if (trial == 3) {
      CHECK(hash.oversize.size() == 1);
    }

    // The full collector (broad + filter + continuous narrow phase) against every pair.
    col::ContactScratch scratch;
    col::CollectParams params;
    params.cellSize = 1.2f;
    col::collectContacts(std::span<const col::Collider>(colliders), col::DifferentBodies{},
                         params, scratch);
    std::vector<col::Contact> reference;
    col::collectContactsBruteForce(std::span<const col::Collider>(colliders),
                                   col::DifferentBodies{}, col::Detection::Continuous, reference);
    REQUIRE(scratch.contacts.size() == reference.size());
    for (std::size_t k = 0; k < reference.size(); ++k) {
      CHECK(scratch.contacts[k].a == reference[k].a);
      CHECK(scratch.contacts[k].b == reference[k].b);
      CHECK(scratch.contacts[k].toi == reference[k].toi);
    }
  }
}

TEST_CASE("collision 6: a fast cell that would tunnel through another in one tick is caught",
          "[collision][engine][part][gate1]") {
  // Cell b crosses a's whole disc within one step: 5 world units, centre line through a.
  const col::Collider a = col::Collider::circle({0.0f, 0.0f}, {0.0f, 0.0f}, 0.6f, 0, 1);
  const col::Collider b = col::Collider::circle({-2.5f, 0.1f}, {2.5f, 0.1f}, 0.6f, 1, 2);
  col::Contact discrete;
  CHECK_FALSE(col::intersectAtEnd(a, b, discrete));  // end pose alone: clear, tunnelled
  col::Contact swept;
  REQUIRE(col::intersectSwept(a, b, swept));
  // |(-2.5 + 5t, 0.1)| = 1.2 at t = (2.5 - sqrt(1.44 - 0.01)) / 5.
  CHECK(swept.toi == Approx((2.5f - std::sqrt(1.43f)) / 5.0f).epsilon(1e-4));
  CHECK(swept.toi == Approx(sampledToi(a, b)).margin(1e-3));
  CHECK(swept.normal.x < -0.99f);  // b met a from -X
  CHECK(swept.depth > 1.2f);       // at the end it is far through along that normal

  // Resolving along the contact normal puts b back on the side it came from.
  Point pa{0.0f, 0.0f};
  Point pb{2.5f, 0.1f};
  REQUIRE(col::projectAlongNormal(pa, pb, 0.0f, 1.0f, swept.normal, 1.2f));
  CHECK(pb.worldX < 0.0f);
  CHECK(std::hypot(pb.worldX - pa.worldX, pb.worldZ - pa.worldZ) >= 1.2f - 1e-4f);

  SECTION("a near miss is not a contact") {
    const col::Collider pass = col::Collider::circle({-2.5f, 1.3f}, {2.5f, 1.3f}, 0.6f, 1, 2);
    col::Contact none;
    CHECK_FALSE(col::intersectSwept(a, pass, none));
  }
  SECTION("moving apart from contact is reported at toi 0 (they touch at the start)") {
    const col::Collider apart = col::Collider::circle({1.0f, 0.0f}, {3.0f, 0.0f}, 0.6f, 1, 2);
    col::Contact c;
    REQUIRE(col::intersectSwept(a, apart, c));
    CHECK(c.toi == 0.0f);
    CHECK(c.depth < 0.0f);  // nothing to correct at the end
  }
}

TEST_CASE("collision 7: two circles swapping sides in one tick", "[collision][engine][part][gate1]") {
  const col::Collider a = col::Collider::circle({0.0f, 0.0f}, {2.0f, 0.0f}, 0.6f, 0, 1);
  const col::Collider b = col::Collider::circle({2.0f, 0.0f}, {0.0f, 0.0f}, 0.6f, 1, 2);
  col::Contact discrete;
  CHECK_FALSE(col::intersectAtEnd(a, b, discrete));  // swapped and apart: invisible at the end
  col::Contact c;
  REQUIRE(col::intersectSwept(a, b, c));
  CHECK(c.toi == Approx(0.2f));   // gap 0.8 closed at relative speed 4
  CHECK(c.normal.x == Approx(1.0f));  // b was on +X of a
  CHECK(c.depth == Approx(3.2f));     // 1.2 - dot(b_end - a_end, +X) = 1.2 + 2
  Point pa{2.0f, 0.0f};
  Point pb{0.0f, 0.0f};
  REQUIRE(col::projectAlongNormal(pa, pb, 1.0f, 1.0f, c.normal, 1.2f));
  CHECK(pb.worldX - pa.worldX == Approx(1.2f));  // b back on +X, a diameter away
  CHECK(pa.worldX + pb.worldX == Approx(2.0f));  // equal weights: the midpoint stays
}

TEST_CASE("collision 8: continuous capsule pairs (conservative advancement)",
          "[collision][engine][part][gate1]") {
  SECTION("a cell crossing a static bone") {
    const col::Collider bone =
        col::Collider::capsule({0.0f, -1.0f}, {0.0f, 1.0f}, {0.0f, -1.0f}, {0.0f, 1.0f}, 0.06f, 0);
    const col::Collider cell = col::Collider::circle({-2.0f, 0.3f}, {2.0f, 0.3f}, 0.6f, 1);
    col::Contact discrete;
    CHECK_FALSE(col::intersectAtEnd(bone, cell, discrete));
    col::Contact c;
    REQUIRE(col::intersectSwept(bone, cell, c));
    CHECK(c.toi == Approx(sampledToi(bone, cell)).margin(1e-3));
    CHECK(c.toi == Approx((2.0f - 0.66f) / 4.0f).margin(1e-3));
    CHECK(c.paramA == Approx(0.65f).margin(1e-3));  // z = 0.3 on [-1, 1]
    CHECK(c.normal.x < -0.99f);
  }
  SECTION("a swinging bone sweeping through a cell") {
    // The bone turns about its first end through 90 degrees; its far end passes the cell.
    const col::Collider bone =
        col::Collider::capsule({0.0f, 0.0f}, {0.0f, 4.0f}, {0.0f, 0.0f}, {4.0f, 0.0f}, 0.06f, 0);
    const col::Collider cell = col::Collider::circle({2.0f, 2.0f}, {2.0f, 2.0f}, 0.6f, 1);
    col::Contact c;
    REQUIRE(col::intersectSwept(bone, cell, c));
    CHECK(c.toi == Approx(sampledToi(bone, cell)).margin(2e-3));
  }
  SECTION("two bones crossing in one step") {
    const col::Collider a =
        col::Collider::capsule({0.0f, 0.0f}, {2.0f, 0.0f}, {0.0f, 0.0f}, {2.0f, 0.0f}, 0.06f, 0);
    const col::Collider b =
        col::Collider::capsule({1.0f, 1.0f}, {1.0f, 2.0f}, {1.0f, -2.0f}, {1.0f, -1.0f}, 0.06f, 1);
    col::Contact discrete;
    CHECK_FALSE(col::intersectAtEnd(a, b, discrete));
    col::Contact c;
    REQUIRE(col::intersectSwept(a, b, c));
    CHECK(c.toi == Approx(sampledToi(a, b)).margin(1e-3));
    CHECK(c.normal.z > 0.99f);  // b came from +Z
  }
  SECTION("no contact when the paths never meet") {
    const col::Collider a =
        col::Collider::capsule({0.0f, 0.0f}, {2.0f, 0.0f}, {0.0f, 1.0f}, {2.0f, 1.0f}, 0.06f, 0);
    const col::Collider cell = col::Collider::circle({5.0f, 0.0f}, {5.0f, 3.0f}, 0.6f, 1);
    col::Contact c;
    CHECK_FALSE(col::intersectSwept(a, cell, c));
  }
}

TEST_CASE("collision 9: resolution helpers respect pins and weights", "[collision][engine][part][gate1]") {
  SECTION("min distance: a pinned point does not move") {
    Point a{0.0f, 0.0f};
    Point b{0.5f, 0.0f};
    REQUIRE(col::projectMinDistance(a, b, 0.0f, 1.0f, 1.2f));
    CHECK(a.worldX == 0.0f);
    CHECK(b.worldX == Approx(1.2f));
    CHECK_FALSE(col::projectMinDistance(a, b, 0.0f, 1.0f, 1.2f));  // already apart
  }
  SECTION("two pinned points: nothing moves") {
    Point a{0.0f, 0.0f};
    Point b{0.5f, 0.0f};
    CHECK_FALSE(col::projectMinDistance(a, b, 0.0f, 0.0f, 1.2f));
    CHECK_FALSE(col::projectAlongNormal(a, b, 0.0f, 0.0f, {1.0f, 0.0f}, 1.2f));
  }
  SECTION("capsule side: the correction splits over its ends by where the contact is") {
    Point end0{0.0f, 0.0f};
    Point end1{2.0f, 0.0f};
    Point cell{0.5f, 0.3f};
    col::ContactSide<Point> bone = col::ContactSide<Point>::capsule(end0, end1, 0.25f, 1.0f, 1.0f);
    col::ContactSide<Point> circle = col::ContactSide<Point>::circle(cell, 1.0f);
    REQUIRE(col::projectContactSides(bone, circle, {0.0f, 1.0f}, 0.66f));
    // The material points end 0.66 apart along +Z.
    CHECK(circle.materialPoint().z - bone.materialPoint().z == Approx(0.66f));
    // The near end takes three times the far end's share (bary 0.75 vs 0.25).
    CHECK(end0.worldZ == Approx(3.0f * end1.worldZ));
    CHECK(end0.worldZ < 0.0f);
    CHECK(cell.worldZ > 0.3f);
  }
  SECTION("capsule side with a pinned end: the other end and the cell take it all") {
    Point end0{0.0f, 0.0f};
    Point end1{2.0f, 0.0f};
    Point cell{1.0f, 0.3f};
    col::ContactSide<Point> bone = col::ContactSide<Point>::capsule(end0, end1, 0.5f, 0.0f, 1.0f);
    col::ContactSide<Point> circle = col::ContactSide<Point>::circle(cell, 1.0f);
    REQUIRE(col::projectContactSides(bone, circle, {0.0f, 1.0f}, 0.66f));
    CHECK(end0.worldZ == 0.0f);
    CHECK(circle.materialPoint().z - bone.materialPoint().z == Approx(0.66f));
  }
  SECTION("two circles: projectContactSides equals projectAlongNormal") {
    Point a1{0.0f, 0.0f};
    Point b1{0.3f, 0.4f};
    Point a2 = a1;
    Point b2 = b1;
    col::ContactSide<Point> sa = col::ContactSide<Point>::circle(a1, 1.0f);
    col::ContactSide<Point> sb = col::ContactSide<Point>::circle(b1, 0.5f);
    col::projectContactSides(sa, sb, {0.6f, 0.8f}, 1.2f);
    col::projectAlongNormal(a2, b2, 1.0f, 0.5f, {0.6f, 0.8f}, 1.2f);
    CHECK(a1.worldX == Approx(a2.worldX));
    CHECK(a1.worldZ == Approx(a2.worldZ));
    CHECK(b1.worldX == Approx(b2.worldX));
    CHECK(b1.worldZ == Approx(b2.worldZ));
  }
}

TEST_CASE("collision 10: two bodies driven through each other in one step, rigid response",
          "[collision][engine][part][gate1]") {
  // Body 0: a row of four cells along Z at x = 0. Body 1: the same at x = 3, driven to x = -3 in
  // one step (through body 0). Contacts move bodies as wholes.
  auto run = [](col::Detection detection, std::vector<Point>& points) {
    points.clear();
    std::vector<col::Collider> colliders;
    for (int i = 0; i < 4; ++i) {
      const float z = 1.25f * static_cast<float>(i);
      points.push_back({0.0f, z});
      colliders.push_back(col::Collider::circle({0.0f, z}, {0.0f, z}, 0.6f, 0, i));
    }
    for (int i = 0; i < 4; ++i) {
      const float z = 1.25f * static_cast<float>(i) + 0.3f;
      points.push_back({-3.0f, z});
      colliders.push_back(col::Collider::circle({3.0f, z}, {-3.0f, z}, 0.6f, 1, 4 + i));
    }
    std::vector<Point*> refs;
    for (Point& p : points) {
      refs.push_back(&p);
    }
    col::ContactScratch scratch;
    col::RigidBodyScratch rigid;
    col::CollectParams params;
    params.detection = detection;
    params.cellSize = 1.2f;
    for (int iteration = 0; iteration < 16; ++iteration) {
      for (std::size_t i = 0; i < colliders.size(); ++i) {
        colliders[i].p0 = colliders[i].p1 = {points[i].worldX, points[i].worldZ};
      }
      if (col::collectContacts(std::span<const col::Collider>(colliders),
                               col::DifferentBodies{}, params, scratch) == 0 ||
          col::projectContactsRigidBodies(std::span<Point* const>(refs),
                                          std::span<const col::Collider>(colliders),
                                          std::span<const col::Contact>(scratch.contacts),
                                          rigid) == 0) {
        break;
      }
    }
  };
  std::vector<Point> points;
  run(col::Detection::Discrete, points);
  // End pose only: body 1 is simply through, on the far side (nothing to resolve).
  CHECK(points[4].worldX < 0.0f);

  run(col::Detection::Continuous, points);
  // Swept: body 1 stops against body 0 on the side it came from, a diameter clear; body 0 is
  // shoved back by the same contact (equal masses), and neither changes shape.
  float minCross = 1.0e30f;
  for (int i = 0; i < 4; ++i) {
    for (int j = 4; j < 8; ++j) {
      minCross = std::min(minCross, std::hypot(points[j].worldX - points[i].worldX,
                                               points[j].worldZ - points[i].worldZ));
    }
  }
  CHECK(minCross >= 1.2f - 1e-3f);
  for (int j = 4; j < 8; ++j) {
    CHECK(points[j].worldX > points[0].worldX);
  }
  for (int i = 1; i < 4; ++i) {
    CHECK(points[i].worldX == Approx(points[0].worldX));
    CHECK(points[4 + i].worldX == Approx(points[4].worldX));
  }
}

TEST_CASE("collision 11: a capsule contact never moves a point by more than the overlap (D217)",
          "[collision][engine][part][gate1]") {
  // A bone capsule 0 -> 2 along X, a cell pressed into it from +Z at x = 2t (contact parameter t)
  // by 0.2. Held = weight 0. Before D217 the free end moved correction / t when both the near end
  // and the cell were held (the shore fling).
  const float overlap = 0.2f;
  for (const float t : {0.1f, 0.01f, 0.002f, 0.0f}) {
    SECTION("held near end, held cell, t = " + std::to_string(t)) {
      Point end0{0.0f, 0.0f};
      Point end1{2.0f, 0.0f};
      Point cell{2.0f * t, 0.66f - overlap};
      col::ContactSide<Point> bone = col::ContactSide<Point>::capsule(end0, end1, t, 0.0f, 1.0f);
      col::ContactSide<Point> circle = col::ContactSide<Point>::circle(cell, 0.0f);
      col::projectContactSides(bone, circle, {0.0f, 1.0f}, 0.66f);
      CHECK(end0.worldX == 0.0f);
      CHECK(end0.worldZ == 0.0f);
      CHECK(cell.worldX == Approx(2.0f * t));
      CHECK(cell.worldZ == Approx(0.66f - overlap));
      // The free end moves at most the overlap (it turns the bone about the held end); what that
      // cannot resolve is left.
      CHECK(std::abs(end1.worldZ) <= overlap * (1.0f + 1.0e-6f));
      CHECK(end1.worldX == 2.0f);
      const float gap = circle.materialPoint().z - bone.materialPoint().z;
      CHECK(gap == Approx(0.66f - overlap + t * overlap).margin(1.0e-5f));
    }
    SECTION("held near end, free cell, t = " + std::to_string(t)) {
      Point end0{0.0f, 0.0f};
      Point end1{2.0f, 0.0f};
      Point cell{2.0f * t, 0.66f - overlap};
      col::ContactSide<Point> bone = col::ContactSide<Point>::capsule(end0, end1, t, 0.0f, 1.0f);
      col::ContactSide<Point> circle = col::ContactSide<Point>::circle(cell, 1.0f);
      REQUIRE(col::projectContactSides(bone, circle, {0.0f, 1.0f}, 0.66f));
      CHECK(end0.worldZ == 0.0f);
      // The cell takes what the lever cannot: resolved, nothing moved by more than the overlap.
      CHECK(circle.materialPoint().z - bone.materialPoint().z == Approx(0.66f));
      CHECK(std::abs(end1.worldZ) <= overlap * (1.0f + 1.0e-6f));
      CHECK(std::abs(cell.worldZ - (0.66f - overlap)) <= overlap * (1.0f + 1.0e-6f));
    }
  }
  SECTION("held near end, a light cell: the cell takes what the free end cannot") {
    // Free end weight 4, cell 0.25: the unbounded share would move the free end 0.4 / 0.2.
    Point end0{0.0f, 0.0f};
    Point end1{2.0f, 0.0f};
    Point cell{0.5f, 0.66f - overlap};
    col::ContactSide<Point> bone = col::ContactSide<Point>::capsule(end0, end1, 0.25f, 0.0f, 4.0f);
    col::ContactSide<Point> circle = col::ContactSide<Point>::circle(cell, 0.25f);
    REQUIRE(col::projectContactSides(bone, circle, {0.0f, 1.0f}, 0.66f));
    CHECK(end1.worldZ == Approx(-overlap));
    CHECK(cell.worldZ == Approx(0.66f - overlap + 0.75f * overlap));
    CHECK(circle.materialPoint().z - bone.materialPoint().z == Approx(0.66f));
  }
  SECTION("two free ends against a held cell: the bone translates, no end past the overlap") {
    // Unbounded: the near end would move 0.7 / 0.58 = 1.21 x the overlap.
    Point end0{0.0f, 0.0f};
    Point end1{2.0f, 0.0f};
    Point cell{0.6f, 0.66f - overlap};
    col::ContactSide<Point> bone = col::ContactSide<Point>::capsule(end0, end1, 0.3f, 1.0f, 1.0f);
    col::ContactSide<Point> circle = col::ContactSide<Point>::circle(cell, 0.0f);
    REQUIRE(col::projectContactSides(bone, circle, {0.0f, 1.0f}, 0.66f));
    CHECK(end0.worldZ == Approx(-overlap));
    CHECK(end1.worldZ == Approx(-overlap));
    CHECK(circle.materialPoint().z - bone.materialPoint().z == Approx(0.66f));
  }
  SECTION("no cap binds: the unbounded projection, unchanged") {
    Point end0{0.0f, 0.0f};
    Point end1{2.0f, 0.0f};
    Point cell{0.5f, 0.66f - overlap};
    col::ContactSide<Point> bone = col::ContactSide<Point>::capsule(end0, end1, 0.25f, 1.0f, 1.0f);
    col::ContactSide<Point> circle = col::ContactSide<Point>::circle(cell, 1.0f);
    REQUIRE(col::projectContactSides(bone, circle, {0.0f, 1.0f}, 0.66f));
    const float lambda = overlap / (0.75f * 0.75f + 0.25f * 0.25f + 1.0f);
    CHECK(end0.worldZ == Approx(-lambda * 0.75f));
    CHECK(end1.worldZ == Approx(-lambda * 0.25f));
    CHECK(cell.worldZ == Approx(0.66f - overlap + lambda));
  }
}
