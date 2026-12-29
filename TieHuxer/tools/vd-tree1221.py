#!/usr/bin/env python3
# Acceptance 2026-12-21: file-tree all operations + formal
# anti-tamper + web preview pixels + --icon/--define + diagnostics.
# Virtual display only; self-created Tree1221 / WebTree1221 /
# com.inanib.tree1221 removed at end; theme restored.
import base64
import importlib.util
import os
import sys
import time
import zipfile

HERE = os.path.dirname(os.path.abspath(__file__))
spec = importlib.util.spec_from_file_location(
    "vd_batch1220", os.path.join(HERE, "vd-batch1220.py"))
b = importlib.util.module_from_spec(spec)
spec.loader.exec_module(b)
vd = b.vd
p2 = b.p2

# logcat can carry invalid UTF-8 (build output); strict decode in
# vd.sh crashed wait_build/probe_log on the c971 run.
_orig_sh = vd.sh


def _sh_replace(*args, **kw):
    kw.setdefault("errors", "replace")
    return _orig_sh(*args, **kw)


vd.sh = _sh_replace

NAME = "Tree1221"
PKG = "com.inanib.tree1221"
BASE = f"/sdcard/AsterIDE/Projects/{NAME}"
WEB = "WebTree1221"
WEB_BASE = f"/sdcard/AsterIDE/Projects/{WEB}"
ICON_B64 = (
    "iVBORw0KGgoAAAANSUhEUgAAAGAAAABgCAYAAADimHc4AAAAxElEQVR4nO3RMREAIBDAsLeCaYwiAGQwNEP33mXWPlf/mt8D9QAAaAcAQDsAANoBANAOAIB2AAC0AwCgHQAA7QAAaAcAQDsAANoBANAOAIB2AAC0AwCgHQAA7QAAaAcAQDsAANoBANAOAIB2AAC0AwCgHQAA7QAAaAcAQDsAANoBANAOAIB2AAC0AwCgHQAA7QAAaAcAQDsAANoBANAOAIB2AAC0AwCgHQAA7QAAaAcAQDsAANoBANAOAIB2AAC0AwCg3QMXO8mS7nevRwAAAABJRU5ErkJggg==")  # valid 96x96 PNG
ITEMS = {}


def item(n, ok, ev=""):
    ITEMS[n] = bool(ok)
    print(f"ITEM {n} {'PASS' if ok else 'FAIL'} {ev}", flush=True)


def sh(cmd):
    return vd.adb_shell(cmd)


def probe_has(needle):
    return needle in b.probe_log()


def texts(pool):
    return [t for t, _, _ in pool]


def open_drawer():
    vd.tap(21, 25, 1.8)
    return b.dump_valid("drawer")


def long_press_text(pool, label, occurrence=0):
    cands = sorted((bb for t, bb, _ in pool if t == label),
                   key=lambda bb: (bb[2] - bb[0]) * (bb[3] - bb[1]),
                   reverse=True)
    print("lp cands", label, cands, flush=True)
    if len(cands) <= occurrence:
        return None
    bb = cands[occurrence]
    x, y = (bb[0] + bb[2]) / 2, (bb[1] + bb[3]) / 2
    # Press near left text, menu anchors at press point.
    x = min(x, bb[0] + 120)
    vd.long_press(x, y, 1.6)
    return (x, y)


def menu_tap(index, press):
    if press is None:
        print("menu_tap skipped: no press point", index, flush=True)
        return
    # Menu card: left=clamp(press_x,8,275), top=clamp(press_y,...),
    # rows 42 high, width 128. Tap row centre.
    mx = max(8.0, min(press[0], 411.4 - 136.0))
    my = max(8.0, press[1])
    vd.tap(mx + 64, my + index * 42 + 21, 1.8)


def hide_keyboard():
    # ESC and BACK both close the sheet/dialog itself (c971 runs:
    # dialog gone, drawer back; submit then hit the drawer).
    # The IME does not cover the dialog buttons on the virtual
    # display, so submit directly without hiding anything.
    # Dialog names are ASCII because adb `input text` drops
    # non-ASCII (名称不能为空 on the c971 runs); Chinese names
    # are covered by on-disk 空目录/深层文件.t rows.
    time.sleep(0.4)


