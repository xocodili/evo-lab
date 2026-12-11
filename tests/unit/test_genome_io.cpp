// Genome save and load (D59, 2026-11-28; sim/GenomeIO.hpp): "plans can be saved at the end of a
// run and reloaded to start the next." The format, the bit-exact round trip, the strict reader,
// the gen-0 kite file (data/genomes/gen0-kite.json) and a body spawned from a loaded genome.
// The field-by-field census of the round trip is `law 3d` (test_laws.cpp).

#include "sim/BuildProgram.hpp"
#include "sim/CampTopology.hpp"
#include "sim/CellPopulation.hpp"
#include "sim/Genome.hpp"
#include "sim/GenomeIO.hpp"
#include "sim/LocalFrames.hpp"
#include "sim/Organism.hpp"
#include "sim/StemBinding.hpp"
#include "sim/StemPhysics.hpp"
#include "sim/WorldConstants.hpp"
#include "support/CleanTank.hpp"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iostream>
#include <limits>
#include <random>
#include <sstream>
#include <string>
#include <vector>

namespace {

constexpr float kCell = evolab::kWorldCellSize;
// The spawn seed the gen-0 kite file was written from (the clean room's, test_budding.cpp).
constexpr std::uint64_t kGen0FileSpawnSeed = 42;

std::string gen0FilePath() { return std::string(EVOLAB_SOURCE_DIR) + "/data/genomes/gen0-kite.json"; }

std::string readText(const std::string& path) {
  std::ifstream file(path, std::ios::binary);
  std::ostringstream text;
  text << file.rdbuf();
  return text.str();
}

evolab::Genome roundTrip(const evolab::Genome& g) {
  evolab::Genome back;
  std::string error;
  const bool ok = evolab::genomeFromJson(evolab::genomeToJson(g), back, &error);
  INFO(error);
  REQUIRE(ok);
  return back;
}

// The census genome's unended axon gene (D102), as test_laws.cpp builds it.
evolab::Genome withUnended(evolab::Genome g) {
  evolab::AxonGenes genes = g.axons.front();
  genes.srcLocusId = evolab::kCampMouthId;
  genes.dstLocusId = 0;
  genes.srcSocket = 0;
  genes.dstSocket = evolab::kNoSocket;  // its bone along socket 0 (D185)
  genes.boneRestLength = 1.5f * evolab::nominalBoneLength(kCell);
  g.axons.push_back(genes);
  return g;
}

std::string replaced(std::string text, const std::string& from, const std::string& to) {
  const std::size_t at = text.find(from);
  REQUIRE(at != std::string::npos);
  return text.replace(at, from.size(), to);
}

}  // namespace

