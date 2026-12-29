#!/usr/bin/env python3
# Batch 2026-12-20: 15-item acceptance on virtual display only.
# Rewritten after the first run stalled on install-prompt dumps:
#  - install verdict = TieHuxerProbe install_success/failed +
#    `pm path <pkg>` polling (pkg parameterised, was hard-coded
#    com.inanib.p2verify in vd-p2accept.handle_install_prompt);
#    uiautomator dump is auxiliary only, root bounds must fit the
#    1080x2400 virtual display or the tree is the main display
#    (1216x2688) and is discarded/retried.
#  - run detached: nohup python3 -u vd-batch1220.py \
#      > ~/vd-verify/batch1220.log 2>&1 &  then poll tail.
#  - frames: try `screencap -d <display_id>` once; else a feeder
#    thread streams h264 packets into ffmpeg (fps=3, 540x1200 jpg)
#    and snap() copies the newest frame immediately -- no batch
#    extract_frame at scenario end (that decoded thousands of
#    numbered PNGs). Frames land in ~/vd-verify/b1220frames/.
# Self-created MDBatch1220/Batch1220Old only; cleaned up, theme and
# project columns restored to the values read at start.
import glob
import importlib.util
import os
import re
import shutil
import subprocess
import threading
import time
import xml.etree.ElementTree as ET

HERE = os.path.dirname(os.path.abspath(__file__))
spec = importlib.util.spec_from_file_location(
    "vd_p2accept", os.path.join(HERE, "vd-p2accept.py"))
p2 = importlib.util.module_from_spec(spec)
spec.loader.exec_module(p2)
vd = p2.vd

FRAMES = os.path.expanduser("~/vd-verify/b1220frames")
STREAM = os.path.join(FRAMES, "stream")
os.makedirs(STREAM, exist_ok=True)
W_DP, H_DP = vd.W / vd.SCALE, vd.H / vd.SCALE  # 411.4 x 914.3

MD_ENTRY = [
    "@全局主题([[Blue]])",
    "类 启动窗口 : 窗口",
    "    事件 启动窗口:创建完毕()",
    "        申请所有权限()",
    "        弹出提示([[你好，结绳！]])",
    "        调试输出([[MDBATCH1220]])",
    "    结束 事件",
    "",
    "    @主题配置.主题类型(主题类型.MD亮主题_暗色标题栏)",
    "    @主题配置.主题色([[#2196f3]])",
    "    @主题配置.强调色([[#2196f3]])",
    "    @主题配置.按钮背景色([[#2196f3]])",
    "    变量 蓝色主题 : 主题资源 = [[Blue]]",
    "结束 类",
]
MD_PKG = "com.inanib.mdbatch1220"

ITEMS = {}


def item(n, ok, evidence):
    ITEMS[n] = (bool(ok), evidence)
    print(f"ITEM {n} {'PASS' if ok else 'FAIL'} {evidence}", flush=True)


def note(msg):
    print("NOTE", msg, flush=True)


# ---------------------------------------------------------------- dump
def _bounds(s):
    m = re.match(r"\[(-?\d+),(-?\d+)\]\[(-?\d+),(-?\d+)\]", s or "")
    return tuple(int(v) for v in m.groups()) if m else None


def dump_valid(label, tries=6):
    """Raw dump for the virtual display. Discard main-display trees
    (root bounds exceed 1080x2400) and retry. Returns list of
    (text, bounds_dp_tuple, package)."""
    for attempt in range(tries):
        # `uiautomator dump` has no --display option on this device
        # (help shows only --compressed/[file]); it dumps the
        # accessibility-focused window, which is the main display
        # while the user is active there. Tapping the virtual
        # display's status bar (harmless) moves focus to it first.
        vd.tap(205, 908, 0.35)  # nav-bar area: no app UI, any page/sheet
        vd.adb_shell(
            f"uiautomator dump --display {vd.display_id} /sdcard/ui-vd.xml")
        try:
            root = ET.parse("/sdcard/ui-vd.xml").getroot()
        except Exception as e:
            print("dump parse fail", label, e, flush=True)
            time.sleep(0.6)
            continue
        nodes = list(root.iter("node"))
        root_b = _bounds(nodes[0].get("bounds")) if nodes else None
        if root_b and (root_b[2] > vd.W or root_b[3] > vd.H):
            print(f"dump {label} main-display tree discarded "
                  f"root={root_b} attempt={attempt}", flush=True)
            time.sleep(0.6)
            continue
        pool = []
        for node in nodes:
            t = node.get("text") or node.get("content-desc") or ""
            b = _bounds(node.get("bounds"))
            if t and b:
                pool.append((t, tuple(v / vd.SCALE for v in b),
                             node.get("package") or ""))
        # Foreign vd-sized window (2026-12-21 designer run11:
        # whole HUI设置 tree, zero-bounds nodes, slipped into
        # set_theme and the dark tap never landed).  Picker and
        # install-prompt dumps legitimately show other packages.
        if pool and not any(pkg == "com.inanib.aster"
                            for _, _, pkg in pool) and \
                "picker" not in label and \
                "install" not in label:
            print(f"dump {label} foreign pool discarded "
                  f"{[t for t, _, _ in pool][:12]} "
                  f"attempt={attempt}", flush=True)
            time.sleep(0.8)
            continue
        # Intermittent stray window (observed 'slim6probe' single-text
        # tree between page transitions): not the page under test.
        if len(pool) <= 2 and label not in ("toast_poll",):
            print(f"dump {label} stray tree discarded "
                  f"{[t for t, _, _ in pool]} attempt={attempt}",
                  flush=True)
            time.sleep(0.8)
            continue
        print(f"UI {label} root={root_b} "
              f"{[(t, tuple(round(v) for v in b)) for t, b, _ in pool][:45]}",
              flush=True)
        return pool
    print("UI", label, "EMPTY after retries", flush=True)
    return []


