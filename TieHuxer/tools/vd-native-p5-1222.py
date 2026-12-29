#!/usr/bin/env python3
# Acceptance 2026-12-22: P5 stage 1 native plugin execution.
# Virtual display only, judge lock held by caller. Example
# native plugin (example.native-hello, bundle must carry
# example.native-hello.rmx next to this script) installed via
# the .rmx VIEW intent: approve card trust wording -> install ->
# enable -> editor dots menu hello (cold spawn) -> warm call ->
# crash item (worker dies, host alive) -> respawn -> disable
# (worker stopped, menu item gone) -> uninstall (Programs +
# private copy gone). Self-created NativeP5Judge project and
# the plugin are removed at end; user projects untouched.
import importlib.util
import os
import time
import xml.etree.ElementTree as ET

HERE = os.path.dirname(os.path.abspath(__file__))
spec = importlib.util.spec_from_file_location(
    "vd_tree1221", os.path.join(HERE, "vd-tree1221.py"))
tree = importlib.util.module_from_spec(spec)
spec.loader.exec_module(tree)
b = tree.b
vd = b.vd
p2 = b.p2

NAME = "NativeP5Judge"
BASE = f"/sdcard/AsterIDE/Projects/{NAME}"
PLUGIN_ID = "example.native-hello"
PLUGIN_NAME = "你好原生（示例插件）"
RMX_PHONE = "/sdcard/Download/example.native-hello.rmx"
ITEMS = {}


def item(n, ok, ev=""):
    ITEMS[n] = bool(ok)
    print(f"ITEM {n} {'PASS' if ok else 'FAIL'} {ev}", flush=True)


def sh(cmd):
    return vd.adb_shell(cmd)


def texts(pool):
    return [t for t, _, _ in pool]


def probe_lines(needle):
    return {ln for ln in b.probe_log().splitlines() if needle in ln}


def wait_new_probe(needle, before, tries=15):
    for _ in range(tries):
        if probe_lines(needle) - before:
            return True
        time.sleep(1.0)
    print("wait_new_probe timeout", needle,
          [ln[-120:] for ln in b.probe_log().splitlines()
           if "native_plugin" in ln][-8:], flush=True)
    return False


def raw_dump(label, tries=4):
    for attempt in range(tries):
        vd.adb_shell(f"uiautomator dump --display {vd.display_id} "
                     "/sdcard/ui-vd.xml")
        try:
            root = ET.parse("/sdcard/ui-vd.xml").getroot()
        except Exception as e:
            print("raw_dump parse fail", label, e, flush=True)
            time.sleep(0.6)
            continue
        nodes = list(root.iter("node"))
        root_b = b._bounds(nodes[0].get("bounds")) if nodes else None
        if root_b and (root_b[2] > vd.W or root_b[3] > vd.H):
            print(f"raw_dump {label} main-display discarded "
                  f"root={root_b}", flush=True)
            time.sleep(0.6)
            continue
        pool = []
        for node in nodes:
            t = node.get("text") or node.get("content-desc") or ""
            bb = b._bounds(node.get("bounds"))
            if t and bb:
                pool.append((t, tuple(v / vd.SCALE for v in bb),
                             node.get("package") or ""))
        print(f"UI {label} {[(t, tuple(round(v) for v in bb)) for t, bb, _ in pool][:40]}",
              flush=True)
        return pool
    print("UI", label, "EMPTY", flush=True)
    return []


def poll_dump(label, needle, tries=6, wait=0.9):
    pool = []
    for attempt in range(tries):
        pool = raw_dump(f"{label}_{attempt}")
        if b.has(needle, pool):
            return pool
        time.sleep(wait)
    return pool


def scroll_find(label, exact=True, swipes=6):
    pool = b.dump_valid("find_" + label)
    for _ in range(swipes):
        if b.pos(label, pool, exact=exact):
            return pool
        vd.swipe(205, 700, 205, 300, 1.1)
        pool = b.dump_valid("find_scroll_" + label)
    return pool


def dots_menu_item(label):
    """Open editor dots menu and tap a plugin item by label."""
    for attempt in range(3):
        vd.tap(388, 25, 1.6)
        pool = poll_dump("dots_menu", label, tries=4)
        if b.has(label, pool):
            b.tap_text(label, pool, 2.2, exact=True)
            return True
        print("dots menu miss", label, texts(pool)[:25], flush=True)
        vd.tap(200, 500, 0.9)
    return False


