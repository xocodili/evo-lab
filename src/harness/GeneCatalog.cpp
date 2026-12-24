#include "harness/GeneCatalog.hpp"

#include "harness/MiniJson.hpp"
#include "sim/BuildProgram.hpp"
#include "sim/Capacities.hpp"
#include "sim/CellConstants.hpp"
#include "sim/Chaos.hpp"
#include "sim/GenomeIO.hpp"
#include "sim/NeuronSignal.hpp"
#include "sim/StemPhysicsConstants.hpp"
#include "sim/WorldConstants.hpp"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <limits>
#include <cstring>
#include <map>
#include <set>
#include <sstream>
#include <stdexcept>

namespace evolab::harness {

const char* geneKindName(GeneKind kind) {
  switch (kind) {
    case GeneKind::Float: return "float";
    case GeneKind::Bool: return "bool";
    case GeneKind::Index: return "index";
    case GeneKind::Enum: return "enum";
    case GeneKind::Structure: return "structure";
  }
  return "?";
}

const char* copyRuleName(CopyRule rule) {
  switch (rule) {
    case CopyRule::Exact: return "exact";
    case CopyRule::Scale: return "scale";
    case CopyRule::Signed: return "signed";
    case CopyRule::Angle: return "angle";
    case CopyRule::Level: return "level";
    case CopyRule::Drive: return "drive";
    case CopyRule::Structural: return "structural";
  }
  return "?";
}

namespace {

constexpr float kInf = std::numeric_limits<float>::infinity();
constexpr float kPi = 3.14159265358979323846f;

// The draft range rule (GeneCatalog.hpp): search method, not world physics.
constexpr float kScaleSpan = 4.0f;   // multiplicative genes: [seed / 4, seed x 4]
constexpr float kSignedSpan = 1.0f;  // additive genes with no guard: [seed - 1, seed + 1]

// The senses by name, in SenseBit order (paths only).
const char* const kSenseName[kSignalBits] = {"fill", "taste", "touch", "acting", "solid", "light"};

// Reasons (one line each).
const char* const kWhyBudding =
    "fruiting factory: budding is blocked in stage 1 (bud-off fixture, D106), so it is never "
    "expressed and not selected on";
const char* const kWhyStructure =
    "structural (morphology, sockets, ids): stage 1 keeps the kite's plan; the search's "
    "operators are continuous";
const char* const kWhyBone =
    "bone geometry: the kite's shape (D79) is the stage-1 body; Paul to decide whether stage 1 "
    "may reshape it";
const char* const kWhyStartingStore =
    "read only by a placenta's build step (budding blocked in stage 1); gen-0's spawn store is "
    "drawn by the spawn, not read from this gene";
const char* const kWhyPlacentaStore =
    "the placenta is built from its sac (D146) and never grown by the program, so its "
    "starting-store gene is not read";
const char* const kWhyChildStore =
    "the child cell's starting store, moved into it by its GROW from the placenta (D33, D151, "
    "D176): searched in stage 3 (reproduction)";
const char* const kWhyCapFactor =
    "D194: no longer sets the computer's, actuator's or perceptor's capacity (each cell's own "
    "store ceiling does: its recipe's gestation ceiling and its program's adult SET ceiling, both "
    "searched); read only by the legacy rule (a hand-built cell with no ceiling, the conversion "
    "of a file written before ceilings, the gen-0 spawn's seed of its adult ceilings)";
const char* const kWhyTumble =
    "locomotion with no energy flow in the clean room (the feed bag follows the mouth); a "
    "foraging (stage 3) gene";

std::string letter(NeuronType t) {
  switch (t) {
    case NeuronType::Mouth: return "M";
    case NeuronType::Perceptor: return "P";
    case NeuronType::Computer: return "C";
    case NeuronType::Actuator: return "A";
    case NeuronType::Placenta: return "Pl";
    case NeuronType::None: break;
  }
  return "-";
}

std::string typesText(const SocketTypes& types) {
  std::string out;
  for (const SocketType t : types) {
    out += t == SocketType::Junction ? 'J'
         : t == SocketType::Vent     ? 'V'
         : t == SocketType::BudSite  ? 'B'
                                     : 'F';
  }
  return out;
}

struct CellContext {
  NeuronType type = NeuronType::None;
  bool placenta = false;            // the fruiting factory's placenta cell (never expressed)
  std::set<std::size_t> inbound;    // sockets where a plan axon ends
  std::set<std::size_t> outbound;   // sockets where a plan axon starts
  std::uint32_t adultCeiling = 0;   // D194: its store ceiling at BIRTH (programBirthValues)
};

struct Walker {
  std::vector<GeneEntry> out;
  int stage = 1;
  // Stage 3 (reproduction, D182) runs with budding on: the budding genes are expressed there.
  bool budding() const { return stage >= 3; }

  GeneEntry& add(const std::string& path, GeneKind kind, CopyRule rule, std::string seedText,
                 bool searchable, std::string reason) {
    GeneEntry e;
    e.path = path;
    e.kind = kind;
    e.rule = rule;
    e.seedText = std::move(seedText);
    e.searchable = searchable;
    e.reason = std::move(reason);
    out.push_back(std::move(e));
    return out.back();
  }

  // A valve level (D116): an integer 0..`max` (kSignalLevelMax unless given), searched as a
  // number on that range and written back rounded to the nearest level.
  GeneEntry& level(const std::string& path, std::uint8_t& v, const std::string& fixedReason,
                   const std::string& searchReason, CopyRule rule = CopyRule::Drive,
                   std::uint8_t max = kSignalLevelMax) {
    GeneEntry& e = add(path, GeneKind::Float, rule, std::to_string(v),
                       fixedReason.empty(), fixedReason.empty() ? searchReason : fixedReason);
    e.level = &v;
    e.levelMax = max;
    e.lo = 0.0f;
    e.hi = static_cast<float>(max);
    if (!e.searchable) {
      e.lo = e.hi = static_cast<float>(v);
    }
    e.lo = std::min(e.lo, static_cast<float>(v));
    e.hi = std::max(e.hi, static_cast<float>(v));
    return e;
  }

