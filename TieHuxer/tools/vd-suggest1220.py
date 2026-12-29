#!/usr/bin/env python3
# Suggestion + pinyin package + 修改属性 (2026-12-20): stray +
# error shows 12-line excerpt, ^ after +, 建议 row, jump lands
# line 12; create page package derives full pinyin / english;
# props page edits package + minSdk=30, build uses new package.
import base64, importlib.util, os, subprocess, sys, time
HERE = os.path.dirname(os.path.abspath(__file__))
spec = importlib.util.spec_from_file_location(
    "vd_batch1220", os.path.join(HERE, "vd-batch1220.py"))
b = importlib.util.module_from_spec(spec); spec.loader.exec_module(b)
p2 = b.p2
vd = b.vd
ITEMS = {}
def item(n, ok, ev=""):
    ITEMS[n] = bool(ok); print(f"ITEM {n} {'PASS' if ok else 'FAIL'} {ev}", flush=True)
def sh(c): return vd.adb_shell(c)

ENTRY_BAD = [
    "@全局主题([[Blue]])",
    "类 启动窗口 : 窗口",
    "    事件 启动窗口:创建完毕()",
    "        申请所有权限()",
    "        弹出提示([[你好，结绳！]])",
    "    结束 事件",
    "",
    "    @主题配置.主题类型(主题类型.MD亮主题_暗色标题栏)",
    "    @主题配置.主题色([[#2196f3]])",
    "    @主题配置.强调色([[#2196f3]])",
    "    @主题配置.按钮背景色([[#2196f3]])",
    "    变量 蓝色主题 : 主题资源 = [[Blue]] +",
    "结束 类",
]
ENTRY_OK = [l.replace("[[Blue]] +", "[[Blue]]") for l in ENTRY_BAD]
PROJ = "ErrSug1220"

def run_build():
    pool = b.dump_valid("dismiss_selection", 3)
    if any(t == "选择文字" for t, _, _ in pool):
        b.tap_text("退出选择", pool, 1.2, exact=True, fallback=(28, 27))
    b.tap_text("运行配置", None, 1.8, exact=False, fallback=(140, 25))
    pool = b.dump_valid("run_config")
    row = b.pos("调试打包运行", pool, exact=True, ymin=400)
    if row: vd.tap(row[0], row[1], 1.0)
    else: b.tap_text("调试打包运行", pool, 1.0, exact=True, fallback=(205, 650))
    b.wait_build(300); time.sleep(1.5)
    return b.dump_valid("build_panel")

def err_sweep(tag):
    sh("logcat -c")
    b.open_project(PROJ)
    pool = run_build()
    texts = [t for t, _, _ in pool]
    print(tag, "panel", texts[-30:], flush=True)
    item(f"{tag}_msg", any("表达式没有结束" in t for t in texts),
         str([t for t in texts if "表达式" in t]))
    item(f"{tag}_loc12", any("源代码/初始代码.t:12:" in t for t in texts),
         str([t for t in texts if "初始代码" in t]))
    item(f"{tag}_excerpt12", any("12 |" in t and "变量" in t for t in texts),
         str([t for t in texts if "12 |" in t]))
    item(f"{tag}_caret", any(t == "错误位置标记" for t in texts), "")
    item(f"{tag}_suggestion",
         any("建议：删除行尾" in t for t in texts),
         str([t for t in texts if "建议" in t]))
    b.snap(f"sug_{tag}_build")
    err = [(t, bb) for t, bb, _ in pool
           if t.startswith("源代码/") and "初始代码.t:12:" in t]
    print(tag, "err link", err, flush=True)
    if err:
        bb = err[0][1]
        for dx in (30, 100, 180, 260):
            vd.tap(bb[0] + dx, (bb[1] + bb[3]) / 2, 1.2)
            probe = sh("adb shell logcat -d -s TieHuxerProbe:I | "
                       "grep log_link_land | tail -1")
            if "log_link_land line=12" in probe:
                break
        else:
            # Summary row click jumps to first error as fallback.
            summ = [(t, b2) for t, b2, _ in pool
                    if t.startswith("构建汇总")]
            print(tag, "summary row", summ, flush=True)
            if summ:
                b2 = summ[0][1]
                vd.tap((b2[0] + b2[2]) / 2, (b2[1] + b2[3]) / 2, 2.0)
    b.dump_valid("after_jump")
    probe = sh("logcat -d -s TieHuxerProbe:I | grep -E "
               "'log_link_jump|log_link_land' | tail -3")
    item(f"{tag}_jump12", "log_link_land line=12" in probe, probe)
    b.snap(f"sug_{tag}_jump")

