#include "harness/LifeObjectives.hpp"

#include "sim/BuildProgram.hpp"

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
    case NeuronType::Placenta: return "Pl";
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
    if (!isBodyCellType(node.neuron) || nodeInBud(*organism, node.id)) {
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
      if (!isBodyCellType(node.neuron) || nodeInBud(*organism, node.id)) {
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
      row.stateByte = node.lastEmitted.onBits();  // D202: per sense, on (level > 0)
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
    case ReproStage::Placenta: return "placenta building the child";
    case ReproStage::Launch: return "every cell grown, head at the launch";
    case ReproStage::BirthReached: return "BIRTH reached, no viable child released";
    case ReproStage::Born: return "viable child born";
    case ReproStage::ChildSurvived: return "child alive at the horizon";
  }
  return "?";
}

BirthPlan birthPlan(const build::Program& program) {
  BirthPlan plan;
  const int size = static_cast<int>(program.size());
  for (int i = 0; i < size && plan.birth < 0; ++i) {
    if (program[static_cast<std::size_t>(i)].op == build::Op::Birth) {
      plan.birth = i;
    }
  }
  const int end = plan.birth >= 0 ? plan.birth : size;  // the plan: [0, end), then BIRTH
  int label = -1;
  for (int i = 0; i < end; ++i) {
    const build::Op op = program[static_cast<std::size_t>(i)].op;
    if (op == build::Op::Label && label < 0) {
      label = i;
    }
    if (op == build::Op::Grow) {
      plan.grows.push_back(i);
    } else if (op == build::Op::Wire) {
      plan.wires.push_back(i);
    }
  }
  plan.buildEnd = label >= 0 ? label : end;
  if (label < 0) {
    return plan;
  }
  // The launch loop: the last jump before BIRTH that lands on the first LABEL backward.
  for (int j = end - 1; j > label && plan.loopLast < 0; --j) {
    const build::Instruction& in = program[static_cast<std::size_t>(j)];
    if ((in.op == build::Op::Jmp || in.op == build::Op::JmpIf) &&
        build::findLabel(program, j, in.a) == label) {
      plan.loopFirst = label;
      plan.loopLast = j;
    }
  }
  for (int i = label; i <= plan.loopLast; ++i) {
    if (build::opIsTest(program[static_cast<std::size_t>(i)].op)) {
      plan.checks.push_back(i);
    }
  }
  // The adult setters: after the loop (from the first LABEL when it heads no loop), before BIRTH.
  for (int i = plan.loopLast >= 0 ? plan.loopLast + 1 : label; i < end; ++i) {
    const build::Op op = program[static_cast<std::size_t>(i)].op;
    if (op == build::Op::Set || op == build::Op::Add) {
      plan.setters.push_back(i);
    }
  }
  return plan;
}

double axonGrownFraction(const NeuralAxon& axon) {
  if (axon.boneReach <= 0.0f) {
    return 1.0;  // no reach recorded: its rest length is its gene
  }
  return std::min(1.0, std::max(0.0, static_cast<double>(axon.boneRestLength)) /
                           static_cast<double>(axon.boneReach));
}

double senseCloseness(const Organism& body, const SkeletonNode& cell, std::size_t sense) {
  if (!cell.alive || sense >= kSignalBits) {
    return 0.0;
  }
  const stem::SenseReadings reading = stem::stemSenseReadings(body, cell);
  const float r = std::min(1.0f, std::max(0.0f, reading[sense]));
  const long level = std::lround(r * static_cast<float>(kSignalLevelMax));
  if (sense == static_cast<std::size_t>(SenseBit::Touch)) {
    return level > 0 ? 1.0 : 0.0;
  }
  const int threshold = cell.senseThresholds[senseThresholdSlot(sense)];
  if (threshold <= 0) {
    return 1.0;
  }
  return std::min(1.0, static_cast<double>(level) / static_cast<double>(threshold));
}

