// Heritable socket count (D92) and even spacing (D100), 2026-11-28, settled by Paul.
//
// D92: "Socket count is heritable: 8 per cell is the base, and a copy can duplicate, insert or
// delete a socket at the entropy rate, like every other structural gene. An extra socket must be
// paid for; bad geometry is left to selection." The price is D93/D96: every socket pays
// kEntropyRate a tick as basal, wired or sealed.
// D100: "Sockets stay evenly spaced: with n sockets they sit 360/n apart, counted from the
// attachment in the organism's handedness (D98). Membrane physics decides spacing, not a
// per-socket angle gene; a socket insertion or deletion changes n and so moves every socket's
// angle, which opens geometry beyond the 8 seeded directions."
//
// Rules as built: Genome.cpp (applySocketCountErrors and the comment above it), LocalFrames.hpp.

#include "support/BudProgram.hpp"
#include "sim/BuildProgram.hpp"
#include "harness/FeedbagHarness.hpp"
#include "sim/Capacities.hpp"
#include "sim/NeuronSignal.hpp"
#include "sim/AxonBones.hpp"
#include "sim/BarrenWorld.hpp"
#include "sim/CampTopology.hpp"
#include "sim/CellConstants.hpp"
#include "sim/CellPopulation.hpp"
#include "sim/Chaos.hpp"
#include "sim/CollisionRules.hpp"
#include "sim/Energon.hpp"
#include "sim/Genome.hpp"
#include "sim/GrowthPlacement.hpp"
#include "sim/LocalFrames.hpp"
#include "sim/NeuralAxon.hpp"
#include "sim/OrganismParthenogenesis.hpp"
#include "sim/SimConfig.hpp"
#include "sim/StemBinding.hpp"
#include "sim/StemPhysics.hpp"
#include "sim/Tide.hpp"
#include "sim/WorldConstants.hpp"
#include "support/GenomeDerived.hpp"
#include "support/WorldStateHash.hpp"

#include "engine/core/kinematics/Math.hpp"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <map>
#include <set>
#include <vector>

namespace {

using evolab::Genome;
using evolab::Handedness;
using evolab::SocketType;
using engine::core::kinematics::normalizeAngle;

constexpr float kCell = evolab::kWorldCellSize;
constexpr float kHeight = evolab::kTerrainHeightScale;
constexpr float kDiameter = kCell;
constexpr float kTouch = evolab::kContactTouchTolerance;
constexpr float kTwoPi = 6.28318530717958647692f;
constexpr double kSigmas = 5.0;  // every statistical bound is 5 sigma, as in the law tests
constexpr std::size_t kBase = evolab::kRegisterSocketCount;
constexpr std::uint32_t M = evolab::kCampMouthId;
constexpr std::uint32_t A = evolab::kCampActuatorId;
constexpr std::uint32_t P = evolab::kCampPerceptorId;
constexpr std::uint32_t C = evolab::kCampComputerId;

bool sameAngle(float a, float b, float tol = 1.0e-5f) {
  return std::fabs(normalizeAngle(a - b)) <= tol;
}

bool binomialOk(long events, long n, double p) {
  const double mean = static_cast<double>(n) * p;
  const double sigma = std::sqrt(static_cast<double>(n) * p * (1.0 - p));
  return std::abs(static_cast<double>(events) - mean) <= kSigmas * sigma + 1.0;
}

evolab::TideConfig stillWater() {
  evolab::TideConfig tide;
  tide.amplitude = 0.0f;
  tide.periodTicks = 0.0f;
  return tide;
}

evolab::EnergonConfig noSunfall() {
  evolab::EnergonConfig config;
  config.supply = 0.0f;
  return config;
}

// One fed-able gen-0 kite in still water at the wettest open spot (as the growth tests' Room).
struct Room {
  evolab::SimConfig config;
  evolab::BarrenWorld world;
  evolab::EnergonField energon;
  evolab::CellPopulation population;
  evolab::harness::FeedbagHarness feedbag;
  std::uint32_t camperId = 0;

