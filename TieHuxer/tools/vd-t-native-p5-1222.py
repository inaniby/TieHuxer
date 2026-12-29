#!/usr/bin/env python3
# Acceptance (prepared 2026-12-22, NOT run by author): .t native
# plugin example (example.t-native-hello) + C example regression
# (example.native-hello). Virtual display only; judge lock held
# by caller (device-judge-lock). Bundle must carry next to this
# script: vd-tree1221.py (+ its vd-batch1220.py chain),
# example.t-native-hello.rmx (built by plugin-sdk/native/
# build-t-native-hello.sh with $ASTER = compiler-branch aster),
# example.native-hello.rmx (existing C example).
#
# Flow per plugin: .rmx VIEW intent -> approve card trust
# wording （完全信任/不是安全沙箱） -> install -> enable ->
# editor dots menu hello -> (.t only) host callback item ->
# crash item (worker dies, host alive) -> hello respawn ->
# disable (worker stopped, menu item gone) -> uninstall
# (Programs + private copy gone). Self-created TNativeP5Judge
# project and both plugins removed at end; user projects and
# main display untouched (all taps on the virtual display).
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

NAME = "TNativeP5Judge"
BASE = f"/sdcard/AsterIDE/Projects/{NAME}"
ITEMS = {}

T_PLUGIN = {
    "tag": "t",
    "id": "example.t-native-hello",
    "name": "你好 .t 原生（示例插件）",
    "rmx": "example.t-native-hello.rmx",
    "hello_item": "你好 .t 原生…",
    "hello_toast": "你好，.t 原生插件",
    "host_item": ".t 原生 host 服务演示",
    "crash_item": ".t 原生崩溃隔离测试",
}
C_PLUGIN = {
    "tag": "c",
    "id": "example.native-hello",
    "name": "你好原生（示例插件）",
    "rmx": "example.native-hello.rmx",
    "hello_item": "你好原生…",
    "hello_toast": "你好，原生插件",
    "host_item": None,
    "crash_item": "原生崩溃隔离测试",
}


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


def toast_lines():
    return [ln for ln in b.probe_log().splitlines()
            if "csc_bridge toast" in ln]


def install_plugin(plug):
    tag = plug["tag"]
    local = os.path.join(HERE, plug["rmx"])
    print("rmx local", local, os.path.exists(local),
          os.path.getsize(local) if os.path.exists(local) else -1,
          flush=True)
    item(f"{tag}_rmx_present", os.path.exists(local), local)
    rmx_phone = f"/sdcard/Download/{plug['rmx']}"
    vd.sh("adb", "push", local, rmx_phone)
    out = sh("am start -W --display " + str(vd.display_id) +
             " -a android.intent.action.VIEW"
             f" -d file://{rmx_phone}"
             " -t application/octet-stream"
             " -n com.inanib.aster/.MainActivity")
    print("view intent", out, flush=True)
    time.sleep(3.0)
    pool = b.dump_valid(f"{tag}_plugin_approve")
    joined = " ".join(texts(pool))
    item(f"{tag}_approve_card_trust",
         b.has("批准安装插件？", pool) and b.has(plug["name"], pool)
         and "完全信任" in joined and "不是安全沙箱" in joined,
         texts(pool)[:25])
    pool = scroll_find("批准并安装")
    b.tap_text("批准并安装", pool, 2.5, exact=True)
    prog = sh(f"ls /sdcard/AsterIDE/Programs/{plug['id']}/ "
              f"/sdcard/AsterIDE/Programs/{plug['id']}/package/ 2>&1")
    print("programs ls", prog, flush=True)
    item(f"{tag}_plugin_installed",
         "program.json" in prog and "plugin.so" in prog,
         prog.replace("\n", " | ")[:300])
    pool = scroll_find(plug["name"] + "启用")
    p = b.pos(plug["name"] + "启用", pool, exact=True)
    print("enable switch", p, flush=True)
    if p:
        vd.tap(p[0], p[1], 2.0)
    pool = b.dump_valid(f"{tag}_plugin_enabled")
    joined = " ".join(texts(pool))
    item(f"{tag}_plugin_enabled",
         "原生档 worker 执行" in joined
         or b.pos(plug["name"] + "禁用", pool, exact=True) is not None,
         texts(pool)[:25])


def menu_hello(plug, suffix):
    before = probe_lines("native_plugin invoke")
    tapped = dots_menu_item(plug["hello_item"])
    ok = tapped and wait_new_probe("native_plugin invoke", before)
    lines = [ln for ln in b.probe_log().splitlines()
             if "native_plugin invoke" in ln]
    item(f"{plug['tag']}_menu_hello_{suffix}",
         ok and bool(lines) and "ok=1" in lines[-1]
         and plug["id"] in lines[-1],
         lines[-2:])
    item(f"{plug['tag']}_menu_hello_{suffix}_message",
         any(plug["hello_toast"] in ln for ln in toast_lines()),
         toast_lines()[-2:])