const NeuralAxon* rxPlanAxon(const Organism& body, std::uint32_t cell, std::uint8_t socket) {
  // The inbound axon bonded at the socket (as RX reads it).
  for (const NeuralAxon& axon : body.neuralAxons) {
    if (axon.dstNodeId == cell && axon.dstSocket == socket && axon.uncappedNodeId == 0 &&
        axon.srcNodeId != cell && body.findNode(axon.srcNodeId) != nullptr) {
      return &axon;
    }
  }
  // Else the neighbour across the socket (a bond of this cell out of it) and a growth cone the
  // neighbour grows from the socket that bond seats in on it.
  for (const NeuralAxon& out : body.neuralAxons) {
    if (out.srcNodeId != cell || out.srcSocket != socket || out.uncappedNodeId != 0 ||
        out.dstNodeId == cell || body.findNode(out.dstNodeId) == nullptr) {
      continue;
    }
    for (const NeuralAxon& cone : body.neuralAxons) {
      if (cone.srcNodeId == out.dstNodeId && cone.srcSocket == out.dstSocket &&
          cone.uncappedNodeId != 0) {
        return &cone;
      }
    }
    return nullptr;
  }
  return nullptr;
}

double checkCloseness(const Organism& body, const build::Instruction& in, std::uint32_t cursor,
                      std::uint8_t pointer, bool read) {
  const SkeletonNode* cell = body.findNode(cursor);
  if (cell == nullptr || in.invert || (in.op != build::Op::Bit && in.op != build::Op::Rx) ||
      in.a < 0 || in.a >= static_cast<int>(kSignalBits)) {
    return read ? 1.0 : 0.0;
  }
  const auto sense = static_cast<std::size_t>(in.a);
  if (in.op == build::Op::Bit) {
    return senseCloseness(body, *cell, sense);
  }
  const NeuralAxon* axon = rxPlanAxon(body, cursor, pointer);
  const SkeletonNode* sender = axon != nullptr ? body.findNode(axon->srcNodeId) : nullptr;
  if (sender == nullptr) {
    return 0.0;
  }
  return axonGrownFraction(*axon) * senseCloseness(body, *sender, sense);
}

PlanCellKey planCellKey(const Genome& genome, int cellRecipe, std::uint32_t parentLocus) {
  PlanCellKey key;
  if (cellRecipe < 0 ||
      static_cast<std::size_t>(cellRecipe) >= genome.morphology.loci.size()) {
    return key;  // the placenta's recipe (never grown) or none
  }
  key.locus = genome.morphology.loci[static_cast<std::size_t>(cellRecipe)].nodeId;
  key.parentLocus = parentLocus;
  key.valid = true;
  return key;
}

PlanAxonKey planAxonKey(const Genome& genome, int axonRecipe) {
  PlanAxonKey key;
  if (axonRecipe < 0) {
    return key;
  }
  const auto r = static_cast<std::size_t>(axonRecipe);
  if (r < genome.axons.size()) {
    key.src = genome.axons[r].srcLocusId;
    key.dst = genome.axons[r].dstLocusId;
    key.valid = true;
  } else if (r == genome.axons.size()) {
    key.feed = true;  // the placenta's feed gene (the library's last axon recipe)
    key.valid = true;
  }
  return key;
}

bool sameCell(const PlanCellKey& item, const PlanCellKey& built) {
  return item.valid && built.valid && item.locus == built.locus &&
         (item.anyParent || item.parentLocus == built.parentLocus);
}

bool sameAxon(const PlanAxonKey& item, const PlanAxonKey& built) {
  return item.valid && built.valid && item.feed == built.feed &&
         (item.feed || (item.src == built.src && item.dst == built.dst));
}

PlanItems planItems(const Genome& genome) {
  PlanItems items;
  items.plan = birthPlan(genome.program);
  const std::vector<ProgramGrowth> tree = programGrowths(genome);
  for (const int g : items.plan.grows) {
    const build::Instruction& in = genome.program[static_cast<std::size_t>(g)];
    PlanCellKey key = planCellKey(genome, in.a, 0);
    key.anyParent = true;
    for (const ProgramGrowth& growth : tree) {
      if (key.valid && growth.locusId == key.locus) {
        key.parentLocus = growth.parentId;
        key.anyParent = false;
      }
    }
    items.cells.push_back(key);
    items.axons.push_back(planAxonKey(genome, in.b));  // its joining axon
  }
  for (const int w : items.plan.wires) {
    items.axons.push_back(planAxonKey(genome, genome.program[static_cast<std::size_t>(w)].a));
  }
  return items;
}

