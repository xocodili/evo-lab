#include "app/SmokeTest.hpp"

#include "harness/FeedbagHarness.hpp"

#include "sim/BarrenWorld.hpp"
#include "sim/CellConstants.hpp"
#include "sim/CellPopulation.hpp"
#include "sim/DayCycle.hpp"
#include "sim/Energon.hpp"
#include "sim/EnergonRain.hpp"
#include "sim/SimConfig.hpp"
#include "sim/WorldConstants.hpp"

#include <algorithm>
#include <iostream>

namespace evolab {

namespace {

void seedPopulation(CellPopulation& cells, const SimConfig& config, const BarrenWorld& world,
                    float cellSize, float heightScale) {
  switch (config.archetype) {
    case SeedArchetype::StemCell:
      cells.seedStemCells(world, cellSize, heightScale, config.camperCount, config.seed);
      break;
    case SeedArchetype::Actuator:
      cells.seedActuatorOrganisms(world, cellSize, heightScale, config.camperCount, config.seed);
      break;
    case SeedArchetype::Camper:
    default:
      cells.seedCampers(world, cellSize, heightScale, config.camperCount, config.seed);
      break;
  }
}

}  // namespace

int runHeadlessSmoke(const CliArgs& args) {
  BarrenWorld world(args.seed, args.resolution);

  const WetnessStats startStats = world.wetnessStats();
  if (startStats.wetCells == 0 || startStats.dryCells == 0) {
    std::cerr << "smoke fail: world lacks both land and water\n";
    return 1;
  }

  const float checksum0 = world.heightChecksum();
  int waterLevelChanges = 0;
  float prevWater = world.waterLevel();

  for (int frame = 0; frame < args.frames; ++frame) {
    world.tick();
    const float water = world.waterLevel();
    if (water != prevWater) {
      ++waterLevelChanges;
      prevWater = water;
    }
  }

  if (waterLevelChanges == 0) {
    std::cerr << "smoke fail: tide did not change water level over " << args.frames << " frames\n";
    return 1;
  }

  const WetnessStats endStats = world.wetnessStats();

  BarrenWorld world2(args.seed, args.resolution);
  if (world2.heightChecksum() != checksum0) {
    std::cerr << "smoke fail: heightmap not deterministic for seed " << args.seed << '\n';
    return 1;
  }

  std::cout << "smoke ok: seed=" << args.seed << " frames=" << args.frames << " resolution="
            << args.resolution << " wet=" << endStats.wetCells << " dry=" << endStats.dryCells
            << " checksum=" << checksum0 << '\n';
  return 0;
}

int runHeadlessDebugSession(const CliArgs& args) {
  const SimConfig config = simConfigFromCli(args);
  BarrenWorld world(config.seed, config.resolution, makeTideFromConfig(config));
  DayCycle dayCycle(kTicksPerDay);
  EnergonConfig energonConfig;
  energonConfig.populationScaledRain = true;
  energonConfig.rainPopulationBaseline = config.camperCount;
  energonConfig.maxBlobs = std::max(4000, config.camperCount * 100);
  EnergonField energon(config.seed, energonConfig);
  CellPopulation cells;

  seedPopulation(cells, config, world, kWorldCellSize, kTerrainHeightScale);
  // Debug sessions always run one harness-fed camper so the log has a well-fed reference.
  harness::FeedbagHarness feedbag;
  const std::uint32_t fedId = feedbag.attachFirstCamper(cells);

  (void)fedId;
  std::cout << "debug session: running " << args.frames << " ticks (~"
            << (static_cast<double>(args.frames) / static_cast<double>(kTicksPerDay))
            << " days)\n";
  std::cout.flush();

  const int progressInterval =
      static_cast<int>(std::max<std::uint32_t>(1u, kTicksPerDay / 4u));  // every 6 hours
  int nextProgress = progressInterval;

  for (int frame = 0; frame < args.frames; ++frame) {
    world.tick();
    const float sun = dayCycle.sunIntensity(world.tickCount());
    const int rainPopulation = static_cast<int>(cells.organisms().size());
    energon.tick(world, sun, kWorldCellSize, kTerrainHeightScale, rainPopulation);
    feedbag.supply(cells, energon, kWorldCellSize, world.tickCount());
    cells.tick(world, energon, kWorldCellSize, kTerrainHeightScale, sun);

    if (frame + 1 >= nextProgress) {
      const CellPopulationStats stats = cells.stats();
      const double days =
          static_cast<double>(world.tickCount()) / static_cast<double>(kTicksPerDay);
      std::cout << "progress: tick=" << world.tickCount() << " (~" << days
                << " days) pop=" << stats.organisms << " camp=" << stats.camperOrganisms
                << " degraded=" << stats.degradedCamperOrganisms << '\n';
      std::cout.flush();
      nextProgress += progressInterval;
    }
  }

  return 0;
}

}  // namespace evolab
