// Drawn-component editor core (P1 copy, DESIGN.md §8; P1-REPORT
// §0 contract drawlib/1.1): neutral-model load/save, scene
// evaluation and tool
// state for the designer draw mode + actual-scene preview.  Pure
// C++, no HuxerUI: host-testable (tests/drawn_editor_tests.cpp).
// The editor only reads/writes the neutral model; evaluation
// follows the shared口径: path flatten + arc-length resample to
// 64 points, seed keyframe = all points at the seed, progress
// interpolation between keyframes, tokens resolved per theme.
#pragma once

#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace tiehuxer::designer::drawn {

// ------------------------------------------------------------ JSON
// Order-preserving JSON value; canonical output sorts keys
// alphabetically (fixed key order, matching the model tool) and
// prints non-integer numbers with 3 decimals.
struct Json {
  enum class Kind { Null, Bool, Num, Str, Arr, Obj };
  Kind kind = Kind::Null;
  bool boolean = false;
  double num = 0.0;
  bool num_is_int = false;
  std::string str;
  std::vector<Json> arr;
  std::vector<std::pair<std::string, Json>> obj;

  static Json BoolOf(bool v);
  static Json IntOf(long long v);
  static Json NumOf(double v);
  static Json StrOf(std::string v);
  static Json ArrOf(std::vector<Json> v = {});
  static Json ObjOf(
      std::vector<std::pair<std::string, Json>> v = {});

  const Json* Get(const char* key) const;
  Json* GetMut(const char* key);
  void Set(const std::string& key, Json value);
  std::string Text(const char* key,
                   const std::string& fallback = "") const;
  double Num(const char* key, double fallback = 0.0) const;
  bool BoolOr(const char* key, bool fallback = false) const;
  bool IsObj() const { return kind == Kind::Obj; }
  bool IsArr() const { return kind == Kind::Arr; }
};

bool ParseJson(const std::string& text, Json* out,
               std::string* error = nullptr);
std::string CanonicalJson(const Json& value);

// ------------------------------------------------------------ scene
struct Point {
  double x = 0.0;
  double y = 0.0;
};
struct Rect {
  double x = 0.0;
  double y = 0.0;
  double w = 0.0;
  double h = 0.0;
};

// A component plus the envelope that carries its tokens/styles
// (library.json, or a preview-scene envelope from metadata).
struct Scene {
  Json component;  // component object (id/designSize/layers/...)
  // Library envelope: tokens/textStyles/icons/motions/...; may
  // be Null for a bare component.
  Json envelope;
  // Sibling components by id (nested-instance expansion, P1).
  // Filled from envelope "components" (object map or array of
  // component objects) and always contains `component` itself.
  std::map<std::string, Json> components;
  std::string id;
  double design_w = 0.0;
  double design_h = 0.0;
  bool valid = false;
};

// Accepts a bare component object or an envelope
// {component:{...}, tokens/themes/textStyles:{...}}.
bool ParseScene(const Json& root, Scene* out,
                std::string* error = nullptr);
bool ParseSceneText(const std::string& text, Scene* out,
                    std::string* error = nullptr);

// Token name -> ARGB (signed 32-bit in a long long, the designer
// colour convention).  Builtin light/dark defaults are merged
// under the library's declared tokens.
std::map<std::string, long long> ResolveTokens(const Scene& scene,
                                               bool dark);
// "#RGB" / "#RRGGBB" / "#RRGGBBAA" (model token form) -> ARGB.
bool ParseColor(const std::string& text, long long* argb);

struct GradientStop {
  double at = 0.0;      // 0..1
  long long argb = 0;   // token-resolved exact colour
};

struct DrawCmd {
  // Gradient/Shadow are the P1 fillGradient/shadowPath ops
  // (P1-REPORT §0); Fill/Stroke/Text keep their P0 meaning.
  // P2 (P2-CONTRACT): BackdropBlur = fill.backdrop paint
  // (points polygon, argb = tint with opacity applied,
  // backdrop_blur in output units); ClipRect/ClipEnd bracket
  // scroll items (rect = clip viewport in output units).
  enum class Kind {
    Fill,
    Stroke,
    Text,
    Gradient,
    Shadow,
    BackdropBlur,
    ClipRect,
    ClipEnd,
    // P3 textEdit/root (P3-CONTRACT): SelectionRect/CaretRect/
    // CompositionUnderline carry rect+argb+behavior_id;
    // RootInsets rect = {left,top,right,bottom} in output
    // units; RootResize rect = resized root box and
    // keyboard_height the keyboard height (output units).
    SelectionRect,
    CaretRect,
    CompositionUnderline,
    RootInsets,
    RootResize,
    // Brush stamp (BRUSH-MODEL.md §4): one command per stamp
    // sub-shape; points = 32-point closed outline in output
    // units, argb already carries layer opacity x brush
    // opacity x flow (brush_alpha is that factor, do not
    // multiply again).  softness/grain/glow are rendering-face
    // parameters the canvas approximates (exporter口径).
    BrushStamp
  };
  Kind kind = Kind::Fill;
  // Nested-instance / icon / group expansion prefixes the child
  // layer id: "<instance>/<layer>".
  std::string layer_id;
  std::vector<Point> points;  // polygon (output units, see below)
  bool closed = true;
  long long argb = 0;
  double stroke_width = 1.0;
  std::string text;  // Text
  Rect rect;         // Text bounds (output units)
  double font_size = 15.0;
  double letter_spacing = 0.0;   // Text (textStyles, P1)
  std::string overflow;          // Text: ellipsis/clip/wrap/shrink
  int max_lines = 0;             // Text, 0 = unset
  double gradient_angle = 0.0;   // Gradient: 0=left->right, 90=top->bottom
  std::vector<GradientStop> stops;  // Gradient / gradient Stroke
  // C4 radial gradient (fill Gradient or gradient Stroke):
  // centre/radius in output units (model centre is bbox-
  // relative, radius a fraction of the bbox long side).
  bool gradient_radial = false;
  Point gradient_center;
  double gradient_radius = 0.0;
  // C4 stroke style (Stroke kind): dash lengths in output
  // units (dash_on<=0 = solid), cap butt/round/square,
  // join miter/round/bevel, align center/inside/outside.
  double dash_on = 0.0;
  double dash_off = 0.0;
  double dash_offset = 0.0;
  std::string stroke_cap = "butt";
  std::string stroke_join = "miter";
  std::string stroke_align = "center";
  double shadow_dx = 0.0;        // Shadow, scaled with size
  double shadow_dy = 0.0;
  double shadow_blur = 0.0;
  double backdrop_blur = 0.0;    // BackdropBlur, scaled
  std::string behavior_id;       // ClipRect/ClipEnd owner
  bool placeholder = false;      // Text: placeholder rendering
  std::string text_align;        // Text: ""=center, "left"
  double keyboard_height = 0.0;  // RootResize
  std::string blend = "normal";  // C3 layer blend mode
  std::string brush_id;          // BrushStamp: brush definition id
  int brush_index = 0;           // BrushStamp: stamp index in stroke
  Point brush_center;            // BrushStamp: output units
  double brush_size = 0.0;       // BrushStamp: stamp width, output units
  double brush_angle = 0.0;      // BrushStamp: degrees
  double brush_alpha = 1.0;      // BrushStamp: alpha factor applied
  double brush_softness = 0.0;   // BrushStamp: 0..1
  double brush_grain = 0.0;      // BrushStamp: 0..1
  double brush_glow = 0.0;       // BrushStamp: 0..1
  double brush_glow_radius = 0.0;  // BrushStamp: output units
};

