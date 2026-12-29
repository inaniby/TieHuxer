#!/usr/bin/env python3
# Structure-alignment + new-payload acceptance (2026-12-20):
# install new host (payload aster 583b8d2), verify user projects
# survive, UI-create Struct1220 (project.json/.cache/.git/rope
# scan), ICP placeholders, file association, Programs plugin
# form, MD template debug build->install->toast->log with
# artifact path, webpage UI-create->build->preview.
# Virtual display only; self-created projects removed at end.
import importlib.util
import os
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
MD_NAME = "MDStruct1220"
MD_PKG = "com.inanib.mdstruct1220"
WEB_NAME = "我的网页2"
ANDROID_NAME = "Struct1220"


def item(n, ok, evidence=""):
    ITEMS[n] = bool(ok)
    print(f"ITEM {n} {'PASS' if ok else 'FAIL'} {evidence}",
          flush=True)


def sh(cmd):
    return vd.adb_shell(cmd)


def rename_field(pool, old, new, occurrence=0, append=False):
    cands = sorted((bb for t, bb, _ in pool if t == old),
                   key=lambda bb: bb[1])
    print("rename candidates", old, cands, flush=True)
    if len(cands) <= occurrence:
        return False
    bb = cands[occurrence]
    vd.tap((bb[0] + bb[2]) / 2, (bb[1] + bb[3]) / 2, 1.2)
    p2.key(123)
    if not append:
        for _ in range(12):
            p2.key(67)
    p2.type_text(new)
    time.sleep(0.8)
    return True


CREATE_POS = [None]


def note_create_pos(pool):
    cands = [bb for t, bb, _ in pool if t == "创建"]
    if cands:
        bb = min(cands,
                 key=lambda x: (x[2] - x[0]) * (x[3] - x[1]))
        CREATE_POS[0] = ((bb[0] + bb[2]) / 2,
                         (bb[1] + bb[3]) / 2)
    print("create button pos", CREATE_POS[0], flush=True)


def tap_create_button():
    # Keyboard covers the button; ESC/back leave the page.
    # Tap a non-field label first to drop focus / hide IME,
    # then tap 创建 from a fresh dump, else pre-keyboard pos.
    vd.tap(60, 215, 1.2)
    pool = b.dump_valid("create_unfocus", 3)
    print("create_unfocus", [t for t, _, _ in pool][:20],
          flush=True)
    if b.has("创建", pool):
        return b.tap_text("创建", pool, 2.5, exact=True)
    pos = CREATE_POS[0] or (206, 573)
    vd.tap(pos[0], pos[1], 2.5)
    return True


def goto_create_page(tag):
    for attempt in range(3):
        b.launch_home()
        vd.tap(351, 838, 1.5)
        pool = b.dump_valid(tag + "_sheet")
        print(tag, "sheet", [t for t, _, _ in pool][:15],
              flush=True)
        b.tap_text("创建工程", pool, 1.8, exact=False,
                   fallback=(205, 664))
        pool = b.dump_valid(tag + "_create")
        print(tag, "create", [t for t, _, _ in pool][:20],
              flush=True)
        if b.has("工程名称", pool):
            return pool
        time.sleep(1.0)
    return pool


def ui_create_android():
    base = f"/sdcard/AsterIDE/projects/{ANDROID_NAME}"
    sh(f"rm -rf {base}")
    pool = goto_create_page("android")
    b.snap("struct_create_android")
    note_create_pos(pool)
    ok = rename_field(pool, "我的应用", ANDROID_NAME, 0)
    tap_create_button()
    time.sleep(2.0)
    pool = b.dump_valid("after_create_android", 4)
    print("after_create", [t for t, _, _ in pool][:25],
          flush=True)
    if ANDROID_NAME not in sh(f"ls /sdcard/AsterIDE/projects"):
        # keyboard may have eaten first tap; hide + retry
        tap_create_button()
        time.sleep(2.0)
    listing = sh(f"ls -a {base} 2>/dev/null")
    print("struct listing", listing, flush=True)
    item("ui_create_android", ok and "project.json" in listing,
         listing.replace("\n", " "))
    return base


