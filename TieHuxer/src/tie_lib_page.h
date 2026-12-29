#pragma once

// TieHuxer 绳包管理 page （任务线4): installed 绳包 list, install a
// picked .tlb, uninstall, and per-project reference enable/disable.
// Kept in its own file (same pattern as plugin_page) so app.cpp only
// needs the small wiring below; all logic lives in src/core/tie_lib.*
// and is host-tested there. This file is UI only. Format/management
// evidence: research/TIE-LIB-TLB.md.
//
// Integration into app.cpp (all edits are marked 绳包管理）:
//   1. #include "tie_lib_page.h" + namespace alias tie_lib_page.
//   2. Page::TieLibs + PageName entry.
//   3. Model gains tie_lib_page state + lib_return_page.
//   4. ResolveStorage() creates the state; the page branch syncs the
//      current project into it and pushes BackBar + BuildTieLibPage.
//   5. Editor dots menu: tiehuxer.builtin/manage-lib opens the page
//      (install card included; 安装绳包 entry merged 2026-12-20).
//   6. System back from TieLibs returns to lib_return_page and
//      refreshes the editor file tree (link/unlink changed 绳包/).
//
// Install entry mirrors the original 选择绳包： the system FilePicker
// (filter .tlb) imports the picked file into <storage_root>/import,
// then inspect -> conflict card （覆盖安装/更名安装） -> install.
// .tlb files already dropped into import/ are listed as candidates,
// same fallback as plugin import.

#include <huxerui/huxerui.h>

#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "core/tie_lib.h"

namespace tiehuxer::tie_lib_page {

// Theme values copied from app.cpp's Palette at the call site, so
// this file does not depend on app.cpp's anonymous namespace.
struct TieLibPageTheme {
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

struct TieLibPageState {
  std::string storage_root;
  std::string payload_root;  // <data_dir>/compiler (HUI official copy)
  std::string project_path;  // current project ("" when none open)
  std::string project_name;
  std::vector<core::InstalledTieLib> installed;
  std::vector<core::ProjectTieLibRef> refs;
  std::string message;
  bool message_is_error = false;
  // Install flow.
  bool show_install = false;
  std::vector<std::string> candidates;
  bool has_pending = false;
  std::string pending_path;
  core::TieLibManager::InspectResult pending;
  // Per-lib UI state.
  std::string confirm_uninstall;
  std::string confirm_unlink;
  // 制作绳包 form (UI-062, 输入绳包信息）: packs the current project.
  bool show_make = false;

  core::TieLibManager manager() const {
    return core::TieLibManager(storage_root);
  }
  void Refresh() {
    installed = manager().ListInstalled();
    refs = project_path.empty()
               ? std::vector<core::ProjectTieLibRef>{}
               : core::ListProjectTieLibs(project_path);
  }
  void SetMessage(std::string text, bool is_error) {
    message = std::move(text);
    message_is_error = is_error;
  }
  const core::ProjectTieLibRef* FindRef(const std::string& name) const {
    for (const auto& ref : refs) {
      if (ref.name == name) return &ref;
    }
    return nullptr;
  }
};

std::shared_ptr<TieLibPageState> MakeTieLibPageState(
    std::string storage_root);

// Builds the 绳包管理 page body (below the BackBar). bump() must
// trigger a RootScreen rebuild, same contract as other pages. Called
// during composition: acquires the FilePicker service and task scope
// for the 选择绳包 entry.
[[huxerui::composable]]
huxerui::View BuildTieLibPage(const TieLibPageTheme& theme,
                              std::shared_ptr<TieLibPageState> state,
                              std::function<void()> bump);

}  // namespace tiehuxer::tie_lib_page
