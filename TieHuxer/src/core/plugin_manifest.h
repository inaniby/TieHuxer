#pragma once

// Plugin manifest schema + contract fingerprint (THP-P0).
//
// Manifest format follows the real .rmx artifacts, not the design
// draft's invented plugin.json (user instruction 2026-12-17, verified
// against aster-0.1..0.13.rmx, the host APK's bundled Javac8.rmx /
// TiecodePasteJava.rmx, and tiecode-plugin-skills/build-rmx.sh):
// a package is a directory or .rmx/.zip bundle containing
// META-INF/program.json with id/name/engine/description/versionCode/
// versionName/minSupport/vendor/extension[{point,class,scope,tool}]
// (+ optional parent/open/file/main). New-system additions on top of
// the real shape, each marked below: engine values script/component/
// native (real: "plugin"=DEX, "js"=Rhino, both rejected), and the
// services/settings/target/page_size/execution_modes declarations
// (real plugins have no manifest settings schema; settings were a
// platform.settingsBuilder class). The manifest is the only entry
// point (DESIGN §2 不变式 1).
//
// Version gate (THP-2, user decision 2026-12-17): minSupport must be
// exactly 3. 1 = 结绳 4.7 之前的老插件, 2 = 结绳 4.7 插件, both are
// rejected at inspect with the version named; > 3 is rejected as
// requiring a newer host. There is no silent fallback.

#include <cstdint>
#include <string>
#include <vector>

#include "plugin_json.h"

