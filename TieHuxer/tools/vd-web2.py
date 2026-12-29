#!/usr/bin/env python3
# Webpage verify round 2 (2026-12-18): create-page fields per type
# (android template+name/app/package; web name+web-name prefilled
# 我的网页, no template row; linux name prefilled 我的Linux工程),
# then UI-create web project WebVerify4 (must not pre-exist),
# run -> build/index.html -> WebView preview 测试/测试2.
# Only WebVerify4 touched; cleaned up. Main display untouched.
import importlib.util
import os
import re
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

NAME = "WebVerify4"
BASE = f"/sdcard/AsterIDE/projects/{NAME}"


def exact(pool, text):
    return [b for t, b in pool if t == text]


def count(pool, text):
    return len(exact(pool, text))


def bounds_tuple(b):
    m = re.match(r"\[(\d+),(\d+)\]\[(\d+),(\d+)\]", b or "")
    return tuple(int(v) / vd.SCALE for v in m.groups()) if m else None


def dump_retry(label, tries=8):
    pool = []
    for _ in range(tries):
        pool = dump(label)
        if pool:
            return pool
        time.sleep(1.0)
    return pool


def select_type(current, target):
    pool = dump_retry(f"before_select_{target}")
    b = p2.bounds_of(current, pool)
    print("spinner bounds", current, b, flush=True)
    if b:
        vd.tap((b[0] + b[2]) / 2, (b[1] + b[3]) / 2, 1.6)
    else:
        vd.tap(280, 175, 1.6)
    pool = dump_retry(f"types_for_{target}")
    check(f"type_listed_{target}", has(target, pool),
          str([t for t, _ in pool if "工程" in t]))
    vd.tap_text(target, 1.8, fallback=(220, 285))
    return dump_retry(f"create_{target}")


def frame_stats(tag):
    png = os.path.join(vd.OUT, tag + ".png")
    if not vd.extract_frame(tag, png):
        print("PIX", tag, "NO_FRAME", flush=True)
        return
    raw = subprocess.run(
        ["ffmpeg", "-v", "error", "-i", png, "-vf", "format=rgb24",
         "-f", "rawvideo", "-"], capture_output=True).stdout
    W, H = 1080, 2400
    rows = []
    for y in range(0, H, 4):
        n = 0
        for x in range(0, W, 2):
            i = (y * W + x) * 3
            if raw[i] < 90 and raw[i + 1] < 90 and raw[i + 2] < 90:
                n += 1
        if n > 20:
            rows.append((y, n))
    print("PIX preview dark_rows(y_px,count)", rows[:40], flush=True)
    print("PIX", tag, "mean_rgb", vd.pixel_stats(png), flush=True)


