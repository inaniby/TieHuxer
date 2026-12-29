#!/usr/bin/env python3
# Acceptance 2026-12-25: PluginKit migration phase 4 (legacy
# registry cleanup + .hpk declaration/grants). Virtual display
# only; judge lock held by caller, who installs the judged debug
# APK first. Bundle dir: $PK4_BUNDLE or
# /sdcard/pk4judge/pluginkit4-bundle. Runs on phone (Termux),
# adb local. Stages (default all, state carries across):
#   m: legacy migration cleanup no-loss (single row/menu/project
#      type/greeting/grants subset); sets up legacy state first
#      when absent (install .rmx, close designer grant, enable,
#      registry greeting override, cold start triggers cleanup)
#   d: declared .hpk approval grant checkboxes (close workspace),
#      menu/settings/ping, delete+reinstall full grants, badabi
#   h: hello ping, upgrade keeps marker, cold start x3 median,
#      first-call cold vs hot timing
#   c: completion cold (worker killed) x5 / hot x5 elapsed_ms,
#      static+dynamic candidates, worker PSS
#   x: cleanup uninstalls, theme restore, project removal
# Same-slot crash collateral NOT constructed this round (named).
import importlib.util
import json
import os
import re
import statistics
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
DECLARED_ID = "example.pluginkit-declared"
LEGACY_ID = "example.native-hello"
LEGACY_NAME = "你好原生（示例插件）"
DECLARED_NAME = "四期声明示例"
NAME = "PK4Judge"
BASE = f"/sdcard/AsterIDE/Projects/{NAME}"
BASE_L = f"/sdcard/AsterIDE/projects/{NAME}"
BUNDLE = os.environ.get("PK4_BUNDLE", "/sdcard/pk4judge/pluginkit4-bundle")
IMPORT_DIR = "/sdcard/AsterIDE/import"
REGISTRY = "/sdcard/AsterIDE/plugins/registry.json"
GREETING = os.environ.get("PK4_GREETING", "PK4问候语")
ITEMS = {}
STAGE = sys.argv[1] if len(sys.argv) > 1 else "all"


def item(n, ok, ev=""):
    ITEMS[n] = bool(ok)
    print(f"ITEM {n} {'PASS' if ok else 'FAIL'} {str(ev)[:500]}",
          flush=True)


def note(msg):
    print("NOTE", msg, flush=True)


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


def sweep_page(label):
    """Scroll a page top->bottom collecting all texts."""
    for _ in range(6):
        vd.swipe(205, 300, 205, 700, 0.7)
    seen = []
    for _ in range(10):
        seen += texts(b.dump_valid(label))
        vd.swipe(205, 700, 205, 300, 0.9)
    seen += texts(b.dump_valid(label + "_end"))
    return seen


def registry_entry(plugin_id):
    try:
        with open(REGISTRY) as f:
            data = json.load(f)
    except Exception as e:
        print("registry read fail", e, flush=True)
        return None
    for entry in data.get("plugins", []):
        if entry.get("manifest", {}).get("id") == plugin_id:
            return entry
    return None


def cold_start(tag):
    """force-stop, am start -W, wait home interactive.
    Returns (total_ms, home_ms)."""
    sh("am force-stop com.inanib.aster")
    time.sleep(1.0)
    t0 = time.time()
    out = sh(f"am start -W --display {vd.display_id} "
             "-n com.inanib.aster/.MainActivity")
    m = re.search(r"TotalTime:\s*(\d+)", out)
    total = int(m.group(1)) if m else None
    home_ms = None
    for _ in range(30):
        pool = b.dump_valid(tag + "_cold", 2)
        if b.has("搜索", pool) and b.pos("功能", pool, exact=True,
                                         ymin=820):
            home_ms = int((time.time() - t0) * 1000)
            break
        time.sleep(0.5)
    print(f"cold_start {tag} TotalTime={total} home_ms={home_ms} "
          f"out={out.splitlines()[-4:]}", flush=True)
    return total, home_ms


# --- kit package helpers (from vd-pluginkit3.py) -------------------

def import_hpk(fname, tag):
    local = os.path.join(BUNDLE, fname)
    if not os.path.isfile(local):
        item(tag + "_bundle_present", False, local)
        return []
    sh(f"mkdir -p {IMPORT_DIR}")
    sh(f"rm -f {IMPORT_DIR}/*.rmx; true")
    vd.sh("adb", "push", local, f"{IMPORT_DIR}/{fname}")
    pool = nav("插件")
    pool = scroll_find("导入插件", exact=True)
    b.tap_text("导入插件", pool, 2.5, exact=True)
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
    pool = []
    for i in range(25):
        if i >= 3:
            vd.swipe(205, 700, 205, 300, 0.8)
        pool = b.dump_valid(tag + "_inspect")
        j = joined(pool)
        if "批准安装 PluginKit 插件" in j or \
                "批准升级 PluginKit 插件" in j:
            break
        if "badabi" in fname and ("cpp_abi" in j or "不符" in j):
            break
        if i >= 2 and ("PluginKit：" in j or "未通过" in j
                       or "no HuxerUI index" in j):
            print("inspect error early exit", j[:200], flush=True)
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


