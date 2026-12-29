#!/usr/bin/env python3
"""anchor1228 fine-anchor judge sequencer (runs on phone).

Imports vd-anchor1228.py steps; prints ITEM <name> PASS/FAIL and
a final SUMMARY. Cleanup of plugins/projects is done by the host
driver after this exits (filesystem + restore), except plugin
uninstall which needs the UI and happens here at the end.
"""
import importlib.util
import os
import shutil
import sys
import time

spec = importlib.util.spec_from_file_location(
    "vd", os.path.expanduser("~/anchor1228/vd-anchor1228.py"))
vd = importlib.util.module_from_spec(spec)
spec.loader.exec_module(vd)

PROJ = "/storage/emulated/0/AsterIDE/Projects"
RESULTS = []


def item(name, ok, detail=""):
    RESULTS.append((name, bool(ok)))
    print(f"ITEM {name} {'PASS' if ok else 'FAIL'} {detail}", flush=True)
    return bool(ok)


def labels_tail(n=30):
    try:
        return vd.labels(vd.dump())[-n:]
    except Exception as e:
        return [f"dump-error {e}"]


def wait_gone(text, timeout=600):
    end = time.time() + timeout
    while time.time() < end:
        if not vd.find(vd.dump(), text):
            return True
        time.sleep(3)
    return False


def wait_file(path, needle="", timeout=30):
    end = time.time() + timeout
    while time.time() < end:
        try:
            with open(path, encoding="utf-8", errors="replace") as f:
                c = f.read()
            if needle in c:
                return c
        except Exception:
            pass
        time.sleep(2)
    return None


def wait_any(texts, timeout=300):
    end = time.time() + timeout
    while time.time() < end:
        nodes = vd.dump()
        for t in texts:
            hits = vd.find(nodes, t)
            if hits:
                return hits[0]
        if vd.find(nodes, "构建汇总：错误"):
            print("BUILD_ERROR_SUMMARY", labels_tail(40), flush=True)
            return None
        time.sleep(2)
    return None


def ensure_host():
    nodes = vd.dump()
    if nodes:
        return True
    print("HOST_DEAD relaunching on vd", flush=True)
    try:
        vd.vd_cmd(f"launch {vd.PKG}/.MainActivity")
    except Exception as e:
        print("HOST_RELAUNCH_FAIL", e, flush=True)
        return False
    time.sleep(6)
    ok = bool(vd.dump())
    print("HOST_RELAUNCH", ok, flush=True)
    return ok


def goto_home():
    ensure_host()
    for _ in range(6):
        nodes = vd.dump()
        if vd.find(nodes, "点击创建项目"):
            return True
        vd.key(4)
        time.sleep(1.5)
    return bool(vd.find(vd.dump(), "点击创建项目"))


def create_project(type_name, template, name):
    if not goto_home():
        print("CREATE no-home", labels_tail(), flush=True)
        return False
    if not vd.tap_text("点击创建项目"):
        return False
    time.sleep(1.5)
    if not vd.tap_text("创建工程", exact=True):
        return False
    time.sleep(2)
    if type_name:
        if not vd.tap_text("工程类型", exact=True):
            return False
        time.sleep(1.5)
        if not vd.tap_text(type_name, exact=True):
            print("CREATE no-type", type_name, labels_tail(), flush=True)
            return False
        time.sleep(2)
    if template:
        if vd.tap_text("选择模板", timeout=10):
            time.sleep(1.5)
            if not vd.tap_text(template, scroll=True):
                print("CREATE no-template", template, labels_tail(), flush=True)
                return False
            time.sleep(2)
    nodes = vd.dump()
    fields = [n for n in nodes if "setText" in n["actions"]]
    print("CREATE_FIELDS", [(f["label"], f["value"]) for f in fields],
          flush=True)
    if not fields:
        return False
    if not vd.set_field(fields[0], name):
        return False
    time.sleep(1)
    if not vd.tap_text("创建", exact=True, scroll=True):
        print("CREATE no-create-btn", labels_tail(), flush=True)
        return False
    time.sleep(3)
    node, _ = vd.wait_text("运行配置", 60)
    print("CREATE_EDITOR", name, bool(node), labels_tail(20), flush=True)
    return bool(node)


def open_project(name):
    if not goto_home():
        return False
    if not vd.tap_text(name, scroll=True):
        print("OPEN not-found", name, labels_tail(), flush=True)
        return False
    time.sleep(3)
    node, _ = vd.wait_text("运行配置", 60)
    print("OPEN_EDITOR", name, bool(node), flush=True)
    return bool(node)


def run_config(title):
    if not vd.tap_text("运行配置", exact=True):
        print("RUNCFG no-btn", labels_tail(), flush=True)
        return False
    time.sleep(1.5)
    print("RUNCFG_LIST", vd.labels(vd.dump())[:40], flush=True)
    if not vd.tap_text(title, scroll=True):
        print("RUNCFG no-title", title, labels_tail(), flush=True)
        return False
    time.sleep(2)
    print("RUNCFG_STARTED", title, labels_tail(20), flush=True)
    return True


