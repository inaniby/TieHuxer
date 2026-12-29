#!/usr/bin/env python3
# Focused probe 2026-12-21: file-tree long-press menu (control
# 源代码 vs DelMe.t, hold/x variants) + editor long-press word
# grid. Evidence: probe log lines tree_menu/scrim_guard/tree_open
# and editor_press_select/nav_press per press. Self-created
# PlugExec1221 + example.plugexec1221 removed at end.
import importlib.util
import os
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
spec = importlib.util.spec_from_file_location(
    "vd_plugin_exec1221", os.path.join(HERE, "vd-plugin-exec1221.py"))
px = importlib.util.module_from_spec(spec)
spec.loader.exec_module(px)
b, vd, tree = px.b, px.vd, px.tree
sh, texts = px.sh, px.texts


def probe_tail(*needles):
    lines = [l.strip() for l in b.probe_log().splitlines()
             if any(n in l for n in needles)]
    return lines[-6:]


def press_variant(pool, label, hold, xoff):
    cands = sorted((bb for t, bb, _ in pool if t == label),
                   key=lambda bb: (bb[2] - bb[0]) * (bb[3] - bb[1]),
                   reverse=True)
    print("cands", label, cands, flush=True)
    if not cands:
        return
    bb = cands[0]
    x = bb[0] + xoff
    y = (bb[1] + bb[3]) / 2
    print(f"PRESS {label} x={x:.0f} y={y:.0f} hold={hold}", flush=True)
    vd.touch(0, x, y)
    time.sleep(hold)
    vd.touch(1, x, y)
    time.sleep(1.2)
    menu = px.raw_dump("probe_menu")
    print("menu texts", texts(menu)[:25], flush=True)
    print("probe", probe_tail("tree_menu", "scrim", "tree_open"),
          flush=True)
    b.snap("plugprobe_menu_" + label.replace(".", "_"))
    # Close via scrim tap only: ESC after the tap exits the editor
    # to home (2026-12-21 probe run), losing the drawer entirely.
    vd.tap(390, 620, 0.9)
    pool = b.dump_valid("probe_after_close")
    if b.has("DelMe.t", pool):
        return pool
    if not b.has("初始代码.t", pool):
        pool = b.open_project(px.NAME)
    return tree.open_drawer()


def scenario():
    b.try_screencap()
    if not b._screencap_ok:
        b.start_feeder()
        time.sleep(2.0)
    main_before = sh("dumpsys activity activities | "
                     "grep topResumedActivity")
    try:
        sh("am force-stop com.inanib.aster")
        px.make_project()
        b.launch_home()
        px.install_plugin()
        pool = b.open_project(px.NAME)
        # Editor word grid first (drawer closed state known).
        # Close menus with the scrim tap only, never ESC (ESC then
        # backs out to home and every later press hits project
        # cards, 2026-12-21 probe run).
        for y in range(98, 176, 6):
            vd.long_press(230, y, 1.2)
            menu = px.raw_dump("probe_editor_menu")
            print(f"EDITOR y={y} menu_plugin="
                  f"{b.has('选中加引号（插件）', menu)} "
                  f"probe={probe_tail('editor_press_select', 'nav_press')}",
                  flush=True)
            vd.tap(390, 620, 0.8)
            pool = b.dump_valid("probe_editor_after_close")
            if not b.has("初始代码.t", pool):
                print("editor lost, reopening", texts(pool)[:12],
                      flush=True)
                pool = b.open_project(px.NAME)
        pool = tree.open_drawer()
        print("drawer texts", texts(pool)[:30], flush=True)
        for label, hold, xoff in (
                ("源代码", 0.9, 60),
                ("DelMe.t", 0.9, 60),
                ("DelMe.t", 0.9, 20),
                ("DelMe.t", 0.6, 60),
                ("DelMe.t", 1.6, 60),
                ("DelMe.t", 2.2, 60),
                ("初始代码.t", 0.9, 60)):
            pool = press_variant(pool, label, hold, xoff) or pool
        px.uninstall_plugin()
    finally:
        b._feeder["stop"] = True
        sh(f"rm -rf {px.BASE} {px.RMX_PHONE} /sdcard/ui-vd.xml "
           "/sdcard/b1220-cap.png; true")
        print("cleaned; projects:",
              sh("ls /sdcard/AsterIDE/Projects"), flush=True)
        print("programs:", sh("ls /sdcard/AsterIDE/Programs"),
              flush=True)
        print("main_before", main_before, flush=True)
        print("main_after", sh("dumpsys activity activities | "
                               "grep topResumedActivity"),
              flush=True)
    print("PLUGPROBE1221_DONE", flush=True)


vd.SCENARIOS["plugprobe1221"] = scenario
vd.FRAME_MARKS["plugprobe1221"] = []
if __name__ == "__main__":
    if len(sys.argv) < 2:
        sys.argv = [sys.argv[0], "plugprobe1221"]
    vd.sh("adb", "push", os.path.expanduser(
        "~/phone-verify-inbox/scrcpy-server.jar"),
        "/data/local/tmp/scrcpy-server.jar")
    vd.main()
