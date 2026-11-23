// Single-camper energon plumbing (physics-first baseline, 2026-11-23).
//
// One gen-0 camper at the open-water site with the most clearance, no sunfall. Three regimes:
//   optimal  food at the mouth on every tick (feedbag harness)
//   famine   no food at all: the camper lives on its birth endowment until it dies
//   pulsed   food on for onTicks, then off for offTicks, repeating
// The harness only places food at the mouth; it never touches the organism. Each run writes a
// per-tick log (energon and movement) to the working directory. Gates are physics only (the
// ledger balances; food gets in when offered; without food, a camper cannot live for ever).
// How the camper copes is read from the logs.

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
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace {

int envInt(const char* name, int fallback) {
  const char* value = std::getenv(name);
  return value != nullptr ? std::atoi(value) : fallback;
}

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

bool isCampCell(const evolab::SkeletonNode& node) {
  return node.id >= evolab::kCampPerceptorId && node.id <= evolab::kCampActuatorId;
}

struct RunResult {
  int ticksRun = 0;
  int bites = 0;
  int ledgerBad = 0;
  int foodTicks = 0;
  std::optional<int> organismDeathTick;
  std::vector<std::pair<std::string, int>> cellDeaths;  // cell name, tick (in order of death)
  std::size_t storeStart = 0;
  std::size_t storeEnd = 0;
};

// feed: nullopt = no harness at all (famine); otherwise the harness schedule.
// logPath: empty = no per-tick log (sweeps).
RunResult runSingleCamper(const std::optional<evolab::harness::FoodSchedule>& feed, int maxTicks,
                          const std::string& logPath) {
  evolab::SimConfig config;
  evolab::BarrenWorld world(config.seed, config.resolution, evolab::makeTideFromConfig(config));
  evolab::DayCycle dayCycle(static_cast<float>(evolab::kTicksPerDay));
  evolab::EnergonConfig energonConfig;
  energonConfig.spawnRateMax = 0.0f;  // no sunfall: the harness is the only food source
  evolab::EnergonField energon(42, energonConfig);
  evolab::CellPopulation population;
  REQUIRE(seedOpenWaterCamper(population, world));
  const std::uint32_t camperId = population.organisms().front().id;
  std::optional<evolab::harness::FeedbagHarness> feedbag;
  if (feed.has_value()) {
    feedbag.emplace(*feed);
    feedbag->attach(camperId);
  }

  RunResult result;
  for (const evolab::SkeletonNode& node : population.organisms().front().nodes) {
    result.storeStart += node.store.size();
  }

  // Columns are fixed at the start: the four cells (ids 1-4) and the gen-0 axons. A pruned
  // axon or dead cell keeps its column (logged as 0 / last value).
  std::vector<std::pair<std::uint32_t, std::uint32_t>> axonColumns;
  std::vector<bool> cellWasAlive;
  std::ofstream log;
  if (!logPath.empty()) {
    log.open(logPath);
  }
  {
    const evolab::Organism& camper = population.organisms().front();
    log << "tick,alive,food_on";
    for (const evolab::SkeletonNode& node : camper.nodes) {
      if (!isCampCell(node)) {
        continue;
      }
      cellWasAlive.push_back(node.alive);
      const char* n = cellName(node.id);
      log << ',' << n << "_alive," << n << "_store," << n << "_act," << n << "_debt," << n
          << "_ingested_cum," << n << "_spent_cum";
    }
    for (const evolab::NeuralAxon& axon : camper.neuralAxons) {
      axonColumns.emplace_back(axon.srcNodeId, axon.dstNodeId);
      log << ',' << cellName(axon.srcNodeId) << '>' << cellName(axon.dstNodeId) << "_carried";
    }
    log << ",heat_cum,ate,attached,mouth_x,mouth_z,heading,displacement,stroke_paid,"
           "tumbled,in_water,tide_delta\n";
  }

  for (int t = 1; t <= maxTicks; ++t) {
    world.tick();
    const float sun = dayCycle.sunIntensity(world.tickCount());
    energon.tick(world, sun, evolab::kWorldCellSize, evolab::kTerrainHeightScale, 1);
    const bool foodOn = feedbag.has_value() && feedbag->schedule().foodOn(world.tickCount());
    if (feedbag.has_value()) {
      feedbag->supply(population, energon, evolab::kWorldCellSize, world.tickCount());
    }
    result.foodTicks += foodOn ? 1 : 0;
    population.tick(world, energon, evolab::kWorldCellSize, evolab::kTerrainHeightScale, sun);

    const evolab::Organism* camper = population.findById(camperId);
    if (camper == nullptr || !camper->alive) {
      result.organismDeathTick = t;
      log << t << ",0," << (foodOn ? 1 : 0) << '\n';
      break;
    }
    ++result.ticksRun;
    result.ledgerBad += evolab::stem::ledgerImbalancedNodes(*camper);
    bool ate = false;
    log << t << ",1," << (foodOn ? 1 : 0);
    std::size_t cellIndex = 0;
    const evolab::SkeletonNode* mouth = nullptr;
    for (const evolab::SkeletonNode& node : camper->nodes) {
      if (!isCampCell(node)) {
        continue;
      }
      if (node.id == evolab::kCampMouthId) {
        mouth = &node;
      }
      if (cellIndex < cellWasAlive.size() && cellWasAlive[cellIndex] && !node.alive) {
        result.cellDeaths.emplace_back(cellName(node.id), t);
      }
      if (cellIndex < cellWasAlive.size()) {
        cellWasAlive[cellIndex] = node.alive;
      }
      ++cellIndex;
      log << ',' << (node.alive ? 1 : 0) << ',' << node.store.size() << ',' << node.activation
          << ',' << node.debtBytes << ',' << node.ledgerIngested << ',' << node.ledgerSpent;
      ate = ate || node.ateThisTick;
    }
    for (const auto& [src, dst] : axonColumns) {
      const evolab::NeuralAxon* axon = camper->findNeuralAxon(src, dst);
      log << ',' << (axon != nullptr ? axon->lastCarriedBytes : 0u);
    }
    bool attached = false;
    for (const evolab::EnergonMouthAnchor& anchor : energon.mouthAnchors()) {
      attached = attached || anchor.organismId == camperId;
    }
    log << ',' << camper->ledgerHeat << ',' << (ate ? 1 : 0) << ',' << (attached ? 1 : 0) << ','
        << (mouth != nullptr ? mouth->worldX : 0.0f) << ','
        << (mouth != nullptr ? mouth->worldZ : 0.0f) << ',' << camper->heading << ','
        << camper->lastDisplacement << ',' << camper->lastStrokeBytesPaid << ','
        << (camper->lastTumbled ? 1 : 0) << ',' << (camper->lastInWater ? 1 : 0) << ','
        << camper->lastTideDelta << '\n';
    result.bites += ate ? 1 : 0;
    result.storeEnd = 0;
    for (const evolab::SkeletonNode& node : camper->nodes) {
      result.storeEnd += node.store.size();
    }
  }
  return result;
}

void report(const char* label, const RunResult& r, const std::string& logPath) {
  std::cout << "[" << label << "] ticks=" << r.ticksRun << " foodTicks=" << r.foodTicks
            << " bites=" << r.bites << " ledgerBad=" << r.ledgerBad
            << " store=" << r.storeStart << "->" << r.storeEnd << " death=";
  if (r.organismDeathTick.has_value()) {
    std::cout << *r.organismDeathTick;
  } else {
    std::cout << "none";
  }
  std::cout << " cellDeaths=";
  for (const auto& [name, tick] : r.cellDeaths) {
    std::cout << name << '@' << tick << ' ';
  }
  std::cout << "log=" << logPath << '\n';
}

}  // namespace

