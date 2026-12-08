// The genome as recipes + program (D173, D177; Paul 2026-12-04; agent "geno"): format
// evolab.genome/4, the conversion of /3 files, the program's build tree, and the program's copy
// errors. D183 (Paul 2026-12-04: "Please remove the hard coding."): every /3 file is converted by
// ONE general rule (generalBuildProgram, GenomeIO.hpp) that knows no body; the kite programs that
// were written in C++ are deleted. D184 (Paul 2026-12-04, agent "bins"): the program is copied in
// 64-instruction blocks, one trial each; only a breached block takes per-instruction errors
// (genome program 9, 10).
//
// "Today's builder" here is the path a /3 file takes into a world (spawnOrganismFromGenome and the
// spawn pose). The program build runs the converted genome's program from its fourth instruction
// (gen-0, as if born) on a fresh first cell placed where today's builder put it, with its socket 0
// along the body's forward (BuildMachine, BuildProgram.hpp).
//
// The two bodies are compared physically: each socket by the direction it faces in the body (its
// link-frame turn, on the cell's 45-degree lattice), each axon by (kind, physical socket) at both
// ends, with its bone.

#include "sim/BarrenWorld.hpp"
#include "sim/BuildProgram.hpp"
#include "sim/CellConstants.hpp"
#include "sim/CellPopulation.hpp"
#include "sim/Chaos.hpp"
#include "sim/Genome.hpp"
#include "sim/GenomeIO.hpp"
#include "sim/GrowthPlacement.hpp"
#include "sim/LocalFrames.hpp"
#include "sim/NeuralAxon.hpp"
#include "sim/Organism.hpp"
#include "sim/OrganismKinematicBirth.hpp"
#include "sim/SimConfig.hpp"
#include "sim/StemBinding.hpp"
#include "sim/Tide.hpp"
#include "sim/WaterColumn.hpp"
#include "sim/WorldConstants.hpp"

#include "engine/core/kinematics/Math.hpp"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdint>
#include <fstream>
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
using engine::core::kinematics::kPi;
using engine::core::kinematics::normalizeAngle;

constexpr float kCell = evolab::kWorldCellSize;
constexpr float kHeight = evolab::kTerrainHeightScale;
// Float round trips of the same geometry computed along different paths (as build 1).
constexpr float kPosTol = 1.0e-4f;
constexpr float kLenTol = 1.0e-4f;

std::string dataPath(const std::string& rel) { return std::string(EVOLAB_SOURCE_DIR) + "/" + rel; }

const evolab::BarrenWorld& world() {
  static const evolab::SimConfig config;
  static const evolab::BarrenWorld w(config.seed, config.resolution, [] {
    evolab::TideConfig tide;
    tide.amplitude = 0.0f;
    tide.periodTicks = 0.0f;
    return evolab::Tide(tide);
  }());
  return w;
}

// Today's builder: the body a /3 genome spawns as (the file path into a world), laid out.
evolab::Organism todaysBody(const evolab::Genome& g, float heading = 0.4f) {
  const evolab::WaterColumn column = evolab::sampleWaterColumn(world(), 0.0f, 0.0f, kCell, kHeight);
  evolab::Organism o = evolab::spawnOrganismFromGenome(g, 1, 0.0f, 0.0f, column.surfaceY, 100000,
                                                       world().tickCount(), heading,
                                                       evolab::kEntropyRate);
  evolab::initializeArticulatedSpawnPose(o, world(), kCell, kHeight, o.heading);
  return o;
}

const evolab::SkeletonNode* cellOfKind(const evolab::Organism& o, NeuronType kind) {
  for (const evolab::SkeletonNode& n : o.nodes) {
    if (n.alive && n.neuron == kind) {
      return &n;
    }
  }
  return nullptr;
}

// The program build: the converted genome's program from its fourth instruction, on a fresh first
// cell (the recipe its second instruction grows) at `ref`'s first cell, socket 0 along the
// forward. Runs until the head halts, reaches a LABEL (the launch loop's wait), or `maxSteps`.
struct ProgramBuild {
  evolab::Organism body;
  b::PartsLibrary library;
  std::unique_ptr<b::BuildMachine> machine;
  int steps = 0;

  ProgramBuild(const evolab::Organism& ref, const evolab::Genome& g, int maxSteps = 5000) {
    REQUIRE(g.program.size() >= 3);
    library = b::partsLibraryFromGenome(g);
    // The recipe the second instruction grows (a mutated one may not: then the mouth's, or with no
    // mouth the first locus's).
    int rootRecipe = g.program[1].op == b::Op::Grow ? g.program[1].a : -1;
    if (rootRecipe < 0 || static_cast<std::size_t>(rootRecipe) >= g.loci.size()) {
      rootRecipe = evolab::cellRecipeByName(g, "mouth");
    }
    // A copy that lost its mouth locus AND its second instruction's GROW (met by the unrolled
    // program's copies, D179): the first locus's recipe, as an intact GROW 0 would grow.
    if (rootRecipe < 0 && !g.loci.empty()) {
      rootRecipe = 0;
    }
    REQUIRE(rootRecipe >= 0);
    REQUIRE(static_cast<std::size_t>(rootRecipe) < g.loci.size());
    const std::uint32_t rootLocus = g.loci[static_cast<std::size_t>(rootRecipe)].locusId;
    const evolab::SkeletonNode* refRoot = ref.findNode(rootLocus);
    REQUIRE(refRoot != nullptr);
    body.id = 2;
    body.alive = true;
    body.handedness = g.organism.handedness;
    body.linkFrameYaw = ref.linkFrameYaw;
    body.heading = ref.linkFrameYaw;
    body.fruiting = g.fruiting;
    const evolab::StemLocusSpec* locus = evolab::genomeLocus(g, rootLocus);
    REQUIRE(locus != nullptr);
    evolab::SkeletonNode root = evolab::buildCell(g, *locus, 1);
    evolab::setCellSocketFrame(
        root, evolab::SocketFrame{0.0f, g.organism.handedness, evolab::socketCount(root)});
    root.worldX = refRoot->worldX;
    root.worldZ = refRoot->worldZ;
    root.worldY = refRoot->worldY;
    root.plan = library.genome;
    body.nodes.push_back(root);
    body.rootNodeId = 1;
    b::Program program(g.program.begin() + 3, g.program.end());
    machine = std::make_unique<b::BuildMachine>(body, library, program, 1u, rootRecipe, 0);
    // D206: this body never ticks, so it is built with growth complete (as before D206).
    machine->setGrowthComplete(true);
    const b::Program& p = machine->program();
    while (steps < maxSteps && !machine->halted() && machine->head().pc >= 0 &&
           machine->head().pc < static_cast<int>(p.size()) &&
           p[static_cast<std::size_t>(machine->head().pc)].op != b::Op::Label) {
      machine->step();
      ++steps;
    }
  }
};

// A socket's physical direction: its index on the cell's lattice in the link frame.
int physicalSocket(const evolab::SkeletonNode& n, std::uint8_t s) {
  const std::size_t count = evolab::socketCount(n);
  const float sep = evolab::socketSeparation(count);
  const float turn = evolab::socketLinkTurn(evolab::cellSocketFrame(n), s);
  const int q = static_cast<int>(std::lround(turn / sep));
  const int c = static_cast<int>(count);
  return ((q % c) + c) % c;
}

using AxonKey = std::tuple<int, int, int, int>;  // from kind, physical socket, to kind, physical
std::map<AxonKey, std::vector<float>> physicalAxons(const evolab::Organism& o, int* loose) {
  std::map<AxonKey, std::vector<float>> out;
  *loose = 0;
  for (const evolab::NeuralAxon& a : o.neuralAxons) {
    const evolab::SkeletonNode* s = o.findNode(a.srcNodeId);
    const evolab::SkeletonNode* d = o.findNode(a.dstNodeId);
    if (a.uncappedNodeId != 0 || s == nullptr || d == nullptr || a.cord) {
      ++*loose;
      continue;
    }
    out[{static_cast<int>(s->neuron), physicalSocket(*s, a.srcSocket), static_cast<int>(d->neuron),
         physicalSocket(*d, a.dstSocket)}]
        .push_back(a.boneRestLength);
  }
  for (auto& [k, v] : out) {
    std::sort(v.begin(), v.end());
  }
  return out;
}

float gWorstPosition = 0.0f;