def has(needle, pool):
    return any(needle in t for t, _, _ in pool)


def pos(needle, pool, exact=False, ymin=None, ymax=None):
    for t, b, _ in pool:
        if (t == needle if exact else needle in t):
            cy = (b[1] + b[3]) / 2
            if ymin is not None and cy < ymin:
                continue
            if ymax is not None and cy > ymax:
                continue
            return ((b[0] + b[2]) / 2, cy, b)
    return None


def tap_text(needle, pool=None, wait=1.6, exact=False, ymin=None,
             fallback=None):
    pool = dump_valid("tap_" + needle, 4) if pool is None else pool
    p = pos(needle, pool, exact, ymin=ymin)
    print("tap_text", needle, p, flush=True)
    if p:
        vd.tap(p[0], p[1], wait)
        return p
    if fallback:
        vd.tap(fallback[0], fallback[1], wait)
    return None


def key(code, wait=0.9):
    vd.adb_shell(f"input -d {vd.display_id} keyevent {code}")
    time.sleep(wait)


# --------------------------------------------------------------- frames
_screencap_ok = None
_feeder = {"proc": None, "idx": 0, "stop": False}


def try_screencap():
    global _screencap_ok
    out = vd.adb_shell(
        f"screencap -d {vd.display_id} -p /sdcard/b1220-cap.png; echo rc=$?")
    vd.sh("adb", "pull", "/sdcard/b1220-cap.png",
          os.path.join(FRAMES, "cap-test.png"))
    dims = None
    path = os.path.join(FRAMES, "cap-test.png")
    if os.path.exists(path) and os.path.getsize(path) > 24:
        with open(path, "rb") as f:
            head = f.read(24)
        if head[:8] == b"\x89PNG\r\n\x1a\n":
            dims = (int.from_bytes(head[16:20], "big"),
                    int.from_bytes(head[20:24], "big"))
    _screencap_ok = dims == (vd.W, vd.H)
    print("screencap_test", out, "dims", dims, "ok", _screencap_ok,
          flush=True)
    vd.adb_shell("rm -f /sdcard/b1220-cap.png")
    return _screencap_ok


def start_feeder():
    for f in glob.glob(os.path.join(STREAM, "*.jpg")):
        os.remove(f)
    proc = subprocess.Popen(
        ["ffmpeg", "-v", "error", "-use_wallclock_as_timestamps", "1",
         "-f", "h264", "-i", "pipe:", "-vf", "fps=3,scale=540:1200",
         "-q:v", "4", os.path.join(STREAM, "%06d.jpg")],
        stdin=subprocess.PIPE, stdout=subprocess.DEVNULL,
        stderr=open(os.path.join(FRAMES, "feeder.log"), "w"))
    _feeder["proc"] = proc

    def feed():
        idx = 0
        while not _feeder["stop"]:
            while idx < len(vd.packets):
                try:
                    proc.stdin.write(vd.packets[idx][2])
                except (BrokenPipeError, OSError):
                    return
                idx += 1
            try:
                proc.stdin.flush()
            except (BrokenPipeError, OSError):
                return
            files = sorted(glob.glob(os.path.join(STREAM, "*.jpg")))
            for old in files[:-24]:
                try:
                    os.remove(old)
                except OSError:
                    pass
            time.sleep(0.25)

    threading.Thread(target=feed, daemon=True).start()
    print("feeder started", flush=True)


def snap(name, wait=0.9):
    """Save current frame immediately; return path or None."""
    time.sleep(wait)
    dest = os.path.join(FRAMES, name + ".jpg")
    if _screencap_ok:
        vd.adb_shell(
            f"screencap -d {vd.display_id} -p /sdcard/b1220-cap.png")
        png = os.path.join(FRAMES, name + ".png")
        vd.sh("adb", "pull", "/sdcard/b1220-cap.png", png)
        vd.sh("ffmpeg", "-v", "error", "-y", "-i", png, "-vf",
              "scale=540:1200", "-q:v", "4", dest)
    else:
        files = sorted(glob.glob(os.path.join(STREAM, "*.jpg")))
        if len(files) >= 2:
            shutil.copy(files[-2], dest)
        elif files:
            shutil.copy(files[-1], dest)
    if not os.path.exists(dest):
        print("SNAP", name, "MISSING", flush=True)
        return None
    top = vd.pixel_stats(dest, "540:40:0:0")
    bottom = vd.pixel_stats(dest, "540:40:0:1160")
    mid = vd.pixel_stats(dest, "540:200:0:500")
    print(f"SNAP {name} size={os.path.getsize(dest)} top={top} "
          f"mid={mid} bottom={bottom}", flush=True)
    return dest


