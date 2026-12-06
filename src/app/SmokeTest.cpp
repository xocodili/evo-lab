#include "app/SmokeTest.hpp"

#include "harness/FeedbagHarness.hpp"

#include "sim/BarrenWorld.hpp"
#include "sim/CellConstants.hpp"
#include "sim/CellPopulation.hpp"
#include "sim/DayCycle.hpp"
#include "sim/Energon.hpp"
#include "sim/Genome.hpp"
#include "sim/GenomeIO.hpp"
#include "sim/OrganismParthenogenesis.hpp"
#include "sim/SimConfig.hpp"
#include "sim/WorldConstants.hpp"

#include "support/WorldStateHash.hpp"

#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <iostream>

namespace evolab {

namespace {

void seedPopulation(CellPopulation& cells, const SimConfig& config, const BarrenWorld& world,
                    float cellSize, float heightScale, const Genome* genome) {
  if (genome != nullptr) {
    cells.seedGenomes(world, cellSize, heightScale, config.camperCount, *genome);
    return;
  }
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

// The smoke's world (QA 2026-11-29 minor 19: the checksum covers the world state, not only the
// terrain): the debug session's world for the flags (its terrain, tide, sunfall, seeded
// population), run `frames` ticks; its state hash (tests/support/WorldStateHash: every
// organism's cells, axons, body, buds and sacs, every energon string, the world ledger).
std::uint64_t smokeWorldStateHash(const CliArgs& args) {
  const SimConfig config = simConfigFromCli(args);
  BarrenWorld world(config.seed, config.resolution, makeTideFromConfig(config),
                    config.entropyRate);
  DayCycle dayCycle(kTicksPerDay);
  EnergonConfig energonConfig;
  energonConfig.supply = config.supply;
  energonConfig.maxBlobs = std::max(4000, config.camperCount * 100);
  EnergonField energon(config.seed, energonConfig);
  CellPopulation cells;
  seedPopulation(cells, config, world, kWorldCellSize, kTerrainHeightScale, nullptr);
  for (int frame = 0; frame < args.frames; ++frame) {
    world.tick();
    const float sun = dayCycle.sunIntensity(world.tickCount());
    energon.tick(world, sun, kWorldCellSize, kTerrainHeightScale);
    cells.tick(world, energon, kWorldCellSize, kTerrainHeightScale, sun);
  }
  return testsupport::worldStateHash(cells, energon);
}

}  // namespace

int runHeadlessSmoke(const CliArgs& args) {
  BarrenWorld world(args.seed, args.resolution, Tide{}, args.entropyRate);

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

  BarrenWorld world2(args.seed, args.resolution, Tide{}, args.entropyRate);
  if (world2.heightChecksum() != checksum0) {
    std::cerr << "smoke fail: heightmap not deterministic for seed " << args.seed << '\n';
    return 1;
  }

  // The world state, twice from the same seed: the same bits, or the run is not deterministic.
  const std::uint64_t state = smokeWorldStateHash(args);
  if (smokeWorldStateHash(args) != state) {
    std::cerr << "smoke fail: world state not deterministic for seed " << args.seed << '\n';
    return 1;
  }
  char stateText[24];
  std::snprintf(stateText, sizeof stateText, "%016llx", static_cast<unsigned long long>(state));

  std::cout << "smoke ok: seed=" << args.seed << " frames=" << args.frames << " resolution="
            << args.resolution << " wet=" << endStats.wetCells << " dry=" << endStats.dryCells
            << " checksum=" << checksum0 << " state=" << stateText << '\n';
  return 0;
}

int runHeadlessDebugSession(const CliArgs& args) {
  const SimConfig config = simConfigFromCli(args);
  BarrenWorld world(config.seed, config.resolution, makeTideFromConfig(config),
                    config.entropyRate);
  DayCycle dayCycle(kTicksPerDay);
  EnergonConfig energonConfig;
  energonConfig.supply = config.supply;
  energonConfig.maxBlobs = std::max(4000, config.camperCount * 100);
  EnergonField energon(config.seed, energonConfig);
  CellPopulation cells;

  Genome loaded;
  const bool fromGenome = !args.genomePath.empty();
  if (fromGenome) {
    std::string error;
    if (!loadGenomeFile(args.genomePath, loaded, &error)) {
      std::cerr << "genome load failed: " << error << '\n';
      return 1;
    }
    std::cout << "genome: " << args.genomePath << " (" << loaded.morphology.loci.size()
              << " loci, " << loaded.axons.size() << " axons)\n";
  }
  seedPopulation(cells, config, world, kWorldCellSize, kTerrainHeightScale,
                 fromGenome ? &loaded : nullptr);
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
    energon.tick(world, sun, kWorldCellSize, kTerrainHeightScale);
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

  if (!args.saveGenomesDir.empty()) {
    std::error_code ec;
    std::filesystem::create_directories(args.saveGenomesDir, ec);
    int saved = 0;
    for (const Organism& organism : cells.organisms()) {
      if (!organism.alive) {
        continue;
      }
      // The plan the organism carries (D53, QA B-1): not its body as grown.
      const Genome genome = carriedGenome(organism);
      if (genome.morphology.loci.empty()) {
        continue;
      }
      const std::string path = (std::filesystem::path(args.saveGenomesDir) /
                                ("organism-" + std::to_string(organism.id) + ".json"))
                                   .string();
      std::string error;
      const std::string note = "organism " + std::to_string(organism.id) + ", world seed " +
                               std::to_string(config.seed) + ", tick " +
                               std::to_string(world.tickCount());
      if (!saveGenomeFile(path, genome, note, &error)) {
        std::cerr << "genome save failed: " << error << '\n';
        return 1;
      }
      ++saved;
    }
    std::cout << "genomes saved: " << saved << " to " << args.saveGenomesDir << '\n';
  }

  // The bug detector (sim/NonFiniteWatch.hpp): it wrote the first one to stderr when it found it.
  const NonFiniteReport& nonFinite = cells.nonFiniteWatch().first();
  if (nonFinite.found) {
    std::cout << "non-finite cell positions: " << cells.nonFiniteWatch().eventCount()
              << " (first: tick " << nonFinite.tick << ", organism " << nonFinite.organismId
              << ", cell " << nonFinite.nodeId << ", after pass '" << nonFinite.pass << "')\n";
  } else {
    std::cout << "non-finite cell positions: none\n";
  }
  return 0;
}

int writeGen0Genome(const CliArgs& args) {
  const Genome genome = gen0SpawnGenome(args.seed, kWorldCellSize, args.entropyRate);
  const std::string note =
      "The gen-0 kite (D79) as seedCamperAt spawns it with spawn seed " + std::to_string(args.seed) +
      " (its seeds and spawn jitter drawn on that stream). Sockets, bone angles and cone "
      "directions are in each cell's local frame (D98). Regenerate: evo-lab --save-gen0-genome "
      "<path> --seed " + std::to_string(args.seed) + ".";
  std::string error;
  if (!saveGenomeFile(args.saveGen0GenomePath, genome, note, &error)) {
    std::cerr << "genome save failed: " << error << '\n';
    return 1;
  }
  std::cout << "gen-0 genome written: " << args.saveGen0GenomePath << '\n';
  return 0;
}

int convertGenome(const CliArgs& args) {
  std::string error;
  if (!convertGenomeFile(args.convertGenomeIn, args.convertGenomeOut, &error, args.mouthCeiling)) {
    std::cerr << "genome conversion failed: " << error << '\n';
    return 1;
  }
  std::cout << "genome converted: " << args.convertGenomeIn << " -> " << args.convertGenomeOut
            << '\n';
  return 0;
}

int reorderBuild(const CliArgs& args) {
  std::string error;
  BuildReorder r;
  if (!reorderGenomeFile(args.reorderBuildIn, args.reorderBuildOut, &error, &r)) {
    std::cerr << "build reorder failed: " << error << '\n';
    return 1;
  }
  std::cout << "build section reordered: " << args.reorderBuildIn << " -> " << args.reorderBuildOut
            << "\ninstructions " << r.oldLength << " -> " << r.newLength << ", build section "
            << r.oldBuildLength << " -> " << r.newBuildLength << "\nindex map (old -> new, 0-based;"
            << " -1: a cursor move of the old build section):";
  for (std::size_t i = 0; i < r.newIndexOf.size(); ++i) {
    std::cout << ' ' << i << "->" << r.newIndexOf[i];
  }
  std::cout << '\n';
  return 0;
}

}  // namespace evolab
