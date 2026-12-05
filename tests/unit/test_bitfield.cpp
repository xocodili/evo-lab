// Bit-field signals and bitwise matching (D165, Paul 2026-12-02).
//   (1) a cell's 6-bit signal is one bit per sense (fill, taste, touch, acting, solid, light; bit
//       0 first), each set when that reading on the level scale is above 0 and at least the
//       cell's own heritable threshold;
//   (2) a template holds per input a 6-bit pattern and a 6-bit care mask: match = agreeing cared
//       bits / cared bits, the best wins, ties to stack order, compared exactly;
//   (3) a pinned, starving actuator can act on "touch and hungry" with a second template;
//   (4) the seed search's bit flips change pattern and care bits, reproducibly, and never a
//       template count or a sense threshold (Paul 2026-12-02: the search tunes values only; a
//       threshold is a level, moved by the numeric operator only);
//   (5) the genome file round-trips the thresholds, patterns and masks (evolab.genome/3), and a
//       file of the format before (evolab.genome/2) loads converted;
//   (6) the search's variation and crossover keep the seed's architecture over 2,000 draws.

#include "harness/GeneCatalog.hpp"
#include "harness/Nsga2.hpp"
#include "harness/SeedSearch.hpp"
#include "sim/Capacities.hpp"
#include "sim/CampTopology.hpp"
#include "sim/CellConstants.hpp"
#include "sim/CellPopulation.hpp"
#include "sim/Chaos.hpp"
#include "sim/Genome.hpp"
#include "sim/GenomeIO.hpp"
#include "sim/NeuronSignal.hpp"
#include "sim/Organism.hpp"
#include "sim/StemBinding.hpp"
#include "sim/StemPhysics.hpp"
#include "sim/WorldConstants.hpp"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <fstream>
#include <iostream>
#include <map>
#include <sstream>
#include <string>
#include <tuple>
#include <vector>

namespace {

constexpr float kCell = evolab::kWorldCellSize;
constexpr std::size_t bit(evolab::SenseBit b) { return static_cast<std::size_t>(b); }

evolab::Organism spawnedKite(std::uint64_t seed) {
  evolab::Organism o = evolab::makeCamperOrganism(1, 0.0f, 0.0f, 1.0f, 100000, 0,
                                                  evolab::nominalBoneLength(kCell), 0.0f);
  evolab::Rng rng(seed);
  o.finalizeSpawn(evolab::kEntropyRate, rng);
  return o;
}

std::string readFile(const std::string& path) {
  std::ifstream in(path, std::ios::binary);
  std::ostringstream text;
  text << in.rdbuf();
  return text.str();
}

}  // namespace

