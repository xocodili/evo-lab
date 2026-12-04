#include "sim/GenomeIO.hpp"

#include "sim/BuildProgram.hpp"
#include "sim/GrowthPlacement.hpp"
#include "sim/LocalFrames.hpp"
#include "sim/NeuronSignal.hpp"

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <limits>
#include <map>
#include <memory>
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
void writeLocus(std::string& out, int indent, const LocusGenes& genes, const NeuronType* type,
                const std::string* name = nullptr) {
  const auto& [locusId, activationBias, tasteRadiusFactor, senseConeDirection,
               senseConeHalfAngle, senseConeRangeFactor, energyRegister, socketTypes,
               startingStore, biteBytes, cellGraceGene, selfWeight, senseThresholds] =
      genes;  // exact field count (law 3)
  const auto& [templates] = energyRegister;
  Obj o(out, indent);
  if (name != nullptr) {
    o.raw("name", quoted(*name));  // its recipe name (D173, format 4)
  }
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

void writeAxon(std::string& out, int indent, const AxonGenes& genes,
               const std::string* name = nullptr) {
  const auto& [src, dst, believeWeightGene, believeLearnRate, ruleA, ruleB, ruleC, ruleD,
               feedWeightGene, feedLearnRate, upkeepGraceGene, boneRestLength, boneMuscle,
               srcSocket, dstSocket] = genes;  // exact field count (law 3)
  Obj o(out, indent);
  if (name != nullptr) {
    o.raw("name", quoted(*name));  // its recipe name (D173, format 4)
  }
  o.raw("src", idText(src));
  o.raw("dst", idText(dst));
  o.key("assembly");
  {
    Obj a(out, o.inner());
    a.raw("srcSocket", socketText(srcSocket));
    a.raw("dstSocket", socketText(dstSocket));
    a.f("boneRestLength", boneRestLength);  // no "boneAngle" since D185 (2026-12-04)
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

// --- The program as text (D173, format 4) ---------------------------------------------------

using build::GeneKind;
using build::GenePath;
using build::Instruction;
using build::Op;
using build::TestMode;

const char* const kSenseWords[] = {"fill", "taste", "touch", "acting", "solid", "light"};
const char* const kSocketWords[] = {"junction", "vent", "budsite", "flagellum"};
const char* const kKindWords[] = {"none", "mouth", "perceptor", "computer", "actuator"};

template <std::size_t N>
std::string wordOrIndex(const char* const (&words)[N], int v) {
  return v >= 0 && v < static_cast<int>(N) ? std::string(words[v]) : "#" + std::to_string(v);
}

const char* opWord(Op op) {
  switch (op) {
    case Op::Ptr: return "PTR";
    case Op::To: return "TO";
    case Op::Back: return "BACK";
    case Op::Grow: return "GROW";
    case Op::Wire: return "WIRE";
    case Op::Bit: return "BIT";
    case Op::Is: return "IS";
    case Op::Has: return "HAS";
    case Op::Kind: return "KIND";
    case Op::Ge: return "GE";
    case Op::Do: return "DO";
    case Op::Jmp: return "JMP";
    case Op::JmpIf: return "JMP?";
    case Op::Set: return "SET";
    case Op::Add: return "ADD";
    case Op::Loop: return "LOOP";
    case Op::Birth: return "BIRTH";
    case Op::Rx: return "RX";
    case Op::Label: return "LABEL";
    case Op::LoopEnd: return "}";
  }
  throw std::invalid_argument("genome: unknown program operation");
}

std::string cellArg(const Genome& g, int v) {
  return v >= 0 && static_cast<std::size_t>(v) < cellRecipeCount(g)
             ? cellRecipeName(g, static_cast<std::size_t>(v))
             : "#" + std::to_string(v);
}
std::string axonArg(const Genome& g, int v) {
  return v >= 0 && static_cast<std::size_t>(v) < axonRecipeCount(g)
             ? axonRecipeName(g, static_cast<std::size_t>(v))
             : "#" + std::to_string(v);
}
std::string offsetText(int k) {
  return k == 0 ? "@" : k > 0 ? "@+" + std::to_string(k) : "@" + std::to_string(k);
}
std::string geneText(const GenePath& p) {
  switch (p.kind) {
    case GeneKind::Type: return "type[" + offsetText(p.offset) + "]";
    case GeneKind::Length: return "length[" + offsetText(p.offset) + "]";
    case GeneKind::Drive:
      return "drive[" + std::to_string(p.index) + "," + offsetText(p.offset) + "]";
    case GeneKind::Threshold: return "threshold[" + wordOrIndex(kSenseWords, p.index) + "]";
  }
  throw std::invalid_argument("genome: unknown gene path");
}
std::string templText(int t) {
  std::string out;
  for (int b = build::kLabelTemplateBits - 1; b >= 0; --b) {
    out += ((t >> b) & 1) != 0 ? '1' : '0';
  }
  return out;
}

std::string instructionText(const Genome& g, const Instruction& raw) {
  const Instruction in = build::canonicalInstruction(raw);
  if (!build::sameInstruction(in, raw)) {
    throw std::invalid_argument("genome: a program instruction is not canonical");
  }
  std::string out;
  if (build::opIsTest(in.op)) {
    out += in.mode == TestMode::If ? "IF " : in.mode == TestMode::And ? "AND " : "OR ";
    if (in.invert) {
      out += "NOT ";
    }
  }
  out += opWord(in.op);
  switch (in.op) {
    case Op::Ptr:
    case Op::Loop:
      out += " " + std::to_string(in.a);
      break;
    case Op::Grow:
      out += " " + cellArg(g, in.a) + " " + axonArg(g, in.b);
      break;
    case Op::Wire:
    case Op::Has:
      out += " " + axonArg(g, in.a);
      break;
    case Op::Bit:
    case Op::Rx:
      out += " " + wordOrIndex(kSenseWords, in.a);
      break;
    case Op::Is:
      out += " " + wordOrIndex(kSocketWords, in.a);
      break;
    case Op::Kind:
      out += " " + wordOrIndex(kKindWords, in.a);
      break;
    case Op::Label:
    case Op::Jmp:
    case Op::JmpIf:
      out += " " + templText(in.a);
      break;
    case Op::Ge:
    case Op::Set:
    case Op::Add:
      out += " " + geneText(in.gene) + " " + geneFloatText(in.value);
      break;
    default:
      break;
  }
  if (in.line != 0) {
    out += " ; " + std::to_string(in.line);
  }
  return out;
}

void writeProgram(std::string& out, int indent, const Genome& g) {
  if (g.program.empty()) {
    out += "[]";
    return;
  }
  out += "[";
  for (std::size_t i = 0; i < g.program.size(); ++i) {
    out += i == 0 ? "\n" : ",\n";
    out += std::string(static_cast<std::size_t>(indent + 2), ' ');
    out += quoted(instructionText(g, g.program[i]));
  }
  out += "\n" + std::string(static_cast<std::size_t>(indent), ' ') + "]";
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

LocusGenes readLocus(const Json& v, const std::string& path, NeuronType* type,
                     std::string* name = nullptr) {
  In in(v, path);
  if (name != nullptr) {
    *name = in.s("name");  // format 4: its recipe name
  }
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

AxonGenes readAxon(const Json& v, const std::string& path, std::string* name = nullptr) {
  In in(v, path);
  if (name != nullptr) {
    *name = in.s("name");  // format 4: its recipe name
  }
  AxonGenes genes;
  auto& [src, dst, believeWeightGene, believeLearnRate, ruleA, ruleB, ruleC, ruleD,
         feedWeightGene, feedLearnRate, upkeepGraceGene, boneRestLength, boneMuscle, srcSocket,
         dstSocket] = genes;  // exact field count (law 3)
  src = in.id("src");
  dst = in.id("dst");
  {
    In a(in.at("assembly"), in.path("assembly"));
    srcSocket = a.socket("srcSocket");
    dstSocket = a.socket("dstSocket");
    boneRestLength = a.f("boneRestLength");
    // Retired with the bone-angle gene (D185, 2026-12-04: a bone runs along its socket): files
    // written before it (any format) carry it; it is read (still checked as a number) and ignored.
    if (a.has("boneAngle")) {
      (void)a.f("boneAngle");
    }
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


// --- The program read from text (D173, format 4) ---------------------------------------------

std::vector<std::string> words(const std::string& text) {
  std::vector<std::string> out;
  std::string w;
  for (const char c : text) {
    if (c == ' ') {
      if (!w.empty()) out.push_back(w);
      w.clear();
    } else {
      w += c;
    }
  }
  if (!w.empty()) out.push_back(w);
  return out;
}

int readInt(const std::string& w, const std::string& path) {
  int v = 0;
  const char* b = w.data();
  const char* e = w.data() + w.size();
  const auto r = std::from_chars(b, e, v);
  if (w.empty() || r.ec != std::errc() || r.ptr != e || (w.size() > 1 && w[0] == '0') ||
      (w.size() > 2 && w[0] == '-' && w[1] == '0') || w == "-0") {
    throw ReadError(path + ": not an integer: \"" + w + "\"");
  }
  return v;
}

int readIndexWord(const std::string& w, const std::string& path) {
  if (w.size() < 2 || w[0] != '#') {
    throw ReadError(path + ": unknown word \"" + w + "\"");
  }
  return readInt(w.substr(1), path);
}

template <std::size_t N>
int readWord(const char* const (&list)[N], const std::string& w, const std::string& path) {
  for (std::size_t i = 0; i < N; ++i) {
    if (w == list[i]) return static_cast<int>(i);
  }
  const int v = readIndexWord(w, path);
  if (v >= 0 && v < static_cast<int>(N)) {
    throw ReadError(path + ": \"" + w + "\" is written as its word");
  }
  return v;
}

int readCellArg(const Genome& g, const std::string& w, const std::string& path) {
  if (!w.empty() && w[0] == '#') {
    const int v = readIndexWord(w, path);
    if (v >= 0 && static_cast<std::size_t>(v) < cellRecipeCount(g)) {
      throw ReadError(path + ": recipe \"" + w + "\" is written by its name");
    }
    return v;
  }
  const int v = cellRecipeByName(g, w);
  if (v < 0) throw ReadError(path + ": no cell recipe \"" + w + "\"");
  return v;
}

int readAxonArg(const Genome& g, const std::string& w, const std::string& path) {
  if (!w.empty() && w[0] == '#') {
    const int v = readIndexWord(w, path);
    if (v >= 0 && static_cast<std::size_t>(v) < axonRecipeCount(g)) {
      throw ReadError(path + ": recipe \"" + w + "\" is written by its name");
    }
    return v;
  }
  const int v = axonRecipeByName(g, w);
  if (v < 0) throw ReadError(path + ": no axon recipe \"" + w + "\"");
  return v;
}

int readTempl(const std::string& w, const std::string& path) {
  if (w.size() != static_cast<std::size_t>(build::kLabelTemplateBits)) {
    throw ReadError(path + ": a label template is " + std::to_string(build::kLabelTemplateBits) +
                    " binary digits: \"" + w + "\"");
  }
  int t = 0;
  for (const char c : w) {
    if (c != '0' && c != '1') throw ReadError(path + ": not a binary template: \"" + w + "\"");
    t = (t << 1) | (c == '1' ? 1 : 0);
  }
  return t;
}

int readOffset(const std::string& w, const std::string& path) {
  if (w == "@") return 0;
  if (w.size() < 3 || w[0] != '@' || (w[1] != '+' && w[1] != '-')) {
    throw ReadError(path + ": not a socket offset: \"" + w + "\"");
  }
  const int k = readInt(w.substr(2), path);
  if (k == 0) throw ReadError(path + ": offset 0 is written \"@\"");
  return w[1] == '-' ? -k : k;
}

GenePath readGenePath(const std::string& w, const std::string& path) {
  const std::size_t open = w.find('[');
  if (open == std::string::npos || w.back() != ']') {
    throw ReadError(path + ": not a gene: \"" + w + "\"");
  }
  const std::string name = w.substr(0, open);
  const std::string inside = w.substr(open + 1, w.size() - open - 2);
  GenePath p;
  if (name == "type" || name == "length") {
    p.kind = name == "type" ? GeneKind::Type : GeneKind::Length;
    p.offset = readOffset(inside, path);
  } else if (name == "drive") {
    const std::size_t comma = inside.find(',');
    if (comma == std::string::npos) throw ReadError(path + ": drive[t,@..] expected: \"" + w + "\"");
    p.kind = GeneKind::Drive;
    p.index = readInt(inside.substr(0, comma), path);
    p.offset = readOffset(inside.substr(comma + 1), path);
  } else if (name == "threshold") {
    p.kind = GeneKind::Threshold;
    p.index = readWord(kSenseWords, inside, path);
  } else {
    throw ReadError(path + ": unknown gene \"" + name + "\"");
  }
  return p;
}

float readReal(const std::string& w, const std::string& path) {
  Json v;
  v.kind = Json::Kind::Number;
  v.text = w;
  // The JSON number grammar, as a file's numbers are read.
  bool ok = !w.empty();
  std::size_t i = 0;
  if (ok && w[i] == '-') ++i;
  ok = ok && i < w.size() && std::isdigit(static_cast<unsigned char>(w[i]));
  if (!ok) throw ReadError(path + ": not a number: \"" + w + "\"");
  return In::readFloat(v, path);
}

Instruction readInstruction(const Genome& g, const std::string& text, const std::string& path) {
  Instruction in;
  std::string body = text;
  const std::size_t semi = text.find(" ; ");
  if (semi != std::string::npos) {
    in.line = readInt(text.substr(semi + 3), path);
    if (in.line == 0) throw ReadError(path + ": line 0 is not written");
    body = text.substr(0, semi);
  }
  std::vector<std::string> w = words(body);
  if (w.empty()) throw ReadError(path + ": an empty instruction");
  std::size_t k = 0;
  bool test = false;
  if (w[0] == "IF" || w[0] == "AND" || w[0] == "OR") {
    test = true;
    in.mode = w[0] == "IF" ? TestMode::If : w[0] == "AND" ? TestMode::And : TestMode::Or;
    ++k;
    if (k < w.size() && w[k] == "NOT") {
      in.invert = true;
      ++k;
    }
  }
  if (k >= w.size()) throw ReadError(path + ": no operation");
  bool found = false;
  for (int o = 0; o < build::kOpCount; ++o) {
    if (w[k] == opWord(static_cast<Op>(o))) {
      in.op = static_cast<Op>(o);
      found = true;
    }
  }
  if (!found) throw ReadError(path + ": unknown operation \"" + w[k] + "\"");
  if (test != build::opIsTest(in.op)) {
    throw ReadError(path + ": " + (test ? "not a test: \"" : "a test needs IF, AND or OR: \"") +
                    w[k] + "\"");
  }
  ++k;
  const auto arg = [&]() -> const std::string& {
    if (k >= w.size()) throw ReadError(path + ": missing argument");
    return w[k++];
  };
  switch (in.op) {
    case Op::Ptr:
    case Op::Loop: in.a = readInt(arg(), path); break;
    case Op::Grow:
      in.a = readCellArg(g, arg(), path);
      in.b = readAxonArg(g, arg(), path);
      break;
    case Op::Wire:
    case Op::Has: in.a = readAxonArg(g, arg(), path); break;
    case Op::Bit:
    case Op::Rx: in.a = readWord(kSenseWords, arg(), path); break;
    case Op::Is: in.a = readWord(kSocketWords, arg(), path); break;
    case Op::Kind: in.a = readWord(kKindWords, arg(), path); break;
    case Op::Label:
    case Op::Jmp:
    case Op::JmpIf: in.a = readTempl(arg(), path); break;
    case Op::Ge:
    case Op::Set:
    case Op::Add:
      in.gene = readGenePath(arg(), path);
      in.value = readReal(arg(), path);
      break;
    default: break;
  }
  if (k != w.size()) throw ReadError(path + ": trailing words in \"" + body + "\"");
  std::string joined;
  for (const std::string& x : w) joined += (joined.empty() ? "" : " ") + x;
  if (joined != body) throw ReadError(path + ": words are separated by one space");
  return in;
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
  const auto& [morphology, loci, axons, organism, fruiting, lineage, program] = genome;  // exact field count (law 3)
  (void)program;  // written by writeProgram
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
  top.key("recipes");  // D173: the parts library
  {
    Obj r(out, top.inner());
    r.key("cells");
    std::vector<std::size_t> index(loci.size());
    for (std::size_t i = 0; i < index.size(); ++i) index[i] = i;
    objArray(out, r.inner(), index, [&](std::string& s, int in, std::size_t i) {
      const std::string name = cellRecipeName(genome, i);
      writeLocus(s, in, loci[i], &morphology.loci[i].type, &name);
    });
    r.key("axons");
    std::vector<std::size_t> axonIndex(axons.size());
    for (std::size_t i = 0; i < axonIndex.size(); ++i) axonIndex[i] = i;
    objArray(out, r.inner(), axonIndex, [&](std::string& s, int in, std::size_t i) {
      const std::string name = axonRecipeName(genome, i);
      writeAxon(s, in, axons[i], &name);
    });
    r.close();
  }
  top.key("program");  // D173
  writeProgram(out, top.inner(), genome);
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

bool genomeFromJson(std::string_view text, Genome& out, std::string* error,
                    bool convertToProgram) {
  try {
    const Json doc = Parser(text).document();
    In top(doc, "genome");
    const std::string format = top.s("format");
    LegacyRead legacyRead;
    // D173: format 4 holds the recipes and the program; 3 and 2 are converted (below).
    const bool v4 = format == kGenomeFormat;
    if (format == kGenomeFormatLegacy) {
      tLegacy = &legacyRead;  // D165: the format before the bit fields, converted below
    } else if (!v4 && format != kGenomeFormat3) {
      top.fail("format \"" + format + "\" is not \"" + kGenomeFormat + "\"");
    }
    struct Reset {
      ~Reset() { tLegacy = nullptr; }
    } reset;
    if (top.has("note")) {
      (void)top.s("note");
    }
    Genome genome;
    auto& [morphology, loci, axons, organism, fruiting, lineage, program] = genome;  // exact field count (law 3)
    std::vector<std::string> cellNames;
    std::vector<std::string> axonNames;
    {
      // Format 4: recipes.cells and recipes.axons, each with its name; before: loci and axons.
      std::unique_ptr<In> recipes;
      if (v4) {
        recipes = std::make_unique<In>(top.at("recipes"), "genome.recipes");
      }
      In& from = v4 ? *recipes : top;
      const char* cellsKey = v4 ? "cells" : "loci";
      const char* axonsKey = v4 ? "axons" : "axons";
      const std::string base = v4 ? "genome.recipes." : "genome.";
      const Json& list = arrayAt(from, cellsKey);
      for (std::size_t i = 0; i < list.items.size(); ++i) {
        NeuronType type = NeuronType::None;
        std::string name;
        LocusGenes genes = readLocus(list.items[i],
                                     base + cellsKey + "[" + std::to_string(i) + "]", &type,
                                     v4 ? &name : nullptr);
        cellNames.push_back(name);
        StemLocusSpec spec;
        auto& [nodeId, specType] = spec;  // exact field count (law 3)
        nodeId = genes.locusId;
        specType = type;
        morphology.loci.push_back(spec);
        loci.push_back(std::move(genes));
      }
      const Json& axonList = arrayAt(from, axonsKey);
      for (std::size_t i = 0; i < axonList.items.size(); ++i) {
        std::string name;
        axons.push_back(readAxon(axonList.items[i],
                                 base + axonsKey + "[" + std::to_string(i) + "]",
                                 v4 ? &name : nullptr));
        axonNames.push_back(name);
      }
      if (v4) {
        recipes->done();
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
    // D173: the recipe names (derived) and the program, read against the recipes.
    if (v4) {
      for (std::size_t i = 0; i < cellNames.size(); ++i) {
        if (cellNames[i] != cellRecipeName(genome, i)) {
          throw ReadError("genome.recipes.cells[" + std::to_string(i) + "].name: \"" +
                          cellNames[i] + "\" is not \"" + cellRecipeName(genome, i) + "\"");
        }
      }
      for (std::size_t i = 0; i < axonNames.size(); ++i) {
        if (axonNames[i] != axonRecipeName(genome, i)) {
          throw ReadError("genome.recipes.axons[" + std::to_string(i) + "].name: \"" +
                          axonNames[i] + "\" is not \"" + axonRecipeName(genome, i) + "\"");
        }
      }
      const Json& list = arrayAt(top, "program");
      for (std::size_t i = 0; i < list.items.size(); ++i) {
        const std::string path = "genome.program[" + std::to_string(i) + "]";
        if (list.items[i].kind != Json::Kind::String) {
          throw ReadError(path + ": expected a string");
        }
        program.push_back(readInstruction(genome, list.items[i].text, path));
      }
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
    // D173, D183: a file of a format before the program is converted (recipes and the general
    // rule's program, on the file's own tree). One it cannot convert keeps none.
    if (!v4 && convertToProgram) {
      (void)convertToProgramGenome(genome);
    }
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
    // D173: a file holds a program genome. A genome with no program (a gen-0 spawn's, a body read
    // by extractGenome) is written converted (convertToProgramGenome), as a /3 file loads.
    if (genome.program.empty()) {
      Genome converted = genome;
      if (convertToProgramGenome(converted).converted) {
        // D183: the note says the program is the general rule's and its launch loop a seed.
        std::string marked(note);
        marked += marked.empty() ? "" : " ";
        marked += launchSeedNote();
        text = genomeToJson(converted, marked);
      } else {
        text = genomeToJson(converted, note);
      }
    } else {
      text = genomeToJson(genome, note);
    }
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

bool loadGenomeFile(const std::string& path, Genome& out, std::string* error,
                    bool convertToProgram) {
  std::ifstream file(path, std::ios::binary);
  if (!file) {
    if (error != nullptr) *error = "cannot open " + path;
    return false;
  }
  std::ostringstream text;
  text << file.rdbuf();
  std::string why;
  if (!genomeFromJson(text.str(), out, &why, convertToProgram)) {
    if (error != nullptr) *error = path + ": " + why;
    return false;
  }
  return true;
}

bool convertGenomeFile(const std::string& inPath, const std::string& outPath,
                       std::string* error) {
  std::ifstream file(inPath, std::ios::binary);
  if (!file) {
    if (error != nullptr) *error = "cannot open " + inPath;
    return false;
  }
  std::ostringstream text;
  text << file.rdbuf();
  std::string format;
  std::string oldNote;
  try {
    const Json doc = Parser(text.str()).document();
    In top(doc, "genome");
    format = top.s("format");
    if (top.has("note")) {
      oldNote = top.s("note");
    }
  } catch (const std::exception& e) {
    if (error != nullptr) *error = inPath + ": " + e.what();
    return false;
  }
  if (format == kGenomeFormat) {
    if (error != nullptr) {
      *error = inPath + ": already " + kGenomeFormat + " (a /4 file runs as it is; D183)";
    }
    return false;
  }
  // The file as it wrote it (the D165 and D121 steps of the reader apply), then the general rule.
  Genome genome;
  std::string why;
  if (!genomeFromJson(text.str(), genome, &why, false)) {
    if (error != nullptr) *error = inPath + ": " + why;
    return false;
  }
  const ProgramConversion conv = convertToProgramGenome(genome);
  if (!conv.converted) {
    if (error != nullptr) *error = inPath + ": the general rule cannot convert it: " + conv.why;
    return false;
  }
  std::string base = inPath;
  const std::size_t slash = base.find_last_of("/\\");
  if (slash != std::string::npos) base = base.substr(slash + 1);
  std::string note = oldNote;
  note += note.empty() ? "" : " ";
  note += "Converted to " + std::string(kGenomeFormat) + " from the " +
          format.substr(format.find_last_of('/')) + " file " + base +
          " (kept) by evo-lab --convert-genome (D173, D183)";
  note += conv.reanchored ? ": cells re-expressed in the growth tree's frames, every socket and "
                            "bone where it was. "
                          : ". ";
  note += launchSeedNote();
  return saveGenomeFile(outPath, genome, note, error);
}


// --- Conversion to a program genome (D173, D177, D183) ---------------------------------------
// One general rule (GenomeIO.hpp; D183: no program is written in C++, the founder's program is
// data). It knows no body: it reads the genome's build tree and axon genes.

namespace {

int recipeOfLocus(const Genome& g, std::uint32_t id) {
  for (std::size_t i = 0; i < g.loci.size(); ++i) {
    if (g.loci[i].locusId == id) return static_cast<int>(i);
  }
  return -1;
}

std::string idText(const Genome& g, std::uint32_t id) {
  const int r = recipeOfLocus(g, id);
  return (r >= 0 ? cellRecipeName(g, static_cast<std::size_t>(r)) : std::string("?")) + " (locus " +
         std::to_string(id) + ")";
}

// The launch loop's label templates: a seed (D68-style; launchSeedNote). Each LABEL carries the
// complement of the template its jumps name.
constexpr int kLaunchWait = 0b0001;
constexpr int kLaunchBorn = 0b0010;

}  // namespace

LocusGenes gestationValues(const LocusGenes& adult) {
  LocusGenes cell = adult;
  for (RegisterTemplate& t : cell.energyRegister.templates) {
    for (std::size_t s = 0; s < t.drive.size() && s < cell.socketTypes.size(); ++s) {
      if (cell.socketTypes[s] == SocketType::Junction) {
        t.drive[s] = static_cast<std::uint8_t>(kSignalLevelMax);
      }
    }
  }
  return cell;
}

const char* launchSeedNote() {
  return "Program: the general conversion rule (D183; no program is written in C++): each locus "
         "grown off the locus it grew from in build order, each GROW naming its joining axon's "
         "recipe; one WIRE per other axon gene naming its own recipe (D179); then the launch loop "
         "on the first cell (IF BIT fill, AND RX fill on each of its sockets that holds an inbound "
         "axon, JMP? born, JMP wait, LABEL born), then the adult values laid in (D181: each cell in "
         "build order, one SET drive[t,@+k] per valve whose adult level differs from its gestation "
         "level), then BIRTH. The recipes hold the gestation values (D155's seed: every child cell "
         "drives all its junctions at full, level 63, in every template; every other value the "
         "adult's). The launch loop and the setters are SEEDS (made-up starting values, "
         "D68-style), for evolution to change.";
}

BuildTree growthTree(const Genome& g) {
  BuildTree tree = genomeBuildTree(g);  // the build order (normalised), and the guess
  for (std::size_t i = 1; i < tree.size(); ++i) {
    for (std::size_t k = 0; k < i; ++k) {
      const std::uint32_t cand = tree[k].locusId;
      const bool grows = std::any_of(g.axons.begin(), g.axons.end(), [&](const AxonGenes& ax) {
        return ax.srcLocusId == cand && ax.dstLocusId == tree[i].locusId &&
               ax.srcSocket != kNoSocket;
      });
      if (grows) {
        tree[i].parentId = cand;
        break;
      }
    }
  }
  return tree;
}

namespace {

// The rule's program on `tree` (the genome's cells already written in that tree's frames).
build::Program programOnTree(const Genome& g, const BuildTree& tree, std::string* why) {
  const auto fail = [&](const std::string& w) {
    if (why != nullptr) *why = w;
    return build::Program{};
  };
  using build::Instruction;
  using build::Op;
  if (tree.empty()) return fail("no cells");
  if (tree.front().parentId != 0) return fail("the first cell has a parent");
  PlacentaSockets ps;
  if (!plannedPlacentaSockets(g, ps) || ps.feed == kNoSocket) return fail("no feed socket");
  std::map<std::uint32_t, std::uint32_t> parent;
  std::map<std::uint32_t, std::uint8_t> attach;  // the parent's socket a cell hangs off
  std::map<std::uint32_t, std::size_t> count;
  for (const LocusGenes& l : g.loci) count[l.locusId] = socketCount(l);
  build::Program p;
  const auto emitIn = [&](Instruction in) {
    in.line = static_cast<int>(p.size()) + 1;
    p.push_back(build::canonicalInstruction(in));
  };
  const auto emit = [&](Op op, int a = 0, int b = 0) {
    Instruction in;
    in.op = op;
    in.a = a;
    in.b = b;
    emitIn(in);
  };
  // 1. On the placenta: its feed socket, the first cell, onto it.
  const std::uint32_t root = tree.front().locusId;
  emit(Op::Ptr, ps.feed);
  emit(Op::Grow, recipeOfLocus(g, root), static_cast<int>(feedRecipeIndex(g)));
  emit(Op::To);
  std::uint32_t cursor = root;
  int pointer = 0;
  const auto turnTo = [&](int socket) {
    const int n = static_cast<int>(std::max<std::size_t>(1, count[cursor]));
    int d = ((socket - pointer) % n + n) % n;
    if (d > n / 2) d -= n;
    if (d != 0) emit(Op::Ptr, d);
    pointer = socket;
  };
  const auto pathUp = [&](std::uint32_t x) {
    std::vector<std::uint32_t> up = {x};
    while (parent.count(up.back()) != 0) up.push_back(parent[up.back()]);
    return up;  // x, its parent, ..., the root
  };
  const auto goTo = [&](std::uint32_t target) {
    const std::vector<std::uint32_t> down = pathUp(target);
    while (std::find(down.begin(), down.end(), cursor) == down.end()) {
      emit(Op::Back);
      pointer = attach[cursor];
      cursor = parent[cursor];
    }
    const auto at = std::find(down.begin(), down.end(), cursor);
    for (auto it = std::make_reverse_iterator(at); it != down.rend(); ++it) {
      turnTo(attach[*it]);
      emit(Op::To);
      cursor = *it;
      pointer = 0;
    }
  };
  // 2. Each other locus, in build order, off the locus it grew from.
  std::vector<bool> grown(g.axons.size(), false);
  for (std::size_t i = 1; i < tree.size(); ++i) {
    const std::uint32_t id = tree[i].locusId;
    const std::uint32_t par = tree[i].parentId;
    if (par == 0) return fail(idText(g, id) + " has no plan bone to a cell built before it");
    int gene = -1;
    for (std::size_t j = 0; j < g.axons.size(); ++j) {
      if (g.axons[j].srcLocusId == par && g.axons[j].dstLocusId == id) {
        gene = static_cast<int>(j);
        break;
      }
    }
    if (gene < 0) return fail("no axon gene from " + idText(g, par) + " to " + idText(g, id));
    const std::uint8_t s = g.axons[gene].srcSocket;
    const std::vector<float> lengths =
        recipePlannedLengths(g, static_cast<std::size_t>(recipeOfLocus(g, par)));
    if (s >= lengths.size() || lengths[s] != g.axons[gene].boneRestLength) {
      return fail(idText(g, par) + "'s socket " + std::to_string(s) + " plans another bone than " +
                  idText(g, id) + "'s");
    }
    for (const auto& [child, sock] : attach) {
      if (parent[child] == par && sock == s) {
        return fail(idText(g, par) + "'s socket " + std::to_string(s) + " grows two cells");
      }
    }
    goTo(par);
    turnTo(s);
    emit(Op::Grow, recipeOfLocus(g, id), gene);
    parent[id] = par;
    attach[id] = s;
    grown[static_cast<std::size_t>(gene)] = true;
  }
  // 3. Every other axon gene, one WIRE each from its source cell and socket, its own recipe.
  for (std::size_t j = 0; j < g.axons.size(); ++j) {
    if (grown[j]) continue;
    const AxonGenes& ax = g.axons[j];
    if (recipeOfLocus(g, ax.srcLocusId) < 0 || ax.srcSocket == kNoSocket) {
      return fail("axon gene " + std::to_string(j) + " has no source socket");
    }
    goTo(ax.srcLocusId);
    turnTo(ax.srcSocket);
    emit(Op::Wire, static_cast<int>(j));
  }
  // 4. The launch loop (a seed), on the first cell: its own fill, and what arrives at each of its
  // sockets that holds an inbound axon of the body.
  goTo(root);
  std::vector<int> inbound;
  for (const AxonGenes& ax : g.axons) {
    if (ax.dstLocusId == root && ax.srcLocusId != root && recipeOfLocus(g, ax.srcLocusId) >= 0 &&
        ax.dstSocket != kNoSocket && static_cast<std::size_t>(ax.dstSocket) < count[root]) {
      inbound.push_back(ax.dstSocket);
    }
  }
  std::sort(inbound.begin(), inbound.end());
  inbound.erase(std::unique(inbound.begin(), inbound.end()), inbound.end());
  if (!inbound.empty()) turnTo(inbound.front());
  emit(Op::Label, kLaunchWait);
  emitIn(build::bit(build::TestMode::If, SenseBit::Fill));
  for (const int s : inbound) {
    turnTo(s);
    emitIn(build::rx(build::TestMode::And, SenseBit::Fill));
  }
  if (!inbound.empty()) turnTo(inbound.front());  // each look starts where the first did
  emit(Op::JmpIf, build::complementTemplate(kLaunchBorn));
  emit(Op::Jmp, build::complementTemplate(kLaunchWait));
  emit(Op::Label, kLaunchBorn);
  // 5. The adult values laid in (D181, a seed; Paul 2026-12-04: "that's what unrolled DNA looks
  // like"): the genome's cells hold the adult values, its recipes will hold the gestation values
  // (gestationValues). Each cell in build order, the head walked there as for wiring, one
  // SET drive[t, @+k] per valve whose adult level differs from its gestation level (k the shortest
  // offset from the pointer, which stays where it arrived). Nothing else switches (D155 named the
  // register's valves).
  for (const BuildTreeEdge& e : tree) {
    const int r = recipeOfLocus(g, e.locusId);
    if (r < 0) continue;
    const LocusGenes& adult = g.loci[static_cast<std::size_t>(r)];
    const LocusGenes gestation = gestationValues(adult);
    bool there = false;
    for (std::size_t t = 0; t < adult.energyRegister.templates.size(); ++t) {
      const SocketLevels& want = adult.energyRegister.templates[t].drive;
      const SocketLevels& have = gestation.energyRegister.templates[t].drive;
      for (std::size_t s = 0; s < want.size(); ++s) {
        if (want[s] == have[s]) continue;
        if (!there) {
          goTo(e.locusId);
          there = true;
        }
        const int n = static_cast<int>(std::max<std::size_t>(1, count[cursor]));
        int k = ((static_cast<int>(s) - pointer) % n + n) % n;
        if (k > n / 2) k -= n;
        build::GenePath gene;
        gene.kind = build::GeneKind::Drive;
        gene.offset = k;
        gene.index = static_cast<int>(t);
        emitIn(build::set(gene, static_cast<float>(want[s])));
      }
    }
  }
  emit(Op::Birth);
  return p;
}

// The genome re-expressed in its growth tree's frames (keeping every socket and bone where it
// physically is), and that tree.
Genome inGrowthFrames(const Genome& genome, BuildTree& tree, bool* reanchored = nullptr) {
  tree = growthTree(genome);
  Genome g = genome;
  const BuildTree guess = genomeBuildTree(genome);
  bool same = guess.size() == tree.size();
  for (std::size_t i = 0; same && i < tree.size(); ++i) {
    same = guess[i].locusId == tree[i].locusId && guess[i].parentId == tree[i].parentId;
  }
  if (!same) reanchorGenome(g, genomeFrames(genome), &tree);
  if (reanchored != nullptr) *reanchored = !same;
  return g;
}

}  // namespace

build::Program generalBuildProgram(const Genome& genome, std::string* why) {
  BuildTree tree;
  const Genome g = inGrowthFrames(genome, tree);
  return programOnTree(g, tree, why);
}

ProgramConversion convertToProgramGenome(Genome& genome) {
  ProgramConversion result;
  if (!genome.program.empty()) {
    result.converted = true;
    return result;
  }
  std::string why;
  BuildTree tree;
  bool reanchored = false;
  Genome withProgram = inGrowthFrames(genome, tree, &reanchored);
  build::Program program = programOnTree(withProgram, tree, &why);
  if (program.empty()) {
    result.why = why;
    return result;
  }
  withProgram.program = std::move(program);
  // The program's tree (D177) must be the tree it was written on.
  const BuildTree built = genomeBuildTree(withProgram);
  bool same = built.size() == tree.size();
  for (std::size_t i = 0; same && i < tree.size(); ++i) {
    same = built[i].locusId == tree[i].locusId && built[i].parentId == tree[i].parentId;
  }
  if (!same) {
    result.why = "the program's tree is not the genome's";
    return result;
  }
  // D181: the recipes hold the gestation values; the program's setters hold the adult values.
  for (LocusGenes& cell : withProgram.loci) {
    cell = gestationValues(cell);
  }
  genome = std::move(withProgram);
  holdGeneDecimals(genome);  // D121: re-expressed bones held to 6 decimals
  result.converted = true;
  result.reanchored = reanchored;
  return result;
}

ProgramConversion rewriteGeneralProgram(Genome& genome) {
  if (genome.program.empty()) {
    return convertToProgramGenome(genome);
  }
  ProgramConversion result;
  // Its frames are its program's tree's (genomeBuildTree reads the program, D177).
  const BuildTree tree = genomeBuildTree(genome);
  std::string why;
  build::Program program = programOnTree(genome, tree, &why);
  if (program.empty()) {
    result.why = why;
    return result;
  }
  Genome rewritten = genome;
  rewritten.program = std::move(program);
  const BuildTree built = genomeBuildTree(rewritten);
  bool same = built.size() == tree.size();
  for (std::size_t i = 0; same && i < tree.size(); ++i) {
    same = built[i].locusId == tree[i].locusId && built[i].parentId == tree[i].parentId;
  }
  if (!same) {
    result.why = "the program's tree is not the genome's";
    return result;
  }
  for (LocusGenes& cell : rewritten.loci) {
    cell = gestationValues(cell);
  }
  genome = std::move(rewritten);
  holdGeneDecimals(genome);
  result.converted = true;
  return result;
}

}  // namespace evolab
