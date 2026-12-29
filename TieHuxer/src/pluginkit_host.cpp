#include "pluginkit_host.h"

#include <atomic>
#include <cstdint>
#include <fstream>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <random>
#include <utility>

#include <huxerui/pluginkit.h>
#include <huxerui/pluginkit/plugin.h>

#if !defined(_WIN32)
#include <dlfcn.h>
#endif

#include "core/plugin_core.h"
#include "core/plugin_kit_bridge.h"
#include "core/plugin_kit_legacy.h"
#include "core/zip_import.h"
#include "tiehuxer_contract.host.h"

namespace tiehuxer::pluginkit_host {
namespace {

using huxerui::File;
using huxerui::Task;
namespace kit = huxerui::pluginkit;
namespace plugin = core::plugin;

// One in-flight family call's host-service context. PluginKit
// services are singletons without caller identity, so CallFamily
// registers the existing per-call handler under an unguessable
// token (contract::kCallContextField) for exactly the call's
// duration; concurrent calls (completion during a toolchain build,
// two plugins) keep separate handlers, as with the worker pool.
struct CallContext {
  std::string plugin_id;
  Family family;
  plugin::NativeHostCallHandler handler;
};

struct Host {
  std::string data_dir;
  std::unique_ptr<kit::PluginManager> manager;
  std::string error;
  // Held approval from the last Inspect, consumed by install.
  // pending_id/version identify the approved snapshot so install
  // can route a same-id different-version package through
  // UpgradePackage instead of InstallPackage.
  std::optional<std::string> pending_source;
  std::optional<kit::PackageApproval> pending_approval;
  std::string pending_id;
  std::string pending_version;
  std::string pending_digest;
  // Stage-4: declaration extracted from the inspected package
  // (resources/tiehuxer.json verbatim) + its extracted resources
  // root, held until install records the digest-bound snapshot.
  std::string pending_declaration_text;
  std::string pending_package_dir;
  std::mutex contexts_mutex;
  std::map<std::string, std::shared_ptr<CallContext>> contexts;
};

Host& Instance() {
  static Host host;
  return host;
}

std::string NewCallToken() {
  static std::atomic<unsigned long long> counter{0};
  std::random_device device;
  const unsigned long long hi =
      (static_cast<unsigned long long>(device()) << 32) | device();
  const unsigned long long lo =
      (static_cast<unsigned long long>(device()) << 32) | device();
  char buffer[48];
  std::snprintf(buffer, sizeof(buffer), "%016llx%016llx%llx", hi, lo,
                counter.fetch_add(1));
  return buffer;
}

// Host-service implementation shared by the seven contracts: route
// to the in-flight call's existing handler. Refusals are thrown as
// kit::Error so the plugin sees the named message, mirroring the
// worker channel's host_call error reply (the call continues).
template <class Interface>
class HostServiceImpl final : public Interface {
 public:
  explicit HostServiceImpl(const char* service_id)
      : service_id_(service_id) {}

  Task<std::string> Call(std::string op,
                         std::string params_json) override {
    const plugin::NativeHostServiceOp* entry =
        plugin::FindNativeHostServiceOp(op);
    if (!entry) {
      throw kit::Error(kit::ErrorCode::InvalidArgument,
                       "未知宿主服务调用：" + op);
    }
    if (service_id_ != entry->service_id) {
      // An op may only arrive through its own service contract, so
      // a grant for one service cannot reach another's ops.
      throw kit::Error(kit::ErrorCode::ServiceDenied,
                       "宿主服务调用与契约不符：" + op + " 不属于 " +
                           service_id_);
    }
    plugin::Json params = plugin::Json::Object();
    if (!params_json.empty()) {
      plugin::JsonParseResult parsed = plugin::ParseJson(params_json);
      if (!parsed.ok || !parsed.value.IsObject()) {
        throw kit::Error(kit::ErrorCode::InvalidArgument,
                         "宿主服务参数须为 JSON 对象：" + op);
      }
      params = std::move(parsed.value);
    }
    const plugin::Json* token = params.Find(contract::kCallContextField);
    std::shared_ptr<CallContext> context;
    if (token && token->IsString()) {
      Host& host = Instance();
      std::lock_guard<std::mutex> lock(host.contexts_mutex);
      const auto it = host.contexts.find(token->str);
      if (it != host.contexts.end()) context = it->second;
    }
    if (!context) {
      throw kit::Error(
          kit::ErrorCode::ServiceUnavailable,
          "宿主服务只能在宿主发起的调用期间使用：" + op);
    }
    params.Erase(contract::kCallContextField);
    if (!context->handler) {
      throw kit::Error(kit::ErrorCode::ServiceUnavailable,
                       "本次调用未提供宿主服务处理：" + op);
    }
    plugin::Json result = plugin::Json::Object();
    std::string host_error;
    if (!context->handler(op, params, &result, &host_error)) {
      throw kit::Error(kit::ErrorCode::PluginFailed,
                       host_error.empty() ? "宿主服务调用被拒绝：" + op
                                          : host_error);
    }
    co_return plugin::SerializeJson(result);
  }

