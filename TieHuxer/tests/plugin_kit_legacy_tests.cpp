// Host tests for legacy native .rmx -> PluginKit conversion
// (migration phase 2): unpack validation, synthesized plugin.json,
// assembled directory package (bridge plugin.so + legacy.so +
// tiehuxer.json with original digest), verifier tamper checks, and
// installed-migration planning / failure retention / approval
// inheritance as pure logic.
#include <unistd.h>

#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include "../src/core/plugin_kit_legacy.h"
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

static std::string ManifestJson(const std::string& engine = "native",
                                int sdk = 7, int min_support = 3,
                                const std::string& modes = "[\"worker_process\"]",
                                const std::string& id = "example.native-hello") {
  return std::string(R"({
  "id": ")") + id + R"(",
  "name": "你好原生",
  "engine": ")" + engine + R"(",
  "versionCode": 3,
  "versionName": "1.2",
  "minSupport": )" + std::to_string(min_support) + R"(,
  "sdkVersion": )" + std::to_string(sdk) + R"(,
  "main": "plugin.so",
  "target": "android-arm64-v8a",
  "page_size": "any",
  "execution_modes": )" + modes + R"(,
  "services": ["tiehuxer.host.workspace", "tiehuxer.host.progress",
               "tiehuxer.host.editor"],
  "settings": [
    {"key": "greeting", "type": "string", "title_zh": "问候语",
     "default": "你好"},
    {"key": "level", "type": "enum", "title_zh": "等级",
     "options": ["low", "high"], "default": "low"}
  ],
  "extension": [
    {"point": "domain.menu", "class": "NativeHello",
     "ui": {"id": "hello", "title": "你好原生…", "order": 910}},
    {"point": "project.manager", "class": "NativeManager"},
    {"point": "project.buildTask", "class": "GenVersion",
     "build_task": {"id": "gen-version", "title": "生成版本号",
                    "anchor": "before_compile"}}
  ]
})";
}

static std::string ElfBytes(const std::string& tag) {
  std::string bytes("\x7f" "ELF", 4);
  bytes += tag;
  bytes.append(64, '\0');
  return bytes;
}

static std::vector<LegacyPackageFile> LegacyFiles(
    const std::string& manifest = ManifestJson()) {
  return {
      {"META-INF/program.json", manifest},
      {"plugin.so", ElfBytes("legacy-entry")},
      {"resources/icon.png", "PNGDATA"},
      {"resources/templates/a.txt", "template"},
  };
}

static LegacyConversionOptions Options() {
  LegacyConversionOptions options;
  options.bridge_plugin_so_path = "/placeholder/bridge.so";
  options.cpp_abi = "android-testabi-29-arm64-v8a-debug";
  return options;
}

static const LegacyPackageFile* Find(
    const std::vector<LegacyPackageFile>& files, const std::string& path) {
  for (const auto& file : files) {
    if (file.relative_path == path) return &file;
  }
  return nullptr;
}

static bool WriteFile(const fs::path& path, const std::string& content) {
  std::error_code ec;
  fs::create_directories(path.parent_path(), ec);
  std::ofstream out(path, std::ios::binary | std::ios::trunc);
  out << content;
  return static_cast<bool>(out);
}

static std::string ReadFile(const fs::path& path) {
  std::ifstream in(path, std::ios::binary);
  std::ostringstream buffer;
  buffer << in.rdbuf();
  return buffer.str();
}

static InstalledPlugin Installed(const std::string& id,
                                 const std::string& manifest_json) {
  InstalledPlugin plugin;
  ManifestParseResult parsed = ParseManifest(manifest_json);
  plugin.manifest = parsed.manifest;
  plugin.manifest.id = id;
  plugin.payload_digest = std::string(64, 'a');
  plugin.contract_fingerprint = std::string(64, 'b');
  plugin.execution_mode = "worker_process";
  plugin.package_dir = "/programs/" + id + "/package";
  plugin.enabled = true;
  return plugin;
}

