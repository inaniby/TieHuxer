// TieHuxer P4a layout-designer core.  See designer.h.
#include "designer.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <map>
#include <set>
#include <tuple>
#include <unordered_map>
#include <utility>

namespace tiehuxer::designer {
namespace {

// ------------------------------------------------------------- text utils

std::string Trim(const std::string& s) {
  std::size_t b = 0, e = s.size();
  while (b < e && (s[b] == ' ' || s[b] == '\t' || s[b] == '\r' ||
                   s[b] == '\n'))
    ++b;
  while (e > b && (s[e - 1] == ' ' || s[e - 1] == '\t' ||
                   s[e - 1] == '\r' || s[e - 1] == '\n'))
    --e;
  return s.substr(b, e - b);
}

bool StartsWith(const std::string& s, const char* prefix) {
  const std::size_t n = std::char_traits<char>::length(prefix);
  return s.size() >= n && s.compare(0, n, prefix) == 0;
}

bool Contains(const std::string& s, const char* needle) {
  return s.find(needle) != std::string::npos;
}

// Identifier characters in .t source: ASCII alnum/_ plus any
// multi-byte UTF-8 sequence (Chinese names).  Byte-wise is fine:
// UTF-8 continuation/lead bytes are all >= 0x80.
bool IsIdentByte(unsigned char c) {
  return c >= 0x80 || std::isalnum(c) || c == '_';
}

// If a string/comment/long-text starts at i, return the position
// just past it; otherwise return i.
std::size_t SkipNoise(const std::string& s, std::size_t i) {
  const std::size_t n = s.size();
  if (s.compare(i, 2, "[[") == 0) {
    const std::size_t end = s.find("]]", i + 2);
    return end == std::string::npos ? n : end + 2;
  }
  if (s.compare(i, 2, "/*") == 0) {
    const std::size_t end = s.find("*/", i + 2);
    return end == std::string::npos ? n : end + 2;
  }
  if (s.compare(i, 2, "//") == 0) {
    const std::size_t end = s.find('\n', i);
    return end == std::string::npos ? n : end;
  }
  if (i < n && s[i] == '"') {
    std::size_t j = i + 1;
    while (j < n && s[j] != '"') j += (s[j] == '\\' && j + 1 < n) ? 2 : 1;
    return j < n ? j + 1 : n;
  }
  return i;
}

// Position of the closer matching the opener at `open` (one of
// ( { [), skipping strings/comments; npos when unbalanced.
std::size_t MatchBracket(const std::string& s, std::size_t open) {
  const char opener = s[open];
  const char closer = opener == '(' ? ')' : opener == '{' ? '}' : ']';
  int depth = 0;
  std::size_t i = open;
  while (i < s.size()) {
    const std::size_t skipped = SkipNoise(s, i);
    if (skipped != i) {
      i = skipped;
      continue;
    }
    if (s[i] == opener) ++depth;
    if (s[i] == closer && --depth == 0) return i;
    ++i;
  }
  return std::string::npos;
}

// Split on top-level commas (bracket depth 0, noise skipped).
std::vector<std::string> SplitTopLevel(const std::string& s) {
  std::vector<std::string> parts;
  int depth = 0;
  std::size_t start = 0, i = 0;
  while (i < s.size()) {
    const std::size_t skipped = SkipNoise(s, i);
    if (skipped != i) {
      i = skipped;
      continue;
    }
    const char c = s[i];
    if (c == '(' || c == '{' || c == '[') ++depth;
    if (c == ')' || c == '}' || c == ']') --depth;
    if (depth == 0 && (c == ',' || s.compare(i, 3, "，") == 0)) {
      parts.push_back(s.substr(start, i - start));
      i += (c == ',') ? 1 : 3;
      start = i;
      continue;
    }
    ++i;
  }
  parts.push_back(s.substr(start));
  return parts;
}

// Index of the first top-level '=' that is not part of ==/>=/<=/!=.
std::size_t TopLevelEquals(const std::string& s) {
  int depth = 0;
  std::size_t i = 0;
  while (i < s.size()) {
    const std::size_t skipped = SkipNoise(s, i);
    if (skipped != i) {
      i = skipped;
      continue;
    }
    const char c = s[i];
    if (c == '(' || c == '{' || c == '[') ++depth;
    if (c == ')' || c == '}' || c == ']') --depth;
    if (depth == 0 && c == '=') {
      const char prev = i > 0 ? s[i - 1] : '\0';
      const char next = i + 1 < s.size() ? s[i + 1] : '\0';
      if (prev != '=' && prev != '>' && prev != '<' && prev != '!' &&
          next != '=')
        return i;
    }
    ++i;
  }
  return std::string::npos;
}

std::uint64_t Fingerprint(const std::string& s) {
  std::uint64_t h = 1469598103934665603ULL;  // FNV-1a
  for (unsigned char c : s) {
    h ^= c;
    h *= 1099511628211ULL;
  }
  return h;
}

Value ParseValue(const std::string& raw) {
  const std::string t = Trim(raw);
  if (t.empty()) return Value::RawOf(t);
  if (t == "真") return Value::Bool(true);
  if (t == "假") return Value::Bool(false);
  if (StartsWith(t, "[[") && t.size() >= 4 &&
      t.compare(t.size() - 2, 2, "]]") == 0)
    return Value::TextOf(t.substr(2, t.size() - 4));
  if (t.front() == '"' && t.size() >= 2 && t.back() == '"') {
    std::string decoded;
    for (std::size_t i = 1; i + 1 < t.size(); ++i) {
      if (t[i] == '\\' && i + 2 < t.size()) {
        const char e = t[++i];
        decoded += e == 'n' ? '\n' : e == 't' ? '\t' : e;
      } else {
        decoded += t[i];
      }
    }
    return Value::TextOf(decoded);
  }
  // Integer (decimal or 0x hex), then decimal.
  {
    char* end = nullptr;
    const long long v = std::strtoll(t.c_str(), &end, 0);
    if (end != t.c_str() && *end == '\0') return Value::Int(v);
    const double d = std::strtod(t.c_str(), &end);
    if (end != t.c_str() && *end == '\0' &&
        (Contains(t, ".") || Contains(t, "e") || Contains(t, "E")))
      return Value::Dec(d);
  }
  // Identifier or 类名.成员 (dots between identifier runs only).
  bool ident = true;
  int dots = 0;
  for (std::size_t i = 0; i < t.size();) {
    if (t[i] == '.') {
      ++dots;
      ++i;
      if (i >= t.size() || !IsIdentByte(static_cast<unsigned char>(t[i])))
        ident = false;
      continue;
    }
    if (!IsIdentByte(static_cast<unsigned char>(t[i]))) {
      ident = false;
      break;
    }
    ++i;
  }
  if (ident && dots == 1) return Value::EnumOf(t);
  if (ident && dots == 0) return Value::IdentOf(t);
  return Value::RawOf(t);
}

}  // namespace

// ---------------------------------------------------------------- values

Value Value::Int(long long v) {
  Value r;
  r.kind = ValueKind::Integer;
  r.integer = v;
  return r;
}
Value Value::Dec(double v) {
  Value r;
  r.kind = ValueKind::Decimal;
  r.decimal = v;
  return r;
}
Value Value::Bool(bool v) {
  Value r;
  r.kind = ValueKind::Boolean;
  r.boolean = v;
  return r;
}
Value Value::TextOf(std::string v) {
  Value r;
  r.kind = ValueKind::Text;
  r.text = std::move(v);
  return r;
}
Value Value::EnumOf(std::string v) {
  Value r;
  r.kind = ValueKind::EnumRef;
  r.text = std::move(v);
  return r;
}
Value Value::IdentOf(std::string v) {
  Value r;
  r.kind = ValueKind::Ident;
  r.text = std::move(v);
  return r;
}
Value Value::RawOf(std::string v) {
  Value r;
  r.kind = ValueKind::Raw;
  r.text = std::move(v);
  return r;
}

bool Value::operator==(const Value& o) const {
  if (kind != o.kind) {
    // Integer/Decimal compare numerically (1 vs 1.0 from an edit).
    const bool num = (kind == ValueKind::Integer ||
                      kind == ValueKind::Decimal) &&
                     (o.kind == ValueKind::Integer ||
                      o.kind == ValueKind::Decimal);
    if (!num) return false;
    const double a = kind == ValueKind::Integer
                         ? static_cast<double>(integer) : decimal;
    const double b = o.kind == ValueKind::Integer
                         ? static_cast<double>(o.integer) : o.decimal;
    return a == b;
  }
  switch (kind) {
    case ValueKind::Integer: return integer == o.integer;
    case ValueKind::Decimal: return decimal == o.decimal;
    case ValueKind::Boolean: return boolean == o.boolean;
    default: return Trim(text) == Trim(o.text);
  }
}

std::string Value::Emit() const {
  switch (kind) {
    case ValueKind::Integer: return std::to_string(integer);
    case ValueKind::Decimal: {
      char buf[64];
      std::snprintf(buf, sizeof(buf), "%.10g", decimal);
      std::string s = buf;
      if (!Contains(s, ".") && !Contains(s, "e")) s += ".0";
      return s;
    }
    case ValueKind::Boolean: return boolean ? "真" : "假";
    case ValueKind::Text: {
      if (!Contains(text, "]]")) return "[[" + text + "]]";
      std::string out = "\"";
      for (char c : text) {
        if (c == '"' || c == '\\') out += '\\';
        out += c == '\n' ? "\\n" : std::string(1, c);
      }
      return out + "\"";
    }
    default: return text;
  }
}

std::optional<double> Value::AsDp() const {
  if (kind == ValueKind::Integer) return static_cast<double>(integer);
  if (kind == ValueKind::Decimal) return decimal;
  if (kind == ValueKind::Text) {
    std::string t = Trim(text);
    for (const char* suffix : {"dp", "sp", "px"})
      if (t.size() > 2 && t.compare(t.size() - 2, 2, suffix) == 0)
        t = Trim(t.substr(0, t.size() - 2));
    char* end = nullptr;
    const double d = std::strtod(t.c_str(), &end);
    if (end != t.c_str() && *end == '\0') return d;
  }
  return std::nullopt;
}

std::optional<double> Value::AsPercent() const {
  if (kind != ValueKind::Text) return std::nullopt;
  const std::string t = Trim(text);
  if (t.empty() || t.back() != '%') return std::nullopt;
  char* end = nullptr;
  const double d = std::strtod(t.c_str(), &end);
  if (end == t.c_str() || end != t.c_str() + t.size() - 1)
    return std::nullopt;
  return d / 100.0;
}

std::string ArgbToHex(long long argb) {
  char buf[16];
  std::snprintf(buf, sizeof(buf), "#%08llX",
                static_cast<unsigned long long>(
                    static_cast<std::uint32_t>(argb)));
  return buf;
}

std::optional<long long> HexToArgb(const std::string& hex) {
  std::string t = Trim(hex);
  if (!t.empty() && t.front() == '#') t.erase(t.begin());
  if (t.size() == 6) t = "FF" + t;
  if (t.size() != 8) return std::nullopt;
  char* end = nullptr;
  const unsigned long v = std::strtoul(t.c_str(), &end, 16);
  if (end == t.c_str() || *end != '\0') return std::nullopt;
  return static_cast<long long>(static_cast<std::int32_t>(v));
}

// ---------------------------------------------------------------- schema

namespace {

struct SchemaClass {
  const char* name;
  const char* base;
};
struct SchemaProp {
  const char* owner;
  const char* name;
  const char* type;
};
struct SchemaEvent {
  const char* owner;
  const char* name;
  const char* params;
  const char* return_type;
};
struct SchemaConst {
  const char* owner;
  const char* name;
  const char* type;
  long long value;
  bool has_value;
};

#include "designer_schema.inc.h"

const std::unordered_map<std::string, std::string>& ClassBases() {
  static const std::unordered_map<std::string, std::string> bases = [] {
    std::unordered_map<std::string, std::string> m;
    for (const auto& c : kSchemaClasses) m[c.name] = c.base;
    return m;
  }();
  return bases;
}

// kind, then each ancestor (cycle-safe).
std::vector<std::string> ChainOf(const std::string& kind) {
  std::vector<std::string> chain;
  std::set<std::string> seen;
  std::string cur = kind;
  while (!cur.empty() && seen.insert(cur).second) {
    chain.push_back(cur);
    const auto it = ClassBases().find(cur);
    if (it == ClassBases().end()) break;
    cur = it->second;
  }
  return chain;
}

EditorKind EditorFor(const std::string& name, const std::string& type) {
  if (type == "逻辑型") return EditorKind::Boolean;
  if (type == "文本") return EditorKind::Text;
  if (type == "小数" || type == "单精度小数") return EditorKind::Decimal;
  if (Contains(type, "资源")) return EditorKind::Resource;
  if (type == "整数" || type == "长整数" || type == "短整数" ||
      type == "字节") {
    if (Contains(name, "颜色")) return EditorKind::Color;
    return EditorKind::Integer;
  }
  if (type == "对象") {
    // 宽度/高度/边距/坐标 accept dp numbers and "Ndp"/"N%" text.
    return EditorKind::Decimal;
  }
  if (ClassBases().count(type)) return EditorKind::Enum;
  return EditorKind::Raw;
}

std::string GroupFor(const std::string& name) {
  static const char* kCommon[] = {"宽度", "高度", "内容", "可视", "可用",
                                  "背景颜色", "透明度"};
  for (const char* c : kCommon)
    if (name == c) return "常用";
  if (Contains(name, "边距") || Contains(name, "坐标") ||
      Contains(name, "偏移") || Contains(name, "对齐") ||
      Contains(name, "权重") || Contains(name, "比例") ||
      name == "纵向布局" || name == "列数" || name == "行数")
    return "布局";
  if (Contains(name, "字体") || Contains(name, "粗体") ||
      Contains(name, "斜体") || Contains(name, "行距") ||
      Contains(name, "行数"))
    return "字体";
  if (Contains(name, "颜色") || Contains(name, "背景") ||
      Contains(name, "透明") || Contains(name, "阴影") ||
      Contains(name, "旋转") || Contains(name, "图片") ||
      Contains(name, "形状") || Contains(name, "边框"))
    return "外观";
  if (Contains(name, "文本") || Contains(name, "内容") ||
      Contains(name, "提示") || Contains(name, "标题"))
    return "内容";
  if (Contains(name, "可视") || Contains(name, "可用") ||
      Contains(name, "焦点") || Contains(name, "支持") ||
      Contains(name, "点击") || Contains(name, "长按"))
    return "行为";
  return "其他";
}

int GroupRank(const std::string& group) {
  if (group == "常用") return 0;
  if (group == "布局") return 1;
  if (group == "内容") return 2;
  if (group == "字体") return 3;
  if (group == "外观") return 4;
  if (group == "行为") return 5;
  return 6;
}

PropSchema MakePropSchema(const SchemaProp& p, bool parent_channel) {
  PropSchema out;
  out.name = p.name;
  out.type = p.type;
  out.owner = p.owner;
  out.parent_channel = parent_channel;
  out.editor = EditorFor(out.name, out.type);
  out.group = GroupFor(out.name);
  if (out.editor == EditorKind::Enum) {
    for (const auto& c : kSchemaConsts)
      if (out.type == c.owner)
        out.enum_options.push_back(out.type + "." + c.name);
    if (out.enum_options.empty()) out.editor = EditorKind::Raw;
  }
  return out;
}

std::vector<PropSchema> CollectProps(const std::string& kind,
                                     bool parent_channel) {
  std::vector<PropSchema> out;
  std::set<std::string> seen;
  // Derived class first so its declaration wins over the base's.
  const SchemaProp* table =
      parent_channel ? kSchemaLayoutProps : kSchemaProps;
  const std::size_t table_size =
      parent_channel
          ? sizeof(kSchemaLayoutProps) / sizeof(kSchemaLayoutProps[0])
          : sizeof(kSchemaProps) / sizeof(kSchemaProps[0]);
  for (const std::string& cls : ChainOf(kind)) {
    for (std::size_t ti = 0; ti < table_size; ++ti) {
      const SchemaProp& p = table[ti];
      if (cls != p.owner) continue;
      if (!seen.insert(p.name).second) continue;
      out.push_back(MakePropSchema(p, parent_channel));
    }
  }
  std::stable_sort(out.begin(), out.end(),
                   [](const PropSchema& a, const PropSchema& b) {
                     return GroupRank(a.group) < GroupRank(b.group);
                   });
  return out;
}

}  // namespace

// ------------------------------------------------- metadata registries
//
// Generic discovery (user 2026-12-24): any rope package with a
// 组件元数据.json loads here; no lib name or component is
// hardcoded.  Entries follow the stage-G export shape; unknown
// fields are ignored so newer metadata stays loadable, malformed
// structure fails by name.

namespace {

struct Json {
  enum Kind { Null, Bool, Num, Str, Arr, Obj } kind = Null;
  bool boolean = false;
  double num = 0;
  std::string str;
  std::vector<Json> arr;
  std::vector<std::pair<std::string, Json>> obj;
  const Json* Get(const char* key) const {
    if (kind != Obj) return nullptr;
    for (const auto& [k, v] : obj)
      if (k == key) return &v;
    return nullptr;
  }
  std::string Text(const char* key, const std::string& fallback = "") const {
    const Json* v = Get(key);
    return v && v->kind == Str ? v->str : fallback;
  }
  bool BoolOr(const char* key, bool fallback = false) const {
    const Json* v = Get(key);
    return v && v->kind == Bool ? v->boolean : fallback;
  }
};

struct JsonParser {
  const std::string& s;
  std::size_t i = 0;
  std::string error;
  explicit JsonParser(const std::string& text) : s(text) {}
  void Ws() {
    while (i < s.size() &&
           (s[i] == ' ' || s[i] == '\t' || s[i] == '\n' || s[i] == '\r'))
      ++i;
  }
  bool Fail(const char* what) {
    error = std::string(what) + " @" + std::to_string(i);
    return false;
  }
  bool Parse(Json* out) {
    Ws();
    if (!Value(out)) return false;
    Ws();
    return i >= s.size() || Fail("JSON 尾部多余内容");
  }
  bool Value(Json* out) {
    Ws();
    if (i >= s.size()) return Fail("JSON 意外结束");
    const char c = s[i];
    if (c == '{') {
      out->kind = Json::Obj;
      ++i; Ws();
      if (i < s.size() && s[i] == '}') { ++i; return true; }
      while (true) {
        Json key;
        if (!Value(&key) || key.kind != Json::Str)
          return Fail("JSON 对象键须为字符串");
        Ws();
        if (i >= s.size() || s[i] != ':') return Fail("JSON 缺冒号");
        ++i;
        Json val;
        if (!Value(&val)) return false;
        out->obj.push_back({key.str, std::move(val)});
        Ws();
        if (i < s.size() && s[i] == ',') { ++i; continue; }
        if (i < s.size() && s[i] == '}') { ++i; return true; }
        return Fail("JSON 对象未闭合");
      }
    }
    if (c == '[') {
      out->kind = Json::Arr;
      ++i; Ws();
      if (i < s.size() && s[i] == ']') { ++i; return true; }
      while (true) {
        Json val;
        if (!Value(&val)) return false;
        out->arr.push_back(std::move(val));
        Ws();
        if (i < s.size() && s[i] == ',') { ++i; continue; }
        if (i < s.size() && s[i] == ']') { ++i; return true; }
        return Fail("JSON 数组未闭合");
      }
    }
    if (c == '"') return String(out);
    if (s.compare(i, 4, "true") == 0) {
      i += 4; out->kind = Json::Bool; out->boolean = true; return true;
    }
    if (s.compare(i, 5, "false") == 0) {
      i += 5; out->kind = Json::Bool; out->boolean = false; return true;
    }
    if (s.compare(i, 4, "null") == 0) {
      i += 4; out->kind = Json::Null; return true;
    }
    char* end = nullptr;
    const double v = std::strtod(s.c_str() + i, &end);
    if (end == s.c_str() + i) return Fail("JSON 值无法解析");
    i = static_cast<std::size_t>(end - s.c_str());
    out->kind = Json::Num;
    out->num = v;
    return true;
  }
  bool String(Json* out) {
    out->kind = Json::Str;
    ++i;  // opening quote
    while (i < s.size() && s[i] != '"') {
      if (s[i] == '\\' && i + 1 < s.size()) {
        const char e = s[++i];
        if (e == 'u' && i + 4 < s.size()) {
          unsigned cp = 0;
          for (int k = 1; k <= 4; ++k) {
            const char h = s[i + k];
            cp <<= 4;
            cp += h >= '0' && h <= '9' ? h - '0'
                  : h >= 'a' && h <= 'f' ? h - 'a' + 10
                  : h >= 'A' && h <= 'F' ? h - 'A' + 10 : 0;
          }
          i += 4;
          if (cp < 0x80) {
            out->str += static_cast<char>(cp);
          } else if (cp < 0x800) {
            out->str += static_cast<char>(0xC0 | (cp >> 6));
            out->str += static_cast<char>(0x80 | (cp & 0x3F));
          } else {
            out->str += static_cast<char>(0xE0 | (cp >> 12));
            out->str += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
            out->str += static_cast<char>(0x80 | (cp & 0x3F));
          }
        } else {
          out->str += e == 'n' ? '\n' : e == 't' ? '\t'
                      : e == 'r' ? '\r' : e;
        }
        ++i;
        continue;
      }
      out->str += s[i++];
    }
    if (i >= s.size()) return Fail("JSON 字符串未闭合");
    ++i;
    return true;
  }
};

struct MetaComponent {
  ComponentInfo info;
  std::string base;
  std::string layout_mode;  // 纵向/横向/堆叠/滚动/流式/分栏 or ""
  std::string preview_shape;  // declared 预览形态 or ""
  double preview_corner = -1;
  // Per-component preview tokens (plugin sources declare tokens
  // per component; rope sources declare them per library).
  PreviewTokens preview_tokens;
  bool has_preview_tokens = false;
  std::string preview_scene_json;  // declared 预览场景 data or ""

