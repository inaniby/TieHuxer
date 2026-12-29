#!/usr/bin/env python3
# Acceptance 2026-12-23: designer four fixes (payload aster=
# arg-order + empty-{} table fix).  Virtual display only; judge
# lock held by caller.  Flow: UI-create android project ->
# designer add root 线性布局 + 文本框 x2 -> save (original form
# @组件配置(根布局 = 真, {})) -> property defaults shown, panel
# open writes nothing -> no-selection ops disabled -> 8 handles
# + SE-handle resize writes concrete 宽度/高度 -> drag reorder
# along the linear layout's main axis (root has no 纵向布局, so
# horizontal -- Android/designer default; vd-drag1223b dragged
# vertically and correctly got a no-op) -> save -> 调试打包运行
# build ok + APK on
# disk -> dark frame.  Self-created DragJudge1223 removed at
# end; theme restored; built app uninstalled.
import importlib.util
import os
import re
import subprocess
import time

HERE = os.path.dirname(os.path.abspath(__file__))


def load(name, fn):
    spec = importlib.util.spec_from_file_location(
        name, os.path.join(HERE, fn))
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


d = load("vd_designer1221", "vd-designer1221.py")
h = load("vd_hostnative1222", "vd-hostnative1222.py")
b, vd = d.b, d.vd
# h loaded its own vd-verify copy whose control socket is never
# connected (run1 died in open_create); rebind to d's instance.
h.b, h.vd = b, vd

NAME = "DragJudge1223"
d.NAME = NAME
d.BASE = f"/sdcard/AsterIDE/Projects/{NAME}"
d.ENTRY = f"{d.BASE}/源代码/初始代码.t"
h.ANAME = NAME
item, texts = d.item, d.texts
sh = d.sh


def tap_exact(label, pool, wait=1.6):
    p = b.pos(label, pool, exact=True)
    print("tap", label, p, flush=True)
    if p:
        vd.tap(p[0], p[1], wait)
    return p


def drag(x0, y0, x1, y1, steps=24):
    vd.touch(0, x0, y0)
    time.sleep(0.35)
    for i in range(1, steps + 1):
        vd.touch(2, x0 + (x1 - x0) * i / steps,
                 y0 + (y1 - y0) * i / steps)
        time.sleep(0.05)
    time.sleep(0.3)
    vd.touch(1, x1, y1)
    time.sleep(1.8)


def frame_pixels(frame):
    if not frame or not os.path.exists(frame):
        return None
    raw = subprocess.run(
        ["ffmpeg", "-v", "error", "-i", frame, "-vf",
         "format=rgb24", "-f", "rawvideo", "-"],
        capture_output=True).stdout
    if len(raw) < 540 * 1200 * 3:
        return None
    return raw


def px_dp(raw, x_dp, y_dp):
    x = int(x_dp * 540 / 411.4)
    y = int(y_dp * 1200 / 914.3)
    i = (y * 540 + x) * 3
    return raw[i], raw[i + 1], raw[i + 2]


def is_red(rgb):
    r, g, bl = rgb
    return abs(r - 230) < 34 and abs(g - 70) < 34 and abs(bl - 70) < 34


def selection_bbox(frame):
    """Designer-red selection frame bbox in dp, from the frame.
    Floating 编辑/属性 buttons are the same red at the canvas
    sides mid-height; exclude side bands there."""
    raw = frame_pixels(frame)
    if raw is None:
        return None, None
    pts = []
    for y in range(1200):
        y_dp = y * 914.3 / 1200
        if y_dp < 110 or y_dp > 820:
            continue
        for x in range(540):
            x_dp = x * 411.4 / 540
            if 430 < y_dp < 560 and (x_dp < 50 or x_dp > 361):
                continue
            i = (y * 540 + x) * 3
            if is_red((raw[i], raw[i + 1], raw[i + 2])):
                pts.append((x_dp, y_dp))
    if len(pts) < 30:
        return None, raw
    xs = [p[0] for p in pts]
    ys = [p[1] for p in pts]
    # Robust extremes: frame lines are long; stray red (title
    # text etc.) is sparse.  Use 0.2%/99.8% percentiles.
    xs.sort()
    ys.sort()
    n = len(pts)
    box = (xs[int(n * 0.002)], ys[int(n * 0.002)],
           xs[int(n * 0.998)], ys[int(n * 0.998)])
    return box, raw


