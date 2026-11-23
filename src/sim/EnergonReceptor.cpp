#include "sim/EnergonReceptor.hpp"

#include "sim/CellConstants.hpp"
#include "sim/Energon.hpp"
#include "sim/EnergonString.hpp"

#include "engine/core/kinematics/Math.hpp"

#include <algorithm>
#include <cmath>

namespace evolab {

float energonReceptorIntensity(const EnergonField& field, float x, float z, float radius,
                               float heading, float halfAngle, bool dissolvedOnly) {
  if (radius <= 1.0e-6f) {
    return 0.0f;
  }
  const bool omni = halfAngle >= 3.14159265f;
  float weightedBytes = 0.0f;
  field.forEachBlobNear(x, z, radius, [&](const EnergonBlob& blob) {
    if (blob.remaining == 0 || (dissolvedOnly && blob.grounded && !blob.onWet)) {
      return;
    }
    float t = 0.0f;
    const float distSq = energonPointSegmentDistanceSq(x, z, blob, t);
    if (distSq > radius * radius) {
      return;
    }
    const float px = blob.tailX + t * (blob.headX - blob.tailX);
    const float pz = blob.tailZ + t * (blob.headZ - blob.tailZ);
    if (!omni) {
      const float dx = px - x;
      const float dz = pz - z;
      if (dx * dx + dz * dz > 1.0e-8f) {
        const float rel =
            engine::core::kinematics::normalizeAngle(std::atan2(dx, dz) - heading);
        if (std::abs(rel) > halfAngle) {
          return;
        }
      }
    }
    const float attenuation = 1.0f - std::sqrt(distSq) / radius;
    weightedBytes += static_cast<float>(blob.remaining) * attenuation;
  });
  return std::clamp(1.0f - std::exp(-weightedBytes / static_cast<float>(kChompFieldBytes)), 0.0f,
                    1.0f);
}

}  // namespace evolab
