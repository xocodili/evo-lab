// Dead cells are deleted (D55, 2026-11-26, step 3 of collision-and-axon-bones-v1).
//
// D236 (2026-12-11; was D35's one-tick recycling): a killed cell dies in stages. It keeps its
// store and pushes it out over ticks by its frozen drives; at the end of the tick its push moved
// nothing, the deletion pass removes it (fixtures that only need a cell gone end its staged death
// at once, support/StagedDeath.hpp): what it still holds goes to the field, its own axons go into
// the water with it, and its shell (the structural mass its build cost, booked in the cell when it was
// built, or given to a gen-0 cell as part of its endowment) goes into the water as raw energon
// less the world entropy rate; the node is freed; each of its axons with a live end left becomes
// dangling, its bone a free stick on its live cell; an axon with no live end left is deleted and
// releases its own structural mass; a body left in pieces is split, each piece without the root
// leaving as its own organism where it was. Gates are physics: every ledger balances, and the
// world ledger of the living (stores + structure + heat + releases = endowment + intake) holds.

#include "support/StagedDeath.hpp"
#include "engine/core/kinematics/Math.hpp"
#include "engine/core/random/Random.hpp"
#include "sim/AxonBones.hpp"
#include "sim/BarrenWorld.hpp"
#include "sim/CampTopology.hpp"
#include "sim/CellConstants.hpp"
#include "sim/CellPopulation.hpp"
#include "sim/Chaos.hpp"
#include "sim/CollisionRules.hpp"
#include "sim/DayCycle.hpp"
#include "sim/Energon.hpp"
#include "sim/NeuralAxon.hpp"
#include "sim/OrganismHgt.hpp"
#include "sim/OrganismKinematicBirth.hpp"
#include "sim/OrganismParthenogenesis.hpp"
#include "sim/SimConfig.hpp"
#include "sim/StemPhysics.hpp"
#include "sim/StemPhysicsConstants.hpp"
#include "sim/Tide.hpp"
#include "sim/WorldConstants.hpp"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <map>
#include <utility>
#include <vector>

namespace {

using evolab::NeuronType;

constexpr float kCell = evolab::kWorldCellSize;
constexpr float kHeight = evolab::kTerrainHeightScale;
constexpr std::uint32_t P = evolab::kCampPerceptorId;
constexpr std::uint32_t M = evolab::kCampMouthId;
constexpr std::uint32_t C = evolab::kCampComputerId;
constexpr std::uint32_t A = evolab::kCampActuatorId;
constexpr std::uint32_t kCellMass = evolab::kParthenogenesisStepBasalCost;

evolab::EnergonConfig noSupply() {
  evolab::EnergonConfig config;
  config.supply = 0.0f;
  return config;
}

// A gen-0 camper (all twelve axons, seeded genes, gen-0 structure) laid out at rest at (x, z),
// heading 0: the chain along +Z, mouth first.
evolab::Organism restCamper(std::uint32_t id, float x, float z, const evolab::BarrenWorld& world,
                            std::size_t endowment = 100000) {
  evolab::Organism organism = evolab::makeCamperOrganism(id, x, z, 1.0f, endowment, 0,
                                                         evolab::nominalBoneLength(kCell), 0.0f);
  organism.alive = true;
  evolab::Rng rng(5);
  organism.finalizeSpawn(evolab::kEntropyRate, rng);
  evolab::initializeArticulatedSpawnPose(organism, world, kCell, kHeight, 0.0f);
  return organism;
}

// The same, wired along the chain only (M<->P, P<->C, C<->A): no long-range axons, so a dead P
// leaves nothing joining M to C and A.
evolab::Organism chainCamper(std::uint32_t id, float x, float z, const evolab::BarrenWorld& world) {
  evolab::Organism organism = restCamper(id, x, z, world);
  const auto adjacent = [](std::uint32_t a, std::uint32_t b) {
    const auto pos = [](std::uint32_t n) { return n == M ? 0 : n == P ? 1 : n == C ? 2 : 3; };
    return std::abs(pos(a) - pos(b)) == 1;
  };
  organism.neuralAxons.erase(std::remove_if(organism.neuralAxons.begin(),
                                            organism.neuralAxons.end(),
                                            [&](const evolab::NeuralAxon& axon) {
                                              return !adjacent(axon.srcNodeId, axon.dstNodeId);
                                            }),
                             organism.neuralAxons.end());
  organism.kinematicsSkeletonScratchValid_ = false;
  return organism;
}

std::uint64_t fieldValue(const evolab::EnergonField& field) {
  std::uint64_t total = 0;
  for (const evolab::EnergonBlob& blob : field.blobs()) {
    for (int i = 0; i < blob.remaining; ++i) {
      total += blob.bytes[i];
    }
  }
  return total;
}

std::int64_t populationEnergy(const std::vector<evolab::Organism>& population) {
  std::int64_t total = 0;
  for (const evolab::Organism& organism : population) {
    total += evolab::stem::organismEnergy(organism);
  }
  return total;
}

// Cell positions by node id across the population (a split piece keeps its cells' ids, and the
// ids are unique in these fixtures).
std::map<std::uint32_t, std::pair<float, float>> poseByNode(
    const std::vector<evolab::Organism>& population) {
  std::map<std::uint32_t, std::pair<float, float>> pose;
  for (const evolab::Organism& organism : population) {
    for (const evolab::SkeletonNode& node : organism.nodes) {
      pose[node.id] = {node.worldX, node.worldZ};
    }
  }
  return pose;
}

float worstMove(const std::map<std::uint32_t, std::pair<float, float>>& before,
                const std::vector<evolab::Organism>& after) {
  float worst = 0.0f;
  for (const evolab::Organism& organism : after) {
    for (const evolab::SkeletonNode& node : organism.nodes) {
      const auto it = before.find(node.id);
      if (it != before.end()) {
        worst = std::max(worst, std::hypot(node.worldX - it->second.first,
                                           node.worldZ - it->second.second));
      }
    }
  }
  return worst;
}

evolab::TissueDisposalPassReport runDisposal(std::vector<evolab::Organism>& population,
                                             evolab::EnergonField& field,
                                             const evolab::BarrenWorld& world,
                                             std::uint32_t& nextId) {
  return evolab::disposeDeadTissuePass(population, field, world, kCell, kHeight, 1, nextId);
}

int freeSticks(const evolab::Organism& organism) {
  int count = 0;
  for (const evolab::NeuralAxon& axon : organism.neuralAxons) {
    count += evolab::axonHasFreeTip(organism, axon) ? 1 : 0;
  }
  return count;
}

}  // namespace

