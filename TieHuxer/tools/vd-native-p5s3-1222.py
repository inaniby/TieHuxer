#!/usr/bin/env python3
# Acceptance 2026-12-22: P5 stage 3 native completion/toolchain/designer-snapshot.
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

NAME = "NativeP5S3Judge"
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


def toast_lines():
    return [ln for ln in b.probe_log().splitlines()
            if "csc_bridge toast" in ln]


def designer_snapshot(label, expect_loaded):
    before = probe_lines("native_host_call")
    tapped = dots_menu_item("原生设计器快照")
    ok = tapped and wait_new_probe("native_host_call", before)
    time.sleep(1.2)
    ops = [ln for ln in b.probe_log().splitlines()
           if "native_host_call ok=1 op=designer.snapshot" in ln]
    toast = toast_lines()
    item(label,
         ok and bool(ops)
         and any(f"设计器快照：loaded={expect_loaded}" in ln
                 for ln in toast),
         (ops[-2:], toast[-2:]))


def select_run_config(label):
    """Tap 运行配置 segment, wait for a sheet row (y>200; the
    top-bar title alone must not satisfy the poll), tap row.
    If the sheet never renders rows but the title already is
    the target config, tap 运行 instead."""
    for attempt in range(4):
        vd.tap(140, 25, 1.8)
        for _ in range(5):
            pool = raw_dump("runcfg_sheet")
            rows = [((bb[0] + bb[2]) / 2, (bb[1] + bb[3]) / 2)
                    for t, bb, _ in pool
                    if t == label and bb[1] > 200]
            if rows:
                row = max(rows, key=lambda c: c[1])
                print("runcfg row", label, row, flush=True)
                vd.tap(row[0], row[1], 2.4)
                return True
            time.sleep(0.8)
        pool = b.dump_valid("runcfg_retry")
        title = [t for t, bb, _ in pool
                 if bb[1] < 50 and 42 < bb[0] < 231]
        print("runcfg title", title, flush=True)
        if label in title:
            vd.tap(252, 25, 2.4)  # 运行
            return True
    return False


def open_designer_via_runcfg():
    pool = b.dump_valid("editor_for_runcfg")
    if b.has("退出选择", pool):
        b.tap_text("退出选择", pool, 1.4, exact=True)
        pool = b.dump_valid("editor_selection_off")
    opens_before = b.probe_log().count("designer_open file=")
    select_run_config("更新到设计器")
    pool = poll_dump("designer_open", "设计布局", tries=8)
    item("designer_open",
         b.probe_log().count("designer_open file=") > opens_before
         and b.has("设计布局", pool),
         texts(pool)[:20])
    # Back to editor (clean exit).
    for _ in range(3):
        pool = b.dump_valid("designer_back")
        if b.has("初始代码.t", pool) and not b.has("设计布局", pool):
            break
        if b.pos("‹ 返回", pool, exact=True):
            b.tap_text("‹ 返回", pool, 1.8, exact=True)
        else:
            vd.tap(33, 24, 1.8)
        time.sleep(0.8)
    pool = poll_dump("editor_after_designer", "初始代码.t", tries=6)
    print("editor after designer", texts(pool)[:15], flush=True)


def completion():
    pool = b.open_project(NAME)
    vd.tap(150, 190, 1.0)
    b.key(123, 0.5)  # MOVE_END
    b.key(66, 0.8)   # ENTER
    p2.type_text("yuansheng")
    time.sleep(1.5)
    pool = poll_dump("completion_yuansheng", "原生静态符号", tries=5)
    for _ in range(3):
        if b.has("原生动态补全", pool):
            break
        anchor = (b.pos("原生静态符号", pool, exact=True)
                  or b.pos("原生动态补全", pool, exact=True))
        if not anchor:
            break
        vd.swipe(anchor[0], anchor[1], anchor[0], anchor[1] - 70, 0.8)
        pool = poll_dump("completion_scrolled", "原生动态补全",
                         tries=4)
    if not b.has("原生动态补全", pool):
        for _ in range(10):
            pp = b.pos("补全", pool, exact=True, ymin=760)
            if pp and pp[0] < 340:
                vd.tap(pp[0], pp[1], 2.0)
                break
            vd.swipe(300, 877, 180, 877, 0.8)
            pool = raw_dump("completion_bar")
        pool = poll_dump("completion_invoked", "原生动态补全", tries=6)
    item("native_completion_candidate",
         b.has("原生动态补全", pool),
         texts(pool)[:30])
    item("native_completion_context_probe",
         any("native_completion invoke id=" + PLUGIN_ID + " ok=1" in ln
             for ln in b.probe_log().splitlines())
         and any("native_host_call ok=1 op=complete.context" in ln
                 for ln in b.probe_log().splitlines()),
         [ln for ln in b.probe_log().splitlines()
          if "native_completion" in ln][-3:])
    if b.has("原生动态补全", pool):
        b.tap_text("原生动态补全", pool, 1.8, exact=True)
        sh(f"input -d {vd.display_id} keycombination 113 47")
        time.sleep(1.0)
        content = sh(f"cat {BASE}/源代码/初始代码.t")
        if "原生动态补全" not in content:
            vd.tap(388, 25, 1.6)
            pool = b.dump_valid("dots_save_completion")
            b.tap_text("保存", pool, 1.8, exact=True)
            content = sh(f"cat {BASE}/源代码/初始代码.t")
        item("native_completion_insert",
             "原生动态补全" in content,
             content.replace(chr(10), " | ")[-200:])
    else:
        item("native_completion_insert", False, "no candidate")


