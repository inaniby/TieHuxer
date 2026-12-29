#pragma once

// System file-picker filter shape for .rmx/.tlb packages
// (2026-12-20). Pure C++, no HuxerUI dependency, host-testable;
// the UI sites convert PackagePickerSpec into
// huxerui::FilePickerFilter field for field.
//
// Why extensions MUST stay empty here: HuxerUI's Android
// implementation (HuxerUIFilePicker.resolvedMimeTypes) first
// collects contentTypes, then maps each extension through
// MimeTypeMap; an extension with no known MIME type (.rmx/.tlb
// have none) clears the whole set and falls back to */*, so the
// system picker shows every file. Filtering by content type
// only (octet-stream + zip, the two types document providers
// report for these ZIP-shaped packages) keeps the picker
// restricted; the exact suffix is then enforced on the picked
// name by HasPackageSuffix (case-insensitive) at every entry.

#include <string>
#include <vector>

namespace tiehuxer::core {

struct PackagePickerSpec {
  std::string name;  // picker filter label, e.g. 插件包
  // Must stay empty for .rmx/.tlb (see header comment): any
  // entry here re-triggers the */* fallback on Android.
  std::vector<std::string> extensions;
  std::vector<std::string> content_types;
  std::string suffix;  // required picked-name suffix, ".rmx" form
  bool operator==(const PackagePickerSpec&) const = default;
};

inline PackagePickerSpec RmxPickerSpec() {
  return PackagePickerSpec{
      .name = "插件包",
      .extensions = {},
      .content_types = {"application/octet-stream", "application/zip"},
      .suffix = ".rmx"};
}

inline PackagePickerSpec TlbPickerSpec() {
  return PackagePickerSpec{
      .name = "绳包",
      .extensions = {},
      .content_types = {"application/octet-stream", "application/zip"},
      .suffix = ".tlb"};
}

/// True when `name` ends with `suffix` (".rmx" form), ASCII
/// case-insensitive, with a non-empty stem (".rmx" alone and
/// "x.rmx.zip" are rejected). The picker filter can only narrow
/// by MIME type, so this is the exact gate at every entry.
inline bool HasPackageSuffix(const std::string& name,
                             const std::string& suffix) {
  if (suffix.empty() || name.size() <= suffix.size()) return false;
  const std::size_t offset = name.size() - suffix.size();
  for (std::size_t i = 0; i < suffix.size(); ++i) {
    char a = name[offset + i];
    char b = suffix[i];
    if (a >= 'A' && a <= 'Z') a = static_cast<char>(a - 'A' + 'a');
    if (b >= 'A' && b <= 'Z') b = static_cast<char>(b - 'A' + 'a');
    if (a != b) return false;
  }
  return true;
}

}  // namespace tiehuxer::core
