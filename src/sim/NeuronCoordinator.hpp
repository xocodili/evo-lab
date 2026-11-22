#pragma once

#include "sim/Organism.hpp"

#include <cstdint>

namespace evolab {

// ---------------------------------------------------------------------------
// Stem-cell mini-C (Hz / energon coordinator)
//
// Evolutionary layering on each SkeletonNode:
//   1. mini-C  — coordinatorRegister + coordinatorDutyScale (ALL cells, including stem)
//   2. full C  — computerRegister + dispatch (Computer nodes only; mini-C still runs inside)
//
// mini-C pattern-matches local fuel + sense + Δ → dutyScale (cell-autonomous throttle).
// full C pattern-matches inbound P/M/A believe bytes → organ dispatch; dispatch gain is
// multiplied by the same node's mini-C dutyScale (recursive containment).
// ---------------------------------------------------------------------------

struct CoordinatorInteroception {
  float fuelUnit = 0.0f;
  float senseDrive = 0.0f;
  std::uint8_t observedByte = kNeuronConfidenceNeutral;
  float patternMatch = 0.0f;
  float excitation = 0.0f;
  float delta = 0.0f;
};

CoordinatorInteroception gatherCoordinatorInteroception(const Organism& organism,
                                                        const SkeletonNode& node);

void initCoordinatorNodeRegister(SkeletonNode& node);

void tickCoordinatorPhase(Organism& organism, std::uint64_t simTick);

float coordinatorDutyScaleForNode(const Organism& organism, std::uint32_t nodeId);

// full C organ gain × mini-C duty; gated by hub surplus export scale.
float applyMiniCToComputerDispatch(float organDispatchGain, float coordinatorDutyScale,
                                   float hubConservationExportScale);

float computeOrganismFamineUnit(const Organism& organism, std::uint64_t simTick);

float coordinatorMinDutyForNeuron(NeuronType neuron);

// Stem-cell state signal: the mini-C's own observed byte (fuel + sense drive). Every neuron
// secretes this same byte on every outbound axon; it is not addressed or decoded per receiver.
std::uint8_t stemStateSignalByte(const Organism& organism, const SkeletonNode& node);

// Writes the node's stem state byte to all of its live outbound axons.
void emitStemStateSignal(Organism& organism, SkeletonNode& node, std::uint64_t simTick);

}  // namespace evolab
