#pragma once

// Plugin core manager (THP-P0 skeleton, DESIGN §2/§5/§11): inspect ->
// approve -> install -> enable/disable/uninstall, with the contract
// fingerprint verified at inspect, install and activate, and approval
// bound to the payload digest + tier/mode + granted services.
//
// P0 has NO execution layer: enabling a plugin records intent and runs
// the activate-time verification, but no plugin code runs until
// THP-P1 (script sandbox) / THP-P2 (component) / THP-P3 (native
// worker). Capabilities report that honestly (accepted != completed
// != verified, DESIGN §2 不变式 5).
//
// On-disk layout (2026-12-20 structure alignment; the manager
// root is the storage root, e.g. /sdcard/AsterIDE):
//   Programs/<id>/program.json   installed manifest + "file"
//                                (bundle name) + "enabled" when
//                                disabled (absent = enabled) --
//                                the original-host form (sample)
//   Programs/<id>/<名称>.rmx     retained package bundle
//   Programs/<id>/package/       extracted snapshot (execution
//                                reads this, digest-verified)
//   plugins/registry.json        host-private approval state
//                                (digest/fingerprint/granted
//                                services/settings; enabled is
//                                mirrored, program.json wins)
//   plugins/data/<id>/           per-plugin writable data. NOTE:
//                                original plugin data location is
//                                unverified (audit A6, no sample);
//                                this directory is our own form,
//                                kept on uninstall unless deleted
//   plugins/builtin/<id>/        builtin materialization
//                                (auto-restored, never uninstallable)
//   plugins/dev/, dev-mode       development hot-reload slot
//   plugins/.staging/            ZIP extraction staging
// Legacy pre-alignment installs (plugins/packages/<id>/ +
// registry) copy-migrate into Programs/ on first list; the old
// tree is retained for rollback and never deleted by that
// migration. The one deletion path is the stage-4 PluginKit
// cleanup (RemoveConvertedLegacyNativeEntry) for a converted
// legacy native entry whose kit package is verified present.
//
// Package forms (real .rmx shape): a directory containing
// META-INF/program.json, or a .rmx/.zip/.hpk bundle of one (single
// shared top-level folder is stripped, same as project ZIP import).
// Old .rmx packages (engine=plugin/js, minSupport 1/2) inspect as
// explicit rejections naming the version/engine. The payload digest is over sorted relative
// paths + contents, so the directory and ZIP forms of the same package
// have the same digest and one approval covers both.

#include <cstdint>
#include <string>
#include <vector>

#include "plugin_json.h"
#include "plugin_manifest.h"

