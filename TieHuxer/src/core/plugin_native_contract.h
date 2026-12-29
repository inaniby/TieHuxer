#pragma once

// Native-tier call contract vocabulary and result parsing
// (PluginKit migration phase 2, 2026-12-24). The self-written
// worker execution layer (plugin_native.cpp / native_worker/
// worker.c: one PIE process per plugin, socketpair JSON frames,
// private .so copies) is deleted; Lib-PluginKit owns package
// management, worker processes and contract binding, and the
// legacy bridge (src/pluginkit/bridge) forwards the old C ABI.
// What stays host-side is the business vocabulary the dispatch
// still speaks: the seven tiehuxer.host.* services and their ops,
// the per-call handler shape, completion/toolchain/build-task
// result parsing, toolchain provider resolution and result
// effects parsing. Effects are still landed by the host, never
// by the plugin.

#include <cstddef>
#include <functional>
#include <string>
#include <vector>

#include "plugin_json.h"

namespace tiehuxer::core::plugin {

// ---- Host-service vocabulary (stage 2) ----
// Seven services (plugin_manifest HostServices) mapped to callback
// ops. The app handler checks the op's service against the
// approval's granted subset on every call.
struct NativeHostServiceOp {
  const char* op;
  const char* service_id;  // tiehuxer.host.*
};
const std::vector<NativeHostServiceOp>& NativeHostServiceOps();
const NativeHostServiceOp* FindNativeHostServiceOp(
    const std::string& op);
// "" when granted, else a named refusal (unknown op / not granted).
std::string CheckNativeHostCallGrant(
    const std::string& op,
    const std::vector<std::string>& granted_services);

// Handler invoked on the application task scope for each
// host-service call during one family call (pluginkit_host
// routes by per-call token). Return false + error to refuse by
// name (the plugin sees the error, the call itself continues).
using NativeHostCallHandler =
    std::function<bool(const std::string& op, const Json& params,
                       Json* result, std::string* error)>;

// ---- Stage 3: completion source + toolchain contract ----
// Native dynamic completion: op "completion", params
// {class_name, language_id, prefix, file_path, line, column,
// settings{}}; during the call complete.context answers the same
// query (only there -- menu/toolchain calls refuse it by name).
// Result {"items":[{label,detail?,insert_text?,kind?}]} merged
// after builtin/static like the script tier; deadline is the
// typing-path 300 ms, timeout/fault = named abstention, never a
// stalled editor. Async since phase 2 (PluginKit managed
// call awaited by the completion provider, never a sync pump).
inline constexpr int kNativeCompletionDeadlineMs = 300;
inline constexpr std::size_t kMaxNativeCompletionItems = 200;
struct NativeCompletionCandidate {
  std::string label;
  std::string detail;
  std::string insert_text;  // empty = label
  std::string kind;         // keyword/snippet/type/function/
                            // property/member; empty = snippet
};
// "" on success (candidates capped at kMaxNativeCompletionItems),
// else a named refusal of the whole result (nothing half-parsed).
std::string ParseNativeCompletionResult(
    const Json& result,
    std::vector<NativeCompletionCandidate>* candidates_out);

// Toolchain contract: a native plugin declaring project.toolchain
// with tool="<id>" provides toolchain id <id>; a run config (or
// project type) declaring toolchain="<id>" dispatches to it
// instead of the host aster toolchain. Op "toolchain_build",
// params {tool, class_name, build_target, action, kind, release,
// config_id, config_title, project{name,type,path}, output_dir,
// settings{}}; output_dir is project/build/toolchain-<id> (host
// creates it). During the call diagnostics/progress/workspace/
// project host ops work as in stage 2 (complete.context and
// editor/designer ops refuse by name: no editor snapshot on the
// build path). Result {"ok":bool,"message"?,"output_path"?,
// "artifact_path"?,"runnable_path"?,"package_name"?,
// "diagnostics":[{file?,line?,column?,severity?,message}],
// "log":[...]}; paths are project-relative and must stay inside
// the project for the host to act on them (install/preview/run).
// Builds are long tasks: deadline 10 min, progress via host ops.
inline constexpr int kNativeToolchainDeadlineMs = 10 * 60 * 1000;
inline constexpr std::size_t kMaxNativeToolchainDiagnostics = 500;
struct NativeToolchainDiagnostic {
  std::string file;
  int line = 0;
  int column = 0;
  std::string severity;  // 信息/警告/错误/成功/调试/提示 or empty
  std::string message;
};
struct NativeToolchainResult {
  bool ok = false;
  std::string message;
  std::string output_path;    // project-relative product
  std::string artifact_path;  // project-relative installable
  std::string runnable_path;  // project-relative executable
  std::string package_name;
  std::vector<NativeToolchainDiagnostic> diagnostics;
  std::vector<std::string> log_lines;
};
std::string ParseNativeToolchainResult(
    const Json& result, NativeToolchainResult* result_out);

// Provider resolution over declared project.toolchain entries.
// Exactly one enabled native provider may claim a tool id;
// duplicates, a disabled-only provider, and no provider are all
// named refusals (the host never falls back to aster silently).
struct NativeToolchainDeclRef {
  std::string plugin_id;
  std::string class_name;
  std::string tool;
  bool native_tier = false;
  bool enabled = false;
};
std::string ResolveNativeToolchain(
    const std::vector<NativeToolchainDeclRef>& decls,
    const std::string& tool, NativeToolchainDeclRef* provider_out);

// ---- Result effects (stage 2) ----
// result.effects[] entries the host lands after the call, same
// discipline as script effects. Unknown/malformed entries refuse
// the whole effects list by name (nothing lands half-parsed).
struct NativeEffect {
  std::string type;     // replace_selection/request_delete/
                        // write_text/notify
  std::string text;     // replace_selection/notify
  std::string path;     // request_delete/write_text (project-rel)
  std::string content;  // write_text
};
inline constexpr std::size_t kMaxNativeEffects = 16;
std::string ParseNativeEffects(const Json& result,
                               std::vector<NativeEffect>* effects_out);

struct NativeCallResult {
  bool ok = false;
  Json result;        // result object when ok
  std::string error;  // named refusal/failure when !ok
  // PluginKit does not report worker spawns; kept false/-1 so
  // probe logs keep their shape across the migration.
  bool worker_spawned = false;
  int spawn_ms = -1;
};
}  // namespace tiehuxer::core::plugin