def row_profile(jpg, y0, y1):
    """Mean gray per row (540-wide frame) between y0..y1."""
    raw = subprocess.run(
        ["ffmpeg", "-v", "error", "-i", jpg, "-vf",
         f"crop=540:{y1 - y0}:0:{y0},format=gray", "-f", "rawvideo", "-"],
        capture_output=True).stdout
    rows = []
    for i in range(y1 - y0):
        seg = raw[i * 540:(i + 1) * 540]
        if len(seg) == 540:
            rows.append(round(sum(seg) / 540, 1))
    return rows


# ------------------------------------------------------------- install
def probe_log():
    return vd.sh("adb", "logcat", "-d", "-s", "TieHuxerProbe").stdout


def handle_install(pkg, timeout_s=300):
    """Probe log + pm path are the verdict; dump only finds buttons,
    and only inside the virtual display bounds."""
    deadline = time.time() + timeout_s
    risk_tapped = False
    while time.time() < deadline:
        log = probe_log()
        if "install_success" in log:
            print("install probe success", flush=True)
            return True
        if "install_failed" in log:
            print("install probe failed", flush=True)
            return False
        if "package:" in vd.adb_shell(f"pm path {pkg}"):
            print("install confirmed via pm path", pkg, flush=True)
            return True
        pool = dump_valid("install_prompt", 2)
        cand = {}
        for t, b, _ in pool:
            if t in ("已了解该应用存在的风险", "安装", "继续安装",
                     "Install", "允许", "Allow", "仅在使用该应用时允许",
                     "始终允许") and b[2] <= W_DP + 2 and b[3] <= H_DP + 2:
                cand.setdefault(t, ((b[0] + b[2]) / 2, (b[1] + b[3]) / 2))
        label = None
        if not risk_tapped and "已了解该应用存在的风险" in cand:
            label = "已了解该应用存在的风险"
            risk_tapped = True
        else:
            for want in ("安装", "继续安装", "Install", "允许", "Allow",
                         "仅在使用该应用时允许", "始终允许"):
                if want in cand:
                    label = want
                    break
        if label:
            print("install prompt tap", label, cand[label], flush=True)
            vd.tap(cand[label][0], cand[label][1], 0.4)
        time.sleep(0.8)
    return "package:" in vd.adb_shell(f"pm path {pkg}")


def wait_build(timeout_s=300):
    deadline = time.time() + timeout_s
    while time.time() < deadline:
        log = probe_log()
        if "install_success" in log or "install_failed" in log:
            return True
        pool = dump_valid("build_wait", 2)
        blob = "\n".join(t for t, _, _ in pool)
        if "构建成功" in blob:
            return True
        if "构建失败" in blob:
            for line in blob.splitlines():
                if "构建失败" in line or "error" in line.lower():
                    print("BUILDLOG", line[:220], flush=True)
            return False
        if "已了解该应用存在的风险" in blob or "安全提醒" in blob:
            print("build submitted, install prompt shown", flush=True)
            return True
        time.sleep(2.5)
    print("BUILD_WAIT_TIMEOUT", flush=True)
    return False


def capture_toast(prefix, seconds=9.0):
    """Dump-text poll + immediate feeder-frame copies (no batch
    extract). Returns (found_text, best_crop_mean, base_mean)."""
    seen, found, frames = [], False, []
    t0 = time.time()
    last_snap = 0.0
    while time.time() - t0 < seconds:
        pool = dump_valid("toast_poll", 1)
        seen += [t for t, _, _ in pool]
        if any(t.strip() == "你好，结绳！" for t, _, _ in pool):
            found = True
            print(f"toast text seen +{time.time() - t0:.2f}s", flush=True)
        for label in ("仅在使用该应用时允许", "始终允许", "允许", "Allow"):
            p = pos(label, pool, exact=True)
            if p:
                print("permission tap", label, flush=True)
                vd.tap(p[0], p[1], 0.3)
                break
        if time.time() - last_snap > 0.7:
            last_snap = time.time()
            f = snap(f"{prefix}_{len(frames)}", wait=0.05)
            if f:
                frames.append(f)
        time.sleep(0.15)
    time.sleep(2.6)
    base = snap(prefix + "_base", wait=0.05)
    crop = "210:120:165:990"  # toast pill area at 540x1200
    base_mean = None
    if base:
        s = vd.pixel_stats(base, crop)
        base_mean = sum(s) / 3 if s else None
    best = None
    for f in frames:
        s = vd.pixel_stats(f, crop)
        if s:
            mean = sum(s) / 3
            print("toast frame", os.path.basename(f), round(mean, 1),
                  "base", base_mean, flush=True)
            best = mean if best is None else min(best, mean)
    print(f"capture {prefix} found={found} seen={sorted(set(seen))[:20]}",
          flush=True)
    return found, best, base_mean


