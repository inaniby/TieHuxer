#!/usr/bin/env python3
"""Pack a TieHuxer script plugin directory into a .rmx bundle.

Self-checks before packing: META-INF/program.json parses,
minSupport is exactly 3 (1/2 are legacy 结绳 plugins, rejected),
engine is script/component/native, entry file exists. Prints the
bundle sha256; install approval binds these exact bytes.
"""
import hashlib
import json
import os
import sys
import zipfile


def main() -> int:
    if len(sys.argv) != 2:
        print("usage: pack-plugin.py <plugin-dir>", file=sys.stderr)
        return 2
    root = sys.argv[1]
    manifest_path = os.path.join(root, "META-INF", "program.json")
    if not os.path.isfile(manifest_path):
        print(f"缺少清单：{manifest_path}", file=sys.stderr)
        return 1
    with open(manifest_path, encoding="utf-8") as f:
        manifest = json.load(f)
    errors = []
    if manifest.get("minSupport") != 3:
        errors.append(
            f"minSupport 必须恰为 3（收到 {manifest.get('minSupport')}；"
            "1/2 是结绳旧插件，不兼容）")
    if manifest.get("engine") not in ("script", "component", "native"):
        errors.append(f"engine 不合法：{manifest.get('engine')}")
    entry = manifest.get("main", "main.t")
    if not os.path.isfile(os.path.join(root, entry)):
        errors.append(f"入口文件不存在：{entry}")
    if not manifest.get("id"):
        errors.append("清单缺少 id")
    if errors:
        for e in errors:
            print("自检失败：" + e, file=sys.stderr)
        return 1
    out = os.path.join(os.path.dirname(os.path.abspath(root.rstrip("/"))),
                       manifest["id"] + ".rmx")
    files = []
    for dirpath, _dirs, names in os.walk(root):
        for name in names:
            full = os.path.join(dirpath, name)
            files.append(os.path.relpath(full, root))
    files.sort()
    with zipfile.ZipFile(out, "w", zipfile.ZIP_DEFLATED) as z:
        for rel in files:
            z.write(os.path.join(root, rel), rel)
    digest = hashlib.sha256(open(out, "rb").read()).hexdigest()
    print(f"已打包 {out}（{len(files)} 文件）sha256={digest}")
    print("安装：插件页导入 → inspect → 批准（绑摘要+档位+授权）→ 启用")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