BirthPlanTracker::BirthPlanTracker(const Genome& parent, const Genome& bud)
    : parent_(planItems(parent)), bud_(birthPlan(bud.program)) {
  for (const int g : bud_.grows) {
    const build::Instruction& in = bud.program[static_cast<std::size_t>(g)];
    budGrowKey_.push_back(planCellKey(bud, in.a, 0));
    budGrowAxon_.push_back(planAxonKey(bud, in.b));
  }
  for (const int w : bud_.wires) {
    budWireAxon_.push_back(planAxonKey(bud, bud.program[static_cast<std::size_t>(w)].a));
  }
  structure_.cellsPlanned = static_cast<int>(parent_.plan.grows.size());
  structure_.axonsPlanned = parent_.plan.axons();
}

void BirthPlanTracker::executed(int pc, bool testRead, std::uint32_t builtCell,
                                std::uint32_t builtAxon, double closeness,
                                std::uint32_t cursorLocus) {
  (void)testRead;  // the closeness is the check's score (D211 rev); the reading is for reports
  const auto indexOf = [](const std::vector<int>& v, int x) {
    const auto it = std::find(v.begin(), v.end(), x);
    return it == v.end() ? -1 : static_cast<int>(it - v.begin());
  };
  const auto inLoop = [&](int i) {
    return bud_.loopFirst >= 0 && i >= bud_.loopFirst && i <= bud_.loopLast;
  };
  // What a GROW or a WIRE of the bud's copy built, with what it is (the first time it built
  // anything; a fizzle builds nothing). A GROW's cell hangs off the cell the head stands on (a
  // GROW does not move the head).
  if (indexOf(built_, pc) < 0) {
    if (const int g = indexOf(bud_.grows, pc); g >= 0 && builtCell != 0) {
      PlanCellKey key = budGrowKey_[static_cast<std::size_t>(g)];
      key.parentLocus = cursorLocus;
      key.valid = key.valid && cursorLocus != kNoLocus;
      cells_.push_back({builtCell, key});
      axons_.push_back({builtAxon, budGrowAxon_[static_cast<std::size_t>(g)]});
      built_.push_back(pc);
    } else if (const int w = indexOf(bud_.wires, pc); w >= 0 && builtAxon != 0) {
      axons_.push_back({builtAxon, budWireAxon_[static_cast<std::size_t>(w)]});
      built_.push_back(pc);
    }
  }
  if (inLoop(pc)) {
    if (!inLoop(previous_) || pc <= previous_) {
      pass_.clear();  // a new pass: the loop entered, or the head moved backward in it
    }
    if (indexOf(bud_.checks, pc) >= 0) {
      pass_.emplace_back(pc, closeness);
      double sum = 0.0;
      for (const auto& [check, c] : pass_) {
        sum += c;
      }
      bestPass_ = std::max(bestPass_, sum);
    }
  } else {
    if (inLoop(previous_) && pc > bud_.loopLast) {
      loopLeft_ = true;  // left forward
    }
    pass_.clear();
  }
  if (indexOf(bud_.setters, pc) >= 0 && indexOf(setters_, pc) < 0) {
    setters_.push_back(pc);
  }
  previous_ = pc;
}

double BirthPlanTracker::readiness() const {
  // D211 amended: leaving the loop counts every check only with a viable child released; the
  // parent's checks are the ceiling (2026-12-08).
  const auto checks = static_cast<double>(parent_.plan.checks.size());
  return viable_ && loopLeft_ ? checks : std::min(bestPass_, checks);
}

double BirthPlanTracker::achieved() const {
  const int setters =
      std::min(settersExecuted(), static_cast<int>(parent_.plan.setters.size()));
  return 1.0 + structure_.cells + structure_.axonGrowth + readiness() +
         (viable_ ? setters + 1 : 0);
}

