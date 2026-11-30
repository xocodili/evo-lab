#pragma once

// Stage 1 of the seed search (D106, homeostasis): the lone clean-room body, budding blocked by the
// bud-off fixture, fed every tick (life 1, cornucopia) and on a schedule (life 2, intermittent
// feeding). One score per rung, a scalar in [0, 1] with its per-cell breakdown, built on the
// regulation rule (LifeObjectives.hpp, rung1Regulation); the life tests and evo-lab-search both
// call these.
//
// Several rooms (D130 (1)): an evaluation runs the genome in one clean room per room seed (the
// whole of the room's randomness on the same tank, CleanRoom.hpp), and each objective is the worst (the minimum)
// of that rung's score over the rooms. The room seeds are fixed for a search, so a genome's score
// is a function of the genome alone.
//
// Which rooms (D135, Paul 2026-11-29): room 42 is the base world and is always evaluated; the
// others (default 2, so 3 in all) are drawn at random from 1..128, never 42 and never repeated,
// from the search's own random seed, once per search (drawRoomSeeds), and recorded in the run's
// settings (state.txt) and its CSV columns, so resume stays exact. Rooms given explicitly
// (Stage1Params::roomSeeds; evo-lab-search --rooms) are used as given (tests, reproduction).
//
// Test and search parameters (not world constants; recorded with every result):
//   life 1: horizon 3 days (5,400 ticks), the window its second half;
//   life 2: horizon 4 days (7,200 ticks), the feed bag on for the first half of each day
//           (kTicksPerDay / 2 on, kTicksPerDay / 2 off; Paul to confirm); the window the second
//           half of the run rounded down to whole feeding periods (at least one), so it covers
//           whole cycles (2 days at the default);
//   rooms: 42 and 2 drawn from 1..128 by the search's seed (D135; the life tests run room 42
//   alone, the clean room data/genomes/gen0-kite.json was written from).

#include "harness/CleanRoom.hpp"
#include "harness/FeedbagHarness.hpp"
#include "harness/LifeObjectives.hpp"
#include "sim/EnergonRain.hpp"
#include "sim/Genome.hpp"
#include "sim/WorldConstants.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace evolab::harness {

// The default life-2 schedule: fed for the first half of each day, unfed for the second.
FoodSchedule defaultIntermittentSchedule();
// D135's rooms (search parameters Paul ruled, not world constants): the base room and the range
// the others are drawn from.
inline constexpr std::uint64_t kBaseRoomSeed = 42;
inline constexpr std::uint64_t kDrawnRoomSeedMax = 128;  // drawn from 1..128
// `count` rooms (at least 1, at most kDrawnRoomSeedMax): kBaseRoomSeed first, then count - 1
// distinct seeds drawn from 1..kDrawnRoomSeedMax without kBaseRoomSeed, by a stream of
// `searchSeed` of their own (portable: nsga2::Rng, not a generation's stream).
std::vector<std::uint64_t> drawRoomSeeds(int count, std::uint64_t searchSeed);

struct Stage1Params {
  std::uint64_t life1Ticks = 3ull * kTicksPerDay;
  std::uint64_t life2Ticks = 4ull * kTicksPerDay;
  FoodSchedule life2Schedule = defaultIntermittentSchedule();
  bool blockBudding = true;  // the bud-off fixture (D106: on for stage 1)
  // The rooms (D135): given explicitly here, or (empty) kBaseRoomSeed plus roomCount - 1 drawn
  // from the search's seed (roomsFor). An evaluation needs them resolved (evaluateStage1 and
  // evaluateBatch refuse an empty list); runSeedSearch resolves them itself.
  int roomCount = 3;
  std::vector<std::uint64_t> roomSeeds;
  std::vector<std::uint64_t> roomsFor(std::uint64_t searchSeed) const {
    return roomSeeds.empty() ? drawRoomSeeds(roomCount, searchSeed) : roomSeeds;
  }
  // The tank's terrain: terrainSeed for every room (default), or each room's own seed when
  // terrainFromRoom (a different pond per room: depth and shore differ too; a harness option).
  std::uint64_t terrainSeed = 42;
  bool terrainFromRoom = false;
  // The world's supply (D141; evo-lab-search --supply). The clean room (D19) has no sunfall, so
  // it changes nothing in a stage-1 run; the search records it anyway (state.txt), and a resume
  // with another supply is refused.
  float supply = kSunfallSupplySeed;
  std::uint64_t terrainFor(std::uint64_t roomSeed) const {
    return terrainFromRoom ? roomSeed : terrainSeed;
  }
  // The world's entropy rate in every room (D138): a per-world experimental setting, swept
  // between searches (evo-lab-search --entropy-rate), never a gene; recorded in state.txt.
  float entropyRate = kEntropyRate;
};

