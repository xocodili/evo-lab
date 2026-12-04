// The build program in the world (D177, D178, D180; Paul 2026-12-04; agent "wirein").
//
//   copy 1     (gate1) the copy never changes the loci or the axon genes' count and ends: structure
//              changes only through the program (D180), and a changed program can build another
//              body (the gen-0 path run on each copy, reported).
//   search 1   (gate1) the program is architecture (D178): the seed search's guard compares it,
//              and the search's variation never changes it.
//   bud world 1 (aspire) a fed parent in the clean tank, its bud built by its placenta's head one
//              instruction a tick: does the program reach BIRTH, or is the placenta resorbed, and
//              when (reported; reproduction is aspirational, D170).

#include "support/BudProgram.hpp"
#include "support/CleanTank.hpp"

#include "harness/GeneCatalog.hpp"
#include "harness/SeedSearch.hpp"
#include "sim/BuildProgram.hpp"
#include "sim/Chaos.hpp"
#include "sim/Genome.hpp"
#include "sim/GenomeIO.hpp"
#include "sim/OrganismParthenogenesis.hpp"
#include "sim/StemBinding.hpp"
#include "sim/StemPhysics.hpp"

#include <catch2/catch_test_macros.hpp>

#include <cstdint>
#include <fstream>
#include <iostream>
#include <map>
#include <sstream>
#include <string>
#include <vector>

namespace {

namespace b = evolab::build;

evolab::Genome loadGen0() {
  evolab::Genome g;
  std::string error;
  const bool ok = evolab::loadGenomeFile(
      std::string(EVOLAB_SOURCE_DIR) + "/data/genomes/gen0-kite.json", g, &error);
  INFO(error);
  REQUIRE(ok);
  REQUIRE_FALSE(g.program.empty());
  return g;
}

std::string readText(const std::string& path) {
  std::ifstream in(path);
  std::stringstream s;
  s << in.rdbuf();
  return s.str();
}

// The axon genes' ends (source and destination loci), in genome order.
std::vector<std::pair<std::uint32_t, std::uint32_t>> axonEnds(const evolab::Genome& g) {
  std::vector<std::pair<std::uint32_t, std::uint32_t>> out;
  for (const evolab::AxonGenes& a : g.axons) {
    out.emplace_back(a.srcLocusId, a.dstLocusId);
  }
  return out;
}

}  // namespace

