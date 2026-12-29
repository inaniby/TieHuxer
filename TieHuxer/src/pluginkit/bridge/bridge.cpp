// TieHuxer legacy native bridge plugin (PluginKit migration phase 2,
// design research/PLUGIN-KIT-MIGRATION-DESIGN-20261224.md sections
// 3 and 5). This plugin.so ships with the APK; installing a legacy
// native package (sdkVersion <= 7 .rmx, C or .t-compiled, exporting
// tiehuxer_native_*_v1) converts it to a PluginKit directory package
// whose entry is this bridge and whose original plugin.so is renamed
// legacy.so. The bridge dlopens legacy.so from
// PluginContext::BundleDirectory() inside the worker and forwards
// the four contract families' Call(op, params_json) to the legacy
// C ABI verbatim: op is the legacy op name (menu_action /
// completion / toolchain_build / build_task), params and result
// (including effects[]) are the legacy JSON payloads untouched.
// Effects are applied by the host, never here.
//
// Legacy host_call (tiehuxer_native_set_host_v1 table) is blocking
// C; PluginKit host services are Task coroutines that must run on
// the managed invocation. The bridge therefore runs each legacy
// call on a dedicated thread and pumps host_call requests back to
// the Call coroutine, which co_awaits the matching
// tiehuxer.host.* service (the seven Host* contracts in
// sdk/tiehuxer_contract.h, the single contract header) and
// delivers the reply to the blocked legacy thread. The host
// injects a per-call context token into the family params
// (contract::kCallContextField); the bridge strips it before
// forwarding to legacy code and re-injects it on host calls
// (call_token.h), so legacy params stay byte-identical to the
// old worker protocol and the host can route each host call to
// the in-flight handler. Calls into one
// legacy package are serialized across all four families, matching
// the old one-plugin-one-worker single thread. The op -> service
// table below mirrors core/plugin_native_contract.cpp
// NativeHostServiceOps;
// keep the two in sync until the old worker retires.
//
// Trust boundary is unchanged from the legacy tier: the worker runs
// with the host UID, fault isolation only, not a sandbox. PluginKit
// workers are shared slots, so a crashing legacy package also
// reports WorkerExited for other packages in the same slot.
//
// Phase 3 typed contracts (Typed* on tiehuxer.<family>.typed)
// deliberately do not bind here: legacy code only speaks the
// op/JSON shape, and converted packages declare exactly the four
// bridge points (PluginKit requires declaration count == factory
// count). The host prefers a typed factory when a new C++ plugin
// declares one and falls back to this bridge otherwise, so
// converted packages are unaffected.

#include <huxerui/pluginkit/plugin.h>
#include "tiehuxer_contract.bindings.h"
#include "call_token.h"

#include <dlfcn.h>
#if defined(__ANDROID__)
#include <android/dlext.h>
#include <fcntl.h>
#include <unistd.h>
#endif

#include <algorithm>
#include <condition_variable>
#include <cstdio>
#include <cstring>
#include <deque>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <utility>

namespace {

namespace contract = tiehuxer::contract;
using huxerui::AwaitCallback;
using huxerui::CallbackCompletion;
using huxerui::Task;
using huxerui::pluginkit::Error;
using huxerui::pluginkit::ErrorCode;
using huxerui::pluginkit::GetService;
using huxerui::pluginkit::PluginContext;

// Legacy ABI limits (plugin-sdk/native/tiehuxer_native.h).
constexpr std::size_t kMaxParamsBytes = 128 * 1024;
constexpr std::size_t kMaxResultBytes = 220 * 1024;
constexpr int kLegacyAbiVersion = 1;
constexpr const char* kLegacyFileName = "resources/legacy.so";

struct LegacyInfo {
  int abi_version;
  const char* id;
};
using LegacyQueryFn = const LegacyInfo* (*)();
using LegacyCallFn = int (*)(const char* op, const char* params_json,
                             char* out, int out_cap);
struct LegacyHostTable {
  int abi_version;
  int (*call)(const char* op, const char* params_json, char* out,
              int out_cap);
};
using LegacySetHostFn = void (*)(const LegacyHostTable* host);

int HostCallThunk(const char* op, const char* params_json, char* out,
                  int out_cap);

// FIFO async mutex: legacy calls serialize without blocking the
// worker application thread while queued.
class AsyncMutex {
public:
  Task<void> Lock() {
    auto waiter = std::make_shared<Waiter>();
    co_await AwaitCallback<void>(
        [this, waiter](CallbackCompletion<void> completion) {
          std::lock_guard lock(mutex_);
          if (!locked_ && waiters_.empty()) {
            locked_ = true;
            completion.Complete();
          } else {
            waiter->completion = completion;
            waiters_.push_back(waiter);
          }
          return [this, waiter] {
            std::lock_guard lock(mutex_);
            waiter->cancelled = true;
          };
        });
  }

