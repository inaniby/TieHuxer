#!/usr/bin/env python3
# Targeted re-runs after 2026-12-17 serial verification derails:
# completion popup + multi-tab, Linux PIE linker64 in terminal,
# build-log page fold/copy/tail. Virtual display only, self-made
# projects, cleaned in finally.
import importlib.util
import os
import time

HERE = os.path.dirname(os.path.abspath(__file__))
spec = importlib.util.spec_from_file_location(
    "vd_p2accept", os.path.join(HERE, "vd-p2accept.py"))
p2 = importlib.util.module_from_spec(spec)
spec.loader.exec_module(p2)
vd = p2.vd
check, texts, has, bounds_of, dump = (
    p2.check, p2.texts, p2.has, p2.bounds_of, p2.dump)


def dump_retry(label, tries=6):
    pool = []
    for _ in range(tries):
        pool = dump(label)
        if pool:
            return pool
        time.sleep(2.0)
    return pool


def cleanup_project(name):
    vd.adb_shell(f"rm -rf /sdcard/AsterIDE/projects/{name}")
    print("cleanup project", name, flush=True)


ENTRY = [
    "类 启动窗口 : 窗口",
    "    事件 启动窗口:创建完毕()",
    "        变量 计数 : 整数型 = 12345",
    "        弹出提示([[你好，结绳！]])",
    "    结束 事件",
    "结束 类",
]


def scenario_editor2():
    p2.make_project("Sdk080Verify2", ENTRY, "com.inanib.sdk080verify2")
    try:
        p2.open_editor("Sdk080Verify2")
        time.sleep(1.5)
        # Completion: focus editor (keyboard up, symbol bar ~485dp),
        # swipe bar left at its real y, tap 补全.
        vd.tap(150, 300, 1.2)
        pool = dump("e2_symbol_bar")
        b = bounds_of("→", pool)
        sy = (b[1] + b[3]) / 2 if b else 485
        if not (400 < sy < 600):
            sy = 485
        print("symbol bar y", sy, "bounds", b, flush=True)
        pos = None
        for _ in range(5):
            vd.swipe(350, sy, 40, sy, 0.8)
            pos = vd.find_text(vd.ui_dump(), "补全")
            print("completion button pos", pos, flush=True)
            if pos and 400 < pos[1] < 600:
                break
            pos = None
        if pos:
            # Button centre sits at the right edge (x=387dp);
            # tap inside the bar instead.
            vd.tap(min(pos[0], 360), pos[1], 2.0)
        vd.mark("e2_completion")
        pool = dump_retry("e2_completion")
        seen = [t for t, _ in pool]
        check("completion_window_kinds",
              any("类型:" in t or "关键字:" in t for t in seen)
              or "长整数型" in seen,
              str(seen[:40]))
        if has("类型:", pool) or has("长整数型", pool):
            p2.key(111)
        # Multi-tab from a clean state: back closes keyboard/popup.
        p2.key(4)
        time.sleep(0.8)
        vd.tap_text("文件树", 1.6, fallback=(21, 25))
        pool = dump_retry("e2_drawer")
        check("drawer_lists_second_file", has("第二页.t", pool),
              str([t for t, _ in pool][:30]))
        vd.tap_text("第二页.t", 1.8)
        pool = dump_retry("e2_tab2")
        vd.mark("e2_tab_second")
        check("tab_open_second",
              has("初始代码.t", pool) and has("第二页.t", pool)
              and has("类 第二页", pool),
              str([t for t, _ in pool][:25]))
        b = bounds_of("初始代码.t", pool)
        if b:
            vd.tap((b[0] + b[2]) / 2, (b[1] + b[3]) / 2, 1.4)
        pool = dump_retry("e2_tab1")
        check("tab_switch_back", has("启动窗口", pool),
              str([t for t, _ in pool][:25]))
    finally:
        cleanup_project("Sdk080Verify2")
    print("RESULTS", p2.RESULTS, flush=True)


