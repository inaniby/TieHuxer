#include "editor_theme.h"

#include <cctype>
#include <cstdio>
#include <cstdlib>

namespace tiehuxer::core {
namespace {

// Values decoded from the original editor-light/dark.ref files; the
// same table the 编辑器主题 page listed read-only before UI-039.
const std::vector<EditorColorSlot>& Slots() {
  // Grouped by .ref section (UI-037): general keys first, then
  // basic syntax keys, in .ref order within each group.
  static const std::vector<EditorColorSlot> kSlots = {
      {"background", "背景", "#FFFFFF", "#262626", "general"},
      {"text", "文本", "#24292E", "#C8C8C8", "general"},
      {"line_number", "行号", "#BEC0C1", "#535353", "general"},
      {"divider", "分隔线", "#DDDDDD", "#535353", "general"},
      {"selection", "选区", "#2D3F51B5", "#2196F3", "general"},
      {"completion", "补全窗", "#F7F8F9", "#222222", "general"},
      {"error", "错误", "#FD0100", "#FD0100", "general"},
      {"warning", "警告", "#FFB306", "#FFC561", "general"},
      {"keyword", "关键字", "#DE3A49", "#569CD6", "basic"},
      {"comment", "注释", "#3F7F5F", "#60AE6F", "basic"},
      {"literal", "字面量", "#336699", "#D9D9D9", "basic"},
      {"string", "字符串", "#336699", "#BD63C5", "basic"},
      {"operator", "运算符", "#24292E", "#D69D85", "basic"},
      {"variable", "变量", "#24292E", "#9B9BC8", "basic"},
      {"function", "函数", "#6F42C1", "#9CDCFE", "basic"},
      {"class", "类", "#005CC5", "#4EC9B0", "basic"},
  };
  return kSlots;
}

int HexDigit(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  return -1;
}

std::string Trim(const std::string& text) {
  std::size_t begin = 0;
  std::size_t end = text.size();
  while (begin < end &&
         std::isspace(static_cast<unsigned char>(text[begin]))) {
    ++begin;
  }
  while (end > begin &&
         std::isspace(static_cast<unsigned char>(text[end - 1]))) {
    --end;
  }
  return text.substr(begin, end - begin);
}

}  // namespace

const std::vector<EditorColorSlot>& EditorColorSlots() { return Slots(); }

const std::vector<EditorColorGroup>& EditorColorGroups() {
  static const std::vector<EditorColorGroup> kGroups = {
      {"general", "通用"},
      {"basic", "基础"},
  };
  return kGroups;
}

const EditorColorSlot* FindEditorColorSlot(const std::string& id) {
  for (const EditorColorSlot& slot : Slots()) {
    if (id == slot.id) return &slot;
  }
  return nullptr;
}

std::string EditorColorHex(
    const std::map<std::string, std::string>& overrides,
    const std::string& id, bool dark) {
  const EditorColorSlot* slot = FindEditorColorSlot(id);
  if (!slot) return {};
  const auto it = overrides.find(id);
  std::uint32_t argb = 0;
  if (it != overrides.end() && ParseHexColor(it->second, &argb)) {
    return FormatHexColor(argb);
  }
  return dark ? slot->dark : slot->light;
}

bool ParseHexColor(const std::string& text, std::uint32_t* argb) {
  std::string body = Trim(text);
  if (!body.empty() && body[0] == '#') body.erase(body.begin());
  if (body.size() != 3 && body.size() != 6 && body.size() != 8) {
    return false;
  }
  std::uint32_t value = 0;
  for (char c : body) {
    const int digit = HexDigit(c);
    if (digit < 0) return false;
    value = (value << 4) | static_cast<std::uint32_t>(digit);
  }
  if (body.size() == 3) {
    const std::uint32_t r = (value >> 8) & 0xF;
    const std::uint32_t g = (value >> 4) & 0xF;
    const std::uint32_t b = value & 0xF;
    value = (r << 20) | (r << 16) | (g << 12) | (g << 8) | (b << 4) | b;
  }
  if (body.size() != 8) value |= 0xFF000000u;
  if (argb) *argb = value;
  return true;
}

std::string FormatHexColor(std::uint32_t argb) {
  char buffer[16];
  std::snprintf(buffer, sizeof(buffer), "#%08X", argb);
  return buffer;
}

bool ParseLineSpacing(const std::string& text, float* value) {
  const std::string body = Trim(text);
  if (body.empty()) return false;
  char* end = nullptr;
  const double parsed = std::strtod(body.c_str(), &end);
  if (end == body.c_str() || *end != '\0') return false;
  if (parsed < 0.5 || parsed > 3.0) return false;
  if (value) *value = static_cast<float>(parsed);
  return true;
}

std::string FormatLineSpacing(float value) {
  char buffer[16];
  if (value == static_cast<int>(value)) {
    std::snprintf(buffer, sizeof(buffer), "%d", static_cast<int>(value));
  } else {
    std::snprintf(buffer, sizeof(buffer), "%.1f",
                  static_cast<double>(value));
  }
  return buffer;
}

}  // namespace tiehuxer::core
