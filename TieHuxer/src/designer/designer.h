// TieHuxer P4a layout-designer core (pure C++, no UI, no HuxerUI).
//
// Design: research/P4-DESIGN.md §2 + research/P4-DESIGNER-RESEARCH.md.
// The .t source is the only persistence; the designer model is a
// projection of the `@组件配置` declaration region inside the window
// class.  Write-back replaces only that region: bytes outside it are
// never touched, unmodified nodes reuse their original source span
// verbatim, and an emit -> reparse round-trip must reproduce the
// model before the host may save (EmitVerified).
//
// Property/event schema is scanned from the basic-library sources
// (tools/gen-designer-schema.py -> designer_schema.inc.h): 202
// writable property names, 79 virtual events, 29 layout properties
// at generation time.  Phase-1 component set (P4-6, ~20): 5 layouts
// + 15 controls, curated in DesignerComponents(); every other known
// class still parses and measures as a placeholder.
#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace tiehuxer::designer {

// ---------------------------------------------------------------- values

enum class ValueKind {
  Integer,   // -1 / 42 (width/height -1 = fill, -2 = wrap, S4-DES-3)
  Decimal,   // 1.5
  Boolean,   // 真 / 假
  Text,      // [[...]] or "..." (decoded)
  EnumRef,   // 类名.成员 (text = "类名.成员")
  Ident,     // bare identifier (variable / constant reference)
  Raw,       // anything else: kept verbatim, read-only in the panel
};

struct Value {
  ValueKind kind = ValueKind::Raw;
  long long integer = 0;
  double decimal = 0.0;
  bool boolean = false;
  std::string text;  // Text: decoded; EnumRef/Ident/Raw: source form

  static Value Int(long long v);
  static Value Dec(double v);
  static Value Bool(bool v);
  static Value TextOf(std::string v);
  static Value EnumOf(std::string v);
  static Value IdentOf(std::string v);
  static Value RawOf(std::string v);

  bool operator==(const Value& other) const;
  // Canonical .t literal.  Text uses [[...]] (user rule: no \"
  // escapes) unless the content itself contains ]].
  std::string Emit() const;
  // Numeric view for measure: Integer/Decimal, or Text of the form
  // "100" / "100dp" / "100sp" / "100px" (basic-library 宽度/高度 are
  // 对象 and accept those).  Percent text returns nullopt here;
  // measure handles it against the parent extent.
  std::optional<double> AsDp() const;
  std::optional<double> AsPercent() const;  // "50%" -> 0.5
};

// Color properties are 整数 ARGB in the basic library (checked:
// 字体颜色/背景颜色/提示文本颜色/分割线颜色/边框颜色/卡片背景颜色/
// 进度条颜色 all 属性写 (颜色: 整数), P4-12).  The designer emits the
// signed decimal literal; hex is a panel-side representation only.
std::string ArgbToHex(long long argb);            // "#AARRGGBB"
std::optional<long long> HexToArgb(const std::string& hex);

// ---------------------------------------------------------------- schema

enum class EditorKind {
  Integer, Decimal, Boolean, Text, Color, Enum, Resource, Raw,
};

struct PropSchema {
  std::string name;
  std::string type;        // declared type
  std::string owner;       // declaring class
  EditorKind editor = EditorKind::Raw;
  std::string group;
  bool parent_channel = false;  // basic: $属性; metadata: 通道=父
  std::vector<std::string> enum_options;  // values when Enum
  std::vector<std::string> enum_labels;   // parallel labels (metadata)
  std::optional<Value> default_value;     // metadata 默认值
  bool special = false;  // 配置表特殊键 (标识), written in the table
};

struct EventSchema {
  std::string name;
  std::string owner;
  std::string params;      // "名: 类型, ..." as declared (may be empty)
  std::string return_type; // empty = no return value
};

struct ComponentInfo {
  std::string kind;        // class name
  std::string category;    // palette group
  bool is_layout = false;  // container
  bool phase1 = false;     // offered in the palette (draggable)
  bool known = false;
  std::string registry;    // "" = builtin basic library, else lib name
  std::string display_name;
};

struct SchemaStats {
  std::size_t classes = 0;
  std::size_t prop_declarations = 0;
  std::size_t prop_names = 0;        // unique writable property names
  std::size_t layout_prop_names = 0; // unique @布局属性 names
  std::size_t event_declarations = 0;
  std::size_t event_names = 0;       // unique virtual event names
};
SchemaStats DesignerSchemaStats();

