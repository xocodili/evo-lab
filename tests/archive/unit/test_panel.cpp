// The scoring panel (Paul 2026-12-11, harness/Panel.hpp): the canonical encoding, the Kolmogorov
// judge (compression), the Adami judge (physical complexity), MODES' judging rules and intervals,
// the persistence filter, the controls, the scorecard and the build stamp. MODES' evaluations run
// the stage-3 search evaluation and are measured by evo-lab-panel, not here.
// panel/2 (QA qa6 M6): each rule below has a test that fails on a deliberately broken version
// (swapped conditional order, Miller-Madow in bits, both-direction or minority MODES counts, a
// one-sided interval, self-survival persistence, SEP arguments encoded, an alphabet change
// without a version bump, a resume that skips its settings check); the breakages and the failing
// tests are listed in the research log, 2026-12-11 (d).

#include "harness/GeneCatalog.hpp"
#include "harness/Panel.hpp"

#include "build_stamp.hpp"
#include "sim/Genome.hpp"
#include "sim/GenomeIO.hpp"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <random>
#include <set>
#include <string>
#include <vector>

namespace p = evolab::panel;

namespace {

const std::string kSeed =
    std::string(EVOLAB_SOURCE_DIR) + "/data/genomes/library/stage2-groove1-ind622-d196.json";
const std::string kKite = std::string(EVOLAB_SOURCE_DIR) + "/data/genomes/gen0-kite.json";
const std::string kGenes = std::string(EVOLAB_SOURCE_DIR) + "/data/search/stage3-genes-zeus.json";

evolab::Genome loadOrFail(const std::string& path) {
  evolab::Genome g;
  std::string e;
  INFO(path << ": " << e);
  REQUIRE(evolab::loadGenomeFile(path, g, &e));
  return g;
}

std::vector<std::string> readLines(const std::string& path) {
  std::ifstream in(path);
  std::vector<std::string> out;
  std::string line;
  while (std::getline(in, line)) {
    out.push_back(line);
  }
  return out;
}

std::filesystem::path tempDir(const std::string& tag) {
  const std::filesystem::path dir = std::filesystem::temp_directory_path() /
                                    ("evolab-panel-" + tag + "-" + std::to_string(std::random_device{}()));
  std::filesystem::create_directories(dir);
  return dir;
}

// An Encoding of one-byte sites with the given classes, paths and values (for the Adami tests).
p::Encoding byteEncoding(const std::vector<p::SiteClass>& cls, const std::vector<std::string>& paths,
                         const std::vector<std::uint8_t>& values) {
  p::Encoding e;
  for (std::size_t i = 0; i < values.size(); ++i) {
    p::Site s;
    s.path = paths[i];
    s.cls = cls[i];
    s.offset = static_cast<std::uint32_t>(e.bytes.size());
    e.sites.push_back(s);
    e.bytes.push_back(values[i]);
    for (int k = 1; k < p::siteClassBytes(cls[i]); ++k) {
      e.bytes.push_back(0);
    }
  }
  return e;
}
p::Encoding levelEncoding(const std::vector<std::uint8_t>& values) {
  std::vector<p::SiteClass> cls(values.size(), p::SiteClass::Level);
  std::vector<std::string> paths;
  for (std::size_t i = 0; i < values.size(); ++i) {
    paths.push_back("s" + std::to_string(i));
  }
  return byteEncoding(cls, paths, values);
}

// A genome's heritable content as text: its JSON with the identity reset (plan lineage and the
// instructions' report lines are not genes).
std::string geneText(evolab::Genome g) {
  g.lineage = {};
  for (evolab::build::Instruction& in : g.program) {
    in.line = 0;
  }
  return evolab::genomeToJson(g, "x");
}

}  // namespace

