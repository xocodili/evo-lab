// Loose axons re-dock rarely (D76, settled by Paul 2026-11-27).
//
// An open axon whose free tip touches another live cell of its own body re-docks into it at the
// world entropy rate per tick, only into a free junction socket (type Junction, no axon end in
// it) nearest the direction from that cell to the tip, ties by the organism's hand, and only
// where its new bone has room in the body. Of those re-docks a further entropy share docks onto
// the axon's own live cell instead: an autapse. With no such socket nothing happens and nothing
// is paid. The arriving cell (the open axon's live end) pays the insertion (D55; D145 amended 2026-12-06,
// until then the cell docked onto paid); every ledger balances.
//
// Fixture: the gen-0 kite (M north, P west, C east, A south) laid out at rest, with P dead and
// deleted, so M, C and A each hold two free-tipped sticks toward where P was. The mouth's
// outbound stick M -> P is turned to point at A along the M - A diagonal; at its rest length (a
// kite side) its tip lies 0.52 short of A, inside A's reach: the only open end with a candidate.
// With the M - A diagonal wired (the full kite) every junction of A and M holds a bond, so no
// re-dock has a socket; with the diagonal's two axons lost, A's and M's junctions toward each
// other are free.

#include "support/StagedDeath.hpp"
#include "engine/core/kinematics/Math.hpp"
#include "engine/core/random/Random.hpp"
#include "sim/Capacities.hpp"
#include "sim/LocalFrames.hpp"
#include "sim/StemBinding.hpp"
#include "sim/AxonBones.hpp"
#include "sim/BarrenWorld.hpp"
#include "sim/CampTopology.hpp"
#include "sim/CellConstants.hpp"
#include "sim/Chaos.hpp"
#include "sim/CollisionRules.hpp"
#include "sim/Energon.hpp"
#include "sim/GrowthPlacement.hpp"
#include "sim/NeuralAxon.hpp"
#include "sim/OrganismHgt.hpp"
#include "sim/OrganismKinematicBirth.hpp"
#include "sim/SimConfig.hpp"
#include "sim/StemPhysics.hpp"
#include "sim/WorldBinding.hpp"
#include "sim/WorldConstants.hpp"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <vector>

