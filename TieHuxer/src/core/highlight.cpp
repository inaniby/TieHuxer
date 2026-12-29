#include "highlight.h"

#include <unordered_set>

namespace tiehuxer::core {
namespace {

const std::unordered_set<std::string>& Keywords() {
  static const std::unordered_set<std::string> kKeywords = {
      "类", "方法", "事件", "结束", "如果", "否则", "循环", "变量", "常量",
      "返回", "继承", "接口", "实现", "公开", "私有", "受保护", "静态",
      "异步", "等待", "真", "假", "空", "新建", "本对象", "父对象", "导入",
      "包", "枚举", "结构", "属性", "构造", "析构", "尝试", "捕获", "抛出",
      "切换", "情况", "默认", "跳出", "继续", "对于", "当", "并且", "或者",
      "非", "为", "在", "到", "从", "是", "不是", "定义", "声明", "外部",
      "只读", "重写", "虚拟", "抽象", "最终", "泛型", "类型", "对象",
  };
  return kKeywords;
}

bool IsAsciiIdentStart(unsigned char c) {
  return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '_';
}
bool IsAsciiIdent(unsigned char c) {
  return IsAsciiIdentStart(c) || (c >= '0' && c <= '9');
}

// Length of the UTF-8 sequence starting at i, or 1 if invalid.
std::size_t Utf8Len(const std::string& s, std::size_t i) {
  const auto c = static_cast<unsigned char>(s[i]);
  std::size_t len = 1;
  if ((c & 0xE0) == 0xC0) len = 2;
  else if ((c & 0xF0) == 0xE0) len = 3;
  else if ((c & 0xF8) == 0xF0) len = 4;
  if (i + len > s.size()) return 1;
  return len;
}

bool IsCjk(const std::string& s, std::size_t i) {
  // 3-byte UTF-8 sequences cover the CJK range used by .t identifiers.
  return Utf8Len(s, i) == 3;
}

}  // namespace

bool IsTieKeyword(const std::string& word) {
  return Keywords().count(word) > 0;
}

std::vector<TokenSpan> HighlightTieSource(const std::string& source) {
  std::vector<TokenSpan> spans;
  const std::size_t n = source.size();
  std::size_t i = 0;
  auto push = [&](std::size_t start, std::size_t end, TokenKind kind) {
    if (end > start) spans.push_back({start, end, kind});
  };
  while (i < n) {
    const char c = source[i];
    // Comments.
    if (c == '/' && i + 1 < n && source[i + 1] == '/') {
      std::size_t j = source.find('\n', i);
      if (j == std::string::npos) j = n;
      push(i, j, TokenKind::Comment);
      i = j;
      continue;
    }
    if (c == '/' && i + 1 < n && source[i + 1] == '*') {
      std::size_t j = source.find("*/", i + 2);
      j = (j == std::string::npos) ? n : j + 2;
      push(i, j, TokenKind::Comment);
      i = j;
      continue;
    }
    // Long string [[...]] (结绳长文本).
    if (c == '[' && i + 1 < n && source[i + 1] == '[') {
      std::size_t j = source.find("]]", i + 2);
      j = (j == std::string::npos) ? n : j + 2;
      push(i, j, TokenKind::String);
      i = j;
      continue;
    }
    // Quoted string.
    if (c == '"') {
      std::size_t j = i + 1;
      while (j < n && source[j] != '"' && source[j] != '\n') {
        if (source[j] == '\\' && j + 1 < n) ++j;
        ++j;
      }
      if (j < n && source[j] == '"') ++j;
      push(i, j, TokenKind::String);
      i = j;
      continue;
    }
    // Annotation @名称.
    if (c == '@' && i + 1 < n &&
        (IsCjk(source, i + 1) ||
         IsAsciiIdentStart(static_cast<unsigned char>(source[i + 1])))) {
      std::size_t j = i + 1;
      while (j < n) {
        if (IsCjk(source, j)) j += 3;
        else if (IsAsciiIdent(static_cast<unsigned char>(source[j]))) ++j;
        else break;
      }
      push(i, j, TokenKind::Annotation);
      i = j;
      continue;
    }
    // Number.
    if (c >= '0' && c <= '9') {
      std::size_t j = i;
      bool dot = false;
      while (j < n) {
        const char d = source[j];
        if (d >= '0' && d <= '9') ++j;
        else if (d == '.' && !dot && j + 1 < n && source[j + 1] >= '0' &&
                 source[j + 1] <= '9') {
          dot = true;
          ++j;
        } else break;
      }
      push(i, j, TokenKind::Number);
      i = j;
      continue;
    }
    // CJK word: longest keyword match, else plain identifier run.
    if (IsCjk(source, i)) {
      std::size_t best = 0;
      for (std::size_t chars = 1; chars <= 4; ++chars) {
        const std::size_t len = chars * 3;
        if (i + len <= n && IsTieKeyword(source.substr(i, len))) best = len;
      }
      if (best > 0) {
        push(i, i + best, TokenKind::Keyword);
        i += best;
        continue;
      }
      std::size_t j = i;
      while (j < n && IsCjk(source, j)) j += 3;
      i = j;
      continue;
    }
    // ASCII identifier: type names start uppercase.
    if (IsAsciiIdentStart(static_cast<unsigned char>(c))) {
      std::size_t j = i;
      while (j < n && IsAsciiIdent(static_cast<unsigned char>(source[j]))) ++j;
      if (c >= 'A' && c <= 'Z') push(i, j, TokenKind::TypeName);
      i = j;
      continue;
    }
    i += Utf8Len(source, i);
  }
  return spans;
}

DocumentFingerprint FingerprintDocument(
    std::size_t line_count, std::size_t byte_length,
    const std::vector<std::string>& sampled_lines) {
  // FNV-1a over line count, byte length and sampled line texts.
  std::size_t hash = 1469598103934665603ULL;
  const auto mix = [&hash](std::size_t value) {
    for (int shift = 0; shift < 64; shift += 8) {
      hash ^= (value >> shift) & 0xFF;
      hash *= 1099511628211ULL;
    }
  };
  mix(line_count);
  mix(byte_length);
  for (const std::string& line : sampled_lines) {
    mix(line.size());
    for (const unsigned char c : line) {
      hash ^= c;
      hash *= 1099511628211ULL;
    }
  }
  return {line_count, byte_length, hash};
}

}  // namespace tiehuxer::core
