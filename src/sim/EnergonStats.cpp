#include "sim/EnergonStats.hpp"

namespace evolab {

EnergonStats computeEnergonStats(const EnergonField& field) {
  EnergonStats stats;
  stats.blobCount = field.activeCount();

  for (const EnergonBlob& blob : field.blobs()) {
    stats.totalBytes += static_cast<std::uint64_t>(blob.size());
    if (blob.grounded && blob.onWet && !blob.empty()) {
      if (blob.origin == EnergonOrigin::Vent || blob.origin == EnergonOrigin::Feed ||
          blob.origin == EnergonOrigin::Fragment) {
        stats.wetEdibleBytes += blob.size();
      }
    }
    if (!blob.grounded) {
      ++stats.falling;
    } else if (blob.onWet) {
      ++stats.groundedWet;
    } else {
      ++stats.groundedDry;
    }
  }

  return stats;
}

}  // namespace evolab
