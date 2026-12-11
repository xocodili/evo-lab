// Horizontal transfer as a literal graft (2026-11-25).
//
// When a live cell of one camper touches the open end of a dying camper's dangling axon, the
// donor cell holding that axon's live end moves, whole, onto the toucher: it keeps its store and
// genes, the stub becomes the axon joining it to the touching cell, the arriving cell pays the
// insertion (D145 amended by Paul 2026-12-06; the toucher paid until then), and the move pays the world entropy rate as heat. Brush a dying computer and you
// carry two computers. Gates are physics: the graft happens at the dock rate, energy is
// conserved up to booked heat, and every cell's ledger balances.

#include "support/StagedDeath.hpp"
#include "sim/AxonBones.hpp"
#include "sim/CampTopology.hpp"
#include "sim/CellConstants.hpp"
#include "sim/Chaos.hpp"
#include "sim/Energon.hpp"
#include "sim/Genome.hpp"
#include "sim/GenomeIO.hpp"
#include "sim/Identity.hpp"
#include "sim/NeuralAxon.hpp"
#include "sim/NeuronStem.hpp"
#include "sim/Organism.hpp"
#include "sim/OrganismHgt.hpp"
#include "sim/StemPhysics.hpp"
#include "sim/WorldBinding.hpp"
#include "sim/BarrenWorld.hpp"
#include "sim/OrganismParthenogenesis.hpp"
#include "sim/OrganismKinematicBirth.hpp"
#include "sim/SimConfig.hpp"
#include "sim/WorldConstants.hpp"

#include <catch2/catch_approx.hpp>
#include "support/GenomeDerived.hpp"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <memory>
#include <set>
#include <vector>

namespace {

using evolab::NeuronType;

constexpr std::size_t kEndowment = 100000;

evolab::Organism makeCamperAtOrigin(std::uint32_t id, std::size_t endowment) {
  evolab::Organism organism = evolab::makeCamperOrganism(
      id, 0.0f, 0.0f, 1.0f, 0, 0,
      evolab::nominalBoneLength(evolab::kWorldCellSize));  // D177: a 1.0 side has no room to grow
  organism.alive = true;
  // Birth endowment water-filled across the cells (as at spawn), so every cell holds some store.
  evolab::endowCampNodes(organism, endowment);
  // Co-locate every cell so contact is certain (the dock radius is half a cell).
  for (evolab::SkeletonNode& node : organism.nodes) {
    node.worldX = 0.0f;
    node.worldZ = 0.0f;
  }
  return organism;
}

// A toucher laid out at rest (bones at rest length, cells a diameter or more apart) with its
// mouth at the origin, the rest of its chain running away from the mouth along `spawnYaw` + pi
// (pi: toward +Z, away from a ghost's hub at -Z). Since 2026-11-27 a grafted cell is seated only
// where the recipient's own body has room (GrowthPlacement.hpp): a recipient whose cells all sit
// on one point (makeCamperAtOrigin) has room nowhere.
evolab::Organism makeToucherAtOrigin(std::uint32_t id, std::size_t endowment,
                                     float spawnYaw = 3.14159265f) {
  evolab::Organism organism = evolab::makeCamperOrganism(
      id, 0.0f, 0.0f, 1.0f, 0, 0, evolab::nominalBoneLength(evolab::kWorldCellSize), spawnYaw);
  organism.alive = true;
  evolab::endowCampNodes(organism, endowment);
  evolab::layoutNodesFromSkeletonLinks(organism);
  return organism;
}

// Kill a cell the way the world does: axons on it go dangling (or are removed), then it dies.
void killCell(evolab::Organism& organism, std::uint32_t id) {
  evolab::SkeletonNode* node = organism.findNode(id);
  REQUIRE(node != nullptr);
  evolab::transitionAxonsOnNeuronDeath(organism, *node);
  node->alive = false;
  node->neuron = NeuronType::None;
}

// A dying camper: P, M and A dead, the computer alive with its store (a ghost). Since
// 2026-11-26 an open end is the tip of its bone and a dock needs contact with the bone's tip
// region, so the live computer sits one nominal bone from its dead cells (still co-located at the
// origin): every stub runs from the computer to the origin, and a cell at the origin touches the
// tip of every one.
evolab::Organism makeGhost(std::uint32_t id) {
  evolab::Organism ghost = makeCamperAtOrigin(id, kEndowment);
  killCell(ghost, evolab::kCampPerceptorId);
  killCell(ghost, evolab::kCampMouthId);
  killCell(ghost, evolab::kCampActuatorId);
  evolab::SkeletonNode* hub = ghost.findNode(evolab::kCampComputerId);
  hub->worldZ = -evolab::nominalBoneLength(evolab::kWorldCellSize);
  return ghost;
}

// The bone (kinematic edge) joining cell `id` to the rest of the body (either direction).
const evolab::SkeletonLink* boneOf(const evolab::Organism& organism, std::uint32_t id) {
  for (const evolab::SkeletonLink& link : organism.skeletonLinks()) {
    if (link.parentNodeId == id || link.childNodeId == id) {
      return &link;
    }
  }
  return nullptr;
}

std::uint32_t otherEnd(const evolab::SkeletonLink& link, std::uint32_t id) {
  return link.parentNodeId == id ? link.childNodeId : link.parentNodeId;
}

int liveCount(const evolab::Organism& organism, NeuronType type) {
  int count = 0;
  for (const evolab::SkeletonNode& node : organism.nodes) {
    count += (node.alive && node.neuron == type) ? 1 : 0;
  }
  return count;
}

std::uint64_t totalStore(const std::vector<evolab::Organism>& population) {
  std::uint64_t total = 0;
  for (const evolab::Organism& organism : population) {
    for (const evolab::SkeletonNode& node : organism.nodes) {
      total += node.store.size();
    }
  }
  return total;
}

// Structural mass (D55): what building cost is held in cells and axons, not heat.
std::uint64_t totalStructure(const std::vector<evolab::Organism>& population) {
  std::uint64_t total = 0;
  for (const evolab::Organism& organism : population) {
    total += evolab::stem::organismStructuralMass(organism);
  }
  return total;
}

std::uint64_t totalHeat(const std::vector<evolab::Organism>& population) {
  std::uint64_t total = 0;
  for (const evolab::Organism& organism : population) {
    total += organism.ledgerEntropy;
  }
  return total;
}

std::uint64_t totalReleasedToField(const std::vector<evolab::Organism>& population) {
  std::uint64_t total = 0;
  for (const evolab::Organism& organism : population) {
    total += organism.ledgerReleasedToField;
  }
  return total;
}

bool runPass(std::vector<evolab::Organism>& population, evolab::EnergonField& field, float rate,
             std::uint64_t seed) {
  engine::core::random::WorldRandom random(seed);
  random.beginTick(1);
  evolab::HgtDockPassOptions options;
  options.dockRateOverride = rate;
  const std::size_t before = population[1].nodes.size();
  evolab::tickHgtDockPass(population, field, 1.0f, evolab::kEntropyRate, random, options);
  return population[1].nodes.size() > before;
}

bool runPass(std::vector<evolab::Organism>& population, float rate, std::uint64_t seed) {
  evolab::EnergonField field(seed);
  return runPass(population, field, rate, seed);
}

// The axon in `organism` joining cells a and b (either direction), or nullptr.
const evolab::NeuralAxon* joiningAxon(const evolab::Organism& organism, std::uint32_t a,
                                      std::uint32_t b) {
  for (const evolab::NeuralAxon& axon : organism.neuralAxons) {
    if ((axon.srcNodeId == a && axon.dstNodeId == b) ||
        (axon.srcNodeId == b && axon.dstNodeId == a)) {
      return &axon;
    }
  }
  return nullptr;
}

// Gen-0 cell genes (energy register templates) on every cell, as at spawn.
void seedRegisters(evolab::Organism& organism, std::uint64_t seed) {
  evolab::Rng rng(seed);
  for (evolab::SkeletonNode& node : organism.nodes) {
    evolab::seedGen0CellGenes(organism, node, evolab::kEntropyRate, rng);
  }
}

// Push v2 (D57): every axon end sits in a socket of its cell.
bool seatedInSocket(const evolab::NeuralAxon& axon) {
  return axon.srcSocket < evolab::kWorldHubSocketCount &&
         axon.dstSocket < evolab::kWorldHubSocketCount;
}

// Set the sender's drive on the axon's socket in every template (a mutant gene value), make the
// receiver empty (booked as spend), then run one push and return the bytes the axon carried.
std::uint32_t pushOnce(evolab::Organism& organism, const evolab::NeuralAxon& axon, float drive,
                       std::uint64_t seed) {
  const std::uint32_t src = axon.srcNodeId;
  const std::uint32_t dst = axon.dstNodeId;
  // The axon of that direction (its reverse, the first found either way before 2026-11-27, is
  // another sender's: in the kite the mouth's reverse stub comes first in the body's order).
  const evolab::NeuralAxon* live = organism.findNeuralAxon(src, dst);
  if (live == nullptr) {
    live = joiningAxon(organism, src, dst);
  }
  REQUIRE(live != nullptr);
  REQUIRE(seatedInSocket(*live));
  for (evolab::RegisterTemplate& t : organism.findNode(src)->energyRegister.templates) {
    t.drive[live->srcSocket] = evolab::valveLevel(drive);  // its level (D116)
  }
  evolab::SkeletonNode* receiver = organism.findNode(dst);
  REQUIRE(receiver != nullptr);
  evolab::stem::spendFromCell(organism, *receiver,
                              static_cast<std::uint32_t>(receiver->store.size()));
  REQUIRE(organism.findNode(src)->store.size() > 0);
  evolab::Rng rng(seed);
  evolab::stem::push(organism, 1, evolab::kEntropyRate, rng);
  const evolab::NeuralAxon* after = organism.findNeuralAxon(src, dst);
  if (after == nullptr) {
    after = joiningAxon(organism, src, dst);
  }
  REQUIRE(after != nullptr);
  return after->lastCarriedBytes;
}

}  // namespace