def edit_field(pool, old_text, new_text):
    cands = sorted((bb for t, bb, _ in pool if t == old_text),
                   key=lambda bb: bb[1])
    if not cands:
        print("edit_field not found", old_text, [t for t,_,_ in pool], flush=True)
        return False
    bb = cands[0]
    vd.tap((bb[0] + bb[2]) / 2, (bb[1] + bb[3]) / 2, 1.2)
    p2.key(123)
    for _ in range(40):
        p2.key(67)
    p2.type_text(new_text)
    time.sleep(0.8)
    return True

def create_check():
    pool = []
    for attempt in range(3):
        pool = b.launch_home()
        fab = b.pos("点击创建项目", pool, exact=True)
        if fab: vd.tap(fab[0], fab[1], 1.5)
        else: vd.tap(351, 838, 1.5)
        pool = b.dump_valid("fab_sheet", 12)
        print("fab sheet", [t for t,_,_ in pool], flush=True)
        if b.has("创建工程", pool):
            b.tap_text("创建工程", pool, 1.8, exact=True)
            pool = b.dump_valid("create", 12)
            if b.has("工程名称", pool):
                break
        b.key(4, 1.0)
    texts = [t for t, _, _ in pool]
    item("create_pinyin_default",
         "com.inanib.app.wodeyingyong" in texts, str(texts))
    b.snap("sug_create")
    if edit_field(pool, "我的应用", "MyApp"):
        vd.tap(200, 60, 1.0)  # defocus, hide keyboard
        pool = b.dump_valid("create_english", 12)
        texts = [t for t, _, _ in pool]
        item("create_english_pkg", "com.inanib.app.myapp" in texts,
             str(texts))
        b.snap("sug_create_en")
    b.key(4, 1.0); b.key(4, 1.0)

def props_check(tag):
    p2.make_project(PROJ, ENTRY_OK, "com.inanib.errsug1220")
    b.open_project(PROJ)
    # Dismiss any selection toolbar left by the jump landing.
    pool = b.dump_valid("props_dismiss", 6)
    if any(t in ("回复", "选择文字") for t, _, _ in pool):
        vd.tap(200, 400, 1.0)
        b.key(4, 1.0)
    pool = []
    for attempt in range(3):
        vd.tap(388, 25, 1.6)
        pool = b.dump_valid("dots", 12)
        if b.has("项目操作", pool):
            b.tap_text("项目操作", pool, 1.6, exact=True)
            pool = b.dump_valid("submenu", 12)
            if b.has("修改属性", pool):
                break
        b.key(4, 1.0)
    item(f"{tag}_props_entry", b.has("修改属性", pool),
         str([t for t,_,_ in pool]))
    b.tap_text("修改属性", pool, 1.8, exact=True)
    pool = b.dump_valid("props")
    texts = [t for t, _, _ in pool]
    item(f"{tag}_props_fields",
         all(x in texts for x in ("图标", "软件名称", "软件包名", "版本号",
                                  "版本名称", "最低安卓版本",
                                  "目标安卓版本", "宏定义", "保存")),
         str(texts))
    b.snap(f"sug_{tag}_props")
    if tag != "light":
        b.key(4, 1.0)
        return
    edit_field(pool, "com.inanib.errsug1220", "com.example.props1220")
    pool = b.dump_valid("props_pkg", 12)
    edit_field(pool, "26", "30")
    ime = sh("adb shell dumpsys input_method | grep mInputShown")
    print("ime", ime, flush=True)
    if "mInputShown=true" in ime:
        b.key(4, 1.0)  # hide keyboard only
    pool = b.dump_valid("props_min", 12)
    print("props before save", [t for t,_,_ in pool], flush=True)
    save = b.pos("保存", pool, exact=True, ymin=400)
    if save: vd.tap(save[0], save[1], 2.0)
    else: vd.tap(206, 541, 2.0)
    time.sleep(1.0)
    pj = sh(f"cat /sdcard/AsterIDE/Projects/{PROJ}/project.json")
    print("project.json", pj, flush=True)
    item("props_saved_json",
         '"app_pkg": "com.example.props1220"' in pj and
         '"min_sdk": 30' in pj, pj.replace("\n", " "))
    pool = run_build()
    b.handle_install("com.example.props1220", 120)
    time.sleep(1.5)
    pool = b.dump_valid("props_build_panel", 12)
    texts = [t for t, _, _ in pool]
    print("props build panel", texts[-25:], flush=True)
    probe = sh("adb shell logcat -d -s TieHuxerProbe:I | grep props1220 | tail -3")
    item("props_build_pkg",
         any("com.example.props1220" in t for t in texts) or
         "props1220" in probe,
         str([t for t in texts if "props1220" in t]) + probe)
    time.sleep(1.0)
    dump = sh("dumpsys package com.example.props1220 | "
              "grep -E 'versionCode|targetSdk|minSdk|versionName' | head -5")
    print("dumpsys", dump, flush=True)
    item("props_manifest", "versionCode" in dump, dump)
    b.snap("sug_props_build")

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

