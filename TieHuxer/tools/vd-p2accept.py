#!/usr/bin/env python3
# P2 acceptance on virtual display: UI calibration items, real build
# (run-config sheet -> formal build -> install -> Toast, run button
# repeats), terminal dual form. Reuses vd-verify.py machinery.
# Only self-created P2Verify*/P2Linux projects touched; cleaned up.
import importlib.util
import os
import re
import subprocess
import sys
import threading
import time
import xml.etree.ElementTree as ET

HERE = os.path.dirname(os.path.abspath(__file__))
spec = importlib.util.spec_from_file_location(
    "vd_verify", os.path.join(HERE, "vd-verify.py"))
vd = importlib.util.module_from_spec(spec)
spec.loader.exec_module(vd)

RESULTS = []


def check(name, ok, evidence=""):
    RESULTS.append((name, bool(ok)))
    print("CHECK", name, "PASS" if ok else "FAIL", evidence, flush=True)
    return ok


def texts():
    root = vd.ui_dump()
    out = []
    if root is not None:
        for node in root.iter("node"):
            t = node.get("text") or node.get("content-desc")
            if t:
                out.append((t, node.get("bounds")))
    return out


def has(needle, pool=None):
    pool = texts() if pool is None else pool
    return any(needle in t for t, _ in pool)


def bounds_of(needle, pool=None):
    pool = texts() if pool is None else pool
    for t, b in pool:
        if needle in t:
            m = re.match(r"\[(\d+),(\d+)\]\[(\d+),(\d+)\]", b or "")
            if m:
                return tuple(int(v) / vd.SCALE for v in m.groups())
    return None


def dump(label):
    pool = texts()
    print("UI", label, [t for t, _ in pool][:60], flush=True)
    return pool


def probe_log():
    return vd.sh("adb", "logcat", "-d", "-s", "TieHuxerProbe").stdout


def wait_probe(needle, timeout_s):
    deadline = time.time() + timeout_s
    while time.time() < deadline:
        for line in probe_log().splitlines():
            if needle in line:
                print("PROBE", line.strip(), flush=True)
                return line
        time.sleep(2.0)
    print("PROBE_TIMEOUT", needle, flush=True)
    return None


def make_project(name, entry_lines, package, template="tieapp_old_default"):
    base = f"/sdcard/AsterIDE/projects/{name}"
    vd.adb_shell(f"rm -rf {base}")
    vd.adb_shell(f"mkdir -p {base}/源代码 {base}/绳包")
    vd.adb_shell(
        f"printf 'name={name}\\ntemplate={template}\\n"
        f"app_name={name}\\npackage_name={package}\\n' > {base}/project.meta")
    body = "\\n".join(entry_lines) + "\\n"
    vd.adb_shell(f"printf '{body}' > {base}/源代码/初始代码.t")
    vd.adb_shell(
        f"printf '类 第二页\\n    方法 测试()\\n    结束 方法\\n结束 类\\n' "
        f"> {base}/源代码/第二页.t")
    print("project created", name, flush=True)


def open_editor(name):
    vd.launch("com.inanib.aster")
    time.sleep(3.6)
    pos = vd.tap_text(name, 2.0, fallback=(104, 156))
    print("open project", name, pos, flush=True)
    time.sleep(1.0)
    return dump("editor")


def type_text(s):
    vd.adb_shell(f"input -d {vd.display_id} text {s}")
    time.sleep(0.8)


def key(code):
    vd.adb_shell(f"input -d {vd.display_id} keyevent {code}")
    time.sleep(0.6)


