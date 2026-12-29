#include "compiler.h"

#include "debug_log.h"
#include "log_event.h"

#include "pinyin_table.h"
#include "project_store.h"
#include "tie_lib.h"

#include <algorithm>
#include <cerrno>
#include <cstdint>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>

#if defined(__unix__) || defined(__APPLE__) || defined(__ANDROID__)
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
extern char** environ;
#define TIEHUXER_HAVE_FORK 1
#endif

namespace tiehuxer::core {
namespace fs = std::filesystem;
namespace {

std::string ReadText(const fs::path& path) {
  std::ifstream in(path, std::ios::binary);
  if (!in) return {};
  std::ostringstream buffer;
  buffer << in.rdbuf();
  return buffer.str();
}

bool EndsWithT(const fs::path& path) {
  const std::string name = path.filename().string();
  return name.size() > 2 && name.compare(name.size() - 2, 2, ".t") == 0;
}

// All .t files under root (sorted), skipping build/cache output dirs.
std::vector<std::string> CollectTFiles(const fs::path& root,
                                       bool skip_output_dirs) {
  std::vector<std::string> files;
  std::error_code ec;
  if (!fs::exists(root, ec)) return files;
  for (auto it = fs::recursive_directory_iterator(root, ec);
       it != fs::recursive_directory_iterator(); it.increment(ec)) {
    if (ec) break;
    const fs::path path = it->path();
    if (it->is_directory(ec)) {
      const std::string name = path.filename().string();
      if (skip_output_dirs &&
          (name == "build" || name == ".cache" || name == ".tiecode" ||
           name == ".aster-t-cache" || name == ".git")) {
        it.disable_recursion_pending();
      }
      continue;
    }
    if (it->is_regular_file(ec) && EndsWithT(path)) {
      files.push_back(path.string());
    }
  }
  std::sort(files.begin(), files.end());
  return files;
}

bool IsDigit(char c) { return c >= '0' && c <= '9'; }

std::string JsonEscape(const std::string& value) {
  std::string out;
  for (char c : value) {
    if (c == '"' || c == '\\') {
      out += '\\';
      out += c;
    } else if (c == '\n') {
      out += "\\n";
    } else {
      out += c;
    }
  }
  return out;
}

}  // namespace

bool ParseStageHookLine(const std::string& line,
                        std::string* anchor,
                        std::string* context_json) {
  static const std::string kPrefix = "aster stage-hook: {";
  if (line.rfind(kPrefix, 0) != 0) return false;
  const std::string anchor_key = "\"anchor\":\"";
  const std::size_t at = line.find(anchor_key, kPrefix.size());
  if (at == std::string::npos) return false;
  const std::size_t begin = at + anchor_key.size();
  const std::size_t end = line.find('"', begin);
  if (end == std::string::npos) return false;
  const std::string context_key = "\"context\":";
  const std::size_t cat = line.find(context_key, end);
  if (cat == std::string::npos) return false;
  std::size_t cbegin = cat + context_key.size();
  while (cbegin < line.size() && line[cbegin] == ' ') ++cbegin;
  if (cbegin >= line.size() || line[cbegin] != '{') return false;
  // Balanced-object scan (strings may carry braces).
  int depth = 0;
  bool in_string = false;
  for (std::size_t i = cbegin; i < line.size(); ++i) {
    const char c = line[i];
    if (in_string) {
      if (c == '\\') {
        ++i;
      } else if (c == '"') {
        in_string = false;
      }
      continue;
    }
    if (c == '"') {
      in_string = true;
    } else if (c == '{') {
      ++depth;
    } else if (c == '}' && --depth == 0) {
      *anchor = line.substr(begin, end - begin);
      *context_json = line.substr(cbegin, i - cbegin + 1);
      return true;
    }
  }
  return false;
}

std::vector<Diagnostic> ParseDiagnostics(const std::string& log) {
  std::vector<Diagnostic> out;
  std::istringstream lines(log);
  std::string line;
  while (std::getline(lines, line)) {
    // Form 1: <path>.t:<line>[:<col>][:] <message>
    std::size_t search = 0;
    bool matched = false;
    while (!matched) {
      const std::size_t dot = line.find(".t:", search);
      if (dot == std::string::npos) break;
      std::size_t pos = dot + 3;
      if (pos >= line.size() || !IsDigit(line[pos])) {
        search = dot + 3;
        continue;
      }
      int line_no = 0;
      while (pos < line.size() && IsDigit(line[pos])) {
        line_no = line_no * 10 + (line[pos++] - '0');
      }
      int column = 0;
      if (pos + 1 < line.size() && line[pos] == ':' &&
          IsDigit(line[pos + 1])) {
        ++pos;
        while (pos < line.size() && IsDigit(line[pos])) {
          column = column * 10 + (line[pos++] - '0');
        }
      }
      // File path: backtrack to whitespace/quote boundary.
      std::size_t start = dot;
      while (start > 0) {
        const char c = line[start - 1];
        if (c == ' ' || c == '\t' || c == '"' || c == '\'' || c == '(') {
          break;
        }
        --start;
      }
      std::string message = line.substr(pos);
      const std::size_t first = message.find_first_not_of(": \t");
      message = first == std::string::npos ? std::string{}
                                           : message.substr(first);
      Diagnostic diag;
      diag.file = line.substr(start, dot + 2 - start);
      diag.line = line_no;
      diag.column = column;
      diag.message = message.empty() ? line : message;
      bool duplicate = false;
      for (const auto& seen : out) {
        duplicate = duplicate || (seen.file == diag.file &&
                                  seen.line == diag.line &&
                                  seen.column == diag.column);
      }
      if (!duplicate) out.push_back(std::move(diag));
      matched = true;
    }
    if (matched) continue;
    // Form 2: TD-F-201 at 3:4: <message> (diagnose-t style, no file).
    const std::size_t at = line.find(" at ");
    if (at != std::string::npos && line.find("TD-") != std::string::npos) {
      std::size_t pos = at + 4;
      if (pos < line.size() && IsDigit(line[pos])) {
        int line_no = 0;
        while (pos < line.size() && IsDigit(line[pos])) {
          line_no = line_no * 10 + (line[pos++] - '0');
        }
        int column = 0;
        if (pos + 1 < line.size() && line[pos] == ':' &&
            IsDigit(line[pos + 1])) {
          ++pos;
          while (pos < line.size() && IsDigit(line[pos])) {
            column = column * 10 + (line[pos++] - '0');
          }
        }
        Diagnostic diag;
        diag.line = line_no;
        diag.column = column;
        diag.message = line;
        out.push_back(std::move(diag));
      }
    }
  }
  return out;
}

bool ParseBuildTarget(const std::string& build_target,
                      BuildTarget* out) {
  if (build_target == "apk_activity") *out = BuildTarget::ApkActivity;
  else if (build_target == "apk_native") *out = BuildTarget::ApkNative;
  else if (build_target == "linux_elf") *out = BuildTarget::LinuxElf;
  else if (build_target == "webpage") *out = BuildTarget::Webpage;
  else return false;
  return true;
}

const char* BuildTargetId(BuildTarget target) {
  switch (target) {
    case BuildTarget::ApkActivity: return "apk_activity";
    case BuildTarget::ApkNative: return "apk_native";
    case BuildTarget::LinuxElf: return "linux_elf";
    case BuildTarget::Webpage: return "webpage";
  }
  return "?";
}

bool IsValidPackageName(const std::string& package_name) {
  if (package_name.empty() || package_name.size() > 200) return false;
  int segments = 0;
  std::size_t start = 0;
  while (start <= package_name.size()) {
    const std::size_t dot = package_name.find('.', start);
    const std::string segment = package_name.substr(
        start, dot == std::string::npos ? std::string::npos : dot - start);
    if (segment.empty()) return false;
    const char first = segment[0];
    if (!((first >= 'a' && first <= 'z') || (first >= 'A' && first <= 'Z') ||
          first == '_')) {
      return false;
    }
    for (const char c : segment) {
      const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                      (c >= '0' && c <= '9') || c == '_';
      if (!ok) return false;
    }
    ++segments;
    if (dot == std::string::npos) break;
    start = dot + 1;
  }
  return segments >= 2;
}

std::string DerivePackageName(const std::string& project_name) {
  // Chinese name -> full pinyin segment （我的应用 ->
  // wodeyingyong, user 2026-12-20; replaces the old hash segment),
  // English as-is lowercased/legalised. Pinyin data is the
  // completion table (primary reading); a character outside the
  // table is skipped, and a name with nothing derivable keeps the
  // stable hash form so the package identity never breaks.
  std::string segment;
  for (std::size_t i = 0; i < project_name.size();) {
    const auto b0 = static_cast<unsigned char>(project_name[i]);
    if (b0 < 0x80) {
      ++i;
      if ((b0 >= 'a' && b0 <= 'z') || (b0 >= '0' && b0 <= '9')) {
        segment.push_back(static_cast<char>(b0));
      } else if (b0 >= 'A' && b0 <= 'Z') {
        segment.push_back(static_cast<char>(b0 - 'A' + 'a'));
      } else if (b0 == '_' || b0 == '-') {
        segment.push_back('_');
      }
      continue;
    }
    char32_t cp = 0;
    std::size_t len = 1;
    if (b0 >= 0xF0 && i + 3 < project_name.size()) {
      cp = ((b0 & 0x07) << 18) |
           ((static_cast<unsigned char>(project_name[i + 1]) & 0x3F) << 12) |
           ((static_cast<unsigned char>(project_name[i + 2]) & 0x3F) << 6) |
           (static_cast<unsigned char>(project_name[i + 3]) & 0x3F);
      len = 4;
    } else if (b0 >= 0xE0 && i + 2 < project_name.size()) {
      cp = ((b0 & 0x0F) << 12) |
           ((static_cast<unsigned char>(project_name[i + 1]) & 0x3F) << 6) |
           (static_cast<unsigned char>(project_name[i + 2]) & 0x3F);
      len = 3;
    } else if (b0 >= 0xC0 && i + 1 < project_name.size()) {
      cp = ((b0 & 0x1F) << 6) |
           (static_cast<unsigned char>(project_name[i + 1]) & 0x3F);
      len = 2;
    }
    i += len;
    if (cp == 0) continue;
    const auto* begin = std::begin(kPinyinTable);
    const auto* end = std::end(kPinyinTable);
    const auto* it = std::lower_bound(
        begin, end, cp,
        [](const PinyinEntry& entry, char32_t value) {
          return entry.cp < value;
        });
    if (it != end && it->cp == cp) {
      // Primary reading only (first syllable).
      for (const char* r = it->readings; *r && *r != ' '; ++r) {
        segment.push_back(*r);
      }
    }
  }
  while (!segment.empty() && segment.front() == '_') segment.erase(0, 1);
  if (segment.empty()) {
    std::uint32_t hash = 2166136261u;
    for (const unsigned char c : project_name) {
      hash ^= c;
      hash *= 16777619u;
    }
    char suffix[16];
    std::snprintf(suffix, sizeof(suffix), "app%08x", hash);
    segment = suffix;
  } else if (segment[0] >= '0' && segment[0] <= '9') {
    segment = "app" + segment;
  }
  if (segment.size() > 40) segment.resize(40);
  return "com.inanib.app." + segment;
}

CompileResult StubCompiler::Compile(const CompileRequest& request) {
  CompileResult result;
  const fs::path entry = fs::path(request.project_path) / request.entry_file;
  std::error_code ec;
  if (!fs::exists(entry, ec)) {
    result.ok = false;
    result.log = "入口文件不存在：" + entry.string();
    result.diagnostics.push_back(
        {request.entry_file, 0, 0, true, "入口文件不存在"});
    return result;
  }
  result.ok = true;
  result.log = "已校验入口 " + request.entry_file +
               "。编译载荷未就绪（P2 载荷：libaster.so + runtime/hal + "
               "android.jar + stdlib-t），未执行真实编译。";
  return result;
}

std::string CompilerPayload::CompilerExe() const {
  return (fs::path(native_lib_dir) / "libaster.so").string();
}
std::string CompilerPayload::PayloadRoot() const {
  return (fs::path(data_dir) / "compiler").string();
}
std::string CompilerPayload::RuntimeDir() const {
  return (fs::path(PayloadRoot()) / "runtime").string();
}
std::string CompilerPayload::AndroidJar() const {
  return (fs::path(PayloadRoot()) / "android.jar").string();
}
std::string CompilerPayload::StdlibDir() const {
  return (fs::path(PayloadRoot()) / "stdlib-t").string();
}
std::string CompilerPayload::StdlibLinuxDir() const {
  return (fs::path(PayloadRoot()) / "stdlib-t-linux").string();
}
std::string CompilerPayload::StdlibWebpageDir() const {
  return (fs::path(PayloadRoot()) / "stdlib-t-webpage").string();
}
std::string CompilerPayload::HuiLibDir() const {
  return (fs::path(PayloadRoot()) / "绳包" / "HuxerUI基本库").string();
}

std::string BasicLibraryDir(const CompilerPayload& payload,
                            BuildTarget target) {
  switch (target) {
    case BuildTarget::LinuxElf:
      return payload.StdlibLinuxDir();
    case BuildTarget::Webpage:
      return payload.StdlibWebpageDir();
    case BuildTarget::ApkActivity:
    case BuildTarget::ApkNative:
      return payload.StdlibDir();
  }
  return payload.StdlibDir();
}

bool BasicLibraryReady(const CompilerPayload& payload, BuildTarget target) {
  std::error_code ec;
  const fs::path dir = BasicLibraryDir(payload, target);
  if (!fs::is_directory(dir, ec)) return false;
  if (target == BuildTarget::ApkActivity ||
      target == BuildTarget::ApkNative) {
    return true;
  }
  // Linux/webpage: only the compiler-side adapted library (marker
  // file) may be fed to aster; the original 结绳 .tlb form is
  // C++ embedded code the .t frontend cannot parse and is not
  // shipped (user decision 2026-12-17). The adapted Linux library
  // (branch stdlib-t-linux 73ba161) carries no marker in-tree;
  // package-payload.sh generates ASTER-READY when staging it.
  return fs::is_regular_file(dir / "ASTER-READY", ec);
}

std::vector<std::string> LinuxElfArgv(
    const std::string& exe, const std::vector<std::string>& sources,
    const std::string& output) {
  std::vector<std::string> argv;
  argv.push_back(exe);
  argv.push_back("build-t");
  argv.push_back("--diagnostics-json");
  argv.push_back("--linux");
  for (const auto& source : sources) argv.push_back(source);
  argv.push_back("-o");
  argv.push_back(output);
  return argv;
}

std::vector<std::string> ParseMacroDefines(const std::string& macros) {
  std::vector<std::string> out;
  std::string current;
  const auto flush = [&] {
    const std::size_t begin = current.find_first_not_of(" \t\r");
    const std::size_t end = current.find_last_not_of(" \t\r");
    if (begin != std::string::npos)
      out.push_back(current.substr(begin, end - begin + 1));
    current.clear();
  };
  for (std::size_t i = 0; i < macros.size();) {
    const char c = macros[i];
    // Full-width separators ，； are 3-byte UTF-8 (EF BC 8C / EF BC 9B).
    const bool full_sep =
        i + 2 < macros.size() &&
        static_cast<unsigned char>(macros[i]) == 0xEF &&
        static_cast<unsigned char>(macros[i + 1]) == 0xBC &&
        (static_cast<unsigned char>(macros[i + 2]) == 0x8C ||
         static_cast<unsigned char>(macros[i + 2]) == 0x9B);
    if (c == ',' || c == ';' || c == '\n') {
      flush();
      ++i;
    } else if (full_sep) {
      flush();
      i += 3;
    } else {
      current += c;
      ++i;
    }
  }
  flush();
  return out;
}

bool StageLinuxRunnableElf(const std::string& elf_path,
                           const std::string& data_dir,
                           const std::string& project_name,
                           std::string* runnable_path,
                           std::string* error) {
  auto fail = [&](const std::string& message) {
    if (error) *error = message;
    return false;
  };
  if (data_dir.empty() || project_name.empty() ||
      project_name.find('/') != std::string::npos) {
    return fail("私有目录或工程名无效，ELF 未拷入可执行位置");
  }
  const fs::path dest_dir = fs::path(data_dir) / "linux-bin";
  const fs::path dest = dest_dir / project_name;
  std::error_code ec;
  fs::create_directories(dest_dir, ec);
  if (ec) return fail("无法创建 " + dest_dir.string());
  // Copy via a temp name then rename, so a terminal session
  // running the previous build never sees a half-written ELF.
  const fs::path tmp = dest_dir / (project_name + ".tmp");
  fs::copy_file(elf_path, tmp, fs::copy_options::overwrite_existing,
                ec);
  if (ec) return fail("拷贝 ELF 到私有目录失败：" + ec.message());
  fs::permissions(tmp,
                  fs::perms::owner_all | fs::perms::group_read |
                      fs::perms::group_exec | fs::perms::others_read |
                      fs::perms::others_exec,
                  fs::perm_options::replace, ec);
  fs::rename(tmp, dest, ec);
  if (ec) {
    fs::remove(tmp, ec);
    return fail("ELF 私有目录落位失败：" + ec.message());
  }
  if (runnable_path) *runnable_path = dest.string();
  return true;
}
std::string CompilerPayload::CacheDir() const {
  return (fs::path(data_dir) / "compiler-cache").string();
}

CompilerService::CompilerService(CompilerPayload payload)
    : payload_(std::move(payload)) {}

PayloadStatus CompilerService::CheckPayload() const {
  std::error_code ec;
  PayloadStatus status;
  status.compiler_exe_present =
      !payload_.native_lib_dir.empty() &&
      fs::exists(payload_.CompilerExe(), ec);
  status.runtime_present = fs::exists(payload_.RuntimeDir(), ec);
  status.android_jar_present = fs::exists(payload_.AndroidJar(), ec);
  status.stdlib_present = fs::exists(payload_.StdlibDir(), ec);
  status.linux_stdlib_present = fs::exists(payload_.StdlibLinuxDir(), ec);
  status.webpage_stdlib_present =
      fs::exists(payload_.StdlibWebpageDir(), ec);
  return status;
}

void CompilerService::Cancel() {
  cancel_.store(true);
#ifdef TIEHUXER_HAVE_FORK
  const int pid = child_pid_.load();
  if (pid > 0) ::kill(static_cast<pid_t>(pid), SIGTERM);
#endif
}

CompileResult CompilerService::Compile(const CompileRequest& request) {
  return Compile(request, LogCallback{});
}

CompileResult CompilerService::Compile(const CompileRequest& request,
                                       const LogCallback& on_log) {
  return Compile(request, on_log, StageCallback{});
}

CompileResult CompilerService::Compile(
    const CompileRequest& request, const LogCallback& on_log,
    const StageCallback& on_stage) {
  cancel_.store(false);
  busy_.store(true);
  CompileResult result;
  if (CheckPayload().Ready()) {
    result = CompileReal(request, on_log, on_stage);
  } else if (!request.stage_anchors.empty()) {
    // Fine anchors need the real aster pipeline; the stub has
    // no stages, so refuse by name instead of faking task runs.
    result.ok = false;
    result.log = "细锚点构建任务需要真实 aster 载荷（当前载荷未"
                 "就绪，桩编译器无管线阶段），构建具名拒绝";
    if (on_log) on_log(result.log);
  } else {
    result = stub_.Compile(request);
    if (on_log) on_log(result.log);
  }
  busy_.store(false);
  if (cancel_.load() && !result.cancelled) {
    result.ok = false;
    result.cancelled = true;
    result.exit_code = -2;
    result.log += "\n构建已取消";
  }
  return result;
}

CompileResult CompilerService::CompileReal(
    const CompileRequest& request, const LogCallback& on_log,
    const StageCallback& on_stage) {
  CompileResult result;
  const auto started = std::chrono::steady_clock::now();
  auto emit = [&](const std::string& line) {
    result.log += line;
    result.log += '\n';
    if (on_log) on_log(line);
  };

  const fs::path project = fs::path(request.project_path);
  const std::string project_name = project.filename().string();
  // project.json first, project.meta fallback (merged read):
  // an original-host project's app_name/app_pkg build as-is.
  // app_pkg may be a derived Chinese name (sample form), which
  // IsValidPackageName rejects and derivation takes over.
  const ProjectMetaInfo meta = ReadProjectMeta(project.string());
  result.label = !request.label.empty() ? request.label
                 : !meta.app_name.empty() ? meta.app_name
                                           : project_name;
  result.package_name = request.package_name;
  if (!IsValidPackageName(result.package_name)) {
    result.package_name = meta.package_name;
  }
  if (!IsValidPackageName(result.package_name)) {
    result.package_name = DerivePackageName(project_name);
  }

  const fs::path entry = project / request.entry_file;
  std::error_code ec;
  if (!fs::exists(entry, ec)) {
    result.ok = false;
    emit("入口文件不存在：" + entry.string());
    result.diagnostics.push_back(
        {request.entry_file, 0, 0, true, "入口文件不存在"});
    return result;
  }

  // Linux/webpage gate (2026-12-17, payload/PROVENANCE.md): the
  // original 结绳 library form is C++ embedded code the Aster .t
  // frontend cannot parse and is not shipped. The compiler side
  // has since delivered the adapted Linux library + build-t
  // --linux （启动类.启动方法 entry, native 控制台 stdout; branch
  // stdlib-t-linux 73ba161) and package-payload stages it with a
  // generated ASTER-READY marker, which opens this gate. Without
  // the marker (older extracted payload) fail closed by name
  // instead of feeding aster unparseable files or reporting a
  // misleading unresolved 控制台. Webpage has no aster backend
  // yet and always fails closed below.
  if (request.target == BuildTarget::Webpage &&
      !BasicLibraryReady(payload_, request.target)) {
    result.ok = false;
    emit("网页工程构建未就绪：载荷网页基本库目录（" +
         payload_.StdlibWebpageDir() +
         "）无 ASTER-READY 标记，是未含适配版网页基本库的旧"
         "载荷。用含 stdlib-t-webpage 的载荷重新打包后自动"
         "接通（build-t --web）。");
    result.diagnostics.push_back(
        {request.entry_file, 0, 0, true,
         "网页构建未就绪（载荷无 ASTER-READY 标记）"});
    return result;
  }
  if (request.target == BuildTarget::LinuxElf &&
      !BasicLibraryReady(payload_, request.target)) {
    result.ok = false;
    emit("Linux 工程构建未就绪：载荷 Linux 基本库目录（" +
         payload_.StdlibLinuxDir() +
         "）无 ASTER-READY 标记，是未含适配版 Linux 基本库的旧"
         "载荷（原版结绳库为 C++ 嵌入代码形态、.t 前端解析不了，"
         "不进包）。用含 stdlib-t-linux 的载荷重新打包/更新后"
         "自动接通（build-t --linux）。");
    result.diagnostics.push_back(
        {request.entry_file, 0, 0, true,
         "Linux 构建未就绪（载荷无 ASTER-READY 标记）"});
    return result;
  }

  // Explicit file list: the target's basic library first (sorted),
  // then the project files with the entry last -- the same order
  // Aster's own check scripts use. Order matters: build-t-apk
  // resolves @外部依赖库 paths against the directory of files[0],
  // and the basic library declares ../../依赖库/... from
  // stdlib-t/<group>/, which only lands on the payload 依赖库 when a
  // basic-library file leads the list. Entry-first resolved it
  // under the project tree and the build died with "dependency not
  // found" (device-verified 2026-12-17). Library selection is by
  // build target (BasicLibraryDir): 安卓 stdlib-t, Linux
  // stdlib-t-linux (gated above until ASTER-READY).
  std::vector<std::string> project_sources;
  int excluded_lib_files = 0;
  for (const auto& file : CollectTFiles(project, true)) {
    if (file == entry.string()) continue;
    // 绳包工程引用 (tie_lib): referenced+enabled libs under 绳包/<name>/
    // enter the file list; disabled references stay on disk but are
    // excluded, and 绳包/安卓基本库 never duplicates the payload
    // stdlib-t on APK targets (original-host project imports carry
    // that directory).
    if (IsTieLibSourceExcluded(
            project.string(), file,
            request.target == BuildTarget::ApkActivity ||
                request.target == BuildTarget::ApkNative,
            request.target == BuildTarget::Webpage)) {
      ++excluded_lib_files;
      continue;
    }
    project_sources.push_back(file);
  }
  if (excluded_lib_files > 0) {
    emit("绳包：排除停用/内置基本库源码 " +
         std::to_string(excluded_lib_files) + " 个文件");
  }
  // 绳包 read-only rule, build side (user 2026-12-19): a project
  // 绳包 copy edited outside the editor must not define symbols
  // only this environment resolves. Enabled third-party libs are
  // verified against the installed store copy; on mismatch the
  // build substitutes the official store sources (files added to
  // the project copy are dropped) and says so in the log. Without
  // a store copy the project copy is used unverified, named.
  if (!request.libs_storage_root.empty()) {
    std::vector<std::string> verified;
    for (const ProjectTieLibRef& ref : ListProjectTieLibs(project.string())) {
      if (!ref.enabled || !ref.present) continue;
      if (IsBuiltinBasicLibName(ref.name) || ref.name == "插件SDK") {
        continue;  // verified against payload / embedded SDK
      }
      const fs::path project_lib =
          project / "绳包" / ref.name / "源代码";
      const std::string store_dir =
          TieLibManager(request.libs_storage_root).FindLibDir(ref.name);
      const fs::path store_lib = fs::path(store_dir) / "源代码";
      std::error_code lib_ec;
      if (!fs::is_directory(project_lib, lib_ec)) continue;
      if (!fs::is_directory(store_lib, lib_ec)) {
        emit("绳包：警告 " + ref.name +
             " 无已安装官方副本，工程副本未经校验");
        continue;
      }
      if (TieLibTreesMatch(store_lib.string(), project_lib.string())) {
        continue;
      }
      emit("绳包：警告 " + ref.name +
           " 工程副本与官方不一致（绳包只读），构建改用官方副本");
      const std::string prefix =
          (project / "绳包" / ref.name).string() + "/";
      std::vector<std::string> substituted;
      for (const std::string& file : project_sources) {
        if (file.rfind(prefix, 0) != 0) {
          substituted.push_back(file);
          continue;
        }
        const fs::path official =
            fs::path(store_dir) /
            fs::path(file.substr(prefix.size()));
        if (fs::is_regular_file(official, lib_ec)) {
          substituted.push_back(official.string());
        }
      }
      project_sources = std::move(substituted);
      verified.push_back(ref.name);
    }
  }
  const std::size_t project_files = project_sources.size() + 1;
  // Debug APK builds inject the runtime log channel at the
  // basic-library layer (core/debug_log.h): generated provider +
  // double-writing 调试操作/控制台 replacements, session token
  // rotated per build and persisted where the host receiver reads
  // it. Release builds compile the original basic library and
  // inject nothing. Injection failure fails the debug build --
  // silently shipping a debug product without the channel is the
  // original host's intermittent-log bug.
  const bool debug_apk =
      (request.target == BuildTarget::ApkActivity ||
       request.target == BuildTarget::ApkNative) &&
      !request.release;
  DebugLogInjection injection;
  if (debug_apk) {
    std::string error;
    const std::string token = GenerateDebugLogToken();
    if (!PrepareDebugLogInjection(
            payload_.CacheDir() + "/debug-log", result.package_name,
            token, DebugLogProjectId(request.project_path),
            &injection, &error)) {
      result.ok = false;
      emit("调试日志通道注入失败：" + error);
      return result;
    }
    // Token file is persisted only after a successful build
    // (below): rotating it up front would cut off the previous
    // debug session's log stream when this build then fails.
    result.debug_log_injected = true;
  }
  // Build reference sync (user 2026-12-18): the basic library
  // materialized under the project 绳包/安卓基本库/源代码 is the
  // build input when present (its ../../依赖库 resolves inside the
  // project copy); the payload stdlib-t is the fallback for
  // projects that have not loaded it yet. 绳包 read-only rule
  // (2026-12-19): the project copy is verified against the
  // payload official copy first -- a modified copy is never the
  // build input, the payload is.
  fs::path basic_lib_dir = BasicLibraryDir(payload_, request.target);
  {
    // Same for Linux: 绳包/Linux基本库/源代码 when materialized
    // (IsTieLibSourceExcluded keeps it out of project_sources).
    const bool linux_target =
        request.target == BuildTarget::LinuxElf;
    const bool web_target = request.target == BuildTarget::Webpage;
    const std::string lib_name = linux_target ? "Linux基本库"
                                 : web_target  ? "网页基本库"
                                               : "安卓基本库";
    const fs::path project_lib =
        project / "绳包" / lib_name / "源代码";
    std::error_code lib_ec;
    if (fs::is_directory(project_lib, lib_ec) &&
        !CollectTFiles(project_lib, false).empty()) {
      if (TieLibTreesMatch(basic_lib_dir.string(),
                           project_lib.string())) {
        basic_lib_dir = project_lib;
        emit("绳包：基本库取工程 绳包/" + lib_name +
             "/源代码（已与官方校验一致）");
      } else {
        emit("绳包：警告 " + lib_name +
             " 工程副本与官方不一致（绳包只读），构建改用官方副本");
      }
    }
  }
  // HUI rope (opt-in): an enabled HuxerUI基本库 reference builds
  // via --hui discovery, never the explicit file list
  // (IsTieLibSourceExcluded). The project copy is verified against
  // the payload official copy and restored on mismatch / when
  // missing (绳包 read-only rule, 工程副本优先/载荷回退）; --hui
  // discovery then finds 绳包/HuxerUI基本库/源代码 from the build
  // cwd (project root). No reference -> no --hui, so ordinary
  // projects never compile HUI. APK carriers only.
  bool hui_enabled = false;
  {
    std::string refs_line = "绳包：工程引用清单";
    for (const ProjectTieLibRef& ref :
         ListProjectTieLibs(project.string())) {
      refs_line += " [" + ref.name + (ref.enabled ? ":on" : ":off") +
                   (ref.present ? ":present" : ":missing") + "]";
    }
    emit(refs_line + " project=" + project.string());
  }
  for (const ProjectTieLibRef& ref :
       ListProjectTieLibs(project.string())) {
    if (IsHuiLibName(ref.name)) {
      emit(std::string("绳包：HuxerUI基本库引用状态 enabled=") +
           (ref.enabled ? "1" : "0") + " present=" +
           (ref.present ? "1" : "0"));
      if (ref.enabled) hui_enabled = true;
    }
  }
  const bool hui_apk =
      request.target == BuildTarget::ApkActivity ||
      request.target == BuildTarget::ApkNative;
  if (hui_enabled && hui_apk) {
    std::string hui_error;
    bool hui_restored = false;
    if (!EnsureHuiLib(project.string(), payload_.PayloadRoot(),
                      &hui_error, &hui_restored)) {
      result.ok = false;
      emit("绳包：HuxerUI基本库未就绪：" + hui_error);
      result.diagnostics.push_back(
          {request.entry_file, 0, 0, true,
           "HuxerUI基本库未就绪：" + hui_error});
      return result;
    }
    emit(std::string("绳包：HuxerUI基本库已引用，构建 --hui（工程副本") +
         (hui_restored ? "已按官方载荷恢复" : "已与官方校验一致") +
         "）");
  } else if (hui_enabled) {
    emit("绳包：警告 HuxerUI基本库仅安卓双载体，本次构建不进包");
  }
  std::vector<std::string> sources;
  for (const auto& file : CollectTFiles(basic_lib_dir, false)) {
    if (debug_apk && IsDebugLogReplacedStdlibFile(file)) continue;
    sources.push_back(file);
  }
  for (const auto& file : injection.files) sources.push_back(file);
  for (const auto& file : project_sources) sources.push_back(file);
  sources.push_back(entry.string());

  const fs::path build_dir = project / "build";
  fs::create_directories(build_dir, ec);
  // APK artifacts land in the original layout
  // build/outputs/generateApk/{debug,release}/ (sample form);
  // the legacy build/<项目名>.apk gets a compatibility copy
  // after a successful build, never a deletion.
  fs::create_directories(payload_.CacheDir(), ec);
  fs::create_directories(payload_.key_dir, ec);
  const bool is_apk = request.target == BuildTarget::ApkActivity ||
                      request.target == BuildTarget::ApkNative;
  const bool is_web = request.target == BuildTarget::Webpage;
  const fs::path output =
      is_apk ? fs::path(ApkOutputPath(project.string(), request.release))
             : build_dir / (is_web ? "index.html" : project_name);
  fs::create_directories(output.parent_path(), ec);
  result.output_path = output.string();
  if (is_apk) result.apk_path = output.string();

  std::vector<std::string> argv;
  argv.push_back(payload_.CompilerExe());
  if (is_apk) {
    argv.push_back("build-t-apk");
    argv.push_back("--diagnostics-json");
    argv.push_back("--carrier");
    argv.push_back(request.target == BuildTarget::ApkNative ? "native"
                                                             : "activity");
    argv.push_back("--package");
    argv.push_back(result.package_name);
    argv.push_back("--label");
    argv.push_back(result.label);
    // 修改属性 fields (user 2026-12-20): version code/name and SDK
    // levels pass to the compiler; minSdk 26 / targetSdk 36 are
    // the host red lines, lower stored values clamp up (the
    // original's 21/28 are not copied down).
    {
      const ProjectMetaInfo props = ReadProjectMeta(request.project_path);
      argv.push_back("--version-code");
      argv.push_back(std::to_string(std::max(props.version_code, 1)));
      argv.push_back("--version-name");
      argv.push_back(props.version_name.empty() ? "1.0"
                                                : props.version_name);
      argv.push_back("--min-sdk");
      argv.push_back(std::to_string(std::max(props.min_sdk, 26)));
      argv.push_back("--target-sdk");
      argv.push_back(std::to_string(std::max(props.target_sdk, 36)));
      // --icon (compiler 28d0c73): 修改属性 icon.png overrides
      // the annotation icon; a non-PNG file fails by name in the
      // compiler. --define: 宏定义 field entries, repeatable.
      {
        std::error_code icon_ec;
        const fs::path icon = project / "icon.png";
        if (fs::is_regular_file(icon, icon_ec)) {
          argv.push_back("--icon");
          argv.push_back(icon.string());
          emit("图标：工程 icon.png（--icon 覆盖注解图标）");
        }
        const std::vector<std::string> defines =
            ParseMacroDefines(props.macros);
        for (const std::string& define : defines) {
          argv.push_back("--define");
          argv.push_back(define);
        }
        if (!defines.empty()) {
          std::string joined;
          for (const std::string& define : defines)
            joined += (joined.empty() ? "" : ", ") + define;
          emit("宏定义已传入构建（--define " + joined +
               "，源码以 构建定义.名称 读取）");
        }
      }
    }
    argv.push_back("--runtime-dir");
    argv.push_back(payload_.RuntimeDir());
    argv.push_back("--android-jar");
    argv.push_back(payload_.AndroidJar());
    argv.push_back("--cache-dir");
    argv.push_back(payload_.CacheDir());
    // Basic library carries unresolved externals (17 named
    // placeholders, e.g. tdr.util.TDRSender upstream-missing);
    // Aster's own template builds pass --placeholder-externals so
    // they lower to explicit runtime traps instead of failing.
    argv.push_back("--placeholder-externals");
    if (hui_enabled) argv.push_back("--hui");
    if (!request.stage_anchors.empty()) {
      std::string joined;
      for (const std::string& anchor : request.stage_anchors) {
        if (!joined.empty()) joined += ",";
        joined += anchor;
      }
      argv.push_back("--stage-hooks");
      argv.push_back(joined);
      emit("构建任务细锚点已声明（--stage-hooks " + joined +
           "，aster 在对应管线阶段暂停等宿主任务）");
    }
    if (!request.release) {
      // 调试打包运行: debuggable APK. 正式打包运行 omits it.
      // Deviation: aster build-t-apk has no release keystore entry,
      // so both modes sign with the same debug EC key (v1+v2+v3).
      argv.push_back("--debuggable");
      // Anti-tamper （指令等价编码/常量异或/布局编码） is formal-
      // only: compiler auto-enables it for formal packages, but
      // pass the flag explicitly both ways so the state never
      // depends on compiler defaults (user 2026-12-20).
      argv.push_back("--no-anti-tamper");
    } else {
      argv.push_back("--anti-tamper");
    }
    for (const auto& source : sources) argv.push_back(source);
    argv.push_back("-o");
    argv.push_back(output.string());
  } else if (is_web) {
    // Webpage: aster build-t --web <file.t>... -o build/index.html
    argv.push_back("build-t");
    argv.push_back("--diagnostics-json");
    argv.push_back("--web");
    for (const std::string& define : ParseMacroDefines(
             ReadProjectMeta(request.project_path).macros)) {
      argv.push_back("--define");
      argv.push_back(define);
    }
    for (const auto& source : sources) argv.push_back(source);
    argv.push_back("-o");
    argv.push_back(output.string());
  } else {
    // Linux .t template form: aster build-t --linux <file.t>...
    // -o <elf>, sources ordered library-first/entry-last above.
    argv = LinuxElfArgv(payload_.CompilerExe(), sources,
                        output.string());
    {
      // --define before -o (LinuxElfArgv ends with -o <output>).
      const std::vector<std::string> defines = ParseMacroDefines(
          ReadProjectMeta(request.project_path).macros);
      std::vector<std::string> with_defines;
      for (std::size_t i = 0; i + 2 < argv.size(); ++i)
        with_defines.push_back(argv[i]);
      for (const std::string& define : defines) {
        with_defines.push_back("--define");
        with_defines.push_back(define);
      }
      with_defines.push_back("-o");
      with_defines.push_back(output.string());
      argv = std::move(with_defines);
    }
  }

  if (is_apk) {
    emit(request.release
             ? "正式打包运行（无 --debuggable，防篡改已开启 "
               "--anti-tamper：指令等价编码/常量异或/布局编码，"
               "mapping 保留在产物旁；aster 无 release keystore "
               "入口，仍用 debug EC 钥匙 v1+v2+v3 全签，偏差）"
             : "调试打包运行（--debuggable，防篡改关闭 "
               "--no-anti-tamper，日志通道已注入，token 已轮换）");
  }
  emit(std::string("aster ") + argv[1] +
       (is_apk ? " --carrier " + argv[4] + " --package " +
                     result.package_name + " --label " + result.label
               : is_web ? " --web" : " --linux") +
       "（项目文件 " + std::to_string(project_files) + " + 基本库 " +
       std::to_string(sources.size() - project_files) + "）");

#ifndef TIEHUXER_HAVE_FORK
  result.ok = false;
  emit("当前平台不支持子进程编译");
  return result;
#else
  // Build argv/envp before fork; the child only dup2/chdir/execve.
  std::vector<char*> c_argv;
  for (auto& arg : argv) c_argv.push_back(arg.data());
  c_argv.push_back(nullptr);
  std::vector<std::string> env_strings;
  for (char** e = environ; e && *e; ++e) {
    const std::string entry_str = *e;
    if (entry_str.rfind("ASTER_KEY_DIR=", 0) == 0 ||
        entry_str.rfind("ASTER_TIMING=", 0) == 0) {
      continue;
    }
    env_strings.push_back(entry_str);
  }
  env_strings.push_back("ASTER_KEY_DIR=" + payload_.key_dir);
  env_strings.push_back("ASTER_TIMING=1");
  std::vector<char*> c_envp;
  for (auto& entry_str : env_strings) c_envp.push_back(entry_str.data());
  c_envp.push_back(nullptr);

  int pipe_fds[2];
  if (::pipe(pipe_fds) != 0) {
    result.ok = false;
    emit(std::string("pipe 失败：") + std::strerror(errno));
    return result;
  }
  // Stage-hook ack channel: aster blocks on stdin at each
  // declared anchor; without anchors the write end closes at
  // once (EOF, aster never reads stdin).
  int stdin_fds[2];
  if (::pipe(stdin_fds) != 0) {
    ::close(pipe_fds[0]);
    ::close(pipe_fds[1]);
    result.ok = false;
    emit(std::string("pipe 失败：") + std::strerror(errno));
    return result;
  }
  const pid_t pid = ::fork();
  if (pid < 0) {
    ::close(pipe_fds[0]);
    ::close(pipe_fds[1]);
    ::close(stdin_fds[0]);
    ::close(stdin_fds[1]);
    result.ok = false;
    emit(std::string("fork 失败：") + std::strerror(errno));
    return result;
  }
  if (pid == 0) {
    ::dup2(stdin_fds[0], STDIN_FILENO);
    ::dup2(pipe_fds[1], STDOUT_FILENO);
    ::dup2(pipe_fds[1], STDERR_FILENO);
    ::close(pipe_fds[0]);
    ::close(pipe_fds[1]);
    ::close(stdin_fds[0]);
    ::close(stdin_fds[1]);
    if (::chdir(request.project_path.c_str()) != 0) ::_exit(127);
    ::execve(c_argv[0], c_argv.data(), c_envp.data());
    ::_exit(127);
  }
  child_pid_.store(static_cast<int>(pid));
  ::close(pipe_fds[1]);
  ::close(stdin_fds[0]);
  const int ack_fd = stdin_fds[1];
  if (request.stage_anchors.empty()) {
    ::close(ack_fd);
  } else {
    // Ack writes must not kill the host if aster died first.
    ::signal(SIGPIPE, SIG_IGN);
  }
  if (cancel_.load()) ::kill(pid, SIGTERM);

  // --diagnostics-json (compiler 56f2d33): stderr's last line is
  // the structured document. Text diagnostic lines are held back
  // until the stream ends: when the JSON parses they are dropped
  // (the rendered JSON events replace them, with locations the
  // text form lacks); when it does not, the held text lines emit
  // unchanged (fallback). Non-diagnostic lines stream as before.
  std::vector<std::string> held_diag_lines;
  std::vector<JsonDiagnostic> json_diags;
  bool json_ok = false;
  const auto handle_line = [&](const std::string& line) {
    std::string stage_anchor;
    std::string stage_context;
    if (ParseStageHookLine(line, &stage_anchor, &stage_context)) {
      emit(line);
      // Aster is blocked on stdin now; run the anchor's tasks
      // through the callback and ack. No callback (or a
      // cancelled build) fails closed by name -- aster aborts
      // instead of continuing past a declared anchor.
      StageDecision decision;
      if (cancel_.load()) {
        decision.proceed = false;
        decision.message = "构建已取消";
      } else if (on_stage) {
        decision = on_stage(stage_anchor, stage_context);
      } else {
        decision.proceed = false;
        decision.message =
            "宿主未接细锚点分发（anchor=" + stage_anchor + "）";
      }
      std::string ack;
      if (!decision.proceed) {
        std::string message = decision.message;
        for (char& c : message) {
          if (c == '\n' || c == '\r') c = ' ';
        }
        ack = "fail " + message + "\n";
      } else if (!decision.assets_dir.empty()) {
        ack = "continue {\"assets_dir\":\"" +
              JsonEscape(decision.assets_dir) + "\"}\n";
      } else {
        ack = "continue\n";
      }
      const ssize_t written =
          ::write(ack_fd, ack.data(), ack.size());
      (void)written;
      return;
    }
    std::vector<JsonDiagnostic> parsed;
    bool success = false;
    if (ParseDiagnosticsJson(line, &parsed, &success)) {
      json_diags = std::move(parsed);
      json_ok = true;
      return;
    }
    const bool text_diag =
        line.rfind("aster", 0) == 0 &&
        (line.find(": error:") != std::string::npos ||
         line.find(": warning:") != std::string::npos ||
         line.find(": note:") != std::string::npos);
    if (text_diag) {
      held_diag_lines.push_back(line);
    } else {
      emit(line);
    }
  };
  std::string pending;
  char buffer[4096];
  ssize_t count = 0;
  while ((count = ::read(pipe_fds[0], buffer, sizeof(buffer))) > 0) {
    pending.append(buffer, static_cast<std::size_t>(count));
    std::size_t newline = 0;
    while ((newline = pending.find('\n')) != std::string::npos) {
      std::string line = pending.substr(0, newline);
      if (!line.empty() && line.back() == '\r') line.pop_back();
      pending.erase(0, newline + 1);
      handle_line(line);
    }
  }
  ::close(pipe_fds[0]);
  if (!request.stage_anchors.empty()) ::close(ack_fd);
  if (!pending.empty()) handle_line(pending);
  if (json_ok) {
    std::vector<std::string> rendered;
    for (const JsonDiagnostic& diag : json_diags) {
      std::string line = RenderJsonDiagnostic(diag);
      bool duplicate = false;
      for (const std::string& seen : rendered) {
        duplicate = duplicate || seen == line;
      }
      if (!duplicate) {
        rendered.push_back(line);
        emit(line);
        // Fix suggestion (compiler 0497298) as its own line right
        // after the diagnostic; the log parser merges it into the
        // event. Library warnings fold to notes, skip theirs.
        if (!diag.suggestion.empty() &&
            !(diag.severity == LogSeverity::Warning &&
              IsLibraryDiagnosticFile(diag.file))) {
          emit("建议：" + diag.suggestion);
        }
      }
    }
    // Held text lines with no JSON counterpart (e.g. note-form
    // placeholder diagnostics the JSON document omits) still emit;
    // only true duplicates of a JSON diagnostic are dropped.
    for (const std::string& line : held_diag_lines) {
      bool covered = false;
      for (const JsonDiagnostic& diag : json_diags) {
        covered = covered ||
                  (!diag.message.empty() &&
                   line.find(diag.message) != std::string::npos) ||
                  (!diag.code.empty() &&
                   line.find(diag.code) != std::string::npos);
      }
      if (!covered) emit(line);
    }
  } else {
    for (const std::string& line : held_diag_lines) emit(line);
  }

  int status = 0;
  while (::waitpid(pid, &status, 0) < 0 && errno == EINTR) {
  }
  child_pid_.store(0);
  result.elapsed_ms =
      std::chrono::duration_cast<std::chrono::milliseconds>(
          std::chrono::steady_clock::now() - started)
          .count();
  result.cancelled = cancel_.load();
  if (WIFEXITED(status)) {
    result.exit_code = WEXITSTATUS(status);
  } else if (WIFSIGNALED(status)) {
    result.exit_code = result.cancelled ? -2 : 128 + WTERMSIG(status);
  }

  const bool output_ready =
      fs::exists(output, ec) && fs::file_size(output, ec) > 0;
  result.ok = !result.cancelled && result.exit_code == 0 && output_ready;
  if (result.ok && debug_apk) {
    // Fail closed when aster could not degrade an injected
    // log-channel leaf: the placeholder body silently drops
    // every log line (device markers never arrived,
    // host-probed 2026-12-17), which is worse than no build.
    std::string offender;
    if (DebugLogInjectionNotDegraded(result.log, &offender)) {
      result.ok = false;
      emit("调试日志通道注入未降级，取消安装：" + offender);
    }
  }
  if (result.ok && debug_apk) {
    // Receiver reads /sdcard/AsterIDE/logs/token.txt, falling
    // back to filesDir/debug-log when shared storage is denied;
    // mirror that choice here (same process, same access). A
    // product whose token the receiver cannot validate would
    // silently lose every log line, so fail before install.
    // Write BOTH locations: the shared dir may exist (created by
    // another app / earlier install) yet be unwritable for this
    // uid, in which case the receiver used to read the stale
    // shared token and drop every line (2026-12-19: product token
    // != token.txt, log page empty). Receiver accepts either.
    // Per-project token file: building another project must not
    // rotate this project's token out from under its running app.
    const std::string token_file =
        DebugLogTokenFileName(injection.project_id);
    const bool token_shared = WriteDebugLogTokenFile(
        "/sdcard/AsterIDE/logs", injection.token, token_file);
    const bool token_private = WriteDebugLogTokenFile(
        payload_.data_dir + "/debug-log", injection.token,
        token_file);
    if (!token_shared && !token_private) {
      result.ok = false;
      emit("调试日志 token 落盘失败，取消安装");
    }
  }
  if (result.ok && !is_apk && !is_web) {
    fs::permissions(output,
                    fs::perms::owner_exec | fs::perms::group_exec |
                        fs::perms::others_exec,
                    fs::perm_options::add, ec);
    // /sdcard is mounted noexec: the ELF in the project build dir
    // cannot run from the terminal (device-measured exit 126,
    // 2026-12-17). Stage the runnable copy in the app-private
    // dir and name it in the log; failure is reported, not hidden
    // behind a "终端可运行" claim.
    std::string stage_error;
    if (StageLinuxRunnableElf(output.string(), payload_.data_dir,
                              project_name, &result.runnable_path,
                              &stage_error)) {
      // targetSdk 36 SELinux W^X: private-dir ELF cannot exec
      // directly; aster --linux now emits PIE with linker64
      // interpreter (stdlib-t-linux 6112497), run via linker64.
      emit("终端运行：/system/bin/linker64 " + result.runnable_path +
           "（工程目录在 /sdcard，noexec，ELF 已拷到私有目录）");
    } else {
      emit("警告：ELF 已产出但拷入私有目录失败，终端无法直接运行：" +
           stage_error);
    }
  }
  if (result.ok && is_apk) {
    std::error_code copy_ec;
    fs::copy_file(output, LegacyApkOutputPath(project.string()),
                  fs::copy_options::overwrite_existing, copy_ec);
    if (copy_ec) {
      emit("警告：旧位置兼容副本写入失败：" +
           LegacyApkOutputPath(project.string()));
    }
  }
  result.diagnostics = ParseDiagnostics(result.log);
  if (result.cancelled) {
    emit("构建已取消（" + std::to_string(result.elapsed_ms) + " ms）");
  } else if (result.ok) {
    emit("构建成功：" + output.string() + "（" +
         std::to_string(fs::file_size(output, ec)) + " B，aster " +
         std::to_string(result.elapsed_ms) + " ms）");
  } else {
    emit("构建失败：aster 退出码 " + std::to_string(result.exit_code) +
         "（" + std::to_string(result.elapsed_ms) + " ms）");
    if (result.diagnostics.empty()) {
      result.diagnostics.push_back(
          {request.entry_file, 0, 0, true,
           "构建失败，见日志（退出码 " +
               std::to_string(result.exit_code) + "）"});
    }
  }
  return result;
#endif
}

}  // namespace tiehuxer::core
