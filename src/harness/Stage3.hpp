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

namespace evolab::harness {

struct ReproRun {
  LifeRun run;              // the laws and the parent's cells over the run length
  ReproOutcome outcome;     // objective 1's breakdown (outcome.progress.score)
  RegulationScore parent;   // objective 2 (parent.score)
  std::uint64_t sacByteTicks = 0;  // bytes in sacs summed over ticks (the test, not a leak)
  std::uint64_t ticksRun = 0;      // the ticks run (the run length, or birth + horizon)
};

// One reproduction run of `genome` in room `roomSeed` at `entropyRate` (params.reproTicks,
// params.childHorizonTicks). Deterministic. `reproCsv` / `parentCsv`: write the progress series and
// the parent's per-cell series there (empty: do not write).
ReproRun runReproduction(const Genome& genome, const Stage1Params& params, std::uint64_t roomSeed,
                         float entropyRate, const std::string& reproCsv = {},
                         const std::string& parentCsv = {});

}  // namespace evolab::harness
