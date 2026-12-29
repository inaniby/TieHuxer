#!/usr/bin/env python3
# Batch1 registered-items verdict (2026-12-18): UI-002/034/038/039/
# 040/050/062 + center-menu gray icons + templates 2-column +
# immersive create/editor + yellow lib cube + lazy tree/open timing.
# Virtual display only; self-created Batch1Verify project, removed
# afterwards; theme/columns/font/spacing/color restored.
# Modes: argv scenario "batch1" (full) or "batch1timing" (open
# timing only, for the pre-fix package baseline).
import importlib.util
import os
import re
import subprocess
import time

HERE = os.path.dirname(os.path.abspath(__file__))
spec = importlib.util.spec_from_file_location(
    "vd_p2accept", os.path.join(HERE, "vd-p2accept.py"))
p2 = importlib.util.module_from_spec(spec)
spec.loader.exec_module(p2)
vd = p2.vd
check, has = p2.check, p2.has


def dump(label):
    pool = p2.dump(label)
    for _ in range(3):
        if pool:
            break
        time.sleep(1.5)
        pool = p2.dump(label)
    return pool

NAME = "Batch1Verify"
BASE = f"/sdcard/AsterIDE/projects/{NAME}"
ENTRY = [
    "类 启动窗口 : 窗口",
    "    事件 启动窗口:创建完毕()",
    "        弹出提示([[你好，结绳！]])",
    "    结束 事件",
    "结束 类",
]


def probe():
    return p2.probe_log()


def dark_now():
    lines = [l for l in probe().splitlines() if "state page=" in l]
    if not lines:
        return None
    m = re.search(r"dark=(\d)", lines[-1])
    return bool(int(m.group(1))) if m else None


def frame_pixels(mark_name):
    # screencap -a captures every display (main 1216x2688 + virtual
    # 1080x2400); pick the 1080-wide PNG. (-d wants the 64-bit
    # SurfaceFlinger id, not the logical display id; h264 mark
    # extraction mis-sorts past 999 frames.)
    import glob as glob_mod
    import struct
    vd.adb_shell("rm -f /sdcard/vd-frame*.png")
    vd.adb_shell("screencap -a -p /sdcard/vd-frame.png")
    listing = vd.adb_shell("ls /sdcard/vd-frame*.png 2>/dev/null")
    png = os.path.join(vd.OUT, mark_name + ".png")
    if os.path.exists(png):
        os.remove(png)
    for remote in listing.split():
        local = os.path.join(vd.OUT, os.path.basename(remote))
        vd.sh("adb", "pull", remote, local)
        try:
            with open(local, "rb") as f:
                head = f.read(24)
            width = struct.unpack(">I", head[16:20])[0]
        except Exception:
            continue
        if width == vd.W:
            os.replace(local, png)
        elif os.path.exists(local):
            os.remove(local)
    if not os.path.exists(png):
        print("frame_pixels: no virtual-display capture", listing,
              flush=True)
        return None, 0, 0
    raw = subprocess.run(
        ["ffmpeg", "-v", "error", "-i", png, "-vf", "format=rgb24",
         "-f", "rawvideo", "-"], capture_output=True).stdout
    return raw, vd.W, vd.H


def px(raw, w, x_dp, y_dp):
    x, y = int(x_dp * vd.SCALE), int(y_dp * vd.SCALE)
    i = (y * w + x) * 3
    return tuple(raw[i:i + 3])


def band_mean(raw, w, y0_dp, y1_dp, x0_dp=60, x1_dp=350):
    vals = []
    for y in range(int(y0_dp * vd.SCALE), int(y1_dp * vd.SCALE), 4):
        for x in range(int(x0_dp * vd.SCALE), int(x1_dp * vd.SCALE), 8):
            i = (y * w + x) * 3
            vals.append(sum(raw[i:i + 3]) / 3)
    return round(sum(vals) / max(1, len(vals)), 1)


def count_pixels(raw, w, cx, cy, r0, r1, pred):
    n = 0
    for y_dp in range(int(cy - r1), int(cy + r1)):
        for x_dp in range(int(cx - r1), int(cx + r1)):
            d = ((x_dp - cx) ** 2 + (y_dp - cy) ** 2) ** 0.5
            if r0 <= d <= r1 and pred(px(raw, w, x_dp, y_dp)):
                n += 1
    return n


def goto_home():
    vd.launch("com.inanib.aster")
    time.sleep(3.0)
    pool = dump("home")
    for _ in range(4):
        if has("功能", pool) and has("设置", pool):
            break
        if has("返回", pool):
            vd.tap_text("返回", 1.2, fallback=(30, 68))
        else:
            p2.key(4)
            time.sleep(1.0)
        pool = dump("home")
    return pool


