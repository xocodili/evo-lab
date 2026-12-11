#include "harness/Stage1.hpp"

#include "harness/Nsga2.hpp"
#include "harness/Stage2.hpp"
#include "harness/Stage3.hpp"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <stdexcept>

namespace evolab::harness {

FoodSchedule defaultIntermittentSchedule() {
  FoodSchedule schedule;
  schedule.onTicks = static_cast<int>(kTicksPerDay / 2);
  schedule.offTicks = static_cast<int>(kTicksPerDay - kTicksPerDay / 2);
  schedule.offset = 0;
  return schedule;
}

std::vector<std::uint64_t> drawRoomSeeds(int count, std::uint64_t searchSeed) {
  // The candidates 1..kDrawnRoomSeedMax without the base room, drawn without replacement (a
  // partial Fisher-Yates shuffle). The stream is the search seed's "generation -1" stream, one
  // no generation of the search draws from.
  std::vector<std::uint64_t> pool;
  for (std::uint64_t s = 1; s <= kDrawnRoomSeedMax; ++s) {
    if (s != kBaseRoomSeed) {
      pool.push_back(s);
    }
  }
  const std::size_t drawn = std::min<std::size_t>(
      pool.size(), static_cast<std::size_t>(std::max(1, count)) - 1);
  nsga2::Rng rng(nsga2::generationSeed(searchSeed, -1));
  std::vector<std::uint64_t> seeds{kBaseRoomSeed};
  for (std::size_t k = 0; k < drawn; ++k) {
    const std::size_t j = k + rng.below(pool.size() - k);
    std::swap(pool[k], pool[j]);
    seeds.push_back(pool[k]);
  }
  return seeds;
}

std::string entropyRateLabel(float rate) {
  char buf[32];
  std::snprintf(buf, sizeof buf, "%g", static_cast<double>(rate));
  return buf;
}

TickWindow life1Window(std::uint64_t lastTick, std::uint64_t horizon) {
  TickWindow w;
  w.last = lastTick;
  w.first = lastTick - horizon / 2 + 1;
  return w;
}

TickWindow life2Window(std::uint64_t lastTick, std::uint64_t horizon,
                       const FoodSchedule& schedule) {
  if (schedule.offTicks <= 0) {
    return life1Window(lastTick, horizon);
  }
  const std::uint64_t period =
      static_cast<std::uint64_t>(schedule.onTicks) + static_cast<std::uint64_t>(schedule.offTicks);
  std::uint64_t length = (horizon / 2) / period * period;
  if (length == 0) {
    length = std::min(period, horizon);
  }
  TickWindow w;
  w.last = lastTick;
  w.first = lastTick - length + 1;
  return w;
}

RegulationScore life1Score(const LifeRun& run, std::uint64_t horizon) {
  const TickWindow w = life1Window(run.lastTick, horizon);
  return rung1Regulation(run.cells.ticks(), w.first, w.last);
}

RegulationScore life2Score(const LifeRun& run, std::uint64_t horizon,
                           const FoodSchedule& schedule) {
  const TickWindow w = life2Window(run.lastTick, horizon, schedule);
  return rung1Regulation(run.cells.ticks(), w.first, w.last);
}

LifeRun runLife1(const Genome& genome, const Stage1Params& params, std::uint64_t roomSeed,
                 float entropyRate, bool fed) {
  LifeConfig config;
  config.horizonTicks = params.life1Ticks;
  config.fed = fed;
  config.blockBudding = params.blockBudding;
  config.roomSeed = roomSeed;
  config.terrainSeed = params.terrainFor(roomSeed);
  config.entropyRate = entropyRate;
  return runLife(genome, config);
}

LifeRun runLife2(const Genome& genome, const Stage1Params& params, std::uint64_t roomSeed,
                 float entropyRate) {
  LifeConfig config;
  config.horizonTicks = params.life2Ticks;
  config.fed = true;
  config.schedule = params.life2Schedule;
  config.blockBudding = params.blockBudding;
  config.roomSeed = roomSeed;
  config.terrainSeed = params.terrainFor(roomSeed);
  config.entropyRate = entropyRate;
  return runLife(genome, config);
}

namespace {

void addLaws(Stage1Room& room, const LifeRun& run) {
  room.auditBadTicks += run.auditBadTicks;
  room.ledgerBadCellTicks += run.ledgerBadCellTicks;
  room.sacByteTicks += run.sacByteTicks;
  room.ticks += run.ticks;
}

}  // namespace

Stage1Room evaluateStage1Room(const Genome& genome, const Stage1Params& params,
                              std::uint64_t roomSeed, float entropyRate,
                              const std::string& life1Csv, const std::string& life2Csv) {
  Stage1Room room;
  room.roomSeed = roomSeed;
  room.entropyRate = entropyRate;
  if (params.stage == 3) {
    // D182: one reproduction run, both objectives on it. Its sacs are the test, not a leak: the
    // laws only.
    const ReproRun r = runReproduction(genome, params, roomSeed, entropyRate, life1Csv, life2Csv);
    room.repro = r.outcome;
    room.parent = r.parent;
    room.feed = r.feed;
    room.auditBadTicks += r.run.auditBadTicks;
    room.ledgerBadCellTicks += r.run.ledgerBadCellTicks;
    room.ticks += r.run.ticks;
    return room;
  }
  if (params.stage == 2) {
    // D158: the behaviour run (its laws) in place of life 1.
    const BehaviourRun b = runBehaviour(genome, params, roomSeed, entropyRate);
    room.behaviour = b.score;
    addLaws(room, b.run);
  } else {
    const LifeRun run = runLife1(genome, params, roomSeed, entropyRate);
    room.life1 = life1Score(run, params.life1Ticks);
    addLaws(room, run);
    if (!life1Csv.empty()) {
      run.cells.writeCsv(life1Csv);
    }
  }
  {
    const LifeRun run = runLife2(genome, params, roomSeed, entropyRate);
    room.life2 = life2Score(run, params.life2Ticks, params.life2Schedule);
    addLaws(room, run);
    if (!life2Csv.empty()) {
      run.cells.writeCsv(life2Csv);
    }
  }
  return room;
}

void finishStage1(Stage1Evaluation& e) {
  e.life1 = 0.0;
  e.life2 = 0.0;
  e.life1WorstRoom = 0;
  e.life2WorstRoom = 0;
  e.eatenShare = 0.0;
  e.approach = 0.0;
  e.eatenWorstRoom = 0;
  e.approachWorstRoom = 0;
  e.progress = 0.0;
  e.homeostasis = 0.0;
  e.progressWorstRoom = 0;
  e.homeostasisWorstRoom = 0;
  e.auditBadTicks = e.ledgerBadCellTicks = e.sacByteTicks = e.ticks = 0;
  double progressSum = 0.0;
  double progressWorst = 0.0;
  for (std::size_t k = 0; k < e.rooms.size(); ++k) {
    const Stage1Room& r = e.rooms[k];
    if (k == 0 || r.life1.score < e.life1) {
      e.life1 = r.life1.score;
      e.life1WorstRoom = k;
    }
    if (k == 0 || r.behaviour.eatenShare < e.eatenShare) {
      e.eatenShare = r.behaviour.eatenShare;
      e.eatenWorstRoom = k;
    }
    if (k == 0 || r.behaviour.approach < e.approach) {
      e.approach = r.behaviour.approach;
      e.approachWorstRoom = k;
    }
    // Stage 3 (Paul 2026-12-05, D197): the reproductive progress objective is the MEAN over rooms x
    // rates, so a birth (or a child that lives longer) in some rooms counts even while others stall;
    // progressWorstRoom still names the room with the lowest score (for the breakdown).
    progressSum += r.repro.progress.score;
    if (k == 0 || r.repro.progress.score < progressWorst) {
      progressWorst = r.repro.progress.score;
      e.progressWorstRoom = k;
    }
    if (k == 0 || r.parent.score < e.homeostasis) {
      e.homeostasis = r.parent.score;
      e.homeostasisWorstRoom = k;
    }
    if (k == 0 || r.life2.score < e.life2) {
      e.life2 = r.life2.score;
      e.life2WorstRoom = k;
    }
    e.auditBadTicks += r.auditBadTicks;
    e.ledgerBadCellTicks += r.ledgerBadCellTicks;
    e.sacByteTicks += r.sacByteTicks;
    e.ticks += r.ticks;
  }
  e.progress = e.rooms.empty() ? 0.0 : progressSum / static_cast<double>(e.rooms.size());
}

Stage1Evaluation evaluateStage1(const Genome& genome, const Stage1Params& params,
                                const std::string& csvPrefix) {
  if (params.roomSeeds.empty()) {
    throw std::invalid_argument("evaluateStage1: no rooms (resolve them: Stage1Params::roomsFor)");
  }
  if (params.entropyRates.empty()) {
    throw std::invalid_argument("evaluateStage1: no entropy rates");
  }
  const auto start = std::chrono::steady_clock::now();
  Stage1Evaluation e;
  for (const std::uint64_t seed : params.roomSeeds) {
    for (const float rate : params.entropyRates) {
      const std::string stem = csvPrefix.empty() ? std::string()
                                                 : csvPrefix + "_room" + std::to_string(seed) +
                                                       "_e" + entropyRateLabel(rate);
      const bool repro = params.stage == 3;
      e.rooms.push_back(evaluateStage1Room(
          genome, params, seed, rate,
          stem.empty() ? stem : stem + (repro ? "_repro.csv" : "_life1.csv"),
          stem.empty() ? stem : stem + (repro ? "_parent.csv" : "_life2.csv")));
    }
  }
  finishStage1(e);
  e.milliseconds = std::chrono::duration<double, std::milli>(
                       std::chrono::steady_clock::now() - start)
                       .count();
  return e;
}

}  // namespace evolab::harness
