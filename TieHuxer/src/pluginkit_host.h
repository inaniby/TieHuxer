#pragma once

// TieHuxer PluginKit host (migration phase 1+2, 2026-12-24).
//
// Lib-PluginKit is the native-tier backbone: package management,
// worker processes, contract binding, settings storage and the
// installed catalog. Business extension points stay host-declared
// (core/plugin_kit_bridge mapping); script/component/builtin tiers
// never enter PluginKit. The manager is constructed lazily on first
// use so it stays out of the cold-start path, with its profile in
// the app-private data directory.
//
// Phase 2 wires the four executable families (menu action /
// language / toolchain / build task) and the seven host services
// to the existing dispatch: CallFamily mirrors
// the deleted self-written worker call (same op names, params
// object, deadline
// and per-call NativeHostCallHandler), so the app call sites keep
// their params building, grant checks, result parsing and effect
// landing (ParseNativeEffects + land_effect) unchanged -- effects
// are still landed by the host, never by the plugin. The only
// shape change is asynchrony: PluginKit managed calls are Tasks
// and host-service callbacks run in the application task scope.
//
// Phase 3 adds the typed family contracts (sdk/
// tiehuxer_contract.h Typed* on tiehuxer.<family>.typed points)
// beside the bridge points. CallFamily prefers a plugin's typed
// factory and falls back to its bridge factory; params/result
// convert at this boundary, so call sites, effect landing and
// the per-call host-service token mechanism are unchanged for
// both shapes.

#include <huxerui/task.h>

#include <string>
#include <vector>

#include "core/plugin_kit_bridge.h"
#include "core/plugin_native_contract.h"

