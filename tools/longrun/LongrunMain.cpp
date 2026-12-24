// evo-lab-longrun: the long open-world run of the vent world (overnight measuring tool, 2026-12-14).
//
// The plain open world as evo-lab --headless --founders makes it on a seed (terrain, tide, vents,
// rot, the field's byte cap for the camper count; the founder set seeded by harness::seedFounders),
// with NO feed bag, run N ticks. The tool only reads the sim; sim behaviour is unchanged.
//
//   evo-lab-longrun --founders SET --seed N --out DIR [--ticks N] [--snap-days D] [--campers N]
//                   [--supply X] [--entropy-rate X] [--max-wall-secs S]
//
// Output, all under DIR (written as the run goes, so a killed run loses at most a day):
//   days.csv     one row per sim day (1,800 ticks): population, campers, births / deaths / splits
//                that day, cumulative births, max and mean generation depth (founders 0), founder
//                lineages alive and each lineage's share, mean body size (live cells), bodies with
//                a live cell within 2 units of an open vent, energon bitten that day (field value
//                and the population's intake in units), field objects and bytes, ms a tick, the
//                population ledger drift and the field ledger drift, RSS.
//   events.csv   one row per new organism: tick, id, parent id, origin, founder member, generation,
//                four_types (1 when it holds all four cell types alive as it appears),
//                pedigree_parent (a birth: the creature that owned the budding computer, D263;
//                0 for every other origin).
//   history/     genome snapshots in the seed search's history format, which evo-lab-panel
//                history reads: gen-0000 = tick 0 (the seeded population; ids 1..13 are one
//                organism of each founder member, in member order, so the panel's "founders" are
//                the 13 members: "seed" = member 0, the pool = members 1..12), gen-0001.. = every
//                --snap-days days and the end. Each gen-NNNN holds population/ind-ID.json (the
//                carried plan, carriedGenome), population.csv and state.txt.
//   snapshots.csv  history generation -> day, tick, members.
//   summary.txt  the run's settings, the build stamp, the end state.
//
// --max-wall-secs: stop cleanly (last day row, a final snapshot) when wall time passes S seconds
// (with --checkpoint-every, a checkpoint is written there too, so the run can be resumed).
//
// Checkpoints (2026-12-16, BRIEF-checkpoint; sim/CamperCheckpoint.hpp):
//   --checkpoint-every DAYS  every DAYS sim days (at the day's end, after its row and snapshot),
//                            save the campers to DIR/ckpt-tNNNNNNNNN.json; the last 2 are kept.
//   --checkpoint-dir DIR     where (default OUT/checkpoints).
//   --resume FILE            restore the campers and the tick from FILE and carry on to --ticks
//                            (the total), appending to OUT's CSVs (rows after the checkpoint's
//                            tick, from a run that went on past it, are dropped first). Give the
//                            run's own --founders/--bodies, --seed and --out; the seed, campers,
//                            supply and entropy rate must match the checkpoint's. The world is
//                            rebuilt from its seed and ticked to the checkpoint's tick; the field
//                            starts fresh (Paul: the free energon and the attached poops are not
//                            saved; the vents refill it), so the field drift is counted from the
//                            resume. The tool's own counters (lineage tags, births, deaths,
//                            snapshot generation) ride in the checkpoint's "extra".
//   days.csv's last column, resumed_at_tick, is the resume's tick on the first row after a resume
//   (0 on every other row).

#include "build_stamp.hpp"
#include "harness/FounderSet.hpp"
#include "sim/BarrenWorld.hpp"
#include "sim/CamperCheckpoint.hpp"
#include "sim/MemoryAudit.hpp"
#include "sim/CellPopulation.hpp"
#include "sim/DayCycle.hpp"
#include "sim/Energon.hpp"
#include "sim/Genome.hpp"
#include "sim/GenomeIO.hpp"
#include "sim/OrganismParthenogenesis.hpp"
#include "sim/SimConfig.hpp"
#include "sim/StemPhysics.hpp"
#include "sim/WorldConstants.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <stdexcept>
#include <sstream>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

using namespace evolab;
namespace fs = std::filesystem;

namespace {

struct Options {
  std::string founders;
  std::uint64_t seed = 42;
  bool seedGiven = false;
  std::uint64_t ticks = 180000;
  int snapDays = 10;
  int campers = 60;
  float supply = kSupplySeed;
  float entropyRate = kEntropyRate;
  std::string out;
  double maxWallSecs = 0.0;
  // --stop-floor N --stop-every T (2026-12-15, ARK 1 voyage): at every T-tick leg end, stop if the
  // population (living bodies: a live cell) is N or fewer. Measurement only.
  int stopFloor = -1;
  std::uint64_t stopEvery = 0;
  bool traceHusks = false;
  std::uint32_t traceOrg = 0;
  int traceEvery = 50;
  // --trace-mothers N (2026-12-15, hunger search; measurement only): every N ticks, one row per
  // gestating organism (buds > 0) to DIR/mothers.csv: hub store, capacity, fill reading, fill
  // threshold, fill bit heard, winning template, its valve on the placenta's join and the join's
  // carry (the hub's line to its bud: the join since 2026-12-19, the cord before; columns
  // tmpl_join_drive, join_carried).
  int traceMothers = 0;
  // --trace-life N (2026-12-15, ind944 brief; measurement only): every N ticks, one row per
  // organism with its alive flag set to DIR/life.csv: lineage, own/bud live cells and stores,
  // cumulative ingested over its cells, centroid, distance to the nearest open vent, wet share,
  // bud start and build progress.
  int traceLife = 0;
  // Probe (a cheat, measurement only): on the listed organisms' computer cells, every tick, set
  // the fill sense threshold and/or template 1's expected own fill.
  std::vector<std::uint32_t> probeOrgs;
  int probeThr = -1;
  int probeHungerExp = -1;
  bool probeFillOnly = false;
  long probeCap = -1;
  bool probeForage = false;
  // --bodies FILE (2026-12-16, passage brief; seeding only): one genome path per line, one body
  // each, in order (not drawn from a set). The sites are seedGenomes' (the camper spawn sites of
  // the seed); each body is then placed at its site with seedGenomeAt. Lineage tag founder = the
  // body's line index in FILE. Replaces --founders.
  std::string bodies;
  // --end-dump (passage brief; measurement only): at the end, DIR/end.csv (every organism with the
  // alive flag: own live cells by type, viable = the four types among its own live cells, as
  // releaseBud's hasFourTypes) and DIR/viable/ind-<id>.json (carriedGenome) for each viable body.
  bool endDump = false;
  // --save-births (2026-12-21, D261; measurement only): DIR/births/ind-<id>.json (carriedGenome) for
  // every new body of origin birth that holds all four cell types as it appears, so a breeder that
  // dies before the end can still be a parent in a lineage-scored search.
  bool saveBirths = false;
  // --trace-buds (2026-12-17, ARK 5 trace brief; measurement only): DIR/buds.csv, one row per bud
  // when it ends (or is still carried at the run's end), and DIR/sacs.csv, one row per bud sac when
  // it ends (built into a placenta, or gone).
  bool traceBuds = false;
  // --checkpoint-at-end (2026-12-17, ARK 5 trace brief; measurement only): a checkpoint at the
  // last tick, as a wall stop writes one, so a replay can resume at an exact tick.
  bool checkpointAtEnd = false;
  // Checkpoints (2026-12-16).
  int checkpointEvery = 0;
  std::string checkpointDir;
  std::string resume;
};

void usage() {
  std::cout << "evo-lab-longrun --founders SET --seed N --out DIR [--ticks N] [--snap-days D]\n"
               "                [--campers N] [--supply X] [--entropy-rate X] [--max-wall-secs S]\n"
               "                [--stop-floor N --stop-every T]  (stop at a T-tick leg end if pop <= N)\n"
               "                [--checkpoint-every DAYS] [--checkpoint-dir DIR] [--resume FILE]\n"
               "The plain open world (founders, no feed bag), measured per sim day, with genome\n"
               "snapshots in the search's history format (evo-lab-panel history --run DIR/history).\n";
}

Options parseArgs(int argc, char** argv) {
  Options o;
  for (int i = 1; i < argc; ++i) {
    const std::string arg = argv[i];
    auto next = [&]() -> std::string {
      if (i + 1 >= argc) {
        throw std::runtime_error(arg + " needs a value");
      }
      return argv[++i];
    };
    if (arg == "--help" || arg == "-h") {
      usage();
      std::exit(0);
    } else if (arg == "--founders") {
      o.founders = next();
    } else if (arg == "--seed") {
      o.seed = std::stoull(next());
      o.seedGiven = true;
    } else if (arg == "--ticks") {
      o.ticks = std::stoull(next());
    } else if (arg == "--snap-days") {
      o.snapDays = std::max(1, std::stoi(next()));
    } else if (arg == "--campers") {
      o.campers = std::stoi(next());
    } else if (arg == "--supply") {
      o.supply = std::stof(next());
    } else if (arg == "--entropy-rate") {
      o.entropyRate = parseEntropyRate(next());
    } else if (arg == "--out") {
      o.out = next();
    } else if (arg == "--probe-orgs") {
      std::stringstream ss(next());
      std::string tok;
      while (std::getline(ss, tok, ',')) {
        o.probeOrgs.push_back(static_cast<std::uint32_t>(std::stoul(tok)));
      }
    } else if (arg == "--probe-fill-only") {
      o.probeFillOnly = true;
    } else if (arg == "--probe-forage") {
      o.probeForage = true;
    } else if (arg == "--probe-cap") {
      o.probeCap = std::stol(next());
    } else if (arg == "--probe-thr") {
      o.probeThr = std::stoi(next());
    } else if (arg == "--probe-hunger-exp") {
      o.probeHungerExp = std::stoi(next());
    } else if (arg == "--trace-org") {
      o.traceOrg = static_cast<std::uint32_t>(std::stoul(next()));
    } else if (arg == "--trace-every") {
      o.traceEvery = std::max(1, std::stoi(next()));
    } else if (arg == "--trace-mothers") {
      o.traceMothers = std::max(1, std::stoi(next()));
    } else if (arg == "--trace-life") {
      o.traceLife = std::max(1, std::stoi(next()));
    } else if (arg == "--bodies") {
      o.bodies = next();
    } else if (arg == "--trace-buds") {
      o.traceBuds = true;
    } else if (arg == "--checkpoint-at-end") {
      o.checkpointAtEnd = true;
    } else if (arg == "--save-births") {
      o.saveBirths = true;
    } else if (arg == "--end-dump") {
      o.endDump = true;
    } else if (arg == "--trace-husks") {
      o.traceHusks = true;
    } else if (arg == "--stop-floor") {
      o.stopFloor = std::stoi(next());
    } else if (arg == "--stop-every") {
      o.stopEvery = std::stoull(next());
    } else if (arg == "--checkpoint-every") {
      o.checkpointEvery = std::stoi(next());
      if (o.checkpointEvery < 1) {
        throw std::runtime_error("--checkpoint-every needs a whole number of days >= 1");
      }
    } else if (arg == "--checkpoint-dir") {
      o.checkpointDir = next();
    } else if (arg == "--resume") {
      o.resume = next();
    } else if (arg == "--max-wall-secs") {
      o.maxWallSecs = std::stod(next());
    } else {
      throw std::runtime_error("unknown option " + arg);
    }
  }
  if ((o.founders.empty() && o.bodies.empty()) || !o.seedGiven || o.out.empty()) {
    throw std::runtime_error("--founders (or --bodies), --seed and --out are required");
  }
  if (!o.checkpointDir.empty() && o.checkpointEvery == 0) {
    throw std::runtime_error("--checkpoint-dir needs --checkpoint-every");
  }
  if (o.checkpointEvery > 0 && o.checkpointDir.empty()) {
    o.checkpointDir = (fs::path(o.out) / "checkpoints").string();
  }
  if ((o.stopFloor >= 0) != (o.stopEvery > 0)) {
    throw std::runtime_error("--stop-floor and --stop-every go together");
  }
  return o;
}

std::string fmt(double v, int decimals = 3) {
  if (!std::isfinite(v)) {
    return "nan";
  }
  char buf[64];
  std::snprintf(buf, sizeof buf, "%.*f", decimals, v);
  return buf;
}

long rssMb() {
  std::ifstream in("/proc/self/status");
  std::string line;
  while (std::getline(in, line)) {
    if (line.rfind("VmRSS:", 0) == 0) {
      return std::stol(line.substr(6)) / 1024;
    }
  }
  return -1;
}

const char* originName(OrganismOrigin o) {
  switch (o) {
    case OrganismOrigin::Gen0: return "gen0";
    case OrganismOrigin::Birth: return "birth";
    case OrganismOrigin::Split: return "split";
    case OrganismOrigin::ColonySeparation: return "colony_separation";
    case OrganismOrigin::Fusion: return "fusion";
  }
  return "?";
}

struct Tag {
  int founder = -1;  // founder member index (-1: unknown parent)
  int generation = 0;
};

// The tool's state in a checkpoint's "extra" (written and read only here): numbers after a key.
std::vector<long long> numbersAfter(const std::string& text, const std::string& key) {
  const std::size_t k = text.find("\"" + key + "\":");
  if (k == std::string::npos) {
    throw std::runtime_error("checkpoint extra: no " + key);
  }
  std::size_t p = k + key.size() + 3;
  std::vector<long long> out;
  int depth = 0;
  while (p < text.size()) {
    const char c = text[p];
    if (c == '[') {
      ++depth;
      ++p;
    } else if (c == ']') {
      --depth;
      ++p;
      if (depth <= 0) {
        break;
      }
    } else if (c == '-' || (c >= '0' && c <= '9')) {
      std::size_t used = 0;
      out.push_back(std::stoll(text.substr(p), &used));
      p += used;
      if (depth == 0) {
        break;
      }
    } else if (c == ',' && depth == 0) {
      break;
    } else {
      ++p;
    }
  }
  return out;
}
std::string stringAfter(const std::string& text, const std::string& key) {
  const std::size_t k = text.find("\"" + key + "\":\"");
  if (k == std::string::npos) {
    throw std::runtime_error("checkpoint extra: no " + key);
  }
  const std::size_t b = k + key.size() + 4;
  const std::size_t e = text.find('"', b);
  return text.substr(b, e - b);
}
std::string jsonString(const std::string& s) {
  std::string out = "\"";
  for (const char c : s) {
    if (c == '"' || c == '\\') {
      out += '\\';
    }
    out += c;
  }
  return out + "\"";
}

// Keep the CSV's header and its rows whose tick (column `col`) is at most `tick` (a resume drops
// what a run wrote past its checkpoint). Returns the rows dropped.
int truncateCsvAfter(const fs::path& path, int col, std::uint64_t tick) {
  std::ifstream in(path);
  if (!in) {
    return 0;
  }
  std::vector<std::string> keep;
  std::string line;
  int dropped = 0;
  bool header = true;
  while (std::getline(in, line)) {
    if (header) {
      keep.push_back(line);
      header = false;
      continue;
    }
    std::stringstream ss(line);
    std::string cell;
    for (int i = 0; i <= col && std::getline(ss, cell, ','); ++i) {
    }
    std::uint64_t v = 0;
    try {
      v = std::stoull(cell);
    } catch (...) {
      v = 0;
    }
    if (v <= tick) {
      keep.push_back(line);
    } else {
      ++dropped;
    }
  }
  in.close();
  std::ofstream out(path, std::ios::trunc);
  for (const std::string& l : keep) {
    out << l << '\n';
  }
  return dropped;
}

std::string genName(int g) {
  char name[32];
  std::snprintf(name, sizeof name, "gen-%04d", g);
  return name;
}

}  // namespace

