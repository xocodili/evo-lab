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
// Paths: locus[<id>:<type letter>].<field>, register[<t>].expected[own|s<k>].<sense> /
// care[own|s<k>].<sense> / drive[s<k>], senseThreshold[fill|taste|acting|solid|light] (sockets in
// the cell's own count, D98; <sense> one of fill, taste, touch, acting, solid, light);
// axon[<src>:<T>><dst>:<T>].<field> and .layout[<sense>] (a repeat of the same pair gets #2, #3,
// ...); organism.<field>; fruiting.<...>; morphology.<...>.
//
// D202 step 5 (2026-12-06): a template's expected and care levels and an axon's layout widths are
// integer level genes, one entry per sense, searched by the numeric operators and applied rounded,
// as a valve (D116). Expected and care: 0..63 (care: 0..kCareLevelMax). A layout width: 0..32
// (kSignalWordBits; width 0 allowed, never seeded); an axon's total is held at <= 32 by
// repairSignalLayouts (applyGenes, applyGenesOnto). No bit-flip operator is left in the search.
//
// Proposed ranges (a draft rule for Paul, search method only): a gene with a copy guard on both
// sides takes the guard ([0, 1] for a drive or a bias, [0, 63] for an expected level); an angle
// takes (-pi, pi]; a multiplicative gene without an upper guard takes [seed / 4, seed x 4]
// (clipped to its guard); an additive gene without guards takes [seed - 1, seed + 1].

#include "sim/Genome.hpp"
#include "sim/NeuronSignal.hpp"

#include <cstdint>
#include <set>
#include <string>
#include <vector>

namespace evolab::harness {

// (D202 step 5 retired GeneKind::Bits and CopyRule::BitFlip: no 6-bit register is left in the
// catalog.)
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
  // An integer level gene: searched as a number on [lo, hi] within 0..levelMax, applied rounded.
  // A valve level (D116), a sense threshold, and since D202 step 5 a template's expected or care
  // level of one sense (0..63) and an axon's width of one sense (0..kSignalWordBits).
  std::uint8_t* level = nullptr;
  std::uint8_t levelMax = kSignalLevelMax;  // the gene's guard (the file's range must lie in it)
  // D202 step 5: a layout width's axon layout (`level` points at one of its widths), so the
  // total can be held at <= kSignalWordBits after the values are applied (repairSignalLayouts).
  SignalLayout* layout = nullptr;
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

// The draft gene list as JSON (kGeneListFormat). D202 step 5 bumped the format to /2: a /1 list
// (6-bit pattern and care entries, no axon layouts) is refused by the loader, never read in part.
inline constexpr const char* kGeneListFormat = "evolab.search-genes/2";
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
  // Entries the file marks searchable that are structural (a template count): never searched (the
  // search keeps the seed's architecture; structure is evolution's, in the world). Listed so the
  // caller can say the file is stale (a gene list written before 2026-12-02's ruling).
  std::vector<std::string> structuralIgnored;
  int listedGenes = 0;      // entries in the file
  int seedMismatches = 0;   // searchable entries whose file seed differs from the seed genome's
  std::vector<std::string> missingFromFile;  // catalog paths the file does not list
};

// Read a gene list (format kGeneListFormat) against a seed genome: every entry's path must be one
// of the seed's catalog paths, and every searchable entry a Float gene with a finite range
// lo <= hi that holds the seed's value (a level gene's range inside 0..levelMax). False (and
// `error`) otherwise: another format (a /1 list written before D202 step 5) is refused whole. A
// structural entry marked searchable is not searched (structuralIgnored).
bool loadSearchSpace(const std::string& path, const Genome& seed, SearchSpace& out,
                     std::string* error = nullptr);
bool searchSpaceFromJson(const std::string& text, const Genome& seed, SearchSpace& out,
                         std::string* error = nullptr);

