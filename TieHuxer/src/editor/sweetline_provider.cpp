// Adapted from Lib-CodeEditor examples/preview/src/sweetline_provider.cpp.
// P0 editor-perf alignment (research/EDITOR-PERF-AUDIT-20261224.md):
// upstream skeleton restored -- zero-copy SnapshotLineSource over the
// CodeEditor COW DocumentSnapshot (no GetText() full copy, no owned
// sl::Document), core sl::Analyzer with reusable result buffers,
// always on the worker (the old <=2000-line UI-thread inline path is
// gone), analysis-internal staged publishing (stage 1 viewport
// syntax+indent APPROXIMATE under budget, stage 2 settled rich
// families, stage 3 budgeted exact-frontier convergence + refine),
// per-query Budget + cooperative cancellation. Tie features kept:
// embedded @code java / @code(jni|header) cpp grammars, bracket
// guides (whole-document cache <=20k lines, viewport range beyond),
// folds cache, document fingerprint stale-session guard, expanded
// (requested+overscan) stage-1 range so scrolling does not blank.
// P1 (2026-12-25, rich stage measured 271ms avg on device, typing
// janky 24->52): rich+exact stages are decoupled from stage 1 --
// coalesced behind a 100ms debounce (600ms max defer) on a
// dedicated thread, stale sequences dropped before/ between
// families, so a typing burst never queues stage 1 behind rich.
// Whole-document bracket-guide/fold caches survive structure-
// neutral edits (plain insertion, no brackets/newline/scope
// keywords); rainbow/adornments stay viewport-range. Per-document
// analyzer state is cached LRU-4 (generation, else fingerprint on
// tab return) instead of one global analyzer rebuilt per switch.
// P2 (2026-12-25, P1 device paired frames: rich 323->123ms but
// typing flat, stage1_avg 59ms/max 1.04s, bracket_avg 96ms):
// stage1 timing included waiting on the shared mutex while rich
// held it for the whole job, and SweetLine's queryBracketPairs
// main scan polls neither budget nor cancel (only its advance()
// prelude does), so a whole-document bracket query blocked stage1
// for its full O(N) scan. Fixes: a stage1 request bumps the
// sequence and raises rich_cancel BEFORE taking the mutex (rich
// budgets poll that flag, so exact/fold/viewport work aborts
// promptly); whole-document bracket-guide/fold recompute runs on
// a second analyzer+source owned by the rich thread WITHOUT the
// stage1 mutex, publishing caches under a brief lock. Probe now
// splits stage1 wait vs work and bracket query vs guide build.
// P3 (2026-12-25, P2 paired: typing janky 118->58 but tab switch
// 34->50, bracket_query_avg 301ms whole_runs=17): two causes.
// (1) Tab return defeated the P1 fingerprint cache: a new
// document_generation made same_doc false, so folds/guides were
// reset and the whole-document bracket+fold scan reran on every
// switch. Now an unchanged document (empty text_changes, sampled
// fingerprint equal, and a 64-line extended fingerprint recorded
// by the last settled rich run also equal) preserves analyzer,
// folds and whole-analyzer state across generations.
// (2) Whole-document bracket guides were Tie-only (upstream
// example publishes only viewport rainbow): queryBracketPairs
// over all lines rescans every line with no budget/cancel in its
// main loop (301ms avg debug, 1439 lines) to build guides the
// renderer then iterates whole every frame. Guides are now
// viewport-scoped, derived from the same expanded-range query as
// rainbow (open tokens plus close tokens whose partner is the
// enclosing parent); a guide enclosing the whole viewport with
// no token in range is covered by the stage1 indent guide at the
// same column. Whole-document work left is folds only (upstream
// shape), preserved across tab switches by (1).
#include "sweetline_provider.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <limits>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string_view>
#include <thread>
#include <unordered_map>
#include <utility>
#include <vector>

#if defined(__ANDROID__)
#include <android/log.h>
#endif

#include <sweetline/sweetline.h>

#include "../core/highlight.h"