def scenario():
    pre = vd.adb_shell(f"ls -d {BASE} 2>&1")
    print("pre-exists:", pre, flush=True)
    if "No such file" not in pre:
        check("webverify4_absent_before", False, pre)
        return
    check("webverify4_absent_before", True, pre)
    try:
        vd.launch("com.inanib.aster")
        time.sleep(3.6)
        vd.tap(351, 838, 1.5)  # FAB -> 选择方式
        vd.tap_text("创建工程", 1.8, fallback=(205, 664))
        pool = dump_retry("create_android")
        vd.mark("create_android")
        texts = [t for t, _ in pool]
        check("android_fields",
              all(x in texts for x in
                  ("结绳安卓工程", "工程模板", "空工程模板", "选择",
                   "工程名称", "软件名称", "软件包名",
                   "我的.安卓.应用"))
              and count(pool, "我的应用") >= 2
              and "网页名称" not in texts,
              str(texts[:25]))

        pool = select_type("结绳安卓工程", "结绳网页工程")
        vd.mark("create_web")
        texts = [t for t, _ in pool]
        check("web_fields",
              all(x in texts for x in
                  ("结绳网页工程", "工程名称", "网页名称"))
              and count(pool, "我的网页") >= 2
              and "工程模板" not in texts
              and "选择" not in texts
              and "软件名称" not in texts
              and "软件包名" not in texts,
              str(texts[:25]))

        pool = select_type("结绳网页工程", "结绳Linux工程")
        vd.mark("create_linux")
        texts = [t for t, _ in pool]
        check("linux_fields",
              all(x in texts for x in
                  ("结绳Linux工程", "工程名称", "我的Linux工程"))
              and "网页名称" not in texts
              and "工程模板" not in texts
              and "软件名称" not in texts
              and "软件包名" not in texts,
              str(texts[:25]))

        pool = select_type("结绳Linux工程", "结绳网页工程")
        texts = [t for t, _ in pool]
        check("web_fields_again",
              count(pool, "我的网页") >= 2
              and "工程模板" not in texts,
              str(texts[:25]))
        # Rename 工程名称 (first 我的网页 field) to WebVerify4.
        fields = sorted((bounds_tuple(b) for b in exact(pool, "我的网页")),
                        key=lambda b: b[1] if b else 0)
        print("web name fields", fields, flush=True)
        b = fields[0]
        vd.tap((b[0] + b[2]) / 2, (b[1] + b[3]) / 2, 1.2)
        p2.key(123)  # MOVE_END
        for _ in range(8):
            p2.key(67)  # DEL
        p2.type_text(NAME)
        time.sleep(0.8)
        pool = dump_retry("create_named")
        vd.mark("create_named")
        texts = [t for t, _ in pool]
        check("renamed_project_name",
              NAME in texts and count(pool, "我的网页") == 1,
              str(texts[:25]))
        pos = vd.find_text(vd.ui_dump(), "创建")
        print("create button pos", pos, flush=True)
        if pos:
            vd.tap(pos[0], pos[1], 2.5)
        else:
            vd.tap(205, 720, 2.5)
        pool = dump_retry("after_create")
        texts = [t for t, _ in pool]
        if "创建工程" in texts and "初始代码.t" not in texts:
            print("still on create page, hide keyboard + retry",
                  flush=True)
            p2.key(4)
            time.sleep(1.0)
            pool = dump("after_back")
            pos = vd.find_text(vd.ui_dump(), "创建")
            if pos:
                vd.tap(pos[0], pos[1], 2.5)
            pool = dump("after_create2")
        meta = vd.adb_shell(f"cat {BASE}/project.meta 2>/dev/null")
        print("meta:", meta.replace("\n", " | "), flush=True)
        check("ui_create_web_project",
              "tieapp_web" in meta and NAME in meta,
              meta.replace("\n", " | "))
        time.sleep(1.5)
        pool = dump_retry("web_editor")
        vd.mark("web_editor")
        check("editor_open", has("初始代码.t", pool),
              str([t for t, _ in pool][:25]))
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
        # Run -> build/index.html -> WebView preview.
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
            html = vd.adb_shell(f"ls -la {BASE}/build/ 2>/dev/null")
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
        lines = grep.splitlines()
        check("html_has_both_buttons",
              len(lines) >= 2 and int(lines[0] or 0) >= 2
              and int(lines[1] or 0) >= 1,
              grep.replace("\n", " | "))
        time.sleep(4.0)  # WebView preview loads
        vd.mark("web_preview")
        time.sleep(0.6)
        pool = dump_retry("web_preview")
        print("preview pool", [t for t, _ in pool][:30], flush=True)
        check("preview_texts", has("测试", pool) and has("测试2", pool),
              str([t for t, _ in pool][:30]))
    finally:
        vd.adb_shell(f"rm -rf {BASE}")
        vd.adb_shell("rm -f /sdcard/ui-vd.xml")
        gone = vd.adb_shell(f"ls -d {BASE} 2>&1")
        print("cleanup:", gone, flush=True)
    print("RESULTS", p2.RESULTS, flush=True)


vd.SCENARIOS["web2"] = scenario
vd.FRAME_MARKS["web2"] = []  # frame extract decodes whole h264; semantics+html decide
if __name__ == "__main__":
    sys.argv = [sys.argv[0], "web2"]
    vd.sh("adb", "push", os.path.expanduser(
        "~/phone-verify-inbox/scrcpy-server.jar"),
        "/data/local/tmp/scrcpy-server.jar")
    vd.main()
