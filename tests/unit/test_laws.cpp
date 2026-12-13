// The laws (test protocol D87, layer 1; tests/TEST_PLAN.md), 2026-11-28.
//
// Invariants that hold in every test of every layer, each with a dedicated test here:
//   law 1  determinism: the same seed run twice gives the same world, state by state;
//   law 2  order-independence: reordering the organisms before a tick (reversed, or a random
//          permutation) gives the same result;
//   law 3  genome copy census: every Genome field is copied exactly with the entropy off, and at
//          the world's rates each field moves as its copy rule says, at the 3% dial, within
//          statistical bounds; a field added to the Genome without being covered here fails to
//          compile (the walks below unpack every struct with a structured binding of its exact
//          field count);
//   law 3d the census covers the genome file (D59, sim/GenomeIO.hpp): every field of a genome
//          scrambled away from its defaults is saved and loaded back exactly; the scrambler, like
//          the walks and the writer and reader themselves, unpacks every struct with a structured
//          binding of its exact field count, so a field the file does not carry fails to compile
//          or fails this test;
//   law 4  genome only: a child's state holds nothing from its parent except the genome and its
//          starting stores (D54).
// Every bound below is derived from the copy rule or the binomial / uniform variance at the
// dial; none is a recorded number.

#include "support/BudProgram.hpp"
#include "engine/core/kinematics/Math.hpp"

#include "sim/NeuronSignal.hpp"
#include "sim/BarrenWorld.hpp"
#include "sim/CampTopology.hpp"
#include "sim/CellConstants.hpp"
#include "sim/CellPopulation.hpp"
#include "sim/Chaos.hpp"
#include "sim/DayCycle.hpp"
#include "sim/Energon.hpp"
#include "sim/Genome.hpp"
#include "sim/GenomeIO.hpp"
#include "sim/LocalFrames.hpp"
#include "sim/NeuralAxon.hpp"
#include "sim/Organism.hpp"
#include "sim/OrganismKinematicBirth.hpp"
#include "sim/OrganismParthenogenesis.hpp"
#include "sim/SimConfig.hpp"
#include "sim/StemPhysics.hpp"
#include "sim/Tide.hpp"
#include "sim/WorldConstants.hpp"
#include "support/GenomeDerived.hpp"
#include "support/WorldStateHash.hpp"
#include "support/BuildProvision.hpp"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <iostream>
#include <limits>
#include <map>
#include <optional>
#include <random>
#include <set>
#include <string>
#include <tuple>
#include <iterator>
#include <vector>

namespace {

using evolab::NeuronType;
namespace ts = evolab::testsupport;

constexpr float kCell = evolab::kWorldCellSize;
constexpr float kHeight = evolab::kTerrainHeightScale;

// --- World fixture (the I1/I3 world: tides, the vents, day cycle) ------------------------------

struct World {
  evolab::SimConfig config;
  evolab::BarrenWorld world;
  evolab::DayCycle dayCycle;
  evolab::EnergonField energon;
  evolab::CellPopulation cells;

  World(std::uint64_t seed, int campers)
      : config(makeConfig(seed, campers)),
        world(config.seed, config.resolution, evolab::makeTideFromConfig(config)),
        dayCycle(static_cast<float>(evolab::kTicksPerDay)),
        energon(config.seed, makeEnergon(campers)) {
    cells.seedCampers(world, kCell, kHeight, campers, config.seed);
  }

  static evolab::SimConfig makeConfig(std::uint64_t seed, int campers) {
    evolab::SimConfig c;
    c.seed = seed;
    c.camperCount = campers;
    return c;
  }
  static evolab::EnergonConfig makeEnergon(int campers) {
    evolab::EnergonConfig e;
    e.supply = evolab::kSupplySeed;
    e.maxBytes = evolab::energonByteCap(std::max(4000, campers * 100));
    return e;
  }

  void step() {
    world.tick();
    const float sun = dayCycle.sunIntensity(world.tickCount());
    energon.tick(world, kCell, kHeight);
    cells.tick(world, energon, kCell, kHeight, sun);
  }

  // Put the population's organisms in the order given by ids (whole objects swapped, ids with
  // them).
  void reorderOrganisms(const std::vector<std::uint32_t>& ids) {
    for (std::size_t i = 0; i < ids.size(); ++i) {
      evolab::Organism& at = *cells.findById(cells.organisms()[i].id);
      if (at.id != ids[i]) {
        std::swap(at, *cells.findById(ids[i]));
      }
    }
  }
  std::vector<std::uint32_t> organismIds() const {
    std::vector<std::uint32_t> ids;
    for (const evolab::Organism& o : cells.organisms()) {
      ids.push_back(o.id);
    }
    return ids;
  }
  // Reverse the order of the population's organisms.
  void reverseOrganisms() {
    std::vector<std::uint32_t> ids = organismIds();
    std::reverse(ids.begin(), ids.end());
    reorderOrganisms(ids);
  }
  // A random permutation of the population's organisms (the caller's stream).
  void shuffleOrganisms(std::mt19937& rng) {
    std::vector<std::uint32_t> ids = organismIds();
    std::shuffle(ids.begin(), ids.end(), rng);
    reorderOrganisms(ids);
  }
};

struct DeterminismRun {
  int ticks = 0;
  int diverged = 0;
  int firstDiverged = -1;
  std::int64_t driftAbs = 0;
  int organismsAtEnd = 0;
};

DeterminismRun runTwice(std::uint64_t seed, int campers, int ticks, int compareEvery = 1) {
  World a(seed, campers);
  World b(seed, campers);
  DeterminismRun run;
  if (ts::worldStateHash(a.cells, a.energon) != ts::worldStateHash(b.cells, b.energon)) {
    // Diagnostic: which part of two freshly built worlds differs.
    const auto ha = ts::organismsById(a.cells);
    const auto hb = ts::organismsById(b.cells);
    std::cout << "[law 1] built worlds differ: organisms " << ha.size() << "/" << hb.size()
              << " sameOrganisms=" << (ha == hb)
              << " sameField=" << (ts::fieldStateHash(a.energon) == ts::fieldStateHash(b.energon))
              << " blobs " << a.energon.blobs().size() << "/" << b.energon.blobs().size();
    for (const auto& [id, h] : ha) {
      if (hb.count(id) == 0 || hb.at(id) != h) {
        const evolab::Organism& x = *a.cells.findById(id);
        const evolab::Organism* y = b.cells.findById(id);
        std::cout << " | organism " << id;
        if (y != nullptr) {
          for (std::size_t k = 0; k < std::min(x.neuralAxons.size(), y->neuralAxons.size()); ++k) {
            if (x.neuralAxons[k].id != y->neuralAxons[k].id) {
              std::cout << " axon[" << k << "].id " << x.neuralAxons[k].id << "/"
                        << y->neuralAxons[k].id;
              break;
            }
          }
          for (std::size_t k = 0; k < std::min(x.nodes.size(), y->nodes.size()); ++k) {
            ts::StateHasher p;
            ts::StateHasher q;
            ts::hashNode(p, x.nodes[k]);
            ts::hashNode(q, y->nodes[k]);
            if (p.digest() != q.digest()) {
              const auto& n = x.nodes[k];
              const auto& m = y->nodes[k];
              std::cout << " node[" << k << "] differs: act " << n.activation << "/" << m.activation
                        << " mean " << n.energyMean << "/" << m.energyMean << " sal "
                        << n.tasteSalience << "/" << m.tasteSalience << " pi "
                        << n.perceptIntensity << "/" << m.perceptIntensity << " match "
                        << n.lastMatch << "/" << m.lastMatch << " tmpl " << n.lastTemplate << "/"
                        << m.lastTemplate << " y " << n.worldY << "/" << m.worldY << " res "
                        << n.actuatorResistance << "/" << m.actuatorResistance;
            }
          }
          for (std::size_t k = 0; k < std::min(x.neuralAxons.size(), y->neuralAxons.size()); ++k) {
            ts::StateHasher p;
            ts::StateHasher q;
            ts::hashAxon(p, x.neuralAxons[k]);
            ts::hashAxon(q, y->neuralAxons[k]);
            if (p.digest() != q.digest()) {
              const auto& n = x.neuralAxons[k];
              const auto& m = y->neuralAxons[k];
              std::cout << " axon[" << k << "] differs: pre " << n.preMean << "/" << m.preMean
                        << " elig " << n.eligibility << "/" << m.eligibility << " drive "
                        << n.lastDrive << "/"
                        << m.lastDrive;
            }
          }
          std::cout << " yaw " << x.bodyDynamics.rootWorldYaw << "/" << y->bodyDynamics.rootWorldYaw
                    << " yawRate " << x.bodyDynamics.rootYawRate << "/"
                    << y->bodyDynamics.rootYawRate << " vel " << x.bodyDynamics.rootVelX << "/"
                    << y->bodyDynamics.rootVelX << " joints " << x.bodyDynamics.jointYawDelta.size()
                    << "/" << y->bodyDynamics.jointYawDelta.size() << " heading " << x.heading << "/"
                    << y->heading;
        }
        break;
      }
    }
    std::cout << '\n';
  }
  REQUIRE(ts::worldStateHash(a.cells, a.energon) == ts::worldStateHash(b.cells, b.energon));
  for (int t = 0; t < ticks; ++t) {
    a.step();
    b.step();
    ++run.ticks;
    run.driftAbs += std::abs(a.cells.energyAudit().drift());
    if ((t % compareEvery != compareEvery - 1 && t != ticks - 1)) {
      continue;
    }
    if (ts::worldStateHash(a.cells, a.energon) != ts::worldStateHash(b.cells, b.energon)) {
      ++run.diverged;
      run.firstDiverged = run.firstDiverged < 0 ? t : run.firstDiverged;
    }
  }
  run.organismsAtEnd = a.cells.liveCamperCount();
  return run;
}

}  // namespace

TEST_CASE("law 1: determinism: the same seed run twice gives the same world, state by state, "
          "every tick",
          "[law][gate1][determinism]") {
  // 12 gen-0 campers in the full world (tides, vents, day cycle) for 200 ticks: two worlds
  // built from the same seed are bit-identical on every tick (organisms, field, world audit).
  const DeterminismRun run = runTwice(7, 12, 200);
  std::cout << "[law 1] ticks=" << run.ticks << " diverged=" << run.diverged
            << " firstDiverged=" << run.firstDiverged << " campersAtEnd=" << run.organismsAtEnd
            << " auditDrift=" << run.driftAbs << '\n';
  CHECK(run.diverged == 0);
  CHECK(run.driftAbs == 0);
}

TEST_CASE("law 1b: determinism over a world-scale run (2,000 ticks, another seed)",
          "[law][gate3][determinism]") {
  // Compared every 10th tick and on the last (hashing the field every tick doubles the cost).
  const DeterminismRun run = runTwice(1234, 12, 2000, 10);
  std::cout << "[law 1b] ticks=" << run.ticks << " diverged=" << run.diverged
            << " firstDiverged=" << run.firstDiverged << " campersAtEnd=" << run.organismsAtEnd
            << " auditDrift=" << run.driftAbs << '\n';
  CHECK(run.diverged == 0);
  CHECK(run.driftAbs == 0);
}