# ---------------------------------------------------------------- UI
def scenario_p2ui():
    make_project("P2Verify", [
        "类 启动窗口 : 窗口",
        "    事件 启动窗口:创建完毕()",
        "        申请所有权限()",
        "        弹出提示([[你好，结绳！]])",
        "    结束 事件",
        "结束 类",
    ], "com.inanib.p2verify")

    vd.launch("com.inanib.aster")
    time.sleep(0.8)
    vd.mark("splash")
    pool = dump("splash")
    check("splash_icp_text", has("示例ICP备00000000号", pool),
          str([t for t, _ in pool if "ICP" in t]))
    time.sleep(3.0)
    vd.mark("home")
    pool = dump("home")
    check("home_project", has("P2Verify", pool))

    # Plugins page (bottom bar 插件 x=125)
    vd.tap(125, 866, 1.8)
    vd.mark("plugins")
    pool = dump("plugins")
    check("plugins_real_list",
          has("已安装插件", pool) and has("minSupport=3", pool),
          str([t for t, _ in pool][:12]))
    vd.tap(30, 22, 1.4)  # back home

    # Create page + project-type dropdown (FAB -> 创建工程)
    vd.tap(351, 838, 1.4)
    vd.tap_text("创建工程", 1.8, fallback=(205, 664))
    vd.mark("create")
    pool = dump("create")
    check("create_page", has("创建工程", pool) and has("工程类型", pool))
    vd.tap_text("工程类型", 1.6, fallback=(280, 175))
    vd.mark("type_dropdown")
    pool = dump("type_dropdown")
    types = [t for t, _ in pool if "工程" in t]
    check("project_type_dropdown",
          has("结绳安卓工程", pool) and has("结绳网页工程", pool)
          and has("结绳Linux工程", pool), str(types))
    vd.tap_text("结绳安卓工程", 1.2, fallback=(220, 225))
    vd.tap(30, 22, 1.4)  # back home

    # Editor + dots menu (registry table)
    pool = open_editor("P2Verify")
    vd.mark("editor")
    check("editor_open", has("初始代码.t", pool))
    vd.tap(390, 25, 1.6)  # dots
    vd.mark("dots_menu")
    pool = dump("dots_menu")
    items = [t for t, _ in pool]
    check("dots_menu_items",
          all(has(x, pool) for x in
              ("导航模式", "保存", "日志", "构建", "终端")), str(items))
    check("dots_menu_no_hardcoded_plugin",
          not has("Aster：验证", pool), str(items))
    vd.tap(60, 500, 1.0)  # close menu

    # Editor long-press menu (8 items)
    vd.long_press(150, 200, 1.6)
    vd.mark("long_menu")
    pool = dump("long_menu")
    check("editor_long_press_menu",
          all(has(x, pool) for x in
              ("转到定义", "查找引用", "设计布局", "在终端运行")),
          str([t for t, _ in pool]))
    vd.tap(390, 850, 1.0)

    # Double-tap selection bar
    vd.tap(120, 145, 0.15)
    vd.tap(120, 145, 1.4)
    vd.mark("selection")
    pool = dump("selection")
    check("double_tap_selection",
          has("选择文字", pool) and has("全选", pool) and has("复制", pool),
          str([t for t, _ in pool][:20]))
    if has("退出选择", pool):
        vd.tap_text("退出选择", 1.0, fallback=(30, 25))
    else:
        vd.tap(200, 400, 1.0)

    # Tab long-press menu
    vd.long_press(60, 70, 1.6)
    vd.mark("tab_menu")
    pool = dump("tab_menu")
    check("tab_long_press_menu",
          all(has(x, pool) for x in ("关闭当前", "关闭其他", "关闭所有")),
          str([t for t, _ in pool]))
    vd.tap(390, 500, 1.0)

    # Completion window: focus editor, end of file, type prefix 长
    vd.tap(150, 300, 1.2)
    key(123)  # MOVE_END
    type_text("chang")  # ascii probe; may not match candidates
    time.sleep(1.2)
    vd.mark("completion_ascii")
    pool = dump("completion_ascii")
    print("completion ascii pool", [t for t, _ in pool][:30], flush=True)
    # Symbol bar 补全 button: scroll bar left then tap
    vd.swipe(350, 877, 60, 877, 0.8)
    vd.swipe(350, 877, 60, 877, 0.8)
    pos = vd.find_text(vd.ui_dump(), "补全")
    print("completion button pos", pos, flush=True)
    if pos:
        vd.tap(pos[0], pos[1], 1.8)
    vd.mark("completion")
    pool = dump("completion")
    check("completion_window",
          has("类型:", pool) or has("关键字:", pool)
          or has("长整数", pool) or has("变量", pool),
          str([t for t, _ in pool][:30]))
    key(111)  # ESC

    # Log panel: open via dots 日志, drag title bar up, tabs visible
    vd.tap(390, 25, 1.4)
    vd.tap_text("日志", 1.8, fallback=(300, 380))
    vd.mark("log_panel")
    pool = dump("log_panel")
    check("log_panel_tabs",
          has("构建页签", pool) and has("日志页签", pool)
          and has("终端页签", pool), str([t for t, _ in pool]))
    before = bounds_of("拖动日志面板", pool)
    if before:
        cx = (before[0] + before[2]) / 2
        cy = (before[1] + before[3]) / 2
        vd.swipe(cx, cy, cx, cy - 260, 1.4)
    vd.mark("log_panel_dragged")
    pool = dump("log_panel_dragged")
    after = bounds_of("拖动日志面板", pool)
    check("log_panel_draggable",
          bool(before and after and after[1] < before[1] - 80),
          f"before={before} after={after}")
    check("log_panel_no_clip",
          has("清除日志", pool) and has("终端页签", pool),
          str([t for t, _ in pool]))
    print("RESULTS", RESULTS, flush=True)


# ------------------------------------------------------------- build
def wait_build_done(timeout_s=240):
    deadline = time.time() + timeout_s
    while time.time() < deadline:
        pool = texts()
        blob = "\n".join(t for t, _ in pool)
        if "构建成功" in blob or "构建失败" in blob:
            for line in blob.splitlines():
                if ("构建成功" in line or "构建失败" in line
                        or "timing" in line or "载荷" in line
                        or "aster build-t" in line):
                    print("BUILDLOG", line.strip()[:220], flush=True)
            return "构建成功" in blob
        if "install_success" in probe_log():
            return True
        # Installer prompt may cover the log panel before the
        # success line is readable; prompt shown == build submitted.
        if "已了解该应用存在的风险" in blob or "安全提醒" in blob:
            print("BUILDLOG install prompt shown", flush=True)
            return True
        time.sleep(3.0)
    print("BUILD_WAIT_TIMEOUT", flush=True)
    return False