// Phase-1 palette: 5 layouts + 15 controls (P4-6).  Order is the
// palette order; grouping follows research §6.1.
const std::vector<ComponentInfo>& DesignerComponents();

// ---- generic metadata registries (user 2026-12-24) ----
// Any rope package carrying a 组件元数据.json (schema版本 1:
// 组件注册表 entries with 种/分组/容器/可拖放/属性schema/事件集,
// 配置表特殊键) is discovered by the host and loaded here; the
// designer then offers its components with zero host-side
// component tables.  HUI is one instance; a new UI library only
// ships the metadata file.  The builtin basic library is the
// schema-generated registry (registry id "").
// Slim metadata (2026-12-26): envelope 公共属性schema {前段,后段}
// + entry 公共属性段/差异属性schema merge back to the full prop
// list (宽度/高度 defaults from entry 默认属性); preview layers
// may carry 顶点引用 [op, offset, count] (+顶点变换 inverse
// layout affine) instead of points, rebuilt from the sibling
// 源代码/组件.t 填顶点N tables passed as component_source;
// envelope 绘制库 tokens/textStyles/motions/preview/icons are
// injected into scenes lacking them.  Old metadata (inline
// points, full 属性schema, scene-level library data) loads
// unchanged.  A 顶点引用 without a usable component_source is
// a named load failure, never a silently empty preview.
bool LoadComponentMetadata(const std::string& lib_id,
                           const std::string& json_text,
                           std::string* error = nullptr,
                           const std::string& component_source = "");
void ClearComponentMetadata(const std::string& lib_id = "");
std::vector<std::string> LoadedMetadataLibs();

std::vector<ComponentInfo> MetadataComponents(
    const std::vector<std::string>& lib_ids);
// Preview rendering declaration (user 2026-12-24: the designer
// preview must render the real effect for every UI library).
// A metadata library declares envelope 预览令牌 (colours as ARGB
// numbers or "#RRGGBB") and per-component 预览形态 ("文本"/"按钮"/
// "输入"/"开关"/"复选"/"导航"/"卡片"/"列表", or an object
// {形态, 圆角}); undeclared components fall back to their 分组
// shape and host default tokens.  The builtin basic library
// returns its own tokens/shape mapping through the same API.
struct PreviewTokens {
  std::optional<long long> primary;
  std::optional<long long> on_primary;
  std::optional<long long> background;
  std::optional<long long> surface;
  std::optional<long long> text;
  std::optional<long long> secondary;
  std::optional<long long> outline;
  double corner = -1;  // dp, -1 = shape default
};
struct PreviewSpec {
  std::string shape;  // declared or group-derived, "" = generic
  PreviewTokens tokens;
  // Actual-scene preview (drawn-component P0, DESIGN §8.4): when
  // the metadata entry carries preview scene data （预览场景 /
  // 预览场景 / previewScene / scene; B adapter emits 绘制预览
  // drawlib-preview/1): a neutral-model component
  // object, optionally enveloped with tokens/textStyles), the
  // designer renders the evaluated scene itself instead of the
  // enumerated shape approximation.  scene_json is that value
  // reserialized; empty = no scene declared.
  std::string scene_json;
};
PreviewSpec PreviewForKind(const std::string& kind);

// ---- unified registry: plugin component sources (2026-12-27) ----
// One registry, three source kinds, zero host-side lib/plugin
// names: the builtin basic library (registry ""), rope packages
// carrying 组件元数据.json (registry = rope name; drawn-exported
// ropes are the same source kind, their 预览场景 is the actual-
// effect preview), and component-tier plugins declaring
// designer.component (registry = "plugin:<plugin_id>").  Kind
// names are one global namespace across all sources.  A rope
// source colliding with an existing kind fails its whole load by
// name (existing rule); a plugin source colliding excludes only
// that component and names it in `conflicts`, so a third-party
// plugin can never break designer open.  Plugin components are an
// overlay, not a UI-library mode: they join the palette in both
// basic and metadata documents and never switch the emission
// form (basic marker-first declaration, like a hand-written
// class in the project).  The host reloads the enabled plugin
// set on every designer open after ClearPluginComponentSources,
// so disable/uninstall removes them from the next open.
struct ComponentSourceDecl {
  std::string kind;          // component class name (global namespace)
  std::string title;         // palette display name ("" = kind)
  std::string category;      // palette group ("" = 其他)
  bool container = false;    // may hold children
  bool draggable = true;     // offered in the palette
  std::string layout_mode;   // container: 纵向/横向/堆叠/滚动/流式/分栏
  std::string preview_shape; // 文本/按钮/输入/开关/复选/导航/卡片/列表/评分
  double preview_corner = -1;
  PreviewTokens preview_tokens;
  std::vector<PropSchema> props;
  std::vector<EventSchema> events;
};
std::string PluginComponentSourceId(const std::string& plugin_id);
bool IsPluginComponentSource(const std::string& registry_id);
// Loads (replacing) one plugin's declared components.  Returns the
// source id; colliding components are excluded and named in
// `conflicts` (basic-library / rope / other-plugin / in-plugin
// duplicate), the rest load.
std::string LoadPluginComponents(
    const std::string& plugin_id,
    const std::vector<ComponentSourceDecl>& decls,
    std::vector<std::string>* conflicts = nullptr);
