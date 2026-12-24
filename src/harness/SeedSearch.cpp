#include "harness/SeedSearch.hpp"

#include "harness/CleanRoom.hpp"
#include "harness/LifeObjectives.hpp"
#include "sim/CellPopulation.hpp"
#include "sim/GenomeIO.hpp"
#include "sim/Organism.hpp"
#include "sim/OrganismParthenogenesis.hpp"
#include "sim/StemPhysics.hpp"

#include "build_stamp.hpp"  // generated (cmake/BuildStamp.cmake)

#include "engine/core/random/Random.hpp"

#include <algorithm>
#include <atomic>
#include <cassert>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <mutex>
#include <ostream>
#include <sstream>
#include <stdexcept>
#include <thread>

namespace evolab::harness {

namespace fs = std::filesystem;

std::vector<std::uint64_t> drawFreshRoomSeeds(int count) {
  // D226: the full 32-bit range (the high half of a fresh 64-bit seed); rooms within one draw are
  // distinct (they name the CSV columns), a repeat is drawn again.
  std::vector<std::uint64_t> rooms;
  while (rooms.size() < static_cast<std::size_t>(std::max(0, count))) {
    const std::uint64_t room = engine::core::random::freshSeed() >> 32;
    if (std::find(rooms.begin(), rooms.end(), room) == rooms.end()) {
      rooms.push_back(room);
    }
  }
  return rooms;
}

// --- Stage 4: survival (2026-12-15, D250) -------------------------------------------------------

namespace {

// A body's live cells: its own, and its buds' (placentas and bud cells, nodeInBud). Live cells,
// never the alive flag.
struct LiveCells {
  int own = 0;
  int bud = 0;
};
LiveCells liveCellsOf(const Organism* body) {
  LiveCells c;
  if (body == nullptr) {
    return c;
  }
  const std::vector<std::uint32_t> bud = budNodeIds(*body);
  for (const SkeletonNode& n : body->nodes) {
    if (!n.alive) {
      continue;
    }
    if (std::find(bud.begin(), bud.end(), n.id) != bud.end()) {
      ++c.bud;
    } else {
      ++c.own;
    }
  }
  return c;
}

}  // namespace

SurvivalOutcome runSurvival(const Genome& genome, const Stage1Params& params,
                            std::uint64_t roomSeed, float entropyRate, Stage1Room* lawsOut,
                            ReproOutcome* repro, const std::string& traceCsv, int traceEvery) {
  CleanRoom room(roomSeed, params.terrainFor(roomSeed), entropyRate);
  room.blockBudding = false;  // as stage 3 (D182)
  SurvivalOutcome out;
  const std::uint32_t parentId = room.seedGenome(genome, roomSeed);
  if (parentId == 0) {
    return out;  // the site was dry: scores 0
  }
  // The intermittent feed on the parent (the bag at its mouth while the schedule is on); the
  // child is not fed (D151).
  room.feedbag.setSchedule(params.life2Schedule);
  room.feedbag.attach(parentId);
  const std::uint64_t R = params.reproTicks;
  const std::uint64_t H = params.childHorizonTicks;
  ReproRecorder recorder(parentId, H);
  std::ofstream trace;
  if (!traceCsv.empty()) {
    trace.open(traceCsv, std::ios::trunc);
    trace << "tick,food_on,parent_own_live,parent_bud_live,parent_buds,gestating,children,"
             "child_own_live,child_bud_live,hub_fill_thr\n";
  }
  // D250, the pair criterion: one pair per child of the parent born within R (its bud's start S,
  // its birth B); the parent scored on S .. B + H, the child on B + 1 .. B + H.
  struct Pair {
    std::uint64_t budStart = 0;
    std::uint64_t birth = 0;
    std::uint32_t child = 0;  // its lineage id
    std::uint64_t aliveTicks = 0;
    std::uint64_t deathTick = 0;
    bool dead = false;  // no live cell of its own (or its bud's) seen within its horizon
  };
  std::vector<Pair> pairs;
  // Every run tick k (1-based) the parent was alive (k = 0 unused).
  std::vector<char> parentAlive(1, 0);
  std::uint32_t firstPlacenta = 0;
  bool firstOver = false;
  std::uint32_t carriedPlacenta = 0;  // the bud the parent carries now (one at a time)
  std::uint64_t carriedStart = 0;
  std::uint32_t lastParentOrgId = 0;
  std::uint32_t biteId = 0;
  std::uint64_t biteLedger = 0;
  std::uint64_t end = R;
  for (std::uint64_t k = 1; k <= end; ++k) {
    room.step();
    const std::uint64_t tick = room.world.tickCount();
    recorder.sample(room.population, tick, room.world.entropyRate());
    const Organism* parent = room.population.findByLineage(parentId);
    const LiveCells pc = liveCellsOf(parent);
    const bool alive = pc.own > 0;
    parentAlive.push_back(alive ? 1 : 0);
    if (!alive && out.parentDeathTick == 0) {
      out.parentDeathTick = k;
    }
    // Its bites (ledgerFromField, D55), a tick a split renamed it not counted (as stage 3).
    if (parent != nullptr && biteId != 0 && parent->id == biteId &&
        parent->ledgerFromField >= biteLedger) {
      out.parentIntake += static_cast<double>(parent->ledgerFromField - biteLedger);
    }
    biteId = parent != nullptr ? parent->id : 0;
    biteLedger = parent != nullptr ? parent->ledgerFromField : 0;
    // The parent's children born this tick (a bud released as a birth: origin Birth, made this
    // tick, from the parent's id now or the tick before); within R only.
    if (k <= R && room.population.lastReproductionReport().births > 0) {
      for (const Organism& o : room.population.organisms()) {
        if (o.origin != OrganismOrigin::Birth || o.createdAtTick != tick) {
          continue;
        }
        const bool ours = (parent != nullptr && o.parentOrganismId == parent->id) ||
                          (lastParentOrgId != 0 && o.parentOrganismId == lastParentOrgId);
        bool known = false;
        for (const Pair& q : pairs) {
          known = known || q.child == o.id;
        }
        if (!ours || known) {
          continue;
        }
        Pair q;
        q.child = o.id;
        q.birth = k;
        q.budStart = carriedStart != 0 ? carriedStart : k;  // the bud it left (one at a time)
        pairs.push_back(q);
        ++out.ownBirths;
      }
    }
    lastParentOrgId = parent != nullptr ? parent->id : lastParentOrgId;
    // The bud carried now (its start) and the first gestation (a report).
    std::uint32_t placentaNow = 0;
    if (parent != nullptr && !parent->buds.empty()) {
      placentaNow = parent->buds.front().placentaNodeId;
      if (placentaNow != carriedPlacenta) {
        carriedPlacenta = placentaNow;
        carriedStart = k;
      }
      if (!out.budded) {
        out.budded = true;
        out.budStartTick = k;
        firstPlacenta = placentaNow;
        const BudState& b = parent->buds.front();
        out.hubNode = static_cast<long>(b.hubNodeId);
        if (const SkeletonNode* hub = parent->findNode(b.hubNodeId)) {
          out.hubFillThreshold = static_cast<long>(hub->senseThresholds[0]);
          out.hubCapacity = static_cast<long>(stem::cellCapacity(*parent, *hub));
          // The hub's line to its bud: the placenta's join (the cord until 2026-12-19).
          const NeuralAxon* cord = parent->findNeuralAxonById(b.joinAxonId);
          out.hubCordSocket = cord != nullptr ? static_cast<long>(cord->srcSocket) : -1;
          const auto& tps = hub->energyRegister.templates;
          for (std::size_t t = 0; t < 2 && t < tps.size(); ++t) {
            out.hubTemplate[t][0] = static_cast<long>(tps[t].care[0][0]);
            out.hubTemplate[t][1] = static_cast<long>(tps[t].expected[0][0]);
            out.hubTemplate[t][2] =
                cord != nullptr && cord->srcSocket < tps[t].drive.size()
                    ? static_cast<long>(tps[t].drive[cord->srcSocket])
                    : -1;
            out.hubTemplate[t][3] = !tps[t].drive.empty() ? static_cast<long>(tps[t].drive[0]) : -1;
          }
        }
      }
    } else {
      carriedPlacenta = 0;
      carriedStart = 0;
    }
    if (out.budded && !firstOver) {
      bool carried = false;
      if (parent != nullptr) {
        for (const BudState& b : parent->buds) {
          carried = carried || b.placentaNodeId == firstPlacenta;
        }
      }
      if (!alive) {
        out.gestationEnd = "parent_died";
      } else if (!carried) {
        out.gestationEnd = !pairs.empty() && pairs.back().birth == k ? "birth" : "released";
      }
      if (out.gestationEnd != "none") {
        firstOver = true;
        out.gestationEndTick = k;
      }
    }
    // Each child within its horizon: alive while it has a live cell of its own.
    bool childLive = false;
    LiveCells cc;
    for (Pair& q : pairs) {
      if (k <= q.birth || k > q.birth + H) {
        continue;
      }
      const LiveCells c = liveCellsOf(room.population.findByLineage(q.child));
      if (&q == &pairs.front()) {
        cc = c;
      }
      if (c.own > 0) {
        ++q.aliveTicks;
        childLive = true;
      } else if (q.deathTick == 0) {
        q.deathTick = k;
      }
      childLive = childLive || c.bud > 0;
    }
    if (trace.is_open() && traceEvery > 0 && k % static_cast<std::uint64_t>(traceEvery) == 0) {
      long thr = -1;
      if (parent != nullptr && !parent->buds.empty()) {
        if (const SkeletonNode* hub = parent->findNode(parent->buds.front().hubNodeId)) {
          thr = static_cast<long>(hub->senseThresholds[0]);
        }
      }
      trace << k << ',' << (params.life2Schedule.foodOn(tick) ? 1 : 0) << ',' << pc.own << ','
            << pc.bud << ',' << (parent != nullptr ? parent->buds.size() : 0) << ','
            << (placentaNow != 0 ? 1 : 0) << ',' << pairs.size() << ',' << cc.own << ','
            << cc.bud << ',' << thr << '\n';
    }
    // How long the run must last: R (the time to give birth in), and every child's horizon (a
    // birth near R still gets its full H).
    std::uint64_t need = R;
    for (const Pair& q : pairs) {
      need = std::max(need, q.birth + H);
    }
    end = need;
    // Nothing can change once the parent has no live cell of its own and no bud (no more births),
    // and no child within its horizon has a live cell: stop (the rest of every window is dead).
    const bool parentSettled = !alive && pc.bud == 0 && (parent == nullptr || parent->buds.empty());
    if (parentSettled && !childLive) {
      end = k;
    }
  }
  const std::uint64_t ran = parentAlive.size() - 1;
  out.ticksRun = ran;
  if (out.budded && !firstOver) {
    out.gestationEnd = "open";
  }
  // The best pair: the highest parent + child sum, the earliest on a tie. No child: both 0.
  double bestSum = -1.0;
  for (std::size_t i = 0; i < pairs.size(); ++i) {
    const Pair& q = pairs[i];
    const std::uint64_t first = q.budStart;
    const std::uint64_t last = q.birth + H;
    std::uint64_t aliveTicks = 0;
    for (std::uint64_t k = first; k <= last && k <= ran; ++k) {
      aliveTicks += parentAlive[k] != 0 ? 1 : 0;
    }
    const double ps = static_cast<double>(aliveTicks) / static_cast<double>(last - first + 1);
    const double cs = H > 0 ? static_cast<double>(q.aliveTicks) / static_cast<double>(H) : 0.0;
    if (ps + cs > bestSum) {
      bestSum = ps + cs;
      out.pair = static_cast<int>(i) + 1;
      out.pairBudStart = first;
      out.windowFirst = first;
      out.windowLast = last;
      out.parentAliveTicks = aliveTicks;
      out.parentSurvival = ps;
      out.birthTick = q.birth;
      out.childAliveTicks = q.aliveTicks;
      out.childDeathTick = q.deathTick;
      out.childSurvival = cs;
    }
  }
  const ReproOutcome r = reproOutcome(recorder.ticks());
  out.births = r.end.births;
  out.budsStarted = r.end.budsStarted;
  out.resorbed = r.end.resorbed;
  out.birthsUnviable = r.end.birthsUnviable;
  out.birthScore = r.progress.score;
  if (repro != nullptr) {
    *repro = r;
  }
  if (lawsOut != nullptr) {
    lawsOut->auditBadTicks += room.auditBadTicks;
    lawsOut->ledgerBadCellTicks += room.ledgerBadCellTicks;
    lawsOut->ticks += room.auditTicks;
  }
  return out;
}

void finishSurvival(Stage1Evaluation& e) {
  // Paul 2026-12-15 (pair search): both objectives the MEAN over rooms x rates; the worst rooms
  // are reported (the lowest term of each).
  e.parentSurvival = 0.0;
  e.childSurvival = 0.0;
  e.parentSurvivalWorstRoom = 0;
  e.childSurvivalWorstRoom = 0;
  double parentSum = 0.0;
  double childSum = 0.0;
  double parentWorst = 0.0;
  double childWorst = 0.0;
  for (std::size_t k = 0; k < e.rooms.size(); ++k) {
    const SurvivalOutcome& s = e.rooms[k].survival;
    parentSum += s.parentSurvival;
    if (k == 0 || s.parentSurvival < parentWorst) {
      parentWorst = s.parentSurvival;
      e.parentSurvivalWorstRoom = k;
    }
    childSum += s.childSurvival;
    if (k == 0 || s.childSurvival < childWorst) {
      childWorst = s.childSurvival;
      e.childSurvivalWorstRoom = k;
    }
  }
  if (!e.rooms.empty()) {
    e.parentSurvival = parentSum / static_cast<double>(e.rooms.size());
    e.childSurvival = childSum / static_cast<double>(e.rooms.size());
  }
}

std::vector<Stage1Evaluation> evaluateBatch(const std::vector<Genome>& genomes,
                                            const Stage1Params& params, int threads) {
  // One job per (genome, room, rate), so the rooms and rates of one genome run in parallel too;
  // each job is its own clean room, so the results do not depend on the threads or the order.
  if (params.roomSeeds.empty()) {
    throw std::invalid_argument("evaluateBatch: no rooms (resolve them: Stage1Params::roomsFor)");
  }
  if (params.entropyRates.empty()) {
    throw std::invalid_argument("evaluateBatch: no entropy rates");
  }
  const std::size_t rates = params.entropyRates.size();
  const std::size_t rooms = params.roomSeeds.size() * rates;  // entries: rooms x rates
  std::vector<Stage1Evaluation> results(genomes.size());
  for (Stage1Evaluation& e : results) {
    e.rooms.resize(rooms);
  }
  std::vector<double> jobMs(genomes.size() * rooms, 0.0);
  std::atomic<std::size_t> next{0};
  std::mutex errorMutex;
  std::exception_ptr error;
  const std::size_t jobs = genomes.size() * rooms;
  const auto work = [&]() {
    while (true) {
      const std::size_t j = next.fetch_add(1);
      if (j >= jobs) {
        return;
      }
      const std::size_t i = j / rooms;
      const std::size_t k = j % rooms;
      try {
        const auto start = std::chrono::steady_clock::now();
        if (params.stage == 4) {
          // 2026-12-15: the survival run (runSurvival), its laws into the room.
          Stage1Room& room = results[i].rooms[k];
          room.roomSeed = params.roomSeeds[k / rates];
          room.entropyRate = params.entropyRates[k % rates];
          room.survival = runSurvival(genomes[i], params, room.roomSeed, room.entropyRate, &room,
                                      &room.repro);
        } else {
          results[i].rooms[k] = evaluateStage1Room(genomes[i], params, params.roomSeeds[k / rates],
                                                   params.entropyRates[k % rates]);
        }
        jobMs[j] = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() -
                                                             start)
                       .count();
      } catch (...) {
        const std::lock_guard<std::mutex> lock(errorMutex);
        if (!error) {
          error = std::current_exception();
        }
      }
    }
  };
  const std::size_t workers = std::max<std::size_t>(
      1, std::min<std::size_t>(static_cast<std::size_t>(std::max(1, threads)), jobs));
  if (workers <= 1) {
    work();
  } else {
    std::vector<std::thread> pool;
    for (std::size_t t = 0; t < workers; ++t) {
      pool.emplace_back(work);
    }
    for (std::thread& t : pool) {
      t.join();
    }
  }
  if (error) {
    std::rethrow_exception(error);
  }
  for (std::size_t i = 0; i < genomes.size(); ++i) {
    finishStage1(results[i]);
    if (params.stage == 4) {
      finishSurvival(results[i]);
    }
    results[i].milliseconds = 0.0;
    for (std::size_t k = 0; k < rooms; ++k) {
      results[i].milliseconds += jobMs[i * rooms + k];  // the evaluation's cost, summed
    }
  }
  return results;
}

