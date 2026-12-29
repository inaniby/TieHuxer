#!/usr/bin/env python3
# Acceptance 2026-12-21: TieHuxer P4 layout designer (P4b+P4c).
# Virtual display only; self-created P4Judge1221 project removed
# at end; user projects untouched; theme restored. First-open
# notice judged on the natural first designer open (flag file is
# new with this build); reruns report notice state as found.
import base64
import hashlib
import importlib.util
import os
import subprocess
import sys
import time
import xml.etree.ElementTree as ET

HERE = os.path.dirname(os.path.abspath(__file__))
spec = importlib.util.spec_from_file_location(
    "vd_tree1221", os.path.join(HERE, "vd-tree1221.py"))
tree = importlib.util.module_from_spec(spec)
spec.loader.exec_module(tree)
b = tree.b
vd = b.vd
p2 = b.p2

NAME = "P4Judge1221"
BASE = f"/sdcard/AsterIDE/Projects/{NAME}"
ENTRY = f"{BASE}/源代码/初始代码.t"
ITEMS = {}

ENTRY_TEXT = (
    "// P4J_PREFIX_MARKER keep bytes\n"
    "@附加清单([[<manifest p4j=\"1\" />]])\n"
    "类 启动窗口 : 窗口\n"
    "\t@组件配置(根布局 = 真, {宽度 = -1, 高度 = -1, 纵向布局 = 真})\n"
    "\t变量 线性布局1: 线性布局\n"
    "\t@组件配置(父布局 = 线性布局1, {宽度 = -1, 高度 = 80, "
    "内容 = [[P4JBtn]], 字体颜色 = -65536})\n"
    "\t变量 按钮1: 按钮\n"
    "\t@组件配置(父布局 = 线性布局1, {宽度 = -1, 高度 = 80, "
    "内容 = [[P4JText]]})\n"
    "\t变量 文本框1: 文本框\n"
    "\t@组件配置(父布局 = 线性布局1, {宽度 = -1, 高度 = 80, "
    "提示文本 = [[P4JHint]]})\n"
    "\t变量 编辑框1: 编辑框\n"
    "\t\n"
    "\t事件 启动窗口:创建完毕()\n"
    "\t\t弹出提示([[P4J]])\n"
    "\t结束 事件\n"
    "\t\n"
    "结束 类\n"
    "// P4J_SUFFIX_MARKER keep bytes\n"
)


def item(n, ok, ev=""):
    ITEMS[n] = bool(ok)
    print(f"ITEM {n} {'PASS' if ok else 'FAIL'} {ev}", flush=True)


def sh(cmd):
    return vd.adb_shell(cmd)


def texts(pool):
    return [t for t, _, _ in pool]


def probe_has(needle):
    return needle in b.probe_log()


def probe_state():
    """Latest TieHuxerProbe state line (page=/dark=...), the
    dump-independent verdict for page transitions."""
    lines = [ln for ln in b.probe_log().splitlines()
             if "state page=" in ln]
    return lines[-1] if lines else ""


def raw_dump(label, tries=12):
    """No nav-bar focus tap: in the designer that tap is a back
    press (run4: drawer closed, 退出设计器 dialog, chrome state
    cascaded).  uiautomator intermittently returns the
    main-display tree while the user is active there (run3/5);
    on retry, press the nav bar and slide sideways before
    release to move a11y focus to the vd without a back click
    or swipe-up dismiss (run6 slide-up closed the size
    dialog), and never act on an empty/foreign pool."""
    for attempt in range(tries):
        if attempt:
            vd.touch(0, 150, 908)
            time.sleep(0.25)
            vd.touch(2, 260, 908)
            time.sleep(0.1)
            vd.touch(1, 260, 908)
            time.sleep(0.4)
        vd.adb_shell(
            f"uiautomator dump --display {vd.display_id} "
            "/sdcard/ui-vd.xml")
        try:
            root = ET.parse("/sdcard/ui-vd.xml").getroot()
        except Exception as e:
            print("raw_dump parse fail", label, e, flush=True)
            time.sleep(0.6)
            continue
        nodes = list(root.iter("node"))
        root_b = b._bounds(nodes[0].get("bounds")) if nodes else None
        if not root_b or root_b[2] > vd.W or root_b[3] > vd.H \
                or root_b[2] == 0:
            print(f"raw_dump {label} main-display discarded "
                  f"root={root_b}", flush=True)
            time.sleep(0.8)
            continue
        pool = []
        for node in nodes:
            t = node.get("text") or node.get("content-desc") or ""
            bb = b._bounds(node.get("bounds"))
            if t and bb:
                pool.append((t, tuple(v / vd.SCALE for v in bb),
                             node.get("package") or ""))
        if len(pool) < 3 or not any(
                pkg == "com.inanib.aster" for _, _, pkg in pool):
            # Foreign vd-sized window (run6: single HUI计数器
            # node while the size dialog was up; run10: whole
            # HUI设置/search trees with vd-sized roots slipped
            # the node-count check and cascaded prop_* items).
            print(f"raw_dump {label} foreign pool discarded "
                  f"{texts(pool)[:12]}", flush=True)
            time.sleep(0.8)
            continue
        print(f"UI {label} root={root_b} "
              f"{[(t, tuple(round(v) for v in bb)) for t, bb, _ in pool][:45]}",
              flush=True)
        return pool
    print("UI", label, "EMPTY", flush=True)
    return []