// The window of each rung over a run ending at `lastTick` that lasted `horizon` ticks.
struct TickWindow {
  std::uint64_t first = 0;
  std::uint64_t last = 0;
};
TickWindow life1Window(std::uint64_t lastTick, std::uint64_t horizon);
TickWindow life2Window(std::uint64_t lastTick, std::uint64_t horizon,
                       const FoodSchedule& schedule);

// The rung scores of a recorded run: RegulationScore::score is the scalar in [0, 1] and
// RegulationScore::cells its per-cell breakdown.
RegulationScore life1Score(const LifeRun& run, std::uint64_t horizon);
RegulationScore life2Score(const LifeRun& run, std::uint64_t horizon,
                           const FoodSchedule& schedule);

// The runs of one rung in the room `roomSeed`: life 1 fed every tick (or the unfed control), life
// 2 on its schedule.
LifeRun runLife1(const Genome& genome, const Stage1Params& params, std::uint64_t roomSeed,
                 bool fed = true);
LifeRun runLife2(const Genome& genome, const Stage1Params& params, std::uint64_t roomSeed);

// One room of a stage-1 evaluation: both runs' scores and the laws over them.
struct Stage1Room {
  std::uint64_t roomSeed = 0;
  RegulationScore life1;
  RegulationScore life2;
  // The laws over both runs (every tick): world ledger drift and cell ledger imbalances.
  std::uint64_t auditBadTicks = 0;
  std::uint64_t ledgerBadCellTicks = 0;
  std::uint64_t sacByteTicks = 0;  // 0 when the bud-off fixture held
  std::uint64_t ticks = 0;
};

// One stage-1 evaluation: every room, and the two objectives (maximised).
struct Stage1Evaluation {
  std::vector<Stage1Room> rooms;  // in the order of Stage1Params::roomSeeds
  double life1 = 0.0;  // objective 1: the lowest life-1 score over the rooms
  double life2 = 0.0;  // objective 2: the lowest life-2 score over the rooms
  std::size_t life1WorstRoom = 0;  // the room that gave it (the first, on a tie)
  std::size_t life2WorstRoom = 0;
  // The laws, summed over every room and both runs.
  std::uint64_t auditBadTicks = 0;
  std::uint64_t ledgerBadCellTicks = 0;
  std::uint64_t sacByteTicks = 0;
  std::uint64_t ticks = 0;
  double milliseconds = 0.0;  // wall time of the evaluation (every run)
  // A law broke or the fixture leaked in some run (D130 (5)): the search ranks it last.
  bool flagged() const { return auditBadTicks > 0 || ledgerBadCellTicks > 0 || sacByteTicks > 0; }
};

// The rooms' runs, gathered into an evaluation (objectives, worst rooms, law totals).
void finishStage1(Stage1Evaluation& e);

// One room: both runs and both scores. `life1Csv` / `life2Csv`: write the raw per-cell per-tick
// series there (empty: do not write).
Stage1Room evaluateStage1Room(const Genome& genome, const Stage1Params& params,
                              std::uint64_t roomSeed, const std::string& life1Csv = {},
                              const std::string& life2Csv = {});
// Every room in turn on this thread. `csvPrefix` non-empty: write <prefix>_room<seed>_life1.csv
// and _life2.csv for each room.
Stage1Evaluation evaluateStage1(const Genome& genome, const Stage1Params& params,
                                const std::string& csvPrefix = {});

}  // namespace evolab::harness
