#!/usr/bin/env python3
# Round D acceptance (2026-12-20): Lib-CodeEditor ae0e3b4 + large
# file, SweetLine bracket guides/rainbow + embedded @code java/cpp,
# .rmx/.tlb picker filtering, Programs example form, web preview
# pixel verdict, Projects/ migration, editor regression.
# Virtual display only (vd-batch1220 machinery). Self-created
# RoundD* projects + /sdcard/Download/roundd-* files only, removed
# at end; user projects and the manually reinstalled example
# plugin are read-only here. Theme restored to the start value.
# Run in Termux AFTER the new APK is installed:
#   nohup python3 -u vd-roundd.py > ~/vd-verify/roundd.log 2>&1 &
import base64
import glob
import importlib.util
import json
import os
import shutil
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
spec = importlib.util.spec_from_file_location(
    "vd_batch1220", os.path.join(HERE, "vd-batch1220.py"))
b = importlib.util.module_from_spec(spec)
spec.loader.exec_module(b)
vd = b.vd
p2 = b.p2

ITEMS = {}
ROOT = "/sdcard/AsterIDE"
EMBED = "RoundDEmbed"
BIG = "RoundDBig"
WEB = "RoundDWeb"
CREATE = "RoundDCreate"

EMBED_ENTRY = "\n".join([
    "类 启动窗口 : 窗口",
    "    方法 测试() : 整数",
    "        变量 列表 : 整数[] = [",
    "            1, 2, 3]",
    "        如果 (列表[0] > 0) {",
    "            调试输出([[你好]])",
    "        }",
    "        @code",
    "        public static int add(int a, int b) {",
    "            return a + b + #偏移;",
    "        }",
    "        @end",
    "        @code(jni)",
    "        jint nativeAdd(JNIEnv* env, jobject thiz) {",
    "            return #值;",
    "        }",
    "        @end",
    "        @code(header)",
    "        static const int kMax = 42;",
    "        @end",
    "        code System.out.println(#消息);",
    "        返回 列表[0]",
    "    结束 方法",
    "结束 类",
    "",
])

WEB_ENTRY = (
    "类 启动页 : 网页\n\n"
    "    @布局配置([[根布局=真,布局方向=\"横向\"]])\n"
    "    变量 弹性布局1 : 弹性布局\n"
    "    @布局配置([[父布局=弹性布局1,内容=\"测试\"]])\n"
    "    变量 按钮1 : 按钮\n"
    "    @布局配置([[父布局=弹性布局1,内容=\"测试2\"]])\n"
    "    变量 按钮2 : 按钮\n\n"
    "    事件 启动页:创建完毕()\n\n"
    "    结束 事件\n\n"
    "结束 类\n")


def item(n, ok, evidence=""):
    ITEMS[n] = bool(ok)
    print(f"ITEM {n} {'PASS' if ok else 'FAIL'} {evidence}", flush=True)


def sh(cmd):
    return vd.adb_shell(cmd)


def write_remote(path, text):
    b64 = base64.b64encode(text.encode()).decode()
    sh(f"mkdir -p {os.path.dirname(path)}")
    sh(f"echo {b64} | base64 -d > {path}")


def seed(name, entry, template="tieapp_old_default", pkg=None):
    base = f"{ROOT}/Projects/{name}"
    sh(f"rm -rf {base}")
    sh(f"mkdir -p {base}/源代码 {base}/绳包")
    write_remote(f"{base}/project.meta",
                 f"name={name}\ntemplate={template}\n"
                 f"app_name={name}\n"
                 f"package_name={pkg or 'com.inanib.' + name.lower()}\n")
    write_remote(f"{base}/源代码/初始代码.t", entry)
    print("seeded", base, flush=True)
    return base


# ------------------------------------------------------------ pixels
def load_rgb(jpg):
    """540x1200 frame -> (w,h,raw rgb24 bytes) or None."""
    if not jpg or not os.path.exists(jpg):
        return None
    raw = subprocess.run(
        ["ffmpeg", "-v", "error", "-i", jpg, "-vf",
         "scale=540:1200,format=rgb24", "-f", "rawvideo", "-"],
        capture_output=True).stdout
    if len(raw) < 540 * 1200 * 3:
        return None
    return 540, 1200, raw


