// See build_log_page.h.
#include "build_log_page.h"

#include <algorithm>
#include <chrono>
#include <utility>
#include <vector>

#include "core/build_log.h"

#if defined(__ANDROID__) && !defined(NDEBUG)
#include <android/log.h>
#endif

namespace tiehuxer::build_log_page {
namespace {

using namespace huxerui;

void ProbeLog(const std::string& event) {
#if defined(__ANDROID__) && !defined(NDEBUG)
  __android_log_print(ANDROID_LOG_INFO, "TieHuxerProbe", "%s",
                      event.c_str());
#else
  (void)event;
#endif
}

TextStyle Style(float size, Color color, bool bold = false) {
  TextStyle style;
  style.font = Font::System(size);
  if (bold) style.font = Font::System(size).WithWeight(FontWeight::Bold);
  style.foreground = color;
  return style;
}

Color SeverityColor(core::LogSeverity severity, const LogPalette& p) {
  switch (severity) {
    case core::LogSeverity::Error: return p.error;
    case core::LogSeverity::Warning: return p.warning;
    case core::LogSeverity::Success: return p.success;
    case core::LogSeverity::Note:
    case core::LogSeverity::Debug: return p.text_secondary;
    case core::LogSeverity::Info: return p.text;
  }
  return p.text;
}

// One event -> AttributedText. Span kinds map to semantic colours;
// FileLocation/Uri spans additionally carry the link target
// (underline + link colour), so highlight and hyperlink stay one
// model. Invalid UTF-8 from compiler output falls back to a
// sanitised plain row instead of throwing into composition.
AttributedText EventText(const core::LogEvent& event,
                         const LogPalette& palette) {
  std::vector<TextSpan> spans;
  const Color severity_color = SeverityColor(event.severity, palette);
  for (const core::LogSpan& span : event.spans) {
    if (span.text.empty()) continue;
    TextSpanStyle style;
    bool link = false;
    switch (span.kind) {
      case core::SpanKind::Severity:
        style.foreground = severity_color;
        style.font_weight = FontWeight::Bold;
        break;
      case core::SpanKind::FileLocation:
      case core::SpanKind::Uri:
        style.foreground = palette.link;
        style.decoration = TextDecoration::Underline;
        link = true;
        break;
      case core::SpanKind::Code:
        style.foreground = severity_color;
        style.background = palette.code_background;
        style.font_weight = FontWeight::Bold;
        break;
      case core::SpanKind::Timestamp:
      case core::SpanKind::Path:
        style.foreground = palette.text_secondary;
        break;
      case core::SpanKind::Keyword:
        style.foreground = palette.primary;
        break;
      case core::SpanKind::Plain:
        // Error/warning bodies keep a tinted foreground so the
        // whole line reads at its level; info stays body colour.
        if (event.severity == core::LogSeverity::Error ||
            event.severity == core::LogSeverity::Warning ||
            event.severity == core::LogSeverity::Success ||
            event.severity == core::LogSeverity::Note ||
            event.severity == core::LogSeverity::Debug) {
          style.foreground = severity_color;
        }
        break;
    }
    TextSpan text_span(span.text);
    text_span = std::move(text_span).Style(style);
    if (link) {
      const std::string target = core::EncodeLogLink(span);
      if (auto uri = Uri::Parse(target)) {
        text_span = std::move(text_span).Link(*uri);
      }
    }
    spans.push_back(std::move(text_span));
  }
  if (spans.empty()) spans.emplace_back(event.raw);
  try {
    return AttributedText(
        std::span<const TextSpan>(spans.data(), spans.size()));
  } catch (...) {
    std::string clean;
    for (const unsigned char c : event.raw) {
      clean.push_back(c < 0x80 ? static_cast<char>(c) : '?');
    }
    return AttributedText(clean);
  }
}

// Shared renderer for build / runtime / plugin event lists.
[[huxerui::composable]]
View EventListPanel(std::vector<core::LogEvent> events,
                    std::string raw_log, bool building, int build_ok,
                    long long build_ms, std::string empty_text,
                    std::string copy_label, LogPalette palette,
                    std::function<void(std::string)> on_message,
                    std::function<void(std::string)> on_link,
                    bool group_stages, int level,
                    std::function<void()> on_clear) {
  auto show_all = UseState(false);
  auto following = UseState(true);
  auto previous_max = UseState(0.0F);
  auto controller = UseScrollController();
  auto tasks = UseApplicationTaskScope();

  const core::LogSummary summary = core::SummarizeLog(events);
  const core::LogFilter log_filter = core::LogLevelFilter(level);
  const std::vector<core::LogRow> rows =
      core::VisibleLogRows(events, log_filter, show_all.Get());

  // Tail follow (unchanged decision logic, core/build_log).
  const std::string follow_key =
      std::to_string(raw_log.size()) + ":" +
      std::to_string(events.size()) +
      (building ? ":building" : ":idle") +
      (show_all.Get() ? ":all" : ":folded") + ":" +
      std::to_string(level);
  Lifecycle(
      [tasks, controller, following, previous_max] {
        TaskHandle handle = tasks.Launch(
            [controller, following, previous_max]() -> Task<void> {
              co_await Delay(std::chrono::milliseconds(40));
              if (!controller.IsConnected()) co_return;
              const ScrollMetrics metrics = controller.Metrics();
              const bool follow = core::NextBuildLogFollowing(
                  following.Get(), metrics.offset, previous_max.Get());
              following.Update([follow](bool& v) { v = follow; });
              previous_max.Update(
                  [max = metrics.maximum_offset](float& v) { v = max; });
              if (follow) {
                controller.ScrollTo(metrics.maximum_offset);
              }
              ProbeLog("build_log_follow follow=" +
                       std::string(follow ? "1" : "0") +
                       " offset=" +
                       std::to_string(static_cast<int>(metrics.offset)) +
                       " max=" + std::to_string(static_cast<int>(
                                     metrics.maximum_offset)));
            });
        return [handle] { handle.Cancel(); };
      },
      follow_key);

  auto copy_text = [on_message](const std::string& text,
                                const std::string& done) {
    bool ok = false;
    try {
      ok = UseApplication().Clipboard()->WriteText(text);
    } catch (...) {
      ok = false;
    }
    ProbeLog("build_log_copy ok=" + std::string(ok ? "1" : "0"));
    if (on_message) on_message(ok ? done : "复制失败");
  };

  std::vector<View> children;
  if (!events.empty()) {
    // Summary row: outcome + counts; click jumps to first error.
    std::string summary_text;
    Color summary_color = palette.text_secondary;
    if (building) {
      summary_text = "构建中…";
    } else if (build_ok == 1) {
      summary_text = "构建成功";
      summary_color = palette.success;
    } else if (build_ok == 0) {
      summary_text = "构建失败";
      summary_color = palette.error;
    }
    if (!summary_text.empty() && build_ms > 0 && !building) {
      summary_text += " · 用时 " + std::to_string(build_ms) + " ms";
    }
    if (summary.errors > 0) {
      summary_text += (summary_text.empty() ? "" : " · ") +
                      std::string("错误 ") +
                      std::to_string(summary.errors);
      if (build_ok < 0) summary_color = palette.error;
    }
    if (summary.warnings > 0) {
      summary_text += (summary_text.empty() ? "" : " · ") +
                      std::string("警告 ") +
                      std::to_string(summary.warnings);
    }
    if (summary_text.empty()) {
      summary_text = "共 " + std::to_string(summary.total) + " 行";
    }
    if (summary.notes > 0 && !show_all.Get()) {
      summary_text += " · 已折叠 note " +
                      std::to_string(summary.notes) + " 行";
    }
    const core::LogSpan* first_loc =
        summary.first_error != std::string::npos
            ? core::FirstLocationSpan(events[summary.first_error])
            : nullptr;
    const std::string first_target =
        first_loc ? core::EncodeLogLink(*first_loc) : std::string{};
    std::vector<View> header;
    header.push_back(
        Text(summary_text)
            .Style(Style(12.5F, summary_color, build_ok >= 0))
            .With(Grow(), Semantics{.label = "构建汇总：" + summary_text})
            .OnClick([on_link, first_target] {
              ProbeLog("log_summary_click target=" + first_target);
              if (on_link && !first_target.empty()) {
                on_link(first_target);
              }
            }));
    if (summary.notes > 0) {
      header.push_back(
          Text(show_all.Get() ? "折叠 note" : "展开全部")
              .Style(Style(13.0F, palette.primary))
              .With(Padding(EdgeInsets{6.0F, 8.0F, 6.0F, 8.0F}),
                    Semantics{.label = show_all.Get() ? "折叠 note"
                                                      : "展开全部"})
              .OnClick([show_all] {
                show_all.Update([](bool& v) { v = !v; });
              }));
    }
    if (on_clear) {
      header.push_back(
          Text("清理")
              .Style(Style(13.0F, palette.primary))
              .With(Padding(EdgeInsets{6.0F, 4.0F, 6.0F, 4.0F}),
                    Semantics{.label = "清理日志"})
              .OnClick([on_clear] {
                ProbeLog("log_clear");
                on_clear();
              }));
    }
    header.push_back(
        Text("复制全部")
            .Style(Style(13.0F, palette.primary))
            .With(Padding(EdgeInsets{6.0F, 4.0F, 6.0F, 8.0F}),
                  Semantics{.label = copy_label})
            .OnClick([copy_text, raw_log, count = summary.total] {
              copy_text(raw_log, "已复制日志（" +
                                     std::to_string(count) + " 行）");
            }));
    children.push_back(
        Row(std::move(header))
            .With(Frame{.height = 32.0F},
                  Padding(EdgeInsets{0.0F, 8.0F, 0.0F, 12.0F}),
                  CrossAlign(CrossAxisAlignment::Center))
            .OnClick([on_link, first_target] {
              ProbeLog("log_summary_row_click target=" +
                       first_target);
              if (on_link && !first_target.empty()) {
                on_link(first_target);
              }
            }));
    children.push_back(
        Row{}.With(Frame{.height = 1.0F}, Background{palette.divider}));
  }

  // Event rows. Cap rendered rows to the tail so a huge log stays
  // composable; the header counts still cover the whole buffer.
  constexpr std::size_t kMaxRows = 800;
  const std::size_t row_begin =
      rows.size() > kMaxRows ? rows.size() - kMaxRows : 0;
  std::vector<View> row_views;
  if (events.empty()) {
    row_views.push_back(Text(empty_text)
                            .Style(Style(13.0F, palette.text_secondary))
                            .With(Padding(12.0F)));
  }
  if (row_begin > 0) {
    row_views.push_back(
        Text("…（仅显示最后 " + std::to_string(kMaxRows) + " 行）")
            .Style(Style(12.0F, palette.text_secondary))
            .With(Padding(EdgeInsets{4.0F, 12.0F, 4.0F, 12.0F})));
  }
  std::string current_stage;
  for (std::size_t r = row_begin; r < rows.size(); ++r) {
    const core::LogRow& row = rows[r];
    if (row.folded_notes) {
      row_views.push_back(
          Text("…（已折叠 " + std::to_string(row.folded_count) +
               " 行 note，点「展开全部」查看）")
              .Style(Style(12.5F, palette.text_secondary))
              .With(Padding(EdgeInsets{2.0F, 12.0F, 2.0F, 12.0F}),
                    Semantics{.label = "已折叠 note 行"})
              .OnClick([show_all] {
                show_all.Update([](bool& v) { v = true; });
              }));
      continue;
    }
    const core::LogEvent& event = events[row.event_index];
    if (group_stages && !event.stage.empty() &&
        event.stage != current_stage) {
      current_stage = event.stage;
      row_views.push_back(
          Text(current_stage)
              .Style(Style(12.0F, palette.primary, true))
              .With(Padding(EdgeInsets{8.0F, 12.0F, 2.0F, 12.0F}),
                    Semantics{.label = "阶段：" + current_stage}));
    }
    std::string raw_line = event.raw;
    if (!event.excerpt.empty()) {
      raw_line += "\n" + event.excerpt;
      if (!event.caret.empty()) raw_line += "\n" + event.caret;
    }
    if (!event.suggestion.empty()) {
      raw_line += "\n建议：" + event.suggestion;
    }
    // Semantics label is the display form (span texts, location
    // already project-relative), not raw: a screen reader must
    // not read the full /sdcard path either. Long-press copy
    // keeps raw_line (full path + excerpt) for bug reports.
    std::string display_line;
    for (const core::LogSpan& span : event.spans) {
      display_line += span.text;
    }
    if (display_line.empty()) display_line = event.raw;
    if (!event.excerpt.empty()) {
      display_line += "\n" + event.excerpt;
      if (!event.caret.empty()) display_line += "\n" + event.caret;
    }
    if (!event.suggestion.empty()) {
      display_line += "\n建议：" + event.suggestion;
    }
    row_views.push_back(
        Text(EventText(event, palette))
            .Style(Style(13.0F, palette.text))
            // No LongPressGesture modifier: it suppresses link
            // activation in the gesture arena (device-measured
            // 2026-12-20, error location tap never fired); the
            // LongPress handler below still copies the line.
            .With(Padding(EdgeInsets{1.5F, 12.0F, 1.5F, 12.0F}),
                  Semantics{.label = display_line})
            .On<TextEvents::LinkActivated>(
                [on_link](const TextLinkActivation& link) {
                  ProbeLog("log_link_click target=" +
                           link.target.ToString());
                  if (on_link) on_link(link.target.ToString());
                })
            .On<LongPressEvents::Started>(
                [copy_text, raw_line](const LongPressEvent&) {
                  copy_text(raw_line, "已复制该行");
                }));
    // Source excerpt + caret under located errors/warnings
    // (user 2026-12-20): monospace so the ^ aligns by display
    // width under the offending character; part of the event
    // row, so level filtering hides/shows it with its diagnostic.
    if (!event.excerpt.empty()) {
      TextStyle excerpt_style;
      excerpt_style.font = Font::Monospace(12.5F);
      excerpt_style.foreground = palette.text;
      row_views.push_back(
          Text(event.excerpt)
              .Style(excerpt_style)
              .With(Padding(EdgeInsets{1.0F, 12.0F, 0.0F, 12.0F}),
                    Background{palette.code_background},
                    Semantics{.label = "源码摘录：" + event.excerpt}));
      if (!event.caret.empty()) {
        TextStyle caret_style;
        caret_style.font = Font::Monospace(12.5F).WithWeight(
            FontWeight::Bold);
        caret_style.foreground = SeverityColor(event.severity, palette);
        row_views.push_back(
            Text(event.caret)
                .Style(caret_style)
                .With(Padding(EdgeInsets{0.0F, 12.0F, 2.0F, 12.0F}),
                      Background{palette.code_background},
                      Semantics{.label = "错误位置标记"}));
      }
    }
    // Fix suggestion under the excerpt (compiler suggestion
    // field): semantic info colour, part of the event row.
    if (!event.suggestion.empty()) {
      row_views.push_back(
          Text("建议：" + event.suggestion)
              .Style(Style(12.5F, palette.link))
              .With(Padding(EdgeInsets{1.0F, 12.0F, 2.0F, 12.0F}),
                    Semantics{.label = "建议：" + event.suggestion}));
    }
  }
  children.push_back(
      ScrollView(Column(std::move(row_views))
                     .With(CrossAlign(CrossAxisAlignment::Stretch)))
          .Controller(controller)
          .With(Grow()));
  return Column(std::move(children))
      .With(CrossAlign(CrossAxisAlignment::Stretch));
}

}  // namespace

[[huxerui::composable]]
View BuildLogPanel(BuildLogPanelOptions options) {
  std::vector<core::LogEvent> events =
      core::ParseBuildLog(options.log, options.project_path);
  return EventListPanel(std::move(events), options.log, options.building,
                        options.build_ok, options.build_ms, "就绪",
                        "复制全部构建日志", options.palette,
                        options.on_message, options.on_link, true,
                        options.level, options.on_clear);
}

[[huxerui::composable]]
View EventLogPanel(EventLogPanelOptions options) {
  std::string raw;
  for (const core::LogEvent& event : options.events) {
    raw += event.raw;
    raw.push_back('\n');
  }
  return EventListPanel(std::move(options.events), std::move(raw),
                        false, -1, 0, options.empty_text,
                        options.copy_label, options.palette,
                        options.on_message, options.on_link, false,
                        options.level, options.on_clear);
}

}  // namespace tiehuxer::build_log_page
