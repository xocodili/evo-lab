#include "sim/NeuronSignal.hpp"

#include <algorithm>
#include <cmath>

namespace evolab {

std::uint8_t diurnalLightConfidence(float sunIntensity) {
  const float sun = std::clamp(sunIntensity, 0.0f, 1.0f);
  return static_cast<std::uint8_t>(
      std::lround(sun * static_cast<float>(kNeuronConfidenceMax)));
}

void writeAxonConfidence(NeuralAxon& axon, std::uint8_t confidence, std::uint64_t simTick) {
  if (!isNeuronConfidenceByte(confidence)) {
    return;
  }
  axon.lastSentByte = confidence;
  axon.lastReceived.valid = true;
  axon.lastReceived.byte = transmitThroughShortTermPlasticity(axon, confidence, simTick);
  axon.lastReceived.tick = simTick;
}

}  // namespace evolab
