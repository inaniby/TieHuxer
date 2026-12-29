// See terminal_page.h.
#include "terminal_page.h"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <fstream>
#include <cmath>
#include <iterator>
#include <map>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

#include <huxerui/terminal.h>

#include "pty_backend.h"

#if defined(__ANDROID__) && !defined(NDEBUG)
#include <android/log.h>
#endif

namespace tiehuxer::terminal {
namespace {

using namespace huxerui;
namespace term = huxerui::terminal;

// Debug probe log, same tag as app.cpp (device verification).
void ProbeLog(const std::string& event) {
#if defined(__ANDROID__) && !defined(NDEBUG)
  __android_log_print(ANDROID_LOG_INFO, "TieHuxerProbe", "%s",
                      event.c_str());
#else
  (void)event;
#endif
}

struct Tab {
  std::uint64_t id = 0;
  std::string title;
  std::optional<term::TerminalSession> session;
  std::shared_ptr<PtyProcess> process;
  std::string error;
  bool exit_logged = false;
  std::string pending_command;  // run once shell is up (new-session run)
};

struct Model {
  std::vector<Tab> tabs;
  std::optional<std::uint64_t> active;
  std::uint64_t next_id = 1;
  bool ctrl_armed = false;
  float font_size = 0.0F;  // 0 = take options.font_size on mount
  // Pinch state (PointerIntercept, see TerminalSurface): Lib-Terminal
  // captures the first touch Down, so TransformGesture never wins the
  // arena on device (user 2026-12-19 pinch did nothing). Intercept
  // takes ownership when the second finger lands and we compute the
  // spread ourselves.
  std::map<std::int64_t, Point> pinch_points;
  bool pinching = false;
  float pinch_base_distance = 0.0F;
  float pinch_base_font = 10.0F;
  bool alt_armed = false;
  TerminalPageOptions options;
  std::vector<std::string> pending_commands;
  std::vector<std::string> pending_new_session_commands;
  std::optional<TaskScope> tasks;  // set while page/panel mounted
  // Lib-Terminal allows one interactive view per session: panel and
  // full page must never mount Terminal views for the same session
  // in one frame ("terminal session already has interactive view",
  // recomposition failed, device 2026-12-19). One surface owns the
  // view (1=panel, 2=page); the other renders a placeholder until
  // the owner unmounts and notifies. notify/tasks likewise belong
  // to the newest mounted surface and are only cleared by it.
  int surface_owner = 0;
  int notify_owner = 0;
  // Set by the mounted page; cleared on unmount. Sessions outlive the
  // page, so async completions notify through here when mounted.
  std::function<void()> notify;
  void Notify() {
    if (notify) notify();
  }
  Tab* ActiveTab() {
    for (auto& tab : tabs) {
      if (active && tab.id == *active) return &tab;
    }
    return nullptr;
  }
};

std::shared_ptr<Model> SharedModel() {
  static auto model = std::make_shared<Model>();
  return model;
}

// Java pinch bridge (see MainActivity.dispatchTouchEvent).
std::shared_ptr<Model> PinchModelImpl() {
  auto model = SharedModel();
  return model->surface_owner != 0 ? model : nullptr;
}
void ApplyPinchImpl(const std::shared_ptr<Model>& model, float scale,
                bool ended) {
  if (!model->pinching) {
    model->pinching = true;
    ProbeLog("terminal_pinch start");
  }
  if (scale > 0.0F) {
    model->font_size =
        std::clamp(model->font_size * scale, 8.0F, 32.0F);
    model->Notify();
  }
  if (ended) {
    model->pinching = false;
    ProbeLog("terminal_font size=" +
             std::to_string(static_cast<int>(model->font_size + 0.5F)));
    if (model->options.on_font_size_changed) {
      model->options.on_font_size_changed(model->font_size);
    }
  }
}

void OpenTab(const std::shared_ptr<Model>& model, TaskScope tasks,
             std::string pending_command = {}) {
  const auto id = model->next_id++;
  model->tabs.push_back(Tab{.id = id,
                            .title = "会话" + std::to_string(id),
                            .pending_command = std::move(pending_command)});
  model->active = id;
  model->Notify();

  PtyOptions pty;
#if defined(__ANDROID__)
  pty.executable = "/system/bin/sh";
#else
  pty.executable = "/bin/sh";
#endif
  pty.arguments = {"-i"};
  pty.working_directory = model->options.working_directory;
  pty.environment = DefaultShellEnvironment(model->options.home_directory,
                                            model->options.tmp_directory);
  // Short prompt (last cwd segment): /system/etc/mkshrc reassigns
  // PS1 after the environment is read, so point ENV at our rc in
  // HOME, which sources the system rc first and then overrides PS1.
  if (!model->options.home_directory.empty()) {
    const std::string rc_path =
        model->options.home_directory + "/.tiehuxer-shellrc";
    std::ofstream rc(rc_path, std::ios::trunc);
    if (rc) {
      rc << ShellRcContents();
      rc.close();
      if (rc) pty.environment["ENV"] = rc_path;
    }
  }
  tasks.Launch([model, id, pty, tasks]() -> Task<void> {
    auto result = co_await OpenPtyShellAsync(pty);
    for (auto& tab : model->tabs) {
      if (tab.id != id) continue;
      if (result.Succeeded()) {
        tab.session = std::move(result).Value().session;
        tab.process = std::move(result).Value().process;
        // Key-bar latch highlight follows the backend latch state.
        std::weak_ptr<Model> weak = model;
        tab.process->SetLatchCallback([weak] {
          if (auto locked = weak.lock()) {
            locked->ctrl_armed = false;
            locked->alt_armed = false;
            locked->Notify();
          }
        });
        ProbeLog("terminal_open tab=" + std::to_string(id));
        std::vector<std::string> queued;
        if (!tab.pending_command.empty()) {
          queued.push_back(tab.pending_command);
          tab.pending_command.clear();
        }
        // Run-config commands queued before any session existed.
        queued.insert(queued.end(), model->pending_commands.begin(),
                      model->pending_commands.end());
        model->pending_commands.clear();
        if (!queued.empty() && tab.process) {
          // Wait for the first prompt (output, then quiet) before
          // writing: written earlier, the tty echoes the command
          // bare and mksh redraws it after the prompt -- two lines
          // for one command (device 2026-12-19).
          auto process = tab.process;
          tasks.Launch([process, queued]() -> Task<void> {
            for (int waited = 0; waited < 5000; waited += 20) {
              if (process->OutputQuietFor(200)) break;
              co_await Delay(std::chrono::milliseconds(20));
            }
            for (const std::string& command : queued) {
              process->WriteRaw(command + "\n");
              ProbeLog("terminal_command_new_session " + command);
            }
          });
        }
      } else {
        tab.error = std::move(result).Error().message;
        ProbeLog("terminal_open_failed tab=" + std::to_string(id) +
                 " error=" + tab.error);
      }
      break;
    }
    model->Notify();
  });
}

void CloseTab(const std::shared_ptr<Model>& model, TaskScope tasks,
              std::uint64_t id) {
  std::optional<term::TerminalSession> session;
  for (auto it = model->tabs.begin(); it != model->tabs.end(); ++it) {
    if (it->id != id) continue;
    session = std::move(it->session);
    const auto following = model->tabs.erase(it);
    if (model->active && *model->active == id) {
      if (model->tabs.empty()) {
        model->active.reset();
      } else {
        model->active =
            (following == model->tabs.end() ? model->tabs.back()
                                            : *following)
                .id;
      }
    }
    break;
  }
  model->Notify();
  if (session) {
    tasks.Launch([session]() -> Task<void> {
      (void)co_await session->CloseAsync();
    });
  }
}

TextStyle Style(float size, Color color, bool bold = false) {
  TextStyle style;
  style.font = Font::System(size);
  if (bold) style.font = Font::System(size).WithWeight(FontWeight::Bold);
  style.foreground = color;
  return style;
}

std::string StatusText(const term::TerminalSnapshot& snapshot) {
  if (snapshot.error) return snapshot.error->message;
  switch (snapshot.status) {
    case term::TerminalStatus::Open:
      return "运行中";
    case term::TerminalStatus::Closing:
      return "正在关闭";
    case term::TerminalStatus::Closed:
      return "已关闭";
    case term::TerminalStatus::Failed:
      return "已失败";
    case term::TerminalStatus::Exited:
      if (snapshot.exit && snapshot.exit->code) {
        if (snapshot.exit->reason ==
            term::TerminalExitReason::Signaled) {
          return "已被信号 " + std::to_string(*snapshot.exit->code) +
                 " 终止";
        }
        return "已退出，退出码 " + std::to_string(*snapshot.exit->code);
      }
      return "已断开";
  }
  return {};
}

}  // namespace

[[huxerui::composable]]
View TerminalSurface(TerminalPageOptions options, bool full_page,
                     bool show_key_bar) {
  auto model = SharedModel();
  model->options = options;
  if (model->font_size <= 0.0F) {
    model->font_size = std::clamp(options.font_size, 8.0F, 32.0F);
  }
  auto version = UseState(0);
  (void)version.Get();
  const int surface_id = full_page ? 2 : 1;
  if (model->surface_owner == 0) model->surface_owner = surface_id;
  const bool owns_view = model->surface_owner == surface_id;
  auto tasks = UseApplicationTaskScope();
  const bool dark = options.dark;
  const Color surface =
      dark ? Color::Rgb(17, 17, 17) : Color::Rgb(255, 255, 255);
  const Color background =
      dark ? Color::Rgb(0, 0, 0) : Color::Rgb(247, 248, 249);
  const Color text =
      dark ? Color::Rgb(255, 255, 255) : Color::Rgb(33, 33, 33);
  const Color text_secondary =
      dark ? Color::Rgb(224, 224, 224) : Color::Rgb(117, 117, 117);
  const Color divider =
      dark ? Color::Rgb(28, 28, 28) : Color::Rgb(232, 232, 232);
  const Color primary = Color::Rgb(255, 0, 11);

  Lifecycle([model, version, tasks, surface_id] {
    model->notify = [version] {
      version.Update([](int& v) { ++v; });
    };
    model->notify_owner = surface_id;
    model->tasks = tasks;
    if (model->surface_owner == 0) {
      // Previous owner unmounted before this mount's composition
      // could claim (or after it rendered the placeholder).
      model->surface_owner = surface_id;
      model->Notify();
    }
    if (!model->pending_new_session_commands.empty()) {
      auto queued = std::move(model->pending_new_session_commands);
      model->pending_new_session_commands.clear();
      for (auto& command : queued) OpenTab(model, tasks, command);
    } else if (model->tabs.empty() ||
               (!model->pending_commands.empty() &&
                (!model->ActiveTab() || !model->ActiveTab()->process))) {
      OpenTab(model, tasks);
    }
    return [model, surface_id] {
      if (model->surface_owner == surface_id) {
        model->surface_owner = 0;
      }
      if (model->notify_owner == surface_id) {
        model->notify = nullptr;
        model->notify_owner = 0;
        model->tasks.reset();
      } else {
        // The other surface is mounted and waiting for the view:
        // wake it so it claims and renders the session.
        model->Notify();
      }
    };
  });

  Tab* active = model->ActiveTab();

  // ---- Top bar: back / title / session tabs / new session.
  std::vector<View> tab_views;
  for (const auto& tab : model->tabs) {
    const bool selected = model->active && tab.id == *model->active;
    tab_views.push_back(
        Row{Text(tab.title)
                .Style(Style(13.0F, selected ? primary : text_secondary,
                             selected))
                .With(Padding(EdgeInsets{6.0F, 2.0F, 6.0F, 10.0F}),
                      Semantics{.label = tab.title})
                .OnClick([model, id = tab.id] {
                  model->active = id;
                  model->Notify();
                }),
            Text("×")
                .Style(Style(14.0F, text_secondary))
                .With(Padding(EdgeInsets{6.0F, 10.0F, 6.0F, 4.0F}),
                      Semantics{.label = "关闭" + tab.title})
                .OnClick([model, tasks, id = tab.id] {
                  CloseTab(model, tasks, id);
                })}
            .With(CrossAlign(CrossAxisAlignment::Center),
                  Background{selected ? background : surface},
                  CornerRadius(6.0F))
            .Key(tab.id));
  }
  std::vector<View> top_children;
  if (full_page) {
    // Back arrow only (no 返回 text crowding the title; user
    // 2026-12-19), title after a clear gap like other pages.
    top_children.push_back(
        Text("‹")
            .Style(Style(22.0F, text_secondary))
            .With(Padding(EdgeInsets{8.0F, 6.0F, 8.0F, 14.9F}),
                  Semantics{.label = "返回"})
            .OnClick([options] {
              if (options.on_back) options.on_back();
            }));
    top_children.push_back(
        Text("终端")
            .Style(Style(16.0F, text, true))
            .With(Padding(EdgeInsets{0.0F, 4.0F, 0.0F, 12.0F})));
  }
  top_children.push_back(
      ScrollView(Row(std::move(tab_views)))
          .ScrollAxis(Axis::Horizontal)
          .With(Grow(), Padding(EdgeInsets{0.0F, 8.0F, 0.0F, 8.0F})));
  if (full_page) top_children.push_back(
      Text("＋")
          .Style(Style(20.0F, primary, true))
          .With(Padding(EdgeInsets{6.0F, 12.0F, 6.0F, 8.0F}),
                Semantics{.label = "新建会话"})
          .OnClick([model, tasks] { OpenTab(model, tasks); }));
  View top_bar = Column{
      Row(std::move(top_children))
          .With(Frame{.height = full_page ? 45.0F : 32.0F},
                CrossAlign(CrossAxisAlignment::Center),
                Background{surface}),
      Row{}.With(Frame{.height = 0.5F}, Background{Color::Rgb(51, 51, 51)}),
  }
                     .With(CrossAlign(CrossAxisAlignment::Stretch));

  // ---- Terminal body (original: black flipper filling the page).
  View body;
  std::string status;
  bool exited = false;
  if (!active) {
    body = Column{Text("暂无会话").Style(Style(14.0F, text_secondary)),
                  Text("新建会话")
                      .Style(Style(14.0F, primary, true))
                      .With(Padding(12.0F), Semantics{.label = "新建会话"})
                      .OnClick([model, tasks] { OpenTab(model, tasks); })}
               .With(Grow(), CrossAlign(CrossAxisAlignment::Center),
                     MainAlign(MainAxisAlignment::Center),
                     Background{Color::Rgb(0, 0, 0)});
  } else if (!active->error.empty()) {
    body = Column{Text("终端启动失败").Style(Style(15.0F, text, true)),
                  Text(active->error)
                      .Style(Style(13.0F, text_secondary))
                      .With(Padding(12.0F))}
               .With(Grow(), CrossAlign(CrossAxisAlignment::Center),
                     MainAlign(MainAxisAlignment::Center),
                     Background{Color::Rgb(0, 0, 0)});
  } else if (!owns_view) {
    body = Column{Text("终端已在另一处打开")
                      .Style(Style(14.0F, Color::Rgb(224, 224, 224)))}
               .With(Grow(), CrossAlign(CrossAxisAlignment::Center),
                     MainAlign(MainAxisAlignment::Center),
                     Background{Color::Rgb(0, 0, 0)});
  } else if (!active->session) {
    body = Column{Text("正在启动 shell…")
                      .Style(Style(14.0F, Color::Rgb(224, 224, 224)))}
               .With(Grow(), CrossAlign(CrossAxisAlignment::Center),
                     MainAlign(MainAxisAlignment::Center),
                     Background{Color::Rgb(0, 0, 0)});
  } else {
    const auto snapshot = active->session->Snapshot();
    status = StatusText(snapshot) + "  ·  " +
             std::to_string(snapshot.size.columns) + "×" +
             std::to_string(snapshot.size.rows) + "  ·  " +
             std::to_string(static_cast<int>(model->font_size + 0.5F)) +
             "sp";
    exited = snapshot.status == term::TerminalStatus::Exited ||
             snapshot.status == term::TerminalStatus::Failed ||
             snapshot.status == term::TerminalStatus::Closed;
    if (exited && !active->exit_logged) {
      active->exit_logged = true;
      ProbeLog("terminal_exit tab=" + std::to_string(active->id) +
               " status=" + StatusText(snapshot));
    }
    term::TerminalStyle style;
    style.font = Font::Monospace(model->font_size);
    style.foreground = Color::Rgb(224, 224, 224);
    style.background = Color::Rgb(0, 0, 0);
    style.cursor = Color::Rgb(255, 255, 255);
    // Horizontal inset: the grid is measured from the content
    // bounds (Lib-Terminal PrepareGeometry), so padding shrinks the
    // column count and the PTY winsize follows via ResizeAsync --
    // text no longer runs edge-to-edge where the last column
    // clipped against the screen edge (user report 2026-12-17).
    // Two-finger pinch zooms the terminal font (TransformGesture
    // scale is incremental; single-finger scroll/selection stays
    // with the terminal view). Settled size persists via options.
    auto persist_font = [model, options] {
      ProbeLog("terminal_font size=" +
               std::to_string(static_cast<int>(model->font_size + 0.5F)));
      if (options.on_font_size_changed) {
        options.on_font_size_changed(model->font_size);
      }
    };
    body = term::Terminal(*active->session, style,
                          {.auto_focus = true})
               .Key(active->id)
               .With(Grow(), Padding(EdgeInsets{0.0F, 6.0F, 0.0F, 6.0F}),
                     Background{Color::Rgb(0, 0, 0)},
                     TransformGesture{},
                     Semantics{.identifier = "tiehuxer-terminal"})
               .On<TransformEvents::Started>(
                   [](const TransformEvent& e) { ProbeLog("terminal_transform start n=" + std::to_string(e.pointer_count)); })
               .On<TransformEvents::Changed>(
                   [model](const TransformEvent& event) { ProbeLog("terminal_transform changed scale=" + std::to_string(event.scale));
                     if (event.scale > 0.0F) {
                       model->font_size = std::clamp(
                           model->font_size * event.scale, 8.0F, 32.0F);
                       model->Notify();
                     }
                   })
               .On<TransformEvents::Ended>(
                   [persist_font](const TransformEvent&) {
                     persist_font();
                   })
               .On<TransformEvents::Canceled>(
                   [persist_font](const TransformEvent&) {
                     persist_font();
                   })
               .On<ViewEvents::PointerIntercept>(
                   [model, persist_font](const PointerEvent& event) {
                     if (event.device_kind != PointerDeviceKind::Touch) {
                       return false;
                     }
                     auto& points = model->pinch_points;
                     auto spread = [&points] {
                       auto it = points.begin();
                       const Point a = it->second;
                       const Point b = std::next(it)->second;
                       const float dx = a.x - b.x;
                       const float dy = a.y - b.y;
                       return std::sqrt(dx * dx + dy * dy);
                     };
                     switch (event.type) {
                       case PointerEventType::Down: {
                         points[event.pointer_id] = event.position;
                         if (points.size() >= 2 && !model->pinching) {
                           model->pinching = true;
                           model->pinch_base_distance = spread();
                           model->pinch_base_font = model->font_size;
                           ProbeLog("terminal_pinch start");
                           return true;  // sole owner, cancels terminal
                         }
                         return model->pinching;
                       }
                       case PointerEventType::Move: {
                         auto it = points.find(event.pointer_id);
                         if (it != points.end()) it->second = event.position;
                         if (model->pinching && points.size() >= 2 &&
                             model->pinch_base_distance > 1.0F) {
                           model->font_size = std::clamp(
                               model->pinch_base_font * spread() /
                                   model->pinch_base_distance,
                               8.0F, 32.0F);
                           model->Notify();
                           return true;
                         }
                         return false;
                       }
                       case PointerEventType::Up:
                       case PointerEventType::Cancel: {
                         points.erase(event.pointer_id);
                         if (model->pinching && points.size() < 2) {
                           model->pinching = false;
                           persist_font();
                         }
                         return false;
                       }
                     }
                     return false;
                   });
  }

  // ---- Special-key bar. Keys write straight to the PTY master through
  // the shared PtyProcess (TerminalSession has no public write API);
  // ^C goes through Interrupt() so it stays ordered with typed input.
  auto key_button = [&](const std::string& label, float width,
                        bool highlighted,
                        std::function<void()> on_click) {
    // Row wrapper centres the glyph both axes; alignment on the
    // Text itself left symbols sitting high (user 2026-12-20).
    return Row{Text(label).Style(
               Style(11.0F, Color::Rgb(224, 224, 224), highlighted))}
        .With(Frame{.width = width, .height = 28.0F},
              CrossAlign(CrossAxisAlignment::Center),
              MainAlign(MainAxisAlignment::Center),
              Background{highlighted ? primary : Color::Transparent()},
              CornerRadius(6.0F), Semantics{.label = label})
        .OnClick(std::move(on_click))
        .Key(label);
  };
  auto send_raw = [model](std::string bytes) {
    return [model, bytes = std::move(bytes)] {
      if (Tab* tab = model->ActiveTab(); tab && tab->process) {
        tab->process->WriteRaw(bytes);
      }
    };
  };
  std::vector<View> row1;
  row1.push_back(key_button("ESC", 42.0F, false, send_raw("\x1b")));
  row1.push_back(key_button("TAB", 42.0F, false, send_raw("\t")));
  row1.push_back(key_button("CTRL", 46.0F, model->ctrl_armed, [model] {
    model->ctrl_armed = !model->ctrl_armed;
    if (Tab* tab = model->ActiveTab(); tab && tab->process) {
      tab->process->SetCtrlArmed(model->ctrl_armed);
    }
    model->Notify();
  }));
  row1.push_back(key_button("ALT", 40.0F, model->alt_armed, [model] {
    model->alt_armed = !model->alt_armed;
    if (Tab* tab = model->ActiveTab(); tab && tab->process) {
      tab->process->SetAltArmed(model->alt_armed);
    }
    model->Notify();
  }));
  row1.push_back(key_button("←", 36.0F, false, send_raw("\x1b[D")));
  row1.push_back(key_button("↓", 36.0F, false, send_raw("\x1b[B")));
  row1.push_back(key_button("↑", 36.0F, false, send_raw("\x1b[A")));
  row1.push_back(key_button("→", 36.0F, false, send_raw("\x1b[C")));
  row1.push_back(key_button("HOME", 48.0F, false, send_raw("\x1b[H")));
  row1.push_back(key_button("END", 42.0F, false, send_raw("\x1b[F")));
  std::vector<View> row2;
  row2.push_back(key_button("PGUP", 48.0F, false, send_raw("\x1b[5~")));
  row2.push_back(key_button("PGDN", 48.0F, false, send_raw("\x1b[6~")));
  row2.push_back(key_button("^C", 36.0F, false, [model] {
    if (Tab* tab = model->ActiveTab(); tab && tab->session) {
      tab->session->Interrupt();
    }
  }));
  row2.push_back(key_button("^D", 36.0F, false, send_raw("\x04")));
  row2.push_back(key_button("^Z", 36.0F, false, send_raw("\x1a")));
  for (const char* symbol : {"|", "/", "-", "~", ".", "_", ":"}) {
    row2.push_back(
        key_button(symbol, 32.0F, false, send_raw(symbol)));
  }
  // Key bar follows the terminal theme (body is always black),
  // not the app theme: no white block under a dark terminal
  // (user 2026-12-19).
  const Color key_bar_background = Color::Rgb(0, 0, 0);
  // Horizontal inset so the first/last keys do not sit flush
  // against the screen edges (user report 2026-12-17).
  // One divider form everywhere in the terminal stack (user
  // 2026-12-20: status/key-bar lines were doubled and fuzzy):
  // a single 1dp row in one color at each boundary, no borders.
  const Color term_divider = Color::Rgb(51, 51, 51);
  // Exactly one 0.5dp divider per boundary (user 2026-12-20
  // 14:35: terminal/status still read as a double line at 1dp):
  // terminal|status, status|key-bar, key rows, key-bar|tab bar.
  auto term_line = [term_divider] {
    return Row{}.With(Frame{.height = 0.5F},
                      Background{term_divider});
  };
  View key_bar = Column{
      term_line(),
      ScrollView(Row(std::move(row1)))
          .ScrollAxis(Axis::Horizontal)
          .With(Frame{.height = 28.0F},
                Padding(EdgeInsets{0.0F, 6.0F, 0.0F, 6.0F}),
                Background{key_bar_background}),
      term_line(),
      ScrollView(Row(std::move(row2)))
          .ScrollAxis(Axis::Horizontal)
          .With(Frame{.height = 28.0F},
                Padding(EdgeInsets{0.0F, 6.0F, 0.0F, 6.0F}),
                Background{key_bar_background}),
      term_line(),
  }
                     .With(CrossAlign(CrossAxisAlignment::Stretch),
                           // Official 0.8.0: shortcut taps must not
                           // steal terminal focus / dismiss the IME.
                           PreventFocusChange{});

  // ---- Status line: lifecycle + grid size (+ restart when exited,
  // the original Reset term menu entry in page form).
  std::vector<View> status_children;
  status_children.push_back(
      Text(status.empty() ? " " : status)
          .Style(Style(6.0F, Color::Rgb(160, 160, 160)))
          .With(Semantics{.label = "终端状态"}));
  status_children.push_back(Spacer());
  if (exited) {
    status_children.push_back(
        Text("重新启动")
            .Style(Style(13.0F, primary, true))
            .With(Padding(EdgeInsets{4.0F, 8.0F, 4.0F, 8.0F}),
                  Semantics{.label = "重新启动"})
            .OnClick([model, tasks] { OpenTab(model, tasks); }));
  }
  View status_bar = Column{
      Row{}.With(Frame{.height = 0.5F},
                 Background{Color::Rgb(51, 51, 51)}),
      Row(std::move(status_children))
          .With(Frame{.height = 12.0F},
                Padding(EdgeInsets{0.0F, 8.0F, 0.0F, 8.0F}),
                CrossAlign(CrossAxisAlignment::Center),
                Background{Color::Rgb(0, 0, 0)}),
  }
                        .With(CrossAlign(CrossAxisAlignment::Stretch));

  if (show_key_bar) {
    return Column{std::move(top_bar), std::move(body),
                  std::move(status_bar), std::move(key_bar)}
        .With(CrossAlign(CrossAxisAlignment::Stretch),
              Background{background});
  }
  return Column{std::move(top_bar), std::move(body),
                std::move(status_bar)}
      .With(CrossAlign(CrossAxisAlignment::Stretch),
            Background{background});
}

void QueueTerminalCommand(const std::string& command) {
  auto model = SharedModel();
  if (Tab* tab = model->ActiveTab(); tab && tab->process && tab->session) {
    const auto snapshot = tab->session->Snapshot();
    if (snapshot.status == term::TerminalStatus::Open) {
      tab->process->WriteRaw(command + "\n");
      ProbeLog("terminal_command " + command);
      model->Notify();
      return;
    }
  }
  model->pending_commands.push_back(command);
  model->Notify();
}

void QueueTerminalCommandInNewSession(const std::string& command) {
  auto model = SharedModel();
  if (model->tasks) {
    OpenTab(model, *model->tasks, command);
  } else {
    model->pending_new_session_commands.push_back(command);
    model->Notify();
  }
}

void NewTerminalSession() {
  auto model = SharedModel();
  if (model->tasks) {
    OpenTab(model, *model->tasks);
  } else {
    model->pending_new_session_commands.push_back("");
    model->Notify();
  }
}

[[huxerui::composable]]
View TerminalPage(TerminalPageOptions options) {
  return TerminalSurface(std::move(options), true, true);
}

[[huxerui::composable]]
View TerminalPanel(TerminalPanelOptions options) {
  TerminalPageOptions page_options;
  page_options.home_directory = options.home_directory;
  page_options.tmp_directory = options.tmp_directory;
  page_options.working_directory = options.working_directory;
  page_options.dark = options.dark;
  page_options.font_size = options.font_size;
  page_options.on_font_size_changed = options.on_font_size_changed;
  return TerminalSurface(std::move(page_options), false,
                         options.show_key_bar);
}

// HuxerUI 0.8.0 Android touch collapses multi-touch to a single
// pointer_id=0 sequence (second finger = Cancel + new Down, probe
// 2026-12-19), so TransformGesture/PointerIntercept never see two
// pointers. MainActivity.dispatchTouchEvent intercepts 2-pointer
// MotionEvents; the host router (app.cpp nativePinch) forwards the
// incremental scale here when the pinch targets the terminal.
bool ApplyTerminalPinch(float scale, bool ended) {
  auto model = PinchModelImpl();
  if (!model) return false;
  ApplyPinchImpl(model, scale, ended);
  return true;
}

}  // namespace tiehuxer::terminal
