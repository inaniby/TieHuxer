#!/bin/sh
# PluginKit phase-3 acceptance variant packages, derived from
# examples/pluginkit-hello (typed contract example). Unified
# .rmx suffix, identified by content: these carry bundle.json +
# targets/ (PluginKit native); a legacy .hpk of the same content
# still imports compatibly (renaming it to .rmx is enough).
# Builds:
#   pluginkit-hello.rmx         v0.1.0, ping writes/reads a marker
#                               in PluginContext::DataDirectory()
#                               and returns it in the pong JSON
#   pluginkit-hello-v2.rmx      v0.2.0, same id/code (upgrade leg:
#                               marker must still read pk3-0.1.0)
#   pluginkit-hello-badabi.rmx  v0.1.0 with cpp_abi tampered in
#                               plugin.json (named-refusal leg)
#   pluginkit-crash.rmx         example.pluginkit-crash, Call aborts
#                               (shared-slot collateral leg; the
#                               plugin page test call sends ping)
#   example.native-hello.rmx    legacy bridge package, copied from
#                               plugin-sdk/native (no-regression leg)
# cpp_abi identity binds SDK/NDK/ABI/config: build against the SDK
# published by the SAME host build that produced the judged APK.
#   HOST_BUILD=$ROOT/build-android-<judged> tools/build-pluginkit3-variants.sh
# Output bundle: $OUT (default ~/phone-verify-inbox/pk3judge/
# pluginkit3-bundle-20261224), consumed by tools/vd-pluginkit3.py.
set -eu

ROOT=$(cd "$(dirname "$0")/.." && pwd)
SDK=${ANDROID_HOME:-$HOME/workspace/toolchains/android-sdk}
NDK=$SDK/ndk/29.0.14206865
HUXERUI_HOME=${HUXERUI_HOME:-$HOME/workspace/toolchains/huxerui-0.8.0-official}
HOST_BUILD=${HOST_BUILD:-$ROOT/build-android-pluginkit}
BUILD_TYPE=${BUILD_TYPE:-Debug}
OUT=${OUT:-$HOME/phone-verify-inbox/pk3judge/pluginkit3-bundle-20261224}
WORK=${WORK:-$ROOT/build-pluginkit3-variants}

[ -f "$HOST_BUILD/sdk/PluginKit.cmake" ] || {
  echo "variants: $HOST_BUILD/sdk lacks PluginKit.cmake;" \
       "set HOST_BUILD to the judged APK's host build dir" >&2; exit 1; }
[ -f "$HOST_BUILD/sdk/cpp-abi.txt" ] && \
  echo "variants: host cpp_abi identity: $(cat "$HOST_BUILD/sdk/cpp-abi.txt")"
mkdir -p "$OUT" "$WORK"

# Marker-aware hello: first ping stamps DataDirectory/pk3-marker.txt
# with its own version; later pings return the existing stamp, so
# upgrade / uninstall-keep / uninstall-delete are distinguishable
# purely from the pong JSON the plugin page shows.
write_hello() {  # $1=dir $2=version $3=crash(0/1)
  mkdir -p "$1"
  cp "$ROOT/examples/pluginkit-hello/CMakeLists.txt" "$1/"
  sed -e "s/\"version\": \"[^\"]*\"/\"version\": \"$2\"/" \
      "$ROOT/examples/pluginkit-hello/plugin.json.in" > "$1/plugin.json.in"
  if [ "$3" = 1 ]; then
    sed -i 's/example\.pluginkit-hello/example.pluginkit-crash/' \
      "$1/plugin.json.in"
  fi
  cat > "$1/hello.cpp" <<EOF
#include <huxerui/pluginkit/plugin.h>
#include "tiehuxer_contract.bindings.h"

#include <unistd.h>

#include <cstdio>
#include <cstdlib>
#include <string>

namespace {

class HelloAction final : public tiehuxer::contract::TypedMenuAction {
public:
  explicit HelloAction(const huxerui::pluginkit::PluginContext& ctx)
      : data_dir_(ctx.DataDirectory().Path()) {}

  huxerui::Task<tiehuxer::contract::MenuActionResult> Run(
      tiehuxer::contract::MenuActionRequest request) override {
#if $3
    std::abort();  // crash variant: any call kills the worker slot
#endif
    const std::string path = data_dir_ + "/pk3-marker.txt";
    std::string marker;
    if (FILE* f = std::fopen(path.c_str(), "r")) {
      char buf[64] = {};
      if (std::fgets(buf, sizeof(buf), f)) marker = buf;
      std::fclose(f);
    }
    if (marker.empty()) {
      marker = "pk3-$2";
      if (FILE* f = std::fopen(path.c_str(), "w")) {
        std::fputs(marker.c_str(), f);
        std::fclose(f);
      }
    }
    tiehuxer::contract::MenuActionResult result;
    result.message = "{\\"pong\\":true,\\"marker\\":\\"" + marker +
        "\\",\\"pid\\":" + std::to_string(::getpid()) + "}";
    co_return result;
  }

private:
  std::string data_dir_;
};

void OnActivate(const huxerui::pluginkit::PluginContext&) {}
void OnDeactivate(const huxerui::pluginkit::PluginContext&) {}

}  // namespace