  Room() : world(config.seed, config.resolution, evolab::Tide(stillWater())), energon(42, noSunfall()) {
    const int res = world.heightmap().resolution;
    const float half = static_cast<float>(res - 1) * kCell * 0.5f;
    float bestClear = 0.0f;
    float bestX = 0.0f;
    float bestZ = 0.0f;
    for (float x = -half; x <= half; x += 2.0f * kCell) {
      for (float z = -half; z <= half; z += 2.0f * kCell) {
        if (!world.isWetWorld(x, z, kCell)) {
          continue;
        }
        float clear = 1.0e9f;
        for (int i = 0; i < 16; ++i) {
          const float angle = static_cast<float>(i) * kTwoPi / 16.0f;
          for (float r = kCell; r < 20.0f; r += kCell) {
            const float px = x + std::sin(angle) * r;
            const float pz = z + std::cos(angle) * r;
            if (std::abs(px) > half || std::abs(pz) > half || !world.isWetWorld(px, pz, kCell)) {
              clear = std::min(clear, r);
              break;
            }
          }
        }
        if (clear > bestClear) {
          bestClear = clear;
          bestX = x;
          bestZ = z;
        }
      }
    }
    REQUIRE(population.seedCamperAt(world, kCell, kHeight, bestX, bestZ, 42));
    camperId = population.organisms().front().id;
    population.findById(camperId)->disableTideAdvection = true;
  }
  evolab::Organism* camper() { return population.findByLineage(camperId); }
  void step() {
    world.tick();
    energon.tick(world, 1.0f, kCell, kHeight);
    feedbag.supply(population, energon, kCell, world.tickCount());
    population.tick(world, energon, kCell, kHeight, 1.0f);
  }
};

evolab::LocusGenes* genes(Genome& g, std::uint32_t id) {
  for (evolab::LocusGenes& l : g.loci) {
    if (l.locusId == id) {
      return &l;
    }
  }
  return nullptr;
}

// The socket of `cell` holding its bond to `other` (kNoSocket if none).
std::uint8_t socketAt(const Genome& g, std::uint32_t cell, std::uint32_t other) {
  for (const evolab::AxonGenes& a : g.axons) {
    if (a.srcLocusId == cell && a.dstLocusId == other) {
      return a.srcSocket;
    }
    if (a.dstLocusId == cell && a.srcLocusId == other) {
      return a.dstSocket;
    }
  }
  return evolab::kNoSocket;
}

bool occupied(const Genome& g, std::uint32_t cell, std::uint8_t s) {
  for (const evolab::AxonGenes& a : g.axons) {
    if ((a.srcLocusId == cell && a.srcSocket == s) || (a.dstLocusId == cell && a.dstSocket == s)) {
      return true;
    }
  }
  return false;
}

// Set `cell`'s socket count to `n` by deleting its empty sockets from the top (n < count) or
// duplicating its highest empty socket (n > count).
void setCount(Genome& g, std::uint32_t cell, std::size_t n) {
  while (genes(g, cell)->socketTypes.size() > n) {
    bool deleted = false;
    for (std::size_t k = genes(g, cell)->socketTypes.size() - 1; k >= 1 && !deleted; --k) {
      deleted = evolab::deleteLocusSocket(g, cell, static_cast<std::uint8_t>(k));
    }
    REQUIRE(deleted);
  }
  while (genes(g, cell)->socketTypes.size() < n) {
    int empty = -1;
    for (std::size_t k = genes(g, cell)->socketTypes.size(); k-- > 1 && empty < 0;) {
      empty = occupied(g, cell, static_cast<std::uint8_t>(k)) ? -1 : static_cast<int>(k);
    }
    REQUIRE(empty > 0);
    REQUIRE(evolab::duplicateLocusSocket(g, cell, static_cast<std::uint8_t>(empty)));
  }
}

// Every per-socket gene follows the count; every axon end sits in a socket of its cell.
void checkSized(const Genome& g) {
  const auto cell = [&](const evolab::LocusGenes& l) {
    INFO("locus " << l.locusId << " count " << l.socketTypes.size());
    CHECK(l.socketTypes.size() >= 1);
    for (const evolab::RegisterTemplate& t : l.energyRegister.templates) {
      CHECK(t.drive.size() == l.socketTypes.size());
      CHECK(t.expected.size() == l.socketTypes.size() + 1);  // D202 (D165: pattern)
      CHECK(t.care.size() == l.socketTypes.size() + 1);
    }
  };
  for (const evolab::LocusGenes& l : g.loci) {
    cell(l);
  }
  cell(g.fruiting.placenta.cell);
  for (const evolab::AxonGenes& a : g.axons) {
    const evolab::LocusGenes* s = evolab::genomeLocusGenes(g, a.srcLocusId);
    REQUIRE(s != nullptr);
    CHECK(a.srcSocket < s->socketTypes.size());
    if (a.dstLocusId != 0) {
      const evolab::LocusGenes* d = evolab::genomeLocusGenes(g, a.dstLocusId);
      REQUIRE(d != nullptr);
      CHECK(a.dstSocket < d->socketTypes.size());
    }
  }
}

// The energy of n sites on a unit circle repelling as 1 / distance.
double ringEnergy(const std::vector<double>& angles) {
  double e = 0.0;
  for (std::size_t i = 0; i < angles.size(); ++i) {
    for (std::size_t j = i + 1; j < angles.size(); ++j) {
      e += 1.0 / (2.0 * std::abs(std::sin(0.5 * (angles[i] - angles[j]))));
    }
  }
  return e;
}

}  // namespace

TEST_CASE("sockets 1: with n sockets they sit 360/n apart, counted from the attachment in the "
          "hand (n = 5..12); the evenly spaced ring is the minimum-energy one",
          "[socket-count][frames][part][gate1]") {
  for (std::size_t n = 5; n <= 12; ++n) {
    for (const Handedness hand : {Handedness::Right, Handedness::Left}) {
      for (const float turn : {0.0f, 0.7f, -2.4f}) {
        CAPTURE(n, static_cast<int>(hand), turn);
        const evolab::SocketFrame frame{turn, hand, n};
        const float sign = evolab::countSign(hand);
        CHECK(sameAngle(evolab::socketLinkTurn(frame, 0), turn));  // socket 0: the attachment
        for (std::size_t i = 0; i < n; ++i) {
          const auto s = static_cast<std::uint8_t>(i);
          const float expected = turn + sign * static_cast<float>(i) * kTwoPi / static_cast<float>(n);
          CHECK(sameAngle(evolab::socketLinkTurn(frame, s), expected));
          CHECK(sameAngle(evolab::socketLocalTurn(s, n),
                          static_cast<float>(i) * kTwoPi / static_cast<float>(n)));
          // Neighbours along the count are one spacing apart, in the hand's direction.
          const auto next = evolab::socketAlongCount(s, 1, n);
          CHECK(next == (i + 1) % n);
          CHECK(sameAngle(evolab::socketLinkTurn(frame, next) - evolab::socketLinkTurn(frame, s),
                          sign * kTwoPi / static_cast<float>(n)));
          // A direction is read back as its socket.
          CHECK(evolab::nearestFreeSocket(evolab::linkToLocalTurn(frame, expected), n, nullptr) == s);
        }
      }
    }
    // Membrane physics (mutually repelling sites, socket 0 pinned by the attachment): moving any
    // other site off the even ring raises the energy.
    std::vector<double> even;
    for (std::size_t i = 0; i < n; ++i) {
      even.push_back(static_cast<double>(evolab::socketLocalTurn(static_cast<std::uint8_t>(i), n)));
    }
    const double e0 = ringEnergy(even);
    for (std::size_t i = 1; i < n; ++i) {
      for (const double d : {-0.05, 0.05}) {
        std::vector<double> moved = even;
        moved[i] += d;
        CHECK(ringEnergy(moved) > e0);
      }
    }
  }
  // The base count is the 8 of before, to the bit (gen-0's geometry is unchanged).
  for (std::uint8_t s = 0; s < 8; ++s) {
    CHECK(evolab::socketLocalTurn(s, kBase) ==
          static_cast<float>(s) * evolab::kWorldHubSocketSeparationRad);
  }

  // In a genome and a body: the kite's mouth at n = 5..12 counts its sockets that way, its
  // bonds keep their sockets (renumbered), and each cell hanging off it faces its socket.
  const Genome kite = evolab::gen0KiteGenome();
  for (std::size_t n = 5; n <= 12; ++n) {
    for (const Handedness hand : {Handedness::Right, Handedness::Left}) {
      CAPTURE(n, static_cast<int>(hand));
      Genome g = kite;
      g.organism.handedness = hand;
      setCount(g, M, n);
      checkSized(g);
      const evolab::GenomeFrames frames = evolab::genomeFrames(g);
      const evolab::SocketFrame mFrame = evolab::locusSocketFrame(g, frames, M);
      CHECK(mFrame.count == n);
      for (const evolab::LocusFrame& f : frames) {
        if (f.parentId != M) {
          continue;
        }
        const std::uint8_t s = socketAt(g, M, f.locusId);
        REQUIRE(s < n);
        CHECK(sameAngle(f.frame.turn, evolab::socketLinkTurn(mFrame, s) + 3.14159265f, 1.0e-4f));
      }
      const evolab::Organism body = evolab::buildBodyFromGenome(g);
      CHECK(evolab::socketCount(*body.findNode(M)) == n);
      CHECK(evolab::cellSocketFrame(*body.findNode(M)).count == n);
    }
  }
}

