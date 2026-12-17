// SPDX-License-Identifier: GPL-3.0-or-later
/* Small strict JSON DOM parser shared by output profiles and host tests. */
#pragma once

#include <cerrno>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace ps5vol::json {

struct Value {
  enum class Type { Null, Bool, Number, String, Array, Object };

  Type type = Type::Null;
  bool bool_value = false;
  double number = 0;
  std::string string_value;
  std::vector<Value> array;
  std::vector<std::pair<std::string, Value>> object;

  bool is_null() const { return type == Type::Null; }
  bool is_bool() const { return type == Type::Bool; }
  bool is_number() const { return type == Type::Number; }
  bool is_string() const { return type == Type::String; }
  bool is_array() const { return type == Type::Array; }
  bool is_object() const { return type == Type::Object; }

  const Value *find(std::string_view key) const {
    if (type != Type::Object) return nullptr;
    for (const auto &entry : object)
      if (entry.first == key) return &entry.second;
    return nullptr;
  }
};

namespace detail {

class Parser {
public:
  explicit Parser(std::string_view text) : text_(text) {}

  bool parse(Value &out, std::string *error) {
    skip_ws();
    if (!parse_value(out, 0)) return fail(error);
    skip_ws();
    if (pos_ != text_.size()) {
      error_ = "unexpected trailing characters";
      return fail(error);
    }
    return true;
  }

private:
  std::string_view text_;
  size_t pos_ = 0;
  std::string error_;