using huxerui::pluginkit::BindExtension;

HPK_EXPORT_PLUGIN(OnActivate, OnDeactivate,
    BindExtension<tiehuxer::contract::TypedMenuAction, HelloAction>(
        tiehuxer::contract::TypedMenuActions))
EOF
}

# PluginKit .rmx is a bundle: bundle.json + targets/<target>/
# {plugin.json,
# plugin.so}; digest = sha256 over sorted "path\0<hex sha256>"
# records (Lib-PluginKit ReadPackage). Zipping the raw package dir
# fails import with "Entry not found in archive: bundle.json".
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

build_variant() {  # $1=name $2=version $3=crash $4=out.rmx
  src=$WORK/$1-src
  bld=$WORK/$1-build
  rm -rf "$src" "$bld"
  write_hello "$src" "$2" "$3"
  cmake -S "$src" -B "$bld" \
    -DCMAKE_TOOLCHAIN_FILE="$NDK/build/cmake/android.toolchain.cmake" \
    -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-26 \
    -DANDROID_STL=c++_shared -DHUXERUI_HOME="$HUXERUI_HOME" \
    -DTIEHUXER_SDK="$HOST_BUILD/sdk" -DCMAKE_BUILD_TYPE="$BUILD_TYPE" \
    > "$WORK/$1-cmake.log" 2>&1 || {
      echo "variants: $1 cmake failed, see $WORK/$1-cmake.log" >&2; exit 1; }
  cmake --build "$bld" -j4 > "$WORK/$1-build.log" 2>&1 || {
      echo "variants: $1 build failed, see $WORK/$1-build.log" >&2; exit 1; }
  pkg=$bld/packages/pluginkit-hello/$BUILD_TYPE
  [ -f "$pkg/plugin.json" ] && [ -f "$pkg/plugin.so" ] || {
    echo "variants: $1 package incomplete at $pkg" >&2; exit 1; }
  grep -q '"cpp_abi": "[^"]' "$pkg/plugin.json" || {
    echo "variants: $1 plugin.json cpp_abi empty" >&2; exit 1; }
  rm -f "$OUT/$4"
  bundle_rmx "$pkg" "$OUT/$4"
  echo "variants: $4 ($(wc -c < "$OUT/$4") B, id/version:" \
       "$(grep -o '"id": "[^"]*"' "$pkg/plugin.json")," \
       "$(grep -o '"version": "[^"]*"' "$pkg/plugin.json"))"
}

build_variant hello    0.1.0 0 pluginkit-hello.rmx
build_variant hello-v2 0.2.0 0 pluginkit-hello-v2.rmx
build_variant crash    0.1.0 1 pluginkit-crash.rmx

# Bad-abi leg: same bytes as hello, cpp_abi identity tampered.
rm -rf "$WORK/badabi" && mkdir -p "$WORK/badabi"
(cd "$WORK/badabi" && unzip -qo "$OUT/pluginkit-hello.rmx" \
  && mv targets/android-arm64-v8a/plugin.json targets/android-arm64-v8a/plugin.so . \
  && rm -rf bundle.json targets \
  && python3 -c "
import json
d = json.load(open('plugin.json'))
d['cpp_abi'] = 'android-000000000000000000000000-29.0-arm64-v8a-debug:libc++=1'
json.dump(d, open('plugin.json', 'w'), indent=2)")
bundle_rmx "$WORK/badabi" "$OUT/pluginkit-hello-badabi.rmx"
echo "variants: pluginkit-hello-badabi.rmx (cpp_abi tampered)"

# Legacy bridge leg: prebuilt old-bridge package, verbatim copy.
LEGACY_RMX=${LEGACY_RMX:-$ROOT/../plugin-sdk/native/example.native-hello.rmx}
[ -f "$LEGACY_RMX" ] || {
  echo "variants: legacy rmx not found: $LEGACY_RMX" >&2; exit 1; }
cp "$LEGACY_RMX" "$OUT/example.native-hello.rmx"

echo "variants: bundle ready in $OUT"
ls -l "$OUT"
sha256sum "$OUT"/*
