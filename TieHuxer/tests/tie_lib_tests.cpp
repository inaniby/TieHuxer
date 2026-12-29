// Host-side 绳包 (.tlb) tests: manifest parsing, install/conflict/
// rename/uninstall, project link/enable/disable, build-list filter.
// Fixtures are stored-entry ZIPs written by the minimal writer below
// (the original .tlb shape: root lib.json + 源代码/*.t).
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <utility>
#include <vector>

#include "../src/core/tie_lib.h"
#include "../src/core/zip_import.h"

using namespace tiehuxer::core;
namespace fs = std::filesystem;

static int failures = 0;
static int checks = 0;
#define CHECK(cond, msg)                                        \
  do {                                                          \
    ++checks;                                                   \
    if (!(cond)) {                                              \
      ++failures;                                               \
      std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, msg);  \
    }                                                           \
  } while (0)

namespace {

std::uint32_t Crc32(const std::string& data) {
  std::uint32_t crc = 0xFFFFFFFFu;
  for (unsigned char byte : data) {
    crc ^= byte;
    for (int k = 0; k < 8; ++k) {
      crc = (crc & 1) ? 0xEDB88320u ^ (crc >> 1) : crc >> 1;
    }
  }
  return crc ^ 0xFFFFFFFFu;
}

struct FixtureEntry {
  std::string name;
  std::string data;
  std::uint32_t external_attr = 0;
  bool corrupt_crc = false;
};

void WriteZip(const fs::path& path, const std::vector<FixtureEntry>& entries) {
  std::string zip;
  std::string central;
  auto put16 = [](std::string& out, std::uint16_t v) {
    out.push_back(static_cast<char>(v & 0xFF));
    out.push_back(static_cast<char>(v >> 8));
  };
  auto put32 = [&put16](std::string& out, std::uint32_t v) {
    put16(out, static_cast<std::uint16_t>(v & 0xFFFF));
    put16(out, static_cast<std::uint16_t>(v >> 16));
  };
  for (const auto& item : entries) {
    const std::uint32_t crc =
        Crc32(item.data) ^ (item.corrupt_crc ? 0xFFu : 0u);
    const std::uint32_t size = static_cast<std::uint32_t>(item.data.size());
    const std::uint32_t offset = static_cast<std::uint32_t>(zip.size());
    put32(zip, 0x04034b50); put16(zip, 20); put16(zip, 0x0800);
    put16(zip, 0); put16(zip, 0); put16(zip, 0);
    put32(zip, crc); put32(zip, size); put32(zip, size);
    put16(zip, static_cast<std::uint16_t>(item.name.size())); put16(zip, 0);
    zip += item.name;
    zip += item.data;
    put32(central, 0x02014b50); put16(central, 20); put16(central, 20);
    put16(central, 0x0800); put16(central, 0); put16(central, 0);
    put16(central, 0); put32(central, crc); put32(central, size);
    put32(central, size);
    put16(central, static_cast<std::uint16_t>(item.name.size()));
    put16(central, 0); put16(central, 0); put16(central, 0); put16(central, 0);
    put32(central, item.external_attr); put32(central, offset);
    central += item.name;
  }
  const std::uint32_t central_at = static_cast<std::uint32_t>(zip.size());
  zip += central;
  put32(zip, 0x06054b50); put16(zip, 0); put16(zip, 0);
  put16(zip, static_cast<std::uint16_t>(entries.size()));
  put16(zip, static_cast<std::uint16_t>(entries.size()));
  put32(zip, static_cast<std::uint32_t>(central.size()));
  put32(zip, central_at); put16(zip, 0);
  fs::create_directories(path.parent_path());
  std::ofstream out(path, std::ios::binary | std::ios::trunc);
  out << zip;
}

std::string LibJson(const std::string& name, const std::string& version) {
  return "{\"name\":\"" + name + "\",\"description\":\"演示绳包\","
         "\"version\":\"" + version + "\",\"author\":\"测试\",\"contact\":\"\"}";
}

void WriteTlb(const fs::path& path, const std::string& name,
              const std::string& version) {
  WriteZip(path,
           {{"lib.json", LibJson(name, version)},
            {"源代码/演示_工具.t",
             "包名 演示\n类 演示工具\n结束 类\n"},
            {"源代码/演示_数据.t", "包名 演示\n类 演示数据\n结束 类\n"},
            {"依赖库/demo.jar", "jar-bytes"}});
}

void WriteText(const fs::path& path, const std::string& text) {
  std::error_code ec;
  fs::create_directories(path.parent_path(), ec);
  std::ofstream out(path, std::ios::binary | std::ios::trunc);
  out << text;
}

std::string ReadText(const fs::path& path) {
  std::ifstream in(path, std::ios::binary);
  std::string text((std::istreambuf_iterator<char>(in)),
                   std::istreambuf_iterator<char>());
  return text;
}

}  // namespace

