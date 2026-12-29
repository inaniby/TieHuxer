#pragma once

// 绳包 (.tlb) management core (任务线4, 2026-12-17). Pure C++, no UI
// dependency, host-tested by tests/tie_lib_tests.cpp. Format evidence
// (original APK read-only analysis) lives in research/TIE-LIB-TLB.md:
// a .tlb is a ZIP whose root lib.json carries name/description/
// project?/version/author/contact; sources live under 源代码/, native
// dependencies under 依赖库/. Original management form: install a
// picked .tlb (name conflict -> 覆盖安装/更名绳包）, list/info/delete
// in 管理绳包， 基本库不支持删除， link into the current project
// under 绳包/<name>/.
//
// Host model (2026-12-20 structure alignment, original sample):
//   global store   <storage_root>/Libs/Tiecode/{Android,Linux,Html}/
//                  <绳包名>/  (extracted .tlb, platform-split like
//                  the original; legacy <storage_root>/libs/ is
//                  copy-migrated, never deleted, read as fallback)
//   install        system file picker direct (no fixed import/
//                  export dirs; legacy import/ candidates are
//                  still scanned for one transition version)
//   project ref    <project>/绳包/<绳包名>/ with lib.json -- the
//                  directory's existence IS the reference (the
//                  original has no registry file; sample B5)
//   disabled state host-private <project>/.cache/tiehuxer-libs.json
//                  (the original has no disabled concept, so
//                  disabling must not delete the directory: a
//                  shared project opened in the original sees
//                  every present lib enabled, exactly its model.
//                  Legacy .tiecode/libs.txt is read until the
//                  first state write, then never written again)
// Builtin basic libraries are not in the user store: 安卓基本库 ships
// inside the compiler payload (stdlib-t); Linux/网页基本库 are not in
// the current payload and may be installed by the user under their
// real names.

#include <cstdint>
#include <string>
#include <vector>

namespace tiehuxer::core {

struct TieLibManifest {
  std::string name;
  std::string description;
  std::string project;  // optional in lib.json (only 安卓基本库 has it)
  std::string version;
  std::string author;
  std::string contact;
};

/// Parses lib.json text. name is required and must be a valid 绳包
/// name; the other known fields must be strings when present; unknown
/// fields are ignored (forward compatibility, original behaviour
/// unverified). Duplicate keys are rejected.
bool ParseTieLibManifest(const std::string& json_text,
                         TieLibManifest* manifest, std::string* error);

/// A 绳包 name becomes a directory name under libs/ and 绳包/, so it
/// must be a single safe path segment.
bool IsValidTieLibName(const std::string& name);

/// 安卓基本库 / Linux基本库 / 网页基本库 (the three originals) +
/// HuxerUI基本库 (HUI pure-.t rope, payload 绳包/HuxerUI基本库;
/// registered builtin but NOT loaded into a project by default --
/// referencing it materializes the copy and APK builds pass --hui).
bool IsBuiltinBasicLibName(const std::string& name);
bool IsHuiLibName(const std::string& name);

struct BuiltinTieLib {
  TieLibManifest manifest;
  bool payload_included = false;  // provided by the compiler payload
  std::string note;               // user-facing status line
};

/// The builtin libraries, original manifest values where
/// the payload carries the library （安卓）, original .tlb values for
/// the two the payload does not carry yet.
const std::vector<BuiltinTieLib>& BuiltinTieLibs();

struct InstalledTieLib {
  TieLibManifest manifest;
  std::string dir;     // <storage_root>/libs/<dir name>
  bool valid = false;  // lib.json present and parseable, name matches dir
  std::string error;   // when !valid
  int t_files = 0;     // .t files under the lib (build inputs)
  std::int64_t bytes = 0;
};

class TieLibManager {
 public:
  explicit TieLibManager(std::string storage_root);

  // Libs/Tiecode base; platform subdirs Android/Linux/Html.
  std::string libs_dir() const {
    return storage_root_ + "/Libs/Tiecode";
  }
  std::string platform_libs_dir(const std::string& platform) const {
    return libs_dir() + "/" + platform;
  }
  // Legacy pre-alignment locations (compat read / migration
  // source; retained, never deleted by migration).
  std::string legacy_libs_dir() const { return storage_root_ + "/libs"; }
  std::string import_dir() const { return storage_root_ + "/import"; }
  // Picker staging (original Cache/ form): selected files land
  // here transiently, no fixed import directory is created.
  std::string staging_dir() const {
    return storage_root_ + "/Cache/import-staging";
  }
  // Copy-migrates legacy libs/<name> into Libs/Tiecode/<platform>/
  // where absent. Idempotent, source retained. Returns copies.
  int MigrateLegacyLibs() const;
  // Installed lib directory across platform dirs + legacy, "" if
  // absent. New layout wins over the legacy copy.
  std::string FindLibDir(const std::string& name) const;

