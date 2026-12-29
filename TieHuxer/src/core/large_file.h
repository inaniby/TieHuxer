#pragma once

// Large-file policy shared by the editor host (app.cpp OpenFile) and
// the SweetLine decoration provider. Pure logic, host-tested in
// tests/core_tests.cpp.
//
// Why: opening a 1,000,000-line / 31,777,792-byte .t on device timed
// out at 180 s (native heap 284 MB). Host stage timings (-O2, same
// file) for the old path: ReadFile ~0.45 s + ce::Document(content)
// copy ~0.73 s on the UI thread, then snapshot.GetText() +
// sl::Document(full text) ~0.75 s / +101 MB RSS and a full-document
// indent-guide scan for folds ~0.89 s on the decoration worker; a
// jump-scroll to line 500k made SweetLine analyze 500k lines
// (10.1 s, +400 MB) because its syntax state propagates from line 0,
// and each incremental edit cost ~0.20 s (patch rebuilds line
// metrics from the edit line to EOF). The device build is Debug
// (-O0), which multiplies all of it.
//
// Policy:
// - Files at/above kLargeFileBytes open through
//   ce::Document::FromFile (mmap, no ReadFile, no text copies).
//   Save must then replace the file by rename, never truncate in
//   place under the live mapping (see SaveTab in app.cpp).
// - Documents above the windowed thresholds get decorations from a
//   bounded line window around the requested range instead of a
//   full-text SweetLine document: no full folds scan, edits patch
//   only the window, jump-scrolls rebuild the window.

#include <algorithm>
#include <cstddef>

namespace tiehuxer::core {

// OpenFile: at/above this size, prefer the mmap FromFile path.
inline constexpr std::size_t kLargeFileBytes = 1U << 20;  // 1 MiB

// Decoration provider: above either bound, analyze a line window
// instead of the full document. 20k lines of SweetLine state is
// ~2 MB and a ~20 ms full folds scan on host; beyond that the
// full-document costs above dominate.
inline constexpr std::size_t kWindowedDocumentLines = 20000;
inline constexpr std::size_t kWindowedDocumentBytes = 2U << 20;  // 2 MiB

// Lines of SweetLine document kept around the requested range.
// The requested (overscan) range is a few hundred lines at most;
// 1024 leaves scroll headroom so ordinary scrolling does not
// rebuild the window, while a rebuild stays ~3 ms on host.
inline constexpr std::size_t kDecorationWindowLines = 1024;

// A window whose text is larger than this (e.g. one gigantic line)
// is not analyzed at all: no highlight beats a hung worker.
inline constexpr std::size_t kDecorationWindowMaxBytes = 8U << 20;

inline bool IsLargeFileBytes(std::size_t bytes) {
  return bytes >= kLargeFileBytes;
}

inline bool IsWindowedDocument(std::size_t lines, std::size_t bytes) {
  return lines > kWindowedDocumentLines || bytes > kWindowedDocumentBytes;
}

// Half-open line range [start, end).
struct LineWindow {
  std::size_t start = 0;
  std::size_t end = 0;

  bool Contains(std::size_t range_start, std::size_t range_end) const {
    return range_start >= start && range_end <= end;
  }
  std::size_t size() const { return end > start ? end - start : 0; }
};

// Window of at most window_lines lines containing the requested
// half-open range [requested_start, requested_end), centered when
// there is slack and clamped to [0, total_lines). If the requested
// range is larger than the window, the window starts at
// requested_start (the visible range sits at its head).
inline LineWindow DecorationWindow(std::size_t requested_start,
                                   std::size_t requested_end,
                                   std::size_t total_lines,
                                   std::size_t window_lines =
                                       kDecorationWindowLines) {
  if (total_lines == 0 || window_lines == 0) return {0, 0};
  requested_start = std::min(requested_start, total_lines);
  requested_end = std::clamp(requested_end, requested_start, total_lines);
  if (total_lines <= window_lines) return {0, total_lines};
  const std::size_t requested = requested_end - requested_start;
  std::size_t start = requested_start;
  if (requested < window_lines) {
    const std::size_t margin = (window_lines - requested) / 2;
    start = requested_start > margin ? requested_start - margin : 0;
  }
  start = std::min(start, total_lines - window_lines);
  if (requested <= window_lines && requested_end > start + window_lines) {
    start = requested_end - window_lines;
  }
  return {start, start + window_lines};
}

}  // namespace tiehuxer::core