// The seed genome with the searchable genes set to `values` (one per SearchSpace gene, clamped
// to their ranges; then repairSignalLayouts against the seed). False if the genome no longer has
// one of the paths.
bool applyGenes(const Genome& seed, const SearchSpace& space, const std::vector<float>& values,
                Genome& out, std::string* error = nullptr);
// The values of the searchable genes in `genome` (it has the seed's architecture: a path it does
// not have throws std::invalid_argument; no value is filled in from the seed).
std::vector<float> readGenes(const Genome& genome, const SearchSpace& space);

// Set the searchable genes onto `genome` itself, clamped to their ranges, rounded on levels; then
// repairSignalLayouts against the genome as it was; then held to 6 decimals. The genome has the
// seed's architecture, so every path is there: false (and `error`) if one is not.
bool applyGenesOnto(Genome& genome, const SearchSpace& space, const std::vector<float>& values,
                    std::string* error = nullptr);

// D202 step 5: the search's repair of an axon layout whose widths, as set by crossover and
// mutation, total more than kSignalWordBits (32). The rule (deterministic, general, no constant):
// against the layout the values were set onto (`before`, which is valid), take one bit off each
// sense whose width rose above its width in `before`, in sense order (fill, taste, touch, acting,
// solid, light), and repeat those passes until the total fits. A sense that did not rise is never
// lowered, and no sense goes below its width in `before`, so the passes always end (at worst at
// `before`'s own widths, whose total fits). A layout within 32 is left as it is. Returns the number
// of bits taken off, or -1 if it cannot fit (only when `before` is itself over 32, which a loaded
// genome never is: GenomeIO refuses such a layout).
int repairSignalLayout(SignalLayout& layout, const SignalLayout& before);

// D214 (2026-12-08): a seed-pool genome enters a search as the seed's architecture carrying its
// own values. `out` = `seed` with, for every searchable gene of `space` (the list's searched genes,
// by path): the donor's value if the donor has that path, clamped to the list's range (and applied
// as the search applies any value: levels and integer genes rounded, axon layouts repaired to
// <= 32 bits against the seed's, held to 6 decimals); else the seed's value. A program value
// (program[<i>].SET|ADD.<gene>) is taken only if the donor's program has the seed's structure
// (programArchitectureText equal: the same instructions in the same order, every argument but the
// SET and ADD values), else the seed's value is kept. `out` always has the seed's architecture.
// False (and `error`) only if the seed lacks a gene of the space.
struct TransplantReport {
  int taken = 0;     // the donor's value, inside the list's range
  int clamped = 0;   // the donor's value, outside the list's range: clamped to it
  int kept = 0;      // the seed's value: the donor has no such path, or a program value whose
                     // program structure differs from the seed's
  int keptProgram = 0;  // of kept: program values kept because the program structure differs
  int repaired = 0;  // of taken and clamped: changed again by the layout repair (<= 32 bits)
  bool programMatches = false;  // the donor's program has the seed's structure
  std::vector<std::string> keptPaths;  // the paths kept from the seed (in list order)
};
bool transplantGenes(const Genome& seed, const SearchSpace& space, const Genome& donor,
                     Genome& out, TransplantReport* report = nullptr,
                     std::string* error = nullptr);

// The build program's part of architectureText: every field of every instruction except the value
// argument of a SET or ADD (D178, D190), one line per instruction.
std::string programArchitectureText(const Genome& genome);

// A genome's architecture as text: every catalog path (so every cell, socket, template, input
// slot, drive and axon, in order) and the value of every entry that is not a searched value (not
// a Float gene): locus ids, socket types, template counts, slot sizes, axon ends and
// sockets, bone muscles, the hand, the build order, the morphology; and the whole build program
// (D178), every field of every instruction except the value argument of a SET or ADD (D190: a
// searchable value). Two genomes have the same architecture iff their texts are equal.
std::string architectureText(const Genome& genome);
// True iff `genome` has the architecture `seedText` (architectureText of the seed); otherwise
// false and `why` names the first difference.
bool sameArchitecture(const std::string& seedText, const Genome& genome,
                      std::string* why = nullptr);

}  // namespace evolab::harness