TEST_CASE("bitfield 1: each bit of a cell's signal is set when its reading reaches the cell's own "
          "threshold; a cell without a cone or a light meter sends 0 there",
          "[bitfield][signal][part][gate1]") {
  using namespace evolab;
  CHECK(senseThresholdSeed() == 32);  // the old mid-scale seed 3.5 x 9 = 31.5, rounded once
  Organism o = spawnedKite(5);
  SkeletonNode& a = *o.findNode(kCampActuatorId);
  for (const SkeletonNode& n : o.nodes) {
    CHECK(n.senseThresholds == seedSenseThresholds());  // gen-0: the seed on every sense
  }
  const std::size_t cap = stem::cellCapacity(o, a);
  REQUIRE(cap > 8);
  a.activation = 0.0f;
  a.touchReading = 0.0f;
  a.store.assign(cap, 100);  // full
  const auto signal = [&]() { return stem::stemStateByte(o, a); };
  const auto has = [&](SenseBit b) { return ((signal() >> bit(b)) & 1u) != 0; };
  CHECK(has(SenseBit::Fill));
  CHECK_FALSE(has(SenseBit::Touch));
  CHECK_FALSE(has(SenseBit::Acting));
  // Touch is yes or no (Paul 2026-12-02): in contact it reads 1 and its bit is set, whatever the
  // other senses' thresholds (it has none; until then one contact read 1 / 2 against its own).
  a.touchReading = 1.0f;
  CHECK(has(SenseBit::Touch));
  a.senseThresholds.fill(kSignalLevelMax);
  CHECK(has(SenseBit::Touch));
  a.senseThresholds = seedSenseThresholds();
  // Fill: hungry 0 below the threshold.
  a.store.resize(cap / 4);
  CHECK_FALSE(has(SenseBit::Fill));
  a.senseThresholds[senseThresholdSlot(SenseBit::Fill)] = 1;
  CHECK(has(SenseBit::Fill));
  // Acting: the activation this tick.
  a.activation = 0.6f;
  CHECK(has(SenseBit::Acting));
  a.activation = 0.4f;
  CHECK_FALSE(has(SenseBit::Acting));
  // A reading of 0 never sets a bit, whatever the threshold; the actuator has no cone and no light
  // meter, so its solid and light bits stay 0 at threshold 0.
  a.senseThresholds[senseThresholdSlot(SenseBit::Solid)] = 0;
  a.senseThresholds[senseThresholdSlot(SenseBit::Light)] = 0;
  a.touchReading = 0.0f;  // out of contact: touch 0, no bit
  CHECK_FALSE(has(SenseBit::Solid));
  CHECK_FALSE(has(SenseBit::Light));
  CHECK_FALSE(has(SenseBit::Touch));
  CHECK(signal() <= kSignalLevelMax);
}

TEST_CASE("bitfield 2: templates match bit by bit through their care masks; the share of agreeing "
          "cared bits is compared exactly; ties go to the earlier template",
          "[bitfield][push][part][gate1]") {
  using evolab::RegisterTemplate;
  using evolab::stem::RegisterInputs;
  RegisterInputs in(evolab::kRegisterInputSlots);
  in[evolab::kRegisterOwnSlot] = 0b000100;  // touching, hungry
  in[1 + 1] = 0b000101;                     // a neighbour: touching, full
  // A: cares about own touch and fill: expects touching and hungry: 2 of 2.
  RegisterTemplate a;
  a.pattern[evolab::kRegisterOwnSlot] = 0b000100;
  a.care[evolab::kRegisterOwnSlot] = 0b000101;
  // B: cares about every bit of both: 6 of 6 own, 5 of 6 on socket 1 (fill differs): 11 of 12.
  RegisterTemplate b;
  b.pattern[evolab::kRegisterOwnSlot] = 0b000100;
  b.pattern[1 + 1] = 0b000100;
  b.care[evolab::kRegisterOwnSlot] = 0x3F;
  b.care[1 + 1] = 0x3F;
  CHECK(evolab::stem::templateMatch(a, in) == 1.0f);
  CHECK(evolab::stem::templateMatch(b, in) == Catch::Approx(11.0f / 12.0f));
  evolab::EnergyRegister reg;
  reg.templates = {b, a};
  float match = 0.0f;
  CHECK(evolab::stem::bestTemplate(reg, in, &match) == 1);
  CHECK(match == 1.0f);
  // Care decides: the same pattern with no care bit on the slot that differs ties A's share.
  b.care[1 + 1] = 0;
  reg.templates = {b, a};
  CHECK(evolab::stem::templateMatch(b, in) == 1.0f);
  CHECK(evolab::stem::bestTemplate(reg, in) == 0);  // 6/6 = 2/2: the earlier wins
  reg.templates = {a, b};
  CHECK(evolab::stem::bestTemplate(reg, in) == 0);
  // Exact shares (own slot 000100): 2 of 3 beats 3 of 5 from either place; 2 of 4 against 1 of 2
  // is a tie, which the earlier template wins.
  const auto own = [](std::uint8_t pattern, std::uint8_t care) {
    RegisterTemplate t;
    t.pattern[evolab::kRegisterOwnSlot] = pattern;
    t.care[evolab::kRegisterOwnSlot] = care;
    return t;
  };
  const RegisterTemplate twoOfThree = own(0b000101, 0b000111);   // bit 0 differs
  const RegisterTemplate threeOfFive = own(0b000111, 0b011111);  // bits 0, 1 differ
  const RegisterTemplate twoOfFour = own(0b000111, 0b001111);    // bits 0, 1 differ
  const RegisterTemplate oneOfTwo = own(0b000101, 0b000101);     // bit 0 differs
  REQUIRE(evolab::stem::templateMatchCount(twoOfThree, in).agreeing == 2);
  REQUIRE(evolab::stem::templateMatchCount(threeOfFive, in).agreeing == 3);
  REQUIRE(evolab::stem::templateMatchCount(twoOfFour, in).cared == 4);
  REQUIRE(evolab::stem::templateMatchCount(oneOfTwo, in).agreeing == 1);
  reg.templates = {threeOfFive, twoOfThree};
  CHECK(evolab::stem::bestTemplate(reg, in) == 1);
  reg.templates = {twoOfThree, threeOfFive};
  CHECK(evolab::stem::bestTemplate(reg, in) == 0);
  reg.templates = {oneOfTwo, twoOfFour};
  CHECK(evolab::stem::bestTemplate(reg, in) == 0);
  reg.templates = {twoOfFour, oneOfTwo};
  CHECK(evolab::stem::bestTemplate(reg, in) == 0);
  // No cared bit present (an absent slot): match 0.
  RegisterTemplate absent;
  absent.care[1 + 5] = 0x3F;
  CHECK(evolab::stem::templateMatch(absent, in) == 0.0f);
}

