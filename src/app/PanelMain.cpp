// evo-lab-panel: the scoring panel (Paul 2026-12-11; harness/Panel.hpp). Three judges, each
// reported on its own: Kolmogorov (compression), Adami (physical complexity of a population) and
// MODES (knockout complexity). Every assessment appends rows to an append-only CSV scorecard.
// panel/2 (2026-12-11, after QA qa6): MODES by rooms and delta, lower-only; Adami by site group;
// controls (random-layout genomes, neutral runs without selection); persistence by descendants.
//
//   evo-lab-panel stamp
//   evo-lab-panel encode --genome PATH [--bytes FILE] [--sites FILE]
//   evo-lab-panel kolmogorov (--genome PATH ... | --founders SET) [--reference PATH] [--genes PATH]
//   evo-lab-panel adami (--population DIR | --genome PATH ...) [--genes PATH] [--reference PATH]
//                       [--bins N]
//   evo-lab-panel neutral --run DIR --mode world|search-ops --out-run DIR [--seed S]
//                         [--generations G] [--genes PATH]
//   evo-lab-panel history --run DIR [--control DIR ...] [--genes PATH] [--reference PATH]
//                         [--bins N]
//   evo-lab-panel modes --genome PATH [--genes PATH] [--selection-rooms auto|A,B,C]
//                       [--held-out-rooms D,E] [--deltas a,b,...] [--threads T] [--sample N]
//                       [--sample-seed S] [--resume-detail F] [stage-3 options]
//   evo-lab-panel persistence --run DIR [--t 1,2,4] [--id N]
// Common: --out DIR (default panel-out), --scorecard PATH (default <out>/panel-scorecard.csv),
// --source TEXT (the subject's source as the scorecard records it, when the paths do not say).
// Run from the repository root (the default reference and gene list are repository paths).

#include "build_stamp.hpp"
#include "harness/FounderSet.hpp"
#include "harness/GeneCatalog.hpp"
#include "harness/Panel.hpp"
#include "sim/GenomeIO.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace fs = std::filesystem;
namespace p = evolab::panel;
namespace h = evolab::harness;

namespace {

const char* kDefaultReference = "data/genomes/library/stage2-groove1-ind622-d196.json";
const char* kDefaultGenes = "data/search/stage3-genes-zeus.json";
const std::vector<int> kBinSweep = {16, 32, 64, 128};
// m2: zstd's strongest settings are inert at genome sizes (QA qa6 measured 1,725 bytes at levels
// 19 and 22, with and without the long window); m3: bzip2 is not in the conditional minimum.
const char* kCompressorNotes =
    "zstd_note=level22_and_long27_inert_at_genome_size;bzip2_note=c_x_only_not_in_conditional_min;"
    "overhead=one_byte_input_minus_one";

void usage() {
  std::cout <<
      "evo-lab-panel: the scoring panel (Kolmogorov, Adami, MODES; never blended)\n"
      "  stamp                       the build stamp, versions and compressors\n"
      "  encode --genome P [--bytes F] [--sites F]   the canonical encoding (and its sites)\n"
      "  kolmogorov (--genome P ... | --founders SET) [--reference P] [--genes P]\n"
      "                              C(x) and C(x|ref) = C(ref x) - C(ref), min over compressors,\n"
      "                              framing subtracted; C(x) placed between its layout's\n"
      "                              constant and random-value controls\n"
      "  adami (--population DIR | --genome P ...) [--genes P] [--reference P] [--bins N]\n"
      "                              physical complexity by site group, plug-in and Miller-Madow,\n"
      "                              with a random-genome control and the bin sensitivity\n"
      "  neutral --run DIR --mode world|search-ops --out-run DIR [--seed S] [--generations G]\n"
      "                              the run's gen 0 copied without selection (a control run)\n"
      "  history --run DIR [--control DIR ...] [--genes P] [--reference P] [--bins N]\n"
      "                              Kolmogorov, Adami, composition and fixation per generation,\n"
      "                              the run and its controls side by side\n"
      "  modes --genome P [--genes P] [--selection-rooms auto|A,B] [--held-out-rooms C,D]\n"
      "        [--deltas 0,0.001,0.01,0.05,0.1] [--threads T] [--sample N] [--sample-seed S]\n"
      "        [--ticks-repro N] [--child-horizon N] [--feed patch|bag] [--entropy-rate X]\n"
      "        [--patch-distance X] [--patch-radius X] [--terrain-seed S] [--resume-detail F]\n"
      "                              knockouts of the searchable sites in every room; a site is\n"
      "                              informative for an objective if its knockout lowers it in a\n"
      "                              majority of rooms by a mean above delta\n"
      "  persistence --run DIR [--t 1,2,4] [--id N]   descendants present t generations on\n"
      "common: --out DIR (panel-out), --scorecard PATH (<out>/panel-scorecard.csv), --source TEXT\n"
      "defaults: --reference " << kDefaultReference << ", --genes " << kDefaultGenes << "\n";
}

struct Args {
  std::string cmd;
  std::map<std::string, std::vector<std::string>> v;
  bool has(const std::string& k) const { return v.count(k) > 0; }
  std::string get(const std::string& k, const std::string& def = {}) const {
    const auto it = v.find(k);
    return it == v.end() || it->second.empty() ? def : it->second.back();
  }
  const std::vector<std::string>& all(const std::string& k) const {
    static const std::vector<std::string> none;
    const auto it = v.find(k);
    return it == v.end() ? none : it->second;
  }
};

evolab::Genome load(const std::string& path) {
  evolab::Genome g;
  std::string e;
  if (!evolab::loadGenomeFile(path, g, &e)) {
    throw std::runtime_error("cannot load " + path + ": " + e);
  }
  return g;
}

std::vector<std::uint64_t> parseList(const std::string& s) {
  std::vector<std::uint64_t> out;
  std::size_t at = 0;
  while (at < s.size()) {
    const std::size_t c = std::min(s.find(',', at), s.size());
    out.push_back(std::stoull(s.substr(at, c - at)));
    at = c + 1;
  }
  return out;
}

std::vector<double> parseDoubles(const std::string& s) {
  std::vector<double> out;
  std::size_t at = 0;
  while (at < s.size()) {
    const std::size_t c = std::min(s.find(',', at), s.size());
    out.push_back(std::stod(s.substr(at, c - at)));
    at = c + 1;
  }
  return out;
}

// One CSV line's fields (double quotes honoured).
std::vector<std::string> splitFields(const std::string& line) {
  std::vector<std::string> out;
  std::string cur;
  bool quoted = false;
  for (std::size_t i = 0; i < line.size(); ++i) {
    const char c = line[i];
    if (c == '"') {
      if (quoted && i + 1 < line.size() && line[i + 1] == '"') {
        cur.push_back('"');
        ++i;
      } else {
        quoted = !quoted;
      }
    } else if (c == ',' && !quoted) {
      out.push_back(cur);
      cur.clear();
    } else if (c != '\r') {
      cur.push_back(c);
    }
  }
  out.push_back(cur);
  return out;
}

double median(std::vector<double> v) {
  if (v.empty()) {
    return 0.0;
  }
  std::sort(v.begin(), v.end());
  const std::size_t n = v.size();
  return n % 2 ? v[n / 2] : 0.5 * (v[n / 2 - 1] + v[n / 2]);
}
double maxOf(const std::vector<double>& v) {
  return v.empty() ? 0.0 : *std::max_element(v.begin(), v.end());
}

std::string num(double v) { return p::numberText(v); }
// Round-trips a double exactly (scores written for a resume are read back bit for bit).
std::string exact(double v) {
  char buf[40];
  std::snprintf(buf, sizeof buf, "%.17g", v);
  return buf;
}

std::string scorecardPath(const Args& a) {
  const std::string out = a.get("--out", "panel-out");
  return a.get("--scorecard", (fs::path(out) / "panel-scorecard.csv").string());
}

void appendOrThrow(p::Scorecard& card, const std::vector<p::ScoreRow>& rows) {
  std::string e;
  if (!card.append(rows, &e)) {
    throw std::runtime_error(e);
  }
  std::cout << "scorecard: " << rows.size() << " rows appended to " << card.path()
            << " (record " << card.recordId() << ")\n";
}

std::map<std::string, std::string> readState(const std::string& path) {
  std::map<std::string, std::string> out;
  std::ifstream in(path);
  std::string line;
  while (std::getline(in, line)) {
    if (!line.empty() && line.back() == '\r') {
      line.pop_back();
    }
    const std::size_t sp = line.find(' ');
    if (sp != std::string::npos) {
      out[line.substr(0, sp)] = line.substr(sp + 1);
    }
  }
  return out;
}

std::string genName(int g) {
  char name[32];
  std::snprintf(name, sizeof name, "gen-%04d", g);
  return name;
}

// The gene list against `reference`: its searchable paths and the Real ranges (the list's, then
// the reference catalog's draft ranges); a settings note with the list's content hash.
struct GeneContext {
  h::SearchSpace space;
  p::AdamiOptions adami;
  std::string note;
};
GeneContext geneContext(const evolab::Genome& reference, const std::string& genesPath, int bins) {
  GeneContext c;
  std::string e;
  int fromList = 0, fromRef = 0;
  if (!h::loadSearchSpace(genesPath, reference, c.space, &e)) {
    throw std::runtime_error("gene list " + genesPath + ": " + e);
  }
  for (const h::SearchGene& g : c.space.genes) {
    c.adami.searchable.insert(g.path);
    if (g.lo < g.hi) {
      c.adami.ranges[g.path] = {g.lo, g.hi};
      ++fromList;
    }
  }
  evolab::Genome copy = reference;
  for (const h::GeneEntry& g : h::catalogGenes(copy, 3)) {
    if (g.value != nullptr && g.lo < g.hi && !c.adami.ranges.count(g.path)) {
      c.adami.ranges[g.path] = {g.lo, g.hi};
      ++fromRef;
    }
  }
  c.adami.realBins = bins;
  c.note = "genes=" + genesPath + ";genes_file_hash=" + p::fileHash(genesPath) +
           ";searchable=" + std::to_string(c.space.genes.size()) +
           ";ranges_list=" + std::to_string(fromList) +
           ";ranges_reference_catalog=" + std::to_string(fromRef);
  return c;
}

std::vector<std::string> genomeFiles(const std::string& dir) {
  std::vector<std::string> files;
  for (const auto& e : fs::directory_iterator(dir)) {
    if (e.path().extension() == ".json") {
      files.push_back(e.path().string());
    }
  }
  std::sort(files.begin(), files.end());
  return files;
}

// --- Kolmogorov over a set of genomes ------------------------------------------------------

struct KSubject {
  std::string source;
  evolab::Genome genome;
};
struct KRow {
  std::string source, hash;
  p::KolmogorovResult k;     // given the reference
  double condFounders = -1;  // C(x | founders), -1 if not asked
  double cConstant = 0.0;    // C of its layout with every value 0
  double cRandom = 0.0;      // C of its layout with random values (mean of 3)
  double position() const {
    return cRandom > cConstant ? (k.cBytes - cConstant) / (cRandom - cConstant) : 0.0;
  }
};

class KEngine {
 public:
  KEngine(std::vector<std::uint8_t> ref, std::vector<std::uint8_t> founders,
          const p::RangeMap& ranges)
      : ref_(std::move(ref)), founders_(std::move(founders)), ranges_(ranges) {}
  KRow run(const std::string& source, const p::Encoding& e) {
    const std::string hash = p::fnv1aHex(e.bytes.data(), e.bytes.size());
    if (const auto it = cache_.find(hash); it != cache_.end()) {
      KRow r = it->second;
      r.source = source;
      return r;
    }
    KRow r;
    r.source = source;
    r.hash = hash;
    r.k = p::kolmogorov(e.bytes, ref_);
    if (!founders_.empty()) {
      r.condFounders = p::kolmogorov(e.bytes, founders_).condBytes;
    }
    const std::string key = e.layoutKey();
    auto lc = layoutCache_.find(key);
    if (lc == layoutCache_.end()) {
      const double c0 = p::kolmogorov(p::constantValueBytes(e), ref_).cBytes;
      double cr = 0.0;
      for (std::uint64_t s = 1; s <= 3; ++s) {
        cr += p::kolmogorov(p::randomValueBytes(e, ranges_, s), ref_).cBytes / 3.0;
      }
      lc = layoutCache_.emplace(key, std::make_pair(c0, cr)).first;
    }
    r.cConstant = lc->second.first;
    r.cRandom = lc->second.second;
    cache_[hash] = r;
    return r;
  }