def dialog_pool(tag):
    return b.dump_valid(tag)


def create_via_dialog(name, is_dir=False):
    pool = dialog_pool("create_dialog")
    print("dialog texts", texts(pool)[-12:], flush=True)
    b.snap("tree_create_dialog")
    vd.tap(205, 749, 1.4)  # tap filename field (user path)
    p2.type_text(name)
    time.sleep(0.8)
    pool = dialog_pool("create_typed")
    typed = any(name in t for t in texts(pool))
    print("typed visible", typed, texts(pool)[-12:], flush=True)
    hide_keyboard()
    pool = dialog_pool("create_before_submit")
    print("dialog after hide_kb", texts(pool)[-12:], flush=True)
    b.tap_text("创建", pool, 2.0, exact=True, fallback=(205, 799))
    return typed


def make_tree_project():
    p2.make_project(NAME, [
        "类 启动窗口 : 窗口",
        "    事件 启动窗口:创建完毕()",
        "        调试输出([[TREE1221DEFINE:]] + 构建定义.名称)",
        "        弹出提示([[你好，结绳！]])",
        "    结束 事件",
        "结束 类",
    ], PKG)
    sh(f"echo {ICON_B64} | base64 -d > {BASE}/icon.png")
    sh("printf '%s' '{\"name\":\"Tree1221\",\"typeId\":"
       "\"cn.tiecode.android\",\"app_name\":\"Tree1221\","
       "\"app_pkg\":\"com.inanib.tree1221\","
       "\"macros\":\"名称=宏测试值,数量=42\"}' > "
       f"{BASE}/project.json")
    sh(f"mkdir -p {BASE}/源代码/空目录")
    # deep tree 9 levels + chinese file
    deep = BASE + "/源代码"
    for i in range(9):
        deep += f"/层{i}"
    sh(f"mkdir -p {deep}")
    sh(f"printf '类 深层\\n结束 类\\n' > {deep}/深层文件.t")
    return deep


