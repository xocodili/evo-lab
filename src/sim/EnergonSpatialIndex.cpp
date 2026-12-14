#include "sim/EnergonSpatialIndex.hpp"

#include "sim/EnergonString.hpp"

#include <algorithm>
#include <cmath>

namespace evolab {

void EnergonSpatialIndex::rebuild(const std::vector<EnergonBlob>& blobs, float gridCellSize,
                                  float worldHalfExtent) {
  anyIndexed_ = false;
  if (gridCellSize <= 0.0f) {
    cells_.clear();
    return;
  }
  // Keep each bucket's storage between rebuilds (it is rebuilt every tick): empty the buckets
  // instead of freeing them, so refilling does not reallocate. Same contents, same order.
  for (auto& cell : cells_) {
    cell.second.clear();
  }

  cellSize_ = gridCellSize;
  originX_ = -worldHalfExtent;
  originZ_ = -worldHalfExtent;

  for (std::size_t i = 0; i < blobs.size(); ++i) {
    const EnergonBlob& blob = blobs[i];
    if (!blob.grounded || !blob.onWet) {
      continue;
    }

    if (blob.diskRadius > 0.0f) {
      // PROBE poem objects: a disk is registered only in the cells it covers (cell-to-disk
      // overlap), with no span padding.
      const float r = blob.diskRadius;
      const int minIx = cellIndex(blob.x - r);
      const int maxIx = cellIndex(blob.x + r);
      const int minIz = cellIndex(blob.z - r);
      const int maxIz = cellIndex(blob.z + r);
      for (int iz = minIz; iz <= maxIz; ++iz) {
        const float cz0 = originZ_ + static_cast<float>(iz) * cellSize_;
        const float nz = std::clamp(blob.z, cz0, cz0 + cellSize_) - blob.z;
        for (int ix = minIx; ix <= maxIx; ++ix) {
          const float cx0 = originX_ + static_cast<float>(ix) * cellSize_;
          const float nx = std::clamp(blob.x, cx0, cx0 + cellSize_) - blob.x;
          if (nx * nx + nz * nz > r * r) {
            continue;
          }
          cells_[pack(ix, iz)].push_back(i);
          anyIndexed_ = true;
        }
      }
      continue;
    }
    const float spanX = std::abs(blob.headX - blob.tailX);
    const float spanZ = std::abs(blob.headZ - blob.tailZ);
    const float span = std::max(spanX, spanZ);
    const float minX = std::min({blob.x, blob.tailX, blob.headX}) - span;
    const float maxX = std::max({blob.x, blob.tailX, blob.headX}) + span;
    const float minZ = std::min({blob.z, blob.tailZ, blob.headZ}) - span;
    const float maxZ = std::max({blob.z, blob.tailZ, blob.headZ}) + span;

    const int minIx = cellIndex(minX);
    const int maxIx = cellIndex(maxX);
    const int minIz = cellIndex(minZ);
    const int maxIz = cellIndex(maxZ);
    for (int iz = minIz; iz <= maxIz; ++iz) {
      for (int ix = minIx; ix <= maxIx; ++ix) {
        cells_[pack(ix, iz)].push_back(i);
        anyIndexed_ = true;
      }
    }
  }
}

}  // namespace evolab