  std::vector<PropSchema> props;
  std::vector<EventSchema> events;
};

struct MetaLib {
  std::vector<std::string> special_keys;
  PreviewTokens preview_tokens;  // declared 预览令牌
  std::vector<MetaComponent> components;  // metadata order
};

// Colour token: ARGB number, or "#RRGGBB" / "#AARRGGBB".
std::optional<long long> MetaColor(const Json* v) {
  if (!v) return std::nullopt;
  if (v->kind == Json::Num)
    return static_cast<long long>(v->num);
  if (v->kind == Json::Str) return HexToArgb(v->str);
  return std::nullopt;
}

// Reserialize a metadata JSON value (preview scene data) so the
// page can hand it to the drawn-scene evaluator verbatim.
void WriteMetaJson(const Json& v, std::string* out) {
  switch (v.kind) {
    case Json::Null: *out += "null"; return;
    case Json::Bool: *out += v.boolean ? "true" : "false"; return;
    case Json::Num: {
      char buf[64];
      std::snprintf(buf, sizeof(buf), "%.17g", v.num);
      *out += buf;
      return;
    }
    case Json::Str: {
      *out += '"';
      for (const char c : v.str) {
        if (c == '"' || c == '\\') *out += '\\';
        if (c == '\n') { *out += "\\n"; continue; }
        *out += c;
      }
      *out += '"';
      return;
    }
    case Json::Arr: {
      *out += '[';
      for (std::size_t k = 0; k < v.arr.size(); ++k) {
        if (k) *out += ',';
        WriteMetaJson(v.arr[k], out);
      }
      *out += ']';
      return;
    }
    case Json::Obj: {
      *out += '{';
      for (std::size_t k = 0; k < v.obj.size(); ++k) {
        if (k) *out += ',';
        Json key;
        key.kind = Json::Str;
        key.str = v.obj[k].first;
        WriteMetaJson(key, out);
        *out += ':';
        WriteMetaJson(v.obj[k].second, out);
      }
      *out += '}';
      return;
    }
  }
}

PreviewTokens ParsePreviewTokens(const Json* obj) {
  PreviewTokens t;
  if (!obj || obj->kind != Json::Obj) return t;
  t.primary = MetaColor(obj->Get("主色"));
  t.on_primary = MetaColor(obj->Get("主色上文字"));
  t.background = MetaColor(obj->Get("背景色"));
  t.surface = MetaColor(obj->Get("表面色"));
  t.text = MetaColor(obj->Get("文字色"));
  t.secondary = MetaColor(obj->Get("次要文字色"));
  t.outline = MetaColor(obj->Get("轮廓色"));
  if (const Json* corner = obj->Get("圆角");
      corner && corner->kind == Json::Num)
    t.corner = corner->num;
  return t;
}

std::map<std::string, MetaLib>& MetaLibs() {
  static std::map<std::string, MetaLib> libs;
  return libs;
}

const MetaComponent* FindMeta(const std::string& kind,
                              std::string* lib_id = nullptr) {
  for (const auto& [id, lib] : MetaLibs())
    for (const MetaComponent& c : lib.components)
      if (c.info.kind == kind) {
        if (lib_id) *lib_id = id;
        return &c;
      }
  return nullptr;
}

EditorKind MetaEditorFor(const std::string& type) {
  if (type == "逻辑型") return EditorKind::Boolean;
  if (type == "文本") return EditorKind::Text;
  if (type == "颜色") return EditorKind::Color;
  if (type == "枚举") return EditorKind::Enum;
  if (type == "整数" || type == "长整数") return EditorKind::Integer;
  if (type == "小数" || type == "单精度小数") return EditorKind::Decimal;
  return EditorKind::Raw;
}

std::optional<Value> MetaDefault(const Json* v) {
  if (!v || v->kind == Json::Null) return std::nullopt;
  if (v->kind == Json::Bool) return Value::Bool(v->boolean);
  if (v->kind == Json::Str) return Value::TextOf(v->str);
  if (v->kind == Json::Num) {
    if (v->num == std::floor(v->num) && std::fabs(v->num) < 9e15)
      return Value::Int(static_cast<long long>(v->num));
    return Value::Dec(v->num);
  }
  return std::nullopt;
}

// Slim preview (2026-12-26): vertex tables from the sibling
// 源代码/组件.t — per component class, per 填顶点N method.
// Data-driven form (2026-12-26): 描述填顶点(N, [[x,y,...]])
// packed 1-decimal string, 描述填画笔(N, [[verts]], ...) first
// string, 描述填顶点模板(N, M, dx, dy) translated copy of an
// earlier op (scroll virtual rows).  Legacy form: flat
// 顶点别名[k] = v assignments.  Only lines inside a 填顶点N
// method count.
using VertexTables =
    std::map<std::string, std::map<long long, std::vector<double>>>;

VertexTables ParseVertexTables(const std::string& source) {
  VertexTables tables;
  // Template copies pending resolution: kind -> op -> (template,
  // dx, dy), resolved after the scan (templates precede copies
  // in generated code, recursion guards cycles regardless).
  std::map<std::string,
           std::map<long long, std::tuple<long long, double, double>>>
      pending;
  std::string kind;
  long long op = -1;
  std::size_t pos = 0;
  while (pos <= source.size()) {
    const std::size_t nl = source.find('\n', pos);
    const std::string line = source.substr(
        pos, nl == std::string::npos ? std::string::npos : nl - pos);
    pos = nl == std::string::npos ? source.size() + 1 : nl + 1;
    if (StartsWith(line, "类 ")) {
      const std::string rest = Trim(line.substr(4));
      std::size_t end = 0;
      while (end < rest.size() && rest[end] != ' ' &&
             rest[end] != '\t' && rest[end] != ':')
        ++end;
      kind = rest.substr(0, end);
      op = -1;
      continue;
    }
    const std::string trimmed = Trim(line);
    if (StartsWith(trimmed, "方法 填顶点")) {
      const char* digits = trimmed.c_str() + std::strlen("方法 填顶点");
      char* end = nullptr;
      const long long n = std::strtoll(digits, &end, 10);
      op = end != digits && !kind.empty() ? n : -1;
      if (op >= 0) tables[kind][op];
      continue;
    }
    if (StartsWith(trimmed, "方法 ") || StartsWith(trimmed, "事件 ") ||
        trimmed == "结束 方法" || trimmed == "结束 类") {
      op = -1;
      continue;
    }
    if (op < 0) continue;
    if (StartsWith(trimmed, "描述填顶点模板(")) {
      const char* p = trimmed.c_str() + std::strlen("描述填顶点模板(");
      char* end = nullptr;
      (void)std::strtoll(p, &end, 10);  // own op index
      if (end && *end == ',') {
        const long long tmpl = std::strtoll(end + 1, &end, 10);
        double dx = 0, dy = 0;
        if (end && *end == ',') dx = std::strtod(end + 1, &end);
        if (end && *end == ',') dy = std::strtod(end + 1, &end);
        pending[kind][op] = {tmpl, dx, dy};
      }
      continue;
    }
    if (StartsWith(trimmed, "描述填顶点(") ||
        StartsWith(trimmed, "描述填画笔(")) {
      const std::size_t open = trimmed.find("[[");
      const std::size_t close =
          open == std::string::npos
              ? std::string::npos
              : trimmed.find("]]", open + 2);
      if (open == std::string::npos || close == std::string::npos)
        continue;
      std::vector<double>& flat = tables[kind][op];
      flat.clear();
      const char* p = trimmed.c_str() + open + 2;
      const char* limit = trimmed.c_str() + close;
      while (p < limit) {
        char* end = nullptr;
        const double value = std::strtod(p, &end);
        if (end == p) break;
        flat.push_back(value);
        p = end;
        if (p < limit && *p == ',') ++p;
      }
      continue;
    }
    if (!StartsWith(trimmed, "顶点别名[")) continue;
    const char* digits = trimmed.c_str() + std::strlen("顶点别名[");
    char* end = nullptr;
    const long long index = std::strtoll(digits, &end, 10);
    if (end == digits || index < 0 || index > 1000000) continue;
    const std::size_t eq = trimmed.find('=', end - trimmed.c_str());
    if (eq == std::string::npos) continue;
    const double value =
        std::strtod(trimmed.c_str() + eq + 1, nullptr);
    std::vector<double>& flat = tables[kind][op];
    if (static_cast<std::size_t>(index) >= flat.size())
      flat.resize(static_cast<std::size_t>(index) + 1, 0.0);
    flat[static_cast<std::size_t>(index)] = value;
  }
  for (auto& [kind_name, ops] : pending) {
    for (auto& [op_index, ref] : ops) {
      std::vector<double> flat;
      long long cur = op_index;
      double total_dx = 0, total_dy = 0;
      for (int depth = 0; depth < 64; ++depth) {
        auto it = pending[kind_name].find(cur);
        if (it == pending[kind_name].end()) break;
        total_dx += std::get<1>(it->second);
        total_dy += std::get<2>(it->second);
        cur = std::get<0>(it->second);
        auto base = tables[kind_name].find(cur);
        if (base != tables[kind_name].end() &&
            pending[kind_name].find(cur) ==
                pending[kind_name].end()) {
          flat = base->second;
          break;
        }
      }
      for (std::size_t i = 0; i + 1 < flat.size(); i += 2) {
        flat[i] += total_dx;
        flat[i + 1] += total_dy;
      }
      tables[kind_name][op_index] = std::move(flat);
    }
  }
  return tables;
}

Json* MetaGetMut(Json* obj, const char* key) {
  if (!obj || obj->kind != Json::Obj) return nullptr;
  for (auto& [k, v] : obj->obj)
    if (k == key) return &v;
  return nullptr;
}

void MetaErase(Json* obj, const char* key) {
  auto& entries = obj->obj;
  entries.erase(std::remove_if(entries.begin(), entries.end(),
                                 [key](const auto& entry) {
                                   return entry.first == key;
                                 }),
                entries.end());
}

// Rebuild inline points for layers carrying 顶点引用
// [op, offset, count] (+ optional 顶点变换 [ax,bx,ay,by]
// inverse layout affine), restoring the pre-slim scene shape.
// Layers with inline points (old metadata) pass through.
bool RebuildPreviewPoints(Json* scene, const std::string& kind,
                          const VertexTables& tables,
                          std::string* error) {
  Json* layers = MetaGetMut(scene, "layers");
  if (!layers || layers->kind != Json::Arr) return true;
  for (Json& layer : layers->arr) {
    const Json* ref = layer.Get("顶点引用");
    if (!ref || layer.Get("points")) continue;
    const std::string layer_id = layer.Text("id");
    auto fail = [&](const std::string& what) {
      *error = kind + " 绘制预览顶点引用无法重建（图层 " +
               layer_id + "）：" + what;
      return false;
    };
    if (ref->kind != Json::Arr || ref->arr.size() != 3 ||
        ref->arr[0].kind != Json::Num ||
        ref->arr[1].kind != Json::Num ||
        ref->arr[2].kind != Json::Num)
      return fail("顶点引用须为 [操作序, 起点, 点数]");
    const long long op = static_cast<long long>(ref->arr[0].num);
    const long long offset = static_cast<long long>(ref->arr[1].num);
    const long long count = static_cast<long long>(ref->arr[2].num);
    const auto kind_it = tables.find(kind);
    if (kind_it == tables.end())
      return fail("缺同绳包 源代码/组件.t 或其中无此类");
    const auto op_it = kind_it->second.find(op);
    if (op_it == kind_it->second.end())
      return fail("组件.t 无 填顶点" + std::to_string(op));
    const std::vector<double>& flat = op_it->second;
    if (offset < 0 || count < 0 ||
        static_cast<std::size_t>((offset + count) * 2) > flat.size())
      return fail("顶点引用越界（操作 " + std::to_string(op) + "）");
    double ax = 1, bx = 0, ay = 1, by = 0;
    if (const Json* transform = layer.Get("顶点变换")) {
      if (transform->kind != Json::Arr ||
          transform->arr.size() != 4)
        return fail("顶点变换须为 [ax,bx,ay,by]");
      ax = transform->arr[0].num;
      bx = transform->arr[1].num;
      ay = transform->arr[2].num;
      by = transform->arr[3].num;
    }
    Json points;
    points.kind = Json::Arr;
    for (long long i = 0; i < count; ++i) {
      const double x = ax * flat[(offset + i) * 2] + bx;
      const double y = ay * flat[(offset + i) * 2 + 1] + by;
      Json point;
      point.kind = Json::Arr;
      for (double v : {x, y}) {
        Json num;
        num.kind = Json::Num;
        num.num = std::round(v * 100.0) / 100.0;
        if (num.num == 0) num.num = 0;  // normalize -0
        point.arr.push_back(num);
      }
      points.arr.push_back(std::move(point));
    }
    MetaErase(&layer, "顶点引用");
    MetaErase(&layer, "顶点变换");
    layer.obj.emplace_back("points", std::move(points));
  }
  return true;
}

}  // namespace

bool LoadComponentMetadata(const std::string& lib_id,
                           const std::string& json_text,
                           std::string* error,
                           const std::string& component_source) {
  auto fail = [&](const std::string& message) {
    if (error) *error = lib_id + " 组件元数据：" + message;
    return false;
  };
  Json root;
  JsonParser parser(json_text);
  if (!parser.Parse(&root)) return fail(parser.error);
  const Json* registry = root.Get("组件注册表");
  if (!registry || registry->kind != Json::Arr)
    return fail("缺少组件注册表数组");
  MetaLib lib;
  lib.preview_tokens = ParsePreviewTokens(root.Get("预览令牌"));
  // Drawn-library envelope (P1 §3⑤): 绘制库.icons is library-level;
  // a component's 绘制预览 scene may carry icon/instance layers
  // without its own icons table (the adapter currently expands
  // both to path layers, but the envelope contract must not drop
  // them), so inject the library icons into scenes lacking them.
  // Slim metadata (2026-12-26) likewise lifts tokens/textStyles/
  // motions/preview to 绘制库; inject any the scene lacks (old
  // scenes carrying them inline keep theirs).
  const Json* drawn_lib = root.Get("绘制库");
  if (drawn_lib && drawn_lib->kind != Json::Obj) drawn_lib = nullptr;
  const Json* common_props = root.Get("公共属性schema");
  const VertexTables vertex_tables =
      component_source.empty() ||
              json_text.find("顶点引用") == std::string::npos
          ? VertexTables{}
          : ParseVertexTables(component_source);
  if (const Json* keys = root.Get("配置表特殊键");
      keys && keys->kind == Json::Arr)
    for (const Json& k : keys->arr)
      if (k.kind == Json::Str) lib.special_keys.push_back(k.str);
  for (const Json& entry : registry->arr) {
    const std::string kind = entry.Text("种");
    if (kind.empty()) return fail("组件条目缺少种");
    // Reloading the same library is the normal designer re-open
    // path (dualschema1224 device: second OpenDesigner failed
    // every time because IsKnownKind also matches this lib's own
    // already-loaded kinds).  Only a basic-library kind or a
    // kind owned by a different metadata library conflicts.
    std::string other;
    const bool in_meta = FindMeta(kind, &other);
    if (in_meta && other != lib_id)
      return fail("组件名与 " + other + " 冲突：" + kind);
    if (!in_meta && IsKnownKind(kind))
      return fail("组件名与基本库冲突：" + kind);
    for (const MetaComponent& seen : lib.components)
      if (seen.info.kind == kind)
        return fail("组件注册表内重名：" + kind);
    MetaComponent comp;
    comp.base = entry.Text("父类");
    comp.layout_mode = entry.Text("布局");
    comp.info.kind = kind;
    comp.info.display_name = entry.Text("名", kind);
    comp.info.category = entry.Text("分组", "其他");
    comp.info.is_layout = entry.BoolOr("容器");
    comp.info.phase1 = entry.BoolOr("可拖放");
    comp.info.known = true;
    comp.info.registry = lib_id;
    for (const char* scene_key :
         {"绘制预览", "预览场景", "预览场景数据", "previewScene", "scene"}) {
      if (const Json* scene = entry.Get(scene_key);
          scene && scene->kind == Json::Obj) {
        Json scene_copy = *scene;
        std::string rebuild_error;
        if (!RebuildPreviewPoints(&scene_copy, kind, vertex_tables,
                                  &rebuild_error))
          return fail(rebuild_error);
        if (drawn_lib) {
          for (const char* key :
               {"icons", "tokens", "textStyles", "motions", "preview"})
            if (const Json* value = drawn_lib->Get(key);
                value && !scene_copy.Get(key))
              scene_copy.obj.emplace_back(key, *value);
        }
        WriteMetaJson(scene_copy, &comp.preview_scene_json);
        break;
      }
    }
    if (const Json* shape = entry.Get("预览形态")) {
      if (shape->kind == Json::Str) comp.preview_shape = shape->str;
      if (shape->kind == Json::Obj) {
        comp.preview_shape = shape->Text("形态");
        if (const Json* corner = shape->Get("圆角");
            corner && corner->kind == Json::Num)
          comp.preview_corner = corner->num;
      }
    }
    {
      // Slim metadata: entry 属性schema holds only own/diff
      // props; 公共属性段 names envelope 公共属性schema segments
      // merged back as 前段 + diff + 后段 (old full-array form
      // has no 公共属性段 and loads as-is).  前段 宽度/高度
      // defaults are overridden by entry 默认属性 (design size).
      struct PropEntryRef {
        const Json* prop;
        bool front;
      };
      std::vector<PropEntryRef> prop_entries;
      bool want_front = false, want_back = false;
      if (const Json* segments = entry.Get("公共属性段");
          segments && segments->kind == Json::Arr) {
        for (const Json& segment : segments->arr) {
          if (segment.kind == Json::Str && segment.str == "前段")
            want_front = true;
          else if (segment.kind == Json::Str && segment.str == "后段")
            want_back = true;
          else
            return fail(kind + " 公共属性段含未知段：" +
                        (segment.kind == Json::Str ? segment.str
                                                   : std::string("?")));
        }
      }
      auto add_segment = [&](const char* name, bool front) {
        const Json* segment =
            common_props && common_props->kind == Json::Obj
                ? common_props->Get(name)
                : nullptr;
        if (!segment || segment->kind != Json::Arr) return false;
        for (const Json& p : segment->arr)
          prop_entries.push_back({&p, front});
        return true;
      };
      if (want_front && !add_segment("前段", true))
        return fail(kind + " 声明公共属性段前段但信封缺公共属性schema.前段");
      if (const Json* props = entry.Get("属性schema");
          props && props->kind == Json::Arr)
        for (const Json& p : props->arr)
          prop_entries.push_back({&p, false});
      if (want_back && !add_segment("后段", false))
        return fail(kind + " 声明公共属性段后段但信封缺公共属性schema.后段");
      const Json* entry_defaults = entry.Get("默认属性");
      for (const PropEntryRef& ref : prop_entries) {
        const Json& p = *ref.prop;
        if (!p.BoolOr("可设计") || !p.BoolOr("可写", true)) continue;
        PropSchema schema;
        schema.name = p.Text("名");
        if (schema.name.empty()) continue;
        schema.type = p.Text("类型");
        schema.owner = p.Text("声明于", kind);
        schema.group = p.Text("分组", "其他");
        schema.parent_channel = p.Text("通道") == "父";
        schema.editor = MetaEditorFor(schema.type);
        const Json* default_value = p.Get("默认值");
        if (ref.front && entry_defaults &&
            (schema.name == "宽度" || schema.name == "高度"))
          if (const Json* overridden =
                  entry_defaults->Get(schema.name.c_str()))
            default_value = overridden;
        schema.default_value = MetaDefault(default_value);
        if (const Json* options = p.Get("可选值");
            options && options->kind == Json::Arr) {
          for (const Json& option : options->arr) {
            schema.enum_options.push_back(option.Text("值"));
            schema.enum_labels.push_back(
                option.Text("标签", option.Text("值")));
          }
          if (!schema.enum_options.empty())
            schema.editor = EditorKind::Enum;
        }
        comp.props.push_back(std::move(schema));
      }
    }
    // 配置表特殊键 标识 is editable on every metadata component
    // (semantic identity); 父布局/根布局 are structural, handled
    // by the model itself.
    for (const std::string& key : lib.special_keys) {
      if (key == "父布局" || key == "根布局") continue;
      bool present = false;
      for (const PropSchema& p : comp.props)
        if (p.name == key) present = true;
      if (present) continue;
      PropSchema schema;
      schema.name = key;
      schema.type = "文本";
      schema.owner = kind;
      schema.group = "语义";
      schema.editor = EditorKind::Text;
      schema.special = true;
      schema.default_value = Value::TextOf("");
      comp.props.push_back(std::move(schema));
    }
    if (const Json* events = entry.Get("事件集");
        events && events->kind == Json::Arr) {
      for (const Json& e : events->arr) {
        EventSchema schema;
        schema.name = e.Text("名");
        if (schema.name.empty()) continue;
        schema.owner = kind;
        // 签名 "被单击()" / "值改变(值: 小数): 逻辑型" -> params/return.
        const std::string sig = e.Text("签名");
        const std::size_t open = sig.find('(');
        const std::size_t close = sig.rfind(')');
        if (open != std::string::npos && close != std::string::npos &&
            close > open) {
          schema.params = Trim(sig.substr(open + 1, close - open - 1));
          std::string tail = Trim(sig.substr(close + 1));
          if (!tail.empty() && (tail.front() == ':' ||
                                tail.compare(0, 3, "：") == 0))
            schema.return_type =
                Trim(tail.substr(tail.front() == ':' ? 1 : 3));
        }
        comp.events.push_back(std::move(schema));
      }
    }
    lib.components.push_back(std::move(comp));
  }
  MetaLibs()[lib_id] = std::move(lib);
  return true;
}

void ClearComponentMetadata(const std::string& lib_id) {
  if (lib_id.empty()) MetaLibs().clear();
  else MetaLibs().erase(lib_id);
}

std::vector<std::string> LoadedMetadataLibs() {
  std::vector<std::string> out;
  for (const auto& [id, lib] : MetaLibs()) out.push_back(id);
  return out;
}

std::vector<ComponentInfo> MetadataComponents(
    const std::vector<std::string>& lib_ids) {
  std::vector<ComponentInfo> out;
  for (const std::string& id : lib_ids) {
    const auto it = MetaLibs().find(id);
    if (it == MetaLibs().end()) continue;
    for (const MetaComponent& c : it->second.components)
      if (c.info.phase1) out.push_back(c.info);
  }
  // Palette order: categories in first-seen metadata order,
  // metadata order inside each category.
  std::vector<std::string> categories;
  for (const ComponentInfo& info : out)
    if (std::find(categories.begin(), categories.end(),
                  info.category) == categories.end())
      categories.push_back(info.category);
  std::stable_sort(out.begin(), out.end(),
                   [&categories](const ComponentInfo& a,
                                 const ComponentInfo& b) {
                     const auto rank = [&categories](
                                           const std::string& c) {
                       return std::find(categories.begin(),
                                        categories.end(), c) -
                              categories.begin();
                     };
                     return rank(a.category) < rank(b.category);
                   });
  return out;
}

std::string PluginComponentSourceId(const std::string& plugin_id) {
  return "plugin:" + plugin_id;
}

bool IsPluginComponentSource(const std::string& registry_id) {
  return registry_id.rfind("plugin:", 0) == 0;
}

std::string LoadPluginComponents(
    const std::string& plugin_id,
    const std::vector<ComponentSourceDecl>& decls,
    std::vector<std::string>* conflicts) {
  const std::string source_id = PluginComponentSourceId(plugin_id);
  // Replace this plugin's previous load first: its own kinds are
  // not conflicts with themselves (designer re-open path).
  MetaLibs().erase(source_id);
  MetaLib lib;
  std::set<std::string> seen;
  for (const ComponentSourceDecl& decl : decls) {
    auto conflict = [&](const std::string& what) {
      if (conflicts)
        conflicts->push_back("插件「" + plugin_id + "」组件「" +
                             decl.kind + "」" + what + "，未进设计器");
    };
    if (decl.kind.empty()) {
      conflict("种名为空");
      continue;
    }
    if (!seen.insert(decl.kind).second) {
      conflict("在插件内重名");
      continue;
    }
    std::string other;
    if (FindMeta(decl.kind, &other)) {
      conflict(IsPluginComponentSource(other)
                   ? "与插件「" + other.substr(7) + "」的同名组件冲突"
                   : "与绳包「" + other + "」的同名组件冲突");
      continue;
    }
    if (IsKnownKind(decl.kind)) {
      conflict("与基本库同名组件冲突");
      continue;
    }
    MetaComponent comp;
    comp.layout_mode = decl.layout_mode;
    comp.preview_shape = decl.preview_shape;
    comp.preview_corner = decl.preview_corner;
    comp.preview_tokens = decl.preview_tokens;
    comp.has_preview_tokens = true;
    comp.info.kind = decl.kind;
    comp.info.display_name = decl.title.empty() ? decl.kind : decl.title;
    comp.info.category = decl.category.empty() ? "其他" : decl.category;
    comp.info.is_layout = decl.container;
    comp.info.phase1 = decl.draggable;
    comp.info.known = true;
    comp.info.registry = source_id;
    comp.props = decl.props;
    for (PropSchema& prop : comp.props)
      if (prop.owner.empty()) prop.owner = decl.kind;
    comp.events = decl.events;
    for (EventSchema& event : comp.events)
      if (event.owner.empty()) event.owner = decl.kind;
    lib.components.push_back(std::move(comp));
  }
  MetaLibs()[source_id] = std::move(lib);
  return source_id;
}

void ClearPluginComponentSources() {
  for (auto it = MetaLibs().begin(); it != MetaLibs().end();) {
    if (IsPluginComponentSource(it->first))
      it = MetaLibs().erase(it);
    else
      ++it;
  }
}

bool IsPluginKind(const std::string& kind) {
  std::string lib_id;
  return FindMeta(kind, &lib_id) && IsPluginComponentSource(lib_id);
}

bool IsMetadataKind(const std::string& kind) {
  return FindMeta(kind) != nullptr;
}

PreviewSpec PreviewForKind(const std::string& kind) {
  PreviewSpec spec;
  std::string lib_id;
  if (const MetaComponent* meta = FindMeta(kind, &lib_id)) {
    spec.tokens = meta->has_preview_tokens
                      ? meta->preview_tokens
                      : MetaLibs()[lib_id].preview_tokens;
    spec.shape = meta->preview_shape;
    spec.scene_json = meta->preview_scene_json;
    if (meta->preview_corner >= 0)
      spec.tokens.corner = meta->preview_corner;
    if (spec.shape.empty()) {
      const std::string& group = meta->info.category;
      if (group == "按钮") spec.shape = "按钮";
      else if (group == "输入") spec.shape = "输入";
      else if (group == "选择")
        spec.shape = kind.find("复选") != std::string::npos ||
                             kind.find("多选") != std::string::npos
                         ? "复选"
                         : "开关";
      else if (group == "导航") spec.shape = "导航";
      else if (group == "展示" || group == "呈现") spec.shape = "文本";
    }
    return spec;
  }
  // Builtin basic library: same declaration surface, host-side
  // values matching the Android runtime form (MD blue primary
  // unless the app theme overrides, small-radius buttons).
  if (kind == "按钮") spec.shape = "按钮";
  else if (kind == "文本框") spec.shape = "文本";
  else if (kind == "编辑框") spec.shape = "输入";
  else if (kind == "开关") spec.shape = "开关";
  else if (kind == "多选框" || kind == "单选框") spec.shape = "复选";
  else if (kind == "列表框") spec.shape = "列表";
  spec.tokens.corner = 4;
  return spec;
}

std::string RegistryOfKind(const std::string& kind) {
  std::string lib_id;
  return FindMeta(kind, &lib_id) ? lib_id : "";
}

SchemaStats DesignerSchemaStats() {
  SchemaStats s;
  s.classes = sizeof(kSchemaClasses) / sizeof(kSchemaClasses[0]);
  s.prop_declarations = sizeof(kSchemaProps) / sizeof(kSchemaProps[0]);
  s.event_declarations = sizeof(kSchemaEvents) / sizeof(kSchemaEvents[0]);
  std::set<std::string> names;
  for (const auto& p : kSchemaProps) names.insert(p.name);
  s.prop_names = names.size();
  names.clear();
  for (const auto& p : kSchemaLayoutProps) names.insert(p.name);
  s.layout_prop_names = names.size();
  names.clear();
  for (const auto& e : kSchemaEvents) names.insert(e.name);
  s.event_names = names.size();
  return s;
}

const std::vector<ComponentInfo>& DesignerComponents() {
  // Phase-1 set (P4-6 / research §6.1): 5 layouts + 15 controls.
  // 宫格列表框/文本列表框/画板/视频/GIF/日期/时间选择框 and the
  // remaining layouts are phase 2 (parse + placeholder only).
  static const std::vector<ComponentInfo> components = [] {
    const std::pair<const char*, const char*> table[] = {
        {"线性布局", "布局"},   {"相对布局", "布局"},
        {"自适应布局", "布局"}, {"滚动布局", "布局"},
        {"横向滚动布局", "布局"},
        {"文本框", "基础"},     {"按钮", "基础"},
        {"编辑框", "基础"},     {"图片框", "基础"},
        {"圆形图片框", "基础"},
        {"多选框", "选择"},     {"单选框", "选择"},
        {"开关", "选择"},       {"下拉列表框", "选择"},
        {"拖动条", "选择"},     {"评分条", "选择"},
        {"进度条", "展示"},     {"圆形进度条", "展示"},
        {"浏览框", "展示"},     {"列表框", "展示"},
    };
    std::vector<ComponentInfo> out;
    for (const auto& [kind, category] : table) {
      ComponentInfo info;
      info.kind = kind;
      info.category = category;
      info.phase1 = true;
      info.known = IsKnownKind(kind);
      info.is_layout = IsLayoutKind(kind);
      out.push_back(info);
    }
    return out;
  }();
  return components;
}

bool IsKnownKind(const std::string& kind) {
  return ClassBases().count(kind) > 0 || IsMetadataKind(kind);
}

bool KindInherits(const std::string& kind, const std::string& base) {
  for (const std::string& cls : ChainOf(kind))
    if (cls == base) return true;
  std::string cur = kind;
  std::set<std::string> seen;
  while (seen.insert(cur).second) {
    if (cur == base) return true;
    const MetaComponent* meta = FindMeta(cur);
    if (!meta || meta->base.empty()) break;
    cur = meta->base;
  }
  return false;
}

bool IsLayoutKind(const std::string& kind) {
  if (const MetaComponent* meta = FindMeta(kind))
    return meta->info.is_layout;
  return KindInherits(kind, "布局组件");
}

ComponentInfo LookupComponent(const std::string& kind) {
  if (const MetaComponent* meta = FindMeta(kind)) return meta->info;
  for (const ComponentInfo& info : DesignerComponents())
    if (info.kind == kind) return info;
  ComponentInfo info;
  info.kind = kind;
  info.known = IsKnownKind(kind);
  info.is_layout = IsLayoutKind(kind);
  info.phase1 = false;
  info.category = info.is_layout ? "布局" : "其他";
  return info;
}

std::vector<PropSchema> PropsFor(const std::string& kind) {
  if (const MetaComponent* meta = FindMeta(kind)) return meta->props;
  if (!IsKnownKind(kind)) return {};
  return CollectProps(kind, false);
}

std::vector<PropSchema> ParentPropsFor(const std::string& parent_kind) {
  // Metadata parent-channel props ride on the child's own schema
  // (通道=父), so nothing extra comes from the parent.
  if (IsMetadataKind(parent_kind)) return {};
  if (!IsKnownKind(parent_kind)) return {};
  return CollectProps(parent_kind, true);
}

std::vector<EventSchema> EventsFor(const std::string& kind) {
  std::vector<EventSchema> out;
  if (const MetaComponent* meta = FindMeta(kind)) return meta->events;
  if (!IsKnownKind(kind)) return out;
  std::set<std::string> seen;
  for (const std::string& cls : ChainOf(kind)) {
    for (const auto& e : kSchemaEvents) {
      if (cls != e.owner) continue;
      if (!seen.insert(e.name).second) continue;
      out.push_back({e.name, e.owner, e.params, e.return_type});
    }
  }
  return out;
}

std::optional<PropSchema> FindProp(const std::string& kind,
                                   const std::string& name,
                                   bool parent_channel,
                                   const std::string& parent_kind) {
  if (IsMetadataKind(kind)) {
    for (const PropSchema& p : PropsFor(kind))
      if (p.name == name && p.parent_channel == parent_channel)
        return p;
    return std::nullopt;
  }
  const std::vector<PropSchema> props =
      parent_channel ? ParentPropsFor(parent_kind) : PropsFor(kind);
  for (const PropSchema& p : props)
    if (p.name == name) return p;
  return std::nullopt;
}

std::optional<EventSchema> FindEvent(const std::string& kind,
                                     const std::string& name) {
  for (const EventSchema& e : EventsFor(kind))
    if (e.name == name) return e;
  return std::nullopt;
}


// ----------------------------------------------------------------- model

const PropEntry* Node::Find(const std::string& name,
                            bool parent_channel) const {
  for (const PropEntry& p : props)
    if (p.name == name && p.parent_channel == parent_channel) return &p;
  return nullptr;
}

std::optional<Value> Node::Get(const std::string& name,
                               bool parent_channel) const {
  const PropEntry* p = Find(name, parent_channel);
  if (!p) return std::nullopt;
  return p->value;
}

namespace {

struct ClassSpan {
  std::string name;
  std::string base;
  std::size_t header_begin = 0;  // start of the 类 line
  std::size_t body_begin = 0;    // just past the header line
  std::size_t body_end = 0;      // start of the 结束 类 line
};

// Locate top-level 类 ... 结束 类 spans.  Declaration-level scan
// only (strings/comments/long-text skipped); nested classes are not
// expected in a window file and would end the outer span early --
// the resulting diagnostics name the problem instead of guessing.
std::vector<ClassSpan> FindClasses(const std::string& source) {
  std::vector<ClassSpan> classes;
  std::size_t i = 0;
  const std::size_t n = source.size();
  auto line_start = [&](std::size_t pos) {
    return pos == 0 || source[pos - 1] == '\n';
  };
  while (i < n) {
    const std::size_t skipped = SkipNoise(source, i);
    if (skipped != i) {
      i = skipped;
      continue;
    }
    // Optional indent, then 类 at a word boundary.
    std::size_t j = i;
    while (j < n && (source[j] == ' ' || source[j] == '\t')) ++j;
    const bool is_class_kw =
        line_start(i) && source.compare(j, 3, "类") == 0 &&
        j + 3 < n && (source[j + 3] == ' ' || source[j + 3] == '\t');
    if (!is_class_kw) {
      const std::size_t eol = source.find('\n', i);
      i = eol == std::string::npos ? n : eol + 1;
      continue;
    }
    std::size_t p = j + 3;
    while (p < n && (source[p] == ' ' || source[p] == '\t')) ++p;
    const std::size_t name_begin = p;
    while (p < n && IsIdentByte(static_cast<unsigned char>(source[p]))) ++p;
    ClassSpan span;
    span.name = source.substr(name_begin, p - name_begin);
    span.header_begin = i;
    while (p < n && (source[p] == ' ' || source[p] == '\t')) ++p;
    if (p < n && (source[p] == ':' ||
                  source.compare(p, 3, "：") == 0)) {
      p += source[p] == ':' ? 1 : 3;
      while (p < n && (source[p] == ' ' || source[p] == '\t')) ++p;
      const std::size_t base_begin = p;
      while (p < n && IsIdentByte(static_cast<unsigned char>(source[p])))
        ++p;
      span.base = source.substr(base_begin, p - base_begin);
    }
    const std::size_t eol = source.find('\n', p);
    span.body_begin = eol == std::string::npos ? n : eol + 1;
    // Body ends at the first 结束 类 line.
    span.body_end = n;
    std::size_t q = span.body_begin;
    while (q < n) {
      const std::size_t qeol = source.find('\n', q);
      const std::size_t line_end = qeol == std::string::npos ? n : qeol;
      const std::string line = Trim(source.substr(q, line_end - q));
      if (line == "结束 类" || line == "结束类") {
        span.body_end = q;
        break;
      }
      q = line_end + 1;
    }
    if (!span.name.empty()) classes.push_back(span);
    i = span.body_end < n ? span.body_end : n;
    const std::size_t eol2 = source.find('\n', i);
    i = eol2 == std::string::npos ? n : eol2 + 1;
  }
  return classes;
}

struct DeclSpan {
  std::size_t begin = 0;  // start of the @组件配置 line (incl. indent)
  std::size_t end = 0;    // end of the 变量 line (excl. newline)
  std::string args;       // inside @组件配置(...)
  std::string var_name;
  std::string kind;
  bool parsed = false;
};

// Find @组件配置 declarations inside [begin, end).
std::vector<DeclSpan> FindDecls(const std::string& source,
                                std::size_t begin, std::size_t end) {
  std::vector<DeclSpan> decls;
  std::size_t i = begin;
  while (i < end) {
    const std::size_t skipped = SkipNoise(source, i);
    if (skipped != i) {
      i = std::min(skipped, end);
      continue;
    }
    const bool line_begin = i == begin || source[i - 1] == '\n';
    std::size_t j = i;
    while (j < end && (source[j] == ' ' || source[j] == '\t')) ++j;
    if (!line_begin ||
        source.compare(j, std::char_traits<char>::length("@组件配置"),
                       "@组件配置") != 0) {
      const std::size_t eol = source.find('\n', i);
      i = (eol == std::string::npos || eol >= end) ? end : eol + 1;
      continue;
    }
    DeclSpan decl;
    decl.begin = i;
    std::size_t p = j + std::char_traits<char>::length("@组件配置");
    while (p < end && (source[p] == ' ' || source[p] == '\t')) ++p;
    if (p >= end || source[p] != '(') {
      decl.end = p;
      decls.push_back(decl);
      i = p;
      continue;
    }
    const std::size_t close = MatchBracket(source, p);
    if (close == std::string::npos || close >= end) {
      decl.end = end;
      decls.push_back(decl);
      break;
    }
    decl.args = source.substr(p + 1, close - p - 1);
    // Next non-empty line must be 变量 <name> [:：] <kind>.
    std::size_t q = close + 1;
    const std::size_t eol = source.find('\n', q);
    q = eol == std::string::npos ? end : eol + 1;
    while (q < end) {
      const std::size_t qeol = source.find('\n', q);
      const std::size_t line_end =
          (qeol == std::string::npos || qeol > end) ? end : qeol;
      if (!Trim(source.substr(q, line_end - q)).empty()) {
        decl.end = line_end;
        const std::string line = Trim(source.substr(q, line_end - q));
        if (StartsWith(line, "变量")) {
          std::size_t r = std::char_traits<char>::length("变量");
          while (r < line.size() && (line[r] == ' ' || line[r] == '\t'))
            ++r;
          const std::size_t nb = r;
          while (r < line.size() &&
                 IsIdentByte(static_cast<unsigned char>(line[r])))
            ++r;
          decl.var_name = line.substr(nb, r - nb);
          while (r < line.size() && (line[r] == ' ' || line[r] == '\t'))
            ++r;
          if (r < line.size() &&
              (line[r] == ':' || line.compare(r, 3, "：") == 0)) {
            r += line[r] == ':' ? 1 : 3;
            while (r < line.size() && (line[r] == ' ' || line[r] == '\t'))
              ++r;
            const std::size_t kb = r;
            while (r < line.size() &&
                   IsIdentByte(static_cast<unsigned char>(line[r])))
              ++r;
            decl.kind = line.substr(kb, r - kb);
          }
          decl.parsed = !decl.var_name.empty() && !decl.kind.empty();
        }
        break;
      }
      q = line_end + 1;
    }
    if (decl.end == 0) decl.end = close + 1;
    decls.push_back(decl);
    i = decl.end;
  }
  return decls;
}

Node NodeFromDecl(const std::string& source, const DeclSpan& decl,
                  std::vector<Diagnostic>* diagnostics) {
  Node node;
  node.id = decl.var_name;
  node.kind = decl.kind;
  node.original_text = source.substr(decl.begin, decl.end - decl.begin);
  if (!decl.parsed) {
    node.parse_error = true;
    diagnostics->push_back(
        {node.id, "组件声明无法解析（缺少变量名或类型），已只读保留", true});
    return node;
  }
  bool is_root = false;
  for (const std::string& part : SplitTopLevel(decl.args)) {
    const std::string t = Trim(part);
    if (t.empty()) continue;
    if (t.front() == '{') {
      const std::size_t close = MatchBracket(t, 0);
      const std::string inner =
          close == std::string::npos ? t.substr(1)
                                     : t.substr(1, close - 1);
      for (const std::string& entry : SplitTopLevel(inner)) {
        const std::string e = Trim(entry);
        if (e.empty()) continue;
        const std::size_t eq = TopLevelEquals(e);
        if (eq == std::string::npos) {
          node.parse_error = true;
          diagnostics->push_back(
              {node.id, "属性表项无法解析：" + e + "，已只读保留", true});
          continue;
        }
        PropEntry prop;
        std::string key = Trim(e.substr(0, eq));
        if (!key.empty() && key.front() == '$') {
          prop.parent_channel = true;
          key = Trim(key.substr(1));
        }
        prop.name = key;
        prop.value = ParseValue(e.substr(eq + 1));
        node.props.push_back(prop);
      }
      continue;
    }
    const std::size_t eq = TopLevelEquals(t);
    if (eq == std::string::npos) {
      node.parse_error = true;
      diagnostics->push_back(
          {node.id, "组件配置参数无法解析：" + t + "，已只读保留", true});
      continue;
    }
    const std::string key = Trim(t.substr(0, eq));
    const Value value = ParseValue(t.substr(eq + 1));
    if (key == "根布局") {
      is_root = value.kind == ValueKind::Boolean && value.boolean;
    } else if (key == "父布局") {
      node.parent_id = Trim(t.substr(eq + 1));
    } else {
      node.parse_error = true;
      diagnostics->push_back(
          {node.id, "未知组件配置参数：" + key + "，已只读保留", true});
    }
  }
  if (is_root) node.parent_id.clear();
  return node;
}

// -------------------------------------------------- manual leaf nodes
//
// Leaf 懒创建 residual: a leaf component created by hand in code
// (non-layout field or local variable, e.g.
//   变量 提示: 文本框
//   提示.内容 = [[你好]]
//   线性布局1.添加组件(提示)
// ) never appeared in the designer: the model only projected the
// @组件配置 declaration region, so the preview/tree silently
// omitted a component the built app shows.  Project such leaves
// read-only: declaration line gives id/kind, `父.添加组件(名)`
// gives the parent, `名.属性 = 值` gives preview properties.
// Layout kinds are excluded (a hand-built container subtree is
// code structure, not a leaf); unknown kinds are excluded (no
// schema to render/measure with).  Manual nodes are never
// emitted and every model operation refuses them by name.

bool ParseIdentRun(const std::string& s, std::size_t& i,
                   std::string* out) {
  while (i < s.size() && (s[i] == ' ' || s[i] == '\t')) ++i;
  const std::size_t begin = i;
  while (i < s.size() && IsIdentByte(static_cast<unsigned char>(s[i])))
    ++i;
  if (i == begin) return false;
  *out = s.substr(begin, i - begin);
  return true;
}

void SkipSpaces(const std::string& s, std::size_t& i) {
  while (i < s.size() && (s[i] == ' ' || s[i] == '\t')) ++i;
}

bool ConsumeColon(const std::string& s, std::size_t& i) {
  SkipSpaces(s, i);
  if (i < s.size() && s[i] == ':') {
    ++i;
    return true;
  }
  if (s.compare(i, 3, "：") == 0) {
    i += 3;
    return true;
  }
  return false;
}

std::vector<Node> FindManualLeaves(
    const std::string& source, std::size_t begin, std::size_t end,
    const std::vector<DeclSpan>& decls,
    const std::map<std::string, std::string>& declared_kinds,
    const std::string& root_id) {
  struct Line {
    std::string text;  // trimmed
  };
  std::vector<Line> lines;
  for (std::size_t i = begin; i < end;) {
    const std::size_t eol = source.find('\n', i);
    const std::size_t line_end =
        (eol == std::string::npos || eol > end) ? end : eol;
    bool in_decl = false;
    for (const DeclSpan& decl : decls)
      if (i >= decl.begin && i < decl.end) in_decl = true;
    if (!in_decl) {
      std::string text = Trim(source.substr(i, line_end - i));
      if (!text.empty() && !StartsWith(text, "//"))
        lines.push_back({std::move(text)});
    }
    i = line_end + 1;
  }

  std::vector<Node> manual;
  auto find_manual = [&](const std::string& id) -> Node* {
    for (Node& node : manual)
      if (node.id == id) return &node;
    return nullptr;
  };

  // Pass 1: declarations `变量 名: 类` / `变量 名 = 创建 类...`.
  for (const Line& line : lines) {
    if (!StartsWith(line.text, "变量")) continue;
    std::size_t i = std::char_traits<char>::length("变量");
    std::string name, kind;
    if (!ParseIdentRun(line.text, i, &name)) continue;
    if (declared_kinds.count(name) || find_manual(name)) continue;
    std::size_t probe = i;
    if (ConsumeColon(line.text, probe)) {
      if (!ParseIdentRun(line.text, probe, &kind)) continue;
    } else {
      SkipSpaces(line.text, probe);
      if (probe >= line.text.size() || line.text[probe] != '=')
        continue;
      ++probe;
      SkipSpaces(line.text, probe);
      if (line.text.compare(
              probe, std::char_traits<char>::length("创建"),
              "创建") != 0)
        continue;
      probe += std::char_traits<char>::length("创建");
      if (!ParseIdentRun(line.text, probe, &kind)) continue;
    }
    if (!IsKnownKind(kind) || IsLayoutKind(kind)) continue;
    Node node;
    node.id = name;
    node.kind = kind;
    node.manual = true;
    manual.push_back(std::move(node));
  }
  if (manual.empty()) return manual;

  // Pass 2: parent links `父.添加组件(名)` / bare `添加组件(名)`
  // (window receiver: the root layout) and property writes
  // `名.属性 = 值`, in source order so the last write wins.
  const std::string kAdd = "添加组件";
  for (const Line& line : lines) {
    const std::size_t add = line.text.find(kAdd);
    if (add != std::string::npos) {
      std::size_t i = add + kAdd.size();
      SkipSpaces(line.text, i);
      if (i < line.text.size() && line.text[i] == '(') {
        ++i;
        std::string child;
        if (ParseIdentRun(line.text, i, &child)) {
          if (Node* node = find_manual(child)) {
            std::string parent;
            if (add > 0 && line.text[add - 1] == '.') {
              std::size_t j = add - 1;
              while (j > 0 &&
                     IsIdentByte(
                         static_cast<unsigned char>(line.text[j - 1])))
                --j;
              parent = line.text.substr(j, add - 1 - j);
            } else if (add == 0) {
              parent = root_id;
            }
            if (!parent.empty() &&
                (declared_kinds.count(parent) || find_manual(parent)))
              node->parent_id = parent;
          }
        }
      }
      continue;
    }
    std::size_t i = 0;
    std::string name, prop;
    if (!ParseIdentRun(line.text, i, &name)) continue;
    Node* node = find_manual(name);
    if (!node) continue;
    SkipSpaces(line.text, i);
    if (i >= line.text.size() || line.text[i] != '.') continue;
    ++i;
    if (!ParseIdentRun(line.text, i, &prop)) continue;
    SkipSpaces(line.text, i);
    if (i >= line.text.size() || line.text[i] != '=' ||
        (i + 1 < line.text.size() && line.text[i + 1] == '='))
      continue;
    std::string raw = Trim(line.text.substr(i + 1));
    if (!raw.empty() && raw.back() == ';') raw.pop_back();
    std::string parent_kind;
    if (const auto it = declared_kinds.find(node->parent_id);
        it != declared_kinds.end())
      parent_kind = it->second;
    std::optional<PropSchema> schema =
        FindProp(node->kind, prop, false, parent_kind);
    bool parent_channel = false;
    if (!schema) {
      schema = FindProp(node->kind, prop, true, parent_kind);
      parent_channel = schema.has_value();
    }
    if (!schema) continue;
    bool replaced = false;
    for (PropEntry& entry : node->props) {
      if (entry.name == prop &&
          entry.parent_channel == parent_channel) {
        entry.value = ParseValue(raw);
        replaced = true;
        break;
      }
    }
    if (!replaced)
      node->props.push_back(
          {prop, ParseValue(raw), parent_channel, false});
  }
  return manual;
}

}  // namespace

Document Document::Parse(
    const std::string& source,
    const std::vector<std::string>& active_registries,
    const std::vector<std::string>& plugin_registries) {
  Document doc;
  doc.active_registries_ = active_registries;
  doc.plugin_registries_ = plugin_registries;
  doc.source_ = source;
  doc.fingerprint_ = Fingerprint(source);
  const std::vector<ClassSpan> classes = FindClasses(source);
  if (classes.empty()) {
    doc.diagnostics_.push_back({"", "文件中没有找到类，无法打开布局设计器",
                                true});
    return doc;
  }
  // Window class: the one holding a 根布局 declaration, else the
  // first holding any @组件配置, else the first inheriting 窗口,
  // else the first class.
  const ClassSpan* chosen = nullptr;
  std::vector<DeclSpan> chosen_decls;
  for (const ClassSpan& cls : classes) {
    std::vector<DeclSpan> decls =
        FindDecls(source, cls.body_begin, cls.body_end);
    bool has_root = false;
    for (const DeclSpan& d : decls)
      if (Contains(d.args, "根布局")) has_root = true;
    if (has_root) {
      chosen = &cls;
      chosen_decls = std::move(decls);
      break;
    }
    if (!decls.empty() && !chosen) {
      chosen = &cls;
      chosen_decls = std::move(decls);
    }
  }
  if (!chosen) {
    for (const ClassSpan& cls : classes)
      if (cls.base == "窗口") {
        chosen = &cls;
        break;
      }
  }
  if (!chosen) chosen = &classes.front();
  doc.ok_ = true;
  doc.class_name_ = chosen->name;
  if (chosen_decls.empty())
    chosen_decls = FindDecls(source, chosen->body_begin, chosen->body_end);
  if (chosen_decls.empty()) {
    doc.region_begin_ = doc.region_end_ = chosen->body_begin;
  } else {
    doc.region_begin_ = chosen_decls.front().begin;
    doc.region_end_ = chosen_decls.back().end;
  }
  std::size_t prev_end = doc.region_begin_;
  std::set<std::string> seen_ids;
  for (const DeclSpan& decl : chosen_decls) {
    Node node = NodeFromDecl(source, decl, &doc.diagnostics_);
    node.prefix_gap = source.substr(prev_end, decl.begin - prev_end);
    prev_end = decl.end;
    if (!node.id.empty() && !seen_ids.insert(node.id).second) {
      node.parse_error = true;
      doc.diagnostics_.push_back(
          {node.id, "变量名重复：" + node.id + "，后者已只读保留", true});
    }
    doc.nodes_.push_back(std::move(node));
  }
  // Manual leaf projection (read-only; see FindManualLeaves).
  {
    std::map<std::string, std::string> declared_kinds;
    std::string root_id;
    for (const Node& node : doc.nodes_) {
      declared_kinds[node.id] = node.kind;
      if (node.parent_id.empty() && root_id.empty())
        root_id = node.id;
    }
    for (Node& node : FindManualLeaves(source, chosen->body_begin,
                                       chosen->body_end, chosen_decls,
                                       declared_kinds, root_id))
      doc.nodes_.push_back(std::move(node));
  }
  // Adopt metadata registries from node kinds when the host did
  // not pass them (hand-written HUI source, no reference scan).
  if (doc.active_registries_.empty()) {
    for (const Node& node : doc.nodes_) {
      const std::string lib = RegistryOfKind(node.kind);
      if (!lib.empty() && !IsPluginComponentSource(lib) &&
          std::find(doc.active_registries_.begin(),
                    doc.active_registries_.end(), lib) ==
              doc.active_registries_.end())
        doc.active_registries_.push_back(lib);
    }
  }
  if (doc.plugin_registries_.empty()) {
    for (const Node& node : doc.nodes_) {
      const std::string lib = RegistryOfKind(node.kind);
      if (IsPluginComponentSource(lib) &&
          std::find(doc.plugin_registries_.begin(),
                    doc.plugin_registries_.end(), lib) ==
              doc.plugin_registries_.end())
        doc.plugin_registries_.push_back(lib);
    }
  }
  // Normalize metadata props: parent-channel （权重/槽位） and
  // special keys （标识） are written bare in the table.
  for (Node& node : doc.nodes_) {
    if (!IsMetadataKind(node.kind)) continue;
    for (PropEntry& prop : node.props) {
      if (const std::optional<PropSchema> schema =
              FindProp(node.kind, prop.name, true, "")) {
        prop.parent_channel = schema->parent_channel;
        prop.special = schema->special;
      } else if (const std::optional<PropSchema> schema =
                     FindProp(node.kind, prop.name, false, "")) {
        prop.parent_channel = schema->parent_channel;
        prop.special = schema->special;
      }
    }
  }
  // Mark schema-unknown properties (preserved, read-only).
  for (Node& node : doc.nodes_) {
    const Node* parent = doc.FindNode(node.parent_id);
    for (PropEntry& prop : node.props) {
      const std::optional<PropSchema> schema = FindProp(
          node.kind, prop.name, prop.parent_channel,
          parent ? parent->kind : "");
      prop.unknown = !schema.has_value();
    }
  }
  for (const Diagnostic& d : doc.Validate())
    if (d.error) doc.diagnostics_.push_back(d);
  return doc;
}

const Node* Document::FindNode(const std::string& id) const {
  for (const Node& node : nodes_)
    if (node.id == id) return &node;
  return nullptr;
}

Node* Document::FindNodeMut(const std::string& id) {
  for (Node& node : nodes_)
    if (node.id == id) return &node;
  return nullptr;
}

std::vector<const Node*> Document::ChildrenOf(
    const std::string& parent_id) const {
  std::vector<const Node*> out;
  for (const Node& node : nodes_)
    if (node.parent_id == parent_id) out.push_back(&node);
  return out;
}

const Node* Document::Root() const {
  for (const Node& node : nodes_)
    if (!node.manual && node.parent_id.empty()) return &node;
  return nullptr;
}

bool Document::dirty() const {
  // Model-vs-source comparison, not per-node flags: deleting a
  // node leaves the survivors clean yet the model differs (P4b
  // save/exit prompts depend on this).  An unmodified document
  // emits byte-identical to its source (P4a round-trip), so this
  // is exact.
  return ok_ && Emit() != source_;
}

// ------------------------------------------------------------ operations

void Document::PushUndo() {
  undo_.push_back({nodes_});
  if (undo_.size() > 100) undo_.erase(undo_.begin());
  redo_.clear();
}

bool Document::Undo() {
  if (undo_.empty()) return false;
  redo_.push_back({nodes_});
  nodes_ = undo_.back().nodes;
  undo_.pop_back();
  return true;
}

bool Document::Redo() {
  if (redo_.empty()) return false;
  undo_.push_back({nodes_});
  nodes_ = redo_.back().nodes;
  redo_.pop_back();
  return true;
}

void Document::ReorderByTree() {
  // Declaration order = depth-first tree order (parent before
  // children, siblings in current relative order).  Orphans (parent
  // missing) keep their relative order at the end.
  std::vector<Node> ordered;
  std::set<std::string> placed;
  std::function<void(const std::string&)> visit =
      [&](const std::string& parent_id) {
        for (const Node& node : nodes_) {
          if (node.parent_id != parent_id) continue;
          if (!placed.insert(node.id).second) continue;
          ordered.push_back(node);
          visit(node.id);
        }
      };
  visit("");
  for (const Node& node : nodes_)
    if (placed.insert(node.id).second) ordered.push_back(node);
  nodes_ = std::move(ordered);
}


std::string Document::KindGateError(const std::string& kind) const {
  const std::string lib = RegistryOfKind(kind);
  if (IsPluginComponentSource(lib)) {
    if (std::find(plugin_registries_.begin(), plugin_registries_.end(),
                  lib) == plugin_registries_.end())
      return "组件来自未启用的组件插件，不能添加：" + kind;
    return "";
  }
  if (metadata_mode()) {
    if (lib.empty() ||
        std::find(active_registries_.begin(), active_registries_.end(),
                  lib) == active_registries_.end())
      return "组件不属于当前 UI 库，不能混加：" + kind;
  } else if (!lib.empty()) {
    return "组件属于元数据 UI 库，当前工程未引用：" + kind;
  }
  return "";
}

std::vector<ComponentInfo> Document::Palette() const {
  std::vector<ComponentInfo> out =
      metadata_mode() ? MetadataComponents(active_registries_)
                      : DesignerComponents();
  for (const ComponentInfo& info : MetadataComponents(plugin_registries_))
    out.push_back(info);
  // Categories contiguous, first-seen order (plugin categories
  // merge into an existing group of the same name).
  std::vector<std::string> categories;
  for (const ComponentInfo& info : out)
    if (std::find(categories.begin(), categories.end(), info.category) ==
        categories.end())
      categories.push_back(info.category);
  std::stable_sort(out.begin(), out.end(),
                   [&categories](const ComponentInfo& a,
                                 const ComponentInfo& b) {
                     const auto rank = [&categories](
                                           const std::string& c) {
                       return std::find(categories.begin(),
                                        categories.end(), c) -
                              categories.begin();
                     };
                     return rank(a.category) < rank(b.category);
                   });
  return out;
}

std::string Document::AddNode(const std::string& kind,
                              const std::string& parent_id,
                              std::string* error) {
  auto fail = [&](const std::string& message) {
    if (error) *error = message;
    return std::string();
  };
  if (!ok_) return fail("文档未打开");
  if (const std::string gate = KindGateError(kind); !gate.empty())
    return fail(gate);
  if (parent_id.empty()) {
    if (Root()) return fail("已有根布局，不能再添加根布局");
    if (!IsLayoutKind(kind))
      return fail("根布局必须是布局组件：" + kind);
  } else {
    const Node* parent = FindNode(parent_id);
    if (!parent) return fail("父布局不存在：" + parent_id);
    if (!IsLayoutKind(parent->kind) && IsKnownKind(parent->kind))
      return fail("父组件不是布局，不能加入子组件：" + parent_id);
    if (parent->kind == "滚动布局" || parent->kind == "横向滚动布局") {
      if (!ChildrenOf(parent_id).empty())
        return fail("滚动布局只能有一个子组件");
    }
    if (parent->kind == "自适应布局" && IsLayoutKind(kind))
      return fail("自适应布局中不能加入布局组件");
  }
  if (kind == "侧滑布局" && !parent_id.empty())
    return fail("侧滑布局只能作根布局");
  PushUndo();
  Node node;
  node.kind = kind;
  node.parent_id = parent_id;
  node.dirty = true;
  for (int i = 1;; ++i) {
    node.id = kind + std::to_string(i);
    if (!FindNode(node.id)) break;
  }
  node.prefix_gap = nodes_.empty() ? "" : "\n";
  nodes_.push_back(node);
  ReorderByTree();
  return node.id;
}

bool Document::RemoveNode(const std::string& id, std::string* error) {
  const Node* target = FindNode(id);
  if (!target) {
    if (error) *error = "组件不存在：" + id;
    return false;
  }
  if (target->manual) {
    if (error)
      *error = "代码中手动创建的组件只读显示，请回代码删除：" + id;
    return false;
  }
  std::set<std::string> remove{id};
  bool grew = true;
  while (grew) {
    grew = false;
    for (const Node& node : nodes_)
      if (remove.count(node.parent_id) && remove.insert(node.id).second)
        grew = true;
  }
  for (const Node& node : nodes_) {
    if (node.manual && remove.count(node.id)) {
      if (error)
        *error = "该布局下有代码手动创建的组件，先回代码移除：" +
                 node.id;
      return false;
    }
  }
  PushUndo();
  nodes_.erase(std::remove_if(nodes_.begin(), nodes_.end(),
                              [&](const Node& n) {
                                return remove.count(n.id) > 0;
                              }),
               nodes_.end());
  return true;
}

bool Document::MoveNode(const std::string& id,
                        const std::string& new_parent_id, int index,
                        std::string* error) {
  auto fail = [&](const std::string& message) {
    if (error) *error = message;
    return false;
  };
  Node* node = FindNodeMut(id);
  if (!node) return fail("组件不存在：" + id);
  if (node->manual)
    return fail("代码中手动创建的组件只读显示，请回代码移动：" + id);
  if (new_parent_id == id) return fail("不能把组件移到自己下面");
  // Reject moving into own descendant.
  std::string cursor = new_parent_id;
  std::set<std::string> seen;
  while (!cursor.empty() && seen.insert(cursor).second) {
    if (cursor == id) return fail("不能把组件移到自己的子组件下面");
    const Node* parent = FindNode(cursor);
    cursor = parent ? parent->parent_id : "";
  }
  if (!new_parent_id.empty()) {
    const Node* parent = FindNode(new_parent_id);
    if (!parent) return fail("父布局不存在：" + new_parent_id);
    if (!IsLayoutKind(parent->kind) && IsKnownKind(parent->kind))
      return fail("父组件不是布局，不能加入子组件：" + new_parent_id);
    if ((parent->kind == "滚动布局" || parent->kind == "横向滚动布局") &&
        node->parent_id != new_parent_id &&
        !ChildrenOf(new_parent_id).empty())
      return fail("滚动布局只能有一个子组件");
    if (parent->kind == "自适应布局" && IsLayoutKind(node->kind))
      return fail("自适应布局中不能加入布局组件");
  } else if (const Node* root = Root(); root && root->id != id) {
    return fail("已有根布局");
  }
  PushUndo();
  Node moved = *node;
  moved.parent_id = new_parent_id;
  moved.dirty = true;
  nodes_.erase(std::remove_if(nodes_.begin(), nodes_.end(),
                              [&](const Node& n) { return n.id == id; }),
               nodes_.end());
  // Insert at the requested sibling position.
  std::vector<std::string> siblings;
  for (const Node& n : nodes_)
    if (n.parent_id == new_parent_id) siblings.push_back(n.id);
  std::size_t insert_at = nodes_.size();
  if (index >= 0 && static_cast<std::size_t>(index) < siblings.size()) {
    const std::string& before = siblings[static_cast<std::size_t>(index)];
    for (std::size_t i = 0; i < nodes_.size(); ++i)
      if (nodes_[i].id == before) insert_at = i;
  } else if (!siblings.empty()) {
    for (std::size_t i = 0; i < nodes_.size(); ++i)
      if (nodes_[i].id == siblings.back()) insert_at = i + 1;
  }
  nodes_.insert(nodes_.begin() + static_cast<std::ptrdiff_t>(insert_at),
                moved);
  ReorderByTree();
  return true;
}

bool Document::RenameNode(const std::string& id,
                          const std::string& new_id, std::string* error) {
  auto fail = [&](const std::string& message) {
    if (error) *error = message;
    return false;
  };
  const Node* target = FindNode(id);
  if (!target) return fail("组件不存在：" + id);
  if (target->manual)
    return fail("代码中手动创建的组件只读显示，请回代码改名：" + id);
  if (new_id.empty()) return fail("变量名不能为空");
  for (unsigned char c : new_id)
    if (!IsIdentByte(c)) return fail("变量名不合法：" + new_id);
  if (new_id != id && FindNode(new_id))
    return fail("变量名已存在：" + new_id);
  if (new_id == id) return true;
  PushUndo();
  for (Node& node : nodes_) {
    if (node.id == id) {
      node.id = new_id;
      node.dirty = true;
    }
    if (node.parent_id == id) {
      node.parent_id = new_id;
      if (!node.manual) node.dirty = true;
    }
  }
  return true;
}

std::size_t Document::CountOutsideReferences(const std::string& id) const {
  const std::string outside = source_.substr(0, region_begin_) +
                              source_.substr(region_end_);
  std::size_t count = 0, pos = 0;
  while ((pos = outside.find(id, pos)) != std::string::npos) {
    const bool left_ok =
        pos == 0 ||
        !IsIdentByte(static_cast<unsigned char>(outside[pos - 1]));
    const std::size_t after = pos + id.size();
    const bool right_ok =
        after >= outside.size() ||
        !IsIdentByte(static_cast<unsigned char>(outside[after]));
    if (left_ok && right_ok) ++count;
    pos = after;
  }
  return count;
}

bool Document::SetProp(const std::string& id, const std::string& name,
                       const Value& value, bool parent_channel,
                       std::string* error) {
  auto fail = [&](const std::string& message) {
    if (error) *error = message;
    return false;
  };
  Node* node = FindNodeMut(id);
  if (!node) return fail("组件不存在：" + id);
  if (node->manual)
    return fail("代码中手动创建的组件只读显示，请回代码改属性：" + id);
  if (node->parse_error) return fail("该声明无法解析，只读保留");
  const Node* parent = FindNode(node->parent_id);
  if (!FindProp(node->kind, name, parent_channel,
                parent ? parent->kind : ""))
    return fail("属性不在组件 schema 中：" + name);
  PushUndo();
  for (PropEntry& prop : node->props) {
    if (prop.name == name && prop.parent_channel == parent_channel) {
      prop.value = value;
      prop.unknown = false;
      node->dirty = true;
      return true;
    }
  }
  node->props.push_back({name, value, parent_channel, false});
  node->dirty = true;
  return true;
}

bool Document::RemoveProp(const std::string& id, const std::string& name,
                          bool parent_channel, std::string* error) {
  Node* node = FindNodeMut(id);
  if (!node) {
    if (error) *error = "组件不存在：" + id;
    return false;
  }
  if (node->manual) {
    if (error)
      *error = "代码中手动创建的组件只读显示，请回代码改属性：" + id;
    return false;
  }
  for (const PropEntry& prop : node->props) {
    if (prop.name == name && prop.parent_channel == parent_channel &&
        prop.unknown) {
      if (error) *error = "未知属性只读保留，不能删除：" + name;
      return false;
    }
  }
  PushUndo();
  const std::size_t before = node->props.size();
  node->props.erase(
      std::remove_if(node->props.begin(), node->props.end(),
                     [&](const PropEntry& p) {
                       return p.name == name &&
                              p.parent_channel == parent_channel;
                     }),
      node->props.end());
  if (node->props.size() != before) node->dirty = true;
  return true;
}

bool Document::ApplyPropWrites(const std::string& id,
                               const std::vector<PropWrite>& writes,
                               const std::vector<PropRemoval>& removals,
                               std::string* error) {
  auto fail = [&](const std::string& message) {
    if (error) *error = message;
    return false;
  };
  Node* node = FindNodeMut(id);
  if (!node) return fail("组件不存在：" + id);
  if (node->manual)
    return fail("代码中手动创建的组件只读显示，请回代码改属性：" + id);
  if (node->parse_error) return fail("该声明无法解析，只读保留");
  if (writes.empty() && removals.empty()) return true;
  const Node* parent = FindNode(node->parent_id);
  for (const PropWrite& write : writes) {
    if (!FindProp(node->kind, write.name, write.parent_channel,
                  parent ? parent->kind : ""))
      return fail("属性不在组件 schema 中：" + write.name);
  }
  for (const PropRemoval& removal : removals) {
    for (const PropEntry& prop : node->props) {
      if (prop.name == removal.name &&
          prop.parent_channel == removal.parent_channel && prop.unknown)
        return fail("未知属性只读保留，不能删除：" + removal.name);
    }
  }
  PushUndo();
  for (const PropRemoval& removal : removals) {
    node->props.erase(
        std::remove_if(node->props.begin(), node->props.end(),
                       [&](const PropEntry& p) {
                         return p.name == removal.name &&
                                p.parent_channel ==
                                    removal.parent_channel;
                       }),
        node->props.end());
  }
  for (const PropWrite& write : writes) {
    bool replaced = false;
    for (PropEntry& prop : node->props) {
      if (prop.name == write.name &&
          prop.parent_channel == write.parent_channel) {
        prop.value = write.value;
        prop.unknown = false;
        replaced = true;
        break;
      }
    }
    if (!replaced)
      node->props.push_back(
          {write.name, write.value, write.parent_channel, false});
  }
  node->dirty = true;
  return true;
}

Clipboard Document::CopySubtree(const std::string& id) const {
  Clipboard clip;
  if (!FindNode(id)) return clip;
  std::function<void(const std::string&)> visit =
      [&](const std::string& node_id) {
        const Node* node = FindNode(node_id);
        if (!node) return;
        Node copy = *node;
        copy.original_text.clear();
        copy.prefix_gap = "\n";
        copy.dirty = true;
        clip.nodes.push_back(std::move(copy));
        for (const Node* child : ChildrenOf(node_id)) visit(child->id);
      };
  visit(id);
  return clip;
}

std::string Document::PasteClipboard(const Clipboard& clip,
                                     const std::string& parent_id,
                                     int index, std::string* error) {
  auto fail = [&](const std::string& message) {
    if (error) *error = message;
    return std::string();
  };
  if (!ok_) return fail("文档未打开");
  if (clip.empty()) return fail("剪贴板为空");
  const Node& clip_root = clip.nodes.front();
  for (const Node& clip_node : clip.nodes) {
    if (const std::string gate = KindGateError(clip_node.kind);
        !gate.empty())
      return fail("剪贴板" + gate);
  }
  if (parent_id.empty()) {
    if (Root()) return fail("已有根布局，不能粘贴为根布局");
    if (!IsLayoutKind(clip_root.kind))
      return fail("根布局必须是布局组件：" + clip_root.kind);
  } else {
    const Node* parent = FindNode(parent_id);
    if (!parent) return fail("父布局不存在：" + parent_id);
    if (!IsLayoutKind(parent->kind) && IsKnownKind(parent->kind))
      return fail("父组件不是布局，不能加入子组件：" + parent_id);
    if ((parent->kind == "滚动布局" || parent->kind == "横向滚动布局") &&
        !ChildrenOf(parent_id).empty())
      return fail("滚动布局只能有一个子组件");
    if (parent->kind == "自适应布局" && IsLayoutKind(clip_root.kind))
      return fail("自适应布局中不能加入布局组件");
  }
  if (clip_root.kind == "侧滑布局" && !parent_id.empty())
    return fail("侧滑布局只能作根布局");
  PushUndo();
  // Fresh unique names, kind+N like AddNode; parent references
  // inside the clipboard remap through the same table.
  std::map<std::string, std::string> rename;
  std::set<std::string> taken;
  for (const Node& node : nodes_) taken.insert(node.id);
  for (const Node& node : clip.nodes) {
    std::string fresh;
    for (int i = 1;; ++i) {
      fresh = node.kind + std::to_string(i);
      if (!taken.count(fresh)) break;
    }
    taken.insert(fresh);
    rename[node.id] = fresh;
  }
  std::vector<Node> pasted;
  for (const Node& node : clip.nodes) {
    Node copy = node;
    copy.id = rename[node.id];
    const auto parent_it = rename.find(node.parent_id);
    copy.parent_id =
        parent_it != rename.end() ? parent_it->second : parent_id;
    copy.original_text.clear();
    copy.prefix_gap = "\n";
    copy.dirty = true;
    copy.manual = false;
    pasted.push_back(std::move(copy));
  }
  const std::string new_root = pasted.front().id;
  // Sibling position: place the pasted block in nodes_ order so
  // ReorderByTree (stable among siblings) lands it at index.
  std::vector<std::string> siblings;
  for (const Node& node : nodes_)
    if (node.parent_id == parent_id) siblings.push_back(node.id);
  std::size_t insert_at = nodes_.size();
  if (index >= 0 && static_cast<std::size_t>(index) < siblings.size()) {
    const std::string& before = siblings[static_cast<std::size_t>(index)];
    for (std::size_t i = 0; i < nodes_.size(); ++i)
      if (nodes_[i].id == before) insert_at = i;
  } else if (!siblings.empty()) {
    // Append after the last sibling's whole subtree: find the
    // last node belonging to that subtree in declaration order.
    std::set<std::string> subtree{siblings.back()};
    bool grew = true;
    while (grew) {
      grew = false;
      for (const Node& node : nodes_)
        if (subtree.count(node.parent_id) &&
            subtree.insert(node.id).second)
          grew = true;
    }
    for (std::size_t i = 0; i < nodes_.size(); ++i)
      if (subtree.count(nodes_[i].id)) insert_at = i + 1;
  }
  nodes_.insert(nodes_.begin() + static_cast<std::ptrdiff_t>(insert_at),
                pasted.begin(), pasted.end());
  ReorderByTree();
  return new_root;
}

std::string Document::DuplicateNode(const std::string& id,
                                    std::string* error) {
  const Node* node = FindNode(id);
  if (!node) {
    if (error) *error = "组件不存在：" + id;
    return {};
  }
  const std::string parent_id = node->parent_id;
  int index = -1;
  const std::vector<const Node*> siblings = ChildrenOf(parent_id);
  for (std::size_t i = 0; i < siblings.size(); ++i)
    if (siblings[i]->id == id) index = static_cast<int>(i) + 1;
  if (parent_id.empty()) {
    if (error) *error = "根布局不能复制一份（只能有一个根布局）";
    return {};
  }
  return PasteClipboard(CopySubtree(id), parent_id, index, error);
}

// -------------------------------------------------------------- emission

std::string Document::EmitNode(const Node& node) const {
  std::string table = "{";
  bool first = true;
  for (const PropEntry& prop : node.props) {
    if (!first) table += ", ";
    first = false;
    // Basic-library parent props carry $; metadata parent-channel
    // and special keys are bare in the table.
    if (prop.parent_channel && !IsMetadataKind(node.kind)) table += "$";
    table += prop.name + " = " + prop.value.Emit();
  }
  table += "}";
  const std::string marker = node.parent_id.empty()
                                 ? "根布局 = 真"
                                 : "父布局 = " + node.parent_id;
  // Metadata-library form is table-first, as in the HUI rope
  // README; basic and plugin-component form keeps marker-first
  // (original shape) even inside a metadata document.
  const bool table_first =
      IsMetadataKind(node.kind) && !IsPluginKind(node.kind);
  std::string out = "\t@组件配置(";
  out += table_first ? table + ", " + marker : marker + ", " + table;
  out += ")\n\t变量 " + node.id + ": " + node.kind;
  return out;
}

std::string Document::EmitRegion() const {
  std::string out;
  bool first = true;
  for (const Node& node : nodes_) {
    if (node.manual) continue;  // code-created: never emitted
    std::string gap = node.prefix_gap;
    if (first) {
      // Region starts at the first declaration; a gap left over
      // from a deleted first node must not lead with blank lines.
      const std::size_t pos = gap.find_first_not_of("\n\r");
      gap = pos == std::string::npos ? "" : gap.substr(pos);
      first = false;
    }
    if (gap.empty() && !out.empty()) gap = "\n";
    out += gap;
    out += (!node.dirty && !node.original_text.empty())
               ? node.original_text
               : EmitNode(node);
  }
  return out;
}

std::string Document::Emit() const {
  if (!ok_) return source_;
  std::string region = EmitRegion();
  if (region_begin_ == region_end_ && !region.empty())
    region += "\n";  // fresh region inserted after the class header
  return source_.substr(0, region_begin_) + region +
         source_.substr(region_end_);
}

bool ModelsEqual(const Document& a, const Document& b,
                 std::string* first_mismatch) {
  auto mismatch = [&](const std::string& message) {
    if (first_mismatch) *first_mismatch = message;
    return false;
  };
  if (a.nodes().size() != b.nodes().size())
    return mismatch("节点数不一致：" +
                    std::to_string(a.nodes().size()) + " vs " +
                    std::to_string(b.nodes().size()));
  for (std::size_t i = 0; i < a.nodes().size(); ++i) {
    const Node& x = a.nodes()[i];
    const Node& y = b.nodes()[i];
    if (x.id != y.id) return mismatch("节点顺序/名称不一致：" + x.id);
    if (x.kind != y.kind) return mismatch(x.id + " 类型不一致");
    if (x.parent_id != y.parent_id)
      return mismatch(x.id + " 父布局不一致");
    if (x.manual != y.manual)
      return mismatch(x.id + " 手动创建标记不一致");
    if (x.props.size() != y.props.size())
      return mismatch(x.id + " 属性数不一致");
    for (std::size_t j = 0; j < x.props.size(); ++j) {
      const PropEntry& p = x.props[j];
      const PropEntry& q = y.props[j];
      if (p.name != q.name || p.parent_channel != q.parent_channel)
        return mismatch(x.id + " 属性不一致：" + p.name);
      if (!(p.value == q.value))
        return mismatch(x.id + "." + p.name + " 属性值不一致");
    }
  }
  return true;
}

std::optional<std::string> Document::EmitVerified(
    std::string* error) const {
  const std::string emitted = Emit();
  const Document reparsed = Document::Parse(emitted, active_registries_, plugin_registries_);
  std::string mismatch;
  if (!reparsed.ok() || !ModelsEqual(*this, reparsed, &mismatch)) {
    if (error)
      *error = "发射后重解析与模型不一致，已拒绝保存：" +
               (mismatch.empty() ? std::string("无法重新解析") : mismatch);
    return std::nullopt;
  }
  return emitted;
}

bool Document::HasExternalChange(
    const std::string& current_file_text) const {
  return Fingerprint(current_file_text) != fingerprint_;
}

std::vector<Diagnostic> Document::Validate() const {
  std::vector<Diagnostic> out;
  int roots = 0;
  for (const Node& node : nodes_) {
    if (node.manual && node.parent_id.empty()) continue;
    if (node.parent_id.empty()) {
      ++roots;
      if (IsKnownKind(node.kind) && !IsLayoutKind(node.kind))
        out.push_back({node.id, "根布局不是布局组件：" + node.kind, true});
    } else if (!FindNode(node.parent_id)) {
      out.push_back(
          {node.id, "父布局不存在：" + node.parent_id, true});
    }
    if (node.kind == "侧滑布局" && !node.parent_id.empty())
      out.push_back({node.id, "侧滑布局只能作根布局", true});
    const std::vector<const Node*> children = ChildrenOf(node.id);
    if ((node.kind == "滚动布局" || node.kind == "横向滚动布局") &&
        children.size() > 1)
      out.push_back({node.id, "滚动布局只能有一个子组件", true});
    if (node.kind == "自适应布局")
      for (const Node* child : children)
        if (IsLayoutKind(child->kind))
          out.push_back({child->id,
                         "自适应布局中不能加入布局组件", true});
    if (node.kind == "分页布局" && children.size() > 1)
      out.push_back({node.id,
                     "分页布局子组件顺序调整须用代码编辑方式", false});
    if (!IsKnownKind(node.kind) && !node.parse_error)
      out.push_back({node.id, "未知组件（占位显示）：" + node.kind,
                     false});
  }
  const bool any_declared =
      std::any_of(nodes_.begin(), nodes_.end(),
                  [](const Node& n) { return !n.manual; });
  if (any_declared && roots == 0)
    out.push_back({"", "没有根布局", true});
  if (roots > 1) out.push_back({"", "有多个根布局", true});
  // Parent cycles.
  for (const Node& node : nodes_) {
    std::set<std::string> seen;
    std::string cursor = node.id;
    while (!cursor.empty()) {
      if (!seen.insert(cursor).second) {
        out.push_back({node.id, "父布局成环", true});
        break;
      }
      const Node* current = FindNode(cursor);
      cursor = current ? current->parent_id : "";
    }
  }
  return out;
}

// ------------------------------------------------------------ event stub

EventStubResult MakeEventStub(const std::string& source,
                              const std::string& class_name,
                              const std::string& var_name,
                              const std::string& kind,
                              const std::string& event_name) {
  EventStubResult result;
  const std::optional<EventSchema> schema = FindEvent(kind, event_name);
  if (!schema) {
    result.error = kind + " 没有事件：" + event_name;
    return result;
  }
  const std::vector<ClassSpan> classes = FindClasses(source);
  const ClassSpan* cls = nullptr;
  for (const ClassSpan& c : classes)
    if (c.name == class_name) cls = &c;
  if (!cls) {
    result.error = "类不存在：" + class_name;
    return result;
  }
  // Existing handler?  事件 <var>:<event>( at a line start in class.
  const std::string body =
      source.substr(cls->body_begin, cls->body_end - cls->body_begin);
  std::size_t pos = 0;
  while (pos < body.size()) {
    const std::size_t skipped = SkipNoise(body, pos);
    if (skipped != pos) {
      pos = skipped;
      continue;
    }
    const std::size_t eol = body.find('\n', pos);
    const std::size_t line_end =
        eol == std::string::npos ? body.size() : eol;
    const std::string line = Trim(body.substr(pos, line_end - pos));
    if (StartsWith(line, "事件")) {
      std::string rest = Trim(line.substr(
          std::char_traits<char>::length("事件")));
      // Accept "变量:事件(" and "变量 : 事件 (".
      std::string compact;
      for (char c : rest)
        if (c != ' ' && c != '\t') compact += c;
      const std::string want_a = var_name + ":" + event_name + "(";
      const std::string want_b = var_name + "：" + event_name + "(";
      if (StartsWith(compact, want_a.c_str()) ||
          StartsWith(compact, want_b.c_str())) {
        result.ok = true;
        result.already_exists = true;
        result.insert_pos = cls->body_begin + pos;
        return result;
      }
    }
    pos = line_end + 1;
  }
  std::string stub = "\t事件 " + var_name + ":" + event_name + "(" +
                     schema->params + ")";
  if (!schema->return_type.empty()) stub += ": " + schema->return_type;
  stub += "\n";
  if (schema->return_type == "逻辑型") stub += "\t\t返回 假\n";
  if (schema->return_type == "整数" || schema->return_type == "长整数" ||
      schema->return_type == "小数")
    stub += "\t\t返回 0\n";
  stub += "\t结束 事件\n";
  result.ok = true;
  result.insert_pos = cls->body_end;
  result.stub_text = stub;
  return result;
}

std::pair<std::string, int> RewriteEventHeaders(
    const std::string& source, const std::string& old_var,
    const std::string& new_var) {
  if (old_var.empty() || old_var == new_var) return {source, 0};
  std::string out;
  int changed = 0;
  std::size_t pos = 0;
  const std::string keyword = "事件";
  while (pos < source.size()) {
    const std::size_t eol = source.find('\n', pos);
    const std::size_t line_end =
        eol == std::string::npos ? source.size() : eol;
    std::string line = source.substr(pos, line_end - pos);
    // Match: indent? 事件 spaces? old_var spaces? (':' | '：')
    std::size_t i = 0;
    while (i < line.size() && (line[i] == ' ' || line[i] == '\t')) ++i;
    if (line.compare(i, keyword.size(), keyword) == 0) {
      std::size_t j = i + keyword.size();
      while (j < line.size() && (line[j] == ' ' || line[j] == '\t')) ++j;
      if (line.compare(j, old_var.size(), old_var) == 0) {
        std::size_t k = j + old_var.size();
        while (k < line.size() && (line[k] == ' ' || line[k] == '\t'))
          ++k;
        const bool colon =
            k < line.size() &&
            (line[k] == ':' ||
             line.compare(k, 3, "：") == 0);
        if (colon) {
          line.replace(j, old_var.size(), new_var);
          ++changed;
        }
      }
    }
    out += line;
    if (eol == std::string::npos) break;
    out += '\n';
    pos = eol + 1;
  }
  return {out, changed};
}

// --------------------------------------------------------------- measure

const MeasuredNode* MeasureResult::Find(const std::string& id) const {
  for (const MeasuredNode& node : nodes)
    if (node.id == id) return &node;
  return nullptr;
}

namespace {

struct Edges {
  double left = 0, top = 0, right = 0, bottom = 0;
};

double PropDp(const Node& node, const char* name, bool parent_channel,
              double fallback) {
  const std::optional<Value> v = node.Get(name, parent_channel);
  if (!v) return fallback;
  const std::optional<double> dp = v->AsDp();
  return dp ? *dp : fallback;
}

Edges MarginsOf(const Node& node) {
  Edges e;
  const double all = PropDp(node, "外边距", true,
                            PropDp(node, "外边距", false, 0));
  e.left = PropDp(node, "左外边距", true, PropDp(node, "左外边距", false, all));
  e.top = PropDp(node, "上外边距", true, PropDp(node, "上外边距", false, all));
  e.right = PropDp(node, "右外边距", true, PropDp(node, "右外边距", false, all));
  e.bottom = PropDp(node, "下外边距", true, PropDp(node, "下外边距", false, all));
  return e;
}

Edges PaddingOf(const Node& node) {
  Edges e;
  const double all = PropDp(node, "内边距", false, 0);
  e.left = PropDp(node, "左内边距", false, all);
  e.top = PropDp(node, "上内边距", false, all);
  e.right = PropDp(node, "右内边距", false, all);
  e.bottom = PropDp(node, "下内边距", false, all);
  return e;
}

// Estimated text extent: CJK/fullwidth ~1em, ASCII ~0.5em.
double TextWidth(const std::string& text, double font_dp) {
  double w = 0;
  for (std::size_t i = 0; i < text.size();) {
    const unsigned char c = static_cast<unsigned char>(text[i]);
    if (c < 0x80) {
      w += font_dp * 0.58;
      i += 1;
    } else if (c >= 0xF0) {
      w += font_dp;
      i += 4;
    } else if (c >= 0xE0) {
      w += font_dp;
      i += 3;
    } else {
      w += font_dp * 0.5;
      i += 2;
    }
  }
  return w;
}

std::string ContentText(const Node& node) {
  for (const char* name : {"内容", "文本", "提示文本", "标题", "标签"}) {
    const std::optional<Value> v = node.Get(name);
    if (v && v->kind == ValueKind::Text && !v->text.empty())
      return v->text;
  }
  return "";
}

// Effective numeric property: declared value, else the metadata
// schema default (a new UI library's own defaults drive the
// preview, no host-side per-component table).
double EffDp(const Node& node, const char* name, double fallback) {
  const double declared = PropDp(node, name, false, -1e9);
  if (declared > -1e8) return declared;
  for (const PropSchema& prop : PropsFor(node.kind))
    if (prop.name == name && prop.default_value)
      if (const std::optional<double> dp = prop.default_value->AsDp())
        return *dp;
  return fallback;
}

bool HasTextProp(const Node& node, const char* name) {
  const std::optional<Value> v = node.Get(name);
  return v && v->kind == ValueKind::Text && !v->text.empty();
}

// Wrap-content size of a leaf (or placeholder) kind, dp.
// Approximations for preview only, shaped like the real runtime:
// text wraps at the offered width (height grows by lines), an
// input with a label stacks label over field, buttons are
// capsules.  offered_w bounds the wrap estimate.
std::pair<double, double> LeafIntrinsic(const Node& node,
                                        double offered_w = 1e9) {
  const std::string& kind = node.kind;
  double font = PropDp(node, "字体大小", false, 0);
  if (font <= 0) font = EffDp(node, "字号", 14);
  if (font <= 0) font = 14;
  const std::string text = ContentText(node);
  const double text_w = TextWidth(text, font);
  if (kind == "文本框") {
    const double cap = std::max(48.0, offered_w);
    const double w = std::min(std::max(56.0, text_w + 8), cap);
    const double lines =
        text_w <= 0 ? 1 : std::ceil(text_w / std::max(24.0, w - 8));
    return {w, std::max(36.0, lines * font * 1.45 + 8)};
  }
  if (kind == "按钮")
    return {std::max(88.0, text_w + 32), 48};
  if (kind == "编辑框")
    return {std::max(120.0, text_w + 24), 56};
  if (kind == "图片框" || kind == "圆形图片框") return {96, 96};
  if (kind == "多选框" || kind == "单选框" || kind == "开关")
    return {std::max(64.0, text_w + 56), 40};
  if (kind == "下拉列表框") return {160, 48};
  if (kind == "拖动条" || kind == "评分条") return {160, 40};
  if (kind == "进度条") return {160, 12};
  if (kind == "圆形进度条" || kind == "进度圈") return {48, 48};
  if (kind == "浏览框") return {240, 240};
  if (KindInherits(kind, "适配器组件")) return {200, 160};
  if (IsLayoutKind(kind)) return {120, 80};
  if (IsMetadataKind(kind)) {
    const std::string group = LookupComponent(kind).category;
    if (group == "按钮")
      return {std::max(88.0, text_w + 48), 48};
    if (group == "输入") {
      // Label over field when a 标签 is declared (HUI 输入框
      // form); field alone otherwise.
      const double label_h = HasTextProp(node, "标签") ? 24 : 0;
      return {std::max(220.0, text_w + 32), 56 + label_h};
    }
    if (group == "选择") return {std::max(96.0, text_w + 64), 40};
    if (group == "导航") return {std::max(160.0, text_w + 32), 56};
    if (group == "展示" || group == "呈现") {
      // Left-aligned wrapping text: width is the text extent
      // capped at the offered width, height counts wrapped
      // lines at ~1.45em line height (runtime paragraph).
      const double cap = std::max(48.0, offered_w);
      const double w =
          std::min(std::max(24.0, text_w * 1.12 + 4), cap);
      const double lines =
          text_w <= 0 ? 1 : std::ceil(text_w / std::max(24.0, w));
      return {w, std::max(font * 1.45, lines * font * 1.45)};
    }
    if (group == "滚动") return {240, 200};
    return {std::max(96.0, text_w + 16), 48};
  }
  return {96, 64};  // placeholder
}

struct Measurer {
  const Document& doc;
  std::map<std::string, Rect> rects;
  std::vector<Diagnostic> diagnostics;

