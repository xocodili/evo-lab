#include "harness/Panel.hpp"

#include "build_stamp.hpp"
#include "harness/SeedSearch.hpp"
#include "sim/Chaos.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <mutex>
#include <numeric>
#include <random>
#include <set>
#include <sstream>
#include <stdexcept>
#include <thread>
#include <unordered_map>
#include <unordered_set>

namespace evolab::panel {

// --- Site classes ----------------------------------------------------------------------------

const char* siteClassName(SiteClass c) {
  switch (c) {
    case SiteClass::Real: return "real";
    case SiteClass::Level: return "level";
    case SiteClass::Width: return "width";
    case SiteClass::SocketType: return "socket_type";
    case SiteClass::Bool: return "bool";
    case SiteClass::Hand: return "hand";
    case SiteClass::CellType: return "cell_type";
    case SiteClass::Face: return "face";
    case SiteClass::Op: return "op";
    case SiteClass::TestMode: return "test_mode";
    case SiteClass::GeneKind: return "gene_kind";
    case SiteClass::Socket: return "socket";
    case SiteClass::Id: return "id";
    case SiteClass::Int: return "int";
    case SiteClass::Length: return "length";
  }
  return "?";
}

double siteClassAlphabet(SiteClass c, int realBins) {
  switch (c) {
    case SiteClass::Real: return static_cast<double>(realBins);
    case SiteClass::Level: return 64.0;  // 0..63 (kSignalLevelMax, D116)
    case SiteClass::Width: return static_cast<double>(kSignalWordBits) + 1.0;  // 0..32
    case SiteClass::SocketType: return static_cast<double>(kSocketTypeCount);
    case SiteClass::Bool: return 2.0;
    case SiteClass::Hand: return 2.0;
    case SiteClass::CellType: return 5.0;  // None, Mouth, Perceptor, Computer, Actuator
    case SiteClass::Face: return 4.0;
    case SiteClass::Op: return static_cast<double>(build::kOpCount);
    case SiteClass::TestMode: return static_cast<double>(build::kTestModeCount);
    case SiteClass::GeneKind: return static_cast<double>(build::kGeneKindCount);
    case SiteClass::Socket: return 256.0;
    case SiteClass::Id:
    case SiteClass::Int:
    case SiteClass::Length: return 0.0;  // no finite alphabet
  }
  return 0.0;
}

bool siteClassFinite(SiteClass c) {
  return c != SiteClass::Id && c != SiteClass::Int && c != SiteClass::Length;
}

int siteClassBytes(SiteClass c) {
  switch (c) {
    case SiteClass::Real:
    case SiteClass::Id:
    case SiteClass::Int:
    case SiteClass::Length: return 4;
    default: return 1;
  }
}

bool siteClassIsValue(SiteClass c) {
  return c == SiteClass::Real || c == SiteClass::Level || c == SiteClass::Width;
}

std::string alphabetsText() {
  std::string s;
  for (int k = 0; k < kSiteClassCount; ++k) {
    const SiteClass c = static_cast<SiteClass>(k);
    s += (k == 0 ? "" : ";") + std::string(siteClassName(c)) + "=";
    if (c == SiteClass::Real) {
      s += "bins";
    } else if (!siteClassFinite(c)) {
      s += "none";
    } else {
      char buf[16];
      std::snprintf(buf, sizeof buf, "%.0f", siteClassAlphabet(c));
      s += buf;
    }
  }
  return s;
}

const char* siteGroupName(SiteGroup g) {
  switch (g) {
    case SiteGroup::Searchable: return "a_searchable";
    case SiteGroup::Heritable: return "b_heritable";
    case SiteGroup::Fixed: return "c_fixed";
  }
  return "?";
}

SiteGroup siteGroup(const Site& site, const std::set<std::string>& searchable) {
  if (searchable.count(site.path)) {
    return SiteGroup::Searchable;
  }
  if (site.cls == SiteClass::Id || site.cls == SiteClass::CellType ||
      site.cls == SiteClass::Face) {
    return SiteGroup::Fixed;
  }
  if (site.cls == SiteClass::Length) {
    static const std::set<std::string> fixedCounts = {
        "morphology.loci.n", "morphology.binds.n", "morphology.chains.n",
        "loci.n",            "axons.n",            "fruiting.buildOrder.n"};
    if (fixedCounts.count(site.path)) {
      return SiteGroup::Fixed;
    }
  }
  return SiteGroup::Heritable;
}

// --- The encoder -----------------------------------------------------------------------------

namespace {

class Encoder {
 public:
  Encoding out;

  void real(const float& x, const std::string& path) {
    std::uint32_t bits = 0;
    std::memcpy(&bits, &x, sizeof bits);
    put32(bits, path, SiteClass::Real, &x);
  }
  void u8(const std::uint8_t& v, const std::string& path, SiteClass cls) {
    add(path, cls, &v);
    out.bytes.push_back(v);
  }
  template <typename E>
  void enumByte(const E& v, const std::string& path, SiteClass cls) {
    add(path, cls, &v);
    out.bytes.push_back(static_cast<std::uint8_t>(v));
  }
  void boolean(const bool& v, const std::string& path) {
    add(path, SiteClass::Bool, &v);
    out.bytes.push_back(v ? 1u : 0u);
  }
  void id(const std::uint32_t& v, const std::string& path) { put32(v, path, SiteClass::Id, &v); }
  void integer(const int& v, const std::string& path) {
    put32(static_cast<std::uint32_t>(v), path, SiteClass::Int, &v);
  }
  void length(std::size_t n, const std::string& path) {
    put32(static_cast<std::uint32_t>(n), path, SiteClass::Length, nullptr);
  }

