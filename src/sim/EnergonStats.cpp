#include "sim/EnergonStats.hpp"

namespace evolab {

EnergonStats computeEnergonStats(const EnergonField& field) {
  EnergonStats stats;
  stats.blobCount = field.activeCount();

  for (const EnergonBlob& blob : field.blobs()) {
    stats.totalBytes += blob.remaining;
    if (blob.grounded && blob.onWet && blob.remaining > 0) {
      if (blob.origin == EnergonOrigin::Vent || blob.origin == EnergonOrigin::Feed ||
          blob.origin == EnergonOrigin::Fragment) {
        stats.wetEdibleBytes += blob.remaining;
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
