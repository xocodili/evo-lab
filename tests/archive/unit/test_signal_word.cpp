// Graded signals on a 32-bit axon (D202, Paul 2026-12-06; proposals/signal-levels-v1.md).
//   (1) An axon carries a 32-bit word; its layout gene gives each sense a width (0..32, total at
//       most 32), the fields packed in sense order, each Gray-coded. Seed: width 1 per sense.
//   (2) A sense of width w has 2^w levels: 0 below the cell's threshold (D165's rule), above it
//       spread linearly (fill, acting, solid) or logarithmically (taste, light) between the
//       threshold level and 63; touch stays yes or no.
//   (3) Bore: an axon's build cost and rent scale with its capacity / 6.
//   (4) The own signal: each sense at the finest width it has on the cell's outbound axons.
//   (5) Matching by distance: match = 1 - sum c |x - e| / sum c; at width 1, D165's share exactly.
//   (6) The seed search (step 5): expected and care levels and axon widths are numeric genes, one
//       per sense; an axon total pushed past 32 is repaired against the genome it was set onto.

#include "harness/GeneCatalog.hpp"
#include "harness/SeedSearch.hpp"
#include "sim/CampTopology.hpp"
#include "sim/CellConstants.hpp"
#include "sim/Genome.hpp"
#include "sim/GenomeIO.hpp"
#include "sim/NeuronSignal.hpp"
#include "sim/Organism.hpp"
#include "sim/StemPhysics.hpp"
#include "sim/WorldConstants.hpp"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <bit>
#include <cmath>
#include <cstdint>
#include <map>
#include <set>
#include <string>

namespace {

constexpr float kCell = evolab::kWorldCellSize;

evolab::Organism spawnedKite(std::uint64_t seed) {
  evolab::Organism o = evolab::makeCamperOrganism(1, 0.0f, 0.0f, 1.0f, 100000, 0,
                                                  evolab::nominalBoneLength(kCell), 0.0f);
  evolab::Rng rng(seed);
  o.finalizeSpawn(evolab::kEntropyRate, rng);
  return o;
}

constexpr std::size_t bit(evolab::SenseBit s) { return static_cast<std::size_t>(s); }

}  // namespace

TEST_CASE("signal word 1: Gray code round-trips and a one-level step flips one bit; fields pack "
          "in sense order and the seed layout packs D165's 6-bit signal",
          "[signal][part][gate1]") {
  using namespace evolab;
  for (std::uint32_t level = 0; level < 5000; ++level) {
    CHECK(grayDecode(grayEncode(level)) == level);
    CHECK(std::popcount(grayEncode(level) ^ grayEncode(level + 1)) == 1);
  }
  CHECK(grayDecode(grayEncode(0xFFFFFFFFu)) == 0xFFFFFFFFu);
  CHECK(std::popcount(grayEncode(0x7FFFFFFFu) ^ grayEncode(0x80000000u)) == 1);
  // The seed layout: every 6-bit pattern packs as itself.
  for (std::uint8_t bits = 0; bits < 64; ++bits) {
    CHECK(packForAxon(OwnSignal::fromBits(bits), seedSignalLayout()) == bits);
  }
  // A layout fill 3, taste 0, touch 1, the rest 0: fill at bits 0..2, touch at bit 3.
  SignalLayout layout{};
  layout[bit(SenseBit::Fill)] = 3;
  layout[bit(SenseBit::Touch)] = 1;
  OwnSignal own;
  own.width = layout;
  own.code[bit(SenseBit::Fill)] = grayEncode(5);
  own.code[bit(SenseBit::Touch)] = 1;
  const SignalWord word = packForAxon(own, layout);
  CHECK(word == (grayEncode(5) | (1u << 3)));
  CHECK(fieldLevel(word, layout, bit(SenseBit::Fill)) == 5u);
  CHECK(fieldLevel(word, layout, bit(SenseBit::Touch)) == 1u);
  CHECK(fieldLevel(word, layout, bit(SenseBit::Taste)) == 0u);  // not carried
  CHECK(levelFraction(5, 3) == 5.0f / 7.0f);
  CHECK(levelFraction(1, 1) == 1.0f);
  // A narrower axon carries the level requantised: width 3 level 5 (its share [4/7, 5/7) of the
  // span) at width 2 is the level whose share holds 4/7, level 2 of 3; the top stays the top.
  CHECK(requantiseLevel(5, 3, 2) == 2u);
  CHECK(requantiseLevel(7, 3, 2) == 3u);
  CHECK(requantiseLevel(7, 3, 1) == 1u);
  CHECK(requantiseLevel(0, 3, 1) == 0u);
  CHECK(requantiseLevel(1, 3, 1) == 1u);  // above threshold stays above threshold
  // Layout validity: at most 32 bits each and in all.
  SignalLayout full{};
  full[0] = 32;
  CHECK(signalLayoutValid(full));
  full[1] = 1;
  CHECK_FALSE(signalLayoutValid(full));
}

