#include "sim/EnergonInformation.hpp"
#include "sim/Chaos.hpp"

#include "sim/EnergonString.hpp"

#include <algorithm>
#include <cmath>
#include <random>

namespace evolab {

float energonInformationValue(std::uint8_t byte) {
  return static_cast<float>(byte) / 255.0f;
}

void energonPaletteRgb(std::uint8_t byte, float& r, float& g, float& b) {
  // Hue 240° (cool blue-violet) → 0° (warm red); fixed saturation/value for legibility.
  const float t = static_cast<float>(byte) / 255.0f;
  const float hue = (1.0f - t) * 240.0f;
  const float s = 0.82f;
  const float v = 0.55f + 0.40f * t;
  const float c = v * s;
  const float hPrime = hue / 60.0f;
  const float x = c * (1.0f - std::abs(std::fmod(hPrime, 2.0f) - 1.0f));
  const float m = v - c;

  float rp = 0.0f;
  float gp = 0.0f;
  float bp = 0.0f;
  if (hue < 60.0f) {
    rp = c;
    gp = x;
  } else if (hue < 120.0f) {
    rp = x;
    gp = c;
  } else if (hue < 180.0f) {
    gp = c;
    bp = x;
  } else if (hue < 240.0f) {
    gp = x;
    bp = c;
  } else if (hue < 300.0f) {
    rp = x;
    bp = c;
  } else {
    rp = c;
    bp = x;
  }
  r = rp + m;
  g = gp + m;
  b = bp + m;
}

std::uint8_t energonDecayByte(std::uint8_t byte, int steps) {
  if (steps <= 0) {
    return byte;
  }
  const int cooled = static_cast<int>(byte) - steps;
  return static_cast<std::uint8_t>(std::max(0, cooled));
}

std::uint8_t energonHopCoolByte(std::uint8_t byte, float eta) {
  if (byte == 0 || eta >= 1.0f - 1.0e-5f) {
    return byte;
  }
  const int steps = std::max(
      1, static_cast<int>(std::lround((1.0f - eta) * static_cast<float>(kEnergonHopCoolSpan))));
  return energonDecayByte(byte, steps);
}

std::uint8_t energonRandomSunfallByte(Rng& rng) {
  std::uniform_int_distribution<int> dist(0, 255);
  return static_cast<std::uint8_t>(dist(rng));
}

void energonSetByteAt(EnergonBlob& blob, int index, std::uint8_t value) {
  if (index < 0 || index >= blob.remaining) {
    return;
  }
  blob.bytes[index] = value;
}

std::uint64_t energonRotBlob(EnergonBlob& blob, float rate, Rng& rng) {
  if (rate <= 0.0f || blob.remaining == 0 || blob.cornucopia) {
    return 0;
  }
  std::uint64_t lost = 0;
  for (int i = 0; i < blob.remaining; ++i) {
    const std::uint8_t v = energonByteAt(blob, i);
    if (v == 0) {
      continue;
    }
    // Entropy takes at least one quantum (D139 as amended, 2026-11-30): at or below 1 / rate
    // the share is at most one unit and the byte loses exactly 1, with no draw; above it the
    // share is stochastically rounded.
    const float share = rate * static_cast<float>(v);
    const std::uint32_t loss =
        std::min<std::uint32_t>(v, share <= 1.0f ? 1u : rng.roundStochastic(share));
    energonSetByteAt(blob, i, static_cast<std::uint8_t>(v - loss));
    lost += loss;
  }
  return lost;
}

}  // namespace evolab
