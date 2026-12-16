#pragma once

// Stage 1 of the seed search (D106, homeostasis): the lone clean-room body, budding blocked by the
// bud-off fixture, fed every tick (life 1, cornucopia) and on a schedule (life 2, intermittent
// feeding). One score per rung, a scalar in [0, 1] with its per-cell breakdown, built on the
// regulation rule (LifeObjectives.hpp, rung1Regulation: D137's trend score); the life tests and
// evo-lab-search both call these.
//
// Several rooms (D130 (1)) at two entropy rates (D152): an evaluation runs the genome in one clean
// room per room seed (the whole of the room's randomness on the same tank, CleanRoom.hpp) and per
// entropy rate (the world's setting, D138: by default the world's 3% and 6%), and each objective
// is the worst (the minimum) of that rung's score over rooms x rates. The room seeds and rates are
// fixed for a search, so a genome's score is a function of the genome alone.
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
//   alone, the clean room data/genomes/gen0-kite.json was written from);
//   entropy rates: the world's (kEntropyRate, 0.03) and twice it (D152, D153; the life tests run
//   the first).

#include "harness/CleanRoom.hpp"
#include "harness/FeedbagHarness.hpp"
#include "harness/FoodPatch.hpp"
#include "harness/LifeObjectives.hpp"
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

// Stage 3's feeding (the patch-fed breeding test, Paul 2026-12-10): the parent wears the feed bag
// (Bag, the default: every stage-3 run before the option, unchanged) or is fed by a food patch
// (Patch): no bag; the stage-2 test-A patch (FoodPatch.hpp: Stage1Params::patch's distance and
// radius, straight ahead of the mouth at spawn, placed from the parent's pose and the room seed)
// lays one string a tick for the whole run (the run length, and a child's horizon after it, as
// the bag feeds through both). Either way the child is not fed; what it eats is physics. A test
// parameter (evo-lab-search --feed bag|patch), recorded in state.txt and the results.
enum class ReproFeed : char { Bag = 'b', Patch = 'p' };
inline const char* reproFeedName(ReproFeed feed) {
  return feed == ReproFeed::Patch ? "patch" : "bag";
}