int main(int argc, char** argv) {
  Options opt;
  try {
    opt = parseArgs(argc, argv);
  } catch (const std::exception& e) {
    std::cerr << "evo-lab-longrun: " << e.what() << "\n";
    usage();
    return 2;
  }
  const auto wallStart = std::chrono::steady_clock::now();
  const auto wallSecs = [&] {
    return std::chrono::duration<double>(std::chrono::steady_clock::now() - wallStart).count();
  };

  harness::FounderSet set;
  std::string error;
  if (!opt.bodies.empty()) {
    std::ifstream in(opt.bodies);
    if (!in) {
      std::cerr << "evo-lab-longrun: cannot read " << opt.bodies << "\n";
      return 2;
    }
    set.path = opt.bodies;
    set.name = "bodies";
    std::string line;
    while (std::getline(in, line)) {
      if (line.empty()) {
        continue;
      }
      Genome g;
      if (!loadGenomeFile(line, g, &error)) {
        std::cerr << "evo-lab-longrun: " << line << ": " << error << "\n";
        return 2;
      }
      set.memberPaths.push_back(line);
      set.members.push_back(std::move(g));
    }
    if (set.members.empty()) {
      std::cerr << "evo-lab-longrun: " << opt.bodies << " lists no genome\n";
      return 2;
    }
    opt.founders = opt.bodies;
    opt.campers = static_cast<int>(set.members.size());
  } else if (!harness::loadFounderSetFile(opt.founders, set, &error)) {
    std::cerr << "evo-lab-longrun: " << error << "\n";
    return 2;
  }
  const int members = static_cast<int>(set.members.size());

  // The app's world for these dials (SmokeTest.cpp's runHeadlessDebugSession, without the feed bag).
  SimConfig config;
  config.seed = opt.seed;
  config.camperCount = opt.campers;
  config.supply = opt.supply;
  config.entropyRate = opt.entropyRate;
  BarrenWorld world(config.seed, config.resolution, makeTideFromConfig(config),
                    config.entropyRate);
  DayCycle dayCycle(kTicksPerDay);
  EnergonConfig energonConfig;
  energonConfig.supply = config.supply;
  energonConfig.maxBytes = energonByteCap(std::max(4000, config.camperCount * 100));
  EnergonField energon(config.seed, energonConfig);
  CellPopulation cells;
  harness::FounderSeeding seeding;
  CheckpointInfo resumeInfo;
  if (!opt.resume.empty()) {
    // --resume: the campers and the tick from the checkpoint; the world ticked to that tick (its
    // clock and its impound latch, as the run left them); the field fresh.
    if (!loadCampers(opt.resume, cells, &resumeInfo, &error)) {
      std::cerr << "evo-lab-longrun: " << error << "\n";
      return 2;
    }
    const std::string& ex = resumeInfo.extraJson;
    try {
      const long long campersSaved = numbersAfter(ex, "campers").at(0);
      const std::string supplySaved = stringAfter(ex, "supply");
      const std::string entropySaved = stringAfter(ex, "entropy_rate");
      if (resumeInfo.worldSeed != opt.seed || campersSaved != opt.campers ||
          supplySaved != fmt(opt.supply, 6) || entropySaved != fmt(opt.entropyRate, 6)) {
        std::cerr << "evo-lab-longrun: " << opt.resume << " was saved with seed "
                  << resumeInfo.worldSeed << ", campers " << campersSaved << ", supply "
                  << supplySaved << ", entropy rate " << entropySaved
                  << "; this run asks seed " << opt.seed << ", campers " << opt.campers
                  << ", supply " << fmt(opt.supply, 6) << ", entropy rate "
                  << fmt(opt.entropyRate, 6) << "\n";
        return 2;
      }
      seeding.perMember.clear();
      for (const long long c : numbersAfter(ex, "per_member")) {
        seeding.perMember.push_back(static_cast<int>(c));
      }
    } catch (const std::exception& e) {
      std::cerr << "evo-lab-longrun: " << opt.resume << ": " << e.what() << "\n";
      return 2;
    }
    while (world.tickCount() < resumeInfo.tick) {
      world.tick();
    }
    std::cout << "resume: " << opt.resume << " at tick " << resumeInfo.tick << " (day "
              << fmt(static_cast<double>(resumeInfo.tick) / kTicksPerDay, 2) << "), "
              << resumeInfo.organisms << " organisms; dropped at save: "
              << resumeInfo.cleanup.poopsDropped << " attached poops ("
              << resumeInfo.cleanup.poopValueDropped << " value), free field value "
              << resumeInfo.cleanup.fieldFreeValueDropped << std::endl;
  } else if (opt.bodies.empty()) {
    seeding = harness::seedFounders(cells, world, kWorldCellSize, kTerrainHeightScale,
                                    config.camperCount, set);
  } else {
    // --bodies: the camper sites (seedGenomes with body 0's genome), then each body k at site k.
    cells.seedGenomes(world, kWorldCellSize, kTerrainHeightScale, config.camperCount,
                      set.members.front());
    std::vector<std::pair<float, float>> sites;
    for (const Organism& o : cells.organisms()) {
      sites.emplace_back(o.rootWorldX(), o.rootWorldZ());
    }
    cells.clear();
    seeding.perMember.assign(set.members.size(), 0);
    int failed = 0;
    for (std::size_t k = 0; k < set.members.size() && k < sites.size(); ++k) {
      const std::uint64_t s = opt.seed * 1000003ULL + 7919ULL * (k + 1);
      if (cells.seedGenomeAt(world, kWorldCellSize, kTerrainHeightScale, sites[k].first,
                             sites[k].second, set.members[k], s)) {
        seeding.memberOf.push_back(k);
        ++seeding.perMember[k];
      } else {
        ++failed;
      }
    }
    std::cout << "bodies: " << seeding.memberOf.size() << " placed of " << set.members.size()
              << " (sites " << sites.size() << ", failed " << failed << ")" << std::endl;
  }

  fs::create_directories(opt.out);
  const fs::path hist = fs::path(opt.out) / "history";
  fs::create_directories(hist);

  // Lineage tags: every organism id ever seen -> founder member and generation depth.
  std::unordered_map<std::uint32_t, Tag> tags;
  std::unordered_set<std::uint32_t> aliveIds;
  std::uint32_t maxIdSeen = 0;
  const bool resuming = !opt.resume.empty();
  const std::uint64_t startTick = resuming ? resumeInfo.tick : 0;
  if (resuming) {
    const int d = truncateCsvAfter(fs::path(opt.out) / "days.csv", 1, startTick);
    const int e = truncateCsvAfter(fs::path(opt.out) / "events.csv", 0, startTick);
    // Snapshots by generation: the checkpoint's snap_gen is the next one, so any at or past it
    // (an end-of-run snapshot written after the checkpoint) is dropped and written again.
    const long long nextGen = numbersAfter(resumeInfo.extraJson, "snap_gen").at(0);
    const int s = truncateCsvAfter(fs::path(opt.out) / "snapshots.csv", 0,
                                   static_cast<std::uint64_t>(std::max(0LL, nextGen - 1)));
    for (const char* trace : {"mothers.csv", "mother_deaths.csv", "life.csv", "buds.csv", "sacs.csv"}) {
      truncateCsvAfter(fs::path(opt.out) / trace, 0, startTick);
    }
    std::cout << "resume: dropped rows past tick " << startTick << ": days " << d << ", events "
              << e << ", snapshots " << s << std::endl;
  }
  const auto csvMode = resuming ? std::ios::app : std::ios::trunc;
  std::ofstream events(fs::path(opt.out) / "events.csv", csvMode);
  if (!resuming) {
    events << "tick,id,parent,origin,founder,generation,four_types,pedigree_parent\n";
  }
  if (resuming) {
    const std::string& ex = resumeInfo.extraJson;
    const std::vector<long long> tagNums = numbersAfter(ex, "tags");
    for (std::size_t i = 0; i + 2 < tagNums.size(); i += 3) {
      tags[static_cast<std::uint32_t>(tagNums[i])] =
          Tag{static_cast<int>(tagNums[i + 1]), static_cast<int>(tagNums[i + 2])};
    }
    for (const long long id : numbersAfter(ex, "alive_ids")) {
      aliveIds.insert(static_cast<std::uint32_t>(id));
    }
    maxIdSeen = static_cast<std::uint32_t>(numbersAfter(ex, "max_id_seen").at(0));
  } else {
    std::size_t k = 0;
    for (const Organism& o : cells.organisms()) {
      Tag t;
      t.founder = k < seeding.memberOf.size() ? static_cast<int>(seeding.memberOf[k]) : -1;
      t.generation = 0;
      tags[o.id] = t;
      if (o.alive) {
        aliveIds.insert(o.id);
      }
      maxIdSeen = std::max(maxIdSeen, o.id);
      events << 0 << ',' << o.id << ',' << 0 << ",gen0," << t.founder << ",0,1,0\n";
      ++k;
    }
  }

  // Snapshot gen-0000: ids 1..members are the first organism of each member, in member order.
  std::ofstream snapIndex(fs::path(opt.out) / "snapshots.csv", csvMode);
  if (!resuming) {
    snapIndex << "history_gen,day,tick,members,skipped_no_plan\n";
  }
  int snapGen = resuming ? static_cast<int>(numbersAfter(resumeInfo.extraJson, "snap_gen").at(0)) : 0;
  const auto writeState = [&](const fs::path& dir) {
    std::ofstream st(dir / "state.txt", std::ios::trunc);
    st << "source evo-lab-longrun\nseed " << opt.seed << "\nentropy_rates " << opt.entropyRate
       << "\nsupply " << opt.supply << "\nfounders " << opt.founders << "\nseed_genome "
       << set.memberPaths.front() << "\nseed_pool " << (members - 1);
    for (int m = 1; m < members; ++m) {
      st << ' ' << set.memberPaths[static_cast<std::size_t>(m)] << " member" << m;
    }
    st << "\nnote gen-0000 ids 1.." << members
       << " = first organism of each founder member (member order); other ids are sim ids "
          "(gen-0000: 100000+sim id)\n";
  };
  const auto snapshot = [&](std::uint64_t tick) {
    const fs::path dir = hist / genName(snapGen);
    fs::create_directories(dir / "population");
    std::ofstream csv(dir / "population.csv", std::ios::trunc);
    csv << "gen,id,parent_a,parent_b,born\n";
    int written = 0, skipped = 0;
    std::vector<bool> memberDone(static_cast<std::size_t>(members), false);
    std::ofstream idmap;
    if (snapGen == 0) {
      idmap.open(dir / "idmap.csv", std::ios::trunc);
      idmap << "panel_id,sim_id,founder\n";
    }
    for (const Organism& o : cells.organisms()) {
      if (!o.alive) {
        continue;
      }
      const Genome g = carriedGenome(o);
      if (g.morphology.loci.empty()) {
        ++skipped;
        continue;
      }
      std::uint64_t id = o.id;
      const Tag& t = tags[o.id];
      if (snapGen == 0) {
        if (t.founder >= 0 && !memberDone[static_cast<std::size_t>(t.founder)]) {
          memberDone[static_cast<std::size_t>(t.founder)] = true;
          id = static_cast<std::uint64_t>(t.founder) + 1;
        } else {
          id = 100000u + o.id;
        }
        idmap << id << ',' << o.id << ',' << t.founder << '\n';
      }
      const std::string note = "longrun seed " + std::to_string(opt.seed) + ", tick " +
                               std::to_string(tick) + ", organism " + std::to_string(o.id) +
                               ", founder member " + std::to_string(t.founder) + ", generation " +
                               std::to_string(t.generation);
      std::string e;
      if (!saveGenomeFile((dir / "population" / ("ind-" + std::to_string(id) + ".json")).string(),
                          g, note, &e)) {
        throw std::runtime_error("genome save failed: " + e);
      }
      csv << snapGen << ',' << id << ",0,0," << snapGen << '\n';
      ++written;
    }
    writeState(dir);
    snapIndex << snapGen << ',' << fmt(static_cast<double>(tick) / kTicksPerDay, 2) << ',' << tick
              << ',' << written << ',' << skipped << '\n';
    snapIndex.flush();
    std::cout << "snapshot " << genName(snapGen) << ": tick " << tick << ", " << written
              << " genomes (" << skipped << " without a plan)" << std::endl;
    ++snapGen;
  };
  if (!resuming) {
    snapshot(0);
  }

  std::ofstream days(fs::path(opt.out) / "days.csv", csvMode);
  if (!resuming) {
  days << "day,tick,population,organisms_flag_alive,husks,cells_live,cells_dying,cells_dead,"
          "cells_other_not_alive,campers,births_day,deaths_day,splits_day,births_cum,deaths_cum,"
          "max_gen,mean_gen,lineages_alive";
  for (int m = 0; m < members; ++m) {
    days << ",share_m" << m;
  }
  days << ",share_unknown,mean_cells,near_open_vent,open_vents,bitten_value_day,intake_units_day,"
          "field_objects,field_bytes,ms_per_tick,ledger_drift,field_drift,rss_mb,resumed_at_tick,"
          "mem_heap_mb,mem_named_mb,mem_unnamed_mb,mem_organisms_mb,mem_nodes_mb,mem_stores_mb,"
          "mem_axons_mb,mem_buds_mb,mem_sacs_mb,mem_org_other_mb,mem_pop_maps_mb,mem_steric_mb,"
          "mem_blobs_mb,mem_poem_records_mb,mem_poem_bites_mb,mem_energon_other_mb,mem_plans_mb,"
          "mem_plan_count,mem_stem_records_mb,mem_stem_record_count\n";
  }

  const PopulationEnergyAudit audit0 = cells.energyAudit();
  std::uint64_t prevFromField = audit0.fromField;
  std::uint64_t prevBitten = energon.valueLedger().bittenOut;
  const std::uint64_t free0 = energon.freeValue();
  const EnergonField::ValueLedger led0 = energon.valueLedger();

  std::uint64_t birthsDay = 0, deathsDay = 0, splitsDay = 0, birthsCum = 0, deathsCum = 0;
  // Placenta on the mother (2026-12-19; measurement only, not carried across a resume): every bud
  // end by its reason and result (ReproductionPassReport::budEnds), and the 1-cell placenta
  // organisms: new organisms whose only live cell is a placenta (or blank: one from before it was a type).
  std::map<std::string, std::uint64_t> budEndCounts;
  std::uint64_t cleanBirthsCum = 0, earlyReleasesCum = 0;
  // HGT is fusion (D259; measurement only, not carried across a resume): fusions (new organisms
  // of origin fusion), split pieces (every other non-birth new organism), the dock pass's fired
  // fusion draws and why the others came to nothing, and each fusion as id@tick:cells.
  std::uint64_t fusionsCum = 0, splitsCum = 0, fusionEventsCum = 0, fusionNoSocketCum = 0,
                fusionNoRoomCum = 0, fusionCeilingCum = 0, fusionStaleCum = 0;
  std::int64_t fusionDriftCum = 0;
  std::vector<std::string> fusionList;
  std::vector<std::string> orphanPlacentas;
  std::uint64_t resumedAt = startTick;  // written on the first day row after a resume
  std::vector<long long> resumes;       // every resume of this run, by tick (in the checkpoint)
  if (resuming) {
    birthsCum = static_cast<std::uint64_t>(numbersAfter(resumeInfo.extraJson, "births_cum").at(0));
    deathsCum = static_cast<std::uint64_t>(numbersAfter(resumeInfo.extraJson, "deaths_cum").at(0));
    resumes = numbersAfter(resumeInfo.extraJson, "resumes");
    resumes.push_back(static_cast<long long>(startTick));
  }
  auto dayWall = std::chrono::steady_clock::now();
  std::uint64_t dayTicks = 0;
  bool stoppedEarly = false;
  std::string stopReason = "ticks";
  std::uint64_t stopLeg = 0;
  std::uint64_t t = 0;

  const auto dayRow = [&](std::uint64_t tick) {
    const double ms =
        dayTicks > 0
            ? std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - dayWall)
                      .count() / static_cast<double>(dayTicks)
            : 0.0;
    // population = living bodies: organism.alive and at least one live cell. A "husk" is an
    // organism whose alive flag is still set but with no live cell (staged death, D236).
    int pop = 0, flagAlive = 0, husks = 0, campers = 0, maxGen = 0, near = 0, unknown = 0;
    long cLive = 0, cDying = 0, cDead = 0, cOther = 0;
    double genSum = 0.0, cellSum = 0.0;
    std::vector<int> per(static_cast<std::size_t>(members), 0);
    std::vector<const EnergonVent*> open;
    for (const EnergonVent& v : energon.vents()) {
      if (v.open) {
        open.push_back(&v);
      }
    }
    for (const Organism& o : cells.organisms()) {
      if (!o.alive) {
        continue;
      }
      ++flagAlive;
      int liveHere = 0;
      for (const SkeletonNode& n : o.nodes) {
        if (n.alive) {
          ++liveHere;
          ++cLive;
        } else if (n.deathStage == CellDeathStage::Dying) {
          ++cDying;
        } else if (n.deathStage == CellDeathStage::Dead) {
          ++cDead;
        } else {
          ++cOther;
        }
      }
      if (liveHere == 0) {
        ++husks;
        continue;
      }
      ++pop;
      campers += o.isCamper() ? 1 : 0;
      const Tag& tg = tags[o.id];
      maxGen = std::max(maxGen, tg.generation);
      genSum += tg.generation;
      if (tg.founder >= 0 && tg.founder < members) {
        ++per[static_cast<std::size_t>(tg.founder)];
      } else {
        ++unknown;
      }
      int live = 0;
      bool isNear = false;
      for (const SkeletonNode& n : o.nodes) {
        if (!n.alive) {
          continue;
        }
        ++live;
        if (!isNear) {
          for (const EnergonVent* v : open) {
            const float dx = n.worldX - v->x, dz = n.worldZ - v->z;
            if (dx * dx + dz * dz <= 4.0f) {
              isNear = true;
              break;
            }
          }
        }
      }
      cellSum += live;
      near += isNear ? 1 : 0;
    }
    int lineages = 0;
    for (int c : per) {
      lineages += c > 0 ? 1 : 0;
    }
    std::uint64_t fieldBytes = 0;
    for (const EnergonBlob& b : energon.blobs()) {
      fieldBytes += b.bytes.size();
    }
    const PopulationEnergyAudit audit = cells.energyAudit();
    const EnergonField::ValueLedger& led = energon.valueLedger();
    const std::int64_t fieldDrift =
        static_cast<std::int64_t>(energon.freeValue()) -
        (static_cast<std::int64_t>(free0) + static_cast<std::int64_t>(led.ventIn - led0.ventIn) +
         static_cast<std::int64_t>(led.injectedIn - led0.injectedIn) -
         static_cast<std::int64_t>(led.bittenOut - led0.bittenOut) -
         static_cast<std::int64_t>(led.decayedOut - led0.decayedOut));
    days << fmt(static_cast<double>(tick) / kTicksPerDay, 2) << ',' << tick << ',' << pop << ','
         << flagAlive << ',' << husks << ',' << cLive << ',' << cDying << ',' << cDead << ','
         << cOther << ',' << campers << ',' << birthsDay << ',' << deathsDay << ',' << splitsDay << ',' << birthsCum
         << ',' << deathsCum << ',' << maxGen << ',' << fmt(pop ? genSum / pop : 0.0) << ','
         << lineages;
    for (int c : per) {
      days << ',' << fmt(pop ? static_cast<double>(c) / pop : 0.0, 4);
    }
    days << ',' << fmt(pop ? static_cast<double>(unknown) / pop : 0.0, 4) << ','
         << fmt(pop ? cellSum / pop : 0.0, 2) << ',' << near << ',' << open.size() << ','
         << (led.bittenOut - prevBitten) << ',' << (audit.fromField - prevFromField) << ','
         << energon.blobs().size() << ',' << fieldBytes << ',' << fmt(ms, 3) << ','
         << audit.drift() << ',' << fieldDrift << ',' << rssMb() << ',' << resumedAt;
    // The memory audit (MemoryAudit.hpp, 2026-12-21): what each part holds, against the heap.
    const MemoryAudit mem = auditMemory(cells, energon);
    const auto mb = [](std::size_t bytes) { return fmt(static_cast<double>(bytes) / 1048576.0, 2); };
    days << ',' << mb(mem.heapInUse) << ',' << mb(mem.named()) << ',' << mb(mem.unnamed()) << ','
         << mb(mem.organisms) << ',' << mb(mem.nodes) << ',' << mb(mem.nodeStores) << ','
         << mb(mem.axons) << ',' << mb(mem.buds) << ',' << mb(mem.sacs) << ','
         << mb(mem.organismOther) << ',' << mb(mem.populationMaps) << ',' << mb(mem.stericScratch)
         << ',' << mb(mem.energonBlobs) << ',' << mb(mem.energonPoemRecords) << ','
         << mb(mem.energonPoemBites) << ',' << mb(mem.energonOther) << ',' << mb(mem.plans) << ','
         << mem.planCount << ',' << mb(mem.stemRecords) << ',' << mem.stemRecordCount << '\n';
    resumedAt = 0;
    days.flush();
    events.flush();
    std::cout << "day " << fmt(static_cast<double>(tick) / kTicksPerDay, 2) << ": pop " << pop
              << " husks " << husks << " campers " << campers << " births " << birthsDay << " (cum " << birthsCum
              << ") deaths " << deathsDay << " maxgen " << maxGen << " lineages " << lineages
              << " ms/tick " << fmt(ms, 2) << " drift " << audit.drift() << "/" << fieldDrift
              << " mem " << mb(mem.heapInUse) << "MB (named " << mb(mem.named()) << ", unnamed "
              << mb(mem.unnamed()) << ")" << std::endl;
    prevBitten = led.bittenOut;
    prevFromField = audit.fromField;
    birthsDay = deathsDay = splitsDay = 0;
    dayWall = std::chrono::steady_clock::now();
    dayTicks = 0;
  };

  std::unordered_set<std::uint32_t> nowAlive;
  std::unordered_set<std::uint32_t> splitParents;
  std::ofstream mothers;
  if (opt.traceMothers > 0) {
    mothers.open(fs::path(opt.out) / "mothers.csv", csvMode);
    if (!resuming) mothers << "tick,org,founder,generation,live_cells,hub,hub_store,hub_cap,fill,fill_thr,fill_heard,"
               "own_fill_signal,tmpl,tmpl_join_drive,join_carried,match0,match1,care_own_fill1,"
               "exp_own_fill1,own_live\n";
  }
  // 2026-12-15 (survival search; measurement only): with --trace-mothers, every tick, a mother's
  // death by live cells: an organism carrying a bud (this tick or the last) whose own live cells
  // (not its buds' placentas and cells, nodeInBud) first reach 0, or that is gone. One row each
  // to DIR/mother_deaths.csv: kind "in_gestation" (still carries a bud), "at_release" (its bud
  // went this tick), "gone" (the organism left the list while gestating).
  std::ofstream motherDeaths;
  std::unordered_set<std::uint32_t> gestatingLast;
  std::unordered_set<std::uint32_t> motherDeathSeen;
  std::unordered_map<std::uint32_t, std::uint64_t> budStartSeen;
  if (opt.traceMothers > 0) {
    motherDeaths.open(fs::path(opt.out) / "mother_deaths.csv", csvMode);
    if (!resuming) motherDeaths << "tick,org,founder,generation,kind,buds,bud_live,alive_flag,gestating_since\n";
  }
  std::ofstream life;
  if (opt.traceLife > 0) {
    life.open(fs::path(opt.out) / "life.csv", csvMode);
    if (!resuming) life << "tick,org,founder,generation,origin,parent,live,own_live,buds,bud_start,bud_step,"
            "bud_steps,own_store,bud_store,ingested,cx,cz,vent_d,wet_frac,join_cum,sacs,sac_held,sac_need,"
            "spent,entropy,hub_store,hub_cap,hub_fill,tmpl,bsite_drive\n";
  }
  // Checkpoints (--checkpoint-every): the campers and, in "extra", this tool's own state.
  int checkpointsWritten = 0;
  std::string lastCheckpoint;
  const auto checkpoint = [&](std::uint64_t tick) {
    if (opt.checkpointEvery <= 0) {
      return;
    }
    fs::create_directories(opt.checkpointDir);
    std::string ex = "{\"longrun\":{\"founders\":" + jsonString(opt.founders) +
                     ",\"seed\":" + std::to_string(opt.seed) +
                     ",\"campers\":" + std::to_string(opt.campers) + ",\"supply\":\"" +
                     fmt(opt.supply, 6) + "\",\"entropy_rate\":\"" + fmt(opt.entropyRate, 6) +
                     "\",\"max_id_seen\":" + std::to_string(maxIdSeen) +
                     ",\"births_cum\":" + std::to_string(birthsCum) +
                     ",\"deaths_cum\":" + std::to_string(deathsCum) +
                     ",\"snap_gen\":" + std::to_string(snapGen) + ",\"per_member\":[";
    for (std::size_t i = 0; i < seeding.perMember.size(); ++i) {
      ex += (i ? "," : "") + std::to_string(seeding.perMember[i]);
    }
    ex += "],\"resumes\":[";
    for (std::size_t i = 0; i < resumes.size(); ++i) {
      ex += (i ? "," : "") + std::to_string(resumes[i]);
    }
    ex += "],\"alive_ids\":[";
    std::vector<std::uint32_t> alive(aliveIds.begin(), aliveIds.end());
    std::sort(alive.begin(), alive.end());
    for (std::size_t i = 0; i < alive.size(); ++i) {
      ex += (i ? "," : "") + std::to_string(alive[i]);
    }
    ex += "],\"tags\":[";
    std::vector<std::uint32_t> ids;
    for (const auto& kv : tags) {
      ids.push_back(kv.first);
    }
    std::sort(ids.begin(), ids.end());
    for (std::size_t i = 0; i < ids.size(); ++i) {
      const Tag& tg = tags[ids[i]];
      ex += (i ? ",[" : "[") + std::to_string(ids[i]) + "," + std::to_string(tg.founder) + "," +
            std::to_string(tg.generation) + "]";
    }
    ex += "]}}";
    char name[64];
    std::snprintf(name, sizeof name, "ckpt-t%09llu.json", static_cast<unsigned long long>(tick));
    const fs::path path = fs::path(opt.checkpointDir) / name;
    std::string e;
    CheckpointCleanup cleanup;
    const auto c0 = std::chrono::steady_clock::now();
    if (!saveCampers(path.string(), cells, world, &energon, ex, &e, &cleanup)) {
      throw std::runtime_error("checkpoint failed: " + e);
    }
    ++checkpointsWritten;
    lastCheckpoint = path.string();
    // Keep the last 2.
    std::vector<fs::path> all;
    for (const auto& entry : fs::directory_iterator(opt.checkpointDir)) {
      const std::string n = entry.path().filename().string();
      if (n.rfind("ckpt-t", 0) == 0 && n.size() > 5 && n.substr(n.size() - 5) == ".json") {
        all.push_back(entry.path());
      }
    }
    std::sort(all.begin(), all.end());
    for (std::size_t i = 0; i + 2 < all.size(); ++i) {
      fs::remove(all[i]);
    }
    std::cout << "checkpoint " << path.string() << " ("
              << fmt(std::chrono::duration<double>(std::chrono::steady_clock::now() - c0).count(), 2)
              << " s; cleanup: " << cleanup.poopsDropped << " attached poops, "
              << cleanup.poopBytesDropped << " bytes, value " << cleanup.poopValueDropped
              << " not saved; free field value " << cleanup.fieldFreeValueDropped << ")"
              << std::endl;
  };
  // --trace-life: bytes the organism's placenta joins carried (its hub's line to its buds since
  // 2026-12-19; the cords before), all ticks.
  std::unordered_map<std::uint32_t, std::uint64_t> cordCum;
  // --trace-buds (ARK 5 trace, measurement only): each bud and each bud sac followed from first
  // sight to its end; keyed without the organism id (a split renames the root).
  // Paul 2026-12-24: a bud's commands done and the longest gap between them (from its placenta's
  // start), what the head stood on and waited for in that gap, its strand, and what its mother's
  // join delivered.
  struct GapTrack {
    int done = 0;
    std::uint64_t doneAt = 0, longest = 0, sent = 0;
    int waitsAtDone[3] = {0, 0, 0}, waitsNow[3] = {0, 0, 0};
    int pc = -1, longestPc = -1, longestKind = -1;  // kind: 0 pay, 1 room, 2 growth
    int strand = -1;
    bool whole = false;  // followed from its placenta's first tick
    std::shared_ptr<const Genome> plan;  // held, so no later plan can take its address
    void close(std::uint64_t now) {
      if (now - doneAt <= longest) return;
      longest = now - doneAt;
      longestPc = pc;
      int most = 0;
      longestKind = -1;
      for (int i = 0; i < 3; ++i) {
        if (waitsNow[i] - waitsAtDone[i] > most) {
          most = waitsNow[i] - waitsAtDone[i];
          longestKind = i;
        }
      }
    }
  };
  std::unordered_map<const Genome*, GapTrack> gapTracks;
  struct BudTrack {
    std::uint32_t mother = 0, hub = 0, placenta = 0;
    int founder = -1, generation = 0;
    std::uint64_t start = 0, firstSeen = 0, lastSeen = 0, lastProgress = 0;
    long steps = 0, nextStep = 0, builtAlive = 0;
    int executed = 0, fizzled = 0, waits = 0, roomWaits = 0, growthWaits = 0, lastPc = -1;
    bool halted = false, unseated = false;
    int copyDiff = -1;
    std::uint64_t ticks = 0, cordOpen = 0, joinOpen = 0;
    // The cord's state at the last sight: -1 not grown yet, 0 intact, 1 torn.
    int cordState = -1;
    double fillSum = 0.0, hubStoreSum = 0.0;
    long hubStoreMin = -1, plStore = -1, motherOwn = 0;
    int plStage = -1;
    long budCellsLive = 0, budCellsMax = 0;
    std::uint32_t wireHold = 0;
    int wireState = -1;
    bool seenNow = false;
    GapTrack gap;
  };
  struct SacTrack {
    std::uint32_t mother = 0, cell = 0;
    int socket = 0, founder = -1, generation = 0;
    std::uint64_t start = 0, firstSeen = 0, lastSeen = 0, lastFed = 0;
    std::uint64_t maxHeld = 0, lastHeld = 0, need = 0;
    bool seenNow = false;
  };
  std::map<std::string, BudTrack> budTracks;
  std::map<std::string, SacTrack> sacTracks;
  std::ofstream budsCsv, sacsCsv, afterCsv;
  struct AfterTrack {
    std::uint64_t end = 0, hubUid = 0, placentaUid = 0, mouthUid = 0, joinUid = 0, gone = 0;
    std::string reason;
    bool born = false, hubAlive = false, done = false, dayDone = false;
    std::uint64_t store = 0, structure = 0, out0 = 0, out = 0, eaten0 = 0, eaten = 0, hubStore = 0,
                  hubStoreAfter = 0, joinBled = 0;
    int joinAfter = 0;  // the join a day later: 0 gone, 1 open, 2 joined
  };
  std::vector<AfterTrack> afterTracks;
  // meals.csv (Paul 2026-12-24, measurement only): each four-type birth followed: what the child and
  // its mother eat, whether the child's own cells are complete, and what is left in the water of what
  // its placenta spilled (its vents, its open axons and its last remains), in units: anywhere, and
  // within 5 cell widths of either mouth. What a mouth ate "from the spill": what it took in ticks
  // when the blob nearest to it, within a cell width, was one of the spill's. Read a quarter day (6
  // hours), 1, 3 and 7 days after the birth.
  struct MealTrack {
    std::uint64_t born = 0, childMouth = 0, motherMouth = 0, placentaUid = 0;
    std::uint32_t childId = 0;
    std::vector<std::uint64_t> cells;     // the child's own, by uid
    std::unordered_map<std::uint32_t, std::uint64_t> spill;  // blob id -> its value last tick
    std::uint64_t spilled = 0;                               // value put into the water, all told
    std::uint64_t childFromSpill = 0, motherFromSpill = 0;   // eaten with a spill blob at the mouth
    float px = 0.0f, pz = 0.0f;
    bool placentaThere = false;
    std::uint64_t motherEaten0 = 0, childAte = 0, motherAte = 0;
    std::string row;
  };
  std::vector<MealTrack> mealTracks;
  std::uint32_t lastBlobId = 0;
  std::ofstream mealsCsv;
  if (opt.traceBuds) {
    mealsCsv.open(fs::path(opt.out) / "meals.csv", csvMode);
    if (!resuming) {
      mealsCsv << "born,child,q_child_ate,q_mother_ate,q_complete,q_spill_left,q_spill_near,"
                  "q_spilled,q_child_spill,q_mother_spill,";
      mealsCsv << "d1_child_ate,d1_mother_ate,d1_complete,d1_spill_left,d1_spill_near,"
                  "d1_spilled,d1_child_spill,d1_mother_spill,"
                  "d3_child_ate,d3_mother_ate,d3_complete,d3_spill_left,d3_spill_near,"
                  "d3_spilled,d3_child_spill,d3_mother_spill,d7_child_ate,"
                  "d7_mother_ate,d7_complete,d7_spill_left,d7_spill_near,"
                  "d7_spilled,d7_child_spill,d7_mother_spill\n";
    }
    afterCsv.open(fs::path(opt.out) / "after.csv", csvMode);
    if (!resuming) {
      afterCsv << "end_tick,reason,born,hub_uid,placenta_store,placenta_structure,placenta_axon_out,"
                  "placenta_gone_after,join_after_day,hub_alive_after_day,hub_store,"
                  "hub_store_after_day,mouth_ate_that_day,join_bled\n";
    }
    budsCsv.open(fs::path(opt.out) / "buds.csv", csvMode);
    sacsCsv.open(fs::path(opt.out) / "sacs.csv", csvMode);
    if (!resuming) {
      budsCsv << "end_tick,outcome,mother,founder,generation,hub,placenta,start_tick,first_seen,"
                 "last_progress,steps,next_step,built_alive,executed,fizzled,waits,room_waits,"
                 "growth_waits,last_pc,halted,unseated,copy_diff,ticks,cord_open_share,join_open_share,"
                 "hub_fill_mean,hub_store_mean,hub_store_min,placenta_store_last,placenta_stage_last,"
                 "mother_own_last,child,child_live,bud_cells_live,bud_cells_max,wire_hold,wire_state,"
                 "commands_done,longest_gap,longest_gap_pc,longest_gap_kind,last_done_tick,strand,"
                 "join_sent,gap_whole\n";
      sacsCsv << "end_tick,outcome,mother,founder,generation,cell,socket,start_tick,first_seen,"
                 "last_fed,max_held,last_held,need\n";
    }
  }
  // Copy differs from the budding cell's plan (bit mask; 0 = same structure): 1 program length,
  // 2 an instruction's op/a/b, 4 locus count, 8 axon gene count, 16 a locus's socket count.
  const auto copyDiffers = [](const Genome& a, const Genome* b) -> int {
    if (b == nullptr) return -1;
    int m = 0;
    if (a.program.size() != b->program.size()) m |= 1;
    for (std::size_t i = 0; i < std::min(a.program.size(), b->program.size()); ++i) {
      if (a.program[i].op != b->program[i].op || a.program[i].a != b->program[i].a ||
          a.program[i].b != b->program[i].b) {
        m |= 2;
      }
    }
    if (a.loci.size() != b->loci.size() || a.morphology.loci.size() != b->morphology.loci.size()) m |= 4;
    if (a.axons.size() != b->axons.size()) m |= 8;
    for (std::size_t i = 0; i < std::min(a.loci.size(), b->loci.size()); ++i) {
      if (a.loci[i].socketTypes.size() != b->loci[i].socketTypes.size()) m |= 16;
    }
    return m;
  };
  const auto writeBud = [&](std::uint64_t endTick, const std::string& outcome, const BudTrack& k,
                            std::uint32_t child, int childLive) {
    budsCsv << endTick << ',' << outcome << ',' << k.mother << ',' << k.founder << ',' << k.generation
            << ',' << k.hub << ',' << k.placenta << ',' << k.start << ',' << k.firstSeen << ','
            << k.lastProgress << ',' << k.steps << ',' << k.nextStep << ',' << k.builtAlive << ','
            << k.executed << ',' << k.fizzled << ',' << k.waits << ',' << k.roomWaits << ','
            << k.growthWaits << ',' << k.lastPc << ',' << k.halted << ',' << k.unseated << ','
            << k.copyDiff << ',' << k.ticks << ','
            << fmt(k.ticks ? static_cast<double>(k.cordOpen) / k.ticks : 0.0, 4) << ','
            << fmt(k.ticks ? static_cast<double>(k.joinOpen) / k.ticks : 0.0, 4) << ','
            << fmt(k.ticks ? k.fillSum / k.ticks : 0.0, 4) << ','
            << fmt(k.ticks ? k.hubStoreSum / k.ticks : 0.0, 1) << ',' << k.hubStoreMin << ','
            << k.plStore << ',' << k.plStage << ',' << k.motherOwn << ',' << child << ','
            << childLive << ',' << k.budCellsLive << ',' << k.budCellsMax << ',' << k.wireHold << ','
            << k.wireState << ',' << k.gap.done << ',' << k.gap.longest << ','
            << k.gap.longestPc << ',' << k.gap.longestKind << ',' << k.gap.doneAt << ','
            << k.gap.strand << ',' << k.gap.sent << ',' << k.gap.whole << '\n';
  };
  const auto writeSac = [&](std::uint64_t endTick, const std::string& outcome, const SacTrack& k) {
    sacsCsv << endTick << ',' << outcome << ',' << k.mother << ',' << k.founder << ',' << k.generation
            << ',' << k.cell << ',' << k.socket << ',' << k.start << ',' << k.firstSeen << ','
            << k.lastFed << ',' << k.maxHeld << ',' << k.lastHeld << ',' << k.need << '\n';
  };
  try {
    for (t = startTick + 1; t <= opt.ticks; ++t) {
      if (!opt.probeOrgs.empty()) {
        for (Organism& o : const_cast<std::vector<Organism>&>(cells.organisms())) {
          if (std::find(opt.probeOrgs.begin(), opt.probeOrgs.end(), o.id) == opt.probeOrgs.end()) {
            continue;
          }
          for (SkeletonNode& n : o.nodes) {
            if (!n.alive || n.neuron != NeuronType::Computer) {
              continue;
            }
            if (opt.probeThr >= 0) {
              n.senseThresholds[0] = static_cast<std::uint8_t>(opt.probeThr);
            }
            if (opt.probeCap > 0) {
              n.storeCeiling = static_cast<std::uint32_t>(opt.probeCap);
            }
            if (opt.probeFillOnly && n.energyRegister.templates.size() > 1) {
              auto& c = n.energyRegister.templates[1].care;
              for (std::size_t i = 0; i < c.size(); ++i) {
                for (std::size_t b = 0; b < c[i].size(); ++b) {
                  c[i][b] = (i == 0 && b == 0) ? std::uint8_t{63} : std::uint8_t{0};
                }
              }
            }
            if (opt.probeForage && n.energyRegister.templates.size() > 1) {
              // Template 1's valves = template 0's, with every bud join socket shut.
              auto& t1 = n.energyRegister.templates[1];
              t1.drive = n.energyRegister.templates[0].drive;
              for (const NeuralAxon& a : o.neuralAxons) {
                if (a.placentaJoin && a.srcNodeId == n.id && a.srcSocket < t1.drive.size()) {
                  t1.drive[a.srcSocket] = 0;
                }
              }
            }
            if (opt.probeHungerExp >= 0 && n.energyRegister.templates.size() > 1) {
              n.energyRegister.templates[1].expected[0][0] =
                  static_cast<std::uint8_t>(opt.probeHungerExp);
            }
          }
        }
      }
      world.tick();
      const float sun = dayCycle.sunIntensity(world.tickCount());
      energon.tick(world, kWorldCellSize, kTerrainHeightScale);
      cells.tick(world, energon, kWorldCellSize, kTerrainHeightScale, sun);
      ++dayTicks;

      if (!opt.probeOrgs.empty() && t % 100 == 0) {
        for (const Organism& o : cells.organisms()) {
          if (std::find(opt.probeOrgs.begin(), opt.probeOrgs.end(), o.id) == opt.probeOrgs.end()) {
            continue;
          }
          int live = 0;
          long hubStore = -1;
          int tm = -2;
          for (const SkeletonNode& n : o.nodes) {
            live += n.alive ? 1 : 0;
            if (n.alive && n.neuron == NeuronType::Computer && hubStore < 0) {
              hubStore = static_cast<long>(n.store.size());
              tm = n.lastTemplate;
            }
          }
          long join = -1;
          for (const NeuralAxon& a : o.neuralAxons) {
            if (a.placentaJoin) {
              join = a.lastCarriedBytes;
            }
          }
          std::cerr << "PROBE t=" << t << " org=" << o.id << " alive=" << o.alive << " live=" << live
                    << " buds=" << o.buds.size() << " hub=" << hubStore << " tmpl=" << tm
                    << " join=" << join << "\n";
        }
      }

      // --trace-org ID: one organism every --trace-every ticks (measurement only): each cell's
      // store, life, template and intake, and each cord's carry.
      if (opt.traceOrg != 0 && t % static_cast<std::uint64_t>(opt.traceEvery) == 0) {
        for (const Organism& o : cells.organisms()) {
          if (o.id != opt.traceOrg) {
            continue;
          }
          std::cerr << "ORG t=" << t << " alive=" << o.alive << " buds=" << o.buds.size();
          for (const BudState& b : o.buds) {
            std::cerr << " (hub " << b.hubNodeId << " plac " << b.placentaNodeId << " join "
                      << b.joinAxonId << " cord " << b.cordAxonId << ")";
          }
          std::cerr << "\n";
          for (const SkeletonNode& n : o.nodes) {
            std::cerr << "  cell " << n.id << (n.alive ? " A" : " -") << static_cast<int>(n.deathStage)
                      << " neuron " << static_cast<int>(n.neuron) << " store " << n.store.size()
                      << " tmpl " << n.lastTemplate << " ingested " << n.ledgerIngested
                      << " axIn " << n.ledgerAxonIn << " axOut " << n.ledgerAxonOut << " spent "
                      << n.ledgerSpent << " debt " << n.debtBytes << "\n";
          }
          for (const BudState& b : o.buds) {
            const SkeletonNode* hub = o.findNode(b.hubNodeId);
            const NeuralAxon* cordAx = o.findNeuralAxonById(b.joinAxonId);  // the hub's line
            if (hub == nullptr || !hub->alive || cordAx == nullptr) {
              continue;
            }
            const auto sr = stem::stemSenseReadings(o, *hub);
            std::cerr << "  hub " << hub->id << " fill " << sr[0] << " cap "
                      << stem::cellCapacity(o, *hub) << " fillThr "
                      << static_cast<int>(hub->senseThresholds[0]) << " ownFillHeard "
                      << hub->lastEmitted.heard(0) << " ownFillWidth "
                      << static_cast<int>(hub->lastEmitted.width[0]) << " ownFill "
                      << hub->lastEmitted.fraction(0) << " selfMean " << hub->selfSenseMean[0]
                      << "\n";
            const auto in = stem::registerInputs(o, *hub);
            const auto& tps = hub->energyRegister.templates;
            for (std::size_t i = 0; i < tps.size(); ++i) {
              std::cerr << "    tmpl " << i << " match " << stem::templateMatch(tps[i], in)
                        << " joinDrive "
                        << (cordAx->srcSocket < tps[i].drive.size()
                                ? static_cast<int>(tps[i].drive[cordAx->srcSocket])
                                : -1)
                        << " careOwnFill " << static_cast<int>(tps[i].care[0][0]) << " expOwnFill "
                        << static_cast<int>(tps[i].expected[0][0]) << "\n";
            }
          }
          for (const NeuralAxon& a : o.neuralAxons) {
            bool cord = false;
            for (const BudState& b : o.buds) {
              cord = cord || b.cordAxonId == a.id;
            }
            if (a.placentaJoin || cord) {
              std::cerr << (a.placentaJoin ? "  join " : "  cord ") << a.id << " " << a.srcNodeId
                        << "->" << a.dstNodeId << " carried " << a.lastCarriedBytes << " feedW "
                        << a.feedWeight << "\n";
            }
          }
        }
      }

      if (opt.traceMothers > 0 && t % static_cast<std::uint64_t>(opt.traceMothers) == 0) {
        for (const Organism& o : cells.organisms()) {
          if (!o.alive || o.buds.empty()) {
            continue;
          }
          int live = 0;
          for (const SkeletonNode& n : o.nodes) {
            live += n.alive ? 1 : 0;
          }
          for (const BudState& b : o.buds) {
            const SkeletonNode* hub = o.findNode(b.hubNodeId);
            const NeuralAxon* cordAx = o.findNeuralAxonById(b.joinAxonId);  // the hub's line
            if (hub == nullptr || !hub->alive || cordAx == nullptr) {
              continue;
            }
            const auto sr = stem::stemSenseReadings(o, *hub);
            const auto in = stem::registerInputs(o, *hub);
            const auto& tps = hub->energyRegister.templates;
            const int tm = hub->lastTemplate;
            const int drv = (tm >= 0 && static_cast<std::size_t>(tm) < tps.size() &&
                             cordAx->srcSocket < tps[static_cast<std::size_t>(tm)].drive.size())
                                ? static_cast<int>(tps[static_cast<std::size_t>(tm)].drive[cordAx->srcSocket])
                                : -1;
            const Tag& tg = tags[o.id];
            mothers << t << ',' << o.id << ',' << tg.founder << ',' << tg.generation << ',' << live
                    << ',' << hub->id << ',' << hub->store.size() << ','
                    << stem::cellCapacity(o, *hub) << ',' << fmt(sr[0], 4) << ','
                    << static_cast<int>(hub->senseThresholds[0]) << ','
                    << hub->lastEmitted.heard(0) << ',' << fmt(hub->lastEmitted.fraction(0), 4)
                    << ',' << tm << ',' << drv << ',' << cordAx->lastCarriedBytes << ','
                    << (tps.size() > 0 ? fmt(stem::templateMatch(tps[0], in), 4) : std::string("")) << ','
                    << (tps.size() > 1 ? fmt(stem::templateMatch(tps[1], in), 4) : std::string("")) << ','
                    << (tps.size() > 1 ? static_cast<int>(tps[1].care[0][0]) : -1) << ','
                    << (tps.size() > 1 ? static_cast<int>(tps[1].expected[0][0]) : -1) << ','
                    << [&] {
                         const std::vector<std::uint32_t> bud = budNodeIds(o);
                         int own = 0;
                         for (const SkeletonNode& n : o.nodes) {
                           own += n.alive && std::find(bud.begin(), bud.end(), n.id) == bud.end();
                         }
                         return own;
                       }()
                    << '\n';
          }
        }
      }
      if (opt.traceMothers > 0) {
        std::unordered_set<std::uint32_t> gestatingNow;
        std::unordered_set<std::uint32_t> present;
        for (const Organism& o : cells.organisms()) {
          present.insert(o.id);
          const bool carrying = !o.buds.empty();
          if (carrying) {
            gestatingNow.insert(o.id);
            budStartSeen.emplace(o.id, t);
          }
          if (!carrying && !gestatingLast.count(o.id)) {
            continue;
          }
          const std::vector<std::uint32_t> bud = budNodeIds(o);
          int own = 0, budLive = 0;
          for (const SkeletonNode& n : o.nodes) {
            if (!n.alive) continue;
            if (std::find(bud.begin(), bud.end(), n.id) != bud.end()) ++budLive; else ++own;
          }
          if (own == 0 && motherDeathSeen.insert(o.id).second) {
            const Tag& tg = tags[o.id];
            motherDeaths << t << ',' << o.id << ',' << tg.founder << ',' << tg.generation << ','
                         << (carrying ? "in_gestation" : "at_release") << ',' << o.buds.size()
                         << ',' << budLive << ',' << o.alive << ',' << budStartSeen[o.id] << '\n';
          }
        }
        for (const std::uint32_t id : gestatingLast) {
          if (!present.count(id) && motherDeathSeen.insert(id).second) {
            const Tag& tg = tags[id];
            motherDeaths << t << ',' << id << ',' << tg.founder << ',' << tg.generation
                         << ",gone,0,0,0," << budStartSeen[id] << '\n';
          }
        }
        for (auto it = budStartSeen.begin(); it != budStartSeen.end();) {
          it = gestatingNow.count(it->first) ? std::next(it) : budStartSeen.erase(it);
        }
        gestatingLast.swap(gestatingNow);
      }

      if (opt.traceLife > 0) {
        for (const Organism& o : cells.organisms()) {
          for (const NeuralAxon& a : o.neuralAxons) {
            if (a.placentaJoin) {
              cordCum[o.id] += a.lastCarriedBytes;
            }
          }
        }
      }
      if (opt.traceLife > 0 && t % static_cast<std::uint64_t>(opt.traceLife) == 0) {
        std::vector<const EnergonVent*> openV;
        for (const EnergonVent& v : energon.vents()) {
          if (v.open) {
            openV.push_back(&v);
          }
        }
        for (const Organism& o : cells.organisms()) {
          if (!o.alive) {
            continue;
          }
          const std::vector<std::uint32_t> bud = budNodeIds(o);
          int live = 0, own = 0, wet = 0;
          long ownStore = 0, budStore = 0;
          std::uint64_t ing = 0;
          double cx = 0.0, cz = 0.0;
          float vd = 1e9f;
          for (const SkeletonNode& n : o.nodes) {
            ing += n.ledgerIngested;
            if (!n.alive) {
              continue;
            }
            ++live;
            const bool inBud = std::find(bud.begin(), bud.end(), n.id) != bud.end();
            if (inBud) {
              budStore += static_cast<long>(n.store.size());
              continue;
            }
            ++own;
            ownStore += static_cast<long>(n.store.size());
            cx += n.worldX;
            cz += n.worldZ;
            wet += world.isWetWorld(n.worldX, n.worldZ, kWorldCellSize) ? 1 : 0;
            for (const EnergonVent* v : openV) {
              const float dx = n.worldX - v->x, dz = n.worldZ - v->z;
              vd = std::min(vd, std::sqrt(dx * dx + dz * dz));
            }
          }
          const Tag& tg = tags[o.id];
          long bs = -1, step = -1, steps = -1;
          if (!o.buds.empty()) {
            const BudState& b = o.buds.front();
            bs = static_cast<long>(b.startTick);
            step = static_cast<long>(b.nextStep);
            steps = static_cast<long>(b.genome.fruiting.buildOrder.size());
          }
          life << t << ',' << o.id << ',' << tg.founder << ',' << tg.generation << ','
               << originName(o.origin) << ',' << o.parentOrganismId << ',' << live << ',' << own
               << ',' << o.buds.size() << ',' << bs << ',' << step << ',' << steps << ','
               << ownStore << ',' << budStore << ',' << ing << ','
               << fmt(own ? cx / own : 0.0, 2) << ',' << fmt(own ? cz / own : 0.0, 2) << ','
               << fmt(own ? vd : -1.0, 2) << ',' << fmt(own ? static_cast<double>(wet) / own : 0.0, 2)
               << ',' << cordCum[o.id] << ',' << o.sacs.size() << ',' << [&] {
                    std::uint64_t h = 0;
                    for (const BudSac& sc : o.sacs) {
                      h += sc.built + sc.store.size();
                    }
                    return h;
                  }()
               << ',' << placentaBuildBytes(o.fruiting, world.entropyRate()) << ',' << [&] {
                    // (ARK 5 trace, measurement only) cumulative spent over the cells now in the
                    // body, the organism's entropy ledger, its first live computer's store,
                    // capacity, fill reading and last template, and the most that template drives
                    // on any bud-site socket of a live computer (0..63).
                    std::uint64_t spent = 0;
                    for (const SkeletonNode& n : o.nodes) spent += n.ledgerSpent;
                    long hs = -1, hc = -1;
                    double hf = -1.0;
                    int tm = -2, bsd = -1;
                    for (const SkeletonNode& n : o.nodes) {
                      if (!n.alive || n.neuron != NeuronType::Computer) continue;
                      if (std::find(bud.begin(), bud.end(), n.id) != bud.end()) continue;
                      if (hs < 0) {
                        hs = static_cast<long>(n.store.size());
                        hc = static_cast<long>(stem::cellCapacity(o, n));
                        hf = stem::stemSenseReadings(o, n)[0];
                        tm = n.lastTemplate;
                      }
                      const auto& tps = n.energyRegister.templates;
                      if (n.lastTemplate >= 0 && static_cast<std::size_t>(n.lastTemplate) < tps.size()) {
                        const auto& dr = tps[static_cast<std::size_t>(n.lastTemplate)].drive;
                        for (std::size_t s = 0; s < n.socketTypes.size() && s < dr.size(); ++s) {
                          if (n.socketTypes[s] == SocketType::BudSite) bsd = std::max(bsd, static_cast<int>(dr[s]));
                        }
                      }
                    }
                    std::ostringstream x;
                    x << spent << ',' << o.ledgerEntropy << ',' << hs << ',' << hc << ',' << fmt(hf, 4)
                      << ',' << tm << ',' << bsd;
                    return x.str();
                  }() << '\n';
        }
      }

      // --trace-husks: when an organism first has its alive flag set and no live cell, print it
      // and what it was the tick before (measurement only).
      if (opt.traceHusks) {
        static std::unordered_map<std::uint32_t, std::string> lastDesc;
        static std::unordered_set<std::uint32_t> huskSeen;
        std::unordered_map<std::uint32_t, std::string> desc;
        for (const Organism& o : cells.organisms()) {
          std::ostringstream d;
          int live = 0;
          d << "nodes=" << o.nodes.size() << " buds=" << o.buds.size()
            << " axons=" << o.neuralAxons.size()
            << " sacs=" << o.sacs.size() << " [";
          for (const SkeletonNode& n : o.nodes) {
            live += n.alive ? 1 : 0;
            d << n.id << ":" << (n.alive ? "A" : "-") << static_cast<int>(n.deathStage) << "n"
              << static_cast<int>(n.neuron) << "s" << n.store.size() << " ";
          }
          d << "]";
          desc[o.id] = d.str();
          if (o.alive && live == 0 && huskSeen.insert(o.id).second) {
            std::cerr << "HUSK t=" << t << " org=" << o.id << " origin=" << static_cast<int>(o.origin)
                      << "\n  now : " << d.str() << "\n  prev: "
                      << (lastDesc.count(o.id) ? lastDesc[o.id] : std::string("(new)")) << "\n";
          }
        }
        lastDesc.swap(desc);
      }

      // New organisms (ids only grow), in id order so a parent born this tick is tagged first.
      nowAlive.clear();
      splitParents.clear();
      std::vector<const Organism*> fresh;
      std::uint32_t newMax = maxIdSeen;
      for (const Organism& o : cells.organisms()) {
        if (o.alive && std::any_of(o.nodes.begin(), o.nodes.end(),
                                   [](const SkeletonNode& n) { return n.alive; })) {
          nowAlive.insert(o.id);  // living: a live cell (a husk is not)
        }
        if (o.id > maxIdSeen) {
          fresh.push_back(&o);
          newMax = std::max(newMax, o.id);
        }
      }
      std::sort(fresh.begin(), fresh.end(),
                [](const Organism* a, const Organism* b) { return a->id < b->id; });
      for (const Organism* o : fresh) {
        Tag tg;
        const auto it = tags.find(o->parentOrganismId);
        if (it != tags.end()) {
          tg = it->second;
        }
        if (o->origin == OrganismOrigin::Birth) {
          tg.generation += 1;
          ++birthsDay;
          ++birthsCum;
        } else if (o->origin == OrganismOrigin::Fusion) {
          // Both parents ended in it (D259): neither is a death.
          ++fusionsCum;
          splitParents.insert(o->parentOrganismId);
          splitParents.insert(o->fusionParentOrganismId);
          fusionList.push_back(std::to_string(o->id) + "@" + std::to_string(t) + ":" +
                               std::to_string(o->parentOrganismId) + "+" +
                               std::to_string(o->fusionParentOrganismId) + ":" +
                               std::to_string(o->nodes.size()));
        } else {
          ++splitsDay;
          ++splitsCum;
          splitParents.insert(o->parentOrganismId);
        }
        tags[o->id] = tg;
        // four_types (2026-12-20, Paul): 1 when the new body holds all four cell types alive at the
        // tick it appears (the Grover/viability rule), so a child released early counts as a child
        // only if it is complete. The same test as the end dump's viable column.
        int fm = 0, fa = 0, fp = 0, fc = 0;
        for (const SkeletonNode& n : o->nodes) {
          if (!n.alive) continue;
          fm += n.neuron == NeuronType::Mouth;
          fa += n.neuron == NeuronType::Actuator;
          fp += n.neuron == NeuronType::Perceptor;
          fc += n.neuron == NeuronType::Computer;
        }
        const bool fourTypes = fm > 0 && fa > 0 && fp > 0 && fc > 0;
        events << t << ',' << o->id << ',' << o->parentOrganismId << ',' << originName(o->origin)
               << ',' << tg.founder << ',' << tg.generation << ',' << (fourTypes ? 1 : 0) << ','
               << (o->origin == OrganismOrigin::Birth ? o->pedigreeParentOrganismId : 0u) << '\n';
        if (opt.saveBirths && fourTypes && o->origin == OrganismOrigin::Birth) {
          const fs::path bdir = fs::path(opt.out) / "births";
          fs::create_directories(bdir);
          const std::string note = "longrun seed " + std::to_string(opt.seed) + ", tick " +
                                   std::to_string(t) + ", organism " + std::to_string(o->id) +
                                   ", body " + std::to_string(tg.founder) + ", generation " +
                                   std::to_string(tg.generation) + ", born with four types";
          std::string e;
          if (!saveGenomeFile((bdir / ("ind-" + std::to_string(o->id) + ".json")).string(),
                              carriedGenome(*o), note, &e)) {
            std::cerr << "evo-lab-longrun: genome save failed: " << e << "\n";
          }
        }
        int liveCells = 0, livePlacentas = 0;
        for (const SkeletonNode& n : o->nodes) {
          liveCells += n.alive ? 1 : 0;
          livePlacentas += n.alive && !isBodyCellType(n.neuron) ? 1 : 0;
        }
        if (liveCells == 1 && livePlacentas == 1) {
          orphanPlacentas.push_back(std::to_string(o->id) + "@" + std::to_string(t) + ":" +
                                    originName(o->origin));
        }
      }
      maxIdSeen = newMax;
      {
        const HgtDockPassReport& hgt = cells.lastHgtReport();
        fusionEventsCum += static_cast<std::uint64_t>(hgt.fusionEvents);
        fusionNoSocketCum += static_cast<std::uint64_t>(hgt.fusionNoSocket);
        fusionNoRoomCum += static_cast<std::uint64_t>(hgt.fusionNoRoom);
        fusionCeilingCum += static_cast<std::uint64_t>(hgt.fusionCeiling);
        fusionStaleCum += static_cast<std::uint64_t>(hgt.fusionStale);
        fusionDriftCum += hgt.energyDrift;
      }
      // --trace-buds, after.csv (Paul 2026-12-24, measurement only): what becomes of a placenta when
      // its pregnancy ends, and of its mother in the day after.
      if (opt.traceBuds) {
        for (const BudEnd& e : cells.lastReproductionReport().budEnds) {
          if (e.result.colony) continue;
          for (const Organism& o : cells.organisms()) {
            if (o.id != e.motherId) continue;
            const SkeletonNode* pl = o.findNode(e.placentaNodeId);
            const SkeletonNode* hub = o.findNode(e.hubNodeId);
            if (hub == nullptr) break;
            AfterTrack a;
            a.end = t;
            a.reason = budEndReasonName(e.result.reason);
            a.born = e.result.born;
            a.hubUid = hub->uid;
            a.hubStore = hub->store.size();
            if (pl != nullptr) {
              a.placentaUid = pl->uid;
              a.store = pl->store.size();
              a.structure = pl->structuralMass;
              a.out0 = a.out = pl->ledgerAxonOut;
              for (const NeuralAxon& x : o.neuralAxons) {
                if (x.srcNodeId == hub->id && x.dstNodeId == pl->id) a.joinUid = x.uid;
              }
            }
            for (const SkeletonNode& n : o.nodes) {
              if (n.neuron == NeuronType::Mouth && n.alive && !nodeInBud(o, n.id)) {
                a.mouthUid = n.uid;
                a.eaten0 = a.eaten = n.ledgerIngested;
                break;
              }
            }
            afterTracks.push_back(a);
            break;
          }
        }
        for (AfterTrack& a : afterTracks) {
          const bool due = t == a.end + kTicksPerDay;
          if (t == a.end || (a.gone != 0 && !due && a.dayDone)) continue;
          bool there = false;
          for (const Organism& o : cells.organisms()) {
            for (const SkeletonNode& n : o.nodes) {
              if (a.placentaUid != 0 && n.uid == a.placentaUid) {
                there = true;
                a.out = n.ledgerAxonOut;
              }
              if (due && n.uid == a.hubUid) {
                a.hubAlive = n.alive;
                a.hubStoreAfter = n.store.size();
              }
              if (due && a.mouthUid != 0 && n.uid == a.mouthUid) a.eaten = n.ledgerIngested;
            }
            for (const NeuralAxon& x : o.neuralAxons) {
              if (due && a.joinUid != 0 && x.uid == a.joinUid) {
                a.joinAfter = x.uncappedNodeId != 0 ? 1 : 2;
              }
              // What the mother drives into the open join while her placenta dies (into the water).
              if (a.joinUid != 0 && x.uid == a.joinUid && x.uncappedNodeId != 0) {
                a.joinBled += x.lastCarriedBytes;
              }
            }
          }
          if (!there && a.gone == 0) a.gone = t;
          a.dayDone = a.dayDone || due;
          if (a.dayDone && a.gone != 0) {
            afterCsv << a.end << ',' << a.reason << ',' << (a.born ? 1 : 0) << ',' << a.hubUid << ','
                     << a.store << ',' << a.structure << ',' << a.out - a.out0 << ','
                     << (a.gone != 0 ? static_cast<long>(a.gone - a.end) : -1L) << ',' << a.joinAfter
                     << ',' << (a.hubAlive ? 1 : 0) << ',' << a.hubStore << ',' << a.hubStoreAfter
                     << ',' << a.eaten - a.eaten0 << ',' << a.joinBled << '\n';
            a.done = true;
          }
        }
        afterTracks.erase(std::remove_if(afterTracks.begin(), afterTracks.end(),
                                         [](const AfterTrack& a) { return a.done; }),
                          afterTracks.end());
      }
      if (opt.traceBuds) {
        for (const BudEnd& e : cells.lastReproductionReport().budEnds) {
          if (e.result.childId == 0) continue;
          const Organism* child = nullptr;
          const Organism* mother = nullptr;
          for (const Organism& o : cells.organisms()) {
            if (o.id == e.result.childId) child = &o;
            if (o.id == e.motherId) mother = &o;
          }
          if (child == nullptr) continue;
          MealTrack m;
          bool has[6] = {};
          for (const SkeletonNode& n : child->nodes) {
            if (!n.alive) continue;
            m.cells.push_back(n.uid);
            has[static_cast<int>(n.neuron)] = true;
            if (n.neuron == NeuronType::Mouth) m.childMouth = n.uid;
          }
          if (!(has[1] && has[2] && has[3] && has[4])) continue;
          m.born = t;
          m.childId = child->id;
          if (mother != nullptr) {
            for (const SkeletonNode& n : mother->nodes) {
              if (n.neuron == NeuronType::Mouth && n.alive && !nodeInBud(*mother, n.id) &&
                  m.motherMouth == 0) {
                m.motherMouth = n.uid;
                m.motherEaten0 = n.ledgerIngested;
              }
              if (n.id == e.placentaNodeId) {
                m.placentaUid = n.uid;
                m.placentaThere = true;
                m.px = n.worldX;
                m.pz = n.worldZ;
              }
            }
          }
          mealTracks.push_back(std::move(m));
        }
        for (MealTrack& m : mealTracks) {
          bool there = false;
          bool has[6] = {};
          float mx[2] = {}, mz[2] = {};
          const std::uint64_t ateBefore[2] = {m.childAte, m.motherAte};
          bool mouth[2] = {false, false};
          for (const Organism& o : cells.organisms()) {
            for (const SkeletonNode& n : o.nodes) {
              if (n.uid == m.childMouth || (m.motherMouth != 0 && n.uid == m.motherMouth)) {
                const int i = n.uid == m.childMouth ? 0 : 1;
                (i == 0 ? m.childAte : m.motherAte) =
                    n.ledgerIngested - (i == 0 ? 0 : m.motherEaten0);
                mouth[i] = n.alive;
                mx[i] = n.worldX;
                mz[i] = n.worldZ;
              }
              if (n.alive && std::find(m.cells.begin(), m.cells.end(), n.uid) != m.cells.end()) {
                has[static_cast<int>(n.neuron)] = true;
              }
              if (m.placentaUid != 0 && n.uid == m.placentaUid) {
                there = true;
                m.px = n.worldX;
                m.pz = n.worldZ;
                // Its strands: a tape of one of its sockets, a bleed of an axon it or its join is on.
                for (const EnergonBlob& b : energon.blobs()) {
                  if (b.strandOrganism != o.id) continue;
                  if (b.strandKind == static_cast<std::uint8_t>(EmissionKind::Bleed)) {
                    const NeuralAxon* a = o.findNeuralAxonById(b.strandNode);
                    if (a != nullptr && a->srcNodeId == n.id) m.spill.emplace(b.id, 0);
                  } else if (b.strandNode == n.id) {
                    m.spill.emplace(b.id, 0);
                  }
                }
              }
            }
          }
          if (m.placentaThere && !there) {
            m.placentaThere = false;  // its last remains: new, free, where it was
            for (const EnergonBlob& b : energon.blobs()) {
              if (b.id > lastBlobId && b.origin == EnergonOrigin::Fragment && !b.attached() &&
                  std::hypot(b.x - m.px, b.z - m.pz) <= kWorldCellSize) {
                m.spill.emplace(b.id, 0);
              }
            }
          }
          if (!m.spill.empty()) {
            const std::uint64_t ate[2] = {m.childAte - ateBefore[0], m.motherAte - ateBefore[1]};
            float best[2] = {kWorldCellSize, kWorldCellSize};
            bool spillNearest[2] = {false, false};
            for (const EnergonBlob& b : energon.blobs()) {
              const auto it = m.spill.find(b.id);
              if (it != m.spill.end()) {
                m.spilled += b.value > it->second ? b.value - it->second : 0;
                it->second = b.value;
              }
              for (int i = 0; i < 2; ++i) {
                if (ate[i] == 0) continue;
                const float rim = std::hypot(b.x - mx[i], b.z - mz[i]) - b.radius;
                if (rim <= best[i]) {
                  best[i] = rim;
                  spillNearest[i] = it != m.spill.end();
                }
              }
            }
            m.childFromSpill += spillNearest[0] ? ate[0] : 0;
            m.motherFromSpill += spillNearest[1] ? ate[1] : 0;
          }
          for (const std::uint64_t quarters : {1ULL, 4ULL, 12ULL, 28ULL}) {
            if (t != m.born + quarters * kTicksPerDay / 4) continue;
            std::uint64_t left = 0, near = 0;
            for (const EnergonBlob& b : energon.blobs()) {
              if (m.spill.count(b.id) == 0) continue;
              left += b.value;
              bool close = false;
              for (int i = 0; i < 2; ++i) {
                close = close || (mouth[i] && std::hypot(b.x - mx[i], b.z - mz[i]) - b.radius <=
                                                  5.0f * kWorldCellSize);
              }
              near += close ? b.value : 0;
            }
            const double unit = static_cast<double>(kStorageUnitFieldValue);
            m.row += "," + std::to_string(m.childAte) + "," + std::to_string(m.motherAte) + "," +
                     ((has[1] && has[2] && has[3] && has[4]) ? "1" : "0") + "," +
                     std::to_string(std::llround(static_cast<double>(left) / unit)) + "," +
                     std::to_string(std::llround(static_cast<double>(near) / unit)) + "," +
                     std::to_string(std::llround(static_cast<double>(m.spilled) / unit)) + "," +
                     std::to_string(m.childFromSpill) + "," + std::to_string(m.motherFromSpill);
          }
        }
        for (const EnergonBlob& b : energon.blobs()) lastBlobId = std::max(lastBlobId, b.id);
        mealTracks.erase(std::remove_if(mealTracks.begin(), mealTracks.end(),
                                        [&](const MealTrack& m) {
                                          if (t < m.born + 7ULL * kTicksPerDay) return false;
                                          mealsCsv << m.born << ',' << m.childId << m.row << '\n';
                                          return true;
                                        }),
                         mealTracks.end());
      }
      for (const BudEnd& e : cells.lastReproductionReport().budEnds) {
        const BudReleaseResult& r = e.result;
        std::string key = budEndReasonName(r.reason);
        key += e.tear == CordTear::Gone       ? "_gone"
               : e.tear == CordTear::CellDied ? "_cell_died"
               : e.tear == CordTear::Detached ? "_detached"
                                              : "";
        key += r.born ? "/born" : r.colony ? "/colony" : r.killed ? "/killed"
               : r.releasedEarly ? "/early" : "/no_child";
        ++budEndCounts[key];
        cleanBirthsCum += r.born ? 1 : 0;
        earlyReleasesCum += r.releasedEarly ? 1 : 0;
      }
      if (opt.traceBuds) {
        for (auto& kv : budTracks) kv.second.seenNow = false;
        for (auto& kv : sacTracks) kv.second.seenNow = false;
        std::unordered_map<std::uint32_t, const Organism*> byId;
        for (const Organism& o : cells.organisms()) {
          byId[o.id] = &o;
          if (!o.alive) continue;
          if (o.buds.empty() && o.sacs.empty()) continue;
          const Tag& tg = tags[o.id];
          int own = 0;
          if (!o.buds.empty()) {
            const std::vector<std::uint32_t> budIds = budNodeIds(o);
            for (const SkeletonNode& n : o.nodes) {
              own += n.alive && std::find(budIds.begin(), budIds.end(), n.id) == budIds.end();
            }
          }
          for (const BudState& b : o.buds) {
            const std::string key = std::to_string(tg.founder) + "|" + std::to_string(b.startTick) +
                                    "|" + std::to_string(b.hubNodeId) + "|" +
                                    std::to_string(b.placentaNodeId);
            auto it = budTracks.find(key);
            const SkeletonNode* hub = o.findNode(b.hubNodeId);
            if (it == budTracks.end()) {
              BudTrack k;
              k.hub = b.hubNodeId;
              k.placenta = b.placentaNodeId;
              k.start = b.startTick;
              k.firstSeen = t;
              k.lastProgress = t;
              k.unseated = b.unseatedCell;
              k.copyDiff = copyDiffers(b.genome, hub != nullptr ? hub->plan.get() : nullptr);
              it = budTracks.emplace(key, k).first;
            }
            BudTrack& k = it->second;
            k.seenNow = true;
            k.mother = o.id;
            k.founder = tg.founder;
            k.generation = tg.generation;
            k.lastSeen = t;
            if (b.builder.executed != k.executed) k.lastProgress = t;
            // The longest gap between commands done (Paul 2026-12-24; BudStep::succeeded read off
            // the head's counts: executed, not fizzled, a WIRE once its axon is complete), and what
            // the head was waiting on in it: the instruction, and which wait grew the most.
            // Kept by the bud's plan, not by this track's key: a fusion renumbers a body's cells and
            // its bud is then seen as a new track.
            {
              GapTrack& gap = gapTracks[b.plan.get()];
              gap.plan = b.plan;
              const int done = b.builder.executed - b.builder.fizzled -
                               (b.builder.wireHoldAxon != 0 ? 1 : 0);
              const int w[3] = {b.builder.waits, b.builder.roomWaits, b.builder.growthWaits};
              if (gap.doneAt == 0) {
                gap.doneAt = t;
                gap.whole = t <= b.startTick + 1;
              }
              if (const NeuralAxon* j = o.findNeuralAxonById(b.joinAxonId)) {
                gap.sent += j->lastCarriedBytes;
              }
              if (done > gap.done) {
                std::copy(w, w + 3, gap.waitsNow);
                gap.close(t);
                gap.done = done;
                gap.doneAt = t;
                std::copy(w, w + 3, gap.waitsAtDone);
              }
              gap.pc = b.builder.head.pc;
              std::copy(w, w + 3, gap.waitsNow);
              gap.strand = b.headStrand;
              k.gap = gap;
            }
            k.steps = static_cast<long>(b.genome.fruiting.buildOrder.size());
            k.nextStep = static_cast<long>(b.nextStep);
            long ba = 0;
            for (const std::uint32_t id : b.builtNodeIds) {
              const SkeletonNode* c = id ? o.findNode(id) : nullptr;
              ba += (c != nullptr && c->alive) ? 1 : 0;
            }
            k.builtAlive = ba;
            k.executed = b.builder.executed;
            k.fizzled = b.builder.fizzled;
            k.waits = b.builder.waits;
            k.roomWaits = b.builder.roomWaits;
            k.growthWaits = b.builder.growthWaits;
            k.lastPc = b.builder.lastPc;
            k.halted = b.builder.halted;
            k.unseated = b.unseatedCell;
            const SkeletonNode* pl = o.findNode(b.placentaNodeId);
            k.plStore = pl != nullptr ? static_cast<long>(pl->store.size()) : -1;
            k.plStage = pl != nullptr ? (pl->alive ? 0 : 1 + static_cast<int>(pl->deathStage)) : -1;
            k.motherOwn = own;
            {
              // (ARK 5 trace) the bud's live cells other than its placenta, and the WIRE the head
              // waits on: -1 none, 0 axon gone, 1 source cell dead or gone, 2 target dead, gone or
              // open, 3 still growing, 4 grown (to be checked next step).
              long bc = 0;
              for (const std::uint32_t id : budNodeIds(o)) {
                const SkeletonNode* c = o.findNode(id);
                bc += (id != b.placentaNodeId && c != nullptr && c->alive) ? 1 : 0;
              }
              k.budCellsLive = bc;
              k.budCellsMax = std::max(k.budCellsMax, bc);
              k.wireHold = b.builder.wireHoldAxon;
              k.wireState = -1;
              if (k.wireHold != 0) {
                const NeuralAxon* w = o.findNeuralAxonById(k.wireHold);
                if (w == nullptr) {
                  k.wireState = 0;
                } else {
                  const SkeletonNode* src = o.findNode(w->srcNodeId);
                  const SkeletonNode* dst = w->uncappedNodeId == 0 ? o.findNode(w->dstNodeId) : nullptr;
                  k.wireState = (src == nullptr || !src->alive) ? 1
                                : (dst == nullptr || !dst->alive) ? 2
                                : w->growing ? 3 : 4;
                }
              }
            }
            // The cord (placenta -> the child's first cell) and the join (hub -> placenta), since
            // 2026-12-19; cord_open_share was the hub's line (then the cord) before.
            const NeuralAxon* cordAx =
                b.cordAxonId != 0 ? o.findNeuralAxonById(b.cordAxonId) : nullptr;
            const NeuralAxon* joinAx = o.findNeuralAxonById(b.joinAxonId);
            k.cordState = b.cordAxonId == 0 ? -1
                          : (cordAx != nullptr && cordAx->uncappedNodeId == 0) ? 0
                                                                               : 1;
            if (t % 10 != 0) {
              continue;  // the rest is sampled every 10 ticks (cord open share, fill, stores)
            }
            ++k.ticks;
            k.cordOpen += (cordAx != nullptr && cordAx->lastCarriedBytes > 0) ? 1 : 0;
            k.joinOpen += (joinAx != nullptr && joinAx->lastCarriedBytes > 0) ? 1 : 0;
            if (hub != nullptr && hub->alive) {
              k.fillSum += stem::stemSenseReadings(o, *hub)[0];
              const long hs = static_cast<long>(hub->store.size());
              k.hubStoreSum += hs;
              k.hubStoreMin = k.hubStoreMin < 0 ? hs : std::min(k.hubStoreMin, hs);
            }
          }
          for (const BudSac& sc : o.sacs) {
            const std::string key = std::to_string(tg.founder) + "|" + std::to_string(sc.startTick) +
                                    "|" + std::to_string(sc.cellId) + "|" + std::to_string(sc.socket);
            auto it = sacTracks.find(key);
            if (it == sacTracks.end()) {
              SacTrack k;
              k.cell = sc.cellId;
              k.socket = sc.socket;
              k.start = sc.startTick;
              k.firstSeen = t;
              it = sacTracks.emplace(key, k).first;
            }
            SacTrack& k = it->second;
            k.seenNow = true;
            k.mother = o.id;
            k.founder = tg.founder;
            k.generation = tg.generation;
            k.lastSeen = t;
            k.lastFed = sc.lastFedTick;
            k.lastHeld = sc.built + sc.store.size();
            k.maxHeld = std::max(k.maxHeld, k.lastHeld);
            k.need = placentaBuildBytes(o.fruiting, world.entropyRate());
          }
        }
        const auto motherLiving = [&](std::uint32_t id) {
          const auto f = byId.find(id);
          if (f == byId.end() || !f->second->alive) return false;
          return std::any_of(f->second->nodes.begin(), f->second->nodes.end(),
                             [](const SkeletonNode& n) { return n.alive; });
        };
        for (auto it = budTracks.begin(); it != budTracks.end();) {
          const BudTrack& k = it->second;
          if (k.seenNow) {
            ++it;
            continue;
          }
          std::uint32_t child = 0;
          int childLive = -1;
          for (const Organism* f : fresh) {
            if (f->origin == OrganismOrigin::Birth && f->parentOrganismId == k.mother) {
              child = f->id;
              childLive = 0;
              for (const SkeletonNode& n : f->nodes) childLive += n.alive ? 1 : 0;
              break;
            }
          }
          std::string outcome;
          // The sim's own account of the release this tick (ReproductionPassReport::budEnds,
          // 2026-12-19): born (BIRTH, viable), colony, unviable_birth (BIRTH, killed),
          // placenta_died, unseated, join_unpaid (the hub could not pay the join), join_sheared
          // (D257), cord_torn (ruling 2: released early, never killed).
          const BudEnd* ended = nullptr;
          for (const BudEnd& e : cells.lastReproductionReport().budEnds) {
            if (e.motherId == k.mother && e.placentaNodeId == k.placenta && e.hubNodeId == k.hub &&
                e.startTick == k.start) {
              ended = &e;
            }
          }
          if (ended != nullptr) {
            const BudReleaseResult& r = ended->result;
            if (r.reason == BudEndReason::Birth) {
              outcome = r.born ? "born" : r.colony ? "colony" : "unviable_birth";
            } else {
              outcome = budEndReasonName(r.reason);
            }
            if (ended->tear == CordTear::Gone) outcome += "_gone";
            if (ended->tear == CordTear::CellDied) outcome += "_cell_died";
            if (ended->tear == CordTear::Detached) outcome += "_detached";
            if (r.childId != 0) {
              child = r.childId;
              childLive = 0;
              for (const Organism* f : fresh) {
                if (f->id == r.childId) {
                  for (const SkeletonNode& n : f->nodes) childLive += n.alive ? 1 : 0;
                }
              }
            }
          } else if (child != 0) {
            outcome = childLive > 0 ? "born" : "unviable_child";
          } else if (!motherLiving(k.mother)) {
            outcome = "mother_died";
          } else {
            const Organism* m = byId[k.mother];
            const SkeletonNode* pl = m->findNode(k.placenta);
            if (pl != nullptr && pl->alive) {
              outcome = "colony";
            } else if (k.unseated) {
              outcome = "unseated";
            } else if (k.plStage > 0 || k.plStore == 0) {
              outcome = "placenta_died";
            } else {
              outcome = "cut_loose";  // no release reported (unknown)
            }
          }
          {
            BudTrack closed = k;
            if (outcome == "born") closed.gap.close(t);  // BIRTH is the last command done
            writeBud(t, outcome, closed, child, childLive);
          }
          it = budTracks.erase(it);
        }
        for (auto it = sacTracks.begin(); it != sacTracks.end();) {
          const SacTrack& k = it->second;
          if (k.seenNow) {
            ++it;
            continue;
          }
          std::string outcome = "gone";
          const auto f = byId.find(k.mother);
          if (!motherLiving(k.mother)) {
            outcome = "mother_died";
          } else if (f != byId.end()) {
            for (const BudState& b : f->second->buds) {
              if (b.hubNodeId == k.cell && b.startTick == t) outcome = "placenta_built";
            }
          }
          writeSac(t, outcome, k);
          it = sacTracks.erase(it);
        }
      }
      // Deaths: living last tick (a live cell), not living now (gone, or a husk with no live
      // cell), and not ended by a split into new organisms.
      for (const std::uint32_t id : aliveIds) {
        if (!nowAlive.count(id) && !splitParents.count(id)) {
          ++deathsDay;
          ++deathsCum;
        }
      }
      aliveIds.swap(nowAlive);

      if (t % kTicksPerDay == 0) {
        dayRow(t);
        if (t % (static_cast<std::uint64_t>(opt.snapDays) * kTicksPerDay) == 0) {
          snapshot(t);
        }
        if (opt.checkpointEvery > 0 &&
            t % (static_cast<std::uint64_t>(opt.checkpointEvery) * kTicksPerDay) == 0) {
          checkpoint(t);
        }
        if (opt.checkpointAtEnd && t == opt.ticks &&
            (opt.checkpointEvery <= 0 ||
             t % (static_cast<std::uint64_t>(opt.checkpointEvery) * kTicksPerDay) != 0)) {
          checkpoint(t);  // --checkpoint-at-end (measurement only): resume here exactly
        }
        if (aliveIds.empty()) {
          std::cout << "the world is empty at tick " << t << "; stopping" << std::endl;
          stoppedEarly = true;
          stopReason = "empty";
          break;
        }
        if (opt.maxWallSecs > 0.0 && wallSecs() > opt.maxWallSecs) {
          std::cout << "wall budget " << opt.maxWallSecs << " s passed at tick " << t
                    << "; stopping" << std::endl;
          stoppedEarly = true;
          stopReason = "wall";
          if (t % (static_cast<std::uint64_t>(std::max(1, opt.checkpointEvery)) * kTicksPerDay) != 0) {
            checkpoint(t);  // the run can be resumed from where the wall stopped it
          }
          break;
        }
      }
      if (opt.stopEvery > 0 && t % opt.stopEvery == 0) {
        const std::uint64_t leg = t / opt.stopEvery;
        const std::size_t pop = aliveIds.size();
        std::cout << "leg " << leg << " end, tick " << t << ": population " << pop
                  << (static_cast<long>(pop) <= opt.stopFloor ? " <= floor; stop" : "; go on")
                  << std::endl;
        if (static_cast<long>(pop) <= opt.stopFloor) {
          stoppedEarly = true;  // the day row and snapshot of an off-day tick follow the loop
          stopReason = "floor";
          stopLeg = leg;
          break;
        }
      }
    }
  } catch (const std::exception& e) {
    std::cerr << "evo-lab-longrun: exception at tick " << t << ": " << e.what() << std::endl;
    days.flush();
    events.flush();
    return 3;
  }
  const std::uint64_t endTick = world.tickCount();
  if (endTick % kTicksPerDay != 0) {
    dayRow(endTick);
  }
  if (endTick % (static_cast<std::uint64_t>(opt.snapDays) * kTicksPerDay) != 0) {
    snapshot(endTick);
  }

  if (opt.traceBuds) {
    for (const auto& kv : budTracks) writeBud(endTick, "open_at_end", kv.second, 0, -1);
    for (const MealTrack& m : mealTracks) mealsCsv << m.born << ',' << m.childId << m.row << '\n';
    for (const auto& kv : sacTracks) writeSac(endTick, "open_at_end", kv.second);
    budsCsv.flush();
    sacsCsv.flush();
  }
  int viableEnd = 0;
  if (opt.endDump) {
    const fs::path vdir = fs::path(opt.out) / "viable";
    fs::create_directories(vdir);
    std::ofstream ec(fs::path(opt.out) / "end.csv", std::ios::trunc);
    ec << "tick,id,founder,generation,origin,parent,live,own_live,mouth,actuator,perceptor,"
          "computer,buds,viable\n";
    for (const Organism& o : cells.organisms()) {
      if (!o.alive) {
        continue;
      }
      const std::vector<std::uint32_t> bud = budNodeIds(o);
      int live = 0, own = 0, m = 0, a = 0, p = 0, c = 0;
      for (const SkeletonNode& n : o.nodes) {
        if (!n.alive) {
          continue;
        }
        ++live;
        if (std::find(bud.begin(), bud.end(), n.id) != bud.end()) {
          continue;
        }
        ++own;
        m += n.neuron == NeuronType::Mouth;
        a += n.neuron == NeuronType::Actuator;
        p += n.neuron == NeuronType::Perceptor;
        c += n.neuron == NeuronType::Computer;
      }
      const bool viable = m > 0 && a > 0 && p > 0 && c > 0;
      const Tag& tg = tags[o.id];
      ec << endTick << ',' << o.id << ',' << tg.founder << ',' << tg.generation << ','
         << originName(o.origin) << ',' << o.parentOrganismId << ',' << live << ',' << own << ','
         << m << ',' << a << ',' << p << ',' << c << ',' << o.buds.size() << ','
         << (viable ? 1 : 0) << '\n';
      if (viable) {
        ++viableEnd;
        const Genome g = carriedGenome(o);
        const std::string note = "longrun seed " + std::to_string(opt.seed) + ", tick " +
                                 std::to_string(endTick) + ", organism " + std::to_string(o.id) +
                                 ", body " + std::to_string(tg.founder) + ", generation " +
                                 std::to_string(tg.generation) + ", viable at the end";
        std::string e;
        if (!saveGenomeFile((vdir / ("ind-" + std::to_string(o.id) + ".json")).string(), g, note,
                            &e)) {
          std::cerr << "evo-lab-longrun: genome save failed: " << e << "\n";
          return 3;
        }
      }
    }
  }

  const PopulationEnergyAudit auditEnd = cells.energyAudit();
  const NonFiniteReport& nonFinite = cells.nonFiniteWatch().first();
  std::ofstream sum(fs::path(opt.out) / "summary.txt", std::ios::trunc);
  sum << "tool evo-lab-longrun\nfounders " << opt.founders << " (" << set.name << ", " << members
      << " members)\nseed " << opt.seed << "\ncampers " << opt.campers << "\nsupply "
      << opt.supply << "\nentropy_rate " << opt.entropyRate << "\nticks_asked " << opt.ticks
      << "\nticks_run " << endTick << "\nstopped_early " << (stoppedEarly ? 1 : 0)
      << "\nstop_reason " << stopReason << "\nstop_floor " << opt.stopFloor << "\nstop_every "
      << opt.stopEvery << "\nstop_leg " << stopLeg
      << "\nbirths " << birthsCum << "\ndeaths " << deathsCum << "\nalive_end " << aliveIds.size()
      << "\nledger_drift_end " << auditEnd.drift() << "\nnon_finite_events "
      << cells.nonFiniteWatch().eventCount() << "\nnon_finite_first_tick "
      << (nonFinite.found ? std::to_string(nonFinite.tick) : std::string("none"))
      << "\nwall_secs " << fmt(wallSecs(), 1) << "\ncommit " << stamp::kCommit << "\ndirty "
      << stamp::kDirty << "\nsource_hash " << stamp::kSourceHash << "\nplatform "
      << stamp::kPlatform << "\ncompiler " << stamp::kCompiler << "\nbuild_type "
      << stamp::kBuildType << "\nfeedbag none\nviable_end " << viableEnd
      << "\ncheckpoint_every_days " << opt.checkpointEvery << "\ncheckpoints_written "
      << checkpointsWritten << "\nlast_checkpoint " << (lastCheckpoint.empty() ? "none" : lastCheckpoint)
      << "\nresumed_at_ticks";
  for (const long long r : resumes) {
    sum << ' ' << r;
  }
  if (resumes.empty()) {
    sum << " none";
  }
  sum << "\nbirths_viable " << cleanBirthsCum << "\nreleased_early " << earlyReleasesCum
      << "\nbud_ends";
  for (const auto& kv : budEndCounts) {
    sum << ' ' << kv.first << '=' << kv.second;
  }
  sum << "\nfusions " << fusionsCum << "\nsplits " << splitsCum << "\nfusion_draws "
      << fusionEventsCum << " no_socket=" << fusionNoSocketCum << " no_room=" << fusionNoRoomCum
      << " ceiling=" << fusionCeilingCum << " stale=" << fusionStaleCum
      << "\nfusion_drift " << fusionDriftCum << "\nfusion_list";
  for (const std::string& f : fusionList) {
    sum << ' ' << f;
  }
  if (fusionList.empty()) {
    sum << " none";
  }
  sum << "\norphan_placentas " << orphanPlacentas.size();
  for (const std::string& o : orphanPlacentas) {
    sum << ' ' << o;
  }
  sum << "\nper_member";
  for (int c : seeding.perMember) {
    sum << ' ' << c;
  }
  sum << '\n';
  std::cout << "done: ticks " << endTick << ", births " << birthsCum << ", alive "
            << aliveIds.size() << ", drift " << auditEnd.drift() << ", non-finite "
            << cells.nonFiniteWatch().eventCount() << ", " << fmt(wallSecs(), 1) << " s"
            << std::endl;
  return 0;
}