# ---------------------------------------------------------- navigation
def launch_home(force=False):
    # No force-stop: repeatedly killing/relaunching lost the vd
    # task to the secondary launcher. Bring the task forward and
    # verify the home pool; retry the start if dump stays stray.
    for attempt in range(3):
        if force and attempt == 0:
            vd.adb_shell("am force-stop com.inanib.aster")
            time.sleep(0.8)
        out = vd.adb_shell(
            f"am start -W --display {vd.display_id} "
            "-n com.inanib.aster/.MainActivity")
        print("launch_home", attempt, out.splitlines()[-3:], flush=True)
        time.sleep(3.2)
        pool = dump_valid("home", 4)
        # Home only: search box + bottom nav. Sub-pages also carry
        # a 项目 back label, which fooled the looser check.
        if has("搜索", pool) and pos("功能", pool, exact=True, ymin=820):
            return pool
        # Maybe on a sub-page: back toward home, then retry start.
        key(4, 1.0)
    return pool


NAV_FALLBACK = {"功能": (28, 860), "文档": (76, 860), "插件": (125, 860),
                "设置": (173, 860), "登录": (225, 860)}


def bottom_nav(label):
    pool = dump_valid("nav_" + label, 4)
    p = pos(label, pool, exact=True, ymin=820)
    if not p:  # sub-pages (plugin/settings/editor) have no bottom nav
        pool = launch_home()
        p = pos(label, pool, exact=True, ymin=820)
    print("bottom_nav", label, p, flush=True)
    if p:
        vd.tap(p[0], p[1], 1.8)
    elif label in NAV_FALLBACK:
        vd.tap(*NAV_FALLBACK[label], 1.8)
    return dump_valid("page_" + label)


def open_project(name):
    pool = []
    for attempt in range(3):
        pool = launch_home()
        if has(name, pool):
            break
        print("open_project relaunch", name, attempt, flush=True)
        time.sleep(1.5)
    tap_text(name, pool, 2.6, exact=False)
    return dump_valid("editor")


def set_theme(label):
    """label: 默认暗色主题 / 默认亮色主题 / 跟随系统（自有）"""
    val = []
    for attempt in range(3):
        launch_home()
        pool = bottom_nav("设置")
        tap_text("软件主题", pool, 1.6, exact=False)
        pool = dump_valid("theme_sheet")
        tapped = tap_text(label, pool, 1.6, exact=True)
        pool = dump_valid("settings_after_theme")
        val = [t for t, _, _ in pool if t in
               ("默认暗色主题", "默认亮色主题", "跟随系统")]
        print("theme set to", label, "value now", val,
              "attempt", attempt, flush=True)
        # Sheet closed + single settings value == label: landed.
        # (run11: foreign pool, tap missed, value stayed light.)
        if tapped and val == [label.replace("（自有）", "")]:
            break
        time.sleep(1.0)
    return val


def set_columns(cols):
    launch_home()
    pool = bottom_nav("设置")
    tap_text("项目展示列数", pool, 1.6, exact=False)
    pool = dump_valid("columns_sheet")
    tap_text(f"{cols}列", pool, 1.6, exact=True)
    print("columns set", cols, flush=True)


def picker_check(tag, opener):
    """opener() taps the entry; verify a system picker appears on
    the virtual display, then cancel with back. Returns evidence."""
    main_before = vd.adb_shell(
        "dumpsys activity activities | grep -m1 topResumedActivity")
    opener()
    time.sleep(2.2)
    pool = dump_valid(tag + "_picker", 4)
    pkgs = sorted({pkg for _, _, pkg in pool})
    texts = [t for t, _, _ in pool]
    snap(tag + "_picker")
    main_mid = vd.adb_shell(
        "dumpsys activity activities | grep -m1 topResumedActivity")
    is_picker = any("documentsui" in p or "file" in p.lower()
                    for p in pkgs) or any(
        w in " ".join(texts) for w in ("最近", "下载", "内部存储", "打开"))
    print(f"PICKER {tag} pkgs={pkgs} texts={texts[:15]} "
          f"main_before={main_before} main_mid={main_mid}", flush=True)
    key(4, 1.2)  # cancel on virtual display
    pool2 = dump_valid(tag + "_after_cancel", 4)
    main_after = vd.adb_shell(
        "dumpsys activity activities | grep -m1 topResumedActivity")
    print(f"PICKER {tag} after_cancel texts="
          f"{[t for t, _, _ in pool2][:12]} main_after={main_after}",
          flush=True)
    return is_picker, pkgs, texts[:8], main_before == main_after


