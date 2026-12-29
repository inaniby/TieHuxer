#!/usr/bin/env python3
# Acceptance 2026-12-24: PluginKit migration phase 3 (typed
# contract / SDK v8). Virtual display only; judge lock held by
# caller, who also installs the judged debug APK first.
# Packages (tools/build-pluginkit3-variants.sh, built against the
# judged host build's SDK so cpp_abi matches):
#   pluginkit-hello.rmx / -v2.hpk / -badabi.hpk / pluginkit-crash.rmx
#   example.native-hello.rmx (legacy bridge regression)
# Bundle dir: $PK3_BUNDLE or ~/phone-verify-inbox/pk3judge/
# pluginkit3-bundle-20261224. This script pushes packages itself.
# Stages (default all, in order; state carries across stages):
#   a: typed .hpk import/approve/install/enable/call, bad cpp_abi
#      named refusal
#   b: upgrade keeps data, uninstall keep-data, uninstall
#      delete-data (marker in pong JSON is the data witness)
#   c: shared-slot crash collateral registration + respawn
#   d: legacy bridge .rmx no-regression, cleanup, theme restore
# Kit-card uninstall keep/delete choice and same-id .hpk
# UpgradePackage wiring landed with phase 3.
import importlib.util
import os
import re
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))


def load(name, fn):
    spec = importlib.util.spec_from_file_location(
        name, os.path.join(HERE, fn))
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


tree = load("vd_tree1221", "vd-tree1221.py")
b = tree.b
vd = b.vd
p2 = b.p2

HELLO_ID = "example.pluginkit-hello"
CRASH_ID = "example.pluginkit-crash"
LEGACY_NAME = "你好原生（示例插件）"
NAME = "PK3Judge"
BASE = f"/sdcard/AsterIDE/Projects/{NAME}"
BASE_L = f"/sdcard/AsterIDE/projects/{NAME}"
BUNDLE = os.environ.get(
    "PK3_BUNDLE",
    os.path.expanduser(
        "~/phone-verify-inbox/pk3judge/pluginkit3-bundle-20261224"))
IMPORT_DIR = "/sdcard/AsterIDE/import"
ITEMS = {}
STAGE = sys.argv[1] if len(sys.argv) > 1 else "all"


def item(n, ok, ev=""):
    ITEMS[n] = bool(ok)
    print(f"ITEM {n} {'PASS' if ok else 'FAIL'} {str(ev)[:400]}",
          flush=True)


def sh(cmd):
    return vd.adb_shell(cmd)


def texts(pool):
    return [t for t, _, _ in pool]


def joined(pool):
    return " ".join(texts(pool))


def probe_lines(needle):
    return [ln for ln in b.probe_log().splitlines() if needle in ln]


def scroll_find(label, exact=False, swipes=10, up=False):
    pool = b.dump_valid("find_" + label)
    for _ in range(swipes):
        if b.pos(label, pool, exact=exact):
            return pool
        if up:
            vd.swipe(205, 300, 205, 700, 0.9)
        else:
            vd.swipe(205, 700, 205, 300, 1.1)
        pool = b.dump_valid("find_scroll_" + label)
    return pool


def scroll_top():
    """Result/message banners render at the page top; with the
    plugin list now long, a bottom-row action's banner is not in
    the rendered pool until scrolled back up (2026-12-25)."""
    for _ in range(6):
        vd.swipe(205, 300, 205, 700, 0.8)


def poll(label, needle, tries=12):
    pool = []
    for _ in range(tries):
        pool = b.dump_valid(label)
        if b.has(needle, pool):
            return pool
        time.sleep(1.0)
    return pool


def go_home():
    sh(f"am start -W --display {vd.display_id} "
       "-n com.inanib.aster/.MainActivity")
    time.sleep(2.5)
    for _ in range(6):
        pool = b.dump_valid("go_home", 3)
        if b.has("搜索", pool) and b.pos("功能", pool, exact=True,
                                         ymin=820):
            return pool
        p = b.pos("返回", pool, exact=True)
        if p and p[1] < 60:
            vd.tap(p[0], p[1], 1.4)
        else:
            b.key(4, 1.0)
    return b.launch_home()


def nav(label):
    pool = go_home()
    p = b.pos(label, pool, exact=True, ymin=820)
    print("nav", label, p, flush=True)
    if p:
        vd.tap(p[0], p[1], 1.8)
    return b.dump_valid("page_" + label)


