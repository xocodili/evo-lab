#pragma once

#include "sim/CellConstants.hpp"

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

// Directed neural edge: byte signal + energon transfer. Trust uses fixed-point (256 = 100%).
// believe trust is indexed by universal confidence byte 0–7 (three-factor / tag-specific plasticity).
struct NeuralAxon {
  std::uint32_t srcNodeId = 0;
  std::uint32_t dstNodeId = 0;
  std::array<std::uint16_t, kNeuronConfidenceBinCount> trustBelieveByConfidence{};
  std::uint16_t trustFeed = kTrustBaseline;
  float etaSignal = 0.88f;
  float etaEnergy = 0.88f;
  SignalPacket pendingSend;
  SignalPacket lastReceived;
  std::uint8_t lastSentByte = 0;

  // Partial topology (R0 HGT): open end at dead neuron pose; 0 = fully capped.
  std::uint32_t uncappedNodeId = 0;
  float uncappedWorldX = 0.0f;
  float uncappedWorldZ = 0.0f;
  std::uint8_t uncappedNeuronTypeRaw = 0;
  std::uint16_t transitArrearsTicks = 0;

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

  NeuralAxon() { trustBelieveByConfidence.fill(kTrustBaseline); }
};

// Clear short-term state to rest (x = 1, u = U). Genes are kept.
void resetAxonShortTermState(NeuralAxon& axon);
// Jitter the heritable short-term genes (entropy at birth / development).
void jitterAxonShortTermGenes(NeuralAxon& axon, std::mt19937& rng);
// Pass one sent byte through the axon's short-term dynamics; returns the delivered byte.
std::uint8_t transmitThroughShortTermPlasticity(NeuralAxon& axon, std::uint8_t sentByte,
                                                std::uint64_t simTick);

bool axonIsDangling(const NeuralAxon& axon);
bool axonEndpointLive(const Organism& organism, const NeuralAxon& axon, bool isSrc);
std::uint32_t axonLiveEndNodeId(const Organism& organism, const NeuralAxon& axon);
void axonUncappedWorldPos(const Organism& organism, const NeuralAxon& axon, float& wx, float& wz);
void transitionAxonsOnNeuronDeath(Organism& organism, const SkeletonNode& deadNode);

float axonTrustScale(std::uint16_t trust);

void setAllBelieveTrust(NeuralAxon& axon, std::uint16_t trust);
std::uint16_t axonBelieveTrustForByte(const NeuralAxon& axon, std::uint8_t byte);
std::uint16_t axonMaxBelieveTrust(const NeuralAxon& axon);
bool axonBelieveChannelDead(const NeuralAxon& axon);
void nudgeBelieveTrustBin(NeuralAxon& axon, std::uint8_t confidenceByte, int delta);
void nudgeTrustFeed(NeuralAxon& axon, int delta, std::mt19937& rng);

int axonFeedBandwidth(const NeuralAxon& axon);
bool axonSignalGateOpen(const NeuralAxon& axon);

bool axonMarkedForPruning(const NeuralAxon& axon);
bool axonMarkedForTransitPrune(const NeuralAxon& axon);

// Developmental baseline (100%) plus ±3% jitter on axon-side parameters only.
void initializeDevelopmentalAxonTrust(NeuralAxon& axon, std::mt19937& rng);

}  // namespace evolab
