#pragma once

// The scoring panel (Paul 2026-12-11): three judges of organism complexity, each reported on its
// own and never blended into one number. A measurement tool: it reads genomes (and, for MODES,
// runs the stage-3 evaluation the search runs); it changes no sim code and no constant.
//
//   - Kolmogorov (strict, per genome): C(x) and the conditional C(x|y) ~ C(yx) - C(y) with real
//     compressors (Cilibrasi & Vitanyi 2005, "Clustering by compression", IEEE Trans. Inf. Theory
//     51(4)), each the minimum over the compressors this build has (bzip2 left out of the
//     conditional's minimum), each compressor's framing subtracted (its output for a 1-byte input
//     minus that byte: xz's empty stream has no block, so its empty output under-counts the
//     framing; QA qa6 m1). C(x) is placed between two controls of its own layout: every value 0
//     and every value uniformly random (randomValueBytes). Known trap: a compressor rates random
//     noise as maximally complex (Gell-Mann & Lloyd's effective complexity; arXiv:0810.5663), so it
//     is reported next to Adami's measure, which gives noise zero.
//   - Adami physical complexity (per population): C_phys = sum over aligned sites of (Hmax - H),
//     H the Shannon entropy of the site's values across the population and Hmax the log2 of the
//     site's own alphabet (Adami, Ofria & Collier 2000, PNAS 97(9):4463, PMC18257). Plug-in H and
//     the Miller-Madow corrected H (Miller 1955: H + (m - 1) / 2N nats, m the observed symbols)
//     are both reported.
//   - MODES complexity (per genome; Dolson, Vostinar, Wiser & Ofria 2019, "The MODES toolbox",
//     PeerJ Preprints 7:e27249): the number of informative sites, a site being informative if
//     knocking it out (a null value) LOWERS fitness (increases are reported apart, never counted).
//     Fitness is the breeding search's own two objectives, repro progress and homeostasis, each
//     judged on its own (never blended), per room of the stage-3 patch-fed evaluation (Stage1.hpp,
//     Stage3.hpp). The evaluation is deterministic per room, so rooms are the replicates: a site
//     is informative for an objective if its knockout lowers it in a majority of the rooms and the
//     mean decrease over the rooms is above a minimum effect delta, reported over a sweep of
//     delta (judgeKnockout, ModesResult). The rooms: the genome's own selection rooms (where its
//     generation scored it) plus held-out rooms, recorded with their roles. Persistence filter
//     (MODES' "persistent lineages") over a search's recorded parent ids: persistence(), a member
//     persists only through its descendants.
//
// --- The canonical encoding (encodeGenome) --------------------------------------------------
// One deterministic byte string per genome covering every heritable value and nothing else: no
// JSON formatting, no note, no name, no plan lineage (PlanLineage: generation and plan ids are
// identity, not genes, Genome.hpp D129) and no instruction report line (Instruction::line).
// Walked by structured bindings of each struct's exact field count (law 3's census idiom), so a
// field added to the Genome does not compile here until it is encoded. Layout, in struct order:
//   morphology: n(loci) {nodeId:Id type:CellType}; n(binds) {hub:Id peripheral:Id hubSlot:Socket
//               face:Face restLength:Real muscle:Bool}; n(chains) {parent:Id child:Id
//               angle:Real restLength:Real muscle:Bool}
//   loci:       n {locusId:Id activationBias tasteRadiusFactor senseConeDirection
//               senseConeHalfAngle senseConeRangeFactor:Real; register: n(templates) {n(slots)
//               expected[slot][6]:Level; n(slots) care[slot][6]:Level; n(sockets) drive:Level;
//               emission[3]:Real}; n(sockets) socketType:SocketType; startingStore biteBytes
//               cellGraceGene selfWeight:Real; senseThresholds[5]:Level; storeCeiling:Real}
//   axons:      n {src:Id dst:Id believeWeightGene believeLearnRate ruleA ruleB ruleC ruleD
//               feedWeightGene feedLearnRate upkeepGraceGene boneRestLength:Real boneMuscle:Bool
//               srcSocket dstSocket:Socket layout[6]:Width growthShare:Level}
//   organism:   peripheralStoreCapFactor .. forgetTicks (8):Real handedness:Hand
//   fruiting:   cord {restLength:Real exitSocket:Socket axon:<axon>}; placenta {storeCapacity:Real
//               cell:<locus> feedAxon:<axon>}; n(buildOrder) {Id}
//   program:    n {op:Op [a:Int if the op reads a] [b:Int if it reads b] [gene.kind:GeneKind
//               gene.offset:Int gene.index:Int value:Real if it reads a gene] [mode:TestMode
//               invert:Bool if it is a test]}  (canonicalInstruction: every other field is its
//               default in every genome, so leaving it out loses nothing)
// SEP (D238) is an op with no argument, so it is its op byte alone. kEncodingVersion names this
// layout and the class alphabets below; encodingFingerprint() pins it (test "panel 7"), so a
// change to either fails that test until the version is bumped and the pin renewed.
//   enc/1: panel/1 (2026-12-11 (b)), Op alphabet 20.  enc/2: SEP (D238), Op alphabet 21.
// Byte forms: Real = the float's IEEE-754 bits, 4 bytes little-endian (real genes are held to 6
// decimals, D121, so equal genes have equal bits; -0 and 0 stay distinct, as GenomeIO keeps
// them); Id, Int and n(..) (a length) = 4 bytes little-endian (Int two's complement); Level,
// Width, Socket, SocketType, CellType, Face, Hand, Op, TestMode, GeneKind, Bool = 1 byte.
//
// --- Site classes and alphabets (Adami) -----------------------------------------------------
// Every encoded field is one site. Hmax = log2(alphabet):
//   Real AdamiOptions::realBins (the value binned into equal bins over a fixed range per site;
//   default 16, see AdamiOptions), Level 64 (0..63), Width 33 (0..32), SocketType 4, Bool 2,
//   Hand 2, CellType 5, Face 4, Op kOpCount (21 since SEP), TestMode 3, GeneKind 5, Socket 256 (a
//   byte, kNoSocket included: an upper bound). Id, Int and Length have no finite alphabet (an Int
//   argument steps freely; a length is a count): they get no Hmax and no C_phys, only their
//   entropy (siteClassFinite). alphabetsText() writes the table into every Adami settings.
//
// --- Site groups (Adami headline; QA qa6 M3) --------------------------------------------------
//   (a) searchable: the gene list's paths (catalog paths). Aligned by PATH across members, so a
//       member whose layout differs elsewhere still contributes (a missing path is counted).
//   (b) heritable: every other site the world's copy can change (copyGenomeWithEntropy: the
//       reals, levels, widths, socket types and counts, template stacks, the hand, the cord's exit
//       socket, axon end sockets as they re-seat, the program). Aligned by position on the most
//       common layout. Finite-alphabet sites give C_phys; Int and Length give entropy only.
//   (c) fixed by construction: ids (locus, node, axon ends, build order), cell types, faces and the
//       counts of loci, axons, morphology entries and build order: the copy never changes them
//       since D180 (test "panel 9" checks it over many copies). Reported only as a constant (their
//       count) and a check that none varies.
// The headline is (a) and (b), each its own number.

