#pragma once

// World physics: which bodies collide (2026-11-26, approved by Paul,
// collision-and-axon-bones-v1). Detection is engine::core::collision; these are the sim's
// response rules, given to the engine as a pair filter.
//
// Colliders:
//   cell  a circle of radius cellColliderRadius(cellSize) = half the world cell size (0.6): two
//         cells may not sit closer than one cell diameter, centre to centre. Energon is food,
//         not a collider.
//   bone  a capsule of radius kBoneColliderRadius around the segment between its two cells
//         (2026-11-26, step 2: every axon is a bone, sim/AxonBones.hpp). One capsule per pair
//         of cells joined by bones (it stands for every bone on that pair: twins and reverse
//         axons overlap exactly), the tree's edges and the loop-closing ones alike (every bone
//         is held, D79, 2026-11-27), and one per bone with a free tip (no cell at its open end;
//         keyB = 0).
//
// Rules:
//   between organisms: everything is solid (cell-cell, bone-cell, bone-bone);
//   within one organism: bones never touch each other (D80, 2026-11-27: the body's fibre
//   bundles are a layered sheet, so crossing bundles pass over each other, as the gen-0 kite's
//   two diagonals do at its centre); a bone does not touch its own end cells, and a free-tipped
//   bone touches nothing of its own body (D55); everything else is solid (cell-cell included,
//   bonded neighbours too, and a bone against every other cell of its body).

#include "engine/core/collision/Collider.hpp"
#include "engine/core/collision/Contacts.hpp"

#include <cstdint>

namespace evolab {

enum class ColliderClass : std::uint8_t { Cell = 0, Bone = 1 };

// Cross-body pass sub-steps (engineering, not physics): a cell moves at most this many radii
// per sub-step, so no cell can pass another within one; and at most this many sub-steps per
// tick (beyond 32 radii, 19.2 world units of travel in one tick, a sub-step grows past half a
// radius; gen-0 campers move about 0.03 a tick, a tumbling tail up to about 3).
inline constexpr float kSubstepTravelRadii = 0.5f;
inline constexpr int kMaxCrossBodySubsteps = 64;

// Shapes closer than the sum of their radii plus this are touching, for a test made after the
// exclusion has run (the dock pass): a projection ends exactly on contact, give or take float
// rounding. Engineering tolerance (world units), not physics.
inline constexpr float kContactTouchTolerance = 1.0e-3f;

// Cell collider radius: half a cell diameter, the diameter being the world cell size.
inline constexpr float cellColliderRadius(float cellSize) { return 0.5f * cellSize; }

// Collider conventions: body = the organism (index or id); a cell's keyA = keyB = its node id;
// a bone's keyA / keyB = its two end node ids; layer = ColliderClass.
inline bool collidersRespond(const engine::core::collision::Collider& a,
                             const engine::core::collision::Collider& b) {
  if (a.body != b.body) {
    return true;
  }
  const bool aBone = a.layer == static_cast<std::uint8_t>(ColliderClass::Bone);
  const bool bBone = b.layer == static_cast<std::uint8_t>(ColliderClass::Bone);
  if (!aBone && !bBone) {
    return true;
  }
  // Key 0 is no cell (a bone's free tip): it is shared with nothing.
  const auto shares = [](std::uint32_t key, const engine::core::collision::Collider& c) {
    return key != 0 && (key == c.keyA || key == c.keyB);
  };
  // A free-tipped bone (a dangling axon, keyB = 0) touches nothing of its own body (D55,
  // 2026-11-26). PROVISIONAL: Paul deferred this rule on 2026-11-27 to the contraction and
  // geometry work; it is left unchanged until then. It is the wire a loop-closing bone was, with its far
  // cell gone: a long-range axon (the gen-0 torpedo's M-C, M-A, P-A) dangles rigid at its bind
  // direction straight through the cells and bones between its ends, where its loop-closing bone
  // had no collider either. Solid against them, every deletion jammed the body (bones off by up
  // to 3.3 world units for 20 ticks in the seed-42 still tank). It stays solid against other
  // bodies, and other bodies' cells can dock on its tip.
  if ((aBone && a.keyB == 0) || (bBone && b.keyB == 0)) {
    return false;
  }
  // Bones of one body pass over each other (D80).
  if (aBone && bBone) {
    return false;
  }
  const auto& bone = aBone ? a : b;
  const auto& cell = aBone ? b : a;
  return !shares(cell.keyA, bone);
}

// The rules as an engine pair filter (for a body's own step).
class OrganismCollisionFilter final : public engine::core::collision::PairFilter {
 public:
  bool responds(const engine::core::collision::Collider& a,
                const engine::core::collision::Collider& b) const override {
    return collidersRespond(a, b);
  }
};

inline const OrganismCollisionFilter& organismCollisionFilter() {
  static const OrganismCollisionFilter filter;
  return filter;
}

// The cross-body pass: pairs of one organism are its own step's, so only pairs of different
// organisms, by the same rules.
struct CrossOrganismCollisionFilter {
  bool operator()(const engine::core::collision::Collider& a,
                  const engine::core::collision::Collider& b) const {
    return a.body != b.body && collidersRespond(a, b);
  }
};

}  // namespace evolab
