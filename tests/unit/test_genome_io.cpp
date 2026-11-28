// Genome save and load (D59, 2026-11-28; sim/GenomeIO.hpp): "plans can be saved at the end of a
// run and reloaded to start the next." The format, the bit-exact round trip, the strict reader,
// the gen-0 kite file (data/genomes/gen0-kite.json) and a body spawned from a loaded genome.
// The field-by-field census of the round trip is `law 3d` (test_laws.cpp).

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

#include <cmath>
#include <cstdint>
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
  genes.dstSocket = evolab::kNoSocket;
  genes.boneAngle = evolab::socketLocalTurn(0, evolab::kRegisterSocketCount);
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

TEST_CASE("genome io 1: a float is written in the shortest text that reads back to its bits",
          "[genome-io][part][gate1]") {
  const auto readsBack = [](float v) {
    const std::string text = evolab::geneFloatText(v);
    const float back = std::strtof(text.c_str(), nullptr);
    return std::memcmp(&back, &v, sizeof v) == 0;
  };
  CHECK(evolab::geneFloatText(0.5f) == "0.5");
  CHECK(evolab::geneFloatText(30.0f) == "30");
  CHECK(evolab::geneFloatText(-0.0f) == "-0");
  CHECK(evolab::geneFloatText(1.26f) == "1.26");
  const float specials[] = {std::numeric_limits<float>::min(),
                            std::numeric_limits<float>::denorm_min(),
                            std::numeric_limits<float>::max(),
                            -std::numeric_limits<float>::max(),
                            std::nextafter(1.0f, 2.0f),
                            3.14159265f,
                            1.0e9f,
                            16777217.0f};
  for (const float v : specials) {
    INFO(v);
    CHECK(readsBack(v));
  }
  // Every finite bit pattern drawn at random (200,000 draws).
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
    if (!readsBack(v)) {
      FAIL("does not read back: bits " << bits << " text " << evolab::geneFloatText(v));
    }
  }
  std::cout << "[genome io 1] random finite floats read back: " << checked << '\n';
  CHECK_THROWS(evolab::geneFloatText(std::numeric_limits<float>::infinity()));
  CHECK_THROWS(evolab::geneFloatText(std::numeric_limits<float>::quiet_NaN()));
}

TEST_CASE("genome io 2: save then load gives the same genome, bit for bit, through copies that "
          "change its structure",
          "[genome-io][part][gate1]") {
  const evolab::Genome gen0 = withUnended(evolab::gen0SpawnGenome(kGen0FileSpawnSeed, kCell));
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
    const evolab::Genome copy =
        evolab::copyGenomeWithEntropy(gen0, rng, {}, {true, 3}, &report);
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
  const std::string good = evolab::genomeToJson(evolab::gen0SpawnGenome(kGen0FileSpawnSeed, kCell));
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
      {"wrong format", replaced(good, "evolab.genome/1", "evolab.genome/2"), "format"},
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
  evolab::Genome bad = evolab::gen0SpawnGenome(kGen0FileSpawnSeed, kCell);
  bad.loci[1].tasteRadiusFactor = std::numeric_limits<float>::infinity();
  CHECK_THROWS(evolab::genomeToJson(bad));
  bad = evolab::gen0SpawnGenome(kGen0FileSpawnSeed, kCell);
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
  const evolab::Genome gen0 = evolab::gen0SpawnGenome(kGen0FileSpawnSeed, kCell);
  INFO("stale file? regenerate with: evo-lab --save-gen0-genome data/genomes/gen0-kite.json "
       "--seed 42");
  CHECK(evolab::genomeToJson(loaded) == evolab::genomeToJson(gen0));
  REQUIRE(loaded.morphology.loci.size() == 4);
  REQUIRE(loaded.axons.size() == 12);

  // The clean room's own gen-0 body (seedCamperAt, spawn seed 42) has this genome.
  evolab::testsupport::CleanTank gen0Tank;
  REQUIRE(gen0Tank.population.seedCamperAt(gen0Tank.world, kCell, evolab::kTerrainHeightScale,
                                           gen0Tank.siteX, gen0Tank.siteZ, kGen0FileSpawnSeed));
  CHECK(evolab::genomeToJson(evolab::extractGenome(gen0Tank.population.organisms().front())) ==
        evolab::genomeToJson(loaded));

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
  CHECK(body.ledgerEndowment == gen0Body.ledgerEndowment);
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
    for (std::uint64_t seed = 1; seed <= 200; ++seed) {
      evolab::Rng rng(seed);
      evolab::GenomeCopyReport report;
      const evolab::Genome copy = evolab::copyGenomeWithEntropy(loaded, rng, {}, {}, &report);
      const evolab::Genome reloaded = roundTrip(copy);
      const std::uint32_t copyId = copies.seedGenome(reloaded, kGen0FileSpawnSeed);
      REQUIRE(copyId != 0);
      ++spawned;
      const bool same = evolab::genomeToJson(evolab::extractGenome(*copies.population.findById(
                            copyId))) == evolab::genomeToJson(copy);
      exact += same ? 1 : 0;
      const bool structural = copy.loci.size() != loaded.loci.size() ||
                              copy.axons.size() != loaded.axons.size() ||
                              !report.socketListsChanged.empty() || report.socketTypeFlips > 0 ||
                              report.bondsReseated > 0 ||
                              copy.organism.handedness != loaded.organism.handedness ||
                              copy.fruiting.buildOrder != loaded.fruiting.buildOrder;
      if (!structural) {
        ++jitterOnly;
        jitterOnlyExact += same ? 1 : 0;
      }
    }
    std::cout << "[genome io 4] copies spawned from their file: " << spawned << ", read back exactly "
              << exact << "; jitter-only copies " << jitterOnly << ", exact " << jitterOnlyExact
              << '\n';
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
