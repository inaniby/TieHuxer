#!/usr/bin/env python3
# Repro 2026-12-21: structure drawer -> long-press 源代码 -> 新建文件
# -> type 新窗口.t -> 创建. Virtual display only, self-created
# project TreeRepro1221, removed at end. Evidence: UI dumps, IME
# state, TieHuxerProbe tree_create lines, on-disk listing.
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

NAME = "TreeRepro1221"
BASE = f"/sdcard/AsterIDE/Projects/{NAME}"


def sh(cmd):
    return vd.adb_shell(cmd)


def ime(tag):
    out = sh("dumpsys input_method | grep -E "
             "'mInputShown|mShowRequested|mCurFocusedWindow|"
             "mServedView|mDisplayId' | head -8")
    print("IME", tag, out.replace("\n", " | "), flush=True)


def probe(tag):
    log = b.probe_log()
    lines = [l for l in log.splitlines()
             if "tree_" in l or "open_" in l]
    print("PROBE", tag, lines[-8:], flush=True)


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
    ], "com.inanib.treerepro1221")
    sh("logcat -c")
    try:
        pool = b.open_project(NAME)
        print("editor", [t for t, _, _ in pool][:20], flush=True)
        vd.tap(21, 25, 1.8)  # hamburger -> structure drawer
        pool = b.dump_valid("drawer")
        b.snap("repro_drawer")
        p = b.pos("源代码", pool, exact=True)
        print("src pos", p, flush=True)
        if p:
            vd.long_press(p[0], p[1], 1.6)
        pool = b.dump_valid("tree_menu")
        b.snap("repro_tree_menu")
        print("menu", [t for t, _, _ in pool], flush=True)
        vd.tap(238, 114, 1.8)  # menu item1; a11y dump hides menu while drawer open
        pool = b.dump_valid("create_dialog")
        b.snap("repro_create_dialog")
        print("dialog", [(t, tuple(round(v) for v in bb))
                         for t, bb, _ in pool], flush=True)
        ime("dialog_open")
        # Tap the filename field (placeholder node if dumped).
        field = None
        for t, bb, _ in pool:
            if "文件名" in t or "新窗口" in t:
                field = ((bb[0] + bb[2]) / 2, (bb[1] + bb[3]) / 2)
        print("field pos", field, flush=True)
        b.key(4, 1.2)  # BACK: closes drawer only (dialog has no back handler)
        b.snap("repro_dialog_no_drawer")
        vd.tap(205, 739, 1.8)  # input field centre by dialog geometry
        pool = b.dump_valid("after_field_tap")
        b.snap("repro_after_field_tap")
        print("after tap", [(t, tuple(round(v) for v in bb))
                            for t, bb, _ in pool][:25], flush=True)
        ime("after_field_tap")
        p2.type_text("新窗口.t")
        time.sleep(1.0)
        pool = b.dump_valid("after_type")
        b.snap("repro_after_type")
        print("after type", [(t, tuple(round(v) for v in bb))
                             for t, bb, _ in pool][:25], flush=True)
        ime("after_type")
        # Hide keyboard if shown, then tap 创建.
        print("ime win", sh("dumpsys window windows | grep -iE 'ime|inputmethod' | head -6"), flush=True)
        b.key(111, 0.8)  # ESC
        pool = b.dump_valid("before_create")
        print("before create", [t for t, _, _ in pool][:25],
              flush=True)
        b.tap_text("创建", pool, 2.0, exact=True,
                   fallback=(205, 760))
        pool = b.dump_valid("after_create")
        b.snap("repro_after_create")
        print("after create", [(t, tuple(round(v) for v in bb))
                               for t, bb, _ in pool][:30],
              flush=True)
        print("ls src", sh(f"ls -la {BASE}/源代码"), flush=True)
        probe("after_create")
    finally:
        b._feeder["stop"] = True
        sh(f"rm -rf {BASE} /sdcard/ui-vd.xml /sdcard/b1220-cap.png")
        print("cleaned", NAME, flush=True)


vd.SCENARIOS["tree1221repro"] = scenario
vd.FRAME_MARKS["tree1221repro"] = []
if __name__ == "__main__":
    sys.argv = [sys.argv[0], "tree1221repro"]
    vd.sh("adb", "push", os.path.expanduser(
        "~/phone-verify-inbox/scrcpy-server.jar"),
        "/data/local/tmp/scrcpy-server.jar")
    vd.main()
