#pragma once

// Life-category objectives, measured from recorded runs (tests/TEST_PLAN.md):
//   rung 1 / rung 2 (D87, D106, D137): every cell regulated: it stays alive, its store (debt as a
//       negative store) shows no sustained decline over the window (its least-squares trend, D137),
//       and it never starves (an empty store or debt) while another cell holds a surplus; graded by
//       how far its trend is from its death threshold (D134) and how much of its rent its income
//       covers (D130); no reward for low stores. The stage-1 score of the seed search (D106) is
//       built on it (harness/Stage1.hpp);
//   rung 4 (D104; the stage-3 search, D182; D211): the birth score, per run: 0.5 x plan progress
//       (how close the child as it stands is to the launchable child its plan describes, in the
//       plan's steps: the placenta, each cell and axon built, each launch check's closeness, each
//       adult setter, BIRTH) + 0.5 x child health (the share of the horizon the child is healthy,
//       D198), so the landscape has a slope while births are zero and inside the launch loop. The ordinal stages (sac, placenta, launch, BIRTH, born,
//       survived) are kept for the reports.
//
// Recorders sample a run tick by tick (raw series, written to CSV: data first, aggregate later);
// the objective functions read those series. They are measurement, outside the simulation: they
// only read the population, never change it. The life tests ([life1], [life2], [life4]) and the
// seed search (evo-lab-search) call them.

#include "sim/Genome.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace evolab {
class CellPopulation;
class Organism;
struct NeuralAxon;
struct SkeletonNode;
}  // namespace evolab