def is_red_loose(rgb):
    """Red-dominant, for video-frame pixels: h264 chroma
    blur turns the 1.5dp designer-red border pink, so the
    near-exact is_red used for the bbox undercounts rings
    (vd-drag1223b edge handles scored only 13/289)."""
    r, g, bl = rgb
    return r > 140 and r - g > 50 and r - bl > 50


def ring_score(raw, cx, cy):
    """Red samples on the handle's square ring (half-size
    ~5.5dp, border ~1.5dp): sample the band 4<max(|dx|,|dy|)
    <=6 at 0.5dp steps (336 samples).  Synthetic-frame check:
    all 8 handles present score 269-336, one erased corner
    scores 116 from frame/neighbour bleed alone."""
    cnt = 0
    total = 0
    step = 0.5
    n = int(6.0 / step)
    for iy in range(-n, n + 1):
        for ix in range(-n, n + 1):
            dx, dy = ix * step, iy * step
            if max(abs(dx), abs(dy)) <= 4.0:
                continue
            total += 1
            if is_red_loose(px_dp(raw, cx + dx, cy + dy)):
                cnt += 1
    return cnt, total


def handle_ring_count(raw, box):
    """8 handle centres from the red bbox.  The bbox extremes
    are the handles' outer edges, NOT their centres (vd-
    drag1223b sampled the bbox corners and got corner hits
    7/0/7/2 vs edge 13: centres sit one handle half-size
    ~5.5dp inside).  Inset the box by 5.5dp, then search
    +-4dp around each expected centre for the best ring
    score, reporting the offset as pixel evidence."""
    x0, y0, x1, y1 = box
    half = 5.5
    rx0, ry0 = x0 + half, y0 + half
    rx1, ry1 = x1 - half, y1 - half
    centres = [(rx0, ry0), ((rx0 + rx1) / 2, ry0), (rx1, ry0),
               (rx0, (ry0 + ry1) / 2), (rx1, (ry0 + ry1) / 2),
               (rx0, ry1), ((rx0 + rx1) / 2, ry1), (rx1, ry1)]
    hits = []
    offsets = []
    for cx, cy in centres:
        best = (-1, 0, 0)
        for oy in range(-4, 5):
            for ox in range(-4, 5):
                cnt, _ = ring_score(raw, cx + ox, cy + oy)
                if cnt > best[0]:
                    best = (cnt, ox, oy)
        hits.append(best[0])
        offsets.append((best[1], best[2]))
    return centres, hits, offsets


def red_ascii(raw, box):
    """Coarse red-pixel map around the selection (1 char per
    2dp) so a handle FAIL carries its own pixel evidence."""
    x0, y0, x1, y1 = box
    lines = []
    y = y0 - 8
    while y <= y1 + 8:
        row = ""
        x = x0 - 8
        while x <= x1 + 8:
            row += "#" if is_red_loose(px_dp(raw, x, y)) else "."
            x += 2
        lines.append(row)
        y += 2
    return "\n".join(lines)


def entry_text():
    return d.read_entry().decode("utf-8", "replace")


def node_props(src, node_id):
    m = re.search(r"@组件配置\(([^)]*)\)\s*\n\s*变量 " +
                  re.escape(node_id) + r"\s*:", src)
    return m.group(1) if m else ""


