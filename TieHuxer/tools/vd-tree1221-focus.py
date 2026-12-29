#!/usr/bin/env python3
# Differential focus probe: editor find field vs create-file dialog
# field vs rename dialog field, current installed build.
import importlib.util
import os
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
spec = importlib.util.spec_from_file_location(
    "vd_batch1220", os.path.join(HERE, "vd-batch1220.py"))
b = importlib.util.module_from_spec(spec)
spec.loader.exec_module(b)
vd = b.vd
p2 = b.p2
NAME = "TreeFocus1221"
BASE = f"/sdcard/AsterIDE/Projects/{NAME}"


def scenario():
    b.try_screencap()
    if not b._screencap_ok:
        b.start_feeder()
        time.sleep(2.0)
    p2.make_project(NAME, [
        "类 启动窗口 : 窗口",
        "    事件 启动窗口:创建完毕()",
        "        弹出提示([[你好，结绳！]])",
        "    结束 事件",
        "结束 类",
    ], "com.inanib.treefocus1221")
    vd.adb_shell("logcat -c")
    try:
        pool = b.open_project(NAME)
        # 1) find field: 编辑 menu -> 查找
        vd.tap(344, 25, 1.6)  # 编辑
        pool = b.dump_valid("edit_menu")
        print("edit menu", [t for t, _, _ in pool][:20], flush=True)
        b.tap_text("查找", pool, 1.6, exact=True, fallback=(344, 190))
        pool = b.dump_valid("find_bar")
        print("find bar", [(t, tuple(round(v) for v in bb))
                           for t, bb, _ in pool][:20], flush=True)
        b.snap("focus_find")
        vd.tap(120, 880, 1.6)
        p2.type_text("XYZ")
        time.sleep(0.8)
        pool = b.dump_valid("find_typed")
        print("find typed has XYZ",
              any("XYZ" in t for t, _, _ in pool),
              [t for t, _, _ in pool][:15], flush=True)
        b.snap("focus_find_typed")
        b.key(4, 1.0)
        # 2) create dialog field, tap several y positions
        vd.tap(21, 25, 1.8)
        pool = b.dump_valid("drawer")
        p = b.pos("源代码", pool, exact=True)
        if p:
            vd.long_press(p[0], p[1], 1.6)
        time.sleep(0.5)
        vd.tap(238, 114, 1.8)  # 新建文件 (menu anchored at press)
        pool = b.dump_valid("create_dialog")
        print("dialog", [(t, tuple(round(v) for v in bb))
                         for t, bb, _ in pool][-8:], flush=True)
        for y in (730, 739, 748):
            vd.tap(205, y, 1.2)
            b.snap(f"focus_field_{y}")
        p2.type_text("ABC")
        time.sleep(0.8)
        pool = b.dump_valid("create_typed")
        print("create typed has ABC",
              any("ABC" in t for t, _, _ in pool),
              [t for t, _, _ in pool][-10:], flush=True)
        b.snap("focus_create_typed")
        # tap 创建 to see probe name
        vd.tap(205, 799, 1.8)
        print("probe", [l for l in b.probe_log().splitlines()
                        if "tree_create" in l], flush=True)
        print("ls", vd.adb_shell(f"ls {BASE}/源代码"), flush=True)
    finally:
        b._feeder["stop"] = True
        vd.adb_shell(f"rm -rf {BASE} /sdcard/ui-vd.xml "
                     "/sdcard/b1220-cap.png")
        print("cleaned", flush=True)


vd.SCENARIOS["treefocus"] = scenario
vd.FRAME_MARKS["treefocus"] = []
if __name__ == "__main__":
    sys.argv = [sys.argv[0], "treefocus"]
    vd.sh("adb", "push", os.path.expanduser(
        "~/phone-verify-inbox/scrcpy-server.jar"),
        "/data/local/tmp/scrcpy-server.jar")
    vd.main()
