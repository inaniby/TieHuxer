#!/usr/bin/env python3
# Acceptance 2026-12-26: PluginKit shared-slot crash collateral,
# truly constructed (vd-pluginkit3.py stage_c only registered
# hello+crash, which may land in different slots). 4 worker
# Service slots (:hpk_worker_0..3), least-loaded assignment,
# host cannot force a slot. Construction: enable+call 12 typed
# mates (example.slotmate-01..12, pong JSON carries id+pid) and
# hard-assert 4 distinct pids with >=2 mates per pid -- every
# slot then holds >=2 mates, so example.slotcrash (abort on any
# call), imported/enabled last, necessarily shares its slot with
# >=2 mates whichever slot it is assigned. If the distribution
# assertion fails the run stops named NOT_CONSTRUCTED before
# any crash (no fake PASS). UI designer native plugin
# (tiehuxer.ui-designer, worker_process) export via the
# 导出绳包 run config (project.toolchain long call) is the
# toolchain-class sample before/after the crash.
# Packages: tools/build-slotcrash1226-variants.sh, bundle dir
# $SLOTCRASH_BUNDLE or ../slotcrash1226-bundle next to tools/.
# Helper paradigm (import/approve/enable/test_call/uninstall,
# UI export selectors) follows vd-pluginkit3.py and the drawn
# export judge (2026-12-25); vd-tree1221.py chain must sit next
# to this script or in $VD_TOOLS / ~/vd-verify/tools.
#
# Judge procedure (caller, under user confirmation):
# 1. SSH queue for the device judge lock, class install (plugin
#    install/uninstall), whole round inside the lock:
#    ~/workspace/proactivity/device-judge-lock-20261222/
#      device-judge-lock.py run --owner TieHuxer \
#      --purpose "slotcrash1226 同槽崩溃连带判定" \
#      --class install -- <phone-side command>
# 2. This judge does NOT reinstall the host; it uses the
#    installed package. Inside the lock, before running, verify
#    the installed host three ways (claimed / ledger / phone
#    readback), rc 76 = stop, do not judge the wrong package:
#      device-judge-lock.py check-installed \
#        --package com.inanib.aster --sha256 <claimed> \
#        --actual-sha256 <sha256sum of pm path readback>
#    If the host ever must be installed/restored for this round,
#    record it inside the lock right after install, and again
#    after restoring the previous host:
#      device-judge-lock.py record-install \
#        --package com.inanib.aster --sha256 <sha> \
#        --owner TieHuxer --purpose "<why>" \
#        [--expect-sha256 <believed-installed sha>]
# 3. Phone side: download slotcrash1226.tgz, verify its SHA256,
#    unpack, sha256sum -c SHA256SUMS. Temporary adbd tcp 5555
#    only for the round; restore service.adb.tcp.port=-1 and
#    restart adbd afterwards (trap), whatever the outcome.
# 4. Virtual display only; never preempt the main screen.
#    Record main_before/main_after topResumedActivity.
# 5. Cleanup is in-script (uninstall mates/crash, restore UI
#    designer + baseline enabled set, delete judge project and
#    import leftovers, restore theme); verify projects list and
#    plugin page afterwards. FAIL: fix, then re-judge.
import importlib.util
import os
import re
import sys
import time
from collections import defaultdict

HERE = os.path.dirname(os.path.abspath(__file__))


def load_tree():
    for cand in (HERE, os.environ.get("VD_TOOLS", ""),
                 os.path.expanduser("~/vd-verify/tools")):
        path = os.path.join(cand, "vd-tree1221.py") if cand else ""
        if path and os.path.isfile(path):
            spec = importlib.util.spec_from_file_location(
                "vd_tree1221", path)
            mod = importlib.util.module_from_spec(spec)
            spec.loader.exec_module(mod)
            return mod
    raise SystemExit(
        "SLOTCRASH_NO_VD_TOOLS: vd-tree1221.py not found next to "
        "this script, in $VD_TOOLS, or ~/vd-verify/tools")


tree = load_tree()
b = tree.b
vd = b.vd
_orig_dump_valid = b.dump_valid
b.dump_valid = lambda label, tries=3: _orig_dump_valid(label, 3)