TEST_CASE("sockets 2: duplication, insertion and deletion of a socket: each at the structural "
          "dial with the structural mix, exact at rate 0; socket 0 and held sockets are never "
          "deleted",
          "[socket-count][genome][part][gate1]") {
  const float s = evolab::misalignmentRate(evolab::kEntropyRate);
  REQUIRE(s == evolab::kEntropyRate);
  Room room;
  const Genome germ = evolab::extractGenome(*room.camper());

  SECTION("rate 0: every socket list is copied exactly, and no draw is made for it") {
    for (int k = 0; k < 300; ++k) {
      evolab::Rng rng(static_cast<std::uint64_t>(k) + 1);
      evolab::GenomeCopyReport report;
      // (Jitter on: read in the germ's frames, D98, since a jittered side may re-count P or C.)
      const Genome c = evolab::testsupport::inSourceFrames(
          evolab::copyGenomeWithEntropy(
              germ, rng, {evolab::chaosJitterRate(evolab::kEntropyRate), 0.0f}, {}, &report),
          germ);
      CHECK(report.socketListsChanged.empty());
      for (const evolab::LocusGenes& l : germ.loci) {
        CHECK(evolab::genomeLocusGenes(c, l.locusId)->socketTypes == l.socketTypes);
      }
      CHECK(c.fruiting.placenta.cell.socketTypes == germ.fruiting.placenta.cell.socketTypes);
      // Its draws are the copy's last: at structural rate 0 the stream ends where it did.
      evolab::Rng a(static_cast<std::uint64_t>(k) + 1);
      evolab::Rng b(static_cast<std::uint64_t>(k) + 1);
      Genome x = germ;
      evolab::applySocketCountErrors(x, 0.0f, a);
      CHECK(a.unit() == b.unit());
    }
  }

  SECTION("at the dial: one chance per socket of every cell, the op drawn with the structural "
          "mix; deletions of socket 0 or of a held socket are lost") {
    constexpr int kCopies = 6000;
    long trials = 0;
    long events = 0;
    long deletions = 0;
    long lost = 0;
    long duplications = 0;
    long insertions = 0;
    long undeletable = 0;  // per copy: socket 0 of each cell and every held socket
    int builtChanged = 0;   // copies with a changed socket list built as if born (D188)
    int unbornChanged = 0;  // and not born
    for (const evolab::LocusGenes& l : germ.loci) {
      for (std::size_t k = 0; k < l.socketTypes.size(); ++k) {
        undeletable += k == 0 || occupied(germ, l.locusId, static_cast<std::uint8_t>(k)) ? 1 : 0;
      }
    }
    evolab::PlacentaSockets planned;
    REQUIRE(evolab::plannedPlacentaSockets(germ, planned));
    undeletable += planned.cord == planned.feed ? 1 : 2;
    long sockets = static_cast<long>(germ.fruiting.placenta.cell.socketTypes.size());
    for (const evolab::LocusGenes& l : germ.loci) {
      sockets += static_cast<long>(l.socketTypes.size());
    }
    REQUIRE(sockets == 40);
    for (int k = 0; k < kCopies; ++k) {
      Genome g = germ;
      evolab::Rng rng(static_cast<std::uint64_t>(k) + 5001);
      evolab::GenomeCopyReport report;
      evolab::applySocketCountErrors(g, s, rng, &report);
      trials += sockets;
      const long d = report.socketsDeleted + report.socketDeletionsLost;
      events += d + report.socketsDuplicated + report.socketsInserted;
      deletions += d;
      lost += report.socketDeletionsLost;
      duplications += report.socketsDuplicated;
      insertions += report.socketsInserted;
      checkSized(g);
      // The counts add up, cell by cell (one op per source socket).
      long grown = static_cast<long>(g.fruiting.placenta.cell.socketTypes.size()) - 8;
      for (const evolab::LocusGenes& l : g.loci) {
        grown += static_cast<long>(l.socketTypes.size()) - 8;
      }
      CHECK(grown == report.socketsDuplicated + report.socketsInserted - report.socketsDeleted);
      // D188 (Paul 2026-12-04): a socket-count change that moves where the program's relative
      // pointer turns land is the mutation's effect ("a failure of geometry", like a GROW with no
      // room). So the program then grows and wires by each cell's new count, whatever body that
      // makes: every growth of its dry run is on a socket of its parent's new count, and the body
      // it builds as if born (when it is born) has every axon end in a socket of its cell's new
      // count, each bone radially out of its source socket at 360/n (D100, D185). (Until D188 this
      // asserted that every cell kept its attachment bond in socket 0, the old body.)
      for (const evolab::ProgramGrowth& growth : evolab::programGrowths(g)) {
        if (growth.parentId != 0) {
          CHECK(growth.parentSocket < genes(g, growth.parentId)->socketTypes.size());
        }
      }
      if (!report.socketListsChanged.empty() && builtChanged + unbornChanged < 400) {
        evolab::Organism body;
        if (evolab::build::buildAsIfBorn(body, g, 0.0f, 0.0f, 0.0f, false, 0.0f).built) {
          ++builtChanged;
          for (const evolab::NeuralAxon& a : body.neuralAxons) {
            const evolab::SkeletonNode* src = body.findNode(a.srcNodeId);
            REQUIRE(src != nullptr);
            CHECK(src->socketTypes.size() == genes(g, src->id)->socketTypes.size());
            CHECK(a.srcSocket < evolab::socketCount(*src));
            CHECK(a.boneAngle == evolab::radialBoneTurn(a.srcSocket, evolab::socketCount(*src)));
            if (const evolab::SkeletonNode* dst = body.findNode(a.dstNodeId)) {
              CHECK(a.dstSocket < evolab::socketCount(*dst));
            }
          }
        } else {
          ++unbornChanged;
        }
      }
      // Every bond still sits on a junction.
      for (const evolab::AxonGenes& a : g.axons) {
        CHECK(evolab::genomeLocusGenes(g, a.srcLocusId)->socketTypes[a.srcSocket] ==
              SocketType::Junction);
      }
    }
    std::cout << "[sockets 2] " << kCopies << " copies of the 40 sockets: events " << events << "/"
              << trials << ", deletions " << deletions << " (lost " << lost
              << "), duplications " << duplications << ", insertions " << insertions
              << "; changed copies built as if born " << builtChanged << ", not born "
              << unbornChanged << '\n';
    CHECK(builtChanged > 0);
    CHECK(binomialOk(events, trials, s));
    CHECK(binomialOk(deletions, events, 0.50));
    CHECK(binomialOk(duplications, events, 0.35));
    CHECK(binomialOk(insertions, events, 0.15));
    // A deletion lands on a socket that cannot go (socket 0 or a held one) with the share of such
    // sockets: on the kite 15 of 40 (M's empty 0, the 12 bond ends, the placenta's cord and feed).
    CHECK(binomialOk(lost, deletions, static_cast<double>(undeletable) / static_cast<double>(sockets)));
  }

  SECTION("duplication: a copy of socket k at k + 1, with its type and template entries; ends "
          "after it are renumbered, socket 0 stays") {
    Genome g = germ;
    const evolab::SocketTypes& cTypes = genes(g, C)->socketTypes;
    const auto siteAt = std::find(cTypes.begin(), cTypes.end(), SocketType::BudSite);
    REQUIRE(siteAt != cTypes.end());
    const auto site = static_cast<std::uint8_t>(siteAt - cTypes.begin());
    const evolab::LocusGenes before = *genes(g, C);
    const Genome g0 = g;
    REQUIRE(evolab::duplicateLocusSocket(g, C, site));
    const evolab::LocusGenes& after = *genes(g, C);
    REQUIRE(after.socketTypes.size() == kBase + 1);
    CHECK(after.socketTypes[site] == SocketType::BudSite);
    CHECK(after.socketTypes[site + 1] == SocketType::BudSite);  // the copy: two bud sites
    for (std::size_t t = 0; t < after.energyRegister.templates.size(); ++t) {
      const evolab::RegisterTemplate& b = before.energyRegister.templates[t];
      const evolab::RegisterTemplate& a = after.energyRegister.templates[t];
      CHECK(a.drive[site + 1] == b.drive[site]);
      CHECK(a.expected[1 + site + 1] == b.expected[1 + site]);  // D202 (D165: pattern)
      CHECK(a.care[1 + site + 1] == b.care[1 + site]);
      CHECK(a.expected[evolab::kRegisterOwnSlot] == b.expected[evolab::kRegisterOwnSlot]);
      CHECK(a.care[evolab::kRegisterOwnSlot] == b.care[evolab::kRegisterOwnSlot]);
      for (std::size_t k = 0; k < kBase; ++k) {
        const std::size_t now = k <= site ? k : k + 1;
        CHECK(a.drive[now] == b.drive[k]);
        CHECK(a.expected[1 + now] == b.expected[1 + k]);
        CHECK(a.care[1 + now] == b.care[1 + k]);
      }
    }
    for (std::size_t i = 0; i < g.axons.size(); ++i) {
      const evolab::AxonGenes& was = g0.axons[i];
      const evolab::AxonGenes& now = g.axons[i];
      if (was.srcLocusId == C) {
        CHECK(now.srcSocket == (was.srcSocket <= site ? was.srcSocket : was.srcSocket + 1));
      }
      if (was.dstLocusId == C) {
        CHECK(now.dstSocket == (was.dstSocket <= site ? was.dstSocket : was.dstSocket + 1));
      }
    }
    for (const evolab::LocusFrame& f : evolab::genomeFrames(g)) {
      if (f.locusId == C) {
        CHECK(socketAt(g, C, f.parentId) == 0);  // C's attachment stays in its socket 0
      }
    }
    checkSized(g);
    // Its geometry: C's bonds after the site turned to their new angles; nothing hangs off C on
    // the kite, so no limb swings.
    CHECK(genes(g, C)->socketTypes.size() == kBase + 1);
  }

  SECTION("insertion: a fresh socket at k + 1, drive 0 in every template, its expected value "
          "on the byte scale, its type one of the four with equal odds") {
    constexpr int kDraws = 8000;
    long byType[4] = {0, 0, 0, 0};
    for (int k = 0; k < kDraws; ++k) {
      Genome g = germ;
      evolab::Rng rng(static_cast<std::uint64_t>(k) + 9);
      const std::uint8_t at = static_cast<std::uint8_t>(k % 8);
      const evolab::LocusGenes before = *genes(g, M);
      REQUIRE(evolab::insertLocusSocket(g, M, at, rng));
      const evolab::LocusGenes& after = *genes(g, M);
      REQUIRE(after.socketTypes.size() == kBase + 1);
      ++byType[static_cast<int>(after.socketTypes[at + 1])];
      for (std::size_t t = 0; t < after.energyRegister.templates.size(); ++t) {
        const evolab::RegisterTemplate& a = after.energyRegister.templates[t];
        CHECK(a.drive[at + 1] == 0.0f);
        // D165: a fresh socket's pattern is random bits, its care 0 (was: an expected level on
        // the scale).
        CHECK(a.expected[1 + at + 1] ==
              evolab::levelsFromBits(evolab::bitsFromLevels(a.expected[1 + at + 1])));  // D202
        CHECK(a.care[1 + at + 1] == evolab::SenseLevels{});
        CHECK(a.drive[at] == before.energyRegister.templates[t].drive[at]);
      }
      CHECK(after.socketTypes[0] == before.socketTypes[0]);
      if (k < 16) {
        checkSized(g);
      }
    }
    for (int t = 0; t < 4; ++t) {
      INFO("type " << t << ": " << byType[t]);
      CHECK(binomialOk(byType[t], kDraws, 0.25));
    }
  }

  SECTION("deletion: an empty socket goes and the ends after it are renumbered; socket 0 and a "
          "held socket stay") {
    Genome g = germ;
    // M's empty sockets: those no end holds (socket 0, facing the placenta, among them).
    std::vector<std::uint8_t> empty;
    for (std::uint8_t k = 0; k < kBase; ++k) {
      if (!occupied(g, M, k)) {
        empty.push_back(k);
      }
    }
    REQUIRE(empty.size() >= 3);
    REQUIRE(empty.front() == 0);
    const Genome g0 = g;
    CHECK_FALSE(evolab::deleteLocusSocket(g, M, 0));  // the attachment
    const std::uint8_t held = socketAt(g, M, A);
    CHECK_FALSE(evolab::deleteLocusSocket(g, M, held));  // a bond's socket
    CHECK(genes(g, M)->socketTypes == genes(const_cast<Genome&>(g0), M)->socketTypes);
    const std::uint8_t gone = empty[1];
    REQUIRE(evolab::deleteLocusSocket(g, M, gone));
    CHECK(genes(g, M)->socketTypes.size() == kBase - 1);
    for (std::size_t i = 0; i < g.axons.size(); ++i) {
      const evolab::AxonGenes& was = g0.axons[i];
      const evolab::AxonGenes& now = g.axons[i];
      if (was.srcLocusId == M) {
        CHECK(now.srcSocket == (was.srcSocket < gone ? was.srcSocket : was.srcSocket - 1));
      }
      if (was.dstLocusId == M) {
        CHECK(now.dstSocket == (was.dstSocket < gone ? was.dstSocket : was.dstSocket - 1));
      }
    }
    checkSized(g);
    // Down to the attachment alone is structural, not a cap: a lone cell keeps socket 0.
    Genome lone;
    lone.morphology.loci = {{1, evolab::NeuronType::Mouth}};
    evolab::LocusGenes l;
    l.locusId = 1;
    lone.loci = {l};
    for (int k = 7; k >= 1; --k) {
      REQUIRE(evolab::deleteLocusSocket(lone, 1, static_cast<std::uint8_t>(k)));
    }
    CHECK(lone.loci.front().socketTypes.size() == 1);
    CHECK_FALSE(evolab::deleteLocusSocket(lone, 1, 0));
    // Many copies at a high rate never take a cell below 1 socket.
    for (int k = 0; k < 200; ++k) {
      Genome x = lone;
      evolab::Rng rng(static_cast<std::uint64_t>(k) + 3);
      for (int gen = 0; gen < 20; ++gen) {
        evolab::applySocketCountErrors(x, 0.5f, rng);
      }
      CHECK(x.loci.front().socketTypes.size() >= 1);
    }
  }
}

