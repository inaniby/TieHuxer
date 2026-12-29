#!/usr/bin/env python3
# Acceptance 2026-12-24: HUI template in 结绳安卓工程 templates.
# Virtual display only; judge lock held by caller. Flow: create
# form -> 选择模板 -> HUI模板 card -> create PayloadJudge1224 ->
# HuxerUI基本库 auto-materialized (no manual 引用) -> designer
# palette 48 -> build --hui -> install -> launch built app,
# screenshot light + dark (uimode night, restored). Cleanup:
# project + built app removed, theme/uimode restored.
import importlib.util
import os
import re
import time

HERE = os.path.dirname(os.path.abspath(__file__))


def load(name, fn):
    spec = importlib.util.spec_from_file_location(
        name, os.path.join(HERE, fn))
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


dual = load("vd_dualschema1224", "vd-dualschema1224.py")
d, h, b, vd = dual.d, dual.h, dual.b, dual.vd
item, texts, sh = d.item, d.texts, d.sh
tap_exact = dual.tap_exact

NAME = "PayloadJudge1224"
BASE = f"/sdcard/AsterIDE/Projects/{NAME}"
ENTRY = f"{BASE}/源代码/初始代码.t"
d.NAME, d.BASE, d.ENTRY = NAME, BASE, ENTRY
h.ANAME = NAME


def read_phone(path):
    return dual.read_phone(path)


def built_pool(pkg, label, tries=8):
    """Dump accepting the built app's own package.  d.raw_dump
    discards foreign pools (run1: built app texts 你好，HUI/点我
    were discarded 12x, and the dark item then false-passed on
    the editor source containing the same strings)."""
    import xml.etree.ElementTree as ET
    for _ in range(tries):
        vd.adb_shell(f"uiautomator dump --display {vd.display_id} "
                     "/sdcard/ui-vd.xml")
        try:
            root = ET.parse("/sdcard/ui-vd.xml").getroot()
        except Exception:
            time.sleep(0.8)
            continue
        pool = []
        for node in root.iter("node"):
            t = node.get("text") or node.get("content-desc") or ""
            bb = b._bounds(node.get("bounds"))
            if t and bb:
                pool.append((t, tuple(v / vd.SCALE for v in bb),
                             node.get("package") or ""))
        if any(p == pkg for _, _, p in pool):
            print(f"UI {label} built pool {texts(pool)[:20]}",
                  flush=True)
            return pool
        time.sleep(0.8)
    print(f"UI {label} built pool EMPTY", flush=True)
    return []


def launch_built(pkg):
    """调试打包运行 auto-launches the built app; only relaunch
    (dark round) needs an explicit component -- MAIN/LAUNCHER
    intent does not resolve for this carrier (run1)."""
    out = sh("cmd package resolve-activity --brief "
             "-a android.intent.action.MAIN "
             f"-c android.intent.category.LAUNCHER {pkg}")
    comp = ""
    for ln in out.splitlines():
        if "/" in ln and pkg in ln:
            comp = ln.strip()
    print("resolve built", comp, flush=True)
    if comp:
        out = sh(f"am start -W --display {vd.display_id} "
                 f"-n {comp}")
    else:
        out = sh(f"monkey -p {pkg} -c "
                 "android.intent.category.LAUNCHER 1")
    print("launch built", out.splitlines()[-4:], flush=True)


