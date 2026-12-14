#include "sim/EnergonBlob.hpp"

#include "sim/CellConstants.hpp"
#include "sim/EnergonInformation.hpp"

#include <algorithm>
#include <cmath>

namespace evolab {

float energonRimDistanceSq(float px, float pz, const EnergonBlob& blob) {
  const float dx = px - blob.x;
  const float dz = pz - blob.z;
  const float d = std::sqrt(dx * dx + dz * dz) - blob.radius;
  return d > 0.0f ? d * d : 0.0f;
}

void energonNearestPoint(float px, float pz, const EnergonBlob& blob, float& nx, float& nz) {
  const float dx = px - blob.x;
  const float dz = pz - blob.z;
  const float d = std::sqrt(dx * dx + dz * dz);
  if (d <= blob.radius || d <= 0.0f) {
    nx = px;
    nz = pz;
    return;
  }
  nx = blob.x + dx * (blob.radius / d);
  nz = blob.z + dz * (blob.radius / d);
}

std::uint8_t energonMeanByte(const EnergonBlob& blob) {
  if (blob.empty()) {
    return 0;
  }
  const std::uint64_t n = blob.bytes.size();
  return static_cast<std::uint8_t>(std::min<std::uint64_t>(255, (blob.value + n / 2) / n));
}

EnergonBlob makeCornucopiaBlob(float x, float z, std::uint8_t byte) {
  if (byte == 0) {
    byte = kEnergonPaletteMate;
  }
  EnergonBlob blob;
  blob.bytes.assign(static_cast<std::size_t>(kEnergonMaxBytesPerBlob), byte);
  blob.value = static_cast<std::uint64_t>(kEnergonMaxBytesPerBlob) * byte;
  blob.radius = energonBallRadius(kEnergonMaxBytesPerBlob, kWorldCellSize);
  blob.origin = EnergonOrigin::Feed;
  blob.x = x;
  blob.z = z;
  blob.y = 0.0f;
  blob.grounded = true;
  blob.onWet = true;
  blob.cornucopia = true;
  return blob;
}

EnergonBlob makeWetFeedBlob(float x, float z, int byteCount, std::uint8_t fillByte) {
  const int n = std::max(1, byteCount);
  EnergonBlob blob;
  blob.bytes.assign(static_cast<std::size_t>(n), fillByte);
  blob.value = static_cast<std::uint64_t>(n) * fillByte;
  blob.radius = energonBallRadius(n, kWorldCellSize);
  blob.origin = EnergonOrigin::Feed;
  blob.x = x;
  blob.z = z;
  blob.y = 0.0f;
  blob.grounded = true;
  blob.onWet = true;
  return blob;
}

}  // namespace evolab