namespace tiehuxer::editor {
namespace {

namespace ce = huxerui::codeeditor;
namespace sl = sweetline;

constexpr std::uint32_t kMaxFullFoldLines = 25000;
constexpr std::uint32_t kDefaultReadColumnCap = 24576;
constexpr std::size_t kMaxCachedDocuments = 4;
constexpr auto kRichDebounce = std::chrono::milliseconds(100);
constexpr auto kRichMaxDefer = std::chrono::milliseconds(600);

// An edit that cannot change bracket pairing, fold regions or
// indent guides: pure insertion inside one line, no brackets, no
// line breaks, no scope keywords, not indenting at column 0.
// Anything else (deletion, replacement, paste, keyword) is
// structural and invalidates the whole-document caches. Typing
// ordinary code is neutral, so guides/folds are not recomputed
// per keystroke (the P0 rich cost: whole-doc bracket+fold query
// on every settled revision, budget only bounds frontier advance,
// the O(N) scan itself is unbounded in SweetLine).
bool IsStructureNeutral(const std::vector<ce::TextChange>& changes) {
  if (changes.empty()) return false;
  static constexpr const char* kScopeKeywords[] = {
      "类", "方法", "事件", "如果", "否则", "循环", "结束",
      "class", "struct", "enum", "interface", "function"};
  for (const ce::TextChange& change : changes) {
    if (change.range.start.line != change.range.end.line ||
        change.range.start.column != change.range.end.column) {
      return false;  // deletion / replacement
    }
    if (change.range.start.column == 0 && !change.new_text.empty() &&
        (change.new_text.front() == ' ' || change.new_text.front() == '\t')) {
      return false;  // re-indent
    }
    for (const char ch : change.new_text) {
      if (ch == '\n' || ch == '\r' || ch == '(' || ch == ')' ||
          ch == '[' || ch == ']' || ch == '{' || ch == '}') {
        return false;
      }
    }
    for (const char* keyword : kScopeKeywords) {
      if (change.new_text.find(keyword) != std::string::npos) return false;
    }
  }
  return true;
}

void RegisterEngineStyles(sl::Engine& engine) {
  const auto name = [&engine](const char* key, int32_t id) { engine.registerStyle(key, id); };
  name("keyword", static_cast<int32_t>(ce::EditorStyle::Keyword));
  name("type", static_cast<int32_t>(ce::EditorStyle::Type));
  name("class", static_cast<int32_t>(ce::EditorStyle::Class));
  name("method", static_cast<int32_t>(ce::EditorStyle::Function));
  name("function", static_cast<int32_t>(ce::EditorStyle::Function));
  name("variable", static_cast<int32_t>(ce::EditorStyle::Variable));
  name("field", static_cast<int32_t>(ce::EditorStyle::Variable));
  name("property", static_cast<int32_t>(ce::EditorStyle::Variable));
  name("string", static_cast<int32_t>(ce::EditorStyle::String));
  name("number", static_cast<int32_t>(ce::EditorStyle::Number));
  name("comment", static_cast<int32_t>(ce::EditorStyle::Comment));
  name("preprocessor", static_cast<int32_t>(ce::EditorStyle::Preprocessor));
  name("macro", static_cast<int32_t>(ce::EditorStyle::Preprocessor));
  name("builtin", static_cast<int32_t>(ce::EditorStyle::Builtin));
  name("punctuation", static_cast<int32_t>(ce::EditorStyle::Punctuation));
  name("annotation", static_cast<int32_t>(ce::EditorStyle::Annotation));
  name("url", static_cast<int32_t>(ce::EditorStyle::Url));
}

size_t FindIgnoreCase(std::string_view text, const char* needle) {
  const std::string_view sub{needle};
  if (sub.empty() || text.size() < sub.size()) return std::string::npos;
  for (size_t i = 0; i + sub.size() <= text.size(); ++i) {
    bool matched = true;
    for (size_t j = 0; j < sub.size(); ++j) {
      const char l = text[i + j], r = sub[j];
      const char ll = (l >= 'a' && l <= 'z') ? char(l - 'a' + 'A') : l;
      const char rr = (r >= 'a' && r <= 'z') ? char(r - 'a' + 'A') : r;
      if (ll != rr) { matched = false; break; }
    }
    if (matched) return i;
  }
  return std::string::npos;
}

// UTF-16 code units in a UTF-8 string (invalid bytes count 1).
std::size_t Utf16Length(std::string_view text) {
  std::size_t units = 0;
  for (std::size_t i = 0; i < text.size();) {
    const auto lead = static_cast<unsigned char>(text[i]);
    std::size_t step = lead < 0x80 ? 1 : lead < 0xE0 ? 2 : lead < 0xF0 ? 3 : 4;
    if (i + step > text.size()) step = 1;
    units += step == 4 ? 2 : 1;
    i += step;
  }
  return units;
}

bool ParseHexColor(std::string_view literal, int32_t& value) {
  if (literal.size() < 4 || literal.front() != '#') return false;
  const std::string_view digits = literal.substr(1);
  auto nibble = [](char c) {
    return c >= '0' && c <= '9' ? c - '0'
        : c >= 'a' && c <= 'f' ? c - 'a' + 10
        : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
  };
  uint32_t result = 0;
  if (digits.size() == 3) {
    for (const char c : digits) {
      const int n = nibble(c);
      if (n < 0) return false;
      result = (result << 8) | uint32_t((n << 4) | n);
    }
  } else if (digits.size() == 6) {
    for (const char c : digits) {
      const int n = nibble(c);
      if (n < 0) return false;
      result = (result << 4) | uint32_t(n);
    }
  } else {
    return false;
  }
  value = static_cast<int32_t>(0xFF000000u | result);
  return true;
}

std::uint32_t CountLineBreaks(std::string_view text) {
  std::uint32_t breaks = 0;
  for (std::size_t i = 0; i < text.size(); ++i) {
    if (text[i] == '\r') {
      ++breaks;
      if (i + 1 < text.size() && text[i + 1] == '\n') ++i;
    } else if (text[i] == '\n') {
      ++breaks;
    }
  }
  return breaks;
}

// Monotonic UTF-16 cursor over a UTF-8 line: O(L) token slicing in
// one pass (upstream Utf16LineCursor), replacing per-token
// Utf16ColumnToByte rescans from line start.
struct Utf16LineCursor {
  std::string text;
  std::size_t byte_pos = 0;
  std::uint32_t u16_pos = 0;
  bool is_ascii = true;
  explicit Utf16LineCursor(std::string line) : text(std::move(line)) {
    for (const unsigned char ch : text) {
      if (ch >= 0x80u) { is_ascii = false; break; }
    }
  }
  std::size_t AdvanceToU16(std::uint32_t target) {
    if (is_ascii) return std::min<std::size_t>(target, text.size());
    if (target < u16_pos) { byte_pos = 0; u16_pos = 0; }
    while (byte_pos < text.size() && u16_pos < target) {
      const unsigned char b = static_cast<unsigned char>(text[byte_pos]);
      if (b < 0x80u) { byte_pos += 1; u16_pos += 1; }
      else if ((b & 0xE0u) == 0xC0u) { byte_pos = std::min(text.size(), byte_pos + 2); u16_pos += 1; }
      else if ((b & 0xF0u) == 0xE0u) { byte_pos = std::min(text.size(), byte_pos + 3); u16_pos += 1; }
      else if ((b & 0xF8u) == 0xF0u) { byte_pos = std::min(text.size(), byte_pos + 4); u16_pos += 2; }
      else { byte_pos += 1; u16_pos += 1; }
    }
    return byte_pos;
  }
  std::string_view Slice(std::uint32_t start, std::uint32_t length) {
    if (length == 0 || text.empty()) return {};
    const std::size_t begin = AdvanceToU16(start);
    const std::size_t end = AdvanceToU16(start + length);
    if (begin >= end || end > text.size()) return {};
    return std::string_view(text).substr(begin, end - begin);
  }
};

// Zero-copy adapter backed by CodeEditor's O(1) COW DocumentSnapshot
// (upstream SnapshotLineSource). Giant lines are read capped so one
// line cannot stall analysis; max_line_bytes truncation in the
// analyzer does the rest.
class SnapshotLineSource final : public sl::LineSource {
 public:
  explicit SnapshotLineSource(std::uint32_t max_read_columns)
      : max_read_columns_(max_read_columns) {}
  void SetSnapshot(ce::DocumentSnapshot snapshot) {
    snapshot_ = std::move(snapshot);
    line_count_ = static_cast<std::uint32_t>(std::min<std::size_t>(
        snapshot_.IsValid() ? snapshot_.GetLineCount() : 0,
        std::numeric_limits<std::uint32_t>::max()));
  }
  std::uint32_t lineCount() const override { return line_count_; }
  bool readLine(std::uint32_t line, std::string_view& out, sl::U8String& scratch) const override {
    if (line >= line_count_ || !snapshot_.IsValid()) return false;
    if (max_read_columns_ > 0 && snapshot_.GetLineColumns(line) > max_read_columns_) {
      scratch = snapshot_.GetLineSlice(line, 0, max_read_columns_);
    } else {
      scratch = snapshot_.GetLineText(line);
    }
    out = scratch;
    return true;
  }