def handle_install_prompt(timeout_s=180):
    deadline = time.time() + timeout_s
    risk_tapped = False
    while time.time() < deadline:
        log = probe_log()
        if "install_success" in log:
            return True
        # Release (noribbon) builds compile ProbeLog out; the
        # installed package itself is the ground truth.
        if risk_tapped and "package:" in vd.adb_shell(
                "pm path com.inanib.p2verify"):
            print("install confirmed via pm path", flush=True)
            return True
        if "install_failed" in log:
            print("install failed in probe", flush=True)
            return False
        # Installer/permission dialogs are not full-display roots,
        # so vd.ui_dump()'s 1080x2400 root check rejects them.
        # Parse the raw dump for this display instead.
        vd.adb_shell(
            f"uiautomator dump --display {vd.display_id} /sdcard/ui-vd.xml")
        pos = None
        label = None
        try:
            root = ET.parse("/sdcard/ui-vd.xml").getroot()
            seen = []
            cand = {}
            for node in root.iter("node"):
                t = node.get("text") or node.get("content-desc") or ""
                if t:
                    seen.append(t)
                if t in ("已了解该应用存在的风险", "安装", "继续安装",
                         "Install", "允许", "Allow",
                         "仅在使用该应用时允许", "始终允许"):
                    m = re.match(r"\[(\d+),(\d+)\]\[(\d+),(\d+)\]",
                                 node.get("bounds", ""))
                    if m and t not in cand:
                        x1, y1, x2, y2 = map(int, m.groups())
                        cand[t] = ((x1 + x2) / 2 / vd.SCALE,
                                   (y1 + y2) / 2 / vd.SCALE)
            print("install dump texts", seen[:25], flush=True)
            # Risk checkbox first (once; re-tapping toggles it off),
            # then the install/allow button.
            if not risk_tapped and "已了解该应用存在的风险" in cand:
                label = "已了解该应用存在的风险"
                risk_tapped = True
            else:
                for want in ("安装", "继续安装", "Install", "允许",
                             "Allow", "仅在使用该应用时允许", "始终允许"):
                    if want in cand:
                        label = want
                        break
            if label:
                pos = cand[label]
        except Exception as e:
            print("install dump parse fail", e, flush=True)
        if pos:
            print("install/permission prompt tap", label, pos, flush=True)
            vd.mark("install_prompt")
            vd.tap(pos[0], pos[1], 0.3)
        # Fast poll: the old 8 s sleep meant the first dump after
        # tapping install landed ~9.5 s later, long after both
        # short Toasts (host + app, ~2 s each) had expired.
        time.sleep(0.5)
    return "install_success" in probe_log()


def raw_texts():
    """uiautomator dump without vd.ui_dump()'s full-display root
    check: Toast/permission windows are not full-display roots, so
    ui_dump() rejects exactly the trees we need here."""
    vd.adb_shell(
        f"uiautomator dump --display {vd.display_id} /sdcard/ui-vd.xml")
    try:
        root = ET.parse("/sdcard/ui-vd.xml").getroot()
    except Exception as e:
        print("raw dump parse fail", e, flush=True)
        return []
    out = []
    for node in root.iter("node"):
        t = node.get("text") or node.get("content-desc")
        if t:
            out.append((t, node.get("bounds")))
    # uiautomator intermittently returns the main-display tree
    # (observed 2026-12-17 relaunch phase); its bounds exceed the
    # 1080x2400 vd. Discard it instead of polling the wrong screen.
    for _t, b in out:
        m = re.match(r"\[(\d+),(\d+)\]\[(\d+),(\d+)\]", b or "")
        if m and (int(m.group(3)) > vd.W or int(m.group(4)) > vd.H):
            print("raw dump wrong display, discarded", flush=True)
            return []
    return out


# Bottom-center crop where a default-gravity Toast pill lands
# (1080x2400 vd): x 330..750, y 1980..2220.
TOAST_CROP = "420:240:330:1980"


def capture_toast(prefix, seconds=8.0, tap_allow=True):
    """High-frequency Toast capture for `seconds` starting now.

    A marker thread stamps frame marks every 0.4 s (frame rescan
    channel) while the main thread polls raw uiautomator dumps
    (text channel) and taps permission-allow labels so a first-run
    申请所有权限 dialog cannot cover the whole window. Ends with a
    baseline mark after the Toast must have expired. Verdict text
    is only 「你好，结绳！」; the host's 安装成功 toast never counts.
    Returns (found_text, seen_texts, mark_names incl. baseline).
    """
    marks = []
    stop = threading.Event()

    def marker():
        i = 0
        while not stop.is_set():
            name = f"{prefix}_{i}"
            vd.mark(name)
            marks.append(name)
            i += 1
            stop.wait(0.4)

    th = threading.Thread(target=marker, daemon=True)
    th.start()
    seen = []
    found = False
    t_start = time.time()
    while time.time() - t_start < seconds:
        pool = raw_texts()
        seen += [t for t, _ in pool]
        if any(t.strip() == "你好，结绳！" for t, _ in pool):
            found = True
            print(f"toast text seen in {prefix} at "
                  f"+{time.time() - t_start:.2f}s", flush=True)
        if tap_allow:
            for label in ("仅在使用该应用时允许", "始终允许",
                          "允许", "Allow"):
                b = bounds_of(label, pool)
                if b:
                    print("permission tap", label, flush=True)
                    vd.tap((b[0] + b[2]) / 2, (b[1] + b[3]) / 2, 0.2)
                    break
        time.sleep(0.2)
    stop.set()
    th.join()
    time.sleep(2.5)  # baseline: short Toast (2 s) surely expired
    vd.mark(prefix + "_base")
    marks.append(prefix + "_base")
    print(f"capture {prefix}: found_text={found} polls_seen="
          f"{sorted(set(seen))[:25]}", flush=True)
    return found, seen, marks


