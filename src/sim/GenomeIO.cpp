#include "sim/GenomeIO.hpp"

#include "sim/NeuronSignal.hpp"

#include <cerrno>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <limits>
#include <sstream>
#include <stdexcept>
#include <utility>

namespace evolab {

namespace {

// --- Writer -----------------------------------------------------------------------------------

bool sameBits(float a, float b) { return std::memcmp(&a, &b, sizeof(float)) == 0; }

const char* typeName(NeuronType t) {
  switch (t) {
    case NeuronType::None: return "none";
    case NeuronType::Mouth: return "mouth";
    case NeuronType::Perceptor: return "perceptor";
    case NeuronType::Computer: return "computer";
    case NeuronType::Actuator: return "actuator";
  }
  throw std::invalid_argument("genome: unknown cell type");
}

char socketLetter(SocketType t) {
  switch (t) {
    case SocketType::Junction: return 'J';
    case SocketType::Vent: return 'V';
    case SocketType::BudSite: return 'B';
    case SocketType::Flagellum: return 'F';
  }
  throw std::invalid_argument("genome: unknown socket type");
}

const char* handName(Handedness h) {
  switch (h) {
    case Handedness::Right: return "right";
    case Handedness::Left: return "left";
  }
  throw std::invalid_argument("genome: unknown handedness");
}

std::string quoted(std::string_view s) {
  std::string out = "\"";
  for (const char c : s) {
    switch (c) {
      case '"': out += "\\\""; break;
      case '\\': out += "\\\\"; break;
      case '\n': out += "\\n"; break;
      case '\r': out += "\\r"; break;
      case '\t': out += "\\t"; break;
      default:
        if (static_cast<unsigned char>(c) < 0x20) {
          char buf[8];
          std::snprintf(buf, sizeof buf, "\\u%04x", static_cast<unsigned>(c));
          out += buf;
        } else {
          out += c;
        }
    }
  }
  out += '"';
  return out;
}

std::string idText(std::uint32_t id) { return id == 0 ? "null" : std::to_string(id); }
std::string socketText(std::uint8_t s) {
  return s == kNoSocket ? "null" : std::to_string(static_cast<unsigned>(s));
}
std::string boolText(bool b) { return b ? "true" : "false"; }

std::string floatList(const std::vector<float>& values) {
  std::string out = "[";
  for (std::size_t i = 0; i < values.size(); ++i) {
    out += (i == 0 ? "" : ", ") + geneFloatText(values[i]);
  }
  return out + "]";
}

// Valve levels (D116): integers 0..63.
std::string levelList(const std::vector<std::uint8_t>& values) {
  std::string out = "[";
  for (std::size_t i = 0; i < values.size(); ++i) {
    out += (i == 0 ? "" : ", ") + std::to_string(static_cast<unsigned>(values[i]));
  }
  return out + "]";
}

// A JSON object written member by member, one per line, at an indent.
class Obj {
public:
  Obj(std::string& out, int indent) : out_(out), indent_(indent) { out_ += "{"; }
  void raw(const char* key, const std::string& value) {
    out_ += first_ ? "\n" : ",\n";
    first_ = false;
    out_ += std::string(static_cast<std::size_t>(indent_ + 2), ' ');
    out_ += quoted(key);
    out_ += ": ";
    out_ += value;
  }
  void f(const char* key, float v) { raw(key, geneFloatText(v)); }
  // Begin a nested value: the caller appends it to out() at indent() next.
  void key(const char* key) { raw(key, ""); }
  std::string& out() { return out_; }
  int inner() const { return indent_ + 2; }
  void close() {
    out_ += first_ ? "}" : "\n" + std::string(static_cast<std::size_t>(indent_), ' ') + "}";
  }

private:
  std::string& out_;
  int indent_;
  bool first_ = true;
};

// An array of objects, one per line.
template <typename T, typename Fn>
void objArray(std::string& out, int indent, const std::vector<T>& items, Fn each) {
  if (items.empty()) {
    out += "[]";
    return;
  }
  out += "[";
  for (std::size_t i = 0; i < items.size(); ++i) {
    out += i == 0 ? "\n" : ",\n";
    out += std::string(static_cast<std::size_t>(indent + 2), ' ');
    each(out, indent + 2, items[i]);
  }
  out += "\n" + std::string(static_cast<std::size_t>(indent), ' ') + "]";
}

void writeTemplate(std::string& out, int indent, const RegisterTemplate& t) {
  const auto& [pattern, care, drive, emission] = t;  // exact field count (law 3)
  (void)indent;
  out += "{\"pattern\": " + levelList(pattern) + ", \"care\": " + levelList(care) +
         ", \"drive\": " + levelList(drive) + ", \"emission\": " +
         floatList(std::vector<float>(emission.begin(), emission.end())) + "}";
}

// A cell's genes; `type` is written for a morphology locus (the placenta's cell has none).
void writeLocus(std::string& out, int indent, const LocusGenes& genes, const NeuronType* type) {
  const auto& [locusId, activationBias, tasteRadiusFactor, senseConeDirection,
               senseConeHalfAngle, senseConeRangeFactor, energyRegister, socketTypes,
               startingStore, biteBytes, cellGraceGene, selfWeight, senseThresholds] =
      genes;  // exact field count (law 3)
  const auto& [templates] = energyRegister;
  Obj o(out, indent);
  o.raw("id", idText(locusId));
  if (type != nullptr) {
    o.raw("type", quoted(typeName(*type)));
  }
  o.key("assembly");
  {
    std::string letters;
    for (const SocketType t : socketTypes) {
      letters += socketLetter(t);
    }
    Obj a(out, o.inner());
    a.raw("sockets", quoted(letters));
    a.close();
  }
  o.key("component");
  {
    Obj c(out, o.inner());
    c.f("activationBias", activationBias);
    c.f("tasteRadiusFactor", tasteRadiusFactor);
    c.f("senseConeDirection", senseConeDirection);
    c.f("senseConeHalfAngle", senseConeHalfAngle);
    c.f("senseConeRangeFactor", senseConeRangeFactor);
    c.f("startingStore", startingStore);
    c.f("biteBytes", biteBytes);
    c.f("cellGraceGene", cellGraceGene);
    c.f("selfWeight", selfWeight);  // D148
    c.raw("senseThresholds",
          levelList(std::vector<std::uint8_t>(senseThresholds.begin(), senseThresholds.end())));
    c.key("energyRegister");
    objArray(out, c.inner(), templates, writeTemplate);
    c.close();
  }
  o.close();
}

void writeAxon(std::string& out, int indent, const AxonGenes& genes) {
  const auto& [src, dst, believeWeightGene, believeLearnRate, ruleA, ruleB, ruleC, ruleD,
               feedWeightGene, feedLearnRate, upkeepGraceGene, boneRestLength, boneAngle,
               boneMuscle, srcSocket, dstSocket] = genes;  // exact field count (law 3)
  Obj o(out, indent);
  o.raw("src", idText(src));
  o.raw("dst", idText(dst));
  o.key("assembly");
  {
    Obj a(out, o.inner());
    a.raw("srcSocket", socketText(srcSocket));
    a.raw("dstSocket", socketText(dstSocket));
    a.f("boneRestLength", boneRestLength);
    a.f("boneAngle", boneAngle);
    a.raw("boneMuscle", boolText(boneMuscle));
    a.close();
  }
  o.key("component");
  {
    Obj c(out, o.inner());
    c.f("believeWeightGene", believeWeightGene);
    c.f("believeLearnRate", believeLearnRate);
    c.f("ruleA", ruleA);
    c.f("ruleB", ruleB);
    c.f("ruleC", ruleC);
    c.f("ruleD", ruleD);
    c.f("feedWeightGene", feedWeightGene);
    c.f("feedLearnRate", feedLearnRate);
    c.f("upkeepGraceGene", upkeepGraceGene);
    c.close();
  }
  o.close();
}

void writeOrganism(std::string& out, int indent, const OrganismGenes& g) {
  const auto& [peripheralStoreCapFactor, hubStoreCapFactor, tumbleRateFactor, tumbleTurnFactor,
               tumbleChiralityBias, perceptorLightWeight, eligibilityTicks, forgetTicks,
               handedness] = g;  // exact field count (law 3)
  Obj o(out, indent);
  o.f("peripheralStoreCapFactor", peripheralStoreCapFactor);
  o.f("hubStoreCapFactor", hubStoreCapFactor);
  o.f("tumbleRateFactor", tumbleRateFactor);
  o.f("tumbleTurnFactor", tumbleTurnFactor);
  o.f("tumbleChiralityBias", tumbleChiralityBias);
  o.f("perceptorLightWeight", perceptorLightWeight);
  o.f("eligibilityTicks", eligibilityTicks);
  o.f("forgetTicks", forgetTicks);
  o.raw("handedness", quoted(handName(handedness)));
  o.close();
}

void writeFruiting(std::string& out, int indent, const FruitingGenes& f) {
  const auto& [cord, placenta, buildOrder] = f;  // exact field counts (law 3)
  const auto& [cordLength, exitSocket, cordAxon] = cord;
  const auto& [storeCapacity, cell, feedAxon] = placenta;
  Obj o(out, indent);
  {
    std::string order = "[";
    for (std::size_t i = 0; i < buildOrder.size(); ++i) {
      order += (i == 0 ? "" : ", ") + std::to_string(buildOrder[i]);
    }
    o.raw("buildOrder", order + "]");
  }
  o.key("cord");
  {
    Obj c(out, o.inner());
    c.f("restLength", cordLength);
    c.raw("exitSocket", std::to_string(static_cast<unsigned>(exitSocket)));
    c.key("axon");
    writeAxon(out, c.inner(), cordAxon);
    c.close();
  }
  o.key("placenta");
  {
    Obj p(out, o.inner());
    p.f("storeCapacity", storeCapacity);
    p.key("cell");
    writeLocus(out, p.inner(), cell, nullptr);
    p.key("feedAxon");
    writeAxon(out, p.inner(), feedAxon);
    p.close();
  }
  o.close();
}

void writeRecords(std::string& out, int indent, const StemAssemblyPlan& plan) {
  const auto& [loci, binds, chains] = plan;  // exact field count (law 3); loci go with "loci"
  (void)loci;
  Obj o(out, indent);
  o.key("binds");
  objArray(out, o.inner(), binds, [](std::string& s, int in, const StemBindRecord& r) {
    const auto& [hub, peripheral, hubSlot, face, restLength, muscle] = r;
    Obj b(s, in);
    b.raw("hubNodeId", std::to_string(hub));
    b.raw("peripheralNodeId", std::to_string(peripheral));
    b.raw("hubSlot", std::to_string(static_cast<unsigned>(hubSlot)));
    b.raw("peripheralFace", std::to_string(static_cast<unsigned>(face)));
    b.f("restLength", restLength);
    b.raw("muscleBundle", boolText(muscle));
    b.close();
  });
  o.key("chains");
  objArray(out, o.inner(), chains, [](std::string& s, int in, const StemChainRecord& r) {
    const auto& [parent, child, angle, restLength, muscle] = r;
    Obj c(s, in);
    c.raw("parentNodeId", std::to_string(parent));
    c.raw("childNodeId", std::to_string(child));
    c.f("segmentAngleOffset", angle);
    c.f("restLength", restLength);
    c.raw("muscleBundle", boolText(muscle));
    c.close();
  });
  o.close();
}

// --- Strict JSON reader ---------------------------------------------------------------------

struct ReadError : std::runtime_error {
  using std::runtime_error::runtime_error;
};

struct Json {
  enum class Kind { Null, Bool, Number, String, Array, Object };
  Kind kind = Kind::Null;
  bool boolean = false;
  std::string text;  // a number's token, or a string's decoded value
  std::vector<Json> items;
  std::vector<std::pair<std::string, Json>> members;
};

class Parser {
public:
  explicit Parser(std::string_view s) : s_(s) {}