 private:
  ce::DocumentSnapshot snapshot_;
  std::uint32_t line_count_ = 0;
  std::uint32_t max_read_columns_;
};

ce::LineDecorations<ce::StyleSpan> ExtractSyntaxSpans(const sl::HighlightResult& hl) {
  ce::LineDecorations<ce::StyleSpan> out;
  for (std::size_t rel = 0; rel < hl.lines.size(); ++rel) {
    const auto tokens = hl.tokensOfLine(rel);
    if (tokens.empty()) continue;
    std::vector<ce::StyleSpan> spans;
    spans.reserve(tokens.size());
    for (const sl::Token& token : tokens) {
      if (token.style_id == 0 || token.length == 0) continue;
      spans.push_back({token.start, token.length, static_cast<std::uint32_t>(token.style_id)});
    }
    if (!spans.empty()) out.emplace(hl.start_line + rel, std::move(spans));
  }
  return out;
}

// Bracket guides from a bracket buffer (P3: expanded viewport
// range): one guide per (open line, indent column), extending to
// the farthest matched close. Close tokens contribute too, so a
// guide whose open is above the viewport still appears when its
// close is in range. P2: hash maps + indent from a capped line
// slice (was std::map pair keys + full GetLineText copy per
// distinct open line, inside the bracket_avg 96ms).
std::vector<ce::BracketGuide> BuildBracketGuides(
    const sl::BracketResult& bracket_buf,
    const ce::DocumentSnapshot& document) {
  std::unordered_map<std::uint64_t, std::size_t> guide_ends;
  std::unordered_map<std::size_t, std::size_t> indent_cache;
  guide_ends.reserve(bracket_buf.lines.size());
  for (std::size_t rel = 0; rel < bracket_buf.lines.size(); ++rel) {
    for (const sl::BracketToken& token : bracket_buf.lines[rel].tokens) {
      if (token.state != sl::BracketMatchState::MATCHED) continue;
      const bool is_open = token.kind == sl::BracketKind::OPEN;
      const std::size_t open_line =
          is_open ? token.range.start.line : token.partner_range.start.line;
      const std::size_t close_line =
          is_open ? token.partner_range.start.line : token.range.start.line;
      if (close_line <= open_line) continue;
      auto cached = indent_cache.find(open_line);
      if (cached == indent_cache.end()) {
        const std::string slice = document.GetLineSlice(open_line, 0, 256);
        std::size_t columns = 0;
        while (columns < slice.size() &&
               (slice[columns] == ' ' || slice[columns] == '\t')) {
          ++columns;
        }
        if (columns == slice.size() &&
            document.GetLineColumns(open_line) > slice.size()) {
          const std::string text = document.GetLineText(open_line);
          while (columns < text.size() &&
                 (text[columns] == ' ' || text[columns] == '\t')) {
            ++columns;
          }
        }
        cached = indent_cache.emplace(open_line, columns).first;
      }
      const std::uint64_t key =
          (static_cast<std::uint64_t>(open_line) << 32) |
          static_cast<std::uint32_t>(cached->second);
      const auto existing = guide_ends.find(key);
      if (existing == guide_ends.end() || close_line > existing->second) {
        guide_ends[key] = close_line;
      }
    }
  }
  std::vector<ce::BracketGuide> guides;
  guides.reserve(guide_ends.size());
  for (const auto& [key, close_line] : guide_ends) {
    const std::size_t open_line = static_cast<std::size_t>(key >> 32);
    const std::size_t column = static_cast<std::size_t>(key & 0xFFFFFFFFu);
    guides.push_back({{open_line, column}, {close_line, column}, {}});
  }
  std::sort(guides.begin(), guides.end(),
            [](const ce::BracketGuide& a, const ce::BracketGuide& b) {
              return a.parent.line != b.parent.line
                         ? a.parent.line < b.parent.line
                         : a.parent.column < b.parent.column;
            });
  return guides;
}

// Extended document fingerprint for tab-return cache preservation
// (P3): FNV-1a over line count, byte length and 64 spread line
// slices. Recorded by settled rich runs; a generation change with
// empty text_changes and equal sampled+extended fingerprints is
// the same unchanged document returning, so analyzer/fold state
// may be preserved. Computed off stage1 (rich thread / tab
// return only), never per keystroke.
std::uint64_t ExtendedFingerprint(const ce::DocumentSnapshot& document) {
  const std::size_t lines = document.GetLineCount();
  std::uint64_t hash = 1469598103934665603ULL;
  const auto mix = [&hash](std::uint64_t value) {
    for (int shift = 0; shift < 64; shift += 8) {
      hash ^= (value >> shift) & 0xFF;
      hash *= 1099511628211ULL;
    }
  };
  mix(lines);
  mix(document.GetByteLength());
  if (lines == 0) return hash;
  constexpr std::size_t kSamples = 64;
  for (std::size_t i = 0; i < kSamples; ++i) {
    const std::size_t line = (i * (lines - 1)) / (kSamples - 1);
    mix(line);
    const std::string slice = document.GetLineSlice(line, 0, 256);
    mix(slice.size());
    for (const unsigned char c : slice) {
      hash ^= c;
      hash *= 1099511628211ULL;
    }
  }
  return hash;
}

}  // namespace

struct SweetLineDecorationProvider::Analysis
    : std::enable_shared_from_this<Analysis> {
  // Per-document analyzer state, cached LRU (audit P1 provider
  // cache). Keyed by document_generation while editing; on tab
  // return the generation is new, so an unchanged document is
  // found by fingerprint instead. Engine/syntax stay shared.
  struct DocState {
    sl::SharedPtr<SnapshotLineSource> source;
    sl::UniquePtr<sl::Analyzer> analyzer;
    // Reusable result buffers (upstream): capacity survives requests.
    sl::HighlightResult highlight_buf;
    sl::IndentGuideResult indent_buf;
    sl::IndentGuideResult fold_buf;
    sl::BracketResult bracket_buf;
    std::uint64_t document_generation = 0;
    std::optional<std::uint64_t> revision;
    std::optional<std::vector<ce::FoldRegion>> folds;
    std::optional<core::DocumentFingerprint> fingerprint;
    // P3 tab-return preservation: extended fingerprint recorded
    // by the last settled rich run for this content.
    std::optional<std::uint64_t> extended_fingerprint;
    // P2 whole-document analyzer (P3: folds only): owned by the
    // rich thread only (never touched under the stage1 mutex), so
    // the O(N) fold scan cannot block stage1. Its source
    // snapshot is separate because stage1 swaps the primary one.
    sl::SharedPtr<SnapshotLineSource> whole_source;
    sl::UniquePtr<sl::Analyzer> whole_analyzer;
    sl::IndentGuideResult whole_fold_buf;
    std::optional<std::uint64_t> whole_revision;
    std::uint64_t whole_generation = 0;
  };
  // One coalesced rich/exact job. Newer requests overwrite the
  // pending slot; the rich thread only runs the latest sequence.
  struct PendingRich {
    ce::DecorationContext context;
    std::optional<ce::DecorationReceiver> receiver;  // not default-constructible
    std::shared_ptr<DocState> doc;
    std::uint64_t seq = 0;
    std::uint32_t exp_start = 0;
    std::uint32_t exp_count = 0;
    std::uint32_t vis_end = 0;
    bool settled = false;
    std::chrono::steady_clock::time_point first_queued;
    std::chrono::steady_clock::time_point deadline;
  };

  std::string syntax_json;
  std::string java_syntax_json;
  std::string cpp_syntax_json;
  std::string document_key;
  std::unique_ptr<sl::Engine> engine;
  sl::SharedPtr<const sl::Syntax> syntax;
  bool syntax_failed = false;
  std::vector<std::shared_ptr<DocState>> docs;  // front = most recent
  std::mutex mutex;  // serializes all analyzer access (stage1+rich)
  // Rich decoupling: latest request sequence + pending slot.
  std::atomic<std::uint64_t> latest_seq{0};
  // Raised by a stage1 request before it takes the mutex; rich
  // budgets poll it so in-flight rich work aborts instead of
  // making stage1 wait out a family. Reset by RunRich after its
  // stale-sequence check.
  std::atomic<bool> rich_cancel{false};
  std::mutex pending_mutex;
  std::optional<PendingRich> pending_rich;
  bool rich_thread_active = false;
  // Perf probe: aggregated stage timings (editor_perf) so device
  // judging can compare before/after. rich_avg is per rich run
  // actually executed; rich_skipped counts coalesced/stale drops.
  std::uint64_t perf_requests = 0;
  std::uint64_t perf_stage1_us_total = 0;
  std::uint64_t perf_stage1_us_max = 0;
  // P2 split: mutex wait vs actual stage1 work, and bracket
  // query vs guide-build inside bracket_avg.
  std::uint64_t perf_stage1_wait_us_total = 0;
  std::uint64_t perf_stage1_wait_us_max = 0;
  std::uint64_t perf_stage1_work_us_total = 0;
  std::uint64_t perf_bracket_query_us_total = 0;
  std::uint64_t perf_bracket_build_us_total = 0;
  std::uint64_t perf_bracket_whole_runs = 0;  // P3: always 0
  std::uint64_t perf_tab_preserved = 0;
  std::uint64_t perf_guides_total = 0;
  std::uint64_t perf_rich_runs = 0;
  std::atomic<std::uint64_t> perf_rich_skipped{0};  // pending+analysis locks
  std::uint64_t perf_rich_us_total = 0;
  std::uint64_t perf_bracket_us_total = 0;
  std::uint64_t perf_fold_us_total = 0;
  std::uint64_t perf_adorn_us_total = 0;

  bool EnsureEngine();  // caller holds mutex
  std::shared_ptr<DocState> SelectDoc(
      const ce::DecorationContext& context,
      const core::DocumentFingerprint& fingerprint);  // caller holds mutex
  void AnalyzeAndPublish(const ce::DecorationContext& context,
                         const ce::DecorationReceiver& receiver,
                         std::stop_token stop = {});
  void ScheduleRich(PendingRich job);
  void RichThreadMain();
  void RunRich(PendingRich job);
};

bool SweetLineDecorationProvider::Analysis::EnsureEngine() {
  if (syntax_failed) return false;
  if (!engine) {
    auto next = std::make_unique<sl::Engine>();
    RegisterEngineStyles(*next);
    // Embedded grammars first: tiecode.json imports java for
    // @code/code and cpp for @code(jni|header), gated on ANDROID.
    next->defineMacro("ANDROID");
    try {
      if (!java_syntax_json.empty()) next->compileJson(java_syntax_json);
      if (!cpp_syntax_json.empty()) next->compileJson(cpp_syntax_json);
      syntax = next->compileJson(syntax_json);
    } catch (const sl::SyntaxCompileError& error) {
      std::fprintf(stderr, "SweetLine syntax compile failed: %s\n", error.what());
      syntax_failed = true;
      return false;
    }
    engine = std::move(next);
  }
  return syntax != nullptr;
}

auto SweetLineDecorationProvider::Analysis::SelectDoc(
    const ce::DecorationContext& context,
    const core::DocumentFingerprint& fingerprint)
    -> std::shared_ptr<DocState> {
  // Editing: generation identifies the loaded document. Tab
  // return: generation is new, fingerprint identifies the
  // unchanged document. Stale-session guard (2026-12-19 video):
  // same generation+revision but different fingerprint means a
  // new session reused counters -- never reuse that state.
  std::shared_ptr<DocState> found;
  for (const auto& doc : docs) {
    if (doc->document_generation == context.document_generation &&
        doc->revision) {
      if (*doc->revision == context.text_revision &&
          context.text_changes.empty() && doc->fingerprint &&
          *doc->fingerprint != fingerprint) {
        continue;  // stale session, do not paint old spans
      }
      found = doc;
      break;
    }
  }
  if (!found) {
    for (const auto& doc : docs) {
      if (doc->fingerprint && *doc->fingerprint == fingerprint) {
        found = doc;
        break;
      }
    }
  }
  if (!found) {
    found = std::make_shared<DocState>();
    found->source =
        std::make_shared<SnapshotLineSource>(kDefaultReadColumnCap);
  }
  // LRU: move to front, evict beyond cap (a pending rich job may
  // still hold an evicted state; its sequence check drops it).
  docs.erase(std::remove(docs.begin(), docs.end(), found), docs.end());
  docs.insert(docs.begin(), found);
  if (docs.size() > kMaxCachedDocuments) docs.resize(kMaxCachedDocuments);
  return found;
}

void SweetLineDecorationProvider::Analysis::AnalyzeAndPublish(
    const ce::DecorationContext& context, const ce::DecorationReceiver& receiver,
    std::stop_token stop) {
  if (stop.stop_requested() || receiver.IsCancelled() ||
      !context.document.IsValid() || context.visible_line_range.isEmpty()) {
    return;
  }
  const auto t0 = std::chrono::steady_clock::now();
  // P2: claim the sequence and cancel in-flight rich work BEFORE
  // waiting on the mutex. Previously both happened inside the
  // lock, so rich could not know stage1 was waiting and stage1
  // queued behind a whole rich job (avg 59ms, max 1.04s on
  // device) even though the threads were decoupled.
  const std::uint64_t seq =
      latest_seq.fetch_add(1, std::memory_order_relaxed) + 1;
  rich_cancel.store(true, std::memory_order_relaxed);
  std::lock_guard lock(mutex);
  const auto t_lock = std::chrono::steady_clock::now();
  if (!EnsureEngine()) return;

  std::atomic<bool> cancelled{stop.stop_requested() || receiver.IsCancelled()};
  std::stop_callback stop_cb(stop, [&cancelled] {
    cancelled.store(true, std::memory_order_relaxed);
  });
  const auto is_cancelled = [&] {
    if (cancelled.load(std::memory_order_relaxed) || receiver.IsCancelled()) {
      cancelled.store(true, std::memory_order_relaxed);
      return true;
    }
    return false;
  };

  const std::size_t fp_lines = context.document.GetLineCount();
  std::vector<std::string> sampled;
  if (fp_lines > 0) {
    for (const std::size_t index :
         {std::size_t{0}, fp_lines / 3, (2 * fp_lines) / 3, fp_lines - 1}) {
      sampled.push_back(context.document.GetLineText(index));
    }
  }
  const core::DocumentFingerprint current = core::FingerprintDocument(
      fp_lines, context.document.GetByteLength(), sampled);
  const std::shared_ptr<DocState> doc = SelectDoc(context, current);
  // Local aliases keep the stage code below unchanged.
  auto& source = doc->source;
  auto& analyzer = doc->analyzer;
  auto& highlight_buf = doc->highlight_buf;
  auto& indent_buf = doc->indent_buf;
  auto& revision = doc->revision;

  source->SetSnapshot(context.document);
  const bool same_doc =
      analyzer && context.document_generation == doc->document_generation;
  const bool revision_changed =
      !revision || *revision != context.text_revision;
  // P3 tab return: new generation, no text changes, sampled and
  // extended fingerprints both equal the recorded content. The
  // P1 fingerprint cache selected this DocState, but same_doc
  // was false, so folds were reset and the whole-document scan
  // reran per switch (tab janky 34->50, bracket whole_runs=17).
  const bool preserved_return =
      analyzer && !same_doc && context.text_changes.empty() &&
      doc->fingerprint && *doc->fingerprint == current &&
      doc->extended_fingerprint &&
      *doc->extended_fingerprint == ExtendedFingerprint(context.document);
  if (preserved_return) {
    doc->document_generation = context.document_generation;
    revision = context.text_revision;
    doc->fingerprint = current;
    if (doc->whole_analyzer) {
      doc->whole_generation = context.document_generation;
      doc->whole_revision = context.text_revision;
    }
    ++perf_tab_preserved;
  } else if (revision_changed) {
    // P1 incremental: structure-neutral typing keeps the cached
    // whole-document folds; structural edits invalidate.
    const bool neutral = same_doc && revision &&
        *revision == context.previous_text_revision &&
        IsStructureNeutral(context.text_changes);
    if (!neutral) {
      doc->folds.reset();
      doc->extended_fingerprint.reset();
    }
    const bool incremental = same_doc &&
        revision == context.previous_text_revision && !context.text_changes.empty();
    if (incremental) {
      std::vector<sl::LineEdit> edits;
      edits.reserve(context.text_changes.size());
      for (const ce::TextChange& change : context.text_changes) {
        const auto start_line = static_cast<std::uint32_t>(change.range.start.line);
        const auto old_end = static_cast<std::uint32_t>(change.range.end.line);
        edits.push_back(sl::LineEdit{
            start_line, old_end, start_line + CountLineBreaks(change.new_text)});
      }
      sl::Budget local_budget{32, 0, 2000, &cancelled};
      analyzer->applyEdits(edits.data(), edits.size(), local_budget);
    } else {
      // Fresh analyzer over the snapshot: O(1) document attach, no
      // full-text copy / line-table rebuild (old Rebuild cost).
      sl::AnalyzerConfig config;
      config.tab_size = 4;
      config.max_line_bytes = 16384;
      config.approximate_lookback = 64;
      config.enable_indent_guides = true;
      config.enable_bracket_pairs = true;
      analyzer = engine->createAnalyzer(syntax, source, config);
    }
    doc->document_generation = context.document_generation;
    revision = context.text_revision;
    doc->fingerprint = current;
  } else {
    // Same revision (scroll/cursor/tab return): adopt the new
    // generation so later edits stay incremental on this state.
    doc->document_generation = context.document_generation;
    doc->fingerprint = current;
  }
  if (!analyzer || is_cancelled()) return;

  const std::uint32_t total_lines = source->lineCount();
  if (total_lines == 0) return;
  const auto visible = context.visible_line_range;
  const auto requested = context.requested_line_range;
  const std::uint32_t vis_start =
      static_cast<std::uint32_t>(std::max(0, visible.start));
  const std::uint32_t vis_count =
      static_cast<std::uint32_t>(std::max(0, visible.length()));
  const std::uint32_t vis_end =
      vis_count > 0 ? std::min(total_lines - 1, vis_start + vis_count - 1) : vis_start;
  // Expanded range (visible + overscan): pre-colour the overscan so
  // scrolling does not blank; ReplaceRange still only replaces
  // inside the request's visible range downstream.
  const std::uint32_t exp_start = std::min(
      vis_start, static_cast<std::uint32_t>(std::max(0, requested.start)));
  const std::uint32_t exp_end = std::min(
      total_lines,
      std::max(vis_start + vis_count,
               static_cast<std::uint32_t>(std::max(0, requested.start)) +
                   static_cast<std::uint32_t>(std::max(0, requested.length()))));
  const std::uint32_t exp_count = exp_end > exp_start ? exp_end - exp_start : 0;
  if (exp_count == 0) return;

  // Stage 1: viewport syntax + indent, APPROXIMATE under budget,
  // published before any heavy family is computed.
  sl::HighlightQueryOptions query_opts;
  query_opts.column_unit = sl::ColumnUnit::UTF16_CODE_UNITS;
  query_opts.mode = sl::HighlightMode::APPROXIMATE;
  query_opts.budget = sl::Budget{0, 0, 6000, &cancelled};
  analyzer->queryHighlight(exp_start, exp_count, highlight_buf, query_opts);
  if (is_cancelled()) return;
  sl::Budget guide_budget{0, 0, 4000, &cancelled};
  analyzer->queryIndentGuides(exp_start, exp_count, indent_buf, guide_budget);
  if (is_cancelled()) return;
  {
    ce::DecorationResult fast;
    fast.syntax_spans.mode = ce::ApplyMode::ReplaceRange;
    fast.syntax_spans.values = ExtractSyntaxSpans(highlight_buf);
    fast.indent_guides.mode = ce::ApplyMode::ReplaceAll;
    fast.indent_guides.values.reserve(indent_buf.guide_lines.size());
    for (const sl::IndentGuideLine& guide : indent_buf.guide_lines) {
      if (guide.start_line < 0 || guide.end_line < guide.start_line) continue;
      const auto column = static_cast<std::size_t>(std::max(0, guide.column));
      fast.indent_guides.values.push_back(
          {{static_cast<std::size_t>(guide.start_line), column},
           {static_cast<std::size_t>(guide.end_line), column}});
    }
    if (!receiver.Accept(std::move(fast))) return;
  }
  const auto t1 = std::chrono::steady_clock::now();
  const std::uint64_t stage1_us = static_cast<std::uint64_t>(
      std::chrono::duration_cast<std::chrono::microseconds>(t1 - t0).count());
  ++perf_requests;
  perf_stage1_us_total += stage1_us;
  perf_stage1_us_max = std::max(perf_stage1_us_max, stage1_us);
  const std::uint64_t wait_us = static_cast<std::uint64_t>(
      std::chrono::duration_cast<std::chrono::microseconds>(t_lock - t0)
          .count());
  perf_stage1_wait_us_total += wait_us;
  perf_stage1_wait_us_max = std::max(perf_stage1_wait_us_max, wait_us);
  perf_stage1_work_us_total += stage1_us > wait_us ? stage1_us - wait_us : 0;

  // P1 decoupling: rich + exact convergence no longer run inline
  // behind stage 1 on the worker sequence. They are coalesced
  // behind a debounce; a typing burst only ever pays stage 1.
  // The receiver explicitly may be retained beyond
  // ProvideDecorations (providers.h), and a superseded request's
  // Accept is discarded downstream.
  if ((context.viewport_settled || highlight_buf.is_approximate) &&
      !is_cancelled()) {
    PendingRich job;
    job.context = context;
    job.receiver = receiver;
    job.doc = doc;
    job.seq = seq;
    job.exp_start = exp_start;
    job.exp_count = exp_count;
    job.vis_end = vis_end;
    job.settled = context.viewport_settled;
    ScheduleRich(std::move(job));
  }
}

void SweetLineDecorationProvider::Analysis::ScheduleRich(PendingRich job) {
  const auto now = std::chrono::steady_clock::now();
  bool spawn = false;
  {
    std::lock_guard lock(pending_mutex);
    if (pending_rich) {
      ++perf_rich_skipped;  // coalesced away before running
      job.first_queued = pending_rich->first_queued;
    } else {
      job.first_queued = now;
    }
    job.deadline = std::min(now + kRichDebounce,
                            job.first_queued + kRichMaxDefer);
    pending_rich = std::move(job);
    if (!rich_thread_active) {
      rich_thread_active = true;
      spawn = true;
    }
  }
  if (spawn) {
    std::thread([self = shared_from_this()] { self->RichThreadMain(); })
        .detach();
  }
}

void SweetLineDecorationProvider::Analysis::RichThreadMain() {
  for (;;) {
    PendingRich job;
    {
      std::unique_lock lock(pending_mutex);
      if (!pending_rich) {
        rich_thread_active = false;
        return;
      }
      const auto now = std::chrono::steady_clock::now();
      if (now < pending_rich->deadline) {
        const auto wait = std::min(
            std::chrono::duration_cast<std::chrono::milliseconds>(
                pending_rich->deadline - now),
            std::chrono::milliseconds(20));
        lock.unlock();
        std::this_thread::sleep_for(wait);
        continue;
      }
      job = std::move(*pending_rich);
      pending_rich.reset();
    }
    RunRich(std::move(job));
  }
}

void SweetLineDecorationProvider::Analysis::RunRich(PendingRich job) {
  const ce::DecorationContext& context = job.context;
  const ce::DecorationReceiver& receiver = *job.receiver;
  const auto stale = [&] {
    return job.seq != latest_seq.load(std::memory_order_relaxed) ||
           receiver.IsCancelled();
  };
  if (stale()) {
    std::lock_guard lock(mutex);
    ++perf_rich_skipped;
    return;
  }
  const auto t0 = std::chrono::steady_clock::now();
  // P3 extended fingerprint off-lock (immutable snapshot).
  const std::uint64_t extended = ExtendedFingerprint(context.document);
  std::unique_lock lock(mutex);
  if (stale() || !job.doc || !job.doc->analyzer) {
    ++perf_rich_skipped;
    return;
  }
  // Clear the cancel flag a previous stage1 raised, then re-check
  // the sequence: a stage1 that arrived in between bumped seq
  // before setting the flag, so stale() still catches it.
  rich_cancel.store(false, std::memory_order_relaxed);
  if (stale()) {
    ++perf_rich_skipped;
    return;
  }
  DocState& doc = *job.doc;
  // A newer stage 1 for another revision already ran: this job's
  // snapshot is superseded even if its sequence somehow matches.
  if (!doc.revision || *doc.revision != context.text_revision ||
      doc.document_generation != context.document_generation) {
    ++perf_rich_skipped;
    return;
  }
  auto& source = doc.source;
  auto& analyzer = doc.analyzer;
  auto& highlight_buf = doc.highlight_buf;
  auto& fold_buf = doc.fold_buf;
  auto& bracket_buf = doc.bracket_buf;
  auto& folds = doc.folds;
  source->SetSnapshot(context.document);
  const std::uint32_t total_lines = source->lineCount();
  if (total_lines == 0) return;
  const std::uint32_t exp_start = job.exp_start;
  const std::uint32_t exp_count = job.exp_count;
  const std::uint32_t vis_end = job.vis_end;
  // Budgets poll rich_cancel directly: a stage1 request raises it
  // before taking the mutex, so budgeted rich work aborts within
  // its poll granularity instead of stage1 waiting out the family.
  const auto is_cancelled = [&] {
    return stale() || rich_cancel.load(std::memory_order_relaxed);
  };
  const auto us_since = [](std::chrono::steady_clock::time_point from) {
    return static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::microseconds>(
            std::chrono::steady_clock::now() - from)
            .count());
  };
  const auto log_perf = [&] {
#if defined(__ANDROID__) && !defined(NDEBUG)
    // stderr never reaches logcat on Android; use the probe tag.
    __android_log_print(
        ANDROID_LOG_INFO, "TieHuxerProbe",
        "editor_perf requests=%llu stage1_avg_us=%llu "
        "stage1_max_us=%llu stage1_wait_avg_us=%llu "
        "stage1_wait_max_us=%llu stage1_work_avg_us=%llu "
        "rich_avg_us=%llu rich_runs=%llu "
        "rich_skipped=%llu bracket_avg_us=%llu "
        "bracket_query_avg_us=%llu bracket_build_avg_us=%llu "
        "bracket_whole_runs=%llu fold_avg_us=%llu "
        "adorn_avg_us=%llu tab_preserved=%llu guides_avg=%llu "
        "lines=%u",
        (unsigned long long)perf_requests,
        (unsigned long long)(perf_requests
                                 ? perf_stage1_us_total / perf_requests
                                 : 0),
        (unsigned long long)perf_stage1_us_max,
        (unsigned long long)(perf_requests
                                 ? perf_stage1_wait_us_total / perf_requests
                                 : 0),
        (unsigned long long)perf_stage1_wait_us_max,
        (unsigned long long)(perf_requests
                                 ? perf_stage1_work_us_total / perf_requests
                                 : 0),
        (unsigned long long)(perf_rich_runs
                                 ? perf_rich_us_total / perf_rich_runs
                                 : 0),
        (unsigned long long)perf_rich_runs,
        (unsigned long long)perf_rich_skipped.load(
                                 std::memory_order_relaxed),
        (unsigned long long)(perf_rich_runs
                                 ? perf_bracket_us_total / perf_rich_runs
                                 : 0),
        (unsigned long long)(perf_rich_runs
                                 ? perf_bracket_query_us_total / perf_rich_runs
                                 : 0),
        (unsigned long long)(perf_rich_runs
                                 ? perf_bracket_build_us_total / perf_rich_runs
                                 : 0),
        (unsigned long long)perf_bracket_whole_runs,
        (unsigned long long)(perf_rich_runs
                                 ? perf_fold_us_total / perf_rich_runs
                                 : 0),
        (unsigned long long)(perf_rich_runs
                                 ? perf_adorn_us_total / perf_rich_runs
                                 : 0),
        (unsigned long long)perf_tab_preserved,
        (unsigned long long)(perf_rich_runs
                                 ? perf_guides_total / perf_rich_runs
                                 : 0),
        total_lines);
#endif
  };

