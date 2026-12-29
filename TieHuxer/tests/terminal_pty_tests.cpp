// Host tests for the self-written PTY core (src/terminal/pty_process).
// Runs the same code the Android backend uses, against /bin/sh.
// Build: g++ -std=c++20 -I src tests/terminal_pty_tests.cpp
//        src/terminal/pty_process.cpp -o /tmp/terminal-pty-tests
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <thread>

#include "terminal/pty_process.h"

namespace {

int failures = 0;
int checks = 0;

void Check(bool ok, const char* name) {
  ++checks;
  std::printf("%s %s\n", ok ? "PASS" : "FAIL", name);
  if (!ok) ++failures;
}

// Reads until `needle` appears in the accumulated output or timeout.
bool ReadUntil(tiehuxer::terminal::PtyProcess& process,
               const std::string& needle, std::string* transcript,
               int timeout_ms = 5000) {
  const auto deadline = std::chrono::steady_clock::now() +
                        std::chrono::milliseconds(timeout_ms);
  char buffer[4096];
  while (std::chrono::steady_clock::now() < deadline) {
    int error = 0;
    const ssize_t count = process.Read(buffer, sizeof(buffer), &error);
    if (count > 0) {
      transcript->append(buffer, static_cast<std::size_t>(count));
      if (transcript->find(needle) != std::string::npos) return true;
    } else if (count < 0) {
      return transcript->find(needle) != std::string::npos;
    } else {
      std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
  }
  return transcript->find(needle) != std::string::npos;
}

tiehuxer::terminal::PtyOptions HostOptions() {
  tiehuxer::terminal::PtyOptions options;
  options.executable = "/bin/sh";
  options.arguments = {"-i"};
  options.environment =
      tiehuxer::terminal::DefaultShellEnvironment("/tmp", "/tmp");
  options.environment["PS1"] = "PTYTEST$ ";
  options.columns = 80;
  options.rows = 24;
  return options;
}

}  // namespace

int main() {
  using namespace tiehuxer::terminal;

  // exec failure is a start error, not a zombie session.
  {
    PtyOptions options = HostOptions();
    options.executable = "/nonexistent/tiehuxer-no-shell";
    std::string error;
    auto process = PtyProcess::Start(options, &error);
    Check(!process && !error.empty(), "exec failure reported at start");
    std::printf("     error: %s\n", error.c_str());
  }

  // Latch transforms (pure logic).
  {
    std::string error;
    auto process = PtyProcess::Start(HostOptions(), &error);
    Check(process != nullptr, "latch fixture starts");
    if (process) {
      process->SetCtrlArmed(true);
      Check(process->ApplyLatches("c") == std::string(1, '\x03'),
            "CTRL latch: c -> ^C");
      Check(!process->ctrl_armed(), "CTRL latch clears after use");
      process->SetAltArmed(true);
      Check(process->ApplyLatches("x") == "\x1bx",
            "ALT latch: x -> ESC x");
      Check(process->ApplyLatches("plain") == "plain",
            "no latch passes through");
      process->Shutdown();
    }
  }

  std::string error;
  auto process = PtyProcess::Start(HostOptions(), &error);
  Check(process != nullptr, "shell starts on PTY");
  if (!process) {
    std::printf("start error: %s\n", error.c_str());
    return 1;
  }
  std::string transcript;
  Check(ReadUntil(*process, "PTYTEST$ ", &transcript), "prompt appears");

  // echo + ls + env + cwd.
  process->WriteRaw("echo hello-pty; ls / >/dev/null && echo ls-ok; "
                    "echo TERM=$TERM HOME=$HOME; pwd\n");
  Check(ReadUntil(*process, "hello-pty", &transcript), "echo output");
  Check(ReadUntil(*process, "ls-ok", &transcript), "ls runs");
  Check(ReadUntil(*process, "TERM=xterm-256color HOME=/tmp", &transcript),
        "TERM/HOME environment");

  // Resize: stty size reflects TIOCSWINSZ.
  process->WriteRaw("stty size\n");
  Check(ReadUntil(*process, "24 80", &transcript), "initial size 24 80");
  std::string resize_error;
  Check(process->Resize(100, 40, &resize_error), "resize accepted");
  transcript.clear();
  process->WriteRaw("stty size\n");
  Check(ReadUntil(*process, "40 100", &transcript),
        "stty size after resize 40 100");
  // Phone-panel geometry from the 2026-12-17 user report.
  Check(process->Resize(44, 19, &resize_error), "resize to 44x19");
  transcript.clear();
  process->WriteRaw("stty size\n");
  Check(ReadUntil(*process, "19 44", &transcript),
        "stty size after resize 19 44");

  // Ctrl+C through the line discipline interrupts sleep.
  transcript.clear();
  process->WriteRaw("sleep 30\n");
  std::this_thread::sleep_for(std::chrono::milliseconds(300));
  const auto interrupted_at = std::chrono::steady_clock::now();
  process->WriteRaw(std::string(1, '\x03'));
  const bool prompt_back = ReadUntil(*process, "PTYTEST$ ", &transcript);
  const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
                           std::chrono::steady_clock::now() - interrupted_at)
                           .count();
  Check(prompt_back && elapsed < 3000, "Ctrl+C interrupts sleep");
  std::printf("     prompt back in %lld ms\n",
              static_cast<long long>(elapsed));

