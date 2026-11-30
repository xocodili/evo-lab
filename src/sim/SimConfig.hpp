#pragma once

#include "sim/Chaos.hpp"
#include "sim/EnergonRain.hpp"
#include "sim/Tide.hpp"

#include <cstdint>
#include <string>

namespace evolab {

enum class SeedArchetype : std::uint8_t {
  Camper,
  StemCell,
  Actuator,
};

struct SimConfig {
  std::uint64_t seed = 42;
  int resolution = 128;
  SeedArchetype archetype = SeedArchetype::Camper;
  int camperCount = 60;
  // The world's supply (D141): mean energon value sunfall delivers per tick at full sun (field
  // value units/tick; EnergonRain.hpp). Per world: EnergonConfig::supply is set from it.
  float supply = kSunfallSupplySeed;
  float tidePeriodTicks = 0.0f;
  int designWidth = 1280;
  int designHeight = 720;
  float fixedSimHz = 60.0f;
  // Visual frame cap (0 = uncapped). Sim ticks stay on fixedSimHz regardless.
  float visualMaxFps = 60.0f;
  int maxSimStepsPerFrame = 5;
  // The world's entropy rate (D138): a per-world experimental setting, in (0, 1).
  float entropyRate = kEntropyRate;
};

SeedArchetype parseSeedArchetype(const char* text);
const char* seedArchetypeLabel(SeedArchetype archetype);
std::string windowTitleForConfig(const SimConfig& config);
Tide makeTideFromConfig(const SimConfig& config);
// The --entropy-rate flag's value (D138): a number in (0, 1); throws std::runtime_error otherwise.
float parseEntropyRate(const std::string& text);

}  // namespace evolab