  // Exact convergence first (syntax correctness before rich),
  // chunked under budget with stale checks between chunks --
  // P0 ran up to 16x15ms inline behind stage 1.
  if (highlight_buf.is_approximate && !is_cancelled()) {
    constexpr int kMaxExactChunks = 8;
    for (int chunk = 0; chunk < kMaxExactChunks && !is_cancelled();
         ++chunk) {
      sl::Budget chunk_budget{0, 0, 6000, &rich_cancel};
      const sl::AdvanceResult adv =
          analyzer->advanceHighlight(vis_end, chunk_budget);
      if (adv.status == sl::AdvanceStatus::CANCELLED || is_cancelled()) {
        ++perf_rich_skipped;
        return;
      }
      if (adv.exact_frontier_line > vis_end ||
          adv.status == sl::AdvanceStatus::COMPLETE) {
        sl::HighlightQueryOptions exact_opts;
        exact_opts.column_unit = sl::ColumnUnit::UTF16_CODE_UNITS;
        exact_opts.mode = sl::HighlightMode::EXACT;
        exact_opts.budget = sl::Budget{0, 0, 6000, &rich_cancel};
        analyzer->queryHighlight(exp_start, exp_count, highlight_buf,
                                 exact_opts);
        if (!is_cancelled() && !highlight_buf.is_approximate) {
          ce::DecorationResult refined;
          refined.syntax_spans.mode = ce::ApplyMode::ReplaceRange;
          refined.syntax_spans.values = ExtractSyntaxSpans(highlight_buf);
          receiver.Accept(std::move(refined));
        }
        break;
      }
    }
  }
  if (!job.settled || is_cancelled()) {
    if (is_cancelled()) ++perf_rich_skipped;
    return;
  }

