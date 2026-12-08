// Small JSON library: a DOM value with parser and serializer, plus a streaming writer.
// No exceptions; parse errors are reported through an error string.
#pragma once
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace dob::json {

class Value {
 public:
  enum class Type : uint8_t { Null, Bool, Number, String, Array, Object };

  Value() = default;
  Value(std::nullptr_t) {}
  Value(bool b) : type_(Type::Bool), b_(b) {}
  Value(int v) : type_(Type::Number), n_(v) {}
  Value(int64_t v) : type_(Type::Number), n_(static_cast<double>(v)) {}
  Value(uint32_t v) : type_(Type::Number), n_(v) {}
  Value(double v) : type_(Type::Number), n_(v) {}
  Value(const char* s) : type_(Type::String), s_(s) {}
  Value(std::string s) : type_(Type::String), s_(std::move(s)) {}
  Value(std::string_view s) : type_(Type::String), s_(s) {}

  static Value array() { Value v; v.type_ = Type::Array; return v; }
  static Value object() { Value v; v.type_ = Type::Object; return v; }

  Type type() const { return type_; }
  bool isNull() const { return type_ == Type::Null; }
  bool isBool() const { return type_ == Type::Bool; }
  bool isNumber() const { return type_ == Type::Number; }
  bool isString() const { return type_ == Type::String; }
  bool isArray() const { return type_ == Type::Array; }
  bool isObject() const { return type_ == Type::Object; }

  // Typed reads with defaults (never fail).
  bool asBool(bool def = false) const { return type_ == Type::Bool ? b_ : def; }
  double asNum(double def = 0) const { return type_ == Type::Number ? n_ : def; }
  int asInt(int def = 0) const { return type_ == Type::Number ? static_cast<int>(n_) : def; }
  int64_t asInt64(int64_t def = 0) const { return type_ == Type::Number ? static_cast<int64_t>(n_) : def; }
  const std::string& asStr() const;  // empty string if not a string
  std::string asStr(const std::string& def) const { return type_ == Type::String ? s_ : def; }

  // Object access. Missing keys return a shared null value.
  const Value& operator[](std::string_view key) const;
  bool has(std::string_view key) const;
  Value* find(std::string_view key);
  const Value* find(std::string_view key) const;
  Value& set(std::string_view key, Value v);  // turns a null into an object
  bool erase(std::string_view key);
  const std::vector<std::pair<std::string, Value>>& items() const { return obj_; }
  std::vector<std::pair<std::string, Value>>& items() { return obj_; }

  // Array access.
  size_t size() const { return type_ == Type::Array ? arr_.size() : (type_ == Type::Object ? obj_.size() : 0); }
  const Value& at(size_t i) const;
  Value& push(Value v);  // turns a null into an array
  const std::vector<Value>& elements() const { return arr_; }
  std::vector<Value>& elements() { return arr_; }

  std::string dump() const;
  void dumpTo(std::string& out) const;

  static Value parse(std::string_view text, std::string* err = nullptr);

 private:
  Type type_ = Type::Null;
  bool b_ = false;
  double n_ = 0;
  std::string s_;
  std::vector<Value> arr_;
  std::vector<std::pair<std::string, Value>> obj_;
};

// Appends a JSON string literal (with quotes and escapes).
void appendQuoted(std::string& out, std::string_view s);
// Appends a number. decimals < 0 means shortest round-trip-ish (%.10g). NaN/inf become null.
void appendNumber(std::string& out, double v, int decimals = -1);

// Streaming writer: builds compact JSON into a string without a DOM.
class Writer {
 public:
  explicit Writer(std::string& out) : out_(out) {}
  Writer& beginObject() { sep(); out_ += '{'; first_ = true; return *this; }
  Writer& endObject() { out_ += '}'; first_ = false; return *this; }
  Writer& beginArray() { sep(); out_ += '['; first_ = true; return *this; }
  Writer& endArray() { out_ += ']'; first_ = false; return *this; }
  Writer& key(std::string_view k) { sep(); appendQuoted(out_, k); out_ += ':'; first_ = true; afterKey_ = true; return *this; }
  Writer& str(std::string_view s) { sep(); appendQuoted(out_, s); return *this; }
  Writer& num(double v, int decimals = -1) { sep(); appendNumber(out_, v, decimals); return *this; }
  Writer& integer(int64_t v) { sep(); out_ += std::to_string(v); return *this; }
  Writer& boolean(bool b) { sep(); out_ += b ? "true" : "false"; return *this; }
  Writer& null() { sep(); out_ += "null"; return *this; }
  Writer& raw(std::string_view json) { sep(); out_ += json; return *this; }
  Writer& value(const Value& v) { sep(); v.dumpTo(out_); return *this; }
  // Convenience key/value pairs.
  Writer& kv(std::string_view k, std::string_view s) { return key(k).str(s); }
  Writer& kv(std::string_view k, const char* s) { return key(k).str(s); }
  Writer& kv(std::string_view k, double v, int decimals = -1) { return key(k).num(v, decimals); }
  Writer& kvInt(std::string_view k, int64_t v) { return key(k).integer(v); }
  Writer& kvBool(std::string_view k, bool b) { return key(k).boolean(b); }

 private:
  void sep() {
    if (afterKey_) { afterKey_ = false; first_ = false; return; }
    if (!first_) out_ += ',';
    first_ = false;
  }
  std::string& out_;
  bool first_ = true;
  bool afterKey_ = false;
};

}  // namespace dob::json
