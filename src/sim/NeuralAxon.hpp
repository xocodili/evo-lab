#pragma once

#include "sim/CellConstants.hpp"
#include "sim/Chaos.hpp"
#include "sim/Genome.hpp"

#include <array>
#include <cstdint>
#include <random>

namespace evolab {

class Organism;
struct SkeletonNode;

// One delivery: the axon's 32-bit word (D202; read by the axon's layout), its validity and tick.
struct SignalPacket {
  SignalWord word = 0;
  bool valid = false;
  std::uint64_t tick = 0;
};

// Directed neural edge: one signal word channel and one energon channel. Weights live in the
// generic stem-cell core fields below (believe weight, feed weight).
//
// Two axons may join the same (src, dst) pair: a duplication in the genome copy makes twins, and
// each is a wire of its own. An axon is therefore identified by its `id`, never by its end cells.
struct NeuralAxon {
  // Identity within its organism (unique per body; 0 = not yet given one). Given by
  // Organism::addNeuralAxon, or by Organism::ensureUniqueAxonIds for axons placed directly. Not a
  // gene: a body built from a genome gives its axons fresh ids.
  std::uint32_t id = 0;
  // Its world-unique id for its whole life (D129, Paul 2026-11-29): kept through splits and
  // fusions (the axon itself moves), given by the world's identity pass (Identity.hpp; 0 until
  // then). Not a gene. The per-body `id` stays the body's own reference (D46).
  std::uint64_t uid = 0;
  std::uint32_t srcNodeId = 0;
  std::uint32_t dstNodeId = 0;
  SignalPacket pendingSend;
  SignalPacket lastReceived;
  SignalWord lastSentWord = 0;
  // Signal layout (D202, a gene: AxonGenes::layout): bits per sense on this axon's word, packed in
  // sense order, Gray-coded; the sender packs by it and the receiver unpacks by it. Its total is
  // the axon's capacity (its bore: build cost and rent scale with it). Default: the seed, width 1
  // per sense.
  SignalLayout layout = seedSignalLayout();

  // Partial topology (R0 HGT): the open end (the dead cell it was capped on); 0 = fully capped.
  std::uint32_t uncappedNodeId = 0;
  // Where the open end is in the world. While the dead cell is still in the body the end is that
  // cell; once no cell is there it is the bone's free tip, kept at its rigid pose (AxonBones).
  float uncappedWorldX = 0.0f;
  float uncappedWorldZ = 0.0f;
  std::uint8_t uncappedNeuronTypeRaw = 0;
  std::uint16_t transitArrearsTicks = 0;
  // The placenta's join to the mother (budding cell's bud site -> placenta; Paul 2026-12-19: the
  // placenta grows out of the mother, one cell width out). Until 2026-12-19 this flag (then `cord`)
  // marked the long cord hub -> placenta; the cord is now the placenta's feed line to the child's
  // first cell (BudState::cordAxonId), an ordinary axon. Since push v2 (D57) energy moves on the
  // join as on any axon: by the hub's drive on its socket. It never grows and is never a muscle.
  bool placentaJoin = false;

  // --- Bone (2026-11-26, collision-and-axon-bones-v1 step 2, approved by Paul) ---
  // Every axon is also a structural bone between its two cells (sim/AxonBones.hpp). The three
  // fields are genes (AxonGenes), copied with the axon's other genes.
  // Rest length in world units. Negative = not seated yet (Organism::addNeuralAxon seats it).
  float boneRestLength = -1.0f;
  // Grow until touch (D205, 2026-12-06): a bond grown by ray cast (WIRE; growAxon's target or
  // another cell) keeps as its rest length the distance it spans, and its bone gene, the reach it
  // grew with, here, so the body still reads back as its plan (extractGenome reads this when set).
  // Negative: the rest length is the gene (every other axon).
  // Axons grow over ticks (D206, 2026-12-06; D207): an axon still being built (`growing`: a
  // growth cone from a WIRE, a GROW's joining bone born at the touching distance) lengthens
  // towards its reach as its sending cell pays (AxonGrowth.hpp, stem::push).
  float boneReach = -1.0f;
  // D207 (2026-12-07): still being built. Set when a GROW lays its joining bone or a WIRE starts a
  // cone in a world build (not as if born); cleared when the axon is complete: bonded, at (or
  // past) its reach and paid for the length it is (its structure at the build price of its rest
  // length). While set its sender's push pays its growth share (AxonGrowth.hpp, stem::push).
  // Gen-0 and file spawns, and builds as if born, are complete (false). Not a gene.
  bool growing = false;
  // D220 (Paul 2026-12-08): this axon has been joined at both ends at some time (connected, then
  // perhaps opened when its far cell died). An open axon that was never joined (a growing cone, a
  // loose axon complete at its reach, one whose dock failed, an unended gene) is sealed: nothing
  // leaks from its tip. Only one left open by its far cell's death bleeds (D101, D102). Set by the
  // push for every joined axon and when a cell's death opens a joined axon
  // (transitionAxonsOnNeuronDeath, stem::disposeDeadCells); kept when the axon moves with its cell
  // (a birth, a split). Not a gene: a body built from a genome starts with it false.
  bool everJoined = false;
  // D236 (Paul 2026-12-11): a cord being withdrawn (a clean birth, its placenta's death, or its
  // rent unpaid past grace while its bud gestated). It carries nothing, sends no signal and pays
  // no rent; the placenta's mass, then its own structure, ride back on it to the hub
  // (stem::withdrawPlacentas). Not a gene.
  bool withdrawing = false;
  // Telemetry (D236): the units this axon refunded to its maker in the last withering tick (before
  // the hop loss), 0 when it did not wither.
  std::uint32_t lastRetractedBytes = 0;
  // Growth share (D207, a gene: AxonGenes::growthShare): the level (0..63, share = level / 63) of
  // its sender's push that builds it while it grows.
  std::uint8_t growthShare = kGrowthShareSeed;
  // Direction src -> dst at the source cell, in the source cell's local frame (D98,
  // LocalFrames.hpp): a turn from its socket 0, counted in its hand. As a turn from the body's
  // link frame it is axonBoneLinkTurn (AxonBones.hpp), the one conversion.
  float boneAngle = 0.0f;
  // The joint on this bone follows the fibre bundle (a muscle). Passive: the cord, a fusion's bond.
  bool boneMuscle = false;
  // The socket each end sits in on its cell (push v2, D57; AxonBones.hpp): a gene (AxonGenes),
  // seated from the bone direction when the axon is placed (kNoSocket = not seated yet). Twins and
  // reverse axons to the same neighbour share that neighbour's socket.
  std::uint8_t srcSocket = kNoSocket;
  std::uint8_t dstSocket = kNoSocket;
  // Structural mass (D55, 2026-11-26): what this axon cost to create (a build step's axon, the
  // step's bone, an HGT insertion), held while the axon exists and released to the water, less
  // the world entropy rate, when it is deleted. Not a gene. 0 for an axon nothing paid for (gen-0
  // wiring, a genome copy's structural errors before they are built).
  std::uint32_t structuralMass = 0;

