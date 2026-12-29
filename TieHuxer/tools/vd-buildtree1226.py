#!/usr/bin/env python3
# Focused: structure drawer shows build/ (collapsed initially,
# expandable), host-internal entries stay hidden (2026-12-26,
# UI-049 correction). Virtual display only; self-created
# BuildTree1226 removed at end.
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

NAME = "BuildTree1226"
BASE = f"/sdcard/AsterIDE/Projects/{NAME}"


def scenario():
    b.try_screencap()
    if not b._screencap_ok:
        b.start_feeder()
        time.sleep(2.0)
    main_before = sh("dumpsys activity activities | "
                     "grep topResumedActivity")
    try:
        sh("am force-stop com.inanib.aster")
        sh(f"rm -rf {BASE}")
        t.p2.make_project(NAME, [
            "类 启动窗口 : 窗口",
            "    事件 启动窗口:创建完毕()",
            "        弹出提示([[你好，结绳！]])",
            "    结束 事件",
            "结束 类",
        ], "com.inanib.buildtree1226")
        sh(f"mkdir -p {BASE}/build/outputs/generateApk/debug "
           f"{BASE}/.git")
        sh(f"printf 'apk' > {BASE}/build/outputs/generateApk/debug/"
           f"{NAME}.apk")
        sh(f"printf 'x' > {BASE}/.git/config")
        b.launch_home()
        pool = b.open_project(NAME)
        t.item("open_project", b.has("初始代码.t", pool),
               t.texts(pool)[:8])
        pool = t.open_drawer()
        b.snap("buildtree_drawer")
        t.item("build_visible", b.has("build", pool),
               t.texts(pool)[:24])
        t.item("build_collapsed_initially",
               not b.has("outputs", pool), t.texts(pool)[:24])
        t.item("git_hidden", not b.has(".git", pool),
               t.texts(pool)[:24])
        b.tap_text("build", pool, exact=True)
        pool = b.dump_valid("drawer_build_expanded")
        b.snap("buildtree_expanded")
        t.item("build_expandable", b.has("outputs", pool),
               t.texts(pool)[:24])
    finally:
        b._feeder["stop"] = True
        sh(f"rm -rf {BASE} /sdcard/ui-vd.xml "
           "/sdcard/b1220-cap.png; true")
        print("cleaned; projects:",
              sh("ls /sdcard/AsterIDE/Projects"), flush=True)
        print("main_before", main_before, flush=True)
        print("main_after", sh("dumpsys activity activities | "
                               "grep topResumedActivity"),
              flush=True)
    print("ITEMS_SUMMARY", t.ITEMS, flush=True)
    failed = [k for k, v in t.ITEMS.items() if not v]
    print("BUILDTREE1226_DONE failed=", failed, flush=True)


vd.SCENARIOS["buildtree1226"] = scenario
vd.FRAME_MARKS["buildtree1226"] = []
if __name__ == "__main__":
    sys.argv = [sys.argv[0], "buildtree1226"]
    vd.sh("adb", "push", os.path.expanduser(
        "~/phone-verify-inbox/scrcpy-server.jar"),
        "/data/local/tmp/scrcpy-server.jar")
    vd.main()
