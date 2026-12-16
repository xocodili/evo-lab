// evo-lab-passage-mutate (2026-12-16, passage brief): the seed search's own variation, reused as a
// library on single parents, for the serial-passage driver. A tool only: no sim behaviour changes.
//
//   evo-lab-passage-mutate mutate --genes LIST --list-seed GENOME --jobs FILE --log CSV
//       FILE: one job a line, "parent.json out.json rngSeed". Each child = the parent with the
//       searched genes of LIST moved by NSGA-II's polynomial mutation (nsga2::makeOffspring with
//       one parent and crossover probability 0: default eta_m 20 and per-gene probability
//       1 / genes), applied as the search applies values (varyIndividual: clamped, levels rounded,
//       axon layouts repaired, 6 decimals) and architecture-checked against the parent. A draw
//       that changes no applied gene is redrawn (a mutant, never a clone). Each gene's range is
//       LIST's, widened to hold the parent's own value (LIST's ranges are drawn around its seed
//       genome; a parent outside one would otherwise be pulled into it).
//   evo-lab-passage-mutate read --genes LIST --list-seed GENOME --list FILE --csv OUT
//       FILE: one genome path a line. OUT: path, then every searched gene's value.

#include "harness/GeneCatalog.hpp"
#include "harness/Nsga2.hpp"
#include "harness/SeedSearch.hpp"
#include "sim/Genome.hpp"
#include "sim/GenomeIO.hpp"
#include "sim/WorldConstants.hpp"

#include <algorithm>
#include <cstdio>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

using namespace evolab;
using namespace evolab::harness;

namespace {

std::string arg(int argc, char** argv, const std::string& name) {
  for (int i = 2; i + 1 < argc; ++i) {
    if (name == argv[i]) {
      return argv[i + 1];
    }
  }
  return {};
}

// The space a genome is varied and read in: the list's (when the genome has every listed path);
// else (a child whose bud copy changed its architecture) the genome's own stage-3 catalog
// (catalogGenes + geneListToJson, the search's --write-gene-list draft): a path the list searches
// takes the list's range, a path the list's seed has but the list does not search is left out, a
// path new to this genome takes the draft's range and flag. `own` = true in the fallback.
bool spaceFor(const Genome& genome, const SearchSpace& list,
              const std::unordered_set<std::string>& listSeedPaths, SearchSpace& out, bool& own,
              std::string* error) {
  own = false;
  try {
    (void)readGenes(genome, list);
    out = list;
    return true;
  } catch (const std::exception&) {
  }
  own = true;
  Genome copy = genome;
  const std::string json =
      geneListToJson(catalogGenes(copy, 3), "self", "passage fallback", kEntropyRate, 3);
  SearchSpace draft;
  if (!searchSpaceFromJson(json, genome, draft, error)) {
    return false;
  }
  std::unordered_map<std::string, const SearchGene*> listed;
  for (const SearchGene& g : list.genes) {
    listed[g.path] = &g;
  }
  out = draft;
  out.genes.clear();
  for (const SearchGene& g : draft.genes) {
    const auto it = listed.find(g.path);
    if (it != listed.end()) {
      SearchGene x = g;
      x.lo = it->second->lo;
      x.hi = it->second->hi;
      out.genes.push_back(x);
    } else if (!listSeedPaths.count(g.path)) {
      out.genes.push_back(g);
    }
  }
  return true;
}

}  // namespace