TEST_CASE("bitfield 3: a pinned, starving actuator with a second template \"touch and hungry: "
          "flagellum 0\" switches to it and stops pushing, and swims again when free",
          "[bitfield][push][part][gate1]") {
  using namespace evolab;
  Organism o = spawnedKite(7);
  SkeletonNode& a = *o.findNode(kCampActuatorId);
  std::size_t flagellum = a.socketTypes.size();
  for (std::size_t s = 0; s < a.socketTypes.size(); ++s) {
    if (a.socketTypes[s] == SocketType::Flagellum) {
      flagellum = s;
    }
  }
  REQUIRE(flagellum < a.socketTypes.size());
  REQUIRE(a.energyRegister.templates.size() == 1u);
  // Template 0 ("clear water"): its seed routing, flagellum at full, caring only that it is not
  // touching. Template 1 ("touch and hungry"): the same routing, flagellum 0, caring about touch
  // and fill and expecting touch 1, fill 0. (Test-authored genes: the search and evolution find
  // such templates; nothing here is in the world's code.)
  RegisterTemplate clear = a.energyRegister.templates[0];
  clear.pattern.assign(clear.pattern.size(), 0);
  clear.care.assign(clear.care.size(), 0);
  clear.care[kRegisterOwnSlot] = 1u << bit(SenseBit::Touch);
  clear.drive[flagellum] = kSignalLevelMax;
  RegisterTemplate blocked = clear;
  blocked.pattern[kRegisterOwnSlot] = 1u << bit(SenseBit::Touch);
  blocked.care[kRegisterOwnSlot] = (1u << bit(SenseBit::Touch)) | (1u << bit(SenseBit::Fill));
  blocked.drive[flagellum] = 0;
  a.energyRegister.templates = {clear, blocked};

  const std::size_t cap = stem::cellCapacity(o, a);
  const auto tick = [&](std::uint64_t t, float touch) {
    SkeletonNode& act = *o.findNode(kCampActuatorId);
    act.touchReading = touch;
    Rng rng(100 + t);
    stem::emitSignals(o, t, kEntropyRate, rng);
    stem::push(o, t, kEntropyRate, rng);
    std::uint64_t work = 0;
    for (const EmissionParcel& p : o.emissions) {
      if (p.kind == EmissionKind::Flagellum && p.nodeId == kCampActuatorId) {
        work += p.work;
      }
    }
    o.emissions.clear();
    return work;
  };
  // Starving (a quarter full, below its fill threshold) and pinned (one contact).
  a.store.assign(cap / 4, 100);
  const std::uint64_t pinnedWork = tick(1, 1.0f);
  const SkeletonNode& act = *o.findNode(kCampActuatorId);
  INFO("signal " << static_cast<int>(act.lastEmittedByte));
  CHECK((act.lastEmittedByte >> bit(SenseBit::Touch) & 1u) == 1u);
  CHECK((act.lastEmittedByte >> bit(SenseBit::Fill) & 1u) == 0u);
  CHECK(act.lastTemplate == 1);
  CHECK(act.lastMatch == 1.0f);
  CHECK(pinnedWork == 0u);
  // Free again: template 0 wins and the flagellum pushes.
  const std::uint64_t freeWork = tick(2, 0.0f);
  CHECK(o.findNode(kCampActuatorId)->lastTemplate == 0);
  CHECK(freeWork > 0u);
  // (No per-cell ledger check: the test sets the actuator's store directly.)
}