#include "harness/GeneCatalog.hpp"
#include "harness/Nsga2.hpp"
#include "harness/Stage1.hpp"
#include "sim/Genome.hpp"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace evolab::panel {

// panel/2 (2026-12-11, QA qa6 fixes): MODES by rooms and delta, lower-only; Adami by site group;
// random-genome and neutral controls; persistence by descendants; encoding_version column.
inline constexpr const char* kPanelVersion = "panel/2";
inline constexpr const char* kEncodingVersion = "enc/2";
// The pin (test "panel 7"): encodingFingerprint() of this genome under kEncodingVersion.
inline constexpr const char* kEncodingPinGenome =
    "data/genomes/library/stage2-groove1-ind622-d196.json";
inline constexpr const char* kEncodingPinFingerprint = "b3b01919ac78aa43";

enum class SiteClass : std::uint8_t {
  Real, Level, Width, SocketType, Bool, Hand, CellType, Face, Op, TestMode, GeneKind, Socket, Id,
  Int, Length
};
inline constexpr int kSiteClassCount = static_cast<int>(SiteClass::Length) + 1;
const char* siteClassName(SiteClass c);
// The symbols a site of the class can take (Real: `realBins`); 0 for Id, Int, Length (no finite
// alphabet).
double siteClassAlphabet(SiteClass c, int realBins = 16);
bool siteClassFinite(SiteClass c);  // all but Id, Int, Length
int siteClassBytes(SiteClass c);
bool siteClassIsValue(SiteClass c);  // Real, Level, Width
// "real=bins;level=64;width=33;..." (no ',' so it fits a settings field).
std::string alphabetsText();

