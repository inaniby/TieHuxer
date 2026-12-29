#include "plugin_extension.h"

#include "completion.h"  // TiePinyinMatch （首字母/全拼）

#include <algorithm>
#include <map>
#include <mutex>
#include <set>
#include <tuple>
#include <utility>

namespace tiehuxer::core::plugin {

const char* UiPlacementName(UiPlacement placement) {
  switch (placement) {
    case UiPlacement::EditorDots: return "editor.dots";
    case UiPlacement::EditorContext: return "editor.context";
    case UiPlacement::FileTreeContext: return "fileTree.context";
    case UiPlacement::BottomPanelTab: return "bottomPanel.tab";
    case UiPlacement::HomeCenter: return "home.center";
  }
  return "?";
}

bool PlacementForPoint(const std::string& point, UiPlacement* out) {
  if (point == "domain.menu") *out = UiPlacement::EditorDots;
  else if (point == "domain.menu.editor.code") *out = UiPlacement::EditorContext;
  else if (point == "project.event.fileUi") *out = UiPlacement::FileTreeContext;
  else if (point == "domain.panel") *out = UiPlacement::BottomPanelTab;
  else if (point == "domain.home") *out = UiPlacement::HomeCenter;
  else return false;
  return true;
}

namespace {

bool MatchesWhen(const UiWhenDecl& when, const UiQueryContext& context) {
  if (!when.project_types.empty() &&
      std::find(when.project_types.begin(), when.project_types.end(),
                context.project_type) == when.project_types.end()) {
    return false;
  }
  if (!when.file_extensions.empty() &&
      std::find(when.file_extensions.begin(), when.file_extensions.end(),
                context.file_extension) == when.file_extensions.end()) {
    return false;
  }
  if (when.requires_selection && !context.has_selection) return false;
  if (!when.target.empty() && when.target != "any" &&
      when.target != context.target_kind) {
    return false;
  }
  return true;
}

UiContribution BuiltinEntry(UiPlacement placement, const char* point,
                            const char* id, const char* title, int order,
                            const char* group, const char* icon = "",
                            const char* content = "") {
  UiContribution entry;
  entry.plugin_id = kBuiltinPluginId;
  entry.plugin_name = kBuiltinPluginName;
  entry.builtin = true;
  entry.point = point;
  entry.class_name = "TieHuxerBuiltin";
  entry.placement = placement;
  entry.decl.id = id;
  entry.decl.title = title;
  entry.decl.icon = icon;
  entry.decl.order = order;
  entry.decl.group = group;
  entry.decl.content = content;
  return entry;
}

}  // namespace

UiContributionRegistry BuildUiContributionRegistry(
    const std::vector<UiContribution>& builtin_entries,
    const std::vector<InstalledPlugin>& installed) {
  UiContributionRegistry registry;
  std::set<std::pair<UiPlacement, std::string>> seen;
  auto add = [&](UiContribution entry) {
    const auto key = std::make_pair(entry.placement, entry.QualifiedId());
    if (!seen.insert(key).second) {
      registry.conflicts.push_back(
          "插件「" + entry.plugin_id + "」的界面贡献 " +
          entry.QualifiedId() + "（" + UiPlacementName(entry.placement) +
          "）与已注册条目冲突，未进表");
      return;
    }
    registry.entries.push_back(std::move(entry));
  };
  // Builtin first: on a qualified-id collision the host entry wins
  // and the plugin entry is the named conflict.
  for (const UiContribution& entry : builtin_entries) add(entry);
  for (const InstalledPlugin& plugin : installed) {
    if (!plugin.enabled) continue;  // disabled: whole table exit
    for (const ExtensionDecl& decl : plugin.manifest.extensions) {
      if (!decl.has_ui) continue;
      UiPlacement placement;
      if (!PlacementForPoint(decl.point, &placement)) continue;
      UiContribution entry;
      entry.plugin_id = plugin.manifest.id;
      entry.plugin_name = plugin.manifest.DisplayName();
      entry.builtin = plugin.builtin;
      entry.point = decl.point;
      entry.class_name = decl.class_name;
      entry.placement = placement;
      entry.decl = decl.ui;
      if (!decl.ui.icon.empty() && !plugin.package_dir.empty() &&
          decl.ui.icon.rfind("host:", 0) != 0) {
        entry.icon_path = plugin.package_dir + "/" + decl.ui.icon;
      }
      add(std::move(entry));
    }
  }
  std::sort(registry.entries.begin(), registry.entries.end(),
            [](const UiContribution& a, const UiContribution& b) {
              return std::tie(a.placement, a.decl.order, b.builtin,
                              a.plugin_id, a.decl.id) <
                     std::tie(b.placement, b.decl.order, a.builtin,
                              b.plugin_id, b.decl.id);
            });
  return registry;
}

std::vector<UiContribution> QueryUiContributions(
    const UiContributionRegistry& registry, UiPlacement placement,
    const UiQueryContext& context) {
  std::vector<UiContribution> result;
  for (const UiContribution& entry : registry.entries) {
    if (entry.placement != placement) continue;
    if (!MatchesWhen(entry.decl.when, context)) continue;
    result.push_back(entry);
  }
  return result;
}

std::vector<UiContribution> BuiltinUiContributions() {
  // Dogfood示范集: the host's current hardcoded surfaces expressed
  // in the same declaration shape as a plugin manifest. Orders leave
  // 900+ for plugin entries (original: plugin items at menu tail).
  std::vector<UiContribution> entries;
  // Editor dots menu: 导航模式/保存/面板/Git/项目操作/小工具/
  // 管理绳包 (user 2026-12-20: 日志/构建/终端 merged into 面板,
  // 安装绳包 dropped as duplicate of 管理绳包); plugin items
  // (order 900+) append at the tail.
  entries.push_back(BuiltinEntry(UiPlacement::EditorDots, "domain.menu",
                                 "nav-mode", "导航模式", 50, "project",
                                 "host:ic_domain_switch_to_nav"));
  entries.push_back(BuiltinEntry(UiPlacement::EditorDots, "domain.menu",
                                 "save", "保存", 100, "project",
                                 "host:ic_domain_menu_save"));
  entries.push_back(BuiltinEntry(UiPlacement::EditorDots, "domain.menu",
                                 "panel", "面板", 200, "panel",
                                 "host:ic_domain_menu_logcat"));
  entries.push_back(BuiltinEntry(UiPlacement::EditorDots, "domain.menu",
                                 "git", "Git", 300, "project",
                                 "host:ic_domain_menu_git"));
  entries.push_back(BuiltinEntry(UiPlacement::EditorDots, "domain.menu",
                                 "project-ops", "项目操作", 310, "project",
                                 "host:ic_domain_menu_pctrl"));
  entries.push_back(BuiltinEntry(UiPlacement::EditorDots, "domain.menu",
                                 "tools", "小工具", 320, "tools",
                                 "host:ic_domain_menu_toolbox"));
  entries.push_back(BuiltinEntry(UiPlacement::EditorDots, "domain.menu",
                                 "manage-lib", "管理绳包", 340, "tools",
                                 "host:ic_menu_tiecode_lib_gen"));
  // Editor long-press menu.
  entries.push_back(BuiltinEntry(UiPlacement::EditorContext,
                                 "domain.menu.editor.code", "goto-definition",
                                 "转到定义", 100, "code"));
  entries.push_back(BuiltinEntry(UiPlacement::EditorContext,
                                 "domain.menu.editor.code", "find-references",
                                 "查找引用", 110, "code"));
  entries.push_back(BuiltinEntry(UiPlacement::EditorContext,
                                 "domain.menu.editor.code", "rename",
                                 "重命名", 120, "code"));
  entries.push_back(BuiltinEntry(UiPlacement::EditorContext,
                                 "domain.menu.editor.code", "design-layout",
                                 "设计布局", 200, "designer"));
  // File-tree long-press menu.
  entries.push_back(BuiltinEntry(UiPlacement::FileTreeContext,
                                 "project.event.fileUi", "open-file",
                                 "打开文件", 100, "file"));
  entries.push_back(BuiltinEntry(UiPlacement::FileTreeContext,
                                 "project.event.fileUi", "new-file",
                                 "新建文件", 200, "create"));
  entries.push_back(BuiltinEntry(UiPlacement::FileTreeContext,
                                 "project.event.fileUi", "new-folder",
                                 "新建文件夹", 210, "create"));
  entries.push_back(BuiltinEntry(UiPlacement::FileTreeContext,
                                 "project.event.fileUi", "rename",
                                 "重命名", 300, "file"));
  entries.push_back(BuiltinEntry(UiPlacement::FileTreeContext,
                                 "project.event.fileUi", "delete-file",
                                 "删除文件", 400, "file"));
  // Bottom-panel tabs: 构建/日志 are host surfaces; 终端 was a user
  // plugin's tab in the original and is a host feature here -- as a
  // builtin-plugin entry it is interface-identical either way.
  entries.push_back(BuiltinEntry(UiPlacement::BottomPanelTab, "domain.panel",
                                 "build", "构建", 0, "panel", "", "log"));
  entries.push_back(BuiltinEntry(UiPlacement::BottomPanelTab, "domain.panel",
                                 "log", "日志", 10, "panel", "", "log"));
  entries.push_back(BuiltinEntry(UiPlacement::BottomPanelTab, "domain.panel",
                                 "terminal", "终端", 20, "panel", "", "log"));
  // Home center menu entries.
  entries.push_back(BuiltinEntry(UiPlacement::HomeCenter, "domain.home",
                                 "official-site", "官方网站", 100, "center"));
  entries.push_back(BuiltinEntry(UiPlacement::HomeCenter, "domain.home",
                                 "install-plugin", "安装插件", 200, "start",
                                 "host:ic_main_bottom_menu_plugin_install"));
  entries.push_back(BuiltinEntry(UiPlacement::HomeCenter, "domain.home",
                                 "import-project", "导入工程", 210, "start"));
  return entries;
}

RunConfigRegistry BuildRunConfigRegistry(
    const std::vector<RunConfigEntry>& builtin_entries,
    const std::vector<InstalledPlugin>& installed) {
  RunConfigRegistry registry;
  std::set<std::string> seen;
  auto add = [&](RunConfigEntry entry) {
    if (!seen.insert(entry.QualifiedId()).second) {
      registry.conflicts.push_back("插件「" + entry.plugin_id +
                                   "」的运行配置 " + entry.QualifiedId() +
                                   " 与已注册条目冲突，未进表");
      return;
    }
    registry.entries.push_back(std::move(entry));
  };
  for (const RunConfigEntry& entry : builtin_entries) add(entry);
  for (const InstalledPlugin& plugin : installed) {
    if (!plugin.enabled) continue;
    for (const ExtensionDecl& decl : plugin.manifest.extensions) {
      for (RunConfigDecl config : decl.run_configs) {
        // Empty project_types scopes to the declaring manager's own
        // project type (the androjs RunAsPluginConfig shape).
        if (config.project_types.empty() && decl.has_project_type) {
          config.project_types.push_back(decl.project_type.identifier);
        }
        RunConfigEntry entry;
        entry.plugin_id = plugin.manifest.id;
        entry.plugin_name = plugin.manifest.DisplayName();
        entry.builtin = plugin.builtin;
        entry.decl = std::move(config);
        add(std::move(entry));
      }
    }
  }
  std::sort(registry.entries.begin(), registry.entries.end(),
            [](const RunConfigEntry& a, const RunConfigEntry& b) {
              return std::tie(a.decl.order, b.builtin, a.plugin_id,
                              a.decl.id) <
                     std::tie(b.decl.order, a.builtin, b.plugin_id,
                              b.decl.id);
            });
  return registry;
}

std::vector<RunConfigEntry> QueryRunConfigs(
    const RunConfigRegistry& registry, const std::string& project_type) {
  std::vector<RunConfigEntry> result;
  for (const RunConfigEntry& entry : registry.entries) {
    if (!project_type.empty() && !entry.decl.project_types.empty() &&
        std::find(entry.decl.project_types.begin(),
                  entry.decl.project_types.end(),
                  project_type) == entry.decl.project_types.end()) {
      continue;
    }
    result.push_back(entry);
  }
  return result;
}

std::string RunConfigActionOf(const RunConfigDecl& decl) {
  if (!decl.action.empty()) return decl.action;
  if (decl.kind == "designer") return "designer";
  if (decl.kind == "custom") return "custom";
  return "build_install";
}

BuildDispatch ResolveBuildDispatch(const ProjectTypeDecl* type,
                                   const RunConfigDecl& config) {
  BuildDispatch dispatch;
  dispatch.build_target = !config.build_target.empty()
                              ? config.build_target
                              : type ? type->build_target : "";
  dispatch.toolchain = !config.toolchain.empty()
                           ? config.toolchain
                           : type && !type->toolchain.empty()
                                 ? type->toolchain
                                 : "aster";
  return dispatch;
}

DesignerSurfaceRegistry BuildDesignerSurfaceRegistry(
    const std::vector<InstalledPlugin>& installed) {
  DesignerSurfaceRegistry registry;
  std::set<std::pair<std::string, std::string>> seen;
  for (const InstalledPlugin& plugin : installed) {
    if (!plugin.enabled) continue;  // disabled: whole table exit
    for (const ExtensionDecl& decl : plugin.manifest.extensions) {
      if (!decl.has_designer_surface) continue;
      DesignerSurfaceEntry entry;
      entry.plugin_id = plugin.manifest.id;
      entry.plugin_name = plugin.manifest.DisplayName();
      entry.builtin = plugin.builtin;
      entry.project_type = decl.has_project_type
                               ? decl.project_type.identifier
                               : std::string{};
      entry.decl = decl.designer_surface;
      if (!seen.insert({entry.plugin_id, entry.project_type}).second) {
        registry.conflicts.push_back(
            "插件「" + entry.plugin_id + "」的设计器面（工程类型 " +
            (entry.project_type.empty() ? std::string("任意")
                                        : entry.project_type) +
            "）与已注册条目冲突，未进表");
        continue;
      }
      registry.entries.push_back(std::move(entry));
    }
  }
  return registry;
}

DesignerComponentRegistry BuildDesignerComponentRegistry(
    const std::vector<InstalledPlugin>& installed) {
  DesignerComponentRegistry registry;
  std::map<std::string, std::string> seen;  // kind -> plugin id
  for (const InstalledPlugin& plugin : installed) {
    if (!plugin.enabled) continue;  // disabled: whole table exit
    for (const ExtensionDecl& decl : plugin.manifest.extensions) {
      if (!decl.has_component) continue;
      const auto prior = seen.find(decl.component.name);
      if (prior != seen.end()) {
        registry.conflicts.push_back(
            "插件「" + plugin.manifest.id + "」组件「" +
            decl.component.name + "」与插件「" + prior->second +
            "」的同名组件冲突，未进设计器");
        continue;
      }
      seen[decl.component.name] = plugin.manifest.id;
      DesignerComponentEntry entry;
      entry.plugin_id = plugin.manifest.id;
      entry.plugin_name = plugin.manifest.DisplayName();
      entry.builtin = plugin.builtin;
      entry.decl = decl.component;
      registry.entries.push_back(std::move(entry));
    }
  }
  return registry;
}

const DesignerSurfaceEntry* FindDesignerSurface(
    const DesignerSurfaceRegistry& registry,
    const std::string& plugin_id, const std::string& project_type) {
  const DesignerSurfaceEntry* typeless = nullptr;
  for (const DesignerSurfaceEntry& entry : registry.entries) {
    if (entry.plugin_id != plugin_id) continue;
    if (entry.project_type == project_type) return &entry;
    if (entry.project_type.empty()) typeless = &entry;
  }
  return typeless;
}

const ProjectTypeRegistryEntry* FindProjectTypeEntry(
    const ProjectTypeRegistry& registry,
    const std::string& identifier) {
  for (const ProjectTypeRegistryEntry& entry : registry.entries) {
    if (entry.type.identifier == identifier) return &entry;
  }
  return nullptr;
}

namespace {

class StaticCompletionSource : public CompletionSource {
 public:
  StaticCompletionSource(std::string plugin_id,
                         std::vector<std::string> language_ids,
                         std::vector<CompletionItem> items)
      : plugin_id_(std::move(plugin_id)),
        language_ids_(std::move(language_ids)),
        items_(std::move(items)) {}
  std::string SourcePluginId() const override { return plugin_id_; }
  std::vector<std::string> LanguageIds() const override {
    return language_ids_;
  }
  std::vector<CompletionItem> Query(const CompletionQuery& query) override {
    std::vector<CompletionItem> result;
    for (const CompletionItem& item : items_) {
      if (!query.prefix.empty() &&
          item.label.compare(0, query.prefix.size(), query.prefix) != 0 &&
          !TiePinyinMatch(item.label, query.prefix)) {
        continue;
      }
      result.push_back(item);
      if (result.size() >= kMaxCompletionItemsPerSource) break;
    }
    return result;
  }