TEST_CASE("deletion 1: a dead cell recycles, its shell goes to the water, its node is freed, its "
          "axons dangle",
          "[dead-cell][deletion][recycle][part][gate1]") {
  evolab::BarrenWorld world(42, 128, evolab::makeTideFromConfig(evolab::SimConfig{}));
  evolab::EnergonField field(42, noSupply());
  std::vector<evolab::Organism> population{restCamper(1, 0.0f, 0.0f, world)};
  evolab::Organism& camper = population.front();
  // Gen-0 structural mass (D117, 2026-11-29: endowed as if born): each cell at least its step
  // cost (and its gape), booked as its structure-in; each axon at least the whole units of its
  // length price (and a build step's bone on its carrier); all of it booked as endowment.
  for (const evolab::SkeletonNode& node : camper.nodes) {
    CHECK(node.structuralMass >= kCellMass);
    CHECK(node.ledgerStructureIn == node.structuralMass);
  }
  for (const evolab::NeuralAxon& axon : camper.neuralAxons) {
    CHECK(static_cast<float>(axon.structuralMass) >=
          std::floor(evolab::stem::lengthBuildCost(evolab::stem::axonBoneLength(axon))));
  }
  std::uint64_t stores = 0;
  for (const evolab::SkeletonNode& node : camper.nodes) {
    stores += node.store.size();
  }
  // The factory's water-fill rounding is heat it was given too.
  CHECK(camper.ledgerEndowment ==
        stores + camper.ledgerEntropy + evolab::stem::organismStructuralMass(camper));
  CHECK(evolab::stem::organismLedgerDrift(camper) == 0);

  // Death (D236, 2026-12-11; was D35's one-tick recycling): the cell begins dying and keeps its
  // store; it pushes it out over the following ticks.
  evolab::SkeletonNode* victim = camper.findNode(P);
  const std::size_t victimStore = victim->store.size();
  REQUIRE(victimStore > 0);
  // Its shell: its build price (D117, D125: its step cost and its capacities; was one step cost).
  const std::uint32_t shellMass = victim->structuralMass;
  REQUIRE(shellMass >= kCellMass);
  const float px = victim->worldX;
  const float pz = victim->worldZ;
  evolab::Rng rng(7);
  const std::int64_t energyBefore = evolab::stem::organismEnergy(camper);
  evolab::stem::killCell(camper, *victim, field, evolab::kEntropyRate, rng);
  victim = camper.findNode(P);
  REQUIRE(victim != nullptr);  // still there while it dies
  CHECK_FALSE(victim->alive);
  CHECK(victim->deathStage == evolab::CellDeathStage::Dying);
  CHECK(victim->store.size() == victimStore);  // nothing passed or burst at the death itself
  CHECK(victim->ledgerAxonOut == 0);
  CHECK(victim->ledgerReleased == 0);
  CHECK(victim->structuralMass == shellMass);  // the shell is held until deletion
  // Dying, it is not deleted.
  {
    std::uint32_t idle = 100;
    const evolab::TissueDisposalPassReport dying = runDisposal(population, field, world, idle);
    CHECK(dying.cellsRemoved == 0);
    REQUIRE(population.size() == 1);
  }
  // It pushes until a push moves nothing (D236), then it is dead.
  std::uint64_t pushes = 0;
  for (std::uint64_t t = 2; t < 5000 && population.front().findNode(P)->deathStage ==
                                            evolab::CellDeathStage::Dying;
       ++t) {
    evolab::stem::push(population.front(), t, evolab::kEntropyRate, rng);
    ++pushes;
  }
  victim = population.front().findNode(P);
  REQUIRE(victim->deathStage == evolab::CellDeathStage::Dead);
  const std::size_t leftInStore = victim->store.size();
  // Its own axons (P->M, P->C, P->A) go into the water with it (D236: its maker is gone).
  std::uint64_t ownAxons = 0;
  for (const evolab::NeuralAxon& axon : population.front().neuralAxons) {
    ownAxons += axon.srcNodeId == P ? axon.structuralMass : 0u;
  }
  std::cout << "[deletion 1] pushes while dying=" << pushes << " moved out="
            << victim->ledgerAxonOut << " left=" << leftInStore << '\n';

  const std::uint64_t heatBefore = camper.ledgerEntropy;
  const std::uint64_t releasedBefore = camper.ledgerReleasedToField;
  const std::uint64_t valueBefore = fieldValue(field);
  const int blobsBefore = field.activeCount();
  std::uint32_t nextId = 100;
  const evolab::TissueDisposalPassReport report = runDisposal(population, field, world, nextId);
  evolab::Organism& after = population.front();

  // The node is gone; nothing else was.
  CHECK(report.cellsRemoved == 1);
  CHECK(report.piecesSplit == 0);  // M still joined to C and A by its long-range axons
  REQUIRE(population.size() == 1);
  CHECK(after.findNode(P) == nullptr);
  CHECK(after.nodes.size() == 3);
  for (const evolab::SkeletonNode& node : after.nodes) {
    CHECK(node.alive);
  }
  // The shell (and its own axons, D236): their build cost, less the world entropy rate, into the
  // water where the cell was; what its store still held, into the field.
  CHECK(report.structureReleased == shellMass + ownAxons);
  CHECK(after.ledgerEntropy - heatBefore + after.ledgerReleasedToField - releasedBefore ==
        shellMass + ownAxons + leftInStore);
  // D143 (2026-11-30): a cell's shell is a cell's build price and its capacities (thousands of
  // units), so it enters the water as several strings (each at most kEnergonMaxBytesPerBlob
  // bytes; was one string while the shell was under 34 units), all where the cell was.
  REQUIRE(field.activeCount() > blobsBefore);
  for (std::size_t b = static_cast<std::size_t>(blobsBefore); b < field.blobs().size(); ++b) {
    CHECK(field.blobs()[b].x == px);
    CHECK(field.blobs()[b].z == pz);
  }
  const std::uint64_t valueAdded = fieldValue(field) - valueBefore;
  // kEntropyRate of the shell is rounded stochastically to its floor or ceiling in units of heat;
  // the rest enters the field at the exchange rate, a whole field value by stochastic rounding
  // (stem::unitsToFieldValue, the one release rule; fx 2026-11-30: was the floor).
  // D236: the shell and the cell's own axons go in one release; the store's rest in its own.
  const double released = static_cast<double>(shellMass + ownAxons);
  const double heatShare = released * evolab::kEntropyRate;
  const auto shellValueIs = [&](double entropy) {
    const double exact = (released - entropy) * evolab::kStorageUnitFieldValue +
                         static_cast<double>(leftInStore) * evolab::kStorageUnitFieldValue;
    return std::abs(static_cast<double>(valueAdded) - exact) <= 2.0;
  };
  std::cout << "[deletion 1] shell=" << shellMass << " fieldValueAdded=" << valueAdded
            << " heat=" << after.ledgerEntropy - heatBefore
            << " toField=" << after.ledgerReleasedToField - releasedBefore << '\n';
  CHECK((shellValueIs(std::floor(heatShare)) || shellValueIs(std::ceil(heatShare))));

  // D236: its own three axons (P->M, P->C, P->A) went into the water with it; the three into it
  // (M->P, C->P, A->P) dangle from their live makers as free sticks, each one rest length from
  // its live cell (they wither only if their makers stop paying for them).
  CHECK(report.axonsFreed == 3);
  CHECK(report.axonsRemoved == 3);
  CHECK(after.neuralAxons.size() == 9);
  CHECK(freeSticks(after) == 3);
  CHECK(evolab::countDanglingAxons(after) == 3);
  for (const evolab::NeuralAxon& axon : after.neuralAxons) {
    if (!evolab::axonHasFreeTip(after, axon)) {
      continue;
    }
    CHECK(axon.uncappedNodeId == P);
    const evolab::SkeletonNode* live = after.findNode(evolab::axonLiveEndNodeId(after, axon));
    REQUIRE(live != nullptr);
    const float reach =
        std::hypot(axon.uncappedWorldX - live->worldX, axon.uncappedWorldZ - live->worldZ);
    CHECK(std::abs(reach - axon.boneRestLength) < 1.0e-4f);
  }
  // A dead cell's id is never handed out again while its dangling axons hold it.
  CHECK(after.freshNodeId() > P);
  CHECK(after.freshNodeId() > A);

  // Ledgers balance; nothing was made or lost.
  CHECK(evolab::stem::ledgerImbalancedNodes(after) == 0);
  CHECK(report.energyDrift == 0);
  CHECK(evolab::stem::organismEnergy(after) == energyBefore);
  CHECK(evolab::stem::organismLedgerDrift(after) == 0);
}

