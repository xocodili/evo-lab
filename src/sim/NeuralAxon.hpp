#pragma once

#include "sim/CellConstants.hpp"
#include "sim/Chaos.hpp"

#include <array>
#include <cstdint>
#include <random>

namespace evolab {

class Organism;
struct SkeletonNode;
enum class NeuronType : std::uint8_t;

struct SignalPacket {
  std::uint8_t byte = 0;
  bool valid = false;
  std::uint64_t tick = 0;
};

// Directed neural edge: one signal byte channel and one energon channel. Weights live in the
// generic stem-cell core fields below (believe weight, feed weight).
struct NeuralAxon {
  std::uint32_t srcNodeId = 0;
  std::uint32_t dstNodeId = 0;
  SignalPacket pendingSend;
  SignalPacket lastReceived;
  std::uint8_t lastSentByte = 0;

  // Partial topology (R0 HGT): open end at dead neuron pose; 0 = fully capped.
  std::uint32_t uncappedNodeId = 0;
  float uncappedWorldX = 0.0f;
  float uncappedWorldZ = 0.0f;
  std::uint8_t uncappedNeuronTypeRaw = 0;
  std::uint16_t transitArrearsTicks = 0;
  // Budding cord (hub -> placenta): energy moves on it only by the hub's pump, never by ordinary
  // gradient conveyance.
  bool cord = false;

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
  // Telemetry: the sender's energy gate on this axon in the last convey (1 = ungated).
  float lastGate = 1.0f;
  // Unpaid upkeep carried forward on this axon.
  std::uint32_t upkeepDebtBytes = 0;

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
void jitterAxonShortTermGenes(NeuralAxon& axon, Rng& rng);
// Pass one sent byte through the axon's short-term dynamics; returns the delivered byte.
std::uint8_t transmitThroughShortTermPlasticity(NeuralAxon& axon, std::uint8_t sentByte,
                                                std::uint64_t simTick);

bool axonIsDangling(const NeuralAxon& axon);
bool axonEndpointLive(const Organism& organism, const NeuralAxon& axon, bool isSrc);
std::uint32_t axonLiveEndNodeId(const Organism& organism, const NeuralAxon& axon);
void axonUncappedWorldPos(const Organism& organism, const NeuralAxon& axon, float& wx, float& wz);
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
void seedAxonPhysicalGenes(NeuralAxon& axon, Rng& rng);

}  // namespace evolab
