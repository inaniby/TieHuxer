#include "code_nav.h"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <set>
#include <sstream>

#include "tie_lib.h"

namespace tiehuxer::core {
namespace {

bool IsIdentByte(unsigned char c) {
  return c >= 0x80 || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
         (c >= '0' && c <= '9') || c == '_';
}
std::string Trim(const std::string& t) {
  const std::size_t b = t.find_first_not_of(" \t\r");
  if (b == std::string::npos) return {};
  const std::size_t e = t.find_last_not_of(" \t\r");
  return t.substr(b, e - b + 1);
}
std::vector<std::string> Lines(const std::string& text) {
  std::vector<std::string> out;
  std::istringstream in(text);
  std::string line;
  while (std::getline(in, line)) out.push_back(line);
  return out;
}
std::string StripModifiers(std::string line, std::size_t* stripped) {
  static const char* kMods[] = {"公开", "私有", "受保护", "静态",
                                "异步", "只读", "重写", "虚拟",
                                "抽象", "最终", "外部"};
  *stripped = 0;
  bool again = true;
  while (again) {
    again = false;
    for (const char* mod : kMods) {
      const std::string m(mod);
      if (line.rfind(m, 0) == 0 && line.size() > m.size() &&
          (line[m.size()] == ' ' || line[m.size()] == '\t')) {
        std::size_t n = m.size();
        while (n < line.size() && (line[n] == ' ' || line[n] == '\t')) ++n;
        *stripped += n;
        line = line.substr(n);
        again = true;
      }
    }
  }
  return line;
}
// "<kw> <name>" at line start; name byte offset within `line`.
std::string DeclName(const std::string& line, const char* kw,
                     std::size_t* name_off, std::string* rest) {
  const std::string k(kw);
  if (line.rfind(k, 0) != 0) return {};
  std::size_t pos = k.size();
  if (pos >= line.size() || (line[pos] != ' ' && line[pos] != '\t'))
    return {};
  while (pos < line.size() && (line[pos] == ' ' || line[pos] == '\t')) ++pos;
  const std::size_t begin = pos;
  while (pos < line.size() &&
         IsIdentByte(static_cast<unsigned char>(line[pos])))
    ++pos;
  if (pos == begin) return {};
  if (name_off) *name_off = begin;
  if (rest) *rest = Trim(line.substr(pos));
  return line.substr(begin, pos - begin);
}

// Mask comments/strings/@code with spaces (newlines kept) so word
// scans never match inside them. [[...]] long text may span lines.
std::string MaskNonCode(const std::string& text) {
  std::string out = text;
  const std::size_t n = text.size();
  auto blank = [&](std::size_t b, std::size_t e) {
    for (std::size_t i = b; i < e && i < n; ++i)
      if (out[i] != '\n') out[i] = ' ';
  };
  bool in_code = false;
  std::size_t i = 0;
  while (i < n) {
    const std::size_t line_begin = i;
    std::size_t line_end = text.find('\n', i);
    if (line_end == std::string::npos) line_end = n;
    const std::string trimmed = Trim(text.substr(i, line_end - i));
    if (in_code) {
      blank(line_begin, line_end);
      if (trimmed == "@end") in_code = false;
      i = line_end + 1;
      continue;
    }
    if (trimmed == "@code" || trimmed.rfind("@code ", 0) == 0) {
      blank(line_begin, line_end);
      in_code = true;
      i = line_end + 1;
      continue;
    }
    // Scan this line for strings/comments; [[ may run past EOL.
    std::size_t j = i;
    while (j < line_end) {
      if (text.compare(j, 2, "//") == 0) {
        blank(j, line_end);
        j = line_end;
      } else if (text.compare(j, 2, "[[") == 0) {
        const std::size_t close = text.find("]]", j + 2);
        const std::size_t end = close == std::string::npos ? n : close + 2;
        blank(j, end);
        // Resume scanning after the long text, possibly later line.
        i = end;
        j = end;
        line_end = text.find('\n', i);
        if (line_end == std::string::npos) line_end = n;
      } else if (text[j] == '"') {
        std::size_t k = j + 1;
        while (k < line_end && text[k] != '"') {
          if (text[k] == '\\' && k + 1 < line_end) ++k;
          ++k;
        }
        blank(j, std::min(k + 1, line_end));
        j = k + 1;
      } else {
        ++j;
      }
    }
    i = line_end + 1;
  }
  return out;
}

std::vector<std::string> ProjectTFiles(const std::string& project_path) {
  namespace fs = std::filesystem;
  std::vector<std::string> files;
  std::error_code ec;
  const fs::path root(project_path);
  if (!fs::is_directory(root, ec)) return files;
  for (auto it = fs::recursive_directory_iterator(root, ec);
       it != fs::recursive_directory_iterator(); it.increment(ec)) {
    const fs::path p = it->path();
    const std::string name = p.filename().string();
    if (it->is_directory(ec)) {
      // 绳包 is read-only territory; hidden/build dirs are not code.
      if (name == "绳包" || name == "build" ||
          (!name.empty() && name[0] == '.'))
        it.disable_recursion_pending();
      continue;
    }
    if (it->is_regular_file(ec) && p.extension() == ".t")
      files.push_back(p.string());
  }
  std::sort(files.begin(), files.end());
  return files;
}

std::string ReadFileText(const std::string& path) {
  std::ifstream in(path, std::ios::binary);
  if (!in) return {};
  std::ostringstream buf;
  buf << in.rdbuf();
  return buf.str();
}

const std::string* OverrideText(
    const std::vector<std::pair<std::string, std::string>>& overrides,
    const std::string& path) {
  for (const auto& [p, t] : overrides)
    if (p == path) return &t;
  return nullptr;
}

}  // namespace

std::vector<NavDef> ExtractNavDefs(const std::string& text,
                                   const std::string& file, bool rope) {
  std::vector<NavDef> out;
  std::string current_class;
  int current_scope = -1;  // enclosing 方法/事件 decl line
  bool in_code = false;
  const auto lines = Lines(text);
  for (int li = 0; li < static_cast<int>(lines.size()); ++li) {
    const std::string& raw = lines[li];
    const std::size_t indent = raw.find_first_not_of(" \t");
    std::string line = Trim(raw);
    if (in_code) {
      if (line == "@end") in_code = false;
      continue;
    }
    if (line == "@code" || line.rfind("@code ", 0) == 0) {
      in_code = true;
      continue;
    }
    if (line.empty() || line.rfind("//", 0) == 0 || line[0] == '@')
      continue;
    std::size_t stripped = 0;
    line = StripModifiers(line, &stripped);
    const int base_col =
        static_cast<int>((indent == std::string::npos ? 0 : indent) +
                         stripped);
    std::string rest;
    std::size_t off = 0;
    if (const std::string name = DeclName(line, "类", &off, &rest);
        !name.empty()) {
      current_class = name;
      current_scope = -1;
      out.push_back({name, "", "类", file, li,
                     base_col + static_cast<int>(off), rope, Trim(raw),
                     -1});
      continue;
    }
    if (line == "结束 类") {
      current_class.clear();
      current_scope = -1;
      continue;
    }
    if (line == "结束 方法" || line == "结束 事件") {
      current_scope = -1;
      continue;
    }
    bool matched = false;
    for (const char* kw : {"方法", "事件"}) {
      const std::string name = DeclName(line, kw, &off, &rest);
      if (name.empty()) continue;
      // 事件 类名:事件名() -- the event name follows the colon.
      std::string def_name = name;
      std::size_t def_off = off;
      if (std::string(kw) == "事件" && !rest.empty() && rest[0] == ':') {
        std::size_t p = 1;
        while (p < rest.size() && (rest[p] == ' ' || rest[p] == '\t')) ++p;
        std::size_t q = p;
        while (q < rest.size() &&
               IsIdentByte(static_cast<unsigned char>(rest[q])))
          ++q;
        if (q > p) {
          def_name = rest.substr(p, q - p);
          def_off = line.find(def_name, off + name.size());
        }
      }
      out.push_back({def_name, current_class, kw, file, li,
                     base_col + static_cast<int>(def_off), rope,
                     Trim(raw), -1});
      current_scope = li;
      // Parameters.
      const std::size_t open = line.find('(');
      const std::size_t close =
          open == std::string::npos ? std::string::npos
                                    : line.find(')', open);
      if (open != std::string::npos && close != std::string::npos &&
          close > open + 1) {
        std::size_t at = open + 1;
        while (at < close) {
          std::size_t comma = line.find(',', at);
          if (comma == std::string::npos || comma > close) comma = close;
          std::size_t b = at;
          while (b < comma && (line[b] == ' ' || line[b] == '\t')) ++b;
          std::size_t e = b;
          while (e < comma &&
                 IsIdentByte(static_cast<unsigned char>(line[e])))
            ++e;
          if (e > b)
            out.push_back({line.substr(b, e - b), current_class, "参数",
                           file, li, base_col + static_cast<int>(b), rope,
                           Trim(raw), li});
          at = comma + 1;
        }
      }
      matched = true;
      break;
    }
    if (matched) continue;
    for (const char* kw : {"属性", "变量", "常量"}) {
      const std::string name = DeclName(line, kw, &off, &rest);
      if (name.empty()) continue;
      out.push_back({name, current_class, kw, file, li,
                     base_col + static_cast<int>(off), rope, Trim(raw),
                     std::string(kw) == "属性" ? -1 : current_scope});
      break;
    }
  }
  return out;
}

std::vector<NavDef> ProjectNavDefs(
    const std::string& project_path,
    const std::vector<std::pair<std::string, std::string>>& overrides) {
  std::vector<NavDef> out;
  std::set<std::string> seen_files;
  for (const std::string& file : ProjectTFiles(project_path)) {
    seen_files.insert(file);
    const std::string* over = OverrideText(overrides, file);
    auto defs = ExtractNavDefs(over ? *over : ReadFileText(file), file,
                               false);
    out.insert(out.end(), defs.begin(), defs.end());
  }
  for (const auto& [path, text] : overrides) {
    if (!seen_files.count(path) &&
        !IsTieLibPath(project_path, path)) {
      auto defs = ExtractNavDefs(text, path, false);
      out.insert(out.end(), defs.begin(), defs.end());
    }
  }
  // Enabled 绳包 sources: goto targets (read-only).
  namespace fs = std::filesystem;
  for (const ProjectTieLibRef& ref : ListProjectTieLibs(project_path)) {
    if (!ref.enabled || !ref.present) continue;
    const fs::path dir =
        fs::path(project_path) / "绳包" / ref.name / "源代码";
    std::error_code ec;
    if (!fs::is_directory(dir, ec)) continue;
    std::vector<std::string> files;
    for (const auto& entry : fs::recursive_directory_iterator(dir, ec))
      if (entry.is_regular_file(ec) && entry.path().extension() == ".t")
        files.push_back(entry.path().string());
    std::sort(files.begin(), files.end());
    for (const std::string& file : files) {
      const std::string* over = OverrideText(overrides, file);
      auto defs = ExtractNavDefs(over ? *over : ReadFileText(file), file,
                                 true);
      out.insert(out.end(), defs.begin(), defs.end());
    }
  }
  return out;
}

bool IsNavTypePosition(const std::string& line, std::size_t word_col) {
  if (word_col > line.size()) return false;
  // Previous non-space byte and the identifier before it.
  std::size_t prev = word_col;
  while (prev > 0 && (line[prev - 1] == ' ' || line[prev - 1] == '\t'))
    --prev;
  if (prev == 0) return false;
  const std::string trimmed = Trim(line);
  auto starts_decl = [&](const char* kw) {
    std::size_t stripped = 0;
    const std::string body = StripModifiers(trimmed, &stripped);
    std::size_t off = 0;
    return !DeclName(body, kw, &off, nullptr).empty();
  };
  if (line[prev - 1] == ':') {
    // 事件 类名:事件名 -- after the colon is the event name, not a
    // type. 方法/事件 return type is `) : 类型`, handled below by
    // the ')' before the colon.
    if (starts_decl("事件")) {
      std::size_t p = prev - 1;
      while (p > 0 && (line[p - 1] == ' ' || line[p - 1] == '\t')) --p;
      if (p == 0 || line[p - 1] != ')') return false;
    }
    // 类 X : 基类 / 变量|常量|属性 x : 类型 / 方法 f(a : 类型) /
    // 方法 f() : 返回类型 -- colon-introduced type in a declaration.
    // A bare `x : y` elsewhere (label/ternary) is not a declaration.
    if (starts_decl("类") || starts_decl("变量") || starts_decl("常量") ||
        starts_decl("属性") || starts_decl("方法") || starts_decl("事件"))
      return true;
    return false;
  }
  // 新建 类型(...) / 新建 类型
  std::size_t begin = prev;
  while (begin > 0 &&
         IsIdentByte(static_cast<unsigned char>(line[begin - 1])))
    --begin;
  return line.substr(begin, prev - begin) == "新建";
}

int EnclosingNavScopeLine(const std::string& text, int line) {
  int scope = -1;
  bool in_code = false;
  const auto lines = Lines(text);
  for (int li = 0; li <= line && li < static_cast<int>(lines.size());
       ++li) {
    std::string body = Trim(lines[li]);
    if (in_code) {
      if (body == "@end") in_code = false;
      continue;
    }
    if (body == "@code" || body.rfind("@code ", 0) == 0) {
      in_code = true;
      continue;
    }
    if (body == "结束 方法" || body == "结束 事件" || body == "结束 类") {
      scope = -1;
      continue;
    }
    std::size_t stripped = 0;
    body = StripModifiers(body, &stripped);
    std::size_t off = 0;
    if (!DeclName(body, "方法", &off, nullptr).empty() ||
        !DeclName(body, "事件", &off, nullptr).empty())
      scope = li;
  }
  return scope;
}

NavDef ResolveNavDef(const std::vector<NavDef>& defs,
                     const std::string& word,
                     const std::string& receiver,
                     const std::string& enclosing_class,
                     const std::string& current_file,
                     bool type_position, int scope_line) {
  std::vector<const NavDef*> hits;
  for (const NavDef& d : defs)
    if (d.name == word) hits.push_back(&d);
  if (hits.empty()) return {};
  auto pick = [&](auto pred) -> const NavDef* {
    for (const NavDef* d : hits)
      if (pred(*d)) return d;
    return nullptr;
  };
  auto member = [](const NavDef& d) {
    return d.kind != "参数" && d.kind != "类" && d.scope_line < 0;
  };
  // Type position: class definitions only, never a same-named
  // parameter/member (user 2026-12-20 base-class 窗口 bug).
  if (type_position) {
    const NavDef* found =
        pick([&](const NavDef& d) {
          return d.kind == "类" && d.file == current_file;
        });
    if (!found)
      found = pick(
          [](const NavDef& d) { return d.kind == "类" && !d.rope; });
    if (!found)
      found = pick([](const NavDef& d) { return d.kind == "类"; });
    return found ? *found : NavDef{};
  }
  const NavDef* found = nullptr;
  if (!receiver.empty()) {
    const std::string owner =
        receiver == "本对象" ? enclosing_class : receiver;
    found = pick([&](const NavDef& d) {
      return member(d) && d.owner == owner;
    });
    if (!found && receiver != "本对象" && receiver != "父对象") {
      // Receiver is a variable: its declared type is the owner.
      // Prefer the in-scope/current-file declaration of the receiver.
      std::vector<const NavDef*> recv;
      for (const NavDef& d : defs)
        if (d.name == receiver &&
            (d.kind == "变量" || d.kind == "参数" || d.kind == "常量" ||
             d.kind == "属性"))
          recv.push_back(&d);
      std::stable_sort(recv.begin(), recv.end(),
                       [&](const NavDef* a, const NavDef* b) {
                         auto rank = [&](const NavDef* d) {
                           if (d->file == current_file &&
                               scope_line >= 0 &&
                               d->scope_line == scope_line)
                             return 0;
                           if (d->file == current_file) return 1;
                           return d->rope ? 3 : 2;
                         };
                         return rank(a) < rank(b);
                       });
      for (const NavDef* d : recv) {
        const std::size_t colon = d->detail.find(':');
        if (colon == std::string::npos) continue;
        const std::string type = Trim(d->detail.substr(colon + 1));
        std::size_t n = 0;
        while (n < type.size() &&
               IsIdentByte(static_cast<unsigned char>(type[n])))
          ++n;
        const std::string type_name = type.substr(0, n);
        if (type_name.empty()) continue;
        found = pick([&](const NavDef& m) {
          return member(m) && m.owner == type_name;
        });
        if (found) break;
      }
    }
    if (!found) {
      // Receiver names a known class but has no such member: do not
      // fall through to a same-named member of another class.
      for (const NavDef& d : defs)
        if (d.kind == "类" && d.name == receiver) return {};
      if (receiver == "本对象") return {};
      // Unknown receiver (untyped variable): fall through to the
      // unqualified rules below, parameters still excluded.
    } else {
      return *found;
    }
  }
  // In-scope parameter/local shadows members and classes.
  if (scope_line >= 0)
    found = pick([&](const NavDef& d) {
      return d.file == current_file && d.scope_line == scope_line &&
             (d.kind == "参数" || d.kind == "变量" || d.kind == "常量");
    });
  // Enclosing-class member (never another method's parameter).
  if (!found && !enclosing_class.empty())
    found = pick([&](const NavDef& d) {
      return member(d) && d.owner == enclosing_class;
    });
  // Class definition beats same-named members/parameters elsewhere
  // (constructor / type use without detected type position).
  if (!found)
    found = pick([&](const NavDef& d) {
      return d.kind == "类" && d.file == current_file;
    });
  if (!found)
    found = pick(
        [](const NavDef& d) { return d.kind == "类" && !d.rope; });
  if (!found)
    found = pick([](const NavDef& d) { return d.kind == "类"; });
  // Scope unknown (legacy callers): current-file locals only.
  if (!found && scope_line < 0)
    found = pick([&](const NavDef& d) {
      return d.file == current_file &&
             (d.kind == "变量" || d.kind == "参数" || d.kind == "常量");
    });
  if (!found)
    found = pick([&](const NavDef& d) { return !d.rope && member(d); });
  if (!found) found = pick([&](const NavDef& d) { return member(d); });
  // A parameter/local of another scope or file is never a target.
  return found ? *found : NavDef{};
}

std::vector<NavRef> FindNavRefsInText(const std::string& text,
                                      const std::string& file,
                                      const std::string& word) {
  std::vector<NavRef> out;
  if (word.empty()) return out;
  const std::string masked = MaskNonCode(text);
  const auto lines = Lines(text);
  const auto masked_lines = Lines(masked);
  // Definition positions in this file, to flag is_def.
  std::set<std::pair<int, int>> def_at;
  for (const NavDef& d : ExtractNavDefs(text, file, false))
    if (d.name == word) def_at.insert({d.line, d.col});
  for (int li = 0; li < static_cast<int>(masked_lines.size()); ++li) {
    const std::string& line = masked_lines[li];
    std::size_t at = 0;
    while ((at = line.find(word, at)) != std::string::npos) {
      const bool left_ok =
          at == 0 ||
          !IsIdentByte(static_cast<unsigned char>(line[at - 1]));
      const std::size_t after = at + word.size();
      const bool right_ok =
          after >= line.size() ||
          !IsIdentByte(static_cast<unsigned char>(line[after]));
      if (left_ok && right_ok) {
        out.push_back({file, li, static_cast<int>(at),
                       li < static_cast<int>(lines.size())
                           ? Trim(lines[li])
                           : "",
                       def_at.count({li, static_cast<int>(at)}) > 0});
      }
      at = after;
    }
  }
  return out;
}

std::vector<NavRef> ProjectNavRefs(
    const std::string& project_path, const std::string& word,
    const std::vector<std::pair<std::string, std::string>>& overrides) {
  std::vector<NavRef> out;
  std::set<std::string> seen;
  for (const std::string& file : ProjectTFiles(project_path)) {
    seen.insert(file);
    const std::string* over = OverrideText(overrides, file);
    auto refs = FindNavRefsInText(over ? *over : ReadFileText(file),
                                  file, word);
    out.insert(out.end(), refs.begin(), refs.end());
  }
  for (const auto& [path, text] : overrides) {
    if (seen.count(path) || IsTieLibPath(project_path, path)) continue;
    auto refs = FindNavRefsInText(text, path, word);
    out.insert(out.end(), refs.begin(), refs.end());
  }
  return out;
}

bool IsValidNavName(const std::string& name, std::string* error) {
  static const std::set<std::string> kKeywords = {
      "类", "方法", "事件", "变量", "常量", "属性", "结束", "如果",
      "否则", "循环", "返回", "新建", "本对象", "父对象", "真", "假",
      "空", "公开", "私有", "静态", "异步", "等待", "尝试", "捕获"};
  if (name.empty()) {
    if (error) *error = "名称不能为空";
    return false;
  }
  for (unsigned char c : name) {
    if (!IsIdentByte(c)) {
      if (error) *error = "名称只能含汉字/字母/数字/下划线";
      return false;
    }
  }
  if (name[0] >= '0' && name[0] <= '9') {
    if (error) *error = "名称不能以数字开头";
    return false;
  }
  if (kKeywords.count(name)) {
    if (error) *error = "名称不能是关键字：" + name;
    return false;
  }
  return true;
}

std::string RenameInText(const std::string& text,
                         const std::string& old_name,
                         const std::string& new_name, int* count) {
  const auto refs = FindNavRefsInText(text, "", old_name);
  if (count) *count = static_cast<int>(refs.size());
  if (refs.empty()) return text;
  const auto lines = Lines(text);
  std::vector<std::string> out_lines = lines;
  // Apply right-to-left per line so columns stay valid.
  std::vector<NavRef> sorted = refs;
  std::sort(sorted.begin(), sorted.end(),
            [](const NavRef& a, const NavRef& b) {
              return a.line != b.line ? a.line > b.line : a.col > b.col;
            });
  for (const NavRef& r : sorted) {
    if (r.line < 0 || r.line >= static_cast<int>(out_lines.size()))
      continue;
    out_lines[r.line].replace(static_cast<std::size_t>(r.col),
                              old_name.size(), new_name);
  }
  std::string out;
  for (std::size_t i = 0; i < out_lines.size(); ++i) {
    if (i) out += '\n';
    out += out_lines[i];
  }
  if (!text.empty() && text.back() == '\n') out += '\n';
  return out;
}

std::vector<RenameFileResult> ProjectRename(
    const std::string& project_path, const std::string& old_name,
    const std::string& new_name,
    const std::vector<std::pair<std::string, std::string>>& overrides) {
  std::vector<RenameFileResult> out;
  std::set<std::string> seen;
  auto handle = [&](const std::string& file, const std::string& text) {
    int count = 0;
    std::string renamed = RenameInText(text, old_name, new_name, &count);
    if (count > 0) out.push_back({file, std::move(renamed), count});
  };
  for (const std::string& file : ProjectTFiles(project_path)) {
    seen.insert(file);
    const std::string* over = OverrideText(overrides, file);
    handle(file, over ? *over : ReadFileText(file));
  }
  for (const auto& [path, text] : overrides) {
    if (seen.count(path) || IsTieLibPath(project_path, path)) continue;
    handle(path, text);
  }
  return out;
}

std::string NavReceiver(const std::string& line, std::size_t word_col) {
  std::size_t end = std::min(word_col, line.size());
  while (end > 0 && (line[end - 1] == ' ' || line[end - 1] == '\t')) --end;
  if (end == 0 || line[end - 1] != '.') return {};
  --end;
  if (end > 0 && line[end - 1] == ')') {
    int depth = 0;
    while (end > 0) {
      --end;
      if (line[end] == ')') ++depth;
      if (line[end] == '(' && --depth == 0) break;
    }
  }
  std::size_t begin = end;
  while (begin > 0 &&
         IsIdentByte(static_cast<unsigned char>(line[begin - 1])))
    --begin;
  return line.substr(begin, end - begin);
}

bool WordRangeAtUtf16(const std::string& line, std::size_t utf16_col,
                      std::size_t* start_utf16, std::size_t* end_utf16,
                      std::string* word) {
  auto utf8_len = [](unsigned char b) -> std::size_t {
    return b >= 0xF0 ? 4 : b >= 0xE0 ? 3 : b >= 0xC0 ? 2 : 1;
  };
  // UTF-16 column -> byte column (clamped to the line).
  std::size_t byte_col = line.size();
  {
    std::size_t col = 0;
    for (std::size_t i = 0; i < line.size();) {
      if (col >= utf16_col) {
        byte_col = i;
        break;
      }
      const std::size_t len = utf8_len(static_cast<unsigned char>(line[i]));
      col += len == 4 ? 2 : 1;
      i += len;
      if (col >= utf16_col) byte_col = i;
    }
  }
  // Identifier containing or directly before byte_col, else nearest.
  std::size_t best_b = std::string::npos, best_e = 0;
  std::size_t best_dist = std::string::npos;
  for (std::size_t i = 0; i < line.size();) {
    if (!IsIdentByte(static_cast<unsigned char>(line[i]))) {
      ++i;
      continue;
    }
    std::size_t j = i;
    while (j < line.size() &&
           IsIdentByte(static_cast<unsigned char>(line[j]))) {
      ++j;
    }
    const std::size_t dist =
        byte_col < i ? i - byte_col : (byte_col > j ? byte_col - j : 0);
    if (dist < best_dist) {
      best_dist = dist;
      best_b = i;
      best_e = j;
      if (dist == 0) break;
    }
    i = j;
  }
  if (best_b == std::string::npos) return false;
  auto to_utf16 = [&](std::size_t byte_off) {
    std::size_t col = 0;
    for (std::size_t i = 0; i < byte_off && i < line.size();) {
      const std::size_t len = utf8_len(static_cast<unsigned char>(line[i]));
      col += len == 4 ? 2 : 1;
      i += len;
    }
    return col;
  };
  *start_utf16 = to_utf16(best_b);
  *end_utf16 = to_utf16(best_e);
  *word = line.substr(best_b, best_e - best_b);
  return true;
}

bool ExtractVariableEdit(const std::string& line_text,
                         const std::string& selected, bool constant,
                         const std::string& name, std::string* decl_line) {
  const std::string expr = Trim(selected);
  if (expr.empty() || expr.find('\n') != std::string::npos) return false;
  std::size_t indent_len = 0;
  while (indent_len < line_text.size() &&
         (line_text[indent_len] == ' ' || line_text[indent_len] == '\t'))
    ++indent_len;
  *decl_line = line_text.substr(0, indent_len) +
               (constant ? "常量 " : "变量 ") + name + " = " + expr;
  return true;
}

std::string ExtractMethodBlock(const std::string& selected,
                               const std::string& name,
                               const std::string& indent) {
  std::string body = selected;
  while (!body.empty() && (body.back() == '\n' || body.back() == '\r'))
    body.pop_back();
  return indent + "方法 " + name + "()\n" + body + "\n" + indent +
         "结束 方法\n";
}

}  // namespace tiehuxer::core