TEST_CASE("signal word 2: a sense at width 3 against hand-worked readings, linear for fill and "
          "logarithmic for taste; touch yes or no; width 1 is D165's bit",
          "[signal][part][gate1]") {
  using namespace evolab;
  const auto fill = [](float reading, std::uint8_t threshold, unsigned width) {
    const float r63 = reading * 63.0f;
    const bool on = std::lround(r63) > 0 && std::lround(r63) >= threshold;
    return senseLevel(r63, on, threshold, bit(SenseBit::Fill), width);
  };
  const auto taste = [](float reading, std::uint8_t threshold, unsigned width) {
    const float r63 = reading * 63.0f;
    const bool on = std::lround(r63) > 0 && std::lround(r63) >= threshold;
    return senseLevel(r63, on, threshold, bit(SenseBit::Taste), width);
  };
  // Threshold 32 (the seed), width 3 (levels 1..7 above it). Fill 0.75: 47.25 on the scale,
  // u = (47.25 - 32) / 31 = 0.492, 7u = 3.44 -> level 4. Taste 0.75: u = ln(47.25/32) / ln(63/32)
  // = 0.575, 7u = 4.03 -> level 5. 0.6 (37.8): fill u = 0.187 -> 2; taste u = 0.246 -> 2.
  CHECK(fill(0.75f, 32, 3) == 4u);
  CHECK(taste(0.75f, 32, 3) == 5u);
  CHECK(fill(0.6f, 32, 3) == 2u);
  CHECK(taste(0.6f, 32, 3) == 2u);
  CHECK(fill(1.0f, 32, 3) == 7u);
  CHECK(taste(1.0f, 32, 3) == 7u);
  CHECK(fill(32.0f / 63.0f, 32, 3) == 1u);  // at the threshold: the first level above 0
  CHECK(fill(0.4f, 32, 3) == 0u);           // below it: 0
  // Threshold 1: the log scale spreads the low readings. 0.1 (6.3): fill u = 5.3 / 62 = 0.085 ->
  // level 1; taste u = ln 6.3 / ln 63 = 0.444, 7u = 3.11 -> level 4.
  CHECK(fill(0.1f, 1, 3) == 1u);
  CHECK(taste(0.1f, 1, 3) == 4u);
  // Width 1: on is 1, off is 0 (D165).
  CHECK(fill(0.75f, 32, 1) == 1u);
  CHECK(fill(0.4f, 32, 1) == 0u);
  CHECK(taste(0.1f, 1, 1) == 1u);
  // Touch: 0 or the top level at any width.
  CHECK(senseLevel(63.0f, true, 0, bit(SenseBit::Touch), 3) == 7u);
  CHECK(senseLevel(0.0f, false, 0, bit(SenseBit::Touch), 3) == 0u);
  // Width 0: not carried.
  CHECK(fill(1.0f, 32, 0) == 0u);
}

