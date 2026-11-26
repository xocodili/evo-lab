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
#include <cstdint>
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
  // Routing: the drive in [0, 1] applied to each socket while this template wins.
  std::array<float, kRegisterSocketCount> drive{};
};

// The template stack. An empty stack pushes nothing.
struct EnergyRegister {
  std::vector<RegisterTemplate> templates;
};

// Per-locus genes (one per cell). Type is in the morphology locus with the same id.
struct LocusGenes {
  std::uint32_t locusId = 0;
  float activationBias = 0.5f;
  // Weight of own fill vs own sense drive in the cell's state byte (per cell since gates v1).
  float stemStateFuelWeight = 0.5f;
  // Passive taste radius in cell sizes (D42, 2026-11-25); copied with multiplicative jitter.
  float tasteRadiusFactor = kStemTasteRadiusSeedFactor;
  EnergyRegister energyRegister;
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

// Organism-wide genes.
struct OrganismGenes {
  float peripheralStoreCapFactor = 1.0f;
  float hubStoreCapFactor = 1.0f;
  float senseRadiusFactor = 1.0f;
  float tumbleRateFactor = 1.0f;
  float tumbleTurnFactor = 1.0f;
  float tumbleChiralityBias = 0.0f;
  float perceptorLightWeight = 0.5f;
  float eligibilityTicks = 1.0f;
  float forgetTicks = 1.0f;
};

// --- Fruiting factory genes (D33, 2026-11-26) -------------------------------------------------
// The genome builds its own factory: the cord and placenta of a bud are built from the bud's own
// (copied) genome, and the placenta builds the child in the genome's build order with the
// genome's per-cell starting stores. Gen-0 seeds are the values the factory used before these
// were genes, so an exact copy behaves as before.

// Axon genes at their gen-0 seed values (unjittered); src/dst unset.
AxonGenes axonGenesAtSeed();
// The placenta's per-cell genes at their gen-0 seed (unjittered): a default stem cell whose
// register is one wide template driving every socket at 1 (push v2, D57; it feeds the bud cells
// it is wired to, as passive diffusion did before).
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
  // Its per-cell genes (locusId and startingStore unused). Seed: a default stem cell with one
  // register template that pushes to whatever it is wired to (placentaCellGenesAtSeed, D57).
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

// --- Extract --------------------------------------------------------------------------------
// Read the genome off a body: every live cell (except the ids in `exclude`, e.g. a bud still
// attached), the capped axons among them (each with its bone), and the organism genes. Learned state,
// stores and positions are not part of it.
Genome extractGenome(const Organism& organism, const std::vector<std::uint32_t>& exclude = {});

// --- Copy with entropy ----------------------------------------------------------------------
Genome copyGenomeWithEntropy(const Genome& source, Rng& rng, const GenomeCopyRates& rates = {});

// --- Build ----------------------------------------------------------------------------------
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
// Seat every axon end the genome left unseated, and re-seat an end whose socket another neighbour
// of its cell already holds (a duplicated or inserted locus): twins and reverse axons to the same
// neighbour share its socket; any other end takes the nearest free socket to its bone direction
// (ties: the socket on the negative turn). Axons keep their order; earlier ones keep theirs.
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
