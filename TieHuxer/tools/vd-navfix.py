#!/usr/bin/env python3
# Nav fix acceptance (2026-12-20): goto base class 窗口 must land on
# 类 窗口 in 绳包 (not a same-named method parameter), long-press menu
# has 转到定义 and no 转到实现, selection bar does not push the
# tab bar/editor down (equal-height placeholder).
# Run in Termux AFTER APK installed. Self-created NavFixTest only.
import importlib.util, os, time
HERE = os.path.dirname(os.path.abspath(__file__))
def load(name, fn):
    spec = importlib.util.spec_from_file_location(name, os.path.join(HERE, fn))
    m = importlib.util.module_from_spec(spec); spec.loader.exec_module(m)
    return m
sl2 = load("vd_sl2", "vd-sl2.py")
p2, vd = sl2.p2, sl2.vd
check, has, dump = p2.check, p2.has, p2.dump
BASE = "/sdcard/AsterIDE/projects/NavFixTest"

def tab_y(pool):
    b = p2.bounds_of("初始代码.t", pool)
    return b[1] if b else None

def scenario():
    p2.make_project("NavFixTest", [
        "类 启动窗口 : 窗口",
        "    事件 启动窗口:创建完毕()",
        "        调试输出([[你好]])",
        "    结束 事件",
        "结束 类",
    ], "com.inanib.navfix")
    try:
        p2.open_editor("NavFixTest")
        # Wait for 绳包 materialization so 类 窗口 is resolvable.
        rope = BASE + "/绳包/安卓基本库/源代码/环境/安卓_窗口.t"
        for _ in range(30):
            out = vd.adb_shell(f"ls {rope} 2>/dev/null")
            if "安卓_窗口" in str(out):
                break
            time.sleep(2.0)
        time.sleep(3.0)
        pool = dump("navfix_editor")
        check("editor_open", has("初始代码.t", pool),
              str([t for t, _ in pool][:20]))
        y0 = tab_y(pool)
        print("TAB_Y_BEFORE", y0, flush=True)
        # Double-tap select -> selection bar; tab bar must not move.
        sel = None
        for (tx, ty) in [(110,140),(120,145),(100,135),(150,160),(90,140),(130,125)]:
            vd.tap(tx, ty, 0.05)
            vd.tap(tx, ty, 1.2)
            pool = dump("navfix_selbar")
            if has("选择文字", pool):
                sel = pool
                break
            time.sleep(1.0)
        check("selbar_shown", sel is not None,
              str([t for t, _ in pool][:20]))
        y1 = tab_y(pool) if sel else None
        print("TAB_Y_AFTER", y1, flush=True)
        check("selbar_no_push",
              y0 is not None and y1 is not None and abs(y1 - y0) <= 1.0,
              f"before={y0} after={y1}")
        vd.mark("navfix_selbar")
        vd.tap_text("退出选择", 1.5)
        # Long-press on base class 窗口 (line 0, after the colon).
        vd.adb_shell("logcat -c")
        menu = None
        # Calibrate with nav_press probe: need caret line=0 and
        # col 9-10 （窗口 after `类 启动窗口 : `), else back+retry.
        import re
        cands = [(155, y) for y in range(80, 151, 5)] + \
                [(x, y) for y in range(80, 151, 5)
                 for x in (135, 175, 120, 195)]
        for (tx, ty) in cands:
            vd.long_press(tx, ty, 1.5)
            pool = dump("navfix_menu")
            if not has("转到定义", pool):
                vd.tap_text("关闭菜单", 0.8)
                time.sleep(0.5)
                continue
            presses = [ln for ln in p2.probe_log().splitlines()
                       if "nav_press" in ln]
            m = re.search(r"line=(\d+) col=(\d+)",
                          presses[-1] if presses else "")
            print("press at", tx, ty, presses[-1:] , flush=True)
            if m and int(m.group(1)) == 0 and 8 <= int(m.group(2)) <= 11:
                menu = pool
                print("long_menu at", tx, ty, flush=True)
                break
            vd.tap_text("关闭菜单", 0.8)
            time.sleep(0.5)
        check("long_menu", menu is not None,
              str([t for t, _ in pool][:30]))
        if menu is not None:
            check("no_goto_impl", not has("转到实现", menu),
                  str([t for t, _ in menu][:30]))
            vd.tap_text("转到定义", 2.0)
            goto = p2.wait_probe("nav_goto", 10)
            check("goto_type_pos",
                  bool(goto) and "word=窗口" in goto and "type=1" in goto,
                  str(goto))
            jump = p2.wait_probe("nav_jump", 10)
            check("goto_base_class",
                  bool(jump) and "安卓_窗口.t" in jump
                  and "line=722" in jump,
                  str(jump))
            pool = dump("navfix_jumped")
            check("jumped_tab", has("安卓_窗口.t", pool),
                  str([t for t, _ in pool][:20]))
            vd.mark("navfix_jumped")
    finally:
        vd.adb_shell(f"rm -rf {BASE} /sdcard/ui-vd.xml")
        print("cleanup NavFixTest", flush=True)
    print("RESULTS", p2.RESULTS, flush=True)

vd.SCENARIOS["navfix"] = scenario
vd.FRAME_MARKS["navfix"] = ["navfix_selbar", "navfix_jumped"]
if __name__ == "__main__":
    import sys
    sys.argv = [sys.argv[0], "navfix"]
    vd.sh("adb", "push", os.path.expanduser(
        "~/phone-verify-inbox/scrcpy-server.jar"),
        "/data/local/tmp/scrcpy-server.jar")
    vd.main()
    failed = [n for n, ok in p2.RESULTS if not ok]
    print("NAVFIX_RESULTS", p2.RESULTS, flush=True)
    sys.exit(1 if failed else 0)
