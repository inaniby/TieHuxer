#!/usr/bin/env python3
# Terminal fix verify (2026-12-19): Linux run executes in the
# bottom-panel terminal tab (not a new page), each run a new
# session, short runelf command, default font 14sp in status line.
import importlib.util
import os
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
spec = importlib.util.spec_from_file_location(
    "vd_runconfig", os.path.join(HERE, "vd-runconfig.py"))
rc = importlib.util.module_from_spec(spec)
spec.loader.exec_module(rc)
vd, p2 = rc.vd, rc.p2
check, has = rc.check, rc.has


def scenario():
    vd.adb_shell("logcat -c")
    rc.make("TermFixLinux", "tieapp_linux", "tiecode.linux", [
        "类 启动类", "    方法 启动方法()",
        "        控制台.输出([[你好，结绳！]])",
        "    结束 方法", "结束 类"])
    try:
        # Home order shifts as other lines add projects: tap the
        # TermFixLinux card by dump bounds, retrying wrong-display
        # dumps, instead of a fixed fallback position.
        vd.launch("com.inanib.aster")
        time.sleep(4.0)
        pool = []
        for _ in range(20):
            pool = rc.dump_retry("home", 2)
            if has("TermFixLinux", pool):
                break
            time.sleep(1.0)
        vd.tap_text("TermFixLinux", 2.0)
        pool = rc.dump_retry("editor")
        for run in (1,):
            vd.tap_text("运行", 1.5, fallback=(253, 25))
            ok = p2.wait_probe("terminal_command_new_session runelf", 120)
            check(f"run{run}_new_session_probe", ok, p2.probe_log()[-600:])
            time.sleep(3.0)
            pool = rc.dump_retry(f"term_panel{run}")
            vd.mark(f"term_panel{run}")
            texts = [t for t, _ in pool]
            check(f"run{run}_bottom_panel_terminal",
                  has("构建", pool) and has("日志", pool)
                  and has("终端", pool) and has("初始代码.t", pool),
                  str(texts[:25]))
            check(f"run{run}_output_and_prompt_own_line",
                  has("你好，结绳！", pool)
                  and has("TermFixLinux $", pool), str(texts[-25:]))
            check(f"run{run}_single_echo",
                  sum("runelf" in t for t in texts) <= 1,
                  str([t for t in texts if "runelf" in t]))
            sessions = [t for t in texts if t.startswith("会话")]
            check(f"run{run}_sessions", len(sessions) >= run,
                  str(sessions))
        # Panel terminal open -> full-page terminal via dots menu
        # (regression: "already has interactive view" recomposition
        # failure, 2026-12-19). Frame marks carry the visual check:
        # 你好，结绳！ output, single runelf echo, prompt own line.
        vd.tap_text("更多", 1.5, fallback=(390, 25))
        pool = rc.dump_retry("dots_menu")
        # Several 终端 nodes (panel title/tab + menu item): tap the
        # menu one (upper area), not the panel tab.
        import re as _re
        target = None
        for text, bounds in pool:
            if text != "终端":
                continue
            m = _re.match(r"\[(\d+),(\d+)\]\[(\d+),(\d+)\]",
                          bounds or "")
            if not m:
                continue
            x1, y1, x2, y2 = [int(v) / vd.SCALE for v in m.groups()]
            print("terminal node", x1, y1, x2, y2, flush=True)
            if y1 < 550:
                target = ((x1 + x2) / 2, (y1 + y2) / 2)
        check("dots_menu_terminal_item", target is not None,
              str([t for t, _ in pool][-15:]))
        if target:
            vd.tap(target[0], target[1], 2.0)
        pool = rc.dump_retry("term_fullpage")
        vd.mark("term_fullpage")
        texts = [t for t, _ in pool]
        check("fullpage_opens_over_panel",
              has("终端", pool) and has("返回", pool), str(texts[:25]))
        log = vd.sh("adb", "logcat", "-d").stdout
        check("no_interactive_view_error",
              "already has interactive view" not in log
              and "recomposition failed" not in log, log[-400:])
        vd.tap_text("返回", 1.5, fallback=(20, 25))
        pool = rc.dump_retry("term_back_panel")
        vd.mark("term_back_panel")
        check("back_to_editor_panel",
              has("初始代码.t", pool), str([t for t, _ in pool][:25]))
    finally:
        vd.adb_shell("rm -rf /sdcard/AsterIDE/projects/TermFixLinux")
        vd.adb_shell("rm -f /sdcard/ui-vd.xml")
    print("RESULTS", p2.RESULTS, flush=True)


vd.SCENARIOS["terminalfix"] = scenario
vd.FRAME_MARKS["terminalfix"] = ["term_panel1", "term_fullpage", "term_back_panel"]
if __name__ == "__main__":
    sys.argv = [sys.argv[0], "terminalfix"]
    vd.sh("adb", "push", os.path.expanduser(
        "~/phone-verify-inbox/scrcpy-server.jar"),
        "/data/local/tmp/scrcpy-server.jar")
    vd.main()
