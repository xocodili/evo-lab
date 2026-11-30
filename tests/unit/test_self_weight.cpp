// Activation reads the cell's own state byte (D148, Paul 2026-11-30): a duplication of the
// existing interoception, no new wire. The level a cell secretes (stem::stemStateByte) already
// goes out on its axons and into its register's own slot (D57); computeActivations now also reads
// it, as a deviation from the cell's own recent mean (kept as each axon keeps its preMean),
// through a per-cell heritable weight, LocusGenes::selfWeight: seed 0 on every cell, additive
// jitter at the dial in a copy (kept on [-1, 1], like believeWeightGene), written and read with
// the genome (a file without the key loads with 0). Heritable only (no lifetime learning).
//   drive = bias + sum(believeWeight x signalDeviation) + selfWeight x (own level - selfMean) / 63

#include "sim/CellConstants.hpp"
#include "sim/CellPopulation.hpp"
#include "sim/Chaos.hpp"
#include "sim/Genome.hpp"
#include "sim/GenomeIO.hpp"
#include "sim/NeuronSignal.hpp"
#include "sim/Organism.hpp"
#include "sim/StemBinding.hpp"
#include "sim/StemPhysics.hpp"
#include "sim/WorldConstants.hpp"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <string>

namespace {

constexpr float kCell = evolab::kWorldCellSize;

evolab::Organism spawnedKite(std::uint64_t seed) {
  evolab::Organism o = evolab::makeCamperOrganism(1, 0.0f, 0.0f, 1.0f, 100000, 0,
                                                  evolab::nominalBoneLength(kCell), 0.0f);
  evolab::Rng rng(seed);
  o.finalizeSpawn(evolab::kEntropyRate, rng);
  return o;
}

evolab::SkeletonNode& mouthOf(evolab::Organism& o) {
  for (evolab::SkeletonNode& n : o.nodes) {
    if (n.alive && n.neuron == evolab::NeuronType::Mouth) {
      return n;
    }
  }
  FAIL("no mouth");
  return o.nodes.front();
}

// The mouth's activation with the inbound axons silenced (weight 0), its bias 0.5 (no clamp).
float mouthActivation(evolab::Organism o, float selfWeight) {
  for (evolab::NeuralAxon& a : o.neuralAxons) {
    a.believeWeight = 0.0f;
  }
  evolab::SkeletonNode& mouth = mouthOf(o);
  mouth.activationBias = 0.5f;
  mouth.selfWeight = selfWeight;
  evolab::Rng rng(5);
  evolab::stem::computeActivations(o, rng);
  return mouthOf(o).activation;
}

}  // namespace

