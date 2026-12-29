#!/usr/bin/env python3
# Acceptance 2026-12-24: PluginKit migration phase 1.
# Virtual display only; judge lock held by caller.
# Wrapper installs debug APK and copies pluginkit-hello.rmx to
# /sdcard/AsterIDE/import/ before running this script.
import importlib.util
import os
import time

HERE = os.path.dirname(os.path.abspath(__file__))


def load(name, fn):
    spec = importlib.util.spec_from_file_location(
        name, os.path.join(HERE, fn))
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


drag = load("vd_drag1223", "vd-designer-drag1223.py")
d, h, b, vd = drag.d, drag.h, drag.b, drag.vd
item, texts, sh = d.item, d.texts, d.sh

PLUGIN_ID = "example.pluginkit-hello"


def scroll_find(label, exact=False, swipes=10):
    pool = b.dump_valid("find_" + label)
    for _ in range(swipes):
        if b.pos(label, pool, exact=exact):
            return pool
        vd.swipe(205, 700, 205, 300, 1.1)
        pool = b.dump_valid("find_scroll_" + label)
    return pool


def poll(label, needle, tries=10):
    pool = []
    for _ in range(tries):
        pool = b.dump_valid(label)
        if b.has(needle, pool):
            return pool
        time.sleep(1.0)
    return pool


def scenario():
    orig_theme = None
    try:
        sh("am force-stop com.inanib.aster")
        b.launch_home()
        pool = b.bottom_nav("设置")
        for t in texts(pool):
            if t in ("默认暗色主题", "默认亮色主题", "跟随系统"):
                orig_theme = t
        b.set_theme("默认亮色主题")
        sh("logcat -c")

        pool = b.bottom_nav("插件")
        item("plugin_page_open", b.has("插件", pool), texts(pool)[:20])
        pool = scroll_find("原生插件（PluginKit）")
        item("kit_section", b.has("原生插件（PluginKit）", pool),
             texts(pool)[:25])
        item("builtin_no_regression", b.has("内置", pool)
             or b.has("内置插件不可卸载", pool), texts(pool)[:25])

        # Import entry opens the import card at page top.
        pool = scroll_find("导入插件", exact=True)
        b.tap_text("导入插件", pool, 2.5, exact=True)
        for _ in range(6):
            vd.swipe(205, 300, 205, 700, 0.8)
        pool = scroll_find("pluginkit-hello.rmx")
        cand = b.pos("导入 pluginkit-hello.rmx", pool, exact=True) \
            or b.pos("pluginkit-hello.rmx", pool)
        item("hpk_candidate", cand is not None, texts(pool)[:30])
        if cand:
            vd.tap(cand[0], cand[1], 2.5)
            pool = poll("kit_approve", "批准安装 PluginKit 插件？")
            item("kit_approval_card",
                 b.has("批准安装 PluginKit 插件？", pool),
                 texts(pool)[:30])
            pool = scroll_find("批准并安装", exact=True)
            b.tap_text("批准并安装", pool, 3.0, exact=True)
            pool = poll("kit_installed", PLUGIN_ID)
            item("kit_installed", b.has(PLUGIN_ID, pool),
                 texts(pool)[:30])
        else:
            for n in ("kit_approval_card", "kit_installed"):
                item(n, False, "no candidate")

        pool = scroll_find(PLUGIN_ID)
        if b.has(PLUGIN_ID, pool):
            # Enable if needed.
            en = b.pos(PLUGIN_ID + "启用", pool, exact=True)
            if en:
                vd.tap(en[0], en[1], 2.5)
            pool = poll("kit_enabled", "已启用")
            item("kit_enabled", b.has("已启用", pool),
                 texts(pool)[:30])
            pool = scroll_find("测试调用", exact=True)
            b.tap_text("测试调用", pool, 3.0, exact=True)
            pool = poll("kit_call", "pong")
            item("kit_test_call_pong", b.has("pong", pool),
                 texts(pool)[:30])
            # Disable.
            pool = scroll_find(PLUGIN_ID + "禁用", exact=True)
            dis = b.pos(PLUGIN_ID + "禁用", pool, exact=True)
            if dis:
                vd.tap(dis[0], dis[1], 2.5)
            pool = poll("kit_disabled", "未启用")
            item("kit_disabled", b.has("未启用", pool),
                 texts(pool)[:30])
            # Uninstall: 卸载 button below plugin id in same card.
            pool = scroll_find(PLUGIN_ID)
            # Toast "已禁用 <id>" also contains the id; anchor on the
            # card title "<id> · <version>" instead.
            idp = None
            for t, bb, _ in pool:
                if t.startswith(PLUGIN_ID + " ·"):
                    idp = ((bb[0] + bb[2]) / 2, (bb[1] + bb[3]) / 2)
                    break
            if idp is None:
                idp = b.pos(PLUGIN_ID, pool)
            target = None
            if idp:
                cands = [(bb, (bb[0] + bb[2]) / 2, (bb[1] + bb[3]) / 2)
                         for t, bb, _ in pool if t == "卸载"
                         and idp[1] - 20 < (bb[1] + bb[3]) / 2
                         < idp[1] + 280]
                if cands:
                    target = (cands[0][1], cands[0][2])
            print("kit uninstall target", target, flush=True)
            if target:
                vd.tap(target[0], target[1], 3.0)
            pool = poll("kit_uninstalled", "已卸载")
            gone = not b.has(PLUGIN_ID, scroll_find("原生插件（PluginKit）"))
            item("kit_uninstalled",
                 b.has("已卸载", pool) or gone, texts(pool)[:30])
        else:
            for n in ("kit_enabled", "kit_test_call_pong",
                      "kit_disabled", "kit_uninstalled"):
                item(n, False, "not installed")

        pool = b.bottom_nav("插件")
        item("script_builtin_still_listed",
             b.has("内置", scroll_find("原生插件（PluginKit）")),
             texts(pool)[:25])
    finally:
        try:
            if orig_theme:
                b.set_theme(orig_theme)
            sh("rm -f /sdcard/AsterIDE/import/pluginkit-hello.rmx; true")
            print("projects_after", sh("ls /sdcard/AsterIDE/Projects"),
                  flush=True)
        except Exception as e:
            print("cleanup", e, flush=True)
    failed = [k for k, v in d.ITEMS.items() if not v]
    print(f"PLUGINKIT1224_DONE items={len(d.ITEMS)} failed={failed}",
          flush=True)
    return 1 if failed else 0


if __name__ == "__main__":
    import sys
    vd.SCENARIOS["pluginkit1224"] = scenario
    vd.FRAME_MARKS["pluginkit1224"] = []
    sys.argv = [sys.argv[0], "pluginkit1224"]
    vd.sh("adb", "push", os.path.expanduser(
        "~/phone-verify-inbox/scrcpy-server.jar"),
        "/data/local/tmp/scrcpy-server.jar")
    vd.main()