TEST_CASE("signal word 3: the bore: a 12-bit axon costs twice a 6-bit axon to build and to rent",
          "[signal][cost][part][gate1]") {
  using namespace evolab;
  NeuralAxon six;
  six.boneRestLength = nominalBoneLength(kCell);
  NeuralAxon twelve = six;
  twelve.layout.fill(2);
  REQUIRE(signalLayoutBits(six.layout) == 6u);
  REQUIRE(signalLayoutBits(twelve.layout) == 12u);
  CHECK(axonBoreShare(six.layout) == 1.0f);
  const float length = stem::axonBoneLength(six);
  CHECK(stem::axonBuildCost(six, length) == stem::lengthBuildCost(length));  // today's
  CHECK(stem::axonBuildCost(twelve, length) == 2.0f * stem::axonBuildCost(six, length));
  CHECK(stem::axonRentPerTick(twelve, kEntropyRate) ==
        2.0f * stem::axonRentPerTick(six, kEntropyRate));
  // An unused bit still pays: 12 bits all on one sense cost what 2 bits per sense do.
  NeuralAxon packed = six;
  packed.layout = SignalLayout{};
  packed.layout[bit(SenseBit::Taste)] = 12;
  CHECK(stem::axonRentPerTick(packed, kEntropyRate) == stem::axonRentPerTick(twelve, kEntropyRate));
}

TEST_CASE("signal word 4: the own slot hears each sense at the finest width it has on the cell's "
          "outbound axons; each axon carries it at its own width",
          "[signal][part][gate1]") {
  using namespace evolab;
  Organism o = spawnedKite(7);
  SkeletonNode& mouth = *o.findNode(kCampMouthId);
  // One outbound axon of the mouth widens fill to 3 bits, another to 2; the third stays at the
  // seed. The finest is 3.
  NeuralAxon* wide = nullptr;
  NeuralAxon* mid = nullptr;
  NeuralAxon* seed = nullptr;
  for (NeuralAxon& a : o.neuralAxons) {
    if (a.srcNodeId != mouth.id || a.uncappedNodeId != 0) continue;
    if (wide == nullptr) {
      wide = &a;
    } else if (mid == nullptr) {
      mid = &a;
    } else if (seed == nullptr) {
      seed = &a;
    }
  }
  REQUIRE(seed != nullptr);
  wide->layout[bit(SenseBit::Fill)] = 3;
  mid->layout[bit(SenseBit::Fill)] = 2;
  const SignalLayout widths = stem::emissionWidths(o, mouth);
  CHECK(widths[bit(SenseBit::Fill)] == 3);
  CHECK(widths[bit(SenseBit::Taste)] == 1);
  // The mouth three-quarters full, its fill threshold at the seed (32): fill 0.75 is level 4 of 7
  // at width 3 (signal word 2), and the narrower axons carry that level requantised.
  const std::size_t cap = stem::cellCapacity(o, mouth);
  mouth.store.assign(cap * 3 / 4, 100);
  mouth.senseThresholds[senseThresholdSlot(SenseBit::Fill)] = 32;
  const float fill = static_cast<float>(mouth.store.size()) / static_cast<float>(cap);
  const std::uint32_t expectLevel = senseLevel(fill * 63.0f, true, 32, bit(SenseBit::Fill), 3);
  const OwnSignal before = reexpressSignal(mouth.lastEmitted, widths);
  Rng rng(3);
  stem::emitSignals(o, 1, 0.0f, rng);  // rate 0: no faults
  CHECK(mouth.lastEmitted.width[bit(SenseBit::Fill)] == 3);
  CHECK(mouth.lastEmitted.level(bit(SenseBit::Fill)) == expectLevel);
  CHECK(fieldLevel(wide->lastReceived.word, wide->layout, bit(SenseBit::Fill)) == expectLevel);
  CHECK(fieldLevel(mid->lastReceived.word, mid->layout, bit(SenseBit::Fill)) ==
        requantiseLevel(expectLevel, 3, 2));
  CHECK(fieldLevel(seed->lastReceived.word, seed->layout, bit(SenseBit::Fill)) == 1u);
  // The own slot reads the fraction at width 3.
  const stem::RegisterInputs in = stem::registerInputs(o, mouth);
  REQUIRE(in[kRegisterOwnSlot].has_value());
  CHECK(in[kRegisterOwnSlot]->x[bit(SenseBit::Fill)] == levelFraction(expectLevel, 3));
  // The price is per bit flipped of the own signal (its last signal read at the new widths).
  CHECK(mouth.levelBitsFlipped == signalBitsFlipped(before, mouth.lastEmitted));
}

