#include "harness/LifeObjectives.hpp"

#include "sim/Capacities.hpp"
#include "sim/CellPopulation.hpp"
#include "sim/GrowthPlacement.hpp"
#include "sim/NeuralAxon.hpp"
#include "sim/Organism.hpp"
#include "sim/OrganismParthenogenesis.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <fstream>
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
  const Organism* organism = population.findById(organismId_);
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
         node.ledgerReleased + node.ledgerBirthOut + node.ledgerGraftOut + node.ledgerDiscarded +
             node.ledgerBuiltOut};
  }
}

void CellRecorder::sample(const CellPopulation& population, std::uint64_t tick) {
  const Organism* organism = population.findById(organismId_);
  std::vector<bool> seen(cellIds_.size(), false);
  if (organism != nullptr) {
    for (const SkeletonNode& node : organism->nodes) {
      if (node.neuron == NeuronType::None || nodeInBud(*organism, node.id)) {
        continue;
      }
      const std::size_t i = indexOf(node.id, node.neuron);
      seen.resize(cellIds_.size(), false);
      seen[i] = true;
      const Ledger now{node.ledgerIngested, node.ledgerAxonIn, node.ledgerAxonOut,
                       node.ledgerSpent, node.registerUpkeepPaidTotal, node.tasteUpkeepPaidTotal,
                       node.changeCostPaidTotal,
                       node.ledgerBirthIn + node.ledgerGraftIn,
                       node.ledgerReleased + node.ledgerBirthOut + node.ledgerGraftOut +
                           node.ledgerDiscarded + node.ledgerBuiltOut};
      const Ledger& was = previous_[i];
      CellTick row;
      row.tick = tick;
      row.cellId = node.id;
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
      row.debt = node.debtBytes;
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
      row.type = cellTypes_[i];
      row.alive = false;
      ticks_.push_back(std::move(row));
    }
  }
}

