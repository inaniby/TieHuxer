#include "project_store.h"

#include "plugin_manifest.h"  // kPluginSdkVersion (header-only constant)
#include "tie_lib.h"          // IsTieLibPath (绳包 read-only rule)

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace tiehuxer::core {
namespace fs = std::filesystem;
namespace {

// Entry source mirroring the original android template's hello entry
// (申请所有权限 + 弹出提示), written with [[...]] long-text form.
const char* kEntrySource =
    "类 启动窗口 : 窗口\n"
    "    事件 启动窗口:创建完毕()\n"
    "        申请所有权限()\n"
    "        弹出提示([[你好，结绳！]])\n"
    "    结束 事件\n"
    "结束 类\n";

// MD theme template entry, mirroring the original
// tieapp_old_md.zip initial code (402 B, verified from the host
// APK assets 2026-12-20): @全局主题 + 主题资源 field with MD theme
// annotations. Strings use [[...]] long-text form. Theme
// color follows the Huxer Design primary #1763EB (compiler
// line 2026-12-25: the old #2196f3 read as pale blue next to
// the HUI default), matching the designer preview fallback.
const char* kMdEntrySource =
    "@全局主题([[Blue]])\n"
    "类 启动窗口 : 窗口\n"
    "    事件 启动窗口:创建完毕()\n"
    "        申请所有权限()\n"
    "        弹出提示([[你好，结绳！]])\n"
    "    结束 事件\n"
    "\n"
    "    @主题配置.主题类型(主题类型.MD亮主题_暗色标题栏)\n"
    "    @主题配置.主题色([[#1763eb]])\n"
    "    @主题配置.强调色([[#1763eb]])\n"
    "    @主题配置.按钮背景色([[#1763eb]])\n"
    "    变量 蓝色主题 : 主题资源 = [[Blue]]\n"
    "结束 类\n";

// New-user template entry, mirroring the original
// tieapp_new_default.zip initial code (1,187 B): same hello entry
// plus the beginner guidance comments.
const char* kNewUserEntrySource =
    "类 启动窗口 : 窗口\n"
    "    /*\n"
    "    如何快速上手？\n"
    "    1.长按本编辑器菜单，进入布局设计，设计当前窗口布局\n"
    "    2.设计完毕后，在本窗口的生成的布局组件变量处长按，\n"
    "            点击添加事件，添加对应组件的事件，在事件中编写代码即可\n"
    "            比如长按按钮1变量定义处，则添加按钮1的事件\n"
    "                长按按钮2变量定义处，则添加按钮2事件\n"
    "                长按窗口处，则添加窗口事件\n"
    "    */\n"
    "    事件 启动窗口:创建完毕()\n"
    "        /*\n"
    "        从安卓6起，应用必须要动态申请权限\n"
    "        直接使用\"申请所有权限\"，即可动态申请本软件的所有普通权限\n"
    "        注意：特殊权限需要额外申请(此为安卓系统特性)\n"
    "        比如在安卓10以上访问外部目录需要申请文件管理权限\n"
    "        提示：结绳构建的应用权限全部自动化配置\n"
    "        一般情况下，用户无需额外配置权限\n"
    "        如果你的应用未使用任何需要权限的操作，可能看不到该申请权限生效\n"
    "        待你完善应用之后，涉及到了一些需要权限的操作，即可看到该申请权限生效\n"
    "        */\n"
    "        申请所有权限()\n"
    "        弹出提示([[你好，结绳！]])\n"
    "    结束 事件\n"
    "结束 类\n";

// HUI template entry (user 2026-12-24): HUI 纯 .t 组件库做进
// 结绳安卓工程模板。声明式布局示例，设计器双注册表可直接
// 可视化编辑（面板 48 组件）；创建即引用 HuxerUI基本库
// (app.cpp open materializes it for this template).
const char* kHuiEntrySource =
    "类 启动窗口 : HUI窗口\n"
    "    @组件配置({间距 = 16, 内边距 = 24}, 根布局 = 真)\n"
    "    变量 主布局 : 纵向布局\n"
    "\n"
    "    @组件配置({文本 = [[你好，HUI！]], 字号 = 28, "
    "标识 = [[hui.title]]}, 父布局 = 主布局)\n"
    "    变量 标题文本 : 文本组件\n"
    "\n"
    "    @组件配置({文本 = [[纯 .t 组件库，声明式布局，"
    "长按菜单进入布局设计可视化编辑。]], 字号 = 15}, "
    "父布局 = 主布局)\n"
    "    变量 说明文本 : 文本组件\n"
    "\n"
    "    @组件配置({标签 = [[名字]], "
    "提示文本 = [[输入你的名字]], 标识 = [[hui.name]]}, "
    "父布局 = 主布局)\n"
    "    变量 名字输入框 : 输入框\n"
    "\n"
    "    @组件配置({文本 = [[开关示例]], 选中 = 假, "
    "标识 = [[hui.switch]]}, 父布局 = 主布局)\n"
    "    变量 示例开关 : 开关组件\n"
    "\n"
    "    @组件配置({文本 = [[点我]], "
    "标识 = [[hui.button]]}, 父布局 = 主布局)\n"
    "    变量 点击按钮 : 按钮组件\n"
    "\n"
    "    @组件配置({文本 = [[点击次数：0]], 字号 = 15, "
    "标识 = [[hui.count]]}, 父布局 = 主布局)\n"
    "    变量 计数文本 : 文本组件\n"
    "\n"
    "    变量 次数 : 整数 = 0\n"
    "\n"
    "    事件 点击按钮:被单击()\n"
    "        次数 = 次数 + 1\n"
    "        计数文本.文本 = [[点击次数：]] + 次数.到文本()\n"
    "    结束 事件\n"
    "结束 类\n";
const char* kHuiGitignore =
    ".cache\n.tiecode\n/build\n/绳包/安卓基本库\n/绳包/HuxerUI基本库\n";

const char* kGitignore = ".cache\n.tiecode\n/build\n/绳包/安卓基本库\n";

// Linux template entry (INVENTORY §3: 类 启动类 + 启动方法 +
// 控制台.输出), [[...]] long-text form.
const char* kLinuxEntrySource =
    "类 启动类\n"
    "    方法 启动方法()\n"
    "        控制台.输出([[你好，结绳！]])\n"
    "    结束 方法\n"
    "结束 类\n";
const char* kLinuxGitignore = ".cache\n.tiecode\n/build\n/绳包/Linux基本库\n";

// Webpage template entry (original webpage_default.zip form,
// verified 2026-12-18 from host APK assets): 启动页 : 网页 with
// @布局配置 fields. Original .gitignore says /绳包/安卓基本库
// (upstream copy-paste); ours names 网页基本库.
const char* kWebEntrySource =
    "类 启动页 : 网页\n"
    "\n"
    "    @布局配置([[根布局=真,布局方向=\"横向\"]])\n"
    "    变量 弹性布局1 : 弹性布局\n"
    "    @布局配置([[父布局=弹性布局1,内容=\"测试\"]])\n"
    "    变量 按钮1 : 按钮\n"
    "    @布局配置([[父布局=弹性布局1,内容=\"测试2\"]])\n"
    "    变量 按钮2 : 按钮\n"
    "\n"
    "    事件 启动页:创建完毕()\n"
    "\n"
    "    结束 事件\n"
    "\n"
    "结束 类\n";
const char* kWebGitignore = ".cache\n.tiecode\n/build\n/绳包/网页基本库\n";

// Generic scaffold for a plugin-declared template the host has no
// builtin entry source for: the project still creates, opens and
// records its declared fields; template file materialization is
// the plugin execution layer's job (THP-P1).
const char* kGenericEntrySource =
    "// 由工程类型插件声明的模板创建，入口代码待填写。\n";
const char* kGenericGitignore = ".cache\n.tiecode\n/build\n";
const char* kPluginGitignore = ".cache\n.tiecode\n/build\n/绳包/插件SDK\n";

// Plugin project template (tieapp_plugin, 2026-12-19): same
// architecture as android/linux/web projects (user screenshot
// 2026-12-19 12:10) -- entry source under 源代码/初始代码.t, 绳包/
// alongside; META-INF/program.json at the root declares
// main=源代码/初始代码.t, so PackPluginProject still zips the tree
// as-is (minus build/.git/project.meta/绳包）. Entry class name =
// plugin_name, matching the manifest extension class. Old
// projects with root main.t migrate on open/pack
// (MigratePluginProjectLayout).
std::string JsonEscape(const std::string& text) {
  std::string out;
  for (const unsigned char c : text) {
    switch (c) {
      case '"': out += "\\\""; break;
      case '\\': out += "\\\\"; break;
      case '\n': out += "\\n"; break;
      case '\r': out += "\\r"; break;
      case '\t': out += "\\t"; break;
      default:
        if (c < 0x20) {
          const char* hex = "0123456789abcdef";
          out += "\\u00";
          out += hex[c >> 4];
          out += hex[c & 0xF];
        } else {
          out += static_cast<char>(c);
        }
    }
  }
  return out;
}

bool IsValidPluginIdLocal(const std::string& id) {
  // Same rule as plugin_manifest IsValidPluginId, duplicated so
  // project_store stays linkable without the plugin core (host
  // core tests link project_store alone).
  int segments = 0;
  std::size_t start = 0;
  while (start <= id.size()) {
    const std::size_t dot = id.find('.', start);
    const std::string segment = id.substr(
        start, dot == std::string::npos ? std::string::npos : dot - start);
    if (segment.empty() || segment.front() < 'a' ||
        segment.front() > 'z') {
      return false;
    }
    for (const char c : segment) {
      if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
            c == '_' || c == '-')) {
        return false;
      }
    }
    ++segments;
    if (dot == std::string::npos) break;
    start = dot + 1;
  }
  return segments >= 2;
}

