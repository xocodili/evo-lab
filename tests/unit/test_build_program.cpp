// The developmental genome's builder head (D173, Paul 2026-12-04; design
// developmental-genome-v1.md v2, sections 2-4 and Appendix A; src/sim/BuildProgram.hpp).
//
// The gate (Paul): "the base test is not a world test; it's whether executing that code creates
// that kite." Today's gen-0 kite is spawned by the world's own path (CellPopulation::seedCamperAt:
// makeCamperOrganism, finalizeSpawn, the spawn pose); a second kite is built by executing the
// plan's program from line 4 on an identical fresh mouth, its recipes read off the spawned kite's
// carried plan (the gen-0 genome of that spawn). The two must match exactly: cell kinds and
// positions, socket counts and types, frames and hands, and every axon as (from kind, from
// socket, to kind, to socket) with its bone rest length. Axon ids and order may differ.
//
// D183 (Paul 2026-12-04: "Please remove the hard coding."): no program is written in C++ in the
// simulator; the kite programs are deleted. The program run here is the plan's own, written by
// the general conversion rule (convertToProgramGenome, GenomeIO.hpp) as a /3 file is converted:
// each locus grown off the locus it grew from (the growth tree: the first cell built before it with
// an axon gene to it; on a kite A, P and C off M, the plan re-expressed there), one WIRE per other
// axon gene, then the launch loop on the first cell (a seed). Tests may author programs (the
// per-op tests below); the simulator may not.
//
// The equivalence holds with WireRoom::SharePair (D174, the default) (a facing junction held only by the same
// pair's axons has room). Under D99 as built (WireRoom::Strict) six of the nine wires stay loose:
// "build 2" records exactly which. Paul to rule (AGENT-NOTES.md).

#include "sim/BuildProgram.hpp"

#include "sim/AxonBones.hpp"
#include "sim/AxonGrowth.hpp"
#include "sim/CollisionRules.hpp"
#include "sim/BarrenWorld.hpp"
#include "sim/Capacities.hpp"
#include "sim/CellConstants.hpp"
#include "sim/Energon.hpp"
#include "sim/Chaos.hpp"
#include "sim/GenomeIO.hpp"
#include "sim/GrowthPlacement.hpp"
#include "sim/LocalFrames.hpp"
#include "sim/NeuralAxon.hpp"
#include "sim/NeuronSignal.hpp"
#include "sim/OrganismKinematicBirth.hpp"
#include "sim/OrganismParthenogenesis.hpp"
#include "sim/SimConfig.hpp"
#include "sim/StemPhysics.hpp"
#include "sim/StemBinding.hpp"
#include "sim/StemPhysicsConstants.hpp"
#include "sim/Tide.hpp"
#include "sim/WaterColumn.hpp"
#include "sim/WorldBinding.hpp"
#include "sim/WorldConstants.hpp"

#include "engine/core/kinematics/Math.hpp"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <map>
#include <memory>
#include <sstream>
#include <string>
#include <tuple>
#include <vector>

namespace {

namespace b = evolab::build;
using evolab::NeuronType;
using evolab::SenseBit;
using evolab::SocketType;
using b::TestMode;
using engine::core::kinematics::kPi;
using engine::core::kinematics::normalizeAngle;

constexpr float kCell = evolab::kWorldCellSize;
constexpr float kHeight = evolab::kTerrainHeightScale;
// Tight: float round trips of the same geometry computed along different paths.
constexpr float kPosTol = 1.0e-4f;
constexpr float kLenTol = 1.0e-4f;
constexpr float kTurnTol = 1.0e-4f;

evolab::TideConfig stillWater() {
  evolab::TideConfig tide;
  tide.amplitude = 0.0f;
  tide.periodTicks = 0.0f;
  return tide;
}

const evolab::BarrenWorld& world() {
  static const evolab::SimConfig config;
  static const evolab::BarrenWorld w(config.seed, config.resolution, evolab::Tide(stillWater()));
  return w;
}

// Today's gen-0 kite at (x, z), by seedCamperAt's draws (CellPopulation.cpp): the spawn height,
// heading and store, the factory body, its seeds and jitter (finalizeSpawn), the spawn pose.
// `heading` (optional) replaces the drawn heading before the body is made (the draws are kept).
// `seeded` false stops after the factory (no finalizeSpawn: the authored genome's body, unjittered,
// at the spawn's place and heading).
evolab::Organism spawnGen0(std::uint64_t seed, float x, float z, const float* heading = nullptr,
                           bool seeded = true) {
  evolab::Rng rng = evolab::chaosSpawnRng(seed, evolab::kChaosSaltCamper);
  const evolab::WaterColumn column = evolab::sampleWaterColumn(world(), x, z, kCell, kHeight);
  const float wy = column.surfaceY + evolab::chaosJitterFloat(evolab::kSpawnSurfaceYOffset,
                                                              evolab::kEntropyRate, rng);
  float yaw = evolab::chaosSpawnHeading(rng);
  if (heading != nullptr) {
    yaw = *heading;
  }
  evolab::Organism o = evolab::makeCamperOrganism(
      1, x, z, wy, evolab::chaosInitialStorage(evolab::kEntropyRate, rng), world().tickCount(),
      evolab::nominalBoneLength(kCell), yaw);
  if (seeded) {
    o.finalizeSpawn(evolab::kEntropyRate, rng);
  }
  evolab::initializeArticulatedSpawnPose(o, world(), kCell, kHeight, o.heading);
  return o;
}

// The authored gen-0 genome (gen0KiteGenome at the world's nominal side).
evolab::Genome authoredKite() { return evolab::gen0KiteGenome(evolab::nominalBoneLength(kCell)); }

// The authored kite's factory body (unjittered) at seed 42's spawn.
evolab::Organism factoryKite(std::uint64_t seed = 42) {
  return spawnGen0(seed, 0.0f, 0.0f, nullptr, false);
}

// A plan converted by the general conversion rule (D183), as a /3 file is (convertToProgramGenome;
// a plan that already holds a program keeps it, run as it is). Its placenta's feed is seated first,
// as a genome read off a body has it (extractGenome; the authored gen0KiteGenome leaves it unset).
// The conversion may re-express cells in the growth tree's frames, so the parts library is read
// from the converted genome, not the plan.
evolab::Genome converted(const evolab::Genome& plan) {
  evolab::Genome g = plan;
  evolab::seatPlacentaFeed(g);
  const evolab::ProgramConversion conv = evolab::convertToProgramGenome(g);
  INFO(conv.why);
  REQUIRE(conv.converted);
  REQUIRE(!g.program.empty());
  return g;
}

// The line of the `nth` instruction of `op` in a program (0 if none).
int lineOf(const b::Program& p, b::Op op, int nth = 0) {
  for (const b::Instruction& in : p) {
    if (in.op == op && nth-- == 0) {
      return in.line;
    }
  }
  return 0;
}

// The program from `line` on (line 4: gen-0 as if born, without the placenta's three).
b::Program fromLine(const b::Program& p, int line) {
  b::Program out;
  for (const b::Instruction& in : p) {
    if (in.line >= line) {
      out.push_back(in);
    }
  }
  return out;
}

// The parent each non-first locus hangs off in a genome's build tree, by kind, e.g. "A<M P<A C<M".
std::string treeText(const evolab::Genome& g) {
  std::string out;
  const auto letter = [&](std::uint32_t id) {
    const evolab::StemLocusSpec* l = evolab::genomeLocus(g, id);
    if (l == nullptr) {
      return std::string("-");
    }
    switch (l->type) {
      case NeuronType::Mouth: return std::string("M");
      case NeuronType::Actuator: return std::string("A");
      case NeuronType::Perceptor: return std::string("P");
      case NeuronType::Computer: return std::string("C");
      default: return std::string("?");
    }
  };
  for (const evolab::BuildTreeEdge& e : evolab::genomeBuildTree(g)) {
    if (e.parentId != 0) {
      out += letter(e.locusId) + "<" + letter(e.parentId) + " ";
    }
  }
  return out;
}

const evolab::SkeletonNode* cellOfKind(const evolab::Organism& o, NeuronType kind) {
  for (const evolab::SkeletonNode& n : o.nodes) {
    if (n.alive && n.neuron == kind) {
      return &n;
    }
  }
  return nullptr;
}

// The program-built kite: a fresh mouth (the spawned kite's mouth recipe, at its place, socket 0
// along the body's forward, as gen-0's mouth counts) and the plan's converted program from line 4
// run on it, recipes from the plan.
struct Built {
  evolab::Organism body;
  b::PartsLibrary library;
  b::Program program;    // the plan's whole program (lines 1..)
  int waitLine = 0;      // the launch loop's LABEL wait
  int birthLine = 0;     // BIRTH
  std::unique_ptr<b::BuildMachine> machine;
  int stepsToWait = -1;  // steps (= executed instructions) until the head stands on LABEL wait

  // `endow`: the gen-0 path books its structure as endowment (BuildMachine::endowAsIfBorn).
  Built(const evolab::Organism& ref, const evolab::Genome& plan, b::WireRoom room,
        bool endow = false) {
    const evolab::Genome g4 = converted(plan);
    library = b::partsLibraryFromGenome(g4);
    program = g4.program;
    waitLine = lineOf(program, b::Op::Label, 0);
    birthLine = lineOf(program, b::Op::Birth);
    REQUIRE(waitLine > 4);
    REQUIRE(birthLine > waitLine);
    const int mouthRecipe = library.cellRecipe("mouth");
    REQUIRE(mouthRecipe >= 0);
    const evolab::SkeletonNode* refMouth = cellOfKind(ref, NeuronType::Mouth);
    REQUIRE(refMouth != nullptr);
    body.id = 2;
    body.alive = true;
    body.handedness = plan.organism.handedness;
    body.linkFrameYaw = ref.linkFrameYaw;
    body.heading = ref.linkFrameYaw;
    body.fruiting = plan.fruiting;
    const evolab::StemLocusSpec* locus =
        evolab::genomeLocus(g4, library.cells[static_cast<std::size_t>(mouthRecipe)].locusId);
    REQUIRE(locus != nullptr);
    evolab::SkeletonNode mouth = evolab::buildCell(g4, *locus, 1);
    evolab::setCellSocketFrame(
        mouth, evolab::SocketFrame{0.0f, plan.organism.handedness, evolab::socketCount(mouth)});
    mouth.worldX = refMouth->worldX;
    mouth.worldZ = refMouth->worldZ;
    mouth.worldY = refMouth->worldY;
    mouth.plan = library.genome;
    body.nodes.push_back(mouth);
    body.rootNodeId = 1;
    machine = std::make_unique<b::BuildMachine>(body, library, fromLine(program, 4), 1u,
                                                mouthRecipe, 0);
    machine->setWireRoom(room);
    // D206 (axons grow over ticks): this body never ticks, so it is built with growth complete
    // (each cell at its planned length, each WIRE grown at once), as gen-0 is built as if born.
    machine->setGrowthComplete(true);
    if (endow) {
      machine->endowAsIfBorn(evolab::kEntropyRate);
    }
    for (int step = 0; step < 1000 && machine->nextLine() != waitLine; ++step) {
      REQUIRE(machine->step() == b::StepOutcome::Executed);
    }
    REQUIRE(machine->nextLine() == waitLine);
    stepsToWait = machine->executed();
  }
};

using AxonKey = std::tuple<int, int, int, int>;  // from kind, from socket, to kind, to socket

std::map<AxonKey, std::vector<float>> axonSet(const evolab::Organism& o, int* loose) {
  std::map<AxonKey, std::vector<float>> out;
  *loose = 0;
  for (const evolab::NeuralAxon& a : o.neuralAxons) {
    const evolab::SkeletonNode* s = o.findNode(a.srcNodeId);
    const evolab::SkeletonNode* d = o.findNode(a.dstNodeId);
    if (a.uncappedNodeId != 0 || s == nullptr || d == nullptr) {
      ++*loose;
      continue;
    }
    out[{static_cast<int>(s->neuron), a.srcSocket, static_cast<int>(d->neuron), a.dstSocket}]
        .push_back(a.boneRestLength);
  }
  return out;
}

std::string keyText(const AxonKey& k) {
  std::ostringstream s;
  s << "(" << std::get<0>(k) << ":" << std::get<1>(k) << " -> " << std::get<2>(k) << ":"
    << std::get<3>(k) << ")";
  return s.str();
}

// The largest deviations the last compareKites saw (reported, not asserted).
struct Deviation {
  float position = 0.0f;
  float length = 0.0f;
  float turn = 0.0f;
};
Deviation gDeviation;

// Every difference between the spawned and the built kite (empty: they match).
std::vector<std::string> compareKites(const evolab::Organism& ref, const evolab::Organism& built) {
  std::vector<std::string> diff;
  gDeviation = {};
  const auto say = [&](const std::string& s) { diff.push_back(s); };
  if (ref.nodes.size() != built.nodes.size()) {
    say("cell count " + std::to_string(ref.nodes.size()) + " vs " +
        std::to_string(built.nodes.size()));
  }
  if (ref.handedness != built.handedness) {
    say("organism handedness differs");
  }
  for (NeuronType kind : {NeuronType::Mouth, NeuronType::Actuator, NeuronType::Perceptor,
                          NeuronType::Computer}) {
    const evolab::SkeletonNode* r = cellOfKind(ref, kind);
    const evolab::SkeletonNode* c = cellOfKind(built, kind);
    const std::string name = std::to_string(static_cast<int>(kind));
    if (r == nullptr || c == nullptr) {
      say("kind " + name + " missing");
      continue;
    }
    const float dx = r->worldX - c->worldX;
    const float dz = r->worldZ - c->worldZ;
    gDeviation.position = std::max({gDeviation.position, std::fabs(dx), std::fabs(dz)});
    gDeviation.turn = std::max(gDeviation.turn,
                               std::fabs(normalizeAngle(r->socketFrameTurn - c->socketFrameTurn)));
    if (std::fabs(dx) > kPosTol || std::fabs(dz) > kPosTol) {
      std::ostringstream s;
      s << "kind " << name << " position (" << r->worldX << ", " << r->worldZ << ") vs ("
        << c->worldX << ", " << c->worldZ << ")";
      say(s.str());
    }
    if (r->socketTypes != c->socketTypes) {
      say("kind " + name + " socket types differ (counts " +
          std::to_string(r->socketTypes.size()) + " vs " + std::to_string(c->socketTypes.size()) +
          ")");
    }
    if (r->socketHand != c->socketHand) {
      say("kind " + name + " hand differs");
    }
    if (std::fabs(normalizeAngle(r->socketFrameTurn - c->socketFrameTurn)) > kTurnTol) {
      std::ostringstream s;
      s << "kind " << name << " frame turn " << r->socketFrameTurn << " vs " << c->socketFrameTurn;
      say(s.str());
    }
  }
  int refLoose = 0;
  int builtLoose = 0;
  const auto ra = axonSet(ref, &refLoose);
  const auto ca = axonSet(built, &builtLoose);
  if (refLoose != builtLoose) {
    say("loose axons " + std::to_string(refLoose) + " vs " + std::to_string(builtLoose));
  }
  for (const auto& [key, lengths] : ra) {
    const auto it = ca.find(key);
    if (it == ca.end()) {
      say("axon " + keyText(key) + " only in the spawned kite");
      continue;
    }
    if (it->second.size() != lengths.size()) {
      say("axon " + keyText(key) + " multiplicity differs");
      continue;
    }
    for (std::size_t i = 0; i < lengths.size(); ++i) {
      gDeviation.length = std::max(gDeviation.length, std::fabs(lengths[i] - it->second[i]));
      if (std::fabs(lengths[i] - it->second[i]) > kLenTol) {
        std::ostringstream s;
        s << "axon " << keyText(key) << " bone " << lengths[i] << " vs " << it->second[i];
        say(s.str());
      }
    }
  }
  for (const auto& [key, lengths] : ca) {
    if (ra.find(key) == ra.end()) {
      say("axon " + keyText(key) + " only in the built kite");
    }
  }
  return diff;
}

// The fixture's forced fill: each cell `full` says has its signal's fill bit on (the others off),
// and every cell's signal is delivered along its outbound axons as emitSignals delivers it
// (writeAxonSignal; no faults: a forced signal). Only cells in `only` (empty: all) are touched.
template <typename Full>
void forceFill(evolab::Organism& body, Full full, const std::vector<std::uint32_t>& only = {}) {
  constexpr std::uint8_t kFill = 1u << static_cast<int>(SenseBit::Fill);
  for (evolab::SkeletonNode& n : body.nodes) {
    if (!only.empty() && std::find(only.begin(), only.end(), n.id) == only.end()) {
      continue;
    }
    const std::uint8_t bits = n.lastEmitted.onBits();
    n.lastEmitted = evolab::OwnSignal::fromBits(full(n) ? static_cast<std::uint8_t>(bits | kFill)
                                                        : static_cast<std::uint8_t>(bits & ~kFill));
    for (evolab::NeuralAxon& a : body.neuralAxons) {
      if (a.srcNodeId == n.id && a.uncappedNodeId == 0) {
        evolab::writeAxonSignal(a, evolab::packForAxon(n.lastEmitted, a.layout), 1);
      }
    }
  }
}

struct Case {
  std::uint64_t seed;
  bool fixedHeading;
  float heading;
};
const Case kCases[] = {
    {42, false, 0.0f},
    {7, false, 0.0f},
    {2026, false, 0.0f},
    {42, true, 2.6f},  // seed 42's draws, facing nearly backwards (Q12's folded case)
};

}  // namespace

TEST_CASE("build 1: executing the plan's converted program from line 4 builds exactly today's "
          "gen-0 kite",
          "[build-program][part][gate1]") {
  const auto report = [](const char* what, const Case& c, const evolab::Organism& ref,
                         const Built& built, const std::vector<std::string>& diff) {
    std::cout << "[build 1] " << what << " seed " << c.seed << " heading " << ref.linkFrameYaw
              << ": " << built.body.nodes.size() << " cells, " << built.body.neuralAxons.size()
              << " axons, " << built.stepsToWait << " steps to the wait (line " << built.waitLine
              << "), " << diff.size()
              << " differences (largest deviation: position " << gDeviation.position << ", bone "
              << gDeviation.length << ", frame " << gDeviation.turn << ")\n";
    for (const std::string& d : diff) {
      std::cout << "  " << d << "\n";
    }
  };
  const auto checkBuilt = [](const Built& built, const std::vector<std::string>& diff) {
    CHECK(diff.empty());
    CHECK(built.body.nodes.size() == 4);
    CHECK(built.body.neuralAxons.size() == 12);
    // Every built axon is a held muscle bone, as every kite axon is (D79, D90).
    for (const evolab::NeuralAxon& a : built.body.neuralAxons) {
      CHECK(a.boneMuscle);
      CHECK(a.uncappedNodeId == 0u);
    }
    CHECK(built.machine->fizzled() == 0);
    // Unrolled (D179): one step per instruction from line 4 to the wait, no loop or jump before it.
    // Was: 151 (the looped kite program, deleted by D183).
    CHECK(built.stepsToWait == built.waitLine - 4);
    for (const b::Instruction& in : built.program) {
      if (in.line < built.waitLine) {
        CHECK(in.op != b::Op::Loop);
        CHECK(in.op != b::Op::Jmp);
        CHECK(in.op != b::Op::JmpIf);
      }
    }
  };
  const evolab::Genome authored = authoredKite();
  for (const Case& c : kCases) {
    const float* heading = c.fixedHeading ? &c.heading : nullptr;
    // (a) The authored genome (gen0KiteGenome) as the parts library, against its factory body
    // (assembleOrganismFromGenome, unjittered) at the spawn's place and heading.
    {
      const evolab::Organism ref = spawnGen0(c.seed, 0.0f, 0.0f, heading, false);
      Built built(ref, authored, b::WireRoom::SharePair);
      const std::vector<std::string> diff = compareKites(ref, built.body);
      report("authored", c, ref, built, diff);
      checkBuilt(built, diff);
    }
    // (b) The world's spawn (seeds and length jitter, finalizeSpawn), its carried plan converted by
    // the general rule as the parts library and the program (D183: the conversion re-expresses the
    // plan in its growth tree's frames, A, P and C off M. Was: the test re-expressed it,
    // inKiteFrames, and ran the kite program).
    {
      const evolab::Organism ref = spawnGen0(c.seed, 0.0f, 0.0f, heading, true);
      REQUIRE(ref.nodes.front().plan != nullptr);
      const evolab::Genome& plan = *ref.nodes.front().plan;
      Built built(ref, plan, b::WireRoom::SharePair);
      const std::vector<std::string> diff = compareKites(ref, built.body);
      report("spawned", c, ref, built, diff);
      std::cout << "  carried plan's build tree: " << treeText(plan) << "\n";
      checkBuilt(built, diff);
    }
  }
}