namespace tiehuxer::pluginkit_host {

struct KitPluginRow {
  std::string id;
  std::string version;
  std::string digest;
  bool enabled = false;
  std::string cpp_abi;
};

// Host runtime identity stamped into synthesized plugin.json
// during legacy conversion (same string sdk/cpp-abi.txt carries
// and hpk_add_plugin stamps into the bridge package). "" when
// this build has no Android runtime identity; conversion then
// fails closed by name instead of stamping a wrong identity.
std::string HostCppAbi();

// APK-staged legacy bridge .so (nativeLibraryDir sibling of the
// host library, located via dladdr so no Java round-trip is
// needed). "" when it cannot be located.
std::string BridgePluginSoPath();

// Where a converted legacy package is staged before PluginKit
// install: <data_dir>/pluginkit-legacy/<id>.converted. The
// staging copy is retained as the provenance record (tiehuxer.json
// original digest) for already-converted detection; the live
// snapshot is PluginKit's profile copy.
std::string ConvertedLegacyDir(const std::string& data_dir,
                               const std::string& plugin_id);

// Installed PluginKit catalog without activating anything. Empty
// (with *error set) when the manager cannot be constructed.
std::vector<KitPluginRow> Catalog(const std::string& data_dir,
                                  std::string* error);

// Stage-4 re-source: catalog rows enriched with the kit settings
// snapshot, the digest-bound declaration snapshot
// (resources/tiehuxer.json cached at install/migration) and the
// recorded grants. This plus the registry list feeds
// core MergeKitDeclarations; after legacy cleanup the kit side
// alone carries declaration/settings/grants/enabled.
std::vector<core::plugin::KitCatalogEntry> CatalogEntries(
    const std::string& data_dir, std::string* error);

// Effective installed list (registry merged with kit catalog).
// Problems (stale declaration, unknown grants, ...) are named in
// *problems when non-null. Empty data_dir = registry only.
std::vector<core::plugin::InstalledPlugin> EffectiveInstalled(
    const std::string& data_dir, const std::string& storage_root,
    std::vector<std::string>* problems);
bool FindEffectiveInstalled(const std::string& data_dir,
                            const std::string& storage_root,
                            const std::string& plugin_id,
                            core::plugin::InstalledPlugin* out);

// Kit settings for one installed package (schema/effective/
// overrides from PluginKit; declaration schema titles preferred
// when the merged entry carries them). SetKitSetting replaces
// one override through SetSettingsAsync with the snapshot
// revision; "" or a named error.
core::plugin::PluginSettingsView GetKitSettings(
    const std::string& data_dir, const std::string& plugin_id,
    const core::plugin::PluginManifest& manifest,
    std::string* error);
huxerui::Task<std::string> SetKitSetting(
    const std::string& data_dir, std::string plugin_id,
    const core::plugin::PluginManifest& manifest, std::string key,
    core::plugin::Json value);

// Declaration held from the last successful Inspect (new .hpk):
// display name + requested host services for the approval card's
// grant toggles. has_declaration=false when the package carries
// no resources/tiehuxer.json (catalog-row-only plugin).
struct PendingDeclaration {
  bool has_declaration = false;
  std::string plugin_id;
  std::string display_name;
  std::vector<std::string> requested_services;
};
PendingDeclaration GetPendingDeclaration();

// Inspect a .hpk/directory package. On success *summary carries
// id/version/digest for the approval card and the approval is held
// for InstallInspected; returns "" or a named error.
huxerui::Task<std::string> Inspect(const std::string& data_dir,
                                   std::string source_path,
                                   std::string* summary);

// Install the package held by the last successful Inspect, granting
// exactly granted_services (tiehuxer.host.* IDs from the approval;
// unknown IDs are a named refusal, never silently dropped). The
// no-grant overload keeps the phase-1 behaviour (no services).
// Same-id routing (DecideKitInstallRoute): a different version
// upgrades in place via UpgradePackage (data, compatible
// settings and enable state kept); same version with a
// different digest replaces in place (uninstall Keep-data +
// install + restore enable state) so a rebuilt/debug-run
// package really takes effect; same version and digest is a
// named refusal. granted_services become the replacement's
// complete grant list in every route. An in-process upgrade
// that stages for restart returns that as a named message, not
// success.
huxerui::Task<std::string> InstallInspected(
    const std::string& data_dir,
    std::vector<std::string> granted_services);
huxerui::Task<std::string> InstallInspected(const std::string& data_dir);

// Installs an already-converted legacy directory package:
// inspect, replace any installed package with the same id
// (uninstall Keep-data first -- same-version re-conversion after
// a bridge/cpp_abi change cannot use UpgradePackage), install
// granting exactly granted_services, then set the enabled state
// (PluginKit install enables; legacy installs start disabled and
// migration inherits the registry state). Returns "" or a named
// error.
huxerui::Task<std::string> InstallConvertedPackage(
    const std::string& data_dir, std::string converted_dir,
    std::vector<std::string> granted_services, bool enabled);

// Converts one legacy native package (directory or .rmx bundle)
// and installs it through InstallConvertedPackage. expected_id /
// expected_digest bind the conversion to the approval the user
// granted (empty = unbound). The registry declaration is the
// caller's to install/retain for a fresh import; the next
// MigrateInstalledLegacy run verifies the kit package present
// and cleans the legacy entry up (stage 4).
huxerui::Task<std::string> ConvertAndInstallLegacy(
    const std::string& data_dir, std::string source_path,
    std::string expected_id, std::string expected_digest,
    std::vector<std::string> granted_services, bool enabled);

// Startup batch migration of installed legacy native plugins
// (design section 3/4): plan from the registry, convert +
// install each Convert item inheriting approval/grants/enabled
// state without re-approval. Stage-4 cleanup: once the PluginKit
// package is re-verified present in the catalog (current
// cpp_abi, registry enabled state), the legacy registry entry
// and Programs package are removed, bound to the approved
// original digest; failed/blocked/unverified items retain both
// for rollback, and script/component/builtin entries are never
// touched. Already-converted packages (verified provenance
// digest + installed in PluginKit + current cpp_abi + current
// bridge bytes) skip conversion and go straight to cleanup.
// *summary receives counts and named
// failures; returns "" when nothing blocked/failed, else the
// named aggregate. Idempotent; safe to run every launch.
// With focus_id set (plugin-page enable repair), only a failure
// of that plugin itself is returned as the error: an unrelated
// broken legacy entry (e.g. its package dir was deleted) must
// not block enabling a healthy converted plugin. The summary
// still names every failure.
huxerui::Task<std::string> MigrateInstalledLegacy(
    const std::string& data_dir, const std::string& storage_root,
    std::string* summary, const std::string& focus_id = "");

// Uninstall by id (catalog digest lookup); absent id is success
// so registry/kit sync paths can call it unconditionally.
huxerui::Task<std::string> UninstallById(const std::string& data_dir,
                                         std::string plugin_id,
                                         bool delete_data);

huxerui::Task<std::string> SetEnabled(const std::string& data_dir,
                                      std::string plugin_id, bool enabled);

// Uninstall by id+digest; delete_data drops plugin data/settings.
huxerui::Task<std::string> Uninstall(const std::string& data_dir,
                                     std::string plugin_id,
                                     std::string digest, bool delete_data);

// The four executable contract families (design section 3).
enum class Family { MenuAction, Language, Toolchain, BuildTask };

// Generic family dispatch, the PluginKit counterpart of
// the old worker-pool Call:
//   op          existing op name ("menu_action" / "completion" /
//               "toolchain_build" / "build_task"), passed through;
//   params      existing params object (<=128 KiB serialized, as
//               before); class_name/tool/task_id in it select the
//               factory by plugin.json metadata (class/tool/
//               build_task_id), a sole factory needs no selector;
//   deadline_ms whole-call budget incl. queueing, passed to
//               CreateExtension (completion 300, menu default
//               5000, toolchain/build-task 10 min -- callers keep
//               passing their existing constants);
//   handler     existing per-call host handler, invoked for the
//               plugin's host-service calls during this call only,
//               on the application task scope. It keeps doing the
//               granted-subset check and effect landing; the
//               service layer additionally refuses ops that do not
//               belong to the called service contract.
// Factory selection prefers the family's typed point
// (tiehuxer.<family>.typed, named method per op: menu_action ->
// TypedMenuAction::Run, completion/diagnostics ->
// TypedLanguage::Complete/Diagnose, toolchain_build ->
// TypedToolchain::Build, build_task -> TypedBuildTask::Run) and
// falls back to the bridge point when the plugin declares no
// typed factory. A typed factory that does not match the
// selector, or an op the typed contract has no method for, is a
// named refusal -- never a silent bridge fallback. Typed
// params/result convert to/from the same JSON shapes here, so
// the return is the existing NativeCallResult shape (ok/result
// object/named error; worker_spawned=false, spawn_ms=-1 --
// PluginKit does not report spawns). result.effects[] is
// returned for the caller to parse and land, exactly as with
// the worker pool, on both shapes.
huxerui::Task<core::plugin::NativeCallResult> CallFamily(
    const std::string& data_dir, Family family, std::string plugin_id,
    std::string op, core::plugin::Json params, int deadline_ms,
    core::plugin::NativeHostCallHandler handler = {});

// Phase-1 acceptance call: menu-action factory of the plugin;
// *result receives the JSON reply. Now a thin wrapper over
// CallFamily with no host handler (host-service calls during it
// are refused by name); a typed-only plugin answers through
// TypedMenuAction::Run and the reply is its converted result.
huxerui::Task<std::string> CallMenuAction(const std::string& data_dir,
                                          std::string plugin_id,
                                          std::string op,
                                          std::string params_json,
                                          std::string* result);

}  // namespace tiehuxer::pluginkit_host