struct EvalOptions {
  bool dark = false;
  std::string state = "normal";  // single state (P0 form)
  // Full state set (P1): merged in canonical order
  // normal<hover<focused<pressed<selected<expanded<disabled
  // (expanded added P2) regardless of list order.  When
  // non-empty it supersedes `state`.
  std::vector<std::string> states;
  // Variant axis selections {axis: value}; unlisted axes use
  // their declared default.  Override order: base < variant <
  // state < instance override < animation.
  std::map<std::string, std::string> variants;
  double progress = 1.0;  // appear animation progress 0..1
  // P2: progress was explicitly chosen (editor scrub).  When
  // false and an animation carries progressBinding, progress
  // is derived from the bound property/behavior value.
  bool progress_set = false;
  // P2 behavior runtime state by behavior id (entry id, else
  // primitive): scroll {offset:[x,y]}, overlay {open:bool},
  // valueDrag/select {value:...}.  Absent = initial state.
  std::map<std::string, Json> behavior_state;
  // P2 numeric property values by property id (positionBinding
  // / progressBinding / overlay property).  Absent = declared
  // numeric default.
  std::map<std::string, double> property_values;
  // Preview size in design units; 0 = designSize.  Layers with
  // constraints map by anchor/stretch rules, others scale
  // non-uniformly (P0口径).  Output commands are in this size's
  // coordinate space (design units when unset).
  double size_w = 0.0;
  double size_h = 0.0;
  // Property overrides by property id (e.g. {"text": "确定"}).
  // "*" applies to the single text layer when its bind is absent
  // from the map (layout-preview text propagation).
  std::map<std::string, std::string> text_overrides;
  // P3 root keyboard avoidance preview: keyboard height in
  // design units.  behavior_state["root"].keyboardHeight, when
  // present, wins over this (contract state面).
  double root_keyboard_height = 0.0;
};

// Flatten one path layer to a polygon (anchors+handles cubic,
// roundRect parameter shape, or SVG-ish path string), before
// animation.  Empty for non-path layers.
std::vector<Point> LayerPolygon(const Json& layer);
// Arc-length resample of a closed polygon to `count` points.
std::vector<Point> ResampleClosed(const std::vector<Point>& poly,
                                  std::size_t count = 64);
double PolygonArea(const std::vector<Point>& poly);

// Evaluate the scene to normalized draw commands in design units.
std::vector<DrawCmd> Evaluate(const Scene& scene,
                              const EvalOptions& options);

// PERF-A evaluation cache: one slot, keyed by a 128-bit
// structural fingerprint of (scene component + envelope +
// sibling components + options).  A hit returns the previous
// command list untouched, so view-only frames (zoom/pan drag,
// magnifier repaint, onion skin) and stroke-preview frames
// (model unchanged while sampling) skip flatten/evaluate
// entirely.  Any model or option change changes the
// fingerprint and re-evaluates; semantics are Evaluate's.
// PERF-A scene snapshot cache: CurrentScene() deep-copies the
// library snapshot; the page rebuilds on every pointer move.
// Keyed by the same structural fingerprint as EvalCache
// (component + library, plus every sibling only when the open
// component nests instances), so any model/token edit misses.
struct SceneCache {
  std::uint64_t key_lo = 0;
  std::uint64_t key_hi = 0;
  bool valid = false;
  std::shared_ptr<const Scene> scene;
};
struct EvalCache {
  std::uint64_t key_lo = 0;
  std::uint64_t key_hi = 0;
  bool valid = false;
  std::vector<DrawCmd> cmds;
};
const std::vector<DrawCmd>& EvaluateCached(const Scene& scene,
                                           const EvalOptions& options,
                                           EvalCache* cache);
// Hit areas at the evaluated progress/state (follow-shape areas
// test the current polygon; rect areas test their rect).
bool HitTest(const Scene& scene, const EvalOptions& options,
             double x, double y);

// ---------------------------------------------- preview sizing
// P0 residual (canvas node ~37x11dp vs design 160x72): a fresh
// node carries no declared 宽度/高度, the host measurer fell
// back to a generic metadata intrinsic (96x48) and the scene
// fit then subtracted 32dp padding and contain-fitted the
// design box, so the drawn box shrank to ~36x16.  The editor
// core口径: an undeclared/wrap (-2) node size IS the design
// size, and fitting a scene into its node rect uses the whole
// rect (padding only for the draw-mode canvas, passed in).
struct PreviewFit {
  double scale = 1.0;
  double ox = 0.0;  // offset of design box inside the rect
  double oy = 0.0;
  double w = 0.0;   // drawn design-box size
  double h = 0.0;
};
PreviewFit FitPreview(double rect_w, double rect_h, double design_w,
                      double design_h, double padding = 0.0);