  Json document() {
    Json v = value(0);
    skipSpace();
    if (pos_ != s_.size()) {
      fail("trailing content after the document");
    }
    return v;
  }

private:
  // Nesting the format never needs; a guard against a malformed file, not a gene limit.
  static constexpr int kMaxDepth = 32;

  [[noreturn]] void fail(const std::string& what) const {
    std::size_t line = 1;
    for (std::size_t i = 0; i < pos_ && i < s_.size(); ++i) {
      line += s_[i] == '\n' ? 1 : 0;
    }
    throw ReadError("line " + std::to_string(line) + ": " + what);
  }
  void skipSpace() {
    while (pos_ < s_.size() &&
           (s_[pos_] == ' ' || s_[pos_] == '\t' || s_[pos_] == '\n' || s_[pos_] == '\r')) {
      ++pos_;
    }
  }
  bool literal(std::string_view word) {
    if (s_.substr(pos_, word.size()) == word) {
      pos_ += word.size();
      return true;
    }
    return false;
  }
  Json value(int depth) {
    if (depth > kMaxDepth) {
      fail("nested too deeply");
    }
    skipSpace();
    if (pos_ >= s_.size()) {
      fail("unexpected end of input");
    }
    Json v;
    const char c = s_[pos_];
    if (c == '{') {
      v.kind = Json::Kind::Object;
      ++pos_;
      skipSpace();
      if (pos_ < s_.size() && s_[pos_] == '}') {
        ++pos_;
        return v;
      }
      for (;;) {
        skipSpace();
        if (pos_ >= s_.size() || s_[pos_] != '"') {
          fail("expected a key");
        }
        std::string key = string();
        for (const auto& m : v.members) {
          if (m.first == key) {
            fail("duplicate key \"" + key + "\"");
          }
        }
        skipSpace();
        if (pos_ >= s_.size() || s_[pos_] != ':') {
          fail("expected ':'");
        }
        ++pos_;
        Json member = value(depth + 1);
        v.members.emplace_back(std::move(key), std::move(member));
        skipSpace();
        if (pos_ < s_.size() && s_[pos_] == ',') {
          ++pos_;
          continue;
        }
        if (pos_ < s_.size() && s_[pos_] == '}') {
          ++pos_;
          return v;
        }
        fail("expected ',' or '}'");
      }
    }
    if (c == '[') {
      v.kind = Json::Kind::Array;
      ++pos_;
      skipSpace();
      if (pos_ < s_.size() && s_[pos_] == ']') {
        ++pos_;
        return v;
      }
      for (;;) {
        v.items.push_back(value(depth + 1));
        skipSpace();
        if (pos_ < s_.size() && s_[pos_] == ',') {
          ++pos_;
          continue;
        }
        if (pos_ < s_.size() && s_[pos_] == ']') {
          ++pos_;
          return v;
        }
        fail("expected ',' or ']'");
      }
    }
    if (c == '"') {
      v.kind = Json::Kind::String;
      v.text = string();
      return v;
    }
    if (literal("null")) {
      return v;
    }
    if (literal("true")) {
      v.kind = Json::Kind::Bool;
      v.boolean = true;
      return v;
    }
    if (literal("false")) {
      v.kind = Json::Kind::Bool;
      return v;
    }
    if (c == '-' || (c >= '0' && c <= '9')) {
      v.kind = Json::Kind::Number;
      v.text = number();
      return v;
    }
    fail(std::string("unexpected character '") + c + "'");
  }
  // RFC 8259 number grammar: -? (0 | [1-9][0-9]*) (. [0-9]+)? ([eE] [+-]? [0-9]+)?
  std::string number() {
    const std::size_t start = pos_;
    const auto digit = [&] { return pos_ < s_.size() && s_[pos_] >= '0' && s_[pos_] <= '9'; };
    if (s_[pos_] == '-') {
      ++pos_;
    }
    if (!digit()) {
      fail("malformed number");
    }
    if (s_[pos_] == '0') {
      ++pos_;
    } else {
      while (digit()) ++pos_;
    }
    if (pos_ < s_.size() && s_[pos_] == '.') {
      ++pos_;
      if (!digit()) fail("malformed number");
      while (digit()) ++pos_;
    }
    if (pos_ < s_.size() && (s_[pos_] == 'e' || s_[pos_] == 'E')) {
      ++pos_;
      if (pos_ < s_.size() && (s_[pos_] == '+' || s_[pos_] == '-')) ++pos_;
      if (!digit()) fail("malformed number");
      while (digit()) ++pos_;
    }
    return std::string(s_.substr(start, pos_ - start));
  }
  std::string string() {
    ++pos_;  // opening quote
    std::string out;
    for (;;) {
      if (pos_ >= s_.size()) {
        fail("unterminated string");
      }
      const char c = s_[pos_++];
      if (c == '"') {
        return out;
      }
      if (static_cast<unsigned char>(c) < 0x20) {
        fail("control character in string");
      }
      if (c != '\\') {
        out += c;
        continue;
      }
      if (pos_ >= s_.size()) {
        fail("unterminated escape");
      }
      const char e = s_[pos_++];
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
          if (pos_ + 4 > s_.size()) fail("short \\u escape");
          unsigned code = 0;
          for (int k = 0; k < 4; ++k) {
            const char h = s_[pos_++];
            code <<= 4;
            if (h >= '0' && h <= '9') code |= static_cast<unsigned>(h - '0');
            else if (h >= 'a' && h <= 'f') code |= static_cast<unsigned>(h - 'a' + 10);
            else if (h >= 'A' && h <= 'F') code |= static_cast<unsigned>(h - 'A' + 10);
            else fail("bad \\u escape");
          }
          // Basic Multilingual Plane only, as UTF-8 (the format writes only notes as free text).
          if (code >= 0xD800 && code <= 0xDFFF) fail("surrogate \\u escape not supported");
          if (code < 0x80) {
            out += static_cast<char>(code);
          } else if (code < 0x800) {
            out += static_cast<char>(0xC0 | (code >> 6));
            out += static_cast<char>(0x80 | (code & 0x3F));
          } else {
            out += static_cast<char>(0xE0 | (code >> 12));
            out += static_cast<char>(0x80 | ((code >> 6) & 0x3F));
            out += static_cast<char>(0x80 | (code & 0x3F));
          }
          break;
        }
        default:
          fail("bad escape");
      }
    }
  }