def tree_ops():
    pool = b.open_project(NAME)
    item("open_project", b.has("初始代码.t", pool), texts(pool)[:8])
    pool = open_drawer()
    b.snap("tree_drawer_light")
    item("drawer_rows", b.has("源代码", pool) and
         b.has("project.json", pool), texts(pool)[:20])
    # expand/collapse 源代码
    press = long_press_text(pool, "源代码")
    b.snap("tree_menu")
    menu_tap(0, press)  # 新建文件
    typed = create_via_dialog("NewWin.t")
    pool = b.dump_valid("after_create_file")
    ls = sh(f"ls {BASE}/源代码")
    # typed text is not exposed in the a11y dump (field node keeps
    # the 文件名 label); disk + drawer + probe are the evidence.
    item("create_file", "NewWin.t" in ls and
         b.has("NewWin.t", pool) and probe_has("tree_create 已创建"),
         f"typed={typed} ls={ls} tabs={texts(pool)[:10]}")
    b.snap("tree_created_editor")
    # duplicate + invalid inline errors
    pool = open_drawer()
    press = long_press_text(pool, "源代码")
    menu_tap(0, press)
    create_via_dialog("NewWin.t")
    pool = dialog_pool("dup_dialog")
    item("create_duplicate_inline",
         any("已存在" in t for t in texts(pool)), texts(pool)[-10:])
    b.snap("tree_dup_error")
    b.tap_text("取消", pool, 1.6, exact=True, fallback=(205, 859))
    pool = b.dump_valid("after_cancel")
    item("cancel_returns_drawer", b.has("结构", pool) and
         b.has("源代码", pool), texts(pool)[:12])
    # new folder (chinese) in 源代码
    press = long_press_text(pool, "源代码")
    menu_tap(1, press)  # 新建文件夹
    create_via_dialog("FolderCN", is_dir=True)
    pool = b.dump_valid("after_create_folder")
    ls = sh(f"ls {BASE}/源代码")
    item("create_folder", "FolderCN" in ls and
         b.has("FolderCN", pool), f"ls={ls} {texts(pool)[:16]}")
    # rename NewWin.t -> MainWin.t (file menu: 打开/重命名/删除)
    press = long_press_text(pool, "NewWin.t")
    menu_tap(1, press)  # 重命名
    pool = dialog_pool("rename_dialog")
    print("rename dialog", texts(pool)[-10:], flush=True)
    vd.tap(205, 749, 1.4)
    b.key(123, 0.5)
    for _ in range(10):
        b.key(67, 0.15)
    p2.type_text("MainWin.t")
    hide_keyboard()
    pool = dialog_pool("rename_typed")
    b.tap_text("确定", pool, 2.0, exact=True, fallback=(205, 799))
    pool = b.dump_valid("after_rename")
    ls = sh(f"ls {BASE}/源代码")
    item("rename_file", "MainWin.t" in ls and "NewWin.t" not in ls,
         f"ls={ls}")
    # delete FolderCN (dir menu index 6 删除文件)
    pool = b.dump_valid("drawer_before_delete")
    if not b.has("FolderCN", pool):
        pool = open_drawer()
    press = long_press_text(pool, "FolderCN")
    # dir menu: 新建文件/新建文件夹/导入文件/刷新文件夹/重命名/删除文件
    menu_tap(5, press)
    pool = dialog_pool("delete_confirm")
    print("delete confirm", texts(pool)[-10:], flush=True)
    b.tap_text("删除", pool, 2.0, exact=True, fallback=(205, 799))
    ls = sh(f"ls {BASE}/源代码")
    item("delete_folder", "FolderCN" not in ls, f"ls={ls}")
    # collapse/expand + deep + empty + project.json open
    pool = b.dump_valid("drawer_ops")
    if not b.has("源代码", pool):
        pool = open_drawer()
    # tap 源代码 row toggles collapse
    p = b.pos("源代码", pool, exact=True)
    # row node is widest; pos returns first (row). tap text area
    if p:
        vd.tap(120, p[1], 1.4)
    pool = b.dump_valid("collapsed")
    collapsed = not b.has("初始代码.t", pool)
    if p:
        vd.tap(120, p[1], 1.4)
    pool = b.dump_valid("expanded")
    item("collapse_expand", collapsed and b.has("初始代码.t", pool),
         f"collapsed={collapsed}")
    item("empty_dir_row", b.has("空目录", pool), texts(pool)[:24])
    # external change + refresh menu
    sh(f"printf '外部\\n' > {BASE}/源代码/外部文件.txt")
    press = long_press_text(pool, "源代码")
    menu_tap(3, press)  # 刷新文件夹 (dir menu index 3)
    pool = b.dump_valid("after_refresh")
    item("refresh_external", b.has("外部文件.txt", pool),
         texts(pool)[:24])
    # open project.json
    p = b.pos("project.json", pool, exact=True)
    if p:
        vd.tap(120, p[1], 1.8)
    pool = b.dump_valid("project_json_open")
    item("open_project_json", b.has("project.json", pool) and
         any("macros" in t or "Tree1221" in t for t in texts(pool)),
         texts(pool)[:12])
    # rope read-only: long-press 绳包 -> 新建文件 -> inline error
    pool = open_drawer()
    # wait rope materialise
    for _ in range(20):
        if "安卓基本库" in sh(f"ls {BASE}/绳包 2>/dev/null"):
            break
        time.sleep(3)
    pool = b.dump_valid("drawer_rope")
    press = long_press_text(pool, "绳包")
    if press:
        menu_tap(0, press)
        create_via_dialog("Nope.t")
        pool = dialog_pool("rope_dialog")
        item("rope_readonly_create",
             any("绳包只读" in t for t in texts(pool)),
             texts(pool)[-10:])
        b.tap_text("取消", pool, 1.6, exact=True,
                   fallback=(205, 859))
    else:
        item("rope_readonly_create", False, "no 绳包 row")
    # deep file exists on disk (host checks listing; UI scroll
    # through 9 levels is probe-only here)
    deep_ls = sh(f"find {BASE}/源代码 -name 深层文件.t")
    item("deep_file_disk", "深层文件.t" in deep_ls, deep_ls)
    # import into rope refused before picker (menu 导入文件 idx2)
    pool = b.dump_valid("drawer_import")
    if not b.has("绳包", pool):
        pool = open_drawer()
    press = long_press_text(pool, "绳包")
    if press:
        menu_tap(2, press)
        pool = b.dump_valid("import_rope")
        item("rope_readonly_import",
             any("绳包只读" in t for t in texts(pool)) or
             probe_has("tree_import_refused"),
             texts(pool)[-8:])
    else:
        item("rope_readonly_import", False, "no 绳包 row")
    # close drawer
    vd.tap(390, 450, 1.2)


