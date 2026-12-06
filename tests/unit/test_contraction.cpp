// Contraction (2026-11-28; D77, D60's kept parts, D52, D80, D90; sim/Contraction.hpp) and the
// within-body order law (D105).
//
// A fibre's drive is the bytes it carried in the push over its bandwidth then; its contraction
// is kContractionMax x the normalised sigmoid of the drive; a bundle averages its fibres; a
// non-muscle bone never contracts; the bone's target is rest x (1 - contraction), with no floor,
// held by the body's bone solve, where excluded volume has the last word (D109): a bone asking to
// press its cells into each other ends at their contact, strained. Contraction is free (its price is the hop loss on the flow). The
// joint-bending muscle is retired.

#include "engine/core/kinematics/KinematicSkeleton.hpp"

#include "sim/BarrenWorld.hpp"
#include "sim/Capacities.hpp"
#include "sim/CampTopology.hpp"
#include "sim/CellConstants.hpp"
#include "sim/CellPopulation.hpp"
#include "sim/Contraction.hpp"
#include "sim/Genome.hpp"
#include "sim/NeuronSignal.hpp"
#include "sim/Organism.hpp"
#include "sim/ShoreBoundary.hpp"
#include "sim/StemPhysics.hpp"
#include "sim/WorldConstants.hpp"
#include "support/CleanTank.hpp"
#include "support/WorldStateHash.hpp"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <map>
#include <string>
#include <vector>