TEST_CASE("sockets 3: every socket pays the entropy rate a tick, so the rent scales with the count",
          "[socket-count][rent][upkeep][part][gate1]") {
  for (std::size_t n = 1; n <= 16; ++n) {
    evolab::SkeletonNode cell;
    cell.socketTypes = evolab::allVents(n);
    CHECK(evolab::stem::socketRentPerTick(cell, evolab::kEntropyRate) ==
          Catch::Approx(static_cast<double>(n) * evolab::kEntropyRate));
    // D162: and touch's rent, a cheap specialty of every live cell.
    const double touchRent = evolab::kStemCellBasalCostPerTick *
                             evolab::capacity::specialtySize(cell, 0, evolab::kEntropyRate).touch;
    CHECK(evolab::stem::cellBasalPerTick(cell, evolab::kEntropyRate) ==
          Catch::Approx(evolab::kStemCellBasalCostPerTick +
                        static_cast<double>(n) * evolab::kEntropyRate + touchRent));
  }
  // Paid, by a lone plain cell (no axon, no register, no taste), as rent 5 measures the base.
  for (const std::size_t n : {std::size_t{5}, std::size_t{12}}) {
    evolab::Organism o;
    o.id = 1;
    o.alive = true;
    evolab::SkeletonNode node;
    node.id = 1;
    node.neuron = evolab::NeuronType::None;
    node.alive = true;
    node.tasteRadiusFactor = 0.0f;
    node.socketTypes = evolab::allVents(n);
    node.store.assign(200000, evolab::kNeuronConfidenceNeutral);
    node.ledgerBirthIn = node.store.size();
    o.nodes = {node};
    o.rootNodeId = 1;
    o.ledgerEndowment = node.store.size();
    evolab::EnergonField field(42);
    evolab::Rng rng(17);
    constexpr int kTicks = 40000;
    int bad = 0;
    for (int t = 0; t < kTicks; ++t) {
      evolab::stem::payUpkeep(o, field, evolab::kEntropyRate, rng);
      bad += evolab::stem::ledgerImbalancedNodes(o);
    }
    const double perTick =
        static_cast<double>(o.nodes.front().ledgerSpent) / static_cast<double>(kTicks);
    // D162: less touch's rent (a cheap specialty of every live cell, in the basal).
    const double rent = perTick - static_cast<double>(evolab::kStemCellBasalCostPerTick) -
                        evolab::kStemCellBasalCostPerTick *
                            evolab::capacity::specialtySize(node, 0, evolab::kEntropyRate).touch;
    std::cout << "[sockets 3] lone cell with " << n << " sockets pays " << rent << " a tick\n";
    CHECK(bad == 0);
    CHECK(rent == Catch::Approx(static_cast<double>(n) * evolab::kEntropyRate).margin(0.01));
  }
  // Built from a genome: the cell has its genome's count and pays for it.
  Genome g = evolab::gen0KiteGenome();
  setCount(g, C, 11);
  const evolab::Organism body = evolab::buildBodyFromGenome(g);
  CHECK(evolab::stem::socketRentPerTick(*body.findNode(C), evolab::kEntropyRate) ==
        Catch::Approx(11.0 * evolab::kEntropyRate));
  CHECK(evolab::stem::socketRentPerTick(*body.findNode(M), evolab::kEntropyRate) ==
        Catch::Approx(8.0 * evolab::kEntropyRate));
}