TEST_CASE("law 2: order-independence: reordering the organisms before a tick gives the same "
          "result",
          "[law][gate1][order]") {
  // Two worlds from the same seed. In the second, the population's organisms are reordered
  // before every tick (whole objects swapped, ids with them): reversed on even ticks, a random
  // permutation on odd ones. Every organism, found by its id, and every energon string, found by
  // its id, must be bit-identical in the two worlds after every tick: no pass may depend on
  // where an organism sits in the population's vector; and the field's strings must sit in the
  // same slots of its vector. Until 2026-11-28 the population was only reversed, for 200 ticks,
  // and the field's vector order was printed, not asserted.
  constexpr int kTicks = 400;
  World a(7, 12);
  World b(7, 12);
  std::mt19937 permutations(20261128u);
  int organismsDiffer = 0;
  int stringsDiffer = 0;
  int firstDiffer = -1;
  int fieldOrderDiffers = 0;
  int contactTicks = 0;        // ticks with a cross-body contact (the case the law is about)
  int contactTicksBefore = 0;  // of those, ticks before the worlds parted
  for (int t = 0; t < kTicks; ++t) {
    if (t % 2 == 0) {
      b.reverseOrganisms();
    } else {
      b.shuffleOrganisms(permutations);
    }
    a.step();
    b.step();
    const bool orgSame = ts::organismsById(a.cells) == ts::organismsById(b.cells);
    contactTicks += a.cells.lastStericReport().contactPairs > 0 ? 1 : 0;
    if (orgSame) {
      contactTicksBefore += a.cells.lastStericReport().contactPairs > 0 ? 1 : 0;
    }
    const bool fieldSame = ts::fieldStringsById(a.energon) == ts::fieldStringsById(b.energon);
    organismsDiffer += orgSame ? 0 : 1;
    stringsDiffer += fieldSame ? 0 : 1;
    fieldOrderDiffers += ts::fieldStateHash(a.energon) == ts::fieldStateHash(b.energon) ? 0 : 1;
    if ((!orgSame || !fieldSame) && firstDiffer < 0) {
      firstDiffer = t;
      // Where the two worlds first part (a diagnostic for the report).
      std::cout << "[law 2] tick " << t << ": cross-body contacts this tick "
                << a.cells.lastStericReport().contactPairs << " (reversed world "
                << b.cells.lastStericReport().contactPairs << "), contacts before: "
                << contactTicksBefore << " ticks\n";
      const auto ha = ts::organismsById(a.cells);
      const auto hb = ts::organismsById(b.cells);
      for (const auto& [oid, h] : ha) {
        const auto it = hb.find(oid);
        if (it != hb.end() && it->second == h) {
          continue;
        }
        const evolab::Organism* x = a.cells.findById(oid);
        const evolab::Organism* y = b.cells.findById(oid);
        std::cout << "[law 2] tick " << t << ": organism " << oid << " differs";
        if (x != nullptr && y != nullptr) {
          std::cout << " (in order " << (std::find_if(a.cells.organisms().begin(), a.cells.organisms().end(), [&](const evolab::Organism& o) { return o.id == oid; }) - a.cells.organisms().begin()) << ")";
          std::cout << " fromField " << x->ledgerFromField << "/" << y->ledgerFromField;
          for (std::size_t i = 0; i < std::min(x->nodes.size(), y->nodes.size()); ++i) {
            const auto& n = x->nodes[i];
            const auto& m = y->nodes[i];
            if (n.store != m.store || n.worldX != m.worldX || n.worldZ != m.worldZ ||
                n.ledgerIngested != m.ledgerIngested) {
              std::cout << " | cell " << n.id << " store " << n.store.size() << "/"
                        << m.store.size() << " ingested " << n.ledgerIngested << "/"
                        << m.ledgerIngested << " x " << n.worldX << "/" << m.worldX;
            }
          }
        }
        std::cout << '\n';
      }
    }
  }
  std::cout << "[law 2] ticks=" << kTicks << " organismsDiffer=" << organismsDiffer
            << " stringsDiffer=" << stringsDiffer << " firstDiffer=" << firstDiffer
            << " fieldVectorOrderDiffers=" << fieldOrderDiffers << " contactTicks=" << contactTicks
            << " campers=" << a.cells.liveCamperCount() << '\n';
  CHECK(contactTicks > 0);  // bodies met: the cross-body pass was exercised
  CHECK(organismsDiffer == 0);
  CHECK(stringsDiffer == 0);
  CHECK(fieldOrderDiffers == 0);  // the field's own vector too (strings in the same slots)
}

// --- Law 3: the genome copy census ---------------------------------------------------------------

namespace {

constexpr float kInf = std::numeric_limits<float>::infinity();
constexpr float kPi = 3.14159265358979323846f;
constexpr double kSigmas = 5.0;  // every statistical bound is 5 sigma (under 1e-6 per check)

// How a copy treats a field (Genome.cpp: copyGenomeWithEntropy and its helpers).
enum class Rule {
  Exact,   // copied exactly at every rate
  Scale,   // every copy: value x U[1 - r, 1 + r] (the jitter dial), kept in [lo, hi]
  Signed,  // every copy: value + U[-r, r], kept in [lo, hi]
  Angle,   // every copy: value + U[-r, r], wrapped to (-pi, pi]
  Byte,    // every copy: value + U[-r, r] x 63, kept in [0, 63] (a template's expected level)
  FieldByte,  // every copy: value + U[-r, r] x 255, kept in [1, 255] (an emission byte, D73)
  Drive,   // a valve (a level, D116): a rare event with probability r (the jitter dial); then one
           // level up or down, reflected at 0 and 63
  Bits,    // a 6-bit register (D165: a template's pattern or care mask): each bit flips with
           // probability r
};

struct Stat {
  Rule rule = Rule::Exact;
  long n = 0;          // samples measured
  long changed = 0;    // samples that moved
  long excluded = 0;   // within one step of a clamp (the guard, not the rule, decides those)
  long zeroSource = 0; // Scale: a source of 0, which a multiplicative error cannot move
  double sum = 0.0;
  double sumAbs = 0.0;
  double maxAbs = 0.0;
  double eventAbsSum = 0.0;  // Drive: |change| summed over the events
  // D121: a copied real gene is held to 6 decimals, so a measured move can exceed the rule's
  // bound by the hold's half-millionth (relative to the source for Scale): the largest such slack.
  double holdSlack = 0.0;
};

// Collects per-field statistics for one dial setting. `jitterOn`: the jitter dial is at the
// world rate (else 0: every jitter-rule field must be exact).
struct Census {
  float r = 0.0f;
  bool jitterOn = false;
  std::map<std::string, Stat> stats;
  std::vector<std::string> exactViolations;

  void exact(const std::string& name, bool equal) {
    Stat& s = stats[name];
    s.rule = Rule::Exact;
    ++s.n;
    if (!equal) {
      ++s.changed;
      if (exactViolations.size() < 20) {
        exactViolations.push_back(name);
      }
    }
  }

  void field(const std::string& name, Rule rule, float a, float b, float lo = -kInf,
             float hi = kInf) {
    if (!jitterOn || rule == Rule::Exact) {
      exact(name, a == b);
      return;
    }
    Stat& s = stats[name];
    s.rule = rule;
    double d = 0.0;
    switch (rule) {
      case Rule::Scale:
        if (a == 0.0f) {
          ++s.zeroSource;
          return;
        }
        if (a * (1.0f - r) <= lo || a * (1.0f + r) >= hi) {
          ++s.excluded;
          return;
        }
        d = static_cast<double>(b) / static_cast<double>(a) - 1.0;
        s.holdSlack = std::max(s.holdSlack, 0.5e-6 / std::fabs(static_cast<double>(a)));
        break;
      case Rule::Signed:
        if (a - r <= lo || a + r >= hi) {
          ++s.excluded;
          return;
        }
        d = static_cast<double>(b) - static_cast<double>(a);
        break;
      case Rule::Angle:
        d = engine::core::kinematics::normalizeAngle(b - a);
        break;
      case Rule::Byte: {
        const float scale = static_cast<float>(evolab::kSignalLevelMax);
        if (a - r * scale <= 0.0f || a + r * scale >= scale) {
          ++s.excluded;
          return;
        }
        d = (static_cast<double>(b) - static_cast<double>(a)) / scale;
        break;
      }
      case Rule::FieldByte: {
        const float scale = 255.0f;
        if (a - r * scale <= 1.0f || a + r * scale >= scale) {
          ++s.excluded;
          return;
        }
        d = (static_cast<double>(b) - static_cast<double>(a)) / scale;
        break;
      }
      case Rule::Bits: {
        const unsigned flips = static_cast<unsigned>(a) ^ static_cast<unsigned>(b);
        s.n += 6;  // one trial per bit
        s.changed += std::popcount(flips);
        return;
      }
      case Rule::Drive:
        d = static_cast<double>(b) - static_cast<double>(a);
        ++s.n;
        if (b != a) {
          ++s.changed;
          s.eventAbsSum += std::abs(d);
          s.maxAbs = std::max(s.maxAbs, std::abs(d));
        }
        return;
      case Rule::Exact:
        break;
    }
    ++s.n;
    s.changed += b != a ? 1 : 0;
    s.sum += d;
    s.sumAbs += std::abs(d);
    s.maxAbs = std::max(s.maxAbs, std::abs(d));
  }

