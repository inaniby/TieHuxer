#pragma once

// TieHuxer P4b/P4c layout-designer page: full-screen A1 canvas
// (self-drawn simulated preview over the P4a core measure) with
// left/right drawers in the original form (research
// P4-DESIGNER-RESEARCH.md §2: red floating 编辑/属性 buttons,
// left = 基础操作 component palette + 布局结构 tree +
// 前移/后移/复制/粘贴/删除 + 显示标题栏/显示状态栏 switches,
// right = 属性配置 grouped property panel + 事件 list).
// Explicit save only (P4-9): write-back replaces the @组件配置
// declaration region, bytes outside stay untouched, the emit ->
// reparse round-trip must verify, external edits conflict-prompt.
// Color editing is the official Lib-ColorPicker (probe passed on
// SDK 0.8.0 + arm64, see research/P4BC-REPORT.md).
//
// Integration into app.cpp (all edits marked 设计器）:
//   1. #include "designer/designer_page.h" + alias designer_page.
//   2. Page::Designer + PageName entry; Model gains designer
//      state + designer_return_page.
//   3. OpenDesigner() wiring: editor long-press 设计布局 (active
//      .t file), run-config 更新到设计器 (project window file
//      picked by designer::ui::PickDesignerFileIndex), 添加事件/
//      方法 (opens the designer on the 事件 section).
//   4. Page branch builds BuildDesignerPage; system back routes
//      through DesignerBack (dialog -> drawer -> dirty prompt).

#include <huxerui/huxerui.h>

#include <functional>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "designer.h"
#include "designer_ui_core.h"
#include "drawn_editor.h"

