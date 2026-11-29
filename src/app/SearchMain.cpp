// evo-lab-search: the stage-1 seed search (D106), headless. See harness/SeedSearch.hpp.
//
//   evo-lab-search [--population N] [--generations G] [--threads T] [--seed S] [--out DIR]
//                  [--resume DIR/gen-gggg] [--genome PATH] [--genes PATH]
//                  [--ticks1 N] [--ticks2 N] [--feed-on N] [--feed-off N]
//                  [--seeds N] [--room-seed S]
//   evo-lab-search --write-gene-list PATH [--genome PATH]   the draft gene list, then exit
//   evo-lab-search --measure [--genome PATH] [--csv PREFIX]   one evaluation, single thread
//
// Paths default to the repository layout (run from the repository root):
// data/genomes/gen0-kite.json and data/search/stage1-genes.json.

#include "harness/GeneCatalog.hpp"
#include "harness/SeedSearch.hpp"
#include "harness/Stage1.hpp"
#include "sim/GenomeIO.hpp"

#include <cstdint>
#include <cstdlib>
#include <exception>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>

namespace {

void printUsage() {
  std::cout
      << "evo-lab-search: the stage-1 seed search (NSGA-II over the gene list; objectives life 1\n"
         "and life 2 regulation scores, both maximised; budding blocked)\n"
         "  --population N      population size (default 32)\n"
         "  --generations G     offspring generations after the first population (default 10)\n"
         "  --threads T         evaluation threads (default 1)\n"
         "  --seed S            the search's random seed (default 1)\n"
         "  --out DIR           output directory (default search-out)\n"
         "  --resume DIR        continue from a generation directory (DIR = <out>/gen-gggg)\n"
         "  --genome PATH       seed genome (default data/genomes/gen0-kite.json)\n"
         "  --genes PATH        gene list (default data/search/stage1-genes.json)\n"
         "  --ticks1 N          life 1 run length (default 5400 = 3 days)\n"
         "  --ticks2 N          life 2 run length (default 7200 = 4 days)\n"
         "  --feed-on N         life 2: ticks fed per period (default 900)\n"
         "  --feed-off N        life 2: ticks unfed per period (default 900)\n"
         "  --seeds N           clean rooms per evaluation, each objective the worst over them\n"
         "                      (default 3; D130)\n"
         "  --room-seed S       the first room seed; the rooms are S, S+1, ... (default 42). A room\n"
         "                      seed is the room's whole randomness: world, field and spawn\n"
         "  --spawn-seed S      the old name of --room-seed\n"
         "  --terrain-seed S    the tank's terrain for every room (default 42); 'room': each\n"
         "                      room on its own seed's terrain (depth and shore differ too)\n"
         "  --eta-c X, --eta-m X, --p-cross X, --p-mut X   NSGA-II operator parameters\n"
         "  --write-gene-list PATH   write the draft gene list of the seed genome and exit\n"
         "  --measure           evaluate the seed genome once (every room) and print the cost\n"
         "  --csv PREFIX        with --measure: write PREFIX_room<S>_life1.csv and _life2.csv\n";
}

}  // namespace