  explicit Measurer(const Document& d) : doc(d) {}

  // Resolve a declared 宽度/高度 against the space the parent
  // offers.  -1 fill, -2/absent wrap (intrinsic), positive dp,
  // "N%" of offered.  Returns the size before margins.
  double Resolve(const Node& node, bool width, double offered,
                 double intrinsic) {
    const std::optional<Value> v = node.Get(width ? "宽度" : "高度");
    if (!v && IsMetadataKind(node.kind)) {
      // P1 bbox fix (§3④): a metadata component's schema default
      // 宽度/高度 is its design size (drawn 云朵按钮 160x72);
      // without this a fresh node fell to the generic intrinsic
      // (96x48) and the scene fit shrank it to ~37x11dp.
      const double schema = EffDp(node, width ? "宽度" : "高度", -2);
      if (schema > 0) return schema;
      if (schema == -1) return offered;
      return std::min(intrinsic, offered);
    }
    if (!v) {
      // Basic-library children default to full cross-axis width
      // in the carrier (built evidence: button/edit/switch rows
      // span the layout); metadata components wrap.
      if (width && !IsMetadataKind(node.kind) &&
          (node.kind == "按钮" || node.kind == "编辑框" ||
           node.kind == "开关" || node.kind == "文本框" ||
           node.kind == "多选框" || node.kind == "单选框" ||
           node.kind == "下拉列表框"))
        return offered;
      return std::min(intrinsic, offered);
    }
    if (const std::optional<double> pct = v->AsPercent())
      return offered * *pct;
    const std::optional<double> dp = v->AsDp();
    if (!dp) return std::min(intrinsic, offered);
    if (*dp == -1) return offered;
    if (*dp == -2) return std::min(intrinsic, offered);
    if (*dp < 0) return std::min(intrinsic, offered);
    return *dp;
  }