 private:
  std::string plugin_id_;
  std::vector<std::string> language_ids_;
  std::vector<CompletionItem> items_;
};

}  // namespace

std::shared_ptr<CompletionSource> MakeStaticCompletionSource(
    const std::string& plugin_id, const LanguageDecl& language) {
  std::vector<CompletionItem> items;
  for (const CompletionSymbolDecl& symbol : language.symbols) {
    CompletionItem item;
    item.label = symbol.label;
    item.detail = symbol.detail;
    item.insert_text = symbol.insert_text.empty() ? symbol.label
                                                  : symbol.insert_text;
    item.kind = symbol.kind;
    item.source_plugin_id = plugin_id;
    items.push_back(std::move(item));
  }
  return std::make_shared<StaticCompletionSource>(
      plugin_id, std::vector<std::string>{language.id}, std::move(items));
}

std::shared_ptr<CompletionSource> MakeStaticCompletionSource(
    const std::string& plugin_id, std::vector<std::string> language_ids,
    std::vector<CompletionItem> items) {
  for (CompletionItem& item : items) {
    if (item.source_plugin_id.empty()) item.source_plugin_id = plugin_id;
    if (item.insert_text.empty()) item.insert_text = item.label;
  }
  return std::make_shared<StaticCompletionSource>(
      plugin_id, std::move(language_ids), std::move(items));
}

void CompletionRegistry::RegisterSource(
    std::shared_ptr<CompletionSource> source) {
  if (source) sources_.push_back(std::move(source));
}

CompletionResult CompletionRegistry::QueryAll(
    const CompletionQuery& query) const {
  CompletionResult result;
  std::set<std::pair<std::string, std::string>> seen;
  for (const auto& source : sources_) {
    const std::vector<std::string> languages = source->LanguageIds();
    if (!query.language_id.empty() && !languages.empty() &&
        std::find(languages.begin(), languages.end(), query.language_id) ==
            languages.end()) {
      continue;  // language mismatch: silent skip, not an abstention
    }
    std::vector<CompletionItem> items = source->Query(query);
    if (const std::string abstention = source->LastAbstention();
        !abstention.empty()) {
      result.abstentions.push_back(abstention);
    }
    if (items.size() > kMaxCompletionItemsPerSource) {
      items.resize(kMaxCompletionItemsPerSource);
      result.abstentions.push_back("补全源「" + source->SourcePluginId() +
                                   "」返回超过单源上限，已截断");
    }
    for (CompletionItem& item : items) {
      if (item.source_plugin_id.empty()) {
        item.source_plugin_id = source->SourcePluginId();
      }
      if (!seen.insert({item.label, item.insert_text}).second) continue;
      result.items.push_back(std::move(item));
    }
  }
  std::stable_sort(result.items.begin(), result.items.end(),
                   [](const CompletionItem& a, const CompletionItem& b) {
                     return std::tie(a.sort_order, a.label) <
                            std::tie(b.sort_order, b.label);
                   });
  if (result.items.size() > kMaxCompletionItemsMerged) {
    result.items.resize(kMaxCompletionItemsMerged);
  }
  return result;
}

void CompletionRegistry::QueryAllAsync(
    const CompletionQuery& query,
    std::function<void(CompletionResult)> callback) const {
  struct Slot {
    std::string source_id;
    std::vector<CompletionItem> items;
    std::string abstention;
    bool answered = false;
  };
  struct State {
    std::mutex mutex;
    std::vector<Slot> slots;
    std::size_t remaining = 0;
    std::function<void(CompletionResult)> callback;
  };
  auto state = std::make_shared<State>();
  state->callback = std::move(callback);
  std::vector<std::shared_ptr<CompletionSource>> active;
  for (const auto& source : sources_) {
    const std::vector<std::string> languages = source->LanguageIds();
    if (!query.language_id.empty() && !languages.empty() &&
        std::find(languages.begin(), languages.end(), query.language_id) ==
            languages.end()) {
      continue;  // language mismatch: silent skip, as QueryAll
    }
    active.push_back(source);
    state->slots.push_back(Slot{source->SourcePluginId(), {}, {}, false});
  }
  state->remaining = active.size();
  if (active.empty()) {
    state->callback(CompletionResult{});
    return;
  }
  for (std::size_t i = 0; i < active.size(); ++i) {
    active[i]->QueryAsync(
        query,
        [state, i](std::vector<CompletionItem> items,
                   std::string abstention) {
          std::function<void(CompletionResult)> done;
          CompletionResult result;
          {
            std::lock_guard<std::mutex> lock(state->mutex);
            Slot& slot = state->slots[i];
            if (slot.answered) return;  // exactly-once guard
            slot.answered = true;
            slot.items = std::move(items);
            slot.abstention = std::move(abstention);
            if (--state->remaining != 0) return;
            // Last answer merges in registration order, same
            // dedupe/sort/caps as QueryAll.
            std::set<std::pair<std::string, std::string>> seen;
            for (Slot& each : state->slots) {
              if (!each.abstention.empty()) {
                result.abstentions.push_back(each.abstention);
              }
              if (each.items.size() > kMaxCompletionItemsPerSource) {
                each.items.resize(kMaxCompletionItemsPerSource);
                result.abstentions.push_back(
                    "补全源「" + each.source_id +
                    "」返回超过单源上限，已截断");
              }
              for (CompletionItem& item : each.items) {
                if (item.source_plugin_id.empty()) {
                  item.source_plugin_id = each.source_id;
                }
                if (!seen.insert({item.label, item.insert_text})
                         .second) {
                  continue;
                }
                result.items.push_back(std::move(item));
              }
            }
            std::stable_sort(
                result.items.begin(), result.items.end(),
                [](const CompletionItem& a, const CompletionItem& b) {
                  return std::tie(a.sort_order, a.label) <
                         std::tie(b.sort_order, b.label);
                });
            if (result.items.size() > kMaxCompletionItemsMerged) {
              result.items.resize(kMaxCompletionItemsMerged);
            }
            done = std::move(state->callback);
          }
          done(std::move(result));
        });
  }
}

}  // namespace tiehuxer::core::plugin