// C1 canvas view transform: user zoom/pan over the fit.
// Screen = fit.ox + design * fit.scale * view.scale + view.t
// (t in canvas dp).  Zoom keeps the design point under the
// centroid fixed; scale clamps to [0.25, 8].
struct ViewTransform {
  double scale = 1.0;
  double tx = 0.0;
  double ty = 0.0;
};
PreviewFit ApplyView(const PreviewFit& fit,
                     const ViewTransform& view);
void ZoomView(ViewTransform* view, const PreviewFit& fit,
              double centroid_x, double centroid_y, double ratio);
void PanView(ViewTransform* view, double dx, double dy);
// Floating toolbar geometry (UI collapse round; C5追加
// 2026-12-28 user screenshots): orientation is vertical only
// near the left/right screen edges, horizontal everywhere
// else (dragging away from a side edge flips horizontal,
// top/bottom/middle are horizontal).  Icons shrank: 40dp
// cells (hit area stays >=40dp), 48dp thickness, 298dp
// length holding handle + 5 cells + page-flip.
inline constexpr double kToolbarCell = 40.0;
inline constexpr double kToolbarThickness = 48.0;
inline constexpr double kToolbarLength = 298.0;
// Centre within this distance of a left/right canvas edge
// keeps the pill vertical; beyond it, horizontal.  Wide
// enough that obstacle push-out from a parked edge slot
// (centre ~76) never flips orientation on settle.
inline constexpr double kToolbarEdgeThreshold = 88.0;
struct ToolbarLayout {
  bool vertical = true;
  double length = kToolbarLength;
  double thickness = kToolbarThickness;
  double x = 8.0;
  double y = 8.0;
};
// Fixed on-canvas control the toolbar must not cover (top
// handles / component dropdown / zoom chip / bottom handles /
// magnifier, in canvas coordinates).
struct ToolbarObstacle {
  double x = 0.0;
  double y = 0.0;
  double w = 0.0;
  double h = 0.0;
};
// As above, plus collision avoidance: if the clamped pill
// intersects an obstacle (4dp gap), it is pushed out to the
// nearest on-canvas position that clears every obstacle.
// Applies on every layout, so dragging into a fixed control
// and orientation flips both re-clamp clear of them.
ToolbarLayout LayoutToolbar(double center_x, double center_y,
                            double canvas_w, double canvas_h,
                            const std::vector<ToolbarObstacle>&
                                obstacles = {});
// Toolbar paging (2026-12-28): the fixed 298dp pill holds the
// drag handle + 5 tool cells (40dp + 4 spacing) + a page-flip
// cell; in-bar scrolling never scrolled on device (the swipe
// dragged the whole pill), so tools past the first page were
// unreachable (文字 was 7th).  Paging replaces scrolling:
// every tool is on exactly one page, flip cycles pages.
// ToolsPerPage derives from the (possibly shrunk) pill length.
int ToolbarToolsPerPage(double length);
int ToolbarPageCount(int tool_count, int per_page);
// Clamped page + [begin,end) slice for `page` of `tool_count`.
struct ToolbarPageSlice { int page = 0; int begin = 0; int end = 0; };
ToolbarPageSlice ToolbarPage(int tool_count, int per_page, int page);
// Grid snap to `step` design units (step<=0 = identity).
double SnapValue(double value, double step);
// Alignment-guide snap: nearest candidate within threshold.
double GuideSnap(double value,
                 const std::vector<double>& candidates,
                 double threshold, bool* snapped);
// Node size for a drawn component: declared positive dp wins;
// absent/-2 (wrap) resolves to the design size, never to a
// generic intrinsic.  (-1 fill is the caller's offered size.)
std::pair<double, double> ResolveNodeSize(double declared_w,
                                          double declared_h,
                                          const Scene& scene);

// --------------------------------- behavior composition (P2)
// The primitive table lives here (generic editor surface, not
// the host): the host only renders this declaration.  Params
// follow P2-CONTRACT schema drawlib/1.2.  type is one of
// number/integer/boolean/string/enum/layer/layers/rect/size/
// padding/strings/object; `values` lists enum choices; a Null
// default_value means "absent unless the author sets it".
struct BehaviorParamSpec {
  std::string name;
  std::string type;
  Json default_value;
  std::vector<std::string> values;
  bool required = false;
};
struct BehaviorPrimitiveSpec {
  std::string primitive;
  std::string label;       // 面板显示名
  std::string capability;  // 能力 id（"" = 无）
  bool needs_property = false;
  bool needs_event = false;
  bool wired = true;  // false = 已知但未接线（具名 blocking）
  // Declared preview interaction for the host panel:
  // "toggle-open" / "cycle-offset" / "cycle-text" / "" (none).
  // The host
  // renders this declaration; it does not hardcode primitives.
  std::string preview;
  std::vector<BehaviorParamSpec> params;
};
const std::vector<BehaviorPrimitiveSpec>& BehaviorPrimitives();
const BehaviorPrimitiveSpec* FindPrimitive(
    const std::string& primitive);

// One behaviors entry as stored; `entry` is the raw model
// object so unknown fields survive read/edit/save untouched.
struct BehaviorInfo {
  std::string id;  // entry id, else primitive
  std::string primitive;
  Json entry;
};
std::string BehaviorIdOf(const Json& entry);
std::vector<BehaviorInfo> BehaviorsOf(const Json& component);

// Layout cells (design units) for a layout behavior's items
// inside a container of the given size.  Items not found in
// the component are skipped.
std::map<std::string, Rect> LayoutRects(const Json& component,
                                        const Json& behavior,
                                        double container_w,
                                        double container_h);
// Inclusive [first,last] visible item index range for a
// virtual scroll behavior at `offset` (main-axis units,
// overscan = design-unit margin); {-1,-1} when the behavior
// carries no itemSize/itemCount.
std::pair<long long, long long> ScrollVisibleRange(
    const Json& behavior, double offset);
// Initial runtime state per behavior id (scroll offset 0,
// overlay closed, value = property default else params.min).
Json BehaviorInitialState(const Json& component);