  std::string LayoutMode(const Node& node) {
    if (const MetaComponent* meta = FindMeta(node.kind)) {
      if (!meta->layout_mode.empty()) return meta->layout_mode;
      const std::string& k = node.kind;
      if (Contains(k, "纵向")) return "纵向";
      if (Contains(k, "横向")) return "横向";
      if (Contains(k, "滚动") || Contains(k, "下拉刷新")) return "滚动";
      if (Contains(k, "流式")) return "流式";
      if (Contains(k, "分栏")) return "分栏";
      return "堆叠";
    }
    return "";
  }
  bool IsLinearKind(const Node& node) {
    if (node.kind == "线性布局" || node.kind == "单选框布局")
      return true;
    const std::string mode = LayoutMode(node);
    return mode == "纵向" || mode == "横向";
  }

  // Content (wrap) size of a node given the space offered; used
  // for -2 sizing of containers.  Children measured recursively
  // with the offered space as their bound.
  std::pair<double, double> Intrinsic(const Node& node, double offered_w,
                                      double offered_h) {
    const std::vector<const Node*> children = doc.ChildrenOf(node.id);
    if (children.empty() || !IsLayoutKind(node.kind))
      return LeafIntrinsic(node, offered_w);
    const Edges pad = PaddingOf(node);
    const double inner_w = std::max(0.0, offered_w - pad.left - pad.right);
    const double inner_h = std::max(0.0, offered_h - pad.top - pad.bottom);
    double content_w = 0, content_h = 0;
    const bool vertical = IsVertical(node);
    const double gap = PropDp(node, "间距", false, 0);
    bool first_child = true;
    for (const Node* child : children) {
      const Edges m = MarginsOf(*child);
      const auto ci = Intrinsic(*child, inner_w, inner_h);
      const double cw = Resolve(*child, true, inner_w - m.left - m.right,
                                ci.first) + m.left + m.right;
      const double ch = Resolve(*child, false, inner_h - m.top - m.bottom,
                                ci.second) + m.top + m.bottom;
      if (IsLinearKind(node)) {
        const double add_gap = first_child ? 0 : gap;
        if (vertical) {
          content_w = std::max(content_w, cw);
          content_h += ch + add_gap;
        } else {
          content_w += cw + add_gap;
          content_h = std::max(content_h, ch);
        }
      } else {
        content_w = std::max(content_w, cw);
        content_h = std::max(content_h, ch);
      }
      first_child = false;
    }
    return {content_w + pad.left + pad.right,
            content_h + pad.top + pad.bottom};
  }

