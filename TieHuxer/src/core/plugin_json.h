#pragma once

// Minimal self-written JSON value/parser/serializer for the plugin core
// (THP-P0). The plugin core must stay pure C++ and host-testable with no
// third-party dependency (Lib-PluginKit's nlohmann_json is not linked;
// see tiehuxer-plugin-design/DESIGN.md §4.3 probe list). Object member
// order is preserved; duplicate keys are kept so schema validation can
// reject them explicitly instead of silently taking the last one.

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace tiehuxer::core::plugin {

struct Json {
  enum class Type { Null, Bool, Int, Double, String, Array, Object };

  Type type = Type::Null;
  bool boolean = false;
  std::int64_t integer = 0;
  double number = 0.0;
  std::string str;
  std::vector<Json> array;
  std::vector<std::pair<std::string, Json>> object;

  static Json Null() { return {}; }
  static Json Bool(bool v) {
    Json j;
    j.type = Type::Bool;
    j.boolean = v;
    return j;
  }
  static Json Int(std::int64_t v) {
    Json j;
    j.type = Type::Int;
    j.integer = v;
    j.number = static_cast<double>(v);
    return j;
  }
  static Json Double(double v) {
    Json j;
    j.type = Type::Double;
    j.number = v;
    return j;
  }
  static Json String(std::string v) {
    Json j;
    j.type = Type::String;
    j.str = std::move(v);
    return j;
  }
  static Json Array(std::vector<Json> v = {}) {
    Json j;
    j.type = Type::Array;
    j.array = std::move(v);
    return j;
  }
  static Json Object(std::vector<std::pair<std::string, Json>> v = {}) {
    Json j;
    j.type = Type::Object;
    j.object = std::move(v);
    return j;
  }

  bool IsNull() const { return type == Type::Null; }
  bool IsBool() const { return type == Type::Bool; }
  bool IsInt() const { return type == Type::Int; }
  bool IsNumber() const { return type == Type::Int || type == Type::Double; }
  bool IsString() const { return type == Type::String; }
  bool IsArray() const { return type == Type::Array; }
  bool IsObject() const { return type == Type::Object; }

  // First member with this key, or nullptr. Use HasDuplicateKeys() where
  // duplicates must be an error (manifest schema validation does).
  const Json* Find(const std::string& key) const;
  bool HasDuplicateKeys() const;
  void Set(const std::string& key, Json value);  // replace or append
  void Erase(const std::string& key);            // remove if present

  bool operator==(const Json& other) const;
};

struct JsonParseResult {
  bool ok = false;
  Json value;
  std::string error;  // includes byte offset
};

// Strict JSON: no comments, no trailing commas, no NaN/Infinity,
// nesting depth capped, input size capped by caller.
JsonParseResult ParseJson(const std::string& text);

// Compact serialization. Object order preserved as stored.
std::string SerializeJson(const Json& value);

// Canonical serialization for hashing: object keys sorted recursively,
// no whitespace. Two semantically equal values hash identically.
std::string CanonicalJson(const Json& value);

}  // namespace tiehuxer::core::plugin
