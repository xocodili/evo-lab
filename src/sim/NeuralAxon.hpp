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

struct SignalPacket {
  std::uint8_t byte = 0;
  bool valid = false;
  std::uint64_t tick = 0;
};

// Directed neural edge: one signal byte channel and one energon channel. Weights live in the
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
  // grafts (the axon itself moves), given by the world's identity pass (Identity.hpp; 0 until
  // then). Not a gene. The per-body `id` stays the body's own reference (D46).
  std::uint64_t uid = 0;
  std::uint32_t srcNodeId = 0;
  std::uint32_t dstNodeId = 0;
  SignalPacket pendingSend;
  SignalPacket lastReceived;
  std::uint8_t lastSentByte = 0;

  // Partial topology (R0 HGT): the open end (the dead cell it was capped on); 0 = fully capped.
  std::uint32_t uncappedNodeId = 0;
  // Where the open end is in the world. While the dead cell is still in the body the end is that
  // cell; once no cell is there it is the bone's free tip, kept at its rigid pose (AxonBones).
  float uncappedWorldX = 0.0f;
  float uncappedWorldZ = 0.0f;
  std::uint8_t uncappedNeuronTypeRaw = 0;
  std::uint16_t transitArrearsTicks = 0;
  // Budding cord (hub -> placenta). Since push v2 (D57) energy moves on it as on any axon: by the
  // hub's drive on the cord's socket.
  bool cord = false;

  // --- Bone (2026-11-26, collision-and-axon-bones-v1 step 2, approved by Paul) ---
  // Every axon is also a structural bone between its two cells (sim/AxonBones.hpp). The three
  // fields are genes (AxonGenes), copied with the axon's other genes.
  // Rest length in world units. Negative = not seated yet (Organism::addNeuralAxon seats it).
  float boneRestLength = -1.0f;
  // Direction src -> dst at the source cell, in the source cell's local frame (D98,
  // LocalFrames.hpp): a turn from its socket 0, counted in its hand. As a turn from the body's
  // link frame it is axonBoneLinkTurn (AxonBones.hpp), the one conversion.
  float boneAngle = 0.0f;
  // The joint on this bone follows the fibre bundle (a muscle). Passive: the cord, a graft.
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
  float preMean = 0.0f;      // runtime: recent mean of the delivered byte (Hebbian pre baseline)
  bool preMeanPrimed = false;
  // Feed weight (0..1): fraction of channel capacity this axon can carry.
  float feedWeight = 0.33f;
  float feedWeightGene = 0.33f;
  float feedLearnRate = 0.05f;
  std::uint32_t lastCarriedBytes = 0;
  // Telemetry: of those, the bytes that arrived at the far end after the hop loss (D86) in the
  // last push (life-test recording, tests/TEST_PLAN.md: bytes in per socket).
  std::uint32_t lastDeliveredBytes = 0;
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

  // Short-term plasticity (Tsodyks-Markram): the axon carries "what was". Genes are heritable.
  float stpUse = kAxonStpUseSeed;
  float stpRecoveryTicks = kAxonStpRecoveryTicksSeed;
  float stpFacilitationTicks = kAxonStpFacilitationTicksSeed;
  // State (not inherited): available resource x, facilitation u, last transmit.
  float stpResource = 1.0f;
  float stpFacilitation = kAxonStpUseSeed;
  float stpLastEfficacy = 1.0f;
  std::uint64_t stpLastTick = 0;
  bool stpPrimed = false;

};

// Clear short-term state to rest (x = 1, u = U). Genes are kept.
void resetAxonShortTermState(NeuralAxon& axon);
// Jitter the heritable short-term genes (entropy at birth / development).
void jitterAxonShortTermGenes(NeuralAxon& axon, float entropyRate, Rng& rng);
// Pass one sent byte through the axon's short-term dynamics; returns the delivered byte.
std::uint8_t transmitThroughShortTermPlasticity(NeuralAxon& axon, std::uint8_t sentByte,
                                                std::uint64_t simTick);

bool axonIsDangling(const NeuralAxon& axon);
bool axonEndpointLive(const Organism& organism, const NeuralAxon& axon, bool isSrc);
std::uint32_t axonLiveEndNodeId(const Organism& organism, const NeuralAxon& axon);
void axonUncappedWorldPos(const Organism& organism, const NeuralAxon& axon, float& wx, float& wz);
// A dead cell's light goes out (D66): the axon carries 0 (lastSentByte 0, a valid delivered 0,
// written through writeAxonConfidence). Called on every outbound axon of a cell as it dies.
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

// Seed the axon's physical genes (hop efficiency, short-term plasticity) with jitter.
void seedAxonPhysicalGenes(NeuralAxon& axon, float entropyRate, Rng& rng);

}  // namespace evolab