  // --- Generic stem-cell core (StemPhysics) ---
  // Believe weight (signed, -1..1): how strongly the delivered byte drives the receiver.
  float believeWeight = 0.0f;
  float believeWeightGene = 0.0f;  // heritable starting value (learned weight resets to it)
  float believeLearnRate = 0.01f;  // heritable eta
  float ruleA = 1.0f;              // heritable ABCD plasticity coefficients
  float ruleB = 0.0f;
  float ruleC = 0.0f;
  float ruleD = 0.0f;
  float eligibility = 0.0f;  // runtime trace
  float preMean = 0.0f;      // runtime: recent mean of the delivered word (telemetry)
  bool preMeanPrimed = false;
  // Per-sense activation (D202; D165's per-bit state at width 1): per sense of the delivered
  // signal, a learned weight (starts at believeWeightGene, learned by the three-factor rule, D7),
  // its eligibility trace and the recent mean of the sense's fraction (level / (2^w - 1); primed
  // with preMeanPrimed). Six each whatever the layout. believeWeight is kept as their mean
  // (telemetry).
  std::array<float, kSignalBits> senseWeight{};
  std::array<float, kSignalBits> senseEligibility{};
  std::array<float, kSignalBits> senseMean{};
  // Feed weight (0..1): fraction of channel capacity this axon can carry.
  float feedWeight = 0.33f;
  float feedWeightGene = 0.33f;
  float feedLearnRate = 0.05f;
  std::uint32_t lastCarriedBytes = 0;
  // Telemetry: of those, the bytes that arrived at the far end after the hop loss (D86) in the
  // last push (life-test recording, tests/TEST_PLAN.md: bytes in per socket).
  std::uint32_t lastDeliveredBytes = 0;
  // Telemetry (D206, D207): of lastCarriedBytes, the bytes that paid this axon's growth in the last
  // push (booked as its structure); the rest flowed on.
  std::uint32_t lastGrowthBytes = 0;
  // The bandwidth (axonFeedBandwidth) this axon had in the last push, before feed-weight learning
  // moved it. With lastCarriedBytes it is the fibre's drive (sim/Contraction.hpp, D77). Not a gene.
  std::uint32_t lastBandwidthBytes = 0;
  // Telemetry: the sender's drive on this axon's socket in the last push (push v2, D57).
  float lastDrive = 0.0f;
  // Unpaid upkeep carried forward on this axon.
  std::uint32_t upkeepDebtBytes = 0;
  // Grace gene (D95, AxonGenes::upkeepGraceGene): the debt it tolerates before it is pruned is
  // stem::axonGraceBytes (this gene x its payer's upkeep a tick x length / 1.26, D133). Gen-0
  // seed 3 (axonGenesAtSeed); this default (1) is only for axons built without genes.
  float upkeepGraceGene = 1.0f;
};

bool axonIsDangling(const NeuralAxon& axon);
bool axonEndpointLive(const Organism& organism, const NeuralAxon& axon, bool isSrc);
std::uint32_t axonLiveEndNodeId(const Organism& organism, const NeuralAxon& axon);
void axonUncappedWorldPos(const Organism& organism, const NeuralAxon& axon, float& wx, float& wz);
// A dead cell's light goes out (D66): the axon carries 0 (lastSentWord 0, a valid delivered 0,
// written through writeAxonSignal). Called on every outbound axon of a cell as it dies.
void silenceAxonFromDeadCell(NeuralAxon& axon);
void transitionAxonsOnNeuronDeath(Organism& organism, const SkeletonNode& deadNode);

// An axon whose upkeep went unpaid past the grace amount is pruned (whatever its endpoints).
bool axonMarkedForPruning(const NeuralAxon& axon);

// A fresh axon between two cells (genes at struct defaults; seed or inherit them afterwards).
inline NeuralAxon makeDevelopmentalAxon(std::uint32_t srcId, std::uint32_t dstId) {
  NeuralAxon axon;
  axon.srcNodeId = srcId;
  axon.dstNodeId = dstId;
  return axon;
}

}  // namespace evolab
