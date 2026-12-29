#!/usr/bin/env python3
# Touch Y-offset judge (layout designer): tap 3dp above/below the
# rendered 按钮1/文本框1 boundary; selection must follow the tap.
# Old code subtracted hand-summed bar heights (missing safe-area
# inset), so both taps landed one component low.
import importlib.util
import os
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
spec = importlib.util.spec_from_file_location(
    "vd_designer1221", os.path.join(HERE, "vd-designer1221.py"))
d = importlib.util.module_from_spec(spec)
spec.loader.exec_module(d)
b, vd = d.b, d.vd
d.NAME = "TouchFixJudge"
d.BASE = f"/sdcard/AsterIDE/Projects/{d.NAME}"
d.ENTRY = f"{d.BASE}/源代码/初始代码.t"
item, texts, sh = d.item, d.texts, d.sh


def scenario():
    sh("am force-stop com.inanib.aster")
    d.make_project()
    b.launch_home()
    menu = d.editor_long_menu()
    d.tap_label("设计布局", menu, 2.2)
    pool = d.poll_dump("tf_designer", "布局设计须知", tries=5)
    if b.has("布局设计须知", pool):
        d.tap_label("知道了", pool, 1.8)
    pool = d.poll_dump("tf_open", "启动窗口 · 4 个组件", tries=6)
    item("designer_open", b.has("启动窗口 · 4 个组件", pool),
         texts(pool)[:15])
    cb = None
    for t, bb, _ in pool:
        if t == "布局画布":
            cb = bb
    print("canvas bounds", cb, flush=True)
    item("canvas_bounds", cb is not None, cb)
    if not cb:
        return
    cw, ch = cb[2] - cb[0], cb[3] - cb[1]
    # Shell geometry (designer_ui_core ComputeShellGeometry):
    # device 412x915, shell bezel 11, margin 14.
    scale = min((cw - 50) / 412, (ch - 50) / 915, 1.25)
    screen_x = (cw - 412 * scale) / 2
    screen_y = (ch - 915 * scale) / 2
    # Boundary 按钮1|文本框1 at device y = chrome 80 + 80 = 160.
    boundary_y = cb[1] + screen_y + 160 * scale
    center_x = cb[0] + screen_x + 206 * scale
    print(f"scale={scale:.3f} boundary_y={boundary_y:.1f} "
          f"x={center_x:.1f}", flush=True)
    # Scan across the boundary: selection transition y must sit
    # at the rendered boundary (offset witness).
    transition = None
    prev = None
    for dy in range(-40, 49, 8):
        vd.tap(center_x, boundary_y + dy, 0.9)
        pool = d.raw_dump(f"tf_scan_{dy}")
        sel = ("btn" if b.has("选中：按钮1（按钮）", pool)
               else "text" if b.has("选中：文本框1（文本框）", pool)
               else "other")
        print(f"scan dy={dy} sel={sel}", flush=True)
        if prev == "btn" and sel == "text" and transition is None:
            transition = dy
        prev = sel
    item("layout_tap_boundary",
         transition is not None and abs(transition) <= 16,
         f"transition_dy={transition} boundary_y={boundary_y:.1f}")
    sh(f"rm -rf {d.BASE}")
    print("ITEMS_SUMMARY", d.ITEMS, flush=True)


if __name__ == "__main__":
    vd.SCENARIOS["touchfix_layout"] = scenario
    vd.FRAME_MARKS["touchfix_layout"] = []
    sys.argv = [sys.argv[0], "touchfix_layout"]
    vd.sh("adb", "push", os.path.expanduser(
        "~/phone-verify-inbox/scrcpy-server.jar"),
        "/data/local/tmp/scrcpy-server.jar")
    vd.main()
