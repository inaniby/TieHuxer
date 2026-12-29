#!/usr/bin/env python3
# Acceptance 2026-12-24: HUI template thumbnail art on template card.
import importlib.util, os, subprocess, time
HERE = os.path.dirname(os.path.abspath(__file__))
def load(name, fn):
    spec = importlib.util.spec_from_file_location(name, os.path.join(HERE, fn))
    mod = importlib.util.module_from_spec(spec); spec.loader.exec_module(mod); return mod
dual = load("vd_dualschema1224", "vd-dualschema1224.py")
d, h, b, vd = dual.d, dual.h, dual.b, dual.vd
item, texts, sh = d.item, d.texts, d.sh
tap_exact = dual.tap_exact

def purple_count(jpg):
    if not jpg or not os.path.exists(jpg): return -1
    raw = subprocess.run(["ffmpeg","-v","error","-i",jpg,"-f","rawvideo","-pix_fmt","rgb24","-"],
                         capture_output=True).stdout
    n = 0
    for i in range(0, len(raw)-2, 3):
        r,g,bl = raw[i],raw[i+1],raw[i+2]
        if 70<r<150 and 40<g<120 and bl>120 and bl>r+25: n += 1
    return n

def templates_page():
    pool = h.open_create()
    if not b.has("结绳安卓工程", pool):
        pool = h.select_type(pool, "结绳安卓工程")
    if not tap_exact("选择模板", pool, 2.0):
        tap_exact("工程模板", pool, 2.0)
    pool = d.raw_dump("templates")
    for _ in range(6):
        if b.has("HUI模板", pool): break
        vd.swipe(205, 700, 205, 350, 1.0)
        pool = d.raw_dump("templates_scroll")
    return pool

def scenario():
    b.try_screencap()
    if not b._screencap_ok:
        b.start_feeder(); time.sleep(2.0)
    orig_theme = None
    try:
        sh("am force-stop com.inanib.aster")
        b.launch_home()
        pool = b.bottom_nav("设置")
        for t in texts(pool):
            if t in ("默认暗色主题","默认亮色主题","跟随系统"): orig_theme = t
        b.set_theme("默认亮色主题")
        pool = templates_page()
        item("hui_template_card", b.has("HUI模板", pool), texts(pool)[:20])
        frame = b.snap("huithumb_templates_light")
        pc = purple_count(frame)
        item("hui_thumb_purple_light", pc > 3000, f"purple={pc} frame={frame}")
        b.set_theme("默认暗色主题")
        pool = templates_page()
        frame = b.snap("huithumb_templates_dark")
        pc = purple_count(frame)
        item("hui_thumb_purple_dark", pc > 3000 and b.has("HUI模板", pool),
             f"purple={pc} frame={frame}")
    finally:
        if orig_theme: b.set_theme(orig_theme)
    failed = [k for k, v in d.ITEMS.items() if not v]
    print(f"HUITHUMB1224_DONE items={len(d.ITEMS)} failed={failed}", flush=True)
    return 1 if failed else 0

if __name__ == "__main__":
    import sys
    vd.SCENARIOS["huithumb1224"] = scenario
    vd.FRAME_MARKS["huithumb1224"] = []
    sys.argv = [sys.argv[0], "huithumb1224"]
    vd.sh("adb", "push", os.path.expanduser(
        "~/phone-verify-inbox/scrcpy-server.jar"),
        "/data/local/tmp/scrcpy-server.jar")
    vd.main()
