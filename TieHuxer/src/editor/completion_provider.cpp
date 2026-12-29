#include "completion_provider.h"

#include <huxerui/task.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "../core/completion.h"
#include "../core/tie_lib.h"

namespace tiehuxer::editor {
namespace {

namespace ce = huxerui::codeeditor;

struct CodePoint {
  char32_t cp;
  std::size_t utf8_offset;
  std::size_t utf8_length;
  std::size_t utf16_offset;
};

std::vector<CodePoint> DecodeUtf8(const std::string& text) {
  std::vector<CodePoint> out;
  std::size_t utf16 = 0;
  for (std::size_t i = 0; i < text.size();) {
    const auto b0 = static_cast<unsigned char>(text[i]);
    char32_t cp = 0xFFFD;
    std::size_t len = 1;
    if (b0 < 0x80) {
      cp = b0;
    } else if ((b0 & 0xE0) == 0xC0 && i + 1 < text.size()) {
      cp = ((b0 & 0x1F) << 6) | (static_cast<unsigned char>(text[i + 1]) & 0x3F);
      len = 2;
    } else if ((b0 & 0xF0) == 0xE0 && i + 2 < text.size()) {
      cp = ((b0 & 0x0F) << 12) |
           ((static_cast<unsigned char>(text[i + 1]) & 0x3F) << 6) |
           (static_cast<unsigned char>(text[i + 2]) & 0x3F);
      len = 3;
    } else if ((b0 & 0xF8) == 0xF0 && i + 3 < text.size()) {
      cp = ((b0 & 0x07) << 18) |
           ((static_cast<unsigned char>(text[i + 1]) & 0x3F) << 12) |
           ((static_cast<unsigned char>(text[i + 2]) & 0x3F) << 6) |
           (static_cast<unsigned char>(text[i + 3]) & 0x3F);
      len = 4;
    }
    out.push_back({cp, i, len, utf16});
    utf16 += cp > 0xFFFF ? 2 : 1;
    i += len;
  }
  return out;
}

bool IsWordChar(char32_t cp) {
  return cp >= 0x80 || (cp >= 'a' && cp <= 'z') || (cp >= 'A' && cp <= 'Z') ||
         (cp >= '0' && cp <= '9') || cp == '_' || cp == '$';
}

ce::CompletionItemKind MapKind(core::CompletionKind kind) {
  switch (kind) {
    case core::CompletionKind::Keyword: return ce::CompletionItemKind::Keyword;
    case core::CompletionKind::Snippet: return ce::CompletionItemKind::Snippet;
    case core::CompletionKind::TypeName: return ce::CompletionItemKind::Class;
    case core::CompletionKind::Function: return ce::CompletionItemKind::Function;
    case core::CompletionKind::Property: return ce::CompletionItemKind::Property;
    case core::CompletionKind::Member: return ce::CompletionItemKind::Variable;
  }
  return ce::CompletionItemKind::Text;
}

// Registry kind strings (PLUGIN-INTERFACES §8: keyword/snippet/type/
// function/property/member) to editor kinds; unknown kinds render as
// plain text rather than failing the whole completion window.
ce::CompletionItemKind MapKindName(const std::string& kind) {
  if (kind == "keyword") return ce::CompletionItemKind::Keyword;
  if (kind == "snippet") return ce::CompletionItemKind::Snippet;
  if (kind == "type" || kind == "class") return ce::CompletionItemKind::Class;
  if (kind == "interface") return ce::CompletionItemKind::Interface;
  if (kind == "function") return ce::CompletionItemKind::Function;
  if (kind == "property") return ce::CompletionItemKind::Property;
  if (kind == "member" || kind == "variable") {
    return ce::CompletionItemKind::Variable;
  }
  return ce::CompletionItemKind::Text;
}

std::uint64_t FnvMix(std::uint64_t hash, std::string_view bytes) {
  for (const unsigned char ch : bytes) {
    hash = (hash ^ ch) * 1099511628211ULL;
  }
  return hash;
}

std::uint64_t FnvMixU64(std::uint64_t hash, std::uint64_t value) {
  for (int i = 0; i < 8; ++i) {
    hash = (hash ^ (value & 0xFF)) * 1099511628211ULL;
    value >>= 8;
  }
  return hash;
}

// Cheap "did the document change" fingerprint: byte length + line
// count + a few sampled lines (column-capped slices, so a huge
// single line is not copied whole) + the caret line the request
// already carries. This replaces the old per-request GetText()
// full copy + FNV over the whole text. Tradeoff, deliberately
// accepted: a same-byte-length edit confined to an unsampled line
// (and not the caret line) is missed until some later edit moves
// the length, line count, a sampled line or the caret line --
// typing, paste, undo and declaration edits all move at least one
// of those in practice, and the alternative (full copy + hash on
// every request) is what the P1 audit flagged. There is no exact
// cheap signal to use instead: CompletionContext/Document expose
// no revision, and CreateSnapshot() identity is per-capture.
std::uint64_t DocumentFingerprint(const ce::Document& document,
                                  std::string_view caret_line) {
  std::uint64_t hash = 1469598103934665603ULL;
  hash = FnvMixU64(hash, document.GetByteLength());
  const std::size_t lines = document.GetLineCount();
  hash = FnvMixU64(hash, lines);
  if (lines > 0) {
    std::size_t sampled[4] = {0, lines / 3, (2 * lines) / 3, lines - 1};
    std::sort(std::begin(sampled), std::end(sampled));
    std::size_t previous = lines;  // sentinel: no line sampled yet
    for (const std::size_t line : sampled) {
      if (line == previous) continue;
      previous = line;
      hash = FnvMixU64(hash, line);
      hash = FnvMixU64(hash, document.GetLineColumns(line));
      hash = FnvMix(hash, document.GetLineSlice(line, 0, 256));
    }
  }
  hash = FnvMixU64(hash, caret_line.size());
  if (caret_line.size() <= 8192) {
    hash = FnvMix(hash, caret_line);
  } else {
    hash = FnvMix(hash, caret_line.substr(0, 4096));
    hash = FnvMix(hash, caret_line.substr(caret_line.size() - 4096));
  }
  return hash;
}

bool CandidatesEqual(const std::vector<core::CompletionCandidate>& a,
                     const std::vector<core::CompletionCandidate>& b) {
  if (a.size() != b.size()) return false;
  for (std::size_t i = 0; i < a.size(); ++i) {
    const core::CompletionCandidate& x = a[i];
    const core::CompletionCandidate& y = b[i];
    if (x.label != y.label || x.detail != y.detail ||
        x.insert_text != y.insert_text || x.kind != y.kind ||
        x.owner != y.owner || x.value_type != y.value_type ||
        x.base != y.base || x.global != y.global) {
      return false;
    }
  }
  return true;
}

// "size:mtime" for a file, ":mtime" for a directory, ":-" when the
// path cannot be stat'ed (missing registry / not-yet-materialized
// 绳包), so appearance/disappearance moves the stamp.
std::string StatStamp(const std::filesystem::path& path, bool with_size) {
  namespace fs = std::filesystem;
  std::error_code ec;
  std::string stamp;
  if (with_size) stamp += std::to_string(fs::file_size(path, ec));
  stamp += ":";
  const auto mtime = fs::last_write_time(path, ec);
  stamp += ec ? "-" : std::to_string(static_cast<long long>(
                          mtime.time_since_epoch().count()));
  return stamp;
}

}  // namespace

bool TieCompletionProvider::IsTriggerCharacter(std::string_view character) const {
  if (character.empty()) return false;
  const auto first = static_cast<unsigned char>(character.front());
  return first >= 0x80 || character == "." ||
         (first >= 'a' && first <= 'z') || (first >= 'A' && first <= 'Z');
}


const std::vector<core::CompletionCandidate>&
TieCompletionProvider::RopeCandidates() {
  if (project_path_.empty()) {
    rope_cache_.clear();
    return rope_cache_;
  }
  const auto now = std::chrono::steady_clock::now();
  if (!rope_stamp_.empty() &&
      now - rope_checked_ < std::chrono::seconds(2)) {
    return rope_cache_;
  }
  rope_checked_ = now;
  namespace fs = std::filesystem;
  const fs::path project(project_path_);
  const fs::path registry = project / ".cache" / "tiehuxer-libs.json";
  // Cheap stamp (P1): stat only -- the registry file (enable/
  // disable state), the 绳包 root (lib added/removed) and each
  // known enabled lib's directories. Directory mtime moves when a
  // direct child is added/removed/renamed (lib.json appearing,
  // 源代码 appearing, a top-level source file added), but NOT when
  // a deep file's contents are edited in place. That gap is the
  // accepted tradeoff: 绳包 sources are read-only in the editor,
  // link/unlink/enable all rewrite the registry or the root, and
  // the deep-scan backstop below bounds any missed deep edit to
  // one backstop interval instead of rescanning the whole source
  // tree (recursive stat of every file) every couple of seconds
  // as before.
  std::string cheap = project_path_ + "|" + StatStamp(registry, true) +
                      "|" + StatStamp(project / "绳包", false);
  for (const std::string& name : rope_lib_names_) {
    cheap += "|" + name + ":" +
             StatStamp(project / "绳包" / name, false) + ":" +
             StatStamp(project / "绳包" / name / "源代码", false);
  }
  constexpr auto kDeepBackstop = std::chrono::seconds(60);
  if (!rope_stamp_.empty() && cheap == rope_cheap_stamp_ &&
      now - rope_deep_checked_ < kDeepBackstop) {
    return rope_cache_;
  }
  rope_cheap_stamp_ = cheap;
  rope_deep_checked_ = now;
  // Deep stamp: registry file + every enabled lib's source tree
  // shape, so materializing/enabling/editing a 绳包 rescans, while
  // steady-state typing never walks the tree.
  std::string stamp = project_path_ + "|" + StatStamp(registry, true);
  std::error_code ec;
  std::vector<std::string> lib_names;
  for (const core::ProjectTieLibRef& ref :
       core::ListProjectTieLibs(project_path_)) {
    if (!ref.enabled || !ref.present) continue;
    lib_names.push_back(ref.name);
    const fs::path dir = project / "绳包" / ref.name / "源代码";
    std::size_t files = 0;
    std::uintmax_t bytes = 0;
    long long newest = 0;
    for (const auto& entry : fs::recursive_directory_iterator(dir, ec)) {
      if (!entry.is_regular_file(ec)) continue;
      ++files;
      bytes += entry.file_size(ec);
      const long long mtime = static_cast<long long>(
          entry.last_write_time(ec).time_since_epoch().count());
      if (mtime > newest) newest = mtime;
    }
    stamp += "|" + ref.name + ":" + std::to_string(files) + ":" +
             std::to_string(bytes) + ":" + std::to_string(newest);
  }
  // Refresh the cheap stamp's lib set from this deep scan; if it
  // changed, the stored cheap stamp was built from the old set, so
  // rebuild it now -- otherwise the next cheap check would see a
  // spurious mismatch and deep-scan again immediately.
  if (lib_names != rope_lib_names_) {
    rope_lib_names_ = lib_names;
    rope_cheap_stamp_ = project_path_ + "|" +
                        StatStamp(registry, true) + "|" +
                        StatStamp(project / "绳包", false);
    for (const std::string& name : rope_lib_names_) {
      rope_cheap_stamp_ +=
          "|" + name + ":" + StatStamp(project / "绳包" / name, false) +
          ":" + StatStamp(project / "绳包" / name / "源代码", false);
    }
  }
  if (stamp != rope_stamp_) {
    rope_stamp_ = stamp;
    rope_cache_ = core::ProjectTieLibCompletions(project_path_);
  }
  return rope_cache_;
}

huxerui::Task<ce::CompletionResult> TieCompletionProvider::ProvideCompletions(
    ce::CompletionContext context) {
  const auto points = DecodeUtf8(context.line_text);
  const std::size_t caret = context.cursor_position.column;
  std::string prefix;
  std::size_t start_column = caret;
  std::size_t caret_byte = context.line_text.size();
  for (const CodePoint& point : points) {
    if (point.utf16_offset >= caret) {
      caret_byte = point.utf8_offset;
      break;
    }
    if (!IsWordChar(point.cp)) {
      prefix.clear();
      start_column = caret;
      continue;
    }
    if (prefix.empty()) start_column = point.utf16_offset;
    prefix.append(context.line_text, point.utf8_offset, point.utf8_length);
  }
  const std::string before_caret = context.line_text.substr(0, caret_byte);
  const bool member_dot =
      before_caret.size() > prefix.size() &&
      before_caret[before_caret.size() - prefix.size() - 1] == '.';
  if (prefix.empty() && !member_dot &&
      context.trigger_kind != ce::CompletionTriggerKind::Invoked) {
    co_return ce::CompletionResult{{}, true};
  }
  const ce::TextRange replacement{
      {context.cursor_position.line, start_column}, context.cursor_position};
  std::vector<ce::CompletionItem> items;
  auto push = [&](const std::string& label, const std::string& detail,
                  const std::string& insert, ce::CompletionItemKind kind,
                  std::set<std::string>& seen) {
    if (label == prefix) return;
    if (!seen.insert(label + "\n" + detail).second) return;
    // Lib-CodeEditor sorts the merged list by sort_key, falling
    // back to label when empty (providers.h). Leaving it empty
    // re-sorted every candidate by label bytes and buried the
    // intended context -> builtin -> plugin-static -> plugin-
    // dynamic order: on device 示例静态符号 fell below the
    // completion window's visible rows while 示例动态补全 (label
    // sorts earlier) showed (2026-12-21). A zero-padded sequence
    // sort_key preserves push order in the window.
    std::string sort_key = std::to_string(items.size());
    sort_key.insert(0, 6 - std::min<std::size_t>(6, sort_key.size()),
                    '0');
    items.push_back({
        .label = label,
        .detail = detail,
        .insert_text_format =
            insert.find('$') != std::string::npos
                ? ce::InsertTextFormat::Snippet
                : ce::InsertTextFormat::PlainText,
        .text_edit = ce::TextEdit{replacement, insert},
        .filter_text = label,
        .sort_key = sort_key,
        .kind = kind,
    });
  };

  // Refresh the file side only when the document fingerprint moved
  // (>1MiB documents skip file symbols so a huge file never stalls
  // the completion window). An unchanged fingerprint -- invoked /
  // retriggered completion with no edit since the last request --
  // pays neither the GetText() copy nor a re-extract; a changed
  // fingerprint re-extracts, but the index rebuild below is gated
  // on the extracted symbols actually differing, so typing inside
  // a method body no longer copies every 绳包 candidate into a
  // fresh index per keystroke.
  if (has_document_) {
    // Byte-length gate before the copy: a >1MiB document must not
    // pay a full-text GetText() on every completion request just
    // to be skipped (large-file round 2026-12-20).
    if (document_.GetByteLength() <= 1024 * 1024) {
      const std::uint64_t fingerprint =
          DocumentFingerprint(document_, context.line_text);
      if (!document_fingerprint_valid_ ||
          fingerprint != document_fingerprint_) {
        document_fingerprint_ = fingerprint;
        document_fingerprint_valid_ = true;
        const std::string text = document_.GetText();
        std::vector<core::CompletionCandidate> symbols =
            core::ExtractTieFileSymbols(text, "当前文件");
        std::vector<std::pair<int, std::string>> spans =
            core::TieClassSpans(text);
        if (!CandidatesEqual(symbols, file_cache_) ||
            spans != class_spans_) {
          file_cache_ = std::move(symbols);
          class_spans_ = std::move(spans);
          ++file_version_;
        }
      }
    } else {
      // Invalidate so shrinking back under the gate re-extracts
      // instead of trusting the pre-growth fingerprint.
      document_fingerprint_valid_ = false;
      if (!file_cache_.empty() || !class_spans_.empty()) {
        file_cache_.clear();
        class_spans_.clear();
        ++file_version_;
      }
    }
  }
  const std::vector<core::CompletionCandidate>& rope = RopeCandidates();
  if (index_rope_stamp_ != rope_stamp_ ||
      index_file_version_ != file_version_) {
    index_rope_stamp_ = rope_stamp_;
    index_file_version_ = file_version_;
    index_.Build(file_cache_, rope);
  }
  const std::string enclosing = core::EnclosingTieClass(
      class_spans_, static_cast<int>(context.cursor_position.line));
  const core::TieCompletionIndex::Result context_result =
      index_.Query(before_caret, prefix, enclosing);
  std::set<std::string> seen;
  for (const core::CompletionCandidate& candidate : context_result.items) {
    push(candidate.label, candidate.detail, candidate.insert_text,
         MapKind(candidate.kind), seen);
  }
  // Member/type/end contexts are exact: no static-table noise.
  if (context_result.context != core::TieCompletionIndex::Context::General) {
    co_return ce::CompletionResult{std::move(items), true};
  }
  if (registry_) {
    core::plugin::CompletionQuery query;
    query.prefix = prefix;
    query.line = static_cast<int>(context.cursor_position.line);
    query.column = static_cast<int>(context.cursor_position.column);
    query.deadline_ms = 300;  // dynamic sources abstain past this
    // Project-relative path for dynamic sources' extension filter
    // and 补全.取文件路径； falls back to the bare file name.
    if (!project_path_.empty() &&
        document_path_.rfind(project_path_ + "/", 0) == 0) {
      query.file_path =
          document_path_.substr(project_path_.size() + 1);
    } else {
      const std::size_t slash = document_path_.find_last_of('/');
      query.file_path = slash == std::string::npos
                            ? document_path_
                            : document_path_.substr(slash + 1);
    }
    // Async merge (PluginKit phase 2): native dynamic sources
    // answer through managed PluginKit calls; sync sources
    // (builtin/static/script) deliver inline. Awaiting here --
    // never blocking the UI thread -- is what lets the call's
    // host-service callbacks run on the application task scope.
    const std::shared_ptr<const core::plugin::CompletionRegistry>
        registry = registry_;
    const core::plugin::CompletionResult merged =
        co_await huxerui::AwaitCallback<
            core::plugin::CompletionResult>(
            [registry, query](
                huxerui::CallbackCompletion<
                    core::plugin::CompletionResult>
                    completion) {
              registry->QueryAllAsync(
                  query,
                  [completion](core::plugin::CompletionResult result) {
                    completion.Complete(std::move(result));
                  });
              return [] {};
            });
    for (const auto& item : merged.items) {
      push(item.label, item.detail, item.insert_text,
           MapKindName(item.kind), seen);
    }
  } else {
    for (const auto& candidate : core::FilterTieCompletions(prefix)) {
      push(candidate.label,
           candidate.kind == core::CompletionKind::TypeName
               ? "类型: " + candidate.label
           : candidate.kind == core::CompletionKind::Keyword
               ? "关键字: " + candidate.label
               : candidate.detail,
           candidate.insert_text, MapKind(candidate.kind), seen);
    }
  }
  co_return ce::CompletionResult{std::move(items), true};
}

}  // namespace tiehuxer::editor
