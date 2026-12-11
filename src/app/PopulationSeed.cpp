#include "app/PopulationSeed.hpp"

#include "sim/BarrenWorld.hpp"
#include "sim/CellPopulation.hpp"
#include "sim/GenomeIO.hpp"

#include <filesystem>
#include <iostream>

namespace evolab {

bool loadSeedSource(const CliArgs& args, SeedSource& out) {
  out = SeedSource{};
  if (!args.genomePath.empty()) {
    std::string error;
    if (!loadGenomeFile(args.genomePath, out.genome, &error)) {
      std::cerr << "genome load failed: " << error << '\n';
      return false;
    }
    out.fromGenome = true;
    std::cout << "genome: " << args.genomePath << " (" << out.genome.morphology.loci.size()
              << " loci, " << out.genome.axons.size() << " axons)\n";
  }
  if (!args.foundersPath.empty()) {
    std::string error;
    if (!harness::loadFounderSetFile(args.foundersPath, out.founders, &error)) {
      std::cerr << "founder set load failed: " << error << '\n';
      return false;
    }
    out.fromFounders = true;
    std::cout << "founder set: " << out.founders.name << " (" << args.foundersPath << ", "
              << out.founders.members.size() << " members)\n";
  }
  return true;
}

void seedPopulation(CellPopulation& cells, const SimConfig& config, const BarrenWorld& world,
                    float cellSize, float heightScale, const SeedSource& source) {
  if (source.fromFounders) {
    const harness::FounderSeeding seeding = harness::seedFounders(
        cells, world, cellSize, heightScale, config.camperCount, source.founders);
    std::cout << "founder set " << source.founders.name << ": " << seeding.memberOf.size()
              << " organisms seeded (world seed " << world.seed() << ")\n";
    for (std::size_t m = 0; m < seeding.perMember.size(); ++m) {
      std::cout << "  " << seeding.perMember[m] << "  "
                << std::filesystem::path(source.founders.memberPaths[m]).filename().string()
                << '\n';
    }
    return;
  }
  if (source.fromGenome) {
    cells.seedGenomes(world, cellSize, heightScale, config.camperCount, source.genome);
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

}  // namespace evolab