TEST_CASE("bitfield 4: the seed search's bit flips change pattern and care bits, reproducibly; "
          "never a template count or a sense threshold; the numeric genes still apply by path",
          "[bitfield][search][part][gate1]") {
  using namespace evolab;
  Genome seed;
  REQUIRE(loadGenomeFile(std::string(EVOLAB_SOURCE_DIR) + "/data/genomes/gen0-kite.json", seed));
  harness::SearchSpace space;
  std::string error;
  REQUIRE(harness::searchSpaceFromJson(
      readFile(std::string(EVOLAB_SOURCE_DIR) + "/data/search/stage1-genes.json"), seed, space,
      &error));
  INFO(error);
  // Paul 2026-12-02: no template count is searched (a list written before the ruling marks them
  // searchable: they are recorded as ignored, never searched), and a threshold is not bit-flipped.
  CHECK(space.bitPaths.count("locus[4:C].register[0].pattern[own]") == 1u);
  CHECK(space.bitPaths.count("locus[1:M].senseThreshold[touch]") == 0u);
  for (const std::string& p : space.bitPaths) {
    CHECK(p.find("senseThreshold") == std::string::npos);
    CHECK(p.find(".templates") == std::string::npos);
  }
  bool thresholdSearched = false;
  for (const harness::SearchGene& g : space.genes) {
    CHECK(g.path.find(".templates") == std::string::npos);
    thresholdSearched = thresholdSearched || g.path == "locus[1:M].senseThreshold[fill]";
  }
  CHECK(thresholdSearched);  // numerically
  for (const std::string& p : space.structuralIgnored) {
    CHECK(p.find(".register.templates") != std::string::npos);
  }
  const std::string seedArchitecture = harness::architectureText(seed);
  // At a rate of 0.25 per bit (the search's rate is its mutation probability; a high one here so
  // a few trials show every outcome).
  int changedGenomes = 0;
  int changedRegisters = 0;
  for (std::uint64_t k = 1; k <= 40; ++k) {
    Genome g = seed;
    Rng rng(k);
    changedRegisters += harness::mutateBits(g, space, 0.25f, rng);
    changedGenomes += genomeToJson(g) != genomeToJson(seed) ? 1 : 0;
    // Reproducible: the same stream gives the same genome.
    Genome again = seed;
    Rng rng2(k);
    harness::mutateBits(again, space, 0.25f, rng2);
    CHECK(genomeToJson(again) == genomeToJson(g));
    // The architecture is the seed's; the thresholds are untouched (no bit flips on a level).
    std::string why;
    CHECK(harness::sameArchitecture(seedArchitecture, g, &why));
    INFO(why);
    for (std::size_t i = 0; i < g.loci.size(); ++i) {
      CHECK(g.loci[i].senseThresholds == seed.loci[i].senseThresholds);
      CHECK(g.loci[i].energyRegister.templates.size() ==
            seed.loci[i].energyRegister.templates.size());
    }
    // The numeric genes apply onto the varied genome by path.
    CHECK(harness::applyGenesOnto(g, space, harness::readGenes(g, space), &why));
  }
  std::cout << "[bitfield 4] 40 genomes at rate 0.25: " << changedGenomes << " changed, "
            << changedRegisters << " registers flipped\n";
  CHECK(changedGenomes > 0);
  CHECK(changedRegisters >= changedGenomes);
  // Rate 0: nothing moves.
  Genome still = seed;
  Rng rng(1);
  CHECK(harness::mutateBits(still, space, 0.0f, rng) == 0);
  CHECK(genomeToJson(still) == genomeToJson(seed));
  // The guard sees a structural change (a template the world's operator would add).
  Genome grown = seed;
  grown.loci[0].energyRegister.templates.push_back(grown.loci[0].energyRegister.templates[0]);
  std::string why;
  CHECK_FALSE(harness::sameArchitecture(seedArchitecture, grown, &why));
  CHECK_FALSE(why.empty());
}

