// Builtin plugin packages. See plugin_builtin.h.
#include "plugin_builtin.h"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <sstream>

#include "plugin_sha256.h"

namespace tiehuxer::core::plugin {
namespace fs = std::filesystem;
namespace {

// The 结绳中文系列项目管理器 manifest. Declarations are exactly
// the ones the host used to hardcode (BuiltinProjectTypes in app.cpp
// + BuiltinRunConfigs in plugin_extension.cpp, removed in P3-A);
// moving them here makes the manager a plugin like any other.
const char kCnManagerManifest[] = R"JSON({
  "id": "tiehuxer.builtin.cn-manager",
  "name": "结绳中文系列项目管理器",
  "engine": "script",
  "description": "结绳中文系列项目管理器，用于支持创建结绳安卓、结绳Web、结绳Linux、结绳插件工程等类型项目以及运行打包构建等功能",
  "versionCode": 1,
  "versionName": "1.0",
  "minSupport": 3,
  "vendor": {"name": "移动IPE项目联合成员", "email": "", "url": ""},
  "main": "main.t",
  "extension": [
    {
      "point": "project.manager",
      "class": "安卓项目管理器",
      "project_type": {
        "identifier": "tiecode.android",
        "name": "结绳安卓工程",
        "category": "application",
        "icon": "host:ic_project_type_default",
        "badge": "host:ic_project_framework_app",
        "build_target": "apk_activity",
        "toolchain": "aster",
        "templates": [
          {"id": "tieapp_old_default", "name": "空工程模板", "description": ""},
          {"id": "tieapp_old_md", "name": "MD主题模板", "description": ""},
          {"id": "tieapp_new_default", "name": "新手空工程模板", "description": ""},
          {"id": "tieapp_hui_default", "name": "HUI模板", "description": "HUI 纯 .t 组件库，声明式布局，设计器可视化编辑"}
        ],
        "create_fields": [
          {"key": "template", "label": "工程模板", "kind": "template"},
          {"key": "project_name", "label": "工程名称", "kind": "text", "default": "我的应用"},
          {"key": "app_name", "label": "软件名称", "kind": "text", "default": "我的应用"},
          {"key": "package_name", "label": "软件包名", "kind": "text", "default": "我的.安卓.应用"}
        ]
      },
      "run_configs": [
        {"id": "debug", "title": "调试打包运行", "kind": "debug", "action": "build_install", "order": 0, "build_target": "apk_activity", "toolchain": "aster"},
        {"id": "release", "title": "正式打包运行", "kind": "release", "action": "build_install", "order": 10, "build_target": "apk_activity", "toolchain": "aster"},
        {"id": "designer", "title": "更新到设计器", "kind": "designer", "action": "designer", "order": 20},
        {"id": "restore-exception", "title": "还原异常信息", "kind": "custom", "action": "custom", "order": 30}
      ]
    },
    {
      "point": "project.manager",
      "class": "网页项目管理器",
      "project_type": {
        "identifier": "tiecode.web",
        "name": "结绳网页工程",
        "category": "application",
        "icon": "host:ic_project_type_default",
        "badge": "host:ic_box_blue",
        "build_target": "webpage",
        "toolchain": "aster",
        "templates": [
          {"id": "tieapp_web", "name": "网页模板", "description": ""}
        ],
        "create_fields": [
          {"key": "project_name", "label": "工程名称", "kind": "text", "default": "我的网页"},
          {"key": "web_name", "label": "网页名称", "kind": "text", "default": "我的网页"}
        ]
      },
      "run_configs": [
        {"id": "web-debug", "title": "调试运行", "kind": "debug", "action": "build_preview", "order": 0, "build_target": "webpage", "toolchain": "aster"}
      ]
    },
    {
      "point": "project.manager",
      "class": "Linux项目管理器",
      "project_type": {
        "identifier": "tiecode.linux",
        "name": "结绳Linux工程",
        "category": "console",
        "icon": "host:ic_project_type_default",
        "badge": "host:ic_project_framework_app",
        "build_target": "linux_elf",
        "toolchain": "aster",
        "templates": [
          {"id": "tieapp_linux", "name": "Linux 模板", "description": ""}
        ],
        "create_fields": [
          {"key": "project_name", "label": "工程名称", "kind": "text", "default": "我的Linux工程"}
        ]
      },
      "run_configs": [
        {"id": "linux-debug", "title": "调试构建运行", "kind": "debug", "action": "build_terminal", "order": 0, "build_target": "linux_elf", "toolchain": "aster"},
        {"id": "linux-build", "title": "构建二进制文件", "kind": "release", "action": "build_only", "order": 10, "build_target": "linux_elf", "toolchain": "aster"}
      ]
    },
    {
      "point": "project.manager",
      "class": "插件项目管理器",
      "project_type": {
        "identifier": "tiehuxer.plugin",
        "name": "结绳插件工程",
        "category": "library",
        "icon": "host:ic_project_type_default",
        "badge": "host:ic_box_blue",
        "build_target": "plugin_rmx",
        "toolchain": "aster",
        "templates": [
          {"id": "tieapp_plugin", "name": "脚本插件模板", "description": ".t 子集脚本沙箱，热重载", "category": "script", "category_name": "脚本插件"},
          {"id": "tieapp_plugin_native", "name": "原生插件模板（.t）", "description": "用 .t 写原生插件，零 C 契约模板", "category": "native", "category_name": "原生插件"}
        ],
        "create_fields": [
          {"key": "template", "label": "工程模板", "kind": "template"},
          {"key": "project_name", "label": "工程名称", "kind": "text", "default": "我的插件"},
          {"key": "plugin_id", "label": "插件标识", "kind": "text", "default": "example.my-plugin"},
          {"key": "plugin_name", "label": "插件名称", "kind": "text", "default": "我的插件"},
          {"key": "author", "label": "作者", "kind": "text", "default": "作者"}
        ]
      },
      "run_configs": [
        {"id": "plugin-debug", "title": "调试运行", "kind": "debug", "action": "plugin_dev", "order": 0, "build_target": "plugin_rmx", "toolchain": "aster"},
        {"id": "plugin-pack", "title": "打包插件", "kind": "release", "action": "plugin_pack", "order": 10, "build_target": "plugin_rmx", "toolchain": "aster"}
      ]
    }
  ],
  "services": [
    "tiehuxer.host.workspace",
    "tiehuxer.host.project",
    "tiehuxer.host.progress",
    "tiehuxer.host.diagnostics"
  ],
  "settings": [
    {"key": "dev_mode", "type": "boolean", "title_zh": "插件开发模式", "default": false}
  ]
}
)JSON";