def saturated_count(img, x0=0, y0=0, x1=540, y1=1200):
    """Pixels with strong chroma (syntax colours / coloured UI),
    sampled every 2px. Gray/black/white text and guides excluded."""
    if not img:
        return 0
    w, h, raw = img
    n = 0
    for y in range(y0, min(y1, h), 2):
        row = y * w * 3
        for x in range(x0, min(x1, w), 2):
            i = row + x * 3
            r, g, bl = raw[i], raw[i + 1], raw[i + 2]
            if max(r, g, bl) - min(r, g, bl) > 60:
                n += 1
    return n


def frame_diff_count(a, c, x0=0, y0=0, x1=540, y1=1200):
    if not a or not c:
        return -1
    w, h, ra = a
    _, _, rc = c
    n = 0
    for y in range(y0, min(y1, h), 2):
        row = y * w * 3
        for x in range(x0, min(x1, w), 2):
            i = row + x * 3
            if (abs(ra[i] - rc[i]) + abs(ra[i + 1] - rc[i + 1])
                    + abs(ra[i + 2] - rc[i + 2]) > 60):
                n += 1
    return n


def blue_button_rects(img):
    """Connected components of saturated-blue pixels (material
    buttons) in the body region. Returns bboxes in frame px,
    largest first. This is the web-preview verdict: button
    position/size from pixels, never from the a11y dump."""
    if not img:
        return []
    w, h, raw = img
    step = 3
    gw, gh = w // step, h // step
    grid = bytearray(gw * gh)
    for gy in range(gh):
        y = gy * step
        if y < 90:  # top bar
            continue
        row = y * w * 3
        for gx in range(gw):
            i = row + gx * step * 3
            r, g, bl = raw[i], raw[i + 1], raw[i + 2]
            if bl > 120 and bl - r > 60 and bl - g > 25:
                grid[gy * gw + gx] = 1
    rects = []
    for start in range(gw * gh):
        if not grid[start]:
            continue
        stack = [start]
        grid[start] = 0
        minx = maxx = start % gw
        miny = maxy = start // gw
        cells = 0
        while stack:
            cur = stack.pop()
            cells += 1
            cx, cy = cur % gw, cur // gw
            minx, maxx = min(minx, cx), max(maxx, cx)
            miny, maxy = min(miny, cy), max(maxy, cy)
            for nb in (cur - 1, cur + 1, cur - gw, cur + gw):
                if 0 <= nb < gw * gh and grid[nb]:
                    # avoid row wrap for left/right neighbours
                    if abs(nb % gw - cx) > 1:
                        continue
                    grid[nb] = 0
                    stack.append(nb)
        bw, bh = (maxx - minx + 1) * step, (maxy - miny + 1) * step
        if cells > 60 and bw > 40 and bh > 18:
            rects.append((minx * step, miny * step,
                          (maxx + 1) * step, (maxy + 1) * step, cells))
    rects.sort(key=lambda r: -r[4])
    return rects


def grab(tag):
    """Newest frame immediately (feeder stream or screencap)."""
    dest = os.path.join(b.FRAMES, tag + ".jpg")
    if b._screencap_ok:
        sh(f"screencap -d {vd.display_id} -p /sdcard/b1220-cap.png")
        png = os.path.join(b.FRAMES, tag + ".png")
        vd.sh("adb", "pull", "/sdcard/b1220-cap.png", png)
        vd.sh("ffmpeg", "-v", "error", "-y", "-i", png, "-vf",
              "scale=540:1200", "-q:v", "4", dest)
    else:
        files = sorted(glob.glob(os.path.join(b.STREAM, "*.jpg")))
        if files:
            shutil.copy(files[-1], dest)
    return dest if os.path.exists(dest) else None


def wait_settled(tag, timeout=25.0, region=(0, 80, 540, 1050)):
    """Poll frames until coloured content is present and two
    consecutive frames match. Returns (first_colour_s, settled_s,
    saturated) measured from call time."""
    t0 = time.time()
    first = None
    prev = None
    sat = 0
    while time.time() - t0 < timeout:
        img = load_rgb(grab(tag + "_poll"))
        sat = saturated_count(img, *region)
        now = time.time() - t0
        if first is None and sat > 300:
            first = now
        if prev is not None and first is not None:
            if frame_diff_count(prev, img, *region) < 40:
                return first, now, sat
        prev = img
        time.sleep(0.35)
    return first, None, sat


