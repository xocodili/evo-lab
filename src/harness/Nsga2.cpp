#include "harness/Nsga2.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numeric>

namespace evolab::harness::nsga2 {

std::uint64_t generationSeed(std::uint64_t searchSeed, int generation) {
  // SplitMix64 of (seed, generation).
  std::uint64_t z = searchSeed + 0x9E3779B97F4A7C15ULL * (static_cast<std::uint64_t>(generation) + 1);
  z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
  z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
  return z ^ (z >> 31);
}

bool dominates(const std::vector<double>& a, const std::vector<double>& b) {
  bool better = false;
  for (std::size_t k = 0; k < a.size() && k < b.size(); ++k) {
    if (a[k] < b[k]) {
      return false;
    }
    better = better || a[k] > b[k];
  }
  return better;
}

std::vector<std::vector<std::size_t>> nonDominatedSort(
    const std::vector<std::vector<double>>& f) {
  const std::size_t n = f.size();
  std::vector<std::vector<std::size_t>> dominated(n);
  std::vector<int> count(n, 0);
  std::vector<std::vector<std::size_t>> fronts(1);
  for (std::size_t p = 0; p < n; ++p) {
    for (std::size_t q = 0; q < n; ++q) {
      if (p == q) {
        continue;
      }
      if (dominates(f[p], f[q])) {
        dominated[p].push_back(q);
      } else if (dominates(f[q], f[p])) {
        ++count[p];
      }
    }
    if (count[p] == 0) {
      fronts[0].push_back(p);
    }
  }
  std::size_t i = 0;
  while (i < fronts.size() && !fronts[i].empty()) {
    std::vector<std::size_t> next;
    for (const std::size_t p : fronts[i]) {
      for (const std::size_t q : dominated[p]) {
        if (--count[q] == 0) {
          next.push_back(q);
        }
      }
    }
    std::sort(next.begin(), next.end());
    if (next.empty()) {
      break;
    }
    fronts.push_back(std::move(next));
    ++i;
  }
  if (fronts.size() == 1 && fronts[0].empty()) {
    fronts.clear();
  }
  return fronts;
}

std::vector<double> crowdingDistances(const std::vector<std::vector<double>>& f,
                                      const std::vector<std::size_t>& front) {
  const std::size_t m = front.size();
  std::vector<double> d(m, 0.0);
  if (m == 0) {
    return d;
  }
  const double inf = std::numeric_limits<double>::infinity();
  if (m <= 2) {
    std::fill(d.begin(), d.end(), inf);
    return d;
  }
  const std::size_t objectives = f[front[0]].size();
  std::vector<std::size_t> order(m);
  for (std::size_t k = 0; k < objectives; ++k) {
    std::iota(order.begin(), order.end(), 0);
    std::stable_sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) {
      return f[front[a]][k] < f[front[b]][k];
    });
    const double lo = f[front[order.front()]][k];
    const double hi = f[front[order.back()]][k];
    d[order.front()] = inf;
    d[order.back()] = inf;
    if (hi <= lo) {
      continue;
    }
    for (std::size_t j = 1; j + 1 < m; ++j) {
      d[order[j]] += (f[front[order[j + 1]]][k] - f[front[order[j - 1]]][k]) / (hi - lo);
    }
  }
  return d;
}

void rankAndCrowd(std::vector<Individual>& pool) {
  int rank = 0;
  for (const bool flagged : {false, true}) {
    std::vector<std::size_t> members;
    std::vector<std::vector<double>> f;
    for (std::size_t i = 0; i < pool.size(); ++i) {
      if (pool[i].flagged == flagged) {
        members.push_back(i);
        f.push_back(pool[i].objectives);
      }
    }
    const auto fronts = nonDominatedSort(f);
    for (const std::vector<std::size_t>& front : fronts) {
      const std::vector<double> d = crowdingDistances(f, front);
      for (std::size_t j = 0; j < front.size(); ++j) {
        pool[members[front[j]]].rank = rank;
        pool[members[front[j]]].crowding = d[j];
      }
      ++rank;
    }
  }
}

