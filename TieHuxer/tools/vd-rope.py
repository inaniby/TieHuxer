#!/usr/bin/env python3
# 绳包 default-load verdict (user 2026-12-18): a fresh project
# (empty 绳包/ as templates ship) opened in the editor must
# materialize 绳包/安卓基本库/{extra_java,extra_xml,依赖库,源代码}
# + lib.json, show it in the structure drawer, and build with the
# project copy as basic-library input. Self-created project only,
# removed afterwards; the built test APK is not installed.
import importlib.util
import os
import time

HERE = os.path.dirname(os.path.abspath(__file__))
spec = importlib.util.spec_from_file_location(
    "vd_p2accept", os.path.join(HERE, "vd-p2accept.py"))
p2 = importlib.util.module_from_spec(spec)
spec.loader.exec_module(p2)
vd = p2.vd
check, has, dump = p2.check, p2.has, p2.dump

NAME = "RopeVerify"
BASE = f"/sdcard/AsterIDE/projects/{NAME}"


def scenario():
    p2.make_project(NAME, [
        "类 启动窗口 : 窗口",
        "    事件 启动窗口:创建完毕()",
        "        弹出提示([[你好，结绳！]])",
        "    结束 事件",
        "结束 类",
    ], "com.inanib.ropeverify")
    try:
        p2.open_editor(NAME)
        time.sleep(2.0)
        tree = vd.adb_shell(f"ls {BASE}/绳包/安卓基本库/ 2>/dev/null")
        print("disk lib dir:", tree.replace("\n", " | "), flush=True)
        check("lib_materialized",
              all(s in tree for s in
                  ("extra_java", "extra_xml", "依赖库", "源代码",
                   "lib.json")), tree.replace("\n", " | "))
        count = vd.adb_shell(
            f"find {BASE}/绳包/安卓基本库/源代码 -name '*.t' | wc -l")
        print("lib t files:", count.strip(), flush=True)
        check("lib_t_count", count.strip().isdigit()
              and int(count.strip()) >= 79, count.strip())
        registry = vd.adb_shell(f"cat {BASE}/.tiecode/libs.txt 2>/dev/null")
        print("registry:", registry.replace("\n", " | "), flush=True)
        check("lib_registered", "安卓基本库" in registry,
              registry.replace("\n", " | "))
        # Structure drawer shows 绳包/安卓基本库 with collapsed subs.
        vd.tap(21, 25, 1.8)
        pool = dump("rope_drawer")
        for label in ("绳包", "安卓基本库", "extra_java", "extra_xml",
                      "依赖库", "源代码", "初始代码.t"):
            check(f"drawer_{label}", has(label, pool), "")
        vd.mark("rope_drawer")
        time.sleep(0.6)
        vd.tap(390, 450, 1.2)  # close drawer (scrim)
        # Build: run config default 调试打包运行.
        vd.adb_shell(f"rm -rf {BASE}/build")
        t0 = time.time()
        vd.tap_text("运行", 1.0, fallback=(253, 25))
        built = False
        deadline = time.time() + 240
        while time.time() < deadline:
            out = vd.adb_shell(f"ls {BASE}/build/ 2>/dev/null")
            if f"{NAME}.apk" in out:
                built = True
                break
            time.sleep(3.0)
        elapsed = time.time() - t0
        pool = dump("rope_built")
        print("build elapsed", round(elapsed, 1),
              "ui_success", has("构建成功", pool), flush=True)
        check("build_apk", built, f"elapsed={elapsed:.1f}s")
        check("build_success_ui", has("构建成功", pool), "")
        vd.mark("rope_built")
        time.sleep(0.6)
    finally:
        vd.adb_shell(f"rm -rf {BASE}")
        print("cleanup done", flush=True)
    print("RESULTS", p2.RESULTS, flush=True)


vd.SCENARIOS["rope"] = scenario
vd.FRAME_MARKS["rope"] = ["rope_drawer", "rope_built"]
if __name__ == "__main__":
    import sys
    sys.argv = [sys.argv[0], "rope"]
    vd.sh("adb", "push", os.path.expanduser(
        "~/phone-verify-inbox/scrcpy-server.jar"),
        "/data/local/tmp/scrcpy-server.jar")
    vd.main()
    vd.sh("adb", "shell", "rm -f /data/local/tmp/scrcpy-server.jar")
