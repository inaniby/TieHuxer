#pragma once

#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace tiehuxer::core {

/// Built-in project template descriptor. The directory layout created from a
/// template mirrors the original host's assets/templates/project/android
/// structure (see reference/INVENTORY.md); exact entry-file paths are
/// calibrated against that inventory.
struct TemplateInfo {
  std::string id;
  std::string name;
  std::string description;
  std::string carrier;  // e.g. 安卓窗口 / 安卓原生窗口
};

struct ProjectInfo {
  std::string name;
  std::string path;  // absolute project directory
  std::string template_id;
  // Internal project type id ("tiecode.android" / "tiecode.web" /
  // "tiecode.linux" / "tiehuxer.plugin", or a plugin-declared id).
  // Read from project.json typeId first (original-host form,
  // cn.tiecode.* mapped to the internal ids), then project.meta;
  // empty for projects created before the field existed (kind
  // then derives from template_id).
  std::string project_type;
  std::string app_name;      // project.json app_name / meta app_name
  std::string package_name;  // project.json app_pkg / meta package_name
  std::int64_t modified_unix = 0;
  bool operator==(const ProjectInfo&) const = default;
};

struct FileNode {
  std::string name;
  std::string path;  // absolute
  bool is_dir = false;
  std::vector<FileNode> children;
  // False when children were not scanned yet (lazy 绳包 library
  // subdirectories, see ListFiles): expanding loads them on demand
  // so opening a project with the basic library materialized does
  // not walk 依赖库/extra_java/源代码 on shared storage.
  bool children_loaded = true;
};

/// Structure-drawer visibility: only host-internal entries are
/// hidden. build/ is shown like the original host (its PSFile
/// listing filters nothing but project.json; the drawer_left2
/// dump that suggested otherwise was a project with no build/
/// on disk yet, UI-049 corrected 2026-12-26).
bool TreeEntryHidden(const std::string& name);

/// Local project storage: one directory per project under
/// <root>/Projects (capital P, original-host form, 2026-12-20).
/// The pre-alignment <root>/projects is legacy: its projects are
/// copied into Projects/ once (never deleted, never overwriting
/// a same-name project), then only Projects/ is read or written
/// -- see MigrateLegacyProjectsDir. Pure C++ (std::filesystem),
/// no UI dependency, host-testable.
class ProjectStore {
 public:
  explicit ProjectStore(std::string root);

  const std::string& root() const { return root_; }
  /// <root>/Projects -- the only projects directory read/written.
  std::string projects_dir() const;
  /// <root>/projects -- pre-alignment lowercase form, copy-migrated
  /// from once and then ignored (kept on disk, never deleted).
  std::string legacy_projects_dir() const;

  /// One-time legacy copy migration (2026-12-20 Projects rename):
  /// every project directory under legacy_projects_dir() that is
  /// missing from projects_dir() is copied over; same-name
  /// projects are never overwritten and the legacy tree is never
  /// deleted. A marker file (Projects/.legacy-projects-migrated)
  /// is written on success so later scans neither re-copy (a
  /// project deleted from Projects/ must not resurrect from the
  /// retained legacy copy) nor fork new work into the old tree:
  /// after migration only Projects/ counts. No legacy directory
  /// means no marker and no work, so a legacy tree appearing
  /// later still migrates. On a case-insensitive filesystem the
  /// two names are one directory and nothing is copied.
  /// Returns projects copied, -1 on error (no marker written, so
  /// the next scan retries). Called by EnsureRoot/ListProjects.
  int MigrateLegacyProjectsDir(std::string* error) const;

  bool EnsureRoot(std::string* error) const;
  std::vector<ProjectInfo> ListProjects() const;

  /// Creates a project from a built-in template. Fails if the name is empty,
  /// contains path separators, or the project already exists.
  bool CreateProject(const std::string& name, const std::string& template_id,
                     ProjectInfo* created, std::string* error) const;
  /// Create-page form variant: 软件名称/软件包名 are recorded in
  /// project.meta (app_name/package_name) when non-empty.
  bool CreateProject(const std::string& name, const std::string& template_id,
                     const std::string& app_name,
                     const std::string& package_name, ProjectInfo* created,
                     std::string* error) const;
  /// Generic declared-type creation (2026-12-19 hardcode clear):
  /// any registered project type creates through this one path --
  /// no host whitelist of type ids. `fields` is the create form's
  /// declared fields{} verbatim (project_name/template keys are
  /// the directory/template, not recorded again); every other
  /// non-empty field is recorded in project.meta as key=value for
  /// the manager/toolchain. Builtin templates keep their entry
  /// source; a plugin template gets the generic scaffold entry,
  /// then its declared files[] copy over it (SDK v3, app layer
  /// via plugin::CopyTemplateFiles).
  bool CreateProjectDeclared(
      const std::string& name, const std::string& project_type,
      const std::string& template_id,
      const std::map<std::string, std::string>& fields,
      ProjectInfo* created, std::string* error) const;

