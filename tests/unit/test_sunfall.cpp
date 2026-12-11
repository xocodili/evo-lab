// Sunfall in the air (fix 2026-12-11): a falling string is a point at its place until it lands, and
// a split while it falls (a dead byte, splitAtDeadBytes) keeps both pieces there. Before the fix a
// falling string's head and tail were left at (0, 0), so every string split in the air (about
// 11.8%: a uniform byte is 0 one time in 256, 32 bytes a string) landed at the world's centre.

#include "sim/BarrenWorld.hpp"
#include "sim/CellConstants.hpp"
#include "sim/Energon.hpp"
#include "sim/EnergonString.hpp"
#include "sim/SimConfig.hpp"
#include "sim/Tide.hpp"
#include "sim/WorldConstants.hpp"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <map>
#include <utility>
#include <vector>

namespace {

constexpr float kCell = evolab::kWorldCellSize;
constexpr float kHeight = evolab::kTerrainHeightScale;
constexpr float kMaxStringLength =
    static_cast<float>(evolab::kEnergonMaxBytesPerBlob) * kCell * evolab::kEnergonSegmentUnitFactor;

evolab::TideConfig stillWater() {
  evolab::TideConfig tide;
  tide.amplitude = 0.0f;
  tide.periodTicks = 0.0f;
  return tide;
}

}  // namespace

TEST_CASE("sunfall 1: a falling string stays a point at its own place; a split in the air keeps "
          "both pieces there, and they land there, not at the world's centre",
          "[energon][sunfall][part][gate1]") {
  evolab::SimConfig config;
  evolab::BarrenWorld world(config.seed, config.resolution, evolab::Tide(stillWater()));
  evolab::EnergonConfig energon;
  energon.maxBlobs = 1000000;  // no string leaves at the cap: every string is followed to the ground
  evolab::EnergonField field(42, energon);
  std::map<std::uint32_t, std::pair<float, float>> airborne;  // id -> place, last tick
  std::uint64_t splitsInAir = 0;
  std::uint64_t landed = 0;
  std::uint64_t landedValue = 0;
  std::uint64_t nearCentre = 0;
  std::uint64_t nearCentreValue = 0;
  std::uint64_t shifted = 0;
  float maxShift = 0.0f;
  const auto near = [](float a, float b) { return std::abs(a - b) <= 1.0e-5f; };
  constexpr int kTicks = 1800;
  for (int t = 0; t < kTicks; ++t) {
    world.tick();
    field.tick(world, 1.0f, kCell, kHeight);
    std::map<std::uint32_t, std::pair<float, float>> now;
    for (const evolab::EnergonBlob& b : field.blobs()) {
      if (b.remaining == 0) {
        continue;
      }
      const auto was = airborne.find(b.id);
      if (!b.grounded) {
        // A point at its place.
        CHECK(near(b.headX, b.x));
        CHECK(near(b.headZ, b.z));
        CHECK(near(b.tailX, b.x));
        CHECK(near(b.tailZ, b.z));
        CHECK(std::hypot(b.x, b.z) > 1.0e-3f);
        if (was != airborne.end()) {
          CHECK(near(b.x, was->second.first));  // a falling string falls straight down
          CHECK(near(b.z, was->second.second));
        } else {
          // New in the air this tick: a string the sun just dropped (anywhere) or a piece split
          // off one that was falling, at that string's place (the tail piece keeps its id and
          // place, checked above; the centre check above catches a piece sent to (0, 0)).
          for (const auto& [id, p] : airborne) {
            if (near(b.x, p.first) && near(b.z, p.second)) {
              ++splitsInAir;
              break;
            }
          }
        }
        now[b.id] = {b.x, b.z};
      } else if (was != airborne.end()) {
        // Landed this tick: its segment is laid out about its own place; a string that ligated
        // on landing (D75) has its centre between its parts, at most half the longest string
        // away.
        const float shift = std::hypot(b.x - was->second.first, b.z - was->second.second);
        maxShift = std::max(maxShift, shift);
        shifted += shift > 1.0e-4f ? 1u : 0u;
        CHECK(shift <= 0.5f * kMaxStringLength + 1.0e-3f);
        std::uint64_t value = 0;
        for (int i = 0; i < b.remaining; ++i) {
          value += b.bytes[i];
        }
        ++landed;
        landedValue += value;
        if (std::hypot(b.x, b.z) < 2.0f) {
          ++nearCentre;
          nearCentreValue += value;
        }
      }
    }
    airborne = std::move(now);
  }
  const double half = static_cast<double>(world.heightmap().resolution - 1) * kCell * 0.5;
  const double areaShare = 3.14159265 * 4.0 / (4.0 * half * half);
  const double share = landedValue > 0 ? static_cast<double>(nearCentreValue) / landedValue : 0.0;
  std::cout << "[sunfall 1] " << kTicks << " ticks: splits in the air " << splitsInAir
            << ", strings landed " << landed << ", within 2 of (0, 0): " << nearCentre
            << " strings, " << share << " of landed value (its area's share " << areaShare
            << "); landed off their fall point (ligated) " << shifted << ", by at most " << maxShift
            << "\n";
  REQUIRE(splitsInAir > 0u);  // the case happened
  REQUIRE(landed > 1000u);
  // No hot spot: the centre gets about its area's share (a few strings), not a tenth of all.
  CHECK(share < 10.0 * areaShare);
}