namespace {

namespace kin = engine::core::kinematics;
using evolab::Organism;
constexpr float kCell = evolab::kWorldCellSize;
constexpr float kHeight = evolab::kTerrainHeightScale;
constexpr std::uint32_t M = evolab::kCampMouthId;
constexpr std::uint32_t A = evolab::kCampActuatorId;
constexpr std::uint32_t P = evolab::kCampPerceptorId;
constexpr std::uint32_t C = evolab::kCampComputerId;

const evolab::SkeletonLink& pairOf(const Organism& o, std::uint32_t a, std::uint32_t b) {
  for (const evolab::SkeletonLink& link : o.bonePairs()) {
    if ((link.parentNodeId == a && link.childNodeId == b) ||
        (link.parentNodeId == b && link.childNodeId == a)) {
      return link;
    }
  }
  FAIL("no bone pair " << a << "-" << b);
  return o.bonePairs().front();
}

float target(const Organism& o, std::uint32_t a, std::uint32_t b) {
  return evolab::bondTargetLength(o, a, b, pairOf(o, a, b).restLength);
}

float dist(const Organism& o, std::uint32_t a, std::uint32_t b) {
  const evolab::SkeletonNode* x = o.findNode(a);
  const evolab::SkeletonNode* y = o.findNode(b);
  return std::hypot(x->worldX - y->worldX, x->worldZ - y->worldZ);
}

// The flow the push would have recorded on every fibre of pair a-b.
void setPairFlow(Organism& o, std::uint32_t a, std::uint32_t b, std::uint32_t carried,
                 std::uint32_t bandwidth) {
  for (evolab::NeuralAxon& axon : o.neuralAxons) {
    if ((axon.srcNodeId == a && axon.dstNodeId == b) ||
        (axon.srcNodeId == b && axon.dstNodeId == a)) {
      axon.lastCarriedBytes = carried;
      axon.lastBandwidthBytes = bandwidth;
    }
  }
}

void clearFlows(Organism& o) {
  for (evolab::NeuralAxon& axon : o.neuralAxons) {
    axon.lastCarriedBytes = 0;
    axon.lastBandwidthBytes = 0;
  }
}

// The heading of the body's long axis (mouth -> actuator), world yaw convention (sin, cos).
float axisYaw(const Organism& o) {
  const evolab::SkeletonNode* m = o.findNode(M);
  const evolab::SkeletonNode* a = o.findNode(A);
  return std::atan2(a->worldX - m->worldX, a->worldZ - m->worldZ);
}

float wrap(float a) {
  while (a > 3.14159265f) a -= 6.2831853f;
  while (a < -3.14159265f) a += 6.2831853f;
  return a;
}

struct KiteTank {
  evolab::testsupport::CleanTank tank;
  std::uint32_t id = 0;
  KiteTank() {
    id = tank.seedGenome(evolab::gen0SpawnGenome(42, kCell, evolab::kEntropyRate), 42);
    REQUIRE(id != 0);
  }
  Organism& kite() { return *tank.population.findByLineage(id); }
};

// A body compared cell by cell and axon by axon by id, whatever the order of its lists.
struct BodyById {
  std::map<std::uint32_t, std::uint64_t> nodes;
  std::map<std::uint32_t, std::uint64_t> axons;
  std::uint64_t body = 0;
  bool operator==(const BodyById&) const = default;
};

BodyById bodyById(const Organism& o) {
  namespace ts = evolab::testsupport;
  BodyById out;
  for (const evolab::SkeletonNode& n : o.nodes) {
    ts::StateHasher h;
    ts::hashNode(h, n);
    out.nodes[n.id] = h.digest();
  }
  for (const evolab::NeuralAxon& a : o.neuralAxons) {
    ts::StateHasher h;
    ts::hashAxon(h, a);
    out.axons[a.id] = h.digest();
  }
  ts::StateHasher h;
  h.value(o.rootNodeId);
  h.f(o.heading);
  h.value(o.ledgerEntropy);
  h.value(o.ledgerReleasedToField);
  h.f(o.bodyDynamics.rootWorldYaw);
  h.f(o.bodyDynamics.rootYawRate);
  h.f(o.bodyDynamics.rootVelX);
  h.f(o.bodyDynamics.rootVelZ);
  for (float d : o.bodyDynamics.jointYawDelta) {
    h.f(d);
  }
  out.body = h.digest();
  return out;
}

// What differs between two bodies compared by id (for the failure message).
std::string bodyDiff(const BodyById& a, const BodyById& b) {
  std::string out;
  for (const auto& [id, h] : a.nodes) {
    if (!b.nodes.count(id) || b.nodes.at(id) != h) {
      out += " cell " + std::to_string(id);
    }
  }
  for (const auto& [id, h] : a.axons) {
    if (!b.axons.count(id) || b.axons.at(id) != h) {
      out += " axon " + std::to_string(id);
    }
  }
  if (a.body != b.body) {
    out += " body";
  }
  return out.empty() ? " none" : out;
}

void reverseBodyLists(Organism& o) {
  std::reverse(o.nodes.begin(), o.nodes.end());
  std::reverse(o.neuralAxons.begin(), o.neuralAxons.end());
}

// What one cell holds and has booked (the body step must move none of it).
std::vector<std::uint64_t> ledgers(const Organism& o) {
  std::vector<std::uint64_t> out;
  for (const evolab::SkeletonNode& n : o.nodes) {
    out.push_back(n.id);
    out.push_back(n.store.size());
    out.push_back(n.ledgerAxonIn);
    out.push_back(n.ledgerAxonOut);
    out.push_back(n.conveyInBytesTotal);
  }
  out.push_back(static_cast<std::uint64_t>(o.ledgerEntropy));
  out.push_back(static_cast<std::uint64_t>(o.ledgerReleasedToField));
  out.push_back(static_cast<std::uint64_t>(o.ledgerFromField));
  return out;
}

}  // namespace

