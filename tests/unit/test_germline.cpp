// The germline (D31, D53, D54; QA B-1; D123, 2026-11-29), and the placenta's feed in the plan
// (D122, QA M-1): a cell fruits from the build plan it
// was given (SkeletonNode::plan), copied with the world's entropy, never from a plan read off its
// current body. What growth did to the body (a ray-cast bond that missed and grew loose, D99; a
// bond seated in another cell; a cell that died; an axon pruned) is somatic: it stays in the body
// and is not passed on. Unended axons are heritable as genes (D102), not as outcomes.

#include "engine/core/kinematics/Math.hpp"
#include "sim/AxonGrowth.hpp"
#include "sim/CellPopulation.hpp"
#include "sim/Chaos.hpp"
#include "sim/Genome.hpp"
#include "sim/GenomeIO.hpp"
#include "sim/GrowthPlacement.hpp"
#include "sim/LocalFrames.hpp"
#include "sim/NeuronSignal.hpp"
#include "sim/Organism.hpp"
#include "sim/OrganismParthenogenesis.hpp"
#include "sim/WorldConstants.hpp"

#include "support/GenomeDerived.hpp"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>
#include <tuple>
#include <vector>

namespace {

constexpr float kCell = evolab::kWorldCellSize;
constexpr float kPi = 3.14159265358979323846f;

// The wiring of a plan: every axon gene's ends, muscle gene and sockets (sorted).
using Wire = std::tuple<std::uint32_t, std::uint32_t, int, int, int>;
std::vector<Wire> wiring(const evolab::Genome& g) {
  std::vector<Wire> w;
  for (const evolab::AxonGenes& a : g.axons) {
    w.emplace_back(a.srcLocusId, a.dstLocusId, static_cast<int>(a.boneMuscle), a.srcSocket,
                   a.dstSocket);
  }
  std::sort(w.begin(), w.end());
  return w;
}

// What a loose growth erased (QA B-1): every axon gene's target and muscle gene (sorted). The
// copy's jitter can re-count a cell's sockets (a jittered bone length can change its build
// attachment, D98), never these.
using End = std::tuple<std::uint32_t, std::uint32_t, int>;
std::vector<End> ends(const evolab::Genome& g) {
  std::vector<End> e;
  for (const evolab::AxonGenes& a : g.axons) {
    e.emplace_back(a.srcLocusId, a.dstLocusId, static_cast<int>(a.boneMuscle));
  }
  std::sort(e.begin(), e.end());
  return e;
}

// The plan a body passes on: its computer starts a bud (forced, the hub paying), the copy at
// `rates`; the bud's genome. `expected` (optional): the body's carried plan copied on the same
// stream with the same placenta site, what the bud's genome must be.
bool passedOn(evolab::Organism body, const evolab::GenomeCopyRates& rates, std::uint64_t seed,
              evolab::Genome& out, evolab::Genome* expected = nullptr) {
  evolab::SkeletonNode* hub = body.findNode(body.computerNodeId);
  if (hub == nullptr) {
    return false;
  }
  hub->store.assign(200000u, evolab::kNeuronConfidenceNeutral);
  evolab::ParthenogenesisPassOptions options;
  options.copyRates = rates;
  evolab::Rng rng(seed);
  if (!evolab::initiateBud(body, body.computerNodeId, kCell, 0, evolab::kEntropyRate, rng,
                           options)) {
    return false;
  }
  out = body.buds.back().genome;
  if (expected != nullptr) {
    const evolab::SkeletonNode* budding = body.findNode(body.computerNodeId);
    REQUIRE(budding->plan != nullptr);
    const evolab::NeuralAxon* cord = body.findNeuralAxonById(body.buds.back().cordAxonId);
    REQUIRE(cord != nullptr);
    evolab::Rng same(seed);
    *expected = evolab::testsupport::nextGeneration(evolab::copyGenomeWithEntropy(
        *budding->plan, same, rates, evolab::PlacentaPlan{true, cord->srcSocket}));
    evolab::normaliseBuildOrder(*expected);
  }
  return true;
}

bool diverged(const evolab::Genome& plan, const std::vector<evolab::AxonGrowthResult>& growth) {
  for (std::size_t k = 0; k < growth.size() && k < plan.axons.size(); ++k) {
    if (growth[k].grown && plan.axons[k].dstLocusId != 0 &&
        growth[k].outcome != evolab::AxonGrowthOutcome::Target) {
      return true;
    }
  }
  return false;
}

const evolab::GenomeCopyRates kExact{0.0f, 0.0f};

}  // namespace