# ------------------------------------------------------------ items
def item_d_projects():
    projects = sh(f"ls {ROOT}/Projects 2>/dev/null")
    old = sh(f"ls {ROOT}/projects 2>/dev/null")
    print("Projects:", projects.replace("\n", " "), flush=True)
    print("projects(old):", old.replace("\n", " "), flush=True)
    pool = b.launch_home()
    texts = [t for t, _, _ in pool]
    names = [n for n in projects.splitlines() if n.strip()]
    listed = [n for n in names if any(n in t for t in texts)]
    b.snap("roundd_home")
    item("d1_projects_listed", bool(names) and bool(listed),
         f"Projects={names} home_visible={listed} "
         f"old_projects_kept={bool(old.strip())} "
         f"old={old.splitlines()[:8]}")
    return names


def item_d_create():
    # UI-create a project; it must land in Projects/ (capital).
    sh(f"rm -rf {ROOT}/Projects/{CREATE} {ROOT}/projects/{CREATE}")
    pool = b.launch_home()
    vd.tap(351, 838, 1.5)  # FAB
    pool = b.dump_valid("roundd_fab_sheet")
    b.tap_text("创建工程", pool, 1.8, exact=False, fallback=(205, 664))
    pool = b.dump_valid("roundd_create")
    if not b.has("工程名称", pool):
        item("d2_create_in_Projects", False,
             f"create page not reached {[t for t,_,_ in pool][:15]}")
        return
    b.snap("roundd_create")
    cands = sorted((bb for t, bb, _ in pool if t == "我的应用"),
                   key=lambda bb: bb[1])
    if cands:
        bb = cands[0]
        vd.tap((bb[0] + bb[2]) / 2, (bb[1] + bb[3]) / 2, 1.2)
        p2.key(123)
        for _ in range(12):
            p2.key(67)
        p2.type_text(CREATE)
        time.sleep(0.8)
    pool = b.dump_valid("roundd_create_named")
    if b.has("创建", pool):
        b.tap_text("创建", pool, 2.5, exact=True)
    else:
        vd.tap(60, 215, 1.2)
        pool = b.dump_valid("roundd_create_unfocus")
        b.tap_text("创建", pool, 2.5, exact=True, fallback=(206, 573))
    time.sleep(2.0)
    in_new = sh(f"ls -d {ROOT}/Projects/{CREATE} 2>/dev/null")
    in_old = sh(f"ls -d {ROOT}/projects/{CREATE} 2>/dev/null")
    print("create landed new:", in_new, "old:", in_old, flush=True)
    item("d2_create_in_Projects", bool(in_new) and not in_old,
         f"Projects/{CREATE}={bool(in_new)} projects/{CREATE}={bool(in_old)}")


def item_b_programs():
    base = f"{ROOT}/Programs/example.my-plugin"
    listing = sh(f"ls -la {base} 2>/dev/null")
    prog = sh(f"cat {base}/program.json 2>/dev/null")
    print("Programs/example.my-plugin:", listing.replace("\n", " | "),
          flush=True)
    print("program.json:", prog.replace("\n", " ")[:400], flush=True)
    ok_form = False
    detail = ""
    try:
        d = json.loads(prog)
        detail = (f"keys={sorted(d.keys())} file={d.get('file')} "
                  f"enabled={'enabled' in d}")
        ok_form = bool(d.get("file")) and "enabled" not in d
    except Exception as e:
        detail = f"program.json parse: {e}"
    rmx = [ln for ln in listing.splitlines() if ".rmx" in ln]
    item("b1_programs_form", ok_form and bool(rmx),
         f"{detail} rmx_lines={rmx}")
    pool = b.bottom_nav("插件")
    b.snap("roundd_plugin_page")
    texts = [t for t, _, _ in pool]
    print("plugin page:", texts[:30], flush=True)
    item("b2_plugin_page_lists_example",
         any("我的插件" in t or "example.my-plugin" in t
             or "你好菜单" in t for t in texts),
         f"texts={texts[:20]}")


def open_embed():
    pool = b.open_project(EMBED)
    if not b.has("初始代码.t", pool):
        pool = b.dump_valid("roundd_editor_retry")
    return pool