struct Site {
  std::string path;         // the gene catalog's path where it has one, else the encoder's
  SiteClass cls = SiteClass::Real;
  std::uint32_t offset = 0;  // into Encoding::bytes
  const void* addr = nullptr;  // the field in the genome that was encoded (valid while it lives)
};

struct Encoding {
  std::vector<std::uint8_t> bytes;
  std::vector<Site> sites;
  // The layout: every site's class and the program's structure (Id/Int/Socket/... values are not
  // layout, only classes and order). Two genomes align (Adami) iff their layout keys are equal.
  std::string layoutKey() const;
  // A site's value as an integer symbol (Real: its float bits; others: the integer).
  std::uint64_t rawSymbol(std::size_t site) const;
  float realValue(std::size_t site) const;  // Real sites only
};

// The canonical encoding. With `catalogPaths`, sites are named by the gene catalog's paths
// (catalogGenes(genome, 3), matched by field address) where the catalog has them.
Encoding encodeGenome(const Genome& genome, bool catalogPaths = true);
std::vector<std::uint8_t> canonicalBytes(const Genome& genome);

// FNV-1a 64 over bytes, as 16 hex digits (the project's identity hash, SeedSearch's hashText).
std::string fnv1aHex(const std::uint8_t* data, std::size_t n);
std::string textHash(const std::string& text);
std::string genomeHash(const Genome& genome);  // of canonicalBytes
// A population: FNV-1a 64 over its members' hashes sorted and joined by '\n' (member order free).
std::string populationHash(std::vector<std::string> memberHashes);
// FNV-1a 64 of a file's bytes ("missing" if it cannot be read): input provenance in settings.
std::string fileHash(const std::string& path);
// FNV-1a 64 of the canonical bytes, '|', kEncodingVersion, '|' and alphabetsText(): changes when
// the encoding of this genome or any alphabet changes (the pin).
std::string encodingFingerprint(const Genome& genome);

// Site groups (above). `searchable`: the gene list's paths.
enum class SiteGroup : std::uint8_t { Searchable, Heritable, Fixed };
const char* siteGroupName(SiteGroup g);
SiteGroup siteGroup(const Site& site, const std::set<std::string>& searchable);

// --- Kolmogorov ------------------------------------------------------------------------------

struct Compressor {
  std::string name;      // "xz", "zstd", "bzip2"
  std::string version;   // the library's own version string
  std::string settings;  // e.g. "preset9e-nocheck" (no ',', ';' or '=': it goes in settings)
  std::function<std::size_t(const std::uint8_t*, std::size_t)> compressedSize;
  // Used for the conditional C(yx) - C(y). bzip2 is not (QA qa6 m3: its C(x|x) is ~470 bytes on
  // a genome, against 8 for zstd and 24 for xz); its C(x) still counts in the minimum.
  bool conditional = true;
};
// The compressors this build has (each optional at configure time; see src/CMakeLists.txt).
const std::vector<Compressor>& compressors();
// "xz-5.4.5-preset9e-nocheck+bzip2-1.0.8-level9" for the scorecard's settings.
std::string compressorSettings();