  // A float gene with its rule and copy guard; `fixedReason` empty = searchable.
  void real(const std::string& path, float& v, CopyRule rule, float guardLo, float guardHi,
            const std::string& fixedReason, const std::string& searchReason) {
    GeneEntry& e = add(path, GeneKind::Float, rule, geneFloatText(v), fixedReason.empty(),
                       fixedReason.empty() ? searchReason : fixedReason);
    e.value = &v;
    switch (rule) {
      case CopyRule::Scale:
        if (std::isfinite(guardLo) && std::isfinite(guardHi)) {
          e.lo = guardLo;
          e.hi = guardHi;
        } else if (v > 0.0f) {
          e.lo = std::max(std::isfinite(guardLo) ? guardLo : 0.0f, v / kScaleSpan);
          e.hi = std::min(guardHi, v * kScaleSpan);
        } else {
          e.lo = e.hi = v;
          if (e.searchable) {
            e.searchable = false;
            e.reason = "seed 0 under a multiplicative copy (the world's copy cannot move it) and "
                       "no guard to range it; Paul to give a range if it should be searched";
          }
        }
        break;
      case CopyRule::Signed:
        if (std::isfinite(guardLo) && std::isfinite(guardHi)) {
          e.lo = guardLo;
          e.hi = guardHi;
        } else {
          e.lo = v - kSignedSpan;
          e.hi = v + kSignedSpan;
        }
        break;
      case CopyRule::Angle:
        e.lo = -kPi;
        e.hi = kPi;
        break;
      case CopyRule::Level:
        // A level on the 0..63 scale; a gene guarded more narrowly takes its guard.
        e.lo = std::isfinite(guardLo) ? std::max(0.0f, guardLo) : 0.0f;
        e.hi = std::isfinite(guardHi) ? std::min(static_cast<float>(kSignalLevelMax), guardHi)
                                      : static_cast<float>(kSignalLevelMax);
        break;
      case CopyRule::Drive:
        e.lo = 0.0f;
        e.hi = 1.0f;
        break;
      case CopyRule::Exact:
      case CopyRule::Structural:
        e.lo = e.hi = v;
        break;
    }
    e.lo = std::min(e.lo, v);
    e.hi = std::max(e.hi, v);
  }

  void walk(const std::string& p, RegisterTemplate& t, const CellContext& cell,
            const SocketTypes& types, const std::string& cellFixed) {
    auto& [pattern, care, drive, emission] = t;  // pattern: the expected levels (D202)
    const std::size_t sockets = drive.size();
    add(p + ".slots", GeneKind::Structure, CopyRule::Structural,
        std::to_string(pattern.size()) + " input slots, " + std::to_string(sockets) + " drives",
        false, "sized by the cell's socket count (D92, structural)");
    // D202 step 5: per input slot and per sense, the expected level and the care level, integer
    // registers like a valve (D116), one entry per sense, searched by the numeric operators and
    // applied rounded (the world's copy moves them +-1, jitterLevel). Expected on 0..63, care on
    // 0..kCareLevelMax (the one place care's range is set, Genome.hpp). An inert slot (no plan
    // axon ends in its socket) stays fixed, sense by sense, as D165's slot entries did.
    for (const bool isCare : {false, true}) {
      SlotSenseLevels& levelsOf = isCare ? care : pattern;
      for (std::size_t k = 0; k < levelsOf.size(); ++k) {
        const std::string slot = k == 0 ? "own" : "s" + std::to_string(k - 1);
        std::string fixed = cellFixed;
        if (fixed.empty() && k > 0 && cell.inbound.count(k - 1) == 0) {
          fixed = "inert: no plan axon ends in this socket, so nothing is received there and the "
                  "slot is left out of the match";
        }
        for (std::size_t s = 0; s < kSignalBits; ++s) {
          level(p + (isCare ? ".care[" : ".expected[") + slot + "]." + kSenseName[s],
                levelsOf[k][s], fixed,
                isCare ? std::string("the weight (0..63, c = level / 63) the template gives this "
                                     "sense of this input in its match (D202)")
                       : std::string("the level (0..63, e = level / 63) the template expects of "
                                     "this sense on this input (D202)"),
                CopyRule::Drive, isCare ? kCareLevelMax : kSignalLevelMax);
        }
      }
    }
    for (std::size_t s = 0; s < sockets; ++s) {
      std::string fixed = cellFixed;
      if (fixed.empty()) {
        const SocketType type = s < types.size() ? types[s] : SocketType::Vent;
        if (type == SocketType::BudSite && !budding()) {
          fixed = "bud-site drive: forced to 0 by the bud-off fixture in stage 1 (D106): it "
                  "copies and jitters in the world but is not selected on here";
        } else if (cell.outbound.count(s) == 0 && type == SocketType::Junction) {
          fixed = "inert: a junction with no outbound plan axon moves nothing";
        }
      }
      level(p + ".drive[s" + std::to_string(s) + "]", drive[s], fixed,
            "the valve level (0..63, D116) on this socket while the template wins (the energy "
            "routing)");
    }
    for (std::size_t b = 0; b < emission.size(); ++b) {
      // Additive on the field byte scale, guarded at 1..255 (Genome.cpp jitterTemplate): searched
      // on its guard (D130 (4); QA 2026-11-29 M-2).
      real(p + ".emission[" + std::to_string(b) + "]", emission[b], CopyRule::Signed, 1.0f,
           255.0f,
           cellFixed,
           "the emission pattern's byte value (D73, D107): how bright its vented blobs are");
    }
  }