TEST_CASE("self weight 1: seed 0 on every cell; a copy jitters it additively at the dial on "
          "[-1, 1]; a body carries it; the genome round-trips it, and a file without it loads 0",
          "[self-weight][genome][part][gate1]") {
  CHECK(evolab::LocusGenes{}.selfWeight == 0.0f);
  CHECK(evolab::SkeletonNode{}.selfWeight == 0.0f);
  const evolab::Genome gen0 = evolab::gen0SpawnGenome(42, kCell, evolab::kEntropyRate);
  for (const evolab::LocusGenes& l : gen0.loci) {
    CHECK(l.selfWeight == 0.0f);  // no spawn jitter: gen-0 behaves as before
  }
  CHECK(gen0.fruiting.placenta.cell.selfWeight == 0.0f);

  SECTION("a copy: exact with the entropy off, additive at the dial with it") {
    const float r = evolab::chaosJitterRate(evolab::kEntropyRate);
    int moved = 0;
    float lo = 1.0f;
    float hi = -1.0f;
    for (std::uint64_t seed = 1; seed <= 200; ++seed) {
      evolab::Rng exactRng(seed);
      const evolab::Genome exact =
          evolab::copyGenomeWithEntropy(gen0, exactRng, evolab::GenomeCopyRates{0.0f, 0.0f});
      for (const evolab::LocusGenes& l : exact.loci) {
        CHECK(l.selfWeight == 0.0f);
      }
      evolab::Rng rng(seed);
      const evolab::Genome child =
          evolab::copyGenomeWithEntropy(gen0, rng, evolab::worldCopyRates(evolab::kEntropyRate));
      for (const evolab::LocusGenes& l : child.loci) {
        CHECK(std::abs(l.selfWeight) <= r + 1.0e-6f);
        moved += l.selfWeight != 0.0f ? 1 : 0;
        lo = std::min(lo, l.selfWeight);
        hi = std::max(hi, l.selfWeight);
      }
      CHECK(std::abs(child.fruiting.placenta.cell.selfWeight) <= r + 1.0e-6f);
      // Kept on [-1, 1] from the edge.
      evolab::Genome edge = gen0;
      for (evolab::LocusGenes& l : edge.loci) {
        l.selfWeight = (seed % 2 == 0) ? 1.0f : -1.0f;
      }
      evolab::Rng edgeRng(seed);
      for (const evolab::LocusGenes& l :
           evolab::copyGenomeWithEntropy(edge, edgeRng, evolab::worldCopyRates(0.03f)).loci) {
        CHECK(l.selfWeight >= -1.0f);
        CHECK(l.selfWeight <= 1.0f);
      }
    }
    CHECK(moved > 700);  // 800 cells: almost every one moved
    CHECK(lo < 0.0f);    // both ways (additive: a multiplicative error cannot move a zero)
    CHECK(hi > 0.0f);
  }

  SECTION("a body built from the genome carries it, and reads back as it") {
    evolab::Genome g = gen0;
    for (std::size_t i = 0; i < g.loci.size(); ++i) {
      g.loci[i].selfWeight = -0.5f + 0.25f * static_cast<float>(i);
    }
    const evolab::Organism body = evolab::buildBodyFromGenome(g);
    for (const evolab::LocusGenes& l : g.loci) {
      const evolab::SkeletonNode* n = body.findNode(l.locusId);
      REQUIRE(n != nullptr);
      CHECK(n->selfWeight == l.selfWeight);
    }
    const evolab::Genome back = evolab::extractGenome(body);
    REQUIRE(back.loci.size() == g.loci.size());
    for (std::size_t i = 0; i < g.loci.size(); ++i) {
      CHECK(back.loci[i].selfWeight == g.loci[i].selfWeight);
    }
  }

  SECTION("saved and loaded bit for bit; a file without the key loads with the seed 0") {
    evolab::Genome g = gen0;
    g.loci.front().selfWeight = -0.731234f;
    g.loci.back().selfWeight = 0.000001f;
    g.fruiting.placenta.cell.selfWeight = 0.25f;
    evolab::holdGeneDecimals(g);
    const std::string text = evolab::genomeToJson(g);
    CHECK(text.find("\"selfWeight\": -0.731234") != std::string::npos);
    evolab::Genome back;
    std::string error;
    REQUIRE(evolab::genomeFromJson(text, back, &error));
    CHECK(evolab::genomeToJson(back) == text);
    for (std::size_t i = 0; i < g.loci.size(); ++i) {
      CHECK(back.loci[i].selfWeight == g.loci[i].selfWeight);
    }
    CHECK(back.fruiting.placenta.cell.selfWeight == 0.25f);

    // The same text with every "selfWeight" key taken out (a file written before D148).
    // Each key sits between cellGraceGene and energyRegister: cut from the comma before it to
    // the comma after its value.
    std::string old = text;
    int removed = 0;
    for (std::size_t at = old.find("\"selfWeight\""); at != std::string::npos;
         at = old.find("\"selfWeight\"")) {
      const std::size_t before = old.rfind(',', at);
      const std::size_t after = old.find(',', at);
      REQUIRE(before != std::string::npos);
      REQUIRE(after != std::string::npos);
      old.erase(before, after - before);
      ++removed;
    }
    CHECK(removed == static_cast<int>(g.loci.size()) + 1);
    CHECK(old.find("selfWeight") == std::string::npos);
    evolab::Genome fromOld;
    INFO(old.substr(0, 2000));
    REQUIRE(evolab::genomeFromJson(old, fromOld, &error));
    for (const evolab::LocusGenes& l : fromOld.loci) {
      CHECK(l.selfWeight == 0.0f);
    }
    CHECK(fromOld.fruiting.placenta.cell.selfWeight == 0.0f);
    // A malformed value is refused like any other gene.
    std::string bad = text;
    bad.replace(bad.find("-0.731234"), 9, "\"x\"");
    evolab::Genome refused;
    CHECK_FALSE(evolab::genomeFromJson(bad, refused, &error));
  }

  SECTION("the library files load with the seed 0") {
    for (const char* file : {"/data/genomes/gen0-kite.json",
                             "/data/genomes/library/stage1-pass3-ind1578.json"}) {
      evolab::Genome loaded;
      std::string error;
      INFO(file << ": " << error);
      REQUIRE(evolab::loadGenomeFile(std::string(EVOLAB_SOURCE_DIR) + file, loaded, &error));
      for (const evolab::LocusGenes& l : loaded.loci) {
        CHECK(l.selfWeight == 0.0f);
      }
    }
  }
}

