#pragma once

// Build task graph (SDK v7, 方案 A 构建任务扩展点, 2026-12-23;
// design ~/workspace/proactivity/P5-BUILD-TASK-PLUGIN-20261223.md;
// fine anchors 2026-12-27, research/BUILD-ANCHORS-20261227.md).
// Pure core: app.cpp collects declared tasks from enabled native
// plugins, this module plans the serial order per anchor
// (depends_on topological, declaration order stable), decides the
// inputs-hash skip, and guards writes to declared outputs. The
// host graph: 准备工程 -> before_compile tasks -> aster 一次调用
// （编译打包；细锚点 after_lower/after_resources/after_dex/
// before_package 在 aster 管线真实阶段暂停、宿主跑任务后放行）
// -> after_package tasks -> 安装/预览/终端执行.

#include <string>
#include <vector>

#include "plugin_manifest.h"

namespace tiehuxer::core::plugin {

// Anchor vocabulary lives in plugin_manifest.h (BuildTaskAnchors
// / IsFineBuildTaskAnchor). before_package asset staging:
// declared outputs under this
// project-relative dir enter the APK as assets/<rest> when the
// host acks the anchor. Cleared by the host before each build
// that has before_package tasks.
inline constexpr const char* kStageAssetsDir = "build/stage-assets";

// One declared build task from an installed plugin.
struct BuildTaskRef {
  std::string plugin_id;
  std::string class_name;  // 构建任务入口 subclass (self-named)
  BuildTaskDecl decl;
  bool native_tier = false;
  bool enabled = false;
  // Granted at approval (subset of requested services).
  std::vector<std::string> granted_services;

  std::string QualifiedId() const { return plugin_id + "/" + decl.id; }
};

// Plans the serial execution order for one anchor (any of
// BuildTaskAnchors()) over enabled native refs.
// depends_on entries resolve bare = same plugin, qualified =
// "<plugin_id>/<task_id>"; ordering only, same anchor. Returns ""
// and fills ordered_out (stable: declaration order among ready
// tasks), else a named refusal: duplicate qualified id, unknown
// dependency, cross-anchor dependency, dependency cycle (named
// path), or a task missing the workspace+progress grant.
std::string PlanBuildTasks(const std::vector<BuildTaskRef>& refs,
                           const std::string& anchor,
                           std::vector<BuildTaskRef>* ordered_out);

// Write guard during a build task: rel (project-relative) must be
// a declared output or live under a declared output directory
// ("<output>/..."). Everything else refuses by name at the host
// handler -- 越界写拒绝，声明决定、不许运行时扩大。
bool IsBuildTaskOutputAllowed(const BuildTaskDecl& decl,
                              const std::string& rel);

// Inputs fingerprint: SHA-256 over each declared input's relative
// path + content (missing input hashes as a named marker, so its
// appearance changes the fingerprint). "" when no inputs declared
// (never skips).
std::string BuildTaskInputsHash(const std::string& project_path,
                                const BuildTaskDecl& decl);

// Skip state persisted per project at
// build/.tiehuxer-build-tasks.json ({qualified_id: inputs_hash}).
// A task skips when inputs are declared, the stored hash equals
// the current inputs hash, and every declared output exists.
// Recorded only after a successful run.
bool BuildTaskShouldSkip(const std::string& project_path,
                         const BuildTaskRef& task,
                         const std::string& inputs_hash);
void RecordBuildTaskRun(const std::string& project_path,
                        const BuildTaskRef& task,
                        const std::string& inputs_hash);

// Original-form task log lines: 「任务: 工程 ==> 名称」 with the
// elapsed time, or 「(跳过)」 for a hash skip.
std::string BuildTaskLogLine(const std::string& project_name,
                             const BuildTaskDecl& decl, bool skipped,
                             long long elapsed_ms);

inline constexpr int kNativeBuildTaskDeadlineMs = 10 * 60 * 1000;

}  // namespace tiehuxer::core::plugin
