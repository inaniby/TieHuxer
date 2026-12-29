// TieHuxer structured log events (user 2026-12-20: original 结绳
// build/log output carries hyperlinks, error locations that jump
// to the editor, and highlight colours; ours was one plain Text).
// Design: research/BUILD-LOG-OUTPUT-DESIGN-20261220.md. One event
// model shared by the 构建页, 日志页, plugin panel tabs and plugin
// diagnostics: severity + stage + spans, where highlight and
// hyperlink are the same span model (a FileLocation/Uri span is
// both coloured and clickable). Pure C++ (no HuxerUI) so parsing /
// classification / link targets are host-tested in
// tests/build_log_tests.cpp; src/build_log_page.cpp only renders.
//
// Producer side: compiler diagnostic text is classified here
// (reusing the line forms ParseDiagnostics knows); since compiler
// 56f2d33 the host also passes --diagnostics-json and parses the
// structured document (ParseDiagnosticsJson below) into the same
// event shape, deduplicating the text form.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace tiehuxer::core {

enum class LogSeverity { Debug, Info, Note, Warning, Error, Success };

enum class SpanKind {
  Plain,
  Severity,      // the level word itself (error:/警告/…)
  FileLocation,  // clickable: file + line + column
  Uri,           // clickable: external URI
  Code,          // diagnostic code (TD-F-301) / quoted code
  Keyword,       // stage / host keywords
  Timestamp,     // [12:03:45] style prefix
  Path,          // non-location path (product output etc.)
};

struct LogSpan {
  SpanKind kind = SpanKind::Plain;
  std::string text;
  // FileLocation target. `file` may be empty for "at 3:4" style
  // diagnostics; the jump resolves it against the entry file.
  std::string file;
  int line = 0;    // 1-based; 0 = unknown
  int column = 0;  // 1-based; 0 = unknown
  // Diagnostic end span (compiler 0497298 endLine/endColumn, real
  // spans); 0 = unknown, jump then selects from column to line end.
  int end_line = 0;
  int end_column = 0;
  std::string uri; // Uri target
};

struct LogEvent {
  LogSeverity severity = LogSeverity::Info;
  std::string stage;  // 准备/编译/打包/安装/运行/插件id…; may be empty
  std::int64_t timestamp_ms = 0;  // 0 = unknown (parsed lines)
  std::vector<LogSpan> spans;
  std::string raw;  // original line (copy / persistence)
  // Source excerpt for located Error/Warning events (user
  // 2026-12-20: a bare location link does not say what the error
  // is; show the offending line with a ^ under the column so it
  // reads without jumping). excerpt is "13 | 结束 类", caret the
  // aligned "   |      ^" line (empty when column unknown).
  // Attached to the event so 日志等级 filtering / note folding
  // treat it as part of the diagnostic, not a separate row.
  std::string excerpt;
  std::string caret;
  // Fix suggestion (compiler 0497298 suggestion field, null when
  // none): rendered as a 建议： row under the excerpt, part of
  // the event so filtering/folding treat it as the diagnostic.
  std::string suggestion;
};

// Severity word used by plugin API / SDK （信息/警告/错误/成功/调试/
// 提示， also accepts error/warning/info/debug/note/success).
// Returns false for an unknown word (caller fails closed by name).
bool ParseLogSeverity(std::string_view word, LogSeverity* out);
const char* LogSeverityName(LogSeverity severity);  // 信息/警告/…

// Classify one build-log line into an event: severity from the
// compiler level marker (": error:" / ": warning:" / ": note:"),
// host failure/success wording, and spans for file locations
// ("path.t:12:3", "at 12:3"), URIs, TD codes and timestamps.
// `stage_hint` is the running stage; host progress lines move it
// （开始构建→准备， 正在触发安装→安装， …) -- see StageForBuildLine.
// `project_path` (current project root, may be empty) relativises
// location display text (源代码/初始代码.t:13:4, never the full
// /sdcard/... path -- user 2026-12-20) while span.file keeps the
// absolute jump target, and lets located errors/warnings carry a
// source excerpt read from the resolved file.
LogEvent ParseBuildLogLine(std::string_view line,
                           std::string_view stage_hint,
                           std::string_view project_path = "");

// Runtime-log line （日志页）: logcat-style level letters/words,
// crash markers, stack frames "at pkg.Class(File.t:12)" and plain
// app output classify into the same event shape.
LogEvent ParseRuntimeLogLine(std::string_view line);

// Whole-buffer parse with stage tracking across lines.
std::vector<LogEvent> ParseBuildLog(std::string_view log,
                                    std::string_view project_path = "");
std::vector<LogEvent> ParseRuntimeLog(std::string_view log);

// Stage a build line belongs to, given the previous stage. Host
// markers move the stage; compiler lines stay in 编译.
std::string StageForBuildLine(std::string_view line,
                              std::string_view previous);

struct LogSummary {
  std::size_t total = 0;
  std::size_t errors = 0;
  std::size_t warnings = 0;
  std::size_t notes = 0;
  std::size_t successes = 0;
  // Index of the first Error event, or npos. The summary row
  // click jumps here.
  std::size_t first_error = std::string::npos;
};

LogSummary SummarizeLog(const std::vector<LogEvent>& events);

