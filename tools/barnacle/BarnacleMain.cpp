// evo-lab-barnacle: the barnacle test, the baseline test of the vent world (Paul, 2026-12-14).
//
// One body (a genome file) alone in an empty world (no founders, no feed bag) on a given seed,
// its mouth placed on a chosen sea vent. It runs N ticks and reports whether the body can live on
// what the vent ejects: net units a tick, intake, spend, the vent's output, the share of its own
// vent's output eaten, the objects bitten (meals), death, distance from the vent, births and buds.
//
//   evo-lab-barnacle --body PATH --seed N [--vent deep|median|INDEX] [--pin] [--ticks N]
//                    [--every N] [--out PREFIX] [--supply X] [--entropy-rate X]
//
// Modes:
//   passive (default): the body runs on its own genome, free to drift.
//   --pin: TOOL CHEAT, not physics. Before every tick the tool moves the whole body back to its
//          start position and heading (a rigid move of every cell, velocities zeroed). The body's
//          shape, cells and drives are its own. It gives the upper bound of a "true barnacle".
//
// The world is the app's (evo-lab --headless) on that seed: terrain, tide, vents and their
// plumes, rot, the field's byte cap for the default camper count. Nothing is seeded but the body.
// The tool reads the sim's probe telemetry (EnergonField::poemRecords / poemBites) and changes
// no sim behaviour; the only write into the world is the labelled pin.
//
// Vent objects are whatever the vents eject (today, the poem corpus): the tool names them by the
// corpus file name and measures them in bytes and value, whatever the corpus is.

#include "sim/BarrenWorld.hpp"
#include "sim/CellPopulation.hpp"
#include "sim/DayCycle.hpp"
#include "sim/Energon.hpp"
#include "sim/Genome.hpp"
#include "sim/GenomeIO.hpp"
#include "sim/SimConfig.hpp"
#include "sim/StemPhysics.hpp"
#include "sim/StemPhysicsConstants.hpp"
#include "sim/WorldConstants.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

using namespace evolab;

namespace {

constexpr double kUnitsPerValue =
    static_cast<double>(kEnergonUnitsPerByte) / static_cast<double>(kMeanFieldByteValue);

struct Options {
  std::string body;
  std::uint64_t seed = 42;
  bool seedGiven = false;
  std::string vent = "deep";
  bool pin = false;
  std::uint64_t ticks = 9000;
  std::uint64_t every = 150;
  std::string out;
  float supply = kSupplySeed;
  float entropyRate = kEntropyRate;
};

void usage() {
  std::cout
      << "evo-lab-barnacle --body PATH --seed N [--vent deep|median|INDEX] [--pin] [--ticks N]\n"
         "                 [--every N] [--out PREFIX] [--supply X] [--entropy-rate X]\n"
         "The barnacle test: one body alone in an empty world, its mouth on a sea vent.\n"
         "  --vent    deep: the deepest always-open vent at low tide (default); median: the\n"
         "            median-depth always-open vent; or a vent index. Grid-edge vents excluded.\n"
         "  --pin     TOOL CHEAT: hold the whole body at its start position before every tick\n"
         "            (the true-barnacle upper bound). Without it the body is passive.\n"
         "  --ticks   ticks to run (default 9000); 'late' = after day 1 (tick > 1800).\n"
         "  --every   per-tick CSV row interval (default 150).\n"
         "  --out     write PREFIX_summary.csv, PREFIX_ticks.csv, PREFIX_meals.csv,\n"
         "            PREFIX_vents.csv.\n"
         "  --supply, --entropy-rate: the world's dials (defaults as evo-lab).\n";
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
    } else if (arg == "--body") {
      o.body = next();
    } else if (arg == "--seed") {
      o.seed = std::stoull(next());
      o.seedGiven = true;
    } else if (arg == "--vent") {
      o.vent = next();
    } else if (arg == "--pin") {
      o.pin = true;
    } else if (arg == "--ticks") {
      o.ticks = std::stoull(next());
    } else if (arg == "--every") {
      o.every = std::max<std::uint64_t>(1, std::stoull(next()));
    } else if (arg == "--out") {
      o.out = next();
    } else if (arg == "--supply") {
      o.supply = std::stof(next());
    } else if (arg == "--entropy-rate") {
      o.entropyRate = parseEntropyRate(next());
    } else {
      throw std::runtime_error("unknown option " + arg);
    }
  }
  if (o.body.empty()) {
    throw std::runtime_error("--body is required");
  }
  if (!o.seedGiven) {
    throw std::runtime_error("--seed is required");
  }
  if (o.ticks == 0) {
    throw std::runtime_error("--ticks must be positive");
  }
  return o;
}

