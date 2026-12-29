#!/usr/bin/env python3
# Leaf 懒创建 (2026-12-26): manually created leaf components
# (field/local) project read-only into designer tree/preview.
# Virtual display only; self-created Leaf1226 removed at end.
import base64
import importlib.util
import os
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
spec = importlib.util.spec_from_file_location(
    "vd_designer1221", os.path.join(HERE, "vd-designer1221.py"))
d = importlib.util.module_from_spec(spec)
spec.loader.exec_module(d)
b, vd = d.b, d.vd

d.NAME = "Leaf1226"
d.BASE = f"/sdcard/AsterIDE/Projects/{d.NAME}"
d.ENTRY = f"{d.BASE}/源代码/初始代码.t"
d.ENTRY_TEXT = (
    "类 启动窗口 : 窗口\n"
    "\t@组件配置(根布局 = 真, {宽度 = -1, 高度 = -1, 纵向布局 = 真})\n"
    "\t变量 线性布局1: 线性布局\n"
    "\t@组件配置(父布局 = 线性布局1, {宽度 = -1, 高度 = 80, "
    "内容 = [[声明按钮]]})\n"
    "\t变量 按钮1: 按钮\n"
    "\t变量 提示: 文本框\n"
    "\t事件 启动窗口:创建完毕()\n"
    "\t\t变量 临时: 按钮\n"
    "\t\t提示.内容 = [[手动提示]]\n"
    "\t\t临时.内容 = [[临时按钮]]\n"
    "\t\t线性布局1.添加组件(提示)\n"
    "\t\t线性布局1.添加组件(临时)\n"
    "\t结束 事件\n"
    "结束 类\n"
)


def pixel_counts(path, crop):
    """(dark, gray) pixel counts in crop=w:h:x:y of a 540x1200 frame.

    Designer preview is canvas-drawn: component text never enters the
    semantic dump (2026-12-26 first judge: preview visibly rendered
    手动提示/临时按钮 while semantic has() failed), so preview items
    are judged on pixels, calibrated on that frame (hint dark=94,
    temp dark=175/gray=18303, blank row 0/0).
    """
    raw = subprocess.run(
        ["ffmpeg", "-v", "error", "-i", path, "-vf",
         f"crop={crop},format=gray", "-f", "rawvideo", "-"],
        capture_output=True).stdout
    return (sum(1 for p in raw if p < 100),
            sum(1 for p in raw if 180 < p < 235))


def scenario():
    b.try_screencap()
    if not b._screencap_ok:
        b.start_feeder()
        time.sleep(2.0)
    main_before = d.sh("dumpsys activity activities | "
                       "grep topResumedActivity")
    try:
        d.sh("am force-stop com.inanib.aster")
        d.sh(f"rm -rf {d.BASE}")
        d.p2.make_project(d.NAME, ["类 启动窗口 : 窗口", "结束 类"],
                          "com.inanib.leaf1226")
        b64 = base64.b64encode(d.ENTRY_TEXT.encode()).decode()
        d.sh(f"echo {b64} | base64 -d > {d.ENTRY}")
        b.launch_home()
        menu = d.editor_long_menu()
        d.item("editor_menu_designer", b.has("设计布局", menu),
               d.texts(menu)[:16])
        d.tap_label("设计布局", menu)
        pool = d.poll_dump("designer_open", "设计布局 · 初始代码.t",
                           tries=6)
        if b.has("布局设计须知", pool):
            d.tap_label("我知道了", pool)
            pool = d.poll_dump("designer_after_notice",
                               "设计布局 · 初始代码.t", tries=5)
        d.item("designer_open", d.designer_top(pool), d.texts(pool)[:16])
        # Preview renders manual leaves with their code content
        # (canvas pixels; see pixel_counts).
        frame = b.snap("leaf1226_preview")
        hint = pixel_counts(frame, "150:35:70:310") if frame else (0, 0)
        temp = pixel_counts(frame, "400:50:70:350") if frame else (0, 0)
        d.item("manual_preview_hint", hint[0] > 40,
               f"hint dark={hint[0]} gray={hint[1]}")
        d.item("manual_preview_temp",
               temp[0] > 60 and temp[1] > 8000,
               f"temp dark={temp[0]} gray={temp[1]}")
        # Structure tree marks manual leaves as code-created.
        pool = d.open_left()
        pool = d.scroll_find("提示", x=170, swipes=9)
        d.item("manual_tree_hint", b.has("提示", pool),
               d.texts(pool)[:24])
        d.item("manual_tree_code_mark",
               any("（代码）" in x for x in d.texts(pool)),
               d.texts(pool)[:24])
        b.snap("leaf1226_tree")
        d.close_drawer(pool)
    finally:
        b._feeder["stop"] = True
        d.sh(f"rm -rf {d.BASE} /sdcard/ui-vd.xml "
             "/sdcard/b1220-cap.png; true")
        print("cleaned; projects:",
              d.sh("ls /sdcard/AsterIDE/Projects"), flush=True)
        print("main_before", main_before, flush=True)
        print("main_after", d.sh("dumpsys activity activities | "
                                 "grep topResumedActivity"),
              flush=True)
    print("ITEMS_SUMMARY", d.ITEMS, flush=True)
    failed = [k for k, v in d.ITEMS.items() if not v]
    print("LEAF1226_DONE failed=", failed, flush=True)


vd.SCENARIOS["leaf1226"] = scenario
vd.FRAME_MARKS["leaf1226"] = []
if __name__ == "__main__":
    sys.argv = [sys.argv[0], "leaf1226"]
    vd.sh("adb", "push", os.path.expanduser(
        "~/phone-verify-inbox/scrcpy-server.jar"),
        "/data/local/tmp/scrcpy-server.jar")
    vd.main()