TEST_CASE("panel 1: the canonical encoding is deterministic, holds genes only, and is equal "
          "exactly when the genomes are",
          "[part][gate1][panel]") {
  const evolab::Genome g = loadOrFail(kSeed);
  const std::vector<std::uint8_t> a = p::canonicalBytes(g);
  REQUIRE(!a.empty());
  CHECK(p::canonicalBytes(g) == a);
  CHECK(p::encodeGenome(g).bytes == a);

  // Through JSON with another note: the same bytes.
  evolab::Genome viaJson;
  std::string e;
  REQUIRE(evolab::genomeFromJson(evolab::genomeToJson(g, "another note entirely"), viaJson, &e));
  CHECK(p::canonicalBytes(viaJson) == a);

  // Identity is not heritable: plan lineage and the instructions' report lines.
  evolab::Genome relabelled = g;
  relabelled.lineage.generation = 17;
  relabelled.lineage.planId = 123456;
  relabelled.lineage.parentPlanId = 654321;
  REQUIRE(!relabelled.program.empty());
  for (evolab::build::Instruction& in : relabelled.program) {
    in.line += 1000;
  }
  CHECK(p::canonicalBytes(relabelled) == a);
  CHECK(p::genomeHash(relabelled) == p::genomeHash(g));

  // The site table covers the bytes exactly, in order.
  const p::Encoding enc = p::encodeGenome(g);
  std::size_t at = 0;
  for (const p::Site& s : enc.sites) {
    CHECK(s.offset == at);
    at += static_cast<std::size_t>(p::siteClassBytes(s.cls));
  }
  CHECK(at == enc.bytes.size());

  // Property (QA qa6 M6): copy mutants by the world's copy, at a high rate so most differ.
  // Canonical bytes are equal exactly when the genomes' heritable content is.
  evolab::Rng rng(20261211);
  const evolab::GenomeCopyRates rates = evolab::worldCopyRates(0.05f);
  std::vector<evolab::Genome> mutants;
  for (int i = 0; i < 60; ++i) {
    evolab::Rng r = rng.fork(static_cast<std::uint64_t>(i % 40));  // repeats: equal genomes
    mutants.push_back(evolab::copyGenomeWithEntropy(g, r, rates));
  }
  int equalPairs = 0, differentPairs = 0;
  for (std::size_t i = 0; i < mutants.size(); ++i) {
    for (std::size_t j = i + 1; j < mutants.size(); ++j) {
      const bool sameGenome = geneText(mutants[i]) == geneText(mutants[j]);
      const bool sameBytes = p::canonicalBytes(mutants[i]) == p::canonicalBytes(mutants[j]);
      CHECK(sameGenome == sameBytes);
      (sameGenome ? equalPairs : differentPairs) += 1;
    }
  }
  CHECK(equalPairs >= 20);
  CHECK(differentPairs > 1000);
}

TEST_CASE("panel 2: Kolmogorov: the conditional is C(y x) - C(y) in that order; a genome given "
          "itself costs about nothing",
          "[part][gate1][panel]") {
  // The order, pinned with a compressor whose size depends on the first byte: x starts with 'X'.
  // C(y x) - C(y) = |x|; the swapped C(x y) - C(y) would be |x| + 1000.
  const p::Compressor mock{"mock-order", "0", "first-byte",
                           [](const std::uint8_t* d, std::size_t n) {
                             return n + (n > 0 && d[0] == 'X' ? std::size_t{1000} : 0);
                           },
                           true};
  const std::vector<std::uint8_t> mx = {'X', 1, 2, 3, 4, 5, 6, 7};
  const std::vector<std::uint8_t> my = {'y', 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9};
  const p::KolmogorovResult km = p::kolmogorov(mx, my, {mock});
  CHECK(km.condBytes == static_cast<double>(mx.size()));
  CHECK(km.per.front().overhead == 0);  // a 1-byte input costs 1: no framing

  if (p::compressors().empty()) {
    SKIP("this build has no compressor (xz, zstd or bzip2)");
  }
  const std::vector<std::uint8_t> x = p::canonicalBytes(loadOrFail(kSeed));
  const std::vector<std::uint8_t> kite = p::canonicalBytes(loadOrFail(kKite));
  std::vector<std::uint8_t> noise(x.size());
  std::mt19937_64 rng(7);
  for (std::uint8_t& b : noise) {
    b = static_cast<std::uint8_t>(rng() & 0xFFu);
  }
  const p::KolmogorovResult self = p::kolmogorov(x, x);
  const p::KolmogorovResult vsKite = p::kolmogorov(x, kite);
  const p::KolmogorovResult vsNoise = p::kolmogorov(x, noise);
  INFO("C(x) " << self.cBytes << ", C(x|x) " << self.condBytes << ", C(x|kite) "
               << vsKite.condBytes << ", C(x|noise) " << vsNoise.condBytes);
  CHECK(self.cBytes > 0.0);
  CHECK(self.condBytes < 0.05 * self.cBytes);  // about 0: a back-reference
  CHECK(self.condBytes < vsKite.condBytes);
  CHECK(std::fabs(vsNoise.condBytes - self.cBytes) < 0.1 * self.cBytes);  // noise tells nothing

  // An asymmetric pair: a = y || r (r: 600 random bytes). Given y, a costs about |r|; given a, y
  // costs about nothing. A conditional with the wrong subtrahend, C(y a) - C(a), gives ~0 for both.
  std::vector<std::uint8_t> r(600);
  for (std::uint8_t& b : r) {
    b = static_cast<std::uint8_t>(rng() & 0xFFu);
  }
  std::vector<std::uint8_t> ya = x;
  ya.insert(ya.end(), r.begin(), r.end());
  const double aGivenY = p::kolmogorov(ya, x).condBytes;
  const double yGivenA = p::kolmogorov(x, ya).condBytes;
  INFO("C(y r | y) " << aGivenY << ", C(y | y r) " << yGivenA);
  CHECK(aGivenY > 0.85 * r.size());
  CHECK(aGivenY < 1.15 * r.size());
  CHECK(yGivenA < 0.1 * r.size());

  // bzip2 is not in the conditional's minimum (QA qa6 m3).
  for (const p::CompressorResult& c : self.per) {
    CHECK(c.conditional == (c.name != "bzip2"));
  }
  CHECK(self.condBest != "bzip2");
}

