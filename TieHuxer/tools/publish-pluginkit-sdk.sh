#!/bin/sh
# Publish the TieHuxer native PluginKit SDK v8 as a distributable
# directory + tarball (migration phase 3, design
# research/PLUGIN-KIT-MIGRATION-DESIGN-20261224.md section 5).
#
# Inputs (all local, nothing downloaded):
#   - a host build dir whose sdk/ was published by hpk_add_sdk
#     (default: build-android-pluginkit2-noribbon, then
#     build-android-pluginkit2; override with --host-build DIR
#     or $TIEHUXER_HOST_BUILD)
#   - plugin-sdk/native/pluginkit/ (docs + example, source of
#     truth in this repo)
#   - ~/workspace/projects/Lib-PluginKit/LICENSE (MIT text)
#
# Output (default TieHuxer/dist/):
#   tiehuxer-pluginkit-sdk-v8/          assembled SDK directory
#   tiehuxer-pluginkit-sdk-v8.tar.gz    same, tarred
#   tiehuxer-pluginkit-sdk-v8.tar.gz.sha256
#
# Fail-closed rules, each a named error, never a silent omission:
#   - every required SDK file must exist in the host build;
#   - the published contract header must match
#     src/pluginkit/sdk/tiehuxer_contract.h byte for byte
#     (a stale build must not ship stale bindings);
#   - bindings must mention all eleven contract IDs;
#   - a debug cpp_abi identity is refused unless --allow-debug
#     (external distribution is release/noribbon only);
#   - the shipped example must stay the typed shape
#     (TypedMenuAction + tiehuxer.menu-action.typed), in sync
#     with TieHuxer/examples/pluginkit-hello.
set -eu

ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
REPO=$(CDPATH= cd -- "$ROOT/.." && pwd)
SDK_SRC="$REPO/plugin-sdk/native/pluginkit"
OUT_DIR="$ROOT/dist"
HOST_BUILD=${TIEHUXER_HOST_BUILD:-}
ALLOW_DEBUG=0

while [ $# -gt 0 ]; do
  case "$1" in
    --host-build) HOST_BUILD=$2; shift 2 ;;
    --out) OUT_DIR=$2; shift 2 ;;
    --allow-debug) ALLOW_DEBUG=1; shift ;;
    -h|--help)
      echo "usage: $0 [--host-build DIR] [--out DIR] [--allow-debug]" >&2
      exit 0 ;;
    *) echo "publish-pluginkit-sdk: unknown argument: $1" >&2; exit 2 ;;
  esac
done

if [ -z "$HOST_BUILD" ]; then
  for cand in "$ROOT/build-android-pluginkit2-noribbon" \
              "$ROOT/build-android-pluginkit2"; do
    if [ -f "$cand/sdk/cpp-abi.txt" ]; then HOST_BUILD=$cand; break; fi
  done
fi
[ -n "$HOST_BUILD" ] && [ -d "$HOST_BUILD/sdk" ] || {
  echo "publish-pluginkit-sdk: no host build sdk/ found; build the host first or pass --host-build DIR" >&2
  exit 1; }
SDK_BUILD="$HOST_BUILD/sdk"

# Explicit file list: never glob the build sdk dir (stale files
# from earlier contract layouts must not leak into the release).
REQUIRED="
PluginKit.cmake
PluginKitAndroid.cmake
cpp-abi.txt
tiehuxer_contract.h
tiehuxer_contract.bindings.h
tiehuxer_contract.host.h
tiehuxer_contract.contract.json
huxerui/pluginkit.h
huxerui/pluginkit/contract.h
huxerui/pluginkit/plugin.h
huxerui/pluginkit/detail/abi.h
huxerui/pluginkit/detail/extension.h
huxerui/pluginkit/detail/invocation.h
huxerui/pluginkit/detail/platform.h
huxerui/pluginkit/detail/remote_view.h
huxerui/pluginkit/detail/streams.h
huxerui/pluginkit/detail/wire.h
runtime/arm64-v8a/libhpk_runtime.so
"
missing=0
for f in $REQUIRED; do
  if [ ! -f "$SDK_BUILD/$f" ]; then
    echo "publish-pluginkit-sdk: host SDK missing $f (under $SDK_BUILD); rebuild the host SDK" >&2
    missing=1
  fi
done
[ "$missing" -eq 0 ] || exit 1

for f in README.md PACKAGING.md \
         example/pluginkit-hello/CMakeLists.txt \
         example/pluginkit-hello/hello.cpp \
         example/pluginkit-hello/plugin.json.in \
         example/pluginkit-hello/README.md; do
  [ -f "$SDK_SRC/$f" ] || {
    echo "publish-pluginkit-sdk: plugin-sdk source missing $f (under $SDK_SRC)" >&2
    exit 1; }
done

# The shipped example is the typed shape, kept in sync with
# TieHuxer/examples/pluginkit-hello; refuse to publish a drift
# back to the bridge MenuAction::Call form.
grep -q "TypedMenuAction" \
    "$SDK_SRC/example/pluginkit-hello/hello.cpp" && \
grep -q '"tiehuxer.menu-action.typed"' \
    "$SDK_SRC/example/pluginkit-hello/plugin.json.in" || {
  echo "publish-pluginkit-sdk: example/pluginkit-hello is not the typed shape (want TypedMenuAction + tiehuxer.menu-action.typed, synced with TieHuxer/examples/pluginkit-hello)" >&2
  exit 1; }

