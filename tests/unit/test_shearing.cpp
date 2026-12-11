// Shearing (D124, 2026-11-29, Paul): bones under tension break. On the bundle (D204,
// 2026-12-06, Paul: shear, as in shearing a sheep). Bones flex before they shear (D234,
// 2026-12-10, Paul: a yield strain and load sharing).
//
// Every axon is a bone (D56), and the axons between one pair of cells are one bundle. Each tick,
// once every body has moved, every bundle stretched past kBoneYieldStrain (0.09) draws once and
// breaks with chance kEntropyRate x (strain - kBoneYieldStrain) / n, strain =
// max(0, length - mean rest) / mean rest (the mean that shapes the body), n its seated fibres, on
// a stream keyed by its pair of cells (D11, D105); a break takes one fibre, chosen uniformly on
// the same stream. A lone axon is a bundle of one. A bundle at or under its yield never breaks. A broken bone is a broken axon: it is detached from both cells and removed, nothing reconnects, and everything it
// holds goes into the water as energon (its content, none between phases, and its structure, as
// pellets, D110, D118); nothing drains back to a cell. A body left in pieces splits by D55's rule
// (disposeDeadTissuePass).

#include "engine/core/random/Random.hpp"
#include "sim/AxonBones.hpp"
#include "sim/BarrenWorld.hpp"
#include "sim/CampTopology.hpp"
#include "sim/CellConstants.hpp"
#include "sim/CellPopulation.hpp"
#include "sim/Chaos.hpp"
#include "sim/CollisionRules.hpp"
#include "sim/Energon.hpp"
#include "sim/Genome.hpp"
#include "sim/NeuralAxon.hpp"
#include "sim/OrganismKinematicBirth.hpp"
#include "sim/OrganismParthenogenesis.hpp"
#include "sim/SimConfig.hpp"
#include "sim/StemPhysics.hpp"
#include "sim/StemPhysicsConstants.hpp"
#include "sim/Tide.hpp"
#include "sim/WorldConstants.hpp"
#include "support/CleanTank.hpp"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <map>
#include <set>
#include <vector>