TEST_CASE("deletion 2: structural mass goes to the water at its cost less the entropy rate",
          "[dead-cell][deletion][part][gate1]") {
  evolab::Organism body;
  body.id = 1;
  evolab::EnergonField field(3, noSupply());
  evolab::Rng rng(11);
  constexpr std::uint64_t kUnits = 100000;
  evolab::stem::releaseStructureAt(body, 0.0f, 0.0f, 0.0f, kUnits, field, evolab::kEntropyRate,
                                   rng);
  const double units = static_cast<double>(fieldValue(field)) / evolab::kStorageUnitFieldValue;
  const double expected = static_cast<double>(kUnits) * (1.0 - evolab::kEntropyRate);
  std::cout << "[deletion 2] released=" << kUnits << " fieldUnits=" << units
            << " expected=" << expected << " heat=" << body.ledgerEntropy << '\n';
  CHECK(std::abs(units - expected) <= 2.0);
  CHECK(body.ledgerEntropy + body.ledgerReleasedToField == kUnits);
}

TEST_CASE("deletion 3: a chain-wired camper whose perceptor dies splits into M and C-A, where they "
          "were",
          "[dead-cell][deletion][split][kinematics][part][gate1]") {
  evolab::BarrenWorld world(42, 128, evolab::makeTideFromConfig(evolab::SimConfig{}));
  evolab::EnergonField field(42, noSupply());
  // Chain wiring only: with gen-0's all-to-all wiring M stays joined to C and A (deletion 1).
  std::vector<evolab::Organism> population{chainCamper(1, 0.0f, 0.0f, world)};
  REQUIRE(population.front().neuralAxons.size() == 6);
  REQUIRE(population.front().rootNodeId == M);
  // Bend it first, so a re-layout at rest would show.
  for (int t = 0; t < 5; ++t) {
    population.front().bodyDynamics.ensureJointCount(3);
    for (float& delta : population.front().bodyDynamics.jointYawDelta) {
      delta = 0.2f;
    }
    population.front().syncKinematicsPose(world, kCell, kHeight);
  }
  evolab::Rng rng(3);
  evolab::testsupport::killAndEndDeath(population.front(), {P}, field, evolab::kEntropyRate, rng);
  const auto before = poseByNode(population);
  const std::int64_t energyBefore = populationEnergy(population);

  std::uint32_t nextId = 100;
  const evolab::TissueDisposalPassReport report = runDisposal(population, field, world, nextId);
  CHECK(report.cellsRemoved == 1);
  CHECK(report.piecesSplit == 1);
  REQUIRE(population.size() == 2);
  const evolab::Organism& head = population[0];
  const evolab::Organism& tail = population[1];
  // Any split ends the old organism (D129, 2026-11-29; until then the piece with the root kept
  // its id, 1, and C-A left as 100): both pieces are new organisms, in piece order, each with the
  // old one as its parent.
  for (const evolab::Organism* piece : {&head, &tail}) {
    CHECK(piece->id != 1u);
    CHECK(piece->parentOrganismId == 1u);
    CHECK(piece->origin == evolab::OrganismOrigin::Split);
  }
  CHECK(head.id == 100u);
  REQUIRE(head.nodes.size() == 1);
  CHECK(head.nodes.front().id == M);
  CHECK(head.alive);
  CHECK(tail.id == 101u);
  REQUIRE(tail.nodes.size() == 2);
  CHECK(tail.findNode(C) != nullptr);
  CHECK(tail.findNode(A) != nullptr);
  CHECK(tail.alive);
  CHECK(tail.rootNodeId == C);  // the existing rule: no mouth, so its computer
  // Each keeps its own axon into the dead cell as a free stick (M->P; C->P); the dead cell's own
  // axons (P->M, P->C) went into the water with it (D236).
  CHECK(freeSticks(head) == 1);
  CHECK(freeSticks(tail) == 1);
  // No teleport: every cell is exactly where it was.
  const float moved = worstMove(before, population);
  std::cout << "[deletion 3] split moved=" << moved << '\n';
  CHECK(moved == 0.0f);
  // Energy moved with the cells; the pass made or lost none.
  CHECK(report.energyDrift == 0);
  // The old organism's books (its heat and releases) went to the world ledger with the split
  // (D129: every piece starts its own, alike; fx 2026-11-30: the root's piece kept them).
  CHECK(populationEnergy(population) + report.endedBooks.energy() == energyBefore);
  for (const evolab::Organism& piece : population) {
    CHECK(piece.createdAtTick == 1u);
    CHECK(piece.ledgerEntropy == 0u);
    CHECK(piece.ledgerReleasedToField == 0u);
    CHECK(piece.ledgerEndowment == 0u);
    CHECK(piece.ledgerFromField == 0u);
  }
  CHECK(evolab::stem::ledgerImbalancedNodes(head) == 0);
  CHECK(evolab::stem::ledgerImbalancedNodes(tail) == 0);

  // The next body step is an ordinary one for both: the piece's joint state was measured from
  // where its cells are, and the body that stays re-measures its own (it lost nodes).
  const auto atSplit = poseByNode(population);
  for (evolab::Organism& organism : population) {
    organism.updateKinematics(world, kCell, kHeight);
  }
  const float step = worstMove(atSplit, population);
  std::cout << "[deletion 3] first step after split moved=" << step << '\n';
  CHECK(step < 0.5f * kCell);
}