namespace evolab::harness {

// --- Rung 1: per-cell, per-tick energy, control and body ---------------------------------------

struct CellTick {
  std::uint64_t tick = 0;
  std::uint32_t cellId = 0;
  std::uint64_t cellUid = 0;  // its world-unique id (D129; the id to follow across bodies)
  NeuronType type = NeuronType::None;
  bool alive = false;
  std::uint32_t store = 0;
  std::uint32_t capacity = 0;
  // This tick's flows: deltas of the cell's cumulative ledger since the previous sample.
  std::uint64_t ingested = 0;   // eaten from the field
  std::uint64_t axonIn = 0;     // delivered into it along axons
  std::uint64_t axonOut = 0;    // pushed out of it (axons and bud sacs)
  std::uint64_t spent = 0;      // rent: basal, upkeep, capacity use, plasticity, debt repaid
  std::uint64_t registerUpkeep = 0;  // of spent: the register's upkeep
  std::uint64_t senseUpkeep = 0;     // of spent: taste / the perceptor's cone
  std::uint64_t changeUpkeep = 0;    // of spent: the price of change (level bits, valves; D62)
  std::uint64_t otherIn = 0;    // birth and graft credits
  std::uint64_t otherOut = 0;   // released, birth and graft debits, built structure
  std::uint64_t discarded = 0;  // over-cap pushes into it that found no room (not kept)
  std::uint32_t debt = 0;       // unpaid rent carried forward, at the end of the tick
  // The debt past which it dies (D134): its cell grace gene x its whole upkeep a tick
  // (stem::cellUpkeepPerTick) at the end of the tick; 0 for a dead cell. The lower end of its
  // viable range (D137): a store of -deathDebt.
  float deathDebt = 0.0f;
  // Per socket, in the cell's own count (D98): bytes delivered in along axons ending there, and
  // bytes pushed out along axons leaving there. outToSacs: the rest of axonOut (into bud sacs).
  std::vector<std::uint32_t> socketIn;
  std::vector<std::uint32_t> socketOut;
  std::uint64_t outToSacs = 0;
  int winningTemplate = -1;
  float match = 0.0f;
  std::uint8_t stateByte = 0;  // its signal's senses on (bit s: sense s above threshold, D202)
  float activation = 0.0f;
  float x = 0.0f;
  float z = 0.0f;
};

// Records every cell of one organism (its own body: not a bud's placenta or cells) every tick.
class CellRecorder {
public:
  explicit CellRecorder(std::uint32_t organismId) : organismId_(organismId) {}
  // The ledger baseline (call once before the first tick, so the first deltas are that tick's).
  void baseline(const CellPopulation& population);
  // One row per cell (call after CellPopulation::tick). A cell seen before and now gone, or an
  // organism that is gone, is recorded dead. `entropyRate`: the world's (D138), which prices the
  // upkeep the death threshold is measured in.
  void sample(const CellPopulation& population, std::uint64_t tick, float entropyRate);
  const std::vector<CellTick>& ticks() const { return ticks_; }
  bool writeCsv(const std::string& path) const;

private:
  struct Ledger {
    std::uint64_t ingested = 0, axonIn = 0, axonOut = 0, spent = 0, registerUpkeep = 0,
                  senseUpkeep = 0, changeUpkeep = 0, otherIn = 0, otherOut = 0, discarded = 0;
  };
  std::uint32_t organismId_ = 0;
  std::vector<std::uint32_t> cellIds_;
  std::vector<std::uint64_t> cellUids_;  // the last world id seen for each (D129)
  std::vector<NeuronType> cellTypes_;
  std::vector<Ledger> previous_;
  std::vector<CellTick> ticks_;
  std::size_t indexOf(std::uint32_t cellId, NeuronType type);
};

// The regulation verdict of one cell over a window (TEST_PLAN.md, "Regulated"; D87, D106, D130,
// D137; QA 2026-11-28 M-4, QA 2026-11-29 M-1). Homeostasis (D137): each living cell keeps its
// store within its viable range, with no sustained decline. The range is the physics': alive
// (above its death threshold, a debt of deathDebt, D134) and at most its capacity; decline is the
// store's trend over the window, never its endpoints. Read off the raw series with no threshold:
//   alive:       alive on every recorded tick of the window (death is for good, so of the run up
//                to its end too);
//   the trend:   the least-squares line of its signed store (store - debt: debt as a negative
//                store) on the window ticks it was alive. Slope >= 0: no decline. Slope < 0: the
//                line, projected from the window's last tick, reaches the death threshold (a store
//                of -deathDebt, its value on its last live window tick) in T = (fitEnd +
//                deathDebt) / -slope ticks (0 if the line ends there already);
//   not starving while another holds a surplus: on no window tick does it end with an empty
//                store or in debt while another live cell of the body ends that tick holding a
//                surplus. A surplus (D130) is any byte held with no debt: a store above 0 and no
//                debt, i.e. the other cell is not starving itself.
// Debt within grace is inside the viable range (D137): the debt-free and pays-rent booleans of
// D130 are kept as diagnostics only, in neither the score nor the verdict.
// A large or a low store is never a criterion (D106, D130 (3)): the trend reads the store's
// slope, not its level, and a cell whose store never declines scores its trend term 1 however
// low or high it sits.
//
// The trend term (D137): 1 when the slope is >= 0, else T / (T + W), W the window's length in
// ticks: a store whose line would reach death within one window scores below 0.5, one that never
// declines 1, and a slower decline always scores higher.
//
// The graded rent share (D130 (2)): per window tick, the cell's net income that tick x_t =
// ingested + axonIn - axonOut - discarded; its inflow I = sum of max(0, x_t), its outflow O = sum
// of max(0, -x_t) (so I - O = net income, and bytes that go out and back on the same tick cancel);
// rentShare = min(1, I / (O + rent)) (1 when O + rent = 0). It is 1 exactly when the cell pays its
// rent (I >= O + rent <=> net income >= rent) and falls smoothly toward 0 as its deficit
// (O + rent - I, the rate its reserve drains) grows: rentShare = I / (I + deficit).
struct CellRegulation {
  std::uint32_t cellId = 0;
  NeuronType type = NeuronType::None;
  bool aliveWholeRun = false;
  bool aliveWholeWindow = false;  // alive on every recorded window tick (the verdict's)
  double aliveFraction = 0.0;     // of every recorded tick
  std::uint64_t windowTicks = 0;  // ticks of the window it was alive in
  std::uint64_t ticksInDebt = 0;
  std::uint32_t maxDebt = 0;
  // Flows over the window.
  std::uint64_t ingested = 0;
  std::uint64_t axonIn = 0;
  std::uint64_t axonOut = 0;
  std::uint64_t discarded = 0;
  std::int64_t netIncome = 0;    // ingested + axonIn - axonOut - discarded
  std::uint64_t grossInflow = 0;  // ingested + axonIn (diagnostic: the pre-M-4 "inflow")
  std::uint64_t inflow = 0;   // I: the sum over window ticks of the tick's net income where > 0
  std::uint64_t outflow = 0;  // O: the sum of minus the tick's net income where < 0 (I - O = net)
  std::uint64_t rent = 0;        // spent over the window
  double rentShare = 0.0;        // min(1, I / (O + rent)): how much of its draw its income covers
  // The store over the window.
  double meanStore = 0.0;  // of the signed store (store - debt)
  std::uint32_t minStore = 0;
  std::uint32_t maxStore = 0;
  std::uint32_t capacity = 0;
  std::uint64_t ticksAtEmpty = 0;   // window ticks it ended with an empty store
  std::uint64_t ticksStarving = 0;  // window ticks with an empty store or debt
  std::uint64_t ticksStarvedWhileSurplus = 0;  // of those: another live cell held a surplus
  // The trend (D137): the least-squares line of the signed store over its live window ticks.
  double fitStart = 0.0;  // the line at the window's first tick
  double fitEnd = 0.0;    // and at its last
  double slope = 0.0;     // per tick
  double deathDebt = 0.0;  // its death threshold (D134) on its last live window tick
  // Ticks from the window's end until the line reaches a store of -deathDebt; +infinity when the
  // slope is >= 0 (it never does).
  double ticksToDeath = 0.0;
  double trendTerm = 0.0;  // 1 when slope >= 0, else T / (T + W)
  // Diagnostics only (D130's strict reading, dropped from the score and verdict by D137).
  bool debtFree = false;  // no debt on any window tick
  bool paysRent = false;  // net income over the window >= its rent
  // The verdict's parts.
  bool notDeclining = false;  // slope >= 0
  bool notStarving = false;
  bool regulated = false;  // alive the whole window, not declining and not starving
  // Graded, in [0, 1]: (share of the run alive) x trendTerm x (share of window ticks not starved
  // while another held a surplus) x rentShare. Each criterion it misses lowers it by how far it
  // misses (D130: never a cliff). A cell scoring 1 is regulated; a regulated cell scores 1 when
  // its income also covers its rent.
  double score = 0.0;
};

struct RegulationScore {
  std::uint64_t windowFirst = 0;
  std::uint64_t windowLast = 0;
  std::vector<CellRegulation> cells;
  int regulatedCells = 0;
  bool allAlive = false;
  bool regulated = false;  // the rung's bar: every cell regulated
  double score = 0.0;      // mean of the cells' scores, in [0, 1]
  double worst = 0.0;      // the lowest cell score
};

// Regulation over [windowFirst, windowLast] (inclusive ticks) of a recorded run.
RegulationScore rung1Regulation(const std::vector<CellTick>& ticks, std::uint64_t windowFirst,
                                std::uint64_t windowLast);
// A structured, printable summary (one line per cell, then the body).
std::string formatRegulation(const RegulationScore& score);

// --- Rung 4: graded reproductive progress ----------------------------------------------------
// (2026-12-04, D182: rebuilt for the program builder, D173/D177: a bud is built by its placenta's
// builder head one instruction a tick, birth only at BIRTH, resorption when the placenta runs dry.
// 2026-12-07, D211: the score is plan progress plus child health; the stages are for reports.)

// D211 (Paul 2026-12-07; revised the same day: count what is built, not what is run): the birth
// plan, read from a program by a general rule. No cell kind and no gene is named; only the
// instruction kinds GROW, WIRE, LABEL, JMP / JMP?, the tests, SET / ADD and BIRTH:
//   the plan ends at the program's first BIRTH (the head halts there; nothing after it runs). No
//     BIRTH: the plan runs to the program's end and its BIRTH step can never be reached;
//   structure: every GROW and every WIRE of the plan (anywhere before BIRTH). A GROW is two items,
//     its cell and its joining axon (the axon it is born on, D206); a WIRE one, its axon. Every
//     other instruction outside the loop (TO, PTR, BACK, LABEL, DO, the jumps) counts nothing;
//   the launch loop: from the plan's first LABEL to the last jump before BIRTH that lands on it
//     backward (findLabel: JMP or JMP? whose landing LABEL is that one; the head of a go-to loop,
//     as BuildMachine::atLaunch reads it). Its checks: every test instruction (BIT, IS, HAS, KIND,
//     GE, RX) inside it, one step each. A first LABEL that no later jump lands on backward is no
//     loop: 0 checks, and the setters are counted from it;
//   the adult setters: every SET and ADD after the loop and before BIRTH, one step each;
//   BIRTH: one step.
// Total steps = 1 (the placenta forming) + GROWs (cells) + GROWs + WIREs (axons) + checks +
// setters + 1 (BIRTH).
struct BirthPlan {
  int birth = -1;      // the plan's BIRTH (the program's first; -1: none)
  int buildEnd = 0;    // before the first LABEL (no LABEL: BIRTH or the end); for reports
  int loopFirst = -1;  // the launch loop is [loopFirst, loopLast] (-1: none)
  int loopLast = -1;
  std::vector<int> grows;    // the plan's GROWs (indices)
  std::vector<int> wires;    // the plan's WIREs (indices)
  std::vector<int> checks;   // the loop's tests (indices)
  std::vector<int> setters;  // the adult setters (indices)
  // The plan's axons: each GROW's joining axon (in GROW order), then each WIRE's.
  int axons() const { return static_cast<int>(grows.size() + wires.size()); }
  int steps() const {
    return 1 + static_cast<int>(grows.size()) + axons() + static_cast<int>(checks.size()) +
           static_cast<int>(setters.size()) + 1;
  }
};
BirthPlan birthPlan(const build::Program& program);

// An axon's grown fraction (D211 rev): its rest length / its reach, at most 1 (a growing cone or
// strut, D205-D207); an axon with no reach recorded (its rest length is its gene) counts 1.
double axonGrownFraction(const NeuralAxon& axon);
// A sense's closeness on a cell (D211 rev): min(1, its level / its threshold), the level as the
// sense's bit reads it (D165: lround(reading x 63); D191: the cell's own threshold); a threshold
// of 0 reads 1. Touch (no threshold): 1 in contact, else 0. A dead cell: 0.
double senseCloseness(const Organism& body, const SkeletonNode& cell, std::size_t sense);
// The plan axon an RX on `cell`'s `socket` listens to (D211 rev), by the junction rule (D174:
// a reciprocal pair shares a socket): the inbound axon bonded there (the one RX reads: from
// another cell of the body, the first in body order); else, if an axon of `cell` is bonded out of
// that socket to a neighbour, a loose axon (a growth cone) the neighbour grows from the socket
// that bond seats in on it (the socket facing `cell`); else none.
const NeuralAxon* rxPlanAxon(const Organism& body, std::uint32_t cell, std::uint8_t socket);
// A launch check's closeness (D211 rev), read with the head on `cursor`, its pointer on
// `pointer`: BIT b: senseCloseness of the cursor cell; RX b: the plan axon's grown fraction x
// senseCloseness of its sender (0 with no plan axon); any other test, or one with NOT: its own
// reading (1 or 0, `read`).
double checkCloseness(const Organism& body, const build::Instruction& in, std::uint32_t cursor,
                      std::uint8_t pointer, bool read);

// What of a plan's structure stands now: the cells its GROWs built still alive, of its GROWs; the
// grown fractions of the axons its GROWs and WIREs built, summed (0 for one absent: never built,
// pruned or broken), of its axons.
struct PlanStructure {
  int cells = 0;
  int cellsPlanned = 0;
  double axonGrowth = 0.0;
  int axonsPlanned = 0;
};

// D211 amended again (Paul 2026-12-08: measure INTENTION): plan progress is measured against the
// plan of the genome under test (the parent's: the plan its budding cell carries, D123), never the
// bud's copy, so a copy error that drops instructions cannot shorten the plan. The bud's built
// things are matched to the parent's items by what they are, not by position:
//   a cell is (its locus, its parent locus): the locus its GROW's cell recipe builds
//     (Genome::morphology.loci[r].nodeId), and the locus of the cell the head stood on when it was
//     grown (0: the placenta). A parent GROW item's parent locus is the plan's own build tree
//     (programGrowths, the dry run); one the dry run never grows keeps no parent and matches its
//     locus alone;
//   an axon is its axon gene, by the gene's ends (AxonGenes::srcLocusId, dstLocusId), or the
//     placenta's feed gene (the feed recipe);
//   each built thing matches at most one parent item and each item at most one built thing, in
//     plan order. What the copy built that the parent's plan does not describe matches nothing.
struct PlanCellKey {
  std::uint32_t locus = 0;
  std::uint32_t parentLocus = 0;
  bool anyParent = false;  // a parent item whose place the dry run does not give
  bool valid = false;      // false: no locus (the placenta's recipe, out of range)
};
struct PlanAxonKey {
  std::uint32_t src = 0;
  std::uint32_t dst = 0;
  bool feed = false;
  bool valid = false;
};
inline constexpr std::uint32_t kNoLocus = 0xFFFFFFFFu;
PlanCellKey planCellKey(const Genome& genome, int cellRecipe, std::uint32_t parentLocus);
PlanAxonKey planAxonKey(const Genome& genome, int axonRecipe);
bool sameCell(const PlanCellKey& item, const PlanCellKey& built);
bool sameAxon(const PlanAxonKey& item, const PlanAxonKey& built);

// The parent's plan as items to reach: its BirthPlan, each GROW's cell key, and each plan axon's
// key (each GROW's joining axon, in GROW order, then each WIRE's).
struct PlanItems {
  BirthPlan plan;
  std::vector<PlanCellKey> cells;
  std::vector<PlanAxonKey> axons;
};
PlanItems planItems(const Genome& genome);

// How far one bud has come towards the launchable child the PARENT's plan describes (D211 rev,
// amended 2026-12-08), fed the bud head's executed instructions one by one (BuildMachine::lastPc,
// lastTestRead, lastCell, lastAxon; on a bud the MachineState fields; with the locus of the cell
// the head stood on) and the structure as it stands (setStructure):
//   the bud's own plan (its copy) says which of its instructions are GROWs, WIREs, checks and
//     setters, and what each GROW and WIRE built (its cell key, its axon key);
//   structure: the parent's GROW items whose matched bud cell is alive, and the parent's axon
//     items' matched bud axons' grown fractions (planStructure); a fizzled GROW or WIRE built
//     nothing and counts nothing; moves count nothing;
//   the launch readiness: the highest sum of check closeness on any one pass of the bud's loop (a
//     pass: the run of executed instructions inside the loop between entering it and moving
//     backward or leaving it; each check's closeness as the head executed it, 0 for a check read
//     with the cursor off the bud's own cells (the recorder's: budOwnsCell, D212); 0 before the
//     head reaches the loop), at most the parent's number of checks;
//   D211 amended (2026-12-07): what lies past the build counts only once a viable child is
//     released (D151; birthExecuted(true)): then the loop counts all the parent's checks if the
//     head left the bud's loop forward, plus each bud setter executed (at most the parent's
//     setters), plus BIRTH. Until then, and for good when BIRTH releases no viable child or the
//     bud is resorbed, the readiness is the best pass alone and setters and BIRTH count nothing.
// achieved() = 1 (the placenta: a bud has one) + cells + axon growth + readiness, + setters +
// BIRTH after a viable birth; steps() = the parent's plan's steps.
class BirthPlanTracker {
public:
  BirthPlanTracker() = default;
  BirthPlanTracker(const Genome& parent, const Genome& bud);
  // `cursorLocus`: the locus of the cell the head stands on (0 the placenta; kNoLocus none).
  void executed(int pc, bool testRead, std::uint32_t builtCell, std::uint32_t builtAxon,
                double closeness, std::uint32_t cursorLocus);
  // BIRTH executed; `viable`: it released a viable child (D151).
  void birthExecuted(bool viable) {
    birth_ = true;
    viable_ = viable;
  }
  bool viableBirth() const { return viable_; }
  void setStructure(const PlanStructure& structure) { structure_ = structure; }
  const PlanStructure& structure() const { return structure_; }
  const BirthPlan& plan() const { return parent_.plan; }  // the parent's
  const PlanItems& items() const { return parent_; }
  const BirthPlan& budPlan() const { return bud_; }
  // What the bud built, with what it is.
  struct BuiltCell {
    std::uint32_t id = 0;
    PlanCellKey key;
  };
  struct BuiltAxon {
    std::uint32_t id = 0;
    PlanAxonKey key;
  };
  const std::vector<BuiltCell>& builtCells() const { return cells_; }
  const std::vector<BuiltAxon>& builtAxons() const { return axons_; }
  double readiness() const;
  bool loopLeft() const { return loopLeft_; }
  int settersExecuted() const { return static_cast<int>(setters_.size()); }
  double bestPass() const { return bestPass_; }
  double achieved() const;
  int steps() const { return parent_.plan.steps(); }

private:
  PlanItems parent_;
  BirthPlan bud_;
  std::vector<PlanCellKey> budGrowKey_;  // per bud GROW (index into bud_.grows): locus, no parent
  std::vector<PlanAxonKey> budGrowAxon_;
  std::vector<PlanAxonKey> budWireAxon_;
  std::vector<BuiltCell> cells_;
  std::vector<BuiltAxon> axons_;
  std::vector<int> built_;  // bud pcs that built something (each builds once)
  PlanStructure structure_;
  int previous_ = -1;
  std::vector<std::pair<int, double>> pass_;  // checks executed on the current pass, closeness
  double bestPass_ = 0.0;
  bool loopLeft_ = false;
  std::vector<int> setters_;  // setters executed
  bool birth_ = false;
  bool viable_ = false;
};
// The structure of `tracker`'s parent plan as the bud's built things stand on `body`.
PlanStructure planStructure(const BirthPlanTracker& tracker, const Organism& body);

// The ordinal stages (for reports since D211); value = stage + fraction, in [0, 6]
// (kReproStageMax). Until D211 the stage-3 objective was value / 6.
enum class ReproStage : int {
  None = 0,          // no sac
  Sac = 1,           // a sac filling; fraction = fullest sac (loose bytes and tissue, D146) / the
                     //   placenta's price (placentaBuildBytes)
  Placenta = 2,      // a placenta formed, its head building the child; fraction = (child cells
                     //   grown and still alive + the placenta's provision of the next GROW, its
                     //   store / what that GROW needs, capped at 1, while the head stands on a
                     //   GROW) / (the plan's cells + 1): one GROW per locus, and reaching the
                     //   launch the last step
  Launch = 3,        // every cell grown and alive and the head at its launch (waiting for BIRTH);
                     //   fraction 0
  BirthReached = 4,  // BIRTH executed with no viable child released (a colony: the cut failed; or
                     //   the bud was not viable and died); fraction 0
  Born = 5,          // a viable child released (D30: plan executed, four cell types); a child
                     //   that dies before the horizon stays here; fraction 0 (D151, D182: a birth
                     //   without survival scores below 1)
  ChildSurvived = 6  // the child healthy (D198) at the horizon after its birth (D151): the bar; score 1
};
inline constexpr int kReproStageMax = static_cast<int>(ReproStage::ChildSurvived);
const char* reproStageName(ReproStage stage);
// D211: the birth score of a run's tick, in [0, 1]: 0.5 x plan progress + 0.5 x child health.
inline double birthScore(double planProgress, double childHealth) {
  return 0.5 * planProgress + 0.5 * childHealth;
}

struct ReproTick {
  std::uint64_t tick = 0;
  bool parentAlive = false;
  std::uint32_t sacBytes = 0;
  std::uint32_t sacNeed = 0;
  bool placenta = false;
  std::uint32_t placentaStore = 0;
  std::uint32_t nextNeed = 0;    // what the bud's next instruction needs in the placenta (D173)
  std::uint32_t cellsPlanned = 0;  // the plan's cells (loci), one GROW each
  std::uint32_t cellsBuilt = 0;    // of them grown and still alive
  bool atLaunch = false;           // the bud's head at its launch (budAtLaunch)
  int executed = 0;                // the bud's head: instructions executed
  int budsStarted = 0;  // cumulative, from the reproduction pass reports
  int buildSteps = 0;   // GROWs executed
  int stepsBlocked = 0;  // GROWs fizzled
  int instructions = 0;
  int instructionWaits = 0;
  int instructionRoomWaits = 0;  // D208: GROWs waiting for room (apart from payment waits)
  int instructionGrowthWaits = 0;  // D213: WIREs waiting for their axon to grow (apart again)
  int births = 0;
  int colonies = 0;
  int budsReleased = 0;    // buds that ended without a birth (resorbed, or BIRTH on an unviable bud)
  int birthsUnviable = 0;  // of them: BIRTH executed on an unviable bud
  int resorbed = 0;        // of them: the placenta ran dry before BIRTH (D146)
  std::uint32_t childId = 0;
  std::uint64_t birthTick = 0;
  bool childAlive = false;
  std::uint64_t childAge = 0;
  bool childHealthy = false;              // D198: all four cell types alive (persisting)
  std::uint64_t childHealthyTicks = 0;    // D198: ticks since BIRTH the child has been healthy
  ReproStage stage = ReproStage::None;
  double fraction = 0.0;
  double value() const { return static_cast<double>(static_cast<int>(stage)) + fraction; }
  // D211: the plan this tick (the bud's; with no bud the fullest sac's cell's plan, which the bud
  // will copy): steps achieved (the sac's fill share of the placenta's price before it forms, as a
  // fraction of that step) of its steps; its parts: cells standing of the plan's, axon growth
  // summed of its axons, the launch readiness (best pass) of its checks; BIRTH counts on the tick
  // it is executed (the bud is then gone; the structure as last seen).
  double planAchieved = 0.0;
  int planSteps = 0;
  int planCells = 0;
  int planCellsPlanned = 0;
  double planAxonGrowth = 0.0;
  int planAxons = 0;
  double readiness = 0.0;
  int launchChecks = 0;
  double planProgress = 0.0;  // the furthest share of a plan reached so far in the run
  double childHealth = 0.0;   // childHealthyTicks / the horizon, at most 1 (D198); 0 with no child
  double score() const { return birthScore(planProgress, childHealth); }
};

class ReproRecorder {
public:
  ReproRecorder(std::uint32_t parentId, std::uint64_t childHorizonTicks)
      : parentId_(parentId), childHorizon_(childHorizonTicks) {}
  // `entropyRate`: the world's (D138), which prices the placenta and the instructions. Call after
  // every CellPopulation::tick (it reads that tick's reproduction report).
  void sample(const CellPopulation& population, std::uint64_t tick, float entropyRate);
  const std::vector<ReproTick>& ticks() const { return ticks_; }
  bool writeCsv(const std::string& path) const;
  std::uint32_t childId() const { return childId_; }
  std::uint64_t childHorizon() const { return childHorizon_; }

private:
  std::uint32_t parentId_ = 0;
  std::uint64_t childHorizon_ = 0;
  std::uint32_t childId_ = 0;
  std::uint64_t childBornTick_ = 0;
  std::uint64_t childHealthyTicks_ = 0;
  bool birthReached_ = false;
  // The first bud as last seen (its placenta's id: 0 when there was none) and whether its head
  // stood on BIRTH then (a bud gone the next tick with no birth was then released by BIRTH as
  // unviable, else resorbed).
  std::uint32_t lastPlacenta_ = 0;
  bool lastAtBirth_ = false;
  // D211: the last bud's plan as its head got through it, and the head's executed count when
  // last seen (an increase: one more instruction executed, MachineState::lastPc).
  BirthPlanTracker plan_;
  int lastExecuted_ = 0;
  ReproTick running_{};
  std::vector<ReproTick> ticks_;
};

struct ReproductiveProgress {
  // The furthest stage (reports).
  ReproStage stage = ReproStage::None;
  double fraction = 0.0;
  double value = 0.0;   // stage + fraction, in [0, kReproStageMax]
  std::uint64_t tick = 0;  // when the furthest stage was first reached
  // D211: the birth score (the stage-3 objective's per-room term), the best of the run's ticks.
  double score = 0.0;
  std::uint64_t scoreTick = 0;  // when it was first reached
  double planProgress = 0.0;    // the furthest share of the plan
  double childHealth = 0.0;
  // At the tick the furthest share of the plan was first reached: steps achieved of the plan's
  // steps; cells standing of the plan's; axon growth summed of its axons; readiness of its checks.
  double planAchieved = 0.0;
  int planSteps = 0;
  int planCells = 0;
  int planCellsPlanned = 0;
  double planAxonGrowth = 0.0;
  int planAxons = 0;
  double readiness = 0.0;
  int launchChecks = 0;
};
// The furthest point of a recorded run: the furthest stage (the maximum of stage + fraction over
// its ticks), and the best birth score (D211).
ReproductiveProgress rung4Progress(const std::vector<ReproTick>& ticks);

// A recorded reproduction run, summed up (the stage-3 search's per-room breakdown, D182).
struct ReproOutcome {
  ReproductiveProgress progress;  // the furthest point (objective: progress.score)
  ReproTick end;                  // the run's last tick (cumulative counters)
  std::uint64_t firstSacTick = 0;       // first tick with a sac (0: never)
  std::uint64_t firstPlacentaTick = 0;  // first tick a placenta stood (0: never)
  std::uint64_t firstLaunchTick = 0;    // first tick at the launch with every cell (0: never)
  std::uint64_t birthTick = 0;          // the first viable child's birth (0: none)
  bool childSurvived = false;           // alive at the horizon after its birth (D151)
  std::uint64_t childAge = 0;           // the age it reached (at the run's end or its death)
  bool childAliveAtEnd = false;
  bool parentAliveAtEnd = false;
  std::uint32_t maxCellsBuilt = 0;   // the most child cells standing at once
  std::uint32_t cellsPlanned = 0;    // the plan's cells (of the last bud seen)
};
ReproOutcome reproOutcome(const std::vector<ReproTick>& ticks);
// One line: the furthest stage, when, and what the run did (buds, GROWs, BIRTH, the child).
std::string formatReproOutcome(const ReproOutcome& outcome);

}  // namespace evolab::harness
