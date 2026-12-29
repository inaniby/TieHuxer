#!/usr/bin/env python3
# P3 verify (2026-12-19): builtin cn-manager pluginization +
# script sandbox execution, virtual display only, own projects
# (我的应用P3A / 我的网页P3W / 我的Linux工程P3L) and the example
# hello-menu plugin; cleaned up afterwards.
# Precondition (host side): example plugin files pushed to
# /sdcard/AsterIDE/import/hello-menu-p3/ (META-INF/program.json,
# main.t) and the debug APK installed.
import importlib.util
import os
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
spec = importlib.util.spec_from_file_location(
    "vd_runconfig", os.path.join(HERE, "vd-runconfig.py"))
rc = importlib.util.module_from_spec(spec)
spec.loader.exec_module(rc)
vd, p2 = rc.vd, rc.p2
check, has = rc.check, rc.has

PROJECTS = ["我的应用P3A", "我的网页P3W", "我的Linux工程P3L"]


def exact_pos(needle, pool):
    for text, bounds in pool:
        if text == needle and bounds:
            import re
            m = re.match(r"\[(\d+),(\d+)\]\[(\d+),(\d+)\]", bounds)
            if m:
                x0, y0, x1, y1 = (int(v) / vd.SCALE for v in m.groups())
                return ((x0 + x1) / 2, (y0 + y1) / 2)
    return None


def create_project(type_name, default_name, suffix, expect_meta):
    vd.launch("com.inanib.aster")
    time.sleep(3.6)
    vd.tap(351, 838, 1.5)  # FAB -> 选择方式
    vd.tap_text("创建工程", 1.8, fallback=(205, 664))
    pool = rc.dump_retry("p3_create")
    b = p2.bounds_of("结绳安卓工程", pool) or p2.bounds_of(type_name, pool)
    if b:
        vd.tap((b[0] + b[2]) / 2, (b[1] + b[3]) / 2, 1.6)
    else:
        vd.tap(280, 175, 1.6)
    pool = rc.dump_retry("p3_types")
    check(f"types_list_{suffix}",
          has("结绳安卓工程", pool) and has("结绳网页工程", pool)
          and has("结绳Linux工程", pool),
          str([t for t, _ in pool if "工程" in t]))
    vd.tap_text(type_name, 1.6, fallback=(220, 285))
    pool = rc.dump_retry("p3_create_" + suffix)
    pos = exact_pos(default_name, pool)
    if pos:
        vd.tap(pos[0], pos[1], 1.2)
        p2.type_text(suffix)
        p2.key(66)  # enter / dismiss keyboard-ish
        time.sleep(0.8)
    vd.tap(205, 60, 0.8)  # title area: dismiss keyboard, stay on form
    pool = rc.dump_retry("p3_create_named_" + suffix)
    pos = exact_pos("创建", pool)
    for attempt in range(3):
        if pos and has(type_name, pool):
            break
        # android form is longer: scroll the create button in,
        # verifying the form identity after each scroll
        vd.swipe(205, 820, 205, 560, 1.2)
        pool = rc.dump_retry("p3_create_scrolled_" + suffix)
        pos = exact_pos("创建", pool)
    print("create_form", suffix, [t for t, _ in pool][:20],
          flush=True)
    if pos:
        vd.tap(pos[0], pos[1], 3.0)
    else:
        vd.tap(205, 720, 3.0)
    name = default_name + suffix
    meta = vd.adb_shell(
        f"cat /sdcard/AsterIDE/projects/{name}/project.meta 2>/dev/null")
    print("meta", name, meta.replace("\n", " | "), flush=True)
    check(f"ui_create_{suffix}", expect_meta in meta,
          meta.replace("\n", " | "))
    pool = rc.dump_retry("p3_editor_" + suffix)
    check(f"editor_open_{suffix}", has("初始代码.t", pool),
          str([t for t, _ in pool][:20]))
    return pool


