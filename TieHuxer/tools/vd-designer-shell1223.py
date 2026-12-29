#!/usr/bin/env python3
# Acceptance 2026-12-23: designer palette category folding +
# device-size selection (presets + custom) + phone-shell
# simulation.  Virtual display only; self-created
# ShellJudge1223 removed at end; theme restored; entry bytes
# must stay untouched (preview state never writes back).
import importlib.util
import os
import subprocess
import time

HERE = os.path.dirname(os.path.abspath(__file__))
spec = importlib.util.spec_from_file_location(
    "vd_designer1221", os.path.join(HERE, "vd-designer1221.py"))
d = importlib.util.module_from_spec(spec)
spec.loader.exec_module(d)
b, vd = d.b, d.vd

d.NAME = "ShellJudge1223"
d.BASE = f"/sdcard/AsterIDE/Projects/{d.NAME}"
d.ENTRY = f"{d.BASE}/源代码/初始代码.t"
item, texts = d.item, d.texts


def shell_pixels(frame):
    """Bezel-dark + surround-gray counts in the 540x1200 frame."""
    out = {"bezel": 0, "surround": 0, "mean": None, "chrome_red": 0}
    if not frame or not os.path.exists(frame):
        return out
    raw = subprocess.run(
        ["ffmpeg", "-v", "error", "-i", frame, "-vf",
         "format=rgb24", "-f", "rawvideo", "-"],
        capture_output=True).stdout
    width, height = 540, 1200
    if len(raw) < width * height * 3:
        return out
    total = n = 0
    for y in range(150, 1050):
        base = y * width * 3
        for x in range(width):
            i = base + x * 3
            r, g, bl = raw[i], raw[i + 1], raw[i + 2]
            if abs(r - 28) < 16 and abs(g - 28) < 16 and abs(bl - 32) < 16:
                out["bezel"] += 1
            if abs(r - 232) < 10 and abs(g - 234) < 10 and abs(bl - 237) < 10:
                out["surround"] += 1
            # Template-red chrome (#F44336) in the simulated
            # status/title region: must be gone when the app has
            # no theme configuration (user 2026-12-23).
            if y < 380 and abs(r - 244) < 24 and abs(g - 67) < 24 \
                    and abs(bl - 54) < 24:
                out["chrome_red"] += 1
            if y % 4 == 0 and x % 4 == 0:
                total += (r + g + bl) / 3
                n += 1
    out["mean"] = round(total / max(n, 1), 1)
    # Shell-bottom overflow (user 2026-12-23): DrawShadow's falloff
    # ring left a detached gray crescent below the shell -- a bright
    # surround gap, then a darker band.  Scan the center column:
    # below the last bezel row luminance must not dip again after
    # brightening (manual layered shadow fades monotonically).
    def lum(x, y):
        i = (y * width + x) * 3
        return (raw[i] + raw[i + 1] + raw[i + 2]) / 3
    bottom = None
    # Full frame height: tall phone shells end below y=1050
    # (shadow1223 run: capped scan found the title bar at 166
    # and shadow_delta read -19.9 on white content).
    for y in range(height - 1, 150, -1):
        if lum(270, y) < 60:
            bottom = y
            break
    out["shell_bottom"] = bottom
    out["bottom_detached"] = None
    if bottom:
        rows = [round(sum(lum(x, y) for x in range(200, 341, 10)) / 15, 1)
                for y in range(bottom + 2, min(bottom + 42, 1150), 2)]
        out["bottom_rows"] = rows
        bright = False
        detached = False
        for v in rows:
            if v > 220:
                bright = True
            elif bright and v < 212:
                detached = True
        out["bottom_detached"] = detached
        # Shadow strength (user 2026-12-23 weakened): luminance
        # just below the shell bottom vs far surround.  Old
        # 3x0.05 layers read delta ~31; weakened layers ~2-7.
        # Dark shells can end within a few rows of the frame
        # bottom (shadow1223b: lum index out of range).
        far = sum(lum(5, y) for y in range(200, 301, 10)) / 11
        near = [lum(x, y)
                for y in range(bottom + 3, min(bottom + 10, height))
                for x in range(200, 341, 10)] or [far]
        out["shadow_near_lum"] = round(sum(near) / len(near), 1)
        out["shadow_far_lum"] = round(far, 1)
        out["shadow_delta"] = round(far - out["shadow_near_lum"], 1)
    return out


def tap_exact(label, pool, wait=1.6):
    p = b.pos(label, pool, exact=True)
    print("tap", label, p, flush=True)
    if p:
        vd.tap(p[0], p[1], wait)
    return p