  // Refresh the highlight buffer for this job's range: a later
  // same-revision stage 1 (scroll) may have overwritten it.
  {
    sl::HighlightQueryOptions query_opts;
    query_opts.column_unit = sl::ColumnUnit::UTF16_CODE_UNITS;
    query_opts.mode = sl::HighlightMode::APPROXIMATE;
    query_opts.budget = sl::Budget{0, 0, 6000, &rich_cancel};
    analyzer->queryHighlight(exp_start, exp_count, highlight_buf,
                             query_opts);
    if (is_cancelled()) {
      ++perf_rich_skipped;
      return;
    }
  }

  ce::DecorationResult rich;
  rich.overlay_spans.mode = ce::ApplyMode::ReplaceRange;
  rich.document_highlights.mode = ce::ApplyMode::ReplaceRange;
  rich.inlay_hints.mode = ce::ApplyMode::ReplaceRange;
  rich.diagnostics.mode = ce::ApplyMode::ReplaceRange;
  rich.links.mode = ce::ApplyMode::ReplaceRange;
  rich.bracket_guides.mode = ce::ApplyMode::ReplaceAll;

  const auto add_rainbow = [&](const sl::BracketResult& buf) {
    const std::size_t base = buf.start_line;
    const std::size_t begin = exp_start > base ? exp_start - base : 0;
    const std::size_t end = std::min(
        buf.lines.size(), begin + static_cast<std::size_t>(exp_count));
    for (std::size_t rel = begin; rel < end; ++rel) {
      std::vector<ce::StyleSpan> rainbow;
      for (const sl::BracketToken& token : buf.lines[rel].tokens) {
        if (token.range.start.line != token.range.end.line) continue;
        const std::uint32_t column = token.range.start.column;
        const std::uint32_t length =
            token.range.end.column - token.range.start.column;
        if (length == 0) continue;
        const std::uint32_t depth =
            static_cast<std::uint32_t>(std::max(0, token.depth)) % 8;
        rainbow.push_back(
            {column, length,
             static_cast<std::uint32_t>(ce::EditorStyle::RainbowFirst) +
                 depth});
      }
      if (!rainbow.empty()) {
        rich.overlay_spans.values.emplace(base + rel, std::move(rainbow));
      }
    }
  };

