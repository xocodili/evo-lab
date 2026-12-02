// The mouth's largest bite is a heritable gene (Paul, 2026-11-29): LocusGenes::biteBytes, seed
// kChompFieldBytes (32), jittered at the dial and reflected at 1 and at kEnergonMaxBytesPerBlob
// (64); the bite reads it (capacity::biteBytes); extracted, copied, saved and loaded. Priced like
// a bone (D112; D147, 2026-11-30: a bone of cartilage, the seed one nominal bone): build
// stem::lengthBuildCost(1.26) x gape / 32, rent the structure rule's x gape / 32 a tick as basal,
// only on the cell that bites.

#include "sim/BarrenWorld.hpp"
#include "sim/Capacities.hpp"
#include "sim/SimConfig.hpp"
#include "sim/CellConstants.hpp"
#include "sim/Chaos.hpp"
#include "sim/Energon.hpp"
#include "sim/EnergonString.hpp"
#include "sim/Genome.hpp"
#include "sim/GenomeIO.hpp"
#include "sim/Organism.hpp"
#include "sim/StemBinding.hpp"
#include "sim/StemPhysics.hpp"
#include "sim/StemPhysicsConstants.hpp"
#include "sim/WorldConstants.hpp"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <iostream>
#include <string>

namespace {

constexpr float kCell = evolab::kWorldCellSize;

evolab::Genome spawnedGen0(std::uint64_t seed) {
  evolab::Organism o = evolab::makeCamperOrganism(1, 0.0f, 0.0f, 1.0f, 100000, 0,
                                                  evolab::nominalBoneLength(kCell), 0.0f);
  evolab::Rng rng(seed);
  o.finalizeSpawn(evolab::kEntropyRate, rng);
  return evolab::extractGenome(o);
}

}  // namespace