TEST_CASE("panel 2b: Kolmogorov: each compressor's framing is its 1-byte output minus that byte "
          "(xz's empty stream has no block)",
          "[part][gate1][panel]") {
  if (p::compressors().empty()) {
    SKIP("this build has no compressor");
  }
  const std::vector<std::uint8_t> zeros(64, 0);
  for (p::Compressor c : p::compressors()) {
    c.conditional = true;  // alone, so it must serve the conditional too
    const p::KolmogorovResult k = p::kolmogorov(zeros, zeros, {c});
    const p::CompressorResult& r = k.per.front();
    INFO(c.name << ": empty " << r.emptySize << ", overhead " << r.overhead << ", C(64 zeros) "
                << r.cx);
    // 64 equal bytes carry a byte and a count: every compressor's corrected size is small. With
    // the empty-input overhead, xz's would be about 20 bytes higher (QA qa6 m1).
    CHECK(r.cx >= 1.0);
    CHECK(r.cx <= 12.0);
  }
}

TEST_CASE("panel 3: Adami: Hmax by class, Miller-Madow in nats, site groups and alignment by path",
          "[part][gate1][panel]") {
  // Identical members: C_phys of each group is its Hmax, by hand: 3 levels (6 bits each), 2 widths
  // (log2 33) and a bool (1 bit) searchable; one non-searchable level (6); an Int and a length
  // (no finite alphabet: no C_phys); an id and loci.n (fixed by construction).
  using C = p::SiteClass;
  const std::vector<C> cls = {C::Level, C::Level, C::Level, C::Width, C::Width, C::Bool,
                              C::Level, C::Int,   C::Length, C::Id,   C::Length};
  const std::vector<std::string> paths = {"g0", "g1", "g2", "g3", "g4", "g5",
                                          "other.level", "program[0].a", "program.n",
                                          "loci[0].locusId", "loci.n"};
  const std::vector<std::uint8_t> v = {1, 2, 3, 4, 5, 1, 7, 8, 9, 10, 11};
  p::AdamiOptions o;
  o.searchable = {"g0", "g1", "g2", "g3", "g4", "g5"};
  const std::vector<p::Encoding> same(10, byteEncoding(cls, paths, v));
  const p::AdamiResult r = p::adami(same, {}, o);
  const double a = 3 * 6.0 + 2 * 5.044394119358453 + 1.0;
  CHECK(r.searchable.sites == 6);
  CHECK(std::fabs(r.searchable.cRaw - a) < 1e-9);
  CHECK(std::fabs(r.searchable.cMM - a) < 1e-9);
  CHECK(r.heritable.sites == 1);
  CHECK(std::fabs(r.heritable.cMM - 6.0) < 1e-12);
  CHECK(r.heritableUnbounded.sites == 2);
  CHECK(r.heritableUnbounded.cMM == 0.0);  // no Hmax, no C_phys
  CHECK(r.fixed.sites == 2);
  CHECK(r.fixed.varying == 0);

  // Miller-Madow, exactly: 80 symbols, 10 values 8 times each. Plug-in log2 10; corrected by
  // (m - 1) / 2N = 9 / 160 NATS, then converted (adding it in bits would give 3.3782).
  std::vector<std::uint64_t> col;
  for (int i = 0; i < 80; ++i) {
    col.push_back(static_cast<std::uint64_t>(i % 10));
  }
  double hRaw = 0, hMM = 0;
  int m = 0;
  p::siteEntropy(col, hRaw, hMM, m);
  CHECK(m == 10);
  CHECK(std::fabs(hRaw - std::log2(10.0)) < 1e-12);
  CHECK(std::fabs(hMM - (std::log(10.0) + 9.0 / 160.0) / std::log(2.0)) < 1e-12);
  // Unbiased at N = 80 where the sample covers the alphabet (4 equiprobable symbols, 2 bits): the
  // plug-in's mean is low by ~3/(160 ln 2) = 0.027 bits; Miller-Madow's mean is within 0.004.
  {
    std::mt19937_64 g(5);
    double sumRaw = 0, sumMM = 0;
    const int reps = 20000;
    for (int k = 0; k < reps; ++k) {
      std::vector<std::uint64_t> s(80);
      for (std::uint64_t& x : s) {
        x = g() % 4;
      }
      int mm = 0;
      p::siteEntropy(s, hRaw, hMM, mm);
      sumRaw += hRaw;
      sumMM += hMM;
    }
    INFO("mean plug-in " << sumRaw / reps << ", mean Miller-Madow " << sumMM / reps);
    CHECK(std::fabs(sumMM / reps - 2.0) < 0.004);
    CHECK(2.0 - sumRaw / reps > 0.02);
  }

  // Uniformly random 64-level sites: C_phys per site about 0 once the plug-in bias is corrected.
  std::mt19937_64 rng(11);
  const int sites = 40;
  const int n = 4000;
  std::vector<p::Encoding> noise;
  p::AdamiOptions on;
  for (int i = 0; i < sites; ++i) {
    on.searchable.insert("s" + std::to_string(i));
  }
  for (int k = 0; k < n; ++k) {
    std::vector<std::uint8_t> vals(sites);
    for (std::uint8_t& b : vals) {
      b = static_cast<std::uint8_t>(rng() % 64);
    }
    noise.push_back(levelEncoding(vals));
  }
  const p::AdamiResult rn = p::adami(noise, {}, on);
  INFO("raw " << rn.searchable.cRaw / sites << " bits/site, MM " << rn.searchable.cMM / sites);
  CHECK(std::fabs(rn.searchable.cMM / sites) < 0.01);
  CHECK(rn.searchable.cRaw > rn.searchable.cMM);

  // A member of another layout is excluded from (b) and (c), with a reason, but its searchable
  // paths still count in (a); a path it lacks is counted missing.
  std::vector<p::Encoding> mixed(5, levelEncoding({1, 2, 3}));
  mixed.push_back(levelEncoding({1, 2}));
  p::AdamiOptions om;
  om.searchable = {"s0", "s1", "s2"};
  const p::AdamiResult rm = p::adami(mixed, {"a", "b", "c", "d", "e", "short"}, om);
  CHECK(rm.members == 6);
  CHECK(rm.aligned == 5);
  CHECK(rm.excluded == 1);
  REQUIRE(rm.exclusions.size() == 1);
  CHECK(rm.exclusions.front().rfind("short:", 0) == 0);
  CHECK(rm.searchable.sites == 3);
  CHECK(rm.searchableMissing == 1);
  for (const p::AdamiSite& s : rm.sites) {
    CHECK(s.n == (s.path == "s2" ? 5 : 6));
  }
}

