#!/usr/bin/env python3
# Official 0.8.0 UI spot checks: home card, plugin/doc pages,
# new-file dialog, completion icons, symbol-bar focus.
import importlib.util
import os
import time

HERE = os.path.dirname(os.path.abspath(__file__))
spec = importlib.util.spec_from_file_location(
    "vd_p2accept", os.path.join(HERE, "vd-p2accept.py"))
p2 = importlib.util.module_from_spec(spec)
spec.loader.exec_module(p2)
vd = p2.vd
check, has, bounds_of, dump = p2.check, p2.has, p2.bounds_of, p2.dump


def nodes(label):
    pool = dump(label)
    for t, b in pool:
        print("NODE", label, repr(t), b, flush=True)
    return pool


def scenario():
    p2.make_project("Official080Ui", [
        "类 启动窗口 : 窗口",
        "    事件 启动窗口:创建完毕()",
        "        弹出提示([[你好，结绳！]])",
        "    结束 事件",
        "结束 类",
    ], "com.inanib.official080ui")
    try:
        vd.launch("com.inanib.aster")
        time.sleep(3.6)
        pool = nodes("home")
        vd.mark("home_card")
        card = bounds_of("Official080Ui", pool)
        check("home_project_card", card is not None, str(card))
        vd.tap(125, 866, 1.8)  # 插件
        pool = nodes("plugins")
        vd.mark("plugins")
        check("plugin_page", has("插件", pool),
              str([t for t, _ in pool][:25]))
        vd.tap(30, 22, 1.2)
        vd.tap(76, 866, 1.8)  # 文档
        pool = nodes("docs")
        vd.mark("docs")
        check("doc_page", len(pool) > 3,
              str([t for t, _ in pool][:25]))
        vd.tap(30, 22, 1.2)
        p2.open_editor("Official080Ui")
        # drawer -> long-press 源代码 folder -> 新建文件 dialog
        vd.tap(21, 25, 1.6)
        pool = nodes("drawer")
        b = bounds_of("源代码", pool)
        print("src bounds", b, flush=True)
        if b:
            vd.long_press((b[0] + b[2]) / 2, (b[1] + b[3]) / 2, 1.6)
        pool = nodes("tree_menu")
        vd.tap_text("新建文件", 1.6, fallback=(200, 600))
        pool = nodes("new_file_dialog")
        vd.mark("new_file_dialog")
        dlg = [t for t, _ in pool]
        check("new_file_dialog", has("新建文件", pool)
              and has("创建", pool) and has("取消", pool), str(dlg[:20]))
        for t in ("创建", "取消"):
            bb = bounds_of(t, pool)
            print("dialog", t, "bounds_dp", bb, flush=True)
        vd.tap_text("取消", 1.2, fallback=(205, 860))
        vd.tap(380, 450, 1.0)  # close drawer backdrop
        # completion: tap code, type via symbol bar? use adb input
        vd.tap(150, 200, 1.2)
        vd.adb_shell(f"input -d {vd.display_id} text 'bian'")
        time.sleep(1.6)
        pool = nodes("completion")
        vd.mark("completion")
        check("completion_popup", len(pool) > 5,
              str([t for t, _ in pool][:30]))
        # PreventFocusChange: tap symbol '(' then check IME/focus
        # nodes still contain editor text and no crash; frame proof.
        vd.tap(90, 888, 1.2)
        pool = nodes("symbol_tap")
        vd.mark("symbol_tap")
        check("symbol_bar_tap", has("初始代码.t", pool),
              str([t for t, _ in pool][:15]))
    finally:
        vd.adb_shell("rm -rf /sdcard/AsterIDE/projects/Official080Ui")
        print("RESULTS", p2.RESULTS, flush=True)


vd.SCENARIOS["official080_ui"] = scenario
vd.FRAME_MARKS["official080_ui"] = [
    "home_card", "plugins", "docs", "new_file_dialog",
    "completion", "symbol_tap"]

if __name__ == "__main__":
    vd.main()
