#include "sim/NeuronSignal.hpp"

#include <algorithm>
#include <bit>
#include <cmath>

namespace evolab {

int signalBitsFlipped(std::uint8_t before, std::uint8_t after) {
  return std::popcount(static_cast<unsigned>((before ^ after) & kSignalLevelMax));
}

std::uint8_t flipWithFaults(std::uint8_t before, std::uint8_t intended, float entropyRate,
                            Rng& rng) {
  std::uint8_t out = before;
  const unsigned flips = static_cast<unsigned>((before ^ intended) & kSignalLevelMax);
  for (unsigned b = 0; b < kSignalLevelBits; ++b) {
    if (((flips >> b) & 1u) != 0 && rng.unit() >= entropyRate) {
      out = static_cast<std::uint8_t>(out ^ (1u << b));  // flipped; a fault keeps the old value
    }
  }
  return out;
}

std::uint8_t jitterLevel(std::uint8_t level, float rate, Rng& rng) {
  // One draw: the event fires when u < rate, and given that, u < rate / 2 is a fair coin for the
  // direction.
  const float u = rng.unit();
  if (u >= rate) {
    return level;
  }
  const bool down = u < 0.5f * rate;
  if (down) {
    return level == 0 ? 1 : static_cast<std::uint8_t>(level - 1);
  }
  return level >= kSignalLevelMax ? static_cast<std::uint8_t>(kSignalLevelMax - 1)
                                  : static_cast<std::uint8_t>(level + 1);
}

std::uint8_t diurnalLightConfidence(float sunIntensity) {
  const float sun = std::clamp(sunIntensity, 0.0f, 1.0f);
  return static_cast<std::uint8_t>(std::lround(sun * static_cast<float>(kSignalLevelMax)));
}

void writeAxonConfidence(NeuralAxon& axon, std::uint8_t confidence, std::uint64_t simTick) {
  if (!isNeuronConfidenceByte(confidence)) {
    return;
  }
  axon.lastSentByte = confidence;
  axon.lastReceived.valid = true;
  axon.lastReceived.byte = confidence;  // delivered exactly (signal faults are upstream, D165)
  axon.lastReceived.tick = simTick;
}


}  // namespace evolab