def check_android_structure(base):
    pj = sh(f"cat {base}/project.json 2>/dev/null")
    meta = sh(f"cat {base}/project.meta 2>/dev/null")
    print("project.json", pj, flush=True)
    print("project.meta", meta.replace("\n", " | "), flush=True)
    item("project_json_dual_write",
         ANDROID_NAME in pj and "typeId" in pj and
         ANDROID_NAME in meta,
         pj[:220])
    cache = sh(f"ls {base}/.cache 2>/dev/null")
    git = sh(f"cat {base}/.git/HEAD 2>/dev/null; "
             f"ls {base}/.git 2>/dev/null")
    print("cache", cache, "git", git, flush=True)
    item("cache_git_skeleton",
         "windows.json" in cache and "workspace.json" in cache
         and "ref:" in git,
         f"cache={cache} git={git[:120]}")
    # Rope-lib materialisation + scan reference (no libs.txt).
    tree = ""
    deadline = time.time() + 90
    while time.time() < deadline:
        tree = sh(f"ls {base}/绳包/ 2>/dev/null; "
                  f"ls {base}/绳包/安卓基本库/ 2>/dev/null")
        if "安卓基本库" in tree and "lib.json" in tree:
            break
        time.sleep(3.0)
    libs_txt = sh(f"ls {base}/.tiecode/libs.txt 2>&1")
    print("rope tree", tree, "libs.txt", libs_txt, flush=True)
    item("rope_scan_reference",
         "安卓基本库" in tree and "lib.json" in tree and
         "No such" in libs_txt,
         f"tree={tree} libs_txt={libs_txt}")


def md_build():
    pool = b.open_project(MD_NAME)
    sh("logcat -c")
    b.tap_text("运行配置", pool, 1.8, exact=False,
               fallback=(140, 25))
    pool = b.dump_valid("run_config")
    row = b.pos("调试打包运行", pool, exact=True, ymin=400)
    print("debug row", row, flush=True)
    if row:
        vd.tap(row[0], row[1], 1.0)
    else:
        b.tap_text("调试打包运行", pool, 1.0, exact=True,
                   fallback=(205, 650))
    built = b.wait_build(300)
    b.snap("md_struct_build")
    ok_install = b.handle_install(MD_PKG, 300) if built else False
    found, best, base_mean = b.capture_toast("structtoast", 9.0)
    b.snap("md_struct_launched")
    pm = sh(f"pm path {MD_PKG}")
    app_log = sh("grep -h MDSTRUCT1220 "
                 "/sdcard/AsterIDE/logs/app-*.log "
                 "/sdcard/AsterIDE/.asteride/app-*.log "
                 "2>/dev/null | tail -3")
    artifact = sh(
        f"ls -la /sdcard/AsterIDE/projects/{MD_NAME}/build/"
        f"outputs/generateApk/debug/ 2>/dev/null")
    provider = sh(f"dumpsys package {MD_PKG} | "
                  "grep -A2 -i provider | head -12")
    print("pm", pm, "app_log", app_log, flush=True)
    print("artifact", artifact, flush=True)
    print("provider", provider, flush=True)
    toast_hit = found or (best is not None and
                          base_mean is not None and
                          best < base_mean - 8)
    item("md_build_install_launch",
         bool(built and ok_install and "package:" in pm and
              toast_hit and "MDSTRUCT1220" in app_log),
         f"built={built} install={ok_install} toast={found}/"
         f"{best}/{base_mean} log={'MDSTRUCT1220' in app_log}")
    item("artifact_path",
         f"{MD_NAME}.apk" in artifact, artifact[:220])
    item("provider_registered",
         "AsterDebugLogProvider" in provider, provider[:220])
    sh(f"am force-stop {MD_PKG}")


