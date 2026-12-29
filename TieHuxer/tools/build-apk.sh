#!/bin/sh
# Manual APK pipeline: CMake/NDK + javac + d8 + aapt2 + zipalign + apksigner.
# Gradle cannot run in this VM (Java loopback/egress sockets are reset), so
# this script does exactly what the Gradle shell would: compile the C++ core,
# dex the Java shell + HuxerUI.aar classes, link resources, package, sign.
set -eu

ROOT=$(cd "$(dirname "$0")/.." && pwd)
SDK=${ANDROID_HOME:-$HOME/workspace/toolchains/android-sdk}
# SDK 0.8.0 source-built from v0.8.0 tag (no GitHub release archive yet,
# latest release is 0.7.1); 0.7.1 retained at toolchains/huxerui.
HUXERUI_HOME=${HUXERUI_HOME:-$HOME/workspace/toolchains/huxerui-0.8.0-official}
NDK=$SDK/ndk/29.0.14206865
BT=$SDK/build-tools/35.0.0
ANDROID_JAR=$SDK/platforms/android-36/android.jar
# NO_RIBBON=1: release build without the HuxerUI DEBUG ribbon, for
# side-by-side screenshot comparison with the original. The formal
# debug package is unchanged. (Release also compiles out ProbeLog.)
if [ "${NO_RIBBON:-0}" = "1" ]; then
  BUILD_TYPE=${BUILD_TYPE:-Release}
  BUILD=${BUILD_DIR:-$ROOT/build-android-noribbon}
  OUT_NAME=${OUT_NAME:-TieHuxer-noribbon.apk}
else
  BUILD=${BUILD_DIR:-$ROOT/build-android}
fi
APK_DIR=$ROOT/dist
export TMPDIR=${TMPDIR:-$HOME/workspace/toolchains/.tmp-build}
# PluginKit hpk host-tool build shells out to the huxerui CLI.
export PATH="$HOME/workspace/toolchains/jdk21/bin:$HUXERUI_HOME/bin:$PATH"
# hpk gen needs libclang: prefer the system llvm-18, fall back to
# the NDK llvm when a VM replacement cleared /usr/lib/llvm-18
# (its libclang.so symlink then dangles).
if [ -z "${HPK_LLVM_ROOT:-}" ]; then
  if [ -e /usr/lib/llvm-18/lib/libclang.so ]; then
    HPK_LLVM_ROOT=/usr/lib/llvm-18
  else
    HPK_LLVM_ROOT=$NDK/toolchains/llvm/prebuilt/linux-x86_64
    echo "build-apk: /usr/lib/llvm-18 libclang missing, HPK_LLVM_ROOT=$HPK_LLVM_ROOT" >&2
  fi
  export HPK_LLVM_ROOT
fi
# hpk links the desktop HuxerUI shared lib, which needs gtk4 at load
# time even for `hpk gen`; symbol stubs suffice when gtk4 is absent.
if [ ! -e /usr/lib/x86_64-linux-gnu/libgtk-4.so.1 ] && [ -d "$HOME/workspace/toolchains/gtk4-stubs" ]; then
  export LD_LIBRARY_PATH="$HOME/workspace/toolchains/gtk4-stubs${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
fi
mkdir -p "$TMPDIR" "$APK_DIR"

# 1. C++ core via CMake + NDK toolchain.
if [ ! -f "$BUILD/CMakeCache.txt" ]; then
  cmake -S "$ROOT" -B "$BUILD" \
    -DCMAKE_TOOLCHAIN_FILE="$NDK/build/cmake/android.toolchain.cmake" \
    -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-26 \
    -DANDROID_STL=c++_shared -DHUXERUI_HOME="$HUXERUI_HOME" \
    -DHPK_LLVM_ROOT="$HPK_LLVM_ROOT" \
    -DCMAKE_BUILD_TYPE=${BUILD_TYPE:-Debug}
fi
# PluginKit migration phase 1 (2026-12-24): STL is c++_shared; a stale
# build dir configured with c++_static must be wiped, not silently reused.
grep -q "ANDROID_STL:UNINITIALIZED=c++_shared" "$BUILD/CMakeCache.txt" || {
  echo "build-apk: $BUILD not configured with c++_shared; remove it and rebuild" >&2; exit 1; }
