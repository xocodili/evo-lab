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
// Paths: locus[<id>:<type letter>].<field>, register[<t>].pattern[own|s<k>] / care[own|s<k>] /
// drive[s<k>], senseThreshold[fill|taste|touch|acting|solid|light] (sockets in the cell's own count, D98); axon[<src>:<T>><dst>:<T>].<field> (a
// repeat of the same pair gets #2, #3, ...); organism.<field>; fruiting.<...>; morphology.<...>.
//
// Proposed ranges (a draft rule for Paul, search method only): a gene with a copy guard on both
// sides takes the guard ([0, 1] for a drive or a bias, [0, 63] for an expected level); an angle
// takes (-pi, pi]; a multiplicative gene without an upper guard takes [seed / 4, seed x 4]
// (clipped to its guard); an additive gene without guards takes [seed - 1, seed + 1].

#include "sim/Genome.hpp"

#include <cstdint>
#include <set>
#include <string>
#include <vector>

namespace evolab::harness {

enum class GeneKind { Float, Bool, Index, Enum, Structure, Bits };
// How the world's copy treats it (Genome.cpp, copyGenomeWithEntropy; law 3's rules).
enum class CopyRule { Exact, Scale, Signed, Angle, Level, Drive, Structural, BitFlip };

const char* geneKindName(GeneKind kind);
const char* copyRuleName(CopyRule rule);

struct GeneEntry {
  std::string path;
  GeneKind kind = GeneKind::Float;
  CopyRule rule = CopyRule::Exact;
  float* value = nullptr;  // Float genes: the value in the genome the catalog walked
  std::uint8_t* level = nullptr;  // a valve level (D116): searched as a number, applied rounded
  // D165: a 6-bit register the search's bit-flip operator moves (a template's pattern or care
  // mask: kind Bits). A sense threshold is a level (a Float gene with `level`), searched by the
  // numeric operator only (Paul 2026-12-02: no bit flips on a threshold).
  std::uint8_t* bits = nullptr;
  // A real-stored gene the world reads as an integer (D190: the value argument of a SET or ADD on
  // an integer gene, a drive or a threshold): searched as a number, applied rounded.
  bool integer = false;
  std::string seedText;    // the seed as text (a float in its shortest exact decimal; a word)
  float lo = 0.0f;         // proposed search range (Float genes)
  float hi = 0.0f;
  bool searchable = false;
  std::string reason;
};

// Every heritable value of `genome` (pointers into it: keep the genome alive and unmoved).
// `stage`: whose draft searchable flags (the paths, kinds, ranges and pointers are the same for
// every stage). Stages 1 and 2 block budding, so the budding genes are fixed there; stage 3
// (reproduction, D182) unblocks them: the bud-site drives, the loci's starting stores (D151), the
// placenta's cell, store capacity, cord and feed axon values (their bone geometry stays fixed, as
// the loci's).
//
// The build program (D178, D190): only the value argument of each SET and ADD instruction is a
// gene, listed by its position, program[<i>].SET.<gene> or program[<i>].ADD.<gene> (the gene as
// the instruction addresses it, e.g. drive[t0,@+1]: the target is architecture and stays fixed).
// Nothing else of the program is catalogued (it is architecture: architectureText). Draft flags:
// a drive or threshold value is searchable in every stage's list; a socket type value is not
// (socket types are structural, D167) and neither is a length value (bone geometry, as the
// recipes' bone rest lengths).
std::vector<GeneEntry> catalogGenes(Genome& genome, int stage = 1);

// A world constant that bounds stage 1 and is not a gene (listed so the gene list is complete).
struct WorldConstantEntry {
  std::string name;
  std::string value;
  std::string reason;
};
// At the world's entropy rate (D138): the entropy-priced entries are its values.
// `stage` 3: the bud-off fixture is off (D182).
std::vector<WorldConstantEntry> stage1WorldConstants(float entropyRate, int stage = 1);

// The draft gene list as JSON ("evolab.search-genes/1").
std::string geneListToJson(const std::vector<GeneEntry>& genes, const std::string& seedGenomePath,
                           const std::string& note, float entropyRate, int stage = 1);

// --- The search space read back from a gene list -------------------------------------------

struct SearchGene {
  std::string path;
  float seed = 0.0f;  // the seed genome's value (from the genome, not the file)
  float lo = 0.0f;
  float hi = 0.0f;
};
struct SearchSpace {
  std::vector<SearchGene> genes;
  // D165: the searchable bit genes (template patterns and care masks), by their exact paths. The
  // search never changes a genome's architecture (Paul 2026-12-02), so every individual has the
  // seed's templates and these paths are the seed's.
  std::set<std::string> bitPaths;
  // Entries the file marks searchable that are structural (a template count): never searched (the
  // search keeps the seed's architecture; structure is evolution's, in the world). Listed so the
  // caller can say the file is stale (a gene list written before 2026-12-02's ruling).
  std::vector<std::string> structuralIgnored;
  int listedGenes = 0;      // entries in the file
  int seedMismatches = 0;   // searchable entries whose file seed differs from the seed genome's
  std::vector<std::string> missingFromFile;  // catalog paths the file does not list
};

// Read a gene list against a seed genome: every entry's path must be one of the seed's catalog
// paths, and every searchable entry a Float gene with a finite range lo <= hi that holds the
// seed's value, or a bit gene. False (and `error`) otherwise. A structural entry marked
// searchable is not searched (structuralIgnored).
bool loadSearchSpace(const std::string& path, const Genome& seed, SearchSpace& out,
                     std::string* error = nullptr);
bool searchSpaceFromJson(const std::string& text, const Genome& seed, SearchSpace& out,
                         std::string* error = nullptr);

// The seed genome with the searchable genes set to `values` (one per SearchSpace gene, clamped
// to their ranges). False if the genome no longer has one of the paths.
bool applyGenes(const Genome& seed, const SearchSpace& space, const std::vector<float>& values,
                Genome& out, std::string* error = nullptr);
// The values of the searchable genes in `genome` (it has the seed's architecture: a path it does
// not have throws std::invalid_argument; no value is filled in from the seed).
std::vector<float> readGenes(const Genome& genome, const SearchSpace& space);

// D165: set the searchable genes onto `genome` itself (its own bit genes kept), clamped to their
// ranges, rounded on levels; then held to 6 decimals. The genome has the seed's architecture, so
// every path is there: false (and `error`) if one is not.
bool applyGenesOnto(Genome& genome, const SearchSpace& space, const std::vector<float>& values,
                    std::string* error = nullptr);
// The search's bitwise operator on one genome (search method, not the world's copy): every bit of
// every searchable bit gene (pattern, care mask) flips with probability `rate`. Draws on `rng` in
// catalog order. Never changes the architecture (Paul 2026-12-02: no template duplication,
// deletion, insertion or copy in the search; those are applyRegisterStructuralErrors's, in the
// world's inheritance only). Returns the number of registers that changed.
int mutateBits(Genome& genome, const SearchSpace& space, float rate, Rng& rng);

// A genome's architecture as text: every catalog path (so every cell, socket, template, input
// slot, drive and axon, in order) and the value of every entry that is not a searched value (not
// a Float or Bits gene): locus ids, socket types, template counts, slot sizes, axon ends and
// sockets, bone muscles, the hand, the build order, the morphology; and the whole build program
// (D178), every field of every instruction except the value argument of a SET or ADD (D190: a
// searchable value). Two genomes have the same architecture iff their texts are equal.
std::string architectureText(const Genome& genome);
// True iff `genome` has the architecture `seedText` (architectureText of the seed); otherwise
// false and `why` names the first difference.
bool sameArchitecture(const std::string& seedText, const Genome& genome,
                      std::string* why = nullptr);

}  // namespace evolab::harness