def build_and_check(release=False):
    pool = b.dump_valid("editor_for_build")
    if not b.has("运行配置", pool):
        pool = b.open_project(NAME)
        pool = b.dump_valid("editor_for_build_retry")
    if b.has("结构", pool) and not b.has("运行配置", pool):
        vd.tap(390, 450, 1.2)
        pool = b.dump_valid("editor_for_build2")
    sh("logcat -c")
    label = "正式打包运行" if release else "调试打包运行"
    row = None
    for attempt in range(4):
        b.tap_text("运行配置", pool, 1.8, exact=False,
                   fallback=(140, 25))
        pool = b.dump_valid("run_config")
        row = b.pos(label, pool, exact=True, ymin=400)
        print("run row", label, attempt, row, flush=True)
        if row:
            vd.tap(row[0], row[1], 1.0)
            break
        if (b.has("调试打包运行", pool)
                and b.has("正式打包运行", pool)):
            # Sheet is open (both rows) but dump missed bounds.
            vd.tap(205, 656 if not release else 704, 1.0)
            break
        pool = b.dump_valid("editor_for_build_retry2")
        if not b.has("运行配置", pool):
            pool = b.open_project(NAME)
    built = b.wait_build(300)
    ok_install = b.handle_install(PKG, 300) if built else False
    return built, ok_install


def apk_icon_matches(apk):
    try:
        z = zipfile.ZipFile(apk)
        icons = [n for n in z.namelist() if "ic_launcher" in n]
        want = base64.b64decode(ICON_B64)
        return icons, any(z.read(n) == want for n in icons)
    except Exception as e:
        return [str(e)], False


def builds():
    # debug build: icon + define + toast/log
    built, installed = build_and_check(False)
    if installed:
        # Launch explicitly on the virtual display: install alone
        # did not run the app (no toast, no app log, c971 run).
        act = sh(f"cmd package resolve-activity --brief {PKG} "
                 "| tail -1")
        print("resolve activity", act, flush=True)
        if "/" in act:
            sh(f"am start -W --display {vd.display_id} -n {act}")
            time.sleep(2.0)
    found, best, base_mean = b.capture_toast("tree1221toast", 9.0)
    b.snap("tree1221_launched")
    debug_apk = (f"{BASE}/build/outputs/generateApk/debug/"
                 f"{NAME}.apk")
    ls = sh(f"ls -la {BASE}/build/outputs/generateApk/debug/ "
            f"{BASE}/build/outputs/generateApk/release/ 2>/dev/null")
    print("artifacts", ls, flush=True)
    icons, icon_ok = apk_icon_matches(debug_apk)
    app_log = sh("grep -h TREE1221DEFINE /sdcard/AsterIDE/logs/"
                 "app*.log 2>/dev/null | tail -3")
    if "宏测试值" not in app_log:
        app_log += sh("logcat -d | grep -a TREE1221DEFINE "
                      "| tail -3")
    build_log = sh("grep -rh -E '宏定义已传入|图标：|防篡改' "
                   "/sdcard/AsterIDE/logs/ 2>/dev/null | tail -5")
    print("app_log", app_log, "build_log", build_log, flush=True)
    item("debug_build_install", bool(built and installed),
         f"built={built} installed={installed}")
    item("icon_embedded", icon_ok, f"icons={icons}")
    item("define_injected", "宏测试值" in app_log, app_log[:200])
    toast_hit = found or (best is not None and base_mean is not None
                          and best < base_mean - 8)
    item("debug_toast", toast_hit,
         f"found={found} best={best} base={base_mean}")
    # back to host editor
    b.launch_home()
    pool = b.open_project(NAME)
    # formal build: anti-tamper, mapping, diff, install/run
    hide_keyboard()
    built_r, installed_r = build_and_check(True)
    time.sleep(3)
    b.snap("tree1221_formal_launched")
    rel_dir = f"{BASE}/build/outputs/generateApk/release/"
    ls_r = sh(f"ls -la {rel_dir}")
    md5 = sh(f"md5sum {BASE}/build/outputs/generateApk/debug/"
             f"{NAME}.apk {rel_dir}{NAME}.apk")
    print("release ls", ls_r, "md5", md5, flush=True)
    hashes = [l.split()[0] for l in md5.splitlines() if l.split()]
    item("formal_build_install", bool(built_r and installed_r),
         f"built={built_r} installed={installed_r}")
    item("formal_mapping", ".mapping" in ls_r, ls_r[:300])
    item("formal_differs_debug",
         len(hashes) == 2 and hashes[0] != hashes[1], md5)
    icons_r, icon_r_ok = apk_icon_matches(rel_dir + NAME + ".apk")
    item("formal_icon", icon_r_ok, f"icons={icons_r}")
    pm = sh(f"pm path {PKG}")
    item("formal_installed_pm", "package:" in pm, pm)