namespace {

constexpr float kCell = evolab::kWorldCellSize;
constexpr float kHeight = evolab::kTerrainHeightScale;
constexpr std::uint32_t P = evolab::kCampPerceptorId;
constexpr std::uint32_t M = evolab::kCampMouthId;
constexpr std::uint32_t C = evolab::kCampComputerId;
constexpr std::uint32_t A = evolab::kCampActuatorId;

evolab::EnergonConfig noSunfall() {
  evolab::EnergonConfig config;
  config.supply = 0.0f;
  return config;
}

float length(const evolab::Organism& o, const evolab::NeuralAxon& axon) {
  const evolab::SkeletonNode* s = o.findNode(axon.srcNodeId);
  const evolab::SkeletonNode* d = o.findNode(axon.dstNodeId);
  return std::hypot(d->worldX - s->worldX, d->worldZ - s->worldZ);
}

// The gen-0 kite as the clean room spawns it, after one body step.
evolab::Organism kiteAtRest() {
  evolab::testsupport::CleanTank tank;
  const std::uint32_t id =
      tank.seedGenome(evolab::gen0SpawnGenome(42, kCell, evolab::kEntropyRate), 42);
  REQUIRE(id != 0);
  evolab::Organism kite = *tank.population.findById(id);
  kite.updateKinematics(tank.world, kCell, kHeight);
  return kite;
}

// Every bone's rest length set to its length now: the pose is the body's rest pose, exactly.
void restAtPose(evolab::Organism& o) {
  for (evolab::NeuralAxon& axon : o.neuralAxons) {
    axon.boneRestLength = length(o, axon);
  }
}

evolab::NeuralAxon* firstAxon(evolab::Organism& o, std::uint32_t src, std::uint32_t dst) {
  for (evolab::NeuralAxon& axon : o.neuralAxons) {
    if (axon.srcNodeId == src && axon.dstNodeId == dst && axon.uncappedNodeId == 0) {
      return &axon;
    }
  }
  return nullptr;
}

bool hasAxon(const evolab::Organism& o, std::uint32_t id) {
  return o.findNeuralAxonById(id) != nullptr;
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

// What a cell holds and has booked.
std::vector<std::uint64_t> cellBooks(const evolab::SkeletonNode& n) {
  return {n.store.size(),      n.structuralMass,   n.ledgerIngested,   n.ledgerAxonIn,
          n.ledgerAxonOut,     n.ledgerSpent,      n.ledgerReleased,   n.ledgerBirthIn,
          n.ledgerBirthOut,    n.ledgerGraftIn,    n.ledgerGraftOut,   n.ledgerDiscarded,
          n.ledgerBuiltOut,    n.ledgerStructureIn, n.ledgerStructureOut, n.debtBytes};
}

}  // namespace

TEST_CASE("shear 1: a bone at rest never breaks, nor one shorter than its rest, nor a free stick",
          "[shear][part][gate1]") {
  evolab::Organism base = kiteAtRest();
  REQUIRE(base.neuralAxons.size() == 12);
  float solved = 0.0f;
  for (const evolab::NeuralAxon& axon : base.neuralAxons) {
    solved = std::max(solved, evolab::stem::axonBoneStrain(base, axon));
  }
  std::cout << "[shear 1] gen-0 kite after one body step: largest bone strain " << solved << '\n';

  SECTION("every bone at its rest length: strain 0, no break on any stream") {
    restAtPose(base);
    for (const evolab::NeuralAxon& axon : base.neuralAxons) {
      CHECK(evolab::stem::axonBoneStrain(base, axon) == 0.0f);
    }
    evolab::EnergonField field(1, noSunfall());
    int broken = 0;
    for (std::uint64_t trial = 0; trial < 20000; ++trial) {
      evolab::Organism o = base;
      broken += evolab::stem::shearBones(o, field, evolab::kEntropyRate,
                                         evolab::Rng(engine::core::random::derive(7, trial)))
                    .bonesBroken;
    }
    CHECK(broken == 0);
    CHECK(field.blobs().empty());
  }
  SECTION("a bone shorter than its rest (a contracting fibre) is under no tension") {
    restAtPose(base);
    for (evolab::NeuralAxon& axon : base.neuralAxons) {
      axon.boneRestLength *= 1.5f;  // every bone is now a third shorter than its rest
    }
    for (const evolab::NeuralAxon& axon : base.neuralAxons) {
      CHECK(evolab::stem::axonBoneStrain(base, axon) == 0.0f);
    }
    evolab::EnergonField field(1, noSunfall());
    int broken = 0;
    for (std::uint64_t trial = 0; trial < 20000; ++trial) {
      evolab::Organism o = base;
      broken += evolab::stem::shearBones(o, field, evolab::kEntropyRate,
                                         evolab::Rng(engine::core::random::derive(9, trial)))
                    .bonesBroken;
    }
    CHECK(broken == 0);
  }
  SECTION("twins with unequal rests, the pair at their mean: no tension, no break (D204)") {
    restAtPose(base);
    evolab::NeuralAxon* pc = firstAxon(base, P, C);
    evolab::NeuralAxon* cp = firstAxon(base, C, P);
    REQUIRE(pc != nullptr);
    REQUIRE(cp != nullptr);
    // The pair sits at its bundle's mean: the shorter fibre alone would be 2% stretched (D124
    // judged it so), the bundle is not.
    const float l = length(base, *pc);
    pc->boneRestLength = l * 0.98f;
    cp->boneRestLength = l * 1.02f;
    CHECK(evolab::stem::axonBoneStrain(base, *pc) == 0.0f);
    CHECK(evolab::stem::axonBoneStrain(base, *cp) == 0.0f);
    evolab::EnergonField field(1, noSunfall());
    int broken = 0;
    for (std::uint64_t trial = 0; trial < 20000; ++trial) {
      evolab::Organism o = base;
      broken += evolab::stem::shearBones(o, field, evolab::kEntropyRate,
                                         evolab::Rng(engine::core::random::derive(11, trial)))
                    .bonesBroken;
    }
    CHECK(broken == 0);
  }
  SECTION("D234: every bundle stretched up to its yield (0.05, and the yield itself) flexes and "
          "never breaks") {
    for (const float s : {0.05f, evolab::kBoneYieldStrain}) {
      evolab::Organism o0 = base;
      for (evolab::NeuralAxon& axon : o0.neuralAxons) {
        axon.boneRestLength = length(o0, axon) / (1.0f + s);
      }
      // Float rounding may leave a bundle a hair past the yield: lengthen its rests by one ulp at
      // a time until every bundle is at or under it (the edge itself is what is tested).
      for (int step = 0; step < 64; ++step) {
        bool over = false;
        for (evolab::NeuralAxon& axon : o0.neuralAxons) {
          if (evolab::stem::axonBoneStrain(o0, axon) > evolab::kBoneYieldStrain) {
            axon.boneRestLength = std::nextafter(axon.boneRestLength, 1.0e9f);
            over = true;
          }
        }
        if (!over) {
          break;
        }
      }
      float largest = 0.0f;
      for (const evolab::NeuralAxon& axon : o0.neuralAxons) {
        const float strain = evolab::stem::axonBoneStrain(o0, axon);
        REQUIRE(strain <= evolab::kBoneYieldStrain);
        CHECK(strain > s - 1.0e-5f);  // stretched by s (to float precision), not relaxed
        largest = std::max(largest, strain);
      }
      evolab::EnergonField field(1, noSunfall());
      int broken = 0;
      // Many ticks: the same body drawn on 20,000 tick streams (each bundle on its own key).
      for (std::uint64_t tick = 0; tick < 20000; ++tick) {
        evolab::Organism o = o0;
        broken += evolab::stem::shearBones(o, field, evolab::kEntropyRate,
                                           evolab::Rng(engine::core::random::derive(13, tick)))
                      .bonesBroken;
      }
      std::cout << "[shear 1] every bundle at strain " << largest << " (yield "
                << evolab::kBoneYieldStrain << "): " << broken << " breaks in 20000 ticks\n";
      CHECK(broken == 0);
      CHECK(field.blobs().empty());
    }
  }
  SECTION("a free stick (no cell at its tip) is held at its rest length: strain 0") {
    evolab::NeuralAxon* ma = firstAxon(base, M, A);
    REQUIRE(ma != nullptr);
    ma->dstNodeId = 999;  // no such cell: the open end is a free tip
    ma->uncappedNodeId = 999;
    CHECK(evolab::axonHasFreeTip(base, *ma));
    CHECK(evolab::stem::axonBoneStrain(base, *ma) == 0.0f);
  }
}

TEST_CASE("shear 2: a bundle of n fibres stretched by s breaks at rate kEntropyRate x (s - yield) / n, "
          "one fibre a break, on its own stream",
          "[shear][part][gate1]") {
  evolab::Organism base = kiteAtRest();
  restAtPose(base);
  for (evolab::NeuralAxon& axon : base.neuralAxons) {
    axon.structuralMass = 0;  // nothing to release: the rate only
  }
  const evolab::NeuralAxon* pc = firstAxon(base, P, C);
  const evolab::NeuralAxon* cp = firstAxon(base, C, P);
  REQUIRE(pc != nullptr);
  REQUIRE(cp != nullptr);
  const std::uint32_t fibreA = pc->id;
  const std::uint32_t fibreB = cp->id;
  constexpr int kTrials = 20000;
  // The P-C bundle of two fibres, and the same pair with one fibre (a lone axon). One draw per
  // bundle, its chance divided among its seated fibres (D234: the thick bundle shares the load and
  // breaks half as often as the thin one at the same strain). Strains past the yield only (at or
  // under it: shear 1).
  for (const bool lone : {false, true}) {
    for (const float s : {0.5f, 2.0f, 5.0f}) {
      evolab::Organism stretched = base;
      if (lone) {
        stretched.neuralAxons.erase(
            std::remove_if(stretched.neuralAxons.begin(), stretched.neuralAxons.end(),
                           [&](const evolab::NeuralAxon& a) { return a.id == fibreB; }),
            stretched.neuralAxons.end());
        stretched.kinematicsSkeletonScratchValid_ = false;
      }
      for (const std::uint32_t id : {fibreA, fibreB}) {
        if (evolab::NeuralAxon* axon = stretched.findNeuralAxonById(id)) {
          axon->boneRestLength = length(stretched, *axon) / (1.0f + s);
        }
      }
      const float strain =
          evolab::stem::axonBoneStrain(stretched, *stretched.findNeuralAxonById(fibreA));
      REQUIRE(std::abs(strain - s) < 1.0e-5f * (1.0f + s));
      evolab::EnergonField field(1, noSunfall());
      int bundleBroken = 0;
      int brokeA = 0;
      int bothBroken = 0;
      int othersBroken = 0;
      int reversedDisagree = 0;
      for (int trial = 0; trial < kTrials; ++trial) {
        const evolab::Rng stream(
            engine::core::random::derive(1234, static_cast<std::uint64_t>(trial)));
        evolab::Organism o = stretched;
        const evolab::stem::ShearReport r =
            evolab::stem::shearBones(o, field, evolab::kEntropyRate, stream);
        const bool goneA = !hasAxon(o, fibreA);
        const bool goneB = !lone && !hasAxon(o, fibreB);
        const int gone = (goneA ? 1 : 0) + (goneB ? 1 : 0);
        bundleBroken += gone > 0 ? 1 : 0;
        brokeA += goneA ? 1 : 0;
        bothBroken += gone == 2 ? 1 : 0;
        othersBroken += r.bonesBroken - gone;
        // Order-independent (D105): the same draws whatever the order of the body's axon list.
        if (trial < 2000) {
          evolab::Organism reversed = stretched;
          std::reverse(reversed.neuralAxons.begin(), reversed.neuralAxons.end());
          evolab::stem::shearBones(reversed, field, evolab::kEntropyRate, stream);
          reversedDisagree += (!hasAxon(reversed, fibreA)) != goneA ? 1 : 0;
          if (!lone) {
            reversedDisagree += (!hasAxon(reversed, fibreB)) != goneB ? 1 : 0;
          }
        }
      }
      const double fibres = lone ? 1.0 : 2.0;
      const double p = static_cast<double>(evolab::kEntropyRate) *
                       (static_cast<double>(strain) - static_cast<double>(evolab::kBoneYieldStrain)) /
                       fibres;
      REQUIRE(p > 0.0);
      const double mean = p * kTrials;
      const double sd = std::sqrt(kTrials * p * (1.0 - p));
      std::cout << "[shear 2] " << (lone ? "lone axon" : "bundle of 2") << " s=" << s << ": "
                << bundleBroken << " of " << kTrials << " broke (expected " << mean << " +- "
                << sd << "); fibre A " << brokeA << "; others " << othersBroken << '\n';
      CHECK(std::abs(static_cast<double>(bundleBroken) - mean) < 4.0 * sd);
      CHECK(bothBroken == 0);  // one fibre a break
      CHECK(othersBroken == 0);
      CHECK(reversedDisagree == 0);
      if (lone) {
        CHECK(brokeA == bundleBroken);
      } else if (bundleBroken > 0) {
        // The fibre is chosen uniformly: about half of the breaks take each.
        const double half = 0.5 * bundleBroken;
        CHECK(std::abs(static_cast<double>(brokeA) - half) < 4.0 * std::sqrt(0.25 * bundleBroken));
      }
    }
  }
}

TEST_CASE("shear 3: a broken axon releases exactly its content plus structure into the water, "
          "as pellets where the bone was, and nothing to its cells",
          "[shear][ledger][part][gate1]") {
  evolab::Organism kite = kiteAtRest();
  evolab::NeuralAxon* ma = firstAxon(kite, M, A);
  REQUIRE(ma != nullptr);
  const std::uint32_t id = ma->id;
  constexpr std::uint32_t kStructure = 500;
  kite.ledgerEndowment += kStructure - ma->structuralMass;
  ma->structuralMass = kStructure;
  ma->upkeepDebtBytes = 3;
  // Strained past yield + 1 / kEntropyRate: it breaks on every stream. D204: a break takes one fibre of
  // the bundle, chosen uniformly, so the twin (A->M) is taken out first and M->A is a bundle of one
  // (a lone axon: D124's rule); which fibre a bundle loses is shear 2's.
  ma->boneRestLength = length(kite, *ma) / 40.0f;
  {
    const evolab::NeuralAxon* am = firstAxon(kite, A, M);
    REQUIRE(am != nullptr);
    const std::uint32_t twin = am->id;
    kite.ledgerEndowment -= am->structuralMass;  // its structure leaves the books with it
    kite.neuralAxons.erase(
        std::remove_if(kite.neuralAxons.begin(), kite.neuralAxons.end(),
                       [&](const evolab::NeuralAxon& a) { return a.id == twin; }),
        kite.neuralAxons.end());
    kite.kinematicsSkeletonScratchValid_ = false;
    ma = kite.findNeuralAxonById(id);
  }
  // A bundle of one (D234: chance kEntropyRate x (strain - yield) / 1).
  REQUIRE(evolab::kEntropyRate *
              (evolab::stem::axonBoneStrain(kite, *ma) - evolab::kBoneYieldStrain) >=
          1.0f);

  std::map<std::uint32_t, std::vector<std::uint64_t>> books;
  for (const evolab::SkeletonNode& n : kite.nodes) {
    books[n.id] = cellBooks(n);
  }
  const std::int64_t driftBefore = evolab::stem::organismLedgerDrift(kite);
  const std::int64_t energyBefore = evolab::stem::organismEnergy(kite);
  const std::uint64_t entropyBefore = kite.ledgerEntropy;
  const std::uint64_t toFieldBefore = kite.ledgerReleasedToField;
  const std::size_t axonsBefore = kite.neuralAxons.size();
  const evolab::SkeletonNode mouth = *kite.findNode(M);

  evolab::EnergonField field(1, noSunfall());
  const evolab::stem::ShearReport report =
      evolab::stem::shearBones(kite, field, evolab::kEntropyRate, evolab::Rng(77));
  CHECK(report.bonesBroken == 1);
  CHECK(report.structureReleased == kStructure);
  CHECK_FALSE(hasAxon(kite, id));
  CHECK(kite.neuralAxons.size() == axonsBefore - 1);
  // Nothing reconnects; nothing goes to a cell.
  for (const evolab::SkeletonNode& n : kite.nodes) {
    CHECK(cellBooks(n) == books[n.id]);
  }
  CHECK(evolab::stem::ledgerImbalancedNodes(kite) == 0);
  // All of it is in the water or heat: content (none) plus structure.
  const std::uint64_t heat = kite.ledgerEntropy - entropyBefore;
  const std::uint64_t toField = kite.ledgerReleasedToField - toFieldBefore;
  CHECK(heat + toField == kStructure);
  CHECK(evolab::stem::organismEnergy(kite) == energyBefore);
  CHECK(evolab::stem::organismLedgerDrift(kite) == driftBefore);
  // D124: everything goes into the water (fx 2026-11-30: was less the entropy rate, as a death's
  // structure, then the packing remainder). Its value is the one release rule's
  // (stem::unitsToFieldValue): units x kStorageUnitFieldValue, stochastically rounded.
  CHECK(heat == 0u);
  CHECK(toField == kStructure);
  const std::uint64_t value = fieldValue(field);
  const double exact = static_cast<double>(kStructure) * evolab::kStorageUnitFieldValue;
  CHECK(static_cast<double>(value) >= std::floor(exact));
  CHECK(static_cast<double>(value) <= std::ceil(exact));
  // As pellets (D110, D118): each one byte pitch long, the first from the mouth's surface along
  // the bone toward the actuator.
  REQUIRE_FALSE(field.blobs().empty());
  const float pitch = kCell * evolab::kEnergonSegmentUnitFactor;
  for (const evolab::EnergonBlob& blob : field.blobs()) {
    CHECK(std::abs(std::hypot(blob.headX - blob.tailX, blob.headZ - blob.tailZ) - pitch) < 1.0e-4f);
  }
  const evolab::EnergonBlob& first = field.blobs().front();
  CHECK(std::abs(std::hypot(first.tailX - mouth.worldX, first.tailZ - mouth.worldZ) -
                 evolab::cellColliderRadius(kCell)) < 1.0e-4f);
  std::cout << "[shear 3] structure " << kStructure << ": to the water " << toField << " units ("
            << value << " byte value, " << field.blobs().size() << " pellets), heat " << heat
            << '\n';
}

TEST_CASE("shear 4: a body whose only link breaks splits where it was",
          "[shear][split][part][gate1]") {
  evolab::BarrenWorld world(42, 128, evolab::makeTideFromConfig(evolab::SimConfig{}));
  evolab::EnergonField field(42, noSunfall());
  // A chain camper M-P-C-A (one axon each way per link): the P-C link alone joins M-P to C-A.
  evolab::Organism body = evolab::makeCamperOrganism(1, 0.0f, 0.0f, 1.0f, 100000, 0,
                                                     evolab::nominalBoneLength(kCell), 0.0f);
  body.alive = true;
  evolab::Rng spawn(5);
  body.finalizeSpawn(evolab::kEntropyRate, spawn);
  evolab::initializeArticulatedSpawnPose(body, world, kCell, kHeight, 0.0f);
  const auto order = [](std::uint32_t n) { return n == M ? 0 : n == P ? 1 : n == C ? 2 : 3; };
  body.neuralAxons.erase(std::remove_if(body.neuralAxons.begin(), body.neuralAxons.end(),
                                        [&](const evolab::NeuralAxon& axon) {
                                          return std::abs(order(axon.srcNodeId) -
                                                          order(axon.dstNodeId)) != 1;
                                        }),
                         body.neuralAxons.end());
  body.kinematicsSkeletonScratchValid_ = false;
  REQUIRE(body.neuralAxons.size() == 6);
  std::set<std::uint32_t> link;
  for (evolab::NeuralAxon& axon : body.neuralAxons) {
    if (order(axon.srcNodeId) + order(axon.dstNodeId) == 3) {  // P-C, either way
      axon.boneRestLength = length(body, axon) / 100.0f;     // certain to break
      link.insert(axon.id);
    }
  }
  REQUIRE(link.size() == 2);
  REQUIRE(evolab::kEntropyRate *
              (evolab::stem::axonBoneStrain(body, *body.findNeuralAxonById(*link.begin())) -
               evolab::kBoneYieldStrain) / 2.0f >=
          1.0f);
  std::vector<evolab::Organism> population{body};
  const std::int64_t energyBefore = populationEnergy(population);
  std::map<std::uint32_t, std::pair<float, float>> pose;
  for (const evolab::SkeletonNode& n : population.front().nodes) {
    pose[n.id] = {n.worldX, n.worldZ};
  }

  // D204: the link is one bundle of two fibres; it draws once a tick and a break takes one fibre,
  // so it takes two ticks (two draws) to part. Strain 99: certain for the bundle of two
  // (0.03 x 98.91 / 2 > 1, D234) and for the bundle of one the second draw sees.
  const evolab::stem::ShearReport first =
      evolab::stem::shearBones(population.front(), field, evolab::kEntropyRate, evolab::Rng(3));
  CHECK(first.bonesBroken == 1);
  const evolab::stem::ShearReport second =
      evolab::stem::shearBones(population.front(), field, evolab::kEntropyRate, evolab::Rng(4));
  CHECK(second.bonesBroken == 1);
  for (const std::uint32_t id : link) {
    CHECK_FALSE(hasAxon(population.front(), id));
  }
  std::uint32_t nextId = 100;
  const evolab::TissueDisposalPassReport report =
      evolab::disposeDeadTissuePass(population, field, world, kCell, kHeight, 1, nextId);
  CHECK(report.piecesSplit == 1);
  CHECK(report.cellsRemoved == 0);
  REQUIRE(population.size() == 2);
  const evolab::Organism& head = population[0];
  const evolab::Organism& tail = population[1];
  // Any split ends the old organism (D129, 2026-11-29; was: the root's piece kept id 1).
  CHECK(head.id != 1u);
  CHECK(tail.id != 1u);
  CHECK(head.id != tail.id);
  CHECK(head.parentOrganismId == 1u);
  CHECK(tail.parentOrganismId == 1u);
  CHECK(head.alive);
  CHECK(tail.alive);
  REQUIRE(head.nodes.size() == 2);
  REQUIRE(tail.nodes.size() == 2);
  CHECK(head.findNode(M) != nullptr);
  CHECK(head.findNode(P) != nullptr);
  CHECK(tail.findNode(C) != nullptr);
  CHECK(tail.findNode(A) != nullptr);
  // No open end is left: the broken axons are gone, not dangling.
  for (const evolab::Organism& o : population) {
    CHECK(o.neuralAxons.size() == 2);
    for (const evolab::NeuralAxon& axon : o.neuralAxons) {
      CHECK(axon.uncappedNodeId == 0);
    }
    CHECK(evolab::stem::ledgerImbalancedNodes(o) == 0);
  }
  // Where they were, and no energy made or lost.
  float moved = 0.0f;
  for (const evolab::Organism& o : population) {
    for (const evolab::SkeletonNode& n : o.nodes) {
      moved = std::max(moved, std::hypot(n.worldX - pose[n.id].first, n.worldZ - pose[n.id].second));
    }
  }
  CHECK(moved == 0.0f);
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
}

TEST_CASE("shear 5: with every bundle stretched, some under and some past the yield, the breaks do "
          "not depend on the order of the body's axon list (D105, D234)",
          "[shear][part][gate1]") {
  evolab::Organism base = kiteAtRest();
  restAtPose(base);
  for (evolab::NeuralAxon& axon : base.neuralAxons) {
    axon.structuralMass = 0;  // the draws only
  }
  // Each of the kite's six bundles at its own strain: two flex (under the yield), four are past
  // it; one of those loses a fibre first, so it is a bundle of one.
  const std::vector<std::pair<std::pair<std::uint32_t, std::uint32_t>, float>> strains = {
      {{M, A}, 0.04f}, {{P, C}, 0.09f}, {{M, P}, 0.6f},
      {{M, C}, 1.5f},  {{A, P}, 3.0f},  {{A, C}, 6.0f}};
  for (const auto& [pair, s] : strains) {
    for (evolab::NeuralAxon& axon : base.neuralAxons) {
      if ((axon.srcNodeId == pair.first && axon.dstNodeId == pair.second) ||
          (axon.srcNodeId == pair.second && axon.dstNodeId == pair.first)) {
        axon.boneRestLength = length(base, axon) / (1.0f + s) * 1.000001f;
      }
    }
  }
  {
    const evolab::NeuralAxon* ca = firstAxon(base, C, A);
    REQUIRE(ca != nullptr);
    const std::uint32_t gone = ca->id;
    base.neuralAxons.erase(
        std::remove_if(base.neuralAxons.begin(), base.neuralAxons.end(),
                       [&](const evolab::NeuralAxon& a) { return a.id == gone; }),
        base.neuralAxons.end());
    base.kinematicsSkeletonScratchValid_ = false;
  }
  REQUIRE(base.neuralAxons.size() == 11);
  std::set<std::uint32_t> flexing;
  for (const evolab::NeuralAxon& axon : base.neuralAxons) {
    if (evolab::stem::axonBoneStrain(base, axon) <= evolab::kBoneYieldStrain) {
      flexing.insert(axon.id);
    }
  }
  REQUIRE(flexing.size() == 4);  // M-A and P-C, both fibres each

  evolab::EnergonField field(1, noSunfall());
  int disagree = 0;
  int breaks = 0;
  int flexBroken = 0;
  for (std::uint64_t trial = 0; trial < 5000; ++trial) {
    const evolab::Rng stream(engine::core::random::derive(4321, trial));
    std::set<std::uint32_t> lost[3];
    for (int order = 0; order < 3; ++order) {
      evolab::Organism o = base;
      if (order == 1) {
        std::reverse(o.neuralAxons.begin(), o.neuralAxons.end());
      } else if (order == 2) {
        std::rotate(o.neuralAxons.begin(), o.neuralAxons.begin() + 5, o.neuralAxons.end());
      }
      evolab::stem::shearBones(o, field, evolab::kEntropyRate, stream);
      for (const evolab::NeuralAxon& axon : base.neuralAxons) {
        if (!hasAxon(o, axon.id)) {
          lost[order].insert(axon.id);
        }
      }
    }
    disagree += (lost[1] != lost[0] ? 1 : 0) + (lost[2] != lost[0] ? 1 : 0);
    breaks += static_cast<int>(lost[0].size());
    for (const std::uint32_t id : lost[0]) {
      flexBroken += flexing.count(id) > 0 ? 1 : 0;
    }
  }
  std::cout << "[shear 5] 5000 ticks, three list orders: " << breaks << " breaks, " << disagree
            << " disagreements, " << flexBroken << " under the yield\n";
  CHECK(breaks > 0);
  CHECK(disagree == 0);
  CHECK(flexBroken == 0);
}
