#include "sim/CamperCheckpoint.hpp"

#include "sim/BarrenWorld.hpp"
#include "sim/BuildProgram.hpp"
#include "sim/CellPopulation.hpp"
#include "sim/Energon.hpp"
#include "sim/GenomeIO.hpp"
#include "sim/Organism.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <unordered_map>
#include <utility>
#include <vector>

namespace evolab {

// The checkpoint reads and writes the population's private state (its counters and books).
struct CamperCheckpointAccess {
  static std::vector<Organism>& organisms(CellPopulation& p) { return p.organisms_; }
  static std::uint32_t& nextId(CellPopulation& p) { return p.nextId_; }
  static IdentityCounters& identity(CellPopulation& p) { return p.identity_; }
  static std::unordered_map<std::uint32_t, std::uint64_t>& rootCellOf(CellPopulation& p) {
    return p.rootCellOf_;
  }
  static PopulationEnergyAudit& retired(CellPopulation& p) { return p.retired_; }
};

namespace {

namespace kin = engine::core::kinematics;

// --- A small JSON document (reader side) -----------------------------------------------------

struct J {
  enum class T : std::uint8_t { Null, Bool, Num, Str, Arr, Obj };
  T t = T::Null;
  bool b = false;
  std::string s;  // a number's text, or a string's value
  std::vector<J> a;
  std::vector<std::pair<std::string, J>> o;
  std::size_t begin = 0;  // an object's span in the source text
  std::size_t end = 0;
};

struct CheckpointError : std::runtime_error {
  using std::runtime_error::runtime_error;
};

class Parser {
public:
  explicit Parser(std::string_view text) : t_(text) {}
  J parse() {
    J v = value(0);
    ws();
    if (p_ != t_.size()) {
      fail("trailing text");
    }
    return v;
  }

private:
  [[noreturn]] void fail(const std::string& what) const {
    throw CheckpointError("JSON at byte " + std::to_string(p_) + ": " + what);
  }
  void ws() {
    while (p_ < t_.size() && (t_[p_] == ' ' || t_[p_] == '\n' || t_[p_] == '\r' || t_[p_] == '\t')) {
      ++p_;
    }
  }
  bool lit(std::string_view w) {
    if (t_.substr(p_, w.size()) == w) {
      p_ += w.size();
      return true;
    }
    return false;
  }
  std::string str() {
    if (p_ >= t_.size() || t_[p_] != '"') {
      fail("expected a string");
    }
    ++p_;
    std::string out;
    while (true) {
      if (p_ >= t_.size()) {
        fail("unterminated string");
      }
      const char c = t_[p_++];
      if (c == '"') {
        return out;
      }
      if (c != '\\') {
        out += c;
        continue;
      }
      if (p_ >= t_.size()) {
        fail("bad escape");
      }
      const char e = t_[p_++];
      switch (e) {
        case '"': out += '"'; break;
        case '\\': out += '\\'; break;
        case '/': out += '/'; break;
        case 'b': out += '\b'; break;
        case 'f': out += '\f'; break;
        case 'n': out += '\n'; break;
        case 'r': out += '\r'; break;
        case 't': out += '\t'; break;
        case 'u': {
          if (p_ + 4 > t_.size()) {
            fail("bad \\u escape");
          }
          unsigned cp = 0;
          const auto r = std::from_chars(t_.data() + p_, t_.data() + p_ + 4, cp, 16);
          if (r.ptr != t_.data() + p_ + 4) {
            fail("bad \\u escape");
          }
          p_ += 4;
          if (cp < 0x80) {
            out += static_cast<char>(cp);
          } else if (cp < 0x800) {
            out += static_cast<char>(0xC0 | (cp >> 6));
            out += static_cast<char>(0x80 | (cp & 0x3F));
          } else {
            out += static_cast<char>(0xE0 | (cp >> 12));
            out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
            out += static_cast<char>(0x80 | (cp & 0x3F));
          }
          break;
        }
        default: fail("bad escape");
      }
    }
  }
  J value(int depth) {
    if (depth > 200) {
      fail("nested too deep");
    }
    ws();
    if (p_ >= t_.size()) {
      fail("unexpected end");
    }
    J v;
    const char c = t_[p_];
    if (c == '{') {
      v.t = J::T::Obj;
      v.begin = p_;
      ++p_;
      ws();
      if (p_ < t_.size() && t_[p_] == '}') {
        ++p_;
        v.end = p_;
        return v;
      }
      while (true) {
        ws();
        std::string k = str();
        ws();
        if (p_ >= t_.size() || t_[p_] != ':') {
          fail("expected ':'");
        }
        ++p_;
        J m = value(depth + 1);
        for (const auto& kv : v.o) {
          if (kv.first == k) {
            fail("duplicate key \"" + k + "\"");
          }
        }
        v.o.emplace_back(std::move(k), std::move(m));
        ws();
        if (p_ < t_.size() && t_[p_] == ',') {
          ++p_;
          continue;
        }
        if (p_ < t_.size() && t_[p_] == '}') {
          ++p_;
          v.end = p_;
          return v;
        }
        fail("expected ',' or '}'");
      }
    }
    if (c == '[') {
      v.t = J::T::Arr;
      ++p_;
      ws();
      if (p_ < t_.size() && t_[p_] == ']') {
        ++p_;
        return v;
      }
      while (true) {
        v.a.push_back(value(depth + 1));
        ws();
        if (p_ < t_.size() && t_[p_] == ',') {
          ++p_;
          continue;
        }
        if (p_ < t_.size() && t_[p_] == ']') {
          ++p_;
          return v;
        }
        fail("expected ',' or ']'");
      }
    }
    if (c == '"') {
      v.t = J::T::Str;
      v.s = str();
      return v;
    }
    if (lit("true")) {
      v.t = J::T::Bool;
      v.b = true;
      return v;
    }
    if (lit("false")) {
      v.t = J::T::Bool;
      return v;
    }
    if (lit("null")) {
      return v;
    }
    const std::size_t start = p_;
    while (p_ < t_.size() && (std::isdigit(static_cast<unsigned char>(t_[p_])) || t_[p_] == '-' ||
                              t_[p_] == '+' || t_[p_] == '.' || t_[p_] == 'e' || t_[p_] == 'E')) {
      ++p_;
    }
    if (p_ == start) {
      fail("unexpected character");
    }
    v.t = J::T::Num;
    v.s = std::string(t_.substr(start, p_ - start));
    return v;
  }