def approve_if_present(timeout=120):
    end = time.time() + timeout
    node = None
    while time.time() < end:
        nodes = vd.dump()
        hits = vd.find(nodes, "批准并安装")
        if hits:
            node = hits[0]
            break
        if vd.find(nodes, "构建汇总：错误"):
            print("BUILD_ERROR_SUMMARY", labels_tail(40), flush=True)
            break
        if vd.find(nodes, "已直装并启用") or vd.find(nodes, "已安装启用"):
            print("DIRECT_INSTALLED_NO_CARD", flush=True)
            return True
        time.sleep(2)
    if node:
        vd.tap_node(node)
        print("APPROVED", flush=True)
        time.sleep(3)
        return True
    print("NO_APPROVE_CARD", labels_tail(), flush=True)
    return False


def install_plugin_project(proj, src):
    """Create (or reuse) plugin project, swap sources, 调试运行."""
    if not os.path.isdir(os.path.join(PROJ, proj)):
        if not create_project("结绳插件工程", "原生插件模板（.t）", proj):
            return False
    # Swap while the editor is closed: an open editor buffer would
    # autosave the template source over the swapped file on run.
    if not goto_home():
        return False
    vd.step_swap_plugin(proj, src)
    if not open_project(proj):
        return False
    if not run_config("调试运行"):
        return False
    approve_if_present(180)
    node = wait_any(["已直装并启用", "已安装启用"], 300)
    print("PLUGIN_INSTALLED", proj, bool(node), labels_tail(), flush=True)
    return bool(node)


def build_app(proj, title="调试打包运行", timeout=900):
    if not open_project(proj):
        return False
    if not run_config(title):
        return False
    node, _ = vd.wait_text("取消构建", 90)
    print("BUILD_STARTED", proj, bool(node), flush=True)
    ok = wait_gone("取消构建", timeout)
    time.sleep(3)
    print("BUILD_DONE", proj, ok, labels_tail(40), flush=True)
    vd.key(4)  # dismiss any system install dialog on the vd
    time.sleep(1.5)
    return ok


def apk_mtimes(proj):
    import glob
    apks = glob.glob(os.path.join(
        PROJ, proj, "build/outputs/generateApk/**/*.apk"), recursive=True)
    return {a: os.path.getmtime(a) for a in apks}


def plugin_page():
    if not goto_home():
        return False
    if not vd.tap_text("插件", exact=True):
        return False
    time.sleep(2)
    print("PLUGIN_PAGE", vd.labels(vd.dump())[:60], flush=True)
    return True


def main():
    phase = sys.argv[1] if len(sys.argv) > 1 else "all"
    vd.ash("logcat -c")
    if phase == "linux":
        return main_from_linux()
    # --- install build-anchors example plugin ---
    ok = install_plugin_project("AnchorPlugin1228", "build-anchors")
    if not item("setup_build_anchors_plugin", ok):
        return finish()
    # --- create android app + build: after_dex + before_package ---
    if not create_project("结绳安卓工程", "空工程模板", "AnchorApp1228"):
        item("setup_app_project", False)
        return finish()
    built = build_app("AnchorApp1228")
    dex = wait_file(os.path.join(PROJ, "AnchorApp1228/build/dex-report.txt"),
                    "DEX字节", 60)
    item("after_dex_report_budget_ok", built and dex,
         repr((dex or "")[:160]))
    rc = vd.step_check_apk_asset("AnchorApp1228",
                                 "assets/build-info.txt", "DEX字节")
    item("before_package_assets_in_apk", rc == 0)
    return main_from_linux()