TEST_CASE("law 6: germline: a body whose growth diverged from its plan passes on the plan, not "
          "the body (D53, QA B-1)",
          "[law][gate1][genome][inheritance]") {
  const evolab::Genome g0 = evolab::gen0SpawnGenome(42, kCell, evolab::kEntropyRate);

  SECTION("a planned bond that grew loose, a cell that died and a pruned axon stay somatic") {
    // Cut one planned bond's reach (not a seat) short of its target: its ray meets nothing and
    // it grows loose (D99). Its muscle gene is set so a read-back would lose it.
    evolab::Genome plan;
    std::size_t turned = plan.axons.size();
    for (std::size_t i = 0; i < g0.axons.size() && turned == plan.axons.size(); ++i) {
      if (g0.axons[i].dstLocusId == 0 || g0.axons[i].srcLocusId == g0.axons[i].dstLocusId) {
        continue;
      }
      evolab::Genome trial = g0;
      // D185 (2026-12-04): a bone runs along its source socket (no angle gene to turn it by), so
      // the bond is made to grow loose by its reach instead: a quarter of its length falls short
      // of its target (was: its bone-angle gene turned by pi, away from the target).
      trial.axons[i].boneRestLength *= 0.25f;
      trial.axons[i].boneMuscle = true;
      evolab::holdGeneDecimals(trial);  // a gene written by hand is held too (D121)
      std::vector<evolab::AxonGrowthResult> growth;
      (void)evolab::growGenomeAtPlan(trial, &growth);
      // ... and a body that can still bud (2026-12-04: the gen-0 plan's axons are in its
      // program's order since D177, and the first bond turned loose, C -> A, lay across the
      // computer's bud site, leaving the placenta no room; the test needs a bud).
      evolab::Genome probe;
      evolab::Genome ordered = trial;
      evolab::normaliseBuildOrder(ordered);
      if (growth[i].grown && growth[i].loose() &&
          passedOn(evolab::growGenomeAtPlan(ordered), kExact, 7, probe)) {
        plan = trial;
        turned = i;
      }
    }
    REQUIRE(turned < plan.axons.size());
    evolab::normaliseBuildOrder(plan);
    evolab::holdGeneDecimals(plan);  // a plan is held to 6 decimals (D121), as every written genome is
    evolab::Organism body = evolab::growGenomeAtPlan(plan);
    for (const evolab::SkeletonNode& node : body.nodes) {
      REQUIRE(node.plan != nullptr);  // every cell carries the plan (D123)
    }
    // The body diverged from its plan: read back, the bond is an unended non-muscle gene.
    const evolab::Genome readBack = evolab::extractGenome(body);
    REQUIRE(wiring(readBack) != wiring(plan));
    // A cell dies and an axon between two live cells is lost (both somatic too).
    std::uint32_t perceptor = 0;
    for (evolab::SkeletonNode& node : body.nodes) {
      if (node.neuron == evolab::NeuronType::Perceptor) {
        perceptor = node.id;
        node.alive = false;
      }
    }
    REQUIRE(perceptor != 0);
    const auto onLiveCells = [&](const evolab::NeuralAxon& a) {
      return a.uncappedNodeId == 0 && a.srcNodeId != perceptor && a.dstNodeId != perceptor;
    };
    const auto pruned = std::find_if(body.neuralAxons.begin(), body.neuralAxons.end(), onLiveCells);
    REQUIRE(pruned != body.neuralAxons.end());
    body.neuralAxons.erase(pruned);
    REQUIRE(wiring(evolab::extractGenome(body)) != wiring(plan));

    evolab::Genome child;
    REQUIRE(passedOn(body, kExact, 7, child));
    CHECK(evolab::genomeToJson(child) ==
          evolab::genomeToJson(evolab::testsupport::nextGeneration(plan)));
    CHECK(wiring(child) == wiring(plan));
    CHECK(child.axons[turned].dstLocusId == plan.axons[turned].dstLocusId);
    CHECK(child.axons[turned].boneMuscle);
    CHECK(evolab::genomeLocus(child, perceptor) != nullptr);
  }

  SECTION("over many copies: every grown body passes on exactly the plan it was given") {
    int grownBodies = 0;
    int divergedBodies = 0;
    int mismatches = 0;
    for (int i = 0; i < 300; ++i) {
      evolab::Rng rng(500 + static_cast<std::uint64_t>(i));
      evolab::Genome plan =
          evolab::copyGenomeWithEntropy(g0, rng, evolab::worldCopyRates(evolab::kEntropyRate));
      evolab::normaliseBuildOrder(plan);
      std::vector<evolab::AxonGrowthResult> growth;
      const evolab::Organism body = evolab::growGenomeAtPlan(plan, &growth);
      evolab::Genome child;
      if (!passedOn(body, kExact, 7 + static_cast<std::uint64_t>(i), child)) {
        continue;
      }
      ++grownBodies;
      divergedBodies += diverged(plan, growth) ? 1 : 0;
      mismatches += evolab::genomeToJson(child) !=
                            evolab::genomeToJson(evolab::testsupport::nextGeneration(plan))
                        ? 1
                        : 0;
    }
    INFO("bodies " << grownBodies << ", growth diverged in " << divergedBodies);
    REQUIRE(grownBodies > 0);
    REQUIRE(divergedBodies > 0);  // the sample holds the case under test
    CHECK(mismatches == 0);
  }

  SECTION("across generations: no drift of wiring (entropy off; jitter only)") {
    // A plan whose growth diverges, passed down 30 generations of grown bodies.
    evolab::Genome start;
    for (int i = 0; i < 400; ++i) {
      evolab::Rng rng(500 + static_cast<std::uint64_t>(i));
      evolab::Genome plan =
          evolab::copyGenomeWithEntropy(g0, rng, evolab::worldCopyRates(evolab::kEntropyRate));
      evolab::normaliseBuildOrder(plan);
      std::vector<evolab::AxonGrowthResult> growth;
      (void)evolab::growGenomeAtPlan(plan, &growth);
      if (diverged(plan, growth)) {
        start = plan;
        break;
      }
    }
    REQUIRE(!start.axons.empty());
    for (const evolab::GenomeCopyRates rates :
         {kExact, evolab::GenomeCopyRates{evolab::chaosJitterRate(evolab::kEntropyRate), 0.0f}}) {
      INFO("jitter " << rates.jitter);
      evolab::Genome plan = start;
      for (int generation = 1; generation <= 30; ++generation) {
        INFO("generation " << generation);
        evolab::Genome next;
        evolab::Genome copied;
        REQUIRE(passedOn(evolab::growGenomeAtPlan(plan), rates,
                         100 + static_cast<std::uint64_t>(generation), next, &copied));
        // The child's plan is the parent's carried plan copied, nothing else.
        CHECK(evolab::genomeToJson(next) == evolab::genomeToJson(copied));
        CHECK(ends(next) == ends(start));
        // Its lineage (D129): one generation on from its parent's plan, that plan its parent.
        CHECK(next.lineage.generation == start.lineage.generation + generation);
        CHECK(next.lineage.parentPlanId == plan.lineage.planId);
        if (rates.jitter == 0.0f) {
          CHECK(wiring(next) == wiring(start));
          evolab::Genome genesOnly = next;
          genesOnly.lineage = start.lineage;
          CHECK(evolab::genomeToJson(genesOnly) == evolab::genomeToJson(start));
        }
        plan = next;
      }
    }
  }
}