MATES = [f"example.slotmate-{i:02d}" for i in range(1, 13)]
CRASH_ID = "example.slotcrash"
UI_ID = "tiehuxer.ui-designer"
UI_NAME = "UI库绘制设计器"
UI_PROJECT = "SlotCrashUI1226"
PROJ = "/sdcard/AsterIDE/Projects"
IMPORT_DIR = "/sdcard/AsterIDE/import"
SKIP_UI = os.environ.get("SLOTCRASH_SKIP_UI") == "1"


def bundle_dir():
    cands = [os.environ.get("SLOTCRASH_BUNDLE", ""),
             os.path.join(HERE, "..", "slotcrash1226-bundle"),
             os.path.join(HERE, "slotcrash1226-bundle"),
             os.path.expanduser("~/slotcrash1226-bundle")]
    for cand in cands:
        if cand and os.path.isfile(
                os.path.join(cand, "slotcrash.rmx")):
            return os.path.abspath(cand)
    return os.path.abspath(cands[1])


BUNDLE = bundle_dir()
ITEMS = {}
SKIPPED = []


def item(n, ok, ev=""):
    ITEMS[n] = bool(ok)
    print(f"ITEM {n} {'PASS' if ok else 'FAIL'} {str(ev)[:500]}",
          flush=True)


def item_skip(n, why):
    SKIPPED.append(n)
    print(f"ITEM {n} SKIP {why}", flush=True)


class JudgeAbort(Exception):
    pass


def sh(cmd):
    return vd.adb_shell(cmd)


def texts(pool):
    return [t for t, _, _ in pool]


def joined(pool):
    return " ".join(texts(pool))


def scroll_find(label, exact=False, swipes=5, up=False):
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
    for _ in range(3):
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


# --- kit package helpers (vd-pluginkit3.py paradigm) --------------

LAST_INSPECT_SEEN = []


def import_rmx(fname, tag):
    """Push fname to the import dir and tap its candidate.
    Returns the pool after inspect (approval card or named error).
    Whole round retries when the approval card never appears
    (2026-12-27 mate-03: tap landed home, card lost, 11/12 abort)."""
    local = os.path.join(BUNDLE, fname)
    if not os.path.isfile(local):
        item(tag + "_bundle_present", False, local)
        return []
    sh(f"mkdir -p {IMPORT_DIR}")
    sh(f"rm -f {IMPORT_DIR}/*.rmx; true")
    vd.sh("adb", "push", local, f"{IMPORT_DIR}/{fname}")
    pool = []
    for round_ in range(3):
        cand = None
        for attempt in range(3):
            pool = nav("插件")
            pool = scroll_find("导入插件", exact=True)
            b.tap_text("导入插件", pool, 2.5, exact=True)
            pool = b.dump_valid(tag + "_card")
            if b.pos("刷新", pool, exact=True):
                b.tap_text("刷新", pool, 2.0, exact=True)
            for _ in range(3):
                vd.swipe(205, 300, 205, 700, 0.8)
            pool = scroll_find(fname, swipes=6)
            cand = b.pos("导入 " + fname, pool, exact=True) \
                or b.pos(fname, pool)
            print("candidate", fname, "round", round_,
                  "attempt", attempt, cand, flush=True)
            if cand:
                break
        if not cand:
            continue
        vd.tap(cand[0], cand[1], 2.5)
        LAST_INSPECT_SEEN.clear()
        pool = []
        for i in range(12):
            if i >= 3:
                vd.swipe(205, 700, 205, 300, 0.8)
            pool = b.dump_valid(tag + "_inspect")
            j = joined(pool)
            LAST_INSPECT_SEEN.append(j)
            if "批准安装 PluginKit 插件" in j or \
                    "批准升级 PluginKit 插件" in j or "形态冲突" in j:
                return pool
            time.sleep(1.0)
        print("approval missing, retry round", fname, round_,
              flush=True)
    item(tag + "_candidate", False, texts(pool)[:30])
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
    needle = plugin_id + (" · " + version if version else " ·")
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
    """Center of `label` button in plugin_id's kit row. The id
    line needle carries " ·" so slotmate-01 never matches the
    slotmate-10 row while scrolling."""
    pool = nav("插件")
    target = None
    for _ in range(4):
        pool = scroll_find(plugin_id + " ·")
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
    """Tap 测试调用 in plugin_id's kit row. Returns
    (joined_text, pong_id, pid, named_worker_exited). Pong id
    must equal the called id before a pid is attributed, so a
    stale banner from the previous mate cannot be misread."""
    target = row_button(plugin_id, "测试调用")
    print("test_call target", plugin_id, target, flush=True)
    if target:
        vd.tap(target[0], target[1], 3.0)
    scroll_top()
    seen = []
    pong_id = pid = None
    exited = False
    for _ in range(20):
        pool = b.dump_valid(tag)
        j = joined(pool)
        seen.append(j)
        m = re.search(r'\\?"id\\?"\s*:\s*\\?"([^"\\]+)', j)
        p = re.search(r'\\?"pid\\?"\s*:\s*(\d+)', j)
        if m and m.group(1) == plugin_id and p and "pong" in j:
            pong_id, pid = m.group(1), int(p.group(1))
            break
        if "WorkerExited" in j or "已退出" in j or \
                "worker socket closed" in j:
            exited = True
            break
        if "调用结果" in j and m and m.group(1) != plugin_id:
            pass  # stale banner of another mate; keep polling
        time.sleep(1.0)
    return " ".join(seen), pong_id, pid, exited


