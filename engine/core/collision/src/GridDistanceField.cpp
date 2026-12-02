#include "engine/core/collision/GridDistanceField.hpp"

#include <algorithm>
#include <cassert>
#include <cmath>
#include <limits>

namespace engine::core::collision {

namespace {

constexpr float kInfinity = std::numeric_limits<float>::infinity();

bool finite(Vec2 p) { return std::isfinite(p.x) && std::isfinite(p.z); }

}  // namespace

void GridDistanceField::build(int width, int height, float originX, float originZ,
                              float cellSize, std::span<const std::uint8_t> solid) {
  width_ = std::max(0, width);
  height_ = std::max(0, height);
  originX_ = originX;
  originZ_ = originZ;
  cellSize_ = cellSize;
  const std::size_t count = static_cast<std::size_t>(width_) * static_cast<std::size_t>(height_);
  mask_.assign(count, 0u);
  hasSolid_ = false;
  hasFree_ = false;
  for (std::size_t i = 0; i < count && i < solid.size(); ++i) {
    mask_[i] = solid[i] != 0u ? 1u : 0u;
  }
  for (std::uint8_t m : mask_) {
    hasSolid_ = hasSolid_ || m != 0u;
    hasFree_ = hasFree_ || m == 0u;
  }
  featureTransform(true, nearestSolid_);
  featureTransform(false, nearestFree_);
}

bool GridDistanceField::update(int width, int height, float originX, float originZ,
                               float cellSize, std::span<const std::uint8_t> solid) {
  const std::size_t count = static_cast<std::size_t>(std::max(0, width)) *
                            static_cast<std::size_t>(std::max(0, height));
  bool same = width == width_ && height == height_ && originX == originX_ &&
              originZ == originZ_ && cellSize == cellSize_ && solid.size() >= count &&
              mask_.size() == count;
  for (std::size_t i = 0; same && i < count; ++i) {
    same = (solid[i] != 0u ? 1u : 0u) == mask_[i];
  }
  if (same) {
    return false;
  }
  build(width, height, originX, originZ, cellSize, solid);
  return true;
}

// Nearest feature cell (by centre, Euclidean) for every cell: a row pass (nearest feature column
// in the row) and a column pass over the lower envelope of parabolas (Felzenszwalb & Huttenlocher
// 2012), carrying the argmin.
void GridDistanceField::featureTransform(bool featureIsSolid, std::vector<int>& out) const {
  const int w = width_;
  const int h = height_;
  out.assign(static_cast<std::size_t>(w) * static_cast<std::size_t>(h), -1);
  if (w <= 0 || h <= 0) {
    return;
  }
  const auto isFeature = [&](int x, int z) {
    return (mask_[static_cast<std::size_t>(z) * static_cast<std::size_t>(w) +
                  static_cast<std::size_t>(x)] != 0u) == featureIsSolid;
  };
  std::vector<int> rowFeature(static_cast<std::size_t>(w) * static_cast<std::size_t>(h), -1);
  for (int z = 0; z < h; ++z) {
    int* row = rowFeature.data() + static_cast<std::size_t>(z) * static_cast<std::size_t>(w);
    int last = -1;
    for (int x = 0; x < w; ++x) {
      if (isFeature(x, z)) {
        last = x;
      }
      row[x] = last;
    }
    last = -1;
    for (int x = w - 1; x >= 0; --x) {
      if (isFeature(x, z)) {
        last = x;
      }
      if (last >= 0 && (row[x] < 0 || last - x < x - row[x])) {
        row[x] = last;
      }
    }
  }
  std::vector<double> f(static_cast<std::size_t>(h));
  std::vector<int> v(static_cast<std::size_t>(h));
  std::vector<double> bound(static_cast<std::size_t>(h) + 1);
  for (int x = 0; x < w; ++x) {
    for (int z = 0; z < h; ++z) {
      const int fx = rowFeature[static_cast<std::size_t>(z) * static_cast<std::size_t>(w) +
                                static_cast<std::size_t>(x)];
      f[static_cast<std::size_t>(z)] =
          fx < 0 ? -1.0 : static_cast<double>(x - fx) * static_cast<double>(x - fx);
    }
    int k = -1;
    for (int q = 0; q < h; ++q) {
      const double fq = f[static_cast<std::size_t>(q)];
      if (fq < 0.0) {
        continue;
      }
      double s = -std::numeric_limits<double>::infinity();
      while (k >= 0) {
        const int vk = v[static_cast<std::size_t>(k)];
        s = ((fq + static_cast<double>(q) * q) -
             (f[static_cast<std::size_t>(vk)] + static_cast<double>(vk) * vk)) /
            (2.0 * static_cast<double>(q - vk));
        if (s <= bound[static_cast<std::size_t>(k)]) {
          --k;
          continue;
        }
        break;
      }
      ++k;
      v[static_cast<std::size_t>(k)] = q;
      bound[static_cast<std::size_t>(k)] =
          k == 0 ? -std::numeric_limits<double>::infinity() : s;
      bound[static_cast<std::size_t>(k) + 1] = std::numeric_limits<double>::infinity();
    }
    if (k < 0) {
      continue;
    }
    int j = 0;
    for (int q = 0; q < h; ++q) {
      while (bound[static_cast<std::size_t>(j) + 1] < static_cast<double>(q)) {
        ++j;
      }
      const int fz = v[static_cast<std::size_t>(j)];
      const int fx = rowFeature[static_cast<std::size_t>(fz) * static_cast<std::size_t>(w) +
                                static_cast<std::size_t>(x)];
      out[static_cast<std::size_t>(q) * static_cast<std::size_t>(w) +
          static_cast<std::size_t>(x)] = fz * w + fx;
    }
  }
}

int GridDistanceField::cellIndexOf(Vec2 p, int& x, int& z) const {
  // A non-finite point is the caller's bug (asserted in a debug build). In a release build it
  // takes the grid's first cell: converting NaN or infinity to int is undefined, and every query
  // must still answer and terminate (the nearest-feature search then finds no finite distance,
  // so the answer is an infinity whose sign is that cell's class).
  assert(finite(p) && "GridDistanceField: non-finite query point");
  if (!finite(p)) {
    x = 0;
    z = 0;
    return 0;
  }
  // Clamped in float first: a point far outside the grid must not overflow the conversion.
  const float fx = std::floor((p.x - originX_) / cellSize_);
  const float fz = std::floor((p.z - originZ_) / cellSize_);
  x = static_cast<int>(std::clamp(fx, 0.0f, static_cast<float>(width_ - 1)));
  z = static_cast<int>(std::clamp(fz, 0.0f, static_cast<float>(height_ - 1)));
  return z * width_ + x;
}

bool GridDistanceField::solidAt(Vec2 p) const {
  if (!valid()) {
    return false;
  }
  int x = 0;
  int z = 0;
  return mask_[static_cast<std::size_t>(cellIndexOf(p, x, z))] != 0u;
}

float GridDistanceField::nearestFeatureDistance(const std::vector<int>& features, int cx, int cz,
                                                Vec2 p, Vec2& closest) const {
  // Compared in double: two squares that meet at a corner can tie in float, and the one that
  // wins must be the one whose closest point gives the boundary's true normal.
  double bestSq = std::numeric_limits<double>::infinity();
  for (int dz = -1; dz <= 1; ++dz) {
    const int z = cz + dz;
    if (z < 0 || z >= height_) {
      continue;
    }
    for (int dx = -1; dx <= 1; ++dx) {
      const int x = cx + dx;
      if (x < 0 || x >= width_) {
        continue;
      }
      const int feature = features[static_cast<std::size_t>(z * width_ + x)];
      if (feature < 0) {
        continue;
      }
      const float minX = originX_ + static_cast<float>(feature % width_) * cellSize_;
      const float minZ = originZ_ + static_cast<float>(feature / width_) * cellSize_;
      const Vec2 q{std::clamp(p.x, minX, minX + cellSize_), std::clamp(p.z, minZ, minZ + cellSize_)};
      const double ex = static_cast<double>(p.x) - static_cast<double>(q.x);
      const double ez = static_cast<double>(p.z) - static_cast<double>(q.z);
      const double dSq = ex * ex + ez * ez;
      if (dSq < bestSq) {
        bestSq = dSq;
        closest = q;
      }
    }
  }
  return std::isfinite(bestSq) ? static_cast<float>(std::sqrt(bestSq)) : kInfinity;
}

// The signed distance alone (sample's, without its normal): sample's boundary fallback takes
// central differences of this, so it must not call sample (on a boundary edge both points of a
// difference are on the boundary too, and the two calls recursed into each other without end).
float GridDistanceField::distance(Vec2 p) const {
  if (!valid() || !hasSolid_) {
    return kInfinity;
  }
  if (!hasFree_) {
    return -kInfinity;
  }
  int cx = 0;
  int cz = 0;
  const bool inSolid = mask_[static_cast<std::size_t>(cellIndexOf(p, cx, cz))] != 0u;
  Vec2 closest = p;
  const float d =
      nearestFeatureDistance(inSolid ? nearestFree_ : nearestSolid_, cx, cz, p, closest);
  return inSolid ? -d : d;
}

GridDistanceField::Sample GridDistanceField::sample(Vec2 p) const {
  Sample out;
  if (!valid() || !hasSolid_) {
    out.distance = kInfinity;
    return out;
  }
  if (!hasFree_) {
    out.distance = -kInfinity;
    return out;
  }
  if (!finite(p)) {
    // A caller's bug (cellIndexOf asserts in a debug build): no direction to give. The distance
    // is distance()'s answer for the point, the normal the default +X; nothing recurses.
    out.distance = distance(p);
    return out;
  }
  int cx = 0;
  int cz = 0;
  const bool inSolid = mask_[static_cast<std::size_t>(cellIndexOf(p, cx, cz))] != 0u;
  Vec2 closest = p;
  const float d =
      nearestFeatureDistance(inSolid ? nearestFree_ : nearestSolid_, cx, cz, p, closest);
  out.distance = inSolid ? -d : d;
  const Vec2 away = inSolid ? closest - p : p - closest;
  const float len = length(away);
  if (len > 1.0e-6f) {
    out.normal = away * (1.0f / len);
    return out;
  }
  // On the boundary itself: the field's own central differences.
  const float h = cellSize_ * 1.0e-3f;
  Vec2 grad{distance({p.x + h, p.z}) - distance({p.x - h, p.z}),
            distance({p.x, p.z + h}) - distance({p.x, p.z - h})};
  const float glen = length(grad);
  if (glen > 1.0e-9f) {
    out.normal = grad * (1.0f / glen);
  }
  return out;
}

namespace {

struct Crossing {
  float t = 1.0f;
  bool hit = false;
};

}  // namespace

FieldSweep sweepCircle(const GridDistanceField& field, Vec2 start, Vec2 end,
                       const FieldSweepParams& params) {
  FieldSweep out;
  out.end = end;
  if (!field.valid() || !field.hasSolid()) {
    out.startClearance = kInfinity;
    return out;
  }
  // A non-finite start or end is the caller's bug (asserted in a debug build). In a release build
  // the move is returned as it was, unblocked: the field has no answer for it, and the caller's
  // own check is what reports it.
  assert(finite(start) && finite(end) && "sweepCircle: non-finite move");
  if (!finite(start) || !finite(end)) {
    out.startClearance = kInfinity;
    return out;
  }
  const float radius = std::max(0.0f, params.radius);
  const float startClearance = field.distance(start) - radius;
  out.startClearance = startClearance;
  if (!std::isfinite(startClearance)) {
    return out;  // all solid: no boundary to meet
  }
  const float floorClearance = std::min(startClearance, 0.0f);
  const float tolerance = std::max(0.0f, params.tolerance);
  const float step = params.step > 0.0f
                         ? params.step
                         : 0.25f * (radius > 0.0f ? radius : field.cellSize());
  const auto clearance = [&](Vec2 p) { return field.distance(p) - radius - floorClearance; };

  // The first point of [from, from + move] where the clearance drops below the floor: sphere
  // tracing (the field is 1-Lipschitz, so a clearance of c proves the next c of the path clear),
  // at least `step` at a time, then bisection between the last clear sample and the first that
  // is not.
  const auto firstCrossing = [&](Vec2 from, Vec2 move, float fromClearance) {
    Crossing crossing;
    const float len = length(move);
    if (len <= 0.0f || fromClearance >= len) {
      return crossing;
    }
    float t = 0.0f;
    float f = fromClearance;
    while (true) {
      float tn = std::min(1.0f, t + std::max(f, step) / len);
      if (!(tn > t)) {
        tn = std::nextafter(t, 2.0f);  // a step below float resolution of t: still advance
      }
      const float fn = clearance(from + move * tn);
      if (fn < -tolerance) {
        float lo = t;
        float hi = tn;
        for (int i = 0; i < 24; ++i) {
          const float mid = 0.5f * (lo + hi);
          if (clearance(from + move * mid) < -tolerance) {
            hi = mid;
          } else {
            lo = mid;
          }
        }
        crossing.t = lo;
        crossing.hit = true;
        return crossing;
      }
      if (tn >= 1.0f) {
        return crossing;
      }
      t = tn;
      f = fn;
    }
  };

  Vec2 pos = start;
  Vec2 move = end - start;
  float posClearance = startClearance - floorClearance;
  for (int slide = 0; slide <= std::max(0, params.maxSlides); ++slide) {
    if (lengthSq(move) <= 1.0e-18f) {
      break;
    }
    const Crossing crossing = firstCrossing(pos, move, posClearance);
    pos = pos + move * crossing.t;
    if (!crossing.hit) {
      break;
    }
    const Vec2 normal = field.sample(pos).normal;
    if (!out.blocked) {
      out.blocked = true;
      out.normal = normal;
      out.fraction = crossing.t;
    }
    if (slide == std::max(0, params.maxSlides)) {
      break;  // no slides left: the circle stays where it stopped
    }
    Vec2 rest = move * (1.0f - crossing.t);
    const float into = dot(rest, normal);
    if (into < 0.0f) {
      rest = rest - normal * into;
    }
    move = rest;
    posClearance = clearance(pos);
  }
  // A slide may end up to the tolerance below the floor (on a curved boundary, or by rounding):
  // take that last bit of its own move back along the normal, so a circle never creeps deeper
  // tick by tick. It only ever removes depth the move added.
  for (int i = 0; i < 2; ++i) {
    const float deficit = clearance(pos);
    if (!(deficit < 0.0f)) {
      break;
    }
    pos = pos + field.sample(pos).normal * (-deficit);
    out.blocked = true;
  }
  out.end = pos;
  return out;
}

}  // namespace engine::core::collision
