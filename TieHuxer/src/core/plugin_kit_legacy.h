#pragma once

// Legacy native .rmx -> PluginKit directory package conversion
// (migration phase 2, design
// research/PLUGIN-KIT-MIGRATION-DESIGN-20261224.md §3 旧包转换 / §4
// 兼容口径). Pure core: no PluginKit headers, no app/plugin-page
// wiring; the host layer calls this, then hands the assembled
// directory package to PluginManager::InspectPackage.
//
// A legacy package is a native-tier .rmx (directory or ZIP bundle,
// META-INF/program.json, sdkVersion <= 7, entry plugin.so exporting
// tiehuxer_native_*_v1; .t-compiled plugins included). Conversion
// assembles a PluginKit directory package:
//
//   plugin.json     synthesized by BuildKitPluginJson (bridge
//                   mapping layer), execution_modes forced to
//                   worker_process (in_process never migrates)
//   plugin.so       copy of the host-shipped bridge .so named by
//                   LegacyConversionOptions::bridge_plugin_so_path
//                   (placeholder path until the bridge is built;
//                   missing/empty fails closed by name)
//   legacy.so       the original entry (manifest main) verbatim;
//                   the bridge dlopens it from BundleDirectory
//   tiehuxer.json   business declaration + provenance (below)
//   <everything else from the original package, verbatim, same
//    relative path: resources/, icons, templates, ...>
//
// META-INF/program.json itself is not carried: it becomes the
// "manifest" member of tiehuxer.json. Any other original file that
// would collide with a reserved root name (plugin.json / plugin.so
// / legacy.so / tiehuxer.json) is a named refusal, never silently
// dropped or overwritten.
//
// tiehuxer.json shape (schema 1):
//   {"schema":1, "kind":"tiehuxer-legacy-native-conversion",
//    "plugin_id":..., "manifest":{...program.json declaration,
//    install-state file/enabled stripped...},
//    "legacy":{"original_digest":<payload digest of the original
//    package, same algorithm as plugin_core inspect>,
//    "contract_fingerprint":..., "original_main":...,
//    "legacy_entry":"legacy.so", "bridge_entry":"plugin.so",
//    "sdk_version":..., "min_support":..., "target":...,
//    "execution_modes_original":[...]}}
// The package verifier checks legacy.original_digest against the
// digest the approval was bound to (design §3); approval and
// granted services are inherited, the user is not re-asked (§4).

#include <cstdint>
#include <string>
#include <vector>

#include "plugin_core.h"  // InstalledPlugin + package caps (header-only use)
#include "plugin_json.h"
#include "plugin_kit_bridge.h"
#include "plugin_manifest.h"

