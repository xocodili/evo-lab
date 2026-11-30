#pragma once

#include "sim/CellConstants.hpp"
#include "sim/NeuralAxon.hpp"

#include <cstdint>

namespace evolab {

// Signal levels (D60/D69, 2026-11-28): every cell secretes its own state as one of 64 levels,
// 6 bits of a byte (0..63), below the 0xA0 tag space, on the same alphabet for every cell. (The
// 8-level scale before it, 0..kNeuronConfidenceMax = 7, survives only as the scale the gen-0
// register seeds in StemPhysicsConstants.hpp are written on; Genome.cpp carries them over.)
inline constexpr unsigned kSignalLevelBits = 6u;
inline constexpr std::uint8_t kSignalLevelMax = static_cast<std::uint8_t>((1u << kSignalLevelBits) - 1u);
static_assert(kSignalLevelMax < kSignalTagReservedMin, "signal levels sit below the tag space");

inline bool isNeuronConfidenceByte(std::uint8_t byte) {
  return byte <= kSignalLevelMax;
}

inline float confidenceToUnit(std::uint8_t confidence) {
  return static_cast<float>(confidence) / static_cast<float>(kSignalLevelMax);
}

// Bits a level change flips: popcount(old XOR new) over the 6 bits (D62/D69, the price of change).
int signalBitsFlipped(std::uint8_t before, std::uint8_t after);

// The 3% signal loss (D60/D69), as stochastic jitter on arrival: with probability the world's
// entropy rate (D138; kEntropyRate by default) a delivered level moves one level, down or up with
// equal chance; a step past 0 or 63 reflects (from 0 it goes to 1, from 63 to 62), so every loss
// event moves the level by exactly one and the event rate is the entropy rate at every level, the
// bounds included. One draw.
std::uint8_t jitterSignalLevel(std::uint8_t level, float entropyRate, Rng& rng);
// The same jitter at a given event rate (jitterSignalLevel is this at the entropy rate). A valve's
// copy (D116) uses it at the copy's jitter rate (the world's entropy rate), so a valve
// mutates exactly as a signal level is lost.
std::uint8_t jitterLevel(std::uint8_t level, float rate, Rng& rng);

// Photoreceptor ambient light: 0 = night, kSignalLevelMax = full sun.
std::uint8_t diurnalLightConfidence(float sunIntensity);

// Send one byte along an axon: the axon's short-term plasticity shapes what is delivered. Exact
// (no loss): the light going out of a dead cell (D66) and tests write through it.
void writeAxonConfidence(NeuralAxon& axon, std::uint8_t confidence, std::uint64_t simTick);

// One transmission of a cell's level (stem::emitSignals): writeAxonConfidence, then the signal
// loss (jitterSignalLevel) on what arrives, drawn on `rng`.
void transmitSignalLevel(NeuralAxon& axon, std::uint8_t level, std::uint64_t simTick,
                         float entropyRate, Rng& rng);

}  // namespace evolab