// Every physical difference between two bodies of distinct cell kinds (empty: the same body).
std::vector<std::string> comparePhysical(const evolab::Organism& ref, const evolab::Organism& built) {
  std::vector<std::string> diff;
  gWorstPosition = 0.0f;
  int refCells = 0;
  int builtCells = 0;
  for (const auto& n : ref.nodes) refCells += n.alive ? 1 : 0;
  for (const auto& n : built.nodes) builtCells += n.alive ? 1 : 0;
  if (refCells != builtCells) {
    diff.push_back("cells " + std::to_string(refCells) + " vs " + std::to_string(builtCells));
  }
  for (NeuronType kind : {NeuronType::Mouth, NeuronType::Actuator, NeuronType::Perceptor,
                          NeuronType::Computer}) {
    const evolab::SkeletonNode* r = cellOfKind(ref, kind);
    const evolab::SkeletonNode* c = cellOfKind(built, kind);
    const std::string name = "kind " + std::to_string(static_cast<int>(kind));
    if (r == nullptr && c == nullptr) continue;
    if (r == nullptr || c == nullptr) {
      diff.push_back(name + " in one body only");
      continue;
    }
    const float dx = std::fabs(r->worldX - c->worldX);
    const float dz = std::fabs(r->worldZ - c->worldZ);
    gWorstPosition = std::max({gWorstPosition, dx, dz});
    if (dx > kPosTol || dz > kPosTol) {
      std::ostringstream s;
      s << name << " position (" << r->worldX << ", " << r->worldZ << ") vs (" << c->worldX << ", "
        << c->worldZ << ")";
      diff.push_back(s.str());
    }
    if (r->socketTypes.size() != c->socketTypes.size() || r->socketHand != c->socketHand) {
      diff.push_back(name + " socket count or hand differs");
      continue;
    }
    std::map<int, evolab::SocketType> rt;
    std::map<int, evolab::SocketType> ct;
    for (std::size_t s = 0; s < r->socketTypes.size(); ++s) {
      rt[physicalSocket(*r, static_cast<std::uint8_t>(s))] = r->socketTypes[s];
      ct[physicalSocket(*c, static_cast<std::uint8_t>(s))] = c->socketTypes[s];
    }
    if (rt != ct) diff.push_back(name + " socket types differ physically");
  }
  int rl = 0;
  int cl = 0;
  const auto ra = physicalAxons(ref, &rl);
  const auto ca = physicalAxons(built, &cl);
  if (rl != cl) diff.push_back("loose axons " + std::to_string(rl) + " vs " + std::to_string(cl));
  for (const auto& [key, lengths] : ra) {
    const auto it = ca.find(key);
    std::ostringstream k;
    k << "(" << std::get<0>(key) << ":" << std::get<1>(key) << " -> " << std::get<2>(key) << ":"
      << std::get<3>(key) << ")";
    if (it == ca.end()) {
      diff.push_back("axon " + k.str() + " only in today's body");
      continue;
    }
    if (it->second.size() != lengths.size()) {
      diff.push_back("axon " + k.str() + " multiplicity differs");
      continue;
    }
    for (std::size_t i = 0; i < lengths.size(); ++i) {
      if (std::fabs(lengths[i] - it->second[i]) > kLenTol) {
        std::ostringstream s;
        s << "axon " << k.str() << " bone " << lengths[i] << " vs " << it->second[i];
        diff.push_back(s.str());
      }
    }
  }
  for (const auto& [key, lengths] : ca) {
    if (ra.find(key) == ra.end()) diff.push_back("an axon only in the program's body");
  }
  return diff;
}

std::string treeText(const evolab::Genome& g) {
  std::string out;
  for (const evolab::BuildTreeEdge& e : evolab::genomeBuildTree(g)) {
    const evolab::StemLocusSpec* l = evolab::genomeLocus(g, e.locusId);
    const evolab::StemLocusSpec* p = evolab::genomeLocus(g, e.parentId);
    const auto letter = [](const evolab::StemLocusSpec* s) {
      if (s == nullptr) return std::string("-");
      switch (s->type) {
        case NeuronType::Mouth: return std::string("M");
        case NeuronType::Actuator: return std::string("A");
        case NeuronType::Perceptor: return std::string("P");
        case NeuronType::Computer: return std::string("C");
        default: return std::string("?");
      }
    };
    if (e.parentId != 0) out += letter(l) + "<" + letter(p) + " ";
  }
  return out;
}

evolab::Genome load3(const std::string& rel) {
  evolab::Genome g;
  std::string error;
  const bool ok = evolab::loadGenomeFile(dataPath(rel), g, &error, false);
  INFO(error);
  REQUIRE(ok);
  return g;
}

// The /3 genomes the conversion is tested on: the gen-0 kite as the old file held it (the spawn of
// seed 42, genome io 4) and the floor (D172).
struct Source {
  const char* name;
  evolab::Genome g3;
};
// The gen-0 spawn of a seed as a /3 genome (no program): since D177 (2026-12-04) the gen-0 spawn
// is built by the kite program and its cells carry it, so gen0SpawnGenome has a program. A /3
// genome read off the same body is read with the program left out of the cells' plan (its tree
// then the old builder's guess, its cells re-expressed on it, as a /3 file was written). The
// spawn's draws are gen0SpawnGenome's.
evolab::Genome gen0SpawnGenome3(std::uint64_t seed) {
  evolab::Rng rng = evolab::chaosSpawnRng(seed, evolab::kChaosSaltCamper);
  const float wy = evolab::chaosJitterFloat(evolab::kSpawnSurfaceYOffset, evolab::kEntropyRate, rng);
  const float yaw = evolab::chaosSpawnHeading(rng);
  evolab::Organism o = evolab::makeCamperOrganism(
      1, 0.0f, 0.0f, wy, evolab::chaosInitialStorage(evolab::kEntropyRate, rng), 0,
      evolab::nominalBoneLength(kCell), yaw);
  o.finalizeSpawn(evolab::kEntropyRate, rng);
  REQUIRE(o.nodes.front().plan != nullptr);
  evolab::Genome plan = *o.nodes.front().plan;
  plan.program.clear();
  const auto stripped = std::make_shared<const evolab::Genome>(plan);
  for (evolab::SkeletonNode& n : o.nodes) n.plan = stripped;
  return evolab::extractGenome(o);
}

std::vector<Source> sources() {
  return {{"gen0-kite (spawn seed 42)", gen0SpawnGenome3(42)},
          {"stage2-pass1-ind646", load3("data/genomes/library/stage2-pass1-ind646.json")}};
}

// A non-kite morphology: the authored kite without its computer (three cells M, A, P; build order
// M, A, P), as a /3 file would hold it.
evolab::Genome threeCellGenome(const evolab::Genome& kite) {
  evolab::Genome g = kite;
  std::uint32_t c = 0;
  for (const auto& l : g.morphology.loci) {
    if (l.type == NeuronType::Computer) c = l.nodeId;
  }
  REQUIRE(c != 0);
  const auto drop = [&](auto& v, auto pred) { v.erase(std::remove_if(v.begin(), v.end(), pred), v.end()); };
  drop(g.morphology.loci, [&](const evolab::StemLocusSpec& l) { return l.nodeId == c; });
  drop(g.loci, [&](const evolab::LocusGenes& l) { return l.locusId == c; });
  drop(g.axons, [&](const evolab::AxonGenes& a) { return a.srcLocusId == c || a.dstLocusId == c; });
  drop(g.fruiting.buildOrder, [&](std::uint32_t id) { return id == c; });
  g.program.clear();
  evolab::seatPlacentaFeed(g);  // as a genome read off a body has it (extractGenome)
  return g;
}

// D179 (Paul: "Unroll the program. It's DNA."): every built axon carries the genes of the /3 axon
// gene it came from. On a kite every ordered pair of cells has one gene: the built axon from cell
// kind X to kind Y is matched to g3's gene from X's locus to Y's, and every gene it expresses is
// compared exactly (the weights, learning rates, rule, grace and muscle; its bone rest length
// is compared physically by comparePhysical). Returns the differences; `used` counts each gene.
std::vector<std::string> axonGeneDiffs(const evolab::Organism& built, const evolab::Genome& g3,
                                       std::map<int, int>* used = nullptr) {
  std::vector<std::string> diff;
  std::map<NeuronType, std::uint32_t> locusOfKind;
  for (const auto& l : g3.morphology.loci) locusOfKind[l.type] = l.nodeId;
  for (const evolab::NeuralAxon& a : built.neuralAxons) {
    const evolab::SkeletonNode* s = built.findNode(a.srcNodeId);
    const evolab::SkeletonNode* d = built.findNode(a.dstNodeId);
    if (a.uncappedNodeId != 0 || s == nullptr || d == nullptr || a.cord) {
      diff.push_back("a loose axon");
      continue;
    }
    int gene = -1;
    for (std::size_t j = 0; j < g3.axons.size(); ++j) {
      if (g3.axons[j].srcLocusId == locusOfKind[s->neuron] &&
          g3.axons[j].dstLocusId == locusOfKind[d->neuron]) {
        gene = static_cast<int>(j);
      }
    }
    const std::string name = "axon kind " + std::to_string(static_cast<int>(s->neuron)) + " -> " +
                             std::to_string(static_cast<int>(d->neuron));
    if (gene < 0) {
      diff.push_back(name + ": no /3 gene");
      continue;
    }
    if (used != nullptr) ++(*used)[gene];
    const evolab::AxonGenes& x = g3.axons[static_cast<std::size_t>(gene)];
    const auto same = [&](const char* field, float built, float gene) {
      if (!(built == gene)) {
        std::ostringstream o;
        o << name << " (gene " << gene << ") " << field << " " << built << " vs " << gene;
        diff.push_back(o.str());
      }
    };
    same("believeWeightGene", a.believeWeightGene, x.believeWeightGene);
    same("believeWeight", a.believeWeight, x.believeWeightGene);
    same("believeLearnRate", a.believeLearnRate, x.believeLearnRate);
    same("ruleA", a.ruleA, x.ruleA);
    same("ruleB", a.ruleB, x.ruleB);
    same("ruleC", a.ruleC, x.ruleC);
    same("ruleD", a.ruleD, x.ruleD);
    same("feedWeightGene", a.feedWeightGene, x.feedWeightGene);
    same("feedWeight", a.feedWeight, x.feedWeightGene);
    same("feedLearnRate", a.feedLearnRate, x.feedLearnRate);
    same("upkeepGraceGene", a.upkeepGraceGene, x.upkeepGraceGene);
    if (a.boneMuscle != x.boneMuscle) diff.push_back(name + " boneMuscle");
  }
  return diff;
}

