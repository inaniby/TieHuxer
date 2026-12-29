#!/usr/bin/env python3
# Open-fast verdict (user 2026-12-18 20:49 video + 20:51 card
# margin): fresh project (empty 绳包/) must open editor in <1s
# (open_stage total_ms) while basic library materializes async
# (builtin_lib_async_done), drawer then shows 安卓基本库; home
# card left/right margins equal (frame mark home_margins).
import importlib.util
import os
import re
import time

HERE = os.path.dirname(os.path.abspath(__file__))
spec = importlib.util.spec_from_file_location(
    "vd_p2accept", os.path.join(HERE, "vd-p2accept.py"))
p2 = importlib.util.module_from_spec(spec)
spec.loader.exec_module(p2)
vd = p2.vd
check, has, dump = p2.check, p2.has, p2.dump

NAME = "OpenFastVerify"
BASE = f"/sdcard/AsterIDE/projects/{NAME}"


def scenario():
    p2.make_project(NAME, [
        "类 启动窗口 : 窗口",
        "    事件 启动窗口:创建完毕()",
        "        弹出提示([[你好，结绳！]])",
        "    结束 事件",
        "结束 类",
    ], "com.inanib.openfast")
    try:
        vd.launch("com.inanib.aster")
        time.sleep(3.6)
        vd.mark("home_margins")
        t0 = time.time()
        pos = vd.tap_text(NAME, 0.3, fallback=(104, 156))
        print("tap", pos, flush=True)
        # Editor visible = tab/entry text in dump; poll fast.
        editor_ms = None
        while time.time() - t0 < 15:
            if has("初始代码.t"):
                editor_ms = int((time.time() - t0) * 1000)
                break
            time.sleep(0.2)
        print("editor_visible_ms", editor_ms, flush=True)
        check("editor_visible", editor_ms is not None, str(editor_ms))
        log = p2.probe_log()
        for line in log.splitlines():
            if "open_stage" in line or "builtin_lib" in line or \
                    "payload_prewarm" in line:
                print("PROBE", line.strip(), flush=True)
        m = re.findall(r"open_stage total_ms=(\d+)", log)
        check("open_total_under_1s", bool(m) and int(m[-1]) < 1000,
              m[-1] if m else "none")
        line = p2.wait_probe("builtin_lib_async_done", 60)
        check("async_materialize_done", line is not None and
              "ok=1" in line, line or "")
        tree = vd.adb_shell(f"ls {BASE}/绳包/安卓基本库/ 2>/dev/null")
        check("lib_on_disk", "lib.json" in tree and "源代码" in tree,
              tree.replace("\n", " | "))
        vd.tap(21, 25, 1.8)
        pool = dump("drawer")
        check("drawer_lib", has("安卓基本库", pool), "")
        vd.mark("openfast_drawer")
    finally:
        vd.adb_shell(f"rm -rf {BASE}")
        print("cleaned", NAME, flush=True)


vd.SCENARIOS["openfast"] = scenario
if __name__ == "__main__":
    vd.main()