def _run_diag(entry, tag):
    # Write before (re)opening: the editor caches the open
    # document, an external rewrite is not reloaded (c971 run
    # still showed the old entry and built that instead).
    sh("cat > " + BASE + "/源代码/初始代码.t <<'EOF'\n"
       + entry + "EOF")
    sh("am force-stop com.inanib.aster")
    time.sleep(1.0)
    b.launch_home()
    b.open_project(NAME)
    pool = b.dump_valid("diag_editor_" + tag)
    for _ in range(3):
        if b.has("运行配置", pool):
            break
        pool = b.open_project(NAME)
        pool = b.dump_valid("diag_editor_retry_" + tag)
    print("diag editor", tag, texts(pool)[:12], flush=True)
    sh("logcat -c")
    vd.tap(252, 25, 1.0)  # 运行 (current config; either)
    deadline = time.time() + 180
    blob = ""
    while time.time() < deadline:
        pool = b.dump_valid("diag_wait_" + tag, 2)
        blob = "\n".join(texts(pool))
        if "构建失败" in blob or "建议" in blob:
            break
        time.sleep(3)
    print("diag blob tail", tag, blob[-600:], flush=True)
    b.snap("tree1221_diag_" + tag)
    # Log panel may fold the diagnostic; probe build_log_tail
    # carries the same lines the panel renders.
    log_text = "\n".join(
        l for l in b.probe_log().splitlines()
        if any(k in l for k in ("建议", "返回", "注解",
                                "全局主题", "error", "void",
                                "空类型")))[-2000:]
    print("diag log", tag, log_text, flush=True)
    return blob, log_text


def diagnostics():
    # Annotation trailing junk first (compiler stops there),
    # then void return alone so each is judged separately.
    blob, log_text = _run_diag(
        "@全局主题([[Blue]]) 尾巴\n"
        "类 启动窗口 : 窗口\n"
        "    事件 启动窗口:创建完毕()\n"
        "        弹出提示([[x]])\n"
        "    结束 事件\n"
        "结束 类\n", "annotation")
    item("diag_suggestion",
         "建议" in blob or "建议" in log_text, blob[-300:])
    item("diag_annotation_tail",
         any(k in blob or k in log_text
             for k in ("注解", "全局主题", "TD-F-201",
                       "期望包名声明或类声明")),
         (blob + log_text)[-300:])
    blob, log_text = _run_diag(
        "类 启动窗口 : 窗口\n"
        "    事件 启动窗口:创建完毕()\n"
        "        返回 42\n"
        "    结束 事件\n"
        "结束 类\n", "void")
    item("diag_void_return",
         "构建失败" in blob or "error" in log_text,
         (blob + log_text)[-400:])
    item("diag_void_suggestion",
         "建议" in blob or "建议" in log_text, blob[-300:])