  // Callable from any thread (the legacy thread releases the lock
  // when the coroutine was cancelled mid-call).
  void Unlock() {
    std::optional<CallbackCompletion<void>> next;
    {
      std::lock_guard lock(mutex_);
      while (!waiters_.empty() && waiters_.front()->cancelled) {
        waiters_.pop_front();
      }
      if (waiters_.empty()) {
        locked_ = false;
        return;
      }
      next = waiters_.front()->completion;
      waiters_.pop_front();
      // Ownership transfers to the woken waiter; locked_ stays true.
    }
    next->Complete();
  }

private:
  struct Waiter {
    std::optional<CallbackCompletion<void>> completion;
    bool cancelled = false;
  };

  std::mutex mutex_;
  bool locked_ = false;
  std::deque<std::shared_ptr<Waiter>> waiters_;
};

// One loaded legacy package. The bridge .so is copied into every
// converted package, so each package gets its own copy of these
// statics in the worker; the cache only dedupes re-activation of
// the same bundle. The handle is deliberately never dlclosed: the
// old worker never unloaded either, and legacy code may hold
// threads or atexit-style state that outlives deactivation.
struct LegacyPlugin {
  void* handle = nullptr;
  LegacyCallFn call = nullptr;
  std::string id;
  std::string bundle_directory;
  AsyncMutex call_mutex;
};

std::mutex g_legacy_mutex;
std::shared_ptr<LegacyPlugin> g_legacy;

[[noreturn]] void FailLoad(const std::string& message) {
  std::fprintf(stderr, "TieHuxerBridge: %s\n", message.c_str());
  throw Error(ErrorCode::InvalidPackage, message);
}

std::shared_ptr<LegacyPlugin> LoadLegacy(const PluginContext& context) {
  const std::string bundle = context.BundleDirectory().Path();
  {
    std::lock_guard lock(g_legacy_mutex);
    if (g_legacy && g_legacy->bundle_directory == bundle) {
      return g_legacy;
    }
  }
  // File::Child takes a single name; join the relative path
  // (resources/legacy.so) manually.
  const std::string path = bundle + "/" + kLegacyFileName;
  dlerror();
#if defined(__ANDROID__)
  // The bundle lives in app-private data storage, where plain
  // dlopen(path) is denied by W^X/SELinux; load via fd like
  // Lib-PluginKit loads plugin.so itself.
  void* handle = nullptr;
  const int fd = open(path.c_str(), O_RDONLY | O_CLOEXEC);
  if (fd >= 0) {
    android_dlextinfo info{};
    info.flags = ANDROID_DLEXT_USE_LIBRARY_FD;
    info.library_fd = fd;
    handle = android_dlopen_ext(path.c_str(), RTLD_NOW | RTLD_LOCAL,
                                &info);
    close(fd);
  }
#else
  void* handle = dlopen(path.c_str(), RTLD_NOW | RTLD_LOCAL);
#endif
  if (!handle) {
    const char* error = dlerror();
    FailLoad(std::string("旧原生插件 legacy.so 加载失败：") +
             (error ? error : "dlopen failed"));
  }
  auto query = reinterpret_cast<LegacyQueryFn>(
      dlsym(handle, "tiehuxer_native_query_v1"));
  auto call = reinterpret_cast<LegacyCallFn>(
      dlsym(handle, "tiehuxer_native_call_v1"));
  if (!query || !call) {
    FailLoad("旧原生插件缺少 tiehuxer_native_query_v1/"
             "tiehuxer_native_call_v1 入口符号");
  }
  const LegacyInfo* info = query();
  if (!info || !info->id) {
    FailLoad("旧原生插件 query 未返回插件信息");
  }
  if (info->abi_version != kLegacyAbiVersion) {
    FailLoad("旧原生插件 ABI 版本不支持：" +
             std::to_string(info->abi_version) + "（桥支持 1）");
  }
  if (context.Info().id != info->id) {
    FailLoad("旧原生插件 id 不一致：清单 " + context.Info().id +
             "，legacy.so 报告 " + info->id);
  }
  static const LegacyHostTable kHostTable{kLegacyAbiVersion,
                                          &HostCallThunk};
  if (auto set_host = reinterpret_cast<LegacySetHostFn>(
          dlsym(handle, "tiehuxer_native_set_host_v1"))) {
    set_host(&kHostTable);
  }
  auto plugin = std::make_shared<LegacyPlugin>();
  plugin->handle = handle;
  plugin->call = call;
  plugin->id = info->id;
  plugin->bundle_directory = bundle;
  std::lock_guard lock(g_legacy_mutex);
  if (!g_legacy || g_legacy->bundle_directory == bundle) {
    g_legacy = plugin;
  }
  return plugin;
}

// Shared state for one in-flight legacy call: the legacy thread
// produces host_call requests and the final result; the Call
// coroutine consumes requests and answers them.
struct CallState {
  std::shared_ptr<LegacyPlugin> plugin;
  // Per-call host context token, stripped from the family params
  // and re-injected into host_call params (call_token.h).
  std::string call_token;

