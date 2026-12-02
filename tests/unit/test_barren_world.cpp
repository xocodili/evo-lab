#include "sim/BarrenWorld.hpp"

#include "sim/WorldConstants.hpp"

#include <catch2/catch_test_macros.hpp>

#include <cstdint>
#include <cstring>

TEST_CASE("barren world regenerates deterministically", "[world][law][gate1]") {
  evolab::BarrenWorld a(123, 64);
  evolab::BarrenWorld b(123, 64);
  REQUIRE(a.heightChecksum() == b.heightChecksum());
}

TEST_CASE("barren world tick advances", "[world][part][gate1]") {
  evolab::BarrenWorld world(1, 16);
  REQUIRE(world.tickCount() == 0);
  world.tick();
  REQUIRE(world.tickCount() == 1);
}

TEST_CASE("regenerate resets tick and changes seed output", "[world][part][gate1]") {
  evolab::BarrenWorld world(1, 32);
  world.tick();
  world.tick();
  const float before = world.heightChecksum();
  world.regenerate(999);
  REQUIRE(world.tickCount() == 0);
  REQUIRE(world.heightChecksum() != before);
}

namespace {

// Ticks the world through one full tide cycle and hashes every cell's water depth each tick (the
// depth reads the impound latch), so two worlds hash the same only if their water agrees always.
std::uint64_t tideCycleDepthHash(evolab::BarrenWorld& world, int resolution) {
  std::uint64_t h = 1469598103934665603ull;
  for (std::uint32_t t = 0; t < evolab::kTicksPerTideCycle; ++t) {
    world.tick();
    for (int z = 0; z < resolution; ++z) {
      for (int x = 0; x < resolution; ++x) {
        const float d = world.depthAt(x, z);
        std::uint32_t bits = 0;
        std::memcpy(&bits, &d, sizeof bits);
        for (int k = 0; k < 4; ++k) {
          h ^= (bits >> (8 * k)) & 0xffu;
          h *= 1099511628211ull;
        }
      }
    }
  }
  return h;
}

}  // namespace

// QA 2026-12-02: the impound latch's high-water mark survived regenerate(), so a regenerated
// world never impounded a basin again (seed 43: 0 cells against 593 fresh).
TEST_CASE("regenerate impounds like a fresh world of the same seed", "[world][law][gate1]") {
  constexpr int kRes = 64;
  evolab::BarrenWorld fresh(43, kRes);
  const std::uint64_t freshHash = tideCycleDepthHash(fresh, kRes);
  REQUIRE(fresh.impoundedCellCount() > 0);  // the scenario has basins to impound

  evolab::BarrenWorld reused(7, kRes);
  tideCycleDepthHash(reused, kRes);  // its latch has seen a whole cycle's levels
  reused.regenerate(43);
  REQUIRE(reused.impoundedCellCount() == 0);
  const std::uint64_t reusedHash = tideCycleDepthHash(reused, kRes);
  REQUIRE(reused.impoundedCellCount() == fresh.impoundedCellCount());
  REQUIRE(reusedHash == freshHash);
}
