#pragma once

#include <chrono>
#include <cstdint>
#include <utility>
#include <memory>
#include <string>
#include <vector>

#include <huxerui/codeeditor.h>

#include "../core/completion.h"
#include "../core/plugin_extension.h"

namespace tiehuxer::editor {

// Local .t completion through the plugin extension registry
// (PLUGIN-INTERFACES §8/§15): the host builtin .t table registers as
// a builtin CompletionSource and enabled plugins' static manifest
// symbols merge in through the same CompletionRegistry::QueryAll.
// Without a registry (host tests / before storage resolves) it falls
// back to the builtin table alone. Symbols declared in the current
// project's enabled 绳包 sources merge in as well (绳包 completion
// association, user 2026-12-19 -- the same rule for 安卓/网页/Linux
// basic libraries and the plugin SDK). Dynamic engine completion
// (SDK v3) merges through the same registry, 300ms deadline.
//
// Incremental caches (editor-perf audit P1, 2026-12-25): neither
// CompletionContext nor Document exposes a text revision (only
// DecorationContext does), and Document::CreateSnapshot() mints a
// fresh shared_ptr per capture, so snapshot identity cannot detect
// "unchanged" either. The file side therefore gates the full-text
// copy on a cheap fingerprint (byte length + line count + sampled
// lines + caret line, read via GetLineText) and gates the index
// rebuild on the extracted symbols actually changing; the 绳包 side
// gates its recursive source-tree scan on a cheap stamp (registry
// stat + directory mtimes) with a periodic deep-scan backstop.
// All state is touched only on the provider's existing call path
// (before any co_await), same threading as before -- no locks added.
class TieCompletionProvider final
    : public huxerui::codeeditor::CompletionProvider {
 public:
  // Registry snapshot rebuilt by the host when plugin enable state
  // changes; swapping the shared_ptr is the whole update protocol.
  void SetRegistry(
      std::shared_ptr<const core::plugin::CompletionRegistry> registry) {
    registry_ = std::move(registry);
  }
  // Current project whose enabled 绳包 sources feed completion;
  // empty clears the association. Scanning is lazy and cached
  // (cheap stamp checked at most every couple of seconds, deep
  // source-tree scan only on stamp change or the backstop
  // interval), so switching projects or enabling a 绳包 is picked
  // up without a restart.
  void SetProjectPath(std::string project_path) {
    if (project_path != project_path_) {
      project_path_ = std::move(project_path);
      rope_cache_.clear();
      rope_stamp_.clear();
      rope_cheap_stamp_.clear();
      rope_lib_names_.clear();
      rope_checked_ = {};
      rope_deep_checked_ = {};
    }
  }
  // Active document handle (O(1) copy); its text is read only on a
  // completion request whose fingerprint differs from the indexed
  // one, so typing stays millisecond-class. Re-setting the same
  // handle+path (the host does this on rebuilds) keeps the cache;
  // a different document invalidates the fingerprint so its symbols
  // are re-extracted on the next request.
  void SetDocument(huxerui::codeeditor::Document document,
                   std::string path) {
    if (!(document == document_) || path != document_path_) {
      document_fingerprint_valid_ = false;
    }
    document_ = std::move(document);
    document_path_ = std::move(path);
    has_document_ = true;
  }
  void ClearDocument() {
    document_ = huxerui::codeeditor::Document{};
    document_path_.clear();
    document_fingerprint_valid_ = false;
    has_document_ = false;
  }
  bool IsTriggerCharacter(std::string_view character) const override;
  huxerui::Task<huxerui::codeeditor::CompletionResult> ProvideCompletions(
      huxerui::codeeditor::CompletionContext context) override;

 private:
  // Enabled-绳包 symbols for project_path_, rescanned when the deep
  // stamp (disabled-state + source tree sizes/mtimes) changes; the
  // deep stamp itself is recomputed only when the cheap stamp
  // (registry + directory mtimes) moves or the backstop interval
  // elapses.
  const std::vector<core::CompletionCandidate>& RopeCandidates();

  std::shared_ptr<const core::plugin::CompletionRegistry> registry_;
  std::string project_path_;
  std::vector<core::CompletionCandidate> rope_cache_;
  std::string rope_stamp_;
  std::string rope_cheap_stamp_;
  // Enabled+present 绳包 names from the last deep scan; the cheap
  // stamp stats their directories without re-listing the project.
  std::vector<std::string> rope_lib_names_;
  huxerui::codeeditor::Document document_;
  std::string document_path_;
  bool has_document_ = false;
  std::uint64_t document_fingerprint_ = 0;
  bool document_fingerprint_valid_ = false;
  std::vector<core::CompletionCandidate> file_cache_;
  std::vector<std::pair<int, std::string>> class_spans_;
  // Bumped only when file_cache_/class_spans_ actually change, so
  // typing inside a method body (symbols unchanged) does not
  // rebuild the index (which copies every 绳包 candidate) per
  // keystroke.
  std::uint64_t file_version_ = 0;
  core::TieCompletionIndex index_;
  std::string index_rope_stamp_;
  std::uint64_t index_file_version_ = ~0ULL;
  std::chrono::steady_clock::time_point rope_checked_{};
  std::chrono::steady_clock::time_point rope_deep_checked_{};
};

}  // namespace tiehuxer::editor
