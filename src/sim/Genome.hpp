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

#include <array>
#include <cmath>
#include <cstdint>
#include <functional>
#include <unordered_map>
#include <vector>

namespace evolab {

class Organism;
struct SkeletonNode;
struct NeuralAxon;

enum class NeuronType : std::uint8_t { None = 0, Mouth, Perceptor, Computer, Actuator };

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
// state byte plus the state byte last received on each of its kWorldHubSocketCount sockets (an
// empty socket, or one on which nothing has been received, is left out). Each template of the
// cell's heritable stack holds an expected pattern (one value per input slot, on the state-byte
// scale 0..kNeuronConfidenceMax) with one width, and a routing vector (a drive in [0, 1] per
// socket):
//   match = exp(-mean over present slots of ((S - T) / sigma)^2)
// The best-matching template wins the tick (ties: the earlier template) and its routing vector
// is applied: every outbound axon in socket s carries drive[s] x its own bandwidth, and a drive
// on an empty socket pushes into a bud sac there (fruiting). Replaces the gate templates (T,
// sigma, s, b) of the register v1.
inline constexpr std::size_t kRegisterSocketCount = kWorldHubSocketCount;
// An axon end not seated in a socket yet.
inline constexpr std::uint8_t kNoSocket = 0xFFu;
// Input slot 0 is the cell's own state byte; slot 1 + s is socket s.
inline constexpr std::size_t kRegisterInputSlots = 1 + kRegisterSocketCount;
inline constexpr std::size_t kRegisterOwnSlot = 0;

struct RegisterTemplate {
  // Expected pattern T, per input slot (own byte, then one per socket), on the byte scale.
  std::array<float, kRegisterInputSlots> expected{};
  float width = 1.0f;  // sigma (> 0), on the byte scale
  // Routing: the drive in [0, 1] applied to each socket while this template wins. A drive copies
  // exactly unless a mutation event fires (probability = the copy's jitter rate per drive); then
  // it moves by up to ±rate and reflects off 0 and 1 (2026-11-27).
  std::array<float, kRegisterSocketCount> drive{};
};

// The template stack. An empty stack pushes nothing.
struct EnergyRegister {
  std::vector<RegisterTemplate> templates;
};

// --- Socket types (D71, D72, 2026-11-27, approved by Paul) ------------------------------------
// Every socket of every cell carries one heritable type: the life form's building blocks. The
// type decides what a drive on that socket does (stem::push):
//   - Junction:  holds a bone and axon to a neighbour. With an axon there the drive pushes along
//                it; with none (a planned neighbour not built yet, or a broken bond) it moves
//                nothing and the energy stays with the sender.
//   - Vent:      emits into the water. A closed vent (drive 0) is sealed. Venting is not built
//                yet: for now the drive moves nothing (hook in stem::push).
//   - BudSite:   pushes collect in a sac, which builds a placenta (fruiting). The only type on
//                which a sac can form; the cord leaves from it.
//   - Flagellum: thrust. Semantics not decided yet (Paul): for now the drive moves nothing (hook
//                in stem::push).
// An axon already in a socket carries the drive whatever the type (the type rules what an empty
// socket does). Gen-0 seed: every socket holding a bond is a junction, the computer's socket
// kComputerBudSiteSocketSeed is its bud site, every other socket a vent. Copy: exact unless a rare
// event fires, per socket per copy with probability GenomeCopyRates::structural (kEntropyRate);
// then it becomes one of the other three types with equal odds. A planned bond whose socket is no
// longer a junction re-seats at the nearest junction with room, or fails (Genome.cpp).
enum class SocketType : std::uint8_t { Junction = 0, Vent = 1, BudSite = 2, Flagellum = 3 };
inline constexpr std::size_t kSocketTypeCount = 4;
using SocketTypes = std::array<SocketType, kRegisterSocketCount>;
// Every socket a vent (the default of a cell nothing has seeded).
inline constexpr SocketTypes kAllVents = {SocketType::Vent, SocketType::Vent, SocketType::Vent,
                                          SocketType::Vent, SocketType::Vent, SocketType::Vent,
                                          SocketType::Vent, SocketType::Vent};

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
  // Weight of own fill vs own sense drive in the cell's state byte (per cell since gates v1).
  float stemStateFuelWeight = 0.5f;
  // Passive taste radius in cell sizes (D42, 2026-11-25); copied with multiplicative jitter.
  float tasteRadiusFactor = kStemTasteRadiusSeedFactor;
  // Sense cone (D94): direction (radians, a signed turn from the body's forward axis; additive
  // jitter, like boneAngle), half-angle (radians, multiplicative jitter, kept in [0, pi]) and
  // range (cell sizes, multiplicative jitter, >= 0).
  float senseConeDirection = 0.0f;
  float senseConeHalfAngle = kPerceptorFocusHalfAngle;
  float senseConeRangeFactor = senseConeRangeSeedFactor(kPerceptorFocusHalfAngle);
  EnergyRegister energyRegister;
  // The type of each of the cell's sockets (D71). Every socket a planned bond occupies is a
  // junction (normaliseSocketTypes).
  SocketTypes socketTypes = kAllVents;
  // Fruiting factory (D33, 2026-11-26): the store the placenta moves into this cell when it
  // builds it (bytes, rounded). Gen-0 seed: the old fixed child endowment
  // (kParthenogenesisChildEndowmentBytes) water-filled across the cells by capacity. Negative =
  // never seeded (a body made without finalizeSpawn); extractGenome then seeds it.
  float startingStore = -1.0f;
};