namespace tiehuxer::core::plugin {

// THP-5 governance limits (copied from APB, DESIGN §5.1).
inline constexpr std::size_t kMaxCommandParamBytes = 128 * 1024;
inline constexpr std::size_t kMaxCommandResultBytes = 220 * 1024;
inline constexpr int kDefaultDeadlineMs = 5000;
// Package safety caps for local import.
inline constexpr std::size_t kMaxPackageFiles = 512;
inline constexpr std::uint64_t kMaxPackageBytes = 64ull * 1024 * 1024;
inline constexpr std::uint64_t kMaxPackageFileBytes = 32ull * 1024 * 1024;
inline constexpr std::size_t kMaxManifestBytes = 256 * 1024;

struct InspectResult {
  bool ok = false;
  PluginManifest manifest;
  std::string payload_digest;       // SHA-256 hex over paths+contents
  std::string contract_fingerprint; // SHA-256 hex, see plugin_manifest.h
  std::string source_path;          // as passed in (dir or zip)
  bool source_is_zip = false;
  std::vector<std::string> files;   // relative paths, sorted
  std::uint64_t total_bytes = 0;
  std::vector<std::string> errors;  // all problems, one pass
  std::vector<std::string> warnings;  // unknown manifest fields etc.
};

// User approval, bound to bytes: digest + fingerprint + tier/mode +
// granted services (DESIGN §2 不变式 2). Any change needs re-approval.
struct Approval {
  std::string plugin_id;
  std::string payload_digest;
  std::string contract_fingerprint;
  Tier tier = Tier::Script;
  std::string execution_mode;
  std::vector<std::string> granted_services;
};

struct InstalledPlugin {
  PluginManifest manifest;
  std::string payload_digest;
  std::string contract_fingerprint;
  std::string execution_mode;
  std::vector<std::string> granted_services;
  bool enabled = false;
  // Builtin plugins ship inside the APK (plugin_builtin.h): always
  // enabled, never in the registry file, uninstall/disable refused,
  // package files auto-restored if deleted (THP-13).
  bool builtin = false;
  std::int64_t installed_unix = 0;
  std::string file;         // Programs/<id>/<file> bundle name
  std::string package_dir;  // extracted snapshot directory
  // Settings state (DESIGN §5.3): overrides on top of schema defaults;
  // revision bumps on every saved change, active_revision is what the
  // last successful activation saw. revision != active_revision means
  // "已保存未生效".
  Json settings_overrides = Json::Object();
  std::int64_t settings_revision = 0;
  std::int64_t settings_active_revision = 0;
  // PluginKit-sourced entry (stage-4 declaration re-source): the
  // declaration came from the package's resources/tiehuxer.json
  // snapshot bound to kit_digest, enabled/grants/settings come
  // from the PluginKit catalog, and there may be no registry
  // record at all. Registry entries keep kit_sourced=false;
  // MergeKitDeclarations (plugin_kit_bridge.h) flips it when the
  // kit catalog is the live source for a native plugin.
  bool kit_sourced = false;
  std::string kit_digest;
};

// One plugin-registered project type, for the create-project type
// dropdown: the host merges its builtin types with these (original
// host: 结绳安卓/网页/Linux + 安卓JS/Python builtin-or-plugin, Aster
// 安卓/Linux from the Aster plugin's two project.manager classes).
struct RegisteredProjectType {
  bool builtin = false;
  std::string plugin_id;
  std::string plugin_name;
  bool plugin_enabled = false;
  ProjectTypeDecl type;
  // Absolute icon path inside the installed package snapshot, ""
  // when the plugin declared no icon (host shows its default icon,
  // same fallback as the original TypeDescription null icon).
  std::string icon_path;
  // Installed package snapshot dir (template files copy from
  // package_dir/resources/... at create time, SDK v3).
  std::string package_dir;
};

// Merged project-type registry for the create-project dropdown.
// The type list is dynamic: the original host's seven entries exist
// because JS/Python/Aster plugins are installed, not because the
// host hardcodes them. The host supplies its own builtin types
// (TieHuxer: 结绳安卓/网页/Linux forms it implements itself); plugin
// types come from installed+enabled plugins' project.manager
// declarations and enter/leave the table on enable/disable/
// uninstall. Nothing plugin-provided is hardcoded here.
struct ProjectTypeRegistryEntry {
  bool builtin = false;
  ProjectTypeDecl type;
  std::string source;  // "builtin" or the providing plugin id
  std::string plugin_name;  // "" for builtin
  std::string icon_path;    // absolute, "" = host default icon
  std::string package_dir;  // snapshot dir for template copy (v3)
};
struct ProjectTypeRegistry {
  std::vector<ProjectTypeRegistryEntry> entries;  // dropdown order
  // Identifier collisions (plugin type shadowed by a builtin or an
  // earlier plugin type): excluded from entries, named here so the
  // host can surface them instead of silently picking one.
  std::vector<std::string> conflicts;
};

struct PluginSettingsView {
  bool ok = false;
  std::string error;
  std::vector<SettingDecl> schema;  // declared order = display order
  Json effective = Json::Object();  // defaults + overrides
  Json overrides = Json::Object();
  std::int64_t revision = 0;
  std::int64_t active_revision = 0;
};

struct CommandInfo {
  const char* name;
  const char* description_zh;
  const char* params_schema;  // JSON schema (subset), as text
  const char* result_schema;
  // Host service a plugin needs to invoke this command, "" for
  // host-local commands (plugin management is never callable by a
  // plugin: a plugin cannot approve or grant itself anything).
  const char* required_service;
  int deadline_ms;
  std::size_t max_param_bytes;
  std::size_t max_result_bytes;
};

// One command directory for plugin page / editor / designer / future
// CLI (DESIGN §5.1). No local back door.
const std::vector<CommandInfo>& CommandDirectory();
const CommandInfo* FindCommand(const std::string& name);

// Validates a command call against the directory: known command,
// param size cap, params is a JSON object, required fields present
// with the declared primitive types. Returns "" when valid.
std::string ValidateCommandCall(const std::string& name,
                                const std::string& params_json);

struct HostCapabilities {
  std::string host_name = "TieHuxer";
  int min_support = kHostMinSupport;
  std::string manifest_format = "META-INF/program.json";
  int contract_version = kContractVersion;
  std::string abi = "android-arm64-v8a";
  std::vector<std::string> extension_points;
  std::vector<std::string> host_services;
  // Tier execution availability in this build. P0: all unavailable
  // with reasons; install/enable bookkeeping still works.
  struct TierAvailability {
    Tier tier;
    bool execution_available;
    std::string unavailable_reason;
  };
  std::vector<TierAvailability> tiers;
  Json ToJson() const;
};

HostCapabilities Capabilities();

class PluginManager {
 public:
  explicit PluginManager(std::string root);