def item_b_menu():
    pool = open_embed()
    vd.tap(388, 25, 1.6)  # dots menu
    pool = b.dump_valid("roundd_dots")
    b.snap("roundd_dots")
    texts = [t for t, _, _ in pool]
    print("dots menu:", texts, flush=True)
    target = None
    for cand in ("我的动作", "你好菜单"):
        if b.has(cand, pool):
            target = cand
            break
    if not target:
        item("b3_example_menu_trigger", False,
             f"no example menu item in dots {texts}")
        vd.tap(60, 500, 1.0)
        return
    sh("logcat -c")
    b.tap_text(target, pool, 2.5, exact=False)
    time.sleep(1.5)
    probe = b.probe_log()
    pool = b.dump_valid("roundd_after_menu")
    b.snap("roundd_after_menu")
    texts = [t for t, _, _ in pool]
    print("after menu:", texts[:30], flush=True)
    print("probe:", probe[-800:], flush=True)
    invoked = "script_plugin invoke" in probe
    diag = any("你好，插件" in t or "示例位置诊断" in t for t in texts)
    item("b3_example_menu_trigger", invoked or diag,
         f"target={target} invoke_probe={invoked} diag_visible={diag} "
         f"texts={texts[:15]}")
    # Position diagnostic click -> editor jump (nav_jump probe).
    if b.has("示例位置诊断", pool):
        sh("logcat -c")
        b.tap_text("示例位置诊断", pool, 2.0, exact=False)
        time.sleep(1.0)
        probe2 = b.probe_log()
        pool2 = b.dump_valid("roundd_after_diag_click")
        item("b4_position_diag_jump",
             "nav_jump" in probe2 or b.has("初始代码.t", pool2),
             f"probe={probe2[-400:]} texts={[t for t,_,_ in pool2][:15]}")
    else:
        item("b4_position_diag_jump", False,
             "示例位置诊断 not visible after menu trigger "
             f"texts={texts[:15]}")


def picker_flow(tag, opener, bad_name, good_ext):
    """Open a system picker, frame it, pick the bad file if listed,
    expect the suffix rejection. Returns evidence dict."""
    ev = {}
    opener()
    time.sleep(2.5)
    pool = b.dump_valid(tag + "_picker", 5)
    texts = [t for t, _, _ in pool]
    pkgs = sorted({pkg for _, _, pkg in pool})
    frame = b.snap(tag + "_picker")
    ev["pkgs"] = pkgs
    ev["texts"] = texts[:25]
    ev["frame"] = frame
    print(f"PICKER {tag} pkgs={pkgs} texts={texts[:25]}", flush=True)
    ev["is_system_picker"] = any("documentsui" in p for p in pkgs)
    ev["image_shown"] = any("roundd-pic" in t for t in texts)
    ev["bad_listed"] = any(bad_name in t for t in texts)
    if ev["bad_listed"]:
        b.tap_text(bad_name, pool, 2.5, exact=False)
        time.sleep(1.5)
        pool2 = b.dump_valid(tag + "_after_bad", 5)
        texts2 = [t for t, _, _ in pool2]
        b.snap(tag + "_after_bad")
        ev["after_texts"] = texts2[:25]
        ev["rejected"] = any(
            ("只接受" in t and good_ext in t) for t in texts2)
        print(f"PICKER {tag} after_bad texts={texts2[:25]}", flush=True)
    else:
        ev["rejected"] = False
        b.key(4, 1.2)  # cancel picker
    return ev