PlanStructure planStructure(const BirthPlanTracker& tracker, const Organism& body) {
  PlanStructure s;
  const PlanItems& items = tracker.items();
  s.cellsPlanned = static_cast<int>(items.cells.size());
  s.axonsPlanned = static_cast<int>(items.axons.size());
  // Each parent item takes the first bud cell (axon) not yet taken that is the same thing and
  // stands (alive; present), in plan order.
  std::vector<bool> cellTaken(tracker.builtCells().size(), false);
  for (const PlanCellKey& item : items.cells) {
    for (std::size_t k = 0; k < tracker.builtCells().size(); ++k) {
      const BirthPlanTracker::BuiltCell& built = tracker.builtCells()[k];
      const SkeletonNode* cell = body.findNode(built.id);
      if (cellTaken[k] || cell == nullptr || !cell->alive || !sameCell(item, built.key)) {
        continue;
      }
      cellTaken[k] = true;
      ++s.cells;
      break;
    }
  }
  std::vector<bool> axonTaken(tracker.builtAxons().size(), false);
  for (const PlanAxonKey& item : items.axons) {
    for (std::size_t k = 0; k < tracker.builtAxons().size(); ++k) {
      const BirthPlanTracker::BuiltAxon& built = tracker.builtAxons()[k];
      if (axonTaken[k] || built.id == 0 || !sameAxon(item, built.key)) {
        continue;
      }
      const NeuralAxon* present = nullptr;
      for (const NeuralAxon& axon : body.neuralAxons) {
        if (axon.id == built.id) {
          present = &axon;
          break;
        }
      }
      if (present == nullptr) {
        continue;  // pruned or broken
      }
      axonTaken[k] = true;
      s.axonGrowth += axonGrownFraction(*present);
      break;
    }
  }
  return s;
}

namespace {
void fillPlanRow(ReproTick& row, const BirthPlanTracker& plan) {
  row.planAchieved = plan.achieved();
  row.planSteps = plan.steps();
  row.planCells = plan.structure().cells;
  row.planCellsPlanned = plan.structure().cellsPlanned;
  row.planAxonGrowth = plan.structure().axonGrowth;
  row.planAxons = plan.structure().axonsPlanned;
  row.readiness = plan.readiness();
  row.launchChecks = static_cast<int>(plan.plan().checks.size());
}
}  // namespace