TEST_CASE("bite gene 1: seed 32; a copy jitters it, never below 1 or above 64; it round-trips",
          "[bite][genome][part][gate1]") {
  // The seed: kChompFieldBytes, on every locus and on the placenta's cell.
  CHECK(evolab::LocusGenes{}.biteBytes == static_cast<float>(evolab::kChompFieldBytes));
  CHECK(evolab::kChompFieldBytes == 32u);
  CHECK(evolab::kBiteBytesMax == static_cast<float>(evolab::kEnergonMaxBytesPerBlob));
  CHECK(evolab::kEnergonMaxBytesPerBlob == 64);
  const evolab::Genome gen0 = spawnedGen0(11);
  for (const evolab::LocusGenes& l : gen0.loci) {
    INFO("locus " << l.locusId);
    // Spawn jitter: within the dial of the seed.
    CHECK(l.biteBytes ==
          Catch::Approx(32.0).epsilon(evolab::chaosJitterRate(evolab::kEntropyRate) + 1.0e-4));
  }

  SECTION("a copy: exact with the entropy off, jittered at the dial with it") {
    long moved = 0;
    long n = 0;
    for (int seed = 1; seed <= 400; ++seed) {
      evolab::Rng off(static_cast<std::uint64_t>(seed));
      const evolab::Genome exact =
          evolab::copyGenomeWithEntropy(gen0, off, evolab::GenomeCopyRates{0.0f, 0.0f});
      evolab::Rng on(static_cast<std::uint64_t>(seed));
      const evolab::Genome jittered = evolab::copyGenomeWithEntropy(
          gen0, on, evolab::GenomeCopyRates{evolab::chaosJitterRate(evolab::kEntropyRate), 0.0f});
      for (std::size_t i = 0; i < gen0.loci.size(); ++i) {
        CHECK(exact.loci[i].biteBytes == gen0.loci[i].biteBytes);
        const double ratio = jittered.loci[i].biteBytes / gen0.loci[i].biteBytes;
        CHECK(std::abs(ratio - 1.0) <=
              evolab::chaosJitterRate(evolab::kEntropyRate) * (1.0 + 1.0e-4));
        moved += ratio != 1.0 ? 1 : 0;
        ++n;
      }
    }
    CHECK(moved >= n * 99 / 100);
  }

  SECTION("a long line of copies stays on 1..64, reflected at both ends") {
    // A strong dial (0.5) drives the gene against both ends in a few hundred copies.
    for (const float start : {1.2f, 63.0f}) {
      evolab::Genome g = gen0;
      for (evolab::LocusGenes& l : g.loci) {
        l.biteBytes = start;
      }
      float lowest = 64.0f;
      float highest = 1.0f;
      for (int k = 0; k < 600; ++k) {
        evolab::Rng rng(static_cast<std::uint64_t>(k) * 7u + 3u);
        g = evolab::copyGenomeWithEntropy(g, rng, evolab::GenomeCopyRates{0.5f, 0.0f});
        for (const evolab::LocusGenes& l : g.loci) {
          REQUIRE(l.biteBytes >= evolab::kBiteBytesMin);
          REQUIRE(l.biteBytes <= evolab::kBiteBytesMax);
          lowest = std::min(lowest, l.biteBytes);
          highest = std::max(highest, l.biteBytes);
        }
      }
      std::cout << "[bite gene 1] from " << start << ": range " << lowest << ".." << highest
                << '\n';
      CHECK(lowest < 2.0f);
      CHECK(highest > 60.0f);
    }
    // The reflection itself: a cell's whole-byte bite never leaves 1..64.
    evolab::SkeletonNode mouth;
    for (const float v : {-5.0f, 0.2f, 1.0f, 31.6f, 64.0f, 70.0f}) {
      mouth.biteBytesGene = v;
      const int bite = evolab::capacity::biteBytes(mouth);
      CHECK(bite >= 1);
      CHECK(bite <= 64);
    }
    mouth.biteBytesGene = 31.6f;
    CHECK(evolab::capacity::biteBytes(mouth) == 32);
  }

  SECTION("extracted, built, saved and loaded exactly") {
    evolab::Genome g = gen0;
    g.loci.front().biteBytes = 17.3f;
    g.fruiting.placenta.cell.biteBytes = 50.5f;
    const std::string text = evolab::genomeToJson(g);
    CHECK(text.find("\"biteBytes\"") != std::string::npos);
    evolab::Genome back;
    std::string error;
    REQUIRE(evolab::genomeFromJson(text, back, &error));
    REQUIRE(back.loci.size() == g.loci.size());
    for (std::size_t i = 0; i < g.loci.size(); ++i) {
      CHECK(back.loci[i].biteBytes == g.loci[i].biteBytes);
    }
    CHECK(back.fruiting.placenta.cell.biteBytes == 50.5f);
    const evolab::Organism body = evolab::buildBodyFromGenome(g);
    const evolab::SkeletonNode* first = body.findNode(g.loci.front().locusId);
    REQUIRE(first != nullptr);
    CHECK(first->biteBytesGene == 17.3f);
    CHECK(evolab::extractGenome(body).loci.front().biteBytes == 17.3f);
  }

  SECTION("the bite takes at most the gene's bytes") {
    const evolab::SimConfig config;
    const evolab::BarrenWorld world(config.seed, config.resolution);
    evolab::Organism o = evolab::makeCamperOrganism(1, 0.0f, 0.0f, 1.0f, 100000, 0,
                                                    evolab::nominalBoneLength(kCell), 0.0f);
    evolab::Rng rng(5);
    o.finalizeSpawn(evolab::kEntropyRate, rng);
    evolab::SkeletonNode* mouth = nullptr;
    for (evolab::SkeletonNode& n : o.nodes) {
      if (n.neuron == evolab::NeuronType::Mouth) {
        mouth = &n;
      }
    }
    REQUIRE(mouth != nullptr);
    for (const float gene : {5.0f, 20.0f}) {
      mouth->biteBytesGene = gene;
      mouth->store.clear();
      mouth->activation = 1.0f;
      evolab::EnergonConfig ec;
      ec.supply = 0.0f;
      evolab::EnergonField field(3, ec);
      field.injectBlob(evolab::makeWetSunfallBlob(mouth->worldX, mouth->worldZ, 60, 1));
      field.prepareSpatialQueries(kCell, 100.0f, world);
      evolab::Rng biteRng(9);
      mouth->activationBias = 1.0f;
      evolab::capacity::runIngestion(o, field, kCell, biteRng);
      int left = 0;
      for (const evolab::EnergonBlob& b : field.blobs()) {
        left += b.remaining;
      }
      INFO("gene " << gene);
      CHECK(60 - left == static_cast<int>(gene));
    }
  }
}

