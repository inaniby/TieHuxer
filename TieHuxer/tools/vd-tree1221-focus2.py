#!/usr/bin/env python3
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


def scenario():
    b.try_screencap()
    if not b._screencap_ok:
        b.start_feeder()
        time.sleep(2.0)
    vd.adb_shell("logcat -c")
    try:
        b.open_project("Tree1221")
        vd.tap(21, 25, 1.8)
        pool = b.dump_valid("drawer")
        p = b.pos("源代码", pool, exact=True)
        vd.long_press(120, p[1], 1.6)
        vd.tap(184, p[1] + 21, 1.8)  # menu row0 centre approx
        pool = b.dump_valid("dialog")
        print("dialog", [(t, tuple(round(v) for v in bb))
                         for t, bb, _ in pool][-14:], flush=True)
        b.snap("focus2_dialog")
        # field label bounds
        for t, bb, _ in pool:
            if t in ("文件名", "创建", "取消", "新建文件"):
                print("node", t, bb, flush=True)
        for y in (725, 739, 755):
            vd.tap(205, y, 1.4)
            b.snap(f"focus2_tap_{y}")
            print("probe focus",
                  [l.split("TieHuxerProbe: ")[-1]
                   for l in b.probe_log().splitlines()
                   if "tree_" in l], flush=True)
        p2.type_text("ABC")
        time.sleep(0.8)
        pool = b.dump_valid("typed")
        print("typed", [t for t, _, _ in pool][-14:], flush=True)
        b.snap("focus2_typed")
        # keyboard visible? bottom rows mean
        print("ime", vd.adb_shell(
            "dumpsys input_method | grep -E 'mInputShown|"
            "mShowRequested|mCurFocusedWindow' | head -5"),
            flush=True)
    finally:
        b._feeder["stop"] = True
        vd.adb_shell("rm -rf /sdcard/AsterIDE/Projects/Tree1221 "
                     "/sdcard/ui-vd.xml /sdcard/b1220-cap.png")
        print("cleaned", vd.adb_shell("ls /sdcard/AsterIDE/Projects"),
              flush=True)


vd.SCENARIOS["treefocus2"] = scenario
vd.FRAME_MARKS["treefocus2"] = []
if __name__ == "__main__":
    sys.argv = [sys.argv[0], "treefocus2"]
    vd.sh("adb", "push", os.path.expanduser(
        "~/phone-verify-inbox/scrcpy-server.jar"),
        "/data/local/tmp/scrcpy-server.jar")
    vd.main()