TEST_CASE("build 2: under D99 as built (Strict) the reverse wires stay loose",
          "[build-program][part][gate1]") {
  // Records the conflict for Paul: the D99 ray cast bonds only at an EMPTY facing junction, so a
  // wire whose facing junction already holds its pair's forward axon stays loose at the surface.
  // The converted program (D183, D203) builds each cell, then wires it: A, then A->M (loose: M's
  // socket to A holds M->A); P, then P->M (loose), P->A (bonds: A's socket to P is still empty),
  // A->P (loose); C, then C->M (loose), C->A and C->P (bond), A->C and P->C (loose). 3 grown + 3
  // wired bonds, 6 loose. (Was, before D203, all GROWs then the WIREs in genome order: A->P, A->C
  // and P->C bonded; before that, the kite program wiring C, A, P: C->A, C->P and A->P.)
  const evolab::Organism ref = factoryKite();
  Built built(ref, authoredKite(), b::WireRoom::Strict);
  int loose = 0;
  const auto set = axonSet(built.body, &loose);
  std::size_t capped = 0;
  for (const auto& [key, lengths] : set) {
    capped += lengths.size();
  }
  std::cout << "[build 2] Strict: " << capped << " bonded, " << loose << " loose\n";
  CHECK(capped == 6);
  CHECK(loose == 6);
  const auto has = [&](NeuronType from, NeuronType to) {
    for (const auto& [key, lengths] : set) {
      if (std::get<0>(key) == static_cast<int>(from) && std::get<2>(key) == static_cast<int>(to)) {
        return true;
      }
    }
    return false;
  };
  CHECK(has(NeuronType::Perceptor, NeuronType::Actuator));
  CHECK(has(NeuronType::Computer, NeuronType::Actuator));
  CHECK(has(NeuronType::Computer, NeuronType::Perceptor));
  CHECK_FALSE(has(NeuronType::Actuator, NeuronType::Mouth));
  CHECK_FALSE(has(NeuronType::Perceptor, NeuronType::Mouth));
  CHECK_FALSE(has(NeuronType::Actuator, NeuronType::Perceptor));
  CHECK_FALSE(has(NeuronType::Computer, NeuronType::Mouth));
  CHECK_FALSE(has(NeuronType::Actuator, NeuronType::Computer));
  CHECK_FALSE(has(NeuronType::Perceptor, NeuronType::Computer));
  CHECK(compareKites(ref, built.body).size() > 0);
}

TEST_CASE("build 3: one instruction per step; the gen-0 build reaches the wait loop in one step "
          "per instruction",
          "[build-program][part][gate1]") {
  // D183: the converted program is unrolled (D179): every step from line 4 to the wait executes
  // the next line. Was: 151 steps (the looped kite program: LOOP 3 x LOOP 8 of IS, HAS, DO, PTR).
  const evolab::Organism ref = factoryKite();
  Built built(ref, authoredKite(), b::WireRoom::SharePair);
  CHECK(built.stepsToWait == built.waitLine - 4);
  // Pace: each step() executes exactly one instruction.
  Built again(ref, authoredKite(), b::WireRoom::SharePair);
  const int before = again.machine->executed();
  REQUIRE(again.machine->step() == b::StepOutcome::Executed);
  CHECK(again.machine->executed() == before + 1);
  std::cout << "[build 3] gen-0 build: " << built.stepsToWait
            << " executed instructions (one a step) from line 4 to the wait (line "
            << built.waitLine << "); program " << fromLine(built.program, 4).size()
            << " instructions from line 4, " << built.program.size() << " in all\n";
}

TEST_CASE("build 4: the wait loop reaches BIRTH only when M and what it receives are full",
          "[build-program][part][gate1]") {
  // The launch (Paul 2026-12-04; D183: written by the general rule, a seed): the head stays on M,
  // the first cell: IF BIT fill on M, then AND RX fill on each of M's sockets that holds an inbound
  // axon (from C, A and P), the pointer back on the first, JMP? born, JMP wait. Gen-0 path: BIRTH
  // only records and stops.
  const evolab::Organism ref = factoryKite();
  {
    Built built(ref, authoredKite(), b::WireRoom::SharePair);
    // The launch reads M's three inbound sockets (C, A, P), one RX each.
    int rxs = 0;
    for (const b::Instruction& in : built.program) {
      rxs += in.op == b::Op::Rx ? 1 : 0;
    }
    CHECK(rxs == 3);
    const evolab::SkeletonNode* M = cellOfKind(built.body, NeuronType::Mouth);
    std::vector<int> inbound;
    for (const evolab::NeuralAxon& a : built.body.neuralAxons) {
      if (a.dstNodeId == M->id && a.uncappedNodeId == 0) {
        inbound.push_back(a.dstSocket);
      }
    }
    std::sort(inbound.begin(), inbound.end());
    inbound.erase(std::unique(inbound.begin(), inbound.end()), inbound.end());
    CHECK(inbound.size() == 3);
    // The head waits on M, its pointer on the first inbound socket.
    CHECK(built.machine->head().cursor == M->id);
    CHECK(static_cast<int>(built.machine->head().pointer) == inbound.front());
  }
  {
    Built built(ref, authoredKite(), b::WireRoom::SharePair);
    forceFill(built.body, [](const evolab::SkeletonNode&) { return true; });
    const int start = built.machine->executed();
    for (int i = 0; i < 1000 && !built.machine->halted(); ++i) {
      built.machine->step();
    }
    CHECK(built.machine->birthReached());
    // LABEL, IF BIT, 3 x AND RX, 2 PTRs between them and 1 back, JMP?, BIRTH. Was 15 (the looped
    // launch: LABEL, PTR, IF, LOOP, 3 x (RX, PTR, }), JMP?, BIRTH). D181 (2026-12-04): plus the
    // setters' block between LABEL born and BIRTH, straight-line (the authored kite: A's walk and
    // its SETs, 5; three drive SETs, counted 2026-12-05). D191 (2026-12-05): plus one SET
    // threshold[fill] on each of the four cells (their adult 32 against the gestation 16), and the
    // walks to P and C: 15 (7 SETs, 8 walking). D194 (2026-12-05): plus one SET ceiling on A, P
    // and C (their adult capacity against the gestation ceiling, the starting store), each where
    // the head already stands: 18 (was 15). D195 (2026-12-05): plus one SET ceiling on M (its
    // adult ceiling against its gestation ceiling, max(starting store, 64)), where the head stands:
    // 19 (was 18). D196 (2026-12-05): plus one drive SET per bud-site, vent and flagellum valve
    // whose adult level is not 0 (the gestation seed shuts them): three, on cells the head already
    // visits, no extra walking: 6 drive SETs (was 3), 22 (was 19).
    const int bornLine = lineOf(built.program, b::Op::Label, 1);
    REQUIRE(bornLine > built.waitLine);
    const int setters = built.birthLine - bornLine - 1;
    int thresholdSets = 0;
    int driveSets = 0;
    int ceilingSets = 0;
    for (const b::Instruction& in : built.program) {
      if (in.line <= bornLine || in.line >= built.birthLine || in.op != b::Op::Set) continue;
      (in.gene.kind == b::GeneKind::Threshold  ? thresholdSets
       : in.gene.kind == b::GeneKind::Ceiling ? ceilingSets
                                               : driveSets) += 1;
    }
    CHECK(thresholdSets == 4);
    CHECK(driveSets == 6);
    CHECK(ceilingSets == 4);
    CHECK(setters == 22);
    CHECK(built.machine->executed() - start == 10 + setters);
    std::cout << "[build 4] all full: BIRTH after " << built.machine->executed() - start
              << " instructions\n";
  }
  {
    // One look, not full: IF BIT, 3 x RX, 3 PTRs, JMP?, JMP = 9 instructions (was 14), and the
    // pointer is back on the socket the look started on.
    Built built(ref, authoredKite(), b::WireRoom::SharePair);
    const std::uint8_t onFirst = built.machine->head().pointer;
    const int bitLine = lineOf(built.program, b::Op::Bit);
    REQUIRE(bitLine == built.waitLine + 1);
    REQUIRE(built.machine->step() == b::StepOutcome::Executed);  // LABEL wait
    const int start = built.machine->executed();
    do {
      built.machine->step();
    } while (built.machine->nextLine() != bitLine);
    CHECK(built.machine->executed() - start == 9);
    CHECK(built.machine->head().pointer == onFirst);
    CHECK(built.machine->head().cursor == cellOfKind(built.body, NeuronType::Mouth)->id);
    std::cout << "[build 4] one look: " << built.machine->executed() - start
              << " instructions, pointer back on socket " << int(onFirst) << "\n";
  }
  for (NeuronType hungry : {NeuronType::Mouth, NeuronType::Actuator, NeuronType::Perceptor,
                            NeuronType::Computer}) {
    Built built(ref, authoredKite(), b::WireRoom::SharePair);
    forceFill(built.body, [&](const evolab::SkeletonNode& n) { return n.neuron != hungry; });
    const int start = built.machine->executed();
    while (built.machine->executed() - start < 1000 && !built.machine->halted()) {
      built.machine->step();
    }
    CHECK_FALSE(built.machine->birthReached());
    CHECK_FALSE(built.machine->halted());
    CHECK(built.machine->executed() - start == 1000);
  }
}

TEST_CASE("build 5: labels are Tierra templates: the complement, nearest, forward first",
          "[build-program][part][gate1]") {
  using b::findLabel;
  using b::jmp;
  using b::label;
  // JMP t lands on LABEL ~t.
  b::Program p = {label(0b0110), jmp(0b1001), label(0b1001)};
  CHECK(findLabel(p, 1, 0b1001) == 0);  // ~1001 = 0110: the LABEL behind, not the equal one
  // Nearest wins, whichever way.
  p = {label(0b0001), b::ptr(1), b::ptr(1), jmp(0b1110), b::ptr(1), label(0b0001)};
  CHECK(findLabel(p, 3, 0b1110) == 5);  // 2 ahead beats 3 behind
  p = {b::ptr(1), label(0b0001), jmp(0b1110), b::ptr(1), b::ptr(1), label(0b0001)};
  CHECK(findLabel(p, 2, 0b1110) == 1);  // 1 behind beats 3 ahead
  // At equal distance, forward first.
  p = {label(0b0001), jmp(0b1110), label(0b0001)};
  CHECK(findLabel(p, 1, 0b1110) == 2);
  // Only 4 bits count.
  CHECK(findLabel({label(0b0001), jmp(0b11110)}, 1, 0b11110) == 0);
  // None: -1, and the jump fizzles (the head goes on).
  p = {label(0b0011), jmp(0b0011), b::ptr(1)};
  CHECK(findLabel(p, 1, 0b0011) == -1);

  const evolab::Organism ref = factoryKite();
  Built built(ref, authoredKite(), b::WireRoom::SharePair);
  {
    b::BuildMachine m(built.body, built.library,
                      {jmp(0b0011), b::ptr(1), label(0b1100), b::ptr(2)}, 1u, -1, 0);
    m.step();  // JMP 0011 -> LABEL 1100: lands after it
    CHECK(m.head().pc == 3);
    m.step();
    CHECK(m.head().pointer == 2);
  }
  {
    b::BuildMachine m(built.body, built.library, {jmp(0b0101), b::ptr(1)}, 1u, -1, 0);
    m.step();
    CHECK(m.fizzled() == 1);
    CHECK(m.head().pc == 1);
    m.step();
    CHECK(m.head().pointer == 1);
  }
  {
    // JMP? jumps only on the flag.
    b::BuildMachine m(built.body, built.library,
                      {b::kind(TestMode::If, NeuronType::Computer), b::jmpIf(0b0011), b::ptr(1),
                       label(0b1100), b::ptr(2)},
                      1u, -1, 0);
    m.run(10);
    CHECK(m.head().pointer == 3);
  }
}