namespace {

using evolab::NeuronType;
using evolab::SocketType;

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

const evolab::BarrenWorld& world() {
  static const evolab::BarrenWorld w(42, 128, evolab::makeTideFromConfig(evolab::SimConfig{}));
  return w;
}

struct Fixture {
  evolab::Organism body;
  std::uint32_t stickId = 0;  // the turned stick M -> (P)
};

// See the header comment. `loseDiagonal`: the M <-> A axons are removed first (the kite stays
// one piece through its sides).
// `hand`: the kite of that hand (a left-handed kite is the mirror image, D98).
Fixture makeFixture(bool loseDiagonal, evolab::Handedness hand = evolab::Handedness::Right) {
  evolab::Genome kite = evolab::gen0KiteGenome(evolab::nominalBoneLength(kCell));
  kite.organism.handedness = hand;
  evolab::Organism o = evolab::assembleOrganismFromGenome(kite, 1, 0.0f, 0.0f, 1.0f, 100000, 0,
                                                          0.0f);  // makeCamperOrganism's path
  o.alive = true;
  evolab::Rng rng(5);
  o.finalizeSpawn(evolab::kEntropyRate, rng);
  evolab::initializeArticulatedSpawnPose(o, world(), kCell, kHeight, 0.0f);
  const evolab::NeuralAxon* diagonal = o.findNeuralAxon(M, A);
  REQUIRE(diagonal != nullptr);
  const float towardA = diagonal->boneAngle;
  evolab::EnergonField field(5, noSunfall());
  if (loseDiagonal) {
    // Removed as a prune removes them (D55): their structure goes to the water (D117: gen-0
    // axons hold their build price; until 2026-11-29 they held none).
    evolab::Rng releaseRng(7);  // its own stream: the fixture's other draws do not move
    for (evolab::NeuralAxon& a : o.neuralAxons) {
      if ((a.srcNodeId == M && a.dstNodeId == A) || (a.srcNodeId == A && a.dstNodeId == M)) {
        evolab::stem::releaseAxonStructure(o, a, field, evolab::kEntropyRate, releaseRng);
      }
    }
    o.neuralAxons.erase(std::remove_if(o.neuralAxons.begin(), o.neuralAxons.end(),
                                       [](const evolab::NeuralAxon& a) {
                                         return (a.srcNodeId == M && a.dstNodeId == A) ||
                                                (a.srcNodeId == A && a.dstNodeId == M);
                                       }),
                        o.neuralAxons.end());
    o.kinematicsSkeletonScratchValid_ = false;
  }
  // D236: the fixture's death ends at once (its staged death as if its first push moved nothing).
  evolab::testsupport::killAndEndDeath(o, {P}, field, evolab::kEntropyRate, rng);
  evolab::stem::disposeDeadCells(o, field, evolab::kEntropyRate, rng);
  REQUIRE(o.findNode(P) == nullptr);
  o.ensureUniqueAxonIds();
  Fixture f;
  for (evolab::NeuralAxon& axon : o.neuralAxons) {
    if (axon.srcNodeId == M && axon.uncappedNodeId == P) {
      axon.boneAngle = towardA;  // its rest length stays a kite side
      f.stickId = axon.id;
    }
  }
  REQUIRE(f.stickId != 0);
  evolab::updateFreeBoneTips(o);
  f.body = o;
  return f;
}

evolab::HgtDockPassReport pass(evolab::Organism& body, std::uint64_t seed, std::uint64_t tick,
                               float rate = -1.0f, float autapseRate = -1.0f) {
  std::vector<evolab::Organism> population{body};
  engine::core::random::WorldRandom random(seed);
  random.beginTick(tick);
  evolab::HgtDockPassOptions options;
  options.dockRateOverride = rate;
  options.autapseRateOverride = autapseRate;
  evolab::EnergonField field(seed, noSunfall());
  const evolab::HgtDockPassReport report =
      evolab::tickHgtDockPass(population, field, kCell, evolab::kEntropyRate, random, options);
  body = population[0];
  return report;
}

// The direction from a cell to the turned stick's tip, as a turn in that cell's link frame.
float tipTurnAt(const evolab::Organism& o, const evolab::NeuralAxon& stick, std::uint32_t cellId) {
  float x = 0.0f;
  float z = 0.0f;
  REQUIRE(evolab::freeBoneTipPose(o, stick, x, z));
  const evolab::SkeletonNode& cell = *o.findNode(cellId);
  return engine::core::kinematics::normalizeAngle(
      std::atan2(x - cell.worldX, z - cell.worldZ) -
      evolab::frameTurnToWorldDirection(o, cellId, 0.0f));
}

// The turn from `turn` (link frame, at the cell) to the cell's socket, through its frame (D98).
float socketDelta(const evolab::Organism& o, std::uint32_t cellId, std::uint8_t socket, float turn) {
  return engine::core::kinematics::normalizeAngle(
      evolab::socketLinkTurn(evolab::cellSocketFrame(*o.findNode(cellId)), socket) - turn);
}

std::vector<std::uint8_t> freeJunctions(const evolab::Organism& o, std::uint32_t cellId) {
  std::vector<std::uint8_t> out;
  const evolab::SkeletonNode& cell = *o.findNode(cellId);
  for (std::uint8_t s = 0; s < evolab::kRegisterSocketCount; ++s) {
    if (cell.socketTypes[s] == SocketType::Junction && evolab::socketEmpty(o, cellId, s)) {
      out.push_back(s);
    }
  }
  return out;
}

std::uint64_t storeOf(const evolab::Organism& o) {
  std::uint64_t total = 0;
  for (const evolab::SkeletonNode& n : o.nodes) {
    total += n.store.size();
  }
  return total;
}

bool binomialWithin(int observed, int trials, double p, double sds = 4.0) {
  const double mean = trials * p;
  const double sd = std::sqrt(trials * p * (1.0 - p));
  return std::abs(static_cast<double>(observed) - mean) <= sds * sd;
}

}  // namespace

