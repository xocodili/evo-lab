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
// Objectives (NSGA-II, both maximised), each the worst over rooms x entropy rates (D130, D135,
// D152, D153), as stages 1-2:
//   1. reproductive progress (rung 4, LifeObjectives.hpp: ReproRecorder, rung4Progress), graded so
//      there is a slope while births are 0: 0 no sac; the sac's fill toward the placenta's price;
//      the placenta formed; the share of the plan's cells grown (one GROW per locus) with the
//      placenta's provision of the next GROW; the launch with every cell; BIRTH reached;
//      a viable child born (D30); 1 = that child alive at the horizon after its birth (D151). A
//      child that dies before the horizon scores as a birth without survival (5/6, below 1); a
//      resorbed bud scores what its placenta reached (below BIRTH);
//   2. the parent's homeostasis on the same run: the regulation score of its own cells (the bud's
//      placenta and cells excluded; rung1Regulation, D137) over life 1's window (the second half
//      of the run length), so the parent cannot win by budding itself to death. Its alive share
//      is over the whole run length.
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