TEST_CASE("deletion 4: an axon with no live end left is deleted, with its structural mass",
          "[dead-cell][deletion][part][gate1]") {
  evolab::BarrenWorld world(42, 128, evolab::makeTideFromConfig(evolab::SimConfig{}));
  evolab::EnergonField field(42, noSupply());

  SECTION("both ends die together") {
    std::vector<evolab::Organism> population{restCamper(1, 0.0f, 0.0f, world)};
    evolab::Organism& camper = population.front();
    // The P->C axon holds its creation cost, as a build step would have booked (D117: gen-0 is
    // endowed as if born; until 2026-11-29 the test set it by hand).
    evolab::NeuralAxon* built = camper.findNeuralAxon(P, C);
    REQUIRE(built != nullptr);
    const std::uint32_t builtId = built->id;
    REQUIRE(built->structuralMass > 0u);
    // What the deaths of P and C release: their shells and every axon of their own (D236: a dead
    // maker's axons go with it), which takes in every axon between them.
    std::uint64_t held = camper.findNode(P)->structuralMass + camper.findNode(C)->structuralMass;
    for (const evolab::NeuralAxon& axon : camper.neuralAxons) {
      const bool own = axon.srcNodeId == P || axon.srcNodeId == C;
      held += own ? axon.structuralMass : 0u;
    }
    evolab::Rng rng(4);
    evolab::testsupport::killAndEndDeath(camper, {P, C}, field, evolab::kEntropyRate, rng);
    REQUIRE(camper.alive);
    const std::int64_t energyBefore = evolab::stem::organismEnergy(camper);
    std::uint32_t nextId = 100;
    const evolab::TissueDisposalPassReport report = runDisposal(population, field, world, nextId);
    const evolab::Organism& after = population.front();
    CHECK(report.cellsRemoved == 2);
    // P->C and C->P (no live end left), and P->M, P->A, C->M, C->A (their maker died, D236).
    CHECK(report.axonsRemoved == 6);
    CHECK(after.findNeuralAxonById(builtId) == nullptr);
    CHECK(report.structureReleased == held);  // two shells + the two axons
    for (const evolab::NeuralAxon& axon : after.neuralAxons) {
      CHECK(evolab::axonLiveEndNodeId(after, axon) != 0u);  // every axon left has a live end
    }
    CHECK(report.energyDrift == 0);
    CHECK(evolab::stem::organismEnergy(after) == energyBefore);
    CHECK(evolab::stem::ledgerImbalancedNodes(after) == 0);
  }

  SECTION("a dangling axon whose live cell dies later") {
    std::vector<evolab::Organism> population{restCamper(1, 0.0f, 0.0f, world)};
    evolab::Rng rng(4);
    std::uint32_t nextId = 100;
    evolab::testsupport::killAndEndDeath(population.front(), {P}, field, evolab::kEntropyRate,
                                         rng);
    runDisposal(population, field, world, nextId);
    const evolab::NeuralAxon* stick = population.front().findNeuralAxon(M, P);
    REQUIRE(stick != nullptr);
    REQUIRE(evolab::axonHasFreeTip(population.front(), *stick));
    const std::uint32_t stickId = stick->id;
    // Now the mouth dies: its own axons (its free stick M->P, M->C, M->A) go with it (D236); the
    // axons into it (C->M, A->M) dangle from C and A. (P->M went with P.)
    evolab::testsupport::killAndEndDeath(population.front(), {M}, field, evolab::kEntropyRate,
                                         rng);
    REQUIRE(population.front().alive);
    const evolab::TissueDisposalPassReport report = runDisposal(population, field, world, nextId);
    const evolab::Organism& after = population.front();
    CHECK(report.cellsRemoved == 1);
    CHECK(report.axonsRemoved == 3);
    CHECK(report.axonsFreed == 2);  // C->M, A->M
    CHECK(after.findNeuralAxonById(stickId) == nullptr);
    CHECK(after.nodes.size() == 2);
    // The root died: re-chosen by the existing rule (the first live node in node order: the
    // actuator, in the gen-0 kite's order M, A, P, C since 2026-11-27; the torpedo's was C).
    CHECK(after.rootNodeId == A);
    CHECK(evolab::stem::ledgerImbalancedNodes(after) == 0);
  }
}

