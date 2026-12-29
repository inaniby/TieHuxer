// TieHuxer P4b/P4c designer UI logic that does not need HuxerUI:
// canvas hit-testing, drag drop-target resolution, property-panel
// input parsing/formatting/filtering, and designer source-file
// picking.  Pure C++ over the P4a core (designer.h), host-tested
// by tests/designer_ui_tests.cpp.  The HuxerUI page itself lives
// in designer_page.*.
#pragma once

#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "designer.h"

namespace tiehuxer::designer::ui {

// Deepest measured node containing (x, y) in dp (root at 0,0);
// ties break to the smaller rect.  "" when nothing contains it.
std::string HitTestNode(const Document& doc, const MeasureResult& measure,
                        double x, double y);

// Where a dragged node would land if dropped at (x, y).
struct DropTarget {
  bool valid = false;
  std::string parent_id;  // container receiving the node
  int index = -1;         // sibling position (-1 = append)
  std::string reason;     // why invalid (shown to the user)
};
DropTarget ResolveDrop(const Document& doc, const MeasureResult& measure,
                       double x, double y, const std::string& dragged_id);

// True when `ancestor` is `id` itself or one of its ancestors.
bool IsAncestorOrSelf(const Document& doc, const std::string& ancestor,
                      const std::string& id);
// Sibling index of a node among its parent's children (-1 absent).
int SiblingIndex(const Document& doc, const std::string& id);
// Target parent for 添加组件: the selected node when it is a
// layout, else its parent layout, else the root.  "" when the
// document has no root yet (caller adds a root layout first).
std::string AddParentFor(const Document& doc,
                         const std::string& selected_id);

// ------------------------------------------------------ property panel

struct PropInputResult {
  bool ok = false;
  Value value;
  std::string error;
};
// Parses panel text into a property value per the schema editor
// kind.  宽度/高度 accept -1（填满）/-2（包内容）/dp numbers/"Ndp"/
// "N%" text.  Empty text is an error (deletion is its own action,
// P4-8), never a silent clear.
PropInputResult ParsePropInput(const PropSchema& schema,
                               const std::string& text);
// One-line panel display of a set value: colors as #AARRGGBB,
// width/height -1/-2 named, text verbatim, enums as 类.成员.
std::string FormatPropValue(const std::string& name, const Value& value);
// Search filter: substring match on name (ASCII case-insensitive).
bool PropMatchesQuery(const std::string& name, const std::string& query);

// ------------------------------------------------- default properties
//
// Unset properties show their effective default in the panel
// (user 2026-12-23), marked 默认； only an actual change writes
// back, so merely opening the panel never pollutes the source.
// Sources, per entry in the table: the basic-library setter's
// Android target default (the library keeps no backing fields --
// every 属性写 forwards to the Android View, checked in
// stdlib-t/组件 sources), or the designer's own measure semantics
// where those define the unset behaviour （宽度/高度 -2 wrap, root
// -1 fill, margins/ratios 0).  Anything theme-dependent or not
// provable from those sources （字体颜色/字体大小/内边距/对齐方式…)
// returns nullopt and the panel shows 未设置 instead of inventing
// a value.
std::optional<Value> DefaultPropValue(const Node& node,
                                      const PropSchema& schema,
                                      const std::string& parent_kind);

struct PropDisplay {
  bool is_set = false;
  bool is_default = false;  // unset, showing the effective default
  std::string text;         // panel one-liner (…（默认） / 未设置）
};
PropDisplay DisplayProp(const Node& node, const PropSchema& schema,
                        const std::string& parent_kind);

// ------------------------------------------- selection operations
//
// Enablement of the left-drawer operation row.  No selection ->
// 前移/后移/复制/删除 all disabled (user 2026-12-23: the selected
// menu-item state lingered with nothing selected); 粘贴 follows
// the clipboard alone.  The page renders exactly this, so host
// tests pin the no-selection state.
struct SelectionOps {
  bool has_selection = false;
  bool can_move_prev = false;
  bool can_move_next = false;
  bool can_copy = false;
  bool can_paste = false;
  bool can_delete = false;
};
SelectionOps OpsForSelection(const Document& doc,
                             const std::string& selected_id,
                             bool clipboard_empty);

// --------------------------------------------- drag resize / move
//
// Manual drag editing (user 2026-12-23): 8 resize handles on the
// selection frame write 宽度/高度 (concrete dp; -1/-2 remain
// reachable from the property panel), dragging the body moves by
// parent kind -- 自适应布局 writes 横坐标/纵坐标, 相对布局 writes
// $左外边距/$上外边距, 线性布局 (and everything else) reorders /
// reparents by drop point.  Dropping outside the current parent
// keeps the old reparent behaviour for 自适应/相对 too.  All
// geometry is device dp from Measure, the same rects the painter
// draws; the page converts pointer points through CanvasToDevice.
enum class Handle { None, NW, N, NE, E, SE, S, SW, W };

// Handle centres on a selection rect, in paint/hit order
// (corners first so they win over edges on small rects).
std::vector<std::pair<Handle, std::pair<double, double>>> HandleCenters(
    const Rect& rect);
// Nearest handle within `tolerance` device dp of (x, y), else
// None.  Tolerance is the page's constant canvas grab size
// divided by the shell scale.
Handle HitTestHandle(const Rect& rect, double x, double y,
                     double tolerance);
// Rect after dragging `handle` by (dx, dy); the opposite edge
// stays put, size clamps to min_size (default 8dp so the frame
// stays grabbable).
Rect ResizeRect(const Rect& start, Handle handle, double dx, double dy,
                double min_size = 8.0);

// One drag gesture's write-back plan: either property writes /
// removals (applied as one undo step) or a tree move.  valid +
// empty = no-op (dropped back where it started).
struct DragPlan {
  bool valid = false;
  std::string reason;   // why invalid (shown to the user)
  std::string summary;  // what happened (shown after applying)
  std::vector<Document::PropWrite> writes;
  std::vector<Document::PropRemoval> removals;
  std::string move_parent;  // non-empty: MoveNode to here…
  int move_index = -1;      // …at this sibling index
  bool empty() const {
    return writes.empty() && removals.empty() && move_parent.empty();
  }
};
DragPlan PlanResize(const Document& doc, const MeasureResult& measure,
                    const std::string& id, Handle handle, double dx,
                    double dy);
// dx/dy: pointer delta in device dp; drop_x/drop_y: pointer
// position in device dp (reorder/reparent resolution).
DragPlan PlanMove(const Document& doc, const MeasureResult& measure,
                  const std::string& id, double dx, double dy,
                  double drop_x, double drop_y);
// Applies a valid plan (one undo step).  Empty plan: success,
// no undo step.
bool ApplyDragPlan(Document& doc, const std::string& id,
                   const DragPlan& plan, std::string* error = nullptr);

// -------------------------------------------------------- entry picking

// Picks which project source file the designer opens from
// (path, text) candidates: first file whose window class carries
// a 根布局 declaration, else first with any @组件配置, else first
// parseable window class, else -1.  绳包 copies must be excluded
// by the caller.
int PickDesignerFileIndex(
    const std::vector<std::pair<std::string, std::string>>& candidates);

// Event names already implemented for a variable in source text
// (`事件 变量:事件名(` headers), for the 已添加 mark in the event
// list.  Order of appearance, duplicates removed.
std::vector<std::string> ExistingEvents(const std::string& source,
                                        const std::string& var_name);

// ------------------------------------------------- device size + shell

// Shell form the simulated frame takes.  Selecting a device
// swaps the shell to match (user 2026-12-23): phone = punch-hole
// + side buttons + big corner radius, tablet = uniform thick
// bezel + small radius + no 5G, fold = centre crease.
enum class ShellKind { Phone, Tablet, Fold };

// One selectable preview device size in dp.  width/height <= 0
// means 本机： resolved by the page to the real window size in dp
// (full window, NOT the designer canvas -- the canvas is shorter
// than the screen, which made 本机尺寸 wrong, user 2026-12-23).
struct DevicePreset {
  std::string name;
  double width = 0.0;
  double height = 0.0;
  ShellKind kind = ShellKind::Phone;
  bool custom = false;
};
const std::vector<DevicePreset>& DevicePresets();

// Right-aligned size text for a device row: "393 × 873", or the
// resolved 本机 dp when width/height are given, else "自适应".
std::string DeviceSizeLabel(const DevicePreset& preset);
std::string DeviceSizeLabel(double width, double height);

// Shell kind guessed from a size (custom devices): width >= 600
// dp is a tablet, near-square large is a fold, else phone.
ShellKind ShellKindForSize(double width, double height);
const char* ShellKindName(ShellKind kind);

// User-added devices, persisted by the host as text lines
// "name\twidth\theight\tkind" (kind phone/tablet/fold).
// Parse skips malformed/out-of-range/duplicate-name lines and
// caps at 20; serialize is its inverse for valid entries.
std::vector<DevicePreset> ParseCustomDevices(const std::string& text);
std::string SerializeCustomDevices(
    const std::vector<DevicePreset>& devices);
// Validates a would-be custom device; "" when acceptable, else a
// named Chinese error (empty/dup name, bad dimension, cap).
std::string CustomDeviceError(
    const std::vector<DevicePreset>& existing, const std::string& name,
    double width, double height);

// Parses a custom device dimension: a plain number in
// [200, 2000] dp, optional "dp" suffix.  Empty/garbage/out of
// range -> nullopt (caller shows a named error, never guesses).
std::optional<double> ParseDeviceDimension(const std::string& text);

// Where the simulated screen lands inside the canvas (canvas dp):
// the device rect scaled to fit (never above 1.25x so small
// devices stay readable), centred, with room for the shell bezel
// when `shell` is on.  Hit-testing inverts this exact geometry,
// so painting and gestures cannot drift apart.  Pure preview
// state: it never enters the document or the write-back.
struct ShellGeometry {
  double device_w = 0.0;  // simulated screen size in device dp
  double device_h = 0.0;
  double scale = 1.0;     // canvas dp per device dp
  double screen_x = 0.0;  // screen top-left in canvas dp
  double screen_y = 0.0;
  double bezel = 0.0;     // shell frame thickness in canvas dp
};
ShellGeometry ComputeShellGeometry(double canvas_w, double canvas_h,
                                   double device_w, double device_h,
                                   bool shell,
                                   ShellKind kind = ShellKind::Phone);
// Canvas point -> device point (inverse of the paint transform).
std::pair<double, double> CanvasToDevice(const ShellGeometry& geo,
                                         double x, double y);

// Soft shell shadow as layered translucent rects (outer -> inner).
// Deliberately faint (user 2026-12-23 asked to weaken it): light
// cumulative alpha ~4.2% at the shell edge vs the old three
// 0.05 layers' ~14.3%, spread 4.5dp vs 6dp, drop 3dp vs 4dp.
// Dark surround is near-black, so alphas halve again.  Layered
// rects, not DrawShadow: its falloff ring peaks a blur-radius
// away, leaving a detached crescent under the shell bottom.
struct ShellShadowLayer {
  double expand = 0.0;  // canvas dp beyond the shell rect
  double drop = 0.0;    // downward offset in canvas dp
  double alpha = 0.0;   // black overlay alpha, 0..1
};
std::vector<ShellShadowLayer> ShellShadowLayers(bool dark);

// ------------------------------------------------- window chrome
//
// Preview title/status bars follow the designed app's real window
// configuration, not a template colour: @主题配置.主题色/主题类型
// annotations and window property assignments in the entry source
// (标题/标题颜色/状态栏颜色/状态栏字体黑色/显示标题栏/沉浸模式2,
// basic-library 安卓_窗口 properties).  No configuration -> system
// default (light: white bars, dark text/icons; dark: dark title,
// black status), never the old MD-template red.
struct WindowChrome {
  std::optional<long long> theme_color;   // ARGB
  std::optional<long long> status_color;  // ARGB
  std::optional<long long> title_color;   // ARGB (title text)
  std::optional<std::string> title;
  std::optional<bool> show_title;
  std::optional<bool> status_dark_icons;
  bool immersive = false;
  bool theme_dark = false;
  bool theme_light = false;
  bool dark_title_bar = false;  // MD亮主题_暗色标题栏
  bool no_title_bar = false;    // *无标题栏 theme type
};
WindowChrome ParseWindowChrome(const std::string& source);

struct ResolvedChrome {
  long long title_bg = 0;    // ARGB
  long long title_text = 0;  // ARGB
  long long status_bg = 0;   // ARGB
  bool status_dark_icons = true;
  bool show_title = true;
  std::string title;
};
ResolvedChrome ResolveChrome(const WindowChrome& chrome, bool host_dark,
                             const std::string& fallback_title);

// Long-press icon-name bubble state (iconize round).
// Mechanism (third fix, device judge 2026-12-27 rounds 1-3):
// showing the bubble rebuilds the page tree (bump), and ANY
// tree rebuild cancels the long-press pointer -- round 1
// Ended never arrived (bubble stuck), round 2/3 Canceled
// arrived ~0.6s after Started while the finger was still
// down (bubble vanished / never seen in dump).  Overlay
// shape tuning cannot fix that, so display is decoupled
// from the gesture lifecycle: Started shows; gesture
// Canceled only stamps click suppression and KEEPS the
// bubble (no hide, no rebuild); the bubble hides on the
// global pointer Up observed at the page root via
// PointerIntercept (returning false, never owning), on a
// normal gesture Ended if one ever arrives, or on a
// generation-guarded fallback expiry so it can never stick.
// Pure state so the contract is host-tested.
struct IconTooltip {
  std::string label;        // shown name, "" = hidden
  float x = 0.0F;           // finger window position
  float y = 0.0F;
  std::string lp_label;     // last long-pressed icon
  long long lp_ended_ms = 0;
  int generation = 0;       // increments per Started