bool CellRecorder::writeCsv(const std::string& path) const {
  std::ofstream out(path, std::ios::trunc);
  out << "tick,cell,type,alive,store,capacity,ingested,axon_in,axon_out,spent,register_upkeep,"
         "sense_upkeep,change_upkeep,other_in,other_out,debt,in_by_socket,out_by_socket,out_to_sacs,template,"
         "match,state_byte,activation,x,z\n";
  char buf[64];
  for (const CellTick& r : ticks_) {
    out << r.tick << ',' << r.cellId << ',' << typeName(r.type) << ',' << (r.alive ? 1 : 0) << ','
        << r.store << ',' << r.capacity << ',' << r.ingested << ',' << r.axonIn << ','
        << r.axonOut << ',' << r.spent << ',' << r.registerUpkeep << ',' << r.senseUpkeep << ','
        << r.changeUpkeep << ','
        << r.otherIn << ',' << r.otherOut << ',' << r.debt << ',' << joined(r.socketIn) << ','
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
  const double windowLength = static_cast<double>(windowLast - windowFirst);
  for (const std::uint32_t id : ids) {
    CellRegulation c;
    c.cellId = id;
    std::uint64_t recorded = 0;
    std::uint64_t aliveTicks = 0;
    // Least squares of store on tick over the window's live ticks.
    double n = 0, st = 0, ss = 0, stt = 0, sts = 0;
    for (const CellTick& r : ticks) {
      if (r.cellId != id) {
        continue;
      }
      c.type = r.type != NeuronType::None ? r.type : c.type;
      ++recorded;
      aliveTicks += r.alive ? 1 : 0;
      if (r.tick < windowFirst || r.tick > windowLast || !r.alive) {
        continue;
      }
      ++c.windowTicks;
      c.ticksInDebt += r.debt > 0 ? 1 : 0;
      c.maxDebt = std::max(c.maxDebt, r.debt);
      c.inflow += r.ingested + r.axonIn;
      c.rent += r.spent;
      c.outflow += r.axonOut;
      c.capacity = r.capacity;
      c.ticksAtEmpty += r.store == 0 ? 1 : 0;
      const double t = static_cast<double>(r.tick - windowFirst);
      const double s = static_cast<double>(r.store);
      n += 1;
      st += t;
      ss += s;
      stt += t * t;
      sts += t * s;
    }
    c.aliveFraction = recorded > 0 ? static_cast<double>(aliveTicks) / static_cast<double>(recorded)
                                   : 0.0;
    c.aliveWholeRun = recorded > 0 && aliveTicks == recorded;
    if (n > 0) {
      c.meanStore = ss / n;
      const double denom = n * stt - st * st;
      const double slope = denom > 0 ? (n * sts - st * ss) / denom : 0.0;
      const double intercept = (ss - slope * st) / n;
      c.fitStart = intercept;
      c.fitEnd = intercept + slope * windowLength;
      c.trend = c.fitEnd - c.fitStart;
      c.projected = c.fitEnd + c.trend;
    }
    c.trendsEmpty = c.windowTicks > 0 && c.trend < 0.0 && c.projected <= 0.0;
    c.debtFree = c.windowTicks > 0 && c.ticksInDebt == 0;
    c.paysRent = c.windowTicks > 0 && c.rent <= c.inflow;
    result.cells.push_back(c);
  }
  for (CellRegulation& c : result.cells) {
    for (const CellRegulation& other : result.cells) {
      if (other.cellId != c.cellId && other.windowTicks > 0 && other.trend > 0.0) {
        c.anotherFills = true;
      }
    }
    c.notDraining = c.windowTicks > 0 && !(c.trendsEmpty && c.anotherFills);
    c.regulated = c.aliveWholeRun && c.debtFree && c.paysRent && c.notDraining;
    // Graded: alive x debt-free share x rent cover x reserve cover (each in [0, 1]).
    const double debtFreeShare =
        c.windowTicks > 0 ? 1.0 - static_cast<double>(c.ticksInDebt) /
                                      static_cast<double>(c.windowTicks)
                          : 0.0;
    const double rentCover =
        c.rent == 0 ? 1.0
                    : std::min(1.0, static_cast<double>(c.inflow) / static_cast<double>(c.rent));
    // A draining cell: the share of its window-start store (the fitted line) left at the end.
    const double reserveCover =
        c.notDraining ? 1.0
                      : (c.fitStart > 0.0 ? std::clamp(c.fitEnd / c.fitStart, 0.0, 1.0) : 0.0);
    c.score = c.windowTicks > 0 ? c.aliveFraction * debtFreeShare * rentCover * reserveCover : 0.0;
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
  out << "rung 1 (regulation), window ticks " << s.windowFirst << ".." << s.windowLast << "\n";
  char buf[512];
  for (const CellRegulation& c : s.cells) {
    std::snprintf(
        buf, sizeof buf,
        "  cell %u %s: %s | alive %s (%.3f) | debt-free %s (in debt %llu of %llu ticks, max %u)"
        " | pays rent %s (inflow %llu, rent %llu, out %llu) | not draining %s (store mean %.1f"
        " of %u, empty at %llu ticks, fit %.1f -> %.1f, projected %.1f, trends to empty %s,"
        " another fills %s) | score %.3f\n",
        c.cellId, typeName(c.type), c.regulated ? "REGULATED" : "not regulated",
        c.aliveWholeRun ? "yes" : "no", c.aliveFraction, c.debtFree ? "yes" : "no",
        static_cast<unsigned long long>(c.ticksInDebt),
        static_cast<unsigned long long>(c.windowTicks), c.maxDebt, c.paysRent ? "yes" : "no",
        static_cast<unsigned long long>(c.inflow), static_cast<unsigned long long>(c.rent),
        static_cast<unsigned long long>(c.outflow), c.notDraining ? "yes" : "no", c.meanStore,
        c.capacity, static_cast<unsigned long long>(c.ticksAtEmpty), c.fitStart, c.fitEnd,
        c.projected, c.trendsEmpty ? "yes" : "no", c.anotherFills ? "yes" : "no", c.score);
    out << buf;
  }
  std::snprintf(buf, sizeof buf,
                "  body: %s | %d of %u cells regulated | all alive %s | score %.3f (worst %.3f)\n",
                s.regulated ? "REGULATED (rung 1 met)" : "not regulated (rung 1 not met)",
                s.regulatedCells, static_cast<unsigned>(s.cells.size()), s.allAlive ? "yes" : "no", s.score, s.worst);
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

void ReproRecorder::sample(const CellPopulation& population, std::uint64_t tick) {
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

  const Organism* parent = population.findById(parentId_);
  row.parentAlive = parent != nullptr && parent->alive;
  if (row.parentAlive) {
    row.sacNeed = placentaBuildBytes(placentaBoneLength(*parent));
    for (const BudSac& sac : parent->sacs) {
      row.sacBytes = std::max(row.sacBytes, static_cast<std::uint32_t>(sac.store.size()));
    }
    if (!parent->buds.empty()) {
      const BudState& bud = parent->buds.front();
      row.placenta = true;
      if (const SkeletonNode* placenta = parent->findNode(bud.placentaNodeId)) {
        row.placentaStore = static_cast<std::uint32_t>(placenta->store.size());
      }
      row.stepNeed = nextBuildStepNeed(*parent, bud);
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
    const Organism* child = population.findById(childId_);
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