// Per-axon genes (directed edge between two loci). Every axon is also a bone (2026-11-26,
// AxonBones.hpp): its rest length, its direction and its muscle flag are genes here too.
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
  float stpUse = 0.0f;
  float stpRecoveryTicks = 0.0f;
  float stpFacilitationTicks = 0.0f;
  // Grace (D95, 2026-11-27): how much unpaid rent this axon tolerates before it is pruned, as a
  // multiple of its length-scaled grace amount (stem::axonGraceBytes). Positive; seed 1 (the
  // grace every axon had before). Copied with multiplicative jitter, drawn after every other draw
  // of the copy.
  float upkeepGraceGene = 1.0f;
  // Bone genes. Rest length (world units); direction src -> dst as a turn from the body frame;
  // whether the joint follows the fibre bundle. Seeds: the gen-0 bones (AxonBones.hpp).
  float boneRestLength = nominalBoneLength(kWorldCellSize);
  float boneAngle = 0.0f;
  bool boneMuscle = false;
  // The socket each end sits in on its cell (0..kWorldHubSocketCount-1; kNoSocket = not seated).
  // Discrete, copied exactly; a structural error that gives a cell a new neighbour seats its new
  // end in the nearest free socket (normaliseAxonSockets). See AxonBones.hpp.
  std::uint8_t srcSocket = kNoSocket;
  std::uint8_t dstSocket = kNoSocket;
};

// Handedness (D67, 2026-11-27, Paul): an organism-wide, heritable sense of turn for the body's
// geometry, separate from tumbleChiralityBias (steering). Clockwise and anticlockwise are as seen
// from above (+y up): a negative turn (lower socket index) is clockwise. Right-handed turns
// clockwise, left-handed anticlockwise. It sets
//   - which way a new locus's socket search runs around its attach cell (genome copy: a
//     duplicated or inserted locus is seated at the nearest socket with room, Genome.cpp), and
//   - every socket tie (nearestFreeSocket, AxonBones.hpp): right takes the clockwise candidate.
// Gen-0 seed: right (the old negative-turn tie, so gen-0 bodies seat as before). Copy: flips with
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
// The placenta's per-cell genes before a gen-0 body seeds them: a default stem cell whose
// register is the computer's hungry / full pair with every drive 0 and every socket a vent.
// A spawned gen-0 body seeds them from its own plan (seedGen0FruitingGenes, Question 12 revisited
// with socket types, 2026-11-27): junctions on the placenta's sockets toward its cord and toward
// the child's first cell, the only cell it feeds (D89; plannedPlacentaSockets), the hungry drive
// 1.0 on the latter, 0 on every other drive; no bud site.
LocusGenes placentaCellGenesAtSeed();

