// See pty_process.h. POSIX only; compiles on Android (bionic) and on the
// Linux host for tests. No forkpty/pty.h: bionic has no <pty.h>.
#include "pty_process.h"

#include <cerrno>
#include <chrono>
#include <csignal>
#include <cstring>
#include <fcntl.h>
#include <poll.h>
#include <sys/ioctl.h>
#include <sys/wait.h>
#include <termios.h>
#include <thread>
#include <unistd.h>

extern char** environ;

namespace tiehuxer::terminal {
namespace {

struct Fd {
  int value = -1;
  ~Fd() {
    if (value >= 0) close(value);
  }
  Fd() = default;
  Fd(const Fd&) = delete;
  Fd& operator=(const Fd&) = delete;
  int Release() {
    const int v = value;
    value = -1;
    return v;
  }
};

std::string ErrnoText(const char* operation, int error) {
  return std::string(operation) + ": " + std::strerror(error);
}

// Sane cooked-mode defaults so Ctrl+C/Ctrl+Z/Ctrl+D work through the
// line discipline even before the shell sets its own modes (mksh puts
// the tty in its line-editing mode, but ISIG must stay on there too).
void ConfigureTermios(int master) {
  termios tio{};
  if (tcgetattr(master, &tio) != 0) return;
  tio.c_iflag |= ICRNL | IXON;
  tio.c_iflag &= ~(IGNBRK | BRKINT | PARMRK | ISTRIP | INLCR | IGNCR);
  tio.c_oflag |= OPOST | ONLCR;
  tio.c_lflag |= ECHO | ECHONL | ICANON | ISIG | IEXTEN;
  tio.c_cflag = (tio.c_cflag & ~(CSIZE | PARENB)) | CS8 | CREAD | HUPCL;
  tio.c_cc[VINTR] = 3;    // ^C
  tio.c_cc[VQUIT] = 28;   // Ctrl-backslash
  tio.c_cc[VSUSP] = 26;   // ^Z
  tio.c_cc[VEOF] = 4;     // ^D
  tio.c_cc[VERASE] = 127;
  tio.c_cc[VKILL] = 21;   // ^U
  tio.c_cc[VMIN] = 1;
  tio.c_cc[VTIME] = 0;
  cfsetispeed(&tio, B38400);
  cfsetospeed(&tio, B38400);
  tcsetattr(master, TCSANOW, &tio);
}

}  // namespace

std::map<std::string, std::string> DefaultShellEnvironment(
    const std::string& home, const std::string& tmpdir) {
  std::map<std::string, std::string> env;
  env["TERM"] = "xterm-256color";
  if (!home.empty()) env["HOME"] = home;
  if (!tmpdir.empty()) env["TMPDIR"] = tmpdir;
#if defined(__ANDROID__)
  env["PATH"] = "/system/bin:/system/xbin:/vendor/bin:/product/bin";
  env["SHELL"] = "/system/bin/sh";
#else
  env["PATH"] = "/usr/local/bin:/usr/bin:/bin";
  env["SHELL"] = "/bin/sh";
#endif
  env["LANG"] = "C.UTF-8";
  env["PS1"] = ShortPrompt();
  return env;
}

const char* ShortPrompt() {
  return "$(d=${PWD##*/}; printf %s \"${d:-/}\") $ ";
}

std::string ShellRcContents() {
  // runelf <name>: run a staged Linux ELF (~/linux-bin/<name>) via
  // linker64, which rejects relative paths ("expected absolute
  // path", device 2026-12-19) -- $HOME/... is absolute. Keeps the echoed command one short line instead of
  // the full /data/user/0/... path wrapping across the screen,
  // and the trailing echo puts the next prompt on its own line
  // even when the program output has no newline (控制台.输出;
  // user report 2026-12-19). Subshell keeps the session cwd.
  return "[ -f /system/etc/mkshrc ] && . /system/etc/mkshrc\n"
         "PS1='" +
         std::string(ShortPrompt()) +
         "'\n"
         "runelf() { /system/bin/linker64 \"$HOME/linux-bin/$1\"; "
         "echo; }\n";
}

std::shared_ptr<PtyProcess> PtyProcess::Start(const PtyOptions& options,
                                              std::string* error) {
  auto fail = [error](const char* operation, int err) {
    if (error) *error = ErrnoText(operation, err);
    return std::shared_ptr<PtyProcess>{};
  };

  // If SIGCHLD is ignored children auto-reap and the exit code is lost.
  // ART/HuxerUI leave it at the default; restore it if something set
  // SIG_IGN so waitpid keeps working (process-wide, noted in the header
  // contract of this line).
  struct sigaction current {};
  if (sigaction(SIGCHLD, nullptr, &current) == 0 &&
      current.sa_handler == SIG_IGN) {
    struct sigaction dfl {};
    dfl.sa_handler = SIG_DFL;
    sigemptyset(&dfl.sa_mask);
    sigaction(SIGCHLD, &dfl, nullptr);
  }

  // Merge inherited environment with overrides, then build argv/envp.
  // All of this happens before fork(); the child only dereferences the
  // prepared arrays.
  std::map<std::string, std::string> environment;
  for (char** item = environ; item && *item; ++item) {
    const std::string_view entry(*item);
    if (const auto equal = entry.find('=');
        equal != std::string_view::npos) {
      environment.emplace(entry.substr(0, equal), entry.substr(equal + 1));
    }
  }
  // A COLUMNS/LINES inherited from the app process is stale by
  // definition (the grid is measured by the view and pushed through
  // TIOCSWINSZ); tools like ls prefer the env vars over the ioctl,
  // which is one way their column layout disagrees with the
  // rendered width. Drop them unless the caller set them explicitly.
  if (!options.environment.count("COLUMNS")) environment.erase("COLUMNS");
  if (!options.environment.count("LINES")) environment.erase("LINES");
  for (const auto& [name, value] : options.environment) {
    environment[name] = value;
  }
  std::vector<std::string> env_strings;
  env_strings.reserve(environment.size());
  for (const auto& [name, value] : environment) {
    env_strings.push_back(name + "=" + value);
  }
  std::vector<char*> envp;
  envp.reserve(env_strings.size() + 1);
  for (auto& s : env_strings) envp.push_back(s.data());
  envp.push_back(nullptr);

  std::vector<char*> argv;
  argv.reserve(options.arguments.size() + 2);
  argv.push_back(const_cast<char*>(options.executable.c_str()));
  for (const auto& arg : options.arguments) {
    argv.push_back(const_cast<char*>(arg.c_str()));
  }
  argv.push_back(nullptr);

  Fd master;
  master.value = posix_openpt(O_RDWR | O_NOCTTY | O_CLOEXEC);
  if (master.value < 0) return fail("posix_openpt", errno);
  if (grantpt(master.value) != 0) return fail("grantpt", errno);
  if (unlockpt(master.value) != 0) return fail("unlockpt", errno);
  const char* slave_name = ptsname(master.value);
  if (!slave_name) return fail("ptsname", errno);
  const std::string slave_path = slave_name;

  winsize ws{};
  ws.ws_col = static_cast<unsigned short>(
      options.columns > 0 ? options.columns : 80);
  ws.ws_row =
      static_cast<unsigned short>(options.rows > 0 ? options.rows : 24);
  ioctl(master.value, TIOCSWINSZ, &ws);
  ConfigureTermios(master.value);

  // Exec-failure pipe: write end is close-on-exec, so a successful exec
  // closes it and the parent reads EOF; a failed chdir/exec reports its
  // errno first.
  int pipe_fds[2];
  if (pipe2(pipe_fds, O_CLOEXEC) != 0) return fail("pipe2", errno);
  Fd error_read;
  Fd error_write;
  error_read.value = pipe_fds[0];
  error_write.value = pipe_fds[1];

  const pid_t child = fork();
  if (child < 0) return fail("fork", errno);

  if (child == 0) {
    // ---- child: async-signal-safe calls only ----
    close(error_read.value);
    int failure = 0;
    if (setsid() < 0) failure = errno;
    int slave = -1;
    if (!failure) {
      // Session leader opening a tty that is not already a controlling
      // terminal acquires it; TIOCSCTTY makes it explicit.
      slave = open(slave_path.c_str(), O_RDWR);
      if (slave < 0) failure = errno;
    }
    if (!failure && ioctl(slave, TIOCSCTTY, 0) < 0) failure = errno;
    if (!failure) {
      if (dup2(slave, STDIN_FILENO) < 0 ||
          dup2(slave, STDOUT_FILENO) < 0 ||
          dup2(slave, STDERR_FILENO) < 0) {
        failure = errno;
      }
    }
    if (!failure && !options.working_directory.empty() &&
        chdir(options.working_directory.c_str()) != 0) {
      failure = errno;
    }
    if (!failure) {
      // Restore default dispositions the app may have changed, unblock
      // all signals, and drop every other inherited fd (ART/HuxerUI
      // sockets, files) so the shell does not hold them open. The error
      // pipe survives until exec (O_CLOEXEC) or the failure report.
      struct sigaction dfl {};
      dfl.sa_handler = SIG_DFL;
      sigemptyset(&dfl.sa_mask);
      const int signals[] = {SIGINT, SIGQUIT, SIGTSTP, SIGTTIN, SIGTTOU,
                             SIGCHLD, SIGPIPE, SIGHUP, SIGTERM, SIGWINCH};
      for (int sig : signals) sigaction(sig, &dfl, nullptr);
      sigset_t all;
      sigfillset(&all);
      sigprocmask(SIG_UNBLOCK, &all, nullptr);
      const long max_fd = sysconf(_SC_OPEN_MAX);
      const int limit = max_fd > 0 && max_fd < 65536
                            ? static_cast<int>(max_fd)
                            : 1024;
      for (int fd = STDERR_FILENO + 1; fd < limit; ++fd) {
        if (fd != error_write.value) close(fd);
      }
      execve(options.executable.c_str(), argv.data(), envp.data());
      failure = errno;
    }
    const ssize_t ignored = write(error_write.value, &failure,
                                  sizeof(failure));
    (void)ignored;
    _exit(127);
  }

  // ---- parent ----
  error_write.Release();
  close(pipe_fds[1]);
  int failure = 0;
  ssize_t count;
  do {
    count = read(error_read.value, &failure, sizeof(failure));
  } while (count < 0 && errno == EINTR);
  if (count != 0) {
    // Child failed before/at exec; reap it so no zombie is left.
    int status = 0;
    while (waitpid(child, &status, 0) < 0 && errno == EINTR) {
    }
    return fail("start shell", count > 0 ? failure : errno);
  }
  const int flags = fcntl(master.value, F_GETFL, 0);
  if (flags < 0 || fcntl(master.value, F_SETFL, flags | O_NONBLOCK) < 0) {
    const int err = errno;
    kill(-child, SIGKILL);
    kill(child, SIGKILL);
    int status = 0;
    while (waitpid(child, &status, 0) < 0 && errno == EINTR) {
    }
    return fail("configure PTY master", err);
  }
  return std::shared_ptr<PtyProcess>(
      new PtyProcess(master.Release(), child));
}

PtyProcess::~PtyProcess() {
  Shutdown();
  if (master_ >= 0) close(master_);
}

ssize_t PtyProcess::Read(void* buffer, std::size_t capacity, int* error) {
  const ssize_t count = read(master_, buffer, capacity);
  if (count > 0) {
    output_bytes_.fetch_add(static_cast<std::uint64_t>(count));
    last_output_ms_.store(
        std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now().time_since_epoch())
            .count());
  }
  if (count >= 0) {
    if (error) *error = 0;
    return count;
  }
  const int err = errno;
  if (error) *error = err;
  if (err == EAGAIN || err == EWOULDBLOCK) return 0;
  return -1;
}

