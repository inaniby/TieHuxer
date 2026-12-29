#pragma once

// Lib-PluginKit migration bridge (2026-12-24, user decision to
// re-migrate; design research/PLUGIN-KIT-MIGRATION-DESIGN-20261224.md).
//
// PluginKit is the framework backbone for the native tier: package
// management, worker processes, contract binding, settings storage
// and the installed catalog. The business extension points (menu /
// page / project type / completion / build task / ...) stay host
// declarations in META-INF/program.json (new packages carry the same
// declaration as tiehuxer.json); this file is the pure mapping layer
// between that declaration and PluginKit's plugin.json / contract
// IDs. It deliberately does not include PluginKit headers so the
// mapping stays host-testable before the CMake/STL integration phase.
//
// Contract identity: host services keep their existing
// tiehuxer.host.* IDs as explicit HPK_REMOTE_CONTRACT ids, so an
// approval's granted_services list maps 1:1 to InstallOptions.services.
// Executable business points map to one contract family each;
// declaration-only points produce no PluginKit factory (the host
// renders them from the declaration, no plugin code runs).

#include <string>
#include <vector>

#include "plugin_core.h"  // InstalledPlugin + PluginSettingsView
#include "plugin_json.h"
#include "plugin_manifest.h"

namespace tiehuxer::core::plugin {

// One business extension point's PluginKit mapping. contract_point
// is the ExtensionPoint id registered with PluginManager and written
// into plugin.json extensions[].point; empty = declaration-only.
struct KitPointMapping {
  const char* business_point;  // program.json extension[].point
  const char* contract_point;  // PluginKit point id, "" if none
  const char* contract_id;     // HPK_REMOTE_CONTRACT id, "" if none
  bool executable;             // host calls plugin code for this point
};

const std::vector<KitPointMapping>& KitPointMappings();
const KitPointMapping* FindKitPointMapping(const std::string& business_point);

// Host-service contract IDs, in HostServices() order. Identical to
// the service IDs by design (see header note).
std::vector<std::string> KitServiceContractIds();

// Maps an approval's granted services to InstallOptions.services.
// Unknown service IDs are a named error, never silently dropped.
std::string MapGrantedServicesToKit(
    const std::vector<std::string>& granted_services,
    std::vector<std::string>* contract_ids_out);

struct KitPluginJsonResult {
  bool ok = false;
  Json plugin_json;               // plugin.json content when ok
  std::vector<std::string> errors;  // all problems, one pass
};

// Builds PluginKit plugin.json from a native-tier declaration.
// cpp_abi is the host runtime identity (from hpk abi / the published
// SDK); target is the package target (e.g. "android-arm64-v8a").
// Script/component manifests are refused by name: those tiers keep
// the sandbox and never enter PluginKit. Settings convert 1:1
// (boolean/integer/string/enum); an enum default outside its options
// or an integer default outside its bounds is a named error.
KitPluginJsonResult BuildKitPluginJson(const PluginManifest& manifest,
                                       const std::string& target,
                                       const std::string& cpp_abi);

// Legacy native packages (sdkVersion <= 7 .rmx with plugin.so
// exporting tiehuxer_native_*_v1, incl. .t-compiled plugins) enter
// PluginKit through the shipped bridge plugin.so, which dlopens the
// renamed legacy.so from BundleDirectory. New C++ packages built
// against the PluginKit SDK export pluginkit_query_v1 directly and
// need no bridge. The caller distinguishes by the entry symbols it
// inspected; this only classifies the declaration side.
bool IsLegacyNativeManifest(const PluginManifest& manifest);

// ---- Stage-4 declaration/settings/grants re-source ----
//
// After the legacy registry entry is cleaned up (and for new .hpk
// packages, which never had one), the business declaration must
// come from the package itself: resources/tiehuxer.json (schema 1,
// manifest = the v7 declaration object; legacy conversions carry
// kind "tiehuxer-legacy-native-conversion" + provenance, new
// packages kind "tiehuxer-declaration" or no kind). PluginKit's
// catalog is the live truth for installed/enabled/digest and its
// settings store for schema/overrides; service grants are the
// list the host passed to PluginKit at install/upgrade (the kit
// enforces them, its API does not read them back), recorded in
// the declaration snapshot below. The snapshot is a host-side
// cache of the in-package declaration text, bound to the kit
// digest it was extracted from: a digest mismatch makes it stale
// and it is refused by name, never rendered.

struct KitDeclaration {
  PluginManifest manifest;
  bool legacy_converted = false;
  std::string original_digest;  // legacy provenance, "" for new
};

// Parses resources/tiehuxer.json text. Returns "" on success.
// The manifest must be a native-tier declaration whose id matches
// plugin_id; legacy-conversion form additionally requires the
// legacy provenance shape (full provenance verification stays in
// plugin_kit_legacy's ParseLegacyTieHuxerJson).
std::string ParseKitDeclaration(const std::string& text,
                                KitDeclaration* out);

// One PluginKit catalog row plus everything the host read beside
// it (settings snapshot, declaration snapshot, recorded grants).
struct KitCatalogEntry {
  std::string id;
  std::string version;
  std::string digest;  // kit payload digest (approval binding)
  bool enabled = false;
  std::string cpp_abi;
  // plugin.json settings schema from the catalog; the declaration
  // manifest's schema (with zh titles) wins for display when a
  // declaration is present, values always come from the kit.
  std::vector<SettingDecl> settings_schema;
  bool has_settings = false;  // kit settings snapshot read ok
  Json settings_effective = Json::Object();
  Json settings_overrides = Json::Object();
  std::string settings_revision;         // opaque kit revision
  std::string settings_active_revision;  // "" while inactive
  // Declaration snapshot cache (see header note). declaration_text
  // is the verbatim tiehuxer.json; snapshot_digest is the kit
  // digest it was extracted/recorded under.
  std::string declaration_text;
  std::string snapshot_digest;
  std::string package_dir;  // resources root (templates/icons)
  // Grants recorded at install/upgrade/migration. grants_known
  // false = no record (pre-stage-4 kit install): host-service ops
  // fail closed until a reinstall/migration records them.
  bool grants_known = false;
  std::vector<std::string> granted_services;
};

// Effective installed list: registry entries merged with the kit
// catalog. Native plugins present in the catalog become
// kit-sourced (declaration from the digest-bound snapshot when
// present, else the registry declaration while it still exists;
// enabled/grants/settings from the kit). Kit-only packages with a
// valid declaration appear as installed entries; without one they
// stay catalog rows only. Script/component/builtin registry
// entries pass through untouched. Problems (stale/invalid
// declaration, id mismatch, unknown grants) are named, never
// silently dropped. Order: registry order first (kit-sourced in
// place), then kit-only entries sorted by id.
std::vector<InstalledPlugin> MergeKitDeclarations(
    const std::vector<InstalledPlugin>& registry_installed,
    const std::vector<KitCatalogEntry>& kit_catalog,
    std::vector<std::string>* problems);

// Settings view for a kit-sourced entry: schema from the
// declaration manifest when it declares settings, else the
// catalog schema; effective/overrides from the kit snapshot,
// validated against the schema (invalid values named in *error
// and replaced by defaults). revision/active_revision are 0/1
// sentinels for the saved-not-active display (kit revisions are
// opaque strings, kept on KitCatalogEntry).
PluginSettingsView KitSettingsView(const KitCatalogEntry& entry,
                                   const PluginManifest& manifest,
                                   std::string* error);

// Validate one kit-sourced setting write against the declaration
// schema before it reaches PluginKit storage (2026-12-26 audit):
// PluginKit checks type/range/enum but has no string length cap,
// so an overlong string was stored, reported saved, then dropped
// by KitSettingsView's ValidateSettingValue on read-back (UI
// silently reverted to the default). Same named errors as the
// registry path (PluginManager::SetSetting); "" means valid.
std::string ValidateKitSettingValue(const PluginManifest& manifest,
                                    const std::string& key,
                                    const Json& value);

// Effective settings JSON for call params: schema defaults plus
// the entry's overrides (kit overrides for kit-sourced entries,
// registry overrides otherwise), invalid overrides dropped.
Json EffectiveSettingsJson(const InstalledPlugin& installed);

// Declaration snapshot store: one JSON file per plugin id under
// <dir> (<id>.json, plus <id>.pending.json for a staged upgrade
// whose digest is not live yet). Save is atomic (tmp + rename).
struct KitDeclarationSnapshot {
  std::string plugin_id;
  std::string kit_digest;
  std::string version;
  std::string declaration_text;  // "" when the package declares none
  bool grants_known = false;
  std::vector<std::string> granted_services;
  std::string package_dir;  // resources root, "" if none extracted
};
std::string SaveKitDeclarationSnapshot(
    const std::string& dir, const KitDeclarationSnapshot& snapshot,
    bool pending);
std::vector<KitDeclarationSnapshot> LoadKitDeclarationSnapshots(
    const std::string& dir, std::vector<std::string>* problems);
void RemoveKitDeclarationSnapshots(const std::string& dir,
                                   const std::string& plugin_id);

// Same-id reinstall routing (2026-12-28 anchor1228 residual):
// importing / debug-running a package whose id is already
// installed. Different version upgrades in place
// (UpgradePackage). Same version + different digest (a rebuilt
// package, e.g. debug-run after editing source or a changed
// setting default) cannot use UpgradePackage (it requires a
// different version) and InstallPackage refuses
// AlreadyInstalled -- the old route fell through to that refusal
// with no named label, so the overwrite silently did not take.
// It now replaces in place (uninstall Keep-data + install +
// restore enable state, the InstallConvertedPackage precedent),
// so the new bytes really take effect while data/settings and
// enable intent survive; grants come from the new approval.
// Same version + same digest is an identical reinstall: refused
// by name instead of pretending to reinstall. Pure decision,
// host-tested; pluginkit_host::InstallInspected executes it.
enum class KitInstallRoute {
  Fresh,               // id not installed: InstallPackage
  Upgrade,             // same id, different version: UpgradePackage
  ReplaceSameVersion,  // same id+version, new digest: replace
  RefuseIdentical,     // same id+version+digest: named refusal
};

inline KitInstallRoute DecideKitInstallRoute(
    bool installed, const std::string& installed_version,
    const std::string& installed_digest,
    const std::string& pending_version,
    const std::string& pending_digest) {
  if (!installed) return KitInstallRoute::Fresh;
  if (installed_version != pending_version) {
    return KitInstallRoute::Upgrade;
  }
  if (installed_digest != pending_digest) {
    return KitInstallRoute::ReplaceSameVersion;
  }
  return KitInstallRoute::RefuseIdentical;
}

}  // namespace tiehuxer::core::plugin
