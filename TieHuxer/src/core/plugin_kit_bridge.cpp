#include "plugin_kit_bridge.h"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>

namespace tiehuxer::core::plugin {

const std::vector<KitPointMapping>& KitPointMappings() {
  // Every ExtensionPoints() entry appears exactly once (host test
  // pins this), so a new business point cannot silently fall out of
  // the migration. Executable families:
  //   menu-action   domain.menu / domain.menu.editor.code /
  //                 project.event.fileUi / domain.panel / domain.home
  //                 (custom action behind a declared entry)
  //   language      project.language.engine (completion/diagnostics)
  //   toolchain     project.toolchain
  //   build-task    project.buildTask
  // Declaration-only: application (PluginKit OnActivate covers the
  // lifecycle), project.manager / project.language /
  // project.component / creationOption / openWithEditor /
  // platform.settingsBuilder / designer.component -- the host
  // renders these from the declaration; no factory is registered.
  static const std::vector<KitPointMapping> kMappings = {
      {"application", "", "", false},
      {"project.manager", "", "", false},
      {"project.language", "", "", false},
      {"project.language.engine", "tiehuxer.language",
       "tiehuxer.contract.language", true},
      {"project.toolchain", "tiehuxer.toolchain",
       "tiehuxer.contract.toolchain", true},
      {"project.buildTask", "tiehuxer.build-task",
       "tiehuxer.contract.build-task", true},
      {"project.component", "", "", false},
      {"project.file.creationOption", "", "", false},
      {"project.file.openWithEditor", "", "", false},
      {"project.event.fileUi", "tiehuxer.menu-action",
       "tiehuxer.contract.menu-action", true},
      {"domain.menu", "tiehuxer.menu-action",
       "tiehuxer.contract.menu-action", true},
      {"domain.menu.editor.code", "tiehuxer.menu-action",
       "tiehuxer.contract.menu-action", true},
      {"domain.panel", "tiehuxer.menu-action",
       "tiehuxer.contract.menu-action", true},
      {"domain.home", "tiehuxer.menu-action",
       "tiehuxer.contract.menu-action", true},
      {"platform.settingsBuilder", "", "", false},
      {"designer.component", "", "", false},
  };
  return kMappings;
}

const KitPointMapping* FindKitPointMapping(
    const std::string& business_point) {
  for (const auto& mapping : KitPointMappings()) {
    if (business_point == mapping.business_point) return &mapping;
  }
  return nullptr;
}

std::vector<std::string> KitServiceContractIds() {
  std::vector<std::string> ids;
  for (const auto& service : HostServices()) ids.emplace_back(service.id);
  return ids;
}

std::string MapGrantedServicesToKit(
    const std::vector<std::string>& granted_services,
    std::vector<std::string>* contract_ids_out) {
  contract_ids_out->clear();
  for (const auto& service : granted_services) {
    if (FindHostService(service) == nullptr) {
      contract_ids_out->clear();
      return "未知宿主服务「" + service + "」，无法映射 PluginKit 授权";
    }
    if (std::find(contract_ids_out->begin(), contract_ids_out->end(),
                  service) == contract_ids_out->end()) {
      contract_ids_out->push_back(service);
    }
  }
  return "";
}

namespace {

Json SettingToKitJson(const SettingDecl& decl,
                      std::vector<std::string>* errors) {
  Json out = Json::Object();
  out.Set("key", Json::String(decl.key));
  out.Set("type", Json::String(decl.type));
  const std::string title =
      !decl.title_zh.empty() ? decl.title_zh : decl.title;
  out.Set("title", Json::String(title.empty() ? decl.key : title));
  if (decl.type == "boolean") {
    if (!decl.default_value.IsBool()) {
      errors->push_back("设置「" + decl.key + "」默认值须为逻辑型");
    }
    out.Set("default", decl.default_value);
  } else if (decl.type == "integer") {
    if (!decl.default_value.IsInt()) {
      errors->push_back("设置「" + decl.key + "」默认值须为整数");
    } else {
      if (decl.has_min && decl.default_value.integer < decl.min_value) {
        errors->push_back("设置「" + decl.key + "」默认值小于 minimum");
      }
      if (decl.has_max && decl.default_value.integer > decl.max_value) {
        errors->push_back("设置「" + decl.key + "」默认值大于 maximum");
      }
    }
    out.Set("default", decl.default_value);
    if (decl.has_min) out.Set("minimum", Json::Int(decl.min_value));
    if (decl.has_max) out.Set("maximum", Json::Int(decl.max_value));
  } else if (decl.type == "string") {
    if (!decl.default_value.IsString()) {
      errors->push_back("设置「" + decl.key + "」默认值须为文本");
    }
    out.Set("default", decl.default_value);
  } else if (decl.type == "enum") {
    if (decl.options.empty()) {
      errors->push_back("设置「" + decl.key + "」枚举选项为空");
    }
    if (!decl.default_value.IsString() ||
        std::find(decl.options.begin(), decl.options.end(),
                  decl.default_value.str) == decl.options.end()) {
      errors->push_back("设置「" + decl.key + "」枚举默认值不在选项中");
    }
    Json options = Json::Array();
    for (const auto& option : decl.options) {
      Json entry = Json::Object();
      entry.Set("value", Json::String(option));
      entry.Set("title", Json::String(option));
      options.array.push_back(std::move(entry));
    }
    out.Set("options", std::move(options));
    out.Set("default", decl.default_value);
  } else {
    errors->push_back("设置「" + decl.key + "」类型「" + decl.type +
                      "」PluginKit 不支持");
  }
  return out;
}

}  // namespace

KitPluginJsonResult BuildKitPluginJson(const PluginManifest& manifest,
                                       const std::string& target,
                                       const std::string& cpp_abi) {
  KitPluginJsonResult result;
  if (manifest.tier != Tier::Native) {
    result.errors.push_back(
        "只有原生档插件进 PluginKit，脚本/组件档保留沙箱");
    return result;
  }
  if (manifest.id.empty()) result.errors.push_back("插件 id 为空");
  if (target.empty()) result.errors.push_back("PluginKit target 为空");
  if (cpp_abi.empty()) {
    result.errors.push_back(
        "cpp_abi 为空（须取宿主 runtime identity，hpk abi）");
  }

  // The bridge module exports exactly four factories, one per
  // executable family (src/pluginkit/bridge/bridge.cpp
  // HPK_EXPORT_PLUGIN); PluginKit validates the approved
  // package's extension count against the module descriptor, so
  // the converted manifest must declare those four families --
  // not one entry per legacy class. Legacy classes are dispatch
  // targets inside the bridge (params carry class_name /
  // qualified_id), recorded in metadata.classes for provenance.
  // Declaring per-class entries made every multi-class legacy
  // package fail its first call with "module factory count
  // differs" (device, 2026-12-24 pk2 judgement).
  static const char* kBridgeFamilies[] = {
      "tiehuxer.menu-action", "tiehuxer.language",
      "tiehuxer.toolchain", "tiehuxer.build-task"};
  Json extensions = Json::Array();
  for (const char* family : kBridgeFamilies) {
    Json entry = Json::Object();
    entry.Set("point", Json::String(family));
    Json metadata = Json::Object();
    metadata.Set("bridge", Json::Bool(true));
    Json classes = Json::Array();
    for (const auto& decl : manifest.extensions) {
      const KitPointMapping* mapping = FindKitPointMapping(decl.point);
      if (mapping == nullptr) {
        if (family == kBridgeFamilies[0]) {
          result.errors.push_back("扩展点「" + decl.point +
                                  "」无 PluginKit 映射");
        }
        continue;
      }
      if (!mapping->executable) continue;  // declaration-only
      if (std::string(mapping->contract_point) != family) continue;
      Json cls = Json::Object();
      cls.Set("business_point", Json::String(decl.point));
      cls.Set("class", Json::String(decl.class_name));
      if (!decl.tool.empty()) cls.Set("tool", Json::String(decl.tool));
      if (decl.has_build_task) {
        cls.Set("build_task_id", Json::String(decl.build_task.id));
      }
      classes.array.push_back(std::move(cls));
    }
    metadata.Set("classes", std::move(classes));
    entry.Set("metadata", std::move(metadata));
    extensions.array.push_back(std::move(entry));
  }

  Json settings = Json::Array();
  for (const auto& decl : manifest.settings) {
    settings.array.push_back(SettingToKitJson(decl, &result.errors));
  }
  if (!result.errors.empty()) return result;

  Json modes = Json::Array();
  if (manifest.execution_modes.empty()) {
    modes.array.push_back(Json::String(kModeWorkerProcess));
  } else {
    for (const auto& mode : manifest.execution_modes) {
      modes.array.push_back(Json::String(mode));
    }
  }

  Json out = Json::Object();
  out.Set("schema_version", Json::Int(1));
  out.Set("id", Json::String(manifest.id));
  out.Set("version",
          Json::String(!manifest.version_name.empty()
                           ? manifest.version_name
                           : std::to_string(manifest.version_code)));
  out.Set("target", Json::String(target));
  out.Set("execution_modes", std::move(modes));
  out.Set("cpp_abi", Json::String(cpp_abi));
  out.Set("extensions", std::move(extensions));
  if (!settings.array.empty()) out.Set("settings", std::move(settings));
  result.ok = true;
  result.plugin_json = std::move(out);
  return result;
}

bool IsLegacyNativeManifest(const PluginManifest& manifest) {
  return manifest.tier == Tier::Native && manifest.sdk_version <= 7;
}

// ---- Stage-4 declaration/settings/grants re-source ----

namespace {

constexpr const char* kLegacyConversionKind =
    "tiehuxer-legacy-native-conversion";
constexpr const char* kDeclarationKind = "tiehuxer-declaration";
constexpr std::size_t kMaxDeclarationBytes = 256 * 1024;

std::string JsonString(const Json& object, const char* key) {
  const Json* value = object.Find(key);
  return value && value->IsString() ? value->str : std::string();
}

}  // namespace

std::string ParseKitDeclaration(const std::string& text,
                                KitDeclaration* out) {
  if (out == nullptr) return "tiehuxer.json 解析输出参数为空";
  if (text.size() > kMaxDeclarationBytes) {
    return "tiehuxer.json 超过 256 KiB 上限";
  }
  const JsonParseResult parsed = ParseJson(text);
  if (!parsed.ok) return "tiehuxer.json 不是合法 JSON：" + parsed.error;
  const Json& root = parsed.value;
  if (!root.IsObject()) return "tiehuxer.json 顶层必须是对象";
  if (root.HasDuplicateKeys()) return "tiehuxer.json 含重复键";
  const Json* schema = root.Find("schema");
  if (!schema || !schema->IsInt() || schema->integer != 1) {
    return "tiehuxer.json schema 须为 1";
  }
  const std::string kind = JsonString(root, "kind");
  const bool legacy = kind == kLegacyConversionKind;
  if (!legacy && !kind.empty() && kind != kDeclarationKind) {
    return "tiehuxer.json kind 未知：" + kind;
  }
  const std::string plugin_id = JsonString(root, "plugin_id");
  if (!IsValidPluginId(plugin_id)) {
    return "tiehuxer.json plugin_id 无效";
  }
  const Json* manifest_json = root.Find("manifest");
  if (!manifest_json || !manifest_json->IsObject()) {
    return "tiehuxer.json 缺 manifest 声明对象";
  }
  const ManifestParseResult manifest =
      ParseManifest(SerializeJson(*manifest_json));
  if (!manifest.ok) {
    return "tiehuxer.json manifest 声明无效：" +
           (manifest.errors.empty() ? std::string("?")
                                    : manifest.errors[0]);
  }
  if (manifest.manifest.id != plugin_id) {
    return "tiehuxer.json plugin_id 与 manifest.id 不符";
  }
  if (manifest.manifest.tier != Tier::Native) {
    return "tiehuxer.json manifest 不是原生档声明（脚本/组件档不进 "
           "PluginKit）";
  }
  KitDeclaration declaration;
  declaration.manifest = manifest.manifest;
  declaration.legacy_converted = legacy;
  if (legacy) {
    if (!IsLegacyNativeManifest(manifest.manifest)) {
      return "tiehuxer.json manifest 不是旧原生（native 且 "
             "sdkVersion<=7）声明";
    }
    const Json* legacy_json = root.Find("legacy");
    if (!legacy_json || !legacy_json->IsObject()) {
      return "tiehuxer.json 缺 legacy 来源记录";
    }
    declaration.original_digest =
        JsonString(*legacy_json, "original_digest");
    if (declaration.original_digest.size() != 64) {
      return "tiehuxer.json legacy.original_digest 无效";
    }
  }
  *out = std::move(declaration);
  return "";
}

namespace {

// Applies one kit catalog entry over an installed entry (registry
// entry being re-sourced, or a fresh kit-only entry). Returns
// false when the entry must not render as installed (kit-only
// without a usable declaration).
bool ApplyKitEntry(const KitCatalogEntry& entry,
                   InstalledPlugin* installed, bool kit_only,
                   std::vector<std::string>* problems) {
  KitDeclaration declaration;
  bool have_declaration = false;
  if (!entry.declaration_text.empty()) {
    if (entry.snapshot_digest != entry.digest) {
      problems->push_back(
          "插件「" + entry.id +
          "」声明快照与 PluginKit 包摘要不符（快照 " +
          entry.snapshot_digest.substr(0, 12) + "，包 " +
          entry.digest.substr(0, 12) +
          "），声明未生效，须重装或重新迁移");
    } else {
      const std::string error =
          ParseKitDeclaration(entry.declaration_text, &declaration);
      if (!error.empty()) {
        problems->push_back("插件「" + entry.id + "」" + error);
      } else if (declaration.manifest.id != entry.id) {
        problems->push_back("插件「" + entry.id +
                            "」声明 id 与 PluginKit 包 id 不符：" +
                            declaration.manifest.id);
      } else {
        have_declaration = true;
      }
    }
  }
  if (!have_declaration && kit_only) return false;
  if (have_declaration) {
    installed->manifest = declaration.manifest;
    if (installed->manifest.settings.empty() &&
        !entry.settings_schema.empty()) {
      // plugin.json schema is the settings declaration when the
      // business declaration carries none.
      installed->manifest.settings = entry.settings_schema;
    }
    if (!declaration.original_digest.empty()) {
      installed->payload_digest = declaration.original_digest;
    }
    installed->contract_fingerprint =
        ContractFingerprint(declaration.manifest);
  }
  if (installed->payload_digest.empty()) {
    installed->payload_digest = entry.digest;
  }
  installed->kit_sourced = true;
  installed->kit_digest = entry.digest;
  installed->enabled = entry.enabled;
  installed->execution_mode = kModeWorkerProcess;
  if (entry.grants_known) {
    installed->granted_services = entry.granted_services;
  } else if (kit_only) {
    installed->granted_services.clear();
    problems->push_back(
        "插件「" + entry.id +
        "」无 PluginKit 授权记录（四期前安装），宿主服务调用将"
        "拒绝，须重装或重新迁移记录授权");
  }
  // Registry grants stay as the fallback only while the registry
  // entry still exists and no kit grant record was written yet;
  // migration records the inherited grants before cleanup.
  if (entry.has_settings) {
    installed->settings_overrides = entry.settings_overrides;
    installed->settings_revision =
        entry.settings_revision.empty() ? 0 : 1;
    installed->settings_active_revision =
        entry.settings_active_revision == entry.settings_revision
            ? installed->settings_revision
            : 0;
  }
  if (!entry.package_dir.empty()) {
    installed->package_dir = entry.package_dir;
  }
  return true;
}

}  // namespace

std::vector<InstalledPlugin> MergeKitDeclarations(
    const std::vector<InstalledPlugin>& registry_installed,
    const std::vector<KitCatalogEntry>& kit_catalog,
    std::vector<std::string>* problems) {
  std::vector<std::string> local_problems;
  if (problems == nullptr) problems = &local_problems;
  std::map<std::string, const KitCatalogEntry*> kit_by_id;
  for (const KitCatalogEntry& entry : kit_catalog) {
    if (!kit_by_id.emplace(entry.id, &entry).second) {
      problems->push_back("PluginKit 目录含重复插件 id：" + entry.id);
    }
  }
  std::vector<InstalledPlugin> out;
  std::set<std::string> registry_ids;
  for (const InstalledPlugin& plugin : registry_installed) {
    registry_ids.insert(plugin.manifest.id);
    InstalledPlugin merged = plugin;
    const auto it = kit_by_id.find(plugin.manifest.id);
    if (!plugin.builtin && plugin.manifest.tier == Tier::Native &&
        it != kit_by_id.end()) {
      ApplyKitEntry(*it->second, &merged, /*kit_only=*/false,
                    problems);
    }
    out.push_back(std::move(merged));
  }
  std::vector<const KitCatalogEntry*> kit_only;
  for (const KitCatalogEntry& entry : kit_catalog) {
    if (!registry_ids.count(entry.id)) kit_only.push_back(&entry);
  }
  std::sort(kit_only.begin(), kit_only.end(),
            [](const KitCatalogEntry* a, const KitCatalogEntry* b) {
              return a->id < b->id;
            });
  for (const KitCatalogEntry* entry : kit_only) {
    InstalledPlugin installed;
    if (ApplyKitEntry(*entry, &installed, /*kit_only=*/true,
                      problems)) {
      out.push_back(std::move(installed));
    }
  }
  return out;
}

std::string ValidateKitSettingValue(const PluginManifest& manifest,
                                    const std::string& key,
                                    const Json& value) {
  for (const SettingDecl& decl : manifest.settings) {
    if (decl.key != key) continue;
    const std::string value_error = ValidateSettingValue(decl, value);
    return value_error.empty() ? std::string()
                               : "设置「" + key + "」" + value_error;
  }
  return "插件「" + manifest.id + "」没有设置项「" + key + "」";
}

PluginSettingsView KitSettingsView(const KitCatalogEntry& entry,
                                   const PluginManifest& manifest,
                                   std::string* error) {
  PluginSettingsView view;
  view.schema = !manifest.settings.empty() ? manifest.settings
                                           : entry.settings_schema;
  view.ok = entry.has_settings;
  if (!entry.has_settings) {
    view.error = "PluginKit 设置不可读：" + entry.id;
    if (error) *error = view.error;
    return view;
  }
  view.overrides = Json::Object();
  view.effective = Json::Object();
  std::string problems;
  for (const SettingDecl& decl : view.schema) {
    Json value = decl.default_value;
    const Json* kit_value = entry.settings_effective.Find(decl.key);
    if (kit_value) {
      const std::string invalid = ValidateSettingValue(decl, *kit_value);
      if (invalid.empty()) {
        value = *kit_value;
      } else {
        if (!problems.empty()) problems += "；";
        problems += "设置「" + decl.key + "」" + invalid;
      }
    }
    view.effective.Set(decl.key, value);
    const Json* override_value =
        entry.settings_overrides.Find(decl.key);
    if (override_value &&
        ValidateSettingValue(decl, *override_value).empty()) {
      view.overrides.Set(decl.key, *override_value);
    }
  }
  view.revision = entry.settings_revision.empty() ? 0 : 1;
  view.active_revision =
      entry.settings_active_revision == entry.settings_revision
          ? view.revision
          : 0;
  if (error) *error = problems;
  return view;
}

Json EffectiveSettingsJson(const InstalledPlugin& installed) {
  Json effective = Json::Object();
  for (const SettingDecl& decl : installed.manifest.settings) {
    Json value = decl.default_value;
    const Json* override_value =
        installed.settings_overrides.Find(decl.key);
    if (override_value &&
        ValidateSettingValue(decl, *override_value).empty()) {
      value = *override_value;
    }
    effective.Set(decl.key, std::move(value));
  }
  return effective;
}

namespace {

std::string SnapshotPath(const std::string& dir,
                         const std::string& plugin_id, bool pending) {
  return (std::filesystem::path(dir) /
          (plugin_id + (pending ? ".pending.json" : ".json")))
      .string();
}

bool ReadWholeFile(const std::string& path, std::string* out) {
  std::ifstream in(path, std::ios::binary);
  if (!in) return false;
  *out = std::string(std::istreambuf_iterator<char>(in),
                     std::istreambuf_iterator<char>());
  return true;
}

}  // namespace

std::string SaveKitDeclarationSnapshot(
    const std::string& dir, const KitDeclarationSnapshot& snapshot,
    bool pending) {
  if (!IsValidPluginId(snapshot.plugin_id)) {
    return "声明快照插件 id 无效：" + snapshot.plugin_id;
  }
  if (snapshot.kit_digest.empty()) {
    return "声明快照缺 PluginKit 包摘要：" + snapshot.plugin_id;
  }
  Json root = Json::Object();
  root.Set("schema", Json::Int(1));
  root.Set("kind", Json::String("tiehuxer-kit-declaration-snapshot"));
  root.Set("plugin_id", Json::String(snapshot.plugin_id));
  root.Set("kit_digest", Json::String(snapshot.kit_digest));
  root.Set("version", Json::String(snapshot.version));
  root.Set("declaration", Json::String(snapshot.declaration_text));
  root.Set("grants_known", Json::Bool(snapshot.grants_known));
  Json grants = Json::Array();
  for (const std::string& service : snapshot.granted_services) {
    grants.array.push_back(Json::String(service));
  }
  root.Set("granted_services", std::move(grants));
  root.Set("package_dir", Json::String(snapshot.package_dir));
  std::error_code ec;
  std::filesystem::create_directories(dir, ec);
  const std::string path = SnapshotPath(dir, snapshot.plugin_id, pending);
  const std::string tmp = path + ".tmp";
  {
    std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
    out << SerializeJson(root) << "\n";
    if (!out) return "声明快照写入失败：" + path;
  }
  std::filesystem::rename(tmp, path, ec);
  if (ec) return "声明快照落盘失败：" + path;
  return "";
}

std::vector<KitDeclarationSnapshot> LoadKitDeclarationSnapshots(
    const std::string& dir, std::vector<std::string>* problems) {
  std::vector<KitDeclarationSnapshot> out;
  std::error_code ec;
  for (const auto& file :
       std::filesystem::directory_iterator(dir, ec)) {
    const std::string name = file.path().filename().string();
    if (name.size() < 6 ||
        name.substr(name.size() - 5) != ".json") {
      continue;
    }
    std::string text;
    if (!ReadWholeFile(file.path().string(), &text)) continue;
    const JsonParseResult parsed = ParseJson(text);
    if (!parsed.ok || !parsed.value.IsObject()) {
      if (problems) {
        problems->push_back("声明快照损坏：" + name);
      }
      continue;
    }
    const Json& root = parsed.value;
    KitDeclarationSnapshot snapshot;
    snapshot.plugin_id = JsonString(root, "plugin_id");
    snapshot.kit_digest = JsonString(root, "kit_digest");
    snapshot.version = JsonString(root, "version");
    snapshot.declaration_text = JsonString(root, "declaration");
    const Json* known = root.Find("grants_known");
    snapshot.grants_known = known && known->IsBool() && known->boolean;
    if (const Json* grants = root.Find("granted_services");
        grants && grants->IsArray()) {
      for (const Json& service : grants->array) {
        if (service.IsString()) {
          snapshot.granted_services.push_back(service.str);
        }
      }
    }
    snapshot.package_dir = JsonString(root, "package_dir");
    if (!IsValidPluginId(snapshot.plugin_id) ||
        snapshot.kit_digest.empty()) {
      if (problems) {
        problems->push_back("声明快照字段无效：" + name);
      }
      continue;
    }
    out.push_back(std::move(snapshot));
  }
  return out;
}

void RemoveKitDeclarationSnapshots(const std::string& dir,
                                   const std::string& plugin_id) {
  if (!IsValidPluginId(plugin_id)) return;
  std::error_code ec;
  std::filesystem::remove(SnapshotPath(dir, plugin_id, false), ec);
  std::filesystem::remove(SnapshotPath(dir, plugin_id, true), ec);
}

}  // namespace tiehuxer::core::plugin
