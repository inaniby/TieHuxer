#include "plugin_build_task.h"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <sstream>

#include "plugin_json.h"
#include "plugin_sha256.h"

namespace tiehuxer::core::plugin {
namespace {

std::string ResolveDep(const BuildTaskRef& task, const std::string& dep) {
  if (dep.find('/') != std::string::npos) return dep;
  return task.plugin_id + "/" + dep;
}

bool Granted(const BuildTaskRef& task, const char* service) {
  return std::find(task.granted_services.begin(),
                   task.granted_services.end(),
                   service) != task.granted_services.end();
}

std::string StatePath(const std::string& project_path) {
  return project_path + "/build/.tiehuxer-build-tasks.json";
}

std::map<std::string, std::string> ReadState(
    const std::string& project_path) {
  std::map<std::string, std::string> state;
  std::ifstream in(StatePath(project_path), std::ios::binary);
  if (!in) return state;
  std::ostringstream body;
  body << in.rdbuf();
  const JsonParseResult parsed = ParseJson(body.str());
  if (!parsed.ok || !parsed.value.IsObject()) return state;
  for (const auto& [key, value] : parsed.value.object) {
    if (value.IsString()) state[key] = value.str;
  }
  return state;
}

}  // namespace

std::string PlanBuildTasks(const std::vector<BuildTaskRef>& refs,
                           const std::string& anchor,
                           std::vector<BuildTaskRef>* ordered_out) {
  ordered_out->clear();
  // Index every enabled native task (both anchors) so dependency
  // resolution can name unknown vs cross-anchor precisely.
  std::map<std::string, const BuildTaskRef*> by_qualified;
  for (const BuildTaskRef& ref : refs) {
    if (!ref.enabled || !ref.native_tier) continue;
    if (!by_qualified.emplace(ref.QualifiedId(), &ref).second) {
      return "构建任务限定 id 重复：" + ref.QualifiedId();
    }
  }
  std::vector<const BuildTaskRef*> mine;
  for (const BuildTaskRef& ref : refs) {
    if (!ref.enabled || !ref.native_tier) continue;
    if (ref.decl.anchor != anchor) continue;
    for (const char* service :
         {"tiehuxer.host.workspace", "tiehuxer.host.progress"}) {
      if (!Granted(ref, service)) {
        return "构建任务「" + ref.decl.title + "」（" +
               ref.QualifiedId() + "）未获批准服务 " + service +
               "，构建任务需 workspace+progress 批准后才执行";
      }
    }
    mine.push_back(&ref);
  }
  // Validate dependencies before ordering (all named, one pass
  // would hide later faults behind the first -- report the first
  // in declaration order, deterministic).
  std::map<std::string, std::vector<std::string>> deps;
  for (const BuildTaskRef* task : mine) {
    for (const std::string& dep : task->decl.depends_on) {
      const std::string qualified = ResolveDep(*task, dep);
      const auto it = by_qualified.find(qualified);
      if (it == by_qualified.end()) {
        return "构建任务「" + task->decl.title + "」（" +
               task->QualifiedId() + "）depends_on 未知任务「" + dep +
               "」（未安装/未启用/未声明）";
      }
      if (it->second->decl.anchor != anchor) {
        return "构建任务「" + task->decl.title + "」（" +
               task->QualifiedId() + "）depends_on「" + dep +
               "」锚点不同（" + it->second->decl.anchor + " ≠ " +
               anchor + "），depends_on 只定序同锚点任务";
      }
      deps[task->QualifiedId()].push_back(qualified);
    }
  }
  // Kahn topological sort, declaration order among ready tasks.
  std::set<std::string> done;
  std::vector<const BuildTaskRef*> remaining = mine;
  while (!remaining.empty()) {
    bool progressed = false;
    for (auto it = remaining.begin(); it != remaining.end();) {
      const BuildTaskRef* task = *it;
      bool ready = true;
      for (const std::string& dep : deps[task->QualifiedId()]) {
        if (!done.count(dep)) ready = false;
      }
      if (!ready) {
        ++it;
        continue;
      }
      ordered_out->push_back(*task);
      done.insert(task->QualifiedId());
      it = remaining.erase(it);
      progressed = true;
    }
    if (!progressed) {
      // Name the cycle: walk depends_on from the first remaining
      // task until a node repeats.
      std::vector<std::string> path;
      std::set<std::string> in_path;
      std::string current = remaining.front()->QualifiedId();
      while (!in_path.count(current)) {
        path.push_back(current);
        in_path.insert(current);
        std::string next;
        for (const std::string& dep : deps[current]) {
          if (!done.count(dep)) {
            next = dep;
            break;
          }
        }
        if (next.empty()) break;
        current = next;
      }
      path.push_back(current);
      std::string cycle;
      for (std::size_t i = 0; i < path.size(); ++i) {
        if (i) cycle += " -> ";
        cycle += path[i];
      }
      return "构建任务 depends_on 成环：" + cycle;
    }
  }
  return "";
}

bool IsBuildTaskOutputAllowed(const BuildTaskDecl& decl,
                              const std::string& rel) {
  for (const std::string& output : decl.outputs) {
    if (rel == output) return true;
    if (rel.size() > output.size() &&
        rel.compare(0, output.size(), output) == 0 &&
        rel[output.size()] == '/') {
      return true;
    }
  }
  return false;
}

std::string BuildTaskInputsHash(const std::string& project_path,
                                const BuildTaskDecl& decl) {
  if (decl.inputs.empty()) return "";
  std::string material;
  for (const std::string& input : decl.inputs) {
    material += input;
    material += '\0';
    std::ifstream in(project_path + "/" + input, std::ios::binary);
    if (!in) {
      material += "<missing>";
    } else {
      std::ostringstream body;
      body << in.rdbuf();
      material += body.str();
    }
    material += '\0';
  }
  return Sha256Hex(material);
}

bool BuildTaskShouldSkip(const std::string& project_path,
                         const BuildTaskRef& task,
                         const std::string& inputs_hash) {
  // Fine anchors never skip (per-build stage context; cleared
  // before_package staging would lose injected assets).
  if (IsFineBuildTaskAnchor(task.decl.anchor)) return false;
  if (inputs_hash.empty() || task.decl.inputs.empty()) return false;
  const std::map<std::string, std::string> state =
      ReadState(project_path);
  const auto it = state.find(task.QualifiedId());
  if (it == state.end() || it->second != inputs_hash) return false;
  std::error_code ec;
  for (const std::string& output : task.decl.outputs) {
    if (!std::filesystem::exists(
            std::filesystem::path(project_path) / output, ec)) {
      return false;
    }
  }
  return true;
}

void RecordBuildTaskRun(const std::string& project_path,
                        const BuildTaskRef& task,
                        const std::string& inputs_hash) {
  if (inputs_hash.empty()) return;
  std::map<std::string, std::string> state = ReadState(project_path);
  state[task.QualifiedId()] = inputs_hash;
  Json root = Json::Object();
  for (const auto& [key, value] : state) {
    root.Set(key, Json::String(value));
  }
  std::error_code ec;
  std::filesystem::create_directories(
      std::filesystem::path(project_path) / "build", ec);
  const std::string path = StatePath(project_path);
  const std::string tmp = path + ".tmp";
  {
    std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
    out << SerializeJson(root);
    if (!out) return;
  }
  std::filesystem::rename(tmp, path, ec);
}

std::string BuildTaskLogLine(const std::string& project_name,
                             const BuildTaskDecl& decl, bool skipped,
                             long long elapsed_ms) {
  std::string line =
      "任务: " + project_name + " ==> " + decl.title;
  if (skipped) {
    line += "(跳过)";
  } else {
    line += "（" + std::to_string(elapsed_ms) + " ms）";
  }
  return line;
}

}  // namespace tiehuxer::core::plugin
