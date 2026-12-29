#pragma once

#include <cstddef>
#include <string>
#include <vector>

namespace tiehuxer::core {

/// One open editor tab. The document text itself lives in the
/// Lib-CodeEditor Document handle held by the UI layer; this core type
/// only tracks identity and unsaved state so tab policy is host-testable.
struct EditorTab {
  std::string path;  // absolute file path, tab identity
  std::string name;  // display name
  bool dirty = false;
  bool operator==(const EditorTab&) const = default;
};

enum class CloseTabResult {
  Closed,           // tab removed
  NeedsSavePrompt,  // dirty tab, caller must ask before force close
  NotFound,
};

/// Multi-tab policy for the editor page: opening an already-open file
/// activates its tab instead of duplicating it; closing the active tab
/// activates a neighbour; dirty tabs refuse plain close.
class EditorTabs {
 public:
  const std::vector<EditorTab>& tabs() const { return tabs_; }
  std::size_t active_index() const { return active_; }
  const EditorTab* active() const {
    return tabs_.empty() ? nullptr : &tabs_[active_];
  }
  bool empty() const { return tabs_.empty(); }

  /// Opens (or activates) a tab. Returns the active index.
  std::size_t Open(const std::string& path, const std::string& name);
  bool Activate(std::size_t index);
  bool ActivatePath(const std::string& path);
  void SetDirty(const std::string& path, bool dirty);
  bool AnyDirty() const;

  /// Closes a tab. Dirty tabs return NeedsSavePrompt unless force.
  CloseTabResult Close(std::size_t index, bool force = false);
  void Clear();

  /// Rewrites tab paths at/below old_prefix after a file or directory
  /// rename; the renamed entry itself also gets new_name as display name.
  void RenamePathPrefix(const std::string& old_prefix,
                        const std::string& new_prefix,
                        const std::string& new_name);
  /// Force-closes tabs at/below prefix (file deleted on disk). Returns
  /// how many tabs were removed; caller confirms dirty loss beforehand.
  std::size_t RemovePathPrefix(const std::string& prefix);
  bool AnyDirtyUnder(const std::string& prefix) const;

 private:
  std::vector<EditorTab> tabs_;
  std::size_t active_ = 0;
};

}  // namespace tiehuxer::core
