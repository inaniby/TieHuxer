// TieHuxer build-log presentation logic (user feedback 2026-12-17):
// the 构建页 was flooded with TD-F-301 note lines, could not be
// copied, and did not follow the tail. Pure C++ (no HuxerUI) so the
// filtering / follow decisions are host-tested in
// tests/build_log_tests.cpp; src/build_log_page.cpp is UI only.
#pragma once

#include <cstddef>
#include <string>
#include <string_view>

namespace tiehuxer::core {

// A line is note-level when the compiler marked it as such
// ("aster build-t-apk: note: TD-F-301 ..."). Errors, warnings and
// host progress lines （开始构建 / 诊断 / 正在触发安装 / ...) are key
// lines and always stay visible.
bool IsBuildNoteLine(std::string_view line);

struct BuildLogView {
  // Text to render. With show_all=false each run of consecutive note
  // lines collapses to one placeholder line naming the count; key
  // lines keep their original order and text. With show_all=true
  // this is the log verbatim.
  std::string text;
  std::size_t total_lines = 0;
  std::size_t note_lines = 0;   // note lines in the full log
  std::size_t hidden_lines = 0; // note lines folded away (0 if show_all)
};

BuildLogView FilterBuildLog(std::string_view log, bool show_all);

// Tail-follow decision for the build log scroller. `offset` /
// `previous_max_offset` are the scroll metrics from before the new
// content grew the extent: sitting at (or within a couple of pixels
// of) the old bottom means the user is following the tail; having
// scrolled up away from it pauses following until they return to
// the bottom. Comparing against the previous maximum (not the new
// one) keeps a burst of new lines from looking like a scroll-up.
bool NextBuildLogFollowing(bool following, float offset,
                           float previous_max_offset);

}  // namespace tiehuxer::core