// Entry source: the manager's declarations are data (above); its
// script entry exists so the package is a well-formed script plugin
// and can grow menu actions through the same sandbox as any plugin.
const char kCnManagerMain[] =
    "// 结绳中文系列项目管理器（内置插件）\n"
    "// 工程类型/创建字段/运行配置全部由清单声明，宿主按声明分发；\n"
    "// 本入口与第三方脚本插件走同一沙箱。\n"
    "类 插件项目管理器\n"
    "    方法 菜单动作()\n"
    "        诊断.上报信息([[插件工程]])\n"
    "    结束 方法\n"
    "结束 类\n"
    "类 安卓项目管理器\n"
    "    方法 菜单动作()\n"
    "        诊断.上报信息([[结绳安卓工程]])\n"
    "    结束 方法\n"
    "结束 类\n";

bool ReadFile(const fs::path& path, std::string* out) {
  std::ifstream in(path, std::ios::binary);
  if (!in) return false;
  std::ostringstream buffer;
  buffer << in.rdbuf();
  *out = buffer.str();
  return true;
}

}  // namespace

bool IsBuiltinPluginId(const std::string& plugin_id) {
  return plugin_id == "tiehuxer.builtin" ||
         plugin_id.rfind("tiehuxer.builtin.", 0) == 0 ||
         plugin_id.rfind("tiehuxer.builtin/", 0) == 0;
}