bool varyIndividual(const Genome& parent, const SearchSpace& space, std::vector<float>& genes,
                    const std::string& seedArchitecture, Genome& out, std::string* error) {
  out = parent;
  // D202 step 5: every searched value is a number (no bit-flip operator is left); an axon layout
  // the values push past 32 bits is repaired against the parent's (repairSignalLayout).
  if (!applyGenesOnto(out, space, genes, error)) {
    return false;
  }
  genes = readGenes(out, space);
  // The guard: every individual of a search has the seed's architecture.
  std::string why;
  const bool same = sameArchitecture(seedArchitecture, out, &why);
  assert(same && "the search changed a genome's architecture");
  if (!same) {
    if (error != nullptr) {
      *error = "the search's variation changed a genome's architecture (refused): " + why;
    }
    return false;
  }
  return true;
}

std::vector<std::pair<std::string, std::string>> searchSettings(const Genome& seed,
                                                                const SearchSpace& space,
                                                                const SearchOptions& o) {
  const auto exactText = [](double v) {
    char buf[40];
    std::snprintf(buf, sizeof buf, "%.17g", v);
    return std::string(buf);
  };
  // FNV-1a over a text: the identity of the gene list and of the seed genome.
  const auto hashText = [](const std::string& text) {
    std::uint64_t h = 1469598103934665603ULL;
    for (const unsigned char c : text) {
      h = (h ^ c) * 1099511628211ULL;
    }
    char buf[24];
    std::snprintf(buf, sizeof buf, "%016llx", static_cast<unsigned long long>(h));
    return std::string(buf);
  };
  // A float exactly (round-trips: 9 significant digits).
  const auto exactFloatText = [](float v) {
    char buf[24];
    std::snprintf(buf, sizeof buf, "%.9g", static_cast<double>(v));
    return std::string(buf);
  };
  // The rates (D152), each exactly, in order.
  std::string rates;
  for (std::size_t k = 0; k < o.stage1.entropyRates.size(); ++k) {
    rates += (k == 0 ? "" : ",") + exactFloatText(o.stage1.entropyRates[k]);
  }
  // The rooms as the search runs them (D135: drawn from the search's seed unless given). D226: a
  // fresh-rooms search has no fixed rooms (each generation's are recorded beside the settings).
  const std::vector<std::uint64_t> rooms =
      o.freshRooms > 0 ? std::vector<std::uint64_t>{} : o.stage1.roomsFor(o.seed);
  std::string seeds;
  for (std::size_t k = 0; k < rooms.size(); ++k) {
    seeds += (k == 0 ? "" : ",") + std::to_string(rooms[k]);
  }
  std::string genes;
  for (const SearchGene& g : space.genes) {
    char buf[64];
    std::snprintf(buf, sizeof buf, " %.9g %.9g\n", static_cast<double>(g.lo),
                  static_cast<double>(g.hi));
    genes += g.path + buf;
  }
  std::vector<std::pair<std::string, std::string>> out = {
      // D158: the stage (a state written before stages were recorded is stage 1, readPopulation).
      {"stage", std::to_string(o.stage1.stage)},
      // D137's trend score (D152): a state scored by D130's endpoint rule is another search.
      {"score_rule", "D137"},
  };
  if (o.freshRooms <= 0) {
    out.push_back({"room_seeds", seeds});
  }
  // D226: rooms drawn fresh each generation, N a generation (0: fixed rooms; a state written before
  // D226 had none, readPopulation).
  out.push_back({"fresh_rooms", std::to_string(std::max(0, o.freshRooms))});
  const std::vector<std::pair<std::string, std::string>> rest = {
      {"terrain", o.stage1.terrainFromRoom ? std::string("room")
                                           : std::to_string(o.stage1.terrainSeed)},
      {"population", std::to_string(std::max(1, o.population))},
      {"seed", std::to_string(o.seed)},
      {"ticks1", std::to_string(o.stage1.life1Ticks)},
      {"ticks2", std::to_string(o.stage1.life2Ticks)},
      {"feed_on", std::to_string(o.stage1.life2Schedule.onTicks)},
      {"feed_off", std::to_string(o.stage1.life2Schedule.offTicks)},
      {"feed_offset", std::to_string(o.stage1.life2Schedule.offset)},
      // D182: stage 3 never blocks budding (Stage1Params::blockBudding is not read there).
      {"block_budding", o.stage1.stage >= 3 ? "0" : o.stage1.blockBudding ? "1" : "0"},
      {"supply", exactText(o.stage1.supply)},
      // The world's entropy rates (D138, D152): a resume at another set is another search.
      {"entropy_rates", rates},
      {"eta_c", exactText(o.nsga.etaCrossover)},
      {"eta_m", exactText(o.nsga.etaMutation)},
      {"p_cross", exactText(o.nsga.crossoverProbability)},
      {"p_mut", exactText(o.nsga.mutationProbability)},
      {"genes", std::to_string(space.genes.size()) + " " + hashText(genes)},
      {"seed_genome", hashText(genomeToJson(seed))},
      // D214: the seed pool, in order (its paths as given and each genome's hash); "none" without
      // one (a state written before D214 had none, readPopulation).
      {"seed_pool", [&] {
         if (o.seedPool.empty()) {
           return std::string("none");
         }
         std::string pool = std::to_string(o.seedPool.size());
         for (const SeedPoolGenome& p : o.seedPool) {
           pool += " " + p.path + " " + hashText(genomeToJson(p.genome));
         }
         return pool;
       }()},
  };
  out.insert(out.end(), rest.begin(), rest.end());
  if (o.stage1.stage == 2) {
    // D158: the behaviour test and its parameters (FoodPatch.hpp, Stage2.hpp).
    out.push_back({"behaviour", std::string(1, static_cast<char>(o.stage1.patch.test))});
    out.push_back({"patch_distance", exactFloatText(o.stage1.patch.distance)});
    out.push_back({"patch_radius", exactFloatText(o.stage1.patch.radius)});
    out.push_back({"ticks_behaviour", std::to_string(o.stage1.behaviourTicks)});
    // Paul 2026-12-02: the objectives (a stage-2 state written with the single behaviour score
    // is another search, refused on resume).
    out.push_back({"objectives", "eaten_share,approach,life2"});
  }
  if (o.stage1.stage == 3) {
    // D182: the reproduction run's length, the child's horizon (D151) and the objectives.
    out.push_back({"ticks_repro", std::to_string(o.stage1.reproTicks)});
    out.push_back({"child_horizon", std::to_string(o.stage1.childHorizonTicks)});
    // 2026-12-10: how the parent is fed (a state written before the option fed it by the bag,
    // readPopulation); patch-fed, the patch's distance and radius (it lies straight ahead, test A).
    out.push_back({"feed", reproFeedName(o.stage1.reproFeed)});
    if (o.stage1.reproFeed == ReproFeed::Patch) {
      out.push_back({"patch_distance", exactFloatText(o.stage1.patch.distance)});
      out.push_back({"patch_radius", exactFloatText(o.stage1.patch.radius)});
    }
    out.push_back({"objectives", "repro_progress,homeostasis"});
  }
  if (o.stage1.stage == 4) {
    // 2026-12-15: the survival run (runSurvival): the time a bud may start in (and the cap on a
    // gestation's length in the window), the horizon after it, the feed and the objectives.
    out.push_back({"ticks_repro", std::to_string(o.stage1.reproTicks)});
    out.push_back({"child_horizon", std::to_string(o.stage1.childHorizonTicks)});
    out.push_back({"feed", "bag_schedule"});
    out.push_back({"objectives", "pair:parent_survival(mean),child_survival(mean)"});
  }
  return out;
}