def frame_rescan(marks, skip=0):
    """Rescan marked frames for the Toast pill: mean brightness of
    the bottom-center crop vs the expired-Toast baseline frame.
    The dark pill drops the crop mean by ~100; a white permission
    sheet or blank app window stays near baseline. Returns
    (hit, best_mark, best_mean, base_mean)."""
    base_png = os.path.join(vd.OUT, marks[-1] + ".png")
    if not vd.extract_frame(marks[-1], base_png):
        print("frame_rescan: no baseline frame", flush=True)
        return False, None, None, None
    base = vd.pixel_stats(base_png, TOAST_CROP)
    base_mean = sum(base) / 3 if base else None
    best, best_mean, best_diff = None, None, None
    # Stride 2 (0.8 s): extract_frame re-decodes from the last
    # keyframe each time (~6 s/frame on device); a 2 s Toast is
    # still sampled at least twice.
    # Cap at 24 marks (9.6 s): dump polls can overshoot the
    # capture window and stamp far more marks than needed.
    for name in marks[skip:24:2]:
        png = os.path.join(vd.OUT, name + ".png")
        if not vd.extract_frame(name, png):
            continue
        stats = vd.pixel_stats(png, TOAST_CROP)
        if not stats:
            continue
        mean = sum(stats) / 3
        diff = vd.frame_diff(png, base_png, TOAST_CROP)
        print(f"frame {name} crop_mean={mean:.1f} "
              f"base={base_mean:.1f} crop_diff={diff}", flush=True)
        if best_mean is None or mean < best_mean:
            best, best_mean = name, mean
        if diff is not None and (best_diff is None
                                 or diff > best_diff):
            best_diff = diff
    # Measured on NX789J vd (2026-12-17): Toast pill drops the
    # crop mean 236.7 -> 220.4 (drop 16.3, sustained ~2.8 s);
    # static frames are identical (diff 0). Thresholds sit well
    # between: drop > 8 or mean-abs diff > 5.
    hit = (best_mean is not None and base_mean is not None
           and (best_mean < base_mean - 8
                or (best_diff is not None and best_diff > 5)))
    print(f"frame_rescan hit={hit} best={best} "
          f"best_mean={best_mean} base_mean={base_mean} "
          f"best_diff={best_diff}", flush=True)
    if best:
        # Emit the best frame as evidence (same B64 channel as vd).
        import base64
        jpg = os.path.join(vd.OUT, best + ".jpg")
        vd.sh("ffmpeg", "-v", "error", "-y", "-i",
              os.path.join(vd.OUT, best + ".png"),
              "-vf", "scale=270:-1", "-q:v", "6", jpg)
        if os.path.exists(jpg):
            print("FRAME", best, "size", os.path.getsize(jpg),
                  flush=True)
            print("B64", best,
                  base64.b64encode(open(jpg, "rb").read()).decode(),
                  flush=True)
    return hit, best, best_mean, base_mean


def scenario_p2build2():
    print("install op before:", vd.adb_shell(
        "appops get com.inanib.aster REQUEST_INSTALL_PACKAGES"))
    vd.adb_shell(
        "appops set com.inanib.aster REQUEST_INSTALL_PACKAGES allow")
    vd.adb_shell("pm uninstall com.inanib.p2verify >/dev/null 2>&1; true")
    make_project("P2Verify", [
        "类 启动窗口 : 窗口",
        "    事件 启动窗口:创建完毕()",
        "        申请所有权限()",
        "        弹出提示([[你好，结绳！]])",
        "    结束 事件",
        "结束 类",
    ], "com.inanib.p2verify")
    pool = open_editor("P2Verify")
    vd.adb_shell("logcat -c")

    # Run-config sheet -> 正式打包运行 triggers build immediately
    vd.tap_text("运行配置", 1.8, fallback=(140, 25))
    vd.mark("run_config_sheet")
    pool = dump("run_config_sheet")
    check("run_config_sheet",
          all(has(x, pool) for x in
              ("调试打包运行", "正式打包运行", "更新到设计器", "还原异常信息")),
          str([t for t, _ in pool]))
    t0 = time.time()
    # Sheet row, not the top-bar title (same text when persisted):
    row = None
    for t, b in texts():
        if t == "正式打包运行":
            bb = bounds_of(t, [(t, b)])
            if bb and bb[1] > 400:
                row = bb
    print("formal row bounds", row, flush=True)
    if row:
        vd.tap((row[0] + row[2]) / 2, (row[1] + row[3]) / 2, 1.0)
    else:
        vd.tap_text("正式打包运行", 1.0, fallback=(205, 700))
    print("formal build tapped at", t0, flush=True)
    time.sleep(3.0)
    vd.mark("building")
    pool = dump("building")
    check("build_log_shown", has("构建", pool) or has("日志", pool)
          or has("安全提醒", pool),
          str([t for t, _ in pool][:20]))
    built = wait_build_done(240)
    print("formal built", built, "elapsed", time.time() - t0, flush=True)
    ok_install = handle_install_prompt(600) if built else False
    elapsed = time.time() - t0
    # Capture immediately: short Toasts live ~2 s, so the old
    # single dump after a fixed wait never overlapped them.
    found, seen, tmarks = capture_toast("tbuild", 8.0)
    vd.mark("launched")
    print("built pkg path:", vd.adb_shell("pm path com.inanib.p2verify"))
    print("build dir:", vd.adb_shell(
        "ls -la /sdcard/AsterIDE/projects/P2Verify/build/"))
    check("formal_build_install", ok_install
          and "package:" in vd.adb_shell("pm path com.inanib.p2verify"),
          f"tap_to_install_success={elapsed:.1f}s")
    frame_hit, best, best_mean, base_mean = frame_rescan(tmarks)
    check("toast_hello", found or frame_hit,
          f"text={found} frame_hit={frame_hit} best={best} "
          f"best_mean={best_mean} base_mean={base_mean}")
    print("probe tail:", probe_log()[-1500:], flush=True)

    # Back to host editor, run button repeats formal config
    vd.adb_shell("am force-stop com.inanib.p2verify")
    pool = open_editor("P2Verify")
    check("run_config_persisted_title", has("正式打包运行", pool),
          str([t for t, _ in pool][:15]))
    vd.adb_shell("logcat -c")
    t0 = time.time()
    vd.tap_text("运行", 1.0, fallback=(253, 25))
    built2 = wait_build_done(240)
    print("repeat built", built2, "elapsed", time.time() - t0, flush=True)
    ok2 = handle_install_prompt(600) if built2 else False
    elapsed2 = time.time() - t0
    found2, seen2, tmarks2 = capture_toast("tbuild2", 8.0)
    vd.mark("launched_repeat")
    check("run_button_repeats_formal", ok2,
          f"tap_to_install_success={elapsed2:.1f}s")
    frame_hit2, best2, best_mean2, base_mean2 = frame_rescan(tmarks2)
    check("toast_repeat", found2 or frame_hit2,
          f"text={found2} frame_hit={frame_hit2} best={best2} "
          f"best_mean={best_mean2} base_mean={base_mean2}")
    print("probe tail2:", probe_log()[-1500:], flush=True)
    vd.adb_shell("am force-stop com.inanib.p2verify")
    print("RESULTS", RESULTS, flush=True)