TEST_CASE("HGT graft: brushing a dying computer grafts it, with its store",
          "[hgt][graft][part][gate1]") {
  evolab::Organism ghost = makeGhost(1);
  const evolab::SkeletonNode* ghostHub = ghost.findNode(evolab::kCampComputerId);
  REQUIRE(ghostHub != nullptr);
  REQUIRE(ghostHub->alive);
  const std::size_t ghostHubStore = ghostHub->store.size();
  REQUIRE(ghostHubStore > 0);
  REQUIRE(evolab::countDanglingAxons(ghost) > 0);  // stubs anchored on the hub

  evolab::Organism recipient = makeToucherAtOrigin(2, kEndowment);
  const std::size_t recipientNodes = recipient.nodes.size();
  const std::size_t recipientLinks = recipient.skeletonLinks().size();
  const std::size_t recipientAxons = recipient.neuralAxons.size();
  REQUIRE(liveCount(recipient, NeuronType::Computer) == 1);

  std::vector<evolab::Organism> population{ghost, recipient};
  const std::uint64_t storeBefore = totalStore(population);
  const std::uint64_t structureBefore = totalStructure(population);
  const std::uint64_t heatBefore = totalHeat(population);
  const std::uint64_t releasedBefore = totalReleasedToField(population);

  evolab::EnergonField field(42);
  const int blobsBefore = field.activeCount();
  REQUIRE(runPass(population, field, 1.0f, 42));

  const evolab::Organism& donorAfter = population[0];
  const evolab::Organism& recipientAfter = population[1];

  // The recipient carries two computers; exactly one cell, one bone and one axon were added.
  CHECK(liveCount(recipientAfter, NeuronType::Computer) == 2);
  CHECK(recipientAfter.nodes.size() == recipientNodes + 1);
  CHECK(recipientAfter.skeletonLinks().size() == recipientLinks + 1);
  CHECK(recipientAfter.neuralAxons.size() == recipientAxons + 1);

  // The grafted cell is the ghost's hub: its store came with it, less the insertion it paid to
  // dock (D145 amended, Paul 2026-12-06: the arriving cell pays; until then the touched cell
  // did) and then the entropy of the move on what it still held.
  const evolab::SkeletonNode& grafted = recipientAfter.nodes.back();
  CHECK(grafted.neuron == NeuronType::Computer);
  CHECK(grafted.alive);
  CHECK(grafted.ledgerGraftIn == ghostHubStore);
  const std::uint64_t insertionPaid = grafted.ledgerBuiltOut;  // its only build: the insertion
  CHECK(insertionPaid > 0);
  CHECK(insertionPaid <= ghostHubStore);
  const double expected = static_cast<double>(ghostHubStore - insertionPaid) *
                          (1.0 - evolab::conversionLossRate(evolab::kEntropyRate));
  CHECK(std::abs(static_cast<double>(grafted.store.size()) - expected) <= 1.0);

  // It is joined by an axon (the old stub) and a bone to the cell that touched it.
  bool joined = false;
  for (const evolab::NeuralAxon& axon : recipientAfter.neuralAxons) {
    if ((axon.srcNodeId == grafted.id || axon.dstNodeId == grafted.id) && !evolab::axonIsDangling(axon)) {
      joined = true;
    }
  }
  CHECK(joined);
  bool boned = false;
  for (const evolab::SkeletonLink& link : recipientAfter.skeletonLinks()) {
    // Bones are undirected (2026-11-26): the join's way sets the edge's.
    boned = boned || link.childNodeId == grafted.id || link.parentNodeId == grafted.id;
  }
  CHECK(boned);

  // The donor lost the cell: nothing alive is left of it, and no axon still points at it.
  CHECK(liveCount(donorAfter, NeuronType::Computer) == 0);
  CHECK_FALSE(donorAfter.findNode(evolab::kCampComputerId)->alive);
  CHECK(donorAfter.findNode(evolab::kCampComputerId)->store.empty());

  // That was its last live cell, so the donor is dead by the ordinary organism-death rule: what
  // its dead cells still held went to the field.
  CHECK_FALSE(donorAfter.hasLiveFunctionalNeurons());
  CHECK_FALSE(donorAfter.alive);
  CHECK(recipientAfter.alive);
  for (const evolab::SkeletonNode& node : donorAfter.nodes) {
    CHECK(node.store.empty());
  }
  CHECK(donorAfter.ledgerReleasedToField > ghost.ledgerReleasedToField);
  CHECK(field.activeCount() > blobsBefore);

  // Physics: every ledger balances, and energy is conserved up to booked heat and release.
  CHECK(evolab::stem::ledgerImbalancedNodes(donorAfter) == 0);
  CHECK(evolab::stem::ledgerImbalancedNodes(recipientAfter) == 0);
  const std::uint64_t storeAfter = totalStore(population);
  const std::uint64_t heatAfter = totalHeat(population);
  const std::uint64_t releasedAfter = totalReleasedToField(population);
  const std::uint64_t structureAfter = totalStructure(population);
  CHECK(storeBefore + structureBefore == storeAfter + structureAfter + (heatAfter - heatBefore) +
                                             (releasedAfter - releasedBefore));
  // The insertion is held as the joining axon's structural mass (D55; it was heat), priced by
  // the joining bone's length (D143, 2026-11-30: the bone price, stem::lengthBuildCost; was
  // kHgtInsertionCostBytes x length / 1.26), whole bytes by stochastic rounding, and the move's
  // entropy is heat. D145 (amended 2026-12-06): the grafted cell, which brought the stub, pays it
  // up front from its store, into the bone; what it cannot pay is its debt. The recipient's own
  // cells pay nothing.
  const auto totalDebt = [](const evolab::Organism& o) {
    std::uint64_t d = 0;
    for (const evolab::SkeletonNode& n : o.nodes) {
      d += n.debtBytes;
    }
    return d;
  };
  const std::uint64_t owed = totalDebt(recipientAfter) - totalDebt(recipient);
  int joining = 0;
  for (const evolab::NeuralAxon& axon : recipientAfter.neuralAxons) {
    if (axon.srcNodeId == grafted.id || axon.dstNodeId == grafted.id) {
      ++joining;
      const float cost = evolab::stem::lengthBuildCost(evolab::stem::axonBoneLength(axon));
      CHECK(static_cast<float>(axon.structuralMass + owed) >= std::floor(cost));
      CHECK(static_cast<float>(axon.structuralMass + owed) <= std::ceil(cost));
      CHECK(axon.structuralMass == insertionPaid);  // the stub held none: all of it the insertion
      // The recipient gains the grafted cell's structure and the joining bone's. (Until
      // 2026-12-02 this was the whole population's structure change; the donor's dead cells now
      // hold their small tanks' structure, rounded up, and release it at the donor's death.)
      CHECK(evolab::stem::organismStructuralMass(recipientAfter) -
                evolab::stem::organismStructuralMass(recipient) ==
            ghostHub->structuralMass + axon.structuralMass);
    }
  }
  CHECK(joining == 1);
  CHECK(heatAfter - heatBefore >= 1u);

  // The population drops it at the end of the tick (CellPopulation::tick removes !alive).
  const std::uint32_t recipientId = recipientAfter.id;
  population.erase(std::remove_if(population.begin(), population.end(),
                                  [](const evolab::Organism& o) { return !o.alive; }),
                   population.end());
  REQUIRE(population.size() == 1);
  CHECK(population.front().id == recipientId);
}

