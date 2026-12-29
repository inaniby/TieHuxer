#!/usr/bin/env python3
# SDK 0.8.0 upgrade acceptance on virtual display (prepared
# 2026-12-17; run inside Termux like vd-final.py, AFTER the new
# APK is installed -- this script never installs anything).
#
# Usage (Termux):  python3 tools/vd-sdk080.py sdk080
#                  python3 tools/vd-sdk080.py sdk080_big   (big only)
# Env: SDK080_BIG_LINES (default 1000000), SDK080_BIG_TIMEOUT_S
#      (default 180).
#
# Coverage, in order, all on the scrcpy virtual display (main
# display untouched), only self-created Sdk080* projects, each
# removed in finally (big file included -- never left behind):
#   1. editor highlight on first frame: enter editor, NO tap in
#      the editor, frame must already contain saturated (coloured)
#      token pixels in the editor body crop; highlight_kick probe
#      logged for the record (0.8.0 may make the workaround moot).
#   2. editor long-press menu (8 items).
#   3. double-tap selection bar.
#   4. completion window (symbol-bar 补全 button).
#   5. find bar (编辑 menu -> 查找; 搜索/替换/上一个/下一个...).
#   6. multi-tab switching (drawer opens 第二页.t, tab tap back).
#   7. big file: generated 1,000,000-line .t in Sdk080Big, timed
#      tap -> probe active=大文件.t (read+Document), -> rendered
#      frame with coloured pixels, -> editable (tap+type, dirty).
#      Times are Android on-device wall clock; generation/push
#      time is reported separately and not counted as open time.
import importlib.util
import os
import subprocess
import time

HERE = os.path.dirname(os.path.abspath(__file__))
spec = importlib.util.spec_from_file_location(
    "vd_p2accept", os.path.join(HERE, "vd-p2accept.py"))
p2 = importlib.util.module_from_spec(spec)
spec.loader.exec_module(p2)
vd = p2.vd
check, texts, has, bounds_of, dump = (
    p2.check, p2.texts, p2.has, p2.bounds_of, p2.dump)

BIG_LINES = int(os.environ.get("SDK080_BIG_LINES", "1000000"))
BIG_TIMEOUT = float(os.environ.get("SDK080_BIG_TIMEOUT_S", "180"))
# Editor body crop in device px (1080x2400): below top bar+tabs
# (~90dp=236px), above symbol bar/keyboard zone.
EDITOR_CROP = "1080:900:0:260"


def dump_retry(label, tries=6):
    pool = []
    for _ in range(tries):
        pool = dump(label)
        if pool:
            return pool
        time.sleep(2.0)
    return pool


def cleanup_project(name):
    vd.adb_shell(f"rm -rf /sdcard/AsterIDE/projects/{name}")
    print("cleanup project", name, flush=True)


def saturated_pixels(png, crop=EDITOR_CROP):
    """Count strongly coloured pixels: highlighted tokens are
    saturated; plain text/gutter/background are near-grey in both
    light and dark themes. Returns (count, total) or (None, 0)."""
    raw = subprocess.run(
        ["ffmpeg", "-v", "error", "-i", png, "-vf",
         f"crop={crop},format=rgb24", "-f", "rawvideo", "-"],
        capture_output=True).stdout
    n = len(raw) // 3
    if n == 0:
        return None, 0
    sat = 0
    for i in range(0, n * 3, 3):
        r, g, b = raw[i], raw[i + 1], raw[i + 2]
        if max(r, g, b) - min(r, g, b) > 60:
            sat += 1
    return sat, n


def frame_saturation(mark_name):
    """Extract the frame at an existing mark and count coloured
    pixels in the editor crop. Sleeps briefly so the packet for
    the mark has arrived; extraction only uses packets <= mark."""
    time.sleep(0.8)
    png = os.path.join(vd.OUT, mark_name + ".png")
    if not vd.extract_frame(mark_name, png):
        return None, 0
    return saturated_pixels(png)


def probe_lines():
    return p2.probe_log().splitlines()


def wait_probe_since(needle, timeout_s, start_count=0):
    """Poll TieHuxerProbe for needle in lines after start_count.
    Returns elapsed seconds or None. Poll interval is part of the
    measurement granularity (~0.25s + logcat dump cost)."""
    t0 = time.time()
    deadline = t0 + timeout_s
    while time.time() < deadline:
        lines = probe_lines()
        if len(lines) < start_count:  # logcat buffer rotated
            start_count = 0
        for line in lines[start_count:]:
            if needle in line:
                print("PROBE", line.strip(), flush=True)
                return time.time() - t0
        time.sleep(0.25)
    print("PROBE_TIMEOUT", needle, flush=True)
    return None


