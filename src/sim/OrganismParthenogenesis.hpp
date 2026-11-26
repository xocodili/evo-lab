#pragma once

// Budding reproduction v1 (2026-11-25), fruiting by push (register push v2, D57, 2026-11-26).
//
//   1. Initiation = a push into an empty socket (type-blind). A cell whose winning register
//      template drives one of its empty sockets pushes bytes into a bud sac there (stem::push,
//      drive x the cord's bandwidth gene, paying the hop loss). When the sac holds the placenta's
//      build cost (24: placenta 8, cord 16) and the site is eligible (a live cell not in a bud,
//      in water, no unpaid debt in the body, the four-type set outside the buds, the socket still
//      empty), the parent's genome is copied with entropy and the copy builds its own factory
//      (D33): one undifferentiated stem cell (the placenta, with the genome's placenta genes and
//      capacity) on a cord (the genome's cord length and cord axon genes) at that socket. The
//      sac's remainder is the placenta's store. A sac that stays unfed for the organism's
//      forgetting time decays (its contents go into the water less the world entropy rate). There
//      is no at-capacity trigger any more; a test-only option forces a start on a computer.
//   2. Cord: a bone plus one hub -> placenta axon marked as a cord, in the hub's socket. It has no
//      pump of its own: it carries the hub's drive on that socket x its bandwidth, like any axon.
//   3. Provisioning and build: the placenta pays its own basal and the cord's upkeep. When its
//      store holds the next step's cost plus the new cell's starting store (that locus's gene), it
//      builds the next cell of the genome's build order, joined to the bud by its plan axons
//      (each a bone) and a placenta -> cell feed axon, and moves the starting store in.
//   4. Abscission: when the plan is complete and viable, the cut is passive and fails with
//      kAbscissionFailRate. A clean cut: the child's cells leave as a new organism and the
//      placenta, cut free, dies (its store bursts into the field); node, cord bone and cord axon
//      are removed. A failed cut makes a colony (2026-11-26): nothing is released, the placenta
//      stays alive on its cord and the child stays bonded through it; only the bud's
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
  // Test-only: force a bud start on every computer with no bud of its own (at the first free
  // socket from its exit-socket gene, the hub paying the build cost directly), for factory tests.
  // A natural bud starts only from a sac (push v2).
  bool forceBudStart = false;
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
  // Bytes the cords carried in this tick's push (push v2: the hub's drive on the cord's socket).
  std::uint64_t cordBytes = 0;
  int sacsBuilt = 0;    // placentas built from sacs (natural starts)
  int sacsDecayed = 0;  // sacs released to the field (unfed, or their socket or cell gone)
  std::uint64_t sacUnits = 0;  // units in sacs at the end of the pass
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

// Test-only forced start (ParthenogenesisPassOptions::forceBudStart): a computer with no bud of
// its own, at an eligible free socket. False when the option is off.
bool budInitiationEligible(const Organism& organism, const SkeletonNode& computer,
                           const BarrenWorld& world, float cellSize, std::uint64_t simTick,
                           const ParthenogenesisPassOptions& options = {});
// Start a bud on that computer (no gate check): the hub pays the placenta's build cost. Test-only
// path. Returns false if it cannot be placed or paid.
bool initiateBud(Organism& organism, std::uint32_t computerId, float cellSize,
                 std::uint64_t simTick, Rng& rng, const ParthenogenesisPassOptions& options = {});
// A sac that holds the placenta's build cost at an eligible site builds the placenta, cord and
// cord bone at its socket; the rest of the sac is the placenta's store. Returns true if built
// (the sac is gone).
bool tryBuildPlacentaFromSac(Organism& organism, std::size_t sacIndex, const BarrenWorld& world,
                             float cellSize, std::uint64_t simTick, Rng& rng,
                             const ParthenogenesisPassOptions& options = {});