def scenario():
    b.try_screencap()
    if not b._screencap_ok:
        b.start_feeder()
        time.sleep(2.0)
    orig_theme = None
    pkg = None
    try:
        sh("am force-stop com.inanib.aster")
        sh(f"rm -rf {BASE}; true")
        b.launch_home()
        pool = b.bottom_nav("设置")
        for t in texts(pool):
            if t in ("默认暗色主题", "默认亮色主题", "跟随系统"):
                orig_theme = t
        print("orig theme", orig_theme, flush=True)
        b.set_theme("默认亮色主题")
        sh("logcat -c")

        # ---- create form -> template picker -> HUI模板
        pool = h.open_create()
        if not b.has("结绳安卓工程", pool):
            pool = h.select_type(pool, "结绳安卓工程")
        print("create form", texts(pool)[:30], flush=True)
        if not tap_exact("选择模板", pool, 2.0):
            tap_exact("工程模板", pool, 2.0)
        pool = d.raw_dump("templates")
        print("templates page", texts(pool)[:30], flush=True)
        frame = b.snap("huitpl_templates_light")
        for _ in range(6):
            if b.has("HUI模板", pool):
                break
            vd.swipe(205, 700, 205, 350, 1.0)
            pool = d.raw_dump("templates_scroll")
        item("hui_template_card", b.has("HUI模板", pool),
             texts(pool)[:20])
        tap_exact("HUI模板", pool, 2.0)
        pool = d.raw_dump("create_after_template")
        print("after template", texts(pool)[:30], flush=True)
        item("hui_template_selected", b.has("HUI模板", pool),
             texts(pool)[:20])
        h.edit_labeled(pool, "工程名称", NAME)
        pool = h.submit_create()
        pool = b.open_project(NAME)
        item("editor_open", b.has("运行配置", pool)
             or b.has("初始代码.t", pool), texts(pool)[:15])

        # ---- auto reference: materialized without manual 引用
        files = 0
        for _ in range(30):
            out = sh(f"find {BASE}/绳包/HuxerUI基本库 -type f "
                     f"2>/dev/null | wc -l")
            if out.strip().isdigit():
                files = int(out.strip())
            if files >= 26:
                break
            time.sleep(2.0)
        item("hui_auto_materialized", files >= 26, f"files={files}")
        bridge = sh(f"ls {BASE}/绳包/HuxerUI基本库/源代码/桥传输.t 2>&1")
        item("hui_bridge_file", "桥传输.t" in bridge and "No such" not in bridge, bridge[:200])
        src = read_phone(ENTRY)
        print("entry:\n", src, flush=True)
        item("hui_entry_declarative",
             "类 启动窗口 : HUI窗口" in src
             and "根布局 = 真" in src
             and "按钮组件" in src
             and "事件 点击按钮:被单击()" in src,
             src.replace("\n", " | ")[:300])
        meta = sh(f"cat {BASE}/project.meta 2>&1")
        item("hui_template_recorded",
             "template=tieapp_hui_default" in meta, meta[:200])

        # ---- designer: palette 48, canvas components
        pool = dual.open_designer()
        item("hui_designer_open", d.designer_top(pool)
             and "registries=1" in b.probe_log(), texts(pool)[:14])
        item("hui_canvas_components", b.has("7 个组件", pool),
             texts(pool)[-8:])
        frame = b.snap("huitpl_designer_light")
        pool = d.open_left()
        palette, pool = dual.collect_palette()
        print("palette", len(palette), flush=True)
        item("hui_palette_48", len(palette) >= 48
             and "添加按钮组件" in palette
             and "添加文本框" not in palette,
             f"count={len(palette)}")
        pool = d.close_drawer()
        b.key(4, 1.2)
        pool = d.raw_dump("designer_back")
        if b.has("退出设计器", pool) or b.has("放弃", pool):
            tap_exact("退出设计器", pool, 1.4)

        # ---- dark designer frame
        b.set_theme("默认暗色主题")
        pool = b.open_project(NAME)
        pool = dual.open_designer()
        frame = b.snap("huitpl_designer_dark")
        item("hui_designer_dark", d.designer_top(pool),
             texts(pool)[:10])
        b.key(4, 1.2)
        pool = d.raw_dump("dark_back")
        if b.has("退出设计器", pool):
            tap_exact("退出设计器", pool, 1.4)
        b.set_theme("默认亮色主题")

        # ---- build --hui + install + launch built app
        pool = b.open_project(NAME)
        before_done = len(h.probe_lines("build_done"))
        h.run_config("调试打包运行", None)
        line = h.wait_probe_new("build_done", before_done, 420)
        meta = sh(f"cat {BASE}/project.json 2>&1")
        m = re.search(r'"app_pkg"\s*:\s*"([^"]+)"', meta)
        if m:
            pkg = m.group(1)
        tail = b.probe_log()
        if line and "ok=1" in line and pkg:
            b.handle_install(pkg, 240)
        tail += b.probe_log()
        item("hui_build_ok", bool(line) and "ok=1" in line,
             f"probe={line} pkg={pkg}")
        item("hui_build_flag", "hui_build_flag=1" in tail
             or "构建 --hui" in tail,
             [ln for ln in tail.splitlines() if "HUI" in ln][-2:])
        if pkg:
            # 调试打包运行 auto-launches; dump its own package.
            time.sleep(2.0)
            pool = built_pool(pkg, "built_app_light")
            if not pool:
                launch_built(pkg)
                time.sleep(3.0)
                pool = built_pool(pkg, "built_app_light2")
            print("built texts", texts(pool)[:30], flush=True)
            frame = b.snap("huitpl_built_light")
            item("built_app_visible",
                 any("你好，HUI" in t for t in texts(pool))
                 and any(t == "点我" for t in texts(pool)),
                 texts(pool)[:20])
            # click 点我 -> counter increments
            p = b.pos("点我", pool, exact=True)
            if p:
                vd.tap(p[0], p[1], 1.5)
                pool = built_pool(pkg, "built_clicked")
                item("built_button_click",
                     any("点击次数：1" in t for t in texts(pool)),
                     texts(pool)[:20])
            else:
                item("built_button_click", False, "点我 not found")
            # dark: system night mode, relaunch, restore after
            sh("cmd uimode night yes")
            time.sleep(1.5)
            sh(f"am force-stop {pkg}")
            launch_built(pkg)
            time.sleep(3.0)
            pool = built_pool(pkg, "built_app_dark")
            frame = b.snap("huitpl_built_dark")
            item("built_app_dark_visible",
                 any("你好，HUI" in t for t in texts(pool))
                 and any(t == "点我" for t in texts(pool)),
                 texts(pool)[:20])
            sh("cmd uimode night no")
            sh(f"am force-stop {pkg}")
    finally:
        try:
            sh("cmd uimode night no")
            if pkg:
                sh(f"pm uninstall {pkg}; true")
            if orig_theme:
                b.set_theme(orig_theme)
            sh(f"rm -rf {BASE}; true")
            print("projects_after",
                  sh("ls /sdcard/AsterIDE/Projects"), flush=True)
        except Exception as e:
            print("cleanup", e, flush=True)
    failed = [k for k, v in d.ITEMS.items() if not v]
    print(f"PAYLOAD1224_DONE items={len(d.ITEMS)} failed={failed}",
          flush=True)
    return 1 if failed else 0


if __name__ == "__main__":
    import sys
    vd.SCENARIOS["payload1224"] = scenario
    vd.FRAME_MARKS["payload1224"] = []
    sys.argv = [sys.argv[0], "payload1224"]
    vd.sh("adb", "push", os.path.expanduser(
        "~/phone-verify-inbox/scrcpy-server.jar"),
        "/data/local/tmp/scrcpy-server.jar")
    vd.main()
