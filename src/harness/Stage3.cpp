#include "harness/Stage3.hpp"

#include "harness/FoodPatch.hpp"
#include "sim/BuildProgram.hpp"
#include "sim/CellPopulation.hpp"
#include "sim/NeuronStem.hpp"
#include "sim/Organism.hpp"
#include "sim/OrganismParthenogenesis.hpp"

#include <algorithm>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <unordered_set>
#include <utility>

namespace evolab::harness {

ReproRun runReproduction(const Genome& genome, const Stage1Params& params, std::uint64_t roomSeed,
                         float entropyRate, const std::string& reproCsv,
                         const std::string& parentCsv) {
  CleanRoom room(roomSeed, params.terrainFor(roomSeed), entropyRate);
  room.blockBudding = false;  // D182: stage 3 never blocks budding
  ReproRun out;
  LifeRun& run = out.run;
  ReproFeedAccount& feed = out.feed;
  feed.feed = params.reproFeed;
  run.roomSeed = roomSeed;
  run.terrainSeed = params.terrainFor(roomSeed);
  run.entropyRate = entropyRate;
  run.organismId = room.seedGenome(genome, roomSeed);
  if (run.organismId == 0) {
    return out;
  }
  // The parent's food (2026-12-10): the feed bag at its mouth every tick (life 1), or the
  // stage-2 test-A patch ahead of its mouth (no bag). The child is not fed either way.
  FoodPatch patch;
  if (params.reproFeed == ReproFeed::Patch) {
    PatchParams where = params.patch;
    where.test = BehaviourTest::FirstSteps;  // straight ahead, as stage-2 test A places it
    patch.place(*room.population.findById(run.organismId), roomSeed, where);
    room.patch = &patch;
    feed.patchPlaced = patch.placed();
    feed.patchCentreX = patch.centreX;
    feed.patchCentreZ = patch.centreZ;
    feed.patchForward = patch.forward;
    feed.patchGapStart = patch.gapStart;
  } else {
    room.feedbag.attach(run.organismId);  // fed every tick (life 1)
  }
  feed.bagAttached = room.feedbag.feeds(run.organismId);
  run.cells = CellRecorder(run.organismId);
  run.cells.baseline(room.population);
  ReproRecorder repro(run.organismId, params.childHorizonTicks);
  // The bites of a tracked body between two ticks (its ledgerFromField, D55); a tick a split
  // renamed it (D129: the ledger is then another organism's) is not counted.
  struct Bites {
    std::uint32_t id = 0;
    std::uint64_t ledger = 0;
    double take(const Organism* body) {
      double bit = 0.0;
      if (body != nullptr && id != 0 && body->id == id && body->ledgerFromField >= ledger) {
        bit = static_cast<double>(body->ledgerFromField - ledger);
      }
      id = body != nullptr ? body->id : 0;
      ledger = body != nullptr ? body->ledgerFromField : 0;
      return bit;
    }
  };
  Bites parentBites;
  parentBites.take(room.population.findByLineage(run.organismId));
  Bites childBites;
  std::uint32_t childLineage = 0;
  std::uint64_t childBornTick = 0;
  const auto mouthAtPatch = [&](const Organism* body) {
    if (body == nullptr || !body->alive || !patch.placed()) {
      return false;
    }
    const SkeletonNode* mouth = findNeuronNode(*body, NeuronType::Mouth, true);
    return mouth != nullptr && patch.inZone(mouth->worldX, mouth->worldZ);
  };
  // The run length; a child born within it is followed for its horizon (D151).
  std::uint64_t horizon = params.reproTicks;
  bool extended = false;
  for (std::uint64_t t = 0; t < horizon; ++t) {
    room.step();
    const std::uint64_t tick = room.world.tickCount();
    repro.sample(room.population, tick, room.world.entropyRate());
    const Organism* parent = room.population.findByLineage(run.organismId);
    const double parentBit = parentBites.take(parent);
    if (t < params.reproTicks) {
      run.cells.sample(room.population, tick, room.world.entropyRate());
      run.lastTick = tick;
      ++feed.runTicks;
      feed.parentIntake += parentBit;
      feed.parentAtPatchTicks += mouthAtPatch(parent) ? 1 : 0;
      feed.parentPatchEaten = patch.eaten();
    }
    if (childLineage != 0) {
      const Organism* child = room.population.findByLineage(childLineage);
      ++feed.childTicks;
      feed.childIntake += childBites.take(child);
      feed.childAtPatchTicks += mouthAtPatch(child) ? 1 : 0;
    } else if (repro.childId() != 0) {
      // The child, from the tick after its birth (its bites from then on; the patch accounts it
      // as the second body).
      childLineage = repro.childId();
      childBornTick = tick;
      childBites.take(room.population.findByLineage(childLineage));
      patch.secondLineage = childLineage;
    }
    if (!extended && repro.childId() != 0) {
      horizon = std::max(params.reproTicks, t + 1 + params.childHorizonTicks);
      extended = true;
    }
  }
  room.patch = nullptr;
  out.ticksRun = horizon;
  feed.stringsLaid = patch.stringsLaid;
  feed.patchLaid = patch.laidValue;
  feed.patchGapMin = patch.gapMin;
  feed.childPatchEaten = patch.secondEaten;
  feed.childFirstPatchEatTick =
      patch.secondFirstEatTick < 0
          ? -1
          : patch.secondFirstEatTick - static_cast<std::int64_t>(childBornTick);
  run.ticks = room.auditTicks;
  run.auditBadTicks = room.auditBadTicks;
  run.auditWorst = room.auditWorst;
  run.ledgerBadCellTicks = room.ledgerBadCellTicks;
  run.budDrivesForced = room.budDrivesForced;
  run.sacByteTicks = room.sacByteTicks;
  run.budsEver = room.budsEver;
  out.sacByteTicks = room.sacByteTicks;
  const Organism* body = room.population.findByLineage(run.organismId);
  run.bodyAliveAtEnd = body != nullptr && body->alive;
  out.outcome = reproOutcome(repro.ticks());
  const TickWindow w = life1Window(run.lastTick, params.reproTicks);
  out.parent = rung1Regulation(run.cells.ticks(), w.first, w.last);
  if (!reproCsv.empty()) {
    repro.writeCsv(reproCsv);
  }
  if (!parentCsv.empty()) {
    run.cells.writeCsv(parentCsv);
  }
  return out;
}

// --- The second-generation test (life 4c) -------------------------------------------------------

namespace {

// The cell types missing from a live body ("" when all four are alive; "M", "A", "P", "C"). Its
// own cells only: a bud's placenta and cells (nodeInBud) are its child's, not its own, unless
// `countBud` (the reading of ReproRecorder's D198 health, kept for comparison).
std::string missingTypes(const Organism& body, bool countBud = false) {
  bool kind[4] = {false, false, false, false};
  for (const SkeletonNode& n : body.nodes) {
    if (!n.alive || (!countBud && nodeInBud(body, n.id))) {
      continue;
    }
    switch (n.neuron) {
      case NeuronType::Mouth: kind[0] = true; break;
      case NeuronType::Actuator: kind[1] = true; break;
      case NeuronType::Perceptor: kind[2] = true; break;
      case NeuronType::Computer: kind[3] = true; break;
      default: break;
    }
  }
  std::string out;
  const char* letters[4] = {"M", "A", "P", "C"};
  for (int i = 0; i < 4; ++i) {
    out += kind[i] ? "" : letters[i];
  }
  return out;
}

const char* opLabel(build::Op op) {
  switch (op) {
    case build::Op::Ptr: return "PTR";
    case build::Op::To: return "TO";
    case build::Op::Back: return "BACK";
    case build::Op::Grow: return "GROW";
    case build::Op::Wire: return "WIRE";
    case build::Op::Bit: return "BIT";
    case build::Op::Is: return "IS";
    case build::Op::Has: return "HAS";
    case build::Op::Kind: return "KIND";
    case build::Op::Ge: return "GE";
    case build::Op::Do: return "DO";
    case build::Op::Jmp: return "JMP";
    case build::Op::JmpIf: return "JMP?";
    case build::Op::Set: return "SET";
    case build::Op::Add: return "ADD";
    case build::Op::Loop: return "LOOP";
    case build::Op::Birth: return "BIRTH";
    case build::Op::Rx: return "RX";
    case build::Op::Label: return "LABEL";
    case build::Op::LoopEnd: return "}";
    case build::Op::Sep: return "SEP";
  }
  return "?";
}

// The structure of a genome as copying can change it: the program's operations in order, the
// loci and their kinds, each locus's socket count (D92).
bool sameStructure(const Genome& a, const Genome& b) {
  if (a.program.size() != b.program.size() ||
      a.morphology.loci.size() != b.morphology.loci.size() || a.loci.size() != b.loci.size()) {
    return false;
  }
  for (std::size_t i = 0; i < a.program.size(); ++i) {
    if (a.program[i].op != b.program[i].op) {
      return false;
    }
  }
  for (std::size_t i = 0; i < a.morphology.loci.size(); ++i) {
    if (a.morphology.loci[i].type != b.morphology.loci[i].type) {
      return false;
    }
  }
  for (std::size_t i = 0; i < a.loci.size(); ++i) {
    if (a.loci[i].socketTypes.size() != b.loci[i].socketTypes.size()) {
      return false;
    }
  }
  return true;
}

// A bud as it stands (the report reading of LineageMember::budAtEnd).
std::string describeBud(const Organism& body, const BudState& bud) {
  std::ostringstream s;
  const build::Program& program = bud.genome.program;
  const int pc = bud.builder.head.pc;
  s << "pc " << pc << " ";
  if (pc >= 0 && static_cast<std::size_t>(pc) < program.size()) {
    s << opLabel(program[static_cast<std::size_t>(pc)].op);
  } else {
    s << "(end)";
  }
  int built = 0;
  for (const std::uint32_t id : bud.builtNodeIds) {
    const SkeletonNode* cell = id != 0 ? body.findNode(id) : nullptr;
    built += cell != nullptr && cell->alive ? 1 : 0;
  }
  s << " cells " << built << "/" << bud.builtNodeIds.size() << " executed "
    << bud.builder.executed << " fizzled " << bud.builder.fizzled << " waits pay "
    << bud.builder.waits << " room " << bud.builder.roomWaits << " growth "
    << bud.builder.growthWaits << (bud.builder.wireHoldAxon != 0 ? " (held on a WIRE)" : "");
  const SkeletonNode* hub = body.findNode(bud.hubNodeId);
  if (hub != nullptr && hub->plan != nullptr) {
    s << " copy " << (sameStructure(*hub->plan, bud.genome) ? "same-structure" : "changed");
  }
  return s.str();
}

void raise(LineageMember& m, ReproStage stage) {
  if (static_cast<int>(stage) > static_cast<int>(m.furthest)) {
    m.furthest = stage;
  }
}

// One tick of one live member's own reproduction, read off its body: its sacs, its buds (each
// by its placenta's node id: a new id is a bud started; an id gone is a bud ended, by BIRTH if its
// head stood on BIRTH when last seen, else resorbed), the stage it stands at.
void sampleOwnReproduction(LineageMember& m, const Organism& body, std::uint64_t tick,
                           float entropyRate) {
  const std::uint32_t sacNeed = placentaBuildBytes(body.fruiting, entropyRate);
  for (const BudSac& sac : body.sacs) {
    const auto bytes = static_cast<std::uint32_t>(sac.store.size() + sac.built);  // D146
    if (bytes > 0) {
      raise(m, ReproStage::Sac);
      if (sacNeed > 0) {
        m.sacFraction = std::max(
            m.sacFraction,
            std::min(1.0, static_cast<double>(bytes) / static_cast<double>(sacNeed)));
      }
    }
  }
  std::vector<std::pair<std::uint32_t, bool>> now;
  for (std::size_t b = 0; b < body.buds.size(); ++b) {
    const BudState& bud = body.buds[b];
    raise(m, ReproStage::Placenta);
    if (m.firstPlacentaTick == 0) {
      m.firstPlacentaTick = tick;
    }
    bool allBuilt = !bud.builtNodeIds.empty();
    for (const std::uint32_t id : bud.builtNodeIds) {
      const SkeletonNode* cell = id != 0 ? body.findNode(id) : nullptr;
      allBuilt = allBuilt && cell != nullptr && cell->alive;
    }
    if (allBuilt && build::budAtLaunch(body, b)) {
      raise(m, ReproStage::Launch);
    }
    const build::Program& program = bud.genome.program;
    const int pc = bud.builder.head.pc;
    const bool atBirth = bud.builder.started && !bud.builder.halted && pc >= 0 &&
                         static_cast<std::size_t>(pc) < program.size() &&
                         program[static_cast<std::size_t>(pc)].op == build::Op::Birth;
    now.emplace_back(bud.placentaNodeId, atBirth);
    const bool seen = std::any_of(m.lastBuds.begin(), m.lastBuds.end(),
                                  [&](const auto& p) { return p.first == bud.placentaNodeId; });
    if (!seen) {
      ++m.buds;
    }
  }
  for (const auto& [placenta, atBirth] : m.lastBuds) {
    const bool still = std::any_of(now.begin(), now.end(),
                                   [&](const auto& p) { return p.first == placenta; });
    if (still) {
      continue;
    }
    if (atBirth) {
      ++m.birthsExecuted;
      raise(m, ReproStage::BirthReached);
    } else {
      ++m.resorbed;
    }
  }
  m.lastBuds = std::move(now);
}

}  // namespace

int SecondGenerationRun::count(int generation) const {
  return static_cast<int>(std::count_if(members.begin(), members.end(), [&](const auto& m) {
    return m.generation == generation;
  }));
}
int SecondGenerationRun::healthy(int generation) const {
  return static_cast<int>(std::count_if(members.begin(), members.end(), [&](const auto& m) {
    return m.generation == generation && m.healthJudged && m.healthy;
  }));
}
int SecondGenerationRun::judged(int generation) const {
  return static_cast<int>(std::count_if(members.begin(), members.end(), [&](const auto& m) {
    return m.generation == generation && m.healthJudged;
  }));
}
int SecondGenerationRun::reached(int generation, ReproStage stage) const {
  return static_cast<int>(std::count_if(members.begin(), members.end(), [&](const auto& m) {
    return m.generation == generation &&
           static_cast<int>(m.furthest) >= static_cast<int>(stage);
  }));
}
int SecondGenerationRun::bornAt(int generationAtLeast) const {
  return static_cast<int>(std::count_if(members.begin(), members.end(), [&](const auto& m) {
    return m.generation >= generationAtLeast;
  }));
}

SecondGenerationRun runSecondGeneration(const Genome& genome, const Stage1Params& params,
                                        std::uint64_t roomSeed, float entropyRate,
                                        const SecondGenerationParams& gen) {
  CleanRoom room(roomSeed, params.terrainFor(roomSeed), entropyRate);
  room.blockBudding = false;  // D182: as stage 3
  SecondGenerationRun out;
  out.roomSeed = roomSeed;
  out.entropyRate = entropyRate;
  const std::uint32_t parentId = room.seedGenome(genome, roomSeed);
  if (parentId == 0) {
    return out;
  }
  out.seeded = true;
  room.feedbag.attach(parentId);  // the parent is fed (life 1)
  LineageMember parent;
  parent.lineageId = parentId;
  parent.fed = true;
  parent.ids.push_back(parentId);
  out.members.push_back(std::move(parent));

  std::unordered_set<std::uint32_t> seen;
  for (const Organism& o : room.population.organisms()) {
    seen.insert(o.id);
  }
  std::uint64_t ticks = 0;
  for (std::uint64_t t = 0; t < gen.maxTicks; ++t) {
    room.step();
    ++ticks;
    const std::uint64_t tick = room.world.tickCount();
    const float rate = room.world.entropyRate();
    // 1. Every member: the id it wears now (D129), its life, its health at the bar, its own
    //    reproduction.
    for (LineageMember& m : out.members) {
      if (m.deathTick != 0) {
        continue;
      }
      const Organism* body = room.population.findByLineage(m.lineageId);
      if (body == nullptr || !body->alive) {
        m.deathTick = tick;
        m.age = tick - m.birthTick;
        if (m.lossAge == 0 && m.lossTypes.empty()) {
          m.lossAge = m.age;
          m.lossTypes = "dead";
        }
        if (m.generation > 0 && !m.healthJudged && m.age <= gen.healthTicks) {
          m.healthJudged = true;  // died before the bar: not healthy
          m.healthy = false;
          m.healthyCountingBud = false;
        }
        continue;
      }
      if (std::find(m.ids.begin(), m.ids.end(), body->id) == m.ids.end()) {
        m.ids.push_back(body->id);
      }
      m.age = tick - m.birthTick;
      if (m.lossTypes.empty()) {
        std::string missing = missingTypes(*body);
        if (!missing.empty()) {
          m.lossAge = m.age;
          m.lossTypes = std::move(missing);
        }
      }
      if (m.generation > 0 && !m.healthJudged && m.age == gen.healthTicks) {
        m.healthJudged = true;
        m.healthy = missingTypes(*body).empty();
        m.healthyCountingBud = missingTypes(*body, true).empty();
      }
      sampleOwnReproduction(m, *body, tick, rate);
    }
    // 2. Organisms new this tick: a birth (origin Birth) is a child of the member that wore its
    //    parentOrganismId; a colony separation is counted on its member, not as a birth.
    for (const Organism& o : room.population.organisms()) {
      if (!seen.insert(o.id).second) {
        continue;
      }
      if (o.origin != OrganismOrigin::Birth && o.origin != OrganismOrigin::ColonySeparation) {
        continue;
      }
      std::size_t parentIndex = out.members.size();
      for (std::size_t i = 0; i < out.members.size(); ++i) {
        const auto& ids = out.members[i].ids;
        if (std::find(ids.begin(), ids.end(), o.parentOrganismId) != ids.end()) {
          parentIndex = i;
          break;
        }
      }
      if (parentIndex == out.members.size()) {
        continue;
      }
      if (o.origin == OrganismOrigin::ColonySeparation) {
        ++out.members[parentIndex].colonyPieces;
        continue;
      }
      LineageMember& mother = out.members[parentIndex];
      ++mother.births;
      raise(mother, ReproStage::Born);
      if (mother.firstBirthTick == 0) {
        mother.firstBirthTick = tick;
      }
      LineageMember child;
      child.lineageId = o.id;
      child.parentLineage = mother.lineageId;
      child.generation = mother.generation + 1;
      child.birthTick = tick;
      child.ids.push_back(o.id);
      child.fed = child.generation == 1;  // the children wear the bag; grandchildren do not (D229)
      if (child.fed) {
        room.feedbag.attach(o.id);
      }
      out.members.push_back(std::move(child));  // `mother` is not used past here
    }
    // 3. Early stop: the parent and every child dead, every grandchild dead or judged.
    bool done = true;
    for (const LineageMember& m : out.members) {
      if (m.generation <= 1 && m.deathTick == 0) {
        done = false;
      } else if (m.generation == 2 && m.deathTick == 0 && !m.healthJudged) {
        done = false;
      }
    }
    if (done) {
      break;
    }
  }
  out.ticksRun = ticks;
  for (LineageMember& m : out.members) {
    m.aliveAtEnd = m.deathTick == 0;
    const Organism* body = m.aliveAtEnd ? room.population.findByLineage(m.lineageId) : nullptr;
    if (body != nullptr && !body->buds.empty()) {
      m.budAtEnd = describeBud(*body, body->buds.front());
    }
  }
  out.auditTicks = room.auditTicks;
  out.auditBadTicks = room.auditBadTicks;
  out.auditWorst = room.auditWorst;
  out.ledgerBadCellTicks = room.ledgerBadCellTicks;
  return out;
}

std::string formatSecondGeneration(const SecondGenerationRun& run) {
  std::ostringstream s;
  s << "room " << run.roomSeed << " @" << entropyRateLabel(run.entropyRate) << ": ticks "
    << run.ticksRun << ", parent " << (run.parentAliveAtEnd() ? "alive" : "dead");
  if (!run.members.empty()) {
    const LineageMember& p = run.members.front();
    s << " (buds " << p.buds << ", births " << p.births << ")";
  }
  s << "; children " << run.count(1) << " (healthy d3 " << run.healthy(1) << "/" << run.judged(1)
    << " judged, placenta " << run.reached(1, ReproStage::Placenta) << ", BIRTH "
    << run.reached(1, ReproStage::BirthReached) << ", birthed " << run.reached(1, ReproStage::Born)
    << "); grandchildren " << run.count(2) << " (healthy d3 " << run.healthy(2) << "/"
    << run.judged(2) << " judged)";
  if (run.bornAt(3) > 0) {
    s << "; later generations " << run.bornAt(3);
  }
  s << "; ledger bad ticks " << run.auditBadTicks << ", bad cell ticks " << run.ledgerBadCellTicks
    << "\n";
  for (const LineageMember& m : run.members) {
    if (m.generation == 0) {
      continue;
    }
    s << "    " << (m.generation == 1 ? "child " : m.generation == 2 ? "  grandchild " : "    gen")
      << (m.generation > 2 ? std::to_string(m.generation) + " " : "") << m.lineageId << " (of "
      << m.parentLineage << "): born " << m.birthTick << ", healthy d3 "
      << (m.healthJudged ? (m.healthy ? "yes" : "no") : "pending") << ", "
      << (m.aliveAtEnd ? "alive at end, age " : "died at age ") << m.age << "; furthest "
      << reproStageName(m.furthest) << ", buds " << m.buds << ", BIRTHs " << m.birthsExecuted
      << ", births " << m.births << ", resorbed " << m.resorbed;
    if (!m.lossTypes.empty()) {
      s << "; first lost " << m.lossTypes << " at age " << m.lossAge;
    }
    s << "\n";
  }
  for (const LineageMember& m : run.members) {
    if (!m.budAtEnd.empty()) {
      s << "    bud at end on " << m.lineageId << ": " << m.budAtEnd << "\n";
    }
  }
  return s.str();
}

bool writeSecondGenerationRoomsCsv(const std::string& path,
                                   const std::vector<SecondGenerationRun>& runs,
                                   const std::vector<double>& secondsPerRoom) {
  std::ofstream out(path, std::ios::trunc);
  if (!out) {
    return false;
  }
  out << "room,entropy_rate,ticks_run,seconds,parent_alive_end,parent_buds,parent_births,"
         "children,children_judged,children_healthy_d3,children_sac,children_placenta,"
         "children_launch,children_birth_executed,children_birthed,grandchildren,"
         "grandchildren_judged,grandchildren_healthy_d3,later_generations,audit_bad_ticks,"
         "audit_worst,ledger_bad_cell_ticks\n";
  for (std::size_t i = 0; i < runs.size(); ++i) {
    const SecondGenerationRun& r = runs[i];
    const LineageMember* p = r.members.empty() ? nullptr : &r.members.front();
    char secs[32];
    std::snprintf(secs, sizeof secs, "%.1f", i < secondsPerRoom.size() ? secondsPerRoom[i] : 0.0);
    out << r.roomSeed << ',' << entropyRateLabel(r.entropyRate) << ',' << r.ticksRun << ','
        << secs << ',' << (r.parentAliveAtEnd() ? 1 : 0) << ',' << (p ? p->buds : 0) << ','
        << (p ? p->births : 0) << ',' << r.count(1) << ',' << r.judged(1) << ',' << r.healthy(1)
        << ',' << r.reached(1, ReproStage::Sac) << ',' << r.reached(1, ReproStage::Placenta)
        << ',' << r.reached(1, ReproStage::Launch) << ','
        << r.reached(1, ReproStage::BirthReached) << ',' << r.reached(1, ReproStage::Born) << ','
        << r.count(2) << ',' << r.judged(2) << ',' << r.healthy(2) << ',' << r.bornAt(3) << ','
        << r.auditBadTicks << ',' << r.auditWorst << ',' << r.ledgerBadCellTicks << '\n';
  }
  return static_cast<bool>(out);
}

bool writeSecondGenerationLineageCsv(const std::string& path,
                                     const std::vector<SecondGenerationRun>& runs) {
  std::ofstream out(path, std::ios::trunc);
  if (!out) {
    return false;
  }
  out << "room,entropy_rate,generation,lineage_id,parent_lineage,fed,birth_tick,ids_worn,"
         "health_judged,healthy_d3,alive_end,death_tick,age,furthest_stage,sac_fraction,buds,"
         "first_placenta_tick,births_executed,resorbed,births,first_birth_tick,colony_pieces,"
         "loss_age,loss_types,healthy_d3_counting_bud,bud_at_end\n";
  for (const SecondGenerationRun& r : runs) {
    for (const LineageMember& m : r.members) {
      char frac[32];
      std::snprintf(frac, sizeof frac, "%.4f", m.sacFraction);
      out << r.roomSeed << ',' << entropyRateLabel(r.entropyRate) << ',' << m.generation << ','
          << m.lineageId << ',' << m.parentLineage << ',' << (m.fed ? 1 : 0) << ',' << m.birthTick
          << ',' << m.ids.size() << ',' << (m.healthJudged ? 1 : 0) << ','
          << (m.healthJudged ? (m.healthy ? "1" : "0") : "") << ',' << (m.aliveAtEnd ? 1 : 0)
          << ',' << m.deathTick << ',' << m.age << ',' << reproStageName(m.furthest) << ','
          << frac << ',' << m.buds << ',' << m.firstPlacentaTick << ',' << m.birthsExecuted << ','
          << m.resorbed << ',' << m.births << ',' << m.firstBirthTick << ',' << m.colonyPieces
          << ',' << m.lossAge << ',' << m.lossTypes << ','
          << (m.healthJudged ? (m.healthyCountingBud ? "1" : "0") : "") << ",\"" << m.budAtEnd
          << "\"\n";
    }
  }
  return static_cast<bool>(out);
}

}  // namespace evolab::harness