def set_enabled(plugin_id, enabled, tag, display_name=None):
    label = (display_name or plugin_id) + ("启用" if enabled else "禁用")
    pool = scroll_find(label, exact=True)
    p = b.pos(label, pool, exact=True)
    print("switch", label, p, flush=True)
    if p:
        vd.tap(p[0], p[1], 2.5)
    want = "已启用" if enabled else "已禁用"
    pool = poll(tag, want, tries=8)
    return b.has(want, pool), pool


def test_call(plugin_id, tag):
    pool = nav("插件")
    pool = scroll_find(plugin_id)
    idp = None
    for t, bb, _ in pool:
        if t.startswith(plugin_id + " ·"):
            idp = ((bb[0] + bb[2]) / 2, (bb[1] + bb[3]) / 2)
            break
    target = None
    if idp:
        cands = [((bb[0] + bb[2]) / 2, (bb[1] + bb[3]) / 2)
                 for t, bb, _ in pool if t == "测试调用"
                 and idp[1] - 20 < (bb[1] + bb[3]) / 2 < idp[1] + 280]
        if cands:
            target = cands[0]
    print("test_call target", plugin_id, target, flush=True)
    t0 = time.time()
    if target:
        vd.tap(target[0], target[1], 0.3)
    pool = []
    for i in range(20):
        # Result message renders at page top; the kit row may be
        # scrolled far down (observed 2026-12-25: pong only seen
        # in the next stage's pool). Scroll up while waiting.
        if i in (2, 5, 9):
            vd.swipe(205, 300, 205, 700, 0.7)
        pool = b.dump_valid(tag)
        j = joined(pool)
        if "调用结果" in j or "WorkerExited" in j or "失败" in j \
                or "已退出" in j or "崩溃" in j:
            break
        time.sleep(0.5)
    elapsed = int((time.time() - t0) * 1000)
    j = joined(pool)
    marker = re.search(r'\\?"marker\\?"\s*:\s*\\?"([^"\\]+)', j)
    pid = re.search(r'\\?"pid\\?"\s*:\s*(\d+)', j)
    if not pid:
        pid = re.search(r'pid=(\d+)', j)
    print(f"test_call {tag} elapsed_ms={elapsed}", flush=True)
    return j, marker.group(1) if marker else None, \
        int(pid.group(1)) if pid else None, elapsed


def uninstall_kit(plugin_id, delete_data, tag):
    pool = nav("插件")
    pool = scroll_find(plugin_id)
    idp = None
    for t, bb, _ in pool:
        if t.startswith(plugin_id + " ·"):
            idp = ((bb[0] + bb[2]) / 2, (bb[1] + bb[3]) / 2)
            break
    target = None
    if idp:
        cands = [((bb[0] + bb[2]) / 2, (bb[1] + bb[3]) / 2)
                 for t, bb, _ in pool if t == "卸载"
                 and idp[1] - 20 < (bb[1] + bb[3]) / 2 < idp[1] + 280]
        if cands:
            target = cands[0]
    print("uninstall_kit target", plugin_id, target, flush=True)
    if not target:
        item(tag, False, "no 卸载 button in kit row")
        return False
    vd.tap(target[0], target[1], 2.0)
    label = "卸载并删数据" if delete_data else "卸载保留数据"
    pool = scroll_find(label, exact=True, swipes=4)
    if b.pos(label, pool, exact=True):
        b.tap_text(label, pool, 3.0, exact=True)
    pool = poll(tag + "_msg", "已卸载", tries=8)
    gone, _ = kit_card_present(plugin_id)
    ok = b.has("已卸载", pool) or not gone
    item(tag, ok, joined(pool)[:200])
    return ok


def uninstall_installed(display_name, delete_data, tag):
    """InstalledCard (registry/kit-sourced) uninstall."""
    pool = nav("插件")
    target = None
    for _ in range(12):
        pool = b.dump_valid(tag + "_find")
        name_p = b.pos(display_name, pool, exact=True)
        if name_p:
            cands = [((bb[0] + bb[2]) / 2, (bb[1] + bb[3]) / 2)
                     for t, bb, _ in pool if t == "卸载"
                     and name_p[1] < (bb[1] + bb[3]) / 2
                     < name_p[1] + 420]
            if cands:
                target = cands[0]
                break
        vd.swipe(205, 700, 205, 300, 1.1)
    print("uninstall_installed target", display_name, target,
          flush=True)
    if not target:
        item(tag, False, "no 卸载 button near " + display_name)
        return False
    vd.tap(target[0], target[1], 1.8)
    label = "卸载并删数据" if delete_data else "卸载保留数据"
    pool = scroll_find(label, exact=True, swipes=4)
    if b.pos(label, pool, exact=True):
        b.tap_text(label, pool, 3.0, exact=True)
    pool = poll(tag + "_msg", "已卸载", tries=8)
    item(tag, b.has("已卸载", pool), joined(pool)[:200])
    return b.has("已卸载", pool)