def web_preview():
    # UI-create web project (rope materialisation trigger)
    sh(f"rm -rf {WEB_BASE}")
    pool = None
    for attempt in range(3):
        b.launch_home()
        vd.tap(351, 838, 1.5)
        pool = b.dump_valid("web_sheet")
        b.tap_text("创建工程", pool, 1.8, exact=False,
                   fallback=(205, 664))
        pool = b.dump_valid("web_create")
        if b.has("工程名称", pool):
            break
    # select 网页 type: tap the row value area (tapping the
    # 工程类型 label does not open the sheet, c971 run), then
    # 结绳网页工程
    vd.tap(250, 169, 1.6)
    pool = b.dump_valid("web_types")
    print("types", texts(pool)[:20], flush=True)
    b.tap_text("结绳网页工程", pool, 1.8, exact=False)
    pool = b.dump_valid("web_create2")
    # rename first 我的网页 field
    cands = sorted((bb for t, bb, _ in pool if t == "我的网页"),
                   key=lambda bb: bb[1])
    print("web fields", cands, flush=True)
    if cands:
        bb = cands[0]
        vd.tap((bb[0] + bb[2]) / 2, (bb[1] + bb[3]) / 2, 1.2)
        b.key(123, 0.5)
        for _ in range(10):
            b.key(67, 0.15)
        p2.type_text(WEB)
        time.sleep(0.8)
    hide_keyboard()
    pool = b.dump_valid("web_named")
    b.tap_text("创建", pool, 2.5, exact=True, fallback=(205, 720))
    time.sleep(2)
    ls = sh(f"ls {WEB_BASE} 2>/dev/null")
    item("web_ui_create", "project.json" in ls or "源代码" in ls, ls)
    # rope materialise
    tree = ""
    deadline = time.time() + 90
    while time.time() < deadline:
        tree = sh(f"ls {WEB_BASE}/绳包/网页基本库/ 2>/dev/null")
        if "lib.json" in tree:
            break
        time.sleep(3)
    item("web_rope_materialized", "lib.json" in tree, tree)
    # run preview (light theme set by caller)
    pool = b.dump_valid("web_editor")
    sh("logcat -c")
    vd.tap(252, 25, 1.5)
    html = ""
    deadline = time.time() + 120
    while time.time() < deadline:
        html = sh(f"ls {WEB_BASE}/build/ 2>/dev/null")
        if "index.html" in html:
            break
        time.sleep(3)
    item("web_index_built", "index.html" in html, html)
    # Preview browser needs time to load the page (c971 run:
    # chrome only, blue_px=0 at +5s).
    time.sleep(12)
    pool = b.dump_valid("web_preview")
    print("preview", texts(pool)[:25], flush=True)
    frame = b.snap("web_preview_light")
    # button pixels: count saturated/blue-ish pixels in frame
    blue = 0
    if frame and os.path.exists(frame):
        import subprocess
        raw = subprocess.run(
            ["ffmpeg", "-v", "error", "-i", frame, "-vf",
             "format=rgb24", "-f", "rawvideo", "-"],
            capture_output=True).stdout
        for i in range(0, len(raw) - 2, 3):
            r, g, bl = raw[i], raw[i + 1], raw[i + 2]
            if bl > 120 and bl > r + 40 and bl > g + 20:
                blue += 1
    item("web_preview_pixels",
         b.has("测试", pool) or blue > 200,
         f"texts={texts(pool)[:15]} blue_px={blue}")


def scenario():
    b.try_screencap()
    if not b._screencap_ok:
        b.start_feeder()
        time.sleep(2.0)
    sh("appops set com.inanib.aster REQUEST_INSTALL_PACKAGES allow")
    sh(f"pm uninstall {PKG} >/dev/null 2>&1; true")
    main_before = sh("dumpsys activity activities | "
                     "grep topResumedActivity")
    orig_theme = None
    try:
        # Create the project before first launch: the home list is
        # scanned at app start and an externally-created project
        # does not appear on relaunch_home (2026-12-21 c971 run:
        # open_project FAIL, home showed only 我的应用).
        sh("am force-stop com.inanib.aster")
        make_tree_project()
        b.launch_home()
        pool = b.bottom_nav("设置")
        for t, _, _ in pool:
            if t in ("默认暗色主题", "默认亮色主题", "跟随系统"):
                orig_theme = t
        print("orig theme", orig_theme, flush=True)
        b.set_theme("默认亮色主题")
        tree_ops()
        builds()
        diagnostics()
        web_preview()
        # dark frame of create dialog
        b.set_theme("默认暗色主题")
        b.launch_home()
        b.open_project(NAME)
        pool = open_drawer()
        b.snap("tree_drawer_dark")
        press = long_press_text(pool, "源代码")
        if press:
            menu_tap(0, press)
            pool = dialog_pool("dark_dialog")
            b.snap("tree_create_dialog_dark")
            item("dark_dialog", any("新建文件" in t
                                    for t in texts(pool)),
                 texts(pool)[-10:])
            b.tap_text("取消", pool, 1.6, exact=True,
                       fallback=(205, 859))
    finally:
        try:
            label = {"跟随系统": "跟随系统（自有）",
                     None: "默认亮色主题"}.get(orig_theme, orig_theme)
            b.set_theme(label)
        except Exception as e:
            print("theme restore fail", e, flush=True)
        b._feeder["stop"] = True
        sh(f"am force-stop {PKG}; pm uninstall {PKG} >/dev/null 2>&1; "
           f"rm -rf {BASE} {WEB_BASE} /sdcard/ui-vd.xml "
           "/sdcard/b1220-cap.png; true")
        print("cleaned; projects:",
              sh("ls /sdcard/AsterIDE/Projects"), flush=True)
        print("main_before", main_before, flush=True)
        print("main_after", sh("dumpsys activity activities | "
                               "grep topResumedActivity"), flush=True)
    print("ITEMS_SUMMARY", ITEMS, flush=True)
    failed = [k for k, v in ITEMS.items() if not v]
    print("TREE1221_DONE failed=", failed, flush=True)