// Release every sac whose cell is gone (or in a bud), whose socket is no longer empty, or that
// has gone unfed for the organism's forgetting time (forgetTicks). Returns the number released.
int settleBudSacs(Organism& organism, EnergonField& field, std::uint64_t simTick, Rng& rng);
// The placenta builds the next cell of the plan if its store holds the step. Returns true if built.
bool tryBuildStep(Organism& organism, std::size_t budIndex, Rng& rng);
// The store the placenta needs before it builds the next cell (step cost + starting share).
std::uint32_t nextBuildStepNeed(const Organism& organism, const BudState& bud);
// End a bud: abscission (plan complete and viable) or release (anything else). Removes the bud.
// Tissue that does not go on to the child (the placenta, the cord, the feed axons, a dead bud's
// cells) releases its structural mass into the water (D55), drawing on `tissueRng` if given.
BudReleaseResult releaseBud(Organism& parent, std::size_t budIndex, std::vector<Organism>& newborns,
                            EnergonField& field, const BarrenWorld& world, float cellSize,
                            float heightScale, std::uint64_t simTick,
                            std::uint32_t& nextOrganismId, Rng& rng, Rng* tissueRng = nullptr);

// Reabsorb every dead colony placenta (D45: node, bones and axons removed; its store already went
// to its live neighbours at death, D35). A piece of the body left without the root leaves as its
// own organism (appended to `newborns`). Returns the number of pieces that left.
int reabsorbDeadColonyPlacentas(Organism& organism, std::vector<Organism>& newborns,
                                const BarrenWorld& world, float cellSize, float heightScale,
                                std::uint64_t simTick, std::uint32_t& nextOrganismId,
                                EnergonField& field, Rng& rng);

// A body whose bones no longer join it (bones are axons, 2026-11-26: losing the last axon on a
// pair can cut it) is split by its bones: every piece without the root leaves as its own
// organism (appended to `newborns`, ids from nextOrganismId), a piece of dead cells only is
// discarded (its structural mass released to `field`). A piece that leaves keeps every cell
// where it was: its root yaw and joint state are measured from that pose (no re-layout, D55).
// Returns the number of pieces that left.
int splitBodyIntoPieces(Organism& organism, std::vector<Organism>& newborns,
                        const BarrenWorld& world, float cellSize, float heightScale,
                        std::uint64_t simTick, std::uint32_t& nextOrganismId,
                        EnergonField& field, Rng& rng);

// Dead-cell deletion pass (D55, 2026-11-26), once per tick after the reproduction and dock
// passes, for every live organism in population order: axons marked for pruning are pruned
// (their structural mass released), every dead cell is deleted (stem::disposeDeadCells), the
// root is re-chosen by the existing rule if it was deleted (ensureKinematicRootNodeId), and a
// body left in pieces is split (splitBodyIntoPieces; pieces are appended to `population`). Each
// organism draws on its own stream (keyed by its id), so the pass does not depend on order.
struct TissueDisposalPassReport {
  int cellsRemoved = 0;
  int axonsFreed = 0;
  int axonsRemoved = 0;
  int axonsPruned = 0;
  int piecesSplit = 0;
  std::uint64_t structureReleased = 0;
  // Energy moved by the pass that is not accounted for (must be zero).
  std::int64_t energyDrift = 0;
};
TissueDisposalPassReport disposeDeadTissuePass(std::vector<Organism>& population,
                                               EnergonField& field, const BarrenWorld& world,
                                               float cellSize, float heightScale,
                                               std::uint64_t simTick,
                                               std::uint32_t& nextOrganismId);

ReproductionPassReport tickParthenogenesisPass(std::vector<Organism>& population,
                                               EnergonField& field, const BarrenWorld& world,
                                               float cellSize, float heightScale,
                                               std::uint64_t simTick,
                                               std::uint32_t& nextOrganismId,
                                               const ParthenogenesisPassOptions& options = {});

}  // namespace evolab