TEST_CASE("redock 1: the fixture: one open end touches another cell of its own body",
          "[redock][hgt][part][gate1]") {
  Fixture f = makeFixture(true);
  const evolab::HgtDockPassReport report = pass(f.body, 1, 1, 0.0f);
  CHECK(report.candidates == 1);
  CHECK(report.internalCandidates == 1);
  CHECK(report.redockEvents == 0);
  // A's and M's junctions toward each other are the free ones.
  CHECK(freeJunctions(f.body, A).size() == 1);
  CHECK(freeJunctions(f.body, M).size() == 1);
  CHECK(freeJunctions(makeFixture(false).body, A).empty());
  CHECK(freeJunctions(makeFixture(false).body, M).empty());
}

TEST_CASE("redock 2: a re-dock goes into the free junction nearest the tip, pays the insertion "
          "and seats its bone where the cells are",
          "[redock][hgt][part][gate1]") {
  Fixture f = makeFixture(true);
  evolab::Organism& o = f.body;
  const std::uint8_t expected = freeJunctions(o, A).front();
  const std::uint64_t aStore = o.findNode(A)->store.size();
  const std::uint32_t aDebt = o.findNode(A)->debtBytes;
  const std::uint64_t mStore = o.findNode(M)->store.size();
  const std::uint32_t mDebt = o.findNode(M)->debtBytes;
  const std::int64_t energy = evolab::stem::organismEnergy(o);
  const std::size_t axons = o.neuralAxons.size();
  const std::size_t pairs = o.bonePairs().size();
  const evolab::HgtDockPassReport report = pass(o, 3, 1, 1.0f, 0.0f);
  CHECK(report.redockEvents == 1);
  CHECK(report.internalDocks == 1);
  CHECK(report.autapses == 0);
  const evolab::NeuralAxon& axon = *o.findNeuralAxonById(f.stickId);
  CHECK_FALSE(evolab::axonIsDangling(axon));
  CHECK(axon.srcNodeId == M);
  CHECK(axon.dstNodeId == A);
  CHECK(axon.dstSocket == expected);
  CHECK(o.findNode(A)->socketTypes[axon.dstSocket] == SocketType::Junction);
  CHECK(o.neuralAxons.size() == axons);
  // The bond is a bone: rest length the cells' current distance, direction measured, passive.
  const evolab::SkeletonNode& m = *o.findNode(M);
  const evolab::SkeletonNode& a = *o.findNode(A);
  const float distance = std::hypot(a.worldX - m.worldX, a.worldZ - m.worldZ);
  CHECK(std::fabs(axon.boneRestLength - distance) < 1.0e-4f);
  const float measured = std::atan2(a.worldX - m.worldX, a.worldZ - m.worldZ);
  CHECK(std::fabs(engine::core::kinematics::normalizeAngle(
            evolab::frameTurnToWorldDirection(o, M, evolab::axonBoneLinkTurn(o, axon, M)) -
            measured)) < 1.0e-3f);
  CHECK_FALSE(axon.boneMuscle);
  CHECK(o.bonePairs().size() == pairs + 1);  // the M - A pair is back
  // The insertion: M paid it, the axon holds it (D55); nothing made or lost. Its price is the
  // bone price on the seated length (D143, 2026-11-30: stem::lengthBuildCost; was
  // kHgtInsertionCostBytes x length / 1.26), whole bytes by stochastic rounding: the fraction's
  // floor or ceiling. D145 as amended by Paul 2026-12-06: the ARRIVING cell pays, the open axon's
  // live end (M), up front from its store, into the bone; the rest is M's debt. A, the cell it
  // docked into, pays nothing. (Until 2026-12-06 A, the receiving cell, paid.)
  const float price = evolab::stem::lengthBuildCost(axon.boneRestLength);
  const std::uint64_t paid = mStore - o.findNode(M)->store.size();
  const std::uint64_t owed = o.findNode(M)->debtBytes - mDebt;
  CHECK(static_cast<float>(paid + owed) >= std::floor(price));
  CHECK(static_cast<float>(paid + owed) <= std::ceil(price));
  CHECK((owed == 0 || o.findNode(M)->store.empty()));  // owes only what its store could not pay
  CHECK(o.findNode(A)->store.size() == aStore);  // the receiving cell pays nothing
  CHECK(o.findNode(A)->debtBytes == aDebt);
  CHECK(axon.structuralMass >= paid);
  CHECK(evolab::stem::organismEnergy(o) == energy);
  CHECK(evolab::stem::ledgerImbalancedNodes(o) == 0);
  CHECK(evolab::stem::organismLedgerDrift(o) == 0);
}

