// TieHuxer P4b/P4c layout-designer page.  See designer_page.h.
// Form follows the original TieAppLayoutDesign (research §2.2-2.4):
// full-screen canvas, red floating 编辑/属性 buttons opening the
// left/right drawers, 基础操作 palette + 布局结构 tree + operation
// row + chrome switches on the left, 属性配置 grouped panel on the
// right.  Preview is A1: Android-semantics measure from the P4a
// core + Canvas scene drawing; it is an approximation and the page
// says so （预览为近似，真机为准） -- real acceptance is 打包运行.
// Deviations from the original, by decision: explicit 保存 button
// in a slim top bar (P4-9, original actionbar is gone and its save
// timing is unverified), property deletion offered (P4-8).
#include "designer_page.h"

#include <huxerui/colorpicker.h>

#include <algorithm>
#include <chrono>
#include <ctime>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <map>
#include <optional>
#include <sstream>
#include <utility>

#include "designer_ui_core.h"

namespace tiehuxer::designer_page {
namespace {

using namespace huxerui;
namespace core = tiehuxer::designer;
namespace dui = tiehuxer::designer::ui;

using StatePtr = std::shared_ptr<DesignerState>;
using Bump = std::function<void()>;

// Records the wrapped canvas stack's window-space origin so
// PointerEvent window coordinates can be made canvas-local
// without hand-summing bar heights (which missed the safe-area
// inset: touches landed ~30dp low, user video 2026-12-26).
// PresentationBounds during Measure is the previous committed
// layout; bar geometry is stable.  (Layout canvas also
// recalibrates from its DragEvent window_position - position;
// drawn canvas must not: a DragGesture there cancels Pointer
// Move, see gesture_layer below.)
// PresentationBounds, DragEvent::window_position and
// PointerEvent::position are all window coordinates (SDK
// event.h: ViewEvents use the window coordinate space).
// Probe 2026-12-26 main display: injected tap y=338.5dp arrived
// as ptr y=338.5, canvas bounds top=120.9, but subtracting
// window_h-content_h (52.9 = top+bottom safe-area insets)
// stored origin=68.0, so hits landed 52.9dp low.  Virtual
// display probe showed the same shape (bounds top=88, stored
// 67.8); its boundary judge passed only because the judge's
// rendered-boundary formula was off by the same amount.
// No conversion: origin is the measured bounds as-is.
float PointerSpaceOriginY(const DesignerState& /*state*/,
                          float window_y, float /*content_h*/) {
  return window_y;
}

struct CanvasOriginSink {
  using Value = std::function<void(float, float)>;
};

class OriginProbeLayout final : public Layout<OriginProbeLayout> {
 public:
  using Layout::Layout;
  static LayoutResult Measure(LayoutContext& context, ViewNode& node,
                              Constraints constraints) {
    const Rect bounds = node.PresentationBounds();
    if (!bounds.IsEmpty()) {
      if (const auto* sink = node.LayoutValue<CanvasOriginSink>())
        (*sink)(bounds.x, bounds.y);
    }
    LayoutResult result;
    Size size{0.0F, 0.0F};
    for (ViewNode& child : node.Children()) {
      size = context.Measure(child, constraints);
      result.Place(child, {0.0F, 0.0F});
    }
    return result.SetSize(constraints.Constrain(size));
  }
};

TextStyle Style(float size, Color color, bool bold = false) {
  TextStyle style;
  style.font = Font::System(size);
  style.foreground = color;
  if (bold) style.font = Font::System(size).WithWeight(FontWeight::Bold);
  return style;
}

void Probe(const DesignerCallbacks& callbacks, const std::string& event) {
  if (callbacks.on_probe) callbacks.on_probe(event);
}

bool ReadFileText(const std::string& path, std::string* out) {
  std::ifstream in(path, std::ios::binary);
  if (!in) return false;
  std::ostringstream buffer;
  buffer << in.rdbuf();
  *out = buffer.str();
  return true;
}

// Temp-file + rename, same crash-atomic form as editor SaveTab.
bool WriteFileAtomic(const std::string& path, const std::string& text,
                     std::string* error) {
  const std::filesystem::path target(path);
  const std::filesystem::path temp =
      target.parent_path() /
      ("." + target.filename().string() + ".tiehuxer-designer-tmp");
  {
    std::ofstream out(temp, std::ios::binary | std::ios::trunc);
    if (!out) {
      *error = "无法写入临时文件：" + temp.string();
      return false;
    }
    out << text;
    out.flush();
    if (!out) {
      *error = "写入失败：" + path;
      return false;
    }
  }
  std::error_code ec;
  std::filesystem::rename(temp, target, ec);
  if (ec) {
    std::error_code remove_ec;
    std::filesystem::remove(temp, remove_ec);
    *error = "写入失败：" + path;
    return false;
  }
  return true;
}

enum class SaveOutcome { Saved, Conflict, Failed };

// Explicit save (P4-9): external-change check, emit -> reparse
// round-trip verification (EmitVerified), pending 事件-header
// renames applied to the emitted text, atomic write, reload the
// model from what was written so spans/fingerprint are fresh.
SaveOutcome SaveDesigner(StatePtr state,
                         const DesignerCallbacks& callbacks, bool force) {
  std::string disk;
  if (!ReadFileText(state->file_path, &disk)) {
    state->SetMessage("保存失败：无法读取 " + state->file_name, true);
    return SaveOutcome::Failed;
  }
  if (!force && state->doc.HasExternalChange(disk)) {
    state->dialog = "conflict";
    Probe(callbacks, "designer_save conflict");
    return SaveOutcome::Conflict;
  }
  std::string error;
  const std::optional<std::string> emitted =
      state->doc.EmitVerified(&error);
  if (!emitted) {
    state->SetMessage("保存失败：" + error, true);
    Probe(callbacks, "designer_save verify_fail");
    return SaveOutcome::Failed;
  }
  std::string text = *emitted;
  for (const auto& [old_name, new_name] : state->pending_renames) {
    text = core::RewriteEventHeaders(text, old_name, new_name).first;
  }
  if (!WriteFileAtomic(state->file_path, text, &error)) {
    state->SetMessage("保存失败：" + error, true);
    return SaveOutcome::Failed;
  }
  const std::string selected = state->selected_id;
  state->doc = core::Document::Parse(text, state->doc.active_registries(),
                            state->doc.plugin_registries());
  state->selected_id =
      state->doc.FindNode(selected) ? selected : std::string{};
  state->pending_renames.clear();
  state->dialog.clear();
  state->SetMessage("已保存到 " + state->file_name);
  Probe(callbacks, "designer_save ok nodes=" +
                       std::to_string(state->doc.nodes().size()));
  if (callbacks.on_saved) callbacks.on_saved(state->file_path, text);
  return SaveOutcome::Saved;
}

// Reload from disk, discarding model edits （冲突弹选「重新载入」
 // and the 更新到设计器 re-sync semantics).
bool ReloadDesigner(StatePtr state, const DesignerCallbacks& callbacks) {
  std::string disk;
  if (!ReadFileText(state->file_path, &disk)) {
    state->SetMessage("重新载入失败：无法读取 " + state->file_name, true);
    return false;
  }
  const std::string selected = state->selected_id;
  state->doc = core::Document::Parse(disk, state->doc.active_registries(),
                            state->doc.plugin_registries());
  state->selected_id =
      state->doc.FindNode(selected) ? selected : std::string{};
  state->pending_renames.clear();
  state->dialog.clear();
  state->SetMessage("已重新载入 " + state->file_name + "（未保存改动已丢弃）");
  Probe(callbacks, "designer_reload");
  if (callbacks.on_saved) callbacks.on_saved(state->file_path, disk);
  return true;
}

// 添加事件 (P4c): save first so the stub lands in the same text
// the model describes, then generate/jump through the shared core
// generator (research §5.5).  Event bodies are never modified.
void AddEvent(StatePtr state, const DesignerCallbacks& callbacks,
              const std::string& event_name) {
  const core::Node* node = state->doc.FindNode(state->selected_id);
  if (!node) {
    state->SetMessage("先选中一个组件", true);
    return;
  }
  const std::string var_name = node->id;
  const std::string kind = node->kind;
  if (state->doc.dirty() || !state->pending_renames.empty()) {
    if (SaveDesigner(state, callbacks, false) != SaveOutcome::Saved) {
      if (state->dialog != "conflict")
        state->SetMessage("添加事件前保存失败，已取消", true);
      return;
    }
  }
  const core::EventStubResult stub = core::MakeEventStub(
      state->doc.source(), state->doc.class_name(), var_name, kind,
      event_name);
  if (!stub.ok) {
    state->SetMessage(stub.error, true);
    return;
  }
  if (stub.already_exists) {
    Probe(callbacks, "designer_event jump " + var_name + ":" + event_name);
    if (callbacks.on_jump_event)
      callbacks.on_jump_event(state->file_path, stub.insert_pos);
    return;
  }
  std::string text = state->doc.source();
  text.insert(stub.insert_pos, stub.stub_text);
  std::string error;
  if (!WriteFileAtomic(state->file_path, text, &error)) {
    state->SetMessage("添加事件失败：" + error, true);
    return;
  }
  state->doc = core::Document::Parse(text, state->doc.active_registries(),
                            state->doc.plugin_registries());
  state->selected_id = var_name;
  Probe(callbacks, "designer_event add " + var_name + ":" + event_name);
  if (callbacks.on_saved) callbacks.on_saved(state->file_path, text);
  if (callbacks.on_jump_event)
    callbacks.on_jump_event(state->file_path, stub.insert_pos);
}

// ------------------------------------------------------------ widgets

template <typename F>
View PillButton(const DesignerTheme& p, const std::string& label,
                bool primary, F on_click, bool enabled = true) {
  float text_width = 0.0F;
  for (std::size_t i = 0; i < label.size();) {
    const unsigned char c = static_cast<unsigned char>(label[i]);
    const std::size_t len = c < 0x80 ? 1 : c < 0xE0 ? 2 : c < 0xF0 ? 3 : 4;
    text_width += len == 1 ? 8.0F : 15.0F;
    i += len;
  }
  View row = Row{Text(label).Style(Style(
                     14.0F,
                     !enabled ? p.muted
                              : primary ? p.on_primary : p.text,
                     primary))}
                 .With(Frame{.width = text_width + 36.0F, .height = 36.0F},
                       Padding(EdgeInsets{6.0F, 16.0F, 6.0F, 16.0F}),
                       CrossAlign(CrossAxisAlignment::Center),
                       MainAlign(MainAxisAlignment::Center),
                       Background{primary ? p.primary : p.background},
                       CornerRadius(18.0F), Semantics{.label = label})
                 .Key(label);
  // Always attach the handler, gated on enabled: removing
  // OnClick leaves the retained view's old handler (and press
  // state) live after the button disables.
  row = std::move(row).OnClick(
      [enabled, on_click = std::move(on_click)] {
        if (enabled) on_click();
      });
  return row;
}

// Compact QiSwitch form for drawer rows (54.8x35 original switch
// is too wide next to drawer labels; same visual language).
template <typename F>
View Toggle(const DesignerTheme& p, bool on, const std::string& label,
            F on_toggle) {
  View thumb = Row{}.With(Frame{.width = 20.0F, .height = 20.0F},
                          Background{Color::Rgb(255, 255, 255)},
                          Border{.color = p.divider, .width = 1.0F},
                          CornerRadius(10.0F));
  std::vector<View> cells;
  if (on) {
    cells.push_back(Row{}.With(Frame{.width = 18.0F}));
    cells.push_back(std::move(thumb));
  } else {
    cells.push_back(std::move(thumb));
    cells.push_back(Row{}.With(Frame{.width = 18.0F}));
  }
  return Row(std::move(cells))
      .With(Frame{.width = 42.0F, .height = 26.0F},
            Padding(EdgeInsets{0.0F, 2.0F, 0.0F, 2.0F}),
            CrossAlign(CrossAxisAlignment::Center),
            Background{on ? p.primary : p.surface},
            Border{.color = on ? p.primary : p.divider, .width = 1.0F},
            CornerRadius(13.0F), Semantics{.label = label})
      .OnClick(std::move(on_toggle));
}

// Bottom-sheet modal in the host form (scrim + top-rounded card +
// 取消 pill), same as app.cpp BottomSheetOverlay.
View SheetOverlay(const DesignerTheme& p, const std::string& title,
                  std::vector<View> rows, bool with_cancel,
                  std::function<void()> on_close) {
  std::vector<View> card;
  if (!title.empty()) {
    card.push_back(
        Row{Text(title).Style(Style(20.0F, p.text))}
            .With(Padding(EdgeInsets{12.0F, 12.0F, 5.0F, 12.0F}),
                  CrossAlign(CrossAxisAlignment::Center),
                  MainAlign(MainAxisAlignment::Center),
                  Semantics{.label = title}));
  }
  for (auto& row : rows) card.push_back(std::move(row));
  if (with_cancel) {
    card.push_back(Row{}.With(Frame{.height = 10.0F}));
    card.push_back(
        Column{Row{Text("取消").Style(Style(16.0F, p.negative_text))}
                   .With(Frame{.height = 50.0F},
                         CrossAlign(CrossAxisAlignment::Center),
                         MainAlign(MainAxisAlignment::Center),
                         Background{p.negative}, CornerRadius(25.0F),
                         Semantics{.label = "取消"})
                   .OnClick(on_close)}
            .With(Padding(EdgeInsets{0.0F, 15.0F, 0.0F, 15.0F}),
                  CrossAlign(CrossAxisAlignment::Stretch)));
    card.push_back(Row{}.With(Frame{.height = 10.0F}));
  }
  return Stack{
      Row{}
          .With(Background{Color::Rgb(0, 0, 0, 0.45F)},
                Semantics{.label = "关闭弹窗"})
          .OnClick(on_close),
      Column{Spacer(),
             Column(std::move(card))
                 .With(CrossAlign(CrossAxisAlignment::Stretch),
                       Background{p.surface},
                       CornerRadius(CornerRadii::Top(15.0F)))
                 .OnClick([] {})}
          .With(CrossAlign(CrossAxisAlignment::Stretch)),
  }
      .With(Align(HorizontalAlignment::Stretch,
                  VerticalAlignment::Stretch));
}

View SheetTextRow(const DesignerTheme& p, const std::string& label,
                  Color color, std::function<void()> on_click) {
  return Row{Text(label).Style(Style(16.0F, color))}
      .With(Frame{.height = 48.0F},
            CrossAlign(CrossAxisAlignment::Center),
            MainAlign(MainAxisAlignment::Center),
            Semantics{.label = label})
      .OnClick(std::move(on_click))
      .Key(label);
}

// ------------------------------------------------------------- canvas

struct PreviewPalette {
  Color background;
  Color surface;
  Color text;
  Color secondary;
  Color primary;
  Color divider;
  Color border;
};

PreviewPalette PreviewFor(bool dark,
                          std::optional<long long> theme_color = {}) {
  PreviewPalette p;
  // Component primary follows the designed app's @主题配置.主题色
  // when declared; otherwise the Huxer Design primary
  // #1763EB, same as the MD template entry.  (The old
  // hard-coded template red #F44336 made every preview's bars
  // red regardless of the real app, user 2026-12-23.)
  p.primary = theme_color
                  ? Color::Argb32(
                        static_cast<std::uint32_t>(*theme_color))
                  : Color::Rgb(23, 99, 235);
  if (dark) {
    p.background = Color::Rgb(18, 18, 18);
    p.surface = Color::Rgb(30, 30, 30);
    p.text = Color::Rgb(255, 255, 255);
    p.secondary = Color::Rgb(176, 176, 176);
    p.divider = Color::Rgb(51, 51, 51);
    p.border = Color::Rgb(97, 97, 97);
  } else {
    p.background = Color::Rgb(255, 255, 255);
    p.surface = Color::Rgb(255, 255, 255);
    p.text = Color::Rgb(33, 33, 33);
    p.secondary = Color::Rgb(117, 117, 117);
    p.divider = Color::Rgb(224, 224, 224);
    p.border = Color::Rgb(189, 189, 189);
  }
  return p;
}

constexpr float kStatusBarH = 24.0F;
constexpr float kTitleBarH = 56.0F;
constexpr float kTopBarH = 48.0F;
constexpr float kStatusStripH = 28.0F;
constexpr float kDeviceBarH = 40.0F;

// Simulated-screen geometry for the current canvas size.  Single
// source for painting, hit-testing and drag so they cannot drift.
// 本机 (device 0) resolves to the real window dp, never the
// designer canvas (shorter than the screen: user 2026-12-23
// 本机尺寸不对）.
std::pair<double, double> EffectiveDevice(const DesignerState& state) {
  if (state.device_w > 0.0 && state.device_h > 0.0)
    return {state.device_w, state.device_h};
  if (state.benji_w > 0.0 && state.benji_h > 0.0)
    return {state.benji_w, state.benji_h};
  return {state.window_w > 0.0 ? state.window_w : 411.4,
          state.window_h > 0.0 ? state.window_h : 910.0};
}

dui::ShellGeometry GeometryFor(const DesignerState& state, float canvas_w,
                               float canvas_h) {
  const auto dev = EffectiveDevice(state);
  return dui::ComputeShellGeometry(canvas_w, canvas_h, dev.first,
                                   dev.second, state.show_shell,
                                   state.device_kind);
}

// 12x12 shell-form icon (user spec: icon 12x12sp, text 12sp),
// drawn per kind: phone tall, tablet wide, fold creased.
View DeviceIcon(dui::ShellKind kind, Color color) {
  return Canvas([kind, color](PaintContext& paint, Size) {
           StrokeStyle stroke;
           stroke.width = 1.2F;
           if (kind == dui::ShellKind::Tablet) {
             paint.DrawBorder(Rect{0.6F, 1.6F, 10.8F, 8.8F}, color,
                              stroke, CornerRadii{1.6F});
             paint.DrawCircle(Point{6.0F, 6.0F}, 0.9F, color);
           } else if (kind == dui::ShellKind::Fold) {
             paint.DrawBorder(Rect{0.6F, 0.6F, 10.8F, 10.8F}, color,
                              stroke, CornerRadii{1.6F});
             StrokeStyle crease;
             crease.width = 0.8F;
             paint.DrawLine(Point{6.0F, 1.2F}, Point{6.0F, 10.8F},
                            color, crease);
           } else {
             paint.DrawBorder(Rect{2.6F, 0.6F, 6.8F, 10.8F}, color,
                              stroke, CornerRadii{1.8F});
             paint.DrawCircle(Point{6.0F, 2.6F}, 0.8F, color);
             paint.DrawRect(Rect{4.6F, 9.9F, 2.8F, 0.9F}, color,
                            CornerRadii{0.45F});
           }
         })
      .With(Frame{.width = 12.0F, .height = 12.0F});
}

bool TitleBarShown(const DesignerState& state) {
  // Designer toggle AND the app's real configuration
  // （显示标题栏 = 假 / 无标题栏 theme hides it for real).
  const bool configured = state.chrome.show_title
                              ? *state.chrome.show_title
                              : !state.chrome.no_title_bar;
  return state.show_title_bar && configured;
}

float ChromeHeight(const DesignerState& state) {
  return (state.show_status_bar ? kStatusBarH : 0.0F) +
         (TitleBarShown(state) ? kTitleBarH : 0.0F);
}

std::string TextProp(const core::Node& node, const char* name,
                     const std::string& fallback) {
  const std::optional<core::Value> value = node.Get(name);
  if (value && value->kind == core::ValueKind::Text && !value->text.empty())
    return value->text;
  return fallback;
}

std::optional<Color> ColorProp(const core::Node& node, const char* name) {
  const std::optional<core::Value> value = node.Get(name);
  if (value && value->kind == core::ValueKind::Integer)
    return Color::Argb32(static_cast<std::uint32_t>(value->integer));
  return std::nullopt;
}

float FontSizeProp(const core::Node& node, float fallback) {
  std::optional<core::Value> value = node.Get("字体大小");
  if (!value) value = node.Get("字号");
  if (value) {
    if (const std::optional<double> dp = value->AsDp())
      if (*dp > 0) return static_cast<float>(*dp);
  }
  return fallback;
}

bool NodeHidden(const core::Node& node) {
  if (const std::optional<core::Value> visible = node.Get("可见");
      visible && visible->kind == core::ValueKind::Boolean)
    return !visible->boolean;
  const std::optional<core::Value> value = node.Get("可视");
  if (!value) return false;
  if (value->kind == core::ValueKind::Boolean) return !value->boolean;
  return value->text.find("隐藏") != std::string::npos ||
         value->text.find("不可视") != std::string::npos;
}

struct CanvasSnapshot {
  core::Document doc;
  StatePtr state;  // painter records the painted canvas size here
  std::string selected_id;
  std::string drag_id;
  float drag_x = 0.0F;
  float drag_y = 0.0F;
  bool dragging = false;
  int drag_mode = 0;  // 0 none, 1 move, 2 resize
  dui::Handle drag_handle = dui::Handle::None;
  double drag_dx = 0.0;
  double drag_dy = 0.0;
  core::Rect drag_start_rect;
  std::string drop_parent_id;
  bool drop_valid = false;
  bool show_title_bar = true;
  bool show_status_bar = true;
  bool dark = false;
  Color designer_red;
  std::string app_title;
  dui::ResolvedChrome chrome;
  std::optional<long long> theme_color;
  double device_w = 0.0;
  double device_h = 0.0;
  dui::ShellKind device_kind = dui::ShellKind::Phone;
  bool show_shell = true;
  // Actual-scene preview scrub state (drawn P0).
  double preview_progress = 1.0;
  bool preview_pressed = false;
  int preview_dark_override = -1;
};

// Effective property for preview: declared value, else the
// metadata schema default, so a UI library's own defaults
// （字号/背景色/选中…) shape the preview generically.
std::optional<core::Value> EffProp(const core::Node& node,
                                   const char* name) {
  if (const std::optional<core::Value> v = node.Get(name)) return v;
  for (const core::PropSchema& prop : core::PropsFor(node.kind))
    if (prop.name == name && prop.default_value)
      return prop.default_value;
  return std::nullopt;
}

std::string EffText(const core::Node& node, const char* name) {
  const std::optional<core::Value> v = EffProp(node, name);
  return v && v->kind == core::ValueKind::Text ? v->text : "";
}

std::optional<Color> EffColor(const core::Node& node,
                              const char* name) {
  const std::optional<core::Value> v = EffProp(node, name);
  if (v && v->kind == core::ValueKind::Integer && v->integer != 0)
    return Color::Argb32(static_cast<std::uint32_t>(v->integer));
  return std::nullopt;
}

float EffFont(const core::Node& node, float fallback) {
  for (const char* name : {"字号", "字体大小"}) {
    const std::optional<core::Value> v = EffProp(node, name);
    if (v)
      if (const std::optional<double> dp = v->AsDp())
        if (*dp > 0) return static_cast<float>(*dp);
  }
  return fallback;
}

bool EffBool(const core::Node& node, const char* name) {
  const std::optional<core::Value> v = EffProp(node, name);
  return v && v->kind == core::ValueKind::Boolean && v->boolean;
}

void DrawCenteredText(PaintContext& paint, Rect rect,
                      const std::string& text, float size, Color color,
                      bool bold = false) {
  if (rect.width <= 4.0F || rect.height <= 4.0F || text.empty()) return;
  TextLayoutOptions options;
  options.align = TextAlign::Center;
  options.vertical_align = TextVerticalAlign::Center;
  options.wrap = TextWrap::NoWrap;
  paint.DrawText(rect, text, Style(size, color, bold), options);
}


// ------------------------------------------------- drawn-component mode
// P0 minimal surface (drawn-component/DESIGN.md §8): same designer,
// draw mode.  Canvas renders the neutral scene's actual evaluation
// (drawn::Evaluate); tools edit the neutral model through
// drawn::DrawnEditor and save canonical JSON.  Layout-mode preview
// of a component with preview scene data uses the same evaluator
// (DrawNode), so designer frame and draw-mode frame agree.

namespace drawn = tiehuxer::designer::drawn;

struct DrawnFit {
  float scale = 1.0F;
  float ox = 0.0F;
  float oy = 0.0F;
};

// Fit via the editor core口径 (drawn::FitPreview): padding is
// explicit -- 32dp for the draw-mode canvas, 0 for a layout node
// preview, whose rect IS the component box (P1 bbox fix §3④;
// the old unconditional 32dp shrink made a 160x72 design render
// ~37x11dp inside its node).
DrawnFit FitScene(float canvas_w, float canvas_h, double design_w,
                  double design_h, float padding = 32.0F) {
  const drawn::PreviewFit f = drawn::FitPreview(
      canvas_w, canvas_h, design_w, design_h, padding);
  return DrawnFit{static_cast<float>(f.scale),
                  static_cast<float>(f.ox),
                  static_cast<float>(f.oy)};
}

void DrawSceneCmds(PaintContext& paint, const drawn::Scene& scene,
                   const drawn::EvalOptions& options, Rect rect,
                   float padding = 0.0F,
                   const drawn::ViewTransform& view = {},
                   long long tint_argb = 0,
                   drawn::EvalCache* cache = nullptr) {
  // Evaluated commands live in preview-size space when a size
  // preview is selected, else design space.
  const double space_w =
      options.size_w > 0 ? options.size_w : scene.design_w;
  const double space_h =
      options.size_h > 0 ? options.size_h : scene.design_h;
  const drawn::PreviewFit base = drawn::FitPreview(
      rect.width, rect.height, space_w, space_h, padding);
  const drawn::PreviewFit eff = drawn::ApplyView(base, view);
  const DrawnFit fit{static_cast<float>(eff.scale),
                     static_cast<float>(eff.ox),
                     static_cast<float>(eff.oy)};
  auto map_point = [&](drawn::Point pt) {
    return Point{rect.x + fit.ox +
                     static_cast<float>(pt.x) * fit.scale,
                 rect.y + fit.oy +
                     static_cast<float>(pt.y) * fit.scale};
  };
  // P2: ClipRect/ClipEnd bracket scroll items.  The host
  // canvas has no clip API in use here, so commands fully
  // outside the clip rect are skipped and partial ones draw
  // whole (named residual; evaluation culling already drops
  // virtual items outside viewport+overscan).
  std::optional<Rect> clip;
  std::vector<drawn::DrawCmd> uncached;
  const std::vector<drawn::DrawCmd>& cmds =
      cache ? drawn::EvaluateCached(scene, options, cache)
            : (uncached = drawn::Evaluate(scene, options),
               uncached);
  for (const drawn::DrawCmd& cmd : cmds) {
    if (cmd.kind == drawn::DrawCmd::Kind::ClipRect) {
      clip = Rect{rect.x + fit.ox +
                      static_cast<float>(cmd.rect.x) * fit.scale,
                  rect.y + fit.oy +
                      static_cast<float>(cmd.rect.y) * fit.scale,
                  static_cast<float>(cmd.rect.w) * fit.scale,
                  static_cast<float>(cmd.rect.h) * fit.scale};
      continue;
    }
    if (cmd.kind == drawn::DrawCmd::Kind::ClipEnd) {
      clip.reset();
      continue;
    }
    if (clip) {
      float min_x = 1e9F, min_y = 1e9F, max_x = -1e9F,
            max_y = -1e9F;
      if (cmd.kind == drawn::DrawCmd::Kind::Text ||
          cmd.points.empty()) {
        const Point a = map_point({cmd.rect.x, cmd.rect.y});
        const Point b = map_point(
            {cmd.rect.x + cmd.rect.w, cmd.rect.y + cmd.rect.h});
        min_x = a.x; min_y = a.y; max_x = b.x; max_y = b.y;
      } else {
        for (const drawn::Point pt : cmd.points) {
          const Point mapped = map_point(pt);
          min_x = std::min(min_x, mapped.x);
          min_y = std::min(min_y, mapped.y);
          max_x = std::max(max_x, mapped.x);
          max_y = std::max(max_y, mapped.y);
        }
      }
      if (max_x < clip->x || min_x > clip->x + clip->width ||
          max_y < clip->y || min_y > clip->y + clip->height)
        continue;
    }
    Color color =
        Color::Argb32(static_cast<std::uint32_t>(cmd.argb));
    if (tint_argb != 0) {
      // Onion-skin tint: keep the command alpha, scaled down,
      // replace RGB with the tint (red = previous, green =
      // next frame).
      const std::uint32_t src =
          static_cast<std::uint32_t>(cmd.argb);
      const std::uint32_t alpha = ((src >> 24) & 0xFFU) * 90U / 255U;
      color = Color::Argb32(
          (alpha << 24) |
          (static_cast<std::uint32_t>(tint_argb) & 0x00FFFFFFU));
    }
    if (cmd.kind == drawn::DrawCmd::Kind::Text) {
      const Rect text_rect{
          rect.x + fit.ox +
              static_cast<float>(cmd.rect.x) * fit.scale,
          rect.y + fit.oy +
              static_cast<float>(cmd.rect.y) * fit.scale,
          static_cast<float>(cmd.rect.w) * fit.scale,
          static_cast<float>(cmd.rect.h) * fit.scale};
      // overflow wrap / maxLines>1 wraps; ellipsis/clip/shrink
      // were already resolved by the editor core evaluation.
      // letter_spacing has no HuxerUI text API yet (named
      // residual, P1 §3②).
      TextLayoutOptions text_options;
      // textEdit text (incl. placeholder) is left/top anchored
      // so caret/selection geometry lines up with the glyphs.
      const bool left = cmd.text_align == "left";
      text_options.align =
          left ? TextAlign::Leading : TextAlign::Center;
      text_options.vertical_align =
          left ? TextVerticalAlign::Top
               : TextVerticalAlign::Center;
      text_options.wrap =
          (cmd.overflow == "wrap" || cmd.max_lines > 1)
              ? TextWrap::Word
              : TextWrap::NoWrap;
      if (text_rect.width > 4.0F && text_rect.height > 4.0F &&
          !cmd.text.empty())
        paint.DrawText(
            text_rect, cmd.text,
            Style(static_cast<float>(cmd.font_size) * fit.scale,
                  color),
            text_options);
      continue;
    }
    // P3 rect commands: selection/caret/composition fill
    // their evaluated rect; root insets outline the inset
    // box, root resize outlines the shrunken root and shades
    // the keyboard area below it.
    if (cmd.kind == drawn::DrawCmd::Kind::SelectionRect ||
        cmd.kind == drawn::DrawCmd::Kind::CaretRect ||
        cmd.kind == drawn::DrawCmd::Kind::CompositionUnderline) {
      const Rect box{
          rect.x + fit.ox +
              static_cast<float>(cmd.rect.x) * fit.scale,
          rect.y + fit.oy +
              static_cast<float>(cmd.rect.y) * fit.scale,
          std::max(1.0F,
                   static_cast<float>(cmd.rect.w) * fit.scale),
          std::max(1.0F,
                   static_cast<float>(cmd.rect.h) * fit.scale)};
      paint.DrawRect(box, color, CornerRadii{1.0F});
      continue;
    }
    if (cmd.kind == drawn::DrawCmd::Kind::RootInsets) {
      const Rect box{
          rect.x + fit.ox +
              static_cast<float>(cmd.rect.x) * fit.scale,
          rect.y + fit.oy +
              static_cast<float>(cmd.rect.y) * fit.scale,
          std::max(1.0F,
                   static_cast<float>(space_w - cmd.rect.x -
                                      cmd.rect.w) *
                       fit.scale),
          std::max(1.0F,
                   static_cast<float>(space_h - cmd.rect.y -
                                      cmd.rect.h) *
                       fit.scale)};
      StrokeStyle stroke;
      stroke.width = 1.0F;
      stroke.dash_pattern = {4.0F, 4.0F};
      paint.DrawBorder(box, color, stroke, CornerRadii{2.0F});
      continue;
    }
    if (cmd.kind == drawn::DrawCmd::Kind::RootResize) {
      const Rect box{
          rect.x + fit.ox, rect.y + fit.oy,
          static_cast<float>(cmd.rect.w) * fit.scale,
          static_cast<float>(cmd.rect.h) * fit.scale};
      StrokeStyle stroke;
      stroke.width = 1.5F;
      paint.DrawBorder(box, color, stroke, CornerRadii{2.0F});
      const float kb =
          static_cast<float>(cmd.keyboard_height) * fit.scale;
      if (kb > 0.0F)
        paint.DrawRect(
            Rect{box.x, box.y + box.height, box.width, kb},
            Color::Argb32(0x33000000U), CornerRadii{0.0F});
      continue;
    }
    if (cmd.kind == drawn::DrawCmd::Kind::BrushStamp) {
      // Stamp sub-shape fill with exporter口径 approximations:
      // glow = same-colour scaled low-alpha copies under the
      // stamp, softness = scaled alpha feathering (main pass
      // alpha reduced), grain = deterministic grid-cell
      // knockout inside the outline (cell ~ stamp width/6,
      // skip ratio grain*0.55).  Parameters always take
      // effect; pixel form is the rendering face's, as in
      // the generated kernel.
      if (cmd.points.size() < 3) continue;
      const Point centre = map_point(cmd.brush_center);
      auto stamp_path = [&](double factor) {
        Path path;
        auto scaled = [&](drawn::Point pt) {
          const Point mapped = map_point(pt);
          return Point{
              centre.x +
                  static_cast<float>((mapped.x - centre.x) * factor),
              centre.y +
                  static_cast<float>((mapped.y - centre.y) * factor)};
        };
        path.MoveTo(scaled(cmd.points.front()));
        for (std::size_t k = 1; k < cmd.points.size(); ++k)
          path.LineTo(scaled(cmd.points[k]));
        path.Close();
        return path;
      };
      auto with_alpha = [&](double factor) {
        Color c = color;
        c.alpha = static_cast<float>(
            std::clamp(c.alpha * factor, 0.0, 1.0));
        return c;
      };
      if (cmd.brush_glow > 0.0) {
        paint.FillPath(
            stamp_path(1.0 + cmd.brush_glow * 0.9),
            with_alpha(0.16));
        paint.FillPath(
            stamp_path(1.0 + cmd.brush_glow * 0.45),
            with_alpha(0.26));
      }
      if (cmd.brush_softness > 0.0) {
        paint.FillPath(
            stamp_path(1.0 + cmd.brush_softness * 0.35),
            with_alpha(0.22));
        paint.FillPath(
            stamp_path(1.0 + cmd.brush_softness * 0.18),
            with_alpha(0.32));
      }
      const double main_alpha =
          1.0 - cmd.brush_softness * 0.35;
      if (cmd.brush_grain > 0.05) {
        std::vector<Point> poly;
        float min_x = 1e9F, min_y = 1e9F, max_x = -1e9F,
              max_y = -1e9F;
        for (const drawn::Point pt : cmd.points) {
          const Point mapped = map_point(pt);
          poly.push_back(mapped);
          min_x = std::min(min_x, mapped.x);
          min_y = std::min(min_y, mapped.y);
          max_x = std::max(max_x, mapped.x);
          max_y = std::max(max_y, mapped.y);
        }
        const float cell = std::max(
            2.0F, static_cast<float>(cmd.brush_size) *
                          fit.scale / 6.0F);
        auto inside = [&](float x, float y) {
          bool in = false;
          for (std::size_t a = 0, b = poly.size() - 1;
               a < poly.size(); b = a++)
            if ((poly[a].y > y) != (poly[b].y > y) &&
                x < (poly[b].x - poly[a].x) * (y - poly[a].y) /
                            (poly[b].y - poly[a].y) +
                        poly[a].x)
              in = !in;
          return in;
        };
        int row = 0;
        for (float y = min_y; y < max_y; y += cell, ++row) {
          int col = 0;
          for (float x = min_x; x < max_x; x += cell, ++col) {
            if (!inside(x + cell / 2, y + cell / 2)) continue;
            std::uint32_t hash =
                static_cast<std::uint32_t>(col * 374761393 +
                                           row * 668265263 +
                                           cmd.brush_index * 974711);
            hash = (hash ^ (hash >> 13)) * 1274126177u;
            const double unit =
                static_cast<double>(hash >> 8) / 16777216.0;
            if (unit < cmd.brush_grain * 0.55) continue;
            paint.DrawRect(
                Rect{x, y, cell, cell},
                with_alpha(main_alpha * (0.65 + 0.35 * unit)),
                CornerRadii{0.0F});
          }
        }
      } else {
        paint.FillPath(stamp_path(1.0), with_alpha(main_alpha));
      }
      continue;
    }
    if (cmd.points.size() < 2) continue;
    Path path;
    path.MoveTo(map_point(cmd.points.front()));
    for (std::size_t k = 1; k < cmd.points.size(); ++k)
      path.LineTo(map_point(cmd.points[k]));
    if (cmd.closed) path.Close();
    if (cmd.kind == drawn::DrawCmd::Kind::Shadow) {
      // Offset + blur shadow caster (native path shadow).
      paint.DrawPathShadow(
          path, color,
          Point{static_cast<float>(cmd.shadow_dx) * fit.scale,
                static_cast<float>(cmd.shadow_dy) * fit.scale},
          std::max(0.0F, static_cast<float>(cmd.shadow_blur) *
                             fit.scale));
    } else if (cmd.kind == drawn::DrawCmd::Kind::Gradient &&
               cmd.stops.size() >= 2) {
      // Native linear gradient over the path bounds; angle
      // 0=left->right, 90=top->bottom (contract §0).
      float min_x = 1e9F, min_y = 1e9F, max_x = -1e9F,
            max_y = -1e9F;
      for (const drawn::Point pt : cmd.points) {
        const Point mapped = map_point(pt);
        min_x = std::min(min_x, mapped.x);
        min_y = std::min(min_y, mapped.y);
        max_x = std::max(max_x, mapped.x);
        max_y = std::max(max_y, mapped.y);
      }
      std::vector<GradientStop> stops;
      for (const drawn::GradientStop& stop : cmd.stops)
        stops.push_back(GradientStop{
            static_cast<float>(stop.at),
            tint_argb != 0
                ? Color::Argb32(
                      0x5A000000U |
                      (static_cast<std::uint32_t>(tint_argb) &
                       0x00FFFFFFU))
                : Color::Argb32(
                      static_cast<std::uint32_t>(stop.argb))});
      const Rect bounds{min_x, min_y,
                        std::max(1.0F, max_x - min_x),
                        std::max(1.0F, max_y - min_y)};
      if (cmd.gradient_radial) {
        // C4 radial: centre/radius in output units, brush
        // geometry normalised to the path bounds.
        const Point centre = map_point(cmd.gradient_center);
        const float radius_px =
            static_cast<float>(cmd.gradient_radius) * fit.scale;
        RadialGradient gradient;
        gradient.center = Point{(centre.x - min_x) / bounds.width,
                                (centre.y - min_y) / bounds.height};
        gradient.radius = Size{radius_px / bounds.width,
                               radius_px / bounds.height};
        gradient.stops = std::move(stops);
        paint.FillPath(path, Brush(gradient), bounds);
      } else {
        const double rad = cmd.gradient_angle * 3.14159265358979 /
                           180.0;
        const float dx = static_cast<float>(std::cos(rad)) / 2.0F;
        const float dy = static_cast<float>(std::sin(rad)) / 2.0F;
        LinearGradient gradient;
        gradient.start = Point{0.5F - dx, 0.5F - dy};
        gradient.end = Point{0.5F + dx, 0.5F + dy};
        gradient.stops = std::move(stops);
        paint.FillPath(path, Brush(gradient), bounds);
      }
    } else if (cmd.kind == drawn::DrawCmd::Kind::Fill ||
               cmd.kind == drawn::DrawCmd::Kind::Gradient ||
               cmd.kind == drawn::DrawCmd::Kind::BackdropBlur) {
      // BackdropBlur: the editor preview fills the actual
      // shape with the resolved tint (alpha carries opacity);
      // true backdrop blur is the runtime canvas's job
      // (P2-CONTRACT), geometry here is the evaluated scene.
      paint.FillPath(path, color);
    } else {
      // C4 stroke: width/dash/cap/join from the model (join
      // was hard-coded Round before), gradient brush when
      // stops are present, align inside = clip + double
      // width (exact); align outside has no clip-out in
      // PaintContext, preview draws double-width centred
      // (named residual, export is exact).
      StrokeStyle stroke;
      stroke.width =
          std::max(0.5F, static_cast<float>(cmd.stroke_width) *
                             fit.scale);
      stroke.cap = cmd.stroke_cap == "round" ? StrokeCap::Round
                   : cmd.stroke_cap == "square"
                       ? StrokeCap::Square
                       : StrokeCap::Butt;
      stroke.join = cmd.stroke_join == "round" ? StrokeJoin::Round
                    : cmd.stroke_join == "bevel"
                        ? StrokeJoin::Bevel
                        : StrokeJoin::Miter;
      if (cmd.dash_on > 0.0 && cmd.dash_off > 0.0) {
        stroke.dash_pattern = {
            static_cast<float>(cmd.dash_on) * fit.scale,
            static_cast<float>(cmd.dash_off) * fit.scale};
        stroke.dash_offset =
            static_cast<float>(cmd.dash_offset) * fit.scale;
      }
      const bool align_inside = cmd.stroke_align == "inside";
      if (align_inside || cmd.stroke_align == "outside")
        stroke.width *= 2.0F;
      if (cmd.stops.size() >= 2) {
        float min_x = 1e9F, min_y = 1e9F, max_x = -1e9F,
              max_y = -1e9F;
        for (const drawn::Point pt : cmd.points) {
          const Point mapped = map_point(pt);
          min_x = std::min(min_x, mapped.x);
          min_y = std::min(min_y, mapped.y);
          max_x = std::max(max_x, mapped.x);
          max_y = std::max(max_y, mapped.y);
        }
        const Rect bounds{min_x, min_y,
                          std::max(1.0F, max_x - min_x),
                          std::max(1.0F, max_y - min_y)};
        std::vector<GradientStop> stops;
        for (const drawn::GradientStop& stop : cmd.stops)
          stops.push_back(GradientStop{
              static_cast<float>(stop.at),
              tint_argb != 0
                  ? Color::Argb32(
                        0x5A000000U |
                        (static_cast<std::uint32_t>(tint_argb) &
                         0x00FFFFFFU))
                  : Color::Argb32(
                        static_cast<std::uint32_t>(stop.argb))});
        if (align_inside) paint.PushPathClip(path);
        if (cmd.gradient_radial) {
          const Point centre = map_point(cmd.gradient_center);
          const float radius_px =
              static_cast<float>(cmd.gradient_radius) * fit.scale;
          RadialGradient gradient;
          gradient.center =
              Point{(centre.x - min_x) / bounds.width,
                    (centre.y - min_y) / bounds.height};
          gradient.radius = Size{radius_px / bounds.width,
                                 radius_px / bounds.height};
          gradient.stops = std::move(stops);
          paint.StrokePath(path, Brush(gradient), bounds, stroke);
        } else {
          const double rad =
              cmd.gradient_angle * 3.14159265358979 / 180.0;
          const float dx =
              static_cast<float>(std::cos(rad)) / 2.0F;
          const float dy =
              static_cast<float>(std::sin(rad)) / 2.0F;
          LinearGradient gradient;
          gradient.start = Point{0.5F - dx, 0.5F - dy};
          gradient.end = Point{0.5F + dx, 0.5F + dy};
          gradient.stops = std::move(stops);
          paint.StrokePath(path, Brush(gradient), bounds, stroke);
        }
        if (align_inside) paint.PopClip();
      } else {
        if (align_inside) paint.PushPathClip(path);
        paint.StrokePath(path, Brush(color), stroke);
        if (align_inside) paint.PopClip();
      }
    }
  }
}

void DrawNode(PaintContext& paint, const CanvasSnapshot& snap,
              const core::Node& node, Rect rect) {
  const PreviewPalette pv = PreviewFor(snap.dark, snap.theme_color);
  const bool hidden = NodeHidden(node);
  const bool layout = core::IsLayoutKind(node.kind);
  const bool known = core::IsKnownKind(node.kind);
  const std::optional<Color> background = ColorProp(node, "背景颜色");
  if (background && !hidden)
    paint.DrawRect(rect, *background, CornerRadii{2.0F});

  auto outline = [&](Color color, float width, bool dashed = false) {
    StrokeStyle stroke;
    stroke.width = width;
    if (dashed) stroke.dash_pattern = {5.0F, 4.0F};
    paint.DrawBorder(rect, color, stroke, CornerRadii{2.0F});
  };
  auto label = [&](const std::string& text, Color color) {
    if (rect.width < 24.0F || rect.height < 14.0F) return;
    TextLayoutOptions options;
    options.wrap = TextWrap::NoWrap;
    paint.DrawText(
        Rect{rect.x + 4.0F, rect.y + 2.0F, rect.width - 8.0F, 14.0F},
        text, Style(10.0F, color), options);
  };

  if (!known || node.parse_error) {
    // Placeholder (phase-2 / custom / unknown / unparseable):
    // grey dashed for known-but-unrendered, red dashed for errors
    // (research §6.1 colour split).
    outline(node.parse_error ? snap.designer_red : pv.border, 1.0F, true);
    DrawCenteredText(paint, rect,
                     node.kind + (node.parse_error ? "（无法解析）" : ""),
                     12.0F, pv.secondary);
    label(node.id, pv.secondary);
    return;
  }
  if (layout) {
    if (!background) outline(pv.divider, 1.0F);
    label(node.id + " · " + node.kind, pv.secondary);
    if (hidden) label(node.id + "（隐藏）", snap.designer_red);
    return;
  }

  if (core::IsMetadataKind(node.kind)) {
    // Preview shaped like the runtime, generically by metadata
    // group + effective properties (declared or schema default):
    // left-aligned wrapping text at its real 字号 with no box,
    // label-over-field inputs with placeholder, real switch /
    // checkbox forms, capsule buttons in the library primary.
    // (User 2026-12-24: centred small text in outline boxes did
    // not match the built app.)
    const core::PreviewSpec spec = core::PreviewForKind(node.kind);
    if (!spec.scene_json.empty()) {
      // Actual-scene preview (DESIGN §8.4): render the evaluated
      // neutral scene (path shape + text, theme tokens, pressed
      // state, animation progress), not an enumerated shape.
      static std::map<std::string, drawn::Scene> scene_cache;
      static std::map<std::string, drawn::EvalCache> eval_caches;
      auto cached = scene_cache.find(node.kind);
      if (cached == scene_cache.end()) {
        drawn::Scene parsed;
        if (!drawn::ParseSceneText(spec.scene_json, &parsed,
                                   nullptr))
          parsed.valid = false;
        cached = scene_cache.emplace(node.kind, std::move(parsed))
                     .first;
      }
      if (cached->second.valid) {
        drawn::EvalOptions options;
        options.dark = snap.preview_dark_override >= 0
                           ? snap.preview_dark_override == 1
                           : snap.dark;
        options.state =
            snap.preview_pressed || EffBool(node, "按下")
                ? "pressed"
                : "normal";
        options.progress = snap.preview_progress;
        std::string text = EffText(node, "文本");
        if (text.empty()) text = EffText(node, "内容");
        if (text.empty()) text = EffText(node, "标题");
        if (text.empty()) text = EffText(node, "标签");
        if (!text.empty()) options.text_overrides["*"] = text;
        DrawSceneCmds(paint, cached->second, options, rect, 0.0F,
                      {}, 0, &eval_caches[node.kind]);
        if (hidden) {
          StrokeStyle stroke;
          stroke.width = 1.0F;
          stroke.dash_pattern = {4.0F, 4.0F};
          paint.DrawBorder(rect, snap.designer_red, stroke,
                           CornerRadii{2.0F});
        }
        return;
      }
    }
    const std::string& group = spec.shape;
    const std::optional<Color> bg = EffColor(node, "背景色");
    // Library primary: schema 背景色 default wins; otherwise the
    // metadata-mode default is the Huxer Design primary
    // (#1763EB) the HUI default theme ships since aster
    // f1a6e52, not the basic library's blue.
    const Color primary =
        spec.tokens.primary
            ? Color::Argb32(
                  static_cast<std::uint32_t>(*spec.tokens.primary))
            : snap.theme_color ? pv.primary
                               : Color::Rgb(23, 99, 235);
    const Color on_primary =
        spec.tokens.on_primary
            ? Color::Argb32(
                  static_cast<std::uint32_t>(*spec.tokens.on_primary))
            : Color::Rgb(255, 255, 255);
    const Color ink = EffColor(node, "文字颜色")
                          .value_or(EffColor(node, "字体颜色")
                                        .value_or(pv.text));
    auto left_text = [&](Rect r, const std::string& text, float size,
                         Color color, bool wrap = true) {
      if (r.width <= 2.0F || r.height <= 2.0F || text.empty()) return;
      TextLayoutOptions options;
      options.align = TextAlign::Leading;
      options.vertical_align = TextVerticalAlign::Top;
      options.wrap = wrap ? TextWrap::Word : TextWrap::NoWrap;
      paint.DrawText(r, text, Style(size, color), options);
    };
    if (group == "按钮") {
      const Color fill = bg && bg->alpha > 0.0F ? *bg : primary;
      paint.DrawRect(
          rect, fill,
          CornerRadii{spec.tokens.corner >= 0
                          ? static_cast<float>(spec.tokens.corner)
                          : rect.height / 2.0F});
      const std::string text = EffText(node, "文本");
      DrawCenteredText(paint, rect, text.empty() ? node.id : text,
                       EffFont(node, 15.0F), on_primary);
    } else if (group == "输入") {
      const std::string label_text = EffText(node, "标签");
      float field_y = rect.y;
      if (!label_text.empty()) {
        left_text(Rect{rect.x + 4.0F, rect.y, rect.width - 8.0F,
                       22.0F},
                  label_text, 14.0F, pv.text, false);
        field_y = rect.y + 24.0F;
      }
      const Rect field{rect.x, field_y, rect.width,
                       std::max(24.0F, rect.y + rect.height - field_y)};
      if (bg && bg->alpha > 0.0F)
        paint.DrawRect(field, *bg, CornerRadii{8.0F});
      StrokeStyle stroke;
      stroke.width = 1.0F;
      paint.DrawBorder(field, pv.border, stroke, CornerRadii{8.0F});
      const std::string value = EffText(node, "文本");
      const std::string hint = EffText(node, "提示文本");
      TextLayoutOptions options;
      options.vertical_align = TextVerticalAlign::Center;
      options.wrap = TextWrap::NoWrap;
      paint.DrawText(
          Rect{field.x + 14.0F, field.y,
               std::max(0.0F, field.width - 28.0F), field.height},
          value.empty() ? hint : value,
          Style(EffFont(node, 15.0F),
                value.empty() ? pv.secondary : ink),
          options);
    } else if (group == "开关" || group == "复选") {
      const std::string text = EffText(node, "文本");
      const bool on = EffBool(node, "选中");
      const float font = EffFont(node, 15.0F);
      TextLayoutOptions options;
      options.vertical_align = TextVerticalAlign::Center;
      options.wrap = TextWrap::NoWrap;
      paint.DrawText(
          Rect{rect.x, rect.y, std::max(0.0F, rect.width - 60.0F),
               rect.height},
          text.empty() ? node.id : text, Style(font, ink), options);
      if (group == "复选") {
        const Rect box{rect.x + rect.width - 24.0F,
                       rect.y + (rect.height - 20.0F) / 2.0F, 20.0F,
                       20.0F};
        if (on) {
          paint.DrawRect(box, primary, CornerRadii{4.0F});
          DrawCenteredText(paint, box, "✓", 14.0F,
                           Color::Rgb(255, 255, 255), true);
        } else {
          StrokeStyle stroke;
          stroke.width = 1.5F;
          paint.DrawBorder(box, pv.border, stroke, CornerRadii{4.0F});
        }
      } else {
        // Switch: track + thumb, on = primary/thumb right,
        // off = grey track/thumb left (runtime form).
        const Rect track{rect.x + rect.width - 52.0F,
                         rect.y + (rect.height - 32.0F) / 2.0F, 52.0F,
                         32.0F};
        paint.DrawRect(track,
                       on ? primary
                          : (snap.dark ? Color::Rgb(73, 69, 79)
                                       : Color::Rgb(231, 224, 236)),
                       CornerRadii{16.0F});
        paint.DrawCircle(
            Point{on ? track.x + track.width - 16.0F
                     : track.x + 16.0F,
                  track.y + 16.0F},
            on ? 12.0F : 10.0F,
            on ? Color::Rgb(255, 255, 255)
               : (snap.dark ? Color::Rgb(147, 143, 153)
                            : Color::Rgb(121, 116, 126)));
      }
    } else if (group == "评分") {
      // Rating form: filled stars up to 星数 of 最大星数 (schema
      // defaults count, so a fresh node previews its real value).
      auto eff_int = [&](const char* name, int fallback) {
        const std::optional<core::Value> v = EffProp(node, name);
        if (v && v->kind == core::ValueKind::Integer)
          return static_cast<int>(v->integer);
        if (v && v->kind == core::ValueKind::Decimal)
          return static_cast<int>(v->decimal);
        return fallback;
      };
      const int total = std::clamp(eff_int("最大星数", 5), 1, 10);
      const int filled =
          std::clamp(eff_int("星数", eff_int("值", 0)), 0, total);
      std::string stars;
      for (int i = 0; i < total; ++i) stars += i < filled ? "★" : "☆";
      TextLayoutOptions options;
      options.vertical_align = TextVerticalAlign::Center;
      options.wrap = TextWrap::NoWrap;
      paint.DrawText(Rect{rect.x + 4.0F, rect.y,
                          std::max(0.0F, rect.width - 8.0F), rect.height},
                     stars, Style(EffFont(node, 20.0F), primary),
                     options);
    } else if (group == "导航") {
      if (!bg || bg->alpha == 0.0F)
        paint.DrawRect(rect, pv.surface, CornerRadii{0.0F});
      else
        paint.DrawRect(rect, *bg, CornerRadii{0.0F});
      const std::string text = EffText(node, "标题").empty()
                                   ? EffText(node, "文本")
                                   : EffText(node, "标题");
      TextLayoutOptions options;
      options.vertical_align = TextVerticalAlign::Center;
      options.wrap = TextWrap::NoWrap;
      paint.DrawText(
          Rect{rect.x + 16.0F, rect.y,
               std::max(0.0F, rect.width - 32.0F), rect.height},
          text.empty() ? node.kind : text,
          Style(EffFont(node, 17.0F), ink, true), options);
    } else if (group == "文本") {
      if (bg && bg->alpha > 0.0F)
        paint.DrawRect(rect, *bg, CornerRadii{6.0F});
      std::string text = EffText(node, "文本");
      if (text.empty()) text = EffText(node, "标题");
      if (text.empty()) text = EffText(node, "标签");
      left_text(rect, text.empty() ? node.kind : text,
                EffFont(node, 15.0F), ink);
    } else {
      if (bg && bg->alpha > 0.0F)
        paint.DrawRect(rect, *bg, CornerRadii{6.0F});
      else
        outline(pv.divider, 1.0F);
      std::string text = EffText(node, "文本");
      if (text.empty()) text = EffText(node, "标题");
      left_text(Rect{rect.x + 8.0F, rect.y + 6.0F,
                     std::max(0.0F, rect.width - 16.0F),
                     std::max(0.0F, rect.height - 12.0F)},
                text.empty() ? node.kind : text,
                EffFont(node, 14.0F), ink);
    }
    if (hidden) {
      StrokeStyle stroke;
      stroke.width = 1.0F;
      stroke.dash_pattern = {4.0F, 4.0F};
      paint.DrawBorder(rect, snap.designer_red, stroke,
                       CornerRadii{2.0F});
    }
    return;
  }
  const std::string content = TextProp(node, "内容", "");
  const Color font_color =
      ColorProp(node, "字体颜色").value_or(pv.text);
  const float font_size = FontSizeProp(node, 14.0F);
  const std::string& kind = node.kind;
  if (kind == "按钮") {
    // No theme colour: carrier default grey button, dark text
    // (built evidence); themed apps get the primary fill.
    const bool themed = snap.theme_color.has_value();
    if (!background)
      paint.DrawRect(rect,
                     themed ? pv.primary : Color::Rgb(224, 224, 224),
                     CornerRadii{4.0F});
    DrawCenteredText(paint, rect, content.empty() ? node.id : content,
                     font_size,
                     themed || background
                         ? Color::Rgb(255, 255, 255)
                         : pv.text);
  } else if (kind == "文本框") {
    TextLayoutOptions options;
    options.align = TextAlign::Leading;
    options.wrap = TextWrap::Word;
    paint.DrawText(rect, content.empty() ? node.id : content,
                   Style(font_size, font_color), options);
  } else if (kind == "编辑框") {
    // Carrier form: underline only, no box.
    {
      StrokeStyle stroke;
      stroke.width = 1.0F;
      paint.DrawLine(Point{rect.x, rect.y + rect.height - 1.0F},
                     Point{rect.x + rect.width,
                           rect.y + rect.height - 1.0F},
                     pv.border, stroke);
    }
    const std::string hint = TextProp(node, "提示文本", "");
    TextLayoutOptions options;
    options.vertical_align = TextVerticalAlign::Center;
    options.wrap = TextWrap::NoWrap;
    paint.DrawText(
        Rect{rect.x + 8.0F, rect.y, std::max(0.0F, rect.width - 16.0F),
             rect.height},
        content.empty() ? (hint.empty() ? node.id : hint) : content,
        Style(font_size, content.empty() ? pv.secondary : font_color),
        options);
  } else if (kind == "图片框" || kind == "圆形图片框") {
    if (!background) paint.DrawRect(rect, pv.divider, CornerRadii{2.0F});
    StrokeStyle stroke;
    stroke.width = 1.0F;
    paint.DrawLine(Point{rect.x, rect.y},
                   Point{rect.x + rect.width, rect.y + rect.height},
                   pv.border, stroke);
    paint.DrawLine(Point{rect.x + rect.width, rect.y},
                   Point{rect.x, rect.y + rect.height}, pv.border, stroke);
    if (kind == "圆形图片框")
      paint.DrawArc(Point{rect.x + rect.width / 2.0F,
                          rect.y + rect.height / 2.0F},
                    std::min(rect.width, rect.height) / 2.0F, 0.0F,
                    6.2831855F, pv.border, stroke);
    DrawCenteredText(paint, rect, node.id, 11.0F, pv.secondary);
  } else if (kind == "多选框" || kind == "单选框") {
    const float box = 18.0F;
    const Rect box_rect{rect.x + 4.0F,
                        rect.y + (rect.height - box) / 2.0F, box, box};
    const bool checked = EffBool(node, "选中") || EffBool(node, "勾选");
    if (kind == "多选框") {
      if (checked) {
        paint.DrawRect(box_rect, pv.primary, CornerRadii{2.0F});
        DrawCenteredText(paint, box_rect, "✓", 13.0F,
                         Color::Rgb(255, 255, 255), true);
      } else {
        StrokeStyle stroke;
        stroke.width = 2.0F;
        paint.DrawBorder(box_rect, pv.secondary, stroke,
                         CornerRadii{2.0F});
      }
    } else {
      StrokeStyle stroke;
      stroke.width = 2.0F;
      paint.DrawArc(Point{box_rect.x + box / 2.0F, box_rect.y + box / 2.0F},
                    box / 2.0F - 1.0F, 0.0F, 6.2831855F,
                    checked ? pv.primary : pv.secondary, stroke);
      if (checked)
        paint.DrawCircle(
            Point{box_rect.x + box / 2.0F, box_rect.y + box / 2.0F},
            5.0F, pv.primary);
    }
    TextLayoutOptions options;
    options.vertical_align = TextVerticalAlign::Center;
    options.wrap = TextWrap::NoWrap;
    paint.DrawText(
        Rect{rect.x + 28.0F, rect.y, std::max(0.0F, rect.width - 32.0F),
             rect.height},
        content.empty() ? node.id : content, Style(font_size, font_color),
        options);
  } else if (kind == "开关") {
    const Rect track{rect.x + rect.width - 48.0F,
                     rect.y + (rect.height - 24.0F) / 2.0F, 44.0F,
                     24.0F};
    const bool on = EffBool(node, "选中") || EffBool(node, "打开");
    paint.DrawRect(track, on ? pv.primary : pv.divider,
                   CornerRadii{12.0F});
    paint.DrawCircle(
        Point{on ? track.x + track.width - 12.0F : track.x + 12.0F,
              track.y + 12.0F},
        9.0F, Color::Rgb(255, 255, 255));
    if (!content.empty()) {
      TextLayoutOptions options;
      options.vertical_align = TextVerticalAlign::Center;
      options.wrap = TextWrap::NoWrap;
      paint.DrawText(
          Rect{rect.x + 4.0F, rect.y,
               std::max(0.0F, rect.width - 58.0F), rect.height},
          content, Style(font_size, font_color), options);
    }
  } else if (kind == "下拉列表框") {
    outline(pv.border, 1.0F);
    TextLayoutOptions options;
    options.vertical_align = TextVerticalAlign::Center;
    options.wrap = TextWrap::NoWrap;
    paint.DrawText(
        Rect{rect.x + 8.0F, rect.y, std::max(0.0F, rect.width - 32.0F),
             rect.height},
        content.empty() ? node.id : content, Style(font_size, font_color),
        options);
    DrawCenteredText(
        paint,
        Rect{rect.x + rect.width - 24.0F, rect.y, 24.0F, rect.height},
        "▾", 14.0F, pv.secondary);
  } else if (kind == "拖动条") {
    const float mid_y = rect.y + rect.height / 2.0F;
    StrokeStyle stroke;
    stroke.width = 3.0F;
    stroke.cap = StrokeCap::Round;
    paint.DrawLine(Point{rect.x + 8.0F, mid_y},
                   Point{rect.x + rect.width - 8.0F, mid_y}, pv.divider,
                   stroke);
    paint.DrawLine(Point{rect.x + 8.0F, mid_y},
                   Point{rect.x + rect.width * 0.5F, mid_y}, pv.primary,
                   stroke);
    paint.DrawCircle(Point{rect.x + rect.width * 0.5F, mid_y}, 8.0F,
                     pv.primary);
  } else if (kind == "评分条") {
    DrawCenteredText(paint, rect, "★★★★☆", 18.0F,
                     Color::Rgb(255, 193, 7));
  } else if (kind == "进度条") {
    const Rect track{rect.x + 4.0F, rect.y + (rect.height - 6.0F) / 2.0F,
                     std::max(0.0F, rect.width - 8.0F), 6.0F};
    paint.DrawRect(track, pv.divider, CornerRadii{3.0F});
    paint.DrawRect(Rect{track.x, track.y, track.width * 0.6F, track.height},
                   ColorProp(node, "进度条颜色").value_or(pv.primary),
                   CornerRadii{3.0F});
  } else if (kind == "圆形进度条") {
    StrokeStyle stroke;
    stroke.width = 4.0F;
    stroke.cap = StrokeCap::Round;
    const Point center{rect.x + rect.width / 2.0F,
                       rect.y + rect.height / 2.0F};
    const float radius = std::min(rect.width, rect.height) / 2.0F - 4.0F;
    if (radius > 4.0F) {
      paint.DrawArc(center, radius, 0.0F, 6.2831855F, pv.divider, stroke);
      paint.DrawArc(center, radius, -1.5707963F, 3.7699112F,
                    ColorProp(node, "进度条颜色").value_or(pv.primary),
                    stroke);
    }
  } else if (kind == "浏览框") {
    outline(pv.border, 1.0F);
    DrawCenteredText(paint, rect, "浏览框 · " + node.id, 12.0F,
                     pv.secondary);
  } else if (kind == "列表框") {
    outline(pv.border, 1.0F);
    const float row_h = 36.0F;
    for (float y = rect.y; y + row_h <= rect.y + rect.height;
         y += row_h) {
      TextLayoutOptions options;
      options.vertical_align = TextVerticalAlign::Center;
      options.wrap = TextWrap::NoWrap;
      paint.DrawText(
          Rect{rect.x + 12.0F, y, std::max(0.0F, rect.width - 24.0F),
               row_h},
          "示例项目", Style(13.0F, pv.text), options);
      StrokeStyle stroke;
      stroke.width = 1.0F;
      paint.DrawLine(Point{rect.x, y + row_h},
                     Point{rect.x + rect.width, y + row_h}, pv.divider,
                     stroke);
    }
    label(node.id, pv.secondary);
  } else {
    outline(pv.border, 1.0F);
    DrawCenteredText(paint, rect, content.empty() ? node.id : content,
                     font_size, font_color);
  }
  if (hidden) {
    StrokeStyle stroke;
    stroke.width = 1.0F;
    stroke.dash_pattern = {4.0F, 4.0F};
    paint.DrawBorder(rect, snap.designer_red, stroke, CornerRadii{2.0F});
  }
}

void PaintCanvas(const CanvasSnapshot& snap, PaintContext& paint,
                 Size size) {
  const PreviewPalette pv = PreviewFor(snap.dark, snap.theme_color);
  // Surround outside the simulated phone.
  paint.DrawRect(Rect{0.0F, 0.0F, size.width, size.height},
                 snap.dark ? Color::Rgb(10, 10, 12)
                           : Color::Rgb(232, 234, 237));
  const dui::ShellGeometry geo = dui::ComputeShellGeometry(
      size.width, size.height, snap.device_w, snap.device_h,
      snap.show_shell, snap.device_kind);
  const float scale = static_cast<float>(geo.scale);
  const float sx = static_cast<float>(geo.screen_x);
  const float sy = static_cast<float>(geo.screen_y);
  const float sw = static_cast<float>(geo.device_w) * scale;
  const float sh = static_cast<float>(geo.device_h) * scale;
  if (snap.state) {
    snap.state->canvas_w = size.width;
    snap.state->canvas_h = size.height;
  }

  if (snap.show_shell) {
    const float bezel = static_cast<float>(geo.bezel);
    const Rect shell{sx - bezel, sy - bezel, sw + 2.0F * bezel,
                     sh + 2.0F * bezel};
    // Soft shadow, body, side buttons, inner rim.  Shadow layers
    // (faint, user 2026-12-23) come from the core so host tests
    // pin the strength; they stay inside the 14dp canvas margin.
    const float shell_radius =
        snap.device_kind == dui::ShellKind::Tablet   ? 20.0F
        : snap.device_kind == dui::ShellKind::Fold ? 22.0F
                                                   : 34.0F;
    for (const dui::ShellShadowLayer& layer :
         dui::ShellShadowLayers(snap.dark)) {
      const float expand = static_cast<float>(layer.expand);
      paint.DrawRect(
          Rect{shell.x - expand,
               shell.y - expand + static_cast<float>(layer.drop),
               shell.width + 2.0F * expand,
               shell.height + 2.0F * expand},
          Color::Rgb(0, 0, 0, static_cast<float>(layer.alpha)),
          CornerRadii{shell_radius + expand});
    }
    paint.DrawRect(shell, Color::Rgb(28, 28, 32),
                   CornerRadii{shell_radius});
    StrokeStyle rim;
    rim.width = 1.5F;
    paint.DrawBorder(shell, Color::Rgb(90, 92, 100), rim,
                     CornerRadii{shell_radius});
    const Color button = Color::Rgb(55, 56, 62);
    if (snap.device_kind == dui::ShellKind::Phone) {
      paint.DrawRect(
          Rect{shell.x - 2.5F, shell.y + sh * 0.18F, 3.0F, 56.0F},
          button, CornerRadii{1.5F});
      paint.DrawRect(Rect{shell.x - 2.5F, shell.y + sh * 0.18F + 66.0F,
                          3.0F, 56.0F},
                     button, CornerRadii{1.5F});
      paint.DrawRect(Rect{shell.x + shell.width - 0.5F,
                          shell.y + sh * 0.22F, 3.0F, 84.0F},
                     button, CornerRadii{1.5F});
    } else if (snap.device_kind == dui::ShellKind::Tablet) {
      // Top-edge power/volume keys.
      paint.DrawRect(Rect{shell.x + shell.width * 0.78F, shell.y - 2.5F,
                          44.0F, 3.0F},
                     button, CornerRadii{1.5F});
      paint.DrawRect(Rect{shell.x + shell.width * 0.78F + 52.0F,
                          shell.y - 2.5F, 28.0F, 3.0F},
                     button, CornerRadii{1.5F});
    }
  }

  // Everything inside the screen is drawn in device dp under one
  // transform, clipped to the screen's rounded corners.
  paint.PushClip(Rect{sx, sy, sw, sh},
                 CornerRadii{snap.show_shell ? (snap.device_kind == dui::ShellKind::Tablet ? 8.0F : snap.device_kind == dui::ShellKind::Fold ? 14.0F : 24.0F) : 0.0F});
  Transform2D transform;
  transform.m11 = scale;
  transform.m22 = scale;
  transform.translate_x = sx;
  transform.translate_y = sy;
  paint.PushTransform(transform);
  const float dw = static_cast<float>(geo.device_w);
  const float dh = static_cast<float>(geo.device_h);
  // Screen background: root layout 背景颜色 when declared.
  Color screen_bg = pv.background;
  if (const core::Node* root = snap.doc.Root())
    if (const std::optional<Color> bg = ColorProp(*root, "背景颜色"))
      screen_bg = *bg;
  paint.DrawRect(Rect{0.0F, 0.0F, dw, dh}, screen_bg);
  float oy = 0.0F;
  if (snap.show_status_bar) {
    // Real status-bar colour from the window configuration
    // (explicit 状态栏颜色 / immersive / theme / system default).
    paint.DrawRect(
        Rect{0.0F, 0.0F, dw, kStatusBarH},
        Color::Argb32(static_cast<std::uint32_t>(snap.chrome.status_bg)));
    const Color ink = snap.chrome.status_dark_icons
                          ? Color::Rgb(33, 33, 33)
                          : Color::Rgb(255, 255, 255);
    TextLayoutOptions options;
    options.vertical_align = TextVerticalAlign::Center;
    options.wrap = TextWrap::NoWrap;
    paint.DrawText(Rect{14.0F, 0.0F, 80.0F, kStatusBarH}, "12:00",
                   Style(12.0F, ink, true), options);
    // Signal bars + 5G + battery, drawn (no emoji glyphs).
    float bx = dw - 86.0F;
    for (int i = 0; i < 4; ++i) {
      const float bar_h = 4.0F + 2.5F * static_cast<float>(i);
      paint.DrawRect(Rect{bx + 5.0F * static_cast<float>(i),
                          kStatusBarH / 2.0F + 6.0F - bar_h, 3.5F, bar_h},
                     ink, CornerRadii{1.0F});
    }
    if (snap.device_kind != dui::ShellKind::Tablet)
      paint.DrawText(Rect{bx + 24.0F, 0.0F, 26.0F, kStatusBarH}, "5G",
                     Style(10.0F, ink, true), options);
    const Rect battery{dw - 34.0F, kStatusBarH / 2.0F - 5.0F, 22.0F, 10.0F};
    StrokeStyle batt_stroke;
    batt_stroke.width = 1.0F;
    paint.DrawBorder(battery, snap.chrome.status_dark_icons
                                        ? Color::Rgb(33, 33, 33, 0.7F)
                                        : Color::Rgb(255, 255, 255, 0.7F),
                     batt_stroke,
                     CornerRadii{2.5F});
    paint.DrawRect(Rect{battery.x + 1.5F, battery.y + 1.5F, 14.0F, 7.0F},
                   ink, CornerRadii{1.5F});
    paint.DrawRect(Rect{battery.x + battery.width + 1.0F,
                        battery.y + 3.0F, 2.0F, 4.0F},
                   snap.chrome.status_dark_icons
                       ? Color::Rgb(33, 33, 33, 0.7F)
                       : Color::Rgb(255, 255, 255, 0.7F),
                   CornerRadii{1.0F});
    oy += kStatusBarH;
  }
  if (snap.show_title_bar) {
    paint.DrawRect(
        Rect{0.0F, oy, dw, kTitleBarH},
        Color::Argb32(static_cast<std::uint32_t>(snap.chrome.title_bg)));
    TextLayoutOptions options;
    options.vertical_align = TextVerticalAlign::Center;
    options.wrap = TextWrap::NoWrap;
    paint.DrawText(
        Rect{16.0F, oy, std::max(0.0F, dw - 32.0F), kTitleBarH},
        snap.chrome.title.empty() ? "我的应用" : snap.chrome.title,
        Style(18.0F,
              Color::Argb32(
                  static_cast<std::uint32_t>(snap.chrome.title_text)),
              true),
        options);
    oy += kTitleBarH;
  }
  // Measure into the simulated device viewport (chrome excluded)
  // so drawing and gesture hit-testing share one geometry.
  const core::MeasureResult measure =
      core::Measure(snap.doc, dw, std::max(0.0F, dh - oy));
  if (snap.doc.nodes().empty()) {
    DrawCenteredText(
        paint,
        Rect{16.0F, oy, std::max(0.0F, dw - 32.0F),
             std::max(0.0F, dh - oy)},
        "暂无布局：点左侧「编辑」添加根布局", 15.0F, pv.secondary);
  } else {
    for (const core::Node& node : snap.doc.nodes()) {
      const core::MeasuredNode* measured = measure.Find(node.id);
      if (!measured) continue;
      const Rect rect{static_cast<float>(measured->rect.x),
                      oy + static_cast<float>(measured->rect.y),
                      static_cast<float>(measured->rect.w),
                      static_cast<float>(measured->rect.h)};
      if (rect.width <= 0.0F || rect.height <= 0.0F) continue;
      DrawNode(paint, snap, node, rect);
    }
    // Drop-target container highlight while dragging.
    if (snap.dragging && !snap.drop_parent_id.empty()) {
      if (const core::MeasuredNode* target =
              measure.Find(snap.drop_parent_id)) {
        StrokeStyle stroke;
        stroke.width = 2.0F;
        stroke.dash_pattern = {6.0F, 4.0F};
        paint.DrawBorder(
            Rect{static_cast<float>(target->rect.x),
                 oy + static_cast<float>(target->rect.y),
                 static_cast<float>(target->rect.w),
                 static_cast<float>(target->rect.h)},
            snap.drop_valid ? Color::Rgb(76, 175, 80) : snap.designer_red,
            stroke, CornerRadii{2.0F});
      }
    }
    // Selection frame + 8 resize handles (designer red frame,
    // white-filled handles so they read on light and dark
    // previews alike).  Handle size is constant in canvas dp:
    // device dp here, divided by the shell scale.  Centres come
    // from the same core geometry the gesture hit-tests.
    if (const core::MeasuredNode* selected =
            measure.Find(snap.selected_id)) {
      const Rect rect{static_cast<float>(selected->rect.x),
                      oy + static_cast<float>(selected->rect.y),
                      static_cast<float>(selected->rect.w),
                      static_cast<float>(selected->rect.h)};
      StrokeStyle stroke;
      stroke.width = 2.0F / scale;
      paint.DrawBorder(rect, snap.designer_red, stroke, CornerRadii{2.0F});
      const float handle =
          std::clamp(11.0F / scale, 7.0F, 18.0F);
      core::Rect doc_rect = selected->rect;
      doc_rect.y += oy;
      for (const auto& [kind, center] : dui::HandleCenters(doc_rect)) {
        const Rect box{static_cast<float>(center.first) - handle / 2.0F,
                       static_cast<float>(center.second) - handle / 2.0F,
                       handle, handle};
        paint.DrawRect(box, Color::Rgb(255, 255, 255),
                       CornerRadii{2.0F});
        StrokeStyle edge;
        edge.width = 1.5F / scale;
        paint.DrawBorder(box, snap.designer_red, edge, CornerRadii{2.0F});
        (void)kind;
      }
    }
    // Drag preview.  Resize and 自适应/相对 move preview the
    // exact rect the write-back will produce (start rect +
    // delta through the core geometry) with a size/position
    // label; reorder/reparent drags keep the centred ghost.
    if (snap.dragging && !snap.drag_id.empty()) {
      const core::Node* dragged_node = snap.doc.FindNode(snap.drag_id);
      const core::Node* parent_node =
          dragged_node ? snap.doc.FindNode(dragged_node->parent_id)
                       : nullptr;
      const bool positional =
          parent_node && (parent_node->kind == "自适应布局" ||
                          parent_node->kind == "相对布局");
      if (snap.drag_mode == 2 || (snap.drag_mode == 1 && positional)) {
        core::Rect preview = snap.drag_start_rect;
        if (snap.drag_mode == 2) {
          preview = dui::ResizeRect(preview, snap.drag_handle,
                                    snap.drag_dx, snap.drag_dy);
        } else {
          preview.x += snap.drag_dx;
          preview.y += snap.drag_dy;
        }
        const Rect box{static_cast<float>(preview.x),
                       oy + static_cast<float>(preview.y),
                       static_cast<float>(preview.w),
                       static_cast<float>(preview.h)};
        paint.DrawRect(box, Color::Rgb(230, 70, 70, 0.18F),
                       CornerRadii{4.0F});
        StrokeStyle stroke;
        stroke.width = 1.5F / scale;
        stroke.dash_pattern = {5.0F / scale, 4.0F / scale};
        paint.DrawBorder(box, snap.designer_red, stroke,
                         CornerRadii{4.0F});
        const std::string label =
            snap.drag_mode == 2
                ? std::to_string(static_cast<long long>(
                      std::llround(preview.w))) +
                      " × " +
                      std::to_string(static_cast<long long>(
                          std::llround(preview.h)))
                : snap.drag_id + "  " +
                      std::to_string(static_cast<long long>(
                          std::llround(preview.x))) +
                      ", " +
                      std::to_string(static_cast<long long>(
                          std::llround(preview.y)));
        const float label_w = 110.0F / scale;
        const float label_h = 20.0F / scale;
        const Rect label_box{
            std::clamp(box.x, 0.0F, std::max(0.0F, dw - label_w)),
            std::max(oy, box.y - label_h - 4.0F / scale), label_w,
            label_h};
        paint.DrawRect(label_box, Color::Rgb(0, 0, 0, 0.72F),
                       CornerRadii{label_h / 2.0F});
        DrawCenteredText(paint, label_box, label, 11.0F / scale,
                         Color::Rgb(255, 255, 255), true);
      } else {
        const core::MeasuredNode* dragged = measure.Find(snap.drag_id);
        const float w =
            dragged ? static_cast<float>(dragged->rect.w) : 80.0F;
        const float h =
            dragged ? static_cast<float>(dragged->rect.h) : 40.0F;
        const Rect ghost{snap.drag_x - w / 2.0F, snap.drag_y - h / 2.0F,
                         w, h};
        paint.DrawRect(ghost, Color::Rgb(230, 70, 70, 0.25F),
                       CornerRadii{4.0F});
        StrokeStyle stroke;
        stroke.width = 1.5F / scale;
        paint.DrawBorder(ghost, snap.designer_red, stroke,
                         CornerRadii{4.0F});
        DrawCenteredText(paint, ghost, snap.drag_id, 12.0F,
                         snap.designer_red, true);
      }
    }
  }
  // Punch-hole camera + home indicator (shell simulation only).
  if (snap.show_shell) {
    if (snap.device_kind == dui::ShellKind::Tablet) {
      paint.DrawCircle(Point{dw / 2.0F, 12.0F}, 3.2F,
                       Color::Rgb(12, 12, 14));
      paint.DrawCircle(Point{dw / 2.0F, 12.0F}, 1.3F,
                       Color::Rgb(45, 55, 80));
    } else {
      paint.DrawCircle(Point{dw / 2.0F, 13.0F}, 5.5F,
                       Color::Rgb(12, 12, 14));
      paint.DrawCircle(Point{dw / 2.0F, 13.0F}, 2.2F,
                       Color::Rgb(45, 55, 80));
    }
    if (snap.device_kind == dui::ShellKind::Fold) {
      // Centre crease of the unfolded foldable.
      paint.DrawRect(Rect{dw / 2.0F - 1.0F, 0.0F, 2.0F, dh},
                     Color::Rgb(0, 0, 0, 0.10F));
      paint.DrawRect(Rect{dw / 2.0F + 1.0F, 0.0F, 1.0F, dh},
                     Color::Rgb(255, 255, 255, 0.10F));
    }
    const float home_w =
        snap.device_kind == dui::ShellKind::Tablet ? 180.0F : 116.0F;
    paint.DrawRect(Rect{dw / 2.0F - home_w / 2.0F, dh - 9.0F, home_w, 4.5F},
                   snap.dark ? Color::Rgb(220, 220, 220, 0.85F)
                             : Color::Rgb(30, 30, 30, 0.55F),
                   CornerRadii{2.25F});
  }
  paint.PopTransform();
  paint.PopClip();
}

// ---------------------------------------------------------- left drawer

void SelectNode(StatePtr state, const std::string& id) {
  state->selected_id = id;
}

void AppendTreeRows(std::vector<View>& rows, const DesignerTheme& p,
                    StatePtr state, Bump bump,
                    const std::string& parent_id, int depth) {
  for (const core::Node* node : state->doc.ChildrenOf(parent_id)) {
    const core::Node snapshot = *node;
    const bool has_children =
        !state->doc.ChildrenOf(snapshot.id).empty();
    const bool collapsed = state->collapsed_tree.count(snapshot.id) > 0;
    const bool selected = state->selected_id == snapshot.id;
    std::vector<View> cells;
    cells.push_back(
        Row{}.With(Frame{.width = static_cast<float>(depth) * 16.0F}));
    if (has_children) {
      cells.push_back(
          Row{Text(collapsed ? "▸" : "▾")
                  .Style(Style(13.0F, p.text_secondary))}
              .With(Frame{.width = 24.0F, .height = 36.0F},
                    CrossAlign(CrossAxisAlignment::Center),
                    MainAlign(MainAxisAlignment::Center),
                    Semantics{.label = collapsed ? "展开" : "收起"})
              .OnClick([state, bump, id = snapshot.id, collapsed] {
                if (collapsed) {
                  state->collapsed_tree.erase(id);
                } else {
                  state->collapsed_tree.insert(id);
                }
                bump();
              }));
    } else {
      cells.push_back(Row{}.With(Frame{.width = 24.0F}));
    }
    // Structure-tree rows: 13sp designer-red name (INVENTORY §3.7).
    cells.push_back(
        Text(snapshot.id)
            .Style(Style(13.0F, p.designer_red, selected))
            .With(Padding(EdgeInsets{0.0F, 0.0F, 0.0F, 2.0F})));
    cells.push_back(Text(snapshot.kind +
                         (snapshot.manual ? "（代码）" : ""))
                        .Style(Style(11.0F, p.muted))
                        .With(Grow(),
                              Padding(EdgeInsets{0.0F, 0.0F, 0.0F, 6.0F})));
    // Background and Semantics.selected are ALWAYS present
    // (transparent / false when unselected): a conditionally
    // added modifier leaves the selected highlight and the
    // accessibility selected state on the retained row after
    // deselection (user 2026-12-23: 选择菜单项在没有选择的
    // 时候状态没消失）.
    View row = Row(std::move(cells))
                   .With(Frame{.height = 36.0F},
                         CrossAlign(CrossAxisAlignment::Center),
                         Background{selected ? p.background
                                             : Color::Transparent()},
                         Semantics{.label = snapshot.id,
                                   .selected = selected})
                   .OnClick([state, bump, id = snapshot.id] {
                     SelectNode(state, id);
                     bump();
                   })
                   .Key("tree-" + snapshot.id);
    rows.push_back(std::move(row));
    if (has_children && !collapsed)
      AppendTreeRows(rows, p, state, bump, snapshot.id, depth + 1);
  }
}

View BuildLeftDrawer(const DesignerTheme& p, StatePtr state,
                     DesignerCallbacks callbacks, Bump bump) {
  std::vector<View> rows;
  rows.push_back(
      Row{Text("基础操作").Style(Style(16.0F, p.text, true)).With(Grow()),
          Text("✕")
              .Style(Style(16.0F, p.text_secondary))
              .With(Frame{.width = 36.0F, .height = 36.0F},
                    CrossAlign(CrossAxisAlignment::Center),
                    MainAlign(MainAxisAlignment::Center),
                    Semantics{.label = "关闭编辑抽屉"})
              .OnClick([state, bump] {
                state->left_open = false;
                bump();
              })}
          .With(Frame{.height = 45.0F},
                Padding(EdgeInsets{0.0F, 8.0F, 0.0F, 14.0F}),
                CrossAlign(CrossAxisAlignment::Center)));
  const bool has_root = state->doc.Root() != nullptr;
  if (!has_root) {
    rows.push_back(
        Text("尚无根布局：先从「布局」中添加一个根布局。")
            .Style(Style(13.0F, p.designer_red))
            .With(Padding(EdgeInsets{4.0F, 14.0F, 4.0F, 14.0F})));
  } else {
    const std::string parent =
        dui::AddParentFor(state->doc, state->selected_id);
    rows.push_back(
        Text("点选组件添加到「" + parent + "」")
            .Style(Style(12.0F, p.text_secondary))
            .With(Padding(EdgeInsets{2.0F, 14.0F, 2.0F, 14.0F})));
  }
  // Component palette grouped 布局/基础/选择/展示 (research §6.1;
  // original group names are code-filled and unverified).  Each
  // category header folds its rows shut; the folded set lives in
  // the designer state, so it survives drawer close/re-open.
  std::string current_category;
  bool category_collapsed = false;
  const std::vector<core::ComponentInfo> palette =
      state->doc.Palette();
  for (const core::ComponentInfo& info : palette) {
    if (info.category != current_category) {
      current_category = info.category;
      category_collapsed =
          state->collapsed_palette.count(current_category) > 0;
      int category_count = 0;
      for (const core::ComponentInfo& other : palette)
        if (other.category == current_category) ++category_count;
      const std::string category = current_category;
      const bool collapsed = category_collapsed;
      rows.push_back(
          Row{Text(category).Style(Style(16.0F, p.text, true)).With(Grow()),
              Text(std::to_string(category_count))
                  .Style(Style(12.0F, p.muted))
                  .With(Padding(EdgeInsets{0.0F, 6.0F, 0.0F, 0.0F})),
              Text(collapsed ? "▸" : "▾")
                  .Style(Style(15.0F, p.text_secondary))}
              .With(Frame{.height = 45.0F},
                    Padding(EdgeInsets{0.0F, 14.0F, 0.0F, 14.0F}),
                    CrossAlign(CrossAxisAlignment::Center),
                    Semantics{.label = category + "分类",
                            .expanded = !collapsed})
              .OnClick([state, bump, category, collapsed] {
                if (collapsed) {
                  state->collapsed_palette.erase(category);
                } else {
                  state->collapsed_palette.insert(category);
                }
                bump();
              })
              .Key("palette-cat-" + category));
    }
    if (category_collapsed) continue;
    const bool enabled = has_root || info.is_layout;
    View row =
        Row{Row{Text(info.kind.substr(0, 3))
                    .Style(Style(13.0F, p.on_primary, true))}
                .With(Frame{.width = 40.0F, .height = 40.0F},
                      CrossAlign(CrossAxisAlignment::Center),
                      MainAlign(MainAxisAlignment::Center),
                      Background{enabled ? p.designer_red : p.muted},
                      CornerRadius(8.0F)),
            Text(info.display_name.empty() ? info.kind
                                           : info.display_name)
                .Style(Style(15.0F, enabled ? p.text : p.muted))
                .With(Grow(),
                      Padding(EdgeInsets{0.0F, 0.0F, 0.0F, 12.0F}))}
            .With(Frame{.height = 48.0F},
                  Padding(EdgeInsets{0.0F, 14.0F, 0.0F, 14.0F}),
                  CrossAlign(CrossAxisAlignment::Center),
                  Semantics{.label = "添加" + info.kind})
            .Key("palette-" + info.kind);
    // Always attach, gated on enabled (retained-handler rule,
    // see PillButton).
    row = std::move(row).OnClick(
        [state, callbacks, bump, kind = info.kind, enabled] {
          if (!enabled) return;
          const std::string parent =
              state->doc.Root()
                  ? dui::AddParentFor(state->doc, state->selected_id)
                  : "";
          std::string error;
          const std::string id = state->doc.AddNode(kind, parent, &error);
          if (id.empty()) {
            state->SetMessage(error, true);
          } else {
            state->selected_id = id;
            state->collapsed_tree.erase(parent);
            state->SetMessage(parent.empty()
                                  ? "已添加根布局 " + id
                                  : "已添加 " + id + " 到 " + parent);
            Probe(callbacks, "designer_add " + kind + " id=" + id);
          }
          bump();
        });
    rows.push_back(std::move(row));
  }

  rows.push_back(Row{}.With(Frame{.height = 1.0F}, Background{p.divider}));
  rows.push_back(
      Text("布局结构")
          .Style(Style(16.0F, p.text, true))
          .With(Frame{.height = 45.0F},
                Padding(EdgeInsets{0.0F, 0.0F, 0.0F, 14.0F}),
                CrossAlign(CrossAxisAlignment::Center)));
  if (state->doc.nodes().empty()) {
    rows.push_back(Text("（空）")
                       .Style(Style(13.0F, p.muted))
                       .With(Padding(EdgeInsets{4.0F, 14.0F, 8.0F, 14.0F})));
  } else {
    AppendTreeRows(rows, p, state, bump, "", 0);
  }

  // Operation row: 前移/后移/复制/粘贴/删除 (original, 14sp equal).
  // Enablement comes from the core (host-tested): no selection
  // disables 前移/后移/复制/删除 outright, no highlight residue.
  const dui::SelectionOps ops = dui::OpsForSelection(
      state->doc, state->selected_id, state->clipboard.empty());
  auto op_button = [&](const std::string& label, bool enabled,
                       std::function<void()> action) {
    View cell = Row{Text(label).Style(
                        Style(14.0F, enabled ? p.text : p.muted))}
                    .With(Frame{.height = 44.0F}, Grow(),
                          CrossAlign(CrossAxisAlignment::Center),
                          MainAlign(MainAxisAlignment::Center),
                          Semantics{.label = label, .selected = false})
                    .Key("op-" + label);
    cell = std::move(cell).OnClick(
        [enabled, action = std::move(action)] {
          if (enabled) action();
        });
    return cell;
  };
  auto move_selected = [state, bump](int delta) {
    const core::Node* node = state->doc.FindNode(state->selected_id);
    if (!node) return;
    const int index = dui::SiblingIndex(state->doc, node->id) + delta;
    std::string error;
    if (!state->doc.MoveNode(node->id, node->parent_id, index, &error))
      state->SetMessage(error, true);
    bump();
  };
  rows.push_back(
      Row{op_button("前移", ops.can_move_prev,
                    [move_selected] { move_selected(-1); }),
          op_button("后移", ops.can_move_next,
                    [move_selected] { move_selected(1); }),
          op_button("复制", ops.can_copy, [state, bump] {
            state->clipboard = state->doc.CopySubtree(state->selected_id);
            state->SetMessage("已复制 " + state->selected_id);
            bump();
          }),
          op_button("粘贴", ops.can_paste,
                    [state, callbacks, bump] {
                      const std::string parent =
                          state->doc.Root()
                              ? dui::AddParentFor(state->doc,
                                                  state->selected_id)
                              : "";
                      std::string error;
                      const std::string id = state->doc.PasteClipboard(
                          state->clipboard, parent, -1, &error);
                      if (id.empty()) {
                        state->SetMessage(error, true);
                      } else {
                        state->selected_id = id;
                        state->SetMessage("已粘贴为 " + id);
                        Probe(callbacks, "designer_paste id=" + id);
                      }
                      bump();
                    }),
          op_button("删除", ops.can_delete, [state, bump] {
            state->left_open = false;
            state->dialog = "delete";
            bump();
          })}
          .With(CrossAlign(CrossAxisAlignment::Center)));
  rows.push_back(Row{}.With(Frame{.height = 1.0F}, Background{p.divider}));

  auto chrome_row = [&](const std::string& label, bool on,
                        std::function<void()> toggle) {
    return Row{Text(label).Style(Style(15.0F, p.text)).With(Grow()),
               Toggle(p, on, label, std::move(toggle))}
        .With(Frame{.height = 48.0F},
              Padding(EdgeInsets{0.0F, 14.0F, 0.0F, 14.0F}),
              CrossAlign(CrossAxisAlignment::Center));
  };
  rows.push_back(chrome_row("显示标题栏", state->show_title_bar,
                            [state, bump] {
                              state->show_title_bar =
                                  !state->show_title_bar;
                              bump();
                            }));
  rows.push_back(chrome_row("显示状态栏", state->show_status_bar,
                            [state, bump] {
                              state->show_status_bar =
                                  !state->show_status_bar;
                              bump();
                            }));
  rows.push_back(
      Text("预览为近似绘制，真机打包运行为准。")
          .Style(Style(12.0F, p.muted))
          .With(Padding(EdgeInsets{8.0F, 14.0F, 16.0F, 14.0F})));

  return Column{
      ScrollView(Column(std::move(rows))
                     .With(CrossAlign(CrossAxisAlignment::Stretch)))
          .With(Grow())}
      .With(CrossAlign(CrossAxisAlignment::Stretch), Background{p.surface});
}

// --------------------------------------------------------- right drawer

struct EditStates {
  State<TextEditingValue> search;
  State<TextEditingValue> edit;
  State<TextEditingValue> rename;
  State<TextEditingValue> dev_w;
  State<TextEditingValue> dev_h;
  State<TextEditingValue> dev_name;
};

View BuildRightDrawer(const DesignerTheme& p, StatePtr state,
                      DesignerCallbacks callbacks, Bump bump,
                      EditStates edits) {
  std::vector<View> rows;
  const core::Node* selected = state->doc.FindNode(state->selected_id);
  rows.push_back(
      Row{Text("属性配置").Style(Style(16.0F, p.text, true)),
          Text(selected ? selected->id : "")
              .Style(Style(14.0F, p.designer_red))
              .With(Grow(), Padding(EdgeInsets{0.0F, 8.0F, 0.0F, 8.0F})),
          Text("✕")
              .Style(Style(16.0F, p.text_secondary))
              .With(Frame{.width = 36.0F, .height = 36.0F},
                    CrossAlign(CrossAxisAlignment::Center),
                    MainAlign(MainAxisAlignment::Center),
                    Semantics{.label = "关闭属性抽屉"})
              .OnClick([state, bump] {
                state->right_open = false;
                bump();
              })}
          .With(Frame{.height = 45.0F},
                Padding(EdgeInsets{0.0F, 8.0F, 0.0F, 14.0F}),
                CrossAlign(CrossAxisAlignment::Center)));
  if (!selected) {
    rows.push_back(
        Text("先在画布或布局结构中选中一个组件。")
            .Style(Style(14.0F, p.text_secondary))
            .With(Padding(EdgeInsets{8.0F, 14.0F, 8.0F, 14.0F})));
    return Column{ScrollView(Column(std::move(rows))
                                 .With(CrossAlign(
                                     CrossAxisAlignment::Stretch)))
                      .With(Grow())}
        .With(CrossAlign(CrossAxisAlignment::Stretch),
              Background{p.surface});
  }
  const core::Node node = *selected;
  rows.push_back(
      Row{Text(node.id + " : " + node.kind)
              .Style(Style(15.0F, p.text, true))
              .With(Grow())}
          .With(Padding(EdgeInsets{2.0F, 14.0F, 2.0F, 14.0F})));
  rows.push_back(
      Row{PillButton(p, "改名", false,
                     [state, bump, edits] {
                       edits.rename = TextEditingValue::FromText(
                           state->selected_id);
                       state->rename_outside_refs = static_cast<int>(
                           state->doc.CountOutsideReferences(
                               state->selected_id));
                       state->edit_error.clear();
                       state->right_open = false;
                       state->dialog = "rename";
                       bump();
                     }),
          PillButton(p, "复制一份", false,
                     [state, callbacks, bump] {
                       std::string error;
                       const std::string id = state->doc.DuplicateNode(
                           state->selected_id, &error);
                       if (id.empty()) {
                         state->SetMessage(error, true);
                       } else {
                         state->selected_id = id;
                         state->SetMessage("已复制为 " + id);
                         Probe(callbacks, "designer_duplicate id=" + id);
                       }
                       bump();
                     }),
          PillButton(p, "删除", false, [state, bump] {
            state->right_open = false;
            state->dialog = "delete";
            bump();
          })}
          .With(Spacing(8.0F),
                Padding(EdgeInsets{6.0F, 14.0F, 6.0F, 14.0F})));
  if (node.manual) {
    rows.push_back(
        Text("代码中手动创建的组件，只读显示；属性请回代码修改。")
            .Style(Style(13.0F, p.muted))
            .With(Padding(EdgeInsets{4.0F, 14.0F, 4.0F, 14.0F})));
  }
  if (node.parse_error) {
    rows.push_back(
        Text("该声明无法解析，属性只读保留；请回代码检查生成区。")
            .Style(Style(13.0F, p.fail))
            .With(Padding(EdgeInsets{4.0F, 14.0F, 4.0F, 14.0F})));
  }
  rows.push_back(
      Column{TextField(edits.search)
                 .Placeholder("搜索属性")
                 .Variant(TextFieldVariant::Outlined)
                 .OnChanged([edits, bump](const TextEditingValue& value) {
                   edits.search = value;
                   bump();
                 })
                 .With(Frame{.height = 40.0F})}
          .With(Padding(EdgeInsets{6.0F, 14.0F, 6.0F, 14.0F}),
                CrossAlign(CrossAxisAlignment::Stretch)));

  const std::string query = edits.search->text;
  const core::Node* parent = state->doc.FindNode(node.parent_id);
  std::vector<core::PropSchema> schemas = core::PropsFor(node.kind);
  if (parent) {
    std::vector<core::PropSchema> parent_props =
        core::ParentPropsFor(parent->kind);
    schemas.insert(schemas.end(), parent_props.begin(), parent_props.end());
  }
  std::vector<std::string> group_order = {
      "常用", "布局", "内容", "字体", "外观", "行为", "语义", "其他"};
  for (const core::PropSchema& schema : schemas)
    if (std::find(group_order.begin(), group_order.end(),
                  schema.group) == group_order.end())
      group_order.push_back(schema.group);
  for (const std::string& group_name_str : group_order) {
    const char* group_name = group_name_str.c_str();
    std::vector<core::PropSchema> group_props;
    for (const core::PropSchema& schema : schemas)
      if (schema.group == group_name &&
          dui::PropMatchesQuery(schema.name, query))
        group_props.push_back(schema);
    if (group_props.empty()) continue;
    const bool collapsed =
        query.empty() && state->collapsed_groups.count(group_name) > 0;
    rows.push_back(
        Row{Text(std::string(collapsed ? "▸ " : "▾ ") + group_name)
                .Style(Style(16.0F, p.text, true))
                .With(Grow()),
            Text(std::to_string(group_props.size()))
                .Style(Style(12.0F, p.muted))}
            .With(Frame{.height = 42.0F},
                  Padding(EdgeInsets{0.0F, 14.0F, 0.0F, 14.0F}),
                  CrossAlign(CrossAxisAlignment::Center),
                  Semantics{.label = std::string(group_name) + "属性组",
                            .expanded = !collapsed})
            .OnClick([state, bump, group = std::string(group_name),
                      collapsed] {
              if (collapsed) {
                state->collapsed_groups.erase(group);
              } else {
                state->collapsed_groups.insert(group);
              }
              bump();
            })
            .Key(std::string("group-") + group_name));
    if (collapsed) continue;
    for (const core::PropSchema& schema : group_props) {
      const core::PropEntry* entry =
          node.Find(schema.name, schema.parent_channel);
      const bool is_set = entry != nullptr;
      // Unset shows the effective default marked （默认）, or
      // 未设置 when none is provable (user 2026-12-23); display
      // alone never writes back.
      const dui::PropDisplay display = dui::DisplayProp(
          node, schema, parent ? parent->kind : "");
      const std::optional<core::Value> default_value =
          dui::DefaultPropValue(node, schema,
                                parent ? parent->kind : "");
      const std::string display_name =
          (schema.parent_channel && !state->doc.metadata_mode()
               ? "$"
               : "") +
          schema.name;
      std::vector<View> cells;
      cells.push_back(
          Row{}.With(Frame{.width = 8.0F, .height = 8.0F},
                     Background{is_set ? p.designer_red : p.divider},
                     CornerRadius(4.0F)));
      cells.push_back(
          Text(display_name)
              .Style(Style(15.0F, p.text))
              .With(Grow(), Padding(EdgeInsets{0.0F, 4.0F, 0.0F, 8.0F})));
      if (schema.editor == core::EditorKind::Boolean) {
        const bool on = entry ? entry->value.boolean
                              : (default_value &&
                                 default_value->boolean);
        cells.push_back(
            Text(display.is_default ? "默认" : "")
                .Style(Style(11.0F, p.muted))
                .With(Frame{.width = 28.0F},
                      Padding(EdgeInsets{0.0F, 2.0F, 0.0F, 6.0F})));
        cells.push_back(Toggle(
            p, on, schema.name,
            [state, bump, schema, node_id = node.id, on] {
              std::string error;
              if (!state->doc.SetProp(node_id, schema.name,
                                      core::Value::Bool(!on),
                                      schema.parent_channel, &error))
                state->SetMessage(error, true);
              bump();
            }));
      } else {
        if (schema.editor == core::EditorKind::Color) {
          // Swatch always present (transparent when unset) so
          // the retained row's cells never shift shape.
          const long long argb =
              entry && entry->value.kind == core::ValueKind::Integer
                  ? entry->value.integer
                  : (default_value &&
                             default_value->kind ==
                                 core::ValueKind::Integer
                         ? default_value->integer
                         : 0);
          cells.push_back(Row{}.With(
              Frame{.width = 22.0F, .height = 22.0F},
              Background{Color::Argb32(
                  static_cast<std::uint32_t>(argb))},
              Border{.color = p.divider, .width = 1.0F},
              CornerRadius(4.0F)));
        }
        cells.push_back(
            Text(display.text)
                .Style(Style(13.0F, is_set ? p.text_secondary : p.muted))
                .With(Padding(EdgeInsets{0.0F, 2.0F, 0.0F, 8.0F})));
      }
      {
        // ✕ cell always present, blank + inert when unset
        // (retained-row shape must not change with set state).
        cells.push_back(
            Text(is_set ? "✕" : "")
                .Style(Style(14.0F, p.fail))
                .With(Frame{.width = 32.0F, .height = 36.0F},
                      CrossAlign(CrossAxisAlignment::Center),
                      MainAlign(MainAxisAlignment::Center),
                      Semantics{.label = "删除属性" + schema.name})
                .OnClick([state, bump, schema, node_id = node.id,
                          is_set] {
                  if (!is_set) return;
                  std::string error;
                  if (state->doc.RemoveProp(node_id, schema.name,
                                            schema.parent_channel,
                                            &error)) {
                    state->SetMessage("已删除属性 " + schema.name);
                  } else {
                    state->SetMessage(error, true);
                  }
                  bump();
                }));
      }
      View row = Row(std::move(cells))
                     .With(Frame{.height = 40.0F},
                           Padding(EdgeInsets{0.0F, 8.0F, 0.0F, 14.0F}),
                           CrossAlign(CrossAxisAlignment::Center),
                           Semantics{.label = display_name})
                     .Key("prop-" + display_name);
      {
        // Always attach, gated for Boolean rows (toggle handles
        // those); prefill from the effective default when unset
        // so editing starts from what is shown.
        row = std::move(row).OnClick(
            [state, bump, edits, schema, node_id = node.id] {
              if (schema.editor == core::EditorKind::Boolean) return;
              const core::Node* current = state->doc.FindNode(node_id);
              if (!current) return;
              const core::PropEntry* current_entry =
                  current->Find(schema.name, schema.parent_channel);
              const core::Node* parent_node =
                  state->doc.FindNode(current->parent_id);
              const std::optional<core::Value> fallback =
                  dui::DefaultPropValue(
                      *current, schema,
                      parent_node ? parent_node->kind : "");
              const core::Value* effective =
                  current_entry ? &current_entry->value
                                : (fallback ? &*fallback : nullptr);
              state->edit_node = node_id;
              state->edit_prop = schema.name;
              state->edit_parent_channel = schema.parent_channel;
              state->edit_error.clear();
              if (schema.editor == core::EditorKind::Color) {
                state->pending_color =
                    effective &&
                            effective->kind == core::ValueKind::Integer
                        ? effective->integer
                        : -16777216;
                edits.edit = TextEditingValue::FromText(
                    core::ArgbToHex(state->pending_color));
                state->dialog = "color";
              } else if (schema.editor == core::EditorKind::Enum) {
                state->dialog = "enum";
              } else if (schema.name == "宽度" || schema.name == "高度") {
                edits.edit = TextEditingValue::FromText(
                    effective
                        ? dui::FormatPropValue(schema.name, *effective)
                        : "-2");
                // Strip the （填满）/（包内容）annotation for editing.
                std::string text = edits.edit->text;
                const std::size_t paren = text.find("（");
                if (paren != std::string::npos) text = text.substr(0, paren);
                edits.edit = TextEditingValue::FromText(text);
                state->dialog = "size";
              } else {
                edits.edit = TextEditingValue::FromText(
                    effective
                        ? (effective->kind == core::ValueKind::Text
                               ? effective->text
                               : dui::FormatPropValue(schema.name,
                                                      *effective))
                        : "");
                state->dialog = "prop";
              }
              state->right_open = false;
              bump();
            });
      }
      rows.push_back(std::move(row));
    }
  }

  // Unknown / schema-less properties: preserved verbatim, read-only.
  std::vector<const core::PropEntry*> unknown;
  for (const core::PropEntry& entry : node.props) {
    const bool known =
        !entry.unknown &&
        core::FindProp(node.kind, entry.name, entry.parent_channel,
                       parent ? parent->kind : "")
            .has_value();
    if (!known) unknown.push_back(&entry);
  }
  if (!unknown.empty()) {
    rows.push_back(
        Text("未知属性（只读保留）")
            .Style(Style(16.0F, p.text, true))
            .With(Frame{.height = 42.0F},
                  Padding(EdgeInsets{0.0F, 14.0F, 0.0F, 14.0F}),
                  CrossAlign(CrossAxisAlignment::Center)));
    for (const core::PropEntry* entry : unknown) {
      rows.push_back(
          Row{Text((entry->parent_channel &&
                            !state->doc.metadata_mode()
                        ? "$"
                        : "") +
                   entry->name)
                  .Style(Style(15.0F, p.text_secondary))
                  .With(Grow()),
              Text(dui::FormatPropValue(entry->name, entry->value))
                  .Style(Style(13.0F, p.muted)),
              Text("只读")
                  .Style(Style(11.0F, p.muted))
                  .With(Padding(EdgeInsets{0.0F, 0.0F, 0.0F, 8.0F}))}
              .With(Frame{.height = 40.0F},
                    Padding(EdgeInsets{0.0F, 14.0F, 0.0F, 14.0F}),
                    CrossAlign(CrossAxisAlignment::Center))
              .Key("unknown-" + entry->name));
    }
  }

  // Events: list + 添加桩跳编辑器 (P4c).
  const std::vector<core::EventSchema> events = core::EventsFor(node.kind);
  if (!events.empty()) {
    rows.push_back(Row{}.With(Frame{.height = 1.0F}, Background{p.divider}));
    rows.push_back(
        Text("事件")
            .Style(Style(16.0F, p.text, true))
            .With(Frame{.height = 42.0F},
                  Padding(EdgeInsets{0.0F, 14.0F, 0.0F, 14.0F}),
                  CrossAlign(CrossAxisAlignment::Center)));
    const std::vector<std::string> existing =
        dui::ExistingEvents(state->doc.source(), node.id);
    for (const core::EventSchema& event : events) {
      const bool added =
          std::find(existing.begin(), existing.end(), event.name) !=
          existing.end();
      std::string detail = event.params;
      if (!event.return_type.empty())
        detail += (detail.empty() ? "" : " ") + std::string(": ") +
                  event.return_type;
      rows.push_back(
          Row{Column{Text(event.name).Style(Style(15.0F, p.text)),
                     detail.empty()
                         ? View(Row{}.With(Frame{.height = 0.0F}))
                         : View(Text(detail).Style(
                               Style(11.0F, p.muted)))}
                  .With(Grow(), Spacing(2.0F),
                        CrossAlign(CrossAxisAlignment::Stretch)),
              Text(added ? "已添加 ›" : "添加")
                  .Style(Style(13.0F, added ? p.success : p.designer_red))}
              .With(Frame{.height = 44.0F},
                    Padding(EdgeInsets{0.0F, 14.0F, 0.0F, 14.0F}),
                    CrossAlign(CrossAxisAlignment::Center),
                    Semantics{.label = "事件" + event.name})
              .OnClick([state, callbacks, bump, name = event.name] {
                AddEvent(state, callbacks, name);
                bump();
              })
              .Key("event-" + event.name));
    }
  }
  rows.push_back(Row{}.With(Frame{.height = 16.0F}));

  return Column{ScrollView(Column(std::move(rows))
                               .With(CrossAlign(
                                   CrossAxisAlignment::Stretch)))
                    .With(Grow())}
      .With(CrossAlign(CrossAxisAlignment::Stretch), Background{p.surface});
}

// -------------------------------------------------------------- dialogs

long long ArgbOf(Color color) {
  auto channel = [](float v) {
    return static_cast<long long>(
        std::clamp(v, 0.0F, 1.0F) * 255.0F + 0.5F);
  };
  const std::uint32_t argb =
      (static_cast<std::uint32_t>(channel(color.alpha)) << 24) |
      (static_cast<std::uint32_t>(channel(color.red)) << 16) |
      (static_cast<std::uint32_t>(channel(color.green)) << 8) |
      static_cast<std::uint32_t>(channel(color.blue));
  return static_cast<long long>(static_cast<std::int32_t>(argb));
}

View PrimarySheetButton(const DesignerTheme& p, const std::string& label,
                        std::function<void()> on_click) {
  return Column{Row{Text(label).Style(Style(16.0F, p.on_primary))}
                    .With(Frame{.height = 50.0F},
                          CrossAlign(CrossAxisAlignment::Center),
                          MainAlign(MainAxisAlignment::Center),
                          Background{p.primary}, CornerRadius(25.0F),
                          Semantics{.label = label})
                    .OnClick(std::move(on_click))}
      .With(Padding(EdgeInsets{0.0F, 15.0F, 0.0F, 15.0F}),
            CrossAlign(CrossAxisAlignment::Stretch));
}

std::optional<View> BuildDialog(const DesignerTheme& p, StatePtr state,
                                DesignerCallbacks callbacks, Bump bump,
                                EditStates edits) {
  const std::string dialog = state->dialog;
  if (dialog.empty()) return std::nullopt;
  auto close = [state, bump] {
    state->dialog.clear();
    state->edit_error.clear();
    bump();
  };

  if (dialog == "device") {
    // Anchored dropdown under the device bar (user 2026-12-23):
    // [shell icon 12x12][name 12sp left][size 12sp right] rows,
    // presets + user-added devices, add-custom form at the foot.
    // No dimmed backdrop; tap outside closes.
    auto apply = [state, callbacks, bump](const dui::DevicePreset& d) {
      state->device_w = d.width;
      state->device_h = d.height;
      state->device_name = d.name;
      state->device_kind = d.kind;
      state->dialog.clear();
      state->device_add_open = false;
      state->edit_error.clear();
      const auto eff = EffectiveDevice(*state);
      state->SetMessage("预览尺寸：" + d.name + " " +
                        dui::DeviceSizeLabel(eff.first, eff.second));
      Probe(callbacks, "designer_device " + d.name + " " +
                           dui::DeviceSizeLabel(eff.first, eff.second) +
                           " kind=" + dui::ShellKindName(d.kind));
      bump();
    };
    std::vector<View> rows;
    auto device_row = [&](const dui::DevicePreset& d) {
      const bool current = state->device_name == d.name &&
                           state->device_w == d.width &&
                           state->device_h == d.height;
      const std::string size_label =
          d.width > 0.0
              ? dui::DeviceSizeLabel(d)
              : dui::DeviceSizeLabel(
                    state->benji_w > 0.0 ? state->benji_w
                    : p.window_w > 0.0   ? p.window_w
                                         : 411.4,
                    state->benji_h > 0.0 ? state->benji_h
                    : p.window_h > 0.0   ? p.window_h
                                         : 910.0);
      std::vector<View> cells;
      cells.push_back(DeviceIcon(
          d.kind, current ? p.designer_red : p.text_secondary));
      cells.push_back(Text(d.name)
                          .Style(Style(12.0F, current ? p.designer_red
                                                      : p.text,
                                       current))
                          .LineLimit(1)
                          .With(Grow()));
      cells.push_back(Text(size_label)
                          .Style(Style(12.0F, p.muted))
                          .LineLimit(1));
      cells.push_back(Text(current ? "✓" : "")
                          .Style(Style(12.0F, p.designer_red))
                          .With(Frame{.width = 16.0F}));
      if (d.custom) {
        cells.push_back(
            Text("删除")
                .Style(Style(12.0F, p.fail))
                .With(Padding(EdgeInsets{4.0F, 4.0F, 4.0F, 8.0F}),
                      Semantics{.label = "删除设备" + d.name})
                .OnClick([state, callbacks, bump, name = d.name] {
                  auto& list = state->custom_devices;
                  list.erase(std::remove_if(list.begin(), list.end(),
                                            [&](const dui::DevicePreset& x) {
                                              return x.name == name;
                                            }),
                             list.end());
                  if (state->device_name == name) {
                    state->device_name = "自定义";
                  }
                  if (callbacks.on_custom_devices)
                    callbacks.on_custom_devices(
                        dui::SerializeCustomDevices(list));
                  Probe(callbacks, "designer_device_delete " + name);
                  bump();
                })
                .Key("dev-del-" + d.name));
      }
      return Row(std::move(cells))
          .With(Frame{.height = 36.0F},
                Padding(EdgeInsets{0.0F, 12.0F, 0.0F, 12.0F}),
                Spacing(8.0F), CrossAlign(CrossAxisAlignment::Center),
                Background{current ? p.background : p.surface},
                Semantics{.label = "设备" + d.name + " " + size_label,
                          .selected = current})
          .OnClick([apply, d] { apply(d); })
          .Key("dev-" + d.name);
    };
    for (const dui::DevicePreset& preset : dui::DevicePresets())
      rows.push_back(device_row(preset));
    for (const dui::DevicePreset& custom : state->custom_devices)
      rows.push_back(device_row(custom));
    rows.push_back(
        Row{}.With(Frame{.height = 1.0F}, Background{p.divider}));
    if (!state->device_add_open) {
      rows.push_back(
          Row{Text("＋").Style(Style(12.0F, p.designer_red)),
              Text("添加自定义尺寸").Style(Style(12.0F, p.text))
                  .With(Grow())}
              .With(Frame{.height = 36.0F},
                    Padding(EdgeInsets{0.0F, 12.0F, 0.0F, 12.0F}),
                    Spacing(8.0F),
                    CrossAlign(CrossAxisAlignment::Center),
                    Semantics{.label = "添加自定义尺寸"})
              .OnClick([state, bump, edits] {
                edits.dev_name = TextEditingValue::FromText("");
                edits.dev_w = TextEditingValue::FromText("");
                edits.dev_h = TextEditingValue::FromText("");
                state->device_add_kind = dui::ShellKind::Phone;
                state->edit_error.clear();
                state->device_add_open = true;
                bump();
              })
              .Key("dev-add"));
    } else {
      auto field = [&](State<TextEditingValue> value,
                       const std::string& placeholder,
                       const std::string& label) {
        return Column{TextField(value)
                          .Placeholder(placeholder)
                          .Variant(TextFieldVariant::Outlined)
                          .OnChanged([value](const TextEditingValue& v) {
                            value = v;
                          })
                          .With(Frame{.height = 40.0F},
                                Semantics{.label = label})}
            .With(Grow(), CrossAlign(CrossAxisAlignment::Stretch));
      };
      rows.push_back(
          Row{field(edits.dev_name, "名称，如 我的平板", "设备名称")}
              .With(Padding(EdgeInsets{8.0F, 12.0F, 4.0F, 12.0F}),
                    CrossAlign(CrossAxisAlignment::Stretch)));
      rows.push_back(
          Row{field(edits.dev_w, "宽 dp", "设备宽"),
              Text("×").Style(Style(12.0F, p.text_secondary)),
              field(edits.dev_h, "高 dp", "设备高")}
              .With(Padding(EdgeInsets{4.0F, 12.0F, 4.0F, 12.0F}),
                    Spacing(8.0F),
                    CrossAlign(CrossAxisAlignment::Center)));
      std::vector<View> kind_cells;
      for (dui::ShellKind kind :
           {dui::ShellKind::Phone, dui::ShellKind::Tablet,
            dui::ShellKind::Fold}) {
        const bool on = state->device_add_kind == kind;
        kind_cells.push_back(
            Row{DeviceIcon(kind, on ? p.on_primary : p.text_secondary),
                Text(dui::ShellKindName(kind))
                    .Style(Style(12.0F, on ? p.on_primary : p.text))}
                .With(Frame{.height = 28.0F},
                      Padding(EdgeInsets{0.0F, 10.0F, 0.0F, 10.0F}),
                      Spacing(6.0F),
                      CrossAlign(CrossAxisAlignment::Center),
                      Background{on ? p.primary : p.background},
                      CornerRadius(14.0F),
                      Semantics{.label =
                                    std::string("壳型") +
                                    dui::ShellKindName(kind)})
                .OnClick([state, bump, kind] {
                  state->device_add_kind = kind;
                  bump();
                })
                .Key(std::string("dev-kind-") +
                     dui::ShellKindName(kind)));
      }
      rows.push_back(Row(std::move(kind_cells))
                         .With(Padding(
                                   EdgeInsets{4.0F, 12.0F, 4.0F, 12.0F}),
                               Spacing(8.0F),
                               CrossAlign(CrossAxisAlignment::Center)));
      if (!state->edit_error.empty()) {
        rows.push_back(Text(state->edit_error)
                           .Style(Style(12.0F, p.fail))
                           .With(Padding(
                               EdgeInsets{2.0F, 12.0F, 2.0F, 12.0F})));
      }
      rows.push_back(
          Row{Text("添加并应用")
                  .Style(Style(12.0F, p.on_primary, true))}
              .With(Frame{.height = 36.0F},
                    Padding(EdgeInsets{0.0F, 12.0F, 8.0F, 12.0F}),
                    CrossAlign(CrossAxisAlignment::Center),
                    MainAlign(MainAxisAlignment::Center),
                    Background{p.primary}, CornerRadius(18.0F),
                    Semantics{.label = "添加并应用"})
              .OnClick([state, callbacks, bump, edits, apply] {
                const std::optional<double> w =
                    dui::ParseDeviceDimension(edits.dev_w->text);
                const std::optional<double> h =
                    dui::ParseDeviceDimension(edits.dev_h->text);
                const std::string error = dui::CustomDeviceError(
                    state->custom_devices, edits.dev_name->text,
                    w.value_or(0.0), h.value_or(0.0));
                if (!error.empty()) {
                  state->edit_error = error;
                  bump();
                  return;
                }
                dui::DevicePreset d{edits.dev_name->text, *w, *h,
                                    state->device_add_kind, true};
                // Trim name like the core validator.
                const std::size_t b =
                    d.name.find_first_not_of(" \t\r\n");
                const std::size_t e =
                    d.name.find_last_not_of(" \t\r\n");
                d.name = d.name.substr(b, e - b + 1);
                state->custom_devices.push_back(d);
                if (callbacks.on_custom_devices)
                  callbacks.on_custom_devices(
                      dui::SerializeCustomDevices(
                          state->custom_devices));
                Probe(callbacks, "designer_device_add " + d.name);
                apply(d);
              })
              .Key("dev-add-apply"));
    }
    const float card_w =
        std::min(320.0F, (p.window_w > 0.0F ? p.window_w : 411.4F) -
                             24.0F);
    View card = Column{ScrollView(
                           Column(std::move(rows))
                               .With(CrossAlign(
                                   CrossAxisAlignment::Stretch)))
                           .With(Frame{.height = state->device_add_open
                                                     ? 430.0F
                                                     : 330.0F})}
                    .With(Frame{.width = card_w},
                          CrossAlign(CrossAxisAlignment::Stretch),
                          Background{p.surface}, CornerRadius(12.0F),
                          Border{.color = p.divider, .width = 1.0F},
                          Shadow{.color = Color::Rgb(0, 0, 0, 0.25F),
                                 .offset = {0.0F, 2.0F},
                                 .blur_radius = 12.0F},
                          Semantics{.label = "设备尺寸列表"})
                    .OnClick([] {});
    return Stack{
        Row{}.With(Background{Color::Transparent()},
                   Semantics{.label = "关闭尺寸列表"})
            .OnClick(close),
        Column{Row{}.With(Frame{.height = kTopBarH + kDeviceBarH + 4.0F}),
               Row{std::move(card)}
                   .With(Padding(EdgeInsets{0.0F, 0.0F, 0.0F, 12.0F})),
               Spacer()}
            .With(CrossAlign(CrossAxisAlignment::Stretch),
                  Background{Color::Transparent()}),
    }
        .With(Align(HorizontalAlignment::Stretch,
                    VerticalAlignment::Stretch));
  }

  if (dialog == "notice") {
    auto seen = [state, callbacks, bump] {
      state->dialog.clear();
      if (callbacks.on_notice_seen) callbacks.on_notice_seen();
      Probe(callbacks, "designer_notice seen");
      bump();
    };
    std::vector<View> rows;
    const std::vector<std::string>& lines = dui::DesignerNoticeLines();
    for (std::size_t i = 0; i < lines.size(); ++i) {
      rows.push_back(
          Text(std::to_string(i + 1) + ". " + lines[i])
              .Style(Style(14.0F, p.text))
              .With(Padding(EdgeInsets{4.0F, 20.0F, 4.0F, 20.0F})));
    }
    rows.push_back(Row{}.With(Frame{.height = 10.0F}));
    rows.push_back(PrimarySheetButton(p, "知道了", seen));
    rows.push_back(Row{}.With(Frame{.height = 10.0F}));
    return SheetOverlay(p, "布局设计须知", std::move(rows), false, seen);
  }

  if (dialog == "conflict") {
    std::vector<View> rows;
    rows.push_back(
        Text("文件已被外部修改（编辑器或其他程序）。覆盖保存将以设计器"
             "当前布局为准；重新载入将丢弃设计器中未保存的改动。")
            .Style(Style(14.0F, p.text))
            .With(Padding(EdgeInsets{6.0F, 20.0F, 6.0F, 20.0F})));
    rows.push_back(SheetTextRow(p, "覆盖保存", p.fail,
                                [state, callbacks, bump] {
                                  SaveDesigner(state, callbacks, true);
                                  bump();
                                }));
    rows.push_back(SheetTextRow(p, "重新载入（丢弃改动）", p.text,
                                [state, callbacks, bump] {
                                  ReloadDesigner(state, callbacks);
                                  bump();
                                }));
    return SheetOverlay(p, "文件冲突", std::move(rows), true, close);
  }

  if (dialog == "exit") {
    std::vector<View> rows;
    rows.push_back(
        Text("布局有未保存的改动。")
            .Style(Style(14.0F, p.text))
            .With(Padding(EdgeInsets{6.0F, 20.0F, 6.0F, 20.0F})));
    rows.push_back(SheetTextRow(p, "保存并退出", p.text,
                                [state, callbacks, bump] {
                                  if (SaveDesigner(state, callbacks,
                                                   false) ==
                                      SaveOutcome::Saved) {
                                    if (callbacks.on_back)
                                      callbacks.on_back();
                                  }
                                  bump();
                                }));
    rows.push_back(SheetTextRow(p, "不保存退出", p.fail,
                                [state, callbacks, bump] {
                                  state->dialog.clear();
                                  Probe(callbacks, "designer_exit discard");
                                  if (callbacks.on_back) callbacks.on_back();
                                  bump();
                                }));
    return SheetOverlay(p, "退出设计器", std::move(rows), true, close);
  }

  if (dialog == "delete") {
    const core::Node* node = state->doc.FindNode(state->selected_id);
    if (!node) return std::nullopt;
    const std::size_t subtree =
        state->doc.CopySubtree(node->id).nodes.size();
    std::vector<View> rows;
    rows.push_back(
        Text("删除「" + node->id + "」" +
             (subtree > 1
                  ? "及其 " + std::to_string(subtree - 1) + " 个子组件"
                  : "") +
             "？可通过撤销恢复。")
            .Style(Style(14.0F, p.text))
            .With(Padding(EdgeInsets{6.0F, 20.0F, 6.0F, 20.0F})));
    rows.push_back(SheetTextRow(
        p, "删除", p.fail, [state, callbacks, bump, id = node->id] {
          std::string error;
          if (state->doc.RemoveNode(id, &error)) {
            state->selected_id.clear();
            state->SetMessage("已删除 " + id);
            Probe(callbacks, "designer_delete id=" + id);
          } else {
            state->SetMessage(error, true);
          }
          state->dialog.clear();
          bump();
        }));
    return SheetOverlay(p, "删除组件", std::move(rows), true, close);
  }

  if (dialog == "rename") {
    std::vector<View> rows;
    rows.push_back(
        Column{TextField(edits.rename)
                   .Placeholder("变量名")
                   .Variant(TextFieldVariant::Outlined)
                   .OnChanged([edits](const TextEditingValue& value) {
                     edits.rename = value;
                   })
                   .With(Frame{.height = 44.0F})}
            .With(Padding(EdgeInsets{6.0F, 15.0F, 6.0F, 15.0F}),
                  CrossAlign(CrossAxisAlignment::Stretch)));
    if (state->rename_outside_refs > 0) {
      rows.push_back(
          Text("生成区外有 " +
               std::to_string(state->rename_outside_refs) +
               " 处引用：事件头将随保存同步改名，代码中的引用请用"
               "编辑器「重命名」或手动修改。")
              .Style(Style(13.0F, p.designer_red))
              .With(Padding(EdgeInsets{4.0F, 20.0F, 4.0F, 20.0F})));
    }
    if (!state->edit_error.empty()) {
      rows.push_back(Text(state->edit_error)
                         .Style(Style(13.0F, p.fail))
                         .With(Padding(
                             EdgeInsets{4.0F, 20.0F, 4.0F, 20.0F})));
    }
    rows.push_back(Row{}.With(Frame{.height = 6.0F}));
    rows.push_back(PrimarySheetButton(
        p, "确定", [state, callbacks, bump, edits] {
          const std::string old_name = state->selected_id;
          const std::string new_name = edits.rename->text;
          std::string error;
          if (!state->doc.RenameNode(old_name, new_name, &error)) {
            state->edit_error = error;
            bump();
            return;
          }
          if (new_name != old_name) {
            state->pending_renames.push_back({old_name, new_name});
            state->selected_id = new_name;
            state->SetMessage("已改名为 " + new_name +
                              "（保存后同步事件头）");
            Probe(callbacks,
                  "designer_rename " + old_name + "->" + new_name);
          }
          state->dialog.clear();
          bump();
        }));
    rows.push_back(Row{}.With(Frame{.height = 10.0F}));
    return SheetOverlay(p, "改名", std::move(rows), true, close);
  }

  // Property editors share the edit target in state.
  const core::Node* node = state->doc.FindNode(state->edit_node);
  if (!node) return std::nullopt;
  const std::string parent_kind =
      state->doc.FindNode(node->parent_id)
          ? state->doc.FindNode(node->parent_id)->kind
          : "";
  const std::optional<core::PropSchema> schema = core::FindProp(
      node->kind, state->edit_prop, state->edit_parent_channel,
      parent_kind);
  if (!schema) return std::nullopt;
  const core::PropEntry* entry =
      node->Find(schema->name, schema->parent_channel);
  const std::optional<core::Value> default_value =
      dui::DefaultPropValue(*node, *schema, parent_kind);
  const std::string title =
      (schema->parent_channel ? "$" : "") + schema->name;
  // Subtitle when unset: what the panel showed as default, and
  // that confirming it unchanged writes nothing (user
  // 2026-12-23: 改动才写回）.
  auto default_note = [&]() -> std::optional<View> {
    if (entry || !default_value) return std::nullopt;
    return Text("未设置，当前默认 " +
                dui::DisplayProp(*node, *schema, parent_kind).text +
                "；改动后才写回")
        .Style(Style(12.0F, p.muted))
        .With(Padding(EdgeInsets{0.0F, 20.0F, 4.0F, 20.0F}));
  };
  auto apply_value = [state, bump, schema,
                      is_set = entry != nullptr, default_value](
                         const core::Value& value) {
    if (!is_set && default_value && value == *default_value) {
      state->dialog.clear();
      state->edit_error.clear();
      state->SetMessage(schema->name + " 与默认值相同，未写回");
      bump();
      return;
    }
    std::string error;
    if (state->doc.SetProp(state->edit_node, schema->name, value,
                           schema->parent_channel, &error)) {
      state->dialog.clear();
      state->edit_error.clear();
    } else {
      state->edit_error = error;
    }
    bump();
  };
  auto apply_text = [state, bump, schema, edits, apply_value] {
    const dui::PropInputResult parsed =
        dui::ParsePropInput(*schema, edits.edit->text);
    if (!parsed.ok) {
      state->edit_error = parsed.error;
      bump();
      return;
    }
    apply_value(parsed.value);
  };
  auto error_row = [&]() -> std::optional<View> {
    if (state->edit_error.empty()) return std::nullopt;
    return Text(state->edit_error)
        .Style(Style(13.0F, p.fail))
        .With(Padding(EdgeInsets{4.0F, 20.0F, 4.0F, 20.0F}));
  };
  auto delete_row = [&]() -> std::optional<View> {
    if (!entry) return std::nullopt;
    return SheetTextRow(p, "删除属性", p.fail, [state, bump, schema] {
      std::string error;
      if (state->doc.RemoveProp(state->edit_node, schema->name,
                                schema->parent_channel, &error)) {
        state->SetMessage("已删除属性 " + schema->name);
        state->dialog.clear();
      } else {
        state->edit_error = error;
      }
      bump();
    });
  };

  if (dialog == "enum") {
    std::vector<View> option_rows;
    for (std::size_t oi = 0; oi < schema->enum_options.size();
         ++oi) {
      const std::string& option = schema->enum_options[oi];
      const std::string option_label =
          oi < schema->enum_labels.size() &&
                  !schema->enum_labels[oi].empty()
              ? schema->enum_labels[oi] + "（" + option + "）"
              : option;
      auto value_matches = [&option](const core::Value& v) {
        if (v.text == option) return true;
        return v.kind == core::ValueKind::Integer &&
               std::to_string(v.integer) == option;
      };
      const bool current =
          (entry && value_matches(entry->value)) ||
          (!entry && default_value && value_matches(*default_value));
      option_rows.push_back(
          Row{Text(option_label).Style(Style(15.0F, p.text)).With(Grow()),
              Text(current ? "✓" : "")
                  .Style(Style(15.0F, p.designer_red, true))}
              .With(Frame{.height = 44.0F},
                    Padding(EdgeInsets{0.0F, 20.0F, 0.0F, 20.0F}),
                    CrossAlign(CrossAxisAlignment::Center),
                    Semantics{.label = option, .selected = current})
              .OnClick([apply_value, option] {
                long long numeric = 0;
                char* end = nullptr;
                numeric = std::strtoll(option.c_str(), &end, 10);
                apply_value(end && *end == '\0' && end != option.c_str()
                                ? core::Value::Int(numeric)
                                : core::Value::EnumOf(option));
              })
              .Key("enum-" + option));
    }
    std::vector<View> rows;
    if (auto note = default_note()) rows.push_back(std::move(*note));
    rows.push_back(
        ScrollView(Column(std::move(option_rows))
                       .With(CrossAlign(CrossAxisAlignment::Stretch)))
            .With(Frame{.height = std::min(
                      360.0F,
                      static_cast<float>(schema->enum_options.size()) *
                          44.0F)}));
    if (auto row = delete_row()) rows.push_back(std::move(*row));
    return SheetOverlay(p, title, std::move(rows), true, close);
  }

  if (dialog == "color") {
    std::vector<View> rows;
    if (auto note = default_note()) rows.push_back(std::move(*note));
    rows.push_back(
        Column{colorpicker::ColorPicker(Color::Argb32(
                   static_cast<std::uint32_t>(state->pending_color)))
                   .Layout(colorpicker::ColorPickerLayout::Compact)
                   .ShowAlpha(true)
                   .OnChanged([state, bump, edits](Color color) {
                     state->pending_color = ArgbOf(color);
                     edits.edit = TextEditingValue::FromText(
                         core::ArgbToHex(state->pending_color));
                     bump();
                   })}
            .With(Padding(EdgeInsets{6.0F, 15.0F, 6.0F, 15.0F}),
                  CrossAlign(CrossAxisAlignment::Stretch)));
    rows.push_back(
        Row{Column{TextField(edits.edit)
                       .Placeholder("#AARRGGBB")
                       .Variant(TextFieldVariant::Outlined)
                       .OnChanged([state, edits, bump](
                                      const TextEditingValue& value) {
                         edits.edit = value;
                         if (const std::optional<long long> argb =
                                 core::HexToArgb(value.text)) {
                           state->pending_color = *argb;
                           bump();
                         }
                       })
                       .With(Frame{.height = 44.0F})}
                .With(Grow(), CrossAlign(CrossAxisAlignment::Stretch)),
            Row{}.With(
                Frame{.width = 56.0F, .height = 44.0F},
                Background{Color::Argb32(
                    static_cast<std::uint32_t>(state->pending_color))},
                Border{.color = p.divider, .width = 1.0F},
                CornerRadius(6.0F))}
            .With(Spacing(10.0F),
                  Padding(EdgeInsets{4.0F, 15.0F, 4.0F, 15.0F}),
                  CrossAlign(CrossAxisAlignment::Center)));
    if (auto row = error_row()) rows.push_back(std::move(*row));
    rows.push_back(Row{}.With(Frame{.height = 6.0F}));
    rows.push_back(PrimarySheetButton(p, "确定", [state, apply_value] {
      apply_value(core::Value::Int(state->pending_color));
    }));
    if (auto row = delete_row()) rows.push_back(std::move(*row));
    rows.push_back(Row{}.With(Frame{.height = 10.0F}));
    return SheetOverlay(p, title, std::move(rows), true, close);
  }

  if (dialog == "size") {
    double numeric = 0.0;
    {
      char* end = nullptr;
      const double parsed =
          std::strtod(edits.edit->text.c_str(), &end);
      if (end != edits.edit->text.c_str()) numeric = parsed;
    }
    const float slider_value =
        static_cast<float>(std::clamp(numeric, 0.0, 480.0));
    std::vector<View> rows;
    if (auto note = default_note()) rows.push_back(std::move(*note));
    rows.push_back(
        Column{TextField(edits.edit)
                   .Placeholder("-1 填满 / -2 包内容 / dp 数值 / 50%")
                   .Variant(TextFieldVariant::Outlined)
                   .OnChanged([edits, bump](const TextEditingValue& value) {
                     edits.edit = value;
                     bump();
                   })
                   .With(Frame{.height = 44.0F})}
            .With(Padding(EdgeInsets{6.0F, 15.0F, 6.0F, 15.0F}),
                  CrossAlign(CrossAxisAlignment::Stretch)));
    rows.push_back(
        Column{Slider(slider_value)
                   .Range(0.0F, 480.0F)
                   .Step(1.0F)
                   .OnChanged([edits, bump](float value) {
                     edits.edit = TextEditingValue::FromText(
                         std::to_string(static_cast<int>(value + 0.5F)));
                     bump();
                   })}
            .With(Padding(EdgeInsets{6.0F, 15.0F, 6.0F, 15.0F}),
                  CrossAlign(CrossAxisAlignment::Stretch)));
    rows.push_back(
        Row{PillButton(p, "填满（-1）", false, [edits, bump] {
              edits.edit = TextEditingValue::FromText("-1");
              bump();
            }),
            PillButton(p, "包内容（-2）", false, [edits, bump] {
              edits.edit = TextEditingValue::FromText("-2");
              bump();
            })}
            .With(Spacing(10.0F),
                  Padding(EdgeInsets{4.0F, 15.0F, 4.0F, 15.0F})));
    if (auto row = error_row()) rows.push_back(std::move(*row));
    rows.push_back(Row{}.With(Frame{.height = 6.0F}));
    rows.push_back(PrimarySheetButton(p, "确定", apply_text));
    if (auto row = delete_row()) rows.push_back(std::move(*row));
    rows.push_back(Row{}.With(Frame{.height = 10.0F}));
    return SheetOverlay(p, title, std::move(rows), true, close);
  }

  // Generic property editor （文本/数值/资源引用）.
  std::vector<View> rows;
  const char* placeholder =
      schema->editor == core::EditorKind::Text
          ? "文本内容"
          : schema->editor == core::EditorKind::Resource
                ? "资源引用（如 R.图片.图标）"
                : "数值";
  rows.push_back(
      Column{TextField(edits.edit)
                 .Placeholder(placeholder)
                 .Variant(TextFieldVariant::Outlined)
                 .OnChanged([edits](const TextEditingValue& value) {
                   edits.edit = value;
                 })
                 .With(Frame{.height = 44.0F})}
          .With(Padding(EdgeInsets{6.0F, 15.0F, 6.0F, 15.0F}),
                CrossAlign(CrossAxisAlignment::Stretch)));
  if (auto row = error_row()) rows.push_back(std::move(*row));
  rows.push_back(Row{}.With(Frame{.height = 6.0F}));
  rows.push_back(PrimarySheetButton(p, "确定", apply_text));
  if (auto row = delete_row()) rows.push_back(std::move(*row));
  rows.push_back(Row{}.With(Frame{.height = 10.0F}));
  return SheetOverlay(p, title, std::move(rows), true, close);
}

constexpr float kDrawnTopH = 48.0F;
constexpr float kDrawnBarH = 40.0F;
// Canvas fit padding (total, both sides): generous margin so
// the design surface sits centred with whitespace around it.
constexpr double kDrawnFitPad = 96.0;

// P2 behavior panel helpers: parameter value text form for
// the generic schema in drawn_editor (host renders only).
std::string FormatParamValue(const drawn::Json& value) {
  using Kind = drawn::Json::Kind;
  if (value.kind == Kind::Str) return value.str;
  if (value.kind == Kind::Bool)
    return value.boolean ? "true" : "false";
  if (value.kind == Kind::Num) {
    char buf[32];
    if (value.num == static_cast<long long>(value.num))
      std::snprintf(buf, sizeof(buf), "%lld",
                    static_cast<long long>(value.num));
    else
      std::snprintf(buf, sizeof(buf), "%.3f", value.num);
    return buf;
  }
  if (value.IsArr()) {
    std::string out;
    for (const drawn::Json& item : value.arr) {
      if (!out.empty()) out += ",";
      out += FormatParamValue(item);
    }
    return out;
  }
  if (value.IsObj()) {
    // Compact JSON for object params (textEdit validate).
    std::string out = "{";
    bool first = true;
    for (const auto& [key, sub] : value.obj) {
      if (!first) out += ",";
      first = false;
      out += "\"" + key + "\":";
      out += sub.kind == Kind::Str
                 ? "\"" + sub.str + "\""
                 : FormatParamValue(sub);
    }
    return out + "}";
  }
  return "";
}

std::vector<std::string> SplitComma(const std::string& text) {
  std::vector<std::string> out;
  std::size_t start = 0;
  while (start <= text.size()) {
    const std::size_t comma = text.find(',', start);
    std::string part = text.substr(
        start, comma == std::string::npos ? std::string::npos
                                          : comma - start);
    const std::size_t b = part.find_first_not_of(" \t");
    const std::size_t e = part.find_last_not_of(" \t");
    part = b == std::string::npos ? "" : part.substr(b, e - b + 1);
    if (!part.empty()) out.push_back(part);
    if (comma == std::string::npos) break;
    start = comma + 1;
  }
  return out;
}

bool ParseValueText(const std::string& type,
                    const std::string& text, drawn::Json* out) {
  using drawn::Json;
  if (type == "object") {
    std::string error;
    return drawn::ParseJson(text, out, &error) && out->IsObj();
  }
  if (type == "number" || type == "integer") {
    char* end = nullptr;
    const double v = std::strtod(text.c_str(), &end);
    if (end == text.c_str()) return false;
    *out = type == "integer"
               ? Json::IntOf(static_cast<long long>(v))
               : Json::NumOf(v);
    return true;
  }
  if (type == "boolean") {
    if (text == "true" || text == "1") {
      *out = Json::BoolOf(true);
      return true;
    }
    if (text == "false" || text == "0") {
      *out = Json::BoolOf(false);
      return true;
    }
    return false;
  }
  if (type == "layers" || type == "strings") {
    std::vector<Json> arr;
    for (const std::string& part : SplitComma(text))
      arr.push_back(Json::StrOf(part));
    *out = Json::ArrOf(std::move(arr));
    return true;
  }
  if (type == "rect" || type == "size" ||
      type == "padding") {
    const std::vector<std::string> parts = SplitComma(text);
    if (type == "padding" && parts.size() == 1) {
      char* end = nullptr;
      const double v = std::strtod(parts[0].c_str(), &end);
      if (end == parts[0].c_str()) return false;
      *out = Json::NumOf(v);
      return true;
    }
    std::vector<Json> arr;
    for (const std::string& part : parts) {
      char* end = nullptr;
      const double v = std::strtod(part.c_str(), &end);
      if (end == part.c_str()) return false;
      arr.push_back(Json::NumOf(v));
    }
    *out = Json::ArrOf(std::move(arr));
    return true;
  }
  *out = Json::StrOf(text);  // string / layer / enum
  return true;
}

bool ParseParamText(const drawn::BehaviorParamSpec& spec,
                    const std::string& text, drawn::Json* out) {
  return ParseValueText(spec.type, text, out);
}

// C2 boolean partner: layer below the selected one in paint
// order, else the one above; "" when there is no partner.
std::string BooleanOtherLayer(const DesignerState& state) {
  const auto layers = state.drawn_editor.Layers();
  for (std::size_t i = 0; i < layers.size(); ++i) {
    if (layers[i].id != state.drawn_editor.selected_layer)
      continue;
    for (std::size_t j = i; j-- > 0;)
      if (layers[j].kind == "path") return layers[j].id;
    for (std::size_t j = i + 1; j < layers.size(); ++j)
      if (layers[j].kind == "path") return layers[j].id;
    return "";
  }
  return "";
}

// Vector icon glyphs for the drawn design surface (UI collapse
// round): drawn with lines/circles/borders in a 24-unit box,
// never emoji.  `kind` names are internal; Semantics labels on
// the buttons carry the Chinese name.
void DrawToolIcon(PaintContext& paint, const std::string& kind,
                  Color color, float size, float ox = 0.0F,
                  float oy = 0.0F) {
  const float u = size / 24.0F;
  auto pt = [&](float x, float y) {
    return Point{ox + x * u, oy + y * u};
  };
  StrokeStyle st;
  st.width = std::max(1.4F, 1.8F * u);
  st.cap = StrokeCap::Round;
  st.join = StrokeJoin::Round;
  auto line = [&](float x1, float y1, float x2, float y2) {
    paint.DrawLine(pt(x1, y1), pt(x2, y2), color, st);
  };
  auto circle = [&](float x, float y, float r, bool fill = false) {
    if (fill) paint.DrawCircle(pt(x, y), r * u, color);
    else paint.DrawArc(pt(x, y), r * u, 0.0F, 6.2831855F, color, st);
  };
  auto box = [&](float x, float y, float w, float h) {
    paint.DrawBorder(Rect{ox + x * u, oy + y * u, w * u, h * u}, color, st,
                     CornerRadii{2.0F * u});
  };
  if (kind == "select") {
    line(6, 3, 6, 19); line(6, 19, 10, 15); line(10, 15, 13, 21);
    line(13, 21, 15.5F, 20); line(15.5F, 20, 12.5F, 14);
    line(12.5F, 14, 18, 14); line(18, 14, 6, 3);
  } else if (kind == "brush" || kind == "pen") {
    line(4, 20, 5, 15); line(5, 15, 16, 4); line(16, 4, 20, 8);
    line(20, 8, 9, 19); line(9, 19, 4, 20); line(14, 6, 18, 10);
  } else if (kind == "move") {
    line(12, 3, 12, 21); line(3, 12, 21, 12);
    line(12, 3, 9, 6); line(12, 3, 15, 6);
    line(12, 21, 9, 18); line(12, 21, 15, 18);
    line(3, 12, 6, 9); line(3, 12, 6, 15);
    line(21, 12, 18, 9); line(21, 12, 18, 15);
  } else if (kind == "eraser") {
    line(5, 15, 14, 5); line(14, 5, 20, 11); line(20, 11, 15, 16);
    line(15, 16, 8, 16); line(8, 16, 5, 15); line(4, 20, 20, 20);
  } else if (kind == "lasso") {
    circle(11, 10, 6.5F); line(15, 15, 19, 19); circle(19, 19, 1.6F, true);
  } else if (kind == "fill") {
    line(5, 11, 12, 4); line(12, 4, 19, 11); line(19, 11, 12, 18);
    line(12, 18, 5, 11); line(5, 11, 19, 11);
    circle(19, 19, 1.8F, true);
  } else if (kind == "text") {
    line(5, 5, 19, 5); line(12, 5, 12, 19); line(9, 19, 15, 19);
  } else if (kind == "freehand") {
    line(3, 15, 7, 8); line(7, 8, 11, 16); line(11, 16, 15, 8);
    line(15, 8, 21, 14);
  } else if (kind == "node") {
    line(5, 19, 12, 6); line(12, 6, 19, 19); line(5, 19, 19, 19);
    circle(5, 19, 2, true); circle(12, 6, 2, true);
    circle(19, 19, 2, true);
  } else if (kind == "rect") {
    box(4, 6, 16, 12);
  } else if (kind == "hit") {
    StrokeStyle dash = st;
    dash.dash_pattern = {3.0F, 2.5F};
    paint.DrawBorder(Rect{ox + 4 * u, oy + 5 * u, 16 * u, 14 * u}, color,
                     dash, CornerRadii{2.0F * u});
    circle(12, 12, 1.8F, true);
  } else if (kind == "seed") {
    circle(12, 12, 2.2F, true); circle(12, 12, 7);
    line(12, 2, 12, 5); line(12, 19, 12, 22);
    line(2, 12, 5, 12); line(19, 12, 22, 12);
  } else if (kind == "more") {
    circle(5, 12, 1.7F, true); circle(12, 12, 1.7F, true);
    circle(19, 12, 1.7F, true);
  } else if (kind == "drag") {
    for (float y : {7.0F, 12.0F, 17.0F}) {
      circle(9, y, 1.5F, true); circle(15, y, 1.5F, true);
    }
  } else if (kind == "onion" || kind == "layers" ||
             kind == "tracks") {
    line(12, 4, 21, 9); line(21, 9, 12, 14); line(12, 14, 3, 9);
    line(3, 9, 12, 4); line(3, 14, 12, 19); line(12, 19, 21, 14);
  } else if (kind == "undo" || kind == "redo") {
    const float s = kind == "undo" ? 1.0F : -1.0F;
    auto mx = [&](float x) { return 12.0F + s * (x - 12.0F); };
    line(mx(8), 6, mx(4), 10); line(mx(4), 10, mx(8), 14);
    line(mx(4), 10, mx(15), 10);
    paint.DrawArc(pt(15, 14), 4.5F * u,
                  kind == "undo" ? -1.57F : 3.14F,
                  kind == "undo" ? 3.14F : -3.14F, color, st);
  } else if (kind == "copy") {
    box(8, 8, 12, 12); line(16, 8, 16, 4); line(16, 4, 4, 4);
    line(4, 4, 4, 16); line(4, 16, 8, 16);
  } else if (kind == "paste") {
    box(6, 5, 13, 16); box(9, 3, 7, 4);
    line(9, 12, 16, 12); line(9, 16, 14, 16);
  } else if (kind == "flipx" || kind == "flipy") {
    if (kind == "flipx") {
      line(12, 3, 12, 21); line(4, 7, 10, 12); line(10, 12, 4, 17);
      line(20, 7, 14, 12); line(14, 12, 20, 17);
    } else {
      line(3, 12, 21, 12); line(7, 4, 12, 10); line(12, 10, 17, 4);
      line(7, 20, 12, 14); line(12, 14, 17, 20);
    }
  } else if (kind == "trash") {
    line(4, 6, 20, 6); line(9, 6, 10, 3); line(10, 3, 14, 3);
    line(14, 3, 15, 6); line(6, 6, 7, 20); line(7, 20, 17, 20);
    line(17, 20, 18, 6); line(10, 10, 10, 16); line(14, 10, 14, 16);
  } else if (kind == "play") {
    line(8, 5, 8, 19); line(8, 19, 19, 12); line(19, 12, 8, 5);
  } else if (kind == "pause") {
    line(8, 5, 8, 19); line(16, 5, 16, 19);
  } else if (kind == "fit") {
    line(4, 9, 4, 4); line(4, 4, 9, 4); line(15, 4, 20, 4);
    line(20, 4, 20, 9); line(20, 15, 20, 20); line(20, 20, 15, 20);
    line(9, 20, 4, 20); line(4, 20, 4, 15);
  } else if (kind == "reset") {
    paint.DrawArc(pt(12, 12), 7.5F * u, -0.6F, 5.2F, color, st);
    line(19, 4, 19.5F, 9); line(19.5F, 9, 14.5F, 8.5F);
  } else if (kind == "save") {
    box(5, 4, 14, 16); box(8, 4, 8, 6); box(8, 14, 8, 6);
  } else if (kind == "back") {
    line(15, 4, 7, 12); line(7, 12, 15, 20);
  } else if (kind == "expand" || kind == "collapse") {
    const float a = kind == "expand" ? 9.0F : 15.0F;
    const float b = kind == "expand" ? 15.0F : 9.0F;
    line(5, a, 12, b); line(12, b, 19, a);
  } else if (kind == "timeline") {
    box(3, 6, 18, 12); line(8, 6, 8, 18); line(16, 6, 16, 18);
    circle(12, 12, 1.6F, true);
  } else if (kind == "sliders") {
    line(4, 8, 20, 8); circle(9, 8, 2.4F);
    line(4, 16, 20, 16); circle(15, 16, 2.4F);
  } else if (kind == "zoom") {
    circle(10.5F, 10.5F, 6); line(15, 15, 20, 20);
    line(8, 10.5F, 13, 10.5F); line(10.5F, 8, 10.5F, 13);
  } else if (kind == "grid") {
    box(4, 4, 16, 16); line(9.3F, 4, 9.3F, 20);
    line(14.6F, 4, 14.6F, 20); line(4, 9.3F, 20, 9.3F);
    line(4, 14.6F, 20, 14.6F);
  } else if (kind == "corner") {
    line(5, 19, 12, 6); line(12, 6, 19, 19);
    circle(12, 6, 2, true);
  } else if (kind == "smooth" || kind == "symmetric") {
    paint.DrawArc(pt(12, 15), 7 * u, 3.14F, 3.14F, color, st);
    line(5, 15, 19, 15); circle(12, 8, 2, true);
    if (kind == "symmetric") line(12, 3, 12, 21);
  } else if (kind == "eye" || kind == "eyeoff") {
    line(3, 12, 8, 6); line(8, 6, 16, 6); line(16, 6, 21, 12);
    line(21, 12, 16, 18); line(16, 18, 8, 18); line(8, 18, 3, 12);
    circle(12, 12, 3);
    if (kind == "eyeoff") line(4, 20, 20, 4);
  } else if (kind == "lock" || kind == "unlock") {
    box(6, 11, 12, 9); circle(12, 15.5F, 1.6F, true);
    if (kind == "lock") {
      line(8.5F, 11, 8.5F, 8); line(8.5F, 8, 12, 5);
      line(12, 5, 15.5F, 8); line(15.5F, 8, 15.5F, 11);
    } else {
      line(8.5F, 11, 8.5F, 8); line(8.5F, 8, 12, 5);
      line(12, 5, 15.5F, 8);
    }
  } else if (kind == "layers") {
    line(12, 4, 21, 9); line(21, 9, 12, 14); line(12, 14, 3, 9);
    line(3, 9, 12, 4); line(4, 14, 12, 18); line(12, 18, 20, 14);
  } else if (kind == "up") {
    line(5, 15, 12, 8); line(12, 8, 19, 15);
  } else if (kind == "down") {
    line(5, 9, 12, 16); line(12, 16, 19, 9);
  } else if (kind == "check") {
    line(4, 13, 9, 18); line(9, 18, 20, 6);
  } else if (kind == "plus") {
    line(12, 5, 12, 19); line(5, 12, 19, 12);
  } else if (kind == "minus") {
    line(5, 12, 19, 12);
  } else if (kind == "close") {
    line(6, 6, 18, 18); line(18, 6, 6, 18);
  } else if (kind == "custom") {
    line(4, 20, 5, 15); line(5, 15, 14, 6); line(14, 6, 18, 10);
    line(18, 10, 9, 19); line(9, 19, 4, 20);
    line(18, 3, 18, 8); line(15.5F, 5.5F, 20.5F, 5.5F);
  } else if (kind == "replace") {
    line(4, 8, 17, 8); line(14, 5, 17, 8); line(17, 8, 14, 11);
    line(20, 16, 7, 16); line(10, 13, 7, 16); line(7, 16, 10, 19);
  } else if (kind == "export") {
    line(12, 15, 12, 4); line(7, 8, 12, 3); line(12, 3, 17, 8);
    line(5, 15, 5, 20); line(5, 20, 19, 20); line(19, 20, 19, 15);
  } else if (kind == "loadpack") {
    line(3, 8, 9, 8); line(9, 8, 11, 11); line(11, 11, 21, 11);
    line(21, 11, 21, 19); line(21, 19, 3, 19); line(3, 19, 3, 8);
    line(12, 13, 12, 17); line(9.5F, 15, 12, 17.5F);
    line(12, 17.5F, 14.5F, 15);
  } else if (kind == "globe") {
    circle(12, 12, 8); line(4, 12, 20, 12);
    paint.DrawArc(pt(12, 12), 4 * u, 0.0F, 6.2831855F, color, st);
    line(12, 4, 12, 20);
  } else if (kind == "flag") {
    line(6, 21, 6, 4); line(6, 5, 18, 8); line(18, 8, 6, 12);
  } else if (kind == "blend") {
    circle(9, 12, 6); circle(15, 12, 6);
  } else if (kind == "rename") {
    line(4, 20, 5, 15); line(5, 15, 16, 4); line(16, 4, 20, 8);
    line(20, 8, 9, 19); line(9, 19, 4, 20); line(3, 22, 21, 22);
  } else if (kind == "bool-union" || kind == "bool-intersect" ||
             kind == "bool-diff" || kind == "bool-xor") {
    circle(9, 12, 6); circle(15, 12, 6);
    if (kind == "bool-union") circle(12, 12, 1.8F, true);
    if (kind == "bool-intersect") {
      line(12, 7, 12, 17);
    }
    if (kind == "bool-diff") {
      line(4, 8, 8, 16); circle(6, 12, 1.6F, true);
    }
    if (kind == "bool-xor") {
      circle(6.5F, 12, 1.6F, true); circle(17.5F, 12, 1.6F, true);
    }
  } else if (kind.rfind("brush-", 0) == 0) {
    // Brush preset stroke preview: one sample stroke whose
    // width/softness/marks differ per preset, so presets are
    // recognisable without text (long-press shows the name).
    const std::string bid = kind.substr(6);
    StrokeStyle thick = st;
    auto stroke_line = [&](float w, float y, float x1, float x2) {
      StrokeStyle ss = st;
      ss.width = std::max(1.2F, w * u);
      paint.DrawLine(pt(x1, y), pt(x2, y - 2), color, ss);
    };
    if (bid == "maobi") {  // tapered calligraphy sweep
      stroke_line(1.5F, 17, 3, 8); stroke_line(5.0F, 14.5F, 8, 15);
      stroke_line(2.0F, 11, 15, 21);
    } else if (bid == "marker") {  // flat chisel band
      stroke_line(6.0F, 15, 4, 20);
    } else if (bid == "pencil") {  // thin grainy hatch
      stroke_line(1.6F, 16, 3, 21); stroke_line(1.2F, 12, 5, 19);
      circle(8, 9, 0.9F, true); circle(14, 8, 0.9F, true);
    } else if (bid == "fineliner") {  // hairline
      stroke_line(1.1F, 15, 3, 21);
    } else if (bid == "watercolor") {  // soft wide wash
      stroke_line(7.0F, 14, 4, 20); circle(18, 8, 1.6F, true);
    } else if (bid == "airbrush") {  // spray dots
      for (float x : {5.0F, 9.0F, 13.0F, 17.0F}) {
        circle(x, 10, 1.1F, true); circle(x + 2, 15, 1.4F, true);
        circle(x, 19, 0.9F, true);
      }
    } else if (bid == "chalk") {  // broken dashed
      StrokeStyle dash = st;
      dash.width = std::max(2.0F, 3.2F * u);
      dash.dash_pattern = {3.0F, 2.0F};
      paint.DrawLine(pt(3, 16), pt(21, 10), color, dash);
    } else if (bid == "crayon") {  // waxy double stroke
      stroke_line(3.4F, 16, 3, 21); stroke_line(2.2F, 11, 5, 19);
    } else if (bid == "neon") {  // glowing core + halo
      stroke_line(6.5F, 14, 4, 20); stroke_line(1.8F, 14, 4, 20);
    } else if (bid == "pattern-chain") {
      circle(7, 12, 3.6F); circle(13, 12, 3.6F);
      circle(19, 12, 3.6F);
    } else if (bid == "pattern-stitch") {
      StrokeStyle dash = st;
      dash.width = std::max(1.6F, 2.4F * u);
      dash.dash_pattern = {4.5F, 3.0F};
      paint.DrawLine(pt(3, 12), pt(21, 12), color, dash);
    } else if (bid == "pattern-vine") {
      line(3, 18, 8, 8); line(8, 8, 13, 16); line(13, 16, 18, 7);
      circle(8, 8, 1.7F, true); circle(18, 7, 1.7F, true);
    } else if (bid == "pattern-stars") {
      for (float cx : {6.0F, 13.0F, 19.0F}) {
        line(cx, 7, cx, 17); line(cx - 3, 12, cx + 3, 12);
        line(cx - 2, 9, cx + 2, 15); line(cx + 2, 9, cx - 2, 15);
      }
    } else {  // custom / loaded brush: generic stroke
      stroke_line(3.6F, 15, 3, 21);
    }
    (void)thick;
  } else if (kind == "eyedropper") {
    line(14, 4, 20, 10); line(17, 3, 21, 7);
    line(15, 9, 6, 18); line(6, 18, 4, 21);
    line(4, 21, 9, 15); line(12, 12, 15, 15);
  } else if (kind == "style") {
    circle(12, 12, 8);
    circle(8.5F, 9, 1.7F, true); circle(15.5F, 9, 1.7F, true);
    circle(8.5F, 15, 1.7F, true); circle(15.5F, 15.5F, 2.4F);
  } else if (kind == "gradient") {
    box(3, 8, 18, 8);
    line(8, 8, 8, 16); line(13, 8, 13, 16); line(17, 8, 17, 16);
    circle(3, 12, 1.6F, true); circle(21, 12, 1.6F, true);
  } else if (kind == "radial") {
    circle(12, 12, 8); circle(12, 12, 4.5F);
    circle(12, 12, 1.6F, true);
  } else if (kind == "dash") {
    StrokeStyle dash = st;
    dash.width = std::max(2.0F, 3.0F * u);
    dash.dash_pattern = {4.0F, 3.0F};
    paint.DrawLine(pt(3, 12), pt(21, 12), color, dash);
  } else if (kind == "capbutt" || kind == "capround" ||
             kind == "capsquare") {
    StrokeStyle cap = st;
    cap.width = std::max(3.0F, 5.0F * u);
    cap.cap = kind == "capround" ? StrokeCap::Round
              : kind == "capsquare" ? StrokeCap::Square
                                    : StrokeCap::Butt;
    paint.DrawLine(pt(6, 12), pt(18, 12), color, cap);
    line(6, 5, 6, 19); line(18, 5, 18, 19);
  } else if (kind == "joinmiter" || kind == "joinround" ||
             kind == "joinbevel") {
    StrokeStyle join = st;
    join.width = std::max(2.6F, 4.4F * u);
    join.join = kind == "joinround" ? StrokeJoin::Round
                : kind == "joinbevel" ? StrokeJoin::Bevel
                                      : StrokeJoin::Miter;
    Path path;
    path.MoveTo(pt(5, 19));
    path.LineTo(pt(12, 6));
    path.LineTo(pt(19, 19));
    paint.StrokePath(path, Brush(color), join);
  } else if (kind == "aligninside" || kind == "aligncenter" ||
             kind == "alignoutside") {
    box(5, 5, 14, 14);
    const float inset = kind == "aligninside" ? 8.0F
                        : kind == "alignoutside" ? 2.0F
                                                 : 5.0F;
    StrokeStyle thick = st;
    thick.width = std::max(2.4F, 3.6F * u);
    paint.DrawBorder(
        Rect{ox + inset * u, oy + inset * u,
             (24.0F - 2.0F * inset) * u,
             (24.0F - 2.0F * inset) * u},
        color, thick, CornerRadii{1.0F * u});
  } else if (kind == "angle") {
    line(4, 20, 20, 20); line(4, 20, 17, 7);
    paint.DrawArc(pt(4, 20), 8.0F * u, -0.785F, 0.785F, color,
                  st);
    circle(17, 7, 1.8F, true);
  } else if (kind == "savecolor") {
    box(5, 4, 14, 16); circle(12, 12, 3.4F, true);
    line(12, 6, 12, 9);
  } else if (kind == "reference") {
    box(3, 5, 18, 14);
    circle(8.5F, 9.5F, 1.8F, true);
    line(4, 18, 10, 12); line(10, 12, 14, 15.5F);
    line(14, 15.5F, 17, 12.5F); line(17, 12.5F, 20, 18);
  } else if (kind == "history") {
    paint.DrawArc(pt(12, 13), 7.5F * u, -2.4F, 4.4F, color, st);
    line(5.5F, 4.5F, 4.8F, 9.5F); line(4.8F, 9.5F, 9.5F, 8.2F);
    line(12, 9, 12, 13.5F); line(12, 13.5F, 15.5F, 15.5F);
  } else if (kind == "token") {
    line(5, 5, 15, 5); line(15, 5, 20, 10);
    line(20, 10, 10, 20); line(10, 20, 5, 15);
    line(5, 15, 5, 5); circle(9, 9, 1.7F, true);
  } else {
    circle(12, 12, 6);
  }
}

int ApplyDrawnPinchImpl(StatePtr state, float scale, bool ended,
                    float center_x_fraction, float center_y_fraction,
                    float delta_x_fraction, float delta_y_fraction,
                    float window_w, float window_h) {
  if (!state || !state->drawn_mode || !state->drawn_editor.loaded)
    return -1;
  drawn::DrawnEditor& ed = state->drawn_editor;
  ed.CancelStroke();  // second finger landed: no stroke
  const auto design = ed.DesignSize();
  const drawn::EvalOptions opts = ed.Options();
  const double space_w = opts.size_w > 0 ? opts.size_w : design.first;
  const double space_h =
      opts.size_h > 0 ? opts.size_h : design.second;
  const float canvas_w =
      state->drawn_canvas_w > 0 ? state->drawn_canvas_w : window_w;
  const float canvas_h =
      state->drawn_canvas_h > 0 ? state->drawn_canvas_h : window_h;
  const float origin_x =
      state->drawn_origin_x >= 0 ? state->drawn_origin_x : 0.0F;
  const float origin_y =
      state->drawn_origin_y >= 0 ? state->drawn_origin_y : 0.0F;
  const double cx = center_x_fraction * window_w - origin_x;
  const double cy = center_y_fraction * window_h - origin_y;
  if (scale > 0.0F && scale != 1.0F) {
    const drawn::PreviewFit base = drawn::FitPreview(
        canvas_w, canvas_h, space_w, space_h, kDrawnFitPad);
    drawn::ZoomView(&state->drawn_view, base, cx, cy, scale);
  }
  drawn::PanView(&state->drawn_view, delta_x_fraction * window_w,
                 delta_y_fraction * window_h);
  (void)ended;
  return static_cast<int>(state->drawn_view.scale * 100 + 0.5);
}

View BuildDrawnPage(const DesignerTheme& p, StatePtr state,
                    const DesignerCallbacks& callbacks, Bump bump,
                    State<TextEditingValue> drawn_path,
                    State<TextEditingValue> drawn_text,
                    State<TextEditingValue> drawn_token,
                    State<TextEditingValue> drawn_behavior_value,
                    State<TextEditingValue> drawn_root_value,
                    TaskScope tasks,
                    ViewHandle drawn_text_focus,
                    std::shared_ptr<FilePicker> picker) {
  state->window_w = p.window_w;
  state->window_h = p.window_h;
  drawn::DrawnEditor& editor = state->drawn_editor;
  // PERF-A: one shared scene snapshot per rebuild; canvas,
  // magnifier and timeline thumbs used to deep-copy it each
  // (5 thumb copies + canvas + magnifier per pointer move).
  const auto scene =
      editor.CurrentSceneCached(&state->drawn_scene_cache);
  const drawn::EvalOptions options = editor.Options();

  auto tool_button = [&](const std::string& label, drawn::Tool tool) {
    return PillButton(p, label, editor.tool == tool,
                      [state, bump, tool, callbacks, label] {
                        state->drawn_editor.tool = tool;
                        Probe(callbacks, "drawn_tool " + label);
                        bump();
                      });
  };
  auto small_button = [&](const std::string& label, bool active,
                          std::function<void()> action) {
    return PillButton(p, label, active, std::move(action));
  };
  const Color kToolPink = Color::Rgb(236, 72, 153);
  // Icon-only button: vector glyph, Chinese name in Semantics
  // (judge/TalkBack) and as the selected-name chip where shown.
  // Icon button with long-press name bubble: holding shows
  // the Chinese name near the finger, releasing hides it and
  // the release click is suppressed (name only, no action).
  auto icon_button = [&](const std::string& icon,
                         const std::string& label, bool active,
                         std::function<void()> action,
                         float cell = 44.0F,
                         const std::string& semantics = "",
                         float glyph_scale = 0.62F) {
    const Color fg = active ? Color::Rgb(255, 255, 255) : p.text;
    return Canvas([icon, fg, glyph_scale](PaintContext& paint,
                                          Size size) {
             const float glyph =
                 std::min(size.width, size.height) * glyph_scale;
             DrawToolIcon(paint, icon, fg, glyph,
                          (size.width - glyph) / 2.0F,
                          (size.height - glyph) / 2.0F);
           })
        .With(Frame{.width = cell, .height = cell},
              Background{active ? kToolPink : p.surface},
              CornerRadius(12.0F),
              Semantics{.label = semantics.empty() ? label
                                                   : semantics},
              LongPressGesture{})
        .Key("drawn-icon-" + label)
        .On<LongPressEvents::Started>(
            [state, bump, label, callbacks, tasks](
                const LongPressEvent& e) {
              const int gen = state->drawn_tooltip.Started(
                  label, e.window_position.x,
                  e.window_position.y);
              Probe(callbacks, "drawn_tooltip show " + label);
              // Fallback expiry only: the bubble normally
              // hides on the global pointer Up at the page
              // root (see PointerIntercept below).  The
              // show-rebuild cancels this gesture ~0.6s in
              // while the finger is still down (judge rounds
              // 2-3), so Canceled must not hide it.
              tasks.Launch([state, bump, callbacks,
                            gen]() -> Task<void> {
                co_await Delay(
                    std::chrono::milliseconds(8000));
                if (state->drawn_tooltip.Expire(gen)) {
                  Probe(callbacks,
                        "drawn_tooltip hide canceled");
                  bump();
                }
              });
              bump();
            })
        .On<LongPressEvents::Ended>(
            [state, bump, callbacks](const LongPressEvent&) {
              if (state->drawn_tooltip.Ended(
                      std::chrono::duration_cast<
                          std::chrono::milliseconds>(
                          std::chrono::steady_clock::now()
                              .time_since_epoch())
                          .count())) {
                Probe(callbacks, "drawn_tooltip hide ended");
                bump();
              }
            })
        .On<LongPressEvents::Canceled>(
            [state, callbacks](const LongPressEvent&) {
              // Decoupled: keep the bubble, stamp click
              // suppression, no hide and NO bump (a rebuild
              // here is what canceled the pointer).
              state->drawn_tooltip.Canceled(
                  std::chrono::duration_cast<
                      std::chrono::milliseconds>(
                      std::chrono::steady_clock::now()
                          .time_since_epoch())
                      .count());
              Probe(callbacks, "drawn_tooltip keep canceled");
            })
        .OnClick([state, label,
                  action = std::move(action)] {
          const long long now =
              std::chrono::duration_cast<
                  std::chrono::milliseconds>(
                  std::chrono::steady_clock::now()
                      .time_since_epoch())
                      .count();
          if (state->drawn_tooltip.SuppressClick(label, now))
            return;  // long-press release: name shown, no action
          action();
        });
  };

  // Save sits left of the title so the DEBUG ribbon (top-right
  // diagonal) never covers it.
  View top_bar =
      Row{icon_button("back",
                      state->drawn_standalone ? "返回" : "布局",
                      false,
                      [state, bump, callbacks] {
                        if (state->drawn_standalone) {
                          state->drawn_mode = false;
                          state->drawn_standalone = false;
                          if (callbacks.on_back) callbacks.on_back();
                        } else {
                          state->drawn_mode = false;
                        }
                        bump();
                      },
                      40.0F),
          icon_button("save", "保存模型", editor.dirty,
                      [state, bump] {
                        std::string error;
                        state->drawn_editor.Save(&error);
                        bump();
                      },
                      40.0F),
          Column{Text((state->drawn_title.empty()
                           ? std::string("绘制组件")
                           : state->drawn_title) +
                      " · " +
                      (editor.loaded ? editor.component_id
                                     : std::string("未打开")))
                     .Style(Style(15.0F, p.text, true))
                     .LineLimit(1),
                 Text(editor.library_dir +
                      (editor.dirty ? " ● 未保存" : ""))
                     .Style(Style(11.0F, p.text_secondary))
                     .LineLimit(1)}
              .With(Grow(), Spacing(1.0F),
                    CrossAlign(CrossAxisAlignment::Stretch)),
          icon_button("collapse", "收起顶栏", false,
                      [state, bump] {
                        state->drawn_show_top = false;
                        bump();
                      },
                      40.0F)}
          .With(Frame{.height = kDrawnTopH},
                Padding(EdgeInsets{0.0F, 8.0F, 0.0F, 8.0F}),
                Spacing(6.0F),
                CrossAlign(CrossAxisAlignment::Center),
                Background{p.surface})
          .Key("drawn-top-bar");

  // Floating toolbar (reference-video form): fixed-length
  // icon pill, drag handle moves it, orientation follows the
  // nearest canvas edge, tools scroll inside the fixed length.
  // Select is first and the default tool.  Selected tool name
  // shows as a compact chip at the pill end.
  const float canvas_w_est =
      state->drawn_canvas_w > 0 ? state->drawn_canvas_w : p.window_w;
  const float canvas_h_est =
      state->drawn_canvas_h > 0 ? state->drawn_canvas_h
                                : std::max(300.0F, p.window_h - 120.0F);
  if (state->drawn_toolbar_cx < 0) {
    state->drawn_toolbar_cx = canvas_w_est - 28.0F;
    state->drawn_toolbar_cy = canvas_h_est * 0.42F;
  }
  // Fixed on-canvas controls the toolbar must not cover
  // (user 2026-12-27 overlap screenshot): top handles,
  // component dropdown (+ open list), zoom chip, bottom
  // handles pill, magnifier.  Rects mirror the overlays
  // assembled below, in canvas coordinates.
  std::vector<drawn::ToolbarObstacle> tb_obstacles;
  if (!state->drawn_show_top)
    tb_obstacles.push_back({8.0, 0.0, 128.0, 40.0});
  {
    // Component dropdown anchor is fixed in window space
    // (48dp below the canvas-stack top) in both top-bar
    // states (C5追加: it jumped when the top bar expanded):
    // folded canvas starts at the stack top so the overlay
    // offsets 48; expanded canvas starts 48 lower (top bar)
    // so the overlay offsets 0.  Either way it clears the
    // back/save handles and the top bar.  Obstacle mirrors
    // the overlay incl. the open list.
    const double list_h =
        state->drawn_show_component_list
            ? std::max<std::size_t>(1, editor.component_ids.size()) *
                      44.0 +
                  44.0 +
                  (state->drawn_new_component ? 116.0 : 0.0)
            : 0.0;
    tb_obstacles.push_back(
        {(canvas_w_est - 252.0) / 2.0,
         state->drawn_show_top ? 0.0 : 48.0, 252.0,
         36.0 + list_h});
  }
  if (state->drawn_show_zoom)
    tb_obstacles.push_back({canvas_w_est - 72.0, 48.0, 64.0, 168.0});
  else
    tb_obstacles.push_back({canvas_w_est - 56.0, 48.0, 48.0, 30.0});
  tb_obstacles.push_back(
      {(canvas_w_est - 272.0) / 2.0, canvas_h_est - 56.0, 272.0,
       48.0});
  if (state->drawn_show_magnifier)
    tb_obstacles.push_back({8.0, canvas_h_est - 232.0, 132.0, 168.0});
  else
    tb_obstacles.push_back({8.0, canvas_h_est - 104.0, 40.0, 40.0});
  const drawn::ToolbarLayout tb = drawn::LayoutToolbar(
      state->drawn_toolbar_cx, state->drawn_toolbar_cy, canvas_w_est,
      canvas_h_est, tb_obstacles);
  auto float_tool = [&](const std::string& icon,
                        const std::string& label, drawn::Tool tool,
                        int brush_flag = -1) {
    const bool active =
        editor.tool == tool &&
        (brush_flag < 0 || editor.brush_mode == (brush_flag == 1));
    return icon_button(icon, label, active,
                       [state, bump, tool, brush_flag, callbacks,
                        label] {
                         state->drawn_editor.tool = tool;
                         if (brush_flag >= 0)
                           state->drawn_editor.brush_mode =
                               brush_flag == 1;
                         if (brush_flag == 1)
                           state->drawn_show_brush = true;
                         Probe(callbacks, "drawn_tool " + label);
                         bump();
                       },
                       40.0F, "", 0.52F);
  };
  std::vector<View> tool_cells;
  // Page order (paging, 5/page at full length): common tools
  // first, 文字 on page 1 (it was 7th and unreachable when the
  // pill relied on in-bar scrolling, residual A 2026-12-28).
  tool_cells.push_back(float_tool("select", "选择", drawn::Tool::Select));
  tool_cells.push_back(
      float_tool("brush", "画笔", drawn::Tool::Freehand, 1));
  tool_cells.push_back(float_tool("move", "移动", drawn::Tool::Move));
  tool_cells.push_back(float_tool("eraser", "橡皮", drawn::Tool::Eraser));
  tool_cells.push_back(float_tool("text", "文字", drawn::Tool::Text));
  tool_cells.push_back(float_tool("fill", "填充", drawn::Tool::Fill));
  tool_cells.push_back(
      float_tool("freehand", "手绘", drawn::Tool::Freehand, 0));
  tool_cells.push_back(float_tool("pen", "钢笔", drawn::Tool::Pen));
  tool_cells.push_back(
      float_tool("node", "节点", drawn::Tool::NodeEdit));
  tool_cells.push_back(
      float_tool("rect", "圆角矩形", drawn::Tool::RoundRect));
  tool_cells.push_back(float_tool("lasso", "套索", drawn::Tool::Lasso));
  tool_cells.push_back(
      float_tool("hit", "点击区", drawn::Tool::SlotHit));
  tool_cells.push_back(float_tool("seed", "种子点", drawn::Tool::Seed));
  tool_cells.push_back(
      float_tool("eyedropper", "取色", drawn::Tool::Eyedropper));
  tool_cells.push_back(icon_button(
      "onion", "洋葱皮", state->drawn_onion,
      [state, bump] {
        state->drawn_onion = !state->drawn_onion;
        bump();
      },
      40.0F, "", 0.52F));
  // C5: reference-image tracing + undo history panels.
  tool_cells.push_back(icon_button(
      "reference", "参考图", state->drawn_show_reference,
      [state, bump, callbacks] {
        state->drawn_show_reference =
            !state->drawn_show_reference;
        Probe(callbacks,
              std::string("drawn_reference_panel ") +
                  (state->drawn_show_reference ? "open" : "close"));
        bump();
      },
      40.0F, "", 0.52F));
  tool_cells.push_back(icon_button(
      "history", "历史", state->drawn_show_history,
      [state, bump, callbacks] {
        state->drawn_show_history = !state->drawn_show_history;
        Probe(callbacks,
              std::string("drawn_history_panel ") +
                  (state->drawn_show_history ? "open" : "close") +
                  " steps=" +
                  std::to_string(
                      state->drawn_editor.HistorySteps().size()));
        bump();
      },
      40.0F, "", 0.52F));
  const char* tool_name =
      editor.tool == drawn::Tool::Select ? "选择"
      : editor.tool == drawn::Tool::Freehand
          ? (editor.brush_mode ? "画笔" : "手绘")
      : editor.tool == drawn::Tool::Move ? "移动"
      : editor.tool == drawn::Tool::Eraser ? "橡皮"
      : editor.tool == drawn::Tool::Lasso ? "套索"
      : editor.tool == drawn::Tool::Fill ? "填充"
      : editor.tool == drawn::Tool::Text ? "文字"
      : editor.tool == drawn::Tool::Pen ? "钢笔"
      : editor.tool == drawn::Tool::NodeEdit ? "节点"
      : editor.tool == drawn::Tool::RoundRect ? "圆角矩形"
      : editor.tool == drawn::Tool::SlotHit ? "点击区"
      : editor.tool == drawn::Tool::Eyedropper ? "取色"
                                               : "种子点";
  View drag_handle =
      Canvas([p](PaintContext& paint, Size size) {
        const float glyph =
            std::min(size.width, size.height) * 0.6F;
        DrawToolIcon(paint, "drag", p.text_secondary, glyph,
                     (size.width - glyph) / 2.0F,
                     (size.height - glyph) / 2.0F);
      })
          .With(Frame{.width = tb.vertical ? 40.0F : 26.0F,
                      .height = tb.vertical ? 26.0F : 40.0F},
                Background{p.background}, CornerRadius(10.0F),
                DragGesture{.minimum_distance = 0.0F},
                Semantics{.label = "拖动工具条"})
          .Key("drawn-toolbar-drag")
          .On<DragEvents::Changed>([state, bump](const DragEvent& e) {
            state->drawn_toolbar_cx += e.delta.x;
            state->drawn_toolbar_cy += e.delta.y;
            bump();
          })
          .On<DragEvents::Ended>(
              [state, bump, tb_obstacles, canvas_w_est,
               canvas_h_est](const DragEvent&) {
                // Settle on the collision-free slot so the
                // stored centre matches what is drawn.
                const drawn::ToolbarLayout settled =
                    drawn::LayoutToolbar(state->drawn_toolbar_cx,
                                         state->drawn_toolbar_cy,
                                         canvas_w_est, canvas_h_est,
                                         tb_obstacles);
                float settled_cx = static_cast<float>(
                    settled.x +
                    (settled.vertical ? settled.thickness
                                      : settled.length) /
                        2.0);
                // Edge snap (C5 r7 device FAIL): a horizontal
                // pill dragged flush to the left/right edge
                // could never flip vertical -- its clamped
                // centre (153 on a 411 canvas) stays outside
                // the 88dp edge threshold and the leading-end
                // handle has no room to accumulate more delta,
                // and the mid-drag orientation flip rebuilds
                // the element, ending the gesture.  Releasing
                // flush against an edge while still pushing
                // toward it snaps the centre to that edge, so
                // the next layout is vertical (贴边竖向).
                if (!settled.vertical && settled.x <= 4.5 &&
                    state->drawn_toolbar_cx < settled_cx)
                  settled_cx =
                      static_cast<float>(settled.thickness / 2.0 + 4.0);
                if (!settled.vertical &&
                    settled.x + settled.length >=
                        canvas_w_est - 4.5 &&
                    state->drawn_toolbar_cx > settled_cx)
                  settled_cx = static_cast<float>(
                      canvas_w_est - settled.thickness / 2.0 - 4.0);
                state->drawn_toolbar_cx = settled_cx;
                state->drawn_toolbar_cy = static_cast<float>(
                    settled.y +
                    (settled.vertical ? settled.length
                                      : settled.thickness) /
                        2.0);
                bump();
              });
  // Paging instead of in-bar scrolling: on device the swipe
  // inside the pill dragged the whole pill and never scrolled
  // (residual A), leaving tools past the 6th unreachable.
  // Show one page of cells + a flip cell cycling pages; the
  // semantics label carries page x/y for judge/TalkBack.
  const int per_page = drawn::ToolbarToolsPerPage(tb.length);
  const drawn::ToolbarPageSlice slice = drawn::ToolbarPage(
      static_cast<int>(tool_cells.size()), per_page,
      state->drawn_toolbar_page);
  state->drawn_toolbar_page = slice.page;
  const int page_count = drawn::ToolbarPageCount(
      static_cast<int>(tool_cells.size()), per_page);
  std::vector<View> page_cells;
  for (int i = slice.begin; i < slice.end; ++i)
    page_cells.push_back(std::move(tool_cells[i]));
  page_cells.push_back(icon_button(
      "more", "工具翻页", false,
      [state, bump, callbacks, page_count] {
        state->drawn_toolbar_page =
            (state->drawn_toolbar_page + 1) % page_count;
        Probe(callbacks, "drawn_toolbar_page " +
                             std::to_string(
                                 state->drawn_toolbar_page + 1) +
                             "/" + std::to_string(page_count));
        bump();
      },
      40.0F,
      "工具翻页 " + std::to_string(slice.page + 1) + "/" +
          std::to_string(page_count),
      0.52F));
  View tool_scroll;
  if (tb.vertical)
    tool_scroll =
        Column(std::move(page_cells))
            .With(Spacing(4.0F),
                  CrossAlign(CrossAxisAlignment::Center))
            .Key("drawn-toolbar-scroll");
  else
    tool_scroll =
        Row(std::move(page_cells))
            .With(Spacing(4.0F),
                  CrossAlign(CrossAxisAlignment::Center))
            .Key("drawn-toolbar-scroll");
  View tool_palette;
  if (tb.vertical)
    tool_palette =
        Column{std::move(drag_handle), std::move(tool_scroll)}
            .With(Frame{.width = static_cast<float>(tb.thickness),
                        .height = static_cast<float>(tb.length)},
                  Spacing(4.0F),
                  Padding(EdgeInsets{4.0F, 4.0F, 4.0F, 4.0F}),
                  CrossAlign(CrossAxisAlignment::Center),
                  Background{p.surface}, CornerRadius(16.0F),
                  Border{.color = p.divider, .width = 1.0F},
                  Semantics{.label = std::string("悬浮工具条 当前工具 ") +
                                   tool_name})
            .Key("drawn-toolbar");
  else
    tool_palette =
        Row{std::move(drag_handle), std::move(tool_scroll)}
            .With(Frame{.width = static_cast<float>(tb.length),
                        .height = static_cast<float>(tb.thickness)},
                  Spacing(4.0F),
                  Padding(EdgeInsets{4.0F, 4.0F, 4.0F, 4.0F}),
                  CrossAlign(CrossAxisAlignment::Center),
                  Background{p.surface}, CornerRadius(16.0F),
                  Border{.color = p.divider, .width = 1.0F},
                  Semantics{.label = std::string("悬浮工具条 当前工具 ") +
                                   tool_name})
            .Key("drawn-toolbar");
  View floating_toolbar =
      Column{Row{}.With(Frame{.height = static_cast<float>(tb.y)}),
             Row{Row{}.With(Frame{.width = static_cast<float>(tb.x)}),
                 std::move(tool_palette)}}
          .With(CrossAlign(CrossAxisAlignment::Stretch),
                Align(HorizontalAlignment::Stretch,
                      VerticalAlignment::Stretch))
          .Key("drawn-toolbar-wrap");

  View hand_bar =
      Row{small_button("保存", editor.dirty, [state, bump] {
            std::string error;
            state->drawn_editor.Save(&error);
            bump();
          }),
          small_button(editor.SelectedIsFilled() ? "描边" : "填充",
                       editor.SelectedIsFilled(),
                       [state, bump] {
                         std::string error;
                         state->drawn_editor.ToggleFillStroke(&error);
                         bump();
                       }),
          small_button("增节点", state->drawn_node_mode == 1,
                       [state, bump] {
                         state->drawn_node_mode =
                             state->drawn_node_mode == 1 ? 0 : 1;
                         state->drawn_editor.tool =
                             drawn::Tool::NodeEdit;
                         bump();
                       }),
          small_button("删节点", state->drawn_node_mode == 2,
                       [state, bump] {
                         state->drawn_node_mode =
                             state->drawn_node_mode == 2 ? 0 : 2;
                         state->drawn_editor.tool =
                             drawn::Tool::NodeEdit;
                         bump();
                       }),
          small_button("撤销笔画", false, [state, bump] {
            std::string error;
            state->drawn_editor.UndoEdit(&error);
            bump();
          }),
          small_button(editor.stroke_fill ? "闭合填充" : "闭合描边",
                       editor.stroke_fill, [state, bump] {
                         state->drawn_editor.stroke_fill =
                             !state->drawn_editor.stroke_fill;
                         bump();
                       }),
          small_button(state->drawn_show_panels ? "收面板" : "展面板",
                       !state->drawn_show_panels, [state, bump] {
                         state->drawn_show_panels =
                             !state->drawn_show_panels;
                         bump();
                       }),
          small_button("复位视图", false, [state, bump] {
            state->drawn_view = drawn::ViewTransform{};
            bump();
          }),
          small_button(state->drawn_snap ? "网格开" : "网格关",
                       state->drawn_snap, [state, bump] {
                         state->drawn_snap = !state->drawn_snap;
                         bump();
                       })}
          .With(Frame{.height = kDrawnBarH},
                Padding(EdgeInsets{0.0F, 8.0F, 0.0F, 8.0F}),
                Spacing(6.0F),
                CrossAlign(CrossAxisAlignment::Center),
                Background{p.surface});

  const int progress_pct =
      static_cast<int>(editor.progress * 100 + 0.5);
  View state_bar =
      Row{small_button(editor.pressed ? "按下态" : "普通态",
                       editor.pressed,
                       [state, bump] {
                         state->drawn_editor.pressed =
                             !state->drawn_editor.pressed;
                         bump();
                       }),
          small_button(editor.dark ? "暗色" : "亮色", editor.dark,
                       [state, bump] {
                         state->drawn_editor.dark =
                             !state->drawn_editor.dark;
                         bump();
                       }),
          Text("进度 " + std::to_string(progress_pct) + "%")
              .Style(Style(12.0F, p.text_secondary)),
          Column{Slider(static_cast<float>(progress_pct))
                     .Range(0.0F, 100.0F)
                     .Step(25.0F)
                     .OnChanged([state, bump](float value) {
                       state->drawn_editor.progress =
                           static_cast<double>(value) / 100.0;
                       bump();
                     })
                     .With(Semantics{.label = "动画进度"})}
              .With(Frame{.width = 150.0F},
                    CrossAlign(CrossAxisAlignment::Stretch))}
          .With(Frame{.height = kDrawnBarH},
                Padding(EdgeInsets{0.0F, 8.0F, 0.0F, 12.0F}),
                Spacing(6.0F),
                CrossAlign(CrossAxisAlignment::Center),
                Background{p.surface});

  // P1 bars (§3③): full state set (component switch moved
  // to the top dropdown),
  // variant axes, size preview, completeness report toggle.
  // Cycle buttons: each tap advances, label carries the current
  // value so a judge script can find/tap by semantics label.
  std::vector<View> p1_row_a;
  p1_row_a.push_back(small_button(
      "状态 " + editor.state, editor.state != "normal",
      [state, bump] {
        static const char* kStates[] = {
            "normal", "hover",    "focused", "pressed",
            "selected", "expanded", "disabled"};
        drawn::DrawnEditor& ed = state->drawn_editor;
        int next = 0;
        for (int i = 0; i < 7; ++i)
          if (ed.state == kStates[i]) next = (i + 1) % 7;
        ed.state = kStates[next];
        ed.pressed = false;
        bump();
      }));
  p1_row_a.push_back(small_button(
      "校验", state->drawn_show_validation, [state, bump] {
        state->drawn_show_validation =
            !state->drawn_show_validation;
        bump();
      }));
  p1_row_a.push_back(small_button(
      "行为", state->drawn_show_behaviors, [state, bump] {
        state->drawn_show_behaviors =
            !state->drawn_show_behaviors;
        bump();
      }));
  View p1_bar_a =
      Row(std::move(p1_row_a))
          .With(Frame{.height = kDrawnBarH},
                Padding(EdgeInsets{0.0F, 8.0F, 0.0F, 8.0F}),
                Spacing(6.0F),
                CrossAlign(CrossAxisAlignment::Center),
                Background{p.surface});

  std::vector<View> p1_row_b;
  if (const drawn::Json* axes =
          editor.component.Get("variantAxes");
      axes && axes->IsArr()) {
    for (const drawn::Json& axis : axes->arr) {
      const std::string axis_id = axis.Text("id");
      std::vector<std::string> values;
      if (const drawn::Json* vals = axis.Get("values");
          vals && vals->IsArr())
        for (const drawn::Json& v : vals->arr)
          if (v.kind == drawn::Json::Kind::Str) values.push_back(v.str);
      if (axis_id.empty() || values.empty()) continue;
      std::string current = axis.Text("default", values.front());
      if (auto it = editor.variants.find(axis_id);
          it != editor.variants.end())
        current = it->second;
      p1_row_b.push_back(small_button(
          axis_id + ":" + current, false,
          [state, bump, axis_id, values] {
            drawn::DrawnEditor& ed = state->drawn_editor;
            std::string cur = values.front();
            if (auto it = ed.variants.find(axis_id);
                it != ed.variants.end())
              cur = it->second;
            std::size_t next = 0;
            for (std::size_t i = 0; i < values.size(); ++i)
              if (values[i] == cur)
                next = (i + 1) % values.size();
            ed.variants[axis_id] = values[next];
            bump();
          }));
    }
  }
  const std::string size_label =
      editor.preview_w > 0
          ? "尺寸 " +
                std::to_string(static_cast<int>(editor.preview_w)) +
                "x" +
                std::to_string(static_cast<int>(editor.preview_h))
          : "尺寸 设计";
  p1_row_b.push_back(small_button(
      size_label, editor.preview_w > 0, [state, bump] {
        drawn::DrawnEditor& ed = state->drawn_editor;
        const auto cur = ed.DesignSize();
        if (ed.preview_w <= 0) {
          ed.preview_w = cur.first * 1.5;
          ed.preview_h = cur.second;
        } else if (ed.preview_w > cur.first) {
          ed.preview_w = cur.first * 0.6;
          ed.preview_h = cur.second * 1.5;
        } else {
          ed.preview_w = 0;
          ed.preview_h = 0;
        }
        bump();
      }));
  if (p1_row_b.size() == 1)
    p1_row_b.push_back(Text("无变体轴")
                           .Style(Style(12.0F, p.text_secondary)));
  View p1_bar_b =
      Row(std::move(p1_row_b))
          .With(Frame{.height = kDrawnBarH},
                Padding(EdgeInsets{0.0F, 8.0F, 0.0F, 8.0F}),
                Spacing(6.0F),
                CrossAlign(CrossAxisAlignment::Center),
                Background{p.surface});

  // Canvas: actual evaluated scene + editing overlays (anchors of
  // the selected path layer, seed marker, slot/hit outlines).
  // PERF-A: capture only what paint reads.  Copying the whole
  // DrawnEditor deep-copied the library, every component and
  // up to 64 undo snapshots on every rebuild (every pointer
  // move during a drag).
  struct CanvasSnapshot {
    bool dark = false;
    bool loaded = false;
    bool brush_mode = false;
    double brush_size = 0.0;
    std::string symmetry;
    bool symmetry_axis_set = false;
    double symmetry_ax = 0.0;
    double symmetry_ay = 0.0;
    int symmetry_radial = 6;
    drawn::Tool tool = drawn::Tool::Select;
    std::string selected_layer;
    std::vector<drawn::Point> stroke_points;
    drawn::ReferenceImage reference;
    std::string reference_abs;
    bool has_selected = false;
    drawn::Json selected;  // selected layer only (anchors)
    bool has_bounds = false;
    drawn::Rect bounds;
  };
  CanvasSnapshot editor_snapshot;
  editor_snapshot.dark = editor.dark;
  editor_snapshot.loaded = editor.loaded;
  editor_snapshot.brush_mode = editor.brush_mode;
  editor_snapshot.brush_size = editor.brush_size;
  editor_snapshot.symmetry = editor.symmetry;
  editor_snapshot.symmetry_axis_set = editor.symmetry_axis_set;
  editor_snapshot.symmetry_ax = editor.symmetry_ax;
  editor_snapshot.symmetry_ay = editor.symmetry_ay;
  editor_snapshot.symmetry_radial = editor.symmetry_radial;
  editor_snapshot.tool = editor.tool;
  editor_snapshot.selected_layer = editor.selected_layer;
  editor_snapshot.stroke_points = editor.stroke_points;
  editor_snapshot.reference = editor.Reference();
  editor_snapshot.reference_abs = editor.ReferenceAbsPath();
  if (const drawn::Json* layer =
          editor.FindLayer(editor.selected_layer)) {
    editor_snapshot.has_selected = true;
    editor_snapshot.selected = *layer;
  }
  editor_snapshot.has_bounds = editor.LayerBounds(
      editor.selected_layer, &editor_snapshot.bounds);
  View canvas =
      Canvas([editor_snapshot, scene, options, state, p, bump,
              tasks](PaintContext& paint, Size size) {
        if ((std::abs(state->drawn_canvas_w - size.width) > 1.0F ||
             std::abs(state->drawn_canvas_h - size.height) > 1.0F) &&
            state->drawn_canvas_h > 0.0F &&
            !state->drawn_canvas_relayout_pending) {
          // Panel open/close resized the canvas after the
          // toolbar obstacles were computed from the stale
          // size; rebuild once (deferred out of paint) so the
          // pill re-clears the magnifier/handles.
          state->drawn_canvas_relayout_pending = true;
          tasks.Launch([state, bump]() -> Task<void> {
            co_await Delay(std::chrono::milliseconds(40));
            state->drawn_canvas_relayout_pending = false;
            bump();
          });
        }
        state->drawn_canvas_w = size.width;
        state->drawn_canvas_h = size.height;
        // Canvas backdrop vs design surface: darker surround,
        // lighter centred sheet (frame-board whitespace).
        paint.DrawRect(
            Rect{0.0F, 0.0F, size.width, size.height},
            editor_snapshot.dark ? Color::Rgb(14, 16, 22)
                                 : Color::Rgb(226, 230, 238));
        if (!editor_snapshot.loaded) {
          DrawCenteredText(paint,
                           Rect{0.0F, 0.0F, size.width, size.height},
                           "未打开库：在下方填目录并点「打开」", 14.0F,
                           p.text_secondary);
          return;
        }
        const double space_w = options.size_w > 0
                                   ? options.size_w
                                   : scene->design_w;
        const double space_h = options.size_h > 0
                                   ? options.size_h
                                   : scene->design_h;
        const drawn::PreviewFit eff = drawn::ApplyView(
            drawn::FitPreview(size.width, size.height, space_w,
                              space_h, kDrawnFitPad),
            state->drawn_view);
        const DrawnFit fit{static_cast<float>(eff.scale),
                           static_cast<float>(eff.ox),
                           static_cast<float>(eff.oy)};
        auto map_point = [&](double x, double y) {
          return Point{fit.ox + static_cast<float>(x) * fit.scale,
                       fit.oy + static_cast<float>(y) * fit.scale};
        };
        // Grid every 10 design units inside the design box.
        if (state->drawn_snap) {
          StrokeStyle grid_stroke;
          grid_stroke.width = 0.5F;
          const Color grid = editor_snapshot.dark
                                 ? Color::Rgb(45, 52, 66)
                                 : Color::Rgb(222, 228, 236);
          Path grid_path;
          for (double gx = 0; gx <= space_w; gx += 10.0) {
            grid_path.MoveTo(map_point(gx, 0));
            grid_path.LineTo(map_point(gx, space_h));
          }
          for (double gy = 0; gy <= space_h; gy += 10.0) {
            grid_path.MoveTo(map_point(0, gy));
            grid_path.LineTo(map_point(space_w, gy));
          }
          paint.StrokePath(grid_path, Brush(grid), grid_stroke);
        }
        paint.DrawRect(
            Rect{fit.ox, fit.oy,
                 static_cast<float>(space_w) * fit.scale,
                 static_cast<float>(space_h) * fit.scale},
            editor_snapshot.dark ? Color::Rgb(28, 32, 42)
                                 : Color::Rgb(255, 255, 255),
            CornerRadii{4.0F});
        StrokeStyle bounds_stroke;
        bounds_stroke.width = 1.0F;
        bounds_stroke.dash_pattern = {5.0F, 4.0F};
        paint.DrawBorder(
            Rect{fit.ox, fit.oy,
                 static_cast<float>(space_w) * fit.scale,
                 static_cast<float>(space_h) * fit.scale},
            p.muted, bounds_stroke, CornerRadii{2.0F});
        // C5 reference image: bottom tracing layer, under the
        // onion skin and every model layer.  Editor-side only;
        // it is not part of the scene/export.
        {
          const drawn::ReferenceImage ref =
              editor_snapshot.reference;
          if (ref.present && ref.visible) {
            const std::string& abs =
                editor_snapshot.reference_abs;
            if (state->drawn_ref_cache_path != abs) {
              state->drawn_ref_cache_path = abs;
              state->drawn_ref_asset = ImageAsset{};
              try {
                state->drawn_ref_asset =
                    ImageAsset::FromFile(File(abs));
              } catch (...) {
                // Missing/corrupt file: draw the frame only;
                // the panel status names the path.
              }
            }
            const Point tl = map_point(ref.offset_x, ref.offset_y);
            const Rect dest{tl.x, tl.y,
                            static_cast<float>(ref.image_w *
                                               ref.scale) *
                                fit.scale,
                            static_cast<float>(ref.image_h *
                                               ref.scale) *
                                fit.scale};
            if (state->drawn_ref_asset.PixelWidth() > 0)
              paint.DrawImage(state->drawn_ref_asset, dest,
                              ImageSampling::Linear,
                              static_cast<float>(ref.opacity));
            if (!ref.locked) {
              StrokeStyle ref_stroke;
              ref_stroke.width = 1.5F;
              ref_stroke.dash_pattern = {6.0F, 4.0F};
              paint.DrawBorder(dest, Color::Rgb(236, 72, 153),
                               ref_stroke, CornerRadii{2.0F});
            }
          }
        }
        if (state->drawn_onion) {
          // Onion skin: previous frame red, next frame green,
          // both low-alpha under the current frame.
          drawn::EvalOptions prev = options;
          prev.progress = std::max(0.0, options.progress - 0.25);
          prev.progress_set = true;
          DrawSceneCmds(paint, *scene, prev,
                        Rect{0.0F, 0.0F, size.width, size.height},
                        static_cast<float>(kDrawnFitPad),
                        state->drawn_view, 0xFFE53935LL,
                        &state->drawn_eval_caches[1]);
          drawn::EvalOptions next = options;
          next.progress = std::min(1.0, options.progress + 0.25);
          next.progress_set = true;
          DrawSceneCmds(paint, *scene, next,
                        Rect{0.0F, 0.0F, size.width, size.height},
                        static_cast<float>(kDrawnFitPad),
                        state->drawn_view, 0xFF43A047LL,
                        &state->drawn_eval_caches[2]);
        }
        DrawSceneCmds(paint, *scene, options,
                      Rect{0.0F, 0.0F, size.width, size.height},
                      static_cast<float>(kDrawnFitPad),
                      state->drawn_view, 0,
                      &state->drawn_eval_caches[0]);
        // Alignment guides from node dragging.
        StrokeStyle guide_stroke;
        guide_stroke.width = 1.0F;
        if (state->drawn_guide_x > -1e8)
          paint.DrawLine(map_point(state->drawn_guide_x, 0),
                         map_point(state->drawn_guide_x, space_h),
                         p.designer_red, guide_stroke);
        if (state->drawn_guide_y > -1e8)
          paint.DrawLine(map_point(0, state->drawn_guide_y),
                         map_point(space_w, state->drawn_guide_y),
                         p.designer_red, guide_stroke);
        // Slot outlines for text layers.
        if (const drawn::Json* layers =
                scene->component.Get("layers");
            layers && layers->IsArr()) {
          for (const drawn::Json& layer : layers->arr) {
            if (layer.Text("kind") != "text") continue;
            const drawn::Json* rect = layer.Get("rect");
            if (!rect || !rect->IsArr() || rect->arr.size() < 4)
              continue;
            const Point origin =
                map_point(rect->arr[0].num, rect->arr[1].num);
            StrokeStyle slot_stroke;
            slot_stroke.width = 1.0F;
            slot_stroke.dash_pattern = {4.0F, 3.0F};
            paint.DrawBorder(
                Rect{origin.x, origin.y,
                     static_cast<float>(rect->arr[2].num) * fit.scale,
                     static_cast<float>(rect->arr[3].num) *
                         fit.scale},
                p.primary, slot_stroke, CornerRadii{2.0F});
          }
        }
        // Live freehand stroke preview (brush mode draws at
        // the brush size so the stamp width is visible).
        if (editor_snapshot.stroke_points.size() >= 2) {
          StrokeStyle stroke_style;
          stroke_style.width =
              editor_snapshot.brush_mode
                  ? std::max(2.0F,
                             static_cast<float>(
                                 editor_snapshot.brush_size) *
                                 fit.scale)
                  : 2.0F;
          stroke_style.cap = StrokeCap::Round;
          stroke_style.join = StrokeJoin::Round;
          Path stroke_path;
          stroke_path.MoveTo(map_point(
              editor_snapshot.stroke_points.front().x,
              editor_snapshot.stroke_points.front().y));
          for (std::size_t i = 1;
               i < editor_snapshot.stroke_points.size(); ++i) {
            const auto& b = editor_snapshot.stroke_points[i];
            stroke_path.LineTo(map_point(b.x, b.y));
          }
          paint.StrokePath(stroke_path, Brush(p.primary),
                           stroke_style);
        }
        // C3 symmetry axis + mirrored live preview.
        if (editor_snapshot.symmetry != "off") {
          const double ax = editor_snapshot.symmetry_axis_set
                                ? editor_snapshot.symmetry_ax
                                : space_w / 2.0;
          const double ay = editor_snapshot.symmetry_axis_set
                                ? editor_snapshot.symmetry_ay
                                : space_h / 2.0;
          StrokeStyle axis_stroke;
          axis_stroke.width = 1.2F;
          axis_stroke.dash_pattern = {6.0F, 4.0F};
          const Color pink = Color::Rgb(236, 72, 153);
          if (editor_snapshot.symmetry != "horizontal")
            paint.DrawLine(map_point(ax, 0), map_point(ax, space_h),
                           pink, axis_stroke);
          if (editor_snapshot.symmetry != "vertical")
            paint.DrawLine(map_point(0, ay), map_point(space_w, ay),
                           pink, axis_stroke);
          paint.DrawCircle(map_point(ax, ay), 5.0F, pink);
          if (editor_snapshot.stroke_points.size() >= 2) {
            StrokeStyle mirror_style;
            mirror_style.width = 2.0F;
            mirror_style.cap = StrokeCap::Round;
            mirror_style.join = StrokeJoin::Round;
            const std::size_t copies = drawn::MirrorPoint(
                editor_snapshot.stroke_points.front(),
                editor_snapshot.symmetry, ax, ay,
                editor_snapshot.symmetry_radial).size();
            for (std::size_t copy = 0; copy < copies; ++copy) {
              Path mirror_path;
              for (std::size_t i = 0;
                   i < editor_snapshot.stroke_points.size(); ++i) {
                const auto m = drawn::MirrorPoint(
                    editor_snapshot.stroke_points[i],
                    editor_snapshot.symmetry, ax, ay,
                    editor_snapshot.symmetry_radial)[copy];
                if (i == 0)
                  mirror_path.MoveTo(map_point(m.x, m.y));
                else
                  mirror_path.LineTo(map_point(m.x, m.y));
              }
              paint.StrokePath(mirror_path, Brush(pink),
                               mirror_style);
            }
          }
        }
        // Anchors of the selected path layer.
        if (const drawn::Json* layer =
                editor_snapshot.has_selected
                    ? &editor_snapshot.selected
                    : nullptr;
            layer && layer->Get("shape")) {
          if (const drawn::Json* anchors =
                  layer->Get("shape")->Get("anchors");
              anchors && anchors->IsArr()) {
            // C2 bezier handles: lines anchor->handle + dots.
            if (const drawn::Json* handles =
                    layer->Get("shape")->Get("handles");
                handles && handles->IsArr() &&
                handles->arr.size() == anchors->arr.size()) {
              StrokeStyle handle_stroke;
              handle_stroke.width = 1.0F;
              for (std::size_t i = 0; i < anchors->arr.size();
                   ++i) {
                const drawn::Json& anchor = anchors->arr[i];
                const drawn::Json& h = handles->arr[i];
                if (!anchor.IsArr() || anchor.arr.size() < 2 ||
                    !h.IsArr() || h.arr.size() < 2)
                  continue;
                const Point apt = map_point(anchor.arr[0].num,
                                            anchor.arr[1].num);
                for (int w = 0; w < 2; ++w) {
                  const drawn::Json& hp = h.arr[w];
                  if (!hp.IsArr() || hp.arr.size() < 2) continue;
                  const Point hpt =
                      map_point(hp.arr[0].num, hp.arr[1].num);
                  if (std::hypot(hpt.x - apt.x,
                                 hpt.y - apt.y) < 1.0F)
                    continue;
                  paint.DrawLine(apt, hpt, p.primary,
                                 handle_stroke);
                  paint.DrawCircle(hpt, 3.5F, p.primary);
                  paint.DrawCircle(hpt, 1.8F,
                                   Color::Rgb(255, 255, 255));
                }
              }
            }
            for (const drawn::Json& anchor : anchors->arr) {
              if (!anchor.IsArr() || anchor.arr.size() < 2) continue;
              const Point pt =
                  map_point(anchor.arr[0].num, anchor.arr[1].num);
              paint.DrawCircle(pt, 4.0F, p.designer_red);
              paint.DrawCircle(pt, 2.0F, Color::Rgb(255, 255, 255));
            }
          }
        }
        // Seed marker from the first keyframe.
        if (const drawn::Json* animations =
                scene->component.Get("animations");
            animations && animations->IsArr() &&
            !animations->arr.empty()) {
          if (const drawn::Json* keyframes =
                  animations->arr.front().Get("keyframes");
              keyframes && keyframes->IsArr() &&
              !keyframes->arr.empty()) {
            if (const drawn::Json* kf_layers =
                    keyframes->arr.front().Get("layers");
                kf_layers && kf_layers->IsObj()) {
              for (const auto& [layer_id, entry] : kf_layers->obj) {
                (void)layer_id;
                const drawn::Json* seed = entry.Get("seed");
                if (!seed || !seed->IsArr() || seed->arr.size() < 2)
                  continue;
                const Point pt =
                    map_point(seed->arr[0].num, seed->arr[1].num);
                StrokeStyle seed_stroke;
                seed_stroke.width = 1.5F;
                paint.DrawArc(pt, 7.0F, 0.0F, 6.2831855F,
                              p.designer_red, seed_stroke);
                paint.DrawCircle(pt, 2.0F, p.designer_red);
              }
            }
          }
        }
        // Transform box for the selected layer (Select/Move):
        // bbox + corner scale handles + rotate handle above.
        if ((editor_snapshot.tool == drawn::Tool::Select ||
             editor_snapshot.tool == drawn::Tool::Move) &&
            !editor_snapshot.selected_layer.empty()) {
          const drawn::Rect lb = editor_snapshot.bounds;
          if (editor_snapshot.has_bounds) {
            const Color pink = Color::Rgb(236, 72, 153);
            const Point tl = map_point(lb.x, lb.y);
            const Point br = map_point(lb.x + lb.w, lb.y + lb.h);
            StrokeStyle box_stroke;
            box_stroke.width = 1.5F;
            paint.DrawBorder(
                Rect{tl.x, tl.y, br.x - tl.x, br.y - tl.y}, pink,
                box_stroke, CornerRadii{2.0F});
            const Point corners[4] = {
                tl, {br.x, tl.y}, {tl.x, br.y}, br};
            for (const Point c : corners) {
              paint.DrawRect(Rect{c.x - 5.0F, c.y - 5.0F, 10.0F,
                                  10.0F},
                             Color::Rgb(255, 255, 255),
                             CornerRadii{2.0F});
              paint.DrawBorder(Rect{c.x - 5.0F, c.y - 5.0F, 10.0F,
                                    10.0F},
                               pink, box_stroke, CornerRadii{2.0F});
            }
            const Point rot{(tl.x + br.x) / 2.0F, tl.y - 26.0F};
            paint.DrawLine(Point{rot.x, tl.y}, rot, pink,
                           box_stroke);
            paint.DrawCircle(rot, 6.0F, pink);
            paint.DrawCircle(rot, 2.5F, Color::Rgb(255, 255, 255));
          }
        }
        // Lasso polyline in progress.
        if (state->drawn_lasso.size() >= 2) {
          StrokeStyle lasso_stroke;
          lasso_stroke.width = 1.5F;
          lasso_stroke.dash_pattern = {5.0F, 4.0F};
          const Color pink = Color::Rgb(236, 72, 153);
          for (std::size_t i = 1; i < state->drawn_lasso.size();
               ++i)
            paint.DrawLine(
                map_point(state->drawn_lasso[i - 1].x,
                          state->drawn_lasso[i - 1].y),
                map_point(state->drawn_lasso[i].x,
                          state->drawn_lasso[i].y),
                pink, lasso_stroke);
        }
      })
          .With(Grow(), Semantics{.label = "绘制画布"})
          .Key("drawn-canvas");
  // No DragGesture on this layer: with minimum_distance=0 it
  // won the gesture arena on Down and Pointer Move was then
  // canceled, so select-drag / pen-handle / freehand strokes
  // never moved on device (Down worked, anchors landed, handles
  // stayed put; judge package 2b58bda6, Key alone did not fix
  // it).  The DragEvents handlers only calibrated the canvas
  // origin, which OriginProbeLayout already measures every
  // layout pass before any touch can land (PointerEvent carries
  // window position only, so Down cannot calibrate further);
  // the -1 fallback below covers only the pre-first-measure
  // frame.  Pinch is manual Pointer tracking, unaffected.
  // Stable Key on the gesture layer (and canvas/toolbar):
  // bump() rebuilds the page on Down/Move, and without a key
  // the retained node identity changes mid-gesture, which
  // dropped Pointer Move on device (pen handle / freehand
  // drag dead while Down worked).  Overlay child count/shape
  // is also kept constant during gestures.
  char coord_label[96];
  std::snprintf(coord_label, sizeof(coord_label),
                "绘制点选 坐标 %.0f,%.0f", state->drawn_pointer_x,
                state->drawn_pointer_y);
  View gesture_layer =
      Column{Row{}.With(Grow())}
          .With(Grow(), CrossAlign(CrossAxisAlignment::Stretch),
                Semantics{.label = coord_label})
          .Key("drawn-gesture")
          .On<ViewEvents::Pointer>(
              [state, bump, drawn_text, callbacks, tasks,
               drawn_text_focus](const PointerEvent& event) {
                drawn::DrawnEditor& ed = state->drawn_editor;
                if (!ed.loaded) return;
                if (event.type == PointerEventType::Down) {
                  char buf[256];
                  std::snprintf(
                      buf, sizeof(buf),
                      "touchprobe drawn ptr=%.1f,%.1f origin=%.1f,%.1f "
                      "win=%.1fx%.1f canvas=%.1fx%.1f",
                      event.position.x, event.position.y,
                      state->drawn_origin_x, state->drawn_origin_y,
                      state->window_w, state->window_h,
                      state->drawn_canvas_w, state->drawn_canvas_h);
                  Probe(callbacks, buf);
                }
                const auto design = ed.DesignSize();
                const float canvas_w =
                    state->drawn_canvas_w > 0 ? state->drawn_canvas_w
                                              : 411.0F;
                const float canvas_h =
                    state->drawn_canvas_h > 0 ? state->drawn_canvas_h
                                              : 300.0F;
                const drawn::EvalOptions opts = ed.Options();
                const double space_w =
                    opts.size_w > 0 ? opts.size_w : design.first;
                const double space_h =
                    opts.size_h > 0 ? opts.size_h : design.second;
                const drawn::PreviewFit eff = drawn::ApplyView(
                    drawn::FitPreview(canvas_w, canvas_h, space_w,
                                      space_h, kDrawnFitPad),
                    state->drawn_view);
                const DrawnFit fit{static_cast<float>(eff.scale),
                                   static_cast<float>(eff.ox),
                                   static_cast<float>(eff.oy)};
                // Tools edit design units; map preview space back.
                // Pointer position is window space: subtract the
                // measured canvas origin (bars + safe-area inset),
                // not a hand-summed bar height.
                const float origin_x =
                    state->drawn_origin_x >= 0
                        ? state->drawn_origin_x
                        : 0.0F;
                const float origin_y =
                    state->drawn_origin_y >= 0
                        ? state->drawn_origin_y
                        : kDrawnTopH;
                // Manual two-pointer pinch zoom+pan (C1).  A
                // TransformGesture here stole the single pointer
                // and canceled freehand strokes (device
                // 2026-12-26), so pinch is tracked from Pointer
                // events by pointer_id instead.
                {
                  const float lx = event.position.x - origin_x;
                  const float ly = event.position.y - origin_y;
                  if (event.type == PointerEventType::Up ||
                      event.type == PointerEventType::Cancel) {
                    state->drawn_pointers.erase(event.pointer_id);
                  } else {
                    state->drawn_pointers[event.pointer_id] = {lx, ly};
                  }
                  if (state->drawn_pointers.size() >= 2) {
                    ed.CancelStroke();
                    auto it = state->drawn_pointers.begin();
                    const auto p1 = it->second;
                    const auto p2 = (++it)->second;
                    const double cx = (p1.first + p2.first) / 2.0;
                    const double cy = (p1.second + p2.second) / 2.0;
                    const double dist = std::hypot(
                        p1.first - p2.first, p1.second - p2.second);
                    if (state->drawn_pinch_dist > 0.0 && dist > 0.0) {
                      const drawn::PreviewFit base =
                          drawn::FitPreview(canvas_w, canvas_h,
                                            space_w, space_h, kDrawnFitPad);
                      drawn::ZoomView(
                          &state->drawn_view, base, cx, cy,
                          dist / state->drawn_pinch_dist);
                      drawn::PanView(&state->drawn_view,
                                     cx - state->drawn_pinch_cx,
                                     cy - state->drawn_pinch_cy);
                    }
                    state->drawn_pinch_dist = dist;
                    state->drawn_pinch_cx = cx;
                    state->drawn_pinch_cy = cy;
                    bump();
                    return;
                  }
                  state->drawn_pinch_dist = 0.0;
                }
                const double x =
                    (event.position.x - origin_x - fit.ox) /
                    fit.scale * design.first / space_w;
                const double y =
                    (event.position.y - origin_y - fit.oy) /
                    fit.scale * design.second / space_h;
                // C1 snap: grid 5 units for placement tools
                // (freehand keeps raw points); node drag also
                // guide-snaps to sibling anchors within 3.
                double sx = x;
                double sy = y;
                if ((ed.tool == drawn::Tool::Pen ||
                     ed.tool == drawn::Tool::NodeEdit ||
                     ed.tool == drawn::Tool::RoundRect ||
                     ed.tool == drawn::Tool::Seed) &&
                    state->drawn_snap) {
                  sx = drawn::SnapValue(x, 5.0);
                  sy = drawn::SnapValue(y, 5.0);
                }
                if (ed.tool == drawn::Tool::NodeEdit &&
                    state->drawn_drag_anchor >= 0 &&
                    event.type == PointerEventType::Move) {
                  std::vector<double> cand_x;
                  std::vector<double> cand_y;
                  if (const drawn::Json* layer =
                          ed.FindLayer(ed.selected_layer);
                      layer && layer->Get("shape")) {
                    if (const drawn::Json* anchors =
                            layer->Get("shape")->Get("anchors");
                        anchors && anchors->IsArr()) {
                      for (std::size_t i = 0;
                           i < anchors->arr.size(); ++i) {
                        if (static_cast<int>(i) ==
                                state->drawn_drag_anchor ||
                            !anchors->arr[i].IsArr() ||
                            anchors->arr[i].arr.size() < 2)
                          continue;
                        cand_x.push_back(
                            anchors->arr[i].arr[0].num);
                        cand_y.push_back(
                            anchors->arr[i].arr[1].num);
                      }
                    }
                  }
                  bool hit_x = false;
                  bool hit_y = false;
                  sx = drawn::GuideSnap(sx, cand_x, 3.0, &hit_x);
                  sy = drawn::GuideSnap(sy, cand_y, 3.0, &hit_y);
                  state->drawn_guide_x = hit_x ? sx : -1e9;
                  state->drawn_guide_y = hit_y ? sy : -1e9;
                }
                if (event.type == PointerEventType::Up ||
                    event.type == PointerEventType::Cancel) {
                  state->drawn_guide_x = -1e9;
                  state->drawn_guide_y = -1e9;
                }
                // Pointer readout (design units) for the
                // magnifier/coordinate chip; recorded for every
                // tool before dispatch.
                state->drawn_pointer_x = x;
                state->drawn_pointer_y = y;
                state->drawn_pointer_down =
                    event.type == PointerEventType::Down ||
                    event.type == PointerEventType::Move;
                std::string error;
                if (ed.tool == drawn::Tool::Eyedropper) {
                  // C4 eyedropper: magnifier follows the drag,
                  // release samples and applies to the style
                  // panel target (fill/stroke/ink).
                  state->drawn_show_magnifier = true;
                  if (event.type == PointerEventType::Up) {
                    long long sampled = 0;
                    if (ed.ApplySampledColor(
                            x, y, state->drawn_style_target,
                            &error) &&
                        ed.SampleColorAt(x, y, &sampled))
                      Probe(callbacks,
                            "drawn_eyedropper " +
                                drawn::ArgbToHex(sampled) + " " +
                                state->drawn_style_target);
                    else
                      ed.SetMessage(
                          error.empty() ? "此处无颜色可取" : error,
                          true);
                  }
                  bump();
                  return;
                }
                if (ed.tool == drawn::Tool::Select ||
                    ed.tool == drawn::Tool::Move ||
                    ed.tool == drawn::Tool::Eraser ||
                    ed.tool == drawn::Tool::Lasso ||
                    ed.tool == drawn::Tool::Fill) {
                  if (ed.tool == drawn::Tool::Eraser) {
                    if (event.type == PointerEventType::Down) {
                      ed.EraserAt(x, y, &error);
                      Probe(callbacks, "drawn_eraser " +
                                           ed.selected_layer);
                    }
                    bump();
                    return;
                  }
                  if (ed.tool == drawn::Tool::Fill) {
                    if (event.type == PointerEventType::Down)
                      ed.FillAt(x, y, &error);
                    bump();
                    return;
                  }
                  if (ed.tool == drawn::Tool::Lasso) {
                    if (event.type == PointerEventType::Down) {
                      state->drawn_lasso = {{x, y}};
                      state->drawn_sel_mode = 5;
                    } else if (event.type ==
                                   PointerEventType::Move &&
                               state->drawn_sel_mode == 5) {
                      state->drawn_lasso.push_back({x, y});
                    } else if (event.type == PointerEventType::Up &&
                               state->drawn_sel_mode == 5) {
                      state->drawn_lasso.push_back({x, y});
                      ed.LassoSelect(state->drawn_lasso);
                      state->drawn_lasso.clear();
                      state->drawn_sel_mode = 0;
                    } else if (event.type ==
                               PointerEventType::Cancel) {
                      state->drawn_lasso.clear();
                      state->drawn_sel_mode = 0;
                    }
                    bump();
                    return;
                  }
                  // Select / Move: transform handles first, then
                  // layer hit (drag moves it), Move tool on empty
                  // space pans the canvas.  Select never creates
                  // strokes.  Undo coalesces to the Down snapshot:
                  // first Move pushes, later Moves pop their own.
                  if (event.type == PointerEventType::Down) {
                    state->drawn_sel_mode = 0;
                    // C3: grab near the symmetry axis drags it.
                    if (ed.symmetry != "off") {
                      const double ax = ed.symmetry_axis_set
                                            ? ed.symmetry_ax
                                            : design.first / 2.0;
                      const double ay = ed.symmetry_axis_set
                                            ? ed.symmetry_ay
                                            : design.second / 2.0;
                      const double atol = 14.0 / fit.scale;
                      if ((ed.symmetry != "horizontal" &&
                           std::abs(x - ax) <= atol) ||
                          (ed.symmetry != "vertical" &&
                           std::abs(y - ay) <= atol)) {
                        state->drawn_sel_mode = 6;
                        ed.symmetry_axis_set = true;
                        ed.symmetry_ax = ax;
                        ed.symmetry_ay = ay;
                        bump();
                        return;
                      }
                    }
                    state->drawn_drag_undo_started = false;
                    state->drawn_drag_last_x = x;
                    state->drawn_drag_last_y = y;
                    drawn::Rect lb;
                    const double tol = 16.0 / fit.scale;
                    bool on_handle = false;
                    if (!ed.selected_layer.empty() &&
                        ed.LayerBounds(ed.selected_layer, &lb)) {
                      const double cx = lb.x + lb.w / 2.0;
                      const double cy = lb.y + lb.h / 2.0;
                      const double rot_y = lb.y - 26.0 / fit.scale;
                      if (std::hypot(x - cx, y - rot_y) <= tol) {
                        state->drawn_sel_mode = 3;
                        on_handle = true;
                      } else {
                        const double corners[4][2] = {
                            {lb.x, lb.y},
                            {lb.x + lb.w, lb.y},
                            {lb.x, lb.y + lb.h},
                            {lb.x + lb.w, lb.y + lb.h}};
                        for (const auto& c : corners)
                          if (std::hypot(x - c[0], y - c[1]) <=
                              tol) {
                            state->drawn_sel_mode = 2;
                            on_handle = true;
                          }
                      }
                      if (on_handle) {
                        state->drawn_drag_layer =
                            ed.selected_layer;
                        state->drawn_drag_cx = cx;
                        state->drawn_drag_cy = cy;
                        state->drawn_drag_last_dist =
                            std::max(1.0, std::hypot(x - cx, y - cy));
                        state->drawn_drag_last_angle =
                            std::atan2(y - cy, x - cx);
                      }
                    }
                    if (!on_handle) {
                      const std::string hit =
                          ed.SelectLayerAt(x, y);
                      if (!hit.empty()) {
                        state->drawn_sel_mode = 1;
                        state->drawn_drag_layer = hit;
                        for (const drawn::LayerInfo& info :
                             ed.Layers())
                          if (info.id == hit && info.kind == "text") {
                            drawn_text =
                                TextEditingValue::FromText(
                                    ed.SelectedTextDefault());
                            // Double-tap a text layer edits it.
                            const long long now_ms =
                                std::chrono::duration_cast<
                                    std::chrono::milliseconds>(
                                    std::chrono::steady_clock::now()
                                        .time_since_epoch())
                                    .count();
                            if (state->drawn_last_tap_layer ==
                                    hit &&
                                now_ms - state->drawn_last_tap_ms <
                                    450) {
                              state->drawn_text_editing = true;
                              tasks.Launch(
                                  [state, drawn_text_focus]() -> Task<void> {
                                    for (int wait_ms :
                                         {150, 400, 900}) {
                                      co_await Delay(
                                          std::chrono::
                                              milliseconds(
                                                  wait_ms));
                                      if (drawn_text_focus
                                              .RequestFocus(true))
                                        break;
                                    }
                                  });
                            }
                            state->drawn_last_tap_ms = now_ms;
                            state->drawn_last_tap_layer = hit;
                          }
                      } else if (ed.Reference().present &&
                                 ed.Reference().visible &&
                                 !ed.Reference().locked &&
                                 x >= ed.ReferenceRect().x &&
                                 x <= ed.ReferenceRect().x +
                                          ed.ReferenceRect().w &&
                                 y >= ed.ReferenceRect().y &&
                                 y <= ed.ReferenceRect().y +
                                          ed.ReferenceRect().h) {
                        // C5: unlocked reference drags to align
                        // (locked reference never moves; strokes
                        // and layer drags are unaffected).
                        state->drawn_sel_mode = 7;
                        state->drawn_drag_last_x = x;
                        state->drawn_drag_last_y = y;
                        Probe(callbacks,
                              "drawn_reference_drag_begin");
                      } else if (ed.tool == drawn::Tool::Move) {
                        state->drawn_sel_mode = 4;
                        state->drawn_drag_last_x =
                            event.position.x - origin_x;
                        state->drawn_drag_last_y =
                            event.position.y - origin_y;
                      }
                    }
                    Probe(callbacks,
                          "drawn_select " + ed.selected_layer +
                              " mode=" +
                              std::to_string(state->drawn_sel_mode));
                  } else if (event.type ==
                                 PointerEventType::Move &&
                             state->drawn_sel_mode == 6) {
                    if (ed.symmetry != "horizontal")
                      ed.symmetry_ax = x;
                    if (ed.symmetry != "vertical")
                      ed.symmetry_ay = y;
                    bump();
                    return;
                  } else if (event.type ==
                                 PointerEventType::Move &&
                             state->drawn_sel_mode != 0) {
                    if (state->drawn_sel_mode == 7) {
                      ed.MoveReferenceBy(
                          x - state->drawn_drag_last_x,
                          y - state->drawn_drag_last_y);
                      state->drawn_drag_last_x = x;
                      state->drawn_drag_last_y = y;
                    } else if (state->drawn_sel_mode == 4) {
                      const double lx = event.position.x - origin_x;
                      const double ly = event.position.y - origin_y;
                      drawn::PanView(
                          &state->drawn_view,
                          lx - state->drawn_drag_last_x,
                          ly - state->drawn_drag_last_y);
                      state->drawn_drag_last_x = lx;
                      state->drawn_drag_last_y = ly;
                    } else {
                      if (!state->drawn_drag_undo_started) {
                        state->drawn_drag_undo_base =
                            ed.undo_stack.size();
                        state->drawn_drag_undo_started = true;
                      }
                      const std::size_t undo_n =
                          ed.undo_stack.size();
                      if (state->drawn_sel_mode == 1) {
                        ed.MoveLayer(state->drawn_drag_layer,
                                     x - state->drawn_drag_last_x,
                                     y - state->drawn_drag_last_y,
                                     &error);
                      } else if (state->drawn_sel_mode == 2) {
                        const double dist = std::max(
                            1.0, std::hypot(x - state->drawn_drag_cx,
                                            y - state->drawn_drag_cy));
                        const double ratio =
                            dist / state->drawn_drag_last_dist;
                        ed.TransformLayer(
                            state->drawn_drag_layer,
                            state->drawn_drag_cx,
                            state->drawn_drag_cy, ratio, ratio, 0.0,
                            &error);
                        state->drawn_drag_last_dist = dist;
                      } else if (state->drawn_sel_mode == 3) {
                        const double angle =
                            std::atan2(y - state->drawn_drag_cy,
                                       x - state->drawn_drag_cx);
                        const double deg =
                            (angle - state->drawn_drag_last_angle) *
                            180.0 / 3.14159265358979;
                        ed.TransformLayer(
                            state->drawn_drag_layer,
                            state->drawn_drag_cx,
                            state->drawn_drag_cy, 1.0, 1.0, deg,
                            &error);
                        state->drawn_drag_last_angle = angle;
                      }
                      // Keep only the first Move's snapshot.
                      if (ed.undo_stack.size() > undo_n &&
                          undo_n > state->drawn_drag_undo_base)
                        ed.undo_stack.pop_back();
                      state->drawn_drag_last_x = x;
                      state->drawn_drag_last_y = y;
                    }
                  } else if (event.type == PointerEventType::Up ||
                             event.type ==
                                 PointerEventType::Cancel) {
                    if (state->drawn_sel_mode == 7) {
                      char buf[128];
                      std::snprintf(
                          buf, sizeof(buf),
                          "drawn_reference_move offset=%.1f,%.1f",
                          ed.Reference().offset_x,
                          ed.Reference().offset_y);
                      Probe(callbacks, buf);
                    }
                    state->drawn_sel_mode = 0;
                    state->drawn_drag_layer.clear();
                  }
                  bump();
                  return;
                }
                if (ed.tool == drawn::Tool::Freehand) {
                  const double now_ms =
                      std::chrono::duration<double, std::milli>(
                          std::chrono::steady_clock::now()
                              .time_since_epoch())
                          .count();
                  // Real platform pressure/size/tilt (0 =
                  // unreported).  Brush width follows the
                  // resolved pressure; unreported pressure
                  // falls back to a full press, named in the
                  // probe instead of silently staying 1.
                  bool pressure_fallback = false;
                  const double pressure =
                      drawn::ResolvePointerPressure(
                          event.pressure, &pressure_fallback);
                  const bool probe_pressure =
                      event.type == PointerEventType::Down ||
                      event.type == PointerEventType::Up ||
                      std::abs(event.pressure -
                               state->drawn_pointer_pressure) >=
                          0.05;
                  state->drawn_pointer_pressure = event.pressure;
                  state->drawn_pointer_size = event.size;
                  state->drawn_pointer_tilt_x = event.tilt_x;
                  state->drawn_pointer_tilt_y = event.tilt_y;
                  state->drawn_pointer_pressure_fallback =
                      pressure_fallback;
                  if (probe_pressure) {
                    char buf[192];
                    std::snprintf(
                        buf, sizeof(buf),
                        "drawn_pointer_pressure p=%.3f "
                        "resolved=%.3f size=%.3f "
                        "tilt=%.3f,%.3f fallback=%d kind=%d",
                        static_cast<double>(event.pressure),
                        pressure,
                        static_cast<double>(event.size),
                        static_cast<double>(event.tilt_x),
                        static_cast<double>(event.tilt_y),
                        pressure_fallback ? 1 : 0,
                        static_cast<int>(event.device_kind));
                    Probe(callbacks, buf);
                  }
                  if (event.type == PointerEventType::Down) {
                    Probe(callbacks, "drawn_stroke_begin");
                    ed.BeginStrokeAt(x, y, now_ms, pressure);
                  }
                  else if (event.type == PointerEventType::Move)
                    ed.AddStrokePointAt(x, y, now_ms, pressure);
                  else if (event.type == PointerEventType::Up) {
                    ed.AddStrokePointAt(x, y, now_ms, pressure);
                    const bool ok = ed.EndStroke(&error);
                    Probe(callbacks,
                          std::string("drawn_stroke_end ") +
                              (ok ? "ok" : error));
                    if (ok && ed.history_truncated > 0)
                      Probe(callbacks,
                            "drawn_history_truncated " +
                                std::to_string(
                                    ed.history_truncated));
                  } else if (event.type ==
                             PointerEventType::Cancel)
                    ed.CancelStroke();
                  bump();
                  return;
                }
                if (ed.tool == drawn::Tool::Pen) {
                  // C2 pen: press drops an anchor, drag shapes
                  // its symmetric bezier handles.
                  if (event.type == PointerEventType::Down) {
                    state->drawn_pen_anchor =
                        ed.BeginPenAnchor(sx, sy, &error);
                    state->drawn_sel_anchor =
                        state->drawn_pen_anchor;
                    Probe(callbacks,
                          "drawn_pen_begin " +
                              std::to_string(
                                  state->drawn_pen_anchor));
                  } else if (event.type ==
                                 PointerEventType::Move &&
                             state->drawn_pen_anchor >= 0) {
                    ed.DragPenHandle(state->drawn_pen_anchor, x,
                                     y, &error);
                  } else if (event.type ==
                                 PointerEventType::Up ||
                             event.type ==
                                 PointerEventType::Cancel) {
                    state->drawn_pen_anchor = -1;
                  }
                  bump();
                  return;
                }
                if (ed.tool == drawn::Tool::NodeEdit) {
                  if (event.type == PointerEventType::Down) {
                    if (state->drawn_node_mode == 1) {
                      ed.InsertAnchor(sx, sy, &error);
                    } else if (state->drawn_node_mode == 2) {
                      const int idx = ed.NearestAnchor(x, y, 18.0);
                      if (idx >= 0) ed.DeleteAnchor(idx, &error);
                    } else {
                      // C2: handles win over anchors when both
                      // are in reach.
                      int h_index = -1;
                      int h_which = -1;
                      if (ed.NearestHandle(x, y, 18.0, &h_index,
                                           &h_which)) {
                        state->drawn_drag_anchor = h_index;
                        state->drawn_drag_handle = h_which;
                        state->drawn_sel_anchor = h_index;
                        ed.SetAnchorHandle(h_index, h_which, x, y,
                                           &error);
                      } else {
                        state->drawn_drag_anchor =
                            ed.NearestAnchor(x, y, 18.0);
                        state->drawn_drag_handle = -1;
                        state->drawn_sel_anchor =
                            state->drawn_drag_anchor;
                        if (state->drawn_drag_anchor >= 0)
                          ed.MoveAnchor(state->drawn_drag_anchor,
                                        sx, sy, &error);
                      }
                    }
                  } else if (event.type ==
                                 PointerEventType::Move &&
                             state->drawn_drag_anchor >= 0) {
                    // Drag without spamming undo: pop the
                    // snapshot the move pushed, keep first.
                    const std::size_t undo_n =
                        ed.undo_stack.size();
                    if (state->drawn_drag_handle >= 0)
                      ed.SetAnchorHandle(
                          state->drawn_drag_anchor,
                          state->drawn_drag_handle, x, y, &error);
                    else
                      ed.MoveAnchor(state->drawn_drag_anchor, sx,
                                    sy, &error);
                    if (ed.undo_stack.size() > undo_n &&
                        undo_n > 0)
                      ed.undo_stack.pop_back();
                  } else if (event.type == PointerEventType::Up ||
                             event.type ==
                                 PointerEventType::Cancel) {
                    state->drawn_drag_anchor = -1;
                    state->drawn_drag_handle = -1;
                  }
                  bump();
                  return;
                }
                if (event.type != PointerEventType::Down) return;
                switch (ed.tool) {
                  case drawn::Tool::Pen:
                    ed.AddAnchor(sx, sy, &error);
                    break;
                  case drawn::Tool::Freehand:
                  case drawn::Tool::NodeEdit:
                  case drawn::Tool::Select:
                  case drawn::Tool::Move:
                  case drawn::Tool::Eraser:
                  case drawn::Tool::Lasso:
                  case drawn::Tool::Fill:
                    break;
                  case drawn::Tool::RoundRect:
                    ed.AddRoundRect(sx, sy, &error);
                    break;
                  case drawn::Tool::Text: {
                    // Tap inside an existing text layer edits
                    // it; anywhere else creates a new text
                    // layer there (empty component included)
                    // and raises the IME inline row.
                    std::string hit_text;
                    for (const drawn::LayerInfo& info : ed.Layers()) {
                      if (info.kind != "text") continue;
                      drawn::Rect lb;
                      if (ed.LayerBounds(info.id, &lb) &&
                          sx >= lb.x && sx <= lb.x + lb.w &&
                          sy >= lb.y && sy <= lb.y + lb.h)
                        hit_text = info.id;
                    }
                    if (!hit_text.empty())
                      ed.selected_layer = hit_text;
                    else
                      ed.AddTextLayer(sx, sy, &error);
                    drawn_text = TextEditingValue::FromText(
                        ed.SelectedTextDefault());
                    state->drawn_text_editing = true;
                    Probe(callbacks, "drawn_text_edit " +
                                         ed.selected_layer);
                    tasks.Launch([state, drawn_text_focus]() -> Task<void> {
                      for (int wait_ms : {150, 400, 900}) {
                        co_await Delay(
                            std::chrono::milliseconds(wait_ms));
                        if (drawn_text_focus.RequestFocus(
                                true))
                          break;
                      }
                    });
                    break;
                  }
                  case drawn::Tool::SlotHit:
                    ed.ToggleHitFollow(&error);
                    break;
                  case drawn::Tool::Seed:
                    ed.SetSeed(sx, sy, &error);
                    break;
                  case drawn::Tool::Eyedropper:
                    break;  // handled above the tool switch
                }
                bump();
              });
  // Zoom readout: collapsed to a % chip, tap expands
  // fit/reset icon actions.
  const int zoom_pct =
      static_cast<int>(state->drawn_view.scale * 100 + 0.5);
  View zoom_chip;
  if (state->drawn_show_zoom) {
    zoom_chip =
        Column{Row{Text(std::to_string(zoom_pct) + "%")
                       .Style(Style(12.0F, p.text, true))}
                   .With(Frame{.width = 52.0F, .height = 24.0F},
                         CrossAlign(CrossAxisAlignment::Center),
                         MainAlign(MainAxisAlignment::Center),
                         Semantics{.label = "缩放比例 " +
                                            std::to_string(zoom_pct) +
                                            "%"}),
               icon_button("fit", "适配", false,
                           [state, bump] {
                             state->drawn_view =
                                 drawn::ViewTransform{};
                             bump();
                           },
                           40.0F),
               icon_button("reset", "复位视图", false,
                           [state, bump] {
                             state->drawn_view =
                                 drawn::ViewTransform{};
                             bump();
                           },
                           40.0F),
               icon_button("collapse", "收起缩放", false,
                           [state, bump] {
                             state->drawn_show_zoom = false;
                             bump();
                           },
                           40.0F)}
            .With(Spacing(4.0F),
                  Padding(EdgeInsets{6.0F, 6.0F, 6.0F, 6.0F}),
                  CrossAlign(CrossAxisAlignment::Center),
                  Background{p.surface}, CornerRadius(14.0F),
                  Border{.color = p.divider, .width = 1.0F})
            .Key("drawn-zoom-chip");
  } else {
    zoom_chip =
        Row{Text(std::to_string(zoom_pct) + "%")
                .Style(Style(11.0F, p.text, true))}
            .With(Frame{.width = 48.0F, .height = 30.0F},
                  CrossAlign(CrossAxisAlignment::Center),
                  MainAlign(MainAxisAlignment::Center),
                  Background{p.surface}, CornerRadius(10.0F),
                  Border{.color = p.divider, .width = 1.0F},
                  Semantics{.label = "展开缩放 " +
                                     std::to_string(zoom_pct) + "%"})
            .Key("drawn-zoom-chip")
            .OnClick([state, bump] {
              state->drawn_show_zoom = true;
              bump();
            });
  }
  View zoom_overlay =
      Column{Row{}.With(Frame{.height = 48.0F}),
             Row{Spacer(), std::move(zoom_chip),
                 Row{}.With(Frame{.width = 8.0F})},
             Spacer()}
          .With(CrossAlign(CrossAxisAlignment::Stretch),
                Align(HorizontalAlignment::Stretch,
                      VerticalAlignment::Stretch))
          .Key("drawn-zoom-wrap");
  // Magnifier + coordinate readout (bottom-left, always
  // present; paints only while dragging).  Magnifier renders
  // the actual scene at 3x centred on the pointer.
  const auto mag_scene = scene;
  const drawn::EvalOptions mag_options = options;
  const double mag_x = state->drawn_pointer_x;
  const double mag_y = state->drawn_pointer_y;
  const bool mag_on = state->drawn_pointer_down && editor.loaded;
  View magnifier =
      Canvas([mag_scene, mag_options, mag_x, mag_y, mag_on, p,
              state](
                 PaintContext& paint, Size size) {
        paint.DrawRect(Rect{0.0F, 0.0F, size.width, size.height},
                       Color::Rgb(255, 255, 255), CornerRadii{12.0F});
        if (!mag_on) {
          DrawCenteredText(paint,
                           Rect{0.0F, 0.0F, size.width, size.height},
                           "放大镜", 11.0F, p.text_secondary);
          return;
        }
        const drawn::PreviewFit base = drawn::FitPreview(
            size.width, size.height, mag_scene->design_w,
            mag_scene->design_h, 0.0);
        drawn::ViewTransform view;
        view.scale = 3.0;
        view.tx = size.width / 2.0 - base.ox -
                  mag_x * base.scale * 3.0;
        view.ty = size.height / 2.0 - base.oy -
                  mag_y * base.scale * 3.0;
        DrawSceneCmds(paint, *mag_scene, mag_options,
                      Rect{0.0F, 0.0F, size.width, size.height},
                      0.0F, view, 0,
                      &state->drawn_eval_caches[0]);
        StrokeStyle cross;
        cross.width = 1.0F;
        const Color pink = Color::Rgb(236, 72, 153);
        paint.DrawLine(Point{size.width / 2.0F, 6.0F},
                       Point{size.width / 2.0F, size.height - 6.0F},
                       pink, cross);
        paint.DrawLine(Point{6.0F, size.height / 2.0F},
                       Point{size.width - 6.0F, size.height / 2.0F},
                       pink, cross);
      })
          .With(Frame{.width = 96.0F, .height = 96.0F},
                Border{.color = p.divider, .width = 1.0F},
                CornerRadius(12.0F),
                Semantics{.label = "拖动放大镜"})
          .Key("drawn-magnifier");
  char coord_text[96];
  std::snprintf(coord_text, sizeof(coord_text), "坐标 x=%.0f y=%.0f",
                state->drawn_pointer_x, state->drawn_pointer_y);
  View coord_chip;
  if (state->drawn_show_magnifier) {
    // Close handle sits above the magnifier box: the old
    // coord row's collapse button was covered by the
    // bottom-centre handles pill (later in the Stack), so
    // the magnifier could not be folded on device.
    coord_chip =
        Column{Row{Spacer(),
                   icon_button("close", "收起放大镜", false,
                               [state, bump] {
                                 state->drawn_show_magnifier =
                                     false;
                                 bump();
                               },
                               36.0F)}
                   .With(Frame{.width = 132.0F, .height = 36.0F},
                         CrossAlign(CrossAxisAlignment::Center)),
               std::move(magnifier),
               Row{Text(coord_text).Style(Style(12.0F, p.text, true))}
                   .With(Frame{.width = 132.0F, .height = 28.0F},
                         CrossAlign(CrossAxisAlignment::Center),
                         MainAlign(MainAxisAlignment::Center),
                         Background{p.surface},
                         CornerRadius(8.0F),
                         Semantics{.label = coord_text})}
            .With(Spacing(4.0F),
                  CrossAlign(CrossAxisAlignment::Center))
            .Key("drawn-coord-chip");
  } else {
    coord_chip = icon_button("zoom", "展开放大镜", false,
                             [state, bump] {
                               state->drawn_show_magnifier = true;
                               bump();
                             },
                             40.0F)
                     .Key("drawn-coord-chip");
  }
  View coord_overlay =
      Column{Spacer(),
             Row{Row{}.With(Frame{.width = 8.0F}),
                 std::move(coord_chip), Spacer()},
             Row{}.With(Frame{.height = 64.0F})}
          .With(CrossAlign(CrossAxisAlignment::Stretch),
                Align(HorizontalAlignment::Stretch,
                      VerticalAlignment::Stretch))
          .Key("drawn-coord-wrap");
  // Collapse handles overlay: top-left back/save/top-expand
  // (only while the top bar is folded) and bottom-centre
  // expanders for timeline/tracks/bottom/more.  Canvas stays
  // full-size; handles are small icon pills at the edges.
  std::vector<View> handle_cells;
  if (!state->drawn_show_top) {
    handle_cells.push_back(icon_button(
        "back", state->drawn_standalone ? "返回" : "布局", false,
        [state, bump, callbacks] {
          if (state->drawn_standalone) {
            state->drawn_mode = false;
            state->drawn_standalone = false;
            if (callbacks.on_back) callbacks.on_back();
          } else {
            state->drawn_mode = false;
          }
          bump();
        },
        40.0F));
    handle_cells.push_back(icon_button(
        "save", "保存模型", editor.dirty,
        [state, bump] {
          std::string error;
          state->drawn_editor.Save(&error);
          bump();
        },
        40.0F));
    handle_cells.push_back(icon_button(
        "expand", "展开顶栏", false,
        [state, bump] {
          state->drawn_show_top = true;
          bump();
        },
        40.0F));
  }
  View top_handles =
      Row(std::move(handle_cells))
          .With(Spacing(4.0F),
                CrossAlign(CrossAxisAlignment::Center),
                Semantics{.label = "顶栏把手"})
          .Key("drawn-top-handles");
  View bottom_handles =
      Row{icon_button("timeline", "时间轴", state->drawn_show_timeline,
                      [state, bump] {
                        state->drawn_show_timeline =
                            !state->drawn_show_timeline;
                        bump();
                      },
                      40.0F),
          icon_button("tracks", "图层状态轨", state->drawn_show_tracks,
                      [state, bump] {
                        state->drawn_show_tracks =
                            !state->drawn_show_tracks;
                        bump();
                      },
                      40.0F),
          icon_button("layers", "图层面板", state->drawn_show_layers,
                      [state, bump] {
                        state->drawn_show_layers =
                            !state->drawn_show_layers;
                        bump();
                      },
                      40.0F),
          icon_button("style", "样式面板", state->drawn_show_style,
                      [state, bump] {
                        state->drawn_show_style =
                            !state->drawn_show_style;
                        bump();
                      },
                      40.0F),
          icon_button("sliders", "底栏", state->drawn_show_bottom,
                      [state, bump] {
                        state->drawn_show_bottom =
                            !state->drawn_show_bottom;
                        bump();
                      },
                      40.0F),
          icon_button("more", "更多", state->drawn_show_more,
                      [state, bump] {
                        state->drawn_show_more =
                            !state->drawn_show_more;
                        bump();
                      },
                      40.0F)}
          .With(Spacing(4.0F), Padding(EdgeInsets{4.0F, 6.0F, 4.0F, 6.0F}),
                CrossAlign(CrossAxisAlignment::Center),
                Background{p.surface}, CornerRadius(14.0F),
                Border{.color = p.divider, .width = 1.0F},
                Semantics{.label = "收纳把手"})
          .Key("drawn-bottom-handles");
  View handles_overlay =
      Column{Row{Row{}.With(Frame{.width = 8.0F}),
                 std::move(top_handles), Spacer()},
             Spacer(),
             Row{Spacer(), std::move(bottom_handles), Spacer()},
             Row{}.With(Frame{.height = 8.0F})}
          .With(CrossAlign(CrossAxisAlignment::Stretch),
                Align(HorizontalAlignment::Stretch,
                      VerticalAlignment::Stretch))
          .Key("drawn-handles-wrap");
  // Component dropdown at the top (user 2026-12-27): always
  // reachable whether the top bar is folded or expanded;
  // tap opens the component list, tap an item switches.
  // (No new-component entry exists in the editor yet.)
  std::vector<View> comp_rows;
  comp_rows.push_back(
      Row{Text(editor.loaded ? editor.component_id
                             : std::string("未打开"))
              .Style(Style(13.0F, p.text, true))
              .LineLimit(1)
              .With(Grow()),
          Canvas([p, state](PaintContext& paint, Size size) {
            DrawToolIcon(paint,
                         state->drawn_show_component_list
                             ? "collapse"
                             : "expand",
                         p.text_secondary, 18.0F, 1.0F, 1.0F);
          }).With(Frame{.width = 20.0F, .height = 20.0F})}
          .With(Frame{.width = 168.0F, .height = 36.0F},
                Padding(EdgeInsets{0.0F, 10.0F, 0.0F, 8.0F}),
                CrossAlign(CrossAxisAlignment::Center),
                Background{p.surface}, CornerRadius(10.0F),
                Border{.color = p.divider, .width = 1.0F},
                Semantics{.label =
                              "组件下拉 " +
                              (editor.loaded
                                   ? editor.component_id
                                   : std::string("未打开"))})
          .Key("drawn-component-dropdown")
          .OnClick([state, bump] {
            state->drawn_show_component_list =
                !state->drawn_show_component_list;
            bump();
          }));
  if (state->drawn_show_component_list) {
    for (const std::string& cid : editor.component_ids) {
      const bool current = cid == editor.component_id;
      const std::string cname = editor.ComponentName(cid);
      comp_rows.push_back(
          Row{Text(cname == cid ? cid : cname + " · " + cid)
                  .Style(Style(13.0F,
                               current
                                   ? Color::Rgb(255, 255, 255)
                                   : p.text,
                               current))
                  .LineLimit(1)
                  .With(Grow()),
              icon_button("rename", "重命名组件 " + cid, false,
                          [state, bump, drawn_text, cid] {
                            state->drawn_rename_component = cid;
                            state->drawn_new_component = true;
                            drawn_text =
                                TextEditingValue::FromText(
                                    state->drawn_editor
                                        .ComponentName(cid));
                            bump();
                          },
                          32.0F),
              icon_button("copy", "复制组件 " + cid, false,
                          [state, bump, callbacks, cid] {
                            std::string error;
                            state->drawn_editor.DuplicateComponent(
                                cid, &error);
                            Probe(callbacks,
                                  "drawn_component_copy " + cid);
                            bump();
                          },
                          32.0F),
              icon_button("trash", "删除组件 " + cid, false,
                          [state, bump, callbacks, cid] {
                            std::string error;
                            state->drawn_editor.DeleteComponent(
                                cid, &error);
                            Probe(callbacks,
                                  "drawn_component_delete " + cid);
                            bump();
                          },
                          32.0F)}
              .With(Frame{.width = 252.0F, .height = 40.0F},
                    Padding(EdgeInsets{0.0F, 10.0F, 0.0F, 6.0F}),
                    Spacing(2.0F),
                    CrossAlign(CrossAxisAlignment::Center),
                    Background{current
                                   ? Color::Rgb(236, 72, 153)
                                   : p.surface},
                    CornerRadius(8.0F),
                    Border{.color = p.divider, .width = 1.0F},
                    Semantics{.label = "切换组件 " + cid})
              .Key("drawn-component-item-" + cid)
              .OnClick([state, bump, drawn_text, cid] {
                drawn::DrawnEditor& ed = state->drawn_editor;
                std::string error;
                if (ed.OpenComponent(cid, &error)) {
                  ed.variants.clear();
                  ed.preview_w = 0;
                  ed.preview_h = 0;
                  drawn_text = TextEditingValue::FromText(
                      ed.SelectedTextDefault());
                  ed.SetMessage("已切换组件 " + ed.component_id);
                }
                state->drawn_show_component_list = false;
                bump();
              }));
    }
    // New component entry at the list bottom (user
    // 2026-12-27: dropdown only had samples).
    comp_rows.push_back(
        Row{Text("＋新建组件")
                .Style(Style(13.0F, p.primary, true))
                .With(Grow())}
            .With(Frame{.width = 252.0F, .height = 40.0F},
                  Padding(EdgeInsets{0.0F, 10.0F, 0.0F, 10.0F}),
                  CrossAlign(CrossAxisAlignment::Center),
                  Background{p.surface}, CornerRadius(8.0F),
                  Border{.color = p.primary, .width = 1.0F},
                  Semantics{.label = "新建组件"})
            .Key("drawn-component-new")
            .OnClick([state, bump, drawn_text] {
              state->drawn_new_component = true;
              state->drawn_rename_component.clear();
              drawn_text = TextEditingValue::FromText("");
              bump();
            }));
    if (state->drawn_new_component) {
      const bool renaming =
          !state->drawn_rename_component.empty();
      const char* size_label =
          state->drawn_new_comp_size == 1 ? "尺寸 240×160"
          : state->drawn_new_comp_size == 2 ? "尺寸 96×96"
          : state->drawn_new_comp_size == 3 ? "尺寸 320×200"
                                            : "尺寸 160×96";
      comp_rows.push_back(
          Column{
              Row{Column{TextField(drawn_text)
                             .Placeholder(renaming
                                              ? "组件新名称"
                                              : "新组件名称")
                             .Variant(
                                 TextFieldVariant::Outlined)
                             .OnChanged(
                                 [drawn_text](
                                     const TextEditingValue& v) {
                                   drawn_text = v;
                                 })
                             .With(Frame{.height = 40.0F},
                                   Semantics{.label =
                                                 "新组件名称"})}
                      .With(Grow(),
                            CrossAlign(
                                CrossAxisAlignment::Stretch))},
              Row{small_button(size_label, false,
                               [state, bump] {
                                 state->drawn_new_comp_size =
                                     (state->drawn_new_comp_size +
                                      1) %
                                     4;
                                 bump();
                               }),
                  small_button(
                      renaming ? "确认重命名" : "创建组件", true,
                      [state, bump, callbacks, drawn_text] {
                        drawn::DrawnEditor& ed =
                            state->drawn_editor;
                        std::string error;
                        bool ok = false;
                        if (!state->drawn_rename_component
                                 .empty()) {
                          ok = ed.RenameComponent(
                              state->drawn_rename_component,
                              drawn_text->text, &error);
                          Probe(callbacks,
                                "drawn_component_rename " +
                                    state->drawn_rename_component);
                        } else {
                          static const double kSizes[4][2] = {
                              {160, 96}, {240, 160},
                              {96, 96}, {320, 200}};
                          const auto& sz = kSizes
                              [state->drawn_new_comp_size % 4];
                          ok = ed.CreateComponent(
                              drawn_text->text, sz[0], sz[1],
                              &error);
                          if (ok) {
                            ed.variants.clear();
                            ed.preview_w = 0;
                            ed.preview_h = 0;
                            Probe(callbacks,
                                  "drawn_component_create " +
                                      ed.component_id);
                          }
                        }
                        if (ok) {
                          state->drawn_new_component = false;
                          state->drawn_rename_component.clear();
                          state->drawn_show_component_list =
                              false;
                        }
                        bump();
                      }),
                  small_button("取消新建", false,
                               [state, bump] {
                                 state->drawn_new_component =
                                     false;
                                 state->drawn_rename_component
                                     .clear();
                                 bump();
                               })}}
              .With(Frame{.width = 252.0F},
                    Padding(EdgeInsets{8.0F, 8.0F, 8.0F, 8.0F}),
                    Spacing(6.0F),
                    CrossAlign(CrossAxisAlignment::Stretch),
                    Background{p.surface}, CornerRadius(10.0F),
                    Border{.color = p.divider, .width = 1.0F},
                    Semantics{.label = "新建组件表单"})
              .Key("drawn-component-new-form"));
    }
  }
  View component_overlay =
      Column{Row{}.With(Frame{
                 .height = state->drawn_show_top ? 0.0F : 48.0F}),
             Row{Spacer(),
                 Column(std::move(comp_rows))
                     .With(Spacing(4.0F),
                           CrossAlign(
                               CrossAxisAlignment::Stretch)),
                 Spacer()},
             Spacer()}
          .With(CrossAlign(CrossAxisAlignment::Stretch),
                Align(HorizontalAlignment::Stretch,
                      VerticalAlignment::Stretch))
          .Key("drawn-component-wrap");
  View canvas_stack =
      OriginProbeLayout{
          Stack{std::move(canvas), std::move(gesture_layer),
                std::move(floating_toolbar), std::move(zoom_overlay),
                std::move(handles_overlay),
                std::move(coord_overlay),
                std::move(component_overlay)}
              .With(Align(HorizontalAlignment::Stretch,
                          VerticalAlignment::Stretch))}
          .LayoutValue<CanvasOriginSink>(
              CanvasOriginSink::Value{[state](float x, float y) {
                state->drawn_origin_x = x;
                const float content_h =
                    kDrawnTopH + state->drawn_canvas_h + 24.0F;
                state->drawn_origin_y =
                    PointerSpaceOriginY(*state, y, content_h);
              }})
          .With(Grow())
          .Key("drawn-canvas-stack");

  // C3 layer panel (collapsible, handle in bottom handles):
  // top layer first, thumbnail, eye/lock, drag-handle reorder
  // (vertical drag past a row swaps order), selected-layer
  // opacity/blend/rename/duplicate/delete, symmetry +
  // smoothing controls.  Canvas stays maximal when folded.
  std::vector<View> layer_rows;
  {
    const char* sym_label =
        editor.symmetry == "vertical" ? "对称·垂直"
        : editor.symmetry == "horizontal" ? "对称·水平"
        : editor.symmetry == "both" ? "对称·双轴"
        : editor.symmetry == "radial" ? "对称·放射"
                                       : "对称·关";
    layer_rows.push_back(
        Row{icon_button("layers", "图层", false,
                        [state, bump] { bump(); }, 36.0F),
            icon_button("plus", "新建图层", false,
                        [state, bump, callbacks] {
                          std::string error;
                          const auto sc =
                              state->drawn_editor.DesignSize();
                          state->drawn_editor.AddRoundRect(
                              sc.first / 2, sc.second / 2,
                              &error);
                          Probe(callbacks, "drawn_new_layer shape");
                          bump();
                        },
                        40.0F),
            icon_button("text", "新建文字图层", false,
                        [state, bump, callbacks, drawn_text, tasks,
                         drawn_text_focus] {
                          std::string error;
                          const auto sc =
                              state->drawn_editor.DesignSize();
                          state->drawn_editor.AddTextLayer(
                              sc.first / 2, sc.second / 2,
                              &error);
                          drawn_text =
                              TextEditingValue::FromText(
                                  state->drawn_editor
                                      .SelectedTextDefault());
                          state->drawn_text_editing = true;
                          Probe(callbacks, "drawn_new_layer text");
                          tasks.Launch([state, drawn_text_focus]() -> Task<void> {
                            for (int wait_ms : {150, 400, 900}) {
                              co_await Delay(
                                  std::chrono::milliseconds(
                                      wait_ms));
                              if (drawn_text_focus
                                      .RequestFocus(true))
                                break;
                            }
                          });
                          bump();
                        },
                        40.0F),
            icon_button("symmetric", sym_label,
                        editor.symmetry != "off",
                         [state, bump] {
                           auto& sym = state->drawn_editor.symmetry;
                           sym = sym == "off" ? "vertical"
                                 : sym == "vertical" ? "horizontal"
                                 : sym == "horizontal" ? "both"
                                 : sym == "both" ? "radial"
                                                  : "off";
                           bump();
                         },
                         40.0F),
            icon_button("fit", "轴居中", false, [state, bump] {
                          state->drawn_editor.symmetry_axis_set =
                              false;
                          bump();
                        },
                        40.0F),
            Text("平滑").Style(Style(12.0F, p.text_secondary)),
            Column{Slider(static_cast<float>(
                       editor.smoothing * 100.0))
                       .Range(0.0F, 100.0F)
                       .Step(5.0F)
                       .OnChanged([state, bump](float v) {
                         state->drawn_editor.smoothing = v / 100.0;
                         bump();
                       })}
                .With(Frame{.width = 110.0F},
                      CrossAlign(CrossAxisAlignment::Stretch)),
            Text(std::to_string(static_cast<int>(
                     editor.smoothing * 100.0 + 0.5)) + "%")
                .Style(Style(12.0F, p.text_secondary))}
            .With(Padding(EdgeInsets{6.0F, 12.0F, 2.0F, 12.0F}),
                  Spacing(8.0F),
                  CrossAlign(CrossAxisAlignment::Center),
                  Semantics{.label = "图层面板头"}));
  }
  {
    const std::vector<drawn::LayerInfo> infos = editor.Layers();
    for (std::size_t ri = infos.size(); ri-- > 0;) {
      const drawn::LayerInfo& info = infos[ri];
      const bool selected = info.id == editor.selected_layer;
      // Thumbnail: layer polygon scaled into a 36x28 chip.
      std::vector<drawn::Point> thumb_pts;
      if (const drawn::Json* layer = editor.FindLayer(info.id))
        thumb_pts = drawn::LayerPolygon(*layer);
      View thumb =
          Canvas([thumb_pts, p, info](PaintContext& paint, Size size) {
            paint.DrawRect(Rect{0, 0, size.width, size.height},
                           p.background, CornerRadii{4.0F});
            if (thumb_pts.size() < 2) return;
            double min_x = 1e9, min_y = 1e9, max_x = -1e9,
                   max_y = -1e9;
            for (const auto& pt : thumb_pts) {
              min_x = std::min(min_x, pt.x);
              min_y = std::min(min_y, pt.y);
              max_x = std::max(max_x, pt.x);
              max_y = std::max(max_y, pt.y);
            }
            const double sc = std::min(
                (size.width - 6.0F) / std::max(1.0, max_x - min_x),
                (size.height - 6.0F) / std::max(1.0, max_y - min_y));
            Path path;
            for (std::size_t k = 0; k < thumb_pts.size(); ++k) {
              const Point q{
                  static_cast<float>(3.0 + (thumb_pts[k].x - min_x) * sc),
                  static_cast<float>(3.0 + (thumb_pts[k].y - min_y) * sc)};
              if (k == 0) path.MoveTo(q); else path.LineTo(q);
            }
            path.Close();
            Color c = p.primary;
            c.alpha = static_cast<float>(info.opacity);
            paint.FillPath(path, c);
          })
              .With(Frame{.width = 36.0F, .height = 28.0F},
                    Semantics{.label = "图层缩略 " + info.id});
      View drag_grip =
          Canvas([p](PaintContext& paint, Size size) {
            const float glyph =
                std::min(size.width, size.height) * 0.72F;
            DrawToolIcon(paint, "drag", p.text_secondary, glyph,
                         (size.width - glyph) / 2.0F,
                         (size.height - glyph) / 2.0F);
          })
              .With(Frame{.width = 32.0F, .height = 36.0F},
                    DragGesture{.minimum_distance = 0.0F},
                    Semantics{.label = "拖动排序 " + info.id})
              .Key("drawn-layer-drag-" + info.id)
              .On<DragEvents::Changed>(
                  [state, bump, info](const DragEvent& e) {
                    state->drawn_layer_drag_accum += e.delta.y;
                    std::string error;
                    // Panel is top-first: dragging up raises
                    // draw order (+1), down lowers it.
                    while (state->drawn_layer_drag_accum <= -36.0) {
                      state->drawn_editor.MoveLayerOrder(
                          info.id, 1, &error);
                      state->drawn_layer_drag_accum += 36.0;
                    }
                    while (state->drawn_layer_drag_accum >= 36.0) {
                      state->drawn_editor.MoveLayerOrder(
                          info.id, -1, &error);
                      state->drawn_layer_drag_accum -= 36.0;
                    }
                    bump();
                  });
      layer_rows.push_back(
          Row{std::move(thumb),
              Column{Text(info.name + (info.locked ? " 🔒" : ""))
                         .Style(Style(13.0F,
                                      selected ? p.primary : p.text,
                                      selected))
                         .LineLimit(1),
                     Text(info.kind + " · " + info.blend + " · " +
                          std::to_string(static_cast<int>(
                              info.opacity * 100 + 0.5)) + "%")
                         .Style(Style(11.0F, p.text_secondary))
                         .LineLimit(1)}
                  .With(Grow(), Spacing(1.0F),
                        CrossAlign(CrossAxisAlignment::Stretch)),
              icon_button(info.visible ? "eye" : "eyeoff",
                          (info.visible ? "隐藏图层 " : "显示图层 ") +
                              info.id,
                          !info.visible,
                          [state, bump, info] {
                            std::string error;
                            state->drawn_editor.SetLayerVisible(
                                info.id, !info.visible, &error);
                            bump();
                          },
                          36.0F),
              icon_button(info.locked ? "lock" : "unlock",
                          (info.locked ? "解锁图层 " : "锁定图层 ") +
                              info.id,
                          info.locked,
                          [state, bump, info] {
                            std::string error;
                            state->drawn_editor.SetLayerLocked(
                                info.id, !info.locked, &error);
                            bump();
                          },
                          36.0F),
              std::move(drag_grip)}
              .With(Frame{.height = 40.0F},
                    Padding(EdgeInsets{0.0F, 8.0F, 0.0F, 8.0F}),
                    Spacing(6.0F),
                    CrossAlign(CrossAxisAlignment::Center),
                    Background{selected ? p.background : p.surface},
                    Semantics{.label = "图层 " + info.id})
              .Key("drawn-layer-" + info.id)
              .OnClick([state, bump, drawn_text, info] {
                state->drawn_editor.selected_layer = info.id;
                drawn_text = TextEditingValue::FromText(info.name);
                bump();
              }));
    }
  }
  // Selected-layer controls: opacity slider, blend cycle,
  // rename (field above in 更多 text row shares drawn_text),
  // duplicate/delete.
  if (!editor.selected_layer.empty()) {
    const drawn::Json* sel = editor.FindLayer(editor.selected_layer);
    const double sel_opacity = sel ? sel->Num("opacity", 1.0) : 1.0;
    const std::string sel_blend =
        sel ? sel->Text("blend", "normal") : "normal";
    const char* blend_label =
        sel_blend == "multiply" ? "混合·正片叠底"
        : sel_blend == "screen" ? "混合·滤色"
        : sel_blend == "overlay" ? "混合·叠加"
                                  : "混合·正常";
    layer_rows.push_back(
        Row{Text("透明").Style(Style(12.0F, p.text_secondary)),
            Column{Slider(static_cast<float>(sel_opacity * 100.0))
                       .Range(0.0F, 100.0F)
                       .Step(5.0F)
                       .OnChanged([state, bump](float v) {
                         std::string error;
                         state->drawn_editor.SetLayerOpacity(
                             state->drawn_editor.selected_layer,
                             v / 100.0, &error);
                         bump();
                       })}
                .With(Frame{.width = 110.0F},
                      CrossAlign(CrossAxisAlignment::Stretch)),
            icon_button("blend", blend_label,
                        sel_blend != "normal",
                         [state, bump] {
                           const auto& modes = drawn::BlendModes();
                           const drawn::Json* cur =
                               state->drawn_editor.FindLayer(
                                   state->drawn_editor
                                       .selected_layer);
                           const std::string now =
                               cur ? cur->Text("blend", "normal")
                                   : "normal";
                           std::size_t idx = 0;
                           for (std::size_t i = 0; i < modes.size();
                                ++i)
                             if (modes[i] == now) idx = i;
                           std::string error;
                           state->drawn_editor.SetLayerBlend(
                               state->drawn_editor.selected_layer,
                               modes[(idx + 1) % modes.size()],
                               &error);
                           bump();
                         },
                         40.0F),
            icon_button("rename", "改名", false,
                        [state, bump, drawn_text] {
                          std::string error;
                          state->drawn_editor.SetLayerName(
                              state->drawn_editor.selected_layer,
                              drawn_text->text, &error);
                          bump();
                        },
                        40.0F),
            icon_button("copy", "复制", false, [state, bump] {
                          std::string error;
                          state->drawn_editor.DuplicateLayer(
                              state->drawn_editor.selected_layer,
                              &error);
                          bump();
                        },
                        40.0F),
            icon_button("trash", "删除", false, [state, bump] {
                          std::string error;
                          state->drawn_editor.DeleteLayer(
                              state->drawn_editor.selected_layer,
                              &error);
                          bump();
                        },
                        40.0F)}
            .With(Padding(EdgeInsets{4.0F, 12.0F, 6.0F, 12.0F}),
                  Spacing(8.0F),
                  CrossAlign(CrossAxisAlignment::Center),
                  Semantics{.label = "选中图层控制"}));
    layer_rows.push_back(
        Row{Column{TextField(drawn_text)
                       .Placeholder("图层名称")
                       .Variant(TextFieldVariant::Outlined)
                       .OnChanged(
                           [drawn_text](const TextEditingValue& v) {
                             drawn_text = v;
                           })
                       .With(Frame{.height = 36.0F},
                             Semantics{.label = "图层名称"})}
                .With(Grow(), CrossAlign(CrossAxisAlignment::Stretch))}
            .With(Padding(EdgeInsets{0.0F, 12.0F, 6.0F, 12.0F}),
                  CrossAlign(CrossAxisAlignment::Center)));
  }
  View layer_panel =
      Column{ScrollView(Column(std::move(layer_rows))
                            .With(CrossAlign(
                                CrossAxisAlignment::Stretch)))
                 .With(Frame{.height = 220.0F})}
          .With(CrossAlign(CrossAxisAlignment::Stretch),
                Background{p.surface},
                Semantics{.label = "图层面板"})
          .Key("drawn-layer-panel");

  // C4 style panel (collapsible, handle in bottom handles):
  // colour editor (official Lib-ColorPicker area/hue/alpha/
  // RGB+HEX input + self-drawn hue ring + HSV sliders),
  // token colours, project palette + recent colours,
  // gradient editor (stop bar drag/add, angle dial, radial
  // centre/radius), stroke style (width/dash/cap/join/
  // align).  Targets: fill / stroke / brush ink; when a
  // gradient stop is selected colour edits hit that stop.
  View style_panel;
  {
    const std::string style_target = state->drawn_style_target;
    const std::string sel_layer = editor.selected_layer;
    const bool ink_target = style_target == "ink";
    const drawn::Json paint =
        (!ink_target && !sel_layer.empty())
            ? editor.LayerPaint(sel_layer, style_target)
            : drawn::Json();
    const drawn::Json* gradient =
        paint.IsObj() ? paint.Get("gradient") : nullptr;
    const bool has_gradient = gradient && gradient->IsObj();
    const bool radial_gradient =
        has_gradient && gradient->Text("type", "linear") == "radial";
    const drawn::Json* stops_json =
        has_gradient ? gradient->Get("stops") : nullptr;
    const int stop_count =
        (stops_json && stops_json->IsArr())
            ? static_cast<int>(stops_json->arr.size())
            : 0;
    int stop_idx = state->drawn_style_stop;
    if (stop_idx >= stop_count) stop_idx = stop_count - 1;
    std::function<long long(const drawn::Json&, long long)>
        paint_argb = [&](const drawn::Json& node,
                         long long fallback) -> long long {
      if (!node.IsObj()) return fallback;
      long long argb = 0;
      if (node.Get("color") &&
          drawn::ParseHexColor(node.Text("color"), &argb))
        return argb;
      if (node.Get("token")) return editor.TokenColor(node.Text("token"));
      if (const drawn::Json* backdrop = node.Get("backdrop");
          backdrop && backdrop->IsObj())
        return paint_argb(*backdrop, fallback);
      return fallback;
    };
    long long current_argb;
    if (ink_target)
      current_argb = editor.ink_set
                         ? editor.ink_argb
                         : editor.TokenColor("primary");
    else if (stop_idx >= 0 && stops_json)
      current_argb = paint_argb(stops_json->arr[stop_idx],
                                editor.TokenColor("primary"));
    else
      current_argb = paint_argb(
          paint, editor.TokenColor(style_target == "stroke"
                                       ? "outline"
                                       : "primary"));
    const unsigned current_u =
        static_cast<unsigned>(current_argb);
    const int cur_r = static_cast<int>((current_u >> 16) & 0xFFu);
    const int cur_g = static_cast<int>((current_u >> 8) & 0xFFu);
    const int cur_b = static_cast<int>(current_u & 0xFFu);
    const double cur_alpha =
        static_cast<double>((current_u >> 24) & 0xFFu) / 255.0;
    const drawn::Hsv cur_hsv = drawn::RgbToHsv(cur_r, cur_g, cur_b);

    auto apply_color = [state, bump](long long argb) {
      drawn::DrawnEditor& ed = state->drawn_editor;
      std::string error;
      bool ok = true;
      if (state->drawn_style_target == "ink") {
        ed.SetInkColor(argb);
      } else if (ed.selected_layer.empty()) {
        ed.SetMessage("先选中图层再改颜色", true);
        ok = false;
      } else {
        const drawn::Json paint =
            ed.LayerPaint(ed.selected_layer,
                          state->drawn_style_target);
        const bool grad = paint.IsObj() && paint.Get("gradient");
        if (grad && state->drawn_style_stop >= 0)
          ok = ed.SetGradientStopColor(
              ed.selected_layer, state->drawn_style_target,
              state->drawn_style_stop, argb, &error);
        else
          ok = ed.SetLayerPaintColor(ed.selected_layer,
                                     state->drawn_style_target,
                                     argb, &error);
      }
      if (!ok && !error.empty()) ed.SetMessage(error, true);
      bump();
    };
    auto apply_token = [state, bump](const std::string& token) {
      drawn::DrawnEditor& ed = state->drawn_editor;
      std::string error;
      bool ok = true;
      if (state->drawn_style_target == "ink") {
        ed.SetInkColor(ed.TokenColor(token));
      } else if (ed.selected_layer.empty()) {
        ed.SetMessage("先选中图层再改颜色", true);
        ok = false;
      } else {
        const drawn::Json paint =
            ed.LayerPaint(ed.selected_layer,
                          state->drawn_style_target);
        const bool grad = paint.IsObj() && paint.Get("gradient");
        if (grad && state->drawn_style_stop >= 0)
          ok = ed.SetGradientStopToken(
              ed.selected_layer, state->drawn_style_target,
              state->drawn_style_stop, token, &error);
        else
          ok = ed.SetLayerPaintToken(ed.selected_layer,
                                     state->drawn_style_target,
                                     token, &error);
      }
      if (!ok && !error.empty()) ed.SetMessage(error, true);
      bump();
    };

    std::vector<View> style_rows;
    // Target row: fill / stroke / ink + current swatch/hex +
    // clear paint, save to palette, eyedropper tool.
    auto target_button = [&](const char* icon, const char* label,
                             const char* target) {
      return icon_button(
          icon, label, style_target == target,
          [state, bump, target] {
            state->drawn_style_target = target;
            state->drawn_style_stop = -1;
            bump();
          },
          40.0F);
    };
    style_rows.push_back(
        Row{target_button("fill", "填充目标", "fill"),
            target_button("dash", "描边目标", "stroke"),
            target_button("brush", "画笔墨色", "ink"),
            Row{}.With(
                Frame{.width = 34.0F, .height = 34.0F},
                Background{Color::Argb32(
                    static_cast<std::uint32_t>(current_argb))},
                Border{.color = p.divider, .width = 1.0F},
                CornerRadius(8.0F),
                Semantics{.label = "当前颜色 " +
                                   drawn::ArgbToHex(current_argb)}),
            Text(drawn::ArgbToHex(current_argb) +
                 (stop_idx >= 0
                      ? " 停靠" + std::to_string(stop_idx + 1)
                      : ""))
                .Style(Style(12.0F, p.text_secondary))
                .LineLimit(1)
                .With(Grow()),
            icon_button(
                "savecolor", "保存到色板", false,
                [state, bump, current_argb] {
                  std::string error;
                  if (!state->drawn_editor.AddPaletteColor(
                          current_argb, &error))
                    state->drawn_editor.SetMessage(error, true);
                  bump();
                },
                40.0F),
            icon_button(
                "eyedropper", "取色工具",
                editor.tool == drawn::Tool::Eyedropper,
                [state, bump, callbacks] {
                  state->drawn_editor.tool =
                      drawn::Tool::Eyedropper;
                  state->drawn_show_magnifier = true;
                  Probe(callbacks, "drawn_tool 取色");
                  bump();
                },
                40.0F),
            icon_button(
                "close", "清除填充描边", false,
                [state, bump] {
                  drawn::DrawnEditor& ed = state->drawn_editor;
                  std::string error;
                  if (state->drawn_style_target == "ink" ||
                      ed.selected_layer.empty() ||
                      !ed.ClearLayerPaint(
                          ed.selected_layer,
                          state->drawn_style_target, &error))
                    ed.SetMessage(
                        error.empty() ? "墨色不可清除" : error,
                        true);
                  state->drawn_style_stop = -1;
                  bump();
                },
                40.0F)}
            .With(Padding(EdgeInsets{6.0F, 12.0F, 2.0F, 12.0F}),
                  Spacing(6.0F),
                  CrossAlign(CrossAxisAlignment::Center),
                  Semantics{.label = "样式目标"}));
    if (!ink_target && sel_layer.empty())
      style_rows.push_back(
          Row{Text("先选中图层（画笔墨色可直接编辑）")
                  .Style(Style(12.0F, p.text_secondary))}
              .With(Padding(EdgeInsets{2.0F, 12.0F, 2.0F, 12.0F}),
                    Semantics{.label = "样式提示 先选中图层"}));

    // Colour row: hue ring (drag sets hue) + official
    // ColorPicker (saturation/value area, hue + alpha
    // sliders, RGB/HEX input, recent+palette swatches,
    // eyedropper hook switches to the canvas tool).
    const double ring_hue = cur_hsv.h;
    const double ring_s = cur_hsv.s;
    const double ring_v = cur_hsv.v;
    View hue_ring =
        Canvas([ring_hue](PaintContext& paint, Size size) {
          const Point centre{size.width / 2.0F, size.height / 2.0F};
          const float radius = std::min(size.width, size.height) /
                                   2.0F -
                               8.0F;
          for (int i = 0; i < 36; ++i) {
            StrokeStyle seg;
            seg.width = 12.0F;
            seg.cap = StrokeCap::Butt;
            const long long argb = drawn::HsvToArgb(i * 10.0, 1.0,
                                                    1.0, 1.0);
            paint.DrawArc(
                centre, radius,
                static_cast<float>(i * 10.0 * 3.14159265 / 180.0),
                static_cast<float>(10.5 * 3.14159265 / 180.0),
                Color::Argb32(static_cast<std::uint32_t>(argb)),
                seg);
          }
          const double rad = ring_hue * 3.14159265 / 180.0;
          const Point marker{
              centre.x + static_cast<float>(std::cos(rad)) * radius,
              centre.y + static_cast<float>(std::sin(rad)) * radius};
          paint.DrawCircle(marker, 8.0F, Color::Rgb(255, 255, 255));
          paint.DrawCircle(
              marker, 6.0F,
              Color::Argb32(static_cast<std::uint32_t>(
                  drawn::HsvToArgb(ring_hue, 1.0, 1.0, 1.0))));
        })
            .With(Frame{.width = 92.0F, .height = 92.0F},
                  DragGesture{.minimum_distance = 0.0F},
                  Semantics{.label = "色相环"})
            .Key("drawn-hue-ring")
            .On<DragEvents::Started>(
                [apply_color, ring_s, ring_v, cur_alpha](
                    const DragEvent& e) {
                  const double hue =
                      std::atan2(e.position.y - 46.0,
                                 e.position.x - 46.0) *
                          180.0 / 3.14159265 +
                      (e.position.y < 46.0 ? 360.0 : 0.0);
                  apply_color(drawn::HsvToArgb(
                      hue, ring_s, ring_v, cur_alpha));
                })
            .On<DragEvents::Changed>(
                [apply_color, ring_s, ring_v, cur_alpha](
                    const DragEvent& e) {
                  double hue =
                      std::atan2(e.position.y - 46.0,
                                 e.position.x - 46.0) *
                      180.0 / 3.14159265;
                  if (hue < 0.0) hue += 360.0;
                  apply_color(drawn::HsvToArgb(
                      hue, ring_s, ring_v, cur_alpha));
                });
    std::vector<Color> picker_swatches;
    for (const long long argb : editor.RecentColors())
      picker_swatches.push_back(
          Color::Argb32(static_cast<std::uint32_t>(argb)));
    for (const long long argb : editor.PaletteColors())
      picker_swatches.push_back(
          Color::Argb32(static_cast<std::uint32_t>(argb)));
    View picker =
        Column{colorpicker::ColorPicker(Color::Argb32(
                   static_cast<std::uint32_t>(current_argb)))
                   .Layout(colorpicker::ColorPickerLayout::Compact)
                   .ShowAlpha(true)
                   .AvailableFormats(
                       {colorpicker::ColorFormat::Hex,
                        colorpicker::ColorFormat::Rgb})
                   .Swatches(picker_swatches)
                   .OnChanged([apply_color](Color color) {
                     apply_color(ArgbOf(color));
                   })
                   .OnEyedropperRequested([state, bump, callbacks] {
                     state->drawn_editor.tool =
                         drawn::Tool::Eyedropper;
                     state->drawn_show_magnifier = true;
                     Probe(callbacks, "drawn_tool 取色");
                     bump();
                   })}
            .With(Grow(), CrossAlign(CrossAxisAlignment::Stretch));
    style_rows.push_back(
        Row{std::move(hue_ring), std::move(picker)}
            .With(Padding(EdgeInsets{2.0F, 12.0F, 2.0F, 12.0F}),
                  Spacing(10.0F),
                  CrossAlign(CrossAxisAlignment::Start),
                  Semantics{.label = "颜色编辑器"}));

    // HSV + alpha numeric sliders (values in labels).
    auto hsv_slider = [&](const std::string& label, double value,
                          double max_value, int channel) {
      return Column{
                 Text(label + " " +
                      std::to_string(static_cast<int>(value + 0.5)))
                     .Style(Style(11.0F, p.text_secondary))
                     .LineLimit(1),
                 Slider(static_cast<float>(value))
                     .Range(0.0F, static_cast<float>(max_value))
                     .Step(1.0F)
                     .OnChanged([apply_color, cur_hsv, cur_alpha,
                                 channel](float v) {
                       double h = cur_hsv.h, s = cur_hsv.s,
                              val = cur_hsv.v, a = cur_alpha;
                       if (channel == 0) h = v;
                       if (channel == 1) s = v / 100.0;
                       if (channel == 2) val = v / 100.0;
                       if (channel == 3) a = v / 100.0;
                       apply_color(drawn::HsvToArgb(h, s, val, a));
                     })
                     .With(Semantics{.label = label})}
          .With(Frame{.width = 78.0F},
                CrossAlign(CrossAxisAlignment::Stretch));
    };
    style_rows.push_back(
        Row{hsv_slider("色相H", cur_hsv.h, 360.0, 0),
            hsv_slider("饱和S", cur_hsv.s * 100.0, 100.0, 1),
            hsv_slider("明度V", cur_hsv.v * 100.0, 100.0, 2),
            hsv_slider("透明A", cur_alpha * 100.0, 100.0, 3)}
            .With(Padding(EdgeInsets{0.0F, 12.0F, 2.0F, 12.0F}),
                  Spacing(8.0F),
                  CrossAlign(CrossAxisAlignment::Start),
                  Semantics{.label = "HSV输入"}));

    // Token colours (current theme table).
    {
      std::vector<View> token_cells;
      for (const std::string& name : editor.TokenNames()) {
        const long long argb = editor.TokenColor(name);
        token_cells.push_back(
            Row{Row{}.With(
                    Frame{.width = 20.0F, .height = 20.0F},
                    Background{Color::Argb32(
                        static_cast<std::uint32_t>(argb))},
                    Border{.color = p.divider, .width = 1.0F},
                    CornerRadius(6.0F)),
                Text(name)
                    .Style(Style(11.0F, p.text))
                    .LineLimit(1)}
                .With(Padding(EdgeInsets{4.0F, 8.0F, 4.0F, 6.0F}),
                      Spacing(5.0F),
                      CrossAlign(CrossAxisAlignment::Center),
                      Background{p.background},
                      CornerRadius(8.0F),
                      Semantics{.label = "令牌色 " + name})
                .Key("drawn-token-" + name)
                .OnClick([apply_token, name] { apply_token(name); }));
      }
      style_rows.push_back(
          Row{icon_button("token", "令牌色", false,
                          [state, bump] { bump(); }, 36.0F),
              ScrollView(Row(std::move(token_cells))
                             .With(Spacing(6.0F),
                                   CrossAlign(
                                       CrossAxisAlignment::Center)))
                  .ScrollAxis(Axis::Horizontal)
                  .With(Grow(), Frame{.height = 40.0F})}
              .With(Padding(EdgeInsets{0.0F, 12.0F, 2.0F, 12.0F}),
                    Spacing(6.0F),
                    CrossAlign(CrossAxisAlignment::Center),
                    Semantics{.label = "令牌色列表"}));
    }

    // Project palette (saved in library.json) + recent.
    auto swatch_row = [&](const char* label,
                          const std::vector<long long>& colors,
                          bool palette) {
      std::vector<View> cells;
      cells.push_back(Text(label)
                          .Style(Style(12.0F, p.text_secondary))
                          .LineLimit(1));
      for (std::size_t i = 0; i < colors.size(); ++i) {
        const long long argb = colors[i];
        cells.push_back(
            Row{}
                .With(Frame{.width = 28.0F, .height = 28.0F},
                      Background{Color::Argb32(
                          static_cast<std::uint32_t>(argb))},
                      Border{.color = p.divider, .width = 1.0F},
                      CornerRadius(7.0F),
                      Semantics{.label =
                                     std::string(label) + " " +
                                     drawn::ArgbToHex(argb)})
                .Key(std::string("drawn-") +
                     (palette ? "palette-" : "recent-") +
                     std::to_string(i))
                .OnClick([state, bump, apply_color, argb, palette,
                          i] {
                  if (palette && state->drawn_palette_delete) {
                    std::string error;
                    if (!state->drawn_editor.RemovePaletteColor(
                            static_cast<int>(i), &error))
                      state->drawn_editor.SetMessage(error, true);
                    bump();
                  } else {
                    apply_color(argb);
                  }
                }));
      }
      if (palette)
        cells.push_back(icon_button(
            "trash", "删除色板项", state->drawn_palette_delete,
            [state, bump] {
              state->drawn_palette_delete =
                  !state->drawn_palette_delete;
              bump();
            },
            36.0F));
      return Row(std::move(cells))
          .With(Padding(EdgeInsets{0.0F, 12.0F, 2.0F, 12.0F}),
                Spacing(6.0F),
                CrossAlign(CrossAxisAlignment::Center),
                Semantics{.label = std::string(label) + "列表"});
    };
    style_rows.push_back(swatch_row("色板", editor.PaletteColors(),
                                    true));
    style_rows.push_back(swatch_row("最近", editor.RecentColors(),
                                    false));

    // Gradient editor (fill/stroke targets only).
    if (!ink_target) {
      const double grad_angle =
          has_gradient ? gradient->Num("angle", 0.0) : 0.0;
      double radial_cx = 0.5, radial_cy = 0.5;
      if (has_gradient)
        if (const drawn::Json* centre = gradient->Get("center");
            centre && centre->IsArr() && centre->arr.size() >= 2) {
          radial_cx = centre->arr[0].num;
          radial_cy = centre->arr[1].num;
        }
      const double radial_radius =
          has_gradient ? gradient->Num("radius", 0.5) : 0.5;
      std::vector<View> grad_cells;
      grad_cells.push_back(icon_button(
          "fill", "无渐变", !has_gradient,
          [state, bump, current_argb] {
            drawn::DrawnEditor& ed = state->drawn_editor;
            std::string error;
            if (!ed.selected_layer.empty() &&
                !ed.SetLayerPaintColor(ed.selected_layer,
                                       state->drawn_style_target,
                                       current_argb, &error))
              ed.SetMessage(error, true);
            state->drawn_style_stop = -1;
            bump();
          },
          40.0F));
      grad_cells.push_back(icon_button(
          "gradient", "线性渐变", has_gradient && !radial_gradient,
          [state, bump] {
            drawn::DrawnEditor& ed = state->drawn_editor;
            std::string error;
            if (!ed.selected_layer.empty() &&
                !ed.EnsureGradient(ed.selected_layer,
                                   state->drawn_style_target, false,
                                   &error))
              ed.SetMessage(error, true);
            bump();
          },
          40.0F));
      grad_cells.push_back(icon_button(
          "radial", "径向渐变", radial_gradient,
          [state, bump] {
            drawn::DrawnEditor& ed = state->drawn_editor;
            std::string error;
            if (!ed.selected_layer.empty() &&
                !ed.EnsureGradient(ed.selected_layer,
                                   state->drawn_style_target, true,
                                   &error))
              ed.SetMessage(error, true);
            bump();
          },
          40.0F));
      if (has_gradient && !radial_gradient) {
        // Angle dial: drag direction sets the gradient angle.
        grad_cells.push_back(
            Canvas([grad_angle, p](PaintContext& paint, Size size) {
              const Point centre{size.width / 2.0F,
                                 size.height / 2.0F};
              StrokeStyle ring;
              ring.width = 1.5F;
              paint.DrawArc(centre, 26.0F, 0.0F, 6.2831855F,
                            p.divider, ring);
              const double rad = grad_angle * 3.14159265 / 180.0;
              StrokeStyle line_style;
              line_style.width = 2.5F;
              line_style.cap = StrokeCap::Round;
              paint.DrawLine(
                  Point{centre.x -
                            static_cast<float>(std::cos(rad)) * 24.0F,
                        centre.y -
                            static_cast<float>(std::sin(rad)) * 24.0F},
                  Point{centre.x +
                            static_cast<float>(std::cos(rad)) * 24.0F,
                        centre.y +
                            static_cast<float>(std::sin(rad)) * 24.0F},
                  Color::Rgb(236, 72, 153), line_style);
              paint.DrawCircle(
                  Point{centre.x +
                            static_cast<float>(std::cos(rad)) * 24.0F,
                        centre.y +
                            static_cast<float>(std::sin(rad)) * 24.0F},
                  5.0F, Color::Rgb(236, 72, 153));
            })
                .With(Frame{.width = 64.0F, .height = 64.0F},
                      DragGesture{.minimum_distance = 0.0F},
                      Semantics{.label = "渐变角度 " +
                                         std::to_string(
                                             static_cast<int>(
                                                 grad_angle))})
                .Key("drawn-gradient-angle")
                .On<DragEvents::Changed>(
                    [state, bump](const DragEvent& e) {
                      double angle =
                          std::atan2(e.position.y - 32.0,
                                     e.position.x - 32.0) *
                          180.0 / 3.14159265;
                      if (angle < 0.0) angle += 360.0;
                      std::string error;
                      drawn::DrawnEditor& ed =
                          state->drawn_editor;
                      if (!ed.selected_layer.empty())
                        ed.SetGradientAngle(
                            ed.selected_layer,
                            state->drawn_style_target, angle,
                            &error);
                      bump();
                    }));
        grad_cells.push_back(
            Text(std::to_string(static_cast<int>(grad_angle)) + "°")
                .Style(Style(12.0F, p.text_secondary)));
      }
      if (radial_gradient) {
        // Radial centre box: drag the centre point.
        grad_cells.push_back(
            Canvas([radial_cx, radial_cy, p](PaintContext& paint,
                                             Size size) {
              paint.DrawBorder(
                  Rect{2.0F, 2.0F, size.width - 4.0F,
                       size.height - 4.0F},
                  p.divider, StrokeStyle{.width = 1.5F},
                  CornerRadii{6.0F});
              const Point centre{
                  static_cast<float>(radial_cx) * size.width,
                  static_cast<float>(radial_cy) * size.height};
              paint.DrawCircle(centre, 14.0F,
                               Color::Argb32(0x33EC4899U));
              paint.DrawCircle(centre, 5.0F,
                               Color::Rgb(236, 72, 153));
            })
                .With(Frame{.width = 64.0F, .height = 64.0F},
                      DragGesture{.minimum_distance = 0.0F},
                      Semantics{.label = "径向中心"})
                .Key("drawn-radial-centre")
                .On<DragEvents::Changed>(
                    [state, bump, radial_radius](
                        const DragEvent& e) {
                      drawn::DrawnEditor& ed =
                          state->drawn_editor;
                      std::string error;
                      if (!ed.selected_layer.empty())
                        ed.SetGradientRadial(
                            ed.selected_layer,
                            state->drawn_style_target,
                            std::clamp(e.position.x / 64.0, 0.0,
                                       1.0),
                            std::clamp(e.position.y / 64.0, 0.0,
                                       1.0),
                            radial_radius, &error);
                      bump();
                    }));
        grad_cells.push_back(
            Column{Text("半径 " +
                        std::to_string(static_cast<int>(
                            radial_radius * 100.0)) +
                        "%")
                       .Style(Style(11.0F, p.text_secondary)),
                   Slider(static_cast<float>(radial_radius * 100.0))
                       .Range(10.0F, 200.0F)
                       .Step(5.0F)
                       .OnChanged([state, bump, radial_cx,
                                   radial_cy](float v) {
                         drawn::DrawnEditor& ed =
                             state->drawn_editor;
                         std::string error;
                         if (!ed.selected_layer.empty())
                           ed.SetGradientRadial(
                               ed.selected_layer,
                               state->drawn_style_target, radial_cx,
                               radial_cy, v / 100.0, &error);
                         bump();
                       })
                       .With(Semantics{.label = "径向半径"})}
                .With(Frame{.width = 110.0F},
                      CrossAlign(CrossAxisAlignment::Stretch)));
      }
      style_rows.push_back(
          Row(std::move(grad_cells))
              .With(Padding(EdgeInsets{2.0F, 12.0F, 2.0F, 12.0F}),
                    Spacing(8.0F),
                    CrossAlign(CrossAxisAlignment::Center),
                    Semantics{.label = "渐变编辑"}));

      if (has_gradient && stops_json) {
        // Stop bar: gradient strip + draggable handles; tap
        // empty strip adds a stop, drag moves the selected.
        std::vector<std::pair<double, long long>> stop_colors;
        for (const drawn::Json& stop : stops_json->arr)
          stop_colors.push_back(
              {stop.Num("at", 0.0),
               paint_argb(stop, editor.TokenColor("primary"))});
        const int selected_stop = stop_idx;
        View stop_bar =
            Canvas([stop_colors, selected_stop, p](
                       PaintContext& paint, Size size) {
              const float bar_y = 6.0F;
              const float bar_h = 18.0F;
              for (int i = 0; i < 64; ++i) {
                const double t = (i + 0.5) / 64.0;
                long long argb = stop_colors.back().second;
                if (t <= stop_colors.front().first)
                  argb = stop_colors.front().second;
                else
                  for (std::size_t k = 1; k < stop_colors.size();
                       ++k)
                    if (t <= stop_colors[k].first) {
                      const double span = stop_colors[k].first -
                                          stop_colors[k - 1].first;
                      const double ratio =
                          span > 0
                              ? (t - stop_colors[k - 1].first) / span
                              : 0.0;
                      auto chan = [&](int shift) {
                        const double a = static_cast<double>(
                            (static_cast<unsigned>(
                                 stop_colors[k - 1].second) >>
                             shift) &
                            0xFFu);
                        const double b = static_cast<double>(
                            (static_cast<unsigned>(
                                 stop_colors[k].second) >>
                             shift) &
                            0xFFu);
                        return static_cast<long long>(
                            std::round(a + (b - a) * ratio));
                      };
                      argb = (chan(24) << 24) | (chan(16) << 16) |
                             (chan(8) << 8) | chan(0);
                      break;
                    }
                paint.DrawRect(
                    Rect{size.width * i / 64.0F, bar_y,
                         size.width / 64.0F + 1.0F, bar_h},
                    Color::Argb32(
                        static_cast<std::uint32_t>(argb)),
                    CornerRadii{0.0F});
              }
              for (std::size_t k = 0; k < stop_colors.size(); ++k) {
                const float x = static_cast<float>(
                                    stop_colors[k].first) *
                                size.width;
                const bool selected =
                    static_cast<int>(k) == selected_stop;
                paint.DrawCircle(
                    Point{x, bar_y + bar_h / 2.0F},
                    selected ? 10.0F : 8.0F,
                    Color::Rgb(255, 255, 255));
                paint.DrawCircle(
                    Point{x, bar_y + bar_h / 2.0F},
                    selected ? 8.0F : 6.0F,
                    Color::Argb32(static_cast<std::uint32_t>(
                        stop_colors[k].second)));
                if (selected)
                  paint.DrawArc(Point{x, bar_y + bar_h / 2.0F},
                                11.0F, 0.0F, 6.2831855F,
                                Color::Rgb(236, 72, 153),
                                StrokeStyle{.width = 2.0F});
              }
              (void)p;
            })
                .With(Frame{.height = 36.0F},
                      DragGesture{.minimum_distance = 0.0F},
                      Semantics{.label = "渐变停靠条"})
                .Key("drawn-gradient-stops")
                .On<DragEvents::Started>(
                    [state, bump, stop_colors, current_argb](
                        const DragEvent& e) {
                      // Bar width is not in the event; handles
                      // are hit-tested in a follow-up Changed
                      // once width is known from position
                      // fraction stored on the state.  Here we
                      // only record the press fraction via a
                      // provisional add when far from handles
                      // is impossible, so selection/add happens
                      // in Changed with the same fraction.
                      (void)e;
                      (void)stop_colors;
                      (void)current_argb;
                      bump();
                    })
                .On<DragEvents::Changed>(
                    [state, bump, stop_colors, current_argb](
                        const DragEvent& e) {
                      drawn::DrawnEditor& ed =
                          state->drawn_editor;
                      if (ed.selected_layer.empty()) return;
                      // position.x is node-local; the bar
                      // spans the panel width (~window-24).
                      const double width =
                          std::max(120.0, state->window_w - 24.0);
                      const double at =
                          std::clamp(e.position.x / width, 0.0, 1.0);
                      std::string error;
                      if (state->drawn_style_stop < 0) {
                        int nearest = -1;
                        double best = 1e9;
                        for (std::size_t k = 0;
                             k < stop_colors.size(); ++k) {
                          const double dist = std::abs(
                              stop_colors[k].first * width -
                              e.position.x);
                          if (dist < best) {
                            best = dist;
                            nearest = static_cast<int>(k);
                          }
                        }
                        if (best <= 16.0) {
                          state->drawn_style_stop = nearest;
                        } else {
                          int index = -1;
                          if (ed.AddGradientStop(
                                  ed.selected_layer,
                                  state->drawn_style_target, at,
                                  current_argb, &error, &index))
                            state->drawn_style_stop = index;
                          else
                            ed.SetMessage(error, true);
                        }
                      } else {
                        ed.MoveGradientStop(
                            ed.selected_layer,
                            state->drawn_style_target,
                            state->drawn_style_stop, at, &error);
                      }
                      bump();
                    })
                .On<DragEvents::Ended>(
                    [state, bump](const DragEvent&) { bump(); });
        style_rows.push_back(
            Row{Column{std::move(stop_bar)}
                    .With(Grow(),
                          CrossAlign(CrossAxisAlignment::Stretch)),
                icon_button(
                    "plus", "添加停靠", false,
                    [state, bump, current_argb] {
                      drawn::DrawnEditor& ed =
                          state->drawn_editor;
                      std::string error;
                      int index = -1;
                      if (!ed.selected_layer.empty() &&
                          ed.AddGradientStop(
                              ed.selected_layer,
                              state->drawn_style_target, 0.5,
                              current_argb, &error, &index))
                        state->drawn_style_stop = index;
                      else if (!error.empty())
                        ed.SetMessage(error, true);
                      bump();
                    },
                    40.0F),
                icon_button(
                    "trash", "删除停靠", false,
                    [state, bump] {
                      drawn::DrawnEditor& ed =
                          state->drawn_editor;
                      std::string error;
                      if (!ed.selected_layer.empty() &&
                          state->drawn_style_stop >= 0 &&
                          !ed.RemoveGradientStop(
                              ed.selected_layer,
                              state->drawn_style_target,
                              state->drawn_style_stop, &error))
                        ed.SetMessage(error, true);
                      state->drawn_style_stop = -1;
                      bump();
                    },
                    40.0F)}
                .With(Padding(EdgeInsets{0.0F, 12.0F, 2.0F, 12.0F}),
                      Spacing(6.0F),
                      CrossAlign(CrossAxisAlignment::Center),
                      Semantics{.label = "渐变停靠编辑"}));
      }
    }

    // Stroke style (stroke target): width, dash, cap, join,
    // align.  Values read from the current stroke paint.
    if (style_target == "stroke") {
      const double stroke_width =
          paint.IsObj() ? paint.Num("width", 2.0) : 2.0;
      const drawn::Json* dash =
          paint.IsObj() ? paint.Get("dash") : nullptr;
      const bool has_dash = dash && dash->IsObj();
      const double dash_on = has_dash ? dash->Num("on", 8.0) : 8.0;
      const double dash_off = has_dash ? dash->Num("off", 5.0) : 5.0;
      const double dash_offset =
          has_dash ? dash->Num("offset", 0.0) : 0.0;
      const std::string cap =
          paint.IsObj() ? paint.Text("cap", "butt") : "butt";
      const std::string join =
          paint.IsObj() ? paint.Text("join", "miter") : "miter";
      const std::string align =
          paint.IsObj() ? paint.Text("align", "center") : "center";
      auto set_style = [state, bump, has_dash, dash_on, dash_off,
                        dash_offset, cap, join, align](
                           double on, double off, double offset,
                           const std::string& next_cap,
                           const std::string& next_join,
                           const std::string& next_align) {
        drawn::DrawnEditor& ed = state->drawn_editor;
        std::string error;
        if (!ed.selected_layer.empty() &&
            !ed.SetStrokeStyle(ed.selected_layer, on, off, offset,
                               next_cap, next_join, next_align,
                               &error))
          ed.SetMessage(error, true);
        bump();
        (void)has_dash;
        (void)dash_on;
        (void)dash_off;
        (void)dash_offset;
        (void)cap;
        (void)join;
        (void)align;
      };
      auto dash_slider = [&](const std::string& label, double value,
                             double max_value, int channel) {
        return Column{
                   Text(label + " " +
                        std::to_string(static_cast<int>(value)))
                       .Style(Style(11.0F, p.text_secondary))
                       .LineLimit(1),
                   Slider(static_cast<float>(value))
                       .Range(0.0F, static_cast<float>(max_value))
                       .Step(1.0F)
                       .OnChanged([set_style, has_dash, dash_on,
                                   dash_off, dash_offset, cap, join,
                                   align, channel](float v) {
                         double on = has_dash ? dash_on : 8.0;
                         double off = dash_off;
                         double offset = dash_offset;
                         if (channel == 0) on = std::max(1.0F, v);
                         if (channel == 1) off = v;
                         if (channel == 2) offset = v;
                         set_style(on, off, offset, cap, join,
                                   align);
                       })
                       .With(Semantics{.label = label})}
            .With(Frame{.width = 78.0F},
                  CrossAlign(CrossAxisAlignment::Stretch));
      };
      style_rows.push_back(
          Row{Text("描边宽 " +
                   std::to_string(static_cast<int>(stroke_width)))
                  .Style(Style(12.0F, p.text_secondary)),
              Column{Slider(static_cast<float>(stroke_width))
                         .Range(0.5F, 40.0F)
                         .Step(0.5F)
                         .OnChanged([state, bump](float v) {
                           drawn::DrawnEditor& ed =
                               state->drawn_editor;
                           std::string error;
                           if (!ed.selected_layer.empty())
                             ed.SetStrokeWidth(ed.selected_layer,
                                               v, &error);
                           bump();
                         })
                         .With(Semantics{.label = "描边宽度"})}
                  .With(Frame{.width = 150.0F},
                        CrossAlign(CrossAxisAlignment::Stretch)),
              icon_button(
                  "dash", "虚线", has_dash,
                  [set_style, has_dash, dash_on, dash_off,
                   dash_offset, cap, join, align] {
                    set_style(has_dash ? 0.0 : dash_on, dash_off,
                              dash_offset, cap, join, align);
                  },
                  40.0F)}
              .With(Padding(EdgeInsets{2.0F, 12.0F, 0.0F, 12.0F}),
                    Spacing(8.0F),
                    CrossAlign(CrossAxisAlignment::Center),
                    Semantics{.label = "描边宽度虚线"}));
      if (has_dash)
        style_rows.push_back(
            Row{dash_slider("线段", dash_on, 40.0, 0),
                dash_slider("间隙", dash_off, 40.0, 1),
                dash_slider("偏移", dash_offset, 40.0, 2)}
                .With(Padding(EdgeInsets{0.0F, 12.0F, 2.0F, 12.0F}),
                      Spacing(8.0F),
                      CrossAlign(CrossAxisAlignment::Start),
                      Semantics{.label = "虚线参数"}));
      auto choice_row = [&](const char* label,
                            const std::vector<std::pair<
                                const char*, const char*>>& options,
                            const std::string& current, int which) {
        std::vector<View> cells;
        cells.push_back(Text(label)
                            .Style(Style(12.0F, p.text_secondary)));
        for (const auto& [icon, value] : options) {
          const std::string option_value = value;
          const std::string option_label =
              std::string(label) + " " + value;
          cells.push_back(icon_button(
              icon, option_label, current == option_value,
              [set_style, has_dash, dash_on, dash_off, dash_offset,
               cap, join, align, option_value, which] {
                set_style(has_dash ? dash_on : 0.0, dash_off,
                          dash_offset,
                          which == 0 ? option_value : cap,
                          which == 1 ? option_value : join,
                          which == 2 ? option_value : align);
              },
              40.0F));
        }
        return Row(std::move(cells))
            .With(Padding(EdgeInsets{0.0F, 12.0F, 2.0F, 12.0F}),
                  Spacing(6.0F),
                  CrossAlign(CrossAxisAlignment::Center),
                  Semantics{.label = std::string(label) + "选择"});
      };
      style_rows.push_back(choice_row(
          "端点",
          {{"capbutt", "butt"}, {"capround", "round"},
           {"capsquare", "square"}},
          cap, 0));
      style_rows.push_back(choice_row(
          "连接",
          {{"joinmiter", "miter"}, {"joinround", "round"},
           {"joinbevel", "bevel"}},
          join, 1));
      style_rows.push_back(choice_row(
          "对齐",
          {{"aligninside", "inside"}, {"aligncenter", "center"},
           {"alignoutside", "outside"}},
          align, 2));
    }

    style_panel =
        Column{ScrollView(Column(std::move(style_rows))
                              .With(CrossAlign(
                                  CrossAxisAlignment::Stretch)))
                   .With(Frame{.height = 340.0F})}
            .With(CrossAlign(CrossAxisAlignment::Stretch),
                  Background{p.surface},
                  Semantics{.label = "样式面板"})
            .Key("drawn-style-panel");
  }


  // C5 reference panel: import (project images / system file
  // picker copied into <library>/reference/), opacity, lock,
  // visibility, scale, fit/centre, nudge, remove.  The image
  // is editor-side state only (reference.json), never model.
  View reference_panel;
  {
    const drawn::ReferenceImage ref = editor.Reference();
    char status_buf[256];
    if (ref.present) {
      const std::string name =
          std::filesystem::path(ref.path).filename().string();
      std::snprintf(
          status_buf, sizeof(status_buf),
          "参考图状态 已导入 %s %dx%d 不透明度%d%% %s %s "
          "偏移%.0f,%.0f 缩放%d%%",
          name.c_str(), ref.image_w, ref.image_h,
          static_cast<int>(ref.opacity * 100 + 0.5),
          ref.locked ? "已锁定" : "未锁定",
          ref.visible ? "显示" : "隐藏", ref.offset_x,
          ref.offset_y, static_cast<int>(ref.scale * 100 + 0.5));
    } else {
      std::snprintf(status_buf, sizeof(status_buf),
                    "参考图状态 未导入");
    }
    const std::string ref_status = status_buf;
    std::vector<View> rows;
    rows.push_back(
        Row{icon_button("reference", "参考图", ref.present,
                        [state, bump] { bump(); }, 36.0F),
            Text(ref_status)
                .Style(Style(12.0F, p.text, true))
                .LineLimit(2)
                .With(Grow()),
            icon_button("close", "收起参考图", false,
                        [state, bump] {
                          state->drawn_show_reference = false;
                          bump();
                        },
                        36.0F)}
            .With(Padding(EdgeInsets{6.0F, 12.0F, 2.0F, 12.0F}),
                  Spacing(8.0F),
                  CrossAlign(CrossAxisAlignment::Center),
                  Semantics{.label = ref_status}));
    std::vector<View> import_cells;
    const std::vector<std::string> candidates =
        editor.ReferenceCandidates();
    for (std::size_t i = 0;
         i < candidates.size() && i < 12; ++i) {
      const std::string path = candidates[i];
      const std::string name =
          std::filesystem::path(path).filename().string();
      import_cells.push_back(small_button(
          "导入 " + name, false,
          [state, bump, callbacks, path, name] {
            std::string error;
            const bool ok =
                state->drawn_editor.SetReference(path, &error);
            state->drawn_ref_cache_path.clear();
            Probe(callbacks,
                  std::string("drawn_reference_import ") +
                      (ok ? name : error));
            bump();
          }));
    }
    if (candidates.empty())
      import_cells.push_back(
          Text("工程内无图片").Style(Style(12.0F, p.muted)));
    import_cells.push_back(small_button(
        "文件选择导入", false,
        [state, bump, callbacks, picker, tasks] {
          if (!picker || !picker->CanOpenFiles()) {
            state->drawn_editor.SetMessage(
                "当前环境不支持文件选择，无法导入参考图", true);
            bump();
            return;
          }
          tasks.Launch([state, bump, callbacks,
                        picker]() -> Task<void> {
            FilePickerFilter filter{
                .name = "参考图片",
                .extensions = {"png", "jpg", "jpeg"},
                .content_types = {"image/png", "image/jpeg"}};
            auto selected =
                co_await picker->OpenFileAsync(filter);
            if (!selected) co_return;
            std::error_code ec;
            const std::string dir =
                state->drawn_editor.library_dir + "/reference";
            std::filesystem::create_directories(dir, ec);
            const std::string dest = dir + "/" + selected->Name();
            if (!co_await selected->ImportToAsync(File(dest),
                                                  true)) {
              state->drawn_editor.SetMessage(
                  "参考图导入失败：无法读取所选文件", true);
              bump();
              co_return;
            }
            std::string error;
            const bool ok =
                state->drawn_editor.SetReference(dest, &error);
            state->drawn_ref_cache_path.clear();
            Probe(callbacks,
                  std::string("drawn_reference_import ") +
                      (ok ? selected->Name() : error));
            bump();
          });
        }));
    rows.push_back(
        ScrollView(Row(std::move(import_cells))
                       .With(Spacing(6.0F),
                             Padding(EdgeInsets{4.0F, 12.0F,
                                                4.0F, 12.0F}),
                             CrossAlign(
                                 CrossAxisAlignment::Center)))
            .ScrollAxis(Axis::Horizontal)
            .With(Frame{.height = 44.0F}));
    if (ref.present) {
      rows.push_back(
          Row{Text("不透明度").Style(Style(12.0F, p.text_secondary)),
              Column{Slider(static_cast<float>(ref.opacity * 100.0))
                         .Range(0.0F, 100.0F)
                         .Step(5.0F)
                         .OnChanged([state, bump, callbacks](
                                        float v) {
                           state->drawn_editor
                               .SetReferenceOpacity(v / 100.0);
                           Probe(callbacks,
                                 "drawn_reference_opacity " +
                                     std::to_string(
                                         static_cast<int>(v)));
                           bump();
                         })
                         .With(Semantics{
                             .label = "参考图不透明度"})}
                  .With(Frame{.width = 170.0F},
                        CrossAlign(CrossAxisAlignment::Stretch)),
              Text(std::to_string(
                       static_cast<int>(ref.opacity * 100 + 0.5)) +
                   "%")
                  .Style(Style(12.0F, p.text_secondary))}
              .With(Padding(EdgeInsets{2.0F, 12.0F, 2.0F, 12.0F}),
                    Spacing(8.0F),
                    CrossAlign(CrossAxisAlignment::Center)));
      rows.push_back(
          Row{Text("缩放").Style(Style(12.0F, p.text_secondary)),
              Column{Slider(static_cast<float>(ref.scale * 100.0))
                         .Range(5.0F, 500.0F)
                         .Step(5.0F)
                         .OnChanged([state, bump, callbacks](
                                        float v) {
                           state->drawn_editor
                               .SetReferenceScale(v / 100.0);
                           Probe(callbacks,
                                 "drawn_reference_scale " +
                                     std::to_string(
                                         static_cast<int>(v)));
                           bump();
                         })
                         .With(Semantics{.label = "参考图缩放"})}
                  .With(Frame{.width = 170.0F},
                        CrossAlign(CrossAxisAlignment::Stretch)),
              Text(std::to_string(
                       static_cast<int>(ref.scale * 100 + 0.5)) +
                   "%")
                  .Style(Style(12.0F, p.text_secondary))}
              .With(Padding(EdgeInsets{2.0F, 12.0F, 2.0F, 12.0F}),
                    Spacing(8.0F),
                    CrossAlign(CrossAxisAlignment::Center)));
      std::vector<View> action_cells;
      action_cells.push_back(small_button(
          ref.locked ? "解锁参考图" : "锁定参考图", !ref.locked,
          [state, bump, callbacks] {
            const bool locked =
                !state->drawn_editor.Reference().locked;
            state->drawn_editor.SetReferenceLocked(locked);
            Probe(callbacks,
                  std::string("drawn_reference_lock ") +
                      (locked ? "locked" : "unlocked"));
            bump();
          }));
      action_cells.push_back(small_button(
          ref.visible ? "隐藏参考图" : "显示参考图", !ref.visible,
          [state, bump, callbacks] {
            const bool visible =
                !state->drawn_editor.Reference().visible;
            state->drawn_editor.SetReferenceVisible(visible);
            Probe(callbacks,
                  std::string("drawn_reference_visible ") +
                      (visible ? "show" : "hide"));
            bump();
          }));
      action_cells.push_back(small_button(
          "适配参考图", false, [state, bump, callbacks] {
            state->drawn_editor.FitReference();
            Probe(callbacks, "drawn_reference_fit");
            bump();
          }));
      action_cells.push_back(small_button(
          "居中参考图", false, [state, bump, callbacks] {
            state->drawn_editor.CenterReference();
            Probe(callbacks, "drawn_reference_center");
            bump();
          }));
      action_cells.push_back(small_button(
          "移除参考图", false, [state, bump, callbacks] {
            state->drawn_editor.ClearReference();
            state->drawn_ref_cache_path.clear();
            Probe(callbacks, "drawn_reference_remove");
            bump();
          }));
      rows.push_back(
          ScrollView(Row(std::move(action_cells))
                         .With(Spacing(6.0F),
                               Padding(EdgeInsets{4.0F, 12.0F,
                                                  4.0F, 12.0F}),
                               CrossAlign(
                                   CrossAxisAlignment::Center)))
              .ScrollAxis(Axis::Horizontal)
              .With(Frame{.height = 44.0F}));
      std::vector<View> nudge_cells;
      const struct {
        const char* label;
        double dx, dy;
      } nudges[] = {{"参考图左移", -5, 0},
                    {"参考图右移", 5, 0},
                    {"参考图上移", 0, -5},
                    {"参考图下移", 0, 5}};
      for (const auto& nudge : nudges) {
        const double dx = nudge.dx, dy = nudge.dy;
        nudge_cells.push_back(small_button(
            nudge.label, false,
            [state, bump, callbacks, dx, dy] {
              state->drawn_editor.MoveReferenceBy(dx, dy);
              char buf[128];
              std::snprintf(
                  buf, sizeof(buf),
                  "drawn_reference_move offset=%.1f,%.1f",
                  state->drawn_editor.Reference().offset_x,
                  state->drawn_editor.Reference().offset_y);
              Probe(callbacks, buf);
              bump();
            }));
      }
      nudge_cells.push_back(
          Text("解锁后拖动画布空白处也可对齐")
              .Style(Style(11.0F, p.muted)));
      rows.push_back(
          ScrollView(Row(std::move(nudge_cells))
                         .With(Spacing(6.0F),
                               Padding(EdgeInsets{4.0F, 12.0F,
                                                  4.0F, 12.0F}),
                               CrossAlign(
                                   CrossAxisAlignment::Center)))
              .ScrollAxis(Axis::Horizontal)
              .With(Frame{.height = 44.0F}));
    }
    reference_panel =
        Column{ScrollView(Column(std::move(rows))
                              .With(CrossAlign(
                                  CrossAxisAlignment::Stretch)))
                   .With(Frame{.height = 252.0F})}
            .With(CrossAlign(CrossAxisAlignment::Stretch),
                  Background{p.surface},
                  Semantics{.label = "参考图面板"})
            .Key("drawn-reference-panel");
  }

  // C5 history panel: named/timestamped timeline, tap a row
  // to jump, undo/redo buttons, truncation notice.  History
  // is isolated per component, capped at 64 steps.
  View history_panel;
  {
    std::vector<View> rows;
    rows.push_back(
        Row{icon_button("history", "历史", false,
                        [state, bump] { bump(); }, 36.0F),
            Text("历史（上限64步，按组件隔离）")
                .Style(Style(13.0F, p.text, true))
                .With(Grow()),
            icon_button("undo", "撤销", false,
                        [state, bump, callbacks] {
                          std::string error;
                          const bool ok =
                              state->drawn_editor.UndoEdit(&error);
                          Probe(callbacks,
                                std::string("drawn_history_undo ") +
                                    (ok ? state->drawn_editor.message
                                        : error));
                          bump();
                        },
                        40.0F),
            icon_button("redo", "重做", false,
                        [state, bump, callbacks] {
                          std::string error;
                          const bool ok =
                              state->drawn_editor.RedoEdit(&error);
                          Probe(callbacks,
                                std::string("drawn_history_redo ") +
                                    (ok ? state->drawn_editor.message
                                        : error));
                          bump();
                        },
                        40.0F),
            icon_button("close", "收起历史", false,
                        [state, bump] {
                          state->drawn_show_history = false;
                          bump();
                        },
                        36.0F)}
            .With(Padding(EdgeInsets{6.0F, 12.0F, 2.0F, 12.0F}),
                  Spacing(8.0F),
                  CrossAlign(CrossAxisAlignment::Center),
                  Semantics{.label = "历史面板头"}));
    if (!editor.history_notice.empty())
      rows.push_back(
          Row{Text(editor.history_notice +
                   "（跳回旧步后编辑，后续步已丢弃）")
                  .Style(Style(12.0F, p.designer_red, true))}
              .With(Padding(EdgeInsets{2.0F, 12.0F, 2.0F, 12.0F}),
                    Semantics{.label = "历史提示 " +
                                       editor.history_notice}));
    const std::vector<drawn::HistoryStep> steps =
        editor.HistorySteps();
    for (std::size_t i = 0; i < steps.size(); ++i) {
      const drawn::HistoryStep& step = steps[i];
      char time_buf[16] = "--:--:--";
      if (step.timestamp_ms > 0) {
        const std::time_t secs =
            static_cast<std::time_t>(step.timestamp_ms / 1000);
        std::tm tm{};
        if (const std::tm* local = std::localtime(&secs)) {
          tm = *local;
          std::snprintf(time_buf, sizeof(time_buf),
                        "%02d:%02d:%02d", tm.tm_hour, tm.tm_min,
                        tm.tm_sec);
        }
      }
      const std::string label =
          "历史步 " + std::to_string(i) + " " + step.name + " " +
          time_buf + (step.is_current ? " 当前" : "");
      const int index = static_cast<int>(i);
      rows.push_back(
          Row{Text(std::to_string(i))
                  .Style(Style(12.0F, p.text_secondary))
                  .With(Frame{.width = 28.0F}),
              Text(step.name)
                  .Style(Style(13.0F,
                               step.is_current
                                   ? Color::Rgb(255, 255, 255)
                                   : p.text,
                               step.is_current))
                  .LineLimit(1)
                  .With(Grow()),
              Text(time_buf)
                  .Style(Style(12.0F,
                               step.is_current
                                   ? Color::Rgb(255, 255, 255)
                                   : p.text_secondary))}
              .With(Frame{.height = 36.0F},
                    Padding(EdgeInsets{0.0F, 12.0F, 0.0F, 12.0F}),
                    Spacing(8.0F),
                    CrossAlign(CrossAxisAlignment::Center),
                    Background{step.is_current
                                   ? Color::Rgb(236, 72, 153)
                                   : p.background},
                    CornerRadius(8.0F),
                    Semantics{.label = label})
              .Key("drawn-history-step-" + std::to_string(i))
              .OnClick([state, bump, callbacks, index] {
                std::string error;
                const bool ok =
                    state->drawn_editor.JumpToHistory(index,
                                                      &error);
                Probe(callbacks,
                      "drawn_history_jump " +
                          std::to_string(index) + " " +
                          (ok ? state->drawn_editor.message
                              : error));
                bump();
              }));
    }
    history_panel =
        Column{ScrollView(Column(std::move(rows))
                              .With(CrossAlign(
                                  CrossAxisAlignment::Stretch)))
                   .With(Frame{.height = 252.0F})}
            .With(CrossAlign(CrossAxisAlignment::Stretch),
                  Background{p.surface},
                  Semantics{.label = "历史面板"})
            .Key("drawn-history-panel");
  }

  View timeline =
      Row{Text("时间轴 " + editor.KeyframesSummary() +
               "（进度滑杆 scrub 0/25/50/75/100）")
              .Style(Style(12.0F, p.text_secondary))
              .LineLimit(1)
              .With(Grow())}
          .With(Frame{.height = 26.0F},
                Padding(EdgeInsets{0.0F, 12.0F, 0.0F, 12.0F}),
                CrossAlign(CrossAxisAlignment::Center),
                Background{p.surface});

  View text_row =
      Row{Column{TextField(drawn_text)
                     .Placeholder("槽位默认文本")
                     .Variant(TextFieldVariant::Outlined)
                     .OnChanged(
                         [drawn_text](const TextEditingValue& v) {
                           drawn_text = v;
                         })
                     .With(Frame{.height = 40.0F},
                           Semantics{.label = "槽位默认文本"})}
              .With(Grow(), CrossAlign(CrossAxisAlignment::Stretch)),
          small_button("改文本", false, [state, bump, drawn_text] {
            std::string error;
            state->drawn_editor.SetSelectedTextDefault(
                drawn_text->text, &error);
            bump();
          })}
          .With(Padding(EdgeInsets{4.0F, 12.0F, 4.0F, 12.0F}),
                Spacing(8.0F),
                CrossAlign(CrossAxisAlignment::Center),
                Background{p.surface});

  View path_row =
      Row{Column{TextField(drawn_path)
                     .Placeholder("库目录（library.json 所在目录）")
                     .Variant(TextFieldVariant::Outlined)
                     .OnChanged(
                         [drawn_path](const TextEditingValue& v) {
                           drawn_path = v;
                         })
                     .With(Frame{.height = 40.0F},
                           Semantics{.label = "库目录"})}
              .With(Grow(), CrossAlign(CrossAxisAlignment::Stretch)),
          small_button("打开", false, [state, bump, drawn_path,
                                       drawn_text] {
            std::string error;
            if (state->drawn_editor.LoadLibrary(drawn_path->text,
                                                &error)) {
              for (const drawn::LayerInfo& info :
                   state->drawn_editor.Layers())
                if (info.kind == "text") {
                  state->drawn_editor.selected_layer = info.id;
                  drawn_text = TextEditingValue::FromText(
                      state->drawn_editor.SelectedTextDefault());
                  break;
                }
            }
            bump();
          })}
          .With(Padding(EdgeInsets{4.0F, 12.0F, 8.0F, 12.0F}),
                Spacing(8.0F),
                CrossAlign(CrossAxisAlignment::Center),
                Background{p.surface});

  // Completeness report (§8.6 editor subset): named issues +
  // not_checked, never silently counted as passed.
  View validation_panel;
  if (state->drawn_show_validation) {
    const drawn::ValidationReport report = editor.Validate();
    std::vector<View> rows;
    rows.push_back(
        Row{Text("完整性校验 error " +
                 std::to_string(report.errors()) + " warning " +
                 std::to_string(report.warnings()) + " 未判 " +
                 std::to_string(report.not_checked.size()))
                .Style(Style(13.0F, p.text, true))
                .With(Grow())}
            .With(Padding(EdgeInsets{6.0F, 12.0F, 2.0F, 12.0F}),
                  Semantics{.label = "完整性校验报告"}));
    for (const drawn::ValidationIssue& issue : report.issues)
      rows.push_back(
          Row{Text(issue.severity + " " + issue.code + " " +
                   issue.component + " " + issue.location)
                  .Style(Style(12.0F, issue.severity == "error"
                                          ? p.fail
                                          : p.text))
                  .LineLimit(1)
                  .With(Grow())}
              .With(Frame{.height = 24.0F},
                    Padding(EdgeInsets{0.0F, 12.0F, 0.0F, 12.0F}),
                    Semantics{.label = "校验项 " + issue.code}));
    for (const std::string& item : report.not_checked)
      rows.push_back(
          Row{Text("未判 " + item)
                  .Style(Style(12.0F, p.text_secondary))
                  .LineLimit(1)
                  .With(Grow())}
              .With(Frame{.height = 24.0F},
                    Padding(EdgeInsets{0.0F, 12.0F, 0.0F, 12.0F}),
                    Semantics{.label = "校验未判 " + item}));
    if (report.issues.empty())
      rows.push_back(
          Row{Text("无问题项")
                  .Style(Style(12.0F, p.success))
                  .With(Grow())}
              .With(Frame{.height = 24.0F},
                    Padding(EdgeInsets{0.0F, 12.0F, 0.0F, 12.0F})));
    validation_panel =
        Column{ScrollView(Column(std::move(rows))
                              .With(CrossAlign(
                                  CrossAxisAlignment::Stretch)))
                   .With(Frame{.height = 118.0F})}
            .With(CrossAlign(CrossAxisAlignment::Stretch),
                  Background{p.surface});
  }

  // Behavior composition panel (P2): list + add primitive +
  // parameter edit, rendered from drawn_editor's generic
  // primitive table (host hardcodes no primitive/schema).
  // Preview stays the actual evaluated scene on the canvas;
  // declared preview actions (toggle-open / cycle-offset)
  // drive editor.behavior_state so overlay/scroll render.
  View behavior_panel;
  if (state->drawn_show_behaviors) {
    std::vector<View> rows;
    rows.push_back(
        Row{Text("行为组合 · " + editor.component_id)
                .Style(Style(13.0F, p.text, true))
                .With(Grow()),
            small_button(
                "进度绑定", editor.use_progress_binding,
                [state, bump] {
                  state->drawn_editor.use_progress_binding =
                      !state->drawn_editor.use_progress_binding;
                  bump();
                })}
            .With(Padding(EdgeInsets{6.0F, 12.0F, 2.0F, 12.0F}),
                  Spacing(6.0F),
                  CrossAlign(CrossAxisAlignment::Center),
                  Semantics{.label = "行为组合面板"}));
    const std::vector<drawn::BehaviorInfo> behaviors =
        editor.Behaviors();
    if (behaviors.empty())
      rows.push_back(
          Row{Text("无行为：在下方添加原语")
                  .Style(Style(12.0F, p.text_secondary))
                  .With(Grow())}
              .With(Frame{.height = 24.0F},
                    Padding(EdgeInsets{0.0F, 12.0F, 0.0F, 12.0F})));
    for (const drawn::BehaviorInfo& info : behaviors) {
      const drawn::BehaviorPrimitiveSpec* spec =
          drawn::FindPrimitive(info.primitive);
      const bool selected = info.id == editor.selected_behavior;
      std::vector<View> cells;
      cells.push_back(
          Text((selected ? "● " : "○ ") + info.id + " · " +
               (spec ? spec->label : info.primitive))
              .Style(Style(13.0F, selected ? p.primary : p.text,
                           selected))
              .LineLimit(1)
              .With(Grow()));
      if (spec && spec->preview == "toggle-open") {
        const bool open =
            editor.BehaviorStateBool(info.id, "open");
        cells.push_back(small_button(
            open ? "浮层关" : "浮层开", open,
            [state, bump, info, open] {
              state->drawn_editor.SetBehaviorStateValue(
                  info.id, "open", drawn::Json::BoolOf(!open));
              bump();
            }));
      } else if (spec && spec->preview == "cycle-offset") {
        cells.push_back(small_button(
            "偏移+40", false, [state, bump, info] {
              drawn::DrawnEditor& ed = state->drawn_editor;
              double offset = 0;
              const auto it = ed.behavior_state.find(info.id);
              if (it != ed.behavior_state.end())
                if (const drawn::Json* arr =
                        it->second.Get("offset");
                    arr && arr->IsArr() && arr->arr.size() >= 2)
                  offset = arr->arr[1].num;
              offset = offset >= 160 ? 0 : offset + 40;
              ed.SetBehaviorStateValue(
                  info.id, "offset",
                  drawn::Json::ArrOf({drawn::Json::NumOf(0),
                                      drawn::Json::NumOf(offset)}));
              bump();
            }));
      } else if (spec && spec->preview == "cycle-text") {
        // Declared text preview cycle: placeholder -> text+
        // selection -> composing -> placeholder.  Drives the
        // contract behavior_state so the canvas renders the
        // evaluated placeholder/caret/selection/composition.
        cells.push_back(small_button(
            "文本预览", false, [state, bump, info] {
              drawn::DrawnEditor& ed = state->drawn_editor;
              std::string text;
              const auto it = ed.behavior_state.find(info.id);
              if (it != ed.behavior_state.end())
                text = it->second.Text("text");
              drawn::Json next = drawn::Json::ObjOf({});
              if (text.empty()) {
                next.Set("text", drawn::Json::StrOf("你好"));
                next.Set("caret", drawn::Json::IntOf(2));
                next.Set("selStart", drawn::Json::IntOf(0));
                next.Set("selEnd", drawn::Json::IntOf(2));
                next.Set("composing", drawn::Json{});
              } else if (text == "你好") {
                next.Set("text", drawn::Json::StrOf("你好ni"));
                next.Set("caret", drawn::Json::IntOf(4));
                next.Set("selStart", drawn::Json::IntOf(4));
                next.Set("selEnd", drawn::Json::IntOf(4));
                next.Set(
                    "composing",
                    drawn::Json::ObjOf(
                        {{"start", drawn::Json::IntOf(2)},
                         {"end", drawn::Json::IntOf(4)},
                         {"text", drawn::Json::StrOf("ni")}}));
              } else {
                next.Set("text", drawn::Json::StrOf(""));
                next.Set("caret", drawn::Json::IntOf(0));
                next.Set("selStart", drawn::Json::IntOf(0));
                next.Set("selEnd", drawn::Json::IntOf(0));
                next.Set("composing", drawn::Json{});
              }
              ed.behavior_state[info.id] = std::move(next);
              bump();
            }));
      }
      if (selected)
        cells.push_back(small_button(
            "删除行为", false, [state, bump, info] {
              std::string error;
              state->drawn_editor.RemoveBehavior(info.id, &error);
              bump();
            }));
      rows.push_back(
          Row(std::move(cells))
              .With(Frame{.height = 32.0F},
                    Padding(EdgeInsets{0.0F, 12.0F, 0.0F, 12.0F}),
                    Spacing(6.0F),
                    CrossAlign(CrossAxisAlignment::Center),
                    Background{selected ? p.background
                                        : p.surface},
                    Semantics{.label = "行为 " + info.id})
              .Key("drawn-behavior-" + info.id)
              .OnClick([state, bump, info] {
                state->drawn_editor.selected_behavior = info.id;
                state->drawn_behavior_param.clear();
                bump();
              }));
    }
    // Add-primitive rows from the declared table (wired only).
    std::vector<View> add_row;
    int add_count = 0;
    for (const drawn::BehaviorPrimitiveSpec& spec :
         drawn::BehaviorPrimitives()) {
      if (!spec.wired) continue;
      add_row.push_back(small_button(
          "+" + spec.label, false,
          [state, bump, spec] {
            std::string error;
            state->drawn_editor.AddBehavior(spec.primitive,
                                            &error);
            state->drawn_behavior_param.clear();
            bump();
          }));
      if (++add_count % 5 == 0) {
        rows.push_back(
            Row(std::move(add_row))
                .With(Frame{.height = 36.0F},
                      Padding(
                          EdgeInsets{0.0F, 12.0F, 0.0F, 12.0F}),
                      Spacing(6.0F),
                      CrossAlign(CrossAxisAlignment::Center)));
        add_row.clear();
      }
    }
    if (!add_row.empty())
      rows.push_back(
          Row(std::move(add_row))
              .With(Frame{.height = 36.0F},
                    Padding(EdgeInsets{0.0F, 12.0F, 0.0F, 12.0F}),
                    Spacing(6.0F),
                    CrossAlign(CrossAxisAlignment::Center)));
    // Parameter edit for the selected behavior.
    const drawn::BehaviorInfo* selected_info = nullptr;
    for (const drawn::BehaviorInfo& info : behaviors)
      if (info.id == editor.selected_behavior)
        selected_info = &info;
    if (selected_info) {
      const drawn::BehaviorPrimitiveSpec* spec =
          drawn::FindPrimitive(selected_info->primitive);
      const std::string bid = selected_info->id;
      if (spec && !spec->params.empty()) {
        std::string param_name = state->drawn_behavior_param;
        const drawn::BehaviorParamSpec* param = nullptr;
        for (const drawn::BehaviorParamSpec& candidate :
             spec->params)
          if (candidate.name == param_name) param = &candidate;
        if (!param) {
          param = &spec->params.front();
          param_name = param->name;
        }
        const drawn::BehaviorParamSpec param_copy = *param;
        rows.push_back(
            Row{small_button(
                    "参数 " + param_name + ":" + param->type, false,
                    [state, bump, spec, param_name,
                     drawn_behavior_value] {
                      std::size_t next = 0;
                      for (std::size_t i = 0;
                           i < spec->params.size(); ++i)
                        if (spec->params[i].name == param_name)
                          next = (i + 1) % spec->params.size();
                      state->drawn_behavior_param =
                          spec->params[next].name;
                      std::string current;
                      for (const drawn::BehaviorInfo& info :
                           state->drawn_editor.Behaviors())
                        if (info.id ==
                            state->drawn_editor.selected_behavior)
                          if (const drawn::Json* params =
                                  info.entry.Get("params"))
                            if (const drawn::Json* value =
                                    params->Get(
                                        state->drawn_behavior_param
                                            .c_str()))
                              current = FormatParamValue(*value);
                      drawn_behavior_value =
                          TextEditingValue::FromText(current);
                      bump();
                    }),
                Column{TextField(drawn_behavior_value)
                           .Placeholder("参数值（数组逗号分隔）")
                           .Variant(TextFieldVariant::Outlined)
                           .OnChanged(
                               [drawn_behavior_value](
                                   const TextEditingValue& v) {
                                 drawn_behavior_value = v;
                               })
                           .With(Frame{.height = 40.0F},
                                 Semantics{.label = "行为参数值"})}
                    .With(Grow(),
                          CrossAlign(
                              CrossAxisAlignment::Stretch)),
                small_button(
                    "改参", false,
                    [state, bump, bid, param_copy,
                     drawn_behavior_value] {
                      drawn::Json value;
                      std::string error;
                      if (ParseParamText(param_copy,
                                         drawn_behavior_value->text,
                                         &value))
                        state->drawn_editor.SetBehaviorParam(
                            bid, param_copy.name, value, &error);
                      bump();
                    })}
                .With(Padding(EdgeInsets{4.0F, 12.0F, 4.0F, 12.0F}),
                      Spacing(8.0F),
                      CrossAlign(CrossAxisAlignment::Center)));
      }
      // property/event wiring cyclers (declared ids + 无).
      auto field_button = [&](const char* field,
                              const char* list_field,
                              const char* label) {
        std::vector<std::string> choices{""};
        if (const drawn::Json* list =
                editor.component.Get(list_field);
            list && list->IsArr())
          for (const drawn::Json& entry : list->arr)
            choices.push_back(entry.Text("id"));
        std::string current;
        if (selected_info) current = selected_info->entry.Text(field);
        return small_button(
            std::string(label) + " " +
                (current.empty() ? std::string("无") : current),
            false,
            [state, bump, bid, field, choices, current] {
              std::size_t next = 0;
              for (std::size_t i = 0; i < choices.size(); ++i)
                if (choices[i] == current)
                  next = (i + 1) % choices.size();
              std::string error;
              state->drawn_editor.SetBehaviorField(
                  bid, field, choices[next], &error);
              bump();
            });
      };
      rows.push_back(
          Row{field_button("property", "properties", "属性"),
              field_button("event", "events", "事件")}
              .With(Frame{.height = 36.0F},
                    Padding(EdgeInsets{0.0F, 12.0F, 0.0F, 12.0F}),
                    Spacing(6.0F),
                    CrossAlign(CrossAxisAlignment::Center)));
    }
    // Root settings (P3): rendered from drawn_editor's
    // RootSettings() declaration (insets/keyboardAvoidance/
    // darkMode); host hardcodes no root schema.  The keyboard
    // preview button drives behavior_state root
    // keyboardHeight so pan/resize render on the canvas.
    {
      const std::vector<drawn::RootSettingSpec>& root_specs =
          drawn::RootSettings();
      const drawn::RootSettingSpec* root_spec = nullptr;
      for (const drawn::RootSettingSpec& candidate : root_specs)
        if (candidate.name == state->drawn_root_setting)
          root_spec = &candidate;
      if (!root_spec) root_spec = &root_specs.front();
      const drawn::RootSettingSpec root_copy = *root_spec;
      double keyboard_h = 0;
      const auto root_it = editor.behavior_state.find("root");
      if (root_it != editor.behavior_state.end())
        keyboard_h = root_it->second.Num("keyboardHeight");
      rows.push_back(
          Row{Text("根容器 · " +
                   drawn::RootOf(editor.library).Text(
                       "name", "root"))
                  .Style(Style(13.0F, p.text, true))
                  .With(Grow()),
              small_button(
                  keyboard_h > 0 ? "键盘关" : "键盘预览",
                  keyboard_h > 0, [state, bump, keyboard_h] {
                    state->drawn_editor.SetBehaviorStateValue(
                        "root", "keyboardHeight",
                        drawn::Json::NumOf(keyboard_h > 0
                                               ? 0
                                               : 240));
                    bump();
                  })}
              .With(Padding(EdgeInsets{6.0F, 12.0F, 2.0F, 12.0F}),
                    Spacing(6.0F),
                    CrossAlign(CrossAxisAlignment::Center),
                    Semantics{.label = "根容器设置"}));
      rows.push_back(
          Row{small_button(
                  "根设置 " + root_copy.label + ":" +
                      FormatParamValue(editor.RootSettingValue(
                          root_copy.name)),
                  false,
                  [state, bump, root_copy, drawn_root_value] {
                    const std::vector<drawn::RootSettingSpec>&
                        specs = drawn::RootSettings();
                    std::size_t next = 0;
                    for (std::size_t i = 0; i < specs.size(); ++i)
                      if (specs[i].name == root_copy.name)
                        next = (i + 1) % specs.size();
                    state->drawn_root_setting = specs[next].name;
                    drawn_root_value = TextEditingValue::FromText(
                        FormatParamValue(
                            state->drawn_editor.RootSettingValue(
                                specs[next].name)));
                    bump();
                  }),
              Column{TextField(drawn_root_value)
                         .Placeholder("根设置值")
                         .Variant(TextFieldVariant::Outlined)
                         .OnChanged(
                             [drawn_root_value](
                                 const TextEditingValue& v) {
                               drawn_root_value = v;
                             })
                         .With(Frame{.height = 40.0F},
                               Semantics{.label = "根设置值"})}
                  .With(Grow(),
                        CrossAlign(CrossAxisAlignment::Stretch)),
              small_button(
                  "改根设置", false,
                  [state, bump, root_copy, drawn_root_value] {
                    drawn::Json value;
                    std::string error;
                    if (ParseValueText(root_copy.type,
                                       drawn_root_value->text,
                                       &value))
                      state->drawn_editor.SetRootSetting(
                          root_copy.name, value, &error);
                    bump();
                  })}
              .With(Padding(EdgeInsets{4.0F, 12.0F, 4.0F, 12.0F}),
                    Spacing(8.0F),
                    CrossAlign(CrossAxisAlignment::Center)));
    }
    behavior_panel =
        Column{ScrollView(Column(std::move(rows))
                              .With(CrossAlign(
                                  CrossAxisAlignment::Stretch)))
                   .With(Frame{.height = 248.0F})}
            .With(CrossAlign(CrossAxisAlignment::Stretch),
                  Background{p.surface});
  }

  // Token edit (§3③): cycle the current theme's token table,
  // type a hex value, apply -- every referencing component /
  // nested instance re-evaluates with the new colour.
  std::vector<std::string> token_names;
  if (const drawn::Json* tokens = editor.library.Get("tokens");
      tokens && tokens->IsObj())
    if (const drawn::Json* table =
            tokens->Get(editor.dark ? "dark" : "light");
        table && table->IsObj())
      for (const auto& [name, value] : table->obj)
        token_names.push_back(name);
  std::string token_name = state->drawn_token_name;
  if (std::find(token_names.begin(), token_names.end(),
                token_name) == token_names.end())
    token_name = std::find(token_names.begin(), token_names.end(),
                           "primary") != token_names.end()
                     ? "primary"
                     : token_names.empty() ? "" : token_names.front();
  View token_row =
      Row{small_button(
              "令牌 " + (token_name.empty() ? std::string("无")
                                            : token_name),
              false,
              [state, bump, token_names, drawn_token] {
                if (token_names.empty()) return;
                std::size_t next = 0;
                for (std::size_t i = 0; i < token_names.size(); ++i)
                  if (token_names[i] == state->drawn_token_name)
                    next = (i + 1) % token_names.size();
                state->drawn_token_name = token_names[next];
                const drawn::DrawnEditor& ed = state->drawn_editor;
                if (const drawn::Json* tokens =
                        ed.library.Get("tokens");
                    tokens && tokens->IsObj())
                  if (const drawn::Json* table = tokens->Get(
                          ed.dark ? "dark" : "light");
                      table && table->IsObj())
                    if (const drawn::Json* value =
                            table->Get(state->drawn_token_name.c_str());
                        value &&
                        value->kind == drawn::Json::Kind::Str)
                      drawn_token =
                          TextEditingValue::FromText(value->str);
                bump();
              }),
          Column{TextField(drawn_token)
                     .Placeholder("#RRGGBBAA")
                     .Variant(TextFieldVariant::Outlined)
                     .OnChanged(
                         [drawn_token](const TextEditingValue& v) {
                           drawn_token = v;
                         })
                     .With(Frame{.height = 40.0F},
                           Semantics{.label = "令牌值"})}
              .With(Grow(), CrossAlign(CrossAxisAlignment::Stretch)),
          small_button("改令牌", false,
                       [state, bump, drawn_token, token_name] {
                         std::string error;
                         state->drawn_editor.SetToken(
                             state->drawn_editor.dark ? "dark"
                                                      : "light",
                             token_name, drawn_token->text,
                             &error);
                         bump();
                       })}
          .With(Padding(EdgeInsets{4.0F, 12.0F, 4.0F, 12.0F}),
                Spacing(8.0F),
                CrossAlign(CrossAxisAlignment::Center),
                Background{p.surface});

  auto hscroll_bar = [](View bar) {
    return ScrollView(std::move(bar))
        .ScrollAxis(Axis::Horizontal)
        .With(Frame{.height = kDrawnBarH});
  };
  // Bottom timeline: keyframe thumbnails (actual scene at
  // 0/25/50/75/100%), playhead on the nearest step, play/pause
  // via HuxerUI Delay task loop (SDK task.h).
  std::vector<View> thumb_cells;
  thumb_cells.push_back(icon_button(
      state->drawn_playing ? "pause" : "play",
      state->drawn_playing ? "暂停" : "播放", state->drawn_playing,
      [state, bump, tasks] {
        state->drawn_playing = !state->drawn_playing;
        const int gen = ++state->drawn_play_gen;
        if (state->drawn_playing) {
          tasks.Launch([state, bump, gen]() -> Task<void> {
            while (state->drawn_playing &&
                   state->drawn_play_gen == gen) {
              co_await Delay(std::chrono::milliseconds(60));
              if (!state->drawn_playing ||
                  state->drawn_play_gen != gen)
                break;
              double next = state->drawn_editor.progress + 0.05;
              if (next > 1.0) next = 0.0;
              state->drawn_editor.progress = next;
              bump();
            }
          });
        }
        bump();
      }));
  for (int step = 0; step < 5; ++step) {
    drawn::EvalOptions thumb_options = options;
    thumb_options.progress = step * 0.25;
    thumb_options.progress_set = true;
    const auto thumb_scene = scene;
    const bool current =
        std::abs(editor.progress - step * 0.25) < 0.13;
    View thumb =
        Canvas([thumb_scene, thumb_options, p, state, step](
                   PaintContext& paint,
                                               Size size) {
          paint.DrawRect(Rect{0.0F, 0.0F, size.width, size.height},
                         Color::Rgb(255, 255, 255),
                         CornerRadii{6.0F});
          if (thumb_scene->valid)
            DrawSceneCmds(paint, *thumb_scene, thumb_options,
                          Rect{0.0F, 0.0F, size.width, size.height},
                          8.0F, {}, 0,
                          &state->drawn_thumb_caches[step]);
        })
            .With(Frame{.width = 56.0F, .height = 40.0F},
                  CornerRadius(6.0F));
    thumb_cells.push_back(
        Column{std::move(thumb),
               Text(std::to_string(step * 25) + "%" +
                    (current ? " ▼" : ""))
                   .Style(Style(11.0F,
                                current ? Color::Rgb(236, 72, 153)
                                        : p.text_secondary,
                                current))}
            .With(Spacing(2.0F),
                  CrossAlign(CrossAxisAlignment::Center),
                  Padding(EdgeInsets{4.0F, 4.0F, 4.0F, 4.0F}),
                  Background{current ? p.background : p.surface},
                  Border{.color = current
                                      ? Color::Rgb(236, 72, 153)
                                      : p.divider,
                         .width = current ? 2.0F : 1.0F},
                  CornerRadius(8.0F),
                  Semantics{.label = "关键帧 " +
                                     std::to_string(step * 25) +
                                     "%"})
            .Key("drawn-keyframe-" + std::to_string(step))
            .OnClick([state, bump, step] {
              state->drawn_editor.SetProgressStep(step);
              bump();
            }));
  }
  thumb_cells.push_back(
      Text("播放头 " + std::to_string(progress_pct) + "% · " +
           editor.KeyframesSummary())
          .Style(Style(12.0F, p.text_secondary))
          .LineLimit(1)
          .With(Semantics{.label = "播放头 " +
                                   std::to_string(progress_pct) +
                                   "%"}));
  View timeline_bar =
      ScrollView(Row(std::move(thumb_cells))
                     .With(Spacing(6.0F),
                           Padding(EdgeInsets{4.0F, 8.0F, 4.0F,
                                              8.0F}),
                           CrossAlign(CrossAxisAlignment::Center),
                           Background{p.surface}))
          .ScrollAxis(Axis::Horizontal)
          .With(Frame{.height = 76.0F})
          .Key("drawn-timeline");
  // Layer track + state track (separate rows).
  std::vector<View> layer_track_cells;
  layer_track_cells.push_back(icon_button(
      "layers", "图层轨", false, [state, bump] { bump(); }, 32.0F));
  for (const drawn::LayerInfo& info : editor.Layers()) {
    const bool selected = info.id == editor.selected_layer;
    layer_track_cells.push_back(
        Row{Text(info.id)
                .Style(Style(12.0F,
                             selected ? Color::Rgb(255, 255, 255)
                                      : p.text,
                             selected))}
            .With(Frame{.height = 30.0F},
                  Padding(EdgeInsets{0.0F, 12.0F, 0.0F, 12.0F}),
                  CrossAlign(CrossAxisAlignment::Center),
                  Background{selected ? Color::Rgb(236, 72, 153)
                                      : p.background},
                  CornerRadius(8.0F),
                  Semantics{.label = "图层 " + info.id})
            .Key("drawn-track-layer-" + info.id)
            .OnClick([state, bump, drawn_text, info] {
              state->drawn_editor.selected_layer = info.id;
              if (info.kind == "text")
                drawn_text = TextEditingValue::FromText(
                    state->drawn_editor.SelectedTextDefault());
              bump();
            }));
  }
  View layer_track =
      ScrollView(Row(std::move(layer_track_cells))
                     .With(Spacing(6.0F),
                           Padding(EdgeInsets{0.0F, 8.0F, 0.0F,
                                              8.0F}),
                           CrossAlign(CrossAxisAlignment::Center),
                           Background{p.surface}))
          .ScrollAxis(Axis::Horizontal)
          .With(Frame{.height = 38.0F})
          .Key("drawn-layer-track");
  std::vector<View> state_track_cells;
  state_track_cells.push_back(icon_button(
      "flag", "状态轨", false, [state, bump] { bump(); }, 32.0F));
  for (const char* name :
       {"normal", "hover", "focused", "pressed", "selected",
        "expanded", "disabled"}) {
    const bool selected = editor.state == name;
    const std::string state_name = name;
    state_track_cells.push_back(
        Row{Text(state_name)
                .Style(Style(12.0F,
                             selected ? Color::Rgb(255, 255, 255)
                                      : p.text,
                             selected))}
            .With(Frame{.height = 30.0F},
                  Padding(EdgeInsets{0.0F, 8.0F, 0.0F, 8.0F}),
                  CrossAlign(CrossAxisAlignment::Center),
                  Background{selected ? Color::Rgb(236, 72, 153)
                                      : p.background},
                  CornerRadius(8.0F),
                  Semantics{.label = "状态轨 " + state_name})
            .Key("drawn-track-state-" + state_name)
            .OnClick([state, bump, state_name] {
              state->drawn_editor.state = state_name;
              state->drawn_editor.pressed = false;
              bump();
            }));
  }
  View state_track =
      ScrollView(Row(std::move(state_track_cells))
                     .With(Spacing(6.0F),
                           Padding(EdgeInsets{0.0F, 8.0F, 0.0F,
                                              8.0F}),
                           CrossAlign(CrossAxisAlignment::Center),
                           Background{p.surface}))
          .ScrollAxis(Axis::Horizontal)
          .With(Frame{.height = 38.0F})
          .Key("drawn-state-track");
  // Bottom action bar: undo/redo/copy/paste/flip/delete/more
  // + boolean (并/交/差/异或) and node-type (角点/平滑/对称).
  View bottom_bar =
      Row{icon_button("undo", "撤销", false, [state, bump] {
            std::string error;
            state->drawn_editor.UndoEdit(&error);
            bump();
          }),
          icon_button("redo", "重做", false, [state, bump] {
            std::string error;
            state->drawn_editor.RedoEdit(&error);
            bump();
          }),
          icon_button("copy", "复制", false, [state, bump] {
            std::string error;
            state->drawn_editor.CopyLayer(
                state->drawn_editor.selected_layer, &error);
            bump();
          }),
          icon_button("paste", "粘贴", false, [state, bump] {
            std::string error;
            state->drawn_editor.PasteLayer(&error);
            bump();
          }),
          icon_button("flipx", "翻转X", false, [state, bump] {
            std::string error;
            state->drawn_editor.FlipLayer(
                state->drawn_editor.selected_layer, true, &error);
            bump();
          }),
          icon_button("flipy", "翻转Y", false, [state, bump] {
            std::string error;
            state->drawn_editor.FlipLayer(
                state->drawn_editor.selected_layer, false, &error);
            bump();
          }),
          icon_button("trash", "删除", false, [state, bump] {
            std::string error;
            state->drawn_editor.DeleteLayer(
                state->drawn_editor.selected_layer, &error);
            bump();
          }),
          icon_button("more", state->drawn_show_more ? "收起更多" : "更多",
                       state->drawn_show_more, [state, bump] {
                         state->drawn_show_more =
                             !state->drawn_show_more;
                         bump();
                       }),
          // Boolean/node-type actions: always-visible bottom
          // bar (hscroll-reachable). In the 更多 panel's
          // hand_bar they fell outside the page scroll area
          // and were missing from the semantics tree.
          // C2 node types act on the last touched anchor.
          icon_button("corner", "角点",
                       editor.AnchorTypeOf(
                           state->drawn_sel_anchor) == "corner",
                       [state, bump] {
                         std::string error;
                         state->drawn_editor.SetAnchorType(
                             state->drawn_sel_anchor, "corner",
                             &error);
                         bump();
                       }),
          icon_button("smooth", "平滑",
                       editor.AnchorTypeOf(
                           state->drawn_sel_anchor) == "smooth",
                       [state, bump] {
                         std::string error;
                         state->drawn_editor.SetAnchorType(
                             state->drawn_sel_anchor, "smooth",
                             &error);
                         bump();
                       }),
          icon_button("symmetric", "对称",
                       editor.AnchorTypeOf(
                           state->drawn_sel_anchor) == "symmetric",
                       [state, bump] {
                         std::string error;
                         state->drawn_editor.SetAnchorType(
                             state->drawn_sel_anchor, "symmetric",
                             &error);
                         bump();
                       }),
          // C2 boolean: selected layer with the layer below it
          // (else above); result replaces both.
          icon_button("bool-union", "并集", false,
                      [state, bump] {
                        std::string error;
                        state->drawn_editor.BooleanLayers(
                            "union", BooleanOtherLayer(*state),
                            &error);
                        bump();
                      },
                      44.0F, "并"),
          icon_button("bool-intersect", "交集", false,
                      [state, bump] {
                        std::string error;
                        state->drawn_editor.BooleanLayers(
                            "intersect", BooleanOtherLayer(*state),
                            &error);
                        bump();
                      },
                      44.0F, "交"),
          icon_button("bool-diff", "差集", false,
                      [state, bump] {
                        std::string error;
                        state->drawn_editor.BooleanLayers(
                            "difference", BooleanOtherLayer(*state),
                            &error);
                        bump();
                      },
                      44.0F, "差"),
          icon_button("bool-xor", "异或", false,
                      [state, bump] {
                        std::string error;
                        state->drawn_editor.BooleanLayers(
                            "xor", BooleanOtherLayer(*state),
                            &error);
                        bump();
                      },
                      44.0F, "异或")}
          .With(Frame{.height = kDrawnBarH},
                Padding(EdgeInsets{0.0F, 8.0F, 0.0F, 8.0F}),
                Spacing(6.0F),
                CrossAlign(CrossAxisAlignment::Center),
                Background{p.surface})
          .Key("drawn-bottom-bar");

  View message_row =
      Row{Text(editor.message)
              .Style(Style(12.0F, editor.message_error ? p.fail
                                                       : p.success))
              .LineLimit(1)
              .With(Grow())}
          .With(Frame{.height = 24.0F},
                Padding(EdgeInsets{0.0F, 12.0F, 0.0F, 12.0F}),
                CrossAlign(CrossAxisAlignment::Center),
                Background{p.surface});

  // Brush panel: shown while the 画笔 tool is active
  // (Freehand + brush_mode).  Preset row, size/parameter
  // steppers, custom-tip canvas, pack load/export.  Every
  // control carries a judgeable Semantics label.
  View brush_panel;
  const bool brush_panel_on =
      editor.tool == drawn::Tool::Freehand && editor.brush_mode;
  if (brush_panel_on) {
    std::vector<View> preset_cells;
    preset_cells.push_back(icon_button(
        "collapse", "收起画笔面板", false,
        [state, bump] {
          state->drawn_show_brush = false;
          bump();
        },
        36.0F));
    for (const drawn::Json& def : editor.AvailableBrushes()) {
      const std::string bid = def.Text("id");
      const bool active = editor.brush_id == bid;
      // Stroke-preview icon per preset; name on long-press.
      preset_cells.push_back(icon_button(
          "brush-" + bid, def.Text("name"), active,
          [state, bump, bid, callbacks] {
            std::string error;
            state->drawn_editor.SelectBrush(bid, &error);
            Probe(callbacks, "drawn_brush " + bid);
            bump();
          },
          44.0F, "画笔预设 " + bid));
    }
    View preset_row =
        ScrollView(Row(std::move(preset_cells))
                       .With(Spacing(6.0F),
                             Padding(EdgeInsets{4.0F, 8.0F, 4.0F,
                                                8.0F}),
                             CrossAlign(
                                 CrossAxisAlignment::Center),
                             Background{p.surface}))
            .ScrollAxis(Axis::Horizontal)
            .With(Frame{.height = 42.0F})
            .Key("brush-preset-row");
    const drawn::BrushParamSpec* param_spec =
        drawn::FindBrushParam(state->drawn_brush_param);
    const std::string param_name =
        param_spec ? param_spec->name : "spacing";
    const double param_value = editor.BrushParamValue(param_name);
    char param_buf[96];
    std::snprintf(param_buf, sizeof(param_buf), "画笔参数 %s %.3g",
                  param_name.c_str(), param_value);
    char size_buf[64];
    std::snprintf(size_buf, sizeof(size_buf), "画笔大小 %.0f",
                  editor.brush_size);
    char size_num[16];
    std::snprintf(size_num, sizeof(size_num), "%.0f",
                  editor.brush_size);
    View stepper_row =
        Row{icon_button("brush", size_buf, false,
                        [state, bump] { bump(); }, 40.0F),
            Text(size_num)
                .Style(Style(13.0F, p.text, true))
                .With(Semantics{.label = size_buf}),
            icon_button("minus", "画笔大小减小", false,
                        [state, bump] {
                          std::string error;
                          state->drawn_editor.SetBrushSize(
                              state->drawn_editor.brush_size - 2.0,
                              &error);
                          bump();
                        },
                        40.0F),
            icon_button("plus", "画笔大小增大", false,
                        [state, bump] {
                          std::string error;
                          state->drawn_editor.SetBrushSize(
                              state->drawn_editor.brush_size + 2.0,
                              &error);
                          bump();
                        },
                        40.0F),
            icon_button("sliders", param_buf, false,
                        [state, bump] {
              const auto& specs = drawn::BrushParams();
              std::size_t next = 0;
              for (std::size_t i = 0; i < specs.size(); ++i)
                if (specs[i].name == state->drawn_brush_param)
                  next = (i + 1) % specs.size();
                          state->drawn_brush_param =
                              specs[next].name;
                          bump();
                        },
                        40.0F),
            icon_button("minus", "参数减小", false,
                        [state, bump] {
              const drawn::BrushParamSpec* spec =
                  drawn::FindBrushParam(state->drawn_brush_param);
              if (!spec) return;
              std::string error;
                          state->drawn_editor.SetBrushParam(
                              spec->name,
                              state->drawn_editor
                                      .BrushParamValue(spec->name) -
                                  spec->step,
                              &error);
                          bump();
                        },
                        40.0F),
            icon_button("plus", "参数增大", false,
                        [state, bump] {
              const drawn::BrushParamSpec* spec =
                  drawn::FindBrushParam(state->drawn_brush_param);
              if (!spec) return;
              std::string error;
                          state->drawn_editor.SetBrushParam(
                              spec->name,
                              state->drawn_editor
                                      .BrushParamValue(spec->name) +
                                  spec->step,
                              &error);
                          bump();
                        },
                        40.0F),
            icon_button("reset", "参数重置", false,
                        [state, bump] {
                          state->drawn_editor.ClearBrushParam(
                              state->drawn_brush_param);
                          bump();
                        },
                        40.0F)}
            .With(Frame{.height = kDrawnBarH},
                  Padding(EdgeInsets{0.0F, 8.0F, 0.0F, 8.0F}),
                  Spacing(6.0F),
                  CrossAlign(CrossAxisAlignment::Center),
                  Background{p.surface});
    std::vector<View> action_cells;
    action_cells.push_back(icon_button(
        "custom", "自制画笔", state->drawn_brush_custom,
        [state, bump] {
          state->drawn_brush_custom = !state->drawn_brush_custom;
          bump();
        },
        44.0F));
    action_cells.push_back(icon_button(
        "replace",
        state->drawn_brush_replace ? "画笔包替换开"
                                   : "画笔包替换关",
        state->drawn_brush_replace,
        [state, bump] {
          state->drawn_brush_replace =
              !state->drawn_brush_replace;
          bump();
        },
        44.0F));
    for (const std::string& path : editor.BrushPackFiles()) {
      const std::string file =
          std::filesystem::path(path).filename().string();
      action_cells.push_back(icon_button(
          "loadpack", "加载画笔包 " + file, false,
          [state, bump, path] {
            std::string error;
            state->drawn_editor.LoadBrushPackFile(
                path, state->drawn_brush_replace, &error);
            bump();
          },
          44.0F));
    }
    action_cells.push_back(icon_button(
        "export", "导出画笔包", false, [state, bump] {
          std::string error;
          state->drawn_editor.ExportBrushPackFile(
              state->drawn_editor.brush_global_dir +
                  "/library-brushes.drawbrush.json",
              &error);
          bump();
        },
        44.0F));
    action_cells.push_back(icon_button(
        "freehand", "切换手绘", false,
        [state, bump] {
          state->drawn_editor.brush_mode = false;
          bump();
        },
        44.0F));
    View action_row =
        Row(std::move(action_cells))
            .With(Frame{.height = kDrawnBarH},
                  Padding(EdgeInsets{0.0F, 8.0F, 0.0F, 8.0F}),
                  Spacing(6.0F),
                  CrossAlign(CrossAxisAlignment::Center),
                  Background{p.surface});
    std::vector<View> panel_rows;
    panel_rows.push_back(std::move(preset_row));
    panel_rows.push_back(hscroll_bar(std::move(stepper_row)));
    panel_rows.push_back(hscroll_bar(std::move(action_row)));
    if (state->drawn_brush_custom) {
      const std::vector<drawn::Point> tip_points =
          state->drawn_tip_points;
      View tip_canvas =
          Canvas([tip_points, p](PaintContext& paint, Size size) {
            paint.DrawRect(
                Rect{0.0F, 0.0F, size.width, size.height},
                Color::Rgb(255, 255, 255), CornerRadii{8.0F});
            StrokeStyle border;
            border.width = 1.0F;
            paint.DrawBorder(
                Rect{0.0F, 0.0F, size.width, size.height},
                p.divider, border, CornerRadii{8.0F});
            if (tip_points.size() < 2) {
              DrawCenteredText(
                  paint, Rect{0.0F, 0.0F, size.width, size.height},
                  "画笔尖", 12.0F, p.text_secondary);
              return;
            }
            StrokeStyle stroke;
            stroke.width = 2.0F;
            stroke.cap = StrokeCap::Round;
            stroke.join = StrokeJoin::Round;
            const Color pink = Color::Rgb(236, 72, 153);
            for (std::size_t i = 1; i < tip_points.size(); ++i)
              paint.DrawLine(
                  Point{static_cast<float>(tip_points[i - 1].x),
                        static_cast<float>(tip_points[i - 1].y)},
                  Point{static_cast<float>(tip_points[i].x),
                        static_cast<float>(tip_points[i].y)},
                  pink, stroke);
            StrokeStyle closing;
            closing.width = 1.0F;
            closing.dash_pattern = {4.0F, 3.0F};
            paint.DrawLine(
                Point{static_cast<float>(tip_points.back().x),
                      static_cast<float>(tip_points.back().y)},
                Point{static_cast<float>(tip_points.front().x),
                      static_cast<float>(tip_points.front().y)},
                p.muted, closing);
          })
              .With(Frame{.width = 140.0F, .height = 96.0F})
              .Key("brush-tip-canvas");
      View tip_gesture =
          Column{Row{}.With(Grow())}
              .With(Frame{.width = 140.0F, .height = 96.0F},
                    CrossAlign(CrossAxisAlignment::Stretch),
                    DragGesture{.minimum_distance = 0.0F},
                    Semantics{.label = "自制笔尖画布"})
              .Key("brush-tip-gesture")
              .On<DragEvents::Started>(
                  [state, bump](const DragEvent& event) {
                    state->drawn_tip_points = {
                        {event.position.x, event.position.y}};
                    bump();
                  })
              .On<DragEvents::Changed>(
                  [state, bump](const DragEvent& event) {
                    auto& points = state->drawn_tip_points;
                    if (points.empty() ||
                        std::hypot(event.position.x - points.back().x,
                                   event.position.y -
                                       points.back().y) >= 2.0)
                      points.push_back(
                          {event.position.x, event.position.y});
                    bump();
                  });
      View tip_stack =
          Stack{std::move(tip_canvas), std::move(tip_gesture)}
              .With(Frame{.width = 140.0F, .height = 96.0F})
              .Key("brush-tip-stack");
      View custom_row =
          Row{std::move(tip_stack),
              Column{Text("在小画布画闭合笔尖，参数用上方步进")
                         .Style(Style(12.0F, p.text_secondary))
                         .LineLimit(2),
                     icon_button("eraser", "清除笔尖", false,
                                  [state, bump] {
                                    state->drawn_tip_points.clear();
                                    bump();
                                  },
                                  40.0F),
                     icon_button("save", "保存自制画笔", false,
                                  [state, bump, callbacks] {
                                    std::string error;
                                    std::string new_id;
                                    if (state->drawn_editor
                                            .SaveCustomBrush(
                                                "自制画笔",
                                                state->drawn_tip_points,
                                                state->drawn_editor
                                                    .brush_params,
                                                false, &error,
                                                &new_id))
                                      Probe(callbacks,
                                            "drawn_brush_custom " +
                                                new_id);
                                    bump();
                                  },
                                  40.0F),
                     icon_button("globe", "保存自制画笔到全局", false,
                                  [state, bump, callbacks] {
                                    std::string error;
                                    std::string new_id;
                                    if (state->drawn_editor
                                            .SaveCustomBrush(
                                                "自制画笔",
                                                state->drawn_tip_points,
                                                state->drawn_editor
                                                    .brush_params,
                                                true, &error,
                                                &new_id))
                                      Probe(callbacks,
                                            "drawn_brush_custom " +
                                                new_id);
                                    bump();
                                  },
                                  40.0F)}
                  .With(Spacing(4.0F),
                        CrossAlign(CrossAxisAlignment::Start))}
              .With(Padding(EdgeInsets{4.0F, 8.0F, 4.0F, 8.0F}),
                    Spacing(8.0F),
                    CrossAlign(CrossAxisAlignment::Center),
                    Background{p.surface});
      panel_rows.push_back(std::move(custom_row));
    }
    brush_panel = Column(std::move(panel_rows))
                      .With(CrossAlign(CrossAxisAlignment::Stretch),
                            Background{p.surface},
                            Semantics{.label = "画笔面板"})
                      .Key("drawn-brush-panel");
  }

  (void)callbacks;
  // Canvas-maximal form: canvas fills the page; top bar,
  // timeline, tracks, bottom bar and 更多 only take height
  // when expanded from their icon handles.  Brush panel
  // likewise folds (handle in its header row via 底栏 toggle
  // state drawn_show_brush, reset on brush-tool select).
  std::vector<View> page_rows;
  if (state->drawn_show_top) page_rows.push_back(std::move(top_bar));
  page_rows.push_back(std::move(canvas_stack));
  if (state->drawn_text_editing)
    page_rows.push_back(
        Row{Column{TextField(drawn_text)
                       .Placeholder("输入文字")
                       .Variant(TextFieldVariant::Outlined)
                       .OnChanged([state, bump, drawn_text](
                                      const TextEditingValue& v) {
                         drawn_text = v;
                         std::string error;
                         state->drawn_editor.SetSelectedTextDefault(
                             v.text, &error);
                         bump();
                       })
                       .With(Frame{.height = 44.0F},
                             drawn_text_focus,
                             Semantics{.label = "文字输入"})}
                .With(Grow(),
                      CrossAlign(CrossAxisAlignment::Stretch)),
            icon_button("close", "完成文字输入", false,
                        [state, bump] {
                          state->drawn_text_editing = false;
                          bump();
                        },
                        44.0F)}
            .With(Padding(EdgeInsets{4.0F, 12.0F, 4.0F, 12.0F}),
                  Spacing(8.0F),
                  CrossAlign(CrossAxisAlignment::Center),
                  Background{p.surface},
                  Semantics{.label = "文字编辑行"}));
  if (brush_panel_on && state->drawn_show_brush)
    page_rows.push_back(std::move(brush_panel));
  if (state->drawn_show_timeline)
    page_rows.push_back(std::move(timeline_bar));
  if (state->drawn_show_bottom)
    page_rows.push_back(hscroll_bar(std::move(bottom_bar)));
  if (state->drawn_show_layers)
    page_rows.push_back(std::move(layer_panel));
  if (state->drawn_show_style)
    page_rows.push_back(std::move(style_panel));
  if (state->drawn_show_reference)
    page_rows.push_back(std::move(reference_panel));
  if (state->drawn_show_history)
    page_rows.push_back(std::move(history_panel));
  if (state->drawn_show_tracks) {
    page_rows.push_back(std::move(layer_track));
    page_rows.push_back(std::move(state_track));
  }
  if (state->drawn_show_more) {
    std::vector<View> more_rows;
    more_rows.push_back(hscroll_bar(std::move(hand_bar)));
    more_rows.push_back(hscroll_bar(std::move(state_bar)));
    more_rows.push_back(hscroll_bar(std::move(p1_bar_a)));
    more_rows.push_back(hscroll_bar(std::move(p1_bar_b)));
    if (state->drawn_show_validation)
      more_rows.push_back(std::move(validation_panel));
    if (state->drawn_show_behaviors)
      more_rows.push_back(std::move(behavior_panel));
    more_rows.push_back(std::move(timeline));
    more_rows.push_back(std::move(text_row));
    more_rows.push_back(std::move(path_row));
    more_rows.push_back(std::move(token_row));
    page_rows.push_back(
        ScrollView(Column(std::move(more_rows))
                       .With(CrossAlign(
                           CrossAxisAlignment::Stretch)))
            .With(Frame{.height = 240.0F})
            .Key("drawn-more-panel"));
  }
  if (!editor.message.empty())
    page_rows.push_back(std::move(message_row));
  View page = Column(std::move(page_rows))
                  .With(CrossAlign(CrossAxisAlignment::Stretch),
                        Background{p.background})
                  .Key("drawn-page");
  // Long-press name bubble near the finger (clamped into
  // the page), above everything.  Root is ALWAYS
  // Stack{page, overlay} and the overlay stays bubble-sized
  // with identical hidden/shown shape (judge rounds 1-2),
  // but round 3 proved ANY tree rebuild cancels the
  // long-press pointer ~0.6s after Started while held, so
  // hiding is decoupled from the gesture: Canceled keeps
  // the bubble, global pointer Up at the root hides it,
  // generation-guarded expiry is the fallback (see
  // IconTooltip in designer_ui_core.h).
  const bool tip_shown = !state->drawn_tooltip.label.empty();
  const float tip_w =
      28.0F + 15.0F * static_cast<float>(
                          state->drawn_tooltip.label.size() / 3 + 1);
  // Occlusion fix (user video 2026-12-27): near the left/
  // right edge (floating toolbar) pop toward the canvas
  // interior beside the finger, never over the drag handle
  // or neighbouring buttons; elsewhere above the finger.
  // Always clamped inside the window.
  const float finger_x = state->drawn_tooltip.x;
  const float finger_y = state->drawn_tooltip.y;
  float tip_x;
  float tip_y;
  if (finger_x > p.window_w - 90.0F) {
    tip_x = finger_x - 34.0F - tip_w;
    tip_y = finger_y - 16.0F;
  } else if (finger_x < 90.0F) {
    tip_x = finger_x + 34.0F;
    tip_y = finger_y - 16.0F;
  } else {
    tip_x = finger_x - tip_w / 2.0F;
    tip_y = finger_y - 76.0F;
  }
  tip_x = std::clamp(tip_x, 8.0F,
                     std::max(8.0F, p.window_w - tip_w - 8.0F));
  tip_y = std::clamp(
      tip_y, 8.0F, std::max(8.0F, p.window_h - 40.0F));
  View bubble =
      Row{Text(state->drawn_tooltip.label)
              .Style(Style(13.0F, Color::Rgb(255, 255, 255),
                           true))
              .LineLimit(1)}
          .With(Frame{.width = tip_w, .height = 32.0F},
                CrossAlign(CrossAxisAlignment::Center),
                MainAlign(MainAxisAlignment::Center),
                Background{tip_shown
                               ? Color::Rgb(31, 41, 55)
                               : Color::Transparent()},
                CornerRadius(10.0F),
                Semantics{.label = tip_shown
                                       ? "图标名称 " +
                                             state->drawn_tooltip
                                                 .label
                                       : std::string()})
          .Key("drawn-tooltip");
  View tip_overlay =
      Column{Row{}.With(Frame{.height = tip_y}),
             Row{Row{}.With(Frame{.width = tip_x}),
                 std::move(bubble)}}
          .With(Align(HorizontalAlignment::Start,
                      VerticalAlignment::Start))
          .Key("drawn-tooltip-wrap");
  // Global release observer: PointerIntercept is evaluated
  // deepest-to-root and returning false never owns the
  // session, so the root sees every pointer Up/Cancel
  // without stealing it.  This is the bubble's real hide
  // path (gesture Canceled fires early, while still held,
  // because showing the bubble rebuilds the tree).
  return Stack{std::move(page), std::move(tip_overlay)}
      .With(Align(HorizontalAlignment::Stretch,
                  VerticalAlignment::Stretch))
      .Key("drawn-page-stack")
      .On<ViewEvents::PointerIntercept>(
          [state, bump, callbacks](const PointerEvent& event) {
            if ((event.type == PointerEventType::Up ||
                 event.type == PointerEventType::Cancel) &&
                state->drawn_tooltip.PointerReleased(
                    std::chrono::duration_cast<
                        std::chrono::milliseconds>(
                        std::chrono::steady_clock::now()
                            .time_since_epoch())
                        .count())) {
              Probe(callbacks, "drawn_tooltip hide ended");
              bump();
            }
            return false;
          });
}

// ------------------------------------------------------------ main page

core::MeasureResult MeasureForCanvas(const DesignerState& state,
                                     float fallback_w, float fallback_h) {
  const float canvas_w =
      state.canvas_w > 0.0F ? state.canvas_w : fallback_w;
  const float canvas_h =
      state.canvas_h > 0.0F ? state.canvas_h : fallback_h;
  const dui::ShellGeometry geo = GeometryFor(state, canvas_w, canvas_h);
  return core::Measure(
      state.doc, static_cast<float>(geo.device_w),
      std::max(0.0F, static_cast<float>(geo.device_h) -
                         ChromeHeight(state)));
}

// Canvas point -> document point (device dp, chrome excluded),
// inverting the exact paint transform.
std::pair<double, double> CanvasPointToDoc(const DesignerState& state,
                                           float fallback_w,
                                           float fallback_h, double x,
                                           double y) {
  const float canvas_w =
      state.canvas_w > 0.0F ? state.canvas_w : fallback_w;
  const float canvas_h =
      state.canvas_h > 0.0F ? state.canvas_h : fallback_h;
  const dui::ShellGeometry geo = GeometryFor(state, canvas_w, canvas_h);
  std::pair<double, double> dev = dui::CanvasToDevice(geo, x, y);
  dev.second -= ChromeHeight(state);
  return dev;
}

// Resize handle under a document point on the current
// selection, or None.  Grab tolerance is a constant canvas size
// (16dp) converted through the shell scale, matching the
// painter's constant-size handles.
dui::Handle HandleAt(const DesignerState& state,
                     const core::MeasureResult& measure,
                     const std::pair<double, double>& doc_point,
                     float fallback_w, float fallback_h) {
  const core::MeasuredNode* selected = measure.Find(state.selected_id);
  if (!selected) return dui::Handle::None;
  const float canvas_w = state.canvas_w > 0.0F ? state.canvas_w
                                               : fallback_w;
  const float canvas_h = state.canvas_h > 0.0F ? state.canvas_h
                                               : fallback_h;
  const dui::ShellGeometry geo =
      GeometryFor(state, canvas_w, canvas_h);
  const double tolerance =
      std::clamp(16.0 / std::max(0.1, geo.scale), 10.0, 30.0);
  return dui::HitTestHandle(selected->rect, doc_point.first,
                            doc_point.second, tolerance);
}

void ClearDrag(DesignerState& state) {
  state.drag_id.clear();
  state.dragging = false;
  state.drag_mode = 0;
  state.drag_handle = dui::Handle::None;
  state.drag_dx = 0.0;
  state.drag_dy = 0.0;
}

}  // namespace

int ApplyDrawnPinch(std::shared_ptr<DesignerState> state, float scale,
                    bool ended, float center_x_fraction,
                    float center_y_fraction, float delta_x_fraction,
                    float delta_y_fraction, float window_w,
                    float window_h) {
  return ApplyDrawnPinchImpl(state, scale, ended, center_x_fraction,
                             center_y_fraction, delta_x_fraction,
                             delta_y_fraction, window_w, window_h);
}

std::shared_ptr<DesignerState> MakeDesignerState() {
  return std::make_shared<DesignerState>();
}

bool OpenDesigner(
    std::shared_ptr<DesignerState> state, const std::string& path,
    const std::string& text, bool notice_seen, std::string* error,
    const std::vector<MetadataLibInput>& metadata_libs,
    const std::vector<PluginComponentInput>& plugin_components,
    std::vector<std::string>* component_conflicts) {
  // Generic discovery: load every metadata library the host
  // found in enabled rope packages; no lib name is special.
  std::vector<std::string> registries;
  for (const MetadataLibInput& lib : metadata_libs) {
    std::string load_error;
    if (!core::LoadComponentMetadata(lib.lib_id, lib.json,
                                     &load_error,
                                     lib.component_source)) {
      *error = load_error;
      return false;
    }
    registries.push_back(lib.lib_id);
  }
  // Unified registry, plugin sources last: project rope kinds
  // win, colliding plugin components are excluded and named
  // (never a designer-open failure).  Clearing first is what
  // makes disable/uninstall remove them on the next open.
  core::ClearPluginComponentSources();
  std::vector<std::string> plugin_registries;
  std::vector<std::string> conflicts;
  for (const PluginComponentInput& input : plugin_components) {
    plugin_registries.push_back(core::LoadPluginComponents(
        input.plugin_id, input.components, &conflicts));
  }
  if (component_conflicts) *component_conflicts = conflicts;
  state->metadata_libs = metadata_libs;
  core::Document doc =
      core::Document::Parse(text, registries, plugin_registries);
  if (!doc.ok()) {
    *error = "无法打开设计器：文件中没有找到窗口类";
    return false;
  }
  state->file_path = path;
  const std::size_t slash = path.find_last_of('/');
  state->file_name =
      slash == std::string::npos ? path : path.substr(slash + 1);
  state->doc = std::move(doc);
  // Metadata UI windows draw their own top bar; no carrier
  // title bar in the preview by default.
  state->show_title_bar = !state->doc.metadata_mode();
  state->chrome = dui::ParseWindowChrome(text);
  state->loaded = true;
  state->selected_id =
      state->doc.Root() ? state->doc.Root()->id : std::string{};
  state->clipboard = core::Clipboard{};
  state->left_open = false;
  state->right_open = false;
  state->message.clear();
  if (!conflicts.empty()) {
    state->SetMessage(conflicts.front() +
                          (conflicts.size() > 1
                               ? "（共 " +
                                     std::to_string(conflicts.size()) +
                                     " 项冲突）"
                               : ""),
                      true);
  }
  state->dialog = notice_seen ? "" : "notice";
  state->pending_renames.clear();
  state->collapsed_tree.clear();
  state->drawn_mode = false;
  state->drawn_standalone = false;
  state->drawn_title.clear();
  ClearDrag(*state);
  return true;
}

bool OpenDrawnDesigner(std::shared_ptr<DesignerState> state,
                       const std::string& model_dir,
                       const std::string& title, std::string* error) {
  drawn::DrawnEditor& editor = state->drawn_editor;
  const bool same_dir = editor.loaded &&
                        editor.library_dir == model_dir;
  if (!same_dir) {
    if (editor.loaded && (editor.dirty || editor.library_dirty)) {
      *error = "绘制模型「" + editor.library_dir +
               "」有未保存修改，先保存再打开其他模型目录";
      return false;
    }
    if (!editor.LoadLibrary(model_dir, error)) return false;
  }
  state->drawn_mode = true;
  state->drawn_standalone = true;
  state->drawn_title = title;
  state->dialog.clear();
  state->left_open = false;
  state->right_open = false;
  return true;
}

void DesignerBack(std::shared_ptr<DesignerState> state,
                  const DesignerCallbacks& callbacks,
                  const std::function<void()>& bump) {
  if (state->drawn_mode && state->drawn_standalone) {
    state->drawn_mode = false;
    state->drawn_standalone = false;
    if (callbacks.on_back) callbacks.on_back();
  } else if (state->drawn_mode) {
    state->drawn_mode = false;
  } else if (state->dialog == "notice") {
    state->dialog.clear();
    if (callbacks.on_notice_seen) callbacks.on_notice_seen();
  } else if (!state->dialog.empty()) {
    state->dialog.clear();
    state->edit_error.clear();
  } else if (state->left_open || state->right_open) {
    state->left_open = false;
    state->right_open = false;
  } else if (state->doc.dirty() || !state->pending_renames.empty()) {
    state->dialog = "exit";
  } else if (callbacks.on_back) {
    callbacks.on_back();
  }
  // Every branch bumps, clean exit included: on_back only mutates
  // the model page, so skipping bump left the designer composed
  // on screen until an unrelated interaction (run8/run9 device:
  // ‹ 返回 taps fired designer_back yet the page never left;
  // system back worked only via its handler's own bump).
  bump();
}

[[huxerui::composable]]
huxerui::View BuildDesignerPage(const DesignerTheme& p,
                                std::shared_ptr<DesignerState> state,
                                DesignerCallbacks callbacks,
                                std::function<void()> bump) {
  EditStates edits{UseState(TextEditingValue{}),
                   UseState(TextEditingValue{}),
                   UseState(TextEditingValue{}),
                   UseState(TextEditingValue{}),
                   UseState(TextEditingValue{}),
                   UseState(TextEditingValue{})};
  State<TextEditingValue> drawn_path =
      UseState(TextEditingValue::FromText(
          state->drawn_editor.library_dir));
  State<TextEditingValue> drawn_text =
      UseState(TextEditingValue{});
  State<TextEditingValue> drawn_token =
      UseState(TextEditingValue::FromText("#FF0000FF"));
  State<TextEditingValue> drawn_behavior_value =
      UseState(TextEditingValue{});
  State<TextEditingValue> drawn_root_value =
      UseState(TextEditingValue{});
  auto tasks = UseApplicationTaskScope();
  auto drawn_text_focus = UseViewHandle();
  auto picker = huxerui::UseService<huxerui::FilePicker>();
  if (state->drawn_mode)
    return BuildDrawnPage(p, state, callbacks, bump, drawn_path,
                          drawn_text, drawn_token,
                          drawn_behavior_value, drawn_root_value,
                          tasks, drawn_text_focus, picker);
  const float fallback_w = p.window_w > 0.0F ? p.window_w : 411.4F;
  const float fallback_h =
      std::max(200.0F, (p.window_h > 0.0F ? p.window_h : 910.0F) -
                           kTopBarH - kDeviceBarH - kStatusStripH);
  const bool dirty =
      state->doc.dirty() || !state->pending_renames.empty();

  // Explicit widths: a bare Row{Text} cell measures as the whole
  // bar width here, squeezing the title to zero and pushing
  // 撤销/重做/保存 off-screen (device run 2026-12-21: 返回 bounds
  // 399dp wide, 撤销 at x=403 on a 411dp display).
  auto top_button = [&](const std::string& label, float width,
                        bool enabled, std::function<void()> action) {
    View cell = Row{Text(label).Style(
                        Style(15.0F, enabled ? p.text : p.muted))}
                    .With(Frame{.width = width, .height = kTopBarH},
                          CrossAlign(CrossAxisAlignment::Center),
                          MainAlign(MainAxisAlignment::Center),
                          LayoutPriority(1.0F),
                          Semantics{.label = label})
                    .Key("top-" + label);
    cell = std::move(cell).OnClick(
        [enabled, action = std::move(action)] {
          if (enabled) action();
        });
    return cell;
  };

  View top_bar =
      Row{top_button("‹ 返回", 58.0F, true,
                     [state, callbacks, bump] {
                       DesignerBack(state, callbacks, bump);
                     }),
          Column{Text("设计布局 · " + state->file_name +
                      (dirty ? " ●" : ""))
                     .Style(Style(15.0F, p.text, true))
                     .LineLimit(1),
                 Text(state->doc.class_name() + " · " +
                      std::to_string(state->doc.nodes().size()) + " 个组件")
                     .Style(Style(11.0F, p.text_secondary))
                     .LineLimit(1)}
              .With(Grow(), Spacing(1.0F),
                    CrossAlign(CrossAxisAlignment::Stretch)),
          top_button("撤销", 46.0F, state->doc.CanUndo(),
                     [state, bump] {
            if (state->doc.Undo()) {
              if (!state->doc.FindNode(state->selected_id))
                state->selected_id.clear();
              state->SetMessage("已撤销");
            }
            bump();
          }),
          top_button("重做", 46.0F, state->doc.CanRedo(),
                     [state, bump] {
            if (state->doc.Redo()) {
              if (!state->doc.FindNode(state->selected_id))
                state->selected_id.clear();
              state->SetMessage("已重做");
            }
            bump();
          }),
          Row{Text("保存")
                  .Style(Style(15.0F, dirty ? p.on_primary : p.muted,
                               dirty))}
              .With(Frame{.width = 56.0F, .height = 36.0F},
                    CrossAlign(CrossAxisAlignment::Center),
                    MainAlign(MainAxisAlignment::Center),
                    LayoutPriority(1.0F),
                    Background{dirty ? p.primary : p.background},
                    CornerRadius(18.0F), Semantics{.label = "保存"})
              .OnClick([state, callbacks, bump] {
                SaveDesigner(state, callbacks, false);
                bump();
              })}
          .With(Frame{.height = kTopBarH},
                Padding(EdgeInsets{0.0F, 8.0F, 0.0F, 4.0F}),
                CrossAlign(CrossAxisAlignment::Center),
                Background{p.surface});

  // Device-size bar: preset/custom picker + shell toggle + the
  // live scale, so the simulation state is always visible.
  state->window_w = p.window_w;
  state->window_h = p.window_h;
  if (p.window_w > 0.0 && p.window_h > 0.0 &&
      p.window_w * p.window_h >
          state->benji_w * state->benji_h) {
    state->benji_w = p.window_w;
    state->benji_h = p.window_h;
  }
  const dui::ShellGeometry bar_geo =
      GeometryFor(*state, fallback_w, fallback_h);
  const auto eff_device = EffectiveDevice(*state);
  const std::string device_label =
      state->device_name + " " +
      dui::DeviceSizeLabel(eff_device.first, eff_device.second);
  const int scale_pct = static_cast<int>(bar_geo.scale * 100.0 + 0.5);
  View device_bar =
      Row{Row{DeviceIcon(state->device_kind, p.text_secondary),
              Text(device_label).Style(Style(12.0F, p.text)).LineLimit(1),
              Text("▾").Style(Style(12.0F, p.text_secondary))}
              .With(Frame{.height = 30.0F},
                    Padding(EdgeInsets{0.0F, 12.0F, 0.0F, 12.0F}),
                    Spacing(6.0F),
                    CrossAlign(CrossAxisAlignment::Center),
                    Background{p.background}, CornerRadius(15.0F),
                    Semantics{.label = "设备尺寸"})
              .OnClick([state, bump] {
                state->edit_error.clear();
                state->device_add_open = false;
                state->dialog =
                    state->dialog == "device" ? "" : "device";
                bump();
              }),
          Text(std::to_string(scale_pct) + "%")
              .Style(Style(12.0F, p.muted))
              .With(Padding(EdgeInsets{0.0F, 0.0F, 0.0F, 10.0F})),
          Spacer(),
          Row{Text("绘制").Style(Style(12.0F, p.text, true))}
              .With(Frame{.height = 30.0F},
                    Padding(EdgeInsets{0.0F, 12.0F, 0.0F, 12.0F}),
                    CrossAlign(CrossAxisAlignment::Center),
                    MainAlign(MainAxisAlignment::Center),
                    Background{p.background}, CornerRadius(15.0F),
                    Semantics{.label = "绘制组件模式"})
              .OnClick([state, bump, drawn_path, drawn_text] {
                drawn::DrawnEditor& ed = state->drawn_editor;
                if (!ed.loaded) {
                  std::string error;
                  ed.LoadLibrary(ed.library_dir, &error);
                }
                drawn_path = TextEditingValue::FromText(
                    ed.library_dir);
                for (const drawn::LayerInfo& info : ed.Layers())
                  if (info.kind == "text") {
                    ed.selected_layer = info.id;
                    drawn_text = TextEditingValue::FromText(
                        ed.SelectedTextDefault());
                    break;
                  }
                state->drawn_mode = true;
                state->drawn_standalone = false;
                state->drawn_title.clear();
                bump();
              }),
          Text("带壳").Style(Style(13.0F, p.text)),
          Toggle(p, state->show_shell, "带壳仿真", [state, bump] {
            state->show_shell = !state->show_shell;
            bump();
          })}
          .With(Frame{.height = kDeviceBarH},
                Padding(EdgeInsets{0.0F, 12.0F, 0.0F, 12.0F}),
                Spacing(8.0F), CrossAlign(CrossAxisAlignment::Center),
                Background{p.surface});

  // Canvas snapshot + drop preview for the painter.
  CanvasSnapshot snap;
  snap.doc = state->doc;
  snap.state = state;
  snap.selected_id = state->selected_id;
  snap.drag_id = state->drag_id;
  snap.drag_x = state->drag_x;
  snap.drag_y = state->drag_y;
  snap.dragging = state->dragging;
  snap.drag_mode = state->drag_mode;
  snap.drag_handle = state->drag_handle;
  snap.drag_dx = state->drag_dx;
  snap.drag_dy = state->drag_dy;
  snap.drag_start_rect = state->drag_start_rect;
  snap.show_title_bar = TitleBarShown(*state);
  snap.show_status_bar = state->show_status_bar;
  snap.dark = p.dark;
  snap.designer_red = p.designer_red;
  snap.app_title = state->doc.class_name();
  snap.chrome = dui::ResolveChrome(state->chrome, p.dark,
                                   "我的应用");
  snap.theme_color = state->chrome.theme_color;
  snap.device_w = eff_device.first;
  snap.device_h = eff_device.second;
  snap.device_kind = state->device_kind;
  snap.show_shell = state->show_shell;
  snap.preview_progress = state->preview_progress;
  snap.preview_pressed = state->preview_pressed;
  snap.preview_dark_override = state->preview_dark_override;
  const core::Node* drag_node = state->doc.FindNode(state->drag_id);
  const core::Node* drag_parent =
      drag_node ? state->doc.FindNode(drag_node->parent_id) : nullptr;
  const bool drag_positional =
      drag_parent && (drag_parent->kind == "自适应布局" ||
                      drag_parent->kind == "相对布局");
  if (state->dragging && state->drag_mode == 1 &&
      !drag_positional && !state->drag_id.empty()) {
    const core::MeasureResult measure =
        MeasureForCanvas(*state, fallback_w, fallback_h);
    const dui::DropTarget drop = dui::ResolveDrop(
        state->doc, measure, state->drag_x,
        state->drag_y - ChromeHeight(*state), state->drag_id);
    snap.drop_parent_id = drop.parent_id;
    snap.drop_valid = drop.valid;
  }

  View canvas = Canvas([snap](PaintContext& paint, Size size) {
                  PaintCanvas(snap, paint, size);
                })
                    .With(Grow(), Semantics{.label = "布局画布"});
  View gesture_layer =
      Column{Row{}.With(Grow())}
          .With(Grow(), CrossAlign(CrossAxisAlignment::Stretch),
                DragGesture{.minimum_distance = 0.0F},
                Semantics{.label = "画布点选与拖拽"})
          // Tap select: DragEvents::Started only fires once the
          // drag is accepted by movement, so a plain tap never
          // reached it (device run 2026-12-21).  Pointer Down is a
          // non-owning notification; position is window space, so
          // subtract the measured canvas origin (bars + safe-area
          // inset), not a hand-summed bar height.
          .On<ViewEvents::Pointer>(
              [state, bump, fallback_w, fallback_h, callbacks](
                  const PointerEvent& event) {
                if (event.type != PointerEventType::Down) return;
                {
                  char buf[256];
                  std::snprintf(
                      buf, sizeof(buf),
                      "touchprobe layout ptr=%.1f,%.1f origin=%.1f,%.1f "
                      "win=%.1fx%.1f canvas=%.1fx%.1f",
                      event.position.x, event.position.y,
                      state->canvas_origin_x, state->canvas_origin_y,
                      state->window_w, state->window_h,
                      state->canvas_w, state->canvas_h);
                  Probe(callbacks, buf);
                }
                const core::MeasureResult measure =
                    MeasureForCanvas(*state, fallback_w, fallback_h);
                const float origin_x =
                    state->canvas_origin_x >= 0
                        ? state->canvas_origin_x
                        : 0.0F;
                const float origin_y =
                    state->canvas_origin_y >= 0
                        ? state->canvas_origin_y
                        : kTopBarH + kDeviceBarH;
                const std::pair<double, double> doc_point =
                    CanvasPointToDoc(*state, fallback_w, fallback_h,
                                     event.position.x - origin_x,
                                     event.position.y - origin_y);
                {
                  const dui::ShellGeometry geo = GeometryFor(
                      *state,
                      state->canvas_w > 0 ? state->canvas_w
                                          : fallback_w,
                      state->canvas_h > 0 ? state->canvas_h
                                          : fallback_h);
                  char buf[256];
                  std::snprintf(
                      buf, sizeof(buf),
                      "touchprobe layout doc=%.1f,%.1f scale=%.3f "
                      "screen=%.1f,%.1f chrome=%.1f",
                      doc_point.first, doc_point.second, geo.scale,
                      geo.screen_x, geo.screen_y,
                      ChromeHeight(*state));
                  Probe(callbacks, buf);
                }
                const std::string hit = dui::HitTestNode(
                    state->doc, measure, doc_point.first, doc_point.second);
                // A child under the selected layout's corner
                // handle wins over the handle: small components
                // sit exactly where the parent's NW handle is,
                // and handle-first made them unselectable
                // (device video 2026-12-23).
                const bool child_wins =
                    !hit.empty() && hit != state->selected_id &&
                    dui::IsAncestorOrSelf(state->doc,
                                          state->selected_id, hit);
                // Pressing a resize handle must not reselect
                // whatever lies under the corner.
                if (!child_wins &&
                    HandleAt(*state, measure, doc_point, fallback_w,
                             fallback_h) != dui::Handle::None)
                  return;
                state->selected_id = hit;
                bump();
              })
          .On<DragEvents::Started>(
              [state, bump, fallback_w, fallback_h, callbacks](
                  const DragEvent& event) {
                {
                  char buf[256];
                  std::snprintf(
                      buf, sizeof(buf),
                      "touchprobe layout drag pos=%.1f,%.1f "
                      "winpos=%.1f,%.1f origin=%.1f,%.1f win_h=%.1f "
                      "canvas_h=%.1f",
                      event.position.x, event.position.y,
                      event.window_position.x, event.window_position.y,
                      event.window_position.x - event.position.x,
                      event.window_position.y - event.position.y,
                      state->window_h, state->canvas_h);
                  Probe(callbacks, buf);
                }
                // Calibrate canvas origin for Pointer tap-select:
                // window_position - node-local position.
                state->canvas_origin_x =
                    event.window_position.x - event.position.x;
                state->canvas_origin_y = PointerSpaceOriginY(
                    *state,
                    event.window_position.y - event.position.y,
                    kTopBarH + kDeviceBarH + state->canvas_h +
                        kStatusStripH);
                const core::MeasureResult measure =
                    MeasureForCanvas(*state, fallback_w, fallback_h);
                const std::pair<double, double> doc_point =
                    CanvasPointToDoc(*state, fallback_w, fallback_h,
                                     event.position.x, event.position.y);
                const std::string hit0 = dui::HitTestNode(
                    state->doc, measure, doc_point.first,
                    doc_point.second);
                const bool child_wins =
                    !hit0.empty() && hit0 != state->selected_id &&
                    dui::IsAncestorOrSelf(state->doc,
                                          state->selected_id, hit0);
                const dui::Handle handle =
                    child_wins ? dui::Handle::None
                               : HandleAt(*state, measure, doc_point,
                                          fallback_w, fallback_h);
                if (handle != dui::Handle::None) {
                  state->drag_id = state->selected_id;
                  state->drag_mode = 2;
                  state->drag_handle = handle;
                } else {
                  const std::string hit = dui::HitTestNode(
                      state->doc, measure, doc_point.first,
                      doc_point.second);
                  state->selected_id = hit;
                  state->drag_id = hit;
                  state->drag_mode = hit.empty() ? 0 : 1;
                  state->drag_handle = dui::Handle::None;
                }
                const core::MeasuredNode* dragged =
                    measure.Find(state->drag_id);
                state->drag_start_rect =
                    dragged ? dragged->rect : core::Rect{};
                state->drag_start_x = doc_point.first;
                state->drag_start_y = doc_point.second;
                state->drag_dx = 0.0;
                state->drag_dy = 0.0;
                state->drag_x = static_cast<float>(doc_point.first);
                state->drag_y = static_cast<float>(doc_point.second) +
                                ChromeHeight(*state);
                state->dragging = false;
                bump();
              })
          .On<DragEvents::Changed>(
              [state, bump, fallback_w, fallback_h](
                  const DragEvent& event) {
                if (state->drag_id.empty()) return;
                const core::Node* node =
                    state->doc.FindNode(state->drag_id);
                if (!node) return;
                // Root cannot move, but its handles resize it.
                if (node->parent_id.empty() && state->drag_mode != 2)
                  return;
                const float dx = event.translation.x;
                const float dy = event.translation.y;
                if (!state->dragging && dx * dx + dy * dy < 64.0F)
                  return;
                state->dragging = true;
                const std::pair<double, double> doc_point =
                    CanvasPointToDoc(*state, fallback_w, fallback_h,
                                     event.position.x, event.position.y);
                state->drag_dx = doc_point.first - state->drag_start_x;
                state->drag_dy = doc_point.second - state->drag_start_y;
                state->drag_x = static_cast<float>(doc_point.first);
                state->drag_y = static_cast<float>(doc_point.second) +
                                ChromeHeight(*state);
                bump();
              })
          .On<DragEvents::Ended>(
              [state, callbacks, bump, fallback_w, fallback_h](
                  const DragEvent& event) {
                if (state->dragging && !state->drag_id.empty()) {
                  const core::MeasureResult measure =
                      MeasureForCanvas(*state, fallback_w, fallback_h);
                  const std::pair<double, double> doc_point =
                      CanvasPointToDoc(*state, fallback_w, fallback_h,
                                       event.position.x, event.position.y);
                  const double dx =
                      doc_point.first - state->drag_start_x;
                  const double dy =
                      doc_point.second - state->drag_start_y;
                  const dui::DragPlan plan =
                      state->drag_mode == 2
                          ? dui::PlanResize(state->doc, measure,
                                            state->drag_id,
                                            state->drag_handle, dx, dy)
                          : dui::PlanMove(state->doc, measure,
                                          state->drag_id, dx, dy,
                                          doc_point.first,
                                          doc_point.second);
                  if (!plan.valid) {
                    state->SetMessage(plan.reason, true);
                  } else if (!plan.empty()) {
                    std::string error;
                    if (dui::ApplyDragPlan(state->doc, state->drag_id,
                                           plan, &error)) {
                      state->selected_id = state->drag_id;
                      state->SetMessage(plan.summary);
                      Probe(callbacks,
                            std::string(state->drag_mode == 2
                                            ? "designer_resize id="
                                            : "designer_move id=") +
                                state->drag_id);
                    } else {
                      state->SetMessage(error, true);
                    }
                  }
                }
                ClearDrag(*state);
                bump();
              })
          .On<DragEvents::Canceled>(
              [state, bump](const DragEvent&) {
                ClearDrag(*state);
                bump();
              });

  auto floating_button = [&](const std::string& label, bool left_side,
                             std::function<void()> action) {
    return Row{Text(label).Style(Style(13.0F, p.on_primary, true))}
        .With(Frame{.width = 45.0F, .height = 40.0F},
              CrossAlign(CrossAxisAlignment::Center),
              MainAlign(MainAxisAlignment::Center),
              Background{p.designer_red},
              CornerRadius(left_side
                               ? CornerRadii(0.0F, 20.0F, 20.0F, 0.0F)
                               : CornerRadii(20.0F, 0.0F, 0.0F, 20.0F)),
              Semantics{.label = label})
        .OnClick(std::move(action));
  };
  View floating =
      Column{Spacer(),
             Row{floating_button("编辑", true,
                                 [state, bump] {
                                   state->left_open = true;
                                   bump();
                                 }),
                 Spacer(),
                 floating_button("属性", false, [state, bump] {
                   state->right_open = true;
                   bump();
                 })},
             Spacer()}
          .With(CrossAlign(CrossAxisAlignment::Stretch));

  std::vector<View> canvas_layers;
  canvas_layers.push_back(std::move(canvas));
  canvas_layers.push_back(std::move(gesture_layer));
  canvas_layers.push_back(std::move(floating));
  if (!state->message.empty()) {
    canvas_layers.push_back(
        Column{Spacer(),
               Row{Text(state->message)
                       .Style(Style(13.0F,
                                    state->message_error
                                        ? Color::Rgb(255, 205, 210)
                                        : p.on_primary))}
                   .With(Padding(EdgeInsets{8.0F, 14.0F, 8.0F, 14.0F}),
                         CrossAlign(CrossAxisAlignment::Center),
                         MainAlign(MainAxisAlignment::Center),
                         Background{Color::Rgb(0, 0, 0, 0.72F)},
                         CornerRadius(18.0F),
                         Semantics{.label = state->message})
                   .OnClick([state, bump] {
                     state->message.clear();
                     bump();
                   }),
               Row{}.With(Frame{.height = 14.0F})}
            .With(CrossAlign(CrossAxisAlignment::Center)));
  }
  View canvas_stack =
      OriginProbeLayout{Stack(std::move(canvas_layers))
                            .With(Align(
                                HorizontalAlignment::Stretch,
                                VerticalAlignment::Stretch))}
          .LayoutValue<CanvasOriginSink>(
              CanvasOriginSink::Value{[state](float x, float y) {
                state->canvas_origin_x = x;
                const float content_h = kTopBarH + kDeviceBarH +
                                        state->canvas_h +
                                        kStatusStripH;
                state->canvas_origin_y =
                    PointerSpaceOriginY(*state, y, content_h);
              }})
          .With(Grow());

  // Status strip: selection / first validation error + approximation
  // note (A1 preview honesty, research §4.2).
  std::string strip_left;
  Color strip_color = p.text_secondary;
  const std::vector<core::Diagnostic> diagnostics = state->doc.Validate();
  const core::Diagnostic* first_error = nullptr;
  for (const core::Diagnostic& diag : diagnostics)
    if (diag.error) {
      first_error = &diag;
      break;
    }
  if (first_error) {
    strip_left = "⚠ " + first_error->message;
    strip_color = p.fail;
  } else if (const core::Node* node =
                 state->doc.FindNode(state->selected_id)) {
    strip_left = "选中：" + node->id + "（" + node->kind +
                 "）· 拖动移动，拖边角缩放";
  } else {
    strip_left = "未选中组件";
  }
  View status_strip =
      Row{Text(strip_left).Style(Style(12.0F, strip_color)).With(Grow()),
          Text(device_label + " · 预览为近似，真机为准")
              .Style(Style(11.0F, p.muted))}
          .With(Frame{.height = kStatusStripH},
                Padding(EdgeInsets{0.0F, 12.0F, 0.0F, 12.0F}),
                CrossAlign(CrossAxisAlignment::Center),
                Background{p.surface});

  std::vector<View> body_rows;
  body_rows.push_back(std::move(top_bar));
  body_rows.push_back(std::move(device_bar));
  // Actual-scene preview scrub bar: only when the selected
  // component declares preview scene data.
  if (const core::Node* selected =
          state->doc.FindNode(state->selected_id);
      selected && core::IsMetadataKind(selected->kind) &&
      !core::PreviewForKind(selected->kind).scene_json.empty()) {
    const int pct =
        static_cast<int>(state->preview_progress * 100 + 0.5);
    body_rows.push_back(
        Row{PillButton(p, state->preview_pressed ? "按下态" : "普通态",
                       state->preview_pressed,
                       [state, bump] {
                         state->preview_pressed =
                             !state->preview_pressed;
                         bump();
                       }),
            PillButton(
                p,
                state->preview_dark_override == 1
                    ? "暗色"
                    : state->preview_dark_override == 0 ? "亮色"
                                                        : "主题跟随",
                state->preview_dark_override >= 0,
                [state, bump] {
                  state->preview_dark_override =
                      state->preview_dark_override < 0
                          ? 0
                          : state->preview_dark_override == 0 ? 1
                                                              : -1;
                  bump();
                }),
            Text("实际场景 " + std::to_string(pct) + "%")
                .Style(Style(12.0F, p.text_secondary)),
            Column{Slider(static_cast<float>(pct))
                       .Range(0.0F, 100.0F)
                       .Step(25.0F)
                       .OnChanged([state, bump](float value) {
                         state->preview_progress =
                             static_cast<double>(value) / 100.0;
                         bump();
                       })
                       .With(Semantics{.label = "预览动画进度"})}
                .With(Grow(),
                      CrossAlign(CrossAxisAlignment::Stretch))}
            .With(Frame{.height = 44.0F},
                  Padding(EdgeInsets{0.0F, 8.0F, 0.0F, 12.0F}),
                  Spacing(6.0F),
                  CrossAlign(CrossAxisAlignment::Center),
                  Background{p.surface}));
  }
  body_rows.push_back(std::move(canvas_stack));
  body_rows.push_back(std::move(status_strip));
  View body = Column(std::move(body_rows))
                  .With(CrossAlign(CrossAxisAlignment::Stretch),
                        Background{p.background});

  View page = DrawerLayout(
                  std::move(body),
                  StartDrawer(BuildLeftDrawer(p, state, callbacks, bump))
                      .Open(state->left_open)
                      .OnOpenChanged([state, bump](bool open) {
                        state->left_open = open;
                        bump();
                      }),
                  EndDrawer(BuildRightDrawer(p, state, callbacks, bump,
                                             edits))
                      .Open(state->right_open)
                      .OnOpenChanged([state, bump](bool open) {
                        state->right_open = open;
                        bump();
                      }))
                  .With(Grow());

  if (std::optional<View> dialog =
          BuildDialog(p, state, callbacks, bump, edits)) {
    page = Stack{std::move(page), std::move(*dialog)}
               .With(Align(HorizontalAlignment::Stretch,
                           VerticalAlignment::Stretch));
  }
  return page;
}

}  // namespace tiehuxer::designer_page
