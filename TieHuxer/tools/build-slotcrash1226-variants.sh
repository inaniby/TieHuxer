#!/bin/sh
# Slot-crash collateral construction packages (2026-12-26).
# PluginKit has 4 worker Service slots (:hpk_worker_0..3);
# packages sharing a slot share a process, one crash makes the
# whole slot report WorkerExited and the next call respawns it.
# vd-pluginkit3.py stage_c only registered hello+crash, which may
# land in different slots. This builds a construction that
# cannot miss:
#   example.slotmate-01..12  typed ping -> pong JSON {pong,id,pid}
#   example.slotcrash        typed ping -> abort() (any call)
# With 12 mates enabled and called, the judge asserts 4 distinct
# pids with >=2 mates per pid, i.e. every slot holds >=2 mates;
# the crash package then necessarily shares its slot with >=2
# mates whichever slot least-loaded assignment picks.
# Plus a verbatim copy of the UI designer native plugin
# (tiehuxer.ui-designer.rmx, engine native worker_process;
# export runs the project.toolchain long call) as the
# toolchain-class recovery sample. Source + sha256 are recorded
# in SOURCE.txt inside the bundle dir.
# cpp_abi identity binds SDK/NDK/ABI/config: build against the
# SDK published by the SAME host build as the installed APK.
#   HOST_BUILD=$ROOT/build-android-leaf1226 \
#     tools/build-slotcrash1226-variants.sh
# Output: $OUT (default dist/slotcrash1226-bundle), consumed by
# tools/vd-slotcrash1226.py ($SLOTCRASH_BUNDLE on the phone).
set -eu

ROOT=$(cd "$(dirname "$0")/.." && pwd)
SDK=${ANDROID_HOME:-$HOME/workspace/toolchains/android-sdk}
NDK=$SDK/ndk/29.0.14206865
HUXERUI_HOME=${HUXERUI_HOME:-$HOME/workspace/toolchains/huxerui-0.8.0-official}
HOST_BUILD=${HOST_BUILD:-$ROOT/build-android-leaf1226}
BUILD_TYPE=${BUILD_TYPE:-Debug}
OUT=${OUT:-$ROOT/dist/slotcrash1226-bundle}
WORK=${WORK:-$ROOT/build-slotcrash1226-variants}
UI_RMX=${UI_DESIGNER_RMX:-$HOME/workspace/drawn-component/plugin-native/tiehuxer.ui-designer.rmx}

[ -f "$HOST_BUILD/sdk/PluginKit.cmake" ] || {
  echo "slotcrash: $HOST_BUILD/sdk lacks PluginKit.cmake;" \
       "set HOST_BUILD to the installed APK's host build dir" >&2; exit 1; }
IDENTITY=$(cat "$HOST_BUILD/sdk/cpp-abi.txt")
echo "slotcrash: host cpp_abi identity: $IDENTITY"
[ -f "$UI_RMX" ] || {
  echo "slotcrash: UI designer rmx not found: $UI_RMX" >&2; exit 1; }
mkdir -p "$OUT" "$WORK/src"

# One source dir + one build dir reused for all 13 variants:
# only plugin.json.in (id) and hello.cpp (id / abort) change, so
# each rebuild is one TU + relink. The packaged plugin.json id
# and cpp_abi are verified after every build, so a stale package
# from the previous variant fails the script instead of shipping.
write_variant() {  # $1=id $2=crash(0/1)
  cp "$ROOT/examples/pluginkit-hello/CMakeLists.txt" "$WORK/src/"
  sed -e "s/example\.pluginkit-hello/$1/" \
      "$ROOT/examples/pluginkit-hello/plugin.json.in" \
      > "$WORK/src/plugin.json.in"
  cat > "$WORK/src/hello.cpp" <<EOF
#include <huxerui/pluginkit/plugin.h>
#include "tiehuxer_contract.bindings.h"

#include <unistd.h>

#include <cstdlib>
#include <string>

namespace {

class SlotAction final : public tiehuxer::contract::TypedMenuAction {
public:
  explicit SlotAction(const huxerui::pluginkit::PluginContext&) {}

  huxerui::Task<tiehuxer::contract::MenuActionResult> Run(
      tiehuxer::contract::MenuActionRequest request) override {
#if $2
    std::abort();  // slotcrash: any call kills the worker slot
#endif
    tiehuxer::contract::MenuActionResult result;
    result.message = "{\\"pong\\":true,\\"id\\":\\"$1\\",\\"pid\\":" +
        std::to_string(::getpid()) + "}";
    co_return result;
  }
};

void OnActivate(const huxerui::pluginkit::PluginContext&) {}
void OnDeactivate(const huxerui::pluginkit::PluginContext&) {}

}  // namespace

using huxerui::pluginkit::BindExtension;

HPK_EXPORT_PLUGIN(OnActivate, OnDeactivate,
    BindExtension<tiehuxer::contract::TypedMenuAction, SlotAction>(
        tiehuxer::contract::TypedMenuActions))
EOF
}