void ClearPluginComponentSources();
bool IsPluginKind(const std::string& kind);
bool IsMetadataKind(const std::string& kind);
std::string RegistryOfKind(const std::string& kind);  // "" basic/unknown
ComponentInfo LookupComponent(const std::string& kind);
bool IsKnownKind(const std::string& kind);
bool IsLayoutKind(const std::string& kind);
// True when `kind` is `base` or inherits it through the scanned chain.
bool KindInherits(const std::string& kind, const std::string& base);

// Writable properties of a kind, base chain merged (derived wins),
// common properties first, then by group.  Empty for unknown kinds.
std::vector<PropSchema> PropsFor(const std::string& kind);
// $父布局属性 available to children of `parent_kind` (its chain's
// @布局属性 methods).  Empty for unknown / non-layout parents.
std::vector<PropSchema> ParentPropsFor(const std::string& parent_kind);
// Virtual events of a kind, base chain merged.
std::vector<EventSchema> EventsFor(const std::string& kind);
std::optional<PropSchema> FindProp(const std::string& kind,
                                   const std::string& name,
                                   bool parent_channel,
                                   const std::string& parent_kind);
std::optional<EventSchema> FindEvent(const std::string& kind,
                                     const std::string& name);

// ----------------------------------------------------------------- model

struct PropEntry {
  std::string name;
  Value value;
  bool parent_channel = false;  // basic written as $name
  bool unknown = false;  // not in schema: preserved verbatim, read-only
  bool special = false;  // 配置表特殊键 entry (标识)
};

struct Node {
  std::string id;        // variable name (identity)
  std::string kind;      // class name
  std::string parent_id; // empty = root layout
  std::vector<PropEntry> props;  // declaration order, both channels

  // Source fidelity: original declaration span text and the gap text
  // preceding it inside the region.  Unmodified nodes re-emit these
  // byte for byte.  Empty original_text = newly added node.
  std::string original_text;
  std::string prefix_gap;
  bool dirty = false;       // model differs from original_text
  bool parse_error = false; // declaration not understood: read-only
  // Manually created leaf component (field/local variable of a
  // known non-layout kind, created in code rather than declared
  // with @组件配置): projected read-only into the tree/preview
  // (leaf 懒创建 residual).  Never emitted into the declaration
  // region and refused by every model operation; the code that
  // creates it stays the only truth.
  bool manual = false;

  const PropEntry* Find(const std::string& name,
                        bool parent_channel = false) const;
  std::optional<Value> Get(const std::string& name,
                           bool parent_channel = false) const;
};

struct Diagnostic {
  std::string node_id;  // empty = document level
  std::string message;
  bool error = true;    // false = warning
};

// Subtree snapshot for 复制/粘贴 (P4b left-drawer operations).
// Nodes are stored parent-first with source spans stripped; paste
// regenerates unique variable names and remaps parent references.
struct Clipboard {
  std::vector<Node> nodes;  // first entry is the copied root
  bool empty() const { return nodes.empty(); }
};

