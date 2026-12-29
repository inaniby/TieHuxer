// TieHuxer PluginKit typed-contract example (migration phase 3).
// A new C++ plugin binds the typed menu-action point
// (tiehuxer.menu-action.typed) and implements the named method
// with typed request/result records -- no op/JSON shape. The
// host prefers this factory and falls back to the bridge shape
// for legacy/.t packages; result effects are landed by the host.
//
// Host services keep the bridge Call(op, params_json) shape in
// this phase: request.call_id is the per-call token to echo as
// the "_tiehuxer_call_id" field of the host-service params
// object (contract::kCallContextField). This example declares no
// host services, so it only reports the action it received.

#include <huxerui/pluginkit/plugin.h>
#include "tiehuxer_contract.bindings.h"

#include <unistd.h>

#include <string>

namespace {

class HelloAction final
    : public tiehuxer::contract::TypedMenuAction {
public:
  explicit HelloAction(const huxerui::pluginkit::PluginContext&) {}

  huxerui::Task<tiehuxer::contract::MenuActionResult> Run(
      tiehuxer::contract::MenuActionRequest request) override {
    tiehuxer::contract::MenuActionResult result;
    result.message = "pong action=" + request.qualified_id +
                     " pid=" + std::to_string(::getpid());
    // Effects would land host-side, e.g. a notify effect:
    // result.effects.push_back({"notify", result.message, "", ""});
    co_return result;
  }
};

void OnActivate(const huxerui::pluginkit::PluginContext&) {}
void OnDeactivate(const huxerui::pluginkit::PluginContext&) {}

}  // namespace

using huxerui::pluginkit::BindExtension;

HPK_EXPORT_PLUGIN(OnActivate, OnDeactivate,
    BindExtension<tiehuxer::contract::TypedMenuAction, HelloAction>(
        tiehuxer::contract::TypedMenuActions))