namespace {

// Gestation, statically (hand 5's measurement): the bud genome replaced by `genome`, the placenta
// given every step's store, every step tried. Returns the number of cells placed.
struct Gestation {
  evolab::Organism mother;
  bool blocked = false;
  int placed = 0;
  std::vector<evolab::Organism> afterStep;  // the mother right after each placed step
};

Gestation gestate(const evolab::Organism& parent, const Genome& genome, std::uint64_t seed) {
  Gestation out;
  out.mother = parent;
  evolab::Rng rng(seed);
  evolab::ParthenogenesisPassOptions options;
  options.forceBudStart = true;
  options.copyRates = evolab::GenomeCopyRates{0.0f, 0.0f};
  REQUIRE(evolab::initiateBud(out.mother, C, kCell, 0, evolab::kEntropyRate, rng, options));
  out.mother.buds.front().genome = genome;
  const std::uint32_t placentaId = out.mother.buds.front().placentaNodeId;
  while (!evolab::budPlanComplete(out.mother.buds.front())) {
    // Booked as a birth credit (D236: the placenta now stays on the parent after the release,
    // withdrawn up its cord, so its own ledger is read; unbooked, it did not balance).
    {
      evolab::SkeletonNode& placenta = *out.mother.findNode(placentaId);
      const std::size_t held = placenta.store.size();
      placenta.store.assign(2000000, evolab::kNeuronConfidenceNeutral);
      placenta.ledgerBirthIn += placenta.store.size() - held;
    }
    bool blocked = false;
    if (!evolab::testsupport::growNextBudCell(out.mother, 0, evolab::kEntropyRate, rng, &blocked)) {
      out.blocked = blocked;
      break;
    }
    ++out.placed;
    out.afterStep.push_back(out.mother);
  }
  return out;
}

// Every pair of the bud's cells (and the placenta) is a diameter apart, less the touch tolerance.
int overlappingPairs(const evolab::Organism& mother) {
  const evolab::BudState& bud = mother.buds.front();
  std::vector<const evolab::SkeletonNode*> cells;
  for (std::uint32_t id : bud.builtNodeIds) {
    if (id != 0) {
      cells.push_back(mother.findNode(id));
    }
  }
  cells.push_back(mother.findNode(bud.placentaNodeId));
  int bad = 0;
  for (std::size_t i = 0; i < cells.size(); ++i) {
    for (std::size_t j = i + 1; j < cells.size(); ++j) {
      bad += std::hypot(cells[i]->worldX - cells[j]->worldX, cells[i]->worldZ - cells[j]->worldZ) <
                     kDiameter - kTouch
                 ? 1
                 : 0;
    }
  }
  return bad;
}

}  // namespace