TEST_CASE("genome io 1: a real gene is held to 6 decimals (D121) and written with exactly 6, which "
          "read back to its bits",
          "[genome-io][part][gate1]") {
  // Was "a float is written in the shortest text that reads back to its bits" (0.5 -> "0.5",
  // 30 -> "30", -0 -> "-0", 1.26 -> "1.26"; every finite float written). Since D121 a real gene is
  // held to 6 decimals and written as exactly that text; a value not held to them is refused.
  CHECK(evolab::geneFloatText(0.5f) == "0.500000");
  CHECK(evolab::geneFloatText(30.0f) == "30.000000");
  CHECK(evolab::geneFloatText(-0.0f) == "-0.000000");
  CHECK(evolab::geneFloatText(1.26f) == "1.260000");
  // Ties away from zero: 1/128 = 0.0078125 exactly (7,812.5 millionths).
  CHECK(evolab::geneDecimalText(0.0078125f) == "0.007813");
  CHECK(evolab::geneDecimalText(-0.0078125f) == "-0.007813");
  CHECK(evolab::geneDecimal(0.0078125f) == std::strtof("0.007813", nullptr));
  // A value not held to 6 decimals is refused by the writer; its held value is written.
  CHECK_THROWS(evolab::geneFloatText(3.14159265f));
  CHECK(evolab::geneFloatText(evolab::geneDecimal(3.14159265f)) == "3.141593");
  CHECK(evolab::geneDecimal(-1.0e-7f) == 0.0f);
  CHECK(std::signbit(evolab::geneDecimal(-1.0e-7f)));  // -0 keeps its sign
  const auto heldReadsBack = [](float v) {
    const float q = evolab::geneDecimal(v);
    const std::string text = evolab::geneFloatText(q);  // does not throw: q is held
    const float back = std::strtof(text.c_str(), nullptr);
    const float again = evolab::geneDecimal(q);
    return std::memcmp(&back, &q, sizeof q) == 0 && std::memcmp(&again, &q, sizeof q) == 0;
  };
  const float specials[] = {std::numeric_limits<float>::min(),
                            std::numeric_limits<float>::denorm_min(),
                            std::numeric_limits<float>::max(),
                            -std::numeric_limits<float>::max(),
                            std::nextafter(1.0f, 2.0f),
                            3.14159265f,
                            12.3456789f,
                            8388607.5f,
                            1.0e9f,
                            16777217.0f};
  for (const float v : specials) {
    INFO(v);
    CHECK(heldReadsBack(v));
  }
  // The text and value are the locale-free path's (std::to_chars / from_chars, QA 2026-11-29
  // minor 16; fx 2026-11-30), bit-identical to the snprintf / strtof path they replaced.
  const auto printfText = [](float x) {
    char buf[96];
    const double a = std::fabs(static_cast<double>(x));
    if (a >= 8388608.0) {
      std::snprintf(buf, sizeof buf, "%.6f", static_cast<double>(x));
      return std::string(buf);
    }
    const auto q = static_cast<unsigned long long>(std::round(a * 1.0e6));
    std::snprintf(buf, sizeof buf, "%s%llu.%06llu", std::signbit(x) ? "-" : "", q / 1000000ULL,
                  q % 1000000ULL);
    return std::string(buf);
  };
  const auto sameAsPrintf = [&](float v) {
    const std::string text = printfText(v);
    const float old = std::strtof(text.c_str(), nullptr);
    const float now = evolab::geneDecimal(v);
    return evolab::geneDecimalText(v) == text && std::memcmp(&old, &now, sizeof old) == 0;
  };
  for (const float v : specials) {
    INFO(v);
    CHECK(sameAsPrintf(v));
  }
  // Every finite bit pattern drawn at random (200,000 draws): its held value is within half a
  // millionth (and half its own spacing) of it, idempotent, and written text reads back to it.
  std::mt19937 rng(7);
  int checked = 0;
  for (int i = 0; i < 200000; ++i) {
    const std::uint32_t bits = rng();
    float v = 0.0f;
    std::memcpy(&v, &bits, sizeof v);
    if (!std::isfinite(v)) {
      continue;
    }
    ++checked;
    const float q = evolab::geneDecimal(v);
    const double spacing = std::fabs(static_cast<double>(std::nextafter(q, 2.0f * q + 1.0f)) - q);
    if (!heldReadsBack(v) || !sameAsPrintf(v) ||
        std::fabs(static_cast<double>(q) - static_cast<double>(v)) > 0.5e-6 + spacing) {
      FAIL("not held: bits " << bits << " text " << evolab::geneDecimalText(v));
    }
  }
  std::cout << "[genome io 1] random finite floats held and read back: " << checked << '\n';
  CHECK_THROWS(evolab::geneFloatText(std::numeric_limits<float>::infinity()));
  CHECK_THROWS(evolab::geneFloatText(std::numeric_limits<float>::quiet_NaN()));
}