  void walk(const std::string& p, LocusGenes& l, const CellContext& cell) {
    auto& [id, bias, taste, coneDir, coneHalf, coneRange, reg, types, start, bite, cellGrace,
           self, thresholds, ceiling] = l;
    const std::string cellFixed = cell.placenta && !budding() ? kWhyBudding : "";
    add(p + ".locusId", GeneKind::Index, CopyRule::Exact, std::to_string(id), false,
        kWhyStructure);
    real(p + ".activationBias", bias, CopyRule::Signed, 0.0f, 1.0f, cellFixed,
         "resting activation: drives the cell's capacity (bite, scan, stroke)");
    const bool tastes = cell.type == NeuronType::Mouth || cell.type == NeuronType::Computer;
    real(p + ".tasteRadiusFactor", taste, CopyRule::Scale, 0.0f, kInf,
         !cellFixed.empty() ? cellFixed
         : tastes           ? ""
                            : "inert on this cell (its specialised receptor supersedes stem taste)",
         "stem taste radius: its sense of food near it, paid per area");
    const bool cone = cell.type == NeuronType::Perceptor;
    const std::string coneFixed =
        !cellFixed.empty() ? cellFixed
        : cone             ? ""
                           : "inert on this cell (only the perceptor's capacity reads the cone)";
    real(p + ".senseConeDirection", coneDir, CopyRule::Angle, -kInf, kInf, coneFixed,
         "the perceptor's cone direction");
    real(p + ".senseConeHalfAngle", coneHalf, CopyRule::Scale, 0.0f, kPi, coneFixed,
         "the perceptor's cone half-angle (sense and its cost per area)");
    real(p + ".senseConeRangeFactor", coneRange, CopyRule::Scale, 0.0f, kInf, coneFixed,
         "the perceptor's cone range (sense and its cost per area)");
    auto& [templates] = reg;
    add(p + ".register.templates", GeneKind::Structure, CopyRule::Structural,
        std::to_string(templates.size()), false,
        cellFixed.empty()
            ? "template count (D61): structural; the search keeps the seed's architecture "
              "(Paul 2026-12-02): template duplication, deletion, insertion and copy are "
              "evolution's, in the world's inheritance (applyRegisterStructuralErrors)"
            : cellFixed);
    for (std::size_t t = 0; t < templates.size(); ++t) {
      walk(p + ".register[" + std::to_string(t) + "]", templates[t], cell, types, cellFixed);
    }
    add(p + ".socketTypes", GeneKind::Structure, CopyRule::Structural, typesText(types), false,
        kWhyStructure);
    real(p + ".startingStore", start, CopyRule::Scale, 0.0f, kInf,
         cell.placenta ? (budding() ? kWhyPlacentaStore : kWhyBudding)
         : budding()   ? ""
                       : kWhyStartingStore,
         kWhyChildStore);
    real(p + ".biteBytes", bite, CopyRule::Scale, kBiteBytesMin, kBiteBytesMax,
         !cellFixed.empty() ? cellFixed
         : cell.type == NeuronType::Mouth
             ? ""
             : "inert on this cell (only a cell that bites uses its gape)",
         "the mouth's largest bite (D111), priced like a bone (D112)");
    real(p + ".cellGraceGene", cellGrace, CopyRule::Scale, 0.0f, kInf, cellFixed,
         "the debt the cell may carry before it dies, in ticks of its own upkeep (D134)");
    real(p + ".selfWeight", self, CopyRule::Signed, -1.0f, 1.0f, cellFixed,
         "weight of the cell's own state byte (against its own recent mean) in its activation "
         "(D148)");
    // D165: the sense thresholds of its 6-bit signal: levels, searched by the numeric operator only
    // (Paul 2026-12-02: no bit flips, which would jump a threshold by 16 or 32 levels, an operator
    // the world's own copy lacks).
    const std::string meterFixed =
        !cellFixed.empty() ? cellFixed
        : cone             ? ""
                           : "inert on this cell (only the perceptor has a cone and a light meter)";
    for (std::size_t b = 0; b < kSignalBits; ++b) {
      if (b == static_cast<std::size_t>(SenseBit::Touch)) {
        continue;  // touch is yes or no: no threshold (2026-12-02)
      }
      const bool meter = b == static_cast<std::size_t>(SenseBit::Solid) ||
                         b == static_cast<std::size_t>(SenseBit::Light);
      std::uint8_t& threshold = thresholds[senseThresholdSlot(b)];
      level(p + ".senseThreshold[" + kSenseName[b] + "]", threshold,
            meter ? meterFixed : cellFixed, std::string("the level its ") + kSenseName[b] +
                " reading must reach to set that bit of its signal (D165)",
            CopyRule::Level);
    }
    // D194: the gestation store ceiling (bytes, a whole number): searched in stage 3 on
    // [1, 4 x the cell's adult ceiling] (Paul 2026-12-05), applied rounded.
    {
      const bool own = !cell.placenta && capacity::hasOwnStoreCeiling(cell.type);
      const std::string fixed =
          cell.placenta ? "inert on the placenta's cell (its capacity is "
                          "fruiting.placenta.storeCapacity)"
          : !own        ? "inert on this cell (D194, D195: only a computer, actuator, perceptor "
                          "or mouth has a store ceiling of its own)"
          : budding()   ? ""
                        : "the gestation store ceiling (D194): read only while a child is built "
                          "(budding blocked before stage 3); the body lives on its adult SET "
                          "ceiling";
      GeneEntry& e = add(p + ".storeCeiling", GeneKind::Float, CopyRule::Scale,
                         geneFloatText(ceiling), fixed.empty(),
                         fixed.empty() ? "the cell's gestation store ceiling (D194): its fill bit "
                                         "reads its store against it until the adult SET ceiling"
                                       : fixed);
      e.value = &ceiling;
      e.integer = true;
      const float adult =
          cell.adultCeiling > 0 ? static_cast<float>(cell.adultCeiling) : std::max(1.0f, ceiling);
      e.lo = e.searchable ? 1.0f : ceiling;
      e.hi = e.searchable ? kScaleSpan * adult : ceiling;
      e.lo = std::min(e.lo, ceiling);
      e.hi = std::max(e.hi, ceiling);
    }
  }

