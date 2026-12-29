#include "plugin_exec.h"

#include <atomic>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <set>
#include <utility>

namespace tiehuxer::core::plugin {
namespace fs = std::filesystem;
namespace {

std::vector<std::string> Segments(const std::string& path) {
  std::vector<std::string> segments;
  std::size_t start = 0;
  while (start <= path.size()) {
    const std::size_t slash = path.find('/', start);
    segments.push_back(path.substr(
        start, slash == std::string::npos ? std::string::npos
                                          : slash - start));
    if (slash == std::string::npos) break;
    start = slash + 1;
  }
  return segments;
}

bool IsSafeRelative(const std::string& path, bool allow_hidden) {
  if (path.empty() || path.front() == '/' ||
      path.find('\\') != std::string::npos) {
    return false;
  }
  for (const std::string& segment : Segments(path)) {
    if (segment.empty() || segment == "." || segment == "..") {
      return false;
    }
    if (!allow_hidden && segment.front() == '.') return false;
  }
  return true;
}

bool IsReservedTemplateTarget(const std::string& target) {
  return target == "project.meta" || target == "project.json" ||
         target.rfind(".git/", 0) == 0 ||
         target.rfind("绳包/", 0) == 0;
}

std::string ReadBinary(const fs::path& path, bool* ok) {
  std::ifstream in(path, std::ios::binary);
  if (!in) {
    *ok = false;
    return {};
  }
  std::string content((std::istreambuf_iterator<char>(in)),
                      std::istreambuf_iterator<char>());
  *ok = static_cast<bool>(in) || in.eof();
  return content;
}

bool WriteBinary(const fs::path& path, const std::string& content) {
  std::error_code ec;
  fs::create_directories(path.parent_path(), ec);
  const fs::path tmp = path.string() + ".tmp-template";
  {
    std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
    out << content;
    if (!out) return false;
  }
  fs::rename(tmp, path, ec);
  if (ec) {
    fs::remove(tmp, ec);
    return false;
  }
  return true;
}

}  // namespace

MenuActionContext RunConfigActionContext(const RunConfigEntry& config,
                                         const std::string& project_type) {
  MenuActionContext context;
  context.qualified_id = config.QualifiedId();
  context.project_type = project_type;
  return context;
}

std::string DocumentVersionToken(const std::string& document_text,
                                 const std::string& selected_text) {
  std::uint64_t hash = 1469598103934665603ULL ^ document_text.size();
  for (const unsigned char ch : document_text) {
    hash = (hash ^ ch) * 1099511628211ULL;
  }
  hash ^= 0x9e3779b97f4a7c15ULL ^ selected_text.size();
  for (const unsigned char ch : selected_text) {
    hash = (hash ^ ch) * 1099511628211ULL;
  }
  static const char* kHex = "0123456789abcdef";
  std::string token;
  for (int shift = 60; shift >= 0; shift -= 4) {
    token += kHex[(hash >> shift) & 0xF];
  }
  return token;
}

std::string ValidateReplaceSelection(const MenuActionContext& context,
                                     const std::string& current_text,
                                     const std::string& current_selected) {
  if (context.document_version.empty()) return {};  // no snapshot
  if (DocumentVersionToken(current_text, current_selected) !=
      context.document_version) {
    return "文档已变化（菜单打开后编辑过），替换选中文本已拒绝，"
           "请重新打开菜单";
  }
  return {};
}

bool IsSafeWorkspaceRelPath(const std::string& rel) {
  return IsSafeRelative(rel, /*allow_hidden=*/false);
}

std::string PlanDeleteEffect(const std::string& project_path,
                             const std::string& rel,
                             std::string* abs_out) {
  if (project_path.empty()) return "没有打开的工程，删除请求已拒绝";
  if (!IsSafeWorkspaceRelPath(rel)) {
    return "删除路径不合法（限工程目录内相对路径）： " + rel;
  }
  if (rel == "绳包" || rel.rfind("绳包/", 0) == 0) {
    return "绳包只读，不能删除绳包内文件： " + rel;
  }
  const fs::path target =
      (fs::path(project_path) / rel).lexically_normal();
  const fs::path root = fs::path(project_path).lexically_normal();
  // Segment-wise containment (lexical; rel is already clean, this
  // is the belt to its braces).
  auto ri = root.begin();
  auto ti = target.begin();
  for (; ri != root.end(); ++ri, ++ti) {
    if (ti == target.end() || *ri != *ti) {
      return "删除路径超出工程目录： " + rel;
    }
  }
  std::error_code ec;
  if (fs::is_symlink(target, ec)) {
    return "删除目标是符号链接，已拒绝： " + rel;
  }
  if (!fs::exists(target, ec)) {
    return "删除目标不存在： " + rel;
  }
  if (abs_out) *abs_out = target.string();
  return {};
}

std::string SubstituteTemplateText(
    const std::string& text,
    const std::map<std::string, std::string>& fields) {
  std::string out;
  out.reserve(text.size());
  std::size_t i = 0;
  while (i < text.size()) {
    if (text.compare(i, 2, "{{") == 0) {
      const std::size_t close = text.find("}}", i + 2);
      if (close != std::string::npos) {
        const std::string key = text.substr(i + 2, close - (i + 2));
        const auto it = fields.find(key);
        if (it != fields.end()) {
          out += it->second;
          i = close + 2;
          continue;
        }
      }
    }
    out += text[i++];
  }
  return out;
}

TemplateCopyResult CopyTemplateFiles(
    const std::string& package_dir,
    const std::vector<TemplateFileDecl>& files,
    const std::string& project_dir,
    const std::map<std::string, std::string>& fields) {
  TemplateCopyResult result;
  if (package_dir.empty()) {
    result.error = "模板文件拷贝失败：插件包目录未知";
    return result;
  }
  // Pre-validate everything before writing anything.
  struct Planned {
    fs::path source;
    std::string target_rel;
    bool substitute;
  };
  std::vector<Planned> planned;
  std::set<std::string> seen_targets;
  for (const TemplateFileDecl& file : files) {
    if (!IsSafeRelative(file.source, true) ||
        file.source.rfind("resources/", 0) != 0) {
      result.error = "模板文件 source 不合法（须为包内 resources/ "
                     "下相对路径）：" +
                     file.source;
      return result;
    }
    const std::string target_rel =
        file.substitute ? SubstituteTemplateText(file.target, fields)
                        : file.target;
    if (!IsSafeRelative(target_rel, true) ||
        IsReservedTemplateTarget(target_rel)) {
      result.error = "模板文件 target 不合法（工程内相对路径，"
                     "不得覆盖 project.meta/project.json/.git/绳包）： " +
                     target_rel;
      return result;
    }
    if (!seen_targets.insert(target_rel).second) {
      result.error = "模板文件 target 重复：" + target_rel;
      return result;
    }
    const fs::path source = fs::path(package_dir) / file.source;
    std::error_code ec;
    if (fs::is_symlink(source, ec) || !fs::is_regular_file(source, ec)) {
      result.error = "模板文件缺失或不是普通文件：" + file.source;
      return result;
    }
    planned.push_back({source, target_rel, file.substitute});
  }
  for (const Planned& plan : planned) {
    bool read_ok = false;
    std::string content = ReadBinary(plan.source, &read_ok);
    if (!read_ok) {
      result.error = "模板文件读取失败：" + plan.source.string();
      break;
    }
    const bool binary =
        content.find('\0') != std::string::npos;
    if (plan.substitute && !binary) {
      content = SubstituteTemplateText(content, fields);
    }
    const fs::path dest = fs::path(project_dir) / plan.target_rel;
    if (!WriteBinary(dest, content)) {
      result.error = "模板文件写入失败：" + plan.target_rel;
      break;
    }
    result.written.push_back(plan.target_rel);
  }
  if (!result.error.empty()) {
    // Roll back partial copies: a half-templated project is worse
    // than a named failure the create page can report.
    std::error_code ec;
    for (const std::string& written : result.written) {
      fs::remove(fs::path(project_dir) / written, ec);
    }
    result.written.clear();
    return result;
  }
  result.ok = true;
  return result;
}

namespace {

class DynamicCompletionSource : public CompletionSource {
 public:
  DynamicCompletionSource(std::string plugin_id,
                          std::string language_id,
                          std::vector<std::string> file_extensions,
                          DynamicCompletionInvoker invoker)
      : plugin_id_(std::move(plugin_id)),
        language_id_(std::move(language_id)),
        file_extensions_(std::move(file_extensions)),
        invoker_(std::move(invoker)) {}
  DynamicCompletionSource(std::string plugin_id,
                          std::string language_id,
                          std::vector<std::string> file_extensions,
                          AsyncDynamicCompletionInvoker invoker)
      : plugin_id_(std::move(plugin_id)),
        language_id_(std::move(language_id)),
        file_extensions_(std::move(file_extensions)),
        async_invoker_(std::move(invoker)) {}