int main(int argc, char** argv) {
  if (argc < 2) {
    std::cerr << "usage: evo-lab-passage-mutate mutate|read ...\n";
    return 2;
  }
  const std::string mode = argv[1];
  const std::string genesPath = arg(argc, argv, "--genes");
  const std::string listSeedPath = arg(argc, argv, "--list-seed");
  Genome listSeed;
  std::string error;
  if (!loadGenomeFile(listSeedPath, listSeed, &error)) {
    std::cerr << "list seed: " << error << "\n";
    return 2;
  }
  SearchSpace space;
  if (!loadSearchSpace(genesPath, listSeed, space, &error)) {
    std::cerr << "gene list: " << error << "\n";
    return 2;
  }
  std::unordered_set<std::string> listSeedPaths;
  {
    Genome copy = listSeed;
    for (const GeneEntry& e : catalogGenes(copy, 3)) {
      listSeedPaths.insert(e.path);
    }
  }

  if (mode == "read") {
    std::ifstream in(arg(argc, argv, "--list"));
    std::ofstream out(arg(argc, argv, "--csv"), std::ios::trunc);
    out << "path";  // then the list's searched genes (blank: the genome lacks it)
    for (const SearchGene& g : space.genes) {
      out << ",\"" << g.path << "\"";
    }
    out << "\n";
    std::string line;
    while (std::getline(in, line)) {
      if (line.empty()) continue;
      Genome g;
      if (!loadGenomeFile(line, g, &error)) {
        std::cerr << line << ": " << error << "\n";
        return 3;
      }
      SearchSpace sp;
      bool own = false;
      if (!spaceFor(g, space, listSeedPaths, sp, own, &error)) {
        std::cerr << line << ": " << error << "\n";
        return 3;
      }
      const std::vector<float> v = readGenes(g, sp);
      std::unordered_map<std::string, float> byPath;
      for (std::size_t i = 0; i < sp.genes.size(); ++i) {
        byPath[sp.genes[i].path] = v[i];
      }
      out << line;
      char buf[40];
      for (const SearchGene& lg : space.genes) {
        const auto it = byPath.find(lg.path);
        if (it == byPath.end()) {
          out << ",";  // the genome has no such gene (its architecture changed)
          continue;
        }
        std::snprintf(buf, sizeof buf, ",%.9g", static_cast<double>(it->second));
        out << buf;
      }
      out << "\n";
    }
    return 0;
  }

  if (mode != "mutate") {
    std::cerr << "unknown mode " << mode << "\n";
    return 2;
  }
  std::ifstream jobs(arg(argc, argv, "--jobs"));
  std::ofstream log(arg(argc, argv, "--log"), std::ios::trunc);
  log << "parent,child,rng_seed,draws,genes_changed,widened,own_space,space_genes,changed_paths\n";
  std::string line;
  int done = 0;
  while (std::getline(jobs, line)) {
    if (line.empty()) continue;
    std::istringstream ss(line);
    std::string parentPath, outPath;
    unsigned long long rngSeed = 0;
    ss >> parentPath >> outPath >> rngSeed;
    Genome parent;
    if (!loadGenomeFile(parentPath, parent, &error)) {
      std::cerr << parentPath << ": " << error << "\n";
      return 3;
    }
    SearchSpace local;
    bool own = false;
    if (!spaceFor(parent, space, listSeedPaths, local, own, &error)) {
      std::cerr << parentPath << ": " << error << "\n";
      return 3;
    }
    const std::vector<float> pg = readGenes(parent, local);
    // The ranges, widened to hold the parent's value.
    nsga2::Bounds bounds;
    int widened = 0;
    for (std::size_t i = 0; i < local.genes.size(); ++i) {
      SearchGene& g = local.genes[i];
      if (pg[i] < g.lo || pg[i] > g.hi) ++widened;
      g.lo = std::min(g.lo, pg[i]);
      g.hi = std::max(g.hi, pg[i]);
      bounds.lo.push_back(g.lo);
      bounds.hi.push_back(g.hi);
    }
    const std::string arch = architectureText(parent);
    nsga2::Params params;  // defaults: eta_m 20, p_mut 1 / genes
    params.crossoverProbability = 0.0;
    nsga2::Rng rng(rngSeed);
    nsga2::Individual p;
    p.id = 1;
    p.genes = pg;
    std::vector<nsga2::Individual> parents{p};
    Genome child;
    std::vector<float> cg;
    int draws = 0, changed = 0;
    std::string paths;
    while (draws < 1000) {
      ++draws;
      std::uint64_t nextId = 2;
      std::vector<nsga2::Individual> kids =
          nsga2::makeOffspring(parents, bounds, params, 1, 1, nextId, rng);
      cg = kids.front().genes;
      if (!varyIndividual(parent, local, cg, arch, child, &error)) {
        std::cerr << parentPath << ": " << error << "\n";
        return 3;
      }
      changed = 0;
      paths.clear();
      for (std::size_t i = 0; i < cg.size(); ++i) {
        if (cg[i] != pg[i]) {
          ++changed;
          paths += (paths.empty() ? "" : ";") + local.genes[i].path;
        }
      }
      if (changed > 0) break;
    }
    if (changed == 0) {
      std::cerr << parentPath << ": no mutant in 1000 draws\n";
      return 3;
    }
    if (!saveGenomeFile(outPath, child, "passage mutant of " + parentPath, &error)) {
      std::cerr << outPath << ": " << error << "\n";
      return 3;
    }
    log << parentPath << ',' << outPath << ',' << rngSeed << ',' << draws << ',' << changed << ','
        << widened << ',' << (own ? 1 : 0) << ',' << local.genes.size() << ",\"" << paths << "\"\n";
    ++done;
  }
  std::cout << "mutants " << done << "\n";
  return 0;
}
