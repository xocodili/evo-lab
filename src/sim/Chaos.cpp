#include "sim/Chaos.hpp"

#include "sim/CellConstants.hpp"

#include <algorithm>

namespace evolab {

Rng chaosSpawnRng(std::uint64_t seed, std::uint64_t salt) {
  return Rng(engine::core::random::derive(seed, salt));
}

float chaosJitterMultiplier(float entropyRate, Rng& rng) {
  const float rate = chaosJitterRate(entropyRate);
  return rng.range(1.0f - rate, 1.0f + rate);
}

float chaosJitterFloat(float baseline, float entropyRate, Rng& rng) {
  return baseline * chaosJitterMultiplier(entropyRate, rng);
}

bool chaosBernoulli(float rate, Rng& rng) {
  return rng.chance(rate);
}

float chaosSpawnHeading(Rng& rng) {
  return rng.range(0.0f, kTwoPi);
}

float chaosJitterHeading(float headingRadians, float entropyRate, Rng& rng) {
  const float rate = chaosJitterRate(entropyRate);
  return headingRadians + rng.range(-rate * kTwoPi, rate * kTwoPi);
}

std::uint32_t chaosInitialStorage(float entropyRate, Rng& rng) {
  const auto units = static_cast<std::uint32_t>(rng.range(1, 3));
  const float bytes =
      chaosJitterFloat(static_cast<float>(units * kStemCellReserveUnitBytes), entropyRate, rng);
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
