#pragma once

// engine::core::collision — broad phase: a uniform spatial hash over boxes. Standard library
// only.
//
// Each box is entered in every grid cell it covers (counting sort into a power-of-two bucket
// table). A pair is emitted once, from the bucket of the grid cell that holds the minimum corner
// of the two boxes' intersection, so no pair set is needed. O(n) average for boxes about one
// grid cell across; a box that would cover more than kMaxCellsPerBox cells is tested against
// every other box instead. Pairs come out sorted (a < b, then by a, then b): deterministic.

#include "engine/core/collision/Geometry.hpp"

#include <cstddef>
#include <cstdint>
#include <span>
#include <utility>
#include <vector>

namespace engine::core::collision {

// Reusable workspace (no per-call heap churn once sized).
struct SpatialHashScratch {
  std::vector<std::uint32_t> bucketStart;
  std::vector<std::uint32_t> bucketEntries;
  std::vector<std::uint32_t> lastBoxInBucket;
  std::vector<std::uint32_t> cursor;
  std::vector<std::uint32_t> oversize;
  std::vector<std::pair<std::uint32_t, std::uint32_t>> pairs;  // output
};

inline constexpr std::uint32_t kMaxCellsPerBox = 1024;

// Writes every pair (i < j) of overlapping boxes to scratch.pairs. cellSize <= 0 uses the mean
// box extent. Returns the pair count.
std::size_t findOverlappingPairs(std::span<const Aabb> boxes, float cellSize,
                                 SpatialHashScratch& scratch);

// Reference O(n^2) version (tests, tiny sets).
void findOverlappingPairsBruteForce(std::span<const Aabb> boxes,
                                    std::vector<std::pair<std::uint32_t, std::uint32_t>>& out);

}  // namespace engine::core::collision