void ReproRecorder::sample(const CellPopulation& population, std::uint64_t tick,
                           float entropyRate) {
  ReproTick row = running_;
  row.tick = tick;
  const ReproductionPassReport& report = population.lastReproductionReport();
  row.budsStarted += report.budsStarted;
  row.buildSteps += report.buildSteps;
  row.stepsBlocked += report.buildStepsBlocked;
  row.instructions += report.instructions;
  row.instructionWaits += report.instructionWaits;
  row.instructionRoomWaits += report.instructionRoomWaits;
  row.instructionGrowthWaits += report.instructionGrowthWaits;
  row.births += report.births;
  row.colonies += report.colonies;
  row.budsReleased += report.budsReleased;
  row.sacBytes = row.sacNeed = row.placentaStore = row.nextNeed = 0;
  row.cellsPlanned = row.cellsBuilt = 0;
  row.placenta = false;
  row.atLaunch = false;
  row.executed = 0;
  row.planAchieved = row.planAxonGrowth = row.readiness = 0.0;
  row.planSteps = row.planCells = row.planCellsPlanned = row.planAxons = row.launchChecks = 0;

  std::uint32_t placentaNow = 0;
  bool atBirthNow = false;
  bool nextIsGrow = false;
  const Organism* parent = population.findByLineage(parentId_);
  row.parentAlive = parent != nullptr && parent->alive;
  if (row.parentAlive) {
    row.sacNeed = placentaBuildBytes(parent->fruiting, entropyRate);
    const BudSac* fullest = nullptr;
    for (const BudSac& sac : parent->sacs) {
      const auto bytes = static_cast<std::uint32_t>(sac.store.size() + sac.built);  // D146
      if (fullest == nullptr || bytes > row.sacBytes) {
        fullest = &sac;
      }
      row.sacBytes = std::max(row.sacBytes, bytes);
    }
    if (parent->buds.empty() && fullest != nullptr) {
      // D211: before the placenta forms, the plan is the one the bud will copy (its budding
      // cell's, D123); the sac's fill is the slope of its first step.
      const SkeletonNode* cell = parent->findNode(fullest->cellId);
      const BirthPlan plan = birthPlan(cell != nullptr && cell->plan != nullptr
                                           ? cell->plan->program
                                           : build::Program{});
      row.planSteps = plan.steps();
      row.planCellsPlanned = static_cast<int>(plan.grows.size());
      row.planAxons = plan.axons();
      row.launchChecks = static_cast<int>(plan.checks.size());
      row.planAchieved = row.sacNeed > 0 ? std::min(1.0, static_cast<double>(row.sacBytes) /
                                                             static_cast<double>(row.sacNeed))
                                         : 0.0;
    }
    if (!parent->buds.empty()) {
      // One bud at a time (the parent's bud site); its placenta pays its head (D173).
      const BudState& bud = parent->buds.front();
      row.placenta = true;
      placentaNow = bud.placentaNodeId;
      if (const SkeletonNode* placenta = parent->findNode(bud.placentaNodeId)) {
        row.placentaStore = static_cast<std::uint32_t>(placenta->store.size());
      }
      row.nextNeed = static_cast<std::uint32_t>(build::budNextNeed(*parent, 0, entropyRate));
      row.atLaunch = build::budAtLaunch(*parent, 0);
      row.executed = bud.builder.executed;
      // One GROW per locus (the machine's one-cell-per-locus rule on a bud): the plan's cells.
      row.cellsPlanned = static_cast<std::uint32_t>(bud.builtNodeIds.size());
      for (const std::uint32_t id : bud.builtNodeIds) {
        const SkeletonNode* cell = id != 0 ? parent->findNode(id) : nullptr;
        row.cellsBuilt += cell != nullptr && cell->alive ? 1 : 0;
      }
      const build::Program& program = bud.genome.program;
      const int pc = bud.builder.head.pc;
      const bool live = !bud.builder.halted && pc >= 0 &&
                        static_cast<std::size_t>(pc) < program.size();
      atBirthNow = bud.builder.started && live &&
                   program[static_cast<std::size_t>(pc)].op == build::Op::Birth;
      // The next instruction a GROW (before the first tick the head stands on the program's
      // first instruction).
      nextIsGrow = live && program[static_cast<std::size_t>(pc)].op == build::Op::Grow;
      // A GROW that will fizzle (no room, a held socket, a locus already grown) is priced at the
      // instruction price alone (BuildMachine::nextCeiling): it builds nothing, so it provisions
      // nothing either.
      const auto fizzlePrice = static_cast<std::uint32_t>(
          std::ceil(build::BuildMachine::instructionPrice(entropyRate)));
      nextIsGrow = nextIsGrow && row.nextNeed > fizzlePrice;
      // D211: the head's way through its plan, one executed instruction at a time.
      if (bud.placentaNodeId != lastPlacenta_) {
        // D211 amended (2026-12-08): measured against the parent's plan, the one its budding cell
        // carries (D123; the bud's genome is its copy); the bud's own copy only as a last resort.
        const SkeletonNode* hub = parent->findNode(bud.hubNodeId);
        const Genome& intended = hub != nullptr && hub->plan != nullptr ? *hub->plan : bud.genome;
        plan_ = BirthPlanTracker(intended, bud.genome);
        lastExecuted_ = 0;
      }
      if (bud.builder.started && bud.builder.executed > lastExecuted_ && bud.builder.lastPc >= 0 &&
          static_cast<std::size_t>(bud.builder.lastPc) < program.size()) {
        // A test reads with the head where it stands (a test moves neither cursor nor pointer).
        // D211 amended: a check read with the cursor off the bud's own cells (D212) counts 0.
        const int at = bud.builder.lastPc;
        const double closeness =
            build::opIsTest(program[static_cast<std::size_t>(at)].op) &&
                    build::budOwnsCell(bud, bud.builder.head.cursor)
                ? checkCloseness(*parent, program[static_cast<std::size_t>(at)],
                                 bud.builder.head.cursor, bud.builder.head.pointer,
                                 bud.builder.lastTestRead)
                : 0.0;
        // The locus of the cell the head stands on: 0 the placenta, a built cell's locus.
        std::uint32_t cursorLocus = kNoLocus;
        if (bud.builder.head.cursor == bud.placentaNodeId) {
          cursorLocus = 0;
        } else {
          for (std::size_t i = 0; i < bud.builtNodeIds.size(); ++i) {
            if (bud.builtNodeIds[i] != 0 && bud.builtNodeIds[i] == bud.builder.head.cursor &&
                i < bud.genome.morphology.loci.size()) {
              cursorLocus = bud.genome.morphology.loci[i].nodeId;
            }
          }
        }
        plan_.executed(at, bud.builder.lastTestRead, bud.builder.lastCell, bud.builder.lastAxon,
                       closeness, cursorLocus);
      }
      lastExecuted_ = bud.builder.executed;
      plan_.setStructure(planStructure(plan_, *parent));
      fillPlanRow(row, plan_);
    }
    // The first child: a new organism born this tick (not the parent).
    if (childId_ == 0 && report.births > 0) {
      for (const Organism& o : population.organisms()) {
        if (o.id != parentId_ && o.createdAtTick == tick) {
          childId_ = o.id;
          childBornTick_ = tick;
          break;
        }
      }
    }
  }
  // D211: the last bud is gone this tick by its BIRTH (a birth or a colony, or a release while its
  // head stood on BIRTH, as below): the plan's last step was executed.
  if (lastPlacenta_ != 0 && placentaNow != lastPlacenta_ &&
      (report.births > 0 || report.colonies > 0 ||
       (lastAtBirth_ && report.budsReleased > 0))) {
    // The structure as last seen (the cells have left with the child). D211 amended: past the
    // build counts only if a viable child was released (D151).
    plan_.birthExecuted(report.births > 0);
    fillPlanRow(row, plan_);
  }
  // How the last bud ended: by BIRTH (a birth, a colony, or BIRTH on an unviable bud: the head
  // stood on BIRTH when last seen) or before it (released unborn: its placenta ran dry, D146).
  if (report.births > 0 || report.colonies > 0) {
    birthReached_ = true;
  } else if (lastPlacenta_ != 0 && placentaNow != lastPlacenta_ && report.budsReleased > 0) {
    if (lastAtBirth_) {
      ++row.birthsUnviable;
      birthReached_ = true;
    } else {
      ++row.resorbed;
    }
  }
  lastPlacenta_ = placentaNow;
  lastAtBirth_ = atBirthNow;

  row.childId = childId_;
  row.birthTick = childBornTick_;
  if (childId_ != 0) {
    const Organism* child = population.findByLineage(childId_);
    row.childAlive = child != nullptr && child->alive;
    // A dead child keeps the age it reached.
    row.childAge = row.childAlive ? tick - childBornTick_ : running_.childAge;
    // D198 (Paul 2026-12-06): is the child healthy? For this first generation, healthy = all four
    // cell types persisting (alive); debt is not counted. Counted over its life, within the horizon.
    // The child's own cells only (D229, 2026-12-09): a bud it carries (its placenta and cells,
    // nodeInBud) is its own child's, not its own, so a child that lost its mouth but carries a
    // bud with one is not healthy.
    bool healthy = false;
    if (row.childAlive) {
      bool kind[4] = {false, false, false, false};
      for (const SkeletonNode& n : child->nodes) {
        if (!n.alive || nodeInBud(*child, n.id)) continue;
        switch (n.neuron) {
          case NeuronType::Mouth: kind[0] = true; break;
          case NeuronType::Actuator: kind[1] = true; break;
          case NeuronType::Perceptor: kind[2] = true; break;
          case NeuronType::Computer: kind[3] = true; break;
          default: break;
        }
      }
      healthy = kind[0] && kind[1] && kind[2] && kind[3];
    }
    if (healthy && (childHorizon_ == 0 || row.childAge <= childHorizon_)) {
      ++childHealthyTicks_;
    }
    row.childHealthy = healthy;
    row.childHealthyTicks = childHealthyTicks_;
  }
  row.fraction = 0.0;
  if (childId_ != 0) {
    row.stage = row.childHealthy && childHorizon_ > 0 && row.childAge >= childHorizon_
                    ? ReproStage::ChildSurvived
                    : ReproStage::Born;
    // D198 (Paul 2026-12-06; replaces D197's age): within Born the fraction is the share of the
    // horizon the child has been HEALTHY (all four cell types alive), so a lone surviving cell
    // does not score.
    if (row.stage == ReproStage::Born && childHorizon_ > 0) {
      row.fraction = std::min(1.0, static_cast<double>(childHealthyTicks_) /
                                       static_cast<double>(childHorizon_));
    }
  } else if (row.placenta && row.atLaunch && row.cellsPlanned > 0 &&
             row.cellsBuilt == row.cellsPlanned) {
    row.stage = ReproStage::Launch;
  } else if (row.placenta) {
    row.stage = ReproStage::Placenta;
    // The placenta's provision of the next GROW while the head stands on it (only a GROW builds a
    // cell: the instruction price of a PTR or a TO is no progress; at the launch it grows no
    // more: a cell lost or never grown is lost progress).
    const double provision =
        !nextIsGrow || row.atLaunch || row.cellsBuilt >= row.cellsPlanned || row.nextNeed == 0
            ? 0.0
            : std::min(1.0, static_cast<double>(row.placentaStore) /
                                static_cast<double>(row.nextNeed));
    // Reaching the launch with every cell is the plan's last step (the Launch stage), so the
    // cells alone fill cellsPlanned / (cellsPlanned + 1) of the stage: every cell grown before
    // the head reaches its launch scores below the launch.
    row.fraction = row.cellsPlanned > 0
                       ? std::min(1.0, (static_cast<double>(row.cellsBuilt) + provision) /
                                           static_cast<double>(row.cellsPlanned + 1))
                       : 0.0;
  } else if (birthReached_) {
    row.stage = ReproStage::BirthReached;
  } else if (row.sacBytes > 0) {
    row.stage = ReproStage::Sac;
    row.fraction = row.sacNeed > 0 ? std::min(1.0, static_cast<double>(row.sacBytes) /
                                                       static_cast<double>(row.sacNeed))
                                   : 0.0;
  } else {
    row.stage = ReproStage::None;
  }
  // D211: the birth score's two parts.
  row.planProgress = std::max(
      running_.planProgress,
      row.planSteps > 0 ? std::min(1.0, row.planAchieved / static_cast<double>(row.planSteps))
                        : 0.0);
  row.childHealth = 0.0;
  if (childId_ != 0) {
    row.childHealth = childHorizon_ > 0
                          ? std::min(1.0, static_cast<double>(childHealthyTicks_) /
                                              static_cast<double>(childHorizon_))
                          : (row.childHealthy ? 1.0 : 0.0);
  }
  running_ = row;
  ticks_.push_back(row);
}

