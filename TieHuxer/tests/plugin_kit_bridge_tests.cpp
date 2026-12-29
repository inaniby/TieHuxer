// Host tests for the Lib-PluginKit migration bridge mapping layer
// (2026-12-24): every business extension point mapped exactly once,
// declaration-only points produce no factory, settings/grants convert
// with named refusals, script tier refused, legacy classification.
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>

#include "../src/core/plugin_kit_bridge.h"
#include "../src/core/plugin_setting_field.h"

using namespace tiehuxer::core::plugin;

static int failures = 0;
static int checks = 0;
#define CHECK(cond, msg)                                       \
  do {                                                         \
    ++checks;                                                  \
    if (!(cond)) {                                             \
      ++failures;                                              \
      std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, msg); \
    }                                                          \
  } while (0)

static PluginManifest NativeManifest() {
  PluginManifest m;
  m.id = "example.native";
  m.name = "示例原生插件";
  m.engine = "native";
  m.tier = Tier::Native;
  m.version_code = 3;
  m.version_name = "1.2";
  m.min_support = 3;
  m.sdk_version = 7;
  ExtensionDecl menu;
  menu.point = "domain.menu";
  menu.class_name = "菜单动作";
  m.extensions.push_back(menu);
  ExtensionDecl manager;
  manager.point = "project.manager";
  manager.class_name = "项目管理";
  m.extensions.push_back(manager);
  ExtensionDecl task;
  task.point = "project.buildTask";
  task.class_name = "生成版本号";
  task.has_build_task = true;
  task.build_task.id = "gen-version";
  task.build_task.title = "生成版本号";
  task.build_task.anchor = "before_compile";
  m.extensions.push_back(task);
  SettingDecl flag;
  flag.key = "enabled_flag";
  flag.type = "boolean";
  flag.title_zh = "开关";
  flag.default_value = Json::Bool(true);
  m.settings.push_back(flag);
  SettingDecl level;
  level.key = "level";
  level.type = "enum";
  level.title_zh = "等级";
  level.options = {"low", "high"};
  level.default_value = Json::String("low");
  m.settings.push_back(level);
  return m;
}

