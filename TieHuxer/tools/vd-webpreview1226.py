#!/usr/bin/env python3
# Focused: web preview pixel count only (2026-12-26).
import importlib.util
import os
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
spec = importlib.util.spec_from_file_location(
    "vd_tree1221", os.path.join(HERE, "vd-tree1221.py"))
t = importlib.util.module_from_spec(spec)
spec.loader.exec_module(t)
b, vd, sh = t.b, t.vd, t.sh


def scenario():
    b.try_screencap()
    if not b._screencap_ok:
        b.start_feeder()
        time.sleep(2.0)
    main_before = sh("dumpsys activity activities | "
                     "grep topResumedActivity")
    orig_theme = None
    try:
        sh("am force-stop com.inanib.aster")
        b.launch_home()
        pool = b.bottom_nav("设置")
        for tx, _, _ in pool:
            if tx in ("默认暗色主题", "默认亮色主题", "跟随系统"):
                orig_theme = tx
        print("orig theme", orig_theme, flush=True)
        b.set_theme("默认亮色主题")
        t.web_preview()
    finally:
        try:
            label = {"跟随系统": "跟随系统（自有）",
                     None: "默认亮色主题"}.get(orig_theme, orig_theme)
            b.set_theme(label)
        except Exception as e:
            print("theme restore fail", e, flush=True)
        b._feeder["stop"] = True
        sh(f"rm -rf {t.WEB_BASE} /sdcard/ui-vd.xml "
           "/sdcard/b1220-cap.png; true")
        print("cleaned; projects:",
              sh("ls /sdcard/AsterIDE/Projects"), flush=True)
        print("main_before", main_before, flush=True)
        print("main_after", sh("dumpsys activity activities | "
                               "grep topResumedActivity"), flush=True)
    print("ITEMS_SUMMARY", t.ITEMS, flush=True)
    failed = [k for k, v in t.ITEMS.items() if not v]
    print("WEBPREVIEW1226_DONE failed=", failed, flush=True)


vd.SCENARIOS["webpreview1226"] = scenario
vd.FRAME_MARKS["webpreview1226"] = []
if __name__ == "__main__":
    sys.argv = [sys.argv[0], "webpreview1226"]
    vd.sh("adb", "push", os.path.expanduser(
        "~/phone-verify-inbox/scrcpy-server.jar"),
        "/data/local/tmp/scrcpy-server.jar")
    vd.main()
