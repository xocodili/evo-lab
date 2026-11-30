// Identity and lineage (D129, Paul 2026-11-29): world-unique cell, axon and plan ids, kept for
// life; any split ends the old organism (every piece a new id, its origin recorded); a bud's plan
// is one generation on from its budding cell's plan, that plan its parent.

#include "sim/BarrenWorld.hpp"
#include "sim/CellPopulation.hpp"
#include "sim/Chaos.hpp"
#include "sim/Energon.hpp"
#include "sim/Genome.hpp"
#include "sim/GenomeIO.hpp"
#include "sim/Identity.hpp"
#include "sim/NeuronSignal.hpp"
#include "sim/Organism.hpp"
#include "sim/OrganismKinematicBirth.hpp"
#include "sim/OrganismParthenogenesis.hpp"
#include "sim/SimConfig.hpp"
#include "sim/StemPhysics.hpp"
#include "sim/Tide.hpp"
#include "sim/WorldConstants.hpp"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cstdint>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace {

constexpr float kCell = evolab::kWorldCellSize;
constexpr float kHeight = evolab::kTerrainHeightScale;

evolab::Organism gen0Kite(std::uint32_t id, std::uint64_t seed) {
  evolab::Rng rng = evolab::chaosSpawnRng(seed, evolab::kChaosSaltCamper);
  evolab::Organism o = evolab::makeCamperOrganism(
      id, 0.0f, 0.0f, 0.0f, evolab::chaosInitialStorage(evolab::kEntropyRate, rng), 0,
      evolab::nominalBoneLength(kCell), evolab::chaosSpawnHeading(rng));
  o.finalizeSpawn(evolab::kEntropyRate, rng);
  o.alive = true;
  evolab::layoutNodesFromSkeletonLinks(o);  // the cells where its bones put them
  return o;
}

std::multiset<std::uint64_t> cellUids(const std::vector<evolab::Organism>& population) {
  std::multiset<std::uint64_t> uids;
  for (const evolab::Organism& o : population) {
    for (const evolab::SkeletonNode& n : o.nodes) {
      if (n.alive) {
        uids.insert(n.uid);
      }
    }
  }
  return uids;
}

std::multiset<std::uint64_t> axonUids(const std::vector<evolab::Organism>& population) {
  std::multiset<std::uint64_t> uids;
  for (const evolab::Organism& o : population) {
    for (const evolab::NeuralAxon& a : o.neuralAxons) {
      uids.insert(a.uid);
    }
  }
  return uids;
}

bool unique(const std::multiset<std::uint64_t>& ids) {
  return std::set<std::uint64_t>(ids.begin(), ids.end()).size() == ids.size() &&
         ids.count(0) == 0;
}

}  // namespace

TEST_CASE("identity 1: a world gives every cell, axon and plan a world-unique id, in id order "
          "whatever the list order (D129)",
          "[identity][law][gate1]") {
  std::vector<evolab::Organism> population;
  for (std::uint32_t id = 1; id <= 6; ++id) {
    population.push_back(gen0Kite(id, 40 + id));
  }
  std::vector<evolab::Organism> reversed(population.rbegin(), population.rend());
  evolab::IdentityCounters a;
  evolab::IdentityCounters b;
  evolab::stampIdentities(population, a);
  evolab::stampIdentities(reversed, b);
  CHECK(unique(cellUids(population)));
  CHECK(unique(axonUids(population)));
  std::set<std::uint64_t> plans;
  for (const evolab::Organism& o : population) {
    for (const evolab::SkeletonNode& n : o.nodes) {
      REQUIRE(n.plan != nullptr);
      CHECK(n.plan->lineage.generation == 0);  // gen-0 plans are generation 0
      CHECK(n.plan->lineage.parentPlanId == 0);
      CHECK(n.plan->lineage.planId != 0);
      CHECK(n.plan == o.nodes.front().plan);  // one plan per gen-0 body, shared by its cells
    }
    plans.insert(o.nodes.front().plan->lineage.planId);
  }
  CHECK(plans.size() == population.size());
  // The list order does not matter: each organism gets the same ids either way.
  for (const evolab::Organism& o : population) {
    const auto twin = std::find_if(reversed.begin(), reversed.end(),
                                   [&](const evolab::Organism& r) { return r.id == o.id; });
    REQUIRE(twin != reversed.end());
    for (std::size_t i = 0; i < o.nodes.size(); ++i) {
      CHECK(o.nodes[i].uid == twin->nodes[i].uid);
    }
    for (std::size_t i = 0; i < o.neuralAxons.size(); ++i) {
      CHECK(o.neuralAxons[i].uid == twin->neuralAxons[i].uid);
    }
    CHECK(o.nodes.front().plan->lineage.planId == twin->nodes.front().plan->lineage.planId);
  }
  // A second pass changes nothing that has an id.
  const auto before = cellUids(population);
  evolab::stampIdentities(population, a);
  CHECK(cellUids(population) == before);
  // A seeded world stamps on seeding.
  evolab::SimConfig config;
  evolab::BarrenWorld world(config.seed, config.resolution, evolab::makeTideFromConfig(config));
  evolab::CellPopulation cells;
  cells.seedCampers(world, kCell, kHeight, 8, config.seed);
  REQUIRE(!cells.organisms().empty());
  CHECK(unique(cellUids(cells.organisms())));
  CHECK(unique(axonUids(cells.organisms())));
}