namespace tiehuxer::core::plugin {

struct LegacyPackageFile {
  std::string relative_path;  // package-relative, '/' separated
  std::string content;        // raw bytes
};

struct LegacyConversionOptions {
  // Host-shipped bridge .so copied in as plugin.so. Placeholder
  // path parameter for phase 2: the caller supplies wherever the
  // bridge ships; empty/missing/empty-file fails closed by name.
  std::string bridge_plugin_so_path;
  // PluginKit target; empty = manifest target. A non-empty value
  // that differs from the manifest target is refused (ABI mismatch).
  std::string target;
  // Host runtime identity (hpk abi); empty is refused downstream.
  std::string cpp_abi;
  // Optional bindings: when set, conversion fails (no output) if
  // the unpacked package does not match. Installed migration sets
  // both from the legacy registry record.
  std::string expected_plugin_id;
  std::string expected_original_digest;
};

// Payload digest over package files: SHA-256 of
// "tiehuxer-plugin-payload\n" then, per file in sorted relative
// path order, path NUL size NUL content NUL. Identical to
// PluginManager inspect, so a directory and a ZIP bundle of the
// same package (single shared top folder stripped) digest alike
// and one approval covers both. Returns "" on duplicate or unsafe
// relative paths.
std::string ComputeLegacyPayloadDigest(
    const std::vector<LegacyPackageFile>& files);
bool IsPayloadDigestHex(const std::string& digest);

struct LegacyConversionResult {
  bool ok = false;
  PluginManifest manifest;          // parsed original declaration
  std::string source_path;          // as passed in (dir or bundle)
  std::string output_dir;           // assembled directory package
  std::string original_digest;      // original payload digest
  std::string converted_digest;     // converted payload digest
  std::string contract_fingerprint;
  Json plugin_json;                 // synthesized plugin.json
  Json tiehuxer_json;               // declaration + provenance
  // Converted package files, sorted by relative path. Populated by
  // PrepareLegacyConversion; ConvertLegacyNativePackage writes
  // exactly these bytes to output_dir.
  std::vector<LegacyPackageFile> converted_files;
  std::vector<std::string> errors;    // all problems, one pass
  std::vector<std::string> warnings;  // e.g. in_process not migrated
};

// In-memory conversion core: validates the unpacked original files
// (caps mirror plugin_core inspect: file count / single-file /
// total / manifest size; manifest parse + files cross-check;
// native tier only; sdkVersion <= 7 only; entry present and ELF;
// reserved-name collisions refused), synthesizes plugin.json and
// tiehuxer.json, and assembles the converted file list.
// bridge_so_bytes is the bridge .so content (host-trusted; only
// non-empty is required here, the legacy entry must be ELF).
LegacyConversionResult PrepareLegacyConversion(
    const std::vector<LegacyPackageFile>& original_files,
    const std::string& bridge_so_bytes,
    const LegacyConversionOptions& options);

// .t direct native package (2026-12-25 unified .rmx): same
// assembled directory-package shape as the legacy conversion
// (bridge plugin.so + resources/legacy.so entry + declaration),
// but authored at pack time from a current-SDK (sdkVersion ==
// kPluginSdkVersion) native project instead of converted at
// install time from a legacy package. The declaration kind is
// "tiehuxer-declaration" (no legacy provenance -- nothing was
// converted), so install routes it as a plain PluginKit package
// and no registry entry is ever created. sdkVersion <= 7 input
// is refused by name: that is a legacy package and must keep
// its conversion provenance.
LegacyConversionResult PrepareDirectNativePackage(
    const std::vector<LegacyPackageFile>& original_files,
    const std::string& bridge_so_bytes,
    const LegacyConversionOptions& options);

// Wraps an assembled directory package (converted_files shape:
// plugin.json + plugin.so + resources/**) into PluginKit bundle
// entries: bundle.json + targets/<target>/<file>. The target
// digest in bundle.json is Lib-PluginKit's ReadPackage digest
// (SHA-256 over sorted "path\0<hex sha256 of bytes>" records for
// plugin.json, plugin.so and resources/**). Returns entries
// sorted by path, ready for WriteZipArchive as a unified .rmx;
// empty + *error on a file outside the carried set.
std::vector<LegacyPackageFile> BuildKitBundleEntries(
    const std::vector<LegacyPackageFile>& package_files,
    const std::string& plugin_id, const std::string& version,
    const std::string& target, std::string* error);

// Filesystem form: unpacks a legacy .rmx (directory or
// .rmx/.zip/.hpk bundle; ZIP caps are pre-scanned from the central
// directory before anything is inflated, traversal/symlink/
// encrypted/ZIP64 entries are rejected by the ZIP reader, CRC
// verified), reads the bridge .so, prepares, and writes the
// directory package atomically (staging sibling + rename; a failed
// conversion leaves no output and never touches the source).
// output_dir must not exist or be an empty directory, and must not
// be inside the source (or vice versa).
LegacyConversionResult ConvertLegacyNativePackage(
    const std::string& source_path, const std::string& output_dir,
    const LegacyConversionOptions& options);

struct LegacyProvenance {
  std::string plugin_id;
  std::string original_digest;
  std::string contract_fingerprint;
  std::string original_main;
  std::string legacy_entry;   // "legacy.so"
  std::string bridge_entry;   // "plugin.so"
  int sdk_version = 0;
  int min_support = 0;
  std::string target;
  PluginManifest manifest;    // declaration from tiehuxer.json
};

// Parses tiehuxer.json text (schema 1 conversion form). Returns ""
// on success, else a named error. The embedded manifest must parse
// and be a legacy native declaration matching plugin_id.
std::string ParseLegacyTieHuxerJson(const std::string& text,
                                    LegacyProvenance* out);

// Verifier-side check of an assembled converted package (design
// §3: the verifier validates the original digest recorded in
// tiehuxer.json). expected_original_digest may be empty (shape
// only) or the approval-bound digest. Returns all problems found;
// empty = pass. Also recomputes the converted payload digest into
// *converted_digest_out when non-null.
std::vector<std::string> VerifyConvertedLegacyFiles(
    const std::vector<LegacyPackageFile>& files,
    const std::string& expected_original_digest,
    LegacyProvenance* provenance_out, std::string* converted_digest_out);

// Directory form of the verifier check (reads the directory
// package; symlinks refused).
std::vector<std::string> VerifyConvertedLegacyPackageDir(
    const std::string& package_dir,
    const std::string& expected_original_digest,
    LegacyProvenance* provenance_out, std::string* converted_digest_out);

// ---- Installed legacy migration (design §3/§4) ----
//
// First launch after the migration: installed legacy native
// plugins are batch-converted from their Programs/<id>/package
// snapshot; approval, granted services, enabled state and settings
// overrides are inherited without re-approval. This section is the
// pure planning/decision logic; the host layer executes Convert
// items (ConvertLegacyNativePackage + PluginKit install) and
// reports outcomes back. Failure retention is explicit: a failed,
// blocked or unreported item keeps its legacy registry entry and
// package (rollback), never silently dropped. Stage-4 cleanup: a
// committed item (converted now, or already converted with the
// provenance digest verified) whose PluginKit package the host
// re-verified present drops the legacy registry entry and
// Programs package via PluginManager::
// RemoveConvertedLegacyNativeEntry; anything short of that
// retains legacy.

enum class LegacyMigrationAction {
  Convert,               // legacy native, ready to convert
  SkipNotLegacy,         // script/component/builtin/sdk>7: untouched
  SkipAlreadyConverted,  // verified converted package already exists
  Blocked,               // legacy native but cannot convert safely
};

struct LegacyMigrationItem {
  std::string plugin_id;
  LegacyMigrationAction action = LegacyMigrationAction::Blocked;
  std::string reason;  // named, for skip/blocked (and convert notes)
  std::vector<std::string> warnings;
  std::string source_package_dir;   // installed snapshot to convert
  std::string staging_output_dir;   // <staging_root>/<id>.converted
  std::string original_digest;      // registry digest to bind to
  std::string contract_fingerprint;
  std::vector<std::string> granted_services;  // inherited approval
  std::vector<std::string> kit_services;      // mapped contract IDs
  bool enabled = false;
  Json settings_overrides = Json::Object();
  std::int64_t settings_revision = 0;
  std::string execution_mode;  // inherited, normalized to worker
};

struct LegacyMigrationPlan {
  std::vector<LegacyMigrationItem> items;  // sorted by plugin_id
  int convert_count = 0;
  int skip_count = 0;
  int blocked_count = 0;
};

// already_converted_ids must come from verified converted packages
// (see CollectAlreadyConvertedLegacyIds), not mere presence.
// Blocked, by name: duplicate id, invalid id, missing/invalid
// registry digest, missing snapshot dir, unknown or unrequested
// granted service, unknown execution mode, settings override for
// an undeclared key or with an invalid value, empty staging root.
LegacyMigrationPlan PlanInstalledLegacyMigration(
    const std::vector<InstalledPlugin>& installed,
    const std::vector<std::string>& already_converted_ids,
    const std::string& staging_root);

// An installed plugin counts as already converted only when a
// provenance record for its id carries the exact registry digest;
// a provenance with a different digest does not count (the caller
// re-converts and the digest binding fails closed there).
std::vector<std::string> CollectAlreadyConvertedLegacyIds(
    const std::vector<InstalledPlugin>& installed,
    const std::vector<LegacyProvenance>& provenances);

struct LegacyMigrationOutcome {
  std::string plugin_id;
  bool converted_ok = false;  // conversion + PluginKit install done
  std::string converted_digest;
  std::string error;  // named failure when !converted_ok
  // Host re-read the PluginKit catalog after install (or, for an
  // already-converted item, this launch) and the package is
  // present at the current cpp_abi with the registry enabled
  // state. Cleanup requires it; the default retains legacy, so
  // an outcome that never checked the catalog cannot clean up.
  bool kit_package_present = false;
};

enum class LegacyMigrationDecisionKind {
  CommitConverted,  // PluginKit package is the live one now
  RetainLegacy,     // keep legacy registry entry + package
};

struct LegacyMigrationDecision {
  std::string plugin_id;
  LegacyMigrationDecisionKind kind = LegacyMigrationDecisionKind::RetainLegacy;
  std::string reason;
  // Rollback retention: false only on CommitConverted (stage-4
  // cleanup removes the legacy registry entry + Programs
  // package); true in every other outcome.
  bool retain_legacy_registry = true;
  bool retain_legacy_package = true;
};

// Pure outcome -> decision mapping. A Convert or
// SkipAlreadyConverted item commits (and cleans up legacy) only
// with exactly one ok outcome carrying a well-formed converted
// digest and kit_package_present verified by the host; failed,
// missing, duplicate, malformed or kit-unverified outcomes retain
// legacy by name. SkipNotLegacy (script/component/builtin/
// sdk>7), Blocked and duplicate-id items always retain legacy.
std::vector<LegacyMigrationDecision> DecideLegacyMigrationOutcomes(
    const LegacyMigrationPlan& plan,
    const std::vector<LegacyMigrationOutcome>& outcomes);

// Approval inheritance binding for one converted item: verifies the
// conversion is for this plugin, its original digest equals the
// registry digest the user approved, and the contract fingerprint
// matches; then carries granted services (mapped), enabled state
// and settings overrides across without re-approval (design §4).
struct InheritedKitApproval {
  bool ok = false;
  std::string plugin_id;
  std::string original_digest;
  std::string converted_digest;
  std::string contract_fingerprint;
  std::vector<std::string> kit_services;
  bool enabled = false;
  Json settings_overrides = Json::Object();
  std::int64_t settings_revision = 0;
  std::vector<std::string> errors;
};
InheritedKitApproval BuildInheritedKitApproval(
    const LegacyMigrationItem& item,
    const LegacyConversionResult& conversion);

}  // namespace tiehuxer::core::plugin