TEST_CASE("HGT graft: a donor that keeps a live cell stays alive", "[hgt][graft][part][gate1]") {
  // Only the perceptor dies: its stubs have live ends on neighbours, and grafting one of them
  // away leaves the donor with live cells.
  evolab::Organism donor = makeCamperAtOrigin(1, kEndowment);
  for (evolab::SkeletonNode& node : donor.nodes) {
    if (node.id != evolab::kCampPerceptorId) {
      node.worldX = 50.0f;  // only the toucher is within dock radius of the open ends
      node.worldZ = 50.0f;
    }
  }
  killCell(donor, evolab::kCampPerceptorId);
  REQUIRE(evolab::countDanglingAxons(donor) > 0);
  std::vector<evolab::Organism> population{donor, makeToucherAtOrigin(2, kEndowment, 0.785398f)};
  REQUIRE(runPass(population, 1.0f, 42));
  CHECK(population[0].hasLiveFunctionalNeurons());
  CHECK(population[0].alive);
  CHECK(evolab::stem::ledgerImbalancedNodes(population[0]) == 0);
}

// Review fix (2026-11-25): an open cord (left by a failed cut) that docks or grafts must become
// an ordinary energy axon. Nothing pumps it outside a bud, so a kept cord flag would leave the
// joining axon dead to convey and to the register sync.
TEST_CASE("HGT graft: a grafted or re-docked cord stub is an ordinary energy axon",
          "[hgt][graft][part][gate1]") {
  SECTION("graft through a cord stub") {
    evolab::Organism ghost = makeGhost(1);
    seedRegisters(ghost, 3);
    int cords = 0;
    for (evolab::NeuralAxon& axon : ghost.neuralAxons) {
      if (evolab::axonIsDangling(axon)) {
        axon.cord = true;  // every open end on the hub is a cord stub
        axon.lastCarriedBytes = 7;
        ++cords;
      }
    }
    REQUIRE(cords > 0);
    evolab::Organism toucher = makeToucherAtOrigin(2, kEndowment);
    seedRegisters(toucher, 4);
    std::vector<evolab::Organism> population{ghost, toucher};
    REQUIRE(runPass(population, 1.0f, 42));
    evolab::Organism& recipient = population[1];
    const evolab::SkeletonNode& grafted = recipient.nodes.back();
    const evolab::SkeletonLink* bone = boneOf(recipient, grafted.id);
    REQUIRE(bone != nullptr);
    const evolab::NeuralAxon* join = joiningAxon(recipient, grafted.id, otherEnd(*bone, grafted.id));
    REQUIRE(join != nullptr);
    CHECK_FALSE(join->cord);
    CHECK(join->lastCarriedBytes == 0);
    CHECK(join->lastDrive == 0.0f);
    for (const evolab::NeuralAxon& axon : recipient.neuralAxons) {
      CHECK_FALSE(axon.cord);
    }

    // Push v2 (D57): the joining axon sits in a socket at both ends and carries what its
    // sender's register drives there: nothing at a drive of 0, energy at a drive of 1.
    const evolab::NeuralAxon joinCopy = *join;
    CHECK(seatedInSocket(joinCopy));
    // The insertion emptied the touched cell (D145): give its sender store again for the wire
    // (booked as a birth credit and an endowment, so the ledgers balance).
    {
      evolab::SkeletonNode& sender = *recipient.findNode(joinCopy.srcNodeId);
      sender.store.insert(sender.store.end(), 200, evolab::kNeuronConfidenceNeutral);
      sender.ledgerBirthIn += 200;
      recipient.ledgerEndowment += 200;
    }
    {
      evolab::Organism still = recipient;
      CHECK(pushOnce(still, joinCopy, 0.0f, 5) == 0);
    }
    CHECK(pushOnce(recipient, joinCopy, 1.0f, 5) > 0);
    CHECK(evolab::stem::ledgerImbalancedNodes(recipient) == 0);
  }

  SECTION("internal re-dock of a cord stub") {
    // The actuator dies and its stubs are marked cords. Only the mouth touches the tip of an open
    // end, and the computer and mouth are not yet joined, so the computer's stubs re-dock onto
    // the mouth. Since D76 (2026-11-27) a re-dock goes only into a free junction with room for its
    // new bone, and the bone is seated (and the insertion priced, D84) at the cells' distance.
    //
    // Fixture geometry, 2026-11-28: a gen-0 kite laid out at rest (bones at their rest lengths)
    // with the C <-> M axons removed (so the mouth's junction for C is free) and the P <-> A
    // axons removed (so only the computer's stubs reach the mouth). The actuator dies the way the
    // world kills a cell and is deleted (D55): its axons on C and M are free sticks, each tip one
    // rest length out from its live cell. The mouth then sits at the tip of C's stick, which is
    // where the actuator was: one kite side (1.26) from C and from P, so the C - M bone the
    // re-dock seats is a nominal bone. Until 2026-11-28 the cells sat at (50, 50), (-50, 50) and
    // the origin, so the re-dock seated a 70.7-unit bone whose length-priced insertion (about
    // 224 B) the mouth could not pay, and the case failed on the fixture, not on the rule.
    evolab::Organism organism = makeToucherAtOrigin(1, kEndowment, 0.0f);
    seedRegisters(organism, 5);
    auto joins = [](const evolab::NeuralAxon& axon, std::uint32_t x, std::uint32_t y) {
      return (axon.srcNodeId == x && axon.dstNodeId == y) ||
             (axon.srcNodeId == y && axon.dstNodeId == x);
    };
    organism.neuralAxons.erase(
        std::remove_if(organism.neuralAxons.begin(), organism.neuralAxons.end(),
                       [&](const evolab::NeuralAxon& axon) {
                         return joins(axon, evolab::kCampComputerId, evolab::kCampMouthId) ||
                                joins(axon, evolab::kCampPerceptorId, evolab::kCampActuatorId);
                       }),
        organism.neuralAxons.end());
    // Both of C's stubs (C -> A, A -> C) reach the mouth; its one free junction takes the first
    // in axon order, so it is given a mutant second one (an empty vent) for the other.
    {
      evolab::SkeletonNode& mouth = *organism.findNode(evolab::kCampMouthId);
      bool mutated = false;
      for (std::uint8_t s = 0; s < evolab::kRegisterSocketCount && !mutated; ++s) {
        if (mouth.socketTypes[s] != evolab::SocketType::Junction &&
            evolab::socketEmpty(organism, evolab::kCampMouthId, s)) {
          mouth.socketTypes[s] = evolab::SocketType::Junction;
          mutated = true;
        }
      }
      REQUIRE(mutated);
    }
    evolab::EnergonField deathField(42);
    {
      evolab::Rng deathRng(9);
      // D236: its staged death ends at once (as if its first push moved nothing); its own axons
      // (A -> C, A -> M) go into the water with it, so only C's stub C -> A is left on C.
      evolab::testsupport::killAndEndDeath(organism, {evolab::kCampActuatorId}, deathField,
                                           evolab::kEntropyRate, deathRng);
      const evolab::stem::DisposalReport disposed =
          evolab::stem::disposeDeadCells(organism, deathField, evolab::kEntropyRate, deathRng);
      REQUIRE(disposed.cellsRemoved == 1);
    }
    REQUIRE(organism.findNode(evolab::kCampActuatorId) == nullptr);
    const evolab::NeuralAxon* stick =
        organism.findNeuralAxon(evolab::kCampComputerId, evolab::kCampActuatorId);
    REQUIRE(stick != nullptr);
    REQUIRE(evolab::axonHasFreeTip(organism, *stick));
    float tipX = 0.0f;
    float tipZ = 0.0f;
    REQUIRE(evolab::freeBoneTipPose(organism, *stick, tipX, tipZ));
    evolab::SkeletonNode& mouth = *organism.findNode(evolab::kCampMouthId);
    mouth.worldX = tipX;
    mouth.worldZ = tipZ;
    const evolab::SkeletonNode& hubCell = *organism.findNode(evolab::kCampComputerId);
    const evolab::SkeletonNode& eye = *organism.findNode(evolab::kCampPerceptorId);
    const float side = evolab::nominalBoneLength(evolab::kWorldCellSize);
    const float toC = std::hypot(mouth.worldX - hubCell.worldX, mouth.worldZ - hubCell.worldZ);
    const float toP = std::hypot(mouth.worldX - eye.worldX, mouth.worldZ - eye.worldZ);
    INFO("mouth to C " << toC << ", to P " << toP);
    REQUIRE(toC == Catch::Approx(side).margin(0.05f));  // a nominal bone, not 70.7
    REQUIRE(toP >= evolab::kWorldCellSize);              // no cell overlaps another
    int cords = 0;
    for (evolab::NeuralAxon& axon : organism.neuralAxons) {
      if (evolab::axonIsDangling(axon)) {
        axon.cord = true;
        ++cords;
      }
    }
    REQUIRE(cords > 0);
    const std::size_t axonsBefore = organism.neuralAxons.size();
    std::vector<evolab::Organism> population{organism};
    engine::core::random::WorldRandom random(42);
    random.beginTick(1);
    evolab::HgtDockPassOptions options;
    options.dockRateOverride = 1.0f;
    options.autapseRateOverride = 0.0f;  // D76: no autapse share here (redock 6 tests it)
    evolab::EnergonField field(42);
    evolab::tickHgtDockPass(population, field, 1.0f, evolab::kEntropyRate, random, options);
    evolab::Organism& docked = population[0];
    REQUIRE(docked.neuralAxons.size() == axonsBefore);
    REQUIRE(evolab::countDanglingAxons(docked) < cords);  // at least one stub re-docked

    // The computer's re-docked stub (computer -> mouth): the computer holds the store. Either
    // direction was taken before (the torpedo's first joining axon in vector order happened to be
    // the computer's; the kite's is the mouth's, whose store is nearly empty).
    const evolab::NeuralAxon* join =
        docked.findNeuralAxon(evolab::kCampComputerId, evolab::kCampMouthId);
    REQUIRE(join != nullptr);
    CHECK_FALSE(join->cord);
    CHECK(join->lastDrive == 0.0f);
    for (const evolab::NeuralAxon& axon : docked.neuralAxons) {
      if (!evolab::axonIsDangling(axon)) {
        CHECK_FALSE(axon.cord);
      }
    }
    const evolab::NeuralAxon joinCopy = *join;
    CHECK(seatedInSocket(joinCopy));
    CHECK(pushOnce(docked, joinCopy, 1.0f, 5) > 0);
    CHECK(evolab::stem::ledgerImbalancedNodes(docked) == 0);
  }
}