class Document {
 public:
  // Parse the @组件配置 declaration region of the window class in
  // `source`.  Never fails outright: problems land in diagnostics()
  // and unparseable declarations become read-only placeholder nodes
  // (failure localisation, research §4.1 M8).  `ok()` is false only
  // when no class could be located at all.
  // active_registries: metadata lib ids enabled for this
  // document (discovered from enabled rope packages carrying
  // 组件元数据.json).  Non-empty = metadata mode: palette/props
  // come from those registries and basic-library kinds are
  // refused (防混加); empty = builtin basic library.  A document
  // whose nodes already use metadata kinds adopts their
  // registries even when none were passed.
  // plugin_registries: enabled component-plugin source ids
  // ("plugin:<id>"), an overlay addable in either mode; they do
  // not count toward metadata mode or the emission form.
  static Document Parse(
      const std::string& source,
      const std::vector<std::string>& active_registries = {},
      const std::vector<std::string>& plugin_registries = {});
  const std::vector<std::string>& active_registries() const {
    return active_registries_;
  }
  const std::vector<std::string>& plugin_registries() const {
    return plugin_registries_;
  }
  bool metadata_mode() const { return !active_registries_.empty(); }
  // Unified palette: the document's UI-library components (basic
  // or metadata registries) plus enabled plugin components,
  // grouped by category in first-seen order.
  std::vector<ComponentInfo> Palette() const;

  bool ok() const { return ok_; }
  const std::string& source() const { return source_; }
  const std::string& class_name() const { return class_name_; }
  const std::vector<Node>& nodes() const { return nodes_; }
  const std::vector<Diagnostic>& diagnostics() const { return diagnostics_; }
  const Node* FindNode(const std::string& id) const;
  std::vector<const Node*> ChildrenOf(const std::string& parent_id) const;
  const Node* Root() const;
  bool dirty() const;

  // --- model operations (each pushes one undo step) ---
  // Adds a node; returns its generated unique variable name, or ""
  // with `error` set.  parent_id "" creates the root (only when no
  // root exists yet).
  std::string AddNode(const std::string& kind, const std::string& parent_id,
                      std::string* error = nullptr);
  bool RemoveNode(const std::string& id, std::string* error = nullptr);
  // Reparent/reorder.  index is the position among the new parent's
  // children (-1 = append).  Declaration order follows tree order.
  bool MoveNode(const std::string& id, const std::string& new_parent_id,
                int index = -1, std::string* error = nullptr);
  // Renames the variable and every parent reference inside the
  // region.  References outside the region (event headers, code)
  // are NOT rewritten here; CountOutsideReferences lets the host
  // warn / drive the existing rename facility (research §5.1).
  bool RenameNode(const std::string& id, const std::string& new_id,
                  std::string* error = nullptr);
  std::size_t CountOutsideReferences(const std::string& id) const;
  // Set/remove a property (P4-8: deletion allowed, unlike the
  // original).  Unknown (schema-less) properties are read-only and
  // refuse both.  Setting a property the schema does not know is
  // refused so the panel cannot invent attributes.
  bool SetProp(const std::string& id, const std::string& name,
               const Value& value, bool parent_channel = false,
               std::string* error = nullptr);
  bool RemoveProp(const std::string& id, const std::string& name,
                  bool parent_channel = false,
                  std::string* error = nullptr);
  // Batch property write/removal as ONE undo step (canvas drag
  // resize/move writes 宽度+高度+坐标 together; one gesture must
  // undo as one).  Validates every write against the schema and
  // every removal against the unknown-prop rule before touching
  // the model, so a refused batch leaves the document unchanged.
  // Empty batch is a no-op success without an undo step.
  struct PropWrite {
    std::string name;
    bool parent_channel = false;
    Value value;
  };
  struct PropRemoval {
    std::string name;
    bool parent_channel = false;
  };
  bool ApplyPropWrites(const std::string& id,
                       const std::vector<PropWrite>& writes,
                       const std::vector<PropRemoval>& removals,
                       std::string* error = nullptr);
  // 复制/粘贴/复制一份 (P4b): copy snapshots a subtree; paste
  // inserts it under parent_id ("" = as root, only when no root
  // exists) at sibling position index (-1 = append) with fresh
  // unique names, one undo step, same constraint checks as
  // AddNode.  Returns the pasted root's new name or "" + error.
  Clipboard CopySubtree(const std::string& id) const;
  std::string PasteClipboard(const Clipboard& clip,
                             const std::string& parent_id, int index = -1,
                             std::string* error = nullptr);
  std::string DuplicateNode(const std::string& id,
                            std::string* error = nullptr);

  // --- undo/redo (model snapshots, capped) ---
  bool CanUndo() const { return !undo_.empty(); }
  bool CanRedo() const { return !redo_.empty(); }
  bool Undo();
  bool Redo();

