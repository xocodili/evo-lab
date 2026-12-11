#pragma once

// Stage 3 of the seed search (D182, Paul 2026-12-04): reproduction. Seeded from a stage-2 winner
// (e.g. data/genomes/library/stage2-pass1-ind646.v4.json), values only (D167, D178, D190: the
// recipes' values and the program's SET and ADD values; GeneCatalog.hpp, catalogGenes(genome, 3)).
//
// The room: the fed clean room of life 1 (the feed bag at the parent's mouth every tick, still
// water, no sunfall), budding NOT blocked (stages 1-2 forced the bud-site drive to 0; stage 3 must
// not). The program builder is live (D173, D177): the placenta's head builds the bud one
// instruction a tick, birth only at BIRTH, resorption when the placenta runs dry (D146). The child
// is not fed (D151: it must be provisioned to live).
//
// Objectives (NSGA-II, both maximised) over rooms x entropy rates (D130, D135, D152, D153):
//   1. reproductive progress, the MEAN over rooms x rates (D197) of the birth score (D211, Paul
//      2026-12-07; rung 4, LifeObjectives.hpp: ReproRecorder, BirthPlan, rung4Progress): 0.5 x
//      plan progress (how far through the birth plan, in steps: the placenta forming, with the
//      sac's fill as its slope; each build instruction reached; each launch check, the most read
//      true together on one pass; each adult setter executed; BIRTH) + 0.5 x child health (the
//      share of the child horizon the child spends healthy, D198; 0 until a child exists). So
//      there is a slope while births are 0 and inside the launch loop; 1 = the whole plan and a
//      child healthy for the whole horizon (D151). A resorbed bud keeps what its head reached.
//      (Until D211: the stage + fraction / 6; the stages are kept for the reports);
//   2. the parent's homeostasis on the same run, the worst over rooms x rates: the regulation
//      score of its own cells (the bud's placenta and cells excluded; rung1Regulation, D137) over
//      life 1's window (the second half of the run length), so the parent cannot win by budding
//      itself to death. Its alive share is over the whole run length.
//
// Test parameters (not world constants; recorded in state.txt with every search):
//   run length 3 days (5,400 ticks; --ticks-repro); a child born within it is followed for the
//   child horizon (1 day, 1,800 ticks, D151; --child-horizon), so the run lasts until
//   max(run length, birth + horizon) ticks; the parent's cells are scored on the run length only.