struct CompressorResult {
  std::string name;
  bool conditional = true;
  std::size_t emptySize = 0;  // raw output for the empty input (reported)
  std::size_t overhead = 0;   // the framing: raw output for a 1-byte input, minus that byte
  double cx = 0.0;            // raw(x) - overhead
  double cy = 0.0;            // raw(y) - overhead
  double cyx = 0.0;           // raw(y || x) - overhead
  double cond() const { return cyx - cy; }
};
struct KolmogorovResult {
  std::size_t xBytes = 0;  // |x|, the heritable bytes
  double cBytes = 0.0;     // min over compressors of C(x)
  double condBytes = 0.0;  // min over the conditional compressors of C(yx) - C(y)
  std::string cBest, condBest;
  std::vector<CompressorResult> per;
  double cBitsPerByte() const { return xBytes ? 8.0 * cBytes / xBytes : 0.0; }
  double condBitsPerByte() const { return xBytes ? 8.0 * condBytes / xBytes : 0.0; }
};
// x against reference y: K(x|y) ~ C(y || x) - C(y) (Cilibrasi & Vitanyi). Refuses (throws
// std::runtime_error) when there is no compressor. The second form takes the compressors (tests).
KolmogorovResult kolmogorov(const std::vector<std::uint8_t>& x, const std::vector<std::uint8_t>& y);
KolmogorovResult kolmogorov(const std::vector<std::uint8_t>& x, const std::vector<std::uint8_t>& y,
                            const std::vector<Compressor>& cs);
// The bytes in a random order (a fixed-seed Fisher-Yates shuffle). No longer a control (QA qa6
// M4: random genomes pass it too); kept for the tests.
std::vector<std::uint8_t> shuffledBytes(std::vector<std::uint8_t> bytes, std::uint64_t seed = 1);

// --- Controls (QA qa6 M4) --------------------------------------------------------------------
// Real ranges by path (the gene list's, then the reference catalog's; see AdamiOptions).
using RangeMap = std::map<std::string, std::pair<float, float>>;
// The layout of `e` with every value site (Real, Level, Width) drawn uniformly: a level 0..63, a
// width 0..32, a real uniform over its range (else 0.5x..1.5x its own value, or -1..1 at 0), held
// to 6 decimals. Every other site (structure) as in `e`. Portable stream (nsga2::Rng).
std::vector<std::uint8_t> randomValueBytes(const Encoding& e, const RangeMap& ranges,
                                           std::uint64_t seed);
// The layout of `e` with every value site 0 (the low end of the scale between constant and
// random that C(x) is placed on).
std::vector<std::uint8_t> constantValueBytes(const Encoding& e);
// `e`'s sites over other bytes of the same length.
Encoding withBytes(const Encoding& e, std::vector<std::uint8_t> bytes);

// --- Adami -----------------------------------------------------------------------------------

struct AdamiOptions {
  // Real sites are binned into `realBins` bins over [lo, hi] by path from `ranges` (the gene
  // list's ranges, then the reference genome's catalog draft ranges, then, in history, the union
  // of every population read); a value outside lands in the edge bin. A Real site with no range:
  // the population's own [min, max] (said in the site's detail row).
  // Default 16 bins: Miller-Madow is reliable when N >> m; at N = 80 members, 16 bins keep 5
  // members a bin (the usual >= 5 rule). The sensitivity to 16, 32, 64 and 128 is reported.
  RangeMap ranges;
  int realBins = 16;
  // The gene list's paths: group (a), aligned by path. Empty: every site is (b) or (c).
  std::set<std::string> searchable;
};
struct AdamiSite {
  std::string path;
  SiteClass cls = SiteClass::Real;
  SiteGroup group = SiteGroup::Heritable;
  bool finite = true;
  int n = 0;          // members with the site (by path for (a), aligned members otherwise)
  double hmax = 0.0;  // 0 where the class has no finite alphabet
  double hRaw = 0.0;  // plug-in, bits
  double hMM = 0.0;   // Miller-Madow, bits
  int observed = 0;   // distinct symbols
  std::string binning;  // Real: "range" (AdamiOptions::ranges) or "population"; else ""
};
struct AdamiGroup {
  int sites = 0;
  double hmax = 0.0;
  double cRaw = 0.0, cMM = 0.0;   // sum of Hmax - H (finite-alphabet sites)
  double hRaw = 0.0, hMM = 0.0;   // sum of H
  int varying = 0;                // sites with more than one symbol
};
struct AdamiResult {
  int members = 0;   // all members given
  int aligned = 0;   // on the most common layout ((b) and (c))
  int excluded = 0;  // other layouts (excluded from (b) and (c), not from (a))
  std::vector<std::string> exclusions;  // "<member>: <first difference>"
  std::vector<AdamiSite> sites;  // (a) first (list order), then the aligned layout's (b), (c)
  AdamiGroup searchable;          // (a)
  AdamiGroup searchableReal;      // (a), its Real sites only (the bin-sensitive part)
  int searchableMissing = 0;      // (member, path) pairs of (a) a member does not have
  AdamiGroup heritable;           // (b), finite alphabets
  AdamiGroup heritableUnbounded;  // (b), Int and Length: entropy only
  AdamiGroup fixed;               // (c): a constant (its sites; varying should be 0)
  std::map<SiteClass, std::pair<double, double>> byClass;  // (b) finite: raw, MM
};
// (a) by path over every member; (b) and (c) aligned by position on the most common layout
// (ties: the first member's), the others excluded with the first site where the layout differs.
// `names` labels members in exclusions.
AdamiResult adami(const std::vector<Encoding>& members, const std::vector<std::string>& names,
                  const AdamiOptions& options);