  /// Copies projects from another store root (private -> shared storage
  /// migration, DECISIONS D-5). The source root's Projects/ wins;
  /// its legacy projects/ fills in names missing from both, so a
  /// pre-rename private store still migrates whole. Existing
  /// projects are skipped, source is never deleted. Returns
  /// number of projects copied, -1 on error.
  int MigrateProjectsFrom(const std::string& other_root, std::string* error) const;

  /// Renames a project directory (and its project.meta name). Fails if
  /// the new name is invalid or already taken.
  bool RenameProject(const std::string& project_path,
                     const std::string& new_name, std::string* new_path,
                     std::string* error) const;
  /// Deletes a project directory recursively. Only directories directly
  /// under projects_dir() are accepted.
  bool DeleteProject(const std::string& project_path,
                     std::string* error) const;

  /// Project file tree. With lazy_lib_dirs (default), directories
  /// under 绳包/<lib>/ are listed but not descended into
  /// (children_loaded=false); call again with lazy_lib_dirs=false
  /// on such a directory to load its subtree when expanded.
  FileNode ListFiles(const std::string& project_path,
                     bool lazy_lib_dirs = true) const;
  bool ReadFile(const std::string& path, std::string* content) const;
  bool WriteFile(const std::string& path, const std::string& content,
                 std::string* error) const;

  /// Creates an empty file or directory named `name` inside
  /// `parent_dir` (must be the project root or below it). New .t files
  /// get a minimal class skeleton named after the file stem.
  bool CreateEntry(const std::string& project_path,
                   const std::string& parent_dir, const std::string& name,
                   bool is_dir, std::string* created_path,
                   std::string* error) const;
  /// Renames a file/directory inside the project (not the root itself).
  bool RenameEntry(const std::string& project_path, const std::string& path,
                   const std::string& new_name, std::string* new_path,
                   std::string* error) const;
  /// Deletes a file or directory tree inside the project (not the root).
  bool DeleteEntry(const std::string& project_path, const std::string& path,
                   std::string* error) const;
  /// Import pre-check (2026-12-21 tree audit): same guards as
  /// CreateEntry (within project, 绳包 read-only, valid name) plus
  /// no silent overwrite of an existing entry. The picker copy
  /// itself stays in the UI layer.
  bool CheckImportEntry(const std::string& project_path,
                        const std::string& parent_dir,
                        const std::string& name,
                        std::string* error) const;

 private:
  std::string root_;
};

const std::vector<TemplateInfo>& BuiltinTemplates();

/// Entry source file (relative to project dir) for a template id
/// (tieapp_plugin -> "源代码/初始代码.t", same skeleton as other types).
std::string TemplateEntryFile(const std::string& template_id);

/// Project kind for the home-card icon mapping (UI-015). Derived
/// from the recorded project_type when present, else template_id.
/// Python/custom kinds have no type field yet and stay Unknown.
enum class ProjectKind { Android, Web, Linux, Unknown };
ProjectKind ResolveProjectKind(const std::string& project_type,
                               const std::string& template_id);
/// Type id recorded for a template at create time ("" if unknown).
std::string ProjectTypeForTemplate(const std::string& template_id);

/// Original-host project.json typeId for an internal project type
/// (sample 2026-12-20: tiecode.android -> cn.tiecode.android,
/// tiecode.web -> cn.tiecode.html, tiecode.linux ->
/// cn.tiecode.linux; tiehuxer.plugin and plugin-declared types
/// keep their own id -- the original has no counterpart).
std::string TypeIdForProjectType(const std::string& project_type);
/// Inverse mapping; unknown typeIds pass through verbatim so an
/// original-host project of another manager still lists by name.
std::string ProjectTypeForTypeId(const std::string& type_id);

/// Merged project metadata (2026-12-20 structure alignment):
/// project.json (original form, new + legacy field names) wins
/// for name/type/app_name/package; project.meta (host-private
/// transition file: template + declared create fields such as
/// plugin_id/sdk_version) fills the rest. Either file may be
/// absent; a broken project.json falls back to meta instead of
/// hiding the project.
struct ProjectMetaInfo {
  std::string name;
  std::string template_id;
  std::string project_type;  // internal id (see ProjectInfo)
  std::string app_name;
  std::string package_name;
  // 修改属性 page fields (original form, user 2026-12-20):
  // project.json version_code/version_name/min_sdk/target_sdk/
  // macros; defaults are the host build values (minSdk 26 /
  // targetSdk 36 red lines, never the original's 21/28).
  int version_code = 1;
  std::string version_name = "1.0";
  int min_sdk = 26;
  int target_sdk = 36;
  std::string macros;
  std::map<std::string, std::string> fields;  // project.meta verbatim
  bool has_project_json = false;
  bool has_project_meta = false;
};
ProjectMetaInfo ReadProjectMeta(const std::string& project_path);