TEST_CASE("genome io 2: save then load gives the same genome, bit for bit, through copies that "
          "change its structure",
          "[genome-io][part][gate1]") {
  const evolab::Genome gen0 =
      withUnended(evolab::gen0SpawnGenome(kGen0FileSpawnSeed, kCell, evolab::kEntropyRate));
  {
    const evolab::Genome back = roundTrip(gen0);
    CHECK(evolab::genomeToJson(back) == evolab::genomeToJson(gen0));
    const evolab::AxonGenes& unended = back.axons.back();
    CHECK(unended.dstLocusId == 0);
    CHECK(unended.dstSocket == evolab::kNoSocket);
  }
  // Copies at the world's rates: socket counts, loci, axons and templates change; each one
  // reads back to the same text (the text is a function of the bits: law 3d walks the fields).
  int structural = 0;
  for (std::uint64_t seed = 1; seed <= 300; ++seed) {
    evolab::Rng rng(seed);
    evolab::GenomeCopyReport report;
    const evolab::Genome copy = evolab::copyGenomeWithEntropy(
        gen0, rng, evolab::worldCopyRates(evolab::kEntropyRate), {true, 3}, &report);
    structural += report.socketListsChanged.empty() && copy.loci.size() == gen0.loci.size() &&
                          copy.axons.size() == gen0.axons.size()
                      ? 0
                      : 1;
    const std::string text = evolab::genomeToJson(copy);
    evolab::Genome back;
    REQUIRE(evolab::genomeFromJson(text, back));
    REQUIRE(evolab::genomeToJson(back) == text);
  }
  std::cout << "[genome io 2] 300 copies round-tripped, " << structural
            << " with a structural change\n";
  CHECK(structural > 0);
}

TEST_CASE("genome io 3: the reader is strict: every deviation is refused with its path",
          "[genome-io][part][gate1]") {
  const std::string good = evolab::genomeToJson(
      evolab::gen0SpawnGenome(kGen0FileSpawnSeed, kCell, evolab::kEntropyRate));
  {
    evolab::Genome g;
    REQUIRE(evolab::genomeFromJson(good, g));
  }
  struct Bad {
    const char* what;
    std::string text;
    const char* errorHas;
  };
  const std::vector<Bad> bads = {
      // D238 (2026-12-11): the format is evolab.genome/8 (was /7 since D202, /6 since D195, /5
      // since D194, /4 since D173, /3 since D165); the "wrong format" is now /9 (was /8).
      {"wrong format", replaced(good, "evolab.genome/8", "evolab.genome/9"), "format"},
      // Format 1 wrote valves as drives in [0, 1]; since D116 they are levels (format 2).
      {"format 1", replaced(good, "evolab.genome/8", "evolab.genome/1"), "format"},
      // D202: an axon's layout is six widths, each at most 32 bits, at most 32 in all; a /7 axon
      // must carry one.
      {"a layout past 32 bits", replaced(good, "\"layout\": [1, 1, 1, 1, 1, 1]",
                                         "\"layout\": [30, 1, 1, 1, 1, 1]"),
       "at most 32"},
      {"a layout of five widths", replaced(good, "\"layout\": [1, 1, 1, 1, 1, 1]",
                                           "\"layout\": [1, 1, 1, 1, 1]"),
       "expected 6 widths"},
      {"no layout", replaced(good, "\"layout\"", "\"layoutX\""), "layout"},
      // D194: a store ceiling is a whole number of bytes, and a /5 cell must carry one.
      {"a fractional ceiling", replaced(good, "\"storeCeiling\": 15.000000", "\"storeCeiling\": 15.500000"),
       "whole number"},
      {"no ceiling", replaced(good, "\"storeCeiling\"", "\"storeCeilingX\""), "storeCeiling"},
      // D165: a pattern bit field past 6 bits is refused; a /3 file without the thresholds too.
      // D202 (format 7): an expected level past 63 is refused, and a slot of other than six.
      {"an expected level past 63",
       replaced(good, "\"expected\": [[", "\"expected\": [[64, 0, 0, 0, 0, 0], ["), "out of range"},
      {"a slot of five levels",
       replaced(good, "\"care\": [[", "\"care\": [[0, 0, 0, 0, 0], ["), "expected 6 levels"},
      {"no thresholds", replaced(good, "\"senseThresholds\"", "\"senseThresholdsX\""),
       "senseThresholds"},
      {"a valve as a fraction", replaced(good, "\"drive\": [0, ", "\"drive\": [0.5, "),
       "expected a non-negative integer"},
      {"a valve past 63", replaced(good, "\"drive\": [0, ", "\"drive\": [64, "), "out of range"},
      {"missing key", replaced(good, "\"tumbleRateFactor\": ", "\"tumbleRateFactorX\": "),
       "tumbleRateFactor"},
      {"unknown key", replaced(good, "\"handedness\"", "\"extra\": 1, \"handedness\""),
       "unknown key \"extra\""},
      {"duplicate key", replaced(good, "\"handedness\"", "\"forgetTicks\": 1, \"handedness\""),
       "duplicate key"},
      {"trailing comma", replaced(good, "\"right\"", "\"right\","), "expected a key"},
      {"bad socket letter", replaced(good, "\"sockets\": \"VVVJJJVV\"", "\"sockets\": \"VVVJJJVX\""),
       "socket letter"},
      {"non-finite", replaced(good, "\"forgetTicks\": ", "\"forgetTicks\": 1e99, \"x\": "),
       "not a finite float"},
      {"id 0 as an integer", replaced(good, "\"id\": 1,", "\"id\": 0,"), "null"},
      {"socket out of range", replaced(good, "\"srcSocket\": 4", "\"srcSocket\": 255"),
       "out of range"},
      {"leading zero", replaced(good, "\"id\": 1,", "\"id\": 01,"), "expected"},
      {"trailing content", good + "{}", "trailing content"},
      {"bad hand", replaced(good, "\"right\"", "\"up\""), "handedness"},
      {"a string for a number", replaced(good, "\"forgetTicks\": ", "\"forgetTicks\": \"1\", \"y\": "),
       "expected a number"},
  };
  for (const Bad& bad : bads) {
    INFO(bad.what);
    evolab::Genome g;
    g.axons.resize(3);  // unchanged on failure
    std::string error;
    CHECK_FALSE(evolab::genomeFromJson(bad.text, g, &error));
    INFO("error: " << error);
    CHECK(error.find(bad.errorHas) != std::string::npos);
    CHECK(g.axons.size() == 3);
  }
  // The writer refuses what it cannot write.
  evolab::Genome bad = evolab::gen0SpawnGenome(kGen0FileSpawnSeed, kCell, evolab::kEntropyRate);
  bad.loci[1].tasteRadiusFactor = std::numeric_limits<float>::infinity();
  CHECK_THROWS(evolab::genomeToJson(bad));
  bad = evolab::gen0SpawnGenome(kGen0FileSpawnSeed, kCell, evolab::kEntropyRate);
  bad.loci[0].locusId = 99;
  CHECK_THROWS(evolab::genomeToJson(bad));
}