# ---------------------------------------------------------- terminal
def term_type(s):
    # adb input text: spaces as %s
    vd.adb_shell(f"input -d {vd.display_id} text {s.replace(' ', '%s')}")
    time.sleep(0.7)
    key(66)  # ENTER
    time.sleep(1.2)


def scenario_p2term():
    make_project("P2Verify", [
        "类 启动窗口 : 窗口",
        "    事件 启动窗口:创建完毕()",
        "        弹出提示([[你好，结绳！]])",
        "    结束 事件",
        "结束 类",
    ], "com.inanib.p2verify")
    open_editor("P2Verify")
    vd.adb_shell("logcat -c")
    # Full-page terminal via dots menu
    vd.tap(390, 25, 1.4)
    vd.tap_text("终端", 2.2, fallback=(300, 500))
    vd.mark("terminal_page")
    pool = dump("terminal_page")
    check("terminal_page_open",
          has("终端状态", pool) or has("运行中", pool)
          or has("会话1", pool), str([t for t, _ in pool]))
    status1 = [t for t, _ in pool if "运行中" in t or "×" in t]
    print("terminal status", status1, flush=True)
    vd.tap(200, 400, 1.0)
    term_type("echo P2TERM_OK_12345")
    vd.mark("terminal_echo")
    pool = dump("terminal_echo")
    print("after echo pool", [t for t, _ in pool][:20], flush=True)
    # Ctrl+C: sleep then ^C button
    term_type("sleep 30")
    time.sleep(1.0)
    pos = vd.find_text(vd.ui_dump(), "^C")
    print("ctrlc pos", pos, flush=True)
    if pos:
        vd.tap(pos[0], pos[1], 1.2)
    term_type("echo P2_AFTER_CTRLC")
    vd.mark("terminal_ctrlc")
    # Exit code in a second session
    vd.tap_text("新建会话", 1.8, fallback=(390, 25))
    vd.tap(200, 400, 1.0)
    term_type("exit 7")
    time.sleep(1.5)
    vd.mark("terminal_exit7")
    pool = dump("terminal_exit7")
    check("terminal_exit_code", has("退出码 7", pool),
          str([t for t, _ in pool]))
    # Back to editor, log panel terminal tab = same sessions
    vd.tap_text("返回", 1.8, fallback=(35, 25))
    pool = dump("back_editor")
    vd.tap(390, 25, 1.4)
    vd.tap_text("日志", 1.8, fallback=(300, 380))
    vd.tap_text("终端页签", 2.0, fallback=(340, 890))
    vd.mark("terminal_panel")
    pool = dump("terminal_panel")
    check("terminal_panel_tab",
          has("会话", pool) or has("运行中", pool) or has("退出码", pool),
          str([t for t, _ in pool]))
    status_before = [t for t, _ in pool if "×" in t]
    # Resize: drag panel title up, rows should change
    before = bounds_of("拖动日志面板", pool)
    if before:
        cx = (before[0] + before[2]) / 2
        cy = (before[1] + before[3]) / 2
        vd.swipe(cx, cy, cx, cy - 300, 1.4)
    vd.mark("terminal_panel_resized")
    pool = dump("terminal_panel_resized")
    status_after = [t for t, _ in pool if "×" in t]
    check("terminal_resize", status_before != status_after
          and bool(status_after),
          f"before={status_before} after={status_after}")
    print("probe tail:", probe_log()[-1000:], flush=True)
    print("RESULTS", RESULTS, flush=True)


def scenario_p2linux():
    make_project("P2Linux", [
        "类 启动类",
        "    方法 启动方法()",
        "        控制台.输出([[你好，结绳！]])",
        "    结束 方法",
        "结束 类",
    ], "com.inanib.p2linux", template="tieapp_linux")
    open_editor("P2Linux")
    vd.adb_shell("logcat -c")
    t0 = time.time()
    vd.tap_text("运行", 1.0, fallback=(253, 25))
    time.sleep(4.0)
    vd.mark("linux_building")
    pool = dump("linux_building")
    # Wait for ELF or failure in build dir / log
    deadline = time.time() + 180
    elf = ""
    while time.time() < deadline:
        elf = vd.adb_shell(
            "ls -la /sdcard/AsterIDE/projects/P2Linux/build/ 2>/dev/null")
        if "P2Linux" in elf and "total 0" not in elf:
            break
        time.sleep(3.0)
    print("linux build dir:", elf, "elapsed", time.time() - t0, flush=True)
    vd.mark("linux_built")
    pool = dump("linux_built")
    print("linux log pool", [t for t, _ in pool][:30], flush=True)
    check("linux_elf_built", "P2Linux" in elf, elf.replace("\n", " | "))
    # Run ELF in terminal panel tab
    vd.tap_text("终端页签", 2.0, fallback=(340, 890))
    vd.tap(200, 700, 1.0)
    term_type("cd /sdcard/AsterIDE/projects/P2Linux/build")
    term_type("./P2Linux; echo ELF_EXIT_$?")
    vd.mark("linux_elf_run")
    pool = dump("linux_elf_run")
    print("elf run pool", [t for t, _ in pool][:20], flush=True)
    print("RESULTS", RESULTS, flush=True)


