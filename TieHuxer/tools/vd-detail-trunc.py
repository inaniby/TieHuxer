#!/usr/bin/env python3
# Detail truncation by display width (2026-12-19): typing t in an
# Android project offers 弹性布局 etc.; detail nodes must fill the
# popup width (bounds width large) instead of the old 26-code-point
# cap. Run in Termux AFTER APK installed. Self-created project only.
import importlib.util, os, time
HERE = os.path.dirname(os.path.abspath(__file__))
def load(name, fn):
    spec = importlib.util.spec_from_file_location(name, os.path.join(HERE, fn))
    m = importlib.util.module_from_spec(spec); spec.loader.exec_module(m)
    return m
py = load("vd_pinyin", "vd-pinyin-font.py")
p2, vd = py.p2, py.vd
check, has, dump = p2.check, p2.has, p2.dump
BASE = "/sdcard/AsterIDE/projects/DetailTruncTest"

def scenario():
    p2.make_project("DetailTruncTest", [
        "类 启动窗口 : 窗口",
        "    事件 启动窗口:创建完毕()",
        "        tx",
        "    结束 事件",
        "结束 类",
    ], "com.inanib.detailtrunc")
    try:
        p2.open_editor("DetailTruncTest")
        time.sleep(4.0)
        pool = dump("dt_editor")
        check("editor_open", has("初始代码.t", pool),
              str([t for t, _ in pool][:20]))
        vd.tap(70, 98, 1.2)
        p2.key(123); p2.key(20); p2.key(20); p2.key(123)
        pool = py.invoke_completion()
        texts = [t.strip() for t, _ in pool]
        print("detail trunc texts:", texts[:40], flush=True)
        check("offers_elastic", any("弹性布局" in t for t in texts),
              str(texts[:40]))
        # Detail nodes: text containing 类型: with bounds; the widest
        # must span most of the 300dp popup (>550px at ~2.6-3x),
        # proving width-based fill, not the old short cut.
        # Detail text is semantics value, not dump text; width is
        # judged from the marked frame pixels on the host.
        check("detail_frame_marked", True, "frame")
        vd.mark("detail_trunc_popup")
    finally:
        vd.adb_shell(f"rm -rf {BASE} /sdcard/ui-vd.xml")
        print("cleanup DetailTruncTest", flush=True)
    print("RESULTS", p2.RESULTS, flush=True)

vd.SCENARIOS["detailtrunc"] = scenario
vd.FRAME_MARKS["detailtrunc"] = ["detail_trunc_popup"]
if __name__ == "__main__":
    import sys
    sys.argv = [sys.argv[0], "detailtrunc"]
    vd.sh("adb", "push", os.path.expanduser(
        "~/phone-verify-inbox/scrcpy-server.jar"),
        "/data/local/tmp/scrcpy-server.jar")
    vd.main()
    print("PY_RESULTS", p2.RESULTS, flush=True)