  // --- emission ---
  // Full file text with only the declaration region replaced.
  std::string Emit() const;
  // Emit + reparse + model equality.  Returns the file text only
  // when the round-trip reproduces this model exactly; otherwise
  // nullopt and `error` explains the first mismatch.  The host
  // must save through this, never through Emit() alone.
  std::optional<std::string> EmitVerified(std::string* error = nullptr) const;
  // External-change conflict check (research §5.3): true when the
  // file on disk no longer matches the text this document parsed.
  bool HasExternalChange(const std::string& current_file_text) const;
  std::uint64_t source_fingerprint() const { return fingerprint_; }

  // Constraint rules from the original's first-run notice plus
  // structural sanity (research §2.3): 滚动/横向滚动 single child,
  // 自适应布局 children are not layouts, 侧滑布局 root only,
  // 分页布局 child order note, one root, parents exist, no cycles.
  std::vector<Diagnostic> Validate() const;

 private:
  struct Snapshot {
    std::vector<Node> nodes;
  };
  void PushUndo();
  // "" when `kind` may be added to this document (basic /
  // active metadata library / enabled plugin overlay), else the
  // named refusal.  Shared by AddNode and PasteClipboard.
  std::string KindGateError(const std::string& kind) const;
  Node* FindNodeMut(const std::string& id);
  void ReorderByTree();
  std::string EmitRegion() const;
  std::string EmitNode(const Node& node) const;

  bool ok_ = false;
  std::string source_;
  std::string class_name_;
  std::vector<Node> nodes_;
  std::vector<Diagnostic> diagnostics_;
  // Byte range of the declaration region in source_; when there are
  // no declarations yet, region_begin_ == region_end_ == insertion
  // point (just after the class header line).
  std::size_t region_begin_ = 0;
  std::size_t region_end_ = 0;
  std::uint64_t fingerprint_ = 0;
  std::vector<std::string> active_registries_;
  std::vector<std::string> plugin_registries_;
  std::vector<Snapshot> undo_;
  std::vector<Snapshot> redo_;
};

// Model equality used by the round-trip check (order, identity,
// kind, parent, every property value; source spans ignored).
bool ModelsEqual(const Document& a, const Document& b,
                 std::string* first_mismatch = nullptr);

// ------------------------------------------------------------ event stub

struct EventStubResult {
  bool ok = false;
  bool already_exists = false;
  std::string error;
  // When ok && !already_exists: insert stub_text at insert_pos in
  // the text that was passed in.  When already_exists: insert_pos
  // is the existing event header position (jump target).
  std::size_t insert_pos = 0;
  std::string stub_text;
};

// Shared by the designer ("add event" on the selected node) and the
// editor's 添加事件/方法 menu (research §5.5): same generator, the
// menu path just picks variable + kind first.  The stub is inserted
// at the end of the window class body; event bodies are never
// modified by the designer.  Signature (params/return) comes from
// the scanned 定义事件 declaration.
EventStubResult MakeEventStub(const std::string& source,
                              const std::string& class_name,
                              const std::string& var_name,
                              const std::string& kind,
                              const std::string& event_name);

// Rename support (research §5.1): rewrites `事件 old_var:` headers
// to the new variable name in already-emitted source text.  Only
// event headers are touched -- code references stay the host's
// rename facility / a named warning (CountOutsideReferences).
// Returns the rewritten text and how many headers changed.
std::pair<std::string, int> RewriteEventHeaders(
    const std::string& source, const std::string& old_var,
    const std::string& new_var);

// --------------------------------------------------------------- measure
//
// Android layout semantics for the A1 preview (research §4.2):
// width/height -1 = fill parent, -2 = wrap content, positive = dp;
// linear (orientation/weight/gravity), relative (rules), adaptive
// （横坐标/纵坐标 + ratios), scroll (single child, unbounded axis),
// everything else stacks children frame-style at the origin.
// Intrinsic sizes are approximations (text estimated from 内容） --
// preview only, the real run is the acceptance (P4b shows this).

struct Rect {
  double x = 0, y = 0, w = 0, h = 0;
};

struct MeasuredNode {
  std::string id;
  Rect rect;           // absolute, dp, root at (0,0)
  bool placeholder = false;  // unknown / phase-2 kind
};

struct MeasureResult {
  std::vector<MeasuredNode> nodes;  // declaration order
  std::vector<Diagnostic> diagnostics;
  const MeasuredNode* Find(const std::string& id) const;
};

// Measure the tree into a viewport of the given dp size.  The root
// fills the viewport unless it declares explicit 宽度/高度.
MeasureResult Measure(const Document& doc, double viewport_w,
                      double viewport_h);

}  // namespace tiehuxer::designer