TEST_CASE("panel 4: the scorecard only appends, every row carries panel and encoding versions; "
          "population hashes ignore order; the build stamp is there",
          "[part][gate1][panel]") {
  const std::filesystem::path dir = tempDir("card");
  const std::string path = (dir / "panel-scorecard.csv").string();
  p::ScoreRow row{"genome", "abc", "test", 1, "kolmogorov", "c_bytes", "1", "k=v", "", ""};
  {
    p::Scorecard first(path);
    REQUIRE(first.append({row, row}));
  }
  const std::vector<std::string> once = readLines(path);
  REQUIRE(once.size() == 3);
  CHECK(once.front() == p::scorecardHeader());
  CHECK(once.front().find("panel_version,encoding_version") != std::string::npos);
  for (std::size_t i = 1; i < once.size(); ++i) {
    CHECK(once[i].find(std::string(",") + p::kPanelVersion + "," + p::kEncodingVersion + ",") !=
          std::string::npos);
  }
  {
    p::Scorecard second(path);
    row.value = "2";
    REQUIRE(second.append({row}));
  }
  const std::vector<std::string> twice = readLines(path);
  REQUIRE(twice.size() == 4);
  CHECK(std::equal(once.begin(), once.end(), twice.begin()));  // the earlier rows are kept
  CHECK(std::count(twice.begin(), twice.end(), p::scorecardHeader()) == 1);
  // A file that is not a panel/2 scorecard is never written to.
  const std::string other = (dir / "other.csv").string();
  { std::ofstream(other) << "something,else\n"; }
  p::Scorecard third(other);
  std::string e;
  CHECK_FALSE(third.append({row}, &e));
  CHECK(readLines(other).size() == 1);
  std::filesystem::remove_all(dir);

  CHECK(p::populationHash({"b1", "a2", "c3"}) == p::populationHash({"c3", "b1", "a2"}));
  CHECK(p::populationHash({"b1", "a2", "c3"}) != p::populationHash({"b1", "a2"}));

  const std::string hash = evolab::stamp::kSourceHash;
  CHECK(hash.size() == 64);
  CHECK(hash.find_first_not_of("0123456789abcdef") == std::string::npos);
  const auto stamp = p::buildStamp();
  REQUIRE(stamp.size() == 6);
  CHECK(stamp[2].first == "build_source_hash");
  CHECK(stamp[2].second == hash);
}

