#pragma once

// A founder set (2026-12-11): a named list of genome files a world's gen 0 is drawn from. Each
// spawn position takes one member drawn uniformly at random (CellPopulation::seedGenomePool), so
// gen 0 is the set's genomes in random proportions, not one genome copied everywhere.
//
// File format (JSON, data/genomes/founders/):
//   { "name": "...", "note": "...", "members": ["../library/a.json", "/abs/b.json", ...] }
// A relative member path is relative to the founder set file's own folder; an absolute path is
// used as it is.

#include "sim/Genome.hpp"

#include <cstddef>
#include <string>
#include <vector>

namespace evolab {
class BarrenWorld;
class CellPopulation;
}  // namespace evolab

namespace evolab::harness {

struct FounderSet {
  std::string path;                      // the founder set file as given
  std::string name;
  std::string note;
  std::vector<std::string> memberPaths;  // each member's file, resolved
  std::vector<Genome> members;           // loaded, in file order
};

// Load a founder set file and every member genome (loadGenomeFile). False, with `error` naming the
// bad file, if the set cannot be read or parsed, has no members, or any member fails to load.
bool loadFounderSetFile(const std::string& path, FounderSet& out, std::string* error = nullptr);

struct FounderSeeding {
  std::vector<std::size_t> memberOf;  // each seeded organism's member index, in organisms() order
  std::vector<int> perMember;         // organisms seeded from each member, in member order
};

// Seed `cells` (cleared first) with `count` organisms from the set: seedGenomePool's sites, draws
// and pick stream (forked from the world seed, so the same seed and set give the same members at
// the same positions).
FounderSeeding seedFounders(CellPopulation& cells, const BarrenWorld& world, float cellSize,
                            float heightScale, int count, const FounderSet& set);

}  // namespace evolab::harness