// D46 (2026-11-26, Paul): duplicate axons are a feature. An internal re-dock onto a cell its live
// end is already wired to used to be refused; now it creates a twin, a wire of its own.
TEST_CASE("HGT graft: an internal re-dock can create a twin, which carries energy on its own",
          "[hgt][graft][twins][part][gate1]") {
  const std::uint32_t P = evolab::kCampPerceptorId;
  const std::uint32_t M = evolab::kCampMouthId;
  // The actuator dies; only the mouth touches the tips of its open ends. P is wired to M
  // already, so P's stubs (P -> A, A -> P) re-dock as twins of P -> M and M -> P.
  // Since D76 (2026-11-27) a re-dock goes only into a free junction with room for its new bone:
  // every junction of the mouth holds a bond, so it is given two mutant junctions (two of its
  // empty vents), and the cells sit where the P - M bone runs clear (was: C and P co-located at
  // (50, 50), the dead actuator on the mouth): M at the origin, the dead actuator one step beyond
  // it on the line from P, C off that line.
  evolab::Organism organism = makeCamperAtOrigin(1, kEndowment);
  seedRegisters(organism, 5);
  for (evolab::SkeletonNode& node : organism.nodes) {
    if (node.id == P) {
      node.worldX = 50.0f;
      node.worldZ = 50.0f;
    } else if (node.id == evolab::kCampComputerId) {
      node.worldX = -50.0f;
      node.worldZ = 50.0f;
    } else if (node.id == evolab::kCampActuatorId) {
      node.worldX = -1.0f;
      node.worldZ = -1.0f;
    }
  }
  {
    int mutants = 0;
    evolab::SkeletonNode& mouth = *organism.findNode(M);
    for (std::uint8_t s = 0; s < evolab::kRegisterSocketCount && mutants < 2; ++s) {
      if (mouth.socketTypes[s] != evolab::SocketType::Junction &&
          evolab::socketEmpty(organism, M, s)) {
        mouth.socketTypes[s] = evolab::SocketType::Junction;
        ++mutants;
      }
    }
    REQUIRE(mutants == 2);
  }
  killCell(organism, evolab::kCampActuatorId);
  const auto countEdge = [](const evolab::Organism& o, std::uint32_t s, std::uint32_t d) {
    return std::count_if(o.neuralAxons.begin(), o.neuralAxons.end(),
                         [&](const evolab::NeuralAxon& a) {
                           return a.srcNodeId == s && a.dstNodeId == d && a.uncappedNodeId == 0;
                         });
  };
  REQUIRE(countEdge(organism, P, M) == 1);
  std::vector<evolab::Organism> population{organism};
  engine::core::random::WorldRandom random(42);
  random.beginTick(1);
  evolab::HgtDockPassOptions options;
  options.dockRateOverride = 1.0f;
  options.autapseRateOverride = 0.0f;  // D76: no autapse share here (redock 6 tests it)
  evolab::EnergonField field(42);
  evolab::tickHgtDockPass(population, field, 1.0f, evolab::kEntropyRate, random, options);
  evolab::Organism& docked = population[0];
  CHECK(countEdge(docked, P, M) == 2);
  CHECK(countEdge(docked, M, P) == 2);
  // No self-loop: the mouth's own stubs stay open.
  for (const evolab::NeuralAxon& a : docked.neuralAxons) {
    CHECK(a.srcNodeId != a.dstNodeId);
  }
  // Two wires, two ids, and both carry energy when P drives their sockets (a mutant gene value:
  // the gen-0 perceptor drives only the computer's socket).
  std::vector<std::uint32_t> twinIds;
  for (const evolab::NeuralAxon& a : docked.neuralAxons) {
    if (a.srcNodeId == P && a.dstNodeId == M && a.uncappedNodeId == 0) {
      twinIds.push_back(a.id);
    }
  }
  REQUIRE(twinIds.size() == 2);
  CHECK(twinIds[0] != twinIds[1]);
  // The re-docked twin keeps the socket its live end sat in at P; its docked end is seated anew
  // at M, in a free junction (D76), so not in P's socket there (was: a twin shares it).
  CHECK(docked.findNeuralAxonById(twinIds[0])->dstSocket !=
        docked.findNeuralAxonById(twinIds[1])->dstSocket);
  for (std::uint32_t id : twinIds) {
    CHECK(docked.findNode(M)->socketTypes[docked.findNeuralAxonById(id)->dstSocket] ==
          evolab::SocketType::Junction);
  }
  for (std::uint32_t id : twinIds) {
    const std::uint8_t socket = docked.findNeuralAxonById(id)->srcSocket;
    for (evolab::RegisterTemplate& t : docked.findNode(P)->energyRegister.templates) {
      t.drive[socket] = evolab::valveLevel(1.0f);
    }
  }
  evolab::SkeletonNode* mouth = docked.findNode(M);
  evolab::stem::spendFromCell(docked, *mouth, static_cast<std::uint32_t>(mouth->store.size()));
  // D145 amended (Paul 2026-12-06): P, the live end that brought both open axons, paid both
  // insertions (two long bones: the cells sit far apart), which emptied it. Give it store again
  // for the wires (booked as a birth credit and an endowment, so the ledgers balance), as the
  // graft test above does for its sender. (Until 2026-12-06 M, the cell docked into, paid.)
  {
    evolab::SkeletonNode& sender = *docked.findNode(P);
    CHECK(sender.store.empty());
    sender.store.insert(sender.store.end(), 200, evolab::kNeuronConfidenceNeutral);
    sender.ledgerBirthIn += 200;
    docked.ledgerEndowment += 200;
  }
  REQUIRE(docked.findNode(P)->store.size() > 0);
  evolab::Rng rng(7);
  evolab::stem::push(docked, 1, evolab::kEntropyRate, rng);
  for (std::uint32_t id : twinIds) {
    const evolab::NeuralAxon* twin = docked.findNeuralAxonById(id);
    REQUIRE(twin != nullptr);
    INFO("twin id " << id);
    CHECK(twin->lastCarriedBytes > 0);
  }
  CHECK(evolab::stem::ledgerImbalancedNodes(docked) == 0);
}

