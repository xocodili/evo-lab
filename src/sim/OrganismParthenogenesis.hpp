#pragma once

// Budding reproduction v1 (2026-11-25), fruiting by push (register push v2, D57, 2026-11-26).
//
//   1. Initiation = a push into an empty bud site (type-blind as to cells; socket types, D71,
//      2026-11-27: only a bud site holds a sac or a cord). A cell whose winning register
//      template drives one of its empty bud sites pushes bytes into a bud sac there (stem::push,
//      drive x the cord's bandwidth gene, paying the hop loss). When the sac holds the placenta's
//      build cost (placenta 8, cord axon and bone 8 x cord length / 1.26 each, D84: 24 at the
//      nominal 1.26, the fraction rounded up) and the site is eligible (a live cell, any cell,
//      placentas and bud cells included, D65; in water; the socket still available for growth;
//      the cell ceiling), the parent's genome is copied with entropy (judging room with the
//      placenta in the child's planned layout, its bud site being known) and the copy builds its own factory
//      (D33): one undifferentiated stem cell (the placenta, with the genome's placenta genes and
//      capacity) on a cord (the genome's cord length and cord axon genes) at that socket. The
//      sac's remainder is the placenta's store. A sac that stays unfed for the organism's
//      forgetting time decays (its contents go into the water less the world entropy rate). There
//      is no at-capacity trigger any more; a test-only option forces a start on a computer.
//   2. Cord: a bone plus one hub -> placenta axon marked as a cord, in the hub's socket. It has no
//      pump of its own: it carries the hub's drive on that socket x its bandwidth, like any axon.
//   3. Provisioning and build: the placenta pays its own basal and the cord's upkeep. Since
//      2026-12-04 (D173, D177) its builder head runs the bud's program, one instruction a tick,
//      each paid from its store; an instruction it cannot pay waits; GROW builds a cell and moves
//      its starting store in, WIRE grows an axon (build::stepBud, BuildProgram.hpp). The rest of
//      this point describes the old builder it replaced (one locus a step in the build order,
//      with all its plan axons), whose geometry the kite program reproduces: until then, when its
//      store held the next step's cost plus the new cell's starting store (that locus's gene), it
//      built the next cell of the genome's build order and moved the starting store in (one hop
//      along the feed axon, paying its hop loss). The child grows back from its mouth (D88,
//      2026-11-27): its frame follows the cord, so its north (turn 0, its first cell's socket 0)
//      points from its first cell to the placenta and its body grows away from the placenta and
//      the parent; every step is placed in that turned frame. Since D98 (local frames,
//      LocalFrames.hpp) this is the general rule: the placenta counts from its cord (its socket 0
//      faces the hub, the first cell hangs off its socket 4), the first cell from the placenta, and
//      every later cell from the cell it is placed off; each cell carries its frame. The first cell hangs off the
//      placenta along the cord on the placenta's one feed axon (its bone, seated in the cell's
//      socket facing the placenta); every later cell is joined to the cells already built by its
//      plan axons (each a bone) only. The placenta feeds only that first cell (D89): no feed or
//      return axon to any other cell; the child's own axons push the energy on. The step costs
//      kParthenogenesisStepBasalCost for the cell (6,600, D143) and stem::lengthBuildCost for its
//      bone and each axon (D143, 2026-11-30; was D84's 8 x length / 1.26), whole bytes by
//      stochastic rounding.
//   4. Abscission: when the program executes BIRTH (D177, 2026-12-04; until then when the plan
//      was complete, D85) and the bud is viable, the cut is passive and fails with
//      kAbscissionFailRate. A clean cut: the child's cells leave as a new organism and the
//      placenta is withdrawn up its cord into the hub (D236, 2026-12-11; until then it died cut
//      free and its store burst into the field). A failed cut makes a colony (2026-11-26): nothing is released, the placenta
//      stays alive on its cord and the child stays bonded through it; only the bud's
//      bookkeeping ends. A colony placenta that dies later is reabsorbed (D45) and a piece of
//      the body left without the root leaves as its own organism.
//   5. If the placenta dies first (debt), or the hub cannot pay the cord (D236), the child is
//      released at once: born if viable; if not, a separate body whose cells die there. The
//      placenta is withdrawn up its cord (D236, 2026-12-11; until then the bud died attached,
//      each dying cell passing its store to live neighbours, D35, and the placenta was
//      reabsorbed into the water, D45).