enum class LogFilter {
  All,             // 全部 (incl. Debug/Note)
  InfoAndAbove,    // Info 及以上 (Info/Note/Warning/Error/Success)
  WarningAndAbove, // Warning 及以上 (Warning/Error)
  ErrorsWarnings,  // legacy alias of WarningAndAbove
  ErrorsOnly,      // Error 及以上 (only Error)
};

// Original 日志等级 sheet index (0 全部 / 1 Info 及以上 /
// 2 Warning 及以上 / 3 Error 及以上) -> filter; out-of-range
// falls back to InfoAndAbove (original default current).
LogFilter LogLevelFilter(int level);

// One rendered row: either an event, or a folded run of note
// events (the pre-existing note folding, now severity-based).
struct LogRow {
  bool folded_notes = false;
  std::size_t folded_count = 0;
  std::size_t event_index = 0;  // into the events vector
};

// Rows to render under a filter. Note events fold into one
// placeholder row unless show_all; the filter then applies to the
// remaining events (folded placeholders only show under All).
std::vector<LogRow> VisibleLogRows(const std::vector<LogEvent>& events,
                                   LogFilter filter, bool show_all);

// First clickable location in an event, or nullptr.
const LogSpan* FirstLocationSpan(const LogEvent& event);

// Link target encoding for the renderer (HuxerUI TextSpan::Link
// takes a Uri; file targets ride a tiehuxer:// scheme the host
// decodes, external URIs pass through unchanged).
std::string EncodeLogLink(const LogSpan& span);
struct LogLinkTarget {
  bool is_file = false;
  std::string file;
  int line = 0;
  int column = 0;
  int end_line = 0;    // 0 = unknown (single-point jump)
  int end_column = 0;
  std::string uri;  // external URI when !is_file
};
bool DecodeLogLink(std::string_view target, LogLinkTarget* out);

// Resolve a location span to an absolute path for the editor jump:
// absolute stays, relative joins the project, empty file falls
// back to the entry file (relative to the project). A path that
// contains the project-relative tail （源代码/…) is rebased onto
// the project when the literal path is not under it.
std::string ResolveLogFilePath(const std::string& file,
                               const std::string& project_path,
                               const std::string& entry_file);

// Display form of a diagnostic file path: project-relative when
// under the project root （源代码/初始代码.t), rope-relative from
// 绳包/ for library files outside it, else the bare file name.
// Display only -- the jump target stays the absolute path.
std::string DisplayLogPath(const std::string& file,
                           const std::string& project_path);

// Format one source line as an excerpt + caret pair:
//   13 | 结束 类
//      |      ^
// `column` is the compiler's 1-based character column; the caret
// aligns by display width (CJK = 2 cells, tab expanded to 4), so
// it lands under the character in a monospace rendering. Long
// lines window around the column with … markers. caret is empty
// when column <= 0. Pure formatting (host-tested); file reading
// is AttachSourceExcerpt's job.
void FormatSourceExcerpt(const std::string& source_line, int line_no,
                         int column, std::string* excerpt,
                         std::string* caret);

// Read `line_no` (1-based) from `path` and format the excerpt.
// False (outputs untouched) when the file/line cannot be read --
// the diagnostic row then shows without an excerpt, never fails.
bool ReadSourceExcerpt(const std::string& path, int line_no,
                       int column, std::string* excerpt,
                       std::string* caret);

// Compiler column (1-based character index) -> UTF-16 offset in
// the line, for the editor jump. The column counts characters,
// not bytes: 13:4 on "结束 类" is 类 (UTF-16 offset 3); treating
// it as a byte offset landed after 结 (user video 2026-12-20).
std::size_t CharColumnToUtf16Offset(const std::string& line_text,
                                    int column);

// Plugin-produced event （诊断.上报位置/上报链接/上报事件）: message
// text plus an optional location or URI span appended after it,
// so plugin output gets the same highlight + click behaviour.
LogEvent MakePluginLogEvent(LogSeverity severity, std::string stage,
                            const std::string& message,
                            const std::string& file, int line,
                            int column, const std::string& uri);

// Compiler --diagnostics-json (56f2d33): stderr's last line is one
// JSON document {"success":bool,"diagnostics":[{severity,level,
// message,file,line,column,endLine,endColumn,code,suggestion}]};
// file/line/column are 1-based, unknown is ""/0/0, code is a TD-F
// code or "", suggestion is a fix hint string or null (0497298),
// endLine/endColumn the real end span (0 when unknown).
struct JsonDiagnostic {
  LogSeverity severity = LogSeverity::Info;
  std::string message;
  std::string file;
  int line = 0;
  int column = 0;
  int end_line = 0;
  int end_column = 0;
  std::string code;
  std::string suggestion;  // empty when JSON null / absent
};
// False when the line is not that document (caller falls back to
// text parsing). success may be nullptr.
bool ParseDiagnosticsJson(std::string_view line,
                          std::vector<JsonDiagnostic>* out,
                          bool* success);
// True for diagnostics inside a rope/basic library （绳包/ or a
// stdlib tree): the --linux build always carries library TD-F-301
// warnings the user cannot act on, so they render folded (note).
bool IsLibraryDiagnosticFile(const std::string& file);
// Render one JSON diagnostic as a build-log line the text parser
// classifies with severity colour, code highlight and a clickable
// file:line:column span; library warnings render as note (folded).
std::string RenderJsonDiagnostic(const JsonDiagnostic& diag);

}  // namespace tiehuxer::core
