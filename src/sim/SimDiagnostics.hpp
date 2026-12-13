#pragma once

#include "sim/EnergonStats.hpp"

#include <cstdint>
#include <string>

namespace evolab {

struct CellPopulationStats;

struct SimDiagnostics {
  float fps = 0.0f;
  float waterLevel = 0.0f;
  float tideMin = 0.0f;
  float tideMax = 0.0f;
  const char* tidePhase = "—";
  float sunIntensity = 0.0f;
  int clockHours = 0;
  int clockMinutes = 0;
  const char* dayNight = "Day";
  std::uint64_t simTick = 0;
  std::uint64_t seed = 0;
  bool paused = false;
  int energonByteCap = 0;  // the field's byte cap (D245)
  EnergonStats energon{};
  float supply = 0.0f;   // the world's supply (D141): the vents' flux, value units a tick
  int ventsOpen = 0;     // vents open (under water) on the last tick
  int ventBytes = 0;     // bytes the open vents extruded on the last tick
  int liveCells = 0;
  int organisms = 0;
  int stemCells = 0;
  int camperOrganisms = 0;
  int degradedCamperOrganisms = 0;
  int mouthOrganisms = 0;
  int mouthNeurons = 0;
  const char* archetypeLabel = "CAMP camper";
  std::string hoveredCellSummary;
};

const char* tidePhaseLabel(float waterLevel, float minLevel, float maxLevel, std::uint64_t tick,
                           float tidePeriodTicks);

}  // namespace evolab