TEST_CASE("build 6: each operation on its own", "[build-program][part][gate1]") {
  const evolab::Organism ref = factoryKite();
  Built built(ref, authoredKite(), b::WireRoom::SharePair);
  evolab::Organism& body = built.body;
  const b::PartsLibrary& lib = built.library;
  const evolab::SkeletonNode* m = cellOfKind(body, NeuronType::Mouth);
  const evolab::SkeletonNode* cc = cellOfKind(body, NeuronType::Computer);
  const evolab::SkeletonNode* aa = cellOfKind(body, NeuronType::Actuator);
  REQUIRE(m != nullptr);
  REQUIRE(cc != nullptr);
  REQUIRE(aa != nullptr);
  const std::uint32_t M = m->id;
  const std::uint32_t C = cc->id;
  const std::uint32_t A = aa->id;
  const int mouthR = lib.cellRecipe("mouth");
  const int actuatorR = lib.cellRecipe("actuator");
  // M's sockets toward C, A, P, read off the built body (never pinned).
  const auto socketTo = [&](std::uint32_t from, std::uint32_t to) {
    const evolab::NeuralAxon* a = body.findNeuralAxon(from, to);
    REQUIRE(a != nullptr);
    return static_cast<int>(evolab::axonEndSocket(*a, from));
  };
  const int mToC = socketTo(M, C);
  const auto run = [&](b::Program p, std::uint32_t start, int recipe, int pointer) {
    auto machine = std::make_unique<b::BuildMachine>(body, lib, std::move(p), start, recipe,
                                                     static_cast<std::uint8_t>(pointer));
    machine->setWireRoom(b::WireRoom::SharePair);
    machine->run(1000);
    return machine;
  };

  SECTION("PTR wraps by the cursor cell's socket count") {
    CHECK(run({b::ptr(-1)}, M, mouthR, 0)->head().pointer == 7);
    CHECK(run({b::ptr(-1), b::ptr(9)}, M, mouthR, 0)->head().pointer == 0);
    // A cell of 5 sockets (D92): its own count.
    evolab::SkeletonNode* c = body.findNode(C);
    c->socketTypes.resize(5, SocketType::Vent);
    CHECK(run({b::ptr(3), b::ptr(3)}, C, -1, 0)->head().pointer == 1);
    CHECK(run({b::ptr(-6)}, C, -1, 0)->head().pointer == 4);
  }
  SECTION("TO and BACK step across bonds and arrive on the socket come in through") {
    auto to = run({b::to()}, M, mouthR, mToC);
    CHECK(to->head().cursor == C);
    CHECK(to->head().pointer == 0);
    auto back = run({b::to(), b::ptr(3), b::back()}, M, mouthR, mToC);
    CHECK(back->head().cursor == M);
    CHECK(back->head().pointer == mToC);
    CHECK(back->fizzled() == 0);
    // An empty socket (M's socket 0 holds nothing at gen-0): TO fizzles, the head stays.
    auto none = run({b::to()}, M, mouthR, 0);
    CHECK(none->fizzled() == 1);
    CHECK(none->head().cursor == M);
    CHECK(none->head().pointer == 0);
    // BACK from the first cell (nothing at its socket 0) fizzles.
    CHECK(run({b::back()}, M, mouthR, 3)->fizzled() == 1);
  }
  SECTION("IS with IF, AND, OR and NOT") {
    CHECK(run({b::is(TestMode::If, SocketType::Junction)}, M, mouthR, mToC)->head().flag);
    CHECK_FALSE(run({b::is(TestMode::If, SocketType::Vent)}, M, mouthR, mToC)->head().flag);
    CHECK(run({b::is(TestMode::If, SocketType::Vent, true)}, M, mouthR, mToC)->head().flag);
    CHECK_FALSE(run({b::is(TestMode::If, SocketType::Junction),
                     b::is(TestMode::And, SocketType::Vent)},
                    M, mouthR, mToC)
                    ->head()
                    .flag);
    CHECK(run({b::is(TestMode::If, SocketType::Vent), b::is(TestMode::Or, SocketType::Junction)},
              M, mouthR, mToC)
              ->head()
              .flag);
    CHECK_FALSE(run({b::is(TestMode::If, SocketType::Vent), b::is(TestMode::Or, SocketType::Vent)},
                    M, mouthR, mToC)
                    ->head()
                    .flag);
  }
  SECTION("HAS: a cell within reach along the pointer socket, bonded or not") {
    CHECK(run({b::has(TestMode::If)}, M, mouthR, mToC)->head().flag);
    CHECK_FALSE(run({b::has(TestMode::If)}, M, mouthR, 0)->head().flag);  // north: open water
    CHECK(run({b::has(TestMode::If, 0, true)}, M, mouthR, 0)->head().flag);
    // Not bonded: with M's and C's axons gone, C still lies along M's socket toward it.
    std::erase_if(body.neuralAxons, [&](const evolab::NeuralAxon& a) {
      return (a.srcNodeId == M && a.dstNodeId == C) || (a.srcNodeId == C && a.dstNodeId == M);
    });
    body.kinematicsSkeletonScratchValid_ = false;
    CHECK(run({b::kind(TestMode::If, NeuronType::Mouth), b::has(TestMode::And)}, M, mouthR, mToC)
              ->head()
              .flag);
  }
  SECTION("KIND and BIT") {
    CHECK(run({b::kind(TestMode::If, NeuronType::Mouth)}, M, mouthR, 0)->head().flag);
    CHECK_FALSE(run({b::kind(TestMode::If, NeuronType::Computer)}, M, mouthR, 0)->head().flag);
    body.findNode(M)->lastEmitted = evolab::OwnSignal::fromBits(0b000001);  // fill on, taste off
    CHECK(run({b::bit(TestMode::If, SenseBit::Fill)}, M, mouthR, 0)->head().flag);
    CHECK_FALSE(run({b::bit(TestMode::If, SenseBit::Taste)}, M, mouthR, 0)->head().flag);
    CHECK(run({b::bit(TestMode::If, SenseBit::Taste, true)}, M, mouthR, 0)->head().flag);
    CHECK_FALSE(
        run({b::bit(TestMode::If, SenseBit::Fill), b::bit(TestMode::And, SenseBit::Taste)}, M,
            mouthR, 0)
            ->head()
            .flag);
    CHECK(run({b::bit(TestMode::If, SenseBit::Taste), b::bit(TestMode::Or, SenseBit::Fill)}, M,
              mouthR, 0)
              ->head()
              .flag);
    CHECK(run({b::kind(TestMode::If, NeuronType::Mouth), b::bit(TestMode::And, SenseBit::Fill)}, M,
              mouthR, 0)
              ->head()
              .flag);
  }
  SECTION("GE reads the cursor cell's genes") {
    const b::GenePath fill{b::GeneKind::Threshold, 0, static_cast<int>(SenseBit::Fill)};
    // M as built holds its recipe's fill threshold: the gestation value (D191, 16; was the seed,
    // 32, before D191 gave the recipes a lenient fill threshold).
    const float seed = static_cast<float>(evolab::gestationFillThreshold());
    REQUIRE(static_cast<float>(
                body.findNode(M)->senseThresholds[evolab::senseThresholdSlot(SenseBit::Fill)]) ==
            seed);
    CHECK(run({b::ge(TestMode::If, fill, seed)}, M, mouthR, 0)->head().flag);
    CHECK_FALSE(run({b::ge(TestMode::If, fill, seed + 1.0f)}, M, mouthR, 0)->head().flag);
    CHECK(run({b::ge(TestMode::If, fill, seed + 1.0f, true)}, M, mouthR, 0)->head().flag);
    const b::GenePath length{b::GeneKind::Length, 0, 0};
    CHECK(run({b::ge(TestMode::If, length, 1.0f)}, M, mouthR, mToC)->head().flag);
    // No length planned at socket 0: the test is false (nothing to read).
    CHECK_FALSE(run({b::ge(TestMode::If, length, 0.0f)}, M, mouthR, 0)->head().flag);
  }
  SECTION("SET and ADD change the cell as built, reflecting at the bounds (D64)") {
    const b::GenePath type{b::GeneKind::Type, 0, 0};
    const b::GenePath length{b::GeneKind::Length, 0, 0};
    const b::GenePath drive{b::GeneKind::Drive, 0, 0};
    const b::GenePath fill{b::GeneKind::Threshold, 0, static_cast<int>(SenseBit::Fill)};
    const evolab::SocketTypes planTypes =
        evolab::genomeLocusGenes(*lib.genome, lib.cells[static_cast<std::size_t>(mouthR)].locusId)
            ->socketTypes;
    // type: 0..3. Junction (0) + 5 -> 5 reflects at 3 -> 1 (vent). SET 4 -> 2 (bud site).
    run({b::add(type, 5.0f)}, M, mouthR, mToC);
    CHECK(body.findNode(M)->socketTypes[static_cast<std::size_t>(mToC)] == SocketType::Vent);
    run({b::set(type, 4.0f)}, M, mouthR, mToC);
    CHECK(body.findNode(M)->socketTypes[static_cast<std::size_t>(mToC)] == SocketType::BudSite);
    run({b::set(type, -1.0f)}, M, mouthR, mToC);
    CHECK(body.findNode(M)->socketTypes[static_cast<std::size_t>(mToC)] == SocketType::Vent);
    // The plan is not changed (D54).
    CHECK(evolab::genomeLocusGenes(*lib.genome, lib.cells[static_cast<std::size_t>(mouthR)].locusId)
              ->socketTypes == planTypes);
    // length: >= 0, reflected at 0 (no upper bound).
    {
      auto machine = run({b::add(length, -10.0f)}, M, mouthR, mToC);
      const float planned = lib.cells[static_cast<std::size_t>(mouthR)]
                                .plannedLengths[static_cast<std::size_t>(mToC)];
      CHECK((*machine->plannedLengths(M))[static_cast<std::size_t>(mToC)] ==
            Catch::Approx(10.0f - planned));
      auto more = run({b::add(length, 0.1f), b::add(length, 0.1f)}, M, mouthR, mToC);
      CHECK((*more->plannedLengths(M))[static_cast<std::size_t>(mToC)] ==
            Catch::Approx(planned + 0.2f));
      // A length that was never planned cannot be stepped (nothing to read): fizzles.
      CHECK(run({b::add(length, 0.1f)}, M, mouthR, 0)->fizzled() == 1);
    }
    // drive: 0..63 on the actuator's top template. SET 70 -> 56; ADD -5 from 2 -> 3.
    {
      const evolab::SkeletonNode* a = body.findNode(A);
      REQUIRE(!a->energyRegister.templates.empty());
      run({b::set(drive, 70.0f)}, A, actuatorR, 0);
      CHECK(body.findNode(A)->energyRegister.templates[0].drive[0] == 56);
      run({b::set(drive, 2.0f), b::add(drive, -5.0f)}, A, actuatorR, 0);
      CHECK(body.findNode(A)->energyRegister.templates[0].drive[0] == 3);
    }
    // threshold: 0..63. As built + 60 reflects at 63 (D191: M holds the gestation 16, so the
    // step is 60; was the seed 32 + 40).
    {
      const int held = body.findNode(M)->senseThresholds[evolab::senseThresholdSlot(SenseBit::Fill)];
      REQUIRE(held + 60 > 63);
      run({b::add(fill, 60.0f)}, M, mouthR, 0);
      CHECK(body.findNode(M)->senseThresholds[evolab::senseThresholdSlot(SenseBit::Fill)] ==
            63 - (held + 60 - 63));
      // Touch has no threshold: fizzles.
      const b::GenePath touch{b::GeneKind::Threshold, 0, static_cast<int>(SenseBit::Touch)};
      CHECK(run({b::set(touch, 1.0f)}, M, mouthR, 0)->fizzled() == 1);
    }
    // The settable genes, listed (D194: the store ceiling is the fifth).
    CHECK(b::settableGenes().size() == 5);
  }
  SECTION("LOOP n runs its block n times; LOOP 0 skips it; loops nest") {
    auto three = run({b::loop(3), b::ptr(1), b::loopEnd()}, M, mouthR, 0);
    CHECK(three->head().pointer == 3);
    CHECK(three->executed() == 1 + 3 * 2);
    CHECK(run({b::loop(0), b::ptr(1), b::loopEnd(), b::ptr(2)}, M, mouthR, 0)->head().pointer ==
          2);
    CHECK(run({b::loop(2), b::loop(3), b::ptr(1), b::loopEnd(), b::loopEnd()}, M, mouthR, 0)
              ->head()
              .pointer == 6);
    CHECK(three->head().loopMarks.empty());
  }
  SECTION("DO runs the next instruction only when the flag is set") {
    auto off = run({b::kind(TestMode::If, NeuronType::Computer), b::doNext(), b::ptr(1), b::ptr(2)},
                   M, mouthR, 0);
    CHECK(off->head().pointer == 2);
    CHECK(off->executed() == 3);
    auto on = run({b::kind(TestMode::If, NeuronType::Mouth), b::doNext(), b::ptr(1), b::ptr(2)}, M,
                  mouthR, 0);
    CHECK(on->head().pointer == 3);
    CHECK(on->executed() == 4);
  }
  SECTION("GROW fizzles on a held socket or where no length is planned") {
    const std::size_t cells = body.nodes.size();
    CHECK(run({b::grow(lib.cellRecipe("computer"), 0)}, M, mouthR, mToC)->fizzled() == 1);
    CHECK(run({b::grow(lib.cellRecipe("computer"), 0)}, M, mouthR, 1)->fizzled() == 1);
    CHECK(run({b::grow(lib.cellRecipe("placenta"), 0)}, M, mouthR, 1)->fizzled() == 1);
    CHECK(body.nodes.size() == cells);
  }
  SECTION("D206: WIRE starts a growth cone: a loose axon of length 0 at its socket, its reach the "
          "recipe's") {
    // Was (D99, until D206): a loose axon of the recipe's full reach, grown at once. Now it grows
    // in the push, paid by this cell (AxonGrowth.hpp; grow 10 to grow 12 in test_axon_growth.cpp).
    const std::size_t axons = body.neuralAxons.size();
    auto w = run({b::wire(0)}, M, mouthR, 0);
    CHECK(w->fizzled() == 0);
    REQUIRE(body.neuralAxons.size() == axons + 1);
    const evolab::NeuralAxon& cone = body.neuralAxons.back();
    CHECK(cone.uncappedNodeId != 0u);
    CHECK(cone.srcSocket == 0);
    CHECK(cone.boneRestLength == 0.0f);
    CHECK(cone.boneReach == lib.axons[0].genes.boneRestLength);
    CHECK(cone.boneMuscle == lib.axons[0].genes.boneMuscle);  // kept for the bond it may make
    CHECK(cone.structuralMass == 0u);
    CHECK(evolab::axonGrowing(cone));
    CHECK(evolab::axonHasFreeTip(body, cone));
  }
  SECTION("WIRE built with growth complete into open water leaves a loose axon of the recipe's "
          "reach") {
    const std::size_t axons = body.neuralAxons.size();
    b::BuildMachine w(body, lib, {b::wire(0)}, M, mouthR, 0);
    w.setGrowthComplete(true);
    w.run(1000);
    CHECK(w.fizzled() == 0);
    REQUIRE(body.neuralAxons.size() == axons + 1);
    const evolab::NeuralAxon& loose = body.neuralAxons.back();
    CHECK(loose.uncappedNodeId != 0u);
    CHECK(loose.srcSocket == 0);
    CHECK(loose.boneRestLength == Catch::Approx(lib.axons[0].genes.boneRestLength));
    CHECK_FALSE(loose.boneMuscle);
  }
  SECTION("D206: built with growth complete, a WIRE that touches a cell bonds at its full reach; "
          "its reach stays its gene") {
    // Recipe 0 ("kite", the M->A diagonal's gene) reaches further than M's side to C: grown out of
    // M's socket toward C it touches C's edge first and bonds into the junction the M-C pair holds
    // (D174). Grown to completion (D206 ruling 6) its rest length is its reach. (Was, D205: the
    // span M to C; a bond grown in the world takes the span at contact and grows on, grow 12.)
    const float reach = lib.axons[0].genes.boneRestLength;
    const evolab::SkeletonNode* mc = body.findNode(M);
    const evolab::SkeletonNode* ccell = body.findNode(C);
    const float span = std::hypot(ccell->worldX - mc->worldX, ccell->worldZ - mc->worldZ);
    REQUIRE(reach > span);
    const std::size_t axons = body.neuralAxons.size();
    b::BuildMachine w(body, lib, {b::wire(0)}, M, mouthR, static_cast<std::uint8_t>(mToC));
    w.setWireRoom(b::WireRoom::SharePair);
    w.setGrowthComplete(true);
    w.run(1000);
    CHECK(w.fizzled() == 0);
    REQUIRE(body.neuralAxons.size() == axons + 1);
    const evolab::NeuralAxon& bond = body.neuralAxons.back();
    CHECK(bond.dstNodeId == C);
    CHECK(bond.uncappedNodeId == 0u);
    CHECK(bond.boneRestLength == reach);
    CHECK(bond.boneReach == reach);
    CHECK_FALSE(evolab::axonGrowing(bond));
    // Read back, the axon's gene is its reach (the body still reads back as its plan).
    const evolab::Genome read = evolab::extractGenome(body);
    bool found = false;
    for (const evolab::AxonGenes& g : read.axons) {
      if (g.srcLocusId == M && g.dstLocusId == C && g.boneRestLength == reach) {
        found = true;
      }
    }
    CHECK(found);
  }
  SECTION("BIRTH stops the head") {
    auto bth = run({b::birth(), b::ptr(1)}, M, mouthR, 0);
    CHECK(bth->birthReached());
    CHECK(bth->halted());
    CHECK(bth->head().pointer == 0);
    CHECK(bth->step() == b::StepOutcome::Halted);
  }
  SECTION("the instruction price, and an instruction the payer cannot afford waits") {
    CHECK(b::BuildMachine::instructionPrice(evolab::kEntropyRate) ==
          Catch::Approx(evolab::kEntropyRate * evolab::kStemCellBasalCostPerTick));
    CHECK(b::BuildMachine::instructionPrice(evolab::kEntropyRate) == Catch::Approx(0.03f));
    // M is the payer, its store empty (a program-built cell with no payer is built empty): PTR's
    // ceiling (the instruction price rounded up) is 1 unit, so it waits until M holds it.
    evolab::SkeletonNode* payer = body.findNode(M);
    payer->store.clear();
    b::BuildMachine machine(body, lib, {b::ptr(1)}, M, mouthR, 0);
    machine.payFrom(M, evolab::kEntropyRate, evolab::Rng(5));
    CHECK(machine.costMode() == b::CostMode::Pay);
    CHECK(machine.step() == b::StepOutcome::Waited);
    CHECK(machine.lastBill().waited);
    CHECK(machine.lastBill().ceiling == 1u);
    CHECK(machine.step() == b::StepOutcome::Waited);
    CHECK(machine.executed() == 0);
    CHECK(machine.head().pointer == 0);
    CHECK(machine.totals().waits == 2);
    body.findNode(M)->store.push_back(evolab::kNeuronConfidenceNeutral);
    CHECK(machine.step() == b::StepOutcome::Executed);
    CHECK(machine.head().pointer == 1);
    CHECK(machine.lastBill().paid == machine.lastBill().entropy);
    CHECK(machine.lastBill().paid + body.findNode(M)->store.size() == 1u);
  }
}

TEST_CASE("build 7: the placenta path: lines 1-3 grow M off the placenta's feed socket",
          "[build-program][part][gate1]") {
  // A gen-0 kite with a bud started at its computer's bud site (the test-only forced start, exact
  // copy): its placenta. Lines 1-3 from the placenta (pointer on its cord, socket 0).
  const evolab::Organism ref = spawnGen0(42, 0.0f, 0.0f);
  evolab::Organism parent = ref;
  evolab::Rng rng(3);
  evolab::ParthenogenesisPassOptions options;
  options.forceBudStart = true;
  options.copyRates = evolab::GenomeCopyRates{0.0f, 0.0f};
  REQUIRE(evolab::initiateBud(parent, parent.computerNodeId, kCell, 0, evolab::kEntropyRate, rng,
                              options));
  const evolab::BudState& bud = parent.buds.front();
  const std::uint32_t placentaId = bud.placentaNodeId;
  const evolab::Genome g4 = converted(bud.genome);
  b::PartsLibrary lib = b::partsLibraryFromGenome(g4);
  const int placentaR = lib.cellRecipe("placenta");
  REQUIRE(placentaR >= 0);
  const std::size_t axonsBefore = parent.neuralAxons.size();
  b::BuildMachine machine(parent, lib, g4.program, placentaId, placentaR, 0);
  for (int i = 0; i < 2; ++i) {
    REQUIRE(machine.step() == b::StepOutcome::Executed);
  }
  // D211 (a reading for reports): the GROW just executed names the cell and the axon it built.
  CHECK(machine.lastPc() == 1);
  CHECK(machine.lastCell() == parent.nodes.back().id);
  CHECK(machine.lastAxon() == parent.neuralAxons.back().id);
  CHECK(machine.state().lastCell == machine.lastCell());
  CHECK(machine.state().lastAxon == machine.lastAxon());
  REQUIRE(machine.step() == b::StepOutcome::Executed);
  CHECK(machine.lastCell() == 0u);  // a TO builds nothing
  CHECK(machine.lastAxon() == 0u);
  CHECK(machine.fizzled() == 0);
  CHECK(machine.nextLine() == 4);
  const evolab::SkeletonNode* mouth = parent.findNode(machine.head().cursor);
  REQUIRE(mouth != nullptr);
  CHECK(mouth->neuron == NeuronType::Mouth);
  CHECK(machine.head().pointer == 0);
  // One feed axon, placenta -> M, from the placenta's socket 4 into M's socket 0.
  REQUIRE(parent.neuralAxons.size() == axonsBefore + 1);
  const evolab::NeuralAxon& feed = parent.neuralAxons.back();
  CHECK(feed.srcNodeId == placentaId);
  CHECK(feed.dstNodeId == mouth->id);
  CHECK(feed.srcSocket == 4);
  CHECK(feed.dstSocket == 0);
  CHECK(bud.placentaFeedSocket == 4);
  // M sits touching the placenta (D206: centre distance two cell collider radii; was one feed
  // length) along the placenta's socket 4, its feed bone that short and growing to the feed
  // length (its reach), unpaid; its socket 0 faces the placenta.
  const evolab::SkeletonNode* placenta = parent.findNode(placentaId);
  const float out = evolab::frameTurnToWorldDirection(
      parent, placentaId, evolab::socketLinkTurn(evolab::cellSocketFrame(*placenta), 4));
  const float length = 2.0f * evolab::cellColliderRadius(kCell);
  CHECK(feed.boneRestLength == length);
  CHECK(feed.boneReach == evolab::placentaFeedLength(bud.genome));
  CHECK(feed.structuralMass == 0u);
  CHECK(evolab::axonGrowing(feed));
  CHECK(mouth->worldX == Catch::Approx(placenta->worldX + std::sin(out) * length).margin(kPosTol));
  CHECK(mouth->worldZ == Catch::Approx(placenta->worldZ + std::cos(out) * length).margin(kPosTol));
  const float back = evolab::frameTurnToWorldDirection(
      parent, mouth->id, evolab::socketLinkTurn(evolab::cellSocketFrame(*mouth), 0));
  const float toPlacenta =
      std::atan2(placenta->worldX - mouth->worldX, placenta->worldZ - mouth->worldZ);
  CHECK(std::fabs(normalizeAngle(back - toPlacenta)) < 1.0e-3f);
  // (Until 2026-12-04 this also built M by the old builder, tryBuildStep, and required the same
  // spot and frame; the old builder is gone, D177. The spot and the frame are checked above.)
}

TEST_CASE("build 8: RX reads the signal arriving at the pointer socket",
          "[build-program][part][gate1]") {
  const evolab::Organism ref = factoryKite();
  constexpr std::uint8_t kFill = 1u << static_cast<int>(SenseBit::Fill);
  const auto socketTo = [](const evolab::Organism& o, std::uint32_t from, std::uint32_t to) {
    const evolab::NeuralAxon* a = o.findNeuralAxon(from, to);
    REQUIRE(a != nullptr);
    return static_cast<int>(evolab::axonEndSocket(*a, from));
  };
  const auto flagAfter = [](evolab::Organism& body, const b::PartsLibrary& lib, b::Program p,
                            std::uint32_t start, int pointer) {
    b::BuildMachine m(body, lib, std::move(p), start, -1, static_cast<std::uint8_t>(pointer));
    m.run(100);
    return m.head().flag;
  };
  SECTION("no inbound axon bonded at the socket: false") {
    Built built(ref, authoredKite(), b::WireRoom::SharePair);
    const std::uint32_t M = cellOfKind(built.body, NeuronType::Mouth)->id;
    forceFill(built.body, [](const evolab::SkeletonNode&) { return true; });
    // M's socket 0 holds nothing at gen-0.
    CHECK_FALSE(flagAfter(built.body, built.library, {b::rx(TestMode::If, SenseBit::Fill)}, M, 0));
    CHECK(flagAfter(built.body, built.library, {b::rx(TestMode::If, SenseBit::Fill, true)}, M, 0));
    // An inbound axon that has delivered nothing yet: false.
    Built fresh(ref, authoredKite(), b::WireRoom::SharePair);
    const std::uint32_t C = cellOfKind(fresh.body, NeuronType::Computer)->id;
    CHECK_FALSE(flagAfter(fresh.body, fresh.library, {b::rx(TestMode::If, SenseBit::Fill)}, M,
                          socketTo(fresh.body, M, C)));
  }
  SECTION("only an inbound axon counts: under D99 as written M's socket to C holds only M -> C") {
    Built built(ref, authoredKite(), b::WireRoom::Strict);
    const std::uint32_t M = cellOfKind(built.body, NeuronType::Mouth)->id;
    const std::uint32_t C = cellOfKind(built.body, NeuronType::Computer)->id;
    forceFill(built.body, [](const evolab::SkeletonNode&) { return true; });
    REQUIRE(built.body.findNeuralAxon(C, M) == nullptr);  // C -> M stayed loose (build 2)
    CHECK_FALSE(flagAfter(built.body, built.library, {b::rx(TestMode::If, SenseBit::Fill)}, M,
                          socketTo(built.body, M, C)));
  }
  SECTION("the socket's delivered byte is read, not the cell's own signal or the sender's") {
    Built built(ref, authoredKite(), b::WireRoom::SharePair);
    evolab::Organism& body = built.body;
    const std::uint32_t M = cellOfKind(body, NeuronType::Mouth)->id;
    const std::uint32_t C = cellOfKind(body, NeuronType::Computer)->id;
    const std::uint32_t A = cellOfKind(body, NeuronType::Actuator)->id;
    // M full, C hungry, A full, each delivered.
    forceFill(body, [&](const evolab::SkeletonNode& n) { return n.id != C; });
    const int toC = socketTo(body, M, C);
    const int toA = socketTo(body, M, A);
    CHECK_FALSE(flagAfter(body, built.library, {b::rx(TestMode::If, SenseBit::Fill)}, M, toC));
    CHECK(flagAfter(body, built.library, {b::rx(TestMode::If, SenseBit::Fill)}, M, toA));
    CHECK(flagAfter(body, built.library, {b::bit(TestMode::If, SenseBit::Fill)}, M, toC));
    // C's own signal now says full, but what was delivered (a fault, D165, or not yet sent) says
    // hungry: RX reads the delivered byte.
    body.findNode(C)->lastEmitted = evolab::OwnSignal::fromBits(
        static_cast<std::uint8_t>(body.findNode(C)->lastEmitted.onBits() | kFill));
    CHECK_FALSE(flagAfter(body, built.library, {b::rx(TestMode::If, SenseBit::Fill)}, M, toC));
    // Modes: IF BIT fill AND RX (C) -> false; OR RX (A) -> true; AND NOT RX (C) -> true.
    CHECK_FALSE(flagAfter(body, built.library,
                          {b::bit(TestMode::If, SenseBit::Fill), b::rx(TestMode::And, SenseBit::Fill)},
                          M, toC));
    CHECK(flagAfter(body, built.library,
                    {b::rx(TestMode::If, SenseBit::Fill), b::ptr(toA - toC),
                     b::rx(TestMode::Or, SenseBit::Fill)},
                    M, toC));
    CHECK(flagAfter(body, built.library,
                    {b::bit(TestMode::If, SenseBit::Fill),
                     b::rx(TestMode::And, SenseBit::Fill, true)},
                    M, toC));
    // D211 (a reading for reports): the machine keeps the last executed instruction's index and,
    // for a test, its own reading with its NOT applied, whatever IF / AND / OR made of the flag;
    // its state carries both.
    const auto after = [&](b::Program p, int& lastPc, bool& read) {
      b::BuildMachine m(body, built.library, std::move(p), M, -1, static_cast<std::uint8_t>(toC));
      m.run(100);
      b::BuildMachine again(body, built.library, {}, M, -1, 0);
      again.resume(m.state());
      CHECK(again.lastPc() == m.lastPc());
      CHECK(again.lastTestRead() == m.lastTestRead());
      lastPc = m.lastPc();
      read = m.lastTestRead();
      return m.head().flag;
    };
    int lastPc = -2;
    bool read = false;
    {
      b::BuildMachine idle(body, built.library, {b::ptr(1)}, M, -1, 0);
      CHECK(idle.lastPc() == -1);  // nothing executed yet
    }
    // IF RX (C) false, then AND BIT fill: the flag stays false, the BIT read true.
    CHECK_FALSE(after({b::rx(TestMode::If, SenseBit::Fill), b::bit(TestMode::And, SenseBit::Fill)},
                      lastPc, read));
    CHECK(lastPc == 1);
    CHECK(read);
    // AND NOT RX (C): it reads true (NOT applied).
    CHECK(after({b::bit(TestMode::If, SenseBit::Fill), b::rx(TestMode::And, SenseBit::Fill, true)},
                lastPc, read));
    CHECK(read);
    // IF BIT fill true, OR RX (C) false: the flag stays true, the RX read false.
    CHECK(after({b::bit(TestMode::If, SenseBit::Fill), b::rx(TestMode::Or, SenseBit::Fill)}, lastPc,
                read));
    CHECK_FALSE(read);
    // A test, then a PTR: the last executed is the PTR (not a test: false).
    after({b::bit(TestMode::If, SenseBit::Fill), b::ptr(1)}, lastPc, read);
    CHECK(lastPc == 1);
    CHECK_FALSE(read);
  }
}