  std::string_view t_;
  std::size_t p_ = 0;
};

// --- base64 (bytes) -------------------------------------------------------------------------

constexpr char kB64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

void base64(std::string& out, const std::vector<std::uint8_t>& in) {
  out.reserve(out.size() + (in.size() + 2) / 3 * 4 + 2);
  std::size_t i = 0;
  for (; i + 3 <= in.size(); i += 3) {
    const std::uint32_t v = (in[i] << 16) | (in[i + 1] << 8) | in[i + 2];
    out += kB64[(v >> 18) & 63];
    out += kB64[(v >> 12) & 63];
    out += kB64[(v >> 6) & 63];
    out += kB64[v & 63];
  }
  if (i + 1 == in.size()) {
    const std::uint32_t v = in[i] << 16;
    out += kB64[(v >> 18) & 63];
    out += kB64[(v >> 12) & 63];
    out += "==";
  } else if (i + 2 == in.size()) {
    const std::uint32_t v = (in[i] << 16) | (in[i + 1] << 8);
    out += kB64[(v >> 18) & 63];
    out += kB64[(v >> 12) & 63];
    out += kB64[(v >> 6) & 63];
    out += '=';
  }
}

bool unbase64(const std::string& in, std::vector<std::uint8_t>& out) {
  static const std::array<int, 256> dec = [] {
    std::array<int, 256> d{};
    d.fill(-1);
    for (int i = 0; i < 64; ++i) {
      d[static_cast<unsigned char>(kB64[i])] = i;
    }
    return d;
  }();
  if (in.size() % 4 != 0) {
    return false;
  }
  out.clear();
  out.reserve(in.size() / 4 * 3);
  for (std::size_t i = 0; i < in.size(); i += 4) {
    int q[4];
    int pad = 0;
    for (int k = 0; k < 4; ++k) {
      const char c = in[i + static_cast<std::size_t>(k)];
      if (c == '=' && i + 4 == in.size() && k >= 2) {
        q[k] = 0;
        ++pad;
        continue;
      }
      if (pad > 0) {
        return false;
      }
      q[k] = dec[static_cast<unsigned char>(c)];
      if (q[k] < 0) {
        return false;
      }
    }
    const std::uint32_t v = (q[0] << 18) | (q[1] << 12) | (q[2] << 6) | q[3];
    out.push_back(static_cast<std::uint8_t>(v >> 16));
    if (pad < 2) {
      out.push_back(static_cast<std::uint8_t>((v >> 8) & 255));
    }
    if (pad < 1) {
      out.push_back(static_cast<std::uint8_t>(v & 255));
    }
  }
  return true;
}

// --- Context: the plan table ------------------------------------------------------------------

struct SaveCtx {
  std::unordered_map<const Genome*, int> planOf;
  std::vector<int> planGenome;
  std::unordered_map<std::string, int> textIndex;
  std::vector<const std::string*> texts;
  int genomeIndex(const Genome& g) {
    std::string text = genomeToJson(g);
    const auto it = textIndex.find(text);
    if (it != textIndex.end()) {
      return it->second;
    }
    const int index = static_cast<int>(texts.size());
    const auto ins = textIndex.emplace(std::move(text), index);
    texts.push_back(&ins.first->first);
    return index;
  }
  int planIndex(const Genome* g) {
    const auto it = planOf.find(g);
    if (it != planOf.end()) {
      return it->second;
    }
    const int index = static_cast<int>(planGenome.size());
    planGenome.push_back(genomeIndex(*g));
    planOf.emplace(g, index);
    return index;
  }
};

struct LoadCtx {
  std::string_view text;
  std::vector<std::pair<std::size_t, std::size_t>> genomeSpans;
  std::vector<std::shared_ptr<const Genome>> genomes;  // parsed on first use
  std::vector<std::shared_ptr<const Genome>> plans;
  const Genome& genome(int index, const std::string& path) {
    if (index < 0 || static_cast<std::size_t>(index) >= genomeSpans.size()) {
      throw CheckpointError(path + ": genome index " + std::to_string(index) + " out of range");
    }
    std::shared_ptr<const Genome>& g = genomes[static_cast<std::size_t>(index)];
    if (g == nullptr) {
      const auto [b, e] = genomeSpans[static_cast<std::size_t>(index)];
      auto parsed = std::make_shared<Genome>();
      std::string err;
      if (!genomeFromJson(text.substr(b, e - b), *parsed, &err, false)) {
        throw CheckpointError("genomes[" + std::to_string(index) + "]: " + err);
      }
      g = std::move(parsed);
    }
    return *g;
  }
};

// --- The writer -------------------------------------------------------------------------------

struct Wr {
  std::string& o;
  SaveCtx& c;
  int depth = 0;
  void nl() {
    o += '\n';
    o.append(static_cast<std::size_t>(depth) * 2, ' ');
  }
};

// Custom members (a plan pointer, a value genome, a library, the skeleton scratch, a hash map):
// each a reference wrapper with put (save) and get (load).
struct Rd {
  LoadCtx& c;
  bool before6 = false;  // reading evolab.campers/5: the members of 2026-12-24 may be missing
};

template <typename T>
struct IsStdArray : std::false_type {};
template <typename T, std::size_t N>
struct IsStdArray<std::array<T, N>> : std::true_type {};
template <typename T>
struct IsStdMap : std::false_type {};
template <typename K, typename V>
struct IsStdMap<std::map<K, V>> : std::true_type {};

template <typename T>
concept Custom = requires(const T& v, Wr& w) { v.put(w); };
template <typename T>
concept VectorLike = requires(T& v) {
  typename T::value_type;
  v.push_back(std::declval<typename T::value_type>());
  v.clear();
  v.size();
} && !std::is_same_v<T, std::string>;

// Field lists (declared here, defined below): every member of the struct, in declaration order,
// bound by a structured binding of its exact member count, so a member added to the struct does
// not compile here until it is listed (the census, as GenomeIO's law 3).
// Retired 2026-12-24 (a placenta dies like any cell; D236's withdrawal is gone). The keys stay in
// the format (/6 too), written empty; a /5 file may hold some, and campersFromJson turns each
// withdrawn placenta still in the body into a dying one.
// (A join left mid-withdrawal, its placenta already gone, is not repaired: worlds paused under the
// old rules are not reopened, Paul 2026-12-24.)
struct RetiredWithdrawal {
  std::uint32_t hubNodeId = 0;
  std::uint32_t placentaNodeId = 0;
  std::uint32_t joinAxonId = 0;
};
template <typename F> void fields(F&& f, SkeletonNode& v);
template <typename F> void fields(F&& f, NeuralAxon& v);
template <typename F> void fields(F&& f, SignalPacket& v);
template <typename F> void fields(F&& f, OwnSignal& v);
template <typename F> void fields(F&& f, RegisterTemplate& v);
template <typename F> void fields(F&& f, EnergyRegister& v);
template <typename F> void fields(F&& f, Organism& v);
template <typename F> void fields(F&& f, ColonyAxon& v);
template <typename F> void fields(F&& f, StemLocusSpec& v);
template <typename F> void fields(F&& f, StemBindRecord& v);
template <typename F> void fields(F&& f, StemChainRecord& v);
template <typename F> void fields(F&& f, StemAssemblyPlan& v);
template <typename F> void fields(F&& f, LocusGenes& v);
template <typename F> void fields(F&& f, AxonGenes& v);
template <typename F> void fields(F&& f, JoinGenes& v);
template <typename F> void fields(F&& f, PlacentaGenes& v);
template <typename F> void fields(F&& f, FruitingGenes& v);
template <typename F> void fields(F&& f, BudState& v);
template <typename F> void fields(F&& f, build::BuildHead& v);
template <typename F> void fields(F&& f, build::MachineState& v);
template <typename F> void fields(F&& f, RetiredWithdrawal& v);
template <typename F> void fields(F&& f, BudSac& v);
template <typename F> void fields(F&& f, EmissionParcel& v);
template <typename F> void fields(F&& f, Organism::QueuedImpulse& v);
template <typename F> void fields(F&& f, kin::ArticulatedBodyState& v);
template <typename F> void fields(F&& f, kin::ForwardKinematicsScratch& v);
template <typename F> void fields(F&& f, kin::ArticulatedBodyState::ExternalMove& v);
template <typename F> void fields(F&& f, IdentityCounters& v);
template <typename F> void fields(F&& f, PopulationEnergyAudit& v);

template <typename T>
void put(Wr& w, const T& v);

void putFloat(std::string& o, float v) {
  if (!std::isfinite(v)) {
    std::uint32_t bits = 0;
    std::memcpy(&bits, &v, sizeof bits);
    char buf[24];
    std::snprintf(buf, sizeof buf, "\"f32:%08x\"", bits);
    o += buf;
    return;
  }
  char buf[64];
  const auto r = std::to_chars(buf, buf + sizeof buf, v);
  o.append(buf, r.ptr);
}

void putDouble(std::string& o, double v) {
  if (!std::isfinite(v)) {
    std::uint64_t bits = 0;
    std::memcpy(&bits, &v, sizeof bits);
    char buf[32];
    std::snprintf(buf, sizeof buf, "\"f64:%016llx\"", static_cast<unsigned long long>(bits));
    o += buf;
    return;
  }
  char buf[64];
  const auto r = std::to_chars(buf, buf + sizeof buf, v);
  o.append(buf, r.ptr);
}

template <typename T>
void put(Wr& w, const T& v) {
  std::string& o = w.o;
  if constexpr (Custom<T>) {
    v.put(w);
  } else if constexpr (std::is_same_v<T, bool>) {
    o += v ? "true" : "false";
  } else if constexpr (std::is_enum_v<T>) {
    o += std::to_string(static_cast<long long>(static_cast<std::underlying_type_t<T>>(v)));
  } else if constexpr (std::is_integral_v<T>) {
    char buf[32];
    const auto r = std::to_chars(buf, buf + sizeof buf, v);
    o.append(buf, r.ptr);
  } else if constexpr (std::is_same_v<T, float>) {
    putFloat(o, v);
  } else if constexpr (std::is_same_v<T, double>) {
    putDouble(o, v);
  } else if constexpr (std::is_same_v<T, std::vector<std::uint8_t>>) {
    o += '"';
    base64(o, v);
    o += '"';
  } else if constexpr (IsStdMap<T>::value) {
    o += '[';
    bool first = true;
    for (const auto& [k, m] : v) {
      if (!first) {
        o += ',';
      }
      first = false;
      o += '[';
      put(w, k);
      o += ',';
      put(w, m);
      o += ']';
    }
    o += ']';
  } else if constexpr (VectorLike<T> || IsStdArray<T>::value) {
    using E = std::remove_cvref_t<decltype(*std::begin(v))>;
    constexpr bool objects = std::is_class_v<E> && !VectorLike<E> && !IsStdArray<E>::value &&
                             !std::is_same_v<E, std::vector<std::uint8_t>>;
    o += '[';
    bool first = true;
    ++w.depth;
    for (const auto& e : v) {
      if (!first) {
        o += ',';
      }
      first = false;
      if constexpr (objects) {
        w.nl();
      }
      put(w, e);
    }
    --w.depth;
    if (objects && !first) {
      w.nl();
    }
    o += ']';
  } else {
    o += '{';
    bool first = true;
    ++w.depth;
    fields(
        [&](const char* key, auto& m) {
          if (!first) {
            o += ',';
          }
          first = false;
          w.nl();
          o += '"';
          o += key;
          o += "\":";
          put(w, m);
        },
        const_cast<T&>(v));
    --w.depth;
    w.nl();
    o += '}';
  }
}

// --- The reader -------------------------------------------------------------------------------

[[noreturn]] void bad(const std::string& path, const std::string& what) {
  throw CheckpointError(path + ": " + what);
}

template <typename T>
void get(const J& j, T& v, Rd& r, const std::string& path);

float getFloat(const J& j, const std::string& path) {
  if (j.t == J::T::Str && j.s.size() == 12 && j.s.rfind("f32:", 0) == 0) {
    std::uint32_t bits = 0;
    const auto res = std::from_chars(j.s.data() + 4, j.s.data() + j.s.size(), bits, 16);
    if (res.ptr != j.s.data() + j.s.size()) {
      bad(path, "bad float bits");
    }
    float v = 0.0f;
    std::memcpy(&v, &bits, sizeof v);
    return v;
  }
  if (j.t != J::T::Num) {
    bad(path, "expected a number");
  }
  float v = 0.0f;
  const auto res = std::from_chars(j.s.data(), j.s.data() + j.s.size(), v);
  if (res.ec != std::errc() || res.ptr != j.s.data() + j.s.size()) {
    bad(path, "bad float \"" + j.s + "\"");
  }
  return v;
}

double getDouble(const J& j, const std::string& path) {
  if (j.t == J::T::Str && j.s.size() == 20 && j.s.rfind("f64:", 0) == 0) {
    std::uint64_t bits = 0;
    const auto res = std::from_chars(j.s.data() + 4, j.s.data() + j.s.size(), bits, 16);
    if (res.ptr != j.s.data() + j.s.size()) {
      bad(path, "bad double bits");
    }
    double v = 0.0;
    std::memcpy(&v, &bits, sizeof v);
    return v;
  }
  if (j.t != J::T::Num) {
    bad(path, "expected a number");
  }
  double v = 0.0;
  const auto res = std::from_chars(j.s.data(), j.s.data() + j.s.size(), v);
  if (res.ec != std::errc() || res.ptr != j.s.data() + j.s.size()) {
    bad(path, "bad double \"" + j.s + "\"");
  }
  return v;
}

template <typename I>
I getInt(const J& j, const std::string& path) {
  if (j.t != J::T::Num) {
    bad(path, "expected an integer");
  }
  I v{};
  const auto res = std::from_chars(j.s.data(), j.s.data() + j.s.size(), v);
  if (res.ec != std::errc() || res.ptr != j.s.data() + j.s.size()) {
    bad(path, "bad integer \"" + j.s + "\"");
  }
  return v;
}

template <typename T>
void get(const J& j, T& v, Rd& r, const std::string& path) {
  if constexpr (Custom<T>) {
    v.get(j, r, path);
  } else if constexpr (std::is_same_v<T, bool>) {
    if (j.t != J::T::Bool) {
      bad(path, "expected true or false");
    }
    v = j.b;
  } else if constexpr (std::is_enum_v<T>) {
    v = static_cast<T>(getInt<std::underlying_type_t<T>>(j, path));
  } else if constexpr (std::is_integral_v<T>) {
    v = getInt<T>(j, path);
  } else if constexpr (std::is_same_v<T, float>) {
    v = getFloat(j, path);
  } else if constexpr (std::is_same_v<T, double>) {
    v = getDouble(j, path);
  } else if constexpr (std::is_same_v<T, std::vector<std::uint8_t>>) {
    if (j.t != J::T::Str || !unbase64(j.s, v)) {
      bad(path, "expected base64 bytes");
    }
  } else if constexpr (IsStdMap<T>::value) {
    if (j.t != J::T::Arr) {
      bad(path, "expected an array of pairs");
    }
    v.clear();
    for (std::size_t i = 0; i < j.a.size(); ++i) {
      const J& p = j.a[i];
      const std::string at = path + "[" + std::to_string(i) + "]";
      if (p.t != J::T::Arr || p.a.size() != 2) {
        bad(at, "expected a [key, value] pair");
      }
      typename T::key_type k{};
      typename T::mapped_type m{};
      get(p.a[0], k, r, at);
      get(p.a[1], m, r, at);
      if (!v.emplace(std::move(k), std::move(m)).second) {
        bad(at, "duplicate key");
      }
    }
  } else if constexpr (IsStdArray<T>::value) {
    if (j.t != J::T::Arr || j.a.size() != v.size()) {
      bad(path, "expected an array of " + std::to_string(v.size()));
    }
    for (std::size_t i = 0; i < v.size(); ++i) {
      get(j.a[i], v[i], r, path + "[" + std::to_string(i) + "]");
    }
  } else if constexpr (VectorLike<T>) {
    if (j.t != J::T::Arr) {
      bad(path, "expected an array");
    }
    v.clear();
    v.resize(j.a.size());
    for (std::size_t i = 0; i < j.a.size(); ++i) {
      get(j.a[i], v[i], r, path + "[" + std::to_string(i) + "]");
    }
  } else {
    if (j.t != J::T::Obj) {
      bad(path, "expected an object");
    }
    std::size_t i = 0;
    fields(
        [&](const char* key, auto& m) {
          if (i >= j.o.size() || j.o[i].first != key) {
            // Members added on 2026-12-24 (the read head): a /5 checkpoint from before them loads
            // with no organ and no strand.
            if constexpr (std::is_same_v<std::decay_t<decltype(m)>, std::int32_t>) {
              if (r.before6 && std::strcmp(key, "headStrand") == 0) {
                m = kNoHeadStrand;
                return;
              }
            }
            if (r.before6 && std::strcmp(key, "readHead") == 0) {
              return;
            }
            bad(path, std::string("expected key \"") + key + "\" at position " +
                          std::to_string(i) +
                          (i < j.o.size() ? " (found \"" + j.o[i].first + "\")" : " (missing)"));
          }
          get(j.o[i].second, m, r, path + "." + key);
          ++i;
        },
        v);
    if (i != j.o.size()) {
      bad(path, "unknown key \"" + j.o[i].first + "\"");
    }
  }
}

// --- Custom members -----------------------------------------------------------------------------

// A cell's or a bud's plan: an index into "plans" (null: none). Cells that shared one pointer
// share one again after a load.
struct PlanRef {
  std::shared_ptr<const Genome>* p;
  void put(Wr& w) const {
    if (*p == nullptr) {
      w.o += "null";
      return;
    }
    w.o += std::to_string(w.c.planIndex(p->get()));
  }
  void get(const J& j, Rd& r, const std::string& path) const {
    if (j.t == J::T::Null) {
      p->reset();
      return;
    }
    const int i = getInt<int>(j, path);
    if (i < 0 || static_cast<std::size_t>(i) >= r.c.plans.size()) {
      bad(path, "plan index out of range");
    }
    *p = r.c.plans[static_cast<std::size_t>(i)];
  }
};

// A genome held by value (a bud's genome): an index into "genomes".
struct GenomeRef {
  Genome* g;
  void put(Wr& w) const { w.o += std::to_string(w.c.genomeIndex(*g)); }
  void get(const J& j, Rd& r, const std::string& path) const {
    *g = r.c.genome(getInt<int>(j, path), path);
  }
};

// A bud's parts library (made from the bud's genome when its head started): the genome it was
// made from, an index into "genomes" (null: none). Rebuilt on load by partsLibraryFromGenome,
// which reads nothing else.
struct LibraryRef {
  std::shared_ptr<const build::PartsLibrary>* p;
  void put(Wr& w) const {
    if (*p == nullptr || (*p)->genome == nullptr) {
      if (*p != nullptr) {
        throw std::invalid_argument("checkpoint: a parts library without its genome");
      }
      w.o += "null";
      return;
    }
    w.o += std::to_string(w.c.genomeIndex(*(*p)->genome));
  }
  void get(const J& j, Rd& r, const std::string& path) const {
    if (j.t == J::T::Null) {
      p->reset();
      return;
    }
    const Genome& g = r.c.genome(getInt<int>(j, path), path);
    *p = std::make_shared<const build::PartsLibrary>(build::partsLibraryFromGenome(g));
  }
};

// The kinematic skeleton kept between updateKinematics and the next syncKinematicsPose (it can
// outlive a tick): its root and its joints, each with its constraint. Rebuilt by buildFromBones
// over the joints in order (a joint's parent is always before it), then every joint's values set.
struct SkeletonJoint {
  std::uint32_t nodeId = 0;
  int parentIndex = -1;
  float bindLocalYaw = 0.0f;
  float restLength = 0.0f;
  float minLocalYaw = 0.0f;
  float maxLocalYaw = 0.0f;
  float stiffness = 0.0f;
};
template <typename F>
void fields(F&& f, SkeletonJoint& v) {
  auto& [nodeId, parentIndex, bindLocalYaw, restLength, minLocalYaw, maxLocalYaw, stiffness] = v;
  f("nodeId", nodeId);
  f("parentIndex", parentIndex);
  f("bindLocalYaw", bindLocalYaw);
  f("restLength", restLength);
  f("minLocalYaw", minLocalYaw);
  f("maxLocalYaw", maxLocalYaw);
  f("stiffness", stiffness);
}
struct SkeletonDump {
  std::uint32_t rootNodeId = 0;
  std::vector<SkeletonJoint> joints;
};
template <typename F>
void fields(F&& f, SkeletonDump& v) {
  auto& [rootNodeId, joints] = v;
  f("rootNodeId", rootNodeId);
  f("joints", joints);
}
struct SkeletonRef {
  kin::KinematicSkeleton* s;
  void put(Wr& w) const {
    static_assert(sizeof(kin::KinematicSkeleton::Joint) ==
                      sizeof(std::uint32_t) + sizeof(int) + 2 * sizeof(float) +
                          sizeof(kin::JointConstraint),
                  "KinematicSkeleton::Joint changed: update the checkpoint");
    SkeletonDump d;
    d.rootNodeId = s->rootNodeId();
    for (std::size_t i = 0; i < s->jointCount(); ++i) {
      const kin::KinematicSkeleton::Joint& j = s->joint(i);
      d.joints.push_back({j.nodeId, j.parentIndex, j.bindLocalYaw, j.restLength,
                          j.constraint.minLocalYaw, j.constraint.maxLocalYaw,
                          j.constraint.stiffness});
    }
    ::evolab::put(w, d);
  }
  void get(const J& j, Rd& r, const std::string& path) const {
    SkeletonDump d;
    ::evolab::get(j, d, r, path);
    if (d.joints.empty()) {
      // No joints: a default skeleton, or one moved from (takeKinematicsSkeleton) that keeps its
      // root id with its joints gone. Never read while its valid flag is off; restored as it was
      // (a skeleton of the root alone, moved from).
      kin::KinematicSkeleton built = kin::KinematicSkeleton::buildFromBones({}, d.rootNodeId);
      kin::KinematicSkeleton taken = std::move(built);
      (void)taken;
      *s = std::move(built);
      if (s->jointCount() != 0 || s->rootNodeId() != d.rootNodeId) {
        *s = kin::KinematicSkeleton();
      }
      return;
    }
    std::vector<kin::KinematicBone> bones;
    for (std::size_t i = 1; i < d.joints.size(); ++i) {
      const SkeletonJoint& sj = d.joints[i];
      if (sj.parentIndex < 0 || static_cast<std::size_t>(sj.parentIndex) >= i) {
        bad(path, "joint " + std::to_string(i) + ": parent not before it");
      }
      kin::KinematicBone b;
      b.parentNodeId = d.joints[static_cast<std::size_t>(sj.parentIndex)].nodeId;
      b.childNodeId = sj.nodeId;
      b.restLength = sj.restLength;
      b.jointAngle = sj.bindLocalYaw;
      bones.push_back(b);
    }
    if (d.joints[0].nodeId != d.rootNodeId || d.joints[0].parentIndex != -1) {
      bad(path, "joint 0 is not the root");
    }
    *s = kin::KinematicSkeleton::buildFromBones(bones, d.rootNodeId);
    if (s->jointCount() != d.joints.size()) {
      bad(path, "the joints do not rebuild one tree");
    }
    for (std::size_t i = 0; i < d.joints.size(); ++i) {
      kin::KinematicSkeleton::Joint& jt = s->joint(i);
      const SkeletonJoint& sj = d.joints[i];
      if (jt.nodeId != sj.nodeId || jt.parentIndex != sj.parentIndex) {
        bad(path, "joint " + std::to_string(i) + " rebuilt out of order");
      }
      jt.bindLocalYaw = sj.bindLocalYaw;
      jt.restLength = sj.restLength;
      jt.constraint.minLocalYaw = sj.minLocalYaw;
      jt.constraint.maxLocalYaw = sj.maxLocalYaw;
      jt.constraint.stiffness = sj.stiffness;
    }
  }
};

// The body collision workspace: only what carries from one step to the next (the start pose and
// frame); the colliders, pairs and contacts are rebuilt by every step.
struct CollisionStartRef {
  kin::BodyCollisionScratch* s;
  struct Dump {
    std::vector<std::uint32_t> startId;
    std::vector<float> startX;
    std::vector<float> startZ;
    bool hasStart = false;
    std::uint32_t startFrameNodeId = 0;
    float startFrameX = 0.0f;
    float startFrameZ = 0.0f;
    float startFrameYaw = 0.0f;
    bool hasStartFrame = false;
  };
  void put(Wr& w) const {
    Dump d{s->startId, s->startX, s->startZ, s->hasStart, s->startFrameNodeId,
           s->startFrameX, s->startFrameZ, s->startFrameYaw, s->hasStartFrame};
    ::evolab::put(w, d);
  }
  void get(const J& j, Rd& r, const std::string& path) const {
    Dump d;
    ::evolab::get(j, d, r, path);
    *s = kin::BodyCollisionScratch{};
    s->startId = std::move(d.startId);
    s->startX = std::move(d.startX);
    s->startZ = std::move(d.startZ);
    s->hasStart = d.hasStart;
    s->startFrameNodeId = d.startFrameNodeId;
    s->startFrameX = d.startFrameX;
    s->startFrameZ = d.startFrameZ;
    s->startFrameYaw = d.startFrameYaw;
    s->hasStartFrame = d.hasStartFrame;
  }
};
template <typename F>
void fields(F&& f, CollisionStartRef::Dump& v) {
  auto& [startId, startX, startZ, hasStart, startFrameNodeId, startFrameX, startFrameZ,
         startFrameYaw, hasStartFrame] = v;
  f("startId", startId);
  f("startX", startX);
  f("startZ", startZ);
  f("hasStart", hasStart);
  f("startFrameNodeId", startFrameNodeId);
  f("startFrameX", startFrameX);
  f("startFrameZ", startFrameZ);
  f("startFrameYaw", startFrameYaw);
  f("hasStartFrame", hasStartFrame);
}

// The population's root cell of each organism id (findByLineage), sorted by id.
struct RootCellRef {
  std::unordered_map<std::uint32_t, std::uint64_t>* m;
  void put(Wr& w) const {
    const std::map<std::uint32_t, std::uint64_t> sorted(m->begin(), m->end());
    ::evolab::put(w, sorted);
  }
  void get(const J& j, Rd& r, const std::string& path) const {
    std::map<std::uint32_t, std::uint64_t> sorted;
    ::evolab::get(j, sorted, r, path);
    m->clear();
    m->insert(sorted.begin(), sorted.end());
  }
};

// --- Field lists ----------------------------------------------------------------------------

template <typename F>
void fields(F&& f, SignalPacket& v) {
  auto& [word, valid, tick] = v;
  f("word", word);
  f("valid", valid);
  f("tick", tick);
}

template <typename F>
void fields(F&& f, OwnSignal& v) {
  auto& [width, code] = v;
  f("width", width);
  f("code", code);
}

template <typename F>
void fields(F&& f, RegisterTemplate& v) {
  auto& [expected, care, drive, emission] = v;
  f("expected", expected);
  f("care", care);
  f("drive", drive);
  f("emission", emission);
}

template <typename F>
void fields(F&& f, EnergyRegister& v) {
  auto& [templates] = v;
  f("templates", templates);
}

template <typename F>
void fields(F&& f, SkeletonNode& v) {
  auto& [id, uid, lineageOrganismId, neuron, alive, deathStage, dyingTemplate, dyingMovedBytes, worldX, worldY,
         worldZ, store, tankBytes, ateThisTick, tasteSalience, lastEmitted, perceptIntensity,
         perceptConfidence, perceptDiurnalConfidence, perceptSunIntensity, coneSolidShare,
         touchReading, actuatorResistance, basalArrearsTicks, activationBias, senseThresholds,
         energyRegister, tasteRadiusFactor, senseConeDirection, senseConeHalfAngle,
         senseConeRangeFactor, biteBytesGene, cellGraceGene, selfWeight, socketTypes,
         socketFrameTurn, socketHand, startingStoreGene, placentaStoreCapacity, storeCeiling,
         registerUpkeepPaidTotal, lastTemplate, lastMatch, levelBitsFlipped, valveBitsFlipped,
         changeCostPaidTotal, tasteUpkeepPaidTotal, activation, debtBytes, energyMean,
         energyMeanPrimed, selfMeanPrimed, selfSenseMean, emissionPhase, ledgerIngested,
         ledgerAxonIn, ledgerAxonOut, ledgerSpent, ledgerReleased, ledgerBirthIn, ledgerBirthOut,
         ledgerGraftIn, ledgerGraftOut, ledgerDiscarded, ledgerBuiltOut, structuralMass, plan,
         ledgerStructureIn, ledgerStructureOut, storeBytesPriorTick, conveyInBytesTotal, readHead] = v;
  f("id", id);
  f("uid", uid);
  f("lineageOrganismId", lineageOrganismId);
  f("neuron", neuron);
  f("alive", alive);
  f("deathStage", deathStage);
  f("dyingTemplate", dyingTemplate);
  f("dyingMovedBytes", dyingMovedBytes);
  f("worldX", worldX);
  f("worldY", worldY);
  f("worldZ", worldZ);
  f("store", store);
  f("tankBytes", tankBytes);
  f("ateThisTick", ateThisTick);
  f("tasteSalience", tasteSalience);
  f("lastEmitted", lastEmitted);
  f("perceptIntensity", perceptIntensity);
  f("perceptConfidence", perceptConfidence);
  f("perceptDiurnalConfidence", perceptDiurnalConfidence);
  f("perceptSunIntensity", perceptSunIntensity);
  f("coneSolidShare", coneSolidShare);
  f("touchReading", touchReading);
  f("actuatorResistance", actuatorResistance);
  f("basalArrearsTicks", basalArrearsTicks);
  f("activationBias", activationBias);
  f("senseThresholds", senseThresholds);
  f("energyRegister", energyRegister);
  f("tasteRadiusFactor", tasteRadiusFactor);
  f("senseConeDirection", senseConeDirection);
  f("senseConeHalfAngle", senseConeHalfAngle);
  f("senseConeRangeFactor", senseConeRangeFactor);
  f("biteBytesGene", biteBytesGene);
  f("cellGraceGene", cellGraceGene);
  f("selfWeight", selfWeight);
  f("socketTypes", socketTypes);
  f("socketFrameTurn", socketFrameTurn);
  f("socketHand", socketHand);
  f("startingStoreGene", startingStoreGene);
  f("stemStoreCapacity", placentaStoreCapacity);  // the key it was first written under
  f("storeCeiling", storeCeiling);
  f("registerUpkeepPaidTotal", registerUpkeepPaidTotal);
  f("lastTemplate", lastTemplate);
  f("lastMatch", lastMatch);
  f("levelBitsFlipped", levelBitsFlipped);
  f("valveBitsFlipped", valveBitsFlipped);
  f("changeCostPaidTotal", changeCostPaidTotal);
  f("tasteUpkeepPaidTotal", tasteUpkeepPaidTotal);
  f("activation", activation);
  f("debtBytes", debtBytes);
  f("energyMean", energyMean);
  f("energyMeanPrimed", energyMeanPrimed);
  f("selfMeanPrimed", selfMeanPrimed);
  f("selfSenseMean", selfSenseMean);
  f("emissionPhase", emissionPhase);
  f("ledgerIngested", ledgerIngested);
  f("ledgerAxonIn", ledgerAxonIn);
  f("ledgerAxonOut", ledgerAxonOut);
  f("ledgerSpent", ledgerSpent);
  f("ledgerReleased", ledgerReleased);
  f("ledgerBirthIn", ledgerBirthIn);
  f("ledgerBirthOut", ledgerBirthOut);
  f("ledgerGraftIn", ledgerGraftIn);
  f("ledgerGraftOut", ledgerGraftOut);
  f("ledgerDiscarded", ledgerDiscarded);
  f("ledgerBuiltOut", ledgerBuiltOut);
  f("structuralMass", structuralMass);
  PlanRef planRef{&plan};
  f("plan", planRef);
  f("ledgerStructureIn", ledgerStructureIn);
  f("ledgerStructureOut", ledgerStructureOut);
  f("storeBytesPriorTick", storeBytesPriorTick);
  f("conveyInBytesTotal", conveyInBytesTotal);
  f("readHead", readHead);
}

template <typename F>
void fields(F&& f, NeuralAxon& v) {
  auto& [id, uid, srcNodeId, dstNodeId, pendingSend, lastReceived, lastSentWord, layout,
         uncappedNodeId, uncappedWorldX, uncappedWorldZ, uncappedNeuronTypeRaw,
         transitArrearsTicks, placentaJoin, boneRestLength, boneReach, growing, everJoined,
         lastRetractedBytes, growthShare, boneAngle, boneMuscle, srcSocket, dstSocket,
         structuralMass, believeWeight, believeWeightGene, believeLearnRate, ruleA, ruleB, ruleC,
         ruleD, eligibility, preMean, preMeanPrimed, senseWeight, senseEligibility, senseMean,
         feedWeight, feedWeightGene, feedLearnRate, lastCarriedBytes, lastDeliveredBytes,
         lastGrowthBytes, lastBandwidthBytes, lastDrive, upkeepDebtBytes, upkeepGraceGene] = v;
  f("id", id);
  f("uid", uid);
  f("srcNodeId", srcNodeId);
  f("dstNodeId", dstNodeId);
  f("pendingSend", pendingSend);
  f("lastReceived", lastReceived);
  f("lastSentWord", lastSentWord);
  f("layout", layout);
  f("uncappedNodeId", uncappedNodeId);
  f("uncappedWorldX", uncappedWorldX);
  f("uncappedWorldZ", uncappedWorldZ);
  f("uncappedNeuronTypeRaw", uncappedNeuronTypeRaw);
  f("transitArrearsTicks", transitArrearsTicks);
  f("placentaJoin", placentaJoin);
  f("boneRestLength", boneRestLength);
  f("boneReach", boneReach);
  f("growing", growing);
  f("everJoined", everJoined);
  bool withdrawing = false;  // retired (RetiredWithdrawal)
  f("withdrawing", withdrawing);
  f("lastRetractedBytes", lastRetractedBytes);
  f("growthShare", growthShare);
  f("boneAngle", boneAngle);
  f("boneMuscle", boneMuscle);
  f("srcSocket", srcSocket);
  f("dstSocket", dstSocket);
  f("structuralMass", structuralMass);
  f("believeWeight", believeWeight);
  f("believeWeightGene", believeWeightGene);
  f("believeLearnRate", believeLearnRate);
  f("ruleA", ruleA);
  f("ruleB", ruleB);
  f("ruleC", ruleC);
  f("ruleD", ruleD);
  f("eligibility", eligibility);
  f("preMean", preMean);
  f("preMeanPrimed", preMeanPrimed);
  f("senseWeight", senseWeight);
  f("senseEligibility", senseEligibility);
  f("senseMean", senseMean);
  f("feedWeight", feedWeight);
  f("feedWeightGene", feedWeightGene);
  f("feedLearnRate", feedLearnRate);
  f("lastCarriedBytes", lastCarriedBytes);
  f("lastDeliveredBytes", lastDeliveredBytes);
  f("lastGrowthBytes", lastGrowthBytes);
  f("lastBandwidthBytes", lastBandwidthBytes);
  f("lastDrive", lastDrive);
  f("upkeepDebtBytes", upkeepDebtBytes);
  f("upkeepGraceGene", upkeepGraceGene);
}

template <typename F>
void fields(F&& f, ColonyAxon& v) {
  auto& [targetOrganismId, trust] = v;
  f("targetOrganismId", targetOrganismId);
  f("trust", trust);
}

template <typename F>
void fields(F&& f, StemLocusSpec& v) {
  auto& [nodeId, type] = v;
  f("nodeId", nodeId);
  f("type", type);
}

template <typename F>
void fields(F&& f, StemBindRecord& v) {
  auto& [hubNodeId, peripheralNodeId, hubSlot, peripheralFace, restLength, muscleBundle] = v;
  f("hubNodeId", hubNodeId);
  f("peripheralNodeId", peripheralNodeId);
  f("hubSlot", hubSlot);
  f("peripheralFace", peripheralFace);
  f("restLength", restLength);
  f("muscleBundle", muscleBundle);
}

template <typename F>
void fields(F&& f, StemChainRecord& v) {
  auto& [parentNodeId, childNodeId, segmentAngleOffset, restLength, muscleBundle] = v;
  f("parentNodeId", parentNodeId);
  f("childNodeId", childNodeId);
  f("segmentAngleOffset", segmentAngleOffset);
  f("restLength", restLength);
  f("muscleBundle", muscleBundle);
}

template <typename F>
void fields(F&& f, StemAssemblyPlan& v) {
  auto& [loci, binds, chains] = v;
  f("loci", loci);
  f("binds", binds);
  f("chains", chains);
}

template <typename F>
void fields(F&& f, LocusGenes& v) {
  auto& [locusId, activationBias, tasteRadiusFactor, senseConeDirection, senseConeHalfAngle,
         senseConeRangeFactor, energyRegister, socketTypes, startingStore, biteBytes,
         cellGraceGene, selfWeight, senseThresholds, storeCeiling] = v;
  f("locusId", locusId);
  f("activationBias", activationBias);
  f("tasteRadiusFactor", tasteRadiusFactor);
  f("senseConeDirection", senseConeDirection);
  f("senseConeHalfAngle", senseConeHalfAngle);
  f("senseConeRangeFactor", senseConeRangeFactor);
  f("energyRegister", energyRegister);
  f("socketTypes", socketTypes);
  f("startingStore", startingStore);
  f("biteBytes", biteBytes);
  f("cellGraceGene", cellGraceGene);
  f("selfWeight", selfWeight);
  f("senseThresholds", senseThresholds);
  f("storeCeiling", storeCeiling);
}

template <typename F>
void fields(F&& f, AxonGenes& v) {
  auto& [srcLocusId, dstLocusId, believeWeightGene, believeLearnRate, ruleA, ruleB, ruleC, ruleD,
         feedWeightGene, feedLearnRate, upkeepGraceGene, boneRestLength, boneMuscle, srcSocket,
         dstSocket, layout, growthShare] = v;
  f("srcLocusId", srcLocusId);
  f("dstLocusId", dstLocusId);
  f("believeWeightGene", believeWeightGene);
  f("believeLearnRate", believeLearnRate);
  f("ruleA", ruleA);
  f("ruleB", ruleB);
  f("ruleC", ruleC);
  f("ruleD", ruleD);
  f("feedWeightGene", feedWeightGene);
  f("feedLearnRate", feedLearnRate);
  f("upkeepGraceGene", upkeepGraceGene);
  f("boneRestLength", boneRestLength);
  f("boneMuscle", boneMuscle);
  f("srcSocket", srcSocket);
  f("dstSocket", dstSocket);
  f("layout", layout);
  f("growthShare", growthShare);
}

template <typename F>
void fields(F&& f, JoinGenes& v) {
  auto& [exitSocket, axon] = v;
  f("exitSocket", exitSocket);
  f("axon", axon);
}

template <typename F>
void fields(F&& f, PlacentaGenes& v) {
  auto& [storeCapacity, cell, cordAxon, headStrand] = v;
  f("storeCapacity", storeCapacity);
  f("cell", cell);
  f("cord", cordAxon);
  f("headStrand", headStrand);
}

template <typename F>
void fields(F&& f, FruitingGenes& v) {
  auto& [join, placenta, buildOrder] = v;
  f("join", join);
  f("placenta", placenta);
  f("buildOrder", buildOrder);
}

template <typename F>
void fields(F&& f, build::BuildHead& v) {
  auto& [cursor, pointer, flag, loopMarks, pc] = v;
  f("cursor", cursor);
  f("pointer", pointer);
  f("flag", flag);
  f("loopMarks", loopMarks);
  f("pc", pc);
}

template <typename F>
void fields(F&& f, build::MachineState& v) {
  auto& [started, head, lengths, executed, fizzled, waits, roomWaits, wireHoldAxon, growthWaits,
         halted, birth, lastPc, lastTestRead, lastCell, lastAxon] = v;
  f("started", started);
  f("head", head);
  f("lengths", lengths);
  f("executed", executed);
  f("fizzled", fizzled);
  f("waits", waits);
  f("roomWaits", roomWaits);
  f("wireHoldAxon", wireHoldAxon);
  f("growthWaits", growthWaits);
  f("halted", halted);
  f("birth", birth);
  f("lastPc", lastPc);
  f("lastTestRead", lastTestRead);
  f("lastCell", lastCell);
  f("lastAxon", lastAxon);
}

template <typename F>
void fields(F&& f, BudState& v) {
  auto& [hubNodeId, placentaNodeId, joinAxonId, cordAxonId, startTick, genome, builtNodeIds,
         nextStep, placentaFeedSocket, unseatedCell, plan, builder, library, headStrand] = v;
  f("hubNodeId", hubNodeId);
  f("placentaNodeId", placentaNodeId);
  f("joinAxonId", joinAxonId);
  f("cordAxonId", cordAxonId);
  f("startTick", startTick);
  GenomeRef genomeRef{&genome};
  f("genome", genomeRef);
  f("builtNodeIds", builtNodeIds);
  f("nextStep", nextStep);
  f("placentaFeedSocket", placentaFeedSocket);
  f("unseatedCell", unseatedCell);
  PlanRef planRef{&plan};
  f("plan", planRef);
  f("builder", builder);
  LibraryRef libraryRef{&library};
  f("library", libraryRef);
  f("headStrand", headStrand);
}

template <typename F>
void fields(F&& f, RetiredWithdrawal& v) {
  auto& [hubNodeId, placentaNodeId, joinAxonId] = v;
  f("hubNodeId", hubNodeId);
  f("placentaNodeId", placentaNodeId);
  f("joinAxonId", joinAxonId);
}

template <typename F>
void fields(F&& f, BudSac& v) {
  auto& [cellId, socket, store, built, startTick, lastFedTick] = v;
  f("cellId", cellId);
  f("socket", socket);
  f("store", store);
  f("built", built);
  f("startTick", startTick);
  f("lastFedTick", lastFedTick);
}

template <typename F>
void fields(F&& f, EmissionParcel& v) {
  auto& [kind, nodeId, socket, axonId, x, y, z, yaw, units, work, tape] = v;
  f("kind", kind);
  f("nodeId", nodeId);
  f("socket", socket);
  f("axonId", axonId);
  f("x", x);
  f("y", y);
  f("z", z);
  f("yaw", yaw);
  f("units", units);
  f("work", work);
  f("tape", tape);
}

template <typename F>
void fields(F&& f, Organism::QueuedImpulse& v) {
  auto& [nodeId, x, z] = v;
  f("nodeId", nodeId);
  f("x", x);
  f("z", z);
}

template <typename F>
void fields(F&& f, kin::ForwardKinematicsScratch& v) {
  auto& [worldYaw, worldX, worldZ] = v;
  f("worldYaw", worldYaw);
  f("worldX", worldX);
  f("worldZ", worldZ);
}

template <typename F>
void fields(F&& f, kin::ArticulatedBodyState::ExternalMove& v) {
  auto& [fresh, ids, shapeX, shapeZ, weight, turn] = v;
  f("fresh", fresh);
  f("ids", ids);
  f("shapeX", shapeX);
  f("shapeZ", shapeZ);
  f("weight", weight);
  f("turn", turn);
}

template <typename F>
void fields(F&& f, kin::ArticulatedBodyState& v) {
  auto& [rootWorldYaw, rootVelX, rootVelZ, rootYawRate, jointYawDelta, jointYawVel, fkScratch,
         collisionScratch, lastExternalMove] = v;
  f("rootWorldYaw", rootWorldYaw);
  f("rootVelX", rootVelX);
  f("rootVelZ", rootVelZ);
  f("rootYawRate", rootYawRate);
  f("jointYawDelta", jointYawDelta);
  f("jointYawVel", jointYawVel);
  f("fkScratch", fkScratch);
  CollisionStartRef collisionRef{&collisionScratch};
  f("collisionScratch", collisionRef);
  f("lastExternalMove", lastExternalMove);
}

template <typename F>
void fields(F&& f, Organism& v) {
  auto& [id, createdAtTick, parentOrganismId, fusionParentOrganismId, pedigreeParentOrganismId,
         origin, originTick,
         rootNodeId, nodes, neuralAxons, colonyAxons, landAdjacent, alive, heading, tumbleRateFactor, tumbleTurnFactor,
         tumbleChiralityBias, handedness, peripheralStoreCapFactor, hubStoreCapFactor,
         perceptorLightWeight, lastDisplacement, lastIntendedThrust, lastMechanicalThrust,
         lastTranslationEntropyLoss, lastStrokeBytesPaid, lastMouthBiteDrive,
         lastMouthFeedSuppressed, lastMouthHadFoodContact, lastTasteSalience, lastInWater,
         lastTideDelta, lastStrokePaid, lastTumbled, lastParthenogenesisBytesSpent,
         lastParthenogenesisSpawned, offspringSpawnedCount, parthenogenesisCelebrationStartTick,
         parthenogenesisBirthHeading, disableTideAdvection, disableNurseryLocomotion,
         disableTerrainThreatScan, lastParthenogenesisSuccessTick, stemAssembly,
         lastPerceptConfidence, lastPerceptDiurnalConfidence, lastPerceptSunIntensity,
         lastPerceptIntensity, lastPerceptScanPaid, lastPerceptBytesPaid, computerNodeId,
         eligibilityTicks, forgetTicks, fruiting, buds, sacs, linkFrameYaw,
         ledgerEntropy, ledgerReleasedToField, emissions, queuedImpulses, lastFlagellumUnits,
         lastThrustImpulse, lastVentRecoil, lastBleedRecoil, lastSacLeakRecoil, lastStrandPull,
         lastWakeParcelBlobs, lastVentedUnits, lastBledUnits, lastSacLeakUnits,
         retractRefundTotal, lastRetractRefund, ledgerEndowment,
         ledgerFromField, bodyDynamics, pendingImpulseX, pendingImpulseZ, pendingImpulseNodeId,
         lastTideVelX, lastTideVelZ, nodeTideVelX, nodeTideVelZ, kinematicsSkeletonScratch_,
         kinematicsSkeletonScratchValid_, kinematicsBirthApplied_, kinematicStateRootId_,
         kinematicStateStale_, kinematicStateGraphKey_, kinematicStateGraphKeyValid_,
         boneGraphKey_, boneGraphValid_, boneGraphPairs_, boneGraphTree_, lastAxonId] = v;
  f("id", id);
  f("createdAtTick", createdAtTick);
  f("parentOrganismId", parentOrganismId);
  f("fusionParentOrganismId", fusionParentOrganismId);
  f("pedigreeParentOrganismId", pedigreeParentOrganismId);
  f("origin", origin);
  f("originTick", originTick);
  f("rootNodeId", rootNodeId);
  f("nodes", nodes);
  f("neuralAxons", neuralAxons);
  f("colonyAxons", colonyAxons);
  f("landAdjacent", landAdjacent);
  f("alive", alive);
  f("heading", heading);
  f("tumbleRateFactor", tumbleRateFactor);
  f("tumbleTurnFactor", tumbleTurnFactor);
  f("tumbleChiralityBias", tumbleChiralityBias);
  f("handedness", handedness);
  f("peripheralStoreCapFactor", peripheralStoreCapFactor);
  f("hubStoreCapFactor", hubStoreCapFactor);
  f("perceptorLightWeight", perceptorLightWeight);
  f("lastDisplacement", lastDisplacement);
  f("lastIntendedThrust", lastIntendedThrust);
  f("lastMechanicalThrust", lastMechanicalThrust);
  f("lastTranslationEntropyLoss", lastTranslationEntropyLoss);
  f("lastStrokeBytesPaid", lastStrokeBytesPaid);
  f("lastMouthBiteDrive", lastMouthBiteDrive);
  f("lastMouthFeedSuppressed", lastMouthFeedSuppressed);
  f("lastMouthHadFoodContact", lastMouthHadFoodContact);
  f("lastTasteSalience", lastTasteSalience);
  f("lastInWater", lastInWater);
  f("lastTideDelta", lastTideDelta);
  f("lastStrokePaid", lastStrokePaid);
  f("lastTumbled", lastTumbled);
  f("lastParthenogenesisBytesSpent", lastParthenogenesisBytesSpent);
  f("lastParthenogenesisSpawned", lastParthenogenesisSpawned);
  f("offspringSpawnedCount", offspringSpawnedCount);
  f("parthenogenesisCelebrationStartTick", parthenogenesisCelebrationStartTick);
  f("parthenogenesisBirthHeading", parthenogenesisBirthHeading);
  f("disableTideAdvection", disableTideAdvection);
  f("disableNurseryLocomotion", disableNurseryLocomotion);
  f("disableTerrainThreatScan", disableTerrainThreatScan);
  f("lastParthenogenesisSuccessTick", lastParthenogenesisSuccessTick);
  f("stemAssembly", stemAssembly);
  f("lastPerceptConfidence", lastPerceptConfidence);
  f("lastPerceptDiurnalConfidence", lastPerceptDiurnalConfidence);
  f("lastPerceptSunIntensity", lastPerceptSunIntensity);
  f("lastPerceptIntensity", lastPerceptIntensity);
  f("lastPerceptScanPaid", lastPerceptScanPaid);
  f("lastPerceptBytesPaid", lastPerceptBytesPaid);
  f("computerNodeId", computerNodeId);
  f("eligibilityTicks", eligibilityTicks);
  f("forgetTicks", forgetTicks);
  f("fruiting", fruiting);
  f("buds", buds);
  f("sacs", sacs);
  std::vector<RetiredWithdrawal> withdrawals;
  f("withdrawals", withdrawals);
  f("linkFrameYaw", linkFrameYaw);
  f("ledgerEntropy", ledgerEntropy);
  f("ledgerReleasedToField", ledgerReleasedToField);
  f("emissions", emissions);
  f("queuedImpulses", queuedImpulses);
  f("lastFlagellumUnits", lastFlagellumUnits);
  f("lastThrustImpulse", lastThrustImpulse);
  f("lastVentRecoil", lastVentRecoil);
  f("lastBleedRecoil", lastBleedRecoil);
  f("lastSacLeakRecoil", lastSacLeakRecoil);
  f("lastStrandPull", lastStrandPull);
  f("lastWakeParcelBlobs", lastWakeParcelBlobs);
  f("lastVentedUnits", lastVentedUnits);
  f("lastBledUnits", lastBledUnits);
  f("lastSacLeakUnits", lastSacLeakUnits);
  f("retractRefundTotal", retractRefundTotal);
  f("lastRetractRefund", lastRetractRefund);
  std::uint64_t withdrawRefundTotal = 0;  // retired with them
  f("withdrawRefundTotal", withdrawRefundTotal);
  f("ledgerEndowment", ledgerEndowment);
  f("ledgerFromField", ledgerFromField);
  f("bodyDynamics", bodyDynamics);
  f("pendingImpulseX", pendingImpulseX);
  f("pendingImpulseZ", pendingImpulseZ);
  f("pendingImpulseNodeId", pendingImpulseNodeId);
  f("lastTideVelX", lastTideVelX);
  f("lastTideVelZ", lastTideVelZ);
  f("nodeTideVelX", nodeTideVelX);
  f("nodeTideVelZ", nodeTideVelZ);
  SkeletonRef skeletonRef{&kinematicsSkeletonScratch_};
  f("kinematicsSkeletonScratch_", skeletonRef);
  f("kinematicsSkeletonScratchValid_", kinematicsSkeletonScratchValid_);
  f("kinematicsBirthApplied_", kinematicsBirthApplied_);
  f("kinematicStateRootId_", kinematicStateRootId_);
  f("kinematicStateStale_", kinematicStateStale_);
  f("kinematicStateGraphKey_", kinematicStateGraphKey_);
  f("kinematicStateGraphKeyValid_", kinematicStateGraphKeyValid_);
  // Derived (not saved): the bone graph cache (skeletonLinks / bonePairs). Keyed by a fingerprint
  // of the axons, node ids and link frame and rebuilt on first use; a restored body starts with it
  // invalid, so it is rebuilt from the restored axons exactly as it was built.
  (void)boneGraphKey_;
  (void)boneGraphValid_;
  (void)boneGraphPairs_;
  (void)boneGraphTree_;
  f("lastAxonId", lastAxonId);
}

template <typename F>
void fields(F&& f, IdentityCounters& v) {
  auto& [nextCellUid, nextAxonUid, nextPlanId] = v;
  f("nextCellUid", nextCellUid);
  f("nextAxonUid", nextAxonUid);
  f("nextPlanId", nextPlanId);
}

template <typename F>
void fields(F&& f, PopulationEnergyAudit& v) {
  auto& [held, endowment, fromField, entropy, toField] = v;
  f("held", held);
  f("endowment", endowment);
  f("fromField", fromField);
  f("entropy", entropy);
  f("toField", toField);
}

// The population's own state (CellPopulation's private members that carry from tick to tick).
struct PopulationDump {
  std::uint32_t nextId_ = 1;
  IdentityCounters identity_{};
  std::unordered_map<std::uint32_t, std::uint64_t> rootCellOf_;
  PopulationEnergyAudit retired_{};
};
template <typename F>
void fields(F&& f, PopulationDump& v) {
  auto& [nextId_, identity_, rootCellOf_, retired_] = v;
  f("nextId_", nextId_);
  f("identity_", identity_);
  RootCellRef rootRef{&rootCellOf_};
  f("rootCellOf_", rootRef);
  f("retired_", retired_);
}

template <typename F>
void fields(F&& f, CheckpointCleanup& v) {
  auto& [poopsDropped, poopBytesDropped, poopValueDropped, fieldFreeValueDropped,
         fieldBlobsDropped] = v;
  f("poopsDropped", poopsDropped);
  f("poopBytesDropped", poopBytesDropped);
  f("poopValueDropped", poopValueDropped);
  f("fieldFreeValueDropped", fieldFreeValueDropped);
  f("fieldBlobsDropped", fieldBlobsDropped);
}

std::string jsonQuoted(std::string_view s) {
  std::string out = "\"";
  for (const char c : s) {
    if (c == '"' || c == '\\') {
      out += '\\';
      out += c;
    } else if (static_cast<unsigned char>(c) < 0x20) {
      char buf[8];
      std::snprintf(buf, sizeof buf, "\\u%04x", static_cast<unsigned>(c));
      out += buf;
    } else {
      out += c;
    }
  }
  return out + "\"";
}

const J& member(const J& top, const char* key) {
  for (const auto& kv : top.o) {
    if (kv.first == key) {
      return kv.second;
    }
  }
  throw CheckpointError(std::string("missing top-level key \"") + key + "\"");
}

}  // namespace

std::string campersToJson(const CellPopulation& population, const BarrenWorld& world,
                          const EnergonField* field, std::string_view extraJson,
                          CheckpointCleanup* cleanupOut) {
  CellPopulation& pop = const_cast<CellPopulation&>(population);
  SaveCtx ctx;
  std::string body;  // organisms first: they fill the plan table
  Wr w{body, ctx, 1};
  put(w, CamperCheckpointAccess::organisms(pop));

  PopulationDump dump;
  dump.nextId_ = CamperCheckpointAccess::nextId(pop);
  dump.identity_ = CamperCheckpointAccess::identity(pop);
  dump.rootCellOf_ = CamperCheckpointAccess::rootCellOf(pop);
  dump.retired_ = CamperCheckpointAccess::retired(pop);

  CheckpointCleanup cleanup;
  if (field != nullptr) {
    for (const EnergonBlob& b : field->blobs()) {
      if (b.attached()) {
        ++cleanup.poopsDropped;
        cleanup.poopBytesDropped += b.bytes.size();
        cleanup.poopValueDropped += b.value;
      }
    }
    cleanup.fieldFreeValueDropped = field->freeValue();
    cleanup.fieldBlobsDropped = field->blobs().size();
  }
  if (cleanupOut != nullptr) {
    *cleanupOut = cleanup;
  }

  std::string out;
  out.reserve(body.size() + 4096);
  out += "{\n  \"format\": ";
  out += jsonQuoted(kCamperCheckpointFormat);
  out += ",\n  \"tick\": " + std::to_string(world.tickCount());
  out += ",\n  \"worldSeed\": " + std::to_string(world.seed());
  out += ",\n  \"entropyRate\": ";
  putFloat(out, world.entropyRate());
  out += ",\n  \"population\": ";
  {
    Wr pw{out, ctx, 1};
    put(pw, dump);
  }
  out += ",\n  \"cleanup\": ";
  {
    Wr cw{out, ctx, 1};
    put(cw, cleanup);
  }
  out += ",\n  \"extra\": ";
  if (extraJson.empty()) {
    out += "{}";
  } else {
    Parser check(extraJson);
    const J e = check.parse();
    if (e.t != J::T::Obj) {
      throw std::invalid_argument("checkpoint: extra is not a JSON object");
    }
    out += extraJson;
  }
  out += ",\n  \"plans\": [";
  for (std::size_t i = 0; i < ctx.planGenome.size(); ++i) {
    out += i == 0 ? "" : ",";
    out += std::to_string(ctx.planGenome[i]);
  }
  out += "],\n  \"genomes\": [";
  for (std::size_t i = 0; i < ctx.texts.size(); ++i) {
    out += i == 0 ? "\n" : ",\n";
    out += *ctx.texts[i];
  }
  out += "],\n  \"organisms\": ";
  out += body;
  out += "\n}\n";
  return out;
}

bool campersFromJson(std::string_view text, CellPopulation& population, CheckpointInfo* info,
                     std::string* error) {
  try {
    Parser parser(text);
    const J top = parser.parse();
    if (top.t != J::T::Obj) {
      throw CheckpointError("not a JSON object");
    }
    static const char* const kKeys[] = {"format", "tick",  "worldSeed", "entropyRate",
                                        "population", "cleanup", "extra", "plans",
                                        "genomes", "organisms"};
    if (top.o.size() != std::size(kKeys)) {
      throw CheckpointError("expected " + std::to_string(std::size(kKeys)) +
                            " top-level keys, found " + std::to_string(top.o.size()));
    }
    for (std::size_t i = 0; i < std::size(kKeys); ++i) {
      if (top.o[i].first != kKeys[i]) {
        throw CheckpointError(std::string("top-level key ") + std::to_string(i) + ": expected \"" +
                              kKeys[i] + "\", found \"" + top.o[i].first + "\"");
      }
    }
    const J& format = member(top, "format");
    const bool before6 = format.t == J::T::Str && format.s == kCamperCheckpointFormat5;
    if (format.t != J::T::Str || (format.s != kCamperCheckpointFormat && !before6)) {
      throw CheckpointError(
          "format: this build reads \"" + std::string(kCamperCheckpointFormat) + "\" and \"" +
          kCamperCheckpointFormat5 + "\", not " +
          (format.t == J::T::Str ? "\"" + format.s + "\"" : std::string("a value that is no text")));
    }
    LoadCtx ctx;
    ctx.text = text;
    Rd rd{ctx, before6};
    const J& genomes = member(top, "genomes");
    if (genomes.t != J::T::Arr) {
      throw CheckpointError("genomes: expected an array");
    }
    for (const J& g : genomes.a) {
      if (g.t != J::T::Obj) {
        throw CheckpointError("genomes: expected objects");
      }
      ctx.genomeSpans.emplace_back(g.begin, g.end);
    }
    ctx.genomes.resize(ctx.genomeSpans.size());
    const J& plans = member(top, "plans");
    if (plans.t != J::T::Arr) {
      throw CheckpointError("plans: expected an array");
    }
    for (std::size_t i = 0; i < plans.a.size(); ++i) {
      const std::string path = "plans[" + std::to_string(i) + "]";
      const int g = getInt<int>(plans.a[i], path);
      // A fresh copy per plan: cells that shared a pointer share this one; two plans with the
      // same text stay two pointers, as they were.
      ctx.plans.push_back(std::make_shared<const Genome>(ctx.genome(g, path)));
    }

    std::vector<Organism> organisms;
    get(member(top, "organisms"), organisms, rd, "organisms");
    PopulationDump dump;
    get(member(top, "population"), dump, rd, "population");
    CheckpointInfo in;
    get(member(top, "tick"), in.tick, rd, "tick");
    get(member(top, "worldSeed"), in.worldSeed, rd, "worldSeed");
    get(member(top, "entropyRate"), in.entropyRate, rd, "entropyRate");
    get(member(top, "cleanup"), in.cleanup, rd, "cleanup");
    const J& extra = member(top, "extra");
    if (extra.t != J::T::Obj) {
      throw CheckpointError("extra: expected an object");
    }
    in.extraJson = std::string(text.substr(extra.begin, extra.end - extra.begin));
    in.organisms = organisms.size();
    in.genomes = ctx.genomeSpans.size();
    in.plans = ctx.plans.size();

    // A checkpoint from before the placenta was a type (Paul 2026-12-24) holds it as None: a bud's
    // placenta, one being withdrawn, and one left in a colony (the far end of a join) take the type.
    for (Organism& organism : organisms) {
      const auto name = [&](std::uint32_t id) {
        SkeletonNode* node = organism.findNode(id);
        if (node != nullptr && node->neuron == NeuronType::None) {
          node->neuron = NeuronType::Placenta;
        }
      };
      for (const BudState& bud : organism.buds) name(bud.placentaNodeId);
      for (const NeuralAxon& axon : organism.neuralAxons) {
        if (axon.placentaJoin) name(axon.dstNodeId);
      }
      // A placenta that was being withdrawn (D236, retired 2026-12-24) dies like any cell from here.
      for (SkeletonNode& node : organism.nodes) {
        if (node.deathStage != CellDeathStage::Withdrawn) continue;
        node.deathStage = CellDeathStage::Dying;
        node.dyingTemplate = node.lastTemplate;
        node.dyingMovedBytes = 0;
        for (NeuralAxon& axon : organism.neuralAxons) {
          if (axon.dstNodeId != node.id || axon.uncappedNodeId != 0) continue;
          axon.uncappedNodeId = node.id;
          axon.everJoined = true;
          axon.uncappedWorldX = node.worldX;
          axon.uncappedWorldZ = node.worldZ;
        }
      }
    }

    CamperCheckpointAccess::organisms(population) = std::move(organisms);
    CamperCheckpointAccess::nextId(population) = dump.nextId_;
    CamperCheckpointAccess::identity(population) = dump.identity_;
    CamperCheckpointAccess::rootCellOf(population) = std::move(dump.rootCellOf_);
    CamperCheckpointAccess::retired(population) = dump.retired_;
    if (info != nullptr) {
      *info = std::move(in);
    }
    return true;
  } catch (const std::exception& e) {
    if (error != nullptr) {
      *error = e.what();
    }
    return false;
  }
}

bool saveCampers(const std::string& path, const CellPopulation& population,
                 const BarrenWorld& world, const EnergonField* field, std::string_view extraJson,
                 std::string* error, CheckpointCleanup* cleanupOut) {
  try {
    const std::string text = campersToJson(population, world, field, extraJson, cleanupOut);
    const std::string tmp = path + ".tmp";
    {
      std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
      if (!out) {
        throw std::runtime_error("cannot write " + tmp);
      }
      out.write(text.data(), static_cast<std::streamsize>(text.size()));
      out.flush();
      if (!out) {
        throw std::runtime_error("write failed: " + tmp);
      }
    }
    std::filesystem::rename(tmp, path);
    return true;
  } catch (const std::exception& e) {
    if (error != nullptr) {
      *error = e.what();
    }
    return false;
  }
}

bool loadCampers(const std::string& path, CellPopulation& population, CheckpointInfo* info,
                 std::string* error) {
  std::ifstream in(path, std::ios::binary);
  if (!in) {
    if (error != nullptr) {
      *error = "cannot read " + path;
    }
    return false;
  }
  std::ostringstream ss;
  ss << in.rdbuf();
  const std::string text = ss.str();
  std::string err;
  if (!campersFromJson(text, population, info, &err)) {
    if (error != nullptr) {
      *error = path + ": " + err;
    }
    return false;
  }
  return true;
}

}  // namespace evolab