const std::vector<BuiltinPackageFile>& BuiltinPackageFiles() {
  static const std::vector<BuiltinPackageFile> files = {
      {kCnManagerPluginId, "META-INF/program.json", kCnManagerManifest},
      {kCnManagerPluginId, "main.t", kCnManagerMain},
  };
  return files;
}

std::string BuiltinPackageDir(const std::string& plugins_root,
                              const std::string& plugin_id) {
  return (fs::path(plugins_root) / "builtin" / plugin_id).string();
}

std::vector<InstalledPlugin> BuiltinInstalledPlugins() {
  std::vector<InstalledPlugin> out;
  // Group embedded files per plugin, parse manifest, digest bytes
  // the same way InspectDirectory does (sorted path + content).
  std::vector<std::string> ids;
  for (const BuiltinPackageFile& file : BuiltinPackageFiles()) {
    bool seen = false;
    for (const std::string& id : ids) seen = seen || id == file.plugin_id;
    if (!seen) ids.push_back(file.plugin_id);
  }
  for (const std::string& id : ids) {
    std::string manifest_text;
    std::vector<const BuiltinPackageFile*> files;
    for (const BuiltinPackageFile& file : BuiltinPackageFiles()) {
      if (file.plugin_id != id) continue;
      files.push_back(&file);
      if (file.relative_path == "META-INF/program.json")
        manifest_text = file.content;
    }
    const ManifestParseResult parsed = ParseManifest(manifest_text);
    if (!parsed.ok) continue;  // embedded manifest must parse; tests pin it
    std::sort(files.begin(), files.end(),
              [](const BuiltinPackageFile* a, const BuiltinPackageFile* b) {
                return a->relative_path < b->relative_path;
              });
    // Same payload digest as PluginManager::InspectDirectory, so
    // VerifyActivation over the materialized files matches.
    Sha256 digest;
    digest.Update(std::string("tiehuxer-plugin-payload\n"));
    for (const BuiltinPackageFile* file : files) {
      digest.Update(file->relative_path);
      digest.Update(std::string(1, '\0'));
      digest.Update(std::to_string(file->content.size()));
      digest.Update(std::string(1, '\0'));
      digest.Update(file->content);
      digest.Update(std::string(1, '\0'));
    }
    InstalledPlugin plugin;
    plugin.manifest = parsed.manifest;
    plugin.payload_digest = digest.FinalHex();
    plugin.contract_fingerprint = ContractFingerprint(parsed.manifest);
    plugin.execution_mode = DefaultExecutionMode(parsed.manifest.tier);
    plugin.granted_services = parsed.manifest.services;
    plugin.enabled = true;
    plugin.builtin = true;
    out.push_back(std::move(plugin));
  }
  return out;
}

bool EnsureBuiltinPluginFiles(const std::string& plugins_root,
                              std::string* error) {
  bool restored = false;
  for (const BuiltinPackageFile& file : BuiltinPackageFiles()) {
    const fs::path path = fs::path(BuiltinPackageDir(plugins_root,
                                                     file.plugin_id)) /
                          file.relative_path;
    std::string current;
    if (ReadFile(path, &current) && current == file.content) continue;
    std::error_code ec;
    fs::create_directories(path.parent_path(), ec);
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out) {
      if (error) *error = "内置插件恢复失败，无法写入：" + path.string();
      return restored;
    }
    out << file.content;
    if (!out) {
      if (error) *error = "内置插件恢复失败，写入中断：" + path.string();
      return restored;
    }
    restored = true;
  }
  return restored;
}

}  // namespace tiehuxer::core::plugin
