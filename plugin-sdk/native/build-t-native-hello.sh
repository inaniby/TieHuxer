#!/bin/sh
# Build example.t-native-hello.rmx from the .t source with aster.
#
#   ASTER=/path/to/aster sh build-t-native-hello.sh
#   ASTER_ROPE=/path/to/基本库目录 sh build-t-native-hello.sh
#
# ASTER must point at an aster binary whose build-t supports
# --so --native-plugin (compiler branch, not yet in the shipped
# payload 28d0c73). ASTER_ROPE defaults to the payload-staged
# Linux basic library in the TieHuxer tree when present.
# Missing binary / rope / unsupported flags fail by name; there
# is no C fallback.
set -eu
HERE=$(cd "$(dirname "$0")" && pwd)
EX=$HERE/example.t-native-hello
ASTER=${ASTER:-}
if [ -z "$ASTER" ] || [ ! -x "$ASTER" ]; then
  echo "build-t-native-hello: 缺 aster 二进制：请用 ASTER=/path/to/aster 指定支持 build-t --so --native-plugin 的编译器（载荷 28d0c73 尚不支持，等合流同步）" >&2
  exit 1
fi
ROPE=${ASTER_ROPE:-$HERE/../../TieHuxer/build-android/payload/assets/compiler/stdlib-t-linux}
if [ ! -d "$ROPE" ]; then
  echo "build-t-native-hello: 基本库目录不存在：$ROPE（用 ASTER_ROPE=/path/to/基本库目录 指定）" >&2
  exit 1
fi
OUT_SO=$EX/plugin.so
rm -f "$OUT_SO"
if ! "$ASTER" build-t --so --soname plugin.so \
    --native-plugin example.t-native-hello \
    --rope "$ROPE" \
    "$EX/源代码/初始代码.t" -o "$OUT_SO"; then
  echo "build-t-native-hello: 载荷编译器不支持 .t 原生插件（build-t --so --native-plugin），等合流同步后重试；不回退 C 构建" >&2
  exit 1
fi
[ -s "$OUT_SO" ] || {
  echo "build-t-native-hello: aster 未产出 plugin.so" >&2
  exit 1
}
rm -f "$HERE/example.t-native-hello.rmx"
(cd "$EX" && zip -qr ../example.t-native-hello.rmx \
  META-INF/program.json plugin.so)
ls -l "$HERE/example.t-native-hello.rmx"
sha256sum "$HERE/example.t-native-hello.rmx"