  // A discrete gene copied by a rare structural event (the structural dial): exact here, its
  // rate is measured in the structural census.
  void rare(const std::string& name, bool equal) { exact(name + " (at the jitter dial)", equal); }
};

// --- The walks: every field of every Genome struct, by structured binding (exact field count) ---

void walk(Census& c, const std::string& p, const evolab::RegisterTemplate& a,
          const evolab::RegisterTemplate& b) {
  const auto& [aPattern, aCare, aDrive, aEmission] = a;
  const auto& [bPattern, bCare, bDrive, bEmission] = b;
  // Sized by the cell's socket count (D92, a structural gene: exact at the jitter dial).
  c.rare(p + ".slots", aPattern.size() == bPattern.size() && aCare.size() == bCare.size() &&
                           aDrive.size() == bDrive.size());
  for (std::size_t k = 0; k < std::min(aPattern.size(), bPattern.size()); ++k) {
    // D202 step 4: each expected level by the level jitter (+-1 at the dial, as a valve; was
    // D165's bit flips).
    for (std::size_t b = 0; b < evolab::kSignalBits; ++b) {
      c.field(p + ".expected", Rule::Drive, aPattern[k][b], bPattern[k][b]);
    }
  }
  for (std::size_t k = 0; k < std::min(aCare.size(), bCare.size()); ++k) {
    for (std::size_t b = 0; b < evolab::kSignalBits; ++b) {
      c.field(p + ".care", Rule::Drive, aCare[k][b], bCare[k][b]);  // PROVISIONAL graded care
    }
  }
  for (std::size_t k = 0; k < std::min(aDrive.size(), bDrive.size()); ++k) {
    c.field(p + ".drive", Rule::Drive, aDrive[k], bDrive[k]);
  }
  for (std::size_t k = 0; k < aEmission.size(); ++k) {
    c.field(p + ".emission", Rule::FieldByte, aEmission[k], bEmission[k]);
  }
}

void walk(Census& c, const std::string& p, const evolab::EnergyRegister& a,
          const evolab::EnergyRegister& b) {
  const auto& [aTemplates] = a;
  const auto& [bTemplates] = b;
  c.rare(p + ".templates.size", aTemplates.size() == bTemplates.size());
  for (std::size_t i = 0; i < std::min(aTemplates.size(), bTemplates.size()); ++i) {
    walk(c, p + ".template", aTemplates[i], bTemplates[i]);
  }
}

void walk(Census& c, const std::string& p, const evolab::LocusGenes& a,
          const evolab::LocusGenes& b, bool placentaCell) {
  const auto& [aId, aBias, aTaste, aConeDir, aConeHalf, aConeRange, aReg, aTypes, aStart, aBite,
               aCellGrace, aSelf, aThresholds, aCeiling] = a;
  const auto& [bId, bBias, bTaste, bConeDir, bConeHalf, bConeRange, bReg, bTypes, bStart, bBite,
               bCellGrace, bSelf, bThresholds, bCeiling] = b;
  c.exact(p + ".locusId", aId == bId);
  c.field(p + ".activationBias", Rule::Signed, aBias, bBias, 0.0f, 1.0f);
  c.field(p + ".tasteRadiusFactor", Rule::Scale, aTaste, bTaste, 0.0f, kInf);
  c.field(p + ".senseConeDirection", Rule::Angle, aConeDir, bConeDir);
  c.field(p + ".senseConeHalfAngle", Rule::Scale, aConeHalf, bConeHalf, 0.0f, kPi);
  c.field(p + ".senseConeRangeFactor", Rule::Scale, aConeRange, bConeRange, 0.0f, kInf);
  walk(c, p + ".energyRegister", aReg, bReg);
  c.rare(p + ".socketCount", aTypes.size() == bTypes.size());  // D92
  c.rare(p + ".socketTypes", aTypes == bTypes);
  // The placenta's cell has no starting store of its own (unused, copied exactly).
  c.field(p + ".startingStore", placentaCell ? Rule::Exact : Rule::Scale, aStart, bStart, 0.0f,
          kInf);
  // The bite gene (Paul 2026-11-29): multiplicative, reflected at 1 and 64 (the census measures
  // it away from the ends).
  c.field(p + ".biteBytes", Rule::Scale, aBite, bBite, evolab::kBiteBytesMin,
          evolab::kBiteBytesMax);
  // The cell grace gene (D134): multiplicative, floor 0.
  c.field(p + ".cellGraceGene", Rule::Scale, aCellGrace, bCellGrace, 0.0f, kInf);
  // The self weight (D148): signed, additive, kept on [-1, 1].
  c.field(p + ".selfWeight", Rule::Signed, aSelf, bSelf, -1.0f, 1.0f);
  // The sense thresholds (D165): levels, copied like a valve (one level on a rare event).
  for (std::size_t k = 0; k < aThresholds.size(); ++k) {
    c.field(p + ".senseThreshold", Rule::Drive, aThresholds[k], bThresholds[k]);
  }
  // The store ceiling (D194): multiplicative, rounded to whole bytes, at least 1 (the census
  // measures it far from 1, where the rounding is below its slack).
  c.field(p + ".storeCeiling", Rule::Scale, aCeiling, bCeiling, 1.0f, kInf);
}

// `bone`: the plan's axons carry their bone genes (jittered); the cord's and the placenta's
// feed axon carry unused bone fields (copied exactly).
void walk(Census& c, const std::string& p, const evolab::AxonGenes& a, const evolab::AxonGenes& b,
          bool bone) {
  const auto& [aSrc, aDst, aBelieve, aBelieveRate, aRuleA, aRuleB, aRuleC, aRuleD, aFeed,
               aFeedRate, aGrace, aBoneLength, aBoneMuscle, aSrcSocket, aDstSocket, aLayout,
               aGrowthShare] = a;
  const auto& [bSrc, bDst, bBelieve, bBelieveRate, bRuleA, bRuleB, bRuleC, bRuleD, bFeed,
               bFeedRate, bGrace, bBoneLength, bBoneMuscle, bSrcSocket, bDstSocket, bLayout,
               bGrowthShare] = b;
  c.exact(p + ".srcLocusId", aSrc == bSrc);
  c.exact(p + ".dstLocusId", aDst == bDst);
  c.field(p + ".believeWeightGene", Rule::Signed, aBelieve, bBelieve, -1.0f, 1.0f);
  c.field(p + ".believeLearnRate", Rule::Scale, aBelieveRate, bBelieveRate, 0.0f, kInf);
  c.field(p + ".ruleA", Rule::Signed, aRuleA, bRuleA);
  c.field(p + ".ruleB", Rule::Signed, aRuleB, bRuleB);
  c.field(p + ".ruleC", Rule::Signed, aRuleC, bRuleC);
  c.field(p + ".ruleD", Rule::Signed, aRuleD, bRuleD);
  c.field(p + ".feedWeightGene", Rule::Scale, aFeed, bFeed, 0.01f, 1.0f);
  c.field(p + ".feedLearnRate", Rule::Scale, aFeedRate, bFeedRate, 0.0f, 1.0f);
  c.field(p + ".upkeepGraceGene", Rule::Scale, aGrace, bGrace, 0.0f, kInf);
  c.field(p + ".boneRestLength", bone ? Rule::Scale : Rule::Exact, aBoneLength, bBoneLength);
  // No bone-angle gene since D185 (a bone runs along its socket).
  c.exact(p + ".boneMuscle", aBoneMuscle == bBoneMuscle);
  c.exact(p + ".srcSocket", aSrcSocket == bSrcSocket);
  c.exact(p + ".dstSocket", aDstSocket == bDstSocket);
  // D202 step 4: each width moves one bit at the dial (as a valve's level, reflecting at 0 and at
  // the word's 32 in all).
  for (std::size_t s = 0; s < evolab::kSignalBits; ++s) {
    c.field(p + ".layout", Rule::Drive, aLayout[s], bLayout[s]);
  }
  // D207: the growth share, a level copied like a valve (one level on a rare event).
  c.field(p + ".growthShare", Rule::Drive, aGrowthShare, bGrowthShare);
}

void walk(Census& c, const evolab::OrganismGenes& a, const evolab::OrganismGenes& b) {
  const auto& [aPeripheral, aHub, aTumbleRate, aTumbleTurn, aChirality, aLight, aEligibility,
               aForget, aHand] = a;
  const auto& [bPeripheral, bHub, bTumbleRate, bTumbleTurn, bChirality, bLight, bEligibility,
               bForget, bHand] = b;
  c.field("organism.peripheralStoreCapFactor", Rule::Scale, aPeripheral, bPeripheral,
          evolab::kWalletCapFactorMin, evolab::kWalletCapFactorMax);
  c.field("organism.hubStoreCapFactor", Rule::Scale, aHub, bHub, evolab::kWalletCapFactorMin,
          evolab::kWalletCapFactorMax);
  c.field("organism.tumbleRateFactor", Rule::Scale, aTumbleRate, bTumbleRate);
  c.field("organism.tumbleTurnFactor", Rule::Scale, aTumbleTurn, bTumbleTurn);
  c.field("organism.tumbleChiralityBias", Rule::Signed, aChirality, bChirality,
          -evolab::kTumbleChiralityBiasMax, evolab::kTumbleChiralityBiasMax);
  c.field("organism.perceptorLightWeight", Rule::Scale, aLight, bLight, 0.0f, 1.0f);
  c.field("organism.eligibilityTicks", Rule::Scale, aEligibility, bEligibility, 1.0f, kInf);
  c.field("organism.forgetTicks", Rule::Scale, aForget, bForget, 1.0f, kInf);
  c.rare("organism.handedness", aHand == bHand);
}

void walk(Census& c, const evolab::FruitingGenes& a, const evolab::FruitingGenes& b) {
  const auto& [aCord, aPlacenta, aOrder] = a;
  const auto& [bCord, bPlacenta, bOrder] = b;
  {
    const auto& [aLength, aExit, aAxon] = aCord;
    const auto& [bLength, bExit, bAxon] = bCord;
    c.field("fruiting.cord.restLength", Rule::Scale, aLength, bLength, 0.0f, kInf);
    c.rare("fruiting.cord.exitSocket", aExit == bExit);
    walk(c, "fruiting.cord.axon", aAxon, bAxon, false);
  }
  {
    const auto& [aCapacity, aCell, aFeedAxon] = aPlacenta;
    const auto& [bCapacity, bCell, bFeedAxon] = bPlacenta;
    c.field("fruiting.placenta.storeCapacity", Rule::Scale, aCapacity, bCapacity, 1.0f, kInf);
    walk(c, "fruiting.placenta.cell", aCell, bCell, true);
    walk(c, "fruiting.placenta.feedAxon", aFeedAxon, bFeedAxon, false);
  }
  c.rare("fruiting.buildOrder", aOrder == bOrder);
}

bool sameAssembly(const evolab::StemAssemblyPlan& a, const evolab::StemAssemblyPlan& b) {
  const auto& [aLoci, aBinds, aChains] = a;
  const auto& [bLoci, bBinds, bChains] = b;
  if (aLoci.size() != bLoci.size() || aBinds.size() != bBinds.size() ||
      aChains.size() != bChains.size()) {
    return false;
  }
  for (std::size_t i = 0; i < aLoci.size(); ++i) {
    const auto& [ai, at] = aLoci[i];
    const auto& [bi, bt] = bLoci[i];
    if (ai != bi || at != bt) {
      return false;
    }
  }
  for (std::size_t i = 0; i < aBinds.size(); ++i) {
    const auto& [a0, a1, a2, a3, a4, a5] = aBinds[i];
    const auto& [b0, b1, b2, b3, b4, b5] = bBinds[i];
    if (a0 != b0 || a1 != b1 || a2 != b2 || a3 != b3 || a4 != b4 || a5 != b5) {
      return false;
    }
  }
  for (std::size_t i = 0; i < aChains.size(); ++i) {
    const auto& [a0, a1, a2, a3, a4] = aChains[i];
    const auto& [b0, b1, b2, b3, b4] = bChains[i];
    if (a0 != b0 || a1 != b1 || a2 != b2 || a3 != b3 || a4 != b4) {
      return false;
    }
  }
  return true;
}

// The whole genome. False if the structure differs (then the per-field walk is not possible).
bool walk(Census& c, const evolab::Genome& a, const evolab::Genome& b) {
  const auto& [aMorph, aLoci, aAxons, aOrganism, aFruiting, aLineage, aProgram] = a;
  const auto& [bMorph, bLoci, bAxons, bOrganism, bFruiting, bLineage, bProgram] = b;
  const bool sameStructure = sameAssembly(aMorph, bMorph) && aLoci.size() == bLoci.size() &&
                             aAxons.size() == bAxons.size();
  c.rare("morphology+records", sameStructure);
  if (!sameStructure) {
    return false;
  }
  for (std::size_t i = 0; i < aLoci.size(); ++i) {
    walk(c, "locus", aLoci[i], bLoci[i], false);
  }
  for (std::size_t i = 0; i < aAxons.size(); ++i) {
    walk(c, "axon", aAxons[i], bAxons[i], true);
  }
  walk(c, aOrganism, bOrganism);
  walk(c, aFruiting, bFruiting);
  // The plan's lineage (D129): not genes; a copy keeps it, the file holds it.
  const auto& [aGeneration, aPlanId, aParentPlanId] = aLineage;
  const auto& [bGeneration, bPlanId, bParentPlanId] = bLineage;
  c.exact("lineage.generation", aGeneration == bGeneration);
  c.exact("lineage.planId", aPlanId == bPlanId);
  c.exact("lineage.parentPlanId", aParentPlanId == bParentPlanId);
  // The build program (D173): every instruction field for field, reals bit for bit.
  c.exact("program", evolab::build::sameProgram(aProgram, bProgram));
  return true;
}

// A gen-0 camper's genome (the kite, spawned with its seeds; not placed in a world).
evolab::Genome gen0Genome(std::uint64_t seed = 11) {
  evolab::Organism o = evolab::makeCamperOrganism(1, 0.0f, 0.0f, 1.0f, 100000, 0,
                                                  evolab::nominalBoneLength(kCell), 0.0f);
  o.alive = true;
  evolab::Rng rng(seed);
  o.finalizeSpawn(evolab::kEntropyRate, rng);
  return evolab::extractGenome(o);
}

// The census genome with one unended axon gene (D102, 2026-11-28: no target, dst 0) on the mouth,
// out of its free socket 0 along that socket, so the census walks an untargeted gene too.
evolab::Genome withUnendedGene(evolab::Genome g) {
  evolab::AxonGenes genes = g.axons.front();
  genes.srcLocusId = evolab::kCampMouthId;
  genes.dstLocusId = 0;
  genes.srcSocket = 0;
  genes.dstSocket = evolab::kNoSocket;  // its bone along socket 0 (D185)
  genes.boneRestLength = 1.5f * evolab::nominalBoneLength(kCell);
  genes.boneMuscle = false;
  for (const evolab::AxonGenes& a : g.axons) {
    const bool holds = (a.srcLocusId == genes.srcLocusId && a.srcSocket == 0) ||
                       (a.dstLocusId == genes.srcLocusId && a.dstSocket == 0);
    REQUIRE_FALSE(holds);
  }
  g.axons.push_back(genes);
  return g;
}

// A gene of 0 cannot move under a multiplicative copy error, and one within a step of its guard
// is decided by the guard: the census probe genome is gen-0 with every such value moved to the
// middle of its range, so every rule is measured (gen-0's values are only seeds). The gen-0 values
// themselves are reported (fields that sit at 0 under a multiplicative rule cannot evolve).
struct MidRange {
  float r = 0.0f;
  void scale(float& v, float lo, float hi) {
    if (v == 0.0f || v * (1.0f - r) <= lo || v * (1.0f + r) >= hi) {
      v = std::isinf(hi) ? std::max(0.5f, 2.0f * std::max(lo, 0.0f) + 0.5f) : 0.5f * (lo + hi);
    }
  }
  void sgn(float& v, float lo, float hi) {
    if (v - r <= lo || v + r >= hi) {
      v = std::isinf(hi) ? 0.0f : 0.5f * (lo + hi);
    }
  }
  void byte(float& v) {
    const float scale = static_cast<float>(evolab::kSignalLevelMax);
    if (v - r * scale <= 0.0f || v + r * scale >= scale) {
      v = 0.5f * scale;
    }
  }
  void reg(evolab::EnergyRegister& reg) {
    for (evolab::RegisterTemplate& t : reg.templates) {
      for (float& e : t.emission) {  // gen-0 (1, 1, 1) sits on the guard (D73)
        if (e - r * 255.0f <= 1.0f || e + r * 255.0f >= 255.0f) {
          e = 128.0f;
        }
      }
    }
  }
  void locus(evolab::LocusGenes& l, bool placentaCell) {
    sgn(l.activationBias, 0.0f, 1.0f);
    scale(l.tasteRadiusFactor, 0.0f, kInf);
    scale(l.senseConeHalfAngle, 0.0f, kPi);
    scale(l.senseConeRangeFactor, 0.0f, kInf);
    reg(l.energyRegister);
    if (!placentaCell) {
      scale(l.startingStore, 0.0f, kInf);
    }
    scale(l.cellGraceGene, 0.0f, kInf);
    sgn(l.selfWeight, -1.0f, 1.0f);
    // D194: a whole number of bytes far from its guard (1), so whole-byte rounding stays below the
    // census slack (0 on the mouth and the placenta's cell at gen-0: moved, as any 0 is).
    l.storeCeiling = 1.0e6f;
  }
  void axon(evolab::AxonGenes& x, bool bone) {
    sgn(x.believeWeightGene, -1.0f, 1.0f);
    scale(x.believeLearnRate, 0.0f, kInf);
    scale(x.feedWeightGene, 0.01f, 1.0f);
    scale(x.feedLearnRate, 0.0f, 1.0f);
    scale(x.upkeepGraceGene, 0.0f, kInf);
    if (bone) {
      scale(x.boneRestLength, -kInf, kInf);
    }
  }
  void genome(evolab::Genome& g) {
    for (evolab::LocusGenes& l : g.loci) {
      locus(l, false);
    }
    for (evolab::AxonGenes& x : g.axons) {
      axon(x, true);
    }
    evolab::OrganismGenes& o = g.organism;
    scale(o.peripheralStoreCapFactor, evolab::kWalletCapFactorMin, evolab::kWalletCapFactorMax);
    scale(o.hubStoreCapFactor, evolab::kWalletCapFactorMin, evolab::kWalletCapFactorMax);
    scale(o.tumbleRateFactor, -kInf, kInf);
    scale(o.tumbleTurnFactor, -kInf, kInf);
    sgn(o.tumbleChiralityBias, -evolab::kTumbleChiralityBiasMax, evolab::kTumbleChiralityBiasMax);
    scale(o.perceptorLightWeight, 0.0f, 1.0f);
    scale(o.eligibilityTicks, 1.0f, kInf);
    scale(o.forgetTicks, 1.0f, kInf);
    scale(g.fruiting.cord.restLength, 0.0f, kInf);
    axon(g.fruiting.cord.axon, false);
    scale(g.fruiting.placenta.storeCapacity, 1.0f, kInf);
    locus(g.fruiting.placenta.cell, true);
    axon(g.fruiting.placenta.feedAxon, false);
  }
};

// Every continuous gene of two axon records equal to the bit (the sockets, which a structural
// error may re-seat, left out).
bool sameAxonGenes(const evolab::AxonGenes& a, const evolab::AxonGenes& b) {
  return a.srcLocusId == b.srcLocusId && a.dstLocusId == b.dstLocusId &&
         a.believeWeightGene == b.believeWeightGene && a.believeLearnRate == b.believeLearnRate &&
         a.ruleA == b.ruleA && a.ruleB == b.ruleB && a.ruleC == b.ruleC && a.ruleD == b.ruleD &&
         a.feedWeightGene == b.feedWeightGene && a.feedLearnRate == b.feedLearnRate &&
         a.upkeepGraceGene == b.upkeepGraceGene && a.boneRestLength == b.boneRestLength &&
         a.boneMuscle == b.boneMuscle;
}

// Binomial check: `events` of `n` trials at probability p, within kSigmas.
bool binomialOk(long events, long n, double p) {
  const double mean = static_cast<double>(n) * p;
  const double sigma = std::sqrt(static_cast<double>(n) * p * (1.0 - p));
  return std::abs(static_cast<double>(events) - mean) <= kSigmas * sigma + 1.0;
}

}  // namespace