ssize_t PtyProcess::TryWrite(const void* buffer, std::size_t size,
                             int* error) {
  std::lock_guard lock(write_mutex_);
  const ssize_t count = write(master_, buffer, size);
  if (error) *error = count < 0 ? errno : 0;
  return count;
}

bool PtyProcess::WriteRaw(std::string_view bytes) {
  std::lock_guard lock(write_mutex_);
  std::size_t offset = 0;
  const auto deadline =
      std::chrono::steady_clock::now() + std::chrono::milliseconds(500);
  while (offset < bytes.size()) {
    const ssize_t count =
        write(master_, bytes.data() + offset, bytes.size() - offset);
    if (count > 0) {
      offset += static_cast<std::size_t>(count);
      continue;
    }
    if (count < 0 && errno != EAGAIN && errno != EWOULDBLOCK &&
        errno != EINTR) {
      return false;
    }
    if (std::chrono::steady_clock::now() >= deadline) return false;
    pollfd pfd{.fd = master_, .events = POLLOUT, .revents = 0};
    poll(&pfd, 1, 20);
  }
  return true;
}

bool PtyProcess::Resize(int columns, int rows, std::string* error) {
  if (columns <= 0 || rows <= 0) {
    if (error) *error = "invalid terminal size";
    return false;
  }
  winsize ws{};
  ws.ws_col = static_cast<unsigned short>(columns);
  ws.ws_row = static_cast<unsigned short>(rows);
  if (ioctl(master_, TIOCSWINSZ, &ws) < 0) {
    if (error) *error = ErrnoText("TIOCSWINSZ", errno);
    return false;
  }
  return true;
}