int main(int argc, char** argv) {
  const std::string root = argc > 1 ? argv[1] : ".";
  // Every business point mapped exactly once; no orphan mappings.
  for (const auto& point : ExtensionPoints()) {
    int count = 0;
    for (const auto& mapping : KitPointMappings()) {
      if (std::string(point.id) == mapping.business_point) ++count;
    }
    CHECK(count == 1, "each business point mapped exactly once");
  }
  CHECK(KitPointMappings().size() == ExtensionPoints().size(),
        "no orphan kit mappings");
  for (const auto& mapping : KitPointMappings()) {
    if (mapping.executable) {
      CHECK(std::string(mapping.contract_point).rfind("tiehuxer.", 0) == 0,
            "executable point has kit point id");
      CHECK(std::string(mapping.contract_id).size() > 0,
            "executable point has contract id");
    } else {
      CHECK(std::string(mapping.contract_point).empty(),
            "declaration-only point has no factory");
    }
  }

  // Service grants map 1:1; unknown refused by name.
  CHECK(KitServiceContractIds().size() == HostServices().size(),
        "service contract count");
  std::vector<std::string> mapped;
  CHECK(MapGrantedServicesToKit({"tiehuxer.host.editor",
                                 "tiehuxer.host.editor"},
                                &mapped)
                .empty() &&
            mapped.size() == 1,
        "grant mapping dedups");
  CHECK(!MapGrantedServicesToKit({"tiehuxer.host.nope"}, &mapped).empty() &&
            mapped.empty(),
        "unknown service refused by name");

  // plugin.json build: exactly the bridge module's four family
  // factories (PluginKit count-validates against the module
  // descriptor); legacy classes ride in metadata.classes.
  auto built = BuildKitPluginJson(NativeManifest(), "android-arm64-v8a",
                                  "android-testabi-29-arm64-v8a-debug");
  CHECK(built.ok, "kit plugin.json builds");
  if (built.ok) {
    const Json* ext = built.plugin_json.Find("extensions");
    CHECK(ext != nullptr && ext->array.size() == 4,
          "bridge four family factories declared");
    int class_entries = 0;
    if (ext != nullptr) {
      for (const Json& entry : ext->array) {
        const Json* meta = entry.Find("metadata");
        const Json* classes =
            meta != nullptr ? meta->Find("classes") : nullptr;
        if (classes != nullptr) class_entries += (int)classes->array.size();
      }
    }
    CHECK(class_entries == 2,
          "executable classes recorded, manager omitted");
    const Json* settings = built.plugin_json.Find("settings");
    CHECK(settings != nullptr && settings->array.size() == 2,
          "settings convert");
    CHECK(built.plugin_json.Find("version")->str == "1.2",
          "version_name wins");
    const Json* modes = built.plugin_json.Find("execution_modes");
    CHECK(modes != nullptr && modes->array.size() == 1 &&
              modes->array[0].str == "worker_process",
          "default worker mode");
  }

  // Named refusals: script tier, empty cpp_abi, bad enum default,
  // integer default out of bounds, unknown point.
  PluginManifest script = NativeManifest();
  script.tier = Tier::Script;
  CHECK(!BuildKitPluginJson(script, "android-arm64-v8a", "abi").ok,
        "script tier refused");
  CHECK(!BuildKitPluginJson(NativeManifest(), "android-arm64-v8a", "").ok,
        "empty cpp_abi refused");
  PluginManifest bad_enum = NativeManifest();
  bad_enum.settings[1].default_value = Json::String("mid");
  CHECK(!BuildKitPluginJson(bad_enum, "android-arm64-v8a", "abi").ok,
        "enum default outside options refused");
  PluginManifest bad_int = NativeManifest();
  SettingDecl num;
  num.key = "count";
  num.type = "integer";
  num.default_value = Json::Int(99);
  num.has_max = true;
  num.max_value = 10;
  bad_int.settings.push_back(num);
  CHECK(!BuildKitPluginJson(bad_int, "android-arm64-v8a", "abi").ok,
        "integer default out of bounds refused");
  PluginManifest unknown = NativeManifest();
  ExtensionDecl bogus;
  bogus.point = "domain.bogus";
  bogus.class_name = "X";
  unknown.extensions.push_back(bogus);
  CHECK(!BuildKitPluginJson(unknown, "android-arm64-v8a", "abi").ok,
        "unknown point refused");

  // Legacy classification: native sdk<=7 bridges, script never.
  CHECK(IsLegacyNativeManifest(NativeManifest()), "sdk7 native is legacy");
  PluginManifest future = NativeManifest();
  future.sdk_version = 8;
  CHECK(!IsLegacyNativeManifest(future), "sdk8 native is kit-native");
  CHECK(!IsLegacyNativeManifest(script), "script is not legacy native");

  // Stage-4 re-source: after the legacy registry entry is cleaned
  // up, declaration/settings/grants come from the kit catalog +
  // digest-bound tiehuxer.json snapshot, not the registry.
  {
    PluginManifest manifest = NativeManifest();
    manifest.target = "android-arm64-v8a";
    manifest.main = "plugin.so";
    manifest.services = {"tiehuxer.host.workspace",
                         "tiehuxer.host.progress",
                         "tiehuxer.host.editor"};
    Json declaration = Json::Object();
    declaration.Set("schema", Json::Int(1));
    declaration.Set("kind",
                    Json::String("tiehuxer-legacy-native-conversion"));
    declaration.Set("plugin_id", Json::String(manifest.id));
    declaration.Set("manifest", manifest.ToJson());
    Json legacy = Json::Object();
    legacy.Set("original_digest",
               Json::String(std::string(64, 'a')));
    declaration.Set("legacy", legacy);
    const std::string declaration_text = SerializeJson(declaration);

    KitDeclaration parsed;
    CHECK(ParseKitDeclaration(declaration_text, &parsed).empty() &&
              parsed.legacy_converted &&
              parsed.manifest.extensions.size() == 3,
          "legacy tiehuxer.json parses as kit declaration");
    Json new_decl = Json::Object();
    new_decl.Set("schema", Json::Int(1));
    new_decl.Set("kind", Json::String("tiehuxer-declaration"));
    new_decl.Set("plugin_id", Json::String(manifest.id));
    PluginManifest v8 = manifest;
    v8.sdk_version = 8;
    new_decl.Set("manifest", v8.ToJson());
    CHECK(ParseKitDeclaration(SerializeJson(new_decl), &parsed)
                  .empty() &&
              !parsed.legacy_converted,
          "new .hpk tiehuxer.json parses");
    CHECK(!ParseKitDeclaration("{\"schema\":1}", &parsed).empty(),
          "incomplete declaration refused by name");

    KitCatalogEntry entry;
    entry.id = manifest.id;
    entry.version = "1.2";
    entry.digest = std::string(64, 'b');
    entry.enabled = true;
    entry.declaration_text = declaration_text;
    entry.snapshot_digest = entry.digest;
    entry.package_dir = "/data/pluginkit-legacy/example.native.converted";
    entry.grants_known = true;
    entry.granted_services = {"tiehuxer.host.workspace"};
    entry.has_settings = true;
    entry.settings_overrides = Json::Object();
    entry.settings_overrides.Set("level", Json::String("high"));
    entry.settings_effective = Json::Object();
    entry.settings_effective.Set("enabled_flag", Json::Bool(true));
    entry.settings_effective.Set("level", Json::String("high"));
    entry.settings_revision = "r2";
    entry.settings_active_revision = "r1";

    // Registry cleaned up: kit-only merge must keep everything.
    std::vector<std::string> problems;
    const auto merged = MergeKitDeclarations({}, {entry}, &problems);
    CHECK(merged.size() == 1 && problems.empty(),
          "kit-only declaration survives registry cleanup");
    if (merged.size() != 1) {
      for (const auto& problem : problems) {
        std::printf("problem: %s\n", problem.c_str());
      }
      std::printf("plugin_kit_bridge: %d checks, %d failures\n",
                  checks, failures);
      return 1;
    }
    CHECK(merged[0].kit_sourced && merged[0].enabled &&
              merged[0].manifest.extensions.size() == 3 &&
              merged[0].package_dir == entry.package_dir,
          "kit-sourced entry carries declaration + package dir");
    CHECK(merged[0].granted_services ==
              std::vector<std::string>{"tiehuxer.host.workspace"},
          "grants come from kit record, not requested services");
    CHECK(merged[0].payload_digest == std::string(64, 'a') &&
              merged[0].kit_digest == entry.digest,
          "original digest provenance + kit digest both kept");
    const Json effective = EffectiveSettingsJson(merged[0]);
    CHECK(effective.Find("level") &&
              effective.Find("level")->str == "high" &&
              effective.Find("enabled_flag")->boolean,
          "effective settings from kit overrides + defaults");
    std::string settings_error;
    const PluginSettingsView view =
        KitSettingsView(entry, merged[0].manifest, &settings_error);
    CHECK(view.ok && view.schema.size() == 2 &&
              view.effective.Find("level")->str == "high" &&
              view.revision != view.active_revision,
          "kit settings view: schema/effective/saved-not-active");

    // Registry still present but kit grants/settings differ: kit wins.
    InstalledPlugin registry_entry;
    registry_entry.manifest = manifest;
    registry_entry.enabled = false;
    registry_entry.granted_services = {"tiehuxer.host.editor"};
    registry_entry.settings_overrides = Json::Object();
    registry_entry.settings_overrides.Set("level",
                                          Json::String("low"));
    problems.clear();
    const auto both =
        MergeKitDeclarations({registry_entry}, {entry}, &problems);
    CHECK(both.size() == 1 && both[0].enabled &&
              both[0].granted_services ==
                  std::vector<std::string>{"tiehuxer.host.workspace"} &&
              EffectiveSettingsJson(both[0]).Find("level")->str ==
                  "high",
          "kit enabled/grants/settings win over registry");

    // Stale snapshot (digest moved): declaration refused by name,
    // kit-only entry does not render.
    KitCatalogEntry stale = entry;
    stale.snapshot_digest = std::string(64, 'c');
    problems.clear();
    CHECK(MergeKitDeclarations({}, {stale}, &problems).empty() &&
              problems.size() == 1,
          "stale declaration snapshot refused by name");
    // No declaration at all: catalog row only, no fake entry.
    KitCatalogEntry bare = entry;
    bare.declaration_text.clear();
    problems.clear();
    CHECK(MergeKitDeclarations({}, {bare}, &problems).empty(),
          "declaration-less kit package stays catalog-only");
    // Unknown grants: fail closed + named.
    KitCatalogEntry unrecorded = entry;
    unrecorded.grants_known = false;
    unrecorded.granted_services.clear();
    problems.clear();
    const auto fail_closed =
        MergeKitDeclarations({}, {unrecorded}, &problems);
    CHECK(fail_closed.size() == 1 &&
              fail_closed[0].granted_services.empty() &&
              problems.size() == 1,
          "unknown grants fail closed and are named");

    // Snapshot store round-trip (incl. pending upgrade slot).
    const std::string dir =
        (std::filesystem::temp_directory_path() /
         "tiehuxer-kit-decl-test")
            .string();
    std::filesystem::remove_all(dir);
    KitDeclarationSnapshot snapshot;
    snapshot.plugin_id = manifest.id;
    snapshot.kit_digest = entry.digest;
    snapshot.version = entry.version;
    snapshot.declaration_text = declaration_text;
    snapshot.grants_known = true;
    snapshot.granted_services = entry.granted_services;
    snapshot.package_dir = entry.package_dir;
    CHECK(SaveKitDeclarationSnapshot(dir, snapshot, false).empty(),
          "snapshot saves");
    KitDeclarationSnapshot pending = snapshot;
    pending.kit_digest = std::string(64, 'd');
    CHECK(SaveKitDeclarationSnapshot(dir, pending, true).empty(),
          "pending snapshot saves beside live one");
    problems.clear();
    const auto loaded = LoadKitDeclarationSnapshots(dir, &problems);
    CHECK(loaded.size() == 2 && problems.empty(),
          "live + pending snapshots load");
    RemoveKitDeclarationSnapshots(dir, manifest.id);
    CHECK(LoadKitDeclarationSnapshots(dir, nullptr).empty(),
          "snapshots removed on uninstall");
    std::filesystem::remove_all(dir);
  }

  // ---- String-setting write validation + field sync
  // (2026-12-26 audit). Old kit path stored overlong strings
  // (PluginKit has no length cap) and KitSettingsView dropped
  // them on read-back: saved message, silent revert to default.
  {
    PluginManifest m;
    m.id = "example.kit-string";
    SettingDecl greeting;
    greeting.key = "greeting";
    greeting.type = "string";
    greeting.default_value = Json::String("你好");
    m.settings.push_back(greeting);
    CHECK(ValidateKitSettingValue(m, "greeting",
                                  Json::String("您好"))
              .empty(),
          "kit string setting normal value valid");
    CHECK(ValidateKitSettingValue(m, "greeting", Json::String(""))
              .empty(),
          "kit string setting empty value valid (no min declared)");
    CHECK(ValidateKitSettingValue(m, "greeting",
                                  Json::String(std::string(4096, 'a')))
              .empty(),
          "kit string setting at 4096-byte cap valid");
    const std::string overlong = ValidateKitSettingValue(
        m, "greeting", Json::String(std::string(4097, 'a')));
    CHECK(overlong.find("greeting") != std::string::npos &&
              overlong.find("4096") != std::string::npos,
          "kit string setting overlong rejected by name");
    CHECK(!ValidateKitSettingValue(m, "greeting", Json::Int(1))
               .empty(),
          "kit string setting type mismatch rejected");
    CHECK(!ValidateKitSettingValue(m, "nope", Json::String("x"))
               .empty(),
          "kit unknown setting key rejected by name");
  }
  {
    // Clean field, external change: reset to current.
    auto s = SyncSettingField("旧值", "旧值", "新值");
    CHECK(s.reset_to_current && s.synced == "新值",
          "field sync clean field follows external change");
    // Mid-edit typing: never clobbered, synced untouched.
    s = SyncSettingField("打字中", "旧值", "新值");
    CHECK(!s.reset_to_current && s.synced == "旧值",
          "field sync dirty typing not clobbered");
    // Just saved: field == current, synced advances (old code
    // left synced at the pre-save value forever).
    s = SyncSettingField("已保存", "旧值", "已保存");
    CHECK(!s.reset_to_current && s.synced == "已保存",
          "field sync advances synced after save");
    // After that save, an external change refreshes the clean
    // field (old code: field != stale synced, never refreshed).
    s = SyncSettingField("已保存", s.synced, "外部新值");
    CHECK(s.reset_to_current && s.synced == "外部新值",
          "field sync clean field refreshes after save+external");
    // Typing the pre-save value back after a save is mid-edit,
    // not clean (old code reset it to current: clobbered).
    s = SyncSettingField("旧值", "已保存", "已保存");
    CHECK(!s.reset_to_current && s.synced == "已保存",
          "field sync retyping old value not clobbered");
  }

  {
    // Integer setting direct edit (2026-12-28 anchor1228): a
    // large default is reachable by typing, errors are named,
    // the stepper moves in magnitude jumps and clamps.
    auto parsed = ParseIntegerSetting("dex_budget_bytes", "1", false, 0,
                                      false, 0);
    CHECK(parsed.ok && parsed.value == 1,
          "integer setting typed small value parses");
    parsed = ParseIntegerSetting("dex_budget_bytes", " 22300 ", false, 0,
                                 false, 0);
    CHECK(parsed.ok && parsed.value == 22300,
          "integer setting trims spaces");
    parsed = ParseIntegerSetting("dex_budget_bytes", "", false, 0, false, 0);
    CHECK(!parsed.ok &&
              parsed.error.find("dex_budget_bytes") != std::string::npos,
          "integer setting empty named");
    parsed = ParseIntegerSetting("dex_budget_bytes", "12x", false, 0,
                                 false, 0);
    CHECK(!parsed.ok &&
              parsed.error.find("不是整数") != std::string::npos,
          "integer setting junk named");
    parsed = ParseIntegerSetting("k", "99999999999999999999", false, 0,
                                 false, 0);
    CHECK(!parsed.ok &&
              parsed.error.find("超出整数范围") != std::string::npos,
          "integer setting overflow named");
    parsed = ParseIntegerSetting("k", "-5", true, 0, true, 10);
    CHECK(!parsed.ok &&
              parsed.error.find("小于下限 0") != std::string::npos,
          "integer setting below min named");
    parsed = ParseIntegerSetting("k", "11", true, 0, true, 10);
    CHECK(!parsed.ok &&
              parsed.error.find("大于上限 10") != std::string::npos,
          "integer setting above max named");
    CHECK(IntegerSettingStep(1048576, false, 0, false, 0) == 100000,
          "integer step magnitude for 1MiB");
    CHECK(IntegerSettingStep(22300, false, 0, false, 0) == 1000,
          "integer step magnitude for 22300");
    CHECK(IntegerSettingStep(5, false, 0, false, 0) == 1,
          "integer step small value stays 1");
    CHECK(IntegerSettingStep(5, true, 0, true, 10) == 1,
          "integer step narrow range caps step");
    CHECK(StepIntegerSetting(1048576, -100000, false, 0, false, 0) ==
              948576,
          "integer stepper down by magnitude step");
    CHECK(StepIntegerSetting(9, 5, true, 0, true, 10) == 10,
          "integer stepper clamps to max");
    CHECK(StepIntegerSetting(1, -5, true, 0, true, 10) == 0,
          "integer stepper clamps to min");
  }
  {
    // Same-id reinstall routing (2026-12-28 anchor1228): the old
    // route sent same-version packages to InstallPackage, which
    // refuses AlreadyInstalled -- a rebuilt package silently did
    // not take. New route replaces same-version new-digest and
    // refuses identical by name.
    CHECK(DecideKitInstallRoute(false, "", "", "0.1", "aaa") ==
              KitInstallRoute::Fresh,
          "kit route fresh install");
    CHECK(DecideKitInstallRoute(true, "0.1", "aaa", "0.2", "bbb") ==
              KitInstallRoute::Upgrade,
          "kit route different version upgrades");
    CHECK(DecideKitInstallRoute(true, "0.1", "aaa", "0.1", "bbb") ==
              KitInstallRoute::ReplaceSameVersion,
          "kit route same version new digest replaces");
    CHECK(DecideKitInstallRoute(true, "0.1", "aaa", "0.1", "aaa") ==
              KitInstallRoute::RefuseIdentical,
          "kit route identical refused by name");
  }
  {
    // Install-confirmation crash regression (2026-12-28
    // anchor1228): startOnDisplay must catch the display-launch
    // failure, fall back to the default display, and name the
    // degradation instead of killing the host. Source-structure
    // check (no Android runtime on host); the old source had no
    // catch and no fallback, so this fails on the old code.
    std::ifstream in(root +
                     "/platform/android/app/src/main/java/com/inanib/"
                     "aster/InstallResultReceiver.java");
    std::stringstream buffer;
    buffer << in.rdbuf();
    const std::string java = buffer.str();
    CHECK(!java.empty(), "install receiver source readable");
    CHECK(java.find("catch (RuntimeException") != std::string::npos,
          "install receiver catches display launch failure");
    CHECK(java.find("fallback=default_display") != std::string::npos,
          "install receiver falls back to default display");
    CHECK(java.find("install_prompt_degraded") != std::string::npos,
          "install receiver names prompt degradation");
    CHECK(java.find("static boolean startOnDisplay") !=
              std::string::npos,
          "install receiver reports start success to caller");
  }

  std::printf("plugin_kit_bridge: %d checks, %d failures\n", checks,
              failures);
  return failures == 0 ? 0 : 1;
}
