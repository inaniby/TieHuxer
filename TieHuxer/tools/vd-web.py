#!/usr/bin/env python3
# Webpage project verify (2026-12-18): UI create 结绳网页工程
# WebVerify -> open -> 绳包/网页基本库 materialize -> 运行 build
# build/index.html -> WebView preview two buttons 测试/测试2.
# If UI create is blocked, record it, then seed the identical
# project on disk (self-created only) to verify the rest.
import base64
import importlib.util
import os
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
spec = importlib.util.spec_from_file_location(
    "vd_p2accept", os.path.join(HERE, "vd-p2accept.py"))
p2 = importlib.util.module_from_spec(spec)
spec.loader.exec_module(p2)
vd = p2.vd
check, has, dump = p2.check, p2.has, p2.dump

NAME = "WebVerify"
BASE = f"/sdcard/AsterIDE/projects/{NAME}"

ENTRY = (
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


def write_remote(path, text):
    b64 = base64.b64encode(text.encode()).decode()
    vd.adb_shell(f"mkdir -p {os.path.dirname(path)}")
    vd.adb_shell(f"echo {b64} | base64 -d > {path}")


def seed_project():
    vd.adb_shell(f"rm -rf {BASE}")
    vd.adb_shell(f"mkdir -p {BASE}/源代码 {BASE}/绳包")
    write_remote(f"{BASE}/project.meta",
                 f"name={NAME}\ntemplate=tieapp_web\n"
                 "project_type=tiecode.web\n"
                 f"app_name={NAME}\npackage_name=com.inanib.webverify\n")
    write_remote(f"{BASE}/源代码/初始代码.t", ENTRY)
    write_remote(f"{BASE}/.gitignore",
                 ".cache\n.tiecode\n/build\n/绳包/网页基本库\n")
    print("seeded fallback project", flush=True)


def exact_pos(text):
    return vd.find_text(vd.ui_dump(), text)


def frame_stats(tag):
    png = os.path.join(vd.OUT, tag + ".png")
    if not vd.extract_frame(tag, png):
        print("PIX", tag, "NO_FRAME", flush=True)
        return
    raw = subprocess.run(
        ["ffmpeg", "-v", "error", "-i", png, "-vf", "format=rgb24",
         "-f", "rawvideo", "-"], capture_output=True).stdout
    W, H = 1080, 2400
    # body region below top bar: y 150..1500 px
    dark = nonwhite = total = 0
    for y in range(150, 1500, 2):
        for x in range(0, W, 2):
            i = (y * W + x) * 3
            r, g, b = raw[i], raw[i + 1], raw[i + 2]
            total += 1
            if r < 90 and g < 90 and b < 90:
                dark += 1
            if r < 235 or g < 235 or b < 235:
                nonwhite += 1
    if tag == "web_preview":
        rows = []
        for y in range(0, H, 4):
            n = 0
            for x in range(0, W, 2):
                i = (y * W + x) * 3
                if raw[i] < 90 and raw[i+1] < 90 and raw[i+2] < 90:
                    n += 1
            if n > 20:
                rows.append((y, n))
        print("PIX preview dark_rows(y_px,count)", rows[:60], flush=True)
        cols = []
        for x in range(0, W, 4):
            n = 0
            for y in range(150, 900, 2):
                i = (y * W + x) * 3
                if raw[i] < 90 and raw[i+1] < 90 and raw[i+2] < 90:
                    n += 1
            if n > 10:
                cols.append((x, n))
        print("PIX preview dark_cols_top(x_px,count)", cols[:80],
              flush=True)
    print("PIX", tag, "mean_rgb", vd.pixel_stats(png),
          "body_dark_sampled", dark, "body_nonwhite_sampled", nonwhite,
          "of", total, flush=True)


def scenario():
    vd.adb_shell(f"rm -rf {BASE}")
    try:
        vd.launch("com.inanib.aster")
        time.sleep(3.6)
        vd.mark("web_home")
        vd.tap(351, 838, 1.5)  # FAB -> 选择方式
        vd.tap_text("创建工程", 1.8, fallback=(205, 664))
        pool = dump("web_create")
        check("create_page", has("创建工程", pool)
              and has("工程类型", pool), str([t for t, _ in pool][:20]))
        b = p2.bounds_of("结绳安卓工程", pool)
        print("type spinner bounds", b, flush=True)
        if b:
            vd.tap((b[0] + b[2]) / 2, (b[1] + b[3]) / 2, 1.6)
        else:
            vd.tap(280, 175, 1.6)
        pool = dump("web_types")
        check("web_type_listed", has("结绳网页工程", pool),
              str([t for t, _ in pool if "工程" in t]))
        vd.tap_text("结绳网页工程", 1.6, fallback=(220, 285))
        pool = dump("web_create2")
        vd.mark("web_create_page")
        check("web_template_shown",
              has("结绳网页工程", pool) and has("网页模板", pool),
              str([t for t, _ in pool][:25]))
        # Default name 我的应用 (absent before): tap 创建 directly,
        # no keyboard. Record status text if guard blocks web.
        pre = vd.adb_shell(
            "ls -d /sdcard/AsterIDE/projects/我的应用 2>&1")
        print("default-name pre-exists:", pre, flush=True)
        pos = exact_pos("创建")
        print("create button pos", pos, flush=True)
        if pos:
            vd.tap(pos[0], pos[1], 2.5)
        else:
            vd.tap(205, 720, 2.5)
        vd.mark("web_after_create")
        pool = dump("web_after_create")
        meta = vd.adb_shell(
            "cat /sdcard/AsterIDE/projects/我的应用/project.meta "
            "2>/dev/null")
        print("meta:", meta.replace("\n", " | "), flush=True)
        ui_created = "tieapp_web" in meta
        check("ui_create_web_project", ui_created,
              meta.replace("\n", " | ")
              + " pool=" + str([t for t, _ in pool][:20]))
        if not ui_created:
            seed_project()
            vd.launch("com.inanib.aster")
            time.sleep(3.6)
            vd.tap_text(NAME, 2.5, fallback=(104, 156))
        time.sleep(1.5)
        pool = dump("web_editor")
        vd.mark("web_editor")
        check("editor_open", has("初始代码.t", pool),
              str([t for t, _ in pool][:25]))
        # Materialize 绳包/网页基本库 (async on open).
        tree = ""
        deadline = time.time() + 90
        while time.time() < deadline:
            tree = vd.adb_shell(
                f"ls {BASE}/绳包/网页基本库/ 2>/dev/null; "
                f"ls {BASE}/绳包/网页基本库/源代码/ 2>/dev/null | head")
            if "lib.json" in tree and "源代码" in tree:
                break
            time.sleep(3.0)
        print("lib tree:", tree.replace("\n", " | "), flush=True)
        check("web_lib_materialized",
              "lib.json" in tree and "源代码" in tree,
              tree.replace("\n", " | "))
        line = p2.wait_probe("builtin_lib_async_done", 5)
        print("async probe:", line, flush=True)
        vd.tap(21, 25, 1.8)  # file drawer
        pool = dump("web_drawer")
        vd.mark("web_drawer")
        check("drawer_web_lib", has("网页基本库", pool),
              str([t for t, _ in pool][:30]))
        vd.tap(390, 500, 1.2)  # close drawer
        pool = dump("web_drawer_closed")
        print("drawer closed pool", [t for t, _ in pool][:15],
              flush=True)
        # Run -> build/index.html -> auto preview.
        vd.adb_shell("logcat -c")
        t0 = time.time()
        vd.tap_text("运行", 1.5, fallback=(253, 25))
        time.sleep(6.0)
        if "build_start" not in p2.probe_log():
            print("no build_start, retry run tap", flush=True)
            dump("web_run_retry")
            vd.tap_text("运行", 1.5, fallback=(253, 25))
        html = ""
        deadline = time.time() + 90
        while time.time() < deadline:
            html = vd.adb_shell(
                f"ls -la {BASE}/build/ 2>/dev/null")
            if "index.html" in html:
                break
            time.sleep(3.0)
        print("build dir:", html.replace("\n", " | "),
              "elapsed", round(time.time() - t0, 1), flush=True)
        check("index_html_built", "index.html" in html,
              html.replace("\n", " | "))
        grep = vd.adb_shell(
            f"grep -c 测试 {BASE}/build/index.html 2>/dev/null; "
            f"grep -c 测试2 {BASE}/build/index.html 2>/dev/null; "
            f"wc -c {BASE}/build/index.html 2>/dev/null")
        print("html grep/wc:", grep.replace("\n", " | "), flush=True)
        check("html_has_both_buttons",
              grep.splitlines()[:2] == ["2", "1"]
              or (len(grep.splitlines()) >= 2
                  and int(grep.splitlines()[0] or 0) >= 2
                  and int(grep.splitlines()[1] or 0) >= 1),
              grep.replace("\n", " | "))
        pool = dump("web_build_sheet")
        print("build sheet pool", [t for t, _ in pool][-12:],
              flush=True)
        if has("复制全部构建日志", pool):
            vd.tap_text("复制全部构建日志", 1.5)
            clip = vd.adb_shell(
                "cmd clipboard get 2>&1 | head -c 2000")
            print("clipboard:", clip, flush=True)
        time.sleep(4.0)  # WebView preview loads
        vd.mark("web_preview")
        time.sleep(0.6)
        pool = dump("web_preview")
        print("preview pool", [t for t, _ in pool][:30], flush=True)
        check("preview_texts", has("测试", pool) and has("测试2", pool),
              str([t for t, _ in pool][:30]))
        frame_stats("web_preview")
        frame_stats("web_editor")
    finally:
        vd.adb_shell(f"rm -rf {BASE}")
        vd.adb_shell("rm -rf /sdcard/AsterIDE/projects/我的应用")
        gone = vd.adb_shell(f"ls -d {BASE} 2>&1")
        print("cleanup:", gone, flush=True)
    print("RESULTS", p2.RESULTS, flush=True)


vd.SCENARIOS["web"] = scenario
vd.FRAME_MARKS["web"] = ["web_create_page", "web_editor",
                         "web_drawer", "web_preview"]
if __name__ == "__main__":
    sys.argv = [sys.argv[0], "web"]
    vd.sh("adb", "push", os.path.expanduser(
        "~/phone-verify-inbox/scrcpy-server.jar"),
        "/data/local/tmp/scrcpy-server.jar")
    vd.main()