std::string PluginManifestJson(const std::string& plugin_id,
                               const std::string& plugin_name,
                               const std::string& author,
                               bool native_t = false) {
  return "{\n"
         "  \"id\": \"" + JsonEscape(plugin_id) + "\",\n"
         "  \"name\": \"" + JsonEscape(plugin_name) + "\",\n"
         "  \"engine\": \"" + (native_t ? "native" : "script") +
         "\",\n"
         "  \"description\": \"" +
         (native_t ? ".t 原生插件：菜单动作 + 构建任务（原版形态）"
                   : "脚本插件：编辑器菜单动作") +
         "\",\n"
         "  \"versionCode\": 1,\n"
         "  \"versionName\": \"0.1\",\n"
         "  \"minSupport\": 3,\n"
         "  \"sdkVersion\": " +
         std::to_string(plugin::kPluginSdkVersion) +
         ",\n"
         "  \"vendor\": {\"name\": \"" + JsonEscape(author) +
         "\", \"email\": \"\", \"url\": \"\"},\n" +
         (native_t
              ? "  \"target\": \"android-arm64-v8a\",\n"
                "  \"page_size\": \"any\",\n"
                "  \"execution_modes\": [\"worker_process\"],\n"
                "  \"main\": \"plugin.so\",\n"
              : "  \"main\": \"源代码/初始代码.t\",\n") +
         "  \"extension\": [\n"
         "    {\n"
         "      \"point\": \"domain.menu\",\n"
         "      \"class\": \"" +
         JsonEscape(native_t ? "我的菜单动作" : plugin_name) + "\",\n"
         "      \"ui\": {\"id\": \"my-action\", \"title\": \"我的动作…\", "
         "\"order\": 1000, \"group\": \"plugin\"}\n"
         "    }" +
         (native_t
              ? ",\n"
                "    {\n"
                "      \"point\": \"project.buildTask\",\n"
                "      \"class\": \"生成构建信息\",\n"
                "      \"build_task\": {\"id\": \"gen-build-info\", "
                "\"title\": \"生成构建信息\", "
                "\"anchor\": \"before_compile\", "
                "\"inputs\": [\"源代码/初始代码.t\"], "
                "\"outputs\": [\"build/plugin-gen.txt\"], "
                "\"on_failure\": \"fail_build\"}\n"
                "    }\n"
              : "\n") +
         "  ],\n" +
         (native_t
              ? "  \"services\": [\"tiehuxer.host.project\", "
                "\"tiehuxer.host.progress\", "
                "\"tiehuxer.host.workspace\", "
                "\"tiehuxer.host.diagnostics\"],\n"
              : "  \"services\": [\"tiehuxer.host.diagnostics\"],\n") +
         "  \"settings\": []\n"
         "}\n";
}

std::string PluginEntrySource(const std::string& plugin_name) {
  return "// 插件入口：类名与 META-INF/program.json 的 extension.class 一致。\n"
         "// 在 菜单动作 里写逻辑（.t 子集，宿主调用见 SDK 宿主接口.t）。\n"
         "类 " + plugin_name + "\n"
         "    方法 菜单动作()\n"
         "        诊断.上报信息([[你好，插件！]])\n"
         "    结束 方法\n"
         "结束 类\n";
}


// .t 原生插件模板入口 (tieapp_plugin_native; 方案 A 原版形态
// 2026-12-23): entry classes self-named + inherit declaration
// bases （菜单动作入口/构建任务入口）, host callbacks are events,
// host capability via 插件提示/插件工具. Manifest points:
// domain.menu class 我的菜单动作 + project.buildTask class
// 生成构建信息 (before_compile example). Legacy typed fixed
// class （类 原生插件） and string 调用 form stay compatible.
std::string NativePluginEntrySource(const std::string& plugin_id) {
  return "// .t 原生插件入口（原版形态，方案 A）：入口类自命名 +\n"
         "// 继承声明基类，一扩展点一类，宿主回调是事件，宿主能力\n"
         "// 走 插件提示() 与 插件工具.*。零 C 概念、零 JSON。\n"
         "// @插件配置.* 注解只作校验、清单为准：扩展点注解须与\n"
         "// 继承基类一致，ID 须与清单 id 一致。补全/工具链入口\n"
         "// 按需添加（继承 补全入口/工具链入口，清单点名\n"
         "// project.language.engine / project.toolchain）。\n"
         "// 旧 typed 固定类形（类 原生插件）与字符串 调用 形\n"
         "// 保留兼容，新工程用原版形态。\n"
         "@插件配置.ID([[" + plugin_id + "]])\n"
         "@插件配置.扩展点(扩展点名称.编辑器菜单)\n"
         "类 我的菜单动作 : 菜单动作入口\n"
         "    事件 我的菜单动作:被点击(参数 : 菜单动作参数)\n"
         "        变量 项目 : 项目信息 = 插件工具.取项目信息()\n"
         "        插件工具.报告进度([[工作中]], 50)\n"
         "        插件提示([[你好，.t 原生插件！项目：]] + 项目.名称)\n"
         "    结束 事件\n"
         "结束 类\n"
         "\n"
         "// 构建任务示例：清单 project.buildTask 声明锚点/输入/\n"
         "// 输出，宿主在 aster 调用前串行执行；写文件限声明\n"
         "// outputs，inputs 未变且 outputs 在则日志带（跳过）。\n"
         "@插件配置.扩展点(扩展点名称.构建任务)\n"
         "类 生成构建信息 : 构建任务入口\n"
         "    事件 生成构建信息:被执行(任务 : 构建任务参数) : 构建任务结果\n"
         "        插件工具.报告进度([[生成构建信息]], 50)\n"
         "        插件工具.写入工作区文本([[build/plugin-gen.txt]],\n"
         "            [[工程：]] + 任务.工程名称 + [[ 任务：]] + 任务.任务标识)\n"
         "        返回 构建任务结果.成功消息([[构建信息已生成]])\n"
         "    结束 事件\n"
         "结束 类\n";
}

const char* kNativePluginReadme =
    "# .t 原生插件工程\n"
    "\n"
    "用 .t 写原生插件，零 C 概念：源码在 `源代码/初始代码.t`"
    "（原版形态：入口自命名继承 `菜单动作入口`/`构建任务入口`，"
    "事件回调 + `插件工具`/`插件提示`），`META-INF/program.json` 清单 "
    "`engine:\"native\"`、`main:\"plugin.so\"`。\n"
    "\n"
    "- 调试运行（运行配置）：宿主调载荷 aster "
    "`build-t --so --soname plugin.so --native-plugin <id> "
    "--rope <基本库目录>` 编出 `plugin.so`，打包 `.rmx` 并"
    "安装启用到本机；无热重载，改源码后重新调试运行。\n"
    "- 打包插件（运行配置）：产出 "
    "`build/outputs/generateTiePlugins/undefined/<工程名>.rmx`"
    "（清单 + plugin.so，源码不进包），可在插件页导入批准安装。\n"
    "- 信任边界与 C 原生档相同：worker 同 UID 完全信任、故障"
    "隔离不是安全沙箱，批准卡明示。\n"
    "- 载荷编译器尚不支持 `build-t --so --native-plugin` 时"
    "构建具名失败（等合流同步），不回退 C。\n"
    "- 插件 SDK 随宿主迭代：清单 `sdkVersion` 记录所用 SDK 版，"
    "旧工程打包时自动升级写入并提示。\n";

const char* kPluginReadme =
    "# 插件工程\n"
    "\n"
    "与安卓/Linux/网页工程同架构：源码在 `源代码/初始代码.t`（类名与清单"
    "`extension.class` 一致），`META-INF/program.json` 是清单，"
    "`绳包/插件SDK` 是随宿主迭代的 SDK 绳包。\n"
    "\n"
    "- 调试运行（运行配置）：打包并安装启用到本机、开启开发模式热重载，"
    "改 `源代码/初始代码.t` 保存后下次触发菜单动作即生效。\n"
    "- 打包插件（运行配置）：产出 `build/outputs/generateTiePlugins/undefined/<工程名>.rmx`，可分发、"
    "可在插件页导入批准安装。\n"
    "- 插件 SDK 随宿主迭代：清单 `sdkVersion` 记录本工程所用的 SDK 版"
    "（新建工程写入宿主当前版）；宿主升级后旧工程打包时会自动把 "
    "`sdkVersion` 升级写入当前版并在构建日志提示，接口变化见宿主"
    "公开接口文档与 SDK 说明。\n";