TEST_CASE("feed 1: the placenta's feed socket is in the plan (D122): through socket-count changes "
          "it keeps its seeded drive, and the child's first cell hangs off it",
          "[part][gate1][genome][budding]") {
  const evolab::Genome g0 = evolab::gen0SpawnGenome(42, kCell, evolab::kEntropyRate);
  evolab::PlacentaSockets seeded;
  REQUIRE(evolab::plannedPlacentaSockets(g0, seeded));
  CHECK(seeded.cord == 0);
  CHECK(seeded.feed ==
        evolab::placentaFeedSeedSocket(evolab::socketCount(g0.fruiting.placenta.cell)));
  int countChanged = 0;
  int undriven = 0;
  int swung = 0;
  for (int i = 0; i < 2000; ++i) {
    evolab::Rng rng(1000 + static_cast<std::uint64_t>(i));
    const evolab::PlacentaPlan site{true, 3};
    const evolab::Genome c =
        evolab::copyGenomeWithEntropy(g0, rng, evolab::worldCopyRates(evolab::kEntropyRate), site);
    const evolab::LocusGenes& cell = c.fruiting.placenta.cell;
    const std::size_t n = evolab::socketCount(cell);
    countChanged += n != evolab::socketCount(g0.fruiting.placenta.cell) ? 1 : 0;
    evolab::PlacentaSockets p;
    REQUIRE(evolab::plannedPlacentaSockets(c, p));
    REQUIRE(p.feed < n);
    float drive = 0.0f;
    for (const evolab::RegisterTemplate& t : cell.energyRegister.templates) {
      drive = std::max(drive, p.feed < t.drive.size() ? t.drive[p.feed] : 0.0f);
    }
    undriven += drive > 0.0f ? 0 : 1;
    // In the child's planned layout the first cell lies along the placenta's feed socket.
    const std::uint32_t first = c.fruiting.buildOrder.front();
    evolab::Organism layout;
    REQUIRE(evolab::plannedLayout(c, first, layout, site));
    const evolab::SkeletonNode* placenta = layout.findNode(evolab::kPlannedPlacentaId);
    const evolab::SkeletonNode* firstCell = layout.findNode(first);
    REQUIRE(placenta != nullptr);
    REQUIRE(firstCell != nullptr);
    const float toFirst = std::atan2(firstCell->worldX - placenta->worldX,
                                     firstCell->worldZ - placenta->worldZ);
    const float feedTurn = evolab::socketLinkTurn(evolab::cellSocketFrame(*placenta), p.feed);
    CHECK(std::fabs(engine::core::kinematics::normalizeAngle(feedTurn - toFirst)) < 1.0e-4f);
    swung += std::fabs(engine::core::kinematics::normalizeAngle(
                 evolab::socketLocalTurn(p.feed, n) - kPi)) > 1.0e-4f
                 ? 1
                 : 0;
  }
  INFO("placenta counts changed " << countChanged << ", feeds off the half-turn " << swung);
  REQUIRE(countChanged > 0);  // the sample holds the case under test (QA M-1)
  CHECK(undriven == 0);       // was 7.45% (QA M-1)
}
