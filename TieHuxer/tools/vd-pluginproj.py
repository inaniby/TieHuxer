#!/usr/bin/env python3
# Plugin project verify (2026-12-19): create 结绳插件工程 via UI,
# 调试运行 dev-install, dots-menu action, dev hot reload.
import importlib.util, os, re, sys, time
HERE = os.path.dirname(os.path.abspath(__file__))
spec = importlib.util.spec_from_file_location(
    "vd_runconfig", os.path.join(HERE, "vd-runconfig.py"))
rc = importlib.util.module_from_spec(spec); spec.loader.exec_module(rc)
vd, p2 = rc.vd, rc.p2
check, has = rc.check, rc.has
NAME = "我的插件PP"
PID = "example.my-plugin"

def exact_pos(needle, pool):
    for text, bounds in pool:
        if text == needle and bounds:
            m = re.match(r"\[(\d+),(\d+)\]\[(\d+),(\d+)\]", bounds)
            if m:
                x0, y0, x1, y1 = (int(v) / vd.SCALE for v in m.groups())
                return ((x0 + x1) / 2, (y0 + y1) / 2)
    return None

def trigger_menu(expect):
    vd.tap_text("更多", 1.5, fallback=(390, 25))
    pool = rc.dump_retry("pp_dots")
    check("menu_item", has("我的动作…", pool),
          str([t for t, _ in pool][:30]))
    vd.tap_text("我的动作…", 0.6)
    seen = False
    for _ in range(8):
        pool = rc.dump_retry("pp_after", tries=2)
        if has(expect, pool):
            seen = True; break
        time.sleep(0.3)
    return seen

def scenario():
    vd.adb_shell("logcat -c")
    vd.adb_shell(f"rm -rf /sdcard/AsterIDE/projects/{NAME} "
                 f"/sdcard/AsterIDE/plugins/packages/{PID} "
                 f"/sdcard/AsterIDE/plugins/dev/{PID}")
    try:
        vd.launch("com.inanib.aster"); time.sleep(4.0)
        vd.tap(351, 838, 1.5)
        vd.tap_text("创建工程", 1.8, fallback=(205, 664))
        pool = rc.dump_retry("pp_create")
        b = p2.bounds_of("结绳安卓工程", pool)
        if b:
            vd.tap((b[0] + b[2]) / 2, (b[1] + b[3]) / 2, 1.6)
        pool = rc.dump_retry("pp_types")
        check("plugin_type_listed", has("结绳插件工程", pool),
              str([t for t, _ in pool if "工程" in t]))
        vd.tap_text("结绳插件工程", 1.6)
        pool = rc.dump_retry("pp_form")
        texts = [t for t, _ in pool]
        check("create_fields", has("插件标识", pool) and has("插件名称", pool)
              and has("example.my-plugin", pool), str(texts[:25]))
        pos = exact_pos("我的插件", pool)
        if pos:
            vd.tap(pos[0], pos[1], 1.2)
            p2.type_text("PP"); p2.key(66); time.sleep(0.8)
        vd.tap(205, 60, 0.8)
        pool = rc.dump_retry("pp_form_named")
        pos = exact_pos("创建", pool)
        for _ in range(3):
            if pos: break
            vd.swipe(205, 820, 205, 560, 1.2)
            pool = rc.dump_retry("pp_form_scrolled")
            pos = exact_pos("创建", pool)
        if pos: vd.tap(pos[0], pos[1], 3.0)
        else: vd.tap(205, 720, 3.0)
        meta = vd.adb_shell(
            f"cat /sdcard/AsterIDE/projects/{NAME}/project.meta 2>/dev/null")
        files = vd.adb_shell(f"ls /sdcard/AsterIDE/projects/{NAME} 2>&1")
        src = vd.adb_shell(
            f"ls /sdcard/AsterIDE/projects/{NAME}/源代码 2>&1")
        manifest = vd.adb_shell(
            f"cat /sdcard/AsterIDE/projects/{NAME}/META-INF/program.json")
        check("ui_create_plugin_project",
              "tiehuxer.plugin" in meta and "源代码" in files
              and "绳包" in files and "META-INF" in files
              and "main.t" in src
              and "main.t" not in files.split()
              and '"main": "源代码/main.t"' in manifest,
              meta.replace("\n", " | ") + " // " + files
              + " // 源代码: " + src)
        pool = rc.dump_retry("pp_editor")
        check("editor_main_t", has("main.t", pool),
              str([t for t, _ in pool][:20]))
        # 调试运行 (default run config for plugin type)
        vd.tap_text("运行", 1.5, fallback=(253, 25))
        ok = p2.wait_probe("plugin_project dev ok=1", 90)
        check("dev_run_probe", ok, p2.probe_log()[-500:])
        time.sleep(2.0)
        pool = rc.dump_retry("pp_after_dev")
        check("run_config_title", has("调试运行", pool),
              str([t for t, _ in pool][:15]))
        seen = trigger_menu("你好，插件！")
        ok = p2.wait_probe(f"script_plugin invoke id={PID}", 30)
        check("menu_action_ran", ok and "ok=1" in p2.probe_log(),
              p2.probe_log()[-500:])
        check("menu_notification", seen, "")
        # Hot reload: edit dev source, trigger again.
        vd.adb_shell(
            f"sed -i 's/你好，插件！/热重载OK/' "
            f"/sdcard/AsterIDE/plugins/dev/{PID}/main.t")
        seen2 = trigger_menu("热重载OK")
        check("hot_reload_notification", seen2, p2.probe_log()[-500:])
        vd.mark("pp_done")
    finally:
        vd.adb_shell(f"rm -rf /sdcard/AsterIDE/projects/{NAME} "
                     f"/sdcard/AsterIDE/plugins/packages/{PID} "
                     f"/sdcard/AsterIDE/plugins/dev/{PID} "
                     f"/sdcard/ui-vd.xml")
    print("RESULTS", p2.RESULTS, flush=True)

vd.SCENARIOS["pluginproj"] = scenario
vd.FRAME_MARKS["pluginproj"] = ["pp_done"]
if __name__ == "__main__":
    sys.argv = [sys.argv[0], "pluginproj"]
    vd.sh("adb", "push", os.path.expanduser(
        "~/phone-verify-inbox/scrcpy-server.jar"),
        "/data/local/tmp/scrcpy-server.jar")
    vd.main()