namespace {

// Put `units` into a cell's store with the books kept: booked as the cell's birth-in and the
// body's endowment (a test's gift, as a world endows a body).
void fund(evolab::Organism& body, std::uint32_t cellId, std::size_t units) {
  evolab::SkeletonNode* cell = body.findNode(cellId);
  REQUIRE(cell != nullptr);
  cell->store.insert(cell->store.end(), units, evolab::kNeuronConfidenceNeutral);
  cell->ledgerBirthIn += units;
  body.ledgerEndowment += units;
}

evolab::EnergonConfig noSunfall() {
  evolab::EnergonConfig config;
  config.supply = 0.0f;
  return config;
}

// The forced-bud fixture with the full program on its placenta (the bud genome's program by the
// general rule, D183, from line 1): the parent is seed 2026's spawned kite, whose carried plan's
// build tree is the authored one (A, P and C off M), so the bud's genome is the library as it is
// (seeds 42 and 7 plan P or C off A: their converted genomes are re-expressed off M).
struct Gestating {
  evolab::Organism parent;
  evolab::EnergonField field{42, noSunfall()};
  std::vector<evolab::Organism> newborns;
  std::uint32_t nextId = 500;
  evolab::Rng releaseRng;
  b::PartsLibrary library;
  b::Program program;
  int waitLine = 0;
  int birthLine = 0;
  std::unique_ptr<b::BuildMachine> machine;
  std::uint32_t placentaId = 0;
  std::vector<std::uint32_t> childCells;

  // `pay`: the placenta pays (BuildMachine::payFrom): its store is emptied (spent, booked as
  // entropy) and then holds exactly `funding` units, booked as endowment (the books balance).
  // `toWait` false: stop before line 1 (the caller steps).
  explicit Gestating(std::uint64_t releaseSeed, bool pay = false, std::size_t funding = 0,
                     bool toWait = true)
      : releaseRng(releaseSeed) {
    parent = spawnGen0(2026, 0.0f, 0.0f);
    evolab::Rng rng(3);
    evolab::ParthenogenesisPassOptions options;
    options.forceBudStart = true;
    options.copyRates = evolab::GenomeCopyRates{0.0f, 0.0f};
    REQUIRE(evolab::initiateBud(parent, parent.computerNodeId, kCell, 0, evolab::kEntropyRate, rng,
                                options));
    const evolab::BudState& bud = parent.buds.front();
    REQUIRE(treeText(bud.genome) == "A<M P<M C<M ");
    placentaId = bud.placentaNodeId;
    const evolab::Genome g4 = converted(bud.genome);
    library = b::partsLibraryFromGenome(g4);
    program = g4.program;
    waitLine = lineOf(program, b::Op::Label, 0);
    birthLine = lineOf(program, b::Op::Birth);
    machine = std::make_unique<b::BuildMachine>(parent, library, program, placentaId,
                                                library.cellRecipe("placenta"), 0);
    machine->setWireRoom(b::WireRoom::SharePair);
    // D206: this bud never ticks, so it is built with growth complete (as before D206).
    machine->setGrowthComplete(true);
    b::Gestation g;
    g.budIndex = 0;
    g.newborns = &newborns;
    g.field = &field;
    g.world = &world();
    g.heightScale = kHeight;
    g.simTick = 10;
    g.nextOrganismId = &nextId;
    g.rng = &releaseRng;
    machine->bindGestation(g);
    if (pay) {
      evolab::SkeletonNode* placenta = parent.findNode(placentaId);
      REQUIRE(placenta != nullptr);
      evolab::stem::spendFromCell(parent, *placenta,
                                  static_cast<std::uint32_t>(placenta->store.size()));
      fund(parent, placentaId, funding);
      machine->payFrom(placentaId, evolab::kEntropyRate, evolab::Rng(77));
    }
    if (!toWait) {
      return;
    }
    for (int i = 0; i < 1000 && machine->nextLine() != waitLine; ++i) {
      REQUIRE(machine->step() == b::StepOutcome::Executed);
    }
    collectChildCells();
  }

  void collectChildCells() {
    REQUIRE(machine->nextLine() == waitLine);
    REQUIRE(machine->fizzled() == 0);
    const evolab::BudState& built = parent.buds.front();
    REQUIRE(built.nextStep == built.genome.fruiting.buildOrder.size());
    for (std::uint32_t id : built.builtNodeIds) {
      REQUIRE(id != 0);
      childCells.push_back(id);
    }
  }
};

}  // namespace

TEST_CASE("build 9: on the placenta path BIRTH releases the child; the placenta and cord go",
          "[build-program][part][gate1]") {
  SECTION("all full: BIRTH, a separate child of 4 cells and 12 axons, the placenta withdrawn (D236)") {
    bool born = false;
    for (std::uint64_t attempt = 0; attempt < 20 && !born; ++attempt) {
      Gestating g(100 + attempt);  // the cut fails at the entropy rate (a colony): try again
      // Lines 1-3, then the body as gen-0 builds it: one step a line (D179). Was 3 + 151 (looped).
      CHECK(g.machine->executed() == g.waitLine - 1);
      forceFill(g.parent, [](const evolab::SkeletonNode&) { return true; }, g.childCells);
      for (int i = 0; i < 1000 && g.machine->nextLine() != g.birthLine; ++i) {
        g.machine->step();
      }
      REQUIRE(g.machine->nextLine() == g.birthLine);
      const evolab::Organism before = g.parent;
      const std::size_t parentCells = before.nodes.size() - g.childCells.size() - 1;
      REQUIRE(g.machine->step() == b::StepOutcome::Executed);  // BIRTH
      CHECK(g.machine->birthReached());
      CHECK(g.machine->halted());
      if (!g.machine->release().born) {
        continue;
      }
      born = true;
      REQUIRE(g.newborns.size() == 1);
      const evolab::Organism& child = g.newborns.front();
      CHECK(child.id == g.machine->release().childId);
      CHECK(child.nodes.size() == 4);
      CHECK(child.neuralAxons.size() == 12);
      for (const evolab::NeuralAxon& a : child.neuralAxons) {
        CHECK(a.uncappedNodeId == 0u);
        CHECK_FALSE(a.cord);
      }
      for (NeuronType k : {NeuronType::Mouth, NeuronType::Actuator, NeuronType::Perceptor,
                           NeuronType::Computer}) {
        CHECK(cellOfKind(child, k) != nullptr);
      }
      // D236 (2026-12-11): the placenta is withdrawn up its cord into the hub (until D236 it was
      // reabsorbed at the cut, its store into the water). Once that is over, the parent is its own
      // kite again: no bud, no placenta, no cord, no feed, no child cell.
      CHECK(g.parent.buds.empty());
      REQUIRE(g.parent.withdrawals.size() == 1);
      REQUIRE(g.parent.findNode(g.placentaId) != nullptr);
      CHECK(g.parent.findNode(g.placentaId)->deathStage == evolab::CellDeathStage::Withdrawn);
      {
        evolab::Rng withdrawRng(5);
        const std::uint32_t hubId = g.parent.withdrawals.front().hubNodeId;
        for (int t = 0; t < 200000 && !g.parent.withdrawals.empty(); ++t) {
          evolab::stem::withdrawPlacentas(g.parent, g.field, evolab::kEntropyRate, withdrawRng);
          // The hub uses what it gets back (its store spent), so its room never stops it.
          evolab::SkeletonNode* hub = g.parent.findNode(hubId);
          evolab::stem::spendFromCell(g.parent, *hub, static_cast<std::uint32_t>(hub->store.size()));
        }
        CHECK(g.parent.withdrawals.empty());
      }
      CHECK(g.parent.nodes.size() == parentCells);
      CHECK(g.parent.findNode(g.placentaId) == nullptr);
      for (std::uint32_t id : g.childCells) {
        CHECK(g.parent.findNode(id) == nullptr);
      }
      for (const evolab::NeuralAxon& a : g.parent.neuralAxons) {
        CHECK_FALSE(a.cord);
        CHECK(a.srcNodeId != g.placentaId);
        CHECK(a.dstNodeId != g.placentaId);
      }
      CHECK(g.parent.neuralAxons.size() == 12);
      // The books balance; energy is conserved across the birth.
      CHECK(evolab::stem::ledgerImbalancedNodes(g.parent) == 0);
      CHECK(evolab::stem::ledgerImbalancedNodes(child) == 0);
      CHECK(evolab::stem::organismLedgerDrift(g.parent) + evolab::stem::organismLedgerDrift(child) ==
            evolab::stem::organismLedgerDrift(before));
      std::cout << "[build 9] born on attempt " << attempt << ": child " << child.nodes.size()
                << " cells, " << child.neuralAxons.size() << " axons; parent "
                << g.parent.nodes.size() << " cells; " << g.machine->executed()
                << " instructions in all\n";
    }
    CHECK(born);
  }
  SECTION("M or one neighbour hungry: no BIRTH within 1,000 instructions; the bud stays") {
    // M itself added (D183: the launch reads M's own fill first, then each RX).
    for (NeuronType hungry : {NeuronType::Mouth, NeuronType::Actuator, NeuronType::Perceptor,
                              NeuronType::Computer}) {
      Gestating g(100);
      forceFill(g.parent, [&](const evolab::SkeletonNode& n) { return n.neuron != hungry; },
                g.childCells);
      const int start = g.machine->executed();
      while (g.machine->executed() - start < 1000 && !g.machine->halted()) {
        g.machine->step();
      }
      CHECK_FALSE(g.machine->birthReached());
      CHECK(g.parent.buds.size() == 1);
      CHECK(g.parent.findNode(g.placentaId) != nullptr);
      CHECK(g.newborns.empty());
    }
  }
}

// --- Costs (D173 ruling 1, D175, D176; the cost hook built 2026-12-04) ------------------------

namespace {

// The books one step moves: the payer's store, every other store (bud sacs included), the body's
// structure and its entropy, and the ledger drift (which no step may move).
struct Books {
  std::int64_t payer = 0;
  std::int64_t others = 0;
  std::int64_t structure = 0;
  std::int64_t entropy = 0;
  std::int64_t drift = 0;
};

Books books(const evolab::Organism& o, std::uint32_t payer) {
  Books k;
  for (const evolab::SkeletonNode& n : o.nodes) {
    (n.id == payer ? k.payer : k.others) += static_cast<std::int64_t>(n.store.size());
  }
  k.others += static_cast<std::int64_t>(evolab::stem::organismSacStore(o));
  k.structure = static_cast<std::int64_t>(evolab::stem::organismStructuralMass(o));
  k.entropy = static_cast<std::int64_t>(o.ledgerEntropy);
  k.drift = evolab::stem::organismLedgerDrift(o);
  return k;
}

// One executed, paid step's balance: the payer's loss is exactly the structure, the store moved
// into other cells and the entropy it booked, each as its bill says; nothing else moved. Returns
// the number of violations (each printed).
int checkBalance(const Books& before, const Books& after, const b::InstructionBill& bill,
                 int line) {
  int bad = 0;
  const auto expect = [&](bool ok, const char* what) {
    if (!ok) {
      ++bad;
      std::cout << "  [balance] line " << line << " op " << static_cast<int>(bill.op) << ": "
                << what << " (loss " << before.payer - after.payer << ", structure "
                << after.structure - before.structure << ", others "
                << after.others - before.others << ", entropy " << after.entropy - before.entropy
                << "; bill paid " << bill.paid << " structure " << bill.structure << " moved "
                << bill.moved << " entropy " << bill.entropy << ")\n";
    }
  };
  const std::int64_t loss = before.payer - after.payer;
  expect(loss == (after.structure - before.structure) + (after.others - before.others) +
                     (after.entropy - before.entropy),
         "loss != structure + moved + entropy");
  expect(loss == static_cast<std::int64_t>(bill.paid), "loss != bill.paid");
  expect(bill.paid == bill.entropy + bill.structure + bill.moved, "bill does not add up");
  expect(after.structure - before.structure == static_cast<std::int64_t>(bill.structure),
         "structure != bill");
  expect(after.others - before.others == static_cast<std::int64_t>(bill.moved), "moved != bill");
  expect(after.entropy - before.entropy == static_cast<std::int64_t>(bill.entropy),
         "entropy != bill");
  expect(after.drift == before.drift, "ledger drift moved");
  expect(bill.paid <= bill.ceiling, "paid above the ceiling");
  return bad;
}

constexpr std::size_t kFunding = 2000000;  // a placenta that can pay for the whole kite

}  // namespace

TEST_CASE("build 10: costs: every instruction balances; the payer pays the instruction price",
          "[build-program][part][gate1]") {
  SECTION("the full program on the placenta: each step's loss is structure + store + entropy") {
    Gestating g(100, true, kFunding, false);
    const double price = b::BuildMachine::instructionPrice(evolab::kEntropyRate);
    std::map<b::Op, int> seen;
    int bad = 0;
    int grows = 0;
    while (g.machine->nextLine() != g.waitLine) {
      const int line = g.machine->nextLine();
      const Books before = books(g.parent, g.placentaId);
      REQUIRE(g.machine->step() == b::StepOutcome::Executed);
      const b::InstructionBill& bill = g.machine->lastBill();
      bad += checkBalance(before, books(g.parent, g.placentaId), bill, line);
      ++seen[bill.op];
      CHECK(evolab::stem::ledgerImbalancedNodes(g.parent) == 0);
      if (bill.op == b::Op::Grow) {
        // The new cell holds what was moved, its recipe's starting store less the hop loss.
        ++grows;
        const evolab::SkeletonNode& cell = g.parent.nodes.back();
        CHECK(cell.store.size() == bill.moved);
        CHECK(cell.ledgerBirthIn == bill.moved);
        CHECK(bill.moved > 0u);
        CHECK(bill.structure >= evolab::kParthenogenesisStepBasalCost);
      } else if (bill.op != b::Op::Wire) {
        // Every other step pays only the instruction price: 0 or 1 unit (its ceiling), entropy.
        CHECK(bill.structure == 0u);
        CHECK(bill.moved == 0u);
        CHECK(bill.ceiling == static_cast<std::uint64_t>(std::ceil(price)));
      } else {
        CHECK(bill.structure > 0u);  // the axon's (its bone's) length price
        CHECK(bill.moved == 0u);
      }
    }
    CHECK(bad == 0);
    CHECK(grows == 4);
    CHECK(g.machine->totals().waits == 0);
    CHECK(g.machine->executed() == g.waitLine - 1);  // was 3 + 151 (the looped kite program)
    // The unrolled program's build ops (D183: no IS, HAS, DO or LOOP in it any more; those balance
    // in the section "the tests and loops a program may hold" below).
    for (b::Op op : {b::Op::Ptr, b::Op::To, b::Op::Back, b::Op::Grow, b::Op::Wire}) {
      CHECK(seen[op] > 0);
    }
    // The wait loop's instructions (LABEL, BIT, RX, JMP?, JMP) balance too.
    g.collectChildCells();
    for (int i = 0; i < 60; ++i) {
      const int line = g.machine->nextLine();
      const Books before = books(g.parent, g.placentaId);
      REQUIRE(g.machine->step() == b::StepOutcome::Executed);
      bad += checkBalance(before, books(g.parent, g.placentaId), g.machine->lastBill(), line);
      ++seen[g.machine->lastBill().op];
    }
    CHECK(bad == 0);
    for (b::Op op : {b::Op::Label, b::Op::Bit, b::Op::Rx, b::Op::JmpIf, b::Op::Jmp}) {
      CHECK(seen[op] > 0);
    }
    const b::BuildTotals& t = g.machine->totals();
    CHECK(t.paid == t.entropy + t.structure + t.moved);
    std::cout << "[build 10] " << g.machine->executed() << " instructions paid " << t.paid
              << " units: structure " << t.structure << ", moved into the cells " << t.moved
              << ", entropy " << t.entropy << " (hop loss " << t.hopLoss << ", the rest the "
              << "instruction price)\n";
  }
  SECTION("the tests and loops a program may hold (IS, HAS, DO, LOOP, }) balance too") {
    // D183: the converted program holds none of these; a test-authored program on the built bud
    // exercises them, paid by the placenta: once round M's sockets, IS junction AND HAS, DO PTR.
    Gestating g(100, true, kFunding);
    std::uint32_t mouthId = 0;
    for (std::uint32_t id : g.childCells) {
      if (g.parent.findNode(id)->neuron == NeuronType::Mouth) mouthId = id;
    }
    REQUIRE(mouthId != 0);
    b::BuildMachine m(g.parent, g.library,
                      {b::loop(8), b::is(TestMode::If, SocketType::Junction),
                       b::has(TestMode::And, 0), b::doNext(), b::ptr(1), b::ptr(1), b::loopEnd()},
                      mouthId, g.library.cellRecipe("mouth"), 0);
    m.payFrom(g.placentaId, evolab::kEntropyRate, evolab::Rng(5));
    std::map<b::Op, int> seen;
    int bad = 0;
    for (int i = 0; i < 200 && !m.halted(); ++i) {
      const Books before = books(g.parent, g.placentaId);
      if (m.step() != b::StepOutcome::Executed) break;
      bad += checkBalance(before, books(g.parent, g.placentaId), m.lastBill(), 200 + i);
      ++seen[m.lastBill().op];
    }
    CHECK(bad == 0);
    for (b::Op op : {b::Op::Loop, b::Op::Is, b::Op::Has, b::Op::Do, b::Op::Ptr, b::Op::LoopEnd}) {
      CHECK(seen[op] > 0);
    }
  }
  SECTION("SET and ADD pay the price of change on the bits they flip") {
    Gestating g(100, true, kFunding);
    const evolab::SkeletonNode* A = cellOfKind(g.parent, NeuronType::Actuator);
    REQUIRE(A != nullptr);
    REQUIRE(!A->energyRegister.templates.empty());
    const int actuatorR = g.library.cellRecipe("actuator");
    const b::GenePath drive{b::GeneKind::Drive, 0, 0};
    const b::GenePath type{b::GeneKind::Type, 0, 0};
    const b::GenePath length{b::GeneKind::Length, 0, 0};
    const int v0 = A->energyRegister.templates[0].drive[0];
    const int t0 = static_cast<int>(A->socketTypes[0]);
    const auto popcount = [](int x) { return std::popcount(static_cast<unsigned>(x)); };
    const double rate = evolab::kEntropyRate;
    // SET drive 63; ADD drive -63 (back to 0); SET drive 63 (from 0: 6 bits); SET type to its own
    // value (no bit flips); ADD length 0.1 (a real gene: no bits).
    const std::vector<int> expected = {popcount(v0 ^ 63), popcount(63 ^ 0), popcount(0 ^ 63), 0,
                                       0};
    b::BuildMachine m(g.parent, g.library,
                      {b::set(drive, 63.0f), b::add(drive, -63.0f), b::set(drive, 63.0f),
                       b::set(type, static_cast<float>(t0)), b::add(length, 0.1f)},
                      A->id, actuatorR, 0);
    m.payFrom(g.placentaId, evolab::kEntropyRate, evolab::Rng(9));
    int bad = 0;
    for (std::size_t i = 0; i < expected.size(); ++i) {
      const Books before = books(g.parent, g.placentaId);
      REQUIRE(m.step() == b::StepOutcome::Executed);
      const b::InstructionBill& bill = m.lastBill();
      bad += checkBalance(before, books(g.parent, g.placentaId), bill, 100 + static_cast<int>(i));
      const double exact = rate * (1.0 + expected[i]);
      CHECK(bill.bitsChanged == expected[i]);
      CHECK(bill.ceiling == static_cast<std::uint64_t>(std::ceil(exact)));
      CHECK(bill.entropy == bill.paid);
      CHECK((bill.paid == static_cast<std::uint64_t>(std::floor(exact)) ||
             bill.paid == static_cast<std::uint64_t>(std::ceil(exact))));
    }
    CHECK(bad == 0);
    CHECK(g.parent.findNode(A->id)->energyRegister.templates[0].drive[0] == 63);
  }
}