  /// Installed user 绳包， sorted by name. Directories with a broken
  /// or missing lib.json are listed as invalid (deletable, not
  /// linkable) instead of being silently hidden.
  std::vector<InstalledTieLib> ListInstalled() const;

  struct InspectResult {
    bool ok = false;
    TieLibManifest manifest;
    int files = 0;
    std::int64_t bytes = 0;
    bool name_conflict = false;     // a user lib with this name exists
    bool builtin_conflict = false;  // payload basic lib （安卓基本库）
    std::string error;
  };
  /// Validates a .tlb without installing: extension, ZIP safety,
  /// root lib.json, manifest shape.
  InspectResult InspectPackage(const std::string& tlb_path) const;

  enum class ConflictPolicy { Fail, Overwrite, Rename };
  struct InstallResult {
    bool ok = false;
    bool conflict = false;  // caller should offer 覆盖/更名 and retry
    std::string installed_name;
    std::string error;
  };
  /// Installs into libs/<name> via a staging directory (a failed
  /// install never leaves a half-extracted lib). Rename installs as
  /// "<name>（副本）" (then 副本2, ...) and rewrites lib.json's name
  /// to match. Overwriting the payload basic library name is refused
  /// even with Overwrite （基本库不支持删除/覆盖）.
  InstallResult InstallPackage(const std::string& tlb_path,
                               ConflictPolicy policy) const;

  /// Removes libs/<name>. Builtin basic library names are refused
  /// unless a user copy is actually installed under that name
  /// (Linux/网页基本库 user copies are deletable).
  bool Uninstall(const std::string& name, std::string* error) const;

  /// *.tlb candidates in import_dir(), sorted.
  std::vector<std::string> ScanImportCandidates() const;