def grant_switch_off(service_id, tag):
    """Approval card grant switch: semantics label = service id."""
    pool = scroll_find(service_id, exact=True, swipes=6)
    p = b.pos(service_id, pool, exact=True)
    print("grant switch", service_id, p, flush=True)
    if p:
        vd.tap(p[0], p[1], 1.5)
    item(tag, p is not None, f"switch {service_id} at {p}")
    return p is not None


def plugin_settings(display_name, tag):
    """设置 -> 项目管理器 group row -> declared settings page."""
    pool = nav("设置")
    pool = scroll_find(display_name, exact=True)
    p = b.pos(display_name, pool, exact=True)
    print("settings row", display_name, p, flush=True)
    if p:
        vd.tap(p[0], p[1], 2.0)
    pool = b.dump_valid(tag + "_settings")
    seen = texts(pool)
    for _ in range(4):
        vd.swipe(205, 700, 205, 300, 0.9)
        seen += texts(b.dump_valid(tag + "_settings_scroll"))
    return seen


# --- stage m: legacy migration cleanup -----------------------------

def make_judge_project():
    sh(f"rm -rf {BASE} {BASE_L}; true")
    p2.make_project(NAME, ["类 启动窗口 : 窗口",
                           "    事件 启动窗口:创建完毕()",
                           "        弹出提示([[PK4]])",
                           "    结束 事件", "结束 类"],
                    "com.inanib.pk4judge")
    sh("printf '%s' '{\"name\":\"PK4Judge\","
       "\"typeId\":\"cn.tiecode.android\","
       "\"app_name\":\"PK4Judge\","
       "\"app_pkg\":\"com.inanib.pk4judge\"}' > "
       f"{BASE}/project.json")


def setup_legacy():
    """No legacy state on device: install .rmx in the phase-4
    package, close the designer grant, enable, write greeting
    override into registry (string setting UI is display-only,
    plugin_page.cpp SettingsRows), cold start = migration."""
    local = os.path.join(BUNDLE, "example.native-hello.rmx")
    item("m0_bundle_present", os.path.isfile(local), local)
    vd.sh("adb", "push", local, "/sdcard/Download/example.native-hello.rmx")
    out = sh("am start -W --display " + str(vd.display_id) +
             " -a android.intent.action.VIEW"
             " -d file:///sdcard/Download/example.native-hello.rmx"
             " -t application/octet-stream"
             " -n com.inanib.aster/.MainActivity")
    print("view intent", out[-200:], flush=True)
    time.sleep(3.0)
    seen = []
    for _ in range(8):
        seen += texts(b.dump_valid("m0_approve"))
        if "批准并安装" in seen:
            break
        vd.swipe(205, 700, 205, 300, 1.0)
    j = " ".join(seen)
    item("m0_legacy_approval_card",
         "批准安装插件？" in j and LEGACY_NAME in j
         and "申请的宿主服务（可逐项关掉）" in j
         and "设计器" in j and "工作区文件" in j,
         j[:350])
    grant_switch_off("tiehuxer.host.designer", "m0_close_designer_grant")
    pool = scroll_find("批准并安装", exact=True)
    if not b.pos("批准并安装", pool, exact=True):
        pool = scroll_find("批准并安装", exact=True, up=True)
    b.tap_text("批准并安装", pool, 3.5, exact=True)
    pool = poll("m0_installed", "已转换进 PluginKit", tries=8)
    item("m0_legacy_converted", "已转换进 PluginKit" in joined(pool),
         joined(pool)[:200])
    entry = registry_entry(LEGACY_ID)
    print("registry before greeting edit:",
          json.dumps(entry, ensure_ascii=False)[:600] if entry else None,
          flush=True)
    # Greeting override BEFORE enabling: enabling runs the
    # focused legacy migration, whose stage-4 cleanup removes
    # the registry entry (observed 2026-12-25 first run), so a
    # post-enable registry edit has nothing to edit. Force-stop
    # first so the app cannot overwrite registry.json.
    sh("am force-stop com.inanib.aster")
    time.sleep(1.0)
    ok = False
    try:
        with open(REGISTRY) as f:
            data = json.load(f)
        for e in data.get("plugins", []):
            if e.get("manifest", {}).get("id") == LEGACY_ID:
                e.setdefault("settings_overrides", {})["greeting"] = GREETING
                ok = True
        with open(REGISTRY, "w") as f:
            json.dump(data, f, ensure_ascii=False)
    except Exception as e:
        print("greeting edit fail", e, flush=True)
    entry = registry_entry(LEGACY_ID)
    item("m0_greeting_override_written",
         ok and entry
         and entry.get("settings_overrides", {}).get("greeting") == GREETING,
         json.dumps(entry, ensure_ascii=False)[:400] if entry else "none")
    grants = entry.get("granted_services", []) if entry else []
    item("m0_grants_subset_recorded",
         "tiehuxer.host.designer" not in grants and len(grants) == 6,
         str(grants))
    # Now enable: focused migration + cleanup moves the greeting
    # override and grant subset into PluginKit/snapshot.
    b.launch_home()
    pool = nav("插件")
    pool = scroll_find(LEGACY_NAME + "启用", exact=True)
    p = b.pos(LEGACY_NAME + "启用", pool, exact=True)
    if p:
        vd.tap(p[0], p[1], 3.0)
    pool = poll("m0_enabled", "已启用（原生档 PluginKit worker 执行）",
                tries=8)
    item("m0_legacy_enabled",
         "已启用（原生档 PluginKit worker 执行）" in joined(pool),
         joined(pool)[:250])