TC_NAME = "NativeP5S3Toolchain"
TC_BASE = f"/sdcard/AsterIDE/Projects/{TC_NAME}"


def toolchain():
    sh(f"mkdir -p {TC_BASE}/源代码")
    sh("printf '%s' '类 启动窗口 : 窗口\\n结束 类\\n' > "
       f"{TC_BASE}/源代码/初始代码.t")
    sh("printf '%s' '{\"name\":\"" + TC_NAME + "\","
       "\"typeId\":\"example.native-hello.type\","
       "\"app_name\":\"" + TC_NAME + "\","
       "\"app_pkg\":\"com.inanib.nativep5s3toolchain\"}' > "
       f"{TC_BASE}/project.json")
    pool = b.open_project(TC_NAME)
    item("toolchain_project_open", b.has("初始代码.t", pool),
         texts(pool)[:15])
    before = probe_lines("toolchain_build done")
    select_run_config("原生工具链构建")
    ok = wait_new_probe("toolchain_build done", before, tries=20)
    lines = [ln for ln in b.probe_log().splitlines()
             if "toolchain_build" in ln]
    item("toolchain_build_probe",
         ok and any("toolchain_build done" in ln and "ok=1" in ln
                    and "provider=" + PLUGIN_ID in ln for ln in lines),
         lines[-4:])
    content = sh(f"cat {TC_BASE}/build/toolchain-native-hello/"
                 "native-hello-output.txt 2>&1")
    item("toolchain_output_file",
         "built by native-hello toolchain" in content,
         content[:200])
    item("toolchain_host_ops",
         any("native_host_call ok=1 op=diagnostics.report" in ln
             for ln in b.probe_log().splitlines()),
         [ln for ln in b.probe_log().splitlines()
          if "native_host_call" in ln][-4:])


def stage3_calls():
    pool = b.open_project(NAME)
    item("editor_open", b.has("初始代码.t", pool), texts(pool)[:10])
    designer_snapshot("designer_snapshot_unloaded", 0)
    open_designer_via_runcfg()
    designer_snapshot("designer_snapshot_loaded", 1)
    completion()
    toolchain()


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
        sh(f"rm -rf /sdcard/AsterIDE/Programs/{PLUGIN_ID} {BASE} {TC_BASE} "
           f"{RMX_PHONE}; true")
        p2.make_project(NAME, ["类 启动窗口 : 窗口", "结束 类"],
                        "com.inanib.nativep5s3judge")
        sh("printf '%s' '{\"name\":\"NativeP5Judge\","
           "\"typeId\":\"cn.tiecode.android\","
           "\"app_name\":\"NativeP5Judge\","
           "\"app_pkg\":\"com.inanib.nativep5s3judge\"}' > "
           f"{BASE}/project.json")
        b.launch_home()
        sh("logcat -c")
        install_plugin()
        stage3_calls()
        disable_and_uninstall()
    finally:
        b._feeder["stop"] = True
        sh(f"rm -rf {BASE} {TC_BASE} {RMX_PHONE} /sdcard/ui-vd.xml; true")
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
    print("NATIVE_P5S3_DONE failed=", failed, flush=True)


vd.SCENARIOS["native_p5s3_1222"] = scenario
vd.FRAME_MARKS["native_p5s3_1222"] = []
if __name__ == "__main__":
    import sys
    if len(sys.argv) < 2:
        sys.argv = [sys.argv[0], "native_p5s3_1222"]
    vd.sh("adb", "push", os.path.expanduser(
        "~/phone-verify-inbox/scrcpy-server.jar"),
        "/data/local/tmp/scrcpy-server.jar")
    vd.main()
