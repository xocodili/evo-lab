#pragma once

// The stage-1 seed search (D106; D61 NSGA-II): the seed genome's searchable genes (the gene list,
// GeneCatalog.hpp) moved by NSGA-II's own operators within their ranges; two objectives, the
// life-1 and life-2 scores (Stage1.hpp), both maximised; budding blocked by the bud-off fixture.
// Stage 2 (D158; Paul 2026-12-02): three objectives, the share of the patch eaten, the share of
// the gap closed and life 2 (Stage2.hpp), the first two never blended.
// Stage 3 (D182, 2026-12-04): two objectives, the graded reproductive progress and the parent's
// homeostasis on the same run (Stage3.hpp), budding on; values only (the recipes' values and the
// program's SET and ADD values, D190; the program's structure is architecture, D178).
// Every evaluation is a fresh, deterministic clean-room run of its own genome (the same spawn
// seed for every individual: common random numbers, so a score is a function of the genome); the
// evaluations of a generation run in parallel on std::thread. The rooms (D135) are resolved once
// per search: Stage1Params::roomSeeds if given, else room 42 plus roomCount - 1 drawn from the
// search's seed (drawRoomSeeds). Every room runs at each entropy rate (D152, D153: by default the
// world's rate and twice it; Stage1Params::entropyRates) and each objective is the worst over rooms x
// rates (D137's trend score). Rooms and rates are recorded in state.txt (room_seeds,
// entropy_rates, score_rule) and name the per-room CSV columns (s<seed>_e<rate>_...), and a resume
// must give the same rooms and rates.
// Fresh rooms (D226, 2026-12-09; SearchOptions::freshRooms, evo-lab-search --fresh-rooms N): a
// room's world seed fixes every die of the run, the copy errors of a bud among them, so a search on
// fixed rooms replays the same dice every generation. With fresh rooms each generation, gen 0
// included, draws N new rooms (drawFreshRoomSeeds: engine::core::random::freshSeed, from the full
// 32-bit range, distinct), and the whole population selection compares is scored on them alone:
// the carried parents are re-evaluated on the generation's rooms (and re-ranked on those scores
// before the mating tournaments), then the children; no individual keeps a score from earlier
// rooms. Each generation's rooms are recorded in its state.txt (room_seeds), its log line and its
// CSV columns (which name the rooms), so any evaluation replays with --measure --rooms <recorded>.
// state.txt records fresh_rooms N (0 for a fixed-room search) and a resume must match it; a
// fresh-rooms resume does not compare rooms (it draws new ones for the next generation). The
// search's seed still drives variation (gen-0 variants, crossover, mutation).
//
// Output, per generation g, in <out>/gen-<gggg>/:
//   evaluated.csv   every individual evaluated in the generation (gen 0: the first population;
//                   later: the offspring, after the re-scored parents with fresh rooms): ids, parents, rank and crowding (in the pool it was
//                   selected from, blank if it did not survive), the flag, both objectives, every
//                   searchable gene, the room that gave each objective, and per room both scores,
//                   the per-cell breakdown of both rungs and the laws;
//   population.csv  the population after selection (same columns): the --resume file;
//   front.csv       its first front (rank 0);
//   front/ind-<id>.json  each front genome (GenomeIO);
//   state.txt       the generation, the next individual id and the search's settings (for
//                   --resume), the seed pool among them (D214).

#include "harness/GeneCatalog.hpp"
#include "harness/Nsga2.hpp"
#include "harness/Stage1.hpp"
#include "sim/Genome.hpp"

#include <cstdint>
#include <iosfwd>
#include <string>
#include <utility>
#include <vector>

