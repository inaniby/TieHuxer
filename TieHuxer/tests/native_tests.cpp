// Native-tier contract tests (PluginKit migration phase 2):
// seven-service vocabulary/grants, effects/completion/toolchain
// result parsing, toolchain provider resolution, bridge per-call
// token strip/inject, async completion registry merge, and
// wiring assertions (single contract header, four families on
// CallFamily, self-written worker execution layer deleted).
// argv: <tiehuxer_root>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <set>
#include <string>
#include <vector>

#include "../src/core/plugin_exec.h"
#include "../src/core/plugin_native_contract.h"
#include "../src/pluginkit/bridge/call_token.h"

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
static std::string ReadFile(const fs::path& path) {
  std::ifstream in(path, std::ios::binary);
  return std::string(std::istreambuf_iterator<char>(in),
                     std::istreambuf_iterator<char>());
}

int main(int argc, char** argv) {
  if (argc < 2) {
    std::printf("usage: native_tests <root>\n");
    return 2;
  }
  const fs::path root = argv[1];

  // ---- vocabulary, grants, effects parse ----
  {
    std::set<std::string> services;
    for (const auto& entry : NativeHostServiceOps()) {
      services.insert(entry.service_id);
      CHECK(FindNativeHostServiceOp(entry.op) == &entry,
            "vocab op findable");
    }
    CHECK(services.size() == 7, "seven host services mapped");
    CHECK(NativeHostServiceOps().size() == 14, "fourteen host ops");
    CHECK(CheckNativeHostCallGrant(
              "project.info", {"tiehuxer.host.project"})
              .empty(),
          "granted op passes");
    CHECK(Contains(CheckNativeHostCallGrant("project.info", {}),
                   "未授予"),
          "ungranted op refused by name");
    CHECK(Contains(CheckNativeHostCallGrant("nope.op",
                                            {"tiehuxer.host.project"}),
                   "未知"),
          "unknown op refused by name");
    std::vector<NativeEffect> effects;
    Json result = Json::Object();
    CHECK(ParseNativeEffects(result, &effects).empty() &&
              effects.empty(),
          "no effects is empty list");
    const JsonParseResult parsed = ParseJson(
        "{\"effects\":[{\"type\":\"notify\",\"text\":\"t\"},"
        "{\"type\":\"write_text\",\"path\":\"a.txt\","
        "\"content\":\"c\"},"
        "{\"type\":\"replace_selection\",\"text\":\"r\"},"
        "{\"type\":\"request_delete\",\"path\":\"b.txt\"}]}");
    CHECK(parsed.ok &&
              ParseNativeEffects(parsed.value, &effects).empty() &&
              effects.size() == 4 && effects[1].path == "a.txt" &&
              effects[3].type == "request_delete",
          "four effect types parse");
    const JsonParseResult bad =
        ParseJson("{\"effects\":[{\"type\":\"explode\"}]}");
    CHECK(bad.ok && Contains(ParseNativeEffects(bad.value, &effects),
                             "未知"),
          "unknown effect refused by name");
    const JsonParseResult malformed =
        ParseJson("{\"effects\":[{\"type\":\"write_text\"}]}");
    CHECK(malformed.ok &&
              !ParseNativeEffects(malformed.value, &effects).empty(),
          "malformed effect refused");
  }

  // ---- completion/toolchain parse + resolution ----
  {
    std::vector<NativeCompletionCandidate> candidates;
    const JsonParseResult good = ParseJson(
        "{\"items\":[{\"label\":\"原生动态补全\",\"detail\":\"d\","
        "\"kind\":\"function\"},{\"label\":\"x\"}]}");
    CHECK(good.ok &&
              ParseNativeCompletionResult(good.value, &candidates)
                  .empty() &&
              candidates.size() == 2 &&
              candidates[0].kind == "function" &&
              candidates[1].insert_text.empty(),
          "completion result parses");
    const JsonParseResult bad_kind = ParseJson(
        "{\"items\":[{\"label\":\"x\",\"kind\":\"weird\"}]}");
    CHECK(bad_kind.ok &&
              Contains(ParseNativeCompletionResult(bad_kind.value,
                                                   &candidates),
                       "kind 未知"),
          "completion unknown kind refused by name");
    CHECK(!ParseNativeCompletionResult(Json::Object(), &candidates)
               .empty(),
          "completion missing items refused");
    NativeToolchainResult built;
    const JsonParseResult tc = ParseJson(
        "{\"ok\":true,\"message\":\"built\",\"output_path\":"
        "\"build/x/out.txt\",\"diagnostics\":[{\"file\":\"a.t\","
        "\"line\":2,\"severity\":\"警告\",\"message\":\"careful\"}],"
        "\"log\":[\"l1\"]}");
    CHECK(tc.ok && ParseNativeToolchainResult(tc.value, &built).empty() &&
              built.ok && built.output_path == "build/x/out.txt" &&
              built.diagnostics.size() == 1 &&
              built.diagnostics[0].line == 2 &&
              built.log_lines.size() == 1,
          "toolchain result parses");
    CHECK(!ParseNativeToolchainResult(Json::Object(), &built).empty(),
          "toolchain missing ok refused");
    const JsonParseResult bad_diag = ParseJson(
        "{\"ok\":false,\"diagnostics\":[{\"line\":1}]}");
    CHECK(bad_diag.ok &&
              !ParseNativeToolchainResult(bad_diag.value, &built).empty(),
          "toolchain diagnostic without message refused");
    NativeToolchainDeclRef provider;
    CHECK(ResolveNativeToolchain(
              {{"a.native", "Tc", "mytc", true, true}}, "mytc",
              &provider)
                  .empty() &&
              provider.plugin_id == "a.native",
          "toolchain provider resolves");
    CHECK(Contains(ResolveNativeToolchain(
                       {{"a.native", "Tc", "mytc", true, false}},
                       "mytc", &provider),
                   "未启用"),
          "disabled toolchain provider named");
    CHECK(Contains(ResolveNativeToolchain(
                       {{"a.native", "Tc", "mytc", true, true},
                        {"b.native", "Tc", "mytc", true, true}},
                       "mytc", &provider),
                   "多个"),
          "duplicate toolchain providers refused");
    CHECK(Contains(ResolveNativeToolchain({}, "mytc", &provider),
                   "不回退 aster"),
          "missing toolchain provider never falls back");
    CHECK(kNativeCompletionDeadlineMs == 300 &&
              kNativeToolchainDeadlineMs == 600000,
          "family deadlines pinned");
  }

  // ---- bridge per-call token strip/inject ----
  {
    namespace bridge = tiehuxer::bridge;
    std::string params =
        "{\"class_name\":\"A\",\"_tiehuxer_call_id\":\"abc123\","
        "\"settings\":{\"x\":1}}";
    CHECK(bridge::StripCallToken(&params) == "abc123",
          "token stripped from middle");
    CHECK(params == "{\"class_name\":\"A\",\"settings\":{\"x\":1}}",
          "legacy params byte-identical after strip");
    params = "{\"_tiehuxer_call_id\":\"t1\"}";
    CHECK(bridge::StripCallToken(&params) == "t1" && params == "{}",
          "sole token member stripped to empty object");
    params = "{\"a\":1,\"_tiehuxer_call_id\":\"t2\"}";
    CHECK(bridge::StripCallToken(&params) == "t2" &&
              params == "{\"a\":1}",
          "last token member stripped with comma");
    params = "{\"a\":{\"_tiehuxer_call_id\":\"nested\"},"
             "\"b\":\"_tiehuxer_call_id\"}";
    CHECK(bridge::StripCallToken(&params).empty() &&
              Contains(params, "nested"),
          "nested/string token lookalikes untouched");
    params = "{\"a\":1}";
    CHECK(bridge::StripCallToken(&params).empty() &&
              params == "{\"a\":1}",
          "absent token passes through");
    CHECK(bridge::InjectCallToken("{\"path\":\"a.txt\"}", "tok") ==
              "{\"_tiehuxer_call_id\":\"tok\",\"path\":\"a.txt\"}",
          "token injected as first member");
    CHECK(bridge::InjectCallToken("{}", "tok") ==
              "{\"_tiehuxer_call_id\":\"tok\"}",
          "token injected into empty object");
    CHECK(bridge::InjectCallToken("", "tok") ==
              "{\"_tiehuxer_call_id\":\"tok\"}",
          "token injected into empty params");
    CHECK(bridge::InjectCallToken(
              "{\"_tiehuxer_call_id\":\"spoof\",\"a\":1}", "real") ==
              "{\"_tiehuxer_call_id\":\"real\",\"a\":1}",
          "legacy-supplied token replaced, not spoofable");
    CHECK(bridge::InjectCallToken("{\"a\":1}", "") == "{\"a\":1}",
          "empty token injects nothing");
    // Round trip: host params -> strip -> legacy -> inject ->
    // host strips again and routes by the same token.
    std::string host_params =
        bridge::InjectCallToken("{\"prefix\":\"yu\"}", "deadbeef");
    const std::string token = bridge::StripCallToken(&host_params);
    CHECK(token == "deadbeef" && host_params == "{\"prefix\":\"yu\"}",
          "host/bridge token round trip");
  }

  // ---- async completion registry ----
  {
    CompletionRegistry registry;
    registry.RegisterSource(MakeStaticCompletionSource(
        "builtin", std::vector<std::string>{"tiecode"},
        std::vector<CompletionItem>{
            CompletionItem{"静态项", "", "", "keyword", "", 100}}));
    registry.RegisterSource(MakeAsyncDynamicCompletionSource(
        "example.native-hello", "native-hello",
        std::vector<std::string>{".t"},
        [](const CompletionQuery& query,
           std::function<void(DynamicCompletionOutcome)> deliver) {
          DynamicCompletionOutcome outcome;
          outcome.ok = query.prefix == "yu";
          if (outcome.ok) {
            outcome.items.push_back(CompletionItem{
                "原生动态补全", "", "", "function", "", 20000});
          } else {
            outcome.error = "无候选";
          }
          deliver(std::move(outcome));
        }));
    CompletionQuery query;
    query.prefix = "yu";
    query.file_path = "源代码/初始代码.t";
    query.deadline_ms = 300;
    bool delivered = false;
    CompletionResult merged;
    registry.QueryAllAsync(query, [&](CompletionResult result) {
      delivered = true;
      merged = std::move(result);
    });
    CHECK(delivered && merged.items.size() == 1 &&
              merged.items[0].label == "原生动态补全",
          "async registry merges native dynamic source");
    query.prefix = "zz";
    delivered = false;
    registry.QueryAllAsync(query, [&](CompletionResult result) {
      delivered = true;
      merged = std::move(result);
    });
    CHECK(delivered && merged.items.empty() &&
              merged.abstentions.size() == 1 &&
              Contains(merged.abstentions[0], "已弃权"),
          "async source abstention named");
    // Sync QueryAll over an async source abstains by name, never
    // blocks or silently drops.
    query.prefix = "yu";
    const CompletionResult sync = registry.QueryAll(query);
    CHECK(sync.abstentions.size() == 1 &&
              Contains(sync.abstentions[0], "异步源"),
          "sync query of async source abstains by name");
    // Extension filter: wrong file type is a silent skip.
    query.file_path = "notes.md";
    delivered = false;
    registry.QueryAllAsync(query, [&](CompletionResult result) {
      delivered = true;
      merged = std::move(result);
    });
    CHECK(delivered && merged.abstentions.empty(),
          "async source extension mismatch silent");
  }

  // ---- wiring assertions ----
  {
    CHECK(!fs::exists(root / "src" / "pluginkit" / "sdk" /
                      "tiehuxer_host_contract.h"),
          "duplicate seven-service contract deleted");
    CHECK(fs::exists(root / "src" / "pluginkit" / "sdk" /
                     "tiehuxer_contract.h"),
          "single contract header present");
    const std::string contract = ReadFile(
        root / "src" / "pluginkit" / "sdk" / "tiehuxer_contract.h");
    for (const char* id :
         {"tiehuxer.host.diagnostics", "tiehuxer.host.progress",
          "tiehuxer.host.workspace", "tiehuxer.host.complete",
          "tiehuxer.host.editor", "tiehuxer.host.designer",
          "tiehuxer.host.project", "_tiehuxer_call_id"}) {
      CHECK(Contains(contract, id), "contract carries service/token");
    }
    const std::string bridge =
        ReadFile(root / "src" / "pluginkit" / "bridge" / "bridge.cpp");
    CHECK(Contains(bridge, "tiehuxer_contract.bindings.h") &&
              !Contains(bridge, "tiehuxer_host_contract") &&
              Contains(bridge, "StripCallToken") &&
              Contains(bridge, "InjectCallToken") &&
              Contains(bridge, "contract::HostDiagnostics"),
          "bridge on unified contract with token protocol");
    // Converted packages carry legacy.so under resources/ (the
    // only extra files PluginKit installs); the bridge loads it
    // by fd on Android and joins the path manually because
    // File::Child takes a single name (2026-12-24 pk2 device
    // judgement: root legacy.so dropped, Child slash threw).
    CHECK(Contains(bridge, "\"resources/legacy.so\"") &&
              Contains(bridge, "ANDROID_DLEXT_USE_LIBRARY_FD") &&
              Contains(bridge, "bundle + \"/\" + kLegacyFileName") &&
              !Contains(bridge, "Child(kLegacyFileName)"),
          "bridge loads resources/legacy.so via fd, manual join");
    CHECK(!fs::exists(root / "src" / "core" / "plugin_native.cpp") &&
              !fs::exists(root / "src" / "core" / "plugin_native.h") &&
              !fs::exists(root / "src" / "native_worker" / "worker.c"),
          "self-written worker execution layer deleted");
    const std::string build = ReadFile(root / "tools" / "build-apk.sh");
    CHECK(!Contains(build, "libtiehuxer_worker.so") &&
              !Contains(build, "native_worker") &&
              Contains(build, "libtiehuxer_pluginkit_bridge.so"),
          "APK stages bridge, not self-written worker");
    const std::string cmake = ReadFile(root / "CMakeLists.txt");
    CHECK(Contains(cmake, "plugin_native_contract.cpp") &&
              Contains(cmake, "plugin_kit_legacy.cpp") &&
              !Contains(cmake, "\"${CMAKE_CURRENT_SOURCE_DIR}/src/core/"
                               "plugin_native.cpp\""),
          "contract/legacy cores in app sources");
    const std::string app = ReadFile(root / "src" / "app.cpp");
    for (const char* family :
         {"Family::MenuAction", "Family::Language",
          "Family::Toolchain", "Family::BuildTask"}) {
      CHECK(Contains(app, family), "app family dispatch on CallFamily");
    }
    CHECK(!Contains(app, "NativeWorkerManager") &&
              Contains(app, "MigrateInstalledLegacy"),
          "app has no worker pool, migration at startup");
    const std::string page = ReadFile(root / "src" / "plugin_page.cpp");
    CHECK(Contains(page, "ConvertAndInstallLegacy") &&
              Contains(page, "granted"),
          "plugin page legacy install converts with grants");
    // Enable repair must focus migration failure on the target
    // plugin: an unrelated broken legacy entry blocked enabling
    // a healthy converted plugin on device (2026-12-24 pk2).
    CHECK(Contains(page, "&summary, id)") &&
              Contains(ReadFile(root / "src" / "pluginkit_host.cpp"),
                       "focus_failed"),
          "enable migration failure scoped to target plugin");
    const std::string host = ReadFile(root / "src" / "pluginkit_host.cpp");
    CHECK(Contains(host, "InstallInspected(") &&
              Contains(host, "granted_services") &&
              Contains(host, "ProvideService<contract::Host"),
          "host provides seven services, granted install");
    // Stage-4 re-source wiring: declaration/settings/grants come
    // from tiehuxer.json snapshot + kit catalog/settings, not the
    // legacy registry; migration moves settings into the kit and
    // records the snapshot before cleanup may drop the entry.
    CHECK(Contains(host, "CatalogEntries") &&
              Contains(host, "EffectiveInstalled") &&
              Contains(host, "GetSettings") &&
              Contains(host, "SetSettingsAsync") &&
              Contains(host, "migrate_kit_state") &&
              Contains(host, "RecordSnapshot") &&
              !Contains(host, "Settings overrides stay registry-owned"),
          "kit declaration/settings/grants re-source wired");
    CHECK(Contains(app, "EffectiveInstalledPlugins") &&
              Contains(app, "BuildProjectTypeRegistryFromInstalled") &&
              Contains(app, "VerifyPluginActivation") &&
              !Contains(app, "manager.ListInstalled()") &&
              !Contains(app, "manager.FindInstalled("),
          "app registries/dispatch on effective installed list");
    CHECK(Contains(page, "GetKitSettings") &&
              Contains(page, "SetKitSetting") &&
              Contains(page, "GetPendingDeclaration"),
          "plugin page kit settings + declaration grant toggles");
    const std::string manifest = ReadFile(
        root.parent_path() / "plugin-sdk" / "native" /
        "example.native-hello" / "META-INF" / "program.json");
    CHECK(Contains(manifest, "\"engine\": \"native\"") &&
              Contains(manifest, "android-arm64-v8a") &&
              Contains(manifest, "worker_process"),
          "SDK example manifest declares native worker form");
    CHECK(fs::exists(root.parent_path() / "plugin-sdk" / "native" /
                     "example.native-hello.rmx") &&
              fs::exists(root.parent_path() / "plugin-sdk" / "native" /
                         "example.t-native-hello.rmx"),
          "legacy example packages present un-repackaged");
  }

  std::printf("native tests: %d checks, %d failures\n", checks, failures);
  return failures == 0 ? 0 : 1;
}