std::optional<PtyExit> PtyProcess::PollExit() {
  std::lock_guard lock(child_mutex_);
  if (exit_) return exit_;
  if (child_ <= 0) return std::nullopt;
  int status = 0;
  pid_t result;
  do {
    result = waitpid(child_, &status, WNOHANG);
  } while (result < 0 && errno == EINTR);
  if (result == 0) return std::nullopt;
  child_ = -1;
  if (result > 0 && WIFEXITED(status)) {
    exit_ = PtyExit{false, WEXITSTATUS(status)};
  } else if (result > 0 && WIFSIGNALED(status)) {
    exit_ = PtyExit{true, WTERMSIG(status)};
  } else {
    exit_ = PtyExit{true, 0};  // reaped elsewhere; code unknown
  }
  return exit_;
}

bool PtyProcess::OutputQuietFor(int quiet_ms) const {
  if (output_bytes_.load() == 0) return false;
  const long long now =
      std::chrono::duration_cast<std::chrono::milliseconds>(
          std::chrono::steady_clock::now().time_since_epoch())
          .count();
  return now - last_output_ms_.load() >= quiet_ms;
}

void PtyProcess::Shutdown() {
  if (closing_.exchange(true)) return;
  // Hang up the foreground job first (what closing a real terminal
  // does), then the shell's own group; escalate to SIGKILL after a
  // short grace so a wedged job cannot block app shutdown.
  const pid_t foreground = tcgetpgrp(master_);
  if (foreground > 0 && foreground != getpgrp()) kill(-foreground, SIGHUP);
  pid_t child;
  {
    std::lock_guard lock(child_mutex_);
    child = child_;
  }
  if (child > 0) {
    kill(-child, SIGHUP);
    kill(child, SIGHUP);
  }
  const auto deadline =
      std::chrono::steady_clock::now() + std::chrono::milliseconds(300);
  while (std::chrono::steady_clock::now() < deadline) {
    if (PollExit()) return;
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
  }
  if (foreground > 0 && foreground != getpgrp()) kill(-foreground, SIGKILL);
  {
    std::lock_guard lock(child_mutex_);
    child = child_;
  }
  if (child > 0) {
    kill(-child, SIGKILL);
    kill(child, SIGKILL);
  }
  // Blocking reap (bounded by SIGKILL delivery).
  std::lock_guard lock(child_mutex_);
  if (child_ > 0) {
    int status = 0;
    pid_t result;
    do {
      result = waitpid(child_, &status, 0);
    } while (result < 0 && errno == EINTR);
    child_ = -1;
    if (result > 0 && WIFEXITED(status)) {
      exit_ = PtyExit{false, WEXITSTATUS(status)};
    } else if (result > 0 && WIFSIGNALED(status)) {
      exit_ = PtyExit{true, WTERMSIG(status)};
    }
  }
}

std::string PtyProcess::ApplyLatches(std::string_view chunk) {
  if (chunk.empty() || (!ctrl_armed_.load() && !alt_armed_.load())) {
    return std::string(chunk);
  }
  const bool ctrl = ctrl_armed_.exchange(false);
  const bool alt = alt_armed_.exchange(false);
  std::string out;
  if (alt) out.push_back('\x1b');
  char first = chunk.front();
  if (ctrl) {
    // Letters and @[\]^_ map to control codes; anything else passes
    // through unchanged (latch still clears, Termux-style).
    if ((first >= 'a' && first <= 'z') ||
        (first >= '@' && first <= '_')) {
      first = static_cast<char>(first & 0x1f);
    }
  }
  out.push_back(first);
  out.append(chunk.substr(1));
  std::function<void()> callback;
  {
    std::lock_guard lock(latch_mutex_);
    callback = latch_callback_;
  }
  if (callback) callback();
  return out;
}

}  // namespace tiehuxer::terminal