TEST_CASE("HGT graft: no contact, no graft", "[hgt][graft][part][gate1]") {
  evolab::Organism ghost = makeGhost(1);
  evolab::Organism recipient = makeCamperAtOrigin(2, kEndowment);
  for (evolab::SkeletonNode& node : recipient.nodes) {
    node.worldX = 50.0f;  // far beyond the dock radius
    node.worldZ = 50.0f;
  }
  std::vector<evolab::Organism> population{ghost, recipient};
  CHECK_FALSE(runPass(population, 1.0f, 7));
  CHECK(liveCount(population[0], NeuronType::Computer) == 1);
}

TEST_CASE("HGT graft: a healthy organism has no open ends, so nothing is taken from it",
          "[hgt][graft][part][gate1]") {
  evolab::Organism healthy = makeCamperAtOrigin(1, kEndowment);
  evolab::Organism toucher = makeCamperAtOrigin(2, kEndowment);
  REQUIRE(evolab::countDanglingAxons(healthy) == 0);
  std::vector<evolab::Organism> population{healthy, toucher};
  CHECK_FALSE(runPass(population, 1.0f, 9));
  CHECK(population[0].nodes.size() == healthy.nodes.size());
}

TEST_CASE("HGT graft: a body at the engineering cell ceiling cannot take a graft", "[hgt][graft][part][gate1]") {
  evolab::Organism ghost = makeGhost(1);
  evolab::Organism full = makeCamperAtOrigin(2, kEndowment);
  std::uint32_t nextId = 100;
  while (full.nodes.size() < evolab::kOrganismCellCeiling) {
    evolab::SkeletonNode extra = full.nodes.front();
    extra.id = nextId++;
    full.nodes.push_back(extra);
  }
  std::vector<evolab::Organism> population{ghost, full};
  CHECK_FALSE(runPass(population, 1.0f, 11));
  CHECK(liveCount(population[0], NeuronType::Computer) == 1);  // the ghost keeps its hub
  CHECK(evolab::stem::ledgerImbalancedNodes(population[1]) == 0);
}