TEST_CASE("contraction 1: the fibre's drive is its flow over its bandwidth; zero flow gives zero, "
          "full bandwidth one third, drive 0.5 the sigmoid's centre",
          "[contraction][part][gate1]") {
  CHECK(evolab::contractionOfDrive(0.0f) == 0.0f);
  CHECK(evolab::contractionOfDrive(1.0f) == Catch::Approx(1.0f / 3.0f).margin(1.0e-6f));
  CHECK(evolab::kContractionMax == 1.0f / 3.0f);
  // The centre: the normalised logistic is point-symmetric about drive 0.5, so the centre maps to
  // half the range, i.e. half the maximum contraction.
  CHECK(evolab::contractionOfDrive(evolab::kContractionSigmoidCentre) ==
        Catch::Approx(0.5f * evolab::kContractionMax).margin(1.0e-6f));
  // The form, computed here independently in double: (L(d) - L(0)) / (L(1) - L(0)) x max.
  const auto logistic = [](double d) {
    return 1.0 / (1.0 + std::exp(-10.0 * (d - 0.5)));
  };
  float previous = -1.0f;
  for (int i = 0; i <= 100; ++i) {
    const double d = i / 100.0;
    const double expected =
        (1.0 / 3.0) * (logistic(d) - logistic(0.0)) / (logistic(1.0) - logistic(0.0));
    const float got = evolab::contractionOfDrive(static_cast<float>(d));
    INFO("drive " << d);
    CHECK(got == Catch::Approx(expected).margin(2.0e-6));
    CHECK(got >= previous);  // monotone: no snapping, no plateau below the maximum
    previous = got;
  }
  // Clamped outside [0, 1] (a fibre carries at most its bandwidth).
  CHECK(evolab::contractionOfDrive(-1.0f) == 0.0f);
  CHECK(evolab::contractionOfDrive(2.0f) == evolab::contractionOfDrive(1.0f));

  evolab::NeuralAxon fibre;
  fibre.boneMuscle = true;
  CHECK(evolab::fibreDrive(fibre) == 0.0f);
  CHECK(evolab::fibreContraction(fibre) == 0.0f);
  fibre.lastBandwidthBytes = 40;
  fibre.lastCarriedBytes = 10;
  CHECK(evolab::fibreDrive(fibre) == Catch::Approx(0.25f));
  CHECK(evolab::fibreContraction(fibre) == evolab::contractionOfDrive(0.25f));
  fibre.lastCarriedBytes = 40;
  CHECK(evolab::fibreContraction(fibre) == evolab::contractionOfDrive(1.0f));
  fibre.boneMuscle = false;
  CHECK(evolab::fibreContraction(fibre) == 0.0f);
}

