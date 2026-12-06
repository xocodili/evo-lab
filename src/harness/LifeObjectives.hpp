#pragma once

// Life-category objectives, measured from recorded runs (tests/TEST_PLAN.md):
//   rung 1 / rung 2 (D87, D106, D137): every cell regulated: it stays alive, its store (debt as a
//       negative store) shows no sustained decline over the window (its least-squares trend, D137),
//       and it never starves (an empty store or debt) while another cell holds a surplus; graded by
//       how far its trend is from its death threshold (D134) and how much of its rent its income
//       covers (D130); no reward for low stores. The stage-1 score of the seed search (D106) is
//       built on it (harness/Stage1.hpp);
//   rung 4 (D104; the stage-3 search, D182): reproductive progress graded from sac fill through
//       placenta, the cells its program grows, the launch and BIRTH to a viable child alive at a
//       horizon (D151), so the landscape has a slope while births are zero.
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
// builder head one instruction a tick, birth only at BIRTH, resorption when the placenta runs dry.)

// The ordinal stages; value = stage + fraction, in [0, 6] (kReproStageMax); the stage-3 objective
// is value / 6, in [0, 1] (reproductiveProgressScore).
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
// A progress value (stage + fraction) as the stage-3 objective, in [0, 1].
inline double reproductiveProgressScore(double value) {
  return value <= 0.0 ? 0.0 : value >= kReproStageMax ? 1.0 : value / kReproStageMax;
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
  ReproTick running_{};
  std::vector<ReproTick> ticks_;
};

struct ReproductiveProgress {
  ReproStage stage = ReproStage::None;
  double fraction = 0.0;
  double value = 0.0;   // stage + fraction, in [0, kReproStageMax]
  double score = 0.0;   // value / kReproStageMax (reproductiveProgressScore)
  std::uint64_t tick = 0;  // when the furthest point was first reached
};
// The furthest point of a recorded run (the maximum of stage + fraction over its ticks).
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