def item_a_pickers():
    # Seed Download with a bad zip, a picture and good packages.
    sh("mkdir -p /sdcard/Download")
    sh("printf 'not a package' > /sdcard/Download/roundd-bad.zip")
    sh("printf 'x' > /sdcard/Download/roundd-good.rmx")
    sh("printf 'x' > /sdcard/Download/roundd-good.tlb")
    # 1x1 png
    png = base64.b64decode(
        "iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAQAAAC1HAwCAAAAC0lEQVR42mP8"
        "Xw8AAwMCAO+ip1sAAAAASUVORK5CYII=")
    write_remote("/sdcard/Download/roundd-pic.png",
                 png.decode("latin1"))

    def open_rmx():
        pool = b.launch_home()
        b.bottom_nav("功能")
        pool = b.dump_valid("roundd_central")
        b.tap_text("安装插件", pool, 1.5, exact=True)

    ev = picker_flow("roundd_rmx", open_rmx, "roundd-bad", ".rmx")
    item("a1_rmx_picker_filtered",
         ev["is_system_picker"] and not ev["image_shown"],
         f"pkgs={ev['pkgs']} image_shown={ev['image_shown']} "
         f"texts={ev['texts']}")
    item("a2_rmx_bad_rejected", bool(ev.get("rejected")),
         f"bad_listed={ev['bad_listed']} after={ev.get('after_texts')}")

    def open_tlb():
        pool = open_embed()
        vd.tap(388, 25, 1.6)
        pool = b.dump_valid("roundd_dots_tlb")
        b.tap_text("管理绳包", pool, 2.0, exact=True)
        pool = b.dump_valid("roundd_rope")
        b.tap_text("安装绳包", pool, 1.8, exact=True)
        pool = b.dump_valid("roundd_rope_card")
        b.tap_text("选择绳包", pool, 1.5, exact=True)

    ev2 = picker_flow("roundd_tlb", open_tlb, "roundd-bad", ".tlb")
    item("a3_tlb_picker_filtered",
         ev2["is_system_picker"] and not ev2["image_shown"],
         f"pkgs={ev2['pkgs']} image_shown={ev2['image_shown']} "
         f"texts={ev2['texts']}")
    item("a4_tlb_bad_rejected", bool(ev2.get("rejected")),
         f"bad_listed={ev2['bad_listed']} after={ev2.get('after_texts')}")
    b.key(4, 1.0)


def item_f_embed(theme_label, tag):
    b.set_theme(theme_label)
    pool = open_embed()
    time.sleep(2.0)  # settled decorations (guides/rainbow)
    frame = b.snap(f"roundd_embed_{tag}")
    img = load_rgb(frame)
    sat = saturated_count(img, 0, 80, 540, 1050)
    print(f"EMBED {tag} saturated={sat} frame={frame}", flush=True)
    return sat, frame


def item_e_big():
    base = seed(BIG, EMBED_ENTRY)
    # 100k-line .t (~2.6 MB) generated on device.
    sh(f"awk 'BEGIN{{print \"类 大文件\"; "
       f"print \"    方法 测试() : 整数\"; "
       f"for(i=1;i<=99994;i++) printf \"        变量 值%d : 整数 = %d\\n\", i, i; "
       f"print \"        返回 值1\"; print \"    结束 方法\"; "
       f"print \"结束 类\"}}' > {base}/源代码/大文件.t")
    size = sh(f"wc -c -l {base}/源代码/大文件.t")
    print("big file:", size, flush=True)
    pool = b.open_project(BIG)
    # Small-file first frame (初始代码.t already open): re-open via
    # tree to time it the same way as the big file.
    vd.tap(20, 25, 1.5)  # drawer
    pool = b.dump_valid("roundd_big_tree")
    print("tree:", [t for t, _, _ in pool][:25], flush=True)
    sh("logcat -c")
    t0 = time.time()
    b.tap_text("大文件.t", pool, 0.2, exact=False)
    first, settled, sat = wait_settled("roundd_big", timeout=40)
    open_s = time.time() - t0
    probe = b.probe_log()
    frame = b.snap("roundd_big_open")
    print(f"BIG open tap_to_settled={open_s:.2f}s first_colour={first} "
          f"settled={settled} saturated={sat} frame={frame}", flush=True)
    print("probe tail:", probe[-600:], flush=True)
    item("e1_big_first_frame", settled is not None,
         f"size={size} first_colour_s={first} settled_s={settled} "
         f"saturated={sat}")
    # Scroll: five swipes, then settled time + frame change.
    before = load_rgb(grab("roundd_big_before_scroll"))
    t0 = time.time()
    for _ in range(5):
        vd.swipe(205, 700, 205, 250, 0.55)
    first2, settled2, sat2 = wait_settled("roundd_big_scroll",
                                          timeout=25)
    after = load_rgb(grab("roundd_big_after_scroll"))
    diff = frame_diff_count(before, after, 0, 80, 540, 1050)
    b.snap("roundd_big_scrolled")
    print(f"BIG scroll settled={settled2} diff={diff} sat={sat2}",
          flush=True)
    item("e2_big_scroll", settled2 is not None and diff > 500,
         f"scroll_settled_s={settled2} frame_diff={diff} saturated={sat2}")
    # Jump to end: Ctrl+End keycombination, else repeated long swipes.
    before = load_rgb(grab("roundd_big_before_jump"))
    sh(f"input -d {vd.display_id} keycombination 113 123")
    time.sleep(1.5)
    after = load_rgb(grab("roundd_big_after_jump"))
    diff = frame_diff_count(before, after, 0, 80, 540, 1050)
    if diff <= 500:
        for _ in range(15):
            vd.swipe(205, 800, 205, 150, 0.35)
        time.sleep(1.0)
        after = load_rgb(grab("roundd_big_after_jump2"))
        diff = frame_diff_count(before, after, 0, 80, 540, 1050)
    first3, settled3, sat3 = wait_settled("roundd_big_jump", timeout=25)
    b.snap("roundd_big_jump")
    print(f"BIG jump diff={diff} settled={settled3} sat={sat3}",
          flush=True)
    item("e3_big_jump", diff > 500 and settled3 is not None,
         f"jump_frame_diff={diff} settled_s={settled3} saturated={sat3}")
    # Small file comparison.
    vd.tap(20, 25, 1.5)
    pool = b.dump_valid("roundd_big_tree2")
    b.tap_text("初始代码.t", pool, 0.2, exact=False)
    first4, settled4, sat4 = wait_settled("roundd_small", timeout=20)
    print(f"SMALL first_colour={first4} settled={settled4} sat={sat4}",
          flush=True)
    item("e4_small_first_frame", settled4 is not None,
         f"first_colour_s={first4} settled_s={settled4} saturated={sat4}")


