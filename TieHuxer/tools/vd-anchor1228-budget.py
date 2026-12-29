#!/usr/bin/env python3
"""anchor1228 budget leg re-judge (phone side)."""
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
        vd.step_uninstall("构建细锚点（示例插件）")
    ok = j.install_plugin_project("AnchorPlugin1228", "build-anchors")
    print("REINSTALLED", ok, flush=True)
    if not ok:
        print("ITEM over_budget_stops_no_package FAIL reinstall", flush=True)
        return 1
    # explore settings page for the budget field
    if not j.goto_home():
        print("ITEM over_budget_stops_no_package FAIL no-home", flush=True)
        return 1
    if not vd.tap_text("设置", exact=True):
        print("NO_SETTINGS_TAB", j.labels_tail(40), flush=True)
        return 1
    time.sleep(2)
    nodes = vd.dump()
    print("SETTINGS_LABELS", vd.labels(nodes), flush=True)
    fields = [n for n in nodes if "setText" in n["actions"]]
    print("SETTINGS_FIELDS",
          [(f["label"], f["value"], f["placeholder"]) for f in fields],
          flush=True)
    target = None
    for f in fields:
        if f["value"] == "1048576" or "预算" in (f["label"] or ""):
            target = f
    if target is None:
        # plugin settings live behind the plugin row on the settings page
        if vd.tap_text("构建细锚点（示例插件）", timeout=10):
            time.sleep(2)
            nodes = vd.dump()
            print("SETTINGS_LABELS2", vd.labels(nodes), flush=True)
            fields = [n for n in nodes if "setText" in n["actions"]]
            print("SETTINGS_FIELDS2",
                  [(f["label"], f["value"]) for f in fields], flush=True)
            for f in fields:
                if f["value"] == "1048576" or "预算" in (f["label"] or ""):
                    target = f
    if target is None:
        print("ITEM over_budget_stops_no_package FAIL no-budget-field",
              flush=True)
        return 1
    if not vd.set_field(target, "1"):
        print("ITEM over_budget_stops_no_package FAIL set-field", flush=True)
        return 1
    time.sleep(2)
    for t in ("保存", "确定"):
        if vd.tap_text(t, exact=True, timeout=5):
            print("TAPPED", t, flush=True)
            break
    time.sleep(2)
    print("AFTER_SET", j.labels_tail(40), flush=True)
    before = j.apk_mtimes("AnchorApp1228")
    dex_path = os.path.join(PROJ, "AnchorApp1228/build/dex-report.txt")
    dex_mtime = os.path.getmtime(dex_path) if os.path.exists(dex_path) else 0
    built = j.build_app("AnchorApp1228")
    node = j.wait_any(["超预算"], 90)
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
    # cleanup: uninstall plugin via UI
    if j.plugin_page():
        rc = vd.step_uninstall("构建细锚点（示例插件）")
        print("UNINSTALL", rc, flush=True)
    vd.step_main_check()
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
