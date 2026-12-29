#pragma once

// Extension-point contribution registries (PLUGIN-INTERFACES.md):
// UI contributions (menus / bottom-panel tabs / home entries),
// completion sources, and run configurations. All three are built
// from manifest declarations alone -- the host lists, sorts and
// filters what a plugin contributes without executing plugin code.
// Execution (THP-P1 sandbox / P2 component / P3 native worker) only
// handles "what happens on tap" later.
//
// Dogfooding (user instruction 2026-12-17): host builtin features
// register through the same entry structures and the same query
// path as third-party plugins (BuiltinUiContributions() /
// BuiltinRunConfigs(), source id kBuiltinPluginId). The only
// differences: builtin entries are always enabled and win id
// conflicts. Host UI code must query these registries instead of
// hardcoding menu/tab/run-config arrays.

#include <cstddef>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "plugin_core.h"
#include "plugin_manifest.h"

namespace tiehuxer::core::plugin {

// Source id for host builtin contributions ("builtin plugin").
inline constexpr const char* kBuiltinPluginId = "tiehuxer.builtin";
inline constexpr const char* kBuiltinPluginName = "TieHuxer 内置";

// Where a UI contribution lands. Determined by the extension point
// name (PLUGIN-INTERFACES §1.2), never declared separately.
enum class UiPlacement {
  EditorDots,      // domain.menu
  EditorContext,   // domain.menu.editor.code
  FileTreeContext, // project.event.fileUi
  BottomPanelTab,  // domain.panel (new point)
  HomeCenter,      // domain.home (new point)
};
const char* UiPlacementName(UiPlacement placement);
bool PlacementForPoint(const std::string& point, UiPlacement* out);

// Query context for when-clause filtering. Empty fields mean the
// host has no such context (e.g. home screen has no project), and
// contributions restricted on that field do not match.
struct UiQueryContext {
  std::string project_type;    // project_type.identifier, "" if none
  std::string file_extension;  // ".t" form, "" if no current file
  bool has_selection = false;
  std::string target_kind;  // "file" / "directory" / "" (file tree)
};

struct UiContribution {
  std::string plugin_id;    // kBuiltinPluginId for host entries
  std::string plugin_name;
  bool builtin = false;
  std::string point;        // extension point name
  std::string class_name;   // factory/entry class from the manifest
  UiPlacement placement = UiPlacement::EditorDots;
  UiContributionDecl decl;  // id/title/icon/order/group/when/content
  // Absolute icon path inside the installed package snapshot; ""
  // when undeclared (host default icon) or host: resource (builtin).
  std::string icon_path;
  std::string QualifiedId() const { return plugin_id + "/" + decl.id; }
};

struct UiContributionRegistry {
  // All placements merged, sorted by (placement, order, builtin
  // first, plugin_id, id). Query filters by placement + context.
  std::vector<UiContribution> entries;
  // Entries excluded by id conflicts, named (never silently dropped
  // or silently picked), same rule as the project-type registry.
  std::vector<std::string> conflicts;
};

// Builds the registry from host builtin declarations plus enabled
// plugins' ui declarations. Disabled/uninstalled plugins' entries
// leave the table entirely (enable/disable/uninstall move entries
// in and out, like project types). package_root_of resolves a
// plugin id to its installed snapshot dir for icon paths; pass the
// PluginManager's package_dir via a lambda, or empty to skip icons.
UiContributionRegistry BuildUiContributionRegistry(
    const std::vector<UiContribution>& builtin_entries,
    const std::vector<InstalledPlugin>& installed);

// Entries for one placement visible in this context, in display
// order. Group separators are the renderer's job (decl.group).
std::vector<UiContribution> QueryUiContributions(
    const UiContributionRegistry& registry, UiPlacement placement,
    const UiQueryContext& context);

// Host builtin UI contributions in the same declaration shape a
// plugin manifest uses (dogfood示范: editor dots menu, editor
// long-press menu, file-tree menu, bottom-panel tabs 构建/日志/终端,
// home center entries). app.cpp renders these from the registry and
// dispatches taps by QualifiedId; plugin entries append naturally.
std::vector<UiContribution> BuiltinUiContributions();

// ---- Run configurations (PLUGIN-INTERFACES §10) ----

struct RunConfigEntry {
  std::string plugin_id;
  std::string plugin_name;
  bool builtin = false;
  RunConfigDecl decl;
  std::string QualifiedId() const { return plugin_id + "/" + decl.id; }
};

struct RunConfigRegistry {
  std::vector<RunConfigEntry> entries;  // sorted (order, builtin, ids)
  std::vector<std::string> conflicts;
};

RunConfigRegistry BuildRunConfigRegistry(
    const std::vector<RunConfigEntry>& builtin_entries,
    const std::vector<InstalledPlugin>& installed);

// Configurations applicable to a project type (empty decl
// project_types = applies to the declaring manager's types, which
// the registry already scoped; see BuildRunConfigRegistry note in
// the .cpp). Pass "" to list everything.
std::vector<RunConfigEntry> QueryRunConfigs(
    const RunConfigRegistry& registry, const std::string& project_type);

// Run configurations of the builtin 中文系列项目管理器 are
// declared in its package manifest (plugin_builtin.cpp) and
// enter through BuildRunConfigRegistry like any plugin's.

// Effective action of a declaration (legacy empty action resolves
// from kind; see RunConfigDecl.action).
std::string RunConfigActionOf(const RunConfigDecl& decl);

// Effective build dispatch for a run configuration: the config's
// own build_target/toolchain override its project type's
// declaration; toolchain defaults to "aster" (host toolchain).
// build_target stays empty when neither declares one -- the host
// then fails a build action closed by name, never guesses a
// target from the project type identifier (2026-12-19).
struct BuildDispatch {
  std::string build_target;  // "" = undeclared
  std::string toolchain;     // effective, "aster" default
};
BuildDispatch ResolveBuildDispatch(const ProjectTypeDecl* type,
                                   const RunConfigDecl& config);

// ---- Designer surfaces (plugin-declared, host-rendered) ----
// One entry per enabled plugin project.manager designer_surface
// declaration, scoped to the declaring manager's project type
// ("" when the manager declares no project_type: matches any type
// that manager's run configs apply to). The host opens its generic
// surface for the kind; plugin code never renders a page.
struct DesignerSurfaceEntry {
  std::string plugin_id;
  std::string plugin_name;
  bool builtin = false;
  std::string project_type;  // declaring manager's type, "" = any
  DesignerSurfaceDecl decl;
};

struct DesignerSurfaceRegistry {
  std::vector<DesignerSurfaceEntry> entries;
  std::vector<std::string> conflicts;  // named, never silently picked
};

DesignerSurfaceRegistry BuildDesignerSurfaceRegistry(
    const std::vector<InstalledPlugin>& installed);

// Lookup by (plugin_id, project_type): exact type wins over a
// type-less declaration from the same plugin; nullptr = no surface
// declared (caller keeps the script-action fallback).
const DesignerSurfaceEntry* FindDesignerSurface(
    const DesignerSurfaceRegistry& registry,
    const std::string& plugin_id, const std::string& project_type);

// ---- Designer components (designer.component, component tier) ----
// Unified designer registry (2026-12-27): enabled component-tier
// plugins' declared components are one source kind beside rope
// 组件元数据.json and the builtin basic library.  This registry
// only collects declarations (disable/uninstall = whole-table
// exit, like every other registry); kind-name conflicts against
// the other sources are resolved where the designer loads them
// (designer::LoadPluginComponents, named + excluded).  Duplicate
// kind names across plugins are named here and the later entry
// is excluded, so the designer never silently picks one.
struct DesignerComponentEntry {
  std::string plugin_id;
  std::string plugin_name;
  bool builtin = false;
  DesignerComponentDecl decl;
};

struct DesignerComponentRegistry {
  std::vector<DesignerComponentEntry> entries;  // declaration order
  std::vector<std::string> conflicts;  // named, never silently picked
};

DesignerComponentRegistry BuildDesignerComponentRegistry(
    const std::vector<InstalledPlugin>& installed);

// Registry lookup by type identifier (nullptr when the type is not
// registered: plugin removed/disabled, or a pre-field project).
const ProjectTypeRegistryEntry* FindProjectTypeEntry(
    const ProjectTypeRegistry& registry, const std::string& identifier);

// ---- Completion sources (PLUGIN-INTERFACES §8) ----

struct CompletionQuery {
  std::string prefix;
  std::string language_id;   // "" = any
  std::string file_path;     // project-relative, may be empty
  int line = 0;
  int column = 0;
  // Typing-path budget: a source exceeding it abstains for this
  // query (named in the result), it does not block other sources.
  int deadline_ms = 300;
};

struct CompletionItem {
  std::string label;
  std::string detail;
  std::string insert_text;
  std::string kind;  // keyword/snippet/type/function/property/member
  std::string source_plugin_id;
  int sort_order = 0;
};

// One completion data source. Builtin .t keywords, a plugin's
// static manifest symbols, and (SDK v3) a plugin's dynamic engine
// all implement this same interface and merge through
// CompletionRegistry -- the editor completion window only ever
// queries the merged result.
class CompletionSource {
 public:
  virtual ~CompletionSource() = default;
  virtual std::string SourcePluginId() const = 0;
  // Language ids this source serves; empty = all languages.
  virtual std::vector<std::string> LanguageIds() const = 0;
  // Must respect query.deadline_ms; return at most
  // kMaxCompletionItemsPerSource items.
  virtual std::vector<CompletionItem> Query(
      const CompletionQuery& query) = 0;
  // Async form (PluginKit migration phase 2): native dynamic
  // sources answer through a managed PluginKit call, which
  // cannot be sync-pumped from the UI thread (TaskScope has no
  // pump; blocking it would deadlock the host-service callbacks
  // the call depends on). Default: run Query synchronously and
  // deliver immediately. Implementations must invoke the
  // callback exactly once, on any thread; items/abstention
  // semantics match Query/LastAbstention.
  using QueryCallback = std::function<void(
      std::vector<CompletionItem> items, std::string abstention)>;
  virtual void QueryAsync(const CompletionQuery& query,
                          QueryCallback callback) {
    std::vector<CompletionItem> items = Query(query);
    callback(std::move(items), LastAbstention());
  }
  // Named abstention from the most recent Query (dynamic source
  // timeout/fault, SDK v3): QueryAll surfaces it in
  // CompletionResult.abstentions and merges the other sources --
  // the editor never blocks or errors on one bad source.
  virtual std::string LastAbstention() const { return {}; }
};

inline constexpr std::size_t kMaxCompletionItemsPerSource = 200;
inline constexpr std::size_t kMaxCompletionItemsMerged = 200;

struct CompletionResult {
  std::vector<CompletionItem> items;  // merged, deduped, sorted
  // Sources that abstained or were skipped, named (language
  // mismatch is silent; deadline/overflow abstentions are named).
  std::vector<std::string> abstentions;
};

class CompletionRegistry {
 public:
  // Registration order is merge priority (builtin first): on
  // duplicate (label, insert_text) the earlier source wins.
  void RegisterSource(std::shared_ptr<CompletionSource> source);
  std::size_t source_count() const { return sources_.size(); }
  CompletionResult QueryAll(const CompletionQuery& query) const;
  // Async merge: every source is queried via QueryAsync (sync
  // sources deliver inline), results merge in registration
  // order with the same dedupe/sort/caps as QueryAll once all
  // sources answered. Callback fires exactly once, on whichever
  // thread answers last (inline when all sources are sync).
  void QueryAllAsync(
      const CompletionQuery& query,
      std::function<void(CompletionResult)> callback) const;

 private:
  std::vector<std::shared_ptr<CompletionSource>> sources_;
};

// Static-symbol source built from a language declaration's symbols
// table: the host serves these without executing plugin code (the
// offline-fallback form). Prefix filtering is byte-prefix on label,
// same rule as core/completion FilterTieCompletions.
std::shared_ptr<CompletionSource> MakeStaticCompletionSource(
    const std::string& plugin_id, const LanguageDecl& language);

// Generic static source (host builtin .t table registers through
// this, dogfooding the same interface).
std::shared_ptr<CompletionSource> MakeStaticCompletionSource(
    const std::string& plugin_id, std::vector<std::string> language_ids,
    std::vector<CompletionItem> items);

}  // namespace tiehuxer::core::plugin