def set_dark(want):
    # Settings bottom-bar dest center x~173, y~866.
    vd.tap(173, 866, 1.6)
    dump("settings")
    cur = dark_now()
    print("dark_now", cur, "want", want, flush=True)
    if cur is not None and cur != want:
        pool = dump("settings_switch")
        b = p2.bounds_of("夜间模式", pool)
        y = (b[1] + b[3]) / 2 if b else 255
        vd.tap(375, y, 1.6)  # switch at row right edge
        print("dark_after", dark_now(), flush=True)
    return dark_now()


def open_project_timed(label):
    pool = dump("home_before_open")
    pos = None
    for t, b in pool:
        if NAME in t:
            m = re.match(r"\[(\d+),(\d+)\]\[(\d+),(\d+)\]", b or "")
            if m:
                x1, y1, x2, y2 = (int(v) / vd.SCALE for v in m.groups())
                pos = ((x1 + x2) / 2, (y1 + y2) / 2)
    if not pos:
        pos = (104, 156)
    t0 = time.time()
    vd.tap(pos[0], pos[1], 0.2)
    seen = False
    while time.time() - t0 < 30:
        if has("初始代码.t"):
            seen = True
            break
        time.sleep(0.3)
    elapsed = time.time() - t0
    print(f"OPEN_TIMING {label} {elapsed:.2f}s seen={seen}", flush=True)
    time.sleep(1.0)
    return elapsed, seen


def timing_scenario():
    p2.make_project(NAME, ENTRY, "com.inanib.batch1verify")
    try:
        goto_home()
        open_project_timed("first_open_materialize")
        p2.key(4)  # back to home
        time.sleep(1.0)
        open_project_timed("second_open_steady")
        print("probe tail:", "\n".join(probe().splitlines()[-8:]),
              flush=True)
    finally:
        vd.adb_shell("am force-stop com.inanib.aster")
    print("RESULTS", p2.RESULTS, flush=True)


def immersive_check(mark_name, label):
    vd.mark(mark_name)
    time.sleep(0.6)
    raw, w, _ = frame_pixels(mark_name)
    if raw is None:
        check(f"immersive_{label}", False, "no frame")
        return
    status = band_mean(raw, w, 3, 18)
    topbar = band_mean(raw, w, 32, 44)
    nav = band_mean(raw, w, 892, 908)
    print(f"IMMERSIVE {label} status={status} topbar={topbar} "
          f"nav={nav}", flush=True)
    check(f"immersive_{label}_status", abs(status - topbar) <= 6,
          f"status={status} topbar={topbar}")


