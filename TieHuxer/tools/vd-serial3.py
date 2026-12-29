#!/usr/bin/env python3
# Round 4 targeted: completion via typed prefix, Linux PIE via
# full-page terminal, build-log page frame+dump.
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


def dump_retry(label, tries=6):
    pool = []
    for _ in range(tries):
        pool = dump(label)
        if pool:
            return pool
        time.sleep(2.0)
    return pool


def cleanup(name):
    vd.adb_shell(f"rm -rf /sdcard/AsterIDE/projects/{name}")
    print("cleanup", name, flush=True)


def scenario_completion3():
    p2.make_project("Sdk080Comp3", [
        "类 启动窗口 : 窗口",
        "    事件 启动窗口:创建完毕()",
        "        变量 计数 : 整数型 = 12345",
        "    结束 事件",
        "结束 类",
    ], "com.inanib.sdk080comp3")
    try:
        p2.open_editor("Sdk080Comp3")
        time.sleep(1.5)
        vd.tap(150, 300, 1.2)
        p2.key(123)  # MOVE_END
        vd.adb_shell(f"input -d {vd.display_id} text '长'")
        time.sleep(2.5)
        vd.mark("comp3_typed")
        pool = dump_retry("comp3_typed")
        seen = [t for t, _ in pool]
        print("comp3 seen", seen[:40], flush=True)
        ok = (any("类型:" in t or "关键字:" in t for t in seen)
              or "长整数型" in seen)
        if not ok:
            # Symbol-bar button fallback at real bar y.
            b = bounds_of("→", pool)
            sy = (b[1] + b[3]) / 2 if b else 516
            if not (400 < sy < 600):
                sy = 516
            pos = None
            for _ in range(5):
                vd.swipe(350, sy, 40, sy, 0.8)
                pos = vd.find_text(vd.ui_dump(), "补全")
                print("comp3 button", pos, flush=True)
                if pos and 400 < pos[1] < 600:
                    break
                pos = None
            if pos:
                vd.tap(398, pos[1], 2.5)
            vd.mark("comp3_button")
            pool = dump_retry("comp3_button")
            seen = [t for t, _ in pool]
            print("comp3 button seen", seen[:40], flush=True)
            ok = (any("类型:" in t or "关键字:" in t for t in seen)
                  or "长整数型" in seen)
        check("completion_window_kinds", ok, str(seen[:40]))
    finally:
        cleanup("Sdk080Comp3")
    print("RESULTS", p2.RESULTS, flush=True)


def scenario_linux3():
    p2.make_project("P2LinuxFinal3", [
        "类 启动类",
        "    方法 启动方法()",
        "        控制台.输出([[你好，结绳！]])",
        "    结束 方法",
        "结束 类",
    ], "com.inanib.p2linuxfinal3", template="tieapp_linux")
    try:
        p2.open_editor("P2LinuxFinal3")
        vd.tap_text("运行", 1.0, fallback=(253, 25))
        built = False
        deadline = time.time() + 180
        while time.time() < deadline:
            elf = vd.adb_shell(
                "ls -la /sdcard/AsterIDE/projects/P2LinuxFinal3/build/ "
                "2>/dev/null")
            if "P2LinuxFinal3" in elf:
                time.sleep(3.0)
                built = True
                break
            time.sleep(3.0)
        print("linux3 elf", elf, flush=True)
        check("linux_build_success", built)
        # Build-log panel: open, drag handle up, frame + dump.
        vd.tap(390, 25, 1.4)
        vd.tap_text("日志", 1.8, fallback=(330, 161))
        vd.tap_text("构建页签", 1.8, fallback=(70, 890))
        pool = dump_retry("linux3_panel")
        b = bounds_of("拖动日志面板", pool)
        print("linux3 handle", b, flush=True)
        if b:
            cx = (b[0] + b[2]) / 2
            cy = (b[1] + b[3]) / 2
            vd.swipe(cx, cy, cx, max(cy - 320, 200), 1.4)
        time.sleep(1.0)
        vd.mark("linux3_buildlog")
        pool = dump_retry("linux3_buildlog")
        blob = "\n".join(t for t, _ in pool)
        print("linux3 buildlog nodes",
              [t[:100] for t, _ in pool][:30], flush=True)
        check("buildlog_tail_visible", "构建成功" in blob,
              blob[-400:])
        check("buildlog_note_folded",
              "展开全部" in blob or "note" not in blob.lower(),
              blob[-400:])
        vd.tap_text("展开全部", 1.4)
        pool = dump_retry("linux3_expanded")
        blob = "\n".join(t for t, _ in pool)
        check("buildlog_expand_all", "收起" in blob, blob[-400:])
        vd.tap_text("复制全部构建日志", 1.4, fallback=(360, 500))
        pool = dump_retry("linux3_copy")
        check("buildlog_copy_feedback",
              has("已复制构建日志", pool),
              str([t for t, _ in pool][:25]))
        # Full-page terminal for the linker64 run.
        p2.key(4)
        time.sleep(0.8)
        vd.tap(390, 25, 1.4)
        vd.tap_text("终端", 2.2, fallback=(330, 472))
        pool = dump_retry("linux3_term_page")
        print("linux3 term page", [t for t, _ in pool][:15],
              flush=True)
        vd.tap(200, 400, 1.0)
        p2.term_type(
            "/system/bin/linker64 "
            "/data/data/com.inanib.aster/files/linux-bin/"
            "P2LinuxFinal3; echo ELF_EXIT_$?")
        time.sleep(1.5)
        vd.mark("linux3_term")
        pool = dump_retry("linux3_term", tries=10)
        blob = "\n".join(t for t, _ in pool)
        print("linux3 term blob tail", blob[-600:], flush=True)
        check("linux_pie_linker64_output",
              "你好，结绳" in blob and "ELF_EXIT_0" in blob,
              blob[-500:])
    finally:
        cleanup("P2LinuxFinal3")
    print("RESULTS", p2.RESULTS, flush=True)


vd.SCENARIOS["completion3"] = scenario_completion3
vd.FRAME_MARKS["completion3"] = ["comp3_typed", "comp3_button"]
vd.SCENARIOS["linux3"] = scenario_linux3
vd.FRAME_MARKS["linux3"] = ["linux3_buildlog", "linux3_term"]

if __name__ == "__main__":
    vd.main()
