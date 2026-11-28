#pragma once

// The clean-room tank of the life tests (tests/TEST_PLAN.md, the cornucopia tank): still water (no
// tide, tide advection off for the body), constant sun (1.0), no sunfall (the feed bag is the only
// food: a food string kept at the mouth every tick, harness/FeedbagHarness.hpp), a single body at
// the open-water site with the most clearance (test_axon_bones' and test_budding's search). The
// world ledger (PopulationEnergyAudit) is checked on every tick.

#include "harness/FeedbagHarness.hpp"
#include "sim/BarrenWorld.hpp"
#include "sim/CellPopulation.hpp"
#include "sim/Energon.hpp"
#include "sim/Genome.hpp"
#include "sim/SimConfig.hpp"
#include "sim/StemPhysics.hpp"
#include "sim/Tide.hpp"
#include "sim/WorldConstants.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>

namespace evolab::testsupport {

inline TideConfig stillWaterTide() {
  TideConfig tide;
  tide.amplitude = 0.0f;
  tide.periodTicks = 0.0f;
  return tide;
}

inline EnergonConfig noSunfallEnergon() {
  EnergonConfig config;
  config.spawnRateMax = 0.0f;
  return config;
}

struct CleanTank {
  SimConfig config;
  BarrenWorld world;
  EnergonField energon;
  CellPopulation population;
  harness::FeedbagHarness feedbag;
  float siteX = 0.0f;
  float siteZ = 0.0f;
  // The world ledger, every tick: ticks checked, ticks with drift, the largest |drift|; the
  // per-cell ledgers likewise.
  std::uint64_t auditTicks = 0;
  std::uint64_t auditBadTicks = 0;
  std::int64_t auditWorst = 0;
  std::uint64_t ledgerBadCellTicks = 0;

  CleanTank()
      : world(config.seed, config.resolution, Tide(stillWaterTide())),
        energon(42, noSunfallEnergon()) {
    const float cell = kWorldCellSize;
    const int res = world.heightmap().resolution;
    const float half = static_cast<float>(res - 1) * cell * 0.5f;
    float bestClear = 0.0f;
    for (float x = -half; x <= half; x += cell) {
      for (float z = -half; z <= half; z += cell) {
        if (!world.isWetWorld(x, z, cell)) {
          continue;
        }
        float clear = 1.0e9f;
        for (int i = 0; i < 16; ++i) {
          const float angle = static_cast<float>(i) * 6.2831853f / 16.0f;
          for (float r = cell; r < 30.0f; r += cell) {
            const float px = x + std::sin(angle) * r;
            const float pz = z + std::cos(angle) * r;
            if (std::abs(px) > half || std::abs(pz) > half || !world.isWetWorld(px, pz, cell)) {
              clear = std::min(clear, r);
              break;
            }
          }
        }
        if (clear > bestClear) {
          bestClear = clear;
          siteX = x;
          siteZ = z;
        }
      }
    }
  }

  // A body built from `genome` at the site (spawn stream `seed`); 0 if the site is dry.
  std::uint32_t seedGenome(const Genome& genome, std::uint64_t seed) {
    if (!population.seedGenomeAt(world, kWorldCellSize, kTerrainHeightScale, siteX, siteZ, genome,
                                 seed)) {
      return 0;
    }
    Organism* organism = population.findById(population.organisms().back().id);
    organism->disableTideAdvection = true;
    return organism->id;
  }

  void step() {
    world.tick();
    energon.tick(world, 1.0f, kWorldCellSize, kTerrainHeightScale, 1);
    feedbag.supply(population, energon, kWorldCellSize, world.tickCount());
    population.tick(world, energon, kWorldCellSize, kTerrainHeightScale, 1.0f);
    const std::int64_t drift = population.energyAudit().drift();
    ++auditTicks;
    auditBadTicks += drift != 0 ? 1 : 0;
    auditWorst = std::max(auditWorst, std::abs(drift));
    for (const Organism& organism : population.organisms()) {
      ledgerBadCellTicks += static_cast<std::uint64_t>(stem::ledgerImbalancedNodes(organism));
    }
  }
};

}  // namespace evolab::testsupport
