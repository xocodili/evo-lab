#include "sim/SessionDebugLog.hpp"

#include "sim/BarrenWorld.hpp"
#include "sim/CellPopulation.hpp"
#include "sim/DayCycle.hpp"
#include "sim/Energon.hpp"
#include "sim/EnergonRain.hpp"
#include "sim/SimConfig.hpp"
#include "sim/WorldConstants.hpp"

#include <catch2/catch_test_macros.hpp>

#include "harness/FeedbagHarness.hpp"
#include "support/ReproductiveParentFixture.hpp"

#include <filesystem>
#include <fstream>
#include <string>

namespace {

void runLoggedSession(const std::string& logDirectory, int ticks, int debugIntervalMs) {
  evolab::BarrenWorld world(42, 64);
  evolab_test::advanceWorldForAgedParent(world);
  evolab::DayCycle dayCycle(evolab::kVisualDayCyclePeriodTicks);
  evolab::EnergonConfig energonConfig;
  energonConfig.populationScaledRain = true;
  energonConfig.rainPopulationBaseline = 60;
  energonConfig.maxBlobs = 4800;
  evolab::EnergonField energon(42, energonConfig);
  evolab::CellPopulation cells;
  cells.seedCampers(world, evolab::kWorldCellSize, evolab::kTerrainHeightScale, 60, 42);
  // The feedbag harness only supplies food; the test fixture primes that camper so it gives
  // birth straight away.
  evolab::harness::FeedbagHarness feedbag;
  const std::uint32_t fedId = feedbag.attachFirstCamper(cells);
  REQUIRE(fedId != 0);
  evolab_test::primeCamperForReproduction(*cells.findById(fedId), world);

  evolab::SessionDebugLog log;
  REQUIRE(log.open(logDirectory, debugIntervalMs, 42, "camper"));
  log.setTrackedOrganismId(fedId);
  // Session-start snapshot before the first population tick, so seed ids are known before any
  // birth (the primed parent can give birth on the first tick).
  log.onSimTick(world.tickCount(), world, energon, cells,
                dayCycle.sunIntensity(world.tickCount()));

  for (int tick = 0; tick < ticks; ++tick) {
    world.tick();
    const float sun = dayCycle.sunIntensity(world.tickCount());
    energon.tick(world, sun, evolab::kWorldCellSize, evolab::kTerrainHeightScale,
                 static_cast<int>(cells.organisms().size()));
    feedbag.supply(cells, energon, evolab::kWorldCellSize, world.tickCount());
    cells.tick(world, energon, evolab::kWorldCellSize, evolab::kTerrainHeightScale, sun);
    log.onSimTick(world.tickCount(), world, energon, cells, sun);
  }

  const evolab::SessionDebugSummary summary = log.finalize();
  REQUIRE(summary.logOpened);
  REQUIRE(summary.maxPopulation >= 60);
}

}  // namespace

TEST_CASE("session debug log records oracle birth", "[debug][session]") {
  const std::string logDirectory =
      (std::filesystem::temp_directory_path() / "evo-lab-debug-test-run").string();
  const std::string logPath = evolab::sessionDebugLogPath(logDirectory);
  std::filesystem::remove(logPath);

  runLoggedSession(logDirectory, evolab_test::kTicksToFirstEligibleBirth + 100, 100);
  const evolab::SessionDebugSummary analyzed = evolab::analyzeSessionDebugLog(logPath);
  REQUIRE(analyzed.ok);
  REQUIRE(analyzed.birthsDetected >= 1);
  REQUIRE(analyzed.firstBirthTick > 0);
  REQUIRE(analyzed.firstBirthTick <=
          evolab::kParthenogenesisMinAgeTicks +
              static_cast<std::uint64_t>(evolab_test::kTicksToFirstEligibleBirth));
  REQUIRE(analyzed.maxPopulation >= 61);
  REQUIRE(analyzed.firstChildId >= 61);

  std::filesystem::remove(logPath);
}

TEST_CASE("session debug log replaces previous file on open", "[debug][session]") {
  const std::string logDirectory =
      (std::filesystem::temp_directory_path() / "evo-lab-debug-test-replace").string();
  const std::string logPath = evolab::sessionDebugLogPath(logDirectory);
  {
    evolab::SessionDebugLog log;
    REQUIRE(log.open(logDirectory, 1000, 7, "camper"));
    log.finalize();
  }

  {
    evolab::SessionDebugLog log;
    REQUIRE(log.open(logDirectory, 1000, 8, "camper"));
    log.finalize();
  }

  const evolab::SessionDebugSummary analyzed = evolab::analyzeSessionDebugLog(logPath);
  REQUIRE(analyzed.ok);
  REQUIRE(std::filesystem::exists(logPath));

  std::filesystem::remove(logPath);
}
