#!/usr/bin/env python3
# Selection bar vs original (2026-12-20): double-tap, dump bounds
# of 选择文字/全选/剪切/复制/粘贴/退出选择, frame for pixels.
import importlib.util, os, time
HERE = os.path.dirname(os.path.abspath(__file__))
def load(name, fn):
    spec = importlib.util.spec_from_file_location(name, os.path.join(HERE, fn))
    m = importlib.util.module_from_spec(spec); spec.loader.exec_module(m)
    return m
sl2 = load("vd_sl2", "vd-sl2.py")
p2, vd = sl2.p2, sl2.vd
check, has, dump = p2.check, p2.has, p2.dump
BASE = "/sdcard/AsterIDE/projects/SelBarTest"

def scenario():
    p2.make_project("SelBarTest", [
        "类 启动窗口 : 窗口",
        "    事件 启动窗口:创建完毕()",
        "        调试输出([[你好]])",
        "    结束 事件",
        "结束 类",
    ], "com.inanib.selbar")
    try:
        p2.open_editor("SelBarTest")
        time.sleep(4.0)
        for (tx, ty) in [(110,140),(120,145),(100,135),(150,160),(90,140),(130,125)]:
            vd.tap(tx, ty, 0.05)
            vd.tap(tx, ty, 1.2)
            pool = dump("selbar")
            if has("选择文字", pool):
                break
            time.sleep(1.0)
        vd.mark("selbar")
        time.sleep(1.0)
        pool = dump("selbar2")
        for label in ("退出选择", "选择文字", "全选", "剪切", "复制", "粘贴"):
            hits = [b for t, b in pool if t == label]
            print("BOUNDS", label, hits, flush=True)
            check("sel_" + label, bool(hits), str(hits))
        print("POOL", [(t, b) for t, b in pool][:30], flush=True)
    finally:
        vd.adb_shell(f"rm -rf {BASE} /sdcard/ui-vd.xml")
        print("cleanup SelBarTest", flush=True)
    print("RESULTS", p2.RESULTS, flush=True)

vd.SCENARIOS["selbar"] = scenario
vd.FRAME_MARKS["selbar"] = ["selbar"]
if __name__ == "__main__":
    import sys
    sys.argv = [sys.argv[0], "selbar"]
    vd.sh("adb", "push", os.path.expanduser(
        "~/phone-verify-inbox/scrcpy-server.jar"),
        "/data/local/tmp/scrcpy-server.jar")
    vd.main()
    failed = [n for n, ok in p2.RESULTS if not ok]
    print("SELBAR_RESULTS", p2.RESULTS, flush=True)
    sys.exit(1 if failed else 0)