bool ReproRecorder::writeCsv(const std::string& path) const {
  std::ofstream out(path, std::ios::trunc);
  out << "tick,parent_alive,sac_bytes,sac_need,placenta,placenta_store,next_need,cells_planned,"
         "cells_built,at_launch,head_executed,buds_started,grows,grows_fizzled,instructions,"
         "instruction_waits,births,colonies,buds_released,births_unviable,resorbed,child,"
         "birth_tick,child_alive,child_age,stage,stage_name,fraction,value,plan_achieved,"
         "plan_steps,plan_cells,plan_cells_planned,plan_axon_growth,plan_axons,readiness,"
         "launch_checks,plan_progress,child_healthy_ticks,child_health,score\n";
  char buf[192];
  for (const ReproTick& r : ticks_) {
    out << r.tick << ',' << (r.parentAlive ? 1 : 0) << ',' << r.sacBytes << ',' << r.sacNeed
        << ',' << (r.placenta ? 1 : 0) << ',' << r.placentaStore << ',' << r.nextNeed << ','
        << r.cellsPlanned << ',' << r.cellsBuilt << ',' << (r.atLaunch ? 1 : 0) << ','
        << r.executed << ',' << r.budsStarted << ',' << r.buildSteps << ',' << r.stepsBlocked
        << ',' << r.instructions << ',' << r.instructionWaits << ',' << r.births << ','
        << r.colonies << ',' << r.budsReleased << ',' << r.birthsUnviable << ',' << r.resorbed
        << ',' << r.childId << ',' << r.birthTick << ',' << (r.childAlive ? 1 : 0) << ','
        << r.childAge << ',' << static_cast<int>(r.stage) << ',' << reproStageName(r.stage)
        << ',';
    std::snprintf(buf, sizeof buf, "%.6f,%.6f,%.4f,%d,%d,%d,%.4f,%d,%.4f,%d,%.6f,%llu,%.6f,%.6f",
                  r.fraction, r.value(), r.planAchieved, r.planSteps, r.planCells,
                  r.planCellsPlanned, r.planAxonGrowth, r.planAxons, r.readiness, r.launchChecks,
                  r.planProgress, static_cast<unsigned long long>(r.childHealthyTicks),
                  r.childHealth, r.score());
    out << buf << '\n';
  }
  return static_cast<bool>(out);
}