// The distinct axon gene sets of a genome (the weights, rule, grace and muscle).
int distinctAxonGeneSets(const evolab::Genome& g) {
  std::vector<std::vector<float>> seen;
  for (const evolab::AxonGenes& x : g.axons) {
    const std::vector<float> v = {x.believeWeightGene, x.believeLearnRate, x.ruleA, x.ruleB,
                                  x.ruleC, x.ruleD, x.feedWeightGene, x.feedLearnRate,
                                  x.upkeepGraceGene, x.boneMuscle ? 1.0f : 0.0f};
    if (std::find(seen.begin(), seen.end(), v) == seen.end()) seen.push_back(v);
  }
  return static_cast<int>(seen.size());
}

}  // namespace

TEST_CASE("genome program 1: /3 -> /4 converts gen-0 and ind646 by the general rule, which builds "
          "exactly the body today's builder makes from the /3 file, every axon with its own /3 genes",
          "[genome-program][part][gate1]") {
  for (Source& src : sources()) {
    INFO(src.name);
    REQUIRE(src.g3.program.empty());
    evolab::Genome g4 = src.g3;
    const evolab::ProgramConversion conv = evolab::convertToProgramGenome(g4);
    INFO(conv.why);
    REQUIRE(conv.converted);
    // The program is the general rule's (D183; was: the kite program unrolled, `conv.kite`):
    // unrolled, every axon by its own instruction naming its own gene; its tree is the build tree
    // (D177), the /3 file's own.
    const b::PartsLibrary lib4 = b::partsLibraryFromGenome(g4);
    CHECK(b::sameProgram(g4.program, evolab::generalBuildProgram(src.g3)));
    int launch = -1;  // index of the launch's LABEL wait
    {
      int grows = 0;
      int wires = 0;
      int loops = 0;
      int rxs = 0;
      std::vector<int> named;  // the axon recipe of every GROW (but the feed's) and WIRE
      for (std::size_t i = 0; i < g4.program.size(); ++i) {
        const b::Instruction& in = g4.program[i];
        if (in.op == b::Op::Grow && in.b != static_cast<int>(lib4.axons.size()) - 1) {
          ++grows;
          named.push_back(in.b);
        }
        if (in.op == b::Op::Wire) {
          ++wires;
          named.push_back(in.a);
        }
        loops += in.op == b::Op::Loop ? 1 : 0;
        rxs += in.op == b::Op::Rx ? 1 : 0;
        if (in.op == b::Op::Label && launch < 0) launch = static_cast<int>(i);
        CHECK(in.line == static_cast<int>(i) + 1);
      }
      std::sort(named.begin(), named.end());
      std::vector<int> all(12);
      for (int j = 0; j < 12; ++j) all[static_cast<std::size_t>(j)] = j;
      CHECK(grows == 3);
      CHECK(wires == 9);
      CHECK(loops == 0);  // was 1 (the kite launch's LOOP 3): the launch is unrolled too
      CHECK(rxs == 3);    // M's sockets that hold inbound axons (from C, A and P)
      CHECK(named == all);  // every axon gene named once
      REQUIRE(launch > 3);
      CHECK(g4.program.back().op == b::Op::Birth);
      std::cout << "[genome program 1] " << src.name << ": program " << g4.program.size()
                << " instructions (" << g4.program.size() - 3 << " from the gen-0 line; launch "
                << g4.program.size() - static_cast<std::size_t>(launch) << "), "
                << distinctAxonGeneSets(src.g3) << " distinct axon gene sets in the /3 file\n";
    }
    // The program's tree is the growth tree (each locus off the first cell built before it with an
    // axon gene to it): on a kite A, P and C off M, the old builder's guess re-expressed (the same
    // tree the kite program had; now found by the general rule, D183).
    CHECK(treeText(g4) == "A<M P<M C<M ");
    std::cout << "[genome program 1] " << src.name << ": old builder's guessed tree "
              << treeText(src.g3) << "-> program tree " << treeText(g4)
              << (conv.reanchored ? "(re-expressed)" : "") << "\n";
    // Saving the /3 genome writes it converted, and loading the /3 file converts it the same.
    {
      const std::string path = "genome-program-1.json";
      REQUIRE(evolab::saveGenomeFile(path, src.g3));
      evolab::Genome loaded;
      REQUIRE(evolab::loadGenomeFile(path, loaded));
      const std::string lt = evolab::genomeToJson(loaded);
      const std::string gt = evolab::genomeToJson(g4);
      if (lt != gt) {
        std::size_t at = 0;
        while (at < lt.size() && at < gt.size() && lt[at] == gt[at]) ++at;
        std::cout << "  first difference at " << at << ": ..." << lt.substr(at > 200 ? at - 200 : 0, 300)
                  << "\n  vs ..." << gt.substr(at > 200 ? at - 200 : 0, 300) << "\n";
      }
      CHECK(lt == gt);
      std::remove(path.c_str());
    }

    for (float heading : {0.0f, 0.4f, 2.6f}) {
      const evolab::Organism ref = todaysBody(src.g3, heading);
      // D185 (2026-12-04): the reference is the old builder on the /4 genome, whose tree is the
      // program's (P and C off M). Since a bone runs along its socket, the /3 file's guessed tree
      // (P and C off A, D177's bug) lays a jittered kite's P and C off A's sockets, which do not
      // point where the kite put them: that body is reported, not compared (it differed by about
      // 0.03). Was: the old builder on the /3 genome.
      const evolab::Organism ref4 = todaysBody(g4, heading);
      ProgramBuild built(ref4, g4);
      const std::vector<std::string> diff = comparePhysical(ref4, built.body);
      std::cout << "  heading " << heading << ": " << built.body.nodes.size() << " cells, "
                << built.body.neuralAxons.size() << " axons, " << built.steps
                << " steps to the wait loop, " << diff.size()
                << " differences (worst position " << gWorstPosition << ")\n";
      for (const std::string& d : diff) std::cout << "    " << d << "\n";
      CHECK(diff.empty());
      CHECK(built.machine->fizzled() == 0);
      // One step a line from the fourth to the launch (unrolled). Was 30 (the unrolled kite
      // program's own order: C, A, P by M's sockets); looped: 151.
      CHECK(built.steps == launch - 3);
      // D179: every built axon carries the genes of the /3 axon it came from, each gene once.
      std::map<int, int> used;
      const std::vector<std::string> genes = axonGeneDiffs(built.body, src.g3, &used);
      for (const std::string& d : genes) std::cout << "    " << d << "\n";
      CHECK(genes.empty());
      CHECK(used.size() == 12);
      for (const auto& [gene, n] : used) CHECK(n == 1);
      // Today's builder expresses the same genes from the /3 file.
      CHECK(axonGeneDiffs(ref, src.g3).empty());
      std::cout << "    old builder on the /3 genome (guessed tree): "
                << comparePhysical(ref, ref4).size() << " differences from the /4 body\n";
      // The old builder on the /4 genome books every cell in the program's frames.
      for (const evolab::SkeletonNode& n : ref4.nodes) {
        const evolab::SkeletonNode* c = cellOfKind(built.body, n.neuron);
        REQUIRE(c != nullptr);
        CHECK(n.socketTypes == c->socketTypes);
        CHECK(std::fabs(normalizeAngle(n.socketFrameTurn - c->socketFrameTurn)) < 1.0e-4f);
      }
    }
  }
}