// The feeding accounts of one stage-3 run (reports, never an objective), read from what any
// observer of the room could measure: the bites (ledgerFromField, the world ledger's field
// intake, D55) and where the mouths were.
struct ReproFeedAccount {
  ReproFeed feed = ReproFeed::Bag;
  bool bagAttached = false;  // the feed bag fed the parent
  // The patch (Patch only).
  bool patchPlaced = false;
  float patchCentreX = 0.0f;
  float patchCentreZ = 0.0f;
  float patchForward = 0.0f;   // the parent's forward axis at spawn (world yaw)
  double patchGapStart = 0.0;  // the parent's mouth at spawn to the patch's edge
  double patchGapMin = 0.0;
  std::uint64_t blobsLaid = 0;  // over the whole run
  double patchLaid = 0.0;
  // The parent, over the run length (the ticks its homeostasis is scored on).
  std::uint64_t runTicks = 0;
  double parentIntake = 0.0;     // its bites (units), a tick a split renamed it not counted
  double parentPatchEaten = 0.0; // of them, taken from the patch (FoodPatch::eaten's rule)
  std::uint64_t parentAtPatchTicks = 0;  // ticks its mouth was in the patch's zone (the disk
                                         // widened by one world cell, FoodPatch::zoneRadius)
  double intakePerTick() const {
    return runTicks > 0 ? parentIntake / static_cast<double>(runTicks) : 0.0;
  }
  double patchEatenPerTick() const {
    return runTicks > 0 ? parentPatchEaten / static_cast<double>(runTicks) : 0.0;
  }
  double atPatchShare() const {
    return runTicks > 0 ? static_cast<double>(parentAtPatchTicks) / static_cast<double>(runTicks)
                        : 0.0;
  }
  // The first child (ReproRecorder's), from its birth to the run's end.
  std::uint64_t childTicks = 0;
  double childIntake = 0.0;      // its bites (units)
  double childPatchEaten = 0.0;  // of them, from the patch (the zone's loss in the bodies' phase
                                 // beyond what the parent was credited, at most its bites)
  std::uint64_t childAtPatchTicks = 0;
  std::int64_t childFirstPatchEatTick = -1;  // ticks after its birth (-1: never)
  bool childAtePatch() const { return childPatchEaten > 0.0; }
};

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
  // The world's supply (D141; evo-lab-search --supply). The clean room (D19) runs at supply 0, so
  // it changes nothing in a stage-1 run; the search records it anyway (state.txt), and a resume
  // with another supply is refused.
  float supply = kSupplySeed;
  std::uint64_t terrainFor(std::uint64_t roomSeed) const {
    return terrainFromRoom ? roomSeed : terrainSeed;
  }
  // The entropy rates every room is run at (D138: the world's setting; D152: the stage-1 search
  // scores each kite at the world's rate and at a stress rate, and no further stress; D153: the
  // stress is twice the world's rate, so it follows the world's setting). A search parameter Paul
  // ruled, not a world constant; evo-lab-search --entropy-rate X (the world's: X and 2X), or
  // --entropy-rates X1,... explicitly (one rate alone, for measures); recorded in state.txt. The
  // first is the world's: the rate the life tests run at and the gene list is priced at.
  static std::vector<float> worldAndStress(float worldRate) { return {worldRate, 2.0f * worldRate}; }
  std::vector<float> entropyRates = worldAndStress(kEntropyRate);
  float worldRate() const { return entropyRates.empty() ? kEntropyRate : entropyRates.front(); }
  // The stage (D158, 2026-12-01): 1 (homeostasis: life 1 and life 2) or 2 (behaviour: the
  // behaviour run with its food patch, Stage2.hpp, and life 2). Stage 2 runs every room at every
  // rate as stage 1 does, with the same bud-off fixture and life-2 schedule; its objectives are
  // the share of the patch eaten, the share of the gap closed (BehaviourScore: eatenShare,
  // approach; Paul 2026-12-02) and the life-2 score, each the worst over rooms x rates.
  // Stage 3 (D182, reproduction; Stage3.hpp): one reproduction run per room and rate, budding
  // NOT blocked (blockBudding is not read), the parent fed every tick; objectives the graded
  // reproductive progress and the parent's homeostasis on the same run.
  // Stage 4 (survival, 2026-12-15, D250: having a child is not fatal; SeedSearch.hpp,
  // runSurvival): one reproduction run per room and rate, budding not blocked, the parent wearing
  // the feed bag on life 2's schedule (life2Schedule: fed, then hungry); objectives the parent's
  // survival through gestation and childHorizonTicks after it, and the child's survival over
  // childHorizonTicks, both by live cells. reproTicks is the time a bud may start in, and caps a
  // gestation's length in the window.
  int stage = 1;
  PatchParams patch{};                       // stage 2: the food patch (test, distance, radius)
  std::uint64_t behaviourTicks = kTicksPerDay;  // stage 2: the behaviour run's horizon (1 day)
  std::uint64_t reproTicks = 3ull * kTicksPerDay;    // stage 3: the run's length (3 days)
  std::uint64_t childHorizonTicks = kTicksPerDay;    // stage 3: the child's horizon (D151; 1 day)
  ReproFeed reproFeed = ReproFeed::Bag;  // stage 3: how the parent is fed (2026-12-10)
};

