// Plugin page UI (THP-P0). See plugin_page.h for the app.cpp wiring.
// Card geometry follows the placeholder page it replaces (surface
// cards, radius 12, padding 16, spacing 10, title 16 bold / sub 13),
// so the real list lands in the same visual form as the original
// plugin page's card list. The original's exact empty-state form was
// not dumped (reference/INVENTORY.md), so the empty state is a
// centered card in the same card language, not a pixel claim.
#include "plugin_page.h"

#include "core/package_picker.h"
#include "core/plugin_package_kind.h"
#include "core/plugin_setting_field.h"
#include "pluginkit_host.h"

#include <filesystem>
#include <fstream>
#include <utility>

namespace tiehuxer::plugin_page {
namespace {

using namespace huxerui;
namespace plugin = core::plugin;

TextStyle Style(float size, Color color, bool bold = false) {
  TextStyle style;
  style.font = Font::System(size);
  style.foreground = color;
  if (bold) style.font = Font::System(size).WithWeight(FontWeight::Bold);
  return style;
}

std::string ShortHash(const std::string& hash) {
  return hash.size() > 12 ? hash.substr(0, 12) + "…" : hash;
}

std::string JoinOr(const std::vector<std::string>& items,
                   const std::string& empty_text) {
  if (items.empty()) return empty_text;
  std::string out;
  for (std::size_t i = 0; i < items.size(); ++i) {
    if (i) out += "、";
    out += items[i];
  }
  return out;
}

std::string ServiceLabels(const std::vector<std::string>& service_ids) {
  std::vector<std::string> labels;
  for (const auto& id : service_ids) {
    const plugin::HostServiceInfo* info = plugin::FindHostService(id);
    labels.push_back(info ? info->label_zh : id);
  }
  return JoinOr(labels, "无");
}

std::string ModeLabel(const std::string& mode) {
  if (mode == plugin::kModeWorkerProcess) return "worker 进程";
  if (mode == plugin::kModeInProcess) return "进程内";
  if (mode == plugin::kModeSandbox) return "沙箱";
  return mode;
}

// QiSwitchButton form, synced with the calibrated app.cpp SwitchView
// (integration round): outlined pill 54.8x32, white track + light
// border + small ring at the right end when off, primary track when
// on, white thumb with shadow. Duplicated because app.cpp's helper
// lives in its anonymous namespace; keep the two in sync visually.
template <typename F>
View SwitchView(const PluginPageTheme& p, bool on, const std::string& label,
                F on_toggle) {
  View thumb =
      Row{}.With(Frame{.width = 26.0F, .height = 26.0F},
                 Background{Color::Rgb(255, 255, 255)},
                 Border{.color = p.divider, .width = 1.0F},
                 CornerRadius(13.0F),
                 Shadow{.color = Color::Rgb(0, 0, 0, 0.18F),
                        .offset = {0.0F, 1.0F},
                        .blur_radius = 3.0F});
  View ring = Row{}.With(
      Frame{.width = 10.0F, .height = 10.0F},
      Border{.color = p.dark ? p.muted : Color::Rgb(200, 200, 200),
             .width = 1.5F},
      CornerRadius(5.0F));
  // Fixed spacers, never Spacer(): Grow leaks to the parent row
  // and the switch expands past the card (user 2026-12-20).
  std::vector<View> cells;
  if (on) {
    cells.push_back(Row{}.With(Frame{.width = 24.8F}));
    cells.push_back(std::move(thumb));
  } else {
    cells.push_back(std::move(thumb));
    cells.push_back(Row{}.With(Frame{.width = 10.8F}));
    cells.push_back(std::move(ring));
    cells.push_back(Row{}.With(Frame{.width = 4.0F}));
  }
  return Row(std::move(cells))
      .With(Frame{.width = 54.8F, .height = 35.0F},
            Padding(EdgeInsets{0.0F, 2.0F, 0.0F, 2.0F}),
            CrossAlign(CrossAxisAlignment::Center),
            Background{on ? p.primary : p.surface},
            Border{.color = on ? p.primary : p.divider, .width = 1.0F},
            CornerRadius(17.5F), Semantics{.label = label})
      .OnClick(std::move(on_toggle));
}

template <typename F>
View PillButton(const PluginPageTheme& p, const std::string& label,
                bool primary, F on_click) {
  // Explicit width (bare Row{Text} pill stretches full row width
  // and pushes siblings off-screen) and a frame tall enough for
  // the 14sp line (text was clipped to dots, user 2026-12-20).
  float text_width = 0.0F;
  for (std::size_t i = 0; i < label.size();) {
    const unsigned char c = static_cast<unsigned char>(label[i]);
    const std::size_t len = c < 0x80 ? 1 : c < 0xE0 ? 2 : c < 0xF0 ? 3 : 4;
    text_width += len == 1 ? 8.0F : 15.0F;
    i += len;
  }
  return Row{Text(label).Style(
      Style(14.0F, primary ? p.on_primary : p.text, primary))}
      // Frame is the total box incl. padding: width must carry
      // the 32dp horizontal padding and height the 12dp vertical,
      // else the label is clipped (user 2026-12-20 screenshots).
      .With(Frame{.width = text_width + 36.0F, .height = 36.0F},
            Padding(EdgeInsets{6.0F, 16.0F, 6.0F, 16.0F}),
            CrossAlign(CrossAxisAlignment::Center),
            MainAlign(MainAxisAlignment::Center),
            Background{primary ? p.primary : p.background},
            CornerRadius(18.0F), Semantics{.label = label})
      .OnClick(std::move(on_click))
      .Key(label);
}

View Card(const PluginPageTheme& p, std::vector<View> cells,
          const std::string& key) {
  return Column(std::move(cells))
      .With(Spacing(6.0F), Padding(16.0F),
            CrossAlign(CrossAxisAlignment::Stretch), Background{p.surface},
            CornerRadius(12.0F))
      .Key(key);
}

using StatePtr = std::shared_ptr<PluginPageState>;
using Bump = std::function<void()>;

// Host effect of the builtin 中文系列管理器's declared dev_mode
// setting (2026-12-19: settings live on the settings page, provided
// by plugins; the plugin page is list + enable/disable + uninstall
// only). The sandbox reads <plugins>/dev-mode (app.cpp
// PluginDevMode, plugin_project debug run turns it on), so the
// switch displays the file and writes both the setting and the
// file, keeping the two in sync whichever side flipped it last.
bool ReadDevModeFile(const StatePtr& state) {
  std::ifstream in(state->plugins_root() + "/dev-mode");
  std::string flag;
  return static_cast<bool>(in >> flag) && flag == "1";
}

bool WriteDevModeFile(const StatePtr& state, bool on) {
  std::error_code ec;
  std::filesystem::create_directories(state->plugins_root(), ec);
  std::ofstream out(state->plugins_root() + "/dev-mode", std::ios::trunc);
  out << (on ? "1" : "0");
  return static_cast<bool>(out);
}

bool IsDevModeSetting(const plugin::InstalledPlugin& installed,
                      const std::string& key) {
  return installed.builtin && key == "dev_mode";
}

View SettingsRows(const PluginPageTheme& p, StatePtr state, Bump bump,
                  const plugin::InstalledPlugin& installed) {
  const std::string id = installed.manifest.id;
  std::string kit_settings_error;
  const plugin::PluginSettingsView view =
      installed.kit_sourced
          ? pluginkit_host::GetKitSettings(state->data_dir, id,
                                           installed.manifest,
                                           &kit_settings_error)
          : state->manager().GetSettings(id);
  std::vector<View> rows;
  if (!view.ok || view.schema.empty()) {
    // A kit settings read failure is named, not masked as
    // "no settings" (2026-12-26 audit: kit_settings_error was
    // captured and never rendered).
    rows.push_back(
        Text(kit_settings_error.empty() ? "该插件没有设置项"
                                       : kit_settings_error)
            .Style(Style(13.0F,
                         kit_settings_error.empty() ? p.muted : p.fail)));
    return Column(std::move(rows)).With(Spacing(6.0F));
  }
  for (const plugin::SettingDecl& decl : view.schema) {
    const plugin::Json* effective = view.effective.Find(decl.key);
    const std::string title =
        decl.title_zh.empty() ? decl.title : decl.title_zh;
    std::vector<View> cells;
    std::vector<View> edit_cells;
    cells.push_back(
        Column{Text(title).Style(Style(14.0F, p.text)),
               Text(decl.key + " · " + decl.type)
                   .Style(Style(11.0F, p.muted))}
            .With(Spacing(2.0F), Grow()));
    const bool dev_mode_setting = IsDevModeSetting(installed, decl.key);
    const bool kit_sourced = installed.kit_sourced;
    auto apply = [state, bump, id, key = decl.key, dev_mode_setting,
                  kit_sourced,
                  manifest = installed.manifest](plugin::Json value) {
      if (kit_sourced) {
        // Kit settings save is async (SetSettingsAsync); the
        // registry form is never written for kit-sourced plugins.
        UseApplicationTaskScope().Launch(
            [state, bump, id, key, value, manifest]() -> Task<void> {
              const std::string error = co_await pluginkit_host::
                  SetKitSetting(state->data_dir, id, manifest, key,
                                value);
              state->SetMessage(
                  error.empty() ? "设置已保存（下次启用生效）" : error,
                  !error.empty());
              state->Refresh();
              bump();
            });
        return;
      }
      std::string error;
      const bool saved = state->manager().SetSetting(id, key, value, &error);
      if (saved && dev_mode_setting &&
          !WriteDevModeFile(state, value.IsBool() && value.boolean)) {
        state->SetMessage("开发模式文件写入失败", true);
      } else if (saved && dev_mode_setting) {
        state->SetMessage(
            value.boolean
                ? "开发模式已开启：plugins/dev/<插件id>/main.t 保存即热重载"
                : "开发模式已关闭（按批准摘要运行）",
            false);
      } else if (saved) {
        state->SetMessage("设置已保存（下次启用生效）", false);
      } else {
        state->SetMessage(error, true);
      }
      state->Refresh();
      bump();
    };
    if (decl.type == "boolean" && effective) {
      const bool on = dev_mode_setting
                          ? ReadDevModeFile(state)
                          : (effective->IsBool() && effective->boolean);
      cells.push_back(SwitchView(p, on, title, [apply, on] {
        apply(plugin::Json::Bool(!on));
      }));
    } else if (decl.type == "integer" && effective) {
      // Directly editable like string settings, plus a
      // magnitude-scaled stepper (2026-12-28 anchor1228: the old
      // +-1 stepper with a non-editable value could not move
      // dex_budget_bytes 1048576 to a small value from the UI).
      // Parse/range errors are named (ParseIntegerSetting);
      // save goes through the same apply() path, so the
      // saved-not-active semantics are unchanged (registry:
      // active on next enable, builtin immediate; kit: next
      // enable -- the message and revision row say so).
      const std::int64_t value = effective->integer;
      const std::int64_t step = plugin::IntegerSettingStep(
          value, decl.has_min, decl.min_value, decl.has_max,
          decl.max_value);
      cells.push_back(PillButton(
          p, "－", false, [apply, value, step, decl] {
            apply(plugin::Json::Int(plugin::StepIntegerSetting(
                value, -step, decl.has_min, decl.min_value,
                decl.has_max, decl.max_value)));
          }));
      cells.push_back(Text(std::to_string(value))
                          .Style(Style(15.0F, p.text, true)));
      cells.push_back(PillButton(
          p, "＋", false, [apply, value, step, decl] {
            apply(plugin::Json::Int(plugin::StepIntegerSetting(
                value, step, decl.has_min, decl.min_value,
                decl.has_max, decl.max_value)));
          }));
      const std::string current = std::to_string(value);
      const std::string field_key = id + "/" + decl.key;
      auto [field_it, field_inserted] =
          state->setting_field_states.try_emplace(
              field_key, TextEditingValue::FromText(current));
      if (field_inserted) {
        state->setting_field_synced[field_key] = current;
      } else {
        const plugin::SettingFieldSync sync = plugin::SyncSettingField(
            field_it->second->text,
            state->setting_field_synced[field_key], current);
        if (sync.reset_to_current) {
          field_it->second = TextEditingValue::FromText(current);
        }
        state->setting_field_synced[field_key] = sync.synced;
      }
      auto field_value = field_it->second;
      edit_cells.push_back(
          View(TextField(field_value)
                   .Label(title)
                   .Variant(TextFieldVariant::Outlined)
                   .OnChanged(
                       [field_value](const TextEditingValue& next) {
                         field_value = next;
                       })
                   .With(Frame{.height = 40.0F}, Grow())));
      edit_cells.push_back(PillButton(
          p, "保存" + decl.key, false,
          [apply, field_value, state, bump, decl] {
            const plugin::IntegerSettingParse parsed =
                plugin::ParseIntegerSetting(
                    decl.key, field_value->text, decl.has_min,
                    decl.min_value, decl.has_max, decl.max_value);
            if (!parsed.ok) {
              state->SetMessage(parsed.error, true);
              bump();
              return;
            }
            apply(plugin::Json::Int(parsed.value));
          }));
    } else if (decl.type == "enum" && effective && !decl.options.empty()) {
      const std::string current = effective->str;
      cells.push_back(PillButton(p, current + " ›", false,
                                 [apply, decl, current] {
                                   std::size_t next = 0;
                                   for (std::size_t i = 0;
                                        i < decl.options.size(); ++i) {
                                     if (decl.options[i] == current) {
                                       next = (i + 1) % decl.options.size();
                                     }
                                   }
                                   apply(plugin::Json::String(
                                       decl.options[next]));
                                 }));
    } else if (effective) {
      // String settings edit in place: text field + explicit
      // save through the same apply() path as boolean/enum
      // (core/kit validates and stores). Display-only left
      // declared string settings (e.g. export_dir) impossible
      // to change from the UI, device-proven 2026-12-25.
      const std::string current =
          effective->IsString() ? effective->str : "";
      const std::string field_key = id + "/" + decl.key;
      auto [field_it, field_inserted] =
          state->setting_field_states.try_emplace(
              field_key, TextEditingValue::FromText(current));
      if (field_inserted) {
        state->setting_field_synced[field_key] = current;
      } else {
        // Pure decision (core/plugin_setting_field.h, host-tested):
        // clean field follows external changes and advances synced
        // after a save; in-progress typing is never clobbered.
        const plugin::SettingFieldSync sync = plugin::SyncSettingField(
            field_it->second->text,
            state->setting_field_synced[field_key], current);
        if (sync.reset_to_current) {
          field_it->second = TextEditingValue::FromText(current);
        }
        state->setting_field_synced[field_key] = sync.synced;
      }
      auto field_value = field_it->second;
      // Edit controls on their own line under the title: in-row
      // they squeezed the title column into vertical wrapping
      // (device frame 2026-12-25).
      edit_cells.push_back(
          View(TextField(field_value)
                   .Label(title)
                   .Variant(TextFieldVariant::Outlined)
                   .OnChanged(
                       [field_value](const TextEditingValue& next) {
                         field_value = next;
                       })
                   .With(Frame{.height = 40.0F}, Grow())));
      edit_cells.push_back(PillButton(
          p, "保存" + decl.key, false,
          [apply, field_value] {
            apply(plugin::Json::String(field_value->text));
          }));
    }
    if (edit_cells.empty()) {
      rows.push_back(Row(std::move(cells))
                         .With(Spacing(10.0F),
                               CrossAlign(CrossAxisAlignment::Center))
                         .Key("setting-" + id + "-" + decl.key));
    } else {
      rows.push_back(
          Column{Row(std::move(cells))
                     .With(Spacing(10.0F),
                           CrossAlign(CrossAxisAlignment::Center)),
                 Row(std::move(edit_cells))
                     .With(Spacing(10.0F),
                           CrossAlign(CrossAxisAlignment::Center))}
              .With(Spacing(6.0F),
                    CrossAlign(CrossAxisAlignment::Stretch))
              .Key("setting-" + id + "-" + decl.key));
    }
  }
  if (!kit_settings_error.empty()) {
    // Invalid stored values were replaced by defaults in the
    // view; say so by name instead of silently reverting.
    rows.push_back(Text(kit_settings_error).Style(Style(12.0F, p.fail)));
  }
  if (view.revision != view.active_revision) {
    rows.push_back(Text("设置已保存未生效，重新启用后生效")
                       .Style(Style(12.0F, p.muted)));
  }
  return Column(std::move(rows)).With(Spacing(8.0F));
}

View InstalledCard(const PluginPageTheme& p, StatePtr state, Bump bump,
                   TaskScope tasks,
                   const plugin::InstalledPlugin& installed) {
  const plugin::PluginManifest& m = installed.manifest;
  const std::string id = m.id;
  std::vector<View> cells;
  cells.push_back(
      Row{Row{}.With(Frame{.width = 3.0F, .height = 18.0F},
                     Background{p.primary}, CornerRadius(1.5F)),
          Text(m.DisplayName()).Style(Style(16.0F, p.text, true))
              .With(Grow()),
          SwitchView(
              p, installed.enabled,
              m.DisplayName() + (installed.enabled ? "禁用" : "启用"),
              [state, bump, tasks, id, enabled = installed.enabled,
               tier = installed.manifest.tier] {
                if (tier != plugin::Tier::Native) {
                  std::string error;
                  if (state->manager().SetEnabled(id, !enabled,
                                                  &error)) {
                    state->SetMessage(
                        !enabled ? "已启用（脚本档沙箱执行）" : "已禁用",
                        false);
                  } else {
                    state->SetMessage(error, true);
                  }
                  state->Refresh();
                  bump();
                  return;
                }
                // Native tier (PluginKit phase 2): registry and
                // PluginKit enable state move together. Enabling
                // first runs the idempotent legacy migration so a
                // missing/stale conversion is repaired instead of
                // enabling a declaration with no executable.
                tasks.Launch([state, bump, id, enabled]()
                                 -> Task<void> {
                  std::string error;
                  if (!enabled) {
                    std::string summary;
                    error = co_await pluginkit_host::
                        MigrateInstalledLegacy(state->data_dir,
                                               state->storage_root,
                                               &summary, id);
                  }
                  if (error.empty()) {
                    std::string catalog_error;
                    bool in_kit = false;
                    for (const auto& row : pluginkit_host::Catalog(
                             state->data_dir, &catalog_error)) {
                      in_kit = in_kit || row.id == id;
                    }
                    if (!catalog_error.empty()) {
                      error = catalog_error;
                    } else if (in_kit) {
                      error = co_await pluginkit_host::SetEnabled(
                          state->data_dir, id, !enabled);
                    } else if (!enabled) {
                      error = "原生插件未进入 PluginKit，启用拒绝：" +
                              id;
                    }
                  }
                  // Stage-4 cleanup may have removed the legacy
                  // registry entry during the migration above;
                  // then the kit state alone is the truth and
                  // there is no registry state to sync.
                  plugin::InstalledPlugin registry_entry;
                  if (error.empty() &&
                      state->manager().FindInstalled(
                          id, &registry_entry) &&
                      !state->manager().SetEnabled(id, !enabled,
                                                   &error)) {
                    // Registry refused after kit moved: move kit
                    // back so the two never silently diverge.
                    (void)co_await pluginkit_host::SetEnabled(
                        state->data_dir, id, enabled);
                  }
                  state->SetMessage(
                      error.empty()
                          ? (!enabled
                                 ? "已启用（原生档 PluginKit worker 执行）"
                                 : "已禁用")
                          : error,
                      !error.empty());
                  state->Refresh();
                  bump();
                });
              })}
          .With(Spacing(10.0F), CrossAlign(CrossAxisAlignment::Center)));
  if (!m.description.empty()) {
    cells.push_back(
        Text(m.description).Style(Style(13.0F, p.text_secondary)));
  }
  // Original meta line: 版本：x    作者：y (frame r3_dest_plugin_r3).
  cells.push_back(
      Row{Text("版本：" + m.version_name)
              .Style(Style(12.0F, p.text_secondary))
              .With(Grow()),
          Text(m.vendor_name.empty() ? "" : "作者：" + m.vendor_name)
              .Style(Style(12.0F, p.text_secondary))}
          .With(CrossAlign(CrossAxisAlignment::Center)));
  std::vector<std::string> points;
  for (const auto& decl : m.extensions) {
    const plugin::ExtensionPointInfo* info =
        plugin::FindExtensionPoint(decl.point);
    points.push_back(info ? info->label_zh : decl.point);
  }
  cells.push_back(Text("扩展点：" + JoinOr(points, "无"))
                      .Style(Style(13.0F, p.text_secondary)));
  cells.push_back(Text("已授权服务：" +
                       ServiceLabels(installed.granted_services))
                      .Style(Style(13.0F, p.text_secondary)));
  cells.push_back(
      Text("摘要 " + ShortHash(installed.payload_digest) + " · 指纹 " +
           ShortHash(installed.contract_fingerprint) +
           (installed.enabled ? " · 已启用" : " · 未启用"))
          .Style(Style(12.0F, p.muted)));
  if (m.tier == plugin::Tier::Native) {
    // Shared-slot boundary, written in design, docs and UI.
    cells.push_back(Text("原生插件在 PluginKit worker 进程运行，多个"
                         "原生插件可能共享同一进程，一包崩溃会连带"
                         "同槽全部包；worker 与宿主同 UID，只是故障"
                         "隔离，不是安全沙箱，批准即完全信任")
                        .Style(Style(12.0F, p.fail)));
  }
  if (state->confirm_uninstall_id == id) {
    auto uninstall = [state, bump, tasks, id,
                      tier = installed.manifest.tier](
                         bool delete_data) {
      if (tier != plugin::Tier::Native) {
        std::string error;
        if (state->manager().UninstallPackage(id, delete_data,
                                              &error)) {
          state->SetMessage(
              delete_data ? "已卸载并删除数据" : "已卸载（数据保留）",
              false);
        } else {
          state->SetMessage(error, true);
        }
        state->confirm_uninstall_id.clear();
        state->Refresh();
        bump();
        return;
      }
      // Native: PluginKit package first, then the registry
      // declaration and the converted staging copy.
      tasks.Launch([state, bump, id, delete_data]() -> Task<void> {
        std::string error = co_await pluginkit_host::UninstallById(
            state->data_dir, id, delete_data);
        // Stage-4 cleanup may already have removed the legacy
        // registry entry; only uninstall it when still present.
        plugin::InstalledPlugin registry_entry;
        if (error.empty() &&
            state->manager().FindInstalled(id, &registry_entry) &&
            !state->manager().UninstallPackage(id, delete_data,
                                               &error)) {
          // Kit already gone; registry entry retained by name so
          // the failure is visible and retryable.
        }
        if (error.empty()) {
          std::error_code ec;
          std::filesystem::remove_all(
              pluginkit_host::ConvertedLegacyDir(state->data_dir, id),
              ec);
          state->SetMessage(
              delete_data ? "已卸载并删除数据" : "已卸载（数据保留）",
              false);
        } else {
          state->SetMessage(error, true);
        }
        state->confirm_uninstall_id.clear();
        state->Refresh();
        bump();
      });
    };
    cells.push_back(
        Row{PillButton(p, "卸载保留数据", false,
                       [uninstall] { uninstall(false); }),
            PillButton(p, "卸载并删数据", true,
                       [uninstall] { uninstall(true); }),
            PillButton(p, "取消", false, [state, bump] {
              state->confirm_uninstall_id.clear();
              bump();
            })}
            .With(Spacing(10.0F)));
  } else {
    // Plugin page is list + enable/disable + uninstall only
    // (2026-12-19); plugin settings live on the settings page,
    // declared by each plugin (BuildPluginSettings below).
    cells.push_back(
        Row{PillButton(p, "卸载", false, [state, bump, id] {
              state->confirm_uninstall_id = id;
              bump();
            })}
            .With(Spacing(10.0F)));
  }
  return Card(p, std::move(cells), "plugin-" + id);
}


// PluginKit catalog section (migration phase 1): native-tier
// packages installed through Lib-PluginKit, merged into the same
// plugin page. Worker slots are shared: several packages may run
// in one process and a crash closes the whole slot (approval text
// says so; script/component/builtin tiers stay above).
View KitCard(const PluginPageTheme& p, StatePtr state, Bump bump,
             TaskScope tasks) {
  std::string error;
  // Legacy-converted packages render as their registry card
  // above (declaration/settings/enable sync there); this section
  // lists only PluginKit-native packages with no registry entry.
  std::vector<pluginkit_host::KitPluginRow> rows;
  // Full catalog kept for the pending-approval upgrade check
  // below: a same-id package may be installed yet render as its
  // registry card above, and importing a newer .hpk of it is
  // still an upgrade, not a fresh install.
  const std::vector<pluginkit_host::KitPluginRow> catalog =
      pluginkit_host::Catalog(state->data_dir, &error);
  for (const auto& row : catalog) {
    bool in_registry = false;
    for (const auto& installed : state->installed) {
      in_registry = in_registry || installed.manifest.id == row.id;
    }
    if (!in_registry) rows.push_back(row);
  }
  std::vector<View> cells;
  cells.push_back(
      Text("原生插件（PluginKit）").Style(Style(16.0F, p.text, true)));
  cells.push_back(
      Text("原生插件在 worker 进程运行，与宿主同 UID、可读写宿主可达"
           "的全部文件并可联网，只是故障隔离，不是安全沙箱；多个"
           "原生插件可能共享同一进程，一包崩溃会连带同槽全部包。")
          .Style(Style(12.0F, p.fail)));
  if (!error.empty()) {
    cells.push_back(Text(error).Style(Style(13.0F, p.fail)));
  } else if (rows.empty()) {
    cells.push_back(
        Text("暂无 PluginKit 原生插件，导入 .rmx 原生包安装；"
             "旧原生包转换后在上方列表管理。")
            .Style(Style(13.0F, p.muted)));
  }
  cells.push_back(Row{PillButton(p, "导入插件", true, [state, bump] {
                         state->candidates =
                             plugin::ScanImportCandidates(
                                 state->legacy_import_dir());
                         state->show_import = true;
                         bump();
                       })}
                      .With(Spacing(10.0F)));
  for (const auto& row : rows) {
    const std::string id = row.id;
    const std::string digest = row.digest;
    const bool enabled = row.enabled;
    cells.push_back(
        Row{Column{Text(id + " · " + row.version)
                       .Style(Style(14.0F, p.text)),
                   Text("摘要 " + ShortHash(digest) +
                        (enabled ? " · 已启用" : " · 未启用"))
                       .Style(Style(12.0F, p.muted))}
                .With(Spacing(2.0F), Grow()),
            SwitchView(p, enabled, id + (enabled ? "禁用" : "启用"),
                       [state, bump, tasks, id, enabled] {
                         tasks.Launch([state, bump, id, enabled]()
                                          -> Task<void> {
                           std::string err = co_await pluginkit_host::
                               SetEnabled(state->data_dir, id, !enabled);
                           state->SetMessage(
                               err.empty() ? (enabled ? "已禁用 " + id
                                                      : "已启用 " + id)
                                           : err,
                               !err.empty());
                           bump();
                         });
                       })}
            .With(Spacing(10.0F),
                  CrossAlign(CrossAxisAlignment::Center))
            .Key("kit-" + id));
    if (state->confirm_kit_uninstall_id == id) {
      // Same keep/delete choice as the registry card above;
      // delete_data reaches Uninstall's PluginDataPolicy, so
      // 保留 keeps data/settings for a later same-id install and
      // 删数据 drops both (phase-3 gap: this was hardcoded keep).
      auto uninstall = [state, bump, tasks, id, digest](
                           bool delete_data) {
        tasks.Launch([state, bump, id, digest, delete_data]()
                         -> Task<void> {
          std::string err = co_await pluginkit_host::Uninstall(
              state->data_dir, id, digest, delete_data);
          if (err.empty()) {
            // A stage-4-cleaned legacy conversion leaves its
            // staging provenance and per-plugin data behind the
            // kit package; mirror the registry-card uninstall.
            std::error_code ec;
            std::filesystem::remove_all(
                pluginkit_host::ConvertedLegacyDir(state->data_dir,
                                                   id),
                ec);
            if (delete_data && plugin::IsValidPluginId(id)) {
              std::filesystem::remove_all(
                  state->manager().data_dir(id), ec);
            }
          }
          state->confirm_kit_uninstall_id.clear();
          state->SetMessage(
              err.empty()
                  ? (delete_data ? "已卸载并删除数据 " + id
                                 : "已卸载（数据保留） " + id)
                  : err,
              !err.empty());
          bump();
        });
      };
      cells.push_back(
          Row{PillButton(p, "卸载保留数据", false,
                         [uninstall] { uninstall(false); }),
              PillButton(p, "卸载并删数据", true,
                         [uninstall] { uninstall(true); }),
              PillButton(p, "取消", false, [state, bump] {
                state->confirm_kit_uninstall_id.clear();
                bump();
              })}
              .With(Spacing(10.0F)));
    } else {
      cells.push_back(
          Row{PillButton(p, "测试调用", false,
                         [state, bump, tasks, id] {
                           tasks.Launch([state, bump, id]()
                                            -> Task<void> {
                             std::string result;
                             std::string err = co_await pluginkit_host::
                                 CallMenuAction(state->data_dir, id,
                                                "ping", "{}", &result);
                             state->SetMessage(
                                 err.empty() ? "调用结果 " + result : err,
                                 !err.empty());
                             bump();
                           });
                         }),
              PillButton(p, "卸载", false, [state, bump, id] {
                state->confirm_kit_uninstall_id = id;
                bump();
              })}
              .With(Spacing(10.0F)));
    }
  }
  if (state->has_kit_pending) {
    // Summary format is Inspect's "<id> · <version> · 摘要 <hex>".
    // Same-id routing (DecideKitInstallRoute): different version
    // is an upgrade approval; same version with a different
    // digest is an overwrite-reinstall approval (replaced in
    // place, data/settings/enable state kept); same version and
    // digest is refused by name at install. The card names the
    // route so the approval matches what will happen.
    std::string pending_id;
    std::string pending_version;
    std::string pending_digest_prefix;
    {
      const std::string& summary = state->kit_pending_summary;
      const std::string sep = " · ";
      const std::size_t first = summary.find(sep);
      const std::size_t second =
          first == std::string::npos
              ? first
              : summary.find(sep, first + sep.size());
      if (first != std::string::npos &&
          second != std::string::npos) {
        pending_id = summary.substr(0, first);
        pending_version = summary.substr(
            first + sep.size(), second - first - sep.size());
        const std::string tail = summary.substr(second + sep.size());
        const std::string digest_label = "摘要 ";
        if (tail.rfind(digest_label, 0) == 0) {
          pending_digest_prefix = tail.substr(digest_label.size());
        }
      }
    }
    std::string installed_version;
    std::string installed_digest;
    for (const auto& row : catalog) {
      if (row.id == pending_id) {
        installed_version = row.version;
        installed_digest = row.digest;
      }
    }
    const bool is_upgrade = !installed_version.empty() &&
                            installed_version != pending_version;
    const bool is_replace =
        !installed_version.empty() && !is_upgrade &&
        !pending_digest_prefix.empty() &&
        installed_digest.rfind(pending_digest_prefix, 0) != 0;
    cells.push_back(
        Text((is_upgrade ? "批准升级 PluginKit 插件？ "
                         : is_replace
                               ? "批准覆盖重装 PluginKit 插件？ "
                               : "批准安装 PluginKit 插件？ ") +
             state->kit_pending_summary +
             (is_upgrade
                  ? "（已装 " + installed_version +
                        "，升级保留数据与授权）"
                  : is_replace
                        ? "（同 id 同版本新包，覆盖重装保留数据、"
                          "设置与启用状态）"
                        : ""))
            .Style(Style(14.0F, p.text, true)));
    // Stage-4: requested services come from the package
    // declaration (resources/tiehuxer.json); the granted subset
    // is recorded with the snapshot and enforced by PluginKit.
    const pluginkit_host::PendingDeclaration pending_decl =
        pluginkit_host::GetPendingDeclaration();
    if (pending_decl.has_declaration &&
        !pending_decl.requested_services.empty()) {
      cells.push_back(Text("申请的宿主服务（可逐项关掉）")
                          .Style(Style(13.0F, p.text, true)));
      for (const std::string& service_id :
           pending_decl.requested_services) {
        const plugin::HostServiceInfo* info =
            plugin::FindHostService(service_id);
        const bool granted =
            state->grant_selection.count(service_id) > 0;
        cells.push_back(
            Row{Column{Text(info ? info->label_zh : service_id)
                           .Style(Style(14.0F, p.text)),
                       Text(info ? info->description_zh : "")
                           .Style(Style(11.0F, p.muted))}
                    .With(Spacing(2.0F), Grow()),
                SwitchView(p, granted, service_id,
                           [state, bump, service_id, granted] {
                             if (granted) {
                               state->grant_selection.erase(service_id);
                             } else {
                               state->grant_selection.insert(
                                   service_id);
                             }
                             bump();
                           })}
                .With(Spacing(10.0F),
                      CrossAlign(CrossAxisAlignment::Center))
                .Key("kit-grant-" + service_id));
      }
    }
    cells.push_back(
        Row{PillButton(p,
                       is_upgrade ? "批准并升级"
                                  : is_replace ? "批准并覆盖重装"
                                               : "批准并安装",
                       true,
                       [state, bump, tasks, is_upgrade, is_replace] {
                         const std::vector<std::string> granted(
                             state->grant_selection.begin(),
                             state->grant_selection.end());
                         tasks.Launch([state, bump, is_upgrade,
                                       is_replace,
                                       granted]() -> Task<void> {
                           std::string err = co_await pluginkit_host::
                               InstallInspected(state->data_dir,
                                                granted);
                           state->has_kit_pending = false;
                           state->show_import = false;
                           state->SetMessage(
                               err.empty()
                                   ? (is_upgrade
                                          ? "PluginKit 插件已升级"
                                            "（数据与授权保留）"
                                          : is_replace
                                                ? "PluginKit 插件已覆盖"
                                                  "重装（数据、设置与"
                                                  "启用状态保留）"
                                                : "PluginKit 插件已安装")
                                   : err,
                               !err.empty());
                           bump();
                         });
                       }),
            PillButton(p, "取消", false, [state, bump] {
              state->has_kit_pending = false;
              bump();
            })}
            .With(Spacing(10.0F)));
  }
  return Card(p, std::move(cells), "plugin-kit");
}

View PendingCard(const PluginPageTheme& p, StatePtr state, Bump bump,
                 TaskScope tasks) {
  const plugin::InspectResult& inspect = state->pending;
  std::vector<View> cells;
  if (!inspect.ok) {
    cells.push_back(
        Text("插件包未通过检查").Style(Style(16.0F, p.fail, true)));
    cells.push_back(Text(inspect.source_path)
                        .Style(Style(12.0F, p.muted)));
    for (const std::string& error : inspect.errors) {
      cells.push_back(Text("· " + error).Style(Style(13.0F, p.text)));
    }
    cells.push_back(Row{PillButton(p, "关闭", false, [state, bump] {
                          state->has_pending = false;
                          bump();
                        })}
                        .With(Spacing(10.0F)));
    return Card(p, std::move(cells), "plugin-pending-error");
  }
  const plugin::PluginManifest& m = inspect.manifest;
  cells.push_back(Text("批准安装插件？").Style(Style(16.0F, p.text, true)));
  cells.push_back(
      Text(m.DisplayName() + "（" + m.id + " · " + m.version_name +
           " · " + plugin::TierLabelZh(m.tier) + "档）")
          .Style(Style(14.0F, p.text)));
  cells.push_back(
      Text("批准绑定包摘要、档位与下方授权；字节或授权变化须重新批准。")
          .Style(Style(12.0F, p.text_secondary)));
  cells.push_back(
      Text("摘要 " + ShortHash(inspect.payload_digest) + " · 指纹 " +
           ShortHash(inspect.contract_fingerprint) + " · " +
           std::to_string(inspect.files.size()) + " 个文件")
          .Style(Style(12.0F, p.muted)));
  if (m.services.empty()) {
    cells.push_back(
        Text("未申请宿主服务").Style(Style(13.0F, p.text_secondary)));
  } else {
    cells.push_back(Text("申请的宿主服务（可逐项关掉）")
                        .Style(Style(13.0F, p.text, true)));
    for (const std::string& service_id : m.services) {
      const plugin::HostServiceInfo* info =
          plugin::FindHostService(service_id);
      const bool granted = state->grant_selection.count(service_id) > 0;
      cells.push_back(
          Row{Column{Text(info ? info->label_zh : service_id)
                         .Style(Style(14.0F, p.text)),
                     Text(info ? info->description_zh : "")
                         .Style(Style(11.0F, p.muted))}
                  .With(Spacing(2.0F), Grow()),
              SwitchView(p, granted, service_id,
                         [state, bump, service_id, granted] {
                           if (granted) {
                             state->grant_selection.erase(service_id);
                           } else {
                             state->grant_selection.insert(service_id);
                           }
                           bump();
                         })}
              .With(Spacing(10.0F),
                    CrossAlign(CrossAxisAlignment::Center))
              .Key("grant-" + service_id));
    }
  }
  if (m.tier == plugin::Tier::Native) {
    cells.push_back(Text("原生插件在 PluginKit worker 进程运行，多个"
                         "原生插件可能共享同一进程，一包崩溃会连带"
                         "同槽全部包；与宿主同 UID、可读写宿主可达的"
                         "全部文件并可联网，只是故障隔离，不是安全"
                         "沙箱。批准即完全信任；需要沙箱隔离请用"
                         "脚本档插件。旧包将自动转换为 PluginKit 包，"
                         "批准与授权按本次勾选继承。")
                        .Style(Style(12.0F, p.fail)));
  }
  cells.push_back(
      Row{PillButton(
              p, "批准并安装", true,
              [state, bump, tasks] {
                const std::vector<std::string> granted(
                    state->grant_selection.begin(),
                    state->grant_selection.end());
                if (state->pending.manifest.tier ==
                    plugin::Tier::Native) {
                  // Legacy native .rmx (PluginKit phase 2):
                  // convert + PluginKit install granting exactly
                  // the approved subset first, then the registry
                  // declaration; a registry failure rolls the
                  // kit package back. Starts disabled, as before.
                  const plugin::InspectResult pending = state->pending;
                  tasks.Launch([state, bump, pending, granted]()
                                   -> Task<void> {
                    std::string error = co_await pluginkit_host::
                        ConvertAndInstallLegacy(
                            state->data_dir, pending.source_path,
                            pending.manifest.id,
                            pending.payload_digest, granted,
                            /*enabled=*/false);
                    if (error.empty()) {
                      plugin::Approval approval;
                      auto manager = state->manager();
                      if (!manager.Approve(pending, granted, "",
                                           &approval, &error) ||
                          !manager.InstallPackage(pending, approval,
                                                  &error)) {
                        (void)co_await pluginkit_host::UninstallById(
                            state->data_dir, pending.manifest.id,
                            false);
                      }
                    }
                    if (error.empty()) {
                      state->SetMessage(
                          "已安装 " +
                              pending.manifest.DisplayName() +
                              "（未启用，原生档已转换进 PluginKit）",
                          false);
                      state->has_pending = false;
                      state->show_import = false;
                    } else {
                      state->SetMessage(error, true);
                    }
                    state->Refresh();
                    bump();
                  });
                  return;
                }
                plugin::Approval approval;
                std::string error;
                auto manager = state->manager();
                if (!manager.Approve(state->pending, granted, "",
                                     &approval, &error) ||
                    !manager.InstallPackage(state->pending, approval,
                                            &error)) {
                  state->SetMessage(error, true);
                } else {
                  state->SetMessage(
                      "已安装 " + state->pending.manifest.DisplayName() +
                          "（未启用）",
                      false);
                  state->has_pending = false;
                  state->show_import = false;
                }
                state->Refresh();
                bump();
              }),
          PillButton(p, "取消", false, [state, bump] {
            state->has_pending = false;
            bump();
          })}
          .With(Spacing(10.0F)));
  return Card(p, std::move(cells), "plugin-pending");
}

}  // namespace

void RoutePluginImport(StatePtr state, Bump bump, TaskScope tasks,
                       const std::string& path) {
  const plugin::PluginPackageClassification classified =
      plugin::ClassifyPluginPackage(path);
  switch (classified.kind) {
    case plugin::PluginPackageKind::KitBundle:
    case plugin::PluginPackageKind::KitDirectory:
      tasks.Launch([state, bump, path]() -> Task<void> {
        std::string summary;
        const std::string err = co_await pluginkit_host::Inspect(
            state->data_dir, path, &summary);
        if (err.empty()) {
          state->kit_pending_summary = summary;
          state->has_kit_pending = true;
          state->grant_selection.clear();
          for (const auto& service :
               pluginkit_host::GetPendingDeclaration()
                   .requested_services) {
            state->grant_selection.insert(service);
          }
        } else {
          state->SetMessage(err, true);
        }
        bump();
      });
      return;
    case plugin::PluginPackageKind::TieManifest:
      state->pending = state->manager().InspectPackage(path);
      state->has_pending = true;
      state->grant_selection.clear();
      for (const auto& service : state->pending.manifest.services) {
        state->grant_selection.insert(service);
      }
      bump();
      return;
    case plugin::PluginPackageKind::Ambiguous:
    case plugin::PluginPackageKind::Unknown:
      state->SetMessage("安装插件失败：" + classified.error, true);
      bump();
      return;
  }
}

namespace {

View ImportCard(const PluginPageTheme& p, StatePtr state, Bump bump,
                std::shared_ptr<FilePicker> picker, TaskScope tasks) {
  std::vector<View> cells;
  cells.push_back(Text("导入插件").Style(Style(16.0F, p.text, true)));
  cells.push_back(
      Text("选择 .rmx 插件包安装（统一后缀、按内容识别：原生/"
           "脚本/旧原生），点选后走检查与批准。旧 .hpk/.zip 与 "
           "import 目录候选仍兼容。")
          .Style(Style(12.0F, p.text_secondary)));
  if (state->candidates.empty()) {
    cells.push_back(
        Text("旧导入目录里暂无插件包候选").Style(Style(13.0F, p.muted)));
  }
  for (const std::string& candidate : state->candidates) {
    const std::string name =
        std::filesystem::path(candidate).filename().string();
    cells.push_back(
        Column{Text(name).Style(Style(14.0F, p.text)),
               Text(candidate).Style(Style(11.0F, p.muted))}
            .With(Spacing(2.0F),
                  Padding(EdgeInsets{10.0F, 12.0F, 10.0F, 12.0F}),
                  Background{p.background}, CornerRadius(8.0F),
                  Semantics{.label = "导入 " + name})
            .OnClick([state, bump, tasks, candidate] {
              RoutePluginImport(state, bump, tasks, candidate);
            })
            .Key("candidate-" + candidate));
  }
  cells.push_back(
      Row{PillButton(
              p, "选择插件包", true,
              [state, bump, picker, tasks] {
                if (!picker || !picker->CanOpenFiles()) {
                  state->SetMessage(
                      "当前环境不支持文件选择，无法安装插件包",
                      true);
                  bump();
                  return;
                }
                tasks.Launch([state, bump, picker, tasks]() -> Task<void> {
                  // extensions must stay empty for .rmx or
                  // Android falls back to */* (package_picker.h).
                  const core::PackagePickerSpec spec =
                      core::RmxPickerSpec();
                  FilePickerFilter filter{
                      .name = spec.name,
                      .extensions = spec.extensions,
                      .content_types = spec.content_types};
                  auto selected = co_await picker->OpenFileAsync(filter);
                  if (!selected) co_return;  // user dismissed
                  {
                    const std::string name = selected->Name();
                    const bool is_rmx =
                        core::HasPackageSuffix(name, spec.suffix);
                    if (!is_rmx) {
                      state->SetMessage(
                          "安装插件失败：只接受 .rmx 插件包（所选 " +
                              name + "）",
                          true);
                      bump();
                      co_return;
                    }
                  }
                  std::error_code ec;
                  std::filesystem::create_directories(state->staging_dir(),
                                                      ec);
                  const std::string dest =
                      state->staging_dir() + "/" + selected->Name();
                  if (!co_await selected->ImportToAsync(File(dest),
                                                        true)) {
                    state->SetMessage("安装插件失败：无法读取所选文件",
                                      true);
                    bump();
                    co_return;
                  }
                  RoutePluginImport(state, bump, tasks, dest);
                });
              }),
          PillButton(p, "刷新", false,
                     [state, bump] {
                       state->candidates = plugin::ScanImportCandidates(
                           state->legacy_import_dir());
                       bump();
                     }),
          PillButton(p, "关闭", false, [state, bump] {
            state->show_import = false;
            bump();
          })}
          .With(Spacing(10.0F)));
  return Card(p, std::move(cells), "plugin-import");
}

}  // namespace

std::shared_ptr<PluginPageState> MakePluginPageState(
    std::string storage_root, std::string data_dir) {
  auto state = std::make_shared<PluginPageState>();
  state->storage_root = std::move(storage_root);
  state->data_dir = std::move(data_dir);
  state->Refresh();
  return state;
}

huxerui::View BuildPluginPage(const PluginPageTheme& p,
                              std::shared_ptr<PluginPageState> state,
                              std::function<void()> bump,
                              std::shared_ptr<FilePicker> picker,
                              TaskScope tasks) {
  state->Refresh();  // registry is the truth; re-read on every build
  std::vector<View> rows;
  if (!state->message.empty()) {
    rows.push_back(Text(state->message)
                       .Style(Style(13.0F,
                                    state->message_is_error ? p.fail
                                                            : p.success)));
  }
  if (state->has_pending) {
    rows.push_back(PendingCard(p, state, bump, tasks));
  }
  if (state->show_import && !state->has_pending) {
    rows.push_back(ImportCard(p, state, bump, picker, tasks));
  }
  // Pure installed-plugin list (2026-12-19): no hardcoded cards,
  // no settings expansion, no development-mode card here. Builtin
  // plugins render from their manifest; settings are declared by
  // plugins and rendered on the settings page.
  for (const auto& installed : state->installed) {
    if (!installed.builtin) continue;
    const plugin::PluginManifest& m = installed.manifest;
    std::vector<View> cells;
    cells.push_back(
        Row{Row{}.With(Frame{.width = 3.0F, .height = 18.0F},
                       Background{p.primary}, CornerRadius(1.5F)),
            Text(m.DisplayName()).Style(Style(16.0F, p.text, true))
                .With(Grow()),
            Text("内置").Style(Style(12.0F, p.primary, true))}
            .With(Spacing(8.0F),
                  CrossAlign(CrossAxisAlignment::Center)));
    cells.push_back(
        Text(m.description).Style(Style(13.0F, p.text_secondary)));
    cells.push_back(
        Row{Text("版本：" + m.version_name)
                .Style(Style(12.0F, p.text_secondary))
                .With(Grow()),
            Text(m.vendor_name.empty() ? "" : "作者：" + m.vendor_name)
                .Style(Style(12.0F, p.text_secondary))}
            .With(CrossAlign(CrossAxisAlignment::Center)));
    // THP-13: no uninstall/delete menu item exists for builtin
    // plugins; deleted files auto-restore at startup.
    cells.push_back(Text("内置插件不可卸载/删除，文件被删自动恢复")
                        .Style(Style(12.0F, p.muted)));
    rows.push_back(Card(p, std::move(cells), "builtin-" + m.id));
  }
  for (const auto& installed : state->installed) {
    if (installed.builtin) continue;  // rendered as builtin card above
    rows.push_back(InstalledCard(p, state, bump, tasks, installed));
  }
  rows.push_back(KitCard(p, state, bump, tasks));
  return ScrollView(Column(std::move(rows))
                        .With(Spacing(10.0F), Padding(10.0F),
                              CrossAlign(CrossAxisAlignment::Stretch)))
      .With(Grow());
}

huxerui::View BuildPluginSettings(const PluginPageTheme& p,
                                  std::shared_ptr<PluginPageState> state,
                                  std::function<void()> bump,
                                  const std::string& plugin_id) {
  state->Refresh();  // registry is the truth; re-read on every build
  std::vector<View> rows;
  if (!state->message.empty()) {
    rows.push_back(Text(state->message)
                       .Style(Style(13.0F,
                                    state->message_is_error ? p.fail
                                                            : p.success)));
  }
  for (const auto& installed : state->installed) {
    if (installed.manifest.id != plugin_id) continue;
    rows.push_back(Card(p, {SettingsRows(p, state, bump, installed)},
                        "plugin-settings-" + plugin_id));
    return ScrollView(Column(std::move(rows))
                          .With(Spacing(10.0F), Padding(10.0F),
                                CrossAlign(CrossAxisAlignment::Stretch)))
        .With(Grow());
  }
  rows.push_back(Text("插件未安装：" + plugin_id)
                     .Style(Style(14.0F, p.fail)));
  return ScrollView(Column(std::move(rows))
                        .With(Spacing(10.0F), Padding(10.0F),
                              CrossAlign(CrossAxisAlignment::Stretch)))
      .With(Grow());
}

}  // namespace tiehuxer::plugin_page