TEST_CASE("genome io 4: data/genomes/gen0-kite.json is the gen-0 kite (spawn seed 42), and a body "
          "spawned from it is built by the gen-0 factory and reads back as its genome",
          "[genome-io][part][gate1]") {
  evolab::Genome loaded;
  std::string error;
  const bool ok = evolab::loadGenomeFile(gen0FilePath(), loaded, &error);
  INFO(error);
  REQUIRE(ok);
  // The file is the writer's own text (canonical) and holds today's gen-0 kite. If gen-0's seeds
  // change, regenerate it: evo-lab --save-gen0-genome data/genomes/gen0-kite.json --seed 42.
  // D173 (2026-12-04): the file is the gen-0 spawn's genome converted to its program form (by the
  // general conversion rule, D183; P and C re-expressed off M, D177): --save-gen0-genome saves a program genome.
  // Was: the file equal to gen0SpawnGenome itself.
  // D177 (2026-12-04): the gen-0 spawn is built by its converted program, so the genome its cells
  // carry has the program already (was: none, converted here). If the file differs, it is stale:
  // regenerate it (the integrator does, after the program-builder and converter merges).
  evolab::Genome gen0 = evolab::gen0SpawnGenome(kGen0FileSpawnSeed, kCell, evolab::kEntropyRate);
  REQUIRE_FALSE(gen0.program.empty());
  INFO("stale file? regenerate with: evo-lab --save-gen0-genome data/genomes/gen0-kite.json "
       "--seed 42");
  CHECK(evolab::genomeToJson(loaded) == evolab::genomeToJson(gen0));
  REQUIRE(loaded.morphology.loci.size() == 4);
  REQUIRE(loaded.axons.size() == 12);

  // The clean room's own gen-0 body (seedCamperAt, spawn seed 42) has this genome.
  evolab::testsupport::CleanTank gen0Tank;
  REQUIRE(gen0Tank.population.seedCamperAt(gen0Tank.world, kCell, evolab::kTerrainHeightScale,
                                           gen0Tank.siteX, gen0Tank.siteZ, kGen0FileSpawnSeed));
  // D177 (2026-12-04): its carried plan has its program (the gen-0 factory runs it), so it reads
  // back as the program genome itself. (Until 2026-12-04: no program, converted here; before
  // D173: extractGenome of it equal to the file.)
  {
    const evolab::Genome extracted =
        evolab::extractGenome(gen0Tank.population.organisms().front());
    CHECK_FALSE(extracted.program.empty());
    CHECK(evolab::genomeToJson(extracted) == evolab::genomeToJson(loaded));
  }

  // A body spawned from the file reads back as the file's genome (every gene, bone and socket).
  evolab::testsupport::CleanTank tank;
  const std::uint32_t id = tank.seedGenome(loaded, kGen0FileSpawnSeed);
  REQUIRE(id != 0);
  const evolab::Organism& body = *tank.population.findById(id);
  CHECK(body.nodes.size() == 4);
  CHECK(body.neuralAxons.size() == 12);
  CHECK(evolab::stem::ledgerImbalancedNodes(body) == 0);
  CHECK(tank.population.energyAudit().drift() == 0);
  const evolab::Genome readBack = evolab::extractGenome(body);
  CHECK(evolab::genomeToJson(readBack) == evolab::genomeToJson(loaded));
  // Same endowment as the gen-0 body (the spawn stream's store and the D55 structure).
  const evolab::Organism& gen0Body = gen0Tank.population.organisms().front();
  // D177 (2026-12-04): the file's build tree is its program's (P and C off M: the general rule's
  // growth tree, D183); the gen-0 spawn's carried plan has no program, so its tree is still the
  // old guess (P and C off A, the shorter jittered sides). Each build step's bone is priced on its
  // tree edge's rest length (D55, endowGen0Structure), so the endowments differ by exactly those
  // bones' prices (cumulative rounding: within one unit). Was: the endowments equal.
  {
    const auto treeBones = [](const evolab::Genome& plan) {
      double price = 0.0;
      std::vector<std::uint32_t> built;
      for (std::uint32_t id : plan.fruiting.buildOrder) {
        const evolab::BuildAttachChoice c = evolab::chooseBuildAttach(plan, id, [&](std::uint32_t o) {
          return std::find(built.begin(), built.end(), o) != built.end();
        });
        built.push_back(id);
        if (c.found) price += static_cast<double>(evolab::stem::lengthBuildCost(c.restLength));
      }
      return price;
    };
    const double expected = treeBones(loaded) - treeBones(*gen0Body.nodes.front().plan);
    const double actual = static_cast<double>(body.ledgerEndowment) -
                          static_cast<double>(gen0Body.ledgerEndowment);
    std::cout << "[genome io 4] endowment, file body vs gen-0 body: " << actual
              << " (tree bones' price difference " << expected << ")\n";
    CHECK(std::fabs(actual - expected) <= 1.0);
  }
  for (const evolab::SkeletonNode& node : body.nodes) {
    const evolab::SkeletonNode* twin = gen0Body.findNode(node.id);
    REQUIRE(twin != nullptr);
    CHECK(node.structuralMass == twin->structuralMass);
  }
  // Evolved plans too: copies at the world's rates (each axon's bone jittered on its own, so the
  // two bones of a pair differ), saved, loaded and spawned, read back as the copy.
  {
    evolab::testsupport::CleanTank copies;
    int exact = 0;
    int spawned = 0;
    int jitterOnly = 0;
    int jitterOnlyExact = 0;
    int unborn = 0;
    for (std::uint64_t seed = 1; seed <= 200; ++seed) {
      evolab::Rng rng(seed);
      evolab::GenomeCopyReport report;
      const evolab::Genome copy = evolab::copyGenomeWithEntropy(
          loaded, rng, evolab::worldCopyRates(evolab::kEntropyRate), {}, &report);
      const evolab::Genome reloaded = roundTrip(copy);
      const std::uint32_t copyId = copies.seedGenome(reloaded, kGen0FileSpawnSeed);
      // D187 (2026-12-04): a spawn is built as if born, by the child's path; a copy whose program
      // gives no birth to a viable child (a GROW with no room, a mutated program) gives no body,
      // as its bud would have died. Such a copy is counted, and its as-if-born build confirms it.
      if (copyId == 0) {
        evolab::Organism none;
        CHECK_FALSE(evolab::build::buildAsIfBorn(none, reloaded, 0.0f, 0.0f, 0.0f, false, 0.0f)
                        .built);
        ++unborn;
        continue;
      }
      ++spawned;
      const bool same = evolab::genomeToJson(evolab::extractGenome(*copies.population.findById(
                            copyId))) == evolab::genomeToJson(copy);
      exact += same ? 1 : 0;
      const bool structural = copy.loci.size() != loaded.loci.size() ||
                              copy.axons.size() != loaded.axons.size() ||
                              !report.socketListsChanged.empty() || report.socketTypeFlips > 0 ||
                              report.bondsReseated > 0 ||
                              copy.organism.handedness != loaded.organism.handedness ||
                              copy.fruiting.buildOrder != loaded.fruiting.buildOrder ||
                              // D173: the program is structure (it sets the build tree, D177)
                              !evolab::build::sameProgram(copy.program, loaded.program);
      if (!structural) {
        ++jitterOnly;
        jitterOnlyExact += same ? 1 : 0;
      }
    }
    std::cout << "[genome io 4] copies spawned from their file: " << spawned << " (unborn "
              << unborn << "), read back exactly " << exact << "; jitter-only copies spawned "
              << jitterOnly << ", exact " << jitterOnlyExact << '\n';
    CHECK(spawned > 0);
    CHECK(jitterOnly > 0);
    CHECK(jitterOnlyExact == jitterOnly);
  }

  // And it lives: 200 fed ticks, the world ledger 0 every tick.
  tank.feedbag.attach(id);
  for (int t = 0; t < 200; ++t) {
    tank.step();
  }
  CHECK(tank.auditBadTicks == 0);
  CHECK(tank.ledgerBadCellTicks == 0);
  CHECK(tank.population.findById(id)->alive);
}