namespace {

// A donor whose perceptor died and was deleted in its own tick: the mouth holds a free stick
// M->P pointing where P was (so do C and A: all six sticks end where P was). A foreign one-cell
// body (an actuator) is placed beside the M->P stick, in its tip region (1.1 of its 1.27 from M)
// and slightly inside its capsule, then the steric pass runs: it is pushed out to touching, and
// it is a diameter from every donor cell, short of the tips of C's and A's sticks.
struct CorpseStick {
  evolab::BarrenWorld world{42, 128, evolab::makeTideFromConfig(evolab::SimConfig{})};
  evolab::EnergonField field{42, noSupply()};
  std::vector<evolab::Organism> population;
  std::uint32_t nextId = 100;
  std::uint32_t stickId = 0;

  CorpseStick() {
    population.push_back(restCamper(1, 0.0f, 0.0f, world));
    evolab::Rng rng(6);
    evolab::testsupport::killAndEndDeath(population.front(), {P}, field, evolab::kEntropyRate,
                                         rng);
    runDisposal(population, field, world, nextId);
    const evolab::Organism& donor = population.front();
    const evolab::NeuralAxon* stick = donor.findNeuralAxon(M, P);
    REQUIRE(stick != nullptr);
    REQUIRE(evolab::axonHasFreeTip(donor, *stick));
    stickId = stick->id;
    const evolab::SkeletonNode& mouth = *donor.findNode(M);
    const float dx = stick->uncappedWorldX - mouth.worldX;
    const float dz = stick->uncappedWorldZ - mouth.worldZ;
    const float len = std::hypot(dx, dz);
    const float along = 1.1f;
    const float side = evolab::cellColliderRadius(kCell) + evolab::kBoneColliderRadius - 0.04f;
    evolab::Organism foreign = evolab::makeActuatorOrganism(2, 0.0f, 0.0f, 1.0f, 50000, 0);
    foreign.alive = true;
    // On the stick's outer side, away from the rest of the donor: the gen-0 kite's other sticks
    // to where P was (C's diagonal, A's side) lie inside the diamond (since 2026-11-27; the
    // torpedo's all lay along its chain, so either side would do).
    float sign = 1.0f;
    {
      float cx = 0.0f;
      float cz = 0.0f;
      for (const evolab::SkeletonNode& node : donor.nodes) {
        cx += node.worldX / static_cast<float>(donor.nodes.size());
        cz += node.worldZ / static_cast<float>(donor.nodes.size());
      }
      const float px = -dz / len;
      const float pz = dx / len;
      sign = (px * (mouth.worldX - cx) + pz * (mouth.worldZ - cz)) >= 0.0f ? 1.0f : -1.0f;
    }
    foreign.nodes.front().worldX = mouth.worldX + dx / len * along - sign * dz / len * side;
    foreign.nodes.front().worldZ = mouth.worldZ + dz / len * along + sign * dx / len * side;
    population.push_back(foreign);
    evolab::PopulationStericScratch scratch;
    evolab::capturePopulationStartPose(population, scratch);
    evolab::resolvePopulationStericExclusion(population, world, kCell, kHeight, scratch);
  }
};

}  // namespace