  bool IsVertical(const Node& node) {
    if (IsMetadataKind(node.kind)) return LayoutMode(node) == "纵向";
    const std::optional<Value> v = node.Get("纵向布局");
    // Android LinearLayout default is horizontal.
    return v && v->kind == ValueKind::Boolean && v->boolean;
  }

  // Gravity bits (Android): horizontal mask 0x07 (left 3, center 1,
  // right 5), vertical mask 0x70 (top 0x30, center 0x10, bottom
  // 0x50).  基本库 对齐方式 constants use the same values.
  double AlignOffset(double gravity, double container, double child,
                     bool horizontal) {
    const int g = static_cast<int>(gravity);
    const int bits = horizontal ? (g & 0x07) : (g & 0x70);
    const int center = horizontal ? 0x01 : 0x10;
    const int end = horizontal ? 0x05 : 0x50;
    if (bits == center) return std::max(0.0, (container - child) / 2);
    if (bits == end) return std::max(0.0, container - child);
    return 0;
  }

  void Place(const Node& node, Rect rect) {
    rects[node.id] = rect;
    const std::vector<const Node*> children = doc.ChildrenOf(node.id);
    if (children.empty()) return;
    const Edges pad = PaddingOf(node);
    const Rect inner{rect.x + pad.left, rect.y + pad.top,
                     std::max(0.0, rect.w - pad.left - pad.right),
                     std::max(0.0, rect.h - pad.top - pad.bottom)};
    if (IsLinearKind(node))
      PlaceLinear(node, children, inner);
    else if (LayoutMode(node) == "流式")
      PlaceFlow(node, children, inner);
    else if (LayoutMode(node) == "分栏")
      PlaceSplit(node, children, inner);
    else if (LayoutMode(node) == "滚动")
      PlaceScroll(node, children, inner);
    else if (node.kind == "相对布局")
      PlaceRelative(node, children, inner);
    else if (node.kind == "自适应布局")
      PlaceAdaptive(node, children, inner);
    else if (node.kind == "滚动布局" || node.kind == "横向滚动布局")
      PlaceScroll(node, children, inner);
    else
      PlaceFrame(node, children, inner);
  }