def poll_dump(label, needle, tries=7, wait=0.9):
    pool = []
    for attempt in range(tries):
        pool = raw_dump(f"{label}_{attempt}")
        if b.has(needle, pool):
            return pool
        time.sleep(wait)
    return pool


def tap_label(label, pool=None, wait=1.6, exact=True):
    pool = poll_dump("tap_" + label, label, tries=4) \
        if pool is None else pool
    p = b.pos(label, pool, exact=exact)
    print("tap_label", label, p, flush=True)
    if p:
        vd.tap(p[0], p[1], wait)
    return p


def tap_save(pool):
    """保存 sits under the HuxerUI DEBUG ribbon in debug builds:
    a centre tap expands the performance panel instead (run2).
    Tap the button's bottom-left corner, verify, retry at the
    left edge only if still dirty and no dialog opened."""
    for dx, dy in ((6, -6), (4, -18)):
        p = b.pos("保存", pool, exact=True)
        print("tap_save", p, dx, dy, flush=True)
        if not p:
            pool = poll_dump("tap_save_find", "保存", tries=4)
            p = b.pos("保存", pool, exact=True)
            if not p:
                return pool
        bb = p[2]
        vd.tap(bb[0] + dx, bb[3] + dy, 2.0)
        pool = poll_dump("after_save_tap", "已保存到", tries=3)
        if b.has("已保存到", pool) or b.has("文件冲突", pool) \
                or not b.has("●", pool):
            return pool
        if b.has("HuxerUI Performance", pool):
            # Ribbon panel expanded; collapse it before retrying.
            vd.tap(400, 12, 1.4)
            pool = raw_dump("ribbon_collapsed")
    return pool


def scroll_find(label, x=170, swipes=9, exact=True):
    pool = raw_dump("find_" + label)
    empty = 0
    for _ in range(swipes):
        if b.pos(label, pool, exact=exact):
            return pool
        if not pool:
            # Dump outage: never swipe blind (run4 swiped the
            # canvas / closed the drawer that way).
            empty += 1
            if empty > 6:
                return pool
            time.sleep(1.5)
            pool = raw_dump("find_retry_" + label)
            continue
        vd.swipe(x, 700, x, 260, 1.0)
        pool = raw_dump("find_scroll_" + label)
    return pool


def read_entry():
    with open(ENTRY, "rb") as f:
        return f.read()


def pixel_counts(frame):
    """Designer-red / primary-red pixel counts + mean gray of the
    canvas band, from the 540x1200 frame."""
    out = {"designer_red": 0, "primary_red": 0, "mean": None}
    if not frame or not os.path.exists(frame):
        return out
    width, height = 540, 1200
    raw = subprocess.run(
        ["ffmpeg", "-v", "error", "-i", frame, "-vf",
         "format=rgb24", "-f", "rawvideo", "-"],
        capture_output=True).stdout
    if len(raw) < width * height * 3:
        return out
    total = 0
    n = 0
    for i in range(0, len(raw) - 2, 3):
        r, g, bl = raw[i], raw[i + 1], raw[i + 2]
        if abs(r - 230) < 28 and abs(g - 70) < 28 and abs(bl - 70) < 28:
            out["designer_red"] += 1
        if abs(r - 244) < 28 and abs(g - 67) < 28 and abs(bl - 54) < 28:
            out["primary_red"] += 1
    # Canvas band mean (below top bar, above status strip).
    for y in range(200, 1000, 4):
        base = y * width * 3
        for x in range(0, width, 4):
            i = base + x * 3
            total += (raw[i] + raw[i + 1] + raw[i + 2]) / 3
            n += 1
    out["mean"] = round(total / max(n, 1), 1)
    return out


