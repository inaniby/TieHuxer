#pragma once

// Plugin project build actions (2026-12-19): a 插件工程
// (tiehuxer.plugin / tieapp_plugin) is a plugin package under
// development with the same architecture as android/linux/web
// projects -- entry source 源代码/初始代码.t, 绳包/ alongside,
// META-INF/program.json at the root declaring main=源代码/初始代码.t.
// The builtin manager declares build_target=plugin_rmx
// and run actions plugin_dev / plugin_pack; the host dispatches
// them here, never to the aster compiler (plugin_rmx is not a
// CompileTarget).
//
// SDK iteration: the SDK (template + 宿主接口.t + manifest schema)
// versions with the host (kPluginSdkVersion). New projects record
// the current version; packing an older project upgrades the
// recorded sdkVersion (manifest + project.meta) to the host's and
// reports it in notes; a project recorded against a newer SDK
// fails closed by name instead of packing against unknown surface.

#include <functional>
#include <string>
#include <vector>

namespace tiehuxer::core::plugin {

struct PluginProjectResult {
  bool ok = false;
  std::string plugin_id;
  std::string plugin_name;
  std::string rmx_path;        // build/outputs/generateTiePlugins/undefined/<项目名>.rmx
  std::string payload_digest;  // InspectPackage digest of the .rmx
  std::vector<std::string> files;  // packed relative paths, sorted
  int sdk_version_from = 0;    // as recorded before this pack (0=absent)
  int sdk_version_to = 0;      // kPluginSdkVersion on success
  bool sdk_upgraded = false;
  bool native_plugin = false;  // manifest engine=native (.t 原生形态）
  // Native packs are PluginKit bundle form inside the unified
  // .rmx (bundle.json + targets/), authored directly at pack
  // time (2026-12-25); script packs stay Tie-manifest form.
  bool direct_native = false;
  std::vector<std::string> requested_services;  // manifest services
  // Dev install only:
  bool installed = false;
  bool enabled = false;
  std::string dev_source_path;  // <storage>/plugins/dev/<id>/main.t
  std::vector<std::string> notes;  // human lines for the build log
  std::string error;
};

// Packs a plugin project into build/outputs/generateTiePlugins/
// undefined/<项目名>.rmx (legacy build/<id>.rmx compatibility
// copy retained): manifest parsed and sdkVersion upgraded
// first, project files collected (excluding top-level build/,
// .git/, .cache/, 绳包/, project.meta, project.json), written with
// WriteZipArchive, then the produced .rmx is validated through
// PluginManager::InspectPackage (digest from that inspection).
// Builtin plugin ids are refused.
// Old-layout migration (pre-2026-12-19 12:10 projects kept the
// entry at root main.t with manifest main="main.t"): move it to
// 源代码/初始代码.t and rewrite manifest main, preserving the rest of
// the manifest text. No-op when already migrated, when there is
// no manifest, or when the manifest does not parse (pack reports
// that by name). Both root and 源代码 copies present is a named
// error, never an overwrite. Called on project open and at the
// start of PackPluginProject; notes (when non-null) get a human
// line when a migration happened.
bool MigratePluginProjectLayout(const std::string& project_path,
                                std::vector<std::string>* notes,
                                std::string* error);

// .t 原生插件形态 (2026-12-22, user decision): a plugin project
// whose manifest declares engine:"native" and whose 源代码/*.t
// implements the contract template （类 原生插件， @静态 方法
// 调用（操作， 参数）: 文本 必填、标识（）可选， host 回调
// 原生宿主.调用） is built by the payload aster into plugin.so:
//
//   aster build-t --so --soname plugin.so
//         --native-plugin <id> --rope <基本库目录>
//         <源代码/*.t...> -o <staging>/plugin.so
//
// and packed as META-INF/program.json + plugin.so (engine stays
// "native", sources do not enter the .rmx). The shipped payload
// compiler (28d0c73) does not know these flags yet: the build
// then fails closed by name （载荷编译器不支持 .t 原生插件，等
// 合流同步）, never fakes success and never falls back to a C
// build. A native project with a prebuilt plugin.so and no .t
// sources packs as-is (desktop C build drop-in, unchanged).
struct NativePluginBuildConfig {
  std::string aster_exe;  // payload libaster.so (nativeLibraryDir)
  std::string rope_dir;   // payload 基本库目录 (stdlib-t-linux)
  // Direct native pack (unified .rmx): host-shipped bridge .so
  // and host cpp_abi identity stamped into the PluginKit bundle.
  // Both required for a native pack; empty fails closed by name
  // (a direct package without the bridge cannot run, and a
  // guessed cpp_abi would install nowhere).
  std::string bridge_so_path;
  std::string cpp_abi;
  // Test seam: run argv, capture combined output, return exit
  // code. Empty = real fork/exec capture.
  std::function<int(const std::vector<std::string>& argv,
                    std::string* output)>
      runner;
};

// Pure argv assembly for the build above (host-testable).
std::vector<std::string> NativePluginBuildArgv(
    const std::string& aster_exe, const std::string& plugin_id,
    const std::string& rope_dir,
    const std::vector<std::string>& sources,
    const std::string& output_so);

// Pure failure wording: an aster that rejects the new flags
// (unknown option / --native-plugin / --so / --rope / --soname)
// is named as payload-not-supporting-yet; anything else is a
// plain build failure carrying the compiler output tail.
std::string NativePluginBuildError(const std::string& output,
                                   int exit_code);

PluginProjectResult PackPluginProject(
    const std::string& project_path,
    const NativePluginBuildConfig& native_build = {});

// 调试运行 for a plugin project: pack, then Inspect -> Approve
// (manifest services granted) -> Install -> SetEnabled(true) into
// plugins_root, sync the entry source to
// <storage_root>/plugins/dev/<id>/main.t and turn dev-mode on, so the
// script sandbox hot-reloads on every save (same dev path the
// plugin page toggles). Native (.t) projects install+enable the
// same way but have no hot reload: the worker restarts on the
// next call, and re-running 调试运行 rebuilds plugin.so.
// Builtin plugin ids are refused.
PluginProjectResult InstallPluginProjectDev(
    const std::string& project_path, const std::string& storage_root,
    const NativePluginBuildConfig& native_build = {});

}  // namespace tiehuxer::core::plugin