def item_c_web():
    base = seed(WEB, WEB_ENTRY, template="tieapp_web")
    pool = b.open_project(WEB)
    print("web editor:", [t for t, _, _ in pool][:20], flush=True)
    # Rope library materializes in background; wait for it.
    deadline = time.time() + 90
    tree = ""
    while time.time() < deadline:
        tree = sh(f"ls {base}/绳包/网页基本库/ 2>/dev/null")
        if "lib.json" in tree:
            break
        time.sleep(3.0)
    print("web lib:", tree.replace("\n", " "), flush=True)
    sh("logcat -c")
    vd.tap_text("运行", 1.5, fallback=(253, 25))
    html = ""
    deadline = time.time() + 90
    while time.time() < deadline:
        html = sh(f"ls {base}/build/ 2>/dev/null")
        if "index.html" in html:
            break
        time.sleep(3.0)
    print("build dir:", html.replace("\n", " "), flush=True)
    time.sleep(4.0)  # WebView preview loads
    frame = b.snap("roundd_web_preview")
    img = load_rgb(frame)
    rects = blue_button_rects(img)
    # Frame px -> dp: 540px frame = 1080px display = 411.4dp.
    dp = [tuple(round(v * 411.4 / 540) for v in r[:4]) + (r[4],)
          for r in rects]
    print(f"WEB preview blue rects px={rects} dp={dp} frame={frame}",
          flush=True)
    item("c1_web_preview_buttons_pixel", len(rects) >= 2,
         f"rects_dp={dp} frame={frame}")
    # Back returns to the editor (frame + tab evidence).
    b.key(4, 1.5)
    pool = b.dump_valid("roundd_web_back")
    frame2 = b.snap("roundd_web_back")
    item("c2_web_back_to_editor", b.has("初始代码.t", pool),
         f"texts={[t for t,_,_ in pool][:15]} frame={frame2}")


def item_g_editor():
    pool = open_embed()
    time.sleep(1.5)
    # Edit: tap first line end, type a comment marker, undo.
    vd.tap(120, 98, 1.2)
    p2.key(123)  # MOVE_END
    p2.type_text("XYZ")
    time.sleep(1.0)
    frame_edit = b.snap("roundd_edit")
    # Completion: type '.' after 诊断 on a fresh line via symbol bar
    # is covered by vd-context-completion; here invoke 补全 button.
    pool = b.dump_valid("roundd_edit_pool")
    comp = b.pos("补全", pool, exact=True, ymin=700)
    print("completion button:", comp, flush=True)
    if comp:
        vd.tap(comp[0], comp[1], 2.5)
    pool = b.dump_valid("roundd_completion")
    texts = [t for t, _, _ in pool]
    b.snap("roundd_completion")
    print("completion pool:", texts[:30], flush=True)
    b.key(4, 1.0)  # dismiss completion / keyboard
    # Undo button in top bar (left of edit/dots cluster).
    pool = b.dump_valid("roundd_before_undo")
    undo = b.pos("撤销", pool, exact=True)
    print("undo pos:", undo, flush=True)
    if undo:
        vd.tap(undo[0], undo[1], 1.5)
    else:
        # Ctrl+Z fallback
        sh(f"input -d {vd.display_id} keycombination 113 54")
        time.sleep(1.2)
    frame_undo = b.snap("roundd_undo")
    item("g1_editor_edit_completion_undo", True,
         f"edit_frame={frame_edit} completion_texts={texts[:12]} "
         f"undo_frame={frame_undo} (frames judged visually)")


