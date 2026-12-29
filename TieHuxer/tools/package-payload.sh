#!/bin/sh
# P2 compiler payload packaging (DECISIONS D-2, approved 2026-12-16).
#
# Builds aster as an Android arm64 PIE executable (NDK clang, zero source
# changes; read-only build of the Aster tree) and stages:
#
#   <stage>/lib/arm64-v8a/libaster.so   aster PIE (extractNativeLibs=true,
#                                       exec from nativeLibraryDir)
#   <stage>/assets/compiler/runtime/    src/runtime (td_runtime_*.ast)
#   <stage>/assets/compiler/hal/        src/hal (sibling of runtime;
#                                       aster reads <runtime>/../hal)
#   <stage>/assets/compiler/android.jar slimmed platform jar (~9.5MB)
#   <stage>/assets/compiler/stdlib-t/   .t basic library (79 files)
#   <stage>/assets/compiler/stdlib-t-linux/   Linux basic library
#     (adapted library from Aster branch stdlib-t-linux, tip
#     73ba161 at delivery, + ASTER-READY marker generated here --
#     the branch library carries no marker in-tree. That branch is
#     aster-t + the Linux commit only, so the Android payload data
#     is unchanged. Until it merges, ASTER_SRC defaults to its
#     worktree below when present; an explicit ASTER_SRC wins.)
#   <stage>/assets/compiler/stdlib-t-webpage/ webpage basic library
#     (Aster-tree adapted dir if present, else an empty placeholder
#     dir -- user decision 2026-12-17: do NOT ship the original
#     结绳 .tlb; see payload/PROVENANCE.md. Host gates Linux/webpage
#     builds on the ASTER-READY marker.)
#   <stage>/assets/compiler/extra_java/ @外部Java文件 targets
#   <stage>/assets/compiler/extra_xml/  @外部XML文件 targets
#   <stage>/assets/compiler/依赖库/      @外部依赖库 targets (aar/jar)
#   <stage>/assets/compiler/绳包/HuxerUI基本库/
#                                       HUI rope official copy
#                                       (stage-G shape: 绳包.json +
#                                       README/组件元数据/组件目录 +
#                                       源代码/*.t 21 files, from
#                                       compiler-tree stdlib-t-hui/;
#                                       opt-in per project, host
#                                       materializes on reference)
#   <stage>/assets/compiler/VERSION     payload version stamp
#
# The stdlib-t / extra_java / extra_xml / 依赖库 relative layout is
# preserved verbatim: basic-library annotations resolve ../../extra_java
# and ../../依赖库 relative to the declaring .t file. First run extracts
# assets/compiler/ to <data>/compiler/ (Java shell, InstallService) and
# the host sets ASTER_KEY_DIR=<data>/keys for stable signing keys.
#
# Usage: package-payload.sh [stage-dir]
# Env: ASTER_SRC, ANDROID_JAR_SLIM, FORCE=1 (rebuild aster binary).
set -eu

ROOT=$(cd "$(dirname "$0")/.." && pwd)
SDK=${ANDROID_HOME:-$HOME/workspace/toolchains/android-sdk}
NDK=$SDK/ndk/29.0.14206865
# stdlib-t-linux merged into main (fe4f4d5, 2026-12-18) and
# stdlib-t-webpage merged into main (583b8d2, 2026-12-20,
# Linux rope-package ten-file library 92f5a1d);
# default ASTER_SRC to the main-line tree (baseline-main
# worktree on main) so a plain build-apk run stages the current
# compiler + adapted Linux/webpage libraries, no branch
# worktree or ASTER_WEB_SRC needed. Explicit ASTER_SRC wins.
if [ -z "${ASTER_SRC:-}" ] && \
   [ -f "$HOME/workspace/aster-adapt-t/p1-work/baseline-main/stdlib-t-linux/控制台.t" ]; then
  ASTER_SRC=$HOME/workspace/aster-adapt-t/p1-work/baseline-main
  echo "package-payload: ASTER_SRC defaults to main-line tree (baseline-main)"
fi
ASTER_SRC=${ASTER_SRC:-$HOME/workspace/projects/Aster}
ANDROID_JAR_SLIM=${ANDROID_JAR_SLIM:-$HOME/workspace/aster-tiecode-plugin/tools/android.jar}
STAGE=${1:-$ROOT/build-android/payload}
OBJDIR=$ROOT/build-android/payload-obj
CXX=$NDK/toolchains/llvm/prebuilt/linux-x86_64/bin/aarch64-linux-android26-clang++
STRIP=$NDK/toolchains/llvm/prebuilt/linux-x86_64/bin/llvm-strip
export TMPDIR=${TMPDIR:-$HOME/workspace/toolchains/.tmp-build}
mkdir -p "$TMPDIR" "$STAGE/lib/arm64-v8a" "$STAGE/assets/compiler" "$OBJDIR"

