// Single-camper energon plumbing (physics-first baseline, 2026-11-23).
//
// Clean room: one gen-0 camper at the open-water site with the most clearance, no sunfall, no
// tide (still water, no tide drift) and no day-night cycle (constant sun). Three regimes:
//   optimal  food at the mouth on every tick (feedbag harness)
//   famine   no food at all: the camper lives on its birth endowment until it dies
//   pulsed   food on for onTicks, then off for offTicks, repeating
// The harness only places food at the mouth; it never touches the organism. Each run writes a
// per-tick log (energon and movement) to the working directory. Gates are physics only (the
// ledger balances; food gets in when offered; without food, a camper cannot live for ever).
// How the camper copes is read from the logs.

#include "harness/FeedbagHarness.hpp"
#include "sim/BarrenWorld.hpp"
#include "sim/Capacities.hpp"
#include "sim/OrganismParthenogenesis.hpp"
#include "sim/CampTopology.hpp"
#include "sim/CellConstants.hpp"
#include "sim/CellPopulation.hpp"
#include "sim/Tide.hpp"
#include "sim/Energon.hpp"
#include "sim/SimConfig.hpp"
#include "sim/StemPhysics.hpp"
#include "sim/WorldConstants.hpp"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <map>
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

// The four gen-0 loci (ids 1..4 in any order: the kite's build order is M, A, P, C since
// 2026-11-27; the torpedo's ids ran P, M, C, A).
bool isCampCell(const evolab::SkeletonNode& node) {
  return node.id == evolab::kCampPerceptorId || node.id == evolab::kCampMouthId ||
         node.id == evolab::kCampComputerId || node.id == evolab::kCampActuatorId;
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
  // Clean room: still water at the mean level, constant sun.
  evolab::TideConfig stillWater;
  stillWater.amplitude = 0.0f;
  stillWater.periodTicks = 0.0f;
  evolab::BarrenWorld world(config.seed, config.resolution, evolab::Tide(stillWater));
  constexpr float kCleanRoomSun = 1.0f;
  evolab::EnergonConfig energonConfig;
  energonConfig.supply = 0.0f;  // no sunfall: the harness is the only food source
  evolab::EnergonField energon(42, energonConfig);
  evolab::CellPopulation population;
  REQUIRE(seedOpenWaterCamper(population, world));
  const std::uint32_t camperId = population.organisms().front().id;
  population.findById(camperId)->disableTideAdvection = true;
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
    log << ",entropy_cum,ate,attached,mouth_x,mouth_z,heading,displacement,stroke_paid,"
           "tumbled,in_water,tide_delta,scan_paid\n";
  }

  for (int t = 1; t <= maxTicks; ++t) {
    world.tick();
    const float sun = kCleanRoomSun;
    energon.tick(world, sun, evolab::kWorldCellSize, evolab::kTerrainHeightScale);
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
    log << ',' << camper->ledgerEntropy << ',' << (ate ? 1 : 0) << ',' << (attached ? 1 : 0) << ','
        << (mouth != nullptr ? mouth->worldX : 0.0f) << ','
        << (mouth != nullptr ? mouth->worldZ : 0.0f) << ',' << camper->heading << ','
        << camper->lastDisplacement << ',' << camper->lastStrokeBytesPaid << ','
        << (camper->lastTumbled ? 1 : 0) << ',' << (camper->lastInWater ? 1 : 0) << ','
        << camper->lastTideDelta << ',' << camper->lastPerceptBytesPaid << '\n';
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

TEST_CASE("single camper plumbing, food on every tick, energon log", "[plumbing][camper][part][gate2]") {
  const int ticks = envInt("EVOLAB_PLUMBING_TICKS", 600);
  const std::string logPath = "plumbing_energon.csv";
  const RunResult r = runSingleCamper(evolab::harness::FoodSchedule{}, ticks, logPath);
  report("plumbing", r, logPath);
  REQUIRE(r.ledgerBad == 0);
  REQUIRE(r.bites > 0);
}

// Famine: no food ever. The camper runs on its birth endowment; the log shows how it dies
// (drawdown of each cell, which cell dies first, what the body does on the way down).
TEST_CASE("single camper famine, no food, watch it die", "[plumbing][famine][camper][part][.measure]") {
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
TEST_CASE("single camper pulsed feeding, energon log", "[plumbing][pulse][camper][part][.measure]") {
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
TEST_CASE("single camper pulse sweep: survival against feeding duty", "[.pulse_sweep][part][.measure]") {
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

// --- Mouth valve experiment (hidden; test-only, 2026-11-25) -----------------------------------
// Hypothesis (pulses plus a valve): under passive fill-fraction diffusion, C levels off near M's
// average fill because C pushes energy back to M (C->M) whenever M dips below C. Remove that
// back-flow and C should fill towards M's peak fill (less the hop loss), like a diode-capacitor
// peak detector. Same seed, same clean room, food every tick; only the camper's axons differ,
// and only in this test. Env: EVOLAB_VALVE_TICKS (default 18000).
namespace {

enum class ValveVariant { Baseline, Valve, LeakyValve, MouthOneWay };

const char* valveName(ValveVariant v) {
  switch (v) {
    case ValveVariant::Baseline:
      return "baseline";
    case ValveVariant::Valve:
      return "valve(-C>M)";
    case ValveVariant::LeakyValve:
      return "leaky(C>M@0.01)";
    case ValveVariant::MouthOneWay:
      return "oneway(-C>M,P>M,A>M)";
  }
  return "?";
}

void removeAxon(evolab::Organism& o, std::uint32_t src, std::uint32_t dst) {
  o.neuralAxons.erase(std::remove_if(o.neuralAxons.begin(), o.neuralAxons.end(),
                                     [&](const evolab::NeuralAxon& a) {
                                       return a.srcNodeId == src && a.dstNodeId == dst;
                                     }),
                      o.neuralAxons.end());
}

double fillOf(const evolab::Organism& o, std::uint32_t id) {
  const evolab::SkeletonNode* n = o.findNode(id);
  if (n == nullptr || !n->alive) {
    return 0.0;
  }
  const auto cap = evolab::capacity::storeCapacity(o, *n);
  return cap > 0 ? static_cast<double>(n->store.size()) / static_cast<double>(cap) : 0.0;
}

double meanOf(const std::vector<double>& v, std::size_t from) {
  double s = 0.0;
  for (std::size_t i = from; i < v.size(); ++i) {
    s += v[i];
  }
  return v.size() > from ? s / static_cast<double>(v.size() - from) : 0.0;
}

double percentileOf(std::vector<double> v, std::size_t from, double p) {
  if (v.size() <= from) {
    return 0.0;
  }
  std::vector<double> w(v.begin() + static_cast<std::ptrdiff_t>(from), v.end());
  std::sort(w.begin(), w.end());
  const auto idx = static_cast<std::size_t>(p * static_cast<double>(w.size() - 1));
  return w[idx];
}

void runValveVariant(ValveVariant variant, int maxTicks) {
  using namespace evolab;
  SimConfig config;
  TideConfig stillWater;
  stillWater.amplitude = 0.0f;
  stillWater.periodTicks = 0.0f;
  BarrenWorld world(config.seed, config.resolution, Tide(stillWater));
  constexpr float kCleanRoomSun = 1.0f;
  EnergonConfig energonConfig;
  energonConfig.supply = 0.0f;
  EnergonField energon(42, energonConfig);
  CellPopulation population;
  REQUIRE(seedOpenWaterCamper(population, world));
  const std::uint32_t camperId = population.organisms().front().id;
  Organism* seeded = population.findById(camperId);
  seeded->disableTideAdvection = true;
  if (variant == ValveVariant::Valve || variant == ValveVariant::MouthOneWay) {
    removeAxon(*seeded, kCampComputerId, kCampMouthId);
  }
  if (variant == ValveVariant::MouthOneWay) {
    removeAxon(*seeded, kCampPerceptorId, kCampMouthId);
    removeAxon(*seeded, kCampActuatorId, kCampMouthId);
  }
  harness::FeedbagHarness feedbag(harness::FoodSchedule{});
  feedbag.attach(camperId);

  std::size_t storeStart = 0;
  for (const SkeletonNode& n : seeded->nodes) {
    storeStart += n.store.size();
  }
  const std::size_t cCap = capacity::storeCapacity(*seeded, *seeded->findNode(kCampComputerId));

  std::vector<double> cFill, mFill, pFill, aFill;
  std::vector<double> mPerBite;  // M's max fill between consecutive bites (one per bite cycle)
  std::vector<double> mPreConvey, mCapSeries, mToCSeries, cToMSeries, cStoreSeries;
  std::map<std::string, double> hubFlowTail;  // carried bytes on every axon at C, last 10%
  int hubFlowTicks = 0;
  std::uint64_t cSpentTailStart = 0, cSpentTailEnd = 0;
  double mCycleMax = 0.0;
  std::optional<int> cFullTick;
  std::optional<int> deathTick;
  std::vector<std::pair<std::string, int>> cellDeaths;
  std::vector<bool> wasAlive(5, true);
  int ledgerBad = 0;
  int bites = 0;
  int ticksRun = 0;
  int budsStarted = 0, births = 0, budsReleased = 0, failedCuts = 0;
  std::optional<int> firstBudTick;
  std::uint64_t pumped = 0;
  std::size_t storeEnd = 0;
  std::uint64_t ingested = 0;

  for (int t = 1; t <= maxTicks; ++t) {
    if (variant == ValveVariant::LeakyValve) {
      if (NeuralAxon* a = population.findById(camperId)->findNeuralAxon(kCampComputerId,
                                                                       kCampMouthId)) {
        a->feedWeight = 0.01f;
        a->feedWeightGene = 0.01f;
      }
    }
    world.tick();
    energon.tick(world, kCleanRoomSun, kWorldCellSize, kTerrainHeightScale);
    feedbag.supply(population, energon, kWorldCellSize, world.tickCount());
    population.tick(world, energon, kWorldCellSize, kTerrainHeightScale, kCleanRoomSun);

    const ReproductionPassReport& rep = population.lastReproductionReport();
    if (rep.budsStarted > 0 && !firstBudTick.has_value()) {
      firstBudTick = t;
    }
    budsStarted += rep.budsStarted;
    births += rep.births;
    budsReleased += rep.budsReleased;
    failedCuts += rep.failedCuts;
    pumped += rep.cordBytes;

    const Organism* camper = population.findById(camperId);
    if (camper == nullptr || !camper->alive) {
      deathTick = t;
      break;
    }
    ++ticksRun;
    ledgerBad += stem::ledgerImbalancedNodes(*camper);
    bool ate = false;
    for (const SkeletonNode& n : camper->nodes) {
      if (n.id >= 1 && n.id <= 4) {
        if (wasAlive[n.id] && !n.alive) {
          cellDeaths.emplace_back(cellName(n.id), t);
        }
        wasAlive[n.id] = n.alive;
        ate = ate || n.ateThisTick;
      }
    }
    bites += ate ? 1 : 0;
    const SkeletonNode* c = camper->findNode(kCampComputerId);
    if (c != nullptr && c->alive && !cFullTick.has_value() &&
        c->store.size() >= capacity::storeCapacity(*camper, *c)) {
      cFullTick = t;
    }
    cFill.push_back(fillOf(*camper, kCampComputerId));
    const double m = fillOf(*camper, kCampMouthId);
    mFill.push_back(m);
    pFill.push_back(fillOf(*camper, kCampPerceptorId));
    aFill.push_back(fillOf(*camper, kCampActuatorId));
    if (ate && t > 1) {
      mPerBite.push_back(mCycleMax);
      mCycleMax = m;
    } else {
      mCycleMax = std::max(mCycleMax, m);
    }
    storeEnd = 0;
    ingested = 0;
    for (const SkeletonNode& n : camper->nodes) {
      storeEnd += n.store.size();
      ingested += n.ledgerIngested;
    }
    // M's fill as convey saw it: end-of-tick store plus what M sent, less what it received
    // (receipts approximated at the hop efficiency); upkeep after convey is ignored.
    {
      const SkeletonNode* mouth = camper->findNode(kCampMouthId);
      double out = 0.0, in = 0.0, mToC = 0.0, cToM = 0.0;
      for (const NeuralAxon& a : camper->neuralAxons) {
        if (a.srcNodeId == kCampMouthId) out += a.lastCarriedBytes;
        if (a.dstNodeId == kCampMouthId)  // each wire's own hop efficiency (D86)
          in += a.lastCarriedBytes *
                (1.0 - stem::hopLossRate(stem::axonBoneLength(a), evolab::kEntropyRate));
        if (a.srcNodeId == kCampMouthId && a.dstNodeId == kCampComputerId) mToC = a.lastCarriedBytes;
        if (a.srcNodeId == kCampComputerId && a.dstNodeId == kCampMouthId) cToM = a.lastCarriedBytes;
      }
      const double mCap = mouth != nullptr
                              ? static_cast<double>(capacity::storeCapacity(*camper, *mouth))
                              : 1.0;
      mPreConvey.push_back(mouth != nullptr ? (mouth->store.size() + out - in) / mCap : 0.0);
      mCapSeries.push_back(mCap);
      mToCSeries.push_back(mToC);
      cToMSeries.push_back(cToM);
      cStoreSeries.push_back(c != nullptr ? static_cast<double>(c->store.size()) : 0.0);
      if (static_cast<std::size_t>(t) > static_cast<std::size_t>(maxTicks - maxTicks / 10)) {
        for (const NeuralAxon& a : camper->neuralAxons) {
          if (a.srcNodeId == kCampComputerId || a.dstNodeId == kCampComputerId) {
            const std::string key = std::string(cellName(a.srcNodeId)) + ">" + cellName(a.dstNodeId);
            hubFlowTail[key] += a.lastCarriedBytes;
          }
        }
        ++hubFlowTicks;
        if (c != nullptr) {
          if (cSpentTailStart == 0) cSpentTailStart = c->ledgerSpent;
          cSpentTailEnd = c->ledgerSpent;
        }
      }
    }
    if (t == 1 || t % std::max(1, maxTicks / 10) == 0) {
      std::cout << "  [" << valveName(variant) << " t=" << t << "] C=" << cFill.back()
                << " M=" << m << " Mcap=" << mCapSeries.back() << " P=" << pFill.back()
                << " A=" << aFill.back() << " total=" << storeEnd << '\n';
    }
  }

  const std::size_t tail = cFill.size() - cFill.size() / 10;
  const std::size_t biteTail = mPerBite.size() - mPerBite.size() / 10;
  const double cPlateau = meanOf(cFill, tail);
  const double cMax = cFill.empty() ? 0.0 : *std::max_element(cFill.begin(), cFill.end());
  const double mMeanTail = meanOf(mFill, tail);
  const double mP95Tail = percentileOf(mFill, tail, 0.95);
  const double mBitePeakTail = meanOf(mPerBite, biteTail);
  const double ticks = ticksRun > 0 ? static_cast<double>(ticksRun) : 1.0;
  std::cout << "[valve] " << valveName(variant) << " ticks=" << ticksRun << " Ccap=" << cCap
            << " Cplateau=" << cPlateau << " Cmax=" << cMax << " Cfull="
            << (cFullTick.has_value() ? std::to_string(*cFullTick) : std::string("never"))
            << " MmeanTail=" << mMeanTail << " Mp95Tail=" << mP95Tail
            << " MbitePeakTail=" << mBitePeakTail << " MmeanAll=" << meanOf(mFill, 0)
            << " bites=" << bites << " ingested/tick=" << static_cast<double>(ingested) / ticks
            << " net/tick="
            << (static_cast<double>(storeEnd) - static_cast<double>(storeStart)) / ticks
            << " PmeanTail=" << meanOf(pFill, tail) << " AmeanTail=" << meanOf(aFill, tail)
            << " death=" << (deathTick.has_value() ? std::to_string(*deathTick) : "none")
            << " cellDeaths=";
  for (const auto& [name, tick] : cellDeaths) {
    std::cout << name << '@' << tick << ' ';
  }
  std::cout << " buds=" << budsStarted << " firstBud="
            << (firstBudTick.has_value() ? std::to_string(*firstBudTick) : std::string("none"))
            << " births=" << births << " released=" << budsReleased
            << " failedCuts=" << failedCuts << " pumped=" << pumped
            << " ledgerBad=" << ledgerBad << '\n';
  const double tailTicks = static_cast<double>(cStoreSeries.size() - tail);
  std::cout << "  [" << valveName(variant) << " tail] MpreConveyMean=" << meanOf(mPreConvey, tail)
            << " MpreConveyP95=" << percentileOf(mPreConvey, tail, 0.95)
            << " MpreConveyMax=" << percentileOf(mPreConvey, tail, 1.0)
            << " McapMean=" << meanOf(mCapSeries, tail) << " M>C/tick=" << meanOf(mToCSeries, tail)
            << " C>M/tick=" << meanOf(cToMSeries, tail) << " Cslope/tick="
            << (tailTicks > 1 ? (cStoreSeries.back() - cStoreSeries[tail]) / (tailTicks - 1) : 0.0)
            << '\n';
  std::cout << "  [" << valveName(variant) << " tail hub flows/tick]";
  for (const auto& [key, sum] : hubFlowTail) {
    std::cout << ' ' << key << '=' << sum / std::max(1, hubFlowTicks);
  }
  std::cout << " Cspent/tick="
            << static_cast<double>(cSpentTailEnd - cSpentTailStart) / std::max(1, hubFlowTicks - 1)
            << '\n';
  CHECK(ledgerBad == 0);
}

}  // namespace

TEST_CASE("single camper mouth valve: one-way M->C fills C to M's peak", "[.valve][part][.measure]") {
  const int ticks = envInt("EVOLAB_VALVE_TICKS", 18000);
  for (ValveVariant v : {ValveVariant::Baseline, ValveVariant::Valve, ValveVariant::LeakyValve,
                         ValveVariant::MouthOneWay}) {
    runValveVariant(v, ticks);
  }
  SUCCEED();
}
