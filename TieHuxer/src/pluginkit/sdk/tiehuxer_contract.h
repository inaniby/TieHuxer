#pragma once

/// @file
/// @brief TieHuxer PluginKit bridge contracts (migration phase 1).
///
/// One bridge contract per executable business family. The
/// op/params JSON shape is the existing native-tier dispatch
/// payload; it stays inside the bridge -- .t authors keep the
/// typed scheme-A surface (design
/// PLUGIN-KIT-MIGRATION-DESIGN-20261224.md section 3).
///
/// Phase 3 (below the host services) adds typed per-family
/// interfaces for new C++ plugins on separate extension points
/// (tiehuxer.<family>.typed). Both shapes coexist: the host
/// prefers a typed factory and falls back to the bridge factory,
/// so legacy/.t packages converted through the bridge keep
/// working unchanged and new packages never see the JSON shape.
/// Result effects are still landed by the host, never by the
/// plugin, on both shapes.

#include <huxerui/pluginkit/contract.h>
#include <huxerui/task.h>

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace tiehuxer::contract {

/// @brief Menu/panel/home custom action family.
class HPK_REMOTE_CONTRACT("tiehuxer.contract.menu-action", 1) MenuAction {
public:
  virtual ~MenuAction() = default;
  /// @brief Runs one declared action.
  /// @param op Business operation name from the declaration metadata.
  /// @param params_json UTF-8 JSON parameters for the operation.
  /// @return UTF-8 JSON result, including any host effects.
  virtual huxerui::Task<std::string> Call(std::string op,
                                          std::string params_json) = 0;
};

/// @brief Language engine family (completion/diagnostics).
class HPK_REMOTE_CONTRACT("tiehuxer.contract.language", 1) Language {
public:
  virtual ~Language() = default;
  /// @brief Runs one language operation.
  /// @param op Business operation name from the declaration metadata.
  /// @param params_json UTF-8 JSON parameters for the operation.
  /// @return UTF-8 JSON result.
  virtual huxerui::Task<std::string> Call(std::string op,
                                          std::string params_json) = 0;
};

/// @brief Toolchain family (whole-build replacement).
class HPK_REMOTE_CONTRACT("tiehuxer.contract.toolchain", 1) Toolchain {
public:
  virtual ~Toolchain() = default;
  /// @brief Runs one toolchain operation.
  /// @param op Business operation name from the declaration metadata.
  /// @param params_json UTF-8 JSON parameters for the operation.
  /// @return UTF-8 JSON result, including any host effects.
  virtual huxerui::Task<std::string> Call(std::string op,
                                          std::string params_json) = 0;
};

/// @brief Build-task family (anchored build graph tasks).
class HPK_REMOTE_CONTRACT("tiehuxer.contract.build-task", 1) BuildTask {
public:
  virtual ~BuildTask() = default;
  /// @brief Runs one build task operation.
  /// @param op Business operation name from the declaration metadata.
  /// @param params_json UTF-8 JSON parameters for the operation.
  /// @return UTF-8 JSON result, including any host effects.
  virtual huxerui::Task<std::string> Call(std::string op,
                                          std::string params_json) = 0;
};

/// @brief Reserved params field carrying the per-call context token.
///
/// PluginKit host services are singletons with no caller identity,
/// while the existing dispatch gives every host-initiated call its
/// own handler closure (plugin, granted subset, menu/completion/
/// build context). The host therefore injects an unguessable token
/// under this field into the family Call params; the plugin (the
/// legacy bridge strips it before forwarding to legacy code and
/// re-injects it on host calls) must echo it as a field of the
/// host-service Call params object. The host strips it before the
/// handler sees the params. A host-service call without a live
/// token is refused by name: host services exist only for the
/// duration of a host-initiated family call, as before.
///
/// Typed family requests carry the same token as their call_id
/// field; a typed plugin echoes it under this field name in the
/// host-service Call params object exactly as the bridge does.
inline constexpr const char* kCallContextField = "_tiehuxer_call_id";

// Host services (migration phase 2): one contract per existing
// tiehuxer.host.* service, same Call(op, params_json) bridge shape
// as the families. The contract ID is the service ID, so an
// approval's granted_services maps 1:1 to InstallOptions.services
// and PluginKit enforces the grant per package. Ops are the
// existing native host-call vocabulary
// (core/plugin_native_contract); the
// host refuses an op that does not belong to the called service,
// and the per-call handler still checks the granted subset and
// lands every effect itself (replace version check, delete host
// confirmation, write safe path). Phase 3 types only the four
// families; host services keep this shape and the token
// mechanism above for typed and bridge plugins alike.

/// @brief Diagnostics service: diagnostics.report/.notify.
class HPK_REMOTE_CONTRACT("tiehuxer.host.diagnostics", 1)
    HostDiagnostics {
public:
  virtual ~HostDiagnostics() = default;
  /// @brief Runs one diagnostics operation.
  /// @param op Operation name (diagnostics.report/.notify).
  /// @param params_json JSON object incl. kCallContextField.
  /// @return UTF-8 JSON result object.
  virtual huxerui::Task<std::string> Call(std::string op,
                                          std::string params_json) = 0;
};

/// @brief Progress service: progress.report.
class HPK_REMOTE_CONTRACT("tiehuxer.host.progress", 1) HostProgress {
public:
  virtual ~HostProgress() = default;
  /// @brief Runs one progress operation.
  /// @param op Operation name (progress.report).
  /// @param params_json JSON object incl. kCallContextField.
  /// @return UTF-8 JSON result object.
  virtual huxerui::Task<std::string> Call(std::string op,
                                          std::string params_json) = 0;
};

/// @brief Workspace service: workspace.read_text/.write_text/
/// .request_delete/.target. Writes and deletes are host-landed
/// effects, never direct plugin filesystem access by contract.
class HPK_REMOTE_CONTRACT("tiehuxer.host.workspace", 1) HostWorkspace {
public:
  virtual ~HostWorkspace() = default;
  /// @brief Runs one workspace operation.
  /// @param op Operation name (workspace.*).
  /// @param params_json JSON object incl. kCallContextField.
  /// @return UTF-8 JSON result object.
  virtual huxerui::Task<std::string> Call(std::string op,
                                          std::string params_json) = 0;
};

/// @brief Completion service: complete.context (language calls only;
/// other families' handlers refuse it by name, as before).
class HPK_REMOTE_CONTRACT("tiehuxer.host.complete", 1) HostComplete {
public:
  virtual ~HostComplete() = default;
  /// @brief Runs one completion operation.
  /// @param op Operation name (complete.context).
  /// @param params_json JSON object incl. kCallContextField.
  /// @return UTF-8 JSON result object.
  virtual huxerui::Task<std::string> Call(std::string op,
                                          std::string params_json) = 0;
};

/// @brief Editor service: editor.selected_text/.document_text/
/// .replace_selection (replace is a host-landed effect).
class HPK_REMOTE_CONTRACT("tiehuxer.host.editor", 1) HostEditor {
public:
  virtual ~HostEditor() = default;
  /// @brief Runs one editor operation.
  /// @param op Operation name (editor.*).
  /// @param params_json JSON object incl. kCallContextField.
  /// @return UTF-8 JSON result object.
  virtual huxerui::Task<std::string> Call(std::string op,
                                          std::string params_json) = 0;
};

/// @brief Designer service: designer.snapshot (read-only).
class HPK_REMOTE_CONTRACT("tiehuxer.host.designer", 1) HostDesigner {
public:
  virtual ~HostDesigner() = default;
  /// @brief Runs one designer operation.
  /// @param op Operation name (designer.snapshot).
  /// @param params_json JSON object incl. kCallContextField.
  /// @return UTF-8 JSON result object.
  virtual huxerui::Task<std::string> Call(std::string op,
                                          std::string params_json) = 0;
};

/// @brief Project service: project.info/.settings (read-only).
class HPK_REMOTE_CONTRACT("tiehuxer.host.project", 1) HostProject {
public:
  virtual ~HostProject() = default;
  /// @brief Runs one project operation.
  /// @param op Operation name (project.*).
  /// @param params_json JSON object incl. kCallContextField.
  /// @return UTF-8 JSON result object.
  virtual huxerui::Task<std::string> Call(std::string op,
                                          std::string params_json) = 0;
};

// ---- Phase 3: typed family contracts (new C++ plugins) ----
//
// Named methods with typed request/result records, mirroring the
// existing dispatch payloads field for field (core/
// plugin_native_contract.h and the app call sites), so the host
// converts params/result at the CallFamily boundary and every
// downstream check (effects parsing/landing, completion and
// toolchain result validation, deadlines, granted-subset host
// handler) runs unchanged. Wire types stay inside what the
// Lib-PluginKit contract generator accepts (tools/hpk.cpp
// ReadType/BuiltinWireType, verified 2026-12-24): bool,
// std::int32_t/uint32_t/int64_t/uint64_t, std::string,
// std::vector<T>, std::optional<T> and namespace-scope records
// of public fields composed of those. Enums, floating point,
// maps, variants and byte vectors are NOT accepted directly
// (enums only through a WireCodec), so none appear below:
// settings travel as entries with exactly one optional set, and
// kind/severity/effect-type stay validated strings, preserving
// the host's named refusals for unknown values.
//
// Every request carries call_id, the per-call host-service
// token (kCallContextField): echo it under that field name in
// host-service Call params. When the host made the call
// without a handler (e.g. the acceptance call), host-service
// calls are refused by name, as on the bridge shape.

/// @brief One effective plugin setting. Exactly one of the
/// optionals is set (boolean/integer/string; enum settings use
/// text, matching the manifest setting types).
struct SettingEntry {
  std::string key;
  std::optional<bool> boolean;
  std::optional<std::int64_t> integer;
  std::optional<std::string> text;
};

/// @brief One host-landed result effect. type is one of
/// replace_selection/notify (text), request_delete (path) or
/// write_text (path+content); the host validates and lands it
/// (replace version check, delete confirmation, safe write
/// path / declared-output guard) exactly as for bridge results.
struct Effect {
  std::string type;
  std::string text;
  std::string path;
  std::string content;
};

/// @brief One build/language diagnostic. line/column are
/// 1-based, 0 when unknown; severity is one of the host log
/// levels (信息/警告/错误/成功/调试/提示) or empty.
struct Diagnostic {
  std::string file;
  std::int32_t line = 0;
  std::int32_t column = 0;
  std::string severity;
  std::string message;
};

/// @brief Project identity handed to toolchain/build-task calls.
struct ProjectContext {
  std::string name;
  std::string type;
  std::string path;
  std::string package_name;
};

/// @brief Menu/panel/home custom action invocation. qualified_id
/// is the declared action identity; the context fields mirror
/// the bridge menu_action params.
struct MenuActionRequest {
  std::string call_id;
  std::string qualified_id;
  std::string class_name;
  std::string project_type;
  std::string file_extension;
  std::string selected_text;
  std::string target_rel_path;
  std::string target_kind;
  std::vector<SettingEntry> settings;
};

/// @brief Menu action outcome: message becomes the host
/// notification when non-empty; effects land host-side.
struct MenuActionResult {
  std::string message;
  std::vector<Effect> effects;
};

/// @brief Typed menu-action family (phase 3).
class HPK_REMOTE_CONTRACT("tiehuxer.contract.menu-action.typed", 1)
    TypedMenuAction {
public:
  virtual ~TypedMenuAction() = default;
  /// @brief Runs one declared menu/panel/home action.
  virtual huxerui::Task<MenuActionResult> Run(
      MenuActionRequest request) = 0;
};

/// @brief Dynamic completion query (typing path; the host
/// deadline is 300 ms and a timeout/fault is a named abstention,
/// never a stalled editor).
struct CompletionRequest {
  std::string call_id;
  std::string class_name;
  std::string language_id;
  std::string prefix;
  std::string file_path;
  std::int32_t line = 0;
  std::int32_t column = 0;
  std::vector<SettingEntry> settings;
};

/// @brief One completion candidate. Empty insert_text means the
/// label; empty kind means snippet; kind is one of
/// keyword/snippet/type/function/property/member.
struct CompletionItem {
  std::string label;
  std::string detail;
  std::string insert_text;
  std::string kind;
};

/// @brief Completion outcome, merged after builtin/static
/// candidates by the host (capped there, as on the bridge).
struct CompletionResult {
  std::vector<CompletionItem> items;
};

/// @brief Diagnostics query for one document position. No host
/// dispatch sends this yet (the language declaration's
/// diagnostics capability has no bridge op either); the typed
/// method reserves the named shape so it needs no new contract.
struct DiagnosticsRequest {
  std::string call_id;
  std::string class_name;
  std::string language_id;
  std::string file_path;
  std::int32_t line = 0;
  std::int32_t column = 0;
  std::vector<SettingEntry> settings;
};

/// @brief Diagnostics outcome.
struct DiagnosticsResult {
  std::vector<Diagnostic> diagnostics;
};

/// @brief Typed language family (phase 3): completion and
/// diagnostics as named methods.
class HPK_REMOTE_CONTRACT("tiehuxer.contract.language.typed", 1)
    TypedLanguage {
public:
  virtual ~TypedLanguage() = default;
  /// @brief Answers one dynamic completion query.
  virtual huxerui::Task<CompletionResult> Complete(
      CompletionRequest request) = 0;
  /// @brief Reports diagnostics for one document position.
  virtual huxerui::Task<DiagnosticsResult> Diagnose(
      DiagnosticsRequest request) = 0;
};

/// @brief Whole-build toolchain invocation. output_dir is the
/// host-created project/build/toolchain-<id> directory;
/// sources are project-relative.
struct ToolchainRequest {
  std::string call_id;
  std::string tool;
  std::string class_name;
  std::string build_target;
  std::string action;
  std::string kind;
  bool release = false;
  std::string config_id;
  std::string config_title;
  ProjectContext project;
  std::string output_dir;
  std::string output_rel_path;
  std::string entry_file;
  std::vector<std::string> sources;
  std::vector<SettingEntry> settings;
};

/// @brief Anchored build-task invocation. inputs/outputs are
/// the declared project-relative paths; writes (host service or
/// effects) stay confined to outputs by the host.
struct BuildTaskRequest {
  std::string call_id;
  std::string task_id;
  std::string class_name;
  std::string title;
  std::string anchor;
  std::string config_id;
  std::string config_title;
  bool release = false;
  ProjectContext project;
  std::vector<std::string> inputs;
  std::vector<std::string> outputs;
  std::vector<SettingEntry> settings;
};

/// @brief Shared toolchain/build-task outcome. Paths are
/// project-relative and must stay inside the project for the
/// host to act on them; build tasks leave the path fields empty.
/// effects land host-side under the same guards as bridge
/// results (build-task declared-output confinement included).
struct BuildResult {
  bool ok = false;
  std::string message;
  std::string output_path;
  std::string artifact_path;
  std::string runnable_path;
  std::string package_name;
  std::vector<Diagnostic> diagnostics;
  std::vector<std::string> log;
  std::vector<Effect> effects;
};

/// @brief Typed toolchain family (phase 3).
class HPK_REMOTE_CONTRACT("tiehuxer.contract.toolchain.typed", 1)
    TypedToolchain {
public:
  virtual ~TypedToolchain() = default;
  /// @brief Runs one whole build (long task; progress and
  /// diagnostics also flow through the host services).
  virtual huxerui::Task<BuildResult> Build(
      ToolchainRequest request) = 0;
};

/// @brief Typed build-task family (phase 3).
class HPK_REMOTE_CONTRACT("tiehuxer.contract.build-task.typed", 1)
    TypedBuildTask {
public:
  virtual ~TypedBuildTask() = default;
  /// @brief Runs one anchored build task.
  virtual huxerui::Task<BuildResult> Run(
      BuildTaskRequest request) = 0;
};

/// @brief Extension point for menu-action factories.
inline constexpr huxerui::pluginkit::ExtensionPoint<MenuAction>
    MenuActions{"tiehuxer.menu-action"};
/// @brief Extension point for language factories.
inline constexpr huxerui::pluginkit::ExtensionPoint<Language> Languages{
    "tiehuxer.language"};
/// @brief Extension point for toolchain factories.
inline constexpr huxerui::pluginkit::ExtensionPoint<Toolchain> Toolchains{
    "tiehuxer.toolchain"};
/// @brief Extension point for build-task factories.
inline constexpr huxerui::pluginkit::ExtensionPoint<BuildTask> BuildTasks{
    "tiehuxer.build-task"};

/// @brief Extension point for typed menu-action factories.
/// Metadata carries the same class/business_point selectors as
/// the bridge point; the host prefers this point when a plugin
/// declares both.
inline constexpr huxerui::pluginkit::ExtensionPoint<TypedMenuAction>
    TypedMenuActions{"tiehuxer.menu-action.typed"};
/// @brief Extension point for typed language factories.
inline constexpr huxerui::pluginkit::ExtensionPoint<TypedLanguage>
    TypedLanguages{"tiehuxer.language.typed"};
/// @brief Extension point for typed toolchain factories.
inline constexpr huxerui::pluginkit::ExtensionPoint<TypedToolchain>
    TypedToolchains{"tiehuxer.toolchain.typed"};
/// @brief Extension point for typed build-task factories.
inline constexpr huxerui::pluginkit::ExtensionPoint<TypedBuildTask>
    TypedBuildTasks{"tiehuxer.build-task.typed"};

}  // namespace tiehuxer::contract
