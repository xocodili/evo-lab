#pragma once

#include "sim/SimConfig.hpp"

#include <cstdint>
#include <string>

namespace evolab {

struct CliArgs {
  bool headless = false;
  bool showHelp = false;
  bool showVersion = false;
  bool exitAfterRun = false;

  std::uint64_t seed = 42;
  int resolution = 128;
  int frames = 120;

  SeedArchetype archetype = SeedArchetype::Camper;
  int camperCount = 60;
  // --supply X (D141): the world's supply, the vents' flux in value units a tick (default: the
  // seed).
  float supply = kSupplySeed;
  float tidePeriodTicks = 0.0f;
  int designWidth = 1280;
  int designHeight = 720;
  float fixedSimHz = 60.0f;
  float visualMaxFps = 60.0f;
  // The world's entropy rate (D138, --entropy-rate): a per-world setting in (0, 1).
  float entropyRate = kEntropyRate;

  // Session debug log interval in milliseconds (0 = disabled). Writes evo-lab.session.log.
  int debugIntervalMs = 0;

  // Feedbag harness: keep food at the first camper's mouth (dev/demo). External to the camper.
  bool feedbag = false;

  // Billboards-only organism draw; cap energon pillars for readability.
  bool renderDebug = false;

  // Genome files (D59, headless only; sim/GenomeIO.hpp). --genome: every seeded organism is built
  // from this genome instead of gen-0. --save-genomes: at the end of the run every live
  // organism's genome is written to <dir>/organism-<id>.json. --save-gen0-genome: write the gen-0
  // kite's genome as spawned with spawn seed --seed (data/genomes/gen0-kite.json is seed 42) and
  // exit.
  std::string genomePath;
  // --founders PATH (2026-12-11; visual and headless): a founder set file (harness/FounderSet.hpp);
  // each spawn position takes one member drawn uniformly at random on a stream forked from the
  // world seed. An alternative to --genome (both: an error).
  std::string foundersPath;
  // --hash-at N (2026-12-11, visual): print the world state hash after tick N (the same hash the
  // headless smoke prints after --frames N) and exit; a check that the live build is the headless world.
  std::uint64_t hashAtTick = 0;
  std::string saveGenomesDir;
  std::string saveGen0GenomePath;
  // --convert-genome IN OUT (D183): migrate a legacy /2, /3, /4 or /5 genome file to /6 by the general
  // conversion rule (convertGenomeFile, sim/GenomeIO.hpp) and exit.
  std::string convertGenomeIn;
  std::string convertGenomeOut;
  // --reorder-build IN OUT: a program genome's build section reordered (D203,
  // reorderGenomeFile, sim/GenomeIO.hpp) and exit.
  std::string reorderBuildIn;
  std::string reorderBuildOut;
  // --add-seps IN OUT (D238): a program genome given the SEP conversion rule (addSepsGenomeFile,
  // sim/GenomeIO.hpp) and exit.
  std::string addSepsIn;
  std::string addSepsOut;
  // --mouth-ceiling N (D195): with --convert-genome, seed the mouth's adult SET ceiling at N bytes
  // (a measured value, setAdultMouthCeiling); 0: the conversion's own seed.
  std::uint32_t mouthCeiling = 0;
};

SimConfig simConfigFromCli(const CliArgs& args);

CliArgs parseCliArgs(int argc, char** argv);
void printHelp();
void printVersion();
int runHeadlessSmoke(const CliArgs& args);

}  // namespace evolab