def stage_m():
    sh("am force-stop com.inanib.aster")
    time.sleep(1.0)
    sh("logcat -c")
    pool = b.launch_home()
    item("m_launch", b.has("搜索", pool), texts(pool)[:15])
    pool = nav("设置")
    orig = [t for t in texts(pool) if t in
            ("默认暗色主题", "默认亮色主题", "跟随系统")]
    print("ORIG_THEME", orig, flush=True)
    with open(os.path.expanduser("~/vd-verify/pk4-orig-theme.txt"),
              "w") as f:
        f.write(orig[0] if orig else "")
    b.set_theme("默认亮色主题")
    make_judge_project()

    entry = registry_entry(LEGACY_ID)
    nav("插件")
    seen = sweep_page("m_plugin_sweep0")
    present = LEGACY_NAME in seen or \
        any(t.startswith(LEGACY_ID + " ·") for t in seen)
    print("legacy present", present, "registry entry",
          bool(entry), [t for t in seen if "native-hello" in t
                        or t == LEGACY_NAME][:6], flush=True)
    if present and os.environ.get("PK4_FORCE_SETUP") == "1":
        uninstall_installed(LEGACY_NAME, True, "m0_preclean_legacy")
        present = False
    if not present:
        setup_legacy()
    else:
        note("legacy pre-existing; greeting/grants judged against "
             "pre-install record passed by caller env")
    # Cold start triggers batch migration + stage-4 cleanup.
    sh("logcat -c")
    total, home_ms = cold_start("m_migrate")
    lines = []
    for _ in range(15):
        lines = probe_lines("legacy_migration")
        if lines:
            break
        time.sleep(1.0)
    item("m_migration_probe",
         bool(lines) and "旧原生插件迁移：" in lines[-1]
         and "失败" not in lines[-1],
         lines[-2:])
    problems = [ln for ln in probe_lines("声明快照")
                + probe_lines("无授权记录")]
    item("m_no_snapshot_problems", not problems, problems[-3:])

    # Single row: installed card once, no kit-section duplicate.
    nav("插件")
    seen = sweep_page("m_plugin_sweep1")
    name_rows = seen.count(LEGACY_NAME)
    kit_dup = any(t.startswith(LEGACY_ID + " ·") for t in seen)
    item("m_single_row_no_dup",
         name_rows >= 1 and not kit_dup,
         f"name_occurrences={name_rows} kit_dup={kit_dup} "
         f"{[t for t in seen if 'native-hello' in t][:8]}")
    # Pre-existing user plugin (example.my-plugin, enabled,
    # 4 grants) must survive migration cleanup as one row.
    item("m_user_plugin_kept", "我的插件" in seen,
         [t for t in seen if "my-plugin" in t or t == "我的插件"][:6])
    grant_lines = [t for t in seen if t.startswith("已授权服务：")]
    legacy_grants = [t for t in grant_lines if "补全查询" in t]
    item("m_grants_subset_kept",
         bool(legacy_grants)
         and all("设计器" not in t for t in legacy_grants),
         str(grant_lines))
    entry_after = registry_entry(LEGACY_ID)
    item("m_registry_entry_cleaned", entry_after is None,
         json.dumps(entry_after, ensure_ascii=False)[:300]
         if entry_after else "registry entry gone")
    prog = sh("ls /sdcard/AsterIDE/Programs/example.native-hello/ 2>&1")
    print("Programs legacy dir after cleanup:", prog[:200], flush=True)

    # Greeting survived: settings page value + menu toast.
    seen = plugin_settings(LEGACY_NAME, "m")
    item("m_greeting_in_settings",
         GREETING in seen and "问候语" in seen, str(seen[:20]))
    pool = open_proj(NAME)
    item("m_editor_open", b.has("初始代码.t", pool), texts(pool)[:12])
    before = len(probe_lines("native_plugin invoke"))
    tapped = dots_item("你好原生…")
    lines = probe_lines("native_plugin invoke")
    for _ in range(15):
        if len(lines) > before:
            break
        time.sleep(1.0)
        lines = probe_lines("native_plugin invoke")
    toasts = probe_lines("csc_bridge toast")
    item("m_legacy_menu_call_greeting",
         tapped and len(lines) > before and "ok=1" in lines[-1]
         and any(GREETING in ln for ln in toasts),
         f"{lines[-2:]} toast={toasts[-2:]}")
    # Designer grant was closed: snapshot menu must refuse by name
    # (or the item is absent); host demo still works.
    before = len(probe_lines("native_plugin invoke"))
    tapped = dots_item("原生设计器快照")
    time.sleep(2.0)
    lines = probe_lines("native_plugin invoke")[before:]
    toasts = probe_lines("csc_bridge toast")
    denied = (not tapped) or any("ok=0" in ln for ln in lines) or \
        any(w in ln for ln in toasts[-3:]
            for w in ("未授权", "授权", "拒绝", "designer"))
    item("m_designer_grant_denied", denied,
         f"tapped={tapped} lines={lines[-2:]} toast={toasts[-2:]}")
    if tapped:
        b.key(4, 0.8)

    # Project type list contains the legacy-declared type+template.
    pool = go_home()
    vd.tap(351, 838, 1.5)
    pool = b.dump_valid("m_create_sheet")
    b.tap_text("创建工程", pool, 1.8, exact=False, fallback=(205, 664))
    pool = b.dump_valid("m_create")
    vd.tap(250, 169, 1.6)
    seen = texts(b.dump_valid("m_types"))
    for _ in range(6):
        if "原生工具链示例工程" in seen:
            break
        vd.swipe(205, 600, 205, 300, 1.0)
        seen += texts(b.dump_valid("m_types_scroll"))
    item("m_project_type_listed", "原生工具链示例工程" in seen,
         str(seen[:30]))
    if "原生工具链示例工程" in seen:
        pool = scroll_find("原生工具链示例工程", exact=True, swipes=4)
        b.tap_text("原生工具链示例工程", pool, 1.8, exact=True)
        pool = b.dump_valid("m_type_form")
        item("m_project_template_listed",
             b.has("原生工具链模板", pool) or b.has("工程名称", pool),
             texts(pool)[:25])
    go_home()