def scenario():
    p2.make_project(NAME, ENTRY, "com.inanib.batch1verify")
    vd.adb_shell("rm -f /sdcard/AsterIDE/export/Batch1Verify.tlb")
    original_dark = None
    try:
        goto_home()
        original_dark = dark_now()
        print("original_dark", original_dark, flush=True)

        # ---- dark round ----
        set_dark(True)
        goto_home()
        # Center menu (功能 dest).
        vd.tap(28, 866, 1.8)
        pool = dump("center_dark")
        check("center_dark_items",
              has("官方网站", pool) and has("安装插件", pool), "")
        vd.mark("center_dark")
        time.sleep(0.6)
        raw, w, _ = frame_pixels("center_dark")
        if raw is not None:
            b = p2.bounds_of("官方网站", pool)
            if b:
                cx, cy = (b[0] + b[2]) / 2, b[1] - 38
                gray = count_pixels(
                    raw, w, cx, cy, 14, 26,
                    lambda c: max(c) - min(c) < 18 and 70 < c[0] < 215)
                red = count_pixels(
                    raw, w, cx, cy, 0, 24,
                    lambda c: c[0] > 150 and c[1] < 90)
                print(f"CENTER_WEB gray={gray} red={red} at {cx},{cy}",
                      flush=True)
                check("center_web_no_gray_ring", gray <= 12,
                      f"gray={gray} red={red}")
            b = p2.bounds_of("安装插件", pool)
            if b:
                cx, cy = (b[0] + b[2]) / 2, b[1] - 38
                gray = count_pixels(
                    raw, w, cx, cy, 8, 26,
                    lambda c: max(c) - min(c) < 18 and 70 < c[0] < 215)
                print(f"CENTER_PLUGIN gray={gray} at {cx},{cy}",
                      flush=True)
                check("center_plugin_no_gray_outline", gray <= 12,
                      f"gray={gray}")
        vd.tap(28, 866, 1.2)  # close center menu (compass area)

        # Templates 2-column + create immersive (dark).
        goto_home()
        vd.tap(351, 838, 1.6)  # FAB
        vd.tap_text("创建工程", 1.8)
        pool = dump("create_dark")
        immersive_check("create_dark", "create_dark")
        vd.tap_text("选择", 1.8, fallback=(340, 240))
        pool = dump("templates_dark")
        b1 = p2.bounds_of("空工程模板", pool)
        b2 = p2.bounds_of("MD主题模板", pool)
        print("TEMPLATE_BOUNDS", b1, b2, flush=True)
        check("templates_two_column",
              bool(b1 and b2 and abs(b1[1] - b2[1]) < 6 and b2[0] > b1[2] - 4),
              f"{b1} {b2}")
        vd.mark("templates_dark")
        time.sleep(0.5)
        p2.key(4)
        time.sleep(0.8)
        p2.key(4)
        time.sleep(0.8)

        # Editor open timing + immersive + drawer/yellow/lazy.
        goto_home()
        elapsed, seen = open_project_timed("batch1_first_open")
        check("editor_opened", seen, f"{elapsed:.2f}s")
        immersive_check("editor_dark", "editor_dark")
        vd.tap_text("文件树", 1.8, fallback=(21, 68))
        pool = dump("drawer_dark")
        check("drawer_lib_tree",
              has("绳包", pool) and has("安卓基本库", pool), "")
        vd.mark("drawer_dark")
        time.sleep(0.6)
        raw, w, _ = frame_pixels("drawer_dark")
        b = p2.bounds_of("安卓基本库", pool)
        if raw is not None and b:
            cx, cy = b[0] - 28, (b[1] + b[3]) / 2
            yellow = count_pixels(
                raw, w, cx, cy, 0, 20,
                lambda c: c[0] > 170 and c[1] > 130 and c[2] < 110)
            print(f"LIB_CUBE yellow={yellow} at {cx},{cy}", flush=True)
            check("lib_cube_yellow", yellow >= 8, f"yellow={yellow}")
        # Expand lib 源代码 (lazy load).
        vd.tap_text("源代码", 1.8)
        pool = dump("drawer_lib_src")
        check("drawer_lazy_expand",
              "tree_lazy_load" in probe() or has("组件", pool),
              str([t for t, _ in pool][:25]))
        vd.tap(390, 450, 1.2)  # close drawer

        # Right drawer via dots Git.
        vd.tap_text("更多", 1.6, fallback=(390, 68))
        pool = dump("dots")
        vd.tap_text("Git", 1.8)
        pool = dump("right_drawer")
        check("right_drawer_git",
              has("右侧工具页", pool) and has("Git", pool) and
              has("AI", pool), str([t for t, _ in pool][:20]))
        vd.mark("right_drawer")
        time.sleep(0.5)
        vd.tap_text("AI工具页", 1.6, fallback=(300, 889))
        pool = dump("right_drawer_ai")
        check("right_drawer_ai_tab", has("AI 工具页暂未接入", pool), "")
        p2.key(4)
        time.sleep(1.0)

        # 制作绳包 via dots 管理绳包.
        vd.tap_text("更多", 1.6, fallback=(390, 68))
        vd.tap_text("管理绳包", 2.0)
        pool = dump("tie_libs")
        check("make_lib_entry", has("制作绳包", pool),
              str([t for t, _ in pool][:20]))
        vd.tap_text("制作绳包", 1.8)
        pool = dump("make_form")
        check("make_lib_form",
              has("输入绳包信息", pool) and has("绳包名称", pool) and
              has("绳包版本", pool), str([t for t, _ in pool][:25]))
        vd.mark("make_form")
        time.sleep(0.5)
        # Form submit is the lower 制作绳包.
        cands = []
        for t, bb in pool:
            if t == "制作绳包":
                m = re.match(r"\[(\d+),(\d+)\]\[(\d+),(\d+)\]", bb or "")
                if m:
                    x1, y1, x2, y2 = (int(v) / vd.SCALE
                                      for v in m.groups())
                    cands.append(((x1 + x2) / 2, (y1 + y2) / 2))
        if cands:
            vd.tap(*max(cands, key=lambda c: c[1]), 2.0)
        pool = dump("make_done")
        check("make_lib_done", has("绳包制作完毕", pool),
              str([t for t, _ in pool][:25]))
        out = vd.adb_shell(
            "ls -l /sdcard/AsterIDE/export/Batch1Verify.tlb 2>/dev/null")
        print("TLB_FILE", out, flush=True)
        check("make_lib_file", "Batch1Verify.tlb" in out, out)
        p2.key(4)  # back to editor
        time.sleep(1.0)
        p2.key(4)  # back home
        time.sleep(1.0)

        # Settings: theme sheet / columns deferred.
        goto_home()
        vd.tap(173, 866, 1.6)
        pool = dump("settings_dark")
        check("software_theme_entry", has("软件主题", pool), "")
        vd.tap_text("软件主题", 1.6)
        pool = dump("theme_sheet")
        check("theme_sheet_follow_system",
              has("跟随系统（自有）", pool), str([t for t, _ in pool][:15]))
        vd.tap_text("跟随系统（自有）", 1.6)
        vd.tap_text("软件主题", 1.6)
        vd.tap_text("默认暗色主题", 1.6)
        check("theme_restored_dark", dark_now() is True,
              str(dark_now()))
        vd.tap_text("项目展示列数", 1.6)
        pool = dump("columns_sheet")
        vd.tap_text("3列", 1.6)
        pool = dump("columns_saved")
        check("columns_toast",
              has("设置成功，下次启动生效", pool) or
              "columns_saved cols=3" in probe(),
              str([t for t, _ in pool][:15]))
        p2.key(4)
        time.sleep(1.0)
        pool = dump("home_columns")
        b = p2.bounds_of(NAME, pool)
        print("HOME_CARD_AFTER_3COL", b, flush=True)
        check("columns_deferred_home_unchanged",
              bool(b and (b[2] - b[0]) > 150), str(b))
        vd.tap(173, 866, 1.6)
        vd.tap_text("项目展示列数", 1.6)
        vd.tap_text("2列", 1.6)

        # Editor theme: font sheet / spacing dialog / color dialog.
        vd.tap_text("编辑器", 1.8)
        vd.tap_text("编辑器主题", 1.8)
        pool = dump("editor_theme")
        check("editor_theme_rows",
              has("字体", pool) and has("行距", pool) and
              has("关键字颜色", pool), str([t for t, _ in pool][:20]))
        vd.tap_text("字体", 1.6)
        pool = dump("font_sheet")
        check("font_sheet_preview",
              has("默认字体", pool) and has("我是字体", pool) and
              has("系统字体", pool), str([t for t, _ in pool][:15]))
        vd.mark("font_sheet")
        time.sleep(0.5)
        vd.tap_text("系统字体", 1.4)
        vd.tap_text("字体", 1.6)
        vd.tap_text("默认字体", 1.4)
        check("font_restored_default",
              "editor_font value=0" in probe(), "")
        vd.tap_text("行距", 1.6)
        pool = dump("spacing_dialog")
        check("spacing_dialog",
              has("输入行距", pool) and has("确定", pool),
              str([t for t, _ in pool][:15]))
        vd.mark("spacing_dialog")
        time.sleep(0.5)
        b_in = (p2.bounds_of("输入编辑器文本行间距", pool) or
                p2.bounds_of("1", pool))
        if b_in:
            vd.tap((b_in[0] + b_in[2]) / 2, (b_in[1] + b_in[3]) / 2, 1.0)
        for _ in range(6):
            p2.key(67)
        p2.type_text("1.5")
        vd.tap_text("确定", 1.6)
        pool = dump("spacing_saved")
        check("spacing_saved_1_5", has("1.5", pool),
              str([t for t, _ in pool][:15]))
        vd.tap_text("行距", 1.6)
        pool = dump("spacing_dialog2")
        b_in = (p2.bounds_of("输入编辑器文本行间距", pool) or
                p2.bounds_of("1.5", pool))
        if b_in:
            vd.tap((b_in[0] + b_in[2]) / 2, (b_in[1] + b_in[3]) / 2, 1.0)
        for _ in range(6):
            p2.key(67)
        p2.type_text("1")
        vd.tap_text("确定", 1.6)
        vd.tap_text("关键字颜色", 1.8)
        pool = dump("color_dialog")
        check("color_dialog",
              has("保存", pool) and has("直接退出", pool) and
              has("关键字颜色", pool), str([t for t, _ in pool][:20]))
        vd.mark("color_dialog")
        time.sleep(0.6)
        b_save = p2.bounds_of("保存", pool)
        b_title = p2.bounds_of("关键字颜色", pool)
        print("COLOR_DIALOG_BOUNDS title", b_title, "save", b_save,
              flush=True)
        hexes = [t for t, _ in pool if t.startswith("#")]
        b_hex = p2.bounds_of(hexes[0], pool) if hexes else None
        if b_hex:
            vd.tap((b_hex[0] + b_hex[2]) / 2,
                   (b_hex[1] + b_hex[3]) / 2, 1.0)
        for _ in range(12):
            p2.key(67)
        p2.type_text("FF0000")
        time.sleep(0.8)
        vd.mark("color_dialog_red")
        time.sleep(0.5)
        vd.tap_text("保存", 1.8)
        pool = dump("color_saved")
        check("color_saved", has("已保存关键字颜色", pool),
              str([t for t, _ in pool][:20]))
        vd.tap_text("关键字颜色", 1.8)
        vd.tap_text("恢复默认", 1.6)
        check("color_reset_default",
              "editor_color_reset slot=keyword" in probe(), "")
        # Repair any stray override from earlier probe runs.
        vd.tap_text("错误颜色", 1.8)
        vd.tap_text("恢复默认", 1.6)

        # ---- light round ----
        p2.key(4); time.sleep(0.8)
        p2.key(4); time.sleep(0.8)
        set_dark(False)
        goto_home()
        vd.tap(28, 866, 1.8)
        pool = dump("center_light")
        vd.mark("center_light")
        time.sleep(0.5)
        vd.tap(28, 866, 1.2)
        goto_home()
        vd.tap(351, 838, 1.6)
        vd.tap_text("创建工程", 1.8)
        immersive_check("create_light", "create_light")
        vd.tap_text("选择", 1.8, fallback=(340, 240))
        pool = dump("templates_light")
        b1 = p2.bounds_of("空工程模板", pool)
        b2 = p2.bounds_of("MD主题模板", pool)
        check("templates_two_column_light",
              bool(b1 and b2 and abs(b1[1] - b2[1]) < 6),
              f"{b1} {b2}")
        vd.mark("templates_light")
        time.sleep(0.5)
        p2.key(4); time.sleep(0.8)
        p2.key(4); time.sleep(0.8)
        goto_home()
        elapsed, seen = open_project_timed("batch1_light_open")
        immersive_check("editor_light", "editor_light")
        vd.tap(21, 68, 1.8)
        pool = dump("drawer_light")
        vd.mark("drawer_light")
        time.sleep(0.6)
        raw, w, _ = frame_pixels("drawer_light")
        b = p2.bounds_of("安卓基本库", pool)
        if raw is not None and b:
            cx, cy = b[0] - 28, (b[1] + b[3]) / 2
            yellow = count_pixels(
                raw, w, cx, cy, 0, 20,
                lambda c: c[0] > 170 and c[1] > 130 and c[2] < 110)
            print(f"LIB_CUBE_LIGHT yellow={yellow}", flush=True)
            check("lib_cube_yellow_light", yellow >= 8,
                  f"yellow={yellow}")
        vd.tap(390, 450, 1.2)
        p2.key(4)
        time.sleep(1.0)
    finally:
        try:
            # Original observed 2026-12-18 before batch1 run:
            # light （默认亮色主题）; an earlier probe run left dark.
            goto_home()
            set_dark(False)
        except Exception as e:
            print("restore theme failed", e, flush=True)
        vd.adb_shell(f"rm -rf {BASE} "
                     "/sdcard/AsterIDE/export/Batch1Verify.tlb")
        print("cleanup done", flush=True)
    print("RESULTS", p2.RESULTS, flush=True)
    print("probe open_stage lines:")
    for line in probe().splitlines():
        if "open_stage" in line or "tree_lazy" in line:
            print(line, flush=True)


vd.SCENARIOS["batch1"] = scenario
vd.SCENARIOS["batch1timing"] = timing_scenario
vd.FRAME_MARKS["batch1"] = [
    "center_dark", "create_dark", "templates_dark", "editor_dark",
    "drawer_dark", "right_drawer", "make_form", "font_sheet",
    "spacing_dialog", "color_dialog", "color_dialog_red",
    "center_light", "create_light", "templates_light",
    "editor_light", "drawer_light"]
vd.FRAME_MARKS["batch1timing"] = []
if __name__ == "__main__":
    import sys
    mode = sys.argv[1] if len(sys.argv) > 1 else "batch1"
    sys.argv = [sys.argv[0], mode]
    vd.sh("adb", "push", os.path.expanduser(
        "~/phone-verify-inbox/scrcpy-server.jar"),
        "/data/local/tmp/scrcpy-server.jar")
    vd.main()
    vd.sh("adb", "shell", "rm -f /data/local/tmp/scrcpy-server.jar")