def scenario():
    vd.adb_shell("logcat -c")
    for name in PROJECTS:
        vd.adb_shell(f"rm -rf /sdcard/AsterIDE/projects/{name}")
    # Builtin restore: delete a materialized builtin file, launch,
    # it must come back (THP-13).
    vd.adb_shell("rm -f /sdcard/AsterIDE/plugins/builtin/"
                 "tiehuxer.builtin.cn-manager/main.t")
    vd.launch("com.inanib.aster")
    time.sleep(3.6)
    restored = vd.adb_shell(
        "ls /sdcard/AsterIDE/plugins/builtin/"
        "tiehuxer.builtin.cn-manager/ 2>&1")
    check("builtin_file_restored",
          "main.t" in restored and "META-INF" in restored, restored)
    check("builtin_restore_probe",
          "builtin_plugin_restored" in p2.probe_log()
          or "main.t" in restored,
          p2.probe_log()[-400:])

    # Three types create via builtin manager declarations.
    create_project("结绳安卓工程", "我的应用", "P3A", "tiecode.android")
    create_project("结绳网页工程", "我的网页", "P3W", "tiecode.web")
    create_project("结绳Linux工程", "我的Linux工程", "P3L",
                   "tiecode.linux")

    # Plugin page: builtin card, no uninstall for it, dev mode row.
    vd.launch("com.inanib.aster")
    time.sleep(3.6)
    vd.tap_text("插件", 2.0, fallback=(300, 850))
    pool = rc.dump_retry("p3_plugin_page")
    vd.mark("p3_plugin_page")
    texts = [t for t, _ in pool]
    check("builtin_card_from_manifest",
          has("结绳中文系列项目管理器", pool)
          and has("内置插件不可卸载/删除，文件被删自动恢复", pool)
          and has("插件开发模式", pool),
          str(texts[:30]))

    # Import example hello-menu from import dir, approve, enable.
    # The import entry opens via the ⋮ on a builtin card (original
    # form); fall back to any 导入 text.
    if not has("导入插件", pool):
        vd.tap_text("结绳Linux工程SDL3插件菜单", 1.5,
                    fallback=(390, 620))
        pool = rc.dump_retry("p3_import_open")
    check("import_card", has("导入插件", pool),
          str([t for t, _ in pool][:30]))
    vd.tap_text("导入 hello-menu-p3", 1.8, fallback=(205, 500))
    pool = rc.dump_retry("p3_pending")
    if not has("批准并安装", pool):
        vd.tap_text("hello-menu-p3", 1.8, fallback=(205, 500))
        pool = rc.dump_retry("p3_pending2")
    check("approve_card", has("批准并安装", pool)
          and has("你好菜单（示例插件）", pool),
          str([t for t, _ in pool][:30]))
    vd.tap_text("批准并安装", 2.0, fallback=(205, 700))
    pool = rc.dump_retry("p3_installed")
    check("hello_installed", has("你好菜单（示例插件）", pool),
          str([t for t, _ in pool][:30]))
    # Enable switch semantics: "<name>启用" when off.
    vd.tap_text("你好菜单（示例插件）启用", 1.8, fallback=(370, 400))
    pool = rc.dump_retry("p3_enabled")
    print("enabled pool", [t for t, _ in pool][:30], flush=True)

    # Menu action in the android project editor.
    pool = p2.open_editor("我的应用P3A")
    vd.tap_text("更多", 1.5, fallback=(390, 25))
    pool = rc.dump_retry("p3_dots")
    vd.mark("p3_dots")
    check("hello_in_dots_menu", has("你好菜单…", pool),
          str([t for t, _ in pool][:30]))
    vd.tap_text("你好菜单…", 0.6)
    # notification auto-dismisses after 2.5s: poll dumps fast
    pool = []
    seen = False
    for _ in range(6):
        pool = rc.dump_retry("p3_after_action", tries=2)
        if has("你好，插件！", pool):
            seen = True
            break
        time.sleep(0.3)
    vd.mark("p3_after_action")
    ok = p2.wait_probe("script_plugin invoke id=example.hello-menu", 30)
    log = p2.probe_log()
    check("hello_action_ran", ok and "ok=1" in log, log[-600:])
    check("hello_notification", seen,
          str([t for t, _ in pool][:25]))

    # Cleanup own projects + example plugin install.
    for name in PROJECTS:
        vd.adb_shell(f"rm -rf /sdcard/AsterIDE/projects/{name}")
    vd.adb_shell("rm -rf /sdcard/AsterIDE/import/hello-menu-p3 "
                 "/sdcard/AsterIDE/plugins/packages/example.hello-menu "
                 "/sdcard/ui-vd.xml")
    print("RESULTS", p2.RESULTS, flush=True)


vd.SCENARIOS["p3"] = scenario
vd.FRAME_MARKS["p3"] = ["p3_plugin_page", "p3_dots", "p3_after_action"]
if __name__ == "__main__":
    sys.argv = [sys.argv[0], "p3"]
    vd.sh("adb", "push", os.path.expanduser(
        "~/phone-verify-inbox/scrcpy-server.jar"),
        "/data/local/tmp/scrcpy-server.jar")
    vd.main()