TEST_CASE("HGT graft: happens at the world dock rate (rare)", "[hgt][graft][part][gate1]") {
  // Each open end tries once per tick at axonDockRate(kEntropyRate); a ghost hub with n stubs is
  // grafted in a pass with probability 1 - (1 - rate)^n.
  const evolab::Organism ghostTemplate = makeGhost(1);
  // n is the open ends whose tip the recipient touches (dock on contact, 2026-11-26): every stub
  // of the ghost's computer, both ways to each of its three dead cells. Since every bone is held
  // (D79, 2026-11-27) each runs straight from the computer to its dead cell at the origin, where
  // the toucher's mouth is. Under the torpedo the long-range stubs (C <-> M) lay along the tree
  // path and ended on the P-M edge, which has no length in this co-located ghost, so n was 4.
  const int stubs = [&]() {
    std::vector<evolab::Organism> probe{ghostTemplate, makeToucherAtOrigin(2, kEndowment)};
    engine::core::random::WorldRandom random(1);
    random.beginTick(1);
    evolab::HgtDockPassOptions options;
    options.dockRateOverride = 0.0f;
    evolab::EnergonField field(1);
    return evolab::tickHgtDockPass(probe, field, 1.0f, evolab::kEntropyRate, random, options)
        .candidates;
  }();
  REQUIRE(stubs == 6);
  const double p =
      1.0 - std::pow(1.0 - static_cast<double>(evolab::axonDockRate(evolab::kEntropyRate)), stubs);
  constexpr int kTrials = 2000;
  int grafts = 0;
  for (int trial = 0; trial < kTrials; ++trial) {
    std::vector<evolab::Organism> population{ghostTemplate, makeToucherAtOrigin(2, kEndowment)};
    engine::core::random::WorldRandom random(static_cast<std::uint64_t>(trial) + 1000);
    random.beginTick(1);
    const std::size_t before = population[1].nodes.size();
    evolab::EnergonField field(static_cast<std::uint64_t>(trial) + 1000);
    evolab::tickHgtDockPass(population, field, 1.0f, evolab::kEntropyRate, random);
    grafts += population[1].nodes.size() > before ? 1 : 0;
  }
  const double mean = kTrials * p;
  const double sd = std::sqrt(kTrials * p * (1.0 - p));
  INFO("stubs=" << stubs << " p=" << p << " grafts=" << grafts << " expected=" << mean);
  CHECK(std::abs(static_cast<double>(grafts) - mean) <= 4.0 * sd);
}

// Added after adversarial review: a graft must leave a body that moves and can still reproduce.
TEST_CASE("law 7b: a grafted computer keeps its donor's plan and buds it (D123, D22: graft a "
          "green apple onto a red tree and it bears green apples)",
          "[law][gate1][hgt][graft][genome][inheritance]") {
  evolab::Organism ghost = makeGhost(1);
  evolab::Organism recipient = makeToucherAtOrigin(2, kEndowment);
  // Each body its own plan in every cell: the recipient's its body, the donor's a whole kite
  // marked by mutant factory genes (no cell of the recipient carries them).
  const auto recipientPlan =
      std::make_shared<const evolab::Genome>(evolab::extractGenome(recipient));
  evolab::Genome marked = evolab::extractGenome(makeToucherAtOrigin(9, kEndowment));
  marked.fruiting.placenta.storeCapacity = 300001.0f;
  marked.organism.tumbleRateFactor *= 1.5f;
  const auto donorPlan = std::make_shared<const evolab::Genome>(marked);
  for (evolab::SkeletonNode& node : ghost.nodes) {
    node.plan = donorPlan;
  }
  for (evolab::SkeletonNode& node : recipient.nodes) {
    node.plan = recipientPlan;
  }
  std::vector<evolab::Organism> population{ghost, recipient};
  evolab::EnergonField field(42);
  REQUIRE(runPass(population, field, 1.0f, 42));
  evolab::Organism& host = population[1];
  REQUIRE(host.nodes.size() == recipient.nodes.size() + 1);
  const evolab::SkeletonNode& grafted = host.nodes.back();
  REQUIRE(grafted.neuron == NeuronType::Computer);
  // The grafted cell keeps its donor's plan; the host's own cells keep theirs.
  CHECK(grafted.plan == donorPlan);
  for (std::size_t i = 0; i + 1 < host.nodes.size(); ++i) {
    CHECK(host.nodes[i].plan == recipientPlan);
  }
  // Each computer buds its own plan (copied exactly with the entropy off).
  evolab::ParthenogenesisPassOptions exact;
  exact.copyRates = evolab::GenomeCopyRates{0.0f, 0.0f};
  int budded = 0;
  for (const std::uint32_t computer : {host.computerNodeId, grafted.id}) {
    INFO("computer " << computer);
    evolab::Organism parent = host;
    const std::shared_ptr<const evolab::Genome> own = parent.findNode(computer)->plan;
    evolab::Rng rng(5);
    if (!evolab::initiateBud(parent, computer, evolab::kWorldCellSize, 0, evolab::kEntropyRate, rng,
                             exact)) {
      continue;  // no bud site with room on this cell in this pose
    }
    ++budded;
    const evolab::NeuralAxon* cord = parent.findNeuralAxonById(parent.buds.front().cordAxonId);
    REQUIRE(cord != nullptr);
    evolab::Rng same(5);
    // One generation on from that plan (D129), that plan its parent.
    evolab::Genome expected = evolab::testsupport::nextGeneration(evolab::copyGenomeWithEntropy(
        *own, same, exact.copyRates.value_or(evolab::worldCopyRates(evolab::kEntropyRate)),
        evolab::PlacentaPlan{true, cord->srcSocket}));
    evolab::normaliseBuildOrder(expected);
    CHECK(evolab::genomeToJson(parent.buds.front().genome) == evolab::genomeToJson(expected));
    CHECK((parent.buds.front().genome.fruiting.placenta.storeCapacity == 300001.0f) ==
          (computer == grafted.id));
  }
  INFO("computers that could start a bud: " << budded);
  CHECK(budded == 2);
}