// --------------------------------- root settings (P3)
// library.root declaration surface (insets / keyboardAvoidance
// / darkMode), rendered by the host from this table; the host
// hardcodes no root schema.  name is dotted for insets sides.
struct RootSettingSpec {
  std::string name;   // "insets.top" / "keyboardAvoidance" / ...
  std::string label;  // 面板显示名
  std::string type;   // "number" / "enum"
  Json default_value;
  std::vector<std::string> values;  // enum choices
};
const std::vector<RootSettingSpec>& RootSettings();
// Effective root object of a library (Null when absent);
// unknown stored fields are carried untouched.
Json RootOf(const Json& library);

// --------------------------------------- completeness (§8.6)
// Editor-side named report: code + component + location +
// severity ("error" blocks formal export, "warning" needs
// author confirmation).  Codes are the alignment table in
// P1-REPORT §3; checks the editor cannot judge are named in
// `not_checked` (tool-side / device-side), never silently
// counted as passed.
struct ValidationIssue {
  std::string code;
  std::string component;  // component id, "" = library level
  std::string location;   // layer/field locator
  std::string severity;   // "error" | "warning"
  std::string message;
};
struct ValidationReport {
  std::vector<ValidationIssue> issues;
  std::vector<std::string> not_checked;
  bool ok() const;  // no error-severity issue
  int errors() const;
  int warnings() const;
  bool HasCode(const std::string& code) const;
};
// Validate a whole library (library.json object + components
// by id).  `target_capabilities` empty = no target selected:
// item 11 is then reported in not_checked instead of judged.
ValidationReport ValidateLibrary(
    const Json& library,
    const std::map<std::string, Json>& components,
    const std::vector<std::string>& target_capabilities = {});


// --------------------------------------- brushes (BRUSH-MODEL)
// Brush strokes are path layers carrying a `brush` field
// {ref|definition, size, params, seed, samples}; definitions
// live in library.brushes.  The 13 builtin presets
// (drawn-component/brushes/presets.json, drawbrush/1) are
// embedded verbatim; using one copies its definition into
// library.brushes so the saved model is self-contained for
// the exporter.  Stamping follows BRUSH-MODEL §3 exactly
// (spacing step + end stamp, sqrt taper, speed/pressure
// width factors, LCG 4 draws per stamp, FNV-1a default seed,
// tip outlines arc-length resampled to 32 points).
struct BrushParamSpec {
  std::string name;
  std::string label;  // 面板显示名
  double def = 0.0;
  double lo = 0.0;
  double hi = 1.0;
  double step = 0.05;  // panel stepper increment
  bool integer = false;
};
const std::vector<BrushParamSpec>& BrushParams();
const BrushParamSpec* FindBrushParam(const std::string& name);
// Host pointer pressure -> brush sample pressure.  The
// platform reports normalized pressure (1 = typical full
// press, above 1 possible); 0 means no contact or the
// platform does not report it.  Unreported pressure falls
// back to a full press (1) so strokes keep their nominal
// width instead of collapsing; *fallback (when given) is
// set exactly in that case, so the caller can name it.
inline double ResolvePointerPressure(double raw,
                                     bool* fallback = nullptr) {
  if (!(raw > 0.0)) {
    if (fallback) *fallback = true;
    return 1.0;
  }
  if (fallback) *fallback = false;
  return raw > 1.0 ? 1.0 : raw;
}
// Embedded builtin-presets pack (drawbrush/1) and its 13
// definitions, in pack order.
Json BrushPresetPack();
std::vector<Json> BrushPresets();
// Named validation (BRUSH-MODEL §6 codes lead the error
// text, e.g. "bad-brush-tip: ...").  No silent clamping.
bool ValidateBrushParams(const Json& params, std::string* error);
bool ValidateBrushDefinition(const Json& def, std::string* error);
bool ValidateBrushPack(const Json& pack, std::string* error);
Json MakeBrushPack(const std::vector<Json>& brushes,
                   const std::string& pack_id,
                   const std::string& name);
// Merge a validated pack into library.brushes (in place).
// Id conflict is a named duplicate-brush refusal unless
// replace is true; on refusal the library is untouched.
bool MergeBrushPackInto(Json* library, const Json& pack,
                        bool replace, std::string* error,
                        int* added = nullptr);
// Hand-drawn tip outline -> unit-space closed tipPath shape:
// bbox centre becomes the origin, the longer bbox side
// becomes 1 unit (coords within -0.5..0.5), outline
// arc-length resampled to at most 48 anchors.
bool NormalizeBrushTip(const std::vector<Point>& points,
                       Json* tip_shape, std::string* error);

// ------------------------------------------------------------ editor
enum class Tool {
  Select,
  Freehand,
  Move,
  Eraser,
  Lasso,
  Fill,
  Text,
  Pen,
  NodeEdit,
  RoundRect,
  SlotHit,
  Seed,
  Eyedropper  // C4 取色吸管
};

// C4 colour math (editor core, host-testable).  ARGB is the
// signed-32-in-long-long convention used across the designer.
struct Hsv {
  double h = 0.0;  // 0..360
  double s = 0.0;  // 0..1
  double v = 0.0;  // 0..1
};
Hsv RgbToHsv(int r, int g, int b);
long long HsvToArgb(double h, double s, double v,
                    double alpha = 1.0);
std::string ArgbToHex(long long argb);  // "#RRGGBBAA"
// "#RGB"/"#RRGGBB"/"#RRGGBBAA" (ParseColor) plus bare
// "RRGGBB"/"RRGGBBAA" as typed in the HEX field.
bool ParseHexColor(const std::string& text, long long* argb);

struct LayerInfo {
  std::string id;
  std::string kind;  // path/text/...
  std::string label;
  // C3 layer panel fields (model name/locked/blend + the
  // existing opacity/visible).
  std::string name;  // display name, falls back to id
  bool visible = true;
  bool locked = false;
  double opacity = 1.0;
  std::string blend = "normal";
};