 private:
  std::vector<std::uint8_t> ref_, founders_;
  p::RangeMap ranges_;
  std::map<std::string, KRow> cache_;
  std::map<std::string, std::pair<double, double>> layoutCache_;
};

std::string kSettings(const std::string& refPath, const std::string& refHash,
                      const std::string& extra) {
  return "compressors=" + p::compressorSettings() + ";" + kCompressorNotes +
         ";reference=" + refPath + ";reference_file_hash=" + p::fileHash(refPath) +
         ";reference_canonical=" + refHash + ";controls=constant_values+random_values_seeds_1_3"
         ";position=(c-c_constant)/(c_random-c_constant)" + extra;
}

void kolmogorovRows(const std::vector<KRow>& rows, const std::string& settings,
                    const std::string& refHash, const std::string& detail,
                    std::vector<p::ScoreRow>& out) {
  for (const KRow& r : rows) {
    const auto add = [&](const std::string& metric, double v) {
      out.push_back({"genome", r.hash, r.source, 1, "kolmogorov", metric, num(v), settings,
                     refHash, detail});
    };
    add("heritable_bytes", static_cast<double>(r.k.xBytes));
    add("c_bytes", r.k.cBytes);
    add("c_bits_per_byte", r.k.cBitsPerByte());
    add("c_cond_bytes", r.k.condBytes);
    add("c_cond_bits_per_byte", r.k.condBitsPerByte());
    if (r.condFounders >= 0) {
      add("c_cond_founders_bytes", r.condFounders);
    }
    add("c_control_constant_bytes", r.cConstant);
    add("c_control_random_bytes", r.cRandom);
    add("c_position_constant0_random1", r.position());
  }
}

void writeKDetail(const std::string& path, const std::vector<KRow>& rows) {
  std::ofstream d(path, std::ios::trunc);
  d << "subject_source,subject_hash,compressor,conditional,empty_size,overhead,c_x,c_ref,c_ref_x,"
       "c_cond\n";
  std::set<std::string> seen;
  for (const KRow& r : rows) {
    if (!seen.insert(r.hash + r.source).second) {
      continue;
    }
    for (const p::CompressorResult& c : r.k.per) {
      d << p::csvField(r.source) << ',' << r.hash << ',' << c.name << ','
        << (c.conditional ? 1 : 0) << ',' << c.emptySize << ',' << c.overhead << ','
        << num(c.cx) << ',' << num(c.cy) << ',' << num(c.cyx) << ',' << num(c.cond()) << '\n';
    }
  }
}

// --- Adami ---------------------------------------------------------------------------------

void writeADetail(const std::string& path, const p::AdamiResult& a) {
  std::ofstream d(path, std::ios::trunc);
  d << "path,group,class,n,hmax_bits,h_raw_bits,h_mm_bits,c_raw_bits,c_mm_bits,observed,"
       "binning\n";
  for (const p::AdamiSite& s : a.sites) {
    d << p::csvField(s.path) << ',' << p::siteGroupName(s.group) << ','
      << p::siteClassName(s.cls) << ',' << s.n << ',' << (s.finite ? num(s.hmax) : "na") << ','
      << num(s.hRaw) << ',' << num(s.hMM) << ','
      << (s.finite ? num(s.hmax - s.hRaw) : "na") << ','
      << (s.finite ? num(s.hmax - s.hMM) : "na") << ',' << s.observed << ',' << s.binning
      << '\n';
  }
  if (!a.exclusions.empty()) {
    d << "# excluded from (b) and (c):";
    for (const std::string& x : a.exclusions) {
      d << ' ' << x << ';';
    }
    d << '\n';
  }
}

std::string adamiSettings(const GeneContext& gc, const p::AdamiResult& r,
                          const std::string& extra) {
  return "alignment=a_by_path+bc_layout_majority;excluded_bc=" + std::to_string(r.excluded) +
         ";entropy=plugin+miller_madow;real_bins=" + std::to_string(gc.adami.realBins) +
         ";bins_rule=N_over_m_ge_5_at_N80;alphabets=" + p::alphabetsText() + ";" + gc.note + extra;
}

// The bin sensitivity: (a)'s Real sites' C_phys (Miller-Madow) at each bin count.
std::vector<double> binSensitivity(const std::vector<p::Encoding>& enc,
                                   const std::vector<std::string>& names, p::AdamiOptions o) {
  std::vector<double> out;
  // Only (a) matters here: drop the aligned part's work by keeping it (cheap enough at N = 80).
  for (const int b : kBinSweep) {
    o.realBins = b;
    out.push_back(p::adami(enc, names, o).searchableReal.cMM);
  }
  return out;
}

void adamiRows(const p::AdamiResult& a, const std::vector<double>& sens, const std::string& popHash,
               const std::string& source, const std::string& judge, const std::string& settings,
               const std::string& detail, std::vector<p::ScoreRow>& out) {
  const auto add = [&](const std::string& metric, double v) {
    out.push_back({"population", popHash, source, a.members, judge, metric, num(v), settings, "",
                   detail});
  };
  add("members", a.members);
  add("members_aligned_bc", a.aligned);
  add("members_excluded_bc", a.excluded);
  add("a_sites", a.searchable.sites);
  add("a_missing", a.searchableMissing);
  add("a_hmax_bits", a.searchable.hmax);
  add("a_c_phys_bits_raw", a.searchable.cRaw);
  add("a_c_phys_bits_mm", a.searchable.cMM);
  add("a_varying_sites", a.searchable.varying);
  add("a_real_sites", a.searchableReal.sites);
  add("a_real_c_phys_bits_mm", a.searchableReal.cMM);
  for (std::size_t i = 0; i < sens.size() && i < kBinSweep.size(); ++i) {
    add("a_real_c_phys_bits_mm_bins" + std::to_string(kBinSweep[i]), sens[i]);
  }
  add("b_sites_finite", a.heritable.sites);
  add("b_hmax_bits", a.heritable.hmax);
  add("b_c_phys_bits_raw", a.heritable.cRaw);
  add("b_c_phys_bits_mm", a.heritable.cMM);
  add("b_varying_sites", a.heritable.varying);
  add("b_unbounded_sites", a.heritableUnbounded.sites);
  add("b_unbounded_h_bits_mm", a.heritableUnbounded.hMM);
  add("b_unbounded_varying_sites", a.heritableUnbounded.varying);
  add("c_fixed_sites", a.fixed.sites);
  add("c_fixed_varying_sites", a.fixed.varying);
}

p::AdamiResult adamiOf(const std::vector<KSubject>& members, const p::AdamiOptions& o,
                       std::vector<p::Encoding>& enc, std::vector<std::string>& names,
                       std::vector<std::string>& hashes) {
  for (const KSubject& m : members) {
    enc.push_back(p::encodeGenome(m.genome));
    names.push_back(m.source);
    hashes.push_back(p::fnv1aHex(enc.back().bytes.data(), enc.back().bytes.size()));
  }
  return p::adami(enc, names, o);
}

// The random-genome control population: `n` genomes of `layout` with random values.
std::vector<p::Encoding> randomPopulation(const p::Encoding& layout, const p::RangeMap& ranges,
                                          int n, std::uint64_t seed) {
  std::vector<p::Encoding> out;
  for (int i = 0; i < n; ++i) {
    out.push_back(p::withBytes(layout, p::randomValueBytes(layout, ranges, seed * 1000003ULL + i)));
  }
  return out;
}

// --- Commands ------------------------------------------------------------------------------

int cmdStamp() {
  for (const auto& [k, v] : p::buildStamp()) {
    std::cout << k << ' ' << v << '\n';
  }
  std::cout << "panel_version " << p::kPanelVersion << "\nencoding_version "
            << p::kEncodingVersion << "\nalphabets " << p::alphabetsText() << "\ncompressors "
            << p::compressorSettings() << '\n';
  if (fs::exists(p::kEncodingPinGenome)) {
    std::cout << "encoding_fingerprint " << p::encodingFingerprint(load(p::kEncodingPinGenome))
              << " (" << p::kEncodingPinGenome << "; pinned " << p::kEncodingPinFingerprint
              << ")\n";
  }
  return 0;
}

int cmdEncode(const Args& a) {
  const evolab::Genome g = load(a.get("--genome"));
  const p::Encoding e = p::encodeGenome(g);
  std::cout << "bytes " << e.bytes.size() << "\nsites " << e.sites.size() << "\nhash "
            << p::fnv1aHex(e.bytes.data(), e.bytes.size()) << "\nfingerprint "
            << p::encodingFingerprint(g) << " (" << p::kEncodingVersion << ")\njson_hash ";
  const std::string json = evolab::genomeToJson(g);
  std::cout << p::textHash(json) << " (SeedSearch's seed_genome hash)\n";
  std::map<std::string, int> byClass;
  for (const p::Site& s : e.sites) {
    ++byClass[p::siteClassName(s.cls)];
  }
  for (const auto& [k, n] : byClass) {
    std::cout << "  " << k << ' ' << n << '\n';
  }
  if (a.has("--bytes")) {
    std::ofstream o(a.get("--bytes"), std::ios::binary | std::ios::trunc);
    o.write(reinterpret_cast<const char*>(e.bytes.data()),
            static_cast<std::streamsize>(e.bytes.size()));
  }
  if (a.has("--sites")) {
    std::ofstream o(a.get("--sites"), std::ios::trunc);
    o << "site,offset,class,bytes,path,value\n";
    for (std::size_t i = 0; i < e.sites.size(); ++i) {
      const p::Site& s = e.sites[i];
      o << i << ',' << s.offset << ',' << p::siteClassName(s.cls) << ','
        << p::siteClassBytes(s.cls) << ',' << p::csvField(s.path) << ','
        << (s.cls == p::SiteClass::Real ? num(e.realValue(i)) : std::to_string(e.rawSymbol(i)))
        << '\n';
    }
  }
  return 0;
}

int cmdKolmogorov(const Args& a) {
  const std::string refPath = a.get("--reference", kDefaultReference);
  const std::string genesPath = a.get("--genes", kDefaultGenes);
  const evolab::Genome ref = load(refPath);
  const std::vector<std::uint8_t> refBytes = p::canonicalBytes(ref);
  const std::string refHash = p::fnv1aHex(refBytes.data(), refBytes.size());
  const GeneContext gc = geneContext(ref, genesPath, 16);
  std::vector<KSubject> subjects;
  std::string inputs;
  if (a.has("--founders")) {
    h::FounderSet set;
    std::string e;
    if (!h::loadFounderSetFile(a.get("--founders"), set, &e)) {
      throw std::runtime_error(e);
    }
    inputs += ";founders=" + a.get("--founders") + ";founders_file_hash=" +
              p::fileHash(a.get("--founders"));
    for (std::size_t i = 0; i < set.members.size(); ++i) {
      subjects.push_back({set.memberPaths[i], set.members[i]});
    }
  }
  for (const std::string& path : a.all("--genome")) {
    subjects.push_back({path, load(path)});
    inputs += ";input=" + path + ":" + p::fileHash(path);
  }
  if (subjects.empty()) {
    throw std::runtime_error("kolmogorov: give --genome or --founders");
  }
  p::Scorecard card(scorecardPath(a));
  KEngine engine(refBytes, {}, gc.adami.ranges);
  std::vector<KRow> rows;
  for (const KSubject& s : subjects) {
    rows.push_back(engine.run(s.source, p::encodeGenome(s.genome)));
  }
  const std::string detail = card.detailPath("kolmogorov");
  std::vector<p::ScoreRow> out;
  kolmogorovRows(rows, kSettings(refPath, refHash, ";" + gc.note + inputs), refHash, detail, out);
  std::printf("reference %s (%s, %zu heritable bytes); compressors %s\n", refPath.c_str(),
              refHash.c_str(), refBytes.size(), p::compressorSettings().c_str());
  std::printf("%-44s %6s %7s %6s %9s %7s %7s %6s  best(C/cond)\n", "genome", "bytes", "C", "b/B",
              "C(x|ref)", "C(0)", "C(rnd)", "pos");
  for (const KRow& r : rows) {
    std::printf("%-44s %6zu %7.0f %6.3f %9.0f %7.0f %7.0f %6.3f  %s/%s\n",
                fs::path(r.source).filename().string().c_str(), r.k.xBytes, r.k.cBytes,
                r.k.cBitsPerByte(), r.k.condBytes, r.cConstant, r.cRandom, r.position(),
                r.k.cBest.c_str(), r.k.condBest.c_str());
  }
  fs::create_directories(fs::path(detail).parent_path());
  writeKDetail(detail, rows);
  appendOrThrow(card, out);
  return 0;
}

int cmdAdami(const Args& a) {
  const std::string refPath = a.get("--reference", kDefaultReference);
  const std::string genesPath = a.get("--genes", kDefaultGenes);
  const evolab::Genome ref = load(refPath);
  const GeneContext gc = geneContext(ref, genesPath, std::stoi(a.get("--bins", "16")));
  std::vector<KSubject> members;
  std::string source = a.get("--source");
  if (a.has("--population")) {
    for (const std::string& f : genomeFiles(a.get("--population"))) {
      members.push_back({f, load(f)});
    }
    if (source.empty()) {
      source = a.get("--population");
    }
  }
  for (const std::string& path : a.all("--genome")) {
    members.push_back({path, load(path)});
  }
  if (members.empty()) {
    throw std::runtime_error("adami: give --population or --genome");
  }
  std::vector<p::Encoding> enc;
  std::vector<std::string> names, hashes;
  const p::AdamiResult r = adamiOf(members, gc.adami, enc, names, hashes);
  const std::vector<double> sens = binSensitivity(enc, names, gc.adami);
  const std::vector<p::Encoding> rnd =
      randomPopulation(enc.front(), gc.adami.ranges, static_cast<int>(enc.size()), 1);
  const p::AdamiResult rr = p::adami(rnd, {}, gc.adami);
  const std::vector<double> rsens = binSensitivity(rnd, {}, gc.adami);
  p::Scorecard card(scorecardPath(a));
  const std::string detail = card.detailPath("adami");
  fs::create_directories(fs::path(detail).parent_path());
  writeADetail(detail, r);
  std::vector<p::ScoreRow> out;
  const std::string settings = adamiSettings(gc, r, "");
  adamiRows(r, sens, p::populationHash(hashes), source.empty() ? "genomes" : source, "adami",
            settings, detail, out);
  adamiRows(rr, rsens, "random-layout-of-" + hashes.front(), "control:random_values", "control",
            settings + ";control=random_values_same_layout_seed_1", "", out);
  std::printf("members %d (aligned for (b),(c) %d, excluded %d)\n", r.members, r.aligned,
              r.excluded);
  std::printf("  (a) searchable %d sites: C_phys raw %.1f, MM %.1f bits (Hmax %.1f); reals MM at "
              "16/32/64/128 bins %.1f %.1f %.1f %.1f\n",
              r.searchable.sites, r.searchable.cRaw, r.searchable.cMM, r.searchable.hmax,
              sens[0], sens[1], sens[2], sens[3]);
  std::printf("  (b) heritable %d finite sites: C_phys raw %.1f, MM %.1f bits (Hmax %.1f); %d "
              "unbounded sites, H %.2f bits\n",
              r.heritable.sites, r.heritable.cRaw, r.heritable.cMM, r.heritable.hmax,
              r.heritableUnbounded.sites, r.heritableUnbounded.hMM);
  std::printf("  (c) fixed %d sites (%d vary)\n", r.fixed.sites, r.fixed.varying);
  std::printf("  control (random values, same layout, %d genomes): (a) MM %.1f bits, (b) MM %.1f\n",
              rr.members, rr.searchable.cMM, rr.heritable.cMM);
  for (const std::string& x : r.exclusions) {
    std::printf("  excluded %s\n", x.c_str());
  }
  appendOrThrow(card, out);
  return 0;
}

// The founders of a search run: gen 0's first 1 + k individuals (the seed, then the k seed-pool
// members, D214), labelled "seed" and the pool files' names.
struct Founders {
  std::vector<std::string> labels;
  std::vector<evolab::Genome> genomes;
  std::string note;
};
Founders runFounders(const std::string& run) {
  Founders f;
  const std::string gen0 = (fs::path(run) / "gen-0000").string();
  const auto state = readState(gen0 + "/state.txt");
  std::vector<std::string> pool;
  if (const auto it = state.find("seed_pool"); it != state.end()) {
    std::istringstream in(it->second);
    int k = 0;
    in >> k;
    for (int i = 0; i < k; ++i) {
      std::string path, hash;
      in >> path >> hash;
      pool.push_back(fs::path(path).stem().string());
    }
  }
  f.labels.push_back("seed");
  for (const std::string& s : pool) {
    f.labels.push_back(s);
  }
  for (std::size_t i = 0; i < f.labels.size(); ++i) {
    const std::string file =
        gen0 + "/population/ind-" + std::to_string(i + 1) + ".json";
    f.genomes.push_back(load(file));
  }
  f.note = "founders=gen-0000_ids_1.." + std::to_string(f.labels.size()) + "_(seed+seed_pool)";
  return f;
}

int cmdNeutral(const Args& a) {
  const std::string run = a.get("--run");
  const std::string outRun = a.get("--out-run");
  if (run.empty() || outRun.empty()) {
    throw std::runtime_error("neutral: give --run DIR and --out-run DIR");
  }
  if (fs::exists(fs::path(outRun) / "gen-0000")) {
    throw std::runtime_error("neutral: " + outRun + " already holds a run (refused)");
  }
  const std::string modeText = a.get("--mode", "world");
  p::NeutralOptions o;
  o.mode = modeText == "search-ops" ? p::NeutralMode::SearchOps : p::NeutralMode::WorldCopy;
  if (modeText != "world" && modeText != "search-ops") {
    throw std::runtime_error("neutral: --mode world|search-ops");
  }
  o.seed = std::stoull(a.get("--seed", "1"));
  const std::string gen0 = (fs::path(run) / "gen-0000").string();
  const auto state = readState(gen0 + "/state.txt");
  int last = 0;
  while (fs::is_directory(fs::path(run) / genName(last + 1) / "population")) {
    ++last;
  }
  o.generations = std::stoi(a.get("--generations", std::to_string(last)));
  o.entropyRate = state.count("entropy_rates")
                      ? std::stof(state.at("entropy_rates").substr(
                            0, state.at("entropy_rates").find(',')))
                      : 0.03f;
  // gen 0 as the run wrote it, in id order (population.csv gives the ids; the files the genomes).
  std::vector<p::NeutralMember> start;
  {
    int lastGen = -1;
    std::string e;
    const std::vector<p::LineageRow> rows = p::readLineage(run, lastGen, &e);
    for (const p::LineageRow& r : rows) {
      if (r.gen != 0) {
        continue;
      }
      p::NeutralMember m;
      m.id = r.id;
      m.born = 0;
      m.genome = load(gen0 + "/population/ind-" + std::to_string(r.id) + ".json");
      start.push_back(std::move(m));
    }
    std::sort(start.begin(), start.end(),
              [](const p::NeutralMember& x, const p::NeutralMember& y) { return x.id < y.id; });
  }
  if (start.empty()) {
    throw std::runtime_error("neutral: no gen-0000 population in " + run);
  }
  const std::string genesPath = a.get("--genes", kDefaultGenes);
  std::string extra;
  if (o.mode == p::NeutralMode::SearchOps) {
    const evolab::Genome& seed = start.front().genome;  // id 1, the search's seed
    std::string e;
    if (!h::loadSearchSpace(genesPath, seed, o.space, &e)) {
      throw std::runtime_error(e);
    }
    o.seedArchitecture = h::architectureText(seed);
    const auto getD = [&](const char* k, double def) {
      return state.count(k) ? std::stod(state.at(k)) : def;
    };
    o.nsga.etaCrossover = getD("eta_c", 15.0);
    o.nsga.etaMutation = getD("eta_m", 20.0);
    o.nsga.crossoverProbability = getD("p_cross", 0.9);
    o.nsga.mutationProbability = getD("p_mut", -1.0);
    const std::string seedJson = p::textHash(evolab::genomeToJson(seed));
    extra = ";seed_json_hash=" + seedJson + ";run_seed_genome=" +
            (state.count("seed_genome") ? state.at("seed_genome") : std::string("?")) +
            ";eta_c=" + num(o.nsga.etaCrossover) + ";eta_m=" + num(o.nsga.etaMutation) +
            ";p_cross=" + num(o.nsga.crossoverProbability) +
            ";p_mut=" + num(o.nsga.mutationProbability) + ";genes=" + genesPath +
            ";genes_file_hash=" + p::fileHash(genesPath);
    std::cout << "search-ops control: seed (gen 0 id 1) json hash " << seedJson
              << ", the run's seed_genome " << (state.count("seed_genome") ? state.at("seed_genome") : "?")
              << "\n";
  }
  std::cout << "neutral " << p::neutralModeName(o.mode) << ": " << start.size()
            << " genomes from " << gen0 << ", " << o.generations << " generations, seed "
            << o.seed << (o.mode == p::NeutralMode::WorldCopy
                              ? ", entropy rate " + num(o.entropyRate)
                              : std::string())
            << std::endl;
  const auto gens = p::neutralRun(start, o);
  for (std::size_t g = 0; g < gens.size(); ++g) {
    const fs::path dir = fs::path(outRun) / genName(static_cast<int>(g));
    fs::create_directories(dir / "population");
    std::ofstream csv(dir / "population.csv", std::ios::trunc);
    csv << "gen,id,parent_a,parent_b,born\n";
    for (const p::NeutralMember& m : gens[g]) {
      csv << g << ',' << m.id << ',' << m.parentA << ',' << m.parentB << ',' << m.born << '\n';
      if (!evolab::saveGenomeFile((dir / "population" / ("ind-" + std::to_string(m.id) + ".json"))
                                      .string(),
                                  m.genome, "panel neutral control")) {
        throw std::runtime_error("cannot write a genome under " + dir.string());
      }
    }
  }
  std::ofstream st(fs::path(outRun) / "control.txt", std::ios::trunc);
  st << "control " << p::neutralModeName(o.mode) << "\nsource_run " << run << "\nseed " << o.seed
     << "\ngenerations " << o.generations << "\npopulation " << start.size()
     << "\nentropy_rate " << num(o.entropyRate) << "\nsettings " << extra.substr(extra.empty() ? 0 : 1)
     << "\npanel_version " << p::kPanelVersion << '\n';
  for (const auto& [k, v] : p::buildStamp()) {
    st << k << ' ' << v << '\n';
  }
  std::cout << "wrote " << gens.size() << " generations to " << outRun << '\n';
  return 0;
}

int cmdHistory(const Args& a) {
  const std::string run = a.get("--run");
  if (run.empty()) {
    throw std::runtime_error("history: give --run DIR");
  }
  const std::string refPath = a.get("--reference", kDefaultReference);
  const std::string genesPath = a.get("--genes", kDefaultGenes);
  const evolab::Genome ref = load(refPath);
  const std::vector<std::uint8_t> refBytes = p::canonicalBytes(ref);
  const std::string refHash = p::fnv1aHex(refBytes.data(), refBytes.size());
  GeneContext gc = geneContext(ref, genesPath, std::stoi(a.get("--bins", "16")));
  const Founders founders = runFounders(run);
  std::vector<std::uint8_t> founderBytes;
  std::vector<p::PathValues> founderValues;
  for (const evolab::Genome& f : founders.genomes) {
    const p::Encoding e = p::encodeGenome(f);
    founderBytes.insert(founderBytes.end(), e.bytes.begin(), e.bytes.end());
    founderValues.push_back(p::searchableValues(e, gc.adami.searchable));
  }

  // Every series: the run, then each control. Load everything first (fixed real ranges).
  struct Series {
    std::string name, dir;
    std::vector<std::vector<KSubject>> gens;
    std::vector<std::vector<p::Encoding>> enc;
  };
  std::vector<Series> series;
  std::vector<std::string> dirs = {run};
  for (const std::string& c : a.all("--control")) {
    dirs.push_back(c);
  }
  std::string inputs;
  for (const std::string& d : dirs) {
    Series s;
    s.dir = d;
    s.name = fs::path(d).filename().string();
    if (fs::exists(fs::path(d) / "control.txt")) {
      const auto ct = readState((fs::path(d) / "control.txt").string());
      s.name = "control:" + (ct.count("control") ? ct.at("control") : s.name);
    }
    for (int g = 0;; ++g) {
      const fs::path dir = fs::path(d) / genName(g) / "population";
      if (!fs::is_directory(dir)) {
        break;
      }
      std::vector<KSubject> members;
      std::vector<p::Encoding> enc;
      std::string joined;
      for (const std::string& f : genomeFiles(dir.string())) {
        members.push_back({s.name + "/" + genName(g) + "/" + fs::path(f).stem().string(), load(f)});
        enc.push_back(p::encodeGenome(members.back().genome));
        joined += p::fileHash(f);
      }
      inputs += ";" + s.name + "/" + genName(g) + "=" + p::textHash(joined);
      s.gens.push_back(std::move(members));
      s.enc.push_back(std::move(enc));
    }
    std::cout << "series " << s.name << ": " << s.gens.size() << " generations from " << d << '\n';
    series.push_back(std::move(s));
  }
  // Real sites with no list or catalog range: the union over every population read, fixed for
  // every generation and series (QA qa6 M3: no bin edges moving between generations).
  int unionRanges = 0;
  {
    std::map<std::string, std::pair<float, float>> u;
    for (const Series& s : series) {
      for (const auto& gen : s.enc) {
        for (const p::Encoding& e : gen) {
          for (std::size_t i = 0; i < e.sites.size(); ++i) {
            if (e.sites[i].cls != p::SiteClass::Real || gc.adami.ranges.count(e.sites[i].path)) {
              continue;
            }
            const float x = e.realValue(i);
            auto [it, fresh] = u.emplace(e.sites[i].path, std::make_pair(x, x));
            if (!fresh) {
              it->second.first = std::min(it->second.first, x);
              it->second.second = std::max(it->second.second, x);
            }
          }
        }
      }
    }
    for (const auto& [path, r] : u) {
      if (r.first < r.second) {
        gc.adami.ranges[path] = r;
        ++unionRanges;
      }
    }
  }
  const std::string unionNote = ";ranges_union_of_populations=" + std::to_string(unionRanges);

  p::Scorecard card(scorecardPath(a));
  const std::string ks = kSettings(refPath, refHash,
                                   ";" + gc.note + ";founders_reference=" + founders.note + inputs);
  KEngine engine(refBytes, founderBytes, gc.adami.ranges);
  std::vector<p::ScoreRow> out;
  std::vector<KRow> allK;
  const std::string historyPath = card.detailPath("history");
  fs::create_directories(fs::path(historyPath).parent_path());
  std::ofstream hist(historyPath, std::ios::trunc);
  hist << "series,generation,members,unique_genomes,k_c_median,k_c_max,k_position_median,"
          "k_cond_seed_median,k_cond_seed_max,k_cond_founders_median,adami_aligned_bc,"
          "adami_excluded_bc,a_sites,a_missing,a_c_phys_raw,a_c_phys_mm,a_hmax,a_varying,"
          "a_real_mm_b16,a_real_mm_b32,a_real_mm_b64,a_real_mm_b128,b_sites,b_c_phys_raw,"
          "b_c_phys_mm,b_hmax,b_varying,b_unbounded_sites,b_unbounded_h_mm,b_unbounded_varying,"
          "c_sites,c_varying";
  for (const std::string& l : founders.labels) {
    hist << ",near_" << l;
  }
  hist << ",nearest_distance_median,fix_sites,fixed,newly_fixed,newly_fixed_founders_shared,"
          "newly_fixed_at_shared_value,newly_fixed_founder_value,newly_fixed_novel\n";

  const auto emit = [&](const std::string& sname, int g, const std::vector<KSubject>& members,
                        const std::vector<p::Encoding>& enc, const std::vector<p::Encoding>& start,
                        bool withK) {
    std::vector<std::string> names, hashes;
    for (std::size_t i = 0; i < enc.size(); ++i) {
      names.push_back(i < members.size() ? members[i].source : "random-" + std::to_string(i));
      hashes.push_back(p::fnv1aHex(enc[i].bytes.data(), enc[i].bytes.size()));
    }
    const std::set<std::string> uniq(hashes.begin(), hashes.end());
    std::vector<double> c, cond, condF, pos;
    if (withK) {
      for (std::size_t i = 0; i < enc.size(); ++i) {
        KRow r = engine.run(names[i], enc[i]);
        c.push_back(r.k.cBytes);
        cond.push_back(r.k.condBytes);
        condF.push_back(r.condFounders);
        pos.push_back(r.position());
        allK.push_back(std::move(r));
      }
    }
    const p::AdamiResult ar = p::adami(enc, names, gc.adami);
    const std::vector<double> sens = binSensitivity(enc, names, gc.adami);
    std::vector<p::PathValues> pv, pv0;
    for (const p::Encoding& e : enc) {
      pv.push_back(p::searchableValues(e, gc.adami.searchable));
    }
    for (const p::Encoding& e : start) {
      pv0.push_back(p::searchableValues(e, gc.adami.searchable));
    }
    const p::Composition comp = p::composition(pv, founderValues);
    const p::Fixation fix = p::fixation(pv, pv0, founderValues);
    const std::string popHash = p::populationHash(hashes);
    const std::string source = sname + "/" + genName(g);
    const std::string adetail = card.detailPath("adami_" + sname.substr(sname.find(':') + 1) + "_" +
                                                genName(g));
    writeADetail(adetail, ar);
    const std::string asettings = adamiSettings(gc, ar, unionNote);
    adamiRows(ar, sens, popHash, source, "adami", asettings, adetail, out);
    const auto pop = [&](const std::string& judge, const std::string& metric, double v,
                         const std::string& settings) {
      out.push_back({"population", popHash, source, static_cast<int>(enc.size()), judge, metric,
                     num(v), settings, judge == "kolmogorov" ? refHash : "", historyPath});
    };
    if (withK) {
      pop("kolmogorov", "c_bytes_median", median(c), ks);
      pop("kolmogorov", "c_bytes_max", maxOf(c), ks);
      pop("kolmogorov", "c_position_median", median(pos), ks);
      pop("kolmogorov", "c_cond_seed_bytes_median", median(cond), ks);
      pop("kolmogorov", "c_cond_seed_bytes_max", maxOf(cond), ks);
      pop("kolmogorov", "c_cond_founders_bytes_median", median(condF), ks);
    }
    const std::string hsettings = "distance=hamming_on_searchable_paths;" + founders.note + ";" +
                                  gc.note + ";start=" + sname + "/gen-0000";
    pop("history", "unique_genomes", static_cast<double>(uniq.size()), hsettings);
    for (std::size_t f = 0; f < founders.labels.size(); ++f) {
      pop("history", "nearest_founder_share_" + founders.labels[f],
          enc.empty() ? 0.0 : static_cast<double>(comp.nearest[f]) / enc.size(), hsettings);
    }
    pop("history", "nearest_founder_distance_median", median(comp.distance), hsettings);
    pop("history", "fixed_sites", fix.fixed, hsettings);
    pop("history", "newly_fixed_sites", fix.polymorphicAtStart, hsettings);
    pop("history", "newly_fixed_founders_shared", fix.newlyFixedFoundersShared, hsettings);
    pop("history", "newly_fixed_at_shared_value", fix.newlyFixedAtSharedValue, hsettings);
    pop("history", "newly_fixed_founder_value", fix.newlyFixedFounderValue, hsettings);
    pop("history", "newly_fixed_novel_value", fix.newlyFixedNovel, hsettings);
    hist << p::csvField(sname) << ',' << g << ',' << enc.size() << ',' << uniq.size() << ','
         << (withK ? num(median(c)) : "") << ',' << (withK ? num(maxOf(c)) : "") << ','
         << (withK ? num(median(pos)) : "") << ',' << (withK ? num(median(cond)) : "") << ','
         << (withK ? num(maxOf(cond)) : "") << ',' << (withK ? num(median(condF)) : "") << ','
         << ar.aligned << ',' << ar.excluded << ',' << ar.searchable.sites << ','
         << ar.searchableMissing << ',' << num(ar.searchable.cRaw) << ','
         << num(ar.searchable.cMM) << ',' << num(ar.searchable.hmax) << ','
         << ar.searchable.varying;
    for (const double v : sens) {
      hist << ',' << num(v);
    }
    hist << ',' << ar.heritable.sites << ',' << num(ar.heritable.cRaw) << ','
         << num(ar.heritable.cMM) << ',' << num(ar.heritable.hmax) << ','
         << ar.heritable.varying << ',' << ar.heritableUnbounded.sites << ','
         << num(ar.heritableUnbounded.hMM) << ',' << ar.heritableUnbounded.varying << ','
         << ar.fixed.sites << ',' << ar.fixed.varying;
    for (const int n : comp.nearest) {
      hist << ',' << n;
    }
    hist << ',' << num(median(comp.distance)) << ',' << fix.sites << ',' << fix.fixed << ','
         << fix.polymorphicAtStart << ',' << fix.newlyFixedFoundersShared << ','
         << fix.newlyFixedAtSharedValue << ',' << fix.newlyFixedFounderValue << ','
         << fix.newlyFixedNovel << '\n';
    hist.flush();
    std::printf("%-22s %3d n%3zu u%3zu | K med %6.0f pos %5.3f c|seed %6.0f c|fnd %6.0f | (a) MM "
                "%7.1f b16..128 %6.1f %6.1f %6.1f %6.1f | (b) MM %7.1f exc %2d | fixed %3d new %3d "
                "shared %3d novel %2d\n",
                sname.c_str(), g, enc.size(), uniq.size(), withK ? median(c) : 0.0,
                withK ? median(pos) : 0.0, withK ? median(cond) : 0.0,
                withK ? median(condF) : 0.0, ar.searchable.cMM, sens[0], sens[1], sens[2],
                sens[3], ar.heritable.cMM, ar.excluded, fix.fixed, fix.polymorphicAtStart,
                fix.newlyFixedFoundersShared, fix.newlyFixedNovel);
    std::fflush(stdout);
  };

  for (const Series& s : series) {
    for (std::size_t g = 0; g < s.gens.size(); ++g) {
      emit(s.name, static_cast<int>(g), s.gens[g], s.enc[g], s.enc.front(), true);
    }
  }
  // The random-genome control: N genomes of the seed's layout with uniformly random values.
  {
    const p::Encoding layout = p::encodeGenome(founders.genomes.front());
    const int n = series.front().enc.empty() ? 80 : static_cast<int>(series.front().enc.front().size());
    const std::vector<p::Encoding> rnd = randomPopulation(layout, gc.adami.ranges, n, 1);
    emit("control:random-values", 0, {}, rnd, rnd, true);
  }
  writeKDetail(card.detailPath("kolmogorov"), allK);
  std::cout << "history table: " << historyPath << '\n';
  appendOrThrow(card, out);
  return 0;
}

// --- MODES ---------------------------------------------------------------------------------

std::string roomsText(const std::vector<p::ModesRoomSpec>& rooms) {
  std::string s;
  for (const p::ModesRoomSpec& r : rooms) {
    s += (s.empty() ? "" : "+") + std::to_string(r.room) + ":" + r.role;
  }
  return s;
}

std::string deltaName(double d) {
  std::string s = num(d);
  for (char& c : s) {
    if (c == '.') {
      c = 'p';
    }
  }
  return s;
}

int cmdModes(const Args& a) {
  const std::string genomePath = a.get("--genome");
  const std::string genesPath = a.get("--genes", kDefaultGenes);
  const evolab::Genome g = load(genomePath);
  h::SearchSpace space;
  std::string e;
  if (!h::loadSearchSpace(genesPath, g, space, &e)) {
    throw std::runtime_error(e);
  }
  p::ModesOptions o;
  o.params.stage = 3;
  o.params.reproFeed = a.get("--feed", "patch") == "bag" ? h::ReproFeed::Bag : h::ReproFeed::Patch;
  o.params.reproTicks = std::stoull(a.get("--ticks-repro", "24000"));
  o.params.childHorizonTicks = std::stoull(a.get("--child-horizon", "5400"));
  o.params.entropyRates = {std::stof(a.get("--entropy-rate", "0.03"))};
  o.params.patch.distance = std::stof(a.get("--patch-distance", "4"));
  o.params.patch.radius = std::stof(a.get("--patch-radius", "1.2"));
  o.params.terrainSeed = std::stoull(a.get("--terrain-seed", "42"));
  o.threads = std::stoi(a.get("--threads", "2"));
  o.sample = std::stoi(a.get("--sample", "0"));
  o.sampleSeed = std::stoull(a.get("--sample-seed", "1"));
  if (a.has("--deltas")) {
    o.deltas = parseDoubles(a.get("--deltas"));
  }
  o.log = [](const std::string& s) { std::cout << s << std::endl; };

  // The rooms: the genome's selection rooms (its generation's state.txt room_seeds, the genome
  // checked to be in that generation's evaluated.csv), then the held-out rooms.
  const fs::path genomeFile = fs::absolute(genomePath);
  const fs::path genDir = genomeFile.parent_path().parent_path();
  const std::string stateTxt = (genDir / "state.txt").string();
  std::string selectionNote = "given";
  const std::string sel = a.get("--selection-rooms", "auto");
  if (sel == "auto") {
    const auto state = readState(stateTxt);
    if (!state.count("room_seeds")) {
      throw std::runtime_error("modes: --selection-rooms auto needs the genome inside a search's "
                               "gen-*/population/ (no room_seeds in " + stateTxt + ")");
    }
    const std::string stem = genomeFile.stem().string();
    const std::string id = stem.rfind("ind-", 0) == 0 ? stem.substr(4) : stem;
    bool found = false;
    {
      std::ifstream ev(genDir / "evaluated.csv");
      std::string line;
      std::getline(ev, line);
      while (std::getline(ev, line)) {
        const std::vector<std::string> f = splitFields(line);
        if (f.size() > 1 && f[1] == id) {
          found = true;
          break;
        }
      }
    }
    if (!found) {
      throw std::runtime_error("modes: id " + id + " is not in " +
                               (genDir / "evaluated.csv").string());
    }
    for (const std::uint64_t r : parseList(state.at("room_seeds"))) {
      o.rooms.push_back({r, "selection"});
    }
    selectionNote = (genDir.filename().string()) + "_state_room_seeds_id_" + id +
                    "_in_evaluated.csv";
  } else if (!sel.empty() && sel != "none") {
    for (const std::uint64_t r : parseList(sel)) {
      o.rooms.push_back({r, "selection"});
    }
  }
  for (const std::uint64_t r : parseList(a.get("--held-out-rooms", ""))) {
    for (const p::ModesRoomSpec& s : o.rooms) {
      if (s.room == r) {
        throw std::runtime_error("modes: held-out room " + std::to_string(r) +
                                 " is one of the selection rooms");
      }
    }
    o.rooms.push_back({r, "held_out"});
  }
  if (o.rooms.empty()) {
    throw std::runtime_error("modes: no rooms");
  }
  o.params.roomSeeds = {o.rooms.front().room};

  // Provenance: this build against the build that made the genome's run (M5).
  const std::string panelBuild = evolab::stamp::kSourceHash;
  const std::string runBuild = fs::exists(stateTxt) ? p::stateBuild(stateTxt) : "unknown";
  const std::string buildMatch =
      runBuild == "unknown" ? "unknown" : (runBuild == panelBuild ? "same" : "different");
  if (buildMatch != "same") {
    std::cout << "WARNING: the genome's source run was made by build " << runBuild
              << ", this panel is build " << panelBuild << " (match: " << buildMatch
              << "); knockout scores may differ from what that run would have given" << std::endl;
  }

  // The settings a resume must share (M2): what decides a knockout's scores.
  const std::string hash = p::genomeHash(g);
  const std::string evalText =
      "stage=3;feed=" + std::string(o.params.reproFeed == h::ReproFeed::Bag ? "bag" : "patch") +
      ";patch_distance=" + num(o.params.patch.distance) +
      ";patch_radius=" + num(o.params.patch.radius) +
      ";ticks_repro=" + std::to_string(o.params.reproTicks) +
      ";child_horizon=" + std::to_string(o.params.childHorizonTicks) +
      ";entropy_rate=" + num(o.params.worldRate()) +
      ";terrain=" + std::to_string(o.params.terrainSeed);
  const std::string keyText = "genome=" + hash + ";rooms=" + roomsText(o.rooms) +
                              ";objectives=repro_progress,homeostasis;" + evalText +
                              ";null=zero_clamped_to_list_range_applied_as_search;genes_file_hash=" +
                              p::fileHash(genesPath) + ";build=" + panelBuild +
                              ";panel=" + p::kPanelVersion + ";encoding=" + p::kEncodingVersion;
  const std::string settingsHash = p::textHash(keyText);

  p::Scorecard card(scorecardPath(a));
  std::map<std::string, p::KnockoutEffect> prior;
  const std::string resumeFrom = a.get("--resume-detail");
  const std::size_t nr = o.rooms.size();
  if (!resumeFrom.empty()) {
    std::string why;
    if (!p::checkResumeHeader(resumeFrom, settingsHash, &why)) {
      throw std::runtime_error("resume refused: " + why);
    }
    std::ifstream in(resumeFrom);
    std::string line;
    std::getline(in, line);  // the settings line
    std::getline(in, line);
    const std::vector<std::string> head = splitFields(line);
    const auto col = [&](const std::string& n) {
      const auto it = std::find(head.begin(), head.end(), n);
      if (it == head.end()) {
        throw std::runtime_error(resumeFrom + ": no column " + n);
      }
      return static_cast<std::size_t>(it - head.begin());
    };
    const std::size_t cp = col("path"), cr = col("rule"), cb = col("before"), cn = col("null"),
                      ca = col("already_null"), cm = col("ms");
    std::vector<std::size_t> cP, cH;
    for (const p::ModesRoomSpec& r : o.rooms) {
      cP.push_back(col("p_" + std::to_string(r.room)));
      cH.push_back(col("h_" + std::to_string(r.room)));
    }
    while (std::getline(in, line)) {
      if (line.empty() || line[0] == '#') {
        continue;
      }
      const std::vector<std::string> f = splitFields(line);
      p::KnockoutEffect k;
      k.path = f[cp];
      k.rule = f[cr];
      k.before = std::stof(f[cb]);
      k.null = std::stof(f[cn]);
      k.alreadyNull = f[ca] == "1";
      if (k.alreadyNull) {
        continue;  // recomputed against this sweep's base (no evaluation)
      }
      for (std::size_t q = 0; q < nr; ++q) {
        k.progress.push_back(std::stod(f[cP[q]]));
        k.homeostasis.push_back(std::stod(f[cH[q]]));
      }
      k.milliseconds = std::stod(f[cm]);
      prior[k.path] = k;
    }
    std::cout << "resuming: " << prior.size() << " knockouts from " << resumeFrom
              << " (settings " << settingsHash << " checked)" << std::endl;
  }
  const std::string describe = "genome=" + hash + " rooms=" + roomsText(o.rooms) +
                               " build=" + panelBuild;
  std::string columns = "path,rule,before,null,already_null";
  for (const p::ModesRoomSpec& r : o.rooms) {
    columns += ",p_" + std::to_string(r.room);
  }
  for (const p::ModesRoomSpec& r : o.rooms) {
    columns += ",h_" + std::to_string(r.room);
  }
  const auto effectFields = [&](const p::KnockoutEffect& k) {
    std::string s = p::csvField(k.path) + "," + k.rule + "," + exact(k.before) + "," +
                    exact(k.null) + "," + (k.alreadyNull ? "1" : "0");
    for (const double v : k.progress) {
      s += "," + exact(v);
    }
    for (const double v : k.homeostasis) {
      s += "," + exact(v);
    }
    return s;
  };
  const std::string partial = card.detailPath("modes_partial");
  fs::create_directories(fs::path(partial).parent_path());
  std::ofstream part(partial, std::ios::trunc);
  part << p::resumeHeader(settingsHash, describe) << '\n'
       << columns << ",ms,resumed\n"
       << std::flush;
  const p::KnockoutSink sink = [&](const p::KnockoutEffect& k) {
    part << effectFields(k) << ',' << num(k.milliseconds) << ',' << (k.resumed ? 1 : 0)
         << std::endl;
  };
  std::cout << "knockouts written as they finish: " << partial << " (settings " << settingsHash
            << ")" << std::endl;
  const p::ModesResult r = p::modes(g, space, o, prior, sink);

  std::vector<double> bp, bh;
  for (const p::ModesRoom& m : r.base) {
    bp.push_back(m.progress);
    bh.push_back(m.homeostasis);
  }
  const std::string detail = card.detailPath("modes");
  {
    std::ofstream d(detail, std::ios::trunc);
    d << p::resumeHeader(settingsHash, describe) << '\n'
      << columns
      << ",progress_lower_rooms,progress_higher_rooms,progress_mean_change,"
         "homeostasis_lower_rooms,homeostasis_higher_rooms,homeostasis_mean_change,ms,resumed\n";
    for (const p::KnockoutEffect& k : r.effects) {
      const p::ObjectiveVerdict vp = p::judgeKnockout(bp, k.progress);
      const p::ObjectiveVerdict vh = p::judgeKnockout(bh, k.homeostasis);
      d << effectFields(k) << ',' << vp.lower << ',' << vp.higher << ',' << exact(vp.meanChange)
        << ',' << vh.lower << ',' << vh.higher << ',' << exact(vh.meanChange) << ','
        << num(k.milliseconds) << ',' << (k.resumed ? 1 : 0) << '\n';
    }
    d << "# base";
    for (const p::ModesRoom& m : r.base) {
      d << "; room " << m.room << " (" << m.role << ") progress " << exact(m.progress)
        << " homeostasis " << exact(m.homeostasis);
    }
    d << "; repeat of room " << r.baseRepeat.room << " progress " << exact(r.baseRepeat.progress)
      << " homeostasis " << exact(r.baseRepeat.homeostasis) << '\n';
  }
  std::string deltas;
  for (const double x : r.deltas) {
    deltas += (deltas.empty() ? "" : "+") + num(x);
  }
  const std::string settings =
      evalText + ";rooms=" + roomsText(o.rooms) + ";selection_rooms_from=" + selectionNote +
      ";objectives=repro_progress,homeostasis_each_alone" +
      ";informative=lower_in_majority_of_rooms_and_mean_decrease_gt_delta;deltas=" + deltas +
      ";raises_reported_apart_never_counted" +
      ";null=zero_clamped_to_list_range_applied_as_search(range_minimum_where_0_is_outside)" +
      ";sites=searchable_in_" + genesPath + ";genes_file_hash=" + p::fileHash(genesPath) +
      ";genome_file_hash=" + p::fileHash(genomePath) + ";order=random_seed_" +
      std::to_string(o.sampleSeed) +
      ";sample=" + (o.sample > 0 ? std::to_string(o.sample) : std::string("all")) +
      ";threads=" + std::to_string(o.threads) + ";settings_hash=" + settingsHash +
      ";panel_build=" + panelBuild + ";source_run_build=" + runBuild +
      ";build_match=" + buildMatch +
      (resumeFrom.empty() ? std::string()
                          : ";resumed_from=" + resumeFrom + ";resumed=" + std::to_string(r.resumed));
  const std::string source = a.get("--source", genomePath);
  std::vector<p::ScoreRow> out;
  const auto add = [&](const std::string& metric, double v) {
    out.push_back({"genome", hash, source, 1, "modes", metric, num(v), settings, "", detail});
  };
  add("sites_searchable", r.searchable);
  add("sites_tested", r.tested);
  add("sites_already_null", r.alreadyNull);
  add("sites_resumed", r.resumed);
  add("rooms", static_cast<double>(nr));
  add("changed_any_room", r.changedAnyRoom);
  for (std::size_t d = 0; d < r.deltas.size(); ++d) {
    const std::string dn = "_delta" + deltaName(r.deltas[d]);
    add("lowers_progress" + dn, r.lowersProgress[d]);
    add("lowers_homeostasis" + dn, r.lowersHomeostasis[d]);
    add("lowers_both" + dn, r.lowersBoth[d]);
    add("lowers_either" + dn, r.lowersEither[d]);
    add("raises_progress" + dn, r.raisesProgress[d]);
    add("raises_homeostasis" + dn, r.raisesHomeostasis[d]);
    if (r.tested < r.searchable) {
      for (const auto& [name, k] : {std::pair<std::string, int>{"lowers_progress", r.lowersProgress[d]},
                                    {"lowers_homeostasis", r.lowersHomeostasis[d]}}) {
        int lo = 0, hi = 0;
        p::hypergeometricInterval(k, r.tested, r.searchable, 0.95, lo, hi);
        add(name + dn + "_estimate", static_cast<double>(k) / r.tested * r.searchable);
        add(name + dn + "_exact95_lo", lo);
        add(name + dn + "_exact95_hi", hi);
      }
    }
  }
  for (std::size_t q = 0; q < nr; ++q) {
    const std::string rn = "_room" + std::to_string(r.base[q].room);
    add("base_progress" + rn, r.base[q].progress);
    add("base_homeostasis" + rn, r.base[q].homeostasis);
    add("eval_ms_mean" + rn, r.evalMsMeanPerRoom[q]);
  }
  add("base_repeat_identical", r.base.front().progress == r.baseRepeat.progress &&
                                   r.base.front().homeostasis == r.baseRepeat.homeostasis);
  add("eval_ms_mean", r.evalMsMean);
  add("wall_seconds", r.wallSeconds);

  std::printf("MODES %s: %d of %d searchable sites tested (%d already null, %d resumed), %zu "
              "rooms (%s)\n",
              genomePath.c_str(), r.tested, r.searchable, r.alreadyNull, r.resumed, nr,
              roomsText(o.rooms).c_str());
  std::printf("  source run build %s, panel build %s: %s\n", runBuild.c_str(), panelBuild.c_str(),
              buildMatch.c_str());
  for (std::size_t q = 0; q < nr; ++q) {
    std::printf("  room %llu (%s): base progress %.6g homeostasis %.6g; knockout eval %.0f ms "
                "mean\n",
                static_cast<unsigned long long>(r.base[q].room), r.base[q].role.c_str(),
                r.base[q].progress, r.base[q].homeostasis, r.evalMsMeanPerRoom[q]);
  }
  std::printf("  repeat of room %llu: %s\n", static_cast<unsigned long long>(r.baseRepeat.room),
              (r.base.front().progress == r.baseRepeat.progress &&
               r.base.front().homeostasis == r.baseRepeat.homeostasis)
                  ? "identical"
                  : "DIFFERENT");
  std::printf("  changed in any room (either objective): %d\n", r.changedAnyRoom);
  std::printf("  %8s %10s %12s %6s %8s | %10s %12s\n", "delta", "lowers_p", "lowers_h", "both",
              "either", "raises_p", "raises_h");
  for (std::size_t d = 0; d < r.deltas.size(); ++d) {
    std::printf("  %8g %10d %12d %6d %8d | %10d %12d\n", r.deltas[d], r.lowersProgress[d],
                r.lowersHomeostasis[d], r.lowersBoth[d], r.lowersEither[d], r.raisesProgress[d],
                r.raisesHomeostasis[d]);
    if (r.tested < r.searchable) {
      int lo = 0, hi = 0, lo2 = 0, hi2 = 0;
      p::hypergeometricInterval(r.lowersProgress[d], r.tested, r.searchable, 0.95, lo, hi);
      p::hypergeometricInterval(r.lowersHomeostasis[d], r.tested, r.searchable, 0.95, lo2, hi2);
      std::printf("           sampled: lowers_p of %d est %.0f (exact95 %d..%d), lowers_h est "
                  "%.0f (%d..%d)\n",
                  r.searchable,
                  static_cast<double>(r.lowersProgress[d]) / r.tested * r.searchable, lo, hi,
                  static_cast<double>(r.lowersHomeostasis[d]) / r.tested * r.searchable, lo2,
                  hi2);
    }
  }
  std::printf("  eval %.0f ms mean per room evaluation, wall %.0f s\n", r.evalMsMean,
              r.wallSeconds);
  appendOrThrow(card, out);
  return 0;
}

int cmdPersistence(const Args& a) {
  const std::string run = a.get("--run");
  std::vector<int> ts;
  for (const std::uint64_t t : parseList(a.get("--t", "1,2,4"))) {
    ts.push_back(static_cast<int>(t));
  }
  int lastGen = -1;
  std::string e;
  const std::vector<p::LineageRow> rows = p::readLineage(run, lastGen, &e);
  if (lastGen < 0) {
    throw std::runtime_error(e);
  }
  p::Scorecard card(scorecardPath(a));
  const std::string runName = fs::path(run).filename().string();
  std::vector<p::ScoreRow> out;
  std::vector<std::string> popHashes(lastGen + 1, "unknown");
  for (int g = 0; g <= lastGen; ++g) {
    std::vector<std::string> hashes;
    const fs::path dir = fs::path(run) / genName(g) / "population";
    if (fs::is_directory(dir)) {
      for (const std::string& f : genomeFiles(dir.string())) {
        hashes.push_back(p::genomeHash(load(f)));
      }
    }
    if (!hashes.empty()) {
      popHashes[g] = p::populationHash(hashes);
    }
  }
  std::printf("persistence over %s (generations 0..%d): a member of the population at g passes "
              "if a descendant (not itself) is in the population at g + t\n",
              run.c_str(), lastGen);
  std::printf("  gen  members");
  for (const int t : ts) {
    std::printf(" | t=%d meas pass", t);
  }
  std::printf("\n");
  std::vector<p::PersistenceResult> res;
  for (const int t : ts) {
    res.push_back(p::persistence(rows, lastGen, t));
  }
  for (int g = 0; g <= lastGen; ++g) {
    std::printf("  %3d  %7d", g, res.front().members[g]);
    for (std::size_t i = 0; i < ts.size(); ++i) {
      std::printf(" |     %4d %4d", res[i].measurable[g], res[i].pass[g]);
    }
    std::printf("\n");
  }
  for (std::size_t i = 0; i < ts.size(); ++i) {
    const int t = ts[i];
    const std::string settings =
        "filter=descendant_not_self_in_population_at_g_plus_t;t=" + std::to_string(t) +
        ";parents=population.csv_parent_a_parent_b;last_generation=" + std::to_string(lastGen);
    for (int g = 0; g <= lastGen; ++g) {
      const auto add = [&](const std::string& metric, double v) {
        out.push_back({"population", popHashes[g], runName + "/" + genName(g),
                       res[i].members[g], "persistence", metric, num(v), settings, "", ""});
      };
      add("measurable_t" + std::to_string(t), res[i].measurable[g]);
      add("pass_t" + std::to_string(t), res[i].pass[g]);
    }
  }
  appendOrThrow(card, out);
  if (a.has("--id")) {
    const std::uint64_t id = std::stoull(a.get("--id"));
    int born = -1;
    for (const p::LineageRow& x : rows) {
      if (x.id == id) {
        born = x.born;
      }
    }
    const int last = p::lastDescendantGeneration(rows, lastGen, id);
    std::printf("  id %llu: born gen %d; a descendant (not itself) present up to gen %d (the run "
                "ends at %d)\n",
                static_cast<unsigned long long>(id), born, last, lastGen);
  }
  return 0;
}

}  // namespace