TEST_CASE("bite gene 2: the gape is priced like a bone (D112): a seed mouth pays 8 to build and 1 a "
          "tick, a 64-byte mouth 16 and 2; only the cell that bites pays",
          "[bite][rent][part][gate1]") {
  evolab::Organism o = evolab::makeCamperOrganism(1, 0.0f, 0.0f, 1.0f, 100000, 0,
                                                  evolab::nominalBoneLength(kCell), 0.0f);
  evolab::Rng rng(5);
  o.finalizeSpawn(evolab::kEntropyRate, rng);
  for (evolab::SkeletonNode& n : o.nodes) {
    INFO("cell " << n.id);
    const float before = evolab::stem::cellBasalPerTick(n, evolab::kEntropyRate);
    n.biteBytesGene = 32.0f;
    const float seed = evolab::stem::cellBasalPerTick(n, evolab::kEntropyRate);
    const float seedBuild = evolab::capacity::biteBuildCost(n);
    n.biteBytesGene = 64.0f;
    const float wide = evolab::stem::cellBasalPerTick(n, evolab::kEntropyRate);
    const float wideBuild = evolab::capacity::biteBuildCost(n);
    // D162: every live cell also rents touch, a cheap specialty (the entropy rate of a cell).
    const float plain = static_cast<float>(evolab::kStemCellBasalCostPerTick) +
                        evolab::stem::socketRentPerTick(n, evolab::kEntropyRate) +
                        static_cast<float>(evolab::kStemCellBasalCostPerTick) *
                            evolab::capacity::specialtySize(n, 0, evolab::kEntropyRate).touch;
    if (n.neuron == evolab::NeuronType::Mouth) {
      // D147: the seed gape is one nominal bone of cartilage: its build (D143) and its rent by
      // the structure rule (was a cell's build and a cell's basal: 8 and 1, 16 and 2).
      const float nominal = evolab::nominalBoneLength(kCell);
      const float boneBuild = evolab::stem::lengthBuildCost(nominal);
      const float boneRent = evolab::kEntropyRate *
                             static_cast<float>(evolab::kStemCellBasalCostPerTick) *
                             evolab::stem::frameVolumeShare(nominal);
      CHECK(seedBuild == Catch::Approx(boneBuild).epsilon(1e-5));
      CHECK(seed - plain == Catch::Approx(boneRent).epsilon(1e-4));
      CHECK(wideBuild == Catch::Approx(2.0f * boneBuild).epsilon(1e-5));
      CHECK(wide - plain == Catch::Approx(2.0f * boneRent).epsilon(1e-4));
    } else {
      // The gene sits on every cell; only the mouth bites, so only the mouth pays (its basal is
      // what it was: since D125 an actuator's also carries its resistance and flagellum, so it is
      // compared with itself, not with the plain basal).
      CHECK(seedBuild == 0.0f);
      CHECK(wideBuild == 0.0f);
      CHECK(seed == before);
      CHECK(wide == before);
    }
  }

  SECTION("the rent is paid as basal, whole bytes by stochastic rounding, and the ledger holds") {
    evolab::EnergonConfig ec;
    ec.supply = 0.0f;
    evolab::EnergonField field(3, ec);
    for (const float gape : {32.0f, 64.0f}) {
      evolab::Organism body = o;
      evolab::SkeletonNode* mouth = nullptr;
      for (evolab::SkeletonNode& n : body.nodes) {
        n.store.insert(n.store.end(), 50000, evolab::kNeuronConfidenceNeutral);
        n.ledgerBirthIn += 50000;
        body.ledgerEndowment += 50000;
        if (n.neuron == evolab::NeuronType::Mouth) {
          mouth = &n;
        }
      }
      REQUIRE(mouth != nullptr);
      mouth->biteBytesGene = gape;
      const std::uint64_t spent0 = mouth->ledgerSpent;
      const std::uint64_t taste0 = mouth->tasteUpkeepPaidTotal;
      const std::uint64_t reg0 = mouth->registerUpkeepPaidTotal;
      const std::uint64_t change0 = mouth->changeCostPaidTotal;
      constexpr int kTicks = 2000;
      evolab::Rng upkeep(17);
      for (int t = 0; t < kTicks; ++t) {
        evolab::stem::payUpkeep(body, field, evolab::kEntropyRate, upkeep);
      }
      // What the mouth paid beyond its register, sensing and change costs is its basal (with the
      // inbound axons' rent): basal per tick includes the gape's rent.
      const double basalPaid =
          static_cast<double>((mouth->ledgerSpent - spent0) - (mouth->tasteUpkeepPaidTotal - taste0) -
                              (mouth->registerUpkeepPaidTotal - reg0) -
                              (mouth->changeCostPaidTotal - change0)) /
          kTicks;
      float axonRent = 0.0f;
      for (const evolab::NeuralAxon& a : body.neuralAxons) {
        if (a.dstNodeId == mouth->id && a.uncappedNodeId == 0) {
          axonRent += evolab::stem::axonRentPerTick(a, evolab::kEntropyRate);
        }
      }
      const double expected = static_cast<double>(
          evolab::stem::cellBasalPerTick(*mouth, evolab::kEntropyRate) + axonRent);
      std::cout << "[bite gene 2] gape " << gape << ": basal+axon rent paid " << basalPaid
                << " a tick, expected " << expected << '\n';
      CHECK(basalPaid == Catch::Approx(expected).margin(0.06));
      REQUIRE(mouth->alive);
      CHECK(mouth->debtBytes == 0u);
      CHECK(evolab::stem::organismLedgerDrift(body) == 0);
    }
  }
}