namespace {

const char* letterOf(NeuronType t) {
  switch (t) {
    case NeuronType::Mouth: return "M";
    case NeuronType::Perceptor: return "P";
    case NeuronType::Computer: return "C";
    case NeuronType::Actuator: return "A";
    case NeuronType::Placenta: return "Pl";
    case NeuronType::None: break;
  }
  return "-";
}

std::string num(double v) {
  char buf[40];
  std::snprintf(buf, sizeof buf, "%.9g", v);
  return buf;
}

// Exact (round-trips a double): objectives and crowding are read back on --resume.
std::string exact(double v) {
  char buf[40];
  std::snprintf(buf, sizeof buf, "%.17g", v);
  return buf;
}

std::string genName(int g) {
  char buf[16];
  std::snprintf(buf, sizeof buf, "gen-%04d", g);
  return buf;
}

// The objectives of a stage, by name and value (D158; Paul 2026-12-02: stage 2 gives NSGA-II the
// share of the patch eaten and the share of the gap closed as two objectives, never a blend, and
// life 2), each the worst over rooms x rates, with the entry of `rooms` that gave it.
// D182: stage 3's are the reproductive progress and the parent's homeostasis on the same run.
std::vector<std::string> objectiveNames(int stage) {
  return stage == 4   ? std::vector<std::string>{"parent_survival", "child_survival"}
         : stage == 3   ? std::vector<std::string>{"repro_progress", "homeostasis"}
         : stage == 2 ? std::vector<std::string>{"eaten_share", "approach", "life2"}
                      : std::vector<std::string>{"life1", "life2"};
}
std::vector<double> objectivesOf(const Stage1Evaluation& e, int stage) {
  return stage == 4   ? std::vector<double>{e.parentSurvival, e.childSurvival}
         : stage == 3   ? std::vector<double>{e.progress, e.homeostasis}
         : stage == 2 ? std::vector<double>{e.eatenShare, e.approach, e.life2}
                      : std::vector<double>{e.life1, e.life2};
}
std::vector<std::size_t> worstRoomsOf(const Stage1Evaluation& e, int stage) {
  if (stage == 4) {
    return {e.parentSurvivalWorstRoom, e.childSurvivalWorstRoom};
  }
  return stage == 3 ? std::vector<std::size_t>{e.progressWorstRoom, e.homeostasisWorstRoom}
         : stage == 2
             ? std::vector<std::size_t>{e.eatenWorstRoom, e.approachWorstRoom, e.life2WorstRoom}
             : std::vector<std::size_t>{e.life1WorstRoom, e.life2WorstRoom};
}
// The regulation blocks a stage's breakdown carries, by column label: stage 1 life 1 and life 2,
// stage 2 life 2, stage 3 the parent on the reproduction run.
std::vector<const char*> regulationLabels(int stage) {
  if (stage == 4) {
    return {};  // stage 4 records no regulation block
  }
  return stage == 3   ? std::vector<const char*>{"p"}
         : stage == 2 ? std::vector<const char*>{"l2"}
                      : std::vector<const char*>{"l1", "l2"};
}
const RegulationScore& regulationOf(const Stage1Room& room, const std::string& label) {
  return label == "p" ? room.parent : label == "l1" ? room.life1 : room.life2;
}
// Stage 3's per-room reproduction columns (Layout::breakdown writes them in this order).
const std::vector<const char*>& reproColumns() {
  static const std::vector<const char*> columns = {
      "stage", "fraction", "value", "stage_tick", "sac_tick", "placenta_tick", "launch_tick",
      "buds", "grows", "grows_fizzled", "instructions", "waits", "cells_max", "cells_planned",
      "births", "colonies", "births_unviable", "resorbed", "birth_tick", "child_age",
      "child_survived", "child_alive", "parent_alive",
      // 2026-12-10: the feeding accounts (ReproFeedAccount; patch columns 0 when bag-fed).
      "feed", "parent_intake_per_tick", "parent_patch_eaten_per_tick", "parent_at_patch_share",
      "patch_gap_min", "child_intake", "child_patch_eaten", "child_ate_patch",
      "child_at_patch_ticks"};
  return columns;
}
// Stage 4's per-room columns (Layout::breakdown writes them in this order).
const std::vector<const char*>& survivalColumns() {
  static const std::vector<const char*> columns = {
      "budded", "bud_start", "gestation_end_tick", "gestation_end", "window_first",
      "window_last", "parent_alive_ticks", "parent_death_tick", "birth_tick",
      "child_alive_ticks", "child_death_tick", "births", "buds", "resorbed", "births_unviable",
      "birth_score", "parent_intake", "ticks_run",
      // D250 (the pair criterion): which birth was scored, the parent's own births, the hub.
      "pair", "own_births", "hub_node", "hub_fill_thr", "hub_cap", "hub_cord_socket",
      "t0_care_fill", "t0_exp_fill", "t0_cord", "t0_s0", "t1_care_fill", "t1_exp_fill",
      "t1_cord", "t1_s0"};
  return columns;
}
// "name v, name v, ..." for the log and the front genomes' notes.
std::string objectivesText(const std::vector<double>& v, int stage) {
  const std::vector<std::string> names = objectiveNames(stage);
  std::string out;
  for (std::size_t k = 0; k < names.size() && k < v.size(); ++k) {
    char buf[40];
    std::snprintf(buf, sizeof buf, "%.9g", v[k]);
    out += (k == 0 ? "" : ", ") + names[k] + " " + buf;
  }
  return out;
}

// The columns of a search CSV: the leading fields, the genes, then the breakdown (opaque on
// resume): the worst rooms and their rates, then per room and rate (s<seed>_e<rate>_...) both
// scores and the per-cell breakdown of both rungs and the laws, then the laws over every room and
// the wall time (last).
struct Layout {
  std::vector<std::string> genePaths;
  std::vector<std::pair<std::uint32_t, NeuronType>> cells;  // the seed's loci
  std::vector<std::uint64_t> rooms;
  std::vector<float> rates;
  int stage = 1;  // D158: stage 2's objectives (objectiveNames) where stage 1 has life 1, life 2