bool WriteText(const fs::path& path, const std::string& content) {
  std::error_code ec;
  fs::create_directories(path.parent_path(), ec);
  std::ofstream out(path, std::ios::binary | std::ios::trunc);
  if (!out) return false;
  out << content;
  return static_cast<bool>(out);
}

std::string ReadText(const fs::path& path) {
  std::ifstream in(path, std::ios::binary);
  if (!in) return {};
  std::ostringstream buffer;
  buffer << in.rdbuf();
  return buffer.str();
}

std::string MetaValue(const std::string& meta, const std::string& key) {
  std::istringstream lines(meta);
  std::string line;
  while (std::getline(lines, line)) {
    const std::size_t eq = line.find('=');
    if (eq != std::string::npos && line.substr(0, eq) == key) {
      std::string value = line.substr(eq + 1);
      while (!value.empty() && (value.back() == '\r' || value.back() == '\n')) {
        value.pop_back();
      }
      return value;
    }
  }
  return {};
}

FileNode ScanDir(const fs::path& dir, int depth, bool lazy_lib_dirs) {
  FileNode node;
  node.name = dir.filename().string();
  node.path = dir.string();
  node.is_dir = true;
  // Deep user trees must list fully (2026-12-21 audit:
  // depth>6 silently showed empty folders). 32 still
  // bounds symlink loops.
  if (depth > 32) return node;
  // Lazy library subtrees: project(0)/绳包(1)/<lib>(2)/<subdir>(3)
  // is listed collapsed in the structure drawer; scanning below it
  // (79 .t + 48 aar/jar + extra_java on FUSE shared storage) is
  // deferred until the user expands it.
  if (lazy_lib_dirs && depth == 3 &&
      dir.parent_path().parent_path().filename() == "绳包") {
    node.children_loaded = false;
    return node;
  }
  std::error_code ec;
  std::vector<fs::directory_entry> entries;
  for (const auto& entry : fs::directory_iterator(dir, ec)) {
    entries.push_back(entry);
  }
  std::sort(entries.begin(), entries.end(),
            [](const fs::directory_entry& a, const fs::directory_entry& b) {
              const bool a_dir = a.is_directory();
              const bool b_dir = b.is_directory();
              if (a_dir != b_dir) return a_dir > b_dir;
              return a.path().filename() < b.path().filename();
            });
  for (const auto& entry : entries) {
    if (entry.is_directory()) {
      node.children.push_back(ScanDir(entry.path(), depth + 1, lazy_lib_dirs));
    } else {
      FileNode file;
      file.name = entry.path().filename().string();
      file.path = entry.path().string();
      file.is_dir = false;
      node.children.push_back(std::move(file));
    }
  }
  return node;
}

}  // namespace

const std::vector<TemplateInfo>& BuiltinTemplates() {
  // Names/order per original template page (ORIGINAL-PAGES C):
  // 空工程模板 / MD主题模板 / 新手空工程模板.
  static const std::vector<TemplateInfo> kTemplates = {
      {"tieapp_old_default", "空工程模板", "安卓窗口载体，默认主题", "安卓窗口"},
      {"tieapp_old_md", "MD主题模板", "安卓窗口载体，Material 蓝色主题", "安卓窗口"},
      {"tieapp_new_default", "新手空工程模板", "安卓窗口载体，新手引导", "安卓窗口"},
      {"tieapp_hui_default", "HUI模板", "HUI 纯 .t 组件库，声明式布局", "安卓窗口"},
  };
  return kTemplates;
}

std::string TemplateEntryFile(const std::string& template_id) {
  // Plugin project entry mirrors the other project types:
  // 源代码/初始代码.t (manifest main points there too).
  if (template_id == "tieapp_plugin" ||
      template_id == "tieapp_plugin_native")
    return "源代码/初始代码.t";
  // Calibrated against reference/INVENTORY.md template structure.
  return "源代码/初始代码.t";
}

std::string ProjectTypeForTemplate(const std::string& template_id) {
  if (template_id == "tieapp_plugin" ||
      template_id == "tieapp_plugin_native")
    return "tiehuxer.plugin";
  if (template_id == "tieapp_linux") return "tiecode.linux";
  if (template_id == "tieapp_web") return "tiecode.web";
  for (const auto& t : BuiltinTemplates()) {
    if (t.id == template_id) return "tiecode.android";
  }
  return {};
}

ProjectKind ResolveProjectKind(const std::string& project_type,
                               const std::string& template_id) {
  const std::string type =
      project_type.empty() ? ProjectTypeForTemplate(template_id)
                           : project_type;
  if (type == "tiecode.android" || type == "cn.tiecode.android") {
    return ProjectKind::Android;
  }
  if (type == "tiecode.web" || type == "cn.tiecode.html") {
    return ProjectKind::Web;
  }
  if (type == "tiecode.linux" || type == "cn.tiecode.linux") {
    return ProjectKind::Linux;
  }
  return ProjectKind::Unknown;
}

// ---- project.json (original-host form) + merged metadata ----
// Flat-object reader: project.json is a flat object in every
// sample (new and legacy field sets); nested values are skipped,
// not modelled. Self-contained so project_store stays linkable
// without the plugin JSON core.
namespace {

void AppendUtf8(std::string* out, unsigned int cp) {
  if (cp < 0x80) {
    *out += static_cast<char>(cp);
  } else if (cp < 0x800) {
    *out += static_cast<char>(0xC0 | (cp >> 6));
    *out += static_cast<char>(0x80 | (cp & 0x3F));
  } else if (cp < 0x10000) {
    *out += static_cast<char>(0xE0 | (cp >> 12));
    *out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
    *out += static_cast<char>(0x80 | (cp & 0x3F));
  } else {
    *out += static_cast<char>(0xF0 | (cp >> 18));
    *out += static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
    *out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
    *out += static_cast<char>(0x80 | (cp & 0x3F));
  }
}

bool ParseJsonStringAt(const std::string& text, std::size_t* at,
                       std::string* out, std::size_t* span_begin,
                       std::size_t* span_end) {
  std::size_t i = *at;
  if (i >= text.size() || text[i] != '"') return false;
  if (span_begin) *span_begin = i;
  ++i;
  std::string value;
  while (i < text.size()) {
    const char c = text[i++];
    if (c == '"') {
      *at = i;
      if (out) *out = value;
      if (span_end) *span_end = i;
      return true;
    }
    if (c != '\\') {
      value += c;
      continue;
    }
    if (i >= text.size()) return false;
    const char esc = text[i++];
    switch (esc) {
      case '"': value += '"'; break;
      case '\\': value += '\\'; break;
      case '/': value += '/'; break;
      case 'b': value += '\b'; break;
      case 'f': value += '\f'; break;
      case 'n': value += '\n'; break;
      case 'r': value += '\r'; break;
      case 't': value += '\t'; break;
      case 'u': {
        auto hex4 = [&](unsigned int* cp) {
          if (i + 4 > text.size()) return false;
          *cp = 0;
          for (int k = 0; k < 4; ++k) {
            const char h = text[i++];
            *cp <<= 4;
            if (h >= '0' && h <= '9') *cp += h - '0';
            else if (h >= 'a' && h <= 'f') *cp += h - 'a' + 10;
            else if (h >= 'A' && h <= 'F') *cp += h - 'A' + 10;
            else return false;
          }
          return true;
        };
        unsigned int cp = 0;
        if (!hex4(&cp)) return false;
        if (cp >= 0xD800 && cp <= 0xDBFF && i + 6 <= text.size() &&
            text[i] == '\\' && text[i + 1] == 'u') {
          const std::size_t save = i;
          i += 2;
          unsigned int low = 0;
          if (hex4(&low) && low >= 0xDC00 && low <= 0xDFFF) {
            cp = 0x10000 + ((cp - 0xD800) << 10) + (low - 0xDC00);
          } else {
            i = save;
            cp = 0xFFFD;
          }
        }
        AppendUtf8(&value, cp);
        break;
      }
      default: return false;
    }
  }
  return false;
}

void SkipJsonWs(const std::string& text, std::size_t* at) {
  while (*at < text.size() &&
         (text[*at] == ' ' || text[*at] == '\t' || text[*at] == '\n' ||
          text[*at] == '\r')) {
    ++*at;
  }
}

// Skips one JSON value (any shape). False on malformed input.
bool SkipJsonValue(const std::string& text, std::size_t* at) {
  SkipJsonWs(text, at);
  if (*at >= text.size()) return false;
  const char c = text[*at];
  if (c == '"') return ParseJsonStringAt(text, at, nullptr, nullptr, nullptr);
  if (c == '{' || c == '[') {
    const char close = c == '{' ? '}' : ']';
    ++*at;
    SkipJsonWs(text, at);
    if (*at < text.size() && text[*at] == close) {
      ++*at;
      return true;
    }
    while (true) {
      if (c == '{') {
        SkipJsonWs(text, at);
        if (!ParseJsonStringAt(text, at, nullptr, nullptr, nullptr)) {
          return false;
        }
        SkipJsonWs(text, at);
        if (*at >= text.size() || text[*at] != ':') return false;
        ++*at;
      }
      if (!SkipJsonValue(text, at)) return false;
      SkipJsonWs(text, at);
      if (*at < text.size() && text[*at] == ',') {
        ++*at;
        continue;
      }
      if (*at < text.size() && text[*at] == close) {
        ++*at;
        return true;
      }
      return false;
    }
  }
  // number / true / false / null: bare token up to a delimiter.
  const std::size_t begin = *at;
  while (*at < text.size() && text[*at] != ',' && text[*at] != '}' &&
         text[*at] != ']' && text[*at] != ' ' && text[*at] != '\n' &&
         text[*at] != '\r' && text[*at] != '\t') {
    ++*at;
  }
  return *at > begin;
}

struct FlatJson {
  bool ok = false;
  std::map<std::string, std::string> strings;
  std::map<std::string, long long> ints;
};

FlatJson ParseFlatJsonObject(const std::string& text) {
  FlatJson result;
  std::size_t at = 0;
  SkipJsonWs(text, &at);
  if (at >= text.size() || text[at] != '{') return result;
  ++at;
  SkipJsonWs(text, &at);
  if (at < text.size() && text[at] == '}') {
    result.ok = true;
    return result;
  }
  while (true) {
    SkipJsonWs(text, &at);
    std::string key;
    if (!ParseJsonStringAt(text, &at, &key, nullptr, nullptr)) return result;
    SkipJsonWs(text, &at);
    if (at >= text.size() || text[at] != ':') return result;
    ++at;
    SkipJsonWs(text, &at);
    if (at < text.size() && text[at] == '"') {
      std::string value;
      if (!ParseJsonStringAt(text, &at, &value, nullptr, nullptr)) {
        return result;
      }
      result.strings[key] = value;
    } else {
      const std::size_t begin = at;
      if (!SkipJsonValue(text, &at)) return result;
      const std::string token = text.substr(begin, at - begin);
      try {
        std::size_t used = 0;
        const long long value = std::stoll(token, &used);
        if (used == token.size()) result.ints[key] = value;
      } catch (...) {
      }
    }
    SkipJsonWs(text, &at);
    if (at < text.size() && text[at] == ',') {
      ++at;
      continue;
    }
    if (at < text.size() && text[at] == '}') {
      result.ok = true;
      return result;
    }
    return result;
  }
}

// Span (including quotes) of a top-level string value, for
// in-place rename that preserves every other field verbatim.
bool FindTopLevelStringSpan(const std::string& text,
                            const std::string& key,
                            std::size_t* begin, std::size_t* end) {
  std::size_t at = 0;
  SkipJsonWs(text, &at);
  if (at >= text.size() || text[at] != '{') return false;
  ++at;
  while (true) {
    SkipJsonWs(text, &at);
    if (at < text.size() && text[at] == '}') return false;
    std::string found_key;
    if (!ParseJsonStringAt(text, &at, &found_key, nullptr, nullptr)) {
      return false;
    }
    SkipJsonWs(text, &at);
    if (at >= text.size() || text[at] != ':') return false;
    ++at;
    SkipJsonWs(text, &at);
    if (found_key == key && at < text.size() && text[at] == '"') {
      return ParseJsonStringAt(text, &at, nullptr, begin, end);
    }
    if (!SkipJsonValue(text, &at)) return false;
    SkipJsonWs(text, &at);
    if (at < text.size() && text[at] == ',') {
      ++at;
      continue;
    }
    return false;
  }
}

std::string JsonStringField(const FlatJson& json, const char* key) {
  const auto it = json.strings.find(key);
  return it == json.strings.end() ? std::string() : it->second;
}

}  // namespace