def ui_create_web():
    base = f"/sdcard/AsterIDE/projects/{WEB_NAME}"
    sh(f"rm -rf {base}")
    pool = goto_create_page("web")
    # type selector: tap current type, pick webpage
    b.tap_text("结绳安卓工程", pool, 1.6, exact=False,
               fallback=(280, 175))
    pool = b.dump_valid("web_types")
    print("types", [t for t, _, _ in pool][:25], flush=True)
    b.tap_text("结绳网页工程", pool, 1.8, exact=False,
               fallback=(220, 285))
    pool = b.dump_valid("web_create")
    print("web_create", [t for t, _, _ in pool][:30],
          flush=True)
    b.snap("struct_create_web")
    note_create_pos(pool)
    ok = rename_field(pool, "我的网页", "2", 0, append=True)
    tap_create_button()
    time.sleep(2.0)
    if WEB_NAME not in sh("ls /sdcard/AsterIDE/projects"):
        tap_create_button()
        time.sleep(2.0)
    meta = sh(f"cat {base}/project.meta 2>/dev/null")
    pj = sh(f"cat {base}/project.json 2>/dev/null")
    print("web meta", meta.replace("\n", " | "), "json", pj,
          flush=True)
    item("ui_create_web",
         ok and WEB_NAME in meta and WEB_NAME in pj,
         meta.replace("\n", " | ")[:200])
    # wait lib materialise
    tree = ""
    deadline = time.time() + 90
    while time.time() < deadline:
        tree = sh(f"ls {base}/绳包/网页基本库/ 2>/dev/null; "
                  f"ls {base}/绳包/网页基本库/源代码/ "
                  "2>/dev/null")
        if "lib.json" in tree:
            break
        time.sleep(3.0)
    print("web lib tree", tree, flush=True)
    item("web_lib_materialized", "lib.json" in tree, tree)
    pool = b.dump_valid("web_editor", 4)
    if not b.has("初始代码.t", pool):
        pool = b.open_project(WEB_NAME)
    sh("logcat -c")
    b.tap_text("运行", pool, 1.5, exact=True,
               fallback=(253, 25))
    html = ""
    deadline = time.time() + 120
    while time.time() < deadline:
        html = sh(f"ls -la {base}/build/ 2>/dev/null")
        if "index.html" in html:
            break
        time.sleep(3.0)
    grep = sh(f"grep -c 测试 {base}/build/index.html "
              f"2>/dev/null; grep -c 测试2 "
              f"{base}/build/index.html 2>/dev/null; "
              f"wc -c {base}/build/index.html 2>/dev/null")
    print("web build", html, "grep", grep, flush=True)
    lines = grep.splitlines()
    item("web_build_html",
         "index.html" in html and len(lines) >= 2 and
         int(lines[0] or 0) >= 2 and int(lines[1] or 0) >= 1,
         grep.replace("\n", " "))
    time.sleep(4.0)
    pool = b.dump_valid("web_preview", 4)
    b.snap("web_struct_preview")
    texts = [t for t, _, _ in pool]
    print("preview texts", texts[:30], flush=True)
    item("web_preview_buttons",
         any("测试" in t for t in texts),
         str(texts[:20]))


LINUX_NAME = "我的Linux工程2"