def uninstall_kit(plugin_id, tag):
    """Tap 卸载 in the kit row, choose delete-data when offered."""
    target = row_button(plugin_id, "卸载")
    print("uninstall target", plugin_id, target, flush=True)
    if not target:
        item(tag, False, "no 卸载 button in kit row")
        return False
    vd.tap(target[0], target[1], 2.0)
    pool = scroll_find("卸载并删数据", exact=True, swipes=4)
    if b.pos("卸载并删数据", pool, exact=True):
        b.tap_text("卸载并删数据", pool, 3.0, exact=True)
    scroll_top()
    pool = poll(tag + "_msg", "已卸载", tries=12)
    gone, _ = kit_card_present(plugin_id)
    ok = b.has("已卸载", pool) or not gone
    item(tag, ok, joined(pool)[:200])
    return ok


def sweep_plugin_page(tag):
    """All texts on the plugin page, scrolling to the bottom.
    Switch labels are <id-or-name>启用 (currently disabled) /
    <id-or-name>禁用 (currently enabled)."""
    nav("插件")
    scroll_top()
    seen, stale = [], 0
    for _ in range(16):
        pool = b.dump_valid(tag)
        new = [t for t in texts(pool) if t not in seen]
        seen += new
        stale = stale + 1 if not new else 0
        if stale >= 2:
            break
        vd.swipe(205, 700, 205, 300, 1.0)
    return seen


def plugin_states(seen):
    """(present, enabled) label sets from switch labels; kit
    rows also expose '<id> · <version>' lines."""
    present, enabled = set(), set()
    for t in seen:
        for suffix in ("启用", "禁用"):
            if t.endswith(suffix) and len(t) > len(suffix):
                present.add(t[:-len(suffix)])
                if suffix == "禁用":
                    enabled.add(t[:-len(suffix)])
        m = re.match(r"^([a-z][a-z0-9_.-]*\.[a-z0-9_.-]+) · ", t)
        if m:
            present.add(m.group(1))
    return present, enabled


# --- UI designer export leg (drawn export judge selectors) -------

def tap_exact(label, pool, wait=1.8):
    p = b.pos(label, pool, exact=True)
    print("tap", label, p, flush=True)
    if p:
        vd.tap(p[0], p[1], wait)
    return p


def set_field_by_label(label, value):
    pool = b.dump_valid("field_" + label)
    p = b.pos(label, pool, exact=True)
    print("field", label, p, texts(pool)[:30], flush=True)
    if not p:
        return False
    for (x, y) in ((205, p[1] + 32), (280, p[1]), (205, p[1] + 34)):
        vd.tap(x, y, 1.2)
        sh(f"input -d {vd.display_id} keycombination 113 29")
        time.sleep(0.4)
        sh(f"input -d {vd.display_id} text '{value}'")
        time.sleep(0.8)
        pool = b.dump_valid("field_after_" + label)
        if b.has(value, pool):
            return True
    return False