  std::string_view s_;
  std::size_t pos_ = 0;
};

// An object being read: every key must be taken exactly once; done() refuses unknown keys.
class In {
public:
  In(const Json& v, std::string path) : v_(v), path_(std::move(path)) {
    if (v.kind != Json::Kind::Object) {
      fail("expected an object");
    }
    taken_.assign(v.members.size(), false);
  }
  [[noreturn]] void fail(const std::string& what) const {
    throw ReadError(path_ + ": " + what);
  }
  const Json& at(const char* key) {
    for (std::size_t i = 0; i < v_.members.size(); ++i) {
      if (v_.members[i].first == key) {
        taken_[i] = true;
        return v_.members[i].second;
      }
    }
    fail(std::string("missing key \"") + key + "\"");
  }
  bool has(const char* key) const {
    for (const auto& m : v_.members) {
      if (m.first == key) return true;
    }
    return false;
  }
  std::string path(const char* key) const { return path_ + "." + key; }
  void done() const {
    for (std::size_t i = 0; i < taken_.size(); ++i) {
      if (!taken_[i]) {
        fail("unknown key \"" + v_.members[i].first + "\"");
      }
    }
  }

  float f(const char* key) { return readFloat(at(key), path(key)); }
  bool b(const char* key) {
    const Json& v = at(key);
    if (v.kind != Json::Kind::Bool) throw ReadError(path(key) + ": expected true or false");
    return v.boolean;
  }
  std::string s(const char* key) {
    const Json& v = at(key);
    if (v.kind != Json::Kind::String) throw ReadError(path(key) + ": expected a string");
    return v.text;
  }
  std::uint64_t u(const char* key, std::uint64_t max) { return readUnsigned(at(key), path(key), max); }
  // A cell id: a positive integer, or null for id 0.
  std::uint32_t id(const char* key) {
    const Json& v = at(key);
    if (v.kind == Json::Kind::Null) return 0;
    const std::uint64_t n = readUnsigned(v, path(key), std::numeric_limits<std::uint32_t>::max());
    if (n == 0) throw ReadError(path(key) + ": id 0 is written as null");
    return static_cast<std::uint32_t>(n);
  }
  // A socket: 0 .. kNoSocket - 1, or null for kNoSocket.
  std::uint8_t socket(const char* key) {
    const Json& v = at(key);
    if (v.kind == Json::Kind::Null) return kNoSocket;
    return static_cast<std::uint8_t>(readUnsigned(v, path(key), kNoSocket - 1u));
  }