TEST_CASE("bitfield 5: the genome file round-trips thresholds, patterns and care masks; a file of "
          "the format before loads with seed thresholds and patterns converted from its levels",
          "[bitfield][genome][part][gate1]") {
  using namespace evolab;
  // Round trip (evolab.genome/4 since D173, 2026-12-04; was /3).
  Genome g = gen0SpawnGenome(42, kCell, kEntropyRate);
  std::uint8_t v = 3;
  for (LocusGenes& l : g.loci) {
    for (std::uint8_t& t : l.senseThresholds) {
      t = static_cast<std::uint8_t>((v += 7) & kSignalBitMask);
    }
    for (RegisterTemplate& t : l.energyRegister.templates) {
      for (std::size_t k = 0; k < t.pattern.size(); ++k) {
        t.pattern[k] = static_cast<std::uint8_t>((v += 5) & kSignalBitMask);
        t.care[k] = static_cast<std::uint8_t>((v += 11) & kSignalBitMask);
      }
    }
  }
  g.fruiting.placenta.cell.senseThresholds[senseThresholdSlot(SenseBit::Light)] = 9;
  const std::string text = genomeToJson(g);
  CHECK(text.find("\"format\": \"evolab.genome/6\"") != std::string::npos);  // D195 (was /5, /4, /3)
  CHECK(text.find("\"width\"") == std::string::npos);
  CHECK(text.find("\"expected\"") == std::string::npos);
  Genome back;
  std::string error;
  REQUIRE(genomeFromJson(text, back, &error));
  for (std::size_t i = 0; i < g.loci.size(); ++i) {
    CHECK(back.loci[i].senseThresholds == g.loci[i].senseThresholds);
    REQUIRE(back.loci[i].energyRegister.templates.size() ==
            g.loci[i].energyRegister.templates.size());
    for (std::size_t t = 0; t < g.loci[i].energyRegister.templates.size(); ++t) {
      CHECK(back.loci[i].energyRegister.templates[t].pattern ==
            g.loci[i].energyRegister.templates[t].pattern);
      CHECK(back.loci[i].energyRegister.templates[t].care ==
            g.loci[i].energyRegister.templates[t].care);
    }
  }
  CHECK(back.fruiting.placenta.cell.senseThresholds == g.fruiting.placenta.cell.senseThresholds);
  CHECK(genomeToJson(back) == text);

  // A file written before 2026-12-02 carries a touch threshold (six levels, touch's third): it
  // reads, the touch level dropped, to the same genome; touch has no threshold now.
  {
    CHECK(kSenseThresholdCount == 5u);
    std::string withTouch = text;
    std::size_t at = 0;
    int lists = 0;
    const std::string key = "\"senseThresholds\": [";
    while ((at = withTouch.find(key, at)) != std::string::npos) {
      at += key.size();
      // After the second level (fill, taste), the old touch level.
      std::size_t comma = withTouch.find(',', at);
      comma = withTouch.find(',', comma + 1);
      withTouch.insert(comma, ", 17");
      ++lists;
    }
    REQUIRE(lists == static_cast<int>(g.loci.size()) + 1);  // every locus and the placenta's cell
    Genome old;
    REQUIRE(genomeFromJson(withTouch, old, &error));
    for (std::size_t i = 0; i < g.loci.size(); ++i) {
      CHECK(old.loci[i].senseThresholds == g.loci[i].senseThresholds);
    }
    CHECK(old.fruiting.placenta.cell.senseThresholds == g.fruiting.placenta.cell.senseThresholds);
    CHECK(genomeToJson(old) == text);  // written back without it
  }

  // Legacy load (evolab.genome/2): the stage-1 library genome written before D165.
  const std::string path =
      std::string(EVOLAB_SOURCE_DIR) + "/data/genomes/library/stage1-pass4-ind1349.json";
  const std::string old = readFile(path);
  REQUIRE(old.find("evolab.genome/2") != std::string::npos);
  Genome legacy;
  REQUIRE(genomeFromJson(old, legacy, &error));
  // D191: converted on load, its recipes hold the gestation fill threshold (16) and the program's
  // setters lay in the seed's (32) before BIRTH. Was: every recipe threshold the seed.
  SenseThresholds gestating = seedSenseThresholds();
  gestating[senseThresholdSlot(SenseBit::Fill)] = gestationFillThreshold();
  REQUIRE_FALSE(legacy.program.empty());
  const std::vector<ProgramCellValues> adult = programBirthValues(legacy);
  REQUIRE(adult.size() == legacy.loci.size());
  for (const ProgramCellValues& v : adult) {
    CHECK(v.thresholds == seedSenseThresholds());
  }
  for (const LocusGenes& l : legacy.loci) {
    CHECK(l.senseThresholds == gestating);
    const std::vector<bool> wired = genomeWiredSlots(legacy, l.locusId, l.socketTypes.size() + 1);
    for (const RegisterTemplate& t : l.energyRegister.templates) {
      REQUIRE(t.pattern.size() == wired.size());
      for (std::size_t k = 0; k < wired.size(); ++k) {
        CHECK(t.care[k] == (wired[k] ? kSignalBitMask : 0));
        CHECK((t.pattern[k] == 0 || t.pattern[k] == kSignalBitMask));
        if (!wired[k]) {
          CHECK(t.pattern[k] == 0);
        }
      }
    }
  }
  CHECK(legacy.fruiting.placenta.cell.senseThresholds == seedSenseThresholds());
  // patternFromLevel at the seed: 31.5 rounds to 32 (all bits), 31.4 to 31 (none), 0 never.
  CHECK(patternFromLevel(31.5f, seedSenseThresholds()) == kSignalBitMask);
  CHECK(patternFromLevel(31.4f, seedSenseThresholds()) == 0);
  CHECK(patternFromLevel(0.0f, SenseThresholds{}) == 0);
  // Written back as the new format, it reads to the same genome.
  const std::string rewritten = genomeToJson(legacy);
  Genome again;
  REQUIRE(genomeFromJson(rewritten, again, &error));
  CHECK(genomeToJson(again) == rewritten);
}