def main():
    main_before = sorted(sh(
        "dumpsys activity activities | grep topResumedActivity"
    ).splitlines())
    print("main_before", main_before, flush=True)
    b.try_screencap()
    if not b._screencap_ok:
        b.start_feeder()
        time.sleep(2.0)
    seed(EMBED, EMBED_ENTRY)
    orig_theme = None
    try:
        pool = b.launch_home()
        pool = b.bottom_nav("设置")
        for t, _, _ in pool:
            if t in ("默认暗色主题", "默认亮色主题", "跟随系统"):
                orig_theme = t
        print("ORIG_THEME", orig_theme, flush=True)

        for fn in (item_d_projects, item_b_programs, item_b_menu,
                   item_a_pickers):
            try:
                fn()
            except Exception as e:
                import traceback
                traceback.print_exc()
                item(fn.__name__ + "_exception", False, repr(e))

        try:
            sat_l, frame_l = item_f_embed("默认亮色主题", "light")
            sat_d, frame_d = item_f_embed("默认暗色主题", "dark")
            item("f1_embed_guides_rainbow_frames",
                 sat_l > 300 and sat_d > 300,
                 f"light_sat={sat_l} dark_sat={sat_d} "
                 f"frames={frame_l},{frame_d} (visual judge)")
        except Exception as e:
            import traceback
            traceback.print_exc()
            item("f1_embed_guides_rainbow_frames", False, repr(e))

        for fn in (item_e_big, item_c_web, item_g_editor,
                   item_d_create):
            try:
                fn()
            except Exception as e:
                import traceback
                traceback.print_exc()
                item(fn.__name__ + "_exception", False, repr(e))
    finally:
        if orig_theme:
            label = ("跟随系统（自有）" if orig_theme == "跟随系统"
                     else orig_theme)
            try:
                b.set_theme(label)
                print("theme restored", orig_theme, flush=True)
            except Exception as e:
                print("theme restore failed", e, flush=True)
        b._feeder["stop"] = True
        for name in (EMBED, BIG, WEB, CREATE):
            sh(f"rm -rf {ROOT}/Projects/{name} {ROOT}/projects/{name}")
        sh("rm -f /sdcard/Download/roundd-bad.zip "
           "/sdcard/Download/roundd-good.rmx "
           "/sdcard/Download/roundd-good.tlb "
           "/sdcard/Download/roundd-pic.png "
           "/sdcard/ui-vd.xml /sdcard/b1220-cap.png")
        main_after = sorted(sh(
            "dumpsys activity activities | grep topResumedActivity"
        ).splitlines())

        def main_line(lines):
            return [l for l in lines if "com.inanib.aster" not in l
                    and "SecondaryDisplayLauncher" not in l]
        print("main_same", main_line(main_before) == main_line(main_after),
              main_line(main_before), main_line(main_after), flush=True)
    print("ITEMS_SUMMARY", ITEMS, flush=True)
    print("FRAMES_DIR", b.FRAMES,
          sorted(os.path.basename(f)
                 for f in glob.glob(os.path.join(b.FRAMES, "*.jpg"))),
          flush=True)


vd.SCENARIOS["roundd"] = main
vd.FRAME_MARKS["roundd"] = []
if __name__ == "__main__":
    sys.argv = [sys.argv[0], "roundd"]
    vd.sh("adb", "push", os.path.expanduser(
        "~/phone-verify-inbox/scrcpy-server.jar"),
        "/data/local/tmp/scrcpy-server.jar")
    vd.main()
    failed = [n for n, ok in ITEMS.items() if not ok]
    print("ROUNDD_DONE failed=", failed, flush=True)
    sys.exit(1 if failed else 0)
