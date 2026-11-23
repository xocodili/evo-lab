#pragma once

#include "engine/core/random/Random.hpp"

#include <cstddef>
#include <cstdint>

namespace evolab {

// ε-chaos rates (DESIGN-NOTES §4.4). Jitter is ±kChaosJitterRate multiplicative.
inline constexpr float kChaosJitterRate = 0.03f;
// Heritable wallet-cap multipliers (± jitter at spawn / reproduction).
inline constexpr float kWalletCapFactorMin = 0.5f;
inline constexpr float kWalletCapFactorMax = 2.0f;
inline constexpr float kDefaultPeripheralStoreCapFactor = 1.0f;
inline constexpr float kDefaultHubStoreCapFactor = 1.0f;
inline constexpr float kEpsilonRandomChild = 0.03f;
inline constexpr float kEpsilonRandomMate = 0.05f;
inline constexpr float kMigrationRate = 0.01f;
inline constexpr float kMisalignmentRate = 0.03f;
inline constexpr float kMacromutationRate = 0.001f;

inline constexpr float kTwoPi = 6.2831853f;
inline constexpr float kSpawnSurfaceYOffset = 0.12f;
inline constexpr float kNominalBoneLengthFactor = 1.05f;
// Energy transfer efficiency of an axon hop: every conversion pays the generic entropy rate
// (3%, the same ε as chaos), not a hop-specific number. Heritable per axon (jittered at birth).
// Approved by Paul 2026-11-23 (was 0.88, unexplained since the initial commit).
inline constexpr float kDefaultNeuralAxonEta = 1.0f - kChaosJitterRate;

inline constexpr std::uint64_t kChaosSaltStemCell = 0xC011C011ULL;
inline constexpr std::uint64_t kChaosSaltStarMouth = 0x0B17E011ULL;
inline constexpr std::uint64_t kChaosSaltActuator = 0xAC7A4710ULL;
inline constexpr std::uint64_t kChaosSaltCamper = 0x0BAA0701ULL;
inline constexpr std::uint64_t kChaosSaltEnergonSunfall = 0xE16E6050111ULL;
inline constexpr std::uint64_t kChaosSaltHgtDock = 0x0670D00CULL;
inline constexpr std::uint64_t kChaosSaltParthenogenesis = 0x0A871E00ULL;
inline constexpr float kAxonDockRate = kMisalignmentRate;

// The simulation's random generator is the engine's (engine::core::random).
using Rng = engine::core::random::Rng;

// A stream that depends only on (seed, salt): world construction and spawning. Per-tick
// randomness comes from BarrenWorld::random() instead.
Rng chaosSpawnRng(std::uint64_t seed, std::uint64_t salt);

// Multiplicative jitter in [1 - rate, 1 + rate].
float chaosJitterMultiplier(Rng& rng);
float chaosJitterFloat(float baseline, Rng& rng);
bool chaosBernoulli(float rate, Rng& rng);
// Uniform heading in [0, 2pi).
float chaosSpawnHeading(Rng& rng);
float chaosJitterHeading(float headingRadians, Rng& rng);

std::uint32_t chaosInitialStorage(Rng& rng);

float clampWalletCapFactor(float factor);

float nominalBoneLength(float cellSize);

}  // namespace evolab