def main_from_linux():
    # --- Linux target: fine anchors named refusal ---
    if create_project("结绳Linux工程", "Linux 模板", "AnchorLinux1228"):
        if run_config("调试构建运行"):
            node, _ = vd.wait_text("构建具名拒绝", 180)
            if not node:
                node, _ = vd.wait_text("不是 APK", 30)
            item("linux_fine_anchor_refused", bool(node),
                 str(labels_tail(40))[:300])
        else:
            item("linux_fine_anchor_refused", False, "run-config failed")
    else:
        item("linux_fine_anchor_refused", False, "create linux failed")
    # --- budget: shrink dex_budget_bytes, rebuild must stop ---
    before = apk_mtimes("AnchorApp1228")
    budget_set = set_budget_small()
    print("BUDGET_SET", budget_set, flush=True)
    built2 = build_app("AnchorApp1228")
    node, _ = vd.wait_text("超预算", 60)
    after = apk_mtimes("AnchorApp1228")
    no_new_apk = all(after.get(a, 0) <= t + 1 for a, t in before.items()) \
        and len(after) <= len(before)
    item("over_budget_stops_no_package",
         budget_set and bool(node) and no_new_apk,
         f"label={bool(node)} no_new_apk={no_new_apk} "
         f"before={before} after={after} tail={labels_tail(20)}")
    restore_budget()
    # --- old anchors regression ---
    ok = install_plugin_project("AnchorOld1228", "old-anchors")
    if ok and plugin_page():
        vd.step_disable("构建细锚点")
    built3 = build_app("AnchorApp1228") if ok else False
    ob = wait_file(os.path.join(PROJ, "AnchorApp1228/build/old-before.txt"),
                   "before_compile", 60)
    oa = wait_file(os.path.join(PROJ, "AnchorApp1228/build/old-after.txt"),
                   "after_package", 60)
    item("old_anchors_no_regression", built3 and ob and oa,
         f"before={bool(ob)} after={bool(oa)}")
    # --- cancel while paused at slow anchor ---
    ok = install_plugin_project("AnchorSlow1228", "slow-anchor")
    if ok and plugin_page():
        vd.step_disable("旧锚点")
    cancel_ok = False
    if ok and open_project("AnchorApp1228") and run_config("调试打包运行"):
        node, _ = vd.wait_text("取消构建", 120)
        # give the pipeline time to reach after_dex pause
        slow_node, _ = vd.wait_text("慢锚点", 300)
        print("CANCEL_POINT", bool(node), bool(slow_node),
              labels_tail(30), flush=True)
        if vd.tap_text("取消构建", exact=True, timeout=30):
            cancel_ok = wait_gone("取消构建", 180)
            time.sleep(3)
            print("CANCEL_DONE", cancel_ok, labels_tail(40), flush=True)
            vd.key(4)
    slow_done = os.path.exists(os.path.join(
        PROJ, "AnchorApp1228/build/slow-done.txt"))
    alive = bool(vd.find(vd.dump(), "运行配置")) or goto_home()
    item("cancel_at_anchor_no_hang", cancel_ok and not slow_done and alive,
         f"cancel_ok={cancel_ok} slow_done={slow_done} alive={alive}")
    # --- cleanup plugins via UI ---
    for disp in ("构建细锚点（示例插件）", "旧锚点（判定插件）",
                 "慢锚点（判定插件）"):
        if plugin_page():
            rc = vd.step_uninstall(disp)
            print("UNINSTALL", disp, rc, flush=True)
    return finish()


def set_budget_small():
    """Try settings UI first; fall back to manifest default=1 reinstall."""
    if plugin_page():
        nodes = vd.dump()
        fields = [n for n in nodes if "setText" in n["actions"]]
        print("SETTINGS_FIELDS",
              [(f["label"], f["value"], f["placeholder"]) for f in fields],
              flush=True)
        for f in fields:
            if f["value"] == "1048576" or "预算" in (f["label"] or ""):
                if vd.set_field(f, "1"):
                    time.sleep(1.5)
                    for t in ("保存", "确定"):
                        if vd.tap_text(t, exact=True, timeout=5):
                            break
                    time.sleep(2)
                    print("BUDGET_UI_SET", labels_tail(20), flush=True)
                    return True
        # maybe a 设置 button opens the field
        if vd.tap_text("设置", exact=True, timeout=10):
            time.sleep(2)
            nodes = vd.dump()
            fields = [n for n in nodes if "setText" in n["actions"]]
            print("SETTINGS_FIELDS2",
                  [(f["label"], f["value"]) for f in fields],
                  vd.labels(nodes)[:50], flush=True)
            for f in fields:
                if f["value"] == "1048576" or "预算" in (f["label"] or ""):
                    if vd.set_field(f, "1"):
                        time.sleep(1.5)
                        for t in ("保存", "确定"):
                            if vd.tap_text(t, exact=True, timeout=5):
                                break
                        time.sleep(2)
                        return True
    print("BUDGET_UI_NOT_FOUND fallback manifest default", flush=True)
    # fallback: edit swapped manifest default to 1 and reinstall plugin
    if not goto_home():
        return False
    vd.step_swap_plugin("AnchorPlugin1228", "build-anchors")
    mani = os.path.join(PROJ, "AnchorPlugin1228/META-INF/program.json")
    with open(mani, encoding="utf-8") as f:
        text = f.read()
    text = text.replace('"default":1048576', '"default":1')
    with open(mani, "w", encoding="utf-8") as f:
        f.write(text)
    if not open_project("AnchorPlugin1228"):
        return False
    if not run_config("调试运行"):
        return False
    approve_if_present(180)
    node = wait_any(["已直装并启用", "已安装启用"], 300)
    print("BUDGET_FALLBACK_INSTALLED", bool(node), flush=True)
    return bool(node)


def restore_budget():
    # Only needed if UI path set an override; harmless otherwise.
    # The plugin is uninstalled at cleanup either way.
    pass


def finish():
    failed = [n for n, ok in RESULTS if not ok]
    print(f"SUMMARY items={len(RESULTS)} failed={failed}", flush=True)
    vd.step_main_check()
    return 0 if not failed else 1


if __name__ == "__main__":
    sys.exit(main())