std::string TypeIdForProjectType(const std::string& project_type) {
  if (project_type == "tiecode.android") return "cn.tiecode.android";
  if (project_type == "tiecode.web") return "cn.tiecode.html";
  if (project_type == "tiecode.linux") return "cn.tiecode.linux";
  return project_type;
}

std::string ProjectTypeForTypeId(const std::string& type_id) {
  if (type_id == "cn.tiecode.android") return "tiecode.android";
  if (type_id == "cn.tiecode.html") return "tiecode.web";
  if (type_id == "cn.tiecode.linux" || type_id == "tie") {
    return "tiecode.linux";
  }
  return type_id;
}

namespace {

std::string TypeNameForProjectType(const std::string& project_type) {
  if (project_type == "tiecode.android") return "结绳安卓工程";
  if (project_type == "tiecode.web") return "结绳网页工程";
  if (project_type == "tiecode.linux") return "结绳Linux工程";
  if (project_type == "tiehuxer.plugin") return "插件工程";
  return project_type;
}

int KindForProjectType(const std::string& project_type) {
  // Sample: Linux projects carry kind=1, android/web kind=0.
  return project_type == "tiecode.linux" ? 1 : 0;
}

}  // namespace

ProjectMetaInfo ReadProjectMeta(const std::string& project_path) {
  ProjectMetaInfo info;
  const fs::path dir = project_path;
  std::error_code ec;
  info.name = dir.filename().string();
  // project.meta (host-private transition file).
  const std::string meta = ReadText(dir / "project.meta");
  info.has_project_meta = fs::is_regular_file(dir / "project.meta", ec);
  {
    std::istringstream lines(meta);
    std::string line;
    while (std::getline(lines, line)) {
      if (!line.empty() && line.back() == '\r') line.pop_back();
      const std::size_t eq = line.find('=');
      if (eq != std::string::npos && eq > 0) {
        info.fields[line.substr(0, eq)] = line.substr(eq + 1);
      }
    }
  }
  auto field = [&](const char* key) {
    const auto it = info.fields.find(key);
    return it == info.fields.end() ? std::string() : it->second;
  };
  info.template_id = field("template");
  info.project_type = field("project_type");
  info.app_name = field("app_name");
  if (info.app_name.empty()) info.app_name = field("web_name");
  info.package_name = field("package_name");
  // project.json wins where present (new field names, then the
  // legacy set: project_name/project_kind/classification/
  // classification_id/package). A broken file (1 of 57 in the
  // sample) falls back to meta rather than hiding the project.
  const fs::path json_path = dir / "project.json";
  info.has_project_json = fs::is_regular_file(json_path, ec);
  if (info.has_project_json) {
    const FlatJson json = ParseFlatJsonObject(ReadText(json_path));
    if (json.ok) {
      const std::string type_id = JsonStringField(json, "typeId").empty()
                                      ? JsonStringField(json, "classification_id")
                                      : JsonStringField(json, "typeId");
      if (!type_id.empty()) {
        info.project_type = ProjectTypeForTypeId(type_id);
      }
      const std::string app_name = JsonStringField(json, "app_name");
      if (!app_name.empty()) info.app_name = app_name;
      const std::string app_pkg = JsonStringField(json, "app_pkg").empty()
                                      ? JsonStringField(json, "package")
                                      : JsonStringField(json, "app_pkg");
      if (!app_pkg.empty()) info.package_name = app_pkg;
      const auto int_field = [&json](const char* key, int fallback) {
        const auto it = json.ints.find(key);
        return it == json.ints.end() ? fallback
                                     : static_cast<int>(it->second);
      };
      info.version_code = int_field("version_code", info.version_code);
      info.min_sdk = int_field("min_sdk", info.min_sdk);
      info.target_sdk = int_field("target_sdk", info.target_sdk);
      const std::string version_name =
          JsonStringField(json, "version_name");
      if (!version_name.empty()) info.version_name = version_name;
      info.macros = JsonStringField(json, "macros");
    }
  }
  return info;
}

namespace {

// Upsert one top-level key in a JSON object text, preserving
// every other field verbatim (unknown original-host fields must
// survive a 修改属性 save). value_json is already encoded.
bool UpsertJsonField(std::string* text, const std::string& key,
                     const std::string& value_json) {
  std::size_t at = 0;
  SkipJsonWs(*text, &at);
  if (at >= text->size() || (*text)[at] != '{') return false;
  ++at;
  std::size_t insert_at = std::string::npos;
  while (true) {
    SkipJsonWs(*text, &at);
    if (at < text->size() && (*text)[at] == '}') {
      insert_at = at;
      break;
    }
    std::string found_key;
    if (!ParseJsonStringAt(*text, &at, &found_key, nullptr, nullptr)) {
      return false;
    }
    SkipJsonWs(*text, &at);
    if (at >= text->size() || (*text)[at] != ':') return false;
    ++at;
    SkipJsonWs(*text, &at);
    const std::size_t value_begin = at;
    if (!SkipJsonValue(*text, &at)) return false;
    if (found_key == key) {
      text->replace(value_begin, at - value_begin, value_json);
      return true;
    }
    SkipJsonWs(*text, &at);
    if (at < text->size() && (*text)[at] == ',') {
      ++at;
      continue;
    }
    if (at < text->size() && (*text)[at] == '}') {
      insert_at = at;
      break;
    }
    return false;
  }
  // Insert before the closing brace; comma when not empty object.
  std::size_t probe = insert_at;
  while (probe > 0 && ((*text)[probe - 1] == ' ' ||
                       (*text)[probe - 1] == '\n' ||
                       (*text)[probe - 1] == '\t' ||
                       (*text)[probe - 1] == '\r')) {
    --probe;
  }
  const bool empty_object = probe > 0 && (*text)[probe - 1] == '{';
  const std::string entry = std::string(empty_object ? "\n    " : ",\n    ") +
                            "\"" + key + "\": " + value_json + "\n";
  text->insert(insert_at, entry);
  return true;
}

}  // namespace

