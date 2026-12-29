#pragma once

// TieHuxer plugin page (THP-P0): real installed-plugin list replacing
// the five placeholder cards. Kept in its own file so app.cpp only
// needs the small wiring below; all logic lives in src/core/plugin_*
// and is host-tested there. This file is UI only.
//
// Integration into app.cpp (for the integration round, ~6 lines):
//   1. #include "plugin_page.h"  (with the other local includes)
//   2. Model gains:  std::shared_ptr<plugin_page::PluginPageState>
//      plugin_page;   (namespace alias: namespace plugin_page =
//      tiehuxer::plugin_page; next to the core/editor aliases)
//   3. In ResolveStorage(), after storage_root is settled:
//      m.plugin_page =
//          plugin_page::MakePluginPageState(m.storage_root);
//   4. Replace the Page::Plugins branch body (the PluginCard array
//      and its rows) with the BackBar push kept as-is, then:
//      body.push_back(plugin_page::BuildPluginPage(
//          plugin_page::PluginPageTheme{
//              .background = p.background, .surface = p.surface,
//              .text = p.text, .text_secondary = p.text_secondary,
//              .muted = p.muted, .primary = p.primary,
//              .on_primary = p.on_primary, .divider = p.divider,
//              .success = p.success, .fail = p.fail, .dark = p.dark},
//          model->plugin_page, bump));
//      BuildPluginPage returns a Grow() column; the page column in
//      RootScreen already stretches, same as the old ScrollView.
//   Status messages are shown inline on the page (state->message);
//   no Model::status wiring is required.
//
// Import flow mirrors project ZIP import: packages (directory with
// META-INF/program.json, or .rmx/.zip bundle) dropped into
// <storage_root>/import are listed as candidates; tapping one runs
// inspect, then an approval card (digest/fingerprint/tier/granted
// services, DESIGN §2 不变式 2) before install. P0 has no execution
// layer and the page says so; enabling only records intent after
// activate-time verification.

#include <huxerui/huxerui.h>

#include <functional>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

#include "core/plugin_core.h"
#include "pluginkit_host.h"

namespace tiehuxer::plugin_page {

// Theme values copied from app.cpp's Palette at the call site, so
// this file does not depend on app.cpp's anonymous namespace.
struct PluginPageTheme {
  huxerui::Color background;
  huxerui::Color surface;
  huxerui::Color text;
  huxerui::Color text_secondary;
  huxerui::Color muted;
  huxerui::Color primary;
  huxerui::Color on_primary;
  huxerui::Color divider;
  huxerui::Color success;
  huxerui::Color fail;
  bool dark = false;
};

struct PluginPageState {
  std::string storage_root;
  // App-private data dir: PluginKit profile lives here (phase 1).
  std::string data_dir;
  // PluginKit (.hpk) approval held between inspect and install.
  bool has_kit_pending = false;
  std::string kit_pending_summary;
  std::vector<core::plugin::InstalledPlugin> installed;
  std::string message;
  bool message_is_error = false;
  // Import / approval flow.
  bool show_import = false;
  std::vector<std::string> candidates;
  bool has_pending = false;
  core::plugin::InspectResult pending;
  std::set<std::string> grant_selection;
  // Per-plugin UI state.
  std::string confirm_uninstall_id;
  // Kit-card row awaiting the keep/delete-data uninstall choice
  // (PluginKit-native packages have no registry entry, so this is
  // separate from confirm_uninstall_id above).
  std::string confirm_kit_uninstall_id;
  // String-setting edit fields, keyed plugin_id + "/" + key;
  // synced tracks the last effective value pushed into the
  // field so an external change refreshes a clean field but
  // never clobbers in-progress typing.
  std::map<std::string, huxerui::State<huxerui::TextEditingValue>>
      setting_field_states;
  std::map<std::string, std::string> setting_field_synced;

  std::string plugins_root() const { return storage_root + "/plugins"; }
  // Picker staging (Cache form); legacy import/ is compat-scan only.
  std::string staging_dir() const {
    return storage_root + "/Cache/import-staging";
  }
  std::string legacy_import_dir() const { return storage_root + "/import"; }
  core::plugin::PluginManager manager() const {
    return core::plugin::PluginManager(storage_root);
  }
  // Stage-4: effective list (registry + PluginKit catalog);
  // kit-sourced declarations/settings/grants survive legacy
  // registry cleanup and new .hpk declarations render here.
  void Refresh() {
    installed = pluginkit_host::EffectiveInstalled(data_dir,
                                                   storage_root,
                                                   nullptr);
  }
  void SetMessage(std::string text, bool is_error) {
    message = std::move(text);
    message_is_error = is_error;
  }
};

std::shared_ptr<PluginPageState> MakePluginPageState(
    std::string storage_root, std::string data_dir = "");

// Builds the plugin page body (below the BackBar). bump() must
// trigger a RootScreen rebuild, same contract as other pages.
// picker/tasks (UI-022 安装插件）: system file picker for a
// .rmx/.zip package, copied into the import dir then inspected
// through the same approval flow as dropped candidates.
// Unified .rmx import routing (2026-12-25): classify by content
// (bundle.json = PluginKit native, META-INF/program.json = Tie
// manifest script/legacy-native) and open the matching approval
// flow. Suffix never decides; ambiguous/unknown forms are named
// errors on the page. Used by the import card, the file picker
// and the .rmx file association in app.cpp.
void RoutePluginImport(std::shared_ptr<PluginPageState> state,
                       std::function<void()> bump,
                       huxerui::TaskScope tasks,
                       const std::string& path);

huxerui::View BuildPluginPage(
    const PluginPageTheme& theme, std::shared_ptr<PluginPageState> state,
    std::function<void()> bump,
    std::shared_ptr<huxerui::FilePicker> picker = nullptr,
    huxerui::TaskScope tasks = {});

// One plugin's declared settings (manifest settings schema), for the
// settings page (2026-12-19: plugin settings are provided by
// plugins on the settings page; the plugin page itself is list +
// enable/disable + uninstall only). The builtin 中文系列管理器's
// dev_mode switch additionally syncs <plugins>/dev-mode.
huxerui::View BuildPluginSettings(const PluginPageTheme& theme,
                                  std::shared_ptr<PluginPageState> state,
                                  std::function<void()> bump,
                                  const std::string& plugin_id);

}  // namespace tiehuxer::plugin_page