TEST_CASE("single camper plumbing, food on every tick, energon log", "[plumbing][camper]") {
  const int ticks = envInt("EVOLAB_PLUMBING_TICKS", 600);
  const std::string logPath = "plumbing_energon.csv";
  const RunResult r = runSingleCamper(evolab::harness::FoodSchedule{}, ticks, logPath);
  report("plumbing", r, logPath);
  REQUIRE(r.ledgerBad == 0);
  REQUIRE(r.bites > 0);
}

// Famine: no food ever. The camper runs on its birth endowment; the log shows how it dies
// (drawdown of each cell, which cell dies first, what the body does on the way down).
TEST_CASE("single camper famine, no food, watch it die", "[plumbing][famine][camper]") {
  const int maxTicks = envInt("EVOLAB_FAMINE_MAX_TICKS", 60000);
  const std::string logPath = "plumbing_famine.csv";
  const RunResult r = runSingleCamper(std::nullopt, maxTicks, logPath);
  report("famine", r, logPath);
  REQUIRE(r.ledgerBad == 0);
  REQUIRE(r.bites == 0);
  // No perpetual motion: without food, every cell must die eventually.
  REQUIRE(r.organismDeathTick.has_value());
}

// Pulsed feeding: food on for onTicks, off for offTicks, repeating.
// Env: EVOLAB_PULSE_ON (default 300), EVOLAB_PULSE_OFF (default 300), EVOLAB_PULSE_TICKS
// (default 18000 = 10 days).
TEST_CASE("single camper pulsed feeding, energon log", "[plumbing][pulse][camper]") {
  evolab::harness::FoodSchedule schedule;
  schedule.onTicks = envInt("EVOLAB_PULSE_ON", 300);
  schedule.offTicks = envInt("EVOLAB_PULSE_OFF", 300);
  const int ticks = envInt("EVOLAB_PULSE_TICKS", 18000);
  const std::string logPath = "plumbing_pulse.csv";
  const RunResult r = runSingleCamper(schedule, ticks, logPath);
  report("pulse", r, logPath);
  REQUIRE(r.ledgerBad == 0);
  REQUIRE(r.bites > 0);
}

// Sweep (hidden; run explicitly): how much feeding time a camper needs to hold its store.
// One row per schedule; no per-tick logs.
TEST_CASE("single camper pulse sweep: survival against feeding duty", "[.pulse_sweep]") {
  const int ticks = envInt("EVOLAB_PULSE_TICKS", 18000);
  const int period = envInt("EVOLAB_PULSE_PERIOD", 600);
  std::cout << "on,off,duty,ticksRun,bites,storeStart,storeEnd,netPerTick,deathTick,ledgerBad\n";
  for (int onPercent : {10, 25, 40, 50, 60, 70, 80, 90}) {
    evolab::harness::FoodSchedule schedule;
    schedule.onTicks = period * onPercent / 100;
    schedule.offTicks = period - schedule.onTicks;
    const RunResult r = runSingleCamper(schedule, ticks, "");
    const double net = r.ticksRun > 0 ? (static_cast<double>(r.storeEnd) -
                                         static_cast<double>(r.storeStart)) /
                                            r.ticksRun
                                      : 0.0;
    std::cout << schedule.onTicks << ',' << schedule.offTicks << ',' << onPercent / 100.0 << ','
              << r.ticksRun << ',' << r.bites << ',' << r.storeStart << ',' << r.storeEnd << ','
              << net << ',' << (r.organismDeathTick.has_value() ? *r.organismDeathTick : -1)
              << ',' << r.ledgerBad << '\n';
  }
  SUCCEED();
}