// The site entropy of a symbol column: plug-in and Miller-Madow, bits. Miller-Madow (Miller 1955):
// H_MM = H_plugin + (m - 1) / (2N), both in nats, then converted to bits.
void siteEntropy(const std::vector<std::uint64_t>& symbols, double& hRaw, double& hMM,
                 int& observed);
// The bin of a real value over [lo, hi] (`bins` equal bins, edges clamped).
int realBin(float x, float lo, float hi, int bins);

// --- History readings (B2): composition and fixation over the searchable paths --------------
// A genome's searchable values by path (from its Encoding; Real by its bits).
std::map<std::string, std::uint64_t> searchableValues(const Encoding& e,
                                                      const std::set<std::string>& searchable);
using PathValues = std::map<std::string, std::uint64_t>;
// Sites (paths present in both) whose values differ, plus paths present in one only.
int pathHamming(const PathValues& a, const PathValues& b);
struct Composition {
  std::vector<int> nearest;      // per founder: members nearest it (ties: the first founder)
  std::vector<double> distance;  // per member: its distance to its nearest founder
};
Composition composition(const std::vector<PathValues>& members,
                        const std::vector<PathValues>& founders);
struct Fixation {
  int sites = 0;                // searchable paths every member has
  int fixed = 0;                // of them, one value across the population
  int polymorphicAtStart = 0;   // of `fixed`, polymorphic in the start population
  int newlyFixedFoundersShared = 0;  // of those, all founders had one value
  int newlyFixedAtSharedValue = 0;   // of those, fixed on that shared value
  int newlyFixedFounderValue = 0;    // newly fixed on a value some founder had
  int newlyFixedNovel = 0;           // newly fixed on a value no founder had
};
Fixation fixation(const std::vector<PathValues>& population, const std::vector<PathValues>& start,
                  const std::vector<PathValues>& founders);

// --- Neutral controls (B2): the same gen 0, no selection ------------------------------------
struct NeutralMember {
  std::uint64_t id = 0, parentA = 0, parentB = 0;
  int born = 0;
  Genome genome;
};
enum class NeutralMode : std::uint8_t {
  // The world's copy (copyGenomeWithEntropy at worldCopyRates(entropyRate), then
  // normaliseBuildOrder, as budGenome does; no placenta plan), each child of a parent drawn
  // uniformly; non-overlapping generations of the same size (Wright-Fisher). Keyed streams:
  // derive(derive(derive(seed, salt), generation), child).
  WorldCopy,
  // The search's own variation (nsga2::makeOffspring, SBX and polynomial mutation with the run's
  // parameters, then varyIndividual onto the first parent) with every parent equal in rank and
  // crowding (so its tournaments draw uniformly), and survivors drawn uniformly from parents +
  // children (the search's mu + lambda without fitness). nsga2::generationSeed(seed, g).
  SearchOps,
};
const char* neutralModeName(NeutralMode m);
struct NeutralOptions {
  NeutralMode mode = NeutralMode::WorldCopy;
  int generations = 15;
  std::uint64_t seed = 1;
  float entropyRate = 0.03f;           // WorldCopy
  harness::SearchSpace space;          // SearchOps
  harness::nsga2::Params nsga{};       // SearchOps
  std::string seedArchitecture;        // SearchOps (architectureText of the seed)
};
// Generation 0 is `start` as given; generations 1..G follow. Throws on a variation failure.
std::vector<std::vector<NeutralMember>> neutralRun(const std::vector<NeutralMember>& start,
                                                   const NeutralOptions& options);

