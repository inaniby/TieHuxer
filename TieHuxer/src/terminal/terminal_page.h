// TieHuxer terminal page: original form is jackpal AndroidTerm embedded
// in the host (activity_term = top Toolbar + TermViewFlipper on black,
// menu Preferences / Reset term; INVENTORY §2 #28). The original entry
// point was not found in static evidence (ORIGINAL-PAGES / INVENTORY),
// so integration puts the entry in the center menu (see report).
//
// Sessions live in a process-wide model: leaving the page keeps shells
// running (original AndroidTerm behaviour, "Closes activity, leaving
// sessions running"); closing a tab or exiting the shell ends it.
//
// Entry points (user-confirmed from original screenshots, 2026-12-17):
// editor three-dot menu item 终端 (full page) and editor bottom panel
// tab 终端 among 构建/日志/终端 (embedded panel). Both forms share the
// same sessions; opening one after the other shows the same shells.
#pragma once

#include <functional>
#include <string>

#include <huxerui/huxerui.h>

namespace tiehuxer::terminal {

struct TerminalPageOptions {
  std::string home_directory;     // app-private data dir -> $HOME
  std::string tmp_directory;      // app-private cache dir -> $TMPDIR
  std::string working_directory;  // project dir (or storage root) -> cwd
  bool dark = false;
  // Terminal font size in sp (default 10); pinch (two-finger
  // TransformGesture) zooms 8..32 and reports the settled size
  // through on_font_size_changed for persistence.
  float font_size = 10.0F;
  std::function<void(float)> on_font_size_changed;
  std::function<void()> on_back;
};

// Composable page. Integration (app.cpp, owned by another line):
//   #include "terminal/terminal_page.h"
//   ... Page::Terminal branch:
//   content = tiehuxer::terminal::TerminalPage({
//       .home_directory = m.data_dir,
//       .tmp_directory = m.data_dir + "/cache",
//       .working_directory = m.current_project.path.empty()
//                                ? m.storage_root
//                                : m.current_project.path,
//       .dark = m.dark,
//       .on_back = [model, bump] { model->page = Page::Home; bump(); },
//   });
[[huxerui::composable]]
huxerui::View TerminalPage(TerminalPageOptions options);

// Embedded form for the editor bottom panel 终端 tab: no top bar/back,
// slim session row + terminal + status line + special-key bar. Fills
// whatever bounded height the panel gives it (terminal view grows).
//   content = tiehuxer::terminal::TerminalPanel({
//       .home_directory = m.data_dir,
//       .tmp_directory = m.data_dir + "/cache",
//       .working_directory = m.current_project.path,
//       .dark = m.dark,
//   });
struct TerminalPanelOptions {
  std::string home_directory;
  std::string tmp_directory;
  std::string working_directory;
  bool dark = false;
  bool show_key_bar = true;
  float font_size = 10.0F;
  std::function<void(float)> on_font_size_changed;
};

[[huxerui::composable]]
huxerui::View TerminalPanel(TerminalPanelOptions options);

// Queues a shell command line for the active session (run-config
// build_terminal: Linux 调试构建运行 executes the built ELF in the
// terminal page). Writes immediately when a live session exists;
// otherwise the command runs as soon as the next session opens
// (the caller opens the terminal page/panel right after queueing).
void QueueTerminalCommand(const std::string& command);

// Java pinch bridge entry (MainActivity.dispatchTouchEvent via the
// host router in app.cpp, which decides editor vs terminal by page
// and pinch position). Returns false when no terminal surface is
// mounted. Incremental scale; ended persists via on_font_size_changed.
bool ApplyTerminalPinch(float scale, bool ended);

// Like QueueTerminalCommand but always in a fresh session tab
// (Linux 调试构建运行: repeat runs get a new session in the
// bottom-panel terminal tab, never a new page; user 2026-12-19).
void QueueTerminalCommandInNewSession(const std::string& command);

// Opens a fresh session tab (bottom-panel title-bar + replacing the
// clear icon on the terminal tab; user 2026-12-19).
void NewTerminalSession();

}  // namespace tiehuxer::terminal