TEST_CASE("sockets 4: a count change swings the bonds to the new angles and the plan follows; "
          "placement still needs room",
          "[socket-count][growth][budding][part][gate1]") {
  Room room;
  const evolab::Organism parent = *room.camper();
  const Genome germ = evolab::extractGenome(parent);

  SECTION("the plan: each cell hanging off M at its socket's new angle, for n = 5..12, both hands") {
    // The unjittered kite: every bone along its socket, so the directions are exact.
    const Genome kite = evolab::gen0KiteGenome();
    for (std::size_t n = 5; n <= 12; ++n) {
      for (const Handedness hand : {Handedness::Right, Handedness::Left}) {
        CAPTURE(n, static_cast<int>(hand));
        Genome g = kite;
        g.organism.handedness = hand;
        const evolab::GenomeFrames before = evolab::genomeFrames(g);
        setCount(g, M, n);
        const evolab::GenomeFrames frames = evolab::genomeFrames(g);
        const evolab::SocketFrame mFrame = evolab::locusSocketFrame(g, frames, M);
        CHECK(mFrame.count == n);
        for (const evolab::LocusFrame& f : frames) {
          if (f.parentId != M) {
            continue;
          }
          INFO("cell " << f.locusId);
          // Where a build step places it (planBuildAttach, the rule gestation uses): off M along
          // the socket that holds its bond, at that socket's new angle.
          const evolab::BuildAttach attach = evolab::planBuildAttach(
              g, f.locusId, [](std::uint32_t id) { return id == M ? M : 0u; });
          REQUIRE(attach.found);
          CHECK(attach.attachLocusId == M);
          const std::uint8_t s = socketAt(g, M, f.locusId);
          CHECK(sameAngle(attach.turn, evolab::socketLinkTurn(mFrame, s), 1.0e-4f));
          // Its frame faces that socket, so its own genes turn with it (a rigid swing).
          CHECK(sameAngle(f.frame.turn, evolab::socketLinkTurn(mFrame, s) + 3.14159265f, 1.0e-4f));
          // The tree is lengths only: the same cells hang off M as before.
          CHECK(evolab::findLocusFrame(before, f.locusId)->parentId == M);
        }
      }
    }
  }

  SECTION("a rim with room builds at the new angles (M at 7 sockets); a crowded rim waits for "
          "room at placement (M at 16: its bonds 22.5 degrees apart, under D49's 57)") {
    Genome seven = germ;
    setCount(seven, M, 7);
    const Gestation built = gestate(parent, seven, 3);
    CHECK_FALSE(built.blocked);
    CHECK(built.placed == 4);
    CHECK(overlappingPairs(built.mother) == 0);
    // Each cell off M is placed along M's socket at its new angle (checked on the step that
    // places it; the held loop bones then settle the body, D79).
    const evolab::BudState& bud = built.mother.buds.front();
    std::map<std::uint32_t, std::uint32_t> node;  // locus -> bud cell
    for (std::size_t i = 0; i < bud.builtNodeIds.size(); ++i) {
      node[bud.genome.morphology.loci[i].nodeId] = bud.builtNodeIds[i];
    }
    CHECK(evolab::socketCount(*built.mother.findNode(node[M])) == 7);
    int checkedPlacements = 0;
    for (const evolab::LocusFrame& f : evolab::genomeFrames(seven)) {
      if (f.parentId != M) {
        continue;
      }
      const auto step = static_cast<std::size_t>(
          std::find(bud.genome.fruiting.buildOrder.begin(), bud.genome.fruiting.buildOrder.end(),
                    f.locusId) -
          bud.genome.fruiting.buildOrder.begin());
      REQUIRE(step < built.afterStep.size());
      const evolab::Organism& at = built.afterStep[step];
      const evolab::SkeletonNode& m = *at.findNode(node[M]);
      const evolab::SkeletonNode& x = *at.findNode(node[f.locusId]);
      const float world = std::atan2(x.worldX - m.worldX, x.worldZ - m.worldZ);
      const float socket = evolab::frameTurnToWorldDirection(
          at, m.id, evolab::socketLinkTurn(evolab::cellSocketFrame(m), socketAt(seven, M, f.locusId)));
      INFO("cell " << f.locusId << " placed at step " << step);
      // Within the parent's spawn jitter on a derived bone's direction (0.05 rad, D98 (b)).
      CHECK(sameAngle(world, socket, 0.06f));
      ++checkedPlacements;
    }
    CHECK(checkedPlacements >= 1);  // (on this parent P and C hang off A: the whole limb swings)

    Genome sixteen = germ;
    setCount(sixteen, M, 16);
    const Gestation crowded = gestate(parent, sixteen, 3);
    std::cout << "[sockets 4] M at 7 sockets: placed " << built.placed << ", blocked "
              << built.blocked << "; M at 16: placed " << crowded.placed << ", blocked "
              << crowded.blocked << '\n';
    CHECK(crowded.blocked);  // the step waits: no room (physics, not a rule)
    CHECK(crowded.placed < 4);
    CHECK(overlappingPairs(crowded.mother) == 0);
  }
}