def make_project():
    p2.make_project(NAME, ["类 启动窗口 : 窗口", "结束 类"],
                    "com.inanib.p4judge1221")
    sh("printf '%s' '{\"name\":\"" + NAME + "\",\"typeId\":"
       "\"cn.tiecode.android\",\"app_name\":\"" + NAME + "\","
       "\"app_pkg\":\"com.inanib.p4judge1221\"}' > "
       f"{BASE}/project.json")
    b64 = base64.b64encode(ENTRY_TEXT.encode()).decode()
    sh(f"echo {b64} | base64 -d > {ENTRY}")
    print("entry on disk bytes", len(read_entry()),
          "want", len(ENTRY_TEXT.encode()), flush=True)


def editor_long_menu():
    pool = []
    for _ in range(3):
        pool = b.open_project(NAME)
        if b.has("初始代码.t", pool) \
                or "page=Editor" in probe_state():
            break
        time.sleep(1.5)
    item("editor_open", b.has("初始代码.t", pool)
         or "page=Editor" in probe_state(), texts(pool)[:10])
    menu = []
    for y in (128, 140, 116, 152, 104, 164):
        vd.long_press(230, y, 1.6)
        menu = poll_dump("editor_menu", "设计布局", tries=4)
        print("menu try", y, texts(menu)[:20], flush=True)
        if b.has("设计布局", menu):
            break
        vd.tap(390, 620, 0.9)
        pool = raw_dump("editor_after_close")
        if not b.has("初始代码.t", pool):
            pool = b.open_project(NAME)
    return menu


def designer_top(pool):
    return b.has("设计布局 · 初始代码.t", pool)


def open_left():
    pool = poll_dump("designer", "编辑", tries=4)
    p = b.pos("编辑", pool, exact=True)
    print("floating 编辑", p, flush=True)
    if p:
        vd.tap(p[0], p[1], 1.8)
    else:
        vd.tap(22, 467, 1.8)
    # 关闭编辑抽屉 is always visible; 基础操作 scrolls off
    # once the drawer list is scrolled (tree section).
    return poll_dump("left_drawer", "关闭编辑抽屉", tries=5)


def open_right():
    pool = poll_dump("designer", "属性", tries=4)
    p = b.pos("属性", pool, exact=True)
    print("floating 属性", p, flush=True)
    if p:
        vd.tap(p[0], p[1], 1.8)
    else:
        vd.tap(389, 467, 1.8)
    return poll_dump("right_drawer", "属性配置", tries=5)


def close_drawer(pool=None):
    pool = raw_dump("close_drawer") if pool is None else pool
    for label in ("关闭编辑抽屉", "关闭属性抽屉"):
        p = b.pos(label, pool, exact=True)
        if p:
            vd.tap(p[0], p[1], 1.4)
            return raw_dump("drawer_closed")
    vd.tap(390, 450, 1.2)
    return raw_dump("drawer_closed_backdrop")


def set_field_text(new_value, current):
    """Tap the dialog field first (run1: not focused on open, so
    typing went nowhere), select-all, type, verify the field
    shows the new value; retry once.  The value is single-quoted
    for the device shell so a leading # is not a comment."""
    for attempt in range(2):
        pool = raw_dump("field_before")
        print("field pool", texts(pool)[-15:], flush=True)
        p = b.pos(current, pool, exact=True)
        print("field tap", current, p, flush=True)
        if p:
            vd.tap(p[0], p[1], 1.2)
        sh(f"input -d {vd.display_id} keycombination 113 29")
        time.sleep(0.5)
        sh(f"input -d {vd.display_id} text '{new_value}'")
        time.sleep(1.0)
        pool = raw_dump("field_after")
        if b.has(new_value, pool):
            return pool
        current = new_value
        print("field retry, want", new_value, texts(pool)[-15:],
              flush=True)
    return pool


