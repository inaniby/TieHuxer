// Host-side plugin core tests (THP-P0): manifest schema, contract
// fingerprint verified at inspect/install/activate, approval bound to
// payload digest, registry persistence, command directory, settings
// schema, and the THP-2 regression trio (minSupport 1/2 FAIL, 3 PASS).
// Pure C++ core, no HuxerUI dependency. argv[1] = TieHuxer root.
#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <chrono>
#include <fstream>
#include <thread>
#include <set>
#include <string>

#include "../src/core/plugin_core.h"
#include "../src/core/plugin_builtin.h"
#include "../src/core/plugin_extension.h"
#include "../src/core/plugin_exec.h"
#include "../src/core/plugin_script.h"
#include "../src/core/plugin_json.h"
#include "../src/core/plugin_manifest.h"
#include "../src/core/plugin_build_task.h"
#include "../src/core/plugin_project.h"
#include "../src/core/plugin_kit_legacy.h"
#include "../src/core/plugin_package_kind.h"
#include "../src/core/project_store.h"
#include "../src/core/plugin_sha256.h"
#include "../src/core/zip_import.h"

using namespace tiehuxer::core::plugin;
namespace fs = std::filesystem;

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

static bool Contains(const std::string& text, const std::string& needle) {
  return text.find(needle) != std::string::npos;
}
static bool AnyErrorContains(const std::vector<std::string>& errors,
                             const std::string& needle) {
  for (const auto& error : errors) {
    if (Contains(error, needle)) return true;
  }
  return false;
}
static void WriteFile(const fs::path& path, const std::string& content) {
  std::error_code ec;
  fs::create_directories(path.parent_path(), ec);
  std::ofstream out(path, std::ios::binary | std::ios::trunc);
  out << content;
}
static std::string ReadFile(const fs::path& path) {
  std::ifstream in(path, std::ios::binary);
  return std::string(std::istreambuf_iterator<char>(in),
                     std::istreambuf_iterator<char>());
}

// Minimal valid script manifest with knobs for the negative cases.
static std::string ManifestJson(const std::string& overrides = "") {
  // overrides: raw ",\"key\":value" fragments appended before the
  // closing brace would duplicate keys; instead tests pass full JSON
  // via ManifestWith() below. This helper is the plain valid form.
  (void)overrides;
  // Real .rmx program.json shape (aster-0.13.rmx / Javac8.rmx fields)
  // with the new-system engine value + services/settings additions.
  return R"({
    "id": "example.test-menu",
    "name": "测试菜单",
    "engine": "script",
    "description": "测试用脚本插件",
    "versionCode": 1,
    "versionName": "0.1",
    "minSupport": 3,
    "vendor": {"name": "tester", "email": "", "url": ""},
    "main": "main.t",
    "extension": [{"point": "domain.menu", "class": "TestMenuAction"}],
    "services": ["tiehuxer.host.diagnostics", "tiehuxer.host.editor"],
    "settings": [
      {"key": "repeat", "type": "integer", "title_zh": "次数",
       "default": 1, "min": 1, "max": 10},
      {"key": "mode", "type": "enum", "title_zh": "模式",
       "default": "a", "options": ["a", "b"]},
      {"key": "greeting", "type": "string", "title_zh": "问候语",
       "default": "你好"}
    ]
  })";
}
static std::string Replace(std::string text, const std::string& from,
                           const std::string& to) {
  const std::size_t at = text.find(from);
  if (at != std::string::npos) text.replace(at, from.size(), to);
  return text;
}