struct CordGenes {
  // Cord bone rest length. Seed: the nominal bone length of a world cell, as before.
  float restLength = nominalBoneLength(kWorldCellSize);
  // The hub socket the cord tries first; it binds to the first free socket from here upward
  // (cyclic). Seed 0: the lowest free socket, which is the old rule.
  std::uint8_t exitSocket = 0;
  // The cord axon's genes (src/dst unused). Seed: the axon gene seeds.
  AxonGenes axon = axonGenesAtSeed();
};

struct PlacentaGenes {
  // The placenta's own store capacity (bytes). Seed: kStemCellStorageMaxBytes, the capacity an
  // undifferentiated stem cell had before (4 reserve units = 4 x 48 stem-cell days = 345,600 B).
  float storeCapacity = static_cast<float>(kStemCellStorageMaxBytes);
  // Its per-cell genes (locusId and startingStore unused). Seed: a default stem cell with the
  // computer's register pair, every drive 0 (placentaCellGenesAtSeed).
  LocusGenes cell = placentaCellGenesAtSeed();
  // The placenta -> cell axon it builds when no built cell feeds a new cell (src/dst unused).
  // Seed: the axon gene seeds.
  AxonGenes feedAxon = axonGenesAtSeed();
};

struct FruitingGenes {
  CordGenes cord;
  PlacentaGenes placenta;
  // Build order: the locus ids in the order the placenta builds them (a permutation of the
  // morphology's loci once normalised). Seed: the body's node order, the old order. On a body
  // the ids are node ids (a born child's node ids are its locus ids).
  std::vector<std::uint32_t> buildOrder;
};

struct Genome {
  StemAssemblyPlan morphology;
  std::vector<LocusGenes> loci;  // same order as morphology.loci
  std::vector<AxonGenes> axons;
  OrganismGenes organism;
  FruitingGenes fruiting;
};

// Entropy of the copy. Defaults are the world's rates; tests may pass zero (no entropy).
struct GenomeCopyRates {
  float jitter = kChaosJitterRate;       // multiplicative ±rate; additive ±rate for signed genes
  // Per record: duplication / deletion / insertion. Per copy: one transposition of two adjacent
  // build steps, and one shift of the cord's exit socket.
  float structural = kMisalignmentRate;
};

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

// --- Extract --------------------------------------------------------------------------------
// Read the genome off a body: every live cell (except the ids in `exclude`, e.g. a bud still
// attached), the capped axons among them (each with its bone), and the organism genes. Learned state,
// stores and positions are not part of it.
Genome extractGenome(const Organism& organism, const std::vector<std::uint32_t>& exclude = {});

// --- Copy with entropy ----------------------------------------------------------------------
// Where the factory's placenta will sit relative to the child's plan, when known (natural births:
// the sac sits at a known bud-site socket of the hub). The placenta is one nominal bone from the
// first-built cell, back along the cord; the cord leaves the hub at `hubSocket`'s direction. The
// child grows back from its mouth (D88, 2026-11-27): its frame follows the cord, so in the
// genome's frame the placenta is due north of the first-built cell whatever `hubSocket` is
// (`hubSocket` sets only the placenta's own sockets, in the parent's frame). The genome copy then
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
  int bondsFailed = 0;      // planned bonds lost: no socket of the cell with room (axons removed)
  int axonsRemoved = 0;     // axons of the failed bonds
};
// Draw order of one copy: organism, per-cell and per-axon jitter, bone jitter; the handedness
// flip (moved here on 2026-11-27 so the structural errors are seated in the child's hand); the
// structural errors (seated in the child's hand, with `placenta` in the layout when known);
// the fruiting genes; then, appended last, one draw per socket per cell for its type (the
// genome's loci in order, then the placenta's cell), at the structural rate. No draw at rate 0.
// After the draws, a planned bond whose socket is no longer a junction re-seats (no draws).
Genome copyGenomeWithEntropy(const Genome& source, Rng& rng, const GenomeCopyRates& rates = {},
                             const PlacentaPlan& placenta = {}, GenomeCopyReport* report = nullptr);
