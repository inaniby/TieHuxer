// See build_log.h.
#include "build_log.h"

namespace tiehuxer::core {

bool IsBuildNoteLine(std::string_view line) {
  // Compiler diagnostics are "aster <cmd>: note: <code> ..." (also
  // tolerate a bare "note:" prefix). Match the level marker, not a
  // specific code, so other note codes fold the same way. A key line
  // merely mentioning the word note later in prose does not match:
  // the marker must be ": note:" or a leading "note:".
  if (line.rfind("note:", 0) == 0) return true;
  return line.find(": note:") != std::string_view::npos;
}

BuildLogView FilterBuildLog(std::string_view log, bool show_all) {
  BuildLogView view;
  if (show_all) {
    view.text = std::string(log);
  }
  std::size_t pos = 0;
  std::size_t folded_run = 0;
  const auto flush_run = [&] {
    if (folded_run == 0) return;
    if (!show_all) {
      view.text += "…（已折叠 " + std::to_string(folded_run) +
                   " 行 note，点「展开全部」查看）\n";
      view.hidden_lines += folded_run;
    }
    folded_run = 0;
  };
  while (pos < log.size()) {
    const std::size_t newline = log.find('\n', pos);
    const std::size_t end =
        newline == std::string_view::npos ? log.size() : newline;
    const std::string_view line = log.substr(pos, end - pos);
    ++view.total_lines;
    if (IsBuildNoteLine(line)) {
      ++view.note_lines;
      ++folded_run;
    } else {
      flush_run();
      if (!show_all) {
        view.text.append(line);
        if (newline != std::string_view::npos) view.text.push_back('\n');
      }
    }
    if (newline == std::string_view::npos) break;
    pos = newline + 1;
  }
  flush_run();
  return view;
}

bool NextBuildLogFollowing(bool following, float offset,
                           float previous_max_offset) {
  if (previous_max_offset <= 0.0F) return true;  // nothing to scroll yet
  if (offset >= previous_max_offset - 2.0F) return true;   // at bottom
  if (offset < previous_max_offset - 24.0F) return false;  // scrolled up
  return following;  // near-bottom jitter keeps the previous state
}

}  // namespace tiehuxer::core