  // exit code reporting.
  process->WriteRaw("exit 7\n");
  std::optional<PtyExit> exit;
  for (int i = 0; i < 200 && !exit; ++i) {
    exit = process->PollExit();
    if (!exit) std::this_thread::sleep_for(std::chrono::milliseconds(10));
  }
  Check(exit && !exit->signaled && exit->code == 7,
        "exit 7 reported as code 7");

  // Signal reporting: kill the shell itself.
  {
    auto victim = PtyProcess::Start(HostOptions(), &error);
    Check(victim != nullptr, "signal fixture starts");
    if (victim) {
      std::string t;
      ReadUntil(*victim, "PTYTEST$ ", &t);
      // Interactive shells ignore SIGTERM; SIGKILL proves the
      // signaled-exit reporting path.
      victim->WriteRaw("kill -KILL $$\n");
      std::optional<PtyExit> sig_exit;
      for (int i = 0; i < 200 && !sig_exit; ++i) {
        sig_exit = victim->PollExit();
        if (!sig_exit)
          std::this_thread::sleep_for(std::chrono::milliseconds(10));
      }
      Check(sig_exit && sig_exit->signaled && sig_exit->code == 9,
            "SIGKILL reported as signaled 9");
    }
  }

  // Shutdown cleans up a running sleep + shell (SIGHUP -> SIGKILL path
  // must return promptly and reap).
  {
    auto sleeper = PtyProcess::Start(HostOptions(), &error);
    Check(sleeper != nullptr, "shutdown fixture starts");
    if (sleeper) {
      std::string t;
      ReadUntil(*sleeper, "PTYTEST$ ", &t);
      sleeper->WriteRaw("sleep 30\n");
      std::this_thread::sleep_for(std::chrono::milliseconds(200));
      const auto started = std::chrono::steady_clock::now();
      sleeper->Shutdown();
      const auto took = std::chrono::duration_cast<std::chrono::milliseconds>(
                            std::chrono::steady_clock::now() - started)
                            .count();
      Check(sleeper->PollExit().has_value(), "shutdown reaps child");
      Check(took < 3000, "shutdown is prompt");
      std::printf("     shutdown took %lld ms\n",
                  static_cast<long long>(took));
    }
  }

  // Short prompt + stale COLUMNS (user report 2026-12-17): the ENV
  // rc sets a last-segment prompt even in a deep CJK cwd, and an
  // inherited COLUMNS must not reach the shell (ls would lay out
  // columns for the wrong width instead of the PTY winsize).
  {
    namespace fs = std::filesystem;
    const fs::path root = fs::temp_directory_path() /
                          "tiehuxer-prompt-test";
    const fs::path project = root / "Projects" / "我的应用2";
    std::error_code ec;
    fs::create_directories(project, ec);
    const fs::path rc = root / ".tiehuxer-shellrc";
    { std::ofstream(rc) << ShellRcContents(); }
    setenv("COLUMNS", "80", 1);
    setenv("LINES", "24", 1);
    PtyOptions options;
    options.executable = "/bin/sh";
    options.arguments = {"-i"};
    options.working_directory = project.string();
    options.environment = DefaultShellEnvironment(root.string(), "/tmp");
    options.environment["ENV"] = rc.string();
    options.columns = 44;
    options.rows = 19;
    auto shell = PtyProcess::Start(options, &error);
    unsetenv("COLUMNS");
    unsetenv("LINES");
    Check(shell != nullptr, "short-prompt fixture starts");
    if (shell) {
      std::string t;
      Check(ReadUntil(*shell, "我的应用2 $ ", &t),
            "prompt shows last cwd segment only");
      Check(ShellRcContents().find("runelf()") != std::string::npos &&
                ShellRcContents().find("echo;") != std::string::npos,
            "shellrc runelf helper with trailing echo");
      Check(ShellRcContents().find("$HOME/linux-bin/$1") !=
                    std::string::npos &&
                ShellRcContents().find("./$1") == std::string::npos,
            "runelf passes an absolute path to linker64");
      Check(shell->OutputQuietFor(0),
            "output-quiet true after first prompt read");
      Check(t.find("tiehuxer-prompt-test") == std::string::npos,
            "prompt does not print the full path");
      t.clear();
      shell->WriteRaw("echo COLUMNS=[$COLUMNS] LINES=[$LINES]\n");
      Check(ReadUntil(*shell, "COLUMNS=[] LINES=[]", &t),
            "inherited COLUMNS/LINES dropped");
      t.clear();
      shell->WriteRaw("cd /\n");
      Check(ReadUntil(*shell, "/ $ ", &t),
            "prompt at root shows /");
      shell->Shutdown();
    }
    fs::remove_all(root, ec);
  }

  std::printf("%d checks, %d failures\n", checks, failures);
  return failures == 0 ? 0 : 1;
}
