// evo-lab-search: the stage-1 seed search (D106), headless. See harness/SeedSearch.hpp.
//
//   evo-lab-search [--population N] [--generations G] [--threads T] [--seed S] [--out DIR]
//                  [--resume DIR/gen-gggg] [--genome PATH] [--genes PATH]
//                  [--supply X] [--ticks1 N] [--ticks2 N] [--feed-on N] [--feed-off N]
//                  [--seeds N | --rooms S1,S2,... | --fresh-rooms N] [--entropy-rates X1,X2,... | --entropy-rate X]
//                  [--stage 1|2|3|4] [--behaviour A|B] [--patch-distance X] [--patch-radius X]
//                  [--ticks-behaviour N] [--ticks-repro N] [--child-horizon N] [--feed bag|patch]
//                  [--seed-pool PATH[,PATH...]]
//   evo-lab-search --write-gene-list PATH [--genome PATH] [--stage N]   the draft gene list, then exit
//   evo-lab-search --measure [--genome PATH] [--csv PREFIX] [--seed S] [--seeds N] [--rooms ...]
//                                                  one evaluation, single thread
//
// Paths default to the repository layout (run from the repository root):
// data/genomes/gen0-kite.json and data/search/stage1-genes.json (stage 3: the seed genome's own
// stage-3 draft gene list, catalogGenes(seed, 3), unless --genes gives one).

#include "harness/GeneCatalog.hpp"
#include "harness/SeedSearch.hpp"
#include "harness/Stage1.hpp"
#include "sim/GenomeIO.hpp"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <exception>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

void printUsage() {
  std::cout
      << "evo-lab-search: the seed search (NSGA-II over the gene list, values only). Stage 1:\n"
         "objectives life 1 and life 2 regulation scores, budding blocked; stage 2: behaviour;\n"
         "stage 3: reproduction (budding on); stage 4: survival (parent and child, budding on,\n"
         "the parent fed on life 2's schedule)\n"
         "  --population N      population size (default 32)\n"
         "  --generations G     offspring generations after the first population (default 10)\n"
         "  --threads T         evaluation threads (default 1)\n"
         "  --seed S            the search's random seed (default 1)\n"
         "  --out DIR           output directory (default search-out)\n"
         "  --resume DIR        continue from a generation directory (DIR = <out>/gen-gggg)\n"
         "  --genome PATH       seed genome (default data/genomes/gen0-kite.json)\n"
         "  --genes PATH        gene list (default data/search/stage1-genes.json; stage 3: the\n"
         "                      seed genome's stage-3 draft list, as --write-gene-list --stage 3\n"
         "                      writes it)\n"
         "  --supply X          the world's supply, the vents' energon value a tick\n"
         "                      (default the seed, D141). The clean room runs at supply 0, so it\n"
         "                      changes no run; it is recorded, and a resume must match it\n"
         "  --ticks1 N          life 1 run length (default 5400 = 3 days)\n"
         "  --ticks2 N          life 2 run length (default 7200 = 4 days)\n"
         "  --feed-on N         life 2: ticks fed per period (default 900)\n"
         "  --feed-off N        life 2: ticks unfed per period (default 900)\n"
         "  --seeds N           clean rooms per evaluation, each objective the worst over them\n"
         "                      (default 3; D130): room 42, the base world, and N - 1 drawn from\n"
         "                      1..128 (never 42, never repeated) by --seed, once per search (D135)\n"
         "  --rooms S1,S2,...   the rooms explicitly, in this order (tests, reproduction; overrides\n"
         "                      --seeds). A room seed is the room's whole randomness: world, field\n"
         "                      and spawn\n"
         "  --fresh-rooms N     draw N new rooms every generation, gen 0 included (D226): each\n"
         "                      room seed fresh from outside the run (operating-system entropy and\n"
         "                      the clock), from 0..4294967295, so the copy dice change every\n"
         "                      generation; the whole population (carried parents and children) is\n"
         "                      scored on that generation's rooms only. Each generation's rooms are\n"
         "                      recorded (state.txt room_seeds, the log, the CSV columns): replay\n"
         "                      with --measure --rooms <recorded>. Excludes --seeds and --rooms\n"
         "  --terrain-seed S    the tank's terrain for every room (default 42); 'room': each\n"
         "                      room on its own seed's terrain (depth and shore differ too)\n"
         "  --entropy-rate X    the world's entropy rate, in (0, 1) (default 0.03, D138): every\n"
         "                      room runs at X and at twice X (D152, D153); each objective is the\n"
         "                      worst over rooms x rates. Recorded in state.txt (a resume with\n"
         "                      other rates is refused)\n"
         "  --entropy-rates X1,X2,...  the rates explicitly, each in (0, 1), the first the world's\n"
         "                      (one rate alone: a single-rate run, for measures)\n"
         "  --stage N           1 (homeostasis: life 1, life 2; default), 2 (behaviour, D158:\n"
         "                      the behaviour run with a food patch and life 2; objectives the\n"
         "                      share of the patch eaten, the share of the gap closed and\n"
         "                      life 2, never blended) or 3 (reproduction, D182: one fed\n"
         "                      clean-room run per room and rate with budding on; objectives\n"
         "                      the graded reproductive progress, 1 = a viable child alive at\n"
         "                      the child horizon, and the parent's homeostasis on the same\n"
         "                      run). Recorded in state.txt\n"
         "  --behaviour A|B     stage 2's test: A first steps (patch straight ahead of the mouth,\n"
         "                      default), B find the bearing (patch on a bearing drawn per room)\n"
         "  --patch-distance X  stage 2: the mouth at spawn to the patch's centre (default 4)\n"
         "  --patch-radius X    stage 2: the disk the patch's blobs land in (default 1.2)\n"
         "  --ticks-behaviour N stage 2: the behaviour run's length (default 1800 = 1 day)\n"
         "  --ticks-repro N     stage 3: the reproduction run's length (default 5400 = 3 days);\n"
         "                      a child born within it is followed for the child horizon\n"
         "  --child-horizon N   stage 3: ticks a child must live after its birth (default 1800\n"
         "                      = 1 day, D151)\n"
         "  --feed bag|patch    stage 3: how the parent is fed: bag (default) the feed bag at\n"
         "                      its mouth every tick; patch no bag, the stage-2 test-A patch\n"
         "                      (--patch-distance, --patch-radius) straight ahead of its mouth\n"
         "                      at spawn, one string a tick for the whole run. The child is not\n"
         "                      fed either way. Recorded in state.txt (a resume with another\n"
         "                      feed is refused)\n"
         "  --seed-pool P1,P2,...  genomes for the first population's diversity (D214): the first\n"
         "                      population is the seed, then one member per pool genome (the\n"
         "                      seed's architecture carrying the pool genome's value of every\n"
         "                      searched gene it has, clamped to the list's range; program values\n"
         "                      only if its program has the seed's structure), then the usual\n"
         "                      variations. Every pool genome must load. Recorded in state.txt\n"
         "                      (a resume must give the same pool)\n"
         "  --eta-c X, --eta-m X, --p-cross X, --p-mut X   NSGA-II operator parameters\n"
         "  --write-gene-list PATH   write the draft gene list of the seed genome and exit\n"
         "  --measure           evaluate the seed genome once (every room at every rate) and\n"
         "                      print the cost;\n"
         "                      the rooms as a search's (--seed, --seeds, --rooms)\n"
         "  --csv PREFIX        with --measure: write PREFIX_room<S>_e<rate>_life1.csv and\n"
         "                      _life2.csv (stage 3: _repro.csv and _parent.csv)\n";
}

}  // namespace