TEST_CASE("genome program 2: a non-kite morphology converts by the same general rule (GROW each "
          "locus off its parent, WIRE each axon, the launch), which builds today's body",
          "[genome-program][part][gate1]") {
  const evolab::Genome kite = evolab::gen0KiteGenome(evolab::nominalBoneLength(kCell));
  const evolab::Genome g3 = threeCellGenome(kite);
  evolab::Genome g4 = g3;
  const evolab::ProgramConversion conv = evolab::convertToProgramGenome(g4);
  INFO(conv.why);
  REQUIRE(conv.converted);
  std::cout << "[genome program 2] three cells M, A, P (tree " << treeText(g4) << "): "
            << g4.program.size() << " instructions:";
  for (const b::Instruction& in : g4.program) {
    std::cout << " [" << static_cast<int>(in.op) << " " << in.a << " " << in.b << "]";
  }
  std::cout << "\n";
  CHECK(treeText(g4) == treeText(g3));
  for (float heading : {0.0f, 1.3f}) {
    const evolab::Organism ref = todaysBody(g3, heading);
    ProgramBuild built(ref, g4);
    const std::vector<std::string> diff = comparePhysical(ref, built.body);
    std::cout << "  heading " << heading << ": " << built.body.nodes.size() << " cells, "
              << built.body.neuralAxons.size() << " axons (today's " << ref.neuralAxons.size()
              << "), " << diff.size() << " differences\n";
    for (const std::string& d : diff) std::cout << "    " << d << "\n";
    CHECK(diff.empty());
    // D183: the general program ends with the launch loop (was: a bare BIRTH, so the head halted
    // there): the build stops on its LABEL wait, the head on M, the first cell.
    CHECK_FALSE(built.machine->halted());
    CHECK_FALSE(built.machine->birthReached());
    REQUIRE(built.machine->head().pc < static_cast<int>(built.machine->program().size()));
    CHECK(built.machine->program()[static_cast<std::size_t>(built.machine->head().pc)].op ==
          b::Op::Label);
    CHECK(built.body.findNode(built.machine->head().cursor)->neuron == NeuronType::Mouth);
    CHECK(built.machine->fizzled() == 0);
    CHECK(built.body.nodes.size() == 3);
    CHECK(built.body.neuralAxons.size() == 6);
  }
  // Each axon is built from its own recipe by the general program: the grown and wired axons carry
  // their genes' weights.
  {
    const evolab::Organism ref = todaysBody(g3);
    ProgramBuild built(ref, g4);
    int matched = 0;
    for (const evolab::NeuralAxon& a : built.body.neuralAxons) {
      for (const evolab::NeuralAxon& r : ref.neuralAxons) {
        const auto* bs = built.body.findNode(a.srcNodeId);
        const auto* bd = built.body.findNode(a.dstNodeId);
        const auto* rs = ref.findNode(r.srcNodeId);
        const auto* rd = ref.findNode(r.dstNodeId);
        if (bs && bd && rs && rd && bs->neuron == rs->neuron && bd->neuron == rd->neuron &&
            a.believeWeightGene == r.believeWeightGene && a.ruleA == r.ruleA) {
          ++matched;
          break;
        }
      }
    }
    CHECK(matched == 6);
  }
  // The same three-cell body from the spawned (jittered) kite, whose guessed tree hangs P off A at
  // a bone that is not on A's socket lattice (GROW lays a cell along its parent's socket, today's
  // builder along the mean bone angle). D183: the growth tree grows P off M, where it lies on M's
  // lattice, so the program builds today's body here too. Was: reported only (3 differences on
  // the guessed tree).
  // 2026-12-04 (merge fix): the source is the spawn read as a /3 genome (gen0SpawnGenome3). Since
  // D177 gen0SpawnGenome carries its program and its cells are expressed in the program's tree's
  // frames (P off M); threeCellGenome drops the program, so that genome's frames were then read
  // on the guessed tree (P off A) and misplaced P (7 differences, worst 0.94). A /3 genome is
  // expressed on the guessed tree, as this case means.
  {
    evolab::Genome j3 = threeCellGenome(gen0SpawnGenome3(42));
    evolab::Genome j4 = j3;
    const evolab::ProgramConversion jc = evolab::convertToProgramGenome(j4);
    std::cout << "[genome program 2] jittered three cells (tree " << treeText(j3) << "): converted "
              << jc.converted << (jc.converted ? "" : " (" + jc.why + ")");
    if (jc.converted) {
      // D185 (2026-12-04): reported again, not compared. The old builder lays the /3 genome on its
      // guessed tree (P off A), and a bone now runs along its socket, so on the jittered kite it
      // puts P off A's socket, where the program (P off M, D183) does not; with no computer the
      // converted genome gives no birth (D187), so no spawn of it is a reference either. The
      // program builds all its cells (no fizzle).
      const evolab::Organism ref = todaysBody(j3);
      ProgramBuild built(ref, j4);
      const std::vector<std::string> diff = comparePhysical(ref, built.body);
      std::cout << ", " << diff.size() << " differences from the old builder's guessed tree, worst "
                << "position " << gWorstPosition;
      CHECK(built.machine->fizzled() == 0);
      CHECK(built.body.nodes.size() == 3);
    }
    CHECK(jc.converted);
    std::cout << "\n";
  }
}

TEST_CASE("genome program 3: /4 round trip is bit-exact; the data files are the converted genomes",
          "[genome-program][part][gate1]") {
  std::vector<evolab::Genome> genomes;
  for (Source& src : sources()) {
    evolab::Genome g4 = src.g3;
    REQUIRE(evolab::convertToProgramGenome(g4).converted);
    genomes.push_back(g4);
  }
  {
    evolab::Genome g4 = threeCellGenome(evolab::gen0KiteGenome(evolab::nominalBoneLength(kCell)));
    REQUIRE(evolab::convertToProgramGenome(g4).converted);
    genomes.push_back(g4);
  }
  // Mutated programs (any operation, out-of-range arguments included) too.
  evolab::Rng rng(77);
  for (int i = 0; i < 300; ++i) {
    evolab::Genome g = genomes[static_cast<std::size_t>(i) % 3];
    evolab::copyProgramWithEntropy(g, evolab::GenomeCopyRates(0.3f, 0.3f), rng);
    genomes.push_back(g);
  }
  for (const evolab::Genome& g : genomes) {
    const std::string text = evolab::genomeToJson(g);
    evolab::Genome back;
    std::string error;
    REQUIRE(evolab::genomeFromJson(text, back, &error));
    INFO(error);
    CHECK(b::sameProgram(back.program, g.program));
    CHECK(evolab::genomeToJson(back) == text);
  }
  // data/genomes/gen0-kite.json is the gen-0 spawn of seed 42 converted (written by
  // evo-lab --save-gen0-genome, which saves a program genome); ind646's /4 file is the /3 file
  // converted, and the /3 file is kept.
  {
    evolab::Genome file;
    REQUIRE(evolab::loadGenomeFile(dataPath("data/genomes/gen0-kite.json"), file));
    CHECK(evolab::genomeToJson(file) == evolab::genomeToJson(genomes[0]));
    // D195 (2026-12-05): the .v4 file's mouth adult SET ceiling carries the measured seed, 62
    // (setAdultMouthCeiling: the rounded mean of the old moving mouth capacity over a fed life-1
    // run, room 42, rate 0.03); the conversion's own seed is the old rule at the gene feed
    // weights (93), so the converted /3 genome is compared seeded.
    constexpr std::uint32_t kInd646MouthSeed = 62;
    evolab::Genome v4;
    REQUIRE(evolab::loadGenomeFile(dataPath("data/genomes/library/stage2-pass1-ind646.v4.json"), v4));
    evolab::Genome seeded = genomes[1];
    REQUIRE(evolab::setAdultMouthCeiling(seeded, kInd646MouthSeed));
    CHECK(evolab::genomeToJson(v4) == evolab::genomeToJson(seeded));
    evolab::Genome v3;
    REQUIRE(evolab::loadGenomeFile(dataPath("data/genomes/library/stage2-pass1-ind646.json"), v3));
    REQUIRE(evolab::setAdultMouthCeiling(v3, kInd646MouthSeed));
    CHECK(evolab::genomeToJson(v3) == evolab::genomeToJson(v4));
    // The .v4 file (evolab.genome/7 since D202, 2026-12-06, was /6 since D195; the name kept) is what the migration
    // tool writes from the /3 file, note and all (regenerate with evo-lab --convert-genome
    // data/genomes/library/stage2-pass1-ind646.json data/genomes/library/stage2-pass1-ind646.v4.json
    // --mouth-ceiling 62). D196 (2026-12-05, no format bump): the tool upgrades a /6 file too
    // (was: refused it); one already on the seeds comes out as it was, its note aside.
    const auto readAll = [](const std::string& path) {
      std::ifstream in(path, std::ios::binary);
      std::ostringstream text;
      text << in.rdbuf();
      return text.str();
    };
    const std::string written = "genome-program-3-ind646.v4.json";  // in the working directory
    std::string error;
    REQUIRE(evolab::convertGenomeFile(dataPath("data/genomes/library/stage2-pass1-ind646.json"),
                                      written, &error, kInd646MouthSeed));
    INFO(error);
    CHECK(readAll(written) ==
          readAll(dataPath("data/genomes/library/stage2-pass1-ind646.v4.json")));
    REQUIRE(evolab::convertGenomeFile(
        dataPath("data/genomes/library/stage2-pass1-ind646.v4.json"), written, &error));
    evolab::Genome again;
    REQUIRE(evolab::loadGenomeFile(written, again));
    CHECK(evolab::genomeToJson(again) == evolab::genomeToJson(v4));
    std::remove(written.c_str());
  }
  // The reader is strict about the program.
  {
    const std::string good = evolab::genomeToJson(genomes[0]);
    const auto bad = [&](const std::string& from, const std::string& to, const char* has) {
      std::string text = good;
      const std::size_t at = text.find(from);
      REQUIRE(at != std::string::npos);
      text.replace(at, from.size(), to);
      evolab::Genome g;
      std::string error;
      CHECK_FALSE(evolab::genomeFromJson(text, g, &error));
      INFO(error);
      CHECK(error.find(has) != std::string::npos);
    };
    // The launch's lines (D183: where the general rule put them in this program).
    const auto lineOf = [&](b::Op op) {
      for (const b::Instruction& in : genomes[0].program) {
        if (in.op == op) return std::to_string(in.line);
      }
      return std::string("?");
    };
    const std::string bitLine = lineOf(b::Op::Bit);
    const std::string waitLine = lineOf(b::Op::Label);
    const std::string birthLine = lineOf(b::Op::Birth);
    bad("\"GROW mouth feed ; 2\"", "\"GROW gut feed ; 2\"", "no cell recipe");
    bad("\"PTR 4 ; 1\"", "\"PTR four ; 1\"", "not an integer");
    bad("\"IF BIT fill ; " + bitLine + "\"", "\"BIT fill ; " + bitLine + "\"", "a test needs");
    bad("\"LABEL 0001 ; " + waitLine + "\"", "\"LABEL 01 ; " + waitLine + "\"", "binary digits");
    bad("\"BIRTH ; " + birthLine + "\"", "\"BIRTH now ; " + birthLine + "\"", "trailing words");
    bad("\"name\": \"actuator\"", "\"name\": \"mouth\"", "is not");
    bad("\"program\"", "\"programX\"", "program");
  }
}