TEST_CASE("contraction 2: a bone's target is rest x (1 - contraction); a bundle averages its "
          "fibres; a non-muscle bone never contracts",
          "[contraction][part][gate1]") {
  KiteTank k;
  Organism& kite = k.kite();
  // D90: every kite bone is a muscle.
  for (const evolab::NeuralAxon& axon : kite.neuralAxons) {
    REQUIRE(axon.boneMuscle);
  }
  REQUIRE(kite.bonePairs().size() == 6);
  SECTION("zero flow: every bone exactly at its rest length") {
    clearFlows(kite);
    for (const evolab::SkeletonLink& link : kite.bonePairs()) {
      CHECK(target(kite, link.parentNodeId, link.childNodeId) == link.restLength);
    }
  }
  SECTION("full bandwidth on both fibres of a long bone: one third shorter") {
    // Two cells three diameters apart (a bone with room to shorten by a third).
    Organism pair;
    pair.alive = true;
    for (std::uint32_t id : {1u, 2u}) {
      evolab::SkeletonNode node;
      node.id = id;
      node.alive = true;
      node.worldX = id == 1 ? 0.0f : 3.0f * kCell;
      pair.nodes.push_back(node);
    }
    for (const auto& [src, dst] : {std::pair{1u, 2u}, std::pair{2u, 1u}}) {
      evolab::NeuralAxon fibre = evolab::makeDevelopmentalAxon(src, dst);
      fibre.boneMuscle = true;
      fibre.boneRestLength = 3.0f * kCell;
      fibre.lastCarriedBytes = 64;
      fibre.lastBandwidthBytes = 64;
      pair.addNeuralAxon(fibre);
    }
    CHECK(evolab::bondTargetLength(pair, 1, 2, 3.0f * kCell) ==
          Catch::Approx(2.0f * kCell).margin(1.0e-5f));
  }
  SECTION("full bandwidth on the kite's M-A diagonal: the full third is asked for, below its "
          "cells' contact; the body step never presses them inside it (D109)") {
    clearFlows(kite);
    setPairFlow(kite, M, A, 64, 64);
    const float rest = pairOf(kite, M, A).restLength;
    REQUIRE(rest * (2.0f / 3.0f) < kCell);  // a third would press M into A
    // No floor: the target is the full shortening, below contact.
    CHECK(target(kite, M, A) == Catch::Approx(rest * (2.0f / 3.0f)).margin(1.0e-5f));
    CHECK(target(kite, P, C) == pairOf(kite, P, C).restLength);  // the others untouched
    CHECK(target(kite, M, P) == pairOf(kite, M, P).restLength);
    // The excluded volume wins over the bone: M and A never overlap (D47). The held frame (the
    // P-C antagonist) stops the diagonal before contact (about 1.36).
    float closest = 1.0e9f;
    for (int t = 0; t < 30; ++t) {
      kite.updateKinematics(k.tank.world, kCell, kHeight);
      closest = std::min(closest, dist(kite, M, A));
    }
    CHECK(closest >= kCell - 1.0e-4f);
    CHECK(dist(kite, M, A) < rest - 0.25f * (rest - kCell));
  }
  SECTION("drive 0.5 on both fibres: the centre, one sixth shorter") {
    clearFlows(kite);
    setPairFlow(kite, M, A, 32, 64);
    CHECK(target(kite, M, A) ==
          Catch::Approx(pairOf(kite, M, A).restLength * (5.0f / 6.0f)).margin(1.0e-5f));
  }
  SECTION("a side asks for its full shortening; the body step ends it at its cells' contact") {
    clearFlows(kite);
    setPairFlow(kite, M, P, 32, 64);
    const float rest = pairOf(kite, M, P).restLength;
    REQUIRE(rest * (5.0f / 6.0f) < kCell);  // a sixth would press M into P
    CHECK(target(kite, M, P) == Catch::Approx(rest * (5.0f / 6.0f)).margin(1.0e-5f));
    float closest = 1.0e9f;
    for (int t = 0; t < 30; ++t) {
      kite.updateKinematics(k.tank.world, kCell, kHeight);
      closest = std::min(closest, dist(kite, M, P));
    }
    CHECK(closest >= kCell - 1.0e-4f);  // excluded volume wins (D47, D109): never inside contact
    // Most of the way to contact (the held frame takes the rest), strained against its target.
    CHECK(dist(kite, M, P) < rest - 0.75f * (rest - kCell));
  }
  SECTION("a bundle averages its fibres: one at full flow, its twin idle, half the shortening") {
    clearFlows(kite);
    int set = 0;
    for (evolab::NeuralAxon& axon : kite.neuralAxons) {
      if (axon.srcNodeId == M && axon.dstNodeId == A) {
        axon.lastCarriedBytes = 64;
        axon.lastBandwidthBytes = 64;
        ++set;
      }
    }
    REQUIRE(set == 1);
    CHECK(target(kite, M, A) ==
          Catch::Approx(pairOf(kite, M, A).restLength * (1.0f - 1.0f / 6.0f)).margin(1.0e-5f));
    // A third fibre on the pair (a twin, idle) dilutes the bundle to a third of the shortening.
    evolab::NeuralAxon twin = *std::find_if(
        kite.neuralAxons.begin(), kite.neuralAxons.end(),
        [](const evolab::NeuralAxon& a) { return a.srcNodeId == A && a.dstNodeId == M; });
    twin.id = 0;
    kite.addNeuralAxon(twin);
    CHECK(pairOf(kite, M, A).axonCount == 3);
    CHECK(target(kite, M, A) ==
          Catch::Approx(pairOf(kite, M, A).restLength * (1.0f - 1.0f / 9.0f)).margin(1.0e-5f));
  }
  SECTION("a non-muscle bone never contracts, whatever flows through it") {
    clearFlows(kite);
    for (evolab::NeuralAxon& axon : kite.neuralAxons) {
      if ((axon.srcNodeId == P && axon.dstNodeId == C) ||
          (axon.srcNodeId == C && axon.dstNodeId == P)) {
        axon.boneMuscle = false;
      }
    }
    setPairFlow(kite, P, C, 64, 64);
    CHECK(target(kite, P, C) == pairOf(kite, P, C).restLength);
    kite.updateKinematics(k.tank.world, kCell, kHeight);
    CHECK(dist(kite, P, C) == Catch::Approx(pairOf(kite, P, C).restLength).margin(1.0e-3f));
  }
}