int main() {
  const fs::path root = fs::temp_directory_path() / "tiehuxer-tie-lib-tests";
  std::error_code ec;
  fs::remove_all(root, ec);
  fs::create_directories(root);
  const std::string storage = (root / "storage").string();
  TieLibManager manager(storage);
  std::string error;

  // Manifest parsing (original field set, research/TIE-LIB-TLB.md §1).
  TieLibManifest manifest;
  CHECK(ParseTieLibManifest(
            "{\"name\":\"安卓基本库\",\"description\":\"安卓基本库-v4.7.0\","
            "\"project\":\"cn.tiecode.android\",\"version\":\"4.7.0-beta2\","
            "\"author\":\"IPE项目联合成员\",\"contact\":\"qiplat@foxmail.com\"}",
            &manifest, &error) &&
            manifest.project == "cn.tiecode.android" &&
            manifest.version == "4.7.0-beta2",
        "android basic lib manifest parses");
  CHECK(ParseTieLibManifest(LibJson("Linux基本库", "1.0.0-alpha9"), &manifest,
                            &error) &&
            manifest.project.empty(),
        "project field optional");
  CHECK(!ParseTieLibManifest("{\"version\":\"1\"}", &manifest, &error),
        "missing name rejected");
  CHECK(!ParseTieLibManifest("{\"name\":\"a/b\"}", &manifest, &error),
        "path separator name rejected");
  CHECK(!ParseTieLibManifest("{\"name\":\"x\",\"version\":3}", &manifest,
                             &error),
        "non-string version rejected");
  CHECK(!ParseTieLibManifest("not json", &manifest, &error),
        "garbage manifest rejected");
  CHECK(ParseTieLibManifest(
            "{\"name\":\"x\",\"future_field\":[1,2]}", &manifest, &error),
        "unknown field ignored");
  CHECK(IsValidTieLibName("演示绳包") && !IsValidTieLibName("") &&
            !IsValidTieLibName(".hidden") && !IsValidTieLibName("a\\b"),
        "name validation");

  // Builtin libraries: three basic libs + HUI rope (opt-in).
  CHECK(BuiltinTieLibs().size() == 4, "four builtin libs");
  CHECK(BuiltinTieLibs()[0].payload_included &&
            BuiltinTieLibs()[0].manifest.name == "安卓基本库",
        "android basic lib payload-included");
  CHECK(!BuiltinTieLibs()[1].payload_included &&
            BuiltinTieLibs()[1].manifest.name == "Linux基本库" &&
            BuiltinTieLibs()[1].manifest.version == "1.0.0-alpha9",
        "linux basic lib not in payload, original version");
  CHECK(IsBuiltinBasicLibName("网页基本库") &&
            IsBuiltinBasicLibName("HuxerUI基本库") &&
            IsHuiLibName("HuxerUI基本库") &&
            !IsHuiLibName("安卓基本库") &&
            !IsBuiltinBasicLibName("演示绳包"),
        "builtin name set");
  CHECK(BuiltinTieLibs()[3].payload_included &&
            BuiltinTieLibs()[3].manifest.name == "HuxerUI基本库" &&
            BuiltinTieLibs()[3].manifest.version == "0.1.0" &&
            BuiltinTieLibs()[3].manifest.project == "结绳.HUI",
        "HUI rope builtin registered, payload-included");

  // Install + list.
  const fs::path demo_tlb = root / "演示绳包.tlb";
  WriteTlb(demo_tlb, "演示绳包", "1.0");
  auto inspect = manager.InspectPackage(demo_tlb.string());
  CHECK(inspect.ok && inspect.files == 4 && !inspect.name_conflict &&
            !inspect.builtin_conflict,
        "inspect demo tlb");
  auto installed = manager.InstallPackage(
      demo_tlb.string(), TieLibManager::ConflictPolicy::Fail);
  CHECK(installed.ok && installed.installed_name == "演示绳包",
        "install demo tlb");
  auto libs = manager.ListInstalled();
  CHECK(libs.size() == 1 && libs[0].valid && libs[0].t_files == 2 &&
            libs[0].manifest.version == "1.0" && libs[0].bytes > 0,
        "list installed with counts");

  // Conflict: fail, then overwrite with a newer version, then rename.
  WriteTlb(demo_tlb, "演示绳包", "2.0");
  auto conflict = manager.InstallPackage(
      demo_tlb.string(), TieLibManager::ConflictPolicy::Fail);
  CHECK(!conflict.ok && conflict.conflict, "name conflict reported");
  auto overwritten = manager.InstallPackage(
      demo_tlb.string(), TieLibManager::ConflictPolicy::Overwrite);
  CHECK(overwritten.ok &&
            manager.ListInstalled()[0].manifest.version == "2.0",
        "overwrite install replaces version");
  auto renamed = manager.InstallPackage(
      demo_tlb.string(), TieLibManager::ConflictPolicy::Rename);
  CHECK(renamed.ok && renamed.installed_name == "演示绳包（副本）",
        "rename install gets 副本 name");
  libs = manager.ListInstalled();
  CHECK(libs.size() == 2 && libs[1].valid &&
            libs[1].manifest.name == "演示绳包（副本）",
        "renamed lib.json name matches directory");

  // Payload basic library name: overwrite refused, rename allowed.
  const fs::path android_tlb = root / "安卓基本库.tlb";
  WriteTlb(android_tlb, "安卓基本库", "4.7.0-beta2");
  inspect = manager.InspectPackage(android_tlb.string());
  CHECK(inspect.ok && inspect.builtin_conflict, "builtin conflict flagged");
  auto builtin_overwrite = manager.InstallPackage(
      android_tlb.string(), TieLibManager::ConflictPolicy::Overwrite);
  CHECK(!builtin_overwrite.ok && builtin_overwrite.conflict,
        "builtin overwrite refused");
  auto builtin_rename = manager.InstallPackage(
      android_tlb.string(), TieLibManager::ConflictPolicy::Rename);
  CHECK(builtin_rename.ok &&
            builtin_rename.installed_name == "安卓基本库（副本）",
        "builtin rename install allowed");

  // Linux basic library installs under its real name (not in payload).
  const fs::path linux_tlb = root / "Linux基本库.tlb";
  WriteTlb(linux_tlb, "Linux基本库", "1.0.0-alpha9");
  auto linux_install = manager.InstallPackage(
      linux_tlb.string(), TieLibManager::ConflictPolicy::Fail);
  CHECK(linux_install.ok && linux_install.installed_name == "Linux基本库",
        "linux basic lib installs under real name");

  // Illegal packages.
  const fs::path no_manifest = root / "无清单.tlb";
  WriteZip(no_manifest, {{"源代码/x.t", "类 X\n结束 类\n"}});
  CHECK(!manager.InspectPackage(no_manifest.string()).ok,
        "missing lib.json is 非法绳包");
  const fs::path traversal = root / "穿越.tlb";
  WriteZip(traversal, {{"lib.json", LibJson("穿越", "1")},
                       {"../evil.t", "x"}});
  CHECK(!manager.InspectPackage(traversal.string()).ok,
        "traversal entry rejected");
  const fs::path symlink_pkg = root / "软链.tlb";
  WriteZip(symlink_pkg,
           {{"lib.json", LibJson("软链", "1")},
            {"源代码/link.t", "/etc/passwd", 0120777u << 16}});
  CHECK(!manager.InspectPackage(symlink_pkg.string()).ok,
        "symlink entry rejected");
  const fs::path corrupt = root / "损坏.tlb";
  WriteZip(corrupt, {{"lib.json", LibJson("损坏", "1")},
                     {"源代码/x.t", "类 X\n结束 类\n", 0, true}});
  auto corrupt_install = manager.InstallPackage(
      corrupt.string(), TieLibManager::ConflictPolicy::Fail);
  CHECK(!corrupt_install.ok &&
            !fs::exists(fs::path(manager.libs_dir()) / "损坏", ec),
        "crc-corrupt install fails and leaves nothing");
  CHECK(!manager.InspectPackage((root / "演示绳包.zip").string()).ok,
        "non-.tlb extension rejected");

  // Broken installed dir is listed invalid, still deletable.
  fs::create_directories(fs::path(manager.platform_libs_dir("Android")) / "坏绳包");
  libs = manager.ListInstalled();
  bool saw_broken = false;
  for (const auto& lib : libs) {
    if (lib.manifest.name == "坏绳包") saw_broken = !lib.valid;
  }
  CHECK(saw_broken, "broken lib listed invalid");
  CHECK(manager.Uninstall("坏绳包", &error), "broken lib uninstalls");
  CHECK(!manager.Uninstall("安卓基本库", &error),
        "builtin basic lib uninstall refused （基本库不支持删除）");
  CHECK(manager.Uninstall("Linux基本库", &error),
        "user-installed linux basic lib uninstalls");
  CHECK(!manager.Uninstall("不存在", &error), "missing lib uninstall fails");

  // Import candidates.
  fs::create_directories(manager.import_dir());
  WriteTlb(fs::path(manager.import_dir()) / "候选.tlb", "候选", "1");
  WriteTlb(fs::path(manager.import_dir()) / "忽略.zip", "忽略", "1");
  const auto candidates = manager.ScanImportCandidates();
  CHECK(candidates.size() == 1 &&
            candidates[0].find("候选.tlb") != std::string::npos,
        "scan import candidates *.tlb only");

  // Project reference: link copies, registry, enable/disable, unlink.
  const fs::path project = root / "工程";
  fs::create_directories(project / "源代码");
  fs::create_directories(project / "绳包");
  CHECK(LinkTieLibToProject(manager, project.string(), "演示绳包", &error),
        "link lib into project");
  CHECK(fs::exists(project / "绳包/演示绳包/源代码/演示_工具.t", ec) &&
            fs::exists(project / "绳包/演示绳包/lib.json", ec),
        "link copies lib tree");
  auto refs = ListProjectTieLibs(project.string());
  CHECK(refs.size() == 1 && refs[0].enabled && refs[0].present,
        "registry lists enabled present ref");
  CHECK(!IsTieLibSourceExcluded(
            project.string(),
            (project / "绳包/演示绳包/源代码/演示_工具.t").string(), true),
        "enabled lib source enters build list");
  CHECK(SetProjectTieLibEnabled(project.string(), "演示绳包", false, &error),
        "disable referenced lib");
  CHECK(DisabledProjectTieLibs(project.string()).size() == 1 &&
            IsTieLibSourceExcluded(
                project.string(),
                (project / "绳包/演示绳包/源代码/演示_工具.t").string(), true),
        "disabled lib source excluded from build list");
  CHECK(fs::exists(project / "绳包/演示绳包/lib.json", ec),
        "disable keeps the copy on disk");
  CHECK(SetProjectTieLibEnabled(project.string(), "演示绳包", true, &error),
        "re-enable referenced lib");
  CHECK(!SetProjectTieLibEnabled(project.string(), "未引用", true, &error),
        "enable unreferenced lib fails");

  // Payload basic library dir inside a project never duplicates.
  fs::create_directories(project / "绳包/安卓基本库/源代码");
  CHECK(IsTieLibSourceExcluded(
            project.string(),
            (project / "绳包/安卓基本库/源代码/x.t").string(), true),
        "project 安卓基本库 excluded for APK (payload provides it)");
  CHECK(!IsTieLibSourceExcluded(
            project.string(),
            (project / "绳包/安卓基本库/源代码/x.t").string(), false),
        "project 安卓基本库 not excluded for non-APK");
  CHECK(!IsTieLibSourceExcluded(
            project.string(), (project / "源代码/初始代码.t").string(), true),
        "project own source never excluded");
  // A referenced rope's test entry never enters the build list
  // (2026-12-26: 初始代码.t 只测试绳包、不打包不随引用构建).
  CHECK(IsTieLibSourceExcluded(
            project.string(),
            (project / "绳包/演示绳包/源代码/初始代码.t").string(), true),
        "referenced rope 初始代码.t excluded from build list");
  // Linux symmetric case: materialized Linux基本库 is the basic
  // library build input, never a project source (duplicate class).
  fs::create_directories(project / "绳包/Linux基本库/源代码");
  CHECK(IsTieLibSourceExcluded(
            project.string(),
            (project / "绳包/Linux基本库/源代码/控制台.t").string(), false),
        "project Linux基本库 excluded for Linux (basic-lib input)");
  CHECK(!IsTieLibSourceExcluded(
            project.string(),
            (project / "绳包/Linux基本库/源代码/控制台.t").string(), true),
        "project Linux基本库 not excluded for APK");

  // Unregistered user directory: link refuses to overwrite, unlink
  // refuses to delete.
  fs::create_directories(project / "绳包/演示绳包（副本）");
  CHECK(!LinkTieLibToProject(manager, project.string(), "演示绳包（副本）",
                             &error),
        "link refuses unregistered existing dir");
  CHECK(!UnlinkTieLibFromProject(project.string(), "演示绳包（副本）",
                                 &error) &&
            fs::exists(project / "绳包/演示绳包（副本）", ec),
        "unlink refuses unregistered user dir");

  CHECK(UnlinkTieLibFromProject(project.string(), "演示绳包", &error),
        "unlink referenced lib");
  CHECK(!fs::exists(project / "绳包/演示绳包", ec) &&
            ListProjectTieLibs(project.string()).empty(),
        "unlink removes copy and registry entry");
  CHECK(!fs::exists(project / ".tiecode/libs.txt", ec),
        "libs.txt never written (scan reference model)");

  // Builtin basic library materializes into 绳包/安卓基本库 by
  // default (user 2026-12-18): payload stdlib-t -> 源代码 plus
  // extra_java/extra_xml/依赖库 and lib.json, registered enabled.
  const fs::path payload = root / "payload";
  fs::create_directories(payload / "stdlib-t/组件");
  fs::create_directories(payload / "extra_java");
  fs::create_directories(payload / "extra_xml");
  fs::create_directories(payload / "依赖库/androidx");
  WriteText(payload / "stdlib-t/组件/窗口.t", "类 窗口\n结束 类\n");
  WriteText(payload / "extra_java/A.java", "class A {}\n");
  WriteText(payload / "extra_xml/accessibility_config.xml", "<x/>\n");
  WriteText(payload / "依赖库/androidx/a.aar", "aar");
  const fs::path fresh = root / "新工程";
  fs::create_directories(fresh / "源代码");
  fs::create_directories(fresh / "绳包");
  CHECK(EnsureBuiltinBasicLib(fresh.string(), payload.string(), false,
                              &error),
        "ensure builtin basic lib materializes");
  CHECK(fs::exists(fresh / "绳包/安卓基本库/源代码/组件/窗口.t", ec) &&
            fs::exists(fresh / "绳包/安卓基本库/extra_java/A.java", ec) &&
            fs::exists(fresh / "绳包/安卓基本库/extra_xml/"
                             "accessibility_config.xml",
                       ec) &&
            fs::exists(fresh / "绳包/安卓基本库/依赖库/androidx/a.aar",
                       ec),
        "materialized layout matches original tlb");
  TieLibManifest materialized;
  CHECK(ParseTieLibManifest(
            ReadText(fresh / "绳包/安卓基本库/lib.json"), &materialized,
            &error) &&
            materialized.name == "安卓基本库" &&
            materialized.project == "cn.tiecode.android",
        "materialized lib.json carries builtin manifest");
  refs = ListProjectTieLibs(fresh.string());
  CHECK(refs.size() == 1 && refs[0].name == "安卓基本库" &&
            refs[0].enabled && refs[0].present,
        "builtin basic lib registered enabled by default");
  // 绳包 read-only rule: a locally edited copy is restored from
  // the official payload on ensure (old behaviour kept the edit).
  WriteText(fresh / "绳包/安卓基本库/源代码/组件/窗口.t", "edited");
  WriteText(fresh / "绳包/安卓基本库/源代码/私货.t", "类 私货\n结束 类\n");
  bool restored = false;
  CHECK(EnsureBuiltinBasicLib(fresh.string(), payload.string(),
                              BasicLibKind::Android, &error,
                              &restored) &&
            restored &&
            ReadText(fresh / "绳包/安卓基本库/源代码/组件/窗口.t") ==
                "类 窗口\n结束 类\n" &&
            !fs::exists(fresh / "绳包/安卓基本库/源代码/私货.t", ec),
        "edited basic lib copy restored from official payload");
  restored = true;
  CHECK(EnsureBuiltinBasicLib(fresh.string(), payload.string(),
                              BasicLibKind::Android, &error,
                              &restored) &&
            !restored,
        "ensure is idempotent when copy matches official");
  CHECK(IsTieLibPath(fresh.string(),
                     (fresh / "绳包/安卓基本库/源代码/组件/窗口.t")
                         .string()) &&
            IsTieLibPath(fresh.string(), (fresh / "绳包").string()) &&
            !IsTieLibPath(fresh.string(),
                          (fresh / "源代码/初始代码.t").string()) &&
            !IsTieLibPath(fresh.string(), "/elsewhere/绳包/x.t"),
        "IsTieLibPath covers rope tree only");
  CHECK(TieLibTreesMatch((payload / "stdlib-t").string(),
                         (fresh / "绳包/安卓基本库/源代码").string()) &&
            !TieLibTreesMatch((payload / "stdlib-t").string(),
                              (payload / "extra_java").string()),
        "TieLibTreesMatch byte comparison");
  CHECK(!EnsureBuiltinBasicLib((root / "无载荷工程").string(),
                               (root / "no-payload").string(), false,
                               &error) &&
            !error.empty(),
        "missing payload fails closed by name");

  // 网页基本库 materializes the same way (stdlib-t-webpage ->
  // 绳包/网页基本库/源代码), registered enabled.
  {
    fs::create_directories(payload / "stdlib-t-webpage");
    WriteText(payload / "stdlib-t-webpage/网页_基本组件.t",
              "类 网页\n结束 类\n");
    const fs::path webproj = root / "网页工程";
    fs::create_directories(webproj / "源代码");
    fs::create_directories(webproj / "绳包");
    CHECK(EnsureBuiltinBasicLib(webproj.string(), payload.string(),
                                BasicLibKind::Webpage, &error),
          "ensure webpage basic lib materializes");
    CHECK(fs::exists(webproj / "绳包/网页基本库/源代码/网页_基本组件.t",
                     ec) &&
              fs::exists(webproj / "绳包/网页基本库/lib.json", ec),
          "webpage lib layout under project 绳包");
    CHECK(IsTieLibSourceExcluded(
              webproj.string(),
              (webproj / "绳包/网页基本库/源代码/网页_基本组件.t")
                  .string(),
              false, true),
          "webpage build excludes duplicate project lib copy");
  }

  // HUI rope: opt-in materialization from the payload official
  // copy (绳包/HuxerUI基本库 stage-G shape + host lib.json),
  // read-only restore, explicit-list exclusion (--hui builds it).
  {
    const fs::path hui_official = payload / "绳包/HuxerUI基本库";
    fs::create_directories(hui_official / "源代码");
    WriteText(hui_official / "绳包.json",
              "{\"name\":\"HuxerUI基本库\",\"version\":\"0.1.0\"}\n");
    WriteText(hui_official / "README.md", "hui readme\n");
    WriteText(hui_official / "组件元数据.json", "{}\n");
    WriteText(hui_official / "组件目录.md", "catalog\n");
    WriteText(hui_official / "源代码/核心.t", "类 组件基类\n结束 类\n");
    const fs::path huiproj = root / "HUI工程";
    fs::create_directories(huiproj / "源代码");
    CHECK(ListProjectTieLibs(huiproj.string()).empty(),
          "HUI not loaded by default");
    CHECK(EnsureHuiLib(huiproj.string(), payload.string(), &error),
          "ensure HUI lib materializes on reference");
    CHECK(fs::exists(huiproj / "绳包/HuxerUI基本库/源代码/核心.t", ec) &&
              fs::exists(huiproj / "绳包/HuxerUI基本库/绳包.json", ec) &&
              fs::exists(huiproj / "绳包/HuxerUI基本库/组件元数据.json",
                         ec) &&
              fs::exists(huiproj / "绳包/HuxerUI基本库/lib.json", ec),
          "HUI rope layout + host lib.json");
    refs = ListProjectTieLibs(huiproj.string());
    CHECK(refs.size() == 1 && refs[0].name == "HuxerUI基本库" &&
              refs[0].enabled && refs[0].present,
          "HUI reference registered enabled");
    CHECK(IsTieLibSourceExcluded(
              huiproj.string(),
              (huiproj / "绳包/HuxerUI基本库/源代码/核心.t").string(),
              true) &&
              IsTieLibSourceExcluded(
                  huiproj.string(),
                  (huiproj / "绳包/HuxerUI基本库/源代码/核心.t")
                      .string(),
                  false),
          "HUI sources excluded from explicit list (built via --hui)");
    WriteText(huiproj / "绳包/HuxerUI基本库/源代码/核心.t", "edited");
    WriteText(huiproj / "绳包/HuxerUI基本库/源代码/私货.t",
              "类 私货\n结束 类\n");
    bool hui_restored = false;
    CHECK(EnsureHuiLib(huiproj.string(), payload.string(), &error,
                       &hui_restored) &&
              hui_restored &&
              ReadText(huiproj / "绳包/HuxerUI基本库/源代码/核心.t") ==
                  "类 组件基类\n结束 类\n" &&
              !fs::exists(huiproj / "绳包/HuxerUI基本库/源代码/私货.t",
                          ec),
          "edited HUI copy restored from official payload");
    hui_restored = true;
    CHECK(EnsureHuiLib(huiproj.string(), payload.string(), &error,
                       &hui_restored) &&
              !hui_restored,
          "HUI ensure idempotent when copy matches official");
    CHECK(!EnsureHuiLib((root / "无HUI载荷工程").string(),
                        (root / "no-payload").string(), &error) &&
              !error.empty(),
          "missing HUI payload fails closed by name");
  }

  // 制作绳包 (UI-062): pack a project into a .tlb and round-trip it
  // through inspect/install; 绳包/ references and build/ stay out.
  {
    const fs::path maker = root / "maker-project";
    WriteText(maker / "源代码/组件/按钮.t", "类 按钮\n结束 类\n");
    WriteText(maker / "源代码/入口.t", "类 入口\n结束 类\n");
    // Test entry + drawn-rope root metadata: 初始代码.t must not
    // ship, 组件元数据.json/绳包.json/README.md must (palette
    // discovery in the referencing project keys on the metadata).
    WriteText(maker / "源代码/初始代码.t", "类 启动窗口\n结束 类\n");
    WriteText(maker / "组件元数据.json", "{\"组件注册表\":[]}\n");
    WriteText(maker / "绳包.json", "{\"name\":\"自制绳包\"}\n");
    WriteText(maker / "README.md", "# 自制绳包\n");
    WriteText(maker / "依赖库/others/x.aar", "aar");
    WriteText(maker / "extra_java/B.java", "class B {}\n");
    WriteText(maker / "绳包/安卓基本库/源代码/窗口.t", "nested\n");
    WriteText(maker / "build/out.apk", "apk");
    WriteText(maker / "project.meta", "name=maker\n");
    TieLibManifest make_manifest;
    make_manifest.name = "自制绳包";
    make_manifest.description = "演示制作";
    make_manifest.version = "0.2";
    make_manifest.author = "nanib";
    make_manifest.contact = "inanib@163.com";
    const fs::path made_tlb = root / "export/自制绳包.tlb";
    const auto made =
        MakeTieLibPackage(maker.string(), make_manifest, made_tlb.string());
    CHECK(made.ok && made.files == 8,
          "make tlb packs lib.json+2 .t+aar+java+3 root metadata, "
          "初始代码.t excluded");
    std::vector<ZipEntryInfo> entries;
    CHECK(ListZipEntries(made_tlb.string(), &entries, &error),
          "made tlb is a readable zip");
    bool saw_lib_json = false;
    bool saw_nested = false;
    bool saw_initial = false;
    bool saw_metadata = false;
    for (const auto& entry : entries) {
      saw_lib_json = saw_lib_json || entry.name == "lib.json";
      saw_initial =
          saw_initial || entry.name == "源代码/初始代码.t";
      saw_metadata =
          saw_metadata || entry.name == "组件元数据.json";
      saw_nested = saw_nested || entry.name.rfind("绳包/", 0) == 0 ||
                   entry.name.rfind("build/", 0) == 0 ||
                   entry.name == "project.meta";
    }
    CHECK(saw_lib_json && !saw_nested,
          "made tlb root lib.json, no nested libs/build/project files");
    CHECK(!saw_initial && saw_metadata,
          "made tlb excludes 初始代码.t, carries 组件元数据.json");
    const auto made_inspect = manager.InspectPackage(made_tlb.string());
    CHECK(made_inspect.ok && made_inspect.manifest.name == "自制绳包" &&
              made_inspect.manifest.version == "0.2" &&
              made_inspect.manifest.author == "nanib" &&
              made_inspect.manifest.contact == "inanib@163.com",
          "made tlb manifest round-trips inspect");
    const auto made_install = manager.InstallPackage(
        made_tlb.string(), TieLibManager::ConflictPolicy::Fail);
    CHECK(made_install.ok && made_install.installed_name == "自制绳包",
          "made tlb installs");
    CHECK(fs::is_regular_file(
              fs::path(manager.FindLibDir("自制绳包")) / "组件元数据.json",
              ec) &&
              !fs::exists(fs::path(manager.FindLibDir("自制绳包")) /
                              "源代码/初始代码.t",
                          ec),
          "installed rope has metadata, no test entry");
    TieLibManifest bad_name = make_manifest;
    bad_name.name = "a/b";
    CHECK(!MakeTieLibPackage(maker.string(), bad_name,
                             (root / "bad.tlb").string())
               .ok,
          "make tlb rejects invalid name");
    const fs::path empty_project = root / "empty-project";
    WriteText(empty_project / "源代码/readme.txt", "no t\n");
    CHECK(!MakeTieLibPackage(empty_project.string(), make_manifest,
                             (root / "empty.tlb").string())
               .ok,
          "make tlb rejects project without .t sources");
    const fs::path initial_only = root / "initial-only-project";
    WriteText(initial_only / "源代码/初始代码.t", "类 启动窗口\n结束 类\n");
    CHECK(!MakeTieLibPackage(initial_only.string(), make_manifest,
                             (root / "initial-only.tlb").string())
               .ok,
          "make tlb rejects project with only the test entry");
  }

  // Plugin SDK 绳包 (EnsurePluginSdkLib): materialize, register,
  // stale-version refresh.
  {
    const fs::path proj = root / "plugin-proj";
    fs::create_directories(proj);
    std::string error;
    CHECK(EnsurePluginSdkLib(proj.string(), &error),
          "plugin sdk lib materializes");
    const fs::path sdk = proj / "绳包" / "插件SDK";
    CHECK(fs::is_regular_file(sdk / "lib.json"),
          "plugin sdk lib.json present");
    CHECK(fs::is_regular_file(sdk / "源代码" / "宿主接口.t"),
          "plugin sdk host interface present");
    CHECK(ReadText(sdk / "源代码" / "原生接口.t")
                  .find("类 原生宿主") != std::string::npos &&
              ReadText(sdk / "源代码" / "原生接口.t")
                      .find("菜单动作参数") != std::string::npos,
          "plugin sdk native typed interface present");
    // Only interface declarations ship in the 绳包 (docs/examples
    // live on the website; completion must not reference them).
    CHECK(!fs::exists(sdk / "文档", ec) &&
              !fs::exists(sdk / "示例", ec) &&
              !fs::exists(sdk / "README.md", ec),
          "plugin sdk rope carries no docs or examples");
    TieLibManifest manifest;
    CHECK(ParseTieLibManifest(ReadText(sdk / "lib.json"), &manifest,
                              &error) &&
              manifest.name == "插件SDK" && !manifest.version.empty(),
          "plugin sdk manifest parses with version");
    CHECK(ListProjectTieLibs(proj.string()).size() == 1 &&
              ListProjectTieLibs(proj.string())[0].enabled,
          "plugin sdk reference scanned enabled");
    // Simulate an iterated host SDK: stale version + stale content
    // must be refreshed on the next ensure.
    WriteText(sdk / "lib.json",
              "{\"name\":\"插件SDK\",\"version\":\"0\"}");
    WriteText(sdk / "源代码" / "宿主接口.t", "// stale\n");
    CHECK(EnsurePluginSdkLib(proj.string(), &error),
          "plugin sdk lib refreshes stale version");
    CHECK(ParseTieLibManifest(ReadText(sdk / "lib.json"), &manifest,
                              &error) &&
              manifest.version != "0",
          "plugin sdk version updated");
    CHECK(ReadText(sdk / "源代码" / "宿主接口.t").size() > 100,
          "plugin sdk interface content refreshed");
    CHECK(EnsurePluginSdkLib(proj.string(), &error),
          "plugin sdk lib idempotent when current");
    // Stale docs/examples from the earlier layout are removed and
    // a modified interface source is restored (read-only rule).
    WriteText(sdk / "文档" / "公开接口.md", "old doc");
    WriteText(sdk / "示例" / "main.t", "类 我的插件\n结束 类\n");
    WriteText(sdk / "源代码" / "私货.t", "类 私货\n结束 类\n");
    WriteText(sdk / "源代码" / "宿主接口.t", "// tampered\n");
    CHECK(EnsurePluginSdkLib(proj.string(), &error) &&
              !fs::exists(sdk / "文档", ec) &&
              !fs::exists(sdk / "示例", ec) &&
              !fs::exists(sdk / "源代码" / "私货.t", ec) &&
              ReadText(sdk / "源代码" / "宿主接口.t").size() > 100,
          "stale sdk docs/examples removed, interface restored");
  }

  {  // Structure alignment: Libs/Tiecode platform dirs, legacy
     // libs/ copy-migration (idempotent, source retained), scan
     // references, disabled state without deleting the directory,
     // legacy libs.txt compat read.
    const fs::path storage2 = root / "storage2";
    TieLibManager manager2(storage2.string());
    // Legacy install layout.
    WriteText(storage2 / "libs/旧绳包/lib.json", LibJson("旧绳包", "1"));
    WriteText(storage2 / "libs/旧绳包/源代码/旧.t", "类 旧\n结束 类\n");
    WriteText(storage2 / "libs/Linux旧库/lib.json",
              "{\"name\":\"Linux旧库\",\"project\":\"cn.tiecode.linux\"}");
    WriteText(storage2 / "libs/Linux旧库/源代码/旧.t", "类 旧\n结束 类\n");
    CHECK(manager2.MigrateLegacyLibs() == 2,
          "legacy libs copy-migrated");
    CHECK(fs::is_regular_file(storage2 / "Libs/Tiecode/Android/旧绳包/"
                                         "lib.json") &&
              fs::is_regular_file(storage2 / "Libs/Tiecode/Linux/"
                                             "Linux旧库/lib.json") &&
              fs::is_regular_file(storage2 / "libs/旧绳包/lib.json"),
          "platform dirs by project field, legacy retained");
    CHECK(manager2.MigrateLegacyLibs() == 0,
          "legacy libs migration idempotent");
    CHECK(manager2.FindLibDir("旧绳包") ==
                  (storage2 / "Libs/Tiecode/Android/旧绳包").string() &&
              manager2.ListInstalled().size() == 2,
          "find/list prefer new layout, deduped");
    // Install lands in the platform dir.
    const fs::path web_tlb = root / "网页工具.tlb";
    WriteTlb(web_tlb, "网页工具", "1");
    // (name alone does not imply Html; project field does)
    CHECK(manager2.InstallPackage(web_tlb.string(),
                                  TieLibManager::ConflictPolicy::Fail)
                  .ok &&
              fs::is_directory(storage2 / "Libs/Tiecode/Android/网页工具"),
          "install lands in Libs/Tiecode/Android by default");
    CHECK(manager2.Uninstall("旧绳包", &error) &&
              !fs::exists(storage2 / "Libs/Tiecode/Android/旧绳包", ec) &&
              !fs::exists(storage2 / "libs/旧绳包", ec),
          "uninstall removes new + legacy copies (no resurrection)");

    // Scan references: directory existence is the reference.
    const fs::path proj2 = root / "扫描工程";
    WriteText(proj2 / "绳包/甲库/lib.json", LibJson("甲库", "1"));
    WriteText(proj2 / "绳包/甲库/源代码/甲.t", "类 甲\n结束 类\n");
    WriteText(proj2 / "绳包/乙库/lib.json", LibJson("乙库", "1"));
    fs::create_directories(proj2 / "绳包/无清单目录");
    auto scan_refs = ListProjectTieLibs(proj2.string());
    CHECK(scan_refs.size() == 2 && scan_refs[0].name == "乙库" &&
              scan_refs[0].enabled && scan_refs[0].present &&
              scan_refs[1].name == "甲库",
          "scan 绳包 dirs with lib.json only");
    CHECK(SetProjectTieLibEnabled(proj2.string(), "甲库", false, &error) &&
              fs::is_directory(proj2 / "绳包/甲库", ec) &&
              !fs::exists(proj2 / ".tiecode/libs.txt", ec) &&
              ReadText(proj2 / ".cache/tiehuxer-libs.json")
                      .find("甲库") != std::string::npos &&
              DisabledProjectTieLibs(proj2.string()).size() == 1,
          "disable keeps directory, state in .cache, no libs.txt");
    scan_refs = ListProjectTieLibs(proj2.string());
    CHECK(scan_refs.size() == 2 && !scan_refs[1].enabled,
          "disabled scan ref listed disabled");
    CHECK(SetProjectTieLibEnabled(proj2.string(), "甲库", true, &error) &&
              DisabledProjectTieLibs(proj2.string()).empty(),
          "re-enable clears disabled state");

    // Legacy libs.txt compat: 0 = disabled, missing copy listed;
    // first state write retires the legacy file (not deleted).
    const fs::path proj3 = root / "旧登记工程";
    WriteText(proj3 / "绳包/丙库/lib.json", LibJson("丙库", "1"));
    WriteText(proj3 / ".tiecode/libs.txt",
              "# TieHuxer 工程绳包引用\n0\t丙库\n1\t缺失库\n");
    auto legacy_refs = ListProjectTieLibs(proj3.string());
    CHECK(legacy_refs.size() == 2 &&
              legacy_refs[0].name == "丙库" && !legacy_refs[0].enabled &&
              legacy_refs[0].present &&
              legacy_refs[1].name == "缺失库" && !legacy_refs[1].present,
          "legacy libs.txt dual-read (disabled + missing)");
    CHECK(UnlinkTieLibFromProject(proj3.string(), "缺失库", &error) &&
              ListProjectTieLibs(proj3.string()).size() == 1 &&
              fs::is_regular_file(proj3 / ".tiecode/libs.txt"),
          "unlink retires legacy entry, file retained");
    CHECK(SetProjectTieLibEnabled(proj3.string(), "丙库", true, &error) &&
              DisabledProjectTieLibs(proj3.string()).empty(),
          "enable from legacy disabled state");
  }

  std::printf("tie_lib tests: %d checks, %d failures\n", checks, failures);
  return failures == 0 ? 0 : 1;
}
