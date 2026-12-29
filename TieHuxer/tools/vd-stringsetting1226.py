#!/usr/bin/env python3
# Acceptance 2026-12-26: plugin string setting editable in UI.
# Virtual display only; judge lock held by caller, who installs
# the judged debug APK first. Bundle ($STRING_BUNDLE, default
# /sdcard/stringjudge/stringsetting-bundle):
#   hello-menu-string1226.rmx  script-tier example.hello-menu
#     (registry path, greeting string setting; packaged from
#     examples/plugins/hello-menu)
#   pluginkit-declared.rmx     PluginKit declared example
#     (kit-sourced path, greeting string setting; same package
#     as pluginkit4-bundle/pluginkit-declared.hpk, content
#     routing decides the form)
# Legs per plugin: install -> enable -> settings page shows
# greeting field + 保存greeting -> type new value -> save ->
# 设置已保存 -> storage readback (registry.json override for
# hello-menu; reopened settings field for kit, whose profile is
# app-private) -> leave + reopen settings, value still there.
# Registry leg also: clear to empty, save, registry override ""
# (empty is valid: no min declared). Overlong (>4096) rejection
# is host-tested (plugin_tests/plugin_kit_bridge_tests), not
# typed on device. export_dir (UI-designer native .rmx) is the
# same kit-sourced path and was device-judged 2026-12-25
# (drawn-component/EXPORT-REPORT.md item 4); not re-judged here.
# Cleanup: uninstall both plugins (delete data), theme restore.
import importlib.util
import json
import os
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))


def load(name, fn):
    spec = importlib.util.spec_from_file_location(
        name, os.path.join(HERE, fn))
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


pk4 = load("vd_pluginkit4", "vd-pluginkit4.py")
b = pk4.b
vd = pk4.vd
pk4.BUNDLE = os.environ.get(
    "STRING_BUNDLE", "/sdcard/stringjudge/stringsetting-bundle")

HELLO_ID = "example.hello-menu"
HELLO_NAME = "你好菜单（示例插件）"
DECLARED_ID = "example.pluginkit-declared"
DECLARED_NAME = "四期声明示例"
REG_VALUE = "StrReg1226"
KIT_VALUE = "StrKit1226"
ITEMS = {}


def item(n, ok, ev=""):
    ITEMS[n] = bool(ok)
    print(f"ITEM {n} {'PASS' if ok else 'FAIL'} {str(ev)[:500]}",
          flush=True)


def texts(pool):
    return [t for t, _, _ in pool]


def joined(pool):
    return " ".join(texts(pool))


def open_settings(display_name, tag):
    """设置 -> plugin row -> declared settings page; pool scrolled
    to the greeting save button when present."""
    pool = pk4.nav("设置")
    pool = pk4.scroll_find(display_name, exact=True)
    p = b.pos(display_name, pool, exact=True)
    print("settings row", display_name, p, flush=True)
    if p:
        vd.tap(p[0], p[1], 2.0)
    pool = pk4.scroll_find("保存greeting", exact=True, swipes=6)
    print(tag, "settings texts", texts(pool)[:25], flush=True)
    return pool


def edit_greeting(pool, value, tag):
    """Tap the field left of 保存greeting, select-all, type value
    (ASCII; '' clears), tap save, poll the saved message."""
    save_p = b.pos("保存greeting", pool, exact=True)
    if not save_p:
        item(tag + "_field_present", False, texts(pool)[:25])
        return False
    item(tag + "_field_present", "问候语" in texts(pool),
         texts(pool)[:25])
    vd.tap(save_p[0] - 140, save_p[1], 1.2)
    pk4.sh(f"input -d {vd.display_id} keycombination 113 29")
    time.sleep(0.4)
    if value:
        pk4.sh(f"input -d {vd.display_id} text '{value}'")
    else:
        pk4.sh(f"input -d {vd.display_id} keyevent 67")
    time.sleep(0.8)
    pool = b.dump_valid(tag + "_typed")
    print(tag, "typed pool", texts(pool)[:25], flush=True)
    if value and not b.has(value, pool):
        item(tag + "_typed", False, texts(pool)[:25])
        return False
    item(tag + "_typed", True, value or "(cleared)")
    pool = pk4.scroll_find("保存greeting", exact=True, swipes=4)
    b.tap_text("保存greeting", pool, 2.0, exact=True)
    pool = pk4.poll(tag + "_saved", "设置已保存", tries=8)
    ok = b.has("设置已保存", pool)
    item(tag + "_saved_msg", ok, joined(pool)[:250])
    return ok


def registry_greeting():
    entry = pk4.registry_entry(HELLO_ID)
    if not entry:
        return None
    return entry.get("settings_overrides", {}).get("greeting")


