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

#include <cstdint>
#include <unordered_map>
#include <vector>

namespace evolab {

class Organism;
struct SkeletonNode;
struct NeuralAxon;
struct SkeletonLink;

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

// Morphology: locus order is build order; every bone is one bind or chain record. The bone
// genes (rest length, joint angle) live in these records.
struct StemAssemblyPlan {
  std::vector<StemLocusSpec> loci;
  std::vector<StemBindRecord> binds;
  std::vector<StemChainRecord> chains;
};

// --- Signal register and energy gates v1 (2026-11-25) ---------------------------------------
// One slot per neighbour cell: how the cell gates the energy it passes to that neighbour, read
// from the state byte that neighbour last delivered on its own axon to this cell.
//   match = exp(-((S - T) / sigma)^2),  gate = sigmoid(sign * match + bias)  in [0, 1]
// S is the received byte expressed on the template scale (kGateByteScale). A gate only narrows
// passive diffusion on the cell's outbound axon to that neighbour; it never pushes.
struct GateSlot {
  // The neighbour cell this slot reads and gates: a locus id in a Genome, a node id in a body.
  std::uint32_t neighbourId = 0;
  float preferred = 128.0f;  // T, on the template scale (0..kGateByteScale)
  float width = 64.0f;       // sigma (> 0)
  float sign = 1.0f;         // s in [-1, 1]: +1 excite (open on a match), -1 inhibit
  float bias = 0.0f;         // b
};

// A template: the values a slot for a new neighbour starts from, and one slot per neighbour.
struct GateTemplate {
  GateSlot defaults;
  std::vector<GateSlot> slots;
};

// The template stack. Per neighbour, the template whose slot best matches the received byte
// (smallest |S - T| / sigma) sets the gate. An empty stack is no register: the cell's outbound
// flow is ungated (e.g. an undifferentiated placenta).
struct EnergyRegister {
  std::vector<GateTemplate> templates;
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
};

// Per-axon genes (directed edge between two loci).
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
  float pumpGain = 1.0f;
};

struct Genome {
  StemAssemblyPlan morphology;
  std::vector<LocusGenes> loci;  // same order as morphology.loci
  std::vector<AxonGenes> axons;
  OrganismGenes organism;
};

// Entropy of the copy. Defaults are the world's rates; tests may pass zero (no entropy).
struct GenomeCopyRates {
  float jitter = kChaosJitterRate;       // multiplicative ±rate; additive ±rate for signed genes
  float structural = kMisalignmentRate;  // per record: duplication / deletion / insertion
};

// --- Extract --------------------------------------------------------------------------------
// Read the genome off a body: every live cell (except the ids in `exclude`, e.g. a bud still
// attached), the bones and capped axons among them, and the organism genes. Learned state,
// stores and positions are not part of it.
Genome extractGenome(const Organism& organism, const std::vector<std::uint32_t>& exclude = {});

// --- Copy with entropy ----------------------------------------------------------------------
Genome copyGenomeWithEntropy(const Genome& source, Rng& rng, const GenomeCopyRates& rates = {});

// --- Build ----------------------------------------------------------------------------------
const StemLocusSpec* genomeLocus(const Genome& genome, std::uint32_t locusId);
const LocusGenes* genomeLocusGenes(const Genome& genome, std::uint32_t locusId);
// A fresh cell for one locus: type and per-cell genes; empty store, zero ledger.
SkeletonNode buildCell(const Genome& genome, const StemLocusSpec& locus, std::uint32_t nodeId);
// A fresh axon carrying the gene values (learned state at the gene, short-term state at rest).
NeuralAxon buildAxon(const AxonGenes& genes, std::uint32_t srcNodeId, std::uint32_t dstNodeId);
// A bone for one bind or chain record, in the body frame `frameYaw`.
SkeletonLink buildBone(const StemBindRecord& record, float frameYaw);
SkeletonLink buildBone(const StemChainRecord& record, float frameYaw);
// Re-key every slot of a register through `idMap` (old neighbour id -> new); slots whose
// neighbour is not in the map are dropped. An empty map clears every slot (defaults kept).
void remapRegisterSlots(EnergyRegister& reg,
                        const std::unordered_map<std::uint32_t, std::uint32_t>& idMap);
// Gen-0 seed of a cell's per-cell genes (state-byte fuel weight, taste radius and the energy
// register; the first and last depend on its type), jittered. Called where gen-0 campers are spawned, not in the stem core.
void seedGen0CellGenes(SkeletonNode& node, Rng& rng);
// Write the organism genes onto an organism.
void applyOrganismGenes(Organism& organism, const OrganismGenes& genes);
// The whole body (cells, bones, axons, organism genes; no stores, all cells at one point) built
// from a genome, with node ids = locus ids. Used to size a child's cells before it is built.
Organism buildBodyFromGenome(const Genome& genome);

}  // namespace evolab
