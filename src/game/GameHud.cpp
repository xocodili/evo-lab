#include "game/GameHud.hpp"

#include "sim/WorldConstants.hpp"

#include <cstdio>

namespace evolab::game {

namespace {

const char* kHudSizeTemplate =
    "evo-lab  Phase 2.x\n"
    "Archetype: CAMP camper\n"
    "FPS: 9999.9\n"
    "Time: Day 9999, 23:59 (Night)  sun 100%\n"
    "Tide: +99.9  Falling  [-99..+99]\n"
    "Energon: 9999 blobs  99999999 bytes\n"
    "  wet 9999  dry 9999  falling 9999\n"
    "  food 999999 / 999999 B  gate 999%%  rain 999%%\n"
    "  sunfall 999%%  night-famine 9\n"
    "  max blobs 9999 / 9999\n"
    "Cells: 999 CAMP campers (999 degraded, 999 stem)\n"
    "Hover: Camper #99999 CAMP\n"
    "Tick: 99999999  Seed: 99999999\n"
    "[Paused]"
    "\nLegend\n"
    "  cells: orange mouth, sky-blue perceptor,\n"
    "    green actuator, yellow computer, pale blue stem\n"
    "  mouth rings: orange bite reach, yellow sticky,\n"
    "    green flash = tasting food\n"
    "  pale yellow ring: taste disc\n"
    "  blue-green arc: perceptor cone (bright = food)\n"
    "  energon colour = worth: dark blue poor -> red rich\n"
    "    (waste pellets are dim dark blue)\n"
    "  grey: on dry land; vertical streaks: falling\n";

}  // namespace

std::string formatDiagnosticsText(const SimDiagnostics& stats) {
  char buffer[2048];
  const char* hoverLine = stats.hoveredCellSummary.empty() ? "Hover: —" : stats.hoveredCellSummary.c_str();
  std::snprintf(
      buffer, sizeof(buffer),
      "evo-lab  Phase 2.x\n"
      "Archetype: %s\n"
      "FPS: %.1f\n"
      "Time: Day %llu, %02d:%02d (%s)  sun %.0f%%\n"
      "Tide: %+.1f  %s  [%.0f..%.0f]\n"
      "Energon: %d blobs  %llu bytes\n"
      "  wet %d  dry %d  falling %d\n"
      "  food %d / %d B  gate %.0f%%  rain %.0f%%\n"
      "  sunfall %.0f%%  night-famine %d\n"
      "  max blobs %d / %d\n"
      "Cells: %d CAMP campers (%d degraded, %d stem)\n"
      "%s\n"
      "Tick: %llu  Seed: %llu\n"
      "%s"
      "\nLegend\n"
      "  cells: orange mouth, sky-blue perceptor,\n"
      "    green actuator, yellow computer, pale blue stem\n"
      "  mouth rings: orange bite reach, yellow sticky,\n"
      "    green flash = tasting food\n"
      "  pale yellow ring: taste disc\n"
      "  blue-green arc: perceptor cone (bright = food)\n"
      "  energon colour = worth: dark blue poor -> red rich\n"
      "    (waste pellets are dim dark blue)\n"
        "  grey: on dry land; vertical streaks: falling\n",
      stats.archetypeLabel, stats.fps,
      static_cast<unsigned long long>(stats.simTick / kTicksPerDay + 1), stats.clockHours,
      stats.clockMinutes, stats.dayNight, stats.sunIntensity * 100.0f,
      stats.waterLevel, stats.tidePhase, stats.tideMin, stats.tideMax, stats.energon.blobCount,
      static_cast<unsigned long long>(stats.energon.totalBytes), stats.energon.groundedWet,
      stats.energon.groundedDry, stats.energon.falling, stats.energon.wetEdibleBytes,
      stats.rainFoodQuotaBytes, stats.rainGateFullness * 100.0f,
      stats.rainSpawnProbability * 100.0f, stats.rainEffectiveSun * 100.0f,
      stats.rainNightFamine ? 1 : 0, stats.energon.blobCount, stats.energonCap,
      stats.camperOrganisms, stats.degradedCamperOrganisms, stats.stemCells, hoverLine,
      static_cast<unsigned long long>(stats.simTick),
      static_cast<unsigned long long>(stats.seed), stats.paused ? "[Paused]" : "");
  return buffer;
}

bool GameHud::init(const engine::core::gfx::UiFont& font) {
  return panel_.init(font, kHudSizeTemplate, engine::core::gfx::TextOverlayAnchor::TopRight);
}

void GameHud::shutdown() { panel_.shutdown(); }

void GameHud::draw(const SimDiagnostics& stats, int viewportW, int viewportH) {
  panel_.draw(formatDiagnosticsText(stats), viewportW, viewportH);
}

}  // namespace evolab::game
