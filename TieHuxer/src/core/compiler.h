#pragma once

#include <atomic>
#include <functional>
#include <string>
#include <vector>

namespace tiehuxer::core {

struct Diagnostic {
  std::string file;
  int line = 0;
  int column = 0;
  bool is_error = true;
  std::string message;
};

/// Build targets behind the editor run button. ApkActivity is the
/// 安卓窗口 carrier, ApkNative the 安卓原生窗口 carrier; LinuxElf
/// produces an AArch64 ELF in the project build dir for the terminal
/// (aster build-t); Webpage is reserved (library selection exists,
/// no aster webpage backend yet, builds fail closed by name).
enum class BuildTarget { ApkActivity, ApkNative, LinuxElf, Webpage };

// Declared build_target id (ProjectTypeDecl/RunConfigDecl) <->
// host target. Parse returns false for "" / unknown ids: the
// caller fails the build closed by name instead of guessing.
bool ParseBuildTarget(const std::string& build_target,
                      BuildTarget* out);
const char* BuildTargetId(BuildTarget target);

struct CompileRequest {
  std::string project_path;
  std::string entry_file;  // relative to project_path
  bool release = false;
  BuildTarget target = BuildTarget::ApkActivity;
  std::string package_name;  // empty: project.json/meta or derived
  std::string label;         // empty: project.json/meta app_name
  // Storage root holding the global 绳包 store
  // (Libs/Tiecode/{Android,Linux,Html}, legacy libs/ fallback)
  // for build-time
  // verification of project 绳包 copies against the installed
  // official copy (绳包 read-only rule); empty skips third-party
  // verification (builtin basic libraries always verify against
  // the payload).
  std::string libs_storage_root;
  // Fine build-task anchors to pause aster at (--stage-hooks,
  // APK targets only; empty = no hooks, pipeline unchanged).
  std::vector<std::string> stage_anchors;
};

struct CompileResult {
  bool ok = false;
  std::string log;
  std::string apk_path;  // APK targets only; empty otherwise
  std::vector<Diagnostic> diagnostics;
  std::string package_name;  // resolved package (APK targets)
  std::string label;         // resolved label (APK targets)
  std::string output_path;   // APK or ELF output, when produced
  // LinuxElf only: copy of the ELF in the app-private dir, the
  // path the terminal can actually exec. The project build dir
  // lives on /sdcard, which Android mounts noexec (device-measured
  // 2026-12-17: exec from /sdcard/AsterIDE/.../build exits 126,
  // the same ELF runs from a private dir). Empty when staging
  // failed (the build log says so by name).
  std::string runnable_path;
  int exit_code = -1;        // aster exit code; -2 when cancelled
  long long elapsed_ms = 0;  // aster subprocess wall time
  bool cancelled = false;
  bool debug_log_injected = false;  // debug APK: log channel in product
};

/// One log line at a time, called on the compiling thread.
using LogCallback = std::function<void(const std::string& line)>;

/// Fine-anchor stage hook decision: proceed=false aborts the
/// build with message named by aster; assets_dir (before_package
/// only) names a directory whose files enter the APK assets/.
struct StageDecision {
  bool proceed = true;
  std::string message;
  std::string assets_dir;
};
/// Called on the compiling thread when aster pauses at a
/// declared stage anchor; blocks aster until it returns (the
/// host runs that anchor's plugin tasks meanwhile). context_json
/// is aster's stage context object text.
using StageCallback = std::function<StageDecision(
    const std::string& anchor, const std::string& context_json)>;

/// Parses one aster stage-hook event line
/// (`aster stage-hook: {"anchor":"after_dex","context":{...}}`).
/// False for any other line (including the acknowledged echo).
bool ParseStageHookLine(const std::string& line,
                        std::string* anchor,
                        std::string* context_json);

/// Extracts file:line[:column] diagnostics from aster stderr text.
/// build-t-apk has no structured diagnostics yet, so the host parses
/// the text form (both "path.t:12:3: msg" and "TD-F-201 at 3:4: msg").
std::vector<Diagnostic> ParseDiagnostics(const std::string& log);

/// True for a dotted package name aster/Android accept.
bool IsValidPackageName(const std::string& package_name);

/// Deterministic package name derived from a project name (ASCII kept,
/// non-ASCII folded into a hash suffix) under com.inanib.app.
std::string DerivePackageName(const std::string& project_name);

/// Compiler backend boundary. The real backend is the Aster .t
/// compiler subprocess (DECISIONS D-2); StubCompiler remains for host
/// tests and for when the payload has not been extracted yet.
class CompilerBackend {
 public:
  virtual ~CompilerBackend() = default;
  virtual CompileResult Compile(const CompileRequest& request) = 0;
  virtual std::string Name() const = 0;
};

class StubCompiler final : public CompilerBackend {
 public:
  CompileResult Compile(const CompileRequest& request) override;
  std::string Name() const override { return "Aster .t（桩）"; }
};

/// Payload layout for the approved D-2 form: aster as an arm64 PIE
/// executable shipped as libaster.so in jniLibs, extractNativeLibs=true,
/// executed from nativeLibraryDir; payload data (runtime+hal siblings,
/// stdlib-t, extra_java, extra_xml, 依赖库, android.jar) extracted
/// under <data_dir>/compiler/ on first run with the relative layout
/// preserved (annotations resolve ../../extra_java etc.).
struct CompilerPayload {
  std::string native_lib_dir;  // ApplicationInfo.nativeLibraryDir
  std::string data_dir;        // app private data dir (payload extract root)
  std::string key_dir;         // ASTER_KEY_DIR (stable signing keys)

