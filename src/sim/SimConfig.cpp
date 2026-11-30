#include "sim/SimConfig.hpp"

#include "sim/Tide.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <stdexcept>
#include <string>

namespace evolab {

SeedArchetype parseSeedArchetype(const char* text) {
  if (text == nullptr) {
    return SeedArchetype::Camper;
  }
  std::string value(text);
  for (char& ch : value) {
    ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
  }
  if (value == "camper" || value == "camp") {
    return SeedArchetype::Camper;
  }
  if (value == "stem" || value == "stemcell") {
    return SeedArchetype::StemCell;
  }
  if (value == "actuator" || value == "a") {
    return SeedArchetype::Actuator;
  }
  return SeedArchetype::Camper;
}

const char* seedArchetypeLabel(SeedArchetype archetype) {
  switch (archetype) {
    case SeedArchetype::Camper:
      return "CAMP camper";
    case SeedArchetype::StemCell:
      return "StemCell";
    case SeedArchetype::Actuator:
      return "Actuator";
  }
  return "Unknown";
}

std::string windowTitleForConfig(const SimConfig& config) {
  return std::string("evo-lab — Phase 2.x ") + seedArchetypeLabel(config.archetype);
}

Tide makeTideFromConfig(const SimConfig& config) {
  TideConfig tideConfig;
  if (config.tidePeriodTicks > 0.0f) {
    tideConfig.periodTicks = config.tidePeriodTicks;
  }
  return Tide(tideConfig);
}

float parseEntropyRate(const std::string& text) {
  std::size_t used = 0;
  float rate = 0.0f;
  try {
    rate = std::stof(text, &used);
  } catch (const std::exception&) {
    used = 0;
  }
  if (used != text.size() || text.empty() || !std::isfinite(rate) || !(rate > 0.0f) ||
      !(rate < 1.0f)) {
    throw std::runtime_error("Invalid value for --entropy-rate: " + text +
                             " (the world's entropy rate is in (0, 1))");
  }
  return rate;
}

}  // namespace evolab
