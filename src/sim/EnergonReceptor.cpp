#include "sim/EnergonReceptor.hpp"

#include "sim/CellConstants.hpp"
#include "sim/Energon.hpp"
#include "sim/EnergonBlob.hpp"
#include "sim/StemPhysicsConstants.hpp"

#include "engine/core/kinematics/Math.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace evolab {

float energonReceptorIntensity(const EnergonField& field, float x, float z, float radius,
                               float heading, float halfAngle, bool dissolvedOnly) {
  if (radius <= 1.0e-6f) {
    return 0.0f;
  }
  const bool omni = halfAngle >= 3.14159265f;
  float weightedBytes = 0.0f;
  field.forEachBlobNear(x, z, radius, [&](const EnergonBlob& blob) {
    if (blob.empty() || (dissolvedOnly && blob.grounded && !blob.onWet)) {
      return;
    }
    const float distSq = energonRimDistanceSq(x, z, blob);
    if (distSq > radius * radius) {
      return;
    }
    float px = 0.0f;
    float pz = 0.0f;
    energonNearestPoint(x, z, blob, px, pz);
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
    // Taste senses magnitude (D127, 2026-11-29): each byte counts its value against the mean
    // field byte (kMeanFieldByteValue counts 1, as a byte did before; a value-1 byte about
    // 1/127), so the reading is the food's worth, not its byte count.
    // The whole blob's worth counts at its rim's distance.
    const std::uint64_t value = blob.value;
    const float attenuation = 1.0f - std::sqrt(distSq) / radius;
    weightedBytes += static_cast<float>(value) / kMeanFieldByteValue * attenuation;
  });
  return std::clamp(1.0f - std::exp(-weightedBytes / static_cast<float>(kChompFieldBytes)), 0.0f,
                    1.0f);
}

}  // namespace evolab
