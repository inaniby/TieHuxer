#pragma once

// TieHuxer 构建页/日志页 body (user 2026-12-20: original 结绳
// build/log output has hyperlinks, error locations that jump to
// the editor, and highlight colours; design
// research/BUILD-LOG-OUTPUT-DESIGN-20261220.md). Rendering only:
// the structured event model + parsing live in src/core/log_event.*
// (host-tested), this file turns events into AttributedText rows
// (highlight and hyperlink share the span model), stage group
// headers, a summary row, 日志等级 filtering, note folding,
// copy-all / long-press-copy-line and tail-follow scrolling.
//
// Semantic colours are host-chosen (original frame colour values
// unverified -- deviation registered in the design report);
// dark/light both supplied by the caller palette.

#include <huxerui/huxerui.h>

#include <functional>
#include <string>
#include <vector>

#include "core/log_event.h"

namespace tiehuxer::build_log_page {

struct LogPalette {
  huxerui::Color text;
  huxerui::Color text_secondary;
  huxerui::Color primary;
  huxerui::Color divider;
  huxerui::Color error;
  huxerui::Color warning;
  huxerui::Color success;
  huxerui::Color link;
  huxerui::Color code_background;
};

struct BuildLogPanelOptions {
  std::string log;       // full compile_log, unfiltered
  // Current project root: location links display project-relative
  // paths and located errors carry a source excerpt (core
  // ParseBuildLog); jump targets stay absolute.
  std::string project_path;
  bool building = false;
  // Finished-build outcome for the summary row; -1 unknown (no
  // build yet / plugin pack), 0 failed, 1 succeeded.
  int build_ok = -1;
  long long build_ms = 0;
  LogPalette palette;
  // Toast-style feedback for copy success/failure.
  std::function<void(std::string)> on_message;
  // Link activation: encoded target (core::EncodeLogLink form for
  // file locations, raw URL for external links).
  std::function<void(std::string)> on_link;
  // 日志等级 sheet index (core::LogLevelFilter); default Info 及以上.
  int level = 1;
  // Clear moved off the title bar (original shows 日志等级 there);
  // rendered as a small 清理 entry beside 复制全部 (deviation).
  std::function<void()> on_clear;
};

[[huxerui::composable]]
huxerui::View BuildLogPanel(BuildLogPanelOptions options);

// Same event rendering for the 日志页 (runtime log) and plugin
// panel tabs. `events` are pre-parsed (runtime lines via
// core::ParseRuntimeLog, plugin diagnostics as structured
// events); empty_text shows when there are none.
struct EventLogPanelOptions {
  std::vector<core::LogEvent> events;
  std::string empty_text;
  std::string copy_label = "复制全部日志";
  LogPalette palette;
  std::function<void(std::string)> on_message;
  std::function<void(std::string)> on_link;
  int level = 1;
  std::function<void()> on_clear;
};

[[huxerui::composable]]
huxerui::View EventLogPanel(EventLogPanelOptions options);

}  // namespace tiehuxer::build_log_page
