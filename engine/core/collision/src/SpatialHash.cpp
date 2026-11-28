#include "engine/core/collision/SpatialHash.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

namespace engine::core::collision {

namespace {

constexpr std::uint32_t kNoBox = std::numeric_limits<std::uint32_t>::max();

std::int32_t cellCoord(float v, float inverseCell) {
  return static_cast<std::int32_t>(std::floor(v * inverseCell));
}

std::uint32_t hashCell(std::int32_t cx, std::int32_t cz, std::uint32_t mask) {
  const std::uint32_t h = static_cast<std::uint32_t>(cx) * 73856093u ^
                          static_cast<std::uint32_t>(cz) * 19349663u;
  return h & mask;
}

struct CellRange {
  std::int32_t x0, z0, x1, z1;
  std::uint64_t count() const {
    return static_cast<std::uint64_t>(x1 - x0 + 1) * static_cast<std::uint64_t>(z1 - z0 + 1);
  }
};

bool finiteBox(const Aabb& box) {
  return std::isfinite(box.minX) && std::isfinite(box.minZ) && std::isfinite(box.maxX) &&
         std::isfinite(box.maxZ);
}

CellRange cellRange(const Aabb& box, float inverseCell) {
  return {cellCoord(box.minX, inverseCell), cellCoord(box.minZ, inverseCell),
          cellCoord(box.maxX, inverseCell), cellCoord(box.maxZ, inverseCell)};
}

}  // namespace

void findOverlappingPairsBruteForce(std::span<const Aabb> boxes,
                                    std::vector<std::pair<std::uint32_t, std::uint32_t>>& out) {
  out.clear();
  for (std::uint32_t i = 0; i < boxes.size(); ++i) {
    for (std::uint32_t j = i + 1; j < boxes.size(); ++j) {
      if (overlaps(boxes[i], boxes[j])) {
        out.emplace_back(i, j);
      }
    }
  }
}

std::size_t findOverlappingPairs(std::span<const Aabb> boxes, float cellSize,
                                 SpatialHashScratch& scratch) {
  scratch.pairs.clear();
  scratch.oversize.clear();
  const std::size_t n = boxes.size();
  if (n < 2) {
    return 0;
  }
  if (!(cellSize > 0.0f)) {
    double sum = 0.0;
    for (const Aabb& box : boxes) {
      sum += std::max(box.maxX - box.minX, box.maxZ - box.minZ);
    }
    cellSize = static_cast<float>(sum / static_cast<double>(n));
    if (!(cellSize > 1.0e-6f)) {
      cellSize = 1.0f;
    }
  }
  const float inverseCell = 1.0f / cellSize;

  std::uint32_t tableSize = 1;
  while (tableSize < 2 * n) {
    tableSize <<= 1;
  }
  const std::uint32_t mask = tableSize - 1;
  scratch.bucketStart.assign(static_cast<std::size_t>(tableSize) + 1, 0u);
  scratch.lastBoxInBucket.assign(tableSize, kNoBox);

  // Pass 1: count entries per bucket (a box enters a bucket once even if two of its cells hash
  // to it).
  std::size_t entryCount = 0;
  for (std::uint32_t i = 0; i < n; ++i) {
    // A box with a non-finite bound (a caller's bug) cannot be put in cells (the conversion to
    // a cell index is undefined): it goes to the oversize list, where it overlaps nothing (every
    // comparison with NaN is false) and an infinite bound is still compared exactly.
    if (!finiteBox(boxes[i])) {
      scratch.oversize.push_back(i);
      continue;
    }
    const CellRange range = cellRange(boxes[i], inverseCell);
    if (range.count() > kMaxCellsPerBox) {
      scratch.oversize.push_back(i);
      continue;
    }
    for (std::int32_t cx = range.x0; cx <= range.x1; ++cx) {
      for (std::int32_t cz = range.z0; cz <= range.z1; ++cz) {
        const std::uint32_t bucket = hashCell(cx, cz, mask);
        if (scratch.lastBoxInBucket[bucket] == i) {
          continue;
        }
        scratch.lastBoxInBucket[bucket] = i;
        ++scratch.bucketStart[bucket + 1];
        ++entryCount;
      }
    }
  }
  for (std::uint32_t b = 0; b < tableSize; ++b) {
    scratch.bucketStart[b + 1] += scratch.bucketStart[b];
  }

  // Pass 2: fill.
  scratch.bucketEntries.resize(entryCount);
  scratch.cursor.assign(scratch.bucketStart.begin(), scratch.bucketStart.end() - 1);
  std::fill(scratch.lastBoxInBucket.begin(), scratch.lastBoxInBucket.end(), kNoBox);
  std::size_t oversizeCursor = 0;
  for (std::uint32_t i = 0; i < n; ++i) {
    if (oversizeCursor < scratch.oversize.size() && scratch.oversize[oversizeCursor] == i) {
      ++oversizeCursor;
      continue;
    }
    const CellRange range = cellRange(boxes[i], inverseCell);
    for (std::int32_t cx = range.x0; cx <= range.x1; ++cx) {
      for (std::int32_t cz = range.z0; cz <= range.z1; ++cz) {
        const std::uint32_t bucket = hashCell(cx, cz, mask);
        if (scratch.lastBoxInBucket[bucket] == i) {
          continue;
        }
        scratch.lastBoxInBucket[bucket] = i;
        scratch.bucketEntries[scratch.cursor[bucket]++] = i;
      }
    }
  }

  // Pairs within each bucket, emitted only from the bucket of their intersection's min corner.
  for (std::uint32_t bucket = 0; bucket < tableSize; ++bucket) {
    const std::uint32_t begin = scratch.bucketStart[bucket];
    const std::uint32_t end = scratch.bucketStart[bucket + 1];
    for (std::uint32_t x = begin; x < end; ++x) {
      const std::uint32_t i = scratch.bucketEntries[x];
      const Aabb& a = boxes[i];
      for (std::uint32_t y = x + 1; y < end; ++y) {
        const std::uint32_t j = scratch.bucketEntries[y];
        const Aabb& b = boxes[j];
        if (!overlaps(a, b)) {
          continue;
        }
        const std::int32_t cx = cellCoord(std::max(a.minX, b.minX), inverseCell);
        const std::int32_t cz = cellCoord(std::max(a.minZ, b.minZ), inverseCell);
        if (hashCell(cx, cz, mask) != bucket) {
          continue;
        }
        scratch.pairs.emplace_back(std::min(i, j), std::max(i, j));
      }
    }
  }

  // Oversize boxes: against every other box (once per pair).
  for (std::size_t k = 0; k < scratch.oversize.size(); ++k) {
    const std::uint32_t i = scratch.oversize[k];
    for (std::uint32_t j = 0; j < n; ++j) {
      if (j == i) {
        continue;
      }
      const bool jOversize =
          std::binary_search(scratch.oversize.begin(), scratch.oversize.end(), j);
      if (jOversize && j < i) {
        continue;  // that pair is emitted from j's turn
      }
      if (overlaps(boxes[i], boxes[j])) {
        scratch.pairs.emplace_back(std::min(i, j), std::max(i, j));
      }
    }
  }

  std::sort(scratch.pairs.begin(), scratch.pairs.end());
  return scratch.pairs.size();
}

}  // namespace engine::core::collision