namespace {

bool better(const Individual& a, const Individual& b) {
  if (a.rank != b.rank) {
    return a.rank < b.rank;
  }
  return a.crowding > b.crowding;
}

const Individual& tournament(const std::vector<Individual>& parents, Rng& rng) {
  const Individual& a = parents[rng.below(parents.size())];
  const Individual& b = parents[rng.below(parents.size())];
  return better(b, a) ? b : a;
}

void sbx(float& c1, float& c2, float lo, float hi, double eta, Rng& rng) {
  const double x1 = std::min(c1, c2);
  const double x2 = std::max(c1, c2);
  if (hi <= lo || x2 - x1 <= 1.0e-14) {
    return;
  }
  const double u = rng.uniform();
  const auto child = [&](double beta) {
    const double alpha = 2.0 - std::pow(beta, -(eta + 1.0));
    return u <= 1.0 / alpha ? std::pow(u * alpha, 1.0 / (eta + 1.0))
                            : std::pow(1.0 / (2.0 - u * alpha), 1.0 / (eta + 1.0));
  };
  const double betaLo = 1.0 + 2.0 * (x1 - lo) / (x2 - x1);
  const double betaHi = 1.0 + 2.0 * (hi - x2) / (x2 - x1);
  double y1 = 0.5 * ((x1 + x2) - child(betaLo) * (x2 - x1));
  double y2 = 0.5 * ((x1 + x2) + child(betaHi) * (x2 - x1));
  y1 = std::clamp(y1, static_cast<double>(lo), static_cast<double>(hi));
  y2 = std::clamp(y2, static_cast<double>(lo), static_cast<double>(hi));
  if (rng.uniform() < 0.5) {
    std::swap(y1, y2);
  }
  c1 = static_cast<float>(y1);
  c2 = static_cast<float>(y2);
}

void polynomialMutation(float& x, float lo, float hi, double eta, Rng& rng) {
  if (hi <= lo) {
    return;
  }
  const double y = x;
  const double span = static_cast<double>(hi) - static_cast<double>(lo);
  const double d1 = (y - lo) / span;
  const double d2 = (hi - y) / span;
  const double u = rng.uniform();
  const double power = 1.0 / (eta + 1.0);
  double dq = 0.0;
  if (u < 0.5) {
    const double v = 2.0 * u + (1.0 - 2.0 * u) * std::pow(1.0 - d1, eta + 1.0);
    dq = std::pow(v, power) - 1.0;
  } else {
    const double v = 2.0 * (1.0 - u) + 2.0 * (u - 0.5) * std::pow(1.0 - d2, eta + 1.0);
    dq = 1.0 - std::pow(v, power);
  }
  x = static_cast<float>(std::clamp(y + dq * span, static_cast<double>(lo),
                                    static_cast<double>(hi)));
}

}  // namespace

std::vector<Individual> selectSurvivors(std::vector<Individual> pool, std::size_t count) {
  rankAndCrowd(pool);
  std::stable_sort(pool.begin(), pool.end(), better);
  if (pool.size() > count) {
    pool.resize(count);
  }
  rankAndCrowd(pool);
  return pool;
}

std::vector<Individual> makeOffspring(const std::vector<Individual>& parents,
                                      const Bounds& bounds, const Params& params,
                                      std::size_t count, int generation, std::uint64_t& nextId,
                                      Rng& rng) {
  std::vector<Individual> children;
  if (parents.empty()) {
    return children;
  }
  const std::size_t n = bounds.lo.size();
  const double pm =
      params.mutationProbability >= 0.0 ? params.mutationProbability
                                        : (n > 0 ? 1.0 / static_cast<double>(n) : 0.0);
  while (children.size() < count) {
    const Individual& a = tournament(parents, rng);
    const Individual& b = tournament(parents, rng);
    Individual c1;
    Individual c2;
    c1.genes = a.genes;
    c2.genes = b.genes;
    if (rng.uniform() < params.crossoverProbability) {
      for (std::size_t g = 0; g < n; ++g) {
        if (rng.uniform() < 0.5) {
          sbx(c1.genes[g], c2.genes[g], bounds.lo[g], bounds.hi[g], params.etaCrossover, rng);
        }
      }
    }
    for (Individual* c : {&c1, &c2}) {
      for (std::size_t g = 0; g < n; ++g) {
        if (rng.uniform() < pm) {
          polynomialMutation(c->genes[g], bounds.lo[g], bounds.hi[g], params.etaMutation, rng);
        }
      }
      c->parentA = a.id;
      c->parentB = b.id;
      c->born = generation;
    }
    c1.id = nextId++;
    children.push_back(std::move(c1));
    if (children.size() < count) {
      c2.id = nextId++;
      children.push_back(std::move(c2));
    }
  }
  return children;
}

std::vector<Individual> firstPopulation(const std::vector<float>& seed, const Bounds& bounds,
                                        const Params& params, std::size_t count,
                                        std::uint64_t& nextId, Rng& rng) {
  std::vector<Individual> population;
  for (std::size_t i = 0; i < count; ++i) {
    Individual x;
    x.id = nextId++;
    x.genes = seed;
    if (i > 0) {
      for (std::size_t g = 0; g < x.genes.size(); ++g) {
        polynomialMutation(x.genes[g], bounds.lo[g], bounds.hi[g], params.etaMutation, rng);
      }
    }
    population.push_back(std::move(x));
  }
  return population;
}

}  // namespace evolab::harness::nsga2