TEST_CASE("build 11: costs: a GROW the payer cannot afford waits, then proceeds once funded",
          "[build-program][part][gate1]") {
  // The placenta holds 1 unit: line 1 (PTR 4) runs; line 2 (GROW mouth, feed) waits, paying
  // nothing and changing nothing, step after step, until the placenta holds its ceiling.
  Gestating g(100, true, 1, false);
  REQUIRE(g.machine->step() == b::StepOutcome::Executed);  // line 1
  REQUIRE(g.machine->nextLine() == 2);
  // Whatever line 1 left (0 or 1 unit), the GROW cannot be paid.
  const evolab::Organism before = g.parent;
  const std::size_t store = g.parent.findNode(g.placentaId)->store.size();
  for (int i = 0; i < 5; ++i) {
    CHECK(g.machine->step() == b::StepOutcome::Waited);
  }
  const b::InstructionBill wait = g.machine->lastBill();
  CHECK(wait.waited);
  CHECK(wait.op == b::Op::Grow);
  CHECK(wait.paid == 0u);
  CHECK(wait.ceiling > store);
  CHECK(g.machine->nextLine() == 2);
  CHECK(g.machine->executed() == 1);
  CHECK(g.machine->totals().waits == 5);
  CHECK(g.parent.nodes.size() == before.nodes.size());
  CHECK(g.parent.neuralAxons.size() == before.neuralAxons.size());
  CHECK(g.parent.findNode(g.placentaId)->store.size() == store);
  CHECK(g.parent.ledgerEntropy == before.ledgerEntropy);
  CHECK(g.parent.buds.front().nextStep == 0u);
  // One unit short of the ceiling: still waits.
  fund(g.parent, g.placentaId, wait.ceiling - store - 1);
  CHECK(g.machine->step() == b::StepOutcome::Waited);
  // Funded to the ceiling: it proceeds, and balances.
  fund(g.parent, g.placentaId, 1);
  const Books pre = books(g.parent, g.placentaId);
  REQUIRE(g.machine->step() == b::StepOutcome::Executed);
  CHECK(checkBalance(pre, books(g.parent, g.placentaId), g.machine->lastBill(), 2) == 0);
  CHECK(g.machine->fizzled() == 0);
  CHECK(g.machine->nextLine() == 3);
  REQUIRE(g.parent.nodes.size() == before.nodes.size() + 1);
  const evolab::SkeletonNode& mouth = g.parent.nodes.back();
  CHECK(mouth.neuron == NeuronType::Mouth);
  CHECK(mouth.store.size() == g.machine->lastBill().moved);
  CHECK(mouth.store.size() > 0u);
  CHECK(g.parent.buds.front().nextStep == 1u);
  CHECK(evolab::stem::ledgerImbalancedNodes(g.parent) == 0);
  std::cout << "[build 11] GROW mouth waited 6 steps at a store of " << store << " (ceiling "
            << wait.ceiling << "), then paid " << g.machine->lastBill().paid << " (structure "
            << g.machine->lastBill().structure << ", moved " << g.machine->lastBill().moved
            << ", entropy " << g.machine->lastBill().entropy << ")\n";
}

TEST_CASE("build 12: costs: the paid kite is born with its starting stores; the books balance",
          "[build-program][part][gate1]") {
  bool born = false;
  for (std::uint64_t attempt = 0; attempt < 20 && !born; ++attempt) {
    Gestating g(100 + attempt, true, kFunding, false);
    const evolab::Organism start = g.parent;
    // Each GROW's cell, what reached it and what the hop lost.
    std::map<std::uint32_t, std::pair<std::uint64_t, std::uint64_t>> moved;
    while (g.machine->nextLine() != g.waitLine) {
      REQUIRE(g.machine->step() == b::StepOutcome::Executed);
      if (g.machine->lastBill().op == b::Op::Grow) {
        moved[g.parent.nodes.back().id] = {g.machine->lastBill().moved,
                                            g.machine->lastBill().hopLoss};
      }
    }
    g.collectChildCells();
    REQUIRE(moved.size() == 4);
    // Each child cell holds its recipe's starting store (D33, D176), less only the hop loss.
    std::map<NeuronType, std::size_t> stores;
    const evolab::BudState& bud = g.parent.buds.front();
    for (std::size_t slot = 0; slot < bud.builtNodeIds.size(); ++slot) {
      const std::uint32_t id = bud.builtNodeIds[slot];
      const evolab::SkeletonNode* cell = g.parent.findNode(id);
      REQUIRE(cell != nullptr);
      const evolab::LocusGenes* genes =
          evolab::genomeLocusGenes(bud.genome, bud.genome.morphology.loci[slot].nodeId);
      REQUIRE(genes != nullptr);
      const std::uint32_t share =
          static_cast<std::uint32_t>(std::lround(std::max(0.0f, genes->startingStore)));
      CHECK(share > 0u);
      CHECK(cell->store.size() == moved[id].first);
      CHECK(moved[id].first + moved[id].second == share);
      CHECK(cell->ledgerBirthIn == cell->store.size());
      // The tank holds what arrived (D157).
      CHECK(cell->tankBytes == cell->store.size());
      stores[cell->neuron] = cell->store.size();
    }
    CHECK(evolab::stem::organismLedgerDrift(g.parent) ==
          evolab::stem::organismLedgerDrift(start));
    forceFill(g.parent, [](const evolab::SkeletonNode&) { return true; }, g.childCells);
    for (int i = 0; i < 1000 && g.machine->nextLine() != g.birthLine; ++i) {
      REQUIRE(g.machine->step() == b::StepOutcome::Executed);
    }
    REQUIRE(g.machine->nextLine() == g.birthLine);
    const evolab::Organism before = g.parent;
    REQUIRE(g.machine->step() == b::StepOutcome::Executed);  // BIRTH
    CHECK(g.machine->lastBill().structure == 0u);
    CHECK(g.machine->lastBill().paid == g.machine->lastBill().entropy);
    if (!g.machine->release().born) {
      continue;
    }
    born = true;
    REQUIRE(g.newborns.size() == 1);
    const evolab::Organism& child = g.newborns.front();
    CHECK(child.nodes.size() == 4);
    // The child is born holding its cells' starting stores, as they arrived.
    for (const evolab::SkeletonNode& n : child.nodes) {
      CHECK(n.store.size() == stores[n.neuron]);
      CHECK(n.store.size() > 0u);
    }
    // Parent + child (+ the placenta, reabsorbed into the parent and the water) balance.
    CHECK(evolab::stem::ledgerImbalancedNodes(g.parent) == 0);
    CHECK(evolab::stem::ledgerImbalancedNodes(child) == 0);
    CHECK(evolab::stem::organismLedgerDrift(g.parent) + evolab::stem::organismLedgerDrift(child) ==
          evolab::stem::organismLedgerDrift(before));
    CHECK(evolab::stem::organismLedgerDrift(before) == evolab::stem::organismLedgerDrift(start));
    const b::BuildTotals& t = g.machine->totals();
    std::cout << "[build 12] born on attempt " << attempt << " after " << g.machine->executed()
              << " instructions; child stores M " << stores[NeuronType::Mouth] << " A "
              << stores[NeuronType::Actuator] << " P " << stores[NeuronType::Perceptor] << " C "
              << stores[NeuronType::Computer] << "; paid " << t.paid << " (structure "
              << t.structure << ", moved " << t.moved << ", entropy " << t.entropy << ")\n";
  }
  CHECK(born);
}

TEST_CASE("build 13: costs: the gen-0 path books what endowGen0Structure books, paying nothing",
          "[build-program][part][gate1]") {
  const evolab::Genome authored = authoredKite();
  for (const Case& c : kCases) {
    const float* heading = c.fixedHeading ? &c.heading : nullptr;
    for (bool spawned : {false, true}) {
      const evolab::Organism ref = spawnGen0(c.seed, 0.0f, 0.0f, heading, spawned);
      const evolab::Genome plan = spawned ? *ref.nodes.front().plan : authored;
      Built built(ref, plan, b::WireRoom::SharePair, true);
      const evolab::Organism& body = built.body;
      CHECK(built.machine->totals().paid == 0u);
      CHECK(built.machine->totals().entropy == 0u);
      CHECK(built.machine->totals().moved == 0u);
      CHECK(body.ledgerEntropy == 0u);
      CHECK(body.ledgerEndowment == built.machine->totals().endowed);
      CHECK(evolab::stem::ledgerImbalancedNodes(body) == 0);
      CHECK(evolab::stem::organismLedgerDrift(body) == 0);
      // The same body, its structure booked by endowGen0Structure instead.
      evolab::Organism other = body;
      other.ledgerEndowment = 0;
      for (evolab::SkeletonNode& n : other.nodes) {
        n.structuralMass = 0;
        n.ledgerStructureIn = 0;
      }
      for (evolab::NeuralAxon& a : other.neuralAxons) {
        a.structuralMass = 0;
      }
      other.endowGen0Structure(evolab::kEntropyRate);
      // Where the bones of the build steps are: the program grows A, P and C off M (its growth
      // tree, D183), and endowGen0Structure prices the build steps on the carried plan's tree,
      // which is the program's (D177: the body carries the converted genome, mouth.plan). So the
      // items are the same on every plan. Was (the kite program on a programless plan re-expressed
      // by the test, inKiteFrames): endowGen0Structure used the plan's guessed tree, which a
      // spawn's jitter flips (P or C off A: seeds 42 and 7), and those cases differed by the tree
      // bones' length prices (the "tree shift"); only the same-tree cases were exact.
      CHECK(other.ledgerEndowment == body.ledgerEndowment);
      // Per item: each cell, and each pair's axons (the bone may sit on either axon of its pair),
      // within the one unit cumulative rounding can move between items.
      std::int64_t cells[2] = {0, 0};
      std::int64_t axons[2] = {0, 0};
      for (std::size_t i = 0; i < body.nodes.size(); ++i) {
        const auto x = static_cast<std::int64_t>(body.nodes[i].structuralMass);
        const auto y = static_cast<std::int64_t>(other.nodes[i].structuralMass);
        CHECK(std::llabs(x - y) <= 1);
        cells[0] += x;
        cells[1] += y;
      }
      std::map<std::pair<std::uint32_t, std::uint32_t>, std::array<std::int64_t, 2>> pairs;
      for (std::size_t k = 0; k < body.neuralAxons.size(); ++k) {
        const evolab::NeuralAxon& a = body.neuralAxons[k];
        const auto key = std::minmax(a.srcNodeId, a.dstNodeId);
        pairs[{key.first, key.second}][0] += body.neuralAxons[k].structuralMass;
        pairs[{key.first, key.second}][1] += other.neuralAxons[k].structuralMass;
        axons[0] += body.neuralAxons[k].structuralMass;
        axons[1] += other.neuralAxons[k].structuralMass;
      }
      CHECK(std::llabs(cells[0] - cells[1]) <= 1);
      for (const auto& [key, v] : pairs) {
        CHECK(std::llabs(v[0] - v[1]) <= 2);
      }
      CHECK(std::llabs(axons[0] - axons[1]) <= 1);
      CHECK(cells[0] + axons[0] == cells[1] + axons[1]);
      std::cout << "[build 13] seed " << c.seed << (spawned ? " spawned" : " authored")
                << " (plan's guessed tree " << treeText(plan) << "): endowed "
                << body.ledgerEndowment << " (cells " << cells[0] << " vs " << cells[1]
                << ", axons " << axons[0] << " vs " << axons[1] << " by endowGen0Structure)\n";
    }
  }
}
// --- The gen-0 path in the world (D59, D117, D177; 2026-12-04) --------------------------------

#include "sim/GenomeIO.hpp"
#include "support/CleanTank.hpp"

#include "support/BudProgram.hpp"

namespace {

// Every difference between two bodies built from one plan, read in their own frames (no world
// position or heading): the cells by id (kind, socket types, frame turn, hand, the distance to
// every other cell), every axon by its ends (sockets, bone length and turn, muscle), the
// structure each holds but a cell's tank (within one unit: a paid build rounds each item
// stochastically, an as-if-born one cumulatively).
std::vector<std::string> intrinsicDiff(const evolab::Organism& a, const evolab::Organism& b) {
  std::vector<std::string> diff;
  if (a.nodes.size() != b.nodes.size()) {
    diff.push_back("cell count");
    return diff;
  }
  for (const evolab::SkeletonNode& x : a.nodes) {
    const evolab::SkeletonNode* y = b.findNode(x.id);
    const std::string id = std::to_string(x.id);
    if (y == nullptr) {
      diff.push_back("cell " + id + " missing");
      continue;
    }
    if (x.neuron != y->neuron) diff.push_back("cell " + id + " kind");
    if (x.socketTypes != y->socketTypes) diff.push_back("cell " + id + " socket types");
    if (x.socketFrameTurn != y->socketFrameTurn) diff.push_back("cell " + id + " frame turn");
    if (x.socketHand != y->socketHand) diff.push_back("cell " + id + " hand");
    // Its structure but its tank (D157): a born cell's tank holds the starting store its placenta
    // moved in; a spawned cell's store and tank are the world's (D117), not the build's.
    const long long xs = static_cast<long long>(x.structuralMass) -
                         static_cast<long long>(evolab::stem::tankStructure(x.tankBytes));
    const long long ys = static_cast<long long>(y->structuralMass) -
                         static_cast<long long>(evolab::stem::tankStructure(y->tankBytes));
    if (std::llabs(xs - ys) > 1) {
      diff.push_back("cell " + id + " structure " + std::to_string(xs) + " vs " +
                     std::to_string(ys));
    }
    for (const evolab::SkeletonNode& u : a.nodes) {
      const evolab::SkeletonNode* v = b.findNode(u.id);
      if (v == nullptr) continue;
      const float da = std::hypot(u.worldX - x.worldX, u.worldZ - x.worldZ);
      const float db = std::hypot(v->worldX - y->worldX, v->worldZ - y->worldZ);
      if (std::fabs(da - db) > 1.0e-4f) {
        diff.push_back("cells " + id + "-" + std::to_string(u.id) + " distance");
      }
    }
  }
  if (a.neuralAxons.size() != b.neuralAxons.size()) {
    diff.push_back("axon count " + std::to_string(a.neuralAxons.size()) + " vs " +
                   std::to_string(b.neuralAxons.size()));
    return diff;
  }
  for (std::size_t k = 0; k < a.neuralAxons.size(); ++k) {
    const evolab::NeuralAxon& x = a.neuralAxons[k];
    const evolab::NeuralAxon& y = b.neuralAxons[k];
    const std::string id = std::to_string(x.srcNodeId) + "->" + std::to_string(x.dstNodeId);
    if (x.srcNodeId != y.srcNodeId || x.dstNodeId != y.dstNodeId) {
      diff.push_back("axon " + std::to_string(k) + " ends");
      continue;
    }
    if (x.srcSocket != y.srcSocket || x.dstSocket != y.dstSocket) diff.push_back(id + " sockets");
    // D205: a WIRE keeps its reach (its gene, boneReach) and the distance it spans (its rest
    // length, measured between its cells as they lie in the world): the gene exactly, the rest to
    // the cell-distance tolerance above.
    if (x.boneReach != y.boneReach) diff.push_back(id + " bone reach");
    if (std::fabs(x.boneRestLength - y.boneRestLength) > 1.0e-4f) diff.push_back(id + " bone length");
    if (x.boneAngle != y.boneAngle) diff.push_back(id + " bone turn");
    if (x.boneMuscle != y.boneMuscle) diff.push_back(id + " muscle");
    if (x.uncappedNodeId != y.uncappedNodeId) diff.push_back(id + " open end");
    if (std::llabs(static_cast<long long>(x.structuralMass) -
                   static_cast<long long>(y.structuralMass)) > 1) {
      diff.push_back(id + " structure");
    }
  }
  return diff;
}

}  // namespace