namespace tiehuxer::designer_page {

// Theme values copied from app.cpp's Palette at the call site.
struct DesignerTheme {
  huxerui::Color background;
  huxerui::Color surface;
  huxerui::Color text;
  huxerui::Color text_secondary;
  huxerui::Color muted;
  huxerui::Color primary;
  huxerui::Color on_primary;
  huxerui::Color divider;
  huxerui::Color negative;
  huxerui::Color negative_text;
  huxerui::Color designer_red;  // #E64646 floating buttons / tree
  huxerui::Color success;
  huxerui::Color fail;
  bool dark = false;
  float window_w = 0.0F;
  float window_h = 0.0F;
};

struct DesignerCallbacks {
  std::function<void()> on_back;
  // After a successful write: host syncs the editor document.
  std::function<void(const std::string& path, const std::string& text)>
      on_saved;
  // Jump the editor to a byte offset in the file (event stub).
  std::function<void(const std::string& path, std::size_t byte_pos)>
      on_jump_event;
  std::function<void()> on_notice_seen;
  // Custom preview devices changed: host persists the serialized
  // list (designer::ui::SerializeCustomDevices) in its data dir.
  std::function<void(const std::string& serialized)>
      on_custom_devices;
  std::function<void(const std::string& event)> on_probe;
};

// One discovered metadata UI library: 组件元数据.json text plus
// the sibling 源代码/组件.t text (slim preview 顶点引用 rebuild
// source; empty when the rope carries no component source).
struct MetadataLibInput {
  std::string lib_id;
  std::string json;
  std::string component_source;
};

// One enabled component-tier plugin's declared components, in
// designer-neutral form (host converts the manifest declaration;
// designer core never sees plugin types).  Unified registry:
// these load beside rope metadata sources, conflicts named.
struct PluginComponentInput {
  std::string plugin_id;
  std::vector<designer::ComponentSourceDecl> components;
};

struct DesignerState {
  std::string file_path;
  std::string file_name;
  designer::Document doc;
  // Metadata UI libraries discovered for this project;
  // empty = builtin basic library.
  std::vector<MetadataLibInput> metadata_libs;
  bool loaded = false;
  std::string selected_id;
  designer::Clipboard clipboard;
  bool left_open = false;
  bool right_open = false;
  bool show_title_bar = true;
  bool show_status_bar = true;
  // Real window configuration parsed from the entry source at
  // open (theme colour/type, 状态栏颜色/标题颜色/…): preview
  // title/status bars follow it, system default when absent.
  designer::ui::WindowChrome chrome;
  std::string message;
  bool message_error = false;
  // Modal layer: "" / notice / conflict / exit / delete / rename /
  // prop / size / color / enum / device.
  std::string dialog;
  std::string edit_node;
  std::string edit_prop;
  bool edit_parent_channel = false;
  std::string edit_error;
  long long pending_color = -16777216;  // opaque black ARGB
  int rename_outside_refs = 0;
  // Renames applied to the model whose 事件 headers still need
  // rewriting in the emitted text at save time.
  std::vector<std::pair<std::string, std::string>> pending_renames;
  std::set<std::string> collapsed_tree;
  std::set<std::string> collapsed_groups;
  // Component-palette categories folded shut （布局/基础/选择/展示）.
  // Preview-only state: survives drawer close and designer
  // re-open (OpenDesigner does not clear it), never written back.
  std::set<std::string> collapsed_palette;
  // Simulated device size in dp (0 = 本机， resolved to the real
  // window dp at paint) + shell form/toggle.  Preview-only.
  double device_w = 412.0;
  double device_h = 915.0;
  std::string device_name = "大屏手机";
  designer::ui::ShellKind device_kind =
      designer::ui::ShellKind::Phone;
  // User-added devices (host loads/persists; see callbacks).
  std::vector<designer::ui::DevicePreset> custom_devices;
  bool device_add_open = false;  // add-custom form in dropdown
  designer::ui::ShellKind device_add_kind =
      designer::ui::ShellKind::Phone;
  bool show_shell = true;
  // Real window dp (theme), for 本机 resolution.
  double window_w = 0.0;
  double window_h = 0.0;
  // Latched full-window dp for 本机： the IME shrinks the client
  // height (411x914 -> 411x504 seen 2026-12-23), which must not
  // shrink the simulated device.  Only a larger-area window
  // (first frame, leaving split-screen) re-latches.
  double benji_w = 0.0;
  double benji_h = 0.0;
  // Canvas drag state: body drag moves (by parent kind), handle
  // drag resizes.  drag_x/drag_y = pointer in device dp (chrome
  // included, painter space); drag_start_* = pointer + node rect
  // in document dp at gesture start; drag_dx/dy = pointer delta
  // in document dp.  Write-back happens once, on gesture end,
  // through designer::ui::PlanResize/PlanMove.
  std::string drag_id;
  float drag_x = 0.0F;
  float drag_y = 0.0F;
  bool dragging = false;
  int drag_mode = 0;  // 0 none, 1 move, 2 resize
  designer::ui::Handle drag_handle = designer::ui::Handle::None;
  double drag_start_x = 0.0;
  double drag_start_y = 0.0;
  double drag_dx = 0.0;
  double drag_dy = 0.0;
  designer::Rect drag_start_rect;
  // Last painted canvas size (written by the painter) so gesture
  // hit-testing measures into the same viewport that was drawn.
  float canvas_w = 0.0F;
  float canvas_h = 0.0F;
  // Canvas window-space origin (dp), recorded by the origin-probe
  // layout / drag calibration.  PointerEvent::position is window
  // space, so canvas-local = position - origin; hand-summing bar
  // heights missed the safe-area inset and landed touches ~30dp
  // low on device (user video 2026-12-26).  -1 = not yet known.
  float canvas_origin_x = -1.0F;
  float canvas_origin_y = -1.0F;
  float drawn_origin_x = -1.0F;
  float drawn_origin_y = -1.0F;
  // Drawn-component mode (P0): same designer, draw mode instead
  // of layout mode.  Editor state is the neutral-model editor
  // core; preview_* drive actual-scene preview scrubbing in
  // layout mode (progress 0..1, pressed state, dark override
  // -1 = follow host theme).
  bool drawn_mode = false;
  // Standalone drawn surface (plugin-declared designer_surface):
  // entered without a layout document, so back/‹返回 leaves the
  // designer entirely instead of dropping into layout mode.
  // drawn_title is the declared surface title ("" = default).
  bool drawn_standalone = false;
  std::string drawn_title;
  // Drawn P1 panels: completeness report toggle + token being
  // edited (name cycles the current theme's token table).
  bool drawn_show_validation = false;
  // Bottom panels (layers/timeline/text/path/token) collapse so
  // the drawing canvas can take the freed height.
  bool drawn_show_panels = true;
  std::string drawn_token_name;
  // Drawn P2 behavior-composition panel: toggle + parameter
  // being edited (name cycles the selected primitive's schema
  // from drawn_editor's generic table; host only renders it).
  bool drawn_show_behaviors = false;
  std::string drawn_behavior_param;
  // Drawn P3 root-settings row: setting being edited (name
  // cycles drawn_editor's RootSettings() declaration).
  std::string drawn_root_setting;
  designer::drawn::DrawnEditor drawn_editor;
  // PERF-A evaluation caches (fingerprint-keyed in the editor
  // core): view-only / stroke-preview frames reuse the last
  // command list instead of re-flattening the whole scene.
  designer::drawn::SceneCache drawn_scene_cache;
  designer::drawn::EvalCache drawn_eval_caches[3];
  designer::drawn::EvalCache drawn_thumb_caches[5];
  float drawn_canvas_w = 0.0F;
  float drawn_canvas_h = 0.0F;
  int drawn_drag_anchor = -1;   // node-edit drag target
  int drawn_node_mode = 0;      // 0 drag, 1 insert, 2 delete
  // C2 bezier: selected anchor (node-type buttons act on it),
  // handle drag target (which: 0 in / 1 out, -1 none), pen
  // press-drag anchor being shaped.
  int drawn_sel_anchor = -1;
  int drawn_drag_handle = -1;
  int drawn_pen_anchor = -1;
  // C1 canvas view transform + grid snap + alignment guides.
  designer::drawn::ViewTransform drawn_view;
  bool drawn_snap = true;
  double drawn_guide_x = -1e9;  // design units, -1e9 = none
  double drawn_guide_y = -1e9;
  // Manual two-pointer pinch (TransformGesture stole the single
  // pointer and canceled freehand strokes, device 2026-12-26):
  // active pointers in canvas-local dp + last pinch geometry.
  std::map<long long, std::pair<float, float>> drawn_pointers;
  double drawn_pinch_dist = 0.0;
  double drawn_pinch_cx = 0.0;
  double drawn_pinch_cy = 0.0;
  // UI restructure (frame-animation board form): floating
  // toolbar position/orientation, onion skin, timeline play,
  // 更多 panel (old bars/panels, default collapsed), select-tool
  // drag (move/scale/rotate/pan/lasso) and pointer readout.
  bool drawn_show_more = false;
  bool drawn_onion = false;
  bool drawn_playing = false;
  int drawn_play_gen = 0;
  // Toolbar centre in canvas dp; -1 = default right edge.
  // Orientation/length derive from LayoutToolbar (nearest edge).
  float drawn_toolbar_cx = -1.0F;
  float drawn_toolbar_cy = -1.0F;
  bool drawn_tools_expanded = false;
  int drawn_toolbar_page = 0;  // paging replaces in-bar scroll
  bool drawn_canvas_relayout_pending = false;
  // UI collapse round: everything except the canvas folds to
  // icon handles; default entry is canvas-maximal.
  bool drawn_show_top = false;
  bool drawn_show_timeline = false;
  bool drawn_show_tracks = false;
  bool drawn_show_bottom = false;
  bool drawn_show_zoom = false;
  bool drawn_show_magnifier = false;
  bool drawn_show_brush = true;
  bool drawn_show_layers = false;  // C3 layer panel
  bool drawn_show_style = false;  // C4 style panel
  bool drawn_show_reference = false;  // C5 reference panel
  bool drawn_show_history = false;    // C5 history panel
  // Decoded-once reference image cache (path-keyed; a failed
  // load caches the empty asset so paint never retries).
  std::string drawn_ref_cache_path;
  huxerui::ImageAsset drawn_ref_asset;
  // Text tool create/edit: inline input row + focus handle
  // so tapping canvas with the text tool raises the IME.
  bool drawn_text_editing = false;
  long long drawn_last_tap_ms = 0;
  std::string drawn_last_tap_layer;
  // C4 style editing: target fill/stroke/ink, selected
  // gradient stop (-1 = whole paint), palette delete mode.
  std::string drawn_style_target = "fill";
  int drawn_style_stop = -1;
  bool drawn_palette_delete = false;
  bool drawn_show_component_list = false;  // top dropdown
  bool drawn_new_component = false;
  int drawn_new_comp_size = 0;
  std::string drawn_rename_component;
  // Iconize round: long-press tooltip (name bubble) for icon
  // buttons; release click suppressed so showing the name
  // never triggers the action (state machine in ui core).
  designer::ui::IconTooltip drawn_tooltip;
  double drawn_layer_drag_accum = 0.0;
  int drawn_sel_mode = 0;  // 0 none 1 move 2 scale 3 rotate 4 pan 5 lasso
  std::string drawn_drag_layer;
  double drawn_drag_last_x = 0.0;
  double drawn_drag_last_y = 0.0;
  double drawn_drag_cx = 0.0;
  double drawn_drag_cy = 0.0;
  double drawn_drag_last_dist = 0.0;
  double drawn_drag_last_angle = 0.0;
  bool drawn_drag_undo_started = false;
  std::size_t drawn_drag_undo_base = 0;
  std::vector<designer::drawn::Point> drawn_lasso;
  // Brush panel (toolbar 画笔 = Freehand + brush_mode):
  // custom-tip section toggle, tip outline points in the
  // small canvas' local dp, parameter being stepped, and
  // pack-load replace toggle.
  bool drawn_brush_custom = false;
  std::vector<designer::drawn::Point> drawn_tip_points;
  std::string drawn_brush_param = "spacing";
  bool drawn_brush_replace = false;
  bool drawn_pointer_down = false;
  double drawn_pointer_x = 0.0;  // design units, readout/magnifier
  double drawn_pointer_y = 0.0;
  // Last raw pointer pressure/size/tilt as reported by the
  // platform (0 = unreported); brush strokes resolve the
  // pressure via drawn::ResolvePointerPressure.
  double drawn_pointer_pressure = 0.0;
  double drawn_pointer_size = 0.0;
  double drawn_pointer_tilt_x = 0.0;
  double drawn_pointer_tilt_y = 0.0;
  bool drawn_pointer_pressure_fallback = false;
  double preview_progress = 1.0;
  bool preview_pressed = false;
  int preview_dark_override = -1;