TEST_CASE("contraction 3: contracting one kite diagonal shortens it and lengthens its "
          "antagonist; one side contracts until its cells touch, and collision holds it there; "
          "a strained body does not spin",
          "[contraction][part][gate1]") {
  SECTION("the M-A diagonal against P-C (D80: natural antagonists)") {
    KiteTank k;
    Organism& kite = k.kite();
    kite.updateKinematics(k.tank.world, kCell, kHeight);
    const float restMA = pairOf(kite, M, A).restLength;
    const float restPC = pairOf(kite, P, C).restLength;
    const float before = dist(kite, P, C);
    REQUIRE(dist(kite, M, A) == Catch::Approx(restMA).margin(1.0e-3f));
    clearFlows(kite);
    setPairFlow(kite, M, A, 32, 64);  // drive 0.5: target rest x 5/6
    const float want = target(kite, M, A);
    REQUIRE(want == Catch::Approx(restMA * 5.0f / 6.0f).margin(1.0e-5f));
    kite.updateKinematics(k.tank.world, kCell, kHeight);
    const float firstMA = dist(kite, M, A);
    const float firstPC = dist(kite, P, C);
    for (int t = 0; t < 30; ++t) {
      kite.updateKinematics(k.tank.world, kCell, kHeight);
    }
    const float ma = dist(kite, M, A);
    const float pc = dist(kite, P, C);
    float worstSide = 0.0f;
    for (const auto& [a, b] : {std::pair{M, P}, std::pair{M, C}, std::pair{A, P}, std::pair{A, C}}) {
      worstSide = std::max(worstSide, std::abs(dist(kite, a, b) - pairOf(kite, a, b).restLength));
    }
    std::cout << "[contraction 3] MA rest " << restMA << " target " << want << " tick1 " << firstMA
              << " steady " << ma << "; PC rest " << restPC << " before " << before << " tick1 "
              << firstPC << " steady " << pc << "; worst side strain " << worstSide << '\n';
    CHECK(firstMA < restMA - 0.25f * (restMA - want));  // most of the way on the first tick
    CHECK(ma < restMA - 0.25f * (restMA - want));
    CHECK(pc > restPC + 1.0e-3f);                        // the antagonist is stretched
    CHECK(ma >= want - 1.0e-3f);                         // never past its target
    // Held for 200 more ticks: the strained frame does not spin (the solve turns it by nothing).
    const float axisHeld = axisYaw(kite);
    float drift = 0.0f;
    for (int t = 0; t < 200; ++t) {
      kite.updateKinematics(k.tank.world, kCell, kHeight);
      drift = std::max(drift, std::abs(wrap(axisYaw(kite) - axisHeld)));
    }
    std::cout << "[contraction 3] diagonal held 200 ticks: long-axis drift " << drift << " rad\n";
    CHECK(drift < 1.0e-4f);
    // Released: back to the rest diamond.
    clearFlows(kite);
    for (int t = 0; t < 30; ++t) {
      kite.updateKinematics(k.tank.world, kCell, kHeight);
    }
    CHECK(dist(kite, M, A) == Catch::Approx(restMA).margin(2.0e-3f));
    CHECK(dist(kite, P, C) == Catch::Approx(restPC).margin(2.0e-3f));
  }
  SECTION("one side: it asks for more than its cells' contact, ends at contact by collision "
          "(D109), the held frame takes the strain, and the body does not spin on it") {
    for (const std::uint32_t other : {P, C}) {
      KiteTank k;
      Organism& kite = k.kite();
      kite.updateKinematics(k.tank.world, kCell, kHeight);
      const float axis0 = axisYaw(kite);
      const float rest = pairOf(kite, M, other).restLength;
      const std::uint32_t across = other == P ? C : P;
      const float restAcross = pairOf(kite, M, across).restLength;
      clearFlows(kite);
      setPairFlow(kite, M, other, 48, 64);
      const float want = target(kite, M, other);
      // No floor (D109): drive 0.75 asks for rest x (1 - c(0.75)), below the cells' contact.
      REQUIRE(want == Catch::Approx(rest * (1.0f - evolab::contractionOfDrive(0.75f)))
                          .margin(1.0e-5f));
      REQUIRE(want < kCell);
      kite.updateKinematics(k.tank.world, kCell, kHeight);
      const float axis1 = axisYaw(kite);
      float drift = 0.0f;
      float closest = dist(kite, M, other);
      for (int t = 0; t < 200; ++t) {
        kite.updateKinematics(k.tank.world, kCell, kHeight);
        drift = std::max(drift, std::abs(wrap(axisYaw(kite) - axis1)));
        closest = std::min(closest, dist(kite, M, other));
      }
      const float side = dist(kite, M, other);
      std::cout << "[contraction 3] side M-" << other << ": rest " << rest << " target " << want
                << " held at " << side << "; M-" << across << " " << restAcross << " -> "
                << dist(kite, M, across) << "; long-axis turn " << wrap(axis1 - axis0)
                << " rad, then drift " << drift << " rad over 200 ticks; closest " << closest
                << '\n';
      // The contraction is stopped by collision, not by a floor: the side shortens most of the
      // way to its cells' contact (the held frame takes the rest), never into its partner cell
      // on any tick (D47), and ends strained against its target (it asked for less).
      CHECK(side < rest - 0.75f * (rest - kCell));
      CHECK(closest >= kCell - 1.0e-4f);
      CHECK(side > want + 0.25f * (kCell - want));
      CHECK(dist(kite, M, across) > restAcross);    // the frame is strained: the far side gives
      CHECK(drift < 1.0e-4f);                       // no spin on the strain (holdTurn)
    }
  }
}

