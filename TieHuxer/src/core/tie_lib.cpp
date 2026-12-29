#include "tie_lib.h"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <map>
#include <sstream>

#include "plugin_json.h"
#include "plugin_manifest.h"  // kPluginSdkVersion
#include "plugin_sdk_content.h"
#include "zip_import.h"

namespace tiehuxer::core {
namespace fs = std::filesystem;
namespace {

std::string ReadText(const fs::path& path) {
  std::ifstream in(path, std::ios::binary);
  if (!in) return {};
  std::ostringstream buffer;
  buffer << in.rdbuf();
  return buffer.str();
}

bool WriteText(const fs::path& path, const std::string& text) {
  std::error_code ec;
  fs::create_directories(path.parent_path(), ec);
  std::ofstream out(path, std::ios::binary | std::ios::trunc);
  if (!out) return false;
  out << text;
  return static_cast<bool>(out);
}

bool EndsWith(const std::string& text, const std::string& suffix) {
  return text.size() >= suffix.size() &&
         text.compare(text.size() - suffix.size(), suffix.size(), suffix) == 0;
}

std::string LowerAscii(std::string text) {
  for (char& c : text) {
    if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
  }
  return text;
}

void CountTree(const fs::path& root, int* t_files, std::int64_t* bytes) {
  std::error_code ec;
  for (auto it = fs::recursive_directory_iterator(root, ec);
       it != fs::recursive_directory_iterator(); it.increment(ec)) {
    if (ec) break;
    if (!it->is_regular_file(ec)) continue;
    *bytes += static_cast<std::int64_t>(it->file_size(ec));
    if (EndsWith(it->path().filename().string(), ".t")) ++*t_files;
  }
}

// Recursive copy that refuses symlinks instead of following them out
// of the lib tree.
bool CopyTree(const fs::path& from, const fs::path& to, std::string* error) {
  std::error_code ec;
  fs::create_directories(to, ec);
  for (auto it = fs::recursive_directory_iterator(from, ec);
       it != fs::recursive_directory_iterator(); it.increment(ec)) {
    if (ec) break;
    const fs::path rel = fs::relative(it->path(), from, ec);
    if (it->is_symlink(ec)) {
      *error = "绳包内含符号链接，拒绝复制：" + rel.string();
      return false;
    }
    if (it->is_directory(ec)) {
      fs::create_directories(to / rel, ec);
    } else if (it->is_regular_file(ec)) {
      fs::create_directories((to / rel).parent_path(), ec);
      fs::copy_file(it->path(), to / rel,
                    fs::copy_options::overwrite_existing, ec);
      if (ec) {
        *error = "复制失败：" + rel.string();
        return false;
      }
    }
  }
  return true;
}


// Move a staged tree into place. /sdcard FUSE refuses directory
// rename (EPERM, device 2026-12-24: HUI rope reference failed
// 落位 while staging copy had succeeded), so fall back to copy +
// remove staging. dest must not exist (callers remove/move it
// aside first). ec is cleared before rename: a stale ec from an
// earlier remove_all reported a bogus "Success" failure.
bool MoveTreeIntoPlace(const fs::path& staging, const fs::path& dest,
                       std::string* error) {
  std::error_code ec;
  fs::rename(staging, dest, ec);
  if (!ec) return true;
  std::string copy_error;
  if (!CopyTree(staging, dest, &copy_error)) {
    *error = copy_error;
    return false;
  }
  fs::remove_all(staging, ec);
  return true;
}

// Relative path -> absolute path for every regular file under root.
std::map<std::string, fs::path> TreeFiles(const fs::path& root) {
  std::map<std::string, fs::path> out;
  std::error_code ec;
  if (!fs::is_directory(root, ec)) return out;
  for (auto it = fs::recursive_directory_iterator(root, ec);
       it != fs::recursive_directory_iterator(); it.increment(ec)) {
    if (ec) break;
    if (!it->is_regular_file(ec) || it->is_symlink(ec)) continue;
    out[fs::relative(it->path(), root, ec).string()] = it->path();
  }
  return out;
}

fs::path LegacyRegistryPath(const std::string& project_path) {
  return fs::path(project_path) / ".tiecode" / "libs.txt";
}

fs::path DisabledStatePath(const std::string& project_path) {
  return fs::path(project_path) / ".cache" / "tiehuxer-libs.json";
}

// Legacy .tiecode/libs.txt entries (compat read only, never
// written again): name -> enabled.
std::vector<ProjectTieLibRef> ReadLegacyRegistry(
    const std::string& project_path) {
  std::vector<ProjectTieLibRef> refs;
  std::istringstream lines(ReadText(LegacyRegistryPath(project_path)));
  std::string line;
  while (std::getline(lines, line)) {
    if (!line.empty() && line.back() == '\r') line.pop_back();
    if (line.empty() || line.front() == '#') continue;
    bool enabled = true;
    std::string name = line;
    const std::size_t tab = line.find('\t');
    if (tab != std::string::npos) {
      enabled = line.substr(0, tab) != "0";
      name = line.substr(tab + 1);
    }
    if (!IsValidTieLibName(name)) continue;
    bool duplicate = false;
    for (auto& ref : refs) {
      if (ref.name == name) {
        ref.enabled = enabled;
        duplicate = true;
      }
    }
    if (!duplicate) refs.push_back({name, enabled, false});
  }
  return refs;
}

// Disabled set: .cache state file wins; until it exists, legacy
// libs.txt "0" entries are the disabled set (transition read).
std::vector<std::string> ReadDisabled(const std::string& project_path) {
  std::error_code ec;
  const fs::path state = DisabledStatePath(project_path);
  if (fs::is_regular_file(state, ec)) {
    std::vector<std::string> out;
    const plugin::JsonParseResult parsed =
        plugin::ParseJson(ReadText(state));
    if (parsed.ok && parsed.value.IsObject()) {
      if (const plugin::Json* disabled = parsed.value.Find("disabled")) {
        if (disabled->IsArray()) {
          for (const plugin::Json& item : disabled->array) {
            if (item.IsString() && IsValidTieLibName(item.str)) {
              out.push_back(item.str);
            }
          }
        }
      }
    }
    return out;
  }
  std::vector<std::string> out;
  for (const ProjectTieLibRef& ref : ReadLegacyRegistry(project_path)) {
    if (!ref.enabled) out.push_back(ref.name);
  }
  return out;
}

bool WriteDisabled(const std::string& project_path,
                   std::vector<std::string> disabled, std::string* error) {
  std::sort(disabled.begin(), disabled.end());
  disabled.erase(std::unique(disabled.begin(), disabled.end()),
                 disabled.end());
  plugin::Json root = plugin::Json::Object();
  plugin::Json array = plugin::Json::Array();
  for (const std::string& name : disabled) {
    array.array.push_back(plugin::Json::String(name));
  }
  root.Set("disabled", std::move(array));
  if (!WriteText(DisabledStatePath(project_path),
                 plugin::SerializeJson(root) + "\n")) {
    if (error) *error = "写入绳包停用状态失败";
    return false;
  }
  return true;
}

// Marks a lib enabled: removes it from the disabled set, writing
// state only when something changes or a legacy registry needs
// retiring (only_if_needed keeps project-open materialization
// from churning .cache on every open).
bool MarkEnabled(const std::string& project_path, const std::string& name,
                 bool only_if_needed, std::string* error) {
  std::vector<std::string> disabled = ReadDisabled(project_path);
  const auto it = std::find(disabled.begin(), disabled.end(), name);
  std::error_code ec;
  const bool legacy_present =
      fs::is_regular_file(LegacyRegistryPath(project_path), ec) &&
      !fs::is_regular_file(DisabledStatePath(project_path), ec);
  if (it == disabled.end() && (only_if_needed || !legacy_present)) {
    return true;
  }
  if (it != disabled.end()) disabled.erase(it);
  return WriteDisabled(project_path, disabled, error);
}

bool IsLibCopyDir(const fs::path& dest, const std::string& name) {
  TieLibManifest manifest;
  std::string parse_error;
  return ParseTieLibManifest(ReadText(dest / "lib.json"), &manifest,
                             &parse_error) &&
         manifest.name == name;
}

std::string PlatformForLib(const TieLibManifest& manifest) {
  if (manifest.name == "Linux基本库" ||
      manifest.project == "cn.tiecode.linux") {
    return "Linux";
  }
  if (manifest.name == "网页基本库" ||
      manifest.project == "cn.tiecode.html") {
    return "Html";
  }
  return "Android";
}

}  // namespace

bool IsTieLibPath(const std::string& project_path,
                  const std::string& path) {
  if (project_path.empty() || path.empty()) return false;
  const fs::path project = fs::path(project_path).lexically_normal();
  const fs::path target = fs::path(path).lexically_normal();
  const fs::path rel = target.lexically_relative(project);
  if (rel.empty() || *rel.begin() == "..") return false;
  return rel.begin()->string() == "绳包";
}

bool TieLibTreesMatch(const std::string& dir_a, const std::string& dir_b) {
  std::error_code ec;
  if (!fs::is_directory(dir_a, ec) || !fs::is_directory(dir_b, ec)) {
    return false;
  }
  const auto a = TreeFiles(dir_a);
  const auto b = TreeFiles(dir_b);
  if (a.size() != b.size()) return false;
  for (const auto& [rel, path_a] : a) {
    const auto it = b.find(rel);
    if (it == b.end()) return false;
    if (fs::file_size(path_a, ec) != fs::file_size(it->second, ec)) {
      return false;
    }
    if (ReadText(path_a) != ReadText(it->second)) return false;
  }
  return true;
}

bool IsValidTieLibName(const std::string& name) {
  if (name.empty() || name.size() > 100) return false;
  if (name == "." || name == ".." || name.front() == '.') return false;
  for (const unsigned char c : name) {
    if (c < 0x20 || c == '/' || c == '\\' || c == '\t' || c == ':' ||
        c == '*' || c == '?' || c == '"' || c == '<' || c == '>' ||
        c == '|') {
      return false;
    }
  }
  return true;
}

bool ParseTieLibManifest(const std::string& json_text,
                         TieLibManifest* manifest, std::string* error) {
  const plugin::JsonParseResult parsed = plugin::ParseJson(json_text);
  if (!parsed.ok) {
    *error = "非法绳包! lib.json 解析失败：" + parsed.error;
    return false;
  }
  if (!parsed.value.IsObject() || parsed.value.HasDuplicateKeys()) {
    *error = "非法绳包! lib.json 不是合法对象";
    return false;
  }
  auto field = [&](const char* key, std::string* out) {
    const plugin::Json* value = parsed.value.Find(key);
    if (!value) return true;
    if (!value->IsString()) {
      *error = std::string("非法绳包! lib.json 字段 ") + key + " 不是字符串";
      return false;
    }
    *out = value->str;
    return true;
  };
  TieLibManifest result;
  if (!field("name", &result.name) ||
      !field("description", &result.description) ||
      !field("project", &result.project) ||
      !field("version", &result.version) ||
      !field("author", &result.author) ||
      !field("contact", &result.contact)) {
    return false;
  }
  if (!IsValidTieLibName(result.name)) {
    *error = "非法绳包! lib.json 的 name 缺失或不合法：" + result.name;
    return false;
  }
  *manifest = std::move(result);
  return true;
}

bool IsHuiLibName(const std::string& name) {
  return name == "HuxerUI基本库";
}

bool IsBuiltinBasicLibName(const std::string& name) {
  return name == "安卓基本库" || name == "Linux基本库" ||
         name == "网页基本库" || IsHuiLibName(name);
}

const std::vector<BuiltinTieLib>& BuiltinTieLibs() {
  static const std::vector<BuiltinTieLib> libs = {
      {{"安卓基本库", "安卓基本库-v4.7.0", "cn.tiecode.android",
        "4.7.0-beta2", "IPE项目联合成员", "qiplat@foxmail.com"},
       true, "已内置（编译载荷 stdlib-t），基本库不支持删除"},
      {{"Linux基本库", "提供基本功能", "", "1.0.0-alpha9", "", ""},
       false, "原版自带，当前编译载荷未包含；可安装 Linux基本库.tlb 后引用"},
      {{"网页基本库", "网页运行时基本库", "", "1.0", "书契项目团队", ""},
       true, "已内置（编译载荷 stdlib-t-webpage），基本库不支持删除"},
      {{"HuxerUI基本库", "HUI 纯 .t 组件库（双载体）", "结绳.HUI",
        "0.1.0", "", ""},
       true,
       "已内置（编译载荷 绳包/HuxerUI基本库），引用到工程后构建 "
       "--hui 进包；不默认加载，基本库不支持删除"},
  };
  return libs;
}

TieLibManager::TieLibManager(std::string storage_root)
    : storage_root_(std::move(storage_root)) {}

int TieLibManager::MigrateLegacyLibs() const {
  std::error_code ec;
  const fs::path legacy = legacy_libs_dir();
  if (!fs::is_directory(legacy, ec)) return 0;
  int copied = 0;
  for (const auto& entry : fs::directory_iterator(legacy, ec)) {
    if (!entry.is_directory(ec)) continue;
    const std::string name = entry.path().filename().string();
    if (name.empty() || name.front() == '.') continue;
    if (!FindLibDir(name).empty() &&
        FindLibDir(name) != entry.path().string()) {
      continue;  // already in the new layout
    }
    TieLibManifest manifest;
    manifest.name = name;
    std::string parse_error;
    ParseTieLibManifest(ReadText(entry.path() / "lib.json"), &manifest,
                        &parse_error);
    manifest.name = name;
    const fs::path dest =
        fs::path(platform_libs_dir(PlatformForLib(manifest))) / name;
    if (fs::exists(dest, ec)) continue;
    std::string copy_error;
    if (CopyTree(entry.path(), dest, &copy_error)) {
      ++copied;  // source retained (copy migration, rollback-safe)
    } else {
      fs::remove_all(dest, ec);
    }
  }
  return copied;
}

std::string TieLibManager::FindLibDir(const std::string& name) const {
  std::error_code ec;
  for (const char* platform : {"Android", "Linux", "Html"}) {
    const fs::path dir = fs::path(platform_libs_dir(platform)) / name;
    if (fs::is_directory(dir, ec)) return dir.string();
  }
  const fs::path legacy = fs::path(legacy_libs_dir()) / name;
  if (fs::is_directory(legacy, ec)) return legacy.string();
  return {};
}

std::vector<InstalledTieLib> TieLibManager::ListInstalled() const {
  MigrateLegacyLibs();
  std::vector<InstalledTieLib> out;
  std::error_code ec;
  std::vector<fs::path> bases;
  for (const char* platform : {"Android", "Linux", "Html"}) {
    bases.push_back(platform_libs_dir(platform));
  }
  bases.push_back(legacy_libs_dir());  // compat fallback, deduped
  for (const fs::path& libs : bases) {
    if (!fs::is_directory(libs, ec)) continue;
    for (const auto& entry : fs::directory_iterator(libs, ec)) {
      if (!entry.is_directory(ec)) continue;
      const std::string dir_name = entry.path().filename().string();
      if (!dir_name.empty() && dir_name.front() == '.') continue;
      bool duplicate = false;
      for (const InstalledTieLib& seen : out) {
        duplicate = duplicate || seen.manifest.name == dir_name;
      }
      if (duplicate) continue;
      InstalledTieLib lib;
      lib.dir = entry.path().string();
      lib.manifest.name = dir_name;
      const fs::path manifest_path = entry.path() / "lib.json";
      if (!fs::exists(manifest_path, ec)) {
        lib.error = "缺少 lib.json";
      } else if (!ParseTieLibManifest(ReadText(manifest_path),
                                      &lib.manifest, &lib.error)) {
        lib.manifest.name = dir_name;
      } else if (lib.manifest.name != dir_name) {
        lib.error = "lib.json 名称与目录不一致：" + lib.manifest.name;
        lib.manifest.name = dir_name;
      } else {
        lib.valid = true;
      }
      CountTree(entry.path(), &lib.t_files, &lib.bytes);
      out.push_back(std::move(lib));
    }
  }
  std::sort(out.begin(), out.end(),
            [](const InstalledTieLib& a, const InstalledTieLib& b) {
              return a.manifest.name < b.manifest.name;
            });
  return out;
}

TieLibManager::InspectResult TieLibManager::InspectPackage(
    const std::string& tlb_path) const {
  InspectResult result;
  if (!EndsWith(LowerAscii(tlb_path), ".tlb")) {
    result.error = "非法绳包! 只接受 .tlb 文件：" +
                   fs::path(tlb_path).filename().string();
    return result;
  }
  std::vector<ZipEntryInfo> entries;
  if (!ListZipEntries(tlb_path, &entries, &result.error)) {
    result.error = "非法绳包! " + result.error;
    return result;
  }
  std::string manifest_text;
  if (!ReadZipEntry(tlb_path, "lib.json", &manifest_text, &result.error)) {
    result.error = "非法绳包! 根目录缺少 lib.json";
    return result;
  }
  if (!ParseTieLibManifest(manifest_text, &result.manifest, &result.error)) {
    return result;
  }
  for (const auto& entry : entries) {
    if (!entry.is_dir) ++result.files;
    result.bytes += static_cast<std::int64_t>(entry.plain_size);
  }
  std::error_code ec;
  result.name_conflict = !FindLibDir(result.manifest.name).empty();
  for (const auto& builtin : BuiltinTieLibs()) {
    if (builtin.payload_included &&
        builtin.manifest.name == result.manifest.name) {
      result.builtin_conflict = true;
    }
  }
  result.ok = true;
  return result;
}

TieLibManager::InstallResult TieLibManager::InstallPackage(
    const std::string& tlb_path, ConflictPolicy policy) const {
  InstallResult result;
  const InspectResult inspect = InspectPackage(tlb_path);
  if (!inspect.ok) {
    result.error = inspect.error;
    return result;
  }
  const std::string& name = inspect.manifest.name;
  std::string final_name = name;
  std::error_code ec;
  const fs::path libs = platform_libs_dir(PlatformForLib(inspect.manifest));
  fs::create_directories(libs, ec);

  if (inspect.builtin_conflict && policy != ConflictPolicy::Rename) {
    result.conflict = true;
    result.error = "绳包名称冲突！" + name +
                   " 已由编译载荷内置，基本库不支持覆盖；可更名安装";
    return result;
  }
  if (inspect.name_conflict && policy == ConflictPolicy::Fail) {
    result.conflict = true;
    result.error = "绳包名称冲突！1. 覆盖安装\n2. 更名绳包";
    return result;
  }
  if (policy == ConflictPolicy::Rename &&
      (inspect.name_conflict || inspect.builtin_conflict)) {
    final_name = name + "（副本）";
    for (int i = 2; !FindLibDir(final_name).empty(); ++i) {
      final_name = name + "（副本" + std::to_string(i) + "）";
    }
  }

  // Stage beside the store, then rename into place. Overwrite moves
  // the old copy aside first and rolls back if the rename fails.
  const fs::path staging = libs / (".staging-" + final_name);
  const fs::path replaced = libs / (".replaced-" + final_name);
  fs::remove_all(staging, ec);
  fs::remove_all(replaced, ec);
  int files = 0;
  if (!ExtractZipArchive(tlb_path, staging.string(), &files, &result.error)) {
    result.error = "安装绳包失败！" + result.error;
    return result;
  }
  if (final_name != name) {
    // Keep manifest name == directory name (ListInstalled invariant).
    const plugin::JsonParseResult parsed =
        plugin::ParseJson(ReadText(staging / "lib.json"));
    plugin::Json manifest = parsed.value;
    manifest.Set("name", plugin::Json::String(final_name));
    if (!WriteText(staging / "lib.json", plugin::SerializeJson(manifest))) {
      fs::remove_all(staging, ec);
      result.error = "安装绳包失败！改写 lib.json 失败";
      return result;
    }
  }
  const fs::path dest = libs / final_name;
  const bool had_old = fs::exists(dest, ec);
  if (had_old) {
    std::string move_error;
    if (!MoveTreeIntoPlace(dest, replaced, &move_error)) {
      fs::remove_all(staging, ec);
      result.error = "安装绳包失败！无法移开旧绳包";
      return result;
    }
    fs::remove_all(dest, ec);
  }
  {
    std::string move_error;
    if (!MoveTreeIntoPlace(staging, dest, &move_error)) {
      if (had_old) {
        std::string rollback_error;
        MoveTreeIntoPlace(replaced, dest, &rollback_error);
      }
      fs::remove_all(staging, ec);
      result.error = "安装绳包失败！无法就位新绳包";
      return result;
    }
  }
  fs::remove_all(replaced, ec);
  result.ok = true;
  result.installed_name = final_name;
  return result;
}

bool TieLibManager::Uninstall(const std::string& name,
                              std::string* error) const {
  if (!IsValidTieLibName(name)) {
    *error = "绳包名称不合法：" + name;
    return false;
  }
  std::error_code ec;
  bool removed = false;
  std::vector<fs::path> candidates;
  for (const char* platform : {"Android", "Linux", "Html"}) {
    candidates.push_back(fs::path(platform_libs_dir(platform)) / name);
  }
  // The legacy copy goes too: uninstall is the user's explicit
  // delete, and a retained legacy copy would resurrect the lib
  // in the list (migration itself never deletes).
  candidates.push_back(fs::path(legacy_libs_dir()) / name);
  for (const fs::path& dest : candidates) {
    if (!fs::is_directory(dest, ec)) continue;
    fs::remove_all(dest, ec);
    if (ec) {
      *error = "删除绳包失败：" + name;
      return false;
    }
    removed = true;
  }
  if (!removed) {
    *error = IsBuiltinBasicLibName(name)
                 ? "基本库不支持删除"
                 : "绳包未安装：" + name;
    return false;
  }
  return true;
}

std::vector<std::string> TieLibManager::ScanImportCandidates() const {
  std::vector<std::string> out;
  std::error_code ec;
  const fs::path dir = import_dir();
  if (!fs::is_directory(dir, ec)) return out;
  for (const auto& entry : fs::directory_iterator(dir, ec)) {
    if (entry.is_regular_file(ec) &&
        EndsWith(LowerAscii(entry.path().filename().string()), ".tlb")) {
      out.push_back(entry.path().string());
    }
  }
  std::sort(out.begin(), out.end());
  return out;
}

std::vector<ProjectTieLibRef> ListProjectTieLibs(
    const std::string& project_path) {
  // Reference = 绳包/<name>/ directory with lib.json (original
  // model). Disabled state and legacy registry entries merge in;
  // a legacy/state entry whose copy is missing stays listed with
  // present=false so the user can re-link or unlink it.
  const std::vector<std::string> disabled = ReadDisabled(project_path);
  auto is_disabled = [&](const std::string& name) {
    return std::find(disabled.begin(), disabled.end(), name) !=
           disabled.end();
  };
  std::vector<ProjectTieLibRef> refs;
  std::error_code ec;
  const fs::path libs_root = fs::path(project_path) / "绳包";
  if (fs::is_directory(libs_root, ec)) {
    for (const auto& entry : fs::directory_iterator(libs_root, ec)) {
      if (!entry.is_directory(ec)) continue;
      const std::string name = entry.path().filename().string();
      if (name.empty() || name.front() == '.') continue;
      if (!IsValidTieLibName(name)) continue;
      if (!fs::is_regular_file(entry.path() / "lib.json", ec)) continue;
      refs.push_back({name, !is_disabled(name), true});
    }
  }
  auto known = [&](const std::string& name) {
    return std::any_of(refs.begin(), refs.end(),
                       [&](const ProjectTieLibRef& r) {
                         return r.name == name;
                       });
  };
  for (const ProjectTieLibRef& legacy : ReadLegacyRegistry(project_path)) {
    if (known(legacy.name)) continue;
    // Once the state file exists the legacy registry is retired:
    // missing-copy legacy entries no longer resurrect.
    if (fs::is_regular_file(DisabledStatePath(project_path), ec)) break;
    refs.push_back({legacy.name, legacy.enabled, false});
  }
  for (const std::string& name : disabled) {
    if (!known(name)) refs.push_back({name, false, false});
  }
  std::sort(refs.begin(), refs.end(),
            [](const ProjectTieLibRef& a, const ProjectTieLibRef& b) {
              return a.name < b.name;
            });
  return refs;
}

bool LinkTieLibToProject(const TieLibManager& manager,
                         const std::string& project_path,
                         const std::string& name, std::string* error) {
  if (!IsValidTieLibName(name)) {
    *error = "绳包名称不合法：" + name;
    return false;
  }
  const std::string source_dir = manager.FindLibDir(name);
  TieLibManifest manifest;
  if (source_dir.empty() ||
      !ParseTieLibManifest(
          ReadText(fs::path(source_dir) / "lib.json"), &manifest, error) ||
      manifest.name != name) {
    if (error->empty()) *error = "绳包未安装或已损坏：" + name;
    return false;
  }
  const fs::path dest = fs::path(project_path) / "绳包" / name;
  std::error_code ec;
  if (fs::exists(dest, ec)) {
    if (!IsLibCopyDir(dest, name)) {
      *error = "工程绳包目录已存在且不是绳包副本，拒绝覆盖：" +
               dest.string();
      return false;
    }
    // Already linked: linking again just re-enables.
  } else if (!CopyTree(source_dir, dest, error)) {
    fs::remove_all(dest, ec);
    return false;
  }
  return MarkEnabled(project_path, name, false, error);
}

bool UnlinkTieLibFromProject(const std::string& project_path,
                             const std::string& name, std::string* error) {
  if (!IsValidTieLibName(name)) {
    *error = "绳包名称不合法：" + name;
    return false;
  }
  const fs::path dest = fs::path(project_path) / "绳包" / name;
  std::error_code ec;
  if (fs::exists(dest, ec) && !IsLibCopyDir(dest, name)) {
    *error = "该目录不是绳包副本，拒绝删除：" + dest.string();
    return false;
  }
  fs::remove_all(dest, ec);
  if (ec) {
    *error = "删除工程绳包副本失败：" + name;
    return false;
  }
  // Retire any legacy/state trace so the reference does not
  // resurrect as present=false.
  std::vector<std::string> disabled = ReadDisabled(project_path);
  disabled.erase(std::remove(disabled.begin(), disabled.end(), name),
                 disabled.end());
  return WriteDisabled(project_path, disabled, error);
}

bool SetProjectTieLibEnabled(const std::string& project_path,
                             const std::string& name, bool enabled,
                             std::string* error) {
  bool found = false;
  bool present = false;
  for (const ProjectTieLibRef& ref : ListProjectTieLibs(project_path)) {
    if (ref.name == name) {
      found = true;
      present = ref.present;
    }
  }
  if (!found) {
    *error = "绳包未引用到当前工程：" + name;
    return false;
  }
  if (enabled && !present) {
    *error = "绳包副本缺失，请重新引用：" + name;
    return false;
  }
  // Disabling never deletes the directory (original has no
  // disabled concept; the copy stays for re-enable and for
  // sharing). State lives in .cache, outside the shared tree.
  std::vector<std::string> disabled = ReadDisabled(project_path);
  disabled.erase(std::remove(disabled.begin(), disabled.end(), name),
                 disabled.end());
  if (!enabled) disabled.push_back(name);
  return WriteDisabled(project_path, disabled, error);
}

std::vector<std::string> DisabledProjectTieLibs(
    const std::string& project_path) {
  return ReadDisabled(project_path);
}

bool IsTieLibSourceExcluded(const std::string& project_path,
                            const std::string& file_path, bool apk_target,
                            bool webpage_target) {
  const fs::path project = fs::path(project_path).lexically_normal();
  const fs::path file = fs::path(file_path).lexically_normal();
  const fs::path rel = file.lexically_relative(project);
  if (rel.empty() || *rel.begin() == "..") return false;
  auto it = rel.begin();
  if (it == rel.end() || it->string() != "绳包") return false;
  ++it;
  if (it == rel.end()) return false;
  const std::string lib_name = it->string();
  if (apk_target && lib_name == "安卓基本库") return true;
  // Symmetric Linux case (2026-12-18 payload re-verify): the
  // materialized 绳包/Linux基本库/源代码 is the basic-library build
  // input (compiler.cpp picks it), so it must not also enter via
  // the project file list or every class duplicates.
  if (!apk_target && !webpage_target && lib_name == "Linux基本库")
    return true;
  if (webpage_target && lib_name == "网页基本库") return true;
  // HUI rope sources never enter the explicit file list: an
  // enabled reference builds via --hui discovery (project copy
  // first), a disabled one stays out entirely. Listing them here
  // too would duplicate every HUI class.
  if (IsHuiLibName(lib_name)) return true;
  // A rope's 源代码/初始代码.t is its test entry only (user
  // 2026-12-26: 原版制作绳包不打包初始代码，只用于测试当前
  // 绳包功能): never compile it into a referencing project,
  // even when an exported rope directory was copied straight
  // into 绳包/ without going through 制作绳包.
  {
    std::vector<std::string> parts;
    for (const auto& part : rel) parts.push_back(part.string());
    if (parts.size() == 4 && parts[2] == "源代码" &&
        parts[3] == "初始代码.t") {
      return true;
    }
  }
  for (const std::string& disabled : DisabledProjectTieLibs(project_path)) {
    if (disabled == lib_name) return true;
  }
  return false;
}

bool EnsureBuiltinBasicLib(const std::string& project_path,
                           const std::string& payload_root,
                           bool linux_template, std::string* error) {
  return EnsureBuiltinBasicLib(
      project_path, payload_root,
      linux_template ? BasicLibKind::Linux : BasicLibKind::Android,
      error);
}

bool EnsureBuiltinBasicLib(const std::string& project_path,
                           const std::string& payload_root,
                           BasicLibKind kind, std::string* error,
                           bool* restored) {
  if (restored) *restored = false;
  const bool linux_template = kind == BasicLibKind::Linux;
  const bool web_template = kind == BasicLibKind::Webpage;
  const std::string name = linux_template
                               ? "Linux基本库"
                               : web_template ? "网页基本库" : "安卓基本库";
  const fs::path dest = fs::path(project_path) / "绳包" / name;
  std::error_code ec;
  auto register_ref = [&]() {
    // Reference is the directory itself; only clear a disabled
    // mark if one exists (no .cache churn on every open).
    return MarkEnabled(project_path, name, true, error);
  };
  const fs::path payload(payload_root);
  // Payload layout == unpacked .tlb except stdlib-t[-linux] stands
  // in for 源代码/ (research/TIE-LIB-TLB.md §1).
  const std::vector<std::pair<fs::path, fs::path>> parts =
      web_template
          ? std::vector<std::pair<fs::path, fs::path>>{
                {payload / "stdlib-t-webpage", dest / "源代码"}}
          : linux_template
          ? std::vector<std::pair<fs::path, fs::path>>{
                {payload / "stdlib-t-linux", dest / "源代码"}}
          : std::vector<std::pair<fs::path, fs::path>>{
                {payload / "stdlib-t", dest / "源代码"},
                {payload / "extra_java", dest / "extra_java"},
                {payload / "extra_xml", dest / "extra_xml"},
                {payload / "依赖库", dest / "依赖库"}};
  if (!fs::is_directory(parts.front().first, ec)) {
    // No official copy to verify against: an existing project copy
    // is kept (builds still verify when the payload is present).
    if (fs::is_regular_file(dest / "lib.json", ec)) {
      return register_ref();
    }
    *error = "基本库载荷未就绪：" + parts.front().first.string();
    return false;
  }
  // 绳包 read-only rule: an existing copy must match the official
  // payload tree-for-tree, otherwise it is restored below -- a
  // locally edited basic library would otherwise define symbols
  // nobody else importing the project can resolve.
  if (fs::is_regular_file(dest / "lib.json", ec)) {
    bool matches = true;
    for (const auto& [from, to] : parts) {
      if (!fs::is_directory(from, ec)) continue;
      if (!TieLibTreesMatch(from.string(), to.string())) {
        matches = false;
        break;
      }
    }
    if (matches) return register_ref();
    if (restored) *restored = true;
  } else if (restored) {
    *restored = true;  // first materialization counts as a change
  }
  const fs::path staging = fs::path(project_path) / "绳包" /
                           (".staging-" + name);
  fs::remove_all(staging, ec);
  for (const auto& [from, to] : parts) {
    if (!fs::is_directory(from, ec)) continue;
    const fs::path staged = staging / fs::relative(to, dest, ec);
    if (!CopyTree(from, staged, error)) {
      fs::remove_all(staging, ec);
      return false;
    }
  }
  TieLibManifest manifest;
  for (const auto& builtin : BuiltinTieLibs()) {
    if (builtin.manifest.name == name) manifest = builtin.manifest;
  }
  plugin::Json json = plugin::Json::Object({});
  json.Set("name", plugin::Json::String(manifest.name));
  json.Set("description", plugin::Json::String(manifest.description));
  if (!manifest.project.empty()) {
    json.Set("project", plugin::Json::String(manifest.project));
  }
  json.Set("version", plugin::Json::String(manifest.version));
  json.Set("author", plugin::Json::String(manifest.author));
  json.Set("contact", plugin::Json::String(manifest.contact));
  if (!WriteText(staging / "lib.json", plugin::SerializeJson(json))) {
    fs::remove_all(staging, ec);
    *error = "写入基本库 lib.json 失败";
    return false;
  }
  fs::create_directories(dest.parent_path(), ec);
  fs::remove_all(dest, ec);
  if (!MoveTreeIntoPlace(staging, dest, error)) {
    fs::remove_all(staging, ec);
    *error = "基本库落位失败：" + *error;
    return false;
  }
  return register_ref();
}


bool EnsureHuiLib(const std::string& project_path,
                  const std::string& payload_root, std::string* error,
                  bool* restored) {
  if (restored) *restored = false;
  const std::string name = "HuxerUI基本库";
  const fs::path dest = fs::path(project_path) / "绳包" / name;
  const fs::path official =
      fs::path(payload_root) / "绳包" / name;
  std::error_code ec;
  auto register_ref = [&]() {
    return MarkEnabled(project_path, name, true, error);
  };
  if (!fs::is_directory(official / "源代码", ec)) {
    // No official copy to verify against: keep an existing project
    // copy (builds still verify when the payload is present).
    if (fs::is_regular_file(dest / "lib.json", ec) &&
        fs::is_directory(dest / "源代码", ec)) {
      return register_ref();
    }
    *error = "HuxerUI基本库载荷未就绪：" + official.string() +
             "（用含 HUI 绳包的载荷重新打包后自动接通）";
    return false;
  }
  // 绳包 read-only rule: the project copy must match the official
  // tree file-for-file (generated lib.json excepted); a locally
  // edited copy is restored below.
  if (fs::is_regular_file(dest / "lib.json", ec)) {
    const auto official_files = TreeFiles(official);
    const auto dest_files = TreeFiles(dest);
    bool matches = dest_files.size() == official_files.size() + 1 &&
                   dest_files.count("lib.json") == 1;
    if (matches) {
      for (const auto& [rel, path] : official_files) {
        const auto it = dest_files.find(rel);
        if (it == dest_files.end() ||
            ReadText(path) != ReadText(it->second)) {
          matches = false;
          break;
        }
      }
    }
    if (matches) return register_ref();
    if (restored) *restored = true;
  } else if (restored) {
    *restored = true;  // first materialization counts as a change
  }
  const fs::path staging =
      fs::path(project_path) / "绳包" / (".staging-" + name);
  fs::remove_all(staging, ec);
  if (!CopyTree(official, staging, error)) {
    fs::remove_all(staging, ec);
    return false;
  }
  TieLibManifest manifest;
  for (const auto& builtin : BuiltinTieLibs()) {
    if (builtin.manifest.name == name) manifest = builtin.manifest;
  }
  plugin::Json json = plugin::Json::Object({});
  json.Set("name", plugin::Json::String(manifest.name));
  json.Set("description", plugin::Json::String(manifest.description));
  if (!manifest.project.empty()) {
    json.Set("project", plugin::Json::String(manifest.project));
  }
  json.Set("version", plugin::Json::String(manifest.version));
  json.Set("author", plugin::Json::String(manifest.author));
  json.Set("contact", plugin::Json::String(manifest.contact));
  if (!WriteText(staging / "lib.json", plugin::SerializeJson(json))) {
    fs::remove_all(staging, ec);
    *error = "写入 HuxerUI基本库 lib.json 失败";
    return false;
  }
  fs::create_directories(dest.parent_path(), ec);
  fs::remove_all(dest, ec);
  if (!MoveTreeIntoPlace(staging, dest, error)) {
    fs::remove_all(staging, ec);
    *error = "HuxerUI基本库落位失败：" + *error;
    return false;
  }
  return register_ref();
}

bool EnsurePluginSdkLib(const std::string& project_path,
                        std::string* error) {
  const std::string name = "插件SDK";
  const fs::path dest = fs::path(project_path) / "绳包" / name;
  const std::string version =
      std::to_string(plugin::kPluginSdkVersion);
  std::error_code ec;
  // Only interface declaration sources ship in the 绳包 (user
  // 2026-12-19), like the 安卓/网页/Linux basic libraries:
  // completion association references 源代码/, so documentation
  // and examples (which move to the website) must not live here --
  // example code would be referenced as if it were API. Stale
  // copies from the earlier layout are removed on every ensure.
  for (const char* stale : {"文档", "示例", "README.md"}) {
    fs::remove_all(dest / stale, ec);
  }
  // Current contents already in place and unmodified （绳包
  // read-only rule: the interface source must equal the embedded
  // official copy byte-for-byte): only re-register.
  TieLibManifest existing;
  std::string parse_error;
  const bool current =
      fs::is_regular_file(dest / "lib.json", ec) &&
      ParseTieLibManifest(ReadText(dest / "lib.json"), &existing,
                          &parse_error) &&
      existing.name == name && existing.version == version &&
      ReadText(dest / "源代码" / "宿主接口.t") ==
          kPluginSdkHostInterface &&
      ReadText(dest / "源代码" / "原生接口.t") ==
          kPluginSdkNativeInterface &&
      TreeFiles(dest / "源代码").size() == 2;
  if (!current) {
    // Rewrite from scratch so added/edited files cannot linger.
    // Two declaration files: 宿主接口.t (script tier, subset
    // compilable) + 原生接口.t (.t native typed API declarations
    // for completion; the compiler shim synthesises the real
    // classes, this file never builds).
    fs::remove_all(dest, ec);
    if (!WriteText(dest / "源代码" / "宿主接口.t",
                   kPluginSdkHostInterface) ||
        !WriteText(dest / "源代码" / "原生接口.t",
                   kPluginSdkNativeInterface)) {
      *error = "写入插件SDK绳包失败：" +
               (dest / "源代码" / "宿主接口.t").string();
      return false;
    }
    plugin::Json json = plugin::Json::Object({});
    json.Set("name", plugin::Json::String(name));
    json.Set("description",
             plugin::Json::String(
                 "插件开发 SDK：宿主接口声明（随宿主 sdkVersion "
                 "迭代，打开工程自动更新；文档与示例见官网）"));
    json.Set("version", plugin::Json::String(version));
    json.Set("author", plugin::Json::String("TieHuxer"));
    json.Set("contact", plugin::Json::String(""));
    if (!WriteText(dest / "lib.json", plugin::SerializeJson(json))) {
      *error = "写入插件SDK lib.json 失败";
      return false;
    }
  }
  return MarkEnabled(project_path, name, true, error);
}

MakeTieLibResult MakeTieLibPackage(const std::string& project_path,
                                   const TieLibManifest& manifest,
                                   const std::string& out_path) {
  MakeTieLibResult result;
  result.tlb_path = out_path;
  if (!IsValidTieLibName(manifest.name)) {
    result.error = "绳包制作失败：绳包名称不合法：" + manifest.name;
    return result;
  }
  const fs::path root = fs::path(project_path).lexically_normal();
  std::error_code ec;
  if (!fs::is_directory(root / "源代码", ec)) {
    result.error = "绳包制作失败：工程缺少源代码目录";
    return result;
  }
  std::vector<std::pair<std::string, std::string>> entries;
  int t_files = 0;
  for (const char* part : {"源代码", "依赖库", "extra_java", "extra_xml"}) {
    const fs::path dir = root / part;
    if (!fs::is_directory(dir, ec)) continue;
    std::vector<std::pair<std::string, std::string>> part_entries;
    for (auto it = fs::recursive_directory_iterator(dir, ec);
         it != fs::recursive_directory_iterator(); it.increment(ec)) {
      if (ec) break;
      const fs::path rel = fs::relative(it->path(), root, ec);
      if (it->is_symlink(ec)) {
        result.error =
            "绳包制作失败：含符号链接，拒绝打包：" + rel.string();
        return result;
      }
      if (it->is_directory(ec)) {
        part_entries.push_back({rel.generic_string() + "/", {}});
      } else if (it->is_regular_file(ec)) {
        // 源代码/初始代码.t is the test entry only and never
        // ships in the .tlb (user 2026-12-26, original behaviour).
        if (rel.generic_string() == "源代码/初始代码.t") continue;
        std::ifstream in(it->path(), std::ios::binary);
        std::ostringstream buffer;
        buffer << in.rdbuf();
        if (!in && !in.eof()) {
          result.error = "绳包制作失败：读取失败：" + rel.string();
          return result;
        }
        part_entries.push_back({rel.generic_string(), buffer.str()});
        if (EndsWith(it->path().filename().string(), ".t")) ++t_files;
      }
    }
    std::sort(part_entries.begin(), part_entries.end(),
              [](const auto& a, const auto& b) { return a.first < b.first; });
    entries.insert(entries.end(), part_entries.begin(), part_entries.end());
  }
  if (t_files == 0) {
    result.error = "绳包制作失败：源代码里没有 .t 文件（初始代码.t 是测试入口，不打包）";
    return result;
  }
  // Root metadata a drawn/HUI-style rope carries beside lib.json
  // （组件元数据.json drives designer palette discovery in the
  // referencing project, 绳包.json is its file manifest): pack
  // them when present so the made .tlb imports whole. Original
  // basic-library .tlb files carry none of these; absent = absent.
  for (const char* name : {"组件元数据.json", "绳包.json", "README.md"}) {
    const fs::path file = root / name;
    std::error_code file_ec;
    if (!fs::is_regular_file(file, file_ec)) continue;
    if (fs::is_symlink(file, file_ec)) {
      result.error =
          std::string("绳包制作失败：含符号链接，拒绝打包：") + name;
      return result;
    }
    std::ifstream in(file, std::ios::binary);
    std::ostringstream buffer;
    buffer << in.rdbuf();
    if (!in && !in.eof()) {
      result.error = std::string("绳包制作失败：读取失败：") + name;
      return result;
    }
    entries.push_back({name, buffer.str()});
  }
  plugin::Json json = plugin::Json::Object({});
  json.Set("name", plugin::Json::String(manifest.name));
  json.Set("description", plugin::Json::String(manifest.description));
  if (!manifest.project.empty()) {
    json.Set("project", plugin::Json::String(manifest.project));
  }
  json.Set("version", plugin::Json::String(manifest.version));
  json.Set("author", plugin::Json::String(manifest.author));
  json.Set("contact", plugin::Json::String(manifest.contact));
  entries.insert(entries.begin(),
                 {"lib.json", plugin::SerializeJson(json)});
  if (!WriteZipArchive(out_path, entries, &result.error)) {
    result.error = "绳包制作失败：" + result.error;
    return result;
  }
  result.files = 0;
  for (const auto& [name, data] : entries) {
    if (name.empty() || name.back() != '/') ++result.files;
  }
  result.ok = true;
  return result;
}

}  // namespace tiehuxer::core