int main() {
  const std::string bridge = ElfBytes("bridge-entry");

  // Digest: independent composition of the inspect algorithm,
  // order-independent, duplicate/unsafe refused.
  {
    auto files = LegacyFiles();
    Sha256 digest;
    digest.Update(std::string("tiehuxer-plugin-payload\n"));
    std::vector<LegacyPackageFile> sorted = files;
    std::sort(sorted.begin(), sorted.end(),
              [](const LegacyPackageFile& a, const LegacyPackageFile& b) {
                return a.relative_path < b.relative_path;
              });
    for (const auto& file : sorted) {
      digest.Update(file.relative_path);
      digest.Update(std::string(1, '\0'));
      digest.Update(std::to_string(file.content.size()));
      digest.Update(std::string(1, '\0'));
      digest.Update(file.content);
      digest.Update(std::string(1, '\0'));
    }
    CHECK(ComputeLegacyPayloadDigest(files) == digest.FinalHex(),
          "digest matches inspect algorithm composition");
    std::reverse(files.begin(), files.end());
    CHECK(ComputeLegacyPayloadDigest(files) ==
              ComputeLegacyPayloadDigest(LegacyFiles()),
          "digest order independent");
    auto dup = LegacyFiles();
    dup.push_back(dup.front());
    CHECK(ComputeLegacyPayloadDigest(dup).empty(), "duplicate path no digest");
    CHECK(ComputeLegacyPayloadDigest({{"../evil", "x"}}).empty(),
          "unsafe path no digest");
    CHECK(IsPayloadDigestHex(std::string(64, 'a')) &&
              !IsPayloadDigestHex(std::string(64, 'A')) &&
              !IsPayloadDigestHex("abc"),
          "digest hex shape");
  }

  // Prepare: assembled package shape and provenance.
  LegacyConversionResult prepared;
  {
    prepared = PrepareLegacyConversion(LegacyFiles(), bridge, Options());
    CHECK(prepared.ok, "legacy prepare ok");
    CHECK(prepared.errors.empty(), "legacy prepare no errors");
    CHECK(prepared.original_digest ==
              ComputeLegacyPayloadDigest(LegacyFiles()),
          "original digest recorded");
    CHECK(IsPayloadDigestHex(prepared.converted_digest),
          "converted digest shape");
    const auto& files = prepared.converted_files;
    CHECK(Find(files, "plugin.json") != nullptr, "plugin.json assembled");
    CHECK(Find(files, "plugin.so") != nullptr &&
              Find(files, "plugin.so")->content == bridge,
          "bridge copied as plugin.so");
    CHECK(Find(files, "resources/legacy.so") != nullptr &&
              Find(files, "resources/legacy.so")->content == ElfBytes("legacy-entry"),
          "original entry renamed legacy.so verbatim");
    CHECK(Find(files, "resources/tiehuxer.json") != nullptr, "tiehuxer.json assembled");
    CHECK(Find(files, "META-INF/program.json") == nullptr,
          "program.json not carried");
    CHECK(Find(files, "resources/legacy-files/resources/icon.png") != nullptr &&
              Find(files, "resources/legacy-files/resources/templates/a.txt") != nullptr,
          "resources carried verbatim");
    CHECK(std::is_sorted(files.begin(), files.end(),
                         [](const LegacyPackageFile& a,
                            const LegacyPackageFile& b) {
                           return a.relative_path < b.relative_path;
                         }),
          "converted files sorted");
    const Json* ext = prepared.plugin_json.Find("extensions");
    CHECK(ext != nullptr && ext->array.size() == 4,
          "bridge four family factories declared");
    const Json* modes = prepared.plugin_json.Find("execution_modes");
    CHECK(modes != nullptr && modes->array.size() == 1 &&
              modes->array[0].str == "worker_process",
          "worker mode in plugin.json");
    LegacyProvenance provenance;
    CHECK(ParseLegacyTieHuxerJson(
              Find(files, "resources/tiehuxer.json")->content, &provenance)
              .empty(),
          "tiehuxer.json parses");
    CHECK(provenance.original_digest == prepared.original_digest,
          "provenance binds original digest");
    CHECK(provenance.plugin_id == "example.native-hello" &&
              provenance.sdk_version == 7 &&
              provenance.original_main == "plugin.so",
          "provenance fields");
    CHECK(provenance.manifest.extensions.size() == 3,
          "declaration snapshot keeps all points");
    std::string digest_out;
    CHECK(VerifyConvertedLegacyFiles(files, prepared.original_digest,
                                     nullptr, &digest_out)
              .empty(),
          "verifier passes assembled package");
    CHECK(digest_out == prepared.converted_digest,
          "verifier recomputes converted digest");
    CHECK(!VerifyConvertedLegacyFiles(files, std::string(64, 'c'), nullptr,
                                      nullptr)
               .empty(),
          "verifier refuses wrong expected digest");
  }

  // Prepare refusals, each named and output-free.
  {
    auto refuse = [&](std::vector<LegacyPackageFile> files,
                      const std::string& bridge_bytes,
                      const LegacyConversionOptions& options,
                      const char* msg) {
      auto result = PrepareLegacyConversion(files, bridge_bytes, options);
      CHECK(!result.ok && !result.errors.empty() &&
                result.converted_files.empty(),
            msg);
    };
    refuse(LegacyFiles(ManifestJson("script")), bridge, Options(),
           "script tier refused");
    refuse(LegacyFiles(ManifestJson("native", 8)), bridge, Options(),
           "sdk8 kit-native refused");
    refuse(LegacyFiles(ManifestJson("native", 7, 2)), bridge, Options(),
           "minSupport 2 refused");
    refuse({{"plugin.so", ElfBytes("x")}}, bridge, Options(),
           "missing manifest refused");
    auto no_entry = LegacyFiles();
    no_entry.erase(no_entry.begin() + 1);
    refuse(no_entry, bridge, Options(), "missing entry refused");
    auto not_elf = LegacyFiles();
    not_elf[1].content = "not an elf";
    refuse(not_elf, bridge, Options(), "non-ELF entry refused");
    // Root plugin.json/legacy.so in the original are carried
    // under resources/legacy-files/, never shadowing the
    // synthesized package members.
    auto collision = LegacyFiles();
    collision.push_back({"plugin.json", "{}"});
    collision.push_back({"legacy.so", ElfBytes("other")});
    auto carried = PrepareLegacyConversion(collision, bridge, Options());
    CHECK(carried.ok &&
              Find(carried.converted_files,
                   "resources/legacy-files/plugin.json") != nullptr &&
              Find(carried.converted_files,
                   "resources/legacy-files/legacy.so") != nullptr,
          "root collisions carried under legacy-files");
    refuse(LegacyFiles(), "", Options(), "empty bridge refused");
    refuse(LegacyFiles(), ElfBytes("legacy-entry"), Options(),
           "bridge identical to legacy refused");
    auto bad_target = Options();
    bad_target.target = "android-x86_64";
    refuse(LegacyFiles(), bridge, bad_target, "target mismatch refused");
    auto no_abi = Options();
    no_abi.cpp_abi.clear();
    refuse(LegacyFiles(), bridge, no_abi, "empty cpp_abi refused");
    auto wrong_id = Options();
    wrong_id.expected_plugin_id = "example.other";
    refuse(LegacyFiles(), bridge, wrong_id, "expected id mismatch refused");
    auto wrong_digest = Options();
    wrong_digest.expected_original_digest = std::string(64, 'd');
    refuse(LegacyFiles(), bridge, wrong_digest,
           "expected digest mismatch refused");
    auto dup = LegacyFiles();
    dup.push_back({"resources/icon.png", "again"});
    refuse(dup, bridge, Options(), "duplicate file refused");
    auto unsafe = LegacyFiles();
    unsafe.push_back({"../evil.txt", "x"});
    refuse(unsafe, bridge, Options(), "unsafe path refused");
    // in_process declaration: converts, forced to worker, warned.
    auto in_process = PrepareLegacyConversion(
        LegacyFiles(ManifestJson("native", 7, 3, "[\"in_process\"]")), bridge,
        Options());
    CHECK(in_process.ok && !in_process.warnings.empty(),
          "in_process converts with warning");
    const Json* modes = in_process.plugin_json.Find("execution_modes");
    CHECK(modes != nullptr && modes->array.size() == 1 &&
              modes->array[0].str == "worker_process",
          "in_process forced to worker");
    // Entry in a subdirectory still lands as root legacy.so.
    std::string sub_manifest = ManifestJson();
    const std::size_t main_at = sub_manifest.find("\"plugin.so\"");
    sub_manifest.replace(main_at, std::string("\"plugin.so\"").size(),
                         "\"lib/entry.so\"");
    auto sub_files = LegacyFiles(sub_manifest);
    sub_files[1].relative_path = "lib/entry.so";
    auto sub = PrepareLegacyConversion(sub_files, bridge, Options());
    CHECK(sub.ok && Find(sub.converted_files, "resources/legacy.so") != nullptr &&
              Find(sub.converted_files, "lib/entry.so") == nullptr,
          "subdirectory entry renamed to resources/legacy.so");
  }

  // Verifier tamper checks (old package FAIL / new package PASS).
  {
    auto tamper = [&](std::vector<LegacyPackageFile> files, const char* msg) {
      CHECK(!VerifyConvertedLegacyFiles(files, prepared.original_digest,
                                        nullptr, nullptr)
                 .empty(),
            msg);
    };
    auto files = prepared.converted_files;
    for (auto& file : files) {
      if (file.relative_path == "resources/tiehuxer.json") {
        const std::size_t at = file.content.find(prepared.original_digest);
        file.content[at] = file.content[at] == 'a' ? 'b' : 'a';
      }
    }
    tamper(files, "tampered original digest fails verifier");
    files = prepared.converted_files;
    files.erase(std::remove_if(files.begin(), files.end(),
                               [](const LegacyPackageFile& f) {
                                 return f.relative_path == "resources/legacy.so";
                               }),
                files.end());
    tamper(files, "missing legacy.so fails verifier");
    files = prepared.converted_files;
    files.push_back({"META-INF/program.json", "{}"});
    tamper(files, "stale program.json fails verifier");
    files = prepared.converted_files;
    for (auto& file : files) {
      if (file.relative_path == "plugin.so") {
        file.content = Find(files, "resources/legacy.so")->content;
      }
    }
    tamper(files, "bridge replaced by legacy fails verifier");
    files = prepared.converted_files;
    for (auto& file : files) {
      if (file.relative_path == "plugin.json") {
        JsonParseResult parsed = ParseJson(file.content);
        Json root = parsed.value;
        Json ext = *root.Find("extensions");
        ext.array.pop_back();
        root.Set("extensions", ext);
        file.content = SerializeJson(root);
      }
    }
    tamper(files, "dropped factory fails verifier");
    CHECK(ParseLegacyTieHuxerJson("{}", nullptr) != "",
          "empty tiehuxer.json refused");
    LegacyProvenance provenance;
    CHECK(!ParseLegacyTieHuxerJson("not json", &provenance).empty(),
          "garbage tiehuxer.json refused");
  }

  // Filesystem conversion: directory form, bundle form, refusals.
  {
    const fs::path root = fs::temp_directory_path() /
        ("tiehuxer-kit-legacy-tests-" + std::to_string(::getpid()));
    std::error_code ec;
    fs::remove_all(root, ec);
    const fs::path src = root / "src";
    for (const auto& file : LegacyFiles()) {
      WriteFile(src / file.relative_path, file.content);
    }
    const fs::path bridge_path = root / "bridge.so";
    WriteFile(bridge_path, bridge);
    LegacyConversionOptions options = Options();
    options.bridge_plugin_so_path = bridge_path.string();

    const fs::path out = root / "converted";
    auto converted = ConvertLegacyNativePackage(src.string(), out.string(),
                                                options);
    CHECK(converted.ok, "directory conversion ok");
    CHECK(ReadFile(out / "plugin.so") == bridge, "bridge on disk");
    CHECK(ReadFile(out / "resources/legacy.so") == ElfBytes("legacy-entry"),
          "legacy.so on disk");
    CHECK(fs::exists(out / "plugin.json") &&
              fs::exists(out / "resources/tiehuxer.json") &&
              fs::exists(out / "resources/legacy-files/resources/icon.png"),
          "directory package complete");
    CHECK((fs::status(out / "resources/legacy.so").permissions() &
           fs::perms::owner_exec) != fs::perms::none,
          "legacy.so executable");
    CHECK(ReadFile(src / "plugin.so") == ElfBytes("legacy-entry") &&
              !fs::exists(src / "plugin.json"),
          "source untouched");
    CHECK(VerifyConvertedLegacyPackageDir(out.string(),
                                          converted.original_digest,
                                          nullptr, nullptr)
              .empty(),
          "directory verifier passes");
    CHECK(!ConvertLegacyNativePackage(src.string(), out.string(), options)
               .ok,
          "non-empty output refused");
    CHECK(ConvertLegacyNativePackage(
              src.string(), (root / "slash-out").string() + "/", options)
              .ok,
          "trailing-slash output accepted");
    CHECK(fs::exists(root / "slash-out" / "resources/legacy.so") &&
              !fs::exists(root / "slash-out" / ".staging"),
          "staging sibling not inside output");
    const fs::path empty_out = root / "empty-out";
    fs::create_directories(empty_out);
    CHECK(ConvertLegacyNativePackage(src.string(), empty_out.string(),
                                     options)
              .ok,
          "existing empty output accepted");
    auto missing_bridge = options;
    missing_bridge.bridge_plugin_so_path = (root / "nope.so").string();
    const fs::path no_out = root / "no-out";
    CHECK(!ConvertLegacyNativePackage(src.string(), no_out.string(),
                                      missing_bridge)
               .ok &&
              !fs::exists(no_out),
          "missing bridge fails closed, no output");
    CHECK(!ConvertLegacyNativePackage(src.string(),
                                      (src / "inside").string(), options)
               .ok,
          "output inside source refused");
    CHECK(!ConvertLegacyNativePackage((root / "absent.rmx").string(),
                                      (root / "x").string(), options)
               .ok,
          "absent source refused");

    // Symlink in source directory refused.
    const fs::path link_src = root / "link-src";
    for (const auto& file : LegacyFiles()) {
      WriteFile(link_src / file.relative_path, file.content);
    }
    fs::create_symlink(bridge_path, link_src / "link.so", ec);
    CHECK(!ConvertLegacyNativePackage(link_src.string(),
                                      (root / "link-out").string(), options)
               .ok,
          "symlink source refused");

    // Bundle form, with and without a shared top folder: same
    // original digest as the directory form.
    for (const std::string prefix : {"", "pkg/"}) {
      std::vector<std::pair<std::string, std::string>> entries;
      for (const auto& file : LegacyFiles()) {
        entries.push_back({prefix + file.relative_path, file.content});
      }
      const fs::path bundle =
          root / (prefix.empty() ? "plain.rmx" : "wrapped.rmx");
      std::string zip_error;
      CHECK(tiehuxer::core::WriteZipArchive(bundle.string(), entries,
                                            &zip_error),
            "bundle written");
      const fs::path bundle_out =
          root / (prefix.empty() ? "plain-out" : "wrapped-out");
      auto from_bundle = ConvertLegacyNativePackage(
          bundle.string(), bundle_out.string(), options);
      CHECK(from_bundle.ok, "bundle conversion ok");
      CHECK(from_bundle.original_digest == converted.original_digest,
            "bundle and directory digest alike");
    }
    const fs::path corrupt = root / "corrupt.rmx";
    WriteFile(corrupt, "this is not a zip bundle at all........");
    CHECK(!ConvertLegacyNativePackage(corrupt.string(),
                                      (root / "corrupt-out").string(),
                                      options)
               .ok,
          "corrupt bundle refused");
    fs::remove_all(root, ec);
  }

  // Installed migration plan: classification, blockers, inheritance.
  {
    std::vector<InstalledPlugin> installed;
    auto legacy = Installed("example.native-hello", ManifestJson());
    legacy.granted_services = {"tiehuxer.host.workspace",
                               "tiehuxer.host.editor"};
    legacy.settings_overrides = Json::Object();
    legacy.settings_overrides.Set("greeting", Json::String("您好"));
    legacy.settings_revision = 5;
    legacy.execution_mode = "in_process";
    installed.push_back(legacy);
    installed.push_back(Installed("example.script", ManifestJson("script")));
    auto builtin = Installed("example.builtin", ManifestJson());
    builtin.builtin = true;
    installed.push_back(builtin);
    installed.push_back(
        Installed("example.kit", ManifestJson("native", 8)));
    installed.push_back(
        Installed("example.done", ManifestJson("native", 7, 3,
                                              "[\"worker_process\"]",
                                              "example.done")));
    auto bad_grant = Installed("example.bad-grant",
                               ManifestJson("native", 7, 3,
                                            "[\"worker_process\"]",
                                            "example.bad-grant"));
    bad_grant.granted_services = {"tiehuxer.host.designer"};
    installed.push_back(bad_grant);
    auto bad_setting = Installed("example.bad-setting",
                                 ManifestJson("native", 7, 3,
                                              "[\"worker_process\"]",
                                              "example.bad-setting"));
    bad_setting.settings_overrides = Json::Object();
    bad_setting.settings_overrides.Set("nope", Json::Int(1));
    installed.push_back(bad_setting);
    auto bad_digest = Installed("example.bad-digest",
                                ManifestJson("native", 7, 3,
                                             "[\"worker_process\"]",
                                             "example.bad-digest"));
    bad_digest.payload_digest = "xyz";
    installed.push_back(bad_digest);
    installed.push_back(Installed("example.dup",
                                  ManifestJson("native", 7, 3,
                                               "[\"worker_process\"]",
                                               "example.dup")));
    installed.push_back(Installed("example.dup",
                                  ManifestJson("native", 7, 3,
                                               "[\"worker_process\"]",
                                               "example.dup")));

    auto plan = PlanInstalledLegacyMigration(
        installed, {"example.done"}, "/staging/kit-legacy");
    CHECK(plan.convert_count == 1, "plan convert count");
    CHECK(plan.skip_count == 4, "plan skip count");
    CHECK(plan.blocked_count == 5, "plan blocked count");
    CHECK(std::is_sorted(plan.items.begin(), plan.items.end(),
                         [](const LegacyMigrationItem& a,
                            const LegacyMigrationItem& b) {
                           return a.plugin_id < b.plugin_id;
                         }),
          "plan sorted by id");
    const LegacyMigrationItem* convert_item = nullptr;
    for (const auto& item : plan.items) {
      if (item.action == LegacyMigrationAction::Convert) {
        convert_item = &item;
      }
      if (item.action == LegacyMigrationAction::Blocked) {
        CHECK(!item.reason.empty(), "blocked item named");
      }
    }
    CHECK(convert_item != nullptr &&
              convert_item->plugin_id == "example.native-hello",
          "legacy item converts");
    CHECK(convert_item->staging_output_dir ==
              "/staging/kit-legacy/example.native-hello.converted",
          "staging path planned");
    CHECK(convert_item->kit_services.size() == 2 &&
              convert_item->enabled &&
              convert_item->settings_revision == 5 &&
              convert_item->execution_mode == "worker_process" &&
              !convert_item->warnings.empty(),
          "approval state inherited, in_process warned");
    CHECK(PlanInstalledLegacyMigration(installed, {}, "").blocked_count > 0,
          "empty staging root blocks");

    // Already-converted collection binds to the registry digest.
    LegacyProvenance matching;
    matching.plugin_id = "example.done";
    matching.original_digest = std::string(64, 'a');
    LegacyProvenance stale;
    stale.plugin_id = "example.native-hello";
    stale.original_digest = std::string(64, 'c');
    auto already =
        CollectAlreadyConvertedLegacyIds(installed, {matching, stale});
    CHECK(already.size() == 1 && already[0] == "example.done",
          "only digest-matching provenance counts as converted");
    LegacyProvenance conflicting = matching;
    conflicting.original_digest = std::string(64, 'e');
    CHECK(CollectAlreadyConvertedLegacyIds(installed,
                                           {matching, conflicting})
              .empty(),
          "conflicting provenance does not count");

    // Outcome decisions (stage-4 cleanup): commit + drop the legacy
    // registry entry/package only on exactly one ok outcome with a
    // well-formed converted digest AND the PluginKit package
    // verified present after install; everything else retains
    // legacy for rollback. Script/component/builtin/sdk>7 and
    // blocked items never clean up, even with an ok outcome.
    auto decide_for = [&](const std::string& id,
                          std::vector<LegacyMigrationOutcome> outcomes) {
      auto decisions = DecideLegacyMigrationOutcomes(plan, outcomes);
      for (const auto& decision : decisions) {
        if (decision.plugin_id == id) return decision;
      }
      return LegacyMigrationDecision{};
    };
    auto ok_outcome = [](const std::string& id, bool kit_present) {
      LegacyMigrationOutcome outcome;
      outcome.plugin_id = id;
      outcome.converted_ok = true;
      outcome.converted_digest = std::string(64, 'f');
      outcome.kit_package_present = kit_present;
      return outcome;
    };
    {
      const auto decision =
          decide_for("example.native-hello",
                     {ok_outcome("example.native-hello", true)});
      CHECK(decision.kind ==
                    LegacyMigrationDecisionKind::CommitConverted &&
                !decision.retain_legacy_registry &&
                !decision.retain_legacy_package,
            "converted + kit present commits and cleans legacy");
    }
    {
      const auto decision =
          decide_for("example.native-hello",
                     {ok_outcome("example.native-hello", false)});
      CHECK(decision.kind == LegacyMigrationDecisionKind::RetainLegacy &&
                decision.retain_legacy_registry &&
                decision.retain_legacy_package,
            "converted but kit not verified present retains legacy");
    }
    CHECK(decide_for("example.native-hello",
                     {{"example.native-hello", false, "", "桥缺失"}})
                  .kind == LegacyMigrationDecisionKind::RetainLegacy,
          "failed outcome retains legacy");
    CHECK(decide_for("example.native-hello", {}).kind ==
              LegacyMigrationDecisionKind::RetainLegacy,
          "missing outcome retains legacy");
    CHECK(decide_for("example.native-hello",
                     {ok_outcome("example.native-hello", true),
                      ok_outcome("example.native-hello", true)})
                  .kind == LegacyMigrationDecisionKind::RetainLegacy,
          "duplicate outcome retains legacy");
    {
      LegacyMigrationOutcome malformed =
          ok_outcome("example.native-hello", true);
      malformed.converted_digest = "short";
      CHECK(decide_for("example.native-hello", {malformed}).kind ==
                LegacyMigrationDecisionKind::RetainLegacy,
            "malformed converted digest retains legacy");
    }
    // Already-converted (verified provenance) cleans up only with
    // the kit-presence outcome the host re-verifies each launch.
    {
      const auto decision =
          decide_for("example.done", {ok_outcome("example.done", true)});
      CHECK(decision.kind ==
                    LegacyMigrationDecisionKind::CommitConverted &&
                !decision.retain_legacy_registry &&
                !decision.retain_legacy_package,
            "already converted + kit present cleans legacy");
      CHECK(decide_for("example.done", {}).retain_legacy_registry,
            "already converted without kit outcome retains legacy");
    }
    {
      // Duplicate registry id: even already-converted + kit
      // present retains legacy (ambiguous which entry it replaces).
      LegacyMigrationPlan dup_plan;
      LegacyMigrationItem dup_item;
      dup_item.plugin_id = "example.dup-done";
      dup_item.action = LegacyMigrationAction::SkipAlreadyConverted;
      dup_plan.items = {dup_item, dup_item};
      const auto decisions = DecideLegacyMigrationOutcomes(
          dup_plan, {ok_outcome("example.dup-done", true)});
      CHECK(decisions.size() == 2 &&
                decisions[0].retain_legacy_registry &&
                decisions[1].retain_legacy_registry,
            "duplicate id retains legacy even when converted");
    }
    for (const char* id :
         {"example.script", "example.builtin", "example.kit",
          "example.bad-grant"}) {
      const auto decision = decide_for(id, {ok_outcome(id, true)});
      CHECK(decision.kind == LegacyMigrationDecisionKind::RetainLegacy &&
                decision.retain_legacy_registry &&
                decision.retain_legacy_package,
            "non-legacy/blocked item never cleans up");
    }

    // Approval inheritance binding against a real conversion.
    LegacyMigrationItem item;
    item.plugin_id = prepared.manifest.id;
    item.action = LegacyMigrationAction::Convert;
    item.original_digest = prepared.original_digest;
    item.contract_fingerprint = prepared.contract_fingerprint;
    item.granted_services = {"tiehuxer.host.editor"};
    item.enabled = true;
    item.settings_overrides = Json::Object();
    item.settings_overrides.Set("level", Json::String("high"));
    item.settings_revision = 2;
    auto approval = BuildInheritedKitApproval(item, prepared);
    CHECK(approval.ok && approval.kit_services.size() == 1 &&
              approval.enabled && approval.settings_revision == 2 &&
              approval.converted_digest == prepared.converted_digest,
          "inherited approval carries state");
    LegacyConversionResult tampered = prepared;
    tampered.original_digest = std::string(64, '9');
    CHECK(!BuildInheritedKitApproval(item, tampered).ok,
          "digest mismatch blocks inheritance");
    item.action = LegacyMigrationAction::Blocked;
    item.reason = "blocked";
    CHECK(!BuildInheritedKitApproval(item, prepared).ok,
          "blocked item cannot inherit approval");
  }

  std::printf("plugin_kit_legacy: %d checks, %d failures\n", checks,
              failures);
  return failures == 0 ? 0 : 1;
}