TEST_CASE("identity 2: a bud's plan is its budding cell's plan's generation + 1 and records that "
          "plan as its parent; its world id comes with the next identity pass (D129)",
          "[identity][law][gate1]") {
  std::vector<evolab::Organism> population{gen0Kite(1, 42)};
  evolab::IdentityCounters counters;
  evolab::stampIdentities(population, counters);
  evolab::Organism sibling = population.front();  // the same parent, for a second bud
  evolab::Organism& parent = population.front();
  const std::shared_ptr<const evolab::Genome> parentPlan =
      parent.findNode(parent.computerNodeId)->plan;
  REQUIRE(parentPlan != nullptr);
  parent.findNode(parent.computerNodeId)->store.assign(200000u, evolab::kNeuronConfidenceNeutral);
  evolab::ParthenogenesisPassOptions options;
  evolab::Rng rng(7);
  REQUIRE(evolab::initiateBud(parent, parent.computerNodeId, kCell, 0, evolab::kEntropyRate, rng,
                              options));
  const evolab::BudState& bud = parent.buds.front();
  CHECK(bud.genome.lineage.generation == parentPlan->lineage.generation + 1);
  CHECK(bud.genome.lineage.parentPlanId == parentPlan->lineage.planId);
  CHECK(bud.genome.lineage.planId == 0);  // not yet in the world's ledger of plans
  evolab::stampIdentities(population, counters);
  const evolab::BudState& stamped = parent.buds.front();
  REQUIRE(stamped.plan != nullptr);
  CHECK(stamped.plan->lineage.planId != 0);
  CHECK(stamped.plan->lineage.planId != parentPlan->lineage.planId);
  CHECK(stamped.genome.lineage.planId == stamped.plan->lineage.planId);
  CHECK(parent.findNode(stamped.placentaNodeId)->plan == stamped.plan);  // the placenta's too
  CHECK(parent.findNode(parent.computerNodeId)->plan == parentPlan);     // the parent's unchanged
  CHECK(evolab::organismGeneration(parent) == 0);
  // Every bud of one parent plan is one cohort: the same generation, the same parent.
  evolab::Rng other(8);
  sibling.findNode(sibling.computerNodeId)->store.assign(200000u,
                                                         evolab::kNeuronConfidenceNeutral);
  REQUIRE(evolab::initiateBud(sibling, sibling.computerNodeId, kCell, 0, evolab::kEntropyRate,
                              other, options));
  CHECK(sibling.buds.front().genome.lineage.generation == stamped.genome.lineage.generation);
  CHECK(sibling.buds.front().genome.lineage.parentPlanId ==
        stamped.genome.lineage.parentPlanId);
  // The gen-0 genome file is generation 0, and a plan's lineage round-trips through a file.
  evolab::Genome file;
  REQUIRE(evolab::loadGenomeFile(std::string(EVOLAB_SOURCE_DIR) + "/data/genomes/gen0-kite.json",
                                 file));
  CHECK(file.lineage.generation == 0);
  CHECK(file.lineage.parentPlanId == 0);
  evolab::Genome back;
  REQUIRE(evolab::genomeFromJson(evolab::genomeToJson(*stamped.plan), back));
  CHECK(back.lineage.generation == stamped.plan->lineage.generation);
  CHECK(back.lineage.planId == stamped.plan->lineage.planId);
  CHECK(back.lineage.parentPlanId == stamped.plan->lineage.parentPlanId);
  // Plan ids are world-unique (QA 2026-11-29 minor 8; fx 2026-11-30): every body spawned from a
  // genome that holds a plan id carries a new plan with a fresh id, that id its parent (was: every
  // such body kept the file's id). Two bodies from one file, in one world.
  evolab::Genome filed = file;
  filed.lineage.planId = 7;
  filed.lineage.generation = 3;
  const auto planOf = [](const evolab::CellPopulation& p, std::size_t k) {
    return p.organisms()[k].nodes.front().plan;
  };
  evolab::CellPopulation world2;
  evolab::BarrenWorld w2(42, 128, evolab::makeTideFromConfig(evolab::SimConfig{}));
  world2.seedGenomes(w2, kCell, evolab::kTerrainHeightScale, 2, filed);
  REQUIRE(world2.organisms().size() == 2);
  const auto a = planOf(world2, 0);
  const auto b = planOf(world2, 1);
  REQUIRE(a != nullptr);
  REQUIRE(b != nullptr);
  CHECK(a->lineage.planId != 0);
  CHECK(b->lineage.planId != 0);
  CHECK(a->lineage.planId != b->lineage.planId);
  CHECK(a->lineage.planId != 7u);
  CHECK(b->lineage.planId != 7u);
  CHECK(a->lineage.parentPlanId == 7u);
  CHECK(b->lineage.parentPlanId == 7u);
  CHECK(a->lineage.generation == 3u);
}