def scenario_suppl():
    """Focused rerun: builds (formal/define/toast) + diagnostics
    + web preview, for items the full run could not reach."""
    b.try_screencap()
    if not b._screencap_ok:
        b.start_feeder()
        time.sleep(2.0)
    sh("appops set com.inanib.aster REQUEST_INSTALL_PACKAGES allow")
    sh(f"pm uninstall {PKG} >/dev/null 2>&1; true")
    main_before = sh("dumpsys activity activities | "
                     "grep topResumedActivity")
    try:
        sh("am force-stop com.inanib.aster")
        make_tree_project()
        b.launch_home()
        b.open_project(NAME)
        builds()
        diagnostics()
        web_preview()
    finally:
        b._feeder["stop"] = True
        sh(f"am force-stop {PKG}; pm uninstall {PKG} >/dev/null 2>&1; "
           f"rm -rf {BASE} {WEB_BASE} /sdcard/ui-vd.xml "
           "/sdcard/b1220-cap.png; true")
        print("cleaned; projects:",
              sh("ls /sdcard/AsterIDE/Projects"), flush=True)
        print("main_before", main_before, flush=True)
        print("main_after", sh("dumpsys activity activities | "
                               "grep topResumedActivity"), flush=True)
    print("ITEMS_SUMMARY", ITEMS, flush=True)
    failed = [k for k, v in ITEMS.items() if not v]
    print("TREE1221_DONE failed=", failed, flush=True)



def scenario_diagonly():
    b.try_screencap()
    if not b._screencap_ok:
        b.start_feeder()
        time.sleep(2.0)
    main_before = sh("dumpsys activity activities | "
                     "grep topResumedActivity")
    try:
        sh("am force-stop com.inanib.aster")
        make_tree_project()
        diagnostics()
    finally:
        b._feeder["stop"] = True
        sh(f"rm -rf {BASE} {WEB_BASE} /sdcard/ui-vd.xml "
           "/sdcard/b1220-cap.png; true")
        print("cleaned; projects:",
              sh("ls /sdcard/AsterIDE/Projects"), flush=True)
        print("main_before", main_before, flush=True)
        print("main_after", sh("dumpsys activity activities | "
                               "grep topResumedActivity"),
              flush=True)
    print("ITEMS_SUMMARY", ITEMS, flush=True)
    failed = [k for k, v in ITEMS.items() if not v]
    print("TREE1221_DONE failed=", failed, flush=True)


vd.SCENARIOS["tree1221"] = scenario
vd.SCENARIOS["tree1221suppl"] = scenario_suppl
vd.SCENARIOS["tree1221diag"] = scenario_diagonly
vd.FRAME_MARKS["tree1221"] = []
vd.FRAME_MARKS["tree1221suppl"] = []
vd.FRAME_MARKS["tree1221diag"] = []
if __name__ == "__main__":
    if len(sys.argv) < 2:
        sys.argv = [sys.argv[0], "tree1221"]
    vd.sh("adb", "push", os.path.expanduser(
        "~/phone-verify-inbox/scrcpy-server.jar"),
        "/data/local/tmp/scrcpy-server.jar")
    vd.main()
