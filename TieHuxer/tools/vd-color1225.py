#!/usr/bin/env python3
# Acceptance 2026-12-25 color1225: MD template theme color
# #2196f3 -> #1763eb, HUI template thumbnail purple -> blue,
# HUI built button color reported honestly (compiler side).
import importlib.util
import os
import time

HERE = os.path.dirname(os.path.abspath(__file__))


def load(name, fn):
    spec = importlib.util.spec_from_file_location(
        name, os.path.join(HERE, fn))
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


glass = load("vd_glass1225", "vd-glass1225.py")
dual, d, h, b, vd = glass.dual, glass.d, glass.h, glass.b, glass.vd
item, texts, sh = d.item, d.texts, d.sh
tap_exact = glass.tap_exact
blue, purple = glass.blue, glass.purple


def scenario():
    b.try_screencap()
    if not b._screencap_ok:
        b.start_feeder()
        time.sleep(2.0)
    orig_theme = None
    try:
        sh("am force-stop com.inanib.aster")
        b.launch_home()
        pool = b.bottom_nav("设置")
        for t in texts(pool):
            if t in ("默认暗色主题", "默认亮色主题", "跟随系统"):
                orig_theme = t
        b.set_theme("默认亮色主题")
        sh("logcat -c")

        # ---- template cards: HUI thumbnail blue, no MD purple
        sh("rm -rf /sdcard/AsterIDE/Projects/ColorMD1225; true")
        d.NAME = "ColorMD1225"
        d.BASE = "/sdcard/AsterIDE/Projects/ColorMD1225"
        d.ENTRY = f"{d.BASE}/源代码/初始代码.t"
        h.ANAME = "ColorMD1225"
        pool = h.open_create()
        if not b.has("结绳安卓工程", pool):
            pool = h.select_type(pool, "结绳安卓工程")
        if not tap_exact("选择模板", pool, 2.0):
            tap_exact("工程模板", pool, 2.0)
        pool = d.raw_dump("templates")
        for _ in range(6):
            if b.has("HUI模板", pool):
                break
            vd.swipe(205, 700, 205, 350, 1.0)
            pool = d.raw_dump("templates_scroll")
        frame = b.snap("color_templates")
        bc, pc = blue(frame), purple(frame)
        item("hui_thumbnail_blue", bc > 800 and pc < 800,
             f"blue={bc} purple={pc} frame={frame}")

        # ---- MD template: entry theme color #1763eb
        tap_exact("MD主题模板", pool, 2.0)
        pool = d.raw_dump("create_after_template")
        h.edit_labeled(pool, "工程名称", "ColorMD1225")
        pool = h.submit_create()
        pool = b.open_project("ColorMD1225")
        item("md_editor_open", b.has("运行配置", pool)
             or b.has("初始代码.t", pool), texts(pool)[:15])
        src = sh("cat /sdcard/AsterIDE/Projects/ColorMD1225"
                 "/源代码/初始代码.t 2>&1")
        item("md_theme_1763eb", src.count("#1763eb") >= 3
             and "#2196f3" not in src,
             f"1763eb={src.count('#1763eb')} "
             f"2196f3={src.count('#2196f3')}")

        # ---- HUI template: preview vs built (honest)
        b.launch_home()
        pool = glass.create_project("HUI模板", "Color1225")
        item("hui_editor_open", b.has("运行配置", pool)
             or b.has("初始代码.t", pool), texts(pool)[:15])
        for _ in range(30):
            out = sh("find /sdcard/AsterIDE/Projects/Color1225"
                     "/绳包/HuxerUI基本库 -type f 2>/dev/null | wc -l")
            if out.strip().isdigit() and int(out.strip()) >= 24:
                break
            time.sleep(2.0)
        pool = dual.open_designer()
        item("hui_designer_open", d.designer_top(pool),
             texts(pool)[:14])
        # Preview registry scan is async after designer opens;
        # poll frames until the actual-effect preview renders.
        frame, pc, bc = None, 0, 0
        for _ in range(15):
            frame = b.snap("color_hui_designer")
            pc, bc = purple(frame), blue(frame)
            if bc > 800:
                break
            time.sleep(2.0)
        item("hui_preview_blue_capsule", bc > 800 and pc < 300,
             f"purple={pc} blue={bc} frame={frame}")
        glass.exit_designer()
        pool = b.open_project("Color1225")
        _, built = glass.build_and_shot("Color1225", "hui")
        item("hui_built_blue", blue(built) > 800
             and purple(built) < 300,
             f"blue={blue(built)} purple={purple(built)} "
             f"frame={built}")
    finally:
        try:
            if orig_theme:
                b.set_theme(orig_theme)
            sh("rm -rf /sdcard/AsterIDE/Projects/Color1225 "
               "/sdcard/AsterIDE/Projects/ColorMD1225; true")
            print("projects_after",
                  sh("ls /sdcard/AsterIDE/Projects"), flush=True)
        except Exception as e:
            print("cleanup", e, flush=True)
    failed = [k for k, v in d.ITEMS.items() if not v]
    print(f"COLOR1225_DONE items={len(d.ITEMS)} failed={failed}",
          flush=True)
    return 1 if failed else 0


if __name__ == "__main__":
    import sys
    vd.SCENARIOS["color1225"] = scenario
    vd.FRAME_MARKS["color1225"] = []
    sys.argv = [sys.argv[0], "color1225"]
    vd.sh("adb", "push", os.path.expanduser(
        "~/phone-verify-inbox/scrcpy-server.jar"),
        "/data/local/tmp/scrcpy-server.jar")
    vd.main()