TEST_CASE("build 14: a body spawned from data/genomes/gen0-kite.json is the body a placenta builds "
          "from it (D187: as if born, by the child's path)",
          "[build-program][part][gate1]") {
  evolab::Genome file;
  std::string error;
  REQUIRE(evolab::loadGenomeFile(std::string(EVOLAB_SOURCE_DIR) + "/data/genomes/gen0-kite.json",
                                 file, &error));
  REQUIRE_FALSE(file.program.empty());
  // The body a real placenta builds from the same genome: a mother spawned from the file buds an
  // exact copy, its placenta runs the whole program, paid, and the child is released.
  evolab::Organism newborn;
  {
    evolab::testsupport::CleanTank tank;
    const std::uint32_t id = tank.seedGenome(file, 42);
    REQUIRE(id != 0);
    evolab::Organism mother = *tank.population.findById(id);
    std::uint32_t hub = 0;
    for (const evolab::SkeletonNode& n : mother.nodes) {
      if (n.neuron == NeuronType::Computer) hub = n.id;
    }
    evolab::ParthenogenesisPassOptions exact;
    exact.forceBudStart = true;
    exact.copyRates = evolab::GenomeCopyRates{0.0f, 0.0f};
    evolab::Rng rng(5);
    mother.findNode(hub)->store.assign(2000000, evolab::kNeuronConfidenceNeutral);
    REQUIRE(evolab::initiateBud(mother, hub, kCell, 0, evolab::kEntropyRate, rng, exact));
    mother.findNode(mother.buds.front().placentaNodeId)
        ->store.assign(2000000, evolab::kNeuronConfidenceNeutral);
    REQUIRE(evolab::testsupport::buildBudToLaunch(mother, 0, evolab::kEntropyRate, rng));
    std::vector<evolab::Organism> born;
    std::uint32_t nextId = 700;
    evolab::BudReleaseResult result;
    for (std::uint64_t s = 1; s < 200 && !result.born; ++s) {
      evolab::Organism attempt = mother;
      born.clear();
      evolab::Rng cut(s);
      result = evolab::releaseBud(attempt, 0, born, tank.energon, tank.world, kCell,
                                  evolab::kTerrainHeightScale, 0, nextId, cut);
    }
    REQUIRE(result.born);
    newborn = born.front();
  }
  for (const float heading : {0.0f, 1.3f, 2.6f}) {
    INFO("heading " << heading);
    // The world's path: a body spawned from the file (spawnOrganismFromGenome; no store, so only
    // the structure is booked): a stand-in placenta runs the whole program, as if born.
    const evolab::Organism spawned =
        evolab::spawnOrganismFromGenome(file, 1, 0.0f, 0.0f, 1.0f, 0, 0, heading,
                                        evolab::kEntropyRate);
    // The same body: cells, sockets, frames, every axon (ends, sockets, bones), structure.
    const std::vector<std::string> diff = intrinsicDiff(spawned, newborn);
    for (const std::string& d : diff) {
      std::cout << "  [build 14] " << d << "\n";
    }
    CHECK(diff.empty());
    CHECK(spawned.nodes.size() == 4);
    CHECK(spawned.neuralAxons.size() == 12);
    // As if born: no starting store moved (a spawn's store is the world's, endowCampNodes: none
    // here), and its endowment is exactly the structure it holds.
    std::uint64_t held = 0;
    for (const evolab::SkeletonNode& n : spawned.nodes) {
      CHECK(n.store.empty());
      held += n.structuralMass;
    }
    for (const evolab::NeuralAxon& a : spawned.neuralAxons) {
      held += a.structuralMass;
    }
    CHECK(spawned.ledgerEndowment == held);
    CHECK(evolab::stem::ledgerImbalancedNodes(spawned) == 0);
    CHECK(evolab::stem::organismLedgerDrift(spawned) == 0);
    // Its first cell lies on the spawn point, facing the heading.
    const evolab::SkeletonNode* mouth = cellOfKind(spawned, NeuronType::Mouth);
    REQUIRE(mouth != nullptr);
    CHECK(mouth->worldX == Catch::Approx(0.0f).margin(1.0e-5f));
    CHECK(mouth->worldZ == Catch::Approx(0.0f).margin(1.0e-5f));
    // Every cell carries the file's plan, program included (D123).
    for (const evolab::SkeletonNode& n : spawned.nodes) {
      REQUIRE(n.plan != nullptr);
      CHECK(b::sameProgram(n.plan->program, file.program));
    }
    std::cout << "[build 14] heading " << heading << ": endowed " << spawned.ledgerEndowment
              << "; " << diff.size() << " differences from the placenta's newborn\n";
  }
  // The clean tank's spawn from the file (seedGenomeAt: the spawn pose laid out after): the same
  // four cells and twelve axons.
  evolab::testsupport::CleanTank tank;
  const std::uint32_t id = tank.seedGenome(file, 42);
  REQUIRE(id != 0);
  const evolab::Organism& body = *tank.population.findById(id);
  CHECK(body.nodes.size() == 4);
  CHECK(body.neuralAxons.size() == 12);
  CHECK(tank.population.energyAudit().drift() == 0);
}

// --- D181: gestation values in the recipes, adult values laid in by SETs ----------------------

namespace {

// Every template drive of a cell, flattened (template-major), for comparisons.
std::vector<int> drivesOf(const evolab::EnergyRegister& r) {
  std::vector<int> out;
  for (const evolab::RegisterTemplate& t : r.templates) {
    for (std::uint8_t d : t.drive) out.push_back(d);
  }
  return out;
}
std::vector<int> drivesOf(const evolab::ProgramCellValues& v) {
  std::vector<int> out;
  for (const evolab::SocketLevels& d : v.drives) {
    for (std::uint8_t x : d) out.push_back(x);
  }
  return out;
}

const evolab::ProgramCellValues* bornValues(const std::vector<evolab::ProgramCellValues>& born,
                                            std::uint32_t locusId) {
  for (const evolab::ProgramCellValues& v : born) {
    if (v.locusId == locusId) return &v;
  }
  return nullptr;
}

}  // namespace

TEST_CASE("build 15: D181, D191, D195, D196: a child is built on its gestation values (only the "
          "mouth pushes: its junctions at 63, the actuator's, perceptor's and computer's at 8; "
          "every bud-site, vent and flagellum valve 0; fill threshold 16); the launch reads full on "
          "them; the program's SETs lay in the adult drives and fill thresholds before BIRTH, each "
          "paid per bit",
          "[build-program][part][gate1]") {
  const double price = b::BuildMachine::instructionPrice(evolab::kEntropyRate);
  bool born = false;
  for (std::uint64_t attempt = 0; attempt < 20 && !born; ++attempt) {
    Gestating g(300 + attempt, true, kFunding);  // the placenta pays; head on LABEL wait
    const evolab::BudState& bud = g.parent.buds.front();
    const evolab::Genome plan = bud.genome;
    const std::vector<evolab::ProgramCellValues> adult = evolab::programBirthValues(plan);
    REQUIRE(adult.size() == 4);
    // Before the launch: every child cell holds its recipe's values, the gestation values: only
    // the mouth pushes (D195): the mouth's junctions driven at 63 in every template, the
    // actuator's, perceptor's and computer's at 8 (lround(63 / 8); was D192's computer 21 and 63
    // for the others); D196: every bud-site, vent and flagellum valve 0 in every template (no
    // budding, venting or swimming in the womb), whatever the kind, known by socket type; its fill
    // threshold the lenient 16 (D191), every other threshold the adult's.
    REQUIRE(static_cast<int>(evolab::gestationFillThreshold()) == 16);
    REQUIRE(static_cast<int>(evolab::gestationJunctionDrive(evolab::NeuronType::Mouth)) == 63);
    for (const evolab::NeuronType k : {evolab::NeuronType::Computer, evolab::NeuronType::Perceptor,
                                       evolab::NeuronType::Actuator}) {
      REQUIRE(static_cast<int>(evolab::gestationJunctionDrive(k)) == 8);
    }
    for (const evolab::NeuronType k : {evolab::NeuronType::Mouth, evolab::NeuronType::Computer,
                                       evolab::NeuronType::Perceptor, evolab::NeuronType::Actuator}) {
      for (const SocketType st : {SocketType::BudSite, SocketType::Vent, SocketType::Flagellum}) {
        REQUIRE(static_cast<int>(evolab::gestationSocketDrive(k, st)) == 0);  // D196
      }
      REQUIRE(evolab::gestationSocketDrive(k, SocketType::Junction) ==
              evolab::gestationJunctionDrive(k));
    }
    int computerJunctions = 0;
    int shutValves = 0;      // D196: bud-site, vent and flagellum valves held at 0 in gestation
    int shutRestores = 0;    // of those, the ones whose adult level is not 0 (a SET restores it)
    std::map<SocketType, int> shutByType;
    int mouthJunctions = 0;
    int nearZeroJunctions = 0;
    const std::size_t fillSlot = evolab::senseThresholdSlot(SenseBit::Fill);
    std::map<std::uint32_t, std::uint32_t> cellOfLocus;  // locus -> the child cell on the parent
    int setsExpected = 0;
    int bitsExpected = 0;
    int thresholdSetsExpected = 0;
    int thresholdBitsExpected = 0;
    int lenientReads = 0;
    for (std::size_t i = 0; i < plan.loci.size(); ++i) {
      const evolab::LocusGenes& recipe = plan.loci[i];
      const evolab::NeuronType kind = plan.morphology.loci[i].type;
      const int gestationDrive = kind == evolab::NeuronType::Mouth ? 63 : 8;  // D195, by kind
      const std::uint32_t cellId = bud.builtNodeIds[i];
      cellOfLocus[recipe.locusId] = cellId;
      const evolab::SkeletonNode* cell = g.parent.findNode(cellId);
      REQUIRE(cell != nullptr);
      const evolab::ProgramCellValues* a = bornValues(adult, recipe.locusId);
      REQUIRE(a != nullptr);
      REQUIRE(cell->energyRegister.templates.size() == a->drives.size());
      CHECK(drivesOf(cell->energyRegister) == drivesOf(recipe.energyRegister));
      for (std::size_t t = 0; t < a->drives.size(); ++t) {
        for (std::size_t s = 0; s < a->drives[t].size(); ++s) {
          const int have = cell->energyRegister.templates[t].drive[s];
          if (cell->socketTypes[s] == SocketType::Junction) {
            CHECK(have == gestationDrive);
            computerJunctions += kind == evolab::NeuronType::Computer ? 1 : 0;
            mouthJunctions += kind == evolab::NeuronType::Mouth ? 1 : 0;
            nearZeroJunctions += kind != evolab::NeuronType::Mouth ? 1 : 0;
          } else {
            CHECK(have == 0);  // D196: shut whatever its adult level
            ++shutValves;
            ++shutByType[cell->socketTypes[s]];
            shutRestores += a->drives[t][s] != 0 ? 1 : 0;
          }
          if (have != a->drives[t][s]) {
            ++setsExpected;
            bitsExpected += std::popcount(static_cast<unsigned>(have ^ a->drives[t][s]));
          }
        }
      }
      CHECK(cell->senseThresholds == recipe.senseThresholds);
      CHECK(static_cast<int>(cell->senseThresholds[fillSlot]) == 16);
      for (std::size_t k = 0; k < cell->senseThresholds.size(); ++k) {
        if (k != fillSlot) CHECK(cell->senseThresholds[k] == a->thresholds[k]);
      }
      // D194: built on its recipe's (gestation) store ceiling; a SET ceiling lays in the adult one
      // where they differ.
      CHECK(cell->storeCeiling == static_cast<std::uint32_t>(std::lround(recipe.storeCeiling)));
      if (cell->storeCeiling != a->ceiling) {
        ++setsExpected;
        bitsExpected += std::popcount(cell->storeCeiling ^ a->ceiling);
      }
      const int fillAdult = a->thresholds[fillSlot];
      if (fillAdult != 16) {
        ++setsExpected;
        ++thresholdSetsExpected;
        const int flipped = std::popcount(static_cast<unsigned>(16 ^ fillAdult));
        bitsExpected += flipped;
        thresholdBitsExpected += flipped;
      }
      // What the launch loop reads is the cell's fill bit on its own (gestation) threshold: a store
      // at a quarter of its capacity (level 16) reads full now, and would not on an adult threshold
      // above 16. On a copy of the parent, so nothing real moves.
      {
        evolab::Organism probe = g.parent;
        evolab::SkeletonNode* pc = probe.findNode(cellId);
        REQUIRE(pc != nullptr);
        const std::size_t cap = evolab::stem::cellCapacity(probe, *pc);
        const auto fillBit = [&](std::size_t units) {
          pc->store.assign(units, evolab::kNeuronConfidenceNeutral);
          return (evolab::stem::stemStateByte(probe, *pc) >> static_cast<int>(SenseBit::Fill)) & 1u;
        };
        const std::size_t quarter =
            static_cast<std::size_t>(std::ceil(static_cast<double>(cap) * 16.0 / 63.0));
        const long quarterLevel = std::lround(static_cast<float>(quarter) /
                                              static_cast<float>(cap) * 63.0f);
        const std::size_t below =
            static_cast<std::size_t>(std::floor(static_cast<double>(cap) * 15.0 / 63.0));
        CHECK(quarterLevel >= 16);
        CHECK(fillBit(quarter) == 1u);
        CHECK(fillBit(below) == 0u);  // level 15 at most: hungry
        if (fillAdult > quarterLevel) {
          pc->senseThresholds[fillSlot] = static_cast<std::uint8_t>(fillAdult);
          CHECK(fillBit(quarter) == 0u);  // on the adult threshold the same store is not full
          ++lenientReads;
        }
      }
    }
    CHECK(computerJunctions > 0);  // the computer was found by its kind and held 8
    CHECK(mouthJunctions > 0);     // the mouth held 63
    CHECK(nearZeroJunctions >= 9); // A, P and C: 3 junctions each, at least one template
    // D196: the kite's actuator vents and flagellum and its computer's bud site, every template.
    CHECK(shutByType[SocketType::Vent] >= 2);
    CHECK(shutByType[SocketType::Flagellum] >= 1);
    CHECK(shutByType[SocketType::BudSite] >= 1);
    CHECK(shutRestores > 0);  // some adult vent, flagellum or bud-site valve drives: a SET restores it
    CHECK(setsExpected > 0);
    CHECK(thresholdSetsExpected > 0);
    CHECK(lenientReads > 0);
    // The launch comes true; then the setters, each paid: the instruction price plus the entropy
    // rate per bit flipped (D69/D116), all entropy, nothing else moved.
    forceFill(g.parent, [](const evolab::SkeletonNode&) { return true; }, g.childCells);
    int sets = 0;
    int bits = 0;
    int thresholdSets = 0;
    int thresholdBits = 0;
    int bad = 0;
    for (int i = 0; i < 1000 && g.machine->nextLine() != g.birthLine; ++i) {
      const int line = g.machine->nextLine();
      const auto at = std::find_if(g.program.begin(), g.program.end(),
                                   [&](const b::Instruction& in) { return in.line == line; });
      REQUIRE(at != g.program.end());
      const Books before = books(g.parent, g.placentaId);
      REQUIRE(g.machine->step() == b::StepOutcome::Executed);
      const b::InstructionBill& bill = g.machine->lastBill();
      bad += checkBalance(before, books(g.parent, g.placentaId), bill, line);
      if (bill.op == b::Op::Set) {
        ++sets;
        bits += bill.bitsChanged;
        const double exact = price + bill.bitsChanged * static_cast<double>(evolab::kEntropyRate);
        CHECK(bill.ceiling == static_cast<std::uint64_t>(std::ceil(exact)));
        CHECK(bill.paid == bill.entropy);
        CHECK(bill.structure == 0u);
        CHECK(bill.moved == 0u);
        CHECK(bill.bitsChanged > 0);
        if (at->gene.kind == b::GeneKind::Threshold) {
          CHECK(at->gene.index == static_cast<int>(SenseBit::Fill));
          ++thresholdSets;
          thresholdBits += bill.bitsChanged;
        }
      }
    }
    REQUIRE(g.machine->nextLine() == g.birthLine);
    CHECK(bad == 0);
    CHECK(sets == setsExpected);
    CHECK(bits == bitsExpected);
    CHECK(thresholdSets == thresholdSetsExpected);
    CHECK(thresholdBits == thresholdBitsExpected);
    // Just before BIRTH: exactly the adult drives (the bud-site, vent and flagellum valves
    // included, D196) and thresholds.
    for (const auto& [locus, cellId] : cellOfLocus) {
      const evolab::SkeletonNode* cell = g.parent.findNode(cellId);
      REQUIRE(cell != nullptr);
      CHECK(drivesOf(cell->energyRegister) == drivesOf(*bornValues(adult, locus)));
      CHECK(cell->senseThresholds == bornValues(adult, locus)->thresholds);
      CHECK(cell->storeCeiling == bornValues(adult, locus)->ceiling);  // D194
    }
    REQUIRE(g.machine->step() == b::StepOutcome::Executed);  // BIRTH
    if (!g.machine->release().born) {
      continue;  // a colony (the cut fails at the entropy rate): try again
    }
    born = true;
    REQUIRE(g.newborns.size() == 1);
    const evolab::Organism& child = g.newborns.front();
    for (const auto& [locus, cellId] : cellOfLocus) {
      (void)cellId;
      const evolab::SkeletonNode* cell = child.findNode(locus);
      REQUIRE(cell != nullptr);
      CHECK(drivesOf(cell->energyRegister) == drivesOf(*bornValues(adult, locus)));
      CHECK(cell->senseThresholds == bornValues(adult, locus)->thresholds);
      CHECK(cell->senseThresholds[fillSlot] != 16);  // its adult threshold (32 at this seed)
    }
    // The child carries the plan: gestation values in its recipes, the SETs in its program, so
    // read back it is that plan (extractGenome reads a value the setters laid in as its recipe's;
    // the lineage is not read off a body).
    evolab::Genome read = evolab::extractGenome(child);
    read.lineage = child.nodes.front().plan->lineage;
    CHECK(evolab::genomeToJson(read) == evolab::genomeToJson(*child.nodes.front().plan));
    std::cout << "[build 15] born on attempt " << attempt << ": " << sets << " SETs flipped "
              << bits << " bits (" << thresholdSets << " threshold SETs, " << thresholdBits
              << " bits); D196: " << shutValves << " valves shut in gestation, " << shutRestores
              << " restored by a SET\n";
  }
  CHECK(born);
}