  // `planAxon`: an axon gene of the loci (a recipe); otherwise the cord's or the placenta's feed
  // axon, whose values are expressed only when budding is (stage 3) and whose bones are never
  // searched (stage 3: bone geometry, as a plan axon's).
  void walk(const std::string& p, AxonGenes& a, bool planAxon) {
    auto& [src, dst, believe, believeRate, ruleA, ruleB, ruleC, ruleD, feed, feedRate, grace,
           boneLength, boneMuscle, srcSocket, dstSocket, layout, growthShare] = a;
    const std::string fixed = planAxon || budding() ? "" : kWhyBudding;
    const char* const boneFixed = planAxon || budding() ? kWhyBone : kWhyBudding;
    add(p + ".srcLocusId", GeneKind::Index, CopyRule::Exact, std::to_string(src), false,
        kWhyStructure);
    add(p + ".dstLocusId", GeneKind::Index, CopyRule::Exact, std::to_string(dst), false,
        kWhyStructure);
    real(p + ".believeWeightGene", believe, CopyRule::Signed, -1.0f, 1.0f, fixed,
         "signal weight of the axon (believe channel)");
    real(p + ".believeLearnRate", believeRate, CopyRule::Scale, 0.0f, kInf, fixed,
         "learning rate of the signal weight");
    real(p + ".ruleA", ruleA, CopyRule::Signed, -kInf, kInf, fixed, "plasticity rule term A");
    real(p + ".ruleB", ruleB, CopyRule::Signed, -kInf, kInf, fixed, "plasticity rule term B");
    real(p + ".ruleC", ruleC, CopyRule::Signed, -kInf, kInf, fixed, "plasticity rule term C");
    real(p + ".ruleD", ruleD, CopyRule::Signed, -kInf, kInf, fixed, "plasticity rule term D");
    real(p + ".feedWeightGene", feed, CopyRule::Scale, 0.01f, 1.0f, fixed,
         "feed weight: the axon's share of its channel (bandwidth)");
    real(p + ".feedLearnRate", feedRate, CopyRule::Scale, 0.0f, 1.0f, fixed,
         "learning rate of the feed weight (use it or lose it)");
    real(p + ".upkeepGraceGene", grace, CopyRule::Scale, 0.0f, kInf, fixed,
         "unpaid rent the axon tolerates before it is pruned, in ticks of its paying cell's "
         "upkeep (D95, D133)");
    real(p + ".boneRestLength", boneLength, planAxon ? CopyRule::Scale : CopyRule::Exact, 0.0f,
         kInf, boneFixed, "");
    // No bone-angle gene since D185 (2026-12-04): a bone runs along its socket.
    add(p + ".boneMuscle", GeneKind::Bool, CopyRule::Exact, boneMuscle ? "true" : "false", false,
        boneFixed);
    add(p + ".srcSocket", GeneKind::Index, CopyRule::Exact, std::to_string(srcSocket), false,
        kWhyStructure);
    add(p + ".dstSocket", GeneKind::Index, CopyRule::Exact, std::to_string(dstSocket), false,
        kWhyStructure);
    // D202 step 5: the axon's signal layout, one width per sense (0..kSignalWordBits; width 0: the
    // axon does not carry that sense), searched by the numeric operators and applied rounded (the
    // world's copy moves a width +-1, reflecting at 0 and at the total 32). Searchable by the rule
    // that decides the axon's other values: a plan axon in every stage, the cord's and the feed
    // axon only where budding is expressed (stage 3). The total is held at <= 32 after crossover
    // and mutation by repairSignalLayout.
    for (std::size_t s = 0; s < kSignalBits; ++s) {
      GeneEntry& e = level(p + ".layout[" + kSenseName[s] + "]", layout[s], fixed,
                           std::string("the axon's width in bits for its ") + kSenseName[s] +
                               " field (D202): 2^w levels; its bore (total bits, <= 32) sets its "
                               "build cost and rent",
                           CopyRule::Drive, static_cast<std::uint8_t>(kSignalWordBits));
      e.layout = &layout;
    }
    // D207: the growth share, a level 0..63 like a valve (D116; the world's copy moves it +-1,
    // jitterLevel), searched by the numeric operators and applied rounded. Searchable by the same
    // rule as the axon's other values.
    level(p + ".growthShare", growthShare, fixed,
          "the share (level / 63) of what its sender pushes into it that builds it while it grows "
          "(D207); the rest flows on",
          CopyRule::Drive, kSignalLevelMax);
  }

  void walk(OrganismGenes& o) {
    auto& [peripheral, hub, tumbleRate, tumbleTurn, chirality, light, eligibility, forget,
           hand] = o;
    real("organism.peripheralStoreCapFactor", peripheral, CopyRule::Scale, kWalletCapFactorMin,
         kWalletCapFactorMax,
         std::string(kWhyCapFactor) +
             "; and the floor of the mouth's legacy symmorphosis rule, max(32, 32 x it), read only "
             "by a mouth with no ceiling of its own (D195: the mouth's capacity is its own ceiling)",
         "");
    real("organism.hubStoreCapFactor", hub, CopyRule::Scale, kWalletCapFactorMin,
         kWalletCapFactorMax, kWhyCapFactor, "");
    real("organism.tumbleRateFactor", tumbleRate, CopyRule::Scale, 0.0f, kInf, kWhyTumble, "");
    real("organism.tumbleTurnFactor", tumbleTurn, CopyRule::Scale, 0.0f, kInf, kWhyTumble, "");
    real("organism.tumbleChiralityBias", chirality, CopyRule::Signed, -kTumbleChiralityBiasMax,
         kTumbleChiralityBiasMax, kWhyTumble, "");
    real("organism.perceptorLightWeight", light, CopyRule::Scale, 0.0f, 1.0f,
         "retired (D162): the state byte's weights are per cell (lightWeight, tasteWeight); read "
         "only to load files written before them",
         "");
    real("organism.eligibilityTicks", eligibility, CopyRule::Scale, 1.0f, kInf, "",
         "eligibility trace of learning (ticks)");
    real("organism.forgetTicks", forget, CopyRule::Scale, 1.0f, kInf, "",
         "forgetting time of the feed weights and sacs (ticks)");
    add("organism.handedness", GeneKind::Enum, CopyRule::Structural,
        hand == Handedness::Right ? "right" : "left", false,
        "the body's hand (D67): flips the whole plan; structural");
  }

  // `placentaCell`: the placenta cell's context (its wired slots and feed socket, stage 3).
  void walk(FruitingGenes& f, const CellContext& placentaCell) {
    auto& [join, placenta, order] = f;
    {
      // The placenta's join to the mother (2026-12-19; key "join" since genome /10): no length gene.
      auto& [exit, axon] = join;
      add("fruiting.join.exitSocket", GeneKind::Index, CopyRule::Structural,
          std::to_string(exit), false, kWhyBudding);
      walk("fruiting.join.axon", axon, false);
    }
    {
      auto& [capacity, cell, cordAxon, headStrand] = placenta;
      if (headStrand >= 0) {
        add("fruiting.placenta.headStrand", GeneKind::Index, CopyRule::Scale,
            std::to_string(headStrand), false,
            "the read head's strand (Paul 2026-12-24): an integer gene the world copies; not opened "
            "to the search");
      }
      real("fruiting.placenta.storeCapacity", capacity, CopyRule::Scale, 1.0f, kInf,
           budding() ? "" : kWhyBudding,
           "the placenta's store capacity: what it can hold to pay its bud's program");
      walk("fruiting.placenta.cell", cell, placentaCell);
      walk("fruiting.placenta.cord", cordAxon, false);
    }
    std::string text;
    for (std::size_t i = 0; i < order.size(); ++i) {
      text += (i == 0 ? "" : " ") + std::to_string(order[i]);
    }
    add("fruiting.buildOrder", GeneKind::Structure, CopyRule::Structural, text, false,
        kWhyBudding);
  }