int main(int argc, char** argv) {
  namespace h = evolab::harness;
  h::SearchOptions options;
  std::string genomePath = "data/genomes/gen0-kite.json";
  std::string genesPath = "data/search/stage1-genes.json";
  std::string writeGeneList;
  std::string csvPrefix;
  bool measure = false;
  int roomCount = 3;
  std::uint64_t firstRoom = 42;
  try {
    for (int i = 1; i < argc; ++i) {
      const std::string arg = argv[i];
      const auto value = [&]() -> std::string {
        if (i + 1 >= argc) {
          throw std::runtime_error("missing value for " + arg);
        }
        return argv[++i];
      };
      if (arg == "--help" || arg == "-h") {
        printUsage();
        return 0;
      } else if (arg == "--population") {
        options.population = std::stoi(value());
      } else if (arg == "--generations") {
        options.generations = std::stoi(value());
      } else if (arg == "--threads") {
        options.threads = std::stoi(value());
      } else if (arg == "--seed") {
        options.seed = std::stoull(value());
      } else if (arg == "--out") {
        options.outDir = value();
      } else if (arg == "--resume") {
        options.resumeDir = value();
      } else if (arg == "--genome") {
        genomePath = value();
      } else if (arg == "--genes") {
        genesPath = value();
      } else if (arg == "--ticks1") {
        options.stage1.life1Ticks = std::stoull(value());
      } else if (arg == "--ticks2") {
        options.stage1.life2Ticks = std::stoull(value());
      } else if (arg == "--feed-on") {
        options.stage1.life2Schedule.onTicks = std::stoi(value());
      } else if (arg == "--feed-off") {
        options.stage1.life2Schedule.offTicks = std::stoi(value());
      } else if (arg == "--seeds") {
        roomCount = std::stoi(value());
        if (roomCount < 1) {
          throw std::runtime_error("--seeds must be at least 1");
        }
      } else if (arg == "--terrain-seed") {
        const std::string v = value();
        if (v == "room") {
          options.stage1.terrainFromRoom = true;
        } else {
          options.stage1.terrainFromRoom = false;
          options.stage1.terrainSeed = std::stoull(v);
        }
      } else if (arg == "--room-seed" || arg == "--spawn-seed") {
        firstRoom = std::stoull(value());
      } else if (arg == "--eta-c") {
        options.nsga.etaCrossover = std::stod(value());
      } else if (arg == "--eta-m") {
        options.nsga.etaMutation = std::stod(value());
      } else if (arg == "--p-cross") {
        options.nsga.crossoverProbability = std::stod(value());
      } else if (arg == "--p-mut") {
        options.nsga.mutationProbability = std::stod(value());
      } else if (arg == "--write-gene-list") {
        writeGeneList = value();
      } else if (arg == "--measure") {
        measure = true;
      } else if (arg == "--csv") {
        csvPrefix = value();
      } else {
        throw std::runtime_error("unknown argument " + arg);
      }
    }
  } catch (const std::exception& e) {
    std::cerr << "evo-lab-search: " << e.what() << '\n';
    printUsage();
    return 2;
  }
  options.stage1.roomSeeds = h::defaultRoomSeeds(roomCount, firstRoom);

  evolab::Genome seed;
  std::string error;
  if (!evolab::loadGenomeFile(genomePath, seed, &error)) {
    std::cerr << "evo-lab-search: cannot load the seed genome " << genomePath << ": " << error
              << '\n';
    return 1;
  }

  if (!writeGeneList.empty()) {
    evolab::Genome copy = seed;
    const std::vector<h::GeneEntry> genes = h::catalogGenes(copy);
    std::ofstream out(writeGeneList, std::ios::trunc);
    out << h::geneListToJson(
        genes, genomePath,
        "Stage-1 gene list (D106), a DRAFT for Paul to prune: every heritable value of the seed "
        "genome, walked as law 3's census walks it, with its seed, its copy rule, a proposed "
        "search range and whether stage 1 searches it. Written by evo-lab-search "
        "--write-gene-list; the search reads path, searchable and range.");
    int searchable = 0;
    for (const h::GeneEntry& g : genes) {
      searchable += g.searchable ? 1 : 0;
    }
    std::cout << "gene list written: " << writeGeneList << " (" << genes.size() << " entries, "
              << searchable << " searchable)\n";
    return out ? 0 : 1;
  }

  if (measure) {
    const h::Stage1Evaluation e = h::evaluateStage1(seed, options.stage1, csvPrefix);
    for (const h::Stage1Room& r : e.rooms) {
      std::cout << "=== room " << r.roomSeed << "\nlife 1 (" << options.stage1.life1Ticks
                << " ticks, fed every tick):\n"
                << h::formatRegulation(r.life1) << "life 2 (" << options.stage1.life2Ticks
                << " ticks, fed " << options.stage1.life2Schedule.onTicks << " on / "
                << options.stage1.life2Schedule.offTicks << " off):\n"
                << h::formatRegulation(r.life2) << "room " << r.roomSeed << ": life1 "
                << r.life1.score << ", life2 " << r.life2.score << "; audit drift on "
                << r.auditBadTicks << " ticks, cell ledgers off on " << r.ledgerBadCellTicks
                << " cell-ticks, sac byte-ticks " << r.sacByteTicks << "\n";
    }
    std::cout << "objectives (worst over rooms): life1 " << e.life1 << " (room "
              << e.rooms[e.life1WorstRoom].roomSeed << "), life2 " << e.life2 << " (room "
              << e.rooms[e.life2WorstRoom].roomSeed << ")" << (e.flagged() ? "; FLAGGED" : "")
              << "\ncost: " << e.ticks << " ticks in " << e.milliseconds << " ms ("
              << (e.ticks > 0 ? e.milliseconds / static_cast<double>(e.ticks) : 0.0)
              << " ms/tick), one thread\n";
    return 0;
  }

  h::SearchSpace space;
  if (!h::loadSearchSpace(genesPath, seed, space, &error)) {
    std::cerr << "evo-lab-search: " << error << '\n';
    return 1;
  }
  std::cout << "search space: " << space.genes.size() << " searchable genes of "
            << space.listedGenes << " listed";
  if (space.seedMismatches > 0) {
    std::cout << " (" << space.seedMismatches
              << " seeds differ from the file: the seed genome is not the list's)";
  }
  if (!space.missingFromFile.empty()) {
    std::cout << "; " << space.missingFromFile.size()
              << " genome values are not in the list (held at the seed)";
  }
  std::cout << "\npopulation " << options.population << ", generations " << options.generations
            << ", threads " << options.threads << ", seed " << options.seed << ", rooms";
  for (const std::uint64_t r : options.stage1.roomSeeds) {
    std::cout << ' ' << r;
  }
  std::cout << " on terrain "
            << (options.stage1.terrainFromRoom ? std::string("of each room")
                                               : std::to_string(options.stage1.terrainSeed))
            << ", out " << options.outDir << std::endl;
  options.log = &std::cout;
  try {
    if (!h::runSeedSearch(seed, space, options, &error)) {
      std::cerr << "evo-lab-search: " << error << '\n';
      return 1;
    }
  } catch (const std::exception& e) {
    std::cerr << "evo-lab-search: " << e.what() << '\n';
    return 1;
  }
  return 0;
}