TEST_CASE("build 16: D181, D187, D191: the gen-0 spawn and a file spawn end on the adult values "
          "(drives and fill thresholds), run by their own SETs, and read back as their plan",
          "[build-program][part][gate1]") {
  for (const std::uint64_t seed : {42ull, 7ull, 2026ull}) {
    INFO("seed " << seed);
    const evolab::Organism body = spawnGen0(seed, 0.0f, 0.0f);
    REQUIRE(body.nodes.front().plan != nullptr);
    const evolab::Genome& plan = *body.nodes.front().plan;
    // The plan: recipes at the gestation values, one SET per valve whose seeded (adult) level is
    // not its gestation level, and one per cell whose adult fill threshold is not 16 (D191).
    const std::vector<evolab::ProgramCellValues> adult = evolab::programBirthValues(plan);
    REQUIRE(adult.size() == 4);
    int sets = 0;
    for (const b::Instruction& in : plan.program) sets += in.op == b::Op::Set ? 1 : 0;
    int differ = 0;
    for (std::size_t i = 0; i < plan.loci.size(); ++i) {
      const evolab::LocusGenes& recipe = plan.loci[i];
      const evolab::NeuronType kind = plan.morphology.loci[i].type;
      const evolab::SkeletonNode* cell = body.findNode(recipe.locusId);
      REQUIRE(cell != nullptr);
      const evolab::ProgramCellValues* a = bornValues(adult, recipe.locusId);
      REQUIRE(a != nullptr);
      // D195: the recipe's junctions at its kind's gestation drive (the mouth's 63, the
      // actuator's, perceptor's and computer's 8; was D192's computer 21, else 63).
      for (std::size_t t = 0; t < recipe.energyRegister.templates.size(); ++t) {
        for (std::size_t s = 0; s < recipe.socketTypes.size(); ++s) {
          if (recipe.socketTypes[s] == SocketType::Junction) {
            CHECK(static_cast<int>(recipe.energyRegister.templates[t].drive[s]) ==
                  (kind == evolab::NeuronType::Mouth ? 63 : 8));
          } else {
            CHECK(recipe.energyRegister.templates[t].drive[s] == 0);  // D196
          }
        }
      }
      // The body lives on its plan's adult values.
      CHECK(drivesOf(cell->energyRegister) == drivesOf(*a));
      CHECK(evolab::gestationValues(recipe, kind).energyRegister.templates.size() ==
            recipe.energyRegister.templates.size());
      const std::vector<int> r = drivesOf(recipe.energyRegister);
      const std::vector<int> d = drivesOf(*a);
      REQUIRE(r.size() == d.size());
      for (std::size_t k = 0; k < r.size(); ++k) differ += r[k] != d[k] ? 1 : 0;
      CHECK(drivesOf(evolab::gestationValues(recipe, kind).energyRegister) == r);  // gestation
      // D191: the recipe's fill threshold is the gestation 16; the body lives on its adult
      // thresholds (the seed's, 32), laid in by its SET.
      const std::size_t fill = evolab::senseThresholdSlot(SenseBit::Fill);
      CHECK(static_cast<int>(recipe.senseThresholds[fill]) == 16);
      CHECK(evolab::gestationValues(recipe, kind).senseThresholds == recipe.senseThresholds);
      CHECK(cell->senseThresholds == a->thresholds);
      CHECK(cell->senseThresholds == evolab::seedSenseThresholds());
      differ += a->thresholds[fill] != recipe.senseThresholds[fill] ? 1 : 0;
      // D194: and one SET ceiling per cell whose adult store ceiling is not its gestation one.
      differ += a->ceiling != static_cast<std::uint32_t>(std::lround(recipe.storeCeiling)) ? 1 : 0;
    }
    CHECK(sets == differ);
    CHECK(sets > 0);
    // Read back, it is its plan.
    CHECK(evolab::genomeToJson(evolab::extractGenome(body)) == evolab::genomeToJson(plan));
    // The same plan built as if born (a file spawn's path) ends on the same values.
    const evolab::Organism spawned = evolab::spawnOrganismFromGenome(
        plan, 9, 0.0f, 0.0f, 1.0f, 0, 0, 0.0f, evolab::kEntropyRate);
    REQUIRE(spawned.nodes.size() == 4);
    for (const evolab::SkeletonNode& n : spawned.nodes) {
      const evolab::SkeletonNode* ref = body.findNode(n.id);
      REQUIRE(ref != nullptr);
      CHECK(drivesOf(n.energyRegister) == drivesOf(ref->energyRegister));
      CHECK(n.senseThresholds == ref->senseThresholds);
    }
    CHECK(evolab::genomeToJson(evolab::extractGenome(spawned)) == evolab::genomeToJson(plan));
    std::cout << "[build 16] seed " << seed << ": " << sets << " SETs; plan " << plan.program.size()
              << " instructions\n";
  }
  // data/genomes/gen0-kite.json spawned from file: its recipes are gestation values (junctions at
  // 63 on the mouth, 8 on the actuator, perceptor and computer: D195) and the body ends on the
  // adult values.
  evolab::Genome file;
  REQUIRE(evolab::loadGenomeFile(std::string(EVOLAB_SOURCE_DIR) + "/data/genomes/gen0-kite.json",
                                 file));
  const evolab::Organism fromFile = evolab::spawnOrganismFromGenome(
      file, 1, 0.0f, 0.0f, 1.0f, 0, 0, 0.0f, evolab::kEntropyRate);
  REQUIRE(fromFile.nodes.size() == 4);
  const std::vector<evolab::ProgramCellValues> adult = evolab::programBirthValues(file);
  int fileComputerJunctions = 0;
  for (std::size_t i = 0; i < file.loci.size(); ++i) {
    const evolab::LocusGenes& recipe = file.loci[i];
    const bool computer = file.morphology.loci[i].type == evolab::NeuronType::Computer;
    for (std::size_t t = 0; t < recipe.energyRegister.templates.size(); ++t) {
      for (std::size_t s = 0; s < recipe.socketTypes.size(); ++s) {
        if (recipe.socketTypes[s] == SocketType::Junction) {
          CHECK(static_cast<int>(recipe.energyRegister.templates[t].drive[s]) ==
                (file.morphology.loci[i].type == evolab::NeuronType::Mouth ? 63 : 8));
          fileComputerJunctions += computer ? 1 : 0;
        } else {
          CHECK(recipe.energyRegister.templates[t].drive[s] == 0);  // D196
        }
      }
    }
    CHECK(static_cast<int>(recipe.senseThresholds[evolab::senseThresholdSlot(SenseBit::Fill)]) ==
          16);
    const evolab::SkeletonNode* cell = fromFile.findNode(recipe.locusId);
    REQUIRE(cell != nullptr);
    CHECK(drivesOf(cell->energyRegister) == drivesOf(*bornValues(adult, recipe.locusId)));
    CHECK(cell->senseThresholds == bornValues(adult, recipe.locusId)->thresholds);
    CHECK(cell->senseThresholds == evolab::seedSenseThresholds());
  }  CHECK(fileComputerJunctions == 6);  // 3 junctions x 2 templates
}

TEST_CASE("build 17: D194: a gestating cell's store ceiling is its recipe's; SET ceiling changes it, "
          "pays the price of change per bit flipped, and the fill bit reads against it",
          "[build-program][part][gate1]") {
  Gestating g(100, true, kFunding);
  const evolab::SkeletonNode* c = nullptr;
  for (std::uint32_t id : g.childCells) {
    if (g.parent.findNode(id)->neuron == NeuronType::Computer) c = g.parent.findNode(id);
  }
  REQUIRE(c != nullptr);
  const int computerR = g.library.cellRecipe("computer");
  REQUIRE(computerR >= 0);
  const evolab::LocusGenes* recipe = evolab::genomeLocusGenes(
      *g.library.genome, g.library.cells[static_cast<std::size_t>(computerR)].locusId);
  REQUIRE(recipe != nullptr);
  // Built on its recipe's ceiling: the gestation seed, its starting store (born full), and that is
  // its capacity (not the organism's cap-factor rule, ~345,600 B).
  const std::uint32_t gestation = evolab::gestationStoreCeiling(*recipe, NeuronType::Computer);
  CHECK(static_cast<std::uint32_t>(recipe->storeCeiling) == gestation);
  CHECK(c->storeCeiling == gestation);
  CHECK(evolab::capacity::storeCapacity(g.parent, *c) == gestation);
  CHECK(evolab::capacity::storeCapacity(g.parent, *c) <
        evolab::capacity::legacyStoreCeiling(NeuronType::Computer,
                                             g.parent.peripheralStoreCapFactor,
                                             g.parent.hubStoreCapFactor));
  const std::size_t store = c->store.size();
  REQUIRE(store > 0);
  REQUIRE(store <= gestation);  // what GROW moved, its hop loss gone
  const auto fillBit = [&]() {
    return (evolab::stem::stemStateByte(g.parent, *g.parent.findNode(c->id)) &
            (1u << static_cast<unsigned>(SenseBit::Fill))) != 0;
  };
  // Born (nearly) full: its fill reads full against its gestation ceiling.
  CHECK(fillBit());
  // SET ceiling to 8x its store: the same store now reads below its gestation fill threshold (16:
  // level lround(63 / 8) = 8); SET it back to the store: full again. Each pays the instruction
  // price plus the entropy rate per bit the ceiling flips (D69/D116); GE ceiling reads it.
  const b::GenePath ceiling{b::GeneKind::Ceiling, 0, 0};
  const auto big = static_cast<std::uint32_t>(8 * store);
  const auto popcount = [](std::uint32_t x) { return std::popcount(x); };
  const std::vector<int> expected = {popcount(gestation ^ big), 0,
                                     popcount(big ^ static_cast<std::uint32_t>(store))};
  b::BuildMachine m(g.parent, g.library,
                    {b::set(ceiling, static_cast<float>(big)),
                     b::ge(TestMode::If, ceiling, static_cast<float>(big)),
                     b::set(ceiling, static_cast<float>(store))},
                    c->id, computerR, 0);
  m.payFrom(g.placentaId, evolab::kEntropyRate, evolab::Rng(11));
  const double rate = evolab::kEntropyRate;
  int bad = 0;
  for (std::size_t i = 0; i < expected.size(); ++i) {
    const Books before = books(g.parent, g.placentaId);
    REQUIRE(m.step() == b::StepOutcome::Executed);
    const b::InstructionBill& bill = m.lastBill();
    bad += checkBalance(before, books(g.parent, g.placentaId), bill, 300 + static_cast<int>(i));
    const double exact = rate * (1.0 + expected[i]);
    CHECK(bill.bitsChanged == expected[i]);
    CHECK(bill.ceiling == static_cast<std::uint64_t>(std::ceil(exact)));
    CHECK(bill.entropy == bill.paid);
    if (i == 0) {
      CHECK(g.parent.findNode(c->id)->storeCeiling == big);
      CHECK(evolab::capacity::storeCapacity(g.parent, *g.parent.findNode(c->id)) == big);
      CHECK_FALSE(fillBit());
    } else if (i == 1) {
      CHECK(m.head().flag);  // GE ceiling: the cell's own ceiling is at least `big`
    }
  }
  CHECK(bad == 0);
  CHECK(g.parent.findNode(c->id)->storeCeiling == store);
  CHECK(fillBit());
  // A ceiling SET below 1 reflects at 1 (D64): SET -2 -> 4.
  b::BuildMachine low(g.parent, g.library, {b::set(ceiling, -2.0f)}, c->id, computerR, 0);
  REQUIRE(low.step() == b::StepOutcome::Executed);
  CHECK(g.parent.findNode(c->id)->storeCeiling == 4u);
}

TEST_CASE("build 18: D194, D195: gen-0 built as if born, and a file spawn, hold exactly the "
          "capacities the cap-factor rule (the mouth: its legacy rule at spawn) gave every cell; the "
          "plan's SET ceilings lay them in",
          "[build-program][part][gate1]") {
  // The capacity every cell had before D194 (the cap-factor rule; the mouth's symmorphosis
  // unchanged), on the body's own cap factors.
  const auto before = [](const evolab::Organism& o, const evolab::SkeletonNode& n) {
    const std::size_t rule = evolab::capacity::legacyStoreCeiling(
        n.neuron, o.peripheralStoreCapFactor, o.hubStoreCapFactor);
    return n.neuron == NeuronType::Mouth
               ? std::max(rule, evolab::stem::outboundDrainCapacity(o, n))
               : rule;
  };
  for (const std::uint64_t seed : {42ull, 7ull, 2026ull}) {
    INFO("seed " << seed);
    const evolab::Organism body = spawnGen0(seed, 0.0f, 0.0f);
    REQUIRE(body.nodes.size() == 4);
    for (const evolab::SkeletonNode& n : body.nodes) {
      INFO("cell " << n.id);
      CHECK(evolab::capacity::storeCapacity(body, n) == before(body, n));
      CHECK((n.storeCeiling > 0) == evolab::capacity::hasOwnStoreCeiling(n.neuron));
    }
    // Its plan: each computer, actuator and perceptor recipe at its gestation ceiling (its
    // starting store); the program leaves each at the body's ceiling by BIRTH (its SET ceiling).
    const evolab::Genome& plan = *body.nodes.front().plan;
    const std::vector<evolab::ProgramCellValues> born = evolab::programBirthValues(plan);
    int ceilingSets = 0;
    for (const b::Instruction& in : plan.program) {
      ceilingSets += in.op == b::Op::Set && in.gene.kind == b::GeneKind::Ceiling ? 1 : 0;
    }
    CHECK(ceilingSets == 4);  // D195: the mouth's too (was 3)
    for (std::size_t i = 0; i < plan.loci.size(); ++i) {
      const evolab::LocusGenes& recipe = plan.loci[i];
      const bool own = evolab::capacity::hasOwnStoreCeiling(plan.morphology.loci[i].type);
      const evolab::SkeletonNode* cell = body.findNode(recipe.locusId);
      REQUIRE(cell != nullptr);
      CHECK(static_cast<std::uint32_t>(recipe.storeCeiling) ==
            (own ? evolab::gestationStoreCeiling(recipe, plan.morphology.loci[i].type) : 0u));
      CHECK(bornValues(born, recipe.locusId)->ceiling == cell->storeCeiling);
    }
    // The plan spawned as if born (a file spawn's path): the same capacities.
    const evolab::Organism spawned = evolab::spawnOrganismFromGenome(
        plan, 9, 0.0f, 0.0f, 1.0f, 0, 0, 0.0f, evolab::kEntropyRate);
    REQUIRE(spawned.nodes.size() == 4);
    for (const evolab::SkeletonNode& n : spawned.nodes) {
      CHECK(evolab::capacity::storeCapacity(spawned, n) ==
            evolab::capacity::storeCapacity(body, *body.findNode(n.id)));
    }
  }
  // The genome files spawned: every computer, actuator and perceptor the capacity the file's cap
  // factors gave it. The mouth (D195): its adult SET ceiling. gen0-kite.json is the gen-0 spawn,
  // whose mouth is seeded by its legacy rule at spawn (the old capacity exactly); the two converted
  // files carry the measured seed (setAdultMouthCeiling: the rounded mean of the old moving
  // capacity over a fed life-1 run, room 42, rate 0.03): ind646 62, the stage-3 seed 68.
  const std::vector<std::pair<const char*, std::uint32_t>> files = {
      {"/data/genomes/gen0-kite.json", 0u},
      {"/data/genomes/library/stage2-pass1-ind646.v4.json", 62u},
      {"/data/genomes/library/stage3-seed-ind623-bud32.v4.json", 68u}};
  for (const auto& [path, mouthSeed] : files) {
    INFO(path);
    evolab::Genome file;
    REQUIRE(evolab::loadGenomeFile(std::string(EVOLAB_SOURCE_DIR) + path, file));
    const evolab::Organism o = evolab::spawnOrganismFromGenome(file, 1, 0.0f, 0.0f, 1.0f, 0, 0,
                                                               0.0f, evolab::kEntropyRate);
    REQUIRE(o.nodes.size() == 4);
    for (const evolab::SkeletonNode& n : o.nodes) {
      INFO("cell " << n.id);
      if (n.neuron == NeuronType::Mouth && mouthSeed > 0) {
        CHECK(evolab::capacity::storeCapacity(o, n) == mouthSeed);
      } else {
        CHECK(evolab::capacity::storeCapacity(o, n) == before(o, n));
      }
    }
  }
}

TEST_CASE("build 19: D195: the mouth's store ceiling is its recipe's in gestation (at least one "
          "channel) and its adult SET value after the launch; the fill bit reads against it; a "
          "mouth with none keeps its legacy rule",
          "[build-program][part][gate1]") {
  Gestating g(100, true, kFunding);  // the placenta pays; head on LABEL wait
  const evolab::BudState& bud = g.parent.buds.front();
  const evolab::Genome plan = bud.genome;
  const std::vector<evolab::ProgramCellValues> adult = evolab::programBirthValues(plan);
  REQUIRE(adult.size() == 4);
  std::uint32_t mouthId = 0;
  const evolab::LocusGenes* recipe = nullptr;
  for (std::size_t i = 0; i < plan.loci.size(); ++i) {
    if (plan.morphology.loci[i].type == NeuronType::Mouth) {
      mouthId = bud.builtNodeIds[i];
      recipe = &plan.loci[i];
    }
  }
  REQUIRE(recipe != nullptr);
  REQUIRE(evolab::capacity::hasOwnStoreCeiling(NeuronType::Mouth));
  // The gestation ceiling: max(starting store, one axon channel), derived (no new constant).
  const std::uint32_t gestation = evolab::gestationStoreCeiling(*recipe, NeuronType::Mouth);
  CHECK(gestation == std::max(static_cast<std::uint32_t>(std::max(1L, std::lround(recipe->startingStore))),
                              evolab::kAxonChannelCapacity));
  CHECK(static_cast<std::uint32_t>(std::lround(recipe->storeCeiling)) == gestation);
  const std::uint32_t adultCeiling = bornValues(adult, recipe->locusId)->ceiling;
  REQUIRE(adultCeiling > 0);
  REQUIRE(adultCeiling != gestation);  // so the SET is there and the bit test below means something
  const auto mouth = [&]() -> evolab::SkeletonNode& { return *g.parent.findNode(mouthId); };
  const auto fillOn = [&](evolab::Organism& o, evolab::SkeletonNode& n, std::size_t units) {
    n.store.assign(units, evolab::kNeuronConfidenceNeutral);
    return (evolab::stem::stemStateByte(o, n) >> static_cast<int>(SenseBit::Fill)) & 1u;
  };
  // In gestation: its capacity is its recipe's ceiling, whatever its axons drain (no symmorphosis).
  CHECK(mouth().storeCeiling == gestation);
  CHECK(evolab::capacity::storeCapacity(g.parent, mouth()) == gestation);
  const std::size_t fillSlot = evolab::senseThresholdSlot(SenseBit::Fill);
  {
    evolab::Organism probe = g.parent;
    evolab::SkeletonNode& m = *probe.findNode(mouthId);
    const int threshold = m.senseThresholds[fillSlot];
    const auto atLevel = [&](int level, std::uint32_t cap) {
      return static_cast<std::size_t>(std::ceil(static_cast<double>(cap) * level / 63.0));
    };
    CHECK(fillOn(probe, m, gestation) == 1u);  // at its ceiling: full
    CHECK(fillOn(probe, m, atLevel(threshold, gestation)) == 1u);
    CHECK(fillOn(probe, m, atLevel(threshold, gestation) - 2) == 0u);
  }
  // The launch comes true; the SETs run; just before BIRTH the mouth holds its adult ceiling.
  forceFill(g.parent, [](const evolab::SkeletonNode&) { return true; }, g.childCells);
  for (int i = 0; i < 1000 && g.machine->nextLine() != g.birthLine; ++i) {
    REQUIRE(g.machine->step() == b::StepOutcome::Executed);
  }
  REQUIRE(g.machine->nextLine() == g.birthLine);
  CHECK(mouth().storeCeiling == adultCeiling);
  CHECK(evolab::capacity::storeCapacity(g.parent, mouth()) == adultCeiling);
  {
    // The fill bit now reads the same store against the adult ceiling.
    evolab::Organism probe = g.parent;
    evolab::SkeletonNode& m = *probe.findNode(mouthId);
    const int threshold = m.senseThresholds[fillSlot];
    const auto need = static_cast<std::size_t>(
        std::ceil(static_cast<double>(adultCeiling) * threshold / 63.0));
    CHECK(fillOn(probe, m, std::min<std::size_t>(adultCeiling, need + 1)) == 1u);
    CHECK(fillOn(probe, m, need > 2 ? need - 2 : 0) == 0u);
  }
  // A mouth with no ceiling of its own (0: a hand-built body) keeps the legacy rule: symmorphosis,
  // at least the peripheral floor.
  {
    evolab::Organism probe = g.parent;
    evolab::SkeletonNode& m = *probe.findNode(mouthId);
    m.storeCeiling = 0;
    CHECK(evolab::capacity::storeCapacity(probe, m) ==
          evolab::capacity::legacyMouthCeiling(probe, m));
    CHECK(evolab::capacity::legacyMouthCeiling(probe, m) ==
          std::max(evolab::capacity::legacyStoreCeiling(NeuronType::Mouth,
                                                       probe.peripheralStoreCapFactor,
                                                       probe.hubStoreCapFactor),
                   evolab::stem::outboundDrainCapacity(probe, m)));
  }
  std::cout << "[build 19] mouth ceiling: gestation " << gestation << ", adult " << adultCeiling
            << "\n";
}

