#pragma once
// 转到定义/查找引用/重命名/代码重构 core (user 2026-12-19).
// Pure C++, host-tested. Built on the same declaration scan shape as
// completion (类/方法/事件/属性/变量/常量/参数/局部), plus positions.
// 绳包 definitions resolve for goto (read-only open) but rename and
// refactor never touch 绳包 files.
#include <string>
#include <vector>

namespace tiehuxer::core {

struct NavDef {
  std::string name;
  std::string owner;   // enclosing class, empty for types/top-level
  std::string kind;    // 类/方法/事件/属性/变量/常量/参数
  std::string file;    // absolute path (or caller-supplied id)
  int line = 0;        // 0-based
  int col = 0;         // byte column of the name in the line
  bool rope = false;   // inside 绳包 (read-only)
  std::string detail;  // declaration line, trimmed
  int scope_line = -1;  // enclosing 方法/事件 decl line for
                        // 参数/locals, -1 for class-level/top-level
};

struct NavRef {
  std::string file;
  int line = 0;
  int col = 0;  // byte column
  std::string text;  // trimmed line text
  bool is_def = false;
};

/// Definitions in one .t text (params/locals included).
std::vector<NavDef> ExtractNavDefs(const std::string& text,
                                   const std::string& file, bool rope);

/// All definitions visible from a project: project .t files outside
/// 绳包 (recursive, hidden dirs skipped) + enabled 绳包 源代码.
/// `overrides` maps path -> in-memory text for open documents.
std::vector<NavDef> ProjectNavDefs(
    const std::string& project_path,
    const std::vector<std::pair<std::string, std::string>>& overrides);

/// True when the word at byte column `word_col` in `line` sits in a
/// type position: base class (`类 X : 窗口`), declared type
/// (`变量 x : 窗口`, parameter type, return type) or `新建 窗口`.
/// Type positions resolve to class definitions only -- a same-named
/// parameter/member elsewhere must never win (user 2026-12-20:
/// goto on the base class 窗口 landed on a method parameter).
bool IsNavTypePosition(const std::string& line, std::size_t word_col);

/// Decl line of the 方法/事件 enclosing `line`, or -1.
int EnclosingNavScopeLine(const std::string& text, int line);

/// Resolve a use site. `receiver` is the identifier before '.' (empty
/// for unqualified), `enclosing_class` the class at the caret,
/// `current_file` preferred for locals, `type_position` restricts to
/// class definitions, `scope_line` is the enclosing 方法/事件 decl
/// line so parameters/locals only resolve inside their own scope.
/// Returns nullptr-ish empty (name empty) when unresolved.
NavDef ResolveNavDef(const std::vector<NavDef>& defs,
                     const std::string& word,
                     const std::string& receiver,
                     const std::string& enclosing_class,
                     const std::string& current_file,
                     bool type_position = false, int scope_line = -1);

/// Whole-word occurrences in one text, skipping // comments, string
/// literals ("..." and [[...]] long text) and @code blocks.
std::vector<NavRef> FindNavRefsInText(const std::string& text,
                                      const std::string& file,
                                      const std::string& word);

/// References across project files outside 绳包 (+ overrides).
std::vector<NavRef> ProjectNavRefs(
    const std::string& project_path, const std::string& word,
    const std::vector<std::pair<std::string, std::string>>& overrides);

bool IsValidNavName(const std::string& name, std::string* error);

/// Rename in one text; returns new text and occurrence count.
std::string RenameInText(const std::string& text, const std::string& old_name,
                         const std::string& new_name, int* count);

struct RenameFileResult {
  std::string file;
  std::string new_text;
  int count = 0;
};
/// Rename across project files outside 绳包. Files in `overrides`
/// use their in-memory text and are returned for the caller to apply
/// to open documents; other files are returned for writing. Nothing
/// is written here.
std::vector<RenameFileResult> ProjectRename(
    const std::string& project_path, const std::string& old_name,
    const std::string& new_name,
    const std::vector<std::pair<std::string, std::string>>& overrides);

/// Receiver identifier before the word at byte column `word_col` in
/// `line` ("设置.取文本" -> "设置", "a.b().c" -> "b", else "").
std::string NavReceiver(const std::string& line, std::size_t word_col);

/// Identifier range (UTF-16 columns, Lib-CodeEditor's column unit)
/// around UTF-16 column `utf16_col` in `line`: the word the column
/// sits in or directly after. When the column is on whitespace /
/// punctuation between words, the nearest identifier on the line
/// wins (long-press columns are approximate). Returns false when
/// the line has no identifier at all. The editor long-press menu
/// selects this range when there is no selection yet, so
/// `when.requires_selection` plugin items can appear and their
/// replace effects have a real target (2026-12-21: the menu opened
/// with an empty selection, so the example plugin item was
/// filtered out and its effect never ran).
bool WordRangeAtUtf16(const std::string& line, std::size_t utf16_col,
                      std::size_t* start_utf16, std::size_t* end_utf16,
                      std::string* word);

/// Extract-variable/constant edit for a selected expression on one
/// line: declaration inserted above with the line's indent.
/// Returns false when the selection is empty/multi-line.
bool ExtractVariableEdit(const std::string& line_text,
                         const std::string& selected, bool constant,
                         const std::string& name, std::string* decl_line);

/// Extract-method: wrap selected lines in 方法 name() ... 结束 方法
/// with base indent; caller replaces selection with "name()" and
/// inserts the block before 结束 类 (or at file end).
std::string ExtractMethodBlock(const std::string& selected,
                               const std::string& name,
                               const std::string& indent);

}  // namespace tiehuxer::core
