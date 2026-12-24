#pragma once

// The genome is the build plan (budding reproduction v1, 2026-11-25).
//
// One type holds every heritable value of an organism: the morphology (which cells, in which
// order, joined by which bones), the per-locus genes, the per-edge genes (axons and bones) and
// the organism-wide genes. A child is built only from a Genome: nothing learned (weights beyond
// their gene values, stores, debt, positions) passes on. Gen-0 seeds are only initial values.
//
// Inheritance is extract -> (recombine, later) -> copy with entropy -> build. Records are keyed by
// locus id, so a later sexual version can align and recombine two Genomes before the entropy copy.

#include "sim/CellConstants.hpp"
#include "sim/Chaos.hpp"
#include "sim/WorldBinding.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <functional>
#include <string>
#include <unordered_map>
#include <vector>

namespace evolab {

class Organism;
struct SkeletonNode;
struct NeuralAxon;

// The cell types. None: no cell type (a blank cell, or a dead one: stem::killCells). Placenta (the
// fifth type, Paul 2026-12-24; the numbers of the others are in saved files and do not move): the
// temporary cell that carries a bud and runs its program with its read head, from being built
// until it is gone (building, dying, left over in a colony). It is built from its
// factory genes (PlacentaGenes), never by a body recipe: no locus of a genome has the type.
enum class NeuronType : std::uint8_t { None = 0, Mouth, Perceptor, Computer, Actuator, Placenta };
// One of the four types a body plan builds (the CAMP set): not blank and not a placenta.
constexpr bool isBodyCellType(NeuronType t) {
  return t != NeuronType::None && t != NeuronType::Placenta;
}

// Heritable stem assembly (stem BIND replay — docs/WORLD-BINDING-GRAMMAR.md).
enum class StemFace : std::uint8_t { North = 0, East = 1, South = 2, West = 3 };

// Bone onto a hub socket (world socket grammar): the angle comes from the socket.
struct StemBindRecord {
  std::uint32_t hubNodeId = 0;
  std::uint32_t peripheralNodeId = 0;
  std::uint8_t hubSlot = 0;
  std::uint8_t peripheralFace = static_cast<std::uint8_t>(StemFace::North);
  float restLength = 0.0f;
  bool muscleBundle = true;
};

// Bone at a heritable angle: parent -> child along the body frame + segmentAngleOffset.
struct StemChainRecord {
  std::uint32_t parentNodeId = 0;
  std::uint32_t childNodeId = 0;
  float segmentAngleOffset = 0.0f;
  float restLength = 0.0f;
  bool muscleBundle = true;
};

struct StemLocusSpec {
  std::uint32_t nodeId = 0;
  NeuronType type = NeuronType::None;
};

// Assembly plan of a gen-0 or test body: loci plus the bind and chain records it is assembled
// from. Since 2026-11-26 (axon bones) the bones live on the axons: the records are only the
// assembly input (seatAxonBonesFromAssembly), and a Genome uses `loci` alone (its bone genes are
// in AxonGenes; its chains and binds stay empty). The build order is its own gene
// (FruitingGenes::buildOrder, D33).
struct StemAssemblyPlan {
  std::vector<StemLocusSpec> loci;
  std::vector<StemBindRecord> binds;
  std::vector<StemChainRecord> chains;
};

// --- Signal register and push rule v2 (D57, 2026-11-26) -----------------------------------
// Each cell matches a pattern and pushes energy according to it. Its input pattern is its own
// state byte plus the state byte last received on each of its sockets (an empty socket, or one on
// which nothing has been received, is left out). Each template of the cell's heritable stack
// holds an expected pattern (one value per input slot, on the signal-level scale
// 0..kSignalLevelMax, 64 levels since D60/D69) with one width, and a routing vector (a valve per
// socket: a 6-bit register, level 0..63, whose drive is level / 63; D116):
//   match = exp(-mean over present slots of ((S - T) / sigma)^2)
// The best-matching template wins the tick (ties: the earlier template) and its routing vector
// is applied: every outbound axon in socket s carries drive[s] x its own bandwidth, and a drive
// on an empty socket pushes into a bud sac there (fruiting). Replaces the gate templates (T,
// sigma, s, b) of the register v1.
//
// Socket count is heritable (D92, 2026-11-28, Paul): every cell has its own number of sockets,
// the length of its LocusGenes::socketTypes, and every per-socket value it holds (the routing
// vector, and the expected pattern [own, s0 .. s(n-1)]) has that length. kRegisterSocketCount is
// only the base: the gen-0 seed of every cell (and the default of a cell nothing seeded).
inline constexpr std::size_t kRegisterSocketCount = kWorldHubSocketCount;
// An axon end not seated in a socket yet. (Socket indices are bytes, so a cell can hold at most
// kNoSocket sockets: the representation's limit, not a tuned maximum; D92.)
inline constexpr std::uint8_t kNoSocket = 0xFFu;
// Input slot 0 is the cell's own state byte; slot 1 + s is socket s. The base cell's slot count.
inline constexpr std::size_t kRegisterInputSlots = 1 + kRegisterSocketCount;
inline constexpr std::size_t kRegisterOwnSlot = 0;

// One value per socket (a routing vector) or per input slot (an expected pattern) of one cell,
// sized by the cell's socket count (D92).
struct SocketValues : std::vector<float> {
  using std::vector<float>::vector;
  void fill(float v) { std::fill(begin(), end(), v); }
};

// Valves (D116, 2026-11-29, Paul; refines D64 and D69): a valve, a template's drive on one socket
// (D57), is a 6-bit register like a signal level: an integer level 0..kSignalLevelMax (63). One
// level per socket of the cell (D92).
struct SocketLevels : std::vector<std::uint8_t> {
  using std::vector<std::uint8_t>::vector;
  void fill(std::uint8_t v) { std::fill(begin(), end(), v); }
};
// A valve's drive in the push: level / kSignalLevelMax, so 0 is closed and 63 is fully open.
float valveDrive(std::uint8_t level);
// The level nearest to a drive in [0, 1] (clamped there): how a gen-0 drive seed, written as a
// drive in StemPhysicsConstants.hpp, becomes a valve at its seeding site (rounded once; D116).
std::uint8_t valveLevel(float drive);

// --- Bit-field signals and bitwise matching (D165, 2026-12-02, Paul) -------------------------
// A cell's 6-bit signal is 6 wires, one per sense, bit 0 first: fill (own store / capacity: hungry
// 0, full 1), taste (its receptor reading, capacity::senseDrive), touch (touchReading), acting
// (its activation this tick), solid (the cone's solid share) and light (the light meter); a cell
// without a cone or a light meter reads 0 there, so it sends 0 (type-blind, D5). Each bit is set
// when its reading, put on the level scale (lround(reading x 63)), is above 0 and at least the
// cell's own heritable threshold for that sense (a level 0..63, like a valve). Touch is yes or no
// (Paul 2026-12-02): its reading is 1 in contact, else 0, and its bit is that reading; it has no
// threshold. Signals still cost per bit flipped (D69).
inline constexpr std::size_t kSignalBits = 6;  // the 6 bits of a signal level (D60): wires
inline constexpr std::uint8_t kSignalBitMask = 0x3Fu;  // all 6 bits
enum class SenseBit : std::uint8_t { Fill = 0, Taste = 1, Touch = 2, Acting = 3, Solid = 4, Light = 5 };
// One threshold level per sense that has one: every sense but touch (Paul 2026-12-02), in SenseBit
// order (fill, taste, acting, solid, light; senseThresholdSlot).
inline constexpr std::size_t kSenseThresholdCount = kSignalBits - 1;
using SenseThresholds = std::array<std::uint8_t, kSenseThresholdCount>;
// The slot of a sense bit's threshold (a sense other than touch).
inline constexpr std::size_t senseThresholdSlot(std::size_t bit) {
  return bit < static_cast<std::size_t>(SenseBit::Touch) ? bit : bit - 1;
}
inline constexpr std::size_t senseThresholdSlot(SenseBit b) {
  return senseThresholdSlot(static_cast<std::size_t>(b));
}
// The seed threshold of every sense: the mid-scale level the gen-0 templates were centred on
// (kPushAnyPatternExpectedSeed, 3.5 of the old 0..7 scale, = level 31.5 on 0..63), rounded once:
// 32. A reading of one half (a half-full store, a half sun) passes it. Derived, not a new
// constant.
std::uint8_t senseThresholdSeed();
inline SenseThresholds seedSenseThresholds() {
  SenseThresholds t{};
  t.fill(senseThresholdSeed());
  return t;
}

// --- Graded signals on a 32-bit axon (D202, Paul 2026-12-06; proposals/signal-levels-v1.md) ----
// An axon carries one 32-bit word a tick (physics: the axon's width). Its layout is a gene of the
// axon (AxonGenes::layout, NeuralAxon::layout): a width in bits per sense (SenseBit order), each
// 0..32, total at most 32; the fields are packed in sense order from bit 0, each Gray-coded. Width
// 0: the axon does not carry that sense. Seed (and every converted genome): width 1 per sense,
// which packs exactly D165's 6-bit signal. Both ends read the axon's own layout.
using SignalWord = std::uint32_t;
inline constexpr unsigned kSignalWordBits = 8u * sizeof(SignalWord);  // the axon's width
using SignalLayout = std::array<std::uint8_t, kSignalBits>;
inline SignalLayout seedSignalLayout() {
  SignalLayout l{};
  l.fill(1);
  return l;
}
// The layout's capacity (its bore): the total of its widths.
unsigned signalLayoutBits(const SignalLayout& layout);
// Every width at most kSignalWordBits and their total at most kSignalWordBits.
bool signalLayoutValid(const SignalLayout& layout);
// Bore (Paul's ruling, D202): an axon's construction cost and rent scale with its capacity,
// normalised to today's at kSignalBits (the six senses): capacity / kSignalBits (exactly 1 at the
// seed layout). An unused bit still pays.
float axonBoreShare(const SignalLayout& layout);

// --- Matching by distance (D202 step 2, Paul 2026-12-06) -------------------------------------
// Per input slot and per sense, a template holds an expected level and a care level, each an
// integer register 0..63 like a valve (D116). One slot's six levels, SenseBit order:
using SenseLevels = std::array<std::uint8_t, kSignalBits>;
// One SenseLevels per input slot (own signal, then one per socket; D92: 1 + the socket count).
struct SlotSenseLevels : std::vector<SenseLevels> {
  using std::vector<SenseLevels>::vector;
  void fill(const SenseLevels& v) { std::fill(begin(), end(), v); }
};
// The conversion of D165's 6-bit masks (Paul's rule, D202): bit 1 -> level 63, bit 0 -> level 0.
SenseLevels levelsFromBits(std::uint8_t bits);
// Back to a 6-bit mask (bit s set when level s is in the upper half, 32 or more): exact on a
// converted slot (levels 0 and 63). Tests only (since D202 step 5).
std::uint8_t bitsFromLevels(const SenseLevels& levels);
// --- Care (D202 step 2; PROVISIONAL, Paul's question 5 is open) ------------------------------
// Graded: a care level 0..63 weighs its sense by level / 63 (careWeight). A yes/no care is the
// subset {0, 63}. Every rule of care is here, so narrowing it to a bit changes only these: the
// weight (careWeight), the range a file may hold (careLevelValid) and the copy (copyCareLevel).
inline constexpr std::uint8_t kCareLevelMax = kSignalBitMask;  // a 6-bit register (D116), 0..63
inline std::uint8_t careLevelFromBit(bool cares) { return cares ? kCareLevelMax : 0; }
inline bool careLevelValid(std::uint8_t level) { return level <= kCareLevelMax; }
// The care weight in level units (an integer 0..63; c = careWeight / 63): kept in integer units so
// a sum of care weights is exact.
inline unsigned careWeight(std::uint8_t level) { return level; }
// A care level's copy error (one draw): graded, the level jitter (jitterLevel, +-1 at the rate).
std::uint8_t copyCareLevel(std::uint8_t level, float rate, Rng& rng);

struct RegisterTemplate {
  // Per input slot (own signal, then one per socket) and per sense: the expected level and the
  // care level (D202; D165's pattern and care bits converted as 63 x bit). match = 1 - sum c |x -
  // e| / sum c over the present slots and their carried senses (x the received field's fraction
  // of its width, e = expected / 63, c = care / 63; a slot with no delivery, a sense not carried:
  // left out; no care at all: 0). Copy: see copyGenomeWithEntropy.
  SlotSenseLevels expected = SlotSenseLevels(kRegisterInputSlots, SenseLevels{});
  SlotSenseLevels care = SlotSenseLevels(kRegisterInputSlots, SenseLevels{});
  // Routing: the valve on each socket while this template wins, a level 0..63 (D116); the push
  // applies valveDrive(level) = level / 63. A valve copies exactly unless a mutation event fires
  // (probability = the copy's jitter rate, kEntropyRate at the world's dial, per valve per copy);
  // then it moves one level up or down with equal chance, reflecting at 0 and 63 (0 -> 1,
  // 63 -> 62): the level jitter (jitterLevel, D60's old signal loss).
  SocketLevels drive = SocketLevels(kRegisterSocketCount, 0);
  // Emission pattern (D73, D107, 2026-11-29): a heritable 3-byte pattern (an RGB triplet) on the
  // field byte scale, laid in a cycle while this template wins: the bytes a vent or an open axon
  // emits carry these values in order, continuing where the cell's last emission left off
  // (SkeletonNode::emissionPhase). The values are kept on 1..255, the bytes that exist (Paul: 0
  // fails to exist, 1 is the step before, 255 is pure). Energy is the bytes' value
  // (units x kStorageUnitFieldValue), so the pattern sets only how the energy is cut: a dim
  // pattern lays many cold bytes, a bright one few hot ones. Gen-0 (1, 1, 1): the darkest grey
  // that exists. Copy: like an expected byte, additively by up to the jitter rate of the field byte
  // scale (255), kept on 1..255.
  std::array<float, 3> emission{1.0f, 1.0f, 1.0f};
};
// The emission pattern's length (D73): an RGB triplet.
inline constexpr std::size_t kEmissionPatternBytes = 3;

// The template stack. An empty stack pushes nothing.
struct EnergyRegister {
  std::vector<RegisterTemplate> templates;
};

// --- Gene precision (D121, 2026-11-29, Paul) ------------------------------------------------
// Every real-valued heritable gene is held to at most kGeneDecimalPlaces decimal places: after
// every operation that writes one (a copy's jitter and its mutations, the gen-0 spawn jitter and
// seeds, a genome loaded) it is set to the float nearest round(x x 10^6) / 10^6, ties away from
// zero, deterministically (no draw). Integer genes (valve and signal levels, sockets, ids) are not
// real and are unaffected. One helper (geneDecimal) for every real gene, applied by the walkers
// below over every real field of a Genome (holdGeneDecimals) and of a spawned body
// (holdBodyGeneDecimals), each written by structured binding with the struct's exact field count
// so a new field does not compile until it is walked. GenomeIO writes real genes as exactly this
// text (geneDecimalText) and reads them back to the same float.
inline constexpr int kGeneDecimalPlaces = 6;  // Paul's ruling (D121), not a tuned value
// The text "[-]i.dddddd" of round(|x| x 10^6) (ties away from zero), the sign kept (-0 too);
// for |x| >= 2^23 (a whole number already) its "%.6f" text. Finite x only.
std::string geneDecimalText(float x);
// The float nearest a decimal text (std::from_chars, round to nearest; no locale).
float geneTextToFloat(const std::string& text);
// The float nearest geneDecimalText(x) (x itself if not finite). Idempotent.
float geneDecimal(float x);

// --- Socket types (D71, D72, 2026-11-27, approved by Paul) ------------------------------------
// Every socket of every cell carries one heritable type: the life form's building blocks. The
// type decides what a drive on that socket does (stem::push):
//   - Junction:  holds a bone and axon to a neighbour. With an axon there the drive pushes along
//                it; with none (a planned neighbour not built yet, or a broken bond) it moves
//                nothing and the energy stays with the sender.
//   - Vent:      emits into the water (D71, D73, D107): drive x kAxonChannelCapacity units of the
//                cell's store a tick; kEntropyRate of them is entropy, the rest leaves at the
//                socket as a tape in the winning template's emission pattern, its value the
//                units' value. A closed vent (drive 0) is sealed.
//   - BudSite:   pushes collect in a sac, which builds a placenta (fruiting). The only type on
//                which a sac can form; the cord leaves from it.
//   - Flagellum: a vent that pushes (D74, D103, D107): drive x kAxonChannelCapacity units a tick
//                are spent at the socket as work (entropy); kFlagellumThrustEfficiency of them is
//                thrust away from the socket while the cell is wet, and the wake parcel behind the
//                socket takes the equal and opposite impulse.
// An axon already in a socket carries the drive whatever the type (the type rules what an empty
// socket does). Gen-0 seed: every socket holding a bond is a junction, the computer's socket
// kComputerBudSiteSocketSeed is its bud site, every other socket a vent. Copy: exact unless a rare
// event fires, per socket per copy with probability GenomeCopyRates::structural (kEntropyRate);
// then it becomes one of the other three types with equal odds. A planned bond whose socket is no
// longer a junction re-seats at the nearest junction with room, or fails (Genome.cpp).
enum class SocketType : std::uint8_t { Junction = 0, Vent = 1, BudSite = 2, Flagellum = 3 };
inline constexpr std::size_t kSocketTypeCount = 4;
// A cell's socket types, one per socket in its own count (D98); the length is its socket count
// (D92).
struct SocketTypes : std::vector<SocketType> {
  using std::vector<SocketType>::vector;
  void fill(SocketType t) { std::fill(begin(), end(), t); }
};
// Every socket a vent, at the base count (the default of a cell nothing has seeded).
// (A function, not a global: a dynamically initialised global would race static initialisation.)
inline SocketTypes allVents(std::size_t count = kRegisterSocketCount) {
  return SocketTypes(count, SocketType::Vent);
}

// The sense cone (D94, 2026-11-27, Paul): taste's disc narrowed into a cone fixed to the cell
// (in the body frame: the cell has no rotation of its own). Every cell carries the three genes;
// only the perceptor's capacity reads them (capacity::senseCostPerTick, Capacities.cpp). Price
// per area as taste (D42): a cone of half-angle h and range r costs
// kTasteBaseCostPerTick x (h r^2) / (pi r_taste_seed^2). Gen-0 seeds, derived (no constants):
//   half-angle  kPerceptorFocusHalfAngle (pi/4: a 90-degree cone, a quarter of the disc);
//   range       the taste seed radius x sqrt(pi / half-angle) (2 x 0.84 = 1.68 world units):
//               the taste seed disc's area, so the seed cone costs what taste's seed does;
//   direction   toward where the cell's placenta is built (seedGen0CellGenes, Genome.cpp).
inline float senseConeRangeSeedFactor(float halfAngle) {
  return kStemTasteRadiusSeedFactor * std::sqrt(3.14159265f / halfAngle);
}

// Per-locus genes (one per cell). Type is in the morphology locus with the same id.
struct LocusGenes {
  std::uint32_t locusId = 0;
  float activationBias = 0.5f;
  // Passive taste radius in cell sizes (D42, 2026-11-25); copied with multiplicative jitter.
  float tasteRadiusFactor = kStemTasteRadiusSeedFactor;
  // Sense cone (D94): direction (radians, a signed turn from the cell's socket 0, counted in its
  // hand: its local frame, D98, LocalFrames.hpp; additive jitter), half-angle (radians, multiplicative jitter, kept in [0, pi]) and
  // range (cell sizes, multiplicative jitter, >= 0).
  float senseConeDirection = 0.0f;
  float senseConeHalfAngle = kPerceptorFocusHalfAngle;
  float senseConeRangeFactor = senseConeRangeSeedFactor(kPerceptorFocusHalfAngle);
  EnergyRegister energyRegister;
  // The type of each of the cell's sockets (D71), indexed in the cell's own count (D98). Every
  // socket a planned bond occupies is a junction (normaliseSocketTypes). Its length is the cell's
  // socket count (D92): socket i of n sits at i x 360/n degrees from socket 0, counted in the
  // hand (D100, LocalFrames.hpp). Gen-0 seed: kRegisterSocketCount (8). Copy: per socket, one
  // structural event at the structural rate (duplication, deletion or insertion of a socket; rule
  // in Genome.cpp, applySocketCountErrors), drawn last.
  SocketTypes socketTypes = allVents();
  // Fruiting factory (D33, 2026-11-26): the store the placenta moves into this cell when it
  // builds it (bytes, rounded). Gen-0 seed: the old fixed child endowment
  // (kParthenogenesisChildEndowmentBytes) water-filled across the cells by capacity. Negative =
  // never seeded (a body made without finalizeSpawn); extractGenome then seeds it.
  float startingStore = -1.0f;
  // The mouth's largest bite (Paul 2026-11-29): the most field bytes one bite takes, in bytes. Every
  // cell carries it; only a mouth's bite reads it (capacity::biteBytes, rounded to whole bytes and
  // kept on 1..kEnergonMaxBytesPerBlob). Seed kChompFieldBytes (32, the old fixed ceiling). Copy:
  // multiplicative jitter at the dial, reflected at 1 and at kEnergonMaxBytesPerBlob (64), on a
  // stream of its own per cell (forked from the copy's stream without advancing it, so no other
  // gene's copy error moved). Stored as a real value (like startingStore, also in bytes), so a
  // small dial still moves it; the bite takes the rounded value. Not priced yet (Paul is
  // deciding: capacity::biteRentPerTick).
  float biteBytes = static_cast<float>(kChompFieldBytes);
  // Cell grace (D134, Paul 2026-11-29): the cell dies when its debt passes this gene x its whole
  // upkeep a tick (stem::cellUpkeepPerTick); the axons' rule (D133). Gen-0 seed 3 (a made-up
  // seed, D68-style, that search and evolution move), jittered at spawn. Copy: multiplicative
  // jitter at the dial, appended after every other draw of the copy (the loci in genome order,
  // then the placenta's cell), so no other gene's draw moved. Positive (floor 0).
  float cellGraceGene = 3.0f;
  // Self weight (D148, Paul 2026-11-30): the weight of the cell's own state byte in its activation
  // (stem::computeActivations), a duplication of its interoception: the level it already secretes
  // on its axons and reads in its register's own slot (D57), read as a deviation from its own
  // recent mean (by the logic each inbound axon's byte is read with). Every cell type alike (D5).
  // Seed 0 on every cell (gen-0 and files written before it: activation as before); no spawn
  // jitter. Copy: signed, additive jitter at the dial like believeWeightGene, kept on [-1, 1],
  // appended after every other draw of the copy. Heritable only: no lifetime learning (D7's rule
  // needs per-axon rule genes and a trace a cell's own byte does not have).
  float selfWeight = 0.0f;
  // Sense thresholds (D165, replacing D162's attention weights and the fill weight): one level
  // 0..63 per signal bit but touch's (senseThresholdSlot; touch is yes or no, 2026-12-02). Seed senseThresholdSeed() on every sense (gen-0, and a
  // file written before D165). Copy: like a valve (D116), at the copy's jitter rate per threshold
  // a mutation event moves it one level up or down, reflecting at 0 and 63; appended after every
  // other draw of the copy.
  SenseThresholds senseThresholds = seedSenseThresholds();
  // Store ceiling (D194, Paul 2026-12-05): the most bytes the cell's store (and its tank, D157) may
  // hold, in bytes, an integer gene held as a real value (like startingStore; always a whole
  // number: the copy rounds it). Read by the computer, actuator and perceptor
  // (capacity::storeCapacity): their fill bit reads their store against it (D165, D191). The
  // mouth keeps its symmorphosis rule and the placenta its own capacity gene: inert on them (0).
  // In a recipe it is the GESTATION ceiling: a child cell is built with it, and the program's
  // adult SET ceiling (after the launch loop, before BIRTH) flips it to the adult size. Seed
  // (the conversion, gestationValues, derived, no new constant): the recipe's starting store, at
  // least 1, so a child cell is born holding exactly its ceiling (born full). 0: none (a cell no
  // recipe ceiling built: the organism's legacy cap-factor rule, capacity::legacyStoreCeiling).
  // Copy: multiplicative jitter at the dial, rounded, at least 1 (0 stays 0), on a stream of its
  // own per cell forked from the copy's stream (no other gene's draw moved).
  float storeCeiling = 0.0f;
};
// The bite gene's range (bytes): one byte to kEnergonMaxBytesPerBlob.
inline constexpr float kBiteBytesMin = 1.0f;
inline constexpr float kBiteBytesMax = static_cast<float>(kEnergonMaxBytesPerBlob);

// Per-axon genes (directed edge between two loci). Every axon is also a bone (2026-11-26,
// AxonBones.hpp): its rest length, its direction and its muscle flag are genes here too.
// Unended axons are heritable (D102, 2026-11-28): a gene with dstLocusId 0 has no target. It is
// placed with its source cell and grows from its source socket along its bone direction to its
// reach (its rest length) by ray cast (D99, AxonGrowth.hpp); if it meets nothing it stays an open
// pipe. Copied, jittered and mutated like every axon gene (a reversal has no other end and is
// lost); it holds no bond, so it makes no junction and never migrates.
// D207 (Paul 2026-12-07): the growth share's gen-0 seed, half (level 32 of 63; Paul approved
// "half"). A genome written before the gene loads with it.
inline constexpr std::uint8_t kGrowthShareSeed = 32;
struct AxonGenes {
  std::uint32_t srcLocusId = 0;
  std::uint32_t dstLocusId = 0;
  float believeWeightGene = 0.0f;
  float believeLearnRate = 0.0f;
  float ruleA = 0.0f;
  float ruleB = 0.0f;
  float ruleC = 0.0f;
  float ruleD = 0.0f;
  float feedWeightGene = 0.0f;
  float feedLearnRate = 0.0f;
  // Grace (D95, D133): how much unpaid rent this axon tolerates before it is pruned, in ticks of
  // its paying cell's whole upkeep, length-scaled (stem::axonGraceBytes). Positive; gen-0 seed 3
  // (axonGenesAtSeed: three ticks of its cell's spending); this default (1) is only for
  // axons built without genes. Copied with multiplicative jitter, drawn after every other draw
  // of the copy.
  float upkeepGraceGene = 1.0f;
  // Bone genes. Rest length (world units, its planned length; a WIRE's reach); whether the joint
  // follows the fibre bundle. Seeds: the gen-0 bones (AxonBones.hpp). No direction gene (D185,
  // Paul 2026-12-04: a bone grows radially outward from its socket, perpendicular to the
  // membrane): every bone runs along its source socket's direction (radialBoneTurn). Until D185 a
  // bone-angle gene (a turn from the source's socket 0) was carried, jittered and saved, but no
  // build since the program (D177) laid a bone at it.
  float boneRestLength = nominalBoneLength(kWorldCellSize);
  bool boneMuscle = false;
  // The socket each end sits in on its cell, in that cell's own count (D98;
  // 0..that cell's socket count - 1; kNoSocket = not seated).
  // Discrete, copied exactly; a structural error that gives a cell a new neighbour seats its new
  // end in the nearest free socket (normaliseAxonSockets). See AxonBones.hpp.
  std::uint8_t srcSocket = kNoSocket;
  std::uint8_t dstSocket = kNoSocket;
  // Signal layout (D202): bits per sense on this axon's 32-bit word (see SignalLayout). Seed and
  // conversion: width 1 per sense. Copied with the axon's other genes.
  SignalLayout layout = seedSignalLayout();
  // Growth share (D207, Paul 2026-12-07): of what its sending cell pushes into it while it grows
  // (drive x bandwidth), the share (level / 63) that builds it; the rest flows on to its target,
  // and the part of the share its growth does not need stays with the sender (AxonGrowth.hpp,
  // stem::push). An integer register 0..63 like a valve (D116): copied exactly, moved +-1 level at
  // the copy's jitter rate (jitterLevel). Seed kGrowthShareSeed (32).
  std::uint8_t growthShare = kGrowthShareSeed;
};

// Handedness (D67, 2026-11-27, Paul): an organism-wide, heritable sense of turn for the body's
// geometry, separate from tumbleChiralityBias (steering). Clockwise runs right (Paul, 2026-11-28):
// north -> east on the body's own compass, a positive turn of the link frame; anticlockwise
// (widdershins) runs left. Since D98 (2026-11-28,
// local frames, LocalFrames.hpp) it is the direction every cell counts its sockets in: right-
// handed cells count clockwise from their socket 0, left-handed anticlockwise. Every socket
// index, outbound bone turn and cone turn a cell holds is read in that count, so a flip builds
// the mirror-image body (snail coiling). The searches and ties of D67 run along the count (a new
// locus's socket search, nearestFreeSocket's tie), which is right: clockwise, left: anticlockwise,
// as before. Gen-0 seed: right. Copy: flips with
// probability GenomeCopyRates::structural (kMisalignmentRate = kEntropyRate) per copy, one draw.
// Since 2026-11-27 (e) the draw is made just before the structural errors (it was the last draw),
// so every seating in the copy uses the child's hand.
enum class Handedness : std::uint8_t { Right = 0, Left = 1 };

// Organism-wide genes.
struct OrganismGenes {
  float peripheralStoreCapFactor = 1.0f;
  float hubStoreCapFactor = 1.0f;
  float tumbleRateFactor = 1.0f;
  float tumbleTurnFactor = 1.0f;
  float tumbleChiralityBias = 0.0f;
  float perceptorLightWeight = 0.5f;
  float eligibilityTicks = 1.0f;
  float forgetTicks = 1.0f;
  Handedness handedness = Handedness::Right;
};

// --- Fruiting factory genes (D33, 2026-11-26) -------------------------------------------------
// The genome builds its own factory: the cord and placenta of a bud are built from the bud's own
// (copied) genome, and the placenta builds the child in the genome's build order with the
// genome's per-cell starting stores. Gen-0 seeds are the values the factory used before these
// were genes, so an exact copy behaves as before.

// Axon genes at their gen-0 seed values (unjittered); src/dst unset.
AxonGenes axonGenesAtSeed();
// The placenta's default socket count (Paul 2026-12-24; until then every cell's base, 8): the two
// it uses, socket 0 the join to the mother and socket 1 the cord. A seed only: heritable, and
// mutation adds, removes and retypes sockets as on any cell (D92, D71). Every other cell's base
// stays kRegisterSocketCount.
inline constexpr std::size_t kPlacentaSocketSeed = 2;
// The placenta's per-cell genes before a gen-0 body seeds them: a default stem cell whose
// register is the computer's hungry / full pair with every drive 0 and its two sockets junctions.
// A spawned gen-0 body seeds them from its own plan (seedGen0FruitingGenes, Question 12 revisited
// with socket types, 2026-11-27): junctions on the placenta's sockets toward its cord and toward
// the child's first cell, the only cell it feeds (D89; plannedPlacentaSockets), the hungry drive
// 1.0 (level 63) on the latter, 0 on every other drive; no bud site.
LocusGenes placentaCellGenesAtSeed();
// Its default taste radius (Paul 2026-12-24: taste dialled down in the default plan): the seed
// radius x sqrt(kEntropyRate), so its disc, and what it pays, is the entropy rate's share of a seed
// sense: the price of the cheap specialties (D136, D162). Not 0: the gene copies by
// multiplication, so 0 could never grow back.
float placentaTasteRadiusSeed();

// The placenta's join to the mother (placenta on the mother, Paul 2026-12-19): the placenta grows
// out of the budding cell at its bud site, held there by a bone plus an axon fixed at one world
// cell width (kWorldCellSize, touching; no length gene: the cord's restLength gene of budding-v1 is
// dropped). File key "join" (genome format /10; "cord" in /9 and before, when it was named for the
// long cord of budding-v1). The cord proper (placenta -> the child's first cell) is
// PlacentaGenes::cord.
struct JoinGenes {
  // The hub socket the join tries first; it binds to the first free socket from here upward
  // (cyclic). Seed 0: the lowest free socket, which is the old rule.
  std::uint8_t exitSocket = 0;
  // The join axon's genes (src/dst unused): its bandwidth, layout, grace and rules. Seed: the axon
  // gene seeds. (Until 2026-12-19 the genes of the long cord hub -> placenta.)
  AxonGenes axon = axonGenesAtSeed();
};

// The read head's decay molecule (Paul 2026-12-24): a strand of N bytes on the placenta's read head,
// a heritable timeout (BudState::headStrand; build::decayHeadStrand). N counts bytes. A genome
// with none (kNoHeadStrand: every file written before the gene) has no timeout and gains none by
// copying.
inline constexpr std::int32_t kNoHeadStrand = -1;
// Seed (Paul 2026-12-24, his two-thirds rule on measured pregnancies): the strand whose mean time to
// zero is nearest shortest + 2/3 x (longest - shortest) of the longest gap between commands done in
// 122 four-type births (four 56-day worlds of the voyage crew): 10.46 days.
inline constexpr std::int32_t kHeadStrandSeed = 789;
struct PlacentaGenes {
  // The placenta's own store capacity (bytes). Seed: kStemCellStorageMaxBytes, the capacity an
  // placenta had before it was a gene (4 reserve units = 4 x 48 stem-cell days = 345,600 B).
  float storeCapacity = static_cast<float>(kStemCellStorageMaxBytes);
  // Its per-cell genes (locusId and startingStore unused). Seed: a default stem cell with the
  // computer's register pair, every drive 0 (placentaCellGenesAtSeed).
  LocusGenes cell = placentaCellGenesAtSeed();
  // The cord (Paul 2026-12-19): the one feed line from the placenta to the child's first cell
  // (its mouth), built by the program's first GROW off the placenta and paid by the placenta (the
  // sender, D86). Its genes and length (boneRestLength: the feed length, placentaFeedLength). File
  // key "cord" (genome format /10; "feedAxon" in /9 and before). (Src/dst unused.) Seed: the axon gene seeds.
  AxonGenes cord = axonGenesAtSeed();
  // The strand's length N, bytes (kNoHeadStrand: none). Copy: a factor in [1 - r, 1 + r] at every
  // copy, whole bytes by stochastic rounding, never below 0 (a 0 stays 0); on a
  // stream of its own. Its price rises with it: N units when it is built, and every rotted byte made
  // again (build::restoreHeadStrand). File key "headStrand", written only when there is one.
  std::int32_t headStrand = kHeadStrandSeed;
};

struct FruitingGenes {
  JoinGenes join;
  PlacentaGenes placenta;
  // Build order: the locus ids in the order the placenta builds them (a permutation of the
  // morphology's loci once normalised). Seed: the body's node order, the old order. On a body
  // the ids are node ids (a born child's node ids are its locus ids).
  std::vector<std::uint32_t> buildOrder;
};

// Lineage (D129, Paul 2026-11-29): generations live on the plan (the zygote, D123). A gen-0 plan
// is generation 0; a bud's plan is its budding cell's plan's generation + 1 (so every child of one
// parent is one cohort), with that plan's id as its parent. The plan id is world-unique, given
// when the plan first enters a world (0 until then: CellPopulation's identity pass, Identity.hpp);
// a plan loaded with an id keeps it. Not genes: a copy keeps them (budGenome writes a bud's), a
// split or a fusion changes no plan. Saved and loaded with the genome (GenomeIO).
struct PlanLineage {
  std::uint32_t generation = 0;
  std::uint64_t planId = 0;
  std::uint64_t parentPlanId = 0;  // 0: none (gen-0)
};

// --- The build program (D173, D177; Paul 2026-12-04) ------------------------------------------
// The build plan is a parts library plus a program (design claude/design/developmental-genome-v1.md
// v2; the interpreter is src/sim/BuildProgram.hpp). The program's data types live here because
// the Genome holds the program; the machine that runs it is BuildProgram's.
//
// The parts library is the Genome's own records, by index:
//   - cell recipe i < loci.size(): locus loci[i] (today's per-locus genes); recipe loci.size():
//     the placenta's cell (fruiting.placenta.cell; never grown by the program: D146). A cell
//     recipe's planned bone length at socket s (length[@]) is the rest length of its first
//     outbound axon gene seated at s (recipePlannedLengths); no gene there: none planned. So a
//     planned length is an axon gene's bone length and copies exactly as it does today.
//   - axon recipe j < axons.size(): axon gene axons[j] (today's axon genes; its ends are the old
//     builder's and are ignored by the program); recipe axons.size(): the placenta's feed axon.
// Recipe names (for files and reports; not stored): cells by kind ("mouth", "actuator", ...; a
// second of a kind "#2", ...), "placenta"; axons "kite" (recipe 0; a historical name only: the
// kite program that wired with it is deleted, D183), "axon#2" .. "axon#n", "feed".
//
// The build tree is the program's (D177): each locus hangs off the cell the head stood on when the
// program first grew it (programGrowths). It is no longer guessed from bone lengths when the
// genome carries a program (chooseBuildAttach); a genome with no program (a body read by
// extractGenome, a test genome) still uses the guess.
namespace build {

enum class Op : std::uint8_t {
  // The 17 operations of design section 4, and RX (added 2026-12-04).
  Ptr,    // PTR k: turn the pointer by k sockets (wraps by the cursor cell's socket count)
  To,     // TO: step across the pointer socket to the cell bonded there (fizzles if none)
  Back,   // BACK: step to the cell the cursor grew from (across its socket 0; fizzles if none)
  Grow,   // GROW r, a
  Wire,   // WIRE a
  Bit,    // BIT b        (test)
  Is,     // IS t         (test)
  Has,    // HAS [a]      (test; a: the axon recipe whose reach is looked along, default 0)
  Kind,   // KIND k       (test)
  Ge,     // GE g, v      (test)
  Do,     // DO: execute the next instruction only if the flag is set
  Jmp,    // JMP t
  JmpIf,  // JMP? t
  Set,    // SET g, v
  Add,    // ADD g, d
  Loop,   // LOOP n {
  Birth,  // BIRTH
  Rx,     // RX b (test): bit b of the signal arriving at the pointer socket
  // Structure (instructions of the program, executed like the others).
  Label,    // LABEL t (a no-op when executed)
  LoopEnd,  // } closing the innermost open LOOP
  // D238 (Paul 2026-12-11; design claude/design/recombination-v1.md): SEP, the segment delimiter.
  // No arguments; executed, it does nothing but pay the instruction price (as LABEL does) and the
  // head moves on. It is not a LABEL: no jump targets it. Under copying the program's segments
  // (the runs a SEP opens, copyProgramWithEntropy) are the copy bins, and SEP is copied, mutated,
  // duplicated, deleted and inserted like any other instruction.
  Sep,
};
inline constexpr int kOpCount = static_cast<int>(Op::Sep) + 1;

enum class TestMode : std::uint8_t { If, And, Or };
inline constexpr int kTestModeCount = 3;

// A gene of the cursor cell, addressed from where the head stands (design section 3).
// Ceiling (D194): the cursor cell's store ceiling (bytes), a whole-cell gene (no socket, no
// template).
enum class GeneKind : std::uint8_t { Type, Length, Drive, Threshold, Ceiling };
inline constexpr int kGeneKindCount = 5;
struct GenePath {
  GeneKind kind = GeneKind::Type;
  int offset = 0;  // socket offset from the pointer (@ + offset), for type, length, drive
  int index = 0;   // drive: template t (from the top of the stack, templates[0]); threshold: sense bit
};

struct Instruction {
  Op op = Op::Label;
  int a = 0;        // PTR k; GROW r; WIRE a; HAS a; BIT b; IS t; KIND k; LOOP n; LABEL / JMP t
  int b = 0;        // GROW a
  float value = 0;  // SET v; ADD d; GE v
  GenePath gene;    // SET, ADD, GE
  TestMode mode = TestMode::If;
  bool invert = false;  // NOT
  int line = 0;         // the design's line number (Appendix A), for reports only (not a gene)
};

using Program = std::vector<Instruction>;

// Which fields an operation reads (the rest are held at their defaults: canonicalInstruction).
bool opIsTest(Op op);
bool opUsesA(Op op);
bool opUsesB(Op op);
bool opUsesGene(Op op);  // gene and value
bool opIsLabelled(Op op);  // LABEL, JMP, JMP?: `a` is a 4-bit template
// The instruction with every field its operation does not read reset to its default, a label
// template masked to 4 bits (`line` kept). Every program a genome holds is canonical.
Instruction canonicalInstruction(Instruction in);
// Field-for-field equality, reals compared bit for bit (`line` included).
bool sameInstruction(const Instruction& x, const Instruction& y);
bool sameProgram(const Program& x, const Program& y);

inline constexpr int kLabelTemplateBits = 4;
inline constexpr int kLabelTemplateMask = (1 << kLabelTemplateBits) - 1;
// The template a LABEL must carry for JMP t to land on it (its complement).
inline constexpr int complementTemplate(int t) { return ~t & kLabelTemplateMask; }
// The jump's landing (Tierra, Ray 1991): the index of the nearest LABEL carrying the complement of
// `templ`, searching outward from `from` (forward first at equal distance), or -1 (fizzles).
int findLabel(const Program& program, int from, int templ);

}  // namespace build

struct Genome {
  StemAssemblyPlan morphology;
  std::vector<LocusGenes> loci;  // same order as morphology.loci
  std::vector<AxonGenes> axons;
  OrganismGenes organism;
  FruitingGenes fruiting;
  PlanLineage lineage;
  // The build program (D173): run by the builder head during gestation (BuildProgram.hpp). Empty:
  // a genome with no program (built by the old builder alone; its tree guessed).
  build::Program program;
};

// --- Recipes and the program's build tree (D173, D177) --------------------------------------
std::size_t cellRecipeCount(const Genome& genome);  // loci + the placenta's cell
std::size_t axonRecipeCount(const Genome& genome);  // axon genes + the feed axon
std::size_t placentaRecipeIndex(const Genome& genome);  // == loci.size()
std::size_t feedRecipeIndex(const Genome& genome);      // == axons.size()
std::string cellRecipeName(const Genome& genome, std::size_t recipe);
std::string axonRecipeName(const Genome& genome, std::size_t recipe);
int cellRecipeByName(const Genome& genome, const std::string& name);  // -1 if none
int axonRecipeByName(const Genome& genome, const std::string& name);  // -1 if none
// A cell recipe's planned bone length per socket (its own count; < 0: none planned): the rest
// length of its first outbound axon gene (a capped one, not to itself) on each socket; the
// placenta's: the feed length (placentaFeedLength) at the plan's feed socket.
std::vector<float> recipePlannedLengths(const Genome& genome, std::size_t recipe);
// The axon genes of an axon recipe (its ends cleared: srcLocusId, dstLocusId 0, sockets
// kNoSocket); the feed recipe's reach is the feed length and it is never a muscle.
AxonGenes axonRecipeGenes(const Genome& genome, std::size_t recipe);

// The program's build tree (D177): a dry run of the head over the plan (no geometry, no store),
// recording, for each locus the program grows, the cell the head stood on when it first grew it
// (0: the placenta) and that cell's socket. The dry run starts on the placenta, pointer on its
// cord (socket 0), and executes the program as the machine does with these readings of what only
// a body would know: one cell per locus (a second GROW of a grown recipe, or of the placenta,
// fizzles); GROW needs the pointer socket free and a length planned there; WIRE bonds where the
// plan has an axon gene with an end on the pointer socket to a grown cell (else it stays loose);
// HAS is true where WIRE would bond; TO and BACK follow the bonds made; BIT and RX read nothing
// (a bud's signals are not known before it lives: false); IS, KIND and GE read the recipe genes
// as SET and ADD leave them. It stops at BIRTH, off the end, when every locus is grown, or when
// the head's state and the body's discrete state repeat (lengths are not part of that state: a
// loop that only lengthens bones stops there). No draws.
struct ProgramGrowth {
  std::uint32_t locusId = 0;
  std::uint32_t parentId = 0;  // 0: the placenta
  std::uint8_t parentSocket = kNoSocket;
};
std::vector<ProgramGrowth> programGrowths(const Genome& genome);
// D181: each locus's settable genes as the program leaves them at BIRTH: the same dry run, as if
// born (D187: BIT fill and RX fill read true, as BuildMachine::setAsIfBorn reads them; every other
// signal false), run on past the growth to BIRTH, SET and ADD applied to the cells it grew. Empty
// when the run never reaches BIRTH (off the end, or the state repeats). No draws.
struct ProgramCellValues {
  std::uint32_t locusId = 0;
  SocketTypes types;
  std::vector<SocketLevels> drives;  // per template
  SenseThresholds thresholds{};
  std::uint32_t ceiling = 0;  // D194: the store ceiling (0: none)
};
std::vector<ProgramCellValues> programBirthValues(const Genome& genome);
// D194: where that same dry run (as if born) stands when it reaches BIRTH: the BIRTH
// instruction's index, the cursor's locus (0: the placenta) and the pointer (in the cursor cell's
// count). `reached` false when the run never reaches BIRTH. No draws.
struct ProgramBirthHead {
  bool reached = false;
  std::size_t pc = 0;
  std::uint32_t cursorLocus = 0;
  std::uint8_t pointer = 0;
};
ProgramBirthHead programBirthHead(const Genome& genome);
// Paul 2026-12-24 (the two-socket placenta's converter): every instruction the program's head can
// reach executing in that dry run, following both answers of every signal test (BIT, RX), each with
// the cell it ran on (its locus, 0: the placenta; its socket count) and the pointer before and
// after; each distinct step once. False (no program, or more than `maxStates` states met: the
// list is then incomplete). No draws.
struct ProgramHeadStep {
  std::size_t pc = 0;
  std::uint32_t cursorLocus = 0;
  std::size_t sockets = 0;
  std::uint8_t pointerBefore = 0;
  std::uint8_t pointerAfter = 0;
};
bool programHeadSteps(const Genome& genome, std::size_t maxStates,
                      std::vector<ProgramHeadStep>& out);

// Entropy of the copy: the world's rates (worldCopyRates, D138); tests may pass zero (no
// entropy). No default: a copy's rates are always given (a world's, or a test's).
struct GenomeCopyRates {
  GenomeCopyRates(float jitterRate, float structuralRate)
      : jitter(jitterRate), structural(structuralRate) {}
  float jitter;      // multiplicative ±rate; additive ±rate for signed genes
  // The structural rate: per segment of the program (D238: the runs between SEPs), its one trial,
  // and in a breached segment per instruction its point change or duplication / deletion /
  // insertion (D184); per template, per socket and per socket count of the recipes; one
  // handedness flip and one shift of the cord's exit socket per copy. Since D180 (2026-12-04) it no
  // longer duplicates, deletes or inserts loci or axon genes, reverses axons, transposes build
  // steps or migrates bonds: structure comes from the program mutating.
  float structural;
};
// A copy's rates in a world of entropy rate `entropyRate`: jitter chaosJitterRate, structural
// misalignmentRate (both the world's rate, D138).
inline GenomeCopyRates worldCopyRates(float entropyRate) {
  return GenomeCopyRates(chaosJitterRate(entropyRate), misalignmentRate(entropyRate));
}

// Make the build order a permutation of the genome's loci: ids not in the morphology (deleted)
// are dropped, repeats keep their first place, loci missing from it (new, or never ordered) are
// appended in morphology order.
void normaliseBuildOrder(Genome& genome);
// Gen-0 seed of the starting stores: every locus with no starting store (negative) gets its share
// of kParthenogenesisChildEndowmentBytes water-filled across the genome's cells by capacity.
void seedStartingStores(Genome& genome);

// Build plans (D71): every socket a planned bond (an axon end of the genome) occupies is a
// junction. No draws.
void normaliseSocketTypes(Genome& genome);

// D121: every real gene of the genome held to kGeneDecimalPlaces (geneDecimal). The genes it
// touches: per cell (the loci and the placenta's cell) activationBias, tasteRadiusFactor,
// senseConeDirection, senseConeHalfAngle, senseConeRangeFactor, startingStore, biteBytes,
// cellGraceGene, selfWeight, and per register template its emission values (its pattern and care
// bits, its drives and the sense thresholds are integer genes, D116, D165); per axon gene (the loci's, the cord's, the placenta's feed axon) believeWeightGene,
// believeLearnRate, ruleA..ruleD, feedWeightGene, feedLearnRate, upkeepGraceGene,
// boneRestLength; the organism genes
// peripheralStoreCapFactor, hubStoreCapFactor, tumbleRateFactor, tumbleTurnFactor,
// tumbleChiralityBias, perceptorLightWeight, eligibilityTicks, forgetTicks; the fruiting genes
// placenta.storeCapacity; the legacy assembly records' restLength and
// segmentAngleOffset. No draws.
void holdGeneDecimals(Genome& genome);
// D121 at a gen-0 spawn (Organism::finalizeSpawn): the same genes as the body carries them (each
// cell's, each axon's, the organism's and its fruiting genes, the assembly records), then each
// axon's learned weights restarted at their genes (as a built axon's start, buildAxon). No draws.
void holdBodyGeneDecimals(Organism& organism);

// D165: a template's 6-bit pattern from an old expected level (the numeric matching of D57 before
// it) at the given thresholds: bit b is set when lround(level) is above 0 and at least its sense's
// threshold (the old level read as each sense's reading); touch, which has no threshold since
// 2026-12-02, at the seed's (senseThresholdSeed: what every touch threshold was when the old
// levels were written, so a conversion is what it was). At the seed thresholds (all 32) every
// bit is equal: a level of 32 or more gives 0x3F, below it 0. No draws.
std::uint8_t patternFromLevel(float level, const SenseThresholds& thresholds);
// D165: a template converted from the old numeric form (expected levels per input slot, one width,
// dropped): pattern per slot from patternFromLevel at `thresholds`, care mask 0x3F on every slot
// marked wired (the own slot and each socket with an inbound axon) and 0 elsewhere (pattern 0
// there too); D202: each bit as a level (levelsFromBits, care 63). The drives and emission are
// the caller's. No draws.
void setTemplateFromLevels(RegisterTemplate& t, const std::vector<float>& expected,
                           const std::vector<bool>& wired, const SenseThresholds& thresholds);
// The input slots of a locus that are wired in `genome` (own slot, and 1 + s for each socket s
// with an inbound capped axon gene); the placenta's cell (locusId 0): every slot (its bud cells'
// return axons land on any socket). `slots` is 1 + the cell's socket count.
std::vector<bool> genomeWiredSlots(const Genome& genome, std::uint32_t locusId, std::size_t slots);
// Bit-flip copy of a 6-bit register (D165): each of the 6 bits flips with probability `rate`
// (one draw per bit; none at rate 0).
std::uint8_t flipBits(std::uint8_t bits, float rate, Rng& rng);
// (D202 step 5 retired flipSenseLevels, the 63 - level flip: the world's copy jitters levels
// since step 4 and the seed search moves them as numeric genes.)

// --- Extract --------------------------------------------------------------------------------
// Read the genome off a body: every live cell (except the ids in `exclude`, e.g. a bud still
// attached), the capped axons among them (each with its bone), every open axon of one of them with
// a free tip as an unended axon gene (D102: dst 0), and the organism genes. Learned state, stores
// and positions are not part of it.
// D181 (Paul 2026-12-04): a body built by its plan's program lives on the values the program's
// setters laid in (its adult values), while the plan's recipes hold the values it was built on (its
// gestation values). When the plan's program is read with the genome (below), a settable gene of a
// cell (a socket type, a drive, a sense threshold, its store ceiling: D194) that holds exactly the
// value the program leaves
// there at BIRTH (programBirthValues) is read back as the plan's recipe value: the build's inverse,
// so a body built from a genome and unchanged since reads back as that genome. Any other value is
// the body's. SetterRead::Body reads every value as the body holds it (gen-0's plan, read off its
// seeded body, whose seeds are its adult values: finalizeSpawn).
enum class SetterRead : std::uint8_t { Recipe, Body };
Genome extractGenome(const Organism& organism, const std::vector<std::uint32_t>& exclude = {},
                     SetterRead read = SetterRead::Recipe);

// --- Copy with entropy ----------------------------------------------------------------------
// Where the factory's placenta will sit relative to the child's plan, when known (natural births:
// the sac sits at a known bud-site socket of the hub). The placenta is one feed bone (its feed-axon
// gene, D122) from the first-built cell, back along its feed. The child grows back from its mouth (D88, 2026-11-27):
// its first cell counts from the placenta (D98), so in the genome's frame the placenta is due
// north of the first-built cell whatever `hubSocket` is (the placenta counts from its cord, so
// its own sockets do not depend on it either). The genome copy then
// judges room for a new or re-seated cell with the placenta in the layout (2026-11-27 (d), point
// b).
struct PlacentaPlan {
  bool known = false;
  std::uint8_t hubSocket = 0;
};
// What one copy did to the socket types and the bonds (telemetry; no effect on the copy).
struct GenomeCopyReport {
  int socketTypeFlips = 0;  // sockets whose type mutated
  int bondsReseated = 0;    // planned bonds that migrated to another socket (D72, 2026-11-27 (g))
  int limbsSwung = 0;       // of bondsReseated: attachment bonds, whose limb swung (2026-11-28)
  // Cells re-counted by the step because their own attachment bond moved (2026-11-28): their
  // per-socket genes and outbound bones are turned, so they no longer compare index by index.
  std::vector<std::uint32_t> lociRecounted;
  int bondsFailed = 0;      // planned bonds lost: no empty socket on the cell (axons removed)
  int axonsRemoved = 0;     // axons of the failed bonds
  // New cells (a duplication or an insertion) with no socket with room (D67): the genome is left
  // without them, and a bud made from this copy dies (D99, Q24, Paul 2026-11-28).
  int lociUnseated = 0;
  // Socket count (D92): socket records whose structural event fired, by outcome (the genome's
  // loci and the placenta's cell). A deletion of socket 0 (the attachment) or of an occupied
  // socket (an axon end of the plan sits in it) is lost.
  int socketsDuplicated = 0;
  int socketsInserted = 0;
  int socketsDeleted = 0;
  int socketDeletionsLost = 0;
  // The cells whose socket list one of those ops changed (locus ids, genome order; 0 = the
  // placenta's cell): their per-socket genes no longer compare index by index with the source's.
  std::vector<std::uint32_t> socketListsChanged;
  // Planned bonds whose socket moved to a new angle because their cell's count changed (D100),
  // and of those, the attachment bonds whose limb swung with it.
  int bondsTurnedByCount = 0;
  int limbsSwungByCount = 0;
  // The program (D173): events per instruction of the source program, by kind.
  int programPointMutations = 0;
  int programDuplications = 0;
  int programDeletions = 0;
  int programInsertions = 0;
  // The program's segments whose one trial tripped (D184, D238: segments since D238; a breached
  // segment may still copy exactly).
  int programSegmentsBreached = 0;
};
// D180 (Paul 2026-12-04): structural change comes only from the program mutating. The copy no
// longer duplicates, deletes or inserts loci, duplicates, deletes or reverses axon genes,
// transposes build steps or moves a planned bond off a mutated junction (D72/D83); those draws
// are still made, and discarded, where they were. It keeps: the template stacks' structural errors
// (D165), the handedness flip (D67), the socket types (D72's flips), the socket counts (D92), the
// cord's exit socket and every real and level gene.
// Draw order of one copy: organism, per-cell and per-axon jitter, bone jitter; the handedness
// flip (moved here on 2026-11-27 so the structural errors are seated in the child's hand); the
// structural errors (since D180 only the template stacks', and the discarded draws);
// the fruiting genes; then, appended last, one draw per socket per cell for its type (the
// genome's loci in order, then the placenta's cell), at the structural rate; the grace genes;
// then, appended last, the socket-count errors (D92: per socket per cell, the loci in genome
// order, then the placenta's cell); the cell grace genes (D134); then the self weights (D148: one
// draw per cell, the loci in genome order, then the placenta's cell); then the sense thresholds
// (D165: six per cell, same order); then every template's expected and care levels (D202 step 4:
// each by the level jitter, +-1 at the rate, on the draws D165's bit flips took, one per level
// where there was one per bit, same order; the retired numeric pattern's draws are still made,
// and discarded, where they were). No draw at rate 0. After the type draws, a planned bond whose
// socket is no longer a junction re-seats (no draws). Then, appended last (D173), the program's
// copy errors (copyProgramWithEntropy); a genome with no program draws nothing there. Then the
// store ceilings (D194) and, last, every axon gene's layout (D202: per sense, +-1 bit at the rate,
// reflecting at 0 and at the word's 32), each on its own forked stream.
Genome copyGenomeWithEntropy(const Genome& source, Rng& rng, const GenomeCopyRates& rates,
                             const PlacentaPlan& placenta = {}, GenomeCopyReport* report = nullptr);
// Structural copy errors of one template stack, as the copy applies them (D61, D165: exposed for
// tests; the seed search never calls it, Paul 2026-12-02: structure is evolution's): each template has one chance at `rate`;
// when it fires, deletion (never the last template), duplication, insertion of a novel template
// (its pattern bits redrawn) or copy (gene conversion). Rule in Genome.cpp. No draws at rate 0.
void applyRegisterStructuralErrors(EnergyRegister& reg, float rate, Rng& rng);
// The program's segments (D238, Paul 2026-12-11): the start index of each, in order. Each SEP
// opens a segment that runs to the next SEP (or the end); the instructions before the first SEP,
// if any, are the first segment. A program with no SEP is one segment; an empty program has none.
// No segment is empty. No draws.
std::vector<std::size_t> programSegmentStarts(const build::Program& program);
// The program's copy errors (D173, D184, D238; exposed for tests; the copy calls it last), at the
// entropy rate (rates.structural for each trial, rates.jitter for a real value's jitter).
// Segments are the copy bins (D238, Paul 2026-12-11, replacing D184's fixed 64-instruction blocks;
// D184, Paul 2026-12-04: like telomeres, a shield that holds until it frays): the source program
// is split into its segments (programSegmentStarts). Each segment has one trial; untripped, it
// copies exactly. A tripped segment is breached: each of its instructions (its SEP included) has
// one chance; when it fires, a point mutation (1) or a structural error (2), with equal odds.
// Every error stays inside its segment: a run is cut at the segment's end, an insertion or
// duplication is written at its position. A SEP is copied and mutated like any instruction (it
// can be deleted, duplicated, inserted, or made by a point change of an opcode), so the next
// copy's segments are the child's. Draws, in program order: a segment's trial; in a breached
// segment, per instruction its chance, then the point-or-structure coin and the operator's own
// draws.
//   1. point mutation: one of the instruction's sites, drawn
//      with equal odds, changes: the opcode (any other of the kOpCount, the instruction then made
//      canonical: the new operation keeps the arguments it shares with the old one), a test's
//      mode (either other mode) or its NOT (flipped), an integer argument one step up or down with
//      equal odds, reflecting at its bounds (cell recipe 0..cellRecipeCount-1, axon recipe
//      0..axonRecipeCount-1, sense bit 0..5, socket type 0..3, cell kind 0..4, loop count >= 0,
//      template index >= 0; a pointer turn or socket offset is unbounded: it wraps when run), a
//      label template (one of its 4 bits flipped), a gene path's kind (any other kind), or a real
//      value jittered as genes are (an integer gene's value one level, reflecting at the gene's
//      bounds, settableGenes-style; a length multiplicatively; ADD's step additively);
//   2. structure: the op is drawn with the locus and axon mix (drawStructuralOp: deletion,
//      duplication, insertion) and acts on a run: the instruction, or a LOOP with its body through
//      its matching `}` if that is in the same segment (else the LOOP alone). Deletion removes the run; duplication writes it twice; insertion writes a
//      novel instruction before it (a copy of the instruction with its opcode redrawn, as the
//      template stack inserts a novel template) and then the instruction itself.
// Real values are held to 6 decimals (D121). No draws at rate 0 or with no program.
void copyProgramWithEntropy(Genome& genome, const GenomeCopyRates& rates, Rng& rng,
                            GenomeCopyReport* report = nullptr);
// One structural copy error, as the copy applies it (exposed for tests): a duplication of
// `sourceId` / an insertion of a new locus off `sourceId`, each seated by geometry at the nearest
// socket with room in the genome's planned layout, searched around the clock in the genome's hand
// (D67; rule in Genome.cpp). Same draws as in the copy. False (genome unchanged) if the locus was
// not inserted: no socket with room, no cell to seat it on, or a ceiling.
bool duplicateGenomeLocus(Genome& genome, std::uint32_t sourceId, Rng& rng,
                          const PlacentaPlan& placenta = {});
bool insertGenomeLocus(Genome& genome, std::uint32_t sourceId, Rng& rng,
                       const PlacentaPlan& placenta = {});
// A mutated junction migrates (D72, D83; 2026-11-27 (g), corrected (h); the limb swings,
// 2026-11-28; exposed for tests; the copy calls it after the type draws): every planned bond whose
// socket at one of its cells is no longer a junction moves that end to the first empty socket of
// that cell, of any type (bud site included), searched around the clock from its old socket along
// the cell's count. The types swap: that socket becomes a junction and the vacated socket takes
// its old type (the cell's multiset of types is unchanged). An attachment bond of the build tree
// takes its limb with it: the cell hanging off it, and everything downstream, turns by the socket
// step (Paul, 2026-11-28: the cell's 0 follows its attachment bond); room is judged at placement.
// With no empty socket the bond fails and its axons are removed. Rule in Genome.cpp. No draws.
void reseatMutatedJunctions(Genome& genome, const PlacentaPlan& placenta = {},
                            GenomeCopyReport* report = nullptr);
// Socket-count copy errors (D92, D100; exposed for tests; the copy calls it last): every socket of
// every cell (the genome's loci in genome order, then the placenta's cell) has one chance at
// `rate`; when it fires the op is drawn with the structural mix (deletion / duplication /
// insertion, as for loci and axons). Rule in Genome.cpp. No draws at rate 0.
void applySocketCountErrors(Genome& genome, float rate, Rng& rng,
                            GenomeCopyReport* report = nullptr);
// One socket-count op on one locus (exposed for tests; no draws except an insertion's type and
// expected values): duplicate socket k (a copy at k + 1), insert a fresh socket at k + 1, or
// delete socket k. False if the op was lost (deleting socket 0 or an occupied socket; a count
// at the byte limit).
bool duplicateLocusSocket(Genome& genome, std::uint32_t locusId, std::uint8_t socket);
bool insertLocusSocket(Genome& genome, std::uint32_t locusId, std::uint8_t socket, Rng& rng);
bool deleteLocusSocket(Genome& genome, std::uint32_t locusId, std::uint8_t socket);

// --- Build ----------------------------------------------------------------------------------
// The attach choice of a build step (lengths only): among the built loci (`built`), the one whose
// plan edge to `locusId` is shortest (the mean rest length of the pair's axons; ties: the first in
// genome axon order). It is also the build tree the local frames follow (LocalFrames.hpp).
struct BuildAttachChoice {
  bool found = false;
  std::uint32_t attachLocusId = 0;
  float restLength = 0.0f;
};
// D177: a genome that carries a program takes the program's tree instead (programGrowths): the
// locus hangs off the cell the program grows it from, when that cell is built (restLength the
// pair's mean as before); grown off the placenta: none found (it hangs off the placenta). A locus
// the program does not grow, or whose program parent is not built yet, falls back to the guess.
// `growths`: the genome's programGrowths when the caller has them (computed here otherwise).
BuildAttachChoice chooseBuildAttach(const Genome& genome, std::uint32_t locusId,
                                    const std::function<bool(std::uint32_t)>& built,
                                    const std::vector<ProgramGrowth>* growths = nullptr);
// Where a build step places a locus (D33; the rule a fruiting build step uses, shared with the
// gen-0 factory, D59): its bones are the plan's axons between it and cells already built, and the
// edge to a built cell is the mean of those (D52). It is placed off the built cell whose edge is
// shortest (the edge the kinematic tree takes; ties: the first in genome axon order), one mean
// rest length out along the built cell's socket that holds the pair (D185: radially out of that
// socket, as GROW lays a cell; a turn from the genome's frame, the first cell's socket 0 at turn 0;
// LocalFrames.hpp; until D185 the mean of the pair's bone-angle genes). `builtNode(locusId)` gives the node a built locus is on (0 = not built, or not
// alive). found = false: no plan axon to a built cell.
struct BuildAttach {
  bool found = false;
  std::uint32_t attachLocusId = 0;
  std::uint32_t attachNodeId = 0;
  float restLength = 0.0f;
  float turn = 0.0f;
};
BuildAttach planBuildAttach(const Genome& genome, std::uint32_t locusId,
                            const std::function<std::uint32_t(std::uint32_t)>& builtNode);
const StemLocusSpec* genomeLocus(const Genome& genome, std::uint32_t locusId);
const LocusGenes* genomeLocusGenes(const Genome& genome, std::uint32_t locusId);
// A fresh cell for one locus: type and per-cell genes; empty store, zero ledger.
SkeletonNode buildCell(const Genome& genome, const StemLocusSpec& locus, std::uint32_t nodeId);
// A fresh axon carrying the gene values, its bone included (learned state at the gene). Its bone
// runs along its source socket (D185: radialBoneTurn of genes.srcSocket in `srcSocketCount`, its
// source cell's socket count; 0 when not given: the caller lays the bone).
NeuralAxon buildAxon(const AxonGenes& genes, std::uint32_t srcNodeId, std::uint32_t dstNodeId,
                     std::size_t srcSocketCount = 0);
// Gen-0 seed of a cell's per-cell genes (state-byte fuel weight, taste radius and the energy
// register; the first and last depend on its type, and the register's routing on which cell types
// sit in which of its sockets), jittered. Called where gen-0 campers are spawned, once the axons'
// sockets are seated; not in the stem core.
void seedGen0CellGenes(const Organism& organism, SkeletonNode& node, float entropyRate,
                       Rng& rng);
// Gen-0 seed of a cell's sense-cone direction (D94), unjittered: the direction from the cell to
// where its placenta is built (one bond forward of the mouth), from the body's bone geometry, as a
// turn in the cell's local frame (D98: from its socket 0, counted in its hand). No draws.
float gen0SenseConeDirection(const Organism& organism, const SkeletonNode& node);
// Seat every axon end the genome left unseated, and re-seat an end whose socket another neighbour
// of its cell already holds: twins and reverse axons to the same neighbour share its socket; any
// other end takes the nearest free socket to its bone direction in that cell's local frame
// (ties: further along the cell's count, D98). Axons keep their order; earlier ones keep theirs. A duplicated or inserted
// locus is seated by the copy itself (seatNewLocus in Genome.cpp), so this finds nothing to move.
void normaliseAxonSockets(Genome& genome);
// Gen-0 seed of the fruiting factory genes on a spawned body (no draws): the build order is its
// node order and every cell's starting store is seeded (seedStartingStores). Called at the end
// of finalizeSpawn, once the genes the capacities depend on are seeded.
void seedGen0FruitingGenes(Organism& organism);
// Write the organism genes onto an organism.
void applyOrganismGenes(Organism& organism, const OrganismGenes& genes);
// The whole body (cells, axons with their bones, organism genes; no stores, all cells at one point) built
// from a genome, with node ids = locus ids. Used to size a child's cells before it is built.
Organism buildBodyFromGenome(const Genome& genome);

}  // namespace evolab
