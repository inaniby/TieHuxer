#!/bin/sh
# Host core tests: pure C++ core, no HuxerUI dependency.
set -eu
ROOT=$(cd "$(dirname "$0")/.." && pwd)
OUT=${TMPDIR:-/tmp}/tiehuxer-core-tests-bin
g++ -std=c++20 -O1 -Wall -Wextra -o "$OUT" \
  "$ROOT/tests/core_tests.cpp" \
  "$ROOT/src/core/project_store.cpp" \
  "$ROOT/src/core/highlight.cpp" \
  "$ROOT/src/core/completion.cpp" \
  "$ROOT/src/core/code_nav.cpp" \
  "$ROOT/src/core/compiler.cpp" \
  "$ROOT/src/core/log_event.cpp" \
  "$ROOT/src/core/build_log.cpp" \
  "$ROOT/src/core/debug_log.cpp" \
  "$ROOT/src/core/editor_tabs.cpp" \
  "$ROOT/src/core/editor_theme.cpp" \
  "$ROOT/src/core/tie_lib.cpp" \
  "$ROOT/src/core/plugin_json.cpp" \
  "$ROOT/src/core/zip_import.cpp" \
  -lz
"$OUT"

# THP-P0 plugin core tests (manifest/fingerprint/approval/registry).
PLUGIN_OUT=${TMPDIR:-/tmp}/tiehuxer-plugin-tests-bin
g++ -std=c++20 -O1 -Wall -Wextra -o "$PLUGIN_OUT" \
  "$ROOT/tests/plugin_tests.cpp" \
  "$ROOT/src/core/plugin_json.cpp" \
  "$ROOT/src/core/plugin_sha256.cpp" \
  "$ROOT/src/core/plugin_manifest.cpp" \
  "$ROOT/src/core/plugin_build_task.cpp" \
  "$ROOT/src/core/plugin_core.cpp" \
  "$ROOT/src/core/plugin_extension.cpp" \
  "$ROOT/src/core/plugin_exec.cpp" \
  "$ROOT/src/core/plugin_script.cpp" \
  "$ROOT/src/core/completion.cpp" \
  "$ROOT/src/core/plugin_builtin.cpp" \
  "$ROOT/src/core/plugin_project.cpp" \
  "$ROOT/src/core/plugin_kit_legacy.cpp" \
  "$ROOT/src/core/plugin_kit_bridge.cpp" \
  "$ROOT/src/core/plugin_package_kind.cpp" \
  "$ROOT/src/core/project_store.cpp" \
  "$ROOT/src/core/tie_lib.cpp" \
  "$ROOT/src/core/zip_import.cpp" \
  -lz
"$PLUGIN_OUT" "$ROOT"

# P3 script sandbox probes (DESIGN §12 fixed set).
SCRIPT_OUT=${TMPDIR:-/tmp}/tiehuxer-script-tests-bin
g++ -std=c++20 -O1 -Wall -Wextra -o "$SCRIPT_OUT" \
  "$ROOT/tests/plugin_script_tests.cpp" \
  "$ROOT/src/core/plugin_script.cpp" -pthread
"$SCRIPT_OUT" "$ROOT"

# P2 terminal PTY core tests (self-written PTY, same code the
# Android backend uses, against /bin/sh on the host).
TERMINAL_OUT=${TMPDIR:-/tmp}/tiehuxer-terminal-tests-bin
g++ -std=c++20 -O1 -Wall -Wextra -I "$ROOT/src" -o "$TERMINAL_OUT" \
  "$ROOT/tests/terminal_pty_tests.cpp" \
  "$ROOT/src/terminal/pty_process.cpp"
"$TERMINAL_OUT"

# 绳包 (.tlb) core tests: manifest/install/conflict/project reference.
TIE_LIB_OUT=${TMPDIR:-/tmp}/tiehuxer-tie-lib-tests-bin
g++ -std=c++20 -O1 -Wall -Wextra -o "$TIE_LIB_OUT" \
  "$ROOT/tests/tie_lib_tests.cpp" \
  "$ROOT/src/core/tie_lib.cpp" \
  "$ROOT/src/core/plugin_json.cpp" \
  "$ROOT/src/core/zip_import.cpp" \
  -lz
"$TIE_LIB_OUT"

# Build-log presentation tests: note folding / expand-all /
# tail-follow decision (src/core/build_log).
BUILD_LOG_OUT=${TMPDIR:-/tmp}/tiehuxer-build-log-tests-bin
g++ -std=c++20 -O1 -Wall -Wextra -o "$BUILD_LOG_OUT" \
  "$ROOT/tests/build_log_tests.cpp" \
  "$ROOT/src/core/build_log.cpp" \
  "$ROOT/src/core/log_event.cpp"
"$BUILD_LOG_OUT"

# P4a layout-designer core tests: ViewSpec model, schema registry
# (scanned from the basic library), @组件配置 parse/emit round-trip,
# Android-semantics measure, undo, event stubs.  Pure C++, no UI.
DESIGNER_OUT=${TMPDIR:-/tmp}/tiehuxer-designer-tests-bin
g++ -std=c++20 -O1 -Wall -Wextra -o "$DESIGNER_OUT" \
  "$ROOT/tests/designer_tests.cpp" \
  "$ROOT/src/designer/designer.cpp"
"$DESIGNER_OUT"

