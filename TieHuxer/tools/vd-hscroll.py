#!/usr/bin/env python3
# Horizontal-scroll snap-back acceptance on virtual display
# (prepared 2026-12-17; run inside Termux like vd-sdk080.py,
# AFTER the APK under test is installed -- never installs).
#
# Usage (Termux):  python3 tools/vd-hscroll.py hscroll
#
# Repro (user video 2026-12-17): a long line (弹出提示 long text
# + comment) dragged horizontally to its tail, held still, then
# released snapped back to scroll_x=0 in one frame, so the tail
# could never be read. Root cause is in Lib-CodeEditor (settled
# decoration batch clamps against a max-line-width recomputed
# from an emptied layout cache; see ../HUXERUI-ISSUES.md); the
# host workaround in src/app.cpp restores the offset and logs
# hscroll_snap / hscroll_restore to TieHuxerProbe.
#
# Pass criteria (frame evidence, not probe alone):
#   1. held frame (finger still down at the tail) differs from
#      the before frame in the editor crop (drag really scrolled);
#   2. after frame (1.5s after release) still differs from
#      before by a similar amount and is close to held
#      (tail stayed visible, no snap-back);
#   3. editor still open (初始代码.t tab present).
# Probe hscroll_snap/restore lines are printed for the record:
# with the library bug present both should appear; once the
# library is fixed neither should, and the frames still pass.
# Only the self-created HScrollVerify project is touched and it
# is removed in finally. Main display is never used.
import importlib.util
import os
import time

HERE = os.path.dirname(os.path.abspath(__file__))
spec = importlib.util.spec_from_file_location(
    "vd_p2accept", os.path.join(HERE, "vd-p2accept.py"))
p2 = importlib.util.module_from_spec(spec)
spec.loader.exec_module(p2)
vd = p2.vd
check, has, dump = p2.check, p2.has, p2.dump

# Editor body crop in device px (1080x2400): below top bar+tabs
# (~90dp=236px), above symbol bar/keyboard zone.
EDITOR_CROP = "1080:700:0:240"

ENTRY = [
    "类 启动窗口 : 窗口",
    "    事件 启动窗口:创建完毕()",
    "        申请所有权限()",
    "        弹出提示([[你好，结绳！]])    // 这是一条长单行注释",
    "        变量 名称 : 整数型 = 0",
    "    结束 事件",
    "结束 类",
]


def frame_png(mark_name):
    # Packets for the mark arrive asynchronously; extraction only
    # uses packets <= mark (same pattern as vd-sdk080.py).
    time.sleep(0.8)
    png = os.path.join(vd.OUT, mark_name + ".png")
    return png if vd.extract_frame(mark_name, png) else None


def slow_drag_hold_release(x1, y, x2, hold_s=0.5):
    """Drag x1->x2 slowly, hold still (kills fling velocity, the
    exact user repro), mark the held frame, then release."""
    vd.touch(0, x1, y)
    steps = 16
    for i in range(1, steps + 1):
        vd.touch(2, x1 + (x2 - x1) * i / steps, y)
        time.sleep(0.05)
    time.sleep(hold_s)
    vd.mark("hscroll_held")
    vd.touch(1, x2, y)


def scenario_hscroll():
    p2.make_project("HScrollVerify", ENTRY, "com.inanib.hscrollverify")
    try:
        vd.launch("com.inanib.aster")
        time.sleep(3.6)
        pos = vd.tap_text("HScrollVerify", 0.2, fallback=(104, 156))
        print("open project tap", pos, flush=True)
        time.sleep(2.5)  # first frames + 400ms highlight kick
        pool = dump("hscroll_editor")
        check("editor_open", has("初始代码.t", pool),
              str([t for t, _ in pool][:20]))

        vd.mark("hscroll_before")
        before_png = frame_png("hscroll_before")

        # Drag in the empty editor body below the code (y=320dp):
        # horizontal scroll must engage anywhere in the editor.
        # 350->80dp mirrors the video's ~195dp held offset.
        slow_drag_hold_release(350, 320, 80)
        held_png = frame_png("hscroll_held")
        # Settled decoration batch + host restore land well inside
        # this window; a snap-back would already be visible.
        time.sleep(1.5)
        vd.mark("hscroll_after")
        after_png = frame_png("hscroll_after")

        diffs = {}
        if before_png and held_png and after_png:
            diffs["before_held"] = vd.frame_diff(
                before_png, held_png, EDITOR_CROP)
            diffs["before_after"] = vd.frame_diff(
                before_png, after_png, EDITOR_CROP)
            diffs["held_after"] = vd.frame_diff(
                held_png, after_png, EDITOR_CROP)
        print("frame diffs", diffs, "crop", EDITOR_CROP, flush=True)
        check("drag_scrolled_to_tail",
              diffs.get("before_held") is not None
              and diffs["before_held"] > 1.0,
              str(diffs))
        check("tail_stays_after_release",
              diffs.get("before_after") is not None
              and diffs["before_after"] > 1.0
              and diffs["held_after"] < diffs["before_after"] * 0.5,
              str(diffs))

        pool = dump("hscroll_after_dump")
        check("editor_still_open", has("初始代码.t", pool),
              str([t for t, _ in pool][:20]))
        snaps = [ln.strip() for ln in p2.probe_log().splitlines()
                 if "hscroll_" in ln]
        print("hscroll probe lines (record only):", snaps, flush=True)
    finally:
        vd.adb_shell("rm -rf /sdcard/AsterIDE/projects/HScrollVerify")
        print("cleanup project HScrollVerify", flush=True)
    print("RESULTS", p2.RESULTS, flush=True)


vd.SCENARIOS["hscroll"] = scenario_hscroll
vd.FRAME_MARKS["hscroll"] = [
    "hscroll_before", "hscroll_held", "hscroll_after"]

if __name__ == "__main__":
    vd.main()