def write_remote(path, text):
    b64 = base64.b64encode(text.encode()).decode()
    sh(f"mkdir -p {os.path.dirname(path)}")
    sh(f"echo {b64} | base64 -d > {path}")

def load_rgb(jpg):
    if not jpg or not os.path.exists(jpg):
        return None
    raw = subprocess.run(
        ["ffmpeg", "-v", "error", "-i", jpg, "-vf",
         "scale=540:1200,format=rgb24", "-f", "rawvideo", "-"],
        capture_output=True).stdout
    if len(raw) < 540 * 1200 * 3:
        return None
    return 540, 1200, raw

def blue_rects(img):
    if not img:
        return []
    w, h, raw = img
    step = 3
    gw, gh = w // step, h // step
    grid = bytearray(gw * gh)
    for gy in range(gh):
        y = gy * step
        if y < 90:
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
        stack = [start]; grid[start] = 0
        minx = maxx = start % gw; miny = maxy = start // gw; cells = 0
        while stack:
            cur = stack.pop(); cells += 1
            cx, cy = cur % gw, cur // gw
            minx, maxx = min(minx, cx), max(maxx, cx)
            miny, maxy = min(miny, cy), max(maxy, cy)
            for nb in (cur - 1, cur + 1, cur - gw, cur + gw):
                if 0 <= nb < gw * gh and grid[nb] and abs(nb % gw - cx) <= 1:
                    grid[nb] = 0; stack.append(nb)
        bw, bh = (maxx - minx + 1) * step, (maxy - miny + 1) * step
        if cells > 60 and bw > 40 and bh > 18:
            rects.append((minx * step, miny * step,
                          (maxx + 1) * step, (maxy + 1) * step, cells))
    rects.sort(key=lambda r: -r[4])
    return rects

def web_check():
    base = "/sdcard/AsterIDE/Projects/WebSug1220"
    sh(f"rm -rf {base}")
    write_remote(f"{base}/project.meta",
                 "name=WebSug1220\ntemplate=tieapp_web\n"
                 "app_name=WebSug1220\npackage_name=com.inanib.websug1220\n")
    write_remote(f"{base}/project.json",
                 "{\"kind\":0,\"name\":\"WebSug1220\","
                 "\"typeId\":\"cn.tiecode.html\","
                 "\"type\":\"结绳网页工程\","
                 "\"app_name\":\"WebSug1220\","
                 "\"app_pkg\":\"com.inanib.websug1220\"}\n")
    write_remote(f"{base}/源代码/初始代码.t", WEB_ENTRY)
    sh(f"mkdir -p {base}/绳包")
    b.open_project("WebSug1220")
    deadline = time.time() + 90
    tree = ""
    while time.time() < deadline:
        tree = sh(f"ls {base}/绳包/网页基本库/ 2>/dev/null")
        if "lib.json" in tree:
            break
        time.sleep(3.0)
    print("web lib", tree.replace("\n", " "), flush=True)
    print("web base ls", sh(f"ls -la {base} {base}/绳包 2>&1"), flush=True)
    vd.tap_text("运行", 1.5, fallback=(253, 25))
    html = ""
    deadline = time.time() + 90
    while time.time() < deadline:
        html = sh(f"ls {base}/build/ 2>/dev/null")
        if "index.html" in html:
            break
        time.sleep(3.0)
    time.sleep(4.0)
    frame = b.snap("sug_web_preview")
    rects = blue_rects(load_rgb(frame))
    dp = [tuple(round(v * 411.4 / 540) for v in r[:4]) + (r[4],)
          for r in rects]
    print("WEB rects dp", dp, "frame", frame, flush=True)
    item("web_preview_buttons_pixel", len(rects) >= 2,
         f"rects_dp={dp} frame={frame}")
    b.key(4, 1.5)
    pool = b.dump_valid("web_back")
    item("web_back_editor", b.has("初始代码.t", pool),
         str([t for t,_,_ in pool][:12]))
    sh(f"rm -rf {base}")