TEST_CASE("identity 4: a graft keeps the grafted cell's and the joining axon's world ids, and the "
          "grafted cell its plan, generation included (D129)",
          "[identity][law][gate1][hgt][graft]") {
  std::vector<evolab::Organism> population{makeGhost(1), makeToucherAtOrigin(2, kEndowment)};
  for (evolab::Organism& o : population) {
    const auto plan = std::make_shared<const evolab::Genome>(evolab::extractGenome(o));
    for (evolab::SkeletonNode& n : o.nodes) {
      n.plan = plan;
    }
  }
  evolab::IdentityCounters counters;
  evolab::stampIdentities(population, counters);
  const evolab::SkeletonNode& ghostHub = *population[0].findNode(evolab::kCampComputerId);
  const std::uint64_t hubUid = ghostHub.uid;
  const std::shared_ptr<const evolab::Genome> donorPlan = ghostHub.plan;
  std::set<std::uint64_t> donorAxons;
  for (const evolab::NeuralAxon& a : population[0].neuralAxons) {
    donorAxons.insert(a.uid);
  }
  std::set<std::uint64_t> hostAxons;
  for (const evolab::NeuralAxon& a : population[1].neuralAxons) {
    hostAxons.insert(a.uid);
  }
  REQUIRE(hubUid != 0);
  evolab::EnergonField field(42);
  REQUIRE(runPass(population, field, 1.0f, 42));
  const evolab::Organism& host = population[1];
  const evolab::SkeletonNode& grafted = host.nodes.back();
  CHECK(grafted.uid == hubUid);        // the same cell
  CHECK(grafted.plan == donorPlan);    // with its donor's plan, generation and all
  CHECK(population[0].findNode(evolab::kCampComputerId)->uid == 0);  // only the slot stayed
  int joining = 0;
  for (const evolab::NeuralAxon& a : host.neuralAxons) {
    if (hostAxons.count(a.uid) == 0) {
      ++joining;
      CHECK(donorAxons.count(a.uid) == 1);  // the joining axon is the donor's stub, moved
    }
  }
  CHECK(joining == 1);
}

TEST_CASE("HGT graft: the grafted body still moves and can still reproduce", "[hgt][graft][part][gate1]") {
  evolab::SimConfig config;
  evolab::BarrenWorld world(config.seed, config.resolution, evolab::makeTideFromConfig(config));
  std::vector<evolab::Organism> population{makeGhost(1), makeToucherAtOrigin(2, kEndowment)};
  REQUIRE(runPass(population, 1.0f, 42));
  evolab::Organism& grafted = population[1];

  // Forward kinematics runs over the new bone; every cell lands at a finite place, and the new
  // cell sits one bone from the cell it was grafted to.
  for (int tick = 0; tick < 5; ++tick) {
    grafted.updateKinematics(world, evolab::kWorldCellSize, evolab::kTerrainHeightScale);
  }
  for (const evolab::SkeletonNode& node : grafted.nodes) {
    INFO("node " << node.id);
    CHECK(std::isfinite(node.worldX));
    CHECK(std::isfinite(node.worldZ));
  }
  const evolab::SkeletonLink& bone = grafted.skeletonLinks().back();
  const evolab::SkeletonNode* parent = grafted.findNode(bone.parentNodeId);
  const evolab::SkeletonNode* child = grafted.findNode(bone.childNodeId);
  REQUIRE(parent != nullptr);
  REQUIRE(child != nullptr);
  const float span = std::hypot(child->worldX - parent->worldX, child->worldZ - parent->worldZ);
  CHECK(span <= bone.restLength * 1.5f + 1e-3f);

  // The body is still a valid camper genotype and can start a child: its computer can build a
  // placenta at a bud site (the factory's start). Until 2026-11-27 this also asserted the legacy
  // shape check campSpawnMorphologyValid (a torpedo chain or hub arms), which has not been on the
  // birth path since budding v1 and which the gen-0 kite is neither.
  CHECK(evolab::campGenotypeValid(grafted));
  {
    evolab::Organism parent = grafted;
    evolab::Rng rng(42);
    evolab::ParthenogenesisPassOptions options;
    options.forceBudStart = true;
    CHECK(evolab::initiateBud(parent, parent.computerNodeId, evolab::kWorldCellSize, 0,
                              evolab::kEntropyRate, rng, options));
  }
}

// Review fix (approved 2026-11-26): node ids are unique only within one organism. The self-loop
// check (an open end may not re-dock onto its own live-end cell) applies to internal docks only;
// a recipient cell with the same id as the donor's live end (every gen-0 camper numbers its cells
// the same way) is a different cell and may graft.
TEST_CASE("HGT graft: a computer grafts another camper's computer of the same id",
          "[hgt][graft][part][gate1]") {
  evolab::Organism ghost = makeGhost(1);  // stubs anchored on its live computer
  evolab::Organism recipient = makeCamperAtOrigin(2, kEndowment);
  for (evolab::SkeletonNode& node : recipient.nodes) {
    if (node.id != evolab::kCampComputerId) {
      node.worldX = 50.0f;  // only the recipient's computer touches the open ends
      node.worldZ = 50.0f;
    }
  }
  const std::uint32_t liveEnd = evolab::axonLiveEndNodeId(ghost, [&]() {
    for (const evolab::NeuralAxon& axon : ghost.neuralAxons) {
      // An open end with a live end (since 2026-11-26 the dead cells keep their axons to each
      // other as bones, open with no live end).
      if (evolab::axonIsDangling(axon) && evolab::axonLiveEndNodeId(ghost, axon) != 0) {
        return axon;
      }
    }
    return evolab::NeuralAxon{};
  }());
  REQUIRE(liveEnd == evolab::kCampComputerId);
  REQUIRE(recipient.computerNodeId == evolab::kCampComputerId);  // the same id in both bodies

  std::vector<evolab::Organism> population{ghost, recipient};
  REQUIRE(runPass(population, 1.0f, 42));
  const evolab::Organism& after = population[1];
  CHECK(liveCount(after, NeuronType::Computer) == 2);
  const evolab::SkeletonNode& graftedCell = after.nodes.back();
  const evolab::SkeletonLink* bone = boneOf(after, graftedCell.id);
  REQUIRE(bone != nullptr);
  CHECK(otherEnd(*bone, graftedCell.id) == evolab::kCampComputerId);  // onto the touching computer
  CHECK(graftedCell.neuron == NeuronType::Computer);
  CHECK(joiningAxon(after, graftedCell.id, evolab::kCampComputerId) != nullptr);
  CHECK(evolab::stem::ledgerImbalancedNodes(after) == 0);

  // The self-loop check still holds inside one organism: an open end never re-docks onto its own
  // live-end cell (here the only live cell near it).
  evolab::Organism alone = makeGhost(3);
  const std::size_t axonsBefore = alone.neuralAxons.size();
  const int openBefore = evolab::countDanglingAxons(alone);
  std::vector<evolab::Organism> solo{alone};
  engine::core::random::WorldRandom random(9);
  random.beginTick(1);
  evolab::HgtDockPassOptions options;
  options.dockRateOverride = 1.0f;
  evolab::EnergonField field(9);
  evolab::tickHgtDockPass(solo, field, 1.0f, evolab::kEntropyRate, random, options);
  CHECK(solo[0].neuralAxons.size() == axonsBefore);
  CHECK(evolab::countDanglingAxons(solo[0]) == openBefore);
  for (const evolab::NeuralAxon& axon : solo[0].neuralAxons) {
    CHECK(axon.srcNodeId != axon.dstNodeId);
  }
}