  std::string SourcePluginId() const override { return plugin_id_; }
  std::vector<std::string> LanguageIds() const override {
    return {language_id_};
  }
  std::string LastAbstention() const override { return abstention_; }

  bool ExtensionMatches(const CompletionQuery& query) const {
    if (file_extensions_.empty() || query.file_path.empty()) {
      return true;
    }
    const std::size_t dot = query.file_path.find_last_of('.');
    const std::string ext = dot == std::string::npos
                                ? std::string{}
                                : query.file_path.substr(dot);
    for (const std::string& allowed : file_extensions_) {
      if (allowed == ext) return true;
    }
    return false;
  }

  // Shared outcome -> items/abstention mapping for both forms.
  static std::vector<CompletionItem> FinishOutcome(
      const std::string& plugin_id, const CompletionQuery& query,
      DynamicCompletionOutcome outcome, long long elapsed_ms,
      std::string* abstention) {
    if (query.deadline_ms > 0 && elapsed_ms > query.deadline_ms) {
      *abstention = "动态补全源「" + plugin_id + "」超时（" +
                    std::to_string(elapsed_ms) + "ms > " +
                    std::to_string(query.deadline_ms) + "ms），已弃权";
      return {};
    }
    if (!outcome.ok) {
      *abstention =
          "动态补全源「" + plugin_id + "」已弃权：" + outcome.error;
      return {};
    }
    for (CompletionItem& item : outcome.items) {
      if (item.source_plugin_id.empty()) {
        item.source_plugin_id = plugin_id;
      }
      if (item.insert_text.empty()) item.insert_text = item.label;
      if (item.kind.empty()) item.kind = "snippet";
    }
    return std::move(outcome.items);
  }