#include "sim/Genome.hpp"
#include "sim/Organism.hpp"

#include <cstdint>
#include <optional>
#include <vector>

namespace evolab {

class BarrenWorld;
class EnergonField;

struct ParthenogenesisPassOptions {
  // Entropy of the genome copy (test-only override; unset: the world's rates, worldCopyRates of
  // the world's entropy rate, D138).
  std::optional<GenomeCopyRates> copyRates;
  // Test-only: force a bud start on every computer with no bud of its own (at the first available
  // bud site from its exit-socket gene, the hub paying the build cost directly), for factory tests.
  // A natural bud starts only from a sac (push v2).
  bool forceBudStart = false;
};

// What one pass did (telemetry; energyDrift must be zero: the pass only moves energy between
// stores, entropy and the field).
// The books of organisms a split ended (D129: any split ends the old organism; every piece,
// the root's included, starts its own books at zero, no piece privileged). What the old
// organism booked in its life stays in the world ledger (CellPopulation's retired books, as a dead
// organism's do): its cumulative entropy, releases to the field, endowment and intake from the
// field. It holds nothing (its cells, stores and structure went on in the pieces).
struct EndedOrganismBooks {
  std::uint64_t entropy = 0;
  std::uint64_t toField = 0;
  std::uint64_t endowment = 0;
  std::uint64_t fromField = 0;
  // Take `organism`'s cumulative books (it starts again from zero).
  void takeFrom(Organism& organism);
  void add(const EndedOrganismBooks& other);
  // Its share of stem::organismEnergy (entropy and releases; it holds nothing).
  std::int64_t energy() const {
    return static_cast<std::int64_t>(entropy) + static_cast<std::int64_t>(toField);
  }
};

struct ReproductionPassReport {
  int budsStarted = 0;
  // GROWs executed by the buds' builder heads (D173), and GROWs that fizzled (no room, a held
  // socket, no length planned there, a locus already grown).
  int buildSteps = 0;
  int buildStepsBlocked = 0;
  // GROW steps that found no room for their cell (each tick a GROW waits for room counts; D208).
  int buildStepsNoRoom = 0;
  // Instructions the buds' heads executed, and instructions that waited (the placenta could not
  // pay).
  int instructions = 0;
  int instructionWaits = 0;
  // D208: instructions that waited because a GROW had no room for its cell (nothing paid).
  int instructionRoomWaits = 0;
  // D213: instructions that waited because the head was held on a WIRE whose axon is not yet
  // fully grown (nothing paid).
  int instructionGrowthWaits = 0;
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
  EndedOrganismBooks endedBooks;  // the books of organisms its colony splits ended (D129)
  std::int64_t energyDrift = 0;
};

struct BudReleaseResult {
  bool born = false;
  bool cutFailed = false;
  bool colony = false;  // viable, cut failed: the child stays bonded through the placenta
  std::uint32_t childId = 0;
};

// What a sac must hold before it builds a placenta on a cord of this length: the placenta's build
// cost (a cell, plus the cord axon and its bone priced by length, D84) with the length-priced
// fraction rounded up (the test in tryBuildPlacentaFromSac; exposed for the life tests' graded
// reproductive progress, harness/LifeObjectives.hpp). At the world's entropy rate (D138: the
// placenta's entropy-priced capacities).
std::uint32_t placentaBuildBytes(const FruitingGenes& factory, float entropyRate);
// D146: the placenta's own upkeep a tick, as its factory genes build it (D125, D128: the cell's
// basal with its specialties, its sense and its register), at the world's entropy rate (D138). A
// sac's tissue pays this x the fraction of the placenta built (placentaBuildBytes), first from
// that tick's inflow into the sac, the rest from the tissue itself (stem::push; B with resorption).
float placentaUpkeepPerTick(const FruitingGenes& factory, float entropyRate);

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

// The plan an organism would fruit from (D53, D123, 2026-11-29): plans live in cells
// (SkeletonNode::plan), so this is the plan of the cell that would fruit: the first live cell with
// a bud site outside any bud (node order), else the computer, else any live cell with a plan; for
// a body never given one (assembled by hand, tests) its own body read as a genome (extractGenome,
// its buds left out). For a genome save, a viewer or a test; budding reads the budding cell's own.
Genome carriedGenome(const Organism& organism);
// That plan itself, or nullptr for a body never given one.
const Genome* fruitingPlan(const Organism& organism);
// An organism's generation (D129): its fruiting cell's plan's (fruitingPlan; 0 if none). Its cells
// can carry plans of other generations (a colony's child half one more, a grafted cell its
// donor's): the cell that would fruit decides, as it decides what the body passes on.
std::uint32_t organismGeneration(const Organism& organism);

// Test-only forced start (ParthenogenesisPassOptions::forceBudStart): a computer with no bud of
// its own, at an eligible free socket. False when the option is off.
bool budInitiationEligible(const Organism& organism, const SkeletonNode& computer,
                           const BarrenWorld& world, float cellSize, std::uint64_t simTick,
                           const ParthenogenesisPassOptions& options = {});
// Start a bud on that computer (no gate check): the hub pays the placenta's build cost. Test-only
// path. Returns false if it cannot be placed or paid.
bool initiateBud(Organism& organism, std::uint32_t computerId, float cellSize,
                 std::uint64_t simTick, float entropyRate, Rng& rng,
                 const ParthenogenesisPassOptions& options = {});
// A sac that holds the placenta's build cost at an eligible site builds the placenta, cord and
// cord bone at its socket; the rest of the sac is the placenta's store. Returns true if built
// (the sac is gone).
bool tryBuildPlacentaFromSac(Organism& organism, std::size_t sacIndex, const BarrenWorld& world,
                             float cellSize, std::uint64_t simTick, Rng& rng,
                             const ParthenogenesisPassOptions& options = {});
// Release every sac whose cell is gone, whose socket is no longer empty, or that
// has gone unfed for the organism's forgetting time (forgetTicks). Returns the number released.
int settleBudSacs(Organism& organism, EnergonField& field, std::uint64_t simTick,
                  float entropyRate, Rng& rng);
// The placenta builds the child by running the bud's program, one instruction a tick
// (build::stepBud, BuildProgram.hpp; D173, D177). The old builder (tryBuildStep,
// nextBuildStepNeed) was removed on 2026-12-04; build::budNextNeed is what the next instruction
// needs.
// End a bud. Removes the bud. The program's BIRTH calls it (build::stepBud); so does the pass for
// a bud whose placenta died (starved, or its head halted and it ran dry), whose copy could not seat
// a cell, or (D236) whose hub could not pay its cord's rent this tick. Viable: the plan executed and
// the four types live among the bud's cells (D236: the placenta's state does not enter). A viable
// bud draws the cut; a failed cut makes a colony, exactly as before D236. Otherwise (D236, Paul
// 2026-12-11) the child, every bud cell (a dying one too), is released at once as its own body
// with the axons among its cells: born if viable; if not, its cells die there (staged death,
// stem::killCells) and, with no live differentiated cell, the organism-death rule sends what it
// holds into the water. A bud cell's joins into the placenta open there (free sticks on the
// child); the placenta's own joins to the bud fold their structure into it. The placenta is
// withdrawn up its cord (CellDeathStage::Withdrawn, the cord `withdrawing`, Organism::withdrawals;
// stem::withdrawPlacentas refunds its store, its structure and the cord's to the hub). An axon
// from a bud cell to another parent cell is cut, its structure into the water (D55), drawing on
// `tissueRng` if given; with no cord left the placenta goes into the water.
BudReleaseResult releaseBud(Organism& parent, std::size_t budIndex, std::vector<Organism>& newborns,
                            EnergonField& field, const BarrenWorld& world, float cellSize,
                            float heightScale, std::uint64_t simTick,
                            std::uint32_t& nextOrganismId, Rng& rng, Rng* tissueRng = nullptr);

// --- Born as if (D187, Paul 2026-12-04) ------------------------------------------------------
// Gen-0 and every genome-file spawn are built by exactly the child's path: a stand-in placenta
// (build::buildAsIfBorn, BuildProgram.hpp) runs the whole program, and its BIRTH ends here.
// The placenta its factory genes build (placeBudAt's cell; D33, D71, D122), no id, no position.
SkeletonNode placentaCellOf(const FruitingGenes& factory);
// BIRTH's release with no parent: releaseBud's viability rule (the plan executed, the placenta
// alive, the four types among the bud's cells) and its child (makeChild: the bud's live cells under
// their locus ids, each in its genome frame, its axons among them and its loose axons, the bud's
// genes). There is no cut (no parent to cut from, so no draw) and nothing is reabsorbed or released
// into the water: the stand-in placenta and its feed axon are removed with the bud. The child's
// heading is the stand-in's yaw turned by the child's frame turn (childFrameTurn), unjittered (a
// spawn takes no draws); `childId` and `simTick` as releaseBud's. False (and `standIn` left as it
// was) if the bud is not viable.
bool releaseBudAsIfBorn(Organism& standIn, std::size_t budIndex, std::uint32_t childId,
                        std::uint64_t simTick, Organism& child);

// Reabsorb every dead colony placenta (D45: node, bones and axons removed). D236: once its staged
// death is over (it pushed what it could while dying); what it still holds goes into the water. A piece of the body left without the root leaves as its
// own organism (appended to `newborns`). Returns the number of pieces that left.
int reabsorbDeadColonyPlacentas(Organism& organism, std::vector<Organism>& newborns,
                                const BarrenWorld& world, float cellSize, float heightScale,
                                std::uint64_t simTick, std::uint32_t& nextOrganismId,
                                EnergonField& field, Rng& rng, EndedOrganismBooks& ended);

// A body whose bones no longer join it (bones are axons, 2026-11-26: losing the last axon on a
// pair can cut it) is split by its bones: every piece without the root leaves as its own
// organism (appended to `newborns`, ids from nextOrganismId), a piece of dead cells only is
// discarded (its structural mass released to `field`). A piece that leaves keeps every cell
// where it was: its root yaw and joint state are measured from that pose (no re-layout, D55).
// Returns the number of pieces that left. Any split ends the old organism (D129): when a piece
// leaves, the root's piece takes a new id too (ids in piece order), and every piece records
// `parentOrganismId` (the old id), `origin` (`kind`) and `originTick`. No piece is privileged: the
// root's piece, as every other, starts its books (createdAtTick = simTick, the cumulative ledgers
// and offspring count at zero); the old organism's books are added to `ended`.
int splitBodyIntoPieces(Organism& organism, std::vector<Organism>& newborns,
                        const BarrenWorld& world, float cellSize, float heightScale,
                        std::uint64_t simTick, std::uint32_t& nextOrganismId,
                        EnergonField& field, Rng& rng, EndedOrganismBooks& ended,
                        OrganismOrigin kind = OrganismOrigin::Split);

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
  int axonsPruned = 0;       // D236: axons deleted by pruneAxons (withered away, or pruned)
  int placentasWithdrawn = 0;  // D236: withdrawals finished (stem::withdrawPlacentas)
  int piecesSplit = 0;
  std::uint64_t structureReleased = 0;
  EndedOrganismBooks endedBooks;  // the books of organisms its splits ended (D129)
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