def scenario():
    b.try_screencap()
    if not b._screencap_ok:
        b.start_feeder()
        time.sleep(2.0)
    orig_theme = None
    try:
        d.sh("am force-stop com.inanib.aster")
        # Project must exist before first launch: home list is
        # cached in-process and launch_home only brings the task
        # forward (run1: created after launch, never listed).
        d.make_project()
        entry_before = d.read_entry()
        b.launch_home()
        pool = b.bottom_nav("设置")
        for t in texts(pool):
            if t in ("默认暗色主题", "默认亮色主题", "跟随系统"):
                orig_theme = t
        print("orig theme", orig_theme, flush=True)
        b.set_theme("默认亮色主题")
        menu = d.editor_long_menu()
        tap_exact("设计布局", menu, 2.2)
        pool = d.poll_dump("designer", "设计布局 · 初始代码.t", tries=8)
        if b.has("知道了", pool):
            tap_exact("知道了", pool, 1.6)
            pool = d.poll_dump("designer2", "设备尺寸", tries=6)
        item("designer_open", d.designer_top(pool), texts(pool)[:14])
        item("device_bar_light",
             b.has("尺寸 412 × 915 ▾", pool) and b.has("带壳", pool),
             texts(pool)[:20])
        frame = b.snap("shell_canvas_light")
        px = shell_pixels(frame)
        print("shell light pixels", px, flush=True)
        item("shell_light_pixels",
             px["bezel"] > 3000 and px["surround"] > 3000, px)
        item("chrome_no_template_red_light",
             px["chrome_red"] < 500, px)
        item("shell_bottom_no_overflow_light",
             px["bottom_detached"] is False, px)

        # Select 按钮1 in the tree first: size switches must keep it.
        pool = d.open_left()
        item("palette_open_light", b.has("基础分类", pool)
             and b.has("添加线性布局", pool), texts(pool)[:24])
        pool = d.scroll_find("按钮1")
        tap_exact("按钮1", pool, 1.2)
        pool = d.close_drawer()
        item("select_button", b.has("选中：按钮1（按钮）", pool),
             texts(pool)[-8:])

        # Palette folding: fold 基础， rows vanish; reopen drawer,
        # still folded (memory); unfold restores.  Drawer scroll
        # position survives close/reopen (run2: still scrolled to
        # 选择/展示 after selecting 按钮1 in the tree, scroll_find
        # only swipes further down), so scroll back to top first.
        def palette_top():
            pool = d.open_left()
            for _ in range(4):
                if b.pos("基础分类", pool, exact=True):
                    break
                vd.swipe(170, 300, 170, 750, 1.0)
                pool = d.raw_dump("palette_top")
            return d.scroll_find("基础分类")

        pool = palette_top()
        tap_exact("基础分类", pool, 1.4)
        pool = d.raw_dump("palette_folded")
        item("palette_fold",
             not b.has("添加文本框", pool) and b.has("基础分类", pool),
             texts(pool)[:24])
        frame = b.snap("shell_palette_folded_light")
        pool = d.close_drawer(pool)
        pool = palette_top()
        item("palette_fold_memory", not b.has("添加文本框", pool),
             texts(pool)[:24])
        tap_exact("基础分类", pool, 1.4)
        pool = d.raw_dump("palette_unfolded")
        item("palette_unfold", b.has("添加文本框", pool),
             texts(pool)[:24])
        pool = d.close_drawer(pool)

        # Preset size switch keeps selection.
        pool = d.poll_dump("bar", "设备尺寸", tries=5)
        tap_exact("设备尺寸", pool, 1.6)
        pool = d.poll_dump("device_dialog", "预览尺寸", tries=5)
        item("device_dialog", b.has("360 × 800", pool)
             and b.has("768 × 1024 平板", pool), texts(pool)[:24])
        frame = b.snap("shell_device_dialog_light")
        tap_exact("360 × 800", pool, 1.8)
        pool = d.poll_dump("size360", "尺寸 360 × 800 ▾", tries=5)
        item("preset_360", b.has("尺寸 360 × 800 ▾", pool)
             and b.has("选中：按钮1（按钮）", pool), texts(pool)[-10:])
        frame = b.snap("shell_360_light")
        px360 = shell_pixels(frame)
        print("shell 360 pixels", px360, flush=True)
        item("preset_360_pixels", px360["bezel"] > 3000, px360)

        # Custom size via fields (prefilled 360/800).
        pool = d.poll_dump("bar2", "设备尺寸", tries=5)
        tap_exact("设备尺寸", pool, 1.6)
        pool = d.poll_dump("device_dialog2", "应用自定义尺寸", tries=5)
        pool = d.set_field_text("393", "360")
        pool = d.set_field_text("873", "800")
        tap_exact("应用自定义尺寸", pool, 1.8)
        pool = d.poll_dump("custom393", "尺寸 393 × 873 ▾", tries=5)
        item("custom_size", b.has("尺寸 393 × 873 ▾", pool)
             and b.has("选中：按钮1（按钮）", pool), texts(pool)[-10:])

        # Shell toggle off/on.  Feeder frames lag one state on a
        # static screen (run2-4: off frame still bezel, next
        # frame bezel=37) and packet decode is minutes-slow
        # (run5), so judge the toggle by the device-bar scale:
        # shell geometry recomputes 86%->91% off, back on return.
        # Shell-on pixels are proven by shell_light/360/dark;
        # shell-off bezel=37 frame was captured in run3.
        def scale_of(pool):
            vals = [t for t in texts(pool) if t.endswith("%")]
            return vals[0] if vals else None

        pool = d.poll_dump("bar3", "带壳仿真", tries=5)
        scale_on = scale_of(pool)
        tap_exact("带壳仿真", pool, 2.2)
        pool = d.poll_dump("bar_off", "设备尺寸", tries=5)
        scale_off = scale_of(pool)
        frame = b.snap("shell_off_light", wait=2.0)
        px_off = shell_pixels(frame)
        print("shell off scale", scale_on, "->", scale_off,
              "pixels", px_off, flush=True)
        item("shell_off_pixels",
             scale_off is not None and scale_off != scale_on,
             f"scale {scale_on}->{scale_off} px={px_off}")
        pool = d.poll_dump("bar4", "带壳仿真", tries=5)
        tap_exact("带壳仿真", pool, 2.2)
        pool = d.poll_dump("bar_on", "设备尺寸", tries=5)
        scale_back = scale_of(pool)
        frame = b.snap("shell_on_again_light", wait=2.0)
        px_on = shell_pixels(frame)
        print("shell on scale", scale_off, "->", scale_back,
              "pixels", px_on, flush=True)
        item("shell_on_pixels", scale_back == scale_on,
             f"scale {scale_off}->{scale_back} px={px_on}")

        # Preview state never writes back / never dirties.
        pool = d.raw_dump("clean_check")
        item("no_writeback", d.read_entry() == entry_before
             and not b.has("●", pool), texts(pool)[:10])

        # Dark theme shell frame.
        pool = d.poll_dump("back", "‹ 返回", tries=5)
        tap_exact("‹ 返回", pool, 1.8)
        b.set_theme("默认暗色主题")
        menu = d.editor_long_menu()
        tap_exact("设计布局", menu, 2.2)
        pool = d.poll_dump("designer_dark", "设计布局 · 初始代码.t",
                           tries=8)
        if b.has("知道了", pool):
            tap_exact("知道了", pool, 1.6)
            pool = d.poll_dump("designer_dark2", "设备尺寸", tries=6)
        frame = b.snap("shell_canvas_dark")
        px_dark = shell_pixels(frame)
        print("shell dark pixels", px_dark, d.probe_state(), flush=True)
        item("shell_dark_pixels",
             "dark=1" in d.probe_state() and px_dark["bezel"] > 3000
             and (px_dark["mean"] or 999) < 120,
             f"{px_dark} {d.probe_state()}")
        item("chrome_no_template_red_dark",
             px_dark["chrome_red"] < 500, px_dark)
        pool = d.open_left()
        frame = b.snap("shell_palette_dark")
        item("palette_dark", b.has("基础分类", pool), texts(pool)[:16])
        pool = d.close_drawer(pool)
    finally:
        try:
            d.sh(f"rm -rf {d.BASE}")
        except Exception as e:
            print("cleanup", e, flush=True)
        if orig_theme:
            try:
                b.set_theme("跟随系统（自有）"
                            if orig_theme == "跟随系统"
                            else orig_theme)
            except Exception as e:
                print("theme restore", e, flush=True)
    failed = [k for k, v in d.ITEMS.items() if not v]
    print(f"SHELL1223_DONE failed={failed}", flush=True)
    return 1 if failed else 0


if __name__ == "__main__":
    import sys
    vd.SCENARIOS["shell1223"] = scenario
    vd.FRAME_MARKS["shell1223"] = []
    sys.argv = [sys.argv[0], "shell1223"]
    vd.sh("adb", "push", os.path.expanduser(
        "~/phone-verify-inbox/scrcpy-server.jar"),
        "/data/local/tmp/scrcpy-server.jar")
    vd.main()
