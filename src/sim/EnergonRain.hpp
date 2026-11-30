#pragma once

#include "sim/CellConstants.hpp"
#include "sim/WorldConstants.hpp"

#include <cstdint>

namespace evolab {

// Sunfall: the world's supply (D141, Paul 2026-11-30). The sun is indifferent (D8): it ignores
// the population and the field. The energon flowing into a world is one per-world experimental
// setting, its SUPPLY: the mean energon value delivered per tick at full sun, in the field's own
// value units (a byte's value is its energy, as the field ledger's sunfallIn counts it). A tick at
// sun s delivers supply x s in expectation (the diurnal sun is the world's clock). Strings keep
// today's generator (kChompFieldBytes bytes, each uniform on 0..255); how many fall follows from
// the supply. Supply is swept independently of entropy.

// The mean value of one sunfall string as the generator makes it (derived, not tuned):
// kChompFieldBytes bytes (Energon.cpp sunfallBlobByteCount), each uniform on 0..255
// (energonRandomSunfallByte), so 32 x 127.5 = 4,080 value units.
inline constexpr float kSunfallMeanBlobValue =
    static_cast<float>(kChompFieldBytes) * (0.0f + 255.0f) * 0.5f;

// The seed of the supply setting (D141: "put the dial in now; the right seed value is worked out
// later"): today's delivery, 10 strings a tick at full sun (the old spawnRateMax) x 4,080 =
// 40,800 value units a tick. At this seed the strings a tick are exactly 10 x sun, as before.
inline constexpr float kSunfallSupplySeed = 40800.0f;
static_assert(kSunfallSupplySeed == 10.0f * kSunfallMeanBlobValue,
              "the seed supply is today's delivery: 10 strings a tick at full sun");

// Expected sunfall strings this tick: supply / mean string value, times the sun.
inline float expectedSunfallBlobsPerTick(float supply, float sunIntensity) {
  if (supply <= 0.0f || sunIntensity <= 0.0f) {
    return 0.0f;
  }
  return (supply / kSunfallMeanBlobValue) * sunIntensity;
}

struct EnergonSunfallTickStats {
  int spawnedBlobs = 0;
  float expectedBlobs = 0.0f;
};

}  // namespace evolab