TEST_CASE("contraction 4: the joint-bending muscle no longer acts: signal traffic bends nothing, "
          "and joints are free",
          "[contraction][part][gate1]") {
  KiteTank k;
  Organism& quiet = k.kite();
  clearFlows(quiet);
  Organism loud = quiet;
  // What drove the retired muscle: the cells' state difference across each bone and the believed
  // traffic of its fibres (campAxonBundleTension).
  std::uint8_t byte = 0;
  for (evolab::SkeletonNode& node : loud.nodes) {
    node.lastEmitted = evolab::OwnSignal::fromBits(static_cast<std::uint8_t>(byte++ % 2 == 0 ? 0 : evolab::kNeuronConfidenceMax));
  }
  for (evolab::NeuralAxon& axon : loud.neuralAxons) {
    axon.believeWeight = 1.0f;
    axon.lastReceived.valid = true;
    axon.lastReceived.word = evolab::kNeuronConfidenceMax;
  }
  for (int t = 0; t < 60; ++t) {
    quiet.updateKinematics(k.tank.world, kCell, kHeight);
    loud.updateKinematics(k.tank.world, kCell, kHeight);
    for (const evolab::SkeletonNode& node : quiet.nodes) {
      const evolab::SkeletonNode* other = loud.findNode(node.id);
      REQUIRE(other != nullptr);
      CHECK(node.worldX == other->worldX);
      CHECK(node.worldZ == other->worldZ);
    }
  }
  // Every bone at rest (no bend held against the loops).
  for (const evolab::SkeletonLink& link : loud.bonePairs()) {
    CHECK(dist(loud, link.parentNodeId, link.childNodeId) ==
          Catch::Approx(link.restLength).margin(1.0e-3f));
  }
  // No flex limits: every joint carries the engine's default (free) constraint.
  REQUIRE(loud.kinematicsSkeletonScratchValid_);
  const kin::KinematicSkeleton& skeleton = loud.kinematicsSkeletonScratch_;
  const kin::JointConstraint free;
  for (std::size_t j = 0; j < skeleton.jointCount(); ++j) {
    CHECK(skeleton.joint(j).constraint.minLocalYaw == free.minLocalYaw);
    CHECK(skeleton.joint(j).constraint.maxLocalYaw == free.maxLocalYaw);
    CHECK(skeleton.joint(j).constraint.stiffness == free.stiffness);
  }
}

