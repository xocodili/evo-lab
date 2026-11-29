#include "harness/MiniJson.hpp"

#include <cctype>
#include <cstdio>
#include <cstdlib>

namespace evolab::harness::json {

const Value* Value::find(std::string_view key) const {
  for (const auto& [k, v] : fields) {
    if (k == key) {
      return &v;
    }
  }
  return nullptr;
}

namespace {

struct Parser {
  std::string_view s;
  std::size_t i = 0;
  std::string error;

  bool fail(const std::string& what) {
    if (error.empty()) {
      error = what + " at offset " + std::to_string(i);
    }
    return false;
  }
  void ws() {
    while (i < s.size() && std::isspace(static_cast<unsigned char>(s[i]))) {
      ++i;
    }
  }
  bool literal(std::string_view word) {
    if (s.substr(i, word.size()) != word) {
      return fail("expected " + std::string(word));
    }
    i += word.size();
    return true;
  }
  bool string(std::string& out) {
    if (i >= s.size() || s[i] != '"') {
      return fail("expected a string");
    }
    ++i;
    out.clear();
    while (i < s.size() && s[i] != '"') {
      char c = s[i++];
      if (c == '\\') {
        if (i >= s.size()) {
          return fail("bad escape");
        }
        const char e = s[i++];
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
            if (i + 4 > s.size()) {
              return fail("bad \\u escape");
            }
            const unsigned code = static_cast<unsigned>(
                std::strtoul(std::string(s.substr(i, 4)).c_str(), nullptr, 16));
            i += 4;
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
          default: return fail("bad escape");
        }
      } else {
        out += c;
      }
    }
    if (i >= s.size()) {
      return fail("unterminated string");
    }
    ++i;
    return true;
  }
  bool value(Value& v, int depth) {
    if (depth > 64) {
      return fail("too deep");
    }
    ws();
    if (i >= s.size()) {
      return fail("unexpected end");
    }
    const char c = s[i];
    if (c == '{') {
      v.type = Value::Type::Object;
      ++i;
      ws();
      if (i < s.size() && s[i] == '}') {
        ++i;
        return true;
      }
      while (true) {
        ws();
        std::string key;
        if (!string(key)) {
          return false;
        }
        ws();
        if (i >= s.size() || s[i] != ':') {
          return fail("expected ':'");
        }
        ++i;
        Value child;
        if (!value(child, depth + 1)) {
          return false;
        }
        if (v.find(key) != nullptr) {
          return fail("duplicate key " + key);
        }
        v.fields.emplace_back(std::move(key), std::move(child));
        ws();
        if (i < s.size() && s[i] == ',') {
          ++i;
          continue;
        }
        if (i < s.size() && s[i] == '}') {
          ++i;
          return true;
        }
        return fail("expected ',' or '}'");
      }
    }
    if (c == '[') {
      v.type = Value::Type::Array;
      ++i;
      ws();
      if (i < s.size() && s[i] == ']') {
        ++i;
        return true;
      }
      while (true) {
        Value child;
        if (!value(child, depth + 1)) {
          return false;
        }
        v.items.push_back(std::move(child));
        ws();
        if (i < s.size() && s[i] == ',') {
          ++i;
          continue;
        }
        if (i < s.size() && s[i] == ']') {
          ++i;
          return true;
        }
        return fail("expected ',' or ']'");
      }
    }
    if (c == '"') {
      v.type = Value::Type::String;
      return string(v.text);
    }
    if (c == 't') {
      v.type = Value::Type::Bool;
      v.boolean = true;
      return literal("true");
    }
    if (c == 'f') {
      v.type = Value::Type::Bool;
      v.boolean = false;
      return literal("false");
    }
    if (c == 'n') {
      v.type = Value::Type::Null;
      return literal("null");
    }
    if (c == '-' || std::isdigit(static_cast<unsigned char>(c))) {
      std::size_t j = i;
      while (j < s.size() && (std::isdigit(static_cast<unsigned char>(s[j])) || s[j] == '-' ||
                              s[j] == '+' || s[j] == '.' || s[j] == 'e' || s[j] == 'E')) {
        ++j;
      }
      const std::string number(s.substr(i, j - i));
      char* endp = nullptr;
      v.type = Value::Type::Number;
      v.number = std::strtod(number.c_str(), &endp);
      if (endp == nullptr || *endp != '\0') {
        return fail("bad number");
      }
      i = j;
      return true;
    }
    return fail("unexpected character");
  }
};

}  // namespace

bool parse(std::string_view text, Value& out, std::string* error) {
  Parser p{text};
  Value v;
  bool ok = p.value(v, 0);
  if (ok) {
    p.ws();
    if (p.i != text.size()) {
      ok = p.fail("trailing text");
    }
  }
  if (!ok) {
    if (error != nullptr) {
      *error = p.error;
    }
    return false;
  }
  out = std::move(v);
  return true;
}

std::string quote(std::string_view s) {
  std::string out = "\"";
  for (const char c : s) {
    switch (c) {
      case '"': out += "\\\""; break;
      case '\\': out += "\\\\"; break;
      case '\n': out += "\\n"; break;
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
  return out + "\"";
}

}  // namespace evolab::harness::json
