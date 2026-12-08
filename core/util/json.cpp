#include "json.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace dob::json {

namespace {
const Value& nullValue() {
  static const Value v;
  return v;
}
const std::string& emptyString() {
  static const std::string s;
  return s;
}

struct Parser {
  std::string_view t;
  size_t i = 0;
  std::string err;
  int depth = 0;

  bool fail(const char* msg) {
    if (err.empty()) {
      err = msg;
      err += " at offset ";
      err += std::to_string(i);
    }
    return false;
  }
  void ws() {
    while (i < t.size() && (t[i] == ' ' || t[i] == '\t' || t[i] == '\n' || t[i] == '\r')) i++;
  }
  bool lit(const char* s) {
    size_t n = std::strlen(s);
    if (t.substr(i, n) == s) {
      i += n;
      return true;
    }
    return false;
  }
  static void putUtf8(std::string& out, uint32_t cp) {
    if (cp < 0x80) {
      out += static_cast<char>(cp);
    } else if (cp < 0x800) {
      out += static_cast<char>(0xC0 | (cp >> 6));
      out += static_cast<char>(0x80 | (cp & 0x3F));
    } else if (cp < 0x10000) {
      out += static_cast<char>(0xE0 | (cp >> 12));
      out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
      out += static_cast<char>(0x80 | (cp & 0x3F));
    } else {
      out += static_cast<char>(0xF0 | (cp >> 18));
      out += static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
      out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
      out += static_cast<char>(0x80 | (cp & 0x3F));
    }
  }
  bool hex4(uint32_t& v) {
    if (i + 4 > t.size()) return fail("bad \\u escape");
    v = 0;
    for (int k = 0; k < 4; k++) {
      char c = t[i++];
      v <<= 4;
      if (c >= '0' && c <= '9') v |= c - '0';
      else if (c >= 'a' && c <= 'f') v |= c - 'a' + 10;
      else if (c >= 'A' && c <= 'F') v |= c - 'A' + 10;
      else return fail("bad hex digit");
    }
    return true;
  }
  bool str(std::string& out) {
    if (i >= t.size() || t[i] != '"') return fail("expected string");
    i++;
    while (i < t.size()) {
      char c = t[i++];
      if (c == '"') return true;
      if (static_cast<unsigned char>(c) < 0x20) return fail("control character in string");
      if (c != '\\') {
        out += c;
        continue;
      }
      if (i >= t.size()) break;
      char e = t[i++];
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
          uint32_t cp;
          if (!hex4(cp)) return false;
          if (cp >= 0xD800 && cp <= 0xDBFF) {  // surrogate pair
            if (i + 6 <= t.size() && t[i] == '\\' && t[i + 1] == 'u') {
              i += 2;
              uint32_t lo;
              if (!hex4(lo)) return false;
              if (lo < 0xDC00 || lo > 0xDFFF) return fail("bad surrogate");
              cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
            } else {
              return fail("lone surrogate");
            }
          }
          putUtf8(out, cp);
          break;
        }
        default: return fail("bad escape");
      }
    }
    return fail("unterminated string");
  }
  bool number(double& out) {
    size_t s = i;
    if (i < t.size() && t[i] == '-') i++;
    if (i >= t.size()) return fail("bad number");
    if (t[i] == '0') {
      i++;
    } else if (t[i] >= '1' && t[i] <= '9') {
      while (i < t.size() && t[i] >= '0' && t[i] <= '9') i++;
    } else {
      return fail("bad number");
    }
    if (i < t.size() && t[i] == '.') {
      i++;
      if (i >= t.size() || t[i] < '0' || t[i] > '9') return fail("bad fraction");
      while (i < t.size() && t[i] >= '0' && t[i] <= '9') i++;
    }
    if (i < t.size() && (t[i] == 'e' || t[i] == 'E')) {
      i++;
      if (i < t.size() && (t[i] == '+' || t[i] == '-')) i++;
      if (i >= t.size() || t[i] < '0' || t[i] > '9') return fail("bad exponent");
      while (i < t.size() && t[i] >= '0' && t[i] <= '9') i++;
    }
    char buf[64];
    size_t n = i - s;
    if (n >= sizeof(buf)) return fail("number too long");
    std::memcpy(buf, t.data() + s, n);
    buf[n] = 0;
    out = std::strtod(buf, nullptr);
    return true;
  }
  bool value(Value& v) {
    if (++depth > 64) return fail("nesting too deep");
    ws();
    if (i >= t.size()) return fail("unexpected end");
    char c = t[i];
    bool ok = true;
    if (c == '{') {
      i++;
      v = Value::object();
      ws();
      if (i < t.size() && t[i] == '}') {
        i++;
      } else {
        while (true) {
          ws();
          std::string k;
          if (!str(k)) { ok = false; break; }
          ws();
          if (i >= t.size() || t[i] != ':') { ok = fail("expected ':'"); break; }
          i++;
          Value child;
          if (!value(child)) { ok = false; break; }
          v.items().emplace_back(std::move(k), std::move(child));
          ws();
          if (i < t.size() && t[i] == ',') { i++; continue; }
          if (i < t.size() && t[i] == '}') { i++; break; }
          ok = fail("expected ',' or '}'");
          break;
        }
      }
    } else if (c == '[') {
      i++;
      v = Value::array();
      ws();
      if (i < t.size() && t[i] == ']') {
        i++;
      } else {
        while (true) {
          Value child;
          if (!value(child)) { ok = false; break; }
          v.elements().push_back(std::move(child));
          ws();
          if (i < t.size() && t[i] == ',') { i++; continue; }
          if (i < t.size() && t[i] == ']') { i++; break; }
          ok = fail("expected ',' or ']'");
          break;
        }
      }
    } else if (c == '"') {
      std::string s;
      ok = str(s);
      if (ok) v = Value(std::move(s));
    } else if (c == 't') {
      ok = lit("true") ? (v = Value(true), true) : fail("bad literal");
    } else if (c == 'f') {
      ok = lit("false") ? (v = Value(false), true) : fail("bad literal");
    } else if (c == 'n') {
      ok = lit("null") ? (v = Value(), true) : fail("bad literal");
    } else {
      double d;
      ok = number(d);
      if (ok) v = Value(d);
    }
    depth--;
    return ok;
  }
};
}  // namespace