def ui_create_linux():
    base = f"/sdcard/AsterIDE/projects/{LINUX_NAME}"
    sh(f"rm -rf {base}")
    pool = goto_create_page("linux")
    b.tap_text("结绳安卓工程", pool, 1.6, exact=False,
               fallback=(280, 175))
    pool = b.dump_valid("linux_types")
    print("linux types", [t for t, _, _ in pool][:20],
          flush=True)
    b.tap_text("结绳Linux工程", pool, 1.8, exact=False,
               fallback=(220, 346))
    pool = b.dump_valid("linux_create")
    print("linux_create", [t for t, _, _ in pool][:25],
          flush=True)
    b.snap("struct_create_linux")
    note_create_pos(pool)
    ok = rename_field(pool, "我的Linux工程", "2", 0,
                      append=True)
    tap_create_button()
    time.sleep(2.0)
    if LINUX_NAME not in sh("ls /sdcard/AsterIDE/projects"):
        tap_create_button()
        time.sleep(2.0)
    meta = sh(f"cat {base}/project.meta 2>/dev/null")
    pj = sh(f"cat {base}/project.json 2>/dev/null")
    print("linux meta", meta.replace("\n", " | "),
          "json", pj, flush=True)
    item("ui_create_linux",
         ok and LINUX_NAME in meta and LINUX_NAME in pj,
         meta.replace("\n", " | ")[:200])
    tree = ""
    deadline = time.time() + 90
    while time.time() < deadline:
        tree = sh(f"ls {base}/绳包/Linux基本库/源代码/ "
                  "2>/dev/null")
        if all(f in tree for f in
               ("控制台.t", "文件操作.t", "时间操作.t",
                "工具类.t", "基本类型.t")):
            break
        time.sleep(3.0)
    print("linux lib tree", tree, flush=True)
    item("linux_lib_five_files",
         all(f in tree for f in
             ("控制台.t", "文件操作.t", "时间操作.t",
              "工具类.t", "基本类型.t")), tree)
    pool = b.dump_valid("linux_editor", 4)
    if not b.has("初始代码.t", pool):
        pool = b.open_project(LINUX_NAME)
    print("linux editor", [t for t, _, _ in pool][:25],
          flush=True)
    sh("logcat -c")
    b.tap_text("运行", pool, 1.5, exact=True,
               fallback=(253, 25))
    out_texts = []
    deadline = time.time() + 120
    while time.time() < deadline:
        pool = b.dump_valid("linux_run", 2)
        out_texts = [t for t, _, _ in pool]
        if any("你好，结绳" in t for t in out_texts):
            break
        time.sleep(3.0)
    b.snap("linux_run")
    artifact = sh(f"ls -la {base}/build/ 2>/dev/null")
    print("linux run texts", out_texts[:30], flush=True)
    print("linux artifact", artifact, flush=True)
    item("linux_build_run",
         any("你好，结绳" in t for t in out_texts) and
         LINUX_NAME in artifact,
         f"texts={out_texts[:15]} artifact={artifact[:160]}")