def install_plugin():
    local = os.path.join(HERE, "example.native-hello.rmx")
    print("rmx local", local, os.path.exists(local),
          os.path.getsize(local) if os.path.exists(local) else -1,
          flush=True)
    vd.sh("adb", "push", local, RMX_PHONE)
    out = sh("am start -W --display " + str(vd.display_id) +
             " -a android.intent.action.VIEW"
             f" -d file://{RMX_PHONE}"
             " -t application/octet-stream"
             " -n com.inanib.aster/.MainActivity")
    print("view intent", out, flush=True)
    time.sleep(3.0)
    pool = b.dump_valid("plugin_approve")
    joined = " ".join(texts(pool))
    item("approve_card_trust",
         b.has("批准安装插件？", pool) and b.has(PLUGIN_NAME, pool)
         and "完全信任" in joined and "不是安全沙箱" in joined,
         texts(pool)[:25])
    pool = scroll_find("批准并安装")
    b.tap_text("批准并安装", pool, 2.5, exact=True)
    prog = sh(f"ls /sdcard/AsterIDE/Programs/{PLUGIN_ID}/ "
              f"/sdcard/AsterIDE/Programs/{PLUGIN_ID}/package/ 2>&1")
    print("programs ls", prog, flush=True)
    item("plugin_installed",
         "program.json" in prog and "plugin.so" in prog,
         prog.replace("\n", " | ")[:300])
    pool = scroll_find(PLUGIN_NAME + "启用")
    p = b.pos(PLUGIN_NAME + "启用", pool, exact=True)
    print("enable switch", p, flush=True)
    if p:
        vd.tap(p[0], p[1], 2.0)
    pool = b.dump_valid("plugin_enabled")
    joined = " ".join(texts(pool))
    item("plugin_enabled",
         "原生档 worker 执行" in joined
         or b.pos(PLUGIN_NAME + "禁用", pool, exact=True) is not None,
         texts(pool)[:25])


def menu_calls():
    pool = b.open_project(NAME)
    item("editor_open", b.has("初始代码.t", pool), texts(pool)[:10])
    before = probe_lines("native_plugin invoke")
    tapped = dots_menu_item("你好原生…")
    ok = tapped and wait_new_probe("native_plugin invoke", before)
    lines = [ln for ln in b.probe_log().splitlines()
             if "native_plugin invoke" in ln]
    pool = raw_dump("after_hello")
    item("menu_hello_cold",
         ok and any("ok=1" in ln and "spawned=1" in ln
                    for ln in lines),
         lines[-2:])
    # Notification text is not in the uiautomator dump; the CSC
    # bridge toast queue (ProbeLog csc_bridge toast) retains it.
    toast = [ln for ln in b.probe_log().splitlines()
             if "csc_bridge toast" in ln]
    item("menu_hello_message",
         any("你好，原生插件" in ln for ln in toast), toast[-2:])
    # Warm call reuses the resident worker.
    before = probe_lines("native_plugin invoke")
    tapped = dots_menu_item("你好原生…")
    ok = tapped and wait_new_probe("native_plugin invoke", before)
    lines = [ln for ln in b.probe_log().splitlines()
             if "native_plugin invoke" in ln]
    item("menu_hello_warm",
         ok and "ok=1" in lines[-1] and "spawned=0" in lines[-1],
         lines[-1:])


def crash_and_respawn():
    before = probe_lines("native_plugin invoke")
    tapped = dots_menu_item("原生崩溃隔离测试")
    ok = tapped and wait_new_probe("native_plugin invoke", before)
    lines = [ln for ln in b.probe_log().splitlines()
             if "native_plugin invoke" in ln]
    pool = raw_dump("after_crash")
    item("crash_isolation",
         ok and "ok=0" in lines[-1]
         and b.has("初始代码.t", pool),
         lines[-1:] + texts(pool)[-8:])
    toast = [ln for ln in b.probe_log().splitlines()
             if "csc_bridge toast" in ln]
    item("crash_message_named",
         any("进程已退出" in ln for ln in toast), toast[-2:])
    before = probe_lines("native_plugin invoke")
    tapped = dots_menu_item("你好原生…")
    ok = tapped and wait_new_probe("native_plugin invoke", before)
    lines = [ln for ln in b.probe_log().splitlines()
             if "native_plugin invoke" in ln]
    item("respawn_after_crash",
         ok and "ok=1" in lines[-1] and "spawned=1" in lines[-1],
         lines[-1:])