namespace evolab::harness {

// D214 (2026-12-08): a seed-pool genome (--seed-pool): its path as given and the genome loaded.
struct SeedPoolGenome {
  std::string path;
  Genome genome;
};

struct SearchOptions {
  int population = 32;
  int generations = 10;  // offspring generations after the first population (gen 0)
  int threads = 1;
  std::uint64_t seed = 1;  // the search's own random stream
  std::string outDir = "search-out";
  std::string resumeDir;   // a gen-<gggg> directory to continue from (empty: start fresh)
  // D214: the seed pool. A fresh search's first population is the seed, then one member per pool
  // genome (transplantGenes: the seed's architecture carrying the pool genome's values of the
  // searched genes), then the usual variations of the seed. Recorded in state.txt (seed_pool:
  // each path and its genome's hash), so a resume must give the same pool.
  std::vector<SeedPoolGenome> seedPool;
  // D226: rooms drawn fresh each generation (0: the fixed rooms of D135, stage1.roomSeeds or
  // drawn from `seed`). With N > 0, stage1.roomSeeds must be empty.
  int freshRooms = 0;
  Stage1Params stage1{};
  nsga2::Params nsga{};
  std::ostream* log = nullptr;
};

// Run the search. False (and `error`) on a failure to read or write its files.
bool runSeedSearch(const Genome& seed, const SearchSpace& space, const SearchOptions& options,
                   std::string* error = nullptr);

// The search's variation of one individual (Paul 2026-12-02: the search tunes values only, never
// architecture): `out` = `parent` (an individual of the search, so the seed's architecture) with
// `genes` (NSGA-II's crossover and mutation of the searched genes) set onto it (applyGenesOnto:
// levels rounded, D202 step 5's axon layouts repaired to <= 32 bits against the parent's);
// `genes` is read back as applied. No structural operator and, since D202 step 5, no bit-flip
// operator (the expected and care levels are numeric genes). The child's architecture is then
// checked against `seedArchitecture` (architectureText of the seed): asserted in a debug build;
// false (and `error`) in any build.
bool varyIndividual(const Genome& parent, const SearchSpace& space, std::vector<float>& genes,
                    const std::string& seedArchitecture, Genome& out,
                    std::string* error = nullptr);

// D226: `count` distinct room seeds, each from the full 32-bit range 0..2^32-1 (the high half of
// engine::core::random::freshSeed()), different on every call. For the search only.
std::vector<std::uint64_t> drawFreshRoomSeeds(int count);

// Stage 4 (2026-12-15, D250: having a child is not fatal): one survival run of `genome` in room
// `roomSeed` at `entropyRate`. The clean room of stage 3 (budding not blocked), the parent wearing
// the feed bag on params.life2Schedule (life 2's intermittent feed: no vents, supply 0); the
// child is not fed. "Alive" counts live cells, never the alive flag: a body found by its lineage
// with at least one live cell of its own (a bud's placenta and cells excluded, nodeInBud).
// D250 (Paul 2026-12-15, the pair criterion): a parent with no child scores 0 on both. Each child
// of the parent born within params.reproTicks (at B, from a bud first carried at S) makes a pair:
//   parent survival: the share of S .. B + H (H = params.childHorizonTicks) the parent is alive;
//   child survival: the share of B + 1 .. B + H the child is alive.
// Several children: the pair with the highest parent + child sum (the earliest on a tie).
// The run lasts reproTicks, longer while a child's horizon is open (a birth at reproTicks still gets
// its full H), and stops early once nothing can change (the parent with no live cell and no bud,
// no child within its horizon with a live cell).
// `traceCsv` non-empty: a row every `traceEvery` ticks (the parent's and child's live cells).
// `repro`: if given, the stage-3 recorder's outcome of the same run (reports).
SurvivalOutcome runSurvival(const Genome& genome, const Stage1Params& params,
                            std::uint64_t roomSeed, float entropyRate,
                            Stage1Room* lawsOut = nullptr, ReproOutcome* repro = nullptr,
                            const std::string& traceCsv = {}, int traceEvery = 25);
// Stage 4's objectives over an evaluation's rooms (both the mean; Paul 2026-12-15).
void finishSurvival(Stage1Evaluation& e);

// Evaluate a batch of genomes on `threads` threads (results in input order; every room of every
// genome is one job).
std::vector<Stage1Evaluation> evaluateBatch(const std::vector<Genome>& genomes,
                                            const Stage1Params& params, int threads);

// The settings a search records in state.txt and a resume must match (key, value; in order).
std::vector<std::pair<std::string, std::string>> searchSettings(const Genome& seed,
                                                                const SearchSpace& space,
                                                                const SearchOptions& options);

}  // namespace evolab::harness