def create_ui_project(tag):
    """新建 UI设计工程, 示例组件库 template (12 components: the
    export is a real long toolchain call, not a toy)."""
    for attempt in range(4):
        pool = b.launch_home()
        vd.tap(351, 838, 1.8)
        pool = b.dump_valid("fab_sheet")
        tap_exact("创建工程", pool, 2.2) or vd.tap(205, 664, 2.2)
        pool = b.dump_valid("create_page")
        if b.has("工程类型", pool):
            break
    for attempt in range(4):
        pool = b.dump_valid(tag + "_create")
        if not b.pos("UI设计工程", pool, exact=True):
            for cand in ("结绳安卓工程", "工程类型", "安卓工程"):
                p = b.pos(cand, pool, exact=True)
                if p:
                    vd.tap(max(p[0], 250), p[1], 1.8)
                    break
            pool = b.dump_valid(tag + "_type_list")
            if not b.pos("UI设计工程", pool, exact=True):
                pool = scroll_find("UI设计工程", exact=True, swipes=6)
        cands = [((bb[0] + bb[2]) / 2, (bb[1] + bb[3]) / 2)
                 for t, bb, _ in pool if t == "UI设计工程"]
        print(tag, "type cands", attempt, cands, flush=True)
        if cands:
            vd.tap(cands[-1][0], cands[-1][1], 2.0)
        pool = b.dump_valid(tag + "_form")
        if b.has("库名称", pool):
            break
        if b.has("关闭类型列表", pool):
            tap_exact("关闭类型列表", pool, 1.2)
    if b.has("关闭类型列表", pool):
        tap_exact("关闭类型列表", pool, 1.5)
        pool = b.dump_valid(tag + "_form")
    if not b.pos("示例组件库", pool, exact=True):
        for tx in (60, 180, 330):
            p = b.pos("空白组件库", pool, exact=True) or \
                b.pos("工程模板", pool, exact=True)
            vd.tap(tx, p[1] if p else 503, 2.0)
            pool = b.dump_valid(tag + "_tpl_try")
            if not b.has("工程名称", pool):
                break
        pool = b.dump_valid(tag + "_tpl_picker")
        cand = None
        for t, bb, _ in pool:
            if t == "示例组件库" and bb[3] - bb[1] > 100:
                cand = ((bb[0] + bb[2]) / 2, (bb[1] + bb[3]) / 2)
                break
        if cand:
            vd.tap(cand[0], cand[1], 2.2)
        pool = poll(tag + "_form2", "工程名称", tries=8)
    ok_name = set_field_by_label("工程名称", UI_PROJECT)
    print(tag, "name set", ok_name, flush=True)
    vd.tap(205, 120, 1.2)
    pool = b.dump_valid(tag + "_defocus")
    if not b.pos("创建", pool, exact=True):
        pool = scroll_find("创建", exact=True, swipes=4)
    p = b.pos("创建", pool, exact=True)
    print(tag, "create btn", p, texts(pool)[-15:], flush=True)
    if p:
        vd.tap(p[0], p[1], 0.8)
        time.sleep(2.5)
        if not sh(f"ls {PROJ}/{UI_PROJECT} 2>/dev/null"):
            pool = b.dump_valid(tag + "_create_retry")
            p2 = b.pos("创建", pool, exact=True)
            if p2:
                vd.tap(p2[0], p2[1], 0.8)
                time.sleep(2.5)
    files = sh(f"find {PROJ}/{UI_PROJECT} -type f 2>/dev/null")
    print(tag, "project files", files.replace("\n", " ")[:400],
          flush=True)
    return "模型/library.json" in files