TEST_CASE("deletion 5: a corpse's open stick can be grafted again",
          "[dead-cell][deletion][hgt][graft][part][gate1]") {
  CorpseStick fixture;
  std::vector<evolab::Organism>& population = fixture.population;
  const evolab::Organism& donor = population[0];
  const evolab::SkeletonNode& cell = population[1].nodes.front();
  // Reachable: the steric pass keeps the foreign cell a diameter from every donor cell, and it
  // still touches the stick's tip region (the tip is a capsule, not a cell).
  float nearest = 1.0e30f;
  for (const evolab::SkeletonNode& node : donor.nodes) {
    nearest = std::min(nearest, std::hypot(node.worldX - cell.worldX, node.worldZ - cell.worldZ));
  }
  const evolab::NeuralAxon& stick = *donor.findNeuralAxonById(fixture.stickId);
  const evolab::SkeletonNode& mouth = *donor.findNode(M);
  // Where the cell touches the stick: its distance to the stick's core and the position along it.
  const float sx = stick.uncappedWorldX - mouth.worldX;
  const float sz = stick.uncappedWorldZ - mouth.worldZ;
  const float len = std::hypot(sx, sz);
  const float param =
      std::clamp(((cell.worldX - mouth.worldX) * sx + (cell.worldZ - mouth.worldZ) * sz) /
                     (len * len),
                 0.0f, 1.0f);
  const float toCore = std::hypot(mouth.worldX + sx * param - cell.worldX,
                                  mouth.worldZ + sz * param - cell.worldZ);
  std::cout << "[deletion 5] nearestDonorCell=" << nearest << " toStickCore=" << toCore
            << " param=" << param << '\n';
  CHECK(nearest >= kCell - 1.0e-3f);
  CHECK(toCore <= evolab::cellColliderRadius(kCell) + evolab::kBoneColliderRadius +
                      evolab::kContactTouchTolerance);
  CHECK(param >= 1.0f - evolab::kAxonDockTipFraction);

  const std::uint64_t storeBefore = [&] {
    std::uint64_t total = 0;
    for (const evolab::Organism& o : population) {
      for (const evolab::SkeletonNode& n : o.nodes) {
        total += n.store.size();
      }
    }
    return total;
  }();
  const std::int64_t energyBefore = populationEnergy(population);
  // The mouth's shell and the stick's own mass (D117: gen-0 axons hold their build price).
  const std::uint32_t mouthShell = population[0].findNode(M)->structuralMass;
  const std::uint32_t mouthDebt = population[0].findNode(M)->debtBytes;
  const std::uint32_t stickMass =
      population[0].findNeuralAxonById(fixture.stickId)->structuralMass;
  engine::core::random::WorldRandom random(9);
  random.beginTick(2);
  evolab::HgtDockPassOptions options;
  options.dockRateOverride = 1.0f;
  const evolab::HgtDockPassReport report = evolab::tickHgtDockPass(
      population, fixture.field, kCell, evolab::kEntropyRate, random, options);
  std::cout << "[deletion 5] candidates=" << report.candidates << " grafts=" << report.grafts
            << " internal=" << report.internalDocks << '\n';
  CHECK(report.candidates >= 1);
  REQUIRE(report.grafts == 1);
  const evolab::Organism& recipient = population[1];
  REQUIRE(recipient.nodes.size() == 2);
  CHECK(recipient.nodes.back().neuron == NeuronType::Mouth);  // the stick's live cell moved
  // The joining axon holds the insertion as structural mass; the grafted mouth its own shell.
  CHECK(recipient.nodes.back().structuralMass == mouthShell);
  // D145 amended (Paul 2026-12-06): the grafted mouth, the cell that brought the stick, paid the
  // insertion from its store; what its store could not pay is its debt (until 2026-12-06 the
  // touched cell paid, and its store covered the whole price here).
  const float owed = static_cast<float>(recipient.nodes.back().debtBytes - mouthDebt);
  bool joined = false;
  for (const evolab::NeuralAxon& axon : recipient.neuralAxons) {
    // Priced as the joining bone (D143, 2026-11-30: stem::lengthBuildCost; was
    // kHgtInsertionCostBytes x length / 1.26).
    const float cost = evolab::stem::lengthBuildCost(evolab::stem::axonBoneLength(axon));
    const float insertion = static_cast<float>(axon.structuralMass) - static_cast<float>(stickMass);
    joined = joined || (axon.structuralMass > stickMass && insertion + owed >= std::floor(cost) &&
                        insertion + owed <= std::ceil(cost));
  }
  CHECK(joined);
  CHECK(population[0].alive);  // C and A still live on the donor
  CHECK(populationEnergy(population) == energyBefore);
  CHECK(storeBefore > 0u);
}

TEST_CASE("deletion 6: a graft donor's placeholder is removed by the same rule",
          "[dead-cell][deletion][hgt][graft][part][gate1]") {
  CorpseStick fixture;
  std::vector<evolab::Organism>& population = fixture.population;
  engine::core::random::WorldRandom random(9);
  random.beginTick(2);
  evolab::HgtDockPassOptions options;
  options.dockRateOverride = 1.0f;
  REQUIRE(evolab::tickHgtDockPass(population, fixture.field, kCell, evolab::kEntropyRate, random,
                                  options)
              .grafts == 1);
  {
    // The donor keeps a dead placeholder where its mouth was, for the rest of the tick. It holds
    // no store and no structural mass: the cell left whole.
    const evolab::SkeletonNode* placeholder = population[0].findNode(M);
    REQUIRE(placeholder != nullptr);
    CHECK_FALSE(placeholder->alive);
    CHECK(placeholder->store.empty());
    CHECK(placeholder->structuralMass == 0u);
    CHECK(placeholder->ledgerStructureOut == placeholder->ledgerStructureIn);  // it left whole
  }
  // The stub's twin (P->M) would be removed below, holding its gen-0 build price (D117); since
  // D236 it went into the water with P (its maker) when P was deleted, so none is left.
  std::uint64_t twinMass = 0;
  for (const evolab::NeuralAxon& axon : population[0].neuralAxons) {
    if (axon.srcNodeId == P && axon.dstNodeId == M) {
      twinMass += axon.structuralMass;
    }
  }
  const std::int64_t energyBefore = populationEnergy(population);
  const std::uint64_t valueBefore = fieldValue(fixture.field);
  const evolab::TissueDisposalPassReport report =
      runDisposal(population, fixture.field, fixture.world, fixture.nextId);
  const evolab::Organism& donor = population[0];
  CHECK(report.cellsRemoved == 1);
  // An empty placeholder releases nothing; the removed twin its build price (D117: until
  // 2026-11-29 gen-0 axons held none, so nothing reached the water).
  CHECK(report.structureReleased == twinMass);
  CHECK((fieldValue(fixture.field) > valueBefore) == (twinMass > 0u));
  CHECK(donor.findNode(M) == nullptr);
  REQUIRE(donor.nodes.size() == 2);  // C and A
  for (const evolab::SkeletonNode& node : donor.nodes) {
    CHECK(node.alive);
  }
  // A graft's placeholder is not a staged death: its axons follow the rule as before D236. M<->C
  // and M<->A dangle from C and A; C->P and A->P still do (P's own axons went with it, D236).
  CHECK(twinMass == 0u);
  CHECK(report.axonsRemoved == 0);
  CHECK(report.axonsFreed == 4);
  CHECK(freeSticks(donor) == 6);
  CHECK(report.energyDrift == 0);
  CHECK(populationEnergy(population) == energyBefore);
  CHECK(evolab::stem::ledgerImbalancedNodes(donor) == 0);
}

