// Plugin project pack / dev-install. See plugin_project.h.
#include "plugin_project.h"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <sstream>

#if defined(__unix__) || defined(__ANDROID__)
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#define TIEHUXER_PLUGIN_PROJECT_FORK 1
#endif

#include "plugin_builtin.h"
#include "plugin_core.h"
#include "plugin_kit_legacy.h"
#include "plugin_package_kind.h"
#include "plugin_manifest.h"
#include "project_store.h"  // PluginRmxOutputPath
#include "tie_lib.h"  // EnsurePluginSdkLib （插件SDK 绳包）
#include "zip_import.h"

namespace tiehuxer::core::plugin {
namespace fs = std::filesystem;
namespace {

bool ReadFile(const fs::path& path, std::string* out) {
  std::ifstream in(path, std::ios::binary);
  if (!in) return false;
  std::ostringstream buffer;
  buffer << in.rdbuf();
  *out = buffer.str();
  return true;
}

bool WriteFile(const fs::path& path, const std::string& content) {
  std::error_code ec;
  fs::create_directories(path.parent_path(), ec);
  std::ofstream out(path, std::ios::binary | std::ios::trunc);
  if (!out) return false;
  out << content;
  return static_cast<bool>(out);
}

std::string JoinErrors(const std::vector<std::string>& errors) {
  std::string joined;
  for (const std::string& error : errors) {
    if (!joined.empty()) joined += "；";
    joined += error;
  }
  return joined;
}

// Textual sdkVersion upgrade: replaces the recorded number, or
// inserts the field after minSupport when absent, preserving the
// author's manifest formatting (a ToJson rewrite would compact
// the whole file). ParseManifest already validated the shape.
bool UpgradeManifestSdkVersion(std::string* text) {
  const std::string version = std::to_string(kPluginSdkVersion);
  const std::size_t key = text->find("\"sdkVersion\"");
  if (key != std::string::npos) {
    std::size_t at = text->find(':', key);
    if (at == std::string::npos) return false;
    ++at;
    while (at < text->size() &&
           ((*text)[at] == ' ' || (*text)[at] == '\t')) {
      ++at;
    }
    std::size_t end = at;
    while (end < text->size() && (*text)[end] >= '0' &&
           (*text)[end] <= '9') {
      ++end;
    }
    if (end == at) return false;
    text->replace(at, end - at, version);
    return true;
  }
  const std::size_t anchor = text->find("\"minSupport\"");
  if (anchor == std::string::npos) return false;
  std::size_t at = text->find(':', anchor);
  if (at == std::string::npos) return false;
  ++at;
  while (at < text->size() &&
         ((*text)[at] == ' ' || (*text)[at] == '\t' ||
          (*text)[at] == '\r' || (*text)[at] == '\n')) {
    ++at;
  }
  std::size_t end = at;
  while (end < text->size() && (*text)[end] >= '0' &&
         (*text)[end] <= '9') {
    ++end;
  }
  if (end == at) return false;
  text->insert(end, ",\n  \"sdkVersion\": " + version);
  return true;
}

// Keeps project.meta's sdk_version line in step with the manifest
// (created projects record both). Absent meta is fine: the
// manifest is the source of truth.
void UpgradeMetaSdkVersion(const fs::path& project_dir) {
  const fs::path meta_path = project_dir / "project.meta";
  std::string meta;
  if (!ReadFile(meta_path, &meta)) return;
  const std::string line =
      "sdk_version=" + std::to_string(kPluginSdkVersion);
  std::istringstream lines(meta);
  std::string current;
  std::string updated;
  bool wrote = false;
  while (std::getline(lines, current)) {
    if (current.rfind("sdk_version=", 0) == 0) {
      updated += line + "\n";
      wrote = true;
    } else if (!current.empty()) {
      updated += current + "\n";
    }
  }
  if (!wrote) updated += line + "\n";
  WriteFile(meta_path, updated);
}

// Real aster subprocess for the .t native build: fork/exec with
// combined stdout+stderr captured (same discipline as
// core/compiler.cpp, minus streaming -- plugin pack is a short
// synchronous action and the output only surfaces on failure).
int RunNativeBuildProcess(const std::vector<std::string>& argv,
                          std::string* output) {
#ifndef TIEHUXER_PLUGIN_PROJECT_FORK
  (void)argv;
  if (output) *output = "当前平台不支持子进程构建";
  return 127;
#else
  std::vector<std::string> args = argv;
  std::vector<char*> c_argv;
  for (std::string& arg : args) c_argv.push_back(arg.data());
  c_argv.push_back(nullptr);
  int pipe_fds[2];
  if (::pipe(pipe_fds) != 0) {
    if (output) *output = "pipe 失败";
    return 127;
  }
  const pid_t pid = ::fork();
  if (pid < 0) {
    ::close(pipe_fds[0]);
    ::close(pipe_fds[1]);
    if (output) *output = "fork 失败";
    return 127;
  }
  if (pid == 0) {
    ::dup2(pipe_fds[1], STDOUT_FILENO);
    ::dup2(pipe_fds[1], STDERR_FILENO);
    ::close(pipe_fds[0]);
    ::close(pipe_fds[1]);
    ::execv(c_argv[0], c_argv.data());
    ::_exit(127);
  }
  ::close(pipe_fds[1]);
  std::string captured;
  char buffer[4096];
  ssize_t count = 0;
  while ((count = ::read(pipe_fds[0], buffer, sizeof(buffer))) > 0) {
    captured.append(buffer, static_cast<std::size_t>(count));
    // Keep the tail: diagnostics that matter are at the end, and
    // a runaway compiler must not balloon host memory.
    if (captured.size() > 64 * 1024) {
      captured.erase(0, captured.size() - 64 * 1024);
    }
  }
  ::close(pipe_fds[0]);
  int status = 0;
  ::waitpid(pid, &status, 0);
  if (output) *output = captured;
  if (WIFEXITED(status)) return WEXITSTATUS(status);
  if (WIFSIGNALED(status)) return 128 + WTERMSIG(status);
  return 127;
#endif
}

bool IsExcludedTopLevel(const std::string& relative) {
  const std::string top = relative.substr(0, relative.find('/'));
  return top == "build" || top == ".git" || top == ".cache" ||
         top == "绳包" || relative == "project.meta" ||
         relative == "project.json";
}

}  // namespace

std::vector<std::string> NativePluginBuildArgv(
    const std::string& aster_exe, const std::string& plugin_id,
    const std::string& rope_dir,
    const std::vector<std::string>& sources,
    const std::string& output_so) {
  std::vector<std::string> argv = {aster_exe, "build-t", "--so",
                                   "--soname", "plugin.so",
                                   "--native-plugin", plugin_id,
                                   "--rope", rope_dir};
  for (const std::string& source : sources) argv.push_back(source);
  argv.push_back("-o");
  argv.push_back(output_so);
  return argv;
}

std::string NativePluginBuildError(const std::string& output,
                                   int exit_code) {
  std::string tail = output;
  while (!tail.empty() &&
         (tail.back() == '\n' || tail.back() == '\r' ||
          tail.back() == ' ')) {
    tail.pop_back();
  }
  if (tail.size() > 1200) tail = "…" + tail.substr(tail.size() - 1200);
  // Only an unknown-option rejection means the payload compiler
  // predates the flags. Bare flag names appear in normal build
  // notes ("note: --rope <dir> (10 .t files)"), and 不支持 appears
  // in ordinary diagnostics; matching those mislabelled a real
  // compile error as "payload too old" (f-round).
  const bool unsupported =
      output.find("unknown option --native-plugin") !=
          std::string::npos ||
      output.find("unknown option --soname") != std::string::npos ||
      output.find("unknown option --rope") != std::string::npos ||
      output.find("unknown option --so") != std::string::npos;
  if (unsupported) {
    return "载荷编译器不支持 .t 原生插件（build-t --so "
           "--native-plugin），等编译器合流同步载荷后重试；"
           "不回退 C 构建。aster 输出：" +
           tail;
  }
  return ".t 原生插件构建失败（aster 退出码 " +
         std::to_string(exit_code) + "）：" + tail;
}

bool MigratePluginProjectLayout(const std::string& project_path,
                                std::vector<std::string>* notes,
                                std::string* error) {
  const fs::path project_dir = fs::path(project_path);
  const fs::path manifest_path =
      project_dir / "META-INF" / "program.json";
  std::string manifest_text;
  if (!ReadFile(manifest_path, &manifest_text)) return true;
  const ManifestParseResult parsed = ParseManifest(manifest_text);
  if (!parsed.ok) return true;  // pack/open reports it by name
  // Native (.t) projects keep manifest main="plugin.so"; the
  // legacy main.t migration is script-tier only and must never
  // rewrite a native manifest.
  if (parsed.manifest.tier != Tier::Script) return true;
  const std::string target = "源代码/初始代码.t";
  const fs::path target_entry = project_dir / "源代码" / "初始代码.t";
  // Legacy entries: root main.t and 源代码/main.t (before the
  // 初始代码.t rename, user 2026-12-19).
  const fs::path legacy_entries[] = {project_dir / "main.t",
                                     project_dir / "源代码" / "main.t"};
  std::error_code ec;
  const bool target_exists = fs::is_regular_file(target_entry, ec);
  int legacy_count = 0;
  fs::path legacy_entry;
  for (const fs::path& entry : legacy_entries) {
    if (fs::is_regular_file(entry, ec)) {
      ++legacy_count;
      legacy_entry = entry;
    }
  }
  if (parsed.manifest.main == target && legacy_count == 0) return true;
  if (legacy_count > 1 || (legacy_count == 1 && target_exists)) {
    if (error) {
      *error = "插件工程有多份入口源码（main.t / 源代码/main.t / "
               "源代码/初始代码.t），请手动保留一份"
               "（源码应放 源代码/初始代码.t）";
    }
    return false;
  }
  if (legacy_count == 1) {
    fs::create_directories(target_entry.parent_path(), ec);
    fs::rename(legacy_entry, target_entry, ec);
    if (ec) {
      // Cross-device / FUSE rename can fail; copy+remove fallback.
      ec.clear();
      fs::copy_file(legacy_entry, target_entry, ec);
      if (!ec) fs::remove(legacy_entry, ec);
    }
    if (ec) {
      if (error) {
        *error = "迁移入口源码到 源代码/初始代码.t 失败：" +
                 ec.message();
      }
      return false;
    }
  }
  if (parsed.manifest.main != target) {
    // Textual main rewrite, preserving author formatting (same
    // approach as the sdkVersion upgrade above).
    std::string updated = manifest_text;
    const std::size_t key = updated.find("\"main\"");
    std::size_t at = key == std::string::npos
                         ? std::string::npos
                         : updated.find(':', key);
    if (at != std::string::npos) {
      at = updated.find('"', at);
      const std::size_t end =
          at == std::string::npos ? std::string::npos
                                  : updated.find('"', at + 1);
      if (end != std::string::npos) {
        updated.replace(at + 1, end - at - 1, target);
      }
    }
    if (updated == manifest_text || !WriteFile(manifest_path, updated)) {
      if (error) {
        *error = "迁移清单 main 到源代码/初始代码.t 失败：" +
                 manifest_path.string();
      }
      return false;
    }
  }
  if (notes) {
    notes->push_back(
        "工程架构已对齐：源码 main.t → 源代码/初始代码.t"
        "（与安卓/Linux/网页工程一致），清单 main 已同步");
  }
  return true;
}

PluginProjectResult PackPluginProject(
    const std::string& project_path,
    const NativePluginBuildConfig& native_build) {
  PluginProjectResult result;
  result.sdk_version_to = kPluginSdkVersion;
  const fs::path project_dir = fs::path(project_path);
  std::error_code ec;
  if (!fs::is_directory(project_dir, ec)) {
    result.error = "插件工程目录不存在：" + project_path;
    return result;
  }
  // Old-layout projects (root main.t) migrate before packing so
  // the .rmx carries 源代码/初始代码.t and a matching manifest main.
  if (!MigratePluginProjectLayout(project_path, &result.notes,
                                  &result.error)) {
    return result;
  }
  const fs::path manifest_path =
      project_dir / "META-INF" / "program.json";
  std::string manifest_text;
  if (!ReadFile(manifest_path, &manifest_text)) {
    result.error =
        "插件工程缺 META-INF/program.json：" +
        manifest_path.string();
    return result;
  }
  const ManifestParseResult parsed = ParseManifest(manifest_text);
  if (!parsed.ok) {
    result.error = "插件清单校验失败：" + JoinErrors(parsed.errors);
    return result;
  }
  const PluginManifest& manifest = parsed.manifest;
  result.plugin_id = manifest.id;
  result.plugin_name = manifest.name;
  result.requested_services = manifest.services;
  result.sdk_version_from = manifest.sdk_version;
  if (IsBuiltinPluginId(manifest.id)) {
    result.error = "内置插件 id 不可被插件工程占用：" + manifest.id;
    return result;
  }
  if (manifest.sdk_version > kPluginSdkVersion) {
    result.error = "插件工程 sdkVersion=" +
                   std::to_string(manifest.sdk_version) +
                   " 高于宿主 SDK " +
                   std::to_string(kPluginSdkVersion) +
                   "，需要更新 TieHuxer 后再打包";
    return result;
  }
  if (manifest.sdk_version < kPluginSdkVersion) {
    // SDK iterates with the host: upgrade the recorded version in
    // place and say so, instead of silently packing stale surface.
    std::string upgraded = manifest_text;
    if (!UpgradeManifestSdkVersion(&upgraded) ||
        !WriteFile(manifest_path, upgraded)) {
      result.error = "升级清单 sdkVersion 失败：" +
                     manifest_path.string();
      return result;
    }
    UpgradeMetaSdkVersion(project_dir);
    result.sdk_upgraded = true;
    result.notes.push_back(
        "SDK 版本提示：工程 sdkVersion " +
        (manifest.sdk_version == 0
             ? std::string("未声明")
             : std::to_string(manifest.sdk_version)) +
        " → 宿主当前 SDK " + std::to_string(kPluginSdkVersion) +
        "，已升级写入清单与 project.meta（SDK 随宿主迭代）");
  }

  // SDK 绳包 follows the host SDK: refresh 绳包/插件SDK contents on
  // pack when sdkVersion iterated (excluded from the .rmx below).
  {
    std::string sdk_error;
    if (!EnsurePluginSdkLib(project_path, &sdk_error)) {
      result.notes.push_back("插件SDK绳包更新失败：" + sdk_error);
    }
  }

  // .t 原生形态：engine=native + 源代码/*.t -> payload aster
  // build-t --so --native-plugin 产 plugin.so 进 .rmx（源码不进
  // 包）。无 .t 源码但有预编 plugin.so 的原生工程按桌面 C 构建
  // 产物原样打包（既有链不变）。载荷编译器尚不支持新 flags 时
  // 具名失败，不假成功、不回退 C。
  result.native_plugin = manifest.tier == Tier::Native;
  bool native_built = false;
  std::string built_so_content;
  if (result.native_plugin) {
    std::vector<std::string> sources;
    const fs::path source_dir = project_dir / "源代码";
    if (fs::is_directory(source_dir, ec)) {
      for (auto it = fs::recursive_directory_iterator(source_dir, ec);
           it != fs::recursive_directory_iterator();
           it.increment(ec)) {
        if (it->is_regular_file(ec) &&
            it->path().extension() == ".t") {
          sources.push_back(it->path().string());
        }
      }
      std::sort(sources.begin(), sources.end());
    }
    const bool has_prebuilt =
        fs::is_regular_file(project_dir / "plugin.so", ec);
    if (!sources.empty()) {
      if (native_build.aster_exe.empty() ||
          !fs::is_regular_file(native_build.aster_exe, ec)) {
        result.error =
            "载荷编译器不支持 .t 原生插件（未找到载荷 aster），"
            "等编译器合流同步载荷后重试；不回退 C 构建";
        return result;
      }
      if (native_build.rope_dir.empty() ||
          !fs::is_directory(native_build.rope_dir, ec)) {
        result.error =
            ".t 原生插件构建缺基本库目录（载荷未解包或目录不"
            "存在：" +
            native_build.rope_dir + "），先构建一次任意工程解包载荷";
        return result;
      }
      const fs::path staging_so =
          project_dir / "build" / "native-plugin" / "plugin.so";
      fs::create_directories(staging_so.parent_path(), ec);
      fs::remove(staging_so, ec);
      const std::vector<std::string> argv = NativePluginBuildArgv(
          native_build.aster_exe, manifest.id, native_build.rope_dir,
          sources, staging_so.string());
      std::string output;
      const int exit_code = native_build.runner
                                ? native_build.runner(argv, &output)
                                : RunNativeBuildProcess(argv, &output);
      if (exit_code != 0 ||
          !fs::is_regular_file(staging_so, ec) ||
          fs::file_size(staging_so, ec) == 0) {
        result.error = NativePluginBuildError(
            output.empty() ? "aster 未产出 plugin.so" : output,
            exit_code);
        return result;
      }
      if (!ReadFile(staging_so, &built_so_content) ||
          built_so_content.empty()) {
        result.error = "读取构建产物 plugin.so 失败：" +
                       staging_so.string();
        return result;
      }
      native_built = true;
      result.notes.push_back(
          ".t 原生插件已构建：aster build-t --so --soname "
          "plugin.so --native-plugin " +
          manifest.id + "（源码 " +
          std::to_string(sources.size()) +
          " 个 .t，plugin.so " +
          std::to_string(built_so_content.size()) +
          " 字节；源码不进 .rmx）");
    } else if (!has_prebuilt) {
      result.error =
          "原生插件工程缺源代码/*.t（.t 契约模板）且无预编 "
          "plugin.so，无可打包产物";
      return result;
    } else {
      result.notes.push_back(
          "原生插件工程无 .t 源码，按预编 plugin.so 原样打包");
    }
  }

  // Collect package files: the whole project tree minus build
  // output, VCS, 绳包 libraries and host project metadata.
  std::vector<std::pair<std::string, std::string>> entries;
  for (auto it = fs::recursive_directory_iterator(project_dir, ec);
       it != fs::recursive_directory_iterator(); it.increment(ec)) {
    const auto& entry = *it;
    const std::string relative =
        fs::relative(entry.path(), project_dir, ec).generic_string();
    if (ec) {
      result.error = "收集插件工程文件失败：" + ec.message();
      return result;
    }
    if (IsExcludedTopLevel(relative) ||
        (native_built &&
         (relative == "plugin.so" ||
          relative.rfind("源代码/", 0) == 0))) {
      // Do not descend into excluded subtrees （绳包 can be large).
      // Native .t build: sources and any stale root plugin.so
      // stay out; the freshly built plugin.so is added below.
      if (entry.is_directory(ec)) it.disable_recursion_pending();
      continue;
    }
    if (entry.is_symlink(ec)) {
      result.error = "插件工程含符号链接，拒绝打包：" + relative;
      return result;
    }
    if (!entry.is_regular_file(ec)) continue;
    std::string content;
    if (!ReadFile(entry.path(), &content)) {
      result.error = "读取插件工程文件失败：" + relative;
      return result;
    }
    entries.push_back({relative, std::move(content)});
  }
  if (native_built) {
    entries.push_back({"plugin.so", built_so_content});
  }
  std::sort(entries.begin(), entries.end(),
            [](const auto& a, const auto& b) { return a.first < b.first; });

  // Native projects pack DIRECTLY as a PluginKit bundle inside
  // the unified .rmx (2026-12-25): bridge plugin.so + .t entry
  // under resources/legacy.so + declaration, wrapped as
  // bundle.json + targets/<target>/. No legacy package is
  // produced and install never bridge-converts it. Script
  // projects keep the Tie-manifest form.
  if (result.native_plugin) {
    if (native_build.bridge_so_path.empty() ||
        !fs::is_regular_file(native_build.bridge_so_path, ec)) {
      result.error =
          ".t 原生直打包缺宿主桥 plugin.so（bridge_so_path 未提供"
          "或不存在：" +
          native_build.bridge_so_path + "），不回退旧原生包形态";
      return result;
    }
    if (native_build.cpp_abi.empty()) {
      result.error =
          ".t 原生直打包缺宿主 cpp_abi 身份，不猜测、不回退旧"
          "原生包形态";
      return result;
    }
    std::string bridge_bytes;
    if (!ReadFile(native_build.bridge_so_path, &bridge_bytes) ||
        bridge_bytes.empty()) {
      result.error = "读取宿主桥 plugin.so 失败：" +
                     native_build.bridge_so_path;
      return result;
    }
    std::vector<LegacyPackageFile> original_files;
    for (const auto& entry : entries) {
      original_files.push_back({entry.first, entry.second});
    }
    LegacyConversionOptions options;
    options.cpp_abi = native_build.cpp_abi;
    const LegacyConversionResult direct = PrepareDirectNativePackage(
        original_files, bridge_bytes, options);
    if (!direct.ok) {
      result.error = ".t 原生直打包组装失败：" +
                     JoinErrors(direct.errors);
      return result;
    }
    const std::string version =
        !manifest.version_name.empty()
            ? manifest.version_name
            : std::to_string(manifest.version_code);
    std::string bundle_error;
    const std::vector<LegacyPackageFile> bundle =
        BuildKitBundleEntries(direct.converted_files, manifest.id,
                              version, manifest.target,
                              &bundle_error);
    if (bundle.empty()) {
      result.error = ".t 原生直打包 bundle 组装失败：" + bundle_error;
      return result;
    }
    entries.clear();
    for (const LegacyPackageFile& file : bundle) {
      entries.push_back({file.relative_path, file.content});
    }
    result.direct_native = true;
    result.notes.push_back(
        "统一 .rmx 直打包：PluginKit bundle 形态（bundle.json + "
        "targets/" +
        manifest.target +
        "/），安装按内容识别直装，不走旧包桥转换");
  }
  for (const auto& entry : entries) result.files.push_back(entry.first);

  // Original artifact form (sample): build/outputs/
  // generateTiePlugins/undefined/<项目名>.rmx; the legacy
  // build/<id>.rmx gets a compatibility copy below.
  const fs::path rmx_path = PluginRmxOutputPath(project_path);
  result.rmx_path = rmx_path.string();
  std::string zip_error;
  if (!WriteZipArchive(result.rmx_path, entries, &zip_error)) {
    result.error = "写入插件包失败：" + zip_error;
    return result;
  }
  if (result.direct_native) {
    // Validate through the same content recognition an imported
    // unified .rmx takes; digest over the bundle entries.
    const PluginPackageClassification classified =
        ClassifyPluginPackage(result.rmx_path);
    if (classified.kind != PluginPackageKind::KitBundle) {
      fs::remove(rmx_path, ec);
      result.error = "打包产物校验失败：内容识别不是 PluginKit "
                     "原生形态（" +
                     classified.error + "）";
      return result;
    }
    std::vector<LegacyPackageFile> bundle_files;
    for (const auto& entry : entries) {
      bundle_files.push_back({entry.first, entry.second});
    }
    result.payload_digest = ComputeLegacyPayloadDigest(bundle_files);
  } else {
    // Validate the produced bundle through the same inspect path
    // an imported package takes; digest from that inspection.
    const fs::path inspect_root = project_dir / "build" / ".pack-inspect";
    PluginManager inspector(inspect_root.string());
    const InspectResult inspect =
        inspector.InspectPackage(result.rmx_path);
    fs::remove_all(inspect_root, ec);
    if (!inspect.ok) {
      fs::remove(rmx_path, ec);
      result.error = "打包产物校验失败：" + JoinErrors(inspect.errors);
      return result;
    }
    result.payload_digest = inspect.payload_digest;
  }
  {
    std::error_code copy_ec;
    const fs::path legacy =
        LegacyPluginRmxOutputPath(project_path, manifest.id);
    fs::create_directories(legacy.parent_path(), copy_ec);
    fs::copy_file(rmx_path, legacy,
                  fs::copy_options::overwrite_existing, copy_ec);
    if (copy_ec) {
      result.notes.push_back("旧位置兼容副本写入失败：" +
                             legacy.string());
    }
  }
  result.ok = true;
  return result;
}

PluginProjectResult InstallPluginProjectDev(
    const std::string& project_path, const std::string& storage_root,
    const NativePluginBuildConfig& native_build) {
  PluginProjectResult result =
      PackPluginProject(project_path, native_build);
  if (!result.ok) return result;
  if (result.direct_native) {
    // Direct native packages install through PluginKit (async
    // host layer), never the registry: the caller routes
    // result.rmx_path through pluginkit_host Inspect +
    // InstallInspected granting result.requested_services.
    result.notes.push_back(
        "原生直打包已产出，调试安装走 PluginKit 直装（无热重载："
        "改源码后重新「调试运行」重建）");
    return result;
  }
  PluginManager manager(storage_root);
  const InspectResult inspect = manager.InspectPackage(result.rmx_path);
  if (!inspect.ok) {
    result.ok = false;
    result.error = "调试安装校验失败：" + JoinErrors(inspect.errors);
    return result;
  }
  Approval approval;
  std::string error;
  if (!manager.Approve(inspect, inspect.manifest.services, "",
                       &approval, &error)) {
    result.ok = false;
    result.error = "调试安装批准失败：" + error;
    return result;
  }
  if (!manager.InstallPackage(inspect, approval, &error)) {
    result.ok = false;
    result.error = "调试安装失败：" + error;
    return result;
  }
  result.installed = true;
  if (!manager.SetEnabled(result.plugin_id, true, &error)) {
    result.ok = false;
    result.error = "调试安装启用失败：" + error;
    return result;
  }
  result.enabled = true;
  if (result.native_plugin) {
    // No script hot reload for native: the worker restarts on
    // the next call and picks up the rebuilt plugin.so.
    result.notes.push_back(
        "原生插件已安装启用（无热重载：改源码后重新「调试运行」"
        "重建 plugin.so，worker 下次调用自动重拉）");
    return result;
  }
  // Hot reload: sync the entry source into the dev slot the
  // sandbox reads in dev-mode, and turn dev-mode on (same opt-in
  // file the plugin page toggles).
  std::string entry_source;
  const fs::path entry_path =
      fs::path(project_path) / inspect.manifest.main;
  if (!ReadFile(entry_path, &entry_source)) {
    result.ok = false;
    result.error = "同步开发模式入口失败，读不到：" +
                   entry_path.string();
    return result;
  }
  const fs::path dev_source = fs::path(storage_root) / "plugins" /
                              "dev" / result.plugin_id / "main.t";
  result.dev_source_path = dev_source.string();
  if (!WriteFile(dev_source, entry_source) ||
      !WriteFile(fs::path(storage_root) / "plugins" / "dev-mode",
                 "1\n")) {
    result.ok = false;
    result.error = "写入开发模式文件失败：" + dev_source.string();
    return result;
  }
  result.notes.push_back("开发模式已开启，入口已同步到 " +
                         result.dev_source_path +
                         "，保存 源代码/初始代码.t 后热重载");
  return result;
}

}  // namespace tiehuxer::core::plugin