// --- MODES -----------------------------------------------------------------------------------

struct ModesRoomSpec {
  std::uint64_t room = 0;
  std::string role;  // "selection" (the genome's generation scored it there) or "held_out"
};
struct ModesOptions {
  harness::Stage1Params params;   // stage 3, one entropy rate (the first is used)
  std::vector<ModesRoomSpec> rooms;
  int threads = 2;
  // 0: every searchable site; else the first `sample` of a random order (sampleSeed). The sweep
  // always runs in that random order, so a sweep stopped part way is a uniform random sample.
  int sample = 0;
  std::uint64_t sampleSeed = 1;
  std::vector<double> deltas = {0.0, 0.001, 0.01, 0.05, 0.1};
  std::function<void(const std::string&)> log;  // progress lines (optional)
};
struct KnockoutEffect {
  std::string path;
  std::string rule;     // the catalog's copy rule (drive, level, scale, signed, angle)
  float before = 0.0f;  // the gene's value
  float null = 0.0f;    // the knockout value (0 clamped to the list's range, applied as the
                        // search applies a value; 94 of ind1034's nulls are the range minimum,
                        // not 0: an extreme, not an absence; QA qa6 m5)
  bool alreadyNull = false;  // the knockout changes no byte: not run, effect 0
  std::vector<double> progress, homeostasis;  // per room (ModesOptions::rooms order)
  double milliseconds = 0.0;  // summed over rooms
  bool resumed = false;  // taken from a prior sweep, not run here
};
using KnockoutSink = std::function<void(const KnockoutEffect&)>;
struct ModesRoom {
  std::uint64_t room = 0;
  std::string role;
  double progress = 0.0, homeostasis = 0.0, milliseconds = 0.0;
};
// One objective of one knockout over the rooms: in how many rooms it is lower / higher than the
// unmutated genome's, and the mean change (knockout - base) over the rooms.
struct ObjectiveVerdict {
  int rooms = 0, lower = 0, higher = 0;
  double meanChange = 0.0;
  // Dolson's sense: lower in a majority of rooms and the mean decrease above delta.
  bool lowers(double delta) const { return 2 * lower > rooms && -meanChange > delta; }
  // Reported apart, never counted as informative.
  bool raises(double delta) const { return 2 * higher > rooms && meanChange > delta; }
};
ObjectiveVerdict judgeKnockout(const std::vector<double>& base, const std::vector<double>& knockout);
struct ModesResult {
  std::vector<ModesRoom> base;  // the unmutated genome per room
  ModesRoom baseRepeat;          // the first room again (determinism check)
  int searchable = 0;            // sites in the list
  int tested = 0;                // run or already null
  int alreadyNull = 0;
  int resumed = 0;               // taken from a prior sweep
  int changedAnyRoom = 0;        // any change on either objective in any room (deterministic)
  std::vector<double> deltas;
  // Per delta: sites whose knockout lowers the objective (informative), and raises it (apart).
  std::vector<int> lowersProgress, lowersHomeostasis, lowersBoth, lowersEither;
  std::vector<int> raisesProgress, raisesHomeostasis;
  std::vector<KnockoutEffect> effects;
  std::vector<double> evalMsMeanPerRoom;  // knockouts run here, per room
  double evalMsMean = 0.0;               // one room evaluation, over all rooms
  double wallSeconds = 0.0;
};
// Knock out each searchable site of `space` in `genome` (or a sample) and evaluate it in every
// room. `prior`: knockouts already measured under the same settings (a resumed sweep, by path;
// the caller checks the settings, checkResumeHeader): taken as they are, not run again; an
// already-null prior is recomputed. `sink`: called (serialised) as each knockout finishes.
ModesResult modes(const Genome& genome, const harness::SearchSpace& space,
                  const ModesOptions& options,
                  const std::map<std::string, KnockoutEffect>& prior = {},
                  const KnockoutSink& sink = {});