// C3 blend modes in panel order (model values).
const std::vector<std::string>& BlendModes();
// Stroke smoothing (C3追加): Chaikin corner-cutting passes +
// RDP, strength 0..1 (0 = legacy light simplify).  Returns
// anchors for Catmull-Rom handle fitting.
std::vector<Point> SmoothStrokePoints(std::vector<Point> pts,
                                      double strength);
// Symmetry mirror transforms of a point about axis (ax, ay):
// mode vertical/horizontal/both/radial (radial_count copies
// rotated about the axis point, original excluded).
std::vector<Point> MirrorPoint(Point p, const std::string& mode,
                               double ax, double ay,
                               int radial_count);

// Device-side default library location (host path口径: shared
// /sdcard/AsterIDE root).  Configurable per editor instance.
std::string DefaultLibraryDir();

// C5 undo history: one entry per edit step.  The snapshot is
// the component BEFORE the named operation ran, so undoing
// returns to it and redoing replays past it.  History is
// isolated per component (switching components stashes and
// restores each component's own stacks; it never mixes).
struct HistoryEntry {
  Json snapshot;
  std::string name;             // Chinese operation name
  long long timestamp_ms = 0;   // wall clock when the op ran
};
// One row of the history panel timeline (oldest first): the
// initial state, each operation's resulting state, then any
// redoable future states.  Exactly one row is_current.
struct HistoryStep {
  std::string name;
  long long timestamp_ms = 0;
  bool is_current = false;
};

// C5 reference image (描摹底图): editor-side tracing aid only.
// It lives in <library_dir>/reference.json keyed by component
// id, never in library.json / components/*.json, so exports
// built from the neutral model cannot contain it.  path is
// stored relative to the library dir when the file is inside
// it (or its parent project dir), absolute otherwise.
// offset/scale are design units: the image's top-left sits at
// (offset_x, offset_y) and it spans image_w*scale design
// units wide.  Locked (default) means canvas gestures never
// move it; tracing strokes land on layers above it.
struct ReferenceImage {
  bool present = false;
  std::string path;
  double opacity = 0.5;   // clamped 0..1
  bool locked = true;
  bool visible = true;
  double scale = 1.0;     // clamped 0.01..50, design units/px
  double offset_x = 0.0;  // clamped to +-10000 design units
  double offset_y = 0.0;
  int image_w = 0;        // pixels, parsed from PNG/JPEG header
  int image_h = 0;
};

struct DrawnEditor {
  std::string library_dir = DefaultLibraryDir();
  Json library;    // library.json object (Null when absent)
  Json component;  // current component object
  std::string component_id;
  std::string component_path;
  // Whole library in memory (P1): every listed component, so
  // switching, nested-instance preview and token edits follow
  // across components without re-reading disk.
  std::vector<std::string> component_ids;
  std::map<std::string, Json> components;
  bool loaded = false;
  bool dirty = false;
  bool library_dirty = false;  // token edits pending Save
  Tool tool = Tool::Select;
  std::string selected_layer;
  double progress = 1.0;
  bool dark = false;
  bool pressed = false;  // P0 shorthand for state=="pressed"
  // Preview selection (P1): full state set, variant axes and
  // preview size (0 = designSize).
  std::string state = "normal";
  std::vector<std::string> states;
  std::map<std::string, std::string> variants;
  double preview_w = 0.0;
  double preview_h = 0.0;
  std::string message;
  bool message_error = false;
  // P2 behavior composition panel state + preview runtime
  // state (fed into Options(); not saved to the model).
  std::string selected_behavior;
  bool use_progress_binding = false;  // preview bound progress
  std::map<std::string, Json> behavior_state;
  std::map<std::string, double> property_values;

  void SetMessage(std::string text, bool is_error = false);
  // Load a neutral library directory (library.json +
  // components/<id>.json); all components load, first opens.
  bool LoadLibrary(const std::string& dir, std::string* error);
  // Switch the open component (unsaved edits are stashed in
  // `components`, so master/token changes follow everywhere).
  bool OpenComponent(const std::string& id, std::string* error);
  // Component management (user 2026-12-27: dropdown only
  // had samples, no way to create).  Create opens a blank
  // canvas component; rename edits display name; duplicate
  // copies; delete refuses the last component by name and
  // switches to a neighbour.  Save writes every component
  // + library.json list so export includes new ones.
  bool CreateComponent(const std::string& name, double w,
                       double h, std::string* error);
  bool RenameComponent(const std::string& id,
                       const std::string& name,
                       std::string* error);
  bool DuplicateComponent(const std::string& id,
                          std::string* error);
  bool DeleteComponent(const std::string& id,
                       std::string* error);
  std::string ComponentName(const std::string& id) const;
  std::vector<std::string> pending_component_deletes;
  // Canonical save of the current component (atomic rename);
  // library.json is saved too when token edits dirtied it.
  bool Save(std::string* error);
  Scene CurrentScene() const;
  std::shared_ptr<const Scene> CurrentSceneCached(
      SceneCache* cache) const;
  // Design size of the open component (ParseScene fallback
  // 160x64) without building a Scene: pointer/pinch handlers
  // only need this, and CurrentScene deep-copies the library.
  std::pair<double, double> DesignSize() const;
  // Scene for any library component (token-follow checks).
  Scene SceneFor(const std::string& id) const;
  EvalOptions Options() const;
  // Edit a theme token ("light"/"dark"); every component
  // referencing it re-evaluates with the new colour.
  bool SetToken(const std::string& theme, const std::string& name,
                const std::string& hex, std::string* error);
  ValidationReport Validate(
      const std::vector<std::string>& target_capabilities = {})
      const;
  std::vector<LayerInfo> Layers() const;
  const Json* FindLayer(const std::string& id) const;
  Json* FindLayerMut(const std::string& id);
  std::string SelectedTextDefault() const;
  std::string KeyframesSummary() const;
  bool HitFollowsShape() const;