TEST_CASE("panel 5: MODES counts a knockout only if it lowers an objective in a majority of rooms "
          "by a mean above delta",
          "[part][gate1][panel]") {
  const std::vector<double> base = {0.5, 0.5, 0.5};
  // Raises in every room: never informative (Dolson: a knockout that helps is not a contribution).
  {
    const p::ObjectiveVerdict v = p::judgeKnockout(base, {0.9, 0.9, 0.9});
    CHECK(v.higher == 3);
    CHECK_FALSE(v.lowers(0.0));
    CHECK(v.raises(0.1));
  }
  // Lowers hugely in one room of three: a minority, not informative, whatever the mean.
  {
    const p::ObjectiveVerdict v = p::judgeKnockout(base, {0.0, 0.5, 0.5});
    CHECK(v.lower == 1);
    CHECK(v.meanChange < -0.1);
    CHECK_FALSE(v.lowers(0.0));
  }
  // Lowers in two of three, a mean decrease of 0.1: informative below delta 0.1, not above.
  {
    const p::ObjectiveVerdict v = p::judgeKnockout(base, {0.35, 0.35, 0.5});
    CHECK(v.lowers(0.0));
    CHECK(v.lowers(0.099));
    CHECK_FALSE(v.lowers(0.101));
  }
  // Lowers slightly in two rooms, raises a lot in one: a majority, but the mean is a gain.
  {
    const p::ObjectiveVerdict v = p::judgeKnockout(base, {0.49, 0.49, 1.0});
    CHECK(v.lower == 2);
    CHECK_FALSE(v.lowers(0.0));
  }
  // The tally over a sweep: each objective on its own, raises apart.
  p::ModesResult r;
  r.deltas = {0.0, 0.01, 0.1};
  for (const std::uint64_t room : {1u, 2u, 3u}) {
    p::ModesRoom m;
    m.room = room;
    m.progress = 0.5;
    m.homeostasis = 0.9;
    r.base.push_back(m);
  }
  const auto effect = [](std::vector<double> pr, std::vector<double> ho) {
    p::KnockoutEffect k;
    k.progress = std::move(pr);
    k.homeostasis = std::move(ho);
    return k;
  };
  r.effects = {effect({0.3, 0.3, 0.3}, {0.9, 0.9, 0.9}),       // progress -0.2
               effect({0.5, 0.5, 0.5}, {0.895, 0.895, 0.9}),   // homeostasis -0.0033
               effect({0.9, 0.9, 0.9}, {0.9, 0.9, 0.9}),       // progress raised
               effect({0.0, 0.5, 0.5}, {0.9, 0.9, 0.9}),       // one room only
               effect({0.5, 0.5, 0.5}, {0.9, 0.9, 0.9})};      // no change
  p::tallyModes(r);
  CHECK(r.changedAnyRoom == 4);
  CHECK(r.lowersProgress == std::vector<int>{1, 1, 1});
  CHECK(r.lowersHomeostasis == std::vector<int>{1, 0, 0});
  CHECK(r.lowersEither == std::vector<int>{2, 1, 1});
  CHECK(r.lowersBoth == std::vector<int>{0, 0, 0});
  CHECK(r.raisesProgress == std::vector<int>{1, 1, 1});
  CHECK(r.raisesHomeostasis == std::vector<int>{0, 0, 0});
}

TEST_CASE("panel 6: the Wilson interval and the exact finite-population interval",
          "[part][gate1][panel]") {
  double lo = 0, hi = 0;
  p::wilson(49, 200, lo, hi);  // QA qa6: 171.7..278.4 of 901
  CHECK(std::fabs(lo - 0.1905686808903718) < 1e-12);
  CHECK(std::fabs(hi - 0.30904243556203415) < 1e-12);
  int a = 0, b = 0;
  p::hypergeometricInterval(49, 200, 901, 0.95, a, b);  // QA qa6: 175..273
  CHECK(a == 175);
  CHECK(b == 273);
  p::hypergeometricInterval(0, 4, 901, 0.95, a, b);  // independent: Python, math.comb
  CHECK(a == 0);
  CHECK(b == 541);
  p::hypergeometricInterval(3, 10, 50, 0.95, a, b);
  CHECK(a == 5);
  CHECK(b == 31);
  p::hypergeometricInterval(10, 10, 50, 0.95, a, b);  // the whole sample: up to the population
  CHECK(b == 50);
}