# PluginKit .rmx bundle: bundle.json + targets/<target>/
# {plugin.json, plugin.so}; digest = sha256 over sorted
# "path\0<hex sha256>" records (same as build-pluginkit3-variants.sh).
bundle_rmx() {  # $1=pkg dir $2=out.rmx
  python3 - "$1" "$2" <<'PYEOF'
import hashlib, json, os, sys, zipfile
pkg, out = sys.argv[1], sys.argv[2]
files = {}
for root, _, names in os.walk(pkg):
    for name in names:
        path = os.path.join(root, name)
        files[os.path.relpath(path, pkg)] = open(path, "rb").read()
manifest = json.loads(files["plugin.json"])
hashes = {p: hashlib.sha256(b).hexdigest() for p, b in files.items()}
h = hashlib.sha256()
for p in sorted(hashes):
    h.update(p.encode()); h.update(b"\0"); h.update(hashes[p].encode())
index = {"schema_version": 1, "id": manifest["id"],
         "version": manifest["version"],
         "targets": {manifest["target"]: h.hexdigest()}}
with zipfile.ZipFile(out, "w", zipfile.ZIP_DEFLATED) as z:
    z.writestr("bundle.json", json.dumps(index, indent=2))
    for p, b in files.items():
        z.writestr(f"targets/{manifest['target']}/{p}", b)
PYEOF
}

build_variant() {  # $1=id $2=crash $3=out.rmx
  write_variant "$1" "$2"
  # Configure once; later variants only rewrite plugin.json.in /
  # hello.cpp and the build system's configure-file dependency
  # re-runs cmake. The packaged-id check below fails loudly if
  # that dependency ever stops firing (stale package).
  if [ ! -f "$WORK/build/CMakeCache.txt" ]; then
    cmake -S "$WORK/src" -B "$WORK/build" \
      -DCMAKE_TOOLCHAIN_FILE="$NDK/build/cmake/android.toolchain.cmake" \
      -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-26 \
      -DANDROID_STL=c++_shared -DHUXERUI_HOME="$HUXERUI_HOME" \
      -DTIEHUXER_SDK="$HOST_BUILD/sdk" -DCMAKE_BUILD_TYPE="$BUILD_TYPE" \
      > "$WORK/cmake.log" 2>&1 || {
        echo "slotcrash: $1 cmake failed, see $WORK/cmake.log" >&2; exit 1; }
  fi
  cmake --build "$WORK/build" -j4 > "$WORK/build.log" 2>&1 || {
      echo "slotcrash: $1 build failed, see $WORK/build.log" >&2; exit 1; }
  pkg=$WORK/build/packages/pluginkit-hello/$BUILD_TYPE
  [ -f "$pkg/plugin.json" ] && [ -f "$pkg/plugin.so" ] || {
    echo "slotcrash: $1 package incomplete at $pkg" >&2; exit 1; }
  python3 - "$pkg/plugin.json" "$1" "$IDENTITY" <<'PYEOF' || exit 1
import json, sys
d = json.load(open(sys.argv[1]))
assert d["id"] == sys.argv[2], f"id {d['id']} != {sys.argv[2]}"
assert d["cpp_abi"] == sys.argv[3], \
    f"cpp_abi {d['cpp_abi']} != host {sys.argv[3]}"
assert d["execution_modes"] == ["worker_process"], d["execution_modes"]
PYEOF
  rm -f "$OUT/$3"
  bundle_rmx "$pkg" "$OUT/$3"
  echo "slotcrash: $3 ($(wc -c < "$OUT/$3") B, id $1)"
}

i=1
while [ "$i" -le 12 ]; do
  n=$(printf '%02d' "$i")
  build_variant "example.slotmate-$n" 0 "slotmate-$n.rmx"
  i=$((i + 1))
done
build_variant "example.slotcrash" 1 "slotcrash.rmx"

cp "$UI_RMX" "$OUT/tiehuxer.ui-designer.rmx"
{
  echo "tiehuxer.ui-designer.rmx: verbatim copy, not rebuilt here"
  echo "source: $UI_RMX"
  echo "sha256: $(sha256sum "$UI_RMX" | awk '{print $1}')"
  echo "host cpp_abi identity (mates/crash): $IDENTITY"
  echo "host build: $HOST_BUILD"
} > "$OUT/SOURCE.txt"

echo "slotcrash: bundle ready in $OUT"
ls -l "$OUT"
sha256sum "$OUT"/*
