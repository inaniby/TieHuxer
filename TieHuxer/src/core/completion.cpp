#include "completion.h"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <functional>
#include <set>
#include <sstream>

#include "pinyin_table.h"
#include "tie_lib.h"  // ListProjectTieLibs (enabled 绳包 references)

namespace tiehuxer::core {
namespace {

CompletionCandidate Kw(const char* label) {
  return {label, "关键字", label, CompletionKind::Keyword};
}
CompletionCandidate Type(const char* label) {
  return {label, "类型", label, CompletionKind::TypeName};
}
CompletionCandidate Fn(const char* label, const char* detail, const char* insert) {
  return {label, detail, insert, CompletionKind::Function};
}
CompletionCandidate Snippet(const char* label, const char* detail, const char* insert) {
  return {label, detail, insert, CompletionKind::Snippet};
}
// detail carries the original sub-line text: property "[读] X : 类型",
// member "[成员] X : 类型" (method detail is the signature).
CompletionCandidate Prop(const char* label, const char* type) {
  return {label, std::string("[读] ") + label + " : " + type, label,
          CompletionKind::Property};
}
CompletionCandidate Member(const char* label, const char* type) {
  return {label, std::string("[成员] ") + label + " : " + type, label,
          CompletionKind::Member};
}

// Estimated advance width (dp) of one code point at 10sp.
float DetailCodePointWidth(char32_t cp) {
  if (cp < 0x80) {
    if (cp == ' ') return 2.8F;
    if ((cp >= '0' && cp <= '9') || (cp >= 'A' && cp <= 'Z') ||
        (cp >= 'a' && cp <= 'z')) {
      return 5.6F;
    }
    if (cp == '.' || cp == ',' || cp == ':' || cp == ';' || cp == '(' ||
        cp == ')' || cp == '[' || cp == ']' || cp == '\'' || cp == '!') {
      return 3.2F;
    }
    return 5.0F;
  }
  if (cp >= 0x300 && cp <= 0x36F) return 0.0F;  // combining marks
  // CJK / fullwidth / kana / hangul: one em at 10sp.
  if ((cp >= 0x1100 && cp <= 0x11FF) || (cp >= 0x2E80 && cp <= 0x9FFF) ||
      (cp >= 0xA000 && cp <= 0xA4CF) || (cp >= 0xAC00 && cp <= 0xD7A3) ||
      (cp >= 0xF900 && cp <= 0xFAFF) || (cp >= 0xFE30 && cp <= 0xFE6F) ||
      (cp >= 0xFF00 && cp <= 0xFF60) || (cp >= 0x20000 && cp <= 0x2FA1F)) {
    return 10.0F;
  }
  return 6.0F;  // other scripts / symbols / ellipsis
}

}  // namespace

std::string TruncateCompletionDetail(const std::string& detail,
                                     float max_width_dp) {
  // Decode UTF-8 code points with byte offsets; invalid bytes are
  // treated as single narrow units and never split.
  struct Unit { std::size_t begin; float width; };
  std::vector<Unit> units;
  for (std::size_t i = 0; i < detail.size();) {
    const auto lead = static_cast<unsigned char>(detail[i]);
    std::size_t len = 1;
    char32_t cp = lead;
    if ((lead & 0xE0) == 0xC0 && i + 1 < detail.size()) {
      len = 2;
      cp = ((lead & 0x1F) << 6) |
           (static_cast<unsigned char>(detail[i + 1]) & 0x3F);
    } else if ((lead & 0xF0) == 0xE0 && i + 2 < detail.size()) {
      len = 3;
      cp = ((lead & 0x0F) << 12) |
           ((static_cast<unsigned char>(detail[i + 1]) & 0x3F) << 6) |
           (static_cast<unsigned char>(detail[i + 2]) & 0x3F);
    } else if ((lead & 0xF8) == 0xF0 && i + 3 < detail.size()) {
      len = 4;
      cp = ((lead & 0x07) << 18) |
           ((static_cast<unsigned char>(detail[i + 1]) & 0x3F) << 12) |
           ((static_cast<unsigned char>(detail[i + 2]) & 0x3F) << 6) |
           (static_cast<unsigned char>(detail[i + 3]) & 0x3F);
    }
    units.push_back({i, DetailCodePointWidth(cp)});
    i += len;
  }
  float total = 0.0F;
  for (const auto& u : units) total += u.width;
  if (total <= max_width_dp) return detail;
  const float budget = max_width_dp - 6.0F;  // ellipsis advance
  // Cut on a unit boundary: begin of the first unit that did not fit.
  std::size_t cut = detail.size();
  float used = 0.0F;
  for (const auto& u : units) {
    if (used + u.width > budget) { cut = u.begin; break; }
    used += u.width;
  }
  return detail.substr(0, cut) + "…";
}

const std::vector<CompletionCandidate>& TieCompletionCandidates() {
  static const std::vector<CompletionCandidate> kCandidates = {
      // Structural snippets first (most useful on an empty line).
      Snippet("类", "类定义", "类 ${1:类名} : ${2:窗口}\n    $0\n结束 类"),
      Snippet("方法", "方法定义", "方法 ${1:方法名}()\n    $0\n结束 方法"),
      Snippet("事件", "事件定义", "事件 ${1:类名}:${2:创建完毕}()\n    $0\n结束 事件"),
      Snippet("如果", "条件分支", "如果 ${1:条件}\n    $0\n结束 如果"),
      Snippet("循环", "循环", "循环 ${1:条件}\n    $0\n结束 循环"),
      Snippet("变量", "变量声明", "变量 ${1:名称} : ${2:整数型} = $0"),
      // Keywords (same set as core/highlight.cpp).
      Kw("结束"), Kw("否则"), Kw("常量"), Kw("返回"), Kw("继承"), Kw("接口"),
      Kw("实现"), Kw("公开"), Kw("私有"), Kw("受保护"), Kw("静态"), Kw("异步"),
      Kw("等待"), Kw("真"), Kw("假"), Kw("空"), Kw("新建"), Kw("本对象"),
      Kw("父对象"), Kw("导入"), Kw("包"), Kw("枚举"), Kw("结构"), Kw("属性"),
      Kw("构造"), Kw("析构"), Kw("尝试"), Kw("捕获"), Kw("抛出"), Kw("切换"),
      Kw("情况"), Kw("默认"), Kw("跳出"), Kw("继续"), Kw("对于"), Kw("当"),
      Kw("并且"), Kw("或者"), Kw("非"), Kw("为"), Kw("在"), Kw("到"), Kw("从"),
      Kw("是"), Kw("不是"), Kw("定义"), Kw("声明"), Kw("外部"), Kw("只读"),
      Kw("重写"), Kw("虚拟"), Kw("抽象"), Kw("最终"), Kw("泛型"), Kw("类型"),
      Kw("对象"),
      // Common types.
      Type("整数型"), Type("长整数型"), Type("单精度小数型"), Type("双精度小数型"),
      Type("逻辑型"), Type("文本型"), Type("窗口"), Type("安卓窗口"),
      Type("安卓原生窗口"),
      // Basic-library entry points seen in the templates.
      Fn("弹出提示", "弹出提示(内容 : 对象)", "弹出提示($0)"),
      Fn("申请所有权限", "申请所有权限()", "申请所有权限()"),
      Fn("输出", "输出(内容 : 文本)", "控制台.输出($0)"),
      // Common members seen in templates (full symbol table is P3).
      Prop("长度", "整数"), Prop("宽度", "整数"), Prop("高度", "整数"),
      Member("可视", "组件可视状态"),
  };
  return kCandidates;
}

namespace {

// Syllables for one code point, or nullptr when not in the table
// (ASCII/digits in a label match themselves, handled by caller).
const char* PinyinReadings(char32_t cp) {
  const auto* begin = std::begin(kPinyinTable);
  const auto* end = std::end(kPinyinTable);
  const auto* it = std::lower_bound(
      begin, end, cp,
      [](const PinyinEntry& entry, char32_t value) { return entry.cp < value; });
  return it != end && it->cp == cp ? it->readings : nullptr;
}

struct LabelUnit {
  // Possible syllables (lowercase, views into the table); ASCII
  // letters/digits are a single one-character syllable.
  std::string_view syllables[4];
  int count = 0;
  char ascii = 0;
};

}  // namespace

bool TiePinyinMatch(const std::string& label, const std::string& prefix) {
  if (prefix.empty()) return false;
  std::string want;
  want.reserve(prefix.size());
  for (const char ch : prefix) {
    if (ch >= 'a' && ch <= 'z') {
      want += ch;
    } else if (ch >= 'A' && ch <= 'Z') {
      want += static_cast<char>(ch - 'A' + 'a');
    } else {
      return false;  // pinyin prefixes are letters only
    }
  }
  std::vector<LabelUnit> units;
  units.reserve(16);  // ascii syllable views point into units
  for (std::size_t i = 0; i < label.size();) {
    const auto b0 = static_cast<unsigned char>(label[i]);
    char32_t cp = b0;
    std::size_t len = 1;
    if (b0 >= 0xF0 && i + 3 < label.size()) {
      cp = ((b0 & 0x07) << 18) |
           ((static_cast<unsigned char>(label[i + 1]) & 0x3F) << 12) |
           ((static_cast<unsigned char>(label[i + 2]) & 0x3F) << 6) |
           (static_cast<unsigned char>(label[i + 3]) & 0x3F);
      len = 4;
    } else if (b0 >= 0xE0 && i + 2 < label.size()) {
      cp = ((b0 & 0x0F) << 12) |
           ((static_cast<unsigned char>(label[i + 1]) & 0x3F) << 6) |
           (static_cast<unsigned char>(label[i + 2]) & 0x3F);
      len = 3;
    } else if (b0 >= 0xC0 && i + 1 < label.size()) {
      cp = ((b0 & 0x1F) << 6) |
           (static_cast<unsigned char>(label[i + 1]) & 0x3F);
      len = 2;
    }
    i += len;
    LabelUnit unit;
    if (cp < 0x80) {
      char ch = static_cast<char>(cp);
      if (ch >= 'A' && ch <= 'Z') ch = static_cast<char>(ch - 'A' + 'a');
      if ((ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9')) {
        unit.ascii = ch;
        unit.syllables[unit.count++] = std::string_view(&unit.ascii, 1);
      }
    } else if (const char* readings = PinyinReadings(cp)) {
      const char* start = readings;
      for (const char* p = readings;; ++p) {
        if (*p == ' ' || *p == '\0') {
          if (p > start && unit.count < 4) {
            unit.syllables[unit.count++] =
                std::string_view(start, static_cast<std::size_t>(p - start));
          }
          start = p + 1;
          if (*p == '\0') break;
        }
      }
    }
    if (unit.count == 0) return false;  // unknown char: no match
    // Quick reject on the first unit before decoding the rest:
    // most labels in a rope-scale scan die here.
    if (units.empty()) {
      bool any = false;
      for (int s = 0; s < unit.count; ++s) {
        if (unit.syllables[s][0] == want[0]) any = true;
      }
      if (!any) return false;
    }
    units.push_back(unit);
    if (units.back().ascii) {
      units.back().syllables[0] =
          std::string_view(&units.back().ascii, 1);
    }
  }
  if (units.empty()) return false;
  // DP over (unit, want offset): each unit consumes either its
  // initial (1 letter, 首字母） or a prefix of one syllable （全拼，
  // partial syllable only as the tail). Memoized; label lengths
  // are tiny, so this stays well under the query budget.
  const std::size_t n = units.size();
  const std::size_t m = want.size();
  if (n > 32 || m > 64) return false;
  signed char memo[33][65];
  for (auto& row : memo) {
    for (signed char& cell : row) cell = -1;
  }
  std::function<bool(std::size_t, std::size_t)> match =
      [&](std::size_t unit, std::size_t pos) -> bool {
    if (pos == m) return true;
    if (unit == n) return false;
    signed char& slot = memo[unit][pos];
    if (slot >= 0) return slot != 0;
    bool ok = false;
    for (int s = 0; s < units[unit].count; ++s) {
      const std::string_view syllable = units[unit].syllables[s];
      // Initials: consume one letter.
      if (want[pos] == syllable[0] && match(unit + 1, pos + 1)) ok = true;
      // Full pinyin: consume the whole syllable, or the rest of
      // the prefix when it is a syllable prefix.
      const std::size_t rest = m - pos;
      const std::size_t take = std::min(rest, syllable.size());
      if (take > 1 && want.compare(pos, take, syllable.data(), take) == 0 &&
          (take == syllable.size() ? match(unit + 1, pos + take)
                                   : pos + take == m)) {
        ok = true;
      }
      if (ok) break;
    }
    slot = ok ? 1 : 0;
    return ok;
  };
  return match(0, 0);
}

std::vector<CompletionCandidate> FilterTieCompletions(const std::string& prefix) {
  std::vector<CompletionCandidate> out;
  for (const auto& candidate : TieCompletionCandidates()) {
    if (prefix.empty() || candidate.label.rfind(prefix, 0) == 0 ||
        TiePinyinMatch(candidate.label, prefix)) {
      out.push_back(candidate);
    }
  }
  return out;
}

namespace {

std::string Trim(const std::string& text) {
  const std::size_t begin = text.find_first_not_of(" \t\r");
  if (begin == std::string::npos) return {};
  const std::size_t end = text.find_last_not_of(" \t\r");
  return text.substr(begin, end - begin + 1);
}

// Identifier characters in .t sources: ASCII alnum/_ plus any
// non-ASCII (Chinese) bytes, matching the provider's word scan.
bool IsIdentByte(unsigned char c) {
  return c >= 0x80 || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
         (c >= '0' && c <= '9') || c == '_';
}

// Reads "<keyword> <name>" at the start of a trimmed line; returns
// the name and sets *rest to what follows it (trimmed).
std::string DeclName(const std::string& line, const char* keyword,
                     std::string* rest) {
  const std::string kw(keyword);
  if (line.rfind(kw, 0) != 0) return {};
  std::size_t pos = kw.size();
  if (pos >= line.size() ||
      (line[pos] != ' ' && line[pos] != '\t')) {
    return {};
  }
  while (pos < line.size() && (line[pos] == ' ' || line[pos] == '\t')) ++pos;
  const std::size_t begin = pos;
  while (pos < line.size() &&
         IsIdentByte(static_cast<unsigned char>(line[pos]))) {
    ++pos;
  }
  if (pos == begin) return {};
  if (rest) *rest = Trim(line.substr(pos));
  return line.substr(begin, pos - begin);
}

}  // namespace


namespace {

// Strips leading declaration modifiers （公开/私有/静态/异步/...).
std::string StripModifiers(std::string line) {
  static const char* kMods[] = {"公开", "私有", "受保护", "静态",
                                "异步", "只读", "重写", "虚拟",
                                "抽象", "最终", "外部"};
  bool again = true;
  while (again) {
    again = false;
    for (const char* mod : kMods) {
      const std::string m(mod);
      if (line.rfind(m, 0) == 0 && line.size() > m.size() &&
          (line[m.size()] == ' ' || line[m.size()] == '\t')) {
        line = Trim(line.substr(m.size()));
        again = true;
      }
    }
  }
  return line;
}

// Type name from a declaration tail: ": 类型 = 值" / ": 类型 //..".
std::string DeclType(const std::string& rest) {
  if (rest.empty() || rest[0] != ':') return {};
  std::string type = Trim(rest.substr(1));
  for (const char* cut : {"=", "//", "("}) {
    const std::size_t at = type.find(cut);
    if (at != std::string::npos) type = Trim(type.substr(0, at));
  }
  // Keep only the first identifier (drops [] / generic args tail).
  std::size_t n = 0;
  while (n < type.size() &&
         IsIdentByte(static_cast<unsigned char>(type[n]))) ++n;
  return type.substr(0, n);
}

// Inferred type from "= 新建 类型(...)" initializers.
std::string InferredType(const std::string& rest) {
  const std::size_t eq = rest.find('=');
  if (eq == std::string::npos) return {};
  const std::string init = Trim(rest.substr(eq + 1));
  if (init.rfind("新建", 0) != 0) return {};
  const std::string after = Trim(init.substr(6));  // 新建 = 6 bytes
  std::size_t n = 0;
  while (n < after.size() &&
         IsIdentByte(static_cast<unsigned char>(after[n]))) ++n;
  return after.substr(0, n);
}

std::vector<CompletionCandidate> ExtractImpl(const std::string& text,
                                             const std::string& source,
                                             bool include_locals) {
  std::vector<CompletionCandidate> out;
  const std::string suffix = source.empty() ? "" : "（" + source + "）";
  std::string current_class;
  bool current_class_global = false;
  bool pending_global_class = false;
  bool pending_static = false;
  bool in_code = false;
  bool in_method = false;
  std::istringstream lines(text);
  std::string raw;
  while (std::getline(lines, raw)) {
    std::string line = Trim(raw);
    if (in_code) {
      if (line == "@end") in_code = false;
      continue;
    }
    if (line == "@code" || line.rfind("@code ", 0) == 0 ||
        line.rfind("@code\t", 0) == 0) {
      in_code = true;
      continue;
    }
    if (line.rfind("@全局类", 0) == 0) pending_global_class = true;
    if (line.rfind("@静态", 0) == 0) pending_static = true;
    if (line.empty() || line.rfind("//", 0) == 0 || line[0] == '@') {
      continue;
    }
    if (line.rfind("静态", 0) == 0) pending_static = true;
    line = StripModifiers(line);
    std::string rest;
    if (const std::string name = DeclName(line, "类", &rest);
        !name.empty()) {
      current_class = name;
      current_class_global = pending_global_class;
      pending_global_class = false;
      in_method = false;
      CompletionCandidate c{name, "类型: " + name, name,
                            CompletionKind::TypeName};
      c.base = DeclType(rest);
      if (!c.base.empty()) c.detail += " : " + c.base;
      c.detail += suffix;
      out.push_back(std::move(c));
      continue;
    }
    if (line == "结束 类") {
      current_class.clear();
      current_class_global = false;
      in_method = false;
      continue;
    }
    if (line == "结束 方法" || line == "结束 事件") {
      in_method = false;
      continue;
    }
    bool matched = false;
    for (const char* keyword : {"方法", "事件"}) {
      const std::string name = DeclName(line, keyword, &rest);
      if (name.empty()) continue;
      in_method = true;
      std::string signature = name + rest;
      const std::size_t comment = signature.find("//");
      if (comment != std::string::npos) {
        signature = Trim(signature.substr(0, comment));
      }
      const bool has_params =
          rest.size() > 2 && rest[0] == '(' && rest[1] != ')';
      CompletionCandidate c{
          name,
          (current_class.empty() ? signature
                                 : current_class + "." + signature) +
              suffix,
          has_params ? name + "($0)" : name + "()",
          CompletionKind::Function};
      c.owner = current_class;
      c.global = current_class_global || pending_static;
      pending_static = false;
      // Return type: ") : 类型" tail.
      const std::size_t close = rest.rfind(')');
      if (close != std::string::npos) {
        c.value_type = DeclType(Trim(rest.substr(close + 1)));
      }
      out.push_back(c);
      // Parameters become locals (current file only).
      if (include_locals && has_params) {
        const std::size_t close_paren = rest.find(')');
        const std::string params =
            rest.substr(1, close_paren == std::string::npos
                               ? std::string::npos
                               : close_paren - 1);
        std::size_t at = 0;
        while (at < params.size()) {
          const std::size_t comma = params.find(',', at);
          const std::string one = Trim(params.substr(
              at, comma == std::string::npos ? std::string::npos
                                             : comma - at));
          at = comma == std::string::npos ? params.size() : comma + 1;
          if (one.empty()) continue;
          std::size_t n = 0;
          while (n < one.size() &&
                 IsIdentByte(static_cast<unsigned char>(one[n]))) ++n;
          if (n == 0) continue;
          const std::string pname = one.substr(0, n);
          const std::string ptype = DeclType(Trim(one.substr(n)));
          CompletionCandidate pc{pname,
                                 "[参数] " + pname +
                                     (ptype.empty() ? "" : " : " + ptype),
                                 pname, CompletionKind::Member};
          pc.owner = current_class;
          pc.value_type = ptype;
          out.push_back(std::move(pc));
        }
      }
      matched = true;
      break;
    }
    if (matched) continue;
    for (const char* keyword : {"属性", "变量", "常量"}) {
      const std::string name = DeclName(line, keyword, &rest);
      if (name.empty()) continue;
      const bool property = std::string(keyword) == "属性";
      const bool local = in_method && !property;
      if (!include_locals && (local || current_class.empty())) break;
      std::string type = DeclType(rest);
      if (type.empty()) type = InferredType(rest);
      CompletionCandidate c{
          name,
          std::string(property ? "[读] "
                      : local    ? "[变量] "
                                 : "[成员] ") +
              name + (type.empty() ? "" : " : " + type) + suffix,
          name,
          property ? CompletionKind::Property : CompletionKind::Member};
      c.owner = current_class;
      c.value_type = type;
      out.push_back(std::move(c));
      break;
    }
  }
  return out;
}

}  // namespace

std::vector<CompletionCandidate> ExtractTieSymbols(const std::string& text,
                                                   const std::string& source) {
  return ExtractImpl(text, source, false);
}

std::vector<CompletionCandidate> ExtractTieFileSymbols(
    const std::string& text, const std::string& source) {
  return ExtractImpl(text, source, true);
}

std::vector<std::pair<int, std::string>> TieClassSpans(
    const std::string& text) {
  std::vector<std::pair<int, std::string>> spans;
  std::istringstream lines(text);
  std::string raw;
  int line_no = 0;
  bool in_code = false;
  while (std::getline(lines, raw)) {
    const std::string line = StripModifiers(Trim(raw));
    if (in_code) {
      if (line == "@end") in_code = false;
    } else if (line == "@code" || line.rfind("@code ", 0) == 0) {
      in_code = true;
    } else {
      std::string rest;
      if (const std::string name = DeclName(line, "类", &rest);
          !name.empty()) {
        spans.push_back({line_no, name});
      } else if (line == "结束 类") {
        spans.push_back({line_no, ""});
      }
    }
    ++line_no;
  }
  return spans;
}

std::string EnclosingTieClass(
    const std::vector<std::pair<int, std::string>>& spans, int line) {
  std::string current;
  for (const auto& [at, name] : spans) {
    if (at > line) break;
    current = name;
  }
  return current;
}

// ---- Context index -------------------------------------------------

void TieCompletionIndex::Build(
    std::vector<CompletionCandidate> file_symbols,
    std::vector<CompletionCandidate> rope_symbols) {
  file_count_ = file_symbols.size();
  symbols_ = std::move(file_symbols);
  symbols_.insert(symbols_.end(),
                  std::make_move_iterator(rope_symbols.begin()),
                  std::make_move_iterator(rope_symbols.end()));
  by_owner_.clear();
  type_by_label_.clear();
  var_by_label_.clear();
  by_owner_.reserve(symbols_.size() / 4 + 16);
  for (int i = 0; i < static_cast<int>(symbols_.size()); ++i) {
    const CompletionCandidate& c = symbols_[i];
    if (!c.owner.empty() && c.kind != CompletionKind::TypeName) {
      by_owner_[c.owner].push_back(i);
    }
    if (c.kind == CompletionKind::TypeName) {
      type_by_label_.emplace(c.label, i);  // file types win (first)
    } else if (!c.value_type.empty() &&
               (c.kind == CompletionKind::Member ||
                c.kind == CompletionKind::Property)) {
      var_by_label_.emplace(c.label, i);
    }
  }
}

namespace {

bool StartsWith(const std::string& text, const std::string& prefix) {
  return prefix.empty() || text.rfind(prefix, 0) == 0 ||
         TiePinyinMatch(text, prefix);
}

// Trailing identifier chain "a.b.c" (prefix already stripped by the
// caller passing text before the prefix), split on '.'.
std::vector<std::string> ReceiverChain(const std::string& before) {
  std::vector<std::string> parts;
  std::size_t end = before.size();
  while (end > 0 && (before[end - 1] == ' ' || before[end - 1] == '\t')) {
    --end;
  }
  if (end == 0 || before[end - 1] != '.') return parts;
  --end;  // the dot
  while (end > 0) {
    // Skip a call's argument list: 设置文本(). -> 设置文本
    if (before[end - 1] == ')') {
      int depth = 0;
      while (end > 0) {
        --end;
        if (before[end] == ')') ++depth;
        if (before[end] == '(' && --depth == 0) break;
      }
    }
    std::size_t begin = end;
    while (begin > 0 &&
           IsIdentByte(static_cast<unsigned char>(before[begin - 1]))) {
      --begin;
    }
    if (begin == end) return {};
    parts.push_back(before.substr(begin, end - begin));
    if (begin == 0 || before[begin - 1] != '.') break;
    end = begin - 1;
  }
  std::reverse(parts.begin(), parts.end());
  return parts;
}

}  // namespace

TieCompletionIndex::Result TieCompletionIndex::Query(
    const std::string& before_caret, const std::string& prefix,
    const std::string& enclosing_class) const {
  Result result;
  const std::string head =
      before_caret.size() >= prefix.size()
          ? before_caret.substr(0, before_caret.size() - prefix.size())
          : before_caret;
  const std::string trimmed = Trim(head);

  auto push_unique = [&](std::vector<CompletionCandidate>& items,
                         const CompletionCandidate& c,
                         std::set<std::string>& seen) {
    if (c.label == prefix || !StartsWith(c.label, prefix)) return;
    if (seen.insert(c.label + "\n" + c.detail).second) items.push_back(c);
  };

  // Member context: receiver chain ending in '.'
  if (const std::vector<std::string> chain = ReceiverChain(head);
      !chain.empty()) {
    result.context = Context::Member;
    // Resolve the chain to a type: first element is a type, a
    // variable/property of known type, or 本对象; each next element
    // is a member whose declared/return type continues the chain.
    std::string type;
    const std::string& first = chain[0];
    if (first == "本对象") {
      type = enclosing_class;
    } else if (type_by_label_.count(first)) {
      type = first;
    } else if (const auto it = var_by_label_.find(first);
               it != var_by_label_.end()) {
      type = symbols_[it->second].value_type;
    }
    for (std::size_t i = 1; i < chain.size() && !type.empty(); ++i) {
      std::string next;
      std::string walk = type;
      for (int depth = 0; depth < 8 && !walk.empty() && next.empty();
           ++depth) {
        const auto owner_it = by_owner_.find(walk);
        if (owner_it != by_owner_.end()) {
          for (const int idx : owner_it->second) {
            if (symbols_[idx].label == chain[i]) {
              next = symbols_[idx].value_type;
              break;
            }
          }
        }
        const auto type_it = type_by_label_.find(walk);
        walk = type_it == type_by_label_.end()
                   ? ""
                   : symbols_[type_it->second].base;
      }
      type = next;
    }
    if (type.empty()) return result;  // unknown receiver: no noise
    std::set<std::string> seen;
    std::string walk = type;
    for (int depth = 0; depth < 8 && !walk.empty(); ++depth) {
      const auto owner_it = by_owner_.find(walk);
      if (owner_it != by_owner_.end()) {
        for (const int idx : owner_it->second) {
          push_unique(result.items, symbols_[idx], seen);
          if (result.items.size() >= 200) return result;
        }
      }
      const auto type_it = type_by_label_.find(walk);
      walk = type_it == type_by_label_.end()
                 ? ""
                 : symbols_[type_it->second].base;
    }
    return result;
  }

  // 结束 <prefix>: block keywords only.
  if (trimmed == "结束" ||
      (trimmed.rfind("结束", 0) == 0 && trimmed.size() > 6 &&
       (trimmed[6] == ' ' || trimmed[6] == '\t'))) {
    result.context = Context::EndBlock;
    for (const char* kw :
         {"类", "方法", "事件", "如果", "循环", "属性", "结构", "枚举"}) {
      if (StartsWith(kw, prefix) && prefix != kw) {
        result.items.push_back({kw, "关键字", kw,
                                CompletionKind::Keyword});
      }
    }
    return result;
  }

  // Type position: "变量/属性/常量/参数 x :" / "类 X :" / "新建".
  const bool type_position =
      (trimmed.size() >= 6 && trimmed.compare(trimmed.size() - 6, 6, "新建") == 0) ||
      (!trimmed.empty() && trimmed.back() == ':' &&
       (trimmed.rfind("变量", 0) != std::string::npos ||
        trimmed.rfind("属性", 0) != std::string::npos ||
        trimmed.rfind("常量", 0) != std::string::npos ||
        trimmed.rfind("类", 0) != std::string::npos ||
        trimmed.find('(') != std::string::npos));
  if (type_position) {
    result.context = Context::TypeOnly;
    std::set<std::string> seen;
    for (const CompletionCandidate& c : symbols_) {
      if (c.kind == CompletionKind::TypeName) {
        push_unique(result.items, c, seen);
      }
    }
    for (const CompletionCandidate& c : TieCompletionCandidates()) {
      if (c.kind == CompletionKind::TypeName) {
        push_unique(result.items, c, seen);
      }
    }
    return result;
  }

  // General: current-file symbols first (locals/params/methods/
  // classes), then rope types -- rope members stay behind '.' so
  // the window is not flooded with other classes' methods.
  std::set<std::string> seen;
  for (std::size_t i = 0; i < symbols_.size(); ++i) {
    const CompletionCandidate& c = symbols_[i];
    if (i >= file_count_ && c.kind != CompletionKind::TypeName &&
        !c.global) continue;
    push_unique(result.items, c, seen);
    if (result.items.size() >= 200) break;
  }
  return result;
}

std::vector<CompletionCandidate> ProjectTieLibCompletions(
    const std::string& project_path) {
  namespace fs = std::filesystem;
  std::vector<CompletionCandidate> out;
  std::set<std::string> seen;
  constexpr std::size_t kCap = 4000;
  for (const ProjectTieLibRef& ref : ListProjectTieLibs(project_path)) {
    if (!ref.enabled || !ref.present) continue;
    // Only 源代码/ feeds completion, the same layout every 绳包
    // （安卓/网页/Linux basic libraries, plugin SDK) uses; docs or
    // examples elsewhere in a package are never referenced.
    const fs::path source_dir =
        fs::path(project_path) / "绳包" / ref.name / "源代码";
    std::error_code ec;
    if (!fs::is_directory(source_dir, ec)) continue;
    std::vector<fs::path> files;
    for (const auto& entry :
         fs::recursive_directory_iterator(source_dir, ec)) {
      if (entry.is_regular_file(ec) &&
          entry.path().extension() == ".t") {
        files.push_back(entry.path());
      }
    }
    std::sort(files.begin(), files.end());
    for (const fs::path& file : files) {
      std::ifstream in(file, std::ios::binary);
      if (!in) continue;
      std::ostringstream buffer;
      buffer << in.rdbuf();
      for (CompletionCandidate& candidate :
           ExtractTieSymbols(buffer.str(), ref.name)) {
        const std::string key = candidate.label + "\n" + candidate.detail;
        if (!seen.insert(key).second) continue;
        out.push_back(std::move(candidate));
        if (out.size() >= kCap) return out;
      }
    }
  }
  return out;
}

}  // namespace tiehuxer::core