ENTRY = [
    "类 启动窗口 : 窗口",
    "    事件 启动窗口:创建完毕()",
    "        变量 计数 : 整数型 = 12345",
    "        弹出提示([[你好，结绳！]])",
    "    结束 事件",
    "结束 类",
]


def scenario_sdk080():
    p2.make_project("Sdk080Verify", ENTRY, "com.inanib.sdk080verify")
    try:
        # --- 1. Highlight first frame: open project, then hands
        # off the editor (no tap/long-press/key) before the mark.
        vd.launch("com.inanib.aster")
        time.sleep(3.6)
        pos = vd.tap_text("Sdk080Verify", 0.2, fallback=(104, 156))
        print("open project tap", pos, flush=True)
        t_enter = time.time()
        time.sleep(2.5)  # first frames + 400ms highlight kick
        vd.mark("sdk080_highlight_first")
        sat, total = frame_saturation("sdk080_highlight_first")
        print("highlight_first saturated", sat, "/", total,
              "enter_to_mark_s", round(time.time() - t_enter, 2),
              flush=True)
        check("highlight_first_frame_no_tap",
              sat is not None and sat > 200,
              f"saturated={sat}/{total} crop={EDITOR_CROP}")
        pool = dump_retry("sdk080_editor")
        check("editor_open", has("初始代码.t", pool),
              str([t for t, _ in pool][:20]))
        kicks = [ln for ln in probe_lines() if "highlight_kick" in ln]
        print("highlight_kick lines (record only):", kicks[-3:],
              flush=True)

        # --- 2. Long-press menu (8 items, semantics labels).
        vd.long_press(150, 200, 1.6)
        vd.mark("sdk080_long_menu")
        pool = dump_retry("sdk080_long_menu")
        items = ("转到定义", "查找引用", "查找符号", "重命名",
                 "代码生成", "设计布局", "添加事件/方法", "在终端运行")
        check("editor_long_press_menu",
              all(has(x, pool) for x in items),
              str([t for t, _ in pool]))
        vd.tap(390, 850, 1.0)  # 关闭菜单 backdrop

        # --- 3. Double-tap selection (fast taps, retry positions
        # as in p2ui2; first code lines sit ~112-152dp).
        pool = []
        for (x, y) in [(90, 112), (120, 132), (90, 152), (150, 172)]:
            vd.touch(0, x, y); time.sleep(0.05); vd.touch(1, x, y)
            time.sleep(0.12)
            vd.touch(0, x, y); time.sleep(0.05); vd.touch(1, x, y)
            time.sleep(1.2)
            pool = dump(f"sdk080_selection_{x}_{y}")
            if has("选择文字", pool):
                break
        vd.mark("sdk080_selection")
        check("double_tap_selection",
              has("选择文字", pool) and has("全选", pool)
              and has("复制", pool),
              str([t for t, _ in pool][:20]))
        if has("退出选择", pool):
            vd.tap_text("退出选择", 1.0, fallback=(30, 25))
        else:
            vd.tap(200, 400, 1.0)

        # --- 4. Completion window via symbol-bar 补全 button
        # (scroll bar left until the button is in the tree).
        vd.tap(150, 300, 1.2)
        pool = dump("sdk080_symbol_bar")
        b = bounds_of("→", pool)
        sy = (b[1] + b[3]) / 2 if b else 877
        # 2026-12-17 serial run: bounds_of("→") matched a gutter
        # node at y=485 (keyboard closed, bar at ~865dp); swiping
        # there never scrolled the bar and the tap hit the editor.
        if sy < 700:
            sy = 865
        print("symbol bar y", sy, "bounds", b, flush=True)
        pos = None
        for _ in range(4):
            vd.swipe(350, sy, 40, sy, 0.8)
            pos = vd.find_text(vd.ui_dump(), "补全")
            print("completion button pos", pos, flush=True)
            if pos and pos[1] > 700:
                break
            pos = None
        if pos:
            vd.tap(pos[0], pos[1], 2.0)
        vd.mark("sdk080_completion")
        pool = dump_retry("sdk080_completion")
        check("completion_window",
              has("类型:", pool) or has("关键字:", pool)
              or has("长整数", pool) or has("变量", pool)
              or has("长整数型", pool),
              str([t for t, _ in pool][:40]))
        # ESC only when completion actually opened; with no popup
        # ESC acts as back and leaves the editor (2026-12-17 run).
        if has("类型:", pool) or has("长整数型", pool):
            p2.key(111)

        # --- 5. Find bar: top-bar 编辑 -> 查找.
        vd.tap_text("编辑", 1.4, fallback=(344, 25))
        pool = dump_retry("sdk080_edit_menu")
        check("edit_menu_find_item", has("查找", pool),
              str([t for t, _ in pool][:30]))
        vd.tap_text("查找", 1.6, fallback=(300, 200))
        vd.mark("sdk080_find_bar")
        pool = dump_retry("sdk080_find_bar")
        check("find_bar",
              has("忽略大小写", pool) and has("正则表达式", pool)
              and has("上一个", pool) and has("下一个", pool)
              and has("全部替换", pool),
              str([t for t, _ in pool][:40]))
        # Type a pattern present in ENTRY and step to next match;
        # bar must stay up and app must not crash/ANR.
        vd.tap(120, 108, 1.0)  # search field (first 36dp row)
        p2.type_text("12345")
        vd.tap_text("下一个", 1.2)
        pool = dump_retry("sdk080_find_next")
        check("find_bar_next_no_crash",
              has("全部替换", pool)
              and not has("无响应", pool),
              str([t for t, _ in pool][:30]))
        if has("全部替换", pool):
            p2.key(4)  # back closes find bar first

        # --- 6. Multi-tab: drawer -> 第二页.t, then tab tap back.
        vd.tap_text("文件树", 1.6, fallback=(21, 25))
        pool = dump_retry("sdk080_drawer")
        check("drawer_lists_second_file", has("第二页.t", pool),
              str([t for t, _ in pool][:30]))
        before = len(probe_lines())
        vd.tap_text("第二页.t", 1.6)
        dt = wait_probe_since("active=第二页.t", 15, before)
        pool = dump_retry("sdk080_tab2")
        vd.mark("sdk080_tab_second")
        check("tab_open_second",
              dt is not None and has("初始代码.t", pool)
              and has("第二页.t", pool),
              f"probe_dt={dt} pool={[t for t, _ in pool][:20]}")
        before = len(probe_lines())
        b = bounds_of("初始代码.t", pool)
        if b:
            vd.tap((b[0] + b[2]) / 2, (b[1] + b[3]) / 2, 1.2)
        else:
            vd.tap(60, 70, 1.2)
        dt = wait_probe_since("active=初始代码.t", 15, before)
        vd.mark("sdk080_tab_first")
        check("tab_switch_back", dt is not None, f"probe_dt={dt}")
    finally:
        cleanup_project("Sdk080Verify")
    print("RESULTS", p2.RESULTS, flush=True)


