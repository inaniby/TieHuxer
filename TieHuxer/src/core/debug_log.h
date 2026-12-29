#pragma once

#include <string>
#include <vector>

namespace tiehuxer::core {

// Debug-app runtime log channel, producer injection
// (research/DEBUG-LOG-CHANNEL.md). Pure host/basic-library layer:
// the compiler has no --debug-log-channel switch, so a debug build
// swaps two basic-library files for double-writing variants and
// adds one generated injection file to the explicit source list.
// Release builds inject nothing and compile the original files.
//
// Retention: the provider fragment is declared on 控制台 in
// the console replacement (a class reach-front keeps); since
// compiler 4a0c5dc the fragment-referenced provider class is a
// whole-surface reach root, so no @全局类 annotation is needed
// and onCreate runs before the app.

/// Host package the producer broadcasts to / permission it holds.
inline constexpr const char* kDebugLogHostPackage = "com.inanib.aster";
inline constexpr const char* kDebugLogPermission =
    "com.inanib.aster.permission.DEBUG_LOG";
inline constexpr const char* kDebugLogProviderClass =
    "AsterDebugLogProvider";

/// Fresh debug-session token: 32 lowercase hex chars from
/// /dev/urandom. Rotated on every debug build; the host receiver
/// validates against the token file written beside app.log.
std::string GenerateDebugLogToken();

/// True for a token this module would embed (32 lowercase hex).
bool IsValidDebugLogToken(const std::string& token);

/// Per-project log identity (user 2026-12-19: 日志按当前项目获取,
/// not everything mixed): "p" + 16 lowercase hex of FNV-1a-64 over
/// the normalized project path. Embedded in the debug product at
/// build time, carried as the broadcast "project" extra, and used
/// by the host receiver + 日志页 to keep each project's runtime
/// log in its own file (app-<id>.log / token-<id>.txt), so two
/// projects' logs never interleave and switching project just
/// re-reads that project's file. Empty path -> empty id (legacy
/// app.log). Rebuilding after a move/rename re-embeds the new id.
std::string DebugLogProjectId(const std::string& project_path);
bool IsValidDebugLogProjectId(const std::string& project_id);
/// "app-<id>.log" for a valid id, legacy "app.log" otherwise.
std::string DebugLogLogFileName(const std::string& project_id);
/// "token-<id>.txt" for a valid id, legacy "token.txt" otherwise.
std::string DebugLogTokenFileName(const std::string& project_id);

/// Basic-library files a debug build replaces with the generated
/// double-writing variants (matched by file name anywhere under
/// the stdlib tree). Everything else compiles as shipped.
bool IsDebugLogReplacedStdlibFile(const std::string& path);

struct DebugLogInjection {
  std::string token;
  std::string project_id;
  std::string dir;                  // staging dir the files live in
  std::vector<std::string> files;   // generated .t sources, in order
};

/// Writes the three generated .t sources (provider+holder,
/// 调试操作 replacement, 控制台 replacement) into `staging_dir`
/// (created; stale generated files overwritten) with `token`, the
/// app `package_name` (provider authority) and `project_id`
/// (DebugLogProjectId; empty = legacy unscoped) embedded. Every
/// broadcast carries token + project so the host files lines
/// under the owning project only.
/// Returns false and sets `error` on invalid input or I/O failure;
/// the caller then fails the debug build rather than silently
/// shipping a product without the log channel.
bool PrepareDebugLogInjection(const std::string& staging_dir,
                              const std::string& package_name,
                              const std::string& token,
                              const std::string& project_id,
                              DebugLogInjection* out, std::string* error);

/// True when aster's build log shows an injected log-channel
/// method failed @code-leaf degrade ("peer 调试操作 method
/// 调试输出 code leaf not degraded (placeholder remains)"): the
/// product would silently drop every log line, so the caller
/// fails the debug build instead of installing it. `offender`
/// receives the first matching log line when non-null.
bool DebugLogInjectionNotDegraded(const std::string& build_log,
                                  std::string* offender);

/// Persists the session token where DebugLogReceiver reads it:
/// `<log_dir>/<file_name>` (log_dir created; file_name from
/// DebugLogTokenFileName, per project so building project B does
/// not cut off project A's still-running debug app). Written via
/// a temp file + rename so a broadcast never sees a half-written
/// token.
bool WriteDebugLogTokenFile(const std::string& log_dir,
                            const std::string& token,
                            const std::string& file_name = "token.txt");

}  // namespace tiehuxer::core