TEST_CASE("law 3: genome copy census: with the entropy off every field of the genome is copied "
          "exactly",
          "[law][gate1][genome][census]") {
  // Every field the walks reach (all of them: each struct is unpacked by a structured binding of
  // its exact field count, so a new field does not compile until it is walked here). The genome
  // carries an unended axon gene (D102) besides the kite's twelve.
  const evolab::Genome source = withUnendedGene(gen0Genome());
  REQUIRE(source.axons.size() == 13);
  Census census;
  census.r = 0.0f;
  census.jitterOn = false;
  for (std::uint64_t seed = 1; seed <= 200; ++seed) {
    evolab::Rng rng(seed);
    const evolab::Genome copy =
        evolab::copyGenomeWithEntropy(source, rng, evolab::GenomeCopyRates{0.0f, 0.0f});
    REQUIRE(walk(census, source, copy));
  }
  std::size_t fields = 0;
  for (const auto& [name, s] : census.stats) {
    INFO(name);
    CHECK(s.changed == 0);
    fields += s.n > 0 ? 1 : 0;
  }
  for (const std::string& v : census.exactViolations) {
    UNSCOPED_INFO("not exact: " << v);
  }
  std::cout << "[law 3] fields walked=" << fields << " (every one exact over 200 copies)\n";
  CHECK(census.exactViolations.empty());
  CHECK(fields >= 60);
}

namespace {

// Every field of a Genome set to a random value away from its default (by structured binding of
// each struct's exact field count: a new field does not compile here until it is scrambled).
struct Scrambler {
  std::mt19937 rng{20261128u};
  std::uint32_t below(std::uint32_t n) { return static_cast<std::uint32_t>(rng() % n); }
  // Every real gene a genome holds is held to 6 decimals (D121): the scrambled value, held (was:
  // the raw value, any finite bit pattern included).
  float f() { return evolab::geneDecimal(raw()); }
  float raw() {
    switch (below(5)) {
      case 0: {  // any finite bit pattern
        for (;;) {
          const std::uint32_t bits = rng();
          float v = 0.0f;
          std::memcpy(&v, &bits, sizeof v);
          if (std::isfinite(v)) return v;
        }
      }
      case 1: return std::uniform_real_distribution<float>(-10.0f, 10.0f)(rng);
      case 2: return static_cast<float>(static_cast<int>(below(2001)) - 1000);
      case 3: {
        const float specials[] = {-0.0f, std::numeric_limits<float>::denorm_min(),
                                  std::numeric_limits<float>::max(), 1.0e-30f, -3.0e7f};
        return specials[below(5)];
      }
      default: return std::uniform_real_distribution<float>(0.0f, 1.0f)(rng);
    }
  }
  std::uint32_t id() { return below(4) == 0 ? 0u : 1u + below(100000); }
  std::uint8_t socket() {
    return below(5) == 0 ? evolab::kNoSocket : static_cast<std::uint8_t>(below(evolab::kNoSocket));
  }
  std::uint8_t byte() { return static_cast<std::uint8_t>(below(256)); }
  bool flag() { return below(2) == 1; }
  std::vector<float> floats(std::uint32_t maxLen) {
    std::vector<float> v(below(maxLen + 1));
    for (float& x : v) x = f();
    return v;
  }