def import_script_rmx(fname, tag):
    local = os.path.join(pk4.BUNDLE, fname)
    if not os.path.isfile(local):
        item(tag + "_bundle_present", False, local)
        return []
    pk4.sh(f"mkdir -p {pk4.IMPORT_DIR}")
    pk4.sh(f"rm -f {pk4.IMPORT_DIR}/*.rmx; true")
    vd.sh("adb", "push", local, f"{pk4.IMPORT_DIR}/{fname}")
    pool = pk4.nav("插件")
    pool = pk4.scroll_find("导入插件", exact=True)
    b.tap_text("导入插件", pool, 2.5, exact=True)
    pool = b.dump_valid(tag + "_card")
    if b.pos("刷新", pool, exact=True):
        b.tap_text("刷新", pool, 2.0, exact=True)
    for _ in range(6):
        vd.swipe(205, 300, 205, 700, 0.8)
    pool = pk4.scroll_find(fname)
    cand = b.pos("导入 " + fname, pool, exact=True) \
        or b.pos(fname, pool)
    item(tag + "_candidate", cand is not None, texts(pool)[:30])
    if not cand:
        return pool
    vd.tap(cand[0], cand[1], 2.5)
    pool = []
    for _ in range(15):
        pool = b.dump_valid(tag + "_inspect")
        if "批准安装插件" in joined(pool):
            break
        time.sleep(1.0)
    return pool


def preclean(display_name, tag):
    pool = pk4.nav("插件")
    pool = pk4.scroll_find(display_name, exact=True, swipes=8)
    if b.pos(display_name, pool, exact=True):
        print("preclean uninstall", display_name, flush=True)
        pk4.uninstall_installed(display_name, True, tag)


def scenario():
    print("main_before", pk4.sh(
        "dumpsys activity activities | grep -m1 topResumedActivity"),
        flush=True)
    pk4.sh("am force-stop com.inanib.aster")
    time.sleep(1.0)
    pool = b.launch_home()
    item("s0_launch", b.has("搜索", pool), texts(pool)[:15])
    pool = pk4.nav("设置")
    orig = [t for t in texts(pool) if t in
            ("默认暗色主题", "默认亮色主题", "跟随系统")]
    b.set_theme("默认亮色主题")
    preclean(HELLO_NAME, "s0_preclean_hello")
    preclean(DECLARED_NAME, "s0_preclean_declared")

    # --- registry leg: script hello-menu greeting ---
    pool = import_script_rmx("hello-menu-string1226.rmx", "s1")
    j = joined(pool)
    item("s1_approval", "批准安装插件" in j and HELLO_NAME in j,
         j[:300])
    pk4.approve_install("s1")
    ok, _ = pk4.set_enabled(HELLO_ID, True, "s1_enable",
                            display_name=HELLO_NAME)
    item("s1_enabled", ok, "")
    pool = open_settings(HELLO_NAME, "s1")
    if edit_greeting(pool, REG_VALUE, "s1"):
        item("s1_registry_readback",
             registry_greeting() == REG_VALUE,
             f"registry greeting={registry_greeting()!r}")
        b.snap("stringsetting_registry_saved")
        # Leave and reopen: value still in the field.
        pk4.nav("插件")
        pool = open_settings(HELLO_NAME, "s1_reopen")
        item("s1_reopen_value_present", b.has(REG_VALUE, pool),
             texts(pool)[:25])
        # Empty string is valid (no min declared).
        if edit_greeting(pool, "", "s1_empty"):
            item("s1_empty_registry_readback",
                 registry_greeting() == "",
                 f"registry greeting={registry_greeting()!r}")
    pk4.uninstall_installed(HELLO_NAME, True, "s1_uninstall")
    item("s1_registry_entry_gone",
         pk4.registry_entry(HELLO_ID) is None, "")
    pk4.sh(f"rm -f {pk4.IMPORT_DIR}/hello-menu-string1226.rmx; true")

    # --- kit leg: declared PluginKit greeting ---
    pool = pk4.import_hpk("pluginkit-declared.rmx", "s2")
    j = joined(pool)
    item("s2_approval",
         "批准安装 PluginKit 插件？" in j and DECLARED_ID in j,
         j[:300])
    pk4.approve_install("s2")
    ok, _ = pk4.set_enabled(DECLARED_ID, True, "s2_enable",
                            display_name=DECLARED_NAME)
    item("s2_enabled", ok, "")
    pool = open_settings(DECLARED_NAME, "s2")
    if edit_greeting(pool, KIT_VALUE, "s2"):
        b.snap("stringsetting_kit_saved")
        # Kit profile is app-private: storage readback is the
        # reopened settings field (GetKitSettings effective).
        pk4.nav("插件")
        pool = open_settings(DECLARED_NAME, "s2_reopen")
        item("s2_reopen_value_present", b.has(KIT_VALUE, pool),
             texts(pool)[:25])
    pk4.uninstall_installed(DECLARED_NAME, True, "s2_uninstall")
    pk4.sh(f"rm -f {pk4.IMPORT_DIR}/pluginkit-declared.rmx; true")

    if orig:
        b.set_theme(orig[0])
    print("projects_after", pk4.sh("ls /sdcard/AsterIDE/Projects"),
          flush=True)
    print("main_after", pk4.sh(
        "dumpsys activity activities | grep -m1 topResumedActivity"),
        flush=True)
    merged = dict(pk4.ITEMS)
    merged.update(ITEMS)
    failed = [k for k, v in merged.items() if not v]
    print(f"STRINGSETTING1226_DONE items={len(merged)} "
          f"failed={failed}", flush=True)


vd.SCENARIOS["stringsetting1226"] = scenario
vd.FRAME_MARKS["stringsetting1226"] = []
if __name__ == "__main__":
    sys.argv = [sys.argv[0], "stringsetting1226"]
    vd.sh("adb", "push", os.path.expanduser(
        "~/phone-verify-inbox/scrcpy-server.jar"),
        "/data/local/tmp/scrcpy-server.jar")
    vd.main()