 private:
  void add(const std::string& path, SiteClass cls, const void* addr) {
    Site s;
    s.path = path;
    s.cls = cls;
    s.offset = static_cast<std::uint32_t>(out.bytes.size());
    s.addr = addr;
    out.sites.push_back(std::move(s));
  }
  void put32(std::uint32_t v, const std::string& path, SiteClass cls, const void* addr) {
    add(path, cls, addr);
    for (int k = 0; k < 4; ++k) {
      out.bytes.push_back(static_cast<std::uint8_t>((v >> (8 * k)) & 0xFFu));
    }
  }
};

const char* kSenseNames[kSignalBits] = {"fill", "taste", "touch", "acting", "solid", "light"};

void encodeTemplate(Encoder& e, const RegisterTemplate& t, const std::string& p) {
  const auto& [expected, care, drive, emission] = t;  // exact field count
  e.length(expected.size(), p + ".expected.n");
  for (std::size_t s = 0; s < expected.size(); ++s) {
    for (std::size_t b = 0; b < kSignalBits; ++b) {
      e.u8(expected[s][b], p + ".expected[" + std::to_string(s) + "]." + kSenseNames[b],
           SiteClass::Level);
    }
  }
  e.length(care.size(), p + ".care.n");
  for (std::size_t s = 0; s < care.size(); ++s) {
    for (std::size_t b = 0; b < kSignalBits; ++b) {
      e.u8(care[s][b], p + ".care[" + std::to_string(s) + "]." + kSenseNames[b],
           SiteClass::Level);
    }
  }
  e.length(drive.size(), p + ".drive.n");
  for (std::size_t s = 0; s < drive.size(); ++s) {
    e.u8(drive[s], p + ".drive[" + std::to_string(s) + "]", SiteClass::Level);
  }
  for (std::size_t k = 0; k < emission.size(); ++k) {
    e.real(emission[k], p + ".emission[" + std::to_string(k) + "]");
  }
}

void encodeLocus(Encoder& e, const LocusGenes& l, const std::string& p) {
  const auto& [locusId, activationBias, tasteRadiusFactor, senseConeDirection,
               senseConeHalfAngle, senseConeRangeFactor, energyRegister, socketTypes,
               startingStore, biteBytes, cellGraceGene, selfWeight, senseThresholds,
               storeCeiling] = l;  // exact field count
  e.id(locusId, p + ".locusId");
  e.real(activationBias, p + ".activationBias");
  e.real(tasteRadiusFactor, p + ".tasteRadiusFactor");
  e.real(senseConeDirection, p + ".senseConeDirection");
  e.real(senseConeHalfAngle, p + ".senseConeHalfAngle");
  e.real(senseConeRangeFactor, p + ".senseConeRangeFactor");
  const auto& [templates] = energyRegister;  // exact field count
  e.length(templates.size(), p + ".register.n");
  for (std::size_t t = 0; t < templates.size(); ++t) {
    encodeTemplate(e, templates[t], p + ".register[" + std::to_string(t) + "]");
  }
  e.length(socketTypes.size(), p + ".socketTypes.n");
  for (std::size_t s = 0; s < socketTypes.size(); ++s) {
    e.enumByte(socketTypes[s], p + ".socketTypes[" + std::to_string(s) + "]",
               SiteClass::SocketType);
  }
  e.real(startingStore, p + ".startingStore");
  e.real(biteBytes, p + ".biteBytes");
  e.real(cellGraceGene, p + ".cellGraceGene");
  e.real(selfWeight, p + ".selfWeight");
  for (std::size_t k = 0; k < senseThresholds.size(); ++k) {
    e.u8(senseThresholds[k], p + ".senseThresholds[" + std::to_string(k) + "]",
         SiteClass::Level);
  }
  e.real(storeCeiling, p + ".storeCeiling");
}

void encodeAxon(Encoder& e, const AxonGenes& a, const std::string& p) {
  const auto& [src, dst, believeWeightGene, believeLearnRate, ruleA, ruleB, ruleC, ruleD,
               feedWeightGene, feedLearnRate, upkeepGraceGene, boneRestLength, boneMuscle,
               srcSocket, dstSocket, layout, growthShare] = a;  // exact field count
  e.id(src, p + ".src");
  e.id(dst, p + ".dst");
  e.real(believeWeightGene, p + ".believeWeightGene");
  e.real(believeLearnRate, p + ".believeLearnRate");
  e.real(ruleA, p + ".ruleA");
  e.real(ruleB, p + ".ruleB");
  e.real(ruleC, p + ".ruleC");
  e.real(ruleD, p + ".ruleD");
  e.real(feedWeightGene, p + ".feedWeightGene");
  e.real(feedLearnRate, p + ".feedLearnRate");
  e.real(upkeepGraceGene, p + ".upkeepGraceGene");
  e.real(boneRestLength, p + ".boneRestLength");
  e.boolean(boneMuscle, p + ".boneMuscle");
  e.u8(srcSocket, p + ".srcSocket", SiteClass::Socket);
  e.u8(dstSocket, p + ".dstSocket", SiteClass::Socket);
  for (std::size_t k = 0; k < layout.size(); ++k) {
    e.u8(layout[k], p + ".layout." + kSenseNames[k], SiteClass::Width);
  }
  e.u8(growthShare, p + ".growthShare", SiteClass::Level);
}

void encodeAll(Encoder& e, const Genome& g) {
  const auto& [morphology, loci, axons, organism, fruiting, lineage, program] =
      g;  // exact field count
  (void)lineage;  // identity (D129), not a gene
  {
    const auto& [mloci, binds, chains] = morphology;  // exact field count
    e.length(mloci.size(), "morphology.loci.n");
    for (std::size_t i = 0; i < mloci.size(); ++i) {
      const auto& [nodeId, type] = mloci[i];  // exact field count
      const std::string p = "morphology.loci[" + std::to_string(i) + "]";
      e.id(nodeId, p + ".nodeId");
      e.enumByte(type, p + ".type", SiteClass::CellType);
    }
    e.length(binds.size(), "morphology.binds.n");
    for (std::size_t i = 0; i < binds.size(); ++i) {
      const auto& [hub, peripheral, hubSlot, face, restLength, muscle] =
          binds[i];  // exact field count
      const std::string p = "morphology.binds[" + std::to_string(i) + "]";
      e.id(hub, p + ".hub");
      e.id(peripheral, p + ".peripheral");
      e.u8(hubSlot, p + ".hubSlot", SiteClass::Socket);
      e.u8(face, p + ".face", SiteClass::Face);
      e.real(restLength, p + ".restLength");
      e.boolean(muscle, p + ".muscle");
    }
    e.length(chains.size(), "morphology.chains.n");
    for (std::size_t i = 0; i < chains.size(); ++i) {
      const auto& [parent, child, angle, restLength, muscle] = chains[i];  // exact field count
      const std::string p = "morphology.chains[" + std::to_string(i) + "]";
      e.id(parent, p + ".parent");
      e.id(child, p + ".child");
      e.real(angle, p + ".angle");
      e.real(restLength, p + ".restLength");
      e.boolean(muscle, p + ".muscle");
    }
  }
  e.length(loci.size(), "loci.n");
  for (std::size_t i = 0; i < loci.size(); ++i) {
    encodeLocus(e, loci[i], "loci[" + std::to_string(i) + "]");
  }
  e.length(axons.size(), "axons.n");
  for (std::size_t i = 0; i < axons.size(); ++i) {
    encodeAxon(e, axons[i], "axons[" + std::to_string(i) + "]");
  }
  {
    const auto& [peripheralStoreCapFactor, hubStoreCapFactor, tumbleRateFactor,
                 tumbleTurnFactor, tumbleChiralityBias, perceptorLightWeight, eligibilityTicks,
                 forgetTicks, handedness] = organism;  // exact field count
    e.real(peripheralStoreCapFactor, "organism.peripheralStoreCapFactor");
    e.real(hubStoreCapFactor, "organism.hubStoreCapFactor");
    e.real(tumbleRateFactor, "organism.tumbleRateFactor");
    e.real(tumbleTurnFactor, "organism.tumbleTurnFactor");
    e.real(tumbleChiralityBias, "organism.tumbleChiralityBias");
    e.real(perceptorLightWeight, "organism.perceptorLightWeight");
    e.real(eligibilityTicks, "organism.eligibilityTicks");
    e.real(forgetTicks, "organism.forgetTicks");
    e.enumByte(handedness, "organism.handedness", SiteClass::Hand);
  }
  {
    const auto& [join, placenta, buildOrder] = fruiting;  // exact field count
    const auto& [exitSocket, joinAxon] = join;  // exact field count (the join, 2026-12-19)
    e.u8(exitSocket, "fruiting.join.exitSocket", SiteClass::Socket);
    encodeAxon(e, joinAxon, "fruiting.join.axon");
    const auto& [storeCapacity, cell, cordAxon, headStrand] = placenta;  // exact field count
    e.real(storeCapacity, "fruiting.placenta.storeCapacity");
    if (headStrand >= 0) {  // a genome with no strand gene encodes as it did (2026-12-24)
      e.integer(headStrand, "fruiting.placenta.headStrand");
    }
    encodeLocus(e, cell, "fruiting.placenta.cell");
    encodeAxon(e, cordAxon, "fruiting.placenta.cord");
    e.length(buildOrder.size(), "fruiting.buildOrder.n");
    for (std::size_t i = 0; i < buildOrder.size(); ++i) {
      e.id(buildOrder[i], "fruiting.buildOrder[" + std::to_string(i) + "]");
    }
  }
  e.length(program.size(), "program.n");
  for (std::size_t i = 0; i < program.size(); ++i) {
    const build::Instruction& in = program[i];
    const auto& [op, a, b, value, gene, mode, invert, line] = in;  // exact field count
    (void)line;  // a report line, not a gene
    const std::string p = "program[" + std::to_string(i) + "]";
    e.enumByte(op, p + ".op", SiteClass::Op);
    if (build::opUsesA(op)) {
      e.integer(a, p + ".a");
    }
    if (build::opUsesB(op)) {
      e.integer(b, p + ".b");
    }
    if (build::opUsesGene(op)) {
      const auto& [kind, offset, index] = gene;  // exact field count
      e.enumByte(kind, p + ".gene.kind", SiteClass::GeneKind);
      e.integer(offset, p + ".gene.offset");
      e.integer(index, p + ".gene.index");
      e.real(value, p + ".value");
    }
    if (build::opIsTest(op)) {
      e.enumByte(mode, p + ".mode", SiteClass::TestMode);
      e.boolean(invert, p + ".invert");
    }
  }
}

}  // namespace

Encoding encodeGenome(const Genome& genome, bool catalogPaths) {
  Encoder e;
  encodeAll(e, genome);
  if (catalogPaths) {
    // Name sites by the catalog: walk a copy (the catalog takes a mutable genome), match by the
    // copy's field addresses, and carry the names over by site index (the walks are identical).
    Genome copy = genome;
    Encoder ce;
    encodeAll(ce, copy);
    std::unordered_map<const void*, std::string> byAddr;
    for (const harness::GeneEntry& g : harness::catalogGenes(copy, 3)) {
      if (g.value != nullptr) {
        byAddr.emplace(g.value, g.path);
      } else if (g.level != nullptr) {
        byAddr.emplace(g.level, g.path);
      }
    }
    for (std::size_t i = 0; i < ce.out.sites.size(); ++i) {
      const auto it = byAddr.find(ce.out.sites[i].addr);
      if (ce.out.sites[i].addr != nullptr && it != byAddr.end()) {
        e.out.sites[i].path = it->second;
      }
    }
  }
  return std::move(e.out);
}

std::vector<std::uint8_t> canonicalBytes(const Genome& genome) {
  Encoder e;
  encodeAll(e, genome);
  return std::move(e.out.bytes);
}

std::string Encoding::layoutKey() const {
  std::string key;
  key.reserve(sites.size() + 64);
  for (std::size_t i = 0; i < sites.size(); ++i) {
    key.push_back(static_cast<char>('a' + static_cast<int>(sites[i].cls)));
    // The program's operations are its structure (an op decides which fields follow), so they
    // are part of the layout; a length is too (it decides how many sites follow).
    if (sites[i].cls == SiteClass::Op || sites[i].cls == SiteClass::Length) {
      key += std::to_string(rawSymbol(i));
      key.push_back(',');
    }
  }
  return key;
}

std::uint64_t Encoding::rawSymbol(std::size_t site) const {
  const Site& s = sites[site];
  const int n = siteClassBytes(s.cls);
  std::uint64_t v = 0;
  for (int k = 0; k < n; ++k) {
    v |= static_cast<std::uint64_t>(bytes[s.offset + k]) << (8 * k);
  }
  return v;
}

float Encoding::realValue(std::size_t site) const {
  const std::uint32_t bits = static_cast<std::uint32_t>(rawSymbol(site));
  float x = 0.0f;
  std::memcpy(&x, &bits, sizeof x);
  return x;
}

// --- Hashes ----------------------------------------------------------------------------------

std::string fnv1aHex(const std::uint8_t* data, std::size_t n) {
  std::uint64_t h = 1469598103934665603ULL;
  for (std::size_t i = 0; i < n; ++i) {
    h = (h ^ data[i]) * 1099511628211ULL;
  }
  char buf[24];
  std::snprintf(buf, sizeof buf, "%016llx", static_cast<unsigned long long>(h));
  return buf;
}

std::string textHash(const std::string& text) {
  return fnv1aHex(reinterpret_cast<const std::uint8_t*>(text.data()), text.size());
}

std::string genomeHash(const Genome& genome) {
  const std::vector<std::uint8_t> b = canonicalBytes(genome);
  return fnv1aHex(b.data(), b.size());
}

std::string populationHash(std::vector<std::string> memberHashes) {
  std::sort(memberHashes.begin(), memberHashes.end());
  std::string joined;
  for (std::size_t i = 0; i < memberHashes.size(); ++i) {
    joined += (i == 0 ? "" : "\n") + memberHashes[i];
  }
  return textHash(joined);
}

std::string fileHash(const std::string& path) {
  std::ifstream in(path, std::ios::binary);
  if (!in) {
    return "missing";
  }
  const std::string bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
  return textHash(bytes);
}

std::string encodingFingerprint(const Genome& genome) {
  std::vector<std::uint8_t> b = canonicalBytes(genome);
  const std::string tail = std::string("|") + kEncodingVersion + "|" + alphabetsText();
  b.insert(b.end(), tail.begin(), tail.end());
  return fnv1aHex(b.data(), b.size());
}

// --- Kolmogorov ------------------------------------------------------------------------------

std::string compressorSettings() {
  std::string s;
  for (const Compressor& c : compressors()) {
    s += (s.empty() ? "" : "+") + c.name + "-" + c.version + "-" + c.settings +
         (c.conditional ? "" : "-notconditional");
  }
  return s.empty() ? "none" : s;
}

KolmogorovResult kolmogorov(const std::vector<std::uint8_t>& x,
                            const std::vector<std::uint8_t>& y) {
  return kolmogorov(x, y, compressors());
}

KolmogorovResult kolmogorov(const std::vector<std::uint8_t>& x, const std::vector<std::uint8_t>& y,
                            const std::vector<Compressor>& cs) {
  if (cs.empty()) {
    throw std::runtime_error("the panel was built without a compressor");
  }
  KolmogorovResult r;
  r.xBytes = x.size();
  // y then x: the reference first, so x is coded given y (Cilibrasi & Vitanyi: C(yx) - C(y)).
  std::vector<std::uint8_t> yx = y;
  yx.insert(yx.end(), x.begin(), x.end());
  bool firstC = true, firstCond = true;
  static const std::uint8_t kOne = 0;
  // Sizes of inputs met again (the reference, the framing probes), per thread: a history
  // compresses the same reference once per genome otherwise. Keyed by compressor and content.
  thread_local std::map<std::string, std::size_t> memo;
  const auto sized = [&](const Compressor& c, const std::uint8_t* d, std::size_t n) {
    const std::string key = c.name + "|" + c.settings + "|" + std::to_string(n) + "|" +
                            fnv1aHex(d == nullptr ? &kOne : d, d == nullptr ? 0 : n);
    if (const auto it = memo.find(key); it != memo.end()) {
      return it->second;
    }
    const std::size_t z = c.compressedSize(d, n);
    if (memo.size() > 4096) {
      memo.clear();
    }
    memo.emplace(key, z);
    return z;
  };
  for (const Compressor& c : cs) {
    CompressorResult cr;
    cr.name = c.name;
    cr.conditional = c.conditional;
    cr.emptySize = sized(c, nullptr, 0);
    const std::size_t one = sized(c, &kOne, 1);
    cr.overhead = one > 0 ? one - 1 : 0;
    const double o = static_cast<double>(cr.overhead);
    cr.cx = static_cast<double>(c.compressedSize(x.data(), x.size())) - o;
    cr.cy = static_cast<double>(sized(c, y.data(), y.size())) - o;
    cr.cyx = static_cast<double>(c.compressedSize(yx.data(), yx.size())) - o;
    if (firstC || cr.cx < r.cBytes) {
      r.cBytes = cr.cx;
      r.cBest = c.name;
      firstC = false;
    }
    if (c.conditional && (firstCond || cr.cond() < r.condBytes)) {
      r.condBytes = cr.cond();
      r.condBest = c.name;
      firstCond = false;
    }
    r.per.push_back(cr);
  }
  if (firstCond) {
    throw std::runtime_error("no conditional compressor in this build");
  }
  return r;
}

std::vector<std::uint8_t> shuffledBytes(std::vector<std::uint8_t> bytes, std::uint64_t seed) {
  std::mt19937_64 rng(seed);
  for (std::size_t i = bytes.size(); i > 1; --i) {
    std::uniform_int_distribution<std::size_t> pick(0, i - 1);
    std::swap(bytes[i - 1], bytes[pick(rng)]);
  }
  return bytes;
}

// --- Controls --------------------------------------------------------------------------------

namespace {

void put32At(std::vector<std::uint8_t>& b, std::uint32_t off, std::uint32_t v) {
  for (int k = 0; k < 4; ++k) {
    b[off + k] = static_cast<std::uint8_t>((v >> (8 * k)) & 0xFFu);
  }
}

}  // namespace

std::vector<std::uint8_t> randomValueBytes(const Encoding& e, const RangeMap& ranges,
                                           std::uint64_t seed) {
  std::vector<std::uint8_t> b = e.bytes;
  harness::nsga2::Rng rng(seed);
  for (std::size_t i = 0; i < e.sites.size(); ++i) {
    const Site& s = e.sites[i];
    if (s.cls == SiteClass::Level) {
      b[s.offset] = static_cast<std::uint8_t>(rng.below(64));
    } else if (s.cls == SiteClass::Width) {
      b[s.offset] = static_cast<std::uint8_t>(rng.below(kSignalWordBits + 1));
    } else if (s.cls == SiteClass::Real) {
      float lo = 0.0f, hi = 0.0f;
      const auto it = ranges.find(s.path);
      if (it != ranges.end() && it->second.first < it->second.second) {
        lo = it->second.first;
        hi = it->second.second;
      } else {
        const float v = e.realValue(i);
        lo = v != 0.0f ? std::min(0.5f * v, 1.5f * v) : -1.0f;
        hi = v != 0.0f ? std::max(0.5f * v, 1.5f * v) : 1.0f;
      }
      const float x = geneDecimal(static_cast<float>(lo + (hi - lo) * rng.uniform()));
      std::uint32_t bits = 0;
      std::memcpy(&bits, &x, sizeof bits);
      put32At(b, s.offset, bits);
    }
  }
  return b;
}

std::vector<std::uint8_t> constantValueBytes(const Encoding& e) {
  std::vector<std::uint8_t> b = e.bytes;
  for (const Site& s : e.sites) {
    if (s.cls == SiteClass::Level || s.cls == SiteClass::Width) {
      b[s.offset] = 0;
    } else if (s.cls == SiteClass::Real) {
      put32At(b, s.offset, 0u);
    }
  }
  return b;
}

Encoding withBytes(const Encoding& e, std::vector<std::uint8_t> bytes) {
  if (bytes.size() != e.bytes.size()) {
    throw std::runtime_error("withBytes: length differs from the layout");
  }
  Encoding out;
  out.sites = e.sites;
  for (Site& s : out.sites) {
    s.addr = nullptr;
  }
  out.bytes = std::move(bytes);
  return out;
}

// --- Adami -----------------------------------------------------------------------------------

void siteEntropy(const std::vector<std::uint64_t>& symbols, double& hRaw, double& hMM,
                 int& observed) {
  std::unordered_map<std::uint64_t, int> counts;
  for (const std::uint64_t s : symbols) {
    ++counts[s];
  }
  const double n = static_cast<double>(symbols.size());
  double h = 0.0;  // nats
  for (const auto& [s, c] : counts) {
    (void)s;
    const double p = c / n;
    h -= p * std::log(p);
  }
  observed = static_cast<int>(counts.size());
  hRaw = h / std::log(2.0);
  // Miller-Madow: the plug-in estimate is biased low by about (m - 1) / 2N nats; the correction
  // is added in nats, then the sum converted to bits.
  hMM = n > 0 ? (h + (observed - 1) / (2.0 * n)) / std::log(2.0) : 0.0;
}

int realBin(float x, float lo, float hi, int bins) {
  if (!(hi > lo)) {
    return 0;
  }
  const int bin =
      static_cast<int>(std::floor((static_cast<double>(x) - lo) / (hi - lo) * bins));
  return std::clamp(bin, 0, bins - 1);
}

namespace {

// Symbols of one column: `values` are raw symbols (Real: float bits), binned if `cls` is Real.
std::vector<std::uint64_t> columnSymbols(const std::vector<std::uint64_t>& values, SiteClass cls,
                                         const std::string& path, const AdamiOptions& o,
                                         std::string& binning) {
  if (cls != SiteClass::Real) {
    binning.clear();
    return values;
  }
  const auto asFloat = [](std::uint64_t v) {
    const std::uint32_t bits = static_cast<std::uint32_t>(v);
    float x = 0.0f;
    std::memcpy(&x, &bits, sizeof x);
    return x;
  };
  float lo = 0.0f, hi = 0.0f;
  const auto it = o.ranges.find(path);
  if (it != o.ranges.end() && it->second.first < it->second.second) {
    lo = it->second.first;
    hi = it->second.second;
    binning = "range";
  } else {
    lo = hi = values.empty() ? 0.0f : asFloat(values.front());
    for (const std::uint64_t v : values) {
      lo = std::min(lo, asFloat(v));
      hi = std::max(hi, asFloat(v));
    }
    binning = "population";
  }
  std::vector<std::uint64_t> out;
  out.reserve(values.size());
  for (const std::uint64_t v : values) {
    out.push_back(static_cast<std::uint64_t>(realBin(asFloat(v), lo, hi, o.realBins)));
  }
  return out;
}

void addTo(AdamiGroup& g, const AdamiSite& s) {
  ++g.sites;
  g.hRaw += s.hRaw;
  g.hMM += s.hMM;
  g.varying += s.observed > 1 ? 1 : 0;
  if (s.finite) {
    g.hmax += s.hmax;
    g.cRaw += s.hmax - s.hRaw;
    g.cMM += s.hmax - s.hMM;
  }
}

}  // namespace

AdamiResult adami(const std::vector<Encoding>& members, const std::vector<std::string>& names,
                  const AdamiOptions& options) {
  AdamiResult r;
  r.members = static_cast<int>(members.size());
  if (members.empty()) {
    return r;
  }
  // (a) by path over every member.
  {
    std::vector<std::unordered_map<std::string, std::size_t>> index(members.size());
    for (std::size_t m = 0; m < members.size(); ++m) {
      for (std::size_t s = 0; s < members[m].sites.size(); ++s) {
        if (options.searchable.count(members[m].sites[s].path)) {
          index[m].emplace(members[m].sites[s].path, s);
        }
      }
    }
    for (const std::string& path : options.searchable) {
      AdamiSite a;
      a.path = path;
      a.group = SiteGroup::Searchable;
      std::vector<std::uint64_t> values;
      bool have = false;
      for (std::size_t m = 0; m < members.size(); ++m) {
        const auto it = index[m].find(path);
        if (it == index[m].end()) {
          ++r.searchableMissing;
          continue;
        }
        if (!have) {
          a.cls = members[m].sites[it->second].cls;
          have = true;
        }
        values.push_back(members[m].rawSymbol(it->second));
      }
      if (!have) {
        continue;
      }
      a.finite = siteClassFinite(a.cls);
      a.hmax = a.finite ? std::log2(siteClassAlphabet(a.cls, options.realBins)) : 0.0;
      a.n = static_cast<int>(values.size());
      siteEntropy(columnSymbols(values, a.cls, path, options, a.binning), a.hRaw, a.hMM,
                  a.observed);
      addTo(r.searchable, a);
      if (a.cls == SiteClass::Real) {
        addTo(r.searchableReal, a);
      }
      r.sites.push_back(std::move(a));
    }
  }
  // (b) and (c) on the most common layout (ties: the earliest member's).
  std::vector<std::string> keys;
  std::map<std::string, int> count;
  for (const Encoding& m : members) {
    keys.push_back(m.layoutKey());
    ++count[keys.back()];
  }
  std::string best = keys.front();
  for (const std::string& k : keys) {
    if (count[k] > count[best]) {
      best = k;
    }
  }
  std::vector<const Encoding*> aligned;
  const Encoding* ref = nullptr;
  for (std::size_t i = 0; i < members.size(); ++i) {
    if (keys[i] == best) {
      aligned.push_back(&members[i]);
      ref = ref == nullptr ? &members[i] : ref;
    }
  }
  for (std::size_t i = 0; i < members.size(); ++i) {
    if (keys[i] == best) {
      continue;
    }
    ++r.excluded;
    std::string why = "site counts differ (" + std::to_string(members[i].sites.size()) + " vs " +
                      std::to_string(ref->sites.size()) + ")";
    const std::size_t n = std::min(members[i].sites.size(), ref->sites.size());
    for (std::size_t s = 0; s < n; ++s) {
      const bool clsDiff = members[i].sites[s].cls != ref->sites[s].cls;
      const bool structDiff = (members[i].sites[s].cls == SiteClass::Op ||
                               members[i].sites[s].cls == SiteClass::Length) &&
                              members[i].rawSymbol(s) != ref->rawSymbol(s);
      if (clsDiff || structDiff) {
        why = "first differs at site " + std::to_string(s) + " (" + ref->sites[s].path + ")";
        break;
      }
    }
    r.exclusions.push_back((i < names.size() ? names[i] : std::to_string(i)) + ": " + why);
  }
  r.aligned = static_cast<int>(aligned.size());
  for (std::size_t s = 0; s < ref->sites.size(); ++s) {
    const SiteGroup group = siteGroup(ref->sites[s], options.searchable);
    if (group == SiteGroup::Searchable) {
      continue;
    }
    AdamiSite a;
    a.path = ref->sites[s].path;
    a.cls = ref->sites[s].cls;
    a.group = group;
    a.finite = siteClassFinite(a.cls);
    a.hmax = a.finite ? std::log2(siteClassAlphabet(a.cls, options.realBins)) : 0.0;
    std::vector<std::uint64_t> values;
    values.reserve(aligned.size());
    for (const Encoding* m : aligned) {
      values.push_back(m->rawSymbol(s));
    }
    a.n = static_cast<int>(values.size());
    siteEntropy(columnSymbols(values, a.cls, a.path, options, a.binning), a.hRaw, a.hMM,
                a.observed);
    if (group == SiteGroup::Fixed) {
      addTo(r.fixed, a);
    } else if (a.finite) {
      addTo(r.heritable, a);
      auto& bc = r.byClass[a.cls];
      bc.first += a.hmax - a.hRaw;
      bc.second += a.hmax - a.hMM;
    } else {
      addTo(r.heritableUnbounded, a);
    }
    r.sites.push_back(std::move(a));
  }
  return r;
}

// --- History readings ------------------------------------------------------------------------

PathValues searchableValues(const Encoding& e, const std::set<std::string>& searchable) {
  PathValues out;
  for (std::size_t s = 0; s < e.sites.size(); ++s) {
    if (searchable.count(e.sites[s].path)) {
      out.emplace(e.sites[s].path, e.rawSymbol(s));
    }
  }
  return out;
}

int pathHamming(const PathValues& a, const PathValues& b) {
  int d = 0;
  auto ia = a.begin();
  auto ib = b.begin();
  while (ia != a.end() || ib != b.end()) {
    if (ib == b.end() || (ia != a.end() && ia->first < ib->first)) {
      ++d;
      ++ia;
    } else if (ia == a.end() || ib->first < ia->first) {
      ++d;
      ++ib;
    } else {
      d += ia->second != ib->second ? 1 : 0;
      ++ia;
      ++ib;
    }
  }
  return d;
}

Composition composition(const std::vector<PathValues>& members,
                        const std::vector<PathValues>& founders) {
  Composition c;
  c.nearest.assign(founders.size(), 0);
  for (const PathValues& m : members) {
    int best = -1;
    int bestD = 0;
    for (std::size_t f = 0; f < founders.size(); ++f) {
      const int d = pathHamming(m, founders[f]);
      if (best < 0 || d < bestD) {
        best = static_cast<int>(f);
        bestD = d;
      }
    }
    if (best >= 0) {
      ++c.nearest[best];
      c.distance.push_back(bestD);
    }
  }
  return c;
}

Fixation fixation(const std::vector<PathValues>& population, const std::vector<PathValues>& start,
                  const std::vector<PathValues>& founders) {
  Fixation f;
  if (population.empty()) {
    return f;
  }
  for (const auto& [path, v0] : population.front()) {
    bool all = true, one = true;
    for (const PathValues& m : population) {
      const auto it = m.find(path);
      if (it == m.end()) {
        all = false;
        break;
      }
      one = one && it->second == v0;
    }
    if (!all) {
      continue;
    }
    ++f.sites;
    if (!one) {
      continue;
    }
    ++f.fixed;
    std::set<std::uint64_t> atStart;
    for (const PathValues& m : start) {
      const auto it = m.find(path);
      if (it != m.end()) {
        atStart.insert(it->second);
      }
    }
    if (atStart.size() <= 1) {
      continue;
    }
    ++f.polymorphicAtStart;
    std::set<std::uint64_t> founderValues;
    bool foundersAll = true;
    for (const PathValues& m : founders) {
      const auto it = m.find(path);
      if (it == m.end()) {
        foundersAll = false;
      } else {
        founderValues.insert(it->second);
      }
    }
    if (foundersAll && founderValues.size() == 1) {
      ++f.newlyFixedFoundersShared;
      f.newlyFixedAtSharedValue += *founderValues.begin() == v0 ? 1 : 0;
    }
    if (founderValues.count(v0)) {
      ++f.newlyFixedFounderValue;
    } else {
      ++f.newlyFixedNovel;
    }
  }
  return f;
}

// --- Neutral controls ------------------------------------------------------------------------

const char* neutralModeName(NeutralMode m) {
  return m == NeutralMode::WorldCopy ? "world-copy" : "search-ops";
}

std::vector<std::vector<NeutralMember>> neutralRun(const std::vector<NeutralMember>& start,
                                                   const NeutralOptions& o) {
  namespace rnd = engine::core::random;
  std::vector<std::vector<NeutralMember>> gens = {start};
  if (start.empty()) {
    return gens;
  }
  const std::size_t n = start.size();
  std::uint64_t nextId = 0;
  for (const NeutralMember& m : start) {
    nextId = std::max(nextId, m.id + 1);
  }
  constexpr std::uint64_t kSaltNeutral = 0x6e65757472616cULL;  // "neutral"
  harness::nsga2::Bounds bounds;
  for (const harness::SearchGene& g : o.space.genes) {
    bounds.lo.push_back(g.lo);
    bounds.hi.push_back(g.hi);
  }
  for (int g = 1; g <= o.generations; ++g) {
    const std::vector<NeutralMember>& parents = gens.back();
    std::vector<NeutralMember> next;
    if (o.mode == NeutralMode::WorldCopy) {
      const GenomeCopyRates rates = worldCopyRates(o.entropyRate);
      const std::uint64_t genSeed = rnd::derive(rnd::derive(o.seed, kSaltNeutral),
                                                static_cast<std::uint64_t>(g));
      for (std::size_t i = 0; i < n; ++i) {
        Rng pick(rnd::derive(genSeed, 2 * static_cast<std::uint64_t>(i)));
        const NeutralMember& p = parents[static_cast<std::size_t>(
            pick.range(0, static_cast<int>(parents.size()) - 1))];
        Rng copyRng(rnd::derive(genSeed, 2 * static_cast<std::uint64_t>(i) + 1));
        NeutralMember c;
        c.id = nextId++;
        c.parentA = p.id;
        c.born = g;
        c.genome = copyGenomeWithEntropy(p.genome, copyRng, rates);
        c.genome.lineage = PlanLineage{p.genome.lineage.generation + 1, 0, p.genome.lineage.planId};
        normaliseBuildOrder(c.genome);
        next.push_back(std::move(c));
      }
    } else {
      harness::nsga2::Rng rng(harness::nsga2::generationSeed(o.seed, g));
      std::vector<harness::nsga2::Individual> xs;
      std::map<std::uint64_t, const NeutralMember*> byId;
      for (const NeutralMember& p : parents) {
        harness::nsga2::Individual x;
        x.id = p.id;
        x.genes = harness::readGenes(p.genome, o.space);
        x.objectives = {0.0, 0.0};
        x.rank = 0;
        x.crowding = 0.0;  // every parent alike: the tournaments draw uniformly
        xs.push_back(std::move(x));
        byId[p.id] = &p;
      }
      std::vector<harness::nsga2::Individual> kids =
          harness::nsga2::makeOffspring(xs, bounds, o.nsga, n, g, nextId, rng);
      std::vector<NeutralMember> pool = parents;
      for (harness::nsga2::Individual& k : kids) {
        NeutralMember c;
        c.id = k.id;
        c.parentA = k.parentA;
        c.parentB = k.parentB;
        c.born = g;
        std::string e;
        if (!harness::varyIndividual(byId.at(k.parentA)->genome, o.space, k.genes,
                                     o.seedArchitecture, c.genome, &e)) {
          throw std::runtime_error("neutral search-ops: " + e);
        }
        pool.push_back(std::move(c));
      }
      // Survivors uniformly from parents + children (Fisher-Yates on the generation's stream).
      for (std::size_t i = pool.size(); i > 1; --i) {
        std::swap(pool[i - 1], pool[rng.below(i)]);
      }
      pool.resize(n);
      std::sort(pool.begin(), pool.end(),
                [](const NeutralMember& a, const NeutralMember& b) { return a.id < b.id; });
      next = std::move(pool);
    }
    gens.push_back(std::move(next));
  }
  return gens;
}

// --- MODES -----------------------------------------------------------------------------------

void wilson(int k, int n, double& lo, double& hi) {
  if (n <= 0) {
    lo = 0.0;
    hi = 1.0;
    return;
  }
  const double z = 1.959963984540054;
  const double p = static_cast<double>(k) / n;
  const double d = 1.0 + z * z / n;
  const double c = (p + z * z / (2.0 * n)) / d;
  const double h = z * std::sqrt(p * (1.0 - p) / n + z * z / (4.0 * n * n)) / d;
  lo = std::max(0.0, c - h);
  hi = std::min(1.0, c + h);
}

namespace {

double logChoose(int n, int k) {
  if (k < 0 || k > n) {
    return -INFINITY;
  }
  return std::lgamma(n + 1.0) - std::lgamma(k + 1.0) - std::lgamma(n - k + 1.0);
}

// P(X = x) for X ~ Hypergeometric(population N, K successes, n draws).
double hyperPmf(int x, int population, int K, int n) {
  const double l = logChoose(K, x) + logChoose(population - K, n - x) - logChoose(population, n);
  return std::isfinite(l) ? std::exp(l) : 0.0;
}

}  // namespace

void hypergeometricInterval(int k, int n, int population, double confidence, int& lo, int& hi) {
  const double tail = (1.0 - confidence) / 2.0;
  lo = k;
  hi = population - (n - k);
  // Lower end: the smallest K with P(X >= k | K) > tail.
  for (int K = k; K <= population - (n - k); ++K) {
    double p = 0.0;
    for (int x = k; x <= std::min(n, K); ++x) {
      p += hyperPmf(x, population, K, n);
    }
    if (p > tail) {
      lo = K;
      break;
    }
  }
  // Upper end: the largest K with P(X <= k | K) > tail.
  for (int K = population - (n - k); K >= k; --K) {
    double p = 0.0;
    for (int x = std::max(0, n - (population - K)); x <= k; ++x) {
      p += hyperPmf(x, population, K, n);
    }
    if (p > tail) {
      hi = K;
      break;
    }
  }
}

ObjectiveVerdict judgeKnockout(const std::vector<double>& base, const std::vector<double>& ko) {
  ObjectiveVerdict v;
  v.rooms = static_cast<int>(std::min(base.size(), ko.size()));
  double sum = 0.0;
  for (int i = 0; i < v.rooms; ++i) {
    const double d = ko[i] - base[i];
    v.lower += d < 0.0 ? 1 : 0;
    v.higher += d > 0.0 ? 1 : 0;
    sum += d;
  }
  v.meanChange = v.rooms > 0 ? sum / v.rooms : 0.0;
  return v;
}

void tallyModes(ModesResult& r) {
  std::vector<double> bp, bh;
  for (const ModesRoom& m : r.base) {
    bp.push_back(m.progress);
    bh.push_back(m.homeostasis);
  }
  const std::size_t nd = r.deltas.size();
  r.lowersProgress.assign(nd, 0);
  r.lowersHomeostasis.assign(nd, 0);
  r.lowersBoth.assign(nd, 0);
  r.lowersEither.assign(nd, 0);
  r.raisesProgress.assign(nd, 0);
  r.raisesHomeostasis.assign(nd, 0);
  r.changedAnyRoom = 0;
  for (const KnockoutEffect& k : r.effects) {
    const ObjectiveVerdict p = judgeKnockout(bp, k.progress);
    const ObjectiveVerdict h = judgeKnockout(bh, k.homeostasis);
    r.changedAnyRoom += (p.lower + p.higher + h.lower + h.higher) > 0 ? 1 : 0;
    for (std::size_t d = 0; d < nd; ++d) {
      const bool lp = p.lowers(r.deltas[d]), lh = h.lowers(r.deltas[d]);
      r.lowersProgress[d] += lp ? 1 : 0;
      r.lowersHomeostasis[d] += lh ? 1 : 0;
      r.lowersBoth[d] += lp && lh ? 1 : 0;
      r.lowersEither[d] += lp || lh ? 1 : 0;
      r.raisesProgress[d] += p.raises(r.deltas[d]) ? 1 : 0;
      r.raisesHomeostasis[d] += h.raises(r.deltas[d]) ? 1 : 0;
    }
  }
}

std::string resumeHeader(const std::string& settingsHash, const std::string& describe) {
  return "# panel-modes settings_hash=" + settingsHash + " " + describe;
}

bool checkResumeHeader(const std::string& path, const std::string& settingsHash,
                       std::string* why) {
  const auto fail = [&](const std::string& w) {
    if (why != nullptr) {
      *why = w;
    }
    return false;
  };
  std::ifstream in(path);
  if (!in) {
    return fail(path + ": cannot be read");
  }
  std::string first;
  std::getline(in, first);
  if (!first.empty() && first.back() == '\r') {
    first.pop_back();
  }
  const std::string key = "# panel-modes settings_hash=";
  if (first.rfind(key, 0) != 0) {
    return fail(path + ": no settings hash (a detail file from before panel/2, or not a MODES "
                       "detail): refused");
  }
  const std::size_t end = first.find(' ', key.size());
  const std::string got = first.substr(key.size(), end == std::string::npos ? std::string::npos
                                                                             : end - key.size());
  if (got != settingsHash) {
    return fail(path + ": written under settings " + got + ", this sweep's are " + settingsHash +
                " (genome, rooms, objectives, evaluation, gene list or build differ): refused");
  }
  return true;
}

namespace {

ModesRoom runRoom(const Genome& g, const harness::Stage1Params& params, const ModesRoomSpec& spec) {
  ModesRoom r;
  r.room = spec.room;
  r.role = spec.role;
  const auto t0 = std::chrono::steady_clock::now();
  const harness::Stage1Room e =
      harness::evaluateStage1Room(g, params, spec.room, params.worldRate());
  r.milliseconds =
      std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
  r.progress = e.repro.progress.score;
  r.homeostasis = e.parent.score;
  return r;
}

template <typename F>
void parallelFor(std::size_t count, int threads, F&& body) {
  std::atomic<std::size_t> next{0};
  std::vector<std::thread> pool;
  std::mutex m;
  std::string firstError;
  for (int t = 0; t < std::max(1, threads); ++t) {
    pool.emplace_back([&] {
      try {
        for (std::size_t i = next++; i < count; i = next++) {
          body(i);
        }
      } catch (const std::exception& ex) {
        std::lock_guard<std::mutex> lock(m);
        if (firstError.empty()) {
          firstError = ex.what();
        }
        next = count;
      }
    });
  }
  for (std::thread& th : pool) {
    th.join();
  }
  if (!firstError.empty()) {
    throw std::runtime_error(firstError);
  }
}

}  // namespace

ModesResult modes(const Genome& genome, const harness::SearchSpace& space,
                  const ModesOptions& o, const std::map<std::string, KnockoutEffect>& prior,
                  const KnockoutSink& sink) {
  const auto wall0 = std::chrono::steady_clock::now();
  if (o.rooms.empty()) {
    throw std::runtime_error("modes: no rooms");
  }
  ModesResult r;
  r.deltas = o.deltas;
  r.searchable = static_cast<int>(space.genes.size());
  const auto say = [&](const std::string& s) {
    if (o.log) {
      o.log(s);
    }
  };
  const std::size_t nr = o.rooms.size();

  // The unmutated genome in every room, and the first room again (determinism).
  {
    std::vector<ModesRoomSpec> specs = o.rooms;
    specs.push_back(o.rooms.front());
    std::vector<ModesRoom> runs(specs.size());
    parallelFor(specs.size(), o.threads,
                [&](std::size_t i) { runs[i] = runRoom(genome, o.params, specs[i]); });
    r.base.assign(runs.begin(), runs.begin() + static_cast<std::ptrdiff_t>(nr));
    r.baseRepeat = runs.back();
  }
  for (const ModesRoom& m : r.base) {
    say("base room " + std::to_string(m.room) + " (" + m.role + "): progress " +
        numberText(m.progress) + ", homeostasis " + numberText(m.homeostasis) + " (" +
        numberText(m.milliseconds) + " ms)");
  }
  say("repeat of room " + std::to_string(r.baseRepeat.room) + ": " +
      ((r.baseRepeat.progress == r.base.front().progress &&
        r.baseRepeat.homeostasis == r.base.front().homeostasis)
           ? std::string("identical")
           : std::string("DIFFERENT")));

  std::map<std::string, std::string> rules;
  {
    Genome copy = genome;
    for (const harness::GeneEntry& g : harness::catalogGenes(copy, 3)) {
      rules[g.path] = harness::copyRuleName(g.rule);
    }
  }
  // Always a random order, so any prefix of the sweep is a uniform random sample.
  std::vector<std::size_t> order(space.genes.size());
  std::iota(order.begin(), order.end(), 0);
  {
    harness::nsga2::Rng rng(o.sampleSeed);
    for (std::size_t i = order.size(); i > 1; --i) {
      std::swap(order[i - 1], order[rng.below(i)]);
    }
  }
  if (o.sample > 0 && o.sample < static_cast<int>(order.size())) {
    order.resize(static_cast<std::size_t>(o.sample));
  }
  const std::vector<float> before = harness::readGenes(genome, space);
  const std::vector<std::uint8_t> baseBytes = canonicalBytes(genome);
  r.effects.resize(order.size());
  std::vector<double> roomMs(nr, 0.0);
  std::vector<int> roomRuns(nr, 0);
  std::atomic<int> done{0};
  std::mutex logMutex;
  parallelFor(order.size(), o.threads, [&](std::size_t i) {
    const harness::SearchGene& sg = space.genes[order[i]];
    KnockoutEffect& k = r.effects[i];
    if (const auto pr = prior.find(sg.path);
        pr != prior.end() && !pr->second.alreadyNull && pr->second.progress.size() == nr &&
        pr->second.homeostasis.size() == nr) {
      k = pr->second;
      k.resumed = true;
      std::lock_guard<std::mutex> lock(logMutex);
      ++done;
      if (sink) {
        sink(k);
      }
      return;
    }
    k.path = sg.path;
    k.rule = rules.count(sg.path) ? rules.at(sg.path) : "?";
    k.before = before[order[i]];
    harness::SearchSpace one;
    one.genes = {sg};
    Genome g = genome;
    std::string err;
    // The null: 0, clamped to the gene's search range and applied as the search applies a value
    // (levels rounded, axon layouts repaired, 6 decimals).
    if (!harness::applyGenesOnto(g, one, {0.0f}, &err)) {
      throw std::runtime_error("knockout " + sg.path + ": " + err);
    }
    k.null = harness::readGenes(g, one).front();
    k.progress.assign(nr, 0.0);
    k.homeostasis.assign(nr, 0.0);
    std::vector<double> ms(nr, 0.0);
    if (canonicalBytes(g) == baseBytes) {
      k.alreadyNull = true;
      for (std::size_t q = 0; q < nr; ++q) {
        k.progress[q] = r.base[q].progress;
        k.homeostasis[q] = r.base[q].homeostasis;
      }
    } else {
      for (std::size_t q = 0; q < nr; ++q) {
        const ModesRoom m = runRoom(g, o.params, o.rooms[q]);
        k.progress[q] = m.progress;
        k.homeostasis[q] = m.homeostasis;
        ms[q] = m.milliseconds;
        k.milliseconds += m.milliseconds;
      }
    }
    std::lock_guard<std::mutex> lock(logMutex);
    if (!k.alreadyNull) {
      for (std::size_t q = 0; q < nr; ++q) {
        roomMs[q] += ms[q];
        ++roomRuns[q];
      }
    }
    const int d = ++done;
    if (sink) {
      sink(k);
    }
    if (d % 25 == 0 || d == static_cast<int>(order.size())) {
      const double el =
          std::chrono::duration<double>(std::chrono::steady_clock::now() - wall0).count();
      say("knockouts " + std::to_string(d) + " / " + std::to_string(order.size()) + " (" +
          numberText(el) + " s)");
    }
  });
  double ms = 0.0;
  int runs = 0;
  for (const KnockoutEffect& k : r.effects) {
    ++r.tested;
    r.resumed += k.resumed ? 1 : 0;
    r.alreadyNull += k.alreadyNull ? 1 : 0;
  }
  r.evalMsMeanPerRoom.assign(nr, 0.0);
  for (std::size_t q = 0; q < nr; ++q) {
    r.evalMsMeanPerRoom[q] = roomRuns[q] > 0 ? roomMs[q] / roomRuns[q] : 0.0;
    ms += roomMs[q];
    runs += roomRuns[q];
  }
  r.evalMsMean = runs > 0 ? ms / runs : 0.0;
  tallyModes(r);
  r.wallSeconds =
      std::chrono::duration<double>(std::chrono::steady_clock::now() - wall0).count();
  return r;
}

// --- Persistence -----------------------------------------------------------------------------

namespace {

std::vector<std::string> splitCsv(const std::string& line) {
  std::vector<std::string> out;
  std::string cur;
  bool quoted = false;
  for (const char c : line) {
    if (c == '"') {
      quoted = !quoted;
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

}  // namespace

std::vector<LineageRow> readLineage(const std::string& runDir, int& lastGen, std::string* error) {
  std::vector<LineageRow> rows;
  lastGen = -1;
  for (int g = 0;; ++g) {
    char name[32];
    std::snprintf(name, sizeof name, "gen-%04d", g);
    const std::string path = runDir + "/" + name + "/population.csv";
    std::ifstream in(path);
    if (!in) {
      break;
    }
    std::string line;
    std::getline(in, line);
    const std::vector<std::string> head = splitCsv(line);
    const auto col = [&](const std::string& n) {
      const auto it = std::find(head.begin(), head.end(), n);
      return it == head.end() ? -1 : static_cast<int>(it - head.begin());
    };
    const int cg = col("gen"), ci = col("id"), ca = col("parent_a"), cb = col("parent_b"),
              cborn = col("born");
    if (cg < 0 || ci < 0 || ca < 0 || cb < 0 || cborn < 0) {
      if (error != nullptr) {
        *error = path + ": no gen, id, parent_a, parent_b and born columns";
      }
      return {};
    }
    while (std::getline(in, line)) {
      if (line.empty()) {
        continue;
      }
      const std::vector<std::string> f = splitCsv(line);
      LineageRow r;
      r.gen = std::atoi(f[cg].c_str());
      r.id = std::strtoull(f[ci].c_str(), nullptr, 10);
      r.parentA = std::strtoull(f[ca].c_str(), nullptr, 10);
      r.parentB = std::strtoull(f[cb].c_str(), nullptr, 10);
      r.born = std::atoi(f[cborn].c_str());
      rows.push_back(r);
    }
    lastGen = g;
  }
  if (lastGen < 0 && error != nullptr) {
    *error = runDir + ": no gen-0000/population.csv";
  }
  return rows;
}

namespace {

struct LineageIndex {
  std::unordered_map<std::uint64_t, std::vector<std::uint64_t>> children;
  std::vector<std::unordered_set<std::uint64_t>> pop;
  LineageIndex(const std::vector<LineageRow>& rows, int lastGen) : pop(lastGen + 1) {
    std::set<std::pair<std::uint64_t, std::uint64_t>> seen;
    for (const LineageRow& r : rows) {
      if (r.gen >= 0 && r.gen <= lastGen) {
        pop[r.gen].insert(r.id);
      }
      for (const std::uint64_t p : {r.parentA, r.parentB}) {
        if (p != 0 && p != r.id && seen.insert({p, r.id}).second) {
          children[p].push_back(r.id);
        }
      }
    }
  }
  // Every descendant of `id` (through either parent), not `id` itself.
  std::unordered_set<std::uint64_t> descendants(std::uint64_t id) const {
    std::unordered_set<std::uint64_t> out;
    std::vector<std::uint64_t> stack = {id};
    while (!stack.empty()) {
      const std::uint64_t x = stack.back();
      stack.pop_back();
      const auto it = children.find(x);
      if (it == children.end()) {
        continue;
      }
      for (const std::uint64_t c : it->second) {
        if (c != id && out.insert(c).second) {
          stack.push_back(c);
        }
      }
    }
    return out;
  }
  bool presentAt(const std::unordered_set<std::uint64_t>& set, int g) const {
    for (const std::uint64_t x : pop[g]) {
      if (set.count(x)) {
        return true;
      }
    }
    return false;
  }
};

}  // namespace

PersistenceResult persistence(const std::vector<LineageRow>& rows, int lastGen, int t) {
  PersistenceResult r;
  if (lastGen < 0) {
    return r;
  }
  const LineageIndex ix(rows, lastGen);
  r.members.assign(lastGen + 1, 0);
  r.measurable.assign(lastGen + 1, 0);
  r.pass.assign(lastGen + 1, 0);
  for (int g = 0; g <= lastGen; ++g) {
    for (const std::uint64_t id : ix.pop[g]) {
      ++r.members[g];
      if (g + t > lastGen) {
        continue;
      }
      ++r.measurable[g];
      if (ix.presentAt(ix.descendants(id), g + t)) {
        ++r.pass[g];
      }
    }
  }
  return r;
}

int lastDescendantGeneration(const std::vector<LineageRow>& rows, int lastGen, std::uint64_t id) {
  if (lastGen < 0) {
    return -1;
  }
  const LineageIndex ix(rows, lastGen);
  const auto d = ix.descendants(id);
  for (int g = lastGen; g >= 0; --g) {
    if (ix.presentAt(d, g)) {
      return g;
    }
  }
  return -1;
}

// --- The scorecard ---------------------------------------------------------------------------

std::string scorecardHeader() {
  return "record_id,assessed_utc,subject_kind,subject_hash,subject_source,n_members,judge,metric,"
         "value,settings,reference_hash,detail_file,panel_version,encoding_version,build_commit,"
         "build_dirty,build_source_hash,platform,compiler,build_type";
}

std::string csvField(const std::string& s) {
  if (s.find_first_of(",\"\n\r") == std::string::npos) {
    return s;
  }
  std::string out = "\"";
  for (const char c : s) {
    out += c == '"' ? std::string("\"\"") : std::string(1, c);
  }
  return out + "\"";
}

std::string numberText(double v) {
  char buf[40];
  std::snprintf(buf, sizeof buf, "%.10g", v);
  return buf;
}

std::vector<std::pair<std::string, std::string>> buildStamp() {
  return {{"build_commit", stamp::kCommit},
          {"build_dirty", stamp::kDirty},
          {"build_source_hash", stamp::kSourceHash},
          {"platform", stamp::kPlatform},
          {"compiler", stamp::kCompiler},
          {"build_type", stamp::kBuildType}};
}

std::string stateBuild(const std::string& stateTxt) {
  std::ifstream in(stateTxt);
  std::string line;
  while (std::getline(in, line)) {
    if (line.rfind("build_source_hash ", 0) == 0) {
      std::string v = line.substr(18);
      while (!v.empty() && (v.back() == '\r' || v.back() == ' ')) {
        v.pop_back();
      }
      return v.empty() ? std::string("unknown") : v;
    }
  }
  return "unknown";
}

Scorecard::Scorecard(std::string path) : path_(std::move(path)) {
  const std::time_t now = std::time(nullptr);
  std::tm tm{};
#ifdef _WIN32
  gmtime_s(&tm, &now);
#else
  gmtime_r(&now, &tm);
#endif
  char iso[32], compact[32];
  std::strftime(iso, sizeof iso, "%Y-%m-%dT%H:%M:%SZ", &tm);
  std::strftime(compact, sizeof compact, "%Y%m%dT%H%M%SZ", &tm);
  assessedUtc_ = iso;
  std::random_device rd;
  char tail[16];
  std::snprintf(tail, sizeof tail, "%06x", static_cast<unsigned>(rd() & 0xFFFFFFu));
  recordId_ = std::string("r") + compact + "-" + tail;
}

std::string Scorecard::detailPath(const std::string& suffix) const {
  const std::filesystem::path dir = std::filesystem::path(path_).parent_path();
  return (dir / (recordId_ + "_" + suffix + ".csv")).string();
}

bool Scorecard::append(const std::vector<ScoreRow>& rows, std::string* error) {
  const auto fail = [&](const std::string& w) {
    if (error != nullptr) {
      *error = w;
    }
    return false;
  };
  bool fresh = true;
  {
    std::ifstream in(path_, std::ios::binary);
    std::string first;
    if (in && std::getline(in, first)) {
      if (!first.empty() && first.back() == '\r') {
        first.pop_back();
      }
      if (!first.empty()) {
        fresh = false;
        if (first != scorecardHeader()) {
          return fail(path_ + ": not a panel/2 scorecard (its first line is not the header); "
                              "nothing appended");
        }
      }
    }
  }
  const std::filesystem::path dir = std::filesystem::path(path_).parent_path();
  if (!dir.empty()) {
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
  }
  std::ofstream out(path_, std::ios::app | std::ios::binary);
  if (!out) {
    return fail("cannot open " + path_ + " to append");
  }
  if (fresh) {
    out << scorecardHeader() << '\n';
  }
  std::string stampText;
  for (const auto& [k, v] : buildStamp()) {
    (void)k;
    stampText += "," + csvField(v);
  }
  for (const ScoreRow& r : rows) {
    out << csvField(recordId_) << ',' << csvField(assessedUtc_) << ',' << csvField(r.subjectKind)
        << ',' << csvField(r.subjectHash) << ',' << csvField(r.subjectSource) << ','
        << r.nMembers << ',' << csvField(r.judge) << ',' << csvField(r.metric) << ','
        << csvField(r.value) << ',' << csvField(r.settings) << ',' << csvField(r.referenceHash)
        << ',' << csvField(r.detailFile) << ',' << csvField(kPanelVersion) << ','
        << csvField(kEncodingVersion) << stampText << '\n';
  }
  return static_cast<bool>(out) ? true : fail("write failed: " + path_);
}

}  // namespace evolab::panel