  // Tool operations (design units).  Each marks dirty on change.
  bool AddAnchor(double x, double y, std::string* error);
  // Freehand stroke (hand-drawn surface): Begin/Add sample the
  // finger path in design units; EndStroke smooths (moving
  // average) + simplifies (Ramer-Douglas-Peucker) into path
  // anchors of a new layer, then fits Catmull-Rom handles
  // (interior anchors smooth, open endpoints corner).
  // Closed判定: end within
  // max(12, 8% bbox diagonal) of start -> closed shape with
  // fill; otherwise open stroke layer (stroke only).  The
  // in-progress samples are exposed for live preview.
  std::vector<Point> stroke_points;
  Point stroke_raw_last{0, 0};
  bool stroke_has_raw = false;
  bool stroke_fill = true;  // closed stroke fill vs stroke-only
  // Brush mode (toolbar 画笔): Freehand strokes become brush
  // stroke layers instead of plain hand layers.  Default off,
  // so the plain freehand path is unchanged; the toolbar
  // 画笔 cell turns it on, 手绘 turns it off.
  bool brush_mode = false;
  // C3追加 stroke stabilizer strength 0..1, default on.
  double smoothing = 0.65;
  // C3 symmetry drawing: off/vertical/horizontal/both/radial.
  // Axis in design units; axis_set false = component centre.
  std::string symmetry = "off";
  double symmetry_ax = 0.0;
  double symmetry_ay = 0.0;
  bool symmetry_axis_set = false;
  int symmetry_radial = 6;
  std::string brush_id = "maobi";
  double brush_size = 24.0;
  // Per-stroke parameter overrides (brush.params of the next
  // stroke layer); empty = definition/default values.
  std::map<std::string, double> brush_params;
  // Global brush-pack directory (share/load), host口径.
  std::string brush_global_dir = "/sdcard/AsterIDE/brushes";
  // Raw timed samples of the in-progress stroke (speed /
  // pressure source for brush.samples).  The page passes
  // steady-clock milliseconds and the pointer event's
  // pressure resolved by ResolvePointerPressure (unreported
  // pressure falls back to 1); the plain Begin/AddStroke
  // forms synthesize 16ms steps at pressure 1.
  struct StrokeSample {
    Point point;
    double time_ms = 0.0;
    double pressure = 1.0;
  };
  std::vector<StrokeSample> stroke_samples;
  void BeginStroke(double x, double y);
  void AddStrokePoint(double x, double y);
  void BeginStrokeAt(double x, double y, double time_ms,
                     double pressure);
  void AddStrokePointAt(double x, double y, double time_ms,
                        double pressure);
  // Brush selection / parameter state.  SetBrushParam
  // validates against the parameter table (named refusal,
  // no clamping); BrushParamValue resolves override >
  // definition > default (-1 for an unknown name).
  std::vector<Json> AvailableBrushes() const;
  bool BrushDefinition(const std::string& id, Json* out) const;
  bool SelectBrush(const std::string& id, std::string* error);
  bool SetBrushSize(double size, std::string* error);
  bool SetBrushParam(const std::string& name, double value,
                     std::string* error);
  void ClearBrushParam(const std::string& name);
  double BrushParamValue(const std::string& name) const;
  // Copy the selected/preset definition into library.brushes
  // when absent (marks the library dirty for Save).
  bool EnsureBrushInLibrary(const std::string& id,
                            std::string* error);
  // Custom brush from a hand-drawn tip outline + parameter
  // overrides: stored in library.brushes under a fresh
  // custom-N id and selected; global=true also writes a
  // drawbrush/1 pack file into brush_global_dir.
  bool SaveCustomBrush(const std::string& name,
                       const std::vector<Point>& tip_points,
                       const std::map<std::string, double>& params,
                       bool global, std::string* error,
                       std::string* new_id = nullptr);
  // Brush packs: list *.drawbrush.json in the project dir,
  // project brushes/ and the global dir; load+merge one
  // (duplicate-brush refusal unless replace); export the
  // library's brushes (else the current brush) as a pack.
  std::vector<std::string> BrushPackFiles() const;
  bool LoadBrushPackFile(const std::string& path, bool replace,
                         std::string* error, int* added = nullptr);
  bool ExportBrushPackFile(const std::string& path,
                           std::string* error);
  bool EndStroke(std::string* error, std::string* new_layer = nullptr,
                 bool* closed = nullptr);
  void CancelStroke() {
    stroke_points.clear();
    stroke_samples.clear();
  }
  // Node editing on the selected path layer.
  int NearestAnchor(double x, double y, double max_dist) const;
  bool MoveAnchor(int index, double x, double y,
                  std::string* error);
  // Insert a node on the nearest segment (or at x,y when the
  // layer has <2 anchors); returns index via out param.
  bool InsertAnchor(double x, double y, std::string* error,
                    int* index = nullptr);
  bool DeleteAnchor(int index, std::string* error);
  // Anchor types (C2): shape.anchorTypes parallels anchors,
  // "corner" (default when absent) / "smooth" / "symmetric".
  // AnchorTypeOf returns "corner" for invalid index/absent.
  std::string AnchorTypeOf(int index) const;
  // smooth: handles collinear keeping each length, direction
  // from the longer side (both zero-length: default handles
  // along the neighbour direction, length neighbour-dist/3).
  // symmetric: handles mirrored equal-length (same direction /
  // generation rule).  corner: type only, handles untouched.
  bool SetAnchorType(int index, const std::string& type,
                     std::string* error);
  // which 0 = in-handle, 1 = out-handle.  Creates the handles
  // array when absent (missing entries filled with the anchor);
  // the opposite handle follows the anchor type constraint
  // (corner independent, smooth collinear keeping length,
  // symmetric mirrored).
  bool SetAnchorHandle(int index, int which, double x, double y,
                       std::string* error);
  bool NearestHandle(double x, double y, double max_dist,
                     int* index, int* which) const;
  // Pen tool: BeginPenAnchor adds an anchor (AddAnchor
  // semantics, new layer when needed) as a symmetric anchor
  // with handles on the anchor, one undo step for the whole
  // press+drag; DragPenHandle moves the out-handle to (x,y)
  // and mirrors the in-handle, without pushing undo.
  int BeginPenAnchor(double x, double y, std::string* error);
  bool DragPenHandle(int index, double x, double y,
                     std::string* error);
  // Boolean op ("union"/"intersect"/"difference"/"xor")
  // between the selected layer and other_id, both closed path
  // layers.  Result outer contours become new layers (selected
  // layer's fill/stroke/opacity, ids uniquified from "bool"),
  // holes are bridged into their outer contour's anchor
  // sequence (even-odd fill).  Result anchors are all corner
  // with no handles.  On failure the component is untouched.
  bool BooleanLayers(const std::string& op,
                     const std::string& other_id,
                     std::string* error);
  // Fill/stroke toggle on selected path layer: fill<->stroke
  // only (stroke kept; fill removed/restored as primary).
  bool ToggleFillStroke(std::string* error);
  bool SelectedIsFilled() const;
  // Undo history (C5): named, timestamped snapshot stacks,
  // capped at kHistoryLimit steps (oldest dropped).  Every
  // mutating op PushUndo(name) exactly once before editing;
  // drags coalesce to the first snapshot (callers pop the
  // extra snapshots a drag's later moves push).  Editing
  // after jumping back truncates the redo branch and names
  // it in history_notice (已截断后续N步).
  static constexpr std::size_t kHistoryLimit = 64;
  std::vector<HistoryEntry> undo_stack;
  std::vector<HistoryEntry> redo_stack;
  std::string history_notice;
  int history_truncated = 0;
  // Test hook: >=0 fixes the clock PushUndo stamps with.
  long long history_clock_override_ms = -1;
  void PushUndo(const std::string& name = "编辑");
  bool UndoEdit(std::string* error);
  bool RedoEdit(std::string* error);
  // Timeline rows for the history panel (see HistoryStep).
  std::vector<HistoryStep> HistorySteps() const;
  // Jump to timeline row `index` (0 = oldest).  Undo/redo
  // semantics stay exact: rows after the landing row remain
  // redoable until a new edit truncates them.
  bool JumpToHistory(int index, std::string* error);
  // Per-component history stash (isolation口径, see above).
  struct ComponentHistory {
    std::vector<HistoryEntry> undo;
    std::vector<HistoryEntry> redo;
  };
  std::map<std::string, ComponentHistory> histories;

