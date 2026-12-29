#!/usr/bin/env python3
# Highlight first-frame + cross-project rendering acceptance
# (2026-12-19 video): open an Android project, go back, open a
# webpage project in a fresh editor session -- the webpage file
# must paint with its own spans on every line (the bug painted
# the previous project's spans, lines 7+ black), and colour must
# be present in the first frames after opening, not ~200ms later.
# Self-created HLFFA/HLFFW only; removed in finally.
import importlib.util
import os
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))


def load(name, fn):
    spec = importlib.util.spec_from_file_location(name, os.path.join(HERE, fn))
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


sl2 = load("vd_sl2", "vd-sl2.py")
p2, vd = sl2.p2, sl2.vd
check, has, dump = p2.check, p2.has, p2.dump

ANDROID = [
    "类 启动窗口 : 窗口",
    "    事件 启动窗口:创建完毕()",
    "        申请所有权限()",
    "        弹出提示([[你好，结绳！]])",
    "    结束 事件",
    "结束 类",
]
WEB = sl2.ENTRY[:13]


def bands_of(mark_name):
    vd.mark(mark_name)
    png = sl2.frame_png(mark_name)
    bands = sl2.line_saturation(png) if png else []
    print(mark_name, "bands", bands, flush=True)
    return bands


def scenario_hlff():
    p2.make_project("HLFFA", ANDROID, "com.inanib.hlffa")
    p2.make_project("HLFFW", WEB, "com.inanib.hlffw",
                    template="tieapp_web")
    try:
        pool = p2.open_editor("HLFFA")
        check("android_open", has("初始代码.t", pool),
              str([t for t, _ in pool][:15]))
        time.sleep(2.0)
        bands = bands_of("hlff_android")
        check("android_coloured",
              len(bands) >= 4 and
              sum(1 for b in bands[:6] if b[2] >= 15) >= 4,
              str([b[2] for b in bands[:6]]))
        # Back home, then open the webpage project: fresh editor
        # session, counters restart -- the rendering-error repro.
        p2.key(4)
        time.sleep(1.5)
        pool = dump("hlff_home")
        check("back_home", has("HLFFW", pool),
              str([t for t, _ in pool][:20]))
        t0 = time.time()
        vd.tap_text("HLFFW", 0.1, fallback=(104, 156))
        # Early frame ~0.45s after the tap: the old path needed
        # grammar compile + 400ms kick (~600ms+); prewarm + inline
        # analysis + 60ms kick must be coloured by now.
        time.sleep(0.35)
        vd.mark("hlff_web_early")
        time.sleep(2.5)
        bands = bands_of("hlff_web")
        check("web_own_spans_every_line",
              len(bands) >= 10 and all(b[2] >= 15 for b in bands[:12]),
              " ".join(f"band{i}:sat={b[2]}" for i, b in enumerate(bands)))
        png = os.path.join(vd.OUT, "hlff_web_early.png")
        if vd.extract_frame("hlff_web_early", png):
            early = sl2.line_saturation(png)
            print("early bands", early, flush=True)
            check("web_early_frame_coloured",
                  len(early) >= 8 and
                  sum(1 for b in early[:12] if b[2] >= 15) >= 8,
                  str([b[2] for b in early[:12]]))
        else:
            check("web_early_frame_coloured", False, "no frame extracted")
        print("web open-to-check s=", time.time() - t0, flush=True)
        # Scroll + edit keep colour.
        vd.swipe(200, 600, 200, 250, 1.2)
        bands = bands_of("hlff_web_scroll")
        check("web_after_scroll",
              sum(1 for b in bands[:12] if b[2] >= 15) >= 5,
              str([b[2] for b in bands[:12]]))
        vd.swipe(200, 250, 200, 700, 1.2)
        time.sleep(1.0)
        vd.tap(200, 200, 1.0)
        p2.type_text("abc")
        time.sleep(1.5)
        bands = bands_of("hlff_web_edit")
        check("web_after_edit",
              sum(1 for b in bands[:12] if b[2] >= 15) >= 8,
              str([b[2] for b in bands[:12]]))
        for _ in range(3):
            p2.key(67)
    finally:
        vd.adb_shell("rm -rf /sdcard/AsterIDE/projects/HLFFA "
                     "/sdcard/AsterIDE/projects/HLFFW")
        print("cleanup HLFFA HLFFW", flush=True)


if __name__ == "__main__":
    vd.SCENARIOS["hlff"] = scenario_hlff
    vd.main()
    failed = [n for n, ok in p2.RESULTS if not ok]
    print("HLFF_RESULTS", p2.RESULTS, flush=True)
    sys.exit(1 if failed else 0)