TEST_CASE("sockets 5: gen-0 is unchanged: 8 sockets per cell, the same kite",
          "[socket-count][kite][part][gate1]") {
  const Genome kite = evolab::gen0KiteGenome();
  for (const evolab::LocusGenes& l : kite.loci) {
    CHECK(l.socketTypes.size() == kBase);
  }
  CHECK(kite.fruiting.placenta.cell.socketTypes.size() == kBase);
  checkSized(kite);
  Room room;
  const evolab::Organism& camper = *room.camper();
  for (const evolab::SkeletonNode& n : camper.nodes) {
    CHECK(evolab::socketCount(n) == kBase);
    for (const evolab::RegisterTemplate& t : n.energyRegister.templates) {
      CHECK(t.drive.size() == kBase);
      CHECK(t.expected.size() == evolab::kRegisterInputSlots);  // D202 (D165: pattern)
      CHECK(t.care.size() == evolab::kRegisterInputSlots);
    }
  }
  const Genome germ = evolab::extractGenome(camper);
  checkSized(germ);
  // A copy whose socket-count draws all miss keeps every count at 8.
  int none = 0;
  for (int k = 0; k < 400; ++k) {
    evolab::Rng rng(static_cast<std::uint64_t>(k) + 77);
    evolab::GenomeCopyReport report;
    const Genome c = evolab::copyGenomeWithEntropy(
        germ, rng, evolab::worldCopyRates(evolab::kEntropyRate), {}, &report);
    checkSized(c);
    if (!report.socketListsChanged.empty()) {
      continue;
    }
    ++none;
    for (const evolab::LocusGenes& l : c.loci) {
      CHECK(l.socketTypes.size() == kBase);
    }
    CHECK(c.fruiting.placenta.cell.socketTypes.size() == kBase);
  }
  CHECK(none > 100);
}

TEST_CASE("sockets 6: a body with other counts keeps its ledger and is deterministic; a child with "
          "them is born with energy conserved",
          "[socket-count][budding][part][gate1]") {
  SECTION("born: M at 7 sockets, C at 9; the child's cells carry the genome's counts") {
    Room room;
    const evolab::Organism parent = *room.camper();
    Genome g = evolab::extractGenome(parent);
    setCount(g, M, 7);
    setCount(g, C, 9);
    Gestation built = gestate(parent, g, 5);
    REQUIRE(built.placed == 4);
    bool born = false;
    for (int attempt = 0; attempt < 40 && !born; ++attempt) {
      evolab::Organism mother = built.mother;
      evolab::Rng r(static_cast<std::uint64_t>(attempt) + 91);
      std::vector<evolab::Organism> newborns;
      std::uint32_t nextId = 500;
      if (!evolab::releaseBud(mother, 0, newborns, room.energon, room.world, kCell, kHeight, 10,
                              nextId, r)
               .born) {
        continue;
      }
      born = true;
      REQUIRE(newborns.size() == 1);
      const evolab::Organism& child = newborns.front();
      CHECK(evolab::socketCount(*child.findNode(M)) == 7);
      CHECK(evolab::socketCount(*child.findNode(C)) == 9);
      CHECK(evolab::socketCount(*child.findNode(A)) == kBase);
      checkSized(evolab::extractGenome(child));
      CHECK(evolab::stem::ledgerImbalancedNodes(child) == 0);
      CHECK(evolab::stem::ledgerImbalancedNodes(mother) == 0);
      CHECK(evolab::stem::organismLedgerDrift(mother) + evolab::stem::organismLedgerDrift(child) ==
            evolab::stem::organismLedgerDrift(built.mother));
    }
    CHECK(born);
  }

  SECTION("alive: a fed kite whose cells hold 9, 11 and 12 sockets, 1,000 ticks: drift 0 every "
          "tick, and a second run is bit-identical") {
    // Fixture: the sockets appended at the end of each cell's count (as an insertion after its last
    // socket would: no end is renumbered, every angle moves), on the body itself.
    const auto mutate = [](evolab::Organism& o) {
      const std::map<std::uint32_t, std::size_t> counts = {{M, 9}, {A, 11}, {P, 12}, {C, 9}};
      for (evolab::SkeletonNode& n : o.nodes) {
        const auto it = counts.find(n.id);
        if (it == counts.end()) {
          continue;
        }
        n.socketTypes.resize(it->second, SocketType::Vent);
        for (evolab::RegisterTemplate& t : n.energyRegister.templates) {
          t.drive.resize(it->second, 0.0f);
          t.expected.resize(it->second + 1, evolab::SenseLevels{});  // D202 (D165: bits)
          t.care.resize(it->second + 1, evolab::SenseLevels{});
        }
      }
    };
    Room tank;
    Room twin;
    mutate(*tank.camper());
    mutate(*twin.camper());
    tank.feedbag.attachFirstCamper(tank.population);
    twin.feedbag.attachFirstCamper(twin.population);
    const std::int64_t drift0 = tank.population.energyAudit().drift();
    CHECK(drift0 == 0);
    int diverged = 0;
    int driftMoved = 0;
    int ledgerBad = 0;
    for (int t = 0; t < 1000; ++t) {
      tank.step();
      twin.step();
      driftMoved += tank.population.energyAudit().drift() != drift0 ? 1 : 0;
      diverged += evolab::testsupport::worldStateHash(tank.population, tank.energon) !=
                          evolab::testsupport::worldStateHash(twin.population, twin.energon)
                      ? 1
                      : 0;
      for (const evolab::Organism& o : tank.population.organisms()) {
        ledgerBad += evolab::stem::ledgerImbalancedNodes(o);
      }
    }
    const evolab::Organism* camper = tank.camper();
    REQUIRE(camper != nullptr);
    std::cout << "[sockets 6] 1000 ticks: alive " << camper->alive << ", drift moved "
              << driftMoved << ", diverged " << diverged << '\n';
    CHECK(camper->alive);
    CHECK(evolab::socketCount(*camper->findNode(P)) == 12);
    CHECK(evolab::stem::socketRentPerTick(*camper->findNode(P), evolab::kEntropyRate) ==
          Catch::Approx(12.0 * evolab::kEntropyRate));
    CHECK(driftMoved == 0);
    CHECK(diverged == 0);
    CHECK(ledgerBad == 0);
    checkSized(evolab::extractGenome(*camper));
  }
}

