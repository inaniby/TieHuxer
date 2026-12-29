#pragma once

#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace tiehuxer::core {

enum class CompletionKind { Keyword, Snippet, TypeName, Function, Property, Member };

struct CompletionCandidate {
  std::string label;
  std::string detail;
  std::string insert_text;  // snippet syntax when kind == Snippet
  CompletionKind kind = CompletionKind::Keyword;
  // Context fields (empty for static candidates): owning class for
  // methods/properties/members, declared/inferred type of a
  // variable/property or a method's return type, base class of a
  // type. Member completion resolves receiver -> value_type ->
  // owner index, following base chains.
  std::string owner{};
  std::string value_type{};
  std::string base{};
  // @全局类 member / @静态 method: callable unqualified, so it
  // belongs in general completion, not only behind '.'.
  bool global = false;
};

/// Static .t completion candidates: language keywords, common type names,
/// a few basic-library entry points and structural snippets. This is a
/// local word list, not IDE-service completion (no symbol table yet).
const std::vector<CompletionCandidate>& TieCompletionCandidates();

/// Candidates whose label starts with `prefix` (UTF-8 byte prefix; Chinese
/// keywords match per character). Empty prefix returns all candidates.
std::vector<CompletionCandidate> FilterTieCompletions(const std::string& prefix);

/// Pinyin match for Chinese labels (user 2026-12-19): an all-ASCII
/// letter prefix matches by 首字母 initials or 全拼 full pinyin,
/// e.g. 调试输出 matches "tssc", "tiaoshishuchu" and partial
/// "tiaoshi"/"ts". Polyphonic characters match any reading
/// （调 tiao/diao). Non-ASCII or empty prefixes never match here;
/// callers keep the literal prefix test for those.
bool TiePinyinMatch(const std::string& label, const std::string& prefix);

/// Truncate a completion detail (副行） to a display-width budget in
/// dp at the renderer's 10sp detail size. Width is estimated per
/// code point (CJK/fullwidth = 10dp, ASCII by class), NOT by code
/// point count: the old 26-point cap cut ASCII-heavy details
/// （设置.取整数（键：文本型）…) visually short while all-CJK details
/// ran much longer before the ellipsis (user 2026-12-19). Default
/// budget = panel 300 - panel padding 8 - scrollbar 10 - row
/// padding 16 - icon 20 - gap 8 = 238, minus 2 safety.
std::string TruncateCompletionDetail(const std::string& detail,
                                     float max_width_dp = 236.0F);

/// Symbols declared in one .t source text （类/方法/事件/属性/变量/常量）,
/// for 绳包 completion association (user 2026-12-19: a 绳包's sources
/// feed 提示补全 the way the 安卓/网页/Linux basic-library 绳包 do in
/// the original, so whatever .t lives in an enabled 绳包 is referenced
/// by completion). `source` is the owning 绳包 name, carried in each
/// detail line. @code..@end Java fragments and // comments are
/// skipped; this is a declaration scan, not a full parse.
std::vector<CompletionCandidate> ExtractTieSymbols(const std::string& text,
                                                   const std::string& source);

/// All completion symbols from the project's enabled 绳包 references
/// (<project>/绳包/<name>/源代码/**/*.t, registry
/// 绳包/ scan + .cache disabled state; disabled excluded).
/// Deduplicated by label+detail, capped so a huge library cannot
/// flood the completion window.
std::vector<CompletionCandidate> ProjectTieLibCompletions(
    const std::string& project_path);

/// Current-file symbols: ExtractTieSymbols plus method parameters,
/// locals inside 方法/事件 bodies and top-level variables, with
/// owner/value_type/base filled for context resolution.
std::vector<CompletionCandidate> ExtractTieFileSymbols(
    const std::string& text, const std::string& source);

/// Indexed symbol table for millisecond context queries. Built once
/// per document revision / 绳包 stamp change (incremental: the
/// provider rebuilds only the side that changed), queried per
/// keystroke with hash lookups only -- no text rescans.
class TieCompletionIndex {
 public:
  void Build(std::vector<CompletionCandidate> file_symbols,
             std::vector<CompletionCandidate> rope_symbols);
  bool empty() const { return symbols_.empty(); }
  std::size_t size() const { return symbols_.size(); }

  enum class Context {
    General,  // merge with static/plugin tables, file symbols first
    Member,   // receiver. -- only that type's members (incl. base)
    TypeOnly, // after ':' in a declaration / 新建 -- types only
    EndBlock, // after 结束 -- block keywords only
  };
  struct Result {
    Context context = Context::General;
    std::vector<CompletionCandidate> items;
  };
  /// `before_caret` is the caret line's UTF-8 text left of the
  /// caret (prefix included); `enclosing_class` resolves 本对象.
  Result Query(const std::string& before_caret,
               const std::string& prefix,
               const std::string& enclosing_class) const;

 private:
  std::vector<CompletionCandidate> symbols_;
  std::size_t file_count_ = 0;
  std::unordered_map<std::string, std::vector<int>> by_owner_;
  std::unordered_map<std::string, int> type_by_label_;
  std::unordered_map<std::string, int> var_by_label_;
};

/// Class enclosing a zero-based line, from (line, class) spans
/// recorded while extracting file symbols; empty at top level.
std::string EnclosingTieClass(
    const std::vector<std::pair<int, std::string>>& spans, int line);
/// (line, class) spans for a document, for EnclosingTieClass.
std::vector<std::pair<int, std::string>> TieClassSpans(
    const std::string& text);

}  // namespace tiehuxer::core