 private:
  std::string service_id_;
};

kit::PluginManager* Manager(const std::string& data_dir,
                            std::string* error) {
  Host& host = Instance();
  if (host.manager) return host.manager.get();
  if (!host.error.empty() && host.data_dir == data_dir) {
    if (error) *error = host.error;
    return nullptr;
  }
  host.data_dir = data_dir;
  host.error.clear();
  try {
    const std::filesystem::path profile =
        std::filesystem::path(data_dir) / "pluginkit-profile";
    std::error_code ec;
    std::filesystem::create_directories(profile, ec);
    auto manager = std::make_unique<kit::PluginManager>(
        File(profile.string()), kit::RuntimeDesc::Android(),
        huxerui::UseApplicationTaskScope());
    manager->RegisterExtensionPoint(contract::MenuActions);
    manager->RegisterExtensionPoint(contract::Languages);
    manager->RegisterExtensionPoint(contract::Toolchains);
    manager->RegisterExtensionPoint(contract::BuildTasks);
    // Phase 3 typed points beside the bridge points; CallFamily
    // prefers a typed factory, bridge is the fallback.
    manager->RegisterExtensionPoint(contract::TypedMenuActions);
    manager->RegisterExtensionPoint(contract::TypedLanguages);
    manager->RegisterExtensionPoint(contract::TypedToolchains);
    manager->RegisterExtensionPoint(contract::TypedBuildTasks);
    // Seven host services, IDs identical to the approval's
    // granted_services (core/plugin_kit_bridge mapping).
    manager->ProvideService<contract::HostDiagnostics>(
        std::make_shared<HostServiceImpl<contract::HostDiagnostics>>(
            "tiehuxer.host.diagnostics"));
    manager->ProvideService<contract::HostProgress>(
        std::make_shared<HostServiceImpl<contract::HostProgress>>(
            "tiehuxer.host.progress"));
    manager->ProvideService<contract::HostWorkspace>(
        std::make_shared<HostServiceImpl<contract::HostWorkspace>>(
            "tiehuxer.host.workspace"));
    manager->ProvideService<contract::HostComplete>(
        std::make_shared<HostServiceImpl<contract::HostComplete>>(
            "tiehuxer.host.complete"));
    manager->ProvideService<contract::HostEditor>(
        std::make_shared<HostServiceImpl<contract::HostEditor>>(
            "tiehuxer.host.editor"));
    manager->ProvideService<contract::HostDesigner>(
        std::make_shared<HostServiceImpl<contract::HostDesigner>>(
            "tiehuxer.host.designer"));
    manager->ProvideService<contract::HostProject>(
        std::make_shared<HostServiceImpl<contract::HostProject>>(
            "tiehuxer.host.project"));
    host.manager = std::move(manager);
    return host.manager.get();
  } catch (const std::exception& e) {
    host.error = std::string("PluginKit 初始化失败：") + e.what();
    if (error) *error = host.error;
    return nullptr;
  }
}

// Named, actionable cpp_abi mismatch text (SDK v8): the package
// identity and the host identity side by side, plus the remedy.
// Legacy sdk<=7 .rmx packages never reach this text -- the host
// converts them through the bridge and re-stamps the identity.
std::string CppAbiMismatchText(const std::string& plugin_id,
                               const std::string& package_abi) {
  const std::string host_abi = HostCppAbi();
  return "插件 cpp_abi 身份与宿主不符，拒绝安装：" + plugin_id +
         "（包 " +
         (package_abi.empty() ? std::string("（空）") : package_abi) +
         "，宿主 " +
         (host_abi.empty() ? std::string("（不可用）") : host_abi) +
         "）。请用与当前宿主同版的原生 SDK v8 发布包重编 .rmx（PluginKit 原生形态）"
         "（debug 身份的包只能装 debug 宿主，正式分发用 release"
         " 身份）；旧 .rmx 原生包不用重编，宿主会自动桥转换。";
}

std::string ErrorText(const std::exception& e) {
  const std::string what = e.what();
  // PluginKit reports an identity mismatch in English at install
  // or activation time; map it to the named SDK v8 wording so a
  // mismatch that slips past Inspect (host upgraded between
  // inspect and install) still reads as an actionable refusal.
  if (what.find("different in-process SDK or C++ ABI") !=
          std::string::npos ||
      what.find("does not share the host's C++ ABI") !=
          std::string::npos) {
    return CppAbiMismatchText("（未知插件）", "（见包 plugin.json）") +
           "（PluginKit 原文：" + what + "）";
  }
  return std::string("PluginKit：") + what;
}

std::string ParamsString(const plugin::Json& params, const char* key) {
  const plugin::Json* value = params.Find(key);
  return value && value->IsString() ? value->str : std::string();
}

// Picks the factory for one call among the plugin's candidates at a
// point. plugin.json metadata carries class/tool/build_task_id
// (core/plugin_kit_bridge); the existing params already carry
// class_name/tool/task_id, so selection needs no new call-site
// data. A sole candidate is used as-is (phase-1 packages may have
// no metadata); zero or several matches are named refusals, never
// a silent first pick.
template <class Interface>
std::optional<kit::ExtensionInfo> SelectCandidate(
    kit::PluginManager& manager, kit::ExtensionPoint<Interface> point,
    const std::string& plugin_id, const plugin::Json& params,
    std::string* error, bool* any_for_plugin = nullptr) {
  std::vector<kit::ExtensionInfo> mine;
  for (kit::ExtensionInfo& candidate : manager.ListExtensions(point)) {
    if (candidate.PluginId() == plugin_id) {
      mine.push_back(std::move(candidate));
    }
  }
  if (any_for_plugin) *any_for_plugin = !mine.empty();
  if (mine.empty()) {
    *error = "插件未声明此扩展点工厂：" + plugin_id + "（" + std::string(point.id) +
             "）";
    return std::nullopt;
  }
  if (mine.size() == 1) return mine.front();
  const std::string class_name = ParamsString(params, "class_name");
  const std::string tool = ParamsString(params, "tool");
  const std::string task_id = ParamsString(params, "task_id");
  std::vector<kit::ExtensionInfo> matches;
  for (const kit::ExtensionInfo& candidate : mine) {
    plugin::Json metadata = plugin::Json::Object();
    if (candidate.metadata_json) {
      plugin::JsonParseResult parsed =
          plugin::ParseJson(*candidate.metadata_json);
      if (parsed.ok && parsed.value.IsObject()) {
        metadata = std::move(parsed.value);
      }
    }
    if (!class_name.empty() &&
        ParamsString(metadata, "class") != class_name) {
      continue;
    }
    if (!tool.empty() && ParamsString(metadata, "tool") != tool) {
      continue;
    }
    if (!task_id.empty() &&
        ParamsString(metadata, "build_task_id") != task_id) {
      continue;
    }
    matches.push_back(candidate);
  }
  if (matches.size() == 1) return matches.front();
  *error = matches.empty()
               ? "插件工厂与调用不匹配：" + plugin_id + "（" + std::string(point.id) +
                     "，class=" + class_name + "）"
               : "插件工厂不唯一：" + plugin_id + "（" + std::string(point.id) +
                     "，共 " + std::to_string(matches.size()) + " 个）";
  return std::nullopt;
}

// Registers the per-call host-service context under a fresh
// token for exactly the guard's lifetime (bridge and typed calls
// alike; the token reaches the plugin in the params object on
// the bridge shape and as request.call_id on the typed shape).
struct CallContextGuard {
  std::string token;
  CallContextGuard(const std::string& plugin_id, Family family,
                   plugin::NativeHostCallHandler handler)
      : token(NewCallToken()) {
    Host& host = Instance();
    std::lock_guard<std::mutex> lock(host.contexts_mutex);
    host.contexts[token] = std::make_shared<CallContext>(
        CallContext{plugin_id, family, std::move(handler)});
  }
  ~CallContextGuard() {
    Host& host = Instance();
    std::lock_guard<std::mutex> lock(host.contexts_mutex);
    host.contexts.erase(token);
  }
  CallContextGuard(const CallContextGuard&) = delete;
  CallContextGuard& operator=(const CallContextGuard&) = delete;
};

int ClampDeadlineMs(int deadline_ms) {
  return deadline_ms < 1
             ? 1
             : deadline_ms > 24 * 60 * 60 * 1000
                   ? 24 * 60 * 60 * 1000
                   : deadline_ms;
}

// ---- Phase 3 typed conversion (params/result JSON <-> records) ----
// Field-for-field with the bridge payloads, so downstream
// parsing/landing is shared. Settings values outside
// bool/integer/string are a named refusal, never silently
// dropped (effective settings only ever carry those three).

bool ReadTypedSettings(const plugin::Json& params,
                       std::vector<contract::SettingEntry>* settings,
                       std::string* error) {
  settings->clear();
  const plugin::Json* value = params.Find("settings");
  if (!value) return true;
  if (!value->IsObject()) {
    *error = "插件 settings 须为对象（类型化契约转换）";
    return false;
  }
  for (const auto& [key, entry_value] : value->object) {
    contract::SettingEntry entry;
    entry.key = key;
    if (entry_value.IsBool()) {
      entry.boolean = entry_value.boolean;
    } else if (entry_value.IsInt()) {
      entry.integer = entry_value.integer;
    } else if (entry_value.IsString()) {
      entry.text = entry_value.str;
    } else {
      *error = "插件 settings「" + key +
               "」类型不受类型化契约支持（仅布尔/整数/文本）";
      return false;
    }
    settings->push_back(std::move(entry));
  }
  return true;
}

std::vector<std::string> ReadStringArray(const plugin::Json& params,
                                         const char* key) {
  std::vector<std::string> values;
  const plugin::Json* value = params.Find(key);
  if (value && value->IsArray()) {
    for (const plugin::Json& item : value->array) {
      if (item.IsString()) values.push_back(item.str);
    }
  }
  return values;
}

std::int32_t ReadInt32(const plugin::Json& params, const char* key) {
  const plugin::Json* value = params.Find(key);
  if (!value || !value->IsInt()) return 0;
  if (value->integer > INT32_MAX) return INT32_MAX;
  if (value->integer < INT32_MIN) return INT32_MIN;
  return static_cast<std::int32_t>(value->integer);
}

bool ReadBool(const plugin::Json& params, const char* key) {
  const plugin::Json* value = params.Find(key);
  return value && value->IsBool() && value->boolean;
}

contract::ProjectContext ReadProjectContext(
    const plugin::Json& params) {
  contract::ProjectContext project;
  const plugin::Json* value = params.Find("project");
  if (value && value->IsObject()) {
    project.name = ParamsString(*value, "name");
    project.type = ParamsString(*value, "type");
    project.path = ParamsString(*value, "path");
    project.package_name = ParamsString(*value, "package_name");
  }
  return project;
}

plugin::Json EffectsToJson(
    const std::vector<contract::Effect>& effects) {
  plugin::Json array = plugin::Json::Array();
  for (const contract::Effect& effect : effects) {
    plugin::Json item = plugin::Json::Object();
    item.Set("type", plugin::Json::String(effect.type));
    item.Set("text", plugin::Json::String(effect.text));
    item.Set("path", plugin::Json::String(effect.path));
    item.Set("content", plugin::Json::String(effect.content));
    array.array.push_back(std::move(item));
  }
  return array;
}

plugin::Json DiagnosticsToJson(
    const std::vector<contract::Diagnostic>& diagnostics) {
  plugin::Json array = plugin::Json::Array();
  for (const contract::Diagnostic& diag : diagnostics) {
    plugin::Json item = plugin::Json::Object();
    item.Set("file", plugin::Json::String(diag.file));
    item.Set("line", plugin::Json::Int(diag.line));
    item.Set("column", plugin::Json::Int(diag.column));
    item.Set("severity", plugin::Json::String(diag.severity));
    item.Set("message", plugin::Json::String(diag.message));
    array.array.push_back(std::move(item));
  }
  return array;
}

std::optional<contract::MenuActionRequest> MakeMenuActionRequest(
    const std::string& token, const std::string& op,
    const plugin::Json& params, std::string* error) {
  contract::MenuActionRequest request;
  request.call_id = token;
  // qualified_id is the declared action identity; the phase-1
  // acceptance call passes only an op name (e.g. "ping").
  request.qualified_id = ParamsString(params, "qualified_id");
  if (request.qualified_id.empty()) request.qualified_id = op;
  request.class_name = ParamsString(params, "class_name");
  request.project_type = ParamsString(params, "project_type");
  request.file_extension = ParamsString(params, "file_extension");
  request.selected_text = ParamsString(params, "selected_text");
  request.target_rel_path = ParamsString(params, "target_rel_path");
  request.target_kind = ParamsString(params, "target_kind");
  if (!ReadTypedSettings(params, &request.settings, error)) {
    return std::nullopt;
  }
  return request;
}

plugin::Json MenuActionResultToJson(
    const contract::MenuActionResult& result) {
  plugin::Json object = plugin::Json::Object();
  object.Set("message", plugin::Json::String(result.message));
  object.Set("effects", EffectsToJson(result.effects));
  return object;
}

std::optional<contract::CompletionRequest> MakeCompletionRequest(
    const std::string& token, const std::string& op,
    const plugin::Json& params, std::string* error) {
  if (op != "completion") {
    *error = "类型化语言契约无此操作：" + op +
             "（completion/diagnostics）";
    return std::nullopt;
  }
  contract::CompletionRequest request;
  request.call_id = token;
  request.class_name = ParamsString(params, "class_name");
  request.language_id = ParamsString(params, "language_id");
  request.prefix = ParamsString(params, "prefix");
  request.file_path = ParamsString(params, "file_path");
  request.line = ReadInt32(params, "line");
  request.column = ReadInt32(params, "column");
  if (!ReadTypedSettings(params, &request.settings, error)) {
    return std::nullopt;
  }
  return request;
}

plugin::Json CompletionResultToJson(
    const contract::CompletionResult& result) {
  plugin::Json items = plugin::Json::Array();
  for (const contract::CompletionItem& item : result.items) {
    plugin::Json entry = plugin::Json::Object();
    entry.Set("label", plugin::Json::String(item.label));
    entry.Set("detail", plugin::Json::String(item.detail));
    entry.Set("insert_text", plugin::Json::String(item.insert_text));
    entry.Set("kind", plugin::Json::String(item.kind));
    items.array.push_back(std::move(entry));
  }
  plugin::Json object = plugin::Json::Object();
  object.Set("items", std::move(items));
  return object;
}

std::optional<contract::DiagnosticsRequest> MakeDiagnosticsRequest(
    const std::string& token, const std::string& op,
    const plugin::Json& params, std::string* error) {
  if (op != "diagnostics") {
    *error = "类型化语言契约无此操作：" + op +
             "（completion/diagnostics）";
    return std::nullopt;
  }
  contract::DiagnosticsRequest request;
  request.call_id = token;
  request.class_name = ParamsString(params, "class_name");
  request.language_id = ParamsString(params, "language_id");
  request.file_path = ParamsString(params, "file_path");
  request.line = ReadInt32(params, "line");
  request.column = ReadInt32(params, "column");
  if (!ReadTypedSettings(params, &request.settings, error)) {
    return std::nullopt;
  }
  return request;
}

plugin::Json DiagnosticsResultToJson(
    const contract::DiagnosticsResult& result) {
  plugin::Json object = plugin::Json::Object();
  object.Set("diagnostics", DiagnosticsToJson(result.diagnostics));
  return object;
}

std::optional<contract::ToolchainRequest> MakeToolchainRequest(
    const std::string& token, const std::string& op,
    const plugin::Json& params, std::string* error) {
  if (op != "toolchain_build") {
    *error = "类型化工具链契约无此操作：" + op + "（toolchain_build）";
    return std::nullopt;
  }
  contract::ToolchainRequest request;
  request.call_id = token;
  request.tool = ParamsString(params, "tool");
  request.class_name = ParamsString(params, "class_name");
  request.build_target = ParamsString(params, "build_target");
  request.action = ParamsString(params, "action");
  request.kind = ParamsString(params, "kind");
  request.release = ReadBool(params, "release");
  request.config_id = ParamsString(params, "config_id");
  request.config_title = ParamsString(params, "config_title");
  request.project = ReadProjectContext(params);
  request.output_dir = ParamsString(params, "output_dir");
  request.output_rel_path = ParamsString(params, "output_rel_path");
  request.entry_file = ParamsString(params, "entry_file");
  request.sources = ReadStringArray(params, "sources");
  if (!ReadTypedSettings(params, &request.settings, error)) {
    return std::nullopt;
  }
  return request;
}

std::optional<contract::BuildTaskRequest> MakeBuildTaskRequest(
    const std::string& token, const std::string& op,
    const plugin::Json& params, std::string* error) {
  if (op != "build_task") {
    *error = "类型化构建任务契约无此操作：" + op + "（build_task）";
    return std::nullopt;
  }
  contract::BuildTaskRequest request;
  request.call_id = token;
  request.task_id = ParamsString(params, "task_id");
  request.class_name = ParamsString(params, "class_name");
  request.title = ParamsString(params, "title");
  request.anchor = ParamsString(params, "anchor");
  request.config_id = ParamsString(params, "config_id");
  request.config_title = ParamsString(params, "config_title");
  request.release = ReadBool(params, "release");
  request.project = ReadProjectContext(params);
  request.inputs = ReadStringArray(params, "inputs");
  request.outputs = ReadStringArray(params, "outputs");
  if (!ReadTypedSettings(params, &request.settings, error)) {
    return std::nullopt;
  }
  return request;
}

plugin::Json BuildResultToJson(const contract::BuildResult& result) {
  plugin::Json object = plugin::Json::Object();
  object.Set("ok", plugin::Json::Bool(result.ok));
  object.Set("message", plugin::Json::String(result.message));
  object.Set("output_path", plugin::Json::String(result.output_path));
  object.Set("artifact_path",
             plugin::Json::String(result.artifact_path));
  object.Set("runnable_path",
             plugin::Json::String(result.runnable_path));
  object.Set("package_name",
             plugin::Json::String(result.package_name));
  object.Set("diagnostics", DiagnosticsToJson(result.diagnostics));
  plugin::Json log = plugin::Json::Array();
  for (const std::string& line : result.log) {
    log.array.push_back(plugin::Json::String(line));
  }
  object.Set("log", std::move(log));
  object.Set("effects", EffectsToJson(result.effects));
  return object;
}

struct TypedOutcome {
  // False only when the plugin declares no typed factory at this
  // point: the caller falls back to the bridge factory. Every
  // other outcome (success or named refusal) is final.
  bool attempted = false;
  plugin::NativeCallResult result;
};

template <class Interface, class MakeRequest, class Invoke,
          class ToJson>
Task<TypedOutcome> CallTypedFamily(
    kit::PluginManager& manager, kit::ExtensionPoint<Interface> point,
    Family family, std::string plugin_id, std::string op,
    plugin::Json params, int deadline_ms,
    plugin::NativeHostCallHandler handler, MakeRequest make_request,
    Invoke invoke, ToJson to_json) {
  TypedOutcome outcome;
  std::string select_error;
  bool any_for_plugin = false;
  std::optional<kit::ExtensionInfo> candidate;
  try {
    candidate = SelectCandidate(manager, point, plugin_id, params,
                                &select_error, &any_for_plugin);
  } catch (const std::exception& e) {
    outcome.attempted = true;
    outcome.result.error = ErrorText(e);
    co_return outcome;
  }
  if (!any_for_plugin) co_return outcome;  // bridge fallback
  outcome.attempted = true;
  if (!candidate) {
    outcome.result.error = select_error;
    co_return outcome;
  }
  if (!params.IsObject()) {
    outcome.result.error = "原生调用参数须为 JSON 对象";
    co_return outcome;
  }
  CallContextGuard guard(plugin_id, family, std::move(handler));
  // Same 128 KiB params cap as the bridge shape, token included.
  plugin::Json sized = params;
  sized.Set(contract::kCallContextField,
            plugin::Json::String(guard.token));
  if (plugin::SerializeJson(sized).size() > 128 * 1024) {
    outcome.result.error = "原生调用参数超过 128 KiB 上限";
    co_return outcome;
  }
  std::string request_error;
  auto request = make_request(guard.token, op, params, &request_error);
  if (!request) {
    outcome.result.error = request_error;
    co_return outcome;
  }
  try {
    auto handle = manager.CreateExtension(
        point, *candidate,
        std::chrono::milliseconds(ClampDeadlineMs(deadline_ms)));
    const auto reply = co_await invoke(handle, std::move(*request));
    outcome.result.ok = true;
    outcome.result.result = to_json(reply);
    co_return outcome;
  } catch (const std::exception& e) {
    outcome.result.error = ErrorText(e);
    co_return outcome;
  }
}

template <class Interface>
Task<plugin::NativeCallResult> CallFamilyImpl(
    kit::PluginManager& manager, kit::ExtensionPoint<Interface> point,
    Family family, std::string plugin_id, std::string op,
    plugin::Json params, int deadline_ms,
    plugin::NativeHostCallHandler handler) {
  plugin::NativeCallResult outcome;
  if (!params.IsObject()) {
    outcome.error = "原生调用参数须为 JSON 对象";
    co_return outcome;
  }
  std::string select_error;
  std::optional<kit::ExtensionInfo> candidate;
  try {
    candidate =
        SelectCandidate(manager, point, plugin_id, params, &select_error);
  } catch (const std::exception& e) {
    outcome.error = ErrorText(e);
    co_return outcome;
  }
  if (!candidate) {
    outcome.error = select_error;
    co_return outcome;
  }
  CallContextGuard guard(plugin_id, family, std::move(handler));
  params.Set(contract::kCallContextField,
             plugin::Json::String(guard.token));
  const std::string params_json = plugin::SerializeJson(params);
  if (params_json.size() > 128 * 1024) {
    outcome.error = "原生调用参数超过 128 KiB 上限";
    co_return outcome;
  }
  const int clamped_ms = ClampDeadlineMs(deadline_ms);
  try {
    auto handle = manager.CreateExtension(
        point, *candidate, std::chrono::milliseconds(clamped_ms));
    const std::string reply = co_await handle->Call(op, params_json);
    if (reply.empty()) {
      outcome.ok = true;
      outcome.result = plugin::Json::Object();
      co_return outcome;
    }
    plugin::JsonParseResult parsed = plugin::ParseJson(reply);
    if (!parsed.ok || !parsed.value.IsObject()) {
      outcome.error = "插件结果不是 JSON 对象：" + plugin_id;
      co_return outcome;
    }
    outcome.ok = true;
    outcome.result = std::move(parsed.value);
    co_return outcome;
  } catch (const std::exception& e) {
    outcome.error = ErrorText(e);
    co_return outcome;
  }
}

// ---- Stage-4 declaration/settings/grants re-source helpers ----

std::string DeclarationDir(const std::string& data_dir) {
  return (std::filesystem::path(data_dir) / "pluginkit-declarations")
      .string();
}

std::string ExtractedPackageDir(const std::string& data_dir,
                                const std::string& plugin_id) {
  return (std::filesystem::path(DeclarationDir(data_dir)) /
          (plugin_id + ".package"))
      .string();
}

std::string ReadBytes(const std::string& path) {
  std::ifstream in(path, std::ios::binary);
  if (!in) return {};
  return std::string(std::istreambuf_iterator<char>(in),
                     std::istreambuf_iterator<char>());
}

bool WriteBytes(const std::string& path, const std::string& bytes) {
  std::error_code ec;
  std::filesystem::create_directories(
      std::filesystem::path(path).parent_path(), ec);
  std::ofstream out(path, std::ios::binary | std::ios::trunc);
  out << bytes;
  return static_cast<bool>(out);
}

// Extracts resources/tiehuxer.json + the resources/ tree from a
// package source (directory package or PluginKit bundle .rmx) into the
// declaration cache. The kit API does not expose installed
// package files, so the declaration/resources the host renders
// are cached here at inspect/install time and bound to the kit
// digest in the snapshot record; a later digest change makes
// the cache stale and it is refused (core merge). Caps mirror
// package inspect; traversal/symlink entries refuse by name.
std::string ExtractDeclaration(const std::string& data_dir,
                               const std::string& source_path,
                               const std::string& plugin_id,
                               std::string* declaration_text,
                               std::string* package_dir) {
  namespace fs = std::filesystem;
  *declaration_text = "";
  *package_dir = "";
  const std::string dest_root = ExtractedPackageDir(data_dir, plugin_id);
  std::error_code ec;
  fs::remove_all(dest_root, ec);
  std::size_t files = 0;
  std::uint64_t total = 0;
  auto accept = [&](const std::string& rel,
                    const std::string& bytes) -> std::string {
    if (++files > plugin::kMaxPackageFiles ||
        (total += bytes.size()) > plugin::kMaxPackageBytes) {
      return "插件 resources 超过包上限（512 文件 / 64 MiB）：" +
             plugin_id;
    }
    if (rel == "resources/tiehuxer.json") {
      *declaration_text = bytes;
    }
    if (!WriteBytes((fs::path(dest_root) / rel).string(), bytes)) {
      return "插件 resources 缓存写入失败：" + rel;
    }
    return "";
  };
  if (fs::is_directory(source_path, ec)) {
    const fs::path resources = fs::path(source_path) / "resources";
    if (!fs::is_directory(resources, ec)) return "";
    for (const auto& entry :
         fs::recursive_directory_iterator(resources, ec)) {
      if (entry.is_symlink(ec)) {
        return "插件 resources 含符号链接，拒绝缓存：" +
               entry.path().string();
      }
      if (!entry.is_regular_file(ec)) continue;
      const std::string rel =
          "resources/" +
          fs::relative(entry.path(), resources, ec).generic_string();
      const std::string error = accept(rel, ReadBytes(entry.path().string()));
      if (!error.empty()) return error;
    }
  } else {
    std::vector<core::ZipEntryInfo> entries;
    std::string zip_error;
    if (!core::ListZipEntries(source_path, &entries, &zip_error)) {
      return "插件包读取失败：" + zip_error;
    }
    for (const core::ZipEntryInfo& entry : entries) {
      if (entry.is_dir) continue;
      std::string rel;
      if (entry.name.rfind("resources/", 0) == 0) {
        rel = entry.name;
      } else if (entry.name.rfind("targets/", 0) == 0) {
        const std::size_t slash = entry.name.find('/', 8);
        if (slash == std::string::npos) continue;
        const std::string rest = entry.name.substr(slash + 1);
        if (rest.rfind("resources/", 0) != 0) continue;
        rel = rest;
      } else {
        continue;
      }
      std::string bytes;
      if (!core::ReadZipEntry(source_path, entry.name, &bytes,
                              &zip_error)) {
        return "插件包读取失败：" + zip_error;
      }
      const std::string error = accept(rel, bytes);
      if (!error.empty()) return error;
    }
  }
  if (files > 0) *package_dir = dest_root;
  return "";
}

// Records the declaration snapshot for an installed/upgraded
// package. pending=true for a staged restart upgrade (digest not
// live yet); the merge picks whichever snapshot matches the
// catalog digest.
// Bumped on every host-side kit mutation so the app registry
// stamp notices catalog/settings changes without reading the
// catalog on the render path.
void TouchKitStamp(const std::string& data_dir) {
  const std::string dir = DeclarationDir(data_dir);
  std::error_code ec;
  std::filesystem::create_directories(dir, ec);
  const std::string path = dir + "/.stamp";
  long long counter = 0;
  {
    std::ifstream in(path);
    in >> counter;
  }
  std::ofstream out(path, std::ios::trunc);
  out << (counter + 1);
}

std::string RecordSnapshot(const std::string& data_dir,
                           const std::string& plugin_id,
                           const std::string& kit_digest,
                           const std::string& version,
                           const std::string& declaration_text,
                           const std::vector<std::string>& grants,
                           const std::string& package_dir,
                           bool pending) {
  plugin::KitDeclarationSnapshot snapshot;
  snapshot.plugin_id = plugin_id;
  snapshot.kit_digest = kit_digest;
  snapshot.version = version;
  snapshot.declaration_text = declaration_text;
  snapshot.grants_known = true;
  snapshot.granted_services = grants;
  snapshot.package_dir = package_dir;
  const std::string error = plugin::SaveKitDeclarationSnapshot(
      DeclarationDir(data_dir), snapshot, pending);
  TouchKitStamp(data_dir);
  return error.empty()
             ? ""
             : "PluginKit 包已安装但声明快照记录失败（业务声明/"
               "授权将不生效，须重装）：" +
                   error;
}

plugin::Json SettingValueToJson(const kit::SettingValue& value) {
  if (const bool* v = std::get_if<bool>(&value)) {
    return plugin::Json::Bool(*v);
  }
  if (const std::int64_t* v = std::get_if<std::int64_t>(&value)) {
    return plugin::Json::Int(*v);
  }
  return plugin::Json::String(std::get<std::string>(value));
}

plugin::Json SettingValuesToJson(const kit::SettingValues& values) {
  plugin::Json out = plugin::Json::Object();
  for (const auto& [key, value] : values) {
    out.Set(key, SettingValueToJson(value));
  }
  return out;
}

std::string SettingText(const kit::SettingText& text) {
  if (const std::string* v = std::get_if<std::string>(&text)) {
    return *v;
  }
  return std::string(
      std::get<huxerui::StringResource>(text).Key());
}

std::vector<plugin::SettingDecl> KitSchemaToDecls(
    const std::vector<kit::SettingDefinition>& schema) {
  std::vector<plugin::SettingDecl> decls;
  for (const kit::SettingDefinition& def : schema) {
    plugin::SettingDecl decl;
    decl.key = def.key;
    decl.type = def.type == kit::SettingType::Boolean   ? "boolean"
                : def.type == kit::SettingType::Integer ? "integer"
                : def.type == kit::SettingType::Enumeration
                    ? "enum"
                    : "string";
    decl.title = SettingText(def.title);
    decl.default_value = SettingValueToJson(def.default_value);
    if (def.minimum) {
      decl.has_min = true;
      decl.min_value = *def.minimum;
    }
    if (def.maximum) {
      decl.has_max = true;
      decl.max_value = *def.maximum;
    }
    for (const kit::SettingOption& option : def.options) {
      decl.options.push_back(option.value);
    }
    decls.push_back(std::move(decl));
  }
  return decls;
}

}  // namespace

std::vector<KitPluginRow> Catalog(const std::string& data_dir,
                                  std::string* error) {
  std::vector<KitPluginRow> rows;
  kit::PluginManager* manager = Manager(data_dir, error);
  if (!manager) return rows;
  try {
    for (const kit::PluginInfo& info : manager->ListPlugins()) {
      rows.push_back(KitPluginRow{info.package.id, info.package.version,
                                  info.package.digest, info.enabled,
                                  info.package.cpp_abi});
    }
  } catch (const std::exception& e) {
    if (error) *error = ErrorText(e);
  }
  return rows;
}

std::vector<plugin::KitCatalogEntry> CatalogEntries(
    const std::string& data_dir, std::string* error) {
  std::vector<plugin::KitCatalogEntry> entries;
  kit::PluginManager* manager = Manager(data_dir, error);
  if (!manager) return entries;
  std::vector<std::string> snapshot_problems;
  const std::vector<plugin::KitDeclarationSnapshot> snapshots =
      plugin::LoadKitDeclarationSnapshots(DeclarationDir(data_dir),
                                          &snapshot_problems);
  try {
    for (const kit::PluginInfo& info : manager->ListPlugins()) {
      plugin::KitCatalogEntry entry;
      entry.id = info.package.id;
      entry.version = info.package.version;
      entry.digest = info.package.digest;
      entry.enabled = info.enabled;
      entry.cpp_abi = info.package.cpp_abi;
      entry.settings_schema =
          KitSchemaToDecls(info.package.settings_schema);
      try {
        const kit::SettingsSnapshot settings =
            manager->GetSettings(entry.id);
        entry.has_settings = true;
        entry.settings_effective =
            SettingValuesToJson(settings.effective);
        entry.settings_overrides =
            SettingValuesToJson(settings.overrides);
        entry.settings_revision = settings.revision;
        entry.settings_active_revision =
            settings.active_revision.value_or("");
        if (entry.settings_schema.empty()) {
          entry.settings_schema = KitSchemaToDecls(settings.schema);
        }
      } catch (const std::exception&) {
        entry.has_settings = false;  // named via settings view
      }
      // Snapshot whose digest matches the live package wins; a
      // mismatched one is carried through so the merge names it
      // stale instead of silently dropping the declaration.
      const plugin::KitDeclarationSnapshot* chosen = nullptr;
      for (const auto& snapshot : snapshots) {
        if (snapshot.plugin_id != entry.id) continue;
        if (snapshot.kit_digest == entry.digest) {
          chosen = &snapshot;
          break;
        }
        if (chosen == nullptr) chosen = &snapshot;
      }
      if (chosen != nullptr) {
        entry.declaration_text = chosen->declaration_text;
        entry.snapshot_digest = chosen->kit_digest;
        entry.grants_known = chosen->grants_known;
        entry.granted_services = chosen->granted_services;
        entry.package_dir = chosen->package_dir;
      }
      entries.push_back(std::move(entry));
    }
  } catch (const std::exception& e) {
    if (error) *error = ErrorText(e);
  }
  return entries;
}

std::vector<plugin::InstalledPlugin> EffectiveInstalled(
    const std::string& data_dir, const std::string& storage_root,
    std::vector<std::string>* problems) {
  plugin::PluginManager registry(storage_root);
  const std::vector<plugin::InstalledPlugin> installed =
      registry.ListInstalled();
  if (data_dir.empty()) return installed;
  std::string catalog_error;
  const std::vector<plugin::KitCatalogEntry> entries =
      CatalogEntries(data_dir, &catalog_error);
  if (!catalog_error.empty()) {
    if (problems) problems->push_back(catalog_error);
    return installed;
  }
  return plugin::MergeKitDeclarations(installed, entries, problems);
}

bool FindEffectiveInstalled(const std::string& data_dir,
                            const std::string& storage_root,
                            const std::string& plugin_id,
                            plugin::InstalledPlugin* out) {
  for (const auto& installed :
       EffectiveInstalled(data_dir, storage_root, nullptr)) {
    if (installed.manifest.id == plugin_id) {
      *out = installed;
      return true;
    }
  }
  return false;
}

plugin::PluginSettingsView GetKitSettings(
    const std::string& data_dir, const std::string& plugin_id,
    const plugin::PluginManifest& manifest, std::string* error) {
  std::string catalog_error;
  for (const plugin::KitCatalogEntry& entry :
       CatalogEntries(data_dir, &catalog_error)) {
    if (entry.id == plugin_id) {
      return plugin::KitSettingsView(entry, manifest, error);
    }
  }
  plugin::PluginSettingsView view;
  view.error = catalog_error.empty()
                   ? "PluginKit 目录无此插件：" + plugin_id
                   : catalog_error;
  if (error) *error = view.error;
  return view;
}

Task<std::string> SetKitSetting(const std::string& data_dir,
                                std::string plugin_id,
                                const plugin::PluginManifest& manifest,
                                std::string key,
                                plugin::Json value) {
  // Declaration-schema validation first (same named errors as
  // the registry path): PluginKit storage has no string length
  // cap, and KitSettingsView drops overlong values on read-back,
  // so an unvalidated write reported saved then silently
  // reverted (2026-12-26 audit). When the declaration carries no
  // settings schema (catalog-only plugin), PluginKit's own
  // schema validation in SetSettingsAsync remains the gate.
  if (!manifest.settings.empty()) {
    const std::string invalid =
        plugin::ValidateKitSettingValue(manifest, key, value);
    if (!invalid.empty()) co_return invalid;
  }
  std::string error;
  kit::PluginManager* manager = Manager(data_dir, &error);
  if (!manager) co_return error;
  try {
    const kit::SettingsSnapshot snapshot =
        manager->GetSettings(plugin_id);
    kit::SettingValues overrides = snapshot.overrides;
    if (value.IsBool()) {
      overrides[key] = value.boolean;
    } else if (value.IsInt()) {
      overrides[key] = value.integer;
    } else if (value.IsString()) {
      overrides[key] = value.str;
    } else {
      co_return std::string("设置值类型不支持（须布尔/整数/文本）：") +
          key;
    }
    co_await manager->SetSettingsAsync(plugin_id, snapshot.revision,
                                       overrides);
    TouchKitStamp(data_dir);
    co_return std::string();
  } catch (const std::exception& e) {
    co_return ErrorText(e);
  }
}

PendingDeclaration GetPendingDeclaration() {
  PendingDeclaration pending;
  Host& host = Instance();
  pending.plugin_id = host.pending_id;
  if (host.pending_declaration_text.empty()) return pending;
  plugin::KitDeclaration declaration;
  if (!plugin::ParseKitDeclaration(host.pending_declaration_text,
                                   &declaration)
           .empty()) {
    return pending;
  }
  pending.has_declaration = true;
  pending.display_name = declaration.manifest.DisplayName();
  pending.requested_services = declaration.manifest.services;
  return pending;
}

Task<std::string> Inspect(const std::string& data_dir,
                          std::string source_path, std::string* summary) {
  std::string error;
  kit::PluginManager* manager = Manager(data_dir, &error);
  if (!manager) co_return error;
  try {
    kit::PackageInspection inspection =
        co_await manager->InspectPackage(File(source_path));
    // cpp_abi is only validated by PluginKit at install time;
    // refuse here so the author/user sees the named mismatch
    // instead of an approval card for a package that cannot
    // install. An unavailable host identity also fails closed.
    if (inspection.package.cpp_abi != HostCppAbi()) {
      co_return CppAbiMismatchText(inspection.package.id,
                                   inspection.package.cpp_abi);
    }
    if (!inspection.approval) {
      co_return std::string("PluginKit：包未通过校验，无可批准快照");
    }
    // Stage-4: extract the business declaration + resources now,
    // while the approved source is in hand. An invalid declaration
    // refuses by name here instead of installing a package whose
    // menus/types/settings silently never appear.
    std::string declaration_text;
    std::string package_dir;
    const std::string extract_error = ExtractDeclaration(
        data_dir, source_path, inspection.package.id,
        &declaration_text, &package_dir);
    if (!extract_error.empty()) co_return extract_error;
    if (!declaration_text.empty()) {
      plugin::KitDeclaration declaration;
      const std::string parse_error = plugin::ParseKitDeclaration(
          declaration_text, &declaration);
      if (!parse_error.empty()) co_return parse_error;
      if (declaration.manifest.id != inspection.package.id) {
        co_return std::string(
                      "tiehuxer.json 声明 id 与 plugin.json 不符：") +
            declaration.manifest.id + " / " + inspection.package.id;
      }
    }
    Host& host = Instance();
    host.pending_source = source_path;
    host.pending_approval = inspection.approval;
    host.pending_id = inspection.package.id;
    host.pending_version = inspection.package.version;
    host.pending_digest = inspection.package.digest;
    host.pending_declaration_text = std::move(declaration_text);
    host.pending_package_dir = std::move(package_dir);
    if (summary) {
      *summary = inspection.package.id + " · " +
                 inspection.package.version + " · 摘要 " +
                 inspection.package.digest.substr(0, 12);
    }
    co_return std::string();
  } catch (const std::exception& e) {
    co_return ErrorText(e);
  }
}

Task<std::string> InstallInspected(
    const std::string& data_dir,
    std::vector<std::string> granted_services) {
  std::string error;
  kit::PluginManager* manager = Manager(data_dir, &error);
  if (!manager) co_return error;
  Host& host = Instance();
  if (!host.pending_source || !host.pending_approval) {
    co_return std::string("PluginKit：没有待批准的包");
  }
  kit::InstallOptions options;
  const std::string map_error = plugin::MapGrantedServicesToKit(
      granted_services, &options.services);
  if (!map_error.empty()) co_return map_error;
  try {
    // Same-id routing (core/plugin_kit_bridge.h
    // DecideKitInstallRoute, host-tested): different version
    // upgrades in place (UpgradePackage commits package, grants,
    // data and compatible settings together and preserves enable
    // state). Same version + different digest (rebuilt package /
    // debug-run) replaces in place -- UpgradePackage requires a
    // different version and InstallPackage refuses
    // AlreadyInstalled, which used to surface as an unlabelled
    // failure and the overwrite silently did not take
    // (2026-12-28 anchor1228). Same version + same digest is an
    // identical reinstall, refused by name. The mapped
    // granted_services are the approval's complete grant list
    // for the replacement in every route.
    auto clear_pending = [&host] {
      host.pending_source.reset();
      host.pending_approval.reset();
      host.pending_id.clear();
      host.pending_version.clear();
      host.pending_digest.clear();
      host.pending_declaration_text.clear();
      host.pending_package_dir.clear();
    };
    std::optional<kit::PluginInfo> installed;
    for (const kit::PluginInfo& info : manager->ListPlugins()) {
      if (info.package.id == host.pending_id) installed = info;
    }
    const plugin::KitInstallRoute route =
        plugin::DecideKitInstallRoute(
            installed.has_value(),
            installed ? installed->package.version : "",
            installed ? installed->package.digest : "",
            host.pending_version, host.pending_digest);
    if (route == plugin::KitInstallRoute::RefuseIdentical) {
      const std::string id = host.pending_id;
      const std::string version = host.pending_version;
      clear_pending();
      co_return std::string(
                    "同 id 插件已安装且版本与摘要相同，无需覆盖重装：") +
                id + " · " + version +
                "（改源码或设置默认值后摘要变化即可覆盖重装）";
    }
    if (route == plugin::KitInstallRoute::Upgrade) {
      kit::UpgradeApproval upgrade;
      upgrade.expected_digest = installed->package.digest;
      upgrade.replacement = *host.pending_approval;
      upgrade.services = options.services;
      const kit::UpgradeStatus status = co_await manager->UpgradePackage(
          File(*host.pending_source), upgrade);
      // Stage-4: record declaration/grants bound to the new kit
      // digest; a restart-staged upgrade records into the pending
      // slot so the live declaration stays the old package's
      // until the catalog digest actually moves.
      const std::string record_error = RecordSnapshot(
          data_dir, host.pending_id, host.pending_digest,
          host.pending_version, host.pending_declaration_text,
          granted_services, host.pending_package_dir,
          status == kit::UpgradeStatus::RestartRequired);
      const std::string upgraded_id = installed->package.id;
      clear_pending();
      if (!record_error.empty()) co_return record_error;
      if (status == kit::UpgradeStatus::RestartRequired) {
        // In-process packages only; worker packages apply now.
        // Named, not silent: the old snapshot still runs.
        co_return std::string(
            "PluginKit 升级已暂存，重启宿主后生效：") +
            upgraded_id;
      }
      co_return std::string();
    }
    if (route == plugin::KitInstallRoute::ReplaceSameVersion) {
      // Replace in place (InstallConvertedPackage precedent):
      // uninstall Keep-data first so data/settings survive, then
      // install the approved snapshot and restore the previous
      // enable state (install enables by default). The source
      // was inspected and approved before this point; if the
      // install still fails, name that the old package is gone
      // and the import can be retried -- never a silent loss.
      const bool was_enabled = installed->enabled;
      const std::string replaced_id = installed->package.id;
      co_await manager->UninstallPackage(
          installed->package.id, installed->package.digest,
          kit::PluginDataPolicy::Keep);
      try {
        co_await manager->InstallPackage(File(*host.pending_source),
                                         *host.pending_approval,
                                         options);
      } catch (const std::exception& e) {
        clear_pending();
        co_return std::string(
                      "同 id 覆盖重装失败，旧包已卸载（数据保留），"
                      "可重新导入：") +
                  replaced_id + "（" + ErrorText(e) + "）";
      }
      co_await manager->SetEnabled(replaced_id, was_enabled);
      TouchKitStamp(data_dir);
      const std::string record_error = RecordSnapshot(
          data_dir, host.pending_id, host.pending_digest,
          host.pending_version, host.pending_declaration_text,
          granted_services, host.pending_package_dir,
          /*pending=*/false);
      clear_pending();
      co_return record_error;
    }
    co_await manager->InstallPackage(File(*host.pending_source),
                                     *host.pending_approval, options);
    const std::string record_error = RecordSnapshot(
        data_dir, host.pending_id, host.pending_digest,
        host.pending_version, host.pending_declaration_text,
        granted_services, host.pending_package_dir,
        /*pending=*/false);
    clear_pending();
    co_return record_error;
  } catch (const std::exception& e) {
    co_return ErrorText(e);
  }
}

Task<std::string> InstallInspected(const std::string& data_dir) {
  co_return co_await InstallInspected(data_dir, {});
}

Task<std::string> SetEnabled(const std::string& data_dir,
                             std::string plugin_id, bool enabled) {
  std::string error;
  kit::PluginManager* manager = Manager(data_dir, &error);
  if (!manager) co_return error;
  try {
    co_await manager->SetEnabled(plugin_id, enabled);
    TouchKitStamp(data_dir);
    co_return std::string();
  } catch (const std::exception& e) {
    co_return ErrorText(e);
  }
}

Task<std::string> Uninstall(const std::string& data_dir,
                            std::string plugin_id, std::string digest,
                            bool delete_data) {
  std::string error;
  kit::PluginManager* manager = Manager(data_dir, &error);
  if (!manager) co_return error;
  try {
    co_await manager->UninstallPackage(
        plugin_id, digest,
        delete_data ? kit::PluginDataPolicy::Delete
                    : kit::PluginDataPolicy::Keep);
    // Declaration/grants snapshot and extracted resources belong
    // to the removed package snapshot; a reinstall re-extracts
    // and re-approves. Kit data/settings follow delete_data.
    plugin::RemoveKitDeclarationSnapshots(DeclarationDir(data_dir),
                                          plugin_id);
    std::error_code ec;
    std::filesystem::remove_all(
        ExtractedPackageDir(data_dir, plugin_id), ec);
    TouchKitStamp(data_dir);
    co_return std::string();
  } catch (const std::exception& e) {
    co_return ErrorText(e);
  }
}


std::string HostCppAbi() {
  // detail::CppAbi is HPK_SDK_ABI + STL suffix; CMake defines
  // HPK_SDK_ABI for this TU on Android (mirroring _hpk_set_abi).
  // Without it the string is just the STL suffix -- report ""
  // so conversion fails closed instead of stamping nonsense.
  const std::string abi = kit::detail::CppAbi;
  if (abi.empty() || abi.front() == ':') return {};
  return abi;
}

std::string BridgePluginSoPath() {
#if defined(_WIN32)
  return {};
#else
  Dl_info info{};
  if (!dladdr(reinterpret_cast<const void*>(&BridgePluginSoPath),
              &info) ||
      !info.dli_fname) {
    return {};
  }
  const std::filesystem::path host_lib(info.dli_fname);
  if (!host_lib.has_parent_path()) return {};
  return (host_lib.parent_path() /
          "libtiehuxer_pluginkit_bridge.so")
      .string();
#endif
}

std::string ConvertedLegacyDir(const std::string& data_dir,
                               const std::string& plugin_id) {
  return (std::filesystem::path(data_dir) / "pluginkit-legacy" /
          (plugin_id + ".converted"))
      .string();
}

namespace {

std::string ReadFileBytes(const std::string& path) {
  std::ifstream in(path, std::ios::binary);
  if (!in) return {};
  return std::string(std::istreambuf_iterator<char>(in),
                     std::istreambuf_iterator<char>());
}

std::string JoinErrors(const std::vector<std::string>& errors) {
  std::string out;
  for (const std::string& error : errors) {
    if (!out.empty()) out += "；";
    out += error;
  }
  return out;
}

// Converts into the staging dir (replacing any previous staging
// copy; the registry entry/package are never touched here).
plugin::LegacyConversionResult ConvertToStaging(
    const std::string& data_dir, const std::string& source_path,
    const std::string& expected_id,
    const std::string& expected_digest) {
  plugin::LegacyConversionResult result;
  const std::string bridge = BridgePluginSoPath();
  if (bridge.empty()) {
    result.errors.push_back(
        "旧原生插件桥 libtiehuxer_pluginkit_bridge.so 定位失败");
    return result;
  }
  const std::string cpp_abi = HostCppAbi();
  if (cpp_abi.empty()) {
    result.errors.push_back(
        "宿主 cpp_abi 身份不可用，旧包转换拒绝（fail-closed）");
    return result;
  }
  // The staging dir is keyed by plugin id, which every caller
  // knows from the approval/registry record it binds to.
  if (expected_id.empty()) {
    result.errors.push_back("旧包转换缺插件 id 绑定，拒绝");
    return result;
  }
  const std::string& plugin_id = expected_id;
  const std::string output = ConvertedLegacyDir(data_dir, plugin_id);
  std::error_code ec;
  std::filesystem::create_directories(
      std::filesystem::path(output).parent_path(), ec);
  std::filesystem::remove_all(output, ec);
  plugin::LegacyConversionOptions options;
  options.bridge_plugin_so_path = bridge;
  options.cpp_abi = cpp_abi;
  options.expected_plugin_id = expected_id;
  options.expected_original_digest = expected_digest;
  return plugin::ConvertLegacyNativePackage(source_path, output,
                                            options);
}

}  // namespace

Task<std::string> InstallConvertedPackage(
    const std::string& data_dir, std::string converted_dir,
    std::vector<std::string> granted_services, bool enabled) {
  std::string error;
  kit::PluginManager* manager = Manager(data_dir, &error);
  if (!manager) co_return error;
  kit::InstallOptions options;
  const std::string map_error = plugin::MapGrantedServicesToKit(
      granted_services, &options.services);
  if (!map_error.empty()) co_return map_error;
  try {
    kit::PackageInspection inspection =
        co_await manager->InspectPackage(File(converted_dir));
    if (!inspection.approval) {
      co_return std::string("PluginKit：转换包未通过校验，无可批准快照");
    }
    // Replace an installed package with the same id (bridge or
    // cpp_abi refresh, upgrade, reinstall): UpgradePackage needs
    // a different version, so uninstall Keep-data first. The
    // legacy registry entry is retained by the caller, so a
    // failure here is retryable, never a silent loss.
    for (const kit::PluginInfo& info : manager->ListPlugins()) {
      if (info.package.id == inspection.package.id) {
        co_await manager->UninstallPackage(
            info.package.id, info.package.digest,
            kit::PluginDataPolicy::Keep);
        break;
      }
    }
    co_await manager->InstallPackage(File(converted_dir),
                                     *inspection.approval, options);
    // Install enables; legacy state may be disabled.
    co_await manager->SetEnabled(inspection.package.id, enabled);
    // Stage-4: declaration snapshot from the converted package's
    // tiehuxer.json, bound to the kit digest, grants recorded;
    // package_dir is the retained staging tree's legacy-files
    // mirror of the original package root (templates/icons are
    // declared relative to that root; the staging root itself
    // only holds plugin.json/plugin.so/resources/legacy-files,
    // so pointing there made template copy miss every file and
    // roll project creation back, device-proven 2026-12-25).
    const std::string declaration_text =
        ReadBytes(converted_dir + "/resources/tiehuxer.json");
    if (declaration_text.empty()) {
      co_return std::string(
          "转换包缺 resources/tiehuxer.json 声明，拒绝记录为已转换：") +
          inspection.package.id;
    }
    co_return RecordSnapshot(
        data_dir, inspection.package.id, inspection.package.digest,
        inspection.package.version, declaration_text,
        granted_services,
        converted_dir + "/resources/legacy-files",
        /*pending=*/false);
  } catch (const std::exception& e) {
    co_return ErrorText(e);
  }
}

Task<std::string> ConvertAndInstallLegacy(
    const std::string& data_dir, std::string source_path,
    std::string expected_id, std::string expected_digest,
    std::vector<std::string> granted_services, bool enabled) {
  const plugin::LegacyConversionResult conversion = ConvertToStaging(
      data_dir, source_path, expected_id, expected_digest);
  if (!conversion.ok) {
    co_return std::string("旧原生插件转换失败：") +
              JoinErrors(conversion.errors);
  }
  co_return co_await InstallConvertedPackage(
      data_dir, conversion.output_dir, std::move(granted_services),
      enabled);
}

Task<std::string> UninstallById(const std::string& data_dir,
                                std::string plugin_id,
                                bool delete_data) {
  std::string error;
  const std::vector<KitPluginRow> rows = Catalog(data_dir, &error);
  if (!error.empty()) co_return error;
  for (const KitPluginRow& row : rows) {
    if (row.id == plugin_id) {
      co_return co_await Uninstall(data_dir, row.id, row.digest,
                                   delete_data);
    }
  }
  co_return std::string();
}

Task<std::string> MigrateInstalledLegacy(
    const std::string& data_dir, const std::string& storage_root,
    std::string* summary, const std::string& focus_id) {
  plugin::PluginManager registry(storage_root);
  const std::vector<plugin::InstalledPlugin> installed =
      registry.ListInstalled();
  std::string catalog_error;
  const std::vector<KitPluginRow> rows =
      Catalog(data_dir, &catalog_error);
  if (!catalog_error.empty()) {
    if (summary) *summary = catalog_error;
    co_return catalog_error;
  }
  std::map<std::string, KitPluginRow> kit_by_id;
  for (const KitPluginRow& row : rows) kit_by_id[row.id] = row;
  // Already-converted only when the staging provenance verifies
  // against the registry digest AND PluginKit holds the package
  // at the current cpp_abi with the current bridge bytes; a
  // host update therefore re-converts instead of stranding the
  // plugin on a stale identity.
  const std::string bridge_bytes = ReadFileBytes(BridgePluginSoPath());
  std::vector<plugin::LegacyProvenance> provenances;
  std::map<std::string, std::string> converted_digest_by_id;
  for (const plugin::InstalledPlugin& entry : installed) {
    if (entry.builtin ||
        entry.manifest.tier != plugin::Tier::Native ||
        entry.manifest.sdk_version > 7) {
      continue;
    }
    const auto kit_it = kit_by_id.find(entry.manifest.id);
    if (kit_it == kit_by_id.end() ||
        kit_it->second.cpp_abi != HostCppAbi()) {
      continue;
    }
    const std::string converted =
        ConvertedLegacyDir(data_dir, entry.manifest.id);
    if (bridge_bytes.empty() ||
        ReadFileBytes(converted + "/plugin.so") != bridge_bytes) {
      continue;
    }
    plugin::LegacyProvenance provenance;
    std::string converted_digest;
    const std::vector<std::string> problems =
        plugin::VerifyConvertedLegacyPackageDir(
            converted, entry.payload_digest, &provenance,
            &converted_digest);
    if (problems.empty()) {
      provenances.push_back(provenance);
      converted_digest_by_id[entry.manifest.id] = converted_digest;
    }
  }
  const std::vector<std::string> already =
      plugin::CollectAlreadyConvertedLegacyIds(installed, provenances);
  const std::string staging_root =
      (std::filesystem::path(data_dir) / "pluginkit-legacy").string();
  const plugin::LegacyMigrationPlan plan =
      plugin::PlanInstalledLegacyMigration(installed, already,
                                           staging_root);
  std::vector<plugin::LegacyMigrationOutcome> outcomes;
  std::vector<std::string> failures;
  int converted_count = 0;
  // Stage-4 cleanup gate: re-read the PluginKit catalog and
  // require the package present at the current cpp_abi with the
  // registry enabled state. Returns "" when verified present,
  // else the named reason legacy must be retained.
  auto verify_kit_present =
      [&](const plugin::LegacyMigrationItem& item) -> std::string {
    std::string verify_error;
    for (const KitPluginRow& row : Catalog(data_dir, &verify_error)) {
      if (row.id != item.plugin_id) continue;
      if (row.cpp_abi != HostCppAbi()) {
        return "PluginKit 包 cpp_abi 非当前宿主身份";
      }
      if (row.enabled != item.enabled) {
        return "PluginKit 包启停状态与注册表不一致";
      }
      return "";
    }
    return verify_error.empty() ? "PluginKit 包不在目录中"
                                : verify_error;
  };
  // Stage-4 re-source gate, run before any cleanup decision:
  // registry settings overrides move into PluginKit settings
  // (kit overrides already present win -- they were edited
  // through the kit form or migrated earlier), and the
  // declaration/grants snapshot is recorded bound to the live
  // kit digest. Any failure retains the legacy entry by name.
  auto migrate_kit_state =
      [&](const plugin::LegacyMigrationItem& item)
      -> Task<std::string> {
    std::string manager_error;
    kit::PluginManager* manager = Manager(data_dir, &manager_error);
    if (!manager) co_return manager_error;
    try {
      const kit::SettingsSnapshot snapshot =
          manager->GetSettings(item.plugin_id);
      if (item.settings_overrides.IsObject() &&
          !item.settings_overrides.object.empty()) {
        // Merge, kit wins per key: a key edited through the kit
        // form before cleanup must not strand the registry's
        // other overrides.
        kit::SettingValues overrides = snapshot.overrides;
        bool changed = false;
        for (const auto& [key, value] :
             item.settings_overrides.object) {
          bool declared = false;
          for (const kit::SettingDefinition& def : snapshot.schema) {
            declared = declared || def.key == key;
          }
          if (!declared) {
            co_return std::string("设置迁移失败：注册表覆盖含未声明键「") +
                key + "」，保留旧注册表";
          }
          if (overrides.count(key)) continue;
          changed = true;
          if (value.IsBool()) {
            overrides[key] = value.boolean;
          } else if (value.IsInt()) {
            overrides[key] = value.integer;
          } else if (value.IsString()) {
            overrides[key] = value.str;
          } else {
            co_return std::string("设置迁移失败：覆盖值类型不支持「") +
                key + "」，保留旧注册表";
          }
        }
        if (changed) {
          co_await manager->SetSettingsAsync(item.plugin_id,
                                             snapshot.revision,
                                             overrides);
        }
      }
    } catch (const std::exception& e) {
      co_return std::string("设置迁移入 PluginKit 失败，保留旧注册表：") +
          ErrorText(e);
    }
    const std::string converted =
        ConvertedLegacyDir(data_dir, item.plugin_id);
    const std::string declaration_text =
        ReadBytes(converted + "/resources/tiehuxer.json");
    if (declaration_text.empty()) {
      co_return std::string(
          "转换包声明缺失（resources/tiehuxer.json），保留旧注册表：") +
          item.plugin_id;
    }
    std::string catalog_error;
    for (const KitPluginRow& row : Catalog(data_dir, &catalog_error)) {
      if (row.id != item.plugin_id) continue;
      co_return RecordSnapshot(
          data_dir, item.plugin_id, row.digest, row.version,
          declaration_text, item.granted_services,
          converted + "/resources/legacy-files",
          /*pending=*/false);
    }
    co_return catalog_error.empty()
        ? "PluginKit 包不在目录中，保留旧注册表：" + item.plugin_id
        : catalog_error;
  };
  for (const plugin::LegacyMigrationItem& item : plan.items) {
    if (item.action == plugin::LegacyMigrationAction::Blocked) {
      failures.push_back(item.plugin_id + "：" + item.reason);
      continue;
    }
    if (item.action ==
        plugin::LegacyMigrationAction::SkipAlreadyConverted) {
      // Already converted in an earlier launch: report the
      // verified provenance + kit presence so the decision can
      // clean the legacy entry up. Registry enabled state is
      // still the truth until cleanup, so resync a diverged kit
      // state (crash between the two sync writes) first.
      plugin::LegacyMigrationOutcome outcome;
      outcome.plugin_id = item.plugin_id;
      outcome.converted_digest =
          converted_digest_by_id[item.plugin_id];
      const auto kit_it = kit_by_id.find(item.plugin_id);
      if (kit_it != kit_by_id.end() &&
          kit_it->second.enabled != item.enabled) {
        outcome.error = co_await SetEnabled(data_dir, item.plugin_id,
                                            item.enabled);
      }
      if (outcome.error.empty()) {
        outcome.error = co_await migrate_kit_state(item);
      }
      if (outcome.error.empty()) {
        outcome.error = verify_kit_present(item);
      }
      outcome.converted_ok = outcome.error.empty();
      outcome.kit_package_present = outcome.converted_ok;
      if (!outcome.converted_ok) {
        failures.push_back(item.plugin_id + "：" + outcome.error +
                           "，保留旧注册表与旧包可回滚");
      }
      outcomes.push_back(outcome);
      continue;
    }
    if (item.action != plugin::LegacyMigrationAction::Convert) {
      continue;
    }
    plugin::LegacyMigrationOutcome outcome;
    outcome.plugin_id = item.plugin_id;
    const plugin::LegacyConversionResult conversion = ConvertToStaging(
        data_dir, item.source_package_dir, item.plugin_id,
        item.original_digest);
    if (!conversion.ok) {
      outcome.error = JoinErrors(conversion.errors);
    } else {
      const plugin::InheritedKitApproval inherited =
          plugin::BuildInheritedKitApproval(item, conversion);
      if (!inherited.ok) {
        outcome.error = JoinErrors(inherited.errors);
      } else {
        outcome.error = co_await InstallConvertedPackage(
            data_dir, conversion.output_dir, item.granted_services,
            item.enabled);
        if (outcome.error.empty()) {
          // Stage-4: settings overrides move into PluginKit and
          // the declaration/grants snapshot is recorded before
          // the cleanup gate may drop the registry entry.
          outcome.error = co_await migrate_kit_state(item);
        }
        outcome.converted_digest = conversion.converted_digest;
        outcome.converted_ok = outcome.error.empty();
        if (outcome.converted_ok) {
          // Cleanup gate: the installed package must be visible
          // in a fresh catalog read, not just reported installed.
          const std::string verify_error = verify_kit_present(item);
          outcome.kit_package_present = verify_error.empty();
          if (!outcome.kit_package_present) {
            outcome.error = verify_error +
                            "，保留旧注册表与旧包可回滚";
          }
        }
      }
    }
    if (outcome.converted_ok && outcome.kit_package_present) {
      ++converted_count;
    } else {
      failures.push_back(item.plugin_id + "：" + outcome.error);
    }
    outcomes.push_back(outcome);
  }
  // Stage-4 cleanup: committed decisions (converted now or
  // already converted, kit package verified present) remove the
  // legacy registry entry + Programs package, bound to the
  // approved original digest. Every other decision retains
  // legacy for rollback. A cleanup failure is named and the
  // entry stays for the next launch to retry.
  const std::vector<plugin::LegacyMigrationDecision> decisions =
      plugin::DecideLegacyMigrationOutcomes(plan, outcomes);
  std::map<std::string, const plugin::LegacyMigrationItem*> item_by_id;
  for (const plugin::LegacyMigrationItem& item : plan.items) {
    item_by_id[item.plugin_id] = &item;
  }
  int cleaned_count = 0;
  for (const plugin::LegacyMigrationDecision& decision : decisions) {
    if (decision.kind !=
            plugin::LegacyMigrationDecisionKind::CommitConverted ||
        decision.retain_legacy_registry ||
        decision.retain_legacy_package) {
      continue;
    }
    std::string cleanup_error;
    if (registry.RemoveConvertedLegacyNativeEntry(
            decision.plugin_id,
            item_by_id[decision.plugin_id]->original_digest,
            &cleanup_error)) {
      ++cleaned_count;
    } else {
      failures.push_back(decision.plugin_id + "：" + cleanup_error);
    }
  }
  std::string text = "旧原生插件迁移：转换 " +
                     std::to_string(converted_count) + "，清理旧条目 " +
                     std::to_string(cleaned_count) + "，跳过 " +
                     std::to_string(plan.skip_count) + "，阻塞 " +
                     std::to_string(plan.blocked_count);
  if (!failures.empty()) {
    text += "，失败 " + JoinErrors(failures);
  }
  if (summary) *summary = text;
  if (failures.empty()) co_return std::string();
  if (!focus_id.empty()) {
    const std::string prefix = focus_id + "：";
    bool focus_failed = false;
    for (const std::string& failure : failures) {
      focus_failed = focus_failed ||
                     failure.rfind(prefix, 0) == 0;
    }
    if (!focus_failed) co_return std::string();
  }
  co_return text;
}

Task<plugin::NativeCallResult> CallFamily(
    const std::string& data_dir, Family family, std::string plugin_id,
    std::string op, plugin::Json params, int deadline_ms,
    plugin::NativeHostCallHandler handler) {
  std::string error;
  kit::PluginManager* manager = Manager(data_dir, &error);
  if (!manager) {
    plugin::NativeCallResult outcome;
    outcome.error = error;
    co_return outcome;
  }
  // Typed factory first, bridge factory fallback (phase 3).
  // CallTypedFamily reports attempted=false only when the plugin
  // declares no typed factory; a typed mismatch/unknown op is a
  // named refusal, never masked by the bridge.
  switch (family) {
    case Family::MenuAction: {
      const TypedOutcome typed = co_await CallTypedFamily(
          *manager, contract::TypedMenuActions, family, plugin_id, op,
          params, deadline_ms, handler, &MakeMenuActionRequest,
          [](auto& handle, contract::MenuActionRequest request) {
            return handle->Run(std::move(request));
          },
          &MenuActionResultToJson);
      if (typed.attempted) co_return typed.result;
      co_return co_await CallFamilyImpl(
          *manager, contract::MenuActions, family, std::move(plugin_id),
          std::move(op), std::move(params), deadline_ms,
          std::move(handler));
    }
    case Family::Language: {
      const TypedOutcome typed =
          op == "diagnostics"
              ? co_await CallTypedFamily(
                    *manager, contract::TypedLanguages, family,
                    plugin_id, op, params, deadline_ms, handler,
                    &MakeDiagnosticsRequest,
                    [](auto& handle,
                       contract::DiagnosticsRequest request) {
                      return handle->Diagnose(std::move(request));
                    },
                    &DiagnosticsResultToJson)
              : co_await CallTypedFamily(
                    *manager, contract::TypedLanguages, family,
                    plugin_id, op, params, deadline_ms, handler,
                    &MakeCompletionRequest,
                    [](auto& handle,
                       contract::CompletionRequest request) {
                      return handle->Complete(std::move(request));
                    },
                    &CompletionResultToJson);
      if (typed.attempted) co_return typed.result;
      co_return co_await CallFamilyImpl(
          *manager, contract::Languages, family, std::move(plugin_id),
          std::move(op), std::move(params), deadline_ms,
          std::move(handler));
    }
    case Family::Toolchain: {
      const TypedOutcome typed = co_await CallTypedFamily(
          *manager, contract::TypedToolchains, family, plugin_id, op,
          params, deadline_ms, handler, &MakeToolchainRequest,
          [](auto& handle, contract::ToolchainRequest request) {
            return handle->Build(std::move(request));
          },
          &BuildResultToJson);
      if (typed.attempted) co_return typed.result;
      co_return co_await CallFamilyImpl(
          *manager, contract::Toolchains, family, std::move(plugin_id),
          std::move(op), std::move(params), deadline_ms,
          std::move(handler));
    }
    case Family::BuildTask: {
      const TypedOutcome typed = co_await CallTypedFamily(
          *manager, contract::TypedBuildTasks, family, plugin_id, op,
          params, deadline_ms, handler, &MakeBuildTaskRequest,
          [](auto& handle, contract::BuildTaskRequest request) {
            return handle->Run(std::move(request));
          },
          &BuildResultToJson);
      if (typed.attempted) co_return typed.result;
      co_return co_await CallFamilyImpl(
          *manager, contract::BuildTasks, family, std::move(plugin_id),
          std::move(op), std::move(params), deadline_ms,
          std::move(handler));
    }
  }
  plugin::NativeCallResult outcome;
  outcome.error = "未知契约族";
  co_return outcome;
}

Task<std::string> CallMenuAction(const std::string& data_dir,
                                 std::string plugin_id, std::string op,
                                 std::string params_json,
                                 std::string* result) {
  plugin::Json params = plugin::Json::Object();
  if (!params_json.empty()) {
    plugin::JsonParseResult parsed = plugin::ParseJson(params_json);
    if (!parsed.ok || !parsed.value.IsObject()) {
      co_return std::string("PluginKit：params 须为 JSON 对象");
    }
    params = std::move(parsed.value);
  }
  const plugin::NativeCallResult called = co_await CallFamily(
      data_dir, Family::MenuAction, std::move(plugin_id), std::move(op),
      std::move(params), 5000, {});
  if (!called.ok) co_return called.error;
  if (result) *result = plugin::SerializeJson(called.result);
  co_return std::string();
}

}  // namespace tiehuxer::pluginkit_host