def open_proj(name):
    pool = go_home()
    for _ in range(6):
        if b.has(name, pool):
            break
        vd.swipe(205, 700, 205, 300, 1.0)
        pool = b.dump_valid("home_scroll")
    b.tap_text(name, pool, 2.6, exact=False)
    return b.dump_valid("editor")


def dots_item(label):
    for attempt in range(3):
        vd.tap(388, 25, 1.6)
        pool = poll("dots", label, tries=4)
        if b.has(label, pool):
            for _ in range(4):
                p = b.pos(label, pool, exact=True)
                if p and p[1] < 860:
                    vd.tap(p[0], p[1], 2.2)
                    return True
                vd.swipe(300, 700, 300, 350, 0.9)
                pool = b.dump_valid("dots_scroll")
            p = b.pos(label, pool, exact=True)
            if p:
                vd.tap(p[0], p[1], 2.2)
                return True
        print("dots miss", label, texts(pool)[:25], flush=True)
        vd.tap(120, 500, 0.9)
    return False


# --- kit package helpers -------------------------------------------

# Joined inspect pools of the last import_hpk, in order. Refusal
# toasts (形态冲突) expire during the inspect wait, so callers
# that judge a refusal must look at what was seen, not only at
# the final pool.
LAST_INSPECT_SEEN = []


def import_hpk(fname, tag):
    """Push fname to the import dir and tap its candidate.
    Returns the pool after inspect (approval card or named error)."""
    local = os.path.join(BUNDLE, fname)
    if not os.path.isfile(local):
        item(tag + "_bundle_present", False, local)
        return []
    sh(f"mkdir -p {IMPORT_DIR}")
    # Leftover candidates from earlier legs (badabi) shadow the
    # target in the import card list; start each leg clean.
    sh(f"rm -f {IMPORT_DIR}/*.rmx; true")
    vd.sh("adb", "push", local, f"{IMPORT_DIR}/{fname}")
    pool = nav("插件")
    pool = scroll_find("导入插件", exact=True)
    b.tap_text("导入插件", pool, 2.5, exact=True)
    # Import card candidate list is cached from first open; refresh
    # so the just-pushed package appears (stale badabi leg).
    pool = b.dump_valid(tag + "_card")
    if b.pos("刷新", pool, exact=True):
        b.tap_text("刷新", pool, 2.0, exact=True)
    for _ in range(6):
        vd.swipe(205, 300, 205, 700, 0.8)
    pool = scroll_find(fname)
    cand = b.pos("导入 " + fname, pool, exact=True) \
        or b.pos(fname, pool)
    item(tag + "_candidate", cand is not None, texts(pool)[:30])
    if not cand:
        return pool
    vd.tap(cand[0], cand[1], 2.5)
    # Approval card, or the inspect error message at page top.
    LAST_INSPECT_SEEN.clear()
    pool = []
    for i in range(25):
        # Approval card renders below the import card; the semantic
        # frame only carries rendered nodes, so scroll it into view.
        if i >= 3:
            vd.swipe(205, 700, 205, 300, 0.8)
        pool = b.dump_valid(tag + "_inspect")
        j = joined(pool)
        LAST_INSPECT_SEEN.append(j)
        if "形态冲突" in j:
            break
        if "批准安装 PluginKit 插件" in j or \
                "批准升级 PluginKit 插件" in j:
            break
        # Stale refusal toast from the badabi leg must not end the
        # upgrade leg's inspect wait.
        if "badabi" in fname and ("cpp_abi" in j or "不符" in j):
            break
        time.sleep(1.0)
    return pool


def approve_install(tag):
    pool = scroll_find("批准并安装", exact=True)
    if not b.pos("批准并安装", pool, exact=True):
        pool = scroll_find("批准并升级", exact=True)
        if b.pos("批准并升级", pool, exact=True):
            b.tap_text("批准并升级", pool, 3.5, exact=True)
            return poll(tag + "_done", "已升级", tries=8)
        pool = scroll_find("批准并安装", exact=True, up=True)
    b.tap_text("批准并安装", pool, 3.5, exact=True)
    return poll(tag + "_done", "已安装", tries=8)


def kit_card_present(plugin_id, version=None):
    pool = nav("插件")
    needle = plugin_id + (" · " + version if version else "")
    pool = scroll_find(needle)
    return b.has(needle, pool), pool


