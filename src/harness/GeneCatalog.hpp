#pragma once

// The gene catalog of the seed search (D106 stage 1): every heritable value of a Genome, walked as
// law 3's census walks it (tests/unit/test_laws.cpp: every struct unpacked by a structured
// binding of its exact field count, so a field added to the Genome does not compile here until
// it is catalogued), each with a stable path, its kind, its copy rule, its seed, a proposed search
// range and whether stage 1 searches it (with a one-line reason).
//
// The catalog writes the draft gene list (data/search/stage1-genes.json, `evo-lab-search
// --write-gene-list`); Paul prunes it; the search reads it back (loadSearchSpace) and moves only
// the genes marked searchable, within their ranges, by its own operators (the search is method,
// D58/D106: not the world's 3% jitter).
//
// Paths: locus[<id>:<type letter>].<field>, register[<t>].expected[own|s<k>] / width /
// drive[s<k>] (sockets in the cell's own count, D98); axon[<src>:<T>><dst>:<T>].<field> (a
// repeat of the same pair gets #2, #3, ...); organism.<field>; fruiting.<...>; morphology.<...>.
//
// Proposed ranges (a draft rule for Paul, search method only): a gene with a copy guard on both
// sides takes the guard ([0, 1] for a drive or a bias, [0, 63] for an expected level); an angle
// takes (-pi, pi]; a multiplicative gene without an upper guard takes [seed / 4, seed x 4]
// (clipped to its guard); an additive gene without guards takes [seed - 1, seed + 1].

#include "sim/Genome.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace evolab::harness {

enum class GeneKind { Float, Bool, Index, Enum, Structure };
// How the world's copy treats it (Genome.cpp, copyGenomeWithEntropy; law 3's rules).
enum class CopyRule { Exact, Scale, Signed, Angle, Level, Drive, Structural };

const char* geneKindName(GeneKind kind);
const char* copyRuleName(CopyRule rule);

struct GeneEntry {
  std::string path;
  GeneKind kind = GeneKind::Float;
  CopyRule rule = CopyRule::Exact;
  float* value = nullptr;  // Float genes: the value in the genome the catalog walked
  std::uint8_t* level = nullptr;  // a valve level (D116): searched as a number, applied rounded
  std::string seedText;    // the seed as text (a float in its shortest exact decimal; a word)
  float lo = 0.0f;         // proposed search range (Float genes)
  float hi = 0.0f;
  bool searchable = false;
  std::string reason;
};

// Every heritable value of `genome` (pointers into it: keep the genome alive and unmoved).
std::vector<GeneEntry> catalogGenes(Genome& genome);

// A world constant that bounds stage 1 and is not a gene (listed so the gene list is complete).
struct WorldConstantEntry {
  std::string name;
  std::string value;
  std::string reason;
};
// At the world's entropy rate (D138): the entropy-priced entries are its values.
std::vector<WorldConstantEntry> stage1WorldConstants(float entropyRate);

// The draft gene list as JSON ("evolab.search-genes/1").
std::string geneListToJson(const std::vector<GeneEntry>& genes, const std::string& seedGenomePath,
                           const std::string& note, float entropyRate);

// --- The search space read back from a gene list -------------------------------------------

struct SearchGene {
  std::string path;
  float seed = 0.0f;  // the seed genome's value (from the genome, not the file)
  float lo = 0.0f;
  float hi = 0.0f;
};
struct SearchSpace {
  std::vector<SearchGene> genes;
  int listedGenes = 0;      // entries in the file
  int seedMismatches = 0;   // searchable entries whose file seed differs from the seed genome's
  std::vector<std::string> missingFromFile;  // catalog paths the file does not list
};

// Read a gene list against a seed genome: every entry's path must be one of the seed's catalog
// paths, and every searchable entry a Float gene with a finite range lo <= hi that holds the
// seed's value. False (and `error`) otherwise.
bool loadSearchSpace(const std::string& path, const Genome& seed, SearchSpace& out,
                     std::string* error = nullptr);
bool searchSpaceFromJson(const std::string& text, const Genome& seed, SearchSpace& out,
                         std::string* error = nullptr);

// The seed genome with the searchable genes set to `values` (one per SearchSpace gene, clamped
// to their ranges). False if the genome no longer has one of the paths.
bool applyGenes(const Genome& seed, const SearchSpace& space, const std::vector<float>& values,
                Genome& out, std::string* error = nullptr);
// The values of the searchable genes in `genome`.
std::vector<float> readGenes(const Genome& genome, const SearchSpace& space);

}  // namespace evolab::harness