  // Brackets (P3 viewport-scoped guides): one expanded-range
  // query feeds rainbow and guides. No whole-document bracket
  // scan: SweetLine's main scan polls neither budget nor cancel
  // (301ms avg over 1439 lines on device) and upstream publishes
  // no whole guides either. Guides enclosing the viewport with
  // no token in range are covered by stage1 indent guides.
  const bool need_whole_fold = total_lines <= kMaxFullFoldLines && !folds;
  {
    const auto t_bracket = std::chrono::steady_clock::now();
    sl::Budget bracket_budget{0, 0, 6000, &rich_cancel};
    analyzer->queryBracketPairs(exp_start, exp_count, bracket_buf,
                                sl::ColumnUnit::UTF16_CODE_UNITS,
                                bracket_budget);
    const std::uint64_t bracket_query_us = us_since(t_bracket);
    if (is_cancelled()) {
      ++perf_rich_skipped;
      return;
    }
    const auto t_build = std::chrono::steady_clock::now();
    rich.bracket_guides.values =
        BuildBracketGuides(bracket_buf, context.document);
    const std::uint64_t bracket_build_us = us_since(t_build);
    perf_guides_total += rich.bracket_guides.values.size();
    add_rainbow(bracket_buf);
    perf_bracket_us_total += us_since(t_bracket);
    perf_bracket_query_us_total += bracket_query_us;
    perf_bracket_build_us_total += bracket_build_us;
    if (is_cancelled()) {
      ++perf_rich_skipped;
      return;
    }
  }

