#!/usr/bin/env python3
# 转到定义/查找引用/重命名/重构 acceptance (2026-12-19).
# Run in Termux AFTER APK installed. Self-created NavTest only.
import importlib.util, os, time
HERE = os.path.dirname(os.path.abspath(__file__))
def load(name, fn):
    spec = importlib.util.spec_from_file_location(name, os.path.join(HERE, fn))
    m = importlib.util.module_from_spec(spec); spec.loader.exec_module(m)
    return m
sl2 = load("vd_sl2", "vd-sl2.py")
p2, vd = sl2.p2, sl2.vd
check, has, dump = p2.check, p2.has, p2.dump
BASE = "/sdcard/AsterIDE/projects/NavTest"

def long_menu():
    for y in (225, 225, 222, 228, 220, 230):
        vd.long_press(121, y, 1.5)
        pool = dump("nav_menu")
        if has("转到定义", pool):
            print("long_menu y", y, flush=True)
            return pool
        vd.adb_shell(f"input -d {vd.display_id} keyevent 4"); time.sleep(0.5)
    return pool

def scenario():
    p2.make_project("NavTest", [
        "类 启动窗口 : 窗口",
        "    变量 计数 : 整数型 = 0",
        "    方法 增加(步长 : 整数型)",
        "        计数 = 计数 + 步长",
        "    结束 方法",
        "    事件 启动窗口:创建完毕()",
        "        增加(1)",
        "        调试输出(计数)",
        "    结束 事件",
        "结束 类",
    ], "com.inanib.navtest")
    try:
        p2.open_editor("NavTest")
        time.sleep(4.0)
        pool = dump("nav_editor")
        check("editor_open", has("初始代码.t", pool),
              str([t for t, _ in pool][:20]))
        pool = long_menu()
        check("long_menu", has("转到定义", pool),
              str([t for t, _ in pool][:30]))
        vd.tap_text("转到定义", 2.0)
        line = p2.wait_probe("nav_jump", 10)
        check("goto_def", bool(line) and "line=3" in line, str(line))
        pool = long_menu()
        vd.tap_text("查找引用", 2.0)
        pool = dump("nav_refs")
        texts = [t for t, _ in pool]
        check("refs_sheet", any("引用" in t for t in texts) and
              any("初始代码.t:3" in t for t in texts), str(texts[:30]))
        vd.tap_text("取消", 1.5)
        pool = long_menu()
        vd.tap_text("重命名", 2.0)
        pool = dump("nav_rename")
        check("rename_sheet", has("重命名", pool),
              str([t for t, _ in pool][:30]))
        vd.tap_text("取消", 1.5)
        pool = long_menu()
        vd.tap_text("代码重构", 2.0)
        pool = dump("nav_refactor")
        check("refactor_sheet", has("提取变量", pool) and
              has("提取方法", pool), str([t for t, _ in pool][:30]))
        vd.mark("nav_refactor")
    finally:
        vd.adb_shell(f"rm -rf {BASE} /sdcard/ui-vd.xml")
        print("cleanup NavTest", flush=True)
    print("RESULTS", p2.RESULTS, flush=True)

vd.SCENARIOS["nav"] = scenario
vd.FRAME_MARKS["nav"] = ["nav_refactor"]
if __name__ == "__main__":
    import sys
    sys.argv = [sys.argv[0], "nav"]
    vd.sh("adb", "push", os.path.expanduser(
        "~/phone-verify-inbox/scrcpy-server.jar"),
        "/data/local/tmp/scrcpy-server.jar")
    vd.main()
    failed = [n for n, ok in p2.RESULTS if not ok]
    print("NAV_RESULTS", p2.RESULTS, flush=True)
    sys.exit(1 if failed else 0)
