#!/usr/bin/env python3
# UI-057 re-verdict: open edit menu by content-desc, no undo row.
import importlib.util
import os
import time

HERE = os.path.dirname(os.path.abspath(__file__))


def load(name, fname):
    spec = importlib.util.spec_from_file_location(
        name, os.path.join(HERE, fname))
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


b1 = load("vd_batch1", "vd-batch1.py")
p2, vd = b1.p2, b1.vd
check, has, dump = p2.check, p2.has, b1.dump
NAME = "Batch2Fix"


def scenario():
    p2.make_project(NAME, b1.ENTRY, "com.inanib.batch2fix")
    try:
        b1.goto_home()
        vd.tap_text(NAME, 2.5, fallback=(104, 156))
        pool = dump("editor")
        check("editor_open", has("初始代码.t", pool), "")
        vd.tap_text("编辑", 1.8, fallback=(344, 68))
        pool = dump("edit_menu")
        texts = [t for t, _ in pool]
        print("EDIT_MENU_TEXTS", texts, flush=True)
        opened = any(t in texts for t in
                     ("重做", "粘贴", "查找", "替换", "跳转"))
        check("edit_menu_opened", opened, str(texts[:25]))
        menu_undo = [b for t, b in pool if t == "撤销"
                     and (p2.bounds_of(t, [(t, b)]) or (0, 0))[1] > 110]
        check("edit_menu_no_undo", opened and not menu_undo,
              f"{menu_undo}")
        vd.tap(60, 450, 1.0)
    finally:
        vd.adb_shell(f"rm -rf /sdcard/AsterIDE/projects/{NAME}")
        vd.adb_shell("am force-stop com.inanib.aster")
    print("RESULTS", p2.RESULTS, flush=True)


vd.SCENARIOS["editmenu"] = scenario
vd.FRAME_MARKS["editmenu"] = []
if __name__ == "__main__":
    import sys
    sys.argv = [sys.argv[0], "editmenu"]
    vd.sh("adb", "push", os.path.expanduser(
        "~/phone-verify-inbox/scrcpy-server.jar"),
        "/data/local/tmp/scrcpy-server.jar")
    vd.main()