  static float readFloat(const Json& v, const std::string& path) {
    if (v.kind != Json::Kind::Number) throw ReadError(path + ": expected a number");
    // strtof reads in the C locale (the program never sets another) and rounds correctly.
    errno = 0;
    char* end = nullptr;
    const float value = std::strtof(v.text.c_str(), &end);
    if (end != v.text.c_str() + v.text.size() || !std::isfinite(value)) {
      throw ReadError(path + ": not a finite float: " + v.text);
    }
    return value;
  }
  static std::uint64_t readUnsigned(const Json& v, const std::string& path, std::uint64_t max) {
    if (v.kind != Json::Kind::Number) throw ReadError(path + ": expected an integer");
    for (const char c : v.text) {
      if (c < '0' || c > '9') throw ReadError(path + ": expected a non-negative integer: " + v.text);
    }
    errno = 0;
    const unsigned long long n = std::strtoull(v.text.c_str(), nullptr, 10);
    if (errno == ERANGE || n > max) throw ReadError(path + ": out of range: " + v.text);
    return n;
  }

private:
  const Json& v_;
  std::string path_;
  std::vector<bool> taken_;
};

const Json& arrayAt(In& in, const char* key) {
  const Json& v = in.at(key);
  if (v.kind != Json::Kind::Array) throw ReadError(in.path(key) + ": expected an array");
  return v;
}