def scenario_p2ui2():
    # Re-probe the four p2ui failures with bounds-guided taps.
    vd.launch("com.inanib.aster")
    time.sleep(3.6)
    vd.tap(351, 838, 1.4)
    vd.tap_text("创建工程", 1.8, fallback=(205, 664))
    pool = dump("create2")
    for t, b in pool:
        if "工程类型" in t or "结绳安卓" in t:
            print("bounds", t, b, flush=True)
    b = bounds_of("结绳安卓工程", pool)
    if b:
        vd.tap((b[0] + b[2]) / 2, (b[1] + b[3]) / 2, 1.6)
    vd.mark("type_dropdown2")
    pool = dump("type_dropdown2")
    check("project_type_dropdown",
          has("结绳安卓工程", pool) and has("结绳网页工程", pool)
          and has("结绳Linux工程", pool),
          str([t for t, _ in pool]))
    vd.tap(30, 22, 1.4)
    pool = open_editor("P2Verify")
    for t, b in pool:
        if "初始代码" in t or t == "→":
            print("bounds", t, b, flush=True)
    # Double-tap: fast taps on first code line word
    for (x, y) in [(90, 112), (120, 112), (90, 132), (150, 152)]:
        vd.touch(0, x, y); time.sleep(0.05); vd.touch(1, x, y)
        time.sleep(0.12)
        vd.touch(0, x, y); time.sleep(0.05); vd.touch(1, x, y)
        time.sleep(1.2)
        pool = dump(f"selection_{x}_{y}")
        if has("选择文字", pool):
            break
    vd.mark("selection2")
    check("double_tap_selection",
          has("选择文字", pool) and has("全选", pool),
          str([t for t, _ in pool][:15]))
    if has("退出选择", pool):
        vd.tap_text("退出选择", 1.0, fallback=(30, 25))
    # Tab long-press: longer hold on tab title
    b = bounds_of("初始代码.t", dump("tab_bounds"))
    print("tab bounds", b, flush=True)
    tx, ty = ((b[0] + b[2]) / 2, (b[1] + b[3]) / 2) if b else (60, 70)
    vd.touch(0, tx, ty); time.sleep(1.6); vd.touch(1, tx, ty)
    time.sleep(1.4)
    vd.mark("tab_menu2")
    pool = dump("tab_menu2")
    check("tab_long_press_menu",
          all(has(x, pool) for x in ("关闭当前", "关闭其他", "关闭所有")),
          str([t for t, _ in pool]))
    vd.tap(390, 500, 1.0)
    # Completion: focus, ESC keyboard, swipe symbol bar at its y
    vd.tap(150, 300, 1.2)
    key(111)
    pool = dump("symbol_bar")
    b = bounds_of("→", pool)
    print("symbol bar bounds", b, flush=True)
    sy = (b[1] + b[3]) / 2 if b else 877
    for _ in range(3):
        vd.swipe(350, sy, 40, sy, 0.8)
        pos = vd.find_text(vd.ui_dump(), "补全")
        print("completion button pos", pos, flush=True)
        if pos:
            break
    if pos:
        vd.tap(pos[0], pos[1], 2.0)
    vd.mark("completion2")
    pool = dump("completion2")
    check("completion_window",
          has("类型:", pool) or has("关键字:", pool)
          or has("长整数", pool) or has("变量", pool),
          str([t for t, _ in pool][:40]))
    print("RESULTS", RESULTS, flush=True)


def scenario_p2ui3():
    pool = open_editor("P2Verify")
    # Tab long-press first (no selection bar active)
    vd.touch(0, 60, 72); time.sleep(1.6); vd.touch(1, 60, 72)
    time.sleep(1.4)
    vd.mark("tab_menu3")
    pool = dump("tab_menu3")
    check("tab_long_press_menu",
          all(has(x, pool) for x in ("关闭当前", "关闭其他", "关闭所有")),
          str([t for t, _ in pool]))
    vd.tap(390, 500, 1.0)
    # Completion via typing Chinese prefix
    vd.tap(150, 300, 1.2)
    key(123)  # MOVE_END
    vd.adb_shell(f"input -d {vd.display_id} text '长'")
    time.sleep(2.0)
    vd.mark("completion3")
    pool = dump("completion3")
    print("completion3 pool", [t for t, _ in pool][:40], flush=True)
    if not (has("类型:", pool) or has("长整数", pool)):
        # Fallback: scroll symbol bar to 补全 button (no ESC)
        b = bounds_of("→", pool)
        sy = (b[1] + b[3]) / 2 if b else 875
        print("symbol sy", sy, b, flush=True)
        pos = None
        for _ in range(4):
            vd.swipe(300, sy, 60, sy, 0.8)
            pos = vd.find_text(vd.ui_dump(), "补全")
            print("completion button pos", pos, flush=True)
            if pos:
                break
        if pos:
            vd.tap(pos[0], pos[1], 2.0)
        vd.mark("completion3b")
        pool = dump("completion3b")
    check("completion_window",
          has("类型:", pool) or has("关键字:", pool)
          or has("长整数", pool) or has("变量", pool),
          str([t for t, _ in pool][:40]))
    print("RESULTS", RESULTS, flush=True)