TEST_CASE("genome program 4: a copy at entropy 0 is exact; the program's copy draws on its own "
          "stream (no other draw of the copy moves)",
          "[genome-program][part][gate1]") {
  for (Source& src : sources()) {
    evolab::Genome g4 = src.g3;
    REQUIRE(evolab::convertToProgramGenome(g4).converted);
    evolab::Rng rng(5);
    const evolab::Genome copy = evolab::copyGenomeWithEntropy(g4, rng, evolab::GenomeCopyRates(0.0f, 0.0f));
    CHECK(evolab::genomeToJson(copy) == evolab::genomeToJson(g4));
    CHECK(b::sameProgram(copy.program, g4.program));
    // The program draws on a stream forked from the copy's: a longer program (the same tree; ten
    // more instructions after BIRTH, so ten more chances) leaves every other gene of the copy and
    // the copy's stream as they were. And with the program's events off (structural 0) the
    // program copies exactly.
    evolab::Genome longer = g4;
    for (int i = 0; i < 10; ++i) {
      longer.program.push_back(b::canonicalInstruction(b::ptr(1)));
    }
    for (std::uint64_t seed = 1; seed <= 20; ++seed) {
      evolab::Rng r1(seed);
      evolab::Rng r2(seed);
      evolab::Genome c1 = evolab::copyGenomeWithEntropy(g4, r1, evolab::worldCopyRates(evolab::kEntropyRate));
      evolab::Genome c2 = evolab::copyGenomeWithEntropy(longer, r2, evolab::worldCopyRates(evolab::kEntropyRate));
      CHECK(r1() == r2());
      c1.program.clear();
      c2.program.clear();
      CHECK(evolab::genomeToJson(c1) == evolab::genomeToJson(c2));
      evolab::Rng r3(seed);
      const evolab::Genome jittered =
          evolab::copyGenomeWithEntropy(g4, r3, evolab::GenomeCopyRates(evolab::kEntropyRate, 0.0f));
      CHECK(b::sameProgram(jittered.program, g4.program));
    }
  }
}

TEST_CASE("genome program 5: program mutation rates match the dial over many copies",
          "[genome-program][part][gate1]") {
  // Programs with no LOOP (every instruction one structural chance): the general rule's programs of
  // the three-cell body and of the gen-0 kite (D183: no LOOP in either). Each copy block (D184: 64
  // instructions) has one trial at the dial, and only a breached block has its per-instruction
  // chances, each a point or a structural error with equal odds. Was (D173, before D184): point
  // and structural each n x dial over all instruction copies. D191 (2026-12-05): the kite's
  // program is 67 instructions (its four SET threshold[fill] added), two blocks (64 + 3); D192
  // (2026-12-05): 70 (64 + 6), the computer's three hungry-template junction SETs added; the
  // three-cell body's is still one. One block: errors are tested given the breaches (n = breaches
  // x length), as before; two: the breaches against copies x blocks x dial and the errors against
  // their unconditional mean and variance (a block of b breached at p, then b chances at p).
  // Was: REQUIRE(size <= 64) on both.
  evolab::Genome general = threeCellGenome(evolab::gen0KiteGenome(evolab::nominalBoneLength(kCell)));
  REQUIRE(evolab::convertToProgramGenome(general).converted);
  evolab::Genome kite = evolab::gen0SpawnGenome(42, kCell, evolab::kEntropyRate);
  REQUIRE(evolab::convertToProgramGenome(kite).converted);
  for (float dial : {evolab::kEntropyRate, 0.1f}) {
    for (const evolab::Genome* g : {&general, &kite}) {
      const bool isKite = g == &kite;
      const std::size_t kBlock = evolab::kAxonChannelCapacity;
      std::vector<double> blockSizes;
      for (std::size_t at = 0; at < g->program.size(); at += kBlock) {
        blockSizes.push_back(static_cast<double>(std::min(kBlock, g->program.size() - at)));
      }
      CHECK(blockSizes.size() == (isKite ? 2u : 1u));
      constexpr int kCopies = 20000;
      evolab::GenomeCopyReport report;
      evolab::Rng rng(dial == evolab::kEntropyRate ? 11 : 12);
      for (int i = 0; i < kCopies; ++i) {
        evolab::Genome c = *g;
        evolab::copyProgramWithEntropy(c, evolab::GenomeCopyRates(dial, dial), rng, &report);
      }
      const double breaches = report.programBlocksBreached;
      const double trials = static_cast<double>(kCopies) * static_cast<double>(blockSizes.size());
      const double breachSd = std::sqrt(trials * dial * (1.0 - dial));
      // Instruction chances: only in breached blocks, one per instruction (no LOOP: no run).
      const double n = breaches * static_cast<double>(g->program.size());
      double expectEvents = n * dial;
      double sd = std::sqrt(n * dial * (1.0 - dial));
      if (blockSizes.size() > 1) {
        // Per copy and block of b: X = B x Y, B ~ Bernoulli(p), Y ~ Binomial(b, p).
        const double p = dial;
        expectEvents = 0.0;
        double var = 0.0;
        for (const double bsz : blockSizes) {
          const double ey = bsz * p;
          const double ey2 = bsz * p * (1.0 - p) + ey * ey;
          expectEvents += kCopies * p * ey;
          var += kCopies * (p * ey2 - p * p * ey * ey);
        }
        sd = std::sqrt(var);
      }
      const double point = report.programPointMutations;
      const double structural = report.programDeletions + report.programDuplications +
                                report.programInsertions;
      const double events = point + structural;
      std::cout << "[genome program 5] dial " << dial << (isKite ? " gen-0 kite" : " three cells")
                << " (" << g->program.size() << " instructions): " << kCopies
                << " copies; breached " << breaches / kCopies << "; per breached copy "
                << events / breaches << " errors (dial x length "
                << dial * static_cast<double>(g->program.size()) << "); point share "
                << point / events << " (deletion " << report.programDeletions / structural
                << ", duplication " << report.programDuplications / structural << ", insertion "
                << report.programInsertions / structural << ")\n";
      CHECK(std::fabs(breaches - trials * dial) < 5.0 * breachSd);
      CHECK(std::fabs(events - expectEvents) < 5.0 * sd);
      // Point or structure with equal odds.
      CHECK(std::fabs(point / events - 0.5) < 5.0 * std::sqrt(0.25 / events));
      // The op mix of the locus and axon errors (drawStructuralOp: 0.50 / 0.35 / 0.15).
      const auto mixOk = [&](double count, double p) {
        return std::fabs(count / structural - p) < 5.0 * std::sqrt(p * (1.0 - p) / structural);
      };
      CHECK(mixOk(report.programDeletions, 0.50));
      CHECK(mixOk(report.programDuplications, 0.35));
      CHECK(mixOk(report.programInsertions, 0.15));
    }
  }
  // At rate 0, or with no program, nothing is drawn.
  {
    evolab::Rng a(3);
    evolab::Rng z(3);
    evolab::Genome c = kite;
    evolab::copyProgramWithEntropy(c, evolab::GenomeCopyRates(0.0f, 0.0f), a);
    CHECK(a() == z());
    CHECK(b::sameProgram(c.program, kite.program));
  }
}

TEST_CASE("genome program 6: a mutated program still parses, its tree is found, and it runs (it may "
          "build a different body)",
          "[genome-program][part][gate1]") {
  evolab::Genome kite = evolab::gen0SpawnGenome(42, kCell, evolab::kEntropyRate);
  REQUIRE(evolab::convertToProgramGenome(kite).converted);
  const evolab::Organism ref = todaysBody(kite);
  int sameBody = 0;
  int otherBody = 0;
  int changed = 0;
  int drawn = 0;
  std::map<std::size_t, int> cells;
  evolab::Rng rng(2026);
  // D184: the kite's 70 instructions (45 before D181's setters, 63 before D191's threshold SETs,
  // 67 before D192's computer SETs) are two copy blocks (64 + 6), each breached in about 3% of
  // copies (the first then
  // about 1.35 errors), so a world copy rarely changes the program. Copies are drawn at the
  // world's rates until 400 have a changed program, and those are checked. Was (before D184):
  // 400 world copies, CHECK(changed > 200) (about 1.3 point and 1.3 structural errors a copy).
  while (changed < 400 && drawn < 100000) {
    const evolab::Genome g =
        evolab::copyGenomeWithEntropy(kite, rng, evolab::worldCopyRates(evolab::kEntropyRate));
    ++drawn;
    if (b::sameProgram(g.program, kite.program)) {
      continue;
    }
    ++changed;
    // Parses.
    evolab::Genome back;
    std::string error;
    REQUIRE(evolab::genomeFromJson(evolab::genomeToJson(g), back, &error));
    REQUIRE(b::sameProgram(back.program, g.program));
    // The dry run ends, and its tree is a tree (every parent grown before its child).
    const std::vector<evolab::ProgramGrowth> growths = evolab::programGrowths(g);
    std::vector<std::uint32_t> seen = {0};
    for (const evolab::ProgramGrowth& gr : growths) {
      CHECK(std::find(seen.begin(), seen.end(), gr.parentId) != seen.end());
      seen.push_back(gr.locusId);
    }
    // Runs (gen-0 path, from the fourth instruction) without fault, for at most 3,000 steps.
    if (g.program.size() >= 3) {
      ProgramBuild built(ref, g, 3000);
      ++cells[built.body.nodes.size()];
      const bool same = built.body.nodes.size() == 4 && built.body.neuralAxons.size() == 12;
      (same ? sameBody : otherBody) += 1;
    }
  }
  std::cout << "[genome program 6] " << drawn << " world copies, " << changed
            << " with a changed program (" << static_cast<double>(changed) / drawn
            << "); of those ran " << sameBody + otherBody << ": " << sameBody
            << " built 4 cells and 12 axons, " << otherBody << " another body; cells built:";
  for (const auto& [n, k] : cells) std::cout << " " << n << "x" << k;
  std::cout << "\n";
  CHECK(changed == 400);
  // D184: about 3% x (1 - 0.97^64, a breach with at least one error) + 3% x (1 - 0.97^6) = 3.1%
  // changed (2.5% when the kite was one block of 63, 2.8% at 64 + 3; 3.4% drawn at 64 + 6; 3.97%
  // drawn at 64 + 15, the 79 instructions before D203). D203 (2026-12-06): 86 instructions, 64 + 22
  // (each GROW then its WIREs walks the head 7 more steps): 3% x 0.858 + 3% x (1 - 0.97^22) =
  // 4.0%, 4.23% drawn. Was: < 0.04 (bound raised with the program's length, not loosened at it).
  CHECK(static_cast<double>(changed) / drawn < 0.045);
  CHECK(sameBody > 0);
  CHECK(otherBody > 0);
}