#include "harness/CleanRoom.hpp"
#include "harness/LifeObjectives.hpp"
#include "harness/Stage1.hpp"
#include "sim/Genome.hpp"

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace evolab::harness {

struct ReproRun {
  LifeRun run;              // the laws and the parent's cells over the run length
  ReproOutcome outcome;     // objective 1's breakdown (outcome.progress.score)
  RegulationScore parent;   // objective 2 (parent.score)
  std::uint64_t sacByteTicks = 0;  // bytes in sacs summed over ticks (the test, not a leak)
  std::uint64_t ticksRun = 0;      // the ticks run (the run length, or birth + horizon)
  ReproFeedAccount feed;           // how the parent was fed, and what the parent and child ate
};

// One reproduction run of `genome` in room `roomSeed` at `entropyRate` (params.reproTicks,
// params.childHorizonTicks; params.reproFeed: the feed bag on the parent, or the patch-fed room:
// no bag, the stage-2 test-A patch from the parent's pose at spawn and the room seed, one string
// a tick for the whole run). Deterministic. `reproCsv` / `parentCsv`: write the progress series and
// the parent's per-cell series there (empty: do not write).
ReproRun runReproduction(const Genome& genome, const Stage1Params& params, std::uint64_t roomSeed,
                         float entropyRate, const std::string& reproCsv = {},
                         const std::string& parentCsv = {});

// --- The second-generation test (life 4c, Paul 2026-12-09) ---------------------------------------
//
// Can a child reproduce too, given the same fair start? The clean room of stage 3 (budding not
// blocked); the parent wears the feed bag, and so does every child of the parent from its birth
// (the bag feeds every attached live organism); a grandchild is NOT fed (D229: a newborn lives on
// its endowment). Every child and every grandchild is counted, not only the first.
//
// Lineage is read from the sim's own records (D129), never from position: a born organism carries
// `origin == OrganismOrigin::Birth` and `parentOrganismId`, the id its parent wore at the birth.
// A split renames every piece (D129), so each tracked organism is followed by its lineage id (its
// id at birth; CellPopulation::findByLineage follows its root cell) and every id it has worn is
// kept; a newborn whose parentOrganismId is one of them is its child. A piece split off (origin
// Split) or separated from a colony (ColonySeparation) is not a birth and is not counted as one.
//
// The health bar (D229): all four cell types alive 3 days (5,400 ticks) after birth, judged at
// that tick (a child born too late to reach it before the run ends is "pending").
//
// Test parameters (not world constants): run length 60,000 ticks at most; the run stops earlier
// once the parent and every child are dead and every grandchild is dead or judged.

struct SecondGenerationParams {
  std::uint64_t maxTicks = 60000;                     // the cap on the run
  std::uint64_t healthTicks = 3ull * kTicksPerDay;    // D229: the health bar's horizon (5,400)
};

// One organism of the lineage: the parent (generation 0), a child (1), a grandchild (2), later.
struct LineageMember {
  std::uint32_t lineageId = 0;      // its id at birth (findByLineage follows it through splits)
  std::uint32_t parentLineage = 0;  // its parent's lineage id (0 for the seeded parent)
  int generation = 0;
  bool fed = false;                 // wears the feed bag (the parent and the children)
  std::uint64_t birthTick = 0;      // the tick it was born (0 for the seeded parent)
  std::vector<std::uint32_t> ids;   // every id it has worn (D129 splits rename)
  // Its life.
  bool aliveAtEnd = false;
  std::uint64_t deathTick = 0;      // first tick its lineage was gone or dead (0: alive at the end)
  std::uint64_t age = 0;            // at its death, or at the run's end
  bool healthJudged = false;        // reached birthTick + healthTicks within the run
  bool healthy = false;             // all four cell types alive at that tick (D229), its own
                                    // cells only (a bud's placenta and cells are not its own)
  bool healthyCountingBud = false;  // the same reading with a bud's cells counted (as
                                    // ReproRecorder's D198 health reads it; for comparison)
  // The first age at which not all four cell types were alive (or its death, if first), and the
  // types missing then ("M", "A", "P", "C"; "dead": its lineage was gone). 0 / empty: never.
  std::uint64_t lossAge = 0;
  std::string lossTypes;
  // Its own reproduction (the stages of ReproStage, read off its own body each tick).
  ReproStage furthest = ReproStage::None;
  double sacFraction = 0.0;         // its fullest sac's fill / the placenta's price, the most seen
  int buds = 0;                     // placentas formed (buds started)
  int birthsExecuted = 0;           // buds gone with the head on BIRTH (born, colony or unviable)
  int resorbed = 0;                 // buds gone before BIRTH (the placenta ran dry, D146)
  int births = 0;                   // organisms born of it (its children)
  int colonyPieces = 0;             // pieces that left it by colony separation (not births)
  std::uint64_t firstPlacentaTick = 0;
  std::uint64_t firstBirthTick = 0;
  // At the run's end, a bud it still carries (a reading for reports: the head's instruction, its
  // cells built of planned, why it waits, and whether the copy's structure differs from its
  // budding cell's plan); empty with no bud.
  std::string budAtEnd;
  // Tracking between ticks (the buds' placenta node ids and whether each head stood on BIRTH).
  std::vector<std::pair<std::uint32_t, bool>> lastBuds;
};

struct SecondGenerationRun {
  std::uint64_t roomSeed = 0;
  float entropyRate = 0.0f;
  std::uint64_t ticksRun = 0;
  std::vector<LineageMember> members;  // [0] the parent, then every birth in order
  // The ledger law, every tick (as the other life tests).
  std::uint64_t auditTicks = 0;
  std::uint64_t auditBadTicks = 0;
  std::int64_t auditWorst = 0;
  std::uint64_t ledgerBadCellTicks = 0;
  bool seeded = false;  // the site was wet and the parent was built
  // Summaries.
  bool parentAliveAtEnd() const { return !members.empty() && members.front().aliveAtEnd; }
  int count(int generation) const;
  int healthy(int generation) const;   // judged and healthy
  int judged(int generation) const;
  int reached(int generation, ReproStage stage) const;  // furthest >= stage
  int bornAt(int generationAtLeast) const;
};

// One second-generation run of `genome` in room `roomSeed` (terrain params.terrainFor(roomSeed))
// at `entropyRate`. Deterministic.
SecondGenerationRun runSecondGeneration(const Genome& genome, const Stage1Params& params,
                                        std::uint64_t roomSeed, float entropyRate,
                                        const SecondGenerationParams& gen = {});

// One line per room (the summary), and the CSVs: one row per room, one row per organism.
std::string formatSecondGeneration(const SecondGenerationRun& run);
bool writeSecondGenerationRoomsCsv(const std::string& path,
                                   const std::vector<SecondGenerationRun>& runs,
                                   const std::vector<double>& secondsPerRoom = {});
bool writeSecondGenerationLineageCsv(const std::string& path,
                                     const std::vector<SecondGenerationRun>& runs);

}  // namespace evolab::harness