TEST_CASE("contraction 5: contraction costs nothing beyond the hop loss on the flow: the body "
          "step moves no byte, and the ledger holds every tick of a fed run",
          "[contraction][part][gate1]") {
  KiteTank k;
  k.tank.feedbag.attach(k.id);
  int contractedTicks = 0;
  int stepChecks = 0;
  float worstContraction = 0.0f;
  // How far the strained frame leaves its bones from the targets the tick's body step held (the
  // solve's compromise), printed.
  float worstShort = 0.0f;
  float worstLong = 0.0f;
  for (int t = 0; t < 600; ++t) {
    // The targets the body step of this tick holds: the last push's.
    std::map<std::pair<std::uint32_t, std::uint32_t>, float> held;
    for (const evolab::SkeletonLink& link : k.kite().bonePairs()) {
      held[{link.parentNodeId, link.childNodeId}] =
          target(k.kite(), link.parentNodeId, link.childNodeId);
    }
    k.tank.step();
    Organism& kite = k.kite();
    if (!kite.alive) {
      break;
    }
    float most = 0.0f;
    for (const evolab::NeuralAxon& axon : kite.neuralAxons) {
      most = std::max(most, evolab::fibreContraction(axon));
    }
    worstContraction = std::max(worstContraction, most);
    for (const evolab::SkeletonLink& link : kite.bonePairs()) {
      const auto it = held.find({link.parentNodeId, link.childNodeId});
      if (it == held.end()) {
        continue;
      }
      const float off = dist(kite, link.parentNodeId, link.childNodeId) - it->second;
      worstShort = std::min(worstShort, off);
      worstLong = std::max(worstLong, off);
    }
    if (most > 0.0f) {
      ++contractedTicks;
      // The body step on a copy, with this tick's contraction: no store, ledger or heat moves.
      Organism copy = kite;
      const std::vector<std::uint64_t> before = ledgers(copy);
      copy.updateKinematics(k.tank.world, kCell, kHeight);
      CHECK(ledgers(copy) == before);
      ++stepChecks;
    }
  }
  std::cout << "[contraction 5] " << contractedTicks << " of 600 fed ticks with a contracting fibre"
            << " (largest " << worstContraction << "); bone minus target "
            << worstShort << " .. " << worstLong << "; audit drift: " << k.tank.auditBadTicks
            << " bad ticks, worst " << k.tank.auditWorst << '\n';
  CHECK(contractedTicks > 0);
  CHECK(stepChecks == contractedTicks);
  CHECK(k.tank.auditBadTicks == 0);
  CHECK(k.tank.ledgerBadCellTicks == 0);
}

