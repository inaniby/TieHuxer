#!/usr/bin/env python3
# Targeted probe 2026-12-21: designer_back_clean (run8/run9 FAIL).
# Question: after run-config 更新到设计器 entry, is the top-bar
# ‹ 返回 tap delivered at all, and is the failure entry-specific?
# Virtual display only; self-created BackProbe1221 removed at end;
# theme restored.  Steps print PROBE lines with probe state +
# designer_back count so each tap's effect is attributable.
import importlib.util
import os
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
spec = importlib.util.spec_from_file_location(
    "vd_designer1221", os.path.join(HERE, "vd-designer1221.py"))
d = importlib.util.module_from_spec(spec)
spec.loader.exec_module(d)
b = d.b
vd = b.vd

NAME = "BackProbe1221"
d.NAME = NAME
d.BASE = f"/sdcard/AsterIDE/Projects/{NAME}"
d.ENTRY = f"{d.BASE}/源代码/初始代码.t"


def sh(cmd):
    return vd.adb_shell(cmd)


def probe(step, pool=None):
    log = b.probe_log()
    print(f"PROBE {step} backs={log.count('designer_back')} "
          f"opens={log.count('designer_open file=')} "
          f"state={d.probe_state()[-160:]} "
          f"texts={d.texts(pool)[:14] if pool else []}", flush=True)


def tap_probe(step, x, y, wait=1.8):
    print(f"TAP {step} ({x},{y})", flush=True)
    vd.tap(x, y, wait)
    pool = d.raw_dump("after_" + step)
    probe(step, pool)
    return pool


def in_designer():
    return "page=Designer" in d.probe_state()


def open_via_runcfg():
    pool = d.raw_dump("editor_for_runcfg")
    if b.has("退出选择", pool):
        d.tap_label("退出选择", pool, 1.4)
        pool = d.raw_dump("editor_selection_off")
    if not b.has("运行配置", pool):
        pool = b.open_project(NAME)
        if b.has("退出选择", pool):
            d.tap_label("退出选择", pool, 1.4)
            pool = d.raw_dump("editor_selection_off2")
    for attempt in range(4):
        b.tap_text("运行配置", pool, 1.8, exact=False,
                   fallback=(140, 25))
        pool = d.poll_dump("run_config", "更新到设计器", tries=4)
        if b.has("更新到设计器", pool):
            break
        pool = d.raw_dump("run_config_retry")
    sheet_rows = [(bb, (bb[0] + bb[2]) / 2, (bb[1] + bb[3]) / 2)
                  for t, bb, _ in pool
                  if t == "更新到设计器" and bb[1] > 200]
    print("runcfg sheet rows", sheet_rows, flush=True)
    if sheet_rows:
        row = max(sheet_rows, key=lambda c: c[2])
        vd.tap(row[1], row[2], 2.4)
    pool = d.poll_dump("designer_runcfg", "设计布局 · 初始代码.t",
                       tries=8)
    probe("runcfg_open", pool)
    return pool


def back_tap_series(tag):
    """Tap 返回 at centre / right edge / left edge, then controls."""
    pool = tap_probe(tag + "_back_center", 33, 24)
    if in_designer():
        pool = tap_probe(tag + "_back_right", 55, 24)
    if in_designer():
        pool = tap_probe(tag + "_back_left", 12, 24)
    if in_designer():
        # Control 1: floating 编辑 opens the left drawer?
        pool = tap_probe(tag + "_floating_edit", 22, 457)
        pool = d.close_drawer(pool)
        probe(tag + "_drawer_closed", pool)
    if in_designer():
        # Control 2: 保存 corner (ribbon-safe) -> 已保存到 message?
        pool = tap_probe(tag + "_save_corner", 353, 36, 2.0)
    if in_designer():
        pool = tap_probe(tag + "_back_center2", 33, 24)
    if in_designer():
        print("KEY system_back", flush=True)
        b.key(4, 1.6)
        pool = d.raw_dump("after_system_back")
        probe(tag + "_system_back", pool)
    return pool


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
        d.make_project()
        b.launch_home()
        pool = b.bottom_nav("设置")
        for t, _, _ in pool:
            if t in ("默认暗色主题", "默认亮色主题", "跟随系统"):
                orig_theme = t
        print("orig theme", orig_theme, flush=True)
        b.set_theme("默认亮色主题")
        sh("logcat -c")

        # ---- entry A: run-config 更新到设计器 (the failing path)
        pool = b.open_project(NAME)
        probe("editor_open", pool)
        open_via_runcfg()
        back_tap_series("runcfg")

        # ---- entry B (control): editor long-press 设计布局
        menu = d.editor_long_menu()
        print("menu texts", d.texts(menu)[:20], flush=True)
        d.tap_label("设计布局", menu, 2.2)
        pool = d.poll_dump("designer_longpress",
                           "设计布局 · 初始代码.t", tries=8)
        if b.has("布局设计须知", pool):
            d.tap_label("知道了", pool, 1.8)
            pool = d.poll_dump("designer_longpress2",
                               "设计布局 · 初始代码.t", tries=5)
        probe("longpress_open", pool)
        back_tap_series("longpress")
    finally:
        try:
            label = {"跟随系统": "跟随系统（自有）",
                     None: "默认亮色主题"}.get(orig_theme, orig_theme)
            b.set_theme(label)
        except Exception as e:
            print("theme restore fail", e, flush=True)
        b._feeder["stop"] = True
        sh(f"rm -rf {d.BASE} /sdcard/ui-vd.xml "
           "/sdcard/b1220-cap.png; true")
        print("cleaned; projects:",
              sh("ls /sdcard/AsterIDE/Projects"), flush=True)
        print("main_before", main_before, flush=True)
        print("main_after", sh("dumpsys activity activities | "
                               "grep topResumedActivity"),
              flush=True)
    print("BACKPROBE1221_DONE", flush=True)


vd.SCENARIOS["backprobe1221"] = scenario
vd.FRAME_MARKS["backprobe1221"] = []
if __name__ == "__main__":
    if len(sys.argv) < 2:
        sys.argv = [sys.argv[0], "backprobe1221"]
    vd.sh("adb", "push", os.path.expanduser(
        "~/phone-verify-inbox/scrcpy-server.jar"),
        "/data/local/tmp/scrcpy-server.jar")
    vd.main()