def set_enabled(plugin_id, enabled, tag):
    label = plugin_id + ("启用" if enabled else "禁用")
    pool = scroll_find(label, exact=True)
    p = b.pos(label, pool, exact=True)
    print("switch", label, p, flush=True)
    if p:
        vd.tap(p[0], p[1], 2.5)
    want = "已启用" if enabled else "已禁用"
    pool = poll(tag, want, tries=8)
    return b.has(want, pool), pool


def row_button(plugin_id, label):
    """Center of `label` button in plugin_id's kit row, scrolling
    the row up when the button sits at the clipped bottom edge
    (y~850 taps miss; unified-rmx judge 2026-12-25)."""
    pool = nav("插件")
    for _ in range(4):
        pool = scroll_find(plugin_id)
        idp = None
        for t, bb, _ in pool:
            if t.startswith(plugin_id + " ·"):
                idp = ((bb[0] + bb[2]) / 2, (bb[1] + bb[3]) / 2)
                break
        target = None
        if idp:
            cands = [((bb[0] + bb[2]) / 2, (bb[1] + bb[3]) / 2)
                     for t, bb, _ in pool if t == label
                     and idp[1] - 20 < (bb[1] + bb[3]) / 2
                     < idp[1] + 280]
            if cands:
                target = cands[0]
        if target is None or target[1] <= 760:
            return target
        vd.swipe(205, 650, 205, 350, 0.9)
    return target


def test_call(plugin_id, tag):
    """Tap the 测试调用 button in plugin_id's kit row; returns
    (joined_text, marker, pid). Row order: id line, then buttons."""
    target = row_button(plugin_id, "测试调用")
    print("test_call target", plugin_id, target, flush=True)
    if target:
        vd.tap(target[0], target[1], 3.0)
    # Result banner is at the page top, the row at the bottom.
    scroll_top()
    pool = []
    seen = []
    for _ in range(20):
        pool = b.dump_valid(tag)
        j = joined(pool)
        seen.append(j)
        if "调用结果" in j or "WorkerExited" in j or "失败" in j \
                or "已退出" in j or "崩溃" in j or "pong" in j:
            break
        time.sleep(1.0)
    j = " ".join(seen)
    # Result JSON is nested inside the message string, so quotes
    # arrive backslash-escaped in the UI text.
    marker = re.search(r'\\?"marker\\?"\s*:\s*\\?"([^"\\]+)', j)
    pid = re.search(r'\\?"pid\\?"\s*:\s*(\d+)', j)
    return j, marker.group(1) if marker else None, \
        int(pid.group(1)) if pid else None


def uninstall_kit(plugin_id, delete_data, tag):
    """Tap 卸载 in the kit row, then the keep/delete choice when
    the UI offers one. Returns (uninstalled, choice_offered)."""
    target = row_button(plugin_id, "卸载")
    print("uninstall target", plugin_id, target, flush=True)
    if not target:
        item(tag, False, "no 卸载 button in kit row")
        return False, False
    vd.tap(target[0], target[1], 2.0)
    label = "卸载并删数据" if delete_data else "卸载保留数据"
    pool = scroll_find(label, exact=True, swipes=4)
    choice = b.pos(label, pool, exact=True) is not None
    if choice:
        b.tap_text(label, pool, 3.0, exact=True)
    # Uninstall completion can lag the choice tap by >8s under
    # load (toast seen only in the next leg, 2026-12-25), and
    # the banner renders at the page top.
    scroll_top()
    pool = poll(tag + "_msg", "已卸载", tries=25)
    gone, _ = kit_card_present(plugin_id)
    ok = b.has("已卸载", pool) or not gone
    item(tag, ok, f"choice_offered={choice} {joined(pool)[:200]}")
    return ok, choice


def reinstall_hello(tag, expect_marker):
    pool = import_hpk("pluginkit-hello-v2.rmx", tag)
    item(tag + "_approval", "批准" in joined(pool)
         and HELLO_ID in joined(pool), joined(pool)[:250])
    approve_install(tag)
    set_enabled(HELLO_ID, True, tag + "_enable")
    j, marker, _pid = test_call(HELLO_ID, tag + "_call")
    item(tag + "_marker", marker == expect_marker,
         f"marker={marker} expect={expect_marker} {j[:250]}")
    return marker


# --- stages --------------------------------------------------------