# P4b/P4c designer UI logic: clipboard, event-header rename,
# hit/drop resolution, property input parsing.  Pure C++, no UI.
DESIGNER_UI_OUT=${TMPDIR:-/tmp}/tiehuxer-designer-ui-tests-bin
g++ -std=c++20 -O1 -Wall -Wextra -o "$DESIGNER_UI_OUT" \
  "$ROOT/tests/designer_ui_tests.cpp" \
  "$ROOT/src/designer/designer.cpp" \
  "$ROOT/src/designer/designer_ui_core.cpp"
"$DESIGNER_UI_OUT" "$ROOT"

# P4-G1 Git local: pure presentation/validation logic + wiring
# assertions (Lib-Git link, offline pre-seed, licenses, entry).
GIT_OUT=${TMPDIR:-/tmp}/tiehuxer-git-tests-bin
g++ -std=c++20 -O1 -Wall -Wextra -o "$GIT_OUT" \
  "$ROOT/tests/git_tests.cpp" \
  "$ROOT/src/git/git_core.cpp" \
  "$ROOT/src/git/git_oauth.cpp" \
  "$ROOT/src/core/plugin_json.cpp"
"$GIT_OUT" "$ROOT"

# 备案号占位防回潮 (splash/settings placeholder, no real filing no.)
sh "$ROOT/tools/check-icp-placeholder.sh"

# Syntax/provider regression (bracket rules, embedded @code
# grammars, full-text-copy eliminations; round D 2026-12-20).
python3 "$ROOT/tools/check-syntaxes.py"

# 编译式控屏 P0: state-transaction core (propose/commit/rollback,
# snapshot file round-trip, node placeholder serialization, toast
# queue) + bridge wiring assertions. Pure C++, no UI.
CSC_OUT=${TMPDIR:-/tmp}/tiehuxer-csc-tests-bin
g++ -std=c++20 -O1 -Wall -Wextra -o "$CSC_OUT" \
  "$ROOT/tests/csc_tests.cpp" \
  "$ROOT/src/core/csc_state.cpp" \
  "$ROOT/src/core/plugin_json.cpp"
"$CSC_OUT" "$ROOT"

# Native-tier contract (PluginKit migration phase 2): seven-service
# vocabulary/grants, result parsing, bridge per-call token
# strip/inject, async completion registry, wiring assertions
# (single contract, four families on CallFamily, self-written
# worker execution layer deleted).
NATIVE_OUT=${TMPDIR:-/tmp}/tiehuxer-native-tests-bin
g++ -std=c++20 -O1 -Wall -Wextra -pthread -o "$NATIVE_OUT" \
  "$ROOT/tests/native_tests.cpp" \
  "$ROOT/src/core/plugin_native_contract.cpp" \
  "$ROOT/src/core/plugin_extension.cpp" \
  "$ROOT/src/core/plugin_exec.cpp" \
  "$ROOT/src/core/plugin_core.cpp" \
  "$ROOT/src/core/plugin_manifest.cpp" \
  "$ROOT/src/core/plugin_json.cpp" \
  "$ROOT/src/core/plugin_sha256.cpp" \
  "$ROOT/src/core/completion.cpp" \
  "$ROOT/src/core/plugin_builtin.cpp" \
  "$ROOT/src/core/tie_lib.cpp" \
  "$ROOT/src/core/zip_import.cpp" \
  -lz
"$NATIVE_OUT" "$ROOT"

# Lib-PluginKit migration bridge mapping (2026-12-24): business
# extension points -> PluginKit contracts, settings/grants conversion,
# legacy native classification. Pure C++, no PluginKit headers yet.
KIT_BRIDGE_OUT=${TMPDIR:-/tmp}/tiehuxer-kit-bridge-tests-bin
g++ -std=c++20 -O1 -Wall -Wextra -o "$KIT_BRIDGE_OUT" \
  "$ROOT/tests/plugin_kit_bridge_tests.cpp" \
  "$ROOT/src/core/plugin_kit_bridge.cpp" \
  "$ROOT/src/core/plugin_manifest.cpp" \
  "$ROOT/src/core/plugin_json.cpp" \
  "$ROOT/src/core/plugin_sha256.cpp"
"$KIT_BRIDGE_OUT" "$ROOT"

# Lib-PluginKit migration phase 2 legacy conversion (2026-12-24):
# old native .rmx unpack/validate, synthesized plugin.json, directory
# package assembly (bridge plugin.so + legacy.so + tiehuxer.json with
# original digest), verifier tamper checks, installed-migration
# plan/failure-retention/approval-inheritance pure logic.
KIT_LEGACY_OUT=${TMPDIR:-/tmp}/tiehuxer-kit-legacy-tests-bin
g++ -std=c++20 -O1 -Wall -Wextra -o "$KIT_LEGACY_OUT" \
  "$ROOT/tests/plugin_kit_legacy_tests.cpp" \
  "$ROOT/src/core/plugin_kit_legacy.cpp" \
  "$ROOT/src/core/plugin_kit_bridge.cpp" \
  "$ROOT/src/core/plugin_manifest.cpp" \
  "$ROOT/src/core/plugin_json.cpp" \
  "$ROOT/src/core/plugin_sha256.cpp" \
  "$ROOT/src/core/zip_import.cpp" \
  -lz
"$KIT_LEGACY_OUT"

# Drawn-component editor core (P0): neutral-model load/save,
# scene evaluation (seed/progress/tokens/pressed), tool edits.
DRAWN_OUT=${TMPDIR:-/tmp}/tiehuxer-drawn-tests-bin
g++ -std=c++20 -O1 -Wall -Wextra -o "$DRAWN_OUT" \
  "$ROOT/tests/drawn_editor_tests.cpp" \
  "$ROOT/src/designer/drawn_editor.cpp"
"$DRAWN_OUT"