ReproductiveProgress rung4Progress(const std::vector<ReproTick>& ticks) {
  ReproductiveProgress best;
  bool any = false;
  double bestShare = -1.0;
  for (const ReproTick& r : ticks) {
    if (!any || r.value() > best.value) {
      best.stage = r.stage;
      best.fraction = r.fraction;
      best.value = r.value();
      best.tick = r.tick;
    }
    // D211: the birth score.
    if (!any || r.score() > best.score) {
      best.score = r.score();
      best.scoreTick = r.tick;
    }
    best.planProgress = std::max(best.planProgress, r.planProgress);
    best.childHealth = std::max(best.childHealth, r.childHealth);
    const double share =
        r.planSteps > 0 ? std::min(1.0, r.planAchieved / static_cast<double>(r.planSteps)) : 0.0;
    if (share > bestShare) {
      bestShare = share;
      best.planAchieved = r.planAchieved;
      best.planSteps = r.planSteps;
      best.planCells = r.planCells;
      best.planCellsPlanned = r.planCellsPlanned;
      best.planAxonGrowth = r.planAxonGrowth;
      best.planAxons = r.planAxons;
      best.readiness = r.readiness;
      best.launchChecks = r.launchChecks;
    }
    any = true;
  }
  return best;
}

ReproOutcome reproOutcome(const std::vector<ReproTick>& ticks) {
  ReproOutcome out;
  out.progress = rung4Progress(ticks);
  if (ticks.empty()) {
    return out;
  }
  out.end = ticks.back();
  for (const ReproTick& r : ticks) {
    if (out.firstSacTick == 0 && r.sacBytes > 0) {
      out.firstSacTick = r.tick;
    }
    if (out.firstPlacentaTick == 0 && r.placenta) {
      out.firstPlacentaTick = r.tick;
    }
    if (out.firstLaunchTick == 0 && r.stage == ReproStage::Launch) {
      out.firstLaunchTick = r.tick;
    }
    out.maxCellsBuilt = std::max(out.maxCellsBuilt, r.cellsBuilt);
    if (r.cellsPlanned > 0) {
      out.cellsPlanned = r.cellsPlanned;
    }
    out.childSurvived = out.childSurvived || r.stage == ReproStage::ChildSurvived;
  }
  out.birthTick = out.end.childId != 0 ? out.end.birthTick : 0;
  out.childAge = out.end.childAge;
  out.childAliveAtEnd = out.end.childId != 0 && out.end.childAlive;
  out.parentAliveAtEnd = out.end.parentAlive;
  return out;
}