  std::vector<CompletionItem> Query(
      const CompletionQuery& query) override {
    abstention_.clear();
    if (!ExtensionMatches(query)) return {};  // silent skip
    if (async_invoker_) {
      abstention_ = "动态补全源「" + plugin_id_ +
                    "」为异步源，同步查询已弃权（须 QueryAllAsync）";
      return {};
    }
    const auto started = std::chrono::steady_clock::now();
    DynamicCompletionOutcome outcome;
    try {
      outcome = invoker_(query);
    } catch (const std::exception& e) {
      abstention_ = "动态补全源「" + plugin_id_ + "」异常，已弃权：" +
                    e.what();
      return {};
    } catch (...) {
      abstention_ = "动态补全源「" + plugin_id_ + "」异常，已弃权";
      return {};
    }
    const long long elapsed_ms =
        std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - started)
            .count();
    return FinishOutcome(plugin_id_, query, std::move(outcome),
                         elapsed_ms, &abstention_);
  }

  void QueryAsync(const CompletionQuery& query,
                  QueryCallback callback) override {
    if (!async_invoker_) {
      CompletionSource::QueryAsync(query, std::move(callback));
      return;
    }
    if (!ExtensionMatches(query)) {
      callback({}, {});  // not our file type: silent skip
      return;
    }
    const auto started = std::chrono::steady_clock::now();
    const std::string plugin_id = plugin_id_;
    auto delivered = std::make_shared<std::atomic<bool>>(false);
    // No `this` capture: the registry may be rebuilt (source
    // retired) while the managed call is in flight.
    auto deliver = [plugin_id, query, started, callback, delivered](
                       DynamicCompletionOutcome outcome) mutable {
      if (delivered->exchange(true)) return;
      const long long elapsed_ms =
          std::chrono::duration_cast<std::chrono::milliseconds>(
              std::chrono::steady_clock::now() - started)
              .count();
      std::string abstention;
      std::vector<CompletionItem> items = FinishOutcome(
          plugin_id, query, std::move(outcome), elapsed_ms,
          &abstention);
      callback(std::move(items), std::move(abstention));
    };
    try {
      async_invoker_(query, deliver);
    } catch (const std::exception& e) {
      DynamicCompletionOutcome outcome;
      outcome.error = std::string("异常：") + e.what();
      deliver(std::move(outcome));
    } catch (...) {
      DynamicCompletionOutcome outcome;
      outcome.error = "异常";
      deliver(std::move(outcome));
    }
  }

 private:
  std::string plugin_id_;
  std::string language_id_;
  std::vector<std::string> file_extensions_;
  DynamicCompletionInvoker invoker_;
  AsyncDynamicCompletionInvoker async_invoker_;
  mutable std::string abstention_;
};

}  // namespace

std::shared_ptr<CompletionSource> MakeDynamicCompletionSource(
    std::string plugin_id, std::string language_id,
    std::vector<std::string> file_extensions,
    DynamicCompletionInvoker invoker) {
  return std::make_shared<DynamicCompletionSource>(
      std::move(plugin_id), std::move(language_id),
      std::move(file_extensions), std::move(invoker));
}

std::shared_ptr<CompletionSource> MakeAsyncDynamicCompletionSource(
    std::string plugin_id, std::string language_id,
    std::vector<std::string> file_extensions,
    AsyncDynamicCompletionInvoker invoker) {
  return std::make_shared<DynamicCompletionSource>(
      std::move(plugin_id), std::move(language_id),
      std::move(file_extensions), std::move(invoker));
}

}  // namespace tiehuxer::core::plugin