TEST_CASE("bitfield 6: the seed search's variation and crossover keep the seed's architecture "
          "over 2,000 draws on the kite (template counts, socket counts, the axon list)",
          "[bitfield][search][part][gate1]") {
  using namespace evolab;
  namespace nsga2 = harness::nsga2;
  Genome seed;
  REQUIRE(loadGenomeFile(std::string(EVOLAB_SOURCE_DIR) + "/data/genomes/gen0-kite.json", seed));
  harness::SearchSpace space;
  std::string error;
  REQUIRE(harness::searchSpaceFromJson(
      readFile(std::string(EVOLAB_SOURCE_DIR) + "/data/search/stage1-genes.json"), seed, space,
      &error));
  const std::string seedArchitecture = harness::architectureText(seed);
  nsga2::Bounds bounds;
  std::vector<float> seedGenes;
  for (const harness::SearchGene& g : space.genes) {
    bounds.lo.push_back(g.lo);
    bounds.hi.push_back(g.hi);
    seedGenes.push_back(g.seed);
  }
  const nsga2::Params params{};  // the search's defaults
  const float rate = 1.0f / static_cast<float>(space.genes.size());  // as runSeedSearch
  const auto shape = [](const Genome& g) {
    std::vector<std::size_t> templates, sockets;
    std::vector<std::tuple<std::uint32_t, std::uint32_t, std::size_t, std::size_t>> axons;
    for (const LocusGenes& l : g.loci) {
      templates.push_back(l.energyRegister.templates.size());
      sockets.push_back(l.socketTypes.size());
    }
    for (const AxonGenes& a : g.axons) {
      axons.emplace_back(a.srcLocusId, a.dstLocusId, a.srcSocket, a.dstSocket);
    }
    return std::make_tuple(templates, sockets, axons);
  };
  const auto seedShape = shape(seed);
  // Gen 0 as the search makes it, then offspring generations (tournaments, SBX, polynomial
  // mutation, the bit flips, a child's bits from its first parent) until 2,000 draws.
  const std::size_t n = 20;
  std::uint64_t nextId = 1;
  nsga2::Rng rng(nsga2::generationSeed(7, 0));
  std::vector<nsga2::Individual> pop = nsga2::firstPopulation(seedGenes, bounds, params, n,
                                                              nextId, rng);
  std::map<std::uint64_t, Genome> genomeOf;
  Rng bitRng(rng.engine());
  int draws = 0, kept = 0, bitsMoved = 0, thresholdsMoved = 0;
  const auto check = [&](const Genome& child) {
    ++draws;
    std::string why;
    const bool same = harness::sameArchitecture(seedArchitecture, child, &why);
    INFO(why);
    CHECK(same);
    CHECK(shape(child) == seedShape);
    kept += same && shape(child) == seedShape ? 1 : 0;
    for (std::size_t i = 0; i < child.loci.size(); ++i) {
      const auto& ct = child.loci[i].energyRegister.templates;
      const auto& st = seed.loci[i].energyRegister.templates;
      bool moved = false;
      for (std::size_t t = 0; t < std::min(ct.size(), st.size()); ++t) {
        moved = moved || ct[t].pattern != st[t].pattern || ct[t].care != st[t].care;
      }
      bitsMoved += moved ? 1 : 0;
      thresholdsMoved += child.loci[i].senseThresholds != seed.loci[i].senseThresholds ? 1 : 0;
    }
  };
  for (std::size_t i = 0; i < pop.size(); ++i) {
    Genome g = seed;
    if (i > 0) {
      REQUIRE(harness::varyIndividual(seed, space, pop[i].genes, rate, bitRng, seedArchitecture,
                                      g, &error));
    }
    check(g);
    genomeOf[pop[i].id] = g;
  }
  for (int gen = 1; draws < 2000; ++gen) {
    nsga2::Rng grng(nsga2::generationSeed(7, gen));
    std::vector<nsga2::Individual> kids =
        nsga2::makeOffspring(pop, bounds, params, n, gen, nextId, grng);
    Rng genBitRng(grng.engine());
    for (nsga2::Individual& k : kids) {
      Genome g;
      REQUIRE(harness::varyIndividual(genomeOf.at(k.parentA), space, k.genes, rate, genBitRng,
                                      seedArchitecture, g, &error));
      check(g);
      genomeOf[k.id] = g;
    }
    pop = std::move(kids);  // the next parents: every child (no selection needed for the shape)
  }
  std::cout << "[bitfield 6] " << draws << " draws: " << kept
            << " with the seed's architecture; cells with moved pattern/care bits " << bitsMoved
            << ", with moved thresholds (numeric operator) " << thresholdsMoved << "\n";
  CHECK(draws >= 2000);
  CHECK(kept == draws);
  CHECK(bitsMoved > 0);  // the bit-flip operator is live
}
