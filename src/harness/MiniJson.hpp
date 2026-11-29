#pragma once

// A small strict JSON reader for the harness's own files (the search gene list). Objects keep
// their keys in file order. No third-party library (as sim/GenomeIO).

#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace evolab::harness::json {

struct Value {
  enum class Type { Null, Bool, Number, String, Array, Object };
  Type type = Type::Null;
  bool boolean = false;
  double number = 0.0;
  std::string text;
  std::vector<Value> items;                          // Array
  std::vector<std::pair<std::string, Value>> fields;  // Object, in file order

  bool isNull() const { return type == Type::Null; }
  // The field of an object, or nullptr.
  const Value* find(std::string_view key) const;
};

// Parse a whole document. False (and `error`) on any syntax error or trailing text.
bool parse(std::string_view text, Value& out, std::string* error = nullptr);

// A string as a JSON string literal (quoted and escaped).
std::string quote(std::string_view s);

}  // namespace evolab::harness::json