// Valve levels (D116): integers 0..kSignalLevelMax; anything else (a fraction, a value past 63) is
// refused.
std::vector<std::uint8_t> readLevelList(In& in, const char* key) {
  const Json& v = arrayAt(in, key);
  std::vector<std::uint8_t> out;
  for (std::size_t i = 0; i < v.items.size(); ++i) {
    out.push_back(static_cast<std::uint8_t>(In::readUnsigned(
        v.items[i], in.path(key) + "[" + std::to_string(i) + "]", kSignalLevelMax)));
  }
  return out;
}

std::vector<float> readFloatList(In& in, const char* key) {
  const Json& v = arrayAt(in, key);
  std::vector<float> out;
  for (std::size_t i = 0; i < v.items.size(); ++i) {
    out.push_back(In::readFloat(v.items[i], in.path(key) + "[" + std::to_string(i) + "]"));
  }
  return out;
}

NeuronType readType(const std::string& s, const std::string& path) {
  for (const NeuronType t : {NeuronType::None, NeuronType::Mouth, NeuronType::Perceptor,
                             NeuronType::Computer, NeuronType::Actuator}) {
    if (s == typeName(t)) return t;
  }
  throw ReadError(path + ": unknown cell type \"" + s + "\"");
}

// D165: reading a file of the format before it (evolab.genome/2): its templates' numeric patterns
// (expected levels, one width) are kept here per cell (read order: the loci, then the placenta's
// cell) and converted once the axons are read (setTemplateFromLevels needs the wiring).
struct LegacyRead {
  std::vector<std::vector<std::vector<float>>> levels;  // per cell read, per template
};
thread_local LegacyRead* tLegacy = nullptr;

RegisterTemplate readTemplate(const Json& v, const std::string& path,
                              std::vector<std::vector<float>>* legacyLevels) {
  In in(v, path);
  RegisterTemplate t;
  auto& [pattern, care, drive, emission] = t;  // exact field count (law 3)
  if (legacyLevels != nullptr) {
    (void)in.f("width");  // the width gene is retired (D165)
    legacyLevels->push_back(readFloatList(in, "expected"));
  } else {
    const std::vector<std::uint8_t> pt = readLevelList(in, "pattern");
    const std::vector<std::uint8_t> cr = readLevelList(in, "care");
    pattern.assign(pt.begin(), pt.end());
    care.assign(cr.begin(), cr.end());
  }
  const std::vector<std::uint8_t> d = readLevelList(in, "drive");
  drive.assign(d.begin(), d.end());
  // The emission pattern (D73): exactly kEmissionPatternBytes values.
  const std::vector<float> p = readFloatList(in, "emission");
  if (p.size() != emission.size()) {
    throw ReadError(in.path("emission") + ": expected " + std::to_string(emission.size()) +
                    " values");
  }
  std::copy(p.begin(), p.end(), emission.begin());
  in.done();
  return t;
}