  void SetMessage(std::string text, bool is_error = false) {
    message = std::move(text);
    message_error = is_error;
  }
};

std::shared_ptr<DesignerState> MakeDesignerState();

// Opens (or re-opens) the designer on a source file's text.
// notice_seen=false shows the first-run 约束须知 dialog first.
// Returns false with `error` when no window class can be located.
bool OpenDesigner(
    std::shared_ptr<DesignerState> state, const std::string& path,
    const std::string& text, bool notice_seen, std::string* error,
    const std::vector<MetadataLibInput>& metadata_libs = {},
    const std::vector<PluginComponentInput>& plugin_components = {},
    std::vector<std::string>* component_conflicts = nullptr);

// Opens the drawn-component designer standalone on a neutral
// model directory (library.json + components/<id>.json), for a
// plugin-declared designer_surface. Re-opening the same directory
// keeps unsaved edits; a dirty editor on another directory is
// refused by name instead of silently discarding it.
bool OpenDrawnDesigner(std::shared_ptr<DesignerState> state,
                       const std::string& model_dir,
                       const std::string& title, std::string* error);

[[huxerui::composable]]
huxerui::View BuildDesignerPage(const DesignerTheme& theme,
                                std::shared_ptr<DesignerState> state,
                                DesignerCallbacks callbacks,
                                std::function<void()> bump);

// System-back handling inside the designer: close dialog, else
// close drawer, else dirty-exit prompt, else leave via on_back.
// Always consumes the back press while the page is shown.
void DesignerBack(std::shared_ptr<DesignerState> state,
                  const DesignerCallbacks& callbacks,
                  const std::function<void()>& bump);

// Two-finger pinch from the Java bridge (MainActivity consumes
// 2-pointer MotionEvents because HuxerUI 0.8.0 collapses
// multi-touch; the page Pointer handler never sees two
// fingers on device). Zooms around the pinch centre and pans
// by the centre delta; fractions are of window size. Returns
// zoom percent after applying, or -1 when not in drawn mode.
int ApplyDrawnPinch(std::shared_ptr<DesignerState> state,
                    float scale, bool ended, float center_x_fraction,
                    float center_y_fraction, float delta_x_fraction,
                    float delta_y_fraction, float window_w,
                    float window_h);

}  // namespace tiehuxer::designer_page