TEST_CASE("redock 3: no free junction, no re-dock: never into a vent, a bud site or a flagellum",
          "[redock][hgt][socket-types][part][gate1]") {
  SECTION("the full kite: every junction of A holds a bond") {
    Fixture f = makeFixture(false);
    const std::uint64_t store = storeOf(f.body);
    const evolab::HgtDockPassReport report = pass(f.body, 3, 1, 1.0f, 0.0f);
    CHECK(report.redockEvents == 1);
    CHECK(report.redockNoRoom == 1);
    CHECK(report.internalDocks == 0);
    CHECK(evolab::axonIsDangling(*f.body.findNeuralAxonById(f.stickId)));
    CHECK(storeOf(f.body) == store);  // nothing paid
  }
  for (const SocketType type : {SocketType::Vent, SocketType::BudSite, SocketType::Flagellum}) {
    DYNAMIC_SECTION("A's free socket toward M is a " << static_cast<int>(type)) {
      Fixture f = makeFixture(true);
      const std::uint8_t socket = freeJunctions(f.body, A).front();
      f.body.findNode(A)->socketTypes[socket] = type;
      // A has empty sockets of every other type too (vents, its flagellum): none takes a bond.
      int emptyNonJunction = 0;
      for (std::uint8_t s = 0; s < evolab::kRegisterSocketCount; ++s) {
        emptyNonJunction += evolab::socketEmpty(f.body, A, s) &&
                                    f.body.findNode(A)->socketTypes[s] != SocketType::Junction
                                ? 1
                                : 0;
      }
      CHECK(emptyNonJunction >= 3);
      const std::uint64_t store = storeOf(f.body);
      const evolab::HgtDockPassReport report = pass(f.body, 3, 1, 1.0f, 0.0f);
      CHECK(report.redockNoRoom == 1);
      CHECK(report.internalDocks == 0);
      CHECK(evolab::axonIsDangling(*f.body.findNeuralAxonById(f.stickId)));
      CHECK(storeOf(f.body) == store);
      for (std::uint8_t s = 0; s < evolab::kRegisterSocketCount; ++s) {
        if (f.body.findNode(A)->socketTypes[s] != SocketType::Junction) {
          CHECK(evolab::socketEmpty(f.body, A, s) ==
                evolab::socketEmpty(makeFixture(true).body, A, s));
        }
      }
    }
  }
}

TEST_CASE("redock 4: no room for the new bone, no re-dock", "[redock][hgt][growth][part][gate1]") {
  Fixture f = makeFixture(true);
  // A live cell of the same body (no bonds, every socket a vent) in the way of the M - A bone,
  // off the stick's tip region (it touches the stick's base third only, so it is no candidate):
  // 0.55 along M -> A and 0.35 off the line toward C.
  const evolab::SkeletonNode& m = *f.body.findNode(M);
  const evolab::SkeletonNode& a = *f.body.findNode(A);
  const evolab::SkeletonNode& c = *f.body.findNode(C);
  const float len = std::hypot(a.worldX - m.worldX, a.worldZ - m.worldZ);
  const float ux = (a.worldX - m.worldX) / len;
  const float uz = (a.worldZ - m.worldZ) / len;
  // The perpendicular on C's side.
  const float side = (c.worldX - m.worldX) * -uz + (c.worldZ - m.worldZ) * ux > 0.0f ? 1.0f : -1.0f;
  const float nx = -uz * side;
  const float nz = ux * side;
  const float mx = m.worldX;
  const float mz = m.worldZ;
  const auto place = [=](float off, evolab::SkeletonNode& cell) {
    cell.worldX = mx + ux * 0.55f + nx * off;
    cell.worldZ = mz + uz * 0.55f + nz * off;
  };
  evolab::SkeletonNode blocker = c;
  blocker.id = f.body.freshNodeId();
  blocker.socketTypes = evolab::allVents();
  place(0.35f, blocker);
  f.body.nodes.push_back(blocker);
  const std::uint64_t store = storeOf(f.body);
  const evolab::HgtDockPassReport report = pass(f.body, 3, 1, 1.0f, 0.0f);
  CHECK(report.internalCandidates == 1);
  CHECK(report.redockEvents == 1);
  CHECK(report.redockNoRoom == 1);
  CHECK(report.internalDocks == 0);
  CHECK(evolab::axonIsDangling(*f.body.findNeuralAxonById(f.stickId)));
  CHECK(storeOf(f.body) == store);
  // Control: off the line (beyond the bone's reach), the same re-dock happens.
  Fixture g = makeFixture(true);
  place(0.35f + evolab::cellColliderRadius(kCell) + evolab::kBoneColliderRadius, blocker);
  g.body.nodes.push_back(blocker);
  CHECK(pass(g.body, 3, 1, 1.0f, 0.0f).internalDocks == 1);
}