TEST_CASE("sockets 7: 2,000 gen-0 bud copies: how many children have a socket count other than 8, "
          "and how many of those plans can be built",
          "[socket-count][budding][growth][part][.aspire]") {
  // hand 5's static gestation (forced start at the computer's bud site, world rates, the parent at
  // rest, every step tried with the store given), counted by the copies' socket counts.
  Room room;
  const evolab::Organism parent = *room.camper();
  const Genome germ = evolab::extractGenome(parent);
  const evolab::PlacentaPlan placenta{true,
                                      evolab::testsupport::budSiteSocket(parent, parent.computerNodeId)};
  int otherCount = 0;           // children with a cell (or placenta) not at 8
  int otherCountLoci = 0;       // children with a body cell not at 8
  int otherBuilt = 0;           // of otherCount, plans built to the end
  int otherBlocked = 0;
  int eightBuilt = 0;
  int eightBlocked = 0;
  int swungByCount = 0;
  int swungBlocked = 0;      // of swungByCount, plans with a blocked step
  int placentaOnly = 0;      // children whose only other count is the placenta's
  int placentaOnlyBlocked = 0;
  int overlaps = 0;
  std::map<std::size_t, int> cellsByCount;
  for (int seed = 1; seed <= 2000; ++seed) {
    evolab::Organism m = parent;
    evolab::Rng rng(static_cast<std::uint64_t>(seed));
    evolab::ParthenogenesisPassOptions options;
    options.forceBudStart = true;
    evolab::GenomeCopyReport report;
    {
      evolab::Rng same(static_cast<std::uint64_t>(seed));
      evolab::copyGenomeWithEntropy(germ, same, evolab::worldCopyRates(evolab::kEntropyRate),
                                    placenta, &report);
    }
    REQUIRE(evolab::initiateBud(m, m.computerNodeId, kCell, 0, evolab::kEntropyRate, rng, options));
    const Genome g = m.buds.front().genome;
    checkSized(g);
    bool other = g.fruiting.placenta.cell.socketTypes.size() != kBase;
    bool otherLoci = false;
    for (const evolab::LocusGenes& l : g.loci) {
      ++cellsByCount[l.socketTypes.size()];
      otherLoci = otherLoci || l.socketTypes.size() != kBase;
    }
    other = other || otherLoci;
    otherCount += other ? 1 : 0;
    otherCountLoci += otherLoci ? 1 : 0;
    swungByCount += report.limbsSwungByCount > 0 ? 1 : 0;
    const std::uint32_t placentaId = m.buds.front().placentaNodeId;
    bool blocked = false;
    while (!evolab::budPlanComplete(m.buds.front())) {
      m.findNode(placentaId)->store.assign(2000000, evolab::kNeuronConfidenceNeutral);
      if (!evolab::testsupport::growNextBudCell(m, 0, evolab::kEntropyRate, rng, &blocked)) {
        break;
      }
    }
    const bool complete = evolab::budPlanComplete(m.buds.front());
    overlaps += overlappingPairs(m);
    swungBlocked += report.limbsSwungByCount > 0 && !complete ? 1 : 0;
    if (other && !otherLoci) {
      ++placentaOnly;
      placentaOnlyBlocked += complete ? 0 : 1;
    }
    if (other) {
      (complete ? otherBuilt : otherBlocked) += 1;
    } else {
      (complete ? eightBuilt : eightBlocked) += 1;
    }
  }
  std::cout << "[sockets 7] 2000 copies: children with a socket count other than 8 " << otherCount
            << " (a body cell " << otherCountLoci << "); of those built " << otherBuilt
            << ", blocked " << otherBlocked << "; at 8 everywhere built " << eightBuilt
            << ", blocked " << eightBlocked << "; copies with a limb swung by a count change "
            << swungByCount << " (blocked " << swungBlocked << "); only the placenta's count "
            << placentaOnly << " (blocked " << placentaOnlyBlocked << "); cells by count:";
  for (const auto& [n, k] : cellsByCount) {
    std::cout << ' ' << n << ':' << k;
  }
  std::cout << '\n';
  CHECK(otherCount > 0);
  CHECK(otherBuilt > 0);
  // Placement respects room: no two cells of any bud overlap.
  CHECK(overlaps == 0);
}
