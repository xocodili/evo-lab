// evo-lab-checkpoint-check: the camper checkpoint's acceptance test (BRIEF-checkpoint, 2026-12-16).
// A test tool: it reads the sim and changes no sim behaviour.
//
//   evo-lab-checkpoint-check --founders SET --seed N --at T1,T2,.. [--strands-and-buds]
//                            [--follow K] [--out DIR]
//
// The world of evo-lab-longrun (the same setup). Two runs of the same seed:
//   1. the reference: run to max(T) + K, the world state hash (app/WorldStateHash.hpp:
//      organisms and field) recorded every tick;
//   2. the swap run: at each checkpoint tick T, the campers' hash (organismStateHash of every
//      organism, in order); campersToJson; a fresh CellPopulation loaded from that text; the
//      campers' hash again (must be equal) and the text of the loaded population (must be
//      byte-identical to the saved one); then the loaded population REPLACES the running one and
//      the run carries on with the same world and field. From then on its world hash is compared
//      with the reference's every tick: equal at every tick means the restore carried every bit of
//      state that the next ticks read (the field is the same object here, so this isolates the
//      population; in a real resume the field starts fresh).
// --strands-and-buds: also checkpoint at the first tick (>= 1000, a multiple of 50) of the
// reference at which some organism carries a bud and some poop is attached.
// --out DIR: writes DIR/ckpt-<tick>.json for each checkpoint.

#include "app/WorldStateHash.hpp"
#include "harness/FounderSet.hpp"
#include "sim/BarrenWorld.hpp"
#include "sim/CamperCheckpoint.hpp"
#include "sim/CellPopulation.hpp"
#include "sim/DayCycle.hpp"
#include "sim/Energon.hpp"
#include "sim/SimConfig.hpp"
#include "sim/WorldConstants.hpp"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

using namespace evolab;
namespace fs = std::filesystem;

namespace {

struct World {
  SimConfig config;
  std::unique_ptr<BarrenWorld> world;
  std::unique_ptr<DayCycle> day;
  std::unique_ptr<EnergonField> field;
  std::unique_ptr<CellPopulation> cells;
  void tick() {
    world->tick();
    const float sun = day->sunIntensity(world->tickCount());
    field->tick(*world, kWorldCellSize, kTerrainHeightScale);
    cells->tick(*world, *field, kWorldCellSize, kTerrainHeightScale, sun);
  }
};

World makeWorld(std::uint64_t seed, const harness::FounderSet& set, int campers) {
  World w;
  w.config.seed = seed;
  w.config.camperCount = campers;
  w.world = std::make_unique<BarrenWorld>(w.config.seed, w.config.resolution,
                                          makeTideFromConfig(w.config), w.config.entropyRate);
  w.day = std::make_unique<DayCycle>(kTicksPerDay);
  EnergonConfig ec;
  ec.supply = w.config.supply;
  ec.maxBytes = energonByteCap(std::max(4000, w.config.camperCount * 100));
  w.field = std::make_unique<EnergonField>(w.config.seed, ec);
  w.cells = std::make_unique<CellPopulation>();
  harness::seedFounders(*w.cells, *w.world, kWorldCellSize, kTerrainHeightScale,
                        w.config.camperCount, set);
  return w;
}

std::uint64_t campersHash(const CellPopulation& p) {
  testsupport::StateHasher h;
  h.value(p.organisms().size());
  for (const Organism& o : p.organisms()) {
    h.value(testsupport::organismStateHash(o));
  }
  return h.digest();
}

struct Census {
  int organisms = 0, cells = 0, buds = 0, budBuilding = 0, sacs = 0, withdrawals = 0,
      emissions = 0, dying = 0, poops = 0;
  std::uint64_t storeBytes = 0, sacBytes = 0, tankBytes = 0, debtBytes = 0;
};

Census census(const World& w) {
  Census c;
  for (const Organism& o : w.cells->organisms()) {
    ++c.organisms;
    c.buds += static_cast<int>(o.buds.size());
    for (const BudState& b : o.buds) {
      c.budBuilding += b.builder.started && !b.builder.halted ? 1 : 0;
    }
    c.sacs += static_cast<int>(o.sacs.size());
    c.withdrawals += static_cast<int>(o.withdrawals.size());
    c.emissions += static_cast<int>(o.emissions.size());
    for (const BudSac& s : o.sacs) {
      c.sacBytes += s.store.size();
    }
    for (const SkeletonNode& n : o.nodes) {
      ++c.cells;
      c.dying += n.deathStage == CellDeathStage::Dying ? 1 : 0;
      c.storeBytes += n.store.size();
      c.tankBytes += n.tankBytes;
      c.debtBytes += n.debtBytes;
    }
  }
  for (const EnergonBlob& b : w.field->blobs()) {
    c.poops += b.attached() ? 1 : 0;
  }
  return c;
}

std::string hex(std::uint64_t v) {
  char buf[24];
  std::snprintf(buf, sizeof buf, "%016llx", static_cast<unsigned long long>(v));
  return buf;
}

}  // namespace