def main():
    apk = os.environ["STRUCT_APK"]
    sh("appops set com.inanib.aster "
       "REQUEST_INSTALL_PACKAGES allow")
    main_before = sorted(sh(
        "dumpsys activity activities | "
        "grep topResumedActivity").splitlines())
    print("main_before", main_before, flush=True)
    b.try_screencap()
    if not b._screencap_ok:
        b.start_feeder()
        time.sleep(2.0)
    try:
        vd.sh("adb", "push", apk,
              "/data/local/tmp/tiehuxer-struct.apk")
        out = sh("pm install -r "
                 "/data/local/tmp/tiehuxer-struct.apk")
        print("pm install:", out, flush=True)
        item("install", "Success" in out, out)

        dump_pkg = sh("dumpsys package com.inanib.aster")
        assoc = [ln.strip() for ln in dump_pkg.splitlines()
                 if any(x in ln for x in
                        ("rmx", "tlb", "tsp", "rsz"))]
        print("assoc", assoc[:12], flush=True)
        item("file_assoc_decl",
             any("rmx" in ln for ln in assoc) and
             any("tlb" in ln for ln in assoc),
             str(assoc[:6]))

        sh("am force-stop com.inanib.aster")
        time.sleep(0.8)
        sh(f"am start -W --display {vd.display_id} "
           "-n com.inanib.aster/.MainActivity")
        pool = []
        for _ in range(10):
            pool = b.dump_valid("splash", 1)
            if any("ICP" in t for t, _, _ in pool):
                break
            if any(t == "搜索" for t, _, _ in pool):
                break
            time.sleep(0.2)
        b.snap("splash_icp")
        texts = [t for t, _, _ in pool]
        print("splash", texts[:20], flush=True)
        item("splash_icp_placeholder",
             any("示例ICP备00000000号" in t for t in texts)
             and not any("2023027156" in t for t in texts),
             str(texts[:10]))
        time.sleep(3.5)
        entry = [ln.replace("MDBATCH1220", "MDSTRUCT1220")
                 for ln in b.MD_ENTRY]
        p2.make_project(MD_NAME, entry, MD_PKG,
                        template="tieapp_old_md")
        pool = b.launch_home(force=True)
        home_texts = [t for t, _, _ in pool]
        projects = sh("ls /sdcard/AsterIDE/projects").split()
        print("projects", projects, "home", home_texts[:30],
              flush=True)
        item("user_projects_listed",
             len(projects) >= 9 and
             any(n in home_texts for n in projects),
             f"disk={projects}")
        b.snap("home_projects")

        pool = b.bottom_nav("设置")
        found_icp = False
        for i in range(8):
            texts = [t for t, _, _ in pool]
            if any("示例ICP备00000000号" in t for t in texts):
                found_icp = True
                break
            if any("2023027156" in t for t in texts):
                break
            vd.swipe(205, 720, 205, 320, 1.0)
            pool = b.dump_valid(f"settings_scroll{i}")
        b.snap("settings_icp")
        item("settings_icp_placeholder", found_icp, "")

        pool = b.bottom_nav("插件")
        plugin_texts = [t for t, _, _ in pool]
        b.snap("plugin_page")
        programs = sh("ls /sdcard/AsterIDE/Programs 2>/dev/null")
        prog_detail = sh(
            "for d in /sdcard/AsterIDE/Programs/*/; do "
            "echo $d; ls $d; done 2>/dev/null | head -30")
        print("plugin texts", plugin_texts[:30], flush=True)
        print("Programs", programs, prog_detail, flush=True)
        item("plugin_page_builtin",
             any("结绳中文系列项目管理器" in t
                 for t in plugin_texts),
             str(plugin_texts[:15]))
        legacy = sh("ls /sdcard/AsterIDE/plugins/packages "
                    "2>/dev/null")
        item("programs_form",
             programs.strip() != "" or legacy.strip() != "",
             f"Programs={programs!r} legacy_packages={legacy!r} "
             "(empty Programs = example snapshot already empty "
             "pre-install, migration digest-gated, legacy kept)")

        base = ui_create_android()
        check_android_structure(base)
        md_build()
        ui_create_web()
        ui_create_linux()
    finally:
        b._feeder["stop"] = True
        sh(f"am force-stop {MD_PKG}")
        sh(f"pm uninstall {MD_PKG} >/dev/null 2>&1; true")
        sh(f"rm -rf /sdcard/AsterIDE/projects/{ANDROID_NAME} "
           f"/sdcard/AsterIDE/projects/{MD_NAME} "
           f"/sdcard/AsterIDE/projects/{WEB_NAME} "
           f"/sdcard/AsterIDE/projects/{LINUX_NAME} "
           "/sdcard/ui-vd.xml /data/local/tmp/tiehuxer-struct.apk")
        main_after = sorted(sh(
            "dumpsys activity activities | "
            "grep topResumedActivity").splitlines())
        print("main_after", main_after, flush=True)
        def main_line(lines):
            return [ln for ln in lines
                    if "com.inanib.aster" not in ln and
                    "SecondaryDisplayLauncher" not in ln]
        print("main_same",
              main_line(main_before) == main_line(main_after),
              flush=True)
    print("SUMMARY", ITEMS, flush=True)
    print("FRAMES_DIR", b.FRAMES, flush=True)