# ---------------------------------------------------------------- sweep
def sweep(theme):
    """theme: 'light' or 'dark'. Collects evidence for items
    1,2,3,4,5,6,7,11,12,14 (+13b rope picker on light only)."""
    ev = {}
    # Home (item 9 evidence both themes)
    pool = launch_home()
    snap(f"home_{theme}")
    pool = dump_valid("home_times")
    times = [(t, tuple(round(v) for v in b)) for t, b, _ in pool
             if re.search(r"(秒前|分钟前|小时前|天前|周前|月前|年前|刚刚)", t)]
    ev["home_times"] = times
    print("HOME_TIMES", theme, times, flush=True)

    # Plugin page (item 2)
    pool = bottom_nav("插件")
    snap(f"plugin_{theme}")
    overflow = [(t, tuple(round(v) for v in b)) for t, b, _ in pool
                if (b[2] > W_DP + 1 or b[0] < -1) and t != "DEBUG"]
    buttons = [(t, tuple(round(v) for v in b)) for t, b, _ in pool
               if t in ("停用", "卸载", "启用", "禁用", "安装插件", "设置")]
    ev["plugin_overflow"] = overflow
    ev["plugin_buttons"] = buttons
    print("PLUGIN", theme, "buttons", buttons, "overflow", overflow,
          flush=True)
    vd.swipe(205, 700, 205, 300, 1.2)
    pool = dump_valid("plugin_scroll")
    snap(f"plugin2_{theme}")
    overflow2 = [(t, tuple(round(v) for v in b)) for t, b, _ in pool
                 if b[2] > W_DP + 1 and t != "DEBUG"]
    ev["plugin_overflow2"] = overflow2
    print("PLUGIN2", theme, "overflow", overflow2,
          [t for t, _, _ in pool][:20], flush=True)

    # Settings -> 项目管理器 group (item 3)
    pool = bottom_nav("设置")
    for _ in range(4):
        if has("结绳中文系列项目管理器", pool):
            break
        vd.swipe(205, 720, 205, 320, 1.1)
        pool = dump_valid("settings_scroll")
    snap(f"settings_{theme}")
    desc = [(t, tuple(round(v) for v in b)) for t, b, _ in pool
            if "项目管理器" in t and len(t) > 12]
    ev["settings_desc"] = desc
    print("SETTINGS_DESC", theme, desc, flush=True)

    # Editor (items 1, 14)
    pool = open_project("MDBatch1220")
    ev["editor_open"] = has("初始代码.t", pool)
    snap(f"editor_{theme}")
    sym = {}
    for label in ("Tab", "(", ")", ".", ",", "=", "补全"):
        p = pos(label, pool, exact=True, ymin=760)
        if p:
            sym[label] = tuple(round(v) for v in p[2])
    ev["symbol"] = sym
    print("SYMBOL", theme, sym, flush=True)

    # Dots menu (item 6) + submenu back arrow (item 7)
    vd.tap(388, 25, 1.6)
    pool = dump_valid("dots")
    snap(f"dots_{theme}")
    ev["dots"] = [t for t, _, _ in pool]
    print("DOTS", theme, ev["dots"], flush=True)
    tap_text("项目操作", pool, 1.6, exact=True)
    pool = dump_valid("submenu")
    snap(f"submenu_{theme}")
    ev["submenu"] = [(t, tuple(round(v) for v in b)) for t, b, _ in pool]
    print("SUBMENU", theme, ev["submenu"], flush=True)
    key(4, 1.0)
    pool = dump_valid("after_submenu_back")
    if has("管理绳包", pool):  # back only closed submenu; close menu
        vd.tap(60, 500, 1.0)

    # Long-press menu at two rows (item 4)
    for tag, y in (("upper", 330), ("lower", 730)):
        vd.long_press(180, y, 1.6)
        pool = dump_valid("longpress_" + tag)
        snap(f"long_{tag}_{theme}")
        menu = [(t, tuple(round(v) for v in b)) for t, b, _ in pool
                if t in ("转到定义", "查找符号", "代码重构", "查找引用",
                         "重命名", "代码生成", "设计布局", "添加事件/方法",
                         "在终端运行")]
        ev["long_" + tag] = menu
        print("LONGPRESS", theme, tag, "touch_y", y, menu, flush=True)
        vd.tap(390, 200 if tag == "lower" else 820, 1.0)

    # Rope page via dots -> 管理绳包 (item 5, picker 13b light)
    vd.tap(388, 25, 1.6)
    pool = dump_valid("dots2")
    tap_text("管理绳包", pool, 2.0, exact=True)
    pool = dump_valid("rope")
    snap(f"rope_{theme}")
    rope_btns = [(t, tuple(round(v) for v in b)) for t, b, _ in pool
                 if t in ("制作绳包", "安装绳包", "选择绳包", "刷新", "关闭")]
    ev["rope_buttons"] = rope_btns
    ev["rope_overflow"] = [(t, tuple(round(v) for v in b))
                           for t, b, _ in pool
                           if b[2] > W_DP + 1 and t != "DEBUG"]
    print("ROPE", theme, rope_btns, "overflow", ev["rope_overflow"],
          flush=True)
    if theme == "light":
        tap_text("安装绳包", pool, 1.8, exact=True)
        pool = dump_valid("rope_install_card")
        snap("rope_install_light")
        print("ROPE_INSTALL_CARD", [t for t, _, _ in pool][:20],
              flush=True)

        def open_rope_picker():
            tap_text("选择绳包", pool, 1.0, exact=True)
        ev["picker_rope"] = picker_check("rope", open_rope_picker)
        pool = dump_valid("rope_after_picker")
        tap_text("关闭", pool, 1.0, exact=True)
    key(4, 1.2)  # back to editor
    pool = dump_valid("editor_back")
    ev["back_to_editor"] = has("初始代码.t", pool)

    # Panel + terminal (item 12) + notification popup (item 11)
    vd.tap(388, 25, 1.6)
    pool = dump_valid("dots3")
    tap_text("面板", pool, 2.0, exact=True)
    pool = dump_valid("panel")
    tabs = [(t, tuple(round(v) for v in b)) for t, b, _ in pool
            if t in ("构建页签", "日志页签", "终端页签", "构建", "日志", "终端")]
    print("PANEL_TABS", theme, tabs, flush=True)
    tap_text("终端页签", pool, 2.2, exact=True, fallback=None) or \
        tap_text("终端", pool, 2.2, exact=True, ymin=700)
    pool = dump_valid("terminal")
    term_frame = snap(f"terminal_{theme}")
    ev["terminal_texts"] = [t for t, _, _ in pool][-20:]
    if term_frame:
        prof = row_profile(term_frame, 900, 1200)
        ev["term_profile"] = prof
        print("TERM_PROFILE", theme, prof, flush=True)
    # Notification: dots -> 保存 while panel open
    vd.tap(388, 25, 1.6)
    pool = dump_valid("dots4")
    tap_text("保存", pool, 1.8, exact=True)
    pool = dump_valid("notification")
    snap(f"notify_{theme}")
    notif = [(t, tuple(round(v) for v in b)) for t, b, _ in pool
             if "已保存" in t or t == "关闭通知"]
    tab_bounds = [(t, tuple(round(v) for v in b)) for t, b, _ in pool
                  if t in ("构建页签", "日志页签", "终端页签")]
    ev["notification"] = notif
    ev["panel_tabs"] = tab_bounds
    print("NOTIFY", theme, notif, "tabs", tab_bounds, flush=True)
    return ev