TEST_CASE("copy 1: the copy never changes the loci or the axon genes' count and ends; structure "
          "changes only through the program (D180)",
          "[program-world][genome][part][gate1]") {
  const evolab::Genome gen0 = loadGen0();
  struct Dial {
    const char* name;
    evolab::GenomeCopyRates rates;
  };
  const Dial dials[] = {
      {"world", evolab::worldCopyRates(evolab::kEntropyRate)},
      {"structural 0.5", evolab::GenomeCopyRates{0.0f, 0.5f}},
      {"exact", evolab::GenomeCopyRates{0.0f, 0.0f}},
  };
  for (const Dial& dial : dials) {
    INFO(dial.name);
    int programChanged = 0;
    int bodiesBuilt = 0;
    int bodiesOtherShape = 0;  // cells or axons other than the kite's 4 and 12
    std::map<std::size_t, int> cellCounts;
    int unchangedButOther = 0;  // an unchanged program growing other than four cells
    evolab::Genome g = gen0;
    for (int i = 0; i < 300; ++i) {
      evolab::Rng rng(static_cast<std::uint64_t>(i) + 4400);
      evolab::GenomeCopyReport report;
      // From the gen-0 plan, and down a lineage (each copy from the last one).
      const evolab::Genome fromGen0 = evolab::copyGenomeWithEntropy(gen0, rng, dial.rates, {}, &report);
      g = evolab::copyGenomeWithEntropy(g, rng, dial.rates);
      for (const evolab::Genome* c : {static_cast<const evolab::Genome*>(&fromGen0),
                                      static_cast<const evolab::Genome*>(&g)}) {
        REQUIRE(c->morphology.loci.size() == gen0.morphology.loci.size());
        for (std::size_t k = 0; k < gen0.morphology.loci.size(); ++k) {
          CHECK(c->morphology.loci[k].nodeId == gen0.morphology.loci[k].nodeId);
          CHECK(c->morphology.loci[k].type == gen0.morphology.loci[k].type);
        }
        CHECK(c->loci.size() == gen0.loci.size());
        CHECK(axonEnds(*c) == axonEnds(gen0));
        CHECK(c->fruiting.buildOrder == gen0.fruiting.buildOrder);
      }
      CHECK(report.lociUnseated == 0);
      CHECK(report.bondsReseated == 0);
      CHECK(report.bondsFailed == 0);
      const bool changed = !b::sameProgram(fromGen0.program, gen0.program);
      programChanged += changed ? 1 : 0;
      // The body each copy's program builds on the gen-0 path (as if born, D187: the child's path;
      // not built where it gives no birth to a viable child).
      evolab::Organism body;
      body.id = 1;
      body.alive = true;
      body.handedness = fromGen0.organism.handedness;
      const b::AsIfBornBuild run =
          b::buildAsIfBorn(body, fromGen0, 0.0f, 0.0f, 0.0f, false, 0.0f);
      if (run.built) {
        ++bodiesBuilt;
        ++cellCounts[body.nodes.size()];
        bodiesOtherShape += body.nodes.size() != 4 || body.neuralAxons.size() != 12 ? 1 : 0;
        if (dial.rates.jitter == 0.0f && dial.rates.structural == 0.0f) {
          CHECK(body.nodes.size() == 4);  // an exact copy builds the kite
          CHECK(body.neuralAxons.size() == 12);
        }
        // Reported: an unchanged program can still grow fewer cells, where a socket-count change
        // (D92) moved the sockets its relative pointers land on, or a jittered planned length left
        // a cell no room (D67).
        unchangedButOther += !changed && body.nodes.size() != 4 ? 1 : 0;
      }
    }
    std::cout << "[copy 1] " << dial.name << ": 300 copies of the gen-0 plan: program changed in "
              << programChanged << "; gen-0 path run on each: built " << bodiesBuilt
              << ", other than 4 cells and 12 axons " << bodiesOtherShape
              << "; unchanged program but not 4 cells " << unchangedButOther << " (cells:";
    for (const auto& [n, count] : cellCounts) {
      std::cout << " " << n << "x" << count;
    }
    std::cout << ")\n";
    if (dial.rates.structural > 0.0f) {
      CHECK(programChanged > 0);
    } else {
      CHECK(programChanged == 0);
    }
  }
}