def stage_a():
    sh("am force-stop com.inanib.aster")
    time.sleep(1.0)
    sh("logcat -c")
    pool = b.launch_home()
    item("a0_launch", b.has("搜索", pool), texts(pool)[:15])
    pool = nav("设置")
    orig = [t for t in texts(pool) if t in
            ("默认暗色主题", "默认亮色主题", "跟随系统")]
    print("ORIG_THEME", orig, flush=True)
    with open(os.path.expanduser("~/vd-verify/pk3-orig-theme.txt"),
              "w") as f:
        f.write(orig[0] if orig else "")
    b.set_theme("默认亮色主题")
    # Clean slate for the typed example (keep-data uninstall is
    # fine here; stage b's delete leg re-proves data removal).
    present, _ = kit_card_present(HELLO_ID)
    if present:
        uninstall_kit(HELLO_ID, True, "a0_preclean_uninstall")

    # 1. Typed example: import -> approve -> install -> enable -> call
    pool = import_hpk("pluginkit-hello.rmx", "a1")
    j = joined(pool)
    item("a1_approval_card",
         "批准安装 PluginKit 插件？" in j and HELLO_ID in j
         and "0.1.0" in j and "共享同一进程" in j,
         j[:300])
    pool = approve_install("a1")
    present, _ = kit_card_present(HELLO_ID, "0.1.0")
    item("a1_installed", present, joined(pool)[:200])
    ok, pool = set_enabled(HELLO_ID, True, "a1_enable")
    item("a1_enabled", ok, joined(pool)[:200])
    j, marker, pid = test_call(HELLO_ID, "a1_call")
    item("a1_typed_call_pong",
         "pong" in j and marker == "pk3-0.1.0" and pid,
         f"marker={marker} pid={pid} {j[:250]}")
    sh(f"rm -f {IMPORT_DIR}/pluginkit-hello.rmx; true")

    # 2. Bad cpp_abi: named refusal, installed package untouched
    pool = import_hpk("pluginkit-hello-badabi.rmx", "a2")
    j = joined(pool)
    refused_at_inspect = "批准安装 PluginKit 插件？" not in j
    if not refused_at_inspect:
        pool = approve_install("a2")
        j = joined(pool)
    named = ("cpp_abi" in j or "ABI" in j) and \
        any(w in j for w in ("不符", "不匹配", "重编", "拒绝",
                             "失败", "mismatch", "incompatible"))
    present, _ = kit_card_present(HELLO_ID, "0.1.0")
    item("a2_badabi_named_refusal", named and present,
         f"refused_at_inspect={refused_at_inspect} still_v010={present} "
         f"{j[:300]}")
    sh(f"rm -f {IMPORT_DIR}/pluginkit-hello-badabi.rmx; true")


def stage_b():
    # 3. Upgrade 0.1.0 -> 0.2.0 keeps plugin data (marker)
    pool = import_hpk("pluginkit-hello-v2.rmx", "b3")
    j = joined(pool)
    item("b3_upgrade_approval",
         "批准" in j and HELLO_ID in j and "0.2.0" in j, j[:300])
    pool = approve_install("b3")
    present, _ = kit_card_present(HELLO_ID, "0.2.0")
    item("b3_upgraded_to_v2", present, joined(pool)[:250])
    ok, _ = set_enabled(HELLO_ID, True, "b3_enable")
    j, marker, _pid = test_call(HELLO_ID, "b3_call")
    item("b3_upgrade_keeps_data", marker == "pk3-0.1.0",
         f"marker={marker} {j[:250]}")
    sh(f"rm -f {IMPORT_DIR}/pluginkit-hello-v2.rmx; true")

    # 4. Uninstall keep-data, reinstall: marker survives
    ok, choice = uninstall_kit(HELLO_ID, False, "b4_uninstall_keep")
    item("b4_keep_choice_offered", choice,
         "kit-card 卸载无保留/删除选择时此项 FAIL（具名缺口）")
    reinstall_hello("b4_reinstall", "pk3-0.1.0")

    # 5. Uninstall delete-data, reinstall: marker re-stamped by v2
    ok, choice = uninstall_kit(HELLO_ID, True, "b5_uninstall_delete")
    item("b5_delete_choice_offered", choice,
         "kit-card 卸载硬编码 delete_data=false 时此项 FAIL（具名缺口）")
    reinstall_hello("b5_reinstall", "pk3-0.2.0")