  const std::string& root() const { return root_; }
  std::string programs_dir() const;
  std::string legacy_dir() const;  // <root>/plugins
  std::string program_dir(const std::string& plugin_id) const;
  std::string registry_path() const;
  std::string package_dir(const std::string& plugin_id) const;
  std::string data_dir(const std::string& plugin_id) const;
  // Copy-migrates legacy plugins/packages installs into
  // Programs/ (idempotent, old tree retained). Returns count.
  int MigrateLegacyPlugins() const;

  // Inspect a package directory or .zip/.hpk bundle. Computes digest
  // and fingerprint (verification point 1 of 3). Never installs.
  InspectResult InspectPackage(const std::string& path) const;

  // Builds an approval from an inspect result. granted_services must
  // be a subset of the requested services; execution_mode "" picks
  // the tier default (native: worker_process). in_process must be
  // requested explicitly and declared in the manifest.
  bool Approve(const InspectResult& inspect,
               const std::vector<std::string>& granted_services,
               const std::string& execution_mode, Approval* approval,
               std::string* error) const;

  // Installs an approved package. Re-inspects the source and verifies
  // digest + fingerprint against the approval (verification point 2
  // of 3): bytes changed since approval => fail, re-approve.
  // Installing over an existing id is an upgrade: enabled state and
  // still-valid settings overrides are preserved, everything else
  // comes from the new approval (no silent service inheritance).
  bool InstallPackage(const InspectResult& inspect,
                      const Approval& approval, std::string* error);

  std::vector<InstalledPlugin> ListInstalled() const;

  // Project types declared by installed plugins' project.manager
  // extensions, in plugin-id then declaration order. enabled_only
  // (the dropdown form) skips disabled plugins.
  std::vector<RegisteredProjectType> ListProjectTypes(
      bool enabled_only = true) const;

  // Builtin types (host-supplied, in host order) merged with enabled
  // plugins' declared types. This is the dropdown's single source.
  ProjectTypeRegistry BuildProjectTypeRegistry(
      const std::vector<ProjectTypeDecl>& builtin_types) const;
  bool FindInstalled(const std::string& plugin_id,
                     InstalledPlugin* out) const;

  // Activate-time verification (point 3 of 3): recomputes digest and
  // fingerprint from the installed snapshot and compares with the
  // registry. Mismatch means the installed bytes changed after
  // approval ("有未批准的修改", DESIGN §6.5) and activation is
  // refused until re-approved/reinstalled.
  bool VerifyActivation(const std::string& plugin_id,
                        std::string* error) const;

  // Enable runs VerifyActivation first; on success the settings
  // active_revision catches up with revision. P0: no code executes.
  bool SetEnabled(const std::string& plugin_id, bool enabled,
                  std::string* error);

  // Removes the package snapshot and registry entry. Data directory
  // is kept unless delete_data is true (DESIGN §4.2/§5.3).
  bool UninstallPackage(const std::string& plugin_id, bool delete_data,
                        std::string* error);

  // Stage-4 PluginKit cleanup: removes one converted legacy
  // native entry (registry record + Programs/<id>/ package +
  // pre-alignment plugins/packages/<id>/ snapshot; per-plugin
  // data kept) after the host verified the PluginKit package is
  // installed. Bound to the approved original digest: refuses by
  // name, retaining everything, for a builtin/script/component/
  // sdk>7 entry, an invalid or duplicate id, a digest mismatch,
  // or a Programs program.json that disagrees with the registry
  // declaration. Transactional: package dirs are renamed aside
  // first and only deleted after the registry save succeeds; a
  // failure before that point renames them back (rollback).
  bool RemoveConvertedLegacyNativeEntry(
      const std::string& plugin_id,
      const std::string& expected_original_digest, std::string* error);

  PluginSettingsView GetSettings(const std::string& plugin_id) const;
  bool SetSetting(const std::string& plugin_id, const std::string& key,
                  const Json& value, std::string* error);

 private:
  struct Registry {
    std::vector<InstalledPlugin> plugins;
  };
  bool LoadRegistry(Registry* registry, std::string* error) const;
  bool SaveRegistry(const Registry& registry, std::string* error) const;
  InspectResult InspectDirectory(const std::string& dir,
                                 const std::string& source_path,
                                 bool source_is_zip) const;

  std::string root_;
};

// Project-type registry from an explicit installed list (the
// effective registry+PluginKit merge), so kit-sourced declarations
// enter the dropdown after the legacy registry entry is cleaned
// up. package_dir/icon come from each entry's package_dir.
ProjectTypeRegistry BuildProjectTypeRegistryFromInstalled(
    const std::vector<ProjectTypeDecl>& builtin_types,
    const std::vector<InstalledPlugin>& installed);

// Candidate packages in a directory: .rmx/.zip/.hpk files and
// subdirectories containing META-INF/program.json. Used for the
// legacy import/ compat scan (one transition version); the
// primary install path is the system file picker.
std::vector<std::string> ScanImportCandidates(const std::string& import_dir);

}  // namespace tiehuxer::core::plugin