// The app's world for these dials (SmokeTest.cpp's smokeWorldStateHash / the debug session).
SimConfig worldConfig(const Options& o) {
  SimConfig config;
  config.seed = o.seed;
  config.supply = o.supply;
  config.entropyRate = o.entropyRate;
  return config;
}

EnergonConfig fieldConfig(const SimConfig& config) {
  EnergonConfig energonConfig;
  energonConfig.supply = config.supply;
  energonConfig.maxBytes = energonByteCap(std::max(4000, config.camperCount * 100));
  return energonConfig;
}

// --- Vent census ---------------------------------------------------------------------------------

struct VentCensus {
  std::vector<EnergonVent> vents;
  std::vector<std::uint64_t> openTicks;   // ticks open, by vent
  std::vector<float> depthLow;            // depth at the low-tide tick, by vent
  std::uint64_t lowTideTick = 0;
  std::vector<int> candidates;            // always open, not on the grid edge, by depth (desc)
};

// The world alone (no food, no bodies) for `ticks` ticks: which vents are open every tick, and
// each one's depth at the tick of lowest water. The vents are the field's own (findVents).
VentCensus runCensus(const SimConfig& config, std::uint64_t ticks) {
  BarrenWorld world(config.seed, config.resolution, makeTideFromConfig(config),
                    config.entropyRate);
  EnergonConfig cfg = fieldConfig(config);
  cfg.supply = 0.0f;  // the vents only; no objects, the corpus not read
  EnergonField field(config.seed, cfg);
  VentCensus census;
  float lowWater = std::numeric_limits<float>::infinity();
  for (std::uint64_t t = 0; t < ticks; ++t) {
    world.tick();
    field.tick(world, kWorldCellSize, kTerrainHeightScale);
    if (census.vents.empty()) {
      census.vents = field.vents();
      census.openTicks.assign(census.vents.size(), 0);
      census.depthLow.assign(census.vents.size(), 0.0f);
    }
    const float water = world.waterLevel();
    const bool low = water < lowWater;
    if (low) {
      lowWater = water;
      census.lowTideTick = world.tickCount();
    }
    for (std::size_t v = 0; v < census.vents.size(); ++v) {
      const float depth = world.depthAt(census.vents[v].cellX, census.vents[v].cellZ);
      census.openTicks[v] += depth > 0.0f ? 1 : 0;
      if (low) {
        census.depthLow[v] = depth;
      }
    }
  }
  for (std::size_t v = 0; v < census.vents.size(); ++v) {
    if (!census.vents[v].onEdge && census.openTicks[v] == ticks) {
      census.candidates.push_back(static_cast<int>(v));
    }
  }
  std::stable_sort(census.candidates.begin(), census.candidates.end(), [&](int a, int b) {
    return census.depthLow[a] > census.depthLow[b];
  });
  return census;
}

int pickVent(const VentCensus& census, const std::string& choice) {
  if (choice == "deep" || choice == "median") {
    if (census.candidates.empty()) {
      throw std::runtime_error("no always-open, non-edge vent on this seed");
    }
    if (choice == "deep") {
      return census.candidates.front();
    }
    // The median by depth at low tide (candidates are sorted deepest first; with an even count,
    // the shallower of the two middle vents).
    return census.candidates[census.candidates.size() / 2];
  }
  const int v = std::stoi(choice);
  if (v < 0 || v >= static_cast<int>(census.vents.size())) {
    throw std::runtime_error("--vent " + choice + ": no such vent (0.." +
                             std::to_string(census.vents.size() - 1) + ")");
  }
  return v;
}

// --- The body --------------------------------------------------------------------------------------

const SkeletonNode* firstMouth(const Organism& o, std::uint32_t preferId) {
  if (preferId != 0) {
    if (const SkeletonNode* n = o.findNode(preferId)) {
      if (n->alive && n->neuron == NeuronType::Mouth) {
        return n;
      }
    }
  }
  for (const SkeletonNode& n : o.nodes) {
    if (n.alive && n.neuron == NeuronType::Mouth) {
      return &n;
    }
  }
  return nullptr;
}

// TOOL CHEAT (--pin): the rigid move (2D Kabsch: rotation about the centroid, then translation)
// that best maps the start cells still in the body onto their start positions, applied to every
// cell of the body; the body's joint state is then measured from that pose (velocities zeroed).
// Not physics: the tool's hand on the body.
struct PinAnchor {
  std::unordered_map<std::uint32_t, std::pair<float, float>> start;  // node id -> start (x, z)
};