int main(int argc, char** argv) {
  std::string founders, out;
  std::uint64_t seed = 42;
  std::vector<std::uint64_t> at;
  bool strandsAndBuds = false;
  std::uint64_t follow = 1800;
  int campers = 60;
  for (int i = 1; i < argc; ++i) {
    const std::string a = argv[i];
    auto next = [&]() -> std::string {
      if (i + 1 >= argc) {
        std::cerr << a << " needs a value\n";
        std::exit(2);
      }
      return argv[++i];
    };
    if (a == "--founders") {
      founders = next();
    } else if (a == "--seed") {
      seed = std::stoull(next());
    } else if (a == "--at") {
      std::stringstream ss(next());
      std::string tok;
      while (std::getline(ss, tok, ',')) {
        at.push_back(std::stoull(tok));
      }
    } else if (a == "--strands-and-buds") {
      strandsAndBuds = true;
    } else if (a == "--follow") {
      follow = std::stoull(next());
    } else if (a == "--campers") {
      campers = std::stoi(next());
    } else if (a == "--out") {
      out = next();
    } else {
      std::cerr << "unknown option " << a << "\n";
      return 2;
    }
  }
  if (founders.empty() || (at.empty() && !strandsAndBuds)) {
    std::cerr << "evo-lab-checkpoint-check --founders SET --seed N --at T1,T2 "
                 "[--strands-and-buds] [--follow K] [--out DIR]\n";
    return 2;
  }
  harness::FounderSet set;
  std::string error;
  if (!harness::loadFounderSetFile(founders, set, &error)) {
    std::cerr << error << "\n";
    return 2;
  }
  if (!out.empty()) {
    fs::create_directories(out);
  }
  std::sort(at.begin(), at.end());
  const std::uint64_t lastAt = at.empty() ? 0 : at.back();
  const auto t0 = std::chrono::steady_clock::now();

  // 1. The reference.
  std::vector<std::uint64_t> ref;  // ref[t] = world hash after tick t
  std::uint64_t sbTick = 0;
  {
    World w = makeWorld(seed, set, campers);
    ref.push_back(testsupport::worldStateHash(*w.cells, *w.field));
    std::uint64_t end = lastAt + follow;
    for (std::uint64_t t = 1; t <= end; ++t) {
      w.tick();
      ref.push_back(testsupport::worldStateHash(*w.cells, *w.field));
      if (strandsAndBuds && sbTick == 0 && t >= 1000 && t % 50 == 0) {
        const Census c = census(w);
        if (c.buds > 0 && c.poops > 0) {
          sbTick = t;
          end = std::max(end, t + follow);
          std::cout << "reference: buds and attached poops at tick " << t << " (buds " << c.buds
                    << ", poops " << c.poops << ")" << std::endl;
        }
      }
      if (t % 9000 == 0) {
        std::cout << "reference: tick " << t << " ("
                  << std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count()
                  << " s)" << std::endl;
      }
    }
  }
  if (strandsAndBuds) {
    if (sbTick == 0) {
      std::cout << "reference: no tick with buds and attached poops found" << std::endl;
    } else {
      at.push_back(sbTick);
      std::sort(at.begin(), at.end());
      at.erase(std::unique(at.begin(), at.end()), at.end());
    }
  }
  const std::uint64_t end = ref.size() - 1;

  // 2. The swap run.
  int failures = 0;
  std::uint64_t firstDiverge = 0;
  std::uint64_t compared = 0;
  bool swapped = false;
  World w = makeWorld(seed, set, campers);
  std::size_t next = 0;
  std::cout << "tick,campers_hash_before,campers_hash_after,hash_equal,text_identical,audit_equal,"
               "drift,bytes,organisms,cells,buds,buds_building,sacs,withdrawals,emissions,dying,"
               "poops_dropped,poop_value_dropped,store_bytes,sac_bytes,tank_bytes,debt_bytes,"
               "genomes,plans,save_ms,load_ms\n";
  for (std::uint64_t t = 1; t <= end; ++t) {
    w.tick();
    if (next < at.size() && at[next] == t) {
      ++next;
      const Census c = census(w);
      const std::uint64_t before = campersHash(*w.cells);
      const PopulationEnergyAudit auditBefore = w.cells->energyAudit();
      const auto s0 = std::chrono::steady_clock::now();
      CheckpointCleanup cleanup;
      const std::string text = campersToJson(*w.cells, *w.world, w.field.get(), {}, &cleanup);
      const auto s1 = std::chrono::steady_clock::now();
      auto loaded = std::make_unique<CellPopulation>();
      CheckpointInfo info;
      if (!campersFromJson(text, *loaded, &info, &error)) {
        std::cout << "LOAD FAILED at tick " << t << ": " << error << std::endl;
        return 1;
      }
      const auto s2 = std::chrono::steady_clock::now();
      const std::uint64_t after = campersHash(*loaded);
      const std::string text2 = campersToJson(*loaded, *w.world, w.field.get(), {});
      const PopulationEnergyAudit auditAfter = loaded->energyAudit();
      const bool hashEq = before == after;
      const bool textEq = text == text2;
      const bool auditEq = auditBefore.held == auditAfter.held &&
                           auditBefore.entropy == auditAfter.entropy &&
                           auditBefore.toField == auditAfter.toField &&
                           auditBefore.endowment == auditAfter.endowment &&
                           auditBefore.fromField == auditAfter.fromField;
      failures += (hashEq && textEq && auditEq && info.tick == t) ? 0 : 1;
      std::cout << t << ',' << hex(before) << ',' << hex(after) << ',' << hashEq << ',' << textEq
                << ',' << auditEq << ',' << auditAfter.drift() << ',' << text.size() << ','
                << c.organisms << ',' << c.cells << ',' << c.buds << ',' << c.budBuilding << ','
                << c.sacs << ',' << c.withdrawals << ',' << c.emissions << ',' << c.dying << ','
                << cleanup.poopsDropped << ',' << cleanup.poopValueDropped << ',' << c.storeBytes
                << ',' << c.sacBytes << ',' << c.tankBytes << ',' << c.debtBytes << ','
                << info.genomes << ',' << info.plans << ','
                << std::chrono::duration<double, std::milli>(s1 - s0).count() << ','
                << std::chrono::duration<double, std::milli>(s2 - s1).count() << std::endl;
      if (!out.empty()) {
        std::ofstream f(fs::path(out) / ("ckpt-" + std::to_string(t) + ".json"), std::ios::binary);
        f << text;
      }
      w.cells = std::move(loaded);  // the restored campers carry on in the same world and field
      swapped = true;
    }
    if (swapped) {
      ++compared;
      const std::uint64_t h = testsupport::worldStateHash(*w.cells, *w.field);
      if (h != ref[t] && firstDiverge == 0) {
        firstDiverge = t;
        std::cout << "DIVERGED from the reference at tick " << t << std::endl;
        ++failures;
      }
    }
  }
  std::cout << "swap run: " << compared << " ticks compared with the reference after the first "
            << "restore; " << (firstDiverge == 0 ? std::string("identical at every tick")
                                                  : "first divergence at tick " +
                                                        std::to_string(firstDiverge))
            << "\nfailures " << failures << ", "
            << std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count()
            << " s" << std::endl;
  return failures == 0 ? 0 : 1;
}
