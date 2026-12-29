// Unified .rmx content recognition. See plugin_package_kind.h.
#include "plugin_package_kind.h"

#include <filesystem>
#include <set>

#include "zip_import.h"

namespace tiehuxer::core::plugin {
namespace fs = std::filesystem;

const char* PluginPackageKindLabelZh(PluginPackageKind kind) {
  switch (kind) {
    case PluginPackageKind::TieManifest:
      return "结绳清单包（脚本/旧原生）";
    case PluginPackageKind::KitBundle:
      return "PluginKit 原生包";
    case PluginPackageKind::KitDirectory:
      return "PluginKit 目录包";
    case PluginPackageKind::Ambiguous:
      return "形态冲突包";
    case PluginPackageKind::Unknown:
      return "未知形态包";
  }
  return "未知形态包";
}

PluginPackageClassification ClassifyPluginPackage(
    const std::string& path) {
  PluginPackageClassification result;
  std::set<std::string> names;
  std::error_code ec;
  if (fs::is_directory(path, ec)) {
    const fs::path root = fs::path(path);
    for (auto it = fs::recursive_directory_iterator(root, ec);
         it != fs::recursive_directory_iterator();
         it.increment(ec)) {
      if (it->is_regular_file(ec)) {
        names.insert(
            fs::relative(it->path(), root, ec).generic_string());
      }
    }
    if (ec) {
      result.error = "读取插件包目录失败：" + path;
      return result;
    }
  } else if (fs::is_regular_file(path, ec)) {
    std::vector<ZipEntryInfo> entries;
    std::string error;
    if (!ListZipEntries(path, &entries, &error)) {
      result.error = "插件包不是合法 ZIP bundle：" + error;
      return result;
    }
    for (const ZipEntryInfo& entry : entries) {
      if (!entry.is_dir) names.insert(entry.name);
    }
  } else {
    result.error = "插件包不存在：" + path;
    return result;
  }

  const bool has_bundle = names.count("bundle.json") > 0;
  const bool has_manifest = names.count("META-INF/program.json") > 0;
  const bool has_plugin_json = names.count("plugin.json") > 0;
  bool has_targets = false;
  for (const std::string& name : names) {
    if (name.rfind("targets/", 0) == 0) {
      has_targets = true;
      break;
    }
  }

  if (has_bundle && has_manifest) {
    result.kind = PluginPackageKind::Ambiguous;
    result.error =
        "插件包同时含 bundle.json（PluginKit 原生形态）与 "
        "META-INF/program.json（结绳清单形态），形态冲突拒绝导入；"
        "统一 .rmx 按内容识别，一包只能一种形态";
    return result;
  }
  if (has_bundle) {
    if (!has_targets) {
      result.error =
          "PluginKit 原生包缺 targets/<target>/ 内容（只有 "
          "bundle.json）";
      return result;
    }
    result.kind = PluginPackageKind::KitBundle;
    return result;
  }
  if (has_manifest) {
    result.kind = PluginPackageKind::TieManifest;
    return result;
  }
  if (has_plugin_json) {
    result.kind = PluginPackageKind::KitDirectory;
    return result;
  }
  result.error =
      "无法识别插件包形态：缺 bundle.json（PluginKit 原生）也缺 "
      "META-INF/program.json（结绳清单）；统一 .rmx 按内容识别，"
      "改后缀不能转换形态";
  return result;
}

}  // namespace tiehuxer::core::plugin