 private:
  std::string storage_root_;
};

// ---- Project reference （工程引用） ----

struct ProjectTieLibRef {
  std::string name;
  bool enabled = true;
  bool present = false;  // 绳包/<name>/ exists on disk
};

/// References scanned from <project>/绳包/<name>/ (lib.json
/// present), merged with the disabled state and any legacy
/// libs.txt entries whose copy is missing (present=false), sorted.
std::vector<ProjectTieLibRef> ListProjectTieLibs(
    const std::string& project_path);

/// Links an installed lib into the project: copies the installed
/// lib to 绳包/<name> (existence = reference) and marks it
/// enabled. Refuses to overwrite an existing 绳包/<name> that is
/// not a lib copy (lib.json name mismatch = user directory).
bool LinkTieLibToProject(const TieLibManager& manager,
                         const std::string& project_path,
                         const std::string& name, std::string* error);

/// Removes the project copy (unlink is the explicit delete).
/// Refuses when the directory is not a lib copy (lib.json name
/// match), so a user's own folder is never deleted by mistake.
bool UnlinkTieLibFromProject(const std::string& project_path,
                             const std::string& name, std::string* error);

/// Enable/disable a referenced lib. Disabling keeps the copy on disk;
/// the build file list excludes its .t files (see
/// IsTieLibSourceExcluded). Enabling requires the copy to be present.
bool SetProjectTieLibEnabled(const std::string& project_path,
                             const std::string& name, bool enabled,
                             std::string* error);

std::vector<std::string> DisabledProjectTieLibs(
    const std::string& project_path);

/// Build file-list filter: true when file_path is a .t source the
/// build must skip because it belongs to a disabled referenced lib,
/// or to the target's builtin basic library copy
/// (绳包/安卓基本库 for APK, 绳包/Linux基本库 for Linux), which the
/// build already takes as its basic-library input — an
/// original-host project import carries that directory and would
/// otherwise duplicate the basic library classes.
bool IsTieLibSourceExcluded(const std::string& project_path,
                            const std::string& file_path, bool apk_target,
                            bool webpage_target = false);

/// Read-only 绳包 rule (user 2026-12-19): a 绳包 must not be
/// modified -- a locally edited copy only works in this project
/// environment, and anyone importing the shared project against
/// the official package cannot find the edited symbols. True when
/// `path` is the project's 绳包/ directory or anything under it.
/// The editor opens such files read-only, file operations refuse
/// them, and builds verify project copies against the official
/// source (payload / installed store / embedded SDK).
bool IsTieLibPath(const std::string& project_path,
                  const std::string& path);

/// Byte-for-byte tree comparison (same relative file set, same
/// contents); missing directories never match. Used to verify a
/// project 绳包 copy against its official source before a build
/// trusts it.
bool TieLibTreesMatch(const std::string& dir_a, const std::string& dir_b);

/// Materializes the builtin basic library into the project
/// 绳包/<安卓基本库|Linux基本库>/ (original form, user 2026-12-18:
/// builtin/installed libs live under the project 绳包/ directory and
/// a new project loads 安卓基本库.tlb by default). Copies from the
/// extracted compiler payload root (stdlib-t -> 源代码/, extra_java/,
/// extra_xml/, 依赖库/; Linux: stdlib-t-linux -> 源代码/), writes
/// lib.json and registers the reference enabled. An existing copy
/// is verified against the payload and restored when it differs
/// (绳包 read-only rule); when the payload is unavailable the
/// existing copy is kept. Returns false with *error when the
/// payload source is missing and no copy exists.
enum class BasicLibKind { Android, Linux, Webpage };
bool EnsureBuiltinBasicLib(const std::string& project_path,
                           const std::string& payload_root,
                           BasicLibKind kind, std::string* error,
                           bool* restored = nullptr);
bool EnsureBuiltinBasicLib(const std::string& project_path,
                           const std::string& payload_root,
                           bool linux_template, std::string* error);

/// Materializes the plugin SDK as a project 绳包 (user 2026-12-19:
/// a plugin project must carry its SDK in 绳包 form, or third-party
/// developers cannot see the host interfaces). Writes only
/// 绳包/插件SDK/{lib.json,源代码/宿主接口.t} from embedded content
/// (plugin_sdk_content.h) and registers the reference enabled:
/// like the 安卓/网页/Linux basic-library 绳包 it carries just
/// interface declaration sources, which completion association
/// references; documentation and examples live on the website
/// (user 2026-12-19), and stale 文档/示例/README copies from the
/// earlier layout are removed. lib.json version records
/// kPluginSdkVersion; when the recorded version differs, the
/// directory is absent, or the interface source was modified
/// (绳包 read-only rule), contents are rewritten to the host's
/// current SDK. The pack path excludes 绳包/, so the SDK never
/// ships inside the .rmx.
/// Materializes the HUI rope into the project
/// 绳包/HuxerUI基本库/ from the payload official copy
/// (<payload_root>/绳包/HuxerUI基本库/: 绳包.json + README.md +
/// 组件元数据.json + 组件目录.md + 源代码/*.t, the stage-G
/// distribution shape), writes the host lib.json beside 绳包.json
/// (project reference scanning keys on lib.json) and registers the
/// reference enabled. An existing copy is verified against the
/// official tree and restored when it differs (绳包 read-only
/// rule); when the payload copy is unavailable an existing project
/// copy is kept, otherwise it fails closed by name. Never called
/// on project open: HUI is opt-in per project (引用物化，不默认加载）.
bool EnsureHuiLib(const std::string& project_path,
                  const std::string& payload_root, std::string* error,
                  bool* restored = nullptr);

bool EnsurePluginSdkLib(const std::string& project_path,
                        std::string* error);

/// 制作绳包 (MakeShengLibMenuAction, UI-062): packs the current
/// project's library parts into a .tlb (ZIP + root lib.json, format
/// research/TIE-LIB-TLB.md §1) at out_path. Included top-level dirs,
/// when present: 源代码 (required, must hold at least one .t besides
/// the test entry), 依赖库, extra_java, extra_xml — the layout the
/// three original basic-library .tlb files use — plus root
/// 组件元数据.json / 绳包.json / README.md when present (drawn/HUI
/// rope metadata; palette discovery in the referencing project keys
/// on 组件元数据.json). 源代码/初始代码.t is the test entry only
/// and is excluded (user 2026-12-26, original behaviour: it tests
/// the rope, it does not ship). Everything else (绳包/ references,
/// build/, .tiecode/, project files) stays out, so a made package
/// never nests other libs. Symlinks are refused, like CopyTree.
/// manifest.name must be a valid 绳包 name; the other fields are
/// written verbatim (project only when non-empty, as in the
/// originals). The result round-trips through InspectPackage /
/// InstallPackage.
struct MakeTieLibResult {
  bool ok = false;
  int files = 0;  // packed files, lib.json included
  std::string tlb_path;
  std::string error;
};
MakeTieLibResult MakeTieLibPackage(const std::string& project_path,
                                   const TieLibManifest& manifest,
                                   const std::string& out_path);

}  // namespace tiehuxer::core