  // Child size inside `inner`, honouring declared size + margins.
  std::pair<double, double> ChildSize(const Node& child,
                                      const Rect& inner) {
    const Edges m = MarginsOf(child);
    const double offered_w = std::max(0.0, inner.w - m.left - m.right);
    const double offered_h = std::max(0.0, inner.h - m.top - m.bottom);
    const auto intrinsic = Intrinsic(child, offered_w, offered_h);
    return {Resolve(child, true, offered_w, intrinsic.first),
            Resolve(child, false, offered_h, intrinsic.second)};
  }

  void PlaceLinear(const Node& node,
                   const std::vector<const Node*>& children,
                   const Rect& inner) {
    const bool vertical = IsVertical(node);
    const double container_gravity = PropDp(node, "对齐方式", false, 0);
    const double gap = PropDp(node, "间距", false, 0);
    const bool metadata = IsMetadataKind(node.kind);
    const double main_align = PropDp(node, "主轴对齐", false, 0);
    const double cross_align = PropDp(node, "交叉轴对齐", false, 0);
    struct Item {
      const Node* child;
      double main = 0, cross = 0, weight = 0;
      Edges margins;
    };
    std::vector<Item> items;
    double fixed_main = 0, total_weight = 0;
    const double inner_main = vertical ? inner.h : inner.w;
    const double inner_cross = vertical ? inner.w : inner.h;
    for (const Node* child : children) {
      Item item;
      item.child = child;
      item.margins = MarginsOf(*child);
      const auto size = ChildSize(*child, inner);
      item.main = vertical ? size.second : size.first;
      item.cross = vertical ? size.first : size.second;
      item.weight = PropDp(*child, "权重", true, PropDp(*child, "权重", false, 0));
      const double main_margins = vertical
          ? item.margins.top + item.margins.bottom
          : item.margins.left + item.margins.right;
      // Android: a weighted child with 0/wrap main size takes a
      // share of the remainder instead of its intrinsic size.
      const std::optional<Value> declared =
          child->Get(vertical ? "高度" : "宽度");
      const bool wrap_or_zero =
          !declared || (declared->AsDp() && *declared->AsDp() <= 0 &&
                        *declared->AsDp() != -1);
      if (item.weight > 0 && wrap_or_zero) {
        total_weight += item.weight;
        item.main = 0;
      } else {
        fixed_main += item.main + main_margins;
      }
      if (item.weight > 0 && !wrap_or_zero) total_weight += item.weight;
      items.push_back(item);
    }
    if (!items.empty())
      fixed_main += gap * static_cast<double>(items.size() - 1);
    const double remaining = std::max(0.0, inner_main - fixed_main);
    double cursor = vertical ? inner.y : inner.x;
    // Container gravity along the main axis when nothing stretches.
    if (total_weight == 0) {
      double used = 0;
      for (const Item& item : items)
        used += item.main + (vertical
                                 ? item.margins.top + item.margins.bottom
                                 : item.margins.left + item.margins.right);
      if (!items.empty())
        used += gap * static_cast<double>(items.size() - 1);
      if (metadata) {
        // 主轴对齐 0开始 1居中 2结束 (3/4 distribution approx start)
        if (main_align == 1)
          cursor += std::max(0.0, (inner_main - used) / 2);
        else if (main_align == 2)
          cursor += std::max(0.0, inner_main - used);
      } else {
        cursor += AlignOffset(container_gravity, inner_main, used,
                              !vertical);
      }
    }
    bool first_item = true;
    for (Item& item : items) {
      if (!first_item) cursor += gap;
      first_item = false;
      if (item.weight > 0 && total_weight > 0) {
        const double main_margins = vertical
            ? item.margins.top + item.margins.bottom
            : item.margins.left + item.margins.right;
        const double share =
            remaining * item.weight / total_weight;
        item.main = std::max(item.main, share - main_margins);
        if (item.main < 0) item.main = 0;
      }
      const double child_gravity =
          PropDp(*item.child, "布局对齐方式", true, container_gravity);
      const double cross_margins = vertical
          ? item.margins.left + item.margins.right
          : item.margins.top + item.margins.bottom;
      double cross_offset =
          AlignOffset(child_gravity, inner_cross - cross_margins,
                      item.cross, vertical);
      if (metadata) {
        if (cross_align == 1)
          cross_offset = std::max(
              0.0, (inner_cross - cross_margins - item.cross) / 2);
        else if (cross_align == 2)
          cross_offset = std::max(
              0.0, inner_cross - cross_margins - item.cross);
        else if (cross_align == 5)
          item.cross = std::max(item.cross,
                                inner_cross - cross_margins);
      }
      Rect rect;
      if (vertical) {
        rect = {inner.x + item.margins.left + cross_offset,
                cursor + item.margins.top, item.cross, item.main};
        cursor += item.margins.top + item.main + item.margins.bottom;
      } else {
        rect = {cursor + item.margins.left,
                inner.y + item.margins.top + cross_offset, item.main,
                item.cross};
        cursor += item.margins.left + item.main + item.margins.right;
      }
      Place(*item.child, rect);
    }
  }

