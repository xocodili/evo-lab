#pragma once

#include "sim/CellConstants.hpp"
#include "sim/NeuralAxon.hpp"

#include <cstdint>

namespace evolab {

// Universal axon signal byte (0-7): every cell secretes its own state on the same alphabet.
inline bool isNeuronConfidenceByte(std::uint8_t byte) {
  return byte <= kNeuronConfidenceMax;
}

inline float confidenceToUnit(std::uint8_t confidence) {
  return static_cast<float>(confidence) / static_cast<float>(kNeuronConfidenceMax);
}

// Photoreceptor ambient light: 0 = night, 7 = full sun.
std::uint8_t diurnalLightConfidence(float sunIntensity);

// Send one byte along an axon: the axon's short-term plasticity shapes what is delivered.
void writeAxonConfidence(NeuralAxon& axon, std::uint8_t confidence, std::uint64_t simTick);

}  // namespace evolab