  // A cell with a comma or a quote is quoted (RFC 4180): a SET's gene path has a comma
  // (program[i].SET.drive[t0,@+1], D190).
  static std::string csvCell(const std::string& text) {
    if (text.find_first_of(",\"") == std::string::npos) {
      return text;
    }
    std::string q = "\"";
    for (const char c : text) {
      q += c;
      if (c == '"') q += '"';
    }
    return q + "\"";
  }

  std::string header() const {
    std::string h = "gen,id,parent_a,parent_b,born,rank,crowding,flagged";
    for (const std::string& name : objectiveNames(stage)) {
      h += "," + name;
    }
    for (const std::string& p : genePaths) {
      h += "," + csvCell(p);
    }
    for (const std::string& name : objectiveNames(stage)) {
      h += "," + name + "_worst_room," + name + "_worst_rate";
    }
    for (const std::uint64_t seed : rooms) {
      for (const float rate : rates) {
        const std::string S = "s" + std::to_string(seed) + "_e" + entropyRateLabel(rate) + "_";
        for (const std::string& name : objectiveNames(stage)) {
          h += "," + S + name;
        }
        if (stage == 2) {
          const std::string B = S + "b_";
          for (const char* f : {"gap_start", "gap_min", "gap_end",
                                "eaten", "laid", "intake", "zone_drop", "first_eat_tick",
                                "bearing", "centre_x", "centre_z", "alive"}) {
            h += "," + B + f;
          }
        }
        if (stage == 3) {
          for (const char* f : reproColumns()) {
            h += "," + S + "r_" + f;
          }
        }
        if (stage == 4) {
          for (const char* f : survivalColumns()) {
            h += "," + S + "v_" + f;
          }
        }
        for (const char* life : regulationLabels(stage)) {
          const std::string L = S + life;
          h += "," + L + "_regulated," + L + "_worst," + L + "_window_first," + L + "_window_last";
          for (const auto& [id, type] : cells) {
            const std::string c = L + "_" + std::to_string(id) + letterOf(type);
            h += "," + c + "_score," + c + "_regulated," + c + "_alive," + c + "_debt_ticks," + c +
                 "_starved_ticks," + c + "_net_income," + c + "_inflow," + c + "_outflow," + c +
                 "_rent," + c + "_rent_share," + c + "_min_store," + c + "_mean_store," + c +
                 "_fit_start," + c + "_fit_end," + c + "_slope," + c + "_ticks_to_death," + c +
                 "_trend";
          }
        }
        h += "," + S + "audit_bad_ticks," + S + "ledger_bad_cell_ticks," + S + "sac_byte_ticks";
      }
    }
    h += ",audit_bad_ticks,ledger_bad_cell_ticks,sac_byte_ticks,eval_ms";
    return h;
  }