LocusGenes readLocus(const Json& v, const std::string& path, NeuronType* type) {
  In in(v, path);
  LocusGenes genes;
  auto& [locusId, activationBias, tasteRadiusFactor, senseConeDirection, senseConeHalfAngle,
         senseConeRangeFactor, energyRegister, socketTypes, startingStore, biteBytes,
         cellGraceGene, selfWeight, senseThresholds] = genes;  // exact field count (law 3)
  auto& [templates] = energyRegister;
  locusId = in.id("id");
  if (type != nullptr) {
    *type = readType(in.s("type"), in.path("type"));
  }
  {
    In a(in.at("assembly"), in.path("assembly"));
    const std::string letters = a.s("sockets");
    socketTypes.clear();
    for (const char c : letters) {
      switch (c) {
        case 'J': socketTypes.push_back(SocketType::Junction); break;
        case 'V': socketTypes.push_back(SocketType::Vent); break;
        case 'B': socketTypes.push_back(SocketType::BudSite); break;
        case 'F': socketTypes.push_back(SocketType::Flagellum); break;
        default: throw ReadError(a.path("sockets") + ": unknown socket letter '" + c + "'");
      }
    }
    if (socketTypes.size() >= kNoSocket) {
      throw ReadError(a.path("sockets") + ": more sockets than a socket index can name");
    }
    a.done();
  }
  {
    In c(in.at("component"), in.path("component"));
    activationBias = c.f("activationBias");
    if (tLegacy != nullptr) {
      (void)c.f("stemStateFuelWeight");  // retired with the weighted state byte (D165)
    }
    tasteRadiusFactor = c.f("tasteRadiusFactor");
    senseConeDirection = c.f("senseConeDirection");
    senseConeHalfAngle = c.f("senseConeHalfAngle");
    senseConeRangeFactor = c.f("senseConeRangeFactor");
    startingStore = c.f("startingStore");
    biteBytes = c.f("biteBytes");
    cellGraceGene = c.f("cellGraceGene");
    // D148: the one key a file may leave out. A file written before the self weight existed
    // loads with its seed (LocusGenes{}: 0, activation as before); the writer always writes it.
    if (c.has("selfWeight")) {
      selfWeight = c.f("selfWeight");
    }
    // D165: the thresholds replace D162's attention weights. A file of the format before
    // (evolab.genome/2) carries the weights (all four, or none if written before D162) and no
    // thresholds: the weights are read and dropped, and the cell takes the seed thresholds
    // (LocusGenes{}).
    if (tLegacy != nullptr) {
      if (c.has("tasteWeight")) {
        for (const char* key : {"tasteWeight", "touchWeight", "solidWeight", "lightWeight"}) {
          (void)c.f(key);
        }
      }
    } else {
      std::vector<std::uint8_t> t = readLevelList(c, "senseThresholds");
      // Written before 2026-12-02, one level per bit, touch's included: touch has no threshold
      // now (yes or no), so its level is dropped.
      if (t.size() == kSignalBits) {
        t.erase(t.begin() + static_cast<std::ptrdiff_t>(SenseBit::Touch));
      }
      if (t.size() != senseThresholds.size()) {
        throw ReadError(c.path("senseThresholds") + ": expected " +
                        std::to_string(senseThresholds.size()) + " levels");
      }
      std::copy(t.begin(), t.end(), senseThresholds.begin());
    }
    const Json& list = arrayAt(c, "energyRegister");
    templates.clear();
    std::vector<std::vector<float>>* levels = nullptr;
    if (tLegacy != nullptr) {
      tLegacy->levels.emplace_back();
      levels = &tLegacy->levels.back();
    }
    for (std::size_t i = 0; i < list.items.size(); ++i) {
      templates.push_back(readTemplate(
          list.items[i], c.path("energyRegister") + "[" + std::to_string(i) + "]", levels));
    }
    c.done();
  }
  in.done();
  return genes;
}

AxonGenes readAxon(const Json& v, const std::string& path) {
  In in(v, path);
  AxonGenes genes;
  auto& [src, dst, believeWeightGene, believeLearnRate, ruleA, ruleB, ruleC, ruleD,
         feedWeightGene, feedLearnRate, upkeepGraceGene, boneRestLength, boneAngle, boneMuscle,
         srcSocket, dstSocket] = genes;  // exact field count (law 3)
  src = in.id("src");
  dst = in.id("dst");
  {
    In a(in.at("assembly"), in.path("assembly"));
    srcSocket = a.socket("srcSocket");
    dstSocket = a.socket("dstSocket");
    boneRestLength = a.f("boneRestLength");
    boneAngle = a.f("boneAngle");
    boneMuscle = a.b("boneMuscle");
    a.done();
  }
  {
    In c(in.at("component"), in.path("component"));
    believeWeightGene = c.f("believeWeightGene");
    believeLearnRate = c.f("believeLearnRate");
    ruleA = c.f("ruleA");
    ruleB = c.f("ruleB");
    ruleC = c.f("ruleC");
    ruleD = c.f("ruleD");
    feedWeightGene = c.f("feedWeightGene");
    feedLearnRate = c.f("feedLearnRate");
    // Retired with the axon's short-term plasticity (2026-12-02): files written before it (of
    // either format) carry these three; they are read (still checked as numbers) and ignored.
    for (const char* retired : {"stpUse", "stpRecoveryTicks", "stpFacilitationTicks"}) {
      if (c.has(retired)) {
        (void)c.f(retired);
      }
    }
    upkeepGraceGene = c.f("upkeepGraceGene");
    c.done();
  }
  in.done();
  return genes;
}

OrganismGenes readOrganism(const Json& v, const std::string& path) {
  In in(v, path);
  OrganismGenes g;
  auto& [peripheralStoreCapFactor, hubStoreCapFactor, tumbleRateFactor, tumbleTurnFactor,
         tumbleChiralityBias, perceptorLightWeight, eligibilityTicks, forgetTicks, handedness] =
      g;  // exact field count (law 3)
  peripheralStoreCapFactor = in.f("peripheralStoreCapFactor");
  hubStoreCapFactor = in.f("hubStoreCapFactor");
  tumbleRateFactor = in.f("tumbleRateFactor");
  tumbleTurnFactor = in.f("tumbleTurnFactor");
  tumbleChiralityBias = in.f("tumbleChiralityBias");
  perceptorLightWeight = in.f("perceptorLightWeight");
  eligibilityTicks = in.f("eligibilityTicks");
  forgetTicks = in.f("forgetTicks");
  const std::string hand = in.s("handedness");
  if (hand == handName(Handedness::Right)) {
    handedness = Handedness::Right;
  } else if (hand == handName(Handedness::Left)) {
    handedness = Handedness::Left;
  } else {
    throw ReadError(in.path("handedness") + ": expected \"right\" or \"left\"");
  }
  in.done();
  return g;
}

