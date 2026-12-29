#pragma once

// Plugin execution closure (2026-12-21 P0 三件套, audit #4/#6/#10/
// #11/#16): the host-side logic behind (1) editor long-press +
// file-tree menu actions with effects, (2) plugin template files
// copied at project creation, (3) dynamic completion through the
// script sandbox. Pure core (no HuxerUI): app.cpp renders menus
// from the registries and applies effects; everything testable
// lives here.

#include <functional>
#include <map>
#include <string>
#include <vector>

#include "plugin_extension.h"
#include "plugin_manifest.h"

namespace tiehuxer::core::plugin {

// ---- (1) Menu action context + effects ----

// Snapshot captured when a menu item is tapped, handed to the
// sandbox through host calls （宿主.取动作标识 / 文件树.取目标路径 /
// 编辑器.取选中文本） and used to validate effects before they land.
struct MenuActionContext {
  std::string qualified_id;  // <plugin_id>/<ui id>
  UiPlacement placement = UiPlacement::EditorDots;
  std::string project_type;
  std::string file_extension;  // ".t" form, "" if none
  bool has_selection = false;
  std::string selected_text;
  // Document version token at tap time (DocumentVersionToken over
  // full text + selection). Empty = no document snapshot (legacy
  // callers): replace effects then apply unchecked, as before.
  std::string document_version;
  std::string target_rel_path;  // file tree: project-relative
  std::string target_kind;      // "file" / "directory" / ""
};

// Tap-time context for a plugin run-configuration action
// (designer/custom): qualified_id is the config's qualified id
// (<plugin_id>/<config id>), the same口径 menu contributions use,
// so one entry class serving several configs can tell them apart
// via 宿主.取动作标识 (script) / params.qualified_id (native).
MenuActionContext RunConfigActionContext(const RunConfigEntry& config,
                                         const std::string& project_type);

// FNV-1a token over document text + selection: any edit or
// selection move between tap and effect changes it.
std::string DocumentVersionToken(const std::string& document_text,
                                 const std::string& selected_text);

// Validates an 编辑器.替换选中文本 effect against the tap-time
// snapshot. Returns "" when it may land, else a named refusal
// (document changed under the plugin: stale snapshot, no write).
std::string ValidateReplaceSelection(const MenuActionContext& context,
                                     const std::string& current_text,
                                     const std::string& current_selected);

// Workspace-relative path guard shared by 工作区 host calls and
// delete effects: relative, segment-clean, no hidden segments
// (same rule the app workspace handler enforced inline before).
bool IsSafeWorkspaceRelPath(const std::string& rel);

// Plans a 工作区.请求删除 effect: validates rel inside the
// project (not the root, not 绳包/, must exist) and resolves the
// absolute target. The plugin never deletes directly -- the host
// shows its own confirmation for the planned target afterwards.
// Returns "" on success (abs_out set), else a named refusal.
std::string PlanDeleteEffect(const std::string& project_path,
                             const std::string& rel,
                             std::string* abs_out);

// ---- (2) Template files随包拷贝 ----

// {{key}} substitution from create-field values. Unknown keys are
// left verbatim (documented in PUBLIC-API §3.1); no escaping --
// template authors own their placeholders.
std::string SubstituteTemplateText(
    const std::string& text,
    const std::map<std::string, std::string>& fields);

struct TemplateCopyResult {
  bool ok = false;
  std::vector<std::string> written;  // project-relative targets
  std::string error;                 // named, when !ok
};

// Copies a template's declared files from the installed package
// snapshot (package_dir/resources/...) into a freshly created
// project. All paths are re-validated here (defense in depth over
// manifest validation: substituted targets too, symlink sources
// refused, reserved targets refused) BEFORE anything is written;
// on a write failure the files written so far are removed again.
// fields carries create_fields values plus project_name /
// template_id / project_type for {{key}} substitution (text files
// and target paths; binary content copies verbatim).
TemplateCopyResult CopyTemplateFiles(
    const std::string& package_dir,
    const std::vector<TemplateFileDecl>& files,
    const std::string& project_dir,
    const std::map<std::string, std::string>& fields);

// ---- (3) Dynamic completion ----

// What a dynamic invoker returns: items collected from the
// sandbox （补全.添加候选）, or a named error (fault/timeout/load
// failure). The invoker owns sandbox execution (deadline + step
// limit); this source owns abstention semantics.
struct DynamicCompletionOutcome {
  bool ok = false;
  std::vector<CompletionItem> items;
  std::string error;
};
using DynamicCompletionInvoker =
    std::function<DynamicCompletionOutcome(const CompletionQuery&)>;

// CompletionSource backed by a plugin's 补全 sandbox method.
// file_extensions filters by query.file_path extension (empty =
// any). Timeout (elapsed > query.deadline_ms), invoker error, or
// a throwing invoker all degrade to a named abstention with zero
// items -- other sources still merge, the editor never stalls on
// this source beyond the invoker's own deadline enforcement.
std::shared_ptr<CompletionSource> MakeDynamicCompletionSource(
    std::string plugin_id, std::string language_id,
    std::vector<std::string> file_extensions,
    DynamicCompletionInvoker invoker);

// Async dynamic invoker (PluginKit migration phase 2): native
// completion runs as a managed PluginKit call awaited on the
// application task scope; the invoker must deliver exactly one
// outcome through the callback (any thread). Same abstention
// semantics as the sync form, deadline checked on delivery.
// The sync Query() of such a source abstains by name -- it must
// be reached through CompletionRegistry::QueryAllAsync.
using AsyncDynamicCompletionInvoker = std::function<void(
    const CompletionQuery&,
    std::function<void(DynamicCompletionOutcome)>)>;
std::shared_ptr<CompletionSource> MakeAsyncDynamicCompletionSource(
    std::string plugin_id, std::string language_id,
    std::vector<std::string> file_extensions,
    AsyncDynamicCompletionInvoker invoker);

// Step budget for one dynamic completion callback: far below the
// 500k menu-action budget, typing-path sized. Deadline is the
// query's (300ms default, PUBLIC-API §5.2).
inline constexpr std::uint64_t kDynamicCompletionStepLimit = 50000;

}  // namespace tiehuxer::core::plugin
