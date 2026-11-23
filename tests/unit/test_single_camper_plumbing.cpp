// Single-camper energon plumbing under optimal conditions (physics-first baseline, 2026-11-23).
//
// One gen-0 camper in open water, fed by the feedbag harness on every tick (the harness only
// places food at the mouth; it never touches the organism). No sunfall. The run writes a per-tick
// energon log (plumbing_energon.csv in the working directory): every cell's store, activation and
// debt, what was ingested, every axon's carried bytes, and cumulative heat. The gate is physics
// only (ledger balances, food gets in); whether the camper regulates itself is read from the log.

#include "harness/FeedbagHarness.hpp"
#include "sim/BarrenWorld.hpp"
#include "sim/CampTopology.hpp"
#include "sim/CellConstants.hpp"
#include "sim/CellPopulation.hpp"
#include "sim/DayCycle.hpp"
#include "sim/Energon.hpp"
#include "sim/SimConfig.hpp"
#include "sim/StemPhysics.hpp"
#include "sim/WorldConstants.hpp"

#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <utility>
#include <vector>

namespace {

float clearanceRadius(const evolab::BarrenWorld& world, float x, float z) {
  const int res = world.heightmap().resolution;
  const float half = static_cast<float>(res - 1) * evolab::kWorldCellSize * 0.5f;
  float minHit = 1.0e9f;
  for (int i = 0; i < 32; ++i) {
    const float angle = static_cast<float>(i) * 6.2831853f / 32.0f;
    for (float r = evolab::kWorldCellSize * 0.5f; r < 40.0f; r += evolab::kWorldCellSize * 0.5f) {
      const float px = x + std::sin(angle) * r;
      const float pz = z + std::cos(angle) * r;
      if (std::abs(px) > half || std::abs(pz) > half ||
          !world.isWetWorld(px, pz, evolab::kWorldCellSize)) {
        minHit = std::min(minHit, r);
        break;
      }
    }
  }
  return minHit;
}

// The wet grid point with the most clearance from dry land (deterministic for a world).
bool seedOpenWaterCamper(evolab::CellPopulation& population, const evolab::BarrenWorld& world) {
  const int res = world.heightmap().resolution;
  const float half = static_cast<float>(res - 1) * evolab::kWorldCellSize * 0.5f;
  float bestClear = 0.0f;
  float bestX = 0.0f;
  float bestZ = 0.0f;
  for (float x = -half; x <= half; x += evolab::kWorldCellSize) {
    for (float z = -half; z <= half; z += evolab::kWorldCellSize) {
      if (!world.isWetWorld(x, z, evolab::kWorldCellSize)) {
        continue;
      }
      const float clear = clearanceRadius(world, x, z);
      if (clear > bestClear) {
        bestClear = clear;
        bestX = x;
        bestZ = z;
      }
    }
  }
  population.clear();
  return population.seedCamperAt(world, evolab::kWorldCellSize, evolab::kTerrainHeightScale,
                                 bestX, bestZ, 42);
}

const char* cellName(std::uint32_t id) {
  switch (id) {
    case evolab::kCampPerceptorId:
      return "P";
    case evolab::kCampMouthId:
      return "M";
    case evolab::kCampComputerId:
      return "C";
    case evolab::kCampActuatorId:
      return "A";
    default:
      return "?";
  }
}

}  // namespace

TEST_CASE("single camper plumbing, food on every tick, energon log", "[plumbing][camper]") {
  const char* ticksEnv = std::getenv("EVOLAB_PLUMBING_TICKS");
  const int ticks = ticksEnv != nullptr ? std::atoi(ticksEnv) : 600;

  evolab::SimConfig config;
  evolab::BarrenWorld world(config.seed, config.resolution, evolab::makeTideFromConfig(config));
  evolab::DayCycle dayCycle(static_cast<float>(evolab::kTicksPerDay));
  evolab::EnergonConfig energonConfig;
  energonConfig.spawnRateMax = 0.0f;  // no sunfall: the harness is the only food source
  evolab::EnergonField energon(42, energonConfig);
  evolab::CellPopulation population;
  REQUIRE(seedOpenWaterCamper(population, world));
  const std::uint32_t camperId = population.organisms().front().id;
  evolab::harness::FeedbagHarness feedbag;
  feedbag.attach(camperId);

  // Columns are fixed at the start: the four cells (ids 1-4) and the gen-0 axons. A pruned
  // axon or dead cell keeps its column (logged as 0 / last value).
  std::vector<std::pair<std::uint32_t, std::uint32_t>> axonColumns;
  std::ofstream log("plumbing_energon.csv");
  {
    const evolab::Organism& camper = population.organisms().front();
    log << "tick,alive";
    for (const evolab::SkeletonNode& node : camper.nodes) {
      if (node.id < evolab::kCampPerceptorId || node.id > evolab::kCampActuatorId) {
        continue;
      }
      const char* n = cellName(node.id);
      log << ',' << n << "_store," << n << "_act," << n << "_debt," << n << "_ingested_cum,"
          << n << "_spent_cum";
    }
    for (const evolab::NeuralAxon& axon : camper.neuralAxons) {
      axonColumns.emplace_back(axon.srcNodeId, axon.dstNodeId);
      log << ',' << cellName(axon.srcNodeId) << '>' << cellName(axon.dstNodeId) << "_carried";
    }
    log << ",heat_cum,ate\n";
  }

  int ledgerBad = 0;
  int ticksRun = 0;
  int bites = 0;
  for (int t = 1; t <= ticks; ++t) {
    world.tick();
    const float sun = dayCycle.sunIntensity(world.tickCount());
    energon.tick(world, sun, evolab::kWorldCellSize, evolab::kTerrainHeightScale, 1);
    feedbag.supply(population, energon, evolab::kWorldCellSize, world.tickCount());
    population.tick(world, energon, evolab::kWorldCellSize, evolab::kTerrainHeightScale, sun);

    const evolab::Organism* camper = population.findById(camperId);
    if (camper == nullptr) {
      log << t << ",0\n";
      break;
    }
    ++ticksRun;
    ledgerBad += evolab::stem::ledgerImbalancedNodes(*camper);
    bool ate = false;
    log << t << ',' << (camper->alive ? 1 : 0);
    for (const evolab::SkeletonNode& node : camper->nodes) {
      if (node.id < evolab::kCampPerceptorId || node.id > evolab::kCampActuatorId) {
        continue;
      }
      log << ',' << node.store.size() << ',' << node.activation << ',' << node.debtBytes << ','
          << node.ledgerIngested << ',' << node.ledgerSpent;
      ate = ate || node.ateThisTick;
    }
    for (const auto& [src, dst] : axonColumns) {
      const evolab::NeuralAxon* axon = camper->findNeuralAxon(src, dst);
      log << ',' << (axon != nullptr ? axon->lastCarriedBytes : 0u);
    }
    log << ',' << camper->ledgerHeat << ',' << (ate ? 1 : 0) << '\n';
    bites += ate ? 1 : 0;
  }

  std::cout << "[plumbing] ticks=" << ticksRun << " bites=" << bites
            << " ledgerBad=" << ledgerBad << " log=plumbing_energon.csv\n";
  REQUIRE(ledgerBad == 0);
  REQUIRE(bites > 0);
}