  std::mutex mutex;
  std::condition_variable answered;
  // Host-call request slot (legacy thread -> coroutine -> legacy).
  bool host_pending = false;    // request waiting for dispatch
  bool host_dispatching = false;
  bool host_answered = false;
  std::string host_op;
  std::string host_params;
  std::string host_result;
  std::string host_error;
  // Final result (legacy thread -> coroutine).
  bool finished = false;
  int legacy_rc = -1;
  std::string legacy_out;
  // Coroutine abandoned the call (cancellation/deadline): the
  // legacy thread must release the call mutex itself on exit.
  bool coroutine_gone = false;
  bool lock_released = false;
  std::optional<CallbackCompletion<void>> wake;

  // Wakes the pump coroutine if it is waiting. Caller holds mutex.
  void WakeLocked() {
    if (wake) {
      auto completion = std::move(*wake);
      wake.reset();
      completion.Complete();
    }
  }

  bool HasEventLocked() const {
    return finished || (host_pending && !host_dispatching);
  }

  void ReleaseLockOnce() {
    {
      std::lock_guard lock(mutex);
      if (lock_released) return;
      lock_released = true;
    }
    plugin->call_mutex.Unlock();
  }
};

// The call currently running on this legacy thread, if any.
thread_local CallState* g_current_call = nullptr;

void WriteOut(char* out, int out_cap, const std::string& text) {
  const std::size_t count =
      std::min(text.size(), static_cast<std::size_t>(out_cap - 1));
  std::memcpy(out, text.data(), count);
  out[count] = '\0';
}

int HostCallThunk(const char* op, const char* params_json, char* out,
                  int out_cap) {
  if (!op || !params_json || !out || out_cap <= 0) return -1;
  CallState* state = g_current_call;
  if (!state) {
    WriteOut(out, out_cap, "host service only available during a call");
    return -1;
  }
  if (std::strlen(params_json) > kMaxParamsBytes) {
    WriteOut(out, out_cap, "host_call params exceed 128 KiB");
    return -1;
  }
  std::unique_lock lock(state->mutex);
  if (state->coroutine_gone) {
    WriteOut(out, out_cap, "host call cancelled");
    return -1;
  }
  state->host_op = op;
  state->host_params = params_json;
  state->host_pending = true;
  state->host_dispatching = false;
  state->host_answered = false;
  state->WakeLocked();
  state->answered.wait(lock, [&] {
    return state->host_answered || state->coroutine_gone;
  });
  state->host_pending = false;
  state->host_dispatching = false;
  if (!state->host_answered) {
    WriteOut(out, out_cap, "host call cancelled");
    return -1;
  }
  if (!state->host_error.empty()) {
    WriteOut(out, out_cap, state->host_error);
    return -1;
  }
  if (state->host_result.size() >= static_cast<std::size_t>(out_cap)) {
    WriteOut(out, out_cap, "host result too large");
    return -1;
  }
  WriteOut(out, out_cap, state->host_result);
  return 0;
}

// Routes one legacy host_call op to its tiehuxer.host.* service.
// The table mirrors NativeHostServiceOps in
// core/plugin_native_contract.cpp.
// Unknown ops are refused by name here; grant checks are PluginKit's
// (per service contract) plus the host implementation's op check.
Task<std::string> DispatchHostCall(std::string op,
                                   std::string params_json) {
  if (op == "diagnostics.report" || op == "diagnostics.notify") {
    co_return co_await GetService<contract::HostDiagnostics>()->Call(
        std::move(op), std::move(params_json));
  }
  if (op == "progress.report") {
    co_return co_await GetService<contract::HostProgress>()->Call(
        std::move(op), std::move(params_json));
  }
  if (op == "workspace.read_text" || op == "workspace.write_text" ||
      op == "workspace.request_delete" || op == "workspace.target") {
    co_return co_await GetService<contract::HostWorkspace>()->Call(
        std::move(op), std::move(params_json));
  }
  if (op == "complete.context") {
    co_return co_await GetService<contract::HostComplete>()->Call(
        std::move(op), std::move(params_json));
  }
  if (op == "editor.selected_text" || op == "editor.document_text" ||
      op == "editor.replace_selection") {
    co_return co_await GetService<contract::HostEditor>()->Call(
        std::move(op), std::move(params_json));
  }
  if (op == "designer.snapshot") {
    co_return co_await GetService<contract::HostDesigner>()->Call(
        std::move(op), std::move(params_json));
  }
  if (op == "project.info" || op == "project.settings") {
    co_return co_await GetService<contract::HostProject>()->Call(
        std::move(op), std::move(params_json));
  }
  throw Error(ErrorCode::ServiceDenied, "未知宿主服务调用：" + op);
}

void RunLegacyCall(std::shared_ptr<CallState> state, std::string op,
                   std::string params_json) {
  g_current_call = state.get();
  std::string out(kMaxResultBytes + 1, '\0');
  const int rc = state->plugin->call(
      op.c_str(), params_json.c_str(), out.data(),
      static_cast<int>(out.size()));
  g_current_call = nullptr;
  bool release_lock = false;
  {
    std::lock_guard lock(state->mutex);
    state->legacy_rc = rc;
    state->legacy_out = out.c_str();
    state->finished = true;
    release_lock = state->coroutine_gone;
    state->WakeLocked();
  }
  if (release_lock) state->ReleaseLockOnce();
}

// One forwarded call, shared by all four families. op/params/result
// are the legacy payloads verbatim; a legacy failure (rc != 0)
// becomes a PluginFailed error carrying the legacy error text, so
// the host sees the same message the old worker reported.
Task<std::string> ForwardCall(std::shared_ptr<LegacyPlugin> plugin,
                              std::string op, std::string params_json) {
  if (params_json.size() > kMaxParamsBytes) {
    throw Error(ErrorCode::PayloadTooLarge, "params exceed 128 KiB limit");
  }
  auto state = std::make_shared<CallState>();
  state->plugin = plugin;
  // Strip the host's per-call token: legacy code sees exactly the
  // old worker params. Host calls re-inject it below.
  state->call_token = ::tiehuxer::bridge::StripCallToken(&params_json);
  // If this coroutine is cancelled at any co_await below (lock
  // queue, pump, or host-service dispatch), frame teardown runs
  // this guard: a legacy thread parked in host_call wakes with a
  // cancellation error and releases the call mutex when it exits.
  struct AbandonGuard {
    std::shared_ptr<CallState> state;
    bool lock_acquired = false;
    bool thread_started = false;
    ~AbandonGuard() {
      bool release = false;
      {
        std::lock_guard lock(state->mutex);
        state->coroutine_gone = true;
        state->wake.reset();
        release = lock_acquired && (state->finished || !thread_started);
        state->answered.notify_all();
      }
      if (release) state->ReleaseLockOnce();
    }
  } guard{state};
  co_await plugin->call_mutex.Lock();
  guard.lock_acquired = true;
  try {
    // Detached: CallState (held by both sides) is the lifetime
    // anchor; a joinable thread inside it could outlive its owner
    // on the cancellation path.
    std::thread(RunLegacyCall, state, op, params_json).detach();
  } catch (...) {
    plugin->call_mutex.Unlock();
    throw;
  }
  guard.thread_started = true;
  for (;;) {
    co_await AwaitCallback<void>(
        [state](CallbackCompletion<void> completion) {
          std::lock_guard lock(state->mutex);
          if (state->HasEventLocked()) {
            completion.Complete();
          } else {
            state->wake = completion;
          }
          return [state] {
            // Cancellation/deadline: unblock a legacy thread parked
            // in host_call; it releases the call mutex on exit.
            std::lock_guard lock(state->mutex);
            state->coroutine_gone = true;
            state->wake.reset();
            state->answered.notify_all();
          };
        });
    std::string host_op;
    std::string host_params;
    bool dispatch = false;
    bool finished = false;
    {
      std::lock_guard lock(state->mutex);
      if (state->host_pending && !state->host_dispatching) {
        state->host_dispatching = true;
        host_op = state->host_op;
        host_params = state->host_params;
        dispatch = true;
      }
      finished = state->finished;
    }
    if (dispatch) {
      std::string result;
      std::string error;
      try {
        result = co_await DispatchHostCall(
            host_op,
            ::tiehuxer::bridge::InjectCallToken(host_params, state->call_token));
      } catch (const std::exception& e) {
        error = e.what();
      } catch (...) {
        error = "host service failed";
      }
      std::lock_guard lock(state->mutex);
      state->host_result = std::move(result);
      state->host_error = std::move(error);
      state->host_answered = true;
      state->answered.notify_all();
      continue;
    }
    if (finished) break;
  }
  state->ReleaseLockOnce();
  if (state->legacy_rc != 0) {
    std::fprintf(stderr, "TieHuxerBridge: legacy rc=%d out=%s\n",
                 state->legacy_rc, state->legacy_out.c_str());
    throw Error(ErrorCode::PluginFailed,
                state->legacy_out.empty() ? "旧原生插件调用失败"
                                          : state->legacy_out);
  }
  co_return state->legacy_out;
}

template <class Interface>
class BridgeExtension final : public Interface {
public:
  explicit BridgeExtension(const PluginContext& context)
      : plugin_(LoadLegacy(context)) {}

  Task<std::string> Call(std::string op,
                         std::string params_json) override {
    co_return co_await ForwardCall(plugin_, std::move(op),
                                   std::move(params_json));
  }

private:
  std::shared_ptr<LegacyPlugin> plugin_;
};

void OnActivate(const PluginContext& context) {
  // Fail activation by name (missing/invalid legacy.so, id or ABI
  // mismatch) instead of deferring to the first call.
  (void)LoadLegacy(context);
}

void OnDeactivate(const PluginContext&) {
  // legacy.so stays loaded for the worker's lifetime; see
  // LegacyPlugin. PluginKit retires the activation, not the code.
}

}  // namespace

using huxerui::pluginkit::BindExtension;

HPK_EXPORT_PLUGIN(
    OnActivate, OnDeactivate,
    BindExtension<contract::MenuAction,
                  BridgeExtension<contract::MenuAction>>(
        contract::MenuActions),
    BindExtension<contract::Language,
                  BridgeExtension<contract::Language>>(
        contract::Languages),
    BindExtension<contract::Toolchain,
                  BridgeExtension<contract::Toolchain>>(
        contract::Toolchains),
    BindExtension<contract::BuildTask,
                  BridgeExtension<contract::BuildTask>>(
        contract::BuildTasks))