TEST_CASE("self weight 2: activation reads the cell's own level against its own recent mean; a "
          "positive weight lowers it when the level drops, a negative weight lowers it when the "
          "level rises; 0 reads nothing",
          "[self-weight][part][gate1]") {
  evolab::Organism o = spawnedKite(11);
  const float range = static_cast<float>(evolab::kSignalLevelMax);

  SECTION("the reading, set directly") {
    evolab::SkeletonNode& mouth = mouthOf(o);
    mouth.selfMean = 40.0f;
    mouth.selfMeanPrimed = true;
    mouth.lastEmittedByte = 20;  // the own level dropped 20 below its recent mean
    const float base = mouthActivation(o, 0.0f);
    CHECK(base == 0.5f);
    CHECK(mouthActivation(o, 1.0f) == Catch::Approx(0.5f - 20.0f / range));
    CHECK(mouthActivation(o, 1.0f) < base);   // positive: a drop lowers it ("cold: bite less")
    CHECK(mouthActivation(o, -1.0f) == Catch::Approx(0.5f + 20.0f / range));
    CHECK(mouthActivation(o, -1.0f) > base);  // negative: a drop raises it
    CHECK(mouthActivation(o, -0.5f) == Catch::Approx(0.5f + 10.0f / range));
    mouthOf(o).lastEmittedByte = 52;  // the own level rose 12 above it
    CHECK(mouthActivation(o, -1.0f) == Catch::Approx(0.5f - 12.0f / range));
    CHECK(mouthActivation(o, -1.0f) < 0.5f);  // negative: a rise lowers it
    CHECK(mouthActivation(o, 1.0f) > 0.5f);
    // No mean yet (a new cell): the deviation reads 0, as an axon's does before its first byte.
    mouthOf(o).selfMeanPrimed = false;
    CHECK(mouthActivation(o, 1.0f) == 0.5f);
    CHECK(mouthActivation(o, -1.0f) == 0.5f);
  }

  SECTION("through emitSignals: the mean follows the level as an axon's preMean follows its byte") {
    evolab::SkeletonNode& mouth = mouthOf(o);
    mouth.stemStateFuelWeight = 1.0f;  // its level is its fill alone
    const std::size_t cap = evolab::stem::cellCapacity(o, mouth);
    REQUIRE(cap > 4);
    mouth.store.assign(cap, static_cast<std::uint8_t>(100));
    mouth.selfMeanPrimed = false;
    evolab::Rng rng(9);
    evolab::stem::emitSignals(o, 1, evolab::kEntropyRate, rng);
    const std::uint8_t full = mouthOf(o).lastEmittedByte;
    CHECK(full == evolab::kSignalLevelMax);
    CHECK(mouthOf(o).selfMeanPrimed);
    CHECK(mouthOf(o).selfMean == static_cast<float>(full));  // primed by the first level
    // Unchanged level: the reading is 0 whatever the weight.
    CHECK(mouthActivation(o, 1.0f) == 0.5f);
    CHECK(mouthActivation(o, -1.0f) == 0.5f);

    // The fill drops by a tenth: the level drops, the mean follows by 1 / window (small enough
    // that the drive stays off the clamp at 0 and 1).
    mouthOf(o).store.resize(cap * 9 / 10);
    evolab::stem::emitSignals(o, 2, evolab::kEntropyRate, rng);
    const evolab::SkeletonNode& after = mouthOf(o);
    const float level = static_cast<float>(after.lastEmittedByte);
    CHECK(level < static_cast<float>(full));
    const float window = std::max(1.0f, o.eligibilityTicks);
    const float mean = static_cast<float>(full) + (level - static_cast<float>(full)) / window;
    CHECK(after.selfMean == Catch::Approx(mean));
    const float deviation = (level - mean) / range;
    REQUIRE(deviation <= 0.0f);
    CHECK(mouthActivation(o, 1.0f) == Catch::Approx(0.5f + deviation));
    CHECK(mouthActivation(o, -1.0f) == Catch::Approx(0.5f - deviation));
    if (window > 1.0f) {
      CHECK(mouthActivation(o, 1.0f) < 0.5f);   // the drop lowers a positive weight's cell
      CHECK(mouthActivation(o, -1.0f) > 0.5f);
    }
    CHECK(mouthActivation(o, 0.0f) == 0.5f);
  }

  SECTION("every cell type alike (D5)") {
    for (evolab::SkeletonNode& n : o.nodes) {
      n.selfMean = 30.0f;
      n.selfMeanPrimed = true;
      n.lastEmittedByte = 10;
      n.selfWeight = 1.0f;
      n.activationBias = 0.5f;
    }
    for (evolab::NeuralAxon& a : o.neuralAxons) {
      a.believeWeight = 0.0f;
    }
    evolab::Rng rng(3);
    evolab::stem::computeActivations(o, rng);
    for (const evolab::SkeletonNode& n : o.nodes) {
      INFO("cell " << n.id);
      CHECK(n.activation == Catch::Approx(0.5f - 20.0f / range));
    }
  }
}
