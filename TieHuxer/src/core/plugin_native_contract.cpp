// Native-tier contract vocabulary/parsing: see
// plugin_native_contract.h.
#include "plugin_native_contract.h"

#include <utility>

namespace tiehuxer::core::plugin {

const std::vector<NativeHostServiceOp>& NativeHostServiceOps() {
  static const std::vector<NativeHostServiceOp> kOps = {
      {"diagnostics.report", "tiehuxer.host.diagnostics"},
      {"diagnostics.notify", "tiehuxer.host.diagnostics"},
      {"progress.report", "tiehuxer.host.progress"},
      {"workspace.read_text", "tiehuxer.host.workspace"},
      {"workspace.write_text", "tiehuxer.host.workspace"},
      {"workspace.request_delete", "tiehuxer.host.workspace"},
      {"workspace.target", "tiehuxer.host.workspace"},
      {"complete.context", "tiehuxer.host.complete"},
      {"editor.selected_text", "tiehuxer.host.editor"},
      {"editor.document_text", "tiehuxer.host.editor"},
      {"editor.replace_selection", "tiehuxer.host.editor"},
      {"designer.snapshot", "tiehuxer.host.designer"},
      {"project.info", "tiehuxer.host.project"},
      {"project.settings", "tiehuxer.host.project"},
  };
  return kOps;
}

const NativeHostServiceOp* FindNativeHostServiceOp(
    const std::string& op) {
  for (const auto& entry : NativeHostServiceOps()) {
    if (op == entry.op) return &entry;
  }
  return nullptr;
}

std::string CheckNativeHostCallGrant(
    const std::string& op,
    const std::vector<std::string>& granted_services) {
  const NativeHostServiceOp* entry = FindNativeHostServiceOp(op);
  if (!entry) return "未知宿主服务调用：" + op;
  for (const std::string& granted : granted_services) {
    if (granted == entry->service_id) return {};
  }
  return "宿主服务未授予（批准时未勾选 " +
         std::string(entry->service_id) + "）：" + op;
}

std::string ParseNativeEffects(const Json& result,
                               std::vector<NativeEffect>* effects_out) {
  effects_out->clear();
  const Json* effects = result.Find("effects");
  if (!effects) return {};
  if (!effects->IsArray()) return "原生结果 effects 须为数组";
  if (effects->array.size() > kMaxNativeEffects) {
    return "原生结果 effects 超过 " +
           std::to_string(kMaxNativeEffects) + " 条上限";
  }
  for (const Json& item : effects->array) {
    if (!item.IsObject()) return "原生 effect 须为对象";
    const Json* type = item.Find("type");
    if (!type || !type->IsString() || type->str.empty()) {
      return "原生 effect 缺 type";
    }
    NativeEffect effect;
    effect.type = type->str;
    auto need_string = [&](const char* key, std::string* out) {
      const Json* value = item.Find(key);
      if (!value || !value->IsString()) return false;
      *out = value->str;
      return true;
    };
    if (effect.type == "replace_selection" ||
        effect.type == "notify") {
      if (!need_string("text", &effect.text)) {
        return "原生 effect " + effect.type + " 缺 text";
      }
    } else if (effect.type == "request_delete") {
      if (!need_string("path", &effect.path) || effect.path.empty()) {
        return "原生 effect request_delete 缺 path";
      }
    } else if (effect.type == "write_text") {
      if (!need_string("path", &effect.path) || effect.path.empty() ||
          !need_string("content", &effect.content)) {
        return "原生 effect write_text 缺 path/content";
      }
    } else {
      return "未知原生 effect 类型：" + effect.type;
    }
    effects_out->push_back(std::move(effect));
  }
  return {};
}

namespace {
bool OptString(const Json& obj, const char* key, std::string* out) {
  const Json* value = obj.Find(key);
  if (!value) return true;
  if (!value->IsString()) return false;
  *out = value->str;
  return true;
}
}  // namespace

std::string ParseNativeCompletionResult(
    const Json& result,
    std::vector<NativeCompletionCandidate>* candidates_out) {
  candidates_out->clear();
  const Json* items = result.Find("items");
  if (!items) return "原生补全结果缺 items 数组";
  if (!items->IsArray()) return "原生补全结果 items 须为数组";
  static const char* kKinds[] = {"keyword", "snippet", "type",
                                 "function", "property", "member"};
  for (const Json& item : items->array) {
    if (candidates_out->size() >= kMaxNativeCompletionItems) break;
    if (!item.IsObject()) return "原生补全候选须为对象";
    NativeCompletionCandidate candidate;
    if (!OptString(item, "label", &candidate.label) ||
        candidate.label.empty()) {
      return "原生补全候选缺 label";
    }
    if (!OptString(item, "detail", &candidate.detail) ||
        !OptString(item, "insert_text", &candidate.insert_text) ||
        !OptString(item, "kind", &candidate.kind)) {
      return "原生补全候选字段须为文本：" + candidate.label;
    }
    if (!candidate.kind.empty()) {
      bool known = false;
      for (const char* kind : kKinds) known = known || candidate.kind == kind;
      if (!known) {
        return "原生补全候选 kind 未知：" + candidate.kind + "（" +
               candidate.label + "）";
      }
    }
    candidates_out->push_back(std::move(candidate));
  }
  return {};
}

std::string ParseNativeToolchainResult(
    const Json& result, NativeToolchainResult* result_out) {
  *result_out = NativeToolchainResult{};
  const Json* ok = result.Find("ok");
  if (!ok || !ok->IsBool()) {
    return "原生工具链结果缺 ok 布尔字段";
  }
  result_out->ok = ok->boolean;
  if (!OptString(result, "message", &result_out->message) ||
      !OptString(result, "output_path", &result_out->output_path) ||
      !OptString(result, "artifact_path", &result_out->artifact_path) ||
      !OptString(result, "runnable_path", &result_out->runnable_path) ||
      !OptString(result, "package_name", &result_out->package_name)) {
    return "原生工具链结果文本字段类型不符";
  }
  if (const Json* diagnostics = result.Find("diagnostics")) {
    if (!diagnostics->IsArray()) return "原生工具链 diagnostics 须为数组";
    if (diagnostics->array.size() > kMaxNativeToolchainDiagnostics) {
      return "原生工具链 diagnostics 超过 " +
             std::to_string(kMaxNativeToolchainDiagnostics) + " 条上限";
    }
    for (const Json& item : diagnostics->array) {
      if (!item.IsObject()) return "原生工具链诊断须为对象";
      NativeToolchainDiagnostic diag;
      if (!OptString(item, "file", &diag.file) ||
          !OptString(item, "severity", &diag.severity) ||
          !OptString(item, "message", &diag.message) ||
          diag.message.empty()) {
        return "原生工具链诊断缺 message 或字段类型不符";
      }
      const Json* line = item.Find("line");
      const Json* column = item.Find("column");
      if ((line && !line->IsInt()) || (column && !column->IsInt())) {
        return "原生工具链诊断 line/column 须为整数";
      }
      diag.line = line ? static_cast<int>(line->integer) : 0;
      diag.column = column ? static_cast<int>(column->integer) : 0;
      result_out->diagnostics.push_back(std::move(diag));
    }
  }
  if (const Json* log = result.Find("log")) {
    if (!log->IsArray()) return "原生工具链 log 须为数组";
    for (const Json& line : log->array) {
      if (!line.IsString()) return "原生工具链 log 元素须为文本";
      if (result_out->log_lines.size() < 1000) {
        result_out->log_lines.push_back(line.str);
      }
    }
  }
  return {};
}

std::string ResolveNativeToolchain(
    const std::vector<NativeToolchainDeclRef>& decls,
    const std::string& tool, NativeToolchainDeclRef* provider_out) {
  std::vector<NativeToolchainDeclRef> enabled;
  std::vector<NativeToolchainDeclRef> disabled;
  for (const NativeToolchainDeclRef& decl : decls) {
    if (decl.tool != tool || !decl.native_tier) continue;
    (decl.enabled ? enabled : disabled).push_back(decl);
  }
  if (enabled.size() == 1) {
    *provider_out = enabled.front();
    return {};
  }
  if (enabled.size() > 1) {
    std::string names;
    for (const auto& decl : enabled) {
      if (!names.empty()) names += "、";
      names += decl.plugin_id;
    }
    return "工具链「" + tool + "」有多个已启用原生提供者（" + names +
           "），拒绝猜测";
  }
  if (!disabled.empty()) {
    return "工具链「" + tool + "」的原生提供者插件「" +
           disabled.front().plugin_id + "」未启用";
  }
  return "工具链「" + tool +
         "」无已启用原生插件提供（project.toolchain tool=\"" + tool +
         "\"），不回退 aster";
}
}  // namespace tiehuxer::core::plugin
