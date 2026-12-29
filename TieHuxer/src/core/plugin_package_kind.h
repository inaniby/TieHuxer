#pragma once

// Unified plugin package suffix (2026-12-25, user decision after
// the PluginKit migration completed): every plugin package is
// ".rmx"; the form is recognized by content, never by suffix.
//
//   bundle.json + targets/<target>/...   PluginKit native bundle
//                                        (the form formerly named
//                                        .hpk; a .hpk file is the
//                                        same bytes and stays
//                                        importable for compat)
//   META-INF/program.json                Tie manifest package:
//                                        script tier, or legacy
//                                        native (sdkVersion <= 7,
//                                        bridge-converted on
//                                        install)
//   plugin.json at the root              PluginKit directory
//                                        package (unbundled form)
//
// Both bundle.json and META-INF/program.json at the root is
// ambiguous and refused by name -- a package must commit to one
// form. Classification only lists entries (ZIP central directory
// or directory walk); it never inflates payloads, so routing an
// import costs no extraction.

#include <string>

namespace tiehuxer::core::plugin {

enum class PluginPackageKind {
  Unknown,      // neither form recognized (error names why)
  TieManifest,  // META-INF/program.json
  KitBundle,    // bundle.json + targets/
  KitDirectory, // root plugin.json (directory package)
  Ambiguous,    // both forms present: refused
};

struct PluginPackageClassification {
  PluginPackageKind kind = PluginPackageKind::Unknown;
  std::string error;  // named reason when Unknown/Ambiguous
};

// Classifies a package directory or ZIP bundle file (.rmx/.zip/
// .hpk -- suffix is not consulted beyond "is a regular file").
PluginPackageClassification ClassifyPluginPackage(
    const std::string& path);

const char* PluginPackageKindLabelZh(PluginPackageKind kind);

}  // namespace tiehuxer::core::plugin