TEST_CASE("panel 7: the encoding version is pinned; SEP is its op byte alone",
          "[part][gate1][panel]") {
  const evolab::Genome g = loadOrFail(std::string(EVOLAB_SOURCE_DIR) + "/" + p::kEncodingPinGenome);
  // A change to the encoding or to any alphabet changes the fingerprint: bump kEncodingVersion
  // (Panel.hpp, with a line in its version list) and renew kEncodingPinFingerprint.
  INFO("fingerprint " << p::encodingFingerprint(g) << " under " << p::kEncodingVersion);
  CHECK(p::encodingFingerprint(g) == p::kEncodingPinFingerprint);
  CHECK(p::alphabetsText().find("op=" + std::to_string(evolab::build::kOpCount) + ";") !=
        std::string::npos);

  // SEP (D238): one byte, its op, whatever its unread fields hold.
  evolab::Genome withSep = g;
  evolab::build::Instruction sep;
  sep.op = evolab::build::Op::Sep;
  withSep.program.insert(withSep.program.begin() + 3, sep);
  const p::Encoding base = p::encodeGenome(g);
  const p::Encoding e = p::encodeGenome(withSep);
  CHECK(e.bytes.size() == base.bytes.size() + 1);
  std::size_t sepSites = 0;
  for (std::size_t i = 0; i < e.sites.size(); ++i) {
    if (e.sites[i].cls == p::SiteClass::Op &&
        e.rawSymbol(i) == static_cast<std::uint64_t>(evolab::build::Op::Sep)) {
      ++sepSites;
      // The next site is the next instruction's op (no argument of SEP's in between).
      REQUIRE(i + 1 < e.sites.size());
      CHECK(e.sites[i + 1].cls == p::SiteClass::Op);
    }
  }
  CHECK(sepSites == 1);
  evolab::Genome junk = withSep;
  junk.program[3].a = 7;
  junk.program[3].b = 2;
  junk.program[3].value = 3.5f;
  CHECK(p::canonicalBytes(junk) == e.bytes);
}

TEST_CASE("panel 8: a MODES resume is refused unless the detail file has the same settings hash",
          "[part][gate1][panel]") {
  const std::filesystem::path dir = tempDir("resume");
  const std::string same = (dir / "same.csv").string();
  const std::string other = (dir / "other.csv").string();
  const std::string old = (dir / "old.csv").string();
  { std::ofstream(same) << p::resumeHeader("aaaa1111", "genome=x rooms=1:selection") << "\npath\n"; }
  { std::ofstream(other) << p::resumeHeader("bbbb2222", "genome=x rooms=42:held_out") << "\npath\n"; }
  { std::ofstream(old) << "path,rule,before,null,already_null,progress,homeostasis,ms\n"; }
  std::string why;
  CHECK(p::checkResumeHeader(same, "aaaa1111", &why));
  CHECK_FALSE(p::checkResumeHeader(other, "aaaa1111", &why));
  CHECK(why.find("refused") != std::string::npos);
  CHECK_FALSE(p::checkResumeHeader(old, "aaaa1111", &why));  // a panel/1 file (QA qa6 M2)
  CHECK_FALSE(p::checkResumeHeader((dir / "missing.csv").string(), "aaaa1111", &why));
  std::filesystem::remove_all(dir);
}