  void reg(evolab::EnergyRegister& r) {
    auto& [templates] = r;
    templates.resize(below(4));
    for (evolab::RegisterTemplate& t : templates) {
      auto& [pattern, care, drive, emission] = t;
      pattern.resize(below(13));  // D202: six levels 0..63 per slot (expected, care)
      for (evolab::SenseLevels& levels : pattern) {
        for (std::uint8_t& x : levels) {
          x = static_cast<std::uint8_t>(below(evolab::kSignalLevelMax + 1u));
        }
      }
      care.resize(below(13));
      for (evolab::SenseLevels& levels : care) {
        for (std::uint8_t& x : levels) {
          x = static_cast<std::uint8_t>(below(evolab::kSignalLevelMax + 1u));
        }
      }
      // Valves are levels 0..63 (D116).
      drive.resize(below(13));
      for (std::uint8_t& x : drive) {
        x = static_cast<std::uint8_t>(below(evolab::kSignalLevelMax + 1u));
      }
      for (float& x : emission) {
        x = f();
      }
    }
  }
  void locus(evolab::LocusGenes& l, std::uint32_t idValue) {
    auto& [locusId, bias, taste, coneDir, coneHalf, coneRange, energyRegister, types, start, bite,
           cellGrace, self, thresholds, ceiling] = l;
    locusId = idValue;
    bias = f();
    taste = f();
    coneDir = f();
    coneHalf = f();
    coneRange = f();
    reg(energyRegister);
    types.resize(below(13));
    for (evolab::SocketType& t : types) {
      t = static_cast<evolab::SocketType>(below(evolab::kSocketTypeCount));
    }
    start = f();
    bite = f();
    cellGrace = f();
    self = f();  // D148
    for (std::uint8_t& x : thresholds) {  // D165
      x = static_cast<std::uint8_t>(below(evolab::kSignalLevelMax + 1u));
    }
    ceiling = std::round(std::fabs(f()));  // D194: a whole number of bytes, 0 or more
  }
  void axon(evolab::AxonGenes& a) {
    auto& [src, dst, believe, believeRate, ruleA, ruleB, ruleC, ruleD, feed, feedRate, grace,
           boneLength, boneMuscle, srcSocket, dstSocket, layout, growthShare] = a;
    src = id();
    dst = id();  // 0: an unended axon gene (D102)
    believe = f();
    believeRate = f();
    ruleA = f();
    ruleB = f();
    ruleC = f();
    ruleD = f();
    feed = f();
    feedRate = f();
    grace = f();
    boneLength = f();
    boneMuscle = flag();
    srcSocket = socket();
    dstSocket = socket();
    for (std::uint8_t& w : layout) {
      w = static_cast<std::uint8_t>(below(6));  // D202: widths 0..5, total at most 30 (valid)
    }
    growthShare = static_cast<std::uint8_t>(below(evolab::kSignalLevelMax + 1u));  // D207
  }
  evolab::Genome genome() {
    evolab::Genome g;
    auto& [morphology, loci, axons, organism, fruiting, lineage, program] = g;
    auto& [specs, binds, chains] = morphology;
    const std::uint32_t n = below(7);
    for (std::uint32_t i = 0; i < n; ++i) {
      evolab::StemLocusSpec spec;
      auto& [nodeId, type] = spec;
      nodeId = id();
      type = static_cast<evolab::NeuronType>(below(5));
      specs.push_back(spec);
      evolab::LocusGenes genes;
      locus(genes, nodeId);
      loci.push_back(std::move(genes));
    }
    binds.resize(below(3));
    for (evolab::StemBindRecord& r : binds) {
      auto& [hub, peripheral, hubSlot, face, restLength, muscle] = r;
      hub = id();
      peripheral = id();
      hubSlot = byte();
      face = byte();
      restLength = f();
      muscle = flag();
    }
    chains.resize(below(3));
    for (evolab::StemChainRecord& r : chains) {
      auto& [parent, child, angle, restLength, muscle] = r;
      parent = id();
      child = id();
      angle = f();
      restLength = f();
      muscle = flag();
    }
    axons.resize(below(15));
    for (evolab::AxonGenes& a : axons) axon(a);
    {
      auto& [peripheral, hub, tumbleRate, tumbleTurn, chirality, light, eligibility, forget,
             hand] = organism;
      peripheral = f();
      hub = f();
      tumbleRate = f();
      tumbleTurn = f();
      chirality = f();
      light = f();
      eligibility = f();
      forget = f();
      hand = flag() ? evolab::Handedness::Left : evolab::Handedness::Right;
    }
    {
      auto& [cord, placenta, buildOrder] = fruiting;
      auto& [cordLength, exitSocket, cordAxon] = cord;
      auto& [capacity, cell, feedAxon] = placenta;
      cordLength = f();
      exitSocket = byte();
      axon(cordAxon);
      capacity = f();
      locus(cell, id());
      axon(feedAxon);
      buildOrder.resize(below(8));
      for (std::uint32_t& x : buildOrder) x = rng();
    }
    {
      auto& [generation, planId, parentPlanId] = lineage;  // D129
      generation = rng();
      planId = (static_cast<std::uint64_t>(rng()) << 32) | rng();
      parentPlanId = (static_cast<std::uint64_t>(rng()) << 32) | rng();
    }
    // The build program (D173): any operation with any arguments (in range or not), canonical.
    program.resize(below(24));
    for (evolab::build::Instruction& in : program) {
      auto& [op, a, b, value, gene, mode, invert, line] = in;
      auto& [kind, offset, index] = gene;
      op = static_cast<evolab::build::Op>(below(evolab::build::kOpCount));
      a = static_cast<int>(below(41)) - 20;
      b = static_cast<int>(below(41)) - 20;
      value = f();
      kind = static_cast<evolab::build::GeneKind>(below(evolab::build::kGeneKindCount));
      offset = static_cast<int>(below(17)) - 8;
      index = static_cast<int>(below(17)) - 8;
      mode = static_cast<evolab::build::TestMode>(below(evolab::build::kTestModeCount));
      invert = flag();
      line = static_cast<int>(below(40));
      in = evolab::build::canonicalInstruction(in);
    }
    return g;
  }
};

}  // namespace

TEST_CASE("law 3d: genome file census: every field of a scrambled genome is saved and loaded "
          "back exactly",
          "[law][gate1][genome][census]") {
  Scrambler scrambler;
  Census census;
  census.r = 0.0f;
  census.jitterOn = false;
  constexpr int kGenomes = 400;
  for (int i = 0; i < kGenomes; ++i) {
    const evolab::Genome source = scrambler.genome();
    const std::string text = evolab::genomeToJson(source, "law 3d");
    evolab::Genome back;
    std::string error;
    const bool ok = evolab::genomeFromJson(text, back, &error);
    INFO(error);
    REQUIRE(ok);
    REQUIRE(walk(census, source, back));
    // The text is a function of every bit (each held float's 6-decimal text is its own, D121;
    // -0 stays -0), so reading back what was written writes the same text.
    REQUIRE(evolab::genomeToJson(back, "law 3d") == text);
  }
  // And the gen-0 kite with an unended axon gene, as law 3 walks it.
  {
    const evolab::Genome source = withUnendedGene(gen0Genome());
    evolab::Genome back;
    REQUIRE(evolab::genomeFromJson(evolab::genomeToJson(source), back));
    REQUIRE(walk(census, source, back));
  }
  std::size_t fields = 0;
  for (const auto& [name, s] : census.stats) {
    INFO(name);
    CHECK(s.changed == 0);
    fields += s.n > 0 ? 1 : 0;
  }
  for (const std::string& v : census.exactViolations) {
    UNSCOPED_INFO("not exact: " << v);
  }
  std::cout << "[law 3d] fields walked=" << fields << " over " << kGenomes + 1
            << " genomes (every one exact after save and load)\n";
  CHECK(census.exactViolations.empty());
  CHECK(fields >= 60);
}

TEST_CASE("law 3b: genome copy census: at the world's jitter dial (3%) every continuous gene "
          "moves by its rule, at the dial, within statistical bounds",
          "[law][gate1][genome][census]") {
  // The two dials are both the world entropy rate (Chaos.hpp).
  REQUIRE(evolab::worldCopyRates(evolab::kEntropyRate).jitter ==
          evolab::chaosJitterRate(evolab::kEntropyRate));
  REQUIRE(evolab::worldCopyRates(evolab::kEntropyRate).structural ==
          evolab::misalignmentRate(evolab::kEntropyRate));
  REQUIRE(evolab::chaosJitterRate(evolab::kEntropyRate) == evolab::kEntropyRate);
  REQUIRE(evolab::misalignmentRate(evolab::kEntropyRate) == evolab::kEntropyRate);
  const float r = evolab::chaosJitterRate(evolab::kEntropyRate);
  // With an unended axon gene (D102) besides the kite's twelve: its genes jitter like any other.
  const evolab::Genome gen0 = withUnendedGene(gen0Genome());
  evolab::Genome probe = gen0;
  MidRange mid;
  mid.r = r;
  mid.genome(probe);

  // Gen-0 itself: which fields sit where the rule cannot move them (reported, not asserted).
  {
    Census seeds;
    seeds.r = r;
    seeds.jitterOn = true;
    evolab::Rng rng(1);
    walk(seeds, gen0,
         evolab::copyGenomeWithEntropy(gen0, rng, evolab::GenomeCopyRates{r, 0.0f}));
    std::cout << "[law 3b] gen-0 genes a multiplicative copy error cannot move (seed 0):";
    for (const auto& [name, s] : seeds.stats) {
      if (s.zeroSource > 0 && s.n == 0) {
        std::cout << ' ' << name;
      }
    }
    std::cout << '\n';
  }

  // The structural dial is off here (it is measured in law 3c), so the copy's structure is the
  // source's and every field can be paired.
  constexpr int kCopies = 2000;
  Census census;
  census.r = r;
  census.jitterOn = true;
  for (int seed = 1; seed <= kCopies; ++seed) {
    evolab::Rng rng(static_cast<std::uint64_t>(seed));
    // Read in the probe's frames (D98): a copy whose rest-length jitter makes P or C hang off A
    // re-counts that cell, a lossless change of coordinates that would read as every one of its
    // socket genes and bone turns moving.
    const evolab::Genome copy = evolab::testsupport::inSourceFrames(
        evolab::copyGenomeWithEntropy(probe, rng, evolab::GenomeCopyRates{r, 0.0f}), probe);
    REQUIRE(walk(census, probe, copy));
  }
  int measured = 0;
  for (const auto& [name, s] : census.stats) {
    INFO(name << ": n=" << s.n << " changed=" << s.changed << " excluded=" << s.excluded
              << " zeroSource=" << s.zeroSource << " meanAbs="
              << (s.n > 0 ? s.sumAbs / s.n : 0.0) << " mean=" << (s.n > 0 ? s.sum / s.n : 0.0)
              << " maxAbs=" << s.maxAbs);
    if (s.rule == Rule::Exact) {
      CHECK(s.changed == 0);
      continue;
    }
    // Every jittered field of the probe is measured (none left at 0 or on its guard).
    REQUIRE(s.n > 0);
    ++measured;
    const double n = static_cast<double>(s.n);
    if (s.rule == Rule::Bits) {
      // D165: each bit of a pattern or care mask flips at the dial.
      CHECK(binomialOk(s.changed, s.n, r));
      REQUIRE(s.changed > 0);
      continue;
    }
    if (s.rule == Rule::Drive) {
      // A rare event per valve at the dial, of exactly one level given the event (D116; was a
      // step of size U[0, r] on [0, 1]: max r, mean r / 2).
      CHECK(binomialOk(s.changed, s.n, r));
      REQUIRE(s.changed > 0);
      const double m = static_cast<double>(s.changed);
      CHECK(s.maxAbs == 1.0);
      CHECK(s.eventAbsSum == m);
      continue;
    }
    // Every copy moves the gene (a continuous draw lands exactly on 0 with probability 0).
    CHECK(static_cast<double>(s.changed) >= 0.99 * n);
    // The move is U[-r, r] (relative for Scale, of the byte scale for Byte): never beyond r, its
    // mean size r / 2 (sd r / sqrt 12 per sample) and its mean 0 (sd r / sqrt 3 per sample).
    CHECK(s.maxAbs <= r * (1.0 + 1.0e-4) + 1.0e-6 + s.holdSlack);
    CHECK(std::abs(s.sumAbs / n - r / 2.0) <= kSigmas * r / std::sqrt(12.0 * n) + 1.0e-6);
    CHECK(std::abs(s.sum / n) <= kSigmas * r / std::sqrt(3.0 * n) + 1.0e-6);
  }
  std::cout << "[law 3b] " << kCopies << " copies: " << measured
            << " jittered fields measured at r=" << r << '\n';
  CHECK(census.exactViolations.empty());
}