def stage_c():
    # 6. Shared-slot crash: collateral registration + respawn.
    # hello (enabled, from stage b) and crash may or may not share
    # a worker slot (least-loaded assignment, host cannot force);
    # either outcome is registered with pid/error evidence, but
    # host survival and hello respawn are hard requirements.
    pool = import_hpk("pluginkit-crash.rmx", "c6")
    j = joined(pool)
    item("c6_crash_approval",
         "批准安装 PluginKit 插件？" in j and CRASH_ID in j
         and "一包崩溃" in j, j[:300])
    approve_install("c6")
    set_enabled(CRASH_ID, True, "c6_enable")
    j1, _m, pid1 = test_call(HELLO_ID, "c6_hello_before")
    item("c6_hello_before_crash", "pong" in j1 and pid1,
         f"pid={pid1} {j1[:200]}")
    jc, _m, _p = test_call(CRASH_ID, "c6_crash_call")
    crash_named = any(w in jc for w in
                      ("WorkerExited", "已退出", "崩溃", "失败"))
    pool = b.dump_valid("c6_host_alive")
    item("c6_crash_named_host_alive",
         crash_named and b.has("插件", pool),
         f"{jc[:250]} ui={texts(pool)[:15]}")
    j2, _m, pid2 = test_call(HELLO_ID, "c6_hello_after")
    collateral = ("WorkerExited" in j2 or "已退出" in j2
                  or (pid1 and pid2 and pid2 != pid1))
    print(f"COLLATERAL_REGISTERED shared_slot={bool(collateral)} "
          f"hello_pid {pid1}->{pid2} after={j2[:200]}", flush=True)
    item("c6_collateral_registered", True,
         f"shared_slot={bool(collateral)} pid {pid1}->{pid2} "
         f"{j2[:200]}")
    j3, marker, pid3 = test_call(HELLO_ID, "c6_hello_respawn")
    item("c6_hello_respawn_pong", "pong" in j3 and pid3,
         f"pid={pid3} marker={marker} {j3[:200]}")
    uninstall_kit(CRASH_ID, True, "c6_crash_uninstall")
    sh(f"rm -f {IMPORT_DIR}/pluginkit-crash.rmx; true")


