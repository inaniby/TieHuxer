#!/usr/bin/env python3
# Pinyin completion + 12/10sp popup (2026-12-19): typing tssc in
# an Android project must offer 调试输出 (global rope method);
# popup rows must not overlap (frame mark for pixel check).
# Run in Termux AFTER APK installed. Self-created PinyinTest only.
import importlib.util, os, time
HERE = os.path.dirname(os.path.abspath(__file__))
def load(name, fn):
    spec = importlib.util.spec_from_file_location(name, os.path.join(HERE, fn))
    m = importlib.util.module_from_spec(spec); spec.loader.exec_module(m)
    return m
sl2 = load("vd_sl2", "vd-sl2.py")
p2, vd = sl2.p2, sl2.vd
check, has, dump = p2.check, p2.has, p2.dump
BASE = "/sdcard/AsterIDE/projects/PinyinTest"

def invoke_completion():
    for attempt in range(3):
        pool = dump("py_symbol_bar")
        b = p2.bounds_of("→", pool)
        sy = (b[1] + b[3]) / 2 if b else 875
        print("symbol bar sy", sy, "attempt", attempt, flush=True)
        pos = None
        for _ in range(10):
            pool = dump("py_bar_scan")
            bb = p2.bounds_of("补全", pool)
            if bb:
                pos = ((bb[0] + bb[2]) / 2, (bb[1] + bb[3]) / 2)
            print("completion button pos", pos, flush=True)
            if pos and pos[0] < 340:
                break
            vd.swipe(300, sy, 200, sy, 0.8)
        if pos:
            vd.tap(pos[0], pos[1], 2.5)
            pool = dump("py_completion")
            if pool:
                return pool
        time.sleep(2.0)
    return dump("py_completion")

def scenario():
    p2.make_project("PinyinTest", [
        "类 启动窗口 : 窗口",
        "    事件 启动窗口:创建完毕()",
        "        tssc",
        "    结束 事件",
        "结束 类",
    ], "com.inanib.pinyintest")
    try:
        p2.open_editor("PinyinTest")
        time.sleep(4.0)  # rope materialize in background
        pool = dump("py_editor")
        check("editor_open", has("初始代码.t", pool),
              str([t for t, _ in pool][:20]))
        vd.tap(70, 98, 1.2)
        p2.key(123)  # MOVE_END (line 1)
        p2.key(20); p2.key(20)  # down to tssc line
        p2.key(123)
        pool = invoke_completion()
        texts = [t.strip() for t, _ in pool]
        print("pinyin completion texts:", texts[:40], flush=True)
        check("pinyin_tssc_offers_tiaoshishuchu",
              any("调试输出" in t for t in texts), str(texts[:40]))
        vd.mark("pinyin_popup")
    finally:
        vd.adb_shell(f"rm -rf {BASE} /sdcard/ui-vd.xml")
        print("cleanup PinyinTest", flush=True)
    print("RESULTS", p2.RESULTS, flush=True)

vd.SCENARIOS["pinyinfont"] = scenario
vd.FRAME_MARKS["pinyinfont"] = ["pinyin_popup"]
if __name__ == "__main__":
    import sys
    sys.argv = [sys.argv[0], "pinyinfont"]
    vd.sh("adb", "push", os.path.expanduser(
        "~/phone-verify-inbox/scrcpy-server.jar"),
        "/data/local/tmp/scrcpy-server.jar")
    vd.main()
    failed = [n for n, ok in p2.RESULTS if not ok]
    print("PY_RESULTS", p2.RESULTS, flush=True)
    sys.exit(1 if failed else 0)