TEST_CASE("signal word 5: matching by distance: a template expecting fill 0.75 matches 6/7 better "
          "than 3/7 at width 3; at width 1 the match is D165's share of agreeing cared bits, "
          "float for float",
          "[signal][push][part][gate1]") {
  using namespace evolab;
  Organism o = spawnedKite(9);
  SkeletonNode& computer = *o.findNode(kCampComputerId);
  NeuralAxon* in = nullptr;
  for (NeuralAxon& a : o.neuralAxons) {
    if (a.dstNodeId == computer.id && a.uncappedNodeId == 0 && in == nullptr) in = &a;
  }
  REQUIRE(in != nullptr);
  in->layout = SignalLayout{};
  in->layout[bit(SenseBit::Fill)] = 3;
  RegisterTemplate t;
  t.expected.assign(1 + computer.socketTypes.size(), SenseLevels{});
  t.care.assign(1 + computer.socketTypes.size(), SenseLevels{});
  t.drive.assign(computer.socketTypes.size(), 0);
  const std::size_t slot = 1 + in->dstSocket;
  t.expected[slot][bit(SenseBit::Fill)] =
      static_cast<std::uint8_t>(std::lround(0.75 * kSignalLevelMax));  // 47
  t.care[slot][bit(SenseBit::Fill)] = kCareLevelMax;
  const auto matchAt = [&](std::uint32_t level) {
    OwnSignal sent;
    sent.width = in->layout;
    sent.code[bit(SenseBit::Fill)] = grayEncode(level);
    writeAxonSignal(*in, packForAxon(sent, in->layout), 5);
    for (NeuralAxon& a : o.neuralAxons) {  // only this axon is delivered in the slot's socket
      if (&a != in && a.dstNodeId == computer.id && a.dstSocket == in->dstSocket) {
        a.lastReceived.valid = false;
      }
    }
    return stem::templateMatch(t, stem::registerInputs(o, computer));
  };
  const float six = matchAt(6);
  const float three = matchAt(3);
  INFO("6/7: " << six << ", 3/7: " << three);
  CHECK(six > three);
  CHECK(six == Catch::Approx(1.0 - std::abs(6.0 / 7.0 - 47.0 / 63.0)).epsilon(1e-6));
  CHECK(three == Catch::Approx(1.0 - std::abs(3.0 / 7.0 - 47.0 / 63.0)).epsilon(1e-6));
  // At width 1, every (agreeing, cared) as D165 computed it: agreeing / cared in float.
  for (int cared = 1; cared <= 6 * 32; ++cared) {
    for (int agreeing = 0; agreeing <= cared; ++agreeing) {
      stem::TemplateMatchCount m;
      m.cared = 63.0 * cared;
      m.disagreeing = 63.0 * (cared - agreeing);
      const float d165 = static_cast<float>(agreeing) / static_cast<float>(cared);
      if (m.match() != d165) {
        FAIL("width-1 match differs at " << agreeing << "/" << cared);
      }
    }
  }
  // A fixed case through the templates: own slot 000100, socket 1 000101; care every bit of both,
  // expecting 000100 on both: 11 of 12.
  stem::RegisterInputs inputs(kRegisterInputSlots);
  inputs[kRegisterOwnSlot] = 0b000100;
  inputs[1 + 1] = 0b000101;
  RegisterTemplate b;
  b.expected[kRegisterOwnSlot] = levelsFromBits(0b000100);
  b.expected[1 + 1] = levelsFromBits(0b000100);
  b.care[kRegisterOwnSlot] = levelsFromBits(0x3F);
  b.care[1 + 1] = levelsFromBits(0x3F);
  CHECK(stem::templateMatch(b, inputs) == 11.0f / 12.0f);
}