def disable_and_uninstall():
    pool = b.bottom_nav("插件")
    pool = scroll_find(PLUGIN_NAME + "禁用")
    p = b.pos(PLUGIN_NAME + "禁用", pool, exact=True)
    print("disable switch", p, flush=True)
    before = probe_lines("native_plugin stopped")
    if p:
        vd.tap(p[0], p[1], 2.0)
    item("disable_stops_worker",
         wait_new_probe("native_plugin stopped", before, tries=6),
         [ln for ln in b.probe_log().splitlines()
          if "native_plugin stopped" in ln][-2:])
    # Menu item must leave the dots menu once disabled.
    pool = b.open_project(NAME)
    vd.tap(388, 25, 1.6)
    pool = poll_dump("dots_after_disable", "保存", tries=4)
    item("disabled_menu_item_gone",
         not b.has("你好原生…", pool), texts(pool)[:25])
    vd.tap(200, 500, 0.9)
    # Uninstall from the plugin card (target this card only).
    pool = b.bottom_nav("插件")
    target = None
    for swipe in range(8):
        name_p = b.pos(PLUGIN_NAME, pool, exact=True)
        if name_p:
            cands = [(bb, (bb[0] + bb[2]) / 2, (bb[1] + bb[3]) / 2)
                     for t, bb, _ in pool if t == "卸载"
                     and name_p[1] < (bb[1] + bb[3]) / 2
                     < name_p[1] + 320]
            print("uninstall card", name_p, "cands", cands,
                  flush=True)
            if cands:
                target = (cands[0][1], cands[0][2])
                break
        vd.swipe(205, 700, 205, 300, 1.1)
        pool = b.dump_valid("uninstall_find")
    if not target:
        item("plugin_uninstalled", False, "no 卸载 button in card")
        return
    vd.tap(target[0], target[1], 1.8)
    pool = scroll_find("卸载保留数据", swipes=4)
    b.tap_text("卸载保留数据", pool, 2.2, exact=True)
    prog = sh(f"ls /sdcard/AsterIDE/Programs/{PLUGIN_ID} 2>&1")
    private = sh("su -c 'ls /data/data/com.inanib.aster/files/"
                 f"native-plugins/{PLUGIN_ID} 2>&1'")
    print("after uninstall programs:", prog, "private:", private,
          flush=True)
    item("plugin_uninstalled",
         "No such" in prog and "No such" in private,
         (prog + " | " + private)[:300])


def scenario():
    b.try_screencap()
    if not b._screencap_ok:
        b.start_feeder()
        time.sleep(2.0)
    main_before = sh("dumpsys activity activities | "
                     "grep topResumedActivity")
    try:
        sh("am force-stop com.inanib.aster")
        # Residue from a previous failed round must not collide.
        sh(f"rm -rf /sdcard/AsterIDE/Programs/{PLUGIN_ID} {BASE} "
           f"{RMX_PHONE}; true")
        p2.make_project(NAME, ["类 启动窗口 : 窗口", "结束 类"],
                        "com.inanib.nativep5judge")
        sh("printf '%s' '{\"name\":\"NativeP5Judge\","
           "\"typeId\":\"cn.tiecode.android\","
           "\"app_name\":\"NativeP5Judge\","
           "\"app_pkg\":\"com.inanib.nativep5judge\"}' > "
           f"{BASE}/project.json")
        b.launch_home()
        sh("logcat -c")
        install_plugin()
        menu_calls()
        crash_and_respawn()
        disable_and_uninstall()
    finally:
        b._feeder["stop"] = True
        sh(f"rm -rf {BASE} {RMX_PHONE} /sdcard/ui-vd.xml; true")
        print("cleaned; projects:",
              sh("ls /sdcard/AsterIDE/Projects"), flush=True)
        print("programs:", sh("ls /sdcard/AsterIDE/Programs"),
              flush=True)
        print("main_before", main_before, flush=True)
        print("main_after", sh("dumpsys activity activities | "
                               "grep topResumedActivity"),
              flush=True)
    print("ITEMS_SUMMARY", ITEMS, flush=True)
    failed = [k for k, v in ITEMS.items() if not v]
    print("NATIVE_P5_DONE failed=", failed, flush=True)


vd.SCENARIOS["native_p5_1222"] = scenario
vd.FRAME_MARKS["native_p5_1222"] = []
if __name__ == "__main__":
    import sys
    if len(sys.argv) < 2:
        sys.argv = [sys.argv[0], "native_p5_1222"]
    vd.sh("adb", "push", os.path.expanduser(
        "~/phone-verify-inbox/scrcpy-server.jar"),
        "/data/local/tmp/scrcpy-server.jar")
    vd.main()
