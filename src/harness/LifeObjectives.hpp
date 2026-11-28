#pragma once

// The two objectives of H1 (D104, 2026-11-28; tests/TEST_PLAN.md, "The H1 objectives"):
//   (1) rung 1: the parent alive with every cell regulated;
//   (2) rung 4: reproductive progress graded from sac fill through placenta, build steps and
//       birth to a child alive at a horizon, so the landscape has a slope while births are zero.
//
// Recorders sample a run tick by tick (raw series, written to CSV: data first, aggregate later);
// the objective functions read those series. They are measurement, outside the simulation: they
// only read the population, never change it. The life tests ([life1], [life4]) and, later, the
// seed search call them.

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
  std::uint64_t otherOut = 0;   // released, birth and graft debits, discarded, built structure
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
                  senseUpkeep = 0, changeUpkeep = 0, otherIn = 0, otherOut = 0;
  };
  std::uint32_t organismId_ = 0;
  std::vector<std::uint32_t> cellIds_;
  std::vector<NeuronType> cellTypes_;
  std::vector<Ledger> previous_;
  std::vector<CellTick> ticks_;
  std::size_t indexOf(std::uint32_t cellId, NeuronType type);
};

// The rung-1 verdict of one cell over the steady-state window (TEST_PLAN.md, "Regulated").
struct CellRegulation {
  std::uint32_t cellId = 0;
  NeuronType type = NeuronType::None;
  bool aliveWholeRun = false;
  double aliveFraction = 0.0;     // of every recorded tick
  std::uint64_t windowTicks = 0;  // ticks of the window it was alive in
  std::uint64_t ticksInDebt = 0;
  std::uint32_t maxDebt = 0;
  std::uint64_t inflow = 0;   // ingested + axonIn over the window
  std::uint64_t rent = 0;     // spent over the window
  std::uint64_t outflow = 0;  // axonOut over the window
  double meanStore = 0.0;
  std::uint64_t ticksAtEmpty = 0;  // window ticks it ended with an empty store (diagnostic only)
  std::uint32_t capacity = 0;
  double fitStart = 0.0;      // least-squares store line at the window's first and last tick
  double fitEnd = 0.0;
  double trend = 0.0;         // fitEnd - fitStart
  double projected = 0.0;     // the line one more window on
  bool trendsEmpty = false;   // the line falls and reaches empty within one more window
  bool anotherFills = false;  // another live cell's line rises over the window
  // The three criteria and the verdict.
  bool debtFree = false;      // debt 0 on every tick of the window
  bool paysRent = false;      // rent <= inflow over the window
  bool notDraining = false;   // not (trendsEmpty and anotherFills)
  bool regulated = false;     // alive the whole run and all three
  double score = 0.0;         // graded, in [0, 1]
};

struct RegulationScore {
  std::uint64_t windowFirst = 0;
  std::uint64_t windowLast = 0;
  std::vector<CellRegulation> cells;
  int regulatedCells = 0;
  bool allAlive = false;
  bool regulated = false;  // the rung-1 bar: every cell alive the whole run and regulated
  double score = 0.0;      // mean of the cells' scores (H1 objective 1)
  double worst = 0.0;      // the lowest cell score
};

// Rung 1 over [windowFirst, windowLast] (inclusive ticks) of a recorded run.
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
  void sample(const CellPopulation& population, std::uint64_t tick);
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