[ -d "$ASTER_SRC/src" ] || { echo "package-payload: ASTER_SRC=$ASTER_SRC not found" >&2; exit 1; }
[ -f "$ANDROID_JAR_SLIM" ] || { echo "package-payload: slim android.jar not found: $ANDROID_JAR_SLIM" >&2; exit 1; }

# 1. aster arm64 PIE. TU list is read from Aster's CMakeLists so the
#    payload never drifts from the compiler's own build definition.
SOURCES=$(sed -n 's/^add_executable(aster \(.*\))$/\1/p' "$ASTER_SRC/CMakeLists.txt")
[ -n "$SOURCES" ] || { echo "package-payload: cannot parse TU list from CMakeLists.txt" >&2; exit 1; }
LIBASTER=$STAGE/lib/arm64-v8a/libaster.so
REV=$(git -C "$ASTER_SRC" rev-parse --short HEAD 2>/dev/null || echo unknown)
# Object cache is keyed by TU path + mtime only: switching ASTER_SRC
# (e.g. aster-t <-> stdlib-t-linux worktree) can leave objects built
# from the other tree looking fresh. Stamp the cache with
# src@rev and drop it on any change.
SRC_STAMP=$OBJDIR/.aster-src-stamp
need_build=0
if [ "$(cat "$SRC_STAMP" 2>/dev/null)" != "$ASTER_SRC@$REV" ]; then
  echo "package-payload: aster source changed ($ASTER_SRC@$REV), clearing object cache"
  rm -f "$OBJDIR"/*.o
  need_build=1
fi
[ "${FORCE:-0}" = "1" ] && need_build=1
[ -f "$LIBASTER" ] || need_build=1
if [ "$need_build" = "0" ]; then
  for src in $SOURCES; do
    if [ "$ASTER_SRC/$src" -nt "$LIBASTER" ]; then need_build=1; break; fi
  done
fi
if [ "$need_build" = "1" ]; then
  echo "package-payload: building aster arm64 PIE from $ASTER_SRC"
  # Per-TU objects cached in $OBJDIR; only stale TUs recompile.
  export CXX ASTER_SRC OBJDIR
  OBJS=""
  # xargs parallel compile (aster.cpp is the long pole; 3 jobs keep RAM sane).
  printf '%s\n' $SOURCES | xargs -P 3 -I{} sh -c '
    src=$1
    obj=$OBJDIR/$(echo "$src" | tr "/" "_").o
    if [ ! -f "$obj" ] || [ "$ASTER_SRC/$src" -nt "$obj" ]; then
      "$CXX" -std=c++17 -O2 -fPIE -ffunction-sections -fdata-sections \
        -I"$ASTER_SRC/src" -c "$ASTER_SRC/$src" -o "$obj" || exit 1
    fi
  ' _ {}
  for src in $SOURCES; do
    OBJS="$OBJS $OBJDIR/$(echo "$src" | tr '/' '_').o"
  done
  "$CXX" -pie -static-libstdc++ -Wl,--gc-sections -o "$LIBASTER" $OBJS
  "$STRIP" "$LIBASTER"
  printf '%s\n' "$ASTER_SRC@$REV" > "$SRC_STAMP"
else
  echo "package-payload: libaster.so up to date (FORCE=1 to rebuild)"
fi

# 2. Payload data, relative layout verbatim.
COMPILER_ASSETS=$STAGE/assets/compiler
rm -rf "$COMPILER_ASSETS/runtime" "$COMPILER_ASSETS/hal" \
  "$COMPILER_ASSETS/stdlib-t" "$COMPILER_ASSETS/stdlib-t-linux" \
  "$COMPILER_ASSETS/stdlib-t-webpage" "$COMPILER_ASSETS/extra_java" \
  "$COMPILER_ASSETS/extra_xml" "$COMPILER_ASSETS/依赖库" \
  "$COMPILER_ASSETS/绳包"
cp -R "$ASTER_SRC/src/runtime" "$COMPILER_ASSETS/runtime"
cp -R "$ASTER_SRC/src/hal" "$COMPILER_ASSETS/hal"
cp -R "$ASTER_SRC/stdlib-t" "$COMPILER_ASSETS/stdlib-t"
# Linux/webpage basic libraries: compiler-side adapted dir in the
# Aster tree wins when present; otherwise stage an empty
# placeholder so the payload location and host library selection
# exist (payload/PROVENANCE.md). The original 结绳 .tlb is NOT
# shipped (user decision 2026-12-17); no ASTER-READY marker means
# the host fails those builds closed by name.
for lib in linux webpage; do
  # ASTER_LINUX_SRC: stage the Linux library from another tree when
  # ASTER_SRC (e.g. aster-t c1430c4) has no stdlib-t-linux yet but
  # the unmerged stdlib-t-linux branch does. Binary/data stay ASTER_SRC.
  LIB_SRC=$ASTER_SRC
  if [ "$lib" = linux ] && [ -n "${ASTER_LINUX_SRC:-}" ]; then
    LIB_SRC=$ASTER_LINUX_SRC
  fi
  if [ "$lib" = webpage ] && [ -n "${ASTER_WEB_SRC:-}" ]; then
    LIB_SRC=$ASTER_WEB_SRC
  fi
  if [ -d "$LIB_SRC/stdlib-t-$lib" ]; then
    cp -R "$LIB_SRC/stdlib-t-$lib" "$COMPILER_ASSETS/stdlib-t-$lib"
    echo "package-payload: stdlib-t-$lib from Aster tree (adapted)"
    if [ "$lib" = linux ] || [ "$lib" = webpage ]; then
      # Fail closed: an empty/partial dir must not open the host
      # gate. Branch libraries carry no ASTER-READY in-tree, so
      # generate it here and say so in the marker itself.
      if [ "$lib" = linux ]; then
        [ -f "$COMPILER_ASSETS/stdlib-t-linux/控制台.t" ] || {
          echo "package-payload: stdlib-t-linux present but 控制台.t missing, refusing to stage" >&2
          exit 1
        }
      else
        ls "$COMPILER_ASSETS/stdlib-t-webpage"/*.t >/dev/null 2>&1 || {
          echo "package-payload: stdlib-t-webpage present but no .t files, refusing to stage" >&2
          exit 1
        }
      fi
      if [ ! -f "$COMPILER_ASSETS/stdlib-t-$lib/ASTER-READY" ]; then
        printf '%s\n' "adapted $lib basic library from Aster tree @ $REV; ASTER-READY generated by TieHuxer tools/package-payload.sh (branch library carries no marker in-tree). See TieHuxer/payload/PROVENANCE.md." \
          > "$COMPILER_ASSETS/stdlib-t-$lib/ASTER-READY"
        echo "package-payload: generated stdlib-t-$lib/ASTER-READY (branch has no marker)"
      fi
    fi
  elif [ "$lib" = linux ] || [ "$lib" = webpage ]; then
    # Guard (2026-12-18): a missing dir means the payload silently
    # regressed to placeholder (5724563e shipped README-only).
    # Fail closed, never stage it. Both libraries are in main
    # since 583b8d2, so a missing dir means a stale/wrong tree.
    echo "package-payload: stdlib-t-$lib missing in $LIB_SRC, refusing placeholder payload" >&2
    exit 1
  else
    mkdir -p "$COMPILER_ASSETS/stdlib-t-$lib"
    # Placeholder file so the dir survives APK zip + asset extraction.
    printf '%s\n' "等待编译器分支适配版基本库（Aster 树 stdlib-t-$lib + ASTER-READY 标记）；原版结绳 .tlb 不进包。见 TieHuxer/payload/PROVENANCE.md。" \
      > "$COMPILER_ASSETS/stdlib-t-$lib/README.txt"
    echo "package-payload: WARNING stdlib-t-$lib placeholder only (no ASTER-READY; host fails $lib builds closed)" >&2
  fi
done
cp -R "$ASTER_SRC/extra_java" "$COMPILER_ASSETS/extra_java"
cp -R "$ASTER_SRC/extra_xml" "$COMPILER_ASSETS/extra_xml"
cp -R "$ASTER_SRC/依赖库" "$COMPILER_ASSETS/依赖库"
cp "$ANDROID_JAR_SLIM" "$COMPILER_ASSETS/android.jar"
# HUI rope official copy: compiler tree keeps stdlib-t-hui/ flat;
# the payload carries the stage-G rope shape so the host can
# materialize 绳包/HuxerUI基本库 verbatim and --hui discovery finds
# the project copy. 脏矩形设计.md is a design note, not in the
# 24-file sync set, and stays out. Fail closed on a missing tree
# or any file whose sha256 disagrees with 绳包.json.
[ -d "$ASTER_SRC/stdlib-t-hui" ] || {
  echo "package-payload: stdlib-t-hui missing in $ASTER_SRC, refusing payload without HUI rope" >&2
  exit 1
}
HUI_DEST="$COMPILER_ASSETS/绳包/HuxerUI基本库"
mkdir -p "$HUI_DEST/源代码"
cp "$ASTER_SRC/stdlib-t-hui"/*.t "$HUI_DEST/源代码/"
for f in 绳包.json README.md 组件元数据.json 组件目录.md; do
  cp "$ASTER_SRC/stdlib-t-hui/$f" "$HUI_DEST/$f"
done
python3 - "$HUI_DEST" <<'PYEOF'
import hashlib, json, pathlib, sys
dest = pathlib.Path(sys.argv[1])
manifest = json.loads((dest / "绳包.json").read_text())
files = manifest["files"]
assert len(files) == 24, f"HUI sync set {len(files)} != 24"
for entry in files:
    path = dest / entry["path"]
    data = path.read_bytes()
    assert len(data) == entry["bytes"], f"{entry['path']} bytes"
    assert hashlib.sha256(data).hexdigest() == entry["sha256"], entry["path"]
print(f"package-payload: HUI rope 24 files sha256 verified vs 绳包.json (version {manifest['version']})")
PYEOF
# Payload completeness guard (2026-12-18): never silently ship a
# placeholder/partial library again. Android basic library is 79
# .t files; Linux is the 3 named files + ASTER-READY marker.
ANDROID_T=$(find "$COMPILER_ASSETS/stdlib-t" -name '*.t' | wc -l)
[ "$ANDROID_T" -ge 79 ] || {
  echo "package-payload: stdlib-t has $ANDROID_T .t files (<79), refusing payload" >&2
  exit 1
}
for f in 控制台.t 文件操作.t 时间操作.t 工具类.t 基本类型.t 数据结构.t 多线程.t 系统操作.t 网络操作.t 动态库.t ASTER-READY; do
  [ -f "$COMPILER_ASSETS/stdlib-t-linux/$f" ] || {
    echo "package-payload: stdlib-t-linux/$f missing, refusing payload" >&2
    exit 1
  }
done
[ -f "$COMPILER_ASSETS/stdlib-t-webpage/ASTER-READY" ] || {
  echo "package-payload: stdlib-t-webpage/ASTER-READY missing, refusing payload" >&2
  exit 1
}
WEB_T=$(find "$COMPILER_ASSETS/stdlib-t-webpage" -name '*.t' | wc -l)
[ "$WEB_T" -ge 2 ] || {
  echo "package-payload: stdlib-t-webpage has $WEB_T .t files (<2), refusing payload" >&2
  exit 1
}
DIRTY=$(git -C "$ASTER_SRC" status --porcelain -- src stdlib-t stdlib-t-linux stdlib-t-webpage stdlib-t-hui extra_java extra_xml 依赖库 2>/dev/null | head -1)
# Version stamp drives first-run extraction: re-extract when it changes.
# Include libaster size+hash so a rebuilt binary with same rev still
# refreshes the data payload that ships beside it.
HASH=$(sha256sum "$LIBASTER" | cut -c1-16)
# Linux/webpage library content hash: payload data changes must
# re-trigger first-run extraction even when aster/libaster are same.
LIBHASH=$(cd "$COMPILER_ASSETS" && find stdlib-t-linux stdlib-t-webpage 绳包 \
  -type f | sort | xargs sha256sum | sha256sum | cut -c1-16)
printf 'aster=%s%s+libaster=%s+tlb=%s\n' "$REV" "${DIRTY:++dirty}" "$HASH" \
  "$LIBHASH" > "$COMPILER_ASSETS/VERSION"

echo "package-payload: staged at $STAGE"
du -sh "$LIBASTER" "$COMPILER_ASSETS/runtime" "$COMPILER_ASSETS/hal" \
  "$COMPILER_ASSETS/android.jar" "$COMPILER_ASSETS/stdlib-t" \
  "$COMPILER_ASSETS/stdlib-t-linux" "$COMPILER_ASSETS/stdlib-t-webpage" \
  "$COMPILER_ASSETS/extra_java" "$COMPILER_ASSETS/extra_xml" \
  "$COMPILER_ASSETS/依赖库" "$COMPILER_ASSETS/绳包"
for lib in stdlib-t stdlib-t-linux stdlib-t-webpage; do
  find "$COMPILER_ASSETS/$lib" -name '*.t' | wc -l | \
    xargs echo "package-payload: $lib .t files:"
done
cat "$COMPILER_ASSETS/VERSION"
