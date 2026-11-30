#include "harness/LifeObjectives.hpp"

#include "sim/Capacities.hpp"
#include "sim/CellPopulation.hpp"
#include "sim/GrowthPlacement.hpp"
#include "sim/NeuralAxon.hpp"
#include "sim/Organism.hpp"
#include "sim/OrganismParthenogenesis.hpp"
#include "sim/StemPhysics.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <limits>
#include <sstream>

namespace evolab::harness {

namespace {

const char* typeName(NeuronType t) {
  switch (t) {
    case NeuronType::Mouth: return "M";
    case NeuronType::Perceptor: return "P";
    case NeuronType::Computer: return "C";
    case NeuronType::Actuator: return "A";
    case NeuronType::None: break;
  }
  return "-";
}

std::string joined(const std::vector<std::uint32_t>& values) {
  std::string out;
  for (std::size_t i = 0; i < values.size(); ++i) {
    out += (i == 0 ? "" : ";") + std::to_string(values[i]);
  }
  return out;
}

}  // namespace

// --- Rung 1 ---------------------------------------------------------------------------------

std::size_t CellRecorder::indexOf(std::uint32_t cellId, NeuronType type) {
  for (std::size_t i = 0; i < cellIds_.size(); ++i) {
    if (cellIds_[i] == cellId) {
      return i;
    }
  }
  cellIds_.push_back(cellId);
  cellTypes_.push_back(type);
  previous_.push_back({});
  return cellIds_.size() - 1;
}

void CellRecorder::baseline(const CellPopulation& population) {
  const Organism* organism = population.findByLineage(organismId_);  // through splits (D129)
  if (organism == nullptr) {
    return;
  }
  for (const SkeletonNode& node : organism->nodes) {
    if (node.neuron == NeuronType::None || nodeInBud(*organism, node.id)) {
      continue;
    }
    Ledger& l = previous_[indexOf(node.id, node.neuron)];
    l = {node.ledgerIngested, node.ledgerAxonIn, node.ledgerAxonOut, node.ledgerSpent,
         node.registerUpkeepPaidTotal, node.tasteUpkeepPaidTotal, node.changeCostPaidTotal,
         node.ledgerBirthIn + node.ledgerGraftIn,
         node.ledgerReleased + node.ledgerBirthOut + node.ledgerGraftOut + node.ledgerBuiltOut,
         node.ledgerDiscarded};
  }
}

void CellRecorder::sample(const CellPopulation& population, std::uint64_t tick,
                          float entropyRate) {
  const Organism* organism = population.findByLineage(organismId_);
  std::vector<bool> seen(cellIds_.size(), false);
  if (organism != nullptr) {
    for (const SkeletonNode& node : organism->nodes) {
      if (node.neuron == NeuronType::None || nodeInBud(*organism, node.id)) {
        continue;
      }
      const std::size_t i = indexOf(node.id, node.neuron);
      seen.resize(cellIds_.size(), false);
      seen[i] = true;
      cellUids_.resize(cellIds_.size(), 0);
      cellUids_[i] = node.uid;
      const Ledger now{node.ledgerIngested, node.ledgerAxonIn, node.ledgerAxonOut,
                       node.ledgerSpent, node.registerUpkeepPaidTotal, node.tasteUpkeepPaidTotal,
                       node.changeCostPaidTotal,
                       node.ledgerBirthIn + node.ledgerGraftIn,
                       node.ledgerReleased + node.ledgerBirthOut + node.ledgerGraftOut +
                           node.ledgerBuiltOut,
                       node.ledgerDiscarded};
      const Ledger& was = previous_[i];
      CellTick row;
      row.tick = tick;
      row.cellId = node.id;
      row.cellUid = node.uid;
      row.type = node.neuron;
      row.alive = organism->alive && node.alive;
      row.store = static_cast<std::uint32_t>(node.store.size());
      row.capacity = static_cast<std::uint32_t>(capacity::storeCapacity(*organism, node));
      row.ingested = now.ingested - was.ingested;
      row.axonIn = now.axonIn - was.axonIn;
      row.axonOut = now.axonOut - was.axonOut;
      row.spent = now.spent - was.spent;
      row.registerUpkeep = now.registerUpkeep - was.registerUpkeep;
      row.senseUpkeep = now.senseUpkeep - was.senseUpkeep;
      row.changeUpkeep = now.changeUpkeep - was.changeUpkeep;
      row.otherIn = now.otherIn - was.otherIn;
      row.otherOut = now.otherOut - was.otherOut;
      row.discarded = now.discarded - was.discarded;
      row.debt = node.debtBytes;
      // D134's death threshold, as payUpkeep reads it (StemPhysics.cpp): past it the cell dies.
      row.deathDebt = row.alive ? std::max(0.0f, node.cellGraceGene) *
                                      stem::cellUpkeepPerTick(*organism, node, entropyRate)
                                : 0.0f;
      const std::size_t sockets = node.socketTypes.size();
      row.socketIn.assign(sockets, 0);
      row.socketOut.assign(sockets, 0);
      std::uint64_t axonCarried = 0;
      for (const NeuralAxon& axon : organism->neuralAxons) {
        if (axon.srcNodeId == node.id && axon.srcSocket < sockets) {
          row.socketOut[axon.srcSocket] += axon.lastCarriedBytes;
        }
        if (axon.srcNodeId == node.id) {
          axonCarried += axon.lastCarriedBytes;
        }
        if (axon.dstNodeId == node.id && axon.uncappedNodeId != node.id &&
            axon.dstSocket < sockets) {
          row.socketIn[axon.dstSocket] += axon.lastDeliveredBytes;
        }
      }
      row.outToSacs = row.axonOut > axonCarried ? row.axonOut - axonCarried : 0;
      row.winningTemplate = node.lastTemplate;
      row.match = node.lastMatch;
      row.stateByte = node.lastEmittedByte;
      row.activation = node.activation;
      row.x = node.worldX;
      row.z = node.worldZ;
      ticks_.push_back(std::move(row));
      previous_[i] = now;
    }
  }
  for (std::size_t i = 0; i < seen.size(); ++i) {
    if (!seen[i]) {
      CellTick row;
      row.tick = tick;
      row.cellId = cellIds_[i];
      row.cellUid = i < cellUids_.size() ? cellUids_[i] : 0;
      row.type = cellTypes_[i];
      row.alive = false;
      ticks_.push_back(std::move(row));
    }
  }
}

bool CellRecorder::writeCsv(const std::string& path) const {
  std::ofstream out(path, std::ios::trunc);
  out << "tick,cell,cell_uid,type,alive,store,capacity,ingested,axon_in,axon_out,spent,register_upkeep,"
         "sense_upkeep,change_upkeep,other_in,other_out,discarded,debt,death_debt,in_by_socket,"
         "out_by_socket,"
         "out_to_sacs,template,"
         "match,state_byte,activation,x,z\n";
  char buf[64];
  for (const CellTick& r : ticks_) {
    out << r.tick << ',' << r.cellId << ',' << r.cellUid << ',' << typeName(r.type) << ',' << (r.alive ? 1 : 0) << ','
        << r.store << ',' << r.capacity << ',' << r.ingested << ',' << r.axonIn << ','
        << r.axonOut << ',' << r.spent << ',' << r.registerUpkeep << ',' << r.senseUpkeep << ','
        << r.changeUpkeep << ','
        << r.otherIn << ',' << r.otherOut << ',' << r.discarded << ',' << r.debt << ',';
    std::snprintf(buf, sizeof buf, "%.9g,", static_cast<double>(r.deathDebt));
    out << buf << joined(r.socketIn) << ','
        << joined(r.socketOut) << ',' << r.outToSacs << ',' << r.winningTemplate << ',';
    std::snprintf(buf, sizeof buf, "%.6g,%u,%.6g,%.6g,%.6g", static_cast<double>(r.match),
                  static_cast<unsigned>(r.stateByte), static_cast<double>(r.activation),
                  static_cast<double>(r.x), static_cast<double>(r.z));
    out << buf << '\n';
  }
  return static_cast<bool>(out);
}

RegulationScore rung1Regulation(const std::vector<CellTick>& ticks, std::uint64_t windowFirst,
                                std::uint64_t windowLast) {
  RegulationScore result;
  result.windowFirst = windowFirst;
  result.windowLast = windowLast;
  std::vector<std::uint32_t> ids;
  for (const CellTick& r : ticks) {
    if (std::find(ids.begin(), ids.end(), r.cellId) == ids.end()) {
      ids.push_back(r.cellId);
    }
  }
  const auto slot = [&](std::uint32_t id) {
    return static_cast<std::size_t>(std::find(ids.begin(), ids.end(), id) - ids.begin());
  };
  result.cells.resize(ids.size());
  std::vector<std::uint64_t> recorded(ids.size(), 0), aliveTicks(ids.size(), 0);
  std::vector<std::uint64_t> windowRecorded(ids.size(), 0), windowAlive(ids.size(), 0);
  // Least squares of the signed store (store - debt) on tick over each cell's live window ticks
  // (D137's trend).
  struct Fit {
    double n = 0, st = 0, ss = 0, stt = 0, sts = 0;
  };
  std::vector<Fit> fits(ids.size());
  for (std::size_t i = 0; i < ids.size(); ++i) {
    result.cells[i].cellId = ids[i];
    result.cells[i].minStore = std::numeric_limits<std::uint32_t>::max();
  }
  // The rows of one tick are recorded together (CellRecorder::sample): walk the run tick by tick,
  // so a starving cell is judged against the other cells of the same tick.
  std::size_t begin = 0;
  while (begin < ticks.size()) {
    std::size_t end = begin;
    while (end < ticks.size() && ticks[end].tick == ticks[begin].tick) {
      ++end;
    }
    const std::uint64_t tick = ticks[begin].tick;
    const bool inWindow = tick >= windowFirst && tick <= windowLast;
    for (std::size_t k = begin; k < end; ++k) {
      const CellTick& r = ticks[k];
      CellRegulation& c = result.cells[slot(r.cellId)];
      const std::size_t i = slot(r.cellId);
      c.type = r.type != NeuronType::None ? r.type : c.type;
      ++recorded[i];
      aliveTicks[i] += r.alive ? 1 : 0;
      if (inWindow) {
        ++windowRecorded[i];
        windowAlive[i] += r.alive ? 1 : 0;
      }
      if (!inWindow || !r.alive) {
        continue;
      }
      ++c.windowTicks;
      c.ticksInDebt += r.debt > 0 ? 1 : 0;
      c.maxDebt = std::max(c.maxDebt, r.debt);
      c.ingested += r.ingested;
      c.axonIn += r.axonIn;
      c.axonOut += r.axonOut;
      c.discarded += r.discarded;
      c.rent += r.spent;
      {
        const std::int64_t x = static_cast<std::int64_t>(r.ingested + r.axonIn) -
                               static_cast<std::int64_t>(r.axonOut + r.discarded);
        c.inflow += x > 0 ? static_cast<std::uint64_t>(x) : 0;
        c.outflow += x < 0 ? static_cast<std::uint64_t>(-x) : 0;
      }
      c.capacity = r.capacity;
      c.minStore = std::min(c.minStore, r.store);
      c.maxStore = std::max(c.maxStore, r.store);
      c.ticksAtEmpty += r.store == 0 ? 1 : 0;
      const bool starving = r.store == 0 || r.debt > 0;
      if (starving) {
        ++c.ticksStarving;
        bool surplusElsewhere = false;
        for (std::size_t q = begin; q < end && !surplusElsewhere; ++q) {
          const CellTick& o = ticks[q];
          // A surplus is any byte held with no debt (D130): the other cell is not starving.
          surplusElsewhere = q != k && o.alive && o.debt == 0 && o.store > 0;
        }
        c.ticksStarvedWhileSurplus += surplusElsewhere ? 1 : 0;
      }
      c.deathDebt = static_cast<double>(r.deathDebt);  // the last live window tick's
      Fit& f = fits[i];
      const double t = static_cast<double>(r.tick - windowFirst);
      // Debt as a negative store (D137): the viable range runs down to -deathDebt.
      const double s = static_cast<double>(r.store) - static_cast<double>(r.debt);
      f.n += 1;
      f.st += t;
      f.ss += s;
      f.stt += t * t;
      f.sts += t * s;
    }
    begin = end;
  }
  // The fitted line's last point is at the window's last tick; W, the trend term's scale, is the
  // window's length in ticks (D137; a test parameter: life 1's half run, life 2's whole periods).
  const double lastOffset = static_cast<double>(windowLast - windowFirst);
  const double windowLength = lastOffset + 1.0;
  for (std::size_t i = 0; i < ids.size(); ++i) {
    CellRegulation& c = result.cells[i];
    c.aliveFraction = recorded[i] > 0 ? static_cast<double>(aliveTicks[i]) /
                                            static_cast<double>(recorded[i])
                                      : 0.0;
    c.aliveWholeRun = recorded[i] > 0 && aliveTicks[i] == recorded[i];
    if (c.windowTicks == 0) {
      c.minStore = 0;
    }
    c.netIncome = static_cast<std::int64_t>(c.ingested + c.axonIn) -
                  static_cast<std::int64_t>(c.axonOut + c.discarded);
    c.grossInflow = c.ingested + c.axonIn;
    const Fit& f = fits[i];
    if (f.n > 0) {
      c.meanStore = f.ss / f.n;
      const double denom = f.n * f.stt - f.st * f.st;
      c.slope = denom > 0 ? (f.n * f.sts - f.st * f.ss) / denom : 0.0;
      c.fitStart = (f.ss - c.slope * f.st) / f.n;
      c.fitEnd = c.fitStart + c.slope * lastOffset;
    }
    const bool any = c.windowTicks > 0;
    // D137: the trend term. A line that does not decline never reaches the threshold; one that
    // does is scored by how many windows away its death is.
    if (!any) {
      c.ticksToDeath = 0.0;
      c.trendTerm = 0.0;
    } else if (c.slope >= 0.0) {
      c.ticksToDeath = std::numeric_limits<double>::infinity();
      c.trendTerm = 1.0;
    } else {
      c.ticksToDeath = std::max(0.0, (c.fitEnd + c.deathDebt) / -c.slope);
      c.trendTerm = c.ticksToDeath / (c.ticksToDeath + windowLength);
    }
    c.aliveWholeWindow = any && windowAlive[i] == windowRecorded[i];
    c.debtFree = any && c.ticksInDebt == 0;
    c.paysRent = any && c.netIncome >= static_cast<std::int64_t>(c.rent);
    c.notDeclining = any && c.slope >= 0.0;
    c.notStarving = any && c.ticksStarvedWhileSurplus == 0;
    c.regulated = c.aliveWholeWindow && c.notDeclining && c.notStarving;
    const double w = static_cast<double>(c.windowTicks);
    const double notStarvedShare =
        any ? 1.0 - static_cast<double>(c.ticksStarvedWhileSurplus) / w : 0.0;
    // D130 (2): graded, never a cliff; 1 exactly when it pays its rent (I - O = net income).
    const std::uint64_t draw = c.outflow + c.rent;
    c.rentShare = !any       ? 0.0
                  : draw == 0 ? 1.0
                              : std::min(1.0, static_cast<double>(c.inflow) /
                                                  static_cast<double>(draw));
    c.score = any ? c.aliveFraction * c.trendTerm * notStarvedShare * c.rentShare : 0.0;
  }
  result.allAlive = !result.cells.empty();
  result.regulated = !result.cells.empty();
  result.worst = result.cells.empty() ? 0.0 : 1.0;
  double sum = 0.0;
  for (const CellRegulation& c : result.cells) {
    result.allAlive = result.allAlive && c.aliveWholeRun;
    result.regulated = result.regulated && c.regulated;
    result.regulatedCells += c.regulated ? 1 : 0;
    result.worst = std::min(result.worst, c.score);
    sum += c.score;
  }
  result.score = result.cells.empty() ? 0.0 : sum / static_cast<double>(result.cells.size());
  return result;
}

std::string formatRegulation(const RegulationScore& s) {
  std::ostringstream out;
  out << "regulation, window ticks " << s.windowFirst << ".." << s.windowLast << "\n";
  char buf[1024];
  for (const CellRegulation& c : s.cells) {
    char ttd[32];
    if (std::isinf(c.ticksToDeath)) {
      std::snprintf(ttd, sizeof ttd, "never");
    } else {
      std::snprintf(ttd, sizeof ttd, "%.0f", c.ticksToDeath);
    }
    std::snprintf(
        buf, sizeof buf,
        "  cell %u %s: %s | alive %s (%.3f) | trend %s (store - debt fit %.1f -> %.1f, slope"
        " %.4g a tick; death at -%.1f in %s ticks; term %.4f) | not starving %s (empty or in"
        " debt %llu ticks, %llu of them while another held a surplus) | rent share %.4f = I %llu"
        " / (O %llu + rent %llu) (net income %lld = eaten %llu + in %llu - out %llu - discarded"
        " %llu; gross inflow %llu) | diagnostics: debt-free %s (in debt %llu of %llu ticks, max"
        " %u), pays rent %s; store mean %.1f, min %u, max %u of %u | score %.4f\n",
        c.cellId, typeName(c.type), c.regulated ? "REGULATED" : "not regulated",
        c.aliveWholeWindow ? "yes" : "no", c.aliveFraction,
        c.notDeclining ? "not declining" : "declining", c.fitStart, c.fitEnd, c.slope, c.deathDebt,
        ttd, c.trendTerm, c.notStarving ? "yes" : "no",
        static_cast<unsigned long long>(c.ticksStarving),
        static_cast<unsigned long long>(c.ticksStarvedWhileSurplus), c.rentShare,
        static_cast<unsigned long long>(c.inflow), static_cast<unsigned long long>(c.outflow),
        static_cast<unsigned long long>(c.rent), static_cast<long long>(c.netIncome),
        static_cast<unsigned long long>(c.ingested), static_cast<unsigned long long>(c.axonIn),
        static_cast<unsigned long long>(c.axonOut), static_cast<unsigned long long>(c.discarded),
        static_cast<unsigned long long>(c.grossInflow), c.debtFree ? "yes" : "no",
        static_cast<unsigned long long>(c.ticksInDebt),
        static_cast<unsigned long long>(c.windowTicks), c.maxDebt, c.paysRent ? "yes" : "no",
        c.meanStore, c.minStore, c.maxStore, c.capacity, c.score);
    out << buf;
  }
  std::snprintf(buf, sizeof buf,
                "  body: %s | %d of %u cells regulated | all alive %s | score %.3f (worst %.3f)\n",
                s.regulated ? "REGULATED (bar met)" : "not regulated (bar not met)",
                s.regulatedCells, static_cast<unsigned>(s.cells.size()),
                s.allAlive ? "yes" : "no", s.score, s.worst);
  out << buf;
  return out.str();
}

// --- Rung 4 ---------------------------------------------------------------------------------

const char* reproStageName(ReproStage stage) {
  switch (stage) {
    case ReproStage::None: return "no sac";
    case ReproStage::Sac: return "sac filling";
    case ReproStage::Placenta: return "placenta building";
    case ReproStage::PlanBuilt: return "plan built, no child released";
    case ReproStage::Born: return "viable child born";
    case ReproStage::ChildSurvived: return "child alive at the horizon";
  }
  return "?";
}

void ReproRecorder::sample(const CellPopulation& population, std::uint64_t tick,
                           float entropyRate) {
  ReproTick row = running_;
  row.tick = tick;
  const ReproductionPassReport& report = population.lastReproductionReport();
  row.budsStarted += report.budsStarted;
  row.buildSteps += report.buildSteps;
  row.stepsBlocked += report.buildStepsBlocked;
  row.births += report.births;
  row.colonies += report.colonies;
  row.budsReleased += report.budsReleased;
  row.sacBytes = row.sacNeed = row.placentaStore = row.stepNeed = 0;
  row.stepsDone = row.stepsTotal = row.cellsBuilt = 0;
  row.placenta = false;

  const Organism* parent = population.findByLineage(parentId_);
  row.parentAlive = parent != nullptr && parent->alive;
  if (row.parentAlive) {
    row.sacNeed = placentaBuildBytes(parent->fruiting, entropyRate);
    for (const BudSac& sac : parent->sacs) {
      row.sacBytes = std::max(row.sacBytes,
                              static_cast<std::uint32_t>(sac.store.size() + sac.built));  // D146
    }
    if (!parent->buds.empty()) {
      const BudState& bud = parent->buds.front();
      row.placenta = true;
      if (const SkeletonNode* placenta = parent->findNode(bud.placentaNodeId)) {
        row.placentaStore = static_cast<std::uint32_t>(placenta->store.size());
      }
      row.stepNeed = nextBuildStepNeed(*parent, bud, entropyRate);
      row.stepsDone = static_cast<std::uint32_t>(bud.nextStep);
      row.stepsTotal = static_cast<std::uint32_t>(bud.genome.fruiting.buildOrder.size());
      for (const std::uint32_t id : bud.builtNodeIds) {
        const SkeletonNode* cell = id != 0 ? parent->findNode(id) : nullptr;
        row.cellsBuilt += cell != nullptr && cell->alive ? 1 : 0;
      }
    }
    // The first child: a new organism born this tick (not the parent).
    if (childId_ == 0 && report.births > 0) {
      for (const Organism& o : population.organisms()) {
        if (o.id != parentId_ && o.createdAtTick == tick) {
          childId_ = o.id;
          childBornTick = tick;
          break;
        }
      }
    }
  }
  // A bud that vanished this tick right after its last step: the plan was built and the cut made.
  if (lastPlacenta_ && !row.placenta && report.buildSteps > 0 && lastStepsTotal_ > 0 &&
      lastStepsDone_ + 1 >= lastStepsTotal_) {
    planBuilt_ = true;
  }
  planBuilt_ = planBuilt_ || report.colonies > 0 || report.births > 0;
  lastPlacenta_ = row.placenta;
  lastStepsDone_ = row.stepsDone;
  lastStepsTotal_ = row.stepsTotal;

  row.childId = childId_;
  if (childId_ != 0) {
    const Organism* child = population.findByLineage(childId_);
    row.childAlive = child != nullptr && child->alive;
    row.childAge = tick - childBornTick;
  }
  // The stage this tick.
  if (childId_ != 0 && row.childAlive && childHorizon_ > 0 && row.childAge >= childHorizon_) {
    row.stage = ReproStage::ChildSurvived;
    row.fraction = 0.0;
  } else if (childId_ != 0) {
    row.stage = ReproStage::Born;
    // Credit for the child's survival so far; a dead child keeps what it reached.
    const double age = static_cast<double>(row.childAlive ? row.childAge : running_.childAge);
    row.fraction = childHorizon_ > 0
                       ? std::min(1.0, age / static_cast<double>(childHorizon_))
                       : 0.0;
    if (!row.childAlive) {
      row.childAge = running_.childAge;
    }
  } else if (row.placenta) {
    row.stage = ReproStage::Placenta;
    const double provision =
        row.stepsDone >= row.stepsTotal || row.stepNeed == 0
            ? 0.0
            : std::min(1.0, static_cast<double>(row.placentaStore) /
                                static_cast<double>(row.stepNeed));
    // Built cells that are still alive (a child cell that starved in gestation is lost
    // progress: the cut would release a child without it), plus the next step's provision.
    row.fraction = row.stepsTotal > 0
                       ? std::min(1.0, (static_cast<double>(row.cellsBuilt) + provision) /
                                           static_cast<double>(row.stepsTotal))
                       : 0.0;
  } else if (planBuilt_) {
    row.stage = ReproStage::PlanBuilt;
    row.fraction = 0.0;
  } else if (row.sacBytes > 0) {
    row.stage = ReproStage::Sac;
    row.fraction = row.sacNeed > 0 ? std::min(1.0, static_cast<double>(row.sacBytes) /
                                                       static_cast<double>(row.sacNeed))
                                   : 0.0;
  } else {
    row.stage = ReproStage::None;
    row.fraction = 0.0;
  }
  running_ = row;
  ticks_.push_back(row);
}

bool ReproRecorder::writeCsv(const std::string& path) const {
  std::ofstream out(path, std::ios::trunc);
  out << "tick,parent_alive,sac_bytes,sac_need,placenta,placenta_store,step_need,steps_done,"
         "steps_total,cells_built,buds_started,build_steps,steps_blocked,births,colonies,"
         "buds_released,child,child_alive,child_age,stage,stage_name,fraction,value\n";
  char buf[64];
  for (const ReproTick& r : ticks_) {
    out << r.tick << ',' << (r.parentAlive ? 1 : 0) << ',' << r.sacBytes << ',' << r.sacNeed
        << ',' << (r.placenta ? 1 : 0) << ',' << r.placentaStore << ',' << r.stepNeed << ','
        << r.stepsDone << ',' << r.stepsTotal << ',' << r.cellsBuilt << ',' << r.budsStarted
        << ',' << r.buildSteps << ',' << r.stepsBlocked << ',' << r.births << ',' << r.colonies
        << ',' << r.budsReleased << ',' << r.childId << ',' << (r.childAlive ? 1 : 0) << ','
        << r.childAge << ',' << static_cast<int>(r.stage) << ',' << reproStageName(r.stage)
        << ',';
    std::snprintf(buf, sizeof buf, "%.6f,%.6f", r.fraction, r.value());
    out << buf << '\n';
  }
  return static_cast<bool>(out);
}

ReproductiveProgress rung4Progress(const std::vector<ReproTick>& ticks) {
  ReproductiveProgress best;
  bool any = false;
  for (const ReproTick& r : ticks) {
    if (!any || r.value() > best.value) {
      best.stage = r.stage;
      best.fraction = r.fraction;
      best.value = r.value();
      best.tick = r.tick;
      any = true;
    }
  }
  return best;
}

}  // namespace evolab::harness
