#pragma once

// engine::core::collision — a static boundary given as a grid of square cells, each solid or
// free, held as a signed distance field, and a swept circle query against it. Standard library
// only.
//
// The field is exact to the squares: the distance from a point to the solid set is the distance
// to the nearest solid square (point-to-box), found among the nearest solid squares of the
// point's cell and its eight neighbours (a feature transform, Felzenszwalb & Huttenlocher 2012,
// run on the cell centres). Inside the solid set the distance is negative: minus the distance to
// the nearest free square. So the field is continuous, 0 on the boundary, and 1-Lipschitz up to
// the neighbourhood approximation of the nearest feature.
//
// The boundary only blocks. sweepCircle moves a circle along its own move and stops it where it
// would go deeper into the solid than it started (sliding the rest of the move along the
// boundary); it never moves a circle anywhere its own move did not take it. A circle that starts
// overlapping the solid (the boundary moved over it) is left where it is unless it moves.
//
// Every query terminates, whatever its input (2026-11-28). A non-finite point or move is the
// caller's bug: it is asserted in a debug build; in a release build distance() and sample()
// answer an infinity (the sign of the grid's first cell) with normal +X, and sweepCircle returns
// the move as it was, unblocked. Nothing recurses (sample's boundary fallback differences
// distance(), which is direct), and the sweep always advances.

#include "engine/core/collision/Geometry.hpp"

#include <cstdint>
#include <span>
#include <vector>

namespace engine::core::collision {

class GridDistanceField {
 public:
  // Build from a mask of width x height square cells of side cellSize, row-major (index
  // z * width + x), nonzero = solid. Cell (x, z) covers [originX + x * cellSize, originX +
  // (x + 1) * cellSize) x [originZ + z * cellSize, originZ + (z + 1) * cellSize). Points outside
  // the grid are measured against the grid's squares (the outside is neither solid nor free).
  void build(int width, int height, float originX, float originZ, float cellSize,
             std::span<const std::uint8_t> solid);

  // build only when the mask (or the grid) differs from the one the field holds; true if it
  // rebuilt.
  bool update(int width, int height, float originX, float originZ, float cellSize,
              std::span<const std::uint8_t> solid);

  bool valid() const { return width_ > 0 && height_ > 0 && cellSize_ > 0.0f; }
  bool hasSolid() const { return hasSolid_; }
  int width() const { return width_; }
  int height() const { return height_; }
  float cellSize() const { return cellSize_; }
  std::span<const std::uint8_t> mask() const { return mask_; }

  // Whether the cell holding p (clamped into the grid) is solid.
  bool solidAt(Vec2 p) const;

  // Signed distance from p to the boundary: > 0 in free space, < 0 inside the solid set.
  // No solid cell: +infinity. No free cell: -infinity.
  float distance(Vec2 p) const;

  struct Sample {
    float distance = 0.0f;
    // Unit direction of steepest increase (away from the solid), from the nearest feature.
    Vec2 normal{1.0f, 0.0f};
  };
  Sample sample(Vec2 p) const;

 private:
  int cellIndexOf(Vec2 p, int& x, int& z) const;
  // Distance from p to the nearest square of the class the features index (solid or free),
  // over the features stored for p's cell and its eight neighbours; writes the closest point.
  float nearestFeatureDistance(const std::vector<int>& features, int cx, int cz, Vec2 p,
                               Vec2& closest) const;
  void featureTransform(bool featureIsSolid, std::vector<int>& out) const;

  int width_ = 0;
  int height_ = 0;
  float originX_ = 0.0f;
  float originZ_ = 0.0f;
  float cellSize_ = 0.0f;
  bool hasSolid_ = false;
  bool hasFree_ = false;
  std::vector<std::uint8_t> mask_;
  // Per cell: the index of the nearest solid cell, and of the nearest free cell (by centre); -1
  // when there is none.
  std::vector<int> nearestSolid_;
  std::vector<int> nearestFree_;
};

struct FieldSweepParams {
  // The circle's radius: its clearance is distance(centre) - radius.
  float radius = 0.0f;
  // Numerical resolution of the sweep (not physics): the longest step taken where the clearance
  // does not already prove the path clear. A dip into the solid shallower than half of it,
  // between two clear samples, can go unseen; a passage through the solid cannot. <= 0: a
  // quarter of the radius (or of the grid cell when the radius is 0).
  float step = 0.0f;
  // Numerical tolerance (not physics): a clearance this far below the allowed floor still counts
  // as touching, so a circle can slide along the boundary it rests on; what is left below the
  // floor at the end of the move is taken back along the normal.
  float tolerance = 1.0e-4f;
  // How many times the remainder of a stopped move slides along the boundary.
  int maxSlides = 2;
};

struct FieldSweep {
  Vec2 end;                    // where the circle ends its move
  bool blocked = false;        // the move was stopped (and slid) at least once
  Vec2 normal{1.0f, 0.0f};     // the boundary normal (away from the solid) at the first stop
  float fraction = 1.0f;       // the share of the move made before the first stop (1 = none)
  float startClearance = 0.0f; // distance(start) - radius
};

// Move a circle from start toward end against the field. The circle may not end its move, nor
// pass on the way, deeper into the solid than it started: its clearance may not drop below
// min(clearance at start, 0). Where it would, it stops on that level; the rest of the move loses
// its component into the solid and is swept again (sliding), up to maxSlides times. The result
// is never farther from start than end is, and with start == end it is start.
FieldSweep sweepCircle(const GridDistanceField& field, Vec2 start, Vec2 end,
                       const FieldSweepParams& params);

}  // namespace engine::core::collision