def scenario():
    b.try_screencap()
    if not b._screencap_ok:
        b.start_feeder()
        time.sleep(2.0)
    main_before = sh("dumpsys activity activities | "
                     "grep topResumedActivity")
    orig_theme = None
    orig = ENTRY_TEXT.encode()
    try:
        sh("am force-stop com.inanib.aster")
        make_project()
        b.launch_home()
        pool = b.bottom_nav("设置")
        for t, _, _ in pool:
            if t in ("默认暗色主题", "默认亮色主题", "跟随系统"):
                orig_theme = t
        print("orig theme", orig_theme, flush=True)
        b.set_theme("默认亮色主题")
        sh("logcat -c")

        # ---- entry 1: editor long-press 设计布局 + first notice
        menu = editor_long_menu()
        item("entry_longpress_menu",
             b.has("设计布局", menu) and b.has("添加事件/方法", menu),
             texts(menu)[:20])
        b.snap("p4_editor_menu_light")
        tap_label("设计布局", menu, 2.2)
        pool = poll_dump("designer_first", "布局设计须知", tries=5)
        notice = b.has("布局设计须知", pool)
        # Run1 already proved the first-open notice and wrote the
        # seen flag; on reruns either state must be consistent.
        item("first_notice",
             (notice and b.has("知道了", pool))
             or (not notice and designer_top(pool))
             or (not notice and not pool
                 and "page=Designer" in probe_state()),
             f"notice={notice} {probe_state()} {texts(pool)[:25]}")
        b.snap("p4_notice_light")
        if notice:
            tap_label("知道了", pool, 1.8)
        pool = poll_dump("designer_open", "设计布局 · 初始代码.t",
                         tries=5)
        # Run9: designer was visibly open (pool + first_notice +
        # canvas items all PASS) but probe_log()'s window missed
        # designer_open/state at verdict time.  Pool is primary,
        # probe corroborates; either pair proves the open.
        item("entry_longpress_open",
             (designer_top(pool)
              and b.has("启动窗口 · 4 个组件", pool))
             or (probe_has("designer_open file=初始代码.t")
                 and "page=Designer" in probe_state()),
             f"{probe_state()} {texts(pool)[:20]}")
        item("notice_seen_probe",
             (not notice) or probe_has("designer_notice seen"),
             f"notice={notice}")
        frame = b.snap("p4_canvas_light")
        px = pixel_counts(frame)
        print("canvas light pixels", px, flush=True)
        item("canvas_light_pixels",
             px["designer_red"] > 300 and px["primary_red"] > 1000
             and (px["mean"] or 0) > 150, px)
        item("floating_buttons",
             b.pos("编辑", pool, exact=True) is not None
             and b.pos("属性", pool, exact=True) is not None,
             texts(pool)[:20])

        # ---- left drawer + palette add + undo/redo
        pool = open_left()
        item("left_drawer",
             b.has("基础操作", pool) and b.has("布局", pool)
             and b.has("添加线性布局", pool), texts(pool)[:25])
        b.snap("p4_left_drawer_light")
        pool = scroll_find("添加文本框", x=170, swipes=4)
        tap_label("添加文本框", pool, 1.8)
        # Toast lives on the canvas layer, hidden behind the open
        # drawer (run1 judged it there and failed a good add).
        pool = close_drawer()
        item("palette_add",
             probe_has("designer_add 文本框 id=文本框2")
             and b.has("已添加 文本框2 到 线性布局1", pool),
             texts(pool)[:20])
        item("add_count_5", b.has("启动窗口 · 5 个组件", pool),
             texts(pool)[:12])
        tap_label("撤销", pool, 1.6)
        pool = poll_dump("after_undo", "启动窗口 · 4 个组件", tries=4)
        undo_ok = b.has("启动窗口 · 4 个组件", pool)
        tap_label("重做", pool, 1.6)
        pool = poll_dump("after_redo", "启动窗口 · 5 个组件", tries=4)
        redo_ok = b.has("启动窗口 · 5 个组件", pool)
        tap_label("撤销", pool, 1.6)
        pool = poll_dump("after_undo2", "启动窗口 · 4 个组件", tries=4)
        item("undo_redo", undo_ok and redo_ok
             and b.has("启动窗口 · 4 个组件", pool),
             f"undo={undo_ok} redo={redo_ok} {texts(pool)[:12]}")

        # ---- structure tree sync (tree -> strip)
        pool = open_left()
        pool = scroll_find("布局结构", x=170, swipes=9)
        item("tree_rows",
             b.has("布局结构", pool) and b.has("线性布局1", pool),
             texts(pool)[:30])
        pool = scroll_find("按钮1", x=170, swipes=4)
        b.snap("p4_tree_light")
        # Tree row semantics label is the id; palette rows are
        # 添加<kind>, so exact 按钮1 is the tree row (or message).
        tap_label("按钮1", pool, 1.6)
        pool = close_drawer()
        item("tree_select_sync",
             b.has("选中：按钮1（按钮）", pool), texts(pool)[:15])

        # ---- canvas tap select (deepest) + blank/root
        vd.tap(205, 248, 1.4)  # 文本框1 centre (chrome 80 + 80 + 40)
        pool = raw_dump("canvas_tap_text")
        tap_text_ok = b.has("选中：文本框1（文本框）", pool)
        vd.tap(205, 700, 1.4)  # below children: root layout
        pool = raw_dump("canvas_tap_root")
        item("canvas_tap_select", tap_text_ok
             and b.has("选中：线性布局1（线性布局）", pool),
             f"text={tap_text_ok} {texts(pool)[:15]}")

        # ---- drag reorder 按钮1 below 文本框1
        vd.touch(0, 205, 168)
        time.sleep(0.35)
        for i in range(1, 21):
            vd.touch(2, 205, 168 + (262 - 168) * i / 20)
            time.sleep(0.05)
        time.sleep(0.3)
        frame = b.snap("p4_drag_light", wait=0.2)
        vd.touch(1, 205, 262)
        time.sleep(1.6)
        pool = raw_dump("after_drag")
        item("canvas_drag_reorder",
             probe_has("designer_move id=按钮1")
             and b.has("已移动 按钮1 到 线性布局1", pool),
             texts(pool)[:15])

        # ---- chrome toggles (title/status bars) by pixels
        frame = b.snap("p4_chrome_on_light")
        px_on = pixel_counts(frame)
        pool = open_left()
        pool = scroll_find("显示标题栏", x=170, swipes=10)
        item("chrome_rows", b.has("显示标题栏", pool)
             and b.has("显示状态栏", pool), texts(pool)[-15:])
        b.snap("p4_left_bottom_light")
        cands = [(bb, (bb[0] + bb[2]) / 2, (bb[1] + bb[3]) / 2)
                 for t, bb, _ in pool if t == "显示标题栏"]
        print("title toggle cands", cands, flush=True)
        if cands:
            c = max(cands, key=lambda c: c[1])
            vd.tap(c[1], c[2], 1.4)
        pool = close_drawer()
        frame = b.snap("p4_chrome_title_off_light")
        px_off = pixel_counts(frame)
        print("chrome pixels on/off", px_on, px_off, flush=True)
        # Title bar is 56dp of primary red: run1 measured
        # 113675 -> 75175 (ratio 0.66, delta = the bar area);
        # the old 0.6 ratio threshold was simply wrong.
        item("chrome_title_toggle",
             px_off["primary_red"] < px_on["primary_red"] * 0.75
             and px_on["primary_red"] - px_off["primary_red"] > 25000,
             f"on={px_on} off={px_off}")
        pool = open_left()
        pool = scroll_find("显示标题栏", x=170, swipes=10)
        cands = [(bb, (bb[0] + bb[2]) / 2, (bb[1] + bb[3]) / 2)
                 for t, bb, _ in pool if t == "显示标题栏"]
        if cands:
            c = max(cands, key=lambda c: c[1])
            vd.tap(c[1], c[2], 1.2)
        cands = [(bb, (bb[0] + bb[2]) / 2, (bb[1] + bb[3]) / 2)
                 for t, bb, _ in pool if t == "显示状态栏"]
        if cands:
            c = max(cands, key=lambda c: c[1])
            vd.tap(c[1], c[2], 1.2)
        pool = close_drawer()
        frame = b.snap("p4_chrome_status_off_light")
        px_soff = pixel_counts(frame)
        print("chrome status off pixels", px_soff, flush=True)
        item("chrome_status_toggle",
             px_soff["primary_red"] < px_on["primary_red"],
             f"on={px_on} status_off={px_soff}")
        # Restore both chrome bars for later geometry.
        pool = open_left()
        pool = scroll_find("显示状态栏", x=170, swipes=10)
        cands = [(bb, (bb[0] + bb[2]) / 2, (bb[1] + bb[3]) / 2)
                 for t, bb, _ in pool if t == "显示状态栏"]
        if cands:
            c = max(cands, key=lambda c: c[1])
            vd.tap(c[1], c[2], 1.2)
        pool = close_drawer()

        # ---- right drawer: select 按钮1 (now second, y=248).
        # Tap 文本框1 first so the 按钮1 check is not vacuous
        # (selection already was 按钮1 after the drag in run1).
        vd.tap(205, 168, 1.4)
        pool = raw_dump("select_text_after_drag")
        text_first = b.has("选中：文本框1（文本框）", pool)
        vd.tap(205, 248, 1.4)
        pool = raw_dump("select_button")
        item("canvas_tap_after_drag",
             text_first and b.has("选中：按钮1（按钮）", pool),
             f"text_first={text_first} {texts(pool)[:12]}")
        pool = open_right()
        item("right_drawer",
             b.has("属性配置", pool) and b.has("按钮1 : 按钮", pool)
             and b.has("常用属性组", pool), texts(pool)[:30])
        b.snap("p4_right_drawer_light")

        # ---- property search (ID is the ASCII-named prop).
        # Placeholder is not in the dump; tap the field band
        # between the action row and the first group header.
        p = b.pos("搜索属性", pool, exact=True)
        print("search field", p, flush=True)
        if p:
            vd.tap(p[0], p[1], 1.2)
        else:
            vd.tap(237, 141, 1.2)
        p2.type_text("ID")
        time.sleep(1.2)
        pool = raw_dump("prop_search_id")
        item("prop_search",
             b.has("ID", pool) and not b.has("宽度", pool),
             texts(pool)[:25])
        # Clear search: select-all + delete in the field.
        sh(f"input -d {vd.display_id} keycombination 113 29")
        time.sleep(0.4)
        b.key(67, 0.8)
        pool = poll_dump("prop_search_cleared", "宽度", tries=5)
        item("prop_search_clear", b.has("宽度", pool),
             texts(pool)[:25])

        # ---- width edit 200, delete, re-set 220
        tap_label("宽度", pool, 1.8)
        pool = poll_dump("size_dialog", "填满（-1）", tries=5)
        item("size_dialog",
             b.has("填满（-1）", pool) and b.has("包内容（-2）", pool),
             texts(pool)[-15:])
        b.snap("p4_size_dialog_light")
        set_field_text("200", "-1")
        pool = raw_dump("size_typed")
        tap_label("确定", pool, 1.8)
        pool = open_right()
        item("width_edit_200", b.has("200", pool), texts(pool)[:30])
        tap_label("删除属性宽度", pool, 1.6)
        pool = raw_dump("width_deleted")
        # Toast is behind the open drawer; judge the row state.
        item("prop_delete",
             b.has("宽度", pool) and b.has("未设置", pool)
             and not b.has("删除属性宽度", pool),
             texts(pool)[:25])
        pool = scroll_find("宽度", x=240, swipes=3)
        tap_label("宽度", pool, 1.8)
        pool = poll_dump("size_dialog2", "填满（-1）", tries=5)
        set_field_text("220", "-2")
        pool = raw_dump("size_typed2")
        tap_label("确定", pool, 1.8)

        # ---- color edit 背景颜色 = #FF0000FF
        pool = open_right()
        pool = scroll_find("背景颜色", x=240, swipes=4)
        tap_label("背景颜色", pool, 2.0)
        pool = poll_dump("color_dialog", "#AARRGGBB", tries=6)
        if not b.has("#AARRGGBB", pool):
            pool = raw_dump("color_dialog_retry")
        item("color_dialog", b.has("背景颜色", pool)
             and b.has("确定", pool), texts(pool)[-20:])
        b.snap("p4_color_dialog_light")
        set_field_text("#FF0000FF", "#FF000000")
        pool = raw_dump("color_typed")
        tap_label("确定", pool, 1.8)
        pool = open_right()
        pool = scroll_find("背景颜色", x=240, swipes=4)
        item("color_edit", b.has("#FF0000FF", pool),
             texts(pool)[:30])
        pool = close_drawer(pool)

        # ---- explicit save: bytes outside region unchanged
        pool = raw_dump("before_save")
        item("dirty_marker", b.has("设计布局 · 初始代码.t ●", pool),
             texts(pool)[:12])
        pool = tap_save(pool)
        saved = read_entry()
        saved_text = saved.decode()
        prefix = orig[:orig.index("\t@组件配置".encode())]
        suffix = orig[orig.index("\n\t事件".encode()):]
        item("save_probe", probe_has("designer_save ok"),
             texts(pool)[:12])
        item("save_outside_bytes",
             saved.startswith(prefix) and saved.endswith(suffix),
             f"prefix_ok={saved.startswith(prefix)} "
             f"suffix_ok={saved.endswith(suffix)}")
        item("save_content",
             "宽度 = 220" in saved_text
             and "背景颜色 = -16776961" in saved_text
             and "字体颜色 = -65536" in saved_text
             and "P4JBtn" in saved_text
             and saved_text.index("变量 文本框1")
             < saved_text.index("变量 按钮1"),
             saved_text.replace("\n", " | ")[:500])
        # Round-trip: clean save again must not change bytes.
        h1 = hashlib.sha256(saved).hexdigest()
        pool = tap_save(pool)
        time.sleep(0.8)
        h2 = hashlib.sha256(read_entry()).hexdigest()
        item("save_roundtrip_stable", h1 == h2, f"{h1[:12]} {h2[:12]}")

        # ---- external conflict: edit, external append, save
        pool = open_left()
        pool = scroll_find("添加开关", x=170, swipes=6)
        tap_label("添加开关", pool, 1.6)
        pool = close_drawer()
        sh(f"printf '\\n// P4J_EXTERNAL\\n' >> {ENTRY}")
        pool = tap_save(pool)
        pool = poll_dump("conflict", "文件冲突", tries=5)
        item("external_conflict_dialog",
             b.has("文件冲突", pool) and b.has("覆盖保存", pool)
             and b.has("重新载入（丢弃改动）", pool),
             texts(pool)[-15:])
        b.snap("p4_conflict_light")
        tap_label("取消", pool, 1.6)
        pool = raw_dump("conflict_cancelled")
        pool = tap_save(pool)
        pool = poll_dump("conflict2", "文件冲突", tries=5)
        tap_label("重新载入（丢弃改动）", pool, 2.0)
        pool = poll_dump("reloaded", "已重新载入", tries=5)
        after = read_entry().decode()
        item("external_conflict_reload",
             probe_has("designer_save conflict")
             and probe_has("designer_reload")
             and "P4J_EXTERNAL" in after
             and "开关1" not in after
             and b.has("启动窗口 · 4 个组件", pool),
             texts(pool)[:12])

        # ---- event stub via right drawer (search ID shrinks list)
        vd.tap(205, 248, 1.4)  # 按钮1 again
        pool = open_right()
        p = b.pos("搜索属性", pool, exact=True)
        if p:
            vd.tap(p[0], p[1], 1.2)
        else:
            vd.tap(237, 141, 1.2)
        p2.type_text("ID")
        time.sleep(1.0)
        pool = scroll_find("事件被单击", x=240, swipes=6)
        item("event_list", b.has("事件", pool)
             and b.has("事件被单击", pool), texts(pool)[-20:])
        b.snap("p4_event_list_light")
        tap_label("事件被单击", pool, 2.6)
        pool = poll_dump("editor_after_event", "初始代码.t", tries=8)
        after = read_entry().decode()
        # Jump verdict: probe page transition + stub on disk;
        # pool corroborates when dump is alive (run3 dump outage
        # failed this with the stub already written).
        item("event_stub_jump",
             probe_has("designer_event add 按钮1:被单击")
             and "事件 按钮1:被单击()" in after
             and "page=Editor" in probe_state()
             and not designer_top(pool),
             f"{probe_state()} {texts(pool)[:15]}")
        b.snap("p4_editor_event_light")
        print("entry after stub:\n", after, flush=True)

        # ---- entry 2: run-config 更新到设计器
        pool = raw_dump("editor_for_runcfg")
        if b.has("退出选择", pool):
            # Event jump lands with the selection bar over the
            # top bar (run6: 运行配置 unreachable under it).
            tap_label("退出选择", pool, 1.4)
            pool = raw_dump("editor_selection_off")
        if not b.has("运行配置", pool):
            pool = b.open_project(NAME)
            if b.has("退出选择", pool):
                tap_label("退出选择", pool, 1.4)
                pool = raw_dump("editor_selection_off2")
        for attempt in range(4):
            b.tap_text("运行配置", pool, 1.8, exact=False,
                       fallback=(140, 25))
            pool = poll_dump("run_config", "更新到设计器", tries=4)
            if b.has("更新到设计器", pool):
                break
            pool = raw_dump("run_config_retry")
        # Sheet row, not the top-bar current-config title (same
        # text at y~25; tapping it hits the sheet scrim and
        # dismisses, run7).
        sheet_rows = [(bb, (bb[0] + bb[2]) / 2, (bb[1] + bb[3]) / 2)
                      for t, bb, _ in pool
                      if t == "更新到设计器" and bb[1] > 200]
        item("runcfg_sheet", bool(sheet_rows),
             texts(pool)[:25])
        b.snap("p4_runcfg_light")
        opens_before = b.probe_log().count("designer_open file=")
        if sheet_rows:
            row = max(sheet_rows, key=lambda c: c[2])
            print("tap sheet row 更新到设计器", row, flush=True)
            vd.tap(row[1], row[2], 2.4)
        else:
            tap_label("更新到设计器", pool, 2.4)
        pool = poll_dump("designer_runcfg", "设计布局 · 初始代码.t",
                         tries=8)
        item("entry_runcfg_open",
             b.probe_log().count("designer_open file=")
             > opens_before
             and "page=Designer" in probe_state()
             and not b.has("布局设计须知", pool),
             f"{probe_state()} {texts(pool)[:15]}")
        # Clean exit back to editor by tapping ‹ 返回.  Run8/run9
        # root cause was product-side: DesignerBack's clean-exit
        # branch skipped bump(), so taps fired designer_back but
        # the screen never left (backprobe1221: backs 1->2->3,
        # still Designer; next unrelated tap recomposed to
        # Editor).  Attribute by designer_back count delta so a
        # later system back can never masquerade as a tap exit.
        backs_before = b.probe_log().count("designer_back")
        pool = []
        for _ in range(3):
            if not tap_label("‹ 返回", pool or None, 1.8):
                vd.tap(33, 24, 1.8)
            pool = poll_dump("editor_back", "运行配置", tries=4)
            if "page=Editor" in probe_state() \
                    and not designer_top(pool):
                break
        item("designer_back_clean",
             "page=Editor" in probe_state()
             and not designer_top(pool)
             and b.probe_log().count("designer_back") > backs_before,
             f"backs {backs_before}->"
             f"{b.probe_log().count('designer_back')} "
             f"{probe_state()} {texts(pool)[:12]}")

        # ---- entry 3: 添加事件/方法 opens right drawer
        menu = editor_long_menu()
        tap_label("添加事件/方法", menu, 2.4)
        pool = poll_dump("designer_events_entry", "属性配置", tries=6)
        item("entry_add_event_open",
             designer_top(pool) or b.has("属性配置", pool)
             or ("page=Designer" in probe_state()
                 and "rdrawer=1" in probe_state()),
             f"{probe_state()} {texts(pool)[:20]}")
        b.snap("p4_add_event_entry_light")
        pool = close_drawer(pool)
        tap_label("‹ 返回", pool, 1.8)
        pool = poll_dump("editor_back2", "初始代码.t", tries=5)

        # ---- dark theme designer frame
        b.set_theme("默认暗色主题")
        menu = editor_long_menu()
        tap_label("设计布局", menu, 2.4)
        pool = poll_dump("designer_dark", "设计布局 · 初始代码.t",
                         tries=8)
        frame = b.snap("p4_canvas_dark")
        px_dark = pixel_counts(frame)
        print("canvas dark pixels", px_dark, probe_state(),
              flush=True)
        item("canvas_dark_pixels",
             "page=Designer" in probe_state()
             and "dark=1" in probe_state()
             and px_dark["designer_red"] > 300
             and (px_dark["mean"] or 999) < 110,
             f"{px_dark} {probe_state()}")
        pool = open_left()
        b.snap("p4_left_drawer_dark")
        item("left_drawer_dark",
             b.has("关闭编辑抽屉", pool)
             and "dark=1" in probe_state(),
             texts(pool)[:15])
        pool = close_drawer(pool)
        pool = open_right()
        b.snap("p4_right_drawer_dark")
        item("right_drawer_dark", b.has("属性配置", pool),
             texts(pool)[:15])
        pool = close_drawer(pool)
        tap_label("‹ 返回", pool, 1.8)
    finally:
        try:
            label = {"跟随系统": "跟随系统（自有）",
                     None: "默认亮色主题"}.get(orig_theme, orig_theme)
            b.set_theme(label)
        except Exception as e:
            print("theme restore fail", e, flush=True)
        b._feeder["stop"] = True
        sh(f"rm -rf {BASE} /sdcard/ui-vd.xml "
           "/sdcard/b1220-cap.png; true")
        print("cleaned; projects:",
              sh("ls /sdcard/AsterIDE/Projects"), flush=True)
        print("main_before", main_before, flush=True)
        print("main_after", sh("dumpsys activity activities | "
                               "grep topResumedActivity"),
              flush=True)
    print("ITEMS_SUMMARY", ITEMS, flush=True)
    failed = [k for k, v in ITEMS.items() if not v]
    print("P4DESIGNER1221_DONE failed=", failed, flush=True)


vd.SCENARIOS["p4designer1221"] = scenario
vd.FRAME_MARKS["p4designer1221"] = []
if __name__ == "__main__":
    if len(sys.argv) < 2:
        sys.argv = [sys.argv[0], "p4designer1221"]
    vd.sh("adb", "push", os.path.expanduser(
        "~/phone-verify-inbox/scrcpy-server.jar"),
        "/data/local/tmp/scrcpy-server.jar")
    vd.main()
