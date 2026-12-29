// Drawn-component editor core: see drawn_editor.h.
#include "drawn_editor.h"

#include <string_view>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <sstream>

namespace tiehuxer::designer::drawn {
namespace {

double Round3(double v) { return std::round(v * 1000.0) / 1000.0; }

bool ReadFile(const std::string& path, std::string* out) {
  std::ifstream in(path, std::ios::binary);
  if (!in) return false;
  std::ostringstream buffer;
  buffer << in.rdbuf();
  *out = buffer.str();
  return true;
}

bool WriteFileAtomic(const std::string& path, const std::string& text,
                     std::string* error) {
  const std::filesystem::path target(path);
  const std::filesystem::path temp =
      target.parent_path() / ("." + target.filename().string() +
                              ".drawn-tmp");
  {
    std::ofstream out(temp, std::ios::binary | std::ios::trunc);
    if (!out) {
      *error = "无法写入临时文件：" + temp.string();
      return false;
    }
    out << text;
    out.flush();
    if (!out) {
      *error = "写入失败：" + path;
      return false;
    }
  }
  std::error_code ec;
  std::filesystem::rename(temp, target, ec);
  if (ec) {
    std::error_code ignored;
    std::filesystem::remove(temp, ignored);
    *error = "写入失败：" + path;
    return false;
  }
  return true;
}

void AppendUtf8(std::string* out, unsigned cp) {
  if (cp < 0x80) {
    *out += static_cast<char>(cp);
  } else if (cp < 0x800) {
    *out += static_cast<char>(0xC0 | (cp >> 6));
    *out += static_cast<char>(0x80 | (cp & 0x3F));
  } else if (cp < 0x10000) {
    *out += static_cast<char>(0xE0 | (cp >> 12));
    *out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
    *out += static_cast<char>(0x80 | (cp & 0x3F));
  } else {
    *out += static_cast<char>(0xF0 | (cp >> 18));
    *out += static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
    *out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
    *out += static_cast<char>(0x80 | (cp & 0x3F));
  }
}

struct Parser {
  const std::string& s;
  std::size_t i = 0;
  std::string error;
  explicit Parser(const std::string& text) : s(text) {}
  void Ws() {
    while (i < s.size() &&
           (s[i] == ' ' || s[i] == '\t' || s[i] == '\n' ||
            s[i] == '\r'))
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
  bool Hex4(unsigned* cp) {
    if (i + 4 > s.size()) return Fail("JSON \\u 不完整");
    unsigned v = 0;
    for (int k = 0; k < 4; ++k) {
      const char h = s[i++];
      v <<= 4;
      if (h >= '0' && h <= '9') v += static_cast<unsigned>(h - '0');
      else if (h >= 'a' && h <= 'f') v += static_cast<unsigned>(h - 'a' + 10);
      else if (h >= 'A' && h <= 'F') v += static_cast<unsigned>(h - 'A' + 10);
      else return Fail("JSON \\u 非十六进制");
    }
    *cp = v;
    return true;
  }
  bool String(Json* out) {
    out->kind = Json::Kind::Str;
    ++i;
    while (i < s.size() && s[i] != '"') {
      if (s[i] == '\\' && i + 1 < s.size()) {
        const char e = s[++i];
        ++i;
        if (e == 'u') {
          unsigned cp = 0;
          if (!Hex4(&cp)) return false;
          if (cp >= 0xD800 && cp <= 0xDBFF && i + 1 < s.size() &&
              s[i] == '\\' && s[i + 1] == 'u') {
            i += 2;
            unsigned lo = 0;
            if (!Hex4(&lo)) return false;
            cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
          }
          AppendUtf8(&out->str, cp);
        } else {
          out->str += e == 'n' ? '\n' : e == 't' ? '\t'
                      : e == 'r' ? '\r' : e == 'b' ? '\b'
                      : e == 'f' ? '\f' : e;
        }
        continue;
      }
      out->str += s[i++];
    }
    if (i >= s.size()) return Fail("JSON 字符串未闭合");
    ++i;
    return true;
  }
  bool Value(Json* out) {
    Ws();
    if (i >= s.size()) return Fail("JSON 意外结束");
    const char c = s[i];
    if (c == '{') {
      out->kind = Json::Kind::Obj;
      ++i;
      Ws();
      if (i < s.size() && s[i] == '}') { ++i; return true; }
      while (true) {
        Json key;
        if (!Value(&key) || key.kind != Json::Kind::Str)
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
      out->kind = Json::Kind::Arr;
      ++i;
      Ws();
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
      i += 4; out->kind = Json::Kind::Bool; out->boolean = true;
      return true;
    }
    if (s.compare(i, 5, "false") == 0) {
      i += 5; out->kind = Json::Kind::Bool; out->boolean = false;
      return true;
    }
    if (s.compare(i, 4, "null") == 0) {
      i += 4; out->kind = Json::Kind::Null;
      return true;
    }
    char* end = nullptr;
    const double v = std::strtod(s.c_str() + i, &end);
    if (end == s.c_str() + i) return Fail("JSON 值无法解析");
    const std::string token = s.substr(
        i, static_cast<std::size_t>(end - (s.c_str() + i)));
    i = static_cast<std::size_t>(end - s.c_str());
    out->kind = Json::Kind::Num;
    out->num = v;
    out->num_is_int =
        token.find_first_of(".eE") == std::string::npos;
    return true;
  }
};

std::string EscapeJson(const std::string& text) {
  std::string out = "\"";
  for (const char c : text) {
    switch (c) {
      case '"': out += "\\\""; break;
      case '\\': out += "\\\\"; break;
      case '\n': out += "\\n"; break;
      case '\r': out += "\\r"; break;
      case '\t': out += "\\t"; break;
      default:
        if (static_cast<unsigned char>(c) < 0x20) {
          char buf[8];
          std::snprintf(buf, sizeof(buf), "\\u%04x",
                        static_cast<unsigned char>(c));
          out += buf;
        } else {
          out += c;
        }
    }
  }
  out += '"';
  return out;
}

void WriteCanonical(const Json& v, int depth, std::string* out) {
  const std::string pad(static_cast<std::size_t>(depth) * 2, ' ');
  const std::string pad2(static_cast<std::size_t>(depth + 1) * 2,
                         ' ');
  switch (v.kind) {
    case Json::Kind::Null: *out += "null"; return;
    case Json::Kind::Bool:
      *out += v.boolean ? "true" : "false";
      return;
    case Json::Kind::Num: {
      if (v.num_is_int ||
          (v.num == std::floor(v.num) && std::fabs(v.num) < 9e15 &&
           std::fabs(v.num) >= 1.0)) {
        *out += std::to_string(
            static_cast<long long>(std::llround(v.num)));
      } else {
        char buf[64];
        std::snprintf(buf, sizeof(buf), "%.3f", Round3(v.num));
        *out += buf;
      }
      return;
    }
    case Json::Kind::Str: *out += EscapeJson(v.str); return;
    case Json::Kind::Arr: {
      if (v.arr.empty()) { *out += "[]"; return; }
      // Short numeric arrays (points/rects) stay on one line.
      bool numeric = v.arr.size() <= 4;
      for (const Json& e : v.arr)
        if (e.kind != Json::Kind::Num) numeric = false;
      if (numeric) {
        *out += "[";
        for (std::size_t k = 0; k < v.arr.size(); ++k) {
          if (k) *out += ", ";
          WriteCanonical(v.arr[k], depth, out);
        }
        *out += "]";
        return;
      }
      *out += "[\n";
      for (std::size_t k = 0; k < v.arr.size(); ++k) {
        *out += pad2;
        WriteCanonical(v.arr[k], depth + 1, out);
        if (k + 1 < v.arr.size()) *out += ",";
        *out += "\n";
      }
      *out += pad + "]";
      return;
    }
    case Json::Kind::Obj: {
      if (v.obj.empty()) { *out += "{}"; return; }
      std::vector<const std::pair<std::string, Json>*> entries;
      for (const auto& e : v.obj) entries.push_back(&e);
      std::stable_sort(entries.begin(), entries.end(),
                       [](const auto* a, const auto* b) {
                         return a->first < b->first;
                       });
      *out += "{\n";
      for (std::size_t k = 0; k < entries.size(); ++k) {
        *out += pad2 + EscapeJson(entries[k]->first) + ": ";
        WriteCanonical(entries[k]->second, depth + 1, out);
        if (k + 1 < entries.size()) *out += ",";
        *out += "\n";
      }
      *out += pad + "}";
      return;
    }
  }
}

// PERF-A: allocation-free Json::Text for hot paths.  The view
// borrows the stored string (or the fallback literal).
std::string_view TextView(const Json& obj, const char* key,
                          std::string_view fallback = "") {
  const Json* v = obj.Get(key);
  return v && v->kind == Json::Kind::Str
             ? std::string_view(v->str)
             : fallback;
}

bool PairOf(const Json* v, double* x, double* y) {
  if (!v) return false;
  if (v->IsArr() && v->arr.size() >= 2 &&
      v->arr[0].kind == Json::Kind::Num &&
      v->arr[1].kind == Json::Kind::Num) {
    *x = v->arr[0].num;
    *y = v->arr[1].num;
    return true;
  }
  if (v->IsObj() && v->Get("x") && v->Get("y")) {
    *x = v->Num("x");
    *y = v->Num("y");
    return true;
  }
  return false;
}

bool RectOf(const Json* v, Rect* rect) {
  if (!v) return false;
  if (v->IsArr() && v->arr.size() >= 4) {
    for (int k = 0; k < 4; ++k)
      if (v->arr[static_cast<std::size_t>(k)].kind != Json::Kind::Num)
        return false;
    rect->x = v->arr[0].num;
    rect->y = v->arr[1].num;
    rect->w = v->arr[2].num;
    rect->h = v->arr[3].num;
    return true;
  }
  if (v->IsObj()) {
    rect->x = v->Num("x");
    rect->y = v->Num("y");
    rect->w = v->Num("width", v->Num("w"));
    rect->h = v->Num("height", v->Num("h"));
    return rect->w > 0 && rect->h > 0;
  }
  return false;
}

Point Cubic(Point p0, Point p1, Point p2, Point p3, double t) {
  const double u = 1.0 - t;
  const double a = u * u * u, b = 3 * u * u * t, c = 3 * u * t * t,
               d = t * t * t;
  return {a * p0.x + b * p1.x + c * p2.x + d * p3.x,
          a * p0.y + b * p1.y + c * p2.y + d * p3.y};
}

void FlattenCubic(std::vector<Point>* out, Point p0, Point p1,
                  Point p2, Point p3) {
  constexpr int kSteps = 16;
  for (int k = 1; k <= kSteps; ++k)
    out->push_back(Cubic(p0, p1, p2, p3,
                         static_cast<double>(k) / kSteps));
}

// Minimal SVG-ish path: M/L/H/V/C/Q/Z absolute commands.
std::vector<Point> FlattenSvgPath(const std::string& d) {
  std::vector<Point> out;
  std::size_t i = 0;
  Point cur{0, 0}, start{0, 0};
  auto skip = [&] {
    while (i < d.size() &&
           (d[i] == ' ' || d[i] == ',' || d[i] == '\n' ||
            d[i] == '\t'))
      ++i;
  };
  auto number = [&](double* v) {
    skip();
    char* end = nullptr;
    *v = std::strtod(d.c_str() + i, &end);
    if (end == d.c_str() + i) return false;
    i = static_cast<std::size_t>(end - d.c_str());
    return true;
  };
  while (true) {
    skip();
    if (i >= d.size()) break;
    const char cmd = d[i++];
    double a = 0, b = 0, c = 0, e = 0, f = 0, g = 0;
    if (cmd == 'M' || cmd == 'L') {
      if (!number(&a) || !number(&b)) break;
      cur = {a, b};
      if (cmd == 'M') start = cur;
      out.push_back(cur);
    } else if (cmd == 'H') {
      if (!number(&a)) break;
      cur.x = a;
      out.push_back(cur);
    } else if (cmd == 'V') {
      if (!number(&a)) break;
      cur.y = a;
      out.push_back(cur);
    } else if (cmd == 'C') {
      if (!number(&a) || !number(&b) || !number(&c) ||
          !number(&e) || !number(&f) || !number(&g))
        break;
      FlattenCubic(&out, cur, {a, b}, {c, e}, {f, g});
      cur = {f, g};
    } else if (cmd == 'Q') {
      if (!number(&a) || !number(&b) || !number(&c) ||
          !number(&e))
        break;
      const Point ctrl{a, b}, end{c, e};
      FlattenCubic(&out, cur,
                   {cur.x + 2.0 / 3 * (ctrl.x - cur.x),
                    cur.y + 2.0 / 3 * (ctrl.y - cur.y)},
                   {end.x + 2.0 / 3 * (ctrl.x - end.x),
                    end.y + 2.0 / 3 * (ctrl.y - end.y)},
                   end);
      cur = end;
    } else if (cmd == 'Z' || cmd == 'z') {
      cur = start;
    } else {
      break;
    }
  }
  return out;
}

std::vector<Point> RoundRectPolygon(Rect r, double radius) {
  const double rad =
      std::max(0.0, std::min(radius, std::min(r.w, r.h) / 2.0));
  std::vector<Point> out;
  const Point centers[4] = {
      {r.x + r.w - rad, r.y + rad},
      {r.x + r.w - rad, r.y + r.h - rad},
      {r.x + rad, r.y + r.h - rad},
      {r.x + rad, r.y + rad}};
  const double starts[4] = {-1.5707963, 0.0, 1.5707963, 3.1415927};
  for (int corner = 0; corner < 4; ++corner) {
    constexpr int kSteps = 8;
    for (int k = 0; k <= kSteps; ++k) {
      const double angle =
          starts[corner] +
          1.5707963 * static_cast<double>(k) / kSteps;
      out.push_back({centers[corner].x + rad * std::cos(angle),
                     centers[corner].y + rad * std::sin(angle)});
    }
  }
  return out;
}

long long WithAlpha(long long argb, double alpha) {
  const double a = std::clamp(alpha, 0.0, 1.0);
  const auto u = static_cast<std::uint32_t>(argb);
  const auto scaled = static_cast<std::uint32_t>(
      std::llround(static_cast<double>((u >> 24) & 0xFF) * a));
  return static_cast<long long>(
      static_cast<std::int32_t>((scaled << 24) | (u & 0x00FFFFFF)));
}

// Colour reference: {token:"primary"} / {color:"#.."} / "#.." /
// ARGB number.  Returns false when absent/unresolvable.
bool ResolvePaint(const Json* paint,
                  const std::map<std::string, long long>& tokens,
                  long long* argb) {
  if (!paint) return false;
  if (paint->kind == Json::Kind::Num) {
    *argb = static_cast<long long>(paint->num);
    return true;
  }
  if (paint->kind == Json::Kind::Str)
    return ParseColor(paint->str, argb);
  if (paint->IsObj()) {
    const std::string token = paint->Text("token");
    if (!token.empty()) {
      const auto it = tokens.find(token);
      if (it != tokens.end()) {
        *argb = it->second;
        return true;
      }
      return false;
    }
    if (const Json* color = paint->Get("color"))
      return ResolvePaint(color, tokens, argb);
  }
  return false;
}

void MergeTokenTable(
    const Json* table,
    std::map<std::string, long long>* tokens) {
  if (!table || !table->IsObj()) return;
  for (const auto& [name, value] : table->obj) {
    long long argb = 0;
    if (value.kind == Json::Kind::Str &&
        ParseColor(value.str, &argb))
      (*tokens)[name] = argb;
    else if (value.kind == Json::Kind::Num)
      (*tokens)[name] = static_cast<long long>(value.num);
  }
}

const Json* LayersOf(const Json& component) {
  const Json* layers = component.Get("layers");
  return layers && layers->IsArr() ? layers : nullptr;
}

}  // namespace

// ------------------------------------------------------------ Json API
Json Json::BoolOf(bool v) {
  Json j; j.kind = Kind::Bool; j.boolean = v; return j;
}
Json Json::IntOf(long long v) {
  Json j; j.kind = Kind::Num; j.num = static_cast<double>(v);
  j.num_is_int = true; return j;
}
Json Json::NumOf(double v) {
  Json j; j.kind = Kind::Num; j.num = v;
  j.num_is_int = v == std::floor(v) && std::fabs(v) < 9e15;
  return j;
}
Json Json::StrOf(std::string v) {
  Json j; j.kind = Kind::Str; j.str = std::move(v); return j;
}
Json Json::ArrOf(std::vector<Json> v) {
  Json j; j.kind = Kind::Arr; j.arr = std::move(v); return j;
}
Json Json::ObjOf(std::vector<std::pair<std::string, Json>> v) {
  Json j; j.kind = Kind::Obj; j.obj = std::move(v); return j;
}
const Json* Json::Get(const char* key) const {
  if (kind != Kind::Obj) return nullptr;
  for (const auto& [k, v] : obj)
    if (k == key) return &v;
  return nullptr;
}
Json* Json::GetMut(const char* key) {
  if (kind != Kind::Obj) return nullptr;
  for (auto& [k, v] : obj)
    if (k == key) return &v;
  return nullptr;
}
void Json::Set(const std::string& key, Json value) {
  if (kind != Kind::Obj) {
    kind = Kind::Obj;
    obj.clear();
  }
  for (auto& [k, v] : obj)
    if (k == key) {
      v = std::move(value);
      return;
    }
  obj.push_back({key, std::move(value)});
}
std::string Json::Text(const char* key,
                       const std::string& fallback) const {
  const Json* v = Get(key);
  return v && v->kind == Kind::Str ? v->str : fallback;
}
double Json::Num(const char* key, double fallback) const {
  const Json* v = Get(key);
  return v && v->kind == Kind::Num ? v->num : fallback;
}
bool Json::BoolOr(const char* key, bool fallback) const {
  const Json* v = Get(key);
  return v && v->kind == Kind::Bool ? v->boolean : fallback;
}

bool ParseJson(const std::string& text, Json* out,
               std::string* error) {
  Parser parser(text);
  if (!parser.Parse(out)) {
    if (error) *error = parser.error;
    return false;
  }
  return true;
}

std::string CanonicalJson(const Json& value) {
  std::string out;
  WriteCanonical(value, 0, &out);
  out += "\n";
  return out;
}

bool ParseColor(const std::string& text, long long* argb) {
  if (text.empty() || text[0] != '#') return false;
  const std::string hex = text.substr(1);
  auto digit = [](char c) -> int {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
  };
  std::vector<unsigned> bytes;
  if (hex.size() == 3) {
    for (const char c : hex) {
      const int d = digit(c);
      if (d < 0) return false;
      bytes.push_back(static_cast<unsigned>(d * 17));
    }
    bytes.push_back(0xFF);
  } else if (hex.size() == 6 || hex.size() == 8) {
    for (std::size_t k = 0; k < hex.size(); k += 2) {
      const int hi = digit(hex[k]), lo = digit(hex[k + 1]);
      if (hi < 0 || lo < 0) return false;
      bytes.push_back(static_cast<unsigned>(hi * 16 + lo));
    }
    if (hex.size() == 6) bytes.push_back(0xFF);
  } else {
    return false;
  }
  // Model token form is #RRGGBBAA (alpha last).
  const std::uint32_t packed = (bytes[3] << 24) | (bytes[0] << 16) |
                               (bytes[1] << 8) | bytes[2];
  *argb = static_cast<long long>(static_cast<std::int32_t>(packed));
  return true;
}

// ------------------------------------------------------------ scene
bool ParseScene(const Json& root, Scene* out, std::string* error) {
  Scene scene;
  if (const Json* comp = root.Get("component");
      comp && comp->IsObj()) {
    scene.component = *comp;
    scene.envelope = root;
  } else if (root.IsObj() && root.Get("layers")) {
    scene.component = root;
    scene.envelope = root;
  } else {
    if (error) *error = "场景数据缺少 component/layers";
    return false;
  }
  scene.id = scene.component.Text("id");
  double w = 0, h = 0;
  if (PairOf(scene.component.Get("designSize"), &w, &h)) {
    scene.design_w = w;
    scene.design_h = h;
  } else if (const Json* size = scene.component.Get("designSize");
             size && size->IsObj()) {
    scene.design_w = size->Num("width", size->Num("w"));
    scene.design_h = size->Num("height", size->Num("h"));
  }
  // drawlib-preview/1 form (adapter 绘制预览）: pre-resampled
  // layer points + appear{keyframes} instead of animations[].
  if (!scene.component.Get("animations")) {
    if (const Json* appear = scene.component.Get("appear");
        appear && appear->IsObj() && appear->Get("keyframes")) {
      Json anim = Json::ObjOf({
          {"id", Json::StrOf("appear")},
          {"keyframes", *appear->Get("keyframes")},
          {"trigger", Json::StrOf("appear")},
      });
      scene.component.Set("animations",
                          Json::ArrOf({std::move(anim)}));
    }
  }
  if (scene.design_w <= 0 || scene.design_h <= 0) {
    scene.design_w = 160;
    scene.design_h = 64;
  }
  // Sibling components for nested-instance expansion (P1):
  // envelope "components" as id->component map or component
  // array; the open component always wins its own id.
  if (const Json* comps = scene.envelope.Get("components")) {
    if (comps->IsObj()) {
      for (const auto& [id, comp] : comps->obj)
        if (comp.IsObj()) scene.components[id] = comp;
    } else if (comps->IsArr())
      for (const Json& comp : comps->arr)
        if (comp.IsObj() && !comp.Text("id").empty())
          scene.components[comp.Text("id")] = comp;
  }
  if (!scene.id.empty()) scene.components[scene.id] = scene.component;
  scene.valid = true;
  *out = std::move(scene);
  return true;
}

bool ParseSceneText(const std::string& text, Scene* out,
                    std::string* error) {
  Json root;
  if (!ParseJson(text, &root, error)) return false;
  return ParseScene(root, out, error);
}

std::map<std::string, long long> ResolveTokens(const Scene& scene,
                                               bool dark) {
  std::map<std::string, long long> tokens;
  auto put = [&](const char* name, const char* hex) {
    long long argb = 0;
    if (ParseColor(hex, &argb)) tokens[name] = argb;
  };
  if (dark) {
    put("primary", "#7AA5F5");
    put("primaryPressed", "#5B8DEF");
    put("primaryDisabled", "#44557A");
    put("onPrimary", "#0B1526");
    put("surface", "#141A24");
    put("outline", "#A9C2F7");
    put("text", "#FFFFFF");
    put("caret", "#7AA5F5");
    put("selection", "#3E63B8");
    put("placeholder", "#9DB0CC");
    put("mutedText", "#9DB0CC");
  } else {
    put("primary", "#2F6FED");
    put("primaryPressed", "#1D4FB8");
    put("primaryDisabled", "#9DB8E8");
    put("onPrimary", "#FFFFFF");
    put("surface", "#F5F7FA");
    put("outline", "#1D4FB8");
    put("text", "#212121");
    put("caret", "#2F6FED");
    put("selection", "#B9D2FB");
    put("placeholder", "#5A6B8A");
    put("mutedText", "#5A6B8A");
  }
  const Json& env = scene.envelope;
  const char* theme = dark ? "dark" : "light";
  if (const Json* tokens_obj = env.Get("tokens")) {
    if (const Json* themed = tokens_obj->Get(theme))
      MergeTokenTable(themed, &tokens);
    else
      MergeTokenTable(tokens_obj, &tokens);  // flat = both themes
  }
  if (const Json* themes = env.Get("themes"))
    if (const Json* themed = themes->Get(theme)) {
      MergeTokenTable(themed->Get("tokens"), &tokens);
      MergeTokenTable(themed, &tokens);
    }
  if (const Json* comp_tokens = scene.component.Get("tokens"))
    if (const Json* themed = comp_tokens->Get(theme))
      MergeTokenTable(themed, &tokens);
  return tokens;
}

std::vector<Point> LayerPolygon(const Json& layer) {
  const Json* shape = layer.Get("shape");
  const std::string_view type =
      shape ? TextView(*shape, "type") : TextView(layer, "kind");
  if (type == "roundRect" || type == "roundedRect") {
    Rect rect;
    if (!RectOf(shape ? shape->Get("rect") : layer.Get("rect"),
                &rect))
      return {};
    const double radius =
        shape ? shape->Num("radius", shape->Num("cornerRadius", 12))
              : layer.Num("radius", 12);
    return RoundRectPolygon(rect, radius);
  }
  const Json* anchors =
      shape ? shape->Get("anchors") : layer.Get("anchors");
  if (!anchors && shape) anchors = shape->Get("points");
  if (!anchors) anchors = layer.Get("points");
  if (anchors && anchors->IsArr() && !anchors->arr.empty()) {
    std::vector<Point> pts;
    pts.reserve(anchors->arr.size());
    for (const Json& a : anchors->arr) {
      double x = 0, y = 0;
      if (PairOf(&a, &x, &y)) pts.push_back({x, y});
    }
    if (pts.size() < 2) return pts;
    const Json* handles =
        shape ? shape->Get("handles") : layer.Get("handles");
    const bool closed =
        shape ? shape->BoolOr("closed", true)
              : layer.BoolOr("closed", true);
    std::vector<Point> out;
    const std::size_t n = pts.size();
    const std::size_t segments = closed ? n : n - 1;
    out.reserve(segments * (handles ? 16 : 1) + 1);
    out.push_back(pts[0]);
    for (std::size_t k = 0; k < segments; ++k) {
      const Point p0 = pts[k];
      const Point p3 = pts[(k + 1) % n];
      Point p1 = p0, p2 = p3;
      bool curved = false;
      if (handles && handles->IsArr() && handles->arr.size() == n) {
        double hx = 0, hy = 0;
        const Json& h0 = handles->arr[k];
        const Json& h1 = handles->arr[(k + 1) % n];
        if (h0.IsArr() && h0.arr.size() >= 2 &&
            PairOf(&h0.arr[1], &hx, &hy)) {
          p1 = {hx, hy};
          curved = true;
        }
        if (h1.IsArr() && h1.arr.size() >= 1 &&
            PairOf(&h1.arr[0], &hx, &hy)) {
          p2 = {hx, hy};
          curved = true;
        }
      }
      if (curved)
        FlattenCubic(&out, p0, p1, p2, p3);
      else
        out.push_back(p3);
    }
    return out;
  }
  const std::string_view path_text =
      shape ? TextView(*shape, "path") : TextView(layer, "path");
  if (!path_text.empty())
    return FlattenSvgPath(std::string(path_text));
  return {};
}

std::vector<Point> ResampleClosed(const std::vector<Point>& poly,
                                  std::size_t count) {
  if (poly.empty() || count == 0) return {};
  // PERF-A: view the input instead of copying it; a trailing
  // duplicate of the first point is excluded by size only.
  std::size_t n = poly.size();
  if (n > 1 &&
      std::hypot(poly.front().x - poly.back().x,
                 poly.front().y - poly.back().y) < 1e-9)
    --n;
  if (n == 1) return std::vector<Point>(count, poly[0]);
  std::vector<double> lengths(n);
  double total = 0;
  for (std::size_t k = 0; k < n; ++k) {
    const Point a = poly[k];
    const Point b = poly[(k + 1) % n];
    lengths[k] = std::hypot(b.x - a.x, b.y - a.y);
    total += lengths[k];
  }
  if (total < 1e-9) return std::vector<Point>(count, poly[0]);
  std::vector<Point> out;
  out.reserve(count);
  std::size_t seg = 0;
  double seg_start = 0;
  for (std::size_t k = 0; k < count; ++k) {
    const double target =
        total * static_cast<double>(k) / static_cast<double>(count);
    while (seg + 1 < n && seg_start + lengths[seg] < target) {
      seg_start += lengths[seg];
      ++seg;
    }
    const Point a = poly[seg];
    const Point b = poly[(seg + 1) % n];
    const double t = lengths[seg] < 1e-9
                         ? 0
                         : (target - seg_start) / lengths[seg];
    out.push_back({a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t});
  }
  return out;
}

double PolygonArea(const std::vector<Point>& poly) {
  double sum = 0;
  for (std::size_t k = 0; k < poly.size(); ++k) {
    const Point a = poly[k];
    const Point b = poly[(k + 1) % poly.size()];
    sum += a.x * b.y - b.x * a.y;
  }
  return std::fabs(sum) / 2.0;
}

// ------------------------------------------------- brushes
// BRUSH-MODEL.md口径: parameter table, embedded presets,
// named validation, shape flattening (bezier 64 steps,
// ellipse 288, roundRect 48/corner) and the stamp algorithm
// shared with drawlib/exporter (step positions + end stamp,
// sqrt taper, speed/pressure factors, LCG 4 draws/stamp,
// FNV-1a default seed, tip resample 32).
const std::vector<BrushParamSpec>& BrushParams() {
  static const std::vector<BrushParamSpec> kParams = {
      {"spacing", "间距", 0.25, 0.02, 4.0, 0.01, false},
      {"scatter", "散布", 0.0, 0.0, 2.0, 0.02, false},
      {"angleFollow", "角度跟随", 1.0, 0.0, 1.0, 0.05, false},
      {"baseAngle", "基准角", 0.0, -360.0, 360.0, 5.0, false},
      {"angleJitter", "角度抖动", 0.0, 0.0, 180.0, 5.0, false},
      {"sizeJitter", "大小抖动", 0.0, 0.0, 1.0, 0.05, false},
      {"taperStart", "起笔渐细", 0.0, 0.0, 1.0, 0.02, false},
      {"taperEnd", "收笔渐细", 0.0, 0.0, 1.0, 0.02, false},
      {"speedWidth", "速度调宽", 0.0, -1.0, 1.0, 0.05, false},
      {"pressureWidth", "压感调宽", 0.0, 0.0, 1.0, 0.05, false},
      {"opacity", "不透明度", 1.0, 0.0, 1.0, 0.05, false},
      {"flow", "流量", 1.0, 0.0, 1.0, 0.05, false},
      {"grain", "颗粒", 0.0, 0.0, 1.0, 0.05, false},
      {"softness", "软边", 0.0, 0.0, 1.0, 0.05, false},
      {"glow", "发光", 0.0, 0.0, 1.0, 0.05, false},
      {"stampCount", "每步印数", 1.0, 1.0, 16.0, 1.0, true},
  };
  return kParams;
}

const BrushParamSpec* FindBrushParam(const std::string& name) {
  for (const BrushParamSpec& spec : BrushParams())
    if (spec.name == name) return &spec;
  return nullptr;
}

Json BrushPresetPack() {
  // Generated from drawn-component/brushes/presets.json
  // (drawbrush/1, 13 presets); keep id/params/tip in sync
  // with that file -- the unit test pins the id set.
  static const char* kPackJson = R"BRUSH({"brushes":[{"id":"maobi","name":"毛笔","params":{"angleFollow":0.85,"flow":0.9,"opacity":0.92,"pressureWidth":0.85,"softness":0.25,"spacing":0.06,"speedWidth":0.75,"taperEnd":0.22,"taperStart":0.18},"tipPath":{"anchors":[[0.5,0.0],[0.08,-0.43],[-0.5,0.0],[0.08,0.43]],"closed":true,"handles":[[[0.32,0.1548],[0.32,-0.1548]],[[0.3,-0.43],[-0.18,-0.43]],[[-0.32,-0.1548],[-0.32,0.1548]],[[-0.18,0.43],[0.32,0.1548]]],"type":"path"}},{"id":"marker","name":"马克笔","params":{"angleFollow":0.12,"baseAngle":-24,"flow":0.85,"opacity":0.55,"softness":0.08,"spacing":0.05},"tipPath":{"anchors":[[-0.16,-0.5],[0.3,-0.32],[0.16,0.5],[-0.3,0.32]],"closed":true,"type":"path"}},{"id":"pencil","name":"铅笔","params":{"angleFollow":0.4,"angleJitter":25,"flow":0.7,"grain":0.85,"opacity":0.75,"pressureWidth":0.6,"scatter":0.05,"sizeJitter":0.25,"softness":0.15,"spacing":0.07},"tipPath":{"anchors":[[0.42,0.0],[0.2751,0.1998],[0.1421,0.4375],[-0.1112,0.3424],[-0.356,0.2586],[-0.33,0.0],[-0.3641,-0.2645],[-0.1143,-0.3519],[0.1267,-0.3899],[0.2832,-0.2057]],"closed":true,"type":"path"}},{"id":"fineliner","name":"钢笔针管笔","params":{"angleFollow":1,"flow":1,"opacity":1,"pressureWidth":0.15,"softness":0.02,"spacing":0.04},"tipPath":{"anchors":[[0.5,0.0],[0.0,0.5],[-0.5,0.0],[0.0,-0.5]],"closed":true,"handles":[[[0.5,-0.2761423749],[0.5,0.2761423749]],[[0.2761423749,0.5],[-0.2761423749,0.5]],[[-0.5,0.2761423749],[-0.5,-0.2761423749]],[[-0.2761423749,-0.5],[0.2761423749,-0.5]]],"type":"path"}},{"id":"watercolor","name":"水彩","params":{"angleFollow":0.3,"angleJitter":40,"flow":0.55,"grain":0.2,"opacity":0.38,"pressureWidth":0.5,"scatter":0.06,"sizeJitter":0.18,"softness":0.92,"spacing":0.1,"speedWidth":0.3,"taperEnd":0.1,"taperStart":0.08},"tipPath":{"anchors":[[0.4777,0.1478],[0.2053,0.3892],[-0.1537,0.4968],[-0.4069,0.2146],[-0.4777,-0.1478],[-0.2006,-0.3803],[0.1507,-0.4872],[0.4157,-0.2193]],"closed":true,"type":"path"}},{"id":"airbrush","name":"喷枪","params":{"angleFollow":0,"angleJitter":180,"flow":0.5,"grain":0.35,"opacity":0.16,"scatter":0.38,"sizeJitter":0.65,"softness":1,"spacing":0.08,"stampCount":6},"tipPath":{"anchors":[[0.5,0.0],[0.0,0.5],[-0.5,0.0],[0.0,-0.5]],"closed":true,"handles":[[[0.5,-0.2761423749],[0.5,0.2761423749]],[[0.2761423749,0.5],[-0.2761423749,0.5]],[[-0.5,0.2761423749],[-0.5,-0.2761423749]],[[-0.2761423749,-0.5],[0.2761423749,-0.5]]],"type":"path"}},{"id":"chalk","name":"粉笔","params":{"angleFollow":0.25,"angleJitter":60,"flow":0.75,"grain":0.95,"opacity":0.82,"pressureWidth":0.45,"scatter":0.09,"sizeJitter":0.3,"softness":0.3,"spacing":0.09},"tipPath":{"anchors":[[0.48,0.0],[0.3118,0.18],[0.25,0.433],[0.0,0.38],[-0.235,0.407],[-0.3031,0.175],[-0.49,0.0],[-0.3377,-0.195],[-0.23,-0.3984],[-0.0,-0.37],[0.24,-0.4157],[0.3464,-0.2]],"closed":true,"type":"path"}},{"id":"crayon","name":"蜡笔","params":{"angleFollow":0.35,"angleJitter":30,"flow":0.85,"grain":0.6,"opacity":0.88,"pressureWidth":0.55,"scatter":0.04,"sizeJitter":0.15,"softness":0.2,"spacing":0.06},"tipPath":{"anchors":[[0.4508,0.0914],[0.2321,0.3501],[-0.0954,0.4704],[-0.3584,0.2376],[-0.4606,-0.0934],[-0.2321,-0.3501],[0.0914,-0.4508],[0.3667,-0.2431]],"closed":true,"type":"path"}},{"id":"neon","name":"霓虹发光","params":{"angleFollow":1,"flow":1,"glow":0.95,"opacity":0.95,"softness":0.65,"spacing":0.05},"tipPath":{"anchors":[[0.34,0.0],[0.0,0.34],[-0.34,0.0],[0.0,-0.34]],"closed":true,"handles":[[[0.34,-0.187776814932],[0.34,0.187776814932]],[[0.187776814932,0.34],[-0.187776814932,0.34]],[[-0.34,0.187776814932],[-0.34,-0.187776814932]],[[-0.187776814932,-0.34],[0.187776814932,-0.34]]],"type":"path"}},{"id":"pattern-chain","motif":{"paths":[{"radius":0.08,"rect":[-0.5,-0.3,1.0,0.16],"type":"roundRect"},{"radius":0.08,"rect":[-0.5,0.14,1.0,0.16],"type":"roundRect"},{"radius":0.08,"rect":[-0.5,-0.3,0.16,0.6],"type":"roundRect"},{"radius":0.08,"rect":[0.34,-0.3,0.16,0.6],"type":"roundRect"}]},"name":"图案·链条","params":{"angleFollow":1,"flow":1,"opacity":1,"softness":0.05,"spacing":0.92}},{"id":"pattern-stitch","motif":{"paths":[{"radius":0.09,"rect":[-0.5,-0.09,1.0,0.18],"type":"roundRect"}]},"name":"图案·缝线","params":{"angleFollow":1,"flow":1,"opacity":1,"softness":0.05,"spacing":1.55}},{"id":"pattern-vine","motif":{"paths":[{"anchors":[[0.3253,-0.4519],[-0.0348,-0.4101],[-0.2253,0.0119],[0.2229,-0.1041]],"closed":true,"handles":[[[0.2726,-0.3134],[0.1798,-0.4235]],[[0.0864,-0.5121],[-0.178,-0.2895]],[[-0.1726,-0.1266],[-0.0798,-0.0165]],[[0.0797,0.0165],[0.2726,-0.3134]]],"type":"path"},{"anchors":[[-0.3111,0.4313],[-0.0086,0.4016],[0.1511,0.0487],[-0.2254,0.1397]],"closed":true,"handles":[[[-0.2669,0.3153],[-0.1889,0.4096]],[[-0.1102,0.4857],[0.1116,0.3021]],[[0.1069,0.1647],[0.0289,0.0704]],[[-0.1052,0.0402],[-0.2669,0.3153]]],"type":"path"},{"rect":[0.28,0.18,0.2,0.2],"type":"ellipse"},{"radius":0.035,"rect":[-0.5,-0.035,1.0,0.07],"type":"roundRect"}]},"name":"图案·藤蔓","params":{"angleFollow":1,"angleJitter":6,"flow":1,"opacity":0.95,"sizeJitter":0.12,"softness":0.1,"spacing":0.85}},{"id":"pattern-stars","motif":{"paths":[{"anchors":[[0.0,-0.5],[0.1202,-0.1202],[0.5,0.0],[0.1202,0.1202],[0.0,0.5],[-0.1202,0.1202],[-0.5,0.0],[-0.1202,-0.1202]],"closed":true,"type":"path"},{"anchors":[[0.34,0.12],[0.3895,0.2505],[0.52,0.3],[0.3895,0.3495],[0.34,0.48],[0.2905,0.3495],[0.16,0.3],[0.2905,0.2505]],"closed":true,"type":"path"},{"anchors":[[-0.38,0.28],[-0.3,0.36],[-0.38,0.44],[-0.46,0.36]],"closed":true,"type":"path"}]},"name":"图案·星点","params":{"angleFollow":0.5,"angleJitter":35,"flow":1,"glow":0.25,"opacity":1,"scatter":0.12,"sizeJitter":0.3,"softness":0.08,"spacing":1.15}}],"id":"builtin-presets","name":"内置画笔预设","schema":"drawbrush/1","version":"1.0.0"})BRUSH";
  // PERF-A: parse the embedded pack once per process; it was
  // re-parsed on every brush-layer evaluation.
  static const Json kPack = [] {
    Json pack;
    ParseJson(kPackJson, &pack, nullptr);
    return pack;
  }();
  return kPack;
}

namespace {
// Borrowed preset definitions (no per-evaluation deep copy).
const std::vector<Json>& BrushPresetsRef() {
  static const std::vector<Json> kPresets = BrushPresets();
  return kPresets;
}
}  // namespace

std::vector<Json> BrushPresets() {
  const Json pack = BrushPresetPack();
  std::vector<Json> out;
  if (const Json* brushes = pack.Get("brushes");
      brushes && brushes->IsArr())
    out = brushes->arr;
  return out;
}

namespace {

bool BrushFail(std::string* error, const std::string& code,
               const std::string& what) {
  if (error) *error = code + ": " + what;
  return false;
}

// Shape flattening, drawlib flatten_shape口径 (no repeated
// last point; open path keeps its final anchor).
std::vector<Point> FlattenBrushShape(const Json& shape) {
  const std::string type = shape.Text("type");
  if (type == "ellipse") {
    Rect r;
    if (!RectOf(shape.Get("rect"), &r)) return {};
    std::vector<Point> out;
    for (int i = 0; i < 288; ++i) {
      const double a = 6.283185307179586 * i / 288.0;
      out.push_back({r.x + r.w / 2 + r.w / 2 * std::cos(a),
                     r.y + r.h / 2 + r.h / 2 * std::sin(a)});
    }
    return out;
  }
  if (type == "roundRect" || type == "roundedRect") {
    Rect r;
    if (!RectOf(shape.Get("rect"), &r)) return {};
    const double rad = std::min(
        shape.Num("radius", shape.Num("cornerRadius", 0)),
        std::min(r.w, r.h) / 2.0);
    const double corners[4][3] = {
        {r.x + r.w - rad, r.y + rad, -90},
        {r.x + r.w - rad, r.y + r.h - rad, 0},
        {r.x + rad, r.y + r.h - rad, 90},
        {r.x + rad, r.y + rad, 180}};
    std::vector<Point> out;
    for (const auto& corner : corners)
      for (int i = 0; i <= 48; ++i) {
        const double a =
            (corner[2] + 90.0 * i / 48.0) * 3.14159265358979 / 180.0;
        out.push_back({corner[0] + rad * std::cos(a),
                       corner[1] + rad * std::sin(a)});
      }
    return out;
  }
  const Json* anchors = shape.Get("anchors");
  if (!anchors || !anchors->IsArr() || anchors->arr.empty())
    return {};
  std::vector<Point> pts;
  for (const Json& a : anchors->arr) {
    double x = 0, y = 0;
    if (!PairOf(&a, &x, &y)) return {};
    pts.push_back({x, y});
  }
  const Json* handles = shape.Get("handles");
  auto handle_of = [&](std::size_t i, int which, Point fallback,
                       bool* present) {
    *present = false;
    if (!handles || !handles->IsArr() || i >= handles->arr.size())
      return fallback;
    const Json& entry = handles->arr[i];
    if (!entry.IsArr() ||
        which >= static_cast<int>(entry.arr.size()))
      return fallback;
    double x = 0, y = 0;
    if (!PairOf(&entry.arr[static_cast<std::size_t>(which)], &x, &y))
      return fallback;
    *present = true;
    return Point{x, y};
  };
  const bool closed = shape.BoolOr("closed", true);
  const std::size_t n = pts.size();
  const std::size_t segments = closed ? n : (n > 0 ? n - 1 : 0);
  std::vector<Point> out;
  for (std::size_t i = 0; i < segments; ++i) {
    const Point p0 = pts[i];
    const Point p3 = pts[(i + 1) % n];
    bool has_out = false, has_in = false;
    const Point p1 = handle_of(i, 1, p0, &has_out);
    const Point p2 = handle_of((i + 1) % n, 0, p3, &has_in);
    const int steps = (has_out || has_in) ? 64 : 1;
    for (int s = 0; s < steps; ++s)
      out.push_back(Cubic(p0, p1, p2, p3,
                          static_cast<double>(s) / steps));
  }
  if (!closed && n > 0) out.push_back(pts.back());
  return out;
}

bool ValidateBrushTipShape(const Json& shape, std::string* error) {
  const std::string type = shape.Text("type");
  if (type != "path" && type != "roundRect" &&
      type != "roundedRect" && type != "ellipse")
    return BrushFail(error, "bad-brush-tip",
                     "笔尖形状类型须为 path/roundRect/ellipse：" +
                         type);
  if (type == "path" && !shape.BoolOr("closed", true))
    return BrushFail(error, "bad-brush-tip", "笔尖路径须闭合");
  const std::vector<Point> pts = FlattenBrushShape(shape);
  if (pts.empty())
    return BrushFail(error, "bad-brush-tip", "笔尖形状为空");
  double min_x = pts[0].x, max_x = pts[0].x;
  double min_y = pts[0].y, max_y = pts[0].y;
  for (const Point pt : pts) {
    min_x = std::min(min_x, pt.x);
    max_x = std::max(max_x, pt.x);
    min_y = std::min(min_y, pt.y);
    max_y = std::max(max_y, pt.y);
  }
  if (max_x - min_x <= 0 || max_y - min_y <= 0)
    return BrushFail(error, "bad-brush-tip",
                     "笔尖包围盒宽高须为正");
  if (min_x < -2 || max_x > 2 || min_y < -2 || max_y > 2)
    return BrushFail(
        error, "bad-brush-tip",
        "笔尖坐标须在单位空间 -2..2（原点中心，1 单位 = size）");
  return true;
}

bool BrushIdValid(const std::string& id) {
  if (id.empty()) return false;
  for (const char c : id) {
    const bool ok = (c >= 'a' && c <= 'z') ||
                    (c >= 'A' && c <= 'Z') ||
                    (c >= '0' && c <= '9') || c == '-' || c == '_';
    if (!ok) return false;
  }
  return true;
}

}  // namespace

bool ValidateBrushParams(const Json& params, std::string* error) {
  if (!params.IsObj())
    return BrushFail(error, "bad-brush-params",
                     "画笔 params 须为对象");
  for (const auto& [key, value] : params.obj) {
    const BrushParamSpec* spec = FindBrushParam(key);
    if (!spec)
      return BrushFail(error, "unknown-brush-param",
                       "未知画笔参数：" + key);
    if (value.kind != Json::Kind::Num ||
        !std::isfinite(value.num) || value.num < spec->lo ||
        value.num > spec->hi ||
        (spec->integer &&
         value.num != std::floor(value.num)))
      return BrushFail(error, "bad-brush-param",
                       "画笔参数 " + key + " 越界");
  }
  const double taper =
      params.Num("taperStart") + params.Num("taperEnd");
  if (taper > 1.0)
    return BrushFail(error, "bad-brush-taper",
                     "taperStart+taperEnd 须不大于 1");
  return true;
}

bool ValidateBrushDefinition(const Json& def, std::string* error) {
  if (!def.IsObj())
    return BrushFail(error, "bad-brush", "画笔定义须为对象");
  if (!BrushIdValid(def.Text("id")))
    return BrushFail(error, "bad-brush-id",
                     "画笔 id 不合规：" + def.Text("id"));
  if (def.Text("name").empty())
    return BrushFail(error, "bad-brush-name",
                     "画笔须含显示名 name");
  const bool has_tip = def.Get("tipPath") != nullptr;
  const bool has_motif = def.Get("motif") != nullptr;
  if (has_tip == has_motif)
    return BrushFail(error, "bad-brush-tip",
                     "画笔须恰有 tipPath 或 motif 之一");
  if (has_tip && !ValidateBrushTipShape(*def.Get("tipPath"), error))
    return false;
  if (has_motif) {
    const Json* motif = def.Get("motif");
    const Json* paths =
        motif->IsObj() ? motif->Get("paths") : nullptr;
    if (!paths || !paths->IsArr() || paths->arr.empty())
      return BrushFail(error, "bad-brush-motif",
                       "motif 须含非空 paths 子形数组");
    for (const Json& sub : paths->arr)
      if (!ValidateBrushTipShape(sub, error)) return false;
  }
  if (const Json* params = def.Get("params"))
    return ValidateBrushParams(*params, error);
  return true;
}

bool ValidateBrushPack(const Json& pack, std::string* error) {
  if (!pack.IsObj())
    return BrushFail(error, "brush-pack-not-object",
                     "画笔包须为对象");
  if (pack.Text("schema") != "drawbrush/1")
    return BrushFail(error, "bad-brush-pack-schema",
                     "画笔包 schema 须为 drawbrush/1，实际 " +
                         pack.Text("schema"));
  for (const char* field : {"id", "name", "version"})
    if (pack.Text(field).empty())
      return BrushFail(error, "missing-field",
                       std::string("画笔包缺 ") + field);
  const Json* brushes = pack.Get("brushes");
  if (!brushes || !brushes->IsArr() || brushes->arr.empty())
    return BrushFail(error, "bad-brush-pack-brushes",
                     "画笔包须含非空 brushes 数组");
  std::vector<std::string> seen;
  for (const Json& brush : brushes->arr) {
    const std::string id = brush.Text("id");
    if (!id.empty() &&
        std::find(seen.begin(), seen.end(), id) != seen.end())
      return BrushFail(error, "duplicate-brush",
                       "画笔 id 重复：" + id);
    seen.push_back(id);
    if (!ValidateBrushDefinition(brush, error)) return false;
  }
  return true;
}

Json MakeBrushPack(const std::vector<Json>& brushes,
                   const std::string& pack_id,
                   const std::string& name) {
  return Json::ObjOf({
      {"brushes", Json::ArrOf(brushes)},
      {"id", Json::StrOf(pack_id)},
      {"name", Json::StrOf(name)},
      {"schema", Json::StrOf("drawbrush/1")},
      {"version", Json::StrOf("1.0.0")},
  });
}

bool MergeBrushPackInto(Json* library, const Json& pack,
                        bool replace, std::string* error,
                        int* added) {
  if (!ValidateBrushPack(pack, error)) return false;
  if (!library->IsObj()) *library = Json::ObjOf({});
  Json merged = *library;
  Json* brushes = merged.GetMut("brushes");
  if (!brushes || !brushes->IsArr()) {
    merged.Set("brushes", Json::ArrOf({}));
    brushes = merged.GetMut("brushes");
  }
  int count = 0;
  for (const Json& brush : pack.Get("brushes")->arr) {
    const std::string id = brush.Text("id");
    Json* existing = nullptr;
    for (Json& entry : brushes->arr)
      if (entry.Text("id") == id) existing = &entry;
    if (existing) {
      if (!replace)
        return BrushFail(error, "duplicate-brush",
                         "画笔 id 已存在：" + id +
                             "（replace 为真才替换）");
      *existing = brush;
    } else {
      brushes->arr.push_back(brush);
    }
    ++count;
  }
  *library = std::move(merged);
  if (added) *added = count;
  return true;
}

bool NormalizeBrushTip(const std::vector<Point>& points,
                       Json* tip_shape, std::string* error) {
  // Decimate jitter, then arc-length resample the closed
  // outline (hand-drawn sampling口径) before normalizing.
  std::vector<Point> dec;
  for (const Point pt : points)
    if (dec.empty() ||
        std::hypot(pt.x - dec.back().x, pt.y - dec.back().y) >=
            1.5)
      dec.push_back(pt);
  if (dec.size() > 1 &&
      std::hypot(dec.front().x - dec.back().x,
                 dec.front().y - dec.back().y) < 3.0)
    dec.pop_back();
  if (dec.size() < 3)
    return BrushFail(error, "bad-brush-tip",
                     "笔尖轮廓点太少（须画闭合形状）");
  double min_x = dec[0].x, max_x = dec[0].x;
  double min_y = dec[0].y, max_y = dec[0].y;
  for (const Point pt : dec) {
    min_x = std::min(min_x, pt.x);
    max_x = std::max(max_x, pt.x);
    min_y = std::min(min_y, pt.y);
    max_y = std::max(max_y, pt.y);
  }
  const double w = max_x - min_x;
  const double h = max_y - min_y;
  if (w <= 0 || h <= 0)
    return BrushFail(error, "bad-brush-tip",
                     "笔尖包围盒宽高须为正（不能是一条线）");
  const std::size_t count =
      std::min<std::size_t>(48, std::max<std::size_t>(8, dec.size()));
  const std::vector<Point> outline = ResampleClosed(dec, count);
  const double cx = (min_x + max_x) / 2.0;
  const double cy = (min_y + max_y) / 2.0;
  const double scale = 1.0 / std::max(w, h);
  std::vector<Json> anchors;
  for (const Point pt : outline)
    anchors.push_back(Json::ArrOf(
        {Json::NumOf(Round3((pt.x - cx) * scale)),
         Json::NumOf(Round3((pt.y - cy) * scale))}));
  *tip_shape = Json::ObjOf({
      {"anchors", Json::ArrOf(std::move(anchors))},
      {"closed", Json::BoolOf(true)},
      {"type", Json::StrOf("path")},
  });
  return true;
}

namespace {

// Resolved brush parameters: defaults < definition < layer.
std::map<std::string, double> ResolveBrushParams(
    const Json& def, const Json* layer_params) {
  std::map<std::string, double> params;
  for (const BrushParamSpec& spec : BrushParams())
    params[spec.name] = spec.def;
  auto apply = [&](const Json* table) {
    if (!table || !table->IsObj()) return;
    for (const auto& [key, value] : table->obj)
      if (value.kind == Json::Kind::Num && params.count(key))
        params[key] = value.num;
  };
  apply(def.Get("params"));
  apply(layer_params);
  return params;
}

std::uint32_t BrushSeed(const std::string& layer_id,
                        const Json& def, const Json& brush,
                        double size,
                        const std::map<std::string, double>& params) {
  if (const Json* seed = brush.Get("seed");
      seed && seed->kind == Json::Kind::Num) {
    const auto given =
        static_cast<std::uint32_t>(static_cast<long long>(seed->num));
    return given ? given : 0x9E3779B9u;
  }
  std::string text = layer_id + "|" + def.Text("id");
  char buf[64];
  std::snprintf(buf, sizeof(buf), "|%.6g", size);
  text += buf;
  for (const BrushParamSpec& spec : BrushParams()) {
    std::snprintf(buf, sizeof(buf), "|%.6g",
                  params.at(spec.name));
    text += buf;
  }
  std::uint32_t state = 2166136261u;
  for (const unsigned char byte : text)
    state = (state ^ byte) * 16777619u;
  return state ? state : 0x9E3779B9u;
}

// PERF-A: sample series extracted once per stroke (was rebuilt
// by scanning every sample for every stamp, twice).  Lookup
// keeps the original semantics exactly: front/back clamps and
// the first segment containing u; a monotonic series (the
// editor writes strictly increasing `at`) uses a forward
// cursor since stamp u increases, anything else falls back to
// the original linear scan over the extracted points.
struct BrushSeries {
  std::vector<std::pair<double, double>> pts;
  bool monotonic = true;
  std::size_t cursor = 0;
};

BrushSeries ExtractBrushSeries(const Json* samples,
                               const char* key) {
  BrushSeries series;
  if (!samples || !samples->IsArr()) return series;
  series.pts.reserve(samples->arr.size());
  for (const Json& sample : samples->arr) {
    const Json* at = sample.Get("at");
    const Json* value = sample.Get(key);
    if (at && at->kind == Json::Kind::Num && value &&
        value->kind == Json::Kind::Num) {
      if (!series.pts.empty() &&
          at->num < series.pts.back().first)
        series.monotonic = false;
      series.pts.push_back({at->num, value->num});
    }
  }
  return series;
}

double BrushSeriesAt(BrushSeries* series, double u,
                     double fallback) {
  const auto& pts = series->pts;
  if (pts.empty()) return fallback;
  if (u <= pts.front().first) return pts.front().second;
  if (u >= pts.back().first) return pts.back().second;
  std::size_t begin = 0;
  if (series->monotonic) {
    while (series->cursor + 1 < pts.size() &&
           pts[series->cursor + 1].first < u)
      ++series->cursor;
    begin = series->cursor;
  }
  for (std::size_t i = begin; i + 1 < pts.size(); ++i) {
    if (u < pts[i].first || u > pts[i + 1].first) continue;
    const double span = pts[i + 1].first - pts[i].first;
    if (span == 0) return pts[i].second;
    return pts[i].second +
           (pts[i + 1].second - pts[i].second) *
               (u - pts[i].first) / span;
  }
  return pts.back().second;
}

struct BrushStampOut {
  int index = 0;
  Point center;
  double size = 0.0;
  double angle = 0.0;
  std::vector<std::vector<Point>> paths;  // design units
};

// Stamp one brush stroke (design units).  False with a named
// error (brush-stamp-overflow / bad-brush-*) instead of
// truncating; the preview then draws nothing for the layer.
bool ComputeBrushStamps(const std::string& layer_id,
                        const Json& def, const Json& brush,
                        const std::vector<Point>& stroke,
                        bool closed,
                        std::vector<BrushStampOut>* out,
                        std::map<std::string, double>* params_out,
                        std::string* error) {
  const double size = brush.Num("size", 16.0);
  if (!(size > 0) || size > 512)
    return BrushFail(error, "bad-brush-size",
                     "brush.size 须在 (0,512]");
  const std::map<std::string, double> params =
      ResolveBrushParams(def, brush.Get("params"));
  if (params_out) *params_out = params;
  if (params.at("taperStart") + params.at("taperEnd") > 1.0)
    return BrushFail(error, "bad-brush-taper",
                     "taperStart+taperEnd 大于 1");
  std::vector<std::vector<Point>> outlines;
  if (const Json* tip = def.Get("tipPath")) {
    outlines.push_back(
        ResampleClosed(FlattenBrushShape(*tip), 32));
  } else if (const Json* motif = def.Get("motif");
             motif && motif->IsObj()) {
    if (const Json* paths = motif->Get("paths");
        paths && paths->IsArr())
      for (const Json& sub : paths->arr)
        outlines.push_back(
            ResampleClosed(FlattenBrushShape(sub), 32));
  }
  if (outlines.empty() || stroke.empty())
    return BrushFail(error, "bad-brush-tip", "笔尖或笔画为空");
  struct Seg {
    Point a, b;
    double len;
  };
  std::vector<Seg> segs;
  double total = 0.0;
  const std::size_t seg_count =
      closed ? stroke.size()
             : (stroke.size() > 0 ? stroke.size() - 1 : 0);
  for (std::size_t i = 0; i < seg_count; ++i) {
    const Point a = stroke[i];
    const Point b = stroke[(i + 1) % stroke.size()];
    const double len = std::hypot(b.x - a.x, b.y - a.y);
    segs.push_back({a, b, len});
    total += len;
  }
  const double step = params.at("spacing") * size;
  std::vector<double> positions;
  if (total == 0) {
    positions = {0.0};
  } else {
    const long long count =
        static_cast<long long>(total / step);
    for (long long i = 0; i <= count; ++i)
      positions.push_back(static_cast<double>(i) * step);
    if (total - positions.back() > 1e-9)
      positions.push_back(total);
  }
  const long long stamp_count =
      static_cast<long long>(params.at("stampCount"));
  if (static_cast<long long>(positions.size()) * stamp_count >
      10000)
    return BrushFail(error, "brush-stamp-overflow",
                     "笔画盖印数超上限 10000（加大 spacing "
                     "或减小 size）");
  const Json* samples = brush.Get("samples");
  BrushSeries speed_series = ExtractBrushSeries(samples, "speed");
  BrushSeries pressure_series =
      ExtractBrushSeries(samples, "pressure");
  // PERF-A: resolve params to locals once; the stamp loop used
  // std::map<std::string,double>::at (string hash/compare) for
  // every field of every stamp.
  const double p_scatter = params.at("scatter");
  const double p_angle_follow = params.at("angleFollow");
  const double p_base_angle = params.at("baseAngle");
  const double p_angle_jitter = params.at("angleJitter");
  const double p_size_jitter = params.at("sizeJitter");
  const double p_taper_start = params.at("taperStart");
  const double p_taper_end = params.at("taperEnd");
  const double p_speed_width = params.at("speedWidth");
  const double p_pressure_width = params.at("pressureWidth");
  std::uint32_t state =
      BrushSeed(layer_id, def, brush, size, params);
  auto draw = [&]() {
    state = 1664525u * state + 1013904223u;
    return static_cast<double>(state) / 4294967296.0;
  };
  std::size_t seg_idx = 0;
  double acc = 0.0;
  int index = 0;
  const double kDeg = 180.0 / 3.14159265358979;
  const double kRad = 3.14159265358979 / 180.0;
  for (const double s : positions) {
    while (seg_idx + 1 < segs.size() &&
           acc + segs[seg_idx].len < s) {
      acc += segs[seg_idx].len;
      ++seg_idx;
    }
    Point at = stroke.front();
    double tangent = p_base_angle;
    if (!segs.empty()) {
      const Seg& seg = segs[seg_idx];
      const double t =
          seg.len == 0
              ? 0.0
              : std::clamp((s - acc) / seg.len, 0.0, 1.0);
      at = {seg.a.x + (seg.b.x - seg.a.x) * t,
            seg.a.y + (seg.b.y - seg.a.y) * t};
      if (seg.len > 0)
        tangent =
            std::atan2(seg.b.y - seg.a.y, seg.b.x - seg.a.x) *
            kDeg;
    }
    const double u = total == 0 ? 0.0 : s / total;
    double taper = 1.0;
    if (p_taper_start > 0)
      taper = std::min(
          taper, std::sqrt(std::min(
                     1.0, u / p_taper_start)));
    if (p_taper_end > 0)
      taper = std::min(
          taper, std::sqrt(std::min(
                     1.0, (1.0 - u) / p_taper_end)));
    const double speed =
        BrushSeriesAt(&speed_series, u, 0.0);
    const double pressure =
        BrushSeriesAt(&pressure_series, u, 1.0);
    const double speed_factor =
        1.0 - p_speed_width * 0.7 *
                  std::clamp(speed / 800.0, 0.0, 1.0);
    const double pressure_factor =
        (1.0 - p_pressure_width) + p_pressure_width *
            std::clamp(pressure, 0.0, 1.0);
    double delta = std::fmod(
        tangent - p_base_angle + 180.0, 360.0);
    if (delta < 0) delta += 360.0;
    delta -= 180.0;
    const double follow_angle =
        p_base_angle + delta * p_angle_follow;
    const double tx = std::cos(tangent * kRad);
    const double ty = std::sin(tangent * kRad);
    for (long long k = 0; k < stamp_count; ++k) {
      const double r_along = draw();
      const double r_perp = draw();
      const double r_size = draw();
      const double r_angle = draw();
      const double off_along =
          (r_along * 2 - 1) * p_scatter * size;
      const double off_perp =
          (r_perp * 2 - 1) * p_scatter * size;
      const Point center{at.x + tx * off_along - ty * off_perp,
                         at.y + ty * off_along + tx * off_perp};
      double factor = taper * speed_factor * pressure_factor *
                      (1.0 + (r_size * 2 - 1) *
                                 p_size_jitter);
      factor = std::clamp(factor, 0.02, 4.0);
      const double stamp_size = size * factor;
      const double angle =
          follow_angle +
          (r_angle * 2 - 1) * p_angle_jitter;
      const double ca = std::cos(angle * kRad);
      const double sa = std::sin(angle * kRad);
      BrushStampOut stamp;
      stamp.index = index++;
      stamp.center = center;
      stamp.size = stamp_size;
      stamp.angle = angle;
      for (const std::vector<Point>& outline : outlines) {
        std::vector<Point> path;
        path.reserve(outline.size());
        for (const Point pt : outline)
          path.push_back(
              {center.x + (pt.x * ca - pt.y * sa) * stamp_size,
               center.y + (pt.x * sa + pt.y * ca) * stamp_size});
        stamp.paths.push_back(std::move(path));
      }
      out->push_back(std::move(stamp));
    }
  }
  return true;
}

}  // namespace

namespace {

// Per-layer keyframe override at `progress` from the appear
// animation: seed point / rest flag / opacity, interpolated.
struct KeyframeState {
  bool has_shape = false;
  bool seed = false;
  Point seed_point;
  double opacity = -1;  // -1 = untouched
};

KeyframeState KeyframeAt(const Json& component,
                         const std::string& layer_id,
                         double progress) {
  KeyframeState result;
  const Json* animations = component.Get("animations");
  if (!animations || !animations->IsArr() || animations->arr.empty())
    return result;
  const Json* chosen = nullptr;
  for (const Json& anim : animations->arr) {
    const std::string target =
        anim.Text("layer", anim.Text("target"));
    if (target.empty() || target == layer_id) {
      chosen = &anim;
      if (anim.Text("id") == "appear" ||
          anim.Text("trigger") == "appear")
        break;
    }
  }
  if (!chosen) return result;
  const Json* keyframes = chosen->Get("keyframes");
  if (!keyframes || !keyframes->IsArr() || keyframes->arr.empty())
    return result;
  struct Frame {
    double at;
    const Json* layer;  // per-layer override or nullptr
  };
  // PERF-A: stack buffer (keyframes are a handful); heap only
  // past 16.  Was a heap vector + sort per layer per Evaluate.
  Frame stack_frames[16];
  std::vector<Frame> heap_frames;
  std::size_t frame_count = 0;
  for (const Json& kf : keyframes->arr) {
    const Json* layer = nullptr;
    if (const Json* layers = kf.Get("layers"))
      layer = layers->Get(layer_id.c_str());
    if (!layer && (kf.Get("seed") || kf.Get("shape") ||
                   kf.Get("rest")))
      layer = &kf;
    if (frame_count < 16)
      stack_frames[frame_count] = {kf.Num("at", 0), layer};
    else {
      if (heap_frames.empty())
        heap_frames.assign(stack_frames, stack_frames + 16);
      heap_frames.push_back({kf.Num("at", 0), layer});
    }
    ++frame_count;
  }
  Frame* frames_data =
      heap_frames.empty() ? stack_frames : heap_frames.data();
  std::stable_sort(frames_data, frames_data + frame_count,
                   [](const Frame& a, const Frame& b) {
                     return a.at < b.at;
                   });
  const auto frames_at = [&](std::size_t i) -> const Frame& {
    return frames_data[i];
  };
  auto read = [](const Json* layer, KeyframeState* state) {
    if (!layer) return;
    const Json* shape = layer->Get("shape");
    const Json* seed = layer->Get("seed");
    if (!seed && shape) seed = shape->Get("seed");
    double x = 0, y = 0;
    if (PairOf(seed, &x, &y)) {
      state->has_shape = true;
      state->seed = true;
      state->seed_point = {x, y};
    } else if (layer->BoolOr("rest") ||
               (shape && shape->BoolOr("rest"))) {
      state->has_shape = true;
      state->seed = false;
    }
    if (const Json* opacity = layer->Get("opacity");
        opacity && opacity->kind == Json::Kind::Num)
      state->opacity = opacity->num;
  };
  if (progress <= frames_at(0).at) {
    read(frames_at(0).layer, &result);
    return result;
  }
  if (progress >= frames_at(frame_count - 1).at) {
    read(frames_at(frame_count - 1).layer, &result);
    return result;
  }
  for (std::size_t k = 0; k + 1 < frame_count; ++k) {
    if (progress < frames_at(k).at || progress > frames_at(k + 1).at)
      continue;
    KeyframeState a, b;
    read(frames_at(k).layer, &a);
    read(frames_at(k + 1).layer, &b);
    const double span = frames_at(k + 1).at - frames_at(k).at;
    const double t =
        span < 1e-9 ? 1.0 : (progress - frames_at(k).at) / span;
    // Shape interpolation itself happens on resampled points in
    // Evaluate; here report the segment via a synthetic state:
    // seed weight is carried in seed_point interpolation done by
    // the caller through ShapePointsAt.  Opacity lerps here.
    result = a;
    result.has_shape = a.has_shape || b.has_shape;
    if (a.opacity >= 0 && b.opacity >= 0)
      result.opacity = a.opacity + (b.opacity - a.opacity) * t;
    else if (b.opacity >= 0)
      result.opacity = b.opacity;
    return result;
  }
  return result;
}

// Resampled shape points at progress: rest points lerped toward
// the seed point by the keyframe segment weight.
std::vector<Point> ShapePointsAt(const Json& component,
                                 const Json& layer,
                                 double progress) {
  const std::vector<Point> rest =
      ResampleClosed(LayerPolygon(layer), 64);
  if (rest.empty() || progress >= 1.0) return rest;
  const std::string layer_id = layer.Text("id");
  const Json* animations = component.Get("animations");
  if (!animations || !animations->IsArr()) return rest;
  for (const Json& anim : animations->arr) {
    const Json* keyframes = anim.Get("keyframes");
    if (!keyframes || !keyframes->IsArr()) continue;
    struct Frame {
      double at;
      bool has_seed;
      Point seed;
      bool rest;
    };
    std::vector<Frame> frames;
    frames.reserve(keyframes->arr.size());
    for (const Json& kf : keyframes->arr) {
      const Json* entry = nullptr;
      if (const Json* layers = kf.Get("layers"))
        entry = layers->Get(layer_id.c_str());
      if (!entry) entry = &kf;
      const Json* shape = entry->Get("shape");
      const Json* seed = entry->Get("seed");
      if (!seed && shape) seed = shape->Get("seed");
      double x = 0, y = 0;
      Frame frame{kf.Num("at", 0), PairOf(seed, &x, &y), {x, y},
                  entry->BoolOr("rest") ||
                      (shape && shape->BoolOr("rest"))};
      if (frame.has_seed || frame.rest) frames.push_back(frame);
    }
    if (frames.empty()) continue;
    std::stable_sort(frames.begin(), frames.end(),
                     [](const Frame& a, const Frame& b) {
                       return a.at < b.at;
                     });
    auto points_of = [&](const Frame& frame) {
      return frame.has_seed
                 ? std::vector<Point>(64, frame.seed)
                 : rest;
    };
    // PERF-A lerp without materialising both sides.
    auto lerp_points = [&](const Frame& a, const Frame& b,
                           double t) {
      std::vector<Point> out(64);
      for (std::size_t j = 0; j < 64; ++j) {
        const Point pa = a.has_seed ? a.seed : rest[j];
        const Point pb = b.has_seed ? b.seed : rest[j];
        out[j] = {pa.x + (pb.x - pa.x) * t,
                  pa.y + (pb.y - pa.y) * t};
      }
      return out;
    };
    if (progress <= frames.front().at)
      return points_of(frames.front());
    if (progress >= frames.back().at)
      return points_of(frames.back());
    for (std::size_t k = 0; k + 1 < frames.size(); ++k) {
      if (progress < frames[k].at || progress > frames[k + 1].at)
        continue;
      const double span = frames[k + 1].at - frames[k].at;
      const double t =
          span < 1e-9 ? 1.0 : (progress - frames[k].at) / span;
      return lerp_points(frames[k], frames[k + 1], t);
    }
    return rest;
  }
  return rest;
}

const Json* StateOverride(const Json& component,
                          const std::string& state,
                          const std::string& layer_id) {
  if (state.empty() || state == "normal") return nullptr;
  const Json* overrides = component.Get("stateOverrides");
  if (!overrides) return nullptr;
  const Json* by_state = overrides->Get(state.c_str());
  if (!by_state) return nullptr;
  if (const Json* layers = by_state->Get("layers"))
    return layers->Get(layer_id.c_str());
  return by_state->Get(layer_id.c_str());
}

std::string PropertyDefault(const Json& component,
                            const std::string& id) {
  const Json* props = component.Get("properties");
  if (!props || !props->IsArr()) return "";
  for (const Json& prop : props->arr)
    if (prop.Text("id") == id)
      return prop.Text("default");
  return "";
}

double TextFontSize(const Scene& scene, const Json& layer) {
  if (const Json* size = layer.Get("fontSize");
      size && size->kind == Json::Kind::Num)
    return size->num;
  const std::string style = layer.Text("style");
  if (!style.empty()) {
    if (const Json* styles = scene.envelope.Get("textStyles"))
      if (const Json* entry = styles->Get(style.c_str()))
        return entry->Num("fontSize", 15);
    if (const Json* styles = scene.component.Get("textStyles"))
      if (const Json* entry = styles->Get(style.c_str()))
        return entry->Num("fontSize", 15);
  }
  return 15;
}

}  // namespace

// -------------------------------------------------- P1 evaluation
// Recursive evaluator: base < variant < state < instance
// override < animation.  A Frame maps one component's design
// coordinates to output coordinates (preview size at the root,
// instance rect for nested components); per-layer constraints
// (anchor/stretch) refine the mapping when target != design.
namespace {

struct Frame {
  double dw = 1, dh = 1;  // design size
  double tw = 1, th = 1;  // target size
  double ox = 0, oy = 0;  // target origin
};

double MapAxis(double v, double design, double target,
               const Json* constraints, bool x_axis) {
  const double delta = target - design;
  if (constraints && constraints->IsObj()) {
    const Json* stretch =
        constraints->Get(x_axis ? "stretchX" : "stretchY");
    double a = 0, b = 0;
    if (PairOf(stretch, &a, &b) && b > a) {
      if (v <= a) return v;
      if (v >= b) return v + delta;
      return a + (v - a) * ((b - a) + delta) / (b - a);
    }
    if (const Json* anchor = constraints->Get("anchor");
        anchor && anchor->IsObj()) {
      const bool lo = anchor->BoolOr(x_axis ? "left" : "top");
      const bool hi = anchor->BoolOr(x_axis ? "right" : "bottom");
      if (lo && hi) return design > 0 ? v * target / design : v;
      if (lo) return v;
      if (hi) return v + delta;
      return v + delta / 2.0;  // unanchored: centre-follow
    }
  }
  return design > 0 ? v * target / design : v;
}

Point MapPoint(const Frame& f, const Json* constraints, Point p) {
  return {f.ox + MapAxis(p.x, f.dw, f.tw, constraints, true),
          f.oy + MapAxis(p.y, f.dh, f.th, constraints, false)};
}

Rect MapRect(const Frame& f, const Json* constraints, Rect r) {
  const Point a = MapPoint(f, constraints, {r.x, r.y});
  const Point b = MapPoint(f, constraints, {r.x + r.w, r.y + r.h});
  return {a.x, a.y, b.x - a.x, b.y - a.y};
}

std::vector<Point> MapPoints(const Frame& f,
                             const Json* constraints,
                             const std::vector<Point>& pts) {
  std::vector<Point> out;
  out.reserve(pts.size());
  for (const Point& p : pts) out.push_back(MapPoint(f, constraints, p));
  return out;
}

std::vector<Point> RectPolygon(Rect r) {
  return {{r.x, r.y}, {r.x + r.w, r.y}, {r.x + r.w, r.y + r.h},
          {r.x, r.y + r.h}};
}

const char* kStateOrder[] = {"normal",   "hover",    "focused",
                             "pressed",  "selected", "expanded",
                             "disabled"};

std::vector<std::string> CanonicalStates(
    const EvalOptions& options) {
  std::vector<std::string> wanted = options.states;
  if (wanted.empty() && !options.state.empty())
    wanted.push_back(options.state);
  std::vector<std::string> out;
  for (const char* name : kStateOrder)
    if (std::find(wanted.begin(), wanted.end(), name) !=
        wanted.end())
      out.push_back(name);
  for (const std::string& name : wanted)  // unknown states last
    if (std::find(out.begin(), out.end(), name) == out.end())
      out.push_back(name);
  return out;
}

void MergeOverride(Json* layer, const Json* override) {
  if (!override || !override->IsObj()) return;
  for (const auto& [key, value] : override->obj) {
    if (key == "layers") continue;  // wrapper form, not a field
    // Paint override replaces the paint whole, but a stroke
    // override without width/style keeps the base values
    // (drawlib _apply_override口径).
    if (key == "stroke" && value.IsObj() &&
        (value.Get("token") || value.Get("color") ||
         value.Get("gradient") || value.Get("backdrop"))) {
      Json merged = value;
      if (const Json* base = layer->Get("stroke");
          base && base->IsObj())
        for (const char* keep :
             {"width", "dash", "cap", "join", "align"})
          if (!merged.Get(keep) && base->Get(keep))
            merged.Set(keep, *base->Get(keep));
      layer->Set(key, std::move(merged));
      continue;
    }
    layer->Set(key, value);
  }
}

// C4 gradient fields of a paint into a command: stops
// resolved, radial centre/radius from the points bbox
// (model centre bbox-relative, radius long-side fraction).
void FillGradientFields(
    const std::map<std::string, long long>& tokens,
    const Json& gradient,
                        const std::vector<Point>& points,
                        double opacity, DrawCmd* cmd) {
  cmd->gradient_angle = gradient.Num("angle");
  if (const Json* stops = gradient.Get("stops");
      stops && stops->IsArr())
    for (const Json& stop : stops->arr) {
      long long argb = 0;
      if (ResolvePaint(&stop, tokens, &argb))
        cmd->stops.push_back(
            {stop.Num("at"), WithAlpha(argb, opacity)});
    }
  if (gradient.Text("type", "linear") == "radial" &&
      !points.empty()) {
    double min_x = points[0].x, max_x = points[0].x;
    double min_y = points[0].y, max_y = points[0].y;
    for (const Point pt : points) {
      min_x = std::min(min_x, pt.x);
      max_x = std::max(max_x, pt.x);
      min_y = std::min(min_y, pt.y);
      max_y = std::max(max_y, pt.y);
    }
    double rel_x = 0.5, rel_y = 0.5;
    PairOf(gradient.Get("center"), &rel_x, &rel_y);
    cmd->gradient_radial = true;
    cmd->gradient_center = {min_x + rel_x * (max_x - min_x),
                            min_y + rel_y * (max_y - min_y)};
    cmd->gradient_radius =
        gradient.Num("radius", 0.5) *
        std::max(max_x - min_x, max_y - min_y);
  }
}

// PERF-A: returns &layer (borrowed) when no override touches
// it; only then is *owned materialised and merged into.  The
// merge order/semantics are unchanged.
const Json& EffectiveLayer(
    const Json& component, const Json& layer,
    const std::map<std::string, std::string>& variants,
    const std::vector<std::string>& states,
    const Json* instance_override, Json* owned) {
  const std::string_view id = TextView(layer, "id");
  // Collect applicable overrides first (pointers only).
  const Json* by_axis = component.Get("variantOverrides");
  const bool has_variants =
      by_axis && by_axis->IsObj() && !by_axis->obj.empty();
  const Json* state_overrides = component.Get("stateOverrides");
  const bool has_states = state_overrides &&
                          state_overrides->IsObj() &&
                          !state_overrides->obj.empty();
  if (!has_variants && !has_states && !instance_override)
    return layer;
  std::vector<const Json*> applicable;
  if (has_variants) {
    // Variant axes: declared default when unselected.
    std::map<std::string, std::string> selected = variants;
    if (const Json* axes = component.Get("variantAxes");
        axes && axes->IsArr())
      for (const Json& axis : axes->arr) {
        const std::string axis_id = axis.Text("id");
        if (!axis_id.empty() && !selected.count(axis_id) &&
            !axis.Text("default").empty())
          selected[axis_id] = axis.Text("default");
      }
    for (const auto& [axis_id, value] : selected)
      if (const Json* by_value = by_axis->Get(axis_id.c_str()))
        if (const Json* by_layer = by_value->Get(value.c_str()))
          if (const Json* over =
                  by_layer->Get(std::string(id).c_str()))
            applicable.push_back(over);
  }
  if (has_states)
    for (const std::string& state : states)
      if (const Json* over =
              StateOverride(component, state, std::string(id)))
        applicable.push_back(over);
  if (instance_override) applicable.push_back(instance_override);
  bool any = false;
  for (const Json* over : applicable)
    if (over && over->IsObj() && !over->obj.empty()) any = true;
  if (!any) return layer;
  *owned = layer;
  for (const Json* over : applicable) MergeOverride(owned, over);
  return *owned;
}

struct EvalCtx {
  const Scene& scene;
  std::map<std::string, long long> tokens;
  double progress = 1.0;
  // P2 runtime inputs (point into EvalOptions, may be null).
  const std::map<std::string, Json>* behavior_state = nullptr;
  const std::map<std::string, double>* property_values = nullptr;
};

void EmitShadow(const EvalCtx& ctx, const Json& eff,
                const std::vector<Point>& points, const Frame& f,
                const std::string& id, double opacity,
                std::vector<DrawCmd>* cmds) {
  const Json* shadow = eff.Get("shadow");
  if (!shadow || !shadow->IsObj() || points.empty()) return;
  long long argb = 0;
  if (!ResolvePaint(shadow, ctx.tokens, &argb)) {
    const auto it = ctx.tokens.find("outline");
    argb = it != ctx.tokens.end() ? it->second : 0;
  }
  const double sx = f.dw > 0 ? f.tw / f.dw : 1.0;
  const double sy = f.dh > 0 ? f.th / f.dh : 1.0;
  DrawCmd cmd;
  cmd.kind = DrawCmd::Kind::Shadow;
  cmd.layer_id = id;
  cmd.points = points;
  cmd.argb = WithAlpha(argb, opacity * shadow->Num("opacity", 1.0));
  cmd.shadow_dx = shadow->Num("dx") * sx;
  cmd.shadow_dy = shadow->Num("dy") * sy;
  cmd.shadow_blur = shadow->Num("blur") * (sx + sy) / 2.0;
  cmds->push_back(std::move(cmd));
}

// Fill paint: backdrop object -> BackdropBlur cmd (P2),
// gradient object -> Gradient cmd, else solid Fill.
void EmitFill(const EvalCtx& ctx, const Json* fill,
              const std::vector<Point>& points,
              const std::string& id, double opacity,
              std::vector<DrawCmd>* cmds, double scale = 1.0) {
  if (!fill || points.empty()) return;
  if (fill->IsObj()) {
    if (const Json* backdrop = fill->Get("backdrop");
        backdrop && backdrop->IsObj()) {
      long long tint = 0;
      if (!ResolvePaint(backdrop, ctx.tokens, &tint)) {
        const auto it = ctx.tokens.find("surface");
        tint = it != ctx.tokens.end() ? it->second : 0;
      }
      DrawCmd cmd;
      cmd.kind = DrawCmd::Kind::BackdropBlur;
      cmd.layer_id = id;
      cmd.points = points;
      // tint alpha x opacity (缺省 0.45) x layer opacity.
      cmd.argb = WithAlpha(
          tint, opacity * backdrop->Num("opacity", 0.45));
      cmd.backdrop_blur = backdrop->Num("blur") * scale;
      cmds->push_back(std::move(cmd));
      return;
    }
    if (const Json* gradient = fill->Get("gradient");
        gradient && gradient->IsObj()) {
      DrawCmd cmd;
      cmd.kind = DrawCmd::Kind::Gradient;
      cmd.layer_id = id;
      cmd.points = points;
      FillGradientFields(ctx.tokens, *gradient, points, opacity,
                         &cmd);
      if (!cmd.stops.empty()) {
        cmd.argb = cmd.stops.front().argb;
        cmds->push_back(std::move(cmd));
        return;
      }
    }
  }
  long long argb = 0;
  if (!ResolvePaint(fill, ctx.tokens, &argb)) return;
  DrawCmd cmd;
  cmd.kind = DrawCmd::Kind::Fill;
  cmd.layer_id = id;
  cmd.points = points;
  cmd.argb = WithAlpha(argb, opacity);
  cmds->push_back(std::move(cmd));
}

void EmitStroke(const EvalCtx& ctx, const Json* stroke,
                const std::vector<Point>& points, const Frame& f,
                const std::string& id, double opacity,
                std::vector<DrawCmd>* cmds) {
  if (!stroke || points.empty()) return;
  const double sx = f.dw > 0 ? f.tw / f.dw : 1.0;
  const double sy = f.dh > 0 ? f.th / f.dh : 1.0;
  const double scale = (sx + sy) / 2.0;
  DrawCmd cmd;
  cmd.kind = DrawCmd::Kind::Stroke;
  cmd.layer_id = id;
  cmd.points = points;
  cmd.stroke_width = (stroke->IsObj() ? stroke->Num("width", 1.0)
                                      : 1.0) *
                     scale;
  // C4 gradient stroke: stops on the Stroke command.
  if (stroke->IsObj()) {
    if (const Json* gradient = stroke->Get("gradient");
        gradient && gradient->IsObj()) {
      FillGradientFields(ctx.tokens, *gradient, points, opacity,
                         &cmd);
      if (cmd.stops.empty()) return;
      cmd.argb = cmd.stops.front().argb;
    } else {
      long long argb = 0;
      if (!ResolvePaint(stroke, ctx.tokens, &argb)) return;
      cmd.argb = WithAlpha(argb, opacity);
    }
    // C4 stroke style (dash scaled like the width).
    if (const Json* dash = stroke->Get("dash");
        dash && dash->IsObj()) {
      cmd.dash_on = dash->Num("on") * scale;
      cmd.dash_off = dash->Num("off") * scale;
      cmd.dash_offset = dash->Num("offset") * scale;
    }
    cmd.stroke_cap = stroke->Text("cap", "butt");
    cmd.stroke_join = stroke->Text("join", "miter");
    cmd.stroke_align = stroke->Text("align", "center");
  } else {
    long long argb = 0;
    if (!ResolvePaint(stroke, ctx.tokens, &argb)) return;
    cmd.argb = WithAlpha(argb, opacity);
  }
  cmds->push_back(std::move(cmd));
}

Rect BboxOf(const std::vector<Point>& pts);

// Brush stroke layer evaluation: stamps computed in design
// units (BRUSH-MODEL §3), then mapped through the layer's
// layout cell / shift / frame like other path geometry.
// Definition lookup: brush.definition, else library.brushes
// in the scene envelope, else the embedded preset of the
// same id (preview only -- validation still names a ref
// missing from library.brushes unknown-brush, matching the
// exporter).  Invalid/overflowing strokes draw nothing.
bool EmitBrushStamps(const EvalCtx& ctx, const Json& component,
                     const Json& eff, const Frame& frame,
                     const Rect* cell, Point shift,
                     const std::string& full_id, double opacity,
                     std::vector<DrawCmd>* cmds) {
  const Json* brush = eff.Get("brush");
  if (!brush || !brush->IsObj()) return false;
  // PERF-A: borrow the definition (inline / envelope /
  // process-static presets) instead of deep-copying it.
  const Json* def_ptr = brush->Get("definition");
  if (!def_ptr) {
    const std::string_view ref = TextView(*brush, "ref");
    if (const Json* brushes = ctx.scene.envelope.Get("brushes");
        brushes && brushes->IsArr())
      for (const Json& entry : brushes->arr)
        if (TextView(entry, "id") == ref) {
          def_ptr = &entry;
          break;
        }
    if (!def_ptr)
      for (const Json& preset : BrushPresetsRef())
        if (TextView(preset, "id") == ref) {
          def_ptr = &preset;
          break;
        }
    if (!def_ptr) return true;  // unknown-brush: named by validation
  }
  const Json& def = *def_ptr;
  const Json* shape = eff.Get("shape");
  if (!shape) return true;
  std::vector<Point> stroke = FlattenBrushShape(*shape);
  if (stroke.empty()) return true;
  const bool closed = shape->BoolOr("closed", true);
  // Seed keyframe: stroke points lerp toward the seed point
  // (same frame selection as ShapePointsAt).
  if (ctx.progress < 1.0) {
    const std::string layer_id = eff.Text("id");
    if (const Json* animations = component.Get("animations");
        animations && animations->IsArr())
      for (const Json& anim : animations->arr) {
        const Json* keyframes = anim.Get("keyframes");
        if (!keyframes || !keyframes->IsArr()) continue;
        struct FrameSeed {
          double at;
          bool has_seed;
          Point seed;
          bool rest;
        };
        std::vector<FrameSeed> frames;
        for (const Json& kf : keyframes->arr) {
          const Json* entry = nullptr;
          if (const Json* layers = kf.Get("layers"))
            entry = layers->Get(layer_id.c_str());
          if (!entry) entry = &kf;
          const Json* entry_shape = entry->Get("shape");
          const Json* seed = entry->Get("seed");
          if (!seed && entry_shape) seed = entry_shape->Get("seed");
          double x = 0, y = 0;
          FrameSeed frame_seed{
              kf.Num("at", 0), PairOf(seed, &x, &y), {x, y},
              entry->BoolOr("rest") ||
                  (entry_shape && entry_shape->BoolOr("rest"))};
          if (frame_seed.has_seed || frame_seed.rest)
            frames.push_back(frame_seed);
        }
        if (frames.empty()) continue;
        std::stable_sort(
            frames.begin(), frames.end(),
            [](const FrameSeed& a, const FrameSeed& b) {
              return a.at < b.at;
            });
        // Weight toward rest (0 = collapsed at seed).
        double weight = 1.0;
        Point seed_point = stroke.front();
        bool has_seed = false;
        auto side = [&](const FrameSeed& f, double* w) {
          *w = f.has_seed ? 0.0 : 1.0;
          if (f.has_seed) {
            has_seed = true;
            seed_point = f.seed;
          }
        };
        if (ctx.progress <= frames.front().at) {
          side(frames.front(), &weight);
        } else if (ctx.progress >= frames.back().at) {
          side(frames.back(), &weight);
        } else {
          for (std::size_t k = 0; k + 1 < frames.size(); ++k) {
            if (ctx.progress < frames[k].at ||
                ctx.progress > frames[k + 1].at)
              continue;
            double wa = 1.0, wb = 1.0;
            side(frames[k], &wa);
            side(frames[k + 1], &wb);
            const double span = frames[k + 1].at - frames[k].at;
            const double t =
                span < 1e-9
                    ? 1.0
                    : (ctx.progress - frames[k].at) / span;
            weight = wa + (wb - wa) * t;
            break;
          }
        }
        if (has_seed && weight < 1.0)
          for (Point& pt : stroke)
            pt = {seed_point.x + (pt.x - seed_point.x) * weight,
                  seed_point.y + (pt.y - seed_point.y) * weight};
        break;
      }
  }
  std::vector<BrushStampOut> stamps;
  std::map<std::string, double> params;
  std::string error;
  if (!ComputeBrushStamps(eff.Text("id"), def, *brush, stroke,
                          closed, &stamps, &params, &error))
    return true;
  long long argb = 0;
  if (!ResolvePaint(eff.Get("fill"), ctx.tokens, &argb))
    return true;
  const double alpha_factor =
      opacity * params["opacity"] * params["flow"];
  // Design -> output mapping for stamp geometry (cell bbox
  // map, then shift, then frame/constraints), mirroring the
  // path-like branch below.
  Rect stroke_box{0, 0, 0, 0};
  double cell_scale = 1.0;
  if (cell) {
    stroke_box = BboxOf(stroke);
    const double sx =
        stroke_box.w > 0 ? cell->w / stroke_box.w : 1.0;
    const double sy =
        stroke_box.h > 0 ? cell->h / stroke_box.h : 1.0;
    cell_scale = (sx + sy) / 2.0;
  }
  const Json* constraints = eff.Get("constraints");
  auto map_design = [&](Point pt) {
    Point design = pt;
    if (cell) {
      design.x = cell->x +
                 (stroke_box.w > 0
                      ? (pt.x - stroke_box.x) * cell->w /
                            stroke_box.w
                      : 0);
      design.y = cell->y +
                 (stroke_box.h > 0
                      ? (pt.y - stroke_box.y) * cell->h /
                            stroke_box.h
                      : 0);
    }
    design.x += shift.x;
    design.y += shift.y;
    return MapPoint(frame, cell ? nullptr : constraints, design);
  };
  const double frame_scale =
      ((frame.dw > 0 ? frame.tw / frame.dw : 1.0) +
       (frame.dh > 0 ? frame.th / frame.dh : 1.0)) /
      2.0;
  const double out_scale = frame_scale * cell_scale;
  cmds->reserve(cmds->size() + stamps.size());
  for (const BrushStampOut& stamp : stamps) {
    for (const std::vector<Point>& path : stamp.paths) {
      DrawCmd cmd;
      cmd.kind = DrawCmd::Kind::BrushStamp;
      cmd.layer_id = full_id;
      cmd.closed = true;
      cmd.argb = WithAlpha(argb, alpha_factor);
      cmd.brush_id = def.Text("id");
      cmd.brush_index = stamp.index;
      cmd.brush_center = map_design(stamp.center);
      cmd.brush_size = stamp.size * out_scale;
      cmd.brush_angle = stamp.angle;
      cmd.brush_alpha = alpha_factor;
      cmd.brush_softness = params["softness"];
      cmd.brush_grain = params["grain"];
      cmd.brush_glow = params["glow"];
      cmd.brush_glow_radius =
          params["glow"] * stamp.size * out_scale;
      cmd.points.reserve(path.size());
      for (const Point pt : path)
        cmd.points.push_back(map_design(pt));
      cmds->push_back(std::move(cmd));
    }
  }
  return true;
}

const Json* TextStyleOf(const Scene& scene, const Json& component,
                        const Json& layer) {
  const std::string style = layer.Text("style");
  if (style.empty()) return nullptr;
  if (const Json* styles = scene.envelope.Get("textStyles"))
    if (const Json* entry = styles->Get(style.c_str())) return entry;
  if (const Json* styles = component.Get("textStyles"))
    if (const Json* entry = styles->Get(style.c_str())) return entry;
  return nullptr;
}

double EstimateTextWidth(const std::string& text, double font) {
  double w = 0;
  for (std::size_t i = 0; i < text.size();) {
    const unsigned char c = static_cast<unsigned char>(text[i]);
    if (c < 0x80) { w += font * 0.58; i += 1; }
    else if (c >= 0xF0) { w += font; i += 4; }
    else if (c >= 0xE0) { w += font; i += 3; }
    else { w += font * 0.5; i += 2; }
  }
  return w;
}

std::string TruncateEllipsis(const std::string& text, double font,
                             double max_w) {
  if (EstimateTextWidth(text, font) <= max_w) return text;
  std::string out;
  for (std::size_t i = 0; i < text.size();) {
    const unsigned char c = static_cast<unsigned char>(text[i]);
    const std::size_t len = c < 0x80 ? 1 : c >= 0xF0 ? 4 : c >= 0xE0 ? 3 : 2;
    if (EstimateTextWidth(out + text.substr(i, len) + "…", font) >
        max_w)
      break;
    out += text.substr(i, len);
    i += len;
  }
  return out + "…";
}

// ------------------------------------------------ P2 behaviors
// Behavior plan for one component evaluation (design units):
// layout cells, scroll shift+clip (+virtual culling), overlay
// hide/defer, positionBinding shift.  Built from the neutral
// model + EvalOptions runtime state; absent state = initial.
Rect BboxOf(const std::vector<Point>& pts) {
  Rect box{0, 0, 0, 0};
  if (pts.empty()) return box;
  double min_x = pts[0].x, min_y = pts[0].y;
  double max_x = pts[0].x, max_y = pts[0].y;
  for (const Point& p : pts) {
    min_x = std::min(min_x, p.x);
    min_y = std::min(min_y, p.y);
    max_x = std::max(max_x, p.x);
    max_y = std::max(max_y, p.y);
  }
  return {min_x, min_y, max_x - min_x, max_y - min_y};
}

Rect NaturalRect(const Json& layer) {
  Rect rect{0, 0, 0, 0};
  if (RectOf(layer.Get("rect"), &rect)) return rect;
  const std::vector<Point> poly = LayerPolygon(layer);
  if (!poly.empty()) return BboxOf(poly);
  if (const Json* children = layer.Get("layers");
      children && children->IsArr() && !children->arr.empty()) {
    Rect out = NaturalRect(children->arr.front());
    for (std::size_t i = 1; i < children->arr.size(); ++i) {
      const Rect r = NaturalRect(children->arr[i]);
      const double x2 = std::max(out.x + out.w, r.x + r.w);
      const double y2 = std::max(out.y + out.h, r.y + r.h);
      out.x = std::min(out.x, r.x);
      out.y = std::min(out.y, r.y);
      out.w = x2 - out.x;
      out.h = y2 - out.y;
    }
    return out;
  }
  return rect;
}

const Json* FindLayerIn(const Json& component,
                        const std::string& id) {
  const Json* layers = LayersOf(component);
  if (!layers) return nullptr;
  for (const Json& layer : layers->arr)
    if (layer.Text("id") == id) return &layer;
  return nullptr;
}

std::vector<std::string> StrList(const Json* value) {
  std::vector<std::string> out;
  if (value && value->IsArr())
    for (const Json& item : value->arr)
      if (item.kind == Json::Kind::Str) out.push_back(item.str);
  return out;
}

// Numeric property value: runtime override, else declared
// default (number, bool, or numeric string), else fallback.
double NumericProperty(const EvalCtx& ctx, const Json& component,
                       const std::string& id, double fallback) {
  if (ctx.property_values) {
    const auto it = ctx.property_values->find(id);
    if (it != ctx.property_values->end()) return it->second;
  }
  if (const Json* props = component.Get("properties");
      props && props->IsArr())
    for (const Json& prop : props->arr)
      if (prop.Text("id") == id) {
        const Json* def = prop.Get("default");
        if (!def) return fallback;
        if (def->kind == Json::Kind::Num) return def->num;
        if (def->kind == Json::Kind::Bool)
          return def->boolean ? 1.0 : 0.0;
        if (def->kind == Json::Kind::Str && !def->str.empty()) {
          char* end = nullptr;
          const double v = std::strtod(def->str.c_str(), &end);
          if (end != def->str.c_str()) return v;
        }
        return fallback;
      }
  return fallback;
}

const Json* BehaviorStateOf(const EvalCtx& ctx,
                            const std::string& bid) {
  if (!ctx.behavior_state) return nullptr;
  const auto it = ctx.behavior_state->find(bid);
  return it != ctx.behavior_state->end() ? &it->second : nullptr;
}

std::map<std::string, Rect> ComputeLayoutCells(
    const Json& component, const Json& behavior, double cw,
    double ch) {
  std::map<std::string, Rect> cells;
  const Json* params = behavior.Get("params");
  if (!params || !params->IsObj()) return cells;
  const std::vector<std::string> items =
      StrList(params->Get("items"));
  struct Item {
    std::string id;
    Rect natural;
  };
  std::vector<Item> list;
  for (const std::string& id : items)
    if (const Json* layer = FindLayerIn(component, id))
      list.push_back({id, NaturalRect(*layer)});
  if (list.empty()) return cells;
  const std::string direction =
      params->Text("direction", "column");
  const double gap = params->Num("gap");
  const std::string align = params->Text("align", "start");
  const std::string justify = params->Text("justify", "start");
  double pad_t = 0, pad_r = 0, pad_b = 0, pad_l = 0;
  if (const Json* pad = params->Get("padding")) {
    if (pad->kind == Json::Kind::Num) {
      pad_t = pad_r = pad_b = pad_l = pad->num;
    } else if (pad->IsArr() && pad->arr.size() >= 4) {
      pad_t = pad->arr[0].num;
      pad_r = pad->arr[1].num;
      pad_b = pad->arr[2].num;
      pad_l = pad->arr[3].num;
    }
  }
  const double avail_w = std::max(0.0, cw - pad_l - pad_r);
  const double avail_h = std::max(0.0, ch - pad_t - pad_b);
  auto cross_pos = [&](double origin, double avail, double size) {
    if (align == "center") return origin + (avail - size) / 2.0;
    if (align == "end") return origin + avail - size;
    return origin;  // start / stretch
  };
  if (direction == "stack") {
    for (const Item& item : list) {
      Rect cell = item.natural;
      if (align == "stretch") {
        cell.x = pad_l;
        cell.w = avail_w;
      } else {
        cell.x = cross_pos(pad_l, avail_w, cell.w);
      }
      if (justify == "center")
        cell.y = pad_t + (avail_h - cell.h) / 2.0;
      else if (justify == "end")
        cell.y = pad_t + avail_h - cell.h;
      else if (justify == "stretch") {
        cell.y = pad_t;
        cell.h = avail_h;
      } else
        cell.y = pad_t;
      cells[item.id] = cell;
    }
    return cells;
  }
  if (direction == "grid") {
    long long cols = static_cast<long long>(params->Num("columns"));
    if (cols < 1)
      cols = std::max(
          1LL, static_cast<long long>(std::ceil(std::sqrt(
                   static_cast<double>(list.size())))));
    const double cell_w =
        std::max(0.0, (avail_w - gap * (cols - 1)) / cols);
    double y = pad_t;
    for (std::size_t row = 0; row < list.size();
         row += static_cast<std::size_t>(cols)) {
      double row_h = 0;
      for (std::size_t k = row;
           k < std::min(list.size(),
                        row + static_cast<std::size_t>(cols));
           ++k)
        row_h = std::max(row_h, list[k].natural.h);
      for (std::size_t k = row;
           k < std::min(list.size(),
                        row + static_cast<std::size_t>(cols));
           ++k) {
        Rect cell = list[k].natural;
        const double slot_x =
            pad_l + static_cast<double>(k - row) * (cell_w + gap);
        if (align == "stretch") {
          cell.x = slot_x;
          cell.w = cell_w;
        } else {
          cell.w = std::min(cell.w, cell_w);
          cell.x = cross_pos(slot_x, cell_w, cell.w);
        }
        cell.y = y;
        cells[list[k].id] = cell;
      }
      y += row_h + gap;
    }
    return cells;
  }
  const bool row_dir = direction == "row";
  double total_main = gap * static_cast<double>(list.size() - 1);
  for (const Item& item : list)
    total_main += row_dir ? item.natural.w : item.natural.h;
  const double avail_main = row_dir ? avail_w : avail_h;
  double cursor = row_dir ? pad_l : pad_t;
  double step_gap = gap;
  if (justify == "center")
    cursor += (avail_main - total_main) / 2.0;
  else if (justify == "end")
    cursor += avail_main - total_main;
  else if (justify == "spaceBetween" && list.size() > 1)
    step_gap = gap + std::max(0.0, avail_main - total_main) /
                         static_cast<double>(list.size() - 1);
  for (const Item& item : list) {
    Rect cell = item.natural;
    if (row_dir) {
      cell.x = cursor;
      if (align == "stretch") {
        cell.y = pad_t;
        cell.h = avail_h;
      } else
        cell.y = cross_pos(pad_t, avail_h, cell.h);
      cursor += cell.w + step_gap;
    } else {
      cell.y = cursor;
      if (align == "stretch") {
        cell.x = pad_l;
        cell.w = avail_w;
      } else
        cell.x = cross_pos(pad_l, avail_w, cell.w);
      cursor += cell.h + step_gap;
    }
    cells[item.id] = cell;
  }
  return cells;
}

// P3 textEdit plan for one text layer (legacy input/textInput
// map to textEdit, P3-CONTRACT).  params/property are copies
// of the stored entry so evaluation never mutates the model.
struct TextEditPlan {
  std::string bid;
  std::string property;
  Json params;
};

bool IsTextEditPrimitive(const std::string& prim) {
  return prim == "textEdit" || prim == "input" ||
         prim == "textInput";
}

// UTF-8 codepoints as substrings; text state indexes are
// codepoint indexes (contract), never bytes/UTF-16 units.
std::vector<std::string> Codepoints(const std::string& text) {
  std::vector<std::string> out;
  for (std::size_t i = 0; i < text.size();) {
    const unsigned char c = static_cast<unsigned char>(text[i]);
    std::size_t len = c < 0x80 ? 1 : c >= 0xF0 ? 4 : c >= 0xE0 ? 3 : 2;
    if (i + len > text.size()) len = text.size() - i;
    out.push_back(text.substr(i, len));
    i += len;
  }
  return out;
}

std::string JoinCodepoints(const std::vector<std::string>& cps,
                           std::size_t first, std::size_t last) {
  std::string out;
  for (std::size_t i = first; i < last && i < cps.size(); ++i)
    out += cps[i];
  return out;
}

struct BehaviorPlan {
  std::map<std::string, Rect> cells;    // layout, design units
  std::map<std::string, Point> shifts;  // scroll+positionBinding
  std::map<std::string, std::string> clip_of;  // layer -> bid
  std::map<std::string, Rect> clip_rect;       // bid -> viewport
  std::vector<std::string> hidden;             // overlay/virtual
  std::vector<std::string> overlay_content;    // defer to end
  std::map<std::string, TextEditPlan> text_edit;  // layer -> plan
  bool IsHidden(const std::string& id) const {
    return std::find(hidden.begin(), hidden.end(), id) !=
           hidden.end();
  }
};

Point PathPointAt(const std::vector<Point>& poly, double t) {
  if (poly.empty()) return {0, 0};
  if (poly.size() == 1) return poly.front();
  double total = 0;
  for (std::size_t i = 1; i < poly.size(); ++i)
    total += std::hypot(poly[i].x - poly[i - 1].x,
                        poly[i].y - poly[i - 1].y);
  double want = std::clamp(t, 0.0, 1.0) * total;
  for (std::size_t i = 1; i < poly.size(); ++i) {
    const double seg = std::hypot(poly[i].x - poly[i - 1].x,
                                  poly[i].y - poly[i - 1].y);
    if (want <= seg || i + 1 == poly.size()) {
      const double f = seg < 1e-9 ? 0.0 : want / seg;
      return {poly[i - 1].x + (poly[i].x - poly[i - 1].x) * f,
              poly[i - 1].y + (poly[i].y - poly[i - 1].y) * f};
    }
    want -= seg;
  }
  return poly.back();
}

BehaviorPlan BuildPlan(const EvalCtx& ctx, const Json& component,
                       double design_w, double design_h) {
  BehaviorPlan plan;
  const Json* behaviors = component.Get("behaviors");
  if (behaviors && behaviors->IsArr()) {
    // Layout first: scroll culling sees laid-out rects.
    for (const Json& behavior : behaviors->arr)
      if (behavior.Text("primitive") == "layout")
        for (const auto& [id, cell] : ComputeLayoutCells(
                 component, behavior, design_w, design_h))
          plan.cells[id] = cell;
    for (const Json& behavior : behaviors->arr) {
      const std::string prim = behavior.Text("primitive");
      const std::string bid = BehaviorIdOf(behavior);
      const Json* params = behavior.Get("params");
      const Json empty = Json::ObjOf({});
      const Json& p = params && params->IsObj() ? *params : empty;
      if (prim == "scroll") {
        const std::string axis = p.Text("axis", "vertical");
        Rect viewport{0, 0, design_w, design_h};
        RectOf(p.Get("viewport"), &viewport);
        double off_x = 0, off_y = 0;
        if (const Json* state = BehaviorStateOf(ctx, bid)) {
          const Json* offset = state->Get("offset");
          if (offset && offset->IsArr() && offset->arr.size() >= 2) {
            off_x = offset->arr[0].num;
            off_y = offset->arr[1].num;
          } else if (offset && offset->IsObj()) {
            off_x = offset->Num("x");
            off_y = offset->Num("y");
          } else if (offset &&
                     offset->kind == Json::Kind::Num) {
            off_x = off_y = offset->num;
          }
        }
        if (axis == "vertical") off_x = 0;
        if (axis == "horizontal") off_y = 0;
        plan.clip_rect[bid] = viewport;
        const bool virtual_list =
            p.BoolOr("virtual") || p.Num("itemCount") > 0;
        const double overscan = p.Num("overscan");
        for (const std::string& id : StrList(p.Get("items"))) {
          Point& shift = plan.shifts[id];
          shift.x -= off_x;
          shift.y -= off_y;
          plan.clip_of[id] = bid;
          if (virtual_list) {
            Rect rect{0, 0, 0, 0};
            const auto cell_it = plan.cells.find(id);
            if (cell_it != plan.cells.end())
              rect = cell_it->second;
            else if (const Json* layer =
                         FindLayerIn(component, id))
              rect = NaturalRect(*layer);
            rect.x += shift.x;
            rect.y += shift.y;
            const bool intersects =
                rect.x + rect.w > viewport.x - overscan &&
                rect.x < viewport.x + viewport.w + overscan &&
                rect.y + rect.h > viewport.y - overscan &&
                rect.y < viewport.y + viewport.h + overscan;
            if (!intersects) plan.hidden.push_back(id);
          }
        }
      } else if (prim == "overlay") {
        bool open = false;
        if (const Json* state = BehaviorStateOf(ctx, bid);
            state && state->Get("open"))
          open = state->BoolOr("open");
        else if (!behavior.Text("property").empty())
          open = NumericProperty(ctx, component,
                                 behavior.Text("property"),
                                 0.0) != 0.0;
        for (const std::string& id : StrList(p.Get("content"))) {
          if (open)
            plan.overlay_content.push_back(id);
          else
            plan.hidden.push_back(id);
        }
      } else if (IsTextEditPrimitive(prim)) {
        const std::string layer = p.Text("textLayer");
        if (!layer.empty())
          plan.text_edit[layer] = TextEditPlan{
              bid, behavior.Text("property"), p};
      }
    }
  }
  // positionBinding on layers (thumb along a path).
  if (const Json* layers = LayersOf(component))
    for (const Json& layer : layers->arr) {
      const Json* binding = layer.Get("positionBinding");
      if (!binding || !binding->IsObj()) continue;
      const Json* path_layer =
          FindLayerIn(component, binding->Text("pathLayer"));
      if (!path_layer) continue;
      const std::vector<Point> poly = LayerPolygon(*path_layer);
      if (poly.empty()) continue;
      const double lo = binding->Num("min");
      const double hi = binding->Num("max", 1.0);
      const double value = NumericProperty(
          ctx, component, binding->Text("property"), lo);
      const double t =
          hi > lo ? (value - lo) / (hi - lo) : 0.0;
      const Point at = PathPointAt(poly, t);
      const Rect own = NaturalRect(layer);
      Point& shift = plan.shifts[layer.Text("id")];
      shift.x += at.x - (own.x + own.w / 2.0);
      shift.y += at.y - (own.y + own.h / 2.0);
    }
  return plan;
}

void EvalLayers(const EvalCtx& ctx, const Json& component,
                const Json& layers, const Frame& frame,
                const std::string& prefix,
                const std::vector<std::string>& states,
                const std::map<std::string, std::string>& variants,
                const std::map<std::string, std::string>& text_over,
                const std::map<std::string, Json>& inst_over,
                std::vector<std::string>* stack,
                std::vector<DrawCmd>* cmds,
                const BehaviorPlan* plan = nullptr,
                Point base_shift = {0, 0});

void EvalComponent(const EvalCtx& ctx, const Json& component,
                   const Frame& frame, const std::string& prefix,
                   const std::vector<std::string>& states,
                   const std::map<std::string, std::string>& variants,
                   const std::map<std::string, std::string>& text_over,
                   const std::map<std::string, Json>& inst_over,
                   std::vector<std::string>* stack,
                   std::vector<DrawCmd>* cmds) {
  const Json* layers = LayersOf(component);
  if (!layers) return;
  const BehaviorPlan plan = BuildPlan(ctx, component, frame.dw,
                                      frame.dh);
  EvalLayers(ctx, component, *layers, frame, prefix, states,
             variants, text_over, inst_over, stack, cmds, &plan);
}

void EvalLayers(const EvalCtx& ctx, const Json& component,
                const Json& layers, const Frame& frame,
                const std::string& prefix,
                const std::vector<std::string>& states,
                const std::map<std::string, std::string>& variants,
                const std::map<std::string, std::string>& text_over,
                const std::map<std::string, Json>& inst_over,
                std::vector<std::string>* stack,
                std::vector<DrawCmd>* cmds,
                const BehaviorPlan* plan, Point base_shift) {
  int text_layers = 0;
  for (const Json& layer : layers.arr)
    if (layer.Text("kind") == "text") ++text_layers;
  // Emission order: normal layers, then open overlay content
  // last (P2).  ClipRect/ClipEnd bracket scroll item runs.
  std::vector<std::size_t> order;
  for (std::size_t i = 0; i < layers.arr.size(); ++i) {
    const std::string lid = layers.arr[i].Text("id");
    if (plan && std::find(plan->overlay_content.begin(),
                          plan->overlay_content.end(),
                          lid) != plan->overlay_content.end())
      continue;
    order.push_back(i);
  }
  if (plan)
    for (const std::string& lid : plan->overlay_content)
      for (std::size_t i = 0; i < layers.arr.size(); ++i)
        if (layers.arr[i].Text("id") == lid) order.push_back(i);
  std::string active_clip;
  auto close_clip = [&]() {
    if (active_clip.empty()) return;
    DrawCmd end;
    end.kind = DrawCmd::Kind::ClipEnd;
    end.behavior_id = active_clip;
    cmds->push_back(std::move(end));
    active_clip.clear();
  };
  const double frame_scale =
      ((frame.dw > 0 ? frame.tw / frame.dw : 1.0) +
       (frame.dh > 0 ? frame.th / frame.dh : 1.0)) /
      2.0;
  for (const std::size_t layer_index : order) {
    const Json& layer = layers.arr[layer_index];
    const std::string id = layer.Text("id");
    if (plan && plan->IsHidden(id)) continue;
    const Rect* cell = nullptr;
    Point shift = base_shift;
    if (plan) {
      const auto cell_it = plan->cells.find(id);
      if (cell_it != plan->cells.end()) cell = &cell_it->second;
      const auto shift_it = plan->shifts.find(id);
      if (shift_it != plan->shifts.end()) {
        shift.x += shift_it->second.x;
        shift.y += shift_it->second.y;
      }
      std::string want_clip;
      const auto clip_it = plan->clip_of.find(id);
      if (clip_it != plan->clip_of.end())
        want_clip = clip_it->second;
      if (want_clip != active_clip) {
        close_clip();
        if (!want_clip.empty()) {
          DrawCmd clip;
          clip.kind = DrawCmd::Kind::ClipRect;
          clip.behavior_id = want_clip;
          clip.layer_id = id;
          const auto rect_it = plan->clip_rect.find(want_clip);
          if (rect_it != plan->clip_rect.end())
            clip.rect = MapRect(frame, nullptr, rect_it->second);
          clip.rect.x += base_shift.x *
                         (frame.dw > 0 ? frame.tw / frame.dw : 1.0);
          clip.rect.y += base_shift.y *
                         (frame.dh > 0 ? frame.th / frame.dh : 1.0);
          cmds->push_back(std::move(clip));
          active_clip = want_clip;
        }
      }
    }
    const std::string full_id = prefix.empty() ? id : prefix + "/" + id;
    const auto over_it = inst_over.find(id);
    Json eff_owned;
    const Json& eff = EffectiveLayer(
        component, layer, variants, states,
        over_it != inst_over.end() ? &over_it->second : nullptr,
        &eff_owned);
    const std::string kind = eff.Text("kind");
    if (!eff.BoolOr("visible", true)) continue;
    // C3: stamp this layer's blend mode on every command it
    // emits (RAII so all continue paths are covered).
    struct BlendGuard {
      std::vector<DrawCmd>* cmds;
      std::size_t mark;
      std::string blend;
      ~BlendGuard() {
        if (blend == "normal") return;
        for (std::size_t i = mark; i < cmds->size(); ++i)
          if ((*cmds)[i].kind != DrawCmd::Kind::ClipRect &&
              (*cmds)[i].kind != DrawCmd::Kind::ClipEnd)
            (*cmds)[i].blend = blend;
      }
    } blend_guard{cmds, cmds->size(),
                  eff.Text("blend", "normal")};
    double opacity = eff.Num("opacity", 1.0);
    const KeyframeState kf =
        KeyframeAt(component, id, ctx.progress);
    if (kf.opacity >= 0) opacity *= kf.opacity;
    if (opacity <= 0.001) continue;
    const Json* constraints = eff.Get("constraints");

    if (kind == "group") {
      Point child_shift = shift;
      if (cell) {
        const Rect own = NaturalRect(eff);
        child_shift.x += cell->x - own.x;
        child_shift.y += cell->y - own.y;
      }
      if (const Json* children = eff.Get("layers");
          children && children->IsArr())
        EvalLayers(ctx, component, *children, frame, full_id,
                   states, variants, text_over, inst_over, stack,
                   cmds, nullptr, child_shift);
      continue;
    }
    if (kind == "text") {
      DrawCmd cmd;
      cmd.kind = DrawCmd::Kind::Text;
      cmd.layer_id = full_id;
      const std::string bind = eff.Text("bind");
      const std::string slot = eff.Text("slot");
      std::string text = eff.Text("text", eff.Text("defaultText"));
      if (text.empty() && !bind.empty())
        text = PropertyDefault(component, bind);
      const auto by_bind = text_over.find(bind);
      const auto by_slot = text_over.find(slot);
      const auto star = text_over.find("*");
      if (!bind.empty() && by_bind != text_over.end())
        text = by_bind->second;
      else if (!slot.empty() && by_slot != text_over.end())
        text = by_slot->second;
      else if (star != text_over.end() && text_layers == 1)
        text = star->second;
      // P3 textEdit: behavior_state text wins, then
      // initialText, then the bound property default; the
      // layer's own text is the last fallback.
      const TextEditPlan* edit = nullptr;
      if (plan) {
        const auto edit_it = plan->text_edit.find(id);
        if (edit_it != plan->text_edit.end())
          edit = &edit_it->second;
      }
      const Json* edit_state =
          edit ? BehaviorStateOf(ctx, edit->bid) : nullptr;
      if (edit) {
        if (edit_state && edit_state->Get("text") &&
            edit_state->Get("text")->kind == Json::Kind::Str)
          text = edit_state->Text("text");
        else if (edit->params.Get("initialText"))
          text = edit->params.Text("initialText");
        else if (!edit->property.empty()) {
          const std::string def =
              PropertyDefault(component, edit->property);
          if (!def.empty()) text = def;
        }
        const long long max_len =
            static_cast<long long>(edit->params.Num("maxLength"));
        if (max_len > 0) {
          const auto cps = Codepoints(text);
          if (static_cast<long long>(cps.size()) > max_len)
            text = JoinCodepoints(
                cps, 0, static_cast<std::size_t>(max_len));
        }
      }
      Rect rect{0, 0, frame.dw, frame.dh};
      RectOf(eff.Get("rect"), &rect);
      if (cell) rect = *cell;
      rect.x += shift.x;
      rect.y += shift.y;
      cmd.rect =
          MapRect(frame, cell ? nullptr : constraints, rect);
      const Json* style = TextStyleOf(ctx.scene, component, eff);
      cmd.font_size = TextFontSize(ctx.scene, eff);
      if (rect.h > 0)
        cmd.font_size *= cmd.rect.h / rect.h;
      cmd.letter_spacing =
          eff.Num("letterSpacing",
                  style ? style->Num("letterSpacing") : 0.0);
      cmd.overflow = eff.Text(
          "overflow", style ? style->Text("overflow") : "");
      cmd.max_lines = static_cast<int>(eff.Num(
          "maxLines", style ? style->Num("maxLines") : 0));
      if (!edit && cmd.overflow == "ellipsis")
        text = TruncateEllipsis(text, cmd.font_size, cmd.rect.w);
      else if (!edit && cmd.overflow == "shrink" &&
               cmd.rect.w > 0) {
        const double est = EstimateTextWidth(text, cmd.font_size);
        if (est > cmd.rect.w)
          cmd.font_size *= cmd.rect.w / est;
      }
      long long argb = 0;
      if (!ResolvePaint(eff.Get("fill"), ctx.tokens, &argb)) {
        const std::string color_token =
            style ? style->Text("colorToken") : "";
        const auto it = color_token.empty()
                            ? ctx.tokens.find("onPrimary")
                            : ctx.tokens.find(color_token);
        argb = it != ctx.tokens.end() ? it->second : -1;
      }
      if (!edit) {
        cmd.text = text;
        cmd.argb = WithAlpha(argb, opacity);
        if (!cmd.text.empty()) cmds->push_back(std::move(cmd));
        continue;
      }
      // P3 textEdit rendering: placeholder when empty,
      // password mask, selection/caret/composition geometry
      // from behavior_state (codepoint indexes; widths by the
      // shared EstimateTextWidth口径, left/top anchored).
      const Json& ep = edit->params;
      const bool multiline = ep.BoolOr("multiline");
      const bool read_only = ep.BoolOr("readOnly");
      std::string display = text;
      if (ep.Text("inputType", "text") == "password") {
        display.clear();
        for (const std::string& cp : Codepoints(text))
          display += cp == "\n" ? "\n" : "•";
      }
      cmd.text_align = "left";
      if (cmd.overflow.empty())
        cmd.overflow = multiline ? "wrap" : "clip";
      const auto token_argb = [&](const char* name,
                                  const char* fallback) {
        auto it = ctx.tokens.find(name);
        if (it == ctx.tokens.end()) it = ctx.tokens.find(fallback);
        return it != ctx.tokens.end() ? it->second : argb;
      };
      const std::vector<std::string> cps = Codepoints(display);
      const long long total = static_cast<long long>(cps.size());
      auto clamp_index = [&](long long v) {
        return std::clamp(v, 0LL, total);
      };
      const double line_h =
          cmd.font_size *
          (style ? style->Num("lineHeight", 1.25) : 1.25);
      // Position (x offset, line) of a codepoint index.
      auto pos_of = [&](long long index) {
        double x = 0;
        long long line = 0;
        for (long long i = 0; i < index; ++i) {
          if (cps[static_cast<std::size_t>(i)] == "\n") {
            ++line;
            x = 0;
          } else {
            x += EstimateTextWidth(
                cps[static_cast<std::size_t>(i)], cmd.font_size);
          }
        }
        return std::pair<double, long long>{x, line};
      };
      auto range_cmds = [&](DrawCmd::Kind kind, long long first,
                            long long last, long long color,
                            double height, double y_extra) {
        first = clamp_index(first);
        last = clamp_index(last);
        if (last <= first) return;
        long long seg_first = first;
        for (long long i = first; i <= last; ++i) {
          const bool at_break =
              i == last ||
              cps[static_cast<std::size_t>(i)] == "\n";
          if (!at_break) continue;
          const auto [x0, line] = pos_of(seg_first);
          const auto [x1, line1] = pos_of(i);
          (void)line1;
          DrawCmd seg;
          seg.kind = kind;
          seg.layer_id = full_id;
          seg.behavior_id = edit->bid;
          seg.rect = {cmd.rect.x + x0,
                      cmd.rect.y + line * line_h + y_extra,
                      std::max(1.0, x1 - x0), height};
          seg.argb = color;
          cmds->push_back(std::move(seg));
          seg_first = i + 1;
        }
      };
      const bool has_state = edit_state != nullptr;
      long long caret = total;
      long long sel_first = total, sel_last = total;
      if (has_state) {
        caret = clamp_index(static_cast<long long>(
            edit_state->Num("caret", static_cast<double>(total))));
        sel_first = clamp_index(static_cast<long long>(
            edit_state->Num("selStart",
                            static_cast<double>(caret))));
        sel_last = clamp_index(static_cast<long long>(
            edit_state->Num("selEnd",
                            static_cast<double>(caret))));
        if (sel_last < sel_first) std::swap(sel_first, sel_last);
      }
      if (has_state && sel_last > sel_first)
        range_cmds(DrawCmd::Kind::SelectionRect, sel_first,
                   sel_last,
                   WithAlpha(token_argb("selection", "primary"),
                             opacity),
                   line_h, 0);
      if (display.empty()) {
        const std::string placeholder = ep.Text("placeholder");
        if (!placeholder.empty()) {
          cmd.text = placeholder;
          cmd.placeholder = true;
          cmd.argb = WithAlpha(
              token_argb("placeholder", "mutedText"), opacity);
          cmds->push_back(cmd);
        }
      } else {
        cmd.text = display;
        cmd.argb = WithAlpha(argb, opacity);
        cmds->push_back(cmd);
      }
      if (has_state && !read_only) {
        const double bar = std::max(1.0, cmd.font_size * 0.08);
        if (const Json* composing = edit_state->Get("composing");
            composing && composing->IsObj())
          range_cmds(
              DrawCmd::Kind::CompositionUnderline,
              static_cast<long long>(composing->Num("start")),
              static_cast<long long>(composing->Num("end")),
              WithAlpha(token_argb("caret", "primary"), opacity),
              2.0, line_h - 2.0);
        const auto [caret_x, caret_line] = pos_of(caret);
        DrawCmd caret_cmd;
        caret_cmd.kind = DrawCmd::Kind::CaretRect;
        caret_cmd.layer_id = full_id;
        caret_cmd.behavior_id = edit->bid;
        caret_cmd.rect = {cmd.rect.x + caret_x,
                          cmd.rect.y + caret_line * line_h, bar,
                          line_h};
        caret_cmd.argb =
            WithAlpha(token_argb("caret", "primary"), opacity);
        cmds->push_back(std::move(caret_cmd));
      }
      continue;
    }
    if (kind == "instance") {
      const std::string child_id = eff.Text("component");
      const auto child_it = ctx.scene.components.find(child_id);
      if (child_it == ctx.scene.components.end()) continue;
      if (std::find(stack->begin(), stack->end(), child_id) !=
          stack->end())
        continue;  // cycle: validation names it (instance-cycle)
      Rect rect{0, 0, frame.dw, frame.dh};
      RectOf(eff.Get("rect"), &rect);
      if (cell) rect = *cell;
      rect.x += shift.x;
      rect.y += shift.y;
      const Rect mapped =
          MapRect(frame, cell ? nullptr : constraints, rect);
      EmitShadow(ctx, eff, RectPolygon(mapped), frame, full_id,
                 opacity, cmds);
      const Json& child = child_it->second;
      double cdw = mapped.w, cdh = mapped.h;
      PairOf(child.Get("designSize"), &cdw, &cdh);
      Frame child_frame{cdw, cdh, mapped.w, mapped.h, mapped.x,
                        mapped.y};
      std::vector<std::string> child_states = states;
      if (const Json* st = eff.Get("state")) {
        child_states.clear();
        if (st->kind == Json::Kind::Str)
          child_states.push_back(st->str);
        else if (st->IsArr())
          for (const Json& s : st->arr)
            if (s.kind == Json::Kind::Str)
              child_states.push_back(s.str);
        EvalOptions tmp;
        tmp.states = child_states;
        child_states = CanonicalStates(tmp);
      }
      std::map<std::string, std::string> child_variants = variants;
      if (const Json* v = eff.Get("variants"); v && v->IsObj())
        for (const auto& [k, value] : v->obj)
          if (value.kind == Json::Kind::Str)
            child_variants[k] = value.str;
      std::map<std::string, std::string> child_text = text_over;
      if (const Json* props = eff.Get("properties");
          props && props->IsObj())
        for (const auto& [k, value] : props->obj) {
          if (value.kind == Json::Kind::Str)
            child_text[k] = value.str;
          else if (value.kind == Json::Kind::Num)
            child_text[k] = std::to_string(
                static_cast<long long>(value.num));
        }
      std::map<std::string, Json> child_over;
      if (const Json* over = eff.Get("overrides");
          over && over->IsObj())
        for (const auto& [k, value] : over->obj)
          child_over[k] = value;
      stack->push_back(child_id);
      EvalComponent(ctx, child, child_frame, full_id, child_states,
                    child_variants, child_text, child_over, stack,
                    cmds);
      stack->pop_back();
      continue;
    }
    if (kind == "icon") {
      const std::string icon_name = eff.Text("icon");
      const Json* icons = ctx.scene.envelope.Get("icons");
      const Json* icon = icons ? icons->Get(icon_name.c_str())
                               : nullptr;
      if (!icon) continue;
      Rect rect{0, 0, 24, 24};
      RectOf(eff.Get("rect"), &rect);
      if (cell) rect = *cell;
      rect.x += shift.x;
      rect.y += shift.y;
      const Rect mapped =
          MapRect(frame, cell ? nullptr : constraints, rect);
      EmitShadow(ctx, eff, RectPolygon(mapped), frame, full_id,
                 opacity, cmds);
      double vb_w = 24, vb_h = 24, vb_x = 0, vb_y = 0;
      if (const Json* vb = icon->Get("viewBox");
          vb && vb->IsArr() && vb->arr.size() >= 2) {
        if (vb->arr.size() >= 4) {
          vb_x = vb->arr[0].num; vb_y = vb->arr[1].num;
          vb_w = vb->arr[2].num; vb_h = vb->arr[3].num;
        } else {
          vb_w = vb->arr[0].num; vb_h = vb->arr[1].num;
        }
      }
      if (const Json* icon_layers = icon->Get("layers");
          icon_layers && icon_layers->IsArr())
        for (const Json& icon_layer : icon_layers->arr) {
          std::vector<Point> pts;
          for (const Point& p : LayerPolygon(icon_layer))
            pts.push_back(
                {mapped.x + (p.x - vb_x) * mapped.w / vb_w,
                 mapped.y + (p.y - vb_y) * mapped.h / vb_h});
          const std::string icon_id =
              full_id + "/" + icon_layer.Text("id", "path");
          const Json* fill = eff.Get("fill")
                                 ? eff.Get("fill")
                                 : icon_layer.Get("fill");
          EmitFill(ctx, fill, pts, icon_id, opacity, cmds,
                   frame_scale);
          EmitStroke(ctx, icon_layer.Get("stroke"), pts, frame,
                     icon_id, opacity, cmds);
        }
      continue;
    }
    if (kind == "image") {
      Rect rect{0, 0, frame.dw, frame.dh};
      RectOf(eff.Get("rect"), &rect);
      if (cell) rect = *cell;
      rect.x += shift.x;
      rect.y += shift.y;
      const Rect mapped =
          MapRect(frame, cell ? nullptr : constraints, rect);
      EmitShadow(ctx, eff, RectPolygon(mapped), frame, full_id,
                 opacity, cmds);
      // Editor core has no bitmap decoder: the actual rect is
      // rendered with the declared fill / surface token so the
      // preview geometry is truthful (named in P1-REPORT §3).
      if (eff.Get("fill")) {
        EmitFill(ctx, eff.Get("fill"), RectPolygon(mapped),
                 full_id, opacity, cmds, frame_scale);
      } else {
        DrawCmd cmd;
        cmd.kind = DrawCmd::Kind::Fill;
        cmd.layer_id = full_id;
        cmd.points = RectPolygon(mapped);
        const auto it = ctx.tokens.find("surface");
        cmd.argb = WithAlpha(it != ctx.tokens.end() ? it->second : 0,
                             opacity);
        cmds->push_back(std::move(cmd));
      }
      continue;
    }
    // Brush stroke layer: stamp expansion replaces the plain
    // path fill/stroke (BRUSH-MODEL §4).
    if (eff.Get("brush") &&
        EmitBrushStamps(ctx, component, eff, frame, cell, shift,
                        full_id, opacity, cmds))
      continue;
    // Path-like layer (kind path / roundRect / shape-bearing).
    std::vector<Point> design_points =
        ShapePointsAt(component, eff, ctx.progress);
    if (design_points.empty()) continue;
    if (cell) {
      // Layout cell: bbox-map the shape into the cell.
      const Rect box = BboxOf(design_points);
      for (Point& pt : design_points) {
        pt.x = cell->x +
               (box.w > 0 ? (pt.x - box.x) * cell->w / box.w : 0);
        pt.y = cell->y +
               (box.h > 0 ? (pt.y - box.y) * cell->h / box.h : 0);
      }
    }
    for (Point& pt : design_points) {
      pt.x += shift.x;
      pt.y += shift.y;
    }
    const std::vector<Point> points = MapPoints(
        frame, cell ? nullptr : constraints, design_points);
    EmitShadow(ctx, eff, points, frame, full_id, opacity, cmds);
    EmitFill(ctx, eff.Get("fill"), points, full_id, opacity, cmds,
             frame_scale);
    EmitStroke(ctx, eff.Get("stroke"), points, frame, full_id,
               opacity, cmds);
  }
  close_clip();
}

}  // namespace

std::vector<DrawCmd> Evaluate(const Scene& scene,
                              const EvalOptions& options) {
  std::vector<DrawCmd> cmds;
  if (!scene.valid) return cmds;
  if (const Json* layers = scene.component.Get("layers");
      layers && layers->IsArr())
    cmds.reserve(layers->arr.size() * 2 + 8);
  EvalCtx ctx{scene, ResolveTokens(scene, options.dark),
              std::clamp(options.progress, 0.0, 1.0)};
  ctx.behavior_state = &options.behavior_state;
  ctx.property_values = &options.property_values;
  // progressBinding (P2): explicit progress wins; otherwise
  // the bound property/behavior value normalizes to progress.
  if (!options.progress_set) {
    if (const Json* animations =
            scene.component.Get("animations");
        animations && animations->IsArr())
      for (const Json& anim : animations->arr) {
        const Json* binding = anim.Get("progressBinding");
        if (!binding || !binding->IsObj()) continue;
        if (!binding->Text("property").empty()) {
          const double lo = binding->Num("min");
          const double hi = binding->Num("max", 1.0);
          const double value = NumericProperty(
              ctx, scene.component, binding->Text("property"), lo);
          if (hi > lo)
            ctx.progress =
                std::clamp((value - lo) / (hi - lo), 0.0, 1.0);
        } else if (!binding->Text("behavior").empty()) {
          const std::string bid = binding->Text("behavior");
          if (const Json* state = BehaviorStateOf(ctx, bid)) {
            if (state->Get("progress"))
              ctx.progress =
                  std::clamp(state->Num("progress"), 0.0, 1.0);
            else if (state->Get("value")) {
              double lo = 0, hi = 1;
              if (const Json* behaviors =
                      scene.component.Get("behaviors");
                  behaviors && behaviors->IsArr())
                for (const Json& behavior : behaviors->arr)
                  if (BehaviorIdOf(behavior) == bid)
                    if (const Json* params =
                            behavior.Get("params")) {
                      lo = params->Num("min");
                      hi = params->Num("max", 1.0);
                    }
              if (hi > lo)
                ctx.progress = std::clamp(
                    (state->Num("value") - lo) / (hi - lo), 0.0,
                    1.0);
            }
          }
        }
        break;  // first bound animation drives progress
      }
  }
  Frame frame{scene.design_w, scene.design_h,
              options.size_w > 0 ? options.size_w : scene.design_w,
              options.size_h > 0 ? options.size_h : scene.design_h,
              0, 0};
  std::vector<std::string> stack{scene.id};
  // P3 root: insets command + keyboard avoidance.  Root
  // commands lead; pan shifts content (not the root
  // commands), resize only reports the shrunken root box.
  const Json root = RootOf(scene.envelope);
  const double scale_x =
      scene.design_w > 0 ? frame.tw / scene.design_w : 1.0;
  const double scale_y =
      scene.design_h > 0 ? frame.th / scene.design_h : 1.0;
  std::vector<DrawCmd> root_cmds;
  if (root.IsObj()) {
    if (const Json* insets = root.Get("insets");
        insets && insets->IsObj()) {
      DrawCmd cmd;
      cmd.kind = DrawCmd::Kind::RootInsets;
      cmd.layer_id = root.Text("id", "root");
      cmd.rect = {insets->Num("left") * scale_x,
                  insets->Num("top") * scale_y,
                  insets->Num("right") * scale_x,
                  insets->Num("bottom") * scale_y};
      const auto it = ctx.tokens.find("outline");
      cmd.argb = it != ctx.tokens.end() ? it->second : 0;
      root_cmds.push_back(std::move(cmd));
    }
  }
  double keyboard_h = options.root_keyboard_height;
  if (const Json* root_state = BehaviorStateOf(ctx, "root");
      root_state && root_state->Get("keyboardHeight"))
    keyboard_h = root_state->Num("keyboardHeight");
  const std::string avoidance =
      root.IsObj() ? root.Text("keyboardAvoidance", "resize")
                   : "resize";
  EvalComponent(ctx, scene.component, frame, "",
                CanonicalStates(options), options.variants,
                options.text_overrides, {}, &stack, &cmds);
  if (keyboard_h > 0 && avoidance == "pan") {
    const double dy = keyboard_h * scale_y;
    for (DrawCmd& cmd : cmds) {
      for (Point& pt : cmd.points) pt.y -= dy;
      cmd.rect.y -= dy;
      cmd.brush_center.y -= dy;
    }
  } else if (keyboard_h > 0 && avoidance == "resize") {
    DrawCmd cmd;
    cmd.kind = DrawCmd::Kind::RootResize;
    cmd.layer_id = root.IsObj() ? root.Text("id", "root") : "root";
    cmd.keyboard_height = keyboard_h * scale_y;
    cmd.rect = {0, 0, frame.tw,
                std::max(0.0, frame.th - cmd.keyboard_height)};
    const auto it = ctx.tokens.find("outline");
    cmd.argb = it != ctx.tokens.end() ? it->second : 0;
    root_cmds.push_back(std::move(cmd));
  }
  root_cmds.insert(root_cmds.end(),
                   std::make_move_iterator(cmds.begin()),
                   std::make_move_iterator(cmds.end()));
  return root_cmds;
}


namespace {

// 128-bit structural fingerprint (two FNV-1a passes with
// different seeds/polynomial mixing).  Traversal only, no
// allocation; object key order as stored (a reordered but
// equal model simply misses the cache).
struct Fingerprint {
  std::uint64_t lo = 1469598103934665603ull;
  std::uint64_t hi = 1099511628211ull ^ 0x9E3779B97F4A7C15ull;
  void Mix(std::uint64_t v) {
    lo = (lo ^ v) * 1099511628211ull;
    hi = (hi ^ (v + 0x9E3779B97F4A7C15ull + (hi << 6) +
                (hi >> 2))) *
         14029467366897019727ull;
  }
  void Bytes(const char* data, std::size_t n) {
    // Word-at-a-time: model keys/strings are short and many.
    Mix(n);
    std::size_t i = 0;
    for (; i + 8 <= n; i += 8) {
      std::uint64_t word = 0;
      std::memcpy(&word, data + i, 8);
      Mix(word);
    }
    if (i < n) {
      std::uint64_t word = 0;
      std::memcpy(&word, data + i, n - i);
      Mix(word);
    }
  }
  void Str(std::string_view s) { Bytes(s.data(), s.size()); }
  void Num(double v) {
    std::uint64_t bits = 0;
    static_assert(sizeof(bits) == sizeof(v));
    std::memcpy(&bits, &v, sizeof(bits));
    Mix(bits);
  }
  // Envelope form may embed "components"/"component" copies
  // of data hashed separately; skip those two keys there.
  void EnvelopeValue(const Json& v) {
    if (!v.IsObj()) {
      JsonValue(v);
      return;
    }
    Mix(v.obj.size());
    for (const auto& [k, e] : v.obj) {
      if (k == "components" || k == "component") continue;
      Str(k);
      JsonValue(e);
    }
  }
  void JsonValue(const Json& v) {
    Mix(static_cast<std::uint64_t>(v.kind) + 1);
    switch (v.kind) {
      case Json::Kind::Null: break;
      case Json::Kind::Bool: Mix(v.boolean ? 1 : 0); break;
      case Json::Kind::Num:
        Num(v.num);
        Mix(v.num_is_int ? 1 : 0);
        break;
      case Json::Kind::Str: Str(v.str); break;
      case Json::Kind::Arr:
        Mix(v.arr.size());
        for (const Json& e : v.arr) JsonValue(e);
        break;
      case Json::Kind::Obj:
        Mix(v.obj.size());
        for (const auto& [k, e] : v.obj) {
          Str(k);
          JsonValue(e);
        }
        break;
    }
  }
};

bool ContainsInstanceKind(const Json& v) {
  if (v.IsObj()) {
    if (const Json* kind = v.Get("kind");
        kind && kind->kind == Json::Kind::Str &&
        kind->str == "instance")
      return true;
    for (const auto& [k, e] : v.obj)
      if (ContainsInstanceKind(e)) return true;
  } else if (v.IsArr()) {
    for (const Json& e : v.arr)
      if (ContainsInstanceKind(e)) return true;
  }
  return false;
}

std::pair<std::uint64_t, std::uint64_t> EditorSceneKey(
    const DrawnEditor& editor) {
  Fingerprint fp;
  fp.Str(editor.component_id);
  fp.JsonValue(editor.component);
  fp.JsonValue(editor.library);
  fp.Mix(editor.components.size());
  if (ContainsInstanceKind(editor.component))
    for (const auto& [id, comp] : editor.components) {
      fp.Str(id);
      fp.JsonValue(comp);
    }
  return {fp.lo, fp.hi};
}

Fingerprint SceneFingerprint(const Scene& scene,
                             const EvalOptions& options) {
  Fingerprint fp;
  fp.Mix(scene.valid ? 1 : 0);
  fp.Str(scene.id);
  fp.Num(scene.design_w);
  fp.Num(scene.design_h);
  fp.JsonValue(scene.component);
  fp.EnvelopeValue(scene.envelope);
  // Sibling components only affect evaluation through nested
  // instances; hashing the whole library for a plain component
  // cost more than evaluating it.  With an instance anywhere
  // in the open component, hash every sibling (the child may
  // itself nest further).
  fp.Mix(scene.components.size());
  if (ContainsInstanceKind(scene.component))
    for (const auto& [id, comp] : scene.components) {
      fp.Str(id);
      fp.JsonValue(comp);
    }
  fp.Mix(options.dark ? 1 : 0);
  fp.Str(options.state);
  fp.Mix(options.states.size());
  for (const std::string& s : options.states) fp.Str(s);
  fp.Mix(options.variants.size());
  for (const auto& [k, v] : options.variants) {
    fp.Str(k);
    fp.Str(v);
  }
  fp.Num(options.progress);
  fp.Mix(options.progress_set ? 1 : 0);
  fp.Mix(options.behavior_state.size());
  for (const auto& [k, v] : options.behavior_state) {
    fp.Str(k);
    fp.JsonValue(v);
  }
  fp.Mix(options.property_values.size());
  for (const auto& [k, v] : options.property_values) {
    fp.Str(k);
    fp.Num(v);
  }
  fp.Num(options.size_w);
  fp.Num(options.size_h);
  fp.Mix(options.text_overrides.size());
  for (const auto& [k, v] : options.text_overrides) {
    fp.Str(k);
    fp.Str(v);
  }
  fp.Num(options.root_keyboard_height);
  return fp;
}

}  // namespace

const std::vector<DrawCmd>& EvaluateCached(
    const Scene& scene, const EvalOptions& options,
    EvalCache* cache) {
  if (!cache) {
    // No slot: still return a stable reference via a
    // thread-local scratch (callers pass a real cache).
    thread_local EvalCache scratch;
    cache = &scratch;
  }
  const Fingerprint fp = SceneFingerprint(scene, options);
  if (cache->valid && cache->key_lo == fp.lo &&
      cache->key_hi == fp.hi)
    return cache->cmds;
  cache->cmds = Evaluate(scene, options);
  cache->key_lo = fp.lo;
  cache->key_hi = fp.hi;
  cache->valid = true;
  return cache->cmds;
}

bool HitTest(const Scene& scene, const EvalOptions& options,
             double x, double y) {
  const Json* areas = scene.component.Get("hitAreas");
  if (!areas || !areas->IsArr()) return false;
  const std::vector<DrawCmd> cmds = Evaluate(scene, options);
  const double sx = options.size_w > 0 && scene.design_w > 0
                        ? options.size_w / scene.design_w : 1.0;
  const double sy = options.size_h > 0 && scene.design_h > 0
                        ? options.size_h / scene.design_h : 1.0;
  for (const Json& area : areas->arr) {
    Rect rect;
    if (RectOf(area.Get("rect"), &rect)) {
      if (x >= rect.x * sx && x <= (rect.x + rect.w) * sx &&
          y >= rect.y * sy && y <= (rect.y + rect.h) * sy)
        return true;
      continue;
    }
    const std::string follow = area.Text("follow");
    if (follow.empty() || follow == "rect") continue;
    for (const DrawCmd& cmd : cmds) {
      if ((cmd.kind != DrawCmd::Kind::Fill &&
           cmd.kind != DrawCmd::Kind::Gradient &&
           cmd.kind != DrawCmd::Kind::BrushStamp) ||
          (cmd.layer_id != follow &&
           cmd.layer_id.rfind(follow + "/", 0) != 0))
        continue;
      bool inside = false;
      const auto& pts = cmd.points;
      if (pts.size() < 3) continue;
      for (std::size_t a = 0, b = pts.size() - 1; a < pts.size();
           b = a++) {
        if ((pts[a].y > y) != (pts[b].y > y) &&
            x < (pts[b].x - pts[a].x) * (y - pts[a].y) /
                        (pts[b].y - pts[a].y) +
                    pts[a].x)
          inside = !inside;
      }
      if (inside) return true;
    }
  }
  return false;
}

PreviewFit FitPreview(double rect_w, double rect_h, double design_w,
                      double design_h, double padding) {
  PreviewFit fit;
  if (design_w <= 0 || design_h <= 0) return fit;
  const double avail_w = std::max(1.0, rect_w - padding);
  const double avail_h = std::max(1.0, rect_h - padding);
  fit.scale = std::min(avail_w / design_w, avail_h / design_h);
  fit.w = design_w * fit.scale;
  fit.h = design_h * fit.scale;
  fit.ox = (rect_w - fit.w) / 2.0;
  fit.oy = (rect_h - fit.h) / 2.0;
  return fit;
}

PreviewFit ApplyView(const PreviewFit& fit,
                     const ViewTransform& view) {
  PreviewFit out = fit;
  out.scale = fit.scale * view.scale;
  out.ox = fit.ox + view.tx;
  out.oy = fit.oy + view.ty;
  out.w = fit.w * view.scale;
  out.h = fit.h * view.scale;
  return out;
}

void ZoomView(ViewTransform* view, const PreviewFit& fit,
              double centroid_x, double centroid_y, double ratio) {
  if (!view || ratio <= 0) return;
  const double next =
      std::clamp(view->scale * ratio, 0.25, 8.0);
  const double applied = next / view->scale;
  // Keep the design point under the centroid fixed:
  // c = ox + d*scale*view.scale + t  =>  t' from same d.
  view->tx = centroid_x - fit.ox -
             (centroid_x - fit.ox - view->tx) * applied;
  view->ty = centroid_y - fit.oy -
             (centroid_y - fit.oy - view->ty) * applied;
  view->scale = next;
}

void PanView(ViewTransform* view, double dx, double dy) {
  if (!view) return;
  view->tx += dx;
  view->ty += dy;
}

ToolbarLayout LayoutToolbar(double center_x, double center_y,
                            double canvas_w, double canvas_h,
                            const std::vector<ToolbarObstacle>&
                                obstacles) {
  const double w = std::max(120.0, canvas_w);
  const double h = std::max(120.0, canvas_h);
  // C5追加 orientation: vertical only near the left/right
  // edges (centre within kToolbarEdgeThreshold), horizontal
  // in the middle and at the top/bottom.  Evaluated on every
  // layout, so dragging flips orientation live and the
  // obstacle search below re-settles clear of fixed controls.
  const bool vertical =
      std::min(center_x, w - center_x) <= kToolbarEdgeThreshold;
  const double full =
      std::min(kToolbarLength, (vertical ? h : w) - 16.0);
  // Collision avoidance (user 2026-12-27 overlap screenshot):
  // search push-out candidates breadth-first for the on-canvas
  // position clearing every obstacle (4dp gap) nearest the
  // requested centre.  On a short canvas (style panel open,
  // canvas ~442dp) the full 298 pill has NO clear slot on the
  // left edge (top handles above, magnifier + bottom handles
  // below), so the old code fell back to the clamped position
  // overlapping the magnifier (2026-12-28 residual A).  Retry
  // with shorter pills (one tool cell less each step, paging
  // adapts) until a clear slot exists; only if even the
  // shortest pill cannot clear does the clamped slot stand.
  constexpr double kGap = 4.0;
  for (double length = full;; length -= 44.0) {
    ToolbarLayout out;
    out.vertical = vertical;
    out.length = length;
    const double bw = vertical ? out.thickness : length;
    const double bh = vertical ? length : out.thickness;
    out.x = std::clamp(center_x - bw / 2.0, 4.0,
                       std::max(4.0, w - bw - 4.0));
    out.y = std::clamp(center_y - bh / 2.0, 4.0,
                       std::max(4.0, h - bh - 4.0));
    if (obstacles.empty()) return out;
    auto hits = [&](double x, double y) {
      for (const ToolbarObstacle& o : obstacles) {
        if (o.w <= 0.0 || o.h <= 0.0) continue;
        if (x < o.x + o.w + kGap && x + bw + kGap > o.x &&
            y < o.y + o.h + kGap && y + bh + kGap > o.y)
          return true;
      }
      return false;
    };
    if (!hits(out.x, out.y)) return out;
    const double max_x = std::max(4.0, w - bw - 4.0);
    const double max_y = std::max(4.0, h - bh - 4.0);
    std::vector<std::pair<double, double>> queue{{out.x, out.y}};
    std::vector<std::pair<double, double>> seen;
    double best_x = out.x, best_y = out.y;
    double best_dist = 1e18;
    for (std::size_t qi = 0; qi < queue.size() && qi < 256; ++qi) {
      const auto [x, y] = queue[qi];
      bool dup = false;
      for (const auto& s : seen)
        if (std::abs(s.first - x) < 0.01 &&
            std::abs(s.second - y) < 0.01)
          dup = true;
      if (dup) continue;
      seen.emplace_back(x, y);
      if (x >= 4.0 && x <= max_x && y >= 4.0 && y <= max_y &&
          !hits(x, y)) {
        const double dx = x + bw / 2.0 - center_x;
        const double dy = y + bh / 2.0 - center_y;
        const double dist = dx * dx + dy * dy;
        if (dist < best_dist) {
          best_dist = dist;
          best_x = x;
          best_y = y;
        }
        continue;
      }
      for (const ToolbarObstacle& o : obstacles) {
        if (o.w <= 0.0 || o.h <= 0.0) continue;
        if (!(x < o.x + o.w + kGap && x + bw + kGap > o.x &&
              y < o.y + o.h + kGap && y + bh + kGap > o.y))
          continue;
        queue.emplace_back(o.x - bw - kGap, y);       // push left
        queue.emplace_back(o.x + o.w + kGap, y);      // push right
        queue.emplace_back(x, o.y - bh - kGap);       // push up
        queue.emplace_back(x, o.y + o.h + kGap);      // push down
      }
      // Also try canvas-edge slots (handles sit at the edges, so
      // the clear slot is often flush against the opposite edge).
      queue.emplace_back(4.0, y);
      queue.emplace_back(max_x, y);
      queue.emplace_back(x, 4.0);
      queue.emplace_back(x, max_y);
    }
    if (best_dist < 1e17) {
      out.x = best_x;
      out.y = best_y;
      return out;
    }
    if (length <= 166.0) return out;  // no clear slot at any size
  }
}

int ToolbarToolsPerPage(double length) {
  // Pill chrome: 2x4 padding + 26 drag handle + 4 spacing +
  // 40 page-flip cell + 4 spacing; each tool cell 40 + 4.
  // length >= 78 + 44*n for n tools (298 -> 5, 166 -> 2).
  const int n = static_cast<int>((length - 78.0) / 44.0);
  return std::max(2, n);
}

int ToolbarPageCount(int tool_count, int per_page) {
  if (tool_count <= 0 || per_page <= 0) return 1;
  return (tool_count + per_page - 1) / per_page;
}

ToolbarPageSlice ToolbarPage(int tool_count, int per_page, int page) {
  ToolbarPageSlice out;
  const int pages = ToolbarPageCount(tool_count, per_page);
  out.page = std::clamp(page, 0, pages - 1);
  out.begin = std::min(tool_count, out.page * std::max(1, per_page));
  out.end = std::min(tool_count, out.begin + std::max(1, per_page));
  return out;
}

double SnapValue(double value, double step) {
  if (step <= 0) return value;
  return std::round(value / step) * step;
}

double GuideSnap(double value,
                 const std::vector<double>& candidates,
                 double threshold, bool* snapped) {
  double best = value;
  double best_dist = threshold;
  bool hit = false;
  for (double candidate : candidates) {
    const double dist = std::abs(candidate - value);
    if (dist <= best_dist) {
      best_dist = dist;
      best = candidate;
      hit = true;
    }
  }
  if (snapped) *snapped = hit;
  return best;
}

std::pair<double, double> ResolveNodeSize(double declared_w,
                                          double declared_h,
                                          const Scene& scene) {
  return {declared_w > 0 ? declared_w : scene.design_w,
          declared_h > 0 ? declared_h : scene.design_h};
}

// --------------------------------------- completeness (§8.6)
namespace {

bool IsInteractive(const Json& comp) {
  if (const Json* events = comp.Get("events");
      events && events->IsArr() && !events->arr.empty())
    return true;
  if (const Json* areas = comp.Get("hitAreas");
      areas && areas->IsArr() && !areas->arr.empty())
    return true;
  if (const Json* sem = comp.Get("semantics"); sem && sem->IsObj()) {
    if (sem->BoolOr("focusable")) return true;
    const std::string role = sem->Text("role");
    return role == "button" || role == "switch" ||
           role == "checkbox" || role == "slider" ||
           role == "textbox" || role == "link" || role == "tab" ||
           role == "radio" || role == "list";
  }
  return false;
}

void WalkLayers(const Json& layers,
                std::vector<const Json*>* out) {
  if (!layers.IsArr()) return;
  for (const Json& layer : layers.arr) {
    out->push_back(&layer);
    if (const Json* children = layer.Get("layers");
        children && children->IsArr())
      WalkLayers(*children, out);
  }
}

std::vector<const Json*> AllLayers(const Json& comp) {
  std::vector<const Json*> out;
  if (const Json* layers = comp.Get("layers")) WalkLayers(*layers, &out);
  return out;
}

// Paint references in one paint object: token names + whether a
// literal colour is written instead of a token.
void PaintRefs(const Json* paint, std::vector<std::string>* tokens,
               bool* hardcoded) {
  if (!paint) return;
  if (paint->kind == Json::Kind::Str &&
      !paint->str.empty() && paint->str[0] == '#')
    *hardcoded = true;
  if (!paint->IsObj()) return;
  if (!paint->Text("token").empty())
    tokens->push_back(paint->Text("token"));
  if (paint->Get("color")) *hardcoded = true;
  if (const Json* gradient = paint->Get("gradient");
      gradient && gradient->IsObj())
    if (const Json* stops = gradient->Get("stops");
        stops && stops->IsArr())
      for (const Json& stop : stops->arr) PaintRefs(&stop, tokens, hardcoded);
  if (const Json* backdrop = paint->Get("backdrop");
      backdrop && backdrop->IsObj())
    PaintRefs(backdrop, tokens, hardcoded);
}

std::pair<double, double> DesignSizeOf(const Json& comp) {
  double w = 0, h = 0;
  PairOf(comp.Get("designSize"), &w, &h);
  return {w, h};
}

}  // namespace

bool ValidationReport::ok() const { return errors() == 0; }
int ValidationReport::errors() const {
  int n = 0;
  for (const auto& i : issues) if (i.severity == "error") ++n;
  return n;
}
int ValidationReport::warnings() const {
  int n = 0;
  for (const auto& i : issues) if (i.severity == "warning") ++n;
  return n;
}
bool ValidationReport::HasCode(const std::string& code) const {
  for (const auto& i : issues) if (i.code == code) return true;
  return false;
}

ValidationReport ValidateLibrary(
    const Json& library,
    const std::map<std::string, Json>& components,
    const std::vector<std::string>& target_capabilities) {
  ValidationReport report;
  auto add = [&](const std::string& code, const std::string& comp,
                 const std::string& location,
                 const std::string& severity,
                 const std::string& message) {
    report.issues.push_back({code, comp, location, severity, message});
  };
  // Token tables per theme (flat table counts for both).
  std::map<std::string, std::vector<std::string>> theme_tokens;
  for (const char* theme : {"light", "dark"}) {
    if (const Json* tokens = library.Get("tokens")) {
      const Json* table = tokens->Get(theme);
      if (!table) table = tokens;
      if (table && table->IsObj())
        for (const auto& [name, value] : table->obj)
          if (value.kind == Json::Kind::Str)
            theme_tokens[theme].push_back(name);
    }
  }
  auto token_known = [&](const std::string& theme,
                         const std::string& name) {
    const auto& names = theme_tokens[theme];
    return std::find(names.begin(), names.end(), name) != names.end();
  };
  // Brush table (BRUSH-MODEL §6): definitions validated,
  // duplicate ids named; stroke layers below resolve ref
  // against this table only (exporter口径).
  std::vector<std::string> brush_ids;
  if (const Json* brushes = library.Get("brushes");
      brushes && brushes->IsArr()) {
    for (const Json& def : brushes->arr) {
      const std::string bid = def.Text("id");
      if (!bid.empty() &&
          std::find(brush_ids.begin(), brush_ids.end(), bid) !=
              brush_ids.end())
        add("duplicate-brush", "", "brushes/" + bid, "error",
            "画笔 id 重复：" + bid);
      brush_ids.push_back(bid);
      std::string brush_error;
      if (!ValidateBrushDefinition(def, &brush_error)) {
        const std::size_t colon = brush_error.find(':');
        add(colon == std::string::npos
                ? "bad-brush"
                : brush_error.substr(0, colon),
            "", "brushes/" + bid, "error", brush_error);
      }
    }
  }
  const Json* budgets = library.Get("budgets");
  const double max_layers = budgets ? budgets->Num("maxLayers", 64) : 64;
  const double max_vertices =
      budgets ? budgets->Num("maxVertices", 4096) : 4096;
  const double max_shadow =
      budgets ? budgets->Num("maxShadowArea", 200000) : 200000;
  const double max_backdrop =
      budgets ? budgets->Num("maxBackdropArea", 200000) : 200000;
  const Json* icons = library.Get("icons");
  const Json* motions = library.Get("motions");
  std::vector<std::string> inferred_caps;
  auto infer = [&](const std::string& cap) {
    if (std::find(inferred_caps.begin(), inferred_caps.end(), cap) ==
        inferred_caps.end())
      inferred_caps.push_back(cap);
  };
  int interactive_count = 0;

  for (const auto& [comp_id, comp] : components) {
    const bool interactive = IsInteractive(comp);
    if (interactive) ++interactive_count;
    const auto layers = AllLayers(comp);
    // P2 reference sets for behavior/binding checks.
    std::vector<std::string> property_ids, event_ids, layer_ids;
    if (const Json* props = comp.Get("properties");
        props && props->IsArr())
      for (const Json& prop : props->arr)
        property_ids.push_back(prop.Text("id"));
    if (const Json* events = comp.Get("events");
        events && events->IsArr())
      for (const Json& event : events->arr)
        event_ids.push_back(event.Text("id"));
    for (const Json* layer : layers)
      layer_ids.push_back(layer->Text("id"));
    auto known_id = [](const std::vector<std::string>& ids,
                       const std::string& id) {
      return std::find(ids.begin(), ids.end(), id) != ids.end();
    };
    // Custom states named by the stateMachine are declared
    // states, not unknown-state warnings (P2).
    std::vector<std::string> machine_states;
    if (const Json* machine = comp.Get("stateMachine");
        machine && machine->IsObj()) {
      if (!machine->Text("initial").empty())
        machine_states.push_back(machine->Text("initial"));
      if (const Json* transitions = machine->Get("transitions");
          transitions && transitions->IsArr())
        for (const Json& tr : transitions->arr) {
          machine_states.push_back(tr.Text("from"));
          machine_states.push_back(tr.Text("to"));
        }
    }
    // 1. State completeness.
    if (interactive) {
      std::vector<std::string> declared;
      if (const Json* states = comp.Get("states");
          states && states->IsArr())
        for (const Json& s : states->arr)
          if (s.kind == Json::Kind::Str) declared.push_back(s.str);
      if (const Json* over = comp.Get("stateOverrides");
          over && over->IsObj())
        for (const auto& [name, value] : over->obj) {
          (void)value;
          declared.push_back(name);
        }
      for (const char* need : {"pressed", "disabled", "focused"})
        if (std::find(declared.begin(), declared.end(), need) ==
            declared.end())
          add("missing-state", comp_id, std::string("states/") + need,
              "warning",
              std::string("交互组件缺") + need + "态长相");
      for (const std::string& name : declared) {
        bool known = known_id(machine_states, name);
        for (const char* s : kStateOrder) known = known || name == s;
        if (!known)
          add("unknown-state", comp_id, "states/" + name, "warning",
              "状态名不在全状态集内：" + name);
      }
    }
    // Variant axis sanity.
    if (const Json* axes = comp.Get("variantAxes");
        axes && axes->IsArr() && !axes->arr.empty()) {
      infer("variantAxis");
      for (const Json& axis : axes->arr) {
        const std::string def = axis.Text("default");
        bool ok = def.empty();
        if (const Json* values = axis.Get("values");
            values && values->IsArr())
          for (const Json& v : values->arr)
            if (v.kind == Json::Kind::Str && v.str == def) ok = true;
        if (!ok)
          add("unknown-variant-value", comp_id,
              "variantAxes/" + axis.Text("id"), "error",
              "变体轴默认值不在 values 内：" + def);
      }
    }
    double vertices = 0, shadow_area = 0, backdrop_area = 0;
    for (const Json* layer : layers) {
      const std::string lid = layer->Text("id");
      const std::string kind = layer->Text("kind");
      // 2. Tokens / hardcoded colours.
      for (const char* field : {"fill", "stroke", "shadow"}) {
        std::vector<std::string> refs;
        bool hardcoded = false;
        PaintRefs(layer->Get(field), &refs, &hardcoded);
        for (const std::string& name : refs)
          for (const char* theme : {"light", "dark"})
            if (!token_known(theme, name))
              add("missing-token", comp_id,
                  lid + "/" + field + "/" + name, "error",
                  std::string(theme) + " 主题缺令牌 " + name);
        if (hardcoded)
          add("hardcoded-color", comp_id, lid + "/" + field,
              "warning", "图层写死颜色未引令牌");
      }
      if (const Json* fill = layer->Get("fill");
          fill && fill->IsObj() && fill->Get("gradient"))
        infer("gradientFill");
      // C4 radial gradient / stroke style: capability infer +
      // named validation (drawlib codes).
      for (const char* field : {"fill", "stroke"}) {
        const Json* paint = layer->Get(field);
        if (!paint || !paint->IsObj()) continue;
        if (const Json* gradient = paint->Get("gradient");
            gradient && gradient->IsObj()) {
          const std::string gtype =
              gradient->Text("type", "linear");
          if (gtype != "linear" && gtype != "radial")
            add("bad-gradient-type", comp_id,
                lid + "/" + field + "/gradient/type", "error",
                "渐变 type 须为 linear/radial：" + gtype);
          if (gtype == "radial") {
            infer("radialGradient");
            double cx = 0.5, cy = 0.5;
            const bool center_ok =
                !gradient->Get("center") ||
                (PairOf(gradient->Get("center"), &cx, &cy) &&
                 cx >= 0 && cx <= 1 && cy >= 0 && cy <= 1);
            if (!center_ok)
              add("bad-gradient-center", comp_id,
                  lid + "/" + field + "/gradient/center", "error",
                  "径向渐变 center 须为 [0..1,0..1]");
            const double radius = gradient->Num("radius", 0.5);
            if (!(radius > 0 && radius <= 4))
              add("bad-gradient-radius", comp_id,
                  lid + "/" + field + "/gradient/radius", "error",
                  "径向渐变 radius 须在 (0,4]");
          }
          if (const Json* stops = gradient->Get("stops");
              stops && stops->IsArr() && stops->arr.size() > 8)
            add("gradient-stops-too-many", comp_id,
                lid + "/" + field + "/gradient/stops", "error",
                "渐变 stops 至多 8 个");
        }
      }
      if (const Json* stroke = layer->Get("stroke");
          stroke && stroke->IsObj()) {
        if (stroke->Get("gradient")) infer("gradientFill");
        const bool styled = stroke->Get("dash") ||
                            stroke->Get("cap") ||
                            stroke->Get("join") ||
                            stroke->Get("align");
        if (styled) infer("strokeStyle");
        if (const Json* dash = stroke->Get("dash");
            dash && (!dash->IsObj() || !(dash->Num("on") > 0) ||
                     dash->Num("off", -1) < 0))
          add("bad-stroke-dash", comp_id, lid + "/stroke/dash",
              "error", "虚线 dash 须为 {on>0,off>=0,offset?}");
        const std::string cap = stroke->Text("cap", "butt");
        if (cap != "butt" && cap != "round" && cap != "square")
          add("bad-stroke-cap", comp_id, lid + "/stroke/cap",
              "error", "描边端点 cap 须为 butt/round/square：" + cap);
        const std::string join = stroke->Text("join", "miter");
        if (join != "miter" && join != "round" && join != "bevel")
          add("bad-stroke-join", comp_id, lid + "/stroke/join",
              "error", "描边连接 join 须为 miter/round/bevel：" + join);
        const std::string align = stroke->Text("align", "center");
        if (align != "center" && align != "inside" &&
            align != "outside")
          add("bad-stroke-align", comp_id, lid + "/stroke/align",
              "error",
              "描边对齐 align 须为 center/inside/outside：" + align);
      }
      if (layer->Get("shadow")) infer("shadow");
      if (layer->Get("backdropBlur") || layer->Get("backdrop"))
        infer("backdropBlur");
      if (const Json* fill = layer->Get("fill");
          fill && fill->IsObj() && fill->Get("backdrop")) {
        infer("backdropBlur");
        // Exactly one of token/color/gradient/backdrop (P2).
        if (fill->Get("token") || fill->Get("color") ||
            fill->Get("gradient"))
          add("backdrop-paint-conflict", comp_id, lid + "/fill",
              "error",
              "fill 同时写了 backdrop 与 token/color/gradient");
        const Rect own = NaturalRect(*layer);
        backdrop_area += own.w * own.h;
      }
      if (const Json* brush = layer->Get("brush")) {
        infer("brushStamp");
        if (!brush->IsObj()) {
          add("bad-brush-layer", comp_id, lid + "/brush", "error",
              "brush 须为对象 {ref|definition, size, ...}");
        } else {
          const bool has_ref = brush->Get("ref") != nullptr;
          const bool has_def = brush->Get("definition") != nullptr;
          if (has_ref == has_def)
            add("bad-brush-ref", comp_id, lid + "/brush", "error",
                "brush 须恰有 ref 或 definition 之一");
          if (has_ref &&
              std::find(brush_ids.begin(), brush_ids.end(),
                        brush->Text("ref")) == brush_ids.end())
            add("unknown-brush", comp_id, lid + "/brush/ref",
                "error",
                "引用未知画笔：" + brush->Text("ref") +
                    "（须在 library.brushes 声明）");
          if (has_def) {
            std::string brush_error;
            if (!ValidateBrushDefinition(*brush->Get("definition"),
                                         &brush_error))
              add("bad-brush", comp_id, lid + "/brush/definition",
                  "error", brush_error);
          }
          const double brush_size = brush->Num("size", 16.0);
          if (!(brush_size > 0) || brush_size > 512)
            add("bad-brush-size", comp_id, lid + "/brush/size",
                "error", "brush.size 须在 (0,512]");
          if (const Json* params = brush->Get("params")) {
            std::string brush_error;
            if (!ValidateBrushParams(*params, &brush_error)) {
              const std::size_t colon = brush_error.find(':');
              add(colon == std::string::npos
                      ? "bad-brush-params"
                      : brush_error.substr(0, colon),
                  comp_id, lid + "/brush/params", "error",
                  brush_error);
            }
          }
          if (layer->Get("stroke"))
            add("brush-stroke-unsupported", comp_id,
                lid + "/stroke", "error",
                "笔画图层不带 stroke（宽度由画笔决定）");
          if (layer->Get("shadow"))
            add("brush-shadow-unsupported", comp_id,
                lid + "/shadow", "error",
                "笔画图层不带 shadow（发光用 glow 参数）");
        }
      }
      if (const Json* binding = layer->Get("positionBinding");
          binding && binding->IsObj()) {
        if (!known_id(property_ids, binding->Text("property")))
          add("unknown-position-property", comp_id,
              lid + "/positionBinding/property", "error",
              "positionBinding 引用未声明属性：" +
                  binding->Text("property"));
        if (!known_id(layer_ids, binding->Text("pathLayer")))
          add("unknown-position-path", comp_id,
              lid + "/positionBinding/pathLayer", "error",
              "positionBinding 路径图层不存在：" +
                  binding->Text("pathLayer"));
      }
      // 3/4. Text policy + density thresholds.
      if (kind == "text") {
        std::string overflow = layer->Text("overflow");
        double font = layer->Num("fontSize", 0);
        if (const Json* styles = library.Get("textStyles"))
          if (const Json* style = styles->Get(layer->Text("style").c_str())) {
            if (overflow.empty()) overflow = style->Text("overflow");
            if (font <= 0) font = style->Num("fontSize", 0);
            const std::string ct = style->Text("colorToken");
            if (!ct.empty())
              for (const char* theme : {"light", "dark"})
                if (!token_known(theme, ct))
                  add("missing-token", comp_id,
                      lid + "/colorToken/" + ct, "error",
                      std::string(theme) + " 主题缺令牌 " + ct);
          }
        if (overflow.empty())
          add("text-overflow-policy", comp_id, lid, "warning",
              "文字图层无溢出策略（overflow）");
        if (font > 0 && font < 11)
          add("small-text", comp_id, lid, "warning",
              "字号小于 11dp，小尺寸下不可辨");
      }
      if (const Json* stroke = layer->Get("stroke");
          stroke && stroke->IsObj()) {
        const double w = stroke->Num("width", 1.0);
        if (w > 0 && w < 1.0)
          add("small-stroke", comp_id, lid, "warning",
              "描边小于 1dp，小尺寸下不可辨");
      }
      // References (item 10) + capability inference (item 11).
      if (kind == "instance") {
        infer("nestedInstance");
        const std::string child = layer->Text("component");
        if (!components.count(child))
          add("unknown-instance", comp_id, lid, "error",
              "嵌套实例引用不存在的组件：" + child);
      }
      if (kind == "icon") {
        infer("iconDraw");
        const std::string icon = layer->Text("icon");
        if (!icons || !icons->Get(icon.c_str()))
          add("unknown-icon", comp_id, lid, "error",
              "图标引用不存在：" + icon);
      }
      // 8. Budgets (vertices / shadow area accumulation).
      if (const Json* shape = layer->Get("shape"); shape && shape->IsObj()) {
        if (const Json* anchors = shape->Get("anchors");
            anchors && anchors->IsArr())
          vertices += static_cast<double>(anchors->arr.size());
        if (const Json* points = shape->Get("points");
            points && points->IsArr())
          vertices += static_cast<double>(points->arr.size());
      }
      if (const Json* shadow = layer->Get("shadow");
          shadow && shadow->IsObj()) {
        const auto [dw, dh] = DesignSizeOf(comp);
        const double blur = shadow->Num("blur");
        shadow_area += (dw + 2 * blur) * (dh + 2 * blur);
      }
    }
    if (static_cast<double>(layers.size()) > max_layers)
      add("budget-layers", comp_id, "layers", "warning",
          "图层数超预算");
    if (vertices > max_vertices)
      add("budget-vertices", comp_id, "layers", "warning",
          "顶点数超预算");
    if (shadow_area > max_shadow)
      add("budget-shadow-area", comp_id, "layers", "warning",
          "阴影面积超预算");
    if (backdrop_area > max_backdrop)
      add("budget-backdrop-area", comp_id, "layers", "warning",
          "毛玻璃面积超预算");
    // 5/9. Accessibility + semantic bridge reachability.
    if (interactive) {
      const Json* sem = comp.Get("semantics");
      const std::string role = sem ? sem->Text("role") : "";
      if (role.empty())
        add("missing-role", comp_id, "semantics/role", "error",
            "交互组件缺无障碍角色");
      const bool has_label =
          sem && (!sem->Text("label").empty() ||
                  !sem->Text("labelFrom").empty());
      if (!has_label && role == "textbox")
        add("missing-textbox-label", comp_id, "semantics/label",
            "error", "textbox 角色缺无障碍标签（TalkBack 播报）");
      else if (!has_label)
        add("missing-label", comp_id, "semantics/label", "error",
            "交互组件缺无障碍标签");
      if (role == "textbox" &&
          (!sem || sem->Text("valueFrom").empty()))
        add("missing-textbox-value", comp_id,
            "semantics/valueFrom", "warning",
            "textbox 未以 valueFrom 指向文本属性");
      if (role != "textbox") {
        bool has_text_edit = false;
        if (const Json* behaviors = comp.Get("behaviors");
            behaviors && behaviors->IsArr())
          for (const Json& behavior : behaviors->arr)
            has_text_edit = has_text_edit ||
                IsTextEditPrimitive(behavior.Text("primitive"));
        if (has_text_edit)
          add("missing-textbox-role", comp_id, "semantics/role",
              "warning",
              "有 textEdit 但 semantics.role 不是 textbox");
      }
      if (sem && !sem->Text("valueFrom").empty() &&
          !known_id(property_ids, sem->Text("valueFrom")))
        add("unknown-value-from", comp_id, "semantics/valueFrom",
            "error",
            "semantics.valueFrom 引用未声明属性：" +
                sem->Text("valueFrom"));
      if (!sem || sem->Text("stableId").empty())
        add("missing-stable-id", comp_id, "semantics/stableId",
            "warning", "交互组件无语义桥稳定标识");
      bool small = false;
      if (const Json* areas = comp.Get("hitAreas");
          areas && areas->IsArr())
        for (const Json& area : areas->arr) {
          Rect rect;
          if (RectOf(area.Get("rect"), &rect) &&
              (rect.w < 44 || rect.h < 44))
            small = true;
        }
      const auto [dw, dh] = DesignSizeOf(comp);
      if (dw > 0 && dh > 0 && (dw < 44 || dh < 44)) small = true;
      if (small)
        add("small-hit-target", comp_id, "hitAreas", "warning",
            "点击区小于最小触摸目标 44dp");
    }
    // 7. Reduced motion + motion references.
    if (const Json* animations = comp.Get("animations");
        animations && animations->IsArr())
      for (const Json& anim : animations->arr) {
        if (const Json* binding = anim.Get("progressBinding");
            binding && binding->IsObj()) {
          infer("progressBinding");
          if (!binding->Text("property").empty() &&
              !known_id(property_ids, binding->Text("property")))
            add("unknown-progress-property", comp_id,
                "animations/" + anim.Text("id") +
                    "/progressBinding/property",
                "error",
                "progressBinding 引用未声明属性：" +
                    binding->Text("property"));
          if (!binding->Text("behavior").empty()) {
            bool found = false;
            for (const BehaviorInfo& info : BehaviorsOf(comp))
              found = found || info.id == binding->Text("behavior");
            if (!found)
              add("unknown-progress-behavior", comp_id,
                  "animations/" + anim.Text("id") +
                      "/progressBinding/behavior",
                  "error",
                  "progressBinding 引用不存在的行为：" +
                      binding->Text("behavior"));
          }
        }
        const std::string motion = anim.Text("motion");
        if (!motion.empty() &&
            (!motions || !motions->Get(motion.c_str())))
          add("unknown-motion", comp_id,
              "animations/" + anim.Text("id"), "error",
              "动效引用不存在：" + motion);
        bool infinite = false;
        if (const Json* loop = anim.Get("loop"); loop && loop->IsObj()) {
          const Json* count = loop->Get("count");
          infinite = count && count->kind == Json::Kind::Str &&
                     count->str == "infinite";
        }
        const bool large = anim.Num("durationMs") > 2000;
        if ((infinite || large) &&
            anim.Text("reducedMotion") != "final")
          add("reduced-motion", comp_id,
              "animations/" + anim.Text("id"), "warning",
              "无限循环/长动画无减少动效替代终态");
      }
    // 10. Escape hatches + behaviour wiring.
    if (const Json* hatches = comp.Get("escapeHatches");
        hatches && hatches->IsArr())
      for (const Json& hatch : hatches->arr)
        add("escape-hatch", comp_id,
            "escapeHatches/" + hatch.Text("id"), "warning",
            "含逃生口挂点，导出须清单明示");
    // Known primitives: the P3 table (drawlib/1.3) plus legacy
    // spellings kept known so older models do not regress.
    // Legacy input/textInput map to textEdit (P3-CONTRACT) and
    // are wired; they take the textEdit checks below.
    static const char* kLegacyPrimitives[] = {
        "longPress", "toggle", "slider", "textInput", "hover",
        "swipe", "pinch", "semantics"};
    if (const Json* behaviors = comp.Get("behaviors");
        behaviors && behaviors->IsArr()) {
      std::vector<std::string> seen_ids;
      for (const Json& behavior : behaviors->arr) {
        const std::string prim = behavior.Text("primitive");
        const std::string bid = BehaviorIdOf(behavior);
        const BehaviorPrimitiveSpec* spec = FindPrimitive(prim);
        if (!spec && prim == "textInput")
          spec = FindPrimitive("textEdit");
        bool legacy = false;
        for (const char* p : kLegacyPrimitives)
          legacy = legacy || prim == p;
        if (IsTextEditPrimitive(prim)) {
          infer("textEdit");
          infer("imeComposition");
          infer("clipboard");
        }
        if (!spec && !legacy)
          add("unwired-behavior", comp_id, "behaviors/" + prim,
              "error", "声明了未接线行为原语：" + prim);
        else if (spec && !spec->wired)
          add("unwired-behavior", comp_id, "behaviors/" + bid,
              "error", "原语已知但未接线：" + prim);
        if (known_id(seen_ids, bid))
          add("duplicate-behavior-id", comp_id,
              "behaviors/" + bid, "error",
              "行为 id 在组件内重复：" + bid);
        seen_ids.push_back(bid);
        if (spec && !spec->capability.empty())
          infer(spec->capability);
        if (prim == "valueDrag")
          if (const Json* params = behavior.Get("params");
              params && params->Text("axis") == "path")
            infer("pathScrub");
        // property/event wiring (P2): select/valueDrag/overlay
        // must name both; any named reference must exist.
        const std::string property = behavior.Text("property");
        const std::string event = behavior.Text("event");
        // textEdit property/event codes align with drawlib
        // (missing-text-edit-*); other primitives keep the
        // generic missing-behavior-* names.
        if (spec && spec->needs_property && property.empty())
          add(IsTextEditPrimitive(prim)
                  ? "missing-text-edit-property"
                  : "missing-behavior-property",
              comp_id, "behaviors/" + bid + "/property", "error",
              prim + " 缺 property 接线");
        if (spec && spec->needs_event && event.empty())
          add(IsTextEditPrimitive(prim)
                  ? "missing-text-edit-event"
                  : "missing-behavior-event",
              comp_id, "behaviors/" + bid + "/event", "error",
              prim + " 缺 event 接线");
        if (!property.empty() && !known_id(property_ids, property))
          add("unknown-behavior-property", comp_id,
              "behaviors/" + bid + "/property", "error",
              "行为引用未声明属性：" + property);
        if (!event.empty() && !known_id(event_ids, event))
          add("unknown-behavior-event", comp_id,
              "behaviors/" + bid + "/event", "error",
              "行为引用未声明事件：" + event);
        // textEdit completeness (P3): textLayer/placeholder/
        // enum params/maxLength/validate/submitEvent, named.
        if (IsTextEditPrimitive(prim)) {
          const Json* params = behavior.Get("params");
          const Json empty = Json::ObjOf({});
          const Json& p =
              params && params->IsObj() ? *params : empty;
          const std::string where = "behaviors/" + bid;
          const std::string text_layer = p.Text("textLayer");
          if (text_layer.empty())
            add("missing-text-edit-layer", comp_id,
                where + "/params/textLayer", "error",
                prim + " 缺 params.textLayer");
          else if (!known_id(layer_ids, text_layer))
            add("unknown-text-edit-layer", comp_id,
                where + "/params/textLayer", "error",
                "textLayer 图层不存在：" + text_layer);
          else {
            for (const Json* layer : layers)
              if (layer->Text("id") == text_layer &&
                  layer->Text("kind") != "text")
                add("bad-text-edit-layer", comp_id,
                    where + "/params/textLayer", "error",
                    "textLayer 不是文字图层：" + text_layer);
          }
          if (p.Text("placeholder").empty())
            add("missing-text-placeholder", comp_id,
                where + "/params/placeholder", "warning",
                prim + " 缺 placeholder");
          const std::string input_type =
              p.Text("inputType", "text");
          bool type_ok = false;
          for (const char* v : {"text", "number", "password",
                                "email", "phone", "search"})
            type_ok = type_ok || input_type == v;
          if (!type_ok)
            add("unknown-input-type", comp_id,
                where + "/params/inputType", "error",
                "inputType 未知值：" + input_type);
          const std::string action = p.Text("action");
          bool action_ok = action.empty();
          for (const char* v :
               {"done", "next", "search", "send", "none"})
            action_ok = action_ok || action == v;
          if (!action_ok)
            add("unknown-text-action", comp_id,
                where + "/params/action", "error",
                "action 未知值：" + action);
          if (const Json* max_len = p.Get("maxLength");
              max_len &&
              (max_len->kind != Json::Kind::Num ||
               max_len->num < 1 ||
               max_len->num != std::round(max_len->num)))
            add("invalid-max-length", comp_id,
                where + "/params/maxLength", "error",
                "maxLength 须为正整数");
          if (const Json* validate = p.Get("validate")) {
            bool ok = validate->IsObj();
            if (ok && validate->Get("required") &&
                validate->Get("required")->kind !=
                    Json::Kind::Bool)
              ok = false;
            if (ok && validate->Get("minLength") &&
                (validate->Get("minLength")->kind !=
                     Json::Kind::Num ||
                 validate->Num("minLength") < 0))
              ok = false;
            if (ok && validate->Get("pattern") &&
                validate->Get("pattern")->kind !=
                    Json::Kind::Str)
              ok = false;
            if (!ok)
              add("invalid-validate", comp_id,
                  where + "/params/validate", "error",
                  "validate 须为 {required?,minLength?,pattern?}");
          }
          const std::string submit = p.Text("submitEvent");
          if (!submit.empty() && !known_id(event_ids, submit))
            add("unknown-behavior-event", comp_id,
                where + "/params/submitEvent", "error",
                "submitEvent 引用未声明事件：" + submit);
        }
        // Overlay dialog modal: focus trap needs traversal.
        if (prim == "overlay") {
          const Json* params = behavior.Get("params");
          if (params && params->Text("kind") == "dialog" &&
              params->BoolOr("modal"))
            infer("focusTraversal");
        }
      }
    }
    // stateMachine list (P2): from/to/initial must be declared
    // states (canonical set, states[], stateOverrides keys, or
    // custom names declared in states[]); animation must exist.
    if (const Json* machine = comp.Get("stateMachine");
        machine && machine->IsObj()) {
      infer("stateMachine");
      std::vector<std::string> declared_states;
      for (const char* name : kStateOrder)
        declared_states.push_back(name);
      if (const Json* states = comp.Get("states");
          states && states->IsArr())
        for (const Json& state : states->arr)
          if (state.kind == Json::Kind::Str)
            declared_states.push_back(state.str);
      if (const Json* over = comp.Get("stateOverrides");
          over && over->IsObj())
        for (const auto& [name, value] : over->obj) {
          (void)value;
          declared_states.push_back(name);
        }
      auto check_state = [&](const std::string& name,
                             const std::string& where) {
        if (!name.empty() && !known_id(declared_states, name))
          add("unknown-state-machine-state", comp_id, where,
              "error", "状态机引用未声明状态：" + name);
      };
      check_state(machine->Text("initial"),
                  "stateMachine/initial");
      std::vector<std::string> animation_ids;
      if (const Json* animations = comp.Get("animations");
          animations && animations->IsArr())
        for (const Json& anim : animations->arr)
          animation_ids.push_back(anim.Text("id"));
      if (const Json* transitions = machine->Get("transitions");
          transitions && transitions->IsArr())
        for (std::size_t i = 0; i < transitions->arr.size();
             ++i) {
          const Json& tr = transitions->arr[i];
          const std::string where =
              "stateMachine/transitions/" + std::to_string(i);
          check_state(tr.Text("from"), where + "/from");
          check_state(tr.Text("to"), where + "/to");
          if (!tr.Text("animation").empty() &&
              !known_id(animation_ids, tr.Text("animation")))
            add("unknown-state-machine-animation", comp_id,
                where + "/animation", "error",
                "状态机引用不存在的动画：" +
                    tr.Text("animation"));
        }
    }
  }
  // Instance cycles (item 10, whole-library graph).
  {
    std::map<std::string, std::vector<std::string>> edges;
    for (const auto& [comp_id, comp] : components)
      for (const Json* layer : AllLayers(comp))
        if (layer->Text("kind") == "instance" &&
            components.count(layer->Text("component")))
          edges[comp_id].push_back(layer->Text("component"));
    std::map<std::string, int> mark;  // 0 unvisited 1 in-stack 2 done
    std::function<void(const std::string&)> visit =
        [&](const std::string& node) {
          mark[node] = 1;
          for (const std::string& next : edges[node]) {
            if (mark[next] == 1)
              add("instance-cycle", node, "instance/" + next, "error",
                  "嵌套实例引用成环：" + node + " -> " + next);
            else if (mark[next] == 0)
              visit(next);
          }
          mark[node] = 2;
        };
    for (const auto& [comp_id, comp] : components) {
      (void)comp;
      if (mark[comp_id] == 0) visit(comp_id);
    }
  }
  // 6. Focus order.
  {
    const Json* order = library.Get("focusOrder");
    const bool has_order =
        order && order->IsArr() && !order->arr.empty();
    if (interactive_count > 1 && !has_order)
      add("missing-focus-order", "", "focusOrder", "warning",
          "可聚焦组件集未声明焦点顺序");
    if (has_order) {
      std::vector<std::string> seen;
      for (const Json& entry : order->arr) {
        if (entry.kind != Json::Kind::Str) continue;
        if (!components.count(entry.str))
          add("focus-order-unknown", "", "focusOrder/" + entry.str,
              "error", "焦点顺序引用不存在的组件");
        if (std::find(seen.begin(), seen.end(), entry.str) !=
            seen.end())
          add("focus-order-cycle", "", "focusOrder/" + entry.str,
              "error", "焦点顺序重复/成环：" + entry.str);
        seen.push_back(entry.str);
      }
    }
  }
  // 10. Library structure.
  if (!library.Get("root"))
    add("missing-root", "", "root", "error", "库无根容器声明");
  // Root insets / keyboard avoidance / dark mode (P3).
  if (const Json* root = library.Get("root");
      root && root->IsObj()) {
    if (const Json* insets = root->Get("insets");
        insets && insets->IsObj()) {
      infer("rootInsets");
      for (const char* side :
           {"top", "bottom", "left", "right"})
        if (insets->Num(side) < 0)
          add("negative-root-inset", "",
              std::string("root/insets/") + side, "error",
              std::string("root inset 为负值：") + side);
    }
    const std::string avoidance =
        root->Text("keyboardAvoidance");
    if (!avoidance.empty()) {
      if (avoidance != "resize" && avoidance != "pan" &&
          avoidance != "none")
        add("unknown-keyboard-avoidance", "",
            "root/keyboardAvoidance", "error",
            "keyboardAvoidance 未知值：" + avoidance);
      else if (avoidance != "none")
        infer("keyboardAvoidance");
    }
    const std::string dark_mode = root->Text("darkMode");
    if (!dark_mode.empty() && dark_mode != "follow" &&
        dark_mode != "light" && dark_mode != "dark")
      add("unknown-root-dark-mode", "", "root/darkMode", "error",
          "darkMode 未知值：" + dark_mode);
  }
  {
    const Json* examples = library.Get("examples");
    if (!examples || !examples->IsArr() || examples->arr.empty())
      add("missing-example", "", "examples", "warning", "库无示例");
    else
      for (const Json& entry : examples->arr)
        if (entry.kind == Json::Kind::Str &&
            !components.count(entry.str))
          add("unknown-example", "", "examples/" + entry.str,
              "error", "示例引用不存在的组件");
  }
  if (const Json* deps = library.Get("dependencies");
      deps && deps->IsArr())
    for (const Json& dep : deps->arr)
      if (dep.Text("version").empty())
        add("dependency-unlocked", "",
            "dependencies/" + dep.Text("id"), "warning",
            "依赖未锁定版本：" + dep.Text("id"));
  // 11. Target capabilities.
  if (target_capabilities.empty()) {
    report.not_checked.push_back(
        "target-capability(§8.6-11:未选目标,工具侧导出时判)");
  } else {
    auto has_cap = [&](const std::string& cap) {
      return std::find(target_capabilities.begin(),
                       target_capabilities.end(), cap) !=
             target_capabilities.end();
    };
    std::vector<std::string> required = inferred_caps;
    if (const Json* caps = library.Get("capabilities");
        caps && caps->IsObj()) {
      if (const Json* req = caps->Get("required");
          req && req->IsArr())
        for (const Json& c : req->arr)
          if (c.kind == Json::Kind::Str &&
              std::find(required.begin(), required.end(), c.str) ==
                  required.end())
            required.push_back(c.str);
      if (const Json* opt = caps->Get("optional");
          opt && opt->IsArr())
        for (const Json& c : opt->arr)
          if (c.kind == Json::Kind::Str && !has_cap(c.str))
            add("capability-degraded", "", "capabilities/" + c.str,
                "warning", "可选能力降级：" + c.str);
    }
    for (const std::string& cap : required)
      if (!has_cap(cap))
        add("missing-capability", "", "capabilities/" + cap, "error",
            "目标缺必需能力：" + cap);
  }
  // Named tool/device-side remainder (never counted as passed).
  report.not_checked.push_back(
      "density-device(§8.6-4:真机可辨性,编辑器只判dp阈值)");
  report.not_checked.push_back(
      "preview-matrix(§8.4:主题/状态/scrub/尺寸/长文字实际帧对照,工具侧)");
  report.not_checked.push_back(
      "frame-budget(§8.6-8:帧时/脏区实测,工具侧;编辑器只判静态预算)");
  report.not_checked.push_back(
      "focus-runtime(§8.6-6:运行时焦点遍历,真机/工具侧)");
  return report;
}

// ------------------------------------------------------------ editor
std::string DefaultLibraryDir() {
  return "/sdcard/AsterIDE/drawn-minilib";
}

void DrawnEditor::SetMessage(std::string text, bool is_error) {
  message = std::move(text);
  message_error = is_error;
}

bool DrawnEditor::LoadLibrary(const std::string& dir,
                              std::string* error) {
  auto fail = [&](const std::string& what) {
    if (error) *error = what;
    SetMessage(what, true);
    return false;
  };
  library_dir = dir;
  library = Json{};
  component_ids.clear();
  components.clear();
  histories.clear();
  undo_stack.clear();
  redo_stack.clear();
  references.clear();
  library_dirty = false;
  std::string library_text;
  if (ReadFile(dir + "/library.json", &library_text)) {
    std::string parse_error;
    if (!ParseJson(library_text, &library, &parse_error))
      return fail("library.json 解析失败：" + parse_error);
    if (const Json* comps = library.Get("components");
        comps && comps->IsArr()) {
      for (const Json& entry : comps->arr) {
        if (entry.kind == Json::Kind::Str)
          component_ids.push_back(entry.str);
        else if (entry.IsObj())
          component_ids.push_back(
              entry.Text("file", entry.Text("id")));
      }
    }
  }
  if (component_ids.empty()) {
    std::error_code ec;
    const std::filesystem::path components_dir =
        std::filesystem::path(dir) / "components";
    if (std::filesystem::is_directory(components_dir, ec)) {
      for (const auto& entry :
           std::filesystem::directory_iterator(components_dir, ec)) {
        if (entry.path().extension() == ".json")
          component_ids.push_back(
              entry.path().stem().string());
      }
      std::sort(component_ids.begin(), component_ids.end());
    }
  }
  if (component_ids.empty())
    return fail("目录中没有组件：" + dir +
                "（需 library.json + components/<id>.json）");
  // Load every component (P1 multi-component library): nested
  // instances, switching and token follow need the whole set.
  std::vector<std::string> loaded_ids;
  for (const std::string& id : component_ids) {
    const std::string path = dir + "/components/" + id + ".json";
    std::string text;
    if (!ReadFile(path, &text))
      return fail("无法读取组件文件：" + path);
    Json comp;
    std::string parse_error;
    if (!ParseJson(text, &comp, &parse_error))
      return fail("组件解析失败：" + parse_error);
    if (comp.Text("id").empty()) comp.Set("id", Json::StrOf(id));
    loaded_ids.push_back(comp.Text("id"));
    components[comp.Text("id")] = std::move(comp);
  }
  component_ids = loaded_ids;
  // Editor-side reference state (C5): reference.json beside
  // the model, never part of it.  A broken file is ignored
  // (reference is a tracing aid, not model truth).
  {
    std::string ref_text;
    Json ref_root;
    if (ReadFile(dir + "/reference.json", &ref_text) &&
        ParseJson(ref_text, &ref_root, nullptr)) {
      if (const Json* comps = ref_root.Get("components");
          comps && comps->IsObj()) {
        for (const auto& [cid, entry] : comps->obj) {
          if (!entry.IsObj() || entry.Text("path").empty())
            continue;
          ReferenceImage ref;
          ref.present = true;
          ref.path = entry.Text("path");
          ref.opacity = std::min(
              1.0, std::max(0.0, entry.Num("opacity", 0.5)));
          ref.locked = entry.BoolOr("locked", true);
          ref.visible = entry.BoolOr("visible", true);
          ref.scale = std::min(
              50.0, std::max(0.01, entry.Num("scale", 1.0)));
          if (const Json* off = entry.Get("offset");
              off && off->IsArr() && off->arr.size() >= 2) {
            ref.offset_x = std::min(
                10000.0, std::max(-10000.0, off->arr[0].num));
            ref.offset_y = std::min(
                10000.0, std::max(-10000.0, off->arr[1].num));
          }
          if (const Json* size = entry.Get("imageSize");
              size && size->IsArr() && size->arr.size() >= 2) {
            ref.image_w = static_cast<int>(size->arr[0].num);
            ref.image_h = static_cast<int>(size->arr[1].num);
          }
          references[cid] = ref;
        }
      }
    }
  }
  loaded = true;
  dirty = false;
  std::string open_error;
  if (!OpenComponent(component_ids.front(), &open_error))
    return fail(open_error);
  SetMessage("已打开 " + component_id + "（" + dir + "，共 " +
             std::to_string(component_ids.size()) + " 个组件）");
  return true;
}

bool DrawnEditor::OpenComponent(const std::string& id,
                                std::string* error) {
  const auto it = components.find(id);
  if (it == components.end()) {
    if (error) *error = "组件不存在：" + id;
    return false;
  }
  if (loaded && !component_id.empty()) {
    components[component_id] = component;  // stash unsaved edits
    if (component_id != id)
      histories[component_id] = {undo_stack, redo_stack};
  }
  if (component_id != id) {
    // History is isolated per component (C5口径).
    const auto hist = histories.find(id);
    undo_stack = hist == histories.end()
                     ? std::vector<HistoryEntry>{}
                     : hist->second.undo;
    redo_stack = hist == histories.end()
                     ? std::vector<HistoryEntry>{}
                     : hist->second.redo;
    history_notice.clear();
    history_truncated = 0;
  }
  component_id = id;
  component = it->second;
  component_path = library_dir + "/components/" + id + ".json";
  selected_layer.clear();
  if (const Json* layers = LayersOf(component);
      layers && !layers->arr.empty())
    selected_layer = layers->arr.front().Text("id");
  loaded = true;
  return true;
}

bool DrawnEditor::Save(std::string* error) {
  if (!loaded) {
    if (error) *error = "尚未打开组件";
    return false;
  }
  components[component_id] = component;
  std::string write_error;
  for (const std::string& cid : component_ids) {
    const auto it = components.find(cid);
    if (it == components.end()) continue;
    if (!WriteFileAtomic(library_dir + "/components/" + cid +
                             ".json",
                         CanonicalJson(it->second),
                         &write_error)) {
      if (error) *error = write_error;
      SetMessage(write_error, true);
      return false;
    }
  }
  for (const std::string& cid : pending_component_deletes) {
    std::error_code ec;
    std::filesystem::remove(
        library_dir + "/components/" + cid + ".json", ec);
  }
  pending_component_deletes.clear();
  if (library_dirty && library.IsObj()) {
    if (!WriteFileAtomic(library_dir + "/library.json",
                         CanonicalJson(library), &write_error)) {
      if (error) *error = write_error;
      SetMessage(write_error, true);
      return false;
    }
    library_dirty = false;
  }
  {
    std::string ref_error;
    if (!PersistReference(&ref_error)) {
      if (error) *error = ref_error;
      SetMessage(ref_error, true);
      return false;
    }
  }
  dirty = false;
  SetMessage("已保存到 " + component_path);
  return true;
}


namespace {
std::string ComponentSlug(const std::string& name) {
  std::string slug;
  for (char ch : name) {
    if ((ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9'))
      slug += ch;
    else if (ch >= 'A' && ch <= 'Z')
      slug += static_cast<char>(ch - 'A' + 'a');
    else if (!slug.empty() && slug.back() != '-')
      slug += '-';
  }
  while (!slug.empty() && slug.back() == '-') slug.pop_back();
  return slug;
}
}  // namespace

std::string DrawnEditor::ComponentName(
    const std::string& id) const {
  if (id == component_id) {
    const std::string n = component.Text("name");
    return n.empty() ? id : n;
  }
  const auto it = components.find(id);
  if (it == components.end()) return id;
  const std::string n = it->second.Text("name");
  return n.empty() ? id : n;
}

bool DrawnEditor::CreateComponent(const std::string& name,
                                  double w, double h,
                                  std::string* error) {
  if (!loaded) {
    if (error) *error = "尚未打开组件库";
    return false;
  }
  const std::string display =
      name.empty() ? "新组件" : name;
  std::string id = ComponentSlug(display);
  if (id.empty()) id = "component";
  const std::string base = id;
  for (int n = 2; components.count(id); ++n)
    id = base + "-" + std::to_string(n);
  if (w < 16) w = 160;
  if (h < 16) h = 96;
  components[component_id] = component;
  Json fresh = Json::ObjOf({
      {"animations", Json::ArrOf({})},
      {"behaviors", Json::ArrOf({Json::ObjOf(
                        {{"primitive", Json::StrOf("tap")}})})},
      {"designSize",
       Json::ArrOf({Json::NumOf(w), Json::NumOf(h)})},
      {"escapeHatches", Json::ArrOf({})},
      {"events", Json::ArrOf({Json::ObjOf(
                      {{"id", Json::StrOf("clicked")}})})},
      {"hitAreas", Json::ArrOf({})},
      {"id", Json::StrOf(id)},
      {"layers", Json::ArrOf({})},
      {"name", Json::StrOf(display)},
      {"properties", Json::ArrOf({})},
      {"schema", Json::StrOf(
                     library.Text("schema", "drawlib/1.3"))},
      {"semantics",
       Json::ObjOf({{"focusable", Json::BoolOf(true)},
                    {"role", Json::StrOf("button")},
                    {"stableId", Json::StrOf(id)}})},
      {"stateOverrides", Json::ObjOf({})},
      {"states", Json::ArrOf({Json::StrOf("normal")})},
      {"variantAxes", Json::ArrOf({})},
      {"variantOverrides", Json::ObjOf({})},
  });
  components[id] = fresh;
  component_ids.push_back(id);
  Json list = Json::ArrOf({});
  for (const std::string& cid : component_ids)
    list.arr.push_back(Json::StrOf(cid));
  if (!library.IsObj()) library = Json::ObjOf({});
  library.Set("components", list);
  library_dirty = true;
  dirty = true;
  std::string open_error;
  if (!OpenComponent(id, &open_error)) {
    if (error) *error = open_error;
    return false;
  }
  SetMessage("已新建组件 " + display + "（" + id + "）");
  return true;
}

bool DrawnEditor::RenameComponent(const std::string& id,
                                  const std::string& name,
                                  std::string* error) {
  if (name.empty()) {
    if (error) *error = "组件名不能为空";
    SetMessage("组件名不能为空", true);
    return false;
  }
  auto it = components.find(id);
  if (it == components.end()) {
    if (error) *error = "组件不存在：" + id;
    return false;
  }
  it->second.Set("name", Json::StrOf(name));
  if (id == component_id) component.Set("name", Json::StrOf(name));
  dirty = true;
  SetMessage("组件已重命名为 " + name);
  return true;
}

bool DrawnEditor::DuplicateComponent(const std::string& id,
                                     std::string* error) {
  auto it = components.find(id);
  if (it == components.end()) {
    if (error) *error = "组件不存在：" + id;
    return false;
  }
  components[component_id] = component;
  Json copy = components[id];
  std::string nid = id + "-copy";
  for (int n = 2; components.count(nid); ++n)
    nid = id + "-copy" + std::to_string(n);
  copy.Set("id", Json::StrOf(nid));
  copy.Set("name", Json::StrOf(ComponentName(id) + " 副本"));
  if (Json* sem = copy.GetMut("semantics"); sem && sem->IsObj())
    sem->Set("stableId", Json::StrOf(nid));
  components[nid] = copy;
  component_ids.push_back(nid);
  Json list = Json::ArrOf({});
  for (const std::string& cid : component_ids)
    list.arr.push_back(Json::StrOf(cid));
  if (!library.IsObj()) library = Json::ObjOf({});
  library.Set("components", list);
  library_dirty = true;
  dirty = true;
  std::string open_error;
  if (!OpenComponent(nid, &open_error)) {
    if (error) *error = open_error;
    return false;
  }
  SetMessage("已复制组件 " + nid);
  return true;
}

bool DrawnEditor::DeleteComponent(const std::string& id,
                                  std::string* error) {
  if (component_ids.size() <= 1) {
    if (error) *error = "最后一个组件不能删除";
    SetMessage("最后一个组件不能删除", true);
    return false;
  }
  const auto pos = std::find(component_ids.begin(),
                             component_ids.end(), id);
  if (pos == component_ids.end()) {
    if (error) *error = "组件不存在：" + id;
    return false;
  }
  const std::size_t idx =
      static_cast<std::size_t>(pos - component_ids.begin());
  component_ids.erase(pos);
  components.erase(id);
  histories.erase(id);
  references.erase(id);
  pending_component_deletes.push_back(id);
  Json list = Json::ArrOf({});
  for (const std::string& cid : component_ids)
    list.arr.push_back(Json::StrOf(cid));
  if (!library.IsObj()) library = Json::ObjOf({});
  library.Set("components", list);
  library_dirty = true;
  dirty = true;
  if (component_id == id) {
    component_id.clear();
    const std::string next =
        component_ids[std::min(idx, component_ids.size() - 1)];
    std::string open_error;
    if (!OpenComponent(next, &open_error)) {
      if (error) *error = open_error;
      return false;
    }
  }
  SetMessage("已删除组件 " + id);
  return true;
}

namespace {
// Defined with the fingerprint machinery below.
std::pair<std::uint64_t, std::uint64_t> EditorSceneKey(
    const DrawnEditor& editor);
}  // namespace

std::shared_ptr<const Scene> DrawnEditor::CurrentSceneCached(
    SceneCache* cache) const {
  if (!cache)
    return std::make_shared<const Scene>(CurrentScene());
  const auto key = EditorSceneKey(*this);
  if (cache->valid && cache->key_lo == key.first &&
      cache->key_hi == key.second && cache->scene)
    return cache->scene;
  cache->scene =
      std::make_shared<const Scene>(CurrentScene());
  cache->key_lo = key.first;
  cache->key_hi = key.second;
  cache->valid = true;
  return cache->scene;
}

Scene DrawnEditor::SceneFor(const std::string& id) const {
  Scene scene;
  const auto it = components.find(id);
  if (it == components.end()) return scene;
  // PERF-A: build the snapshot directly.  The old form copied
  // the library, then every component into an envelope map,
  // then ParseScene copied component+envelope+components
  // again (~3x the whole library per pointer event / page
  // rebuild).  Now: envelope = library (tokens/brushes/icons/
  // root/textStyles live there; nothing reads envelope
  // "components"/"component"), components copied once, the
  // open component once more as scene.component.
  if (library.IsObj()) scene.envelope = library;
  scene.components = components;
  const Json& open = id == component_id ? component : it->second;
  scene.component = open;
  if (!id.empty()) scene.components[id] = open;
  scene.id = scene.component.Text("id");
  double w = 0, h = 0;
  if (PairOf(scene.component.Get("designSize"), &w, &h)) {
    scene.design_w = w;
    scene.design_h = h;
  } else if (const Json* size = scene.component.Get("designSize");
             size && size->IsObj()) {
    scene.design_w = size->Num("width", size->Num("w"));
    scene.design_h = size->Num("height", size->Num("h"));
  }
  // Same appear{keyframes} normalisation as ParseScene.
  if (!scene.component.Get("animations")) {
    if (const Json* appear = scene.component.Get("appear");
        appear && appear->IsObj() && appear->Get("keyframes")) {
      Json anim = Json::ObjOf({
          {"id", Json::StrOf("appear")},
          {"keyframes", *appear->Get("keyframes")},
          {"trigger", Json::StrOf("appear")},
      });
      scene.component.Set("animations",
                          Json::ArrOf({std::move(anim)}));
    }
  }
  if (scene.design_w <= 0 || scene.design_h <= 0) {
    scene.design_w = 160;
    scene.design_h = 64;
  }
  scene.valid = true;
  return scene;
}

Scene DrawnEditor::CurrentScene() const {
  return SceneFor(component_id);
}

std::pair<double, double> DrawnEditor::DesignSize() const {
  double w = 0, h = 0;
  if (PairOf(component.Get("designSize"), &w, &h)) {
    // ParseScene fallback applies when either side is bad.
    if (w > 0 && h > 0) return {w, h};
    return {160, 64};
  }
  if (const Json* size = component.Get("designSize");
      size && size->IsObj()) {
    w = size->Num("width", size->Num("w"));
    h = size->Num("height", size->Num("h"));
    if (w > 0 && h > 0) return {w, h};
  }
  return {160, 64};
}

EvalOptions DrawnEditor::Options() const {
  EvalOptions options;
  options.dark = dark;
  options.state = pressed && state == "normal" ? "pressed" : state;
  options.states = states;
  options.variants = variants;
  options.progress = progress;
  // Editor scrub is explicit; use_progress_binding previews
  // the progressBinding-derived progress instead.
  options.progress_set = !use_progress_binding;
  options.behavior_state = behavior_state;
  options.property_values = property_values;
  options.size_w = preview_w;
  options.size_h = preview_h;
  return options;
}

bool DrawnEditor::SetToken(const std::string& theme,
                           const std::string& name,
                           const std::string& hex,
                           std::string* error) {
  long long argb = 0;
  if ((theme != "light" && theme != "dark") ||
      !ParseColor(hex, &argb) || name.empty()) {
    if (error) *error = "令牌编辑无效：" + theme + "/" + name;
    return false;
  }
  if (!library.IsObj()) library = Json::ObjOf({});
  Json* tokens = library.GetMut("tokens");
  if (!tokens || !tokens->IsObj()) {
    library.Set("tokens", Json::ObjOf({}));
    tokens = library.GetMut("tokens");
  }
  Json* table = tokens->GetMut(theme.c_str());
  if (!table || !table->IsObj()) {
    tokens->Set(theme, Json::ObjOf({}));
    table = tokens->GetMut(theme.c_str());
  }
  table->Set(name, Json::StrOf(hex));
  library_dirty = true;
  dirty = true;
  SetMessage("令牌 " + theme + "/" + name + " = " + hex +
             "（全库引用跟随）");
  return true;
}

ValidationReport DrawnEditor::Validate(
    const std::vector<std::string>& target_capabilities) const {
  std::map<std::string, Json> all = components;
  if (!component_id.empty()) all[component_id] = component;
  return ValidateLibrary(library, all, target_capabilities);
}

std::vector<LayerInfo> DrawnEditor::Layers() const {
  std::vector<LayerInfo> out;
  if (const Json* layers = LayersOf(component)) {
    out.reserve(layers->arr.size());
    for (const Json& layer : layers->arr) {
      LayerInfo info;
      info.id = layer.Text("id");
      info.kind = layer.Text("kind");
      info.name = layer.Text("name", info.id);
      info.visible = layer.BoolOr("visible", true);
      info.locked = layer.BoolOr("locked", false);
      info.opacity = layer.Num("opacity", 1.0);
      info.blend = layer.Text("blend", "normal");
      info.label = info.name + " · " + info.kind;
      if (info.kind == "text" && !layer.Text("slot").empty())
        info.label += " · 槽位 " + layer.Text("slot");
      out.push_back(std::move(info));
    }
  }
  return out;
}

const Json* DrawnEditor::FindLayer(const std::string& id) const {
  if (const Json* layers = LayersOf(component))
    for (const Json& layer : layers->arr)
      if (layer.Text("id") == id) return &layer;
  return nullptr;
}

Json* DrawnEditor::FindLayerMut(const std::string& id) {
  Json* layers = component.GetMut("layers");
  if (!layers || !layers->IsArr()) return nullptr;
  for (Json& layer : layers->arr)
    if (layer.Text("id") == id) return &layer;
  return nullptr;
}

std::string DrawnEditor::SelectedTextDefault() const {
  const Json* layer = FindLayer(selected_layer);
  if (!layer || layer->Text("kind") != "text") return "";
  std::string text = layer->Text("text", layer->Text("defaultText"));
  if (text.empty())
    text = PropertyDefault(component, layer->Text("bind"));
  return text;
}

std::string DrawnEditor::KeyframesSummary() const {
  const Json* animations = component.Get("animations");
  if (!animations || !animations->IsArr() || animations->arr.empty())
    return "无动画";
  std::string out;
  for (const Json& anim : animations->arr) {
    if (!out.empty()) out += "；";
    out += anim.Text("id", "动画") + "：";
    const Json* keyframes = anim.Get("keyframes");
    if (!keyframes || !keyframes->IsArr()) continue;
    bool first = true;
    for (const Json& kf : keyframes->arr) {
      if (!first) out += " → ";
      first = false;
      char buf[64];
      std::snprintf(buf, sizeof(buf), "%d%%",
                    static_cast<int>(kf.Num("at", 0) * 100 + 0.5));
      out += buf;
      bool seed = false, rest = false;
      double sx = 0, sy = 0;
      if (const Json* layers = kf.Get("layers")) {
        for (const auto& [layer_id, entry] : layers->obj) {
          (void)layer_id;
          double x = 0, y = 0;
          if (PairOf(entry.Get("seed"), &x, &y)) {
            seed = true; sx = x; sy = y;
          }
          if (entry.BoolOr("rest")) rest = true;
        }
      }
      if (seed) {
        char seed_buf[64];
        std::snprintf(seed_buf, sizeof(seed_buf), " 种子(%.0f,%.0f)",
                      sx, sy);
        out += seed_buf;
      } else if (rest) {
        out += " 静止形状";
      }
    }
  }
  return out;
}

bool DrawnEditor::HitFollowsShape() const {
  const Json* areas = component.Get("hitAreas");
  if (!areas || !areas->IsArr() || areas->arr.empty()) return false;
  const std::string follow = areas->arr.front().Text("follow");
  return !follow.empty() && follow != "rect";
}

namespace {

Json PointJson(double x, double y) {
  return Json::ArrOf({Json::NumOf(Round3(x)), Json::NumOf(Round3(y))});
}

std::string UniqueLayerId(const Json& component,
                          const std::string& base) {
  auto taken = [&](const std::string& id) {
    if (const Json* layers = LayersOf(component))
      for (const Json& layer : layers->arr)
        if (layer.Text("id") == id) return true;
    return false;
  };
  if (!taken(base)) return base;
  for (int k = 2;; ++k) {
    const std::string id = base + std::to_string(k);
    if (!taken(id)) return id;
  }
}

Json* EnsureLayers(Json* component) {
  Json* layers = component->GetMut("layers");
  if (!layers || !layers->IsArr()) {
    component->Set("layers", Json::ArrOf({}));
    layers = component->GetMut("layers");
  }
  return layers;
}

// shape.anchorTypes (C2) parallels anchors when present:
// trim/pad with the "corner" default so every anchor edit
// keeps the two arrays the same length.
void SyncAnchorTypes(Json* shape, std::size_t anchors_n) {
  Json* types = shape->GetMut("anchorTypes");
  if (!types || !types->IsArr()) return;
  while (types->arr.size() > anchors_n) types->arr.pop_back();
  while (types->arr.size() < anchors_n)
    types->arr.push_back(Json::StrOf("corner"));
}

}  // namespace

bool DrawnEditor::AddAnchor(double x, double y, std::string* error) {
  if (!loaded) {
    if (error) *error = "尚未打开组件";
    return false;
  }
  Json* layer = FindLayerMut(selected_layer);
  if (!layer || layer->Text("kind") == "text" ||
      !layer->Get("shape") ||
      layer->Get("shape")->Text("type") == "roundRect") {
    const std::string id = UniqueLayerId(component, "shape");
    Json fresh = Json::ObjOf({
        {"fill", Json::ObjOf({{"token", Json::StrOf("primary")}})},
        {"id", Json::StrOf(id)},
        {"kind", Json::StrOf("path")},
        {"opacity", Json::NumOf(1)},
        {"shape",
         Json::ObjOf({
             {"anchors", Json::ArrOf({PointJson(x, y)})},
             {"closed", Json::BoolOf(true)},
             {"type", Json::StrOf("path")},
         })},
    });
    EnsureLayers(&component)->arr.push_back(std::move(fresh));
    selected_layer = id;
    dirty = true;
    SetMessage("新建路径图层 " + id + "，继续点选加锚点");
    return true;
  }
  Json* shape = layer->GetMut("shape");
  Json* anchors = shape->GetMut("anchors");
  if (!anchors || !anchors->IsArr()) {
    shape->Set("anchors", Json::ArrOf({}));
    anchors = shape->GetMut("anchors");
  }
  anchors->arr.push_back(PointJson(x, y));
  // Handles stay parallel to anchors when present: duplicate the
  // anchor as a corner handle pair for the new point.
  if (Json* handles = shape->GetMut("handles");
      handles && handles->IsArr()) {
    while (handles->arr.size() + 1 < anchors->arr.size()) {
      const Json& last_anchor =
          anchors->arr[handles->arr.size()];
      handles->arr.push_back(
          Json::ArrOf({last_anchor, last_anchor}));
    }
    handles->arr.push_back(
        Json::ArrOf({PointJson(x, y), PointJson(x, y)}));
  }
  SyncAnchorTypes(shape, anchors->arr.size());
  dirty = true;
  char buf[96];
  std::snprintf(buf, sizeof(buf), "锚点 %zu @ (%.0f,%.0f)",
                anchors->arr.size(), x, y);
  SetMessage(buf);
  return true;
}

// --------------------------------------- freehand / node edit
namespace {

double DistPt(Point a, Point b) {
  return std::hypot(a.x - b.x, a.y - b.y);
}

double PerpDist(Point p, Point a, Point b) {
  const double len = DistPt(a, b);
  if (len < 1e-9) return DistPt(p, a);
  return std::abs((b.y - a.y) * p.x - (b.x - a.x) * p.y +
                  b.x * a.y - b.y * a.x) / len;
}

void Rdp(const std::vector<Point>& pts, std::size_t lo,
         std::size_t hi, double eps, std::vector<char>* keep) {
  if (hi <= lo + 1) return;
  double best = 0.0;
  std::size_t best_i = lo;
  for (std::size_t i = lo + 1; i < hi; ++i) {
    const double d = PerpDist(pts[i], pts[lo], pts[hi]);
    if (d > best) { best = d; best_i = i; }
  }
  if (best > eps) {
    (*keep)[best_i] = 1;
    Rdp(pts, lo, best_i, eps, keep);
    Rdp(pts, best_i, hi, eps, keep);
  }
}

std::vector<Point> SimplifyStroke(std::vector<Point> pts,
                                  double strength = 0.65) {
  // C3追加 smoothing: decimate, Chaikin corner-cutting
  // (passes scale with strength), then RDP with a strength-
  // scaled epsilon.  Strength 0 keeps the legacy light pass.
  strength = std::clamp(strength, 0.0, 1.0);
  std::vector<Point> dec;
  dec.reserve(pts.size());
  for (Point pt : pts)
    if (dec.empty() || DistPt(pt, dec.back()) >= 1.5)
      dec.push_back(pt);
  if (!pts.empty() && (dec.empty() ||
      DistPt(pts.back(), dec.back()) > 0.01))
    dec.push_back(pts.back());
  const int passes = static_cast<int>(strength * 3.0 + 0.5);
  for (int pass = 0; pass < passes && dec.size() >= 3; ++pass) {
    std::vector<Point> cut;
    cut.reserve(dec.size() * 2);
    cut.push_back(dec.front());
    for (std::size_t i = 0; i + 1 < dec.size(); ++i) {
      const Point a = dec[i], b = dec[i + 1];
      cut.push_back({a.x * 0.75 + b.x * 0.25,
                     a.y * 0.75 + b.y * 0.25});
      cut.push_back({a.x * 0.25 + b.x * 0.75,
                     a.y * 0.25 + b.y * 0.75});
    }
    cut.push_back(dec.back());
    dec = std::move(cut);
  }
  if (dec.size() >= 3) {
    std::vector<Point> sm = dec;
    for (std::size_t i = 1; i + 1 < dec.size(); ++i) {
      sm[i].x = (dec[i - 1].x + 2 * dec[i].x + dec[i + 1].x) / 4;
      sm[i].y = (dec[i - 1].y + 2 * dec[i].y + dec[i + 1].y) / 4;
    }
    dec = sm;
  }
  if (dec.size() < 3) return dec;
  std::vector<char> keep(dec.size(), 0);
  keep.front() = 1;
  keep.back() = 1;
  Rdp(dec, 0, dec.size() - 1, 1.2 + strength * 2.4, &keep);
  std::vector<Point> out;
  for (std::size_t i = 0; i < dec.size(); ++i)
    if (keep[i]) out.push_back(dec[i]);
  return out;
}

Json* SelectedShape(DrawnEditor* ed) {
  Json* layer = ed->FindLayerMut(ed->selected_layer);
  if (!layer || layer->Text("kind") == "text") return nullptr;
  Json* shape = layer->GetMut("shape");
  if (!shape || shape->Text("type") == "roundRect") return nullptr;
  return shape;
}

void SyncHandles(Json* shape, std::size_t anchors_n) {
  Json* handles = shape->GetMut("handles");
  if (!handles || !handles->IsArr()) return;
  Json* anchors = shape->GetMut("anchors");
  while (handles->arr.size() > anchors_n)
    handles->arr.pop_back();
  while (handles->arr.size() < anchors_n && anchors &&
         handles->arr.size() < anchors->arr.size()) {
    const Json& a = anchors->arr[handles->arr.size()];
    handles->arr.push_back(Json::ArrOf({a, a}));
  }
}

// ------------------------------------- anchor types / handles (C2)
bool FiniteXY(double x, double y) {
  return std::isfinite(x) && std::isfinite(y);
}

const Json* SelectedShapeConst(const DrawnEditor& ed) {
  const Json* layer = ed.FindLayer(ed.selected_layer);
  if (!layer || layer->Text("kind") == "text") return nullptr;
  const Json* shape = layer->Get("shape");
  if (!shape || shape->Text("type") == "roundRect") return nullptr;
  return shape;
}

bool AnchorAt(const Json& shape, int index, Point* out) {
  const Json* anchors = shape.Get("anchors");
  if (!anchors || !anchors->IsArr() || index < 0 ||
      index >= static_cast<int>(anchors->arr.size()))
    return false;
  return PairOf(&anchors->arr[static_cast<std::size_t>(index)],
                &out->x, &out->y);
}

std::vector<Point> ShapeAnchorPoints(const Json& shape) {
  std::vector<Point> pts;
  const Json* anchors = shape.Get("anchors");
  if (!anchors || !anchors->IsArr()) return pts;
  for (const Json& a : anchors->arr) {
    double x = 0, y = 0;
    PairOf(&a, &x, &y);
    pts.push_back({x, y});
  }
  return pts;
}

std::string AnchorTypeAt(const Json& shape, int index) {
  const Json* types = shape.Get("anchorTypes");
  if (!types || !types->IsArr() || index < 0 ||
      index >= static_cast<int>(types->arr.size()))
    return "corner";
  const Json& t = types->arr[static_cast<std::size_t>(index)];
  if (t.kind == Json::Kind::Str &&
      (t.str == "smooth" || t.str == "symmetric"))
    return t.str;
  return "corner";
}

void EnsureAnchorTypes(Json* shape, std::size_t anchors_n) {
  Json* types = shape->GetMut("anchorTypes");
  if (!types || !types->IsArr()) {
    shape->Set("anchorTypes", Json::ArrOf({}));
  }
  SyncAnchorTypes(shape, anchors_n);
}

// Stored handle point; a missing/null/invalid entry reads as
// the anchor itself (corner semantics, matching LayerPolygon).
Point HandleAt(const Json& shape, int index, int which,
               Point anchor) {
  const Json* handles = shape.Get("handles");
  if (!handles || !handles->IsArr() || index < 0 ||
      index >= static_cast<int>(handles->arr.size()))
    return anchor;
  const Json& entry = handles->arr[static_cast<std::size_t>(index)];
  if (!entry.IsArr() ||
      which >= static_cast<int>(entry.arr.size()))
    return anchor;
  double x = 0, y = 0;
  if (!PairOf(&entry.arr[static_cast<std::size_t>(which)], &x, &y))
    return anchor;
  return {x, y};
}

// Materialise handles parallel to anchors; missing/null
// entries are filled with the anchor point, valid stored
// handle points are preserved.
void EnsureHandles(Json* shape) {
  const std::vector<Point> pts = ShapeAnchorPoints(*shape);
  Json* handles = shape->GetMut("handles");
  if (!handles || !handles->IsArr()) {
    shape->Set("handles", Json::ArrOf({}));
    handles = shape->GetMut("handles");
  }
  while (handles->arr.size() > pts.size())
    handles->arr.pop_back();
  while (handles->arr.size() < pts.size()) {
    const Point a = pts[handles->arr.size()];
    handles->arr.push_back(
        Json::ArrOf({PointJson(a.x, a.y), PointJson(a.x, a.y)}));
  }
  for (std::size_t i = 0; i < pts.size(); ++i) {
    const Point in = HandleAt(*shape, static_cast<int>(i), 0,
                              pts[i]);
    const Point out = HandleAt(*shape, static_cast<int>(i), 1,
                               pts[i]);
    handles->arr[i] = Json::ArrOf({PointJson(in.x, in.y),
                                   PointJson(out.x, out.y)});
  }
}

void WriteHandlePair(Json* shape, int index, Point in, Point out) {
  Json* handles = shape->GetMut("handles");
  if (!handles || !handles->IsArr() || index < 0 ||
      index >= static_cast<int>(handles->arr.size()))
    return;
  handles->arr[static_cast<std::size_t>(index)] =
      Json::ArrOf({PointJson(in.x, in.y),
                   PointJson(out.x, out.y)});
}

// Default smooth/symmetric handle offsets when both stored
// handles are zero-length: direction from the neighbouring
// anchors, length neighbour-distance/3 per side (symmetric:
// both sides the mean).  False when no neighbour direction
// exists (single anchor / all neighbours coincident).
bool DefaultHandleOffsets(const std::vector<Point>& pts,
                          bool closed, int index, bool symmetric,
                          Point* in_off, Point* out_off) {
  const int n = static_cast<int>(pts.size());
  *in_off = {0, 0};
  *out_off = {0, 0};
  if (n < 2 || index < 0 || index >= n) return false;
  const Point anchor = pts[static_cast<std::size_t>(index)];
  const bool has_prev = closed || index > 0;
  const bool has_next = closed || index + 1 < n;
  const Point prev =
      pts[static_cast<std::size_t>((index - 1 + n) % n)];
  const Point next =
      pts[static_cast<std::size_t>((index + 1) % n)];
  Point tangent{0, 0};
  if (has_prev && has_next)
    tangent = {next.x - prev.x, next.y - prev.y};
  else if (has_next)
    tangent = {next.x - anchor.x, next.y - anchor.y};
  else if (has_prev)
    tangent = {anchor.x - prev.x, anchor.y - prev.y};
  if (DistPt(tangent, {0, 0}) < 1e-9 && has_next)
    tangent = {next.x - anchor.x, next.y - anchor.y};
  if (DistPt(tangent, {0, 0}) < 1e-9 && has_prev)
    tangent = {anchor.x - prev.x, anchor.y - prev.y};
  const double tlen = DistPt(tangent, {0, 0});
  if (tlen < 1e-9) return false;
  const Point u{tangent.x / tlen, tangent.y / tlen};
  double len_in = has_prev ? DistPt(prev, anchor) / 3.0 : 0.0;
  double len_out = has_next ? DistPt(next, anchor) / 3.0 : 0.0;
  if (!has_prev) len_in = len_out;
  if (!has_next) len_out = len_in;
  if (symmetric) len_in = len_out = (len_in + len_out) / 2.0;
  *in_off = {-u.x * len_in, -u.y * len_in};
  *out_off = {u.x * len_out, u.y * len_out};
  return true;
}

// ------------------------------------- polygon boolean (C2)
// Arrangement boolean over the flattened polygons: split both
// outlines at every crossing (collinear overlaps included),
// classify each atomic edge by which side of it the result
// region lies on, then trace the directed boundary loops.
// Coincident edges are classified from edge orientation alone,
// so axis-aligned rectangles sharing an edge line work; no
// third-party geometry code.
double BoolCross(Point a, Point b, Point c) {
  return (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x);
}

double BoolSignedArea(const std::vector<Point>& poly) {
  double sum = 0;
  for (std::size_t k = 0; k < poly.size(); ++k) {
    const Point a = poly[k];
    const Point b = poly[(k + 1) % poly.size()];
    sum += a.x * b.y - b.x * a.y;
  }
  return sum / 2.0;
}

bool BoolOnSegment(Point p, Point a, Point b) {
  if (std::fabs(BoolCross(a, b, p)) > 1e-9) return false;
  return p.x >= std::min(a.x, b.x) - 1e-9 &&
         p.x <= std::max(a.x, b.x) + 1e-9 &&
         p.y >= std::min(a.y, b.y) - 1e-9 &&
         p.y <= std::max(a.y, b.y) + 1e-9;
}

// Segment intersection including endpoint touching and
// collinear overlap (used for self-intersection rejection and
// bridge visibility).
bool BoolSegmentsTouch(Point a, Point b, Point c, Point d) {
  const double d1 = BoolCross(c, d, a);
  const double d2 = BoolCross(c, d, b);
  const double d3 = BoolCross(a, b, c);
  const double d4 = BoolCross(a, b, d);
  const double eps = 1e-9;
  if (((d1 > eps && d2 < -eps) || (d1 < -eps && d2 > eps)) &&
      ((d3 > eps && d4 < -eps) || (d3 < -eps && d4 > eps)))
    return true;
  if (std::fabs(d1) <= eps && BoolOnSegment(a, c, d)) return true;
  if (std::fabs(d2) <= eps && BoolOnSegment(b, c, d)) return true;
  if (std::fabs(d3) <= eps && BoolOnSegment(c, a, b)) return true;
  if (std::fabs(d4) <= eps && BoolOnSegment(d, a, b)) return true;
  return false;
}

enum class BoolPip { In, Out, On };

BoolPip BoolPointInPolygon(Point p,
                           const std::vector<Point>& poly) {
  bool inside = false;
  const std::size_t n = poly.size();
  for (std::size_t i = 0; i < n; ++i) {
    const Point a = poly[i];
    const Point b = poly[(i + 1) % n];
    if (BoolOnSegment(p, a, b)) return BoolPip::On;
    if ((a.y > p.y) != (b.y > p.y)) {
      const double x =
          a.x + (p.y - a.y) * (b.x - a.x) / (b.y - a.y);
      if (p.x < x) inside = !inside;
    }
  }
  return inside ? BoolPip::In : BoolPip::Out;
}

// Remove duplicate/collinear points; reject degenerate and
// self-intersecting outlines by name; normalise orientation
// to positive signed area (interior left of every edge).
bool BoolCleanPolygon(const std::vector<Point>& raw,
                      const std::string& layer_id,
                      std::vector<Point>* out,
                      std::string* error) {
  std::vector<Point> pts;
  for (Point p : raw) {
    if (!FiniteXY(p.x, p.y)) {
      if (error)
        *error = "布尔运算图层 " + layer_id + " 坐标非法";
      return false;
    }
    if (pts.empty() || DistPt(p, pts.back()) > 1e-9)
      pts.push_back(p);
  }
  while (pts.size() > 1 && DistPt(pts.front(), pts.back()) <= 1e-9)
    pts.pop_back();
  bool changed = true;
  while (changed && pts.size() > 3) {
    changed = false;
    for (std::size_t i = 0; i < pts.size() && pts.size() > 3;
         ++i) {
      const Point prev = pts[(i + pts.size() - 1) % pts.size()];
      const Point cur = pts[i];
      const Point next = pts[(i + 1) % pts.size()];
      const Point u{cur.x - prev.x, cur.y - prev.y};
      const Point v{next.x - cur.x, next.y - cur.y};
      const double cross = u.x * v.y - u.y * v.x;
      const double dot = u.x * v.x + u.y * v.y;
      if (dot > 0 &&
          std::fabs(cross) <=
              1e-9 * DistPt(u, {0, 0}) * DistPt(v, {0, 0})) {
        pts.erase(pts.begin() + static_cast<long>(i));
        changed = true;
        break;
      }
    }
  }
  if (pts.size() < 3 || std::fabs(BoolSignedArea(pts)) <= 1e-9) {
    if (error)
      *error = "布尔运算图层 " + layer_id +
               " 轮廓退化（面积为零或节点不足）";
    return false;
  }
  const std::size_t n = pts.size();
  for (std::size_t i = 0; i < n; ++i) {
    const Point a = pts[i];
    const Point b = pts[(i + 1) % n];
    const Point c = pts[(i + 2) % n];
    // Adjacent fold-back (spike) is degenerate input.
    const Point u{b.x - a.x, b.y - a.y};
    const Point v{c.x - b.x, c.y - b.y};
    if (u.x * v.x + u.y * v.y < 0 &&
        std::fabs(u.x * v.y - u.y * v.x) <=
            1e-9 * DistPt(u, {0, 0}) * DistPt(v, {0, 0})) {
      if (error)
        *error = "布尔运算图层 " + layer_id +
                 " 轮廓退化（相邻边折返）";
      return false;
    }
    for (std::size_t j = i + 2; j < n; ++j) {
      if (i == 0 && j == n - 1) continue;  // adjacent (wrap)
      if (BoolSegmentsTouch(a, b, pts[j], pts[(j + 1) % n])) {
        if (error)
          *error = "布尔运算图层 " + layer_id +
                   " 轮廓自交，布尔运算不支持";
        return false;
      }
    }
  }
  if (BoolSignedArea(pts) < 0)
    std::reverse(pts.begin(), pts.end());
  *out = std::move(pts);
  return true;
}

struct BoolSplit {
  double t;
  Point p;
};

// Record every crossing of segment a-b with c-d into both
// split lists (proper crossings, endpoint touches and
// collinear overlaps).  The same Point value goes to both
// lists so the two sides share the vertex exactly.
void BoolAddSplits(Point a, Point b, Point c, Point d,
                   std::vector<BoolSplit>* splits_ab,
                   std::vector<BoolSplit>* splits_cd) {
  const Point r{b.x - a.x, b.y - a.y};
  const Point s{d.x - c.x, d.y - c.y};
  const double denom = r.x * s.y - r.y * s.x;
  const double rlen = DistPt(r, {0, 0});
  const double slen = DistPt(s, {0, 0});
  if (rlen < 1e-12 || slen < 1e-12) return;
  const double eps = 1e-9;
  if (std::fabs(denom) > 1e-12 * rlen * slen) {
    const Point ca{c.x - a.x, c.y - a.y};
    const double t = (ca.x * s.y - ca.y * s.x) / denom;
    const double u = (ca.x * r.y - ca.y * r.x) / denom;
    if (t < -eps || t > 1 + eps || u < -eps || u > 1 + eps)
      return;
    const double tc = std::clamp(t, 0.0, 1.0);
    const double uc = std::clamp(u, 0.0, 1.0);
    Point p;
    if (tc == 0.0) p = a;
    else if (tc == 1.0) p = b;
    else if (uc == 0.0) p = c;
    else if (uc == 1.0) p = d;
    else p = {a.x + r.x * tc, a.y + r.y * tc};
    splits_ab->push_back({tc, p});
    splits_cd->push_back({uc, p});
    return;
  }
  // Parallel: only collinear segments interact.
  if (std::fabs(BoolCross(a, b, c)) > 1e-9 * rlen) return;
  auto param_ab = [&](Point p) {
    return ((p.x - a.x) * r.x + (p.y - a.y) * r.y) /
           (rlen * rlen);
  };
  auto param_cd = [&](Point p) {
    return ((p.x - c.x) * s.x + (p.y - c.y) * s.y) /
           (slen * slen);
  };
  const double tc = param_ab(c);
  const double td = param_ab(d);
  const double lo = std::max(0.0, std::min(tc, td));
  const double hi = std::min(1.0, std::max(tc, td));
  if (lo > hi + eps) return;
  for (double t : {lo, hi}) {
    const double tc2 = std::clamp(t, 0.0, 1.0);
    Point p;
    if (tc2 == 0.0) p = a;
    else if (tc2 == 1.0) p = b;
    else if (std::fabs(tc2 - tc) < eps) p = c;
    else if (std::fabs(tc2 - td) < eps) p = d;
    else p = {a.x + r.x * tc2, a.y + r.y * tc2};
    splits_ab->push_back({tc2, p});
    splits_cd->push_back(
        {std::clamp(param_cd(p), 0.0, 1.0), p});
  }
}

// Core boolean over cleaned polygons.  On success `outers`
// holds positive-area contours and `holes` negative-area
// contours (either may be empty = empty result).  False only
// on an arrangement degeneracy that cannot be traced; the
// caller has not mutated anything yet at that point.
bool BoolBooleanContours(const std::vector<Point>& poly_a,
                         const std::vector<Point>& poly_b,
                         const std::string& op,
                         std::vector<std::vector<Point>>* outers,
                         std::vector<std::vector<Point>>* holes,
                         std::string* error) {
  const std::size_t na = poly_a.size();
  const std::size_t nb = poly_b.size();
  std::vector<std::vector<BoolSplit>> splits_a(na), splits_b(nb);
  for (std::size_t i = 0; i < na; ++i)
    for (std::size_t j = 0; j < nb; ++j)
      BoolAddSplits(poly_a[i], poly_a[(i + 1) % na], poly_b[j],
                    poly_b[(j + 1) % nb], &splits_a[i],
                    &splits_b[j]);

  // Vertex registry with proximity merge.
  std::vector<Point> verts;
  auto vertex_of = [&](Point p) {
    for (std::size_t i = 0; i < verts.size(); ++i)
      if (DistPt(p, verts[i]) <= 1e-7)
        return static_cast<int>(i);
    verts.push_back(p);
    return static_cast<int>(verts.size() - 1);
  };

  struct AtomicEdge {
    int v0, v1;
    int dir_a = 0;  // +1/-1 vs stored direction, 0 = not from A
    int dir_b = 0;
  };
  std::vector<AtomicEdge> edges;
  auto add_atomic = [&](int v0, int v1, bool from_a) {
    if (v0 == v1) return;
    for (AtomicEdge& e : edges) {
      if ((e.v0 == v0 && e.v1 == v1) ||
          (e.v0 == v1 && e.v1 == v0)) {
        const int dir = (e.v0 == v0) ? 1 : -1;
        if (from_a) e.dir_a = dir; else e.dir_b = dir;
        return;
      }
    }
    AtomicEdge e;
    e.v0 = v0;
    e.v1 = v1;
    if (from_a) e.dir_a = 1; else e.dir_b = 1;
    edges.push_back(e);
  };
  auto emit = [&](const std::vector<Point>& poly,
                  std::vector<std::vector<BoolSplit>>& splits,
                  bool from_a) {
    const std::size_t n = poly.size();
    for (std::size_t i = 0; i < n; ++i) {
      std::vector<BoolSplit> pts = splits[i];
      pts.push_back({0.0, poly[i]});
      pts.push_back({1.0, poly[(i + 1) % n]});
      std::stable_sort(pts.begin(), pts.end(),
                       [](const BoolSplit& x, const BoolSplit& y) {
                         return x.t < y.t;
                       });
      std::vector<Point> seq;
      for (const BoolSplit& s : pts)
        if (seq.empty() || DistPt(s.p, seq.back()) > 1e-9)
          seq.push_back(s.p);
      for (std::size_t k = 0; k + 1 < seq.size(); ++k)
        add_atomic(vertex_of(seq[k]), vertex_of(seq[k + 1]),
                   from_a);
    }
  };
  emit(poly_a, splits_a, true);
  emit(poly_b, splits_b, false);

  auto member = [&](bool in_a, bool in_b) {
    if (op == "union") return in_a || in_b;
    if (op == "intersect") return in_a && in_b;
    if (op == "difference") return in_a && !in_b;
    return in_a != in_b;  // xor
  };

  // Directed result boundary: interior of the result on the
  // left of every kept edge.  Membership on each side comes
  // from edge orientation for the owning polygon(s) and a
  // midpoint test for the other polygon (an atomic edge never
  // crosses the other outline, so both sides agree there).
  struct DirectedEdge {
    int from, to;
    bool used = false;
  };
  std::vector<DirectedEdge> directed;
  for (const AtomicEdge& e : edges) {
    const Point p0 = verts[static_cast<std::size_t>(e.v0)];
    const Point p1 = verts[static_cast<std::size_t>(e.v1)];
    const Point mid{(p0.x + p1.x) / 2.0, (p0.y + p1.y) / 2.0};
    bool in_a_left, in_a_right, in_b_left, in_b_right;
    if (e.dir_a != 0) {
      in_a_left = e.dir_a > 0;
      in_a_right = !in_a_left;
    } else {
      in_a_left = in_a_right =
          BoolPointInPolygon(mid, poly_a) != BoolPip::Out;
    }
    if (e.dir_b != 0) {
      in_b_left = e.dir_b > 0;
      in_b_right = !in_b_left;
    } else {
      in_b_left = in_b_right =
          BoolPointInPolygon(mid, poly_b) != BoolPip::Out;
    }
    const bool left = member(in_a_left, in_b_left);
    const bool right = member(in_a_right, in_b_right);
    if (left == right) continue;
    if (left)
      directed.push_back({e.v0, e.v1, false});
    else
      directed.push_back({e.v1, e.v0, false});
  }

  // Trace loops: at each vertex take the outgoing edge next
  // in clockwise order from the reverse of the incoming edge
  // (keeps the traced face on the left, separates contours
  // that only touch at a point).
  std::vector<std::vector<int>> outgoing(verts.size());
  for (std::size_t i = 0; i < directed.size(); ++i)
    outgoing[static_cast<std::size_t>(directed[i].from)]
        .push_back(static_cast<int>(i));
  const double kTwoPi = 6.283185307179586;
  for (std::size_t start = 0; start < directed.size(); ++start) {
    if (directed[start].used) continue;
    std::vector<Point> loop;
    std::size_t cur = start;
    bool closed_loop = false;
    for (std::size_t guard = 0; guard <= directed.size();
         ++guard) {
      DirectedEdge& e = directed[cur];
      e.used = true;
      loop.push_back(verts[static_cast<std::size_t>(e.from)]);
      if (e.to == directed[start].from) {
        closed_loop = true;
        break;
      }
      const Point at = verts[static_cast<std::size_t>(e.to)];
      const Point back = verts[static_cast<std::size_t>(e.from)];
      const double reverse = std::atan2(back.y - at.y,
                                        back.x - at.x);
      int best = -1;
      double best_delta = 0;
      for (int cand :
           outgoing[static_cast<std::size_t>(e.to)]) {
        if (directed[static_cast<std::size_t>(cand)].used)
          continue;
        const Point to = verts[static_cast<std::size_t>(
            directed[static_cast<std::size_t>(cand)].to)];
        double delta =
            std::fmod(reverse - std::atan2(to.y - at.y,
                                           to.x - at.x),
                      kTwoPi);
        if (delta <= 1e-12) delta += kTwoPi;
        if (best < 0 || delta < best_delta) {
          best = cand;
          best_delta = delta;
        }
      }
      if (best < 0) break;
      cur = static_cast<std::size_t>(best);
    }
    if (!closed_loop || loop.size() < 3) {
      if (error)
        *error = "布尔运算轮廓退化（边界无法闭合），未改动图层";
      return false;
    }
    // Drop collinear points (rectangle results stay 4-corner).
    std::vector<Point> pts;
    for (Point p : loop)
      if (pts.empty() || DistPt(p, pts.back()) > 1e-9)
        pts.push_back(p);
    bool changed = true;
    while (changed && pts.size() > 3) {
      changed = false;
      for (std::size_t i = 0; i < pts.size() && pts.size() > 3;
           ++i) {
        const Point prev = pts[(i + pts.size() - 1) % pts.size()];
        const Point curp = pts[i];
        const Point next = pts[(i + 1) % pts.size()];
        const Point u{curp.x - prev.x, curp.y - prev.y};
        const Point v{next.x - curp.x, next.y - curp.y};
        if (u.x * v.x + u.y * v.y > 0 &&
            std::fabs(u.x * v.y - u.y * v.x) <=
                1e-9 * DistPt(u, {0, 0}) * DistPt(v, {0, 0})) {
          pts.erase(pts.begin() + static_cast<long>(i));
          changed = true;
          break;
        }
      }
    }
    const double area = BoolSignedArea(pts);
    if (pts.size() < 3 || std::fabs(area) <= 1e-9)
      continue;  // sliver from touching outlines: no region
    if (area > 0)
      outers->push_back(std::move(pts));
    else
      holes->push_back(std::move(pts));
  }
  return true;
}

// Bridge one hole into an outer contour's anchor sequence:
// outer[..i], hole[j..], hole[..j], hole[j], outer[i], ...
// The bridge slit is traversed both ways, so even-odd (and
// opposite-winding nonzero) fill leaves the hole empty.
// Candidate vertex pairs are tried nearest-first; a bridge
// must not cross any contour edge and its midpoint must lie
// in the result region (inside outer, outside every hole).
bool BoolBridgeHole(std::vector<Point>* sequence,
                    const std::vector<Point>& outer,
                    const std::vector<Point>& hole,
                    const std::vector<std::vector<Point>>& holes,
                    const std::vector<std::vector<Point>>& outers,
                    std::string* error) {
  struct Cand {
    double dist;
    std::size_t i, j;
  };
  std::vector<Cand> cands;
  for (std::size_t i = 0; i < sequence->size(); ++i)
    for (std::size_t j = 0; j < hole.size(); ++j)
      cands.push_back(
          {DistPt((*sequence)[i], hole[j]), i, j});
  std::stable_sort(cands.begin(), cands.end(),
                   [](const Cand& x, const Cand& y) {
                     return x.dist < y.dist;
                   });
  auto crosses = [](Point a, Point b,
                    const std::vector<Point>& poly) {
    const std::size_t n = poly.size();
    for (std::size_t k = 0; k < n; ++k) {
      const Point c = poly[k];
      const Point d = poly[(k + 1) % n];
      if (DistPt(c, a) <= 1e-9 || DistPt(d, a) <= 1e-9 ||
          DistPt(c, b) <= 1e-9 || DistPt(d, b) <= 1e-9)
        continue;  // shared endpoint is the bridge anchor
      if (BoolSegmentsTouch(a, b, c, d)) return true;
    }
    return false;
  };
  for (const Cand& cand : cands) {
    const Point a = (*sequence)[cand.i];
    const Point b = hole[cand.j];
    if (cand.dist <= 1e-9) continue;
    const Point mid{(a.x + b.x) / 2.0, (a.y + b.y) / 2.0};
    if (BoolPointInPolygon(mid, outer) != BoolPip::In) continue;
    bool bad = false;
    for (const auto& h : holes)
      if (BoolPointInPolygon(mid, h) == BoolPip::In) bad = true;
    if (bad) continue;
    if (crosses(a, b, *sequence) || crosses(a, b, hole))
      continue;
    for (const auto& h : holes)
      if (crosses(a, b, h)) bad = true;
    for (const auto& o : outers)
      if (crosses(a, b, o)) bad = true;
    if (bad) continue;
    std::vector<Point> merged;
    for (std::size_t k = 0; k <= cand.i; ++k)
      merged.push_back((*sequence)[k]);
    for (std::size_t k = 0; k < hole.size(); ++k)
      merged.push_back(hole[(cand.j + k) % hole.size()]);
    merged.push_back(b);
    merged.push_back(a);
    for (std::size_t k = cand.i + 1; k < sequence->size(); ++k)
      merged.push_back((*sequence)[k]);
    *sequence = std::move(merged);
    return true;
  }
  if (error)
    *error = "布尔运算孔洞桥接失败（轮廓退化），未改动图层";
  return false;
}

}  // namespace

namespace {
long long HistoryNowMs(const DrawnEditor& ed) {
  if (ed.history_clock_override_ms >= 0)
    return ed.history_clock_override_ms;
  return std::chrono::duration_cast<std::chrono::milliseconds>(
             std::chrono::system_clock::now().time_since_epoch())
      .count();
}
void CapHistory(std::vector<HistoryEntry>* stack) {
  while (stack->size() > DrawnEditor::kHistoryLimit)
    stack->erase(stack->begin());
}
}  // namespace

void DrawnEditor::PushUndo(const std::string& name) {
  // Editing from a jumped-back state truncates the redo
  // branch; name it so the panel/message can say so.
  history_truncated = static_cast<int>(redo_stack.size());
  history_notice =
      history_truncated > 0
          ? "已截断后续" + std::to_string(history_truncated) + "步"
          : "";
  redo_stack.clear();
  undo_stack.push_back(
      HistoryEntry{component, name, HistoryNowMs(*this)});
  CapHistory(&undo_stack);
}

bool DrawnEditor::UndoEdit(std::string* error) {
  if (undo_stack.empty()) {
    if (error) *error = "没有可撤销的编辑";
    SetMessage("没有可撤销的编辑", true);
    return false;
  }
  const HistoryEntry entry = undo_stack.back();
  undo_stack.pop_back();
  redo_stack.push_back(
      HistoryEntry{component, entry.name, entry.timestamp_ms});
  CapHistory(&redo_stack);
  component = entry.snapshot;
  components[component_id] = component;
  dirty = true;
  SetMessage("已撤销：" + entry.name);
  return true;
}

std::vector<HistoryStep> DrawnEditor::HistorySteps() const {
  std::vector<HistoryStep> steps;
  for (std::size_t i = 0; i < undo_stack.size(); ++i) {
    if (i == 0)
      steps.push_back(
          {"初始状态", undo_stack[0].timestamp_ms, false});
    else
      steps.push_back({undo_stack[i - 1].name,
                       undo_stack[i - 1].timestamp_ms, false});
  }
  steps.push_back(
      {undo_stack.empty() ? "当前状态" : undo_stack.back().name,
       undo_stack.empty() ? 0 : undo_stack.back().timestamp_ms,
       true});
  for (std::size_t i = redo_stack.size(); i-- > 0;)
    steps.push_back(
        {redo_stack[i].name, redo_stack[i].timestamp_ms, false});
  return steps;
}

bool DrawnEditor::JumpToHistory(int index, std::string* error) {
  const int total = static_cast<int>(undo_stack.size() + 1 +
                                     redo_stack.size());
  if (index < 0 || index >= total) {
    if (error)
      *error = "history-index-out-of-range: 历史步不存在：" +
               std::to_string(index);
    SetMessage("历史步不存在", true);
    return false;
  }
  const int current = static_cast<int>(undo_stack.size());
  std::string step_error;
  while (static_cast<int>(undo_stack.size()) > index)
    if (!UndoEdit(&step_error)) return false;
  while (static_cast<int>(undo_stack.size()) < index)
    if (!RedoEdit(&step_error)) return false;
  if (index != current)
    SetMessage("已跳到历史步：" + HistorySteps()[index].name);
  return true;
}


// --------------------------------------- C5 reference image
namespace {
double ClampRef(double v, double lo, double hi) {
  if (!(v == v)) return lo;  // NaN
  return std::min(hi, std::max(lo, v));
}
std::string LowerExt(const std::string& path) {
  const std::size_t dot = path.find_last_of('.');
  const std::size_t slash = path.find_last_of('/');
  if (dot == std::string::npos ||
      (slash != std::string::npos && dot < slash))
    return "";
  std::string ext = path.substr(dot);
  for (char& c : ext)
    c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return ext;
}
bool IsImageExt(const std::string& path) {
  const std::string ext = LowerExt(path);
  return ext == ".png" || ext == ".jpg" || ext == ".jpeg";
}
// Header-only dimension parse; magic must match the format.
bool ParseImageHeader(const std::string& bytes, bool png,
                      int* w, int* h) {
  const auto byte = [&](std::size_t i) {
    return static_cast<unsigned char>(bytes[i]);
  };
  if (png) {
    static const unsigned char kMagic[8] = {0x89, 'P', 'N', 'G',
                                            0x0D, 0x0A, 0x1A, 0x0A};
    if (bytes.size() < 24) return false;
    for (int i = 0; i < 8; ++i)
      if (byte(i) != kMagic[i]) return false;
    if (bytes.compare(12, 4, "IHDR") != 0) return false;
    *w = (byte(16) << 24) | (byte(17) << 16) | (byte(18) << 8) |
         byte(19);
    *h = (byte(20) << 24) | (byte(21) << 16) | (byte(22) << 8) |
         byte(23);
    return *w > 0 && *h > 0;
  }
  if (bytes.size() < 4 || byte(0) != 0xFF || byte(1) != 0xD8)
    return false;
  std::size_t i = 2;
  while (i + 9 < bytes.size()) {
    if (byte(i) != 0xFF) return false;
    const unsigned char marker = byte(i + 1);
    if (marker == 0xC0 || marker == 0xC1 || marker == 0xC2) {
      *h = (byte(i + 5) << 8) | byte(i + 6);
      *w = (byte(i + 7) << 8) | byte(i + 8);
      return *w > 0 && *h > 0;
    }
    const std::size_t len = (byte(i + 2) << 8) | byte(i + 3);
    if (len < 2) return false;
    i += 2 + len;
  }
  return false;
}
void DesignSizeOf(const Json& component, double* w, double* h) {
  *w = 160.0;
  *h = 96.0;
  if (const Json* size = component.Get("designSize");
      size && size->IsArr() && size->arr.size() >= 2 &&
      size->arr[0].num > 0 && size->arr[1].num > 0) {
    *w = size->arr[0].num;
    *h = size->arr[1].num;
  }
}
}  // namespace

ReferenceImage DrawnEditor::Reference() const {
  const auto it = references.find(component_id);
  return it == references.end() ? ReferenceImage{} : it->second;
}

std::string DrawnEditor::ReferenceAbsPath() const {
  const ReferenceImage ref = Reference();
  if (!ref.present || ref.path.empty()) return "";
  if (!ref.path.empty() && ref.path[0] == '/') return ref.path;
  return (std::filesystem::path(library_dir) / ref.path)
      .lexically_normal()
      .string();
}

bool DrawnEditor::PersistReference(std::string* error) {
  if (library_dir.empty()) return true;
  Json comps = Json::ObjOf({});
  for (const auto& [cid, ref] : references) {
    if (!ref.present) continue;
    comps.Set(cid,
              Json::ObjOf({
                  {"imageSize",
                   Json::ArrOf({Json::IntOf(ref.image_w),
                                Json::IntOf(ref.image_h)})},
                  {"locked", Json::BoolOf(ref.locked)},
                  {"offset",
                   Json::ArrOf({Json::NumOf(Round3(ref.offset_x)),
                                Json::NumOf(Round3(ref.offset_y))})},
                  {"opacity", Json::NumOf(Round3(ref.opacity))},
                  {"path", Json::StrOf(ref.path)},
                  {"scale", Json::NumOf(Round3(ref.scale))},
                  {"visible", Json::BoolOf(ref.visible)},
              }));
  }
  const Json root = Json::ObjOf({
      {"components", std::move(comps)},
      {"schema", Json::StrOf("drawn-reference/1")},
  });
  std::string write_error;
  if (!WriteFileAtomic(library_dir + "/reference.json",
                       CanonicalJson(root), &write_error)) {
    if (error) *error = write_error;
    return false;
  }
  return true;
}

bool DrawnEditor::SetReference(const std::string& path,
                               std::string* error) {
  auto fail = [&](const std::string& what) {
    if (error) *error = what;
    SetMessage(what, true);
    return false;
  };
  if (path.empty())
    return fail("reference-empty-path: 参考图路径为空");
  if (!IsImageExt(path))
    return fail("reference-unsupported-format: 参考图只支持 "
                "PNG/JPEG：" +
                path);
  std::string bytes;
  if (!ReadFile(path, &bytes) || bytes.empty())
    return fail("reference-not-found: 参考图文件不存在或为空：" +
                path);
  int w = 0, h = 0;
  if (!ParseImageHeader(bytes, LowerExt(path) == ".png", &w, &h) ||
      w > 20000 || h > 20000)
    return fail("reference-bad-image: 参考图文件头损坏或尺寸非法：" +
                path);
  ReferenceImage ref;
  ref.present = true;
  // Store relative to the library dir when inside it or its
  // parent project dir (../name), absolute otherwise, so a
  // moved project keeps its reference.
  const std::filesystem::path abs =
      std::filesystem::path(path).is_absolute()
          ? std::filesystem::path(path).lexically_normal()
          : (std::filesystem::current_path() / path)
                .lexically_normal();
  const std::filesystem::path rel =
      abs.lexically_relative(
          std::filesystem::path(library_dir).lexically_normal());
  const std::string rel_text = rel.string();
  ref.path =
      (!rel_text.empty() && rel_text.rfind("../..", 0) != 0)
          ? rel_text
          : abs.string();
  ref.image_w = w;
  ref.image_h = h;
  ref.opacity = 0.5;
  ref.locked = true;
  ref.visible = true;
  references[component_id] = ref;
  FitReference();  // also persists
  SetMessage("已导入参考图 " +
             std::filesystem::path(path).filename().string() +
             "（" + std::to_string(w) + "×" + std::to_string(h) +
             "，已锁定描摹）");
  return true;
}

void DrawnEditor::ClearReference() {
  references.erase(component_id);
  std::string error;
  PersistReference(&error);
  SetMessage("已移除参考图");
}

std::vector<std::string> DrawnEditor::ReferenceCandidates() const {
  std::vector<std::string> out;
  const std::filesystem::path lib(library_dir);
  const std::vector<std::filesystem::path> dirs = {
      lib, lib / "reference", lib.parent_path()};
  for (const auto& dir : dirs) {
    std::error_code ec;
    if (!std::filesystem::is_directory(dir, ec)) continue;
    for (const auto& entry :
         std::filesystem::directory_iterator(dir, ec)) {
      if (entry.is_regular_file(ec) &&
          IsImageExt(entry.path().string()))
        out.push_back(entry.path().string());
    }
  }
  std::sort(out.begin(), out.end());
  out.erase(std::unique(out.begin(), out.end()), out.end());
  return out;
}

void DrawnEditor::SetReferenceOpacity(double opacity) {
  auto it = references.find(component_id);
  if (it == references.end() || !it->second.present) return;
  it->second.opacity = ClampRef(opacity, 0.0, 1.0);
  std::string error;
  PersistReference(&error);
}
void DrawnEditor::SetReferenceLocked(bool locked) {
  auto it = references.find(component_id);
  if (it == references.end() || !it->second.present) return;
  it->second.locked = locked;
  std::string error;
  PersistReference(&error);
  SetMessage(locked ? "参考图已锁定（描摹不移动它）"
                    : "参考图已解锁（拖动对齐）");
}
void DrawnEditor::SetReferenceVisible(bool visible) {
  auto it = references.find(component_id);
  if (it == references.end() || !it->second.present) return;
  it->second.visible = visible;
  std::string error;
  PersistReference(&error);
}
void DrawnEditor::SetReferenceScale(double scale) {
  auto it = references.find(component_id);
  if (it == references.end() || !it->second.present) return;
  ReferenceImage& ref = it->second;
  const double clamped = ClampRef(scale, 0.01, 50.0);
  // Scale about the image centre so alignment stays put.
  ref.offset_x += ref.image_w * (ref.scale - clamped) / 2.0;
  ref.offset_y += ref.image_h * (ref.scale - clamped) / 2.0;
  ref.scale = clamped;
  ref.offset_x = ClampRef(ref.offset_x, -10000.0, 10000.0);
  ref.offset_y = ClampRef(ref.offset_y, -10000.0, 10000.0);
  std::string error;
  PersistReference(&error);
}
void DrawnEditor::MoveReferenceBy(double dx, double dy) {
  const ReferenceImage ref = Reference();
  SetReferenceOffset(ref.offset_x + dx, ref.offset_y + dy);
}
void DrawnEditor::SetReferenceOffset(double x, double y) {
  auto it = references.find(component_id);
  if (it == references.end() || !it->second.present) return;
  it->second.offset_x = ClampRef(x, -10000.0, 10000.0);
  it->second.offset_y = ClampRef(y, -10000.0, 10000.0);
  std::string error;
  PersistReference(&error);
}
void DrawnEditor::FitReference() {
  auto it = references.find(component_id);
  if (it == references.end() || !it->second.present ||
      it->second.image_w <= 0)
    return;
  double dw = 0, dh = 0;
  DesignSizeOf(component, &dw, &dh);
  ReferenceImage& ref = it->second;
  ref.scale = ClampRef(
      std::min(dw / ref.image_w, dh / ref.image_h), 0.01, 50.0);
  ref.offset_x = (dw - ref.image_w * ref.scale) / 2.0;
  ref.offset_y = (dh - ref.image_h * ref.scale) / 2.0;
  std::string error;
  PersistReference(&error);
}
void DrawnEditor::CenterReference() {
  auto it = references.find(component_id);
  if (it == references.end() || !it->second.present) return;
  double dw = 0, dh = 0;
  DesignSizeOf(component, &dw, &dh);
  ReferenceImage& ref = it->second;
  ref.offset_x = ClampRef((dw - ref.image_w * ref.scale) / 2.0,
                          -10000.0, 10000.0);
  ref.offset_y = ClampRef((dh - ref.image_h * ref.scale) / 2.0,
                          -10000.0, 10000.0);
  std::string error;
  PersistReference(&error);
}
Rect DrawnEditor::ReferenceRect() const {
  const ReferenceImage ref = Reference();
  if (!ref.present) return Rect{};
  return Rect{ref.offset_x, ref.offset_y,
              ref.image_w * ref.scale, ref.image_h * ref.scale};
}

// ------------------------------------------------- brush editor
std::vector<Json> DrawnEditor::AvailableBrushes() const {
  std::vector<Json> out = BrushPresetsRef();
  if (const Json* brushes = library.Get("brushes");
      brushes && brushes->IsArr())
    for (const Json& def : brushes->arr) {
      bool replaced = false;
      for (Json& entry : out)
        if (entry.Text("id") == def.Text("id")) {
          entry = def;  // library definition wins its id
          replaced = true;
        }
      if (!replaced) out.push_back(def);
    }
  return out;
}

bool DrawnEditor::BrushDefinition(const std::string& id,
                                  Json* out) const {
  if (const Json* brushes = library.Get("brushes");
      brushes && brushes->IsArr())
    for (const Json& def : brushes->arr)
      if (def.Text("id") == id) {
        *out = def;
        return true;
      }
  for (const Json& preset : BrushPresetsRef())
    if (preset.Text("id") == id) {
      *out = preset;
      return true;
    }
  return false;
}

bool DrawnEditor::SelectBrush(const std::string& id,
                              std::string* error) {
  Json def;
  if (!BrushDefinition(id, &def)) {
    if (error) *error = "unknown-brush: 未知画笔：" + id;
    SetMessage("未知画笔：" + id, true);
    return false;
  }
  brush_id = id;
  brush_params.clear();
  SetMessage("画笔已选 " + def.Text("name") + "（" + id + "）");
  return true;
}

bool DrawnEditor::SetBrushSize(double size, std::string* error) {
  if (!(size > 0) || size > 512) {
    if (error) *error = "bad-brush-size: 画笔大小须在 (0,512]";
    SetMessage("画笔大小须在 (0,512]", true);
    return false;
  }
  brush_size = size;
  return true;
}

bool DrawnEditor::SetBrushParam(const std::string& name,
                                double value, std::string* error) {
  const BrushParamSpec* spec = FindBrushParam(name);
  if (!spec) {
    if (error) *error = "unknown-brush-param: 未知画笔参数：" + name;
    return false;
  }
  if (!std::isfinite(value) || value < spec->lo ||
      value > spec->hi ||
      (spec->integer && value != std::floor(value))) {
    if (error)
      *error = "bad-brush-param: 画笔参数 " + name + " 越界";
    SetMessage("画笔参数 " + name + " 越界", true);
    return false;
  }
  // Taper pair must stay within the merged budget.
  if (name == "taperStart" || name == "taperEnd") {
    const double other = BrushParamValue(
        name == "taperStart" ? "taperEnd" : "taperStart");
    if (value + other > 1.0) {
      if (error)
        *error =
            "bad-brush-taper: taperStart+taperEnd 须不大于 1";
      return false;
    }
  }
  brush_params[name] = value;
  return true;
}

void DrawnEditor::ClearBrushParam(const std::string& name) {
  brush_params.erase(name);
}

double DrawnEditor::BrushParamValue(const std::string& name) const {
  const BrushParamSpec* spec = FindBrushParam(name);
  if (!spec) return -1.0;
  const auto it = brush_params.find(name);
  if (it != brush_params.end()) return it->second;
  Json def;
  if (BrushDefinition(brush_id, &def))
    if (const Json* params = def.Get("params");
        params && params->Get(name.c_str()) &&
        params->Get(name.c_str())->kind == Json::Kind::Num)
      return params->Get(name.c_str())->num;
  return spec->def;
}

bool DrawnEditor::EnsureBrushInLibrary(const std::string& id,
                                       std::string* error) {
  if (const Json* brushes = library.Get("brushes");
      brushes && brushes->IsArr())
    for (const Json& def : brushes->arr)
      if (def.Text("id") == id) return true;
  Json def;
  if (!BrushDefinition(id, &def)) {
    if (error) *error = "unknown-brush: 未知画笔：" + id;
    return false;
  }
  if (!library.IsObj()) library = Json::ObjOf({});
  Json* brushes = library.GetMut("brushes");
  if (!brushes || !brushes->IsArr()) {
    library.Set("brushes", Json::ArrOf({}));
    brushes = library.GetMut("brushes");
  }
  brushes->arr.push_back(std::move(def));
  library_dirty = true;
  dirty = true;
  return true;
}

bool DrawnEditor::SaveCustomBrush(
    const std::string& name, const std::vector<Point>& tip_points,
    const std::map<std::string, double>& params, bool global,
    std::string* error, std::string* new_id) {
  Json tip;
  std::string local_error;
  if (!NormalizeBrushTip(tip_points, &tip, &local_error)) {
    if (error) *error = local_error;
    SetMessage(local_error, true);
    return false;
  }
  Json params_json = Json::ObjOf({});
  for (const auto& [key, value] : params)
    params_json.Set(key, Json::NumOf(Round3(value)));
  if (!ValidateBrushParams(params_json, &local_error)) {
    if (error) *error = local_error;
    SetMessage(local_error, true);
    return false;
  }
  std::string id;
  for (int k = 1;; ++k) {
    id = "custom-" + std::to_string(k);
    Json existing;
    if (!BrushDefinition(id, &existing)) break;
  }
  Json def = Json::ObjOf({
      {"id", Json::StrOf(id)},
      {"name", Json::StrOf(name.empty() ? "自制画笔" : name)},
      {"tipPath", std::move(tip)},
  });
  if (!params.empty()) def.Set("params", std::move(params_json));
  if (!ValidateBrushDefinition(def, &local_error)) {
    if (error) *error = local_error;
    SetMessage(local_error, true);
    return false;
  }
  if (!library.IsObj()) library = Json::ObjOf({});
  Json* brushes = library.GetMut("brushes");
  if (!brushes || !brushes->IsArr()) {
    library.Set("brushes", Json::ArrOf({}));
    brushes = library.GetMut("brushes");
  }
  brushes->arr.push_back(def);
  library_dirty = true;
  dirty = true;
  if (global) {
    std::error_code ec;
    std::filesystem::create_directories(brush_global_dir, ec);
    const std::string path =
        brush_global_dir + "/" + id + ".drawbrush.json";
    std::string write_error;
    const Json pack = MakeBrushPack(
        {def}, id + "-pack", def.Text("name"));
    if (!WriteFileAtomic(path, CanonicalJson(pack), &write_error)) {
      if (error) *error = write_error;
      SetMessage(write_error, true);
      return false;
    }
  }
  brush_id = id;
  brush_params.clear();
  if (new_id) *new_id = id;
  SetMessage("自制画笔已存 " + id +
             (global ? "（工程 + 全局包）" : "（工程内）"));
  return true;
}

std::vector<std::string> DrawnEditor::BrushPackFiles() const {
  std::vector<std::string> out;
  const std::string dirs[3] = {library_dir,
                               library_dir + "/brushes",
                               brush_global_dir};
  for (const std::string& dir : dirs) {
    std::error_code ec;
    if (!std::filesystem::is_directory(dir, ec)) continue;
    for (const auto& entry :
         std::filesystem::directory_iterator(dir, ec)) {
      const std::string name = entry.path().filename().string();
      const std::string suffix = ".drawbrush.json";
      if (name.size() > suffix.size() &&
          name.compare(name.size() - suffix.size(),
                       suffix.size(), suffix) == 0)
        out.push_back(entry.path().string());
    }
  }
  std::sort(out.begin(), out.end());
  out.erase(std::unique(out.begin(), out.end()), out.end());
  return out;
}

bool DrawnEditor::LoadBrushPackFile(const std::string& path,
                                    bool replace,
                                    std::string* error,
                                    int* added) {
  std::string text;
  if (!ReadFile(path, &text)) {
    if (error) *error = "无法读取画笔包：" + path;
    SetMessage("无法读取画笔包：" + path, true);
    return false;
  }
  Json pack;
  std::string parse_error;
  if (!ParseJson(text, &pack, &parse_error)) {
    if (error) *error = "画笔包解析失败：" + parse_error;
    SetMessage("画笔包解析失败：" + parse_error, true);
    return false;
  }
  int count = 0;
  std::string merge_error;
  if (!MergeBrushPackInto(&library, pack, replace, &merge_error,
                          &count)) {
    if (error) *error = merge_error;
    SetMessage(merge_error, true);
    return false;
  }
  library_dirty = true;
  dirty = true;
  if (added) *added = count;
  SetMessage("画笔包已加载 " + pack.Text("name") + "（" +
             std::to_string(count) + " 支）");
  return true;
}

bool DrawnEditor::ExportBrushPackFile(const std::string& path,
                                      std::string* error) {
  std::vector<Json> brushes;
  if (const Json* stored = library.Get("brushes");
      stored && stored->IsArr())
    brushes = stored->arr;
  if (brushes.empty()) {
    Json def;
    if (!BrushDefinition(brush_id, &def)) {
      if (error) *error = "unknown-brush: 未知画笔：" + brush_id;
      return false;
    }
    brushes.push_back(std::move(def));
  }
  const Json pack = MakeBrushPack(
      brushes, "library-brushes",
      library.Text("name", "工程画笔") + "画笔包");
  std::string pack_error;
  if (!ValidateBrushPack(pack, &pack_error)) {
    if (error) *error = pack_error;
    SetMessage(pack_error, true);
    return false;
  }
  std::error_code ec;
  const std::filesystem::path target(path);
  if (target.has_parent_path())
    std::filesystem::create_directories(target.parent_path(), ec);
  std::string write_error;
  if (!WriteFileAtomic(path, CanonicalJson(pack), &write_error)) {
    if (error) *error = write_error;
    SetMessage(write_error, true);
    return false;
  }
  SetMessage("画笔包已导出 " + path + "（" +
             std::to_string(brushes.size()) + " 支）");
  return true;
}

void DrawnEditor::BeginStrokeAt(double x, double y,
                                double time_ms, double pressure) {
  // PERF-A: clear+push keeps the vectors' capacity across
  // strokes instead of reallocating per stroke.
  stroke_points.clear();
  stroke_points.push_back({x, y});
  stroke_samples.clear();
  stroke_samples.push_back({{x, y}, time_ms, pressure});
  stroke_raw_last = {x, y};
  stroke_has_raw = true;
}

void DrawnEditor::AddStrokePointAt(double x, double y,
                                   double time_ms,
                                   double pressure) {
  if (stroke_points.empty()) {
    BeginStrokeAt(x, y, time_ms, pressure);
    return;
  }
  // C3追加 stabilizer: string-pull + speed-adaptive EMA.
  // The preview point trails the finger inside a pull radius
  // (strength-scaled), killing hand jitter live; fast moves
  // raise alpha so corners are not rounded off.  EndStroke
  // appends the raw endpoint so the stroke ends where the
  // finger lifted.
  const Point raw{x, y};
  stroke_raw_last = raw;
  stroke_has_raw = true;
  const Point last = stroke_points.back();
  const double dist = DistPt(raw, last);
  const double pull = 2.0 + smoothing * 16.0;
  Point next = raw;
  if (smoothing > 0.01 && dist < pull) {
    const double alpha =
        std::clamp(0.25 + 0.75 * dist / pull, 0.25, 1.0) *
        (1.0 - smoothing * 0.55);
    next = {last.x + (raw.x - last.x) * alpha,
            last.y + (raw.y - last.y) * alpha};
  }
  if (DistPt(next, last) >= 0.8) {
    stroke_points.push_back(next);
    stroke_samples.push_back({next, time_ms, pressure});
  }
}

void DrawnEditor::BeginStroke(double x, double y) {
  BeginStrokeAt(x, y, 0.0, 1.0);
}

void DrawnEditor::AddStrokePoint(double x, double y) {
  // No clock on this path: synthesize 16ms steps, pressure 1.
  const double next =
      stroke_samples.empty() ? 0.0
                             : stroke_samples.back().time_ms + 16.0;
  AddStrokePointAt(x, y, next, 1.0);
}


// C3 symmetry: mirror copies of a just-created stroke layer
// as real layers (export does not depend on the toggle).
// Same undo step as the original stroke.
void AddSymmetryCopies(DrawnEditor* ed, const std::string& id) {
  if (ed->symmetry == "off") return;
  const Json* src = ed->FindLayer(id);
  if (!src) return;
  double ax = ed->symmetry_ax, ay = ed->symmetry_ay;
  if (!ed->symmetry_axis_set) {
    const Json* size = ed->component.Get("designSize");
    if (size && size->IsArr() && size->arr.size() >= 2) {
      ax = size->arr[0].num / 2.0;
      ay = size->arr[1].num / 2.0;
    }
  }
  struct Xf { double a, b, c, d, e, f; };
  std::vector<Xf> xfs;
  if (ed->symmetry == "vertical" || ed->symmetry == "both")
    xfs.push_back({-1, 0, 0, 1, 2 * ax, 0});
  if (ed->symmetry == "horizontal" || ed->symmetry == "both")
    xfs.push_back({1, 0, 0, -1, 0, 2 * ay});
  if (ed->symmetry == "both")
    xfs.push_back({-1, 0, 0, -1, 2 * ax, 2 * ay});
  if (ed->symmetry == "radial") {
    const int n = std::max(2, ed->symmetry_radial);
    for (int k = 1; k < n; ++k) {
      const double rad = 2 * 3.14159265358979 * k / n;
      const double cs = std::cos(rad), sn = std::sin(rad);
      xfs.push_back({cs, -sn, sn, cs,
                     ax - (cs * ax - sn * ay),
                     ay - (sn * ax + cs * ay)});
    }
  }
  auto xform_pair = [](Json* v, const Xf& xf) {
    if (!v || !v->IsArr() || v->arr.size() < 2) return;
    const double x = v->arr[0].num, y = v->arr[1].num;
    v->arr[0] = Json::NumOf(Round3(xf.a * x + xf.b * y + xf.e));
    v->arr[1] = Json::NumOf(Round3(xf.c * x + xf.d * y + xf.f));
  };
  for (const Xf& xf : xfs) {
    Json copy = *src;
    const std::string fresh =
        UniqueLayerId(ed->component, id + "Sym");
    copy.Set("id", Json::StrOf(fresh));
    if (Json* shape = copy.GetMut("shape")) {
      if (Json* anchors = shape->GetMut("anchors");
          anchors && anchors->IsArr())
        for (Json& pt : anchors->arr) xform_pair(&pt, xf);
      if (Json* handles = shape->GetMut("handles");
          handles && handles->IsArr())
        for (Json& h : handles->arr)
          if (h.IsArr())
            for (Json& pt : h.arr) xform_pair(&pt, xf);
    }
    EnsureLayers(&ed->component)->arr.push_back(std::move(copy));
    src = ed->FindLayer(id);  // arr may have reallocated
  }
}

bool DrawnEditor::EndStroke(std::string* error,
                            std::string* new_layer,
                            bool* closed_out) {
  if (!loaded) {
    if (error) *error = "尚未打开组件";
    stroke_points.clear();
    return false;
  }
  // Append the raw lift point: the stabilizer trails the
  // finger, the finished stroke must end where it lifted.
  if (stroke_has_raw && !stroke_points.empty() &&
      DistPt(stroke_raw_last, stroke_points.back()) >= 0.8) {
    stroke_points.push_back(stroke_raw_last);
    stroke_samples.push_back(
        {stroke_raw_last,
         stroke_samples.empty() ? 0.0
                                : stroke_samples.back().time_ms,
         stroke_samples.empty() ? 1.0
                                : stroke_samples.back().pressure});
  }
  stroke_has_raw = false;
  const std::vector<StrokeSample> raw_samples = stroke_samples;
  std::vector<Point> pts =
      SimplifyStroke(stroke_points, smoothing);
  stroke_points.clear();
  stroke_samples.clear();
  if (pts.size() < 2) {
    if (error) *error = "笔画太短，未生成图层";
    SetMessage("笔画太短，未生成图层", true);
    return false;
  }
  double min_x = pts[0].x, max_x = pts[0].x;
  double min_y = pts[0].y, max_y = pts[0].y;
  for (Point p : pts) {
    min_x = std::min(min_x, p.x); max_x = std::max(max_x, p.x);
    min_y = std::min(min_y, p.y); max_y = std::max(max_y, p.y);
  }
  const double diag = std::hypot(max_x - min_x, max_y - min_y);
  const bool closed =
      pts.size() >= 3 &&
      DistPt(pts.front(), pts.back()) <=
          std::max(12.0, 0.08 * diag);
  if (closed) pts.pop_back();
  if (pts.size() < 2) {
    if (error) *error = "笔画太短，未生成图层";
    return false;
  }
  if (brush_mode) {
    // Brush stroke layer: path + fill (ink) + brush field.
    // The definition is copied into library.brushes first so
    // the saved model resolves the ref for the exporter.
    std::string brush_error;
    if (!EnsureBrushInLibrary(brush_id, &brush_error)) {
      if (error) *error = brush_error;
      SetMessage(brush_error, true);
      return false;
    }
    PushUndo("画笔笔画");
    const std::string id = UniqueLayerId(component, "brush");
    std::vector<Json> anchors;
    for (Point pt : pts) anchors.push_back(PointJson(pt.x, pt.y));
    std::vector<Json> handles;
    std::vector<Json> anchor_types;
    const std::size_t np = pts.size();
    for (std::size_t i = 0; i < np; ++i) {
      const Point prev =
          closed ? pts[(i + np - 1) % np]
                 : pts[i == 0 ? 0 : i - 1];
      const Point next =
          closed ? pts[(i + 1) % np]
                 : pts[i + 1 < np ? i + 1 : np - 1];
      const Point off{(next.x - prev.x) / 6.0,
                      (next.y - prev.y) / 6.0};
      handles.push_back(Json::ArrOf(
          {PointJson(pts[i].x - off.x, pts[i].y - off.y),
           PointJson(pts[i].x + off.x, pts[i].y + off.y)}));
      const bool endpoint = !closed && (i == 0 || i + 1 == np);
      anchor_types.push_back(
          Json::StrOf(endpoint ? "corner" : "smooth"));
    }
    Json brush_field = Json::ObjOf({
        {"ref", Json::StrOf(brush_id)},
        {"size", Json::NumOf(Round3(brush_size))},
    });
    if (!brush_params.empty()) {
      Json params = Json::ObjOf({});
      for (const auto& [name, value] : brush_params)
        params.Set(name, Json::NumOf(Round3(value)));
      brush_field.Set("params", std::move(params));
    }
    // samples: arc-length ratio + speed (units/sec from the
    // timed raw points) + pressure, decimated to <= 64 with
    // first/last kept and at strictly increasing.
    if (raw_samples.size() >= 2) {
      std::vector<double> arc(raw_samples.size(), 0.0);
      for (std::size_t i = 1; i < raw_samples.size(); ++i)
        arc[i] = arc[i - 1] +
                 DistPt(raw_samples[i].point,
                        raw_samples[i - 1].point);
      const double total_arc = arc.back();
      if (total_arc > 0) {
        std::vector<std::size_t> keep;
        const std::size_t stride =
            raw_samples.size() > 64
                ? (raw_samples.size() + 63) / 64
                : 1;
        for (std::size_t i = 0; i < raw_samples.size();
             i += stride)
          keep.push_back(i);
        if (keep.back() != raw_samples.size() - 1)
          keep.push_back(raw_samples.size() - 1);
        std::vector<Json> samples;
        double last_at = -1.0;
        for (std::size_t k = 0; k < keep.size(); ++k) {
          const std::size_t i = keep[k];
          const double at = Round3(
              std::clamp(arc[i] / total_arc, 0.0, 1.0));
          if (at <= last_at && k + 1 < keep.size()) continue;
          // Speed over the neighbouring raw interval.
          const std::size_t lo = i > 0 ? i - 1 : i;
          const std::size_t hi =
              i + 1 < raw_samples.size() ? i + 1 : i;
          const double dt = (raw_samples[hi].time_ms -
                             raw_samples[lo].time_ms) /
                            1000.0;
          const double speed =
              dt > 0 ? (arc[hi] - arc[lo]) / dt : 0.0;
          samples.push_back(Json::ObjOf({
              {"at", Json::NumOf(at)},
              {"pressure",
               Json::NumOf(Round3(std::clamp(
                   raw_samples[i].pressure, 0.0, 1.0)))},
              {"speed", Json::NumOf(Round3(speed))},
          }));
          last_at = at;
        }
        if (samples.size() >= 2)
          brush_field.Set("samples",
                          Json::ArrOf(std::move(samples)));
      }
    }
    Json fresh = Json::ObjOf({
        {"brush", std::move(brush_field)},
        {"fill", ink_set ? Json::ObjOf({{"color", Json::StrOf(
                                            ArgbToHex(ink_argb))}})
                         : Json::ObjOf({{"token",
                                          Json::StrOf("primary")}})},
        {"id", Json::StrOf(id)},
        {"kind", Json::StrOf("path")},
        {"opacity", Json::NumOf(1)},
        {"shape",
         Json::ObjOf({
             {"anchorTypes", Json::ArrOf(std::move(anchor_types))},
             {"anchors", Json::ArrOf(std::move(anchors))},
             {"closed", Json::BoolOf(closed)},
             {"handles", Json::ArrOf(std::move(handles))},
             {"type", Json::StrOf("path")},
         })},
    });
    EnsureLayers(&component)->arr.push_back(std::move(fresh));
    selected_layer = id;
    dirty = true;
    if (new_layer) *new_layer = id;
    if (closed_out) *closed_out = closed;
    AddSymmetryCopies(this, id);
    char buf[160];
    std::snprintf(buf, sizeof(buf), "画笔笔画 %s（%s，size %.0f）",
                  id.c_str(), brush_id.c_str(), brush_size);
    SetMessage(buf);
    return true;
  }
  PushUndo("手绘笔画");
  const std::string id = UniqueLayerId(component, "hand");
  std::vector<Json> anchors;
  for (Point p : pts) anchors.push_back(PointJson(p.x, p.y));
  // Catmull-Rom fit over the simplified anchors (count
  // unchanged): handle offset (P[i+1]-P[i-1])/6, wrapping when
  // closed, endpoint difference when open.  Interior anchors
  // are smooth, open endpoints corner.
  std::vector<Json> handles;
  std::vector<Json> anchor_types;
  const std::size_t np = pts.size();
  for (std::size_t i = 0; i < np; ++i) {
    const Point prev =
        closed ? pts[(i + np - 1) % np]
               : pts[i == 0 ? 0 : i - 1];
    const Point next =
        closed ? pts[(i + 1) % np]
               : pts[i + 1 < np ? i + 1 : np - 1];
    const Point off{(next.x - prev.x) / 6.0,
                    (next.y - prev.y) / 6.0};
    handles.push_back(Json::ArrOf(
        {PointJson(pts[i].x - off.x, pts[i].y - off.y),
         PointJson(pts[i].x + off.x, pts[i].y + off.y)}));
    const bool endpoint = !closed && (i == 0 || i + 1 == np);
    anchor_types.push_back(
        Json::StrOf(endpoint ? "corner" : "smooth"));
  }
  Json fresh = Json::ObjOf({
      {"id", Json::StrOf(id)},
      {"kind", Json::StrOf("path")},
      {"opacity", Json::NumOf(1)},
      {"shape",
       Json::ObjOf({
           {"anchorTypes", Json::ArrOf(std::move(anchor_types))},
           {"anchors", Json::ArrOf(std::move(anchors))},
           {"closed", Json::BoolOf(closed)},
           {"handles", Json::ArrOf(std::move(handles))},
           {"type", Json::StrOf("path")},
       })},
      {"stroke",
       ink_set ? Json::ObjOf(
                     {{"color", Json::StrOf(ArgbToHex(ink_argb))},
                      {"width", Json::NumOf(2)}})
               : Json::ObjOf({{"token", Json::StrOf("outline")},
                              {"width", Json::NumOf(2)}})},
  });
  if (closed && stroke_fill)
    fresh.Set("fill",
              ink_set ? Json::ObjOf({{"color", Json::StrOf(
                                                  ArgbToHex(ink_argb))}})
                      : Json::ObjOf(
                            {{"token", Json::StrOf("primary")}}));
  EnsureLayers(&component)->arr.push_back(std::move(fresh));
  selected_layer = id;
  dirty = true;
  if (new_layer) *new_layer = id;
  if (closed_out) *closed_out = closed;
  AddSymmetryCopies(this, id);
  char buf[128];
  std::snprintf(buf, sizeof(buf), "手绘%s图层 %s（%zu 节点）",
                closed ? "闭合" : "开放", id.c_str(), pts.size());
  SetMessage(buf);
  return true;
}

int DrawnEditor::NearestAnchor(double x, double y,
                               double max_dist) const {
  const Json* layer = FindLayer(selected_layer);
  if (!layer || !layer->Get("shape")) return -1;
  const Json* anchors = layer->Get("shape")->Get("anchors");
  if (!anchors || !anchors->IsArr()) return -1;
  int best = -1;
  double best_d = max_dist;
  for (std::size_t i = 0; i < anchors->arr.size(); ++i) {
    const Json& a = anchors->arr[i];
    if (!a.IsArr() || a.arr.size() < 2) continue;
    const double d = std::hypot(a.arr[0].num - x, a.arr[1].num - y);
    if (d <= best_d) { best_d = d; best = static_cast<int>(i); }
  }
  return best;
}

bool DrawnEditor::MoveAnchor(int index, double x, double y,
                             std::string* error) {
  Json* shape = SelectedShape(this);
  Json* anchors = shape ? shape->GetMut("anchors") : nullptr;
  if (!anchors || index < 0 ||
      index >= static_cast<int>(anchors->arr.size())) {
    if (error) *error = "没有可拖动的节点（先选中路径图层）";
    return false;
  }
  Point old_anchor{0, 0};
  if (!AnchorAt(*shape, index, &old_anchor)) {
    if (error) *error = "节点坐标非法，无法拖动";
    return false;
  }
  PushUndo("移动节点");
  anchors->arr[static_cast<std::size_t>(index)] = PointJson(x, y);
  // Handles travel with the anchor, keeping their relative
  // offsets (null handle entries stay null: corner semantics
  // already follow the anchor).
  if (Json* handles = shape->GetMut("handles");
      handles && handles->IsArr() &&
      index < static_cast<int>(handles->arr.size())) {
    Json& entry = handles->arr[static_cast<std::size_t>(index)];
    if (entry.IsArr()) {
      for (std::size_t w = 0; w < entry.arr.size() && w < 2;
           ++w) {
        double hx = 0, hy = 0;
        if (PairOf(&entry.arr[w], &hx, &hy))
          entry.arr[w] = PointJson(hx + x - old_anchor.x,
                                   hy + y - old_anchor.y);
      }
    }
  }
  dirty = true;
  char buf[96];
  std::snprintf(buf, sizeof(buf), "节点 %d @ (%.0f,%.0f)",
                index, x, y);
  SetMessage(buf);
  return true;
}

bool DrawnEditor::InsertAnchor(double x, double y,
                               std::string* error, int* index) {
  Json* shape = SelectedShape(this);
  Json* anchors = shape ? shape->GetMut("anchors") : nullptr;
  if (!anchors || !anchors->IsArr()) {
    if (error) *error = "没有可增节点的路径图层";
    return false;
  }
  PushUndo("插入节点");
  std::size_t at = anchors->arr.size();
  if (anchors->arr.size() >= 2) {
    const bool closed = shape->BoolOr("closed", false);
    const std::size_t segs =
        closed ? anchors->arr.size() : anchors->arr.size() - 1;
    double best = 1e18;
    for (std::size_t i = 0; i < segs; ++i) {
      const Json& a = anchors->arr[i];
      const Json& b =
          anchors->arr[(i + 1) % anchors->arr.size()];
      double ax = 0, ay = 0, bx = 0, by = 0;
      if (!PairOf(&a, &ax, &ay) || !PairOf(&b, &bx, &by))
        continue;
      const double d = PerpDist({x, y}, {ax, ay}, {bx, by});
      if (d < best) { best = d; at = i + 1; }
    }
  }
  // Normalise parallel arrays first so the insert lands at
  // the same index in anchors/handles/anchorTypes.
  SyncHandles(shape, anchors->arr.size());
  SyncAnchorTypes(shape, anchors->arr.size());
  anchors->arr.insert(anchors->arr.begin() +
                          static_cast<long>(at),
                      PointJson(x, y));
  if (Json* handles = shape->GetMut("handles");
      handles && handles->IsArr() && at <= handles->arr.size())
    handles->arr.insert(
        handles->arr.begin() + static_cast<long>(at),
        Json::ArrOf({PointJson(x, y), PointJson(x, y)}));
  if (Json* types = shape->GetMut("anchorTypes");
      types && types->IsArr() && at <= types->arr.size())
    types->arr.insert(types->arr.begin() +
                          static_cast<long>(at),
                      Json::StrOf("corner"));
  SyncHandles(shape, anchors->arr.size());
  SyncAnchorTypes(shape, anchors->arr.size());
  dirty = true;
  if (index) *index = static_cast<int>(at);
  SetMessage("已增节点 " + std::to_string(at));
  return true;
}

bool DrawnEditor::DeleteAnchor(int index, std::string* error) {
  Json* shape = SelectedShape(this);
  Json* anchors = shape ? shape->GetMut("anchors") : nullptr;
  if (!anchors || index < 0 ||
      index >= static_cast<int>(anchors->arr.size())) {
    if (error) *error = "没有可删的节点";
    return false;
  }
  if (anchors->arr.size() <= 2) {
    if (error) *error = "节点数已是最少（2），不能再删";
    SetMessage("节点数已是最少（2），不能再删", true);
    return false;
  }
  PushUndo("删除节点");
  SyncHandles(shape, anchors->arr.size());
  SyncAnchorTypes(shape, anchors->arr.size());
  anchors->arr.erase(anchors->arr.begin() + index);
  if (Json* handles = shape->GetMut("handles");
      handles && handles->IsArr() &&
      index < static_cast<int>(handles->arr.size()))
    handles->arr.erase(handles->arr.begin() + index);
  if (Json* types = shape->GetMut("anchorTypes");
      types && types->IsArr() &&
      index < static_cast<int>(types->arr.size()))
    types->arr.erase(types->arr.begin() + index);
  SyncHandles(shape, anchors->arr.size());
  SyncAnchorTypes(shape, anchors->arr.size());
  dirty = true;
  SetMessage("已删节点 " + std::to_string(index));
  return true;
}

std::string DrawnEditor::AnchorTypeOf(int index) const {
  const Json* shape = SelectedShapeConst(*this);
  if (!shape) return "corner";
  Point anchor{0, 0};
  if (!AnchorAt(*shape, index, &anchor)) return "corner";
  return AnchorTypeAt(*shape, index);
}

bool DrawnEditor::SetAnchorType(int index,
                                const std::string& type,
                                std::string* error) {
  if (type != "corner" && type != "smooth" &&
      type != "symmetric") {
    if (error)
      *error = "锚点类型非法：" + type +
               "（须为 corner/smooth/symmetric）";
    SetMessage("锚点类型非法：" + type, true);
    return false;
  }
  Json* shape = SelectedShape(this);
  Point anchor{0, 0};
  if (!shape || !AnchorAt(*shape, index, &anchor)) {
    if (error) *error = "没有可设置类型的节点（先选中路径图层）";
    return false;
  }
  PushUndo("节点类型");
  const std::vector<Point> pts = ShapeAnchorPoints(*shape);
  EnsureAnchorTypes(shape, pts.size());
  shape->GetMut("anchorTypes")
      ->arr[static_cast<std::size_t>(index)] = Json::StrOf(type);
  if (type != "corner") {
    EnsureHandles(shape);
    const Point in = HandleAt(*shape, index, 0, anchor);
    const Point out = HandleAt(*shape, index, 1, anchor);
    const Point vin{in.x - anchor.x, in.y - anchor.y};
    const Point vout{out.x - anchor.x, out.y - anchor.y};
    const double len_in = DistPt(vin, {0, 0});
    const double len_out = DistPt(vout, {0, 0});
    Point off_in{0, 0}, off_out{0, 0};
    if (len_in < 1e-9 && len_out < 1e-9) {
      DefaultHandleOffsets(pts, shape->BoolOr("closed", false),
                           index, type == "symmetric", &off_in,
                           &off_out);
    } else {
      // Direction from the longer existing side; smooth keeps
      // each length, symmetric mirrors the longer length.
      Point u;
      if (len_out >= len_in)
        u = {vout.x / len_out, vout.y / len_out};
      else
        u = {-vin.x / len_in, -vin.y / len_in};
      double keep_in = len_in, keep_out = len_out;
      if (type == "symmetric")
        keep_in = keep_out = std::max(len_in, len_out);
      off_in = {-u.x * keep_in, -u.y * keep_in};
      off_out = {u.x * keep_out, u.y * keep_out};
    }
    WriteHandlePair(shape, index,
                    {anchor.x + off_in.x, anchor.y + off_in.y},
                    {anchor.x + off_out.x,
                     anchor.y + off_out.y});
  }
  dirty = true;
  SetMessage("节点 " + std::to_string(index) + " 类型已设为 " +
             type);
  return true;
}

bool DrawnEditor::SetAnchorHandle(int index, int which, double x,
                                  double y, std::string* error) {
  if (which != 0 && which != 1) {
    if (error)
      *error = "手柄下标非法：" + std::to_string(which) +
               "（0=入控，1=出控）";
    return false;
  }
  if (!FiniteXY(x, y)) {
    if (error) *error = "手柄坐标非法";
    return false;
  }
  Json* shape = SelectedShape(this);
  Point anchor{0, 0};
  if (!shape || !AnchorAt(*shape, index, &anchor)) {
    if (error) *error = "没有可设置手柄的节点（先选中路径图层）";
    return false;
  }
  PushUndo("调整节点手柄");
  EnsureHandles(shape);
  Point in = HandleAt(*shape, index, 0, anchor);
  Point out = HandleAt(*shape, index, 1, anchor);
  if (which == 0) in = {x, y}; else out = {x, y};
  const std::string type = AnchorTypeAt(*shape, index);
  if (type == "symmetric") {
    if (which == 0)
      out = {2 * anchor.x - x, 2 * anchor.y - y};
    else
      in = {2 * anchor.x - x, 2 * anchor.y - y};
  } else if (type == "smooth") {
    const Point v{x - anchor.x, y - anchor.y};
    const double len = DistPt(v, {0, 0});
    if (len > 1e-9) {
      Point& other = (which == 0) ? out : in;
      const double other_len = DistPt(other, anchor);
      other = {anchor.x - v.x / len * other_len,
               anchor.y - v.y / len * other_len};
    }
  }
  WriteHandlePair(shape, index, in, out);
  dirty = true;
  char buf[96];
  std::snprintf(buf, sizeof(buf), "节点 %d %s @ (%.0f,%.0f)",
                index, which == 0 ? "入控" : "出控", x, y);
  SetMessage(buf);
  return true;
}

bool DrawnEditor::NearestHandle(double x, double y,
                                double max_dist, int* index,
                                int* which) const {
  if (index) *index = -1;
  if (which) *which = -1;
  if (!FiniteXY(x, y) || !std::isfinite(max_dist) ||
      max_dist < 0)
    return false;
  const Json* shape = SelectedShapeConst(*this);
  if (!shape) return false;
  const Json* handles = shape->Get("handles");
  if (!handles || !handles->IsArr()) return false;
  int best_index = -1, best_which = -1;
  double best_d = max_dist;
  for (std::size_t i = 0; i < handles->arr.size(); ++i) {
    const Json& entry = handles->arr[i];
    if (!entry.IsArr()) continue;
    for (int w = 0; w < 2 && w < static_cast<int>(entry.arr.size());
         ++w) {
      double hx = 0, hy = 0;
      if (!PairOf(&entry.arr[static_cast<std::size_t>(w)], &hx,
                  &hy))
        continue;
      const double d = std::hypot(hx - x, hy - y);
      if (d <= max_dist && (best_index < 0 || d < best_d)) {
        best_d = d;
        best_index = static_cast<int>(i);
        best_which = w;
      }
    }
  }
  if (best_index < 0) return false;
  if (index) *index = best_index;
  if (which) *which = best_which;
  return true;
}

int DrawnEditor::BeginPenAnchor(double x, double y,
                                std::string* error) {
  if (!loaded) {
    if (error) *error = "尚未打开组件";
    return -1;
  }
  if (!FiniteXY(x, y)) {
    if (error) *error = "钢笔锚点坐标非法";
    return -1;
  }
  // One undo step for the whole press+drag: snapshot here,
  // DragPenHandle does not push again.  (AddAnchor itself
  // does not PushUndo.)
  PushUndo("钢笔锚点");
  if (!AddAnchor(x, y, error)) {
    undo_stack.pop_back();
    return -1;
  }
  Json* shape = SelectedShape(this);
  if (!shape) {
    if (error) *error = "钢笔锚点创建失败（无路径图层）";
    return -1;
  }
  const std::vector<Point> pts = ShapeAnchorPoints(*shape);
  if (pts.empty()) {
    if (error) *error = "钢笔锚点创建失败（无锚点）";
    return -1;
  }
  const int index = static_cast<int>(pts.size()) - 1;
  EnsureAnchorTypes(shape, pts.size());
  shape->GetMut("anchorTypes")
      ->arr[static_cast<std::size_t>(index)] =
      Json::StrOf("symmetric");
  EnsureHandles(shape);
  WriteHandlePair(shape, index, pts.back(), pts.back());
  dirty = true;
  char buf[96];
  std::snprintf(buf, sizeof(buf), "钢笔锚点 %d @ (%.0f,%.0f)",
                index, x, y);
  SetMessage(buf);
  return index;
}

bool DrawnEditor::DragPenHandle(int index, double x, double y,
                                std::string* error) {
  if (!FiniteXY(x, y)) {
    if (error) *error = "钢笔手柄坐标非法";
    return false;
  }
  Json* shape = SelectedShape(this);
  Point anchor{0, 0};
  if (!shape || !AnchorAt(*shape, index, &anchor)) {
    if (error) *error = "没有可拖动的钢笔锚点（先选中路径图层）";
    return false;
  }
  // No PushUndo: same undo step as BeginPenAnchor.
  const std::vector<Point> pts = ShapeAnchorPoints(*shape);
  EnsureAnchorTypes(shape, pts.size());
  shape->GetMut("anchorTypes")
      ->arr[static_cast<std::size_t>(index)] =
      Json::StrOf("symmetric");
  EnsureHandles(shape);
  WriteHandlePair(shape, index,
                  {2 * anchor.x - x, 2 * anchor.y - y}, {x, y});
  dirty = true;
  return true;
}

bool DrawnEditor::BooleanLayers(const std::string& op,
                                const std::string& other_id,
                                std::string* error) {
  const char* op_label = nullptr;
  if (op == "union") op_label = "并集";
  else if (op == "intersect") op_label = "交集";
  else if (op == "difference") op_label = "差集";
  else if (op == "xor") op_label = "异或";
  else {
    if (error)
      *error = "布尔运算非法：" + op +
               "（须为 union/intersect/difference/xor）";
    SetMessage("布尔运算非法：" + op, true);
    return false;
  }
  if (!loaded) {
    if (error) *error = "尚未打开组件";
    return false;
  }
  if (other_id == selected_layer) {
    if (error) *error = "布尔运算的两个图层不能相同：" + other_id;
    SetMessage("布尔运算的两个图层不能相同", true);
    return false;
  }
  const Json* layer_a = FindLayer(selected_layer);
  const Json* layer_b = FindLayer(other_id);
  if (!layer_a) {
    if (error) *error = "布尔运算未选中图层";
    return false;
  }
  if (!layer_b) {
    if (error) *error = "布尔运算图层不存在：" + other_id;
    SetMessage("布尔运算图层不存在：" + other_id, true);
    return false;
  }
  // Validate both operands before touching anything: closed
  // path layers only.  Polygons come from the shared flatten
  // (handles become straight segments in the result).
  auto operand = [&](const Json* layer, const std::string& id,
                     std::vector<Point>* poly) {
    const Json* shape = layer->Get("shape");
    const std::string type = shape ? shape->Text("type") : "";
    if (layer->Text("kind") == "text" || !shape ||
        (type != "path" && !type.empty())) {
      if (error)
        *error = "布尔运算只支持闭合 path 图层：" + id +
                 " 不是 path";
      return false;
    }
    if (!shape->BoolOr("closed", true)) {
      if (error)
        *error = "布尔运算只支持闭合 path 图层：" + id +
                 " 未闭合";
      return false;
    }
    return BoolCleanPolygon(LayerPolygon(*layer), id, poly,
                            error);
  };
  std::vector<Point> poly_a, poly_b;
  if (!operand(layer_a, selected_layer, &poly_a) ||
      !operand(layer_b, other_id, &poly_b)) {
    if (error) SetMessage(*error, true);
    return false;
  }
  std::vector<std::vector<Point>> outers, holes;
  if (!BoolBooleanContours(poly_a, poly_b, op, &outers, &holes,
                           error)) {
    if (error) SetMessage(*error, true);
    return false;
  }
  // Assign each hole to the smallest outer contour containing
  // it and bridge it into that contour's anchor sequence.
  std::vector<std::vector<Point>> sequences = outers;
  for (const std::vector<Point>& hole : holes) {
    int best = -1;
    double best_area = 0;
    for (std::size_t i = 0; i < outers.size(); ++i) {
      if (BoolPointInPolygon(hole.front(), outers[i]) ==
          BoolPip::Out)
        continue;
      const double area = BoolSignedArea(outers[i]);
      if (best < 0 || area < best_area) {
        best = static_cast<int>(i);
        best_area = area;
      }
    }
    if (best < 0) {
      if (error)
        *error = "布尔运算孔洞无所属外轮廓（轮廓退化），"
                 "未改动图层";
      SetMessage(*error, true);
      return false;
    }
    if (!BoolBridgeHole(&sequences[static_cast<std::size_t>(best)],
                        outers[static_cast<std::size_t>(best)],
                        hole, holes, outers, error)) {
      if (error) SetMessage(*error, true);
      return false;
    }
  }

  // Build result layers from the selected layer's paint.
  std::vector<Json> results;
  for (const std::vector<Point>& seq : sequences) {
    std::vector<Json> anchors;
    std::vector<Json> anchor_types;
    for (Point p : seq) {
      anchors.push_back(PointJson(p.x, p.y));
      anchor_types.push_back(Json::StrOf("corner"));
    }
    Json fresh = Json::ObjOf({
        {"id", Json::StrOf("bool")},
        {"kind", Json::StrOf("path")},
        {"shape",
         Json::ObjOf({
             {"anchorTypes",
              Json::ArrOf(std::move(anchor_types))},
             {"anchors", Json::ArrOf(std::move(anchors))},
             {"closed", Json::BoolOf(true)},
             {"type", Json::StrOf("path")},
         })},
    });
    if (const Json* fill = layer_a->Get("fill"))
      fresh.Set("fill", *fill);
    if (const Json* stroke = layer_a->Get("stroke"))
      fresh.Set("stroke", *stroke);
    if (const Json* opacity = layer_a->Get("opacity"))
      fresh.Set("opacity", *opacity);
    else
      fresh.Set("opacity", Json::NumOf(1));
    results.push_back(std::move(fresh));
  }

  // Everything validated: snapshot, drop the two operands,
  // insert results at the selected layer's stacking position
  // with uniquified "bool" ids.
  PushUndo("布尔运算");
  Json* layers = EnsureLayers(&component);
  std::size_t insert_at = layers->arr.size();
  for (std::size_t i = 0; i < layers->arr.size(); ++i)
    if (layers->arr[i].Text("id") == selected_layer) {
      insert_at = i;
      break;
    }
  const std::string sel_id = selected_layer;
  layers->arr.erase(
      std::remove_if(layers->arr.begin(), layers->arr.end(),
                     [&](const Json& layer) {
                       return layer.Text("id") == sel_id ||
                              layer.Text("id") == other_id;
                     }),
      layers->arr.end());
  if (insert_at > layers->arr.size())
    insert_at = layers->arr.size();
  std::string first_id;
  for (Json& fresh : results) {
    const std::string id = UniqueLayerId(component, "bool");
    fresh.Set("id", Json::StrOf(id));
    if (first_id.empty()) first_id = id;
    layers->arr.insert(layers->arr.begin() +
                           static_cast<long>(insert_at),
                       std::move(fresh));
    ++insert_at;
  }
  selected_layer = first_id;
  dirty = true;
  if (results.empty())
    SetMessage(std::string("布尔") + op_label +
               "结果为空，已删除两图层");
  else
    SetMessage(std::string("布尔") + op_label + "完成：生成 " +
               std::to_string(results.size()) + " 个图层");
  return true;
}

bool DrawnEditor::SelectedIsFilled() const {
  const Json* layer = FindLayer(selected_layer);
  return layer && layer->Get("fill") != nullptr;
}

bool DrawnEditor::ToggleFillStroke(std::string* error) {
  Json* layer = FindLayerMut(selected_layer);
  if (!layer || layer->Text("kind") == "text") {
    if (error) *error = "请先选中路径图层";
    return false;
  }
  PushUndo("填充/描边切换");
  if (layer->Get("fill")) {
    layer->obj.erase(
        std::remove_if(layer->obj.begin(), layer->obj.end(),
                       [](const auto& e) {
                         return e.first == "fill";
                       }),
        layer->obj.end());
    if (!layer->Get("stroke"))
      layer->Set("stroke",
                 Json::ObjOf({{"token", Json::StrOf("outline")},
                              {"width", Json::NumOf(2)}}));
    SetMessage("已切换为描边（无填充）");
  } else {
    layer->Set("fill",
               Json::ObjOf({{"token", Json::StrOf("primary")}}));
    SetMessage("已切换为填充");
  }
  dirty = true;
  return true;
}

// ------------------------------------------------- C4 style editing
Hsv RgbToHsv(int r, int g, int b) {
  const double rf = std::clamp(r, 0, 255) / 255.0;
  const double gf = std::clamp(g, 0, 255) / 255.0;
  const double bf = std::clamp(b, 0, 255) / 255.0;
  const double mx = std::max({rf, gf, bf});
  const double mn = std::min({rf, gf, bf});
  Hsv out;
  out.v = mx;
  out.s = mx <= 0.0 ? 0.0 : (mx - mn) / mx;
  if (mx == mn) {
    out.h = 0.0;
  } else if (mx == rf) {
    out.h = 60.0 * std::fmod((gf - bf) / (mx - mn), 6.0);
  } else if (mx == gf) {
    out.h = 60.0 * ((bf - rf) / (mx - mn) + 2.0);
  } else {
    out.h = 60.0 * ((rf - gf) / (mx - mn) + 4.0);
  }
  if (out.h < 0.0) out.h += 360.0;
  return out;
}

long long HsvToArgb(double h, double s, double v, double alpha) {
  h = std::fmod(std::fmod(h, 360.0) + 360.0, 360.0);
  s = std::clamp(s, 0.0, 1.0);
  v = std::clamp(v, 0.0, 1.0);
  const double c = v * s;
  const double x = c * (1.0 - std::fabs(std::fmod(h / 60.0, 2.0) - 1.0));
  const double m = v - c;
  double rf = 0, gf = 0, bf = 0;
  if (h < 60) { rf = c; gf = x; }
  else if (h < 120) { rf = x; gf = c; }
  else if (h < 180) { gf = c; bf = x; }
  else if (h < 240) { gf = x; bf = c; }
  else if (h < 300) { rf = x; bf = c; }
  else { rf = c; bf = x; }
  auto chan = [&](double f) {
    return static_cast<long long>(
        std::clamp(std::round((f + m) * 255.0), 0.0, 255.0));
  };
  const long long a = static_cast<long long>(
      std::clamp(std::round(alpha * 255.0), 0.0, 255.0));
  const long long argb =
      (a << 24) | (chan(rf) << 16) | (chan(gf) << 8) | chan(bf);
  return argb >= 0x80000000LL ? argb - 0x100000000LL : argb;
}

std::string ArgbToHex(long long argb) {
  const unsigned u = static_cast<unsigned>(argb) & 0xFFFFFFFFu;
  char buf[16];
  std::snprintf(buf, sizeof(buf), "#%02X%02X%02X%02X",
                (u >> 16) & 0xFFu, (u >> 8) & 0xFFu, u & 0xFFu,
                (u >> 24) & 0xFFu);
  return buf;
}

bool ParseHexColor(const std::string& text, long long* argb) {
  std::string t = text;
  const std::size_t first = t.find_first_not_of(" \t");
  const std::size_t last = t.find_last_not_of(" \t");
  if (first == std::string::npos) return false;
  t = t.substr(first, last - first + 1);
  if (!t.empty() && t[0] != '#') t = "#" + t;
  return ParseColor(t, argb);
}

namespace {

bool StyleTargetOk(const std::string& target, std::string* error) {
  if (target == "fill" || target == "stroke") return true;
  if (error) *error = "bad-paint-target: 目标须为 fill/stroke：" + target;
  return false;
}

Json* StyleLayerMut(DrawnEditor* ed, const std::string& id,
                    std::string* error) {
  Json* layer = ed->FindLayerMut(id);
  if (!layer) {
    if (error) *error = "图层不存在：" + id;
    return nullptr;
  }
  if (layer->BoolOr("locked", false)) {
    if (error) *error = "图层已锁定：" + id;
    return nullptr;
  }
  return layer;
}

// Replace a paint keeping stroke width/style (drawlib口径).
void SetPaintPreservingStroke(Json* layer, const std::string& target,
                              Json paint) {
  if (target == "stroke") {
    if (const Json* base = layer->Get("stroke");
        base && base->IsObj())
      for (const char* keep : {"width", "dash", "cap", "join", "align"})
        if (!paint.Get(keep) && base->Get(keep))
          paint.Set(keep, *base->Get(keep));
    if (!paint.Get("width")) paint.Set("width", Json::NumOf(2));
  }
  layer->Set(target, std::move(paint));
}

Json* GradientMut(Json* layer, const std::string& target) {
  Json* paint = layer->GetMut(target.c_str());
  if (!paint || !paint->IsObj()) return nullptr;
  Json* gradient = paint->GetMut("gradient");
  return gradient && gradient->IsObj() ? gradient : nullptr;
}

bool GradientStopsMut(Json* layer, const std::string& target,
                      Json** stops, std::string* error) {
  Json* gradient = GradientMut(layer, target);
  Json* arr = gradient ? gradient->GetMut("stops") : nullptr;
  if (!arr || !arr->IsArr()) {
    if (error) *error = "当前不是渐变（先转渐变）";
    return false;
  }
  *stops = arr;
  return true;
}

}  // namespace

Json DrawnEditor::LayerPaint(const std::string& id,
                             const std::string& target) const {
  const Json* layer = FindLayer(id);
  if (!layer) return Json();
  const Json* paint = layer->Get(target.c_str());
  return paint ? *paint : Json();
}

bool DrawnEditor::SetLayerPaintColor(const std::string& id,
                                     const std::string& target,
                                     long long argb,
                                     std::string* error) {
  if (!StyleTargetOk(target, error)) return false;
  Json* layer = StyleLayerMut(this, id, error);
  if (!layer) return false;
  if (layer->Get("brush") && target == "stroke") {
    if (error) *error = "画笔笔画无描边（墨色在填充）";
    return false;
  }
  PushUndo("样式修改·颜色");
  SetPaintPreservingStroke(
      layer, target,
      Json::ObjOf({{"color", Json::StrOf(ArgbToHex(argb))}}));
  dirty = true;
  RecordRecentColor(argb);
  return true;
}

bool DrawnEditor::SetLayerPaintToken(const std::string& id,
                                     const std::string& target,
                                     const std::string& token,
                                     std::string* error) {
  if (!StyleTargetOk(target, error)) return false;
  if (token.empty()) {
    if (error) *error = "bad-paint-token: 令牌名为空";
    return false;
  }
  Json* layer = StyleLayerMut(this, id, error);
  if (!layer) return false;
  PushUndo("样式修改·令牌色");
  SetPaintPreservingStroke(
      layer, target,
      Json::ObjOf({{"token", Json::StrOf(token)}}));
  dirty = true;
  return true;
}

bool DrawnEditor::ClearLayerPaint(const std::string& id,
                                  const std::string& target,
                                  std::string* error) {
  if (!StyleTargetOk(target, error)) return false;
  Json* layer = StyleLayerMut(this, id, error);
  if (!layer) return false;
  const std::string other = target == "fill" ? "stroke" : "fill";
  if (!layer->Get(other.c_str())) {
    if (error) *error = "填充与描边至少保留其一";
    return false;
  }
  PushUndo("清除填充/描边");
  Json kept = Json::ObjOf({});
  for (const auto& [key, value] : layer->obj)
    if (key != target) kept.Set(key, value);
  *layer = std::move(kept);
  dirty = true;
  return true;
}

bool DrawnEditor::SetStrokeWidth(const std::string& id, double width,
                                 std::string* error) {
  if (!(width > 0.0 && width <= 200.0)) {
    if (error) *error = "bad-stroke-width: 描边宽须在 (0,200]";
    return false;
  }
  Json* layer = StyleLayerMut(this, id, error);
  if (!layer) return false;
  PushUndo("描边宽度");
  Json* stroke = layer->GetMut("stroke");
  if (!stroke || !stroke->IsObj()) {
    layer->Set("stroke",
               Json::ObjOf({{"token", Json::StrOf("outline")},
                            {"width", Json::NumOf(Round3(width))}}));
  } else {
    stroke->Set("width", Json::NumOf(Round3(width)));
  }
  dirty = true;
  return true;
}

bool DrawnEditor::SetStrokeStyle(const std::string& id,
                                 double dash_on, double dash_off,
                                 double dash_offset,
                                 const std::string& cap,
                                 const std::string& join,
                                 const std::string& align,
                                 std::string* error) {
  if (dash_on > 0.0 && dash_off < 0.0) {
    if (error) *error = "bad-stroke-dash: 虚线间隙须 >= 0";
    return false;
  }
  if (cap != "butt" && cap != "round" && cap != "square") {
    if (error) *error = "bad-stroke-cap: " + cap;
    return false;
  }
  if (join != "miter" && join != "round" && join != "bevel") {
    if (error) *error = "bad-stroke-join: " + join;
    return false;
  }
  if (align != "center" && align != "inside" && align != "outside") {
    if (error) *error = "bad-stroke-align: " + align;
    return false;
  }
  Json* layer = StyleLayerMut(this, id, error);
  if (!layer) return false;
  PushUndo("描边样式");
  Json* stroke = layer->GetMut("stroke");
  if (!stroke || !stroke->IsObj()) {
    layer->Set("stroke",
               Json::ObjOf({{"token", Json::StrOf("outline")},
                            {"width", Json::NumOf(2)}}));
    stroke = layer->GetMut("stroke");
  }
  // Rebuild without style keys, then add non-defaults.
  Json kept = Json::ObjOf({});
  for (const auto& [key, value] : stroke->obj)
    if (key != "dash" && key != "cap" && key != "join" &&
        key != "align")
      kept.Set(key, value);
  if (dash_on > 0.0)
    kept.Set("dash", Json::ObjOf({
                         {"on", Json::NumOf(Round3(dash_on))},
                         {"off", Json::NumOf(Round3(dash_off))},
                         {"offset",
                          Json::NumOf(Round3(dash_offset))},
                     }));
  if (cap != "butt") kept.Set("cap", Json::StrOf(cap));
  if (join != "miter") kept.Set("join", Json::StrOf(join));
  if (align != "center") kept.Set("align", Json::StrOf(align));
  *stroke = std::move(kept);
  dirty = true;
  return true;
}

bool DrawnEditor::EnsureGradient(const std::string& id,
                                 const std::string& target,
                                 bool radial, std::string* error) {
  if (!StyleTargetOk(target, error)) return false;
  Json* layer = StyleLayerMut(this, id, error);
  if (!layer) return false;
  if (layer->Get("brush")) {
    if (error) *error = "画笔笔画墨色不支持渐变";
    return false;
  }
  PushUndo("渐变填充");
  Json* paint = layer->GetMut(target.c_str());
  Json stops;
  if (paint && paint->IsObj()) {
    if (const Json* gradient = paint->Get("gradient");
        gradient && gradient->IsObj() && gradient->Get("stops")) {
      stops = *gradient->Get("stops");  // keep stops, switch kind
    }
  }
  if (!stops.IsArr() || stops.arr.size() < 2) {
    // Seed from the current solid colour (token stays token).
    Json seed = Json::ObjOf({{"token", Json::StrOf("primary")}});
    if (paint && paint->IsObj()) {
      if (paint->Get("token"))
        seed = Json::ObjOf(
            {{"token", Json::StrOf(paint->Text("token"))}});
      else if (paint->Get("color"))
        seed = Json::ObjOf(
            {{"color", Json::StrOf(paint->Text("color"))}});
      else if (const Json* backdrop = paint->Get("backdrop");
               backdrop && backdrop->IsObj()) {
        if (backdrop->Get("token"))
          seed = Json::ObjOf(
              {{"token", Json::StrOf(backdrop->Text("token"))}});
        else if (backdrop->Get("color"))
          seed = Json::ObjOf(
              {{"color", Json::StrOf(backdrop->Text("color"))}});
      }
    }
    Json first = seed;
    first.Set("at", Json::NumOf(0));
    Json last = seed;
    last.Set("at", Json::NumOf(1));
    stops = Json::ArrOf({std::move(first), std::move(last)});
  }
  Json gradient = Json::ObjOf({});
  if (radial) {
    gradient.Set("type", Json::StrOf("radial"));
    gradient.Set("center", Json::ArrOf({Json::NumOf(0.5),
                                        Json::NumOf(0.5)}));
    gradient.Set("radius", Json::NumOf(0.5));
  } else {
    gradient.Set("type", Json::StrOf("linear"));
    gradient.Set("angle", Json::NumOf(0));
  }
  gradient.Set("stops", std::move(stops));
  SetPaintPreservingStroke(
      layer, target,
      Json::ObjOf({{"gradient", std::move(gradient)}}));
  dirty = true;
  return true;
}

bool DrawnEditor::AddGradientStop(const std::string& id,
                                  const std::string& target,
                                  double at, long long argb,
                                  std::string* error, int* index) {
  if (!StyleTargetOk(target, error)) return false;
  if (!(at >= 0.0 && at <= 1.0)) {
    if (error) *error = "bad-gradient-stop-at: at 须在 0..1";
    return false;
  }
  Json* layer = StyleLayerMut(this, id, error);
  if (!layer) return false;
  Json* stops = nullptr;
  if (!GradientStopsMut(layer, target, &stops, error)) return false;
  if (stops->arr.size() >= 8) {
    if (error) *error = "gradient-stops-too-many: 停靠至多 8 个";
    return false;
  }
  PushUndo("添加渐变色标");
  Json stop = Json::ObjOf(
      {{"at", Json::NumOf(Round3(at))},
       {"color", Json::StrOf(ArgbToHex(argb))}});
  std::size_t pos = 0;
  while (pos < stops->arr.size() &&
         stops->arr[pos].Num("at") <= at)
    ++pos;
  stops->arr.insert(stops->arr.begin() +
                        static_cast<long>(pos),
                    std::move(stop));
  if (index) *index = static_cast<int>(pos);
  dirty = true;
  RecordRecentColor(argb);
  return true;
}

bool DrawnEditor::MoveGradientStop(const std::string& id,
                                   const std::string& target,
                                   int index, double at,
                                   std::string* error) {
  if (!StyleTargetOk(target, error)) return false;
  Json* layer = StyleLayerMut(this, id, error);
  if (!layer) return false;
  Json* stops = nullptr;
  if (!GradientStopsMut(layer, target, &stops, error)) return false;
  if (index < 0 || index >= static_cast<int>(stops->arr.size())) {
    if (error) *error = "停靠索引越界";
    return false;
  }
  // Clamp between neighbours so stops stay ascending.
  const double lo = index > 0 ? stops->arr[index - 1].Num("at") : 0.0;
  const double hi = index + 1 < static_cast<int>(stops->arr.size())
                        ? stops->arr[index + 1].Num("at")
                        : 1.0;
  PushUndo("移动渐变色标");
  stops->arr[index].Set(
      "at", Json::NumOf(Round3(std::clamp(at, lo, hi))));
  dirty = true;
  return true;
}

bool DrawnEditor::SetGradientStopColor(const std::string& id,
                                       const std::string& target,
                                       int index, long long argb,
                                       std::string* error) {
  if (!StyleTargetOk(target, error)) return false;
  Json* layer = StyleLayerMut(this, id, error);
  if (!layer) return false;
  Json* stops = nullptr;
  if (!GradientStopsMut(layer, target, &stops, error)) return false;
  if (index < 0 || index >= static_cast<int>(stops->arr.size())) {
    if (error) *error = "停靠索引越界";
    return false;
  }
  PushUndo("渐变色标颜色");
  Json& stop = stops->arr[index];
  Json kept = Json::ObjOf(
      {{"at", Json::NumOf(Round3(stop.Num("at")))},
       {"color", Json::StrOf(ArgbToHex(argb))}});
  stop = std::move(kept);
  dirty = true;
  RecordRecentColor(argb);
  return true;
}

bool DrawnEditor::SetGradientStopToken(const std::string& id,
                                       const std::string& target,
                                       int index,
                                       const std::string& token,
                                       std::string* error) {
  if (!StyleTargetOk(target, error)) return false;
  if (token.empty()) {
    if (error) *error = "bad-gradient-stop-token: 令牌名为空";
    return false;
  }
  Json* layer = StyleLayerMut(this, id, error);
  if (!layer) return false;
  Json* stops = nullptr;
  if (!GradientStopsMut(layer, target, &stops, error)) return false;
  if (index < 0 || index >= static_cast<int>(stops->arr.size())) {
    if (error) *error = "停靠索引越界";
    return false;
  }
  PushUndo("渐变色标令牌");
  Json& stop = stops->arr[index];
  stop = Json::ObjOf(
      {{"at", Json::NumOf(Round3(stop.Num("at")))},
       {"token", Json::StrOf(token)}});
  dirty = true;
  return true;
}

bool DrawnEditor::RemoveGradientStop(const std::string& id,
                                     const std::string& target,
                                     int index, std::string* error) {
  if (!StyleTargetOk(target, error)) return false;
  Json* layer = StyleLayerMut(this, id, error);
  if (!layer) return false;
  Json* stops = nullptr;
  if (!GradientStopsMut(layer, target, &stops, error)) return false;
  if (index < 0 || index >= static_cast<int>(stops->arr.size())) {
    if (error) *error = "停靠索引越界";
    return false;
  }
  if (stops->arr.size() <= 2) {
    if (error) *error = "bad-gradient-stops: 停靠至少 2 个";
    return false;
  }
  PushUndo("删除渐变色标");
  stops->arr.erase(stops->arr.begin() + index);
  dirty = true;
  return true;
}

bool DrawnEditor::SetGradientAngle(const std::string& id,
                                   const std::string& target,
                                   double angle, std::string* error) {
  if (!StyleTargetOk(target, error)) return false;
  Json* layer = StyleLayerMut(this, id, error);
  if (!layer) return false;
  Json* gradient = GradientMut(layer, target);
  if (!gradient) {
    if (error) *error = "当前不是渐变（先转渐变）";
    return false;
  }
  PushUndo("渐变角度");
  gradient->Set("type", Json::StrOf("linear"));
  gradient->Set("angle", Json::NumOf(Round3(angle)));
  dirty = true;
  return true;
}

bool DrawnEditor::SetGradientRadial(const std::string& id,
                                    const std::string& target,
                                    double center_x, double center_y,
                                    double radius,
                                    std::string* error) {
  if (!StyleTargetOk(target, error)) return false;
  if (!(center_x >= 0.0 && center_x <= 1.0 && center_y >= 0.0 &&
        center_y <= 1.0)) {
    if (error) *error = "bad-gradient-center: 中心须在 0..1";
    return false;
  }
  if (!(radius > 0.0 && radius <= 4.0)) {
    if (error) *error = "bad-gradient-radius: 半径比须在 (0,4]";
    return false;
  }
  Json* layer = StyleLayerMut(this, id, error);
  if (!layer) return false;
  Json* gradient = GradientMut(layer, target);
  if (!gradient) {
    if (error) *error = "当前不是渐变（先转渐变）";
    return false;
  }
  PushUndo("渐变中心/半径");
  gradient->Set("type", Json::StrOf("radial"));
  gradient->Set("center",
                Json::ArrOf({Json::NumOf(Round3(center_x)),
                             Json::NumOf(Round3(center_y))}));
  gradient->Set("radius", Json::NumOf(Round3(radius)));
  dirty = true;
  return true;
}

namespace {
std::vector<long long> LibraryColors(const Json& library,
                                     const char* field) {
  std::vector<long long> out;
  if (const Json* colors = library.Get(field);
      colors && colors->IsArr())
    for (const Json& entry : colors->arr) {
      long long argb = 0;
      if (entry.kind == Json::Kind::Str &&
          ParseColor(entry.str, &argb))
        out.push_back(argb);
    }
  return out;
}
}  // namespace

std::vector<long long> DrawnEditor::PaletteColors() const {
  return LibraryColors(library, "palette");
}

std::vector<long long> DrawnEditor::RecentColors() const {
  return LibraryColors(library, "recentColors");
}

bool DrawnEditor::AddPaletteColor(long long argb,
                                  std::string* error) {
  if (!library.IsObj()) {
    if (error) *error = "尚未打开库，色板无处保存";
    return false;
  }
  Json* palette = library.GetMut("palette");
  if (!palette || !palette->IsArr()) {
    library.Set("palette", Json::ArrOf({}));
    palette = library.GetMut("palette");
  }
  const std::string hex = ArgbToHex(argb);
  for (const Json& entry : palette->arr)
    if (entry.str == hex) return true;  // already saved
  palette->arr.push_back(Json::StrOf(hex));
  library_dirty = true;
  dirty = true;
  return true;
}

bool DrawnEditor::RemovePaletteColor(int index, std::string* error) {
  Json* palette = library.GetMut("palette");
  if (!palette || !palette->IsArr() || index < 0 ||
      index >= static_cast<int>(palette->arr.size())) {
    if (error) *error = "色板索引越界";
    return false;
  }
  palette->arr.erase(palette->arr.begin() + index);
  library_dirty = true;
  dirty = true;
  return true;
}

void DrawnEditor::RecordRecentColor(long long argb) {
  if (!library.IsObj()) return;
  Json* recent = library.GetMut("recentColors");
  if (!recent || !recent->IsArr()) {
    library.Set("recentColors", Json::ArrOf({}));
    recent = library.GetMut("recentColors");
  }
  const std::string hex = ArgbToHex(argb);
  recent->arr.erase(
      std::remove_if(recent->arr.begin(), recent->arr.end(),
                     [&](const Json& e) { return e.str == hex; }),
      recent->arr.end());
  recent->arr.insert(recent->arr.begin(), Json::StrOf(hex));
  if (recent->arr.size() > 24) recent->arr.resize(24);
  library_dirty = true;
}

std::vector<std::string> DrawnEditor::TokenNames() const {
  std::vector<std::string> out;
  for (const auto& [name, argb] : ResolveTokens(CurrentScene(), dark))
    out.push_back(name);
  return out;
}

long long DrawnEditor::TokenColor(const std::string& name) const {
  const auto tokens = ResolveTokens(CurrentScene(), dark);
  const auto it = tokens.find(name);
  return it == tokens.end() ? 0 : it->second;
}

void DrawnEditor::SetInkColor(long long argb) {
  ink_argb = argb;
  ink_set = true;
  RecordRecentColor(argb);
}

namespace {

bool PointInPolygon(const std::vector<Point>& pts, double x,
                    double y) {
  bool inside = false;
  for (std::size_t i = 0, j = pts.size() - 1; i < pts.size();
       j = i++) {
    const Point a = pts[i];
    const Point b = pts[j];
    if ((a.y > y) != (b.y > y) &&
        x < (b.x - a.x) * (y - a.y) / (b.y - a.y) + a.x)
      inside = !inside;
  }
  return inside;
}

long long LerpArgb(long long a, long long b, double t) {
  auto chan = [&](int shift) {
    const double va =
        static_cast<double>((static_cast<unsigned>(a) >> shift) & 0xFFu);
    const double vb =
        static_cast<double>((static_cast<unsigned>(b) >> shift) & 0xFFu);
    return static_cast<long long>(std::round(va + (vb - va) * t));
  };
  const long long argb = (chan(24) << 24) | (chan(16) << 16) |
                         (chan(8) << 8) | chan(0);
  return argb >= 0x80000000LL ? argb - 0x100000000LL : argb;
}

long long GradientColorAt(const DrawCmd& cmd, double x, double y) {
  if (cmd.stops.empty()) return cmd.argb;
  double t = 0.0;
  if (cmd.gradient_radial) {
    if (cmd.gradient_radius > 0.001)
      t = std::hypot(x - cmd.gradient_center.x,
                     y - cmd.gradient_center.y) /
          cmd.gradient_radius;
  } else {
    const double rad = cmd.gradient_angle * 3.14159265358979 / 180.0;
    const double ax = std::cos(rad), ay = std::sin(rad);
    double lo = 1e18, hi = -1e18;
    for (const Point pt : cmd.points) {
      const double proj = pt.x * ax + pt.y * ay;
      lo = std::min(lo, proj);
      hi = std::max(hi, proj);
    }
    if (hi - lo > 0.001) t = (x * ax + y * ay - lo) / (hi - lo);
  }
  if (t <= cmd.stops.front().at) return cmd.stops.front().argb;
  if (t >= cmd.stops.back().at) return cmd.stops.back().argb;
  for (std::size_t i = 1; i < cmd.stops.size(); ++i)
    if (t <= cmd.stops[i].at) {
      const double span = cmd.stops[i].at - cmd.stops[i - 1].at;
      const double ratio =
          span > 0 ? (t - cmd.stops[i - 1].at) / span : 0.0;
      return LerpArgb(cmd.stops[i - 1].argb, cmd.stops[i].argb,
                      ratio);
    }
  return cmd.stops.back().argb;
}

}  // namespace

bool DrawnEditor::SampleColorAt(double x, double y,
                                long long* argb) const {
  if (!loaded) return false;
  // Composite evaluated commands src-over in draw order.
  double dr = 0, dg = 0, db = 0, da = 0;
  auto composite = [&](long long src) {
    const unsigned u = static_cast<unsigned>(src);
    const double sa = ((u >> 24) & 0xFFu) / 255.0;
    if (sa <= 0.0) return;
    const double sr = ((u >> 16) & 0xFFu) / 255.0;
    const double sg = ((u >> 8) & 0xFFu) / 255.0;
    const double sb = (u & 0xFFu) / 255.0;
    const double out_a = sa + da * (1.0 - sa);
    if (out_a <= 0.0) return;
    dr = (sr * sa + dr * da * (1.0 - sa)) / out_a;
    dg = (sg * sa + dg * da * (1.0 - sa)) / out_a;
    db = (sb * sa + db * da * (1.0 - sa)) / out_a;
    da = out_a;
  };
  for (const DrawCmd& cmd : Evaluate(CurrentScene(), Options())) {
    switch (cmd.kind) {
      case DrawCmd::Kind::Fill:
      case DrawCmd::Kind::Shadow:
      case DrawCmd::Kind::BackdropBlur:
      case DrawCmd::Kind::BrushStamp:
        if (cmd.points.size() >= 3 &&
            PointInPolygon(cmd.points, x, y))
          composite(cmd.argb);
        break;
      case DrawCmd::Kind::Gradient:
        if (cmd.points.size() >= 3 &&
            PointInPolygon(cmd.points, x, y))
          composite(GradientColorAt(cmd, x, y));
        break;
      case DrawCmd::Kind::Stroke: {
        if (cmd.points.size() < 2) break;
        double best = 1e18;
        double best_arc = 0.0;
        double arc = 0.0;
        const std::size_t n = cmd.points.size();
        for (std::size_t i = 0; i < n; ++i) {
          const Point a = cmd.points[i];
          const Point b = cmd.points[(i + 1) % n];
          const double dx = b.x - a.x, dy = b.y - a.y;
          const double len2 = dx * dx + dy * dy;
          const double len = std::sqrt(len2);
          double t = 0.0;
          if (len2 > 0)
            t = std::clamp(((x - a.x) * dx + (y - a.y) * dy) / len2,
                           0.0, 1.0);
          const double dist =
              std::hypot(x - (a.x + dx * t), y - (a.y + dy * t));
          if (dist < best) {
            best = dist;
            best_arc = arc + len * t;
          }
          arc += len;
        }
        const bool inside = PointInPolygon(cmd.points, x, y);
        bool hit = false;
        if (cmd.stroke_align == "inside")
          hit = inside && best <= cmd.stroke_width;
        else if (cmd.stroke_align == "outside")
          hit = !inside && best <= cmd.stroke_width;
        else
          hit = best <= cmd.stroke_width / 2.0;
        if (hit && cmd.dash_on > 0 && cmd.dash_off > 0) {
          const double cycle = cmd.dash_on + cmd.dash_off;
          double phase = std::fmod(best_arc + cmd.dash_offset, cycle);
          if (phase < 0) phase += cycle;
          hit = phase < cmd.dash_on;
        }
        if (hit)
          composite(cmd.stops.empty() ? cmd.argb
                                      : GradientColorAt(cmd, x, y));
        break;
      }
      case DrawCmd::Kind::Text:
        if (x >= cmd.rect.x && x <= cmd.rect.x + cmd.rect.w &&
            y >= cmd.rect.y && y <= cmd.rect.y + cmd.rect.h)
          composite(cmd.argb);
        break;
      default:
        break;
    }
  }
  if (da <= 0.0) return false;
  auto chan = [](double f) {
    return static_cast<long long>(
        std::clamp(std::round(f * 255.0), 0.0, 255.0));
  };
  const long long out =
      (chan(da) << 24) | (chan(dr) << 16) | (chan(dg) << 8) | chan(db);
  *argb = out >= 0x80000000LL ? out - 0x100000000LL : out;
  return true;
}

bool DrawnEditor::ApplySampledColor(double x, double y,
                                    const std::string& target,
                                    std::string* error) {
  long long argb = 0;
  if (!SampleColorAt(x, y, &argb)) {
    if (error) *error = "此处无颜色可取";
    return false;
  }
  if (target == "ink") {
    SetInkColor(argb);
    SetMessage("取色墨色 " + ArgbToHex(argb));
    return true;
  }
  if (selected_layer.empty()) {
    if (error) *error = "先选中图层再取色应用";
    return false;
  }
  if (!SetLayerPaintColor(selected_layer, target, argb, error))
    return false;
  SetMessage("取色 " + ArgbToHex(argb) + " 已应用到" +
             (target == "fill" ? "填充" : "描边"));
  return true;
}

bool DrawnEditor::AddRoundRect(double cx, double cy,
                               std::string* error) {
  if (!loaded) {
    if (error) *error = "尚未打开组件";
    return false;
  }
  PushUndo("新建圆角矩形");
  const std::string id = UniqueLayerId(component, "roundRect");
  Json fresh = Json::ObjOf({
      {"fill", ink_set ? Json::ObjOf({{"color", Json::StrOf(
                                                  ArgbToHex(ink_argb))}})
                       : Json::ObjOf(
                             {{"token", Json::StrOf("primary")}})},
      {"id", Json::StrOf(id)},
      {"kind", Json::StrOf("path")},
      {"opacity", Json::NumOf(1)},
      {"shape",
       Json::ObjOf({
           {"radius", Json::NumOf(12)},
           {"rect", Json::ArrOf({Json::NumOf(Round3(cx - 40)),
                                  Json::NumOf(Round3(cy - 18)),
                                  Json::NumOf(80),
                                  Json::NumOf(36)})},
           {"type", Json::StrOf("roundRect")},
       })},
  });
  EnsureLayers(&component)->arr.push_back(std::move(fresh));
  selected_layer = id;
  dirty = true;
  SetMessage("已添加圆角矩形图层 " + id);
  return true;
}

bool DrawnEditor::AddTextLayer(double cx, double cy,
                               std::string* error) {
  if (!loaded) {
    if (error) *error = "尚未打开组件";
    return false;
  }
  PushUndo("新建文字图层");
  const std::string id = UniqueLayerId(component, "text");
  Json fresh = Json::ObjOf({
      {"align", Json::StrOf("center")},
      {"fill", ink_set ? Json::ObjOf({{"color", Json::StrOf(
                                                  ArgbToHex(ink_argb))}})
                       : Json::ObjOf(
                             {{"token", Json::StrOf("onSurface")}})},
      {"fontSize", Json::NumOf(16)},
      {"id", Json::StrOf(id)},
      {"kind", Json::StrOf("text")},
      {"maxLines", Json::NumOf(1)},
      {"name", Json::StrOf("文字")},
      {"opacity", Json::NumOf(1)},
      {"rect", Json::ArrOf({Json::NumOf(Round3(cx - 50)),
                            Json::NumOf(Round3(cy - 12)),
                            Json::NumOf(100), Json::NumOf(24)})},
      {"text", Json::StrOf("文字")},
  });
  EnsureLayers(&component)->arr.push_back(std::move(fresh));
  selected_layer = id;
  dirty = true;
  SetMessage("已新建文字图层 " + id);
  return true;
}

bool DrawnEditor::SetSelectedTextDefault(const std::string& text,
                                         std::string* error) {
  Json* layer = FindLayerMut(selected_layer);
  if (!layer || layer->Text("kind") != "text") {
    if (error) *error = "请先选中文字图层";
    SetMessage("请先选中文字图层", true);
    return false;
  }
  layer->Set("text", Json::StrOf(text));
  const std::string bind = layer->Text("bind");
  if (!bind.empty()) {
    if (Json* props = component.GetMut("properties");
        props && props->IsArr()) {
      for (Json& prop : props->arr)
        if (prop.Text("id") == bind)
          prop.Set("default", Json::StrOf(text));
    }
  }
  dirty = true;
  SetMessage("槽位默认文本已改为「" + text + "」");
  return true;
}

bool DrawnEditor::ToggleHitFollow(std::string* error) {
  if (!loaded) {
    if (error) *error = "尚未打开组件";
    return false;
  }
  Json* areas = component.GetMut("hitAreas");
  if (!areas || !areas->IsArr() || areas->arr.empty()) {
    std::string follow = selected_layer;
    if (follow.empty() ||
        (FindLayer(follow) &&
         FindLayer(follow)->Text("kind") == "text")) {
      follow.clear();
      for (const LayerInfo& info : Layers())
        if (info.kind != "text") {
          follow = info.id;
          break;
        }
    }
    std::string event = "clicked";
    if (const Json* events = component.Get("events");
        events && events->IsArr() && !events->arr.empty())
      event = events->arr.front().Text("id", event);
    component.Set(
        "hitAreas",
        Json::ArrOf({Json::ObjOf({
            {"event", Json::StrOf(event)},
            {"follow", Json::StrOf(follow)},
        })}));
    dirty = true;
    SetMessage("点击区已标记：跟随形状 " + follow);
    return true;
  }
  Json& area = areas->arr.front();
  if (HitFollowsShape()) {
    Scene scene = CurrentScene();
    area.Set("follow", Json::StrOf("rect"));
    area.Set("rect",
             Json::ArrOf({Json::NumOf(0), Json::NumOf(0),
                          Json::NumOf(scene.design_w),
                          Json::NumOf(scene.design_h)}));
    SetMessage("点击区已切换为矩形（不跟随形状）");
  } else {
    std::string follow = selected_layer;
    if (follow.empty() ||
        (FindLayer(follow) &&
         FindLayer(follow)->Text("kind") == "text")) {
      follow.clear();
      for (const LayerInfo& info : Layers())
        if (info.kind != "text") {
          follow = info.id;
          break;
        }
    }
    area.Set("follow", Json::StrOf(follow));
    // Drop the rect form so follow is the single truth.
    area.obj.erase(
        std::remove_if(area.obj.begin(), area.obj.end(),
                       [](const auto& e) {
                         return e.first == "rect";
                       }),
        area.obj.end());
    SetMessage("点击区已切换为跟随形状 " + follow);
  }
  dirty = true;
  return true;
}

bool DrawnEditor::SetSeed(double x, double y, std::string* error) {
  if (!loaded) {
    if (error) *error = "尚未打开组件";
    return false;
  }
  std::string shape_layer = selected_layer;
  if (shape_layer.empty() ||
      (FindLayer(shape_layer) &&
       FindLayer(shape_layer)->Text("kind") == "text")) {
    shape_layer.clear();
    for (const LayerInfo& info : Layers())
      if (info.kind != "text") {
        shape_layer = info.id;
        break;
      }
  }
  if (shape_layer.empty()) {
    if (error) *error = "没有路径图层可设种子点";
    SetMessage("没有路径图层可设种子点", true);
    return false;
  }
  Json* animations = component.GetMut("animations");
  if (!animations || !animations->IsArr() ||
      animations->arr.empty()) {
    component.Set(
        "animations",
        Json::ArrOf({Json::ObjOf({
            {"durationMs", Json::NumOf(360)},
            {"id", Json::StrOf("appear")},
            {"keyframes", Json::ArrOf({})},
            {"trigger", Json::StrOf("appear")},
        })}));
    animations = component.GetMut("animations");
  }
  Json& anim = animations->arr.front();
  Json* keyframes = anim.GetMut("keyframes");
  if (!keyframes || !keyframes->IsArr()) {
    anim.Set("keyframes", Json::ArrOf({}));
    keyframes = anim.GetMut("keyframes");
  }
  Json* first = nullptr;
  bool has_rest = false;
  for (Json& kf : keyframes->arr) {
    if (kf.Num("at", -1) == 0) first = &kf;
    if (kf.Num("at", -1) == 1) has_rest = true;
  }
  if (!first) {
    keyframes->arr.insert(
        keyframes->arr.begin(),
        Json::ObjOf({{"at", Json::NumOf(0)},
                     {"layers", Json::ObjOf({})}}));
    first = &keyframes->arr.front();
  }
  Json* layers = first->GetMut("layers");
  if (!layers || !layers->IsObj()) {
    first->Set("layers", Json::ObjOf({}));
    layers = first->GetMut("layers");
  }
  Json entry = Json::ObjOf({});
  if (const Json* old = layers->Get(shape_layer.c_str()))
    entry = *old;
  entry.Set("seed", PointJson(x, y));
  layers->Set(shape_layer, std::move(entry));
  if (!has_rest) {
    Json rest_layers = Json::ObjOf(
        {{shape_layer,
          Json::ObjOf({{"rest", Json::BoolOf(true)}})}});
    keyframes->arr.push_back(Json::ObjOf(
        {{"at", Json::NumOf(1)}, {"layers", std::move(rest_layers)}}));
  }
  dirty = true;
  char buf[96];
  std::snprintf(buf, sizeof(buf), "种子点 @ (%.0f,%.0f)（%s）", x, y,
                shape_layer.c_str());
  SetMessage(buf);
  return true;
}

void DrawnEditor::SetProgressStep(int step) {
  progress = std::clamp(step, 0, 4) * 0.25;
}

// --------------------------------- selection / layer ops
namespace {

bool PointInPolygon(Point p, const std::vector<Point>& poly) {
  bool inside = false;
  const std::size_t n = poly.size();
  for (std::size_t i = 0, j = n - 1; i < n; j = i++) {
    const Point a = poly[i];
    const Point b = poly[j];
    if ((a.y > p.y) != (b.y > p.y) &&
        p.x < (b.x - a.x) * (p.y - a.y) / (b.y - a.y) + a.x)
      inside = !inside;
  }
  return inside;
}

double SegDist(Point p, Point a, Point b) {
  const double len = std::hypot(b.x - a.x, b.y - a.y);
  if (len < 1e-9) return std::hypot(p.x - a.x, p.y - a.y);
  return std::abs((b.y - a.y) * p.x - (b.x - a.x) * p.y +
                  b.x * a.y - b.y * a.x) / len;
}

bool BoundsOfLayer(const Json& layer, Rect* out) {
  const std::vector<Point> poly = LayerPolygon(layer);
  if (!poly.empty()) {
    double min_x = poly[0].x, min_y = poly[0].y;
    double max_x = min_x, max_y = min_y;
    for (const Point pt : poly) {
      min_x = std::min(min_x, pt.x);
      min_y = std::min(min_y, pt.y);
      max_x = std::max(max_x, pt.x);
      max_y = std::max(max_y, pt.y);
    }
    // Brush stroke bounds include the stamp extent.
    if (const Json* brush = layer.Get("brush");
        brush && brush->IsObj()) {
      const double half = brush->Num("size", 16.0) / 2.0;
      min_x -= half;
      min_y -= half;
      max_x += half;
      max_y += half;
    }
    *out = Rect{min_x, min_y, max_x - min_x, max_y - min_y};
    return true;
  }
  Rect rect;
  if (RectOf(layer.Get("rect"), &rect)) {
    *out = rect;
    return true;
  }
  return false;
}

// Affine map applied to every coordinate a layer carries:
// shape anchors/points, bezier handles, shape rect and layer
// rect (rects become the mapped corners' bbox).
struct LayerXform {
  double a = 1, b = 0, c = 0, d = 1, e = 0, f = 0;
  Point Map(Point p) const {
    return {a * p.x + b * p.y + e, c * p.x + d * p.y + f};
  }
};

void XformPair(Json* v, const LayerXform& xf) {
  double x = 0, y = 0;
  if (!PairOf(v, &x, &y)) return;
  const Point m = xf.Map({x, y});
  v->arr[0] = Json::NumOf(Round3(m.x));
  v->arr[1] = Json::NumOf(Round3(m.y));
}

void XformRect(Json* v, const LayerXform& xf) {
  Rect r;
  if (!RectOf(v, &r)) return;
  const Point corners[4] = {xf.Map({r.x, r.y}),
                            xf.Map({r.x + r.w, r.y}),
                            xf.Map({r.x, r.y + r.h}),
                            xf.Map({r.x + r.w, r.y + r.h})};
  double min_x = corners[0].x, min_y = corners[0].y;
  double max_x = min_x, max_y = min_y;
  for (const Point pt : corners) {
    min_x = std::min(min_x, pt.x);
    min_y = std::min(min_y, pt.y);
    max_x = std::max(max_x, pt.x);
    max_y = std::max(max_y, pt.y);
  }
  v->arr[0] = Json::NumOf(Round3(min_x));
  v->arr[1] = Json::NumOf(Round3(min_y));
  v->arr[2] = Json::NumOf(Round3(max_x - min_x));
  v->arr[3] = Json::NumOf(Round3(max_y - min_y));
}

void XformLayer(Json* layer, const LayerXform& xf) {
  if (Json* shape = layer->GetMut("shape")) {
    for (const char* key : {"anchors", "points"})
      if (Json* pts = shape->GetMut(key); pts && pts->IsArr())
        for (Json& pt : pts->arr) XformPair(&pt, xf);
    if (Json* handles = shape->GetMut("handles");
        handles && handles->IsArr())
      for (Json& h : handles->arr)
        if (h.IsArr())
          for (Json& pt : h.arr) XformPair(&pt, xf);
    if (Json* rect = shape->GetMut("rect")) XformRect(rect, xf);
  }
  for (const char* key : {"anchors", "points"})
    if (Json* pts = layer->GetMut(key); pts && pts->IsArr())
      for (Json& pt : pts->arr) XformPair(&pt, xf);
  if (Json* rect = layer->GetMut("rect")) XformRect(rect, xf);
}

}  // namespace

bool DrawnEditor::LayerBounds(const std::string& id,
                              Rect* out) const {
  const Json* layer = FindLayer(id);
  return layer && BoundsOfLayer(*layer, out);
}

std::string DrawnEditor::SelectLayerAt(double x, double y) {
  const Json* layers = LayersOf(component);
  if (!layers) return "";
  // Shape hits first (topmost = last drawn), then rect layers.
  for (int pass = 0; pass < 2; ++pass) {
    for (std::size_t i = layers->arr.size(); i-- > 0;) {
      const Json& layer = layers->arr[i];
      if (const Json* vis = layer.Get("visible");
          vis && vis->kind == Json::Kind::Bool && !vis->boolean)
        continue;
      if (layer.BoolOr("locked", false)) continue;  // C3
      // PERF-A: anchor+handle bbox pre-check.  The flattened
      // curve lies inside the convex hull of anchors+handles,
      // so a point outside that bbox (plus hit tolerance)
      // cannot hit; skip the flatten.  SVG-path / roundRect
      // layers have no anchors and fall through unchanged.
      if (pass == 0) {
        const Json* shape0 = layer.Get("shape");
        const Json* anchors0 =
            shape0 ? shape0->Get("anchors") : layer.Get("anchors");
        if (anchors0 && anchors0->IsArr() &&
            !anchors0->arr.empty()) {
          double tol0 = 6.0;
          if (const Json* brush0 = layer.Get("brush");
              brush0 && brush0->IsObj())
            tol0 = std::max(6.0, brush0->Num("size", 16.0) / 2.0);
          double min_x = 1e300, min_y = 1e300;
          double max_x = -1e300, max_y = -1e300;
          auto eat = [&](const Json* pair) {
            double px = 0, py = 0;
            if (!PairOf(pair, &px, &py)) return;
            min_x = std::min(min_x, px);
            min_y = std::min(min_y, py);
            max_x = std::max(max_x, px);
            max_y = std::max(max_y, py);
          };
          for (const Json& a : anchors0->arr) eat(&a);
          const Json* handles0 =
              shape0 ? shape0->Get("handles")
                     : layer.Get("handles");
          if (handles0 && handles0->IsArr())
            for (const Json& hnd : handles0->arr)
              if (hnd.IsArr())
                for (const Json& hp : hnd.arr) eat(&hp);
          if (max_x >= min_x &&
              (x < min_x - tol0 || x > max_x + tol0 ||
               y < min_y - tol0 || y > max_y + tol0))
            continue;
        }
      }
      const std::vector<Point> poly = LayerPolygon(layer);
      if (pass == 0) {
        if (poly.size() < 3) continue;
        const Json* shape = layer.Get("shape");
        const bool closed =
            shape ? shape->BoolOr("closed", true) : true;
        // Brush strokes hit within half the brush size of
        // the stroke line (stamp extent), plain shapes 6.
        double tol = 6.0;
        if (const Json* brush = layer.Get("brush");
            brush && brush->IsObj())
          tol = std::max(6.0, brush->Num("size", 16.0) / 2.0);
        bool hit = closed && PointInPolygon({x, y}, poly);
        if (!hit) {
          const std::size_t segs =
              closed ? poly.size() : poly.size() - 1;
          for (std::size_t k = 0; k < segs && !hit; ++k)
            hit = SegDist({x, y}, poly[k],
                           poly[(k + 1) % poly.size()]) <= tol &&
                  x >= std::min(poly[k].x,
                                poly[(k + 1) % poly.size()].x) -
                           tol &&
                  x <= std::max(poly[k].x,
                                poly[(k + 1) % poly.size()].x) +
                           tol &&
                  y >= std::min(poly[k].y,
                                poly[(k + 1) % poly.size()].y) -
                           tol &&
                  y <= std::max(poly[k].y,
                                poly[(k + 1) % poly.size()].y) +
                           tol;
        }
        if (!hit) continue;
      } else {
        if (!poly.empty()) continue;
        Rect rect;
        if (!RectOf(layer.Get("rect"), &rect)) continue;
        if (x < rect.x || x > rect.x + rect.w || y < rect.y ||
            y > rect.y + rect.h)
          continue;
      }
      selected_layer = layer.Text("id");
      selected_layers = {selected_layer};
      SetMessage("已选中图层 " + selected_layer);
      return selected_layer;
    }
  }
  selected_layer.clear();
  selected_layers.clear();
  SetMessage("未点中图层");
  return "";
}

bool DrawnEditor::MoveLayer(const std::string& id, double dx,
                            double dy, std::string* error) {
  Json* layer = FindLayerMut(id);
  if (!layer) {
    if (error) *error = "图层不存在：" + id;
    return false;
  }
  if (layer->BoolOr("locked", false)) {
    if (error) *error = "图层已锁定：" + id;
    SetMessage("图层已锁定，先解锁再编辑", true);
    return false;
  }
  PushUndo("移动图层");
  LayerXform xf;
  xf.e = dx;
  xf.f = dy;
  XformLayer(layer, xf);
  dirty = true;
  return true;
}

bool DrawnEditor::TransformLayer(const std::string& id, double cx,
                                 double cy, double scale_x,
                                 double scale_y, double rotate_deg,
                                 std::string* error) {
  Json* layer = FindLayerMut(id);
  if (!layer) {
    if (error) *error = "图层不存在：" + id;
    return false;
  }
  if (layer->BoolOr("locked", false)) {
    if (error) *error = "图层已锁定：" + id;
    SetMessage("图层已锁定，先解锁再编辑", true);
    return false;
  }
  if (std::abs(scale_x) < 1e-6 || std::abs(scale_y) < 1e-6) {
    if (error) *error = "缩放不能为零";
    return false;
  }
  PushUndo("变换图层");
  const double rad = rotate_deg * 3.14159265358979 / 180.0;
  const double cs = std::cos(rad), sn = std::sin(rad);
  LayerXform xf;
  xf.a = cs * scale_x;
  xf.b = -sn * scale_y;
  xf.c = sn * scale_x;
  xf.d = cs * scale_y;
  xf.e = cx - (xf.a * cx + xf.b * cy);
  xf.f = cy - (xf.c * cx + xf.d * cy);
  XformLayer(layer, xf);
  dirty = true;
  return true;
}

bool DrawnEditor::FlipLayer(const std::string& id, bool flip_x,
                            std::string* error) {
  Rect bounds;
  if (!LayerBounds(id, &bounds)) {
    if (error) *error = "图层无可翻转的几何：" + id;
    return false;
  }
  const double cx = bounds.x + bounds.w / 2.0;
  const double cy = bounds.y + bounds.h / 2.0;
  return TransformLayer(id, cx, cy, flip_x ? -1.0 : 1.0,
                        flip_x ? 1.0 : -1.0, 0.0, error);
}

bool DrawnEditor::DeleteLayer(const std::string& id,
                              std::string* error) {
  Json* layers = component.GetMut("layers");
  if (!layers || !layers->IsArr()) {
    if (error) *error = "没有图层";
    return false;
  }
  for (std::size_t i = 0; i < layers->arr.size(); ++i) {
    if (layers->arr[i].Text("id") != id) continue;
    if (layers->arr[i].BoolOr("locked", false)) {
      if (error) *error = "图层已锁定：" + id;
      SetMessage("图层已锁定，先解锁再删除", true);
      return false;
    }
    PushUndo("删除图层");
    layers->arr.erase(layers->arr.begin() +
                      static_cast<long>(i));
    if (selected_layer == id) selected_layer.clear();
    selected_layers.erase(
        std::remove(selected_layers.begin(), selected_layers.end(),
                    id),
        selected_layers.end());
    dirty = true;
    SetMessage("已删除图层 " + id);
    return true;
  }
  if (error) *error = "图层不存在：" + id;
  return false;
}

bool DrawnEditor::DuplicateLayer(const std::string& id,
                                 std::string* error,
                                 std::string* new_id) {
  const Json* layer = FindLayer(id);
  if (!layer) {
    if (error) *error = "图层不存在：" + id;
    return false;
  }
  PushUndo("复制图层");
  Json copy = *layer;
  const std::string fresh = UniqueLayerId(component, id + "Copy");
  copy.Set("id", Json::StrOf(fresh));
  copy.Set("locked", Json::BoolOf(false));
  LayerXform xf;
  xf.e = 8;
  xf.f = 8;
  XformLayer(&copy, xf);
  EnsureLayers(&component)->arr.push_back(std::move(copy));
  selected_layer = fresh;
  selected_layers = {fresh};
  dirty = true;
  if (new_id) *new_id = fresh;
  SetMessage("已复制图层 " + fresh);
  return true;
}

bool DrawnEditor::CopyLayer(const std::string& id,
                            std::string* error) {
  const Json* layer = FindLayer(id);
  if (!layer) {
    if (error) *error = "图层不存在：" + id;
    return false;
  }
  clipboard_layer = CanonicalJson(*layer);
  SetMessage("已复制图层 " + id + " 到剪贴板");
  return true;
}

bool DrawnEditor::PasteLayer(std::string* error,
                             std::string* new_id) {
  Json layer;
  std::string parse_error;
  if (clipboard_layer.empty() ||
      !ParseJson(clipboard_layer, &layer, &parse_error) ||
      !layer.IsObj()) {
    if (error) *error = "剪贴板里没有图层";
    SetMessage("剪贴板里没有图层", true);
    return false;
  }
  PushUndo("粘贴图层");
  const std::string base = layer.Text("id", "layer");
  const std::string fresh =
      FindLayer(base) ? UniqueLayerId(component, base + "Copy")
                      : base;
  layer.Set("id", Json::StrOf(fresh));
  LayerXform xf;
  xf.e = 8;
  xf.f = 8;
  XformLayer(&layer, xf);
  EnsureLayers(&component)->arr.push_back(std::move(layer));
  selected_layer = fresh;
  selected_layers = {fresh};
  dirty = true;
  if (new_id) *new_id = fresh;
  SetMessage("已粘贴图层 " + fresh);
  return true;
}

bool DrawnEditor::EraserAt(double x, double y,
                           std::string* error) {
  const int anchor = NearestAnchor(x, y, 8.0);
  if (anchor >= 0) return DeleteAnchor(anchor, error);
  const std::string hit = SelectLayerAt(x, y);
  if (hit.empty()) {
    if (error) *error = "橡皮未点中图层或锚点";
    return false;
  }
  return DeleteLayer(hit, error);
}

std::vector<std::string> DrawnEditor::LassoSelect(
    const std::vector<Point>& polygon) {
  std::vector<std::string> hits;
  if (polygon.size() >= 3) {
    if (const Json* layers = LayersOf(component)) {
      for (const Json& layer : layers->arr) {
        if (!layer.BoolOr("visible", true) ||
            layer.BoolOr("locked", false))
          continue;
        Rect bounds;
        if (!BoundsOfLayer(layer, &bounds)) continue;
        const Point centre{bounds.x + bounds.w / 2.0,
                           bounds.y + bounds.h / 2.0};
        if (PointInPolygon(centre, polygon))
          hits.push_back(layer.Text("id"));
      }
    }
  }
  selected_layers = hits;
  selected_layer = hits.empty() ? "" : hits.back();
  SetMessage("套索选中 " + std::to_string(hits.size()) + " 个图层");
  return hits;
}

bool DrawnEditor::FillAt(double x, double y, std::string* error) {
  const std::string hit = SelectLayerAt(x, y);
  if (hit.empty()) {
    if (error) *error = "填充未点中图层";
    return false;
  }
  return ToggleFillStroke(error);
}

bool DrawnEditor::RedoEdit(std::string* error) {
  if (redo_stack.empty()) {
    if (error) *error = "没有可重做的编辑";
    SetMessage("没有可重做的编辑", true);
    return false;
  }
  const HistoryEntry entry = redo_stack.back();
  redo_stack.pop_back();
  undo_stack.push_back(
      HistoryEntry{component, entry.name, entry.timestamp_ms});
  CapHistory(&undo_stack);
  component = entry.snapshot;
  components[component_id] = component;
  dirty = true;
  SetMessage("已重做：" + entry.name);
  return true;
}




// --------------------------------------- C3 layer panel
const std::vector<std::string>& BlendModes() {
  static const std::vector<std::string> modes = {
      "normal", "multiply", "screen", "overlay"};
  return modes;
}

std::vector<Point> SmoothStrokePoints(std::vector<Point> pts,
                                      double strength) {
  return SimplifyStroke(std::move(pts), strength);
}

std::vector<Point> MirrorPoint(Point pt, const std::string& mode,
                               double ax, double ay,
                               int radial_count) {
  std::vector<Point> out;
  if (mode == "vertical" || mode == "both")
    out.push_back({2 * ax - pt.x, pt.y});
  if (mode == "horizontal" || mode == "both")
    out.push_back({pt.x, 2 * ay - pt.y});
  if (mode == "both")
    out.push_back({2 * ax - pt.x, 2 * ay - pt.y});
  if (mode == "radial") {
    const int n = std::max(2, radial_count);
    for (int k = 1; k < n; ++k) {
      const double rad = 2 * 3.14159265358979 * k / n;
      const double cs = std::cos(rad), sn = std::sin(rad);
      const double dx = pt.x - ax, dy = pt.y - ay;
      out.push_back({ax + cs * dx - sn * dy,
                     ay + sn * dx + cs * dy});
    }
  }
  return out;
}

bool DrawnEditor::LayerLocked(const std::string& id) const {
  const Json* layer = FindLayer(id);
  return layer && layer->BoolOr("locked", false);
}

namespace {
bool SetLayerField(DrawnEditor* ed, const std::string& id,
                   const std::string& key, Json value,
                   std::string* error,
                   const std::string& op_name = "图层属性") {
  Json* layer = ed->FindLayerMut(id);
  if (!layer) {
    if (error) *error = "图层不存在：" + id;
    return false;
  }
  ed->PushUndo(op_name);
  layer->Set(key, std::move(value));
  ed->dirty = true;
  return true;
}
}  // namespace

bool DrawnEditor::SetLayerVisible(const std::string& id,
                                  bool visible,
                                  std::string* error) {
  return SetLayerField(this, id, "visible", Json::BoolOf(visible),
                       error, visible ? "显示图层" : "隐藏图层");
}
bool DrawnEditor::SetLayerLocked(const std::string& id,
                                 bool locked,
                                 std::string* error) {
  return SetLayerField(this, id, "locked", Json::BoolOf(locked),
                       error, locked ? "锁定图层" : "解锁图层");
}
bool DrawnEditor::SetLayerOpacity(const std::string& id,
                                  double opacity,
                                  std::string* error) {
  if (!(opacity >= 0.0 && opacity <= 1.0)) {
    if (error) *error = "bad-opacity: 透明度须在 0..1";
    return false;
  }
  return SetLayerField(this, id, "opacity",
                       Json::NumOf(Round3(opacity)), error,
                       "图层透明度");
}
bool DrawnEditor::SetLayerBlend(const std::string& id,
                                const std::string& blend,
                                std::string* error) {
  const auto& modes = BlendModes();
  if (std::find(modes.begin(), modes.end(), blend) == modes.end()) {
    if (error) *error = "bad-blend: 未知混合模式：" + blend;
    return false;
  }
  return SetLayerField(this, id, "blend", Json::StrOf(blend),
                       error, "图层混合模式");
}
bool DrawnEditor::SetLayerName(const std::string& id,
                               const std::string& name,
                               std::string* error) {
  return SetLayerField(this, id, "name", Json::StrOf(name), error,
                       "图层改名");
}
bool DrawnEditor::MoveLayerOrder(const std::string& id, int delta,
                                 std::string* error) {
  Json* layers = component.GetMut("layers");
  if (!layers || !layers->IsArr()) {
    if (error) *error = "没有图层";
    return false;
  }
  for (std::size_t i = 0; i < layers->arr.size(); ++i) {
    if (layers->arr[i].Text("id") != id) continue;
    const long target = static_cast<long>(i) + delta;
    if (target < 0 ||
        target >= static_cast<long>(layers->arr.size())) {
      if (error) *error = "已在图层序边缘";
      return false;
    }
    PushUndo("图层排序");
    Json layer = layers->arr[i];
    layers->arr.erase(layers->arr.begin() +
                      static_cast<long>(i));
    layers->arr.insert(layers->arr.begin() + target,
                       std::move(layer));
    dirty = true;
    return true;
  }
  if (error) *error = "图层不存在：" + id;
  return false;
}

// --------------------------------- behavior composition (P2)
namespace {

BehaviorParamSpec Param(const char* name, const char* type,
                        Json def = Json{},
                        std::vector<std::string> values = {},
                        bool required = false) {
  BehaviorParamSpec spec;
  spec.name = name;
  spec.type = type;
  spec.default_value = std::move(def);
  spec.values = std::move(values);
  spec.required = required;
  return spec;
}

Json StrArr(std::initializer_list<const char*> items) {
  std::vector<Json> arr;
  for (const char* item : items) arr.push_back(Json::StrOf(item));
  return Json::ArrOf(std::move(arr));
}

// textEdit params (P3-CONTRACT drawlib/1.3).  Null defaults
// stay absent: placeholder/initialText/maxLength/validate/
// submitEvent are author-set; action absent means done
// (single-line) / none (multiline) by contract口径.
std::vector<BehaviorParamSpec> TextEditParams() {
  return {
      Param("multiline", "boolean", Json::BoolOf(false)),
      Param("placeholder", "string"),
      Param("maxLength", "integer"),
      Param("inputType", "enum", Json::StrOf("text"),
            {"text", "number", "password", "email", "phone",
             "search"}),
      Param("action", "enum", Json{},
            {"done", "next", "search", "send", "none"}),
      Param("readOnly", "boolean", Json::BoolOf(false)),
      Param("textLayer", "layer", Json{}, {}, true),
      Param("initialText", "string"),
      Param("validate", "object"),
      Param("submitEvent", "string"),
  };
}

}  // namespace

const std::vector<BehaviorPrimitiveSpec>& BehaviorPrimitives() {
  static const std::vector<BehaviorPrimitiveSpec> kTable = {
      {"tap", "点按", "", false, false, true, "", {}},
      {"press", "按压", "", false, false, true, "", {}},
      {"focus", "焦点遍历", "focusTraversal", false, false, true,
       "",
       {Param("order", "layers", Json::ArrOf({})),
        Param("group", "string"),
        Param("wrap", "boolean", Json::BoolOf(true))}},
      {"layout", "布局容器", "layoutContainer", false, false,
       true, "",
       {Param("direction", "enum", Json::StrOf("column"),
              {"column", "row", "stack", "grid"}),
        Param("gap", "number", Json::NumOf(8)),
        Param("padding", "padding", Json::NumOf(0)),
        Param("align", "enum", Json::StrOf("start"),
              {"start", "center", "end", "stretch"}),
        Param("justify", "enum", Json::StrOf("start"),
              {"start", "center", "end", "spaceBetween"}),
        Param("columns", "integer"),
        Param("items", "layers", Json::ArrOf({}))}},
      {"scroll", "滚动", "scroll", false, false, true,
       "cycle-offset",
       {Param("axis", "enum", Json::StrOf("vertical"),
              {"vertical", "horizontal", "both"}),
        Param("viewport", "rect"),
        Param("contentSize", "size"),
        Param("itemSize", "number"),
        Param("itemCount", "integer"),
        Param("overscan", "number", Json::NumOf(0)),
        Param("items", "layers", Json::ArrOf({}))}},
      {"select", "选择", "selection", true, true, true, "",
       {Param("mode", "enum", Json::StrOf("toggle"),
              {"toggle", "single", "multiple"}),
        Param("group", "string"),
        Param("value", "string")}},
      {"valueDrag", "数值拖动", "valueDrag", true, true, true,
       "",
       {Param("min", "number", Json::NumOf(0)),
        Param("max", "number", Json::NumOf(1)),
        Param("step", "number"),
        Param("axis", "enum", Json::StrOf("horizontal"),
              {"horizontal", "vertical", "path"}),
        Param("pathLayer", "layer"),
        Param("trackLayer", "layer")}},
      {"gesture", "手势", "gesture", false, false, true, "",
       {Param("kinds", "strings", StrArr({"tap"}),
              {"tap", "longPress", "drag", "swipe", "pinch"}),
        Param("longPressMs", "integer", Json::IntOf(500)),
        Param("swipeThreshold", "number", Json::NumOf(24))}},
      {"overlay", "浮层", "overlay", true, true, true,
       "toggle-open",
       {Param("kind", "enum", Json::StrOf("popup"),
              {"popup", "dialog", "drawer", "tooltip"}),
        Param("anchor", "layer"),
        Param("modal", "boolean", Json::BoolOf(false)),
        Param("dismissOnOutside", "boolean", Json::BoolOf(true)),
        Param("dismissOnBack", "boolean", Json::BoolOf(true)),
        Param("content", "layers", Json::ArrOf({}))}},
      {"rootContainer", "根容器", "", false, false, true, "",
       {}},
      {"textEdit", "文本编辑", "textEdit", true, true, true,
       "cycle-text", TextEditParams()},
      // Legacy spellings: drag is wired as gesture-drag input;
      // input maps to textEdit (P3) and is wired with the same
      // parameter schema -- no longer unwired blocking.
      {"drag", "拖动（旧）", "gesture", false, false, true, "",
       {}},
      {"input", "文本输入（旧）", "textEdit", true, true, true,
       "cycle-text", TextEditParams()},
  };
  return kTable;
}

const BehaviorPrimitiveSpec* FindPrimitive(
    const std::string& primitive) {
  for (const BehaviorPrimitiveSpec& spec : BehaviorPrimitives())
    if (spec.primitive == primitive) return &spec;
  return nullptr;
}

const std::vector<RootSettingSpec>& RootSettings() {
  static const std::vector<RootSettingSpec> kTable = {
      {"insets.top", "上边距", "number", Json::NumOf(0), {}},
      {"insets.bottom", "下边距", "number", Json::NumOf(0), {}},
      {"insets.left", "左边距", "number", Json::NumOf(0), {}},
      {"insets.right", "右边距", "number", Json::NumOf(0), {}},
      {"keyboardAvoidance", "键盘避让", "enum",
       Json::StrOf("resize"), {"resize", "pan", "none"}},
      {"darkMode", "深色模式", "enum", Json::StrOf("follow"),
       {"follow", "light", "dark"}},
  };
  return kTable;
}

Json RootOf(const Json& library) {
  if (const Json* root = library.Get("root")) return *root;
  return Json{};
}

namespace {

const RootSettingSpec* FindRootSetting(const std::string& name) {
  for (const RootSettingSpec& spec : RootSettings())
    if (spec.name == name) return &spec;
  return nullptr;
}

}  // namespace

Json DrawnEditor::RootSettingValue(const std::string& name) const {
  const RootSettingSpec* spec = FindRootSetting(name);
  if (!spec) return Json{};
  const Json root = RootOf(library);
  if (root.IsObj()) {
    const std::size_t dot = name.find('.');
    if (dot != std::string::npos) {
      if (const Json* group = root.Get(name.substr(0, dot).c_str()))
        if (const Json* value =
                group->Get(name.substr(dot + 1).c_str()))
          return *value;
    } else if (const Json* value = root.Get(name.c_str())) {
      return *value;
    }
  }
  return spec->default_value;
}

bool DrawnEditor::SetRootSetting(const std::string& name,
                                 Json value,
                                 std::string* error) {
  auto fail = [&](const std::string& what) {
    if (error) *error = what;
    SetMessage(what, true);
    return false;
  };
  const RootSettingSpec* spec = FindRootSetting(name);
  if (!spec) return fail("未知根设置：" + name);
  if (!loaded) return fail("尚未打开组件");
  if (spec->type == "number") {
    if (value.kind != Json::Kind::Num)
      return fail("根设置 " + name + " 须为数值");
    if (value.num < 0)
      return fail("根设置 " + name + " 不能为负值");
  } else if (spec->type == "enum") {
    if (value.kind != Json::Kind::Str ||
        std::find(spec->values.begin(), spec->values.end(),
                  value.str) == spec->values.end())
      return fail("根设置 " + name + " 不在枚举取值内");
  }
  if (!library.IsObj()) library = Json::ObjOf({});
  Json* root = library.GetMut("root");
  if (!root || !root->IsObj()) {
    library.Set("root", Json::ObjOf(
                            {{"id", Json::StrOf("root")},
                             {"name", Json::StrOf("根容器")}}));
    root = library.GetMut("root");
  }
  const std::size_t dot = name.find('.');
  if (dot != std::string::npos) {
    const std::string group_name = name.substr(0, dot);
    Json* group = root->GetMut(group_name.c_str());
    if (!group || !group->IsObj()) {
      root->Set(group_name, Json::ObjOf({}));
      group = root->GetMut(group_name.c_str());
    }
    group->Set(name.substr(dot + 1), std::move(value));
  } else {
    root->Set(name, std::move(value));
  }
  library_dirty = true;
  dirty = true;
  SetMessage("根设置 " + name + " 已更新（保存写回 library）");
  return true;
}

std::string BehaviorIdOf(const Json& entry) {
  const std::string id = entry.Text("id");
  return id.empty() ? entry.Text("primitive") : id;
}

std::vector<BehaviorInfo> BehaviorsOf(const Json& component) {
  std::vector<BehaviorInfo> out;
  if (const Json* behaviors = component.Get("behaviors");
      behaviors && behaviors->IsArr())
    for (const Json& entry : behaviors->arr)
      out.push_back({BehaviorIdOf(entry),
                     entry.Text("primitive"), entry});
  return out;
}

std::map<std::string, Rect> LayoutRects(const Json& component,
                                        const Json& behavior,
                                        double container_w,
                                        double container_h) {
  return ComputeLayoutCells(component, behavior, container_w,
                            container_h);
}

std::pair<long long, long long> ScrollVisibleRange(
    const Json& behavior, double offset) {
  const Json* params = behavior.Get("params");
  if (!params || !params->IsObj()) return {-1, -1};
  const double item_size = params->Num("itemSize");
  const long long count =
      static_cast<long long>(params->Num("itemCount"));
  if (item_size <= 0 || count <= 0) return {-1, -1};
  Rect viewport{0, 0, 0, 0};
  RectOf(params->Get("viewport"), &viewport);
  const std::string axis = params->Text("axis", "vertical");
  const double view = axis == "horizontal" ? viewport.w
                                           : viewport.h;
  const double overscan = params->Num("overscan");
  long long first = static_cast<long long>(
      std::floor((offset - overscan) / item_size));
  long long last = static_cast<long long>(
                        std::ceil((offset + view + overscan) /
                                  item_size)) -
                    1;
  first = std::clamp(first, 0LL, count - 1);
  last = std::clamp(last, first, count - 1);
  return {first, last};
}

Json BehaviorInitialState(const Json& component) {
  Json out = Json::ObjOf({});
  EvalCtx ctx{Scene{}, {}, 1.0};
  for (const BehaviorInfo& info : BehaviorsOf(component)) {
    Json state = Json::ObjOf({});
    const Json* params = info.entry.Get("params");
    if (info.primitive == "scroll") {
      state.Set("offset",
                Json::ArrOf({Json::NumOf(0), Json::NumOf(0)}));
    } else if (info.primitive == "overlay") {
      state.Set("open", Json::BoolOf(false));
    } else if (IsTextEditPrimitive(info.primitive)) {
      std::string text =
          params ? params->Text("initialText") : "";
      if (text.empty() && params &&
          !params->Get("initialText"))
        text = PropertyDefault(component,
                               info.entry.Text("property"));
      const long long caret =
          static_cast<long long>(Codepoints(text).size());
      state.Set("text", Json::StrOf(text));
      state.Set("caret", Json::IntOf(caret));
      state.Set("selStart", Json::IntOf(caret));
      state.Set("selEnd", Json::IntOf(caret));
      state.Set("composing", Json{});
    } else if (info.primitive == "valueDrag" ||
               info.primitive == "select") {
      const double fallback =
          params ? params->Num("min") : 0.0;
      const double value = NumericProperty(
          ctx, component, info.entry.Text("property"), fallback);
      state.Set("value", Json::NumOf(value));
      if (info.primitive == "select")
        state.Set("selected", Json::BoolOf(value != 0.0));
    }
    out.Set(info.id, std::move(state));
  }
  return out;
}

namespace {

void RemoveKey(Json* obj, const std::string& key) {
  if (!obj || !obj->IsObj()) return;
  auto& entries = obj->obj;
  entries.erase(
      std::remove_if(entries.begin(), entries.end(),
                     [&](const auto& kv) { return kv.first == key; }),
      entries.end());
}

Json* EnsureBehaviors(Json* component) {
  Json* behaviors = component->GetMut("behaviors");
  if (!behaviors || !behaviors->IsArr()) {
    component->Set("behaviors", Json::ArrOf({}));
    behaviors = component->GetMut("behaviors");
  }
  return behaviors;
}

Json* FindBehaviorMut(Json* component, const std::string& id) {
  Json* behaviors = component->GetMut("behaviors");
  if (!behaviors || !behaviors->IsArr()) return nullptr;
  for (Json& entry : behaviors->arr)
    if (BehaviorIdOf(entry) == id) return &entry;
  return nullptr;
}

std::string FirstDeclaredId(const Json& component,
                            const char* field) {
  if (const Json* list = component.Get(field);
      list && list->IsArr() && !list->arr.empty())
    return list->arr.front().Text("id");
  return "";
}

bool ParamValueOk(const BehaviorParamSpec& spec, const Json& v,
                  std::string* why) {
  auto bad = [&](const char* what) {
    if (why) *why = what;
    return false;
  };
  if (spec.type == "number" || spec.type == "integer") {
    if (v.kind != Json::Kind::Num) return bad("须为数值");
    if (spec.type == "integer" &&
        std::fabs(v.num - std::round(v.num)) > 1e-9)
      return bad("须为整数");
    return true;
  }
  if (spec.type == "boolean")
    return v.kind == Json::Kind::Bool || bad("须为布尔");
  if (spec.type == "object")
    return v.IsObj() || bad("须为对象");
  if (spec.type == "string" || spec.type == "layer")
    return v.kind == Json::Kind::Str || bad("须为字符串");
  if (spec.type == "enum") {
    if (v.kind != Json::Kind::Str) return bad("须为枚举字符串");
    if (std::find(spec.values.begin(), spec.values.end(),
                  v.str) == spec.values.end())
      return bad("不在枚举取值内");
    return true;
  }
  if (spec.type == "layers" || spec.type == "strings") {
    if (!v.IsArr()) return bad("须为字符串数组");
    for (const Json& item : v.arr) {
      if (item.kind != Json::Kind::Str)
        return bad("须为字符串数组");
      if (spec.type == "strings" && !spec.values.empty() &&
          std::find(spec.values.begin(), spec.values.end(),
                    item.str) == spec.values.end())
        return bad("含未知取值");
    }
    return true;
  }
  if (spec.type == "rect" || spec.type == "size") {
    const std::size_t need = spec.type == "rect" ? 4 : 2;
    if (!v.IsArr() || v.arr.size() != need)
      return bad("数组长度不对");
    for (const Json& item : v.arr)
      if (item.kind != Json::Kind::Num) return bad("须为数值数组");
    return true;
  }
  if (spec.type == "padding") {
    if (v.kind == Json::Kind::Num) return true;
    if (v.IsArr() && v.arr.size() == 4) {
      for (const Json& item : v.arr)
        if (item.kind != Json::Kind::Num)
          return bad("须为数值或 [t,r,b,l]");
      return true;
    }
    return bad("须为数值或 [t,r,b,l]");
  }
  return true;
}

}  // namespace

std::vector<BehaviorInfo> DrawnEditor::Behaviors() const {
  return BehaviorsOf(component);
}

bool DrawnEditor::AddBehavior(const std::string& primitive,
                              std::string* error,
                              std::string* new_id) {
  auto fail = [&](const std::string& what) {
    if (error) *error = what;
    SetMessage(what, true);
    return false;
  };
  if (!loaded) return fail("尚未打开组件");
  const BehaviorPrimitiveSpec* spec = FindPrimitive(primitive);
  if (!spec) return fail("未知行为原语：" + primitive);
  if (!spec->wired)
    return fail("原语未接线，不能添加：" + primitive);
  Json entry = Json::ObjOf({});
  entry.Set("primitive", Json::StrOf(primitive));
  Json params = Json::ObjOf({});
  for (const BehaviorParamSpec& param : spec->params)
    if (param.default_value.kind != Json::Kind::Null)
      params.Set(param.name, param.default_value);
  // items/content/order default to the selected layer when
  // one is selected, so the added behavior does something.
  for (const char* list_param : {"items", "content", "order"})
    if (Json* list = params.GetMut(list_param);
        list && list->IsArr() && list->arr.empty() &&
        !selected_layer.empty())
      list->arr.push_back(Json::StrOf(selected_layer));
  // Required layer params (textEdit textLayer) default to
  // the selected layer; absent stays absent for validation
  // to name (missing-text-edit-layer).
  for (const BehaviorParamSpec& param : spec->params)
    if (param.required && param.type == "layer" &&
        !selected_layer.empty() && !params.Get(param.name.c_str()))
      params.Set(param.name, Json::StrOf(selected_layer));
  if (!params.obj.empty()) entry.Set("params", std::move(params));
  if (spec->needs_property) {
    const std::string prop =
        FirstDeclaredId(component, "properties");
    if (!prop.empty()) entry.Set("property", Json::StrOf(prop));
  }
  if (spec->needs_event || primitive == "tap" ||
      primitive == "gesture") {
    const std::string event = FirstDeclaredId(component, "events");
    if (!event.empty()) entry.Set("event", Json::StrOf(event));
  }
  // Unique id within the component (id 缺省=primitive).
  std::string id = primitive;
  {
    std::vector<std::string> taken;
    for (const BehaviorInfo& info : Behaviors())
      taken.push_back(info.id);
    for (int k = 2;
         std::find(taken.begin(), taken.end(), id) != taken.end();
         ++k)
      id = primitive + std::to_string(k);
  }
  if (id != primitive) entry.Set("id", Json::StrOf(id));
  EnsureBehaviors(&component)->arr.push_back(std::move(entry));
  selected_behavior = id;
  dirty = true;
  if (new_id) *new_id = id;
  SetMessage("已添加行为 " + id + "（" + spec->label + "）");
  return true;
}

bool DrawnEditor::RemoveBehavior(const std::string& id,
                                 std::string* error) {
  Json* behaviors = component.GetMut("behaviors");
  if (behaviors && behaviors->IsArr())
    for (std::size_t i = 0; i < behaviors->arr.size(); ++i)
      if (BehaviorIdOf(behaviors->arr[i]) == id) {
        behaviors->arr.erase(behaviors->arr.begin() +
                             static_cast<long>(i));
        if (selected_behavior == id) selected_behavior.clear();
        behavior_state.erase(id);
        dirty = true;
        SetMessage("已删除行为 " + id);
        return true;
      }
  if (error) *error = "行为不存在：" + id;
  SetMessage("行为不存在：" + id, true);
  return false;
}

bool DrawnEditor::SetBehaviorParam(const std::string& id,
                                   const std::string& name,
                                   Json value,
                                   std::string* error) {
  auto fail = [&](const std::string& what) {
    if (error) *error = what;
    SetMessage(what, true);
    return false;
  };
  Json* entry = FindBehaviorMut(&component, id);
  if (!entry) return fail("行为不存在：" + id);
  const BehaviorPrimitiveSpec* spec =
      FindPrimitive(entry->Text("primitive"));
  const BehaviorParamSpec* param = nullptr;
  if (spec)
    for (const BehaviorParamSpec& candidate : spec->params)
      if (candidate.name == name) param = &candidate;
  if (!param)
    return fail("参数不在原语 schema 内：" + id + "/" + name);
  Json* params = entry->GetMut("params");
  if (!params || !params->IsObj()) {
    entry->Set("params", Json::ObjOf({}));
    params = entry->GetMut("params");
  }
  if (value.kind == Json::Kind::Null) {
    RemoveKey(params, name);
  } else {
    std::string why;
    if (!ParamValueOk(*param, value, &why))
      return fail("参数 " + id + "/" + name + " " + why);
    if (name == "maxLength" && value.num < 1)
      return fail("参数 " + id + "/maxLength 须为正整数");
    if (name == "validate") {
      for (const auto& [key, sub] : value.obj) {
        if (key == "required" &&
            sub.kind != Json::Kind::Bool)
          return fail("validate.required 须为布尔");
        if (key == "minLength" &&
            (sub.kind != Json::Kind::Num || sub.num < 0))
          return fail("validate.minLength 须为非负数");
        if (key == "pattern" && sub.kind != Json::Kind::Str)
          return fail("validate.pattern 须为字符串");
      }
    }
    params->Set(name, std::move(value));
  }
  dirty = true;
  SetMessage("行为 " + id + " 参数 " + name + " 已更新");
  return true;
}

bool DrawnEditor::SetBehaviorField(const std::string& id,
                                   const std::string& field,
                                   const std::string& value,
                                   std::string* error) {
  if (field != "property" && field != "event") {
    if (error) *error = "只能改 property/event：" + field;
    return false;
  }
  Json* entry = FindBehaviorMut(&component, id);
  if (!entry) {
    if (error) *error = "行为不存在：" + id;
    SetMessage("行为不存在：" + id, true);
    return false;
  }
  if (value.empty())
    RemoveKey(entry, field);
  else
    entry->Set(field, Json::StrOf(value));
  dirty = true;
  SetMessage("行为 " + id + " " + field + " = " + value);
  return true;
}

Json DrawnEditor::StateMachine() const {
  if (const Json* machine = component.Get("stateMachine"))
    return *machine;
  return Json{};
}

bool DrawnEditor::SetStateMachine(Json machine,
                                  std::string* error) {
  if (!loaded) {
    if (error) *error = "尚未打开组件";
    return false;
  }
  if (machine.kind == Json::Kind::Null)
    RemoveKey(&component, "stateMachine");
  else if (!machine.IsObj()) {
    if (error) *error = "stateMachine 须为对象";
    return false;
  } else
    component.Set("stateMachine", std::move(machine));
  dirty = true;
  SetMessage("状态机已更新");
  return true;
}

bool DrawnEditor::SetStateMachineInitial(const std::string& state,
                                         std::string* error) {
  Json machine = StateMachine();
  if (!machine.IsObj()) machine = Json::ObjOf({});
  machine.Set("initial", Json::StrOf(state));
  if (!machine.Get("transitions"))
    machine.Set("transitions", Json::ArrOf({}));
  return SetStateMachine(std::move(machine), error);
}

bool DrawnEditor::AddTransition(const std::string& from,
                                const std::string& to,
                                const std::string& trigger,
                                const std::string& animation,
                                std::string* error) {
  if (from.empty() || to.empty() || trigger.empty()) {
    if (error) *error = "转移须有 from/to/trigger";
    return false;
  }
  Json machine = StateMachine();
  if (!machine.IsObj()) machine = Json::ObjOf({});
  Json* transitions = machine.GetMut("transitions");
  if (!transitions || !transitions->IsArr()) {
    machine.Set("transitions", Json::ArrOf({}));
    transitions = machine.GetMut("transitions");
  }
  Json entry = Json::ObjOf({{"from", Json::StrOf(from)},
                            {"to", Json::StrOf(to)},
                            {"trigger", Json::StrOf(trigger)}});
  if (!animation.empty())
    entry.Set("animation", Json::StrOf(animation));
  transitions->arr.push_back(std::move(entry));
  return SetStateMachine(std::move(machine), error);
}

bool DrawnEditor::RemoveTransition(std::size_t index,
                                   std::string* error) {
  Json machine = StateMachine();
  Json* transitions =
      machine.IsObj() ? machine.GetMut("transitions") : nullptr;
  if (!transitions || !transitions->IsArr() ||
      index >= transitions->arr.size()) {
    if (error) *error = "转移不存在：" + std::to_string(index);
    return false;
  }
  transitions->arr.erase(transitions->arr.begin() +
                         static_cast<long>(index));
  return SetStateMachine(std::move(machine), error);
}

void DrawnEditor::SetBehaviorStateValue(const std::string& id,
                                        const std::string& key,
                                        Json value) {
  Json& state = behavior_state[id];
  if (!state.IsObj()) state = Json::ObjOf({});
  state.Set(key, std::move(value));
}

bool DrawnEditor::BehaviorStateBool(const std::string& id,
                                    const std::string& key,
                                    bool fallback) const {
  const auto it = behavior_state.find(id);
  if (it == behavior_state.end()) return fallback;
  return it->second.BoolOr(key.c_str(), fallback);
}


}  // namespace tiehuxer::designer::drawn