def scenario():
    b.try_screencap()
    if not b._screencap_ok:
        b.start_feeder()
        time.sleep(2.0)
    print("main_before", sh("dumpsys activity activities | "
                            "grep topResumedActivity"), flush=True)
    orig_theme = None
    pkg = None
    try:
        sh("am force-stop com.inanib.aster")
        sh(f"rm -rf {d.BASE}; true")
        b.launch_home()
        pool = b.bottom_nav("设置")
        for t in texts(pool):
            if t in ("默认暗色主题", "默认亮色主题", "跟随系统"):
                orig_theme = t
        print("orig theme", orig_theme, flush=True)
        b.set_theme("默认亮色主题")
        sh("logcat -c")

        # ---- ① UI create android project
        pool = h.open_create()
        print("create form", texts(pool)[:25], flush=True)
        if not b.has("结绳安卓工程", pool):
            pool = h.select_type(pool, "结绳安卓工程")
        h.edit_labeled(pool, "工程名称", NAME)
        pool = h.submit_create()
        print("after create", texts(pool)[:20], flush=True)
        src0 = entry_text()
        item("create_android_ui",
             "类 启动窗口" in src0 and "@组件配置" not in src0,
             src0[:160].replace("\n", " | "))

        # ---- enter designer, add root + two text boxes
        menu = d.editor_long_menu()
        tap_exact("设计布局", menu, 2.2)
        pool = d.poll_dump("designer", "设计布局 · 初始代码.t",
                           tries=8)
        if b.has("知道了", pool):
            tap_exact("知道了", pool, 1.6)
            pool = d.poll_dump("designer2", "设备尺寸", tries=6)
        item("designer_open", d.designer_top(pool),
             texts(pool)[:14])
        pool = d.open_left()
        pool = d.scroll_find("添加线性布局", x=170, swipes=6)
        tap_exact("添加线性布局", pool, 1.8)
        pool = d.close_drawer()
        item("add_root", b.has("已添加 线性布局1", pool)
             or d.probe_has("designer_add 线性布局 id=线性布局1"),
             texts(pool)[:16])
        for want in ("文本框1", "文本框2"):
            pool = d.open_left()
            pool = d.scroll_find("添加文本框", x=170, swipes=6)
            tap_exact("添加文本框", pool, 1.8)
            pool = d.close_drawer()
            print("added", want, texts(pool)[:12], flush=True)
        # probe logcat rotates; 3 个组件 + saved source (next
        # item) are the durable evidence both adds landed.
        item("add_texts", b.has("3 个组件", pool),
             texts(pool)[:14])
        frame = b.snap("drag_canvas_light")
        pool = d.tap_save(pool)
        src = entry_text()
        print("src after save:\n", src, flush=True)
        item("save_original_form",
             "@组件配置(根布局 = 真, {})" in src
             and "@组件配置(父布局 = 线性布局1, {})" in src
             and "变量 线性布局1: 线性布局" in src
             and "变量 文本框1: 文本框" in src
             and "变量 文本框2: 文本框" in src,
             src.replace("\n", " | ")[:400])

        # ---- canvas tap selects child, not parent layout
        # (2026-12-23 video: tap fell through to 线性布局1 and
        # the tiny empty 文本框 could not be dragged).
        vd.tap(66, 190, 1.6)  # inside 文本框1 box ~(42,172)-(90,209)
        pool = d.raw_dump("canvas_tap_text1")
        item("canvas_tap_child",
             b.has("选中：文本框1（文本框）", pool),
             texts(pool)[-8:])

        # ---- ④ property defaults, panel open writes nothing
        pool = d.open_left()
        pool = d.scroll_find("文本框1", x=170, swipes=9)
        tap_exact("文本框1", pool, 1.4)
        pool = d.close_drawer()
        item("select_text1_tree",
             b.has("选中：文本框1（文本框）", pool), texts(pool)[-8:])
        before = d.read_entry()
        pool = d.open_right()
        frame = b.snap("drag_props_light")
        defaults = [t for t in texts(pool) if "默认" in t]
        item("prop_defaults_shown",
             b.has("属性配置", pool) and len(defaults) >= 2,
             f"defaults={defaults[:8]} {texts(pool)[:30]}")
        pool = d.close_drawer(pool)
        pool = d.raw_dump("after_props_close")
        item("prop_open_no_writeback",
             d.read_entry() == before and not b.has("●", pool),
             texts(pool)[:10])

        # ---- ② 8 handles + SE resize
        frame = b.snap("drag_handles_light", wait=1.5)
        box, raw = selection_bbox(frame)
        print("selection bbox", box, flush=True)
        centres, hits, offsets = ([], [], [])
        if box and raw:
            centres, hits, offsets = handle_ring_count(raw, box)
            print("handle ring hits", hits, "offsets", offsets,
                  flush=True)
            print("red map:\n" + red_ascii(raw, box), flush=True)
        # Gate relative to the median handle: video blur scales
        # all scores together, while a missing/covered handle
        # drops to frame/neighbour bleed (~0.4x median in the
        # synthetic check).  Absolute floor guards an empty
        # frame scoring uniformly low.
        med = sorted(hits)[len(hits) // 2] if hits else 0
        item("handles_8_visible",
             box is not None and len(hits) == 8
             and med >= 40
             and all(v >= 0.35 * med for v in hits),
             f"box={box} hits={hits} median={med} "
             f"offsets={offsets}")
        if box:
            x0, y0, x1, y1 = box
            # SE handle centre sits 5.5dp inside the bbox corner;
            # drag right/down from there.
            drag(x1 - 5.5, y1 - 5.5, x1 - 5.5 + 70, y1 - 5.5 + 45)
        pool = d.raw_dump("after_resize")
        item("resize_probe_msg",
             d.probe_has("designer_resize id=文本框1"),
             texts(pool)[:16])
        pool = d.tap_save(pool)
        src = entry_text()
        props = node_props(src, "文本框1")
        print("text1 props after resize", props, flush=True)
        wm = re.search(r"宽度 = (-?\d+)", props)
        hm = re.search(r"高度 = (-?\d+)", props)
        item("resize_writes_concrete",
             wm and hm and int(wm.group(1)) > 0
             and int(hm.group(1)) > 0,
             f"props={props}")

        # ---- ③ drag move: 文本框1 past 文本框2 (linear reorder).
        # Root 线性布局 carries no 纵向布局 prop, so the main
        # axis is horizontal (Android LinearLayout default,
        # designer preview + 纵向布局 default 假 agree): reorder
        # by dragging right past 文本框2's centre.  vd-drag1223b
        # dragged down 130dp, which is a correct no-op drop
        # (same index, empty plan, no designer_move probe).
        frame = b.snap("drag_before_move_light", wait=1.2)
        box, raw = selection_bbox(frame)
        print("bbox before move", box, flush=True)
        if box:
            cx, cy = (box[0] + box[2]) / 2, (box[1] + box[3]) / 2
            drag(cx, cy, cx + 160, cy)
        pool = d.raw_dump("after_move")
        item("move_probe_msg",
             d.probe_has("designer_move id=文本框1"),
             texts(pool)[:16])
        pool = d.tap_save(pool)
        src = entry_text()
        print("src after move:\n", src, flush=True)
        item("move_reorder_source",
             0 < src.find("变量 文本框2") < src.find("变量 文本框1"),
             src.replace("\n", " | ")[:400])

        # ---- ⑤ no selection: ops disabled, no highlight residue
        vd.tap(205, 850, 1.4)  # surround below shell: deselect
        pool = d.raw_dump("deselected")
        if not b.has("未选中组件", pool):
            vd.tap(30, 850, 1.4)
            pool = d.raw_dump("deselected2")
        item("deselect", b.has("未选中组件", pool), texts(pool)[-8:])
        pool = d.open_left()
        pool = d.scroll_find("基础操作", x=170, swipes=9)
        # scroll back to top for the ops row
        for _ in range(4):
            if b.pos("前移", pool, exact=True):
                break
            vd.swipe(170, 300, 170, 750, 1.0)
            pool = d.raw_dump("ops_top")
        ops = [t for t in ("前移", "后移", "复制", "删除")
               if b.has(t, pool)]
        frame = b.snap("drag_ops_disabled_light")
        before_src = d.read_entry()
        for label in ("前移", "后移", "复制", "删除"):
            p = b.pos(label, pool, exact=True)
            if p:
                vd.tap(p[0], p[1], 1.0)
            pool = d.raw_dump("ops_tap_" + label)
        pool = d.close_drawer(pool)
        item("ops_disabled_no_selection",
             len(ops) == 4 and b.has("3 个组件", pool)
             and b.has("未选中组件", pool)
             and d.read_entry() == before_src
             and not b.has("●", pool),
             f"ops={ops} {texts(pool)[:14]}")

        # ---- ⑥ dark frame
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
        frame = b.snap("drag_canvas_dark", wait=1.5)
        px = d.pixel_counts(frame)
        print("dark pixels", px, d.probe_state(), flush=True)
        item("dark_frame",
             "dark=1" in d.probe_state()
             and (px["mean"] or 999) < 120, f"{px} {d.probe_state()}")
        pool = d.poll_dump("back2", "‹ 返回", tries=5)
        tap_exact("‹ 返回", pool, 1.8)
        pool = d.raw_dump("editor_after_designer")
        item("exit_no_selection_toolbar",
             not b.has("选择文字", pool)
             and not b.has("退出选择", pool),
             f"{texts(pool)[:14]}")
        b.set_theme("默认亮色主题")

        # ---- ① build: 调试打包运行
        pool = b.open_project(NAME)
        for _ in range(3):
            if b.has("运行配置", pool):
                break
            if b.has("退出选择", pool):
                tap_exact("退出选择", pool, 1.2)
            else:
                b.key(4, 0.8)
            pool = d.raw_dump("editor_exit_select")
        print("editor before build", texts(pool)[:16], flush=True)
        before_done = len(h.probe_lines("build_done"))
        h.run_config("调试打包运行", None)
        line = h.wait_probe_new("build_done", before_done, 360)
        meta = sh(f"cat {d.BASE}/project.meta 2>&1; "
                  f"cat {d.BASE}/project.json 2>&1")
        print("meta", meta[:300], flush=True)
        for ln in meta.splitlines():
            if "=" in ln:
                k, v = ln.split("=", 1)
                if k.strip() in ("package_name", "app_pkg") \
                        and v.strip():
                    pkg = v.strip()
        m = re.search(r'"app_pkg"\s*:\s*"([^"]+)"', meta)
        if m:
            pkg = m.group(1)
        print("build pkg", pkg, "line", line, flush=True)
        if line and "ok=1" in line and pkg:
            b.handle_install(pkg, 240)
        apk_ls = sh(f"ls -l {d.BASE}/build/outputs/generateApk/"
                    f"debug/ 2>&1")
        print("apk ls", apk_ls, flush=True)
        tail = h.probe_lines("build_log_tail")
        item("debug_build_ok_apk",
             bool(line) and "ok=1" in line and ".apk" in apk_ls
             and not any("argument is neither" in ln for ln in tail),
             f"probe={line} ls={apk_ls[:200]}")
        # Built app must actually contain the designed
        # components (2026-12-23 video: blank window, children
        # never added to the root layout).
        visible = ""
        if pkg:
            act = sh(f"cmd package resolve-activity --brief {pkg}"
                     " | tail -1").strip()
            sh(f"am start -W --display {vd.display_id} -n {act}"
               " >/dev/null 2>&1; sleep 2; true")
            for _ in range(6):
                visible = sh(f"uiautomator dump --display {vd.display_id}"
                             " /sdcard/ui-vd.xml >/dev/null 2>&1;"
                             " cat /sdcard/ui-vd.xml")
                if pkg in visible:
                    break
                time.sleep(2)
            print("built dump classes",
                  re.findall(r'class="([^"]+)"', visible),
                  "pkgs", sorted(set(re.findall(
                      r'package="([^"]+)"', visible))), flush=True)
        item("built_components_visible",
             visible.count("android.widget.TextView") >= 2,
             f"textviews={visible.count('android.widget.TextView')} "
             f"pkg={pkg}")
        # Title-bar occlusion (2026-12-23 user: components under
        # the title bar): first content TextView top must be at
        # or below the title TextView bottom.  Title = topmost
        # TextView; content = the rest.
        tv_bounds = []
        for mnode in re.finditer(r"<node[^>]*>", visible):
            tag = mnode.group(0)
            if 'class="android.widget.TextView"' not in tag:
                continue
            mb = re.search(r'bounds="\[(\d+),(\d+)\]\[(\d+),(\d+)\]"',
                           tag)
            if mb:
                tv_bounds.append(tuple(map(int, mb.groups())))
        tv_bounds.sort(key=lambda bb: bb[1])
        title_bottom = tv_bounds[0][3] if tv_bounds else None
        content_top = tv_bounds[1][1] if len(tv_bounds) > 1 else None
        print("built tv_bounds", tv_bounds, flush=True)
        item("title_not_occluding",
             title_bottom is not None and content_top is not None
             and content_top >= title_bottom,
             f"title_bottom={title_bottom} content_top={content_top} "
             f"bounds={tv_bounds}")
        if pkg:
            sh(f"pm uninstall {pkg}; true")
    finally:
        try:
            if pkg:
                sh(f"pm uninstall {pkg}; true")
            sh(f"rm -rf {d.BASE} /sdcard/ui-vd.xml; true")
            print("projects_after",
                  sh("ls /sdcard/AsterIDE/Projects"), flush=True)
        except Exception as e:
            print("cleanup", e, flush=True)
        if orig_theme:
            try:
                b.set_theme("跟随系统（自有）"
                            if orig_theme == "跟随系统"
                            else orig_theme)
            except Exception as e:
                print("theme restore", e, flush=True)
        print("main_after", sh("dumpsys activity activities | "
                               "grep topResumedActivity"),
              flush=True)
    failed = [k for k, v in d.ITEMS.items() if not v]
    print(f"DRAG1223_DONE failed={failed}", flush=True)
    return 1 if failed else 0


if __name__ == "__main__":
    import sys
    vd.SCENARIOS["drag1223"] = scenario
    vd.FRAME_MARKS["drag1223"] = []
    sys.argv = [sys.argv[0], "drag1223"]
    vd.sh("adb", "push", os.path.expanduser(
        "~/phone-verify-inbox/scrcpy-server.jar"),
        "/data/local/tmp/scrcpy-server.jar")
    vd.main()
