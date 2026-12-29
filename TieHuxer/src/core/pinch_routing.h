#pragma once

// Two-finger pinch font zoom routing (user 2026-12-19: editor pinch
// missing; terminal pinch already worked via the Java bridge).
// HuxerUI 0.8.0 Android touch collapses multi-touch to one pointer,
// so MainActivity.dispatchTouchEvent intercepts 2-pointer events and
// forwards incremental scale + pinch-centre Y fraction; the host
// decides once, at pinch start, whether the gesture zooms the
// terminal font or the editor font. Pure logic, host-tested.

#include <algorithm>

namespace tiehuxer::core {

enum class PinchTarget { None, Editor, Terminal, Drawn };

inline float ClampPinchFont(float size) {
  return std::clamp(size, 8.0F, 32.0F);
}

// center_y_fraction / panel_top_fraction are 0..1 of window height.
// The bottom panel (构建/日志/终端) occupies [panel_top, 1]; only its
// terminal tab zooms the terminal, other tabs fall through to the
// editor above/behind it.
inline PinchTarget DecidePinchTarget(bool page_is_terminal,
                                     bool page_is_editor,
                                     bool panel_terminal_open,
                                     float center_y_fraction,
                                     float panel_top_fraction,
                                     bool page_is_drawn = false) {
  // Drawn-component designer canvas: pinch zooms/pans the
  // canvas view (the Java bridge consumes 2-pointer events,
  // so the page's own Pointer tracking never sees two
  // fingers on device -- user 2026-12-27 pinch did nothing).
  if (page_is_drawn) return PinchTarget::Drawn;
  if (page_is_terminal) return PinchTarget::Terminal;
  if (!page_is_editor) return PinchTarget::None;
  if (panel_terminal_open && center_y_fraction >= panel_top_fraction) {
    return PinchTarget::Terminal;
  }
  return PinchTarget::Editor;
}

}  // namespace tiehuxer::core