def do_export(tag):
    """Open judge project, tap 导出绳包 in the run-config sheet,
    wait for the toolchain long call. Returns
    (ok, elapsed_s, evidence). Export output dir is deleted
    first so lib.json reappearing proves this run produced it."""
    sh(f"rm -rf {PROJ}/{UI_PROJECT}/导出; true")
    before = b.probe_log().count("toolchain_build done")
    pool = b.open_project(UI_PROJECT)
    for attempt in range(4):
        p = b.pos("运行配置", pool, exact=True)
        if p:
            vd.tap(p[0], p[1], 2.0)
        else:
            vd.tap(136, 25, 2.0)
        pool = b.dump_valid(tag + "_sheet")
        print(tag, "sheet", texts(pool)[:30], flush=True)
        if b.has("取消", pool) or b.has("设计组件", pool):
            break
    cands = [((bb[0] + bb[2]) / 2, (bb[1] + bb[3]) / 2)
             for t, bb, _ in pool
             if t == "导出绳包" and (bb[1] + bb[3]) / 2 > 200]
    if not cands:
        return False, 0.0, "no 导出绳包 in run sheet " + \
            str(texts(pool)[:25])
    t0 = time.time()
    vd.tap(cands[0][0], cands[0][1], 0.6)
    seen, ok = [], False
    for _ in range(90):
        pool = b.dump_valid(tag + "_build")
        seen += texts(pool)
        j = " ".join(seen)
        if "导出绳包完成" in j or "产物已产出" in j:
            ok = True
            break
        if "导出绳包失败" in j:
            break
        time.sleep(1.0)
    elapsed = time.time() - t0
    lib = sh(f"find {PROJ}/{UI_PROJECT}/导出 -name lib.json "
             "2>/dev/null")
    probe_ok = b.probe_log().count("toolchain_build done") > before
    ev = (f"elapsed={elapsed:.1f}s lib.json={lib.strip()[:160]} "
          f"probe_toolchain_done_delta={probe_ok} "
          + " ".join(seen)[:300])
    return ok and bool(lib.strip()), elapsed, ev


def ensure_ui_enabled(baseline_present, baseline_enabled):
    """Import (VIEW intent, native full-trust card) + enable the
    UI designer unless baseline already has it. Returns state
    to restore at cleanup: 'absent' | 'disabled' | 'enabled'."""
    if UI_NAME in baseline_present:
        if UI_NAME not in baseline_enabled:
            nav("插件")
            pool = scroll_find(UI_NAME + "启用", exact=True)
            p = b.pos(UI_NAME + "启用", pool, exact=True)
            if p:
                vd.tap(p[0], p[1], 3.0)
            return "disabled"
        return "enabled"
    local = os.path.join(BUNDLE, "tiehuxer.ui-designer.rmx")
    vd.sh("adb", "push", local,
          "/sdcard/Download/tiehuxer.ui-designer.rmx")
    out = sh("am start -W --display " + str(vd.display_id) +
             " -a android.intent.action.VIEW"
             " -d file:///sdcard/Download/tiehuxer.ui-designer.rmx"
             " -t application/octet-stream"
             " -n com.inanib.aster/.MainActivity")
    print("ui view intent", out[-200:], flush=True)
    time.sleep(3.0)
    seen = []
    for _ in range(10):
        seen += texts(b.dump_valid("ui_approve"))
        if "批准并安装" in seen:
            break
        vd.swipe(205, 700, 205, 300, 1.0)
    pool = scroll_find("批准并安装", exact=True)
    if not b.pos("批准并安装", pool, exact=True):
        pool = scroll_find("批准并安装", exact=True, up=True)
    tap_exact("批准并安装", pool, 3.5)
    for _ in range(12):
        pool = b.dump_valid("ui_installed")
        if "已安装" in joined(pool) or UI_NAME in joined(pool):
            break
        time.sleep(1.0)
    nav("插件")
    pool = scroll_find(UI_NAME + "启用", exact=True)
    p = b.pos(UI_NAME + "启用", pool, exact=True)
    print("ui enable switch", p, flush=True)
    if p:
        vd.tap(p[0], p[1], 3.0)
    pool = scroll_find(UI_NAME + "禁用", exact=True)
    item("c1_ui_import_enable",
         b.pos(UI_NAME + "禁用", pool, exact=True) is not None,
         [t for t in texts(pool) if UI_NAME in t][:6])
    return "absent"


