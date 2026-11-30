#pragma once

#include "sim/Energon.hpp"
#include "sim/Chaos.hpp"
#include "sim/Organism.hpp"
#include "sim/WorldBinding.hpp"

#include <cstddef>
#include <cstdint>
#include <random>
#include <vector>

namespace evolab {

// Stem-cell morphogenesis: endowment and the stem bind operator (skeleton assembly).


// Pour the endowment into the cells by capacity (water-fill; generic, no per-type split).
void endowCampNodes(Organism& organism, std::size_t storageBytes);

// Shared camp body-state (hub reserve, mate gates) gathered once per tick for C and P.

// --- Stem morphogenesis bind (world socket grammar + inherited records) -----

// The gen-0 assembly binds without entropy (the dead stem-bind entropy path, requireEntropy and
// its rate, was deleted 2026-11-30; no code turned it on), and pays nothing here: the dead payment
// flag requirePayment and its cost were deleted the same day (D140; gen-0 is endowed as if born, D117).
struct StemBindAttempt {
};

struct StemBindResult {
  bool ok = false;
  StemBindRecord record;
};

bool stemGlueMatches(std::uint8_t glueA, std::uint8_t glueB);

std::uint8_t inferStemHubSlotFromAngle(float heading, float jointAngle);

bool hubSlotTaken(const Organism& organism, std::uint32_t hubNodeId, std::uint8_t slot);

int nextFreeHubSlot(const Organism& organism, std::uint32_t hubNodeId);

StemBindResult tryStemBindPeripheralToHub(Organism& organism, std::uint32_t hubNodeId,
                                          std::uint32_t peripheralNodeId, std::uint8_t hubSlot,
                                          float restLength, float heading,
                                          const StemBindAttempt& attempt, Rng& rng,
                                          Organism* payer = nullptr);

struct StemChainBindResult {
  bool ok = false;
  StemChainRecord record;
};

StemChainBindResult tryStemBindChainSegment(Organism& organism, std::uint32_t parentNodeId,
                                            std::uint32_t childNodeId, float segmentAngleOffset,
                                            float restLength, float heading,
                                            const StemBindAttempt& attempt, Rng& rng,
                                            Organism* payer = nullptr);

// --- Fuel pools (shared by all nodes) --------------------------------------

SkeletonNode* findNeuronNode(Organism& organism, NeuronType type, bool requireAlive = true);
const SkeletonNode* findNeuronNode(const Organism& organism, NeuronType type,
                                   bool requireAlive = true);


void consumeFuelBack(std::vector<std::uint8_t>& storage, std::size_t count);

}  // namespace evolab
