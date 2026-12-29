// See pty_backend.h. The read/write loops mirror Lib-Terminal's own
// desktop POSIX backend (non-blocking fd + Delay poll on the UI thread),
// so no extra reader thread and no cross-thread session access.
#include "pty_backend.h"

#include <cerrno>
#include <chrono>
#include <cstring>
#include <utility>

namespace tiehuxer::terminal {
namespace {

using namespace huxerui::terminal;
using namespace std::chrono_literals;

TerminalError MakeError(TerminalErrorCode code, std::string message) {
  return TerminalError{code, std::move(message)};
}

TerminalExit ToExit(const PtyExit& exit) {
  if (exit.signaled) {
    return TerminalExit{TerminalExitReason::Signaled, exit.code};
  }
  return TerminalExit{TerminalExitReason::Exited, exit.code};
}

}  // namespace

huxerui::Task<TerminalResult<TerminalRead>> PtyBackend::ReadAsync(
    std::size_t maximum_bytes) {
  using Result = TerminalResult<TerminalRead>;
  huxerui::Bytes bytes(maximum_bytes);
  // After EOF/EIO the child may need a moment to become reapable; wait
  // briefly so the exit code/signal is reported instead of a bare
  // disconnect.
  int eof_waits = 0;
  while (!process_->closing()) {
    int error = 0;
    const ssize_t count =
        process_->Read(bytes.data(), bytes.size(), &error);
    if (count > 0) {
      bytes.resize(static_cast<std::size_t>(count));
      co_return Result::Success(TerminalRead{std::move(bytes)});
    }
    if (count < 0 && error != EIO) {
      co_return Result::Failure(MakeError(
          TerminalErrorCode::IoFailed,
          std::string("读取终端输出失败: ") + std::strerror(error)));
    }
    if (count < 0 || error == 0) {
      // EOF (slave closed) or no data: check whether the child ended.
      if (const auto exit = process_->PollExit()) {
        // One last drain attempt before reporting the exit, so final
        // output is not lost.
        int drain_error = 0;
        const ssize_t drained =
            process_->Read(bytes.data(), bytes.size(), &drain_error);
        if (drained > 0) {
          bytes.resize(static_cast<std::size_t>(drained));
          co_return Result::Success(TerminalRead{std::move(bytes)});
        }
        co_return Result::Success(TerminalRead{ToExit(*exit)});
      }
      if (count < 0 && ++eof_waits > 125) {  // ~1s of EIO, no reap
        co_return Result::Success(TerminalRead{TerminalExit{
            TerminalExitReason::Disconnected, std::nullopt}});
      }
    }
    co_await huxerui::Delay(8ms);
  }
  co_return Result::Failure(
      MakeError(TerminalErrorCode::Closed, "终端已关闭"));
}

huxerui::Task<TerminalResult<void>> PtyBackend::WriteAsync(
    huxerui::Bytes bytes) {
  using Result = TerminalResult<void>;
  // CTRL/ALT latch from the key bar applies to the next typed chunk.
  const std::string chunk = process_->ApplyLatches(std::string_view(
      reinterpret_cast<const char*>(bytes.data()), bytes.size()));
  std::size_t offset = 0;
  while (offset < chunk.size() && !process_->closing()) {
    int error = 0;
    const ssize_t count = process_->TryWrite(
        chunk.data() + offset, chunk.size() - offset, &error);
    if (count > 0) {
      offset += static_cast<std::size_t>(count);
    } else if (count < 0 && error != EAGAIN && error != EWOULDBLOCK &&
               error != EINTR) {
      co_return Result::Failure(MakeError(
          TerminalErrorCode::IoFailed,
          std::string("写入终端输入失败: ") + std::strerror(error)));
    } else {
      co_await huxerui::Delay(8ms);
    }
  }
  co_return offset == chunk.size()
                ? Result::Success()
                : Result::Failure(
                      MakeError(TerminalErrorCode::Closed, "终端已关闭"));
}

huxerui::Task<TerminalResult<void>> PtyBackend::ResizeAsync(
    TerminalSize size) {
  using Result = TerminalResult<void>;
  if (process_->closing()) {
    co_return Result::Failure(
        MakeError(TerminalErrorCode::Closed, "终端已关闭"));
  }
  std::string error;
  if (!process_->Resize(size.columns, size.rows, &error)) {
    co_return Result::Failure(
        MakeError(TerminalErrorCode::IoFailed, std::move(error)));
  }
  co_return Result::Success();
}

huxerui::Task<TerminalResult<void>> PtyBackend::CloseAsync() {
  // Shutdown blocks briefly (SIGHUP grace + reap); keep it off the UI
  // thread.
  return huxerui::RunWorker([process = process_] {
    process->Shutdown();
    return TerminalResult<void>::Success();
  });
}

huxerui::Task<TerminalResult<OpenedShell>> OpenPtyShellAsync(
    PtyOptions options, TerminalSessionOptions session_options) {
  using Result = TerminalResult<OpenedShell>;
  options.columns = session_options.initial_size.columns;
  options.rows = session_options.initial_size.rows;
  auto started = co_await huxerui::RunWorker(
      [options]() -> TerminalResult<std::shared_ptr<PtyProcess>> {
        std::string error;
        auto process = PtyProcess::Start(options, &error);
        if (!process) {
          return TerminalResult<std::shared_ptr<PtyProcess>>::Failure(
              MakeError(TerminalErrorCode::StartFailed, std::move(error)));
        }
        return TerminalResult<std::shared_ptr<PtyProcess>>::Success(
            std::move(process));
      });
  if (!started.Succeeded()) {
    co_return Result::Failure(std::move(started).Error());
  }
  auto process = std::move(started).Value();
  auto session = co_await OpenTransportAsync(
      std::make_unique<PtyBackend>(process), session_options);
  if (!session.Succeeded()) {
    process->Shutdown();
    co_return Result::Failure(std::move(session).Error());
  }
  co_return Result::Success(
      OpenedShell{std::move(session).Value(), std::move(process)});
}

}  // namespace tiehuxer::terminal