# --- stage d: declared .hpk grants + badabi ------------------------

def declared_install(close_workspace, tag):
    pool = import_hpk("pluginkit-declared.rmx", tag)
    j = joined(pool)
    seen = [j]
    for _ in range(6):
        if "批准并安装" in j and "工作区文件" in j:
            break
        vd.swipe(205, 700, 205, 300, 0.9)
        pool = b.dump_valid(tag + "_approval_scroll")
        j = joined(pool)
        seen.append(j)
    allj = " ".join(seen)
    item(tag + "_approval_grant_card",
         "批准安装 PluginKit 插件？" in allj
         and DECLARED_ID in allj
         and "申请的宿主服务（可逐项关掉）" in allj
         and "诊断上报" in allj and "工作区文件" in allj,
         allj[:400])
    if close_workspace:
        grant_switch_off("tiehuxer.host.workspace",
                         tag + "_close_workspace")
    pool = approve_install(tag)
    item(tag + "_installed_msg", "已安装" in joined(pool),
         joined(pool)[:200])
    ok, pool = set_enabled(DECLARED_ID, True, tag + "_enable",
                           display_name=DECLARED_NAME)
    if not ok:
        ok, pool = set_enabled(DECLARED_ID, True, tag + "_enable2")
    item(tag + "_enabled", ok, joined(pool)[:200])
    sh(f"rm -f {IMPORT_DIR}/pluginkit-declared.rmx; true")


def declared_grant_lines():
    nav("插件")
    seen = sweep_page("d_plugin_sweep")
    return seen, [t for t in seen if t.startswith("已授权服务：")]


def stage_d():
    declared_install(True, "d1")
    seen, grant_lines = declared_grant_lines()
    item("d1_grants_only_diagnostics",
         "已授权服务：诊断上报" in grant_lines,
         str(sorted(set(grant_lines))))
    item("d1_single_row",
         DECLARED_NAME in seen
         and not any(t.startswith(DECLARED_ID + " ·") for t in seen),
         [t for t in seen if "declared" in t or t == DECLARED_NAME][:6])
    seen = plugin_settings(DECLARED_NAME, "d1")
    item("d1_settings_greeting_visible",
         "问候语" in seen and "四期声明示例" in seen, str(seen[:20]))
    note("string setting edit UI is display-only in "
         "plugin_page.cpp SettingsRows (pre-existing); "
         "greeting edit judged via registry override in stage m")
    pool = open_proj(NAME)
    before = len(probe_lines("native_plugin invoke"))
    tapped = dots_item("四期声明菜单…")
    lines = probe_lines("native_plugin invoke")
    for _ in range(15):
        if len(lines) > before:
            break
        time.sleep(1.0)
        lines = probe_lines("native_plugin invoke")
    toasts = probe_lines("csc_bridge toast")
    pool = b.dump_valid("d1_menu_after")
    item("d1_declared_menu_ping",
         tapped and len(lines) > before and "ok=1" in lines[-1],
         f"tapped={tapped} {lines[-2:]} toast={toasts[-2:]} "
         f"ui={texts(pool)[:15]}")

    # Delete-data uninstall, reinstall full grants: both recorded.
    uninstall_installed(DECLARED_NAME, True, "d2_uninstall_delete")
    declared_install(False, "d2")
    seen, grant_lines = declared_grant_lines()
    item("d2_grants_both_recorded",
         "已授权服务：诊断上报、工作区文件" in grant_lines,
         str(sorted(set(grant_lines))))

    # Bad cpp_abi: named refusal listing both identities.
    pool = import_hpk("pluginkit-hello-badabi.rmx", "d3")
    j = joined(pool)
    refused_at_inspect = "批准安装 PluginKit 插件？" not in j
    if not refused_at_inspect:
        pool = approve_install("d3")
        j = joined(pool)
    abis = re.findall(r"android-[0-9a-f]{16,}-[^\s，,）)]+", j)
    named = ("cpp_abi" in j or "ABI" in j) and \
        any(w in j for w in ("不符", "不匹配", "重编", "拒绝",
                             "失败", "mismatch", "incompatible"))
    item("d3_badabi_named_refusal", named,
         f"refused_at_inspect={refused_at_inspect} abis={abis} {j[:350]}")
    sh(f"rm -f {IMPORT_DIR}/pluginkit-hello-badabi.rmx; true")