TEST_CASE("law 3c: genome copy census: at the world's structural dial (3%) every discrete gene "
          "and record mutates at the dial, within statistical bounds",
          "[law][gate1][genome][census]") {
  const float s = evolab::misalignmentRate(evolab::kEntropyRate);
  const evolab::Genome source = gen0Genome();
  const std::size_t lociCount = source.loci.size();
  const std::size_t axonCount = source.axons.size();
  REQUIRE(lociCount == 4);
  REQUIRE(axonCount == 12);
  std::uint32_t sourceMax = 0;
  for (const evolab::StemLocusSpec& l : source.morphology.loci) {
    sourceMax = std::max(sourceMax, l.nodeId);
  }

  // 12,000 (was 4,000): the socket-count errors (D92) renumber about 60% of copies' sockets, which
  // are left out of the per-socket and per-record counts below; the sample guards need the rest.
  constexpr int kCopies = 12000;
  long handFlips = 0;
  long exitMoves = 0;
  long lociDeleted = 0;
  long lociAdded = 0;
  long sameLociCopies = 0;  // copies whose loci are the source's (no locus event visible)
  long orderMoves = 0;      // of those, copies whose build order changed (a transposition)
  long axonEvents = 0;      // of those, axon records deleted, duplicated or inserted
  long axonTrials = 0;
  long placentaSockets = 0;
  long placentaFlips = 0;
  long placentaFlipTo[4] = {0, 0, 0, 0};
  long placentaFlipsFromOther[4] = {0, 0, 0, 0};  // flips whose source was not that type
  long ventSockets = 0;     // non-junction sockets of the loci, in copies with no junction flip
  long ventFlips = 0;
  long stackCells = 0;      // cells whose stack has two or more distinct templates
  long stackTemplates = 0;
  long stackChanged = 0;
  long axonRecordsChecked = 0;
  long axonRecordsMoved = 0;
  // Socket count (D92): in copies with no locus event, every socket of the four loci and the
  // placenta (5 x 8) has one event chance at the dial; the op is drawn with the structural mix.
  long socketTrials = 0;
  long socketEvents = 0;
  long socketDeletions = 0;  // applied or lost (socket 0, or an occupied socket)
  long socketDuplications = 0;
  long socketInsertions = 0;
  long socketCountMismatch = 0;  // copies whose cells' counts do not add up to the report
  Census jitterOff;         // the jitter dial is 0: every jittered field exact
  jitterOff.r = 0.0f;
  jitterOff.jitterOn = false;
  long pairedCopies = 0;
  for (int seed = 1; seed <= kCopies; ++seed) {
    evolab::Rng rng(static_cast<std::uint64_t>(seed));
    evolab::GenomeCopyReport report;
    // Read in the source's frames (D98; a transposition or a lost bond re-counts the cells whose
    // attachment it changes).
    const evolab::Genome copy = evolab::testsupport::inSourceFrames(
        evolab::copyGenomeWithEntropy(source, rng, evolab::GenomeCopyRates{0.0f, s}, {}, &report),
        source);
    // D177/D180 (2026-12-04): the program mutates at the dial, and a changed program can change
    // the build tree (programGrowths), which re-frames the cells it moves (reading in the
    // source's frames then re-indexes their per-socket genes): such copies are left out of the
    // per-cell and per-record counts, as a swung limb is.
    bool treeChanged = false;
    {
      const auto a = evolab::programGrowths(source);
      const auto b = evolab::programGrowths(copy);
      treeChanged = a.size() != b.size();
      for (std::size_t i = 0; !treeChanged && i < a.size(); ++i) {
        treeChanged = a[i].locusId != b[i].locusId || a[i].parentId != b[i].parentId ||
                      a[i].parentSocket != b[i].parentSocket;
      }
    }
    handFlips += copy.organism.handedness != source.organism.handedness ? 1 : 0;
    exitMoves += copy.fruiting.cord.exitSocket != source.fruiting.cord.exitSocket ? 1 : 0;
    // The placenta's cell is in no planned bond (its sockets never migrate): every socket's type
    // flips at the dial, to one of the other three with equal odds.
    for (std::size_t k = 0; k < evolab::kRegisterSocketCount &&
                            !evolab::testsupport::socketListChanged(report, 0);
         ++k) {
      ++placentaSockets;
      const evolab::SocketType a = source.fruiting.placenta.cell.socketTypes[k];
      const evolab::SocketType b = copy.fruiting.placenta.cell.socketTypes[k];
      if (a != b) {
        ++placentaFlips;
        ++placentaFlipTo[static_cast<int>(b)];
        for (int t = 0; t < 4; ++t) {
          placentaFlipsFromOther[t] += t != static_cast<int>(a) ? 1 : 0;
        }
      }
    }
    std::set<std::uint32_t> kept;
    bool added = false;
    for (const evolab::StemLocusSpec& l : copy.morphology.loci) {
      if (l.nodeId > sourceMax) {
        added = true;
        ++lociAdded;
      } else {
        kept.insert(l.nodeId);
      }
    }
    for (const evolab::StemLocusSpec& l : source.morphology.loci) {
      lociDeleted += kept.count(l.nodeId) == 0 ? 1 : 0;
    }
    // Template stacks with two or more distinct templates: every structural event on one of
    // them (deletion, duplication, insertion, copy from another) changes the stack.
    auto sameTemplate = [](const evolab::RegisterTemplate& x, const evolab::RegisterTemplate& y) {
      return x.expected == y.expected && x.care == y.care && x.drive == y.drive;
    };
    bool stacksIdentical = true;
    for (const evolab::LocusGenes& l : source.loci) {
      const evolab::LocusGenes* c = evolab::genomeLocusGenes(copy, l.locusId);
      if (c == nullptr) {
        stacksIdentical = false;
        continue;
      }
      // A limb swung by a migrating attachment bond (2026-11-28: the cell's 0 follows its
      // attachment bond) turns its cells' frames, which reading in the source's frames turns
      // into a re-indexed register: such copies are left out (the swing comes from a socket-type
      // draw, after the template draws, so leaving them out does not bias the stack counts).
      // The same for a limb swung by a socket-count change (D100), and a cell whose own socket
      // list changed (D92: its templates are resized; those ops are the copy's last draws).
      if (treeChanged || report.limbsSwung > 0 || report.limbsSwungByCount > 0 ||
          evolab::testsupport::socketListChanged(report, l.locusId)) {
        stacksIdentical = false;
        continue;
      }
      const auto& t = l.energyRegister.templates;
      bool same = c->energyRegister.templates.size() == t.size();
      for (std::size_t i = 0; same && i < t.size(); ++i) {
        same = sameTemplate(c->energyRegister.templates[i], t[i]);
      }
      stacksIdentical = stacksIdentical && same;
      bool distinct = t.size() >= 2;
      for (std::size_t i = 0; distinct && i < t.size(); ++i) {
        for (std::size_t j = i + 1; j < t.size(); ++j) {
          distinct = distinct && !sameTemplate(t[i], t[j]);
        }
      }
      if (distinct) {
        ++stackCells;
        stackTemplates += static_cast<long>(t.size());
        stackChanged += same ? 0 : 1;
      }
    }
    if (added || kept.size() != lociCount) {
      continue;  // a locus event (none since D180): the record-level counts are taken without
    }
    ++sameLociCopies;
    // A transposition swaps two adjacent build steps of four distinct ids: always visible.
    orderMoves += copy.fruiting.buildOrder != source.fruiting.buildOrder ? 1 : 0;
    // Socket count: one chance per socket of the 4 loci and the placenta, and the counts the
    // cells end with are the source's plus duplications and insertions less deletions.
    {
      socketTrials += static_cast<long>(5 * evolab::kRegisterSocketCount);
      const long dels = report.socketsDeleted + report.socketDeletionsLost;
      socketEvents += dels + report.socketsDuplicated + report.socketsInserted;
      socketDeletions += dels;
      socketDuplications += report.socketsDuplicated;
      socketInsertions += report.socketsInserted;
      long grown = static_cast<long>(copy.fruiting.placenta.cell.socketTypes.size()) -
                   static_cast<long>(source.fruiting.placenta.cell.socketTypes.size());
      for (const evolab::LocusGenes& l : source.loci) {
        const evolab::LocusGenes* c = evolab::genomeLocusGenes(copy, l.locusId);
        REQUIRE(c != nullptr);
        grown += static_cast<long>(c->socketTypes.size()) - static_cast<long>(l.socketTypes.size());
        // Every per-socket gene follows the count: a drive per socket, [own, s0..s(n-1)].
        for (const evolab::RegisterTemplate& t : c->energyRegister.templates) {
          CHECK(t.drive.size() == c->socketTypes.size());
          CHECK(t.expected.size() == c->socketTypes.size() + 1);  // D202 (D165: pattern)
          CHECK(t.care.size() == c->socketTypes.size() + 1);
        }
      }
      socketCountMismatch +=
          grown == report.socketsDuplicated + report.socketsInserted - report.socketsDeleted ? 0
                                                                                              : 1;
    }
    // A junction that flipped re-seats its bond (or the bond fails), which moves axon ends and
    // other sockets' types: those copies are left out of the next two counts (the socket-type
    // draws come after every other draw, so leaving them out does not bias the others).
    if (report.bondsReseated > 0 || report.bondsFailed > 0) {
      continue;
    }
    // A socket-count error (D92) renumbers its cell's sockets (axon ends and socket types) and
    // may swing a limb's bones (D100): those copies are left out too (the ops are the copy's last
    // draws).
    if (evolab::testsupport::anySocketListChanged(report)) {
      continue;
    }
    // A changed build tree (D177: a program mutation) re-frames cells: left out (after the socket
    // counts, which do not depend on frames; a socket-count change can itself move the tree).
    if (treeChanged) {
      continue;
    }
    // Axon records: each source record has one event chance; every event (deletion, a twin,
    // a reversed insertion) changes the multiset of records by one.
    axonTrials += static_cast<long>(axonCount);
    bool axonRecordsSame = false;
    {
      using Key = std::tuple<std::uint32_t, std::uint32_t, std::uint8_t, std::uint8_t>;
      auto key = [](const evolab::AxonGenes& x) {
        return Key(x.srcLocusId, x.dstLocusId, x.srcSocket, x.dstSocket);
      };
      std::multiset<Key> x;
      std::multiset<Key> y;
      for (const evolab::AxonGenes& g : source.axons) {
        x.insert(key(g));
      }
      for (const evolab::AxonGenes& g : copy.axons) {
        y.insert(key(g));
      }
      std::vector<Key> diff;
      std::set_symmetric_difference(x.begin(), x.end(), y.begin(), y.end(),
                                    std::back_inserter(diff));
      axonEvents += static_cast<long>(diff.size());
      axonRecordsSame = diff.empty();
    }
    // Socket types of the loci: a flip on a socket that holds no bond is visible as itself.
    for (const evolab::LocusGenes& l : source.loci) {
      const evolab::LocusGenes* c = evolab::genomeLocusGenes(copy, l.locusId);
      REQUIRE(c != nullptr);
      for (std::size_t k = 0; k < evolab::kRegisterSocketCount; ++k) {
        if (l.socketTypes[k] == evolab::SocketType::Junction) {
          continue;
        }
        ++ventSockets;
        ventFlips += c->socketTypes[k] != l.socketTypes[k] ? 1 : 0;
      }
    }
    // The jitter dial is 0, so no continuous gene may move. Every axon record of the copy is a
    // source record exactly, or the reversal a structural insertion makes of one (ends and
    // sockets swapped, the same bone run the other way): its genes are the source's to the bit.
    // (Until D185 its bone-angle gene was compared too, through the link frame, to 1e-5 rad.)
    for (const evolab::AxonGenes& g : copy.axons) {
      bool found = false;
      for (const evolab::AxonGenes& src : source.axons) {
        evolab::AxonGenes reversed = src;
        std::swap(reversed.srcLocusId, reversed.dstLocusId);
        // D185: no bone-angle gene (its direction is its socket's, the sockets left out here).
        const evolab::AxonGenes* refs[] = {&src, &reversed};
        for (const evolab::AxonGenes* ref : refs) {
          found = found || sameAxonGenes(g, *ref);
        }
      }
      ++axonRecordsChecked;
      if (!found) {
        ++axonRecordsMoved;
      }
    }
    (void)axonRecordsSame;
    // In a copy whose loci and stacks are unchanged, every other jittered gene is exact (the
    // axons, checked record by record above, are taken as the source's here).
    if (stacksIdentical) {
      Census local;
      local.jitterOn = false;
      evolab::Genome aligned = copy;
      aligned.axons = source.axons;
      // A cone turn read back in the source's frames (a transposition re-counts M and A, D98)
      // goes through the link frame: equal to float rounding (1e-5 rad), not to the bit.
      for (evolab::LocusGenes& l : aligned.loci) {
        const evolab::LocusGenes* g = evolab::genomeLocusGenes(source, l.locusId);
        if (g != nullptr &&
            std::abs(engine::core::kinematics::normalizeAngle(l.senseConeDirection -
                                                              g->senseConeDirection)) <= 1.0e-5f) {
          l.senseConeDirection = g->senseConeDirection;
        }
      }
      if (walk(local, source, aligned)) {
        ++pairedCopies;
        for (const auto& [name, st] : local.stats) {
          // Discrete genes may differ (the structural dial is on); continuous ones may not.
          // The program (D173) is structure: its instructions change at the structural dial.
          if (name.rfind("program", 0) == 0 ||
              name.find("(at the jitter dial)") != std::string::npos ||
              name.find(".srcSocket") != std::string::npos ||
              name.find(".dstSocket") != std::string::npos ||
              name.find("LocusId") != std::string::npos) {
            continue;
          }
          if (st.changed > 0) {
            jitterOff.exact(name, false);
          }
        }
      }
    }
  }
  std::cout << "[law 3c] copies=" << kCopies << " handFlips=" << handFlips
            << " exitMoves=" << exitMoves << " placentaFlips=" << placentaFlips << "/"
            << placentaSockets << " (to J/V/B/F " << placentaFlipTo[0] << "/" << placentaFlipTo[1]
            << "/" << placentaFlipTo[2] << "/" << placentaFlipTo[3] << ")"
            << " ventFlips=" << ventFlips << "/" << ventSockets << " lociDeleted=" << lociDeleted
            << " lociAdded=" << lociAdded << " sameLociCopies=" << sameLociCopies
            << " orderMoves=" << orderMoves << " axonEvents=" << axonEvents << "/" << axonTrials
            << " stacksChanged=" << stackChanged << "/" << stackCells << " (templates "
            << stackTemplates << ") pairedCopies=" << pairedCopies << '\n';
  // One draw per copy, at the dial.
  CHECK(binomialOk(handFlips, kCopies, s));
  CHECK(binomialOk(exitMoves, kCopies, s));
  // One draw per socket, at the dial; the new type one of the other three, equal odds.
  CHECK(binomialOk(placentaFlips, placentaSockets, s));
  for (int type = 0; type < 4; ++type) {
    if (placentaFlipsFromOther[type] > 0) {
      INFO("flips to type " << type);
      CHECK(binomialOk(placentaFlipTo[type], placentaFlipsFromOther[type], 1.0 / 3.0));
    }
  }
  CHECK(binomialOk(ventFlips, ventSockets, s));
  // D180 (Paul 2026-12-04): structural change comes only from the program mutating. The copy
  // deletes, duplicates or inserts no locus, transposes no build step and makes no axon-record
  // event (until then: loci deleted at half the dial, added at most at half, the build order
  // transposed and each axon record changed at the dial; binomial bands).
  CHECK(lociDeleted == 0);
  CHECK(lociAdded == 0);
  CHECK(sameLociCopies > 0);
  CHECK(orderMoves == 0);
  CHECK(axonEvents == 0);
  // A stack of n distinct templates changes unless none of its n chances fires: 1 - (1 - s)^n
  // per cell (here every such stack has the same n).
  if (stackCells > 0) {
    const double n = static_cast<double>(stackTemplates) / static_cast<double>(stackCells);
    CHECK(binomialOk(stackChanged, stackCells, 1.0 - std::pow(1.0 - s, n)));
  }
  // Socket count (D92): one chance per socket at the dial; the op mix is the structural one
  // (drawStructuralOp: deletion 0.5, duplication 0.35, insertion 0.15); the counts add up.
  std::cout << "[law 3c] socket records: events=" << socketEvents << "/" << socketTrials
            << " deletions(applied or lost)=" << socketDeletions
            << " duplications=" << socketDuplications << " insertions=" << socketInsertions
            << '\n';
  CHECK(binomialOk(socketEvents, socketTrials, s));
  CHECK(binomialOk(socketDeletions, socketEvents, 0.50));
  CHECK(binomialOk(socketDuplications, socketEvents, 0.35));
  CHECK(binomialOk(socketInsertions, socketEvents, 0.15));
  CHECK(socketCountMismatch == 0);
  // With the jitter dial at 0 no continuous gene moved. Paired: copies with no record event at
  // all (about (1 - s)^24 of them for 4 loci, 12 axons and 8 templates, less those with a junction
  // flip or a socket-count change): enough to see a moved gene.
  CHECK(pairedCopies >= 1000);
  INFO("axon records checked " << axonRecordsChecked);
  CHECK(axonRecordsMoved == 0);
  for (const std::string& v : jitterOff.exactViolations) {
    UNSCOPED_INFO("moved with the jitter dial at 0: " << v);
  }
  CHECK(jitterOff.exactViolations.empty());
}