TEST_CASE("signal word 6: the copy moves each axon width by one bit at the rate, reflecting at 0 "
          "and at the word's 32; expected and care levels by one level",
          "[signal][genome][part][gate1]") {
  using namespace evolab;
  Organism o = spawnedKite(11);
  Genome g = extractGenome(o);
  REQUIRE(g.axons.size() >= 2u);
  g.axons[0].layout = SignalLayout{};
  g.axons[0].layout[bit(SenseBit::Taste)] = 32;  // a full word
  g.axons[1].layout = SignalLayout{};            // nothing carried
  int moved = 0;
  for (std::uint64_t k = 0; k < 200; ++k) {
    Rng rng(100 + k);
    const Genome c = copyGenomeWithEntropy(g, rng, GenomeCopyRates(1.0f, 0.0f));
    for (std::size_t i = 0; i < c.axons.size(); ++i) {
      INFO("axon " << i);
      CHECK(signalLayoutValid(c.axons[i].layout));
      for (std::size_t s = 0; s < kSignalBits; ++s) {
        const int step = static_cast<int>(c.axons[i].layout[s]) -
                         static_cast<int>(g.axons[i].layout[s]);
        CHECK(std::abs(step) <= 1);
        moved += step != 0 ? 1 : 0;
      }
    }
    // At rate 1 every width moves: the empty layout's widths all go to 1 (reflect at 0) and the
    // full word's taste goes down (reflect at 32).
    for (std::size_t s = 0; s < kSignalBits; ++s) {
      CHECK(c.axons[1].layout[s] == 1);
    }
    CHECK(c.axons[0].layout[bit(SenseBit::Taste)] <= 32);
    for (const LocusGenes& l : c.loci) {
      for (std::size_t t = 0; t < l.energyRegister.templates.size(); ++t) {
        const RegisterTemplate& ct = l.energyRegister.templates[t];
        for (const LocusGenes& sl : g.loci) {
          if (sl.locusId != l.locusId || t >= sl.energyRegister.templates.size()) continue;
          const RegisterTemplate& st = sl.energyRegister.templates[t];
          for (std::size_t k2 = 0; k2 < std::min(ct.expected.size(), st.expected.size()); ++k2) {
            for (std::size_t s = 0; s < kSignalBits; ++s) {
              CHECK(std::abs(static_cast<int>(ct.expected[k2][s]) -
                             static_cast<int>(st.expected[k2][s])) == 1);
              CHECK(std::abs(static_cast<int>(ct.care[k2][s]) - static_cast<int>(st.care[k2][s])) ==
                    1);
            }
          }
        }
      }
    }
  }
  CHECK(moved > 0);
}