  int Started(const std::string& name, float px, float py) {
    label = name;
    x = px;
    y = py;
    lp_label = name;
    return ++generation;
  }
  // Normal release (rare: rebuild usually cancels first).
  bool Ended(long long now_ms) {
    const bool was_shown = !label.empty();
    label.clear();
    lp_ended_ms = now_ms;
    return was_shown;
  }
  // Gesture canceled by the show-rebuild while the finger is
  // still down: keep showing, stamp suppression, no hide.
  void Canceled(long long now_ms = 0) {
    if (now_ms > 0) lp_ended_ms = now_ms;
  }
  // Global pointer Up/Cancel at the page root: the real
  // release.  Hides and re-stamps so the release click that
  // follows is suppressed for 700ms (name only, no action).
  bool PointerReleased(long long now_ms) {
    if (label.empty()) return false;
    label.clear();
    lp_ended_ms = now_ms;
    return true;
  }
  // Fallback expiry for the Started generation: hides only
  // if no newer long press superseded it.
  bool Expire(int gen) {
    if (gen != generation || label.empty()) return false;
    label.clear();
    return true;
  }
  bool SuppressClick(const std::string& name,
                     long long now_ms) const {
    return lp_label == name && now_ms - lp_ended_ms < 700;
  }
};

// First-run notice (original form, research §2.3): the four layout
// constraints plus the generated-code warning.  Shown once; the
// host persists the seen flag.
const std::vector<std::string>& DesignerNoticeLines();

}  // namespace tiehuxer::designer::ui
