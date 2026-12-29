#!/bin/sh
# 备案号占位防回潮（用户 2026-12-20 定）：启动页/设置页只显示
# 示例ICP备00000000号，结绳真实备案号不得出现在源码/资源/工具里。
# 构建产物与 dist 历史包不在检查范围（旧包本就含真实号）。
set -eu
ROOT=$(cd "$(dirname "$0")/.." && pwd)
REAL='豫ICP备2023''027156'  # split so this script itself stays clean
if grep -rn "$REAL" "$ROOT/src" "$ROOT/platform" "$ROOT/resources" \
     "$ROOT/tests" "$ROOT/tools" --include='*.cpp' --include='*.h' \
     --include='*.java' --include='*.xml' --include='*.py' \
     --include='*.sh' 2>/dev/null; then
  echo "FAIL icp placeholder: real filing number found above" >&2
  exit 1
fi
COUNT=$(grep -c '示例ICP备00000000号' "$ROOT/src/app.cpp")
[ "$COUNT" -eq 2 ] || {
  echo "FAIL icp placeholder: expected 2 placeholder sites, got $COUNT" >&2
  exit 1
}
echo "PASS icp placeholder (2 sites, no real filing number)"
