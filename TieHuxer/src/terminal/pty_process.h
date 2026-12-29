// TieHuxer P2 terminal line: self-written Android PTY process core.
//
// Lib-Terminal's OpenShellAsync is Unsupported on Android and its POSIX
// shell backend is guarded out (glibc <pty.h>/forkpty), so the PTY child
// process is spawned here with bionic-available calls only:
// posix_openpt/grantpt/unlockpt/ptsname + fork + setsid + TIOCSCTTY +
// dup2 + execve. This file has no HuxerUI dependency so the logic is
// host-testable (tests/terminal_pty_tests.cpp runs it against /bin/sh).
//
// Fork safety: the app process is multithreaded (ART/HuxerUI). Everything
// the child needs (argv/envp arrays, slave path, cwd) is prepared before
// fork(); between fork() and execve() the child only calls
// async-signal-safe functions (setsid, open, ioctl, dup2, close, chdir,
// execve, write, _exit). No allocation, no locks, no C++ runtime use.
#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <sys/types.h>
#include <vector>

namespace tiehuxer::terminal {

struct PtyOptions {
  // Absolute executable path. Android: /system/bin/sh (mksh) is directly
  // exec-able; ELF payloads in the private directory are not (W^X), that
  // is the compiler line's jniLibs design, shared with this terminal.
  std::string executable = "/system/bin/sh";
  // Arguments excluding argv[0]. "-i" forces interactive mode even if
  // stdin detection differs; mksh and dash both accept it.
  std::vector<std::string> arguments = {"-i"};
  // Child working directory (project directory). Empty: inherit.
  std::string working_directory;
  // Environment overrides merged over the inherited environment.
  std::map<std::string, std::string> environment;
  int columns = 80;
  int rows = 24;
};

// Default shell environment for the Android app sandbox. HOME/TMPDIR are
// the app-private directories (the only writable places the shell owns);
// PATH covers the system tool directories. TERM matches the VT emulation
// Lib-Terminal provides (libvterm, 256-color). PS1 is the short prompt
// below (last path segment only): the stock Android mkshrc prompt
// prints the whole cwd, which wraps across the ~44-column phone
// terminal and breaks the shell's line-editing redraw (user report
// 2026-12-17). PS1 in the environment alone is not enough on Android
// because /system/etc/mkshrc reassigns it, so the page also points
// ENV at a rc file with ShellRcContents().
std::map<std::string, std::string> DefaultShellEnvironment(
    const std::string& home, const std::string& tmpdir);

// Short prompt: "<last cwd segment> $ " ("/ $ " at the root), kept
// current across cd by parameter/command substitution at each prompt.
// mksh has no bash-style \W escape; this form also works in dash.
const char* ShortPrompt();

// Contents of the ENV rc file the terminal page writes into HOME:
// keep the system rc (aliases etc.) when present, then override the
// prompt with ShortPrompt().
std::string ShellRcContents();

struct PtyExit {
  bool signaled = false;  // true: code is the signal number
  int code = 0;           // exit status, or signal number when signaled
};

class PtyProcess {
 public:
  // Spawns the child on a fresh PTY. Returns nullptr and fills *error on
  // failure (including exec failure reported by the child over a
  // close-on-exec pipe, so a missing shell is a start error, not a
  // session that immediately exits 127).
  static std::shared_ptr<PtyProcess> Start(const PtyOptions& options,
                                           std::string* error);

  ~PtyProcess();
  PtyProcess(const PtyProcess&) = delete;
  PtyProcess& operator=(const PtyProcess&) = delete;

  pid_t pid() const { return child_; }
  bool closing() const { return closing_.load(); }

  // Non-blocking read from the PTY master.
  //   >0: bytes read. 0: no data right now (EAGAIN) or EOF with
  //   *error==0. -1: error, *error holds errno (EIO means the slave side
  //   is gone, i.e. the child exited and drained).
  ssize_t Read(void* buffer, std::size_t capacity, int* error);

  // One non-blocking write attempt, serialized against WriteRaw so the
  // special-key bar and the session writer never interleave bytes.
  // Returns bytes written, or -1 with *error (EAGAIN = buffer full).
  ssize_t TryWrite(const void* buffer, std::size_t size, int* error);

  // Writes all bytes (special keys are tiny); waits briefly for room.
  // Used by the key bar, which writes straight to the PTY master through
  // this shared state because TerminalSession has no public write API.
  bool WriteRaw(std::string_view bytes);

  // True once shell output has been read and then stayed quiet for
  // quiet_ms (first prompt printed, line editor in raw mode). A
  // command written before that is echoed twice: once bare by the
  // tty line discipline (ECHO still on) and once redrawn after the
  // prompt by mksh (device 2026-12-19). Queue run commands on this.
  bool OutputQuietFor(int quiet_ms) const;

  // TIOCSWINSZ on the master; the kernel delivers SIGWINCH to the
  // foreground process group.
  bool Resize(int columns, int rows, std::string* error);

  // Non-blocking reap. Once the child is reaped the result is cached and
  // returned by every later call.
  std::optional<PtyExit> PollExit();

  // SIGHUP to the foreground process group and the child's group, short
  // grace, then SIGKILL, then a blocking reap. Idempotent; also run by
  // the destructor so app shutdown never leaves a shell behind.
  void Shutdown();

  // CTRL/ALT latch shared between the key bar (UI thread) and the
  // session writer: when armed, the next input byte is transformed
  // (CTRL: byte & 0x1f, e.g. 'c' -> 0x03 so the PTY line discipline
  // raises SIGINT; ALT: ESC prefix) and the latch clears. The callback
  // (if set) fires on the writer thread so the key bar can un-highlight;
  // it must only flip UI state.
  void SetCtrlArmed(bool armed) { ctrl_armed_.store(armed); }
  bool ctrl_armed() const { return ctrl_armed_.load(); }
  void SetAltArmed(bool armed) { alt_armed_.store(armed); }
  bool alt_armed() const { return alt_armed_.load(); }
  void SetLatchCallback(std::function<void()> callback) {
    std::lock_guard lock(latch_mutex_);
    latch_callback_ = std::move(callback);
  }
  // Applies armed latches to one input chunk in place. Returns the
  // (possibly ESC-prefixed) chunk to write.
  std::string ApplyLatches(std::string_view chunk);

 private:
  PtyProcess(int master, pid_t child) : master_(master), child_(child) {}

  int master_ = -1;
  pid_t child_ = -1;
  std::atomic<bool> closing_{false};
  std::atomic<std::uint64_t> output_bytes_{0};
  std::atomic<long long> last_output_ms_{0};
  std::mutex write_mutex_;
  std::mutex child_mutex_;
  std::optional<PtyExit> exit_;
  std::atomic<bool> ctrl_armed_{false};
  std::atomic<bool> alt_armed_{false};
  std::mutex latch_mutex_;
  std::function<void()> latch_callback_;
};

}  // namespace tiehuxer::terminal