TEST_CASE("redock 5: the nearest free junction to the tip; ties by the organism's hand",
          "[redock][hgt][handedness][part][gate1]") {
  // The full kite with every empty socket of A made a junction (mutants): the tip lies straight
  // toward M, whose socket and both neighbours hold bonds, so the nearest free junctions are the
  // two a quarter turn either side, equally near. Since D98 the hand is the cells' count: the
  // left-handed kite is the mirror body (the tip mirrored too), and each takes the candidate
  // further along its count (until D98 the hand was flipped on the same right-handed body).
  std::uint8_t picked[2] = {0, 0};
  for (int h = 0; h < 2; ++h) {
    Fixture f = makeFixture(false, h == 0 ? evolab::Handedness::Right : evolab::Handedness::Left);
    for (std::uint8_t s = 0; s < evolab::kRegisterSocketCount; ++s) {
      if (evolab::socketEmpty(f.body, A, s)) {
        f.body.findNode(A)->socketTypes[s] = SocketType::Junction;
      }
    }
    const float turn = tipTurnAt(f.body, *f.body.findNeuralAxonById(f.stickId), A);
    const std::vector<std::uint8_t> free = freeJunctions(f.body, A);
    REQUIRE(free.size() >= 2);
    float nearest = 10.0f;
    for (std::uint8_t s : free) {
      nearest = std::min(nearest, std::fabs(socketDelta(f.body, A, s, turn)));
    }
    REQUIRE(pass(f.body, 3, 1, 1.0f, 0.0f).internalDocks == 1);
    const evolab::NeuralAxon& axon = *f.body.findNeuralAxonById(f.stickId);
    picked[h] = axon.dstSocket;
    const float delta = socketDelta(f.body, A, axon.dstSocket, turn);
    INFO("hand " << h << " socket " << int(axon.dstSocket) << " delta " << delta);
    CHECK(std::fabs(std::fabs(delta) - nearest) < 1.0e-3f);
    CHECK(std::fabs(nearest - 0.5f * 3.14159265f) < 1.0e-2f);
    // Right-handed takes the clockwise one, left-handed the anticlockwise. Clockwise runs right
    // (Paul, 2026-11-28): a positive turn (north -> east).
    CHECK((h == 0 ? delta > 0.0f : delta < 0.0f));
  }
  // The mirror bodies pick the same socket of their own counts (was: different sockets of one
  // count).
  CHECK(picked[0] == picked[1]);
}