  std::string CompilerExe() const;   // <native_lib_dir>/libaster.so
  std::string PayloadRoot() const;   // <data_dir>/compiler
  std::string RuntimeDir() const;    // <data_dir>/compiler/runtime
  std::string AndroidJar() const;    // <data_dir>/compiler/android.jar
  std::string StdlibDir() const;     // <data_dir>/compiler/stdlib-t
  // Linux/webpage basic libraries (payload/PROVENANCE.md): Linux
  // carries the compiler-branch adapted stdlib-t-linux (branch
  // stdlib-t-linux, ASTER-READY generated by package-payload);
  // webpage is still an empty placeholder.
  std::string StdlibLinuxDir() const;    // .../stdlib-t-linux
  std::string StdlibWebpageDir() const;  // .../stdlib-t-webpage
  // HUI rope official copy (stage-G distribution shape); opt-in
  // per project, materialized to 绳包/HuxerUI基本库 on reference.
  std::string HuiLibDir() const;  // .../绳包/HuxerUI基本库
  std::string CacheDir() const;          // <data_dir>/compiler-cache
};

/// Basic-library directory for a build target: 安卓 targets use the
/// adapted stdlib-t, LinuxElf stdlib-t-linux, Webpage
/// stdlib-t-webpage.
std::string BasicLibraryDir(const CompilerPayload& payload,
                            BuildTarget target);

/// True when the target's basic library may be fed to aster. The
/// Android library always may. Linux/webpage libraries may only
/// when the staged library carries the ASTER-READY marker: the
/// original 结绳 .tlb form (C++ embedded code) is not parseable
/// by the Aster .t frontend (host-verified 2026-12-17) and is not
/// shipped. The adapted Linux library (branch stdlib-t-linux) has
/// no marker in-tree, so package-payload.sh generates ASTER-READY
/// when staging it; without the marker (older extracted payload)
/// the host fails those builds closed by name instead of feeding
/// aster files it cannot parse.
bool BasicLibraryReady(const CompilerPayload& payload, BuildTarget target);

/// Linux ELF argv: `aster build-t --linux <sources...> -o <output>`.
/// `sources` must already be ordered basic-library files first
/// (sorted), project files next, entry file last -- the same order
/// APK builds use. --linux makes aster apply the Linux entry
/// convention （启动类.启动方法） and bring in stdlib-t-linux/控制台.t;
/// because the host already lists that file explicitly, aster sees
/// it in the list and does not search for or duplicate it, so the
/// payload layout (libaster.so in nativeLibraryDir, library under
/// <data>/compiler/) needs no cwd/exe-relative lookup.
std::vector<std::string> LinuxElfArgv(
    const std::string& exe, const std::vector<std::string>& sources,
    const std::string& output);

/// 修改属性 宏定义 field -> compiler --define arguments
/// (compiler 28d0c73: --define NAME[=VALUE] repeatable, exposed
/// as 构建定义.NAME; not conditional compilation). Entries split
/// on , ; ， ； and newlines, trimmed, empties dropped. Invalid
/// entries pass through verbatim so the compiler rejects them by
/// name instead of the host silently swallowing a typo.
std::vector<std::string> ParseMacroDefines(const std::string& macros);

/// Stages a built Linux ELF into <data_dir>/linux-bin/<project>
/// (app-private, exec-allowed) with owner-exec permission, because
/// the project build dir on /sdcard is mounted noexec and the
/// terminal cannot run the ELF from there. Returns false with a
/// named error when the copy cannot be made.
bool StageLinuxRunnableElf(const std::string& elf_path,
                           const std::string& data_dir,
                           const std::string& project_name,
                           std::string* runnable_path,
                           std::string* error);

struct PayloadStatus {
  bool compiler_exe_present = false;
  bool runtime_present = false;
  bool android_jar_present = false;
  bool stdlib_present = false;
  // Informational: staged Linux/webpage library dirs (placeholder
  // until ASTER-READY). Not part of Ready(): an older extracted
  // payload without them must not degrade Android builds to stub.
  bool linux_stdlib_present = false;
  bool webpage_stdlib_present = false;
  bool Ready() const {
    return compiler_exe_present && runtime_present && android_jar_present &&
           stdlib_present;
  }
};

/// Facade the UI talks to. One-shot aster subprocess per build
/// (build-t-apk / build-t), stderr streamed line by line to the log
/// callback; Cancel() kills the child. Compile() blocks the calling
/// thread — the UI runs it on a worker and posts log lines back.
/// When the payload is absent (host tests, extraction not done yet)
/// it falls back to the stub and says so in the log.
class CompilerService {
 public:
  explicit CompilerService(CompilerPayload payload);

  PayloadStatus CheckPayload() const;
  bool busy() const { return busy_.load(); }
  void Cancel();

  CompileResult Compile(const CompileRequest& request);
  CompileResult Compile(const CompileRequest& request,
                        const LogCallback& on_log);
  CompileResult Compile(const CompileRequest& request,
                        const LogCallback& on_log,
                        const StageCallback& on_stage);

 private:
  CompileResult CompileReal(const CompileRequest& request,
                            const LogCallback& on_log,
                            const StageCallback& on_stage);

  CompilerPayload payload_;
  StubCompiler stub_;
  std::atomic<bool> busy_{false};
  std::atomic<bool> cancel_{false};
  std::atomic<int> child_pid_{0};
};

}  // namespace tiehuxer::core