TEST_CASE("deletion 7: the deletion pass does not depend on the population's order",
          "[dead-cell][deletion][law][gate1]") {
  evolab::BarrenWorld world(42, 128, evolab::makeTideFromConfig(evolab::SimConfig{}));
  const auto run = [&](bool reversed) {
    evolab::EnergonField field(42, noSupply());
    std::vector<evolab::Organism> population{restCamper(1, 0.0f, 0.0f, world),
                                             chainCamper(2, 10.0f, 0.0f, world)};
    evolab::Rng rng(2);
    evolab::stem::killCell(population[0], *population[0].findNode(A), field, evolab::kEntropyRate,
                           rng);
    evolab::stem::killCell(population[1], *population[1].findNode(P), field, evolab::kEntropyRate,
                           rng);
    if (reversed) {
      std::swap(population[0], population[1]);
    }
    std::uint32_t nextId = 100;
    runDisposal(population, field, world, nextId);
    std::map<std::uint32_t, std::pair<std::uint64_t, std::size_t>> byId;
    for (const evolab::Organism& organism : population) {
      byId[organism.id] = {organism.ledgerEntropy + organism.ledgerReleasedToField,
                           organism.nodes.size()};
    }
    return std::make_pair(byId, fieldValue(field));
  };
  const auto forward = run(false);
  const auto backward = run(true);
  CHECK(forward.second == backward.second);
  CHECK(forward.first == backward.first);
}

TEST_CASE("deletion 8: gen-0 structure is endowment, and the world ledger holds over thousands "
          "of ticks",
          "[dead-cell][deletion][invariant][law][gate3]") {
  // A small headless world (seed 42, tides, the vents at the seed supply, the debug run's
  // field settings) with 12 campers: deaths, deletions and splits happen, and every tick the
  // world ledger of the living balances to the unit.
  evolab::SimConfig config;
  config.camperCount = 12;
  evolab::BarrenWorld world(config.seed, config.resolution, evolab::makeTideFromConfig(config));
  evolab::DayCycle dayCycle(evolab::kTicksPerDay);
  evolab::EnergonConfig energonConfig;
  energonConfig.maxBytes = evolab::energonByteCap(4000);
  evolab::EnergonField energon(config.seed, energonConfig);
  evolab::CellPopulation cells;
  cells.seedCampers(world, kCell, kHeight, config.camperCount, config.seed);
  REQUIRE(!cells.organisms().empty());

  // Gen-0 endowment: the stores the factory placed (and its water-fill rounding, heat) plus the
  // structure a placenta would have booked building the body (D117, 2026-11-29: each cell at
  // least its step cost; until then one step cost per cell and nothing for the axons).
  for (const evolab::Organism& organism : cells.organisms()) {
    std::uint64_t stores = 0;
    for (const evolab::SkeletonNode& node : organism.nodes) {
      stores += node.store.size();
      CHECK(node.structuralMass >= kCellMass);
    }
    CHECK(organism.ledgerEndowment ==
          stores + organism.ledgerEntropy + evolab::stem::organismStructuralMass(organism));
  }
  CHECK(cells.energyAudit().drift() == 0);

  int worstDrift = 0;
  int cellsRemoved = 0;
  int pieces = 0;
  int passDrift = 0;
  int dyingCellTicks = 0;  // D236: dying cells seen at the end of a tick
  // Push v2 (2026-11-26 (i)): peripheral cells are fed by the computer's push, so in this world
  // no cell dies in the first 2,000 ticks any more; the run goes on (up to 9,000 ticks) until
  // deletions have happened.
  constexpr int kMinTicks = 2000;
  constexpr int kMaxTicks = 9000;
  int kTicks = 0;
  for (int t = 0; t < kMaxTicks && (t < kMinTicks || cellsRemoved == 0); ++t, ++kTicks) {
    world.tick();
    const float sun = dayCycle.sunIntensity(world.tickCount());
    energon.tick(world, kCell, kHeight);
    cells.tick(world, energon, kCell, kHeight, sun);
    const std::int64_t drift = cells.energyAudit().drift();
    worstDrift = std::max(worstDrift, static_cast<int>(std::abs(drift)));
    cellsRemoved += cells.lastDisposalReport().cellsRemoved;
    pieces += cells.lastDisposalReport().piecesSplit;
    passDrift = std::max(passDrift,
                         static_cast<int>(std::abs(cells.lastDisposalReport().energyDrift)));
    for (const evolab::Organism& organism : cells.organisms()) {
      for (const evolab::SkeletonNode& node : organism.nodes) {
        // No dead cell outlives its tick. D236: a dying cell (still pushing its store out) and a
        // withdrawn placenta (going back up its cord) are in the body across ticks.
        REQUIRE((node.alive || node.deathStage == evolab::CellDeathStage::Dying ||
                 node.deathStage == evolab::CellDeathStage::Withdrawn));
        dyingCellTicks += node.deathStage == evolab::CellDeathStage::Dying ? 1 : 0;
      }
    }
  }
  const evolab::PopulationEnergyAudit audit = cells.energyAudit();
  std::cout << "[deletion 8] ticks=" << kTicks << " organisms=" << cells.organisms().size()
            << " cellsRemoved=" << cellsRemoved << " pieces=" << pieces
            << " held=" << audit.held << " endowment=" << audit.endowment
            << " fromField=" << audit.fromField << " heat=" << audit.entropy
            << " toField=" << audit.toField << " worstDrift=" << worstDrift
            << " dyingCellTicks=" << dyingCellTicks << '\n';
  CHECK(worstDrift == 0);
  CHECK(passDrift == 0);
  CHECK(cellsRemoved > 0);
}