bool SaveProjectProperties(const std::string& project_path,
                           const ProjectMetaInfo& props,
                           bool android_properties,
                           std::string* error) {
  const fs::path dir = project_path;
  const fs::path json_path = dir / "project.json";
  std::string text = ReadText(json_path);
  if (text.empty()) {
    // No project.json yet: create the interop form first.
    if (!WriteProjectJson(project_path, props.name, props.project_type,
                          props.app_name,
                          android_properties ? props.package_name
                                             : std::string{},
                          error)) {
      return false;
    }
    text = ReadText(json_path);
  }
  const auto quoted = [](const std::string& v) {
    return "\"" + JsonEscape(v) + "\"";
  };
  bool ok = UpsertJsonField(&text, "app_name", quoted(props.app_name));
  if (android_properties) {
    ok = ok &&
         UpsertJsonField(&text, "app_pkg", quoted(props.package_name)) &&
         UpsertJsonField(&text, "version_code",
                         std::to_string(props.version_code)) &&
         UpsertJsonField(&text, "version_name",
                         quoted(props.version_name)) &&
         UpsertJsonField(&text, "min_sdk",
                         std::to_string(props.min_sdk)) &&
         UpsertJsonField(&text, "target_sdk",
                         std::to_string(props.target_sdk));
  }
  ok = ok && UpsertJsonField(&text, "macros", quoted(props.macros));
  if (!ok || !WriteText(json_path, text)) {
    if (error) *error = "写入 project.json 失败";
    return false;
  }
  // Dual-write project.meta app_name/package_name when present.
  const fs::path meta_path = dir / "project.meta";
  std::error_code ec;
  if (fs::is_regular_file(meta_path, ec)) {
    std::map<std::string, std::string> fields;
    std::istringstream lines(ReadText(meta_path));
    std::string line;
    while (std::getline(lines, line)) {
      if (!line.empty() && line.back() == '\r') line.pop_back();
      const std::size_t eq = line.find('=');
      if (eq != std::string::npos && eq > 0) {
        fields[line.substr(0, eq)] = line.substr(eq + 1);
      }
    }
    fields["app_name"] = props.app_name;
    if (android_properties) {
      fields["package_name"] = props.package_name;
    } else {
      // No package name outside APK projects; drop a stale one
      // an earlier unconditional save may have written. The web
      // create field is web_name, keep it in sync with app_name.
      fields.erase("package_name");
      if (ResolveProjectKind(props.project_type, props.template_id) ==
          ProjectKind::Web) {
        fields["web_name"] = props.app_name;
      }
    }
    std::string meta;
    for (const auto& [key, value] : fields) {
      meta += key + "=" + value + "\n";
    }
    WriteText(meta_path, meta);
  }
  return true;
}

bool WriteProjectJson(const std::string& project_path,
                      const std::string& name,
                      const std::string& project_type,
                      const std::string& app_name,
                      const std::string& package_name,
                      std::string* error) {
  // Interop fields only, sample shape/order. Android carries
  // project_version/source_version; linux/web samples omit them.
  std::string text = "{\n";
  text += "    \"kind\": " +
          std::to_string(KindForProjectType(project_type)) + ",\n";
  text += "    \"name\": \"" + JsonEscape(name) + "\",\n";
  text += "    \"typeId\": \"" +
          JsonEscape(TypeIdForProjectType(project_type)) + "\",\n";
  text += "    \"type\": \"" +
          JsonEscape(TypeNameForProjectType(project_type)) + "\"";
  if (!app_name.empty()) {
    text += ",\n    \"app_name\": \"" + JsonEscape(app_name) + "\"";
  }
  if (!package_name.empty()) {
    text += ",\n    \"app_pkg\": \"" + JsonEscape(package_name) + "\"";
  }
  if (project_type == "tiecode.android") {
    text += ",\n    \"project_version\": 2";
    text += ",\n    \"source_version\": 47";
  }
  text += "\n}\n";
  if (!WriteText(fs::path(project_path) / "project.json", text)) {
    if (error) *error = "写入 project.json 失败";
    return false;
  }
  return true;
}

void EnsureProjectSkeleton(const std::string& project_path,
                           std::string* note) {
  const fs::path dir = project_path;
  std::error_code ec;
  // .cache window/workspace state skeletons (original creates
  // both; contents are host state, {} is the empty form).
  for (const char* file : {"windows.json", "workspace.json"}) {
    const fs::path path = dir / ".cache" / file;
    if (!fs::exists(path, ec)) WriteText(path, "{}\n");
  }
  // .git: the original auto-creates a repository per project.
  // No git binary is guaranteed on device, so write the minimal
  // repository skeleton directly (HEAD/config/objects/refs) --
  // a real git reads it as an empty repo. Fail-soft: any failure
  // is a note, never a creation blocker, and an existing .git
  // (file or directory) is never touched.
  const fs::path git = dir / ".git";
  if (fs::exists(git, ec)) return;
  bool ok = true;
  for (const char* sub :
       {"objects/info", "objects/pack", "refs/heads", "refs/tags"}) {
    fs::create_directories(git / sub, ec);
    ok = ok && !ec;
    ec.clear();
  }
  ok = ok && WriteText(git / "HEAD", "ref: refs/heads/master\n");
  ok = ok && WriteText(git / "config",
                       "[core]\n\trepositoryformatversion = 0\n"
                       "\tfilemode = true\n\tbare = false\n");
  ok = ok && WriteText(git / "description",
                       "Unnamed repository; edit this file "
                       "'description' to name the repository.\n");
  if (!ok && note) {
    *note = "自动建 .git 仓失败（不阻断建项目，可稍后手动 git init）";
  }
}

std::string ApkOutputPath(const std::string& project_path, bool release) {
  const fs::path dir = project_path;
  return (dir / "build" / "outputs" / "generateApk" /
          (release ? "release" : "debug") /
          (dir.filename().string() + ".apk"))
      .string();
}

std::string LegacyApkOutputPath(const std::string& project_path) {
  const fs::path dir = project_path;
  return (dir / "build" / (dir.filename().string() + ".apk")).string();
}

std::string PluginRmxOutputPath(const std::string& project_path) {
  const fs::path dir = project_path;
  return (dir / "build" / "outputs" / "generateTiePlugins" /
          "undefined" / (dir.filename().string() + ".rmx"))
      .string();
}

std::string LegacyPluginRmxOutputPath(const std::string& project_path,
                                      const std::string& plugin_id) {
  return (fs::path(project_path) / "build" / (plugin_id + ".rmx"))
      .string();
}

std::string FindApkOutput(const std::string& project_path, bool release) {
  std::error_code ec;
  const std::string current = ApkOutputPath(project_path, release);
  if (fs::is_regular_file(current, ec)) return current;
  const std::string other = ApkOutputPath(project_path, !release);
  if (fs::is_regular_file(other, ec)) return other;
  const std::string legacy = LegacyApkOutputPath(project_path);
  if (fs::is_regular_file(legacy, ec)) return legacy;
  return {};
}

ProjectStore::ProjectStore(std::string root) : root_(std::move(root)) {}

std::string ProjectStore::projects_dir() const {
  return (fs::path(root_) / "Projects").string();
}

std::string ProjectStore::legacy_projects_dir() const {
  return (fs::path(root_) / "projects").string();
}

int ProjectStore::MigrateLegacyProjectsDir(std::string* error) const {
  std::error_code ec;
  const fs::path legacy = legacy_projects_dir();
  if (!fs::is_directory(legacy, ec)) return 0;  // nothing to migrate
  const fs::path dir = projects_dir();
  const fs::path marker = dir / ".legacy-projects-migrated";
  if (fs::exists(marker, ec)) return 0;  // done once; legacy ignored
  fs::create_directories(dir, ec);
  if (ec) {
    if (error) *error = "无法创建项目目录：" + ec.message();
    return -1;
  }
  int copied = 0;
  // Case-insensitive storage (emulated sdcard on some devices):
  // projects/ and Projects/ are the same directory, so there is
  // nothing to copy and the marker alone records the migration.
  const bool same_dir = fs::equivalent(legacy, dir, ec);
  if (!same_dir) {
    for (const auto& entry : fs::directory_iterator(legacy, ec)) {
      if (!entry.is_directory()) continue;
      const fs::path dest = dir / entry.path().filename();
      if (fs::exists(dest, ec)) continue;  // never overwrite
      fs::copy(entry.path(), dest,
               fs::copy_options::recursive |
                   fs::copy_options::skip_existing,
               ec);
      if (ec) {
        // No marker: the next scan retries the missing projects.
        if (error) {
          *error = "迁移旧 projects/ 项目失败：" + ec.message();
        }
        return -1;
      }
      ++copied;
    }
    if (ec) {
      if (error) *error = "迁移旧 projects/ 项目失败：" + ec.message();
      return -1;
    }
  }
  // Marker last, only after every missing project copied: it is
  // what stops a project deleted from Projects/ resurrecting
  // from the retained legacy copy on the next scan.
  if (!WriteText(marker,
                 "legacy projects/ copied into Projects/ once "
                 "(2026-12-20); the lowercase tree is retained "
                 "but no longer read.\n")) {
    if (error) *error = "无法写入 projects/ 迁移标记";
    return -1;
  }
  return copied;
}