TEST_CASE("genome io 5: every real gene holds at most 6 decimals (D121) through many copies and "
          "spawns, and every such genome saves and loads bit for bit",
          "[genome-io][part][gate1]") {
  // Every number the writer emits is an integer (ids, sockets, valve levels, the build order) or
  // a real gene with exactly 6 decimals: read off the text itself, independently of the helper.
  // Numbers inside a string (the program's instruction words, D173: "SET drive[0,@] 63.000000 ;
  // 12") are read too, ended by a space or the closing quote (2026-12-04: the gen-0 spawn carries
  // its program since D177, so its text holds them).
  const auto numbersHeld = [](const std::string& text, int& reals) {
    bool ok = true;
    bool inString = false;
    for (std::size_t i = 0; i < text.size();) {
      const char c = text[i];
      if (c == '"') {
        inString = !inString;
        ++i;
        continue;
      }
      const bool starts = (c == '-' || (c >= '0' && c <= '9')) &&
                          (i == 0 || text[i - 1] == ' ' || text[i - 1] == '[');
      if (!starts) {
        ++i;
        continue;
      }
      std::size_t j = i + 1;
      while (j < text.size() && text[j] >= '0' && text[j] <= '9') ++j;
      if (j < text.size() && text[j] == '.') {
        std::size_t k = j + 1;
        while (k < text.size() && text[k] >= '0' && text[k] <= '9') ++k;
        ok = ok && k - j - 1 == 6;
        ++reals;
        j = k;
      }
      ok = ok && (j >= text.size() || text[j] == ',' || text[j] == ']' || text[j] == '\n' ||
                  text[j] == '}' || (inString && (text[j] == ' ' || text[j] == '"')));
      i = j;
    }
    return ok;
  };
  // A lineage of 300 generations at the world's rates (structure included), each generation saved
  // and loaded: the text holds 6 decimals, and the load is the genome bit for bit.
  evolab::Genome g = evolab::gen0SpawnGenome(kGen0FileSpawnSeed, kCell, evolab::kEntropyRate);
  evolab::Rng rng(2026);
  int reals = 0;
  int bad = 0;
  for (int gen = 0; gen < 300; ++gen) {
    g = evolab::copyGenomeWithEntropy(g, rng, evolab::worldCopyRates(evolab::kEntropyRate));
    const std::string text = evolab::genomeToJson(g);  // throws on a real gene not held
    bad += numbersHeld(text, reals) ? 0 : 1;
    evolab::Genome back;
    REQUIRE(evolab::genomeFromJson(text, back));
    evolab::Genome held = back;
    evolab::holdGeneDecimals(held);  // holding a held genome changes nothing
    CHECK(evolab::genomeToJson(held) == text);
    CHECK(evolab::genomeToJson(back) == text);
    g = back;
  }
  // Gen-0 spawns on 50 spawn seeds (the spawn jitter held, D121).
  for (std::uint64_t seed = 1; seed <= 50; ++seed) {
    const std::string text =
        evolab::genomeToJson(evolab::gen0SpawnGenome(seed, kCell, evolab::kEntropyRate));
    bad += numbersHeld(text, reals) ? 0 : 1;
  }
  // The spawned body itself carries its genes held (holdBodyGeneDecimals): every real gene of
  // every cell and axon equals its held value.
  {
    evolab::testsupport::CleanTank tank;
    REQUIRE(tank.population.seedCamperAt(tank.world, kCell, evolab::kTerrainHeightScale,
                                         tank.siteX, tank.siteZ, kGen0FileSpawnSeed));
    const evolab::Organism& body = tank.population.organisms().front();
    int unheld = 0;
    const auto check = [&](float x) { unheld += evolab::geneDecimal(x) == x ? 0 : 1; };
    for (const evolab::SkeletonNode& n : body.nodes) {
      for (float x : {n.activationBias, n.tasteRadiusFactor,
                      n.senseConeDirection, n.senseConeHalfAngle, n.senseConeRangeFactor,
                      n.startingStoreGene, n.biteBytesGene, n.cellGraceGene, n.selfWeight}) {
        check(x);  // D165: the fill and attention weights are retired (thresholds are levels)
      }
      for (const evolab::RegisterTemplate& t : n.energyRegister.templates) {
        for (float e : t.emission) check(e);  // D165: patterns and masks are bits
      }
    }
    for (const evolab::NeuralAxon& a : body.neuralAxons) {
      for (float x : {a.believeWeightGene, a.believeLearnRate, a.ruleA, a.ruleB, a.ruleC, a.ruleD,
                      a.feedWeightGene, a.feedLearnRate, a.upkeepGraceGene, a.boneRestLength}) {
        check(x);  // D185: a bone's direction is its socket's, no gene (not held)
      }
    }
    for (float x : {body.peripheralStoreCapFactor, body.hubStoreCapFactor, body.tumbleRateFactor,
                    body.tumbleTurnFactor, body.tumbleChiralityBias, body.perceptorLightWeight,
                    body.eligibilityTicks, body.forgetTicks}) {
      check(x);
    }
    CHECK(unheld == 0);
  }
  std::cout << "[genome io 5] 300 generations and 50 spawns: " << reals
            << " real genes written, every one with 6 decimals; texts not held: " << bad << '\n';
  CHECK(bad == 0);
  CHECK(reals > 0);
}
