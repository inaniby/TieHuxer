// Adapter from the self-written PTY core (pty_process.h) to
// Lib-Terminal's public TerminalBackend interface. The library is used
// read-only: no fork, no patch. OpenTransportAsync attaches this backend
// exactly like the library's own desktop shell backend, which is
// compiled out on Android.
#pragma once

#include <memory>

#include <huxerui/terminal.h>

#include "pty_process.h"

namespace tiehuxer::terminal {

class PtyBackend final : public huxerui::terminal::TerminalBackend {
 public:
  explicit PtyBackend(std::shared_ptr<PtyProcess> process)
      : process_(std::move(process)) {}

  // Shared with the page so the special-key bar can write straight to
  // the PTY master (TerminalSession has no public write API).
  const std::shared_ptr<PtyProcess>& process() const { return process_; }

  huxerui::Task<huxerui::terminal::TerminalResult<
      huxerui::terminal::TerminalRead>>
  ReadAsync(std::size_t maximum_bytes) override;
  huxerui::Task<huxerui::terminal::TerminalResult<void>> WriteAsync(
      huxerui::Bytes bytes) override;
  huxerui::Task<huxerui::terminal::TerminalResult<void>> ResizeAsync(
      huxerui::terminal::TerminalSize size) override;
  huxerui::Task<huxerui::terminal::TerminalResult<void>> CloseAsync()
      override;

 private:
  std::shared_ptr<PtyProcess> process_;
};

struct OpenedShell {
  huxerui::terminal::TerminalSession session;
  std::shared_ptr<PtyProcess> process;
};

// Starts the PTY child (on a worker thread; fork from a multithreaded
// process is handled inside PtyProcess::Start) and attaches it as a
// Lib-Terminal transport session. Call on the application thread and
// await the result there, like OpenShellAsync.
huxerui::Task<huxerui::terminal::TerminalResult<OpenedShell>>
OpenPtyShellAsync(PtyOptions options,
                  huxerui::terminal::TerminalSessionOptions session_options =
                      {});

}  // namespace tiehuxer::terminal