int main(int argc, char** argv) {
  const fs::path tiehuxer_root = argc > 1 ? argv[1] : ".";
  const fs::path root = fs::temp_directory_path() / "tiehuxer-plugin-tests";
  std::error_code ec;
  fs::remove_all(root, ec);
  fs::create_directories(root, ec);

  // ---- SHA-256 against FIPS 180-4 published vectors (independent
  // oracle, not this implementation's own output).
  CHECK(Sha256Hex("") ==
            "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855",
        "sha256 empty vector");
  CHECK(Sha256Hex("abc") ==
            "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad",
        "sha256 abc vector");
  CHECK(Sha256Hex("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq") ==
            "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1",
        "sha256 56-byte vector (padding edge)");
  {
    Sha256 chunked;
    const std::string million_a(1000000, 'a');
    for (std::size_t i = 0; i < million_a.size(); i += 7777) {
      chunked.Update(million_a.substr(i, 7777));
    }
    CHECK(chunked.FinalHex() ==
              "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0",
          "sha256 million-a chunked vector");
  }

  // ---- JSON parser/serializer.
  {
    const auto parsed = ParseJson(R"({"b":[1,true,null,"x"],"a":{"n":-2.5}})");
    CHECK(parsed.ok, "json parse nested");
    CHECK(CanonicalJson(parsed.value) ==
              R"({"a":{"n":-2.5},"b":[1,true,null,"x"]})",
          "json canonical sorts keys");
    const auto unicode = ParseJson(R"("A😀")");
    CHECK(unicode.ok && unicode.value.str == "A\xF0\x9F\x98\x80",
          "json surrogate pair to utf8");
    const auto dup = ParseJson(R"({"a":1,"a":2})");
    CHECK(dup.ok && dup.value.HasDuplicateKeys(),
          "json duplicate keys preserved for schema rejection");
    CHECK(!ParseJson(R"({"a":1,})").ok, "json trailing comma rejected");
    CHECK(!ParseJson("[1,2").ok, "json unterminated rejected");
    CHECK(!ParseJson(R"({"a":01})").ok, "json leading zero rejected");
    std::string deep(100, '[');
    CHECK(!ParseJson(deep).ok, "json depth cap");
    const auto round = ParseJson(SerializeJson(parsed.value));
    CHECK(round.ok && round.value == parsed.value, "json round trip");
  }

  // ---- Manifest schema: valid form and the THP-2 regression trio.
  {
    const auto valid = ParseManifest(ManifestJson());
    CHECK(valid.ok, "valid manifest parses");
    CHECK(valid.manifest.tier == Tier::Script &&
              valid.manifest.min_support == 3,
          "valid manifest fields");

    const auto old1 = ParseManifest(
        Replace(ManifestJson(), "\"minSupport\": 3", "\"minSupport\": 1"));
    CHECK(!old1.ok && AnyErrorContains(old1.errors, "minSupport=1") &&
              AnyErrorContains(old1.errors, "旧版本插件不兼容"),
          "REGRESSION minSupport=1 old package FAILs with version named");
    const auto old2 = ParseManifest(
        Replace(ManifestJson(), "\"minSupport\": 3", "\"minSupport\": 2"));
    CHECK(!old2.ok && AnyErrorContains(old2.errors, "minSupport=2") &&
              AnyErrorContains(old2.errors, "结绳 4.7"),
          "REGRESSION minSupport=2 old package FAILs with version named");
    const auto future = ParseManifest(
        Replace(ManifestJson(), "\"minSupport\": 3", "\"minSupport\": 4"));
    CHECK(!future.ok && AnyErrorContains(future.errors, "minSupport=4"),
          "minSupport>3 rejected naming required version");
    const auto missing = ParseManifest(
        Replace(ManifestJson(), "\"minSupport\": 3,", ""));
    CHECK(!missing.ok && AnyErrorContains(missing.errors, "minSupport"),
          "missing minSupport rejected, not defaulted");
    CHECK(valid.ok, "REGRESSION minSupport=3 new package PASSes");
  }

  // ---- Manifest schema: negative cases, each naming the problem.
  {
    auto rejects = [](const std::string& json, const std::string& needle,
                      const char* msg) {
      const auto result = ParseManifest(json);
      CHECK(!result.ok && AnyErrorContains(result.errors, needle), msg);
    };
    rejects(Replace(ManifestJson(), "\"engine\": \"script\"",
                    "\"engine\": \"plugin\""),
            "engine=plugin", "legacy DEX engine rejected even at minSupport 3");
    rejects(Replace(ManifestJson(), "\"engine\": \"script\"",
                    "\"engine\": \"js\""),
            "engine=js", "legacy JS engine rejected");
    rejects(Replace(ManifestJson(), "\"versionCode\": 1",
                    "\"versionCode\": 0"),
            "versionCode", "versionCode must be positive");
    rejects(Replace(ManifestJson(), "example.test-menu", "TestMenu"),
            "id", "id must be lowercase namespaced");
    rejects(Replace(ManifestJson(), "example.test-menu", "singlename"),
            "id", "id must be namespaced");
    rejects(Replace(ManifestJson(), "\"versionName\": \"0.1\"",
                    "\"versionName\": \"\""),
            "versionName", "versionName must be non-empty");
    rejects(Replace(ManifestJson(), "domain.menu",
                    "tiehuxer.nope"),
            "未知扩展点", "unknown extension point rejected");
    rejects(Replace(ManifestJson(), "domain.menu",
                    "project.toolchain"),
            "不能实现扩展点", "script tier barred from toolchain point");
    rejects(Replace(ManifestJson(), "domain.menu",
                    "designer.component"),
            "不能实现扩展点", "script tier barred from component point");
    rejects(Replace(ManifestJson(), "tiehuxer.host.editor",
                    "tiehuxer.host.network"),
            "未知宿主服务", "network is not a requestable service");
    rejects(Replace(ManifestJson(), "tiehuxer.host.editor",
                    "tiehuxer.host.diagnostics"),
            "重复", "duplicate service rejected");
    rejects(Replace(ManifestJson(), "\"main\": \"main.t\"",
                    "\"main\": \"../main.t\""),
            "相对路径", "main traversal rejected");
    rejects(Replace(ManifestJson(), "\"engine\": \"script\"",
                    "\"engine\": \"script\", \"target\": \"android-arm64-v8a\""),
            "不应带 target", "script manifest with target rejected");
    rejects(Replace(ManifestJson(), "\"default\": 1", "\"default\": 99"),
            "default 无效", "integer default out of range rejected");
    rejects(Replace(ManifestJson(), "\"default\": \"a\"",
                    "\"default\": \"zzz\""),
            "default 无效", "enum default outside options rejected");
    rejects(Replace(ManifestJson(), "\"key\": \"mode\"",
                    "\"key\": \"repeat\""),
            "重复", "duplicate setting key rejected");
    rejects("{not json", "不是合法 JSON", "malformed manifest JSON");
    // Component tier: designer.component point, class identifies it.
    std::string component = Replace(ManifestJson(), "\"engine\": \"script\"",
                                    "\"engine\": \"component\"");
    component = Replace(
        component, "{\"point\": \"domain.menu\", \"class\": \"TestMenuAction\"}",
        "{\"point\": \"designer.component\", \"class\": \"评分条\", "
        "\"component\": {\"name\": \"评分条\"}}");
    CHECK(ParseManifest(component).ok,
          "component declaration with class passes");
    rejects(Replace(component, "\"class\": \"评分条\"",
                    "\"class\": \"\""),
            "缺 class", "extension declaration needs class");
    // Real packages repeat a point with different classes (aster
    // plugin: two project.manager); same point+class is a duplicate.
    const std::string two_managers = Replace(
        ManifestJson(),
        "{\"point\": \"domain.menu\", \"class\": \"TestMenuAction\"}",
        "{\"point\": \"project.manager\", \"class\": \"A\"},"
        "{\"point\": \"project.manager\", \"class\": \"B\"}");
    CHECK(ParseManifest(two_managers).ok,
          "same point with different classes passes (real shape)");
    rejects(Replace(two_managers, "\"class\": \"B\"",
                    "\"class\": \"A\""),
            "重复", "same point+class duplicate rejected");
    // scope/tool/open/parent real optional fields.
    std::string scoped = Replace(
        ManifestJson(),
        "{\"point\": \"domain.menu\", \"class\": \"TestMenuAction\"}",
        "{\"point\": \"project.language\", \"class\": \"LangFactory\","
        "\"scope\": {\"unit\": \"project\", "
        "\"identifiers\": \"aster.proj\"}}");
    scoped = Replace(scoped, "\"vendor\"",
                     "\"parent\": \"studio.java.compiler8\", \"open\": "
                     "[{\"point\": \"tiecode.android.exceptionTranslator\","
                     "\"class\": \"TranslatorPoint\"}], \"vendor\"");
    const auto scoped_result = ParseManifest(scoped);
    CHECK(scoped_result.ok &&
              scoped_result.manifest.parent == "studio.java.compiler8" &&
              scoped_result.manifest.open_points.size() == 1 &&
              scoped_result.manifest.extensions[0].scope_identifiers ==
                  "aster.proj",
          "parent/open/scope real fields parse");
    // Native tier needs target; script entry file checked vs files.
    std::string native = Replace(ManifestJson(), "\"engine\": \"script\"",
                                 "\"engine\": \"native\"");
    rejects(native, "缺 target", "native manifest needs target");
    native = Replace(native, "\"main\": \"main.t\"",
                     "\"target\": \"android-arm64-v8a\"");
    native = Replace(native, "domain.menu",
                     "project.toolchain");
    rejects(native, "tool", "toolchain declaration needs tool id");
    native = Replace(native, "\"point\": \"project.toolchain\"",
                     "\"point\": \"project.toolchain\", "
                     "\"tool\": \"javac8\"");
    CHECK(ParseManifest(native).ok, "native toolchain manifest passes");
    rejects(Replace(native, "\"javac8\"", "\"aster\""),
            "tool", "toolchain tool aster rejected");
    rejects(Replace(ManifestJson(), "\"point\": \"domain.menu\"",
                    "\"point\": \"domain.menu\", \"tool\": \"x\""),
            "tool", "tool on non-toolchain point rejected");
    const auto valid = ParseManifest(ManifestJson());
    CHECK(!ValidateManifestAgainstFiles(valid.manifest, {"META-INF/program.json"})
               .empty(),
          "missing entry file caught against file list");
    CHECK(ValidateManifestAgainstFiles(valid.manifest,
                                       {"META-INF/program.json", "main.t"})
              .empty(),
          "entry present passes file check");
  }

  // ---- Contract fingerprint semantics.
  {
    const auto a = ParseManifest(ManifestJson()).manifest;
    // Same contract, different formatting/key order/service order.
    const std::string reordered = R"({"settings":[
      {"key":"repeat","type":"integer","title_zh":"次数","default":1,"min":1,"max":10},
      {"key":"mode","type":"enum","title_zh":"模式","default":"a","options":["a","b"]},
      {"key":"greeting","type":"string","title_zh":"问候语","default":"你好"}],
      "services":["tiehuxer.host.editor","tiehuxer.host.diagnostics"],
      "extension":[{"point":"domain.menu","class":"TestMenuAction"}],
      "main":"main.t","engine":"script","minSupport":3,
      "versionCode":99,"versionName":"9.9",
      "name":"改了名字","id":"example.test-menu"})";
    const auto b = ParseManifest(reordered);
    CHECK(b.ok, "reordered manifest parses");
    CHECK(ContractFingerprint(a) == ContractFingerprint(b.manifest),
          "fingerprint stable across formatting/order/name/version");
    const auto more_service = ParseManifest(Replace(
        ManifestJson(), "tiehuxer.host.editor", "tiehuxer.host.workspace"));
    CHECK(ContractFingerprint(a) !=
              ContractFingerprint(more_service.manifest),
          "fingerprint changes with service declaration");
    const auto other_default = ParseManifest(
        Replace(ManifestJson(), "\"default\": 1", "\"default\": 2"));
    CHECK(ContractFingerprint(a) !=
              ContractFingerprint(other_default.manifest),
          "fingerprint changes with settings schema");
    CHECK(ContractFingerprint(a).size() == 64, "fingerprint is sha256 hex");
  }

  // ---- Manager flow: inspect -> approve -> install -> enable ->
  // settings -> tamper checks -> upgrade -> uninstall.
  const fs::path pkg_dir = root / "pkg-test-menu";
  WriteFile(pkg_dir / "META-INF" / "program.json", ManifestJson());
  WriteFile(pkg_dir / "main.t", "// entry v1\n");
  PluginManager manager((root / "plugins").string());
  std::string error;
  {
    const InspectResult inspect = manager.InspectPackage(pkg_dir.string());
    CHECK(inspect.ok, "inspect directory package ok");
    CHECK(inspect.payload_digest.size() == 64 &&
              inspect.contract_fingerprint.size() == 64,
          "inspect computes digest+fingerprint (verify point 1)");
    CHECK(manager.ListInstalled().size() == 1 &&
              manager.ListInstalled()[0].builtin,
          "inspect does not install (only builtin listed)");

    Approval approval;
    CHECK(!manager.Approve(inspect, {"tiehuxer.host.workspace"}, "",
                           &approval, &error),
          "approve unrequested service rejected");
    CHECK(!manager.Approve(inspect, {}, "in_process", &approval, &error),
          "script tier in_process rejected");
    CHECK(manager.Approve(inspect, {"tiehuxer.host.diagnostics"}, "",
                          &approval, &error),
          "approve subset of requested services");
    CHECK(approval.execution_mode == kModeSandbox,
          "script default mode is sandbox");
    CHECK(manager.InstallPackage(inspect, approval, &error),
          "install approved package (verify point 2)");
    const auto installed = manager.ListInstalled();
    CHECK(installed.size() == 2 && installed[0].builtin &&
              installed[1].manifest.id == "example.test-menu" &&
              !installed[1].enabled &&
              installed[1].granted_services.size() == 1,
          "installed list shows plugin, disabled, granted subset only");
    // Registry persists across manager instances.
    PluginManager reopened((root / "plugins").string());
    CHECK(reopened.ListInstalled().size() == 2,
          "registry persisted to disk");

    CHECK(manager.SetEnabled("example.test-menu", true, &error),
          "enable runs activate verification (verify point 3)");
    PluginSettingsView view = manager.GetSettings("example.test-menu");
    CHECK(view.ok && view.effective.Find("repeat")->integer == 1 &&
              view.revision == 0 && view.active_revision == 0,
          "settings defaults effective");
    CHECK(manager.SetSetting("example.test-menu", "repeat", Json::Int(5),
                             &error),
          "set setting valid");
    CHECK(!manager.SetSetting("example.test-menu", "repeat", Json::Int(99),
                              &error),
          "set setting out of range rejected");
    CHECK(!manager.SetSetting("example.test-menu", "nope", Json::Int(1),
                              &error),
          "set unknown setting rejected");
    // String setting (registry path, 2026-12-26 audit): normal
    // and empty values save and read back; overlong is a named
    // rejection and leaves the stored value untouched.
    CHECK(manager.SetSetting("example.test-menu", "greeting",
                             Json::String("您好，世界"), &error),
          "set string setting valid");
    CHECK(manager.GetSettings("example.test-menu")
                  .effective.Find("greeting")
                  ->str == "您好，世界",
          "string setting reads back effective");
    CHECK(manager.SetSetting("example.test-menu", "greeting",
                             Json::String(""), &error) &&
              manager.GetSettings("example.test-menu")
                      .effective.Find("greeting")
                      ->str.empty(),
          "set string setting empty valid");
    CHECK(!manager.SetSetting("example.test-menu", "greeting",
                              Json::String(std::string(4097, 'a')),
                              &error) &&
              error.find("greeting") != std::string::npos &&
              error.find("4096") != std::string::npos,
          "set string setting overlong rejected by name");
    CHECK(manager.GetSettings("example.test-menu")
                  .effective.Find("greeting")
                  ->str.empty(),
          "overlong rejection leaves stored string untouched");
    view = manager.GetSettings("example.test-menu");
    CHECK(view.effective.Find("repeat")->integer == 5 &&
              view.revision == 3 && view.active_revision == 0,
          "saved-not-yet-active revision gap visible");
    CHECK(manager.SetEnabled("example.test-menu", false, &error) &&
              manager.SetEnabled("example.test-menu", true, &error),
          "disable/enable cycle");
    view = manager.GetSettings("example.test-menu");
    CHECK(view.active_revision == 3, "activation syncs settings revision");
  }

  // Tampered installed bytes: activation refused (verify point 3).
  {
    const fs::path installed_entry =
        fs::path(manager.package_dir("example.test-menu")) / "main.t";
    const std::string original = ReadFile(installed_entry);
    WriteFile(installed_entry, original + "// tampered\n");
    CHECK(!manager.VerifyActivation("example.test-menu", &error) &&
              Contains(error, "DigestMismatch"),
          "tampered payload fails activation with DigestMismatch");
    CHECK(!manager.SetEnabled("example.test-menu", true, &error),
          "enable refused on tampered bytes");
    WriteFile(installed_entry, original);
    CHECK(manager.VerifyActivation("example.test-menu", &error),
          "restored bytes pass activation again");
    // Tamper the contract itself (add a service to installed manifest).
    const fs::path installed_manifest =
        fs::path(manager.package_dir("example.test-menu")) / "META-INF" / "program.json";
    const std::string manifest_original = ReadFile(installed_manifest);
    WriteFile(installed_manifest,
              Replace(manifest_original, "tiehuxer.host.editor",
                      "tiehuxer.host.workspace"));
    CHECK(!manager.VerifyActivation("example.test-menu", &error) &&
              Contains(error, "ContractMismatch"),
          "tampered contract fails activation with ContractMismatch");
    WriteFile(installed_manifest, manifest_original);
    CHECK(manager.VerifyActivation("example.test-menu", &error),
          "restored contract passes activation");
  }

  // Approval binds bytes: change source after approval, install fails.
  {
    WriteFile(pkg_dir / "main.t", "// entry v2\n");
    const InspectResult inspect = manager.InspectPackage(pkg_dir.string());
    Approval approval;
    CHECK(manager.Approve(inspect,
                          {"tiehuxer.host.diagnostics",
                           "tiehuxer.host.editor"},
                          "", &approval, &error),
          "approve v2");
    WriteFile(pkg_dir / "main.t", "// entry v2 silently changed\n");
    CHECK(!manager.InstallPackage(inspect, approval, &error) &&
              Contains(error, "DigestMismatch"),
          "bytes changed after approval: install refused, re-approve");
    // Re-inspect + re-approve is the upgrade path.
    const InspectResult fresh = manager.InspectPackage(pkg_dir.string());
    CHECK(manager.Approve(fresh,
                          {"tiehuxer.host.diagnostics",
                           "tiehuxer.host.editor"},
                          "", &approval, &error) &&
              manager.InstallPackage(fresh, approval, &error),
          "upgrade after re-approval installs");
    InstalledPlugin upgraded;
    CHECK(manager.FindInstalled("example.test-menu", &upgraded) &&
              upgraded.enabled &&
              upgraded.granted_services.size() == 2,
          "upgrade keeps enabled state, grants come from new approval");
    const PluginSettingsView view = manager.GetSettings("example.test-menu");
    CHECK(view.effective.Find("repeat")->integer == 5,
          "upgrade preserves still-valid settings overrides");
  }

  // Uninstall keeps data by default; explicit delete removes it.
  {
    WriteFile(fs::path(manager.data_dir("example.test-menu")) / "state.txt",
              "keep me");
    CHECK(manager.UninstallPackage("example.test-menu", false, &error),
          "uninstall ok");
    CHECK(manager.ListInstalled().size() == 1 &&
              manager.ListInstalled()[0].builtin,
          "uninstalled from registry (builtin remains)");
    CHECK(fs::exists(fs::path(manager.data_dir("example.test-menu")) /
                     "state.txt"),
          "data kept on default uninstall");
    // Package body must be gone even when data is kept:
    // Programs/<id>/ incl. package/ snapshot + retained bundle
    // (2026-12-21 device residue).
    CHECK(!fs::exists(manager.program_dir("example.test-menu")) &&
              !fs::exists(manager.package_dir("example.test-menu")),
          "uninstall removes Programs/<id> incl. package snapshot");
    CHECK(!manager.UninstallPackage("example.test-menu", false, &error),
          "double uninstall rejected");
    // Builtin plugins: no uninstall/disable path at all (the plugin
    // page shows no such menu item; manager refuses by id too).
    CHECK(!manager.UninstallPackage("tiehuxer.builtin", true, &error) &&
              error.find("内置插件不支持卸载") != std::string::npos,
          "builtin uninstall refused");
    CHECK(!manager.UninstallPackage("tiehuxer.builtin.tiecode", true,
                                    &error),
          "builtin manager uninstall refused");
    CHECK(!manager.SetEnabled("tiehuxer.builtin", false, &error) &&
              error.find("内置插件不支持禁用") != std::string::npos,
          "builtin disable refused");
    // Builtin settings (2026-12-19): the 中文系列管理器 declares
    // dev_mode; it persists as a registry shadow entry merged back
    // into the builtin (settings only, still enabled/builtin, one
    // list entry), and unknown keys / wrong types are refused.
    {
      const std::string cn = "tiehuxer.builtin.cn-manager";
      PluginSettingsView view = manager.GetSettings(cn);
      CHECK(view.ok && view.schema.size() == 1 &&
                view.schema[0].key == "dev_mode" &&
                view.schema[0].type == "boolean" &&
                view.effective.Find("dev_mode") &&
                !view.effective.Find("dev_mode")->boolean,
            "builtin cn-manager declares dev_mode setting, default off");
      CHECK(manager.SetSetting(cn, "dev_mode", Json::Bool(true), &error),
            "builtin dev_mode setting saves");
      view = manager.GetSettings(cn);
      CHECK(view.effective.Find("dev_mode")->boolean &&
                view.revision == view.active_revision,
            "builtin dev_mode effective immediately (always enabled)");
      const auto listed = manager.ListInstalled();
      int cn_count = 0;
      for (const auto& plugin : listed) {
        if (plugin.manifest.id != cn) continue;
        ++cn_count;
        CHECK(plugin.builtin && plugin.enabled &&
                  plugin.settings_overrides.Find("dev_mode") &&
                  plugin.settings_overrides.Find("dev_mode")->boolean,
              "builtin shadow merges settings only, stays builtin+enabled");
      }
      CHECK(cn_count == 1, "builtin listed once despite shadow entry");
      CHECK(!manager.SetSetting(cn, "nope", Json::Bool(true), &error),
            "builtin unknown setting key refused");
      CHECK(!manager.SetSetting(cn, "dev_mode", Json::Int(1), &error),
            "builtin dev_mode wrong type refused");
      CHECK(manager.SetSetting(cn, "dev_mode", Json::Bool(false), &error) &&
                !manager.GetSettings(cn)
                     .effective.Find("dev_mode")
                     ->boolean,
            "builtin dev_mode toggles back off and persists");
    }
    const InspectResult inspect = manager.InspectPackage(pkg_dir.string());
    Approval approval;
    CHECK(manager.Approve(inspect, {}, "", &approval, &error) &&
              manager.InstallPackage(inspect, approval, &error) &&
              manager.UninstallPackage("example.test-menu", true, &error),
          "reinstall then uninstall with data delete");
    CHECK(!fs::exists(manager.data_dir("example.test-menu")),
          "data removed on explicit delete");
    CHECK(!fs::exists(manager.program_dir("example.test-menu")),
          "Programs/<id> removed on delete-data uninstall too");
  }

  // Old packages at inspect: 1/2 FAIL, 3 PASS (package-level trio),
  // plus a bare .rmx-shaped directory (program.json only).
  {
    for (const int old : {1, 2}) {
      const fs::path old_dir = root / ("pkg-old-" + std::to_string(old));
      // Real old shape: engine=plugin (DEX) + minSupport 1/2, as in
      // TiecodePasteJava.rmx (1) and Javac8.rmx / aster-0.13.rmx (2).
      std::string old_manifest = Replace(
          ManifestJson(), "\"engine\": \"script\"",
          "\"engine\": \"plugin\"");
      old_manifest = Replace(old_manifest, "\"minSupport\": 3",
                             "\"minSupport\": " + std::to_string(old));
      WriteFile(old_dir / "META-INF" / "program.json", old_manifest);
      WriteFile(old_dir / "main.t", "// old\n");
      const InspectResult inspect = manager.InspectPackage(old_dir.string());
      CHECK(!inspect.ok &&
                AnyErrorContains(inspect.errors,
                                 "minSupport=" + std::to_string(old)),
            old == 1 ? "REGRESSION inspect rejects minSupport=1 package"
                     : "REGRESSION inspect rejects minSupport=2 package");
    }
    const fs::path no_manifest_dir = root / "pkg-no-manifest";
    WriteFile(no_manifest_dir / "main.t", "// no manifest\n");
    const InspectResult no_manifest =
        manager.InspectPackage(no_manifest_dir.string());
    CHECK(!no_manifest.ok &&
              AnyErrorContains(no_manifest.errors, "META-INF/program.json"),
          "package without META-INF/program.json rejected at inspect");
    // Parent dependency (real: pastejava parent=studio.java.compiler8):
    // installs, but enabling fails until the parent is installed.
    const fs::path child_dir = root / "pkg-child";
    WriteFile(child_dir / "META-INF" / "program.json",
              Replace(ManifestJson(), "\"vendor\"",
                      "\"parent\": \"studio.java.compiler8\", \"vendor\""));
    WriteFile(child_dir / "main.t", "// child\n");
    const InspectResult child = manager.InspectPackage(child_dir.string());
    Approval child_approval;
    CHECK(child.ok &&
              manager.Approve(child, {}, "", &child_approval, &error) &&
              manager.InstallPackage(child, child_approval, &error),
          "child plugin with parent installs");
    CHECK(!manager.SetEnabled("example.test-menu", true, &error) &&
              Contains(error, "studio.java.compiler8"),
          "enable refused while parent not installed");
    CHECK(manager.UninstallPackage("example.test-menu", true, &error),
          "cleanup child plugin");
    const InspectResult current = manager.InspectPackage(pkg_dir.string());
    CHECK(current.ok, "REGRESSION inspect accepts minSupport=3 package");
  }

  // .rmx bundle form: same digest as directory form, installs.
  {
    const fs::path zip_path = root / "pkg-test-menu.rmx";
    const auto exported = tiehuxer::core::ExportProjectZip(
        pkg_dir.string(), zip_path.string());
    CHECK(exported.ok, "export package zip for bundle test");
    const InspectResult from_dir = manager.InspectPackage(pkg_dir.string());
    const InspectResult from_zip = manager.InspectPackage(zip_path.string());
    CHECK(from_zip.ok && from_zip.source_is_zip, "inspect .rmx bundle ok");
    CHECK(from_zip.payload_digest == from_dir.payload_digest &&
              from_zip.contract_fingerprint ==
                  from_dir.contract_fingerprint,
          "zip and directory forms share digest+fingerprint");
    Approval approval;
    CHECK(manager.Approve(from_zip, {"tiehuxer.host.diagnostics"}, "",
                          &approval, &error) &&
              manager.InstallPackage(from_zip, approval, &error),
          "install from .rmx bundle");
    CHECK(manager.SetEnabled("example.test-menu", true, &error),
          "rmx-installed plugin activates");
    CHECK(manager.UninstallPackage("example.test-menu", true, &error),
          "cleanup rmx-installed plugin");
  }

  // Native tier skeleton: worker default, in_process double opt-in.
  {
    const fs::path native_dir = root / "pkg-native";
    std::string native = Replace(ManifestJson(), "\"engine\": \"script\"",
                                 "\"engine\": \"native\"");
    native = Replace(native, "\"main\": \"main.t\"",
                     "\"target\": \"android-arm64-v8a\", "
                     "\"page_size\": \"any\"");
    native = Replace(native, "domain.menu",
                     "project.toolchain");
    native = Replace(native, "\"point\": \"project.toolchain\"",
                     "\"point\": \"project.toolchain\", "
                     "\"tool\": \"javac8\"");
    WriteFile(native_dir / "META-INF" / "program.json", native);
    WriteFile(native_dir / "plugin.so", "not-a-real-so-p0-skeleton");
    const InspectResult inspect = manager.InspectPackage(native_dir.string());
    CHECK(inspect.ok, "native package inspects (main defaults plugin.so)");
    Approval approval;
    CHECK(manager.Approve(inspect, {}, "", &approval, &error) &&
              approval.execution_mode == kModeWorkerProcess,
          "native default mode is worker_process");
    CHECK(!manager.Approve(inspect, {}, "in_process", &approval, &error),
          "in_process without manifest declaration rejected");
    CHECK(manager.InstallPackage(inspect, approval, &error) &&
              manager.SetEnabled("example.test-menu", true, &error),
          "native skeleton installs+enables (no execution in P0)");
    CHECK(manager.UninstallPackage("example.test-menu", true, &error),
          "cleanup native skeleton");
  }

  // Project-type registration (create-project dropdown): manifest
  // data form of the real project.manager code registration, shaped
  // like the Aster plugin's two managers （安卓 + Linux).
  {
    const fs::path types_dir = root / "pkg-aster-like";
    std::string manifest = Replace(
        ManifestJson(),
        "{\"point\": \"domain.menu\", \"class\": \"TestMenuAction\"}",
        "{\"point\": \"project.manager\","
        "\"class\": \"AsterProjectManager\","
        "\"project_type\": {\"identifier\": \"aster.proj\","
        "\"name\": \"Aster 安卓工程\", \"category\": \"application\","
        "\"icon\": \"resources/icon.png\","
        "\"templates\": [{\"id\": \"aster_app_zh\","
        "\"name\": \"Aster 安卓工程（中文）\"},"
        "{\"id\": \"aster_app_en\", \"name\": \"Aster Android (EN)\"}]}},"
        "{\"point\": \"project.manager\","
        "\"class\": \"AsterLinuxProjectManager\","
        "\"project_type\": {\"identifier\": \"aster.linux\","
        "\"name\": \"Aster Linux 工程\", \"category\": \"console\","
        "\"templates\": [{\"id\": \"aster_linux_zh\","
        "\"name\": \"Aster Linux 工程（中文）\"}],"
        "\"create_fields\": [{\"key\": \"project_name\", \"label\": \"工程名称\", \"kind\": \"text\", \"default\": \"我的Linux工程\"}]}}");
    WriteFile(types_dir / "META-INF" / "program.json", manifest);
    WriteFile(types_dir / "main.t", "// managers\n");
    const InspectResult missing_icon =
        manager.InspectPackage(types_dir.string());
    CHECK(!missing_icon.ok &&
              AnyErrorContains(missing_icon.errors, "工程类型图标"),
          "declared project-type icon must exist in package");
    WriteFile(types_dir / "resources" / "icon.png", "png-bytes");
    const InspectResult inspect = manager.InspectPackage(types_dir.string());
    CHECK(inspect.ok, "aster-like two-manager package inspects");
    Approval approval;
    CHECK(manager.Approve(inspect, {}, "", &approval, &error) &&
              manager.InstallPackage(inspect, approval, &error),
          "project-type plugin installs");
    CHECK(manager.ListProjectTypes().size() == 4,
          "disabled plugin types hidden (builtin four remain)");
    CHECK(manager.ListProjectTypes(false).size() == 6,
          "both declared project types registered");
    CHECK(manager.SetEnabled("example.test-menu", true, &error),
          "enable project-type plugin");
    const auto types = manager.ListProjectTypes();
    CHECK(types.size() == 6 && types[0].builtin &&
              types[4].type.identifier == "aster.proj" &&
              types[4].type.name == "Aster 安卓工程" &&
              types[4].type.templates.size() == 2 &&
              !types[4].icon_path.empty() &&
              types[5].type.identifier == "aster.linux" &&
              types[5].type.category == "console" && types[5].type.create_fields.size() == 1 && types[5].type.create_fields[0].default_value == "我的Linux工程",
          "dropdown list carries identifier/name/category/icon/templates");
    CHECK(manager.UninstallPackage("example.test-menu", true, &error),
          "cleanup project-type plugin");
    // Schema negatives.
    const auto bad_category = ParseManifest(
        Replace(manifest, "\"category\": \"console\"",
                "\"category\": \"game\""));
    CHECK(!bad_category.ok &&
              AnyErrorContains(bad_category.errors, "category"),
          "project_type category enum enforced");
    const auto wrong_point = ParseManifest(Replace(
        ManifestJson(),
        "{\"point\": \"domain.menu\", \"class\": \"TestMenuAction\"}",
        "{\"point\": \"domain.menu\", \"class\": \"A\","
        "\"project_type\": {\"identifier\": \"x.y\", \"name\": \"X\","
        "\"category\": \"console\","
        "\"templates\": [{\"id\": \"t\", \"name\": \"T\"}]}}"));
    CHECK(!wrong_point.ok &&
              AnyErrorContains(wrong_point.errors, "project.manager"),
          "project_type only on project.manager point");
    const auto bad_field_kind = ParseManifest(Replace(manifest, "\"kind\": \"text\"", "\"kind\": \"slider\""));
    CHECK(!bad_field_kind.ok && AnyErrorContains(bad_field_kind.errors, "kind"), "create_fields kind enum enforced");
    // Registry: host-supplied builtin types + enabled plugin types,
    // dynamic in/out on enable/disable/uninstall. Builtin fixture is
    // supplied by the test as the host would; plugin types (JS/
    // Python/Aster forms) are never hardcoded in the core.
    const std::vector<ProjectTypeDecl> builtin = {
        {"tiecode.android", "结绳安卓工程", "application", "",
         {{"tieapp_old_default", "空工程模板", ""}}},
        {"tiecode.web", "结绳网页工程", "application", "",
         {{"tieapp_web", "网页模板", ""}}},
        {"tiecode.linux", "结绳Linux工程", "console", "",
         {{"tieapp_linux", "Linux 模板", ""}}},
    };
    ProjectTypeRegistry registry = manager.BuildProjectTypeRegistry(builtin);
    CHECK(registry.entries.size() == 4 &&
              registry.entries[0].source == "builtin",
          "registry starts with builtin types only (no plugin installed)");
    const InspectResult again = manager.InspectPackage(types_dir.string());
    CHECK(manager.Approve(again, {}, "", &approval, &error) &&
              manager.InstallPackage(again, approval, &error),
          "reinstall project-type plugin for registry test");
    registry = manager.BuildProjectTypeRegistry(builtin);
    CHECK(registry.entries.size() == 4,
          "installed-but-disabled plugin types stay out of registry");
    CHECK(manager.SetEnabled("example.test-menu", true, &error),
          "enable for registry test");
    registry = manager.BuildProjectTypeRegistry(builtin);
    CHECK(registry.entries.size() == 6 &&
              registry.entries[4].type.name == "Aster 安卓工程" &&
              registry.entries[4].source == "example.test-menu" &&
              registry.entries[5].type.name == "Aster Linux 工程",
          "enabled plugin types enter registry after builtin types");
    CHECK(manager.SetEnabled("example.test-menu", false, &error),
          "disable for registry test");
    CHECK(manager.BuildProjectTypeRegistry(builtin).entries.size() == 4,
          "disabled plugin types leave registry");
    CHECK(manager.SetEnabled("example.test-menu", true, &error) &&
              manager.UninstallPackage("example.test-menu", true, &error),
          "uninstall for registry test");
    CHECK(manager.BuildProjectTypeRegistry(builtin).entries.size() == 4,
          "uninstalled plugin types leave registry");
    CHECK(FindCommand("plugin.project_types") != nullptr &&
              ValidateCommandCall("plugin.project_types",
                                  R"({"enabled_only":true})")
                  .empty(),
          "command directory covers project-type listing");
  }

  // Corrupt registry fails closed instead of silently emptying.
  {
    PluginManager corrupt((root / "corrupt-plugins").string());
    WriteFile(fs::path(corrupt.registry_path()), "{broken");
    CHECK(!corrupt.SetEnabled("example.test-menu", true, &error) &&
              Contains(error, "注册表损坏"),
          "corrupt registry reported, not wiped");
  }

  // Command directory + capabilities.
  {
    CHECK(FindCommand("plugin.inspect") != nullptr, "command directory hit");
    CHECK(FindCommand("system.run") == nullptr,
          "system.run is not in the command directory");
    CHECK(ValidateCommandCall("plugin.inspect", R"({"path":"/x"})").empty(),
          "valid command call passes");
    CHECK(!ValidateCommandCall("plugin.inspect", "{}").empty(),
          "missing required param rejected");
    CHECK(!ValidateCommandCall("plugin.inspect",
                               R"({"path":1})")
               .empty(),
          "param type mismatch rejected");
    CHECK(!ValidateCommandCall("plugin.inspect",
                               R"({"path":"/x","shell":"rm"})")
               .empty(),
          "directory-external param rejected");
    CHECK(!ValidateCommandCall("plugin.nope", "{}").empty(),
          "unknown command rejected");
    const std::string oversized =
        "{\"path\":\"" + std::string(kMaxCommandParamBytes, 'x') + "\"}";
    CHECK(!ValidateCommandCall("plugin.inspect", oversized).empty(),
          "oversized params rejected (128 KiB cap, THP-5)");
    for (const auto& command : CommandDirectory()) {
      CHECK(command.deadline_ms == 5000 &&
                command.max_param_bytes == kMaxCommandParamBytes &&
                command.max_result_bytes == kMaxCommandResultBytes,
            "command limits follow THP-5");
      CHECK(std::string(command.required_service).empty(),
            "plugin management commands are host-local only");
    }
    const HostCapabilities caps = Capabilities();
    CHECK(caps.min_support == 3 && caps.tiers.size() == 3,
          "capabilities report minSupport=3 and three tiers");
    bool tiers_honest = true;
    for (const auto& tier : caps.tiers) {
      // All three tiers available: script sandbox (P3), native
      // worker (P5), component declaration surface (2026-12-27,
      // unified designer registry, no code execution).
      tiers_honest = tiers_honest && tier.execution_available;
    }
    CHECK(tiers_honest,
          "capabilities: all three tiers available");
    const std::string caps_json = SerializeJson(caps.ToJson());
    CHECK(Contains(caps_json, "\"minSupport\":3") &&
              Contains(caps_json, "plugin.inspect"),
          "capabilities JSON carries version + command directory");
  }

  // Import candidate scan (plugin page drop-folder).
  {
    const fs::path import_dir = root / "import";
    WriteFile(import_dir / "a.zip", "zip-bytes");
    WriteFile(import_dir / "b.hpk", "hpk-bytes");
    WriteFile(import_dir / "dirpkg" / "META-INF" / "program.json", ManifestJson());
    WriteFile(import_dir / "notes.txt", "ignore me");
    WriteFile(import_dir / "emptydir" / "x.txt", "no manifest");
    const auto candidates = ScanImportCandidates(import_dir.string());
    CHECK(candidates.size() == 3, "import scan finds zip+hpk+dir package");
  }

  // The shipped example package: full P0 path end to end.
  {
    const fs::path example =
        tiehuxer_root / "examples" / "plugins" / "hello-menu";
    CHECK(fs::exists(example / "META-INF" / "program.json"),
          "example plugin package present in repo");
    PluginManager example_manager((root / "example-plugins").string());
    const InspectResult inspect =
        example_manager.InspectPackage(example.string());
    CHECK(inspect.ok, "example plugin inspects clean");
    if (!inspect.ok) {
      for (const auto& e : inspect.errors) std::printf("  example: %s\n", e.c_str());
    }
    Approval approval;
    CHECK(example_manager.Approve(inspect, inspect.manifest.services, "",
                                  &approval, &error) &&
              example_manager.InstallPackage(inspect, approval, &error),
          "example plugin approve+install");
    const auto list = example_manager.ListInstalled();
    CHECK(list.size() == 2 && list[0].builtin &&
              list[1].manifest.id == "example.hello-menu",
          "example plugin visible in installed list");
    CHECK(example_manager.SetEnabled("example.hello-menu", true, &error),
          "example plugin enables (activate verification)");
    CHECK(example_manager.SetEnabled("example.hello-menu", false, &error),
          "example plugin disables");
    CHECK(example_manager.UninstallPackage("example.hello-menu", true,
                                           &error),
          "example plugin uninstalls");
    CHECK(example_manager.ListInstalled().size() == 1 &&
              example_manager.ListInstalled()[0].builtin,
          "example plugin gone after uninstall (builtin remains)");
  }

  // ---- Extension-point interfaces (PLUGIN-INTERFACES.md): manifest
  // data declarations + UI contribution / run-config / completion
  // registries, host builtin entries dogfooding the same tables.
  {
    // A plugin declaring every new data form, shaped like the real
    // surfaces: dots-menu verify item, panel tab, home entry,
    // language engine with static symbols, manager run configs,
    // open-with editor, creation option.
    const std::string rich = R"JSON({
      "id": "example.rich", "name": "富接口插件", "engine": "script",
      "versionCode": 1, "versionName": "0.1", "minSupport": 3,
      "main": "main.t",
      "extension": [
        {"point": "domain.menu", "class": "VerifyAction",
         "ui": {"id": "verify", "title": "Aster：验证…", "order": 900,
                "group": "plugin",
                "when": {"project_types": ["aster.proj"]}}},
        {"point": "domain.menu.editor.code", "class": "PasteAction",
         "ui": {"id": "paste", "title": "粘贴转换", "order": 500,
                "when": {"file_extensions": [".t"],
                         "requires_selection": true}}},
        {"point": "project.event.fileUi", "class": "CompressAction",
         "ui": {"id": "compress", "title": "压缩图片", "order": 500,
                "when": {"file_extensions": [".png"], "target": "file"}}},
        {"point": "domain.panel", "class": "TerminalTab",
         "ui": {"id": "my-terminal", "title": "我的终端", "order": 30}},
        {"point": "domain.home", "class": "HomeEntry",
         "ui": {"id": "rich-home", "title": "富接口", "order": 500}},
        {"point": "project.language.engine", "class": "AsterEngine",
         "language": {"id": "aster", "file_extensions": [".ast"],
                      "capabilities": ["completion", "diagnostics"],
                      "symbols": [
                        {"label": "输出", "kind": "function",
                         "detail": "文本.输出",
                         "insert_text": "文本.输出($0)"},
                        {"label": "输出错误", "kind": "function"}]}},
        {"point": "project.manager", "class": "AsterManager",
         "project_type": {"identifier": "aster.proj",
                          "name": "Aster 安卓工程",
                          "category": "application",
                          "templates": [{"id": "app", "name": "空工程"}]},
         "run_configs": [
           {"id": "debug", "title": "Aster 调试运行", "kind": "debug",
            "action": "build_terminal", "order": 5},
           {"id": "release", "title": "Aster 正式打包", "kind": "release",
            "order": 15}]},
        {"point": "project.file.openWithEditor", "class": "LayoutEditor",
         "editor": {"id": "layout", "title": "布局设计器",
                    "file_extensions": [".t"], "priority": 50}},
        {"point": "project.file.creationOption", "class": "NewLayout",
         "creation": {"id": "layout-file", "title": "布局文件",
                      "file_name_template": "布局.t",
                      "content_template": "// 布局\n"}}
      ],
      "services": ["tiehuxer.host.diagnostics"]
    })JSON";
    const auto parsed = ParseManifest(rich);
    CHECK(parsed.ok, "rich interface manifest parses");
    if (!parsed.ok) {
      for (const auto& e : parsed.errors) std::printf("  rich: %s\n", e.c_str());
    }
    CHECK(parsed.manifest.extensions.size() == 9 &&
              parsed.manifest.extensions[0].has_ui &&
              parsed.manifest.extensions[0].ui.title == "Aster：验证…" &&
              parsed.manifest.extensions[3].ui.content == "log",
          "ui declarations parsed, panel content defaults to log");
    CHECK(parsed.manifest.extensions[5].has_language &&
              parsed.manifest.extensions[5].language.symbols.size() == 2 &&
              parsed.manifest.extensions[6].run_configs.size() == 2 &&
              parsed.manifest.extensions[7].editor.priority == 50 &&
              parsed.manifest.extensions[8].has_creation,
          "language/run_configs/editor/creation declarations parsed");
    // ToJson round-trip (registry snapshot) preserves declarations.
    const auto round = ParseManifest(SerializeJson(parsed.manifest.ToJson()));
    CHECK(round.ok &&
              ContractFingerprint(round.manifest) ==
                  ContractFingerprint(parsed.manifest),
          "interface declarations survive ToJson round-trip + fingerprint");
    // Changing a UI title is a contract change (re-approval).
    const auto retitled = ParseManifest(
        Replace(rich, "Aster：验证…", "Aster：校验…"));
    CHECK(retitled.ok &&
              ContractFingerprint(retitled.manifest) !=
                  ContractFingerprint(parsed.manifest),
          "fingerprint changes with ui declaration");
    // Schema negatives: wrong point, bad enums, duplicates.
    auto rejects2 = [](const std::string& json, const std::string& needle,
                       const char* msg) {
      const auto result = ParseManifest(json);
      CHECK(!result.ok && AnyErrorContains(result.errors, needle), msg);
    };
    rejects2(Replace(rich, "\"point\": \"domain.menu\"",
                     "\"point\": \"application\""),
             "ui 声明只能挂在界面扩展点", "ui on non-UI point rejected");
    rejects2(Replace(rich, "\"point\": \"project.language.engine\"",
                     "\"point\": \"project.language\""),
             "language 声明只能挂在", "language on wrong point rejected");
    rejects2(Replace(rich, "\"kind\": \"debug\"", "\"kind\": \"fast\""),
             "run_configs.kind", "run config kind enum enforced");
    rejects2(Replace(rich, "\"action\": \"build_terminal\"",
                     "\"action\": \"explode\""),
             "run_configs.action", "run config action enum enforced");
    rejects2(Replace(rich, "\"completion\"", "\"telepathy\""),
             "未知能力", "language capability enum enforced");
    rejects2(Replace(rich, "\"id\": \"my-terminal\"",
                     "\"id\": \"my-terminal\", \"content\": \"webview\""),
             "ui.content", "panel content form enum enforced");
    rejects2(Replace(rich, "\"id\": \"paste\"", "\"id\": \"Paste\""),
             "ui.id", "ui id must be lowercase ASCII");
    const std::string dup_ui = Replace(
        rich, "{\"point\": \"domain.home\", \"class\": \"HomeEntry\",",
        "{\"point\": \"domain.menu\", \"class\": \"OtherAction\","
        " \"ui\": {\"id\": \"verify\", \"title\": \"另一个验证\"}},"
        "{\"point\": \"domain.home\", \"class\": \"HomeEntry\",");
    rejects2(dup_ui, "ui.id 重复", "duplicate ui id on same point rejected");
    // Designer component declaration (component tier, P4 reserve).
    std::string component = Replace(ManifestJson(), "\"engine\": \"script\"",
                                    "\"engine\": \"component\"");
    component = Replace(
        component,
        "{\"point\": \"domain.menu\", \"class\": \"TestMenuAction\"}",
        "{\"point\": \"designer.component\", \"class\": \"RatingBar\","
        "\"component\": {\"name\": \"评分条\", \"title\": \"评分条\","
        "\"category\": \"输入\", \"events\": [\"星数改变\"],"
        "\"properties\": [{\"name\": \"星数\", \"type\": \"integer\","
        "\"default\": 5, \"min\": 1, \"max\": 10}]}}");
    const auto component_parsed = ParseManifest(component);
    CHECK(component_parsed.ok &&
              component_parsed.manifest.extensions[0].has_component &&
              component_parsed.manifest.extensions[0]
                      .component.properties.size() == 1,
          "designer component declaration parses (P4 reserve)");
    rejects2(Replace(component, "\"default\": 5", "\"default\": 99"),
             "default 无效", "component property default range enforced");

    // Unified registry declaration surface (2026-12-27): preview
    // shape/tokens, container/layout, number props, event params.
    const std::string component2 = Replace(
        component, "\"category\": \"输入\", \"events\": [\"星数改变\"],",
        "\"category\": \"选择\", \"preview\": {\"shape\": \"评分\", "
        "\"primary\": \"#F9A825\", \"corner\": 8}, "
        "\"events\": [{\"name\": \"星数改变\", \"params\": \"星数: 整数\"}],");
    const auto component2_parsed = ParseManifest(component2);
    CHECK(component2_parsed.ok &&
              component2_parsed.manifest.extensions[0]
                      .component.preview_shape == "评分" &&
              component2_parsed.manifest.extensions[0]
                      .component.preview_primary == "#F9A825" &&
              component2_parsed.manifest.extensions[0]
                      .component.events[0]
                      .params == "星数: 整数",
          "component preview/event-params declaration parses");
    const auto component2_round = ParseManifest(
        SerializeJson(component2_parsed.manifest.ToJson()));
    CHECK(component2_round.ok &&
              ContractFingerprint(component2_round.manifest) ==
                  ContractFingerprint(component2_parsed.manifest),
          "component declaration survives ToJson round-trip");
    rejects2(Replace(component2, "\"评分\"", "\"星形\""),
             "preview.shape", "component preview shape enum enforced");
    rejects2(Replace(component2, "#F9A825", "orange"),
             "preview.primary", "component preview token hex enforced");
    rejects2(Replace(component2, "\"category\": \"选择\",",
                     "\"category\": \"选择\", \"layout\": \"纵向\","),
             "只对 container", "component layout requires container");
    rejects2(Replace(component, ",\"component\": {", ",\"xcomponent\": {"),
             "须带 component", "designer.component requires component decl");
    // Example component plugin manifest parses as shipped.
    const auto example = ParseManifest(ReadFile(
        tiehuxer_root / "examples/plugins/star-rating/META-INF" /
        "program.json"));
    CHECK(example.ok && example.manifest.tier == Tier::Component &&
              example.manifest.extensions.size() == 1 &&
              example.manifest.extensions[0].has_component &&
              example.manifest.extensions[0].component.name ==
                  "星级评分" &&
              example.manifest.extensions[0]
                      .component.properties.size() == 4,
          "star-rating example component plugin parses");
    // Registry: enabled only, cross-plugin duplicate named+excluded.
    {
      InstalledPlugin a;
      a.manifest = example.manifest;
      a.enabled = true;
      InstalledPlugin b = a;
      b.manifest.id = "example.star-rating-copy";
      InstalledPlugin off = a;
      off.manifest.id = "example.star-rating-off";
      off.enabled = false;
      const auto comp_registry =
          BuildDesignerComponentRegistry({a, b, off});
      CHECK(comp_registry.entries.size() == 1 &&
                comp_registry.conflicts.size() == 1 &&
                Contains(comp_registry.conflicts[0], "星级评分"),
            "component registry: enabled only, duplicate named");
      const auto empty_registry = BuildDesignerComponentRegistry({off});
      CHECK(empty_registry.entries.empty(),
            "component registry: disabled plugin disappears");
    }

    auto make_installed = [](const PluginManifest& manifest, bool enabled) {
      InstalledPlugin plugin;
      plugin.manifest = manifest;
      plugin.enabled = enabled;
      return plugin;
    };

    // UI registry: builtin dogfood + enabled plugin, order/filter.
    const auto builtin = BuiltinUiContributions();
    UiContributionRegistry registry = BuildUiContributionRegistry(
        builtin, {make_installed(parsed.manifest, true)});
    CHECK(registry.conflicts.empty(), "no conflicts for rich plugin");
    UiQueryContext aster_ctx;
    aster_ctx.project_type = "aster.proj";
    const auto dots = QueryUiContributions(registry, UiPlacement::EditorDots,
                                           aster_ctx);
    CHECK(!dots.empty() && dots.back().decl.title == "Aster：验证…" &&
              dots.back().plugin_id == "example.rich" &&
              dots.front().builtin,
          "plugin dots item appends after builtin items (order 900)");
    UiQueryContext other_ctx;
    other_ctx.project_type = "tiecode.android";
    const auto dots_other = QueryUiContributions(
        registry, UiPlacement::EditorDots, other_ctx);
    bool verify_hidden = true;
    for (const auto& entry : dots_other) {
      verify_hidden = verify_hidden && entry.decl.id != "verify";
    }
    CHECK(verify_hidden, "when.project_types filters menu item out");
    const auto tabs = QueryUiContributions(registry,
                                           UiPlacement::BottomPanelTab, {});
    CHECK(tabs.size() == 4 && tabs[0].decl.title == "构建" &&
              tabs[1].decl.title == "日志" &&
              tabs[2].decl.title == "终端" &&
              tabs[3].decl.title == "我的终端",
          "bottom tabs: builtin 构建/日志/终端 + plugin tab by order");
    const auto home = QueryUiContributions(registry, UiPlacement::HomeCenter,
                                           {});
    CHECK(home.size() == 4 && home.back().decl.id == "rich-home",
          "home center entries merge builtin + plugin");
    UiQueryContext sel_ctx;
    sel_ctx.file_extension = ".t";
    CHECK(QueryUiContributions(registry, UiPlacement::EditorContext,
                               sel_ctx)
                  .size() == 4,
          "requires_selection item hidden without selection");
    sel_ctx.has_selection = true;
    const auto long_menu = QueryUiContributions(
        registry, UiPlacement::EditorContext, sel_ctx);
    CHECK(long_menu.size() == 5 && long_menu.back().decl.id == "paste",
          "requires_selection item appears with selection");
    UiQueryContext tree_ctx;
    tree_ctx.file_extension = ".png";
    tree_ctx.target_kind = "file";
    const auto tree = QueryUiContributions(
        registry, UiPlacement::FileTreeContext, tree_ctx);
    CHECK(tree.size() == 6 && tree.back().decl.id == "compress",
          "file-tree item matches extension + target kind");
    tree_ctx.target_kind = "directory";
    CHECK(QueryUiContributions(registry, UiPlacement::FileTreeContext,
                               tree_ctx)
                  .size() == 5,
          "file-tree item hidden for directory target");
    // Disabled plugin leaves every table.
    registry = BuildUiContributionRegistry(
        builtin, {make_installed(parsed.manifest, false)});
    CHECK(QueryUiContributions(registry, UiPlacement::BottomPanelTab, {})
                  .size() == 3 &&
              QueryUiContributions(registry, UiPlacement::EditorDots,
                                   aster_ctx)
                  .size() == dots.size() - 1,
          "disabled plugin contributions leave the registry");
    // Conflict: plugin claiming a builtin qualified id loses, named.
    PluginManifest collider = parsed.manifest;
    collider.id = kBuiltinPluginId;
    collider.extensions[3].ui.id = "terminal";  // builtin tab id
    registry = BuildUiContributionRegistry(
        builtin, {make_installed(collider, true)});
    CHECK(registry.conflicts.size() == 1 &&
              Contains(registry.conflicts[0], "tiehuxer.builtin/terminal"),
          "qualified-id conflict excluded and named, builtin wins");
    const auto tabs_after = QueryUiContributions(
        registry, UiPlacement::BottomPanelTab, {});
    CHECK(tabs_after.size() == 3 && tabs_after[2].builtin,
          "builtin terminal tab survives collision");

    // Run-config registry: builtin 中文系列 configs are declared
    // per project type (安卓 4 / Linux 2 / 网页 1 / 插件 2) and never leak
    // across types; plugin configs scope to their manager's type.
    std::vector<InstalledPlugin> with_builtin =
        BuiltinInstalledPlugins();
    with_builtin.push_back(make_installed(parsed.manifest, true));
    RunConfigRegistry run_registry =
        BuildRunConfigRegistry({}, with_builtin);
    const auto all_configs = QueryRunConfigs(run_registry, "");
    CHECK(all_configs.size() == 11,
          "run configs merge builtin (9) + plugin (2)");
    auto titles_of = [](const std::vector<RunConfigEntry>& entries) {
      std::string titles;
      for (const auto& e : entries) titles += e.decl.title + ";";
      return titles;
    };
    CHECK(titles_of(QueryRunConfigs(run_registry, "tiecode.android")) ==
              "调试打包运行;正式打包运行;更新到设计器;还原异常信息;",
          "android sheet = its four declared configs");
    const auto linux_configs =
        QueryRunConfigs(run_registry, "tiecode.linux");
    CHECK(titles_of(linux_configs) == "调试构建运行;构建二进制文件;" &&
              RunConfigActionOf(linux_configs[0].decl) ==
                  "build_terminal" &&
              RunConfigActionOf(linux_configs[1].decl) == "build_only",
          "linux sheet = 调试构建运行(build_terminal)/构建二进制文件");
    const auto web_configs = QueryRunConfigs(run_registry, "tiecode.web");
    CHECK(titles_of(web_configs) == "调试运行;" &&
              RunConfigActionOf(web_configs[0].decl) == "build_preview",
          "web sheet = 调试运行(build_preview) only");
    const auto aster_configs = QueryRunConfigs(run_registry, "aster.proj");
    CHECK(aster_configs.size() == 2 &&
              aster_configs[0].plugin_id == "example.rich" &&
              RunConfigActionOf(aster_configs[0].decl) ==
                  "build_terminal" &&
              RunConfigActionOf(aster_configs[1].decl) ==
                  "build_install",
          "plugin configs scoped to manager type, action declared/legacy");
    CHECK(QueryRunConfigs(run_registry, "unknown.type").empty(),
          "unknown project type sees no builtin configs");
    with_builtin = BuiltinInstalledPlugins();
    with_builtin.push_back(make_installed(parsed.manifest, false));
    run_registry = BuildRunConfigRegistry({}, with_builtin);
    CHECK(QueryRunConfigs(run_registry, "").size() == 9,
          "disabled plugin run configs leave the registry");

    // Build dispatch declaration (2026-12-19 hardcode clear):
    // project_type + run_configs declare build_target/toolchain,
    // badge declares the home-card badge; host resolves config
    // override > type declaration, never the type identifier.
    {
      const std::string dispatch_manifest = Replace(
          rich,
          "\"templates\": [{\"id\": \"app\", \"name\": \"空工程\"}]}",
          "\"templates\": [{\"id\": \"app\", \"name\": \"空工程\"}],"
          "\"build_target\": \"apk_activity\","
          "\"toolchain\": \"aster\","
          "\"badge\": \"resources/badge.png\","
          "\"create_fields\": ["
          "{\"key\": \"project_name\", \"label\": \"工程名称\"},"
          "{\"key\": \"author\", \"label\": \"作者\","
          " \"default\": \"nanib\"}]}");
      const std::string with_override = Replace(
          dispatch_manifest,
          "\"action\": \"build_terminal\", \"order\": 5}",
          "\"action\": \"build_terminal\", \"order\": 5,"
          "\"build_target\": \"apk_native\"}");
      const auto dispatch_parsed = ParseManifest(with_override);
      CHECK(dispatch_parsed.ok,
            "build_target/toolchain/badge declarations parse");
      const auto& manager_decl = dispatch_parsed.manifest.extensions[6];
      CHECK(manager_decl.project_type.build_target == "apk_activity" &&
                manager_decl.project_type.toolchain == "aster" &&
                manager_decl.project_type.badge ==
                    "resources/badge.png" &&
                manager_decl.run_configs[0].build_target ==
                    "apk_native",
            "dispatch + badge fields land on the declarations");
      const BuildDispatch overridden = ResolveBuildDispatch(
          &manager_decl.project_type, manager_decl.run_configs[0]);
      const BuildDispatch inherited = ResolveBuildDispatch(
          &manager_decl.project_type, manager_decl.run_configs[1]);
      const BuildDispatch undeclared =
          ResolveBuildDispatch(nullptr, manager_decl.run_configs[1]);
      CHECK(overridden.build_target == "apk_native" &&
                overridden.toolchain == "aster" &&
                inherited.build_target == "apk_activity" &&
                undeclared.build_target.empty() &&
                undeclared.toolchain == "aster",
            "dispatch resolves config override > type > undeclared");
      const auto dispatch_round = ParseManifest(
          SerializeJson(dispatch_parsed.manifest.ToJson()));
      CHECK(dispatch_round.ok &&
                ContractFingerprint(dispatch_round.manifest) ==
                    ContractFingerprint(dispatch_parsed.manifest),
            "dispatch/badge survive ToJson round-trip + fingerprint");
      rejects2(Replace(with_override, "\"apk_activity\"",
                       "\"game_console\""),
               "build_target", "unknown build_target rejected");
      rejects2(Replace(with_override, "\"toolchain\": \"aster\"",
                       "\"toolchain\": \"Bad Toolchain\""),
               "toolchain", "invalid toolchain id rejected");
      // library product form + plugin toolchain (drawlib export):
      // parses, dispatch resolves library/<tool>, round-trips.
      {
        const std::string library_manifest = Replace(
            dispatch_manifest,
            "\"build_target\": \"apk_activity\","
            "\"toolchain\": \"aster\"",
            "\"build_target\": \"library\","
            "\"toolchain\": \"drawlib-export\"");
        const auto library_parsed = ParseManifest(library_manifest);
        CHECK(library_parsed.ok,
              "library build_target + plugin toolchain parses");
        const auto& library_decl =
            library_parsed.manifest.extensions[6];
        const BuildDispatch library_dispatch = ResolveBuildDispatch(
            &library_decl.project_type, library_decl.run_configs[1]);
        CHECK(library_dispatch.build_target == "library" &&
                  library_dispatch.toolchain == "drawlib-export",
              "library dispatch resolves target + plugin toolchain");
        const auto library_round = ParseManifest(
            SerializeJson(library_parsed.manifest.ToJson()));
        CHECK(library_round.ok &&
                  ContractFingerprint(library_round.manifest) ==
                      ContractFingerprint(library_parsed.manifest),
              "library dispatch survives ToJson round-trip + fingerprint");
      }
      rejects2(Replace(with_override, "\"resources/badge.png\"",
                       "\"../badge.png\""),
               "badge", "badge path escape rejected");
      const auto badge_errors = ValidateManifestAgainstFiles(
          dispatch_parsed.manifest,
          {"META-INF/program.json", "main.t"});
      CHECK(AnyErrorContains(badge_errors, "徽标"),
            "declared badge file must exist in package");
      CHECK(IsKnownBuildTarget("linux_elf") &&
                IsKnownBuildTarget("webpage") &&
                IsKnownBuildTarget("library") &&
                !IsKnownBuildTarget("") &&
                !IsKnownBuildTarget("tiecode.linux"),
            "build target vocabulary is declaration ids, not type ids");
      // Builtin configs declare their targets (dogfood).
      bool builtin_targets_ok = true;
      const RunConfigRegistry builtin_only =
          BuildRunConfigRegistry({}, BuiltinInstalledPlugins());
      CHECK(builtin_only.entries.size() == 9,
            "builtin manager declares 9 run configs in its manifest");
      for (const auto& entry : builtin_only.entries) {
        const std::string action = RunConfigActionOf(entry.decl);
        if (action == "designer" || action == "custom") {
          builtin_targets_ok =
              builtin_targets_ok && entry.decl.build_target.empty();
        } else {
          builtin_targets_ok =
              builtin_targets_ok &&
              IsKnownBuildTarget(entry.decl.build_target) &&
              entry.decl.toolchain == "aster";
        }
      }
      CHECK(builtin_targets_ok,
            "builtin run configs declare build_target/toolchain");
      ProjectTypeRegistry type_registry;
      ProjectTypeRegistryEntry type_entry;
      type_entry.type = manager_decl.project_type;
      type_entry.source = "example.rich";
      type_registry.entries.push_back(type_entry);
      CHECK(FindProjectTypeEntry(type_registry, "aster.proj") !=
                    nullptr &&
                FindProjectTypeEntry(type_registry, "nope.type") ==
                    nullptr,
            "project type registry lookup by identifier");
    }

    // Completion registry: builtin static source + plugin static
    // symbols merge, dedupe, language filter, caps.
    CompletionRegistry completion;
    completion.RegisterSource(MakeStaticCompletionSource(
        kBuiltinPluginId, {"tiecode"},
        {{"输出", "宿主关键字", "输出", "keyword", "", -10},
         {"变量", "宿主关键字", "变量", "keyword", "", -10}}));
    completion.RegisterSource(MakeStaticCompletionSource(
        parsed.manifest.id, parsed.manifest.extensions[5].language));
    CompletionQuery query;
    query.prefix = "输出";
    query.language_id = "aster";
    const CompletionResult merged = completion.QueryAll(query);
    CHECK(merged.items.size() == 2 &&
              merged.items[0].source_plugin_id == "example.rich",
          "plugin symbols serve their language, builtin tiecode skipped");
    query.language_id = "";
    const CompletionResult both = completion.QueryAll(query);
    CHECK(both.items.size() == 3 && both.items[0].label == "输出" &&
              both.items[0].source_plugin_id == kBuiltinPluginId,
          "merged completion dedupes by label+insert, builtin first");
    query.prefix = "不存在";
    CHECK(completion.QueryAll(query).items.empty(),
          "prefix with no matches yields empty, not error");
    CHECK(FindCommand("plugin.ui_contributions") != nullptr &&
              FindCommand("plugin.run_configs") != nullptr &&
              ValidateCommandCall("plugin.ui_contributions",
                                  R"({"placement":"editor.dots"})")
                  .empty(),
          "command directory covers contribution registries");
  }


  // P3-A builtin manager pluginization (THP-13): the 中文系列
  // manager is a real package in the same registry; uninstall /
  // disable refused; deleted files auto-restore; four project
  // types + create fields come from its manifest declarations.
  {
    const fs::path builtin_root = root / "builtin-plugins";
    PluginManager manager(builtin_root.string());
    std::string ensure_error;
    CHECK(EnsureBuiltinPluginFiles(manager.root(), &ensure_error),
          "builtin files materialize on first ensure");
    CHECK(!EnsureBuiltinPluginFiles(manager.root(), &ensure_error),
          "second ensure is a no-op (files intact)");
    const auto installed = manager.ListInstalled();
    CHECK(installed.size() == 1 && installed[0].builtin &&
              installed[0].enabled &&
              installed[0].manifest.id == kCnManagerPluginId &&
              installed[0].manifest.name == "结绳中文系列项目管理器",
          "builtin manager listed first, enabled, builtin");
    CHECK(manager.VerifyActivation(kCnManagerPluginId, &error),
          "builtin activation verifies against materialized files");
    CHECK(!manager.UninstallPackage(kCnManagerPluginId, true, &error) &&
              Contains(error, "内置"),
          "builtin uninstall refused by name");
    CHECK(!manager.SetEnabled(kCnManagerPluginId, false, &error) &&
              Contains(error, "内置"),
          "builtin disable refused by name");
    // Delete + corrupt the materialized package: next ensure
    // restores byte-for-byte and activation passes again.
    const fs::path pkg =
        fs::path(BuiltinPackageDir(manager.root(), kCnManagerPluginId));
    fs::remove_all(pkg);
    CHECK(EnsureBuiltinPluginFiles(manager.root(), &ensure_error) &&
              fs::exists(pkg / "META-INF" / "program.json") &&
              fs::exists(pkg / "main.t"),
          "deleted builtin package auto-restores");
    WriteFile(pkg / "main.t", "tampered");
    CHECK(EnsureBuiltinPluginFiles(manager.root(), &ensure_error) &&
              manager.VerifyActivation(kCnManagerPluginId, &error),
          "modified builtin file restored, digest matches again");
    // Four types from declarations, in manifest order.
    const ProjectTypeRegistry types =
        manager.BuildProjectTypeRegistry({});
    CHECK(types.entries.size() == 4 && types.entries[0].builtin &&
              types.entries[0].type.identifier == "tiecode.android" &&
              types.entries[1].type.identifier == "tiecode.web" &&
              types.entries[2].type.identifier == "tiecode.linux" &&
              types.entries[3].type.identifier == "tiehuxer.plugin" &&
              types.entries[3].type.name == "结绳插件工程",
          "four builtin types from manifest, android first, plugin last");
    CHECK(types.entries[0].type.create_fields.size() == 4 &&
              types.entries[0].type.create_fields[3].key ==
                  "package_name" &&
              types.entries[1].type.create_fields.size() == 2 &&
              types.entries[1].type.create_fields[0].key ==
                  "project_name" &&
              types.entries[1].type.create_fields[1].key == "web_name" &&
              types.entries[2].type.create_fields.size() == 1 &&
              types.entries[2].type.create_fields[0].key ==
                  "project_name" &&
              types.entries[0].type.build_target == "apk_activity" &&
              types.entries[1].type.build_target == "webpage" &&
              types.entries[2].type.build_target == "linux_elf" &&
              types.entries[3].type.build_target == "plugin_rmx" &&
              types.entries[3].type.toolchain == "aster" &&
              types.entries[3].type.templates.size() == 2 &&
              types.entries[3].type.templates[0].id == "tieapp_plugin" &&
              types.entries[3].type.templates[1].id ==
                  "tieapp_plugin_native" &&
              types.entries[3].type.templates[0].category == "script" &&
              types.entries[3].type.templates[0].category_name ==
                  "脚本插件" &&
              types.entries[3].type.templates[0].name == "脚本插件模板" &&
              types.entries[3].type.templates[1].category == "native" &&
              types.entries[3].type.templates[1].category_name ==
                  "原生插件" &&
              types.entries[3].type.create_fields.size() == 5 &&
              types.entries[3].type.create_fields[0].key == "template" &&
              types.entries[3].type.create_fields[0].kind == "template" &&
              types.entries[3].type.create_fields[1].key ==
                  "project_name" &&
              types.entries[3].type.create_fields[1].default_value ==
                  "我的插件" &&
              types.entries[3].type.create_fields[2].key ==
                  "plugin_id" &&
              types.entries[3].type.create_fields[2].default_value ==
                  "example.my-plugin" &&
              types.entries[3].type.create_fields[3].key ==
                  "plugin_name" &&
              types.entries[3].type.create_fields[3].default_value ==
                  "我的插件" &&
              types.entries[3].type.create_fields[4].key == "author" &&
              types.entries[3].type.create_fields[4].default_value ==
                  "作者",
          "create fields + build targets declared per type");
    const RunConfigRegistry runs =
        BuildRunConfigRegistry({}, manager.ListInstalled());
    CHECK(runs.entries.size() == 9 && runs.entries[0].builtin &&
              runs.entries[0].QualifiedId() ==
                  std::string(kCnManagerPluginId) + "/debug",
          "run configs qualified under builtin manager id");
    // Script tier execution is available now (P3-B).
    bool script_available = false;
    for (const auto& tier : Capabilities().tiers)
      if (tier.tier == Tier::Script) script_available =
          tier.execution_available;
    CHECK(script_available, "capabilities: script execution available");
  }

  // Plugin project type (2026-12-19): builtin fourth type,
  // tieapp_plugin creation, plugin_pack .rmx, plugin_dev install
  // + hot-reload sync, sdkVersion iteration with the host.
  {
    // sdkVersion parse / serialize / fingerprint.
    const auto with_sdk = ParseManifest(Replace(
        ManifestJson(), "\"minSupport\": 3,",
        "\"minSupport\": 3, \"sdkVersion\": 1,"));
    CHECK(with_sdk.ok && with_sdk.manifest.sdk_version == 1 &&
              kPluginSdkVersion == 8,
          "sdkVersion parses, host SDK is 8 (unified .rmx, older "
          "plugins compatible)");
    const auto sdk_round = ParseManifest(
        SerializeJson(with_sdk.manifest.ToJson()));
    CHECK(sdk_round.ok && sdk_round.manifest.sdk_version == 1 &&
              ContractFingerprint(sdk_round.manifest) ==
                  ContractFingerprint(with_sdk.manifest),
          "sdkVersion survives ToJson round-trip + fingerprint");
    const auto without_sdk = ParseManifest(ManifestJson());
    CHECK(without_sdk.ok && without_sdk.manifest.sdk_version == 0 &&
              ContractFingerprint(without_sdk.manifest) !=
                  ContractFingerprint(with_sdk.manifest),
          "absent sdkVersion = 0 and fingerprints differently");
    const auto bad_sdk = ParseManifest(Replace(
        ManifestJson(), "\"minSupport\": 3,",
        "\"minSupport\": 3, \"sdkVersion\": 0,"));
    CHECK(!bad_sdk.ok && AnyErrorContains(bad_sdk.errors, "sdkVersion"),
          "sdkVersion 0 rejected by name");
    CHECK(IsKnownBuildTarget("plugin_rmx"),
          "plugin_rmx is a known build target");
    // Plugin run configs scope to tiehuxer.plugin only.
    const RunConfigRegistry plugin_runs =
        BuildRunConfigRegistry({}, BuiltinInstalledPlugins());
    const auto plugin_configs =
        QueryRunConfigs(plugin_runs, "tiehuxer.plugin");
    CHECK(plugin_configs.size() == 2 &&
              plugin_configs[0].decl.id == "plugin-debug" &&
              plugin_configs[0].decl.title == "调试运行" &&
              RunConfigActionOf(plugin_configs[0].decl) ==
                  "plugin_dev" &&
              plugin_configs[1].decl.id == "plugin-pack" &&
              plugin_configs[1].decl.title == "打包插件" &&
              RunConfigActionOf(plugin_configs[1].decl) ==
                  "plugin_pack" &&
              plugin_configs[0].decl.build_target == "plugin_rmx" &&
              plugin_configs[1].decl.build_target == "plugin_rmx",
          "plugin sheet = 调试运行(plugin_dev)/打包插件(plugin_pack)");

    // Create a plugin project through the declared path.
    tiehuxer::core::ProjectStore store(
        (root / "plugin-store").string());
    tiehuxer::core::ProjectInfo created;
    std::string create_error;
    CHECK(store.CreateProjectDeclared(
              "我的插件工程", "tiehuxer.plugin", "tieapp_plugin",
              {{"project_name", "我的插件工程"},
               {"plugin_id", "example.my-plugin"},
               {"plugin_name", "我的插件"},
               {"author", "作者"}},
              &created, &create_error),
          "plugin project creates via declared fields");
    const fs::path project = created.path;
    CHECK(tiehuxer::core::TemplateEntryFile("tieapp_plugin") ==
                  "源代码/初始代码.t" &&
              fs::exists(project / "源代码" / "初始代码.t") &&
              !fs::exists(project / "main.t") &&
              fs::is_directory(project / "绳包") &&
              fs::exists(project / "META-INF" / "program.json") &&
              fs::exists(project / "README.md"),
          "plugin project mirrors other types: 源代码/初始代码.t + 绳包/");
    const std::string created_manifest =
        ReadFile(project / "META-INF" / "program.json");
    const auto created_parsed = ParseManifest(created_manifest);
    CHECK(created_parsed.ok &&
              created_parsed.manifest.id == "example.my-plugin" &&
              created_parsed.manifest.name == "我的插件" &&
              created_parsed.manifest.engine == "script" &&
              created_parsed.manifest.min_support == 3 &&
              created_parsed.manifest.sdk_version ==
                  kPluginSdkVersion &&
              created_parsed.manifest.main == "源代码/初始代码.t" &&
              created_parsed.manifest.vendor_name == "作者" &&
              created_parsed.manifest.extensions.size() == 1 &&
              created_parsed.manifest.extensions[0].point ==
                  "domain.menu" &&
              created_parsed.manifest.extensions[0].class_name ==
                  "我的插件" &&
              created_parsed.manifest.services ==
                  std::vector<std::string>{
                      "tiehuxer.host.diagnostics"},
          "created manifest: id/name/engine/sdk/menu/services");
    const std::string entry_source = ReadFile(project / "源代码" / "初始代码.t");
    CHECK(Contains(entry_source, "类 我的插件") &&
              Contains(entry_source, "方法 菜单动作()") &&
              Contains(entry_source, "诊断.上报信息"),
          "entry class matches manifest, menu action notifies");
    const std::string meta = ReadFile(project / "project.meta");
    CHECK(Contains(meta, "project_type=tiehuxer.plugin") &&
              Contains(meta, "plugin_id=example.my-plugin") &&
              Contains(meta, "plugin_name=我的插件") &&
              Contains(meta, "author=作者") &&
              Contains(meta, "sdk_version=" +
                                 std::to_string(kPluginSdkVersion)),
          "project.meta records fields + sdk_version");
    CHECK(Contains(ReadFile(project / "README.md"), "SDK 随宿主迭代"),
          "README explains SDK iteration");
    // Invalid plugin id refused at create time.
    tiehuxer::core::ProjectInfo rejected;
    CHECK(!store.CreateProjectDeclared(
               "坏插件", "tiehuxer.plugin", "tieapp_plugin",
               {{"plugin_id", "Bad Id"}}, &rejected, &create_error) &&
              Contains(create_error, "插件标识"),
          "invalid plugin_id refused at create");

    // Pack: excluded trees never enter the .rmx.
    WriteFile(project / "build" / "junk.txt", "junk");
    WriteFile(project / ".git" / "config", "git");
    WriteFile(project / "绳包" / "某库" / "lib.json", "{}");
    const PluginProjectResult packed =
        PackPluginProject(project.string());
    CHECK(packed.ok && packed.plugin_id == "example.my-plugin" &&
              packed.rmx_path ==
                  (project / "build" / "outputs" /
                   "generateTiePlugins" / "undefined" /
                   (project.filename().string() + ".rmx"))
                      .string() &&
              fs::exists(project / "build" / "example.my-plugin.rmx") &&
              fs::exists(packed.rmx_path) &&
              !packed.payload_digest.empty() && !packed.sdk_upgraded,
          "pack produces generateTiePlugins/<项目名>.rmx + legacy copy");
    bool excluded_absent = true;
    for (const std::string& file : packed.files) {
      excluded_absent = excluded_absent &&
                        file.rfind("build/", 0) != 0 &&
                        file.rfind(".git/", 0) != 0 &&
                        file.rfind("绳包/", 0) != 0 &&
                        file != "project.meta" &&
                        file != "project.json" &&
                        file.rfind(".cache/", 0) != 0;
    }
    CHECK(excluded_absent &&
              Contains(ReadFile(packed.rmx_path), "源代码/初始代码.t"),
          "pack excludes build/.git/.cache/绳包/project.meta/project.json");
    PluginManager inspector((root / "plugin-inspect").string());
    const InspectResult packed_inspect =
        inspector.InspectPackage(packed.rmx_path);
    CHECK(packed_inspect.ok &&
              packed_inspect.payload_digest ==
                  packed.payload_digest &&
              packed_inspect.manifest.sdk_version ==
                  kPluginSdkVersion,
          "packed .rmx passes InspectPackage, digest matches");

    // Dev install: pack + approve services + install + enable +
    // dev source sync + dev-mode on.
    WriteFile(project / "源代码" / "初始代码.t",
              entry_source + "// dev edit\n");
    const fs::path dev_root = root / "dev-plugins";
    const PluginProjectResult dev = InstallPluginProjectDev(
        project.string(), dev_root.string());
    CHECK(dev.ok && dev.installed && dev.enabled &&
              dev.dev_source_path ==
                  (dev_root / "plugins" / "dev" / "example.my-plugin" /
                   "main.t")
                      .string(),
          "dev install packs, installs and enables");
    PluginManager dev_manager(dev_root.string());
    InstalledPlugin dev_installed;
    CHECK(dev_manager.FindInstalled("example.my-plugin",
                                    &dev_installed) &&
              dev_installed.enabled &&
              dev_installed.granted_services ==
                  std::vector<std::string>{
                      "tiehuxer.host.diagnostics"},
          "dev plugin enabled with manifest services granted");
    CHECK(ReadFile(dev.dev_source_path) ==
                  ReadFile(project / "源代码" / "初始代码.t") &&
              Contains(ReadFile(dev_root / "plugins" / "dev-mode"), "1"),
          "dev source synced, dev-mode on (hot reload)");
    const UiContributionRegistry dev_ui = BuildUiContributionRegistry(
        BuiltinUiContributions(), dev_manager.ListInstalled());
    bool menu_present = false;
    for (const auto& entry : QueryUiContributions(
             dev_ui, UiPlacement::EditorDots, {})) {
      menu_present = menu_present || entry.decl.id == "my-action";
    }
    CHECK(menu_present, "dev plugin menu action registered");

    // Old project (no sdkVersion): pack upgrades + reports.
    tiehuxer::core::ProjectInfo old_created;
    CHECK(store.CreateProjectDeclared(
              "旧插件工程", "tiehuxer.plugin", "tieapp_plugin",
              {{"plugin_id", "example.old-plugin"},
               {"plugin_name", "旧插件"},
               {"author", "作者"}},
              &old_created, &create_error),
          "old-sdk fixture project creates");
    const fs::path old_project = old_created.path;
    WriteFile(old_project / "META-INF" / "program.json",
              Replace(ReadFile(old_project / "META-INF" /
                               "program.json"),
                      "  \"sdkVersion\": " +
                          std::to_string(kPluginSdkVersion) + ",\n",
                      ""));
    WriteFile(old_project / "project.meta",
              Replace(ReadFile(old_project / "project.meta"),
                      "sdk_version=" +
                          std::to_string(kPluginSdkVersion),
                      "sdk_version=0"));
    const PluginProjectResult old_packed =
        PackPluginProject(old_project.string());
    CHECK(old_packed.ok && old_packed.sdk_upgraded &&
              old_packed.sdk_version_from == 0 &&
              old_packed.sdk_version_to == kPluginSdkVersion &&
              !old_packed.notes.empty() &&
              Contains(old_packed.notes[0], "SDK"),
          "old sdkVersion pack upgrades with a prompt note");
    CHECK(Contains(ReadFile(old_project / "META-INF" /
                            "program.json"),
                   "\"sdkVersion\": " +
                       std::to_string(kPluginSdkVersion)) &&
              Contains(ReadFile(old_project / "project.meta"),
                       "sdk_version=" +
                           std::to_string(kPluginSdkVersion)),
          "upgrade written to manifest + project.meta");
    // Newer-than-host SDK fails closed by name.
    WriteFile(old_project / "META-INF" / "program.json",
              Replace(ReadFile(old_project / "META-INF" /
                               "program.json"),
                      "\"sdkVersion\": " +
                          std::to_string(kPluginSdkVersion),
                      "\"sdkVersion\": 99"));
    const PluginProjectResult newer =
        PackPluginProject(old_project.string());
    CHECK(!newer.ok && Contains(newer.error, "sdkVersion=99"),
          "newer sdkVersion pack refused by name");
    // Builtin id refused for pack and dev install.
    WriteFile(old_project / "META-INF" / "program.json",
              Replace(Replace(ReadFile(old_project / "META-INF" /
                                       "program.json"),
                              "\"sdkVersion\": 99",
                              "\"sdkVersion\": " +
                                  std::to_string(kPluginSdkVersion)),
                      "example.old-plugin",
                      "tiehuxer.builtin.evil"));
    const PluginProjectResult builtin_pack =
        PackPluginProject(old_project.string());
    const PluginProjectResult builtin_dev = InstallPluginProjectDev(
        old_project.string(), (root / "dev-plugins-2").string());
    CHECK(!builtin_pack.ok && Contains(builtin_pack.error, "内置") &&
              !builtin_dev.ok && Contains(builtin_dev.error, "内置"),
          "builtin plugin id refused for pack and dev install");

    // Old-layout migration: root main.t + manifest main="main.t"
    // moves to 源代码/初始代码.t on pack, manifest synced, .rmx entry
    // path follows; second pack is a no-op.
    tiehuxer::core::ProjectInfo legacy_created;
    CHECK(store.CreateProjectDeclared(
              "旧布局插件", "tiehuxer.plugin", "tieapp_plugin",
              {{"plugin_id", "example.legacy-plugin"},
               {"plugin_name", "旧布局插件"},
               {"author", "作者"}},
              &legacy_created, &create_error),
          "legacy-layout fixture project creates");
    const fs::path legacy = legacy_created.path;
    fs::rename(legacy / "源代码" / "初始代码.t", legacy / "main.t");
    WriteFile(legacy / "META-INF" / "program.json",
              Replace(ReadFile(legacy / "META-INF" / "program.json"),
                      "\"main\": \"源代码/初始代码.t\"",
                      "\"main\": \"main.t\""));
    const PluginProjectResult legacy_packed =
        PackPluginProject(legacy.string());
    CHECK(legacy_packed.ok &&
              fs::exists(legacy / "源代码" / "初始代码.t") &&
              !fs::exists(legacy / "main.t") &&
              Contains(ReadFile(legacy / "META-INF" /
                                "program.json"),
                       "\"main\": \"源代码/初始代码.t\"") &&
              !legacy_packed.notes.empty() &&
              Contains(legacy_packed.notes[0], "源代码/初始代码.t"),
          "old root main.t migrates to 源代码/ on pack");
    bool legacy_entry_packed = false;
    for (const std::string& file : legacy_packed.files) {
      legacy_entry_packed =
          legacy_entry_packed || file == "源代码/初始代码.t";
    }
    CHECK(legacy_entry_packed &&
              std::find(legacy_packed.files.begin(),
                        legacy_packed.files.end(),
                        "main.t") == legacy_packed.files.end(),
          "migrated .rmx carries 源代码/初始代码.t, not root main.t");
    // Both copies present: named refusal, nothing overwritten.
    WriteFile(legacy / "main.t", "// stray root copy\n");
    std::vector<std::string> migrate_notes;
    std::string migrate_error;
    CHECK(!MigratePluginProjectLayout(legacy.string(),
                                      &migrate_notes,
                                      &migrate_error) &&
              Contains(migrate_error, "多份入口") &&
              Contains(ReadFile(legacy / "main.t"), "stray"),
          "root+源代码 both present refused by name");
    fs::remove(legacy / "main.t");
    CHECK(MigratePluginProjectLayout(legacy.string(),
                                     &migrate_notes,
                                     &migrate_error) &&
              migrate_notes.empty(),
          "already-migrated layout is a no-op");
  }

  {  // Structure alignment: Programs/<id> form, enabled in
     // program.json, legacy plugins/ copy-migration idempotent,
     // unknown manifest fields ignored+recorded.
    const auto unknown = ParseManifest(Replace(
        ManifestJson(), "\"engine\": \"script\"",
        "\"engine\": \"script\", \"bogus\": 1, "
        "\"file\": \"x.rmx\", \"enabled\":false"));
    CHECK(unknown.ok && unknown.manifest.file == "x.rmx" &&
              unknown.manifest.has_enabled &&
              !unknown.manifest.enabled &&
              unknown.warnings.size() == 1 &&
              Contains(unknown.warnings[0], "bogus"),
          "unknown field ignored+recorded, file/enabled recognized");
    const auto scoped = ParseManifest(Replace(
        ManifestJson(), "\"point\": \"domain.menu\"",
        "\"point\": \"domain.menu\", \"scope\": {\"unit\": \"project\", "
        "\"identifiers\": \"aster.proj\", \"future\": 1}"));
    CHECK(scoped.ok && scoped.warnings.size() == 1,
          "scope recognized, nested unknown ignored+recorded");

    const fs::path storage = root / "programs-storage";
    PluginManager pm(storage.string());
    const InspectResult inspect = pm.InspectPackage(pkg_dir.string());
    Approval approval;
    CHECK(pm.Approve(inspect, inspect.manifest.services, "", &approval,
                     &error) &&
              pm.InstallPackage(inspect, approval, &error),
          "install for Programs form checks");
    const fs::path program_dir =
        storage / "Programs" / "example.test-menu";
    const std::string program_json =
        ReadFile(program_dir / "program.json");
    CHECK(Contains(program_json, "\"file\":") &&
              Contains(program_json, ".rmx\"") &&
              Contains(program_json, "\"enabled\":false"),
          "Programs program.json carries file + enabled:false");
    bool bundle_present = false;
    for (const auto& entry : fs::directory_iterator(program_dir)) {
      bundle_present = bundle_present ||
                       entry.path().extension() == ".rmx";
    }
    CHECK(bundle_present &&
              fs::is_regular_file(program_dir / "package" / "main.t") &&
              fs::is_regular_file(storage / "plugins" / "registry.json"),
          "Programs bundle + package snapshot + host registry");
    CHECK(pm.SetEnabled("example.test-menu", true, &error) &&
              !Contains(ReadFile(program_dir / "program.json"),
                        "\"enabled\""),
          "enable removes enabled field (absent = enabled)");
    InstalledPlugin listed;
    CHECK(pm.FindInstalled("example.test-menu", &listed) &&
              listed.enabled && !listed.file.empty() &&
              listed.package_dir ==
                  (program_dir / "package").string(),
          "list merges program.json file/enabled/package_dir");
    CHECK(pm.SetEnabled("example.test-menu", false, &error) &&
              Contains(ReadFile(program_dir / "program.json"),
                       "\"enabled\":false"),
          "disable writes enabled:false into program.json");
    // Bundle tamper refuses activation even with snapshot intact.
    CHECK(pm.SetEnabled("example.test-menu", true, &error),
          "re-enable before bundle tamper");
    WriteFile(program_dir / listed.file, "tampered");
    CHECK(!pm.VerifyActivation("example.test-menu", &error) &&
              Contains(error, "DigestMismatch"),
          "tampered Programs bundle refuses activation");
    CHECK(pm.UninstallPackage("example.test-menu", true, &error) &&
              !fs::exists(program_dir),
          "uninstall removes Programs dir");

    // Legacy layout: plugins/packages + registry only, as the
    // pre-alignment host wrote it. Migration copies, retains
    // the old tree, and is idempotent.
    const fs::path legacy_storage = root / "legacy-storage";
    PluginManager legacy_pm(legacy_storage.string());
    const InspectResult legacy_inspect =
        legacy_pm.InspectPackage(pkg_dir.string());
    Approval legacy_approval;
    CHECK(legacy_pm.Approve(legacy_inspect,
                            legacy_inspect.manifest.services, "",
                            &legacy_approval, &error) &&
              legacy_pm.InstallPackage(legacy_inspect, legacy_approval,
                                       &error) &&
              legacy_pm.SetEnabled("example.test-menu", true, &error),
          "legacy fixture install+enable");
    // Roll back to the legacy-only form.
    fs::create_directories(legacy_storage / "plugins" / "packages");
    fs::copy(legacy_storage / "Programs" / "example.test-menu" /
                 "package",
             legacy_storage / "plugins" / "packages" /
                 "example.test-menu",
             fs::copy_options::recursive);
    fs::remove_all(legacy_storage / "Programs");
    CHECK(legacy_pm.MigrateLegacyPlugins() == 1 &&
              fs::is_regular_file(legacy_storage / "Programs" /
                                  "example.test-menu" /
                                  "program.json") &&
              fs::is_directory(legacy_storage / "plugins" / "packages" /
                               "example.test-menu"),
          "legacy plugins copy-migrated, old tree retained");
    CHECK(legacy_pm.MigrateLegacyPlugins() == 0,
          "legacy plugin migration idempotent");
    InstalledPlugin migrated;
    CHECK(legacy_pm.FindInstalled("example.test-menu", &migrated) &&
              migrated.enabled &&
              legacy_pm.VerifyActivation("example.test-menu", &error),
          "migrated plugin enabled + activation verifies");
  }


  // ---- 执行闭环三件套 (2026-12-21, audit #4/#6/#10/#11/#16):
  // editor long-press + file-tree menu query/when/effects,
  // template files随包拷贝, dynamic completion merge/abstain.
  {
    const fs::path example =
        tiehuxer_root / "examples" / "plugins" / "example.my-plugin";
    const auto parsed =
        ParseManifest(ReadFile(example / "META-INF" / "program.json"));
    CHECK(parsed.ok, "example.my-plugin manifest parses (SDK v3)");
    std::vector<std::string> package_files;
    for (const auto& entry :
         fs::recursive_directory_iterator(example)) {
      if (entry.is_regular_file()) {
        package_files.push_back(
            fs::relative(entry.path(), example).string());
      }
    }
    CHECK(ValidateManifestAgainstFiles(parsed.manifest, package_files)
              .empty(),
          "example template files exist in package");
    const ProjectTemplateDecl* example_templ = nullptr;
    bool example_dynamic = false;
    for (const ExtensionDecl& decl : parsed.manifest.extensions) {
      if (decl.has_project_type &&
          !decl.project_type.templates.empty()) {
        example_templ = &decl.project_type.templates[0];
      }
      if (decl.has_language) example_dynamic = decl.language.dynamic;
    }
    CHECK(example_templ && example_templ->files.size() == 2 &&
              example_dynamic,
          "example declares template files + dynamic completion");
    // Round-trip + fingerprint keep the new declarations.
    const auto round =
        ParseManifest(SerializeJson(parsed.manifest.ToJson()));
    CHECK(round.ok &&
              ContractFingerprint(round.manifest) ==
                  ContractFingerprint(parsed.manifest),
          "template files/dynamic survive ToJson + fingerprint");

    // Menu registry query + when filtering.
    InstalledPlugin example_installed;
    example_installed.manifest = parsed.manifest;
    example_installed.enabled = true;
    example_installed.package_dir = example.string();
    const UiContributionRegistry ui = BuildUiContributionRegistry(
        BuiltinUiContributions(), {example_installed});
    auto has_id = [](const std::vector<UiContribution>& items,
                     const std::string& id) {
      for (const UiContribution& item : items) {
        if (item.QualifiedId() == id) return true;
      }
      return false;
    };
    UiQueryContext editor_ctx;
    editor_ctx.file_extension = ".t";
    editor_ctx.has_selection = true;
    CHECK(has_id(QueryUiContributions(ui, UiPlacement::EditorContext,
                                      editor_ctx),
                 "example.my-plugin/quote-selection"),
          "editor context menu: plugin item shows (.t + selection)");
    editor_ctx.has_selection = false;
    CHECK(!has_id(QueryUiContributions(ui, UiPlacement::EditorContext,
                                       editor_ctx),
                  "example.my-plugin/quote-selection"),
          "editor context menu: requires_selection hides item");
    editor_ctx.has_selection = true;
    editor_ctx.file_extension = ".md";
    CHECK(!has_id(QueryUiContributions(ui, UiPlacement::EditorContext,
                                       editor_ctx),
                  "example.my-plugin/quote-selection"),
          "editor context menu: file_extensions hides item");
    UiQueryContext tree_ctx;
    tree_ctx.target_kind = "file";
    CHECK(has_id(QueryUiContributions(ui, UiPlacement::FileTreeContext,
                                      tree_ctx),
                 "example.my-plugin/delete-target"),
          "file tree menu: plugin item shows for file target");
    tree_ctx.target_kind = "directory";
    CHECK(!has_id(QueryUiContributions(ui, UiPlacement::FileTreeContext,
                                       tree_ctx),
                  "example.my-plugin/delete-target"),
          "file tree menu: when.target hides item for directory");
    {
      UiQueryContext any_ctx;
      any_ctx.file_extension = ".t";
      any_ctx.has_selection = true;
      CHECK(has_id(QueryUiContributions(ui, UiPlacement::EditorContext,
                                        any_ctx),
                   "tiehuxer.builtin/goto-definition"),
            "builtin editor context items not regressed");
    }

    // Effects: replace version check + delete planning.
    MenuActionContext action;
    action.selected_text = "词";
    action.document_version = DocumentVersionToken("类 甲 词", "词");
    CHECK(ValidateReplaceSelection(action, "类 甲 词", "词").empty(),
          "replace effect: fresh snapshot lands");
    CHECK(!ValidateReplaceSelection(action, "类 甲 词改", "词").empty(),
          "replace effect: stale document refused by name");
    CHECK(!ValidateReplaceSelection(action, "类 甲 词", "甲").empty(),
          "replace effect: moved selection refused");
    const fs::path proj = root / "exec-project";
    WriteFile(proj / "源代码" / "初始代码.t", "类 甲\n");
    WriteFile(proj / "绳包" / "库" / "源代码" / "接口.t", "类 乙\n");
    std::string abs_target;
    CHECK(PlanDeleteEffect(proj.string(), "源代码/初始代码.t",
                           &abs_target)
                  .empty() &&
              abs_target ==
                  (proj / "源代码" / "初始代码.t").string(),
          "delete effect: in-project target planned for host confirm");
    CHECK(!PlanDeleteEffect(proj.string(), "../outside.t", &abs_target)
               .empty(),
          "delete effect: traversal refused");
    CHECK(!PlanDeleteEffect(proj.string(), "绳包/库/源代码/接口.t",
                            &abs_target)
               .empty(),
          "delete effect: rope path refused");
    CHECK(!PlanDeleteEffect(proj.string(), "不存在.t", &abs_target)
               .empty(),
          "delete effect: missing target refused");
    CHECK(IsSafeWorkspaceRelPath("源代码/初始代码.t") &&
              !IsSafeWorkspaceRelPath(".git/config") &&
              !IsSafeWorkspaceRelPath("/etc/passwd"),
          "workspace rel path guard");

    // Template copy: substitution, unknown placeholder, binary.
    const fs::path created = root / "exec-created";
    fs::create_directories(created / "源代码");
    const TemplateCopyResult copy = CopyTemplateFiles(
        example.string(), example_templ->files, created.string(),
        {{"project_name", "示例工程一"},
         {"app_name", "我的应用"},
         {"template_id", "empty"},
         {"project_type", "example.demo-project"}});
    CHECK(copy.ok && copy.written.size() == 2,
          "template copy writes declared files");
    const std::string entry_text =
        ReadFile(created / "源代码" / "初始代码.t");
    CHECK(Contains(entry_text, "我的应用") &&
              Contains(entry_text, "示例工程一") &&
              !Contains(entry_text, "{{app_name}}"),
          "template copy substitutes create-field placeholders");
    CHECK(Contains(ReadFile(created / "README.md"), "{{key}}"),
          "template copy leaves unknown placeholders verbatim");
    // Traversal / reserved / outside-resources refusals write none.
    const fs::path created2 = root / "exec-created2";
    fs::create_directories(created2);
    CHECK(!CopyTemplateFiles(example.string(),
                             {{"resources/templates/empty/README.md",
                               "../evil.md", true}},
                             created2.string(), {})
               .ok &&
              !fs::exists(root / "evil.md"),
          "template copy: target traversal refused, nothing written");
    CHECK(!CopyTemplateFiles(example.string(),
                             {{"resources/templates/empty/README.md",
                               "project.meta", true}},
                             created2.string(), {})
               .ok,
          "template copy: reserved target refused");
    CHECK(!CopyTemplateFiles(example.string(),
                             {{"main.t", "x.t", true}},
                             created2.string(), {})
               .ok,
          "template copy: source outside resources/ refused");
    CHECK(!CopyTemplateFiles(example.string(),
                             {{"resources/missing.t", "x.t", true}},
                             created2.string(), {})
               .ok,
          "template copy: missing source refused by name");
    {
      const fs::path pkg = root / "exec-pkg";
      std::string binary = "BIN";
      binary.push_back('\0');
      binary += "{{app_name}}";
      WriteFile(pkg / "resources" / "blob.bin", binary);
      const TemplateCopyResult bin_copy = CopyTemplateFiles(
          pkg.string(), {{"resources/blob.bin", "blob.bin", true}},
          created2.string(), {{"app_name", "X"}});
      CHECK(bin_copy.ok &&
                ReadFile(created2 / "blob.bin") == binary,
            "template copy: binary content verbatim (no substitution)");
    }
    {
      // Legacy-native conversion staging mirrors the original
      // package root under resources/legacy-files/; the recorded
      // package_dir must point at that mirror or template copy
      // misses every declared file and project creation rolls
      // back (device 2026-12-25, UI设计工程 example template).
      const fs::path staging = root / "exec-legacy-staging";
      WriteFile(staging / "resources" / "legacy-files" /
                    "resources" / "templates" / "example" /
                    "library.json",
                "{\"name\":\"{{library_name}}\"}\n");
      const std::vector<TemplateFileDecl> legacy_files = {
          {"resources/templates/example/library.json",
           "模型/library.json", true}};
      const fs::path legacy_created = root / "exec-legacy-created";
      fs::create_directories(legacy_created);
      CHECK(!CopyTemplateFiles(staging.string(), legacy_files,
                               legacy_created.string(),
                               {{"library_name", "我的组件库"}})
                 .ok,
            "template copy: staging root misses legacy templates");
      const TemplateCopyResult legacy_copy = CopyTemplateFiles(
          (staging / "resources" / "legacy-files").string(),
          legacy_files, legacy_created.string(),
          {{"library_name", "我的组件库"}});
      CHECK(legacy_copy.ok &&
                Contains(ReadFile(legacy_created / "模型" /
                                  "library.json"),
                         "我的组件库"),
            "template copy: legacy-files mirror resolves templates");
    }
    // Manifest-level refusals for the new declarations.
    const auto bad_template = ParseManifest(Replace(
        ReadFile(example / "META-INF" / "program.json"),
        "resources/templates/empty/README.md", "../README.md"));
    CHECK(!bad_template.ok &&
              AnyErrorContains(bad_template.errors, "resources/"),
          "manifest: template source traversal rejected at parse");
    const auto bad_dynamic = ParseManifest(Replace(
        ReadFile(example / "META-INF" / "program.json"),
        "\"dynamic\": true", "\"dynamic\": \"yes\""));
    CHECK(!bad_dynamic.ok &&
              AnyErrorContains(bad_dynamic.errors, "dynamic"),
          "manifest: language.dynamic must be boolean");

    // Dynamic completion: merge/dedup/sort + abstentions.
    {
      CompletionRegistry registry;
      CompletionItem static_item;
      static_item.label = "示例静态符号";
      static_item.insert_text = "示例静态符号";
      static_item.kind = "snippet";
      static_item.sort_order = 10000;
      registry.RegisterSource(MakeStaticCompletionSource(
          "example.my-plugin", std::vector<std::string>{"tiecode"},
          {static_item}));
      registry.RegisterSource(MakeDynamicCompletionSource(
          "example.my-plugin", "tiecode", {".t"},
          [](const CompletionQuery&) {
            DynamicCompletionOutcome outcome;
            outcome.ok = true;
            CompletionItem dup;
            dup.label = "示例静态符号";
            dup.insert_text = "示例静态符号";
            dup.sort_order = 20000;
            CompletionItem dyn;
            dyn.label = "示例动态补全";
            dyn.insert_text = "示例动态补全";
            dyn.sort_order = 20001;
            outcome.items = {dup, dyn};
            return outcome;
          }));
      CompletionQuery query;
      query.prefix = "示";
      query.file_path = "源代码/初始代码.t";
      const CompletionResult merged = registry.QueryAll(query);
      CHECK(merged.items.size() == 2 &&
                merged.items[0].label == "示例静态符号" &&
                merged.items[1].label == "示例动态补全",
            "dynamic completion merges, dedups, sorts after static");
      query.file_path = "README.md";
      CHECK(registry.QueryAll(query).items.size() == 1,
            "dynamic completion filtered by file extension");
      // ASCII pinyin prefix as typed on device (adb cannot type
      // Chinese): static symbol must match "shili" too, not only
      // the dynamic candidate that ignores the prefix.
      query.prefix = "shili";
      query.file_path = "源代码/初始代码.t";
      const CompletionResult pinyin = registry.QueryAll(query);
      CHECK(pinyin.items.size() == 2 &&
                pinyin.items[0].label == "示例静态符号" &&
                pinyin.items[1].label == "示例动态补全",
            "static completion matches ASCII pinyin prefix shili");
    }
    {
      CompletionRegistry registry;
      registry.RegisterSource(MakeDynamicCompletionSource(
          "example.slow", "tiecode", {},
          [](const CompletionQuery&) {
            std::this_thread::sleep_for(std::chrono::milliseconds(60));
            DynamicCompletionOutcome outcome;
            outcome.ok = true;
            CompletionItem item;
            item.label = "慢候选";
            outcome.items = {item};
            return outcome;
          }));
      CompletionQuery query;
      query.deadline_ms = 10;
      const CompletionResult result = registry.QueryAll(query);
      CHECK(result.items.empty() && result.abstentions.size() == 1 &&
                Contains(result.abstentions[0], "超时"),
            "dynamic completion timeout abstains, named");
    }
    {
      CompletionRegistry registry;
      registry.RegisterSource(MakeDynamicCompletionSource(
          "example.broken", "tiecode", {},
          [](const CompletionQuery&) {
            DynamicCompletionOutcome outcome;
            outcome.error = "steps：步数超限";
            return outcome;
          }));
      const CompletionResult result =
          registry.QueryAll(CompletionQuery{});
      CHECK(result.items.empty() && result.abstentions.size() == 1,
            "dynamic completion fault abstains, named");
    }

    // Sandbox integration: example main.t menu + completion
    // callbacks through the real host-call table (21-27).
    CHECK(script::FindHostCall("文件树.取目标路径") &&
              script::FindHostCall("工作区.请求删除") &&
              script::FindHostCall("补全.添加候选") &&
              script::FindHostCall("宿主.取动作标识"),
          "SDK v3 host calls registered (21-27)");
    const script::CompileResult compiled =
        script::CompileScript(ReadFile(example / "main.t"));
    CHECK(compiled.ok, "example main.t compiles in sandbox subset");
    if (compiled.ok) {
      const std::vector<std::string> granted = {
          "tiehuxer.host.diagnostics", "tiehuxer.host.editor",
          "tiehuxer.host.workspace", "tiehuxer.host.complete",
          "tiehuxer.host.project"};
      std::string action_id = "example.my-plugin/quote-selection";
      std::string replaced;
      std::string delete_rel;
      std::vector<std::string> candidates;
      script::HostCallHandler handler =
          [&](int fn_id, const std::vector<script::Value>& args,
              script::Value* result, std::string* error) -> bool {
        *result = script::Value::Int(0);
        switch (fn_id) {
          case 26:
            *result = script::Value::Text(action_id);
            return true;
          case 7:
            *result = script::Value::Text("词");
            return true;
          case 9:
            replaced = args[0].Describe();
            return true;
          case 21:
            *result = script::Value::Text("源代码/初始代码.t");
            return true;
          case 23:
            delete_rel = args[0].text;
            return true;
          case 24:
            *result = script::Value::Text("示");
            return true;
          case 27:
            *result = script::Value::Text("源代码/初始代码.t");
            return true;
          case 25:
            candidates.push_back(args[0].Describe());
            return true;
          default:
            return true;  // diagnostics/notify dropped in probe
        }
        (void)error;
      };
      const script::InvokeResult quote = script::InvokeProgram(
          *compiled.program, "示例插件", "菜单动作", {}, granted,
          handler);
      CHECK(quote.ok && replaced == "「词」",
            "example long-press action replaces selection via effect");
      action_id = "example.my-plugin/delete-target";
      const script::InvokeResult del = script::InvokeProgram(
          *compiled.program, "示例插件", "菜单动作", {}, granted,
          handler);
      CHECK(del.ok && delete_rel == "源代码/初始代码.t",
            "example file-tree action requests delete of target");
      const script::InvokeResult completion = script::InvokeProgram(
          *compiled.program, "示例插件", "补全", {}, granted, handler,
          kDynamicCompletionStepLimit, 300);
      CHECK(completion.ok && candidates.size() == 2 &&
                candidates[0] == "示例动态补全" &&
                candidates[1] == "示例前缀候选",
            "example dynamic completion collects candidates");
    }
  }


  // .t 原生插件形态 (2026-12-22): tieapp_plugin_native template,
  // contract-template entry, pack builds plugin.so via payload
  // aster build-t --so --native-plugin (fake runner here; the
  // shipped payload 28d0c73 rejects the flags and must fail
  // closed by name), dev install without hot reload, SDK
  // example manifest/source wiring.
  {
    tiehuxer::core::ProjectStore store(
        (root / "native-plugin-store").string());
    tiehuxer::core::ProjectInfo created;
    std::string create_error;
    CHECK(store.CreateProjectDeclared(
              "我的原生插件工程", "tiehuxer.plugin",
              "tieapp_plugin_native",
              {{"project_name", "我的原生插件工程"},
               {"plugin_id", "example.my-native-plugin"},
               {"plugin_name", "我的原生插件"},
               {"author", "作者"}},
              &created, &create_error),
          "native .t plugin project creates via declared fields");
    const fs::path project = created.path;
    const auto parsed = ParseManifest(
        ReadFile(project / "META-INF" / "program.json"));
    CHECK(parsed.ok && parsed.manifest.engine == "native" &&
              parsed.manifest.tier == Tier::Native &&
              parsed.manifest.main == "plugin.so" &&
              parsed.manifest.target == "android-arm64-v8a" &&
              parsed.manifest.page_size == "any" &&
              (parsed.manifest.execution_modes ==
               std::vector<std::string>{"worker_process"}) &&
              parsed.manifest.extensions.size() == 2 &&
              parsed.manifest.extensions[0].point == "domain.menu" &&
              parsed.manifest.extensions[0].class_name == "我的菜单动作" &&
              parsed.manifest.extensions[1].point ==
                  "project.buildTask" &&
              parsed.manifest.extensions[1].class_name == "生成构建信息" &&
              parsed.manifest.extensions[1].has_build_task &&
              parsed.manifest.extensions[1].build_task.anchor ==
                  "before_compile" &&
              (parsed.manifest.services ==
               std::vector<std::string>{
                   "tiehuxer.host.project",
                   "tiehuxer.host.progress",
                   "tiehuxer.host.workspace",
                   "tiehuxer.host.diagnostics"}),
          "native manifest: engine/main/target/modes/classes/services");
    const std::string entry =
        ReadFile(project / "源代码" / "初始代码.t");
    CHECK(Contains(entry, "类 我的菜单动作 : 菜单动作入口") &&
              Contains(entry, "事件 我的菜单动作:被点击(参数 : 菜单动作参数)") &&
              Contains(entry, "类 生成构建信息 : 构建任务入口") &&
              Contains(entry, "被执行(任务 : 构建任务参数) : 构建任务结果") &&
              Contains(entry, "[[example.my-native-plugin]]") &&
              Contains(entry, "插件工具.取项目信息()") &&
              Contains(entry, "插件提示(") &&
              Contains(entry, "@插件配置.扩展点(扩展点名称.构建任务)") &&
              !Contains(entry, "menu_action") &&
              !Contains(entry, "project.info"),
          "native entry is the original-form zero-C/zero-JSON template");
    CHECK(Contains(ReadFile(project / "README.md"), ".t 原生插件") &&
              Contains(ReadFile(project / "project.meta"),
                       "template=tieapp_plugin_native"),
          "native README + meta template recorded");
    // Legacy-layout migration must not rewrite a native manifest.
    std::vector<std::string> migrate_notes;
    std::string migrate_error;
    CHECK(MigratePluginProjectLayout(project.string(),
                                     &migrate_notes,
                                     &migrate_error) &&
              migrate_notes.empty() &&
              Contains(ReadFile(project / "META-INF" /
                                "program.json"),
                       "\"main\": \"plugin.so\""),
          "migration leaves native main=plugin.so untouched");
    // Argv assembly is the compiler-line contract verbatim.
    const std::vector<std::string> argv = NativePluginBuildArgv(
        "/payload/libaster.so", "example.my-native-plugin",
        "/payload/stdlib-t-linux",
        {"/p/源代码/初始代码.t"}, "/p/build/plugin.so");
    CHECK((argv == std::vector<std::string>{
                      "/payload/libaster.so", "build-t", "--so",
                      "--soname", "plugin.so", "--native-plugin",
                      "example.my-native-plugin", "--rope",
                      "/payload/stdlib-t-linux",
                      "/p/源代码/初始代码.t", "-o",
                      "/p/build/plugin.so"}),
          "native build argv matches compiler contract");
    CHECK(Contains(NativePluginBuildError(
                       "aster: unknown option --native-plugin", 2),
                   "载荷编译器不支持 .t 原生插件") &&
              Contains(NativePluginBuildError("x.t:3: error: 语法", 1),
                       ".t 原生插件构建失败") &&
              // f-round: normal notes name the flags; a real compile
              // error after them is not "payload too old".
              Contains(NativePluginBuildError(
                           "aster build-t: note: --rope /p/stdlib-t-linux "
                           "(10 .t files)\naster: x.t:732:9: error: "
                           "cannot cast bool to bool",
                           1),
                       ".t 原生插件构建失败"),
          "unsupported-payload vs plain build failure wording");
    // No payload aster configured: fail closed by name, no .rmx.
    const PluginProjectResult no_aster =
        PackPluginProject(project.string());
    CHECK(!no_aster.ok && no_aster.native_plugin &&
              Contains(no_aster.error, "载荷编译器不支持 .t 原生插件") &&
              Contains(no_aster.error, "不回退 C"),
          "pack without payload aster fails closed by name");
    // Fake aster: success writes plugin.so at -o.
    const fs::path fake_aster = root / "fake-aster";
    WriteFile(fake_aster, "fake");
    const fs::path rope = root / "fake-rope";
    fs::create_directories(rope, ec);
    std::vector<std::string> seen_argv;
    NativePluginBuildConfig config;
    config.aster_exe = fake_aster.string();
    config.rope_dir = rope.string();
    const fs::path fake_bridge = root / "fake-bridge.so";
    WriteFile(fake_bridge, std::string("\x7f" "ELF-FAKE-BRIDGE"));
    config.bridge_so_path = fake_bridge.string();
    config.cpp_abi = "android-test-abi";
    config.runner = [&seen_argv](
                        const std::vector<std::string>& run_argv,
                        std::string* output) {
      seen_argv = run_argv;
      WriteFile(run_argv.back(), std::string("\x7f" "ELF-FAKE-PLUGIN-SO"));
      if (output) *output = "ok";
      return 0;
    };
    const PluginProjectResult packed =
        PackPluginProject(project.string(), config);
    bool has_bundle = false;
    bool has_entry = false;
    bool has_source = false;
    for (const std::string& file : packed.files) {
      has_bundle = has_bundle || file == "bundle.json";
      has_entry = has_entry ||
                  file == "targets/android-arm64-v8a/resources/"
                          "legacy.so";
      has_source = has_source ||
                   file.find("源代码/") != std::string::npos;
    }
    CHECK(packed.ok && packed.native_plugin && packed.direct_native &&
              has_bundle && has_entry && !has_source &&
              Contains(ReadFile(packed.rmx_path), "bundle.json") &&
              Contains(ReadFile(packed.rmx_path),
                       "ELF-FAKE-PLUGIN-SO") &&
              Contains(ReadFile(packed.rmx_path),
                       "tiehuxer-declaration"),
          "native pack: direct PluginKit bundle in unified .rmx, "
          "sources stay out");
    CHECK(ClassifyPluginPackage(packed.rmx_path).kind ==
              PluginPackageKind::KitBundle,
          "direct .rmx classifies by content as PluginKit native");
    // Missing bridge/abi fails closed, never legacy form.
    NativePluginBuildConfig no_bridge = config;
    no_bridge.bridge_so_path.clear();
    const PluginProjectResult no_bridge_result =
        PackPluginProject(project.string(), no_bridge);
    CHECK(!no_bridge_result.ok &&
              Contains(no_bridge_result.error, "桥 plugin.so") &&
              Contains(no_bridge_result.error, "不回退旧原生包"),
          "direct pack without bridge fails closed by name");
    CHECK(seen_argv.size() >= 8 && seen_argv[1] == "build-t" &&
              seen_argv[2] == "--so" &&
              std::find(seen_argv.begin(), seen_argv.end(),
                        "--native-plugin") != seen_argv.end() &&
              std::find(seen_argv.begin(), seen_argv.end(),
                        "example.my-native-plugin") !=
                  seen_argv.end(),
          "pack invoked aster with --native-plugin <id>");
    std::string declaration_text;
    std::string zip_error;
    CHECK(tiehuxer::core::ReadZipEntry(packed.rmx_path,
                       "targets/android-arm64-v8a/resources/"
                       "tiehuxer.json",
                       &declaration_text, &zip_error),
          "direct .rmx carries declaration under target resources");
    KitDeclaration declaration;
    CHECK(ParseKitDeclaration(declaration_text, &declaration)
                  .empty() &&
              !declaration.legacy_converted &&
              declaration.manifest.engine == "native" &&
              declaration.manifest.sdk_version == 8,
          "direct declaration: kind tiehuxer-declaration, sdk8, "
          "not legacy-converted");
    // Old payload rejecting the flags: named unsupported failure.
    NativePluginBuildConfig old_config = config;
    old_config.runner = [](const std::vector<std::string>&,
                           std::string* output) {
      if (output) *output = "aster: unknown option --native-plugin";
      return 2;
    };
    const PluginProjectResult rejected =
        PackPluginProject(project.string(), old_config);
    CHECK(!rejected.ok &&
              Contains(rejected.error,
                       "载荷编译器不支持 .t 原生插件") &&
              Contains(rejected.error, "等编译器合流同步"),
          "old payload flag rejection wrapped by name");
    // Dev install: install+enable, no hot-reload sync.
    const fs::path dev_root = root / "native-dev-plugins";
    const PluginProjectResult dev = InstallPluginProjectDev(
        project.string(), dev_root.string(), config);
    bool no_hot_note = false;
    for (const std::string& note : dev.notes) {
      no_hot_note = no_hot_note || Contains(note, "无热重载");
    }
    // Core dev-install packs only; the host layer PluginKit-
    // installs the direct bundle (async). No registry entry.
    PluginManager dev_manager(dev_root.string());
    InstalledPlugin installed;
    CHECK(dev.ok && dev.direct_native && !dev.installed &&
              dev.dev_source_path.empty() && no_hot_note &&
              !dev_manager.FindInstalled(
                  "example.my-native-plugin", &installed),
          "native dev pack: direct bundle, kit install is host "
          "layer, no registry entry");
    // Prebuilt-only native project packs as-is (C drop-in).
    fs::remove_all(project / "源代码", ec);
    WriteFile(project / "plugin.so",
              std::string("\x7f" "ELF-PREBUILT-SO"));
    const PluginProjectResult prebuilt =
        PackPluginProject(project.string(), config);
    CHECK(prebuilt.ok && prebuilt.native_plugin &&
              prebuilt.direct_native &&
              Contains(ReadFile(prebuilt.rmx_path),
                       "ELF-PREBUILT-SO"),
          "prebuilt plugin.so native project packs direct");
    // Unified .rmx content recognition: suffix never decides.
    {
      std::string zip_error;
      const fs::path tie_rmx = root / "tie-form.rmx";
      CHECK(tiehuxer::core::WriteZipArchive(
                tie_rmx.string(),
                {{"META-INF/program.json", "{}"}}, &zip_error) &&
                ClassifyPluginPackage(tie_rmx.string()).kind ==
                    PluginPackageKind::TieManifest,
            "classify: program.json is Tie manifest form");
      const fs::path kit_hpk = root / "kit-form.hpk";
      CHECK(tiehuxer::core::WriteZipArchive(
                kit_hpk.string(),
                {{"bundle.json", "{}"},
                 {"targets/android-arm64-v8a/plugin.json", "{}"}},
                &zip_error) &&
                ClassifyPluginPackage(kit_hpk.string()).kind ==
                    PluginPackageKind::KitBundle,
            "classify: old .hpk suffix still Kit bundle by content");
      const fs::path both_rmx = root / "both-form.rmx";
      tiehuxer::core::WriteZipArchive(both_rmx.string(),
                      {{"bundle.json", "{}"},
                       {"targets/android-arm64-v8a/plugin.json",
                        "{}"},
                       {"META-INF/program.json", "{}"}},
                      &zip_error);
      const auto both = ClassifyPluginPackage(both_rmx.string());
      CHECK(both.kind == PluginPackageKind::Ambiguous &&
                Contains(both.error, "形态冲突"),
            "classify: both forms refused by name");
      const fs::path empty_rmx = root / "empty-form.rmx";
      tiehuxer::core::WriteZipArchive(empty_rmx.string(), {{"readme.txt", "x"}},
                      &zip_error);
      const auto unknown =
          ClassifyPluginPackage(empty_rmx.string());
      CHECK(unknown.kind == PluginPackageKind::Unknown &&
                Contains(unknown.error, "改后缀不能转换形态"),
            "classify: unknown form named, suffix cannot convert");
    }
    // SDK .t example wiring (manifest services/extension points
    // + contract source + build script $ASTER convention).
    const fs::path sdk_native =
        tiehuxer_root.parent_path() / "plugin-sdk" / "native";
    const auto example = ParseManifest(ReadFile(
        sdk_native / "example.t-native-hello" / "META-INF" /
        "program.json"));
    std::vector<std::string> example_ids;
    std::vector<std::string> example_tasks;
    for (const auto& ext : example.manifest.extensions) {
      if (ext.has_ui) example_ids.push_back(ext.ui.id);
      if (ext.has_build_task) {
        example_tasks.push_back(ext.build_task.id + "@" +
                                ext.build_task.anchor);
      }
    }
    CHECK(example.ok &&
              example.manifest.id == "example.t-native-hello" &&
              example.manifest.engine == "native" &&
              example.manifest.main == "plugin.so" &&
              example.manifest.sdk_version == 8 &&
              (example_ids == std::vector<std::string>{
                                  "hello", "host", "crash"}) &&
              (example_tasks == std::vector<std::string>{
                                    "gen-build-info@before_compile",
                                    "check-package@after_package"}) &&
              Contains(SerializeJson(example.manifest.ToJson()),
                       "project.buildTask"),
          "SDK .t example manifest: menu ids + build tasks + sdk7");
    const std::string example_source = ReadFile(
        sdk_native / "example.t-native-hello" / "源代码" /
        "初始代码.t");
    CHECK(Contains(example_source, "类 我的菜单动作 : 菜单动作入口") &&
              Contains(example_source, "类 我的补全 : 补全入口") &&
              Contains(example_source, "类 生成构建信息 : 构建任务入口") &&
              Contains(example_source,
                       "[[example.t-native-hello]]") &&
              Contains(example_source, "插件工具.取项目信息()") &&
              Contains(example_source, "插件提示(") &&
              !Contains(example_source, "project.info") &&
              Contains(example_source, "@外部函数([[abort]]"),
          "SDK .t example source: original form + host + crash");
    const std::string build_script =
        ReadFile(sdk_native / "build-t-native-hello.sh");
    CHECK(Contains(build_script, "ASTER") &&
              Contains(build_script, "--native-plugin") &&
              Contains(build_script, "example.t-native-hello.rmx") &&
              Contains(build_script, "不回退 C"),
          "SDK .t example build script: $ASTER + named failure");
    const auto c_example = ParseManifest(ReadFile(
        sdk_native / "example.native-hello" / "META-INF" /
        "program.json"));
    CHECK(c_example.ok &&
              c_example.manifest.id == "example.native-hello" &&
              c_example.manifest.engine == "native",
          "C native example manifest still parses (no regression)");
  }

  // SDK v7 build task graph: manifest validation, topo plan,
  // cycle/unknown/cross-anchor/grant refusals, outputs guard,
  // inputs-hash skip + original-form log line.
  {
    auto task_manifest = [](const std::string& build_task,
                            const std::string& services) {
      return ParseManifest(
          "{\"id\": \"example.tasks\", \"name\": \"任务示例\","
          "\"engine\": \"native\", \"versionCode\": 1,"
          "\"versionName\": \"0.1\", \"minSupport\": 3,"
          "\"sdkVersion\": 7, \"target\": \"android-arm64-v8a\","
          "\"main\": \"plugin.so\","
          "\"extension\": [{\"point\": \"project.buildTask\","
          "\"class\": \"生成构建信息\", \"build_task\": " +
          build_task + "}], \"services\": " + services + "}");
    };
    const std::string good_services =
        "[\"tiehuxer.host.workspace\", \"tiehuxer.host.progress\"]";
    const auto good = task_manifest(
        "{\"id\": \"gen\", \"title\": \"生成\","
        "\"anchor\": \"before_compile\", \"depends_on\": [],"
        "\"inputs\": [\"源代码/初始代码.t\"],"
        "\"outputs\": [\"build/gen.txt\"],"
        "\"on_failure\": \"warn_only\"}",
        good_services);
    CHECK(good.ok && good.manifest.extensions[0].has_build_task &&
              good.manifest.extensions[0].build_task.on_failure ==
                  "warn_only" &&
              Contains(SerializeJson(good.manifest.ToJson()),
                       "build_task"),
          "build_task manifest parses + round-trips");
    const auto bad_anchor = task_manifest(
        "{\"id\": \"gen\", \"title\": \"生成\","
        "\"anchor\": \"middle\"}",
        good_services);
    CHECK(!bad_anchor.ok &&
              AnyErrorContains(bad_anchor.errors, "anchor"),
          "build_task bad anchor refused by name");
    const auto bad_output = task_manifest(
        "{\"id\": \"gen\", \"title\": \"生成\","
        "\"anchor\": \"before_compile\","
        "\"outputs\": [\"../escape.txt\"]}",
        good_services);
    CHECK(!bad_output.ok &&
              AnyErrorContains(bad_output.errors, "outputs"),
          "build_task escaping output refused by name");
    const auto no_services = task_manifest(
        "{\"id\": \"gen\", \"title\": \"生成\","
        "\"anchor\": \"before_compile\"}",
        "[]");
    CHECK(!no_services.ok &&
              AnyErrorContains(no_services.errors, "workspace"),
          "build_task without workspace+progress refused by name");

    auto ref = [](const std::string& plugin, const std::string& id,
                  const std::string& anchor,
                  std::vector<std::string> deps) {
      BuildTaskRef r;
      r.plugin_id = plugin;
      r.class_name = "任务入口类";
      r.decl.id = id;
      r.decl.title = id;
      r.decl.anchor = anchor;
      r.decl.depends_on = std::move(deps);
      r.native_tier = true;
      r.enabled = true;
      r.granted_services = {"tiehuxer.host.workspace",
                            "tiehuxer.host.progress"};
      return r;
    };
    std::vector<BuildTaskRef> ordered;
    const std::vector<BuildTaskRef> graph = {
        ref("example.b", "second", "before_compile",
            {"example.a/first"}),
        ref("example.a", "first", "before_compile", {}),
        ref("example.a", "after", "after_package", {}),
    };
    CHECK(PlanBuildTasks(graph, "before_compile", &ordered).empty() &&
              ordered.size() == 2 &&
              ordered[0].QualifiedId() == "example.a/first" &&
              ordered[1].QualifiedId() == "example.b/second",
          "build task topo order across plugins");
    const std::vector<BuildTaskRef> cyclic = {
        ref("example.a", "one", "before_compile", {"two"}),
        ref("example.a", "two", "before_compile", {"one"}),
    };
    CHECK(Contains(PlanBuildTasks(cyclic, "before_compile", &ordered),
                   "成环"),
          "build task cycle refused by name");
    const std::vector<BuildTaskRef> unknown = {
        ref("example.a", "one", "before_compile", {"missing"})};
    CHECK(Contains(PlanBuildTasks(unknown, "before_compile", &ordered),
                   "未知任务"),
          "build task unknown dependency refused by name");
    const std::vector<BuildTaskRef> cross = {
        ref("example.a", "one", "before_compile", {"after"}),
        ref("example.a", "after", "after_package", {}),
    };
    CHECK(Contains(PlanBuildTasks(cross, "before_compile", &ordered),
                   "锚点不同"),
          "build task cross-anchor dependency refused by name");
    std::vector<BuildTaskRef> ungranted = {
        ref("example.a", "one", "before_compile", {})};
    ungranted[0].granted_services = {"tiehuxer.host.workspace"};
    CHECK(Contains(
              PlanBuildTasks(ungranted, "before_compile", &ordered),
              "未获批准"),
          "build task ungranted progress refused by name");

    BuildTaskDecl guard;
    guard.outputs = {"build/gen.txt", "build/gen-dir"};
    CHECK(IsBuildTaskOutputAllowed(guard, "build/gen.txt") &&
              IsBuildTaskOutputAllowed(guard, "build/gen-dir/a.txt") &&
              !IsBuildTaskOutputAllowed(guard, "build/other.txt") &&
              !IsBuildTaskOutputAllowed(guard, "源代码/初始代码.t"),
          "build task outputs write guard");

    const fs::path proj = root / "build-task-proj";
    WriteFile(proj / "源代码" / "初始代码.t", "类 启动类\n");
    BuildTaskRef skip_ref =
        ref("example.a", "gen", "before_compile", {});
    skip_ref.decl.inputs = {"源代码/初始代码.t"};
    skip_ref.decl.outputs = {"build/gen.txt"};
    const std::string hash =
        BuildTaskInputsHash(proj.string(), skip_ref.decl);
    CHECK(!hash.empty() &&
              !BuildTaskShouldSkip(proj.string(), skip_ref, hash),
          "build task no skip before first run");
    WriteFile(proj / "build" / "gen.txt", "gen");
    RecordBuildTaskRun(proj.string(), skip_ref, hash);
    CHECK(BuildTaskShouldSkip(proj.string(), skip_ref, hash),
          "build task skips when inputs unchanged + outputs exist");
    WriteFile(proj / "源代码" / "初始代码.t", "类 启动类 // 改\n");
    CHECK(!BuildTaskShouldSkip(
              proj.string(), skip_ref,
              BuildTaskInputsHash(proj.string(), skip_ref.decl)),
          "build task reruns when inputs change");
    CHECK(BuildTaskLogLine("我的工程", skip_ref.decl, true, 0) ==
                  "任务: 我的工程 ==> gen(跳过)" &&
              Contains(BuildTaskLogLine("我的工程", skip_ref.decl,
                                        false, 12),
                       "任务: 我的工程 ==> gen"),
          "build task original-form log line");

    // Fine anchors (2026-12-27): vocabulary order, manifest
    // acceptance, per-anchor plan, cross-anchor dep refusal,
    // never inputs-hash skip.
    const std::vector<std::string> expected_anchors = {
        "before_compile", "after_lower",    "after_resources",
        "after_dex",      "before_package", "after_package"};
    CHECK(BuildTaskAnchors() == expected_anchors &&
              IsFineBuildTaskAnchor("after_dex") &&
              IsFineBuildTaskAnchor("before_package") &&
              !IsFineBuildTaskAnchor("before_compile") &&
              !IsFineBuildTaskAnchor("after_package") &&
              !IsBuildTaskAnchor("middle"),
          "build task anchor vocabulary pipeline order");
    for (const char* anchor :
         {"after_lower", "after_resources", "after_dex",
          "before_package"}) {
      const auto fine = task_manifest(
          std::string("{\"id\": \"gen\", \"title\": \"生成\","
                      "\"anchor\": \"") +
              anchor +
              "\",\"outputs\": [\"build/stage-assets/info.txt\"]}",
          good_services);
      CHECK(fine.ok &&
                fine.manifest.extensions[0].build_task.anchor ==
                    anchor,
            std::string("build_task fine anchor parses: ") + anchor);
    }
    const std::vector<BuildTaskRef> fine_graph = {
        ref("example.b", "gate", "after_dex", {"example.a/report"}),
        ref("example.a", "report", "after_dex", {}),
        ref("example.a", "inject", "before_package", {}),
    };
    CHECK(PlanBuildTasks(fine_graph, "after_dex", &ordered).empty() &&
              ordered.size() == 2 &&
              ordered[0].QualifiedId() == "example.a/report" &&
              ordered[1].QualifiedId() == "example.b/gate",
          "build task fine anchor topo order");
    const std::vector<BuildTaskRef> fine_cross = {
        ref("example.a", "inject", "before_package", {"report"}),
        ref("example.a", "report", "after_dex", {}),
    };
    CHECK(Contains(
              PlanBuildTasks(fine_cross, "before_package", &ordered),
              "锚点不同"),
          "build task fine cross-anchor dependency refused");
    BuildTaskRef fine_skip =
        ref("example.a", "inject", "before_package", {});
    fine_skip.decl.inputs = {"源代码/初始代码.t"};
    fine_skip.decl.outputs = {"build/stage-assets/info.txt"};
    WriteFile(proj / "build" / "stage-assets" / "info.txt", "x");
    const std::string fine_hash =
        BuildTaskInputsHash(proj.string(), fine_skip.decl);
    RecordBuildTaskRun(proj.string(), fine_skip, fine_hash);
    CHECK(!BuildTaskShouldSkip(proj.string(), fine_skip, fine_hash),
          "build task fine anchor never inputs-hash skips");
  }

  // Stage-4 legacy cleanup: a converted legacy native entry is
  // removed (registry + Programs package + legacy snapshot, data
  // kept) only when bound to the approved original digest; script,
  // sdk>7 native, builtin and digest-mismatched entries retain
  // everything for rollback.
  {
    const fs::path cleanup_root = root / "cleanup-storage";
    PluginManager cleanup(cleanup_root.string());
    std::string cleanup_error;
    auto install_pkg = [&](const std::string& id,
                           const std::string& manifest,
                           const std::string& entry_file) {
      const fs::path dir = root / ("pkg-cleanup-" + id);
      WriteFile(dir / "META-INF" / "program.json", manifest);
      WriteFile(dir / entry_file, "entry-bytes-" + id);
      const InspectResult inspect = cleanup.InspectPackage(dir.string());
      Approval approval;
      const bool ok =
          inspect.ok &&
          cleanup.Approve(inspect, {}, "", &approval, &cleanup_error) &&
          cleanup.InstallPackage(inspect, approval, &cleanup_error);
      CHECK(ok, "cleanup fixture installs");
      return inspect.payload_digest;
    };
    auto manifest_for = [](const std::string& id,
                           const std::string& engine, int sdk) {
      std::string manifest = ManifestJson();
      manifest = Replace(manifest, "example.test-menu", id);
      manifest = Replace(manifest, "\"engine\": \"script\"",
                         "\"engine\": \"" + engine + "\"");
      if (engine == "native") {
        manifest = Replace(
            manifest, "\"main\": \"main.t\"",
            "\"main\": \"plugin.so\", \"target\": "
            "\"android-arm64-v8a\", \"page_size\": \"any\", "
            "\"sdkVersion\": " +
                std::to_string(sdk));
        manifest = Replace(manifest, "domain.menu", "project.toolchain");
        manifest = Replace(manifest,
                           "\"point\": \"project.toolchain\"",
                           "\"point\": \"project.toolchain\", "
                           "\"tool\": \"cleanup-tool\"");
      }
      return manifest;
    };
    const std::string legacy_digest = install_pkg(
        "example.legacy-native", manifest_for("example.legacy-native",
                                              "native", 7),
        "plugin.so");
    const std::string script_digest = install_pkg(
        "example.keep-script",
        manifest_for("example.keep-script", "script", 0), "main.t");
    const std::string sdk8_digest = install_pkg(
        "example.keep-sdk8",
        manifest_for("example.keep-sdk8", "native", 8), "plugin.so");
    // Legacy pre-alignment snapshot + per-plugin data for the
    // legacy entry: snapshot goes, data stays.
    WriteFile(fs::path(cleanup.legacy_dir()) / "packages" /
                  "example.legacy-native" / "plugin.so",
              "legacy-snapshot");
    WriteFile(fs::path(cleanup.data_dir("example.legacy-native")) /
                  "state.txt",
              "keep-me");

    // Digest mismatch / wrong tier / builtin: refuse, retain all.
    CHECK(!cleanup.RemoveConvertedLegacyNativeEntry(
              "example.legacy-native", std::string(64, '0'),
              &cleanup_error) &&
              !cleanup_error.empty(),
          "cleanup digest mismatch refused by name");
    CHECK(!cleanup.RemoveConvertedLegacyNativeEntry(
              "example.keep-script", script_digest, &cleanup_error),
          "cleanup refuses script entry");
    CHECK(!cleanup.RemoveConvertedLegacyNativeEntry(
              "example.keep-sdk8", sdk8_digest, &cleanup_error),
          "cleanup refuses sdk>7 native entry");
    CHECK(!cleanup.RemoveConvertedLegacyNativeEntry(
              "tiehuxer.builtin", std::string(64, 'a'),
              &cleanup_error),
          "cleanup refuses builtin entry");
    CHECK(!cleanup.RemoveConvertedLegacyNativeEntry(
              "../evil", legacy_digest, &cleanup_error),
          "cleanup refuses invalid id");
    InstalledPlugin kept;
    CHECK(cleanup.FindInstalled("example.legacy-native", &kept) &&
              fs::exists(cleanup.program_dir("example.legacy-native")),
          "refused cleanup retains registry entry + Programs package");

    // Bound cleanup: registry entry, Programs dir and legacy
    // snapshot gone; script/sdk8 entries and data untouched.
    CHECK(cleanup.RemoveConvertedLegacyNativeEntry(
              "example.legacy-native", legacy_digest, &cleanup_error),
          "converted legacy cleanup succeeds");
    CHECK(!cleanup.FindInstalled("example.legacy-native", &kept),
          "cleaned legacy entry leaves registry");
    CHECK(!fs::exists(cleanup.program_dir("example.legacy-native")),
          "cleaned legacy Programs package removed");
    CHECK(!fs::exists(fs::path(cleanup.legacy_dir()) / "packages" /
                      "example.legacy-native"),
          "cleaned legacy snapshot removed");
    CHECK(ReadFile(fs::path(cleanup.data_dir(
                       "example.legacy-native")) /
                   "state.txt") == "keep-me",
          "cleanup keeps per-plugin data");
    CHECK(cleanup.FindInstalled("example.keep-script", &kept) &&
              cleanup.FindInstalled("example.keep-sdk8", &kept),
          "script and sdk8 entries untouched by cleanup");
    // Idempotent-ish: a second cleanup names the absence instead
    // of silently succeeding or touching anything else.
    CHECK(!cleanup.RemoveConvertedLegacyNativeEntry(
              "example.legacy-native", legacy_digest, &cleanup_error) &&
              Contains(cleanup_error, "example.legacy-native"),
          "repeat cleanup refused by name");
  }


  // ---- Designer surface declaration (plugin-declared, host-
  // rendered): parse/validate/round-trip/fingerprint + registry
  // lookup + run-config action context qualified id.
  {
    const std::string surface_manifest = R"JSON({
      "id": "example.drawlib", "name": "UI设计", "engine": "script",
      "versionCode": 1, "versionName": "0.1", "minSupport": 3,
      "main": "main.t",
      "extension": [
        {"point": "project.manager", "class": "DrawManager",
         "project_type": {"identifier": "example.uidesign",
                          "name": "UI设计工程",
                          "category": "library",
                          "templates": [{"id": "blank", "name": "空白库"}]},
         "run_configs": [
           {"id": "design", "title": "设计组件", "kind": "designer",
            "action": "designer", "order": 10},
           {"id": "export", "title": "导出", "kind": "custom",
            "action": "custom", "order": 20},
           {"id": "check", "title": "校验", "kind": "custom",
            "action": "custom", "order": 30}],
         "designer_surface": {"kind": "drawlib",
                              "title": "设计组件",
                              "model_dir": "模型"}}
      ],
      "services": ["tiehuxer.host.workspace"]
    })JSON";
    const auto parsed = ParseManifest(surface_manifest);
    CHECK(parsed.ok, "designer_surface manifest parses");
    if (!parsed.ok) {
      for (const auto& e : parsed.errors)
        std::printf("  surface: %s\n", e.c_str());
    }
    const ExtensionDecl& manager = parsed.manifest.extensions[0];
    CHECK(manager.has_designer_surface &&
              manager.designer_surface.kind == "drawlib" &&
              manager.designer_surface.title == "设计组件" &&
              manager.designer_surface.model_dir == "模型",
          "designer_surface fields parsed");
    CHECK(parsed.warnings.empty(),
          "designer_surface is a known field (no unknown warning)");
    // ToJson round-trip + fingerprint coverage.
    const auto round =
        ParseManifest(SerializeJson(parsed.manifest.ToJson()));
    CHECK(round.ok &&
              round.manifest.extensions[0].has_designer_surface &&
              round.manifest.extensions[0].designer_surface.model_dir ==
                  "模型" &&
              ContractFingerprint(round.manifest) ==
                  ContractFingerprint(parsed.manifest),
          "designer_surface survives ToJson round-trip + fingerprint");
    const auto moved = ParseManifest(
        Replace(surface_manifest, "\"model_dir\": \"模型\"",
                "\"model_dir\": \"模型库\""));
    CHECK(moved.ok && ContractFingerprint(moved.manifest) !=
                          ContractFingerprint(parsed.manifest),
          "fingerprint changes with designer_surface model_dir");
    const auto no_surface = ParseManifest(Replace(
        surface_manifest,
        ",\n         \"designer_surface\": {\"kind\": \"drawlib\","
        "\n                              \"title\": \"设计组件\","
        "\n                              \"model_dir\": \"模型\"}",
        ""));
    CHECK(no_surface.ok &&
              !no_surface.manifest.extensions[0].has_designer_surface &&
              ContractFingerprint(no_surface.manifest) !=
                  ContractFingerprint(parsed.manifest),
          "fingerprint covers designer_surface presence");
    // Unknown kind: refused by name + ignored, manifest still ok
    // (script designer action remains the fallback).
    const auto unknown_kind = ParseManifest(
        Replace(surface_manifest, "\"kind\": \"drawlib\"",
                "\"kind\": \"webview\""));
    CHECK(unknown_kind.ok &&
              !unknown_kind.manifest.extensions[0].has_designer_surface &&
              AnyErrorContains(unknown_kind.warnings, "webview") &&
              AnyErrorContains(unknown_kind.warnings, "drawlib"),
          "unknown designer_surface kind named + ignored");
    // model_dir path escapes are hard errors.
    auto rejects_surface = [](const std::string& json,
                              const std::string& needle,
                              const char* msg) {
      const auto result = ParseManifest(json);
      CHECK(!result.ok && AnyErrorContains(result.errors, needle), msg);
    };
    rejects_surface(Replace(surface_manifest, "\"model_dir\": \"模型\"",
                            "\"model_dir\": \"../模型\""),
                    "designer_surface.model_dir",
                    "designer_surface model_dir .. rejected");
    rejects_surface(Replace(surface_manifest, "\"model_dir\": \"模型\"",
                            "\"model_dir\": \"/sdcard/模型\""),
                    "designer_surface.model_dir",
                    "designer_surface model_dir absolute rejected");
    rejects_surface(Replace(surface_manifest, "\"model_dir\": \"模型\"",
                            "\"model_dir\": \"a/../b\""),
                    "designer_surface.model_dir",
                    "designer_surface model_dir inner .. rejected");
    rejects_surface(Replace(surface_manifest, "\"model_dir\": \"模型\"",
                            "\"model_dir\": \"\""),
                    "designer_surface.model_dir",
                    "designer_surface model_dir empty rejected");
    rejects_surface(Replace(surface_manifest,
                            "\"point\": \"project.manager\"",
                            "\"point\": \"domain.menu\""),
                    "designer_surface 只能声明在 project.manager",
                    "designer_surface on wrong point rejected");
    // Registry: lookup by plugin_id + project_type, disabled out,
    // duplicate named as conflict.
    InstalledPlugin installed;
    installed.manifest = parsed.manifest;
    installed.enabled = true;
    const DesignerSurfaceRegistry registry =
        BuildDesignerSurfaceRegistry({installed});
    const DesignerSurfaceEntry* found = FindDesignerSurface(
        registry, "example.drawlib", "example.uidesign");
    CHECK(registry.entries.size() == 1 && found &&
              found->decl.model_dir == "模型" && !found->builtin,
          "designer surface registry lookup by plugin+type");
    CHECK(FindDesignerSurface(registry, "example.drawlib",
                              "other.type") == nullptr &&
              FindDesignerSurface(registry, "example.other",
                                  "example.uidesign") == nullptr,
          "designer surface lookup misses wrong type/plugin");
    InstalledPlugin disabled = installed;
    disabled.enabled = false;
    CHECK(BuildDesignerSurfaceRegistry({disabled}).entries.empty(),
          "disabled plugin designer surface leaves registry");
    const DesignerSurfaceRegistry dup_registry =
        BuildDesignerSurfaceRegistry({installed, installed});
    CHECK(dup_registry.entries.size() == 1 &&
              dup_registry.conflicts.size() == 1 &&
              Contains(dup_registry.conflicts[0], "example.drawlib"),
          "duplicate designer surface named conflict, first wins");
    // Run-config action context: qualified id distinguishes the
    // three configs sharing one entry class （宿主.取动作标识口径）.
    const RunConfigRegistry run_registry =
        BuildRunConfigRegistry({}, {installed});
    const auto configs =
        QueryRunConfigs(run_registry, "example.uidesign");
    CHECK(configs.size() == 3, "surface plugin run configs scoped");
    std::set<std::string> qualified_ids;
    for (const RunConfigEntry& config : configs) {
      const MenuActionContext context =
          RunConfigActionContext(config, "example.uidesign");
      qualified_ids.insert(context.qualified_id);
      CHECK(context.qualified_id ==
                    "example.drawlib/" + config.decl.id &&
                context.project_type == "example.uidesign",
            "run config context carries qualified id + project type");
    }
    CHECK(qualified_ids.size() == 3,
          "three run configs distinguishable by qualified id");
    // Wiring: app dispatch uses the registry + context helper, and
    // no longer passes an empty context for plugin run configs.
    const std::string app_source =
        ReadFile(tiehuxer_root / "src" / "app.cpp");
    CHECK(Contains(app_source, "FindDesignerSurface(") &&
              Contains(app_source, "OpenDrawnDesignerSurface(") &&
              Contains(app_source, "RunConfigActionContext("),
          "app dispatch wires designer surface + qualified context");
  }

  std::printf("plugin tests: %d checks, %d failures\n", checks, failures);
  return failures == 0 ? 0 : 1;
}