TEST_CASE("law 5: a body's own order: reversing its cells and axons gives the identical body "
          "(D105), through contraction, the bone solve and the shore",
          "[law][gate1]") {
  SECTION("the body step under changing contraction, open water") {
    KiteTank k;
    Organism a = k.kite();
    Organism b = a;
    reverseBodyLists(b);
    for (int t = 0; t < 300; ++t) {
      for (Organism* o : {&a, &b}) {
        for (evolab::NeuralAxon& axon : o->neuralAxons) {
          axon.lastBandwidthBytes = 64;
          axon.lastCarriedBytes = static_cast<std::uint32_t>((axon.id * 23 + t * 7) % 65);
        }
      }
      a.updateKinematics(k.tank.world, kCell, kHeight);
      b.updateKinematics(k.tank.world, kCell, kHeight);
      INFO("tick " << t << ": differs in" << bodyDiff(bodyById(a), bodyById(b)));
      REQUIRE(bodyById(a) == bodyById(b));
      reverseBodyLists(b);
    }
  }
  SECTION("locomotion (stroke, tumble, body step, shore) driven into the shore") {
    evolab::testsupport::CleanTank tank;
    // A wet site with land three units east: the body is pushed east into it every tick.
    const float half = static_cast<float>(tank.world.heightmap().resolution - 1) * kCell * 0.5f;
    float sx = 0.0f;
    float sz = 0.0f;
    bool found = false;
    for (float x = -half + 6.0f; x < half - 6.0f && !found; x += kCell) {
      for (float z = -half + 6.0f; z < half - 6.0f && !found; z += kCell) {
        bool wetAround = true;
        for (float r = 0.0f; r <= 2.0f; r += 0.5f) {
          wetAround = wetAround && tank.world.isWetWorld(x - r, z, kCell) &&
                      tank.world.isWetWorld(x, z + r, kCell) &&
                      tank.world.isWetWorld(x, z - r, kCell);
        }
        if (wetAround && tank.world.isWetWorld(x + 1.0f, z, kCell) &&
            !tank.world.isWetWorld(x + 3.0f, z, kCell)) {
          sx = x;
          sz = z;
          found = true;
        }
      }
    }
    REQUIRE(found);
    REQUIRE(tank.population.seedGenomeAt(tank.world, kCell, kHeight, sx, sz,
                                         evolab::gen0SpawnGenome(42, kCell, evolab::kEntropyRate),
                                         42));
    Organism a = tank.population.organisms().back();
    a.disableTideAdvection = true;
    Organism b = a;
    reverseBodyLists(b);
    evolab::ShoreBoundary shore;
    shore.update(tank.world, kCell);
    const float halfExtent = half;
    evolab::Rng rngA(7);
    evolab::Rng rngB(7);
    const std::uint64_t jams0 = shore.jamCount();
    const std::uint64_t stops0 = shore.stopCount();
    for (int t = 0; t < 300; ++t) {
      for (Organism* o : {&a, &b}) {
        for (evolab::NeuralAxon& axon : o->neuralAxons) {
          axon.lastBandwidthBytes = 64;
          axon.lastCarriedBytes = static_cast<std::uint32_t>((axon.id * 23 + t * 7) % 65);
        }
        o->bodyDynamics.rootVelX = 0.05f;  // pressed east, into the land
        for (evolab::SkeletonNode& node : o->nodes) {
          node.activation = 0.8f;  // the actuator strokes
        }
      }
      evolab::capacity::runLocomotion(a, tank.world, kCell, kHeight, halfExtent, rngA, &shore);
      evolab::capacity::runLocomotion(b, tank.world, kCell, kHeight, halfExtent, rngB, &shore);
      INFO("tick " << t << ": differs in" << bodyDiff(bodyById(a), bodyById(b)));
      REQUIRE(bodyById(a) == bodyById(b));
      reverseBodyLists(b);
    }
    std::cout << "[law 5] shore stops " << (shore.stopCount() - stops0) << ", jams "
              << (shore.jamCount() - jams0) << " over 2 x 300 ticks\n";
    CHECK(shore.stopCount() > stops0);  // the shore pass was exercised
  }
}

// The residue (2026-11-28 (i)): the whole tick is not yet order-independent within a body. The
// first difference is at tick 0, in the cells' upkeep: payUpkeep draws each cell's stochastic
// rounding from one stream in cell-list order (and learn the same), so a reversed body pays its
// fractional rent bytes on other cells (learn's cost draws run in axon-list order the same way).
// The body's physics (law 5 above) is not where it comes from.
TEST_CASE("law 5b: a body's own order through a whole fed tick (residue: upkeep and learning "
        "draw in list order)",
        "[law][.measure]") {
  KiteTank plain;
  KiteTank reversed;
  plain.tank.feedbag.attach(plain.id);
  reversed.tank.feedbag.attach(reversed.id);
  int contracted = 0;
  for (int t = 0; t < 400; ++t) {
    reverseBodyLists(reversed.kite());
    plain.tank.step();
    reversed.tank.step();
    INFO("tick " << t << ": differs in" << bodyDiff(bodyById(plain.kite()), bodyById(reversed.kite())));
    REQUIRE(bodyById(plain.kite()) == bodyById(reversed.kite()));
    for (const evolab::NeuralAxon& axon : plain.kite().neuralAxons) {
      contracted += evolab::fibreContraction(axon) > 0.0f ? 1 : 0;
    }
  }
  CHECK(contracted > 0);
  }