bool ProjectStore::EnsureRoot(std::string* error) const {
  std::error_code ec;
  fs::create_directories(projects_dir(), ec);
  if (ec) {
    if (error) *error = "无法创建项目目录：" + ec.message();
    return false;
  }
  return MigrateLegacyProjectsDir(error) >= 0;
}

std::vector<ProjectInfo> ProjectStore::ListProjects() const {
  std::vector<ProjectInfo> projects;
  std::error_code ec;
  // Scan is a migration trigger too (startup normally reaches
  // EnsureRoot first via ResolveStorage): a legacy-only store
  // lists its projects after the one-time copy. Fail-soft here
  // -- a copy error still lists whatever Projects/ already has.
  std::string migrate_error;
  MigrateLegacyProjectsDir(&migrate_error);
  const fs::path dir = projects_dir();
  if (!fs::exists(dir, ec)) return projects;
  for (const auto& entry : fs::directory_iterator(dir, ec)) {
    if (!entry.is_directory()) continue;
    ProjectInfo info;
    info.name = entry.path().filename().string();
    info.path = entry.path().string();
    const ProjectMetaInfo meta = ReadProjectMeta(entry.path().string());
    info.template_id = meta.template_id;
    info.project_type = meta.project_type;
    info.app_name = meta.app_name;
    info.package_name = meta.package_name;
    const auto written = entry.last_write_time(ec);
    if (!ec) {
      info.modified_unix = static_cast<std::int64_t>(
          std::chrono::duration_cast<std::chrono::seconds>(
              written.time_since_epoch())
              .count());
    }
    projects.push_back(std::move(info));
  }
  std::sort(projects.begin(), projects.end(),
            [](const ProjectInfo& a, const ProjectInfo& b) {
              return a.modified_unix > b.modified_unix;
            });
  return projects;
}

bool ProjectStore::CreateProject(const std::string& name,
                                 const std::string& template_id,
                                 ProjectInfo* created,
                                 std::string* error) const {
  return CreateProject(name, template_id, "", "", created, error);
}

bool ProjectStore::CreateProject(const std::string& name,
                                 const std::string& template_id,
                                 const std::string& app_name,
                                 const std::string& package_name,
                                 ProjectInfo* created,
                                 std::string* error) const {
  // Builtin-template convenience form: unknown templates are
  // rejected here; declared plugin templates go through
  // CreateProjectDeclared with their type id.
  bool known = template_id == "tieapp_linux" || template_id == "tieapp_web" ||
               template_id == "tieapp_plugin" ||
               template_id == "tieapp_plugin_native";
  for (const auto& t : BuiltinTemplates()) known = known || t.id == template_id;
  if (!known) {
    if (error) *error = "未知模板：" + template_id;
    return false;
  }
  std::map<std::string, std::string> fields;
  if (!app_name.empty()) fields["app_name"] = app_name;
  if (!package_name.empty()) fields["package_name"] = package_name;
  return CreateProjectDeclared(name, ProjectTypeForTemplate(template_id),
                               template_id, fields, created, error);
}

bool ProjectStore::CreateProjectDeclared(
    const std::string& name, const std::string& project_type,
    const std::string& template_id,
    const std::map<std::string, std::string>& fields,
    ProjectInfo* created, std::string* error) const {
  if (name.empty()) {
    if (error) *error = "工程名称不能为空";  // tip_project_name_empty
    return false;
  }
  if (name.find('/') != std::string::npos ||
      name.find('\\') != std::string::npos || name == "." || name == "..") {
    if (error) *error = "项目名不合法";
    return false;
  }
  if (project_type.empty()) {
    if (error) *error = "工程类型未声明（project_type 为空）";
    return false;
  }
  // Field keys land in project.meta as key=value: same lowercase
  // ASCII identifier rule the manifest schema enforces, reserved
  // meta keys refused by name instead of silently overwritten.
  for (const auto& [key, value] : fields) {
    (void)value;
    bool valid = !key.empty() && key.size() <= 64 &&
                 key.front() >= 'a' && key.front() <= 'z';
    for (const char c : key) {
      valid = valid && ((c >= 'a' && c <= 'z') ||
                        (c >= '0' && c <= '9') || c == '_' || c == '-');
    }
    if (!valid) {
      if (error) *error = "创建字段 key 不合法：" + key;
      return false;
    }
    if (key == "name" || key == "project_type") {
      if (error) *error = "创建字段 key 与工程元数据冲突：" + key;
      return false;
    }
  }
  const bool is_plugin = template_id == "tieapp_plugin" ||
                         template_id == "tieapp_plugin_native";
  const bool is_native_plugin =
      template_id == "tieapp_plugin_native";
  // Plugin template fields (declared defaults when the form left
  // them empty): plugin_id must be a valid manifest id up front,
  // so a created project always packs.
  std::string plugin_id = "example.my-plugin";
  std::string plugin_name = "我的插件";
  std::string author = "作者";
  if (is_plugin) {
    const auto field_or = [&fields](const char* key,
                                    const std::string& fallback) {
      const auto it = fields.find(key);
      return it != fields.end() && !it->second.empty() ? it->second
                                                       : fallback;
    };
    plugin_id = field_or("plugin_id", plugin_id);
    plugin_name = field_or("plugin_name", plugin_name);
    author = field_or("author", author);
    if (!IsValidPluginIdLocal(plugin_id)) {
      if (error) {
        *error = "插件标识「" + plugin_id +
                 "」无效：须为小写 ASCII 点分标识（如 example.my-plugin）";
      }
      return false;
    }
  }
  if (!EnsureRoot(error)) return false;
  const fs::path dir = fs::path(projects_dir()) / name;
  std::error_code ec;
  if (fs::exists(dir, ec)) {
    if (error) *error = "项目已存在：" + name;
    return false;
  }
  // Every project type shares the 源代码/ + 绳包/ skeleton.
  fs::create_directories(dir / "源代码", ec);
  fs::create_directories(dir / "绳包", ec);
  const bool is_linux = template_id == "tieapp_linux";
  const bool is_web = template_id == "tieapp_web";
  bool is_builtin_android = false;
  for (const auto& t : BuiltinTemplates()) {
    is_builtin_android = is_builtin_android || t.id == template_id;
  }
  std::string meta = "name=" + name + "\ntemplate=" + template_id +
                     "\nproject_type=" + project_type + "\n";
  for (const auto& [key, value] : fields) {
    if (key == "project_name" || key == "template" || value.empty() ||
        (is_plugin && key == "sdk_version")) {
      continue;
    }
    std::string clean = value;
    for (char& c : clean) {
      if (c == '\r' || c == '\n') c = ' ';
    }
    meta += key + "=" + clean + "\n";
  }
  if (is_plugin) {
    // Record effective field values even when the form omitted
    // them (defaults above), plus the SDK version this project
    // was created against (SDK iterates with the host).
    if (!fields.count("plugin_id") || fields.at("plugin_id").empty()) {
      meta += "plugin_id=" + plugin_id + "\n";
    }
    if (!fields.count("plugin_name") ||
        fields.at("plugin_name").empty()) {
      meta += "plugin_name=" + plugin_name + "\n";
    }
    if (!fields.count("author") || fields.at("author").empty()) {
      meta += "author=" + author + "\n";
    }
    meta += "sdk_version=" +
            std::to_string(plugin::kPluginSdkVersion) + "\n";
  }
  if (ec ||
      !WriteText(dir / TemplateEntryFile(template_id),
                 is_native_plugin
                     ? NativePluginEntrySource(plugin_id)
                 : is_plugin ? PluginEntrySource(plugin_name)
                 : is_linux ? kLinuxEntrySource
                 : is_web ? kWebEntrySource
                 : template_id == "tieapp_old_md"
                     ? kMdEntrySource
                 : template_id == "tieapp_new_default"
                     ? kNewUserEntrySource
                 : template_id == "tieapp_hui_default"
                     ? kHuiEntrySource
                 : is_builtin_android
                     ? kEntrySource
                     : kGenericEntrySource) ||
      (is_plugin &&
       (!WriteText(dir / "META-INF" / "program.json",
                   PluginManifestJson(plugin_id, plugin_name, author,
                                      is_native_plugin)) ||
        !WriteText(dir / "README.md",
                   is_native_plugin ? kNativePluginReadme
                                    : kPluginReadme))) ||
      !WriteText(dir / ".gitignore",
                 is_plugin ? kPluginGitignore
                 : is_linux ? kLinuxGitignore
                 : is_web ? kWebGitignore
                 : template_id == "tieapp_hui_default"
                     ? kHuiGitignore
                 : is_builtin_android
                     ? kGitignore
                     : kGenericGitignore) ||
      !WriteText(dir / "project.meta", meta)) {
    if (error) *error = "写入项目文件失败";
    return false;
  }
  // project.json dual-write (original form, interop fields
  // only) + .cache/.git skeleton. project.meta stays as the
  // host-private transition file (template/declared fields).
  {
    const auto field_or_empty = [&fields](const char* key) {
      const auto it = fields.find(key);
      return it == fields.end() ? std::string() : it->second;
    };
    std::string app_name = field_or_empty("app_name");
    if (app_name.empty()) app_name = field_or_empty("web_name");
    std::string json_error;
    if (!WriteProjectJson(dir.string(), name, project_type, app_name,
                          field_or_empty("package_name"), &json_error)) {
      if (error) *error = json_error;
      return false;
    }
    std::string skeleton_note;
    EnsureProjectSkeleton(dir.string(), &skeleton_note);
    // Fail-soft by design: skeleton_note (e.g. .git unwritable)
    // never blocks creation; the project is usable without it.
    (void)skeleton_note;
  }
  if (created) {
    created->name = name;
    created->path = dir.string();
    created->template_id = template_id;
    created->project_type = project_type;
    const ProjectMetaInfo meta_info = ReadProjectMeta(dir.string());
    created->app_name = meta_info.app_name;
    created->package_name = meta_info.package_name;
  }
  return true;
}