FruitingGenes readFruiting(const Json& v, const std::string& path) {
  In in(v, path);
  FruitingGenes f;
  auto& [cord, placenta, buildOrder] = f;  // exact field counts (law 3)
  auto& [cordLength, exitSocket, cordAxon] = cord;
  auto& [storeCapacity, cell, feedAxon] = placenta;
  {
    const Json& list = arrayAt(in, "buildOrder");
    buildOrder.clear();
    for (std::size_t i = 0; i < list.items.size(); ++i) {
      buildOrder.push_back(static_cast<std::uint32_t>(
          In::readUnsigned(list.items[i], in.path("buildOrder") + "[" + std::to_string(i) + "]",
                           std::numeric_limits<std::uint32_t>::max())));
    }
  }
  {
    In c(in.at("cord"), in.path("cord"));
    cordLength = c.f("restLength");
    exitSocket = static_cast<std::uint8_t>(c.u("exitSocket", 255));
    cordAxon = readAxon(c.at("axon"), c.path("axon"));
    c.done();
  }
  {
    In p(in.at("placenta"), in.path("placenta"));
    storeCapacity = p.f("storeCapacity");
    cell = readLocus(p.at("cell"), p.path("cell"), nullptr);
    feedAxon = readAxon(p.at("feedAxon"), p.path("feedAxon"));
    p.done();
  }
  in.done();
  return f;
}

void readRecords(const Json& v, const std::string& path, StemAssemblyPlan& plan) {
  In in(v, path);
  auto& [loci, binds, chains] = plan;  // exact field count (law 3); loci come from "loci"
  (void)loci;
  binds.clear();
  chains.clear();
  const Json& bList = arrayAt(in, "binds");
  for (std::size_t i = 0; i < bList.items.size(); ++i) {
    In b(bList.items[i], in.path("binds") + "[" + std::to_string(i) + "]");
    StemBindRecord r;
    auto& [hub, peripheral, hubSlot, face, restLength, muscle] = r;
    hub = static_cast<std::uint32_t>(b.u("hubNodeId", std::numeric_limits<std::uint32_t>::max()));
    peripheral = static_cast<std::uint32_t>(
        b.u("peripheralNodeId", std::numeric_limits<std::uint32_t>::max()));
    hubSlot = static_cast<std::uint8_t>(b.u("hubSlot", 255));
    face = static_cast<std::uint8_t>(b.u("peripheralFace", 255));
    restLength = b.f("restLength");
    muscle = b.b("muscleBundle");
    b.done();
    binds.push_back(r);
  }
  const Json& cList = arrayAt(in, "chains");
  for (std::size_t i = 0; i < cList.items.size(); ++i) {
    In c(cList.items[i], in.path("chains") + "[" + std::to_string(i) + "]");
    StemChainRecord r;
    auto& [parent, child, angle, restLength, muscle] = r;
    parent = static_cast<std::uint32_t>(
        c.u("parentNodeId", std::numeric_limits<std::uint32_t>::max()));
    child = static_cast<std::uint32_t>(c.u("childNodeId", std::numeric_limits<std::uint32_t>::max()));
    angle = c.f("segmentAngleOffset");
    restLength = c.f("restLength");
    muscle = c.b("muscleBundle");
    c.done();
    chains.push_back(r);
  }
  in.done();
}

}  // namespace

std::string geneFloatText(float value) {
  if (!std::isfinite(value)) {
    throw std::invalid_argument("genome: a non-finite value cannot be written");
  }
  // D121: a real gene is held to 6 decimals and written as exactly that text, which reads back
  // to the same float. A value not held to 6 decimals is not a gene of a genome made by the
  // copy, the spawn, extractGenome or the reader, and is refused rather than rounded on save.
  const std::string text = geneDecimalText(value);
  if (!sameBits(geneTextToFloat(text), value)) {
    throw std::invalid_argument("genome: a real gene not held to 6 decimals cannot be written: " +
                                text);
  }
  return text;
}

std::string genomeToJson(const Genome& genome, std::string_view note) {
  const auto& [morphology, loci, axons, organism, fruiting, lineage] = genome;  // exact field count (law 3)
  if (morphology.loci.size() != loci.size()) {
    throw std::invalid_argument("genome: loci and morphology loci differ in number");
  }
  for (std::size_t i = 0; i < loci.size(); ++i) {
    const auto& [nodeId, type] = morphology.loci[i];  // exact field count (law 3)
    (void)type;
    if (nodeId != loci[i].locusId) {
      throw std::invalid_argument("genome: locus " + std::to_string(i) +
                                  ": morphology id and gene id differ");
    }
  }
  std::string out;
  Obj top(out, 0);
  top.raw("format", quoted(kGenomeFormat));
  if (!note.empty()) {
    top.raw("note", quoted(note));
  }
  top.key("loci");
  {
    std::vector<std::size_t> index(loci.size());
    for (std::size_t i = 0; i < index.size(); ++i) index[i] = i;
    objArray(out, top.inner(), index, [&](std::string& s, int in, std::size_t i) {
      writeLocus(s, in, loci[i], &morphology.loci[i].type);
    });
  }
  top.key("axons");
  objArray(out, top.inner(), axons, writeAxon);
  top.key("organism");
  writeOrganism(out, top.inner(), organism);
  top.key("fruiting");
  writeFruiting(out, top.inner(), fruiting);
  top.key("assemblyRecords");
  writeRecords(out, top.inner(), morphology);
  top.key("lineage");  // D129
  {
    const auto& [generation, planId, parentPlanId] = lineage;  // exact field count (law 3)
    Obj l(out, top.inner());
    l.raw("generation", std::to_string(generation));
    l.raw("planId", std::to_string(planId));
    l.raw("parentPlanId", std::to_string(parentPlanId));
    l.close();
  }
  top.close();
  out += "\n";
  return out;
}