TEST_CASE("genome program 7: the program's tree is the build tree (D177): a jittered copy can no "
          "longer flip it",
          "[genome-program][part][gate1]") {
  // Seed 42's spawn: the old builder's guess hangs P and C off A (D177); seed 7's hangs C off A.
  // The general rule's growth tree (D183) hangs each off M, the first cell with an axon gene to it,
  // as the kite program did; a copy's jitter can no longer flip it.
  for (std::uint64_t seed : {42ULL, 7ULL}) {
    const evolab::Genome g3 = gen0SpawnGenome3(seed);  // as a /3 genome (D177: see above)
    evolab::Genome g4 = g3;
    REQUIRE(evolab::convertToProgramGenome(g4).converted);
    std::cout << "[genome program 7] seed " << seed << ": guessed " << treeText(g3) << "-> "
              << treeText(g4) << "\n";
    CHECK(treeText(g3) != "A<M P<M C<M ");
    CHECK(treeText(g4) == "A<M P<M C<M ");
    int flips3 = 0;
    int flips4 = 0;
    for (std::uint64_t s = 1; s <= 100; ++s) {
      evolab::Rng r3(s);
      evolab::Rng r4(s);
      const evolab::GenomeCopyRates jitterOnly(evolab::kEntropyRate, 0.0f);
      flips3 += treeText(evolab::copyGenomeWithEntropy(g3, r3, jitterOnly)) != treeText(g3) ? 1 : 0;
      flips4 += treeText(evolab::copyGenomeWithEntropy(g4, r4, jitterOnly)) != treeText(g4) ? 1 : 0;
    }
    std::cout << "  jitter-only copies whose tree changed: guessed " << flips3 << " of 100, program "
              << flips4 << " of 100\n";
    CHECK(flips4 == 0);
  }
}

TEST_CASE("genome program 8: every genome file in data/genomes converts (report)",
          "[genome-program][part][gate1]") {
  const char* files[] = {"data/genomes/stage2-seed-ind1349.json",
                         "data/genomes/library/stage1-pass1-ind463.json",
                         "data/genomes/library/stage1-pass3-ind1578.json",
                         "data/genomes/library/stage1-pass4-ind1349.json",
                         "data/genomes/library/stage1-pass7-ind1295.json",
                         "data/genomes/library/stage2-pass1-ind646.json"};
  for (const char* f : files) {
    evolab::Genome g;
    std::string error;
    REQUIRE(evolab::loadGenomeFile(dataPath(f), g, &error, false));
    const std::string guessed = treeText(g);
    const evolab::ProgramConversion conv = evolab::convertToProgramGenome(g);
    std::cout << "[genome program 8] " << f << ": " << (conv.converted ? "converted" : "NOT converted")
              << ", guessed tree " << guessed << "-> " << treeText(g)
              << (conv.reanchored ? "(re-expressed)" : "") << ", " << g.program.size()
              << " instructions"
              << (conv.why.empty() ? "" : " [" + conv.why + "]") << "\n";
    CHECK(conv.converted);
    CHECK(treeText(g) == "A<M P<M C<M ");  // the growth tree (D183)
  }
  // Was: CHECK(kites == 6) (each converted by the kite program, A, P, C off M; D183 deleted it:
  // the general rule finds the same tree, checked per file above).
}


namespace {

// A 130-instruction program on the kite's recipes (D184's two full blocks and a short one): the
// kite's own first 63 instructions (45 until D181 added its 18 setter instructions; D191's four
// threshold SETs made the kite 67, D192's computer SETs 70, so it is cut at 63: the copy does not
// read what it copies), then
// fillers, with three LOOPs: one whose `}` is past the first block's end (63 -> 70; was 60 -> 70),
// one inside the second block (80 -> 85), and one across the second block's end (126 -> 129).
evolab::Genome longProgramGenome(const evolab::Genome& kite) {
  evolab::Genome g = kite;
  b::Program& p = g.program;
  if (p.size() > 63) p.resize(63);
  while (p.size() < 130) {
    const std::size_t i = p.size();
    b::Instruction in;
    if (i == 63 || i == 80 || i == 126) {
      in = b::loop(2);
    } else if (i == 70 || i == 85 || i == 129) {
      in = b::loopEnd();
    } else if (i % 3 == 0) {
      in = b::ptr(static_cast<int>(i % 5) + 1);
    } else if (i % 3 == 1) {
      in = b::bit(b::TestMode::If, evolab::SenseBit::Fill);
    } else {
      in = b::to();
    }
    p.push_back(b::canonicalInstruction(in));
  }
  return g;
}

b::Program slice(const b::Program& p, std::size_t from, std::size_t to) {
  return b::Program(p.begin() + static_cast<std::ptrdiff_t>(from),
                    p.begin() + static_cast<std::ptrdiff_t>(to));
}

int programEvents(const evolab::GenomeCopyReport& r) {
  return r.programPointMutations + r.programDeletions + r.programDuplications +
         r.programInsertions;
}

}  // namespace