  std::string breakdown(const Stage1Evaluation& e) const {
    std::string out;
    const auto seedOf = [&](std::size_t k) {
      return k < e.rooms.size() ? std::to_string(e.rooms[k].roomSeed) + "," +
                                      entropyRateLabel(e.rooms[k].entropyRate)
                                : std::string(",");
    };
    for (const std::size_t k : worstRoomsOf(e, stage)) {
      out += "," + seedOf(k);
    }
    for (const Stage1Room& room : e.rooms) {
      if (stage == 4) {
        const SurvivalOutcome& v = room.survival;
        out += "," + num(v.parentSurvival) + "," + num(v.childSurvival) + "," +
               (v.budded ? "1" : "0") + "," + std::to_string(v.budStartTick) + "," +
               std::to_string(v.gestationEndTick) + "," + v.gestationEnd + "," +
               std::to_string(v.windowFirst) + "," + std::to_string(v.windowLast) + "," +
               std::to_string(v.parentAliveTicks) + "," + std::to_string(v.parentDeathTick) +
               "," + std::to_string(v.birthTick) + "," + std::to_string(v.childAliveTicks) + "," +
               std::to_string(v.childDeathTick) + "," + std::to_string(v.births) + "," +
               std::to_string(v.budsStarted) + "," + std::to_string(v.resorbed) + "," +
               std::to_string(v.birthsUnviable) + "," + num(v.birthScore) + "," +
               num(v.parentIntake) + "," + std::to_string(v.ticksRun) + "," +
               std::to_string(v.pair) + "," + std::to_string(v.ownBirths) + "," +
               std::to_string(v.hubNode) + "," + std::to_string(v.hubFillThreshold) + "," +
               std::to_string(v.hubCapacity) + "," + std::to_string(v.hubCordSocket);
        for (const auto& t : v.hubTemplate) {
          for (const long x : t) {
            out += "," + std::to_string(x);
          }
        }
      } else if (stage == 3) {
        out += "," + num(room.repro.progress.score) + "," + num(room.parent.score);
        const ReproOutcome& r = room.repro;
        const ReproTick& t = r.end;
        out += "," + std::to_string(static_cast<int>(r.progress.stage)) + "," +
               num(r.progress.fraction) + "," + num(r.progress.value) + "," +
               std::to_string(r.progress.tick) + "," + std::to_string(r.firstSacTick) + "," +
               std::to_string(r.firstPlacentaTick) + "," + std::to_string(r.firstLaunchTick) +
               "," + std::to_string(t.budsStarted) + "," + std::to_string(t.buildSteps) + "," +
               std::to_string(t.stepsBlocked) + "," + std::to_string(t.instructions) + "," +
               std::to_string(t.instructionWaits) + "," + std::to_string(r.maxCellsBuilt) + "," +
               std::to_string(r.cellsPlanned) + "," + std::to_string(t.births) + "," +
               std::to_string(t.colonies) + "," + std::to_string(t.birthsUnviable) + "," +
               std::to_string(t.resorbed) + "," + std::to_string(r.birthTick) + "," +
               std::to_string(r.childAge) + "," + (r.childSurvived ? "1" : "0") + "," +
               (r.childAliveAtEnd ? "1" : "0") + "," + (r.parentAliveAtEnd ? "1" : "0");
        const ReproFeedAccount& f = room.feed;
        out += "," + std::string(reproFeedName(f.feed)) + "," + num(f.intakePerTick()) + "," +
               num(f.patchEatenPerTick()) + "," + num(f.atPatchShare()) + "," +
               num(f.patchGapMin) + "," + num(f.childIntake) + "," + num(f.childPatchEaten) +
               "," + (f.childAtePatch() ? "1" : "0") + "," + std::to_string(f.childAtPatchTicks);
      } else if (stage == 2) {
        out += "," + num(room.behaviour.eatenShare) + "," + num(room.behaviour.approach) + "," +
               num(room.life2.score);
      } else {
        out += "," + num(room.life1.score) + "," + num(room.life2.score);
      }
      if (stage == 2) {
        const BehaviourScore& b = room.behaviour;
        out += "," + num(b.gapStart) + "," +
               num(b.gapMin) + "," + num(b.gapEnd) + "," + num(b.eaten) + "," + num(b.laid) +
               "," + num(b.intake) + "," + num(b.zoneDrop) + "," +
               std::to_string(b.firstEatTick) + "," + num(b.bearing) + "," + num(b.centreX) +
               "," + num(b.centreZ) + "," + (b.bodyAliveAtEnd ? "1" : "0");
      }
      for (const char* label : regulationLabels(stage)) {
        const RegulationScore* s = &regulationOf(room, label);
        out += "," + std::string(s->regulated ? "1" : "0") + "," + num(s->worst) + "," +
               std::to_string(s->windowFirst) + "," + std::to_string(s->windowLast);
        for (const auto& [id, type] : cells) {
          const CellRegulation* c = nullptr;
          for (const CellRegulation& x : s->cells) {
            if (x.cellId == id) {
              c = &x;
            }
          }
          if (c == nullptr) {
            out += ",,,,,,,,,,,,,,,,,";
            continue;
          }
          out += "," + num(c->score) + "," + (c->regulated ? "1" : "0") + "," +
                 num(c->aliveFraction) + "," + std::to_string(c->ticksInDebt) + "," +
                 std::to_string(c->ticksStarvedWhileSurplus) + "," +
                 std::to_string(c->netIncome) + "," + std::to_string(c->inflow) + "," +
                 std::to_string(c->outflow) + "," + std::to_string(c->rent) + "," +
                 num(c->rentShare) + "," + std::to_string(c->minStore) + "," +
                 num(c->meanStore) + "," + num(c->fitStart) + "," + num(c->fitEnd) + "," +
                 num(c->slope) + "," +
                 (std::isinf(c->ticksToDeath) ? std::string("inf") : num(c->ticksToDeath)) +
                 "," + num(c->trendTerm);
        }
      }
      out += "," + std::to_string(room.auditBadTicks) + "," +
             std::to_string(room.ledgerBadCellTicks) + "," + std::to_string(room.sacByteTicks);
    }
    out += "," + std::to_string(e.auditBadTicks) + "," + std::to_string(e.ledgerBadCellTicks) +
           "," + std::to_string(e.sacByteTicks) + "," + num(e.milliseconds);
    return out;
  }
};

struct Row {
  nsga2::Individual x;
  // D165: the individual's own genome: the seed's architecture (with its first parent's values
  // where the search does not move them), the searchable genes x.genes set onto it.
  Genome genome;
  bool ranked = false;
  std::string breakdown;  // the CSV tail from the gene columns on (starts with ',')
};

std::string rowText(int gen, const Row& r) {
  std::string s = std::to_string(gen) + "," + std::to_string(r.x.id) + "," +
                  std::to_string(r.x.parentA) + "," + std::to_string(r.x.parentB) + "," +
                  std::to_string(r.x.born) + ",";
  s += r.ranked ? std::to_string(r.x.rank) + "," +
                      (std::isinf(r.x.crowding) ? std::string("inf") : exact(r.x.crowding))
                : std::string(",");
  s += std::string(",") + (r.x.flagged ? "1" : "0");
  for (const double v : r.x.objectives) {
    s += "," + exact(v);
  }
  for (const float g : r.x.genes) {
    s += "," + geneFloatText(geneDecimal(g));  // the value as applied (D121)
  }
  return s + r.breakdown;
}

bool writeRows(const std::string& path, const Layout& layout, int gen,
               const std::vector<const Row*>& rows) {
  std::ofstream out(path, std::ios::trunc);
  out << layout.header() << '\n';
  for (const Row* r : rows) {
    out << rowText(gen, *r) << '\n';
  }
  return static_cast<bool>(out);
}

// RFC 4180 cells: a quoted cell may hold commas and doubled quotes (Layout::csvCell).
std::vector<std::string> splitCsv(const std::string& line) {
  std::vector<std::string> out;
  std::string cell;
  bool quoted = false;
  for (std::size_t i = 0; i < line.size(); ++i) {
    const char c = line[i];
    if (quoted) {
      if (c == '"' && i + 1 < line.size() && line[i + 1] == '"') {
        cell += '"';
        ++i;
      } else if (c == '"') {
        quoted = false;
      } else {
        cell += c;
      }
    } else if (c == '"') {
      quoted = true;
    } else if (c == ',') {
      out.push_back(cell);
      cell.clear();
    } else {
      cell += c;
    }
  }
  if (!line.empty()) {
    out.push_back(cell);
  }
  return out;
}

bool readPopulation(const std::string& dir, const Layout& layout,
                    const std::vector<std::pair<std::string, std::string>>& settings,
                    std::vector<Row>& rows, int& generation, std::uint64_t& nextId,
                    std::string* error) {
  const auto fail = [&](const std::string& what) {
    if (error != nullptr) {
      *error = what;
    }
    return false;
  };
  {
    std::ifstream state(dir + "/state.txt");
    std::map<std::string, std::string> recorded;
    std::string line;
    while (std::getline(state, line)) {
      const std::size_t space = line.find(' ');
      if (space != std::string::npos) {
        recorded[line.substr(0, space)] = line.substr(space + 1);
      }
    }
    generation = recorded.count("generation") ? std::atoi(recorded["generation"].c_str()) : -1;
    nextId = recorded.count("next_id") ? std::strtoull(recorded["next_id"].c_str(), nullptr, 10)
                                       : 0;
    if (generation < 0 || nextId == 0) {
      return fail("resume: no usable " + dir + "/state.txt");
    }
    // D130 (5): a resume continues the same search or none. Every recorded setting must be the
    // one the flags give.
    std::string mismatches;
    for (const auto& [key, value] : settings) {
      // A setting not recorded is refused, the entropy rate (D138) as the supply (D141): a state
      // written before it is another search.
      const auto it = recorded.find(key);
      if (it == recorded.end() && key == "stage" && value == "1") {
        continue;  // D158: a state written before stages were recorded is a stage-1 search
      }
      if (it == recorded.end() && key == "seed_pool" && value == "none") {
        continue;  // D214: a state written before seed pools had none
      }
      if (it == recorded.end() && key == "fresh_rooms" && value == "0") {
        continue;  // D226: a state written before fresh rooms had fixed rooms
      }
      if (it == recorded.end() && key == "feed" && value == "bag") {
        continue;  // 2026-12-10: a stage-3 state written before the option fed the parent by the bag
      }
      if (it == recorded.end()) {
        mismatches += "\n  " + key + ": not recorded (flags: " + value + ")";
      } else if (it->second != value) {
        mismatches += "\n  " + key + ": recorded " + it->second + ", flags " + value;
      }
    }
    if (!mismatches.empty()) {
      return fail("resume refused: " + dir +
                  " was written by a search with other settings:" + mismatches);
    }
  }
  std::ifstream in(dir + "/population.csv");
  std::string line;
  if (!std::getline(in, line)) {
    return fail("resume: no " + dir + "/population.csv");
  }
  const std::vector<std::string> header = splitCsv(line);
  const std::vector<std::string> names = objectiveNames(layout.stage);
  const std::size_t lead = 8 + names.size();
  if (header.size() < lead + layout.genePaths.size()) {
    return fail("resume: population.csv has too few columns");
  }
  for (std::size_t k = 0; k < names.size(); ++k) {
    if (header[8 + k] != names[k]) {
      return fail("resume: population.csv's objectives differ (" + header[8 + k] + ", not " +
                  names[k] + ")");
    }
  }
  for (std::size_t g = 0; g < layout.genePaths.size(); ++g) {
    if (header[lead + g] != layout.genePaths[g]) {
      return fail("resume: population.csv's genes differ from the gene list (" + header[lead + g] +
                  ")");
    }
  }
  while (std::getline(in, line)) {
    if (line.empty()) {
      continue;
    }
    const std::vector<std::string> cells = splitCsv(line);
    if (cells.size() < lead + layout.genePaths.size()) {
      return fail("resume: a short row in population.csv");
    }
    Row r;
    r.x.id = std::strtoull(cells[1].c_str(), nullptr, 10);
    r.x.parentA = std::strtoull(cells[2].c_str(), nullptr, 10);
    r.x.parentB = std::strtoull(cells[3].c_str(), nullptr, 10);
    r.x.born = std::atoi(cells[4].c_str());
    r.x.rank = std::atoi(cells[5].c_str());
    r.x.crowding = std::strtod(cells[6].c_str(), nullptr);
    r.ranked = true;
    r.x.flagged = cells[7] == "1";
    for (std::size_t k = 0; k < names.size(); ++k) {
      r.x.objectives.push_back(std::strtod(cells[8 + k].c_str(), nullptr));
    }
    for (std::size_t g = 0; g < layout.genePaths.size(); ++g) {
      r.x.genes.push_back(std::strtof(cells[lead + g].c_str(), nullptr));
    }
    for (std::size_t k = lead + layout.genePaths.size(); k < cells.size(); ++k) {
      r.breakdown += "," + cells[k];
    }
    rows.push_back(std::move(r));
  }
  if (rows.empty()) {
    return fail("resume: population.csv has no individuals");
  }
  return true;
}

}  // namespace

