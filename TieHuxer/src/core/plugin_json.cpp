#include "plugin_json.h"

#include <algorithm>
#include <cerrno>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace tiehuxer::core::plugin {

const Json* Json::Find(const std::string& key) const {
  if (!IsObject()) return nullptr;
  for (const auto& [k, v] : object) {
    if (k == key) return &v;
  }
  return nullptr;
}

bool Json::HasDuplicateKeys() const {
  if (!IsObject()) return false;
  for (std::size_t i = 0; i < object.size(); ++i) {
    for (std::size_t j = i + 1; j < object.size(); ++j) {
      if (object[i].first == object[j].first) return true;
    }
  }
  return false;
}

void Json::Set(const std::string& key, Json value) {
  if (!IsObject()) *this = Object();
  for (auto& [k, v] : object) {
    if (k == key) {
      v = std::move(value);
      return;
    }
  }
  object.emplace_back(key, std::move(value));
}

void Json::Erase(const std::string& key) {
  if (!IsObject()) return;
  object.erase(std::remove_if(object.begin(), object.end(),
                              [&](const auto& member) {
                                return member.first == key;
                              }),
               object.end());
}

bool Json::operator==(const Json& other) const {
  if (type != other.type) {
    // Int 3 and Double 3.0 are the same JSON number for our schemas.
    if (IsNumber() && other.IsNumber()) return number == other.number;
    return false;
  }
  switch (type) {
    case Type::Null: return true;
    case Type::Bool: return boolean == other.boolean;
    case Type::Int: return integer == other.integer;
    case Type::Double: return number == other.number;
    case Type::String: return str == other.str;
    case Type::Array: return array == other.array;
    case Type::Object: return object == other.object;
  }
  return false;
}

namespace {

struct Parser {
  const std::string& text;
  std::size_t pos = 0;
  std::string error;

  bool Fail(const std::string& what) {
    error = what + "（偏移 " + std::to_string(pos) + "）";
    return false;
  }
  void SkipWs() {
    while (pos < text.size() &&
           (text[pos] == ' ' || text[pos] == '\t' || text[pos] == '\n' ||
            text[pos] == '\r')) {
      ++pos;
    }
  }
  char Peek() const { return pos < text.size() ? text[pos] : '\0'; }

  bool ParseValue(Json* out, int depth) {
    if (depth > 64) return Fail("JSON 嵌套过深");
    SkipWs();
    switch (Peek()) {
      case '{': return ParseObject(out, depth);
      case '[': return ParseArray(out, depth);
      case '"': {
        std::string s;
        if (!ParseString(&s)) return false;
        *out = Json::String(std::move(s));
        return true;
      }
      case 't': return ParseLiteral("true", Json::Bool(true), out);
      case 'f': return ParseLiteral("false", Json::Bool(false), out);
      case 'n': return ParseLiteral("null", Json::Null(), out);
      default: return ParseNumber(out);
    }
  }

  bool ParseLiteral(const char* word, Json value, Json* out) {
    const std::size_t len = std::string(word).size();
    if (text.compare(pos, len, word) != 0) return Fail("JSON 字面量无效");
    pos += len;
    *out = std::move(value);
    return true;
  }

  bool ParseObject(Json* out, int depth) {
    ++pos;  // {
    Json result = Json::Object();
    SkipWs();
    if (Peek() == '}') {
      ++pos;
      *out = std::move(result);
      return true;
    }
    while (true) {
      SkipWs();
      if (Peek() != '"') return Fail("JSON 对象键必须是字符串");
      std::string key;
      if (!ParseString(&key)) return false;
      SkipWs();
      if (Peek() != ':') return Fail("JSON 对象缺 ':'");
      ++pos;
      Json value;
      if (!ParseValue(&value, depth + 1)) return false;
      result.object.emplace_back(std::move(key), std::move(value));
      SkipWs();
      if (Peek() == ',') {
        ++pos;
        continue;
      }
      if (Peek() == '}') {
        ++pos;
        break;
      }
      return Fail("JSON 对象缺 ',' 或 '}'");
    }
    *out = std::move(result);
    return true;
  }

