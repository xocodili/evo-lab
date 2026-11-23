#include "sim/Chaos.hpp"

#include "sim/CellConstants.hpp"

#include <algorithm>

namespace evolab {

Rng chaosSpawnRng(std::uint64_t seed, std::uint64_t salt) {
  return Rng(engine::core::random::derive(seed, salt));
}

float chaosJitterMultiplier(Rng& rng) {
  return rng.range(1.0f - kChaosJitterRate, 1.0f + kChaosJitterRate);
}

float chaosJitterFloat(float baseline, Rng& rng) {
  return baseline * chaosJitterMultiplier(rng);
}

bool chaosBernoulli(float rate, Rng& rng) {
  return rng.chance(rate);
}

float chaosSpawnHeading(Rng& rng) {
  return rng.range(0.0f, kTwoPi);
}

float chaosJitterHeading(float headingRadians, Rng& rng) {
  return headingRadians + rng.range(-kChaosJitterRate * kTwoPi, kChaosJitterRate * kTwoPi);
}

std::uint32_t chaosInitialStorage(Rng& rng) {
  const auto units = static_cast<std::uint32_t>(rng.range(1, 3));
  const float bytes = chaosJitterFloat(static_cast<float>(units * kStemCellReserveUnitBytes), rng);
  const auto jittered = static_cast<std::uint32_t>(bytes + 0.5f);
  return std::clamp(jittered, kStemCellReserveUnitBytes, kStemCellStorageMaxBytes);
}

float clampWalletCapFactor(float factor) {
  return std::clamp(factor, kWalletCapFactorMin, kWalletCapFactorMax);
}

float nominalBoneLength(float cellSize) {
  return cellSize * kNominalBoneLengthFactor;
}

}  // namespace evolab