TEST_CASE("build 20: D195: a program genome of the seed before (D192's valves, no mouth ceiling) "
          "upgraded keeps its program and every value at BIRTH; its recipes hold the D195 seed",
          "[build-program][part][gate1]") {
  for (const std::uint64_t seed : {42ull, 7ull}) {
    INFO("seed " << seed);
    const evolab::Organism body = spawnGen0(seed, 0.0f, 0.0f);
    // A genome as a /5 file held it: D192's valve seed (the computer's junctions 21, the others
    // 63) and no mouth ceiling; its program as the general rule wrote it.
    evolab::Genome old = *body.nodes.front().plan;
    for (std::size_t i = 0; i < old.loci.size(); ++i) {
      const NeuronType kind = old.morphology.loci[i].type;
      evolab::LocusGenes& cell = old.loci[i];
      if (kind == NeuronType::Mouth) cell.storeCeiling = 0.0f;
      for (evolab::RegisterTemplate& t : cell.energyRegister.templates) {
        for (std::size_t s = 0; s < t.drive.size() && s < cell.socketTypes.size(); ++s) {
          if (cell.socketTypes[s] == SocketType::Junction) {
            t.drive[s] = kind == NeuronType::Computer ? 21 : 63;
          }
        }
      }
    }
    // ... and no SET ceiling for the mouth: its SET is replaced by a repeat of the SET
    // threshold[fill] just before it (a no-op on every value), so the program keeps its length.
    std::uint32_t mouthLocus = 0;
    for (std::size_t i = 0; i < old.loci.size(); ++i) {
      if (old.morphology.loci[i].type == NeuronType::Mouth) mouthLocus = old.loci[i].locusId;
    }
    {
      const std::vector<evolab::ProgramCellValues> v = evolab::programBirthValues(old);
      int replaced = 0;
      for (std::size_t k = 1; k < old.program.size(); ++k) {
        if (old.program[k].op != b::Op::Set || old.program[k].gene.kind != b::GeneKind::Ceiling) {
          continue;
        }
        evolab::Genome probe = old;
        probe.program[k].value += 4096.0f;
        if (bornValues(evolab::programBirthValues(probe), mouthLocus)->ceiling ==
            bornValues(v, mouthLocus)->ceiling) {
          continue;
        }
        REQUIRE(old.program[k - 1].op == b::Op::Set);
        REQUIRE(old.program[k - 1].gene.kind == b::GeneKind::Threshold);
        const int line = old.program[k].line;
        old.program[k] = old.program[k - 1];
        old.program[k].line = line;
        ++replaced;
        break;  // the mouth's one SET ceiling
      }
      REQUIRE(replaced == 1);
    }
    const std::vector<evolab::ProgramCellValues> before = evolab::programBirthValues(old);
    REQUIRE(before.size() == 4);
    REQUIRE(bornValues(before, mouthLocus)->ceiling == 0u);  // as a /5 file: none
    evolab::Genome up = old;
    const evolab::ProgramConversion conv = evolab::upgradeProgramGenome(up);
    INFO(conv.why);
    REQUIRE(conv.converted);
    // The old program is kept: the upgrade only inserts before BIRTH.
    REQUIRE(up.program.size() > old.program.size());
    const std::size_t birth = old.program.size() - 1;
    for (std::size_t k = 0; k < birth; ++k) {
      CHECK(b::sameProgram({up.program[k]}, {old.program[k]}));
    }
    CHECK(up.program.back().op == b::Op::Birth);
    // The recipes: only the mouth pushes (63; the others 8), the mouth's gestation ceiling.
    for (std::size_t i = 0; i < up.loci.size(); ++i) {
      const NeuronType kind = up.morphology.loci[i].type;
      const evolab::LocusGenes& cell = up.loci[i];
      for (const evolab::RegisterTemplate& t : cell.energyRegister.templates) {
        for (std::size_t s = 0; s < t.drive.size() && s < cell.socketTypes.size(); ++s) {
          if (cell.socketTypes[s] == SocketType::Junction) {
            CHECK(static_cast<int>(t.drive[s]) == (kind == NeuronType::Mouth ? 63 : 8));
          }
        }
      }
      if (kind == NeuronType::Mouth) {
        CHECK(static_cast<std::uint32_t>(cell.storeCeiling) ==
              evolab::gestationStoreCeiling(cell, NeuronType::Mouth));
      }
      CHECK(cell.senseThresholds == old.loci[i].senseThresholds);  // thresholds untouched
    }
    // Every value at BIRTH is the one it was; the mouth's ceiling (none before) the old rule at the
    // axon genes' feed weights, which is the mouth's capacity on the spawned body.
    const std::vector<evolab::ProgramCellValues> after = evolab::programBirthValues(up);
    REQUIRE(after.size() == before.size());
    for (std::size_t i = 0; i < after.size(); ++i) {
      const evolab::ProgramCellValues& was = *bornValues(before, after[i].locusId);
      CHECK(after[i].drives == was.drives);
      CHECK(after[i].types == was.types);
      CHECK(after[i].thresholds == was.thresholds);
      const evolab::SkeletonNode* cell = body.findNode(after[i].locusId);
      REQUIRE(cell != nullptr);
      if (cell->neuron == NeuronType::Mouth) {
        CHECK(after[i].ceiling == evolab::capacity::legacyMouthCeiling(body, *cell));
      } else {
        CHECK(after[i].ceiling == was.ceiling);
      }
    }
    // The upgraded genome built as if born lives on exactly those values.
    const evolab::Organism spawned = evolab::spawnOrganismFromGenome(
        up, 9, 0.0f, 0.0f, 1.0f, 0, 0, 0.0f, evolab::kEntropyRate);
    REQUIRE(spawned.nodes.size() == 4);
    for (const evolab::SkeletonNode& n : spawned.nodes) {
      const evolab::ProgramCellValues& v = *bornValues(after, n.id);
      CHECK(drivesOf(n.energyRegister) == drivesOf(v));
      CHECK(n.storeCeiling == v.ceiling);
    }
    // setAdultMouthCeiling (the measured seed) changes the one SET that lays it in.
    evolab::Genome seeded = up;
    REQUIRE(evolab::setAdultMouthCeiling(seeded, 62));
    for (const evolab::ProgramCellValues& v : evolab::programBirthValues(seeded)) {
      const evolab::ProgramCellValues& u = *bornValues(after, v.locusId);
      const bool isMouth = body.findNode(v.locusId)->neuron == NeuronType::Mouth;
      CHECK(v.ceiling == (isMouth ? 62u : u.ceiling));
      CHECK(v.drives == u.drives);
    }
    std::cout << "[build 20] seed " << seed << ": program " << old.program.size() << " -> "
              << up.program.size() << " instructions\n";
  }
}

TEST_CASE("build 21: D196: a program genome of the seed before (its bud-site, vent and flagellum "
          "valves driving in gestation, no SETs for them) upgraded shuts them in its recipes and "
          "restores every one before BIRTH, keeping every value at BIRTH",
          "[build-program][part][gate1]") {
  for (const std::uint64_t seed : {42ull, 7ull}) {
    INFO("seed " << seed);
    const evolab::Organism body = spawnGen0(seed, 0.0f, 0.0f);
    const evolab::Genome plan = *body.nodes.front().plan;
    const std::vector<evolab::ProgramCellValues> adult = evolab::programBirthValues(plan);
    REQUIRE(adult.size() == 4);
    // The genome as a file written before D196 held it: each recipe's bud-site, vent and flagellum
    // drives at their adult levels, and no SET drive for any of them (each SET drive whose value
    // decides such a valve at BIRTH, found by the dry run, is taken out; a SET drive moves no
    // pointer, so the walk is unchanged).
    evolab::Genome old = plan;
    std::map<std::uint32_t, std::size_t> recipeOf;
    for (std::size_t i = 0; i < old.loci.size(); ++i) recipeOf[old.loci[i].locusId] = i;
    int shutWithAdult = 0;  // valves (template, socket) of these types whose adult level is not 0
    for (const evolab::ProgramCellValues& v : adult) {
      evolab::LocusGenes& cell = old.loci[recipeOf.at(v.locusId)];
      for (std::size_t t = 0; t < v.drives.size(); ++t) {
        for (std::size_t s = 0; s < v.drives[t].size() && s < cell.socketTypes.size(); ++s) {
          if (cell.socketTypes[s] == SocketType::Junction) continue;
          REQUIRE(cell.energyRegister.templates[t].drive[s] == 0);  // the D196 seed
          cell.energyRegister.templates[t].drive[s] = v.drives[t][s];
          shutWithAdult += v.drives[t][s] != 0 ? 1 : 0;
        }
      }
    }
    REQUIRE(shutWithAdult > 0);
    std::vector<std::size_t> drop;
    for (std::size_t k = 0; k < old.program.size(); ++k) {
      const b::Instruction& in = old.program[k];
      if (in.op != b::Op::Set || in.gene.kind != b::GeneKind::Drive) continue;
      evolab::Genome probe = old;
      probe.program[k].value = in.value == 0.0f ? 1.0f : 0.0f;
      bool nonJunction = false;
      for (const evolab::ProgramCellValues& v : evolab::programBirthValues(probe)) {
        const evolab::ProgramCellValues& a = *bornValues(adult, v.locusId);
        for (std::size_t t = 0; t < v.drives.size(); ++t) {
          for (std::size_t s = 0; s < v.drives[t].size(); ++s) {
            if (v.drives[t][s] != a.drives[t][s] && a.types[s] != SocketType::Junction) {
              nonJunction = true;
            }
          }
        }
      }
      if (nonJunction) drop.push_back(k);
    }
    REQUIRE(static_cast<int>(drop.size()) == shutWithAdult);  // one SET per such valve
    for (auto it = drop.rbegin(); it != drop.rend(); ++it) {
      old.program.erase(old.program.begin() + static_cast<std::ptrdiff_t>(*it));
    }
    for (std::size_t k = 0; k < old.program.size(); ++k) old.program[k].line = static_cast<int>(k) + 1;
    const std::vector<evolab::ProgramCellValues> before = evolab::programBirthValues(old);
    REQUIRE(before.size() == 4);
    for (const evolab::ProgramCellValues& v : before) {
      CHECK(v.drives == bornValues(adult, v.locusId)->drives);  // the same adult as the plan
    }
    // Upgraded: the program kept up to BIRTH, the recipes shut, the SETs restored before BIRTH.
    evolab::Genome up = old;
    const evolab::ProgramConversion conv = evolab::upgradeProgramGenome(up);
    INFO(conv.why);
    REQUIRE(conv.converted);
    const std::size_t birth = old.program.size() - 1;
    for (std::size_t k = 0; k < birth; ++k) {
      CHECK(b::sameProgram({up.program[k]}, {old.program[k]}));
    }
    CHECK(up.program.back().op == b::Op::Birth);
    int added = 0;
    for (std::size_t k = birth; k < up.program.size(); ++k) {
      added += up.program[k].op == b::Op::Set && up.program[k].gene.kind == b::GeneKind::Drive;
    }
    CHECK(added == shutWithAdult);
    for (const evolab::LocusGenes& cell : up.loci) {
      for (const evolab::RegisterTemplate& t : cell.energyRegister.templates) {
        for (std::size_t s = 0; s < t.drive.size() && s < cell.socketTypes.size(); ++s) {
          if (cell.socketTypes[s] != SocketType::Junction) CHECK(t.drive[s] == 0);
        }
      }
    }
    const std::vector<evolab::ProgramCellValues> after = evolab::programBirthValues(up);
    REQUIRE(after.size() == before.size());
    for (const evolab::ProgramCellValues& v : after) {
      const evolab::ProgramCellValues& was = *bornValues(before, v.locusId);
      CHECK(v.drives == was.drives);
      CHECK(v.types == was.types);
      CHECK(v.thresholds == was.thresholds);
      CHECK(v.ceiling == was.ceiling);
    }
    // Upgraded again, nothing changes (a /6 file already on the seeds).
    evolab::Genome twice = up;
    REQUIRE(evolab::upgradeProgramGenome(twice).converted);
    CHECK(evolab::genomeToJson(twice) == evolab::genomeToJson(up));
    // Built as if born, it lives on those values.
    const evolab::Organism spawned = evolab::spawnOrganismFromGenome(
        up, 9, 0.0f, 0.0f, 1.0f, 0, 0, 0.0f, evolab::kEntropyRate);
    REQUIRE(spawned.nodes.size() == 4);
    for (const evolab::SkeletonNode& n : spawned.nodes) {
      CHECK(drivesOf(n.energyRegister) == drivesOf(*bornValues(after, n.id)));
    }
    std::cout << "[build 21] seed " << seed << ": " << shutWithAdult << " valves shut; program "
              << old.program.size() << " -> " << up.program.size() << " instructions\n";
  }
}

TEST_CASE("build 22: D212: a head building a bud stays on its own bud: a move onto any other cell "
          "fizzles and the cursor stays; a head with no bud is not confined",
          "[build-program][part][gate1]") {
  // build 7's bud: a gen-0 kite with a bud started at its computer's bud site; its placenta's
  // socket 0 holds the cord to the parent's hub.
  const evolab::Organism ref = spawnGen0(42, 0.0f, 0.0f);
  evolab::Organism parent = ref;
  evolab::Rng rng(3);
  evolab::ParthenogenesisPassOptions options;
  options.forceBudStart = true;
  options.copyRates = evolab::GenomeCopyRates{0.0f, 0.0f};
  REQUIRE(evolab::initiateBud(parent, parent.computerNodeId, kCell, 0, evolab::kEntropyRate, rng,
                              options));
  const std::uint32_t placentaId = parent.buds.front().placentaNodeId;
  const std::uint32_t hubId = parent.buds.front().hubNodeId;
  REQUIRE(parent.findNode(hubId) != nullptr);
  const evolab::Genome g4 = converted(parent.buds.front().genome);
  const b::PartsLibrary lib = b::partsLibraryFromGenome(g4);
  const int placentaR = lib.cellRecipe("placenta");
  // Lines 1-3 (PTR, GROW the mouth, TO it), then BACK twice: to the placenta (its own), then
  // across the cord to the parent's hub (not its own: fizzles).
  const b::Program p = {g4.program[0], g4.program[1], g4.program[2], b::back(), b::back()};
  {
    evolab::Organism body = parent;
    b::BuildMachine m(body, lib, p, placentaId, placentaR, 0);
    b::Gestation g;
    g.budIndex = 0;
    m.bindGestation(g);
    for (int i = 0; i < 3; ++i) {
      REQUIRE(m.step() == b::StepOutcome::Executed);
    }
    const std::uint32_t mouth = m.head().cursor;
    CHECK(mouth != placentaId);
    CHECK(b::budOwnsCell(body.buds.front(), mouth));  // the bud's GROW built it
    CHECK(b::budOwnsCell(body.buds.front(), placentaId));
    CHECK_FALSE(b::budOwnsCell(body.buds.front(), hubId));
    CHECK_FALSE(b::budOwnsCell(body.buds.front(), 0));
    REQUIRE(m.step() == b::StepOutcome::Executed);
    CHECK(m.head().cursor == placentaId);  // BACK onto its own placenta
    CHECK(m.fizzled() == 0);
    const std::uint8_t pointer = m.head().pointer;
    REQUIRE(m.step() == b::StepOutcome::Executed);
    CHECK(m.fizzled() == 1);  // BACK onto the parent's hub fizzles
    CHECK(m.head().cursor == placentaId);
    CHECK(m.head().pointer == pointer);
  }
  {
    // The same program on a head bound to no bud: the last BACK walks onto the hub.
    evolab::Organism body = parent;
    b::BuildMachine m(body, lib, p, placentaId, placentaR, 0);
    m.run(5);
    CHECK(m.head().cursor == hubId);
    CHECK(m.fizzled() == 0);
  }
}

TEST_CASE("build 23: D238: SEP pays the instruction price and does nothing else; no jump targets it",
          "[build-program][part][gate1]") {
  // A test-authored program on the built bud's mouth, paid by the placenta (as build 10's tests and
  // loops): KIND sets the flag, then SEPs; each SEP must leave the head (cursor, pointer, flag) and
  // the body as they were, move the head on by one, and pay only the instruction price, as LABEL.
  Gestating g(100, true, kFunding);
  std::uint32_t mouthId = 0;
  for (std::uint32_t id : g.childCells) {
    if (g.parent.findNode(id)->neuron == NeuronType::Mouth) mouthId = id;
  }
  REQUIRE(mouthId != 0);
  const double price = b::BuildMachine::instructionPrice(evolab::kEntropyRate);
  b::Program program = {b::kind(TestMode::If, NeuronType::Mouth), b::sep(), b::ptr(1), b::sep(),
                        b::kind(TestMode::If, NeuronType::Actuator), b::sep(), b::label(5)};
  constexpr int kRun = 300;
  for (int i = 0; i < kRun; ++i) program.push_back(b::sep());
  b::BuildMachine m(g.parent, g.library, program, mouthId, g.library.cellRecipe("mouth"), 0);
  m.payFrom(g.placentaId, evolab::kEntropyRate, evolab::Rng(5));
  int bad = 0;
  int seps = 0;
  std::uint64_t sepEntropy = 0;
  std::uint64_t labelCeiling = 0;
  const std::size_t cells = g.parent.nodes.size();
  const std::size_t axons = g.parent.neuralAxons.size();
  bool flagSeenTrue = false;
  bool flagSeenFalse = false;
  while (m.head().pc < static_cast<int>(program.size())) {
    const auto before = m.head();
    const int fizzledBefore = m.fizzled();
    const Books booksBefore = books(g.parent, g.placentaId);
    REQUIRE(m.step() == b::StepOutcome::Executed);
    const b::InstructionBill& bill = m.lastBill();
    bad += checkBalance(booksBefore, books(g.parent, g.placentaId), bill, 300 + m.lastPc());
    if (bill.op == b::Op::Label) labelCeiling = bill.ceiling;
    if (bill.op != b::Op::Sep) continue;
    ++seps;
    sepEntropy += bill.entropy;
    CHECK(bill.structure == 0u);
    CHECK(bill.moved == 0u);
    CHECK(bill.bitsChanged == 0);
    CHECK(bill.ceiling == static_cast<std::uint64_t>(std::ceil(price)));
    CHECK(bill.paid == bill.entropy);
    CHECK(bill.paid <= 1u);
    CHECK(m.head().pc == before.pc + 1);  // falls through: on to the next instruction
    CHECK(m.head().cursor == before.cursor);
    CHECK(m.head().pointer == before.pointer);
    CHECK(m.head().flag == before.flag);
    CHECK(m.head().loopMarks == before.loopMarks);
    CHECK(m.fizzled() == fizzledBefore);  // never a fizzle
    CHECK(g.parent.nodes.size() == cells);
    CHECK(g.parent.neuralAxons.size() == axons);
    (before.flag ? flagSeenTrue : flagSeenFalse) = true;
  }
  CHECK(bad == 0);
  CHECK(seps == kRun + 3);
  CHECK(flagSeenTrue);
  CHECK(flagSeenFalse);
  CHECK(labelCeiling == static_cast<std::uint64_t>(std::ceil(price)));  // a SEP's ceiling is LABEL's
  CHECK(m.head().pointer == 1);  // only the PTR moved it
  // The instruction price by stochastic rounding: 0.03 a SEP, about 9 units over 303 (binomial).
  const double expect = price * seps;
  std::cout << "[build 23] " << seps << " SEPs paid " << sepEntropy << " units of entropy (expected "
            << expect << ")\n";
  CHECK(std::fabs(static_cast<double>(sepEntropy) - expect) <
        5.0 * std::sqrt(seps * price * (1.0 - price)));

  // No jump targets a SEP (its template field is 0, the complement of 1111, but it is no LABEL):
  // JMP 1111 with only a SEP after it fizzles; the head goes on through the SEP.
  CHECK(b::findLabel({b::jmp(0xF), b::sep()}, 0, 0xF) == -1);
  CHECK(b::findLabel({b::jmp(0xF), b::sep(), b::label(0)}, 0, 0xF) == 2);
  {
    b::BuildMachine free(g.parent, g.library, {b::jmp(0xF), b::sep(), b::ptr(1)}, mouthId,
                         g.library.cellRecipe("mouth"), 0);
    CHECK(free.costMode() == b::CostMode::Free);
    free.run(10);
    CHECK(free.executed() == 3);
    CHECK(free.fizzled() == 1);  // the JMP
    CHECK(free.head().pointer == 1);
  }
  // Read and written as the word SEP, no arguments.
  {
    evolab::Genome genome = *g.library.genome;
    genome.program = {b::sep(), b::birth()};
    evolab::Genome back;
    std::string error;
    const std::string text = evolab::genomeToJson(genome);
    CHECK(text.find("\"SEP\"") != std::string::npos);
    REQUIRE(evolab::genomeFromJson(text, back, &error));
    CHECK(b::sameProgram(back.program, genome.program));
  }
}