namespace tiehuxer::core::plugin {

// Host-side constants. kHostMinSupport is the only accepted value.
inline constexpr int kHostMinSupport = 3;
// Bumped when an extension-point contract changes incompatibly.
// Included in the contract fingerprint, so a host contract bump makes
// previously approved fingerprints mismatch at activate time and forces
// re-approval instead of failing at call time (THP-6).
inline constexpr int kContractVersion = 1;
// Plugin SDK version (2026-12-19): the SDK (plugin-sdk/ template +
// 宿主接口.t + this manifest schema) iterates with the host. A
// plugin project records the SDK it was created/packed against in
// the optional manifest field sdkVersion (absent = pre-SDK-version
// package, treated as 0); packing an older project upgrades the
// recorded version to this constant and reports it, packing a
// newer one fails closed (needs a newer host). Bumped when the
// SDK surface changes; old packages keep installing (minSupport
// is the compatibility gate, sdkVersion is provenance).
// v3 (2026-12-21 执行闭环三件套): template files[]随包拷贝、
// language.dynamic 动态补全、host_call 21-27（文件树上下文/
// 请求删除/补全候选/动作标识）。旧包（sdkVersion<=2）照常安装。
// v4 (2026-12-22 P5 阶段 1): 原生档 worker 执行层（C ABI v1、
// 私有副本 dlopen、菜单动作 menu_action、最小 SDK
// plugin-sdk/native/）。旧包（sdkVersion<=3）照常安装运行。
// v5 (2026-12-22 P5 阶段 2): 原生 host-service 回调七词表 +
// result effects（宿主落笔）。旧包（sdkVersion<=4）照常安装运行。
// v6 (2026-12-22 P5 阶段 3): 原生工具链契约（project.toolchain
// tool + toolchain_build op）与语言引擎原生动态补全源
// （completion op + complete.context 真上下文）。旧包
// （sdkVersion<=5）照常安装运行。
// v7 (2026-12-23 方案 A 原版形态 + 构建任务扩展点): .t 原生
// 入口自命名继承基类（菜单动作入口/补全入口/工具链入口/
// 构建任务入口）+ 事件 + 插件工具/插件提示；清单新增
// project.buildTask 点（build_task 声明 + build_task op）。
// 旧 typed/字符串形照常安装运行（sdkVersion<=6）。
// v8 (2026-12-25 统一插件包）：统一 .rmx 后缀按内容识别
// （bundle.json=PluginKit 原生 / META-INF/program.json=脚本或
// 旧原生），.t 原生工程打包直出 PluginKit bundle 形态 .rmx，
// 不再产旧原生包等安装时桥转换。旧包（sdkVersion<=7）照常
// 安装：脚本进沙箱、旧原生桥转换。
inline constexpr int kPluginSdkVersion = 8;

enum class Tier { Native, Script, Component };

const char* TierName(Tier tier);       // "native" / "script" / "component"
const char* TierLabelZh(Tier tier);    // 原生 / 脚本 / 组件
bool ParseTier(const std::string& text, Tier* out);

// Execution modes. Native defaults to worker_process; in_process must
// be chosen explicitly at approval time (THP-6). Script/component run
// in the bytecode sandbox (THP-P1/P2) and have the single mode
// "sandbox".
inline constexpr const char* kModeWorkerProcess = "worker_process";
inline constexpr const char* kModeInProcess = "in_process";
inline constexpr const char* kModeSandbox = "sandbox";
std::string DefaultExecutionMode(Tier tier);
bool ExecutionModeAllowed(Tier tier, const std::string& mode);

struct ExtensionPointInfo {
  const char* id;
  const char* label_zh;
  bool allow_native;
  bool allow_script;
  bool allow_component;
  int contract_version;
};

// DESIGN §3 table. IDs are stable names written into manifests.
const std::vector<ExtensionPointInfo>& ExtensionPoints();
const ExtensionPointInfo* FindExtensionPoint(const std::string& id);
bool TierAllowedAtPoint(Tier tier, const ExtensionPointInfo& point);

struct HostServiceInfo {
  const char* id;  // tiehuxer.host.*
  const char* label_zh;
  const char* description_zh;
};

// DESIGN §5.2 v0 candidate services. Network/shell are deliberately
// absent: they are not host services and cannot be requested.
const std::vector<HostServiceInfo>& HostServices();
const HostServiceInfo* FindHostService(const std::string& id);

// Project-type registration data for a project.manager declaration.
// Real .rmx plugins register a project type in code only
// (ProjectManager.getIdentifier/getTypeDescription/addTemplate; the
// manifest just names the manager class), which a host cannot list
// without executing the plugin. The new system therefore requires
// the data form in the manifest so the create-project type dropdown
// (builtin types + plugin types, with icons) can be built from
// declarations alone (DESIGN data-contract UI principle). Fields
// mirror TypeDescription: identifier (typeId stored in project
// metadata), display name, category APPLICATION/CONSOLE/LIBRARY,
// icon, plus the manager's templates.
// One file a plugin template copies into a freshly created
// project (SDK v3, 执行闭环 #4/#6): source is package-relative and
// must live under resources/; target is project-relative. Text
// content and the target path get {{key}} substitution from the
// create_fields values (plus project_name/template_id/
// project_type); binary content (contains NUL) copies verbatim.
// Empty files[] = legacy plugin template: generic scaffold only.
struct TemplateFileDecl {
  std::string source;
  std::string target;
  bool substitute = true;
};
struct ProjectTemplateDecl {
  std::string id;
  std::string name;
  std::string description;
  // Template category (2026-12-22, user form decision): the
  // create form's template picker groups templates by category
  // in declaration order. Builtin plugin project declares
  // script （脚本插件） + native （原生插件）; any plugin may
  // declare a new category id/name -- the host renders groups
  // from declarations, never a hardcoded category list. Empty
  // category = ungrouped (legacy templates, android templates).
  std::string category;
  std::string category_name;
  std::vector<TemplateFileDecl> files;
};
// One create-project form field declared by the project-type
// provider (builtin manager plugin or third-party plugin); the
// host renders the form from this schema, never hardcodes fields
// per type (user 2026-12-18: 网页工程 工程名称+网页名称，Linux
// 工程只有工程名称，字段由内置插件提供）. kind: "text" (free
// text, default_value prefilled) or "template" (template selector
// over templates[]). key "project_name" is the project directory
// name; other keys pass to the create action as fields{}.
struct CreateFieldDecl {
  std::string key;
  std::string label;
  std::string kind = "text";  // text / template
  std::string default_value;
  bool required = true;
};
struct ProjectTypeDecl {
  std::string identifier;
  std::string name;
  std::string category;  // application / console / library
  std::string icon;      // package-relative icon path, may be empty
  std::vector<ProjectTemplateDecl> templates;
  std::vector<CreateFieldDecl> create_fields;
  // Build dispatch declaration (2026-12-19 hardcode clear): the
  // host never guesses a build target from the type identifier.
  // build_target names a host toolchain target: "apk_activity"
  // （安卓窗口） / "apk_native" （安卓原生窗口） / "linux_elf" /
  // "webpage" / "plugin_rmx" （插件工程，pack to .rmx) / "library"
  // （绳包/库产物，plugin toolchain export; neither is ever fed to
  // the aster compiler); empty = this type declares no host build (a build
  // run config then fails closed by name). toolchain names who
  // builds it: "" / "aster" = the host Aster .t toolchain; any
  // other id is a plugin toolchain (project.toolchain), executed
  // by the plugin execution layer -- until that lands the host
  // refuses by name instead of feeding it to aster.
  std::string build_target;
  std::string toolchain;
  // Home-card type badge: "host:<resource>" (builtin manager) or a
  // package-relative icon path; empty = host falls back to the
  // legacy ProjectKind badge (builtin compat only).
  std::string badge;
};

// True for a declared build_target id the host toolchain knows.
bool IsKnownBuildTarget(const std::string& build_target);

// ---- UI contribution declaration (new-system addition) ----
// Real plugins keep menu/tab/entry titles and icons in code
// (MenuAction classes); the host cannot list them without loading
// the plugin. The new system requires the data form (the `ui`
// field on a UI-point extension declaration) so every surface --
// editor dots menu, editor long-press menu, file-tree menu,
// bottom-panel tabs, home center entries -- is built from
// declarations alone (research/PLUGIN-INTERFACES.md §1). Placement
// is determined by the point name, never declared separately.
struct UiWhenDecl {
  std::vector<std::string> project_types;    // empty = any
  std::vector<std::string> file_extensions;  // ".t" form, empty = any
  bool requires_selection = false;
  std::string target;  // file-tree: "file"/"directory"/"any" (""=any)
};
struct UiContributionDecl {
  std::string id;     // plugin-local id; qualified = plugin_id + "/" + id
  std::string title;  // display title, Chinese directly (real shape)
  std::string icon;   // package-relative path, may be empty (default icon)
  int order = 1000;   // ascending within placement; builtin uses 0-899
  std::string group;  // separator group, may be empty
  std::string content;  // bottom-panel tab only: "log" / "list"
  UiWhenDecl when;
};

// ---- Language engine declaration (new-system addition) ----
// project.language.engine data form: static completion symbols are
// served by the host without executing plugin code (the offline
// fallback); dynamic completion/diagnostics run through the
// CompletionSource contract (plugin_extension.h) at THP-P1+.
struct CompletionSymbolDecl {
  std::string label;
  std::string kind;  // keyword/snippet/type/function/property/member
  std::string detail;
  std::string insert_text;  // empty = label
};
struct LanguageDecl {
  std::string id;  // language id, e.g. "aster", "tiecode"
  std::vector<std::string> file_extensions;
  // Subset of completion/diagnostics/hover/definition. Undeclared
  // capabilities are never invoked.
  std::vector<std::string> capabilities;
  std::vector<CompletionSymbolDecl> symbols;
  // SDK v3 dynamic completion: capabilities contains "completion"
  // and dynamic=true => the host invokes the entry class's 补全
  // method in the script sandbox per query (300ms deadline,
  // 补全.添加候选 collects items), merged with static symbols.
  // SDK v6: native tier likewise -- op "completion" on the
  // plugin's worker, same 300ms deadline/abstention discipline.
  // Absent/false = static-only (legacy behaviour).
  bool dynamic = false;
};

// ---- Run configuration declaration (new-system addition) ----
// Declared on project.manager (real shape: androjs
// RunAsPluginConfig/PackagePluginConfig are manager-provided).
// Empty project_types scopes to the declaring manager's own type.
struct RunConfigDecl {
  std::string id;
  std::string title;
  std::string icon;
  std::string kind;  // debug / release / designer / custom
  // What selecting / running this config does (declared by the
  // project-manager plugin, never inferred by the host from the
  // project type): build_install (build + install/launch),
  // build_terminal (build + execute in terminal page),
  // build_preview (build + preview), build_only (build, no run),
  // plugin_dev (pack + dev-install + hot reload, 插件工程）,
  // plugin_pack (pack .rmx only, 插件工程）,
  // designer / custom (plugin/host action, no build). Empty =
  // legacy: debug/release imply build_install, designer/custom
  // imply themselves.
  std::string action;
  int order = 1000;
  std::vector<std::string> project_types;
  // Per-config build dispatch override (same vocabulary as
  // ProjectTypeDecl.build_target/toolchain): a config may build a
  // different target than its type's default (e.g. an 安卓窗口 type
  // offering an 安卓原生窗口 config). Empty = inherit the type's.
  std::string build_target;
  std::string toolchain;
};

// ---- File editor / creation option (new-system additions) ----
struct FileEditorDecl {
  std::string id;
  std::string title;
  std::vector<std::string> file_extensions;
  int priority = 0;  // higher wins as default opener; host text = 0
};
struct CreationOptionDecl {
  std::string id;
  std::string title;
  std::string file_name_template;
  std::string content_template;
};

// ---- Designer component declaration (designer.component) ----
// Unified registry (2026-12-27): a component-tier plugin's
// declared components enter the same designer registry as rope
// 组件元数据.json sources and the builtin basic library (kind
// names one global namespace, conflicts named and excluded).
// Property schema is the component's real attribute table and
// the single source for the designer property panel; preview
// renders the declared shape/tokens (same declaration surface
// as rope 预览形态/预览令牌, user 2026-12-24 actual-effect rule).
// No plugin code runs for the preview; the runtime class itself
// is provided by the project (rope or hand-written class of the
// same name), the plugin contributes the designer surface.
struct ComponentPropertyDecl {
  std::string name;
  std::string type;  // boolean / integer / number / string / enum
  std::string group; // property-panel group ("" = 其他)
  Json default_value;
  bool has_min = false;
  bool has_max = false;
  std::int64_t min_value = 0;
  std::int64_t max_value = 0;
  std::vector<std::string> options;  // enum only
};
struct ComponentEventDecl {
  std::string name;
  std::string params;      // "名: 类型, ..." ("" = no params)
  std::string return_type; // "" = no return value
};
struct DesignerComponentDecl {
  std::string name;  // component kind name (conflict-checked)
  std::string title;
  std::string category;
  std::string icon;
  bool container = false;   // may hold children
  bool draggable = true;    // offered in the palette
  std::string layout_mode;  // container: 纵向/横向/堆叠/滚动/流式/分栏
  // Preview declaration (preview object): shape is one of
  // 文本/按钮/输入/开关/复选/导航/卡片/列表/评分 ("" = derive from
  // category), corner dp (-1 = shape default), tokens are
  // "#RRGGBB"/"#AARRGGBB" colours ("" = host default).
  std::string preview_shape;
  double preview_corner = -1;
  std::string preview_primary;
  std::string preview_on_primary;
  std::string preview_text;
  std::vector<ComponentPropertyDecl> properties;
  std::vector<ComponentEventDecl> events;
};

// ---- Build task declaration (SDK v7, 方案 A 构建任务扩展点) ----
// project.buildTask data form: the host plans the task graph from
// declarations alone (no code execution), binds it into the
// contract fingerprint, and dispatches op "build_task" to the
// entry class (构建任务入口 subclass, self-named) at the declared
// anchor. Anchor vocabulary in pipeline order (fine anchors
// 2026-12-27): before_compile / after_package are host boundaries
// around the aster invocation; after_lower / after_resources /
// after_dex / before_package pause aster itself (--stage-hooks)
// at real pipeline stages, APK targets only -- a fine-anchor
// task on a Linux/web build refuses by name before the build
// starts, never silently skips. Fine-anchor tasks never
// inputs-hash skip (per-build stage context; before_package
// staging cleared every build). One entry class may
// serve several declared tasks (distinguished by 任务标识/task_id),
// so (point,class) may repeat for this point when build_task.id
// differs; task ids are unique within the plugin. depends_on
// entries are qualified "<plugin_id>/<task_id>" or a bare task id
// for the same plugin; ordering only, same anchor. inputs are
// hashed by the host for the （跳过） decision; writes during the
// task are confined to declared outputs. Requires the workspace
// and progress services (requested in the manifest, granted at
// approval; ungranted refuses the build by name).
inline const std::vector<std::string>& BuildTaskAnchors() {
  static const std::vector<std::string> anchors = {
      "before_compile", "after_lower",    "after_resources",
      "after_dex",      "before_package", "after_package"};
  return anchors;
}
bool IsBuildTaskAnchor(const std::string& anchor);
bool IsFineBuildTaskAnchor(const std::string& anchor);

struct BuildTaskDecl {
  std::string id;     // lowercase ASCII, unique within the plugin
  std::string title;  // build-log task name （任务: 工程 ==> 标题）
  std::string anchor;  // one of BuildTaskAnchors()
  std::vector<std::string> depends_on;
  std::vector<std::string> inputs;   // project-relative paths
  std::vector<std::string> outputs;  // project-relative paths
  std::string on_failure = "fail_build";  // fail_build / warn_only
};

// ---- Designer surface declaration (plugin-declared, host-rendered) ----
// Declared on project.manager: the plugin names a host designer
// surface kind and where its model lives in the project; the host
// renders that surface generically (no plugin code runs, no
// project type is hardcoded). Only kind "drawlib" exists (the
// drawn-component designer over a neutral model directory);
// an unknown kind is refused by name and ignored (warning), so a
// newer plugin degrades to its script designer action instead of
// becoming uninstallable. model_dir is project-relative, segment-
// clean (no absolute path, no "..").
struct DesignerSurfaceDecl {
  std::string kind;       // only "drawlib"
  std::string title;      // surface title, may be empty (config title)
  std::string model_dir;  // project-relative model directory
};

struct ExtensionDecl {
  std::string point;       // real point names, e.g. project.manager
  std::string class_name;  // real "class": factory/entry class name.
                           // Same point may repeat with different
                           // classes (real aster plugin declares two
                           // project.manager + two project.language);
                           // (point, class) must be unique.
  std::string scope_unit;         // scope.unit, e.g. "project"
  std::string scope_identifiers;  // scope.identifiers, e.g. "aster.proj"
  std::string tool;               // project.toolchain tool name, e.g. "javac"
  bool has_project_type = false;  // project.manager only
  ProjectTypeDecl project_type;
  // New-system data declarations (PLUGIN-INTERFACES.md), each bound
  // to its point(s) by schema validation:
  bool has_ui = false;  // domain.menu / domain.menu.editor.code /
                        // project.event.fileUi / domain.panel /
                        // domain.home
  UiContributionDecl ui;
  bool has_language = false;  // project.language.engine
  LanguageDecl language;
  std::vector<RunConfigDecl> run_configs;  // project.manager only
  bool has_designer_surface = false;  // project.manager only
  DesignerSurfaceDecl designer_surface;
  bool has_editor = false;  // project.file.openWithEditor
  FileEditorDecl editor;
  bool has_creation = false;  // project.file.creationOption
  CreationOptionDecl creation;
  bool has_component = false;  // designer.component
  DesignerComponentDecl component;
  bool has_build_task = false;  // project.buildTask
  BuildTaskDecl build_task;
};

struct OpenPointDecl {
  std::string point;  // point this plugin opens for other plugins
  std::string class_name;
};

struct SettingDecl {
  std::string key;
  std::string type;  // boolean / integer / string / enum
  std::string title_zh;
  std::string title;
  Json default_value;
  bool has_min = false;
  bool has_max = false;
  std::int64_t min_value = 0;
  std::int64_t max_value = 0;
  std::vector<std::string> options;  // enum only
};

struct PluginManifest {
  std::string id;
  std::string name;         // display name, Chinese directly (real shape)
  std::string description;
  std::string engine;       // script/component/native (new); real
                            // "plugin"/"js" are rejected as legacy
  Tier tier = Tier::Script;
  std::int64_t version_code = 0;
  std::string version_name;  // free-form in real packages ("0.12")
  int min_support = 0;
  int sdk_version = 0;  // optional sdkVersion; 0 = not declared
  std::string vendor_name;
  std::string vendor_email;  // not format-validated (real data is dirty)
  std::string vendor_url;
  std::string parent;  // optional dependency plugin id (real: pastejava
                       // declares parent studio.java.compiler8)
  std::string file;    // optional bundle file name (installer hint);
                       // written by the installer into
                       // Programs/<id>/program.json (original form,
                       // sample 2026-12-20), absent in the package
  // Install-state field in Programs/<id>/program.json (original
  // form): absent = enabled, "enabled": false = disabled. Not a
  // package declaration; excluded from the contract fingerprint.
  bool enabled = true;
  bool has_enabled = false;
  // Native only: one ABI per package (DESIGN §4.1). Script/component
  // manifests must not carry target (bytecode is ABI-decoupled, §6.1).
  std::string target;
  std::string page_size;  // native: "4k" / "16k" / "any"
  std::vector<std::string> execution_modes;  // native only, may be empty
  // Entry file, relative to the package root. Real JS plugins used
  // "main"; script/component require it, native defaults "plugin.so".
  std::string main;
  std::vector<ExtensionDecl> extensions;
  std::vector<OpenPointDecl> open_points;
  std::vector<std::string> services;  // requested, not yet granted
  std::vector<SettingDecl> settings;