namespace {

bool ValidEntryName(const std::string& name) {
  if (name.empty() || name == "." || name == "..") return false;
  if (name.front() == ' ' || name.back() == ' ' ||
      name.front() == '\t' || name.back() == '\t')
    return false;
  for (const unsigned char c : name) {
    if (c == '/' || c == '\\' || c < 0x20 || c == 0x7f)
      return false;
  }
  return true;
}

// Named reason for the dialog inline error (2026-12-21: a bare
// 名称不合法 under a covered toast read as "no reaction").
std::string EntryNameError(const std::string& name) {
  if (name.empty() ||
      name.find_first_not_of(" \t") == std::string::npos)
    return "名称不能为空";
  if (name == "." || name == "..") return "名称不能是 . 或 ..";
  if (name.find('/') != std::string::npos ||
      name.find('\\') != std::string::npos)
    return "名称不能含路径分隔符 / 或 \\";
  if (name.front() == ' ' || name.back() == ' ' ||
      name.front() == '\t' || name.back() == '\t')
    return "名称首尾不能有空格";
  return "名称不合法";
}

// True when `path` equals `root` or lives below it (lexical check on
// normalized absolute-ish paths; both sides come from our own store).
bool IsWithin(const fs::path& root, const fs::path& path) {
  const fs::path r = root.lexically_normal();
  const fs::path p = path.lexically_normal();
  auto ri = r.begin();
  auto pi = p.begin();
  for (; ri != r.end(); ++ri, ++pi) {
    if (pi == p.end() || *ri != *pi) return false;
  }
  return true;
}

}  // namespace

bool ProjectStore::RenameProject(const std::string& project_path,
                                 const std::string& new_name,
                                 std::string* new_path,
                                 std::string* error) const {
  if (!ValidEntryName(new_name)) {
    if (error) *error = "项目名不合法";
    return false;
  }
  const fs::path src = fs::path(project_path).lexically_normal();
  if (src.parent_path() != fs::path(projects_dir()).lexically_normal()) {
    if (error) *error = "只能重命名项目目录";
    return false;
  }
  const fs::path dest = fs::path(projects_dir()) / new_name;
  std::error_code ec;
  if (fs::exists(dest, ec)) {
    if (error) *error = "项目已存在：" + new_name;
    return false;
  }
  fs::rename(src, dest, ec);
  if (ec) {
    if (error) *error = "重命名失败：" + ec.message();
    return false;
  }
  // Keep project.meta name in sync when present, preserving every
  // other recorded line (project_type + declared create fields):
  // rewriting only name/template dropped the type and fields.
  const fs::path meta_path = dest / "project.meta";
  const std::string meta = ReadText(meta_path);
  if (!meta.empty()) {
    std::string updated;
    std::istringstream lines(meta);
    std::string line;
    bool wrote_name = false;
    while (std::getline(lines, line)) {
      if (line.rfind("name=", 0) == 0) {
        updated += "name=" + new_name + "\n";
        wrote_name = true;
      } else if (!line.empty()) {
        updated += line + "\n";
      }
    }
    if (!wrote_name) updated = "name=" + new_name + "\n" + updated;
    WriteText(meta_path, updated);
  }
  // Keep project.json name in sync, preserving every other
  // field verbatim (original projects carry min_sdk/version_*
  // we do not model). No project.json yet (pre-alignment
  // project): rename is a save point, dual-write it now from
  // the merged metadata.
  {
    const fs::path json_path = dest / "project.json";
    std::string json_text = ReadText(json_path);
    bool synced = false;
    if (!json_text.empty()) {
      for (const char* key : {"name", "project_name"}) {
        std::size_t begin = 0, end = 0;
        if (FindTopLevelStringSpan(json_text, key, &begin, &end)) {
          json_text.replace(begin, end - begin,
                            "\"" + JsonEscape(new_name) + "\"");
          synced = WriteText(json_path, json_text);
          break;
        }
      }
    }
    if (!synced) {
      const ProjectMetaInfo info = ReadProjectMeta(dest.string());
      std::string json_error;
      WriteProjectJson(dest.string(), new_name, info.project_type,
                       info.app_name, info.package_name, &json_error);
    }
  }
  if (new_path) *new_path = dest.string();
  return true;
}

bool ProjectStore::DeleteProject(const std::string& project_path,
                                 std::string* error) const {
  const fs::path target = fs::path(project_path).lexically_normal();
  if (target.parent_path() != fs::path(projects_dir()).lexically_normal() ||
      target.filename().empty()) {
    if (error) *error = "只能删除项目目录";
    return false;
  }
  std::error_code ec;
  fs::remove_all(target, ec);
  if (ec) {
    if (error) *error = "删除失败：" + ec.message();
    return false;
  }
  return true;
}

bool ProjectStore::CreateEntry(const std::string& project_path,
                               const std::string& parent_dir,
                               const std::string& name, bool is_dir,
                               std::string* created_path,
                               std::string* error) const {
  if (!ValidEntryName(name)) {
    if (error) *error = EntryNameError(name);
    return false;
  }
  if (!IsWithin(fs::path(project_path), fs::path(parent_dir))) {
    if (error) *error = "目标目录不在工程内";
    return false;
  }
  // 绳包 read-only rule (user 2026-12-19, all project types).
  if (IsTieLibPath(project_path, parent_dir)) {
    if (error) *error = "绳包只读，不能在绳包内新建";
    return false;
  }
  {
    std::error_code parent_ec;
    if (!fs::is_directory(fs::path(parent_dir), parent_ec)) {
      if (error) *error = "目标目录不存在：" + parent_dir;
      return false;
    }
  }
  const fs::path dest = fs::path(parent_dir) / name;
  std::error_code ec;
  if (fs::exists(dest, ec)) {
    if (error) *error = "已存在：" + name;
    return false;
  }
  if (is_dir) {
    fs::create_directories(dest, ec);
    if (ec) {
      if (error) *error = "创建文件夹失败：" + ec.message();
      return false;
    }
  } else {
    std::string content;
    if (dest.extension() == ".t" && !dest.stem().empty() &&
        dest.stem().string().find(' ') == std::string::npos) {
      const std::string stem = dest.stem().string();
      content = "类 " + stem + " : 窗口\n"
                "    事件 " + stem + ":创建完毕()\n"
                "    结束 事件\n"
                "结束 类\n";
    }
    if (!WriteText(dest, content)) {
      if (error) *error = "创建文件失败：" + name;
      return false;
    }
  }
  if (created_path) *created_path = dest.string();
  return true;
}

bool ProjectStore::RenameEntry(const std::string& project_path,
                               const std::string& path,
                               const std::string& new_name,
                               std::string* new_path,
                               std::string* error) const {
  if (!ValidEntryName(new_name)) {
    if (error) *error = EntryNameError(new_name);
    return false;
  }
  const fs::path root = fs::path(project_path).lexically_normal();
  const fs::path src = fs::path(path).lexically_normal();
  if (src == root) {
    if (error) *error = "工程根目录不能重命名（改工程名请长按项目卡）";
    return false;
  }
  if (!IsWithin(root, src)) {
    if (error) *error = "只能重命名工程内的文件";
    return false;
  }
  if (src.filename().string() == new_name) {
    if (new_path) *new_path = src.string();
    return true;  // same name: no-op, not 已存在
  }
  if (IsTieLibPath(project_path, path)) {
    if (error) *error = "绳包只读，不能重命名绳包内文件";
    return false;
  }
  const fs::path dest = src.parent_path() / new_name;
  std::error_code ec;
  if (fs::exists(dest, ec)) {
    if (error) *error = "已存在：" + new_name;
    return false;
  }
  fs::rename(src, dest, ec);
  if (ec) {
    if (error) *error = "重命名失败：" + ec.message();
    return false;
  }
  if (new_path) *new_path = dest.string();
  return true;
}