std::string formatReproOutcome(const ReproOutcome& o) {
  char buf[1536];
  const ReproTick& e = o.end;
  std::snprintf(
      buf, sizeof buf,
      "birth score %.4f (first at tick %llu): plan progress %.2f of %d steps (%.4f; cells %d of "
      "%d, axon growth %.2f of %d, readiness %.2f of %d); child health %.4f | furthest stage %d "
      "(%s), fraction %.4f, value "
      "%.4f (old stage score %.4f), first at tick %llu | sac "
      "from tick %llu, placenta from %llu, launch %llu | buds %d, GROWs %d (fizzled %d), "
      "instructions %d (waits %d, room waits %d, growth waits %d), most child cells standing %u of %u | BIRTH: "
      "born %d, "
      "colonies %d, unviable %d; released before BIRTH (resorbed) %d | child: %s | parent alive at "
      "the end %s\n",
      o.progress.score, static_cast<unsigned long long>(o.progress.scoreTick),
      o.progress.planAchieved, o.progress.planSteps, o.progress.planProgress,
      o.progress.planCells, o.progress.planCellsPlanned, o.progress.planAxonGrowth,
      o.progress.planAxons, o.progress.readiness, o.progress.launchChecks, o.progress.childHealth,
      static_cast<int>(o.progress.stage), reproStageName(o.progress.stage), o.progress.fraction,
      o.progress.value, o.progress.value / kReproStageMax,
      static_cast<unsigned long long>(o.progress.tick),
      static_cast<unsigned long long>(o.firstSacTick),
      static_cast<unsigned long long>(o.firstPlacentaTick),
      static_cast<unsigned long long>(o.firstLaunchTick), e.budsStarted, e.buildSteps,
      e.stepsBlocked, e.instructions, e.instructionWaits, e.instructionRoomWaits,
      e.instructionGrowthWaits,
      o.maxCellsBuilt, o.cellsPlanned,
      e.births, e.colonies, e.birthsUnviable, e.resorbed,
      o.birthTick == 0
          ? "none"
          : (std::string("born at tick ") + std::to_string(o.birthTick) + ", age reached " +
             std::to_string(o.childAge) + ", healthy " + std::to_string(e.childHealthyTicks) + " ticks" + (o.childSurvived ? ", SURVIVED the horizon" : ", died before the horizon") +
             (o.childAliveAtEnd ? ", alive at the end" : ", dead at the end"))
              .c_str(),
      o.parentAliveAtEnd ? "yes" : "no");
  return buf;
}

}  // namespace evolab::harness