// --- Law 4: the genome is the only inheritance ----------------------------------------------------

namespace {

evolab::TideConfig stillWater() {
  evolab::TideConfig tide;
  tide.amplitude = 0.0f;
  tide.periodTicks = 0.0f;
  return tide;
}

evolab::EnergonConfig noSupply() {
  evolab::EnergonConfig config;
  config.supply = 0.0f;
  return config;
}

// Still water, supply 0, a camper at an open-water site.
struct StillTank {
  evolab::SimConfig config;
  evolab::BarrenWorld world;
  evolab::EnergonField energon;
  evolab::CellPopulation population;
  std::uint32_t id = 0;

  StillTank()
      : world(config.seed, config.resolution, evolab::Tide(stillWater())),
        energon(42, noSupply()) {
    const int res = world.heightmap().resolution;
    const float half = static_cast<float>(res - 1) * kCell * 0.5f;
    float bestClear = 0.0f;
    float siteX = 0.0f;
    float siteZ = 0.0f;
    for (float x = -half; x <= half; x += 2.0f * kCell) {
      for (float z = -half; z <= half; z += 2.0f * kCell) {
        if (!world.isWetWorld(x, z, kCell)) {
          continue;
        }
        float clear = 1.0e9f;
        for (int i = 0; i < 8; ++i) {
          const float angle = static_cast<float>(i) * 6.2831853f / 8.0f;
          for (float r = kCell; r < 12.0f; r += kCell) {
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
          siteX = x;
          siteZ = z;
        }
      }
    }
    REQUIRE(population.seedCamperAt(world, kCell, kHeight, siteX, siteZ, 42));
    id = population.organisms().back().id;
  }
};

// Every piece of non-genome state of a body moved away from where a fresh body has it: learned
// weights, plasticity traces, activation, means, debt, telemetry and the
// stores (with their ledger, so it balances). Genes and the geometry (positions, frame) stay.
void perturbNonGenomeState(evolab::Organism& o) {
  float k = 0.11f;
  for (evolab::NeuralAxon& a : o.neuralAxons) {
    a.believeWeight = std::clamp(a.believeWeightGene + 0.3f + k, -1.0f, 1.0f);
    a.feedWeight = std::clamp(a.feedWeightGene * 0.5f + k, 0.01f, 1.0f);
    a.eligibility = 0.7f + k;
    a.preMean = 90.0f + 10.0f * k;
    a.preMeanPrimed = true;
    a.lastCarriedBytes = 9;
    a.lastDrive = 0.8f;
    a.lastSentWord = 200;
    a.transitArrearsTicks = 3;
    k += 0.01f;
  }
  for (evolab::SkeletonNode& n : o.nodes) {
    n.activation = 0.9f;
    n.energyMean = 3.5f;
    n.energyMeanPrimed = true;
    n.selfMeanPrimed = true;  // D148
    n.lastEmitted = evolab::OwnSignal::fromBits(41);  // D202 (was the byte 201)
    n.lastTemplate = 1;
    n.lastMatch = 0.42f;
    n.tasteSalience = 0.6f;
    n.perceptIntensity = 0.7f;
    n.perceptConfidence = 5;
    n.actuatorResistance = 0.8f;
    n.emissionPhase = 2;
    n.storeBytesPriorTick = 1234;
    n.conveyInBytesTotal = 999;
    n.registerUpkeepPaidTotal += 555;
    n.tasteUpkeepPaidTotal += 444;
    n.changeCostPaidTotal += 333;
    n.levelBitsFlipped = 4;
    n.valveBitsFlipped = 2;
    // More store, with bytes of another value, booked as an inflow so the ledger balances.
    n.store.insert(n.store.end(), 5000, static_cast<std::uint8_t>(17));
    n.ledgerBirthIn += 5000;
  }
  o.lastDisplacement = 0.3f;
  o.lastIntendedThrust = 0.2f;
  o.lastStrokeBytesPaid = 8;
  o.lastTumbled = true;
}

struct Birth {
  bool born = false;
  evolab::Organism child;
  evolab::Genome genome;
};

// The parent buds (forced start, the copy exact as in kite 5: the question is what passes
// besides the genome, and the copy is the same for both parents at any rate), its placenta given
// a fixed store, every step built at rest, and the first release stream that cuts clean releases
// the child.
Birth birthFrom(evolab::Organism parent, StillTank& tank) {
  Birth birth;
  evolab::Rng rng(3);
  evolab::ParthenogenesisPassOptions options;
  options.forceBudStart = true;
  options.copyRates = evolab::GenomeCopyRates{0.0f, 0.0f};
  REQUIRE(evolab::initiateBud(parent, parent.computerNodeId, kCell, 0, evolab::kEntropyRate, rng,
                              options));
  evolab::SkeletonNode* placenta = parent.findNode(parent.buds.front().placentaNodeId);
  REQUIRE(placenta != nullptr);
  // The placenta's store is set, not grown: what the child gets is its starting stores from this.
  placenta->ledgerBirthIn -= placenta->store.size();
  placenta->store.assign(evolab::kParthenogenesisChildEndowmentBytes +
      evolab::testsupport::provisionForBuild(parent),
      evolab::kNeuronConfidenceNeutral);
  placenta->ledgerBirthIn += placenta->store.size();
  birth.genome = parent.buds.front().genome;
  while (!evolab::budPlanComplete(parent.buds.front())) {
    evolab::SkeletonNode* feeder = parent.findNode(parent.buds.front().placentaNodeId);
    feeder->ledgerBirthIn -= feeder->store.size();
    feeder->store.assign(2000000, evolab::kNeuronConfidenceNeutral);
    feeder->ledgerBirthIn += feeder->store.size();
    bool blocked = false;
    const std::size_t step = parent.buds.front().nextStep;
    const bool built = evolab::testsupport::growNextBudCell(parent, 0, evolab::kEntropyRate, rng, &blocked);
    INFO("build step " << step << " blocked " << blocked << " placenta store "
                       << parent.findNode(parent.buds.front().placentaNodeId)->store.size());
    REQUIRE(built);
  }
  REQUIRE(evolab::testsupport::buildBudToLaunch(parent, 0, evolab::kEntropyRate, rng));  // D177: wired by its program
  for (std::uint64_t seed = 1; seed < 200 && !birth.born; ++seed) {
    evolab::Organism mother = parent;
    std::vector<evolab::Organism> newborns;
    std::uint32_t nextId = 500;
    evolab::Rng cut(seed);
    const evolab::BudReleaseResult result = evolab::releaseBud(
        mother, 0, newborns, tank.energon, tank.world, kCell, kHeight, 1, nextId, cut);
    if (result.born) {
      REQUIRE(newborns.size() == 1);
      birth.born = true;
      birth.child = newborns.front();
    }
  }
  return birth;
}

}  // namespace

TEST_CASE("law 4: genome only: a child holds nothing from its parent but the genome and its "
          "starting stores",
          "[law][gate1][genome][inheritance]") {
  // Two parents with the same genes, geometry and copy stream; one has every piece of its
  // non-genome state changed (learned weights, plasticity state, activation,
  // means, telemetry, more store with other byte values). Their children must be bit-identical
  // (every field the world state hash reads), and each child's learned state sits at its genes.
  StillTank tankA;
  StillTank tankB;
  evolab::Organism clean = *tankA.population.findById(tankA.id);
  evolab::Organism lived = clean;
  perturbNonGenomeState(lived);
  REQUIRE(evolab::stem::ledgerImbalancedNodes(lived) == 0);
  REQUIRE(ts::organismStateHash(clean) != ts::organismStateHash(lived));

  const Birth a = birthFrom(clean, tankA);
  const Birth b = birthFrom(lived, tankB);
  REQUIRE(a.born);
  REQUIRE(b.born);
  // The parents' genomes as copied into their buds are the same (the extract reads genes only).
  Census same;
  same.jitterOn = false;
  REQUIRE(walk(same, a.genome, b.genome));
  for (const std::string& v : same.exactViolations) {
    UNSCOPED_INFO("bud genomes differ at: " << v);
  }
  CHECK(same.exactViolations.empty());
  // The children are the same, field for field.
  CHECK(ts::organismStateHash(a.child) == ts::organismStateHash(b.child));
  REQUIRE(a.child.nodes.size() == b.child.nodes.size());
  for (std::size_t i = 0; i < a.child.nodes.size(); ++i) {
    INFO("child cell " << a.child.nodes[i].id);
    evolab::testsupport::StateHasher ha;
    evolab::testsupport::StateHasher hb;
    ts::hashNode(ha, a.child.nodes[i]);
    ts::hashNode(hb, b.child.nodes[i]);
    CHECK(ha.digest() == hb.digest());
    CHECK(a.child.nodes[i].store == b.child.nodes[i].store);
  }
  // A child's learned state is its genes' (nothing learned is inherited).
  for (const evolab::NeuralAxon& axon : b.child.neuralAxons) {
    INFO("child axon " << axon.srcNodeId << "->" << axon.dstNodeId);
    CHECK(axon.believeWeight == axon.believeWeightGene);
    CHECK(axon.feedWeight == axon.feedWeightGene);
    CHECK(axon.eligibility == 0.0f);
  }
  for (const evolab::SkeletonNode& node : b.child.nodes) {
    INFO("child cell " << node.id);
    CHECK(node.debtBytes == 0u);
    // Its store is what the placenta gave it: bytes from the placenta (neutral), none of the
    // parent's own (the perturbed parent's extra bytes were 17s).
    CHECK(std::count(node.store.begin(), node.store.end(), static_cast<std::uint8_t>(17)) == 0);
  }
  CHECK(evolab::stem::ledgerImbalancedNodes(b.child) == 0);
}

TEST_CASE("law 4c: gen-0 is endowed as if it had been born: its booked structure is a gestated "
          "child's with the same genome, and its death releases it (D117)",
          "[law][gate1][genome][ledger]") {
  StillTank tank;
  const evolab::Organism gen0 = *tank.population.findById(tank.id);
  CHECK(evolab::stem::organismLedgerDrift(gen0) == 0);
  CHECK(evolab::stem::ledgerImbalancedNodes(gen0) == 0);
  const Birth birth = birthFrom(gen0, tank);
  REQUIRE(birth.born);
  const evolab::Organism& child = birth.child;
  // Every cell of the child carries the plan it was built from (D53, D123).
  for (const evolab::SkeletonNode& cell : child.nodes) {
    REQUIRE(cell.plan != nullptr);
    CHECK(evolab::genomeToJson(*cell.plan) == evolab::genomeToJson(birth.genome));
  }
  // Item by item (a born child's node ids are its locus ids, and so are gen-0's): the build rounds
  // each item stochastically, gen-0 by cumulative rounding, so each item is within one unit and
  // the totals within one unit per item.
  // D157: each cell's tank is built to hold its store as it arrived, exact (stem::tankStructure):
  // gen-0's the store its factory placed, a child's its starting store (D33) as it arrived over the
  // feed (no tick runs between build and birth here). The stores differ, so the tanks are compared
  // to what they hold and the rest of the structure item by item.
  long long gen0Total = 0;
  long long childTotal = 0;
  long long gen0Tanks = 0;
  long long childTanks = 0;
  long long items = 0;
  for (const evolab::SkeletonNode& cell : child.nodes) {
    const evolab::SkeletonNode* twin = gen0.findNode(cell.id);
    REQUIRE(twin != nullptr);
    INFO("cell " << cell.id);
    CHECK(twin->tankBytes == twin->store.size());
    const evolab::LocusGenes* genes = evolab::genomeLocusGenes(birth.genome, cell.id);
    REQUIRE(genes != nullptr);
    CHECK(cell.tankBytes == cell.store.size());
    CHECK(cell.tankBytes <=
          static_cast<std::uint32_t>(std::lround(std::max(0.0f, genes->startingStore))));
    const long long gen0Tank = evolab::stem::tankStructure(twin->tankBytes);
    const long long childTank = evolab::stem::tankStructure(cell.tankBytes);
    CHECK(std::llabs((static_cast<long long>(twin->structuralMass) - gen0Tank) -
                     (static_cast<long long>(cell.structuralMass) - childTank)) <= 1);
    gen0Total += twin->structuralMass;
    childTotal += cell.structuralMass;
    gen0Tanks += gen0Tank;
    childTanks += childTank;
    ++items;
  }
  for (const evolab::NeuralAxon& axon : child.neuralAxons) {
    const auto twin = std::find_if(gen0.neuralAxons.begin(), gen0.neuralAxons.end(),
                                   [&](const evolab::NeuralAxon& a) {
                                     return a.srcNodeId == axon.srcNodeId &&
                                            a.dstNodeId == axon.dstNodeId;
                                   });
    REQUIRE(twin != gen0.neuralAxons.end());
    INFO("axon " << axon.srcNodeId << "->" << axon.dstNodeId);
    CHECK(std::llabs(static_cast<long long>(twin->structuralMass) -
                     static_cast<long long>(axon.structuralMass)) <= 1);
    gen0Total += twin->structuralMass;
    childTotal += axon.structuralMass;
    ++items;
  }
  REQUIRE(child.neuralAxons.size() == gen0.neuralAxons.size());
  REQUIRE(child.nodes.size() == gen0.nodes.size());
  CHECK(static_cast<long long>(evolab::stem::organismStructuralMass(gen0)) == gen0Total);
  CHECK(std::llabs((gen0Total - gen0Tanks) - (childTotal - childTanks)) <= items);
  std::cout << "[law 4c] structure: gen-0 kite " << gen0Total << " units, gestated child "
            << childTotal << " (" << items << " items)\n";
  // Its endowment is that structure plus the store its factory placed (and the factory's
  // water-fill rounding, heat it was given too).
  long long store = 0;
  for (const evolab::SkeletonNode& cell : gen0.nodes) {
    store += static_cast<long long>(cell.store.size());
  }
  CHECK(static_cast<long long>(gen0.ledgerEndowment) ==
        gen0Total + store + static_cast<long long>(gen0.ledgerEntropy));

  // A gen-0 death releases it all, as a child's does (D55).
  evolab::Organism dying = gen0;
  std::vector<std::uint32_t> ids;
  for (const evolab::SkeletonNode& cell : dying.nodes) {
    ids.push_back(cell.id);
  }
  evolab::Rng rng(11);
  const std::uint64_t before = evolab::stem::organismStructuralMass(dying);
  evolab::stem::killCells(dying, ids, tank.energon, evolab::kEntropyRate, rng);
  const std::uint64_t heldAfterDeath = evolab::stem::organismStructuralMass(dying);
  const evolab::stem::DisposalReport report =
      evolab::stem::disposeDeadCells(dying, tank.energon, evolab::kEntropyRate, rng);
  CHECK(evolab::stem::organismStructuralMass(dying) == 0u);
  CHECK(report.structureReleased + (before - heldAfterDeath) == before);
  CHECK(evolab::stem::organismLedgerDrift(dying) == 0);
}