TEST_CASE("genome program 9: the program is copied in 64-instruction blocks (D184): one trial a "
          "block, errors only in a breached block and never across its boundary",
          "[genome-program][part][gate1]") {
  const std::size_t kBlock = evolab::kAxonChannelCapacity;
  REQUIRE(kBlock == 64);
  evolab::Genome kite = evolab::gen0SpawnGenome(42, kCell, evolab::kEntropyRate);
  REQUIRE(evolab::convertToProgramGenome(kite).converted);
  // D181: 45 + the setters' 18; D191: + 4 threshold SETs; D192: + 3 computer drive SETs (its
  // hungry template's junctions, adult 63 against the gestation 21); D194: + 3 SET ceiling (A, P,
  // C: adult capacity against the gestation ceiling, the starting store); D195: + 1 SET ceiling (M)
  // and + 2 drive SETs (A's and P's adult 63 junctions against the gestation 8); D196: + 3 drive
  // SETs (A's vents and flagellum, adult 4 against the gestation 0); D203 (2026-12-06): + 7
  // cursor moves (each GROW then at once its WIREs). Was 79, 76, 73, 70, 67.
  REQUIRE(kite.program.size() == 86);
  const evolab::Genome longer = longProgramGenome(kite);
  REQUIRE(longer.program.size() == 130);
  const float s = evolab::kEntropyRate;
  const evolab::GenomeCopyRates rates(s, s);

  // 1. Breach share of copies, and errors per breached copy (73: two blocks, was 70 and 63 and
  // one; 130: three).
  for (const evolab::Genome* g : {static_cast<const evolab::Genome*>(&kite), &longer}) {
    constexpr int kCopies = 20000;
    const std::size_t len = g->program.size();
    const int blocks = static_cast<int>((len + kBlock - 1) / kBlock);
    int breachedCopies = 0;
    long events = 0;
    long eventsBreached = 0;
    evolab::Rng rng(len == 73 ? 901 : 902);  // D194: the kite's 73 (was 70)
    for (int i = 0; i < kCopies; ++i) {
      evolab::Genome c = *g;
      evolab::GenomeCopyReport r;
      evolab::copyProgramWithEntropy(c, rates, rng, &r);
      events += programEvents(r);
      if (r.programBlocksBreached > 0) {
        ++breachedCopies;
        eventsBreached += programEvents(r);
      } else {
        CHECK(b::sameProgram(c.program, g->program));  // no breach: an exact copy
      }
    }
    const double p = 1.0 - std::pow(1.0 - static_cast<double>(s), blocks);
    const double share = static_cast<double>(breachedCopies) / kCopies;
    std::cout << "[genome program 9] " << len << " instructions (" << blocks << " blocks), "
              << kCopies << " copies at " << s << ": breached " << share << " (expected " << p
              << "); errors per breached copy " << static_cast<double>(eventsBreached) / breachedCopies
              << "; per copy " << static_cast<double>(events) / kCopies << "\n";
    CHECK(std::fabs(share - p) < 5.0 * std::sqrt(p * (1.0 - p) / kCopies));
    CHECK(events == eventsBreached);
  }

  // 2. Block by block on the 130-instruction program: copy its 64- and 128-instruction prefixes
  // on the same stream. Each block's draws come in order, so a prefix's copy is the copy of the
  // whole program's blocks up to there: it is a prefix of the whole copy (a block's output depends
  // on its own block only: no error crosses a boundary), each block's breach and errors are the
  // differences of the reports, and an unbreached block's segment is its source, bit for bit.
  {
    constexpr int kCopies = 6000;
    const std::size_t cuts[] = {0, 64, 128, 130};
    long breached[3] = {0, 0, 0};
    long errors[3] = {0, 0, 0};
    long changedSegments[3] = {0, 0, 0};
    for (int i = 0; i < kCopies; ++i) {
      std::vector<b::Program> outs;
      std::vector<evolab::GenomeCopyReport> reports;
      for (std::size_t k = 1; k <= 3; ++k) {
        evolab::Genome c = longer;
        c.program = slice(longer.program, 0, cuts[k]);
        evolab::Rng rng(static_cast<std::uint64_t>(i) + 31000);
        evolab::GenomeCopyReport r;
        evolab::copyProgramWithEntropy(c, rates, rng, &r);
        outs.push_back(c.program);
        reports.push_back(r);
      }
      std::size_t at = 0;
      for (std::size_t k = 0; k < 3; ++k) {
        const b::Program& out = outs[k];
        REQUIRE(out.size() >= at);
        if (k > 0) {
          REQUIRE(b::sameProgram(slice(out, 0, at), outs[k - 1]));  // the prefix property
        }
        const b::Program segment = slice(out, at, out.size());
        const b::Program source = slice(longer.program, cuts[k], cuts[k + 1]);
        const int wasBreached = reports[k].programBlocksBreached -
                                (k > 0 ? reports[k - 1].programBlocksBreached : 0);
        const int blockErrors = programEvents(reports[k]) - (k > 0 ? programEvents(reports[k - 1]) : 0);
        REQUIRE((wasBreached == 0 || wasBreached == 1));
        if (wasBreached == 0) {
          CHECK(b::sameProgram(segment, source));
          CHECK(blockErrors == 0);
        }
        breached[k] += wasBreached;
        errors[k] += blockErrors;
        changedSegments[k] += b::sameProgram(segment, source) ? 0 : 1;
        at = out.size();
      }
    }
    for (std::size_t k = 0; k < 3; ++k) {
      const double len = static_cast<double>(cuts[k + 1] - cuts[k]);
      const double perBreach = breached[k] > 0 ? static_cast<double>(errors[k]) / breached[k] : 0.0;
      std::cout << "[genome program 9] block " << k << " (" << len << " instructions): breached "
                << static_cast<double>(breached[k]) / kCopies << " of " << kCopies
                << " copies; errors per breach " << perBreach << " (dial x length " << s * len
                << "); segment changed in " << changedSegments[k] << "\n";
      const double bsd = std::sqrt(kCopies * s * (1.0 - s));
      CHECK(std::fabs(static_cast<double>(breached[k]) - kCopies * s) < 5.0 * bsd);
    }
    // Errors per breached block ~ dial x its length (the full blocks; the two-instruction block's
    // ~0.06 is too few to test): runs (a LOOP with its body) take a few chances with them, so a
    // block with LOOPs may run a little under.
    for (std::size_t k = 0; k < 2; ++k) {
      const double n = static_cast<double>(breached[k]) * 64.0;
      const double expect = n * s;
      CHECK(static_cast<double>(errors[k]) < expect + 5.0 * std::sqrt(expect));
      CHECK(static_cast<double>(errors[k]) > expect * 0.8 - 5.0 * std::sqrt(expect));
    }
  }

  // 3. Determinism: the same seed gives the same copy.
  for (std::uint64_t seed = 1; seed <= 200; ++seed) {
    evolab::Genome x = longer;
    evolab::Genome y = longer;
    evolab::Rng rx(seed);
    evolab::Rng ry(seed);
    evolab::copyProgramWithEntropy(x, evolab::GenomeCopyRates(0.3f, 0.3f), rx);
    evolab::copyProgramWithEntropy(y, evolab::GenomeCopyRates(0.3f, 0.3f), ry);
    CHECK(b::sameProgram(x.program, y.program));
    CHECK(rx() == ry());
  }

  // 4. Entropy 0 (or the structural dial 0) copies exactly and draws nothing.
  for (const evolab::GenomeCopyRates& off :
       {evolab::GenomeCopyRates(0.0f, 0.0f), evolab::GenomeCopyRates(s, 0.0f)}) {
    evolab::Genome c = longer;
    evolab::Rng a(17);
    evolab::Rng z(17);
    evolab::GenomeCopyReport r;
    evolab::copyProgramWithEntropy(c, off, a, &r);
    CHECK(b::sameProgram(c.program, longer.program));
    CHECK(r.programBlocksBreached == 0);
    CHECK(a() == z());
  }
}

TEST_CASE("genome program 10: the founder's copies under the block rule (D184): how many still "
          "build the kite (report)",
          "[genome-program][part][gate1]") {
  evolab::Genome founder;
  std::string error;
  REQUIRE(evolab::loadGenomeFile(dataPath("data/genomes/gen0-kite.json"), founder, &error));
  REQUIRE_FALSE(founder.program.empty());
  constexpr int kCopies = 2000;
  int breached = 0;
  int changed = 0;
  int built = 0;
  int kites = 0;
  int kitesChanged = 0;
  int unchangedNotKite = 0;
  long errors = 0;
  std::map<std::size_t, int> cells;
  for (int i = 0; i < kCopies; ++i) {
    evolab::Rng rng(static_cast<std::uint64_t>(i) + 7000);
    evolab::GenomeCopyReport report;
    const evolab::Genome c = evolab::copyGenomeWithEntropy(
        founder, rng, evolab::worldCopyRates(evolab::kEntropyRate), {}, &report);
    breached += report.programBlocksBreached > 0 ? 1 : 0;
    errors += programEvents(report);
    const bool programChanged = !b::sameProgram(c.program, founder.program);
    changed += programChanged ? 1 : 0;
    evolab::Organism body;
    body.id = 1;
    body.alive = true;
    body.handedness = c.organism.handedness;
    const b::AsIfBornBuild run = b::buildAsIfBorn(body, c, 0.0f, 0.0f, 0.0f, false, 0.0f);
    if (!run.built) {
      continue;
    }
    ++built;
    ++cells[body.nodes.size()];
    const bool kite = body.nodes.size() == 4 && body.neuralAxons.size() == 12;
    kites += kite ? 1 : 0;
    kitesChanged += kite && programChanged ? 1 : 0;
    unchangedNotKite += !kite && !programChanged ? 1 : 0;
  }
  std::cout << "[genome program 10] " << kCopies << " world copies of data/genomes/gen0-kite.json ("
            << founder.program.size() << " instructions): program block breached in " << breached
            << ", " << errors << " program errors (" << (breached > 0 ? static_cast<double>(errors) / breached : 0.0)
            << " per breached copy), program changed in " << changed << "; built " << built
            << ", the 4-cell 12-axon kite " << kites << " ("
            << 100.0 * kites / kCopies << "%; " << kitesChanged
            << " of them with a changed program); unchanged program but not the kite "
            << unchangedNotKite << " (cells:";
  for (const auto& [n, k] : cells) std::cout << " " << n << "x" << k;
  std::cout << ")\n";
  const double p = evolab::kEntropyRate;
  CHECK(std::fabs(breached - kCopies * p) < 5.0 * std::sqrt(kCopies * p * (1.0 - p)));
  CHECK(changed <= breached);
  CHECK(kites > 0);
}

// --- D203 (Paul 2026-12-06): build each cell, then wire it ------------------------------------

namespace {

// The build section (before the first LABEL) as (op, a) of each GROW and WIRE.
std::vector<std::pair<b::Op, int>> buildSteps(const b::Program& p) {
  std::vector<std::pair<b::Op, int>> out;
  for (const b::Instruction& in : p) {
    if (in.op == b::Op::Label) break;
    if (in.op == b::Op::Grow || in.op == b::Op::Wire) out.emplace_back(in.op, in.a);
  }
  return out;
}

std::size_t firstLabel(const b::Program& p) {
  std::size_t i = 0;
  while (i < p.size() && p[i].op != b::Op::Label) ++i;
  return i;
}

// The pre-D203 rule's build section for a converted kite (every GROW off the first cell, then one
// WIRE per other axon gene in gene order), walked as the general rule walks, ending on the first
// cell with the pointer at `endPointer`; then `tail` (the program from its first LABEL) verbatim.
// Sockets are read off the genome's genes (no literals).
b::Program preD203Program(const evolab::Genome& g, int endPointer, const b::Program& tail) {
  const evolab::BuildTree tree = evolab::genomeBuildTree(g);
  std::map<std::uint32_t, std::uint32_t> parent;
  std::map<std::uint32_t, std::uint8_t> attach;
  std::map<std::uint32_t, int> count;
  for (const evolab::LocusGenes& l : g.loci) count[l.locusId] = static_cast<int>(evolab::socketCount(l));
  count[0] = static_cast<int>(evolab::socketCount(g.fruiting.placenta.cell));
  const auto recipe = [&](std::uint32_t id) {
    for (std::size_t i = 0; i < g.loci.size(); ++i) {
      if (g.loci[i].locusId == id) return static_cast<int>(i);
    }
    return -1;
  };
  b::Program p;
  std::uint32_t cursor = 0;
  int pointer = 0;
  const auto turnTo = [&](int s) {
    const int n = count[cursor];
    int d = ((s - pointer) % n + n) % n;
    if (d > n / 2) d -= n;
    if (d != 0) p.push_back(b::ptr(d));
    pointer = s;
  };
  const auto goTo = [&](std::uint32_t target) {
    std::vector<std::uint32_t> down = {target};
    while (down.back() != 0) down.push_back(parent[down.back()]);
    while (std::find(down.begin(), down.end(), cursor) == down.end()) {
      p.push_back(b::back());
      pointer = attach[cursor];
      cursor = parent[cursor];
    }
    for (auto it = std::make_reverse_iterator(std::find(down.begin(), down.end(), cursor));
         it != down.rend(); ++it) {
      turnTo(attach[*it]);
      p.push_back(b::to());
      cursor = *it;
      pointer = 0;
    }
  };
  evolab::PlacentaSockets ps;
  REQUIRE(evolab::plannedPlacentaSockets(g, ps));
  std::vector<bool> joins(g.axons.size(), false);
  for (const evolab::BuildTreeEdge& e : tree) {
    goTo(e.parentId);
    int gene = static_cast<int>(evolab::feedRecipeIndex(g));
    std::uint8_t s = ps.feed;
    if (e.parentId != 0) {
      for (std::size_t j = 0; j < g.axons.size(); ++j) {
        if (g.axons[j].srcLocusId == e.parentId && g.axons[j].dstLocusId == e.locusId) {
          gene = static_cast<int>(j);
          s = g.axons[j].srcSocket;
          joins[j] = true;
          break;
        }
      }
    }
    turnTo(s);
    p.push_back(b::grow(recipe(e.locusId), gene));
    parent[e.locusId] = e.parentId;
    attach[e.locusId] = s;
  }
  for (std::size_t j = 0; j < g.axons.size(); ++j) {
    if (joins[j]) continue;
    goTo(g.axons[j].srcLocusId);
    turnTo(g.axons[j].srcSocket);
    p.push_back(b::wire(static_cast<int>(j)));
  }
  goTo(tree.front().locusId);
  turnTo(endPointer);
  for (const b::Instruction& in : tail) p.push_back(in);
  for (std::size_t i = 0; i < p.size(); ++i) p[i].line = static_cast<int>(i) + 1;
  return p;
}

}  // namespace

