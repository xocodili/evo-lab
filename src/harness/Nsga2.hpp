#pragma once

// NSGA-II (Deb, Pratap, Agarwal & Meyarivan 2002) over real-valued genes in boxes, every
// objective maximised: fast non-dominated sorting, crowding distance, binary tournament on
// (rank, crowding), simulated binary crossover and polynomial mutation within the gene ranges.
// Pure search method (D58, D106): it knows nothing of the simulation.
//
// Randomness: a portable stream (std::mt19937_64, fully specified by the standard, with its own
// uniform draw; no std:: distributions, whose output differs between standard libraries), so a
// search gives the same individuals with MinGW, GCC and MSVC.

#include <cstdint>
#include <random>
#include <vector>

namespace evolab::harness::nsga2 {

struct Rng {
  explicit Rng(std::uint64_t seed) : engine(seed) {}
  std::mt19937_64 engine;
  double uniform() { return static_cast<double>(engine() >> 11) * (1.0 / 9007199254740992.0); }
  std::size_t below(std::size_t n) { return static_cast<std::size_t>(uniform() * n) % n; }
};
// A stream for one generation of one search (so a resumed search draws what an uninterrupted one
// would).
std::uint64_t generationSeed(std::uint64_t searchSeed, int generation);

struct Bounds {
  std::vector<float> lo;
  std::vector<float> hi;
};

struct Params {
  double crossoverProbability = 0.9;  // per pair
  double etaCrossover = 15.0;         // SBX distribution index
  double etaMutation = 20.0;          // polynomial mutation distribution index
  double mutationProbability = -1.0;  // per gene; < 0: 1 / (number of genes)
};

struct Individual {
  std::uint64_t id = 0;
  std::uint64_t parentA = 0;  // 0: none (the seed, or the first population)
  std::uint64_t parentB = 0;
  int born = 0;               // the generation it was made in
  std::vector<float> genes;
  std::vector<double> objectives;  // maximised
  // Its evaluation broke a law or leaked the fixture (D130 (5)): ranked after every individual
  // that is not flagged, whatever its objectives (Deb's constrained domination, with one
  // constraint that holds or does not).
  bool flagged = false;
  int rank = 0;                    // 0 = the first front
  double crowding = 0.0;
};

// True if a dominates b (every objective >= and one >, all maximised).
bool dominates(const std::vector<double>& a, const std::vector<double>& b);
// The fronts, as indices into `objectives`, best first.
std::vector<std::vector<std::size_t>> nonDominatedSort(
    const std::vector<std::vector<double>>& objectives);
// The crowding distance of each member of one front (infinite at the extremes).
std::vector<double> crowdingDistances(const std::vector<std::vector<double>>& objectives,
                                      const std::vector<std::size_t>& front);
// Set rank and crowding on every individual of `pool`: the fronts of the individuals that are not
// flagged first, then the fronts of the flagged ones (ranks after the last unflagged front).
void rankAndCrowd(std::vector<Individual>& pool);
// The best `count` of `pool` by (rank, crowding), ranked and crowded among themselves first
// (environmental selection).
std::vector<Individual> selectSurvivors(std::vector<Individual> pool, std::size_t count);
// `count` offspring of `parents` (ranked): binary tournaments, SBX, polynomial mutation, each
// gene kept in its bounds and rounded to a float. Ids from `nextId` (advanced).
std::vector<Individual> makeOffspring(const std::vector<Individual>& parents,
                                      const Bounds& bounds, const Params& params,
                                      std::size_t count, int generation, std::uint64_t& nextId,
                                      Rng& rng);
// A first population: the seed itself, then `count - 1` copies of it, each with every gene moved
// by polynomial mutation (probability 1 per gene) within its bounds.
std::vector<Individual> firstPopulation(const std::vector<float>& seed, const Bounds& bounds,
                                        const Params& params, std::size_t count,
                                        std::uint64_t& nextId, Rng& rng);

}  // namespace evolab::harness::nsga2