  // D190: the value argument of a SET or ADD instruction, by its position in the program. The
  // instruction itself (its op, its gene's kind, offset and index) is architecture (D178).
  void walk(std::size_t i, build::Instruction& in) {
    const build::GeneSpec* spec = build::geneSpec(in.gene.kind);
    if (spec == nullptr) {
      return;
    }
    const bool add = in.op == build::Op::Add;
    std::string target;
    const auto at = [&](int offset) {
      return offset == 0 ? std::string("@")
                         : std::string("@") + (offset > 0 ? "+" : "") + std::to_string(offset);
    };
    switch (in.gene.kind) {
      case build::GeneKind::Type: target = "type[" + at(in.gene.offset) + "]"; break;
      case build::GeneKind::Length: target = "length[" + at(in.gene.offset) + "]"; break;
      case build::GeneKind::Drive:
        target = "drive[t" + std::to_string(in.gene.index) + "," + at(in.gene.offset) + "]";
        break;
      case build::GeneKind::Threshold: {
        target = "threshold[" +
                 (in.gene.index >= 0 && in.gene.index < static_cast<int>(kSignalBits)
                      ? std::string(kSenseName[in.gene.index])
                      : std::to_string(in.gene.index)) +
                 "]";
        break;
      }
      case build::GeneKind::Ceiling: target = "ceiling"; break;  // D194
    }
    std::string fixed;
    if (in.gene.kind == build::GeneKind::Type) {
      fixed = "a socket type: structural (D167), as the recipes' socket types; Paul to decide "
              "whether D190 opens it";
    } else if (in.gene.kind == build::GeneKind::Length) {
      fixed = kWhyBone;
    }
    const std::string path =
        "program[" + std::to_string(i) + "]." + (add ? "ADD." : "SET.") + target;
    const bool ceiling = in.gene.kind == build::GeneKind::Ceiling;  // bytes (D194)
    GeneEntry& e = this->add(path, GeneKind::Float, add ? CopyRule::Signed
                                                   : spec->integer && !ceiling ? CopyRule::Level
                                                                               : CopyRule::Scale,
                             geneFloatText(in.value), fixed.empty(),
                             fixed.empty()
                                 ? std::string("the value ") + (add ? "an ADD adds to " : "a SET "
                                                                                          "writes to ") +
                                       target + " (D190; its target and place are architecture)"
                                 : fixed);
    e.value = &in.value;
    e.integer = spec->integer;
    const float v = in.value;
    if (spec->hi >= spec->lo) {
      const float span = spec->hi - spec->lo;
      e.lo = add ? -span : spec->lo;
      e.hi = add ? span : spec->hi;
    } else if (add) {
      e.lo = v - kSignedSpan;
      e.hi = v + kSignedSpan;
    } else if (ceiling && v > 0.0f) {
      e.lo = spec->lo;  // D194 (Paul 2026-12-05): [1, 4 x the adult ceiling it lays in]
      e.hi = v * kScaleSpan;
    } else if (v > 0.0f) {
      e.lo = std::max(spec->lo, v / kScaleSpan);
      e.hi = v * kScaleSpan;
    } else {
      e.lo = e.hi = v;
    }
    if (!e.searchable) {
      e.lo = e.hi = v;
    }
    e.lo = std::min(e.lo, v);
    e.hi = std::max(e.hi, v);
  }
};

}  // namespace

std::vector<GeneEntry> catalogGenes(Genome& genome, int stage) {
  Walker w;
  w.stage = stage;
  auto& [morphology, loci, axons, organism, fruiting, lineage, program] = genome;
  (void)lineage;  // the plan's lineage (D129): not genes, so not in the catalog
  {
    auto& [specs, binds, chains] = morphology;
    std::string text;
    for (const StemLocusSpec& s : specs) {
      text += (text.empty() ? "" : " ") + std::to_string(s.nodeId) + letter(s.type);
    }
    w.add("morphology.loci", GeneKind::Structure, CopyRule::Structural, text, false,
          kWhyStructure);
    w.add("morphology.assemblyRecords", GeneKind::Structure, CopyRule::Structural,
          std::to_string(binds.size()) + " binds, " + std::to_string(chains.size()) + " chains",
          false, "legacy assembly records (a genome from a body holds none)");
  }
  std::map<std::uint32_t, NeuronType> typeOf;
  for (const StemLocusSpec& s : morphology.loci) {
    typeOf[s.nodeId] = s.type;
  }
  const auto label = [&](std::uint32_t id) {
    return std::to_string(id) + ":" + letter(typeOf.count(id) ? typeOf[id] : NeuronType::None);
  };
  // D194: each cell's store ceiling at BIRTH (its adult ceiling: the recipe's unless a SET flips
  // it), the scale of its recipe ceiling's range.
  std::map<std::uint32_t, std::uint32_t> adultCeiling;
  for (const ProgramCellValues& v : programBirthValues(genome)) {
    adultCeiling[v.locusId] = v.ceiling;
  }
  for (std::size_t i = 0; i < loci.size(); ++i) {
    CellContext ctx;
    ctx.type = typeOf.count(loci[i].locusId) ? typeOf[loci[i].locusId] : NeuronType::None;
    ctx.adultCeiling = adultCeiling.count(loci[i].locusId) ? adultCeiling[loci[i].locusId] : 0;
    for (const AxonGenes& a : axons) {
      if (a.srcLocusId == loci[i].locusId && a.srcSocket != kNoSocket) {
        ctx.outbound.insert(a.srcSocket);
      }
      if (a.dstLocusId == loci[i].locusId && a.dstSocket != kNoSocket) {
        ctx.inbound.insert(a.dstSocket);
      }
    }
    w.walk("locus[" + label(loci[i].locusId) + "]", loci[i], ctx);
  }
  std::map<std::string, int> seen;
  for (AxonGenes& a : axons) {
    std::string name = "axon[" + label(a.srcLocusId) + ">" +
                       (a.dstLocusId == 0 ? std::string("open") : label(a.dstLocusId)) + "]";
    const int n = ++seen[name];
    if (n > 1) {
      name += "#" + std::to_string(n);
    }
    w.walk(name, a, true);
  }
  w.walk(organism);
  // The placenta cell's context: every input slot wired (its bud cells' return axons land on any
  // socket: genomeWiredSlots), its feed socket outbound (the socket its recipe plans the feed
  // bone at, recipePlannedLengths).
  CellContext placentaCell;
  placentaCell.placenta = true;
  for (std::size_t s = 0; s < fruiting.placenta.cell.socketTypes.size(); ++s) {
    placentaCell.inbound.insert(s);
  }
  {
    const std::vector<float> planned = recipePlannedLengths(genome, placentaRecipeIndex(genome));
    for (std::size_t s = 0; s < planned.size(); ++s) {
      if (planned[s] >= 0.0f) {
        placentaCell.outbound.insert(s);
      }
    }
  }
  w.walk(fruiting, placentaCell);
  // D190: the program's SET and ADD values, in program order (after every other gene, so the
  // paths before them are the same as a catalog written before D190).
  for (std::size_t i = 0; i < program.size(); ++i) {
    if (program[i].op == build::Op::Set || program[i].op == build::Op::Add) {
      w.walk(i, program[i]);
    }
  }
  return std::move(w.out);
}

std::vector<WorldConstantEntry> stage1WorldConstants(float entropyRate, int stage) {
  const auto n = [](double v) {
    std::ostringstream s;
    s << v;
    return s.str();
  };
  return {
      {"kChompFieldBytes", n(kChompFieldBytes),
       "the mouth's largest bite: a world constant in this tree; D111 makes it a heritable gene "
       "(being built by another agent): list it as a gene once it is in the genome"},
      {"kStemCellBasalCostPerTick", n(kStemCellBasalCostPerTick),
       "basal rent per cell per tick: physics (what life costs), not a gene"},
      {"registerSlotUpkeepPerTick (the entropy rate, D138)",
       n(registerSlotUpkeepPerTick(entropyRate)), "register upkeep per slot: physics"},
      {"axon rent at nominal length (entropy rate x kStemCellBasalCostPerTick, D132)",
       n(entropyRate * static_cast<float>(kStemCellBasalCostPerTick)),
       "axon rent: physics, x length / 1.26 a tick (was kAxonTransitBasalCostPerTick, 1)"},
      {"kAxonChannelCapacity", n(kAxonChannelCapacity), "axon channel size: physics"},
      {"kEnergonMaxBytesPerBlob", n(kEnergonMaxBytesPerBlob),
       "the bite's ceiling: physics (D110 moves it to 64)"},
      {"kNeuronStoreMaxBytes", n(kNeuronStoreMaxBytes),
       "base peripheral store of the legacy rule (the mouth's floor); since D194 a cell's "
       "capacity is its own store ceiling (recipe and SET ceiling)"},
      {"kWalletCapFactorMin / kWalletCapFactorMax",
       n(kWalletCapFactorMin) + " / " + n(kWalletCapFactorMax),
       "the cap factors' guard: physics (the cap factors are not searched since D194)"},
      {"entropy rate (chaosJitterRate, misalignmentRate; D138)", n(entropyRate),
       "the world's entropy rate: a per-world setting (default kEntropyRate), never a gene; the "
       "search's operators are its own"},
      {"kTicksPerDay", n(kTicksPerDay), "the day: physics; sets the life-2 feeding period"},
      {"feed schedule (life 2)", "on kTicksPerDay/2, off kTicksPerDay/2",
       "fixture (method), not physics or a gene: a harness parameter (Paul to confirm)"},
      stage >= 3
          ? WorldConstantEntry{"bud-off fixture", "off",
                               "stage 3 (reproduction, D182): budding is the test, so the bud "
                               "site is free"}
          : WorldConstantEntry{"bud-off fixture", "on",
                               "fixture (method, D106): the bud-site drive forced to 0 in the "
                               "running body; the genome is untouched"},
      {"spawn seed", "42", "the clean room's spawn stream: a run parameter, not a gene"},
  };
}

std::string geneListToJson(const std::vector<GeneEntry>& genes, const std::string& seedGenomePath,
                           const std::string& note, float entropyRate, int stage) {
  std::ostringstream out;
  int searchable = 0;
  for (const GeneEntry& g : genes) {
    searchable += g.searchable ? 1 : 0;
  }
  out << "{\n  \"format\": \"" << kGeneListFormat << "\",\n";
  out << "  \"note\": " << json::quote(note) << ",\n";
  out << "  \"seedGenome\": " << json::quote(seedGenomePath) << ",\n";
  out << "  \"rangeRule\": "
      << json::quote("draft search ranges (method, not physics): a gene guarded on both sides "
                     "takes its guard; an angle (-pi, pi]; a multiplicative gene with no upper "
                     "guard [seed/4, seed*4] clipped to its guard; an additive gene with no guard "
                     "[seed-1, seed+1]")
      << ",\n";
  out << "  \"counts\": {\"entries\": " << genes.size() << ", \"searchable\": " << searchable
      << "},\n";
  out << "  \"genes\": [\n";
  for (std::size_t i = 0; i < genes.size(); ++i) {
    const GeneEntry& g = genes[i];
    out << "    {\"path\": " << json::quote(g.path) << ", \"kind\": \"" << geneKindName(g.kind)
        << "\", \"copy\": \"" << copyRuleName(g.rule) << "\", \"seed\": ";
    if (g.kind == GeneKind::Float) {
      out << g.seedText << ", \"range\": [" << geneFloatText(geneDecimal(g.lo)) << ", " << geneFloatText(geneDecimal(g.hi))
          << "]";
    } else {
      out << json::quote(g.seedText) << ", \"range\": null";
    }
    out << ", \"searchable\": " << (g.searchable ? "true" : "false")
        << ", \"reason\": " << json::quote(g.reason) << "}" << (i + 1 < genes.size() ? "," : "")
        << "\n";
  }
  out << "  ],\n  \"notGenes\": [\n";
  const std::vector<WorldConstantEntry> constants = stage1WorldConstants(entropyRate, stage);
  for (std::size_t i = 0; i < constants.size(); ++i) {
    out << "    {\"name\": " << json::quote(constants[i].name)
        << ", \"value\": " << json::quote(constants[i].value)
        << ", \"gene\": false, \"reason\": " << json::quote(constants[i].reason) << "}"
        << (i + 1 < constants.size() ? "," : "") << "\n";
  }
  out << "  ]\n}\n";
  return out.str();
}

bool searchSpaceFromJson(const std::string& text, const Genome& seed, SearchSpace& out,
                         std::string* error) {
  const auto fail = [&](const std::string& what) {
    if (error != nullptr) {
      *error = what;
    }
    return false;
  };
  json::Value root;
  std::string parseError;
  if (!json::parse(text, root, &parseError)) {
    return fail("gene list: " + parseError);
  }
  const json::Value* format = root.find("format");
  if (format != nullptr && format->text == "evolab.search-genes/1") {
    // D202 step 5: a /1 list holds each template slot's pattern and care as one 6-bit entry and no
    // axon layout. Read in part it would drop genes silently, so it is refused whole.
    return fail("gene list: format evolab.search-genes/1 was written before D202 step 5 (6-bit "
                "pattern and care entries, no axon layouts); regenerate it from its seed genome "
                "(evo-lab-search --write-gene-list) and carry its hand-set ranges over");
  }
  if (format == nullptr || format->text != kGeneListFormat) {
    return fail(std::string("gene list: format is not ") + kGeneListFormat);
  }
  const json::Value* genes = root.find("genes");
  if (genes == nullptr || genes->type != json::Value::Type::Array) {
    return fail("gene list: no genes array");
  }
  Genome copy = seed;
  const std::vector<GeneEntry> catalog = catalogGenes(copy);
  std::map<std::string, const GeneEntry*> byPath;
  for (const GeneEntry& g : catalog) {
    byPath[g.path] = &g;
  }
  SearchSpace space;
  std::set<std::string> listed;
  for (const json::Value& g : genes->items) {
    const json::Value* path = g.find("path");
    const json::Value* searchable = g.find("searchable");
    if (path == nullptr || path->type != json::Value::Type::String || searchable == nullptr ||
        searchable->type != json::Value::Type::Bool) {
      return fail("gene list: an entry without a path or a searchable flag");
    }
    // The touch threshold, retired 2026-12-02 (touch is yes or no): a list written before it
    // still reads, the retired entry skipped.
    const std::string retired = ".senseThreshold[touch]";
    if (path->text.size() > retired.size() &&
        path->text.compare(path->text.size() - retired.size(), retired.size(), retired) == 0) {
      continue;
    }
    ++space.listedGenes;
    if (!listed.insert(path->text).second) {
      return fail("gene list: " + path->text + " is listed twice");
    }
    const auto it = byPath.find(path->text);
    if (it == byPath.end()) {
      return fail("gene list: " + path->text + " is not a gene of the seed genome");
    }
    if (!searchable->boolean) {
      continue;
    }
    const GeneEntry& entry = *it->second;
    // A structural entry is never searched (Paul 2026-12-02): recorded.
    if (entry.kind == GeneKind::Structure) {
      space.structuralIgnored.push_back(path->text);
      continue;
    }
    const json::Value* range = g.find("range");
    if (entry.kind != GeneKind::Float || (entry.value == nullptr && entry.level == nullptr)) {
      return fail("gene list: " + path->text + " is searchable but not a float gene");
    }
    if (range == nullptr || range->type != json::Value::Type::Array || range->items.size() != 2 ||
        range->items[0].type != json::Value::Type::Number ||
        range->items[1].type != json::Value::Type::Number) {
      return fail("gene list: " + path->text + " has no [lo, hi] range");
    }
    SearchGene sg;
    sg.path = path->text;
    sg.seed = entry.value != nullptr ? *entry.value : static_cast<float>(*entry.level);
    sg.lo = static_cast<float>(range->items[0].number);
    sg.hi = static_cast<float>(range->items[1].number);
    if (!std::isfinite(sg.lo) || !std::isfinite(sg.hi) || sg.lo > sg.hi) {
      return fail("gene list: " + path->text + " has a bad range");
    }
    // A level gene's range lies in its guard (0..levelMax: 63 for a level, 32 for a layout width).
    if (entry.level != nullptr &&
        (sg.lo < 0.0f || sg.hi > static_cast<float>(entry.levelMax))) {
      return fail("gene list: " + path->text + " has a range outside its levels 0.." +
                  std::to_string(entry.levelMax));
    }
    const json::Value* fileSeed = g.find("seed");
    if (fileSeed == nullptr || fileSeed->type != json::Value::Type::Number ||
        static_cast<float>(fileSeed->number) != sg.seed) {
      ++space.seedMismatches;
    }
    if (sg.seed < sg.lo || sg.seed > sg.hi) {
      return fail("gene list: the seed genome's " + path->text + " lies outside its range");
    }
    space.genes.push_back(sg);
  }
  for (const GeneEntry& g : catalog) {
    if (listed.count(g.path) == 0) {
      space.missingFromFile.push_back(g.path);
    }
  }
  out = std::move(space);
  return true;
}

bool loadSearchSpace(const std::string& path, const Genome& seed, SearchSpace& out,
                     std::string* error) {
  std::ifstream in(path, std::ios::binary);
  if (!in) {
    if (error != nullptr) {
      *error = "cannot read " + path;
    }
    return false;
  }
  std::ostringstream text;
  text << in.rdbuf();
  return searchSpaceFromJson(text.str(), seed, out, error);
}

namespace {

// Set `values` onto the catalog genes of `genome` (clamped to the space's ranges; levels and
// integer genes rounded), then hold every axon layout the values touched at <= kSignalWordBits
// against its widths before (repairSignalLayout), then hold the genome to 6 decimals (D121).
bool setGenes(Genome& genome, const SearchSpace& space, const std::vector<float>& values,
              const char* missingWhy, std::string* error) {
  if (values.size() != space.genes.size()) {
    if (error != nullptr) {
      *error = "gene vector size differs from the search space";
    }
    return false;
  }
  const std::vector<GeneEntry> catalog = catalogGenes(genome);
  std::map<std::string, const GeneEntry*> byPath;
  for (const GeneEntry& g : catalog) {
    if (g.value != nullptr || g.level != nullptr) {
      byPath[g.path] = &g;
    }
  }
  // D202 step 5: each axon layout as it was before the values are set (the repair's reference).
  std::map<SignalLayout*, SignalLayout> layoutsBefore;
  for (const SearchGene& sg : space.genes) {
    const auto it = byPath.find(sg.path);
    if (it != byPath.end() && it->second->layout != nullptr) {
      layoutsBefore.emplace(it->second->layout, *it->second->layout);
    }
  }
  for (std::size_t i = 0; i < values.size(); ++i) {
    const auto it = byPath.find(space.genes[i].path);
    if (it == byPath.end()) {
      if (error != nullptr) {
        *error = "the genome has no gene " + space.genes[i].path + missingWhy;
      }
      return false;
    }
    const float v = std::clamp(values[i], space.genes[i].lo, space.genes[i].hi);
    if (it->second->value != nullptr) {
      // D190: a SET or ADD value on an integer gene is applied rounded (as the machine reads it).
      *it->second->value = it->second->integer ? std::round(v) : v;
    } else {
      *it->second->level = static_cast<std::uint8_t>(
          std::clamp(std::lround(v), 0L, static_cast<long>(it->second->levelMax)));
    }
  }
  for (auto& [layout, before] : layoutsBefore) {
    if (repairSignalLayout(*layout, before) < 0) {
      if (error != nullptr) {
        *error = "an axon layout totals more than 32 bits and its genome's own layout did too";
      }
      return false;
    }
  }
  holdGeneDecimals(genome);  // D121: a searched genome is held to 6 decimals like any other
  return true;
}

}  // namespace

bool applyGenes(const Genome& seed, const SearchSpace& space, const std::vector<float>& values,
                Genome& out, std::string* error) {
  out = seed;
  return setGenes(out, space, values, "", error);
}

bool applyGenesOnto(Genome& genome, const SearchSpace& space, const std::vector<float>& values,
                    std::string* error) {
  return setGenes(genome, space, values, " (its architecture is not the seed's)", error);
}

int repairSignalLayout(SignalLayout& layout, const SignalLayout& before) {
  int taken = 0;
  while (signalLayoutBits(layout) > kSignalWordBits) {
    bool lowered = false;
    for (std::size_t s = 0; s < kSignalBits && signalLayoutBits(layout) > kSignalWordBits; ++s) {
      if (layout[s] > before[s]) {
        --layout[s];
        ++taken;
        lowered = true;
      }
    }
    if (!lowered) {
      return -1;  // nothing rose and it is still over: `before` itself does not fit
    }
  }
  return taken;
}

std::string programArchitectureText(const Genome& genome) {
  // D178 (Paul 2026-12-04): the whole build program is architecture (it is the plan of the
  // architecture), every argument included: the search never changes it, so it is part of the
  // text the guard compares (every field of every instruction, reals by their bits; the report
  // line is not a gene and is left out).
  std::string out;
  for (std::size_t i = 0; i < genome.program.size(); ++i) {
    const build::Instruction& in = genome.program[i];
    std::uint32_t valueBits = 0;
    // D190 (Paul 2026-12-04, amends D178): a SET's or ADD's value argument is a searchable value,
    // not architecture (it is a catalog gene, program[<i>].SET|ADD.<gene>); every other field,
    // the GE's value included, is.
    const bool searchableValue = in.op == build::Op::Set || in.op == build::Op::Add;
    if (!searchableValue) {
      std::memcpy(&valueBits, &in.value, sizeof valueBits);
    }
    out += "program[" + std::to_string(i) + "] = " + std::to_string(static_cast<int>(in.op)) +
           " " + std::to_string(in.a) + " " + std::to_string(in.b) + " " +
           std::to_string(valueBits) + " " + std::to_string(static_cast<int>(in.gene.kind)) + " " +
           std::to_string(in.gene.offset) + " " + std::to_string(in.gene.index) + " " +
           std::to_string(static_cast<int>(in.mode)) + " " + (in.invert ? "1" : "0") + "\n";
  }
  return out;
}

std::string architectureText(const Genome& genome) {
  Genome copy = genome;
  std::string out;
  for (const GeneEntry& g : catalogGenes(copy)) {
    out += g.path;
    if (g.kind != GeneKind::Float) {
      out += " = " + g.seedText;
    }
    out += '\n';
  }
  return out + programArchitectureText(genome);
}

bool sameArchitecture(const std::string& seedText, const Genome& genome, std::string* why) {
  const std::string text = architectureText(genome);
  if (text == seedText) {
    return true;
  }
  if (why != nullptr) {
    // The first line that differs.
    std::istringstream a(seedText), b(text);
    std::string la, lb;
    while (true) {
      const bool ha = static_cast<bool>(std::getline(a, la));
      const bool hb = static_cast<bool>(std::getline(b, lb));
      if (!ha || !hb || la != lb) {
        *why = "seed: " + (ha ? la : std::string("(end)")) + "; genome: " +
               (hb ? lb : std::string("(end)"));
        break;
      }
    }
  }
  return false;
}

std::vector<float> readGenes(const Genome& genome, const SearchSpace& space) {
  Genome copy = genome;
  const std::vector<GeneEntry> catalog = catalogGenes(copy);
  std::map<std::string, float> byPath;
  for (const GeneEntry& g : catalog) {
    if (g.value != nullptr) {
      byPath[g.path] = *g.value;
    } else if (g.level != nullptr) {
      byPath[g.path] = static_cast<float>(*g.level);
    }
  }
  std::vector<float> values;
  for (const SearchGene& g : space.genes) {
    const auto it = byPath.find(g.path);
    if (it == byPath.end()) {
      throw std::invalid_argument("readGenes: the genome has no gene " + g.path +
                                  " (its architecture is not the seed's)");
    }
    values.push_back(it->second);
  }
  return values;
}

bool transplantGenes(const Genome& seed, const SearchSpace& space, const Genome& donor,
                     Genome& out, TransplantReport* report, std::string* error) {
  TransplantReport r;
  r.programMatches = programArchitectureText(donor) == programArchitectureText(seed);
  // The donor's values by path (every value or level gene it has).
  Genome donorCopy = donor;
  std::map<std::string, float> donorByPath;
  for (const GeneEntry& g : catalogGenes(donorCopy)) {
    if (g.value != nullptr) {
      donorByPath[g.path] = *g.value;
    } else if (g.level != nullptr) {
      donorByPath[g.path] = static_cast<float>(*g.level);
    }
  }
  std::vector<float> values;
  try {
    values = readGenes(seed, space);
  } catch (const std::invalid_argument& e) {
    if (error != nullptr) {
      *error = e.what();
    }
    return false;
  }
  std::vector<bool> fromDonor(values.size(), false);
  for (std::size_t i = 0; i < space.genes.size(); ++i) {
    const SearchGene& g = space.genes[i];
    const bool programValue = g.path.rfind("program[", 0) == 0;
    const auto it = donorByPath.find(g.path);
    if (it == donorByPath.end() || (programValue && !r.programMatches)) {
      ++r.kept;
      r.keptProgram += programValue && !r.programMatches ? 1 : 0;
      r.keptPaths.push_back(g.path);
      continue;
    }
    const float v = it->second;
    if (v < g.lo || v > g.hi) {
      ++r.clamped;
    } else {
      ++r.taken;
    }
    values[i] = std::clamp(v, g.lo, g.hi);
    fromDonor[i] = true;
  }
  out = seed;
  if (!applyGenesOnto(out, space, values, error)) {
    return false;
  }
  // A donor value read back as something other than what was set (a real held to 6 decimals, a
  // level or integer gene rounded) was taken off by the layout repair (<= 32 bits).
  const std::vector<float> applied = readGenes(out, space);
  for (std::size_t i = 0; i < values.size(); ++i) {
    if (fromDonor[i] && applied[i] != geneDecimal(values[i]) &&
        applied[i] != std::round(values[i])) {
      ++r.repaired;
    }
  }
  if (report != nullptr) {
    *report = std::move(r);
  }
  return true;
}

}  // namespace evolab::harness