// Stage 4 (2026-12-15): one survival run's outcome (SeedSearch.hpp, runSurvival). "Alive" is a
// body found by its lineage with at least one live cell of its own (a bud's placenta and cells,
// nodeInBud, are not its own); the alive flag is not read.
// D250 (2026-12-15, the pair criterion): both objectives are scored on a parent-and-child pair: a
// child of the parent born within params.reproTicks, and the gestation it came from. No child:
// both 0. Several children: the best pair (the highest parent + child sum; the earliest on a tie).
struct SurvivalOutcome {
  // The first gestation (a report: how a parent with no child fared).
  bool budded = false;
  std::uint64_t budStartTick = 0;      // the first tick the parent carried a bud (0: never)
  std::uint64_t gestationEndTick = 0;  // the first bud gone, or the parent's own death
  // How the first gestation ended: "none" (no bud), "birth", "released" (gone with no birth:
  // resorbed or unviable), "parent_died" (its own cells first), "open" (still carried at the
  // run's end).
  std::string gestationEnd = "none";
  // The scored pair (0: no child). pair = which of the parent's births (1-based).
  int pair = 0;
  int ownBirths = 0;                   // the parent's children born within reproTicks
  std::uint64_t pairBudStart = 0;      // the pair's bud's first tick (S)
  std::uint64_t windowFirst = 0;       // the parent's scored window S .. birth + H, inclusive
  std::uint64_t windowLast = 0;
  std::uint64_t parentAliveTicks = 0;  // in the window
  std::uint64_t parentDeathTick = 0;   // first tick with no live own cell (0: never seen)
  double parentSurvival = 0.0;         // objective 1 term: parentAliveTicks / window length
  std::uint64_t birthTick = 0;         // the pair's child's birth (0: none)
  std::uint64_t childAliveTicks = 0;   // ticks of birth+1 .. birth+horizon with a live own cell
  std::uint64_t childDeathTick = 0;    // 0: not seen dead within its horizon
  double childSurvival = 0.0;          // objective 2 term: childAliveTicks / horizon
  int births = 0;                      // every birth in the room (the recorder's count)
  int budsStarted = 0;
  int resorbed = 0;
  int birthsUnviable = 0;
  double birthScore = 0.0;             // stage 3's birth score on this run (a report)
  double parentIntake = 0.0;           // the parent's bites over the run (units)
  std::uint64_t ticksRun = 0;
  // The hub (the cell the first bud hangs from, BudState::hubNodeId) at the first bud's start, as
  // the sim holds it (a report: the factor genes' tracking reads it): its id, its fill-sense
  // threshold (senseThresholds[0], 0..63) and its store capacity. -1: never budded.
  long hubNode = -1;
  long hubFillThreshold = -1;
  long hubCapacity = -1;
  // Its templates 0 and 1 at the same tick: care and expected level on its own fill, and the valve
  // on the cord's socket and on socket 0 (-1: none). hubCordSocket: the cord's socket on the hub.
  long hubCordSocket = -1;
  long hubTemplate[2][4] = {{-1, -1, -1, -1}, {-1, -1, -1, -1}};  // care, expected, cord, s0
};

// A rate as it names a column or a file ("0.03"; %g: distinct for the rates a search takes).
std::string entropyRateLabel(float rate);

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

// The runs of one rung in the room `roomSeed` at the world's entropy rate `entropyRate` (D138):
// life 1 fed every tick (or the unfed control), life 2 on its schedule.
LifeRun runLife1(const Genome& genome, const Stage1Params& params, std::uint64_t roomSeed,
                 float entropyRate, bool fed = true);
LifeRun runLife2(const Genome& genome, const Stage1Params& params, std::uint64_t roomSeed,
                 float entropyRate);

// One room at one rate of a stage-1 evaluation: both runs' scores and the laws over them.
struct Stage1Room {
  std::uint64_t roomSeed = 0;
  float entropyRate = kEntropyRate;
  RegulationScore life1;  // stage 1 only
  RegulationScore life2;
  BehaviourScore behaviour;  // stage 2 only
  ReproOutcome repro;        // stage 3 only: the reproduction run's breakdown
  RegulationScore parent;    // stage 3 only: the parent's homeostasis on that run
  ReproFeedAccount feed;     // stage 3 only: the feeding accounts of that run
  SurvivalOutcome survival;  // stage 4 only
  // The laws over both runs (every tick): world ledger drift and cell ledger imbalances.
  std::uint64_t auditBadTicks = 0;
  std::uint64_t ledgerBadCellTicks = 0;
  std::uint64_t sacByteTicks = 0;  // 0 when the bud-off fixture held (stage 3: not counted)
  std::uint64_t ticks = 0;
};