  // Folds: full cache for normal files (survives neutral edits),
  // local range for huge; whole recompute deferred off-lock.
  if (!need_whole_fold) {
    const auto t_fold = std::chrono::steady_clock::now();
    if (folds) {
      rich.fold_regions = {*folds, ce::ApplyMode::ReplaceAll};
    } else {
      sl::Budget fold_budget{0, 0, 5000, &rich_cancel};
      analyzer->queryIndentGuides(exp_start, exp_count, fold_buf,
                                  fold_budget);
      if (is_cancelled()) {
        ++perf_rich_skipped;
        return;
      }
      std::vector<ce::FoldRegion> local;
      for (const auto& guide : fold_buf.guide_lines) {
        if (guide.start_line >= 0 && guide.end_line > guide.start_line) {
          local.push_back({static_cast<std::size_t>(guide.start_line),
                           static_cast<std::size_t>(guide.end_line)});
        }
      }
      rich.fold_regions = {std::move(local), ce::ApplyMode::ReplaceAll};
    }
    perf_fold_us_total += us_since(t_fold);
    if (is_cancelled()) {
      ++perf_rich_skipped;
      return;
    }
  }

  // Token adornments in ONE pass with monotonic cursors, fetching
  // line text lazily only for lines whose tokens need literals
  // (word match / comment / string / url): word-under-cursor
  // highlights, TODO/FIXME diagnostics, color inlays, URL links.
  const auto t_adorn = std::chrono::steady_clock::now();
  {
    std::vector<std::optional<Utf16LineCursor>> cursors(
        highlight_buf.lines.size());
    const auto cursor_for = [&](std::size_t rel) -> Utf16LineCursor& {
      if (!cursors[rel]) {
        const std::size_t line = highlight_buf.start_line + rel;
        std::string text =
            context.document.GetLineColumns(line) > kDefaultReadColumnCap
                ? context.document.GetLineSlice(line, 0,
                                                kDefaultReadColumnCap)
                : context.document.GetLineText(line);
        cursors[rel].emplace(std::move(text));
      }
      return *cursors[rel];
    };
    std::string word;
    for (std::size_t rel = 0; rel < highlight_buf.lines.size(); ++rel) {
      if (highlight_buf.start_line + rel != context.cursor_position.line) {
        continue;
      }
      for (const sl::Token& token : highlight_buf.tokensOfLine(rel)) {
        if (token.start <= context.cursor_position.column &&
            context.cursor_position.column <= token.start + token.length) {
          const std::string_view literal =
              cursor_for(rel).Slice(token.start, token.length);
          if (!literal.empty() &&
              ((literal.front() >= 'A' && literal.front() <= 'Z') ||
               (literal.front() >= 'a' && literal.front() <= 'z') ||
               literal.front() == '_')) {
            word = std::string(literal);
          }
          break;
        }
      }
      break;
    }
    for (std::size_t rel = 0; rel < highlight_buf.lines.size(); ++rel) {
      if (is_cancelled()) break;
      const std::size_t line = highlight_buf.start_line + rel;
      const auto tokens = highlight_buf.tokensOfLine(rel);
      if (tokens.empty()) continue;
      bool need_text = !word.empty();
      if (!need_text) {
        for (const sl::Token& token : tokens) {
          if (token.style_id ==
                  static_cast<int32_t>(ce::EditorStyle::Comment) ||
              token.style_id ==
                  static_cast<int32_t>(ce::EditorStyle::String) ||
              token.style_id == static_cast<int32_t>(ce::EditorStyle::Url)) {
            need_text = true;
            break;
          }
        }
      }
      if (!need_text) continue;
      Utf16LineCursor& cursor = cursor_for(rel);
      std::vector<ce::DocumentHighlight> highlights;
      std::vector<ce::InlayHint> inlays;
      std::vector<ce::Diagnostic> diagnostics;
      std::vector<ce::LinkSpan> links;
      for (const sl::Token& token : tokens) {
        if (token.length == 0) continue;
        const std::string_view literal = cursor.Slice(token.start,
                                                      token.length);
        if (!word.empty() && literal == word) {
          highlights.push_back(
              {token.start, token.length, ce::DocumentHighlightKind::TEXT});
        }
        if (token.style_id ==
            static_cast<int32_t>(ce::EditorStyle::Comment)) {
          const size_t fixme = FindIgnoreCase(literal, "FIXME");
          const size_t todo = FindIgnoreCase(literal, "TODO");
          if (fixme != std::string::npos) {
            diagnostics.push_back(
                {token.start + static_cast<std::uint32_t>(Utf16Length(
                                   literal.substr(0, fixme))),
                 5, ce::DiagnosticSeverity::DIAG_ERROR});
          } else if (todo != std::string::npos) {
            diagnostics.push_back(
                {token.start + static_cast<std::uint32_t>(Utf16Length(
                                   literal.substr(0, todo))),
                 4, ce::DiagnosticSeverity::DIAG_WARNING});
          }
        } else if (token.style_id ==
                   static_cast<int32_t>(ce::EditorStyle::String)) {
          int32_t color = 0;
          if (ParseHexColor(literal, color)) {
            inlays.push_back(ce::InlayHint::Color(token.start, color));
          }
        } else if (token.style_id ==
                   static_cast<int32_t>(ce::EditorStyle::Url)) {
          if (!literal.empty()) {
            links.push_back(
                {token.start, token.length, std::string(literal)});
          }
        }
      }
      if (!highlights.empty()) {
        rich.document_highlights.values.emplace(line, std::move(highlights));
      }
      if (!inlays.empty()) {
        rich.inlay_hints.values.emplace(line, std::move(inlays));
      }
      if (!diagnostics.empty()) {
        rich.diagnostics.values.emplace(line, std::move(diagnostics));
      }
      if (!links.empty()) rich.links.values.emplace(line, std::move(links));
    }
  }
  const std::uint64_t adorn_us = us_since(t_adorn);
  if (is_cancelled()) {
    ++perf_rich_skipped;
    return;
  }