  // Reference image (C5), per component, editor-side only.
  std::map<std::string, ReferenceImage> references;
  ReferenceImage Reference() const;
  // Absolute path the current reference resolves to ("" when
  // none).  Relative stored paths resolve against library_dir.
  std::string ReferenceAbsPath() const;
  // Import: validates extension + PNG/JPEG magic + header
  // dimensions with named errors (reference-not-found /
  // reference-unsupported-format / reference-bad-image),
  // fits the image into the design box, locks it, persists
  // reference.json.  The model is not dirtied.
  bool SetReference(const std::string& path, std::string* error);
  void ClearReference();
  // Image files offered for in-project picking: library dir
  // and its parent (project dir), non-recursive, sorted.
  std::vector<std::string> ReferenceCandidates() const;
  // Clamped setters (opacity 0..1, scale 0.01..50 about the
  // image centre, offset +-10000); each persists.  No-ops
  // when no reference is present.
  void SetReferenceOpacity(double opacity);
  void SetReferenceLocked(bool locked);
  void SetReferenceVisible(bool visible);
  void SetReferenceScale(double scale);
  void MoveReferenceBy(double dx, double dy);
  void SetReferenceOffset(double x, double y);
  // Fit into the design box / centre keeping scale.
  void FitReference();
  void CenterReference();
  // Design-unit rect the reference occupies (zero when none).
  Rect ReferenceRect() const;
  bool PersistReference(std::string* error);
  // Selection / layer operations (UI restructure): shape hits
  // win over rect layers, topmost (last) first.  Every mutating
  // op PushUndo()s exactly once.  Transforms rewrite anchors,
  // handles and rects in place (model fields unchanged);
  // rect layers under rotation take the rotated corners' bbox.
  std::vector<std::string> selected_layers;  // lasso result
  std::string clipboard_layer;  // canonical JSON of copied layer
  bool LayerBounds(const std::string& id, Rect* out) const;
  std::string SelectLayerAt(double x, double y);
  bool MoveLayer(const std::string& id, double dx, double dy,
                 std::string* error);
  bool TransformLayer(const std::string& id, double cx, double cy,
                      double scale_x, double scale_y,
                      double rotate_deg, std::string* error);
  bool FlipLayer(const std::string& id, bool flip_x,
                 std::string* error);
  bool DeleteLayer(const std::string& id, std::string* error);
  bool DuplicateLayer(const std::string& id, std::string* error,
                      std::string* new_id = nullptr);
  bool CopyLayer(const std::string& id, std::string* error);
  bool PasteLayer(std::string* error,
                  std::string* new_id = nullptr);
  // Eraser: near an anchor of the selected path layer deletes
  // that anchor, else deletes the layer hit at the point.
  bool EraserAt(double x, double y, std::string* error);
  // Lasso: layers whose bounds centre lies in the polygon;
  // selected_layer becomes the topmost hit.  Returns hit ids.
  std::vector<std::string> LassoSelect(
      const std::vector<Point>& polygon);
  // Fill tool: select the layer at the point and toggle its
  // fill/stroke (one undo step via ToggleFillStroke).
  bool FillAt(double x, double y, std::string* error);
  // C3 layer panel ops.  Locked layers refuse edit ops
  // (move/transform/flip/delete/duplicate-source is allowed
  // copy? no: duplicate of locked is allowed, result unlocked
  // only when explicitly unlocked -- copy keeps locked flag
  // off so it can be edited).  Panel ops themselves (rename/
  // opacity/blend/visible/order) work on locked layers;
  // unlocking is the way back to editing.
  bool LayerLocked(const std::string& id) const;
  bool SetLayerVisible(const std::string& id, bool visible,
                       std::string* error);
  bool SetLayerLocked(const std::string& id, bool locked,
                      std::string* error);
  bool SetLayerOpacity(const std::string& id, double opacity,
                       std::string* error);
  bool SetLayerBlend(const std::string& id,
                     const std::string& blend,
                     std::string* error);
  bool SetLayerName(const std::string& id,
                    const std::string& name,
                    std::string* error);
  // Move in draw order by delta (+1 = one step toward top).
  bool MoveLayerOrder(const std::string& id, int delta,
                      std::string* error);
  bool AddRoundRect(double cx, double cy, std::string* error);
  // New text layer centred at (cx,cy) in design units;
  // works on an empty component (user 2026-12-27: after
  // deleting sample+text layers the text tool had no way
  // to create/input).  Selected on return.
  bool AddTextLayer(double cx, double cy, std::string* error);
  // C4 style editing.  target is "fill" or "stroke" (a brush
  // layer's fill is its ink).  Every mutating op PushUndo()s
  // once and validates with named errors (bad-stroke-dash
  // etc., matching drawlib).  Setting a solid/token paint on
  // stroke preserves width + dash/cap/join/align.
  Json LayerPaint(const std::string& id,
                  const std::string& target) const;
  bool SetLayerPaintColor(const std::string& id,
                          const std::string& target,
                          long long argb, std::string* error);
  bool SetLayerPaintToken(const std::string& id,
                          const std::string& target,
                          const std::string& token,
                          std::string* error);
  bool ClearLayerPaint(const std::string& id,
                       const std::string& target,
                       std::string* error);
  bool SetStrokeWidth(const std::string& id, double width,
                      std::string* error);
  // dash_on<=0 clears the dash (solid); cap/join/align are
  // model values, defaults butt/miter/center are stored
  // explicitly only when non-default.
  bool SetStrokeStyle(const std::string& id, double dash_on,
                      double dash_off, double dash_offset,
                      const std::string& cap,
                      const std::string& join,
                      const std::string& align,
                      std::string* error);
  // Gradient editing: EnsureGradient converts the current
  // paint (solid/token/backdrop -> two stops of its colour,
  // other gradient kind keeps stops) or creates one.
  bool EnsureGradient(const std::string& id,
                      const std::string& target, bool radial,
                      std::string* error);
  bool AddGradientStop(const std::string& id,
                       const std::string& target, double at,
                       long long argb, std::string* error,
                       int* index = nullptr);
  bool MoveGradientStop(const std::string& id,
                        const std::string& target, int index,
                        double at, std::string* error);
  bool SetGradientStopColor(const std::string& id,
                            const std::string& target,
                            int index, long long argb,
                            std::string* error);
  bool SetGradientStopToken(const std::string& id,
                            const std::string& target,
                            int index, const std::string& token,
                            std::string* error);
  bool RemoveGradientStop(const std::string& id,
                          const std::string& target, int index,
                          std::string* error);
  bool SetGradientAngle(const std::string& id,
                        const std::string& target, double angle,
                        std::string* error);
  bool SetGradientRadial(const std::string& id,
                         const std::string& target,
                         double center_x, double center_y,
                         double radius, std::string* error);
  // Project palette + recent colours (library.palette /
  // library.recentColors, saved with the library).
  std::vector<long long> PaletteColors() const;
  std::vector<long long> RecentColors() const;
  bool AddPaletteColor(long long argb, std::string* error);
  bool RemovePaletteColor(int index, std::string* error);
  void RecordRecentColor(long long argb);
  // Token table of the current theme (sorted names + colour).
  std::vector<std::string> TokenNames() const;
  long long TokenColor(const std::string& name) const;
  // Current ink for new freehand/brush/round-rect layers;
  // unset keeps the token defaults (primary/outline).
  long long ink_argb = -16777216;
  bool ink_set = false;
  void SetInkColor(long long argb);
  // Eyedropper: composite the evaluated scene at a design
  // point (src-over in draw order; gradient/stroke/dash
  // aware).  False when nothing opaque is there.
  bool SampleColorAt(double x, double y, long long* argb) const;
  // Sample and apply to fill/stroke of the selected layer,
  // or to the ink when target == "ink".
  bool ApplySampledColor(double x, double y,
                         const std::string& target,
                         std::string* error);
  bool SetSelectedTextDefault(const std::string& text,
                              std::string* error);
  bool ToggleHitFollow(std::string* error);
  bool SetSeed(double x, double y, std::string* error);
  void SetProgressStep(int step);  // 0..4 -> 0/25/50/75/100%