# --- stage h: hello ping/upgrade + cold start ----------------------

def stage_h():
    present, _ = kit_card_present(HELLO_ID)
    if present:
        uninstall_kit(HELLO_ID, True, "h0_preclean_uninstall")
    pool = import_hpk("pluginkit-hello.rmx", "h1")
    j = joined(pool)
    item("h1_approval_card",
         "批准安装 PluginKit 插件？" in j and HELLO_ID in j
         and "0.1.0" in j, j[:300])
    approve_install("h1")
    present, _ = kit_card_present(HELLO_ID, "0.1.0")
    item("h1_installed", present, "")
    ok, _ = set_enabled(HELLO_ID, True, "h1_enable")
    item("h1_enabled", ok, "")
    j, marker, pid, ms = test_call(HELLO_ID, "h1_call")
    item("h1_ping_pong",
         "pong" in j and marker == "pk3-0.1.0" and pid,
         f"marker={marker} pid={pid} ms={ms} {j[:250]}")
    sh(f"rm -f {IMPORT_DIR}/pluginkit-hello.rmx; true")

    pool = import_hpk("pluginkit-hello-v2.rmx", "h2")
    j = joined(pool)
    item("h2_upgrade_approval",
         "批准" in j and HELLO_ID in j and "0.2.0" in j, j[:300])
    approve_install("h2")
    present, _ = kit_card_present(HELLO_ID, "0.2.0")
    item("h2_upgraded_to_v2", present, "")
    set_enabled(HELLO_ID, True, "h2_enable")
    j, marker, pid, ms = test_call(HELLO_ID, "h2_call")
    item("h2_upgrade_keeps_marker", marker == "pk3-0.1.0",
         f"marker={marker} pid={pid} ms={ms} {j[:250]}")
    sh(f"rm -f {IMPORT_DIR}/pluginkit-hello-v2.rmx; true")

    totals, homes = [], []
    for i in range(3):
        total, home_ms = cold_start(f"h3_{i}")
        if total:
            totals.append(total)
        if home_ms:
            homes.append(home_ms)
        time.sleep(1.0)
    item("h3_cold_start_x3", len(totals) == 3 and len(homes) == 3,
         f"TotalTime={totals} median="
         f"{statistics.median(totals) if totals else None} "
         f"home_ms={homes} median="
         f"{statistics.median(homes) if homes else None}")
    note("noribbon cold-start contrast not run: judged package is "
         "debug (bundle .hpk cpp_abi debug); noribbon install "
         "would replace the judged host mid-round")
    # First plugin call after cold start (worker cold) vs hot.
    j, marker, pid, cold_ms = test_call(HELLO_ID, "h4_first_call")
    item("h4_first_call_after_cold",
         "pong" in j and marker == "pk3-0.1.0",
         f"cold_ms={cold_ms} pid={pid} marker={marker} {j[:200]}")
    j, marker, pid2, hot_ms = test_call(HELLO_ID, "h4_hot_call")
    item("h4_hot_call", "pong" in j,
         f"hot_ms={hot_ms} pid={pid2} cold_ms={cold_ms}")


# --- stage c: completion cold/hot ----------------------------------

def worker_pids():
    out = sh("ps -A -o PID,NAME | grep hpk_worker")
    print("ps workers:", out[:500], flush=True)
    pids = []
    for ln in out.splitlines():
        m = re.match(r"\s*(\d+)\s+(\S+)", ln)
        if m:
            pids.append((int(m.group(1)), m.group(2)))
    return pids