  bool fail(std::string *error) {
    if (error) *error = error_ + " at byte " + std::to_string(pos_);
    return false;
  }
  bool set_error(const char *s) {
    if (error_.empty()) error_ = s;
    return false;
  }
  void skip_ws() {
    while (pos_ < text_.size() && (text_[pos_] == ' ' || text_[pos_] == '\t' ||
                                   text_[pos_] == '\r' || text_[pos_] == '\n'))
      ++pos_;
  }
  bool consume(char c) {
    if (pos_ < text_.size() && text_[pos_] == c) {
      ++pos_;
      return true;
    }
    return false;
  }
  bool parse_value(Value &out, int depth) {
    if (depth > 32) return set_error("nesting too deep");
    skip_ws();
    if (pos_ >= text_.size()) return set_error("unexpected end of input");
    const char c = text_[pos_];
    if (c == '{') return parse_object(out, depth);
    if (c == '[') return parse_array(out, depth);
    if (c == '"') {
      out.type = Value::Type::String;
      return parse_string(out.string_value);
    }
    if (c == 't') return parse_literal("true", out, true);
    if (c == 'f') return parse_literal("false", out, false);
    if (c == 'n') return parse_null(out);
    if (c == '-' || (c >= '0' && c <= '9')) return parse_number(out);
    return set_error("unexpected token");
  }
  bool parse_literal(const char *lit, Value &out, bool value) {
    const size_t n = std::strlen(lit);
    if (text_.substr(pos_, n) != lit) return set_error("invalid literal");
    pos_ += n;
    out.type = Value::Type::Bool;
    out.bool_value = value;
    return true;
  }
  bool parse_null(Value &out) {
    if (text_.substr(pos_, 4) != "null") return set_error("invalid literal");
    pos_ += 4;
    out = Value{};
    return true;
  }
  bool parse_number(Value &out) {
    const size_t start = pos_;
    if (consume('-')) {
      if (pos_ >= text_.size()) return set_error("invalid number");
    }
    if (pos_ < text_.size() && text_[pos_] == '0') {
      ++pos_;
    } else {
      if (pos_ >= text_.size() || text_[pos_] < '1' || text_[pos_] > '9')
        return set_error("invalid number");
      while (pos_ < text_.size() && text_[pos_] >= '0' && text_[pos_] <= '9')
        ++pos_;
    }
    if (pos_ < text_.size() && text_[pos_] == '.') {
      ++pos_;
      if (pos_ >= text_.size() || text_[pos_] < '0' || text_[pos_] > '9')
        return set_error("invalid number");
      while (pos_ < text_.size() && text_[pos_] >= '0' && text_[pos_] <= '9')
        ++pos_;
    }
    if (pos_ < text_.size() && (text_[pos_] == 'e' || text_[pos_] == 'E')) {
      ++pos_;
      if (pos_ < text_.size() && (text_[pos_] == '+' || text_[pos_] == '-'))
        ++pos_;
      if (pos_ >= text_.size() || text_[pos_] < '0' || text_[pos_] > '9')
        return set_error("invalid number");
      while (pos_ < text_.size() && text_[pos_] >= '0' && text_[pos_] <= '9')
        ++pos_;
    }
    const std::string number_text(text_.substr(start, pos_ - start));
    char *end = nullptr;
    const double parsed = std::strtod(number_text.c_str(), &end);
    if (!end || *end != '\0' || !std::isfinite(parsed))
      return set_error("invalid number");
    out.type = Value::Type::Number;
    out.number = parsed;
    return true;
  }
  static void append_utf8(unsigned long cp, std::string &out) {
    if (cp < 0x80) {
      out.push_back(static_cast<char>(cp));
    } else if (cp < 0x800) {
      out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
      out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else if (cp < 0x10000) {
      out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
      out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
      out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else {
      out.push_back(static_cast<char>(0xF0 | (cp >> 18)));
      out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
      out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
      out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    }
  }
  bool parse_hex4(unsigned long &out) {
    if (pos_ + 4 > text_.size()) return set_error("short unicode escape");
    out = 0;
    for (int i = 0; i < 4; ++i) {
      const char c = text_[pos_++];
      int v = -1;
      if (c >= '0' && c <= '9')
        v = c - '0';
      else if (c >= 'a' && c <= 'f')
        v = c - 'a' + 10;
      else if (c >= 'A' && c <= 'F')
        v = c - 'A' + 10;
      if (v < 0) return set_error("invalid unicode escape");
      out = out * 16 + static_cast<unsigned long>(v);
    }
    return true;
  }
  bool parse_string(std::string &out) {
    if (!consume('"')) return set_error("expected string");
    out.clear();
    while (pos_ < text_.size()) {
      const unsigned char c = static_cast<unsigned char>(text_[pos_++]);
      if (c == '"') return true;
      if (c < 0x20) return set_error("control character in string");
      if (c != '\\') {
        out.push_back(static_cast<char>(c));
        continue;
      }
      if (pos_ >= text_.size()) return set_error("unterminated escape");
      const char esc = text_[pos_++];
      switch (esc) {
      case '"':
        out.push_back('"');
        break;
      case '\\':
        out.push_back('\\');
        break;
      case '/':
        out.push_back('/');
        break;
      case 'b':
        out.push_back('\b');
        break;
      case 'f':
        out.push_back('\f');
        break;
      case 'n':
        out.push_back('\n');
        break;
      case 'r':
        out.push_back('\r');
        break;
      case 't':
        out.push_back('\t');
        break;
      case 'u': {
        unsigned long cp = 0;
        if (!parse_hex4(cp)) return false;
        if (cp >= 0xD800 && cp <= 0xDBFF) {
          if (pos_ + 2 > text_.size() || text_[pos_] != '\\' ||
              text_[pos_ + 1] != 'u')
            return set_error("missing low surrogate");
          pos_ += 2;
          unsigned long low = 0;
          if (!parse_hex4(low)) return false;
          if (low < 0xDC00 || low > 0xDFFF)
            return set_error("invalid low surrogate");
          cp = 0x10000 + ((cp - 0xD800) << 10) + (low - 0xDC00);
        } else if (cp >= 0xDC00 && cp <= 0xDFFF) {
          return set_error("unexpected low surrogate");
        }
        append_utf8(cp, out);
        break;
      }
      default:
        return set_error("invalid escape");
      }
    }
    return set_error("unterminated string");
  }
  bool parse_array(Value &out, int depth) {
    ++pos_;
    out.type = Value::Type::Array;
    skip_ws();
    if (consume(']')) return true;
    for (;;) {
      Value item;
      if (!parse_value(item, depth + 1)) return false;
      out.array.push_back(std::move(item));
      skip_ws();
      if (consume(']')) return true;
      if (!consume(',')) return set_error("expected ',' or ']'");
      skip_ws();
    }
  }
  bool parse_object(Value &out, int depth) {
    ++pos_;
    out.type = Value::Type::Object;
    skip_ws();
    if (consume('}')) return true;
    for (;;) {
      skip_ws();
      std::string key;
      if (!parse_string(key)) return false;
      skip_ws();
      if (!consume(':')) return set_error("expected ':'");
      Value value;
      if (!parse_value(value, depth + 1)) return false;
      out.object.emplace_back(std::move(key), std::move(value));
      skip_ws();
      if (consume('}')) return true;
      if (!consume(',')) return set_error("expected ',' or '}'");
    }
  }
};

} // namespace detail

inline bool parse(std::string_view text, Value &out,
                  std::string *error = nullptr) {
  out = Value{};
  detail::Parser parser(text);
  return parser.parse(out, error);
}

inline const Value *get_path(const Value &root, std::string_view path) {
  if (path.empty()) return &root;
  if (path[0] == '$') {
    path.remove_prefix(1);
    if (!path.empty() && path[0] == '.') path.remove_prefix(1);
    if (path.empty()) return &root;
  }
  const Value *cur = &root;
  size_t pos = 0;
  while (pos <= path.size()) {
    const size_t dot = path.find('.', pos);
    const std::string_view token = path.substr(
        pos, dot == std::string_view::npos ? path.size() - pos : dot - pos);
    if (token.empty()) return nullptr;
    if (!cur) return nullptr;
    if (cur->type == Value::Type::Object) {
      cur = cur->find(token);
    } else if (cur->type == Value::Type::Array) {
      size_t index = 0;
      for (char c : token) {
        if (c < '0' || c > '9') return nullptr;
        if (index > (static_cast<size_t>(-1) - (size_t)(c - '0')) / 10)
          return nullptr;
        index = index * 10 + static_cast<size_t>(c - '0');
      }
      cur = index < cur->array.size() ? &cur->array[index] : nullptr;
    } else {
      return nullptr;
    }
    if (dot == std::string_view::npos) break;
    pos = dot + 1;
  }
  return cur;
}

inline void trim_copy(std::string_view in, std::string_view &out) {
  size_t a = 0, b = in.size();
  while (a < b &&
         (in[a] == ' ' || in[a] == '\t' || in[a] == '\r' || in[a] == '\n'))
    ++a;
  while (b > a && (in[b - 1] == ' ' || in[b - 1] == '\t' || in[b - 1] == '\r' ||
                   in[b - 1] == '\n'))
    --b;
  out = in.substr(a, b - a);
}

inline bool to_int(const Value &value, int &out) {
  if (value.is_number()) {
    const double n = value.number;
    if (!std::isfinite(n) || n < -2147483648.0 || n > 2147483647.0)
      return false;
    const long long iv = static_cast<long long>(n);
    if (static_cast<double>(iv) != n) return false;
    out = static_cast<int>(iv);
    return true;
  }
  if (!value.is_string()) return false;
  std::string_view text;
  trim_copy(value.string_value, text);
  if (text.empty()) return false;
  bool neg = false;
  size_t i = 0;
  if (text[0] == '-') {
    neg = true;
    i = 1;
    if (i >= text.size()) return false;
  }
  long long v = 0;
  for (; i < text.size(); ++i) {
    const char c = text[i];
    if (c < '0' || c > '9') return false;
    v = v * 10 + (c - '0');
    if (v > 2147483648LL) return false;
  }
  if (neg) v = -v;
  if (v < -2147483648LL || v > 2147483647LL) return false;
  out = static_cast<int>(v);
  return true;
}

inline bool to_double(const Value &value, double &out) {
  if (value.is_number()) {
    if (!std::isfinite(value.number)) return false;
    out = value.number;
    return true;
  }
  if (!value.is_string()) return false;
  std::string_view text;
  trim_copy(value.string_value, text);
  if (text.empty()) return false;
  std::string clean(text);
  char *end = nullptr;
  const double v = std::strtod(clean.c_str(), &end);
  if (!end || *end != '\0' || !std::isfinite(v)) return false;
  out = v;
  return true;
}

inline void append_json_string(const std::string &in, std::string &out) {
  out.push_back('"');
  for (const unsigned char c : in) {
    switch (c) {
    case '"':
      out += "\\\"";
      break;
    case '\\':
      out += "\\\\";
      break;
    case '\b':
      out += "\\b";
      break;
    case '\f':
      out += "\\f";
      break;
    case '\n':
      out += "\\n";
      break;
    case '\r':
      out += "\\r";
      break;
    case '\t':
      out += "\\t";
      break;
    default:
      if (c < 0x20) {
        char buf[8];
        std::snprintf(buf, sizeof(buf), "\\u%04x", static_cast<unsigned>(c));
        out += buf;
      } else {
        out.push_back(static_cast<char>(c));
      }
      break;
    }
  }
  out.push_back('"');
}

inline void append_stringify(const Value &value, std::string &out) {
  switch (value.type) {
  case Value::Type::Null:
    out += "null";
    return;
  case Value::Type::Bool:
    out += value.bool_value ? "true" : "false";
    return;
  case Value::Type::Number: {
    char buf[64];
    std::snprintf(buf, sizeof(buf), "%.17g", value.number);
    out += buf;
    return;
  }
  case Value::Type::String:
    append_json_string(value.string_value, out);
    return;
  case Value::Type::Array:
    out.push_back('[');
    for (size_t i = 0; i < value.array.size(); ++i) {
      if (i) out.push_back(',');
      append_stringify(value.array[i], out);
    }
    out.push_back(']');
    return;
  case Value::Type::Object:
    out.push_back('{');
    for (size_t i = 0; i < value.object.size(); ++i) {
      if (i) out.push_back(',');
      append_json_string(value.object[i].first, out);
      out.push_back(':');
      append_stringify(value.object[i].second, out);
    }
    out.push_back('}');
    return;
  }
  out += "null";
}

inline std::string stringify(const Value &value) {
  std::string out;
  append_stringify(value, out);
  return out;
}

inline bool to_mute(const Value &value, int &out) {
  if (value.is_bool()) {
    out = value.bool_value ? 1 : 0;
    return true;
  }
  int n = 0;
  if (value.is_number()) {
    if (!to_int(value, n) || (n != 0 && n != 1)) return false;
    out = n;
    return true;
  }
  if (value.is_string()) {
    std::string_view text;
    trim_copy(value.string_value, text);
    if (text == "true" || text == "on") {
      out = 1;
      return true;
    }
    if (text == "false" || text == "off") {
      out = 0;
      return true;
    }
    if (to_int(value, n) && (n == 0 || n == 1)) {
      out = n;
      return true;
    }
  }
  return false;
}

} // namespace ps5vol::json