// Twins (2026-11-26): a graft names its stub by axon id, so it acts on exactly one wire.
TEST_CASE("HGT graft: twins on one pair of cells are separate wires", "[hgt][graft][twins][part][gate1]") {
  SECTION("twin open ends: the graft moves the cell through one twin, and only one") {
    evolab::Organism ghost = makeGhost(1);
    // Keep one open end and give it a twin (told apart by a gene).
    // An open end on the hub (the dead cells' own axons are open with no live end since
    // 2026-11-26), on a tree edge so the recipient touches its tip.
    const auto first = std::find_if(ghost.neuralAxons.begin(), ghost.neuralAxons.end(),
                                    [&](const evolab::NeuralAxon& a) {
                                      return evolab::axonIsDangling(a) &&
                                             evolab::axonLiveEndNodeId(ghost, a) != 0 &&
                                             a.uncappedNodeId == evolab::kCampPerceptorId;
                                    });
    REQUIRE(first != ghost.neuralAxons.end());
    const evolab::NeuralAxon kept = *first;
    ghost.neuralAxons.erase(
        std::remove_if(ghost.neuralAxons.begin(), ghost.neuralAxons.end(),
                       [&](const evolab::NeuralAxon& a) { return evolab::axonIsDangling(a) && a.id != kept.id; }),
        ghost.neuralAxons.end());
    evolab::NeuralAxon twin = kept;
    twin.feedWeightGene = 0.61f;
    const std::uint32_t twinId = ghost.addNeuralAxon(twin).id;
    REQUIRE(twinId != kept.id);
    REQUIRE(evolab::countDanglingAxons(ghost) == 2);

    evolab::Organism recipient = makeToucherAtOrigin(2, kEndowment);
    const std::size_t axonsBefore = recipient.neuralAxons.size();
    std::vector<evolab::Organism> population{ghost, recipient};
    const std::uint64_t storeBefore = totalStore(population);
    const std::uint64_t structureBefore = totalStructure(population);
    const std::uint64_t heatBefore = totalHeat(population);
    const std::uint64_t releasedBefore = totalReleasedToField(population);
    REQUIRE(runPass(population, 1.0f, 42));
    const evolab::Organism& after = population[1];
    // One cell, one joining axon: the first twin's genes, not a merge or a double.
    CHECK(after.neuralAxons.size() == axonsBefore + 1);
    const std::uint32_t graftedId = after.nodes.back().id;
    int joins = 0;
    for (const evolab::NeuralAxon& a : after.neuralAxons) {
      if (a.srcNodeId == graftedId || a.dstNodeId == graftedId) {
        ++joins;
        CHECK(a.feedWeightGene == kept.feedWeightGene);
        CHECK(a.id != 0u);
      }
    }
    CHECK(joins == 1);
    // The other twin is not consumed by the graft. Its live end left with the cell and its far
    // end is dead. Since 2026-11-26 an axon is also a bone and a dying cell keeps its bones, so
    // it stays on the donor as a bone of dead tissue: open, with no live end (it carries
    // nothing and costs nothing). Before, the death rule removed it. Since D55 the deletion pass
    // at the end of the tick deletes it (test_dead_cell_deletion, deletion 6); this pass alone
    // does not.
    const evolab::NeuralAxon* other = population[0].findNeuralAxonById(twinId);
    REQUIRE(other != nullptr);
    CHECK(evolab::axonIsDangling(*other));
    CHECK(evolab::axonLiveEndNodeId(population[0], *other) == 0u);
    CHECK(evolab::stem::ledgerImbalancedNodes(population[0]) == 0);
    CHECK(evolab::stem::ledgerImbalancedNodes(after) == 0);
    CHECK(storeBefore + structureBefore ==
          totalStore(population) + totalStructure(population) +
              (totalHeat(population) - heatBefore) +
              (totalReleasedToField(population) - releasedBefore));
  }

  SECTION("a capped twin listed first: the graft takes the open twin, and the capped one stays") {
    // Constructed state (identity check): a capped C -> P axon listed ahead of its open twin. By
    // end cells the first match is the capped twin, so the graft used to be refused, and the
    // erase by end cells used to remove both.
    evolab::Organism donor = makeCamperAtOrigin(1, kEndowment);
    for (evolab::SkeletonNode& node : donor.nodes) {
      if (node.id != evolab::kCampPerceptorId) {
        node.worldX = 50.0f;
        node.worldZ = 50.0f;
      }
    }
    const evolab::NeuralAxon* capped =
        donor.findNeuralAxon(evolab::kCampComputerId, evolab::kCampPerceptorId);
    REQUIRE(capped != nullptr);
    const std::uint32_t cappedId = capped->id;
    evolab::NeuralAxon open = *capped;
    open.uncappedNodeId = evolab::kCampPerceptorId;
    const std::uint32_t openId = donor.addNeuralAxon(open).id;
    REQUIRE(evolab::countDanglingAxons(donor) == 1);

    // The recipient is listed first, so it is the nearest toucher (ties go to the earlier).
    std::vector<evolab::Organism> population{makeToucherAtOrigin(2, kEndowment, 0.785398f), donor};
    const std::size_t recipientNodes = population[0].nodes.size();
    engine::core::random::WorldRandom random(42);
    random.beginTick(1);
    evolab::HgtDockPassOptions options;
    options.dockRateOverride = 1.0f;
    evolab::EnergonField field(42);
    evolab::tickHgtDockPass(population, field, 1.0f, evolab::kEntropyRate, random, options);
    const evolab::Organism& recipientAfter = population[0];
    const evolab::Organism& donorAfter = population[1];
    REQUIRE(recipientAfter.nodes.size() == recipientNodes + 1);
    CHECK(liveCount(recipientAfter, NeuronType::Computer) == 2);
    CHECK(donorAfter.findNeuralAxonById(openId) == nullptr);  // the open twin became the join
    const evolab::NeuralAxon* stays = donorAfter.findNeuralAxonById(cappedId);
    REQUIRE(stays != nullptr);  // the capped twin is not erased with it
    // Its computer end left, so by the ordinary death rule it is now an open end on P.
    CHECK(evolab::axonIsDangling(*stays));
    CHECK(stays->uncappedNodeId == evolab::kCampComputerId);
    CHECK(donorAfter.alive);
    CHECK(evolab::stem::ledgerImbalancedNodes(donorAfter) == 0);
    CHECK(evolab::stem::ledgerImbalancedNodes(recipientAfter) == 0);
  }
}