def completion_once(tag):
    # Back key after a popup can exit the editor to home
    # (observed 2026-12-25 c0_warm); reopen before timing.
    pool = b.dump_valid(tag + "_where")
    if not b.has("初始代码.t", pool):
        pool = open_proj(NAME)
        vd.tap(120, 200, 1.2)
        b.key(123, 0.5)
        sh(f"input -d {vd.display_id} text yu")
        time.sleep(1.0)
    before = len(probe_lines("native_completion"))
    pool = b.dump_valid(tag + "_bar")
    p = b.pos("补全", pool, exact=True)
    tries = 0
    while not p and tries < 8:
        vd.swipe(320, 875, 140, 875, 0.8)
        pool = b.dump_valid(tag + "_bar_swipe")
        p = b.pos("补全", pool, exact=True)
        tries += 1
    if p:
        vd.tap(p[0], p[1], 1.2)
    elapsed = None
    ok = None
    for _ in range(12):
        lines = probe_lines("native_completion")[before:]
        if lines:
            m = re.search(r"elapsed_ms=(\d+)", lines[-1])
            elapsed = int(m.group(1)) if m else None
            ok = "ok=1" in lines[-1]
            break
        time.sleep(0.5)
    pool = b.dump_valid(tag + "_popup")
    seen = texts(pool)
    for _ in range(4):
        if "原生动态补全" in seen and "原生静态符号" in seen:
            break
        vd.swipe(200, 285, 200, 175, 0.8)
        seen += texts(b.dump_valid(tag + "_popup_scroll"))
    print(f"completion {tag} elapsed={elapsed} ok={ok} "
          f"dyn={'原生动态补全' in seen} "
          f"static={'原生静态符号' in seen}", flush=True)
    b.key(4, 0.8)
    time.sleep(0.6)
    return elapsed, ok, "原生动态补全" in seen, \
        "原生静态符号" in seen


def kill_workers():
    pids = worker_pids()
    killed = []
    for pid, name in pids:
        out = sh(f"kill -9 {pid}; echo rc=$?")
        alive = str(pid) in sh(f"ps -A -o PID,NAME | grep {pid}")
        if alive:
            # Termux-local su (KernelSU) fallback.
            r = vd.sh("su", "-c", f"kill -9 {pid}")
            out += f" su_rc={r.returncode}"
            alive = str(pid) in sh(f"ps -A -o PID,NAME | grep {pid}")
        killed.append((pid, name, out[-40:], not alive))
    print("killed workers", killed, flush=True)
    return killed


def stage_c():
    pool = open_proj(NAME)
    vd.tap(120, 200, 1.2)
    b.key(123, 0.5)  # MOVE_END
    # Static candidate leg: full pinyin auto-opens the popup
    # (vd-native-p5s3-1222 completion()).
    before = len(probe_lines("native_completion"))
    sh(f"input -d {vd.display_id} text yuansheng")
    for _ in range(20):
        if len(probe_lines("native_completion")) > before:
            break
        time.sleep(0.5)
    time.sleep(1.0)
    seen = texts(b.dump_valid("c0_popup"))
    for _ in range(4):
        if "原生静态符号" in seen and "原生动态补全" in seen:
            break
        vd.swipe(200, 285, 200, 175, 0.8)
        seen += texts(b.dump_valid("c0_popup_scroll"))
    lines = probe_lines("native_completion")[before:]
    item("c0_completion_candidates",
         "原生静态符号" in seen or "原生动态补全" in seen,
         f"static={'原生静态符号' in seen} "
         f"dyn={'原生动态补全' in seen} probe={lines[-2:]}")
    item("c0_completion_probe_ok",
         any("ok=1" in ln for ln in lines), str(lines[-2:]))
    # Timing legs: typing yuansheng auto-invokes dynamic
    # completion (probe elapsed_ms); the symbol-bar 补全 button
    # reuses the open popup without a fresh invoke (observed
    # 2026-12-25: candidates shown, no new probe line).
    def typed_attempt(tag, kill_first):
        b.key(4, 0.8)  # close popup
        pool = b.dump_valid(tag + "_where")
        if not b.has("初始代码.t", pool):
            open_proj(NAME)
            vd.tap(120, 200, 1.2)
            b.key(123, 0.5)
        for _ in range(9):
            b.key(67, 0.12)
        killed = kill_workers() if kill_first else []
        if kill_first:
            time.sleep(1.0)
        elapsed = ok = None
        static = dyn = False
        for attempt in range(2):
            before = len(probe_lines("native_completion"))
            sh(f"input -d {vd.display_id} text yuansheng")
            for _ in range(20):
                lines = probe_lines("native_completion")[before:]
                if lines:
                    m = re.search(r"elapsed_ms=(\d+)", lines[-1])
                    elapsed = int(m.group(1)) if m else None
                    ok = "ok=1" in lines[-1]
                    break
                time.sleep(0.5)
            seen = texts(b.dump_valid(tag + "_popup"))
            for _ in range(3):
                if "原生静态符号" in seen:
                    break
                vd.swipe(200, 285, 200, 175, 0.8)
                seen += texts(b.dump_valid(tag + "_popup_scroll"))
            static = "原生静态符号" in seen
            dyn = "原生动态补全" in seen
            if elapsed is not None or static:
                break
            # Neither invoke nor static fallback: clear, retype.
            b.key(4, 0.8)
            for _ in range(9):
                b.key(67, 0.12)
            print(f"typed {tag} retry", flush=True)
        print(f"typed {tag} elapsed={elapsed} ok={ok} "
              f"static={static} dyn={dyn} killed={killed}",
              flush=True)
        return elapsed, ok, static, dyn

    # Cold: worker just killed; checklist allows abstention
    # recorded with static fallback instead of a timing.
    cold = []
    cold_detail = []
    for i in range(5):
        elapsed, ok, static, dyn = typed_attempt(
            f"c1_cold{i}", True)
        if elapsed is not None:
            cold.append(elapsed)
        cold_detail.append((elapsed, ok, static, dyn))
    item("c1_completion_cold_x5",
         all((e is not None and o) or s
             for e, o, s, d in cold_detail),
         f"cold_ms={cold} detail={cold_detail} median="
         f"{statistics.median(cold) if cold else None}")
    hot = []
    hot_detail = []
    for i in range(5):
        elapsed, ok, static, dyn = typed_attempt(
            f"c2_hot{i}", False)
        if elapsed is not None:
            hot.append(elapsed)
        hot_detail.append((elapsed, ok, static, dyn))
    item("c2_completion_hot_x5",
         len(hot) == 5 and all(o for e, o, s, d in hot_detail),
         f"hot_ms={hot} detail={hot_detail} median="
         f"{statistics.median(hot) if hot else None}")
    pids = worker_pids()
    pss = []
    for pid, name in pids:
        out = sh(f"dumpsys meminfo {pid} | grep -i 'TOTAL PSS'")
        print("meminfo", pid, name, out[:200], flush=True)
        m = re.search(r"TOTAL PSS:\s*([\d,]+)", out)
        if m:
            pss.append((name, int(m.group(1).replace(",", ""))))
    item("c3_worker_pss_recorded", bool(pss), str(pss))
    # Undo typed text without saving.
    b.key(4, 0.8)
    for _ in range(9):
        b.key(67, 0.12)


