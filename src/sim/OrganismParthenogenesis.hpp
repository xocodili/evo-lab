#pragma once

// Budding reproduction v1 (2026-11-25). Replaces the instant cloned-and-endowed child.
//
//   1. Initiation (local): a computer cell at its own store capacity, with no bud of its own in
//      progress (the sac is the clock: one bud per computer at a time, no refractory period), in
//      water, with no unpaid debt and the four-type set, starts a bud. The parent's genome is
//      copied with entropy, and the copy builds its own factory (D33): one undifferentiated stem
//      cell (the placenta, with the genome's placenta genes and capacity) on a cord (the genome's
//      cord length and cord axon genes) from that computer (the hub), at the first free socket
//      from the genome's exit-socket gene.
//   2. Cord: a bone plus one hub -> placenta axon marked as a cord. Each tick the hub pumps
//      effort x bandwidth bytes onto it (effort = clamp01(pumpGain x hub fill fraction)); each
//      byte loses the hop's entropy and the hub pays kPumpWorkPerByte per byte as work.
//   3. Provisioning and build: the placenta pays its own basal and the cord's upkeep. When its
//      store holds the next step's cost plus the new cell's starting store (that locus's gene), it
//      builds the next cell of the genome's build order, joined to the bud by a bone and an axon,
//      and moves the starting store in.
//   4. Abscission: when the plan is complete and viable, the cut is passive and fails with
//      kAbscissionFailRate. A clean cut: the child's cells leave as a new organism and the
//      placenta, cut free, dies (its store bursts into the field); node, cord bone and cord axon
//      are removed. A failed cut makes a colony (2026-11-26): nothing is released, the placenta
//      stays alive on its pumped cord and the child stays bonded through it; only the bud's
//      bookkeeping ends. A colony placenta that dies later is reabsorbed (D45) and a piece of
//      the body left without the root leaves as its own organism.
//   5. If the placenta dies first (debt), or the bud is not viable, the bud dies attached: every
//      dying cell first passes its store to live neighbours (D35), the rest goes to the field,
//      and the dead placenta is reabsorbed (D45: no dead placenta, open end or held socket).

#include "sim/Genome.hpp"
#include "sim/Organism.hpp"

#include <cstdint>
#include <vector>

namespace evolab {

class BarrenWorld;
class EnergonField;

struct ParthenogenesisPassOptions {
  // Entropy of the genome copy (test-only override; defaults are the world's rates).
  GenomeCopyRates copyRates{};
  // Test-only: start a bud without the hub's store being at capacity.
  bool skipStoreCapacityGate = false;
};

// What one pass did (telemetry; energyDrift must be zero: the pass only moves energy between
// stores, heat and the field).
struct ReproductionPassReport {
  int budsStarted = 0;
  int buildSteps = 0;
  int births = 0;
  int budsReleased = 0;  // ended without a birth (placenta died, or the child was not viable)
  int failedCuts = 0;
  int colonies = 0;       // failed cuts of viable buds: the child stays bonded (a colony)
  int coloniesSplit = 0;  // pieces that left a colony when its placenta died and was reabsorbed
  std::uint64_t pumpedBytes = 0;
  std::int64_t energyDrift = 0;
};

struct BudReleaseResult {
  bool born = false;
  bool cutFailed = false;
  bool colony = false;  // viable, cut failed: the child stays bonded through the placenta
  std::uint32_t childId = 0;
};

bool axonGraphLegal(const Organism& organism);
bool campGenotypeValid(const Organism& organism);
// Legacy shape check (torpedo chain or hub arms). No longer on the birth path.
bool campSpawnMorphologyValid(const Organism& organism);

// True if the node is a placenta or a built cell of one of the organism's buds.
bool nodeInBud(const Organism& organism, std::uint32_t nodeId);
// True once every step of the bud's build order is built.
bool budPlanComplete(const BudState& bud);
// True if this computer is the hub of a bud in progress (one sac per computer at a time).
bool computerHasBud(const Organism& organism, std::uint32_t computerId);
// Ids of every placenta and built bud cell.
std::vector<std::uint32_t> budNodeIds(const Organism& organism);

// Initiation gate for one computer cell (see 1. above).
bool budInitiationEligible(const Organism& organism, const SkeletonNode& computer,
                           const BarrenWorld& world, float cellSize, std::uint64_t simTick,
                           const ParthenogenesisPassOptions& options = {});
// Start a bud on that computer (no gate check). Returns false if it cannot be placed or paid.
bool initiateBud(Organism& organism, std::uint32_t computerId, float cellSize,
                 std::uint64_t simTick, Rng& rng, const ParthenogenesisPassOptions& options = {});
// One tick of the cord pump. Returns bytes taken from the hub.
std::uint32_t pumpCord(Organism& organism, BudState& bud, Rng& rng);
// One tick of the pump on any cord axon (hub = its source, placenta = its destination): a bud's
// cord, or a colony's cord after a failed cut. Same physics: effort = clamp01(pumpGain x hub fill),
// limited by the cord's bandwidth, the placenta's room and what the hub can pay.
std::uint32_t pumpCordAxon(Organism& organism, NeuralAxon& cord, Rng& rng);
// The placenta builds the next cell of the plan if its store holds the step. Returns true if built.
bool tryBuildStep(Organism& organism, std::size_t budIndex, Rng& rng);
// The store the placenta needs before it builds the next cell (step cost + starting share).
std::uint32_t nextBuildStepNeed(const Organism& organism, const BudState& bud);
// End a bud: abscission (plan complete and viable) or release (anything else). Removes the bud.
BudReleaseResult releaseBud(Organism& parent, std::size_t budIndex, std::vector<Organism>& newborns,
                            EnergonField& field, const BarrenWorld& world, float cellSize,
                            float heightScale, std::uint64_t simTick,
                            std::uint32_t& nextOrganismId, Rng& rng);

// Colonies (failed cuts). Pump every cord that is no bud's (one tick each); returns bytes taken.
std::uint64_t pumpColonyCords(Organism& organism, Rng& rng);
// Reabsorb every dead colony placenta (D45: node, bones and axons removed; its store already went
// to its live neighbours at death, D35). A piece of the body left without the root leaves as its
// own organism (appended to `newborns`). Returns the number of pieces that left.
int reabsorbDeadColonyPlacentas(Organism& organism, std::vector<Organism>& newborns,
                                const BarrenWorld& world, float cellSize, float heightScale,
                                std::uint64_t simTick, std::uint32_t& nextOrganismId);

ReproductionPassReport tickParthenogenesisPass(std::vector<Organism>& population,
                                               EnergonField& field, const BarrenWorld& world,
                                               float cellSize, float heightScale,
                                               std::uint64_t simTick,
                                               std::uint32_t& nextOrganismId,
                                               const ParthenogenesisPassOptions& options = {});

}  // namespace evolab
