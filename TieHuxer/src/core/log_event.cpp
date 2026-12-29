// See log_event.h.
#include "log_event.h"

#include <algorithm>
#include <cstdio>
#include <fstream>
#include <sys/stat.h>
#include <unordered_map>

#include "build_log.h"

namespace tiehuxer::core {
namespace {

bool IsDigit(char c) { return c >= '0' && c <= '9'; }

bool Contains(std::string_view text, std::string_view needle) {
  return text.find(needle) != std::string_view::npos;
}

bool StartsWith(std::string_view text, std::string_view prefix) {
  return text.size() >= prefix.size() &&
         text.compare(0, prefix.size(), prefix) == 0;
}

// Percent-encode everything outside the URI unreserved set so a
// Chinese file path survives HuxerUI Uri validation (ASCII only).
std::string PercentEncode(std::string_view text) {
  static constexpr char kHex[] = "0123456789ABCDEF";
  std::string out;
  for (const unsigned char c : text) {
    const bool unreserved = (c >= 'a' && c <= 'z') ||
                            (c >= 'A' && c <= 'Z') ||
                            (c >= '0' && c <= '9') || c == '-' ||
                            c == '_' || c == '.' || c == '~' || c == '/';
    if (unreserved) {
      out.push_back(static_cast<char>(c));
    } else {
      out.push_back('%');
      out.push_back(kHex[c >> 4]);
      out.push_back(kHex[c & 0xF]);
    }
  }
  return out;
}

std::string PercentDecode(std::string_view text) {
  const auto hex = [](char c) -> int {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
  };
  std::string out;
  for (std::size_t i = 0; i < text.size(); ++i) {
    if (text[i] == '%' && i + 2 < text.size() && hex(text[i + 1]) >= 0 &&
        hex(text[i + 2]) >= 0) {
      out.push_back(
          static_cast<char>(hex(text[i + 1]) * 16 + hex(text[i + 2])));
      i += 2;
    } else {
      out.push_back(text[i]);
    }
  }
  return out;
}

struct FoundSpan {
  std::size_t begin = 0;
  std::size_t end = 0;
  LogSpan span;
};

// "path.t:12:3" / "path.java:12" style locations. Extension set is
// the source-ish files a diagnostic can name; the path backtracks
// to a whitespace/quote/paren boundary (same rule ParseDiagnostics
// uses, so both parsers agree on the file).
void FindFileLocations(std::string_view line,
                       std::vector<FoundSpan>* found) {
  static constexpr std::string_view kExts[] = {
      ".t:", ".java:", ".xml:", ".json:", ".md:", ".kt:", ".cpp:",
      ".h:", ".tly:"};
  for (const std::string_view ext : kExts) {
    std::size_t search = 0;
    while (true) {
      const std::size_t dot = line.find(ext, search);
      if (dot == std::string_view::npos) break;
      search = dot + ext.size();
      std::size_t pos = dot + ext.size();
      if (pos >= line.size() || !IsDigit(line[pos])) continue;
      int line_no = 0;
      while (pos < line.size() && IsDigit(line[pos])) {
        line_no = line_no * 10 + (line[pos++] - '0');
      }
      int column = 0;
      if (pos + 1 < line.size() && line[pos] == ':' &&
          IsDigit(line[pos + 1])) {
        ++pos;
        while (pos < line.size() && IsDigit(line[pos])) {
          column = column * 10 + (line[pos++] - '0');
        }
      }
      // Optional end span "-endLine:endColumn" (rendered JSON
      // diagnostics, compiler 0497298).
      int end_line = 0;
      int end_column = 0;
      if (pos + 1 < line.size() && line[pos] == '-' &&
          IsDigit(line[pos + 1])) {
        std::size_t p = pos + 1;
        int el = 0;
        while (p < line.size() && IsDigit(line[p])) {
          el = el * 10 + (line[p++] - '0');
        }
        if (p + 1 < line.size() && line[p] == ':' &&
            IsDigit(line[p + 1])) {
          ++p;
          int ec = 0;
          while (p < line.size() && IsDigit(line[p])) {
            ec = ec * 10 + (line[p++] - '0');
          }
          end_line = el;
          end_column = ec;
          pos = p;
        }
      }
      std::size_t start = dot;
      while (start > 0) {
        const char c = line[start - 1];
        if (c == ' ' || c == '\t' || c == '"' || c == '\'' || c == '(' ||
            c == '[') {
          break;
        }
        --start;
      }
      if (start == dot) continue;  // bare ".t:12" is not a path
      LogSpan span;
      span.kind = SpanKind::FileLocation;
      span.text = std::string(line.substr(start, pos - start));
      span.file = std::string(
          line.substr(start, dot + ext.size() - 1 - start));
      span.line = line_no;
      span.column = column;
      span.end_line = end_line;
      span.end_column = end_column;
      found->push_back({start, pos, std::move(span)});
    }
  }
}

// "TD-F-201 at 3:4" / "unresolved call 'x' at /path.t:561:9": the
// bare "at line:col" form carries no file (entry-file fallback at
// jump time). Only when no file location already covers it.
void FindBareAtLocations(std::string_view line,
                         std::vector<FoundSpan>* found) {
  std::size_t search = 0;
  while (true) {
    const std::size_t at = line.find(" at ", search);
    if (at == std::string_view::npos) break;
    search = at + 4;
    std::size_t pos = at + 4;
    if (pos >= line.size() || !IsDigit(line[pos])) continue;
    const std::size_t begin = pos;
    int line_no = 0;
    while (pos < line.size() && IsDigit(line[pos])) {
      line_no = line_no * 10 + (line[pos++] - '0');
    }
    int column = 0;
    if (pos + 1 < line.size() && line[pos] == ':' &&
        IsDigit(line[pos + 1])) {
      ++pos;
      while (pos < line.size() && IsDigit(line[pos])) {
        column = column * 10 + (line[pos++] - '0');
      }
    } else {
      continue;  // "at 3" alone is prose, not a location
    }
    LogSpan span;
    span.kind = SpanKind::FileLocation;
    span.text = std::string(line.substr(begin, pos - begin));
    span.line = line_no;
    span.column = column;
    found->push_back({begin, pos, std::move(span)});
  }
}

void FindUris(std::string_view line, std::vector<FoundSpan>* found) {
  for (const std::string_view scheme :
       {std::string_view("https://"), std::string_view("http://")}) {
    std::size_t search = 0;
    while (true) {
      const std::size_t begin = line.find(scheme, search);
      if (begin == std::string_view::npos) break;
      std::size_t end = begin;
      while (end < line.size()) {
        const char c = line[end];
        if (c == ' ' || c == '\t' || c == '"' || c == '\'' || c == ')' ||
            c == ']' || c == '>' || static_cast<unsigned char>(c) >= 0x80) {
          break;
        }
        ++end;
      }
      search = end;
      LogSpan span;
      span.kind = SpanKind::Uri;
      span.text = std::string(line.substr(begin, end - begin));
      span.uri = span.text;
      found->push_back({begin, end, std::move(span)});
    }
  }
}

// Diagnostic codes TD-F-301 / TD-E-1 and friends.
void FindCodes(std::string_view line, std::vector<FoundSpan>* found) {
  std::size_t search = 0;
  while (true) {
    const std::size_t begin = line.find("TD-", search);
    if (begin == std::string_view::npos) break;
    search = begin + 3;
    std::size_t pos = begin + 3;
    // TD-<letter>-<digits>
    if (pos + 2 >= line.size() || line[pos + 1] != '-') continue;
    const char letter = line[pos];
    if (!((letter >= 'A' && letter <= 'Z') ||
          (letter >= 'a' && letter <= 'z'))) {
      continue;
    }
    pos += 2;
    if (!IsDigit(line[pos])) continue;
    while (pos < line.size() && IsDigit(line[pos])) ++pos;
    LogSpan span;
    span.kind = SpanKind::Code;
    span.text = std::string(line.substr(begin, pos - begin));
    found->push_back({begin, pos, std::move(span)});
  }
}

// Severity marker word: ": error:" / ": warning:" / ": note:" or a
// leading "error:" etc. The span covers the word only.
void FindSeverityWord(std::string_view line, LogSeverity severity,
                      std::vector<FoundSpan>* found) {
  const char* word = nullptr;
  switch (severity) {
    case LogSeverity::Error: word = "error"; break;
    case LogSeverity::Warning: word = "warning"; break;
    case LogSeverity::Note: word = "note"; break;
    default: return;
  }
  const std::string marker = std::string(": ") + word + ":";
  std::size_t begin = line.find(marker);
  if (begin != std::string_view::npos) {
    begin += 2;
  } else if (StartsWith(line, std::string(word) + ":")) {
    begin = 0;
  } else {
    return;
  }
  LogSpan span;
  span.kind = SpanKind::Severity;
  span.text = word;
  found->push_back({begin, begin + std::string_view(word).size(),
                    std::move(span)});
}

// Leading "[12:03:45]" or "12:03:45" timestamp.
void FindTimestamp(std::string_view line,
                   std::vector<FoundSpan>* found) {
  std::size_t pos = 0;
  if (pos < line.size() && line[pos] == '[') ++pos;
  const std::size_t begin = pos;
  const auto two_digits = [&](std::size_t at) {
    return at + 1 < line.size() && IsDigit(line[at]) &&
           IsDigit(line[at + 1]);
  };
  if (!two_digits(pos) || pos + 7 >= line.size() || line[pos + 2] != ':' ||
      !two_digits(pos + 3) || line[pos + 5] != ':' ||
      !two_digits(pos + 6)) {
    return;
  }
  std::size_t end = pos + 8;
  if (end < line.size() && line[end] == ']') ++end;
  LogSpan span;
  span.kind = SpanKind::Timestamp;
  span.text = std::string(line.substr(begin == 1 ? 0 : begin,
                                      end - (begin == 1 ? 0 : begin)));
  found->push_back({begin == 1 ? 0 : begin, end, std::move(span)});
}

// Merge found spans into a full span list: sorted, overlaps
// dropped (earlier/longer wins), gaps become Plain spans so the
// concatenated span text always equals the raw line.
std::vector<LogSpan> AssembleSpans(std::string_view line,
                                   std::vector<FoundSpan> found) {
  std::sort(found.begin(), found.end(),
            [](const FoundSpan& a, const FoundSpan& b) {
              if (a.begin != b.begin) return a.begin < b.begin;
              return a.end > b.end;
            });
  std::vector<LogSpan> spans;
  std::size_t cursor = 0;
  for (FoundSpan& item : found) {
    if (item.begin < cursor) continue;  // overlapped by an earlier span
    if (item.begin > cursor) {
      LogSpan plain;
      plain.kind = SpanKind::Plain;
      plain.text = std::string(line.substr(cursor, item.begin - cursor));
      spans.push_back(std::move(plain));
    }
    cursor = item.end;
    spans.push_back(std::move(item.span));
  }
  if (cursor < line.size()) {
    LogSpan plain;
    plain.kind = SpanKind::Plain;
    plain.text = std::string(line.substr(cursor));
    spans.push_back(std::move(plain));
  }
  if (spans.empty()) {
    LogSpan plain;
    plain.text = std::string(line);
    spans.push_back(std::move(plain));
  }
  return spans;
}

LogSeverity ClassifyBuildLine(std::string_view line) {
  if (IsBuildNoteLine(line)) return LogSeverity::Note;
  if (Contains(line, ": error:") || StartsWith(line, "error:") ||
      Contains(line, "构建失败") || Contains(line, "打包失败") ||
      Contains(line, "安装触发失败") || Contains(line, "解包失败") ||
      Contains(line, "失败：") || Contains(line, "错误：")) {
    return LogSeverity::Error;
  }
  if (Contains(line, ": warning:") || StartsWith(line, "warning:") ||
      Contains(line, "警告：") || Contains(line, "（警告")) {
    return LogSeverity::Warning;
  }
  if (Contains(line, "构建成功") || Contains(line, "已产出") ||
      Contains(line, "已提交系统安装") || Contains(line, "已就绪") ||
      Contains(line, "已解包") || Contains(line, "已安装并启用") ||
      Contains(line, "保活已启动") || Contains(line, "打包成功")) {
    return LogSeverity::Success;
  }
  if (StartsWith(line, "[插件错误]")) return LogSeverity::Error;
  if (StartsWith(line, "[插件警告]")) return LogSeverity::Warning;
  return LogSeverity::Info;
}

}  // namespace

bool ParseLogSeverity(std::string_view word, LogSeverity* out) {
  struct Entry {
    std::string_view word;
    LogSeverity severity;
  };
  static constexpr Entry kEntries[] = {
      {"信息", LogSeverity::Info},     {"info", LogSeverity::Info},
      {"警告", LogSeverity::Warning},  {"warning", LogSeverity::Warning},
      {"warn", LogSeverity::Warning},  {"错误", LogSeverity::Error},
      {"error", LogSeverity::Error},   {"成功", LogSeverity::Success},
      {"success", LogSeverity::Success}, {"调试", LogSeverity::Debug},
      {"debug", LogSeverity::Debug},   {"提示", LogSeverity::Note},
      {"note", LogSeverity::Note},
  };
  for (const Entry& entry : kEntries) {
    if (word == entry.word) {
      *out = entry.severity;
      return true;
    }
  }
  return false;
}

const char* LogSeverityName(LogSeverity severity) {
  switch (severity) {
    case LogSeverity::Debug: return "调试";
    case LogSeverity::Info: return "信息";
    case LogSeverity::Note: return "提示";
    case LogSeverity::Warning: return "警告";
    case LogSeverity::Error: return "错误";
    case LogSeverity::Success: return "成功";
  }
  return "信息";
}

std::string StageForBuildLine(std::string_view line,
                              std::string_view previous) {
  if (Contains(line, "开始构建") || Contains(line, "开始打包") ||
      Contains(line, "编译载荷")) {
    return "准备";
  }
  if (Contains(line, "正在触发安装") || Contains(line, "已提交系统安装") ||
      Contains(line, "安装未知应用") || Contains(line, "保活")) {
    return "安装";
  }
  if (Contains(line, "已产出") || Contains(line, "插件包已产出")) {
    return "打包";
  }
  if (Contains(line, "终端执行") || Contains(line, "正在预览")) {
    return "运行";
  }
  if (StartsWith(line, "aster ") || Contains(line, ": note:") ||
      Contains(line, ": error:") || Contains(line, ": warning:")) {
    return "编译";
  }
  return std::string(previous);
}

LogEvent ParseBuildLogLine(std::string_view line,
                           std::string_view stage_hint,
                           std::string_view project_path) {
  LogEvent event;
  event.severity = ClassifyBuildLine(line);
  event.stage = StageForBuildLine(line, stage_hint);
  event.raw = std::string(line);
  std::vector<FoundSpan> found;
  FindTimestamp(line, &found);
  FindSeverityWord(line, event.severity, &found);
  FindFileLocations(line, &found);
  FindBareAtLocations(line, &found);
  FindUris(line, &found);
  FindCodes(line, &found);
  event.spans = AssembleSpans(line, std::move(found));
  // Display relativisation (user 2026-12-20): the link text shows
  // the project-relative path; span.file keeps the absolute jump
  // target. Raw line (copy) is unchanged.
  for (LogSpan& span : event.spans) {
    if (span.kind != SpanKind::FileLocation || span.file.empty()) {
      continue;
    }
    span.text = DisplayLogPath(span.file, std::string(project_path)) +
                ":" + std::to_string(span.line);
    if (span.column > 0) {
      span.text += ":" + std::to_string(span.column);
    }
    if (span.end_line > 0 && span.end_column > 0 &&
        (span.end_line != span.line ||
         span.end_column != span.column)) {
      span.text += "-" + std::to_string(span.end_line) + ":" +
                   std::to_string(span.end_column);
    }
  }
  // Source excerpt under located errors/warnings so the row says
  // what is wrong without a jump. Library warnings render as
  // folded notes, so they never reach here.
  if (event.severity == LogSeverity::Error ||
      event.severity == LogSeverity::Warning) {
    if (const LogSpan* loc = FirstLocationSpan(event);
        loc && !loc->file.empty() && loc->line > 0) {
      const std::string path = ResolveLogFilePath(
          loc->file, std::string(project_path), "");
      ReadSourceExcerpt(path, loc->line, loc->column,
                        &event.excerpt, &event.caret);
    }
  }
  return event;
}

LogEvent ParseRuntimeLogLine(std::string_view line) {
  LogEvent event;
  event.stage = "运行";
  event.raw = std::string(line);
  // Level classification: logcat letters, level words, crash
  // markers, plugin prefixes, 调试输出/控制台 host prefixes.
  LogSeverity severity = LogSeverity::Info;
  if (StartsWith(line, "[插件错误]") || Contains(line, "FATAL") ||
      Contains(line, "崩溃") || Contains(line, "Exception") ||
      Contains(line, "Error:") || Contains(line, " E/") ||
      StartsWith(line, "E/")) {
    severity = LogSeverity::Error;
  } else if (StartsWith(line, "[插件警告]") || Contains(line, " W/") ||
             StartsWith(line, "W/") || Contains(line, "WARN")) {
    severity = LogSeverity::Warning;
  } else if (Contains(line, " D/") || StartsWith(line, "D/") ||
             Contains(line, "DEBUG")) {
    severity = LogSeverity::Debug;
  }
  event.severity = severity;
  std::vector<FoundSpan> found;
  FindTimestamp(line, &found);
  FindFileLocations(line, &found);
  FindUris(line, &found);
  FindCodes(line, &found);
  event.spans = AssembleSpans(line, std::move(found));
  return event;
}

namespace {

std::vector<LogEvent> ParseLogLines(std::string_view log, bool runtime,
                                    std::string_view project_path) {
  std::vector<LogEvent> events;
  std::string stage;
  std::size_t pos = 0;
  while (pos < log.size()) {
    const std::size_t newline = log.find('\n', pos);
    const std::size_t end =
        newline == std::string_view::npos ? log.size() : newline;
    const std::string_view line = log.substr(pos, end - pos);
    if (!line.empty()) {
      // A 建议： line right after a diagnostic is that diagnostic's
      // fix suggestion (compiler suggestion field, rendered by
      // compiler.cpp as its own line): merge it into the event so
      // level filtering / folding keep it with the error instead
      // of a stray note row.
      constexpr std::string_view kSuggestion = "建议：";
      if (!runtime && !events.empty() &&
          StartsWith(line, kSuggestion) &&
          (events.back().severity == LogSeverity::Error ||
           events.back().severity == LogSeverity::Warning) &&
          events.back().suggestion.empty()) {
        events.back().suggestion =
            std::string(line.substr(kSuggestion.size()));
      } else {
        LogEvent event =
            runtime ? ParseRuntimeLogLine(line)
                    : ParseBuildLogLine(line, stage, project_path);
        stage = event.stage;
        events.push_back(std::move(event));
      }
    }
    if (newline == std::string_view::npos) break;
    pos = newline + 1;
  }
  return events;
}

}  // namespace

std::vector<LogEvent> ParseBuildLog(std::string_view log,
                                    std::string_view project_path) {
  return ParseLogLines(log, false, project_path);
}

std::vector<LogEvent> ParseRuntimeLog(std::string_view log) {
  return ParseLogLines(log, true, "");
}

LogSummary SummarizeLog(const std::vector<LogEvent>& events) {
  LogSummary summary;
  summary.total = events.size();
  std::size_t first_located = std::string::npos;
  for (std::size_t i = 0; i < events.size(); ++i) {
    if (first_located == std::string::npos &&
        FirstLocationSpan(events[i]) != nullptr) {
      first_located = i;
    }
    switch (events[i].severity) {
      case LogSeverity::Error:
        ++summary.errors;
        // Prefer the first error that carries a file location so
        // the summary-row click can jump; a bare "构建失败" line
        // often precedes the located diagnostic.
        if (summary.first_error == std::string::npos ||
            (FirstLocationSpan(events[summary.first_error]) ==
                 nullptr &&
             FirstLocationSpan(events[i]) != nullptr)) {
          summary.first_error = i;
        }
        break;
      case LogSeverity::Warning: ++summary.warnings; break;
      case LogSeverity::Note: ++summary.notes; break;
      case LogSeverity::Success: ++summary.successes; break;
      default: break;
    }
  }
  // The located diagnostic may classify as Note (TD- note lines)
  // while the Error lines are bare summaries; the summary click
  // should still land on the located diagnostic.
  if (summary.errors > 0 &&
      (summary.first_error == std::string::npos ||
       FirstLocationSpan(events[summary.first_error]) == nullptr) &&
      first_located != std::string::npos) {
    summary.first_error = first_located;
  }
  return summary;
}

LogFilter LogLevelFilter(int level) {
  switch (level) {
    case 0: return LogFilter::All;
    case 2: return LogFilter::WarningAndAbove;
    case 3: return LogFilter::ErrorsOnly;
    case 1:
    default: return LogFilter::InfoAndAbove;
  }
}

std::vector<LogRow> VisibleLogRows(const std::vector<LogEvent>& events,
                                   LogFilter filter, bool show_all) {
  std::vector<LogRow> rows;
  std::size_t folded_run = 0;
  const auto flush_run = [&] {
    if (folded_run == 0) return;
    if (filter == LogFilter::All ||
        filter == LogFilter::InfoAndAbove) {
      LogRow row;
      row.folded_notes = true;
      row.folded_count = folded_run;
      rows.push_back(row);
    }
    folded_run = 0;
  };
  for (std::size_t i = 0; i < events.size(); ++i) {
    const LogEvent& event = events[i];
    if (event.severity == LogSeverity::Note && !show_all) {
      ++folded_run;
      continue;
    }
    flush_run();
    const bool visible =
        filter == LogFilter::All ||
        (filter == LogFilter::InfoAndAbove &&
         event.severity != LogSeverity::Debug) ||
        ((filter == LogFilter::WarningAndAbove ||
          filter == LogFilter::ErrorsWarnings) &&
         (event.severity == LogSeverity::Error ||
          event.severity == LogSeverity::Warning)) ||
        (filter == LogFilter::ErrorsOnly &&
         event.severity == LogSeverity::Error);
    if (visible) {
      LogRow row;
      row.event_index = i;
      rows.push_back(row);
    }
  }
  flush_run();
  return rows;
}

const LogSpan* FirstLocationSpan(const LogEvent& event) {
  for (const LogSpan& span : event.spans) {
    if (span.kind == SpanKind::FileLocation) return &span;
  }
  return nullptr;
}

std::string EncodeLogLink(const LogSpan& span) {
  if (span.kind == SpanKind::Uri) return span.uri;
  std::string target = "tiehuxer://file?path=" +
                       PercentEncode(span.file) +
                       "&line=" + std::to_string(span.line) +
                       "&col=" + std::to_string(span.column);
  if (span.end_line > 0 && span.end_column > 0) {
    target += "&endline=" + std::to_string(span.end_line) +
              "&endcol=" + std::to_string(span.end_column);
  }
  return target;
}

bool DecodeLogLink(std::string_view target, LogLinkTarget* out) {
  constexpr std::string_view kPrefix = "tiehuxer://file?";
  if (!StartsWith(target, kPrefix)) {
    if (StartsWith(target, "http://") || StartsWith(target, "https://")) {
      out->is_file = false;
      out->uri = std::string(target);
      return true;
    }
    return false;
  }
  out->is_file = true;
  out->file.clear();
  out->line = 0;
  out->column = 0;
  out->end_line = 0;
  out->end_column = 0;
  std::string_view query = target.substr(kPrefix.size());
  while (!query.empty()) {
    const std::size_t amp = query.find('&');
    const std::string_view pair =
        amp == std::string_view::npos ? query : query.substr(0, amp);
    const std::size_t eq = pair.find('=');
    if (eq != std::string_view::npos) {
      const std::string_view key = pair.substr(0, eq);
      const std::string value = PercentDecode(pair.substr(eq + 1));
      if (key == "path") out->file = value;
      if (key == "line") out->line = std::atoi(value.c_str());
      if (key == "col") out->column = std::atoi(value.c_str());
      if (key == "endline") out->end_line = std::atoi(value.c_str());
      if (key == "endcol") out->end_column = std::atoi(value.c_str());
    }
    if (amp == std::string_view::npos) break;
    query = query.substr(amp + 1);
  }
  return true;
}

std::string ResolveLogFilePath(const std::string& file,
                               const std::string& project_path,
                               const std::string& entry_file) {
  const auto join = [](const std::string& base,
                       const std::string& rel) {
    if (base.empty()) return rel;
    if (!base.empty() && base.back() == '/') return base + rel;
    return base + "/" + rel;
  };
  if (file.empty()) {
    return entry_file.empty() ? std::string{}
                              : join(project_path, entry_file);
  }
  if (file.front() == '/') {
    // Compiler paths may point into the payload extraction or a
    // staged copy; when the tail from 源代码/ (or 绳包/) exists
    // under the project, prefer the project copy the user edits.
    for (const char* marker : {"/源代码/", "/绳包/"}) {
      const std::size_t at = file.find(marker);
      if (at != std::string::npos && !project_path.empty() &&
          file.compare(0, project_path.size(), project_path) != 0) {
        return join(project_path, file.substr(at + 1));
      }
    }
    return file;
  }
  return join(project_path, file);
}

std::string DisplayLogPath(const std::string& file,
                           const std::string& project_path) {
  if (file.empty()) return file;
  std::string project = project_path;
  while (project.size() > 1 && project.back() == '/') {
    project.pop_back();
  }
  if (!project.empty() && file.size() > project.size() &&
      file.compare(0, project.size(), project) == 0 &&
      file[project.size()] == '/') {
    return file.substr(project.size() + 1);
  }
  if (file.front() != '/') {
    return file.rfind("./", 0) == 0 ? file.substr(2) : file;
  }
  // Outside the project: rope-relative for library files, source
  // tail for staged copies, bare name otherwise -- never the
  // full /sdcard/... path in the log row.
  for (const char* marker : {"/绳包/", "/源代码/"}) {
    const std::size_t at = file.find(marker);
    if (at != std::string::npos) return file.substr(at + 1);
  }
  const std::size_t slash = file.rfind('/');
  return slash == std::string::npos ? file : file.substr(slash + 1);
}

namespace {

// One UTF-8 codepoint at byte offset `i`: byte length + value.
// Invalid bytes decode as length 1 so formatting never stalls.
struct Codepoint {
  std::size_t bytes = 1;
  unsigned value = 0;
};
Codepoint DecodeUtf8(const std::string& text, std::size_t i) {
  const auto b = static_cast<unsigned char>(text[i]);
  if (b < 0x80) return {1, b};
  const std::size_t len = b >= 0xF0 ? 4 : b >= 0xE0 ? 3 : b >= 0xC0 ? 2 : 1;
  if (len == 1 || i + len > text.size()) return {1, b};
  unsigned value = b & (len == 2 ? 0x1F : len == 3 ? 0x0F : 0x07);
  for (std::size_t k = 1; k < len; ++k) {
    const auto c = static_cast<unsigned char>(text[i + k]);
    if ((c & 0xC0) != 0x80) return {1, b};
    value = (value << 6) | (c & 0x3F);
  }
  return {len, value};
}

// Terminal-style display width: East Asian wide/fullwidth = 2,
// combining marks = 0, everything else = 1.
int DisplayWidth(unsigned cp) {
  if ((cp >= 0x0300 && cp <= 0x036F) ||
      (cp >= 0x20D0 && cp <= 0x20FF) ||
      (cp >= 0xFE20 && cp <= 0xFE2F)) {
    return 0;
  }
  if ((cp >= 0x1100 && cp <= 0x115F) ||
      (cp >= 0x2E80 && cp <= 0xA4CF && cp != 0x303F) ||
      (cp >= 0xAC00 && cp <= 0xD7A3) ||
      (cp >= 0xF900 && cp <= 0xFAFF) ||
      (cp >= 0xFE30 && cp <= 0xFE6F) ||
      (cp >= 0xFF00 && cp <= 0xFF60) ||
      (cp >= 0xFFE0 && cp <= 0xFFE6) ||
      (cp >= 0x1F300 && cp <= 0x1F64F) ||
      (cp >= 0x1F900 && cp <= 0x1F9FF) ||
      (cp >= 0x20000 && cp <= 0x3FFFD)) {
    return 2;
  }
  return 1;
}

}  // namespace

void FormatSourceExcerpt(const std::string& source_line, int line_no,
                         int column, std::string* excerpt,
                         std::string* caret) {
  // Expand tabs (to the next multiple of 4 cells) and record each
  // character's display column so the caret can align by width.
  struct Cell {
    std::string text;
    int col = 0;    // display column of the character start
    int width = 1;
  };
  std::vector<Cell> cells;
  int col = 0;
  for (std::size_t i = 0; i < source_line.size();) {
    if (source_line[i] == '\t') {
      const int width = 4 - (col % 4);
      cells.push_back({std::string(static_cast<std::size_t>(width), ' '),
                       col, width});
      col += width;
      ++i;
      continue;
    }
    const Codepoint cp = DecodeUtf8(source_line, i);
    const int width = DisplayWidth(cp.value);
    cells.push_back({source_line.substr(i, cp.bytes), col, width});
    col += width;
    i += cp.bytes;
  }
  const int total_width = col;
  const std::size_t target =
      column > 0 ? static_cast<std::size_t>(column - 1) : cells.size();
  const int caret_col = target < cells.size() ? cells[target].col
                                              : total_width;
  // Window long lines around the caret so the excerpt stays one
  // readable row; … marks the cut on either side.
  constexpr int kWindow = 96;
  int begin_col = 0;
  if (total_width > kWindow) {
    begin_col = std::max(0, std::min(caret_col - 32,
                                     total_width - kWindow));
  }
  const int end_col = begin_col + kWindow;
  std::string body;
  int body_begin = begin_col;
  if (begin_col > 0) {
    body += "…";
    body_begin = begin_col - 1;  // … occupies one cell
  }
  for (const Cell& cell : cells) {
    if (cell.col + cell.width <= begin_col) continue;
    if (cell.col >= end_col) break;
    body += cell.text;
  }
  if (end_col < total_width) body += "…";
  const std::string gutter = std::to_string(line_no);
  *excerpt = gutter + " | " + body;
  if (column <= 0) {
    caret->clear();
    return;
  }
  *caret = std::string(gutter.size(), ' ') + " | " +
           std::string(static_cast<std::size_t>(
                           std::max(0, caret_col - body_begin)),
                       ' ') +
           "^";
}

bool ReadSourceExcerpt(const std::string& path, int line_no,
                       int column, std::string* excerpt,
                       std::string* caret) {
  if (path.empty() || line_no <= 0) return false;
  // ParseBuildLog runs on every recompose; cache by path+line+
  // column validated against mtime/size so an edited file (the
  // user fixing the error) never shows a stale excerpt.
  struct Entry {
    std::int64_t mtime = 0;
    std::int64_t size = -1;
    bool ok = false;
    std::string excerpt;
    std::string caret;
  };
  static std::unordered_map<std::string, Entry> cache;
  struct stat st {};
  const bool have_stat = ::stat(path.c_str(), &st) == 0;
  const std::string key = path + "\n" + std::to_string(line_no) +
                          ":" + std::to_string(column);
  if (have_stat) {
    const auto it = cache.find(key);
    if (it != cache.end() &&
        it->second.mtime == static_cast<std::int64_t>(st.st_mtime) &&
        it->second.size == static_cast<std::int64_t>(st.st_size)) {
      if (!it->second.ok) return false;
      *excerpt = it->second.excerpt;
      *caret = it->second.caret;
      return true;
    }
  }
  Entry entry;
  if (have_stat) {
    entry.mtime = static_cast<std::int64_t>(st.st_mtime);
    entry.size = static_cast<std::int64_t>(st.st_size);
  }
  std::ifstream in(path, std::ios::binary);
  std::string text;
  bool found = false;
  if (in) {
    for (int i = 1; std::getline(in, text); ++i) {
      if (i == line_no) {
        found = true;
        break;
      }
      if (i > line_no) break;
    }
  }
  if (found) {
    if (!text.empty() && text.back() == '\r') text.pop_back();
    FormatSourceExcerpt(text, line_no, column, &entry.excerpt,
                        &entry.caret);
    entry.ok = true;
  }
  if (have_stat) {
    if (cache.size() > 256) cache.clear();
    cache[key] = entry;
  }
  if (!entry.ok) return false;
  *excerpt = entry.excerpt;
  *caret = entry.caret;
  return true;
}

std::size_t CharColumnToUtf16Offset(const std::string& line_text,
                                    int column) {
  if (column <= 1) return 0;
  std::size_t chars_left = static_cast<std::size_t>(column - 1);
  std::size_t utf16 = 0;
  for (std::size_t i = 0; i < line_text.size() && chars_left > 0;) {
    const Codepoint cp = DecodeUtf8(line_text, i);
    utf16 += cp.value >= 0x10000 ? 2 : 1;
    i += cp.bytes;
    --chars_left;
  }
  return utf16;
}

LogEvent MakePluginLogEvent(LogSeverity severity, std::string stage,
                            const std::string& message,
                            const std::string& file, int line,
                            int column, const std::string& uri) {
  LogEvent event;
  event.severity = severity;
  event.stage = std::move(stage);
  LogSpan head;
  head.kind = SpanKind::Severity;
  head.text = std::string("[") + LogSeverityName(severity) + "] ";
  event.spans.push_back(std::move(head));
  LogSpan body;
  body.kind = SpanKind::Plain;
  body.text = message;
  event.spans.push_back(std::move(body));
  event.raw = message;
  if (!file.empty() || line > 0) {
    LogSpan loc;
    loc.kind = SpanKind::FileLocation;
    loc.file = file;
    loc.line = line;
    loc.column = column;
    loc.text = " （" + (file.empty() ? std::string("当前位置") : file) +
               (line > 0 ? ":" + std::to_string(line) : "") +
               (column > 0 ? ":" + std::to_string(column) : "") + "）";
    event.raw += loc.text;
    event.spans.push_back(std::move(loc));
  }
  if (!uri.empty()) {
    LogSpan link;
    link.kind = SpanKind::Uri;
    link.text = " " + uri;
    link.uri = uri;
    event.raw += link.text;
    event.spans.push_back(std::move(link));
  }
  return event;
}


namespace {

// Minimal JSON field extraction for the compiler diagnostics
// document (flat objects, known keys): string fields with full
// unescaping incl. \uXXXX, integer fields, no general parser.
bool JsonStringField(std::string_view obj, std::string_view key,
                     std::string* out) {
  const std::string needle = "\"" + std::string(key) + "\"";
  std::size_t pos = obj.find(needle);
  if (pos == std::string_view::npos) return false;
  pos = obj.find(':', pos + needle.size());
  if (pos == std::string_view::npos) return false;
  ++pos;
  while (pos < obj.size() && (obj[pos] == ' ' || obj[pos] == '\t')) ++pos;
  if (pos >= obj.size() || obj[pos] != '"') return false;
  ++pos;
  std::string value;
  const auto hex4 = [&](std::size_t at, unsigned* cp) {
    if (at + 4 > obj.size()) return false;
    unsigned v = 0;
    for (int i = 0; i < 4; ++i) {
      const char c = obj[at + i];
      v <<= 4;
      if (c >= '0' && c <= '9') v |= static_cast<unsigned>(c - '0');
      else if (c >= 'a' && c <= 'f') v |= static_cast<unsigned>(c - 'a' + 10);
      else if (c >= 'A' && c <= 'F') v |= static_cast<unsigned>(c - 'A' + 10);
      else return false;
    }
    *cp = v;
    return true;
  };
  const auto append_utf8 = [&](unsigned cp) {
    if (cp < 0x80) {
      value.push_back(static_cast<char>(cp));
    } else if (cp < 0x800) {
      value.push_back(static_cast<char>(0xC0 | (cp >> 6)));
      value.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else if (cp < 0x10000) {
      value.push_back(static_cast<char>(0xE0 | (cp >> 12)));
      value.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
      value.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else {
      value.push_back(static_cast<char>(0xF0 | (cp >> 18)));
      value.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
      value.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
      value.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    }
  };
  while (pos < obj.size()) {
    const char c = obj[pos++];
    if (c == '"') {
      *out = std::move(value);
      return true;
    }
    if (c != '\\') {
      value.push_back(c);
      continue;
    }
    if (pos >= obj.size()) return false;
    const char esc = obj[pos++];
    switch (esc) {
      case '"': value.push_back('"'); break;
      case '\\': value.push_back('\\'); break;
      case '/': value.push_back('/'); break;
      case 'b': value.push_back('\b'); break;
      case 'f': value.push_back('\f'); break;
      case 'n': value.push_back('\n'); break;
      case 'r': value.push_back('\r'); break;
      case 't': value.push_back('\t'); break;
      case 'u': {
        unsigned cp = 0;
        if (!hex4(pos, &cp)) return false;
        pos += 4;
        if (cp >= 0xD800 && cp <= 0xDBFF && pos + 6 <= obj.size() &&
            obj[pos] == '\\' && obj[pos + 1] == 'u') {
          unsigned lo = 0;
          if (hex4(pos + 2, &lo) && lo >= 0xDC00 && lo <= 0xDFFF) {
            cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
            pos += 6;
          }
        }
        append_utf8(cp);
        break;
      }
      default: return false;
    }
  }
  return false;
}

bool JsonIntField(std::string_view obj, std::string_view key, int* out) {
  const std::string needle = "\"" + std::string(key) + "\"";
  std::size_t pos = obj.find(needle);
  if (pos == std::string_view::npos) return false;
  pos = obj.find(':', pos + needle.size());
  if (pos == std::string_view::npos) return false;
  ++pos;
  while (pos < obj.size() && (obj[pos] == ' ' || obj[pos] == '\t')) ++pos;
  bool negative = false;
  if (pos < obj.size() && obj[pos] == '-') {
    negative = true;
    ++pos;
  }
  if (pos >= obj.size() || !IsDigit(obj[pos])) return false;
  long value = 0;
  while (pos < obj.size() && IsDigit(obj[pos])) {
    value = value * 10 + (obj[pos++] - '0');
  }
  *out = static_cast<int>(negative ? -value : value);
  return true;
}

}  // namespace

bool ParseDiagnosticsJson(std::string_view line,
                          std::vector<JsonDiagnostic>* out,
                          bool* success) {
  const std::size_t first = line.find_first_not_of(" \t\r");
  if (first == std::string_view::npos || line[first] != '{') return false;
  if (line.find("\"diagnostics\"") == std::string_view::npos) return false;
  if (success) {
    *success = line.find("\"success\":true") != std::string_view::npos ||
               line.find("\"success\": true") != std::string_view::npos;
  }
  std::vector<JsonDiagnostic> diags;
  std::size_t pos = line.find('[');
  if (pos == std::string_view::npos) return false;
  while (true) {
    const std::size_t open = line.find('{', pos);
    if (open == std::string_view::npos) break;
    // Object end: brace depth, skipping string contents.
    std::size_t i = open;
    int depth = 0;
    bool in_string = false;
    for (; i < line.size(); ++i) {
      const char c = line[i];
      if (in_string) {
        if (c == '\\') ++i;
        else if (c == '"') in_string = false;
        continue;
      }
      if (c == '"') in_string = true;
      else if (c == '{') ++depth;
      else if (c == '}' && --depth == 0) break;
    }
    if (i >= line.size()) return false;
    const std::string_view obj = line.substr(open, i - open + 1);
    pos = i + 1;
    if (obj.find("\"message\"") == std::string_view::npos) continue;
    JsonDiagnostic diag;
    std::string severity;
    JsonStringField(obj, "severity", &severity);
    if (severity.empty()) JsonStringField(obj, "level", &severity);
    LogSeverity parsed;
    diag.severity = ParseLogSeverity(severity, &parsed)
                        ? parsed
                        : LogSeverity::Info;
    if (!JsonStringField(obj, "message", &diag.message)) return false;
    JsonStringField(obj, "file", &diag.file);
    JsonIntField(obj, "line", &diag.line);
    JsonIntField(obj, "column", &diag.column);
    JsonIntField(obj, "endLine", &diag.end_line);
    JsonIntField(obj, "endColumn", &diag.end_column);
    JsonStringField(obj, "code", &diag.code);
    // suggestion is a string or null (0497298); null leaves empty.
    JsonStringField(obj, "suggestion", &diag.suggestion);
    diags.push_back(std::move(diag));
  }
  *out = std::move(diags);
  return true;
}

bool IsLibraryDiagnosticFile(const std::string& file) {
  return Contains(file, "/绳包/") || Contains(file, "stdlib-t") ||
         Contains(file, "/基本库/");
}

std::string RenderJsonDiagnostic(const JsonDiagnostic& diag) {
  const bool library_warning =
      diag.severity == LogSeverity::Warning &&
      IsLibraryDiagnosticFile(diag.file);
  const char* word = diag.severity == LogSeverity::Error ? "error"
                     : library_warning                    ? "note"
                     : diag.severity == LogSeverity::Warning
                         ? "warning"
                         : "note";
  std::string line = std::string("aster: ") + word + ": ";
  if (!diag.code.empty()) line += diag.code + " ";
  line += diag.message;
  if (!diag.file.empty() && diag.line > 0) {
    line += " (" + diag.file + ":" + std::to_string(diag.line);
    if (diag.column > 0) line += ":" + std::to_string(diag.column);
    if (diag.end_line > 0 && diag.end_column > 0 &&
        (diag.end_line != diag.line ||
         diag.end_column != diag.column)) {
      line += "-" + std::to_string(diag.end_line) + ":" +
              std::to_string(diag.end_column);
    }
    line += ")";
  } else if (diag.line > 0) {
    line += " at " + std::to_string(diag.line) + ":" +
            std::to_string(diag.column > 0 ? diag.column : 1);
  }
  return line;
}

}  // namespace tiehuxer::core