def stage_d():
    # 7. Legacy bridge package: import/approve/enable/menu call
    sh(f"rm -rf {BASE} {BASE_L}; true")
    p2.make_project(NAME, ["类 启动窗口 : 窗口",
                           "    事件 启动窗口:创建完毕()",
                           "        弹出提示([[PK3]])",
                           "    结束 事件", "结束 类"],
                    "com.inanib.pk3judge")
    sh("printf '%s' '{\"name\":\"PK3Judge\","
       "\"typeId\":\"cn.tiecode.android\","
       "\"app_name\":\"PK3Judge\","
       "\"app_pkg\":\"com.inanib.pk3judge\"}' > "
       f"{BASE}/project.json")
    local = os.path.join(BUNDLE, "example.native-hello.rmx")
    item("d7_bundle_present", os.path.isfile(local), local)
    vd.sh("adb", "push", local, "/sdcard/Download/example.native-hello.rmx")
    out = sh("am start -W --display " + str(vd.display_id) +
             " -a android.intent.action.VIEW"
             " -d file:///sdcard/Download/example.native-hello.rmx"
             " -t application/octet-stream"
             " -n com.inanib.aster/.MainActivity")
    print("view intent", out[-200:], flush=True)
    time.sleep(3.0)
    seen = []
    for _ in range(7):
        seen += texts(b.dump_valid("d7_approve"))
        if "批准并安装" in seen:
            break
        vd.swipe(205, 700, 205, 300, 1.0)
    j = " ".join(seen)
    item("d7_legacy_approval_card",
         "批准安装插件？" in j and LEGACY_NAME in j
         and "共享同一进程" in j and "一包崩溃" in j,
         j[:300])
    pool = scroll_find("批准并安装", exact=True)
    if not b.pos("批准并安装", pool, exact=True):
        pool = scroll_find("批准并安装", exact=True, up=True)
    b.tap_text("批准并安装", pool, 3.5, exact=True)
    pool = poll("d7_installed", "已转换进 PluginKit", tries=8)
    prog = sh("ls /sdcard/AsterIDE/Programs/example.native-hello/ 2>&1")
    item("d7_legacy_converted",
         "已转换进 PluginKit" in joined(pool)
         or "program.json" in prog,
         f"{joined(pool)[:200]} prog={prog[:150]}")
    pool = nav("插件")
    pool = scroll_find(LEGACY_NAME + "启用", exact=True)
    p = b.pos(LEGACY_NAME + "启用", pool, exact=True)
    if p:
        vd.tap(p[0], p[1], 3.0)
    # Banner at page top; a stray nav can also land home, so
    # re-enter the plugin page before polling (2026-12-25).
    pool = nav("插件")
    scroll_top()
    pool = poll("d7_enabled", "已启用（原生档 PluginKit worker 执行）",
                tries=15)
    enabled = "已启用（原生档 PluginKit worker 执行）" in joined(pool)
    if not enabled:
        # Switch flipped to 禁用 is the same state, banner or not.
        pool = scroll_find(LEGACY_NAME + "禁用", exact=True)
        enabled = b.pos(LEGACY_NAME + "禁用", pool,
                        exact=True) is not None
    item("d7_legacy_enabled", enabled, joined(pool)[:250])
    pool = open_proj(NAME)
    item("d7_editor_open", b.has("初始代码.t", pool), texts(pool)[:12])
    before = len(probe_lines("native_plugin invoke"))
    tapped = dots_item("你好原生…")
    lines = probe_lines("native_plugin invoke")
    for _ in range(15):
        if len(lines) > before:
            break
        time.sleep(1.0)
        lines = probe_lines("native_plugin invoke")
    toasts = probe_lines("csc_bridge toast")
    item("d7_legacy_menu_call",
         tapped and len(lines) > before and "ok=1" in lines[-1]
         and any("你好，原生插件" in ln for ln in toasts),
         f"{lines[-2:]} toast={toasts[-2:]}")

    # Cleanup: legacy uninstall (delete), typed hello uninstall,
    # judge project, import leftovers, theme restore.
    pool = nav("插件")
    target = None
    for _ in range(10):
        pool = b.dump_valid("d7_uninst_find")
        name_p = b.pos(LEGACY_NAME, pool, exact=True)
        if name_p:
            cands = [((bb[0] + bb[2]) / 2, (bb[1] + bb[3]) / 2)
                     for t, bb, _ in pool if t == "卸载"
                     and name_p[1] < (bb[1] + bb[3]) / 2
                     < name_p[1] + 340]
            if cands:
                target = cands[0]
                break
        vd.swipe(205, 700, 205, 300, 1.1)
    if target:
        vd.tap(target[0], target[1], 1.8)
        pool = scroll_find("卸载并删数据", exact=True, swipes=4)
        b.tap_text("卸载并删数据", pool, 3.0, exact=True)
        pool = poll("d7_uninstalled", "已卸载", tries=8)
    item("d7_legacy_uninstalled",
         target is not None and b.has("已卸载", pool),
         joined(pool)[:200])
    hello_present, _ = kit_card_present(HELLO_ID)
    if hello_present:
        uninstall_kit(HELLO_ID, True, "d7_hello_cleanup_uninstall")
    else:
        # Standalone stage d after the unified leg already
        # uninstalled hello: absence is the cleaned state.
        item("d7_hello_cleanup_uninstall", True, "already absent")
    sh(f"rm -rf {BASE} {BASE_L} "
       "/sdcard/Download/example.native-hello.rmx "
       f"{IMPORT_DIR}/pluginkit-hello*.rmx "
       f"{IMPORT_DIR}/pluginkit-crash.rmx /sdcard/ui-vd.xml; true")
    orig = ""
    try:
        orig = open(os.path.expanduser(
            "~/vd-verify/pk3-orig-theme.txt")).read().strip()
    except Exception:
        pass
    if orig:
        b.set_theme(orig)
    print("projects_after", sh("ls /sdcard/AsterIDE/Projects"),
          flush=True)
    print("main_after", sh("dumpsys activity activities | "
                           "grep -m1 topResumedActivity"),
          flush=True)


STAGES = {"a": stage_a, "b": stage_b, "c": stage_c, "d": stage_d}


def scenario():
    print("main_before", sh("dumpsys activity activities | "
                            "grep -m1 topResumedActivity"),
          flush=True)
    stages = list(STAGES) if STAGE == "all" else [STAGE]
    for s in stages:
        STAGES[s]()
    failed = [k for k, v in ITEMS.items() if not v]
    print(f"PLUGINKIT3_DONE stage={STAGE} items={len(ITEMS)} "
          f"failed={failed}", flush=True)


vd.SCENARIOS["pluginkit3"] = scenario
vd.FRAME_MARKS["pluginkit3"] = []
if __name__ == "__main__":
    sys.argv = [sys.argv[0], "pluginkit3"]
    vd.sh("adb", "push", os.path.expanduser(
        "~/phone-verify-inbox/scrcpy-server.jar"),
        "/data/local/tmp/scrcpy-server.jar")
    vd.main()