// One structural copy error, as the copy applies it (exposed for tests): a duplication of
// `sourceId` / an insertion of a new locus off `sourceId`, each seated by geometry at the nearest
// socket with room in the genome's planned layout, searched around the clock in the genome's hand
// (D67; rule in Genome.cpp). Same draws as in the copy. False (genome unchanged) if the locus was
// not inserted: no socket with room, no cell to seat it on, or a ceiling.
bool duplicateGenomeLocus(Genome& genome, std::uint32_t sourceId, Rng& rng,
                          const PlacentaPlan& placenta = {});
bool insertGenomeLocus(Genome& genome, std::uint32_t sourceId, Rng& rng,
                       const PlacentaPlan& placenta = {});
// A mutated junction migrates (D72, D83; 2026-11-27 (g), corrected (h); exposed for tests; the
// copy calls it after the type draws): every planned bond (the axons between two cells) whose
// socket at one of its cells is no longer a junction moves that end to the nearest socket of that
// cell with room, of any type (bud site included), searched around the clock from its old socket
// in the genome's hand. The types swap: that socket becomes a junction and the vacated socket
// takes its old type (the cell's multiset of types is unchanged). With no socket with room the bond fails and its axons
// are removed (the child is built without them; a body left in pieces is split by the existing
// rules). Rule in Genome.cpp. No draws.
void reseatMutatedJunctions(Genome& genome, const PlacentaPlan& placenta = {},
                            GenomeCopyReport* report = nullptr);

// --- Build ----------------------------------------------------------------------------------
// Where a build step places a locus (D33; the rule a fruiting build step uses, shared with the
// gen-0 factory, D59): its bones are the plan's axons between it and cells already built, and the
// edge to a built cell is the mean of those (D52). It is placed off the built cell whose edge is
// shortest (the edge the kinematic tree takes; ties: the first in genome axon order), one mean
// rest length out along that edge's mean direction (a turn from the body frame, built cell ->
// new cell). `builtNode(locusId)` gives the node a built locus is on (0 = not built, or not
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
// A fresh axon carrying the gene values, its bone included (learned state at the gene,
// short-term state at rest).
NeuralAxon buildAxon(const AxonGenes& genes, std::uint32_t srcNodeId, std::uint32_t dstNodeId);
// Gen-0 seed of a cell's per-cell genes (state-byte fuel weight, taste radius and the energy
// register; the first and last depend on its type, and the register's routing on which cell types
// sit in which of its sockets), jittered. Called where gen-0 campers are spawned, once the axons'
// sockets are seated; not in the stem core.
void seedGen0CellGenes(const Organism& organism, SkeletonNode& node, Rng& rng);
// Gen-0 seed of a cell's sense-cone direction (D94), unjittered: the direction from the cell to
// where its placenta is built (one bond forward of the mouth), from the body's bone geometry, as a
// turn from the body's forward axis. No draws.
float gen0SenseConeDirection(const Organism& organism, const SkeletonNode& node);
// Seat every axon end the genome left unseated, and re-seat an end whose socket another neighbour
// of its cell already holds: twins and reverse axons to the same neighbour share its socket; any
// other end takes the nearest free socket to its bone direction (ties: the genome's handedness,
// right = clockwise). Axons keep their order; earlier ones keep theirs. A duplicated or inserted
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
