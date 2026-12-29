#!/usr/bin/env python3
# Unified-round UI verdict (2026-12-17): create-project page
# calibration + menu tightening, same-condition frames on the
# virtual display (1080x2400/420dpi, px/2.625=dp) with full
# semantics-node bounds dumped for measurement. Dark frame via
# the in-app 夜间模式 switch, restored before exit. Only the
# self-created UnifiedUiVerify project is touched; removed in
# finally. Main display never used.
# Usage (Termux): python3 vd-unified-ui.py unified_ui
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


def dump_all(label):
    pool = dump(label)
    for t, b in pool:
        print("NODE", label, repr(t), b, flush=True)
    return pool


def scenario_unified_ui():
    p2.make_project("UnifiedUiVerify", [
        "类 启动窗口 : 窗口",
        "    事件 启动窗口:创建完毕()",
        "        弹出提示([[你好，结绳！]])",
        "    结束 事件",
        "结束 类",
    ], "com.inanib.unifieduiverify")
    dark_toggled = False
    try:
        vd.launch("com.inanib.aster")
        time.sleep(3.6)
        # FAB 选择方式 sheet: cancel pill margin (menu cal. #6)
        vd.tap(351, 838, 1.4)
        vd.mark("fab_sheet")
        pool = dump_all("fab_sheet")
        check("fab_sheet", has("创建工程", pool))
        # Create page (calibration doc verdict points)
        vd.tap_text("创建工程", 1.8, fallback=(205, 664))
        vd.mark("create_page")
        pool = dump_all("create_page")
        check("create_page", has("创建工程", pool)
              and has("工程类型", pool) and has("我的应用", pool),
              str([t for t, _ in pool][:30]))
        # Project-type dropdown (menu cal. #7: row 48, card 210).
        # Tap the field, not the label: measured nodes label
        # [39,419][273,469]px vs field [273,381][1041,507]px;
        # tap_text hit the label and nothing opened (2026-12-17).
        field = None
        for t, b in pool:
            if t == "工程类型":
                bb = bounds_of(t, [(t, b)])
                if bb and bb[2] - bb[0] > 200:
                    field = bb
        print("type field bounds_dp", field, flush=True)
        if field:
            vd.tap((field[0] + field[2]) / 2,
                   (field[1] + field[3]) / 2, 1.6)
        else:
            vd.tap(250, 169, 1.6)
        vd.mark("type_dropdown")
        pool = dump_all("type_dropdown")
        check("type_dropdown", has("结绳安卓工程", pool)
              and has("结绳Linux工程", pool),
              str([t for t, _ in pool][:25]))
        # Select the option row (lowest 结绳安卓工程 node), not
        # the field value above it.
        opt = None
        for t, b in pool:
            if t == "结绳安卓工程":
                bb = bounds_of(t, [(t, b)])
                if bb and (opt is None or bb[1] > opt[1]):
                    opt = bb
        print("type option bounds_dp", opt, flush=True)
        if opt:
            vd.tap((opt[0] + opt[2]) / 2, (opt[1] + opt[3]) / 2, 1.2)
        else:
            vd.tap(220, 225, 1.2)
        vd.tap(30, 22, 1.4)  # back home
        # Editor menus: dots (10 rows), edit (8 rows), run config
        p2.open_editor("UnifiedUiVerify")
        vd.tap(390, 25, 1.6)
        vd.mark("dots_menu")
        pool = dump_all("dots_menu")
        check("dots_menu", has("管理绳包", pool) or has("终端", pool),
              str([t for t, _ in pool][:20]))
        vd.tap(60, 450, 1.0)  # backdrop close (left of card)
        vd.tap(344, 25, 1.6)  # 编辑
        vd.mark("edit_menu")
        pool = dump_all("edit_menu")
        check("edit_menu", has("查找", pool),
              str([t for t, _ in pool][:20]))
        # 撤销 on the top bar (y<50dp) is expected; the menu
        # itself (rows below) must not repeat it. Whole-pool
        # has() matched the top bar and always failed.
        menu_undo = [b for t, b in pool if t == "撤销"
                     and (bounds_of(t, [(t, b)]) or (0, 0))[1] > 50]
        check("edit_menu_no_undo", not menu_undo,
              f"menu-region 撤销 nodes={menu_undo}")
        vd.tap(60, 450, 1.0)
        vd.tap_text("运行配置", 1.8, fallback=(140, 25))
        vd.mark("run_config")
        pool = dump_all("run_config")
        check("run_config", has("调试打包运行", pool)
              and has("取消", pool),
              str([t for t, _ in pool][:20]))
        vd.tap_text("取消", 1.4, fallback=(205, 860))
        # Editor long-press menu (8 rows, card 156)
        vd.long_press(150, 200, 1.6)
        vd.mark("longpress_menu")
        pool = dump_all("longpress_menu")
        check("longpress_menu", has("添加事件/方法", pool)
              or has("全选", pool), str([t for t, _ in pool][:20]))
        vd.tap(60, 700, 1.0)
        # Dark frame: settings -> 夜间模式 on -> create page,
        # then restore light before exit.
        vd.adb_shell(f"input -d {vd.display_id} keyevent 4")
        time.sleep(1.2)
        vd.tap(173, 866, 1.8)  # 设置
        pool = dump_all("settings")
        b = bounds_of("夜间模式", pool)
        print("night row bounds", b, flush=True)
        if b:
            vd.tap(370, (b[1] + b[3]) / 2, 1.6)
            dark_toggled = True
            vd.mark("settings_dark")
            dump_all("settings_dark")
            vd.tap(30, 22, 1.4)  # back home
            vd.tap(351, 838, 1.4)
            vd.tap_text("创建工程", 1.8, fallback=(205, 664))
            vd.mark("create_dark")
            pool = dump_all("create_dark")
            check("create_dark", has("创建工程", pool)
                  and has("工程类型", pool))
            vd.tap(30, 22, 1.4)
            vd.tap(173, 866, 1.8)
            pool = dump("settings_restore")
            b = bounds_of("夜间模式", pool)
            if b:
                vd.tap(370, (b[1] + b[3]) / 2, 1.6)
                dark_toggled = False
                vd.mark("settings_light_restored")
        else:
            check("create_dark", False, "夜间模式 row not found")
    finally:
        if dark_toggled:
            print("WARNING dark mode left on, restore manually",
                  flush=True)
        vd.adb_shell(
            "rm -rf /sdcard/AsterIDE/projects/UnifiedUiVerify")
        print("cleanup project UnifiedUiVerify", flush=True)
    print("RESULTS", p2.RESULTS, flush=True)


vd.SCENARIOS["unified_ui"] = scenario_unified_ui
vd.FRAME_MARKS["unified_ui"] = [
    "fab_sheet", "create_page", "type_dropdown", "dots_menu",
    "edit_menu", "run_config", "longpress_menu", "create_dark",
    "settings_dark"]

if __name__ == "__main__":
    vd.main()