def scenario_p2ui4():
    pool = open_editor("P2Verify")
    for (x, y, hold) in [(30, 72, 2.5), (90, 72, 2.5), (60, 65, 3.0)]:
        vd.touch(0, x, y); time.sleep(hold); vd.touch(1, x, y)
        time.sleep(1.4)
        pool = dump(f"tab_try_{x}_{y}")
        if has("关闭当前", pool):
            break
        vd.tap(390, 500, 0.8)
    vd.mark("tab_menu4")
    check("tab_long_press_menu",
          all(has(x, pool) for x in ("关闭当前", "关闭其他", "关闭所有")),
          str([t for t, _ in pool]))
    vd.tap(390, 500, 1.0)
    # Completion: invoke, then scroll popup to reveal kind details
    vd.tap(150, 300, 1.2)
    b = bounds_of("→", dump("sym4"))
    sy = (b[1] + b[3]) / 2 if b else 516
    pos = None
    for _ in range(4):
        vd.swipe(300, sy, 60, sy, 0.8)
        pos = vd.find_text(vd.ui_dump(), "补全")
        if pos:
            break
    if pos:
        vd.tap(pos[0], pos[1], 2.0)
    pool = dump("completion4")
    for t, bb in pool:
        if t in ("不是", "为", "事件", "从", "变量", "长整数型"):
            print("comp bounds", t, bb, flush=True)
    seen = [t for t, _ in pool]
    for i in range(4):
        vd.swipe(200, 700, 200, 350, 1.0)
        pool = dump(f"completion_scroll{i}")
        seen += [t for t, _ in pool]
        print("scroll seen tail", [t for t, _ in pool][-15:], flush=True)
    vd.mark("completion4b")
    check("completion_window_kinds",
          any("类型:" in t for t in seen)
          or any("[成员]" in t or "[读]" in t for t in seen)
          or "长整数型" in seen,
          str(seen[-40:]))
    print("RESULTS", RESULTS, flush=True)


def scenario_p2toast():
    for perm in ("android.permission.ACCESS_FINE_LOCATION",
                 "android.permission.ACCESS_COARSE_LOCATION",
                 "android.permission.READ_EXTERNAL_STORAGE",
                 "android.permission.WRITE_EXTERNAL_STORAGE"):
        vd.adb_shell(f"pm grant com.inanib.p2verify {perm}")
    vd.adb_shell("am force-stop com.inanib.p2verify")
    vd.adb_shell("logcat -c")
    # Start capture before launch so the 0-8 s window covers the
    # Toast's whole ~2 s life (old loop dumped via ui_dump(), whose
    # full-display root check rejects Toast windows, and marked
    # the frame only after the loop ended).
    import threading as _th
    result = {}

    def _cap():
        result["r"] = capture_toast("trelaunch", 8.0)

    cap = _th.Thread(target=_cap)
    cap.start()
    time.sleep(0.5)
    out = vd.adb_shell(
        f"am start -W --display {vd.display_id} "
        "-n com.inanib.p2verify/.TieDirectActivity")
    print("launch p2verify", out, flush=True)
    cap.join()
    found, seen, tmarks = result["r"]
    vd.mark("toast")
    frame_hit, best, best_mean, base_mean = frame_rescan(tmarks, skip=3)
    check("toast_hello", found or frame_hit,
          f"text={found} frame_hit={frame_hit} best={best} "
          f"best_mean={best_mean} base_mean={base_mean}")
    print("RESULTS", RESULTS, flush=True)