cmp -s "$ROOT/src/pluginkit/sdk/tiehuxer_contract.h" \
       "$SDK_BUILD/tiehuxer_contract.h" || {
  echo "publish-pluginkit-sdk: published tiehuxer_contract.h differs from src/pluginkit/sdk/tiehuxer_contract.h; rebuild the host so bindings match the contract" >&2
  exit 1; }

for id in tiehuxer.contract.menu-action tiehuxer.contract.language \
          tiehuxer.contract.toolchain tiehuxer.contract.build-task \
          tiehuxer.contract.menu-action.typed \
          tiehuxer.contract.language.typed \
          tiehuxer.contract.toolchain.typed \
          tiehuxer.contract.build-task.typed \
          tiehuxer.host.diagnostics tiehuxer.host.progress \
          tiehuxer.host.workspace tiehuxer.host.complete \
          tiehuxer.host.editor tiehuxer.host.designer \
          tiehuxer.host.project; do
  grep -q "$id" "$SDK_BUILD/tiehuxer_contract.bindings.h" || {
    echo "publish-pluginkit-sdk: bindings lack contract $id; regenerate the host SDK (hpk gen)" >&2
    exit 1; }
done

CPP_ABI=$(cat "$SDK_BUILD/cpp-abi.txt")
case "$CPP_ABI" in
  *-debug:*)
    if [ "$ALLOW_DEBUG" -ne 1 ]; then
      echo "publish-pluginkit-sdk: cpp_abi is a debug identity ($CPP_ABI); external SDK must come from the release/noribbon host build (or pass --allow-debug for local verification only)" >&2
      exit 1
    fi
    echo "publish-pluginkit-sdk: WARNING debug cpp_abi identity, local verification only: $CPP_ABI" >&2
    ;;
esac

LICENSE_SRC="$HOME/workspace/projects/Lib-PluginKit/LICENSE"
[ -f "$LICENSE_SRC" ] || {
  echo "publish-pluginkit-sdk: Lib-PluginKit LICENSE not found at $LICENSE_SRC" >&2
  exit 1; }

NAME=tiehuxer-pluginkit-sdk-v8
STAGE="$OUT_DIR/$NAME"
rm -rf "$STAGE"
mkdir -p "$STAGE/example/pluginkit-hello" "$STAGE/runtime" \
         "$STAGE/licenses"

for f in $REQUIRED; do
  mkdir -p "$STAGE/$(dirname "$f")"
  cp "$SDK_BUILD/$f" "$STAGE/$f"
done
cp "$SDK_SRC/README.md" "$SDK_SRC/PACKAGING.md" "$STAGE/"
cp "$SDK_SRC/example/pluginkit-hello/CMakeLists.txt" \
   "$SDK_SRC/example/pluginkit-hello/hello.cpp" \
   "$SDK_SRC/example/pluginkit-hello/plugin.json.in" \
   "$SDK_SRC/example/pluginkit-hello/README.md" \
   "$STAGE/example/pluginkit-hello/"
cp "$LICENSE_SRC" "$STAGE/licenses/Lib-PluginKit-LICENSE"

# The runtime .so ships in the SDK for link time only
# (hpk_add_plugin imports sdk/runtime/<abi>/libhpk_runtime.so);
# strip the copy so the tarball is not dominated by debug info.
STRIP=${LLVM_STRIP:-}
if [ -z "$STRIP" ]; then
  for cand in llvm-strip llvm-strip-18 \
      "$HOME/workspace/toolchains/android-sdk/ndk/29.0.14206865/toolchains/llvm/prebuilt/linux-x86_64/bin/llvm-strip"; do
    if command -v "$cand" >/dev/null 2>&1 || [ -x "$cand" ]; then
      STRIP=$cand; break
    fi
  done
fi
[ -n "$STRIP" ] || {
  echo "publish-pluginkit-sdk: llvm-strip not found (set LLVM_STRIP); refusing to ship an unstripped runtime" >&2
  exit 1; }
"$STRIP" "$STAGE/runtime/arm64-v8a/libhpk_runtime.so"

cat > "$STAGE/runtime/README.md" <<'EOF'
# runtime 说明

runtime/arm64-v8a/libhpk_runtime.so 随 SDK 发布只供链接期
使用（hpk_add_plugin 以 imported library 引用它）。
插件包不带 runtime：libhpk_runtime.so、libhpk_android.so、
libc++_shared.so 由宿主 APK 随包发布，worker 进程加载；
plugin.so 以 ANDROID_STL=c++_shared 链接，不要静态链 STL，
不要把 libc++_shared.so 或 runtime .so 打进 .rmx。
详见 SDK 根 README.md。
EOF

cat > "$STAGE/VERSION.txt" <<EOF
tiehuxer-pluginkit-sdk v8
cpp_abi: $CPP_ABI
target: android-arm64-v8a
host_build: $HOST_BUILD
EOF

# Manifest of per-file hashes so a receiver can verify the tree
# without trusting the tarball alone.
(cd "$STAGE" && find . -type f ! -name MANIFEST.sha256 -print0 \
  | sort -z | xargs -0 sha256sum > MANIFEST.sha256)

mkdir -p "$OUT_DIR"
tar -czf "$OUT_DIR/$NAME.tar.gz" -C "$OUT_DIR" "$NAME"
(cd "$OUT_DIR" && sha256sum "$NAME.tar.gz" > "$NAME.tar.gz.sha256")

echo "publish-pluginkit-sdk: $STAGE"
echo "publish-pluginkit-sdk: $OUT_DIR/$NAME.tar.gz"
echo "publish-pluginkit-sdk: cpp_abi $CPP_ABI"
cat "$OUT_DIR/$NAME.tar.gz.sha256"
