#pragma once

// Per-call context token handling for the legacy bridge
// (PluginKit migration phase 2). The host injects an unguessable
// token under "_tiehuxer_call_id" (contract::kCallContextField in
// sdk/tiehuxer_contract.h, the single seven-service contract) into
// every family Call params object; the bridge strips it before
// forwarding to legacy code (legacy params stay byte-identical to
// the old worker protocol) and re-injects it into every legacy
// host_call params object so the host can route the call to the
// in-flight handler. A token already present in legacy host_call
// params is stripped first: legacy code cannot spoof another
// call's context.
//
// Pure string/JSON-object scanning, no PluginKit headers, so the
// host test suite covers it directly (tests/native_tests.cpp).

#include <cstddef>
#include <string>

namespace tiehuxer::bridge {

inline constexpr const char* kCallContextField = "_tiehuxer_call_id";

namespace detail {

inline bool IsSpace(char c) {
  return c == ' ' || c == '\t' || c == '\n' || c == '\r';
}

inline std::size_t SkipSpaces(const std::string& text, std::size_t pos) {
  while (pos < text.size() && IsSpace(text[pos])) ++pos;
  return pos;
}

// Scans a JSON string starting at text[pos] == '"'. On success
// returns the index just past the closing quote and the decoded
// value (only simple escapes decoded; \uXXXX becomes '?' -- the
// token field name/value never contain escapes, and a key that
// needs decoding to match is not treated as the token field).
inline std::size_t ScanString(const std::string& text, std::size_t pos,
                              std::string* decoded) {
  decoded->clear();
  ++pos;  // opening quote
  while (pos < text.size()) {
    const char c = text[pos++];
    if (c == '"') return pos;
    if (c == '\\' && pos < text.size()) {
      const char esc = text[pos++];
      switch (esc) {
        case '"': decoded->push_back('"'); break;
        case '\\': decoded->push_back('\\'); break;
        case '/': decoded->push_back('/'); break;
        case 'b': decoded->push_back('\b'); break;
        case 'f': decoded->push_back('\f'); break;
        case 'n': decoded->push_back('\n'); break;
        case 'r': decoded->push_back('\r'); break;
        case 't': decoded->push_back('\t'); break;
        case 'u':
          if (pos + 4 <= text.size()) pos += 4;
          decoded->push_back('?');
          break;
        default: decoded->push_back(esc); break;
      }
      continue;
    }
    decoded->push_back(c);
  }
  return std::string::npos;  // unterminated
}

// Finds the top-level token member of a JSON object. On success
// returns true with the token value and the member span
// [member_begin, member_end) covering `"key" : "value"` (no
// comma). Non-object / malformed / absent returns false.
inline bool FindTokenMember(const std::string& json, std::string* token,
                            std::size_t* member_begin,
                            std::size_t* member_end) {
  std::size_t pos = SkipSpaces(json, 0);
  if (pos >= json.size() || json[pos] != '{') return false;
  ++pos;
  int depth = 1;
  while (pos < json.size()) {
    const char c = json[pos];
    if (c == '"') {
      const std::size_t string_begin = pos;
      std::string decoded;
      const std::size_t after = ScanString(json, pos, &decoded);
      if (after == std::string::npos) return false;
      pos = after;
      if (depth != 1 || decoded != kCallContextField) continue;
      const std::size_t colon = SkipSpaces(json, pos);
      if (colon >= json.size() || json[colon] != ':') continue;
      const std::size_t value_begin = SkipSpaces(json, colon + 1);
      if (value_begin >= json.size() || json[value_begin] != '"') {
        return false;  // token present but not a string: malformed
      }
      std::string value;
      const std::size_t value_end = ScanString(json, value_begin, &value);
      if (value_end == std::string::npos) return false;
      *token = value;
      *member_begin = string_begin;
      *member_end = value_end;
      return true;
    }
    if (c == '{' || c == '[') ++depth;
    if (c == '}' || c == ']') {
      --depth;
      if (depth == 0) return false;
    }
    ++pos;
  }
  return false;
}

}  // namespace detail

// Removes the top-level token member from a params object and
// returns the token ("" when absent/malformed; params then pass
// through untouched and the host refuses host calls by name).
inline std::string StripCallToken(std::string* params_json) {
  std::string token;
  std::size_t begin = 0;
  std::size_t end = 0;
  if (!detail::FindTokenMember(*params_json, &token, &begin, &end)) {
    return {};
  }
  std::size_t erase_begin = begin;
  std::size_t erase_end = end;
  const std::size_t after = detail::SkipSpaces(*params_json, end);
  if (after < params_json->size() && (*params_json)[after] == ',') {
    erase_end = after + 1;
    // Also swallow following spaces so the object stays tidy.
    erase_end = detail::SkipSpaces(*params_json, erase_end);
  } else {
    // Last member: swallow the preceding comma instead.
    std::size_t before = begin;
    while (before > 0 && detail::IsSpace((*params_json)[before - 1])) {
      --before;
    }
    if (before > 0 && (*params_json)[before - 1] == ',') {
      erase_begin = before - 1;
    }
  }
  params_json->erase(erase_begin, erase_end - erase_begin);
  return token;
}

// Returns params with the token injected as the first member.
// Any token already present is stripped first (anti-spoof).
// Empty params become a fresh object; non-object params pass
// through stripped-only (the host refuses them by name).
inline std::string InjectCallToken(std::string params_json,
                                   const std::string& token) {
  StripCallToken(&params_json);
  if (token.empty()) return params_json;
  const std::string member =
      std::string("\"") + kCallContextField + "\":\"" + token + "\"";
  const std::size_t open = detail::SkipSpaces(params_json, 0);
  if (open >= params_json.size()) return "{" + member + "}";
  if (params_json[open] != '{') return params_json;
  const std::size_t after_open = detail::SkipSpaces(params_json, open + 1);
  if (after_open < params_json.size() && params_json[after_open] == '}') {
    return "{" + member + "}";
  }
  params_json.insert(open + 1, member + ",");
  return params_json;
}

}  // namespace tiehuxer::bridge