  void PlaceFlow(const Node& node,
                 const std::vector<const Node*>& children,
                 const Rect& inner) {
    const double gap = PropDp(node, "间距", false, 0);
    const double row_gap = PropDp(node, "行间距", false, gap);
    double x = inner.x, y = inner.y, row_h = 0;
    for (const Node* child : children) {
      const auto size = ChildSize(*child, inner);
      if (x > inner.x && x + size.first > inner.x + inner.w) {
        x = inner.x;
        y += row_h + row_gap;
        row_h = 0;
      }
      Place(*child, {x, y, size.first, size.second});
      x += size.first + gap;
      row_h = std::max(row_h, size.second);
    }
  }

  void PlaceSplit(const Node& node,
                  const std::vector<const Node*>& children,
                  const Rect& inner) {
    const double divider = PropDp(node, "分隔条宽", false, 12);
    const bool vertical = PropDp(node, "方向", false, 0) == 1;
    double first = PropDp(node, "第一栏尺寸", false, -1);
    const double ratio = PropDp(node, "第一栏比例", false, 0);
    const double main = vertical ? inner.h : inner.w;
    if (first < 0) first = ratio > 0 ? main * ratio : main / 2;
    first = std::clamp(first, 0.0, std::max(0.0, main - divider));
    for (std::size_t i = 0; i < children.size(); ++i) {
      if (i == 0) {
        Place(*children[i],
              vertical ? Rect{inner.x, inner.y, inner.w, first}
                       : Rect{inner.x, inner.y, first, inner.h});
      } else if (i == 1) {
        const double rest = std::max(0.0, main - first - divider);
        Place(*children[i],
              vertical
                  ? Rect{inner.x, inner.y + first + divider, inner.w, rest}
                  : Rect{inner.x + first + divider, inner.y, rest,
                         inner.h});
      } else {
        Place(*children[i], inner);
      }
    }
  }