def restore_ui(state):
    if state == "enabled":
        return True
    nav("插件")
    if state == "disabled":
        pool = scroll_find(UI_NAME + "禁用", exact=True)
        p = b.pos(UI_NAME + "禁用", pool, exact=True)
        if p:
            vd.tap(p[0], p[1], 2.5)
        return True
    # absent at baseline: uninstall (delete data) via its row.
    target = None
    for _ in range(10):
        pool = b.dump_valid("ui_uninst_find")
        name_p = b.pos(UI_NAME, pool, exact=True)
        if name_p:
            cands = [((bb[0] + bb[2]) / 2, (bb[1] + bb[3]) / 2)
                     for t, bb, _ in pool if t == "卸载"
                     and name_p[1] < (bb[1] + bb[3]) / 2
                     < name_p[1] + 340]
            if cands:
                target = cands[0]
                break
        vd.swipe(205, 700, 205, 300, 1.1)
    if not target:
        return False
    vd.tap(target[0], target[1], 1.8)
    pool = scroll_find("卸载并删数据", exact=True, swipes=4)
    if b.pos("卸载并删数据", pool, exact=True):
        b.tap_text("卸载并删数据", pool, 3.0, exact=True)
    pool = poll("ui_uninstalled", "已卸载", tries=12)
    return b.has("已卸载", pool)


# --- scenario -----------------------------------------------------

def call_all_mates(tag):
    """test_call every mate; returns {id: (pong_id, pid, exited)}."""
    out = {}
    for mid in MATES:
        j, pong_id, pid, exited = test_call(mid, f"{tag}_{mid[-2:]}")
        for retry in range(2):
            if pong_id == mid and pid:
                break
            print(f"MATE_RETRY {tag} {mid} {retry}", flush=True)
            j, pong_id, pid, exited = test_call(
                mid, f"{tag}_{mid[-2:]}r{retry}")
        out[mid] = (pong_id, pid, exited)
        print(f"MATE {tag} {mid} pong_id={pong_id} pid={pid} "
              f"exited={exited}", flush=True)
    return out


def distribution(results):
    groups = defaultdict(list)
    for mid, (pong_id, pid, _ex) in results.items():
        if pong_id == mid and pid:
            groups[pid].append(mid)
    return groups


def assert_distribution(tag, results):
    groups = distribution(results)
    sizes = sorted(len(v) for v in groups.values())
    ok = len(groups) == 4 and all(s >= 2 for s in sizes) and \
        sum(sizes) == len(MATES)
    item(tag, ok,
         f"pids={ {pid: v for pid, v in groups.items()} } "
         + ("" if ok else "NOT_CONSTRUCTED: mates do not cover "
            "all 4 slots with >=2 each; crash leg not run"))
    return ok, groups