# --- stage x: cleanup ----------------------------------------------

def stage_x():
    uninstall_installed(DECLARED_NAME, True, "x_declared_uninstall")
    uninstall_kit(HELLO_ID, True, "x_hello_uninstall")
    uninstall_installed(LEGACY_NAME, True, "x_legacy_uninstall")
    sh(f"rm -rf {BASE} {BASE_L} "
       "/sdcard/Download/example.native-hello.rmx "
       f"{IMPORT_DIR}/*.rmx /sdcard/ui-vd.xml; true")
    orig = ""
    try:
        orig = open(os.path.expanduser(
            "~/vd-verify/pk4-orig-theme.txt")).read().strip()
    except Exception:
        pass
    if orig:
        b.set_theme(orig)
    pool = nav("设置")
    now = [t for t in texts(pool) if t in
           ("默认暗色主题", "默认亮色主题", "跟随系统")]
    item("x_theme_restored", not orig or now == [orig],
         f"orig={orig} now={now}")
    print("projects_after", sh("ls /sdcard/AsterIDE/Projects"),
          flush=True)
    print("projects_lower_after",
          sh("ls /sdcard/AsterIDE/projects"), flush=True)
    nav("插件")
    seen = sweep_page("x_plugin_sweep")
    leftovers = [t for t in seen if t in
                 (LEGACY_NAME, DECLARED_NAME)
                 or t.startswith(HELLO_ID + " ·")]
    item("x_plugins_cleaned", not leftovers, str(leftovers))
    item("x_user_plugin_kept", "我的插件" in seen,
         [t for t in seen if "my-plugin" in t or t == "我的插件"][:6])
    print("main_after", sh("dumpsys activity activities | "
                           "grep -m1 topResumedActivity"),
          flush=True)


STAGES = {"m": stage_m, "d": stage_d, "h": stage_h,
          "c": stage_c, "x": stage_x}


def scenario():
    print("main_before", sh("dumpsys activity activities | "
                            "grep -m1 topResumedActivity"),
          flush=True)
    print("NOTE same-slot crash collateral NOT constructed this "
          "round (pluginkit-crash.rmx not installed); registered "
          "as not judged", flush=True)
    stages = list(STAGES) if STAGE == "all" else STAGE.split(",")
    for s in stages:
        STAGES[s]()
    failed = [k for k, v in ITEMS.items() if not v]
    print(f"PLUGINKIT4_DONE stage={STAGE} items={len(ITEMS)} "
          f"failed={failed}", flush=True)


vd.SCENARIOS["pluginkit4"] = scenario
vd.FRAME_MARKS["pluginkit4"] = []
if __name__ == "__main__":
    sys.argv = [sys.argv[0], "pluginkit4"]
    vd.sh("adb", "push", os.path.expanduser(
        "~/phone-verify-inbox/scrcpy-server.jar"),
        "/data/local/tmp/scrcpy-server.jar")
    vd.main()