/// Writes project.json with only the interop fields (kind/name/
/// typeId/type + app_name/app_pkg when known; android also
/// project_version/source_version, sample form). Host-private
/// fields never enter project.json. Used at create time; rename
/// updates the name in place preserving other fields.
/// 修改属性 save: upserts app_name/macros into project.json
/// preserving every other field verbatim, and dual-writes
/// app_name into project.meta when it exists. The Android-only
/// fields (app_pkg/version_code/version_name/min_sdk/
/// target_sdk + meta package_name) are written only when
/// android_properties is true (APK build target); a web/linux/
/// plugin project has no package name and must not gain one
/// (user 2026-12-26).
bool SaveProjectProperties(const std::string& project_path,
                           const ProjectMetaInfo& props,
                           bool android_properties,
                           std::string* error);

bool WriteProjectJson(const std::string& project_path,
                      const std::string& name,
                      const std::string& project_type,
                      const std::string& app_name,
                      const std::string& package_name,
                      std::string* error);

/// New-project skeleton extras the original always creates
/// (57/57 in the sample): .cache/{windows,workspace}.json and a
/// .git repository. Fail-soft: a .git that cannot be written is
/// reported in *note and never blocks project creation; an
/// existing .git/.cache file is never overwritten.
void EnsureProjectSkeleton(const std::string& project_path,
                           std::string* note);

/// Build artifact paths, original form (sample 2026-12-20):
/// build/outputs/generateApk/{debug,release}/<项目名>.apk and
/// build/outputs/generateTiePlugins/undefined/<项目名>.rmx.
/// LegacyApkOutputPath is the pre-alignment build/<项目名>.apk,
/// kept as a compatibility copy / lookup fallback, never deleted.
std::string ApkOutputPath(const std::string& project_path, bool release);
std::string LegacyApkOutputPath(const std::string& project_path);
std::string PluginRmxOutputPath(const std::string& project_path);
std::string LegacyPluginRmxOutputPath(const std::string& project_path,
                                      const std::string& plugin_id);
/// First existing APK artifact (new path, then legacy), "" if none.
std::string FindApkOutput(const std::string& project_path, bool release);

/// Theme trigger (DECISIONS D-8, revised 2026-12-17 P1 对比轮):
/// the original defaults to its own dark theme （夜间模式 on) even when
/// the system night mode is off (ORIGINAL-PAGES 设置实测）, so a fresh
/// install defaults to Dark; follow-system stays available in 软件主题.
enum class ThemeMode { FollowSystem = 0, Light = 1, Dark = 2 };

inline bool ResolveDarkTheme(ThemeMode mode, bool system_dark) {
  return mode == ThemeMode::Dark ||
         (mode == ThemeMode::FollowSystem && system_dark);
}

/// Minimal key=value settings persistence (settings.txt under root).
struct Settings {
  ThemeMode theme_mode = ThemeMode::Dark;
  bool show_line_numbers = true;
  bool symbol_bar = true;
  float editor_font_size = 14.0F;
  // Terminal font (user 2026-12-19: default 10sp, pinch to zoom,
  // persisted across sessions).
  float terminal_font_size = 10.0F;
  // Editor theme page (AdjustEditorTheme): line spacing multiplier
  // (.ref LINE_SPACING default 1.0) and font choice (0 default/mono,
  // 1 system proportional).
  float editor_line_spacing = 1.0F;
  // 0 = 默认字体 (bundled Consolas, UI-002), 1 = 系统字体.
  int editor_font = 0;
  // 编辑器主题 color overrides (UI-039 取色弹窗): slot id ->
  // "#AARRGGBB" (core/editor_theme.h); absent = .ref default.
  std::map<std::string, std::string> editor_colors;
  bool welcome_seen = false;
  // 使用须知 (activity_user_scheme) agreed on first run.
  bool scheme_seen = false;
  // 项目展示列数 (home grid columns, original default 2).
  int project_columns = 2;
  // 单机模式 toggle (original setting; no backend effect yet).
  bool standalone = false;
  // 构建/日志页 日志等级 (original sheet): 0 全部, 1 Info 及以上
  // (default, original current), 2 Warning 及以上, 3 Error 及以上.
  int build_log_level = 1;
  bool operator==(const Settings&) const = default;
};

/// True if dir can be created and a probe file written+removed there.
/// Used to decide shared-storage availability without crashing when the
/// MANAGE_EXTERNAL_STORAGE permission has not been granted yet.
bool ProbeWritableDir(const std::string& dir);

Settings LoadSettings(const std::string& root);
bool SaveSettings(const std::string& root, const Settings& settings);

}  // namespace tiehuxer::core

namespace tiehuxer::core {
/// Home card relative time, original format desc_project_modify
/// 「修改:%s前」 with 年/月/周/天/小时/分钟/秒 units.
std::string RelativeModifyText(std::int64_t modified_unix, std::int64_t now_unix);
}  // namespace tiehuxer::core