int main(int argc, char** argv) {
  namespace h = evolab::harness;
  h::SearchOptions options;
  std::string genomePath = "data/genomes/gen0-kite.json";
  std::string genesPath = "data/search/stage1-genes.json";
  bool genesGiven = false;
  std::string writeGeneList;
  std::string csvPrefix;
  bool measure = false;
  bool entropyRateGiven = false;   // --entropy-rate and --entropy-rates exclude each other
  bool entropyRatesGiven = false;
  std::vector<std::string> seedPoolPaths;  // D214
  bool seedsGiven = false;  // --seeds (D226: excludes --fresh-rooms)
  bool feedGiven = false;   // --feed (stage 3 only)
  bool horizonGiven = false;  // --child-horizon (stage 4's default is 3 days)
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
        genesGiven = true;
      } else if (arg == "--supply") {
        options.stage1.supply = std::stof(value());
        if (!(options.stage1.supply >= 0.0f)) {
          throw std::runtime_error("--supply must be 0 or more");
        }
      } else if (arg == "--ticks1") {
        options.stage1.life1Ticks = std::stoull(value());
      } else if (arg == "--ticks2") {
        options.stage1.life2Ticks = std::stoull(value());
      } else if (arg == "--feed-on") {
        options.stage1.life2Schedule.onTicks = std::stoi(value());
      } else if (arg == "--feed-off") {
        options.stage1.life2Schedule.offTicks = std::stoi(value());
      } else if (arg == "--seeds") {
        seedsGiven = true;
        options.stage1.roomCount = std::stoi(value());
        if (options.stage1.roomCount < 1 ||
            options.stage1.roomCount > static_cast<int>(h::kDrawnRoomSeedMax)) {
          throw std::runtime_error("--seeds must be 1.." + std::to_string(h::kDrawnRoomSeedMax));
        }
      } else if (arg == "--rooms") {
        const std::string list = value();
        options.stage1.roomSeeds.clear();
        std::size_t at = 0;
        while (at <= list.size()) {
          const std::size_t comma = std::min(list.find(',', at), list.size());
          const std::uint64_t room = std::stoull(list.substr(at, comma - at));
          for (const std::uint64_t r : options.stage1.roomSeeds) {
            if (r == room) {
              throw std::runtime_error("--rooms: room " + std::to_string(room) + " is repeated");
            }
          }
          options.stage1.roomSeeds.push_back(room);
          at = comma + 1;
        }
      } else if (arg == "--fresh-rooms") {
        options.freshRooms = std::stoi(value());
        if (options.freshRooms < 1) {
          throw std::runtime_error("--fresh-rooms must be 1 or more");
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
        throw std::runtime_error(arg + " was retired by D135: room 42 is the base room and the "
                                 "others are drawn from --seed; give rooms with --rooms");
      } else if (arg == "--entropy-rate") {
        if (entropyRatesGiven) {
          throw std::runtime_error("give --entropy-rate or --entropy-rates, not both");
        }
        const float rate = evolab::parseEntropyRate(value());
        // Every room also runs at twice the rate (D152, D153), and a rate must stay below 1.
        if (!(2.0f * rate < 1.0f)) {
          throw std::runtime_error("--entropy-rate must be below 0.5 (its stress rate, twice it, "
                                   "must be below 1); give single rates with --entropy-rates");
        }
        options.stage1.entropyRates = h::Stage1Params::worldAndStress(rate);
        entropyRateGiven = true;
      } else if (arg == "--entropy-rates") {
        if (entropyRateGiven) {
          throw std::runtime_error("give --entropy-rate or --entropy-rates, not both");
        }
        entropyRatesGiven = true;
        const std::string list = value();
        options.stage1.entropyRates.clear();
        std::size_t at = 0;
        while (at <= list.size()) {
          const std::size_t comma = std::min(list.find(',', at), list.size());
          const float rate = evolab::parseEntropyRate(list.substr(at, comma - at));
          for (const float r : options.stage1.entropyRates) {
            // Equal labels would name two column sets alike (entropyRateLabel).
            if (r == rate || h::entropyRateLabel(r) == h::entropyRateLabel(rate)) {
              throw std::runtime_error("--entropy-rates: rate " + h::entropyRateLabel(rate) +
                                       " is repeated");
            }
          }
          options.stage1.entropyRates.push_back(rate);
          at = comma + 1;
        }
      } else if (arg == "--stage") {
        options.stage1.stage = std::stoi(value());
        if (options.stage1.stage < 1 || options.stage1.stage > 4) {
          throw std::runtime_error("--stage must be 1, 2, 3 or 4");
        }
      } else if (arg == "--behaviour") {
        const std::string v = value();
        if (v == "A") {
          options.stage1.patch.test = h::BehaviourTest::FirstSteps;
        } else if (v == "B") {
          options.stage1.patch.test = h::BehaviourTest::FindBearing;
        } else {
          throw std::runtime_error("--behaviour must be A or B");
        }
      } else if (arg == "--patch-distance") {
        options.stage1.patch.distance = std::stof(value());
        if (!(options.stage1.patch.distance > 0.0f)) {
          throw std::runtime_error("--patch-distance must be above 0");
        }
      } else if (arg == "--patch-radius") {
        options.stage1.patch.radius = std::stof(value());
        if (!(options.stage1.patch.radius > 0.0f)) {
          throw std::runtime_error("--patch-radius must be above 0");
        }
      } else if (arg == "--ticks-behaviour") {
        options.stage1.behaviourTicks = std::stoull(value());
      } else if (arg == "--feed") {
        const std::string v = value();
        if (v == "bag") {
          options.stage1.reproFeed = h::ReproFeed::Bag;
        } else if (v == "patch") {
          options.stage1.reproFeed = h::ReproFeed::Patch;
        } else {
          throw std::runtime_error("--feed must be bag or patch");
        }
        feedGiven = true;
      } else if (arg == "--ticks-repro") {
        options.stage1.reproTicks = std::stoull(value());
        if (options.stage1.reproTicks == 0) {
          throw std::runtime_error("--ticks-repro must be above 0");
        }
      } else if (arg == "--child-horizon") {
        options.stage1.childHorizonTicks = std::stoull(value());
        horizonGiven = true;
        if (options.stage1.childHorizonTicks == 0) {
          throw std::runtime_error("--child-horizon must be above 0");
        }
      } else if (arg == "--eta-c") {
        options.nsga.etaCrossover = std::stod(value());
      } else if (arg == "--eta-m") {
        options.nsga.etaMutation = std::stod(value());
      } else if (arg == "--p-cross") {
        options.nsga.crossoverProbability = std::stod(value());
      } else if (arg == "--p-mut") {
        options.nsga.mutationProbability = std::stod(value());
      } else if (arg == "--seed-pool") {
        const std::string list = value();
        std::size_t at = 0;
        while (at <= list.size()) {
          const std::size_t comma = std::min(list.find(',', at), list.size());
          const std::string path = list.substr(at, comma - at);
          if (path.empty()) {
            throw std::runtime_error("--seed-pool: an empty path");
          }
          seedPoolPaths.push_back(path);
          at = comma + 1;
        }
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
  if (feedGiven && options.stage1.stage != 3) {
    std::cerr << "evo-lab-search: --feed is a stage-3 option (--stage 3)\n";
    return 2;
  }
  // Stage 4 (2026-12-15): the child horizon is 3 days unless given.
  if (options.stage1.stage == 4 && !horizonGiven) {
    options.stage1.childHorizonTicks = 3ull * evolab::kTicksPerDay;
  }
  // D135: the rooms, resolved once (drawn from --seed unless --rooms gave them). D226: fresh rooms
  // are drawn by the search, every generation.
  const bool roomsGiven = !options.stage1.roomSeeds.empty();
  const bool fresh = options.freshRooms > 0;
  if (fresh && (roomsGiven || seedsGiven)) {
    std::cerr << "evo-lab-search: --fresh-rooms excludes --rooms and --seeds\n";
    return 2;
  }
  if (fresh && (measure || !writeGeneList.empty())) {
    std::cerr << "evo-lab-search: --fresh-rooms is for a search (replay a generation's rooms with "
                 "--measure --rooms <its state.txt room_seeds>)\n";
    return 2;
  }
  if (!fresh) {
    options.stage1.roomSeeds = options.stage1.roomsFor(options.seed);
  }

  evolab::Genome seed;
  std::string error;
  if (!evolab::loadGenomeFile(genomePath, seed, &error)) {
    std::cerr << "evo-lab-search: cannot load the seed genome " << genomePath << ": " << error
              << '\n';
    return 1;
  }

  // D214: every pool genome must load (an error, never skipped).
  for (const std::string& path : seedPoolPaths) {
    h::SeedPoolGenome member;
    member.path = path;
    if (!evolab::loadGenomeFile(path, member.genome, &error)) {
      std::cerr << "evo-lab-search: cannot load the seed-pool genome " << path << ": " << error
                << '\n';
      return 1;
    }
    options.seedPool.push_back(std::move(member));
  }
  if (!options.seedPool.empty() && (measure || !writeGeneList.empty())) {
    std::cerr << "evo-lab-search: --seed-pool is for a search (not --measure or "
                 "--write-gene-list)\n";
    return 2;
  }

  if (!writeGeneList.empty()) {
    evolab::Genome copy = seed;
    const int stage = options.stage1.stage;
    const std::vector<h::GeneEntry> genes = h::catalogGenes(copy, stage);
    std::ofstream out(writeGeneList, std::ios::trunc);
    out << h::geneListToJson(
        genes, genomePath,
        "Stage-" + std::to_string(stage) +
            " gene list (D106" + (stage == 3 ? ", D182, D190" : "") +
            "), a DRAFT for Paul to prune: every heritable value of the seed "
            "genome, walked as law 3's census walks it (and each SET and ADD value of its "
            "program, D190), with its seed, its copy rule, a proposed search range and whether "
            "the stage searches it. Written by evo-lab-search --write-gene-list; the search "
            "reads path, searchable and range.",
        options.stage1.worldRate(), stage);
    int searchable = 0;
    for (const h::GeneEntry& g : genes) {
      searchable += g.searchable ? 1 : 0;
    }
    std::cout << "gene list written: " << writeGeneList << " (" << genes.size() << " entries, "
              << searchable << " searchable)\n";
    return out ? 0 : 1;
  }

  if (measure && options.stage1.stage == 4) {
    // 2026-12-15: the survival run per room and rate (runSurvival); --csv PREFIX writes
    // PREFIX_room<S>_e<rate>_survival.csv (a row every 25 ticks) and PREFIX_rooms.csv.
    h::Stage1Evaluation e;
    const auto start = std::chrono::steady_clock::now();
    for (const std::uint64_t room : options.stage1.roomSeeds) {
      for (const float rate : options.stage1.entropyRates) {
        h::Stage1Room r;
        r.roomSeed = room;
        r.entropyRate = rate;
        const std::string trace =
            csvPrefix.empty() ? std::string()
                              : csvPrefix + "_room" + std::to_string(room) + "_e" +
                                    h::entropyRateLabel(rate) + "_survival.csv";
        r.survival = h::runSurvival(seed, options.stage1, room, rate, &r, &r.repro, trace);
        e.rooms.push_back(r);
      }
    }
    h::finishStage1(e);
    h::finishSurvival(e);
    e.milliseconds =
        std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start)
            .count();
    std::cout << "stage 4 (survival): run length " << options.stage1.reproTicks
              << " (the time to give birth in; D250 pair criterion), child horizon "
              << options.stage1.childHorizonTicks << ", feed bag on "
              << options.stage1.life2Schedule.onTicks << " / off "
              << options.stage1.life2Schedule.offTicks << "\n";
    std::ofstream rooms;
    if (!csvPrefix.empty()) {
      rooms.open(csvPrefix + "_rooms.csv", std::ios::trunc);
      rooms << "room,rate,parent_survival,child_survival,budded,bud_start,gestation_end_tick,"
               "gestation_end,window_first,window_last,parent_alive_ticks,parent_death_tick,"
               "birth_tick,child_alive_ticks,child_death_tick,births,buds,resorbed,"
               "births_unviable,birth_score,parent_intake,ticks_run,audit_bad_ticks,"
               "ledger_bad_cell_ticks,pair,own_births,hub_node,hub_fill_thr,hub_cap,hub_cord_socket,"
               "t0_care_fill,t0_exp_fill,t0_cord,t0_s0,t1_care_fill,t1_exp_fill,t1_cord,t1_s0\n";
    }
    for (const h::Stage1Room& r : e.rooms) {
      const h::SurvivalOutcome& v = r.survival;
      std::cout << "  room " << r.roomSeed << " at " << h::entropyRateLabel(r.entropyRate)
                << ": parent_survival " << v.parentSurvival << " (" << v.parentAliveTicks
                << " of ticks " << v.windowFirst << ".." << v.windowLast << "; "
                << (v.budded ? "first bud at " + std::to_string(v.budStartTick) +
                                   ", its gestation ended " + v.gestationEnd + " at " +
                                   std::to_string(v.gestationEndTick) + ", hub " +
                                   std::to_string(v.hubNode) + " fill threshold " +
                                   std::to_string(v.hubFillThreshold) + " cap " +
                                   std::to_string(v.hubCapacity)
                             : std::string("never budded"))
                << ", parent death "
                << (v.parentDeathTick ? std::to_string(v.parentDeathTick) : std::string("-"))
                << "), child_survival " << v.childSurvival << " ("
                << (v.birthTick ? "pair " + std::to_string(v.pair) + " of " +
                                      std::to_string(v.ownBirths) + " births, born " +
                                      std::to_string(v.birthTick) + ", alive " +
                                      std::to_string(v.childAliveTicks) + " ticks, died " +
                                      (v.childDeathTick ? std::to_string(v.childDeathTick)
                                                        : std::string("-"))
                                : std::string("no child"))
                << "); buds " << v.budsStarted << ", births " << v.births << ", resorbed "
                << v.resorbed << ", unviable " << v.birthsUnviable << ", birth score "
                << v.birthScore << ", intake " << v.parentIntake << ", ran " << v.ticksRun
                << " ticks; audit drift on " << r.auditBadTicks << " ticks, ledgers off "
                << r.ledgerBadCellTicks << "\n";
      if (rooms.is_open()) {
        rooms << r.roomSeed << ',' << h::entropyRateLabel(r.entropyRate) << ','
              << v.parentSurvival << ',' << v.childSurvival << ',' << (v.budded ? 1 : 0) << ','
              << v.budStartTick << ',' << v.gestationEndTick << ',' << v.gestationEnd << ','
              << v.windowFirst << ',' << v.windowLast << ',' << v.parentAliveTicks << ','
              << v.parentDeathTick << ',' << v.birthTick << ',' << v.childAliveTicks << ','
              << v.childDeathTick << ',' << v.births << ',' << v.budsStarted << ','
              << v.resorbed << ',' << v.birthsUnviable << ',' << v.birthScore << ','
              << v.parentIntake << ',' << v.ticksRun << ',' << r.auditBadTicks << ','
              << r.ledgerBadCellTicks << ',' << v.pair << ',' << v.ownBirths << ','
              << v.hubNode << ',' << v.hubFillThreshold << ',' << v.hubCapacity << ','
              << v.hubCordSocket;
        for (const auto& t : v.hubTemplate) {
          for (const long x : t) {
            rooms << ',' << x;
          }
        }
        rooms << '\n';
      }
    }
    std::cout << "objectives: parent_survival " << e.parentSurvival << " (mean over rooms x rates; worst room "
              << e.rooms[e.parentSurvivalWorstRoom].roomSeed << " at "
              << h::entropyRateLabel(e.rooms[e.parentSurvivalWorstRoom].entropyRate)
              << "), child_survival " << e.childSurvival << " (mean over rooms x rates)"
              << (e.flagged() ? "; FLAGGED" : "") << "\ncost: " << e.ticks << " ticks in "
              << e.milliseconds << " ms, one thread\n";
    return 0;
  }

  if (measure) {
    std::cout << "rooms";
    for (const std::uint64_t r : options.stage1.roomSeeds) {
      std::cout << ' ' << r;
    }
    std::cout << (roomsGiven ? " (given)" : " (42 and drawn from seed " +
                                                std::to_string(options.seed) + ", D135)")
              << ", entropy rates";
    for (const float r : options.stage1.entropyRates) {
      std::cout << ' ' << h::entropyRateLabel(r);
    }
    std::cout << '\n';
    const h::Stage1Evaluation e = h::evaluateStage1(seed, options.stage1, csvPrefix);
    for (const h::Stage1Room& r : e.rooms) {
      const std::string at = "room " + std::to_string(r.roomSeed) + " at entropy rate " +
                             h::entropyRateLabel(r.entropyRate);
      if (options.stage1.stage == 3) {
        const h::ReproFeedAccount& f = r.feed;
        std::cout << "=== " << at << "\nreproduction (" << options.stage1.reproTicks
                  << " ticks, fed by the " << h::reproFeedName(f.feed)
                  << ", budding on, child horizon " << options.stage1.childHorizonTicks
                  << "): " << h::formatReproOutcome(r.repro) << "parent on the same run:\n"
                  << h::formatRegulation(r.parent) << at << ": progress "
                  << r.repro.progress.score << " (furthest " << h::reproStageName(r.repro.progress.stage)
                  << " at tick " << r.repro.progress.tick << "; child "
                  << (r.repro.birthTick == 0 ? std::string("none")
                                             : r.repro.childSurvived ? std::string("survived")
                                                                     : std::string("died"))
                  << "), homeostasis " << r.parent.score << "; audit drift on "
                  << r.auditBadTicks << " ticks, cell ledgers off on " << r.ledgerBadCellTicks
                  << " cell-ticks\n"
                  << at << ": feed " << h::reproFeedName(f.feed) << " (bag on the parent "
                  << (f.bagAttached ? "yes" : "no");
        if (f.patchPlaced) {
          std::cout << "; patch at (" << f.patchCentreX << ", " << f.patchCentreZ << "), gap "
                    << f.patchGapStart << " -> min " << f.patchGapMin << ", " << f.blobsLaid
                    << " blobs laid (" << f.patchLaid << " units)";
        }
        std::cout << "); parent intake " << f.intakePerTick() << " a tick over "
                  << f.runTicks << " ticks (" << f.parentIntake << " units; from the patch "
                  << f.patchEatenPerTick() << " a tick), mouth at the patch "
                  << f.atPatchShare() << " of ticks; child "
                  << (r.repro.birthTick == 0
                          ? std::string("none")
                          : "intake " + std::to_string(f.childIntake) + " over " +
                                std::to_string(f.childTicks) + " ticks, from the patch " +
                                std::to_string(f.childPatchEaten) +
                                (f.childAtePatch() ? " (ATE from the patch, first at age " +
                                                         std::to_string(f.childFirstPatchEatTick) +
                                                         ")"
                                                   : " (did not eat from the patch)") +
                                ", mouth at the patch " + std::to_string(f.childAtPatchTicks) +
                                " ticks")
                  << "\n";
        continue;
      }
      if (options.stage1.stage == 2) {
        const h::BehaviourScore& b = r.behaviour;
        std::cout << "=== " << at << "\nbehaviour " << static_cast<char>(options.stage1.patch.test)
                  << " (" << options.stage1.behaviourTicks << " ticks, patch at "
                  << options.stage1.patch.distance << ", radius " << options.stage1.patch.radius
                  << ", bearing " << b.bearing << "): eaten share " << b.eatenShare
                  << ", approach " << b.approach << " (gap "
                  << b.gapStart << " -> min " << b.gapMin << ", end " << b.gapEnd << "; eaten "
                  << b.eaten << " of " << b.laid << " laid, intake " << b.intake
                  << ", zone drop " << b.zoneDrop << ", first eat tick " << b.firstEatTick
                  << ", alive " << b.bodyAliveAtEnd << ")\nlife 2:\n"
                  << h::formatRegulation(r.life2) << at << ": eaten share " << b.eatenShare
                  << ", approach " << b.approach << ", life2 " << r.life2.score << "; audit drift on " << r.auditBadTicks
                  << " ticks, cell ledgers off on " << r.ledgerBadCellTicks
                  << " cell-ticks, sac byte-ticks " << r.sacByteTicks << "\n";
        continue;
      }
      std::cout << "=== " << at << "\nlife 1 (" << options.stage1.life1Ticks
                << " ticks, fed every tick):\n"
                << h::formatRegulation(r.life1) << "life 2 (" << options.stage1.life2Ticks
                << " ticks, fed " << options.stage1.life2Schedule.onTicks << " on / "
                << options.stage1.life2Schedule.offTicks << " off):\n"
                << h::formatRegulation(r.life2) << at << ": life1 "
                << r.life1.score << ", life2 " << r.life2.score << "; audit drift on "
                << r.auditBadTicks << " ticks, cell ledgers off on " << r.ledgerBadCellTicks
                << " cell-ticks, sac byte-ticks " << r.sacByteTicks << "\n";
    }
    if (options.stage1.stage == 3) {
      // D182: a per-room breakdown table, then the objectives.
      std::cout << "breakdown (room, rate: furthest stage, first at tick, child survival; "
                   "progress (the birth score, D211), homeostasis):\n";
      for (const h::Stage1Room& r : e.rooms) {
        std::cout << "  room " << r.roomSeed << " at " << h::entropyRateLabel(r.entropyRate)
                  << ": stage " << static_cast<int>(r.repro.progress.stage) << " ("
                  << h::reproStageName(r.repro.progress.stage) << ", fraction "
                  << r.repro.progress.fraction << ") at tick " << r.repro.progress.tick
                  << "; child "
                  << (r.repro.birthTick == 0
                          ? std::string("none")
                          : "born tick " + std::to_string(r.repro.birthTick) + ", " +
                                (r.repro.childSurvived ? "survived" : "died at age " +
                                                                          std::to_string(r.repro.childAge)))
                  << "; progress " << r.repro.progress.score << " (plan "
                  << r.repro.progress.planAchieved << " of " << r.repro.progress.planSteps
                  << " steps: cells " << r.repro.progress.planCells << " of "
                  << r.repro.progress.planCellsPlanned << ", axon growth "
                  << r.repro.progress.planAxonGrowth << " of " << r.repro.progress.planAxons
                  << ", readiness " << r.repro.progress.readiness << " of "
                  << r.repro.progress.launchChecks << ", child health "
                  << r.repro.progress.childHealth << "), homeostasis " << r.parent.score
                  << "; births " << r.repro.end.births << ", child healthy at the horizon "
                  << (r.repro.birthTick == 0 ? "-" : r.repro.childSurvived ? "yes" : "no")
                  << ", parent alive " << (r.repro.parentAliveAtEnd ? "yes" : "no") << ", feed "
                  << h::reproFeedName(r.feed.feed) << ", intake " << r.feed.intakePerTick()
                  << " a tick, at the patch " << r.feed.atPatchShare() << ", child ate from the patch "
                  << (r.repro.birthTick == 0 ? "-" : r.feed.childAtePatch() ? "yes" : "no")
                  << "\n";
      }
      if (!csvPrefix.empty()) {
        // 2026-12-10: one row per room and rate (the per-tick series are the _repro and _parent
        // CSVs).
        const std::string path = csvPrefix + "_rooms.csv";
        std::ofstream rooms(path, std::ios::trunc);
        rooms << "room,rate,feed,birth_score,furthest_stage,furthest_stage_name,stage_tick,"
                 "buds,births,birth_tick,child_healthy_at_horizon,child_age,child_alive,"
                 "parent_alive,homeostasis,parent_intake_per_tick,parent_intake,"
                 "parent_patch_eaten_per_tick,parent_at_patch_share,run_ticks,bag_attached,"
                 "patch_x,patch_z,patch_gap_start,patch_gap_min,blobs_laid,patch_laid,"
                 "child_ticks,child_intake,child_patch_eaten,child_ate_patch,"
                 "child_first_patch_eat_age,child_at_patch_ticks,audit_bad_ticks,"
                 "ledger_bad_cell_ticks\n";
        rooms.precision(9);
        for (const h::Stage1Room& r : e.rooms) {
          const h::ReproFeedAccount& f = r.feed;
          rooms << r.roomSeed << ',' << h::entropyRateLabel(r.entropyRate) << ','
                << h::reproFeedName(f.feed) << ',' << r.repro.progress.score << ','
                << static_cast<int>(r.repro.progress.stage) << ','
                << '"' << h::reproStageName(r.repro.progress.stage) << '"' << ','
                << r.repro.progress.tick
                << ',' << r.repro.end.budsStarted << ',' << r.repro.end.births << ','
                << r.repro.birthTick << ',' << (r.repro.childSurvived ? 1 : 0) << ','
                << r.repro.childAge << ',' << (r.repro.childAliveAtEnd ? 1 : 0) << ','
                << (r.repro.parentAliveAtEnd ? 1 : 0) << ',' << r.parent.score << ','
                << f.intakePerTick() << ',' << f.parentIntake << ',' << f.patchEatenPerTick()
                << ',' << f.atPatchShare() << ',' << f.runTicks << ',' << (f.bagAttached ? 1 : 0)
                << ',' << f.patchCentreX << ',' << f.patchCentreZ << ',' << f.patchGapStart << ','
                << f.patchGapMin << ',' << f.blobsLaid << ',' << f.patchLaid << ','
                << f.childTicks << ',' << f.childIntake << ',' << f.childPatchEaten << ','
                << (f.childAtePatch() ? 1 : 0) << ',' << f.childFirstPatchEatTick << ','
                << f.childAtPatchTicks << ',' << r.auditBadTicks << ',' << r.ledgerBadCellTicks
                << '\n';
        }
        std::cout << "rooms CSV: " << path << '\n';
      }
      std::cout << "objectives: repro progress " << e.progress
                << " (mean over rooms x rates, D197; lowest in room " << e.rooms[e.progressWorstRoom].roomSeed << " at "
                << h::entropyRateLabel(e.rooms[e.progressWorstRoom].entropyRate)
                << "), homeostasis " << e.homeostasis << " (worst, room "
                << e.rooms[e.homeostasisWorstRoom].roomSeed << " at "
                << h::entropyRateLabel(e.rooms[e.homeostasisWorstRoom].entropyRate) << ")"
                << (e.flagged() ? "; FLAGGED" : "") << "\ncost: " << e.ticks << " ticks in "
                << e.milliseconds << " ms ("
                << (e.ticks > 0 ? e.milliseconds / static_cast<double>(e.ticks) : 0.0)
                << " ms/tick), one thread\n";
      return 0;
    }
    if (options.stage1.stage == 2) {
      std::cout << "objectives (worst over rooms x rates): eaten share " << e.eatenShare
                << " (room " << e.rooms[e.eatenWorstRoom].roomSeed << " at "
                << h::entropyRateLabel(e.rooms[e.eatenWorstRoom].entropyRate) << "), approach "
                << e.approach << " (room " << e.rooms[e.approachWorstRoom].roomSeed << " at "
                << h::entropyRateLabel(e.rooms[e.approachWorstRoom].entropyRate) << "), ";
    } else {
      std::cout << "objectives (worst over rooms x rates): life1 " << e.life1 << " (room "
                << e.rooms[e.life1WorstRoom].roomSeed << " at "
                << h::entropyRateLabel(e.rooms[e.life1WorstRoom].entropyRate) << "), ";
    }
    std::cout << "life2 " << e.life2 << " (room " << e.rooms[e.life2WorstRoom].roomSeed << " at "
              << h::entropyRateLabel(e.rooms[e.life2WorstRoom].entropyRate) << ")"
              << (e.flagged() ? "; FLAGGED" : "")
              << "\ncost: " << e.ticks << " ticks in " << e.milliseconds << " ms ("
              << (e.ticks > 0 ? e.milliseconds / static_cast<double>(e.ticks) : 0.0)
              << " ms/tick), one thread\n";
    return 0;
  }

  h::SearchSpace space;
  if (options.stage1.stage >= 3 && !genesGiven) {
    // D182: stage 3's default list is the seed's own stage-3 draft (the budding genes and the
    // program's SET and ADD values open, D190), read back through the same loader.
    evolab::Genome copy = seed;
    const std::string draft = h::geneListToJson(h::catalogGenes(copy, 3), genomePath,
                                                "stage-3 draft (in memory)",
                                                options.stage1.worldRate(), 3);
    if (!h::searchSpaceFromJson(draft, seed, space, &error)) {
      std::cerr << "evo-lab-search: the stage-3 draft gene list: " << error << '\n';
      return 1;
    }
    std::cout << "gene list: the seed genome's stage-3 draft (catalogGenes(seed, 3); write it with "
                 "--write-gene-list PATH --stage 3 to prune it)\n";
  } else if (!h::loadSearchSpace(genesPath, seed, space, &error)) {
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
  if (!space.structuralIgnored.empty()) {
    std::cout << "\nwarning: the gene list marks " << space.structuralIgnored.size()
              << " structural entries searchable (e.g. " << space.structuralIgnored.front()
              << "); the search keeps the seed's architecture and never searches them "
                 "(Paul 2026-12-02): regenerate the list with --write-gene-list";
  }
  std::cout << "\npopulation " << options.population << ", generations " << options.generations
            << ", threads " << options.threads << ", seed " << options.seed << ", rooms";
  for (const std::uint64_t r : options.stage1.roomSeeds) {
    std::cout << ' ' << r;
  }
  std::cout << (fresh ? " " + std::to_string(options.freshRooms) +
                            " fresh every generation (D226)"
                : roomsGiven ? std::string(" (given)")
                             : std::string(" (42 and drawn, D135)"));
  std::cout << " on terrain "
            << (options.stage1.terrainFromRoom ? std::string("of each room")
                                               : std::to_string(options.stage1.terrainSeed))
            << ", entropy rates";
  for (const float r : options.stage1.entropyRates) {
    std::cout << ' ' << h::entropyRateLabel(r);
  }
  std::cout << ", out " << options.outDir;
  if (!options.seedPool.empty()) {
    std::cout << ", seed pool";
    for (const h::SeedPoolGenome& p : options.seedPool) {
      std::cout << ' ' << p.path;
    }
  }
  std::cout << std::endl;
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
