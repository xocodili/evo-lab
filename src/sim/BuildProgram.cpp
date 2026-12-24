#include "sim/BuildProgram.hpp"

#include "sim/AxonBones.hpp"
#include "sim/AxonGrowth.hpp"
#include "sim/Capacities.hpp"
#include "sim/CellConstants.hpp"
#include "sim/CollisionRules.hpp"
#include "sim/EnergonInformation.hpp"
#include "sim/GrowthPlacement.hpp"
#include "sim/LocalFrames.hpp"
#include "sim/NeuralAxon.hpp"
#include "sim/NeuronSignal.hpp"
#include "sim/Organism.hpp"
#include "sim/StemPhysics.hpp"

#include "engine/core/kinematics/Math.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdlib>
#include <limits>
#include <string>
#include <unordered_set>

namespace evolab::build {

namespace {

using engine::core::kinematics::kPi;
using engine::core::kinematics::normalizeAngle;

std::uint8_t wrapSocket(int socket, std::size_t count) {
  const int n = static_cast<int>(std::max<std::size_t>(1, count));
  return static_cast<std::uint8_t>(((socket % n) + n) % n);
}

Instruction make(Op op, int a = 0) {
  Instruction in;
  in.op = op;
  in.a = a;
  return in;
}

Instruction makeTest(Op op, TestMode mode, int a, bool invert) {
  Instruction in = make(op, a);
  in.mode = mode;
  in.invert = invert;
  return in;
}

// Move `units` bytes from the payer's store into a new cell's store as today's birth transfer
// moves a starting store (birthTransfer, OrganismParthenogenesis.cpp, file-local there; the same
// rule): one hop along a wire of `length`, its hop loss (D86) entropy on the way. Booked: the
// payer's ledgerBirthOut, the body's ledgerEntropy; the caller books what arrived (the cell's
// ledgerBirthIn). Returns the units delivered.
std::uint32_t moveStartingStore(Organism& body, SkeletonNode& from, std::vector<std::uint8_t>& to,
                                std::uint32_t units, float length, float entropyRate, Rng& rng) {
  const float eta = 1.0f - stem::hopLossRate(length, entropyRate);
  units = std::min<std::uint32_t>(units, static_cast<std::uint32_t>(from.store.size()));
  std::vector<std::uint8_t> payload;
  payload.reserve(units);
  for (std::uint32_t i = 0; i < units; ++i) {
    payload.push_back(from.store.back());
    from.store.pop_back();
  }
  from.ledgerBirthOut += units;
  const std::uint32_t delivered =
      std::min<std::uint32_t>(units, rng.roundStochastic(static_cast<float>(units) * eta));
  body.ledgerEntropy += units - delivered;
  for (std::uint32_t i = 0; i < delivered; ++i) {
    to.push_back(energonHopCoolByte(payload[i], eta));
  }
  return delivered;
}

// A cell's starting store (D33): its locus's gene in whole bytes, as planNextStep reads it.
std::uint32_t startingShare(const Genome& genome, std::uint32_t locusId) {
  const LocusGenes* genes = genomeLocusGenes(genome, locusId);
  return genes != nullptr
             ? static_cast<std::uint32_t>(std::lround(std::max(0.0f, genes->startingStore)))
             : 0u;
}

// A cell's build price as a placenta prices it (tryBuildStep, endowGen0Structure): the flat step
// cost is booked whole; its specialties (D125, D126, D128) on the register its plan wires.
float specialtyPrice(const Genome& genome, std::uint32_t locusId, const SkeletonNode& cell,
                     float entropyRate) {
  return capacity::specialtyBuildCost(cell, capacity::plannedRegisterSlots(genome, locusId, cell),
                                      entropyRate);
}

std::uint64_t ceilUnits(double price) {
  return price > 0.0 ? static_cast<std::uint64_t>(std::ceil(price)) : 0u;
}

}  // namespace

// --- Recipes --------------------------------------------------------------------------------

int PartsLibrary::cellRecipe(const std::string& name) const {
  for (std::size_t i = 0; i < cells.size(); ++i) {
    if (cells[i].name == name) {
      return static_cast<int>(i);
    }
  }
  return -1;
}

int PartsLibrary::axonRecipe(const std::string& name) const {
  for (std::size_t i = 0; i < axons.size(); ++i) {
    if (axons[i].name == name) {
      return static_cast<int>(i);
    }
  }
  return -1;
}

PartsLibrary partsLibraryFromGenome(const Genome& genome) {
  // The Genome's own recipes (Genome.hpp: cellRecipeName, recipePlannedLengths, axonRecipeGenes;
  // since 2026-12-04, agent "geno").
  PartsLibrary library;
  library.genome = std::make_shared<const Genome>(genome);
  const Genome& g = *library.genome;
  for (std::size_t i = 0; i < cellRecipeCount(g); ++i) {
    CellRecipe recipe;
    recipe.name = cellRecipeName(g, i);
    if (i < g.morphology.loci.size()) {
      recipe.locusId = g.morphology.loci[i].nodeId;
      recipe.kind = g.morphology.loci[i].type;
    } else {
      recipe.kind = NeuronType::Placenta;
    }
    recipe.plannedLengths = recipePlannedLengths(g, i);
    library.cells.push_back(std::move(recipe));
  }
  for (std::size_t j = 0; j < axonRecipeCount(g); ++j) {
    AxonRecipe recipe;
    recipe.name = axonRecipeName(g, j);
    recipe.genes = axonRecipeGenes(g, j);
    library.axons.push_back(std::move(recipe));
  }
  return library;
}

// --- Instructions ---------------------------------------------------------------------------

Instruction ptr(int k) { return make(Op::Ptr, k); }
Instruction to() { return make(Op::To); }
Instruction back() { return make(Op::Back); }
Instruction grow(int cellRecipe, int axonRecipe) {
  Instruction in = make(Op::Grow, cellRecipe);
  in.b = axonRecipe;
  return in;
}
Instruction wire(int axonRecipe) { return make(Op::Wire, axonRecipe); }
Instruction bit(TestMode mode, SenseBit b, bool invert) {
  return makeTest(Op::Bit, mode, static_cast<int>(b), invert);
}
Instruction is(TestMode mode, SocketType t, bool invert) {
  return makeTest(Op::Is, mode, static_cast<int>(t), invert);
}
Instruction has(TestMode mode, int axonRecipe, bool invert) {
  return makeTest(Op::Has, mode, axonRecipe, invert);
}
Instruction kind(TestMode mode, NeuronType k, bool invert) {
  return makeTest(Op::Kind, mode, static_cast<int>(k), invert);
}
Instruction ge(TestMode mode, GenePath g, float v, bool invert) {
  Instruction in = makeTest(Op::Ge, mode, 0, invert);
  in.gene = g;
  in.value = v;
  return in;
}
Instruction doNext() { return make(Op::Do); }
Instruction jmp(int templ) { return make(Op::Jmp, templ & kLabelTemplateMask); }
Instruction jmpIf(int templ) { return make(Op::JmpIf, templ & kLabelTemplateMask); }
Instruction set(GenePath g, float v) {
  Instruction in = make(Op::Set);
  in.gene = g;
  in.value = v;
  return in;
}
Instruction add(GenePath g, float d) {
  Instruction in = make(Op::Add);
  in.gene = g;
  in.value = d;
  return in;
}
Instruction loop(int n) { return make(Op::Loop, n); }
Instruction loopEnd() { return make(Op::LoopEnd); }
Instruction birth() { return make(Op::Birth); }
Instruction label(int templ) { return make(Op::Label, templ & kLabelTemplateMask); }
Instruction sep() { return make(Op::Sep); }
Instruction rx(TestMode mode, SenseBit b, bool invert) {
  return makeTest(Op::Rx, mode, static_cast<int>(b), invert);
}

// --- Genes ----------------------------------------------------------------------------------

const std::vector<GeneSpec>& settableGenes() {
  static const std::vector<GeneSpec> genes = {
      {GeneKind::Type, "type[@]", 0.0f, static_cast<float>(kSocketTypeCount - 1), true},
      {GeneKind::Length, "length[@]", 0.0f, -1.0f, false},
      {GeneKind::Drive, "drive[t,@]", 0.0f, static_cast<float>(kSignalLevelMax), true},
      {GeneKind::Threshold, "threshold[sense]", 0.0f, static_cast<float>(kSignalLevelMax), true},
      // D194: the store ceiling in bytes: at least 1, no top (reflected at 1 only).
      {GeneKind::Ceiling, "ceiling", 1.0f, -1.0f, true},
  };
  return genes;
}

const GeneSpec* geneSpec(GeneKind kind) {
  for (const GeneSpec& spec : settableGenes()) {
    if (spec.kind == kind) {
      return &spec;
    }
  }
  return nullptr;
}

float reflectGene(const GeneSpec& spec, float value) {
  float x = value;
  if (spec.hi < spec.lo) {
    x = x < spec.lo ? 2.0f * spec.lo - x : x;  // one bound: reflect at it
  } else {
    const float span = spec.hi - spec.lo;
    if (span <= 0.0f) {
      x = spec.lo;
    } else {
      float t = std::fmod(x - spec.lo, 2.0f * span);
      if (t < 0.0f) {
        t += 2.0f * span;
      }
      x = spec.lo + (t <= span ? t : 2.0f * span - t);
    }
  }
  return spec.integer ? std::round(x) : x;
}

// --- The machine ----------------------------------------------------------------------------

float BuildMachine::instructionPrice(float entropyRate) {
  return entropyRate * static_cast<float>(kStemCellBasalCostPerTick);
}

float BuildMachine::birthValvePrice(const Organism& /*body*/,
                                    const std::vector<std::uint32_t>& /*cells*/,
                                    float /*entropyRate*/) {
  // D155 not built: no cell switches stacks, no valve bit flips. When it is built: the entropy
  // rate x the valve bits flipped (stem::valveBitsFlipped from each cell's gestation winner to its
  // adult winner), summed over `cells`.
  return 0.0f;
}

// What a GROW will build, priced (prepareGrow), then built and booked (commitGrow).
struct BuildMachine::GrowPlan {
  SkeletonNode cell;
  NeuralAxon axon;
  float length = 0.0f;  // the planned length it is placed at
  std::uint32_t locusId = 0;
  std::size_t locusSlot = 0;
  bool bud = false;
  std::vector<float> lengths;  // the new cell's planned lengths (its recipe's)
  float specialties = 0.0f;    // its capacities' price (D125, D126, D128)
  float axonPrice = 0.0f;      // the joining axon and its bone (D143); 0 while it grows (D206)
  std::uint32_t share = 0;     // its starting store (D33)
  bool noRoom = false;         // no room for its cell (newCellClear): waits (D208)
};

struct BuildMachine::WirePlan {
  NeuralAxon axon;
  bool bonded = false;
  float price = 0.0f;  // the axon (its bone) by the length it is placed with (D143)
};

struct BuildMachine::GeneChange {
  float value = 0.0f;  // the new value (reflected, D64)
  int bits = 0;        // bits flipped (integer genes; 0 for length)
};

BuildMachine::BuildMachine(Organism& body, const PartsLibrary& library, Program program,
                           std::uint32_t startCell, int startRecipe, std::uint8_t startPointer,
                           float cellSize)
    : body_(body), library_(library), program_(std::move(program)), cellSize_(cellSize) {
  const int n = static_cast<int>(program_.size());
  loopEndOf_.assign(n, -1);
  loopStartOf_.assign(n, -1);
  std::vector<int> open;
  for (int i = 0; i < n; ++i) {
    if (program_[i].op == Op::Loop) {
      open.push_back(i);
    } else if (program_[i].op == Op::LoopEnd && !open.empty()) {
      loopEndOf_[open.back()] = i;
      loopStartOf_[i] = open.back();
      open.pop_back();
    }
  }
  loopHead_.assign(n, false);
  for (int i = 0; i < n; ++i) {
    if (program_[i].op == Op::Jmp || program_[i].op == Op::JmpIf) {
      const int target = findLabel(program_, i, program_[i].a);
      if (target >= 0 && target < i) {
        loopHead_[target] = true;
      }
    }
  }
  head_.cursor = startCell;
  head_.pointer = startPointer;
  startCell_ = startCell;
  startRecipe_ = startRecipe;
  if (startRecipe >= 0 && startRecipe < static_cast<int>(library_.cells.size())) {
    lengths_[startCell] = library_.cells[startRecipe].plannedLengths;
  }
  if (const SkeletonNode* cell = body_.findNode(startCell)) {
    head_.pointer = wrapSocket(startPointer, socketCount(*cell));
  }
}

void switchToAdultStacksAtBirth(Organism& /*body*/,
                                const std::vector<std::uint32_t>& /*childCells*/) {
  // D155 (every child cell switches to its adult stack at birth): not built yet. A named hook.
}

void BuildMachine::bindGestation(const Gestation& gestation) {
  gestation_ = gestation;
  gestating_ = true;
}

// BIRTH: record it and stop the head. Building a bud (Gestation), first the D155 hook on the
// bud's cells, then the release path a completed bud takes today (releaseBud): the child lets go
// of the cord at its mouth and leaves as its own organism; the placenta dies like any cell (Paul
// 2026-12-24).
void BuildMachine::execBirth() {
  birth_ = true;
  halted_ = true;
  if (!gestating_ || gestation_.budIndex >= body_.buds.size() || gestation_.newborns == nullptr ||
      gestation_.field == nullptr || gestation_.world == nullptr ||
      gestation_.nextOrganismId == nullptr || gestation_.rng == nullptr) {
    return;
  }
  std::vector<std::uint32_t> cells;
  for (std::uint32_t id : body_.buds[gestation_.budIndex].builtNodeIds) {
    if (id != 0) {
      cells.push_back(id);
    }
  }
  switchToAdultStacksAtBirth(body_, cells);
  release_ = releaseBud(body_, gestation_.budIndex, *gestation_.newborns, *gestation_.field,
                        *gestation_.world, cellSize_, gestation_.heightScale, gestation_.simTick,
                        *gestation_.nextOrganismId, *gestation_.rng, gestation_.tissueRng);
}

void BuildMachine::payFrom(std::uint32_t payerCell, float entropyRate, const Rng& costRng) {
  mode_ = CostMode::Pay;
  payer_ = payerCell;
  costRng_ = costRng;
  rate_ = entropyRate;
  price_ = instructionPrice(entropyRate);
}

std::uint32_t BuildMachine::endowUnits(double price) {
  if (price <= 0.0) {
    return 0;
  }
  endowExact_ += price;
  const auto total = static_cast<std::uint64_t>(std::llround(endowExact_));
  const std::uint64_t units = total - endowBooked_;
  endowBooked_ = total;
  body_.ledgerEndowment += units;
  return static_cast<std::uint32_t>(units);
}

void BuildMachine::endowAsIfBorn(float entropyRate) {
  mode_ = CostMode::Endow;
  payer_ = 0;
  rate_ = entropyRate;
  price_ = 0.0f;
  // The start cell, as if a placenta had built it: its step cost and its specialties.
  SkeletonNode* cell = body_.findNode(startCell_);
  if (cell == nullptr || startRecipe_ < 0 ||
      startRecipe_ >= static_cast<int>(library_.cells.size()) || library_.genome == nullptr) {
    return;
  }
  const std::uint32_t locusId = library_.cells[static_cast<std::size_t>(startRecipe_)].locusId;
  if (locusId == 0 || genomeLocus(*library_.genome, locusId) == nullptr) {
    return;  // the placenta is built by its parent (D146), never endowed here
  }
  const double price = static_cast<double>(kParthenogenesisStepBasalCost) +
                       static_cast<double>(specialtyPrice(*library_.genome, locusId, *cell, rate_));
  const std::uint32_t units = endowUnits(price);
  stem::bookCellStructure(*cell, units);
  bill_ = InstructionBill{};
  bill_.endowed = units;
  totals_.endowed += units;
}

int BuildMachine::nextLine() const {
  return head_.pc >= 0 && head_.pc < static_cast<int>(program_.size()) ? program_[head_.pc].line
                                                                       : 0;
}

const std::vector<float>* BuildMachine::plannedLengths(std::uint32_t cellId) const {
  const auto it = lengths_.find(cellId);
  return it != lengths_.end() ? &it->second : nullptr;
}

int BuildMachine::run(int maxSteps) {
  int steps = 0;
  while (steps < maxSteps && step() != StepOutcome::Halted) {
    ++steps;
  }
  return steps;
}

bool BuildMachine::wireAxonComplete(std::uint32_t axonId) const {
  for (const NeuralAxon& a : body_.neuralAxons) {
    if (a.id != axonId) {
      continue;
    }
    const SkeletonNode* src = body_.findNode(a.srcNodeId);
    const SkeletonNode* dst = a.uncappedNodeId == 0 ? body_.findNode(a.dstNodeId) : nullptr;
    return src != nullptr && src->alive && dst != nullptr && dst->alive && !a.growing &&
           a.boneRestLength >= axonReach(a);
  }
  return false;  // pruned or broken: it can never complete
}

// Waiting costs (Paul 2026-12-24): a step on which the head waits (an axon still growing, D213;
// no room, D208; an instruction its payer cannot afford) pays the instruction price as an executed
// instruction does: from the payer's store, whole units by stochastic rounding, entropy
// (stem::spendFromCell). The machine's one rule for a cost not in the payer's store holds here
// too: nothing is taken and nothing is owed, the head waits on. Its draw is its own: an executed
// instruction's stream is forked by the executed serial, which does not move while the head
// waits, so a wait's is forked once more by the count of waits before it. No executed
// instruction's draw moves.
void BuildMachine::payWait() {
  if (mode_ != CostMode::Pay) {
    return;
  }
  SkeletonNode* payer = body_.findNode(payer_);
  if (payer == nullptr || !payer->alive || payer->store.size() < ceilUnits(price_)) {
    return;
  }
  const auto waited = static_cast<std::uint64_t>(totals_.waits) +
                      static_cast<std::uint64_t>(totals_.roomWaits) +
                      static_cast<std::uint64_t>(totals_.growthWaits);
  Rng draw = costRng_.fork(static_cast<std::uint64_t>(executed_)).fork(waited);
  const std::uint32_t units = stem::spendFromCell(body_, *payer, draw.roundStochastic(price_));
  bill_.entropy += units;
  bill_.paid += units;
  totals_.entropy += units;
  totals_.paid += units;
}

StepOutcome BuildMachine::step() {
  lastGrowthWait_ = false;
  if (halted_) {
    return StepOutcome::Halted;
  }
  if (wireHold_ != 0) {
    // D213 (Paul 2026-12-08): the head stays on the WIRE until the axon it started is fully grown.
    // Re-checked each step; a waiting step pays the instruction price (payWait, Paul 2026-12-24;
    // the axon grows meanwhile in the push, D206, D207). An axon that can never complete keeps it waiting: entropy halts it (D173).
    if (!wireAxonComplete(wireHold_)) {
      bill_ = InstructionBill{};
      bill_.op = Op::Wire;
      bill_.waited = true;
      lastGrowNoRoom_ = false;
      lastGrowthWait_ = true;
      payWait();
      ++totals_.growthWaits;
      return StepOutcome::Waited;
    }
    wireHold_ = 0;
    ++head_.pc;  // the WIRE is done: on to the next instruction, this step
  }
  if (head_.pc < 0 || head_.pc >= static_cast<int>(program_.size())) {
    halted_ = true;  // ran off the end: the head stops (no birth)
    return StepOutcome::Halted;
  }
  const int pc = head_.pc;
  const Instruction& in = program_[pc];
  bill_ = InstructionBill{};
  bill_.op = in.op;

  // What the action will do, priced before anything changes (a fizzle costs nothing beyond the
  // instruction price).
  GrowPlan grow;
  WirePlan wire;
  GeneChange change;
  bool acts = true;  // false: the action fizzles
  switch (in.op) {
    case Op::Grow:
      acts = prepareGrow(in, grow);
      break;
    case Op::Wire:
      acts = prepareWire(in, wire);
      break;
    case Op::Set:
    case Op::Add:
      acts = prepareGeneChange(in, change);
      break;
    default:
      break;
  }
  lastGrowNoRoom_ = in.op == Op::Grow && grow.noRoom;
  if (lastGrowNoRoom_ && !growthComplete()) {
    // D208 (Paul 2026-12-07, replaces D186's no-room fizzle): a GROW whose cell has no room waits
    // until it fits, exactly as an instruction its payer cannot afford: the instruction price
    // paid (payWait, Paul 2026-12-24), the head stays, retried next tick; entropy is the halting condition (D173). Counted apart from the
    // payment waits. A build with growth complete (as if born) has no ticks in which room could
    // open (its cells sit at their planned lengths): there a GROW with no room still fizzles.
    bill_.waited = true;
    payWait();
    ++totals_.roomWaits;
    return StepOutcome::Waited;
  }

  // Pay: the ceiling must be in the payer's store, or the instruction waits (only the wait's own
  // price is paid, payWait, Paul 2026-12-24).
  Rng draw = costRng_.fork(static_cast<std::uint64_t>(executed_));
  if (mode_ == CostMode::Pay) {
    double entropyPrice = 0.0;
    const std::uint64_t ceiling = ceilingOf(in, acts, grow, wire, change, entropyPrice);
    bill_.ceiling = ceiling;
    SkeletonNode* payer = body_.findNode(payer_);
    if (payer == nullptr || !payer->alive || payer->store.size() < ceiling) {
      bill_.waited = true;
      payWait();
      ++totals_.waits;
      return StepOutcome::Waited;
    }
    // The instruction price and the price of change: entropy, paid first (BIRTH releases the
    // placenta).
    const auto entropy = std::min<std::uint64_t>(
        ceilUnits(entropyPrice), draw.roundStochastic(static_cast<float>(entropyPrice)));
    stem::spendFromCell(body_, *payer, static_cast<std::uint32_t>(entropy));
    bill_.entropy += entropy;
    bill_.paid += entropy;
  }

  ++executed_;
  lastPc_ = pc;
  lastTestRead_ = false;
  lastCell_ = 0;
  lastAxon_ = 0;
  int next = pc + 1;
  bool done = true;
  switch (in.op) {
    case Op::Bit:
    case Op::Is:
    case Op::Has:
    case Op::Kind:
    case Op::Ge:
    case Op::Rx: {
      const bool t = test(in) != in.invert;
      lastTestRead_ = t;
      head_.flag = in.mode == TestMode::If    ? t
                   : in.mode == TestMode::And ? (head_.flag && t)
                                              : (head_.flag || t);
      break;
    }
    case Op::Do:
      if (!head_.flag) {
        next = pc + 2;  // skip exactly the next instruction
      }
      break;
    case Op::Jmp:
    case Op::JmpIf:
      if (in.op == Op::Jmp || head_.flag) {
        const int target = findLabel(program_, pc, in.a);
        if (target >= 0) {
          next = target + 1;  // on after the template
        } else {
          done = false;  // no matching label: fizzles
        }
      }
      break;
    case Op::Loop: {
      const int end = loopEndOf_[pc];
      if (in.a <= 0) {
        head_.loopMarks.erase(pc);
        next = end >= 0 ? end + 1 : static_cast<int>(program_.size());
      } else {
        head_.loopMarks[pc] = in.a;
      }
      break;
    }
    case Op::LoopEnd: {
      const int start = loopStartOf_[pc];
      const auto mark = start >= 0 ? head_.loopMarks.find(start) : head_.loopMarks.end();
      if (mark != head_.loopMarks.end()) {
        if (--mark->second > 0) {
          next = start + 1;
        } else {
          head_.loopMarks.erase(mark);
        }
      }
      break;
    }
    case Op::Label:
    case Op::Sep:  // D238: the instruction price only (paid above); the head moves on
      break;
    case Op::Birth:
      execBirth();
      break;
    case Op::Grow:
      if (acts) {
        commitGrow(grow, mode_ == CostMode::Pay ? &draw : nullptr, bill_);
      }
      done = acts;
      break;
    case Op::Wire:
      if (acts) {
        commitWire(wire, mode_ == CostMode::Pay ? &draw : nullptr, bill_);
        if (!growthComplete()) {
          // D213: its cone holds the head on this WIRE until it is fully grown.
          wireHold_ = lastAxon_;
          next = pc;
        }
      }
      done = acts;
      break;
    case Op::Set:
    case Op::Add:
      done = acts && writeGene(in.gene, change.value);
      bill_.bitsChanged = done ? change.bits : 0;
      break;
    default:
      done = exec(in);
      break;
  }
  if (!done) {
    ++fizzled_;
  }
  head_.pc = next;
  totals_.paid += bill_.paid;
  totals_.entropy += bill_.entropy;
  totals_.hopLoss += bill_.hopLoss;
  totals_.structure += bill_.structure;
  totals_.moved += bill_.moved;
  totals_.endowed += bill_.endowed;
  return StepOutcome::Executed;
}

std::uint64_t BuildMachine::ceilingOf(const Instruction& in, bool acts, const GrowPlan& grow,
                                      const WirePlan& wire, const GeneChange& change,
                                      double& entropyPrice) const {
  entropyPrice = static_cast<double>(price_);
  std::uint64_t ceiling = 0;
  if (acts) {
    switch (in.op) {
      case Op::Grow:
        ceiling += kParthenogenesisStepBasalCost + ceilUnits(grow.axonPrice) +
                   ceilUnits(grow.specialties) + stem::tankStructure(grow.share) + grow.share;
        break;
      case Op::Wire:
        ceiling += ceilUnits(wire.price);
        break;
      case Op::Set:
      case Op::Add:
        entropyPrice += static_cast<double>(change.bits) * static_cast<double>(rate_);
        break;
      case Op::Birth: {
        std::vector<std::uint32_t> cells;
        if (gestating_ && gestation_.budIndex < body_.buds.size()) {
          for (std::uint32_t id : body_.buds[gestation_.budIndex].builtNodeIds) {
            if (id != 0) {
              cells.push_back(id);
            }
          }
        }
        entropyPrice += static_cast<double>(birthValvePrice(body_, cells, rate_));
        break;
      }
      default:
        break;
    }
  }
  return ceiling + ceilUnits(entropyPrice);
}

std::uint64_t BuildMachine::nextCeiling() const {
  if (halted_ || mode_ != CostMode::Pay || wireHold_ != 0 || head_.pc < 0 ||
      head_.pc >= static_cast<int>(program_.size())) {
    return 0;
  }
  const Instruction& in = program_[head_.pc];
  GrowPlan grow;
  WirePlan wire;
  GeneChange change;
  bool acts = true;
  switch (in.op) {
    case Op::Grow:
      acts = prepareGrow(in, grow);
      break;
    case Op::Wire:
      acts = prepareWire(in, wire);
      break;
    case Op::Set:
    case Op::Add:
      acts = prepareGeneChange(in, change);
      break;
    default:
      break;
  }
  double entropyPrice = 0.0;
  return ceilingOf(in, acts, grow, wire, change, entropyPrice);
}

void BuildMachine::resume(const MachineState& state) {
  if (!state.started) {
    return;
  }
  head_ = state.head;
  for (const auto& [cell, lengths] : state.lengths) {
    lengths_[cell] = lengths;
  }
  executed_ = state.executed;
  fizzled_ = state.fizzled;
  totals_.waits = state.waits;
  totals_.roomWaits = state.roomWaits;
  totals_.growthWaits = state.growthWaits;
  wireHold_ = state.wireHoldAxon;
  halted_ = state.halted;
  birth_ = state.birth;
  lastPc_ = state.lastPc;
  lastTestRead_ = state.lastTestRead;
  lastCell_ = state.lastCell;
  lastAxon_ = state.lastAxon;
}

MachineState BuildMachine::state() const {
  MachineState s;
  s.started = true;
  s.head = head_;
  s.lengths.insert(lengths_.begin(), lengths_.end());
  s.executed = executed_;
  s.fizzled = fizzled_;
  s.waits = totals_.waits;
  s.roomWaits = totals_.roomWaits;
  s.growthWaits = totals_.growthWaits;
  s.wireHoldAxon = wireHold_;
  s.halted = halted_;
  s.birth = birth_;
  s.lastPc = lastPc_;
  s.lastTestRead = lastTestRead_;
  s.lastCell = lastCell_;
  s.lastAxon = lastAxon_;
  return s;
}

bool BuildMachine::atLaunch() const {
  if (halted_ || head_.pc < 0 || head_.pc >= static_cast<int>(program_.size())) {
    return true;
  }
  const int pc = head_.pc;
  const Instruction& in = program_[pc];
  switch (in.op) {
    case Op::Birth:
      return true;
    case Op::Label:
      return loopHead_[pc];
    case Op::Jmp:
    case Op::JmpIf: {
      if (in.op == Op::JmpIf && !head_.flag) {
        return false;  // not taken
      }
      const int target = findLabel(program_, pc, in.a);
      return target >= 0 && target <= pc;
    }
    default:
      return false;
  }
}

int BuildMachine::runAsIfBorn(std::uint64_t maxSteps) {
  // The machine's discrete state (what decides the next steps but for the planned lengths, which
  // the program's dry run, programGrowths, also leaves out: a loop that only lengthens bones is a
  // loop): the head, the cells built, the distinct axon ends, every cell's settable integer genes.
  // Hashed (64-bit FNV-1a over its bytes).
  const auto stateHash = [&]() {
    std::uint64_t h = 1469598103934665603ull;
    const auto put = [&](const void* p, std::size_t n) {
      const auto* b = static_cast<const unsigned char*>(p);
      for (std::size_t i = 0; i < n; ++i) {
        h = (h ^ b[i]) * 1099511628211ull;
      }
    };
    put(&head_.pc, sizeof head_.pc);
    put(&head_.cursor, sizeof head_.cursor);
    put(&head_.pointer, sizeof head_.pointer);
    put(&head_.flag, sizeof head_.flag);
    for (const auto& [loop, left] : head_.loopMarks) {
      put(&loop, sizeof loop);
      put(&left, sizeof left);
    }
    const std::size_t cells = body_.nodes.size();
    put(&cells, sizeof cells);
    // The axons as the program can read them (TO, BACK, GROW's free socket, HAS, RX): which ends
    // sit in which sockets, a loose end as none. A repeat of an axon already there (a twin, or
    // another loose one from the same socket) changes nothing the program reads.
    std::vector<std::array<std::uint32_t, 4>> ends;
    ends.reserve(body_.neuralAxons.size());
    for (const NeuralAxon& a : body_.neuralAxons) {
      const bool loose = a.uncappedNodeId != 0;
      ends.push_back({a.srcNodeId, loose ? 0u : a.dstNodeId, a.srcSocket,
                      loose ? static_cast<std::uint32_t>(kNoSocket) : a.dstSocket});
    }
    std::sort(ends.begin(), ends.end());
    ends.erase(std::unique(ends.begin(), ends.end()), ends.end());
    put(ends.data(), ends.size() * sizeof(ends[0]));
    for (const SkeletonNode& node : body_.nodes) {
      put(&node.id, sizeof node.id);
      put(node.socketTypes.data(), node.socketTypes.size() * sizeof(SocketType));
      for (const RegisterTemplate& t : node.energyRegister.templates) {
        put(t.drive.data(), t.drive.size() * sizeof(t.drive[0]));
      }
      put(node.senseThresholds.data(), node.senseThresholds.size());
      put(&node.storeCeiling, sizeof node.storeCeiling);  // D194
    }
    return h;
  };
  std::unordered_set<std::uint64_t> seen;
  std::uint64_t steps = 0;
  while (!halted_) {
    const int pc = head_.pc;
    if (step() == StepOutcome::Halted) {
      break;
    }
    ++steps;
    if (head_.pc <= pc && !seen.insert(stateHash()).second) {
      halted_ = true;  // the same state again at a backward move: it would loop forever
      break;
    }
    if (steps >= maxSteps) {
      halted_ = true;  // more than the stand-in placenta's store could pay for: its bud starves
      break;
    }
  }
  return static_cast<int>(steps);
}

bool BuildMachine::test(const Instruction& in) const {
  const SkeletonNode* cell = body_.findNode(head_.cursor);
  if (cell == nullptr) {
    return false;
  }
  switch (in.op) {
    case Op::Bit:
      if (asIfBorn_ && in.a == static_cast<int>(SenseBit::Fill)) {
        return true;  // D187: as if born, every cell full
      }
      return in.a >= 0 && in.a < static_cast<int>(kSignalBits) &&
             (cell->lastEmitted.onBits() >> in.a & 1u) != 0u;  // D202: the sense is on
    case Op::Is:
      return head_.pointer < cell->socketTypes.size() &&
             static_cast<int>(cell->socketTypes[head_.pointer]) == in.a;
    case Op::Kind:
      // The placenta reads as a placenta (Paul 2026-12-24; as "none" until then).
      return static_cast<int>(cell->neuron) == in.a;
    case Op::Rx: {
      if (in.a < 0 || in.a >= static_cast<int>(kSignalBits)) {
        return false;
      }
      if (asIfBorn_ && in.a == static_cast<int>(SenseBit::Fill)) {
        return true;  // D187: as if born, every cell it hears full
      }
      for (const NeuralAxon& axon : body_.neuralAxons) {
        if (axon.dstNodeId != cell->id || axon.dstSocket != head_.pointer ||
            axon.uncappedNodeId != 0 || axon.srcNodeId == cell->id ||
            body_.findNode(axon.srcNodeId) == nullptr) {
          continue;
        }
        return axon.lastReceived.valid &&  // D202: the sense is on (level > 0) on the axon
               fieldLevel(axon.lastReceived.word, axon.layout, static_cast<std::size_t>(in.a)) > 0;
      }
      return false;  // no inbound axon bonded at the pointer socket
    }
    case Op::Has: {
      if (in.a < 0 || in.a >= static_cast<int>(library_.axons.size())) {
        return false;
      }
      const float reach = library_.axons[in.a].genes.boneRestLength;
      const float turn = socketLinkTurn(cellSocketFrame(*cell), head_.pointer);
      return castAxonRay(body_, cell->id, turn, reach, 0u, cellSize_).outcome !=
             AxonGrowthOutcome::Nothing;
    }
    case Op::Ge: {
      float v = 0.0f;
      return readGene(in.gene, v) && v >= in.value;
    }
    default:
      return false;
  }
}

bool BuildMachine::exec(const Instruction& in) {
  SkeletonNode* cell = body_.findNode(head_.cursor);
  if (cell == nullptr) {
    return false;
  }
  switch (in.op) {
    case Op::Ptr:
      head_.pointer = wrapSocket(static_cast<int>(head_.pointer) + in.a, socketCount(*cell));
      return true;
    case Op::To:
      return execMove(head_.pointer);
    case Op::Back:
      return execMove(0);
    default:
      return false;
  }
}

// SET g, v / ADD g, d: the new value, reflected into the gene's bounds (D64), and the bits it
// flips (the price of change, D69/D116: popcount(old XOR new), plain binary, on the integer
// genes; length is real: no bits). Fizzles where the gene cannot be read (nothing there).
bool BuildMachine::prepareGeneChange(const Instruction& in, GeneChange& change) const {
  const GeneSpec* spec = geneSpec(in.gene.kind);
  float v = 0.0f;
  if (spec == nullptr || !readGene(in.gene, v)) {
    return false;
  }
  change.value = reflectGene(*spec, in.op == Op::Set ? in.value : v + in.value);
  change.bits = 0;
  if (spec->integer) {
    const auto before = static_cast<unsigned>(std::lround(v));
    const auto after = static_cast<unsigned>(std::lround(change.value));
    change.bits = std::popcount(before ^ after);
  }
  return true;
}

// Step the cursor across one of its sockets to the cell bonded there: the first axon (body order)
// with an end in that socket whose other end is a live cell of the body. The pointer arrives on
// the socket that axon's end holds at the new cell (the socket the head came in through).
bool BuildMachine::execMove(std::uint8_t socket) {
  const std::uint32_t from = head_.cursor;
  for (const NeuralAxon& axon : body_.neuralAxons) {
    if (axon.uncappedNodeId != 0 || axon.srcNodeId == axon.dstNodeId) {
      continue;
    }
    std::uint32_t other = 0;
    std::uint8_t arrive = kNoSocket;
    if (axon.srcNodeId == from && axon.srcSocket == socket) {
      other = axon.dstNodeId;
      arrive = axon.dstSocket;
    } else if (axon.dstNodeId == from && axon.dstSocket == socket) {
      other = axon.srcNodeId;
      arrive = axon.srcSocket;
    } else {
      continue;
    }
    const SkeletonNode* to = body_.findNode(other);
    if (to == nullptr || !to->alive || arrive >= socketCount(*to)) {
      continue;
    }
    // D212 (Paul 2026-12-07): a head building a bud stays on its own bud. The cell this move
    // would land on (as before: the first live cell across the socket) is not the bud's: the move
    // fizzles and the cursor stays.
    if (gestating_ && gestation_.budIndex < body_.buds.size() &&
        !budOwnsCell(body_.buds[gestation_.budIndex], other)) {
      return false;
    }
    head_.cursor = other;
    head_.pointer = arrive;
    return true;
  }
  return false;
}

bool budOwnsCell(const BudState& bud, std::uint32_t cellId) {
  if (cellId == 0) {
    return false;
  }
  if (cellId == bud.placentaNodeId) {
    return true;
  }
  return std::find(bud.builtNodeIds.begin(), bud.builtNodeIds.end(), cellId) !=
         bud.builtNodeIds.end();
}

bool BuildMachine::growthComplete() const {
  return asIfBorn_ || mode_ == CostMode::Endow || growthCompleteForced_;
}

// GROW r, a (Appendix A): a cell from recipe r at the pointer socket, one planned length out
// (the cursor cell's length[@]), joined by one axon of recipe a from the cursor cell to it; the
// new cell's socket 0 faces the cursor cell. The placement and room rule are the placenta's
// build step's (tryBuildStep, OrganismParthenogenesis.cpp; D59, D63): the spot measured at the
// cursor cell as it lies (frameTurnToWorldDirection), the cell and its seat bone tested for room
// (newCellClear) on a trial body. Fizzles (nothing changes) on: no such recipe, a recipe that
// is not a locus (the placenta), a pointer socket already holding an axon end, or no length
// planned there. No room: plan.noRoom (the step waits, D208; with growth complete it fizzles).
// Prices it (the cost rules at the top of BuildProgram.hpp).
bool BuildMachine::prepareGrow(const Instruction& in, GrowPlan& plan) const {
  const SkeletonNode* cursor = body_.findNode(head_.cursor);
  if (cursor == nullptr || in.a < 0 || in.a >= static_cast<int>(library_.cells.size()) ||
      in.b < 0 || in.b >= static_cast<int>(library_.axons.size()) || library_.genome == nullptr) {
    return false;
  }
  const CellRecipe& recipe = library_.cells[in.a];
  const Genome& genome = *library_.genome;
  const StemLocusSpec* locus = genomeLocus(genome, recipe.locusId);
  if (recipe.locusId == 0 || locus == nullptr) {
    return false;
  }
  const std::uint8_t at = head_.pointer;
  const std::size_t count = socketCount(*cursor);
  if (at >= count || !socketEmpty(body_, cursor->id, at)) {
    return false;
  }
  const std::vector<float>* lengths = plannedLengths(cursor->id);
  if (lengths == nullptr || at >= lengths->size() || (*lengths)[at] < 0.0f) {
    return false;
  }
  const float length = (*lengths)[at];
  // D206 (axons grow over ticks): the new cell is placed touching the cursor cell (centre distance
  // two cell collider radii), its joining bone that short, growing to the planned length (its
  // reach). Built as if born (D187, D117): growth complete, the cell at the planned length.
  const bool complete = growthComplete();
  const float placed = complete ? length : 2.0f * cellColliderRadius(cellSize_);
  const float turn = socketLinkTurn(cellSocketFrame(*cursor), at);
  const float direction = frameTurnToWorldDirection(body_, cursor->id, turn);
  // Cells taking their locus ids (setCellIdsFromLoci): one cell per locus.
  if (idsFromLoci_ && body_.findNode(recipe.locusId) != nullptr) {
    return false;
  }
  const std::uint32_t cellId = idsFromLoci_ ? recipe.locusId : body_.freshNodeId();

  SkeletonNode cell = buildCell(genome, *locus, cellId);
  setCellSocketFrame(cell, SocketFrame{normalizeAngle(turn + kPi), genome.organism.handedness,
                                       socketCount(cell)});
  cell.worldX = cursor->worldX + std::sin(direction) * placed;
  cell.worldZ = cursor->worldZ + std::cos(direction) * placed;
  cell.worldY = cursor->worldY;
  cell.plan = library_.genome;
  // Building a bud: the cell is the bud's (its plan, its locus's slot), as tryBuildStep records it.
  plan.bud = false;
  plan.locusSlot = 0;
  if (gestating_ && gestation_.budIndex < body_.buds.size()) {
    const BudState& bud = body_.buds[gestation_.budIndex];
    const auto& loci = bud.genome.morphology.loci;
    std::size_t slot = loci.size();
    for (std::size_t i = 0; i < loci.size(); ++i) {
      if (loci[i].nodeId == recipe.locusId) {
        slot = i;
      }
    }
    if (slot >= bud.builtNodeIds.size()) {
      return false;  // not a locus of the bud's plan: the library is not the bud's
    }
    if (bud.builtNodeIds[slot] != 0) {
      return false;  // one cell per locus (as programGrowths reads the program): already grown
    }
    if (bud.plan != nullptr) {
      cell.plan = bud.plan;
    }
    plan.bud = true;
    plan.locusSlot = slot;
  }

  const AxonRecipe& axonRecipe = library_.axons[in.b];
  NeuralAxon axon = buildAxon(axonRecipe.genes, cursor->id, cellId);
  axon.srcSocket = at;
  axon.dstSocket = 0;  // the new cell's socket 0 faces the cell it grew from (D98)
  axon.boneRestLength = placed;
  if (!complete) {
    // D206: its gene; it grows there over ticks, paid by its sender's growth share (D207), and it
    // owes the bone it is born with first.
    axon.boneReach = length;
    axon.growing = true;
  }
  // Normalised, as every bone turn is held (2026-12-04: socket 5 of 8 was laid at 5/8 of a turn,
  // read back off the body as such, where a gene holds -3/8).
  axon.boneAngle = radialBoneTurn(at, count);  // D185: radially out of its socket
  axon.boneMuscle = axonRecipe.genes.boneMuscle;

  Organism trial = body_;
  trial.nodes.push_back(cell);
  trial.addNeuralAxon(axon);
  trial.kinematicsSkeletonScratchValid_ = false;
  if (!newCellClear(trial, cellId, cellSize_)) {
    plan.noRoom = true;
    return false;
  }
  plan.length = placed;
  plan.locusId = recipe.locusId;
  plan.lengths = recipe.plannedLengths;
  // Its price, as tryBuildStep prices the cell it places (D143, D125, D126, D33, D157): the
  // joining axon on the length it is placed with, and its bone (the step's bone carrier) on the
  // planned length.
  plan.specialties = specialtyPrice(genome, recipe.locusId, cell, rate_);
  // D206, D207: the joining axon's structure is not paid up front: its sender's growth share pays
  // it as it grows (stem::push), the bone it is born with first.
  plan.axonPrice = complete ? stem::axonBuildCost(axon, stem::axonBoneLength(axon)) +
                                  stem::lengthBuildCost(length)
                            : 0.0f;
  plan.share = startingShare(genome, recipe.locusId);
  plan.cell = std::move(cell);
  plan.axon = std::move(axon);
  return true;
}

void BuildMachine::commitGrow(GrowPlan& plan, Rng* draw, InstructionBill& bill) {
  SkeletonNode& cell = plan.cell;
  NeuralAxon& axon = plan.axon;
  if (mode_ == CostMode::Pay && draw != nullptr) {
    SkeletonNode* payer = body_.findNode(payer_);  // step() checked it is there with the ceiling
    // Whole units by stochastic rounding (exact mean), the axon first, then the capacities, as
    // tryBuildStep draws them.
    const std::uint32_t axonMass = draw->roundStochastic(plan.axonPrice);
    const std::uint32_t capacityMass =
        plan.specialties > 0.0f ? draw->roundStochastic(plan.specialties) : 0u;
    const std::uint32_t cost = kParthenogenesisStepBasalCost + axonMass + capacityMass;
    stem::tryBuildFromCell(body_, *payer, cost);
    stem::bookCellStructure(cell, kParthenogenesisStepBasalCost + capacityMass);
    axon.structuralMass += axonMass;
    // The starting store (D33, D176): one hop along the joining wire when the payer is the cell
    // it grows from (the placenta growing the first cell along its cord), else along the nominal
    // bone (tryBuildStep's feedLength).
    const float hop = payer_ == head_.cursor ? stem::axonBoneLength(axon)
                                             : nominalBoneLength(kWorldCellSize);
    const std::uint32_t delivered =
        moveStartingStore(body_, *payer, cell.store, plan.share, hop, rate_, *draw);
    cell.ledgerBirthIn += delivered;
    // Its tank (D157): what holds the store as it arrived, structure of the cell, paid by the payer.
    const std::uint32_t tank = stem::growTankTo(cell, cell.store.size());
    stem::tryBuildFromCell(body_, *payer, tank);
    cell.storeBytesPriorTick = cell.store.size();
    bill.structure += cost + tank;
    bill.moved += delivered;
    bill.hopLoss += plan.share - delivered;
    bill.entropy += plan.share - delivered;
    bill.paid += cost + tank + plan.share;
  } else if (mode_ == CostMode::Endow) {
    // As endowGen0Structure books a spawned body: the cell (step cost and specialties) and the
    // joining axon with its bone, as endowment and structure. No store, no tank.
    const std::uint32_t cellUnits = endowUnits(static_cast<double>(kParthenogenesisStepBasalCost) +
                                               static_cast<double>(plan.specialties));
    stem::bookCellStructure(cell, cellUnits);
    const std::uint32_t axonUnits = endowUnits(static_cast<double>(plan.axonPrice));
    axon.structuralMass += axonUnits;
    bill.endowed += cellUnits + axonUnits;
  }
  const std::uint32_t cellId = cell.id;
  lengths_[cellId] = plan.lengths;
  BudState* cordBud = nullptr;
  if (plan.bud && gestation_.budIndex < body_.buds.size()) {
    BudState& bud = body_.buds[gestation_.budIndex];
    ++bud.nextStep;  // prepareGrow refused a locus already grown
    bud.builtNodeIds[plan.locusSlot] = cellId;
    // The cord (Paul 2026-12-19): the joining axon of the first cell grown off the placenta (the
    // child's first cell, its mouth on the kite) is the bud's one feed line, paid by the placenta.
    if (bud.cordAxonId == 0 && head_.cursor == bud.placentaNodeId) {
      cordBud = &bud;
    }
  }
  body_.nodes.push_back(std::move(cell));
  lastCell_ = cellId;
  lastAxon_ = body_.addNeuralAxon(std::move(axon)).id;
  if (cordBud != nullptr) {
    cordBud->cordAxonId = lastAxon_;
  }
  body_.kinematicsSkeletonScratchValid_ = false;
}

// WIRE a (D206, axons grow over ticks): a growth cone of recipe a at the pointer socket, a loose
// axon of length 0, its reach the recipe's rest length; it grows in the push, paid by this cell,
// and connects where its tip touches a cell whose junction allows a bond (AxonGrowth.hpp). The
// instruction pays its price only. Built with growth complete (as if born): grown at once from the
// pointer socket by the D99 ray cast (growAxon), its reach the recipe's rest length; a bond at its
// full reach keeps the recipe's muscle gene; under WireRoom::SharePair a facing junction held only
// by axons between the same two cells counts as having room (D174); priced on the length it is
// placed with (D143). Fizzles on a pointer socket that is not on the cell or no such recipe; a
// loose axon is not a fizzle (it is built).
bool BuildMachine::prepareWire(const Instruction& in, WirePlan& plan) const {
  const SkeletonNode* cursor = body_.findNode(head_.cursor);
  if (cursor == nullptr || in.a < 0 || in.a >= static_cast<int>(library_.axons.size())) {
    return false;
  }
  const std::uint8_t at = head_.pointer;
  const std::size_t count = socketCount(*cursor);
  if (at >= count) {
    return false;
  }
  const AxonRecipe& recipe = library_.axons[in.a];
  NeuralAxon axon = buildAxon(recipe.genes, cursor->id, 0u);
  axon.srcSocket = at;
  axon.dstSocket = kNoSocket;
  axon.boneAngle = radialBoneTurn(at, count);  // D185: radially out of its socket, as GROW's
  axon.boneRestLength = recipe.genes.boneRestLength;

  if (!growthComplete()) {
    // D206 (axons grow over ticks): a growth cone, a loose axon of length 0 at its socket, its
    // reach its gene and its recipe's muscle gene kept for the bond it may make. It grows in the
    // push, paid by this cell (AxonGrowth.hpp). Nothing is paid here. The head stays on this WIRE
    // until the cone is fully grown (D213, step()).
    const std::uint32_t openId = body_.freshNodeId();
    axon.dstNodeId = openId;
    axon.uncappedNodeId = openId;
    axon.uncappedNeuronTypeRaw = 0;
    axon.boneReach = recipe.genes.boneRestLength;
    axon.boneRestLength = 0.0f;
    axon.growing = true;  // D207: it owes its start (length 0: its end caps), then grows
    axon.boneMuscle = recipe.genes.boneMuscle;
    axon.uncappedWorldX = cursor->worldX;
    axon.uncappedWorldZ = cursor->worldZ;
    plan.bonded = false;
    plan.price = 0.0f;
    plan.axon = std::move(axon);
    return true;
  }

  bool bonded = false;
  if (wireRoom_ == WireRoom::SharePair) {
    const float turn = socketLinkTurn(cellSocketFrame(*cursor), at);
    const AxonGrowthResult ray =
        castAxonRay(body_, cursor->id, turn, axon.boneRestLength, 0u, cellSize_);
    const SkeletonNode* hit = body_.findNode(ray.hitNodeId);
    if (ray.outcome == AxonGrowthOutcome::Surface && hit != nullptr) {
      // The facing socket, as castAxonRay finds it.
      const float direction = frameTurnToWorldDirection(body_, cursor->id, turn);
      const float incoming =
          worldDirectionToFrameTurn(body_, hit->id, normalizeAngle(direction + kPi));
      const std::uint8_t socket = nearestFreeSocket(
          linkToLocalTurn(cellSocketFrame(*hit), incoming), socketCount(*hit), nullptr);
      bool pairOnly = socket < hit->socketTypes.size() &&
                      hit->socketTypes[socket] == SocketType::Junction;
      for (const NeuralAxon& a : body_.neuralAxons) {
        const bool inSocket = (a.srcNodeId == hit->id && a.srcSocket == socket) ||
                              (a.dstNodeId == hit->id && a.dstSocket == socket);
        const bool samePair = (a.srcNodeId == hit->id && a.dstNodeId == cursor->id) ||
                              (a.dstNodeId == hit->id && a.srcNodeId == cursor->id);
        if (inSocket && !samePair) {
          pairOnly = false;
        }
      }
      if (pairOnly && newBoneClear(body_, *cursor, *hit, cellSize_)) {
        axon.dstNodeId = hit->id;
        axon.dstSocket = socket;
        axon.uncappedNodeId = 0;
        bonded = true;
      }
    }
  }
  if (!bonded) {
    const AxonGrowthResult result = growAxon(body_, axon, cellSize_);
    bonded = result.outcome == AxonGrowthOutcome::OtherCell ||
             result.outcome == AxonGrowthOutcome::Target;
  }
  if (bonded) {
    // A bonded wire's bone (D185, Paul 2026-12-04: a bone grows radially outward from its socket):
    // along its socket's direction, its recipe's muscle gene; a twin is its own bone (the bundle is
    // averaged, D52). Built with growth complete (D206) its rest length is its reach. (D205, grow
    // until touch, took the distance it spanned at contact; D206 grows it on from there to its
    // reach, which a build with growth complete has done. Until D185 it took its pair's bone or the
    // line between its cells, seatAxonBone.)
    axon.boneAngle = radialBoneTurn(at, count);
    axon.boneReach = recipe.genes.boneRestLength;  // its gene, read back by extractGenome
    // Growth complete (D206 ruling 6, as if born): every axon at its full reach. (A bond grown
    // in the world takes the span at contact, D205, and grows on to its reach, AxonGrowth.hpp.)
    axon.boneRestLength = recipe.genes.boneRestLength;
    axon.boneMuscle = recipe.genes.boneMuscle;
  }
  plan.bonded = bonded;
  plan.price = stem::axonBuildCost(axon, stem::axonBoneLength(axon));  // D202: its bore
  plan.axon = std::move(axon);
  return true;
}

void BuildMachine::commitWire(WirePlan& plan, Rng* draw, InstructionBill& bill) {
  if (mode_ == CostMode::Pay && draw != nullptr) {
    SkeletonNode* payer = body_.findNode(payer_);  // step() checked it is there with the ceiling
    const std::uint32_t mass = draw->roundStochastic(plan.price);
    stem::tryBuildFromCell(body_, *payer, mass);
    plan.axon.structuralMass += mass;
    bill.structure += mass;
    bill.paid += mass;
  } else if (mode_ == CostMode::Endow) {
    const std::uint32_t units = endowUnits(static_cast<double>(plan.price));
    plan.axon.structuralMass += units;
    bill.endowed += units;
  }
  lastAxon_ = body_.addNeuralAxon(std::move(plan.axon)).id;
  body_.kinematicsSkeletonScratchValid_ = false;
  updateFreeBoneTips(body_);
}

bool BuildMachine::readGene(const GenePath& g, float& value) const {
  const SkeletonNode* cell = body_.findNode(head_.cursor);
  if (cell == nullptr) {
    return false;
  }
  const std::size_t count = socketCount(*cell);
  const std::uint8_t s = wrapSocket(static_cast<int>(head_.pointer) + g.offset, count);
  switch (g.kind) {
    case GeneKind::Type:
      if (s >= cell->socketTypes.size()) {
        return false;
      }
      value = static_cast<float>(cell->socketTypes[s]);
      return true;
    case GeneKind::Length: {
      const std::vector<float>* lengths = plannedLengths(cell->id);
      if (lengths == nullptr || s >= lengths->size() || (*lengths)[s] < 0.0f) {
        return false;  // nothing planned there
      }
      value = (*lengths)[s];
      return true;
    }
    case GeneKind::Drive: {
      const auto& stack = cell->energyRegister.templates;
      if (g.index < 0 || g.index >= static_cast<int>(stack.size()) ||
          s >= stack[g.index].drive.size()) {
        return false;
      }
      value = static_cast<float>(stack[g.index].drive[s]);
      return true;
    }
    case GeneKind::Threshold: {
      if (g.index < 0 || g.index >= static_cast<int>(kSignalBits) ||
          g.index == static_cast<int>(SenseBit::Touch)) {
        return false;  // touch has no threshold
      }
      value = static_cast<float>(cell->senseThresholds[senseThresholdSlot(g.index)]);
      return true;
    }
    case GeneKind::Ceiling:  // D194: the cell's own store ceiling (bytes; 0: none)
      value = static_cast<float>(cell->storeCeiling);
      return true;
  }
  return false;
}

bool BuildMachine::writeGene(const GenePath& g, float value) {
  SkeletonNode* cell = body_.findNode(head_.cursor);
  if (cell == nullptr) {
    return false;
  }
  const std::size_t count = socketCount(*cell);
  const std::uint8_t s = wrapSocket(static_cast<int>(head_.pointer) + g.offset, count);
  switch (g.kind) {
    case GeneKind::Type:
      cell->socketTypes[s] = static_cast<SocketType>(static_cast<int>(value));
      return true;
    case GeneKind::Length:
      lengths_[cell->id][s] = value;
      return true;
    case GeneKind::Drive:
      cell->energyRegister.templates[g.index].drive[s] = static_cast<std::uint8_t>(value);
      return true;
    case GeneKind::Threshold:
      cell->senseThresholds[senseThresholdSlot(g.index)] = static_cast<std::uint8_t>(value);
      return true;
    case GeneKind::Ceiling:  // D194: the tank (D157) grows to it as bytes arrive; nothing moves
      cell->storeCeiling = static_cast<std::uint32_t>(std::lround(value));
      return true;
  }
  return false;
}

// --- The world's paths ------------------------------------------------------------------------

BudStep stepBud(Organism& organism, std::size_t budIndex, float entropyRate, const Rng& costRng,
                const Gestation* gestation, bool growthComplete) {
  BudStep out;
  if (budIndex >= organism.buds.size()) {
    return out;
  }
  BudState& bud = organism.buds[budIndex];
  if (bud.builder.halted || bud.genome.program.empty()) {
    return out;
  }
  if (bud.library == nullptr || !bud.builder.started) {
    // Read once, when the head starts, from the bud's genome as it then is.
    bud.library = std::make_shared<const PartsLibrary>(partsLibraryFromGenome(bud.genome));
  }
  // Held here: BIRTH's release erases the bud (and its library) while the machine still runs.
  const std::shared_ptr<const PartsLibrary> library = bud.library;
  const int placentaRecipe = library->cellRecipe("placenta");
  BuildMachine machine(organism, *library, bud.genome.program, bud.placentaNodeId, placentaRecipe,
                       0);
  machine.resume(bud.builder);
  machine.payFrom(bud.placentaNodeId, entropyRate, costRng);
  machine.setGrowthComplete(growthComplete);
  if (gestation != nullptr) {
    Gestation g = *gestation;
    g.budIndex = budIndex;
    machine.bindGestation(g);
  } else {
    Gestation g;
    g.budIndex = budIndex;
    machine.bindGestation(g);  // the bud's cells are recorded; BIRTH has no release context
  }
  const int fizzledBefore = machine.fizzled();
  const std::uint32_t heldBefore = machine.wireHoldAxon();
  const int pc = machine.head().pc;
  out.op = pc >= 0 && pc < static_cast<int>(bud.genome.program.size()) ? bud.genome.program[pc].op
                                                                        : Op::Label;
  out.outcome = machine.step();
  if (out.outcome == StepOutcome::Executed && machine.lastPc() >= 0 &&
      machine.lastPc() < static_cast<int>(machine.program().size())) {
    // The instruction executed (D213: a step that ends a WIRE's hold executes the next one). Read
    // from the machine's own program: BIRTH's release may have erased the bud.
    out.op = machine.program()[static_cast<std::size_t>(machine.lastPc())].op;
  }
  out.fizzled = machine.fizzled() > fizzledBefore;
  // (A WIRE that has only just laid its cone is not done: it holds the head.)
  out.succeeded = (heldBefore != 0 && machine.wireHoldAxon() != heldBefore) ||
                  (out.outcome == StepOutcome::Executed && !out.fizzled &&
                   (out.op != Op::Wire || machine.wireHoldAxon() == 0));
  out.noRoom = machine.lastGrowNoRoom();
  out.growthWait = machine.lastGrowthWait();
  out.waitPaid = out.outcome == StepOutcome::Waited ? machine.lastBill().paid : 0u;
  if (machine.birthReached() && out.outcome == StepOutcome::Executed) {
    out.birth = gestation != nullptr;
    out.release = machine.release();
  }
  if (out.birth) {
    return out;  // the bud is gone (released by BIRTH)
  }
  organism.buds[budIndex].builder = machine.state();
  return out;
}

namespace {
constexpr std::uint64_t kSaltStrandRot = 0x57A4D207ULL;
}  // namespace

void decayHeadStrand(Organism& organism, std::size_t budIndex, float entropyRate,
                     const Rng& costRng) {
  BudState& bud = organism.buds[budIndex];
  SkeletonNode* placenta = organism.findNode(bud.placentaNodeId);
  if (bud.headStrand <= 0 || placenta == nullptr) {
    return;
  }
  Rng rot = costRng.fork(kSaltStrandRot);
  const float chance = foodRotRate(entropyRate);
  std::uint32_t lost = 0;
  for (std::int32_t i = 0; i < bud.headStrand; ++i) {
    lost += rot.unit() < chance ? 1u : 0u;
  }
  bud.headStrand -= static_cast<std::int32_t>(lost);
  // Never more than the structure there is (a dying placenta's tissue goes by other rules).
  const std::uint32_t units = std::min(lost, placenta->structuralMass);
  placenta->structuralMass -= units;
  placenta->ledgerStructureOut += units;
  organism.ledgerEntropy += units;
}

void restoreHeadStrand(Organism& organism, std::size_t budIndex) {
  BudState& bud = organism.buds[budIndex];
  SkeletonNode* placenta = organism.findNode(bud.placentaNodeId);
  if (bud.headStrand < 0 || placenta == nullptr || !placenta->alive) {
    return;
  }
  const std::int32_t missing =
      std::max<std::int32_t>(0, bud.genome.fruiting.placenta.headStrand - bud.headStrand);
  const auto units = static_cast<std::uint32_t>(
      std::min<std::size_t>(static_cast<std::size_t>(missing), placenta->store.size()));
  if (units > 0 && stem::tryBuildFromCell(organism, *placenta, units)) {
    stem::bookCellStructure(*placenta, units);
    bud.headStrand += static_cast<std::int32_t>(units);
  }
}

std::uint64_t budNextNeed(const Organism& organism, std::size_t budIndex, float entropyRate) {
  if (budIndex >= organism.buds.size()) {
    return 0;
  }
  const BudState& bud = organism.buds[budIndex];
  if (bud.builder.halted || bud.genome.program.empty()) {
    return 0;
  }
  const PartsLibrary library = bud.library != nullptr && bud.builder.started
                                   ? *bud.library
                                   : partsLibraryFromGenome(bud.genome);
  // The machine reads the body only (nextCeiling is const): nothing of it changes.
  Organism& body = const_cast<Organism&>(organism);
  BuildMachine machine(body, library, bud.genome.program, bud.placentaNodeId,
                       library.cellRecipe("placenta"), 0);
  machine.resume(bud.builder);
  machine.payFrom(bud.placentaNodeId, entropyRate, Rng(0));
  Gestation g;
  g.budIndex = budIndex;
  machine.bindGestation(g);
  return machine.nextCeiling();
}

bool budAtLaunch(const Organism& organism, std::size_t budIndex) {
  if (budIndex >= organism.buds.size()) {
    return true;
  }
  const BudState& bud = organism.buds[budIndex];
  if (bud.builder.halted || bud.genome.program.empty()) {
    return true;
  }
  const PartsLibrary library = bud.library != nullptr && bud.builder.started
                                   ? *bud.library
                                   : partsLibraryFromGenome(bud.genome);
  Organism& body = const_cast<Organism&>(organism);  // atLaunch reads only
  BuildMachine machine(body, library, bud.genome.program, bud.placentaNodeId,
                       library.cellRecipe("placenta"), 0);
  machine.resume(bud.builder);
  return machine.atLaunch();
}

AsIfBornBuild buildAsIfBorn(Organism& body, const Genome& genome, float x, float z, float y,
                            bool endow, float entropyRate) {
  AsIfBornBuild out;
  if (genome.program.empty()) {
    out.why = "no program";
    return out;
  }
  const auto library = std::make_shared<const PartsLibrary>(partsLibraryFromGenome(genome));
  const int placentaRecipe = library->cellRecipe("placenta");
  // The stand-in womb: the body's frame, the stand-in placenta and its bud.
  Organism womb;
  womb.alive = true;
  womb.id = body.id;
  womb.createdAtTick = body.createdAtTick;
  womb.heading = body.heading;
  womb.linkFrameYaw = body.linkFrameYaw;
  womb.handedness = genome.organism.handedness;
  womb.fruiting = genome.fruiting;
  BudState bud;
  bud.genome = genome;
  bud.plan = library->genome;
  bud.library = library;
  bud.builtNodeIds.assign(genome.morphology.loci.size(), 0u);
  PlacentaSockets planned;
  plannedPlacentaSockets(genome, planned);
  bud.placentaFeedSocket = planned.feed;
  SkeletonNode placenta = placentaCellOf(genome.fruiting);
  placenta.id = 1;
  placenta.plan = bud.plan;
  // Its feed socket to the body's back, so the child's frame (childFrameTurn: back along the feed)
  // is the body's own and its first cell faces the body's forward.
  const std::size_t n = socketCount(placenta);
  const float feedLocal = planned.feed < n ? socketLocalTurn(planned.feed, n) : 0.0f;
  setCellSocketFrame(placenta,
                     SocketFrame{normalizeAngle(kPi - countSign(womb.handedness) * feedLocal),
                                 womb.handedness, n});
  // At the spawn point (the child is moved onto it after its birth, below).
  placenta.worldX = x;
  placenta.worldZ = z;
  placenta.worldY = y;
  bud.placentaNodeId = placenta.id;
  womb.nodes.push_back(std::move(placenta));
  womb.buds.push_back(std::move(bud));
  womb.kinematicsSkeletonScratchValid_ = false;

  BuildMachine machine(womb, *library, genome.program, 1u, placentaRecipe, 0);
  machine.setAsIfBorn(true);
  if (endow) {
    machine.endowAsIfBorn(entropyRate);
  }
  Gestation gestation;  // no release context: BIRTH records the birth, released below
  gestation.budIndex = 0;
  machine.bindGestation(gestation);
  // The bound: the instructions the stand-in placenta's full store could pay for.
  const float rate = entropyRate > 0.0f ? entropyRate : kEntropyRate;
  const double price = static_cast<double>(BuildMachine::instructionPrice(rate));
  const std::uint64_t bound =
      price > 0.0 ? static_cast<std::uint64_t>(
                        std::ceil(static_cast<double>(genome.fruiting.placenta.storeCapacity) / price))
                  : 0u;
  machine.runAsIfBorn(std::max<std::uint64_t>(1, bound));
  out.executed = machine.executed();
  out.fizzled = machine.fizzled();
  if (!machine.birthReached()) {
    out.why = "the program never reached BIRTH";
    return out;
  }
  // The child's first cell (the first its placenta grew): its locus.
  std::uint32_t firstLocus = 0;
  {
    const BudState& built = womb.buds.front();
    std::uint32_t firstCell = 0;
    for (std::size_t i = 0; i < built.builtNodeIds.size(); ++i) {
      const std::uint32_t id = built.builtNodeIds[i];
      if (id != 0 && (firstCell == 0 || id < firstCell)) {
        firstCell = id;
        firstLocus = built.genome.morphology.loci[i].nodeId;
      }
    }
  }
  Organism child;
  if (!releaseBudAsIfBorn(womb, 0, body.id, body.createdAtTick, child)) {
    out.why = "the child is not viable at BIRTH";
    return out;
  }
  // Moved whole onto the spawn point: its first cell exactly there (a rigid move, no shape).
  if (const SkeletonNode* first = child.findNode(firstLocus)) {
    const float dx = x - first->worldX;
    const float dz = z - first->worldZ;
    for (SkeletonNode& node : child.nodes) {
      node.worldX += dx;
      node.worldZ += dz;
      if (node.id == firstLocus) {
        node.worldX = x;
        node.worldZ = z;
      }
    }
    for (NeuralAxon& axon : child.neuralAxons) {
      axon.uncappedWorldX += dx;
      axon.uncappedWorldZ += dz;
    }
  }
  std::uint64_t held = 0;
  for (const SkeletonNode& node : child.nodes) {
    held += node.structuralMass;
  }
  for (const NeuralAxon& axon : child.neuralAxons) {
    held += axon.structuralMass;
  }
  body.nodes = std::move(child.nodes);
  body.neuralAxons = std::move(child.neuralAxons);
  body.stemAssembly.loci = child.stemAssembly.loci;
  body.fruiting.buildOrder = child.fruiting.buildOrder;
  body.rootNodeId = child.rootNodeId;
  body.computerNodeId = child.computerNodeId;
  // Its own axon ids from 1 in body order (the stand-in's feed axon took the first id; a spawned
  // body's ids are its own, and the gen-0 spawn forks its grace draws by them).
  {
    std::uint32_t next = 0;
    for (NeuralAxon& axon : body.neuralAxons) {
      axon.id = ++next;
    }
  }
  body.ensureUniqueAxonIds();
  body.kinematicsSkeletonScratchValid_ = false;
  if (endow) {
    body.ledgerEndowment += held;  // what the world gave it: what its cells and axons hold
  }
  // D181: the adult values were laid in by the program's own setters before its BIRTH (the whole
  // program runs here, D187), so nothing is left to apply (applyAdultValuesAsIfBorn removed).
  out.built = true;
  out.endowed = endow ? held : 0u;
  return out;
}

}  // namespace evolab::build
