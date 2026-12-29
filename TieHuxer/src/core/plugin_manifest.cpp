#include "plugin_manifest.h"

#include <algorithm>
#include <set>
#include <tuple>
#include <utility>

#include "plugin_sha256.h"

namespace tiehuxer::core::plugin {

const char* TierName(Tier tier) {
  switch (tier) {
    case Tier::Native: return "native";
    case Tier::Script: return "script";
    case Tier::Component: return "component";
  }
  return "?";
}

const char* TierLabelZh(Tier tier) {
  switch (tier) {
    case Tier::Native: return "原生";
    case Tier::Script: return "脚本";
    case Tier::Component: return "组件";
  }
  return "?";
}

bool ParseTier(const std::string& text, Tier* out) {
  if (text == "native") *out = Tier::Native;
  else if (text == "script") *out = Tier::Script;
  else if (text == "component") *out = Tier::Component;
  else return false;
  return true;
}

std::string DefaultExecutionMode(Tier tier) {
  return tier == Tier::Native ? kModeWorkerProcess : kModeSandbox;
}

bool ExecutionModeAllowed(Tier tier, const std::string& mode) {
  if (tier == Tier::Native) {
    return mode == kModeWorkerProcess || mode == kModeInProcess;
  }
  return mode == kModeSandbox;
}

const std::vector<ExtensionPointInfo>& ExtensionPoints() {
  // Tier allowances: project.toolchain is native-only (heavy work),
  // designer.component is component-only, the rest native+script.
  // Real point names from program.json artifacts (host APK bundled
  // plugins, aster-*.rmx, tiecode-plugin-skills confirmed set).
  // designer.component is the one new point (THP-P2); the design
  // draft's tiehuxer.* prefixed names and diagnostics/importer/
  // exporter points do not exist in real packages and were dropped
  // (diagnostics/completion live under project.language.engine).
  static const std::vector<ExtensionPointInfo> kPoints = {
      {"application", "插件入口", true, true, false, 1},
      {"project.manager", "项目管理", true, true, false, 1},
      {"project.language", "语言支持", true, true, false, 1},
      {"project.language.engine", "语言引擎", true, true, false, 1},
      {"project.toolchain", "编译工具链", true, false, false, 1},
      // SDK v7 构建任务扩展点（方案 A）：原生档专属，宿主在
      // aster 一次调用前后两锚点串行执行（plugin_build_task）。
      {"project.buildTask", "构建任务", true, false, false, 1},
      {"project.component", "项目组件", true, true, false, 1},
      {"project.file.creationOption", "新建文件选项", true, true, false, 1},
      {"project.file.openWithEditor", "打开方式", true, true, false, 1},
      {"project.event.fileUi", "文件界面事件", true, true, false, 1},
      {"domain.menu", "菜单动作", true, true, false, 1},
      {"domain.menu.editor.code", "编辑器代码菜单", true, true, false, 1},
      // New points (real host registers these in code only, no
      // manifest point name): bottom-panel tabs (the terminal tab
      // beside 构建/日志 was a user plugin's) and home center
      // entries. See research/PLUGIN-INTERFACES.md §6/§7.
      {"domain.panel", "底部面板页签", true, true, false, 1},
      {"domain.home", "主页入口", true, true, false, 1},
      {"platform.settingsBuilder", "设置页", true, true, true, 1},
      {"designer.component", "设计器组件", false, false, true, 1},
    };
  return kPoints;
}

const ExtensionPointInfo* FindExtensionPoint(const std::string& id) {
  for (const auto& point : ExtensionPoints()) {
    if (id == point.id) return &point;
  }
  return nullptr;
}

bool TierAllowedAtPoint(Tier tier, const ExtensionPointInfo& point) {
  switch (tier) {
    case Tier::Native: return point.allow_native;
    case Tier::Script: return point.allow_script;
    case Tier::Component: return point.allow_component;
  }
  return false;
}

const std::vector<HostServiceInfo>& HostServices() {
  static const std::vector<HostServiceInfo> kServices = {
      {"tiehuxer.host.diagnostics", "诊断上报", "向宿主上报诊断/ lint 结果"},
      {"tiehuxer.host.progress", "进度", "上报长任务进度"},
      {"tiehuxer.host.workspace", "工作区文件",
       "读写工程目录内文件（拒符号链接与隐藏段，原子写）"},
      {"tiehuxer.host.complete", "补全查询", "查询补全数据源"},
      {"tiehuxer.host.editor", "编辑器",
       "当前文档只读快照与经批准的编辑动作"},
      {"tiehuxer.host.designer", "设计器", "当前 ViewSpec 只读与示例状态"},
      {"tiehuxer.host.project", "项目元数据", "读取项目元数据"},
  };
  return kServices;
}

const HostServiceInfo* FindHostService(const std::string& id) {
  for (const auto& service : HostServices()) {
    if (id == service.id) return &service;
  }
  return nullptr;
}

bool IsKnownBuildTarget(const std::string& build_target) {
  return build_target == "apk_activity" ||
         build_target == "apk_native" ||
         build_target == "linux_elf" || build_target == "webpage" ||
         build_target == "plugin_rmx" || build_target == "library";
}

bool IsBuildTaskAnchor(const std::string& anchor) {
  const auto& anchors = BuildTaskAnchors();
  return std::find(anchors.begin(), anchors.end(), anchor) !=
         anchors.end();
}

bool IsFineBuildTaskAnchor(const std::string& anchor) {
  return anchor == "after_lower" || anchor == "after_resources" ||
         anchor == "after_dex" || anchor == "before_package";
}

namespace {

bool IsLowerIdChar(char c) {
  return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' ||
         c == '-';
}

// One dot-separated segment: starts with a letter, then [a-z0-9_-].
bool IsValidIdSegment(const std::string& segment) {
  if (segment.empty()) return false;
  if (segment.front() < 'a' || segment.front() > 'z') return false;
  for (const char c : segment) {
    if (!IsLowerIdChar(c)) return false;
  }
  return true;
}

bool IsValidSettingKey(const std::string& key) {
  if (key.empty() || key.size() > 64) return false;
  if (key.front() < 'a' || key.front() > 'z') return false;
  for (const char c : key) {
    if (!IsLowerIdChar(c)) return false;
  }
  return true;
}

const Json* RequiredField(const Json& object, const char* key,
                          std::vector<std::string>* errors) {
  const Json* value = object.Find(key);
  if (!value) errors->push_back(std::string("清单缺必填字段 ") + key);
  return value;
}

bool ReadString(const Json& object, const char* key, bool required,
                std::string* out, std::vector<std::string>* errors) {
  const Json* value = object.Find(key);
  if (!value) {
    if (required) errors->push_back(std::string("清单缺必填字段 ") + key);
    return false;
  }
  if (!value->IsString()) {
    errors->push_back(std::string("清单字段 ") + key + " 必须是字符串");
    return false;
  }
  *out = value->str;
  return true;
}

bool ReadInt(const Json& object, const char* key, bool required,
             std::int64_t* out, std::vector<std::string>* errors) {
  const Json* value = object.Find(key);
  if (!value) {
    if (required) errors->push_back(std::string("清单缺必填字段 ") + key);
    return false;
  }
  if (!value->IsInt()) {
    errors->push_back(std::string("清单字段 ") + key + " 必须是整数");
    return false;
  }
  *out = value->integer;
  return true;
}

// Unknown fields: ignore and record (warnings), never reject --
// original-host manifests carry fields this host does not model
// yet (file/enabled/scope were exactly that), and a future field
// must not make an otherwise valid package uninstallable.
// Duplicate keys stay an error: ambiguous bytes, not a new field.
void NoteUnknownFields(const Json& object,
                       const std::set<std::string>& allowed,
                       const std::string& where,
                       std::vector<std::string>* errors,
                       std::vector<std::string>* warnings) {
  for (const auto& [key, value] : object.object) {
    (void)value;
    if (!allowed.count(key)) {
      warnings->push_back(where + "含未知字段 " + key +
                          "（已忽略并记录，不拒绝）");
    }
  }
  if (object.HasDuplicateKeys()) {
    errors->push_back(where + "含重复字段");
  }
}

bool IsPackageRelativePath(const std::string& path) {
  return !path.empty() && path.front() != '/' &&
         path.find("..") == std::string::npos &&
         path.find('\\') == std::string::npos;
}

// Segment-accurate relative path (template files, SDK v3): no
// absolute, no backslash, no empty/"."/".." segments. Dotfiles
// (.gitignore) are allowed; the caller refuses reserved targets.
bool IsSafeRelativePath(const std::string& path) {
  if (path.empty() || path.front() == '/' ||
      path.find('\\') != std::string::npos) {
    return false;
  }
  std::size_t start = 0;
  while (start <= path.size()) {
    const std::size_t slash = path.find('/', start);
    const std::string segment = path.substr(
        start, slash == std::string::npos ? std::string::npos
                                          : slash - start);
    if (segment.empty() || segment == "." || segment == "..") {
      return false;
    }
    if (slash == std::string::npos) break;
    start = slash + 1;
  }
  return true;
}

bool ReadStringArray(const Json& object, const char* key,
                     std::vector<std::string>* out,
                     std::vector<std::string>* errors) {
  const Json* value = object.Find(key);
  if (!value) return false;
  if (!value->IsArray()) {
    errors->push_back(std::string("清单字段 ") + key + " 必须是字符串数组");
    return false;
  }
  std::set<std::string> seen;
  for (const Json& item : value->array) {
    if (!item.IsString() || item.str.empty()) {
      errors->push_back(std::string("清单字段 ") + key +
                        " 元素必须是非空字符串");
      continue;
    }
    if (!seen.insert(item.str).second) {
      errors->push_back(std::string("清单字段 ") + key + " 重复「" +
                        item.str + "」");
    }
    out->push_back(item.str);
  }
  return true;
}

bool ReadOrder(const Json& object, int* out,
               std::vector<std::string>* errors) {
  std::int64_t order = 0;
  if (!ReadInt(object, "order", false, &order, errors)) return false;
  if (order < -100000 || order > 100000) {
    errors->push_back("清单 order 超出范围（-100000..100000）");
    return false;
  }
  *out = static_cast<int>(order);
  return true;
}

void CheckIconPath(const std::string& icon, const std::string& where,
                   std::vector<std::string>* errors) {
  if (!icon.empty() && !IsPackageRelativePath(icon)) {
    errors->push_back(where + ".icon「" + icon + "」必须是包内相对路径");
  }
}

// Badge: "host:<resource>" names a host icon (builtin manager
// dogfood form); anything else must be a package-relative path,
// same rule as icon.
void CheckBadgePath(const std::string& badge, const std::string& where,
                    std::vector<std::string>* errors) {
  if (badge.empty() || badge.rfind("host:", 0) == 0) return;
  if (!IsPackageRelativePath(badge)) {
    errors->push_back(where + ".badge「" + badge +
                      "」必须是 host:<资源> 或包内相对路径");
  }
}

// build_target/toolchain pair shared by project_type and
// run_configs: target must name a host toolchain target (a plugin
// toolchain still builds one of these product forms -- "library"
// is the rope-package/library product form a plugin toolchain
// exports, never fed to the aster compiler -- or declares
// no build_target and its build configs fail closed by name);
// toolchain is "" / "aster" (host) or a plugin toolchain id.
void CheckBuildDispatch(const std::string& build_target,
                        const std::string& toolchain,
                        const std::string& where,
                        std::vector<std::string>* errors) {
  if (!build_target.empty() && !IsKnownBuildTarget(build_target)) {
    errors->push_back(where + ".build_target「" + build_target +
                      "」无效：apk_activity / apk_native / "
                      "linux_elf / webpage / plugin_rmx / library");
  }
  if (!toolchain.empty() && toolchain != "aster" &&
      !IsValidSettingKey(toolchain)) {
    errors->push_back(where + ".toolchain「" + toolchain +
                      "」无效：aster 或小写 ASCII 工具链 id");
  }
}

void CheckFileExtensions(const std::vector<std::string>& extensions,
                         const std::string& where,
                         std::vector<std::string>* errors) {
  for (const std::string& ext : extensions) {
    if (ext.size() < 2 || ext.front() != '.') {
      errors->push_back(where + " 文件扩展名「" + ext +
                        "」无效：须为 .t 形态");
    }
  }
}

// Parsers for the new-system data declarations
// (research/PLUGIN-INTERFACES.md). Each returns false only when the
// block is not an object; field problems accumulate in errors.
bool ParseUiDecl(const Json& item, UiContributionDecl* ui,
                 std::vector<std::string>* errors,
                 std::vector<std::string>* warnings) {
  if (!item.IsObject()) {
    errors->push_back("ui 必须是对象");
    return false;
  }
  NoteUnknownFields(item,
                      {"id", "title", "icon", "order", "group", "content",
                       "when"},
                      "ui 声明", errors, warnings);
  if (ReadString(item, "id", true, &ui->id, errors) &&
      !IsValidSettingKey(ui->id)) {
    errors->push_back("ui.id「" + ui->id + "」无效：小写 ASCII 标识");
  }
  if (ReadString(item, "title", true, &ui->title, errors) &&
      ui->title.empty()) {
    errors->push_back("ui.title 不能为空（菜单/页签/入口标题）");
  }
  ReadString(item, "icon", false, &ui->icon, errors);
  CheckIconPath(ui->icon, "ui", errors);
  ReadOrder(item, &ui->order, errors);
  ReadString(item, "group", false, &ui->group, errors);
  if (ReadString(item, "content", false, &ui->content, errors) &&
      ui->content != "log" && ui->content != "list") {
    errors->push_back("ui.content「" + ui->content +
                      "」无效：log / list（底部面板页签内容形态）");
  }
  if (const Json* when = item.Find("when")) {
    if (!when->IsObject()) {
      errors->push_back("ui.when 必须是对象");
    } else {
      NoteUnknownFields(
          *when,
          {"project_types", "file_extensions", "requires_selection",
           "target"},
          "ui.when", errors, warnings);
      ReadStringArray(*when, "project_types", &ui->when.project_types,
                      errors);
      ReadStringArray(*when, "file_extensions",
                      &ui->when.file_extensions, errors);
      CheckFileExtensions(ui->when.file_extensions, "ui.when", errors);
      if (const Json* selection = when->Find("requires_selection")) {
        if (!selection->IsBool()) {
          errors->push_back("ui.when.requires_selection 必须是布尔值");
        } else {
          ui->when.requires_selection = selection->boolean;
        }
      }
      if (ReadString(*when, "target", false, &ui->when.target, errors) &&
          ui->when.target != "file" && ui->when.target != "directory" &&
          ui->when.target != "any") {
        errors->push_back("ui.when.target「" + ui->when.target +
                          "」无效：file / directory / any");
      }
    }
  }
  return true;
}

bool ParseLanguageDecl(const Json& item, LanguageDecl* language,
                       std::vector<std::string>* errors,
                 std::vector<std::string>* warnings) {
  if (!item.IsObject()) {
    errors->push_back("language 必须是对象");
    return false;
  }
  NoteUnknownFields(
      item, {"id", "file_extensions", "capabilities", "symbols", "dynamic"},
      "language 声明", errors, warnings);
  if (const Json* dynamic = item.Find("dynamic")) {
    if (dynamic->IsBool()) {
      language->dynamic = dynamic->boolean;
    } else {
      errors->push_back("language.dynamic 必须是布尔值");
    }
  }
  if (ReadString(item, "id", true, &language->id, errors) &&
      !IsValidSettingKey(language->id)) {
    errors->push_back("language.id「" + language->id +
                      "」无效：小写 ASCII 标识");
  }
  ReadStringArray(item, "file_extensions", &language->file_extensions,
                  errors);
  CheckFileExtensions(language->file_extensions, "language", errors);
  ReadStringArray(item, "capabilities", &language->capabilities, errors);
  for (const std::string& capability : language->capabilities) {
    if (capability != "completion" && capability != "diagnostics" &&
        capability != "hover" && capability != "definition") {
      errors->push_back("language.capabilities 含未知能力「" + capability +
                        "」：completion / diagnostics / hover / definition");
    }
  }
  if (const Json* symbols = item.Find("symbols")) {
    if (!symbols->IsArray()) {
      errors->push_back("language.symbols 必须是数组");
    } else if (symbols->array.size() > 2000) {
      errors->push_back("language.symbols 超过上限 2000（静态符号表）");
    } else {
      std::set<std::pair<std::string, std::string>> seen;
      for (const Json& entry : symbols->array) {
        if (!entry.IsObject()) {
          errors->push_back("language.symbols 元素必须是对象");
          continue;
        }
        NoteUnknownFields(entry, {"label", "kind", "detail", "insert_text"},
                            "language 符号", errors, warnings);
        CompletionSymbolDecl symbol;
        if (!ReadString(entry, "label", true, &symbol.label, errors) ||
            symbol.label.empty()) {
          errors->push_back("language 符号缺 label");
          continue;
        }
        if (ReadString(entry, "kind", true, &symbol.kind, errors) &&
            symbol.kind != "keyword" && symbol.kind != "snippet" &&
            symbol.kind != "type" && symbol.kind != "function" &&
            symbol.kind != "property" && symbol.kind != "member") {
          errors->push_back("language 符号「" + symbol.label + "」kind「" +
                            symbol.kind + "」无效");
        }
        ReadString(entry, "detail", false, &symbol.detail, errors);
        ReadString(entry, "insert_text", false, &symbol.insert_text,
                   errors);
        if (!seen.insert({symbol.label, symbol.insert_text}).second) {
          errors->push_back("language 符号重复「" + symbol.label + "」");
        }
        language->symbols.push_back(std::move(symbol));
      }
    }
  }
  return true;
}

bool ParseRunConfigDecl(const Json& item, RunConfigDecl* config,
                        std::vector<std::string>* errors,
                 std::vector<std::string>* warnings) {
  if (!item.IsObject()) {
    errors->push_back("run_configs 元素必须是对象");
    return false;
  }
  NoteUnknownFields(item,
                      {"id", "title", "icon", "kind", "action", "order",
                       "project_types", "build_target", "toolchain"},
                      "run_configs 声明", errors, warnings);
  if (ReadString(item, "id", true, &config->id, errors) &&
      !IsValidSettingKey(config->id)) {
    errors->push_back("run_configs.id「" + config->id +
                      "」无效：小写 ASCII 标识");
  }
  if (ReadString(item, "title", true, &config->title, errors) &&
      config->title.empty()) {
    errors->push_back("run_configs.title 不能为空（运行配置标题）");
  }
  ReadString(item, "icon", false, &config->icon, errors);
  CheckIconPath(config->icon, "run_configs", errors);
  if (ReadString(item, "kind", true, &config->kind, errors) &&
      config->kind != "debug" && config->kind != "release" &&
      config->kind != "designer" && config->kind != "custom") {
    errors->push_back("run_configs.kind「" + config->kind +
                      "」无效：debug / release / designer / custom");
  }
  if (ReadString(item, "action", false, &config->action, errors) &&
      !config->action.empty() && config->action != "build_install" &&
      config->action != "build_terminal" &&
      config->action != "build_preview" &&
      config->action != "build_only" &&
      config->action != "plugin_dev" &&
      config->action != "plugin_pack" && config->action != "designer" &&
      config->action != "custom") {
    errors->push_back("run_configs.action「" + config->action +
                      "」无效：build_install / build_terminal / "
                      "build_preview / build_only / plugin_dev / "
                      "plugin_pack / designer / custom");
  }
  ReadOrder(item, &config->order, errors);
  ReadStringArray(item, "project_types", &config->project_types, errors);
  ReadString(item, "build_target", false, &config->build_target, errors);
  ReadString(item, "toolchain", false, &config->toolchain, errors);
  CheckBuildDispatch(config->build_target, config->toolchain,
                     "run_configs", errors);
  return true;
}

// designer_surface on project.manager (plugin-declared, host-
// rendered surface). Unknown kind: refused by name + ignored
// (warning, returns false) -- forward compatibility, the plugin
// keeps its script designer/custom action. A known kind with a
// bad model_dir is a hard schema error (path escape must never
// reach the host surface).
bool ParseDesignerSurfaceDecl(const Json& item,
                              DesignerSurfaceDecl* surface,
                              std::vector<std::string>* errors,
                              std::vector<std::string>* warnings) {
  if (!item.IsObject()) {
    errors->push_back("designer_surface 必须是对象");
    return false;
  }
  NoteUnknownFields(item, {"kind", "title", "model_dir"},
                      "designer_surface 声明", errors, warnings);
  if (!ReadString(item, "kind", true, &surface->kind, errors)) {
    return false;
  }
  if (surface->kind != "drawlib") {
    warnings->push_back("designer_surface.kind「" + surface->kind +
                        "」未知，已拒绝并忽略该声明（宿主只认 "
                        "drawlib；运行配置回退脚本动作）");
    return false;
  }
  ReadString(item, "title", false, &surface->title, errors);
  if (ReadString(item, "model_dir", true, &surface->model_dir,
                 errors) &&
      !IsSafeRelativePath(surface->model_dir)) {
    errors->push_back("designer_surface.model_dir「" +
                      surface->model_dir +
                      "」无效：工程内相对路径（拒绝对路径与 ..）");
  }
  return true;
}

bool ParseEditorDecl(const Json& item, FileEditorDecl* editor,
                     std::vector<std::string>* errors,
                 std::vector<std::string>* warnings) {
  if (!item.IsObject()) {
    errors->push_back("editor 必须是对象");
    return false;
  }
  NoteUnknownFields(item, {"id", "title", "file_extensions", "priority"},
                      "editor 声明", errors, warnings);
  if (ReadString(item, "id", true, &editor->id, errors) &&
      !IsValidSettingKey(editor->id)) {
    errors->push_back("editor.id「" + editor->id + "」无效：小写 ASCII 标识");
  }
  if (ReadString(item, "title", true, &editor->title, errors) &&
      editor->title.empty()) {
    errors->push_back("editor.title 不能为空（打开方式标题）");
  }
  ReadStringArray(item, "file_extensions", &editor->file_extensions,
                  errors);
  if (editor->file_extensions.empty()) {
    errors->push_back("editor.file_extensions 不能为空（打开方式按扩展名匹配）");
  }
  CheckFileExtensions(editor->file_extensions, "editor", errors);
  std::int64_t priority = 0;
  if (ReadInt(item, "priority", false, &priority, errors)) {
    if (priority < -1000 || priority > 1000) {
      errors->push_back("editor.priority 超出范围（-1000..1000）");
    } else {
      editor->priority = static_cast<int>(priority);
    }
  }
  return true;
}

bool ParseCreationDecl(const Json& item, CreationOptionDecl* creation,
                       std::vector<std::string>* errors,
                 std::vector<std::string>* warnings) {
  if (!item.IsObject()) {
    errors->push_back("creation 必须是对象");
    return false;
  }
  NoteUnknownFields(
      item, {"id", "title", "file_name_template", "content_template"},
      "creation 声明", errors, warnings);
  if (ReadString(item, "id", true, &creation->id, errors) &&
      !IsValidSettingKey(creation->id)) {
    errors->push_back("creation.id「" + creation->id +
                      "」无效：小写 ASCII 标识");
  }
  if (ReadString(item, "title", true, &creation->title, errors) &&
      creation->title.empty()) {
    errors->push_back("creation.title 不能为空（新建文件选项标题）");
  }
  if (ReadString(item, "file_name_template", true,
                 &creation->file_name_template, errors) &&
      (creation->file_name_template.empty() ||
       creation->file_name_template.find('/') != std::string::npos ||
       creation->file_name_template.find("..") != std::string::npos)) {
    errors->push_back("creation.file_name_template「" +
                      creation->file_name_template +
                      "」无效：须为不带路径的文件名模板");
  }
  ReadString(item, "content_template", false, &creation->content_template,
             errors);
  return true;
}

bool ParseComponentDecl(const Json& item, DesignerComponentDecl* component,
                        std::vector<std::string>* errors,
                        std::vector<std::string>* warnings) {
  if (!item.IsObject()) {
    errors->push_back("component 必须是对象");
    return false;
  }
  NoteUnknownFields(item,
                    {"name", "title", "category", "icon", "container",
                     "draggable", "layout", "preview", "properties",
                     "events"},
                    "component 声明", errors, warnings);
  if (ReadString(item, "name", true, &component->name, errors) &&
      component->name.empty()) {
    errors->push_back("component.name 不能为空（组件种名）");
  }
  ReadString(item, "title", false, &component->title, errors);
  ReadString(item, "category", false, &component->category, errors);
  ReadString(item, "icon", false, &component->icon, errors);
  CheckIconPath(component->icon, "component", errors);
  for (const char* key : {"container", "draggable"}) {
    if (const Json* value = item.Find(key)) {
      if (!value->IsBool()) {
        errors->push_back(std::string("component.") + key +
                          " 必须是布尔值");
      } else if (std::string(key) == "container") {
        component->container = value->boolean;
      } else {
        component->draggable = value->boolean;
      }
    }
  }
  ReadString(item, "layout", false, &component->layout_mode, errors);
  if (!component->layout_mode.empty() &&
      component->layout_mode != "纵向" &&
      component->layout_mode != "横向" &&
      component->layout_mode != "堆叠" &&
      component->layout_mode != "滚动" &&
      component->layout_mode != "流式" &&
      component->layout_mode != "分栏") {
    errors->push_back("component.layout「" + component->layout_mode +
                      "」无效：纵向/横向/堆叠/滚动/流式/分栏");
  }
  if (!component->layout_mode.empty() && !component->container) {
    errors->push_back("component.layout 只对 container 组件有意义");
  }
  if (const Json* preview = item.Find("preview")) {
    if (!preview->IsObject()) {
      errors->push_back("component.preview 必须是对象");
    } else {
      NoteUnknownFields(*preview,
                        {"shape", "corner", "primary", "on_primary",
                         "text"},
                        "component.preview", errors, warnings);
      ReadString(*preview, "shape", false, &component->preview_shape,
                 errors);
      static const char* kShapes[] = {"文本", "按钮", "输入", "开关",
                                      "复选", "导航", "卡片", "列表",
                                      "评分"};
      if (!component->preview_shape.empty() &&
          std::find(std::begin(kShapes), std::end(kShapes),
                    component->preview_shape) == std::end(kShapes)) {
        errors->push_back("component.preview.shape「" +
                          component->preview_shape +
                          "」无效：文本/按钮/输入/开关/复选/导航/卡片/列表/评分");
      }
      if (const Json* corner = preview->Find("corner")) {
        if (!corner->IsNumber() || corner->number < 0 ||
            corner->number > 200) {
          errors->push_back(
              "component.preview.corner 必须是 0..200 的数（dp）");
        } else {
          component->preview_corner = corner->number;
        }
      }
      auto read_token = [&](const char* key, std::string* out) {
        if (!ReadString(*preview, key, false, out, errors)) return;
        const std::string& hex = *out;
        bool ok = (hex.size() == 7 || hex.size() == 9) &&
                  hex.front() == '#';
        for (std::size_t i = 1; ok && i < hex.size(); ++i) {
          const char c = hex[i];
          ok = (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') ||
               (c >= 'A' && c <= 'F');
        }
        if (!ok) {
          errors->push_back(std::string("component.preview.") + key +
                            "「" + hex +
                            "」无效：须为 #RRGGBB 或 #AARRGGBB");
          out->clear();
        }
      };
      read_token("primary", &component->preview_primary);
      read_token("on_primary", &component->preview_on_primary);
      read_token("text", &component->preview_text);
    }
  }
  if (const Json* events = item.Find("events")) {
    if (!events->IsArray()) {
      errors->push_back("component.events 必须是数组");
    } else {
      std::set<std::string> seen;
      for (const Json& entry : events->array) {
        ComponentEventDecl event;
        if (entry.IsString()) {
          event.name = entry.str;  // legacy bare-name form
        } else if (entry.IsObject()) {
          NoteUnknownFields(entry, {"name", "params", "return"},
                            "component 事件", errors, warnings);
          ReadString(entry, "name", true, &event.name, errors);
          ReadString(entry, "params", false, &event.params, errors);
          ReadString(entry, "return", false, &event.return_type, errors);
        } else {
          errors->push_back(
              "component.events 元素必须是字符串或 {name,params,return}");
          continue;
        }
        if (event.name.empty()) {
          errors->push_back("component 事件缺 name");
          continue;
        }
        if (!seen.insert(event.name).second) {
          errors->push_back("component 事件重复「" + event.name + "」");
        }
        component->events.push_back(std::move(event));
      }
    }
  }
  if (const Json* properties = item.Find("properties")) {
    if (!properties->IsArray()) {
      errors->push_back("component.properties 必须是数组");
    } else {
      std::set<std::string> seen;
      for (const Json& entry : properties->array) {
        if (!entry.IsObject()) {
          errors->push_back("component.properties 元素必须是对象");
          continue;
        }
        NoteUnknownFields(
            entry,
            {"name", "type", "group", "default", "min", "max", "options"},
            "component 属性", errors, warnings);
        ComponentPropertyDecl property;
        if (!ReadString(entry, "name", true, &property.name, errors) ||
            property.name.empty()) {
          errors->push_back("component 属性缺 name");
          continue;
        }
        if (!seen.insert(property.name).second) {
          errors->push_back("component 属性重复「" + property.name + "」");
        }
        if (!ReadString(entry, "type", true, &property.type, errors)) {
          continue;
        }
        if (property.type != "boolean" && property.type != "integer" &&
            property.type != "number" && property.type != "string" &&
            property.type != "enum") {
          errors->push_back("component 属性「" + property.name + "」type「" +
                            property.type + "」无效");
          continue;
        }
        ReadString(entry, "group", false, &property.group, errors);
        const Json* default_value = entry.Find("default");
        if (!default_value) {
          errors->push_back("component 属性「" + property.name +
                            "」缺 default");
          continue;
        }
        property.default_value = *default_value;
        std::int64_t bound = 0;
        if (ReadInt(entry, "min", false, &bound, errors)) {
          property.has_min = true;
          property.min_value = bound;
        }
        if (ReadInt(entry, "max", false, &bound, errors)) {
          property.has_max = true;
          property.max_value = bound;
        }
        ReadStringArray(entry, "options", &property.options, errors);
        if (property.type == "number") {
          if (!property.default_value.IsNumber()) {
            errors->push_back("component 属性「" + property.name +
                              "」default 无效：必须是数");
          } else if (property.has_min &&
                     property.default_value.number < property.min_value) {
            errors->push_back("component 属性「" + property.name +
                              "」default 无效：小于下限");
          } else if (property.has_max &&
                     property.default_value.number > property.max_value) {
            errors->push_back("component 属性「" + property.name +
                              "」default 无效：大于上限");
          }
        } else {
          // Reuse the settings value validator: same type system.
          SettingDecl probe;
          probe.key = property.name;
          probe.type = property.type;
          probe.has_min = property.has_min;
          probe.has_max = property.has_max;
          probe.min_value = property.min_value;
          probe.max_value = property.max_value;
          probe.options = property.options;
          const std::string value_error =
              ValidateSettingValue(probe, property.default_value);
          if (!value_error.empty()) {
            errors->push_back("component 属性「" + property.name +
                              "」default 无效：" + value_error);
          }
        }
        component->properties.push_back(std::move(property));
      }
    }
  }
  return true;
}

// SDK v7 build_task declaration (project.buildTask only).
bool ParseBuildTaskDecl(const Json& item, BuildTaskDecl* task,
                        std::vector<std::string>* errors,
                        std::vector<std::string>* warnings) {
  if (!item.IsObject()) {
    errors->push_back("build_task 必须是对象");
    return false;
  }
  NoteUnknownFields(item,
                    {"id", "title", "anchor", "depends_on", "inputs",
                     "outputs", "on_failure"},
                    "build_task 声明", errors, warnings);
  if (ReadString(item, "id", true, &task->id, errors) &&
      !IsValidSettingKey(task->id)) {
    errors->push_back("build_task.id「" + task->id +
                      "」无效：小写 ASCII 标识（插件内唯一）");
  }
  if (ReadString(item, "title", true, &task->title, errors) &&
      task->title.empty()) {
    errors->push_back("build_task「" + task->id + "」title 不能为空");
  }
  if (ReadString(item, "anchor", true, &task->anchor, errors) &&
      !IsBuildTaskAnchor(task->anchor)) {
    errors->push_back(
        "build_task「" + task->id + "」anchor「" + task->anchor +
        "」无效：before_compile / after_lower / after_resources / "
        "after_dex / before_package / after_package");
  }
  ReadStringArray(item, "depends_on", &task->depends_on, errors);
  for (const std::string& dep : task->depends_on) {
    const std::size_t slash = dep.find('/');
    const bool qualified = slash != std::string::npos;
    const std::string plugin_part =
        qualified ? dep.substr(0, slash) : std::string{};
    const std::string task_part =
        qualified ? dep.substr(slash + 1) : dep;
    if (!IsValidSettingKey(task_part) ||
        (qualified && !IsValidPluginId(plugin_part))) {
      errors->push_back("build_task「" + task->id + "」depends_on「" +
                        dep +
                        "」无效：任务 id 或 <插件id>/<任务id>");
    }
    if (!qualified && dep == task->id) {
      errors->push_back("build_task「" + task->id +
                        "」depends_on 不能依赖自身");
    }
  }
  ReadStringArray(item, "inputs", &task->inputs, errors);
  ReadStringArray(item, "outputs", &task->outputs, errors);
  for (const std::string& input : task->inputs) {
    if (!IsSafeRelativePath(input)) {
      errors->push_back("build_task「" + task->id + "」inputs「" +
                        input + "」无效：工程内相对路径");
    }
  }
  for (const std::string& output : task->outputs) {
    if (!IsSafeRelativePath(output) || output == "project.meta" ||
        output == "project.json" ||
        output.rfind(".git/", 0) == 0 ||
        output.rfind("绳包/", 0) == 0) {
      errors->push_back("build_task「" + task->id + "」outputs「" +
                        output +
                        "」无效：工程内相对路径，且不得写 "
                        "project.meta/project.json/.git/绳包");
    }
  }
  ReadString(item, "on_failure", false, &task->on_failure, errors);
  if (task->on_failure != "fail_build" &&
      task->on_failure != "warn_only") {
    errors->push_back("build_task「" + task->id + "」on_failure「" +
                      task->on_failure +
                      "」无效：fail_build / warn_only");
  }
  return true;
}

bool IsUiPoint(const std::string& point) {
  return point == "domain.menu" || point == "domain.menu.editor.code" ||
         point == "project.event.fileUi" || point == "domain.panel" ||
         point == "domain.home";
}

}  // namespace

bool IsValidPluginId(const std::string& id) {
  if (id.size() < 3 || id.size() > 128) return false;
  std::size_t start = 0;
  int segments = 0;
  while (start <= id.size()) {
    const std::size_t dot = id.find('.', start);
    const std::string segment = id.substr(
        start, dot == std::string::npos ? std::string::npos : dot - start);
    if (!IsValidIdSegment(segment)) return false;
    ++segments;
    if (dot == std::string::npos) break;
    start = dot + 1;
  }
  // Namespaced ids only (example.hello-menu), so two authors cannot
  // collide on a bare word.
  return segments >= 2;
}

ManifestParseResult ParseManifest(const std::string& json_text) {
  ManifestParseResult result;
  std::vector<std::string>& errors = result.errors;
  PluginManifest& m = result.manifest;

  const JsonParseResult parsed = ParseJson(json_text);
  if (!parsed.ok) {
    errors.push_back("META-INF/program.json 不是合法 JSON：" + parsed.error);
    return result;
  }
  const Json& root = parsed.value;
  if (!root.IsObject()) {
    errors.push_back("META-INF/program.json 顶层必须是对象");
    return result;
  }
  // Real program.json fields plus the marked new-system additions.
  NoteUnknownFields(
      root,
      {"id", "name", "engine", "description", "versionCode", "versionName",
       "minSupport", "vendor", "parent", "file", "enabled", "main",
       "extension",
       "open",
       // New-system additions (not in real .rmx manifests):
       "target", "page_size", "execution_modes", "services", "settings",
       "sdkVersion"},
      "清单", &errors, &result.warnings);

  // THP-2 version gate. Checked even when other fields are broken, so
  // an old package always gets the version explanation, not a pile of
  // schema noise hiding the real reason. Real values: 1 = 结绳 4.6
  // (4.7 之前的老插件), 2 = 结绳 4.7, 3 = TieHuxer new system.
  std::int64_t min_support = 0;
  if (ReadInt(root, "minSupport", true, &min_support, &errors)) {
    m.min_support = static_cast<int>(min_support);
    if (min_support == 1) {
      errors.push_back(
          "旧版本插件不兼容：minSupport=1（结绳 4.7 之前的老插件），"
          "TieHuxer 只接受 minSupport=3，请按新插件体系重写");
    } else if (min_support == 2) {
      errors.push_back(
          "旧版本插件不兼容：minSupport=2（结绳 4.7 插件），"
          "TieHuxer 只接受 minSupport=3，请按新插件体系重写");
    } else if (min_support > kHostMinSupport) {
      errors.push_back("插件要求 minSupport=" +
                       std::to_string(min_support) +
                       "，高于宿主支持的 " +
                       std::to_string(kHostMinSupport) +
                       "，需要更新 TieHuxer");
    } else if (min_support < 1) {
      errors.push_back("清单 minSupport=" + std::to_string(min_support) +
                       " 无效，TieHuxer 只接受 minSupport=3");
    }
  }

  // Optional sdkVersion (SDK iterates with the host): provenance,
  // not a gate -- absent/older packages still parse and install;
  // only a non-positive value is malformed. Packing upgrades it
  // (plugin_project.cpp), a newer-than-host value is refused there.
  {
    std::int64_t sdk_version = 0;
    if (ReadInt(root, "sdkVersion", false, &sdk_version, &errors)) {
      if (sdk_version < 1) {
        errors.push_back("清单 sdkVersion=" +
                          std::to_string(sdk_version) +
                          " 无效，须为正整数（或省略）");
      } else {
        m.sdk_version = static_cast<int>(sdk_version);
      }
    }
  }

  // Engine is the real tier discriminator: "plugin" (DEX) and "js"
  // (Rhino) are the legacy engines and are rejected even if a package
  // claims minSupport=3; new packages declare script/component/native.
  bool tier_known = false;
  if (ReadString(root, "engine", true, &m.engine, &errors)) {
    if (m.engine == "plugin") {
      errors.push_back(
          "旧插件引擎不兼容：engine=plugin（DEX 插件），TieHuxer 只接受 "
          "engine=script/component/native，请按新插件体系重写");
    } else if (m.engine == "js") {
      errors.push_back(
          "旧插件引擎不兼容：engine=js（Rhino JS 插件），TieHuxer 只接受 "
          "engine=script/component/native，请按脚本档重写");
    } else {
      tier_known = ParseTier(m.engine, &m.tier);
      if (!tier_known) {
        errors.push_back("清单 engine「" + m.engine +
                         "」无效：须为 script / component / native");
      }
    }
  }

  if (ReadString(root, "id", true, &m.id, &errors) &&
      !IsValidPluginId(m.id)) {
    errors.push_back("清单 id「" + m.id +
                     "」无效：须为小写 ASCII 点分标识（如 studio.aster）");
  }
  if (ReadString(root, "name", true, &m.name, &errors) && m.name.empty()) {
    errors.push_back("清单 name 不能为空（插件显示名）");
  }
  ReadString(root, "description", false, &m.description, &errors);
  if (ReadInt(root, "versionCode", true, &m.version_code, &errors) &&
      m.version_code < 1) {
    errors.push_back("清单 versionCode 须为正整数");
  }
  if (ReadString(root, "versionName", true, &m.version_name, &errors) &&
      m.version_name.empty()) {
    errors.push_back("清单 versionName 不能为空");
  }
  if (const Json* vendor = root.Find("vendor")) {
    if (!vendor->IsObject()) {
      errors.push_back("清单 vendor 必须是对象");
    } else {
      NoteUnknownFields(*vendor, {"name", "email", "url"}, "vendor",
                          &errors, &result.warnings);
      ReadString(*vendor, "name", false, &m.vendor_name, &errors);
      ReadString(*vendor, "email", false, &m.vendor_email, &errors);
      ReadString(*vendor, "url", false, &m.vendor_url, &errors);
    }
  }
  if (ReadString(root, "parent", false, &m.parent, &errors) &&
      !m.parent.empty() && !IsValidPluginId(m.parent)) {
    errors.push_back("清单 parent「" + m.parent + "」不是合法插件 id");
  }
  ReadString(root, "file", false, &m.file, &errors);
  if (const Json* enabled = root.Find("enabled")) {
    if (!enabled->IsBool()) {
      errors.push_back("清单 enabled 必须是布尔值（缺省=启用）");
    } else {
      m.has_enabled = true;
      m.enabled = enabled->boolean;
    }
  }

  ReadString(root, "target", false, &m.target, &errors);
  ReadString(root, "page_size", false, &m.page_size, &errors);
  ReadString(root, "main", false, &m.main, &errors);
  if (tier_known && m.tier == Tier::Native) {
    if (m.target.empty()) {
      errors.push_back("原生插件清单缺 target（一包一个 ABI）");
    } else if (m.target != "android-arm64-v8a") {
      errors.push_back("原生插件 target「" + m.target +
                       "」不受支持：宿主只接受 android-arm64-v8a");
    }
    if (!m.page_size.empty() && m.page_size != "4k" &&
        m.page_size != "16k" && m.page_size != "any") {
      errors.push_back("清单 page_size「" + m.page_size +
                       "」无效：须为 4k / 16k / any");
    }
    if (m.main.empty()) m.main = "plugin.so";
  }
  if (tier_known && m.tier != Tier::Native) {
    if (!m.target.empty()) {
      errors.push_back(std::string(TierLabelZh(m.tier)) +
                       "插件清单不应带 target（字节码与 ABI 解耦）");
    }
    if (!m.page_size.empty()) {
      errors.push_back(std::string(TierLabelZh(m.tier)) +
                       "插件清单不应带 page_size");
    }
    if (m.main.empty()) {
      errors.push_back(std::string(TierLabelZh(m.tier)) +
                       "插件清单缺 main（入口源码文件）");
    }
  }
  if (!m.main.empty() &&
      (m.main.front() == '/' || m.main.find("..") != std::string::npos ||
       m.main.find('\\') != std::string::npos)) {
    errors.push_back("清单 main「" + m.main + "」必须是包内相对路径");
  }

  if (const Json* modes = root.Find("execution_modes")) {
    if (!modes->IsArray()) {
      errors.push_back("清单 execution_modes 必须是数组");
    } else {
      std::set<std::string> seen;
      for (const Json& mode : modes->array) {
        if (!mode.IsString()) {
          errors.push_back("清单 execution_modes 元素必须是字符串");
          continue;
        }
        if (tier_known && !ExecutionModeAllowed(m.tier, mode.str)) {
          errors.push_back("清单 execution_modes 含「" + mode.str +
                           "」，对" + TierLabelZh(m.tier) + "档无效");
        }
        if (!seen.insert(mode.str).second) {
          errors.push_back("清单 execution_modes 重复「" + mode.str + "」");
        }
        m.execution_modes.push_back(mode.str);
      }
      if (tier_known && m.tier != Tier::Native && !modes->array.empty()) {
        errors.push_back(std::string(TierLabelZh(m.tier)) +
                         "插件不应声明 execution_modes（沙箱单模式）");
      }
    }
  }

  if (const Json* extensions = RequiredField(root, "extension", &errors)) {
    if (!extensions->IsArray() || extensions->array.empty()) {
      errors.push_back("清单 extension 必须是非空数组");
    } else {
      std::set<std::pair<std::string, std::string>> seen;
      for (const Json& item : extensions->array) {
        if (!item.IsObject()) {
          errors.push_back("清单 extension 元素必须是对象");
          continue;
        }
        NoteUnknownFields(item,
                            {"point", "class", "scope", "tool",
                             "project_type",
                             // New-system data declarations
                             // (PLUGIN-INTERFACES.md):
                             "ui", "language", "run_configs", "editor",
                             "creation", "component", "build_task",
                             "designer_surface"},
                            "扩展点声明", &errors, &result.warnings);
        ExtensionDecl decl;
        if (!ReadString(item, "point", true, &decl.point, &errors)) {
          continue;
        }
        if (!ReadString(item, "class", true, &decl.class_name, &errors) ||
            decl.class_name.empty()) {
          errors.push_back("扩展点「" + decl.point +
                           "」声明缺 class（工厂/入口类名）");
          continue;
        }
        ReadString(item, "tool", false, &decl.tool, &errors);
        if (const Json* scope = item.Find("scope")) {
          if (!scope->IsObject()) {
            errors.push_back("扩展点「" + decl.point +
                             "」scope 必须是对象");
          } else {
            NoteUnknownFields(*scope, {"unit", "identifiers"}, "scope",
                                &errors, &result.warnings);
            ReadString(*scope, "unit", false, &decl.scope_unit, &errors);
            ReadString(*scope, "identifiers", false,
                       &decl.scope_identifiers, &errors);
          }
        }
        if (const Json* project_type = item.Find("project_type")) {
          if (decl.point != "project.manager") {
            errors.push_back("project_type 只能声明在 project.manager "
                             "扩展点上（当前是 " +
                             decl.point + "）");
          } else if (!project_type->IsObject()) {
            errors.push_back("project_type 必须是对象");
          } else {
            decl.has_project_type = true;
            NoteUnknownFields(
                *project_type,
                {"identifier", "name", "category", "icon", "templates",
                 "create_fields", "build_target", "toolchain",
                 "badge"},
                "project_type", &errors, &result.warnings);
            ProjectTypeDecl& type = decl.project_type;
            if (ReadString(*project_type, "identifier", true,
                           &type.identifier, &errors) &&
                !IsValidPluginId(type.identifier)) {
              errors.push_back("project_type.identifier「" +
                               type.identifier +
                               "」无效：小写 ASCII 点分 typeId");
            }
            if (ReadString(*project_type, "name", true, &type.name,
                           &errors) &&
                type.name.empty()) {
              errors.push_back("project_type.name 不能为空（下拉显示名）");
            }
            if (ReadString(*project_type, "category", true, &type.category,
                           &errors) &&
                type.category != "application" &&
                type.category != "console" && type.category != "library") {
              errors.push_back("project_type.category「" + type.category +
                               "」无效：application / console / library");
            }
            ReadString(*project_type, "icon", false, &type.icon, &errors);
            if (!type.icon.empty() &&
                type.icon.rfind("host:", 0) != 0 &&
                (type.icon.front() == '/' ||
                 type.icon.find("..") != std::string::npos ||
                 type.icon.find('\\') != std::string::npos)) {
              errors.push_back("project_type.icon「" + type.icon +
                               "」必须是 host:<资源> 或包内相对路径");
            }
            ReadString(*project_type, "build_target", false,
                       &type.build_target, &errors);
            ReadString(*project_type, "toolchain", false,
                       &type.toolchain, &errors);
            CheckBuildDispatch(type.build_target, type.toolchain,
                               "project_type", &errors);
            ReadString(*project_type, "badge", false, &type.badge,
                       &errors);
            CheckBadgePath(type.badge, "project_type", &errors);
            if (const Json* templates = project_type->Find("templates")) {
              if (!templates->IsArray() || templates->array.empty()) {
                errors.push_back("project_type.templates 必须是非空数组");
              } else {
                std::set<std::string> seen_templates;
                for (const Json& entry : templates->array) {
                  if (!entry.IsObject()) {
                    errors.push_back("project_type.templates 元素必须是对象");
                    continue;
                  }
                  NoteUnknownFields(entry,
                                      {"id", "name", "description", "category", "category_name", "files"},
                                      "project_type 模板", &errors, &result.warnings);
                  ProjectTemplateDecl templ;
                  if (!ReadString(entry, "id", true, &templ.id, &errors)) {
                    continue;
                  }
                  if (!IsValidSettingKey(templ.id) &&
                      !IsValidPluginId(templ.id)) {
                    errors.push_back("模板 id「" + templ.id + "」无效");
                  }
                  if (!seen_templates.insert(templ.id).second) {
                    errors.push_back("模板 id 重复「" + templ.id + "」");
                  }
                  if (ReadString(entry, "name", true, &templ.name,
                                 &errors) &&
                      templ.name.empty()) {
                    errors.push_back("模板「" + templ.id + "」name 不能为空");
                  }
                  ReadString(entry, "description", false,
                             &templ.description, &errors);
                  ReadString(entry, "category", false,
                             &templ.category, &errors);
                  ReadString(entry, "category_name", false,
                             &templ.category_name, &errors);
                  if (!templ.category.empty() &&
                      !IsValidSettingKey(templ.category)) {
                    errors.push_back("模板「" + templ.id +
                                     "」category「" + templ.category +
                                     "」无效");
                  }
                  if (templ.category.empty() &&
                      !templ.category_name.empty()) {
                    errors.push_back("模板「" + templ.id +
                                     "」category_name 须与 category 同声明");
                  }
                  // SDK v3 template files随包拷贝: declared file
                  // list under resources/, copied into the new
                  // project at create time (plugin_exec.cpp).
                  if (const Json* files = entry.Find("files")) {
                    if (!files->IsArray() || files->array.empty() ||
                        files->array.size() > 256) {
                      errors.push_back("模板「" + templ.id +
                                       "」files 必须是 1..256 元素数组");
                    } else {
                      std::set<std::string> seen_targets;
                      for (const Json& file_entry : files->array) {
                        if (!file_entry.IsObject()) {
                          errors.push_back("模板「" + templ.id +
                                           "」files 元素必须是对象");
                          continue;
                        }
                        NoteUnknownFields(
                            file_entry, {"source", "target", "substitute"},
                            "模板文件", &errors, &result.warnings);
                        TemplateFileDecl file;
                        ReadString(file_entry, "source", true,
                                   &file.source, &errors);
                        ReadString(file_entry, "target", true,
                                   &file.target, &errors);
                        if (const Json* sub =
                                file_entry.Find("substitute")) {
                          if (sub->IsBool()) {
                            file.substitute = sub->boolean;
                          } else {
                            errors.push_back(
                                "模板文件 substitute 必须是布尔值");
                          }
                        }
                        if (!IsSafeRelativePath(file.source) ||
                            file.source.rfind("resources/", 0) != 0) {
                          errors.push_back(
                              "模板「" + templ.id + "」文件 source「" +
                              file.source +
                              "」无效：须为包内 resources/ 下相对路径");
                        }
                        if (!IsSafeRelativePath(file.target) ||
                            file.target == "project.meta" ||
                            file.target == "project.json" ||
                            file.target.rfind(".git/", 0) == 0 ||
                            file.target.rfind("绳包/", 0) == 0) {
                          errors.push_back(
                              "模板「" + templ.id + "」文件 target「" +
                              file.target +
                              "」无效：工程内相对路径，且不得覆盖 "
                              "project.meta/project.json/.git/绳包");
                        }
                        if (!seen_targets.insert(file.target).second) {
                          errors.push_back("模板「" + templ.id +
                                           "」文件 target 重复「" +
                                           file.target + "」");
                        }
                        templ.files.push_back(std::move(file));
                      }
                    }
                  }
                  type.templates.push_back(std::move(templ));
                }
              }
            } else {
              errors.push_back("project_type 缺 templates（工程模板清单）");
            }
            if (const Json* fields = project_type->Find("create_fields")) {
              if (!fields->IsArray() || fields->array.empty()) {
                errors.push_back(
                    "project_type.create_fields 必须是非空数组");
              } else {
                std::set<std::string> seen_keys;
                for (const Json& entry : fields->array) {
                  if (!entry.IsObject()) {
                    errors.push_back(
                        "project_type.create_fields 元素必须是对象");
                    continue;
                  }
                  NoteUnknownFields(
                      entry,
                      {"key", "label", "kind", "default", "required"},
                      "project_type 创建字段", &errors, &result.warnings);
                  CreateFieldDecl field;
                  if (!ReadString(entry, "key", true, &field.key,
                                  &errors)) {
                    continue;
                  }
                  if (!IsValidSettingKey(field.key)) {
                    errors.push_back("创建字段 key「" + field.key +
                                     "」无效");
                  }
                  if (!seen_keys.insert(field.key).second) {
                    errors.push_back("创建字段 key 重复「" + field.key +
                                     "」");
                  }
                  if (ReadString(entry, "label", true, &field.label,
                                 &errors) &&
                      field.label.empty()) {
                    errors.push_back("创建字段「" + field.key +
                                     "」label 不能为空");
                  }
                  ReadString(entry, "kind", false, &field.kind,
                             &errors);
                  if (field.kind != "text" &&
                      field.kind != "template") {
                    errors.push_back("创建字段「" + field.key +
                                     "」kind「" + field.kind +
                                     "」无效：text / template");
                  }
                  ReadString(entry, "default", false,
                             &field.default_value, &errors);
                  if (const Json* req = entry.Find("required")) {
                    if (req->IsBool()) {
                      field.required = req->boolean;
                    } else {
                      errors.push_back("创建字段「" + field.key +
                                       "」required 必须是布尔");
                    }
                  }
                  type.create_fields.push_back(std::move(field));
                }
              }
            }
          }
        }
        // New-system data declarations, each bound to its point(s):
        // a declaration on the wrong point is rejected, not ignored
        // (the host must never guess which surface it meant).
        if (const Json* ui = item.Find("ui")) {
          if (!IsUiPoint(decl.point)) {
            errors.push_back(
                "ui 声明只能挂在界面扩展点上（domain.menu / "
                "domain.menu.editor.code / project.event.fileUi / "
                "domain.panel / domain.home，当前是 " +
                decl.point + "）");
          } else {
            decl.has_ui = ParseUiDecl(*ui, &decl.ui, &errors, &result.warnings);
            if (decl.has_ui && !decl.ui.content.empty() &&
                decl.point != "domain.panel") {
              errors.push_back(
                  "ui.content 只对 domain.panel 页签有效（当前是 " +
                  decl.point + "）");
            }
            if (decl.has_ui && decl.point == "domain.panel" &&
                decl.ui.content.empty()) {
              decl.ui.content = "log";  // default tab content form
            }
          }
        }
        if (const Json* language = item.Find("language")) {
          if (decl.point != "project.language.engine") {
            errors.push_back("language 声明只能挂在 "
                             "project.language.engine 上（当前是 " +
                             decl.point + "）");
          } else {
            decl.has_language =
                ParseLanguageDecl(*language, &decl.language, &errors, &result.warnings);
          }
        }
        if (const Json* run_configs = item.Find("run_configs")) {
          if (decl.point != "project.manager") {
            errors.push_back("run_configs 只能声明在 project.manager "
                             "上（当前是 " +
                             decl.point + "）");
          } else if (!run_configs->IsArray() || run_configs->array.empty()) {
            errors.push_back("run_configs 必须是非空数组");
          } else {
            for (const Json& entry : run_configs->array) {
              RunConfigDecl config;
              if (ParseRunConfigDecl(entry, &config, &errors, &result.warnings)) {
                decl.run_configs.push_back(std::move(config));
              }
            }
          }
        }
        if (const Json* surface = item.Find("designer_surface")) {
          if (decl.point != "project.manager") {
            errors.push_back("designer_surface 只能声明在 "
                             "project.manager 上（当前是 " +
                             decl.point + "）");
          } else {
            decl.has_designer_surface = ParseDesignerSurfaceDecl(
                *surface, &decl.designer_surface, &errors,
                &result.warnings);
          }
        }
        if (const Json* editor = item.Find("editor")) {
          if (decl.point != "project.file.openWithEditor") {
            errors.push_back("editor 声明只能挂在 "
                             "project.file.openWithEditor 上（当前是 " +
                             decl.point + "）");
          } else {
            decl.has_editor = ParseEditorDecl(*editor, &decl.editor, &errors, &result.warnings);
          }
        }
        if (const Json* creation = item.Find("creation")) {
          if (decl.point != "project.file.creationOption") {
            errors.push_back("creation 声明只能挂在 "
                             "project.file.creationOption 上（当前是 " +
                             decl.point + "）");
          } else {
            decl.has_creation =
                ParseCreationDecl(*creation, &decl.creation, &errors, &result.warnings);
          }
        }
        if (const Json* build_task = item.Find("build_task")) {
          if (decl.point != "project.buildTask") {
            errors.push_back("build_task 声明只能挂在 "
                             "project.buildTask 上（当前是 " +
                             decl.point + "）");
          } else {
            decl.has_build_task = ParseBuildTaskDecl(
                *build_task, &decl.build_task, &errors, &result.warnings);
          }
        } else if (decl.point == "project.buildTask") {
          errors.push_back(
              "project.buildTask 声明须带 build_task（id/title/"
              "anchor/depends_on/inputs/outputs/on_failure）");
        }
        if (const Json* component = item.Find("component")) {
          if (decl.point != "designer.component") {
            errors.push_back("component 声明只能挂在 designer.component "
                             "上（当前是 " +
                             decl.point + "）");
          } else {
            decl.has_component =
                ParseComponentDecl(*component, &decl.component, &errors, &result.warnings);
          }
        } else if (decl.point == "designer.component") {
          errors.push_back(
              "designer.component 声明须带 component（name/title/"
              "category/properties/events/preview）");
        }
        const ExtensionPointInfo* point = FindExtensionPoint(decl.point);
        if (!point) {
          errors.push_back("清单声明了未知扩展点「" + decl.point + "」");
          continue;
        }
        if (tier_known && !TierAllowedAtPoint(m.tier, *point)) {
          errors.push_back(std::string(TierLabelZh(m.tier)) +
                           "插件不能实现扩展点「" + decl.point + "」");
        }
        if (decl.has_project_type) {
          for (const ExtensionDecl& prior : m.extensions) {
            if (prior.has_project_type &&
                prior.project_type.identifier ==
                    decl.project_type.identifier) {
              errors.push_back("project_type.identifier 重复：" +
                               decl.project_type.identifier);
            }
          }
        }
        // Within one plugin, contribution ids must be unique per
        // surface (the qualified id is the dispatch/persistence key).
        for (const ExtensionDecl& prior : m.extensions) {
          if (decl.has_ui && prior.has_ui && prior.point == decl.point &&
              prior.ui.id == decl.ui.id) {
            errors.push_back("ui.id 重复：" + decl.point + "/" + decl.ui.id);
          }
          if (decl.has_language && prior.has_language &&
              prior.language.id == decl.language.id) {
            errors.push_back("language.id 重复：" + decl.language.id);
          }
          if (decl.has_editor && prior.has_editor &&
              prior.editor.id == decl.editor.id) {
            errors.push_back("editor.id 重复：" + decl.editor.id);
          }
          if (decl.has_creation && prior.has_creation &&
              prior.creation.id == decl.creation.id) {
            errors.push_back("creation.id 重复：" + decl.creation.id);
          }
          if (decl.has_component && prior.has_component &&
              prior.component.name == decl.component.name) {
            errors.push_back("component.name 重复：" + decl.component.name);
          }
          if (decl.has_build_task && prior.has_build_task &&
              prior.build_task.id == decl.build_task.id) {
            errors.push_back("build_task.id 重复：" + decl.build_task.id);
          }
          if (decl.has_designer_surface &&
              prior.has_designer_surface &&
              prior.project_type.identifier ==
                  decl.project_type.identifier) {
            errors.push_back(
                "designer_surface 重复：同一工程类型只能声明一个"
                "设计器面（" +
                (decl.project_type.identifier.empty()
                     ? std::string("未声明工程类型")
                     : decl.project_type.identifier) +
                "）");
          }
          for (const RunConfigDecl& config : decl.run_configs) {
            for (const RunConfigDecl& prior_config : prior.run_configs) {
              if (prior_config.id == config.id) {
                errors.push_back("run_configs.id 重复：" + config.id);
              }
            }
          }
        }
        {
          std::set<std::string> own_run_configs;
          for (const RunConfigDecl& config : decl.run_configs) {
            if (!own_run_configs.insert(config.id).second) {
              errors.push_back("run_configs.id 重复：" + config.id);
            }
          }
        }
        // Stage 3 toolchain contract: tool names the toolchain id
        // this declaration provides; only project.toolchain may
        // carry it, it is required there, and one plugin may not
        // claim the same tool twice (cross-plugin duplicates are
        // refused at dispatch, ResolveNativeToolchain).
        if (decl.point == "project.toolchain") {
          if (decl.tool.empty() || !IsValidSettingKey(decl.tool) ||
              decl.tool == "aster") {
            errors.push_back(
                "project.toolchain 声明须带 tool（小写 ASCII 工具链 "
                "id，非 aster，当前是「" +
                decl.tool + "」）");
          }
          for (const ExtensionDecl& prior : m.extensions) {
            if (prior.point == "project.toolchain" &&
                prior.tool == decl.tool && !decl.tool.empty()) {
              errors.push_back("project.toolchain tool 重复：" +
                               decl.tool);
            }
          }
        } else if (!decl.tool.empty()) {
          errors.push_back("tool 只能声明在 project.toolchain 上（当前是 " +
                           decl.point + "）");
        }
        // One entry class may serve several declared items at a
        // point （原版形态一点一类：菜单多项按 动作标识 分发、构建
        // 任务多项按 任务标识 分发）, so (point,class) may repeat
        // when the item id differs (ui.id / build_task.id
        // uniqueness checks above still apply).
        const std::string item_id =
            decl.has_build_task ? decl.build_task.id
            : decl.has_ui       ? decl.ui.id
                                : std::string{};
        if (!seen.insert({decl.point + "/" + item_id, decl.class_name})
                 .second) {
          errors.push_back("清单扩展点声明重复：" + decl.point + "/" +
                           decl.class_name);
        }
        m.extensions.push_back(std::move(decl));
      }
    }
  }

  if (const Json* open = root.Find("open")) {
    if (!open->IsArray()) {
      errors.push_back("清单 open 必须是数组");
    } else {
      for (const Json& item : open->array) {
        if (!item.IsObject()) {
          errors.push_back("清单 open 元素必须是对象");
          continue;
        }
        NoteUnknownFields(item, {"point", "class"}, "open 声明", &errors, &result.warnings);
        OpenPointDecl decl;
        if (!ReadString(item, "point", true, &decl.point, &errors)) {
          continue;
        }
        ReadString(item, "class", false, &decl.class_name, &errors);
        // Open point names are plugin-defined (real example:
        // tiecode.android.exceptionTranslator, camelCase segment
        // included), so only shape-check them.
        if (decl.point.find('.') == std::string::npos) {
          errors.push_back("清单 open 点「" + decl.point +
                           "」须为点分标识");
        }
        m.open_points.push_back(std::move(decl));
      }
    }
  }

  if (const Json* services = root.Find("services")) {
    if (!services->IsArray()) {
      errors.push_back("清单 services 必须是数组");
    } else {
      std::set<std::string> seen;
      for (const Json& service : services->array) {
        if (!service.IsString()) {
          errors.push_back("清单 services 元素必须是字符串");
          continue;
        }
        if (!FindHostService(service.str)) {
          errors.push_back("清单申请了未知宿主服务「" + service.str +
                           "」（网络/shell 不是宿主服务，不能申请）");
          continue;
        }
        if (!seen.insert(service.str).second) {
          errors.push_back("清单 services 重复「" + service.str + "」");
        }
        m.services.push_back(service.str);
      }
    }
  }

  if (const Json* settings = root.Find("settings")) {
    if (!settings->IsArray()) {
      errors.push_back("清单 settings 必须是数组");
    } else {
      std::set<std::string> seen_keys;
      for (const Json& item : settings->array) {
        if (!item.IsObject()) {
          errors.push_back("清单 settings 元素必须是对象");
          continue;
        }
        NoteUnknownFields(
            item,
            {"key", "type", "title_zh", "title", "default", "min", "max",
             "options"},
            "设置声明", &errors, &result.warnings);
        SettingDecl decl;
        if (!ReadString(item, "key", true, &decl.key, &errors)) continue;
        if (!IsValidSettingKey(decl.key)) {
          errors.push_back("设置 key「" + decl.key +
                           "」无效：小写 ASCII 标识");
        }
        if (!seen_keys.insert(decl.key).second) {
          errors.push_back("设置 key 重复「" + decl.key + "」");
        }
        if (!ReadString(item, "type", true, &decl.type, &errors)) continue;
        if (decl.type != "boolean" && decl.type != "integer" &&
            decl.type != "string" && decl.type != "enum") {
          errors.push_back("设置「" + decl.key + "」type「" + decl.type +
                           "」无效：boolean / integer / string / enum");
          continue;
        }
        ReadString(item, "title_zh", false, &decl.title_zh, &errors);
        ReadString(item, "title", false, &decl.title, &errors);
        if (decl.title_zh.empty() && decl.title.empty()) {
          errors.push_back("设置「" + decl.key + "」缺 title_zh 或 title");
        }
        const Json* default_value = item.Find("default");
        if (!default_value) {
          errors.push_back("设置「" + decl.key + "」缺 default");
          continue;
        }
        decl.default_value = *default_value;
        std::int64_t bound = 0;
        if (ReadInt(item, "min", false, &bound, &errors)) {
          decl.has_min = true;
          decl.min_value = bound;
        }
        if (ReadInt(item, "max", false, &bound, &errors)) {
          decl.has_max = true;
          decl.max_value = bound;
        }
        if ((decl.has_min || decl.has_max) && decl.type != "integer") {
          errors.push_back("设置「" + decl.key +
                           "」只有 integer 类型能带 min/max");
        }
        if (decl.has_min && decl.has_max &&
            decl.min_value > decl.max_value) {
          errors.push_back("设置「" + decl.key + "」min 大于 max");
        }
        if (const Json* options = item.Find("options")) {
          if (decl.type != "enum") {
            errors.push_back("设置「" + decl.key +
                             "」只有 enum 类型能带 options");
          } else if (!options->IsArray() || options->array.empty()) {
            errors.push_back("设置「" + decl.key +
                             "」options 必须是非空数组");
          } else {
            std::set<std::string> seen_options;
            for (const Json& option : options->array) {
              if (!option.IsString() || option.str.empty()) {
                errors.push_back("设置「" + decl.key +
                                 "」options 元素必须是非空字符串");
                continue;
              }
              if (!seen_options.insert(option.str).second) {
                errors.push_back("设置「" + decl.key + "」options 重复「" +
                                 option.str + "」");
              }
              decl.options.push_back(option.str);
            }
          }
        } else if (decl.type == "enum") {
          errors.push_back("设置「" + decl.key + "」enum 类型缺 options");
        }
        const std::string value_error =
            ValidateSettingValue(decl, decl.default_value);
        if (!value_error.empty()) {
          errors.push_back("设置「" + decl.key + "」default 无效：" +
                           value_error);
        }
        m.settings.push_back(std::move(decl));
      }
    }
  }

  // Build tasks need workspace+progress: requested here, granted
  // at approval (the build refuses by name when ungranted).
  {
    bool has_build_task = false;
    for (const ExtensionDecl& decl : m.extensions) {
      if (decl.has_build_task) has_build_task = true;
    }
    if (has_build_task) {
      for (const char* service :
           {"tiehuxer.host.workspace", "tiehuxer.host.progress"}) {
        bool requested = false;
        for (const std::string& s : m.services) {
          if (s == service) requested = true;
        }
        if (!requested) {
          errors.push_back(std::string("构建任务插件须在 services 申请 ") +
                           service + "（workspace+progress 批准后才执行）");
        }
      }
    }
  }
  result.ok = errors.empty();
  return result;
}

std::vector<std::string> ValidateManifestAgainstFiles(
    const PluginManifest& manifest,
    const std::vector<std::string>& relative_files) {
  std::vector<std::string> errors;
  const std::set<std::string> files(relative_files.begin(),
                                    relative_files.end());
  if (!files.count("META-INF/program.json")) {
    errors.push_back("插件包缺 META-INF/program.json");
  }
  for (const ExtensionDecl& decl : manifest.extensions) {
    if (decl.has_project_type && !decl.project_type.icon.empty() &&
        decl.project_type.icon.rfind("host:", 0) != 0 &&
        !files.count(decl.project_type.icon)) {
      errors.push_back("插件包缺工程类型图标 " + decl.project_type.icon +
                       "（project_type.icon 声明）");
    }
    if (decl.has_project_type && !decl.project_type.badge.empty() &&
        decl.project_type.badge.rfind("host:", 0) != 0 &&
        !files.count(decl.project_type.badge)) {
      errors.push_back("插件包缺工程类型徽标 " +
                       decl.project_type.badge +
                       "（project_type.badge 声明）");
    }
    const std::pair<const std::string*, const char*> icons[] = {
        {decl.has_ui ? &decl.ui.icon : nullptr, "ui.icon"},
        {decl.has_component ? &decl.component.icon : nullptr,
         "component.icon"},
    };
    for (const auto& [icon, where] : icons) {
      if (icon && !icon->empty() && !files.count(*icon)) {
        errors.push_back(std::string("插件包缺图标 ") + *icon + "（" +
                         where + " 声明）");
      }
    }
    for (const RunConfigDecl& config : decl.run_configs) {
      if (!config.icon.empty() && !files.count(config.icon)) {
        errors.push_back("插件包缺运行配置图标 " + config.icon +
                         "（run_configs.icon 声明）");
      }
    }
    if (decl.has_project_type) {
      for (const ProjectTemplateDecl& templ :
           decl.project_type.templates) {
        for (const TemplateFileDecl& file : templ.files) {
          if (!files.count(file.source)) {
            errors.push_back("插件包缺模板文件 " + file.source +
                             "（模板「" + templ.id +
                             "」files 声明）");
          }
        }
      }
    }
  }
  if (!manifest.main.empty() && !files.count(manifest.main)) {
    errors.push_back("插件包缺入口文件 " + manifest.main +
                     "（清单 main 声明）");
  }
  return errors;
}

namespace {

Json StringArrayJson(const std::vector<std::string>& values) {
  Json array = Json::Array();
  for (const std::string& value : values) {
    array.array.push_back(Json::String(value));
  }
  return array;
}

Json UiDeclJson(const UiContributionDecl& ui) {
  Json item = Json::Object();
  item.Set("id", Json::String(ui.id));
  item.Set("title", Json::String(ui.title));
  if (!ui.icon.empty()) item.Set("icon", Json::String(ui.icon));
  item.Set("order", Json::Int(ui.order));
  if (!ui.group.empty()) item.Set("group", Json::String(ui.group));
  if (!ui.content.empty()) item.Set("content", Json::String(ui.content));
  Json when = Json::Object();
  if (!ui.when.project_types.empty()) {
    when.Set("project_types", StringArrayJson(ui.when.project_types));
  }
  if (!ui.when.file_extensions.empty()) {
    when.Set("file_extensions", StringArrayJson(ui.when.file_extensions));
  }
  if (ui.when.requires_selection) {
    when.Set("requires_selection", Json::Bool(true));
  }
  if (!ui.when.target.empty()) {
    when.Set("target", Json::String(ui.when.target));
  }
  if (!when.object.empty()) item.Set("when", std::move(when));
  return item;
}

Json LanguageDeclJson(const LanguageDecl& language) {
  Json item = Json::Object();
  item.Set("id", Json::String(language.id));
  item.Set("file_extensions", StringArrayJson(language.file_extensions));
  item.Set("capabilities", StringArrayJson(language.capabilities));
  Json symbols = Json::Array();
  for (const CompletionSymbolDecl& symbol : language.symbols) {
    Json entry = Json::Object();
    entry.Set("label", Json::String(symbol.label));
    entry.Set("kind", Json::String(symbol.kind));
    if (!symbol.detail.empty()) entry.Set("detail", Json::String(symbol.detail));
    if (!symbol.insert_text.empty()) {
      entry.Set("insert_text", Json::String(symbol.insert_text));
    }
    symbols.array.push_back(std::move(entry));
  }
  item.Set("symbols", std::move(symbols));
  // Only when true, so pre-v3 manifests keep their exact
  // fingerprint/round-trip form.
  if (language.dynamic) item.Set("dynamic", Json::Bool(true));
  return item;
}

Json TemplateDeclJson(const ProjectTemplateDecl& templ) {
  Json entry = Json::Object();
  entry.Set("id", Json::String(templ.id));
  entry.Set("name", Json::String(templ.name));
  if (!templ.description.empty()) {
    entry.Set("description", Json::String(templ.description));
  }
  if (!templ.category.empty()) {
    entry.Set("category", Json::String(templ.category));
    if (!templ.category_name.empty()) {
      entry.Set("category_name", Json::String(templ.category_name));
    }
  }
  if (!templ.files.empty()) {
    Json files = Json::Array();
    for (const TemplateFileDecl& file : templ.files) {
      Json item = Json::Object();
      item.Set("source", Json::String(file.source));
      item.Set("target", Json::String(file.target));
      if (!file.substitute) item.Set("substitute", Json::Bool(false));
      files.array.push_back(std::move(item));
    }
    entry.Set("files", std::move(files));
  }
  return entry;
}

Json RunConfigDeclJson(const RunConfigDecl& config) {
  Json item = Json::Object();
  item.Set("id", Json::String(config.id));
  item.Set("title", Json::String(config.title));
  if (!config.icon.empty()) item.Set("icon", Json::String(config.icon));
  item.Set("kind", Json::String(config.kind));
  if (!config.action.empty()) {
    item.Set("action", Json::String(config.action));
  }
  item.Set("order", Json::Int(config.order));
  if (!config.project_types.empty()) {
    item.Set("project_types", StringArrayJson(config.project_types));
  }
  if (!config.build_target.empty()) {
    item.Set("build_target", Json::String(config.build_target));
  }
  if (!config.toolchain.empty()) {
    item.Set("toolchain", Json::String(config.toolchain));
  }
  return item;
}

Json DesignerSurfaceDeclJson(const DesignerSurfaceDecl& surface) {
  Json item = Json::Object();
  item.Set("kind", Json::String(surface.kind));
  if (!surface.title.empty()) {
    item.Set("title", Json::String(surface.title));
  }
  item.Set("model_dir", Json::String(surface.model_dir));
  return item;
}

Json EditorDeclJson(const FileEditorDecl& editor) {
  Json item = Json::Object();
  item.Set("id", Json::String(editor.id));
  item.Set("title", Json::String(editor.title));
  item.Set("file_extensions", StringArrayJson(editor.file_extensions));
  item.Set("priority", Json::Int(editor.priority));
  return item;
}

Json CreationDeclJson(const CreationOptionDecl& creation) {
  Json item = Json::Object();
  item.Set("id", Json::String(creation.id));
  item.Set("title", Json::String(creation.title));
  item.Set("file_name_template",
           Json::String(creation.file_name_template));
  if (!creation.content_template.empty()) {
    item.Set("content_template", Json::String(creation.content_template));
  }
  return item;
}

Json ComponentDeclJson(const DesignerComponentDecl& component) {
  Json item = Json::Object();
  item.Set("name", Json::String(component.name));
  if (!component.title.empty()) {
    item.Set("title", Json::String(component.title));
  }
  if (!component.category.empty()) {
    item.Set("category", Json::String(component.category));
  }
  if (!component.icon.empty()) item.Set("icon", Json::String(component.icon));
  if (component.container) item.Set("container", Json::Bool(true));
  if (!component.draggable) item.Set("draggable", Json::Bool(false));
  if (!component.layout_mode.empty()) {
    item.Set("layout", Json::String(component.layout_mode));
  }
  if (!component.preview_shape.empty() || component.preview_corner >= 0 ||
      !component.preview_primary.empty() ||
      !component.preview_on_primary.empty() ||
      !component.preview_text.empty()) {
    Json preview = Json::Object();
    if (!component.preview_shape.empty()) {
      preview.Set("shape", Json::String(component.preview_shape));
    }
    if (component.preview_corner >= 0) {
      preview.Set("corner", Json::Double(component.preview_corner));
    }
    if (!component.preview_primary.empty()) {
      preview.Set("primary", Json::String(component.preview_primary));
    }
    if (!component.preview_on_primary.empty()) {
      preview.Set("on_primary",
                  Json::String(component.preview_on_primary));
    }
    if (!component.preview_text.empty()) {
      preview.Set("text", Json::String(component.preview_text));
    }
    item.Set("preview", std::move(preview));
  }
  Json properties = Json::Array();
  for (const ComponentPropertyDecl& property : component.properties) {
    Json entry = Json::Object();
    entry.Set("name", Json::String(property.name));
    entry.Set("type", Json::String(property.type));
    if (!property.group.empty()) {
      entry.Set("group", Json::String(property.group));
    }
    entry.Set("default", property.default_value);
    if (property.has_min) entry.Set("min", Json::Int(property.min_value));
    if (property.has_max) entry.Set("max", Json::Int(property.max_value));
    if (!property.options.empty()) {
      entry.Set("options", StringArrayJson(property.options));
    }
    properties.array.push_back(std::move(entry));
  }
  item.Set("properties", std::move(properties));
  Json events = Json::Array();
  for (const ComponentEventDecl& event : component.events) {
    if (event.params.empty() && event.return_type.empty()) {
      events.array.push_back(Json::String(event.name));
    } else {
      Json entry = Json::Object();
      entry.Set("name", Json::String(event.name));
      if (!event.params.empty()) {
        entry.Set("params", Json::String(event.params));
      }
      if (!event.return_type.empty()) {
        entry.Set("return", Json::String(event.return_type));
      }
      events.array.push_back(std::move(entry));
    }
  }
  item.Set("events", std::move(events));
  return item;
}

Json BuildTaskDeclJson(const BuildTaskDecl& task) {
  Json item = Json::Object();
  item.Set("id", Json::String(task.id));
  item.Set("title", Json::String(task.title));
  item.Set("anchor", Json::String(task.anchor));
  if (!task.depends_on.empty()) {
    item.Set("depends_on", StringArrayJson(task.depends_on));
  }
  if (!task.inputs.empty()) {
    item.Set("inputs", StringArrayJson(task.inputs));
  }
  if (!task.outputs.empty()) {
    item.Set("outputs", StringArrayJson(task.outputs));
  }
  item.Set("on_failure", Json::String(task.on_failure));
  return item;
}

}  // namespace

Json PluginManifest::ToJson() const {
  // Real program.json shape, plus the new-system additions.
  Json root = Json::Object();
  root.Set("id", Json::String(id));
  root.Set("name", Json::String(name));
  root.Set("engine", Json::String(engine));
  if (!description.empty()) root.Set("description", Json::String(description));
  root.Set("versionCode", Json::Int(version_code));
  root.Set("versionName", Json::String(version_name));
  root.Set("minSupport", Json::Int(min_support));
  if (sdk_version > 0) root.Set("sdkVersion", Json::Int(sdk_version));
  if (!vendor_name.empty() || !vendor_email.empty() || !vendor_url.empty()) {
    Json vendor = Json::Object();
    vendor.Set("name", Json::String(vendor_name));
    vendor.Set("email", Json::String(vendor_email));
    vendor.Set("url", Json::String(vendor_url));
    root.Set("vendor", std::move(vendor));
  }
  if (!parent.empty()) root.Set("parent", Json::String(parent));
  if (!file.empty()) root.Set("file", Json::String(file));
  if (has_enabled) root.Set("enabled", Json::Bool(enabled));
  root.Set("main", Json::String(main));
  if (!target.empty()) root.Set("target", Json::String(target));
  if (!page_size.empty()) root.Set("page_size", Json::String(page_size));
  if (!execution_modes.empty()) {
    Json modes = Json::Array();
    for (const auto& mode : execution_modes) {
      modes.array.push_back(Json::String(mode));
    }
    root.Set("execution_modes", std::move(modes));
  }
  Json extensions_json = Json::Array();
  for (const auto& decl : extensions) {
    Json item = Json::Object();
    item.Set("point", Json::String(decl.point));
    item.Set("class", Json::String(decl.class_name));
    if (!decl.scope_unit.empty() || !decl.scope_identifiers.empty()) {
      Json scope = Json::Object();
      scope.Set("unit", Json::String(decl.scope_unit));
      scope.Set("identifiers", Json::String(decl.scope_identifiers));
      item.Set("scope", std::move(scope));
    }
    if (!decl.tool.empty()) item.Set("tool", Json::String(decl.tool));
    if (decl.has_project_type) {
      Json type = Json::Object();
      type.Set("identifier", Json::String(decl.project_type.identifier));
      type.Set("name", Json::String(decl.project_type.name));
      type.Set("category", Json::String(decl.project_type.category));
      if (!decl.project_type.icon.empty()) {
        type.Set("icon", Json::String(decl.project_type.icon));
      }
      if (!decl.project_type.build_target.empty()) {
        type.Set("build_target",
                 Json::String(decl.project_type.build_target));
      }
      if (!decl.project_type.toolchain.empty()) {
        type.Set("toolchain",
                 Json::String(decl.project_type.toolchain));
      }
      if (!decl.project_type.badge.empty()) {
        type.Set("badge", Json::String(decl.project_type.badge));
      }
      Json templates = Json::Array();
      for (const auto& templ : decl.project_type.templates) {
        templates.array.push_back(TemplateDeclJson(templ));
      }
      type.Set("templates", std::move(templates));
      if (!decl.project_type.create_fields.empty()) {
        Json fields = Json::Array();
        for (const auto& field : decl.project_type.create_fields) {
          Json entry = Json::Object();
          entry.Set("key", Json::String(field.key));
          entry.Set("label", Json::String(field.label));
          entry.Set("kind", Json::String(field.kind));
          if (!field.default_value.empty()) {
            entry.Set("default", Json::String(field.default_value));
          }
          entry.Set("required", Json::Bool(field.required));
          fields.array.push_back(std::move(entry));
        }
        type.Set("create_fields", std::move(fields));
      }
      item.Set("project_type", std::move(type));
    }
    if (decl.has_ui) item.Set("ui", UiDeclJson(decl.ui));
    if (decl.has_language) {
      item.Set("language", LanguageDeclJson(decl.language));
    }
    if (!decl.run_configs.empty()) {
      Json configs = Json::Array();
      for (const RunConfigDecl& config : decl.run_configs) {
        configs.array.push_back(RunConfigDeclJson(config));
      }
      item.Set("run_configs", std::move(configs));
    }
    if (decl.has_designer_surface) {
      item.Set("designer_surface",
               DesignerSurfaceDeclJson(decl.designer_surface));
    }
    if (decl.has_editor) item.Set("editor", EditorDeclJson(decl.editor));
    if (decl.has_creation) {
      item.Set("creation", CreationDeclJson(decl.creation));
    }
    if (decl.has_component) {
      item.Set("component", ComponentDeclJson(decl.component));
    }
    if (decl.has_build_task) {
      item.Set("build_task", BuildTaskDeclJson(decl.build_task));
    }
    extensions_json.array.push_back(std::move(item));
  }
  root.Set("extension", std::move(extensions_json));
  if (!open_points.empty()) {
    Json open_json = Json::Array();
    for (const auto& decl : open_points) {
      Json item = Json::Object();
      item.Set("point", Json::String(decl.point));
      item.Set("class", Json::String(decl.class_name));
      open_json.array.push_back(std::move(item));
    }
    root.Set("open", std::move(open_json));
  }
  Json services_json = Json::Array();
  for (const auto& service : services) {
    services_json.array.push_back(Json::String(service));
  }
  root.Set("services", std::move(services_json));
  Json settings_json = Json::Array();
  for (const auto& decl : settings) {
    Json item = Json::Object();
    item.Set("key", Json::String(decl.key));
    item.Set("type", Json::String(decl.type));
    if (!decl.title_zh.empty()) {
      item.Set("title_zh", Json::String(decl.title_zh));
    }
    if (!decl.title.empty()) item.Set("title", Json::String(decl.title));
    item.Set("default", decl.default_value);
    if (decl.has_min) item.Set("min", Json::Int(decl.min_value));
    if (decl.has_max) item.Set("max", Json::Int(decl.max_value));
    if (!decl.options.empty()) {
      Json options = Json::Array();
      for (const auto& option : decl.options) {
        options.array.push_back(Json::String(option));
      }
      item.Set("options", std::move(options));
    }
    settings_json.array.push_back(std::move(item));
  }
  root.Set("settings", std::move(settings_json));
  return root;
}

std::string ContractFingerprint(const PluginManifest& manifest) {
  // Canonical capability declaration. Extensions/services/modes are
  // sorted (declaration order is not contract), settings keep declared
  // order (it is the display order, DESIGN §5.3, so reordering is a
  // visible contract change).
  Json contract = Json::Object();
  contract.Set("contract_version", Json::Int(kContractVersion));
  contract.Set("minSupport", Json::Int(manifest.min_support));
  contract.Set("sdkVersion", Json::Int(manifest.sdk_version));
  contract.Set("engine", Json::String(manifest.engine));
  contract.Set("parent", Json::String(manifest.parent));
  contract.Set("target", Json::String(manifest.target));
  contract.Set("page_size", Json::String(manifest.page_size));
  contract.Set("main", Json::String(manifest.main));

  std::vector<std::string> modes = manifest.execution_modes;
  std::sort(modes.begin(), modes.end());
  Json modes_json = Json::Array();
  for (const auto& mode : modes) modes_json.array.push_back(Json::String(mode));
  contract.Set("execution_modes", std::move(modes_json));

  std::vector<const ExtensionDecl*> extensions;
  for (const auto& decl : manifest.extensions) extensions.push_back(&decl);
  std::sort(extensions.begin(), extensions.end(),
            [](const ExtensionDecl* a, const ExtensionDecl* b) {
              return std::tie(a->point, a->class_name,
                              a->build_task.id) <
                     std::tie(b->point, b->class_name,
                              b->build_task.id);
            });
  Json extensions_json = Json::Array();
  for (const ExtensionDecl* decl : extensions) {
    const ExtensionPointInfo* point = FindExtensionPoint(decl->point);
    Json item = Json::Object();
    item.Set("point", Json::String(decl->point));
    item.Set("class", Json::String(decl->class_name));
    item.Set("scope_unit", Json::String(decl->scope_unit));
    item.Set("scope_identifiers", Json::String(decl->scope_identifiers));
    item.Set("tool", Json::String(decl->tool));
    if (decl->has_project_type) {
      Json type = Json::Object();
      type.Set("identifier", Json::String(decl->project_type.identifier));
      type.Set("name", Json::String(decl->project_type.name));
      type.Set("category", Json::String(decl->project_type.category));
      type.Set("icon", Json::String(decl->project_type.icon));
      type.Set("build_target",
               Json::String(decl->project_type.build_target));
      type.Set("toolchain",
               Json::String(decl->project_type.toolchain));
      type.Set("badge", Json::String(decl->project_type.badge));
      Json templates = Json::Array();
      for (const auto& templ : decl->project_type.templates) {
        // Legacy form (bare id) when no files declared, so
        // pre-v3 approvals keep their fingerprint; a template
        // that gains files is a contract change (re-approve).
        if (templ.files.empty()) {
          templates.array.push_back(Json::String(templ.id));
        } else {
          templates.array.push_back(TemplateDeclJson(templ));
        }
      }
      type.Set("templates", std::move(templates));
      Json fields = Json::Array();
      for (const auto& field : decl->project_type.create_fields) {
        Json entry = Json::Object();
        entry.Set("key", Json::String(field.key));
        entry.Set("label", Json::String(field.label));
        entry.Set("kind", Json::String(field.kind));
        entry.Set("default", Json::String(field.default_value));
        entry.Set("required", Json::Bool(field.required));
        fields.array.push_back(std::move(entry));
      }
      type.Set("create_fields", std::move(fields));
      item.Set("project_type", std::move(type));
    }
    // UI/language/run-config/editor/creation/component declarations
    // are contract: changing what surfaces a plugin appears on, or
    // its static symbols, requires re-approval like a service change.
    if (decl->has_ui) item.Set("ui", UiDeclJson(decl->ui));
    if (decl->has_language) {
      item.Set("language", LanguageDeclJson(decl->language));
    }
    if (!decl->run_configs.empty()) {
      Json configs = Json::Array();
      for (const RunConfigDecl& config : decl->run_configs) {
        configs.array.push_back(RunConfigDeclJson(config));
      }
      item.Set("run_configs", std::move(configs));
    }
    // Designer surface is contract: which host surface opens and
    // which project directory it edits must re-approve on change.
    if (decl->has_designer_surface) {
      item.Set("designer_surface",
               DesignerSurfaceDeclJson(decl->designer_surface));
    }
    if (decl->has_editor) item.Set("editor", EditorDeclJson(decl->editor));
    if (decl->has_creation) {
      item.Set("creation", CreationDeclJson(decl->creation));
    }
    if (decl->has_component) {
      item.Set("component", ComponentDeclJson(decl->component));
    }
    if (decl->has_build_task) {
      item.Set("build_task", BuildTaskDeclJson(decl->build_task));
    }
    item.Set("point_contract_version",
             Json::Int(point ? point->contract_version : 0));
    extensions_json.array.push_back(std::move(item));
  }
  contract.Set("extensions", std::move(extensions_json));

  Json open_json = Json::Array();
  for (const auto& decl : manifest.open_points) {
    Json item = Json::Object();
    item.Set("point", Json::String(decl.point));
    item.Set("class", Json::String(decl.class_name));
    open_json.array.push_back(std::move(item));
  }
  contract.Set("open", std::move(open_json));

  std::vector<std::string> services = manifest.services;
  std::sort(services.begin(), services.end());
  Json services_json = Json::Array();
  for (const auto& service : services) {
    services_json.array.push_back(Json::String(service));
  }
  contract.Set("services", std::move(services_json));

  Json settings_json = Json::Array();
  for (const auto& decl : manifest.settings) {
    Json item = Json::Object();
    item.Set("key", Json::String(decl.key));
    item.Set("type", Json::String(decl.type));
    item.Set("default", decl.default_value);
    if (decl.has_min) item.Set("min", Json::Int(decl.min_value));
    if (decl.has_max) item.Set("max", Json::Int(decl.max_value));
    Json options = Json::Array();
    for (const auto& option : decl.options) {
      options.array.push_back(Json::String(option));
    }
    item.Set("options", std::move(options));
    settings_json.array.push_back(std::move(item));
  }
  contract.Set("settings", std::move(settings_json));

  return Sha256Hex("tiehuxer-plugin-contract\n" + CanonicalJson(contract));
}

std::string ValidateSettingValue(const SettingDecl& decl, const Json& value) {
  if (decl.type == "boolean") {
    if (!value.IsBool()) return "必须是布尔值";
    return "";
  }
  if (decl.type == "integer") {
    if (!value.IsInt()) return "必须是整数";
    if (decl.has_min && value.integer < decl.min_value) {
      return "小于下限 " + std::to_string(decl.min_value);
    }
    if (decl.has_max && value.integer > decl.max_value) {
      return "大于上限 " + std::to_string(decl.max_value);
    }
    return "";
  }
  if (decl.type == "string") {
    if (!value.IsString()) return "必须是字符串";
    if (value.str.size() > 4096) return "字符串过长（上限 4096 字节）";
    return "";
  }
  if (decl.type == "enum") {
    if (!value.IsString()) return "必须是字符串";
    if (std::find(decl.options.begin(), decl.options.end(), value.str) ==
        decl.options.end()) {
      return "不在可选值内";
    }
    return "";
  }
  return "未知设置类型 " + decl.type;
}

}  // namespace tiehuxer::core::plugin