TEST_CASE("deletion 9: a dead cell's light goes out (D66): its outbound axons carry 0 from the "
          "death tick, and after it is deleted",
          "[dead-cell][deletion][signal][part][gate1]") {
  evolab::BarrenWorld world(42, 128, evolab::makeTideFromConfig(evolab::SimConfig{}));
  evolab::EnergonField field(42, noSupply());
  evolab::Rng emitRng(11);  // the signal loss's draws (emitSignals)
  // Gen-0 all-to-all wiring: after P is deleted M stays joined to C and A. D236: while P dies its
  // outbound axons P->M, P->C, P->A stay in the body (it pushes along them) and read 0; when it is
  // deleted they go into the water with it.
  std::vector<evolab::Organism> population{restCamper(1, 0.0f, 0.0f, world)};
  const auto outboundOfP = [&](const evolab::Organism& organism) {
    std::vector<const evolab::NeuralAxon*> axons;
    for (const evolab::NeuralAxon& axon : organism.neuralAxons) {
      if (axon.srcNodeId == P) {
        axons.push_back(&axon);
      }
    }
    return axons;
  };
  // The living P lights its axons: at least one receiver reads a byte above 0. D165: its signal
  // is one bit per sense; at rest in a barren world none of its readings reaches the seed
  // threshold, so every threshold is set to 1 (any reading above 0 lights its bit; was: the
  // weighted level of its fill, above 0).
  population.front().findNode(P)->senseThresholds.fill(1);
  std::uint64_t tick = 1;
  for (; tick <= 5; ++tick) {
    evolab::stem::emitSignals(population.front(), tick, evolab::kEntropyRate, emitRng);
  }
  const std::size_t outbound = outboundOfP(population.front()).size();
  REQUIRE(outbound == 3);
  // The death tick: P emits as usual, then dies (the upkeep phase comes after emitSignals).
  evolab::stem::emitSignals(population.front(), tick, evolab::kEntropyRate, emitRng);
  int lit = 0;
  for (const evolab::NeuralAxon* axon : outboundOfP(population.front())) {
    REQUIRE(axon->lastReceived.valid);
    CHECK(axon->lastReceived.tick == tick);
    lit += axon->lastReceived.word > 0 ? 1 : 0;
  }
  REQUIRE(lit > 0);
  evolab::Rng rng(3);
  evolab::stem::killCell(population.front(), *population.front().findNode(P), field,
                         evolab::kEntropyRate, rng);
  const auto readsZero = [&](const evolab::Organism& organism, const char* when) {
    int checked = 0;
    for (const evolab::NeuralAxon* axon : outboundOfP(organism)) {
      INFO(when << ": axon " << axon->id << " P->" << axon->dstNodeId);
      CHECK(axon->lastSentWord == 0);
      CHECK(axon->lastReceived.valid);
      CHECK(axon->lastReceived.word == 0);
      ++checked;
    }
    return checked;
  };
  // On the death tick, before any receiver reads (the next phases and the next tick's).
  CHECK(readsZero(population.front(), "death tick") == 3);
  {
    // Written through the ordinary path at the axon's last transmission tick.
    const auto axons = outboundOfP(population.front());
    for (std::size_t i = 0; i < axons.size(); ++i) {
      CHECK(axons[i]->lastReceived.tick == tick);
    }
  }
  // Ticks after, while the dead cell is still a placeholder in the body.
  for (int k = 0; k < 3; ++k) {
    evolab::stem::emitSignals(population.front(), ++tick, evolab::kEntropyRate, emitRng);
    CHECK(readsZero(population.front(), "dead, not yet deleted") == 3);
  }
  // Deleted (its staged death ended, D236): its outbound axons went into the water with it.
  evolab::testsupport::endDeathNow(population.front());
  std::uint32_t nextId = 100;
  const evolab::TissueDisposalPassReport report = runDisposal(population, field, world, nextId);
  CHECK(report.cellsRemoved == 1);
  int dangling = 0;
  for (const evolab::Organism& organism : population) {
    CHECK(organism.findNode(P) == nullptr);
    dangling += readsZero(organism, "deleted");
  }
  CHECK(dangling == 0);
  for (int k = 0; k < 20; ++k) {
    ++tick;
    for (evolab::Organism& organism : population) {
      evolab::stem::emitSignals(organism, tick, evolab::kEntropyRate, emitRng);
    }
    for (const evolab::Organism& organism : population) {
      readsZero(organism, "after deletion");
    }
  }

  SECTION("a cell marked dead directly (no killCells) is silenced by the deletion pass") {
    std::vector<evolab::Organism> marked{restCamper(2, 20.0f, 0.0f, world)};
    for (std::uint64_t t = 1; t <= 5; ++t) {
      evolab::stem::emitSignals(marked.front(), t, evolab::kEntropyRate, emitRng);
    }
    marked.front().findNode(P)->alive = false;
    std::uint32_t id = 200;
    runDisposal(marked, field, world, id);
    int checked = 0;
    for (const evolab::Organism& organism : marked) {
      checked += readsZero(organism, "marked dead, deleted");
    }
    CHECK(checked == 3);
  }
}