def open_panel_tab(tab_label, fallback):
    vd.tap(390, 25, 1.4)  # dots menu
    vd.tap_text("日志", 1.8, fallback=(330, 161))
    vd.tap_text(tab_label, 1.8, fallback=fallback)
    # Panel opens collapsed (tabs at y=869dp, content below the
    # fold in the 2026-12-17 runs); drag its handle up first.
    pool = dump_retry("panel_" + tab_label)
    b = bounds_of("拖动日志面板", pool)
    print("panel handle bounds", b, flush=True)
    if b:
        cx = (b[0] + b[2]) / 2
        cy = (b[1] + b[3]) / 2
        vd.swipe(cx, cy, cx, max(cy - 320, 200), 1.4)
    else:
        vd.swipe(205, 845, 205, 520, 1.4)
    return dump_retry("panel_dragged_" + tab_label)


def scenario_linux2():
    p2.make_project("P2LinuxFinal2", [
        "类 启动类",
        "    方法 启动方法()",
        "        控制台.输出([[你好，结绳！]])",
        "    结束 方法",
        "结束 类",
    ], "com.inanib.p2linuxfinal2", template="tieapp_linux")
    try:
        p2.open_editor("P2LinuxFinal2")
        t0 = time.time()
        vd.tap_text("运行", 1.0, fallback=(253, 25))
        built = False
        deadline = time.time() + 180
        while time.time() < deadline:
            elf = vd.adb_shell(
                "ls -la /sdcard/AsterIDE/projects/P2LinuxFinal2/build/ "
                "2>/dev/null")
            if "P2LinuxFinal2" in elf:
                time.sleep(3.0)
                built = True
                break
            time.sleep(3.0)
        print("linux build elapsed", round(time.time() - t0, 1),
              "elf", elf, flush=True)
        check("linux_build_success", built)
        # Build-log page first (same panel): fold/copy/tail.
        pool = open_panel_tab("构建页签", (70, 890))
        blob = "\n".join(t for t, _ in pool)
        print("buildlog nodes", [t[:100] for t, _ in pool][:25],
              flush=True)
        check("buildlog_tail_visible", "构建成功" in blob,
              blob[-400:])
        check("buildlog_note_folded",
              "展开全部" in blob or "note" not in blob.lower(),
              blob[-400:])
        vd.tap_text("展开全部", 1.4)
        pool = dump_retry("buildlog_expanded")
        blob = "\n".join(t for t, _ in pool)
        check("buildlog_expand_all", "收起" in blob, blob[-400:])
        vd.tap_text("复制全部构建日志", 1.4, fallback=(360, 500))
        pool = dump_retry("buildlog_copy")
        check("buildlog_copy_feedback",
              has("已复制构建日志", pool),
              str([t for t, _ in pool][:25]))
        # Terminal tab: linker64 run (user path).
        vd.tap_text("终端页签", 1.8, fallback=(340, 890))
        time.sleep(1.0)
        vd.tap(200, 700, 1.0)
        p2.term_type(
            "/system/bin/linker64 "
            "/data/data/com.inanib.aster/files/linux-bin/"
            "P2LinuxFinal2; echo ELF_EXIT_$?")
        time.sleep(1.5)
        vd.mark("linux2_term")
        pool = dump_retry("linux2_term", tries=10)
        blob = "\n".join(t for t, _ in pool)
        print("linux term blob tail", blob[-600:], flush=True)
        check("linux_pie_linker64_output",
              "你好，结绳" in blob and "ELF_EXIT_0" in blob,
              blob[-500:])
    finally:
        cleanup_project("P2LinuxFinal2")
    print("RESULTS", p2.RESULTS, flush=True)


vd.SCENARIOS["editor2"] = scenario_editor2
vd.FRAME_MARKS["editor2"] = ["e2_completion", "e2_tab_second"]
vd.SCENARIOS["linux2"] = scenario_linux2
vd.FRAME_MARKS["linux2"] = ["linux2_term"]

if __name__ == "__main__":
    vd.main()