void pinBody(Organism& body, const PinAnchor& anchor, const BarrenWorld& world) {
  double cx = 0.0, cz = 0.0, sx = 0.0, sz = 0.0;
  int n = 0;
  for (const SkeletonNode& node : body.nodes) {
    const auto it = anchor.start.find(node.id);
    if (it == anchor.start.end()) {
      continue;
    }
    cx += node.worldX;
    cz += node.worldZ;
    sx += it->second.first;
    sz += it->second.second;
    ++n;
  }
  if (n == 0) {
    return;
  }
  cx /= n;
  cz /= n;
  sx /= n;
  sz /= n;
  double sinSum = 0.0, cosSum = 0.0;
  for (const SkeletonNode& node : body.nodes) {
    const auto it = anchor.start.find(node.id);
    if (it == anchor.start.end()) {
      continue;
    }
    const double ax = node.worldX - cx, az = node.worldZ - cz;
    const double bx = it->second.first - sx, bz = it->second.second - sz;
    cosSum += ax * bx + az * bz;
    sinSum += ax * bz - az * bx;
  }
  const double theta = n > 1 ? std::atan2(sinSum, cosSum) : 0.0;
  const double c = std::cos(theta), s = std::sin(theta);
  for (SkeletonNode& node : body.nodes) {
    const double ax = node.worldX - cx, az = node.worldZ - cz;
    node.worldX = static_cast<float>(sx + c * ax - s * az);
    node.worldZ = static_cast<float>(sz + s * ax + c * az);
  }
  body.adoptKinematicStateFromWorldPose(world, kWorldCellSize, kTerrainHeightScale);
}

// --- Accumulators ----------------------------------------------------------------------------

struct Window {
  double intake = 0.0;      // units from the field
  double spend = 0.0;       // units to entropy + released to the field
  double ventOut = 0.0;     // units: the vent's share of the flux while open
  double ownBitten = 0.0;   // value bitten from objects its own vent ejected
  double ventBitten = 0.0;  // value bitten from any vent's objects
  std::uint64_t ticks = 0;
};

struct Emitted {
  std::uint64_t vented = 0, bled = 0, sacLeak = 0;
};

struct ObjectMeal {
  std::uint32_t bytes = 0;
  std::uint32_t bites = 0;
  std::uint64_t value = 0;
  std::uint32_t firstTick = 0;
};

std::string fmt(double v, int decimals = 2) {
  if (!std::isfinite(v)) {
    return "nan";
  }
  char buf[64];
  std::snprintf(buf, sizeof buf, "%.*f", decimals, v);
  return buf;
}

std::string csvQuote(const std::string& s) {
  if (s.find_first_of(",\"\n") == std::string::npos) {
    return s;
  }
  std::string out = "\"";
  for (char ch : s) {
    out += ch;
    if (ch == '"') {
      out += '"';
    }
  }
  return out + "\"";
}

}  // namespace