TEST_CASE("identity 3: a split ends the old organism: every piece, the root's included, gets a "
          "new id with the old one as its parent; cells, axons and plans keep theirs (D129)",
          "[identity][law][gate1]") {
  evolab::SimConfig config;
  evolab::BarrenWorld world(config.seed, config.resolution, evolab::makeTideFromConfig(config));
  evolab::EnergonConfig energonConfig;
  energonConfig.supply = 0.0f;
  evolab::EnergonField field(42, energonConfig);
  std::vector<evolab::Organism> population{gen0Kite(5, 42)};
  evolab::IdentityCounters counters;
  evolab::stampIdentities(population, counters);
  evolab::Organism& kite = population.front();
  // Cut the kite in two halves, {M, P} and {A, C}: every axon (each a bone) between them goes, as
  // a prune takes it (its structure to the water, D55).
  const auto half = [&](std::uint32_t id) {
    const evolab::SkeletonNode* n = kite.findNode(id);
    return n->neuron == evolab::NeuronType::Mouth || n->neuron == evolab::NeuronType::Perceptor;
  };
  evolab::Rng cut(3);
  for (evolab::NeuralAxon& a : kite.neuralAxons) {
    if (half(a.srcNodeId) != half(a.dstNodeId)) {
      evolab::stem::releaseAxonStructure(kite, a, field, evolab::kEntropyRate, cut);
    }
  }
  kite.neuralAxons.erase(std::remove_if(kite.neuralAxons.begin(), kite.neuralAxons.end(),
                                        [&](const evolab::NeuralAxon& a) {
                                          return half(a.srcNodeId) != half(a.dstNodeId);
                                        }),
                         kite.neuralAxons.end());
  kite.kinematicsSkeletonScratchValid_ = false;
  const auto cellsBefore = cellUids(population);
  const auto axonsBefore = axonUids(population);
  const std::shared_ptr<const evolab::Genome> plan = kite.nodes.front().plan;
  const std::uint32_t oldId = kite.id;
  std::uint32_t nextId = 10;
  std::vector<evolab::Organism> pieces;
  evolab::Rng rng(4);
  evolab::EndedOrganismBooks ended;
  REQUIRE(evolab::splitBodyIntoPieces(kite, pieces, world, kCell, kHeight, 77, nextId, field,
                                      rng, ended) == 1);
  std::vector<evolab::Organism> after{kite};
  after.insert(after.end(), pieces.begin(), pieces.end());
  REQUIRE(after.size() == 2);
  std::set<std::uint32_t> ids;
  for (const evolab::Organism& o : after) {
    INFO("organism " << o.id);
    CHECK(o.id != oldId);  // no piece keeps the old id
    CHECK(o.parentOrganismId == oldId);
    CHECK(o.origin == evolab::OrganismOrigin::Split);
    CHECK(o.originTick == 77u);
    ids.insert(o.id);
    for (const evolab::SkeletonNode& n : o.nodes) {
      CHECK(n.plan == plan);  // a split changes no plan
    }
  }
  CHECK(ids.size() == 2);
  CHECK(cellUids(after) == cellsBefore);  // every cell keeps its world id
  CHECK(axonUids(after) == axonsBefore);  // and every axon that stays
  CHECK(unique(axonUids(after)));
}
