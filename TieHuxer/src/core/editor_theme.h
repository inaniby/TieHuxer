#pragma once

// Editor theme color slots + value parsing (UI-038/039, 2026-12-18).
// Pure C++, host-tested by tests/core_tests.cpp. The slot table is the
// 编辑器主题 page color list: Chinese name + the original .ref default
// per brightness (resources/raw/themes/editor-{light,dark}.ref).
// User overrides persist in Settings::editor_colors keyed by slot id
// ("#AARRGGBB"); an absent key means the .ref default. The 取色弹窗
// (dialog_editor_color_adjust, SD-38) edits one slot; the editor
// theme builder in app.cpp maps slot ids onto Lib-CodeEditor fields.

#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace tiehuxer::core {

struct EditorColorSlot {
  const char* id;     // stable ASCII key for settings persistence
  const char* name;   // 编辑器主题 page row name
  const char* light;  // .ref default, light theme ("#RRGGBB"/"#AARRGGBB")
  const char* dark;   // .ref default, dark theme
  // ExpandableListView group (UI-037): the .ref section the slot's
  // key lives in ("general" / "basic"). The original group titles
  // were not captured; titles below are the section names rendered
  // in Chinese, registered as a deviation in UI-ALIGN-AUDIT.
  const char* group;
};

struct EditorColorGroup {
  const char* id;    // matches EditorColorSlot::group
  const char* name;  // group row title
};

const std::vector<EditorColorGroup>& EditorColorGroups();

const std::vector<EditorColorSlot>& EditorColorSlots();
const EditorColorSlot* FindEditorColorSlot(const std::string& id);

/// Effective hex for a slot: user override when present and valid,
/// else the .ref default for the brightness. "" for an unknown id.
std::string EditorColorHex(const std::map<std::string, std::string>& overrides,
                           const std::string& id, bool dark);

/// Parses "#RGB" / "#RRGGBB" / "#AARRGGBB" (leading '#' optional,
/// case-insensitive) into ARGB. False on anything else.
bool ParseHexColor(const std::string& text, std::uint32_t* argb);

/// Canonical "#AARRGGBB" (uppercase) for persistence/display.
std::string FormatHexColor(std::uint32_t argb);

/// 行距 input (dialog_title_input_linespacing「输入行距」): a plain
/// decimal multiplier in [0.5, 3.0]. Rejects empty/non-numeric/
/// trailing junk instead of silently clamping typed input.
bool ParseLineSpacing(const std::string& text, float* value);

/// 行距 row value format: "1" for integral, else one decimal ("1.2"),
/// matching the original row (SD-36), never "1.0".
std::string FormatLineSpacing(float value);

}  // namespace tiehuxer::core