def main():
    vd.adb_shell("appops set com.inanib.aster REQUEST_INSTALL_PACKAGES allow")
    vd.adb_shell(f"pm uninstall {MD_PKG} >/dev/null 2>&1; true")
    main_before = sorted(vd.adb_shell(
        "dumpsys activity activities | grep topResumedActivity"
    ).splitlines())
    print("main_before", main_before, flush=True)
    try_screencap()
    if not _screencap_ok:
        start_feeder()
        time.sleep(2.0)
    p2.make_project("MDBatch1220", MD_ENTRY, MD_PKG,
                    template="tieapp_old_md")
    p2.make_project("Batch1220Old", MD_ENTRY, "com.inanib.batch1220old",
                    template="tieapp_old_md")
    # Old modify time for item 9 (badge must not wander with the
    # time-string length).
    vd.adb_shell("touch -t 202501010800 /sdcard/AsterIDE/projects/Batch1220Old")
    orig_theme, orig_cols = None, None
    try:
        # Record original settings + item 8 + item 7 (settings side)
        pool = launch_home()
        snap("home_orig")
        pool = bottom_nav("设置")
        snap("settings_orig")
        for _ in range(6):
            for t, b, _ in pool:
                if t in ("默认暗色主题", "默认亮色主题", "跟随系统"):
                    orig_theme = t
                if t in ("1", "2", "3", "4") and b[0] > 300:
                    orig_cols = int(t)
            if orig_theme and orig_cols:
                break
            time.sleep(1.0)
            pool = dump_valid("settings_orig_retry")
        if os.environ.get("B1220_ORIG_COLS"):
            orig_cols = int(os.environ["B1220_ORIG_COLS"])
        print("ORIG_SETTINGS theme", orig_theme, "cols", orig_cols,
              flush=True)
        for _ in range(4):
            if has("结绳中文系列项目管理器", pool):
                break
            vd.swipe(205, 720, 205, 320, 1.1)
            pool = dump_valid("settings_scroll0")
        tap_text("结绳中文系列项目管理器", pool, 2.0, exact=False)
        pool = dump_valid("plugin_settings")
        snap("plugin_settings_orig")
        item(8, has("插件开发模式", pool) and not has("初始代码.t", pool),
             f"texts={[t for t, _, _ in pool][:15]}")
        key(4, 1.2)
        pool = dump_valid("settings_back")
        # Secondary page back arrow (settings -> 编辑器)
        for _ in range(3):
            if pos("编辑器", pool, exact=True):
                break
            vd.swipe(205, 320, 205, 720, 1.1)
            pool = dump_valid("settings_scrollup")
        tap_text("编辑器", pool, 1.8, exact=True)
        pool = dump_valid("editor_settings")
        snap("editor_settings_orig")
        print("EDITOR_SETTINGS", [t for t, _, _ in pool][:15], flush=True)
        key(4, 1.2)

        # Light sweep, then dark sweep
        set_theme("默认亮色主题")
        ev_l = sweep("light")
        set_theme("默认暗色主题")
        ev_d = sweep("dark")

        # Item verdicts from both sweeps (frames judged separately)
        def both(key_name):
            return ev_l.get(key_name), ev_d.get(key_name)
        item(1, ev_l["editor_open"] and ev_d["editor_open"],
             "editor frames editor_light/editor_dark top/bottom stats "
             "in SNAP lines")
        ov = (ev_l["plugin_overflow"] + ev_l["plugin_overflow2"] +
              ev_d["plugin_overflow"] + ev_d["plugin_overflow2"])
        item(2, not ov, f"overflow={ov} buttons L={ev_l['plugin_buttons']} "
                        f"D={ev_d['plugin_buttons']}")
        item(3, bool(ev_l["settings_desc"] and ev_d["settings_desc"]),
             f"desc L={ev_l['settings_desc']} D={ev_d['settings_desc']}")
        def long_ok(ev):
            up, lo = ev["long_upper"], ev["long_lower"]
            if not up or not lo:
                return False
            if any(t == "在终端运行" for t, _ in up + lo):
                return False
            up_top = min(b[1] for _, b in up)
            lo_top = min(b[1] for _, b in lo)
            lo_bot = max(b[3] for _, b in lo)
            return lo_top > up_top and lo_bot <= H_DP + 1
        item(4, long_ok(ev_l) and long_ok(ev_d),
             f"L up={ev_l['long_upper']} lo={ev_l['long_lower']} "
             f"D up={ev_d['long_upper']} lo={ev_d['long_lower']}")
        item(5, bool(ev_l["rope_buttons"] and ev_d["rope_buttons"]) and
             not ev_l["rope_overflow"] and not ev_d["rope_overflow"],
             f"L={ev_l['rope_buttons']} D={ev_d['rope_buttons']}")
        def dots_ok(ev):
            texts = ev["dots"]
            return ("面板" in texts and "管理绳包" in texts and
                    "安装绳包" not in texts and
                    not any(t in texts for t in ("日志", "构建", "终端")))
        item(6, dots_ok(ev_l) and dots_ok(ev_d),
             f"L={ev_l['dots']} D={ev_d['dots']}")
        item(7, bool(ev_l["submenu"] and ev_d["submenu"]),
             f"submenu L={ev_l['submenu'][:3]} D={ev_d['submenu'][:3]} "
             "frames submenu_*/editor_settings_orig")
        item(9, bool(ev_l["home_times"] or ev_d["home_times"]),
             f"times L={ev_l['home_times']} D={ev_d['home_times']}")
        def notify_ok(ev):
            if not ev["notification"] or not ev["panel_tabs"]:
                return False
            notif_bot = max(b[3] for _, b in ev["notification"])
            tab_top = min(b[1] for _, b in ev["panel_tabs"])
            notif_h = max(b[3] - b[1] for _, b in ev["notification"])
            return notif_bot <= tab_top + 2 and notif_h <= 60
        item(11, notify_ok(ev_l) and notify_ok(ev_d),
             f"L={ev_l['notification']} tabs={ev_l['panel_tabs']} "
             f"D={ev_d['notification']} tabs={ev_d['panel_tabs']}")
        item(12, bool(ev_l.get("term_profile") and ev_d.get("term_profile")),
             "TERM_PROFILE rows in log; frames terminal_light/dark")
        def sym_ok(ev):
            s = ev["symbol"]
            return "Tab" in s and "(" in s and \
                s["Tab"][0] <= 4 and abs(s["Tab"][1] - s["("][1]) <= 4
        item(14, sym_ok(ev_l) and sym_ok(ev_d),
             f"L={ev_l['symbol']} D={ev_d['symbol']}")

        # Item 13a/13c central menu pickers (13b rope in light sweep)
        pool = launch_home()
        bottom_nav("功能")
        pool = dump_valid("central")
        snap("central")
        print("CENTRAL", [t for t, _, _ in pool], flush=True)

        def open_install_plugin():
            tap_text("安装插件", pool, 1.0, exact=True)
        pk_a = picker_check("install_plugin", open_install_plugin)
        pool = dump_valid("after_picker_a")
        if not has("导入工程", pool):
            launch_home()
            bottom_nav("功能")
            pool = dump_valid("central2")

        def open_import():
            tap_text("导入工程", pool, 1.0, exact=True)
        pk_c = picker_check("import_project", open_import)
        pk_b = ev_l.get("picker_rope")
        item(13, bool(pk_a[0] and pk_c[0] and pk_b and pk_b[0]),
             f"install_plugin={pk_a} rope={pk_b} import={pk_c}")

        # Item 10 columns 3/4, then restore
        col_ev = {}
        for cols in (3, 4):
            set_columns(cols)
            pool = launch_home(force=True)  # columns apply at startup
            snap(f"home_cols{cols}")
            names = [(t, tuple(round(v) for v in b)) for t, b, _ in pool
                     if t in ("MDBatch1220", "Batch1220Old", "我的应用",
                              "我的插件", "我的网页")]
            col_ev[cols] = names
            print(f"COLS {cols} names={names}", flush=True)
        if orig_cols:
            set_columns(orig_cols)
            pool = launch_home(force=True)
            snap("home_cols_restored")
            print("COLS restored", orig_cols, flush=True)
        item(10, bool(col_ev.get(3) and col_ev.get(4)),
             f"cols3={col_ev.get(3)} cols4={col_ev.get(4)} "
             f"orig={orig_cols}")

        # Restore theme
        if orig_theme:
            label = "跟随系统（自有）" if orig_theme == "跟随系统" \
                else orig_theme
            set_theme(label)
            print("theme restored", orig_theme, flush=True)

        # Item 15 MD debug build -> install -> toast -> log
        if os.environ.get("B1220_SKIP_MD"):
            print("ITEM 15 skipped in targeted rerun (passed prior run)",
                  flush=True)
            return
        pool = open_project("MDBatch1220")
        vd.adb_shell("logcat -c")
        tap_text("运行配置", pool, 1.8, exact=False, fallback=(140, 25))
        pool = dump_valid("run_config")
        row = pos("调试打包运行", pool, exact=True, ymin=400)
        print("debug row", row, flush=True)
        if row:
            vd.tap(row[0], row[1], 1.0)
        else:
            tap_text("调试打包运行", pool, 1.0, exact=True,
                     fallback=(205, 650))
        built = wait_build(300)
        snap("md_build")
        ok_install = handle_install(MD_PKG, 300) if built else False
        found, best, base = capture_toast("b1220toast", 9.0)
        snap("md_launched")
        pm = vd.adb_shell(f"pm path {MD_PKG}")
        print("pm path", pm, flush=True)
        app_log = vd.adb_shell(
            "grep -h MDBATCH1220 /sdcard/AsterIDE/logs/app-*.log "
            "/sdcard/AsterIDE/.asteride/app-*.log 2>/dev/null | tail -3")
        print("app log MDBATCH1220:", app_log, flush=True)
        vd.adb_shell(f"am force-stop {MD_PKG}")
        # Log page in host
        pool = open_project("MDBatch1220")
        vd.tap(388, 25, 1.6)
        pool = dump_valid("dots_log")
        tap_text("面板", pool, 2.0, exact=True)
        pool = dump_valid("panel_log")
        tap_text("日志页签", pool, 2.0, exact=True) or \
            tap_text("日志", pool, 2.0, exact=True, ymin=700)
        pool = dump_valid("log_page")
        snap("log_page")
        log_page_hit = has("MDBATCH1220", pool)
        print("LOG_PAGE hit", log_page_hit,
              [t for t, _, _ in pool][-15:], flush=True)
        toast_hit = found or (best is not None and base is not None
                              and best < base - 8)
        item(15, bool(built and ok_install and "package:" in pm
                      and toast_hit
                      and ("MDBATCH1220" in app_log or log_page_hit)),
             f"built={built} install={ok_install} pm={bool(pm)} "
             f"toast_text={found} toast_best={best} base={base} "
             f"app_log={'MDBATCH1220' in app_log} log_page={log_page_hit}")
    finally:
        _feeder["stop"] = True
        vd.adb_shell(f"am force-stop {MD_PKG}")
        vd.adb_shell(f"pm uninstall {MD_PKG} >/dev/null 2>&1; true")
        vd.adb_shell("rm -rf /sdcard/AsterIDE/projects/MDBatch1220 "
                     "/sdcard/AsterIDE/projects/Batch1220Old "
                     "/sdcard/ui-vd.xml /sdcard/b1220-cap.png")
        main_after = sorted(vd.adb_shell(
            "dumpsys activity activities | grep topResumedActivity"
        ).splitlines())
        print("main_after_scenario", main_after, flush=True)
        # Main-display line = the one that is not our app / not the
        # secondary-display launcher of the virtual display.
        def main_line(lines):
            return [l for l in lines if "com.inanib.aster" not in l
                    and "SecondaryDisplayLauncher" not in l]
        print("main_same", main_line(main_before) == main_line(main_after),
              main_line(main_before), main_line(main_after), flush=True)
    print("ITEMS_SUMMARY", {k: v[0] for k, v in sorted(ITEMS.items())},
          flush=True)
    print("FRAMES_DIR", FRAMES,
          sorted(os.path.basename(f)
                 for f in glob.glob(os.path.join(FRAMES, "*.jpg"))),
          flush=True)


vd.SCENARIOS["batch1220"] = main
vd.FRAME_MARKS["batch1220"] = []  # frames saved immediately by snap()
if __name__ == "__main__":
    import sys
    sys.argv = [sys.argv[0], "batch1220"]
    vd.sh("adb", "push", os.path.expanduser(
        "~/phone-verify-inbox/scrcpy-server.jar"),
        "/data/local/tmp/scrcpy-server.jar")
    vd.main()
    failed = [n for n, (ok, _) in ITEMS.items() if not ok]
    print("BATCH1220_DONE failed=", failed, flush=True)
    sys.exit(1 if failed else 0)