int main(int argc, char** argv) {
  Options opt;
  try {
    opt = parseArgs(argc, argv);
  } catch (const std::exception& e) {
    std::cerr << "evo-lab-barnacle: " << e.what() << "\n";
    usage();
    return 2;
  }
  const auto wallStart = std::chrono::steady_clock::now();

  Genome genome;
  std::string error;
  if (!loadGenomeFile(opt.body, genome, &error)) {
    std::cerr << "evo-lab-barnacle: cannot load " << opt.body << ": " << error << "\n";
    return 2;
  }
  const SimConfig config = worldConfig(opt);

  // 1. The vent census on this seed over the run's ticks.
  const VentCensus census = runCensus(config, opt.ticks);
  int ventIndex = -1;
  try {
    ventIndex = pickVent(census, opt.vent);
  } catch (const std::exception& e) {
    std::cerr << "evo-lab-barnacle: " << e.what() << "\n";
    return 2;
  }
  const EnergonVent ventPlace = census.vents[static_cast<std::size_t>(ventIndex)];
  const std::size_t ventRank = static_cast<std::size_t>(
      std::find(census.candidates.begin(), census.candidates.end(), ventIndex) -
      census.candidates.begin());

  const std::string mode = opt.pin ? "pinned-CHEAT" : "passive";
  std::cout << "barnacle: body " << opt.body << ", seed " << opt.seed << ", " << opt.ticks
            << " ticks, mode " << mode << "\n";
  std::cout << "vents: " << census.vents.size() << " (always open, non-edge: "
            << census.candidates.size() << "); low tide at tick " << census.lowTideTick
            << "; chosen vent " << ventIndex << " (" << opt.vent << ") at ("
            << fmt(ventPlace.x) << ", " << fmt(ventPlace.z) << "), depth at low tide "
            << fmt(census.depthLow[ventIndex]) << ", open "
            << census.openTicks[ventIndex] << "/" << opt.ticks << " ticks"
            << (ventPlace.onEdge ? ", ON THE GRID EDGE" : "")
            << (ventRank < census.candidates.size()
                    ? ", depth rank " + std::to_string(ventRank + 1) + "/" +
                          std::to_string(census.candidates.size())
                    : std::string(", not an always-open non-edge vent"))
            << "\n";
  if (opt.pin) {
    std::cout << "PINNED = TOOL CHEAT: before every tick the tool moves the whole body back to its "
                 "start position and heading (the true-barnacle upper bound, not physics).\n";
  }
  std::cout << std::flush;

  // 2. The world, as the app makes it, with the body alone, its mouth on the vent.
  BarrenWorld world(config.seed, config.resolution, makeTideFromConfig(config),
                    config.entropyRate);
  DayCycle dayCycle(kTicksPerDay);
  EnergonField energon(config.seed, fieldConfig(config));
  CellPopulation cells;
  if (!cells.seedGenomeAt(world, kWorldCellSize, kTerrainHeightScale, ventPlace.x, ventPlace.z,
                          genome, config.seed)) {
    std::cerr << "evo-lab-barnacle: cannot seed the body at the vent (dry, or no body)\n";
    return 1;
  }
  const std::uint32_t bodyId = cells.organisms().back().id;
  std::uint32_t mouthId = 0;
  PinAnchor anchor;
  {
    Organism* body = cells.findById(bodyId);
    const SkeletonNode* mouth = firstMouth(*body, 0);
    if (mouth == nullptr) {
      std::cerr << "evo-lab-barnacle: the body has no live mouth\n";
      return 1;
    }
    mouthId = mouth->id;
    const float dx = ventPlace.x - mouth->worldX;
    const float dz = ventPlace.z - mouth->worldZ;
    for (SkeletonNode& node : body->nodes) {
      node.worldX += dx;
      node.worldZ += dz;
    }
    body->adoptKinematicStateFromWorldPose(world, kWorldCellSize, kTerrainHeightScale);
    for (const SkeletonNode& node : body->nodes) {
      anchor.start[node.id] = {node.worldX, node.worldZ};
    }
    std::cout << "body: organism " << bodyId << ", " << body->nodes.size() << " cells, mouth cell "
              << mouthId << " placed on the vent\n";
  }

  // 3. Run.
  std::ofstream ticksCsv;
  if (!opt.out.empty()) {
    ticksCsv.open(opt.out + "_ticks.csv");
    ticksCsv << "tick,mode,alive_camper,organisms,births,body_cells,body_live_cells,body_store,"
                "buds,bud_cells_built,sac_store,mouth_vent_dist,vent_open,intake_cum,spend_cum,"
                "net_cum,entropy_cum,to_field_cum,held,vented_window,bled_window,sac_leak_window,intake_window,spend_window,net_window,vent_out_window,objects_bitten,"
                "field_objects,field_bytes\n";
  }
  const std::uint64_t lateFrom = kTicksPerDay;  // late: tick > day 1
  Window whole, late, win;
  Emitted emitWin;
  PopulationEnergyAudit audit0 = cells.energyAudit();
  double prevIn = static_cast<double>(audit0.fromField);
  double prevOut = static_cast<double>(audit0.entropy + audit0.toField);
  std::int64_t deathTick = -1;
  std::string deathNote;
  std::unordered_map<std::uint32_t, std::pair<int, std::size_t>> lastSeen;  // id -> type, store
  std::unordered_set<std::uint32_t> births;
  std::vector<std::pair<std::uint32_t, std::uint64_t>> children;  // id, tick first seen
  std::int64_t firstBirth = -1;
  std::unordered_map<std::uint32_t, ObjectMeal> meals;  // poem-record index -> what it gave
  int maxBuds = 0;
  std::int64_t firstBudTick = -1;
  std::vector<std::pair<std::uint64_t, double>> distSamples;
  double distSum = 0.0, distLateSum = 0.0;
  std::uint64_t distN = 0, distLateN = 0;
  double distMax = 0.0;
  const std::vector<std::uint64_t> distMarks = {300, 1800, 4500};

  for (std::uint64_t step = 0; step < opt.ticks; ++step) {
    if (opt.pin) {
      if (Organism* body = cells.findByLineage(bodyId)) {
        pinBody(*body, anchor, world);  // TOOL CHEAT (see pinBody)
      }
    }
    world.tick();
    const float sun = dayCycle.sunIntensity(world.tickCount());
    energon.tick(world, kWorldCellSize, kTerrainHeightScale);
    cells.tick(world, energon, kWorldCellSize, kTerrainHeightScale, sun);
    const std::uint64_t t = world.tickCount();
    for (const Organism& o : cells.organisms()) {
      emitWin.vented += o.lastVentedUnits;
      emitWin.bled += o.lastBledUnits;
      emitWin.sacLeak += o.lastSacLeakUnits;
    }
    const bool isLate = t > lateFrom;

    // Ledger: the whole population's (the body and any child), in storage units.
    const PopulationEnergyAudit audit = cells.energyAudit();
    const double in = static_cast<double>(audit.fromField);
    const double out = static_cast<double>(audit.entropy + audit.toField);
    const double dIn = in - prevIn;
    const double dOut = out - prevOut;
    prevIn = in;
    prevOut = out;

    // The vent's output: its equal share of the flux while open, in units.
    const EnergonVentTelemetry& tel = energon.ventTelemetry();
    const bool open = energon.vents().size() > static_cast<std::size_t>(ventIndex) &&
                      energon.vents()[static_cast<std::size_t>(ventIndex)].open;
    const double ventOut = open && tel.openLast > 0 && config.supply > 0.0f
                               ? static_cast<double>(config.supply) / tel.openLast * kUnitsPerValue
                               : 0.0;

    // Bites on vent objects this tick.
    double ownValue = 0.0, ventValue = 0.0;
    for (const EnergonPoemBite& bite : energon.poemBites()) {
      const EnergonPoemRecord& rec = energon.poemRecords()[bite.record];
      std::uint64_t value = 0;
      for (int i = 0; i < bite.count; ++i) {
        value += bite.bytes[i];
      }
      ObjectMeal& meal = meals[bite.record];
      if (meal.bites == 0) {
        meal.firstTick = static_cast<std::uint32_t>(t);
      }
      meal.bytes += bite.count;
      meal.bites += 1;
      meal.value += value;
      ventValue += static_cast<double>(value);
      if (rec.vent == ventIndex) {
        ownValue += static_cast<double>(value);
      }
    }
    for (Window* w : {&whole, &win}) {
      w->intake += dIn;
      w->spend += dOut;
      w->ventOut += ventOut;
      w->ownBitten += ownValue;
      w->ventBitten += ventValue;
      ++w->ticks;
    }
    if (isLate) {
      late.intake += dIn;
      late.spend += dOut;
      late.ventOut += ventOut;
      late.ownBitten += ownValue;
      late.ventBitten += ventValue;
      ++late.ticks;
    }

    // The body (followed through splits by its root cell), its children, its buds.
    const Organism* body = cells.findByLineage(bodyId);
    const bool camper = body != nullptr && body->alive && body->isCamper();
    if (!camper && deathTick < 0) {
      deathTick = static_cast<std::int64_t>(t);
      // What it lost: each start cell that is no longer a live cell, with its store last tick.
      static const char* kType[] = {"stem", "mouth", "perceptor", "computer", "actuator"};
      for (const auto& [id, info] : lastSeen) {
        const SkeletonNode* n = body != nullptr ? body->findNode(id) : nullptr;
        if (n == nullptr || !n->alive) {
          deathNote += std::string(deathNote.empty() ? "" : "; ") + kType[info.first] + " cell " +
                       std::to_string(id) + " (store last tick " + std::to_string(info.second) +
                       ")";
        }
      }
      std::cout << "death at tick " << t << ": " << (body ? "" : "body gone; ") << deathNote
                << "\n";
    }
    if (body != nullptr) {
      lastSeen.clear();
      for (const SkeletonNode& n : body->nodes) {
        if (n.alive && n.neuron != NeuronType::None) {
          lastSeen[n.id] = {static_cast<int>(n.neuron), n.store.size()};
        }
      }
    }
    for (const Organism& o : cells.organisms()) {
      if (o.origin == OrganismOrigin::Birth && births.insert(o.id).second) {
        children.emplace_back(o.id, t);
        if (firstBirth < 0) {
          firstBirth = static_cast<std::int64_t>(t);
        }
      }
    }
    int buds = 0;
    std::size_t budCells = 0;
    std::uint64_t sacStore = 0;
    std::size_t bodyCells = 0, bodyLive = 0;
    std::uint64_t bodyStore = 0;
    double dist = std::numeric_limits<double>::quiet_NaN();
    if (body != nullptr) {
      buds = static_cast<int>(body->buds.size());
      for (const BudState& bud : body->buds) {
        for (std::uint32_t id : bud.builtNodeIds) {
          budCells += id != 0 ? 1 : 0;
        }
      }
      sacStore = stem::organismSacStore(*body);
      bodyCells = body->nodes.size();
      for (const SkeletonNode& node : body->nodes) {
        bodyLive += node.alive ? 1 : 0;
        bodyStore += node.store.size();
      }
      if (const SkeletonNode* mouth = firstMouth(*body, mouthId)) {
        dist = std::hypot(mouth->worldX - ventPlace.x, mouth->worldZ - ventPlace.z);
      }
    }
    if (buds > 0 && firstBudTick < 0) {
      firstBudTick = static_cast<std::int64_t>(t);
    }
    maxBuds = std::max(maxBuds, buds);
    if (std::isfinite(dist)) {
      distSum += dist;
      ++distN;
      distMax = std::max(distMax, dist);
      if (isLate) {
        distLateSum += dist;
        ++distLateN;
      }
    }
    if (std::find(distMarks.begin(), distMarks.end(), t) != distMarks.end() || t == opt.ticks) {
      distSamples.emplace_back(t, dist);
    }

    if (ticksCsv.is_open() && (t % opt.every == 0 || t == opt.ticks)) {
      std::uint64_t fieldBytes = 0;
      for (const EnergonBlob& b : energon.blobs()) {
        fieldBytes += b.bytes.size();
      }
      ticksCsv << t << ',' << mode << ',' << (camper ? 1 : 0) << ',' << cells.organisms().size()
               << ',' << births.size() << ',' << bodyCells << ',' << bodyLive << ',' << bodyStore
               << ',' << buds << ',' << budCells << ',' << sacStore << ',' << fmt(dist, 3) << ','
               << (open ? 1 : 0) << ',' << fmt(whole.intake, 0) << ',' << fmt(whole.spend, 0)
               << ',' << fmt(whole.intake - whole.spend, 0) << ',' << audit.entropy - audit0.entropy
               << ',' << audit.toField - audit0.toField << ',' << audit.held << ',' << fmt(double(emitWin.vented) / win.ticks) << ','
               << fmt(double(emitWin.bled) / win.ticks) << ','
               << fmt(double(emitWin.sacLeak) / win.ticks) << ','
               << fmt(win.intake / win.ticks) << ',' << fmt(win.spend / win.ticks) << ','
               << fmt((win.intake - win.spend) / win.ticks) << ','
               << fmt(win.ventOut / win.ticks) << ',' << meals.size() << ','
               << energon.blobs().size() << ',' << fieldBytes << '\n';
      win = Window{};
      emitWin = Emitted{};
    }
  }

  // 4. Meals and the vent's own ejections.
  const std::vector<EnergonPoemRecord>& records = energon.poemRecords();
  double ownEjected = 0.0, ownEjectedLate = 0.0;
  int ownEjectedCount = 0;
  for (const EnergonPoemRecord& rec : records) {
    if (rec.vent == ventIndex) {
      ownEjected += static_cast<double>(rec.value);
      ownEjectedCount += 1;
      if (rec.ejectTick > lateFrom) {
        ownEjectedLate += static_cast<double>(rec.value);
      }
    }
  }
  int bitten = static_cast<int>(meals.size()), bittenOwn = 0, eatenToEnd = 0;
  std::uint64_t bytesEaten = 0;
  for (const auto& [r, meal] : meals) {
    bittenOwn += records[r].vent == ventIndex ? 1 : 0;
    eatenToEnd += records[r].end == 'e' ? 1 : 0;
    bytesEaten += meal.bytes;
  }
  const double bytesPerMeal = bitten > 0 ? static_cast<double>(bytesEaten) / bitten : 0.0;
  const EnergonPoemCorpus* corpus =
      config.supply > 0.0f && !records.empty() ? &energonPoemCorpus() : nullptr;
  auto objectName = [&](const EnergonPoemRecord& rec) -> std::string {
    if (corpus != nullptr && rec.poem < corpus->names.size()) {
      return corpus->names[rec.poem];
    }
    return "object-" + std::to_string(rec.poem);
  };

  if (!opt.out.empty()) {
    std::ofstream meals_csv(opt.out + "_meals.csv");
    meals_csv << "record,object_id,corpus_name,vent,own_vent,eject_tick,bytes_at_ejection,"
                 "value_at_ejection,bitten,bytes_eaten,value_eaten,bites,first_bite_tick,end,"
                 "end_tick\n";
    // One row per object bitten, and per object its own vent ejected (bitten or not). end: a
    // alive at the end, e eaten to the end (last byte bitten), r rotted away, x evicted at the
    // field's byte cap.
    for (std::size_t r = 0; r < records.size(); ++r) {
      const EnergonPoemRecord& rec = records[r];
      const auto it = meals.find(static_cast<std::uint32_t>(r));
      const bool wasBitten = it != meals.end();
      if (!wasBitten && rec.vent != ventIndex) {
        continue;
      }
      const ObjectMeal meal = wasBitten ? it->second : ObjectMeal{};
      meals_csv << r << ',' << rec.id << ',' << csvQuote(objectName(rec)) << ',' << rec.vent
                << ',' << (rec.vent == ventIndex ? 1 : 0) << ',' << rec.ejectTick << ','
                << rec.length << ',' << rec.value << ',' << (wasBitten ? 1 : 0) << ','
                << meal.bytes << ',' << meal.value << ',' << meal.bites << ','
                << (wasBitten ? std::to_string(meal.firstTick) : std::string()) << ',' << rec.end
                << ',' << (rec.end == 'a' ? std::string() : std::to_string(rec.endTick)) << '\n';
    }
    std::ofstream vents_csv(opt.out + "_vents.csv");
    vents_csv << "vent,x,z,on_edge,open_ticks,depth_low_tide,always_open_non_edge,chosen\n";
    for (std::size_t v = 0; v < census.vents.size(); ++v) {
      const bool candidate = std::find(census.candidates.begin(), census.candidates.end(),
                                       static_cast<int>(v)) != census.candidates.end();
      vents_csv << v << ',' << fmt(census.vents[v].x, 3) << ',' << fmt(census.vents[v].z, 3)
                << ',' << (census.vents[v].onEdge ? 1 : 0) << ',' << census.openTicks[v] << ','
                << fmt(census.depthLow[v], 3) << ',' << (candidate ? 1 : 0) << ','
                << (static_cast<int>(v) == ventIndex ? 1 : 0) << '\n';
    }
  }

  // 5. Summary.
  auto perTick = [](double v, std::uint64_t n) {
    return n > 0 ? v / static_cast<double>(n) : std::numeric_limits<double>::quiet_NaN();
  };
  auto ratio = [](double a, double b) {
    return b > 0.0 ? a / b : std::numeric_limits<double>::quiet_NaN();
  };
  const double netWhole = perTick(whole.intake - whole.spend, whole.ticks);
  const double netLate = perTick(late.intake - late.spend, late.ticks);
  const double ownShare = ratio(whole.ownBitten, ownEjected);
  const double ownShareLate = ratio(late.ownBitten, ownEjectedLate);
  // Intake from vent objects, in units (the bites' value at the exchange rate; the rest of the
  // intake is from other objects, e.g. the body's own emissions).
  const double ventIntakeWhole = perTick(whole.ventBitten * kUnitsPerValue, whole.ticks);
  const double ownIntakeLate = perTick(late.ownBitten * kUnitsPerValue, late.ticks);
  const PopulationEnergyAudit auditEnd = cells.energyAudit();
  int childrenAliveEnd = 0;
  for (const auto& [childId, born] : children) {
    const Organism* child = cells.findByLineage(childId);
    childrenAliveEnd += child != nullptr && child->alive && child->isCamper() ? 1 : 0;
  }
  const double seconds =
      std::chrono::duration<double>(std::chrono::steady_clock::now() - wallStart).count();

  std::cout << "\n" << (opt.pin ? "PINNED (TOOL CHEAT)" : "PASSIVE") << " result, units a tick ("
            << "late = tick > " << lateFrom << "):\n";
  std::cout << "  net       whole " << fmt(netWhole) << "   late " << fmt(netLate) << "\n";
  std::cout << "  intake    whole " << fmt(perTick(whole.intake, whole.ticks)) << "   late "
            << fmt(perTick(late.intake, late.ticks)) << "   (from vent objects, whole "
            << fmt(ventIntakeWhole) << "; from its own vent's, late " << fmt(ownIntakeLate)
            << ")\n";
  std::cout << "  spend     whole " << fmt(perTick(whole.spend, whole.ticks)) << "   late "
            << fmt(perTick(late.spend, late.ticks)) << "\n";
  std::cout << "  vent out  whole " << fmt(perTick(whole.ventOut, whole.ticks)) << "   late "
            << fmt(perTick(late.ventOut, late.ticks)) << "\n";
  std::cout << "  own-vent share eaten  whole " << fmt(ownShare, 3) << "   late "
            << fmt(ownShareLate, 3) << "   (its vent ejected " << ownEjectedCount
            << " objects)\n";
  std::cout << "  objects bitten " << bitten << " (own vent " << bittenOwn << "), eaten to the end "
            << eatenToEnd << ", bytes per meal " << fmt(bytesPerMeal, 0) << "\n";
  std::cout << "  death (lost a cell type): "
            << (deathTick < 0 ? std::string("alive") : "tick " + std::to_string(deathTick))
            << "; births " << births.size()
            << (firstBirth >= 0 ? " (first at tick " + std::to_string(firstBirth) + ")" : "")
            << "; buds at most " << maxBuds
            << (firstBudTick >= 0 ? " (first at tick " + std::to_string(firstBudTick) + ")" : "")
            << "; organisms at the end " << cells.organisms().size() << "\n";
  for (const auto& [childId, born] : children) {
    const Organism* child = cells.findByLineage(childId);
    const bool childCamper = child != nullptr && child->alive && child->isCamper();
    std::cout << "  child " << childId << " (parent " << (child ? child->parentOrganismId : 0)
              << ") born tick " << born << ": " << (childCamper ? "alive" : "dead or not a camper")
              << " at the end";
    if (child != nullptr) {
      std::cout << ", " << child->nodes.size() << " cells, distance from the vent "
                << fmt(std::hypot(child->rootWorldX() - ventPlace.x,
                                  child->rootWorldZ() - ventPlace.z));
    }
    std::cout << "\n";
  }
  if (const Organism* body = cells.findByLineage(bodyId)) {
    for (const BudState& bud : body->buds) {
      std::size_t built = 0;
      for (std::uint32_t id : bud.builtNodeIds) {
        built += id != 0 ? 1 : 0;
      }
      std::cout << "  bud at the end: started tick " << bud.startTick << ", cells built " << built
                << "/" << bud.builtNodeIds.size() << ", build step " << bud.nextStep << "/"
                << bud.genome.fruiting.buildOrder.size() << "\n";
    }
  }
  std::cout << "  mouth-vent distance:";
  for (const auto& [tick, d] : distSamples) {
    std::cout << " t" << tick << " " << fmt(d);
  }
  std::cout << "; mean " << fmt(perTick(distSum, distN)) << ", late mean "
            << fmt(perTick(distLateSum, distLateN)) << ", max " << fmt(distMax) << "\n";
  std::cout << "  ledger drift " << auditEnd.drift() << "; " << fmt(seconds, 1) << " secs\n";

  if (!opt.out.empty()) {
    std::ofstream s(opt.out + "_summary.csv");
    s << "body,seed,vent_choice,vent,vent_depth_low_tide,mode,ticks,net_whole,net_late,"
         "intake_whole,intake_late,spend_whole,spend_late,vent_out_whole,vent_out_late,"
         "own_share_whole,own_share_late,vent_object_intake_whole,own_vent_intake_late,"
         "objects_bitten,objects_bitten_own,eaten_to_end,bytes_per_meal,death_tick,births,"
         "first_birth_tick,max_buds,death_cells,first_bud_tick,organisms_end,children_alive_end,dist_t300,dist_t1800,dist_t4500,"
         "dist_end,dist_mean_late,dist_max,ledger_drift,secs\n";
    auto distAt = [&](std::uint64_t tick) {
      for (const auto& [tt, d] : distSamples) {
        if (tt == tick) {
          return fmt(d, 3);
        }
      }
      return std::string("nan");
    };
    s << csvQuote(opt.body) << ',' << opt.seed << ',' << opt.vent << ',' << ventIndex << ','
      << fmt(census.depthLow[ventIndex], 3) << ',' << mode << ',' << opt.ticks << ','
      << fmt(netWhole, 3) << ',' << fmt(netLate, 3) << ','
      << fmt(perTick(whole.intake, whole.ticks), 3) << ','
      << fmt(perTick(late.intake, late.ticks), 3) << ','
      << fmt(perTick(whole.spend, whole.ticks), 3) << ','
      << fmt(perTick(late.spend, late.ticks), 3) << ','
      << fmt(perTick(whole.ventOut, whole.ticks), 3) << ','
      << fmt(perTick(late.ventOut, late.ticks), 3) << ',' << fmt(ownShare, 4) << ','
      << fmt(ownShareLate, 4) << ',' << fmt(ventIntakeWhole, 3) << ',' << fmt(ownIntakeLate, 3)
      << ',' << bitten << ',' << bittenOwn << ',' << eatenToEnd << ',' << fmt(bytesPerMeal, 1)
      << ',' << deathTick << ',' << births.size() << ',' << firstBirth << ',' << maxBuds << ',' << csvQuote(deathNote) << ','
      << firstBudTick << ',' << cells.organisms().size() << ',' << childrenAliveEnd << ','
      << distAt(300) << ','
      << distAt(1800) << ',' << distAt(4500) << ',' << distAt(opt.ticks) << ','
      << fmt(perTick(distLateSum, distLateN), 3) << ',' << fmt(distMax, 3) << ','
      << auditEnd.drift() << ',' << fmt(seconds, 1) << '\n';
    std::cout << "wrote " << opt.out << "_summary.csv, _ticks.csv, _meals.csv, _vents.csv\n";
  }
  return 0;
}
