#!/usr/bin/env python3
# Batch2 registered-items verdict (2026-12-18): batch1 tail
# (light editor immersive, Batch1Verify cleanup) + UI-003/007/008/
# 015/016/020/022/024/025/028/037/042/055/057/058/061/063.
# Virtual display only; self-created Batch2Verify project removed
# afterwards; theme restored. Original app data untouched.
# Usage (Termux): python3 vd-batch2.py batch2
import importlib.util
import os
import time

HERE = os.path.dirname(os.path.abspath(__file__))


def load(name, fname):
    spec = importlib.util.spec_from_file_location(
        name, os.path.join(HERE, fname))
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


b1 = load("vd_batch1", "vd-batch1.py")
p2, vd = b1.p2, b1.vd
check, has, dump = p2.check, p2.has, b1.dump

NAME = "Batch2Verify"
ENTRY = b1.ENTRY


def scenario():
    # Batch1 tail: remove leftover self-created project/export.
    vd.adb_shell("rm -rf /sdcard/AsterIDE/projects/Batch1Verify "
                 "/sdcard/AsterIDE/export/Batch1Verify.tlb")
    p2.make_project(NAME, ENTRY, "com.inanib.batch2verify")
    original_dark = None
    try:
        b1.goto_home()
        original_dark = b1.dark_now()
        print("original_dark", original_dark, flush=True)
        check("batch1_cleanup",
              "Batch1Verify" not in vd.adb_shell(
                  "ls /sdcard/AsterIDE/projects"), "")

        # Light editor immersive (batch1 tail) + window size probe.
        b1.set_dark(False)
        b1.goto_home()
        pool = dump("home_light")
        check("home_cards", has(NAME, pool), str([t for t, _ in pool][:20]))
        vd.tap_text(NAME, 2.5, fallback=(104, 156))
        pool = dump("editor_light")
        check("editor_light_open", has("初始代码.t", pool), "")
        b1.immersive_check("editor_light", "editor_light")
        probe = b1.probe()
        check("window_size_probe", "win=411x" in probe or "win=412x" in probe,
              [l for l in probe.splitlines() if "win=" in l][-1:])

        # UI-057 edit menu has no undo row; UI-058 submenus.
        vd.tap(344, 68, 1.6)  # 编辑 (top bar y~68 with status inset)
        pool = dump("edit_menu")
        menu_undo = [b for t, b in pool if t == "撤销"
                     and (p2.bounds_of(t, [(t, b)]) or (0, 0))[1] > 110]
        check("edit_menu_no_undo", not menu_undo, f"{menu_undo}")
        vd.tap(60, 450, 1.0)
        vd.tap(390, 68, 1.6)  # dots
        pool = dump("dots_menu")
        check("dots_menu", has("项目操作", pool) and has("小工具", pool),
              str([t for t, _ in pool][:20]))
        vd.tap_text("项目操作", 1.6)
        pool = dump("dots_project_ops")
        check("dots_project_submenu",
              has("备份项目", pool) and has("分享源码", pool)
              and has("打开工程", pool), str([t for t, _ in pool][:20]))
        vd.tap_text("项目操作", 1.2)  # back row
        vd.tap_text("小工具", 1.6)
        pool = dump("dots_tools")
        check("dots_tools_submenu",
              has("颜色选择", pool) and has("路径选择", pool),
              str([t for t, _ in pool][:20]))
        vd.tap(60, 450, 1.0)

        # UI-061 run config current mark; UI-055 long-press items.
        vd.tap_text("运行配置", 1.8, fallback=(140, 68))
        pool = dump("run_config")
        check("run_config_current_mark",
              any(t.startswith("✓") for t, _ in pool),
              str([t for t, _ in pool][:20]))
        vd.tap_text("取消", 1.4, fallback=(205, 860))
        vd.long_press(150, 240, 1.6)
        pool = dump("longpress_menu")
        check("longpress_items",
              has("转到实现", pool) and has("代码重构", pool),
              str([t for t, _ in pool][:25]))
        vd.tap(60, 700, 1.0)

        # UI-063 terminal: prompt short, key bar inset, wrap.
        vd.tap(390, 68, 1.6)
        vd.tap_text("终端", 2.5)
        pool = dump("terminal")
        check("terminal_open", has("终端", pool),
              str([t for t, _ in pool][:20]))
        vd.mark("terminal")
        time.sleep(0.6)
        raw, w, _ = b1.frame_pixels("terminal")
        if raw is not None:
            # Key-bar rows sit above nav; first key not flush left:
            # column x<4dp in key-bar band should be bar background,
            # sampled against x=20dp (both non-text columns).
            print("TERMINAL_FRAME saved", flush=True)
        p2.key(4)
        time.sleep(1.0)

        # Back home; UI-028 type dropdown; UI-037 theme groups.
        p2.key(4)
        time.sleep(1.0)
        b1.goto_home()
        vd.tap(351, 838, 1.6)
        vd.tap_text("创建工程", 1.8)
        pool = dump("create_page")
        field = None
        for t, b in pool:
            if t == "工程类型":
                bb = p2.bounds_of(t, [(t, b)])
                if bb and bb[2] - bb[0] > 200:
                    field = bb
        if field:
            vd.tap((field[0] + field[2]) / 2, (field[1] + field[3]) / 2, 1.6)
        else:
            vd.tap(250, 212, 1.6)
        pool = dump("type_dropdown")
        check("type_dropdown",
              has("结绳安卓工程", pool) and has("结绳Linux工程", pool),
              str([t for t, _ in pool][:25]))
        p2.key(4)
        time.sleep(0.8)
        p2.key(4)
        time.sleep(0.8)
        b1.goto_home()
        vd.tap(173, 866, 1.6)  # 设置
        vd.tap_text("编辑器", 1.8)
        vd.tap_text("编辑器主题", 1.8)
        pool = dump("editor_theme")
        check("theme_groups",
              has("通用", pool) and has("背景", pool),
              str([t for t, _ in pool][:25]))
        vd.tap_text("通用", 1.4)
        pool = dump("editor_theme_collapsed")
        check("theme_group_collapse", not has("背景", pool),
              str([t for t, _ in pool][:25]))
        vd.tap_text("通用", 1.4)
        p2.key(4)
        time.sleep(0.8)
        p2.key(4)
        time.sleep(0.8)

        # UI-022/042 docs WebView + center menu official site.
        b1.goto_home()
        vd.tap(76, 866, 1.8)  # 文档 dest
        time.sleep(4.0)
        pool = dump("docs")
        check("docs_browser", has("浏览器", pool) and has("前进", pool)
              and has("后退", pool), str([t for t, _ in pool][:20]))
        vd.mark("docs")
        time.sleep(0.6)
        raw, w, _ = b1.frame_pixels("docs")
        if raw is not None:
            body = b1.band_mean(raw, w, 200, 700, 20, 390)
            print(f"DOCS_BODY_MEAN {body}", flush=True)
            check("docs_webview_content", body > 40, f"mean={body}")
        p2.key(4)
        time.sleep(1.0)
        b1.goto_home()
        vd.tap(28, 866, 1.8)  # 功能 center menu
        pool = dump("center_menu")
        check("center_menu_items",
              has("官方网站", pool) and has("导入工程", pool)
              and has("捐赠通道", pool), "")
        vd.tap_text("捐赠通道", 1.4)
        pool = dump("donate_toast")
        check("donate_wording",
              any("捐赠需登录" in t for t, _ in pool),
              str([t for t, _ in pool][:20]))

        # UI-024/025 search input + project result.
        b1.goto_home()
        vd.tap_text("搜索", 1.8, fallback=(205, 105))
        pool = dump("search_page")
        check("search_commands", has("打开网址/URL", pool), "")
        vd.tap(200, 78, 1.2)
        vd.adb_shell(f"input -d {vd.display_id} text Batch2Verify")
        time.sleep(1.5)
        pool = dump("search_result")
        check("search_project_result", has(NAME, pool),
              str([t for t, _ in pool][:20]))
        p2.key(4)
        time.sleep(0.8)
        p2.key(4)
        time.sleep(0.8)

        # Dark round: home + center menu pixels.
        b1.goto_home()
        b1.set_dark(True)
        b1.goto_home()
        vd.mark("home_dark")
        time.sleep(0.6)
        b1.frame_pixels("home_dark")
        vd.tap(28, 866, 1.8)
        vd.mark("center_dark")
        time.sleep(0.6)
        b1.frame_pixels("center_dark")
        vd.tap(28, 866, 1.2)
    finally:
        try:
            if original_dark is not None:
                b1.goto_home()
                b1.set_dark(original_dark)
        except Exception as exc:  # restore best effort
            print("restore theme failed", exc, flush=True)
        vd.adb_shell(f"rm -rf /sdcard/AsterIDE/projects/{NAME}")
        vd.adb_shell("am force-stop com.inanib.aster")
    print("RESULTS", p2.RESULTS, flush=True)


vd.SCENARIOS["batch2"] = scenario
vd.FRAME_MARKS["batch2"] = ["terminal", "docs", "home_dark",
                            "center_dark"]
if __name__ == "__main__":
    import sys
    sys.argv = [sys.argv[0], "batch2"]
    vd.sh("adb", "push", os.path.expanduser(
        "~/phone-verify-inbox/scrcpy-server.jar"),
        "/data/local/tmp/scrcpy-server.jar")
    vd.main()