TEST_CASE("search 1: the build program is architecture (D178): the search's guard compares it and "
          "its variation never changes it",
          "[program-world][search][part][gate1]") {
  const evolab::Genome seed = loadGen0();
  evolab::harness::SearchSpace space;
  std::string error;
  REQUIRE(evolab::harness::searchSpaceFromJson(
      readText(std::string(EVOLAB_SOURCE_DIR) + "/data/search/stage1-genes.json"), seed, space,
      &error));
  INFO(error);
  // No searchable gene is in the program but a SET's or ADD's value (D190; the founder's SETs lay
  // in its adult values, D181, 2026-12-04). Was: no searchable gene in the program at all.
  int setValues = 0;
  for (const evolab::harness::SearchGene& g : space.genes) {
    if (g.path.rfind("program[", 0) != 0) {
      CHECK(g.path.find("program") == std::string::npos);
      continue;
    }
    INFO(g.path);
    const std::size_t i = std::stoul(g.path.substr(8));
    REQUIRE(i < seed.program.size());
    CHECK((seed.program[i].op == b::Op::Set || seed.program[i].op == b::Op::Add));
    CHECK(g.path.find(seed.program[i].op == b::Op::Set ? "].SET." : "].ADD.") !=
          std::string::npos);
    ++setValues;
  }
  CHECK(setValues > 0);
  for (const std::string& p : space.bitPaths) {
    CHECK(p.find("program") == std::string::npos);
  }
  const std::string architecture = evolab::harness::architectureText(seed);
  CHECK(architecture.find("program[0]") != std::string::npos);
  // Any change to any instruction argument is a change of architecture.
  {
    std::string why;
    // A loop count (D178 names it). The founder's program has no LOOP since it is the general
    // rule's (D183: unrolled, D179; until 2026-12-04 the looped kite program had one), so the
    // seed here is the founder with one LOOP appended (its own architecture text), and the
    // changed genome differs from it only in that count.
    evolab::Genome looped = seed;
    b::Instruction loop;
    loop.op = b::Op::Loop;
    loop.a = 3;
    looped.program.push_back(loop);
    const std::string loopedArchitecture = evolab::harness::architectureText(looped);
    CHECK(evolab::harness::sameArchitecture(loopedArchitecture, looped, &why));
    evolab::Genome loopCount = looped;
    ++loopCount.program.back().a;
    CHECK_FALSE(evolab::harness::sameArchitecture(loopedArchitecture, loopCount, &why));
    // A jump's template, on the founder's own launch loop (JMP? born).
    evolab::Genome jump = seed;
    bool found = false;
    for (b::Instruction& in : jump.program) {
      if (in.op == b::Op::JmpIf && !found) {
        in.a ^= 1;
        found = true;
      }
    }
    REQUIRE(found);
    CHECK_FALSE(evolab::harness::sameArchitecture(architecture, jump, &why));
    evolab::Genome pointer = seed;
    pointer.program.front().a += 1;
    CHECK_FALSE(evolab::harness::sameArchitecture(architecture, pointer, &why));
  }
  // The search's variation (its bit flips and gene values) leaves the program as it is, but for
  // its SET and ADD values (D190): the architecture is unchanged.
  const std::vector<float> genes = evolab::harness::readGenes(seed, space);
  for (std::uint64_t k = 1; k <= 30; ++k) {
    evolab::Rng rng(k);
    std::vector<float> x = genes;
    for (float& v : x) {
      v *= 1.0f + 0.1f * rng.range(-1.0f, 1.0f);
    }
    evolab::Genome out;
    std::string why;
    REQUIRE(evolab::harness::varyIndividual(seed, space, x, 0.25f, rng, architecture, out, &why));
    CHECK(evolab::harness::sameArchitecture(architecture, out, &why));
    REQUIRE(out.program.size() == seed.program.size());
    for (std::size_t i = 0; i < seed.program.size(); ++i) {
      b::Instruction in = out.program[i];
      if (in.op == b::Op::Set || in.op == b::Op::Add) {
        in.value = seed.program[i].value;
      }
      CHECK(b::sameInstruction(in, seed.program[i]));
    }
  }
}