  void PlaceFrame(const Node& node,
                  const std::vector<const Node*>& children,
                  const Rect& inner) {
    const double gravity = PropDp(node, "对齐方式", false, 0);
    for (const Node* child : children) {
      const Edges m = MarginsOf(*child);
      const auto size = ChildSize(*child, inner);
      const double gx = PropDp(*child, "布局对齐方式", true, gravity);
      Rect rect{inner.x + m.left +
                    AlignOffset(gx, inner.w - m.left - m.right,
                                size.first, true),
                inner.y + m.top +
                    AlignOffset(gx, inner.h - m.top - m.bottom,
                                size.second, false),
                size.first, size.second};
      Place(*child, rect);
    }
  }

  void PlaceScroll(const Node& node,
                   const std::vector<const Node*>& children,
                   const Rect& inner) {
    const bool horizontal = node.kind == "横向滚动布局" || LayoutMode(node) == "横向滚动";
    for (const Node* child : children) {
      const Edges m = MarginsOf(*child);
      // Unbounded along the scroll axis: wrap content there.
      const double offered_w =
          horizontal ? 1e6 : std::max(0.0, inner.w - m.left - m.right);
      const double offered_h =
          horizontal ? std::max(0.0, inner.h - m.top - m.bottom) : 1e6;
      const auto intrinsic = Intrinsic(*child, offered_w, offered_h);
      double w = Resolve(*child, true,
                         horizontal ? intrinsic.first : offered_w,
                         intrinsic.first);
      double h = Resolve(*child, false,
                         horizontal ? offered_h : intrinsic.second,
                         intrinsic.second);
      if (horizontal && !child->Get("宽度")) w = intrinsic.first;
      if (!horizontal && !child->Get("高度")) h = intrinsic.second;
      Place(*child, {inner.x + m.left, inner.y + m.top, w, h});
    }
  }

  void PlaceAdaptive(const Node&,
                     const std::vector<const Node*>& children,
                     const Rect& inner) {
    for (const Node* child : children) {
      const Edges m = MarginsOf(*child);
      auto size = ChildSize(*child, inner);
      const double w_ratio = PropDp(*child, "宽度比例", true, 0);
      const double h_ratio = PropDp(*child, "高度比例", true, 0);
      if (w_ratio > 0) size.first = inner.w * w_ratio;
      if (h_ratio > 0) size.second = inner.h * h_ratio;
      double x = inner.x + m.left;
      double y = inner.y + m.top;
      const std::optional<Value> xv = child->Get("横坐标");
      const std::optional<Value> yv = child->Get("纵坐标");
      if (xv) {
        if (const auto pct = xv->AsPercent()) x = inner.x + inner.w * *pct;
        else if (const auto dp = xv->AsDp()) x = inner.x + *dp;
      }
      if (yv) {
        if (const auto pct = yv->AsPercent()) y = inner.y + inner.h * *pct;
        else if (const auto dp = yv->AsDp()) y = inner.y + *dp;
      }
      const double x_ratio = PropDp(*child, "横坐标比例", true, 0);
      const double y_ratio = PropDp(*child, "纵坐标比例", true, 0);
      if (x_ratio > 0) x = inner.x + inner.w * x_ratio;
      if (y_ratio > 0) y = inner.y + inner.h * y_ratio;
      Place(*child, {x, y, size.first, size.second});
    }
  }

  void PlaceRelative(const Node&,
                     const std::vector<const Node*>& children,
                     const Rect& inner) {
    // Sizes first; positions resolved by iterating the rules until
    // stable (siblings referenced by their ID property, as the
    // basic library's @布局属性 methods take 目标组件ID).
    std::map<std::string, Rect> local;
    std::map<long long, std::string> by_id_prop;
    for (const Node* child : children) {
      const auto size = ChildSize(*child, inner);
      const Edges m = MarginsOf(*child);
      local[child->id] = {inner.x + m.left, inner.y + m.top, size.first,
                          size.second};
      const std::optional<Value> id_value = child->Get("ID");
      if (id_value && id_value->kind == ValueKind::Integer)
        by_id_prop[id_value->integer] = child->id;
    }
    auto truthy = [](const Node& child, const char* name) {
      const std::optional<Value> v = child.Get(name, true);
      return v && v->kind == ValueKind::Boolean && v->boolean;
    };
    auto target = [&](const Node& child, const char* name) -> Rect* {
      const std::optional<Value> v = child.Get(name, true);
      if (!v || v->kind != ValueKind::Integer) return nullptr;
      const auto it = by_id_prop.find(v->integer);
      if (it == by_id_prop.end()) return nullptr;
      return &local[it->second];
    };
    for (int pass = 0; pass < static_cast<int>(children.size()) + 2;
         ++pass) {
      bool changed = false;
      for (const Node* child : children) {
        Rect& r = local[child->id];
        const Edges m = MarginsOf(*child);
        double x = r.x, y = r.y;
        if (truthy(*child, "位于布局左边")) x = inner.x + m.left;
        if (truthy(*child, "位于布局右边"))
          x = inner.x + inner.w - m.right - r.w;
        if (truthy(*child, "位于布局顶部")) y = inner.y + m.top;
        if (truthy(*child, "位于布局底部"))
          y = inner.y + inner.h - m.bottom - r.h;
        if (truthy(*child, "位于布局中间")) {
          x = inner.x + (inner.w - r.w) / 2;
          y = inner.y + (inner.h - r.h) / 2;
        }
        if (Rect* t = target(*child, "位于某组件左边"))
          x = t->x - m.right - r.w;
        if (Rect* t = target(*child, "位于某组件右边"))
          x = t->x + t->w + m.left;
        if (Rect* t = target(*child, "位于某组件之上"))
          y = t->y - m.bottom - r.h;
        if (Rect* t = target(*child, "位于某组件之下"))
          y = t->y + t->h + m.top;
        if (Rect* t = target(*child, "与某组件左边平齐"))
          x = t->x + m.left;
        if (Rect* t = target(*child, "与某组件右边平齐"))
          x = t->x + t->w - m.right - r.w;
        if (Rect* t = target(*child, "与某组件顶部平齐"))
          y = t->y + m.top;
        if (Rect* t = target(*child, "与某组件底部平齐"))
          y = t->y + t->h - m.bottom - r.h;
        if (x != r.x || y != r.y) {
          r.x = x;
          r.y = y;
          changed = true;
        }
      }
      if (!changed) break;
    }
    for (const Node* child : children) Place(*child, local[child->id]);
  }
};

}  // namespace

MeasureResult Measure(const Document& doc, double viewport_w,
                      double viewport_h) {
  MeasureResult result;
  const Node* root = doc.Root();
  if (!root) {
    result.diagnostics.push_back({"", "没有根布局，无法测量", true});
    return result;
  }
  Measurer measurer(doc);
  const auto intrinsic = measurer.Intrinsic(*root, viewport_w, viewport_h);
  Rect root_rect{0, 0,
                 measurer.Resolve(*root, true, viewport_w,
                                  intrinsic.first),
                 measurer.Resolve(*root, false, viewport_h,
                                  intrinsic.second)};
  // A root with no declared size fills the viewport (the window
  // content area), matching the template's 宽度=-1/高度=-1.
  if (!root->Get("宽度")) root_rect.w = viewport_w;
  if (!root->Get("高度")) root_rect.h = viewport_h;
  measurer.Place(*root, root_rect);
  // Free-position offsets （偏移横/偏移纵， stack layouts) shift the
  // node and its subtree, matching drag write-back.
  for (const Node& node : doc.nodes()) {
    const double ox = PropDp(node, "偏移横", false, 0);
    const double oy = PropDp(node, "偏移纵", false, 0);
    if (ox == 0.0 && oy == 0.0) continue;
    std::vector<std::string> stack = {node.id};
    while (!stack.empty()) {
      const std::string id = stack.back();
      stack.pop_back();
      auto it = measurer.rects.find(id);
      if (it != measurer.rects.end()) {
        it->second.x += ox;
        it->second.y += oy;
      }
      for (const Node* child : doc.ChildrenOf(id))
        stack.push_back(child->id);
    }
  }
  for (const Node& node : doc.nodes()) {
    MeasuredNode measured;
    measured.id = node.id;
    const auto it = measurer.rects.find(node.id);
    if (it != measurer.rects.end()) measured.rect = it->second;
    measured.placeholder =
        (!LookupComponent(node.kind).phase1 &&
         !IsMetadataKind(node.kind)) ||
        node.parse_error;
    result.nodes.push_back(measured);
  }
  result.diagnostics = measurer.diagnostics;
  return result;
}

}  // namespace tiehuxer::designer
