#pragma once

// Life-category objectives, measured from recorded runs (tests/TEST_PLAN.md):
//   rung 1 / rung 2 (D87, D106): every cell regulated: it pays its own upkeep from its net income,
//       never starves (an empty store or debt) while another cell holds a surplus, and stays out
//       of debt; no reward for low stores. The stage-1 score of the seed search (D106) is built
//       on it (harness/Stage1.hpp);
//   rung 4 (D104, stage 2 of D106): reproductive progress graded from sac fill through placenta,
//       build steps and birth to a child alive at a horizon, so the landscape has a slope while
//       births are zero.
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
  // Per socket, in the cell's own count (D98): bytes delivered in along axons ending there, and
  // bytes pushed out along axons leaving there. outToSacs: the rest of axonOut (into bud sacs).
  std::vector<std::uint32_t> socketIn;
  std::vector<std::uint32_t> socketOut;
  std::uint64_t outToSacs = 0;
  int winningTemplate = -1;
  float match = 0.0f;
  std::uint8_t stateByte = 0;  // the level it emitted (its signal level, 0..63)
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
  // organism that is gone, is recorded dead.
  void sample(const CellPopulation& population, std::uint64_t tick);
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

// The regulation verdict of one cell over a window (TEST_PLAN.md, "Regulated"; D87, D106, D130;
// QA 2026-11-28 M-4, QA 2026-11-29 M-1). Criteria, each read off the raw series with no threshold:
//   alive:       alive on every recorded tick of the run;
//   debt-free:   its unpaid rent (debtBytes) is 0 at the end of every window tick;
//   pays rent:   its rent over the window is no more than its net income: what it kept of the
//                food it ate and the bytes delivered into it, net of what it passed on along its
//                axons and into sacs (ingested + axonIn - axonOut - discarded). Bytes that only
//                recirculate round the ring add to axonIn and axonOut alike and cancel;
//   not starving while another holds a surplus: on no window tick does it end with an empty
//                store or in debt while another live cell of the body ends that tick holding a
//                surplus. A surplus (D130) is any byte held with no debt: a store above 0 and no
//                debt, i.e. the other cell is not starving itself. So the reading never depends
//                on how large any reserve is, only on which cells are starving on that tick.
// A large or a low store is never a criterion (D106, D130 (3): the computer's reserve is left
// alone): with the same flows and the same cells starving on the same ticks, a body scores the
// same whatever its reserves, and a cell whose store never empties is never penalised for it.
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
  double meanStore = 0.0;
  std::uint32_t minStore = 0;
  std::uint32_t maxStore = 0;
  std::uint32_t capacity = 0;
  std::uint64_t ticksAtEmpty = 0;   // window ticks it ended with an empty store
  std::uint64_t ticksStarving = 0;  // window ticks with an empty store or debt
  std::uint64_t ticksStarvedWhileSurplus = 0;  // of those: another live cell held a surplus
  double fitStart = 0.0;  // least-squares store line at the window's first and last tick
  double fitEnd = 0.0;    // (diagnostic only)
  // The criteria and the verdict.
  bool debtFree = false;
  bool paysRent = false;
  bool notStarving = false;
  bool regulated = false;  // alive the whole run and all three
  // Graded, in [0, 1]: (share of the run alive) x (share of window ticks with no debt) x (share
  // of window ticks not starved while another held a surplus) x rentShare. 1 exactly when
  // regulated; each criterion it misses lowers it by how far it misses (D130: never a cliff).
  double score = 0.0;
};

struct RegulationScore {
  std::uint64_t windowFirst = 0;
  std::uint64_t windowLast = 0;
  std::vector<CellRegulation> cells;
  int regulatedCells = 0;
  bool allAlive = false;
  bool regulated = false;  // the rung's bar: every cell alive the whole run and regulated
  double score = 0.0;      // mean of the cells' scores, in [0, 1]
  double worst = 0.0;      // the lowest cell score
};

// Regulation over [windowFirst, windowLast] (inclusive ticks) of a recorded run.
RegulationScore rung1Regulation(const std::vector<CellTick>& ticks, std::uint64_t windowFirst,
                                std::uint64_t windowLast);
// A structured, printable summary (one line per cell, then the body).
std::string formatRegulation(const RegulationScore& score);

// --- Rung 4: graded reproductive progress ----------------------------------------------------

// The ordinal stages (H1 objective 2 is stage + fraction, in [0, 5]).
enum class ReproStage : int {
  None = 0,         // no sac
  Sac = 1,          // a sac filling; fraction = fullest sac / what it must hold for a placenta
  Placenta = 2,     // a placenta building the child; fraction = (built cells still alive + the
                    //   placenta's provision of the next step, its store / the step's need,
                    //   capped at 1) / cells in the plan
  PlanBuilt = 3,    // every cell built and the cut made, no child released (a colony, or a child
                    //   that was not viable); fraction 0
  Born = 4,         // a viable child released (D30); fraction = its age / the child horizon
  ChildSurvived = 5 // the child alive at the horizon: the rung-4 bar; fraction 0
};
const char* reproStageName(ReproStage stage);

struct ReproTick {
  std::uint64_t tick = 0;
  bool parentAlive = false;
  std::uint32_t sacBytes = 0;
  std::uint32_t sacNeed = 0;
  bool placenta = false;
  std::uint32_t placentaStore = 0;
  std::uint32_t stepNeed = 0;
  std::uint32_t stepsDone = 0;
  std::uint32_t stepsTotal = 0;
  std::uint32_t cellsBuilt = 0;
  int budsStarted = 0;  // cumulative, from the reproduction pass reports
  int buildSteps = 0;
  int stepsBlocked = 0;
  int births = 0;
  int colonies = 0;
  int budsReleased = 0;
  std::uint32_t childId = 0;
  bool childAlive = false;
  std::uint64_t childAge = 0;
  ReproStage stage = ReproStage::None;
  double fraction = 0.0;
  double value() const { return static_cast<double>(static_cast<int>(stage)) + fraction; }
};

class ReproRecorder {
public:
  ReproRecorder(std::uint32_t parentId, std::uint64_t childHorizonTicks)
      : parentId_(parentId), childHorizon_(childHorizonTicks) {}
  // `entropyRate`: the world's (D138), which prices the placenta and the build steps.
  void sample(const CellPopulation& population, std::uint64_t tick, float entropyRate);
  const std::vector<ReproTick>& ticks() const { return ticks_; }
  bool writeCsv(const std::string& path) const;
  std::uint32_t childId() const { return childId_; }
  std::uint64_t childHorizon() const { return childHorizon_; }

private:
  std::uint32_t parentId_ = 0;
  std::uint64_t childHorizon_ = 0;
  std::uint32_t childId_ = 0;
  std::uint64_t childBornTick = 0;
  bool planBuilt_ = false;
  std::uint32_t lastStepsDone_ = 0;
  std::uint32_t lastStepsTotal_ = 0;
  bool lastPlacenta_ = false;
  ReproTick running_{};
  std::vector<ReproTick> ticks_;
};

struct ReproductiveProgress {
  ReproStage stage = ReproStage::None;
  double fraction = 0.0;
  double value = 0.0;  // H1 objective 2
  std::uint64_t tick = 0;  // when the furthest point was first reached
};
// The furthest point of a recorded run (the maximum of stage + fraction over its ticks).
ReproductiveProgress rung4Progress(const std::vector<ReproTick>& ticks);

}  // namespace evolab::harness