TEST_CASE("signal word 7: the search's layout repair takes one bit at a time off the senses that "
          "rose, in sense order, until the axon fits 32 bits; nothing else moves",
          "[signal][search][part][gate1]") {
  using namespace evolab;
  const SignalLayout seed = seedSignalLayout();
  // Within 32: untouched (width 0 allowed).
  {
    SignalLayout l = {0, 5, 1, 1, 20, 3};
    const SignalLayout was = l;
    CHECK(harness::repairSignalLayout(l, seed) == 0);
    CHECK(l == was);
  }
  // Fill and solid rose (10 + 1 + 1 + 1 + 30 + 1 = 44): passes of one bit each over the risen
  // senses, fill then solid, take 12 bits: 6 each.
  {
    SignalLayout l = {10, 1, 1, 1, 30, 1};
    CHECK(harness::repairSignalLayout(l, seed) == 12);
    CHECK(l == SignalLayout{4, 1, 1, 1, 24, 1});
    CHECK(signalLayoutBits(l) == kSignalWordBits);
  }
  // An odd excess: the last pass stops at the first sense that makes it fit (fill before taste).
  {
    SignalLayout l = {12, 17, 1, 1, 1, 1};  // 33
    CHECK(harness::repairSignalLayout(l, seed) == 1);
    CHECK(l == SignalLayout{11, 17, 1, 1, 1, 1});
  }
  // A sense that fell or held is never lowered, and no sense goes below its width before.
  {
    const SignalLayout before = {8, 8, 0, 4, 4, 8};  // 32
    SignalLayout l = {0, 30, 0, 4, 4, 8};            // fill fell, taste rose: 46
    CHECK(harness::repairSignalLayout(l, before) == 14);
    CHECK(l == SignalLayout{0, 16, 0, 4, 4, 8});
  }
  // Every sense at 32 (192 bits) against the seed: 26 full passes (156 bits), then 4 more from
  // fill on: fill, taste, touch and acting end at 5, solid and light at 6.
  {
    SignalLayout l;
    l.fill(32);
    CHECK(harness::repairSignalLayout(l, seed) == 160);
    CHECK(l == SignalLayout{5, 5, 5, 5, 6, 6});
  }
  // A reference that is itself over 32 cannot be repaired to fit: refused (-1).
  {
    SignalLayout before;
    before.fill(6);
    SignalLayout l = before;
    CHECK(harness::repairSignalLayout(l, before) == -1);
  }
}