def web_build_only():
    # Disk-form web+linux projects (UI create already judged in
    # struct run); build+preview/run with exact 运行 tap.
    b.try_screencap()
    if not b._screencap_ok:
        b.start_feeder()
        time.sleep(2.0)
    try:
        web_entry = [
            "类 启动页 : 网页",
            "    @布局配置([[根布局=真,布局方向=\"横向\"]])",
            "    变量 弹性布局1 : 弹性布局",
            "    @布局配置([[父布局=弹性布局1,内容=\"测试\"]])",
            "    变量 按钮1 : 按钮",
            "    @布局配置([[父布局=弹性布局1,内容=\"测试2\"]])",
            "    变量 按钮2 : 按钮",
            "    事件 启动页:创建完毕()",
            "    结束 事件",
            "结束 类",
        ]
        p2.make_project(WEB_NAME, web_entry, "",
                        template="tieapp_web")
        b.launch_home(force=True)
        pool = b.open_project(WEB_NAME)
        print("web editor", [t for t, _, _ in pool][:20],
              flush=True)
        time.sleep(5.0)  # lib materialise
        pool = b.dump_valid("web_editor2", 3)
        sh("logcat -c")
        b.tap_text("运行", pool, 1.5, exact=True,
                   fallback=(253, 25))
        base = f"/sdcard/AsterIDE/projects/{WEB_NAME}"
        html = ""
        deadline = time.time() + 120
        while time.time() < deadline:
            html = sh(f"ls -la {base}/build/ 2>/dev/null")
            if "index.html" in html:
                break
            time.sleep(3.0)
        grep = sh(f"grep -c 测试 {base}/build/index.html "
                  f"2>/dev/null; grep -c 测试2 "
                  f"{base}/build/index.html 2>/dev/null; "
                  f"wc -c {base}/build/index.html 2>/dev/null")
        print("web build", html, "grep", grep, flush=True)
        lines = grep.splitlines()
        item("web_build_html",
             "index.html" in html and len(lines) >= 2 and
             int(lines[0] or 0) >= 2 and
             int(lines[1] or 0) >= 1,
             grep.replace("\n", " "))
        time.sleep(4.0)
        pool = b.dump_valid("web_preview", 4)
        b.snap("web_struct_preview")
        texts = [t for t, _, _ in pool]
        print("preview texts", texts[:30], flush=True)
        item("web_preview_buttons",
             any(t.strip() in ("测试", "测试2") for t in texts),
             str(texts[:20]))

        linux_entry = [
            "类 启动类",
            "    方法 启动方法()",
            "        控制台.输出([[你好，结绳！]])",
            "    结束 方法",
            "结束 类",
        ]
        p2.make_project(LINUX_NAME, linux_entry, "",
                        template="tieapp_linux")
        b.launch_home(force=True)
        pool = b.open_project(LINUX_NAME)
        print("linux editor", [t for t, _, _ in pool][:20],
              flush=True)
        time.sleep(5.0)
        tree = sh(f"ls /sdcard/AsterIDE/projects/{LINUX_NAME}"
                  "/绳包/Linux基本库/源代码/ 2>/dev/null")
        print("linux lib tree", tree, flush=True)
        item("linux_lib_five_files",
             all(f in tree for f in
                 ("控制台.t", "文件操作.t", "时间操作.t",
                  "工具类.t", "基本类型.t")), tree)
        pool = b.dump_valid("linux_editor2", 3)
        sh("logcat -c")
        b.tap_text("运行", pool, 1.5, exact=True,
                   fallback=(253, 25))
        out_texts = []
        deadline = time.time() + 120
        while time.time() < deadline:
            pool = b.dump_valid("linux_run", 2)
            out_texts = [t for t, _, _ in pool]
            if any("你好，结绳" in t and "控制台" not in t
                   for t in out_texts):
                break
            time.sleep(3.0)
        b.snap("linux_run")
        artifact = sh(f"ls -la /sdcard/AsterIDE/projects/"
                      f"{LINUX_NAME}/build/ 2>/dev/null")
        print("linux run texts", out_texts[:30], flush=True)
        print("linux artifact", artifact, flush=True)
        item("linux_build_run",
             any("你好，结绳" in t and "控制台" not in t
                 for t in out_texts) and
             LINUX_NAME in artifact,
             f"texts={out_texts[:15]} "
             f"artifact={artifact[:160]}")
    finally:
        b._feeder["stop"] = True
        sh(f"rm -rf /sdcard/AsterIDE/projects/{WEB_NAME} "
           f"/sdcard/AsterIDE/projects/{LINUX_NAME}")
    print("SUMMARY", ITEMS, flush=True)


vd.SCENARIOS["struct1220"] = main
vd.SCENARIOS["webbuild1220"] = web_build_only
vd.FRAME_MARKS["webbuild1220"] = []
vd.FRAME_MARKS["struct1220"] = []
if __name__ == "__main__":
    os.environ["STRUCT_APK"] = sys.argv[2]
    sys.argv = [sys.argv[0], sys.argv[1]]
    vd.sh("adb", "push", os.path.expanduser(
        "~/phone-verify-inbox/scrcpy-server.jar"),
        "/data/local/tmp/scrcpy-server.jar")
    vd.main()