const std::string& Value::asStr() const { return type_ == Type::String ? s_ : emptyString(); }

const Value& Value::operator[](std::string_view key) const {
  const Value* v = find(key);
  return v ? *v : nullValue();
}

bool Value::has(std::string_view key) const { return find(key) != nullptr; }

Value* Value::find(std::string_view key) {
  if (type_ != Type::Object) return nullptr;
  for (auto& kv : obj_)
    if (kv.first == key) return &kv.second;
  return nullptr;
}

const Value* Value::find(std::string_view key) const {
  if (type_ != Type::Object) return nullptr;
  for (const auto& kv : obj_)
    if (kv.first == key) return &kv.second;
  return nullptr;
}

Value& Value::set(std::string_view key, Value v) {
  if (type_ != Type::Object) {
    *this = object();
  }
  for (auto& kv : obj_) {
    if (kv.first == key) {
      kv.second = std::move(v);
      return kv.second;
    }
  }
  obj_.emplace_back(std::string(key), std::move(v));
  return obj_.back().second;
}

bool Value::erase(std::string_view key) {
  if (type_ != Type::Object) return false;
  for (auto it = obj_.begin(); it != obj_.end(); ++it) {
    if (it->first == key) {
      obj_.erase(it);
      return true;
    }
  }
  return false;
}

const Value& Value::at(size_t i) const {
  if (type_ != Type::Array || i >= arr_.size()) return nullValue();
  return arr_[i];
}

Value& Value::push(Value v) {
  if (type_ != Type::Array) *this = array();
  arr_.push_back(std::move(v));
  return arr_.back();
}

void appendQuoted(std::string& out, std::string_view s) {
  out += '"';
  for (char c : s) {
    unsigned char u = static_cast<unsigned char>(c);
    switch (c) {
      case '"': out += "\\\""; break;
      case '\\': out += "\\\\"; break;
      case '\n': out += "\\n"; break;
      case '\r': out += "\\r"; break;
      case '\t': out += "\\t"; break;
      case '\b': out += "\\b"; break;
      case '\f': out += "\\f"; break;
      default:
        if (u < 0x20) {
          char buf[8];
          std::snprintf(buf, sizeof(buf), "\\u%04x", u);
          out += buf;
        } else {
          out += c;
        }
    }
  }
  out += '"';
}

void appendNumber(std::string& out, double v, int decimals) {
  if (!std::isfinite(v)) {
    out += "null";
    return;
  }
  char buf[40];
  if (decimals >= 0) {
    std::snprintf(buf, sizeof(buf), "%.*f", decimals, v);
    // Trim trailing zeros after the decimal point to keep messages short.
    char* dot = std::strchr(buf, '.');
    if (dot) {
      char* e = buf + std::strlen(buf) - 1;
      while (e > dot && *e == '0') *e-- = 0;
      if (e == dot) *e = 0;
    }
    if (std::strcmp(buf, "-0") == 0) std::strcpy(buf, "0");
  } else {
    if (v == std::floor(v) && std::fabs(v) < 9.0e15) {
      std::snprintf(buf, sizeof(buf), "%.0f", v);
    } else {
      std::snprintf(buf, sizeof(buf), "%.12g", v);
    }
  }
  out += buf;
}

void Value::dumpTo(std::string& out) const {
  switch (type_) {
    case Type::Null: out += "null"; break;
    case Type::Bool: out += b_ ? "true" : "false"; break;
    case Type::Number: appendNumber(out, n_); break;
    case Type::String: appendQuoted(out, s_); break;
    case Type::Array: {
      out += '[';
      bool first = true;
      for (const auto& e : arr_) {
        if (!first) out += ',';
        first = false;
        e.dumpTo(out);
      }
      out += ']';
      break;
    }
    case Type::Object: {
      out += '{';
      bool first = true;
      for (const auto& kv : obj_) {
        if (!first) out += ',';
        first = false;
        appendQuoted(out, kv.first);
        out += ':';
        kv.second.dumpTo(out);
      }
      out += '}';
      break;
    }
  }
}

std::string Value::dump() const {
  std::string s;
  dumpTo(s);
  return s;
}

Value Value::parse(std::string_view text, std::string* err) {
  Parser p;
  p.t = text;
  Value v;
  if (!p.value(v)) {
    if (err) *err = p.err;
    return Value();
  }
  p.ws();
  if (p.i != text.size()) {
    if (err) *err = "trailing characters at offset " + std::to_string(p.i);
    return Value();
  }
  if (err) err->clear();
  return v;
}

}  // namespace dob::json