  bool ParseArray(Json* out, int depth) {
    ++pos;  // [
    Json result = Json::Array();
    SkipWs();
    if (Peek() == ']') {
      ++pos;
      *out = std::move(result);
      return true;
    }
    while (true) {
      Json value;
      if (!ParseValue(&value, depth + 1)) return false;
      result.array.push_back(std::move(value));
      SkipWs();
      if (Peek() == ',') {
        ++pos;
        continue;
      }
      if (Peek() == ']') {
        ++pos;
        break;
      }
      return Fail("JSON 数组缺 ',' 或 ']'");
    }
    *out = std::move(result);
    return true;
  }

  bool ParseHex4(std::uint32_t* out) {
    if (pos + 4 > text.size()) return Fail("JSON \\u 转义不完整");
    std::uint32_t v = 0;
    for (int i = 0; i < 4; ++i) {
      const char c = text[pos++];
      v <<= 4;
      if (c >= '0' && c <= '9') v |= static_cast<std::uint32_t>(c - '0');
      else if (c >= 'a' && c <= 'f') v |= static_cast<std::uint32_t>(c - 'a' + 10);
      else if (c >= 'A' && c <= 'F') v |= static_cast<std::uint32_t>(c - 'A' + 10);
      else return Fail("JSON \\u 转义含非十六进制字符");
    }
    *out = v;
    return true;
  }