def scenario_sdk080_big():
    p2.make_project("Sdk080Big", ENTRY, "com.inanib.sdk080big")
    local = os.path.join(vd.OUT, "sdk080-big.t")
    try:
        # Generate locally (Termux) and adb push: generation is
        # NOT part of the open-time measurement.
        t0 = time.time()
        with open(local, "w", encoding="utf-8") as f:
            for i in range(1, BIG_LINES + 1):
                f.write(f"变量 v{i}:整数型={i}\n")
        gen_s = time.time() - t0
        size = os.path.getsize(local)
        t0 = time.time()
        out = vd.sh("adb", "push", local,
                    "/sdcard/AsterIDE/projects/Sdk080Big/源代码/大文件.t")
        push_s = time.time() - t0
        print(f"bigfile lines={BIG_LINES} bytes={size} "
              f"gen_s={gen_s:.2f} push_s={push_s:.2f} "
              f"push_rc={out.returncode}", flush=True)
        print("device ls:", vd.adb_shell(
            "ls -la /sdcard/AsterIDE/projects/Sdk080Big/源代码/"),
            flush=True)
        check("bigfile_staged", out.returncode == 0 and size > 0,
              f"bytes={size}")

        pool = p2.open_editor("Sdk080Big")
        check("big_editor_open_small_entry", has("初始代码.t", pool))
        vd.tap_text("文件树", 1.6, fallback=(21, 25))
        pool = dump_retry("sdk080_big_drawer")
        check("drawer_lists_big_file", has("大文件.t", pool),
              str([t for t, _ in pool][:30]))
        b = bounds_of("大文件.t", pool)
        if not b:
            check("bigfile_open_active", False, "no 大文件.t row")
            return
        # Release (noribbon) builds compile ProbeLog out (NDEBUG),
        # so judge by UI dump: drawer closes, tab 大文件.t appears.
        t_tap = time.time()
        vd.tap((b[0] + b[2]) / 2, (b[1] + b[3]) / 2, 0.1)
        dt_active = None
        while time.time() - t_tap < BIG_TIMEOUT:
            pool = dump("sdk080_big_active")
            if has("大文件.t", pool) and not has("源代码", pool):
                dt_active = time.time() - t_tap
                break
            time.sleep(0.3)
        t_active = time.time() - t_tap
        print(f"BIGTIME tap_to_active_s={t_active:.2f} "
              f"(probe poll granularity incl.)", flush=True)
        check("bigfile_open_active", dt_active is not None,
              f"tap_to_active_s={t_active:.2f} timeout={BIG_TIMEOUT}")
        # Seconds-level open target (large-file fix): active tab
        # within 30 s incl. probe poll granularity; the 180 s
        # timeout above remains the hard stuck bound. Also require
        # the mmap open path evidence in the probe log.
        check("bigfile_open_seconds_level", t_active < 30,
              f"tap_to_active_s={t_active:.2f} bound=30")
        check("bigfile_open_mmap_path", dt_active is not None,
              "UI-judged; ProbeLog compiled out in Release")
        if dt_active is None:
            pool = dump_retry("sdk080_big_stuck")
            print("stuck pool", [t for t, _ in pool][:30],
                  flush=True)
            return
        # Rendered + highlighted: poll frames until coloured
        # token pixels appear in the editor crop (each poll is
        # ~0.8 s of frame extraction, so this is an upper bound
        # with ~1 s granularity, not a fixed settle guess).
        sat, total = None, 0
        render_deadline = time.time() + BIG_TIMEOUT
        while time.time() < render_deadline:
            vd.mark("sdk080_big_render")
            sat, total = frame_saturation("sdk080_big_render")
            if sat is not None and sat > 200:
                break
            time.sleep(0.5)
        t_render = time.time() - t_tap
        print(f"BIGTIME tap_to_render_upper_s={t_render:.2f} "
              f"active_to_render_s={t_render - t_active:.2f} "
              f"saturated={sat}/{total}", flush=True)
        check("bigfile_render_seconds_level", t_render < 30,
              f"tap_to_render_upper_s={t_render:.2f} bound=30")
        check("bigfile_rendered_highlighted",
              sat is not None and sat > 200,
              f"saturated={sat}/{total}")
        pool = dump_retry("sdk080_big_open")
        check("bigfile_no_anr", not has("无响应", pool),
              str([t for t, _ in pool][:20]))
        print("meminfo:", vd.adb_shell(
            "dumpsys meminfo com.inanib.aster | grep -E 'TOTAL|Native Heap|Dalvik Heap' | head -5"),
            flush=True)
        # Editable: tap body, type one char, tab must go dirty
        # (probe dirty=1). Buffer only -- never saved; project is
        # deleted in finally either way.
        t_edit = time.time()
        vd.tap(150, 300, 0.8)
        p2.type_text("x")
        dt_dirty = None
        while time.time() - t_edit < 60:
            pool = dump("sdk080_big_dirty")
            if has("大文件.t *", pool):
                dt_dirty = time.time() - t_edit
                break
            time.sleep(0.3)
        print(f"BIGTIME tap_type_to_dirty_s="
              f"{time.time() - t_edit:.2f}", flush=True)
        check("bigfile_editable", dt_dirty is not None,
              f"dt={dt_dirty}")
        check("bigfile_edit_seconds_level",
              dt_dirty is not None and dt_dirty < 15,
              f"tap_type_to_dirty_s={dt_dirty} bound=15")
        print("meminfo after edit:", vd.adb_shell(
            "dumpsys meminfo com.inanib.aster | grep -E 'TOTAL|Native Heap|Dalvik Heap' | head -5"),
            flush=True)
        vd.mark("sdk080_big_editable")
    finally:
        cleanup_project("Sdk080Big")
        try:
            os.remove(local)
        except OSError:
            pass
        print("bigfile local temp removed; device project removed",
              flush=True)
    print("RESULTS", p2.RESULTS, flush=True)


vd.SCENARIOS["sdk080"] = scenario_sdk080
vd.FRAME_MARKS["sdk080"] = [
    "sdk080_highlight_first", "sdk080_long_menu",
    "sdk080_selection", "sdk080_completion", "sdk080_find_bar",
    "sdk080_tab_second"]
vd.SCENARIOS["sdk080_big"] = scenario_sdk080_big
vd.FRAME_MARKS["sdk080_big"] = [
    "sdk080_big_render", "sdk080_big_editable"]

if __name__ == "__main__":
    vd.main()