// Count the verdicts of `r.effects` against `r.base` for every delta (modes() calls it).
void tallyModes(ModesResult& r);
// The 95% Wilson interval of a proportion k/n (an infinite population).
void wilson(int k, int n, double& lo, double& hi);
// The exact interval for the number K of successes in a finite population of N, from k in a
// sample of n drawn without replacement (hypergeometric, Clopper-Pearson style: K with
// P(X >= k | K) > alpha/2 and P(X <= k | K) > alpha/2; QA qa6 m4).
void hypergeometricInterval(int k, int n, int population, double confidence, int& lo, int& hi);

// The detail file's first line ("# panel-modes settings_hash=<h> ..."), and the check a resume
// makes: true only if `path` starts with that line for the same settings hash (QA qa6 M2).
std::string resumeHeader(const std::string& settingsHash, const std::string& describe);
bool checkResumeHeader(const std::string& path, const std::string& settingsHash, std::string* why);

// --- Persistence (MODES' filter) over a search run's recorded parent ids --------------------

struct LineageRow {
  int gen = 0;
  std::uint64_t id = 0, parentA = 0, parentB = 0;
  int born = 0;
};
// Every gen-<g>/population.csv row of a search run directory (gen, id, parent_a, parent_b, born).
std::vector<LineageRow> readLineage(const std::string& runDir, int& lastGen, std::string* error);
struct PersistenceResult {
  // Per generation g (0..lastGen): members of the population, members whose persistence is
  // measurable (g + t <= lastGen) and of those, members that pass: a DESCENDANT (through either
  // parent; not the member itself, which elitism can carry) is in the population of g + t.
  std::vector<int> members, measurable, pass;
};
PersistenceResult persistence(const std::vector<LineageRow>& rows, int lastGen, int t);
// The last generation whose population holds a descendant of `id` (-1: none ever).
int lastDescendantGeneration(const std::vector<LineageRow>& rows, int lastGen, std::uint64_t id);

// --- The scorecard (append-only, long format; Paul 2026-12-11) ------------------------------

struct ScoreRow {
  std::string subjectKind;  // genome | population
  std::string subjectHash;
  std::string subjectSource;
  int nMembers = 1;
  std::string judge;  // kolmogorov | adami | modes | persistence | control
  std::string metric;
  std::string value;
  std::string settings;
  std::string referenceHash;
  std::string detailFile;
};
std::string scorecardHeader();
std::string csvField(const std::string& s);
std::string numberText(double v);
class Scorecard {
 public:
  // `path`: the CSV (created with its header if missing or empty; an existing file must start
  // with the header, else every append is refused). Never truncated: rows are appended. Every row
  // carries panel_version and encoding_version, then the build stamp.
  explicit Scorecard(std::string path);
  const std::string& recordId() const { return recordId_; }
  const std::string& assessedUtc() const { return assessedUtc_; }
  const std::string& path() const { return path_; }
  // A detail file's path beside the scorecard: <dir>/<record_id>_<suffix>.csv.
  std::string detailPath(const std::string& suffix) const;
  bool append(const std::vector<ScoreRow>& rows, std::string* error = nullptr);

 private:
  std::string path_, recordId_, assessedUtc_;
};
// The build stamp (generated build_stamp.hpp) as key=value pairs, in scorecard column order:
// build_commit, build_dirty, build_source_hash, platform, compiler, build_type.
std::vector<std::pair<std::string, std::string>> buildStamp();
// A search run's build: build_source_hash from a state.txt ("unknown" if it has none; QA qa6 M5).
std::string stateBuild(const std::string& stateTxt);

}  // namespace evolab::panel
