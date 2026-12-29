#!/usr/bin/env python3
# Probe2 2026-12-21: is the file-tree long-press menu rendered
# and clickable while its semantics are absent from dumps
# (drawer modal pruning)? Long-press DelMe.t, then tap the
# plugin row by computed menu geometry; evidence = confirm
# sheet texts + file_tree_menu/plugin_delete_effect probes.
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
    return lines[-8:]


def scenario():
    b.try_screencap()
    if not b._screencap_ok:
        b.start_feeder()
        time.sleep(2.0)
    try:
        sh("am force-stop com.inanib.aster")
        px.make_project()
        b.launch_home()
        px.install_plugin()
        pool = b.open_project(px.NAME)
        pool = tree.open_drawer()
        print("drawer has DelMe", b.has("DelMe.t", pool), flush=True)
        # Press geometry mirrors probe1: x=60, DelMe row y~125.
        vd.touch(0, 60, 125)
        time.sleep(0.9)
        vd.touch(1, 60, 125)
        time.sleep(1.5)
        menu = px.raw_dump("probe2_menu")
        print("menu dump texts", texts(menu)[:25], flush=True)
        print("probe", probe_tail("tree_menu", "scrim"), flush=True)
        b.snap("plugprobe2_menu")
        # Plugin row is index 3 (打开/重命名/删除/插件), menu
        # anchored at press (60,125), rows 42 high.
        vd.tap(140, 125 + 3 * 42 + 21, 2.0)
        pool = px.poll_dump("probe2_confirm", "确定删除", tries=6)
        print("after coord tap texts", texts(pool)[-20:], flush=True)
        print("probe", probe_tail("file_tree_menu",
                                  "plugin_delete", "tree_menu"),
              flush=True)
        b.snap("plugprobe2_after_tap")
        if any("确定删除" in t for t in texts(pool)):
            b.tap_text("取消", pool, 1.8, exact=True,
                       fallback=(205, 859))
            print("confirm cancelled; ls",
                  sh(f"ls {px.BASE}/源代码"), flush=True)
        px.uninstall_plugin()
    finally:
        b._feeder["stop"] = True
        sh(f"rm -rf {px.BASE} {px.RMX_PHONE} /sdcard/ui-vd.xml "
           "/sdcard/b1220-cap.png; true")
        print("cleaned; projects:",
              sh("ls /sdcard/AsterIDE/Projects"), flush=True)
        print("programs:", sh("ls /sdcard/AsterIDE/Programs"),
              flush=True)
    print("PLUGPROBE2_DONE", flush=True)


vd.SCENARIOS["plugprobe2"] = scenario
vd.FRAME_MARKS["plugprobe2"] = []
if __name__ == "__main__":
    if len(sys.argv) < 2:
        sys.argv = [sys.argv[0], "plugprobe2"]
    vd.sh("adb", "push", os.path.expanduser(
        "~/phone-verify-inbox/scrcpy-server.jar"),
        "/data/local/tmp/scrcpy-server.jar")
    vd.main()
