#include "editor_tabs.h"

namespace tiehuxer::core {

std::size_t EditorTabs::Open(const std::string& path, const std::string& name) {
  for (std::size_t i = 0; i < tabs_.size(); ++i) {
    if (tabs_[i].path == path) {
      active_ = i;
      return active_;
    }
  }
  tabs_.push_back(EditorTab{path, name, false});
  active_ = tabs_.size() - 1;
  return active_;
}

bool EditorTabs::Activate(std::size_t index) {
  if (index >= tabs_.size()) return false;
  active_ = index;
  return true;
}

bool EditorTabs::ActivatePath(const std::string& path) {
  for (std::size_t i = 0; i < tabs_.size(); ++i) {
    if (tabs_[i].path == path) {
      active_ = i;
      return true;
    }
  }
  return false;
}

void EditorTabs::SetDirty(const std::string& path, bool dirty) {
  for (auto& tab : tabs_) {
    if (tab.path == path) tab.dirty = dirty;
  }
}

bool EditorTabs::AnyDirty() const {
  for (const auto& tab : tabs_) {
    if (tab.dirty) return true;
  }
  return false;
}

CloseTabResult EditorTabs::Close(std::size_t index, bool force) {
  if (index >= tabs_.size()) return CloseTabResult::NotFound;
  if (tabs_[index].dirty && !force) return CloseTabResult::NeedsSavePrompt;
  tabs_.erase(tabs_.begin() + static_cast<std::ptrdiff_t>(index));
  if (tabs_.empty()) {
    active_ = 0;
  } else if (index < active_) {
    --active_;
  } else if (active_ >= tabs_.size()) {
    active_ = tabs_.size() - 1;
  }
  return CloseTabResult::Closed;
}

void EditorTabs::Clear() {
  tabs_.clear();
  active_ = 0;
}

namespace {
bool AtOrBelow(const std::string& path, const std::string& prefix) {
  return path == prefix ||
         (path.size() > prefix.size() &&
          path.compare(0, prefix.size(), prefix) == 0 &&
          path[prefix.size()] == '/');
}
}  // namespace

void EditorTabs::RenamePathPrefix(const std::string& old_prefix,
                                  const std::string& new_prefix,
                                  const std::string& new_name) {
  for (auto& tab : tabs_) {
    if (AtOrBelow(tab.path, old_prefix)) {
      if (tab.path == old_prefix) tab.name = new_name;
      tab.path = new_prefix + tab.path.substr(old_prefix.size());
    }
  }
}

std::size_t EditorTabs::RemovePathPrefix(const std::string& prefix) {
  std::size_t removed = 0;
  for (std::size_t i = tabs_.size(); i-- > 0;) {
    if (AtOrBelow(tabs_[i].path, prefix)) {
      Close(i, true);
      ++removed;
    }
  }
  return removed;
}

bool EditorTabs::AnyDirtyUnder(const std::string& prefix) const {
  for (const auto& tab : tabs_) {
    if (tab.dirty && AtOrBelow(tab.path, prefix)) return true;
  }
  return false;
}

}  // namespace tiehuxer::core