bool ProjectStore::DeleteEntry(const std::string& project_path,
                               const std::string& path,
                               std::string* error) const {
  const fs::path root = fs::path(project_path).lexically_normal();
  const fs::path target = fs::path(path).lexically_normal();
  if (target == root) {
    if (error) *error = "工程根目录不能删除（删工程请长按项目卡）";
    return false;
  }
  if (!IsWithin(root, target)) {
    if (error) *error = "只能删除工程内的文件";
    return false;
  }
  if (IsTieLibPath(project_path, path)) {
    if (error) *error = "绳包只读，不能删除绳包内文件（取消引用请用管理绳包）";
    return false;
  }
  std::error_code ec;
  fs::remove_all(target, ec);
  if (ec) {
    if (error) *error = "删除失败：" + ec.message();
    return false;
  }
  return true;
}

bool ProjectStore::CheckImportEntry(const std::string& project_path,
                                    const std::string& parent_dir,
                                    const std::string& name,
                                    std::string* error) const {
  if (!ValidEntryName(name)) {
    if (error) *error = EntryNameError(name);
    return false;
  }
  if (!IsWithin(fs::path(project_path), fs::path(parent_dir))) {
    if (error) *error = "目标目录不在工程内";
    return false;
  }
  if (IsTieLibPath(project_path, parent_dir)) {
    if (error) *error = "绳包只读，不能导入到绳包内";
    return false;
  }
  std::error_code ec;
  if (!fs::is_directory(fs::path(parent_dir), ec)) {
    if (error) *error = "目标目录不存在：" + parent_dir;
    return false;
  }
  if (fs::exists(fs::path(parent_dir) / name, ec)) {
    if (error) *error = "已存在：" + name + "（导入不覆盖同名文件）";
    return false;
  }
  return true;
}

FileNode ProjectStore::ListFiles(const std::string& project_path,
                                 bool lazy_lib_dirs) const {
  return ScanDir(fs::path(project_path), 0, lazy_lib_dirs);
}

bool TreeEntryHidden(const std::string& name) {
  return name == ".gitignore" || name == "project.meta" ||
         name == ".git" || name == ".cache";
}

bool ProjectStore::ReadFile(const std::string& path,
                            std::string* content) const {
  std::ifstream in(path, std::ios::binary);
  if (!in) return false;
  std::ostringstream buffer;
  buffer << in.rdbuf();
  *content = buffer.str();
  return true;
}

bool ProjectStore::WriteFile(const std::string& path,
                             const std::string& content,
                             std::string* error) const {
  if (!WriteText(fs::path(path), content)) {
    if (error) *error = "写入失败：" + path;
    return false;
  }
  return true;
}

bool ProbeWritableDir(const std::string& dir) {
  std::error_code ec;
  fs::create_directories(dir, ec);
  if (ec) return false;
  const fs::path probe = fs::path(dir) / ".tiehuxer-probe";
  if (!WriteText(probe, "ok")) return false;
  fs::remove(probe, ec);
  return true;
}

int ProjectStore::MigrateProjectsFrom(const std::string& other_root,
                                      std::string* error) const {
  if (other_root == root_) return 0;
  if (!EnsureRoot(error)) return -1;
  std::error_code ec;
  int copied = 0;
  // Source Projects/ first (authoritative), then its legacy
  // projects/ for names still missing -- a private store from
  // before the rename, or one whose legacy tree was retained,
  // migrates whole either way. Never overwrite, never delete src.
  for (const char* sub : {"Projects", "projects"}) {
    const fs::path src = fs::path(other_root) / sub;
    if (!fs::is_directory(src, ec)) continue;
    for (const auto& entry : fs::directory_iterator(src, ec)) {
      if (!entry.is_directory()) continue;
      const fs::path dest =
          fs::path(projects_dir()) / entry.path().filename();
      if (fs::exists(dest, ec)) continue;
      fs::copy(entry.path(), dest,
               fs::copy_options::recursive |
                   fs::copy_options::skip_existing,
               ec);
      if (ec) {
        if (error) *error = "迁移项目失败：" + ec.message();
        return -1;
      }
      ++copied;
    }
    if (ec) {
      if (error) *error = "迁移项目失败：" + ec.message();
      return -1;
    }
  }
  return copied;
}

Settings LoadSettings(const std::string& root) {
  Settings settings;
  const std::string text = ReadText(fs::path(root) / "settings.txt");
  auto flag = [&](const char* key, bool fallback) {
    const std::string value = MetaValue(text, key);
    if (value == "1") return true;
    if (value == "0") return false;
    return fallback;
  };
  const std::string mode = MetaValue(text, "theme_mode");
  if (mode == "1") {
    settings.theme_mode = ThemeMode::Light;
  } else if (mode == "2") {
    settings.theme_mode = ThemeMode::Dark;
  } else if (mode == "0") {
    settings.theme_mode = ThemeMode::FollowSystem;
  } else if (flag("dark_theme", false)) {
    settings.theme_mode = ThemeMode::Dark;  // P0 legacy key migration
  }
  settings.show_line_numbers =
      flag("show_line_numbers", settings.show_line_numbers);
  settings.symbol_bar = flag("symbol_bar", settings.symbol_bar);
  settings.welcome_seen = flag("welcome_seen", settings.welcome_seen);
  settings.scheme_seen = flag("scheme_seen", settings.scheme_seen);
  settings.standalone = flag("standalone", settings.standalone);
  const std::string columns = MetaValue(text, "project_columns");
  if (!columns.empty()) {
    try {
      const int value = std::stoi(columns);
      if (value >= 1 && value <= 4) settings.project_columns = value;
    } catch (...) {
    }
  }
  const std::string size = MetaValue(text, "editor_font_size");
  if (!size.empty()) {
    try {
      const float value = std::stof(size);
      if (value >= 8.0F && value <= 32.0F) {
        settings.editor_font_size = value;
      }
    } catch (...) {
    }
  }
  const std::string term_size = MetaValue(text, "terminal_font_size");
  if (!term_size.empty()) {
    try {
      const float value = std::stof(term_size);
      if (value >= 8.0F && value <= 32.0F) {
        settings.terminal_font_size = value;
      }
    } catch (...) {
    }
  }
  const std::string spacing = MetaValue(text, "editor_line_spacing");
  if (!spacing.empty()) {
    try {
      settings.editor_line_spacing = std::stof(spacing);
    } catch (...) {
    }
  }
  if (MetaValue(text, "editor_font") == "1") settings.editor_font = 1;
  {
    const std::string level = MetaValue(text, "build_log_level");
    if (!level.empty()) {
      try {
        const int value = std::stoi(level);
        if (value >= 0 && value <= 3) settings.build_log_level = value;
      } catch (...) {
      }
    }
  }
  // editor_color_<slot>=#AARRGGBB lines (UI-039); unknown slots are
  // kept verbatim so a downgrade never silently drops user colors,
  // validity is judged by core/editor_theme at use time.
  {
    std::istringstream lines(text);
    std::string line;
    const std::string prefix = "editor_color_";
    while (std::getline(lines, line)) {
      if (line.rfind(prefix, 0) != 0) continue;
      const std::size_t eq = line.find('=', prefix.size());
      if (eq == std::string::npos || eq == prefix.size()) continue;
      settings.editor_colors[line.substr(prefix.size(),
                                         eq - prefix.size())] =
          line.substr(eq + 1);
    }
  }
  return settings;
}

bool SaveSettings(const std::string& root, const Settings& settings) {
  std::error_code ec;
  fs::create_directories(root, ec);
  std::ostringstream out;
  out << "theme_mode=" << static_cast<int>(settings.theme_mode) << "\n"
      << "show_line_numbers=" << (settings.show_line_numbers ? 1 : 0) << "\n"
      << "symbol_bar=" << (settings.symbol_bar ? 1 : 0) << "\n"
      << "welcome_seen=" << (settings.welcome_seen ? 1 : 0) << "\n"
      << "scheme_seen=" << (settings.scheme_seen ? 1 : 0) << "\n"
      << "standalone=" << (settings.standalone ? 1 : 0) << "\n"
      << "project_columns=" << settings.project_columns << "\n"
      << "editor_font_size=" << settings.editor_font_size << "\n"
      << "terminal_font_size=" << settings.terminal_font_size << "\n"
      << "editor_line_spacing=" << settings.editor_line_spacing << "\n"
      << "editor_font=" << settings.editor_font << "\n"
      << "build_log_level=" << settings.build_log_level << "\n";
  for (const auto& [slot, hex] : settings.editor_colors) {
    out << "editor_color_" << slot << "=" << hex << "\n";
  }
  return WriteText(fs::path(root) / "settings.txt", out.str());
}

std::string RelativeModifyText(std::int64_t modified_unix,
                               std::int64_t now_unix) {
  std::int64_t diff = now_unix - modified_unix;
  if (diff < 0) diff = 0;
  struct Unit { std::int64_t seconds; const char* name; };
  static const Unit kUnits[] = {
      {365LL * 24 * 3600, "年"}, {30LL * 24 * 3600, "月"},
      {7LL * 24 * 3600, "周"},   {24LL * 3600, "天"},
      {3600, "小时"},            {60, "分钟"},
      {1, "秒"},
  };
  for (const auto& unit : kUnits) {
    if (diff >= unit.seconds) {
      return "修改:" + std::to_string(diff / unit.seconds) + unit.name + "前";
    }
  }
  return "修改:0秒前";
}

}  // namespace tiehuxer::core