def formal_check():
    # Same project: debug build (props_check already built debug),
    # then 正式打包运行; anti-tamper on, mapping beside artifact,
    # bytes differ from debug artifact, install+run.
    b.open_project(PROJ)
    b.tap_text("运行配置", None, 1.8, exact=False, fallback=(140, 25))
    pool = b.dump_valid("run_config_formal")
    row = b.pos("正式打包运行", pool, exact=True, ymin=400)
    if row: vd.tap(row[0], row[1], 1.0)
    else: b.tap_text("正式打包运行", pool, 1.0, exact=True)
    b.wait_build(300); time.sleep(1.5)
    b.handle_install("com.example.props1220", 120)
    time.sleep(1.5)
    pool = b.dump_valid("formal_panel", 12)
    texts = [t for t, _, _ in pool]
    print("formal panel", texts[-25:], flush=True)
    item("formal_antitamper_log",
         any("防篡改已开启" in t or "anti-tamper on" in t for t in texts),
         str([t for t in texts if "防篡改" in t or "anti" in t]))
    base = f"/sdcard/AsterIDE/Projects/{PROJ}/build/outputs/generateApk"
    listing = sh(f"ls -la {base}/debug {base}/release 2>/dev/null")
    print("artifacts", listing, flush=True)
    hashes = sh(f"md5sum {base}/debug/*.apk {base}/release/*.apk "
                f"2>/dev/null")
    print("hashes", hashes, flush=True)
    parts = [l.split()[0] for l in hashes.splitlines() if l.strip()]
    item("formal_bytes_differ",
         len(parts) >= 2 and len(set(parts)) == len(parts), hashes)
    mapping = sh(f"ls {base}/release/*.mapping 2>/dev/null")
    item("formal_mapping_kept", ".mapping" in mapping, mapping)
    item("formal_installed",
         "com.example.props1220" in sh("pm path com.example.props1220"),
         sh("pm path com.example.props1220"))
    b.snap("sug_formal")


def main():
    apk = os.environ["SUG_APK"]
    sh("appops set com.inanib.aster REQUEST_INSTALL_PACKAGES allow")
    print("main_before", sh("dumpsys activity activities | grep -m1 topResumedActivity"), flush=True)
    b.try_screencap()
    if not b._screencap_ok:
        b.start_feeder(); time.sleep(2.0)
    try:
        vd.sh("adb", "push", apk, "/data/local/tmp/sug1220.apk")
        out = sh("pm install -r /data/local/tmp/sug1220.apk")
        item("install", "Success" in out, out)
        if os.environ.get("ONLY") == "formalweb":
            p2.make_project(PROJ, ENTRY_OK, "com.example.props1220")
            write_remote(f"/sdcard/AsterIDE/Projects/{PROJ}/project.json",
                         "{\"kind\":0,\"name\":\"" + PROJ + "\","
                         "\"app_name\":\"" + PROJ + "\","
                         "\"app_pkg\":\"com.example.props1220\","
                         "\"version_code\":1,\"version_name\":\"1.0\","
                         "\"min_sdk\":30,\"target_sdk\":36}\n")
            b.open_project(PROJ)
            pool = run_build()
            b.handle_install("com.example.props1220", 60)
            formal_check()
            web_check()
            return
        p2.make_project(PROJ, ENTRY_BAD, "com.inanib.errsug1220")
        b.launch_home(); pool = b.bottom_nav("设置")
        init = [t for t, _, _ in pool if t in
                ("默认暗色主题", "默认亮色主题", "跟随系统")]
        print("initial theme", init, flush=True)
        b.set_theme("默认亮色主题"); err_sweep("light")
        create_check()
        props_check("light")
        formal_check()
        web_check()
        p2.make_project(PROJ, ENTRY_BAD, "com.inanib.errsug1220")
        b.set_theme("默认暗色主题"); err_sweep("dark")
        props_check("dark")
        restore = {"默认亮色主题": "默认亮色主题",
                   "默认暗色主题": "默认暗色主题",
                   "跟随系统": "跟随系统（自有）"}.get(
                       init[0] if init else "", "默认亮色主题")
        b.set_theme(restore)
    finally:
        b._feeder["stop"] = True
        sh(f"rm -rf /sdcard/AsterIDE/Projects/{PROJ} "
           f"/sdcard/AsterIDE/projects/{PROJ} /sdcard/ui-vd.xml")
        sh("pm uninstall com.example.props1220")
        print("main_after", sh("dumpsys activity activities | grep -m1 topResumedActivity"), flush=True)
        print("SUMMARY", ITEMS, flush=True)

vd.SCENARIOS["sug1220"] = main
vd.FRAME_MARKS["sug1220"] = []
if __name__ == "__main__":
    os.environ["SUG_APK"] = sys.argv[2]
    sys.argv = [sys.argv[0], sys.argv[1]]
    vd.sh("adb", "push", os.path.expanduser("~/phone-verify-inbox/scrcpy-server.jar"),
          "/data/local/tmp/scrcpy-server.jar")
    vd.main()
    failed = [n for n, ok in ITEMS.items() if not ok]
    print("SUG1220_DONE failed=", failed, flush=True)
    sys.exit(1 if failed else 0)
