// Host tests for build-log presentation logic (src/core/build_log):
// note folding, expand-all, tail-follow decision. Pure C++, no
// HuxerUI. Wired into tools/run-tests.sh.
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>

#include "../src/core/build_log.h"
#include "../src/core/log_event.h"

namespace {

int failures = 0;
int checks = 0;

void Check(bool ok, const char* name) {
  ++checks;
  std::printf("%s %s\n", ok ? "PASS" : "FAIL", name);
  if (!ok) ++failures;
}

bool Contains(const std::string& text, const std::string& needle) {
  return text.find(needle) != std::string::npos;
}

}  // namespace

int main() {
  using namespace tiehuxer::core;

  // Note-level classification: compiler marker only.
  Check(IsBuildNoteLine(
            "aster build-t-apk: note: TD-F-301 unresolved call 'x'"),
        "TD-F-301 note line classified");
  Check(IsBuildNoteLine("note: something"), "bare note: classified");
  Check(!IsBuildNoteLine("aster build-t-apk: error: TD-E-1 boom"),
        "error line is key");
  Check(!IsBuildNoteLine("aster build-t-apk: warning: unused"),
        "warning line is key");
  Check(!IsBuildNoteLine("开始构建…"), "host progress line is key");
  Check(!IsBuildNoteLine("诊断：note 字段缺失"),
        "prose mentioning note is key");

  const std::string log =
      "开始构建…\n"
      "aster build-t-apk: note: TD-F-301 unresolved call '加载布局' at "
      "/data/x.t:561:9 (placeholder lowered)\n"
      "aster build-t-apk: note: TD-F-301 unresolved name '结绳' at "
      "/data/y.t:60:18 (placeholder lowered)\n"
      "aster build-t-apk: note: TD-F-301 unresolved call '.安卓' at "
      "/data/y.t:60:18 (placeholder lowered)\n"
      "构建成功：app.apk\n"
      "aster build-t-apk: note: TD-F-301 unresolved call '.居中' at "
      "/data/y.t:62:18 (placeholder lowered)\n"
      "正在触发安装…\n";

  // Default view: note runs fold to one placeholder each, key lines
  // keep order, counts are exact.
  const BuildLogView folded = FilterBuildLog(log, false);
  Check(folded.total_lines == 7, "folded: total lines counted");
  Check(folded.note_lines == 4, "folded: note lines counted");
  Check(folded.hidden_lines == 4, "folded: hidden lines counted");
  Check(Contains(folded.text, "开始构建…"), "folded: start line kept");
  Check(Contains(folded.text, "构建成功：app.apk"),
        "folded: success line kept");
  Check(Contains(folded.text, "正在触发安装…"),
        "folded: install line kept");
  Check(!Contains(folded.text, "TD-F-301"),
        "folded: note text hidden");
  Check(Contains(folded.text, "已折叠 3 行 note"),
        "folded: first run placeholder counts 3");
  Check(Contains(folded.text, "已折叠 1 行 note"),
        "folded: second run placeholder counts 1");
  Check(folded.text.find("开始构建") < folded.text.find("已折叠 3") &&
            folded.text.find("已折叠 3") <
                folded.text.find("构建成功") &&
            folded.text.find("构建成功") <
                folded.text.find("已折叠 1") &&
            folded.text.find("已折叠 1") <
                folded.text.find("正在触发安装"),
        "folded: placeholder positions preserve order");

  // Expanded view: verbatim, nothing hidden, counts still reported.
  const BuildLogView all = FilterBuildLog(log, true);
  Check(all.text == log, "expanded: log verbatim");
  Check(all.hidden_lines == 0, "expanded: nothing hidden");
  Check(all.note_lines == 4, "expanded: note lines still counted");

  // No notes / empty log pass through unchanged.
  Check(FilterBuildLog("就绪\n", false).text == "就绪\n",
        "no-note log unchanged");
  const BuildLogView empty = FilterBuildLog("", false);
  Check(empty.text.empty() && empty.total_lines == 0,
        "empty log stays empty");
  // Trailing line without newline is kept as-is.
  Check(FilterBuildLog("构建失败", false).text == "构建失败",
        "unterminated last line kept");

  // Tail-follow: at old bottom follows, scrolled up pauses, back at
  // bottom resumes, near-bottom jitter keeps state, unscrollable
  // content always follows.
  Check(NextBuildLogFollowing(true, 500.0F, 500.0F),
        "follow: at bottom keeps following");
  Check(NextBuildLogFollowing(false, 500.0F, 500.0F),
        "follow: returning to bottom resumes");
  Check(!NextBuildLogFollowing(true, 100.0F, 500.0F),
        "follow: scrolled up pauses");
  Check(!NextBuildLogFollowing(false, 100.0F, 500.0F),
        "follow: scrolled up stays paused");
  Check(NextBuildLogFollowing(true, 490.0F, 500.0F),
        "follow: near-bottom jitter keeps following");
  Check(!NextBuildLogFollowing(false, 490.0F, 500.0F),
        "follow: near-bottom jitter keeps paused");
  Check(NextBuildLogFollowing(false, 0.0F, 0.0F),
        "follow: unscrollable content follows");


  // ---- Structured log events (P1): classification + spans ----
  const std::string elog =
      "开始构建…\n"
      "aster build-t-apk: note: TD-F-301 unresolved call 'x' at "
      "/sdcard/AsterIDE/Projects/我的应用/源代码/初始代码.t:561:9\n"
      "aster build-t-apk: warning: 未用变量 at 3:4\n"
      "aster: error: 源代码/初始代码.t:12:3: 找不到符号 见 "
      "https://example.com/doc\n"
      "构建失败\n"
      "正在触发安装…\n";
  const auto events =
      ParseBuildLog(elog, "/sdcard/AsterIDE/Projects/我的应用");
  Check(events.size() == 6, "events: one per line");
  Check(events[0].severity == LogSeverity::Info &&
            events[0].stage == "准备",
        "events: host start line info/准备");
  Check(events[1].severity == LogSeverity::Note &&
            events[1].stage == "编译",
        "events: TD-F-301 note/编译");
  Check(events[2].severity == LogSeverity::Warning,
        "events: warning classified");
  Check(events[3].severity == LogSeverity::Error,
        "events: error classified");
  Check(events[5].stage == "安装", "events: install stage moves");
  // Span text concatenates back to the raw line, except location
  // display text is project-relative (jump target stays absolute).
  for (const auto& e : events) {
    std::string joined;
    for (const auto& span : e.spans) joined += span.text;
    Check(joined == e.raw ||
              (Contains(joined, "源代码/初始代码.t:561:9") &&
               !Contains(joined, "/sdcard/")),
          "events: spans reassemble raw line (relative display)");
  }
  // Summary first_error prefers a located error over a bare
  // 构建失败 line (device 2026-12-20: summary click did not jump).
  const auto sum_events = ParseBuildLog(
      "构建失败：aster 退出码 1（145 ms）\n"
      "aster: error: 源代码/初始代码.t:4:23: 语法错误\n");
  const auto sum = SummarizeLog(sum_events);
  Check(sum.errors == 2 && sum.first_error == 1,
        "summary: first_error prefers located error");
  const auto note_events = ParseBuildLog(
      "aster build-t-apk: note: TD-F-101 syntax at "
      "源代码/初始代码.t:4:23\n"
      "构建失败：aster 退出码 1（129 ms）\n");
  const auto note_sum = SummarizeLog(note_events);
  Check(note_sum.errors >= 1 && note_sum.first_error == 0,
        "summary: located note diagnostic is jump target");
  const LogSpan* loc = FirstLocationSpan(events[3]);
  Check(loc && loc->file == "源代码/初始代码.t" && loc->line == 12 &&
            loc->column == 3,
        "events: file:line:col location span");
  const LogSpan* bare = FirstLocationSpan(events[2]);
  Check(bare && bare->file.empty() && bare->line == 3 &&
            bare->column == 4,
        "events: bare at line:col location span");
  bool has_code = false, has_uri = false, has_sev = false;
  for (const auto& span : events[1].spans)
    has_code = has_code || (span.kind == SpanKind::Code &&
                            span.text == "TD-F-301");
  for (const auto& span : events[3].spans) {
    has_uri = has_uri || (span.kind == SpanKind::Uri &&
                          span.uri == "https://example.com/doc");
    has_sev = has_sev || (span.kind == SpanKind::Severity &&
                          span.text == "error");
  }
  Check(has_code, "events: TD code span");
  Check(has_uri, "events: URI span");
  Check(has_sev, "events: severity word span");

  const LogSummary summary = SummarizeLog(events);
  Check(summary.errors == 2 && summary.warnings == 1 &&
            summary.notes == 1 && summary.first_error == 3,
        "summary: counts + first error index");

  // Filters + note folding over events.
  const auto rows_all = VisibleLogRows(events, LogFilter::All, false);
  Check(rows_all.size() == 6 && rows_all[1].folded_notes &&
            rows_all[1].folded_count == 1,
        "rows: note folds to placeholder");
  const auto rows_ew =
      VisibleLogRows(events, LogFilter::ErrorsWarnings, false);
  Check(rows_ew.size() == 3, "rows: errors+warnings filter");
  const auto rows_e =
      VisibleLogRows(events, LogFilter::ErrorsOnly, true);
  Check(rows_e.size() == 2, "rows: errors-only filter");
  // 日志等级 sheet mapping (original: 全部/Info/Warning/Error 及以上).
  Check(LogLevelFilter(0) == LogFilter::All &&
            LogLevelFilter(1) == LogFilter::InfoAndAbove &&
            LogLevelFilter(2) == LogFilter::WarningAndAbove &&
            LogLevelFilter(3) == LogFilter::ErrorsOnly &&
            LogLevelFilter(9) == LogFilter::InfoAndAbove,
        "level: sheet index mapping + fallback");
  {
    std::vector<LogEvent> mixed;
    for (LogSeverity sev :
         {LogSeverity::Debug, LogSeverity::Info, LogSeverity::Note,
          LogSeverity::Warning, LogSeverity::Error,
          LogSeverity::Success}) {
      LogEvent e; e.severity = sev; e.raw = "x"; mixed.push_back(e);
    }
    Check(VisibleLogRows(mixed, LogLevelFilter(0), true).size() == 6,
          "level: 全部 incl debug/note");
    Check(VisibleLogRows(mixed, LogLevelFilter(1), true).size() == 5,
          "level: Info 及以上 drops debug");
    Check(VisibleLogRows(mixed, LogLevelFilter(2), true).size() == 2,
          "level: Warning 及以上");
    Check(VisibleLogRows(mixed, LogLevelFilter(3), true).size() == 1,
          "level: Error 及以上 only error");
    // Summary counts ignore the filter.
    Check(SummarizeLog(mixed).errors == 1 &&
              SummarizeLog(mixed).warnings == 1,
          "level: summary unfiltered");
  }

  // Link encode/decode round-trip with a Chinese path.
  const std::string encoded = EncodeLogLink(*loc);
  LogLinkTarget target;
  Check(DecodeLogLink(encoded, &target) && target.is_file &&
            target.file == "源代码/初始代码.t" && target.line == 12 &&
            target.column == 3,
        "link: file target round-trips");
  Check(DecodeLogLink("https://example.com/a", &target) &&
            !target.is_file && target.uri == "https://example.com/a",
        "link: external URI passes through");
  Check(!DecodeLogLink("ftp://x", &target), "link: unknown scheme rejected");

  // Jump path resolution.
  Check(ResolveLogFilePath("源代码/初始代码.t", "/sdcard/AsterIDE/Projects/A",
                           "源代码/初始代码.t") ==
            "/sdcard/AsterIDE/Projects/A/源代码/初始代码.t",
        "resolve: relative joins project");
  Check(ResolveLogFilePath("", "/p/A", "源代码/初始代码.t") ==
            "/p/A/源代码/初始代码.t",
        "resolve: empty file falls back to entry");
  Check(ResolveLogFilePath("/data/compiler/源代码/初始代码.t", "/p/A",
                           "源代码/初始代码.t") ==
            "/p/A/源代码/初始代码.t",
        "resolve: staged path rebased onto project");
  Check(ResolveLogFilePath("/sdcard/other/x.t", "/p/A", "e.t") ==
            "/sdcard/other/x.t",
        "resolve: foreign absolute path kept");

  // Runtime log classification.
  const auto rt = ParseRuntimeLog(
      "[12:03:45] 调试输出：你好\n"
      "E/AndroidRuntime: FATAL EXCEPTION\n"
      "    at com.example.Main.onCreate（源代码/初始代码.t:42)\n"
      "W/System: 警告\n");
  Check(rt.size() == 4 && rt[1].severity == LogSeverity::Error &&
            rt[3].severity == LogSeverity::Warning,
        "runtime: level classification");
  Check(FirstLocationSpan(rt[2]) &&
            FirstLocationSpan(rt[2])->line == 42,
        "runtime: stack frame location span");

  // Plugin event + severity words (SDK surface).
  LogSeverity sev;
  Check(ParseLogSeverity("错误", &sev) && sev == LogSeverity::Error &&
            ParseLogSeverity("success", &sev) &&
            sev == LogSeverity::Success &&
            !ParseLogSeverity("不存在", &sev),
        "plugin: severity words parse, unknown rejected");
  const LogEvent plugin_event = MakePluginLogEvent(
      LogSeverity::Warning, "example.hello-menu", "发现待办",
      "源代码/初始代码.t", 7, 1, "");
  const LogSpan* ploc = FirstLocationSpan(plugin_event);
  Check(ploc && ploc->line == 7 &&
            Contains(plugin_event.raw, "源代码/初始代码.t:7:1"),
        "plugin: event carries clickable location");

  // Compiler --diagnostics-json (56f2d33).
  {
    std::vector<JsonDiagnostic> diags;
    bool success = true;
    const std::string doc =
        "{\"success\":false,\"diagnostics\":[{\"severity\":\"error\","
        "\"level\":\"error\",\"message\":\"期望类成员\","
        "\"file\":\"/sdcard/AsterIDE/Projects/A/源代码/初始代码.t\","
        "\"line\":4,\"column\":5,\"endLine\":0,\"endColumn\":0,"
        "\"code\":\"TD-F-201\"},{\"severity\":\"warning\","
        "\"message\":\"unresolved\",\"file\":\"/p/绳包/Linux基本库/源代码/控制台.t\","
        "\"line\":9,\"column\":1,\"code\":\"TD-F-301\"}]}";
    Check(ParseDiagnosticsJson(doc, &diags, &success) && !success &&
              diags.size() == 2 && diags[0].line == 4 &&
              diags[0].column == 5 && diags[0].code == "TD-F-201",
          "json: document parses with location and code");
    const LogEvent ev = ParseBuildLogLine(RenderJsonDiagnostic(diags[0]), "");
    const LogSpan* loc = FirstLocationSpan(ev);
    Check(ev.severity == LogSeverity::Error && loc && loc->line == 4 &&
              loc->column == 5,
          "json: rendered error carries clickable location");
    Check(ParseBuildLogLine(RenderJsonDiagnostic(diags[1]), "")
                  .severity == LogSeverity::Note &&
              IsLibraryDiagnosticFile(diags[1].file),
          "json: library warning renders folded note");
    Check(ParseDiagnosticsJson("{\"success\":true,\"diagnostics\":[]}",
                               &diags, &success) &&
              success && diags.empty(),
          "json: success document empty");
    Check(!ParseDiagnosticsJson("aster: error: 期望类成员", &diags,
                                &success),
          "json: text line rejected for fallback");
    // Suggestion + real end span (compiler 0497298): suggestion
    // string parses, null stays empty; endLine/endColumn ride the
    // rendered location into the span and the link target.
    {
      const std::string doc2 =
          "{\"success\":false,\"diagnostics\":[{\"severity\":\"error\","
          "\"message\":\"表达式没有结束：「+」后缺少操作数\","
          "\"file\":\"/sdcard/AsterIDE/Projects/A/源代码/初始代码.t\","
          "\"line\":12,\"column\":31,\"endLine\":12,\"endColumn\":32,"
          "\"code\":\"TD-F-201\","
          "\"suggestion\":\"删除行尾的「+」，或在「+」后补上要运算的值。\"},{"
          "\"severity\":\"error\",\"message\":\"x\",\"file\":\"/p/a.t\","
          "\"line\":1,\"column\":1,\"endLine\":0,\"endColumn\":0,"
          "\"code\":\"\",\"suggestion\":null}]}";
      Check(ParseDiagnosticsJson(doc2, &diags, &success) &&
                diags.size() == 2 &&
                diags[0].suggestion ==
                    "删除行尾的「+」，或在「+」后补上要运算的值。" &&
                diags[0].end_line == 12 && diags[0].end_column == 32 &&
                diags[1].suggestion.empty(),
            "json: suggestion string/null and end span parse");
      const std::string log = RenderJsonDiagnostic(diags[0]) +
                              "\n建议：" + diags[0].suggestion + "\n";
      const std::vector<LogEvent> events = ParseBuildLog(
          log, "/sdcard/AsterIDE/Projects/A");
      const LogSpan* sloc =
          events.size() == 1 ? FirstLocationSpan(events[0]) : nullptr;
      Check(events.size() == 1 &&
                events[0].suggestion == diags[0].suggestion && sloc &&
                sloc->line == 12 && sloc->column == 31 &&
                sloc->end_line == 12 && sloc->end_column == 32 &&
                Contains(sloc->text, "源代码/初始代码.t:12:31-12:32"),
            "json: suggestion merges into event, span carries end");
      LogLinkTarget target;
      Check(sloc && DecodeLogLink(EncodeLogLink(*sloc), &target) &&
                target.is_file && target.line == 12 &&
                target.column == 31 && target.end_line == 12 &&
                target.end_column == 32,
            "json: link target round-trips end span");
      const std::vector<LogEvent> bare = ParseBuildLog(
          RenderJsonDiagnostic(diags[1]) + "\n", "");
      Check(bare.size() == 1 && bare[0].suggestion.empty(),
            "json: null suggestion shows no suggestion row");
    }
    Check(ParseDiagnosticsJson(
              "{\"success\":false,\"diagnostics\":[{\"severity\":"
              "\"error\",\"message\":\"a\\u671f\\u671b\\\"b\","
              "\"file\":\"\",\"line\":0,\"column\":0,\"code\":\"\"}]}",
              &diags, &success) &&
              diags.size() == 1 && diags[0].message == "a期望\"b",
          "json: unicode and quote unescape");
  }

  // Relative display path + source excerpt + caret (user
  // 2026-12-20: full /sdcard path in the row, no excerpt, jump
  // landing off by the Chinese width).
  {
    const std::string project = "/sdcard/AsterIDE/Projects/我的应用1";
    Check(DisplayLogPath(project + "/源代码/初始代码.t", project) ==
              "源代码/初始代码.t",
          "display: project file relativised");
    Check(DisplayLogPath(project + "/绳包/安卓基本库/源代码/窗口.t",
                         project) == "绳包/安卓基本库/源代码/窗口.t",
          "display: project rope file relativised");
    Check(DisplayLogPath("/data/payload/绳包/安卓基本库/源代码/窗口.t",
                         project) == "绳包/安卓基本库/源代码/窗口.t",
          "display: outside library rope-relative");
    Check(DisplayLogPath("/sdcard/other/x.t", project) == "x.t",
          "display: foreign path bare name");
    Check(DisplayLogPath("源代码/初始代码.t", project) ==
              "源代码/初始代码.t",
          "display: already relative kept");

    std::string excerpt, caret;
    FormatSourceExcerpt("结束 类", 13, 4, &excerpt, &caret);
    Check(excerpt == "13 | 结束 类", "excerpt: gutter + source line");
    // 结（2)+束（2)+space(1) = 5 cells before 类.
    Check(caret == "   |      ^",
          "excerpt: caret under 类 by display width");
    FormatSourceExcerpt("\t变量 x = 1 +", 12, 3, &excerpt, &caret);
    Check(excerpt == "12 |     变量 x = 1 +" &&
              caret == "   |       ^",
          "excerpt: tab expanded, caret after indent+变量");
    FormatSourceExcerpt("abc", 1, 9, &excerpt, &caret);
    Check(caret == "  |    ^", "excerpt: column past end clamps");
    FormatSourceExcerpt("abc", 1, 0, &excerpt, &caret);
    Check(caret.empty(), "excerpt: unknown column no caret");
    const std::string long_line(200, 'a');
    FormatSourceExcerpt(long_line, 7, 150, &excerpt, &caret);
    Check(Contains(excerpt, "…") && caret.size() < 120,
          "excerpt: long line windowed around caret");

    Check(CharColumnToUtf16Offset("结束 类", 4) == 3,
          "jump: char column 4 is 类 at utf16 3");
    Check(CharColumnToUtf16Offset("结束 类", 1) == 0 &&
              CharColumnToUtf16Offset("结束 类", 0) == 0,
          "jump: column 1/0 at line start");
    Check(CharColumnToUtf16Offset("a😀b", 3) == 3,
          "jump: astral char counts 2 utf16 units");
    Check(CharColumnToUtf16Offset("abc", 9) == 3,
          "jump: column past end clamps");

    // End to end through ParseBuildLog with a real file: display
    // relativised, jump target absolute, excerpt attached.
    namespace fs = std::filesystem;
    const fs::path dir =
        fs::temp_directory_path() / "tiehuxer-excerpt-test";
    fs::create_directories(dir / "源代码");
    {
      std::ofstream out(dir / "源代码" / "初始代码.t",
                        std::ios::binary);
      for (int i = 1; i <= 11; ++i) out << "注释行\n";
      out << "    变量 蓝色主题 : 主题资源 = [[Blue]] +\n";
      out << "结束 类\n";
    }
    const std::string abs_file =
        (dir / "源代码" / "初始代码.t").string();
    const auto events = ParseBuildLog(
        "aster: error: TD-F-201 期望类成员 (" + abs_file + ":13:4)\n"
        "构建失败：aster 退出码 1\n",
        dir.string());
    const LogSpan* loc =
        events.empty() ? nullptr : FirstLocationSpan(events[0]);
    Check(loc && loc->text == "源代码/初始代码.t:13:4" &&
              loc->file == abs_file,
          "parse: display relative, target absolute");
    Check(!events.empty() &&
              events[0].excerpt == "13 | 结束 类" &&
              events[0].caret == "   |      ^",
          "parse: excerpt+caret attached to error event");
    Check(events.size() == 2 && events[1].excerpt.empty(),
          "parse: unlocated line has no excerpt");
    // Unreadable file: row still parses, no excerpt, no crash.
    const auto missing = ParseBuildLog(
        "aster: error: TD-F-201 x (/nope/源代码/初始代码.t:3:2)\n",
        "/nope");
    Check(missing.size() == 1 && missing[0].excerpt.empty() &&
              FirstLocationSpan(missing[0]) != nullptr,
          "parse: missing file keeps row without excerpt");
    fs::remove_all(dir);
  }

  std::printf("build_log tests: %d checks, %d failures\n", checks,
              failures);
  return failures == 0 ? 0 : 1;
}