bool runSeedSearch(const Genome& seed, const SearchSpace& space, const SearchOptions& options,
                   std::string* error) {
  // D135: the rooms are resolved once, for the whole search (drawn from its seed unless given).
  // D226: with fresh rooms, each generation draws its own (drawRooms below).
  const bool fresh = options.freshRooms > 0;
  SearchOptions o = options;
  const auto fail = [&](const std::string& what) {
    if (error != nullptr) {
      *error = what;
    }
    return false;
  };
  if (fresh && !options.stage1.roomSeeds.empty()) {
    return fail("fresh rooms (D226) and given rooms exclude each other");
  }
  if (!fresh) {
    o.stage1.roomSeeds = options.stage1.roomsFor(options.seed);
  }
  std::ostream* log = o.log;
  Layout layout;
  for (const SearchGene& g : space.genes) {
    layout.genePaths.push_back(g.path);
  }
  for (const StemLocusSpec& s : seed.morphology.loci) {
    layout.cells.emplace_back(s.nodeId, s.type);
  }
  layout.rooms = o.stage1.roomSeeds;
  layout.rates = o.stage1.entropyRates;
  layout.stage = o.stage1.stage;
  if (o.stage1.stage < 1 || o.stage1.stage > 4) {
    return fail("stage must be 1, 2, 3 or 4");
  }
  if (layout.rooms.empty() && !fresh) {
    return fail("no room seeds");
  }
  if (layout.rates.empty()) {
    return fail("no entropy rates");
  }
  const std::vector<std::pair<std::string, std::string>> settings =
      searchSettings(seed, space, o);
  // The rooms as a list (state.txt's room_seeds) and with their rates (the log).
  const auto roomList = [&]() {
    std::string list;
    for (const std::uint64_t r : layout.rooms) {
      list += (list.empty() ? "" : ",") + std::to_string(r);
    }
    return list;
  };
  const auto roomsText = [&]() {
    std::string text = roomList() + (fresh ? " (fresh, D226)" : "") + " at entropy rates";
    for (std::size_t k = 0; k < layout.rates.size(); ++k) {
      text += (k == 0 ? " " : ",") + entropyRateLabel(layout.rates[k]);
    }
    return text;
  };
  // D226: a generation's fresh rooms, drawn before anything of it is evaluated.
  const auto drawRooms = [&]() {
    if (fresh) {
      o.stage1.roomSeeds = drawFreshRoomSeeds(o.freshRooms);
      layout.rooms = o.stage1.roomSeeds;
    }
  };
  nsga2::Bounds bounds;
  std::vector<float> seedGenes;
  for (const SearchGene& g : space.genes) {
    bounds.lo.push_back(g.lo);
    bounds.hi.push_back(g.hi);
    seedGenes.push_back(g.seed);
  }
  const std::size_t n = static_cast<std::size_t>(std::max(1, o.population));
  // There is no structural operator (Paul 2026-12-02) and, since D202 step 5, no bit-flip
  // operator: every individual has the seed's architecture (checked: varyIndividual).
  const std::string seedArchitecture = architectureText(seed);

  // Evaluate a batch of individuals in place (objectives and breakdown).
  const auto evaluate = [&](std::vector<Row>& rows) -> bool {
    std::vector<Genome> genomes(rows.size());
    for (std::size_t i = 0; i < rows.size(); ++i) {
      // D121: the search's own vector is held to 6 decimals too, so what is written, resumed
      // and applied is one value.
      for (float& v : rows[i].x.genes) {
        v = geneDecimal(v);
      }
      std::string e;
      if (!applyGenesOnto(rows[i].genome, space, rows[i].x.genes, &e)) {
        return fail(e);
      }
      genomes[i] = rows[i].genome;
    }
    const std::vector<Stage1Evaluation> results = evaluateBatch(genomes, o.stage1, o.threads);
    for (std::size_t i = 0; i < rows.size(); ++i) {
      // D158, Paul 2026-12-02: stage 2's objectives are the share eaten, the share of the gap
      // closed and life 2 (objectiveNames).
      rows[i].x.objectives = objectivesOf(results[i], o.stage1.stage);
      rows[i].x.flagged = results[i].flagged();  // D130 (5): ranked last
      rows[i].breakdown = layout.breakdown(results[i]);
    }
    return true;
  };

  // Write one generation's files.
  const auto writeGeneration = [&](int g, const std::vector<Row>& evaluated,
                                   const std::vector<Row>& population,
                                   std::uint64_t nextId) -> bool {
    const fs::path dir = fs::path(o.outDir) / genName(g);
    std::error_code ec;
    fs::create_directories(dir / "front", ec);
    if (ec) {
      return fail("cannot create " + dir.string());
    }
    std::vector<const Row*> all, pop, front;
    for (const Row& r : evaluated) {
      all.push_back(&r);
    }
    for (const Row& r : population) {
      pop.push_back(&r);
      if (r.x.rank == 0) {
        front.push_back(&r);
      }
    }
    if (!writeRows((dir / "evaluated.csv").string(), layout, g, all) ||
        !writeRows((dir / "population.csv").string(), layout, g, pop) ||
        !writeRows((dir / "front.csv").string(), layout, g, front)) {
      return fail("cannot write the CSVs in " + dir.string());
    }
    for (const Row* r : front) {
      const Genome& genome = r->genome;
      std::string e;
      const std::string note = "stage-" + std::to_string(o.stage1.stage) +
                               " search front, generation " + std::to_string(g) +
                               ", individual " + std::to_string(r->x.id) + ": " +
                               objectivesText(r->x.objectives, o.stage1.stage) + " (rooms " +
                               roomsText() + ")";
      if (!saveGenomeFile((dir / "front" / ("ind-" + std::to_string(r->x.id) + ".json")).string(),
                          genome, note, &e)) {
        return fail(e);
      }
    }
    // D165: every population genome (its unsearched values are not in the CSV), read back by a
    // resume.
    fs::create_directories(dir / "population", ec);
    for (const Row* r : pop) {
      std::string e;
      if (!saveGenomeFile((dir / "population" / ("ind-" + std::to_string(r->x.id) + ".json"))
                              .string(),
                          r->genome, "population genome", &e)) {
        return fail(e);
      }
    }
    std::ofstream state(dir / "state.txt", std::ios::trunc);
    state << "generation " << g << "\nnext_id " << nextId << "\n";
    for (const auto& [key, value] : settings) {
      state << key << ' ' << value << '\n';
    }
    if (fresh) {
      // D226: this generation's rooms (every score in its CSVs is on them); not a setting, so a
      // resume does not compare it.
      state << "room_seeds " << roomList() << '\n';
    }
    // The build stamp (Paul 2026-12-11; cmake/BuildStamp.cmake): the code that wrote this
    // generation. Not a setting, so a resume does not compare it.
    state << "build_commit " << stamp::kCommit << "\nbuild_dirty " << stamp::kDirty
          << "\nbuild_source_hash " << stamp::kSourceHash << "\nbuild_platform "
          << stamp::kPlatform << "\nbuild_compiler " << stamp::kCompiler << "\nbuild_type "
          << stamp::kBuildType << '\n';
    if (log != nullptr) {
      std::vector<double> best(objectiveNames(o.stage1.stage).size(), 0.0);
      int flaggedNow = 0;
      for (const Row& r : evaluated) {
        flaggedNow += r.x.flagged ? 1 : 0;
      }
      for (const Row& r : population) {
        if (!r.x.flagged) {
          for (std::size_t k = 0; k < best.size() && k < r.x.objectives.size(); ++k) {
            best[k] = std::max(best[k], r.x.objectives[k]);
          }
        }
      }
      *log << genName(g) << ": evaluated " << evaluated.size() << " (" << flaggedNow
           << " flagged), front " << front.size() << ", best "
           << objectivesText(best, o.stage1.stage)
           << (o.stage1.stage == 4
                   ? " (parent and child survival each the mean, over rooms "
                   : o.stage1.stage == 3
                         ? " (repro progress the mean, homeostasis the worst, over rooms "
                         : " (each the worst over rooms ")
           << roomsText() << ")\n";
      for (const Row* r : front) {
        *log << "  front ind " << r->x.id << ": "
             << objectivesText(r->x.objectives, o.stage1.stage)
             << (r->x.flagged ? " FLAGGED" : "") << '\n';
      }
      log->flush();
    }
    return static_cast<bool>(state);
  };

  // Rank and crowd a population of rows (through nsga2's individuals).
  const auto select = [&](std::vector<Row> pool, std::size_t count) {
    std::vector<nsga2::Individual> xs;
    std::map<std::uint64_t, std::string> tails;
    std::map<std::uint64_t, Genome> genomesById;
    for (Row& r : pool) {
      tails[r.x.id] = r.breakdown;
      genomesById[r.x.id] = std::move(r.genome);
      xs.push_back(std::move(r.x));
    }
    xs = nsga2::selectSurvivors(std::move(xs), count);
    std::vector<Row> out;
    for (nsga2::Individual& x : xs) {
      Row r;
      r.breakdown = tails[x.id];
      r.genome = genomesById[x.id];
      r.x = std::move(x);
      r.ranked = true;
      out.push_back(std::move(r));
    }
    return out;
  };

  std::vector<Row> population;
  std::uint64_t nextId = 1;
  int generation = 0;
  if (!o.resumeDir.empty()) {
    if (!readPopulation(o.resumeDir, layout, settings, population, generation, nextId, error)) {
      return false;
    }
    // A resume never writes into generations an older run left after the one it resumes (they
    // would stay and mix in where this run stops sooner; QA 2026-11-29 minor 12).
    {
      std::error_code ec;
      if (fs::exists(o.outDir, ec)) {
        for (const auto& entry : fs::directory_iterator(o.outDir, ec)) {
          const std::string name = entry.path().filename().string();
          if (name.rfind("gen-", 0) != 0 || name.size() <= 4) {
            continue;
          }
          char* end = nullptr;
          const long g = std::strtol(name.c_str() + 4, &end, 10);
          if (end != nullptr && *end == '\0' && g > generation) {
            return fail("refusing to resume generation " + std::to_string(generation) + " into " +
                        o.outDir + ": it holds a later generation (" + name +
                        ") of an earlier run; use another --out");
          }
        }
      }
    }
    // D165: each individual's genome as written (population/ind-<id>.json); a generation written
    // before D165 has none, and its individuals take the seed's. A genome whose architecture is
    // not the seed's (a run of the retired structural operator) is refused (Paul 2026-12-02).
    for (Row& r : population) {
      const fs::path file =
          fs::path(o.resumeDir) / "population" / ("ind-" + std::to_string(r.x.id) + ".json");
      std::string e;
      if (!fs::exists(file) || !loadGenomeFile(file.string(), r.genome, &e)) {
        r.genome = seed;
      }
      std::string why;
      if (!sameArchitecture(seedArchitecture, r.genome, &why)) {
        return fail("resume refused: individual " + std::to_string(r.x.id) + " in " +
                    o.resumeDir + " does not have the seed's architecture (" + why + ")");
      }
    }
    // QA qa6 m7: a resume across builds is not refused (the settings decide that), but it is said:
    // the generations before and after it were scored by different code. A state written before
    // the stamp (2026-12-11) has no build line: "unknown". No behaviour change.
    {
      std::ifstream state(o.resumeDir + "/state.txt");
      std::string line, recordedBuild = "unknown";
      while (std::getline(state, line)) {
        if (line.rfind("build_source_hash ", 0) == 0) {
          recordedBuild = line.substr(18);
        }
      }
      if (recordedBuild != stamp::kSourceHash) {
        const std::string warning =
            "WARNING: resuming across builds: " + o.resumeDir + " was written by build " +
            recordedBuild + ", this is build " + std::string(stamp::kSourceHash) +
            " (the generations after this one are scored by other code)\n";
        if (log != nullptr) {
          *log << warning;
        } else {
          std::cerr << warning;
        }
      }
    }
    // The population as it was written (its order and ranks are what the next generation's
    // tournaments draw from).
    if (log != nullptr) {
      *log << "resumed from " << o.resumeDir << " (generation " << generation << ", "
           << population.size() << " individuals, next id " << nextId << ")\n";
    }
  } else {
    // A fresh search never writes into an older run's directory (its later generations would stay
    // and mix in; QA 2026-11-29 minor 12).
    std::error_code ec;
    if (fs::exists(o.outDir, ec)) {
      for (const auto& entry : fs::directory_iterator(o.outDir, ec)) {
        if (entry.path().filename().string().rfind("gen-", 0) == 0) {
          return fail("refusing to start a fresh search in " + o.outDir +
                      ": it holds an earlier run (" + entry.path().filename().string() +
                      "); use another --out or --resume");
        }
      }
    }
    // D214: the seed, then the pool, then the variations: the population must hold them.
    if (!o.seedPool.empty() && n < 1 + o.seedPool.size()) {
      return fail("the population (" + std::to_string(n) + ") cannot hold the seed and the " +
                  std::to_string(o.seedPool.size()) + " seed-pool genomes");
    }
    drawRooms();  // D226: gen 0 on fresh rooms too
    nsga2::Rng rng(nsga2::generationSeed(o.seed, 0));
    std::vector<nsga2::Individual> first =
        nsga2::firstPopulation(seedGenes, bounds, o.nsga, n, nextId, rng);
    // Every individual but the seed itself (the first) takes its genes onto the seed
    // (varyIndividual; D202 step 5: no bit-flip operator any more). D214: individuals 1..k are the
    // seed pool's members instead (their ids kept; the variations after them are those a search
    // with no pool makes).
    std::vector<Row> rows;
    for (std::size_t i = 0; i < first.size(); ++i) {
      Row r;
      r.x = std::move(first[i]);
      r.genome = seed;
      if (i > 0 && i <= o.seedPool.size()) {
        const SeedPoolGenome& member = o.seedPool[i - 1];
        TransplantReport report;
        std::string e;
        if (!transplantGenes(seed, space, member.genome, r.genome, &report, &e)) {
          return fail("seed pool " + member.path + ": " + e);
        }
        std::string why;
        if (!sameArchitecture(seedArchitecture, r.genome, &why)) {
          return fail("seed pool " + member.path +
                      ": the transplant changed the seed's architecture (refused): " + why);
        }
        r.x.genes = readGenes(r.genome, space);
        if (log != nullptr) {
          *log << "seed pool: individual " << r.x.id << " = " << member.path << ": "
               << report.taken << " genes taken, " << report.clamped << " clamped to the list's "
               << "range, " << report.kept << " kept from the seed"
               << (report.programMatches
                       ? std::string(" (its program has the seed's structure)")
                       : " (" + std::to_string(report.keptProgram) +
                             " of them program values: its program's structure differs)")
               << (report.repaired > 0
                       ? "; " + std::to_string(report.repaired) + " changed by the layout repair"
                       : std::string())
               << '\n';
        }
      } else if (i > 0) {
        std::string e;
        if (!varyIndividual(seed, space, r.x.genes, seedArchitecture, r.genome, &e)) {
          return fail(e);
        }
      }
      rows.push_back(std::move(r));
    }
    if (!evaluate(rows)) {
      return false;
    }
    population = select(rows, n);
    // The evaluated rows carry the ranks they were given.
    std::map<std::uint64_t, const Row*> ranked;
    for (const Row& r : population) {
      ranked[r.x.id] = &r;
    }
    for (Row& r : rows) {
      if (ranked.count(r.x.id)) {
        r.x.rank = ranked[r.x.id]->x.rank;
        r.x.crowding = ranked[r.x.id]->x.crowding;
        r.ranked = true;
      }
    }
    if (!writeGeneration(0, rows, population, nextId)) {
      return false;
    }
  }
  for (int g = generation + 1; g <= o.generations; ++g) {
    nsga2::Rng rng(nsga2::generationSeed(o.seed, g));
    // D226: the carried parents are scored on this generation's fresh rooms, replacing every score
    // from earlier rooms, and ranked on those scores alone for the mating tournaments.
    std::vector<Row> rescored;
    if (fresh) {
      drawRooms();
      if (!evaluate(population)) {
        return false;
      }
      std::vector<nsga2::Individual> xs;
      for (const Row& r : population) {
        xs.push_back(r.x);
      }
      nsga2::rankAndCrowd(xs);
      for (std::size_t i = 0; i < population.size(); ++i) {
        population[i].x.rank = xs[i].rank;
        population[i].x.crowding = xs[i].crowding;
      }
      rescored = population;
    }
    std::vector<nsga2::Individual> parents;
    for (const Row& r : population) {
      parents.push_back(r.x);
    }
    std::vector<nsga2::Individual> kids =
        nsga2::makeOffspring(parents, bounds, o.nsga, n, g, nextId, rng);
    // D165: a child's unsearched values are its first parent's; its searched genes are set onto
    // them (varyIndividual); its architecture is the seed's.
    std::map<std::uint64_t, const Genome*> parentGenome;
    for (const Row& r : population) {
      parentGenome[r.x.id] = &r.genome;
    }
    std::vector<Row> rows;
    for (nsga2::Individual& x : kids) {
      Row r;
      r.x = std::move(x);
      const auto it = parentGenome.find(r.x.parentA);
      std::string e;
      if (!varyIndividual(it != parentGenome.end() ? *it->second : seed, space, r.x.genes,
                          seedArchitecture, r.genome, &e)) {
        return fail(e);
      }
      rows.push_back(std::move(r));
    }
    if (!evaluate(rows)) {
      return false;
    }
    std::vector<Row> pool = population;
    pool.insert(pool.end(), rows.begin(), rows.end());
    population = select(std::move(pool), n);
    // D226: the generation's evaluated rows are the re-scored parents, then the children.
    if (fresh) {
      for (Row& r : rescored) {
        r.ranked = false;
      }
      rows.insert(rows.begin(), rescored.begin(), rescored.end());
    }
    std::map<std::uint64_t, const Row*> ranked;
    for (const Row& r : population) {
      ranked[r.x.id] = &r;
    }
    for (Row& r : rows) {
      if (ranked.count(r.x.id)) {
        r.x.rank = ranked[r.x.id]->x.rank;
        r.x.crowding = ranked[r.x.id]->x.crowding;
        r.ranked = true;
      }
    }
    if (!writeGeneration(g, rows, population, nextId)) {
      return false;
    }
  }
  return true;
}

}  // namespace evolab::harness