  static void AppendUtf8(std::string* out, std::uint32_t cp) {
    if (cp < 0x80) {
      out->push_back(static_cast<char>(cp));
    } else if (cp < 0x800) {
      out->push_back(static_cast<char>(0xC0 | (cp >> 6)));
      out->push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else if (cp < 0x10000) {
      out->push_back(static_cast<char>(0xE0 | (cp >> 12)));
      out->push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
      out->push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else {
      out->push_back(static_cast<char>(0xF0 | (cp >> 18)));
      out->push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
      out->push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
      out->push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    }
  }

  bool ParseString(std::string* out) {
    ++pos;  // opening quote
    std::string result;
    while (true) {
      if (pos >= text.size()) return Fail("JSON 字符串未闭合");
      const unsigned char c = static_cast<unsigned char>(text[pos++]);
      if (c == '"') break;
      if (c < 0x20) return Fail("JSON 字符串含未转义控制字符");
      if (c != '\\') {
        result.push_back(static_cast<char>(c));
        continue;
      }
      if (pos >= text.size()) return Fail("JSON 转义不完整");
      const char esc = text[pos++];
      switch (esc) {
        case '"': result.push_back('"'); break;
        case '\\': result.push_back('\\'); break;
        case '/': result.push_back('/'); break;
        case 'b': result.push_back('\b'); break;
        case 'f': result.push_back('\f'); break;
        case 'n': result.push_back('\n'); break;
        case 'r': result.push_back('\r'); break;
        case 't': result.push_back('\t'); break;
        case 'u': {
          std::uint32_t cp = 0;
          if (!ParseHex4(&cp)) return false;
          if (cp >= 0xD800 && cp <= 0xDBFF) {
            // High surrogate: a low surrogate must follow.
            if (pos + 2 > text.size() || text[pos] != '\\' ||
                text[pos + 1] != 'u') {
              return Fail("JSON 代理对不完整");
            }
            pos += 2;
            std::uint32_t low = 0;
            if (!ParseHex4(&low)) return false;
            if (low < 0xDC00 || low > 0xDFFF) {
              return Fail("JSON 代理对无效");
            }
            cp = 0x10000 + ((cp - 0xD800) << 10) + (low - 0xDC00);
          } else if (cp >= 0xDC00 && cp <= 0xDFFF) {
            return Fail("JSON 孤立低代理");
          }
          AppendUtf8(&result, cp);
          break;
        }
        default: return Fail("JSON 转义无效");
      }
    }
    *out = std::move(result);
    return true;
  }

  bool ParseNumber(Json* out) {
    const std::size_t start = pos;
    if (Peek() == '-') ++pos;
    if (Peek() == '0') {
      ++pos;
    } else if (Peek() >= '1' && Peek() <= '9') {
      while (Peek() >= '0' && Peek() <= '9') ++pos;
    } else {
      return Fail("JSON 值无效");
    }
    bool is_double = false;
    if (Peek() == '.') {
      is_double = true;
      ++pos;
      if (!(Peek() >= '0' && Peek() <= '9')) return Fail("JSON 小数部分无效");
      while (Peek() >= '0' && Peek() <= '9') ++pos;
    }
    if (Peek() == 'e' || Peek() == 'E') {
      is_double = true;
      ++pos;
      if (Peek() == '+' || Peek() == '-') ++pos;
      if (!(Peek() >= '0' && Peek() <= '9')) return Fail("JSON 指数部分无效");
      while (Peek() >= '0' && Peek() <= '9') ++pos;
    }
    const std::string token = text.substr(start, pos - start);
    if (!is_double) {
      errno = 0;
      char* end = nullptr;
      const long long v = std::strtoll(token.c_str(), &end, 10);
      if (errno == 0 && end && *end == '\0') {
        *out = Json::Int(static_cast<std::int64_t>(v));
        return true;
      }
      // Overflow: fall through to double so range checks can reject it
      // with a schema error instead of a parse error.
    }
    const double v = std::strtod(token.c_str(), nullptr);
    if (!std::isfinite(v)) return Fail("JSON 数字超出范围");
    *out = Json::Double(v);
    return true;
  }
};

void SerializeInto(const Json& value, bool canonical, std::string* out) {
  switch (value.type) {
    case Json::Type::Null: out->append("null"); return;
    case Json::Type::Bool: out->append(value.boolean ? "true" : "false"); return;
    case Json::Type::Int: out->append(std::to_string(value.integer)); return;
    case Json::Type::Double: {
      if (value.number == std::floor(value.number) &&
          std::fabs(value.number) < 9.0e15) {
        out->append(std::to_string(static_cast<std::int64_t>(value.number)));
        return;
      }
      char buf[40];
      std::snprintf(buf, sizeof(buf), "%.17g", value.number);
      out->append(buf);
      return;
    }
    case Json::Type::String: {
      out->push_back('"');
      for (const unsigned char c : value.str) {
        switch (c) {
          case '"': out->append("\\\""); break;
          case '\\': out->append("\\\\"); break;
          case '\b': out->append("\\b"); break;
          case '\f': out->append("\\f"); break;
          case '\n': out->append("\\n"); break;
          case '\r': out->append("\\r"); break;
          case '\t': out->append("\\t"); break;
          default:
            if (c < 0x20) {
              char buf[8];
              std::snprintf(buf, sizeof(buf), "\\u%04x", c);
              out->append(buf);
            } else {
              out->push_back(static_cast<char>(c));
            }
        }
      }
      out->push_back('"');
      return;
    }
    case Json::Type::Array: {
      out->push_back('[');
      bool first = true;
      for (const auto& item : value.array) {
        if (!first) out->push_back(',');
        first = false;
        SerializeInto(item, canonical, out);
      }
      out->push_back(']');
      return;
    }
    case Json::Type::Object: {
      std::vector<const std::pair<std::string, Json>*> members;
      members.reserve(value.object.size());
      for (const auto& member : value.object) members.push_back(&member);
      if (canonical) {
        std::stable_sort(members.begin(), members.end(),
                         [](const auto* a, const auto* b) {
                           return a->first < b->first;
                         });
      }
      out->push_back('{');
      bool first = true;
      for (const auto* member : members) {
        if (!first) out->push_back(',');
        first = false;
        SerializeInto(Json::String(member->first), canonical, out);
        out->push_back(':');
        SerializeInto(member->second, canonical, out);
      }
      out->push_back('}');
      return;
    }
  }
}

}  // namespace

JsonParseResult ParseJson(const std::string& text) {
  JsonParseResult result;
  Parser parser{text, 0, {}};
  Json value;
  if (!parser.ParseValue(&value, 0)) {
    result.error = parser.error;
    return result;
  }
  parser.SkipWs();
  if (parser.pos != text.size()) {
    result.error = "JSON 尾部有多余内容（偏移 " +
                   std::to_string(parser.pos) + "）";
    return result;
  }
  result.ok = true;
  result.value = std::move(value);
  return result;
}

std::string SerializeJson(const Json& value) {
  std::string out;
  SerializeInto(value, false, &out);
  return out;
}

std::string CanonicalJson(const Json& value) {
  std::string out;
  SerializeInto(value, true, &out);
  return out;
}

}  // namespace tiehuxer::core::plugin
