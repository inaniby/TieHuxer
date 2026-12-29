#!/usr/bin/env python3
# Payload fe4f4d5 re-verify (2026-12-18): Android template formal
# build -> install -> Toast capture (vd-toast2 scenario), then
# Linux template build -> ELF run in full-page terminal via
# linker64. Only self-created P2Verify/P2Linux touched; cleaned.
import importlib.util
import os
import time

HERE = os.path.dirname(os.path.abspath(__file__))
spec = importlib.util.spec_from_file_location(
    "vd_toast2", os.path.join(HERE, "vd-toast2.py"))
toast = importlib.util.module_from_spec(spec)
spec.loader.exec_module(toast)
acc = toast.acc
vd = acc.vd
check, has, dump = acc.check, acc.has, acc.dump


def scenario_payload():
    # 1. Android Toast (formal build + install + capture + relaunch)
    toast.scenario_p2toast2()

    # 2. Linux template build + terminal linker64 run
    acc.make_project("P2Linux", [
        "类 启动类",
        "    方法 启动方法()",
        "        控制台.输出行([[你好，结绳！]])",
        "    结束 方法",
        "结束 类",
    ], "com.inanib.p2linux", template="tieapp_linux")
    try:
        acc.open_editor("P2Linux")
        vd.adb_shell("logcat -c")
        t0 = time.time()
        vd.tap_text("运行", 1.0, fallback=(253, 25))
        elf = ""
        deadline = time.time() + 240
        while time.time() < deadline:
            elf = vd.adb_shell(
                "ls -la /sdcard/AsterIDE/projects/P2Linux/build/ "
                "2>/dev/null")
            if "P2Linux" in elf:
                break
            time.sleep(3.0)
        print("linux build dir:", elf.replace("\n", " | "),
              "elapsed", round(time.time() - t0, 1), flush=True)
        check("linux_elf_built", "P2Linux" in elf,
              elf.replace("\n", " | "))
        pool = dump("linux_built")
        print("linux log pool", [t for t, _ in pool][:30], flush=True)
        # Direct linker64 run as output ground truth.
        out = vd.adb_shell(
            "/system/bin/linker64 "
            "/sdcard/AsterIDE/projects/P2Linux/build/P2Linux; "
            "echo ELF_EXIT_$?")
        print("linker64 direct:", out, flush=True)
        check("linux_linker64_output",
              "你好，结绳！" in out and "ELF_EXIT_0" in out, out)
        # Full-page terminal run (user-visible path).
        vd.tap(390, 25, 1.4)
        vd.tap_text("终端", 2.2, fallback=(300, 500))
        vd.tap(200, 400, 1.0)
        acc.term_type(
            "/system/bin/linker64 "
            "/sdcard/AsterIDE/projects/P2Linux/build/P2Linux; "
            "echo ELF_EXIT_$?")
        time.sleep(2.0)
        vd.mark("linux_terminal")
        pool = dump("linux_terminal")
        print("terminal pool", [t for t, _ in pool][:30], flush=True)
        check("linux_terminal_open",
              has("终端", pool) or has("运行中", pool)
              or has("会话", pool),
              str([t for t, _ in pool][:20]))
    finally:
        vd.adb_shell("rm -rf /sdcard/AsterIDE/projects/P2Linux")
        print("cleanup done: P2Linux removed", flush=True)
    print("RESULTS", acc.RESULTS, flush=True)


vd.SCENARIOS["payload"] = scenario_payload
vd.FRAME_MARKS["payload"] = ["linux_terminal"]
if __name__ == "__main__":
    import sys
    sys.argv = [sys.argv[0], "payload"]
    vd.sh("adb", "push", os.path.expanduser(
        "~/phone-verify-inbox/scrcpy-server.jar"),
        "/data/local/tmp/scrcpy-server.jar")
    vd.main()
    vd.sh("adb", "shell", "rm -f /data/local/tmp/scrcpy-server.jar")
