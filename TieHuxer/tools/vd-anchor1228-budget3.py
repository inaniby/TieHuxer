#!/usr/bin/env python3
"""anchor1228 budget leg: manifest default=1 after uninstall.

Settings UI integer stepper moves by 1 (1048576 -> 1048575 proven)
and the value is not text-editable, so reaching < DEX size via UI
is impractical; the gate itself is judged with default=1.
"""
import importlib.util
import os
import sys
import time

spec = importlib.util.spec_from_file_location(
    "judge", os.path.expanduser("~/anchor1228/vd-anchor1228-judge.py"))
j = importlib.util.module_from_spec(spec)
spec.loader.exec_module(j)
vd = j.vd
PROJ = j.PROJ


def main():
    if j.plugin_page():
        print("UNINSTALL_OLD", vd.step_uninstall("构建细锚点（示例插件）"),
              flush=True)
    if not j.goto_home():
        print("ITEM over_budget_stops_no_package FAIL no-home", flush=True)
        return 1
    vd.step_swap_plugin("AnchorPlugin1228", "build-anchors")
    mani = os.path.join(PROJ, "AnchorPlugin1228/META-INF/program.json")
    with open(mani, encoding="utf-8") as f:
        text = f.read()
    assert '"default":1048576' in text, text[:200]
    with open(mani, "w", encoding="utf-8") as f:
        f.write(text.replace('"default":1048576', '"default":1'))
    if not j.open_project("AnchorPlugin1228"):
        print("ITEM over_budget_stops_no_package FAIL open", flush=True)
        return 1
    if not j.run_config("调试运行"):
        print("ITEM over_budget_stops_no_package FAIL run-config", flush=True)
        return 1
    j.approve_if_present(180)
    node = j.wait_any(["已直装并启用", "已安装启用"], 300)
    print("INSTALLED_BUDGET1", bool(node), j.labels_tail(30), flush=True)
    if not node:
        print("ITEM over_budget_stops_no_package FAIL install", flush=True)
        return 1
    before = j.apk_mtimes("AnchorApp1228")
    dex_path = os.path.join(PROJ, "AnchorApp1228/build/dex-report.txt")
    if os.path.exists(dex_path):
        os.remove(dex_path)
    dex_mtime = 0
    if not j.open_project("AnchorApp1228") or \
            not j.run_config("调试打包运行"):
        print("ITEM over_budget_stops_no_package FAIL build-start",
              flush=True)
        return 1
    node0, _ = vd.wait_text("取消构建", 90)
    print("BUILD_STARTED", bool(node0), flush=True)
    j.wait_gone("取消构建", 900)
    time.sleep(3)
    all_labels = vd.labels(vd.dump())
    print("BUILD_LABELS", [x for x in all_labels if any(
        k in x for k in ("超预算", "错误", "失败", "构建汇总", "DEX"))],
        flush=True)
    node = j.wait_any(["超预算", "构建汇总：错误"], 30)
    after = j.apk_mtimes("AnchorApp1228")
    no_new_apk = all(after.get(a, 0) <= t + 1 for a, t in before.items()) \
        and len(after) <= len(before)
    dex_new = os.path.exists(dex_path) and \
        os.path.getmtime(dex_path) > dex_mtime
    ok = bool(node) and no_new_apk and dex_new
    print(f"ITEM over_budget_stops_no_package "
          f"{'PASS' if ok else 'FAIL'} label={bool(node)} "
          f"no_new_apk={no_new_apk} dex_report_rewritten={dex_new} "
          f"tail={j.labels_tail(30)}", flush=True)
    if j.plugin_page():
        print("UNINSTALL", vd.step_uninstall("构建细锚点（示例插件）"),
              flush=True)
    vd.step_main_check()
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