  std::string DisplayName() const { return !name.empty() ? name : id; }
  // Canonical JSON of the manifest (registry snapshot / round-trip).
  Json ToJson() const;
};

struct ManifestParseResult {
  bool ok = false;
  PluginManifest manifest;
  // All problems found, not just the first (independent-verifier rule:
  // report every mismatch in one pass).
  std::vector<std::string> errors;
  // Unknown fields are ignored and recorded here, never rejected
  // (2026-12-20 structure alignment: original/future fields such
  // as file/enabled/scope must not make a manifest uninstallable).
  std::vector<std::string> warnings;
};

// Parses and validates META-INF/program.json text. Pure.
// Entry-file existence is checked by the manager against the package
// file list (ValidateManifestAgainstFiles).
ManifestParseResult ParseManifest(const std::string& json_text);

// Checks manifest claims against the package's relative file paths:
// entry exists, native payload present, no path escapes the package.
std::vector<std::string> ValidateManifestAgainstFiles(
    const PluginManifest& manifest,
    const std::vector<std::string>& relative_files);

// Contract fingerprint: SHA-256 over the canonical capability
// declaration (minSupport/engine/target/modes/extension/open/parent/
// services/settings schema + host contract versions). Verified at
// inspect, install and activate (DESIGN §3, THP-4). Display name and
// version are deliberately excluded: they are covered by the payload
// digest, and a pure rename must not look like a contract change.
std::string ContractFingerprint(const PluginManifest& manifest);

// Setting value validation against its declaration. Returns "" when
// valid, otherwise a human-readable reason.
std::string ValidateSettingValue(const SettingDecl& decl, const Json& value);

bool IsValidPluginId(const std::string& id);

}  // namespace tiehuxer::core::plugin