def scenario():
    print("bundle", BUNDLE, flush=True)
    print("main_before", sh("dumpsys activity activities | "
                            "grep -m1 topResumedActivity"),
          flush=True)
    baseline_present, baseline_enabled = set(), set()
    ui_state, ui_export_ok, orig_theme = "enabled", False, ""
    installed = []          # judge kit ids actually installed
    try:
        sh("am force-stop com.inanib.aster")
        time.sleep(1.0)
        sh("logcat -c")
        pool = b.launch_home()
        item("a0_launch", b.has("搜索", pool), texts(pool)[:15])
        pool = nav("设置")
        orig = [t for t in texts(pool) if t in
                ("默认暗色主题", "默认亮色主题", "跟随系统")]
        orig_theme = orig[0] if orig else ""
        b.set_theme("默认亮色主题")

        # (a) baseline + preclean judge-id residuals.
        seen = sweep_plugin_page("baseline_sweep")
        baseline_present, baseline_enabled = plugin_states(seen)
        print("BASELINE present=", sorted(baseline_present),
              "enabled=", sorted(baseline_enabled), flush=True)
        item("a0_baseline_recorded", True,
             f"present={sorted(baseline_present)} "
             f"enabled={sorted(baseline_enabled)}")
        residuals = [i for i in MATES + [CRASH_ID]
                     if i in baseline_present]
        for rid in residuals:
            uninstall_kit(rid, f"a0_preclean_{rid[-2:]}")
        item("a0_preclean_residuals", True,
             f"residuals={residuals}")
        sh(f"rm -rf {PROJ}/{UI_PROJECT} "
           f"/sdcard/AsterIDE/projects/{UI_PROJECT}; true")

        # (b) 12 mates: import, enable, call, distribution.
        ok_install = 0
        for mid in MATES:
            fname = f"slotmate-{mid[-2:]}.rmx"
            pool = import_rmx(fname, f"b_{mid[-2:]}")
            if "批准安装 PluginKit 插件" not in joined(pool):
                print("mate approval missing", mid,
                      joined(pool)[:250], flush=True)
                continue
            approve_install(f"b_{mid[-2:]}")
            present, _ = kit_card_present(mid, "0.1.0")
            enabled, _ = set_enabled(mid, True,
                                     f"b_{mid[-2:]}_enable")
            if present:
                installed.append(mid)
            if present and enabled:
                ok_install += 1
        item("b1_mates_installed_enabled", ok_install == 12,
             f"{ok_install}/12")
        if ok_install != 12:
            raise JudgeAbort("mates not all installed/enabled")
        results = call_all_mates("b2")
        pong_ok = sum(1 for mid, (pong_id, pid, _e)
                      in results.items()
                      if pong_id == mid and pid)
        item("b2_mates_pong_pid", pong_ok == 12, f"{pong_ok}/12")
        ok, _groups = assert_distribution(
            "b3_distribution_4pid_ge2", results)
        if not ok:
            raise JudgeAbort("NOT_CONSTRUCTED distribution")

        # (c) UI export long-call sample before the crash.
        if SKIP_UI:
            item_skip("c1_ui_import_enable", "SLOTCRASH_SKIP_UI=1")
            item_skip("c2_ui_project_created", "SLOTCRASH_SKIP_UI=1")
            item_skip("c3_ui_export_before", "SLOTCRASH_SKIP_UI=1")
        else:
            ui_state = ensure_ui_enabled(baseline_present,
                                         baseline_enabled)
            created = create_ui_project("c2")
            item("c2_ui_project_created", created, UI_PROJECT)
            if created:
                ui_export_ok, elapsed, ev = do_export("c3")
                item("c3_ui_export_before", ui_export_ok, ev)
            else:
                item("c3_ui_export_before", False,
                     "project not created; export not run")

        # (d) crash package last; refresh mate pids immediately
        # before the crash call (idle-slot recycling or the UI
        # leg must not stale the pid map), re-assert coverage.
        pool = import_rmx("slotcrash.rmx", "d1")
        item("d1_crash_approval",
             "批准安装 PluginKit 插件" in joined(pool)
             and CRASH_ID in joined(pool), joined(pool)[:300])
        approve_install("d1")
        present, _ = kit_card_present(CRASH_ID, "0.1.0")
        enabled, _ = set_enabled(CRASH_ID, True, "d1_enable")
        if present:
            installed.append(CRASH_ID)
        item("d1_crash_installed_enabled", present and enabled,
             f"present={present} enabled={enabled}")
        if not (present and enabled):
            raise JudgeAbort("crash package not installed/enabled")
        before = call_all_mates("d0")
        ok, groups_before = assert_distribution(
            "d0_mates_refresh_distribution", before)
        if not ok:
            raise JudgeAbort("NOT_CONSTRUCTED at refresh")
        jc, _pong, _pid, exited = test_call(CRASH_ID, "d2_crash")
        item("d2_crash_named_worker_exited", exited, jc[:300])
        pool = []
        for _ in range(6):
            pool = b.dump_valid("d3_host_alive")
            if b.has("插件", pool):
                break
            time.sleep(2.0)
        item("d3_host_alive", b.has("插件", pool),
             texts(pool)[:15])
        if not exited:
            raise JudgeAbort("crash call not named WorkerExited")

        # (e) every mate again: exactly one before-pid group is
        # affected (WorkerExited or pid change); other groups
        # keep their pid. First affected call may respawn the
        # slot, so later same-slot mates show the new pid --
        # both count as affected, hence the whole group must be.
        after = call_all_mates("e1")
        affected, unchanged = [], []
        for mid in MATES:
            pid_before = before[mid][1]
            _pong, pid_after, ex = after[mid]
            if ex or pid_after != pid_before:
                affected.append(mid)
            else:
                unchanged.append(mid)
        affected_pids = {before[m][1] for m in affected}
        whole_group = len(affected_pids) == 1 and \
            set(affected) == set(
                groups_before[next(iter(affected_pids))]) \
            if affected_pids else False
        item("e1_exactly_one_group_affected", whole_group,
             f"affected={affected} before_pids={affected_pids} "
             f"groups={dict(groups_before)}")
        item("e2_other_groups_pid_unchanged",
             len(unchanged) == len(MATES) - len(affected)
             and all(after[m][1] == before[m][1]
                     and not after[m][2] for m in unchanged)
             and len({before[m][1] for m in unchanged}) == 3,
             f"unchanged={unchanged}")

        # (f) affected mates respawn: pong again.
        respawn = {}
        for mid in affected:
            j, pong_id, pid, ex = test_call(mid, f"f1_{mid[-2:]}")
            respawn[mid] = (pong_id, pid, ex)
        item("f1_affected_respawn_pong",
             bool(affected) and all(
                 pong_id == mid and pid and not ex
                 for mid, (pong_id, pid, ex) in respawn.items()),
             f"respawn={respawn}")

        # (g) toolchain-class recovery: UI export again.
        if SKIP_UI:
            item_skip("g1_ui_export_after", "SLOTCRASH_SKIP_UI=1")
        elif ui_export_ok:
            ok_g, elapsed, ev = do_export("g1")
            item("g1_ui_export_after", ok_g, ev)
        else:
            item_skip("g1_ui_export_after",
                      "c3 export-before did not succeed; "
                      "recovery leg not meaningful")
    except JudgeAbort as exc:
        print("JUDGE_ABORT", exc, flush=True)
    finally:
        # (h) cleanup + baseline restore, whatever happened.
        cleanup_ok = True
        for pid_ in list(installed):
            if not uninstall_kit(pid_, f"h1_uninstall_{pid_[-2:]}"):
                cleanup_ok = False
        if not SKIP_UI and not restore_ui(ui_state):
            cleanup_ok = False
            print("ui restore failed, state", ui_state, flush=True)
        item("h1_cleanup_uninstalled", cleanup_ok,
             f"installed={installed} ui_state={ui_state}")
        sh(f"rm -rf {PROJ}/{UI_PROJECT} "
           f"/sdcard/AsterIDE/projects/{UI_PROJECT} "
           f"{IMPORT_DIR}/slotmate-*.rmx {IMPORT_DIR}/slotcrash.rmx "
           "/sdcard/Download/tiehuxer.ui-designer.rmx "
           "/sdcard/ui-vd.xml; true")
        item("h3_judge_project_deleted",
             not sh(f"ls {PROJ}/{UI_PROJECT} 2>/dev/null"),
             UI_PROJECT)
        seen = sweep_plugin_page("final_sweep")
        present, enabled = plugin_states(seen)
        judge_left = [i for i in MATES + [CRASH_ID] if i in present]
        baseline_kept = baseline_enabled <= enabled | \
            set(MATES + [CRASH_ID])
        item("h2_baseline_restored",
             not judge_left and baseline_kept,
             f"judge_left={judge_left} "
             f"enabled_now={sorted(enabled)} "
             f"baseline_enabled={sorted(baseline_enabled)}")
        if orig_theme:
            b.set_theme(orig_theme)
        print("projects_after", sh(f"ls {PROJ}"), flush=True)
        print("main_after", sh("dumpsys activity activities | "
                               "grep -m1 topResumedActivity"),
              flush=True)
    failed = [k for k, v in ITEMS.items() if not v]
    print(f"SLOTCRASH1226_DONE items={len(ITEMS)} "
          f"skipped={SKIPPED} failed={failed}", flush=True)


vd.SCENARIOS["slotcrash1226"] = scenario
vd.FRAME_MARKS["slotcrash1226"] = []
if __name__ == "__main__":
    sys.argv = [sys.argv[0], "slotcrash1226"]
    vd.sh("adb", "push", os.path.expanduser(
        "~/phone-verify-inbox/scrcpy-server.jar"),
        "/data/local/tmp/scrcpy-server.jar")
    vd.main()