// One stage-1 evaluation: every room, and the two objectives (maximised).
struct Stage1Evaluation {
  // Every room at every rate: room-major in the order of Stage1Params::roomSeeds, each room's rates
  // in the order of Stage1Params::entropyRates (rooms[k * rates + j]).
  std::vector<Stage1Room> rooms;
  double life1 = 0.0;  // objective 1: the lowest life-1 score over rooms x rates
  double life2 = 0.0;  // objective 2: the lowest life-2 score over rooms x rates
  // Stage 2 (Paul 2026-12-02): two behaviour objectives, never blended.
  double eatenShare = 0.0;  // the lowest share of the patch eaten over rooms x rates
  double approach = 0.0;    // the lowest share of the gap closed over rooms x rates
  std::size_t eatenWorstRoom = 0;
  std::size_t approachWorstRoom = 0;
  // Stage 3 (D182): the reproductive progress score and the parent's homeostasis.
  double progress = 0.0;     // the mean progress score over rooms x rates (D197)
  double homeostasis = 0.0;  // the lowest parent regulation score over rooms x rates
  std::size_t progressWorstRoom = 0;
  std::size_t homeostasisWorstRoom = 0;
  // Stage 4 (2026-12-15): the parent's survival and the child's, each the MEAN over rooms x rates
  // (Paul 2026-12-15, pair search; D250 pair criterion).
  double parentSurvival = 0.0;
  double childSurvival = 0.0;
  std::size_t parentSurvivalWorstRoom = 0;
  std::size_t childSurvivalWorstRoom = 0;  // the lowest room (for the breakdown)
  std::size_t life1WorstRoom = 0;  // the entry of `rooms` that gave it (the first, on a tie)
  std::size_t life2WorstRoom = 0;
  // The laws, summed over every room and both runs.
  std::uint64_t auditBadTicks = 0;
  std::uint64_t ledgerBadCellTicks = 0;
  std::uint64_t sacByteTicks = 0;
  std::uint64_t ticks = 0;
  double milliseconds = 0.0;  // wall time of the evaluation (every run)
  // A law broke or the fixture leaked in some run (D130 (5)): the search ranks it last. Stage 3
  // has no fixture (its sac bytes are not counted here).
  bool flagged() const { return auditBadTicks > 0 || ledgerBadCellTicks > 0 || sacByteTicks > 0; }
};

// The rooms' runs, gathered into an evaluation (objectives, worst entries, law totals).
void finishStage1(Stage1Evaluation& e);

// One room at one rate: both runs and both scores. `life1Csv` / `life2Csv`: write the raw
// per-cell per-tick series there (empty: do not write). Stage 3: the reproduction run, its
// progress series to `life1Csv` and the parent's cells to `life2Csv`.
Stage1Room evaluateStage1Room(const Genome& genome, const Stage1Params& params,
                              std::uint64_t roomSeed, float entropyRate,
                              const std::string& life1Csv = {}, const std::string& life2Csv = {});
// Every room at every rate in turn on this thread. `csvPrefix` non-empty: write
// <prefix>_room<seed>_e<rate>_life1.csv and _life2.csv for each (entropyRateLabel; stage 3:
// _repro.csv and _parent.csv). Refuses an empty list of rooms or of rates.
Stage1Evaluation evaluateStage1(const Genome& genome, const Stage1Params& params,
                                const std::string& csvPrefix = {});

}  // namespace evolab::harness