TEST_CASE("signal word 8: the gene list (format /2): one level gene per sense for expected and care "
          "and per axon width; plan axon widths searchable in every stage, the cord's and the "
          "feed axon's in stage 3; a /1 list and an out-of-guard range are refused",
          "[signal][search][part][gate1]") {
  using namespace evolab;
  Genome kite;
  REQUIRE(loadGenomeFile(std::string(EVOLAB_SOURCE_DIR) + "/data/genomes/gen0-kite.json", kite));
  for (const int stage : {1, 3}) {
    Genome copy = kite;
    std::map<std::string, const harness::GeneEntry*> byPath;
    const std::vector<harness::GeneEntry> genes = harness::catalogGenes(copy, stage);
    int widths = 0, searchableWidths = 0;
    for (const harness::GeneEntry& e : genes) {
      byPath[e.path] = &e;
      CHECK(e.path.find(".pattern[") == std::string::npos);
      if (e.path.find(".layout[") != std::string::npos) {
        ++widths;
        REQUIRE(e.level != nullptr);
        REQUIRE(e.layout != nullptr);
        CHECK(e.kind == harness::GeneKind::Float);
        CHECK(e.levelMax == kSignalWordBits);
        CHECK(*e.level == 1);  // the seed: width 1 per sense
        const bool plan = e.path.rfind("axon[", 0) == 0;
        CHECK(e.searchable == (plan || stage == 3));
        searchableWidths += e.searchable ? 1 : 0;
        if (e.searchable) {
          CHECK(e.lo == 0.0f);  // width 0 allowed (Paul), never seeded
          CHECK(e.hi == static_cast<float>(kSignalWordBits));
        }
      }
    }
    // 12 plan axons, the cord's and the feed axon, six senses each.
    CHECK(widths == static_cast<int>(kite.axons.size() + 2) * 6);
    CHECK(searchableWidths == static_cast<int>(kite.axons.size() + (stage == 3 ? 2 : 0)) * 6);
    // The computer's own slot: six expected and six care genes, levels 0..63 (care: its guard).
    for (const char* sense : {"fill", "taste", "touch", "acting", "solid", "light"}) {
      const std::string e = std::string("locus[4:C].register[0].expected[own].") + sense;
      const std::string c = std::string("locus[4:C].register[0].care[own].") + sense;
      REQUIRE(byPath.count(e) == 1);
      REQUIRE(byPath.count(c) == 1);
      CHECK(byPath[e]->searchable);
      CHECK(byPath[e]->level != nullptr);
      CHECK(byPath[e]->hi == static_cast<float>(kSignalLevelMax));
      CHECK(byPath[c]->hi == static_cast<float>(kCareLevelMax));
    }
    // An inert slot (no plan axon ends in that socket) stays fixed, every sense of it.
    int inert = 0;
    for (const harness::GeneEntry& e : genes) {
      if (e.path.find(".expected[s") != std::string::npos &&
          e.reason.rfind("inert", 0) == 0) {
        ++inert;
        CHECK_FALSE(e.searchable);
        CHECK(e.lo == e.hi);
      }
    }
    CHECK(inert > 0);
    CHECK(inert % 6 == 0);
  }
  // The writer's own list reads back; a /1 list is refused whole; a width range past 32 too.
  Genome copy = kite;
  const std::string list =
      harness::geneListToJson(harness::catalogGenes(copy, 1), "test", "test", 0.03f, 1);
  CHECK(list.find("\"evolab.search-genes/2\"") != std::string::npos);
  harness::SearchSpace space;
  std::string error;
  REQUIRE(harness::searchSpaceFromJson(list, kite, space, &error));
  CHECK(space.missingFromFile.empty());
  std::string old = list;
  old.replace(old.find("search-genes/2"), 14, "search-genes/1");
  CHECK_FALSE(harness::searchSpaceFromJson(old, kite, space, &error));
  CHECK(error.find("D202 step 5") != std::string::npos);
  const std::string key = "axon[1:M>2:A].layout[taste]\"";
  const std::size_t at = list.find(key);
  REQUIRE(at != std::string::npos);
  std::string wide = list;
  const std::string from = "\"range\": [0.000000, 32.000000]";
  const std::size_t range = wide.find(from, at);
  REQUIRE(range != std::string::npos);
  wide.replace(range, from.size(), "\"range\": [0.000000, 40.000000]");
  CHECK_FALSE(harness::searchSpaceFromJson(wide, kite, space, &error));
  CHECK(error.find("outside its levels 0..32") != std::string::npos);
  // The variation repairs a layout pushed past 32 against its parent and reads the repaired
  // widths back into the search's vector.
  REQUIRE(harness::searchSpaceFromJson(list, kite, space, &error));
  std::vector<float> x = harness::readGenes(kite, space);
  for (std::size_t j = 0; j < x.size(); ++j) {
    if (space.genes[j].path.rfind("axon[1:M>2:A].layout[", 0) == 0) {
      x[j] = 31.0f;
    }
  }
  Genome out;
  REQUIRE(harness::varyIndividual(kite, space, x, harness::architectureText(kite), out, &error));
  const AxonGenes& ma = out.axons[0];
  REQUIRE(ma.srcLocusId == 1);
  REQUIRE(ma.dstLocusId == 2);
  // 6 x 31 = 186 bits; every sense rose by 30; 25 full passes and 4 more take 154 bits.
  CHECK(ma.layout == SignalLayout{5, 5, 5, 5, 6, 6});
  const std::vector<float> back = harness::readGenes(out, space);
  for (std::size_t j = 0; j < x.size(); ++j) {
    if (space.genes[j].path == "axon[1:M>2:A].layout[fill]") {
      CHECK(back[j] == 5.0f);
      CHECK(x[j] == 5.0f);  // the vector is the genome as applied
    }
  }
  for (std::size_t a = 1; a < out.axons.size(); ++a) {
    CHECK(out.axons[a].layout == seedSignalLayout());
  }
}
