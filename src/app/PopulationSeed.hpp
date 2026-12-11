#pragma once

// The app's gen-0 seeding, shared by the visual app and the headless runs (one copy): the
// archetype's seeder, or every organism from --genome, or each position from one member of the
// --founders set (2026-12-11).

#include "app/CliArgs.hpp"
#include "harness/FounderSet.hpp"
#include "sim/Genome.hpp"
#include "sim/SimConfig.hpp"

namespace evolab {

class BarrenWorld;
class CellPopulation;

struct SeedSource {
  bool fromGenome = false;
  Genome genome;
  bool fromFounders = false;
  harness::FounderSet founders;
};

// Load what --genome or --founders names (neither: the archetype) and print one line about it.
// False, with the message on stderr, if a file fails to load.
bool loadSeedSource(const CliArgs& args, SeedSource& out);

// Seed gen 0 from the source. A founder set prints its name and the organisms each member got.
void seedPopulation(CellPopulation& cells, const SimConfig& config, const BarrenWorld& world,
                    float cellSize, float heightScale, const SeedSource& source);

}  // namespace evolab