TEST_CASE("redock 6: an autapse: onto the axon's own live cell, same socket rule, no bone",
          "[redock][hgt][autapse][part][gate1]") {
  Fixture f = makeFixture(true);
  evolab::Organism& o = f.body;
  const std::uint8_t expected = freeJunctions(o, M).front();
  const evolab::NeuralAxon before = *o.findNeuralAxonById(f.stickId);
  const std::uint64_t mStore = o.findNode(M)->store.size();
  const std::uint32_t mDebt = o.findNode(M)->debtBytes;
  const std::size_t pairs = o.bonePairs().size();
  std::int64_t energy = evolab::stem::organismEnergy(o);
  const evolab::HgtDockPassReport report = pass(o, 3, 1, 1.0f, 1.0f);
  CHECK(report.internalDocks == 1);
  CHECK(report.autapses == 1);
  const evolab::NeuralAxon& axon = *o.findNeuralAxonById(f.stickId);
  CHECK_FALSE(evolab::axonIsDangling(axon));
  CHECK(axon.srcNodeId == M);
  CHECK(axon.dstNodeId == M);
  CHECK(axon.srcSocket == before.srcSocket);  // the live end stays where it sat
  CHECK(axon.dstSocket == expected);          // M's free junction nearest the tip
  CHECK(axon.dstSocket != axon.srcSocket);
  CHECK(o.findNode(M)->socketTypes[axon.dstSocket] == SocketType::Junction);
  // No pair, no bone in the body; the axon keeps its bone genes.
  CHECK(o.bonePairs().size() == pairs);
  CHECK(axon.boneRestLength == before.boneRestLength);
  CHECK(axon.boneAngle == before.boneAngle);
  // M paid the insertion: the bone price on its length (D143; was kHgtInsertionCostBytes, 4 at
  // the nominal length), its floor or ceiling; D145: up front from its store, the rest its debt.
  const float price = evolab::stem::lengthBuildCost(evolab::stem::axonBoneLength(before));
  const auto paid = static_cast<float>(mStore - o.findNode(M)->store.size());
  const auto owed = static_cast<float>(o.findNode(M)->debtBytes - mDebt);
  CHECK(paid + owed >= std::floor(price));
  CHECK(paid + owed <= std::ceil(price));
  CHECK(evolab::stem::organismEnergy(o) == energy);
  CHECK(evolab::stem::ledgerImbalancedNodes(o) == 0);
  // The insertion emptied M and left it the rest as debt (D145): give it store again for the
  // wire below, half its room (booked as an endowment, so the ledgers balance).
  {
    evolab::SkeletonNode& mCell = *o.findNode(M);
    const auto topUp = static_cast<std::uint32_t>(evolab::capacity::storeCapacity(o, mCell) / 2);
    mCell.store.insert(mCell.store.end(), topUp, evolab::kNeuronConfidenceNeutral);
    mCell.ledgerBirthIn += topUp;
    o.ledgerEndowment += topUp;
    energy = evolab::stem::organismEnergy(o);
  }

  // The autapse is an ordinary wire: M driving its socket pushes its own store round the loop,
  // paying the hop's heat; every ledger balances.
  for (evolab::RegisterTemplate& t : o.findNode(M)->energyRegister.templates) {
    t.drive.fill(0.0f);
    t.drive[axon.srcSocket] = evolab::valveLevel(1.0f);
  }
  evolab::Rng rng(11);
  REQUIRE(o.findNode(M)->store.size() > 0);
  evolab::stem::push(o, 2, evolab::kEntropyRate, rng);
  CHECK(o.findNeuralAxonById(f.stickId)->lastCarriedBytes > 0);
  for (int t = 1; t < 20; ++t) {
    evolab::stem::push(o, 2 + t, evolab::kEntropyRate, rng);
  }
  CHECK(evolab::stem::organismEnergy(o) == energy);
  CHECK(evolab::stem::ledgerImbalancedNodes(o) == 0);
  CHECK(evolab::stem::organismLedgerDrift(o) == 0);

  // No free junction on the live cell: the autapse does not happen (the full kite, A given one).
  Fixture full = makeFixture(false);
  for (std::uint8_t s = 0; s < evolab::kRegisterSocketCount; ++s) {
    if (evolab::socketEmpty(full.body, A, s)) {
      full.body.findNode(A)->socketTypes[s] = SocketType::Junction;
    }
  }
  const evolab::HgtDockPassReport none = pass(full.body, 3, 1, 1.0f, 1.0f);
  CHECK(none.redockNoRoom == 1);
  CHECK(none.autapses == 0);
  CHECK(evolab::axonIsDangling(*full.body.findNeuralAxonById(full.stickId)));
}