bool genomeFromJson(std::string_view text, Genome& out, std::string* error) {
  try {
    const Json doc = Parser(text).document();
    In top(doc, "genome");
    const std::string format = top.s("format");
    LegacyRead legacyRead;
    if (format == kGenomeFormatLegacy) {
      tLegacy = &legacyRead;  // D165: the format before the bit fields, converted below
    } else if (format != kGenomeFormat) {
      top.fail("format \"" + format + "\" is not \"" + kGenomeFormat + "\"");
    }
    struct Reset {
      ~Reset() { tLegacy = nullptr; }
    } reset;
    if (top.has("note")) {
      (void)top.s("note");
    }
    Genome genome;
    auto& [morphology, loci, axons, organism, fruiting, lineage] = genome;  // exact field count (law 3)
    {
      const Json& list = arrayAt(top, "loci");
      for (std::size_t i = 0; i < list.items.size(); ++i) {
        NeuronType type = NeuronType::None;
        LocusGenes genes = readLocus(list.items[i], "genome.loci[" + std::to_string(i) + "]", &type);
        StemLocusSpec spec;
        auto& [nodeId, specType] = spec;  // exact field count (law 3)
        nodeId = genes.locusId;
        specType = type;
        morphology.loci.push_back(spec);
        loci.push_back(std::move(genes));
      }
    }
    {
      const Json& list = arrayAt(top, "axons");
      for (std::size_t i = 0; i < list.items.size(); ++i) {
        axons.push_back(readAxon(list.items[i], "genome.axons[" + std::to_string(i) + "]"));
      }
    }
    organism = readOrganism(top.at("organism"), "genome.organism");
    fruiting = readFruiting(top.at("fruiting"), "genome.fruiting");
    readRecords(top.at("assemblyRecords"), "genome.assemblyRecords", morphology);
    {
      In l(top.at("lineage"), "genome.lineage");  // D129
      auto& [generation, planId, parentPlanId] = lineage;  // exact field count (law 3)
      generation = static_cast<std::uint32_t>(
          l.u("generation", std::numeric_limits<std::uint32_t>::max()));
      planId = l.u("planId", std::numeric_limits<std::uint64_t>::max());
      parentPlanId = l.u("parentPlanId", std::numeric_limits<std::uint64_t>::max());
      l.done();
    }
    top.done();
    // D165: a file of the format before: each template's pattern from its old expected levels at
    // the cell's (seed) thresholds, care on every wired slot (setTemplateFromLevels).
    if (tLegacy != nullptr) {
      const auto convert = [&](LocusGenes& cell, std::uint32_t id,
                               const std::vector<std::vector<float>>& levels) {
        for (std::size_t t = 0; t < cell.energyRegister.templates.size() && t < levels.size(); ++t) {
          RegisterTemplate& tpl = cell.energyRegister.templates[t];
          setTemplateFromLevels(tpl, levels[t], genomeWiredSlots(genome, id, levels[t].size()),
                                cell.senseThresholds);
        }
      };
      for (std::size_t i = 0; i < loci.size() && i < legacyRead.levels.size(); ++i) {
        convert(loci[i], loci[i].locusId, legacyRead.levels[i]);
      }
      if (legacyRead.levels.size() > loci.size()) {
        convert(fruiting.placenta.cell, 0, legacyRead.levels[loci.size()]);
      }
    }
    // D121: a genome loaded has its real genes held to 6 decimals (a file this writer wrote
    // already holds them: then this changes nothing).
    holdGeneDecimals(genome);
    out = std::move(genome);
    return true;
  } catch (const ReadError& e) {
    if (error != nullptr) {
      *error = e.what();
    }
    return false;
  }
}

bool saveGenomeFile(const std::string& path, const Genome& genome, std::string_view note,
                    std::string* error) {
  std::string text;
  try {
    text = genomeToJson(genome, note);
  } catch (const std::exception& e) {
    if (error != nullptr) *error = e.what();
    return false;
  }
  std::ofstream file(path, std::ios::binary | std::ios::trunc);
  file << text;
  file.close();
  if (!file) {
    if (error != nullptr) *error = "cannot write " + path;
    return false;
  }
  return true;
}

bool loadGenomeFile(const std::string& path, Genome& out, std::string* error) {
  std::ifstream file(path, std::ios::binary);
  if (!file) {
    if (error != nullptr) *error = "cannot open " + path;
    return false;
  }
  std::ostringstream text;
  text << file.rdbuf();
  std::string why;
  if (!genomeFromJson(text.str(), out, &why)) {
    if (error != nullptr) *error = path + ": " + why;
    return false;
  }
  return true;
}

}  // namespace evolab
