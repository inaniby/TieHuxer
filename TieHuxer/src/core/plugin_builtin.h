#pragma once

// Builtin plugins shipped inside the APK (THP-13, user 2026-12-18):
// the 结绳中文系列项目管理器 (安卓/网页/Linux) is a real plugin
// package -- same META-INF/program.json manifest, same registry,
// same declaration interfaces (project types / create fields / run
// configurations / build dispatch / badge) as a third-party plugin.
// The host carries no hardcoded copy of its declarations.
//
// Governance: builtin plugins cannot be uninstalled or deleted --
// the plugin page offers no such menu item at all, and
// PluginManager refuses uninstall/disable by id as a second line.
// Their package files are materialized under
// <plugins_root>/builtin/<id>/ at startup; if files were deleted or
// modified, EnsureBuiltinPluginFiles restores them byte-for-byte
// from the embedded payload (same rule as 基本库不支持删除).

#include <string>
#include <vector>

#include "plugin_core.h"

namespace tiehuxer::core::plugin {

inline constexpr const char* kCnManagerPluginId =
    "tiehuxer.builtin.cn-manager";

// True for builtin plugin ids (tiehuxer.builtin / .builtin.*).
bool IsBuiltinPluginId(const std::string& plugin_id);

// Embedded package files of every builtin plugin:
// (plugin_id, relative path, content).
struct BuiltinPackageFile {
  std::string plugin_id;
  std::string relative_path;
  std::string content;
};
const std::vector<BuiltinPackageFile>& BuiltinPackageFiles();

// Builtin plugins as installed entries (always enabled, granted
// services = declared services, digest/fingerprint computed from the
// embedded bytes). Parsed through the same manifest parser a
// third-party package goes through.
std::vector<InstalledPlugin> BuiltinInstalledPlugins();

// Materializes builtin package files under
// <plugins_root>/builtin/<id>/, restoring any missing or modified
// file. Returns true when something was (re)written.
bool EnsureBuiltinPluginFiles(const std::string& plugins_root,
                              std::string* error);

// Directory a builtin plugin's package snapshot lives in.
std::string BuiltinPackageDir(const std::string& plugins_root,
                              const std::string& plugin_id);

}  // namespace tiehuxer::core::plugin