TEST_CASE("redock 7: re-docks happen at the entropy rate per contact tick", "[redock][hgt][rate][part][gate1]") {
  const Fixture f = makeFixture(true);
  constexpr int kTrials = 6000;
  int events = 0;
  int docks = 0;
  int contacts = 0;
  for (int trial = 0; trial < kTrials; ++trial) {
    evolab::Organism o = f.body;
    const evolab::HgtDockPassReport r =
        pass(o, 1000 + static_cast<std::uint64_t>(trial), 1 + static_cast<std::uint64_t>(trial));
    contacts += r.internalCandidates;
    events += r.redockEvents;
    docks += r.internalDocks;
  }
  std::cout << "[redock 7] contacts=" << contacts << " events=" << events << " docks=" << docks
            << " expected=" << kTrials * evolab::kEntropyRate << '\n';
  CHECK(contacts == kTrials);
  CHECK(binomialWithin(events, kTrials, evolab::kEntropyRate));
  CHECK(docks == events);  // both A and M have a free junction with room
}

TEST_CASE("redock 8: autapses are the entropy share of re-docks (rate^2 of contact ticks)",
          "[redock][hgt][autapse][rate][part][gate1]") {
  const Fixture f = makeFixture(true);
  SECTION("of re-dock events") {
    constexpr int kTrials = 20000;
    int autapses = 0;
    int docks = 0;
    for (int trial = 0; trial < kTrials; ++trial) {
      evolab::Organism o = f.body;
      const evolab::HgtDockPassReport r = pass(o, 7000 + static_cast<std::uint64_t>(trial), 1, 1.0f);
      autapses += r.autapses;
      docks += r.internalDocks;
    }
    std::cout << "[redock 8] re-docks=" << docks << " autapses=" << autapses
              << " expected=" << kTrials * evolab::kEntropyRate << '\n';
    CHECK(docks == kTrials);
    CHECK(binomialWithin(autapses, kTrials, evolab::kEntropyRate));
  }
  SECTION("of contact ticks, at the world rates") {
    constexpr int kTrials = 100000;
    int autapses = 0;
    for (int trial = 0; trial < kTrials; ++trial) {
      evolab::Organism o = f.body;
      autapses += pass(o, 500000 + static_cast<std::uint64_t>(trial), 3).autapses;
    }
    const double p = static_cast<double>(evolab::kEntropyRate) * evolab::kEntropyRate;
    std::cout << "[redock 8] contactTicks=" << kTrials << " autapses=" << autapses
              << " expected=" << kTrials * p << '\n';
    CHECK(binomialWithin(autapses, kTrials, p));
  }
}

TEST_CASE("redock 9: deterministic under the same seed; the ledger holds every tick",
          "[redock][hgt][law][gate1]") {
  const auto run = [](std::uint64_t seed) {
    Fixture f = makeFixture(true);
    std::vector<evolab::Organism> population{f.body};
    engine::core::random::WorldRandom random(seed);
    evolab::EnergonField field(seed, noSunfall());
    std::vector<int> docksAt;
    const std::int64_t energy = evolab::stem::organismEnergy(population[0]);
    for (std::uint64_t tick = 1; tick <= 400; ++tick) {
      random.beginTick(tick);
      const evolab::HgtDockPassReport r =
          evolab::tickHgtDockPass(population, field, kCell, evolab::kEntropyRate, random);
      if (r.internalDocks > 0) {
        docksAt.push_back(static_cast<int>(tick));
      }
      REQUIRE(evolab::stem::organismEnergy(population[0]) == energy);
      REQUIRE(evolab::stem::ledgerImbalancedNodes(population[0]) == 0);
      REQUIRE(evolab::stem::organismLedgerDrift(population[0]) == 0);
    }
    const evolab::NeuralAxon& axon = *population[0].findNeuralAxonById(f.stickId);
    return std::vector<int>{docksAt.empty() ? -1 : docksAt.front(),
                            static_cast<int>(docksAt.size()), static_cast<int>(axon.dstNodeId),
                            static_cast<int>(axon.dstSocket)};
  };
  const std::vector<int> a = run(77);
  const std::vector<int> b = run(77);
  std::cout << "[redock 9] firstDock=" << a[0] << " docks=" << a[1] << " dst=" << a[2]
            << " socket=" << a[3] << '\n';
  CHECK(a == b);
  CHECK(a[1] == 1);  // one open end: once docked it is no longer open
}