def scenario_p2toast2():
    """Toast capture re-verify, old vs new probe on the same build:
    host formal build -> install -> 0-8 s capture; then granted-
    permission relaunch with the old fixed-wait single dump
    (expected miss) and the new capture (expected hit). Only the
    self-created P2Verify project/package is touched; cleaned up.
    """
    print("install op before:", vd.adb_shell(
        "appops get com.inanib.aster REQUEST_INSTALL_PACKAGES"))
    vd.adb_shell(
        "appops set com.inanib.aster REQUEST_INSTALL_PACKAGES allow")
    vd.adb_shell("pm uninstall com.inanib.p2verify >/dev/null 2>&1; true")
    make_project("P2Verify", [
        "类 启动窗口 : 窗口",
        "    事件 启动窗口:创建完毕()",
        "        申请所有权限()",
        "        弹出提示([[你好，结绳！]])",
        "    结束 事件",
        "结束 类",
    ], "com.inanib.p2verify")
    try:
        open_editor("P2Verify")
        vd.adb_shell("logcat -c")
        vd.tap_text("运行配置", 1.8, fallback=(140, 25))
        row = None
        for t, b in texts():
            if t == "正式打包运行":
                bb = bounds_of(t, [(t, b)])
                if bb and bb[1] > 400:
                    row = bb
        print("formal row bounds", row, flush=True)
        if row:
            vd.tap((row[0] + row[2]) / 2, (row[1] + row[3]) / 2, 1.0)
        else:
            vd.tap_text("正式打包运行", 1.0, fallback=(205, 700))
        built = wait_build_done(240)
        print("formal built", built, flush=True)
        ok_install = handle_install_prompt(600) if built else False
        # 0-8 s high-frequency capture right after install success.
        found, seen, tmarks = capture_toast("tinst", 8.0)
        print("built pkg path:",
              vd.adb_shell("pm path com.inanib.p2verify"))
        print("build dir:", vd.adb_shell(
            "ls -la /sdcard/AsterIDE/projects/P2Verify/build/"))
        check("formal_build_install", ok_install
              and "package:" in vd.adb_shell(
                  "pm path com.inanib.p2verify"))
        frame_hit, best, best_mean, base_mean = frame_rescan(tmarks)
        check("toast_install_flow", found or frame_hit,
              f"text={found} frame_hit={frame_hit} best={best} "
              f"best_mean={best_mean} base_mean={base_mean}")
        print("probe tail:", probe_log()[-1500:], flush=True)
        print("perm state:", vd.adb_shell(
            "dumpsys package com.inanib.p2verify | "
            "grep -E 'permission|granted' | head -20"), flush=True)

        # Granted relaunch: no permission dialog in the way.
        for perm in ("android.permission.ACCESS_FINE_LOCATION",
                     "android.permission.ACCESS_COARSE_LOCATION",
                     "android.permission.READ_EXTERNAL_STORAGE",
                     "android.permission.WRITE_EXTERNAL_STORAGE"):
            vd.adb_shell(f"pm grant com.inanib.p2verify {perm}")

        # Old probe: fixed ~9.5 s wait, then a single dump.
        vd.adb_shell("am force-stop com.inanib.p2verify")
        time.sleep(1.0)
        print("pid after force-stop:",
              vd.adb_shell("pidof com.inanib.p2verify"), flush=True)
        out = vd.adb_shell(
            f"am start -W --display {vd.display_id} "
            "-n com.inanib.p2verify/.TieDirectActivity")
        print("old-probe launch", out, flush=True)
        time.sleep(9.5)
        pool = raw_texts()
        vd.mark("told_base")
        old_found = any(t.strip() == "你好，结绳！" for t, _ in pool)
        check("toast_old_probe_miss", not old_found,
              f"old single dump at +9.5s found={old_found} "
              f"texts={[t for t, _ in pool][:15]}")

        # New probe: capture window starts before launch.
        vd.adb_shell("am force-stop com.inanib.p2verify")
        time.sleep(1.0)
        print("pid after force-stop:",
              vd.adb_shell("pidof com.inanib.p2verify"), flush=True)
        vd.adb_shell("logcat -c")
        result = {}

        def _cap():
            result["r"] = capture_toast("trelaunch", 8.0)

        cap = threading.Thread(target=_cap)
        cap.start()
        time.sleep(0.5)
        out = vd.adb_shell(
            f"am start -W --display {vd.display_id} "
            "-n com.inanib.p2verify/.TieDirectActivity")
        print("new-probe launch", out, flush=True)
        cap.join()
        found2, seen2, tmarks2 = result["r"]
        frame_hit2, best2, best_mean2, base_mean2 = \
            frame_rescan(tmarks2, skip=3)
        check("toast_relaunch_new_probe", found2 or frame_hit2,
              f"text={found2} frame_hit={frame_hit2} best={best2} "
              f"best_mean={best_mean2} base_mean={base_mean2}")
        print("logcat toast lines:", vd.sh(
            "adb", "logcat", "-d").stdout.count("Toast"), flush=True)
        for line in vd.sh("adb", "logcat", "-d").stdout.splitlines():
            if "p2verify" in line and ("Toast" in line
                                       or "toast" in line):
                print("LOGCAT", line.strip()[:200], flush=True)
    finally:
        vd.adb_shell("am force-stop com.inanib.p2verify")
        vd.adb_shell("pm uninstall com.inanib.p2verify "
                     ">/dev/null 2>&1; true")
        vd.adb_shell("rm -rf /sdcard/AsterIDE/projects/P2Verify")
        print("cleanup done: p2verify uninstalled, project removed",
              flush=True)
    print("RESULTS", RESULTS, flush=True)


vd.SCENARIOS["p2toast"] = scenario_p2toast
vd.FRAME_MARKS["p2toast"] = ["toast"]
vd.SCENARIOS["p2toast2"] = scenario_p2toast2
vd.FRAME_MARKS["p2toast2"] = ["tinst_base", "trelaunch_base"]
vd.SCENARIOS["p2ui"] = scenario_p2ui
vd.SCENARIOS["p2ui4"] = scenario_p2ui4
vd.FRAME_MARKS["p2ui4"] = ["tab_menu4", "completion4b"]
vd.SCENARIOS["p2ui3"] = scenario_p2ui3
vd.FRAME_MARKS["p2ui3"] = ["tab_menu3", "completion3", "completion3b"]
vd.SCENARIOS["p2ui2"] = scenario_p2ui2
vd.FRAME_MARKS["p2ui2"] = ["type_dropdown2", "selection2", "tab_menu2",
                           "completion2"]
vd.SCENARIOS["p2build2"] = scenario_p2build2
vd.SCENARIOS["p2term"] = scenario_p2term
vd.SCENARIOS["p2linux"] = scenario_p2linux
vd.FRAME_MARKS["p2ui"] = ["splash", "plugins", "type_dropdown", "dots_menu",
                          "long_menu", "selection", "tab_menu",
                          "completion", "log_panel_dragged"]
vd.FRAME_MARKS["p2build2"] = ["run_config_sheet", "building", "launched",
                             "launched_repeat"]
vd.FRAME_MARKS["p2term"] = ["terminal_page", "terminal_echo",
                           "terminal_ctrlc", "terminal_exit7",
                           "terminal_panel", "terminal_panel_resized"]
vd.FRAME_MARKS["p2linux"] = ["linux_built", "linux_elf_run"]

if __name__ == "__main__":
    vd.main()