cmake --build "$BUILD" -j4

WORK=$BUILD/apk-work
rm -rf "$WORK"
mkdir -p "$WORK/classes" "$WORK/dex" "$WORK/stage/lib/arm64-v8a" "$WORK/stage/assets/huxerui"

# 2. Java shell: extract HuxerUI classes, generate BuildConfig, compile, dex.
(cd "$WORK" && unzip -qo "$HUXERUI_HOME/share/huxerui/platform/android/HuxerUI.aar" classes.jar)
mkdir -p "$WORK/gen/com/inanib/aster"
cat > "$WORK/gen/com/inanib/aster/BuildConfig.java" <<'EOF'
package com.inanib.aster;
public final class BuildConfig {
  public static final boolean HUXERUI_WATCH = false;
  public static final String HUXERUI_APP_LIBRARY = "tiehuxer";
}
EOF
# Lib-WebView Android adapter class (UI-022): single Java file,
# depends only on android.* + org.huxerui.* from the HuxerUI aar.
WEBVIEW_JAVA=${WEBVIEW_JAVA:-$HOME/workspace/projects/Lib-WebView/platform/android/src/main/java/org/huxerui/lib/webview/HuxerUIWebView.java}
# Lib-SecureStorage Android module (P4-G2 token vault): one Java
# file depending on androidx.biometric (its capability query calls
# BiometricManager even on the UserVerification::None tier), so
# the androidx dependency closure pre-seeded under
# toolchains/androidx (Google Maven, versions from biometric
# 1.1.0's POM) is dexed alongside.  A missing pre-seed fails the
# build instead of silently shipping a token vault that cannot
# load.
SECURESTORAGE_JAVA=${SECURESTORAGE_JAVA:-$HOME/workspace/projects/Lib-SecureStorage/platform/android/src/main/java/org/huxerui/lib/securestorage/SecureStorageModule.java}
# Lib-PluginKit Android bootstrap + worker Services (phase 1): two Java
# files from the local checkout, dexed with the shell.
PLUGINKIT_JAVA_DIR=${PLUGINKIT_JAVA_DIR:-$HOME/workspace/projects/Lib-PluginKit/platform/android/src/main/java/org/huxerui/lib/pluginkit}
ANDROIDX_DIR=${ANDROIDX_DIR:-$HOME/workspace/toolchains/androidx}
mkdir -p "$WORK/androidx"
ANDROIDX_JARS=""
for aar in "$ANDROIDX_DIR"/*.aar; do
  [ -f "$aar" ] || { echo "build-apk: no androidx AARs in $ANDROIDX_DIR" >&2; exit 1; }
  name=$(basename "$aar" .aar)
  (cd "$WORK/androidx" && unzip -qo "$aar" classes.jar && mv classes.jar "$name.jar")
  ANDROIDX_JARS="$ANDROIDX_JARS $WORK/androidx/$name.jar"
done
for jar in "$ANDROIDX_DIR"/*.jar; do
  ANDROIDX_JARS="$ANDROIDX_JARS $jar"
done
ANDROIDX_CP=$(printf '%s' "$ANDROIDX_JARS" | tr ' ' ':')
javac -source 8 -target 8 -nowarn \
  -cp "$ANDROID_JAR:$WORK/classes.jar$ANDROIDX_CP" -d "$WORK/classes" \
  "$WORK/gen/com/inanib/aster/BuildConfig.java" \
  $(find "$ROOT/platform/android/app/src/main/java" -name '*.java') \
  "$WEBVIEW_JAVA" \
  "$SECURESTORAGE_JAVA" \
  "$PLUGINKIT_JAVA_DIR/PluginKit.java" \
  "$PLUGINKIT_JAVA_DIR/WorkerService.java"
"$BT/d8" --min-api 26 --lib "$ANDROID_JAR" --output "$WORK/dex" \
  "$WORK/classes.jar" $ANDROIDX_JARS \
  $(find "$WORK/classes" -name '*.class')

# 3. Resources + manifest via aapt2.
"$BT/aapt2" compile --dir "$ROOT/platform/android/app/src/main/res" -o "$WORK/res.zip"
"$BT/aapt2" link -o "$WORK/unsigned.apk" \
  --manifest "$ROOT/platform/android/app/src/main/AndroidManifest.xml" \
  -I "$ANDROID_JAR" --min-sdk-version 26 --target-sdk-version 36 \
  --version-code ${VERSION_CODE:-1} --version-name ${VERSION_NAME:-0.1.0} "$WORK/res.zip"

# 4. Stage dex, stripped native lib, HuxerUI resources; add to APK.
cp "$WORK/dex/classes.dex" "$WORK/stage/classes.dex"
cp "$BUILD/libtiehuxer.so" "$WORK/stage/lib/arm64-v8a/libtiehuxer.so"
# PluginKit phase 1: worker runtime + Android bridge + shared STL.
# Missing any is a named build failure, never a silent omission.
for lib in libhpk_runtime.so libhpk_android.so; do
  found=$(find "$BUILD" -name "$lib" -not -path "$WORK/*" | head -1)
  [ -n "$found" ] || { echo "build-apk: $lib not found under $BUILD" >&2; exit 1; }
  cp "$found" "$WORK/stage/lib/arm64-v8a/$lib"
  "$NDK/toolchains/llvm/prebuilt/linux-x86_64/bin/llvm-strip" \
    "$WORK/stage/lib/arm64-v8a/$lib"
done
cp "$NDK/toolchains/llvm/prebuilt/linux-x86_64/sysroot/usr/lib/aarch64-linux-android/libc++_shared.so" \
  "$WORK/stage/lib/arm64-v8a/libc++_shared.so"
"$NDK/toolchains/llvm/prebuilt/linux-x86_64/bin/llvm-strip" \
  "$WORK/stage/lib/arm64-v8a/libc++_shared.so"
# PluginKit migration phase 2: legacy native bridge plugin.so,
# built against the SDK this host build published ($BUILD/sdk) in
# the same configuration so its cpp_abi identity matches. Staged
# in nativeLibraryDir; legacy-package conversion copies it in as
# the converted package's entry plugin.so next to legacy.so
# (src/pluginkit/bridge/README.md). A missing SDK or bridge build
# failure is a named build failure, never a silent omission.
BRIDGE_BUILD=$BUILD/pluginkit-bridge
BRIDGE_TYPE=$(sed -n 's/^CMAKE_BUILD_TYPE:STRING=//p' "$BUILD/CMakeCache.txt")
[ -n "$BRIDGE_TYPE" ] || BRIDGE_TYPE=Debug
[ -f "$BUILD/sdk/tiehuxer_contract.bindings.h" ] || {
  echo "build-apk: $BUILD/sdk lacks tiehuxer_contract.bindings.h; rebuild the host SDK" >&2; exit 1; }
if [ ! -f "$BRIDGE_BUILD/CMakeCache.txt" ]; then
  cmake -S "$ROOT/src/pluginkit/bridge" -B "$BRIDGE_BUILD" \
    -DCMAKE_TOOLCHAIN_FILE="$NDK/build/cmake/android.toolchain.cmake" \
    -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-26 \
    -DANDROID_STL=c++_shared -DHUXERUI_HOME="$HUXERUI_HOME" \
    -DTIEHUXER_SDK="$BUILD/sdk" -DCMAKE_BUILD_TYPE="$BRIDGE_TYPE"
fi
cmake --build "$BRIDGE_BUILD" -j4
cp "$BRIDGE_BUILD/packages/tiehuxer-pluginkit-bridge/$BRIDGE_TYPE/plugin.so" \
  "$WORK/stage/lib/arm64-v8a/libtiehuxer_pluginkit_bridge.so"
"$NDK/toolchains/llvm/prebuilt/linux-x86_64/bin/llvm-strip" \
  "$WORK/stage/lib/arm64-v8a/libtiehuxer_pluginkit_bridge.so"
"$NDK/toolchains/llvm/prebuilt/linux-x86_64/bin/llvm-strip" \
  "$WORK/stage/lib/arm64-v8a/libtiehuxer.so"
# Host export-surface guard (PluginKit phase 4): the host library's
# only dynamic entry points are JNI_OnLoad and its own Java_*
# natives, plus RTTI/vtables (_ZT*) which must stay interposed for
# UseService<T> type identity against libhpk_runtime (keeping them
# local broke initial composition: "requested root service is not
# installed", debug-889822e7 device judgement 2026-12-25).
# PluginKit's link rebind once dropped the SDK version script and
# the host exported 11,067 symbols (noribbon) / 32,187 (debug).
# Fail the package build if the version script
# (tools/tiehuxer-android.exports, applied in CMakeLists.txt) is
# lost again instead of shipping the bloat, and also fail if the
# RTTI exports disappear again.
HOST_EXPORTS=$("$NDK/toolchains/llvm/prebuilt/linux-x86_64/bin/llvm-nm" \
  -D --defined-only "$WORK/stage/lib/arm64-v8a/libtiehuxer.so" | wc -l)
HOST_EXPORTS=$(printf '%s' "$HOST_EXPORTS" | tr -d ' ')
if [ "$HOST_EXPORTS" -gt 4096 ] || [ "$HOST_EXPORTS" -lt 128 ]; then
  echo "build-apk: libtiehuxer.so exports $HOST_EXPORTS dynamic symbols (want 128..4096: Java/JNI + RTTI); host version script changed? see tools/tiehuxer-android.exports" >&2
  exit 1
fi
echo "build-apk: libtiehuxer.so dynamic exports: $HOST_EXPORTS"
# Stage the whole HuxerUI resource package: resources.bin is only the
# index; raw payloads (e.g. syntaxes/tiecode.json) are separate files.
cp -R "$BUILD/huxerui-resources/tiehuxer/package/huxerui/." \
  "$WORK/stage/assets/huxerui/"
# P4-G1 Lib-Git licenses: libgit2 (GPLv2 + linking exception) and
# mbedTLS (Apache-2.0) texts ship in assets/licenses, copied from
# the pre-seeded sources the build actually compiled.
mkdir -p "$WORK/stage/assets/licenses"
cp "$HOME/workspace/toolchains/libgit2-src/COPYING" \
  "$WORK/stage/assets/licenses/libgit2-COPYING"
cp "$HOME/workspace/toolchains/mbedtls-src/LICENSE" \
  "$WORK/stage/assets/licenses/mbedtls-LICENSE"
cp "$HOME/workspace/projects/Lib-Git/LICENSE" \
  "$WORK/stage/assets/licenses/Lib-Git-LICENSE"
cp "$HOME/workspace/projects/Lib-SecureStorage/LICENSE" \
  "$WORK/stage/assets/licenses/Lib-SecureStorage-LICENSE"
# P2 compiler payload (DECISIONS D-2): aster arm64 PIE as libaster.so
# (extractNativeLibs=true, exec from nativeLibraryDir) + payload data
# under assets/compiler/ with the stdlib-t/extra_java/依赖库 relative
# layout preserved. SKIP_PAYLOAD=1 builds a payload-less APK for fast
# UI iterations (run button then reports the payload as not ready).
if [ "${SKIP_PAYLOAD:-0}" = "1" ]; then
  echo "build-apk: SKIP_PAYLOAD=1, compiler payload NOT packaged" >&2
elif [ "${REUSE_PAYLOAD:-0}" = "1" ]; then
  # Reuse the already-staged payload verbatim (libaster + assets).
  # Use when the Aster tree has moved on / is dirty and the shipped
  # payload binary must not be rebuilt from it.
  echo "build-apk: REUSE_PAYLOAD=1, reusing staged payload" >&2
  PAYLOAD=$ROOT/build-android/payload
  # Same completeness guard as package-payload.sh: a stale staged
  # payload must not silently regress to placeholder libraries.
  REUSE_ANDROID_T=$(find "$PAYLOAD/assets/compiler/stdlib-t" -name '*.t' 2>/dev/null | wc -l)
  [ "$REUSE_ANDROID_T" -ge 79 ] || {
    echo "build-apk: staged stdlib-t has $REUSE_ANDROID_T .t files (<79), refusing REUSE_PAYLOAD" >&2
    exit 1
  }
  for f in 控制台.t 文件操作.t 时间操作.t 工具类.t 基本类型.t 数据结构.t 多线程.t 系统操作.t 网络操作.t 动态库.t ASTER-READY; do
    [ -f "$PAYLOAD/assets/compiler/stdlib-t-linux/$f" ] || {
      echo "build-apk: staged stdlib-t-linux/$f missing, refusing REUSE_PAYLOAD" >&2
      exit 1
    }
  done
  [ -f "$PAYLOAD/assets/compiler/stdlib-t-webpage/ASTER-READY" ] || {
    echo "build-apk: staged stdlib-t-webpage/ASTER-READY missing, refusing REUSE_PAYLOAD" >&2
    exit 1
  }
  REUSE_WEB_T=$(find "$PAYLOAD/assets/compiler/stdlib-t-webpage" -name '*.t' 2>/dev/null | wc -l)
  [ "$REUSE_WEB_T" -ge 3 ] || {
    echo "build-apk: staged stdlib-t-webpage has $REUSE_WEB_T .t files (<3), refusing REUSE_PAYLOAD" >&2
    exit 1
  }
  cp "$PAYLOAD/lib/arm64-v8a/libaster.so" \
    "$WORK/stage/lib/arm64-v8a/libaster.so"
  mkdir -p "$WORK/stage/assets/compiler"
  cp -R "$PAYLOAD/assets/compiler/." "$WORK/stage/assets/compiler/"
else
  sh "$ROOT/tools/package-payload.sh"
  PAYLOAD=$ROOT/build-android/payload
  cp "$PAYLOAD/lib/arm64-v8a/libaster.so" \
    "$WORK/stage/lib/arm64-v8a/libaster.so"
  mkdir -p "$WORK/stage/assets/compiler"
  cp -R "$PAYLOAD/assets/compiler/." "$WORK/stage/assets/compiler/"
fi
(cd "$WORK/stage" && zip -qr "$WORK/unsigned.apk" classes.dex lib assets)

# 5. Align + sign with a persistent debug key.
KEYSTORE=${KEYSTORE:-$HOME/workspace/toolchains/debug.keystore}
KS_PASS=${KS_PASS:-android}
OUT_NAME=${OUT_NAME:-TieHuxer-debug.apk}
if [ ! -f "$KEYSTORE" ]; then
  keytool -genkeypair -keystore "$KEYSTORE" -storepass android -keypass android \
    -alias androiddebugkey -keyalg RSA -keysize 2048 -validity 10000 \
    -dname "CN=Android Debug,O=TieHuxer,C=CN"
fi
"$BT/zipalign" -f 4 "$WORK/unsigned.apk" "$WORK/aligned.apk"
"$BT/apksigner" sign --ks "$KEYSTORE" \
  --v1-signing-enabled true --v2-signing-enabled true --v3-signing-enabled true \
  --ks-pass pass:$KS_PASS --key-pass pass:$KS_PASS \
  --out "$APK_DIR/$OUT_NAME" "$WORK/aligned.apk"
"$BT/apksigner" verify "$APK_DIR/$OUT_NAME"
"$BT/aapt2" dump badging "$APK_DIR/$OUT_NAME" | head -5
ls -lh "$APK_DIR/$OUT_NAME"
sha256sum "$APK_DIR/$OUT_NAME"
# User naming rule (2026-12-18): dist artifacts also carry an
# md5-suffixed copy TieHuxer-<kind>-<md5 first 8>.apk so builds
# are distinguishable by filename; report full md5 + sha256.
MD5=$(md5sum "$APK_DIR/$OUT_NAME" | cut -d' ' -f1)
MD5_NAME=$(printf '%s' "$OUT_NAME" | sed "s/\.apk$/-$(printf '%s' "$MD5" | cut -c1-8).apk/")
cp -f "$APK_DIR/$OUT_NAME" "$APK_DIR/$MD5_NAME"
echo "md5 $MD5  $APK_DIR/$MD5_NAME"