TEST_CASE("panel 9: group (c) is fixed by construction: the world's copy never changes it",
          "[part][gate1][panel]") {
  const evolab::Genome seed = loadOrFail(kSeed);
  std::set<std::string> searchable;
  {
    evolab::harness::SearchSpace space;
    std::string e;
    REQUIRE(evolab::harness::loadSearchSpace(kGenes, seed, space, &e));
    for (const auto& g : space.genes) {
      searchable.insert(g.path);
    }
  }
  const auto byGroup = [&](const evolab::Genome& g, p::SiteGroup group) {
    const p::Encoding e = p::encodeGenome(g);
    std::map<std::string, std::uint64_t> out;
    for (std::size_t i = 0; i < e.sites.size(); ++i) {
      if (p::siteGroup(e.sites[i], searchable) == group) {
        out.emplace(e.sites[i].path, e.rawSymbol(i));
      }
    }
    return out;
  };
  const auto fixed0 = byGroup(seed, p::SiteGroup::Fixed);
  const auto heritable0 = byGroup(seed, p::SiteGroup::Heritable);
  REQUIRE(fixed0.size() > 20);
  // 30 lineages of 10 chained copies at 10x the world's rate: (c) never moves, (b) does.
  const evolab::GenomeCopyRates rates = evolab::worldCopyRates(0.3f);
  std::set<std::string> heritableMoved;
  int layoutChanged = 0;
  const std::string key0 = p::encodeGenome(seed).layoutKey();
  for (std::uint64_t lineage = 0; lineage < 30; ++lineage) {
    evolab::Genome g = seed;
    for (std::uint64_t k = 0; k < 10; ++k) {
      evolab::Rng rng(lineage * 1000 + k + 1);
      g = evolab::copyGenomeWithEntropy(g, rng, rates);
      evolab::normaliseBuildOrder(g);
      CHECK(byGroup(g, p::SiteGroup::Fixed) == fixed0);
      for (const auto& [path, v] : byGroup(g, p::SiteGroup::Heritable)) {
        const auto it = heritable0.find(path);
        if (it != heritable0.end() && it->second != v) {
          heritableMoved.insert(path);  // a seed path whose value the copies moved
        }
      }
      layoutChanged += p::encodeGenome(g).layoutKey() != key0 ? 1 : 0;
    }
  }
  INFO("heritable paths moved " << heritableMoved.size() << " of " << heritable0.size()
                                << "; copies with another layout " << layoutChanged << " of 300");
  CHECK(heritableMoved.size() > heritable0.size() / 2);
  CHECK(layoutChanged > 0);
}

TEST_CASE("panel 10: persistence counts descendants, not the member carried by elitism",
          "[part][gate1][panel]") {
  // gen 0: 1, 2. gen 1: 1 (an elite, no child), 3 (child of 2). gen 2: 1, 4 (child of 3).
  // gen 3: 5 (child of 1 and 4).
  const std::filesystem::path dir = tempDir("lineage");
  const std::vector<std::vector<std::string>> gens = {
      {"0,1,0,0,0", "0,2,0,0,0"},
      {"1,1,0,0,0", "1,3,2,0,1"},
      {"2,1,0,0,0", "2,4,3,3,2"},
      {"3,5,1,4,3"}};
  for (std::size_t g = 0; g < gens.size(); ++g) {
    const std::filesystem::path d = dir / ("gen-000" + std::to_string(g));
    std::filesystem::create_directories(d);
    std::ofstream out(d / "population.csv");
    out << "gen,id,parent_a,parent_b,born,rank\n";
    for (const std::string& row : gens[g]) {
      out << row << ",0\n";
    }
  }
  int last = -1;
  std::string e;
  const std::vector<p::LineageRow> rows = p::readLineage(dir.string(), last, &e);
  REQUIRE(last == 3);
  REQUIRE(rows.size() == 7);
  const p::PersistenceResult t1 = p::persistence(rows, last, 1);
  CHECK(t1.measurable == std::vector<int>{2, 2, 2, 0});
  CHECK(t1.pass == std::vector<int>{1, 1, 2, 0});  // gen 0: 2 passes (3); 1 does not (only itself)
  const p::PersistenceResult t2 = p::persistence(rows, last, 2);
  CHECK(t2.pass == std::vector<int>{1, 2, 0, 0});  // gen 0: 2 via 4; gen 1: 1 via 5, 3 via 5
  CHECK(p::lastDescendantGeneration(rows, last, 1) == 3);
  CHECK(p::lastDescendantGeneration(rows, last, 5) == -1);
  std::filesystem::remove_all(dir);
}