int main(int argc, char** argv) {
  if (argc < 2) {
    usage();
    return 2;
  }
  Args a;
  a.cmd = argv[1];
  for (int i = 2; i < argc; ++i) {
    const std::string k = argv[i];
    if (k.rfind("--", 0) != 0 || i + 1 >= argc) {
      std::cerr << "evo-lab-panel: bad argument " << k << '\n';
      usage();
      return 2;
    }
    a.v[k].push_back(argv[++i]);
  }
  try {
    if (a.cmd == "stamp") return cmdStamp();
    if (a.cmd == "encode") return cmdEncode(a);
    if (a.cmd == "kolmogorov") return cmdKolmogorov(a);
    if (a.cmd == "adami") return cmdAdami(a);
    if (a.cmd == "neutral") return cmdNeutral(a);
    if (a.cmd == "history") return cmdHistory(a);
    if (a.cmd == "modes") return cmdModes(a);
    if (a.cmd == "persistence") return cmdPersistence(a);
    if (a.cmd == "--help" || a.cmd == "-h" || a.cmd == "help") {
      usage();
      return 0;
    }
  } catch (const std::exception& ex) {
    std::cerr << "evo-lab-panel: " << ex.what() << '\n';
    return 1;
  }
  std::cerr << "evo-lab-panel: unknown command " << a.cmd << '\n';
  usage();
  return 2;
}