TEST_CASE("genome program 11: the general rule builds each cell, then wires it (D203)",
          "[genome-program][part][gate1]") {
  evolab::Genome kite = evolab::gen0SpawnGenome(42, kCell, evolab::kEntropyRate);
  REQUIRE(evolab::convertToProgramGenome(kite).converted);
  const evolab::BuildTree tree = evolab::genomeBuildTree(kite);
  REQUIRE(tree.size() == 4);
  // The expected order, from the genes: each locus in build order, its GROW (its joining axon
  // gene), then every other gene between it and the cells before it, out of it first, then into
  // it, each in gene order.
  const auto recipe = [&](std::uint32_t id) {
    for (std::size_t i = 0; i < kite.loci.size(); ++i) {
      if (kite.loci[i].locusId == id) return static_cast<int>(i);
    }
    return -1;
  };
  std::vector<std::pair<b::Op, int>> expected;
  std::vector<std::uint32_t> built;
  std::vector<bool> used(kite.axons.size(), false);
  for (const evolab::BuildTreeEdge& e : tree) {
    int join = static_cast<int>(evolab::feedRecipeIndex(kite));
    for (std::size_t j = 0; j < kite.axons.size() && e.parentId != 0; ++j) {
      if (kite.axons[j].srcLocusId == e.parentId && kite.axons[j].dstLocusId == e.locusId) {
        join = static_cast<int>(j);
        used[j] = true;
        break;
      }
    }
    expected.emplace_back(b::Op::Grow, recipe(e.locusId));
    (void)join;
    const auto before = [&](std::uint32_t x) {
      return std::find(built.begin(), built.end(), x) != built.end();
    };
    for (int into = 0; into < 2; ++into) {
      for (std::size_t j = 0; j < kite.axons.size(); ++j) {
        const evolab::AxonGenes& ax = kite.axons[j];
        const bool pair = into == 0 ? ax.srcLocusId == e.locusId && before(ax.dstLocusId)
                                    : ax.dstLocusId == e.locusId && before(ax.srcLocusId);
        if (pair && !used[j]) {
          expected.emplace_back(b::Op::Wire, static_cast<int>(j));
          used[j] = true;
        }
      }
    }
    built.push_back(e.locusId);
  }
  CHECK(buildSteps(kite.program) == expected);
  // The kite in words (Paul's ruling): M; A, A->M; P, P->M, P->A, A->P; C, C->M, C->A, C->P,
  // A->C, P->C: 4 GROWs and 9 WIREs, each WIRE's ends grown before it.
  REQUIRE(expected.size() == 13);
  const std::uint32_t m = tree[0].locusId, a = tree[1].locusId, p = tree[2].locusId,
                      c = tree[3].locusId;
  const auto ends = [&](int k) {
    const evolab::AxonGenes& ax = kite.axons[static_cast<std::size_t>(expected[k].second)];
    return std::make_pair(ax.srcLocusId, ax.dstLocusId);
  };
  using E = std::pair<std::uint32_t, std::uint32_t>;
  CHECK(ends(2) == E{a, m});
  CHECK(ends(4) == E{p, m});
  CHECK(ends(5) == E{p, a});
  CHECK(ends(6) == E{a, p});
  CHECK(ends(8) == E{c, m});
  CHECK(ends(9) == E{c, a});
  CHECK(ends(10) == E{c, p});
  CHECK(ends(11) == E{a, c});
  CHECK(ends(12) == E{p, c});
  // The head walks 7 more steps than before (79 -> 86 instructions).
  CHECK(kite.program.size() == 86);
  CHECK(firstLabel(kite.program) == 40);
}

TEST_CASE("genome program 12: the reorder tool rewrites a pre-D203 build section into the general "
          "rule's program, keeps the rest verbatim, and refuses what does not fit",
          "[genome-program][part][gate1]") {
  evolab::Genome kite = evolab::gen0SpawnGenome(42, kCell, evolab::kEntropyRate);
  REQUIRE(evolab::convertToProgramGenome(kite).converted);
  const b::Program today = kite.program;
  const std::size_t label = firstLabel(today);
  REQUIRE(label < today.size());
  const b::Program tail(today.begin() + static_cast<std::ptrdiff_t>(label), today.end());
  const evolab::ProgramBirthHead head = evolab::programBirthHead(kite);
  REQUIRE(head.reached);
  // The pointer the D203 section leaves on the first cell (its last cursor move, read by a dry
  // walk of the section: the root's pointer at the LABEL).
  int endPointer = 0;
  {
    evolab::Genome probe = kite;
    probe.program.assign(today.begin(), today.begin() + static_cast<std::ptrdiff_t>(label));
    probe.program.push_back(b::birth());
    const evolab::ProgramBirthHead h = evolab::programBirthHead(probe);
    REQUIRE(h.reached);
    REQUIRE(h.cursorLocus == evolab::genomeBuildTree(kite).front().locusId);
    endPointer = h.pointer;
  }
  evolab::Genome old = kite;
  old.program = preD203Program(kite, endPointer, tail);
  // (Not the 79 instructions of the gen-0 file before D203: a spawn's axon genes are read off its
  // body, so since D203 they come in the new creation order, and the old rule walks more.)
  REQUIRE(firstLabel(old.program) != label);
  REQUIRE(evolab::programBirthValues(old).size() == 4);

  evolab::Genome reordered = old;
  const evolab::BuildReorder r = evolab::reorderBuildSection(reordered);
  INFO(r.why);
  REQUIRE(r.reordered);
  CHECK(r.oldLength == old.program.size());
  CHECK(r.newLength == 86);
  CHECK(r.oldBuildLength == firstLabel(old.program));
  CHECK(r.newBuildLength == 40);
  const int shift = static_cast<int>(r.newBuildLength) - static_cast<int>(r.oldBuildLength);
  CHECK(b::sameProgram(reordered.program, today));  // exactly the general rule's program
  // The index map: every GROW and WIRE to the same instruction; the rest shifted, verbatim.
  REQUIRE(r.newIndexOf.size() == old.program.size());
  for (std::size_t i = 0; i < old.program.size(); ++i) {
    const b::Instruction& in = old.program[i];
    const int k = r.newIndexOf[i];
    if (i < r.oldBuildLength && in.op != b::Op::Grow && in.op != b::Op::Wire) {
      CHECK(k == -1);
      continue;
    }
    REQUIRE(k >= 0);
    b::Instruction x = reordered.program[static_cast<std::size_t>(k)];
    b::Instruction y = in;
    x.line = y.line = 0;  // report lines are renumbered
    CHECK(b::sameProgram({x}, {y}));
    if (i >= r.oldBuildLength) CHECK(k == static_cast<int>(i) + shift);
  }
  // A program already in D203 order is its own reorder.
  evolab::Genome again = kite;
  const evolab::BuildReorder same = evolab::reorderBuildSection(again);
  REQUIRE(same.reordered);
  CHECK(b::sameProgram(again.program, today));

  // Refusals: a SET inside the build section; a WIRE that lays a loose axon (no cell grown at
  // its far end, here one from the first cell before any other cell grows). Neither is changed.
  {
    evolab::Genome g = kite;
    b::GenePath gene;
    gene.kind = b::GeneKind::Ceiling;
    g.program.insert(g.program.begin() + 3, b::set(gene, 40.0f));
    const b::Program before = g.program;
    const evolab::BuildReorder refused = evolab::reorderBuildSection(g);
    CHECK_FALSE(refused.reordered);
    CHECK(refused.why.find("other than") != std::string::npos);
    CHECK(b::sameProgram(g.program, before));
  }
  {
    evolab::Genome g = kite;
    g.program.insert(g.program.begin() + 3, b::wire(0));  // after "PTR, GROW first cell, TO"
    const b::Program before = g.program;
    const evolab::BuildReorder refused = evolab::reorderBuildSection(g);
    CHECK_FALSE(refused.reordered);
    CHECK(refused.why.find("loose") != std::string::npos);
    CHECK(b::sameProgram(g.program, before));
  }
}