TEST_CASE("bud world 1: a fed parent's bud is built by its placenta's head, one instruction a tick, "
          "until BIRTH or until the placenta is resorbed (report)",
          "[program-world][budding][life4][.aspire]") {
  // The clean tank: the gen-0 kite from data/genomes/gen0-kite.json, fed at the mouth every tick
  // (the feed bag). Two starts: the test-only forced start (the hub pays the placenta: the program
  // always gets a placenta), and a natural start by a mutant parent whose computer drives its bud
  // site at 1.0 in every template (life 4b's mutant gene value). Each runs until its first bud
  // ends: BIRTH executed (born, a colony on the failed cut, or an unviable bud's death), or the
  // placenta resorbed (it ran dry before BIRTH, D146), or the horizon.
  constexpr int kHorizon = 20000;
  struct Start {
    const char* name;
    bool forced;
    bool exactStructure;  // the copy's structural dial 0 (a test-only override): the program as is
  };
  int births = 0;
  for (const Start& start : {Start{"forced start", true, false},
                             Start{"bud-site drive 1.0", false, false},
                             Start{"bud-site drive 1.0, copy's structural dial 0", false, true}}) {
    evolab::Genome genome = loadGen0();
    if (!start.forced) {
      for (std::size_t i = 0; i < genome.loci.size(); ++i) {
        if (genome.morphology.loci[i].type != evolab::NeuronType::Computer) {
          continue;
        }
        evolab::LocusGenes& c = genome.loci[i];
        for (std::size_t s = 0; s < c.socketTypes.size(); ++s) {
          if (c.socketTypes[s] == evolab::SocketType::BudSite) {
            for (evolab::RegisterTemplate& t : c.energyRegister.templates) {
              t.drive[s] = evolab::valveLevel(1.0f);
            }
          }
        }
      }
    }
    evolab::testsupport::CleanTank tank;
    const std::uint32_t parentId = tank.seedGenome(genome, 42);
    REQUIRE(parentId != 0);
    evolab::ParthenogenesisPassOptions options;
    options.forceBudStart = start.forced;
    if (start.exactStructure) {
      options.copyRates =
          evolab::GenomeCopyRates{evolab::chaosJitterRate(evolab::kEntropyRate), 0.0f};
    }
    tank.population.setReproductionOptions(options);
    int placentaTick = -1;
    int launchTick = -1;
    int endTick = -1;
    std::string outcome = "horizon (no bud ended)";
    int instructions = 0;
    int waits = 0;
    int grows = 0;
    int growFizzles = 0;
    int headExecuted = 0;
    int headFizzled = 0;
    bool programChanged = false;
    for (int t = 1; t <= kHorizon && endTick < 0; ++t) {
      tank.step();
      const evolab::ReproductionPassReport& r = tank.population.lastReproductionReport();
      const evolab::Organism* parent = tank.population.findByLineage(parentId);
      if (placentaTick >= 0) {
        instructions += r.instructions;
        waits += r.instructionWaits;
        grows += r.buildSteps;
        growFizzles += r.buildStepsBlocked;
      }
      if (placentaTick < 0 && parent != nullptr && !parent->buds.empty()) {
        placentaTick = t;
        programChanged =
            !b::sameProgram(parent->buds.front().genome.program, genome.program);
        if (start.forced) {
          evolab::ParthenogenesisPassOptions once = options;
          once.forceBudStart = false;  // one bud
          tank.population.setReproductionOptions(once);
        }
      }
      if (placentaTick >= 0 && parent != nullptr && !parent->buds.empty()) {
        headExecuted = parent->buds.front().builder.executed;
        headFizzled = parent->buds.front().builder.fizzled;
        if (launchTick < 0 && evolab::build::budAtLaunch(*parent, 0) &&
            evolab::budPlanComplete(parent->buds.front())) {
          launchTick = t;
        }
      }
      if (r.births > 0 || r.colonies > 0) {
        endTick = t;
        outcome = r.births > 0 ? "BIRTH: born" : "BIRTH: a colony (the cut failed)";
        births += r.births;
      } else if (placentaTick >= 0 && r.budsReleased > 0) {
        endTick = t;
        outcome = "released unborn (placenta resorbed, or BIRTH on an unviable bud)";
      }
      if (parent == nullptr || !parent->alive) {
        endTick = t;
        outcome = "parent died";
      }
    }
    std::cout << "[bud world 1] " << start.name << ": placenta at tick " << placentaTick
              << (programChanged ? " (its copy changed the program)" : "")
              << ", launch reached at tick " << launchTick << ", ended at tick " << endTick
              << ": " << outcome << "; instructions executed " << instructions << " (head "
              << headExecuted << ", fizzled " << headFizzled << "), waits " << waits
              << ", GROWs " << grows << " (fizzled " << growFizzles << "); world audit bad ticks "
              << tank.auditBadTicks << "\n";
    CHECK(tank.auditBadTicks == 0);
    CHECK(tank.ledgerBadCellTicks == 0);
    if (start.forced) {
      CHECK(placentaTick > 0);
    }
  }
  // The aspiration (D170): a bud's program reaches BIRTH and the child is born.
  CHECK(births > 0);
}