TEST_CASE("panel 11: the controls: random values keep the layout; C(x) lies between its "
          "constant and random controls",
          "[part][gate1][panel]") {
  const evolab::Genome g = loadOrFail(kSeed);
  const p::Encoding e = p::encodeGenome(g);
  const p::RangeMap none;
  const std::vector<std::uint8_t> r1 = p::randomValueBytes(e, none, 1);
  CHECK(r1 == p::randomValueBytes(e, none, 1));
  CHECK(r1 != p::randomValueBytes(e, none, 2));
  const std::vector<std::uint8_t> c0 = p::constantValueBytes(e);
  const p::Encoding re = p::withBytes(e, r1);
  const p::Encoding ce = p::withBytes(e, c0);
  CHECK(re.layoutKey() == e.layoutKey());
  int valueChanged = 0;
  for (std::size_t i = 0; i < e.sites.size(); ++i) {
    if (p::siteClassIsValue(e.sites[i].cls)) {
      valueChanged += re.rawSymbol(i) != e.rawSymbol(i) ? 1 : 0;
      CHECK(ce.rawSymbol(i) == 0);
    } else {
      CHECK(re.rawSymbol(i) == e.rawSymbol(i));
      CHECK(ce.rawSymbol(i) == e.rawSymbol(i));
    }
  }
  CHECK(valueChanged > 1000);
  if (!p::compressors().empty()) {
    const double cx = p::kolmogorov(e.bytes, e.bytes).cBytes;
    const double cr = p::kolmogorov(r1, e.bytes).cBytes;
    const double cc = p::kolmogorov(c0, e.bytes).cBytes;
    INFO("C(constant) " << cc << ", C(seed) " << cx << ", C(random) " << cr);
    CHECK(cc < cx);
    CHECK(cx < cr);
  }
}

TEST_CASE("panel 12: neutral controls are deterministic, keep the population size, and the "
          "search-ops control keeps the seed's architecture; composition and fixation",
          "[part][gate1][panel]") {
  const evolab::Genome seed = loadOrFail(kSeed);
  std::vector<p::NeutralMember> start;
  for (std::uint64_t id = 1; id <= 6; ++id) {
    start.push_back({id, 0, 0, 0, seed});
  }
  p::NeutralOptions o;
  o.generations = 3;
  o.seed = 9;
  o.entropyRate = 0.03f;
  const auto a = p::neutralRun(start, o);
  const auto b = p::neutralRun(start, o);
  REQUIRE(a.size() == 4);
  bool anyChange = false;
  for (std::size_t g = 0; g < a.size(); ++g) {
    REQUIRE(a[g].size() == start.size());
    for (std::size_t i = 0; i < a[g].size(); ++i) {
      CHECK(p::canonicalBytes(a[g][i].genome) == p::canonicalBytes(b[g][i].genome));
      anyChange = anyChange || p::canonicalBytes(a[g][i].genome) != p::canonicalBytes(seed);
      if (g > 0) {
        const auto& prev = a[g - 1];
        CHECK(std::any_of(prev.begin(), prev.end(),
                          [&](const p::NeutralMember& m) { return m.id == a[g][i].parentA; }));
        CHECK(a[g][i].born == static_cast<int>(g));
      }
    }
  }
  CHECK(anyChange);

  p::NeutralOptions s;
  s.mode = p::NeutralMode::SearchOps;
  s.generations = 2;
  s.seed = 9;
  std::string e;
  REQUIRE(evolab::harness::loadSearchSpace(kGenes, seed, s.space, &e));
  s.seedArchitecture = evolab::harness::architectureText(seed);
  const auto c = p::neutralRun(start, s);
  REQUIRE(c.size() == 3);
  for (const auto& gen : c) {
    REQUIRE(gen.size() == start.size());
    for (const p::NeutralMember& m : gen) {
      CHECK(evolab::harness::sameArchitecture(s.seedArchitecture, m.genome, nullptr));
    }
  }

  // Composition and fixation on paths.
  const p::PathValues f0 = {{"a", 1}, {"b", 1}, {"c", 1}};
  const p::PathValues f1 = {{"a", 2}, {"b", 2}, {"c", 1}};
  const p::PathValues m0 = {{"a", 2}, {"b", 2}, {"c", 1}};  // = f1
  const p::PathValues m1 = {{"a", 2}, {"b", 1}, {"c", 1}};  // 1 from each: ties go to f0
  CHECK(p::pathHamming(f0, f1) == 2);
  CHECK(p::pathHamming(f0, {{"a", 1}}) == 2);  // two paths missing
  const p::Composition comp = p::composition({m0, m1, m0}, {f0, f1});
  CHECK(comp.nearest == std::vector<int>{1, 2});
  const p::PathValues s0 = {{"a", 3}, {"b", 1}, {"c", 1}};
  const p::PathValues s1 = {{"a", 1}, {"b", 2}, {"c", 2}};
  const p::Fixation fx = p::fixation({m0, m0}, {s0, s1}, {f0, f1});
  CHECK(fx.sites == 3);
  CHECK(fx.fixed == 3);
  CHECK(fx.polymorphicAtStart == 3);
  CHECK(fx.newlyFixedFoundersShared == 1);  // c: both founders 1
  CHECK(fx.newlyFixedAtSharedValue == 1);
  CHECK(fx.newlyFixedFounderValue == 3);
  CHECK(fx.newlyFixedNovel == 0);
}