def host_callback(plug):
    before = probe_lines("native_host_call")
    tapped = dots_menu_item(plug["host_item"])
    ok = tapped and wait_new_probe("native_host_call", before)
    time.sleep(1.2)
    ops = [ln for ln in b.probe_log().splitlines()
           if "native_host_call ok=1" in ln
           and plug["id"] in ln]
    item(f"{plug['tag']}_host_callback_ops",
         ok and any("op=project.info" in ln for ln in ops)
         and any("op=progress.report" in ln for ln in ops)
         and any("op=diagnostics.report" in ln for ln in ops),
         ops[-4:])
    item(f"{plug['tag']}_host_callback_message",
         any("host 服务演示完成" in ln for ln in toast_lines()),
         toast_lines()[-2:])


def crash_and_respawn(plug):
    before = probe_lines("native_plugin invoke")
    tapped = dots_menu_item(plug["crash_item"])
    ok = tapped and wait_new_probe("native_plugin invoke", before)
    lines = [ln for ln in b.probe_log().splitlines()
             if "native_plugin invoke" in ln]
    pool = raw_dump(f"{plug['tag']}_after_crash")
    item(f"{plug['tag']}_crash_isolation",
         ok and bool(lines) and "ok=0" in lines[-1]
         and b.has("初始代码.t", pool),
         lines[-1:] + texts(pool)[-8:])
    item(f"{plug['tag']}_crash_message_named",
         any("进程已退出" in ln for ln in toast_lines()),
         toast_lines()[-2:])
    menu_hello(plug, "respawn")


def disable_and_uninstall(plug):
    tag = plug["tag"]
    pool = b.bottom_nav("插件")
    pool = scroll_find(plug["name"] + "禁用")
    p = b.pos(plug["name"] + "禁用", pool, exact=True)
    print("disable switch", p, flush=True)
    before = probe_lines("native_plugin stopped")
    if p:
        vd.tap(p[0], p[1], 2.0)
    item(f"{tag}_disable_stops_worker",
         wait_new_probe("native_plugin stopped", before, tries=6),
         [ln for ln in b.probe_log().splitlines()
          if "native_plugin stopped" in ln][-2:])
    pool = b.open_project(NAME)
    vd.tap(388, 25, 1.6)
    pool = poll_dump(f"{tag}_dots_after_disable", "保存", tries=4)
    item(f"{tag}_disabled_menu_item_gone",
         not b.has(plug["hello_item"], pool), texts(pool)[:25])
    vd.tap(200, 500, 0.9)
    pool = b.bottom_nav("插件")
    target = None
    for swipe in range(8):
        name_p = b.pos(plug["name"], pool, exact=True)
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
        pool = b.dump_valid(f"{tag}_uninstall_find")
    if not target:
        item(f"{tag}_plugin_uninstalled", False,
             "no 卸载 button in card")
        return
    vd.tap(target[0], target[1], 1.8)
    pool = scroll_find("卸载保留数据", swipes=4)
    b.tap_text("卸载保留数据", pool, 2.2, exact=True)
    prog = sh(f"ls /sdcard/AsterIDE/Programs/{plug['id']} 2>&1")
    private = sh("su -c 'ls /data/data/com.inanib.aster/files/"
                 f"native-plugins/{plug['id']} 2>&1'")
    print("after uninstall programs:", prog, "private:", private,
          flush=True)
    item(f"{tag}_plugin_uninstalled",
         "No such" in prog and "No such" in private,
         (prog + " | " + private)[:300])


def run_plugin(plug):
    install_plugin(plug)
    pool = b.open_project(NAME)
    item(f"{plug['tag']}_editor_open",
         b.has("初始代码.t", pool), texts(pool)[:10])
    menu_hello(plug, "cold")
    if plug["host_item"]:
        host_callback(plug)
    crash_and_respawn(plug)
    disable_and_uninstall(plug)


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
        sh(f"rm -rf /sdcard/AsterIDE/Programs/{T_PLUGIN['id']} "
           f"/sdcard/AsterIDE/Programs/{C_PLUGIN['id']} {BASE} "
           f"/sdcard/Download/{T_PLUGIN['rmx']} "
           f"/sdcard/Download/{C_PLUGIN['rmx']}; true")
        p2.make_project(NAME, ["类 启动窗口 : 窗口", "结束 类"],
                        "com.inanib.tnativep5judge")
        sh("printf '%s' '{\"name\":\"TNativeP5Judge\","
           "\"typeId\":\"cn.tiecode.android\","
           "\"app_name\":\"TNativeP5Judge\","
           "\"app_pkg\":\"com.inanib.tnativep5judge\"}' > "
           f"{BASE}/project.json")
        b.launch_home()
        sh("logcat -c")
        run_plugin(T_PLUGIN)
        run_plugin(C_PLUGIN)
    finally:
        b._feeder["stop"] = True
        sh(f"rm -rf {BASE} /sdcard/Download/{T_PLUGIN['rmx']} "
           f"/sdcard/Download/{C_PLUGIN['rmx']} "
           "/sdcard/ui-vd.xml; true")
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
    print("T_NATIVE_P5_DONE failed=", failed, flush=True)


vd.SCENARIOS["t_native_p5_1222"] = scenario
vd.FRAME_MARKS["t_native_p5_1222"] = []
if __name__ == "__main__":
    import sys
    if len(sys.argv) < 2:
        sys.argv = [sys.argv[0], "t_native_p5_1222"]
    vd.sh("adb", "push", os.path.expanduser(
        "~/phone-verify-inbox/scrcpy-server.jar"),
        "/data/local/tmp/scrcpy-server.jar")
    vd.main()