  // Behavior composition (P2): read/add/remove/edit-params on
  // the current component's behaviors, saved back into the
  // neutral model by Save().  Add fills schema defaults and,
  // for property/event-needing primitives, the first declared
  // property/event (absent stays absent for validation to
  // name).  SetBehaviorParam rejects params outside the
  // primitive schema and ill-typed values; a Null value
  // removes the param.  Unknown stored fields are preserved.
  std::vector<BehaviorInfo> Behaviors() const;
  bool AddBehavior(const std::string& primitive,
                   std::string* error,
                   std::string* new_id = nullptr);
  bool RemoveBehavior(const std::string& id, std::string* error);
  bool SetBehaviorParam(const std::string& id,
                        const std::string& name, Json value,
                        std::string* error);
  // Top-level entry field "property" / "event"; empty removes.
  bool SetBehaviorField(const std::string& id,
                        const std::string& field,
                        const std::string& value,
                        std::string* error);
  // stateMachine list editing (DC-8 list form).  StateMachine
  // returns Null when absent; SetStateMachine(Null) removes.
  Json StateMachine() const;
  bool SetStateMachine(Json machine, std::string* error);
  bool SetStateMachineInitial(const std::string& state,
                              std::string* error);
  bool AddTransition(const std::string& from,
                     const std::string& to,
                     const std::string& trigger,
                     const std::string& animation,
                     std::string* error);
  bool RemoveTransition(std::size_t index, std::string* error);
  // Root settings (P3): read/edit library.root through the
  // RootSettings() declaration; unknown root fields survive,
  // edits mark the library dirty for Save().  RootSettingValue
  // returns the stored value or the declared default.
  Json RootSettingValue(const std::string& name) const;
  bool SetRootSetting(const std::string& name, Json value,
                      std::string* error);
  // Preview runtime state helpers (not saved).
  void SetBehaviorStateValue(const std::string& id,
                             const std::string& key, Json value);
  bool BehaviorStateBool(const std::string& id,
                         const std::string& key,
                         bool fallback = false) const;
};

}  // namespace tiehuxer::designer::drawn