  if (need_whole_fold) {
    // Off-lock whole-document phase on the rich thread's own
    // analyzer. Stage1 can take the mutex and publish while this
    // runs; if it does, rich_cancel/stale make us discard the
    // Accept below, but completed caches are still published
    // when the revision is unchanged (scroll-only stage1).
    sl::Engine* whole_engine = engine.get();
    sl::SharedPtr<const sl::Syntax> whole_syntax = syntax;
    lock.unlock();
    if (!doc.whole_source) {
      doc.whole_source =
          std::make_shared<SnapshotLineSource>(kDefaultReadColumnCap);
    }
    doc.whole_source->SetSnapshot(context.document);
    const bool whole_same_gen =
        doc.whole_analyzer &&
        doc.whole_generation == context.document_generation;
    const bool whole_incremental =
        whole_same_gen && doc.whole_revision &&
        *doc.whole_revision == context.previous_text_revision &&
        *doc.whole_revision != context.text_revision &&
        !context.text_changes.empty();
    if (whole_incremental) {
      std::vector<sl::LineEdit> edits;
      edits.reserve(context.text_changes.size());
      for (const ce::TextChange& change : context.text_changes) {
        const auto start_line =
            static_cast<std::uint32_t>(change.range.start.line);
        const auto old_end =
            static_cast<std::uint32_t>(change.range.end.line);
        edits.push_back(sl::LineEdit{
            start_line, old_end,
            start_line + CountLineBreaks(change.new_text)});
      }
      sl::Budget local_budget{32, 0, 2000, &rich_cancel};
      doc.whole_analyzer->applyEdits(edits.data(), edits.size(),
                                     local_budget);
    } else if (!whole_same_gen || !doc.whole_revision ||
               *doc.whole_revision != context.text_revision) {
      sl::AnalyzerConfig config;
      config.tab_size = 4;
      config.max_line_bytes = 16384;
      config.approximate_lookback = 64;
      config.enable_indent_guides = true;
      config.enable_bracket_pairs = true;
      doc.whole_analyzer =
          whole_engine->createAnalyzer(whole_syntax, doc.whole_source,
                                       config);
    }
    doc.whole_generation = context.document_generation;
    doc.whole_revision = context.text_revision;

    std::optional<std::vector<ce::FoldRegion>> local_folds;
    std::uint64_t whole_fold_us = 0;
    if (need_whole_fold && !is_cancelled()) {
      const auto t_fold = std::chrono::steady_clock::now();
      sl::Budget fold_budget{0, 0, 20000, &rich_cancel};
      doc.whole_analyzer->queryIndentGuides(0, total_lines,
                                            doc.whole_fold_buf,
                                            fold_budget);
      if (!is_cancelled()) {
        local_folds.emplace();
        for (const auto& guide : doc.whole_fold_buf.guide_lines) {
          if (guide.start_line >= 0 && guide.end_line > guide.start_line) {
            local_folds->push_back(
                {static_cast<std::size_t>(guide.start_line),
                 static_cast<std::size_t>(guide.end_line)});
          }
        }
      }
      whole_fold_us = us_since(t_fold);
    }

    lock.lock();
    perf_fold_us_total += whole_fold_us;
    const bool revision_current =
        doc.revision && *doc.revision == context.text_revision &&
        doc.document_generation == context.document_generation;
    bool fold_filled = false;
    if (revision_current && local_folds) {
      rich.fold_regions = {*local_folds, ce::ApplyMode::ReplaceAll};
      fold_filled = true;
      folds = std::move(local_folds);
    }
    if (!revision_current || is_cancelled() ||
        (need_whole_fold && !folds)) {
      ++perf_rich_skipped;
      return;
    }
    // A scroll-only stage1 may have refreshed the cache while we
    // were off-lock; prefer the cached values over missing locals.
    if (need_whole_fold && !fold_filled && folds) {
      rich.fold_regions = {*folds, ce::ApplyMode::ReplaceAll};
    }
  }

  // P3: record the extended fingerprint for this settled content
  // so a later tab return can preserve analyzer/fold state.
  doc.extended_fingerprint = extended;
  if (!receiver.Accept(std::move(rich))) {
    ++perf_rich_skipped;
    return;
  }
  ++perf_rich_runs;
  perf_rich_us_total += us_since(t0);
  perf_adorn_us_total += adorn_us;
  log_perf();
}

SweetLineDecorationProvider::SweetLineDecorationProvider(std::string syntax_json,
                                                         std::string java_json,
                                                         std::string cpp_json,
                                                         std::string document_key)
    : analysis_(std::make_shared<Analysis>()) {
  analysis_->syntax_json = std::move(syntax_json);
  analysis_->java_syntax_json = std::move(java_json);
  analysis_->cpp_syntax_json = std::move(cpp_json);
  analysis_->document_key = std::move(document_key);
}

std::set<ce::DecorationType> SweetLineDecorationProvider::GetCapabilities() const {
  using Type = ce::DecorationType;
  return {Type::SyntaxHighlight, Type::OverlayHighlight, Type::IndentGuide,
          Type::BracketGuide, Type::FoldRegion, Type::DocumentHighlight,
          Type::Diagnostic, Type::InlayHint, Type::Link};
}

void SweetLineDecorationProvider::WarmUp() {
  std::thread([analysis = analysis_] {
    std::lock_guard lock(analysis->mutex);
    analysis->EnsureEngine();
  }).detach();
}

huxerui::Task<void> SweetLineDecorationProvider::ProvideDecorations(
    ce::DecorationContext context, ce::DecorationReceiver receiver) {
  // Always worker (upstream): UI thread never analyzes, whatever
  // the document size. Stage-1 publish inside the worker is what
  // keeps first frame coloured without blocking input.
#if defined(__EMSCRIPTEN__) && !defined(__EMSCRIPTEN_PTHREADS__)
  analysis_->AnalyzeAndPublish(context, receiver);
#else
  co_await worker_.Run(
      [](std::stop_token stop, std::shared_ptr<Analysis> analysis,
         ce::DecorationContext request, ce::DecorationReceiver target) {
        analysis->AnalyzeAndPublish(request, target, stop);
      },
      analysis_, std::move(context), receiver);
#endif
  co_return;
}

}  // namespace tiehuxer::editor
