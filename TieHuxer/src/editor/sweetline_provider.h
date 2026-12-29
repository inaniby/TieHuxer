#pragma once

#include <memory>
#include <set>
#include <string>

#include <huxerui/codeeditor.h>

namespace tiehuxer::editor {

// SweetLine-backed decoration provider for .t source. Adapted from the
// Lib-CodeEditor preview example (examples/preview/src/sweetline_provider.*),
// minus its demo gutter icons / code lens. Syntax rules come from the
// upstream SweetLine syntaxes/tiecode.json bundled as an app resource.
class SweetLineDecorationProvider final
    : public huxerui::codeeditor::DecorationProvider {
 public:
  // syntax_json is tiecode.json; java_json/cpp_json are the
  // embedded-code grammars it imports (@code / code -> java,
  // @code(jni|header) -> cpp), compiled before tiecode.
  SweetLineDecorationProvider(std::string syntax_json, std::string java_json,
                              std::string cpp_json, std::string document_key);

  /// Compiles the SweetLine grammar on a background thread so the
  /// first editor open paints coloured. Call once at app start.
  void WarmUp();

  std::set<huxerui::codeeditor::DecorationType> GetCapabilities() const override;
  huxerui::Task<void> ProvideDecorations(
      huxerui::codeeditor::DecorationContext context,
      huxerui::codeeditor::DecorationReceiver receiver) override;

 private:
  struct Analysis;
  std::shared_ptr<Analysis> analysis_;
  huxerui::WorkerSequence worker_;
};

}  // namespace tiehuxer::editor
