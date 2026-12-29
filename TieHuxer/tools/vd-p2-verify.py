#!/usr/bin/env python3
# P2 line A verification: host-internal Aster compile -> install ->
# launch Toast, plus a broken-source diagnostics round. Runs inside
# Termux next to vd-verify.py (reuses its virtual-display machinery;
# main display untouched). Only self-created P2Verify* projects are
# touched; both projects and the built app are removed at the end.
import importlib.util
import os
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
spec = importlib.util.spec_from_file_location(
    "vd_verify", os.path.join(HERE, "vd-verify.py"))
vd = importlib.util.module_from_spec(spec)
spec.loader.exec_module(vd)

PKG = "com.inanib.p2verify"


def probe_log():
    return vd.sh("adb", "logcat", "-d", "-s", "TieHuxerProbe").stdout


def wait_probe(needle, timeout_s, label):
    deadline = time.time() + timeout_s
    while time.time() < deadline:
        log = probe_log()
        for line in log.splitlines():
            if needle in line:
                print("WAIT_OK", label, line.strip(), flush=True)
                return line
        time.sleep(2.0)
    print("WAIT_TIMEOUT", label, needle, flush=True)
    return None


def make_project(name, entry_lines, package):
    base = f"/sdcard/AsterIDE/projects/{name}"
    vd.adb_shell(f"rm -rf {base}")
    vd.adb_shell(f"mkdir -p {base}/源代码 {base}/绳包")
    vd.adb_shell(
        f"printf 'name={name}\\ntemplate=tieapp_old_default\\n"
        f"app_name={name}\\npackage_name={package}\\n' > {base}/project.meta")
    body = "\\n".join(entry_lines) + "\\n"
    vd.adb_shell(f"printf '{body}' > {base}/源代码/初始代码.t")
    print("project created", name, flush=True)


def open_project_and_run(name):
    vd.launch("com.inanib.aster")
    time.sleep(3.6)
    vd.markd(f"home_{name}")
    pos = vd.tap_text(name, 2.0, fallback=(104, 156))
    print("open project", name, pos, flush=True)
    time.sleep(1.0)
    vd.markd(f"editor_{name}")
    vd.adb_shell("logcat -c")
    vd.tap_text("运行", 1.0, fallback=(253, 25))
    print("run tapped", name, flush=True)


def scenario_p2build():
    # Pre-grant unknown-sources install for our own host so the grant
    # settings page does not take over the main display mid-test.
    print("install op before:", vd.adb_shell(
        "appops get com.inanib.aster REQUEST_INSTALL_PACKAGES"))
    vd.adb_shell(
        "appops set com.inanib.aster REQUEST_INSTALL_PACKAGES allow")
    vd.adb_shell(f"pm uninstall {PKG} >/dev/null 2>&1; true")

    make_project("P2Verify", [
        "类 启动窗口 : 窗口",
        "    事件 启动窗口:创建完毕()",
        "        申请所有权限()",
        "        弹出提示([[你好，结绳！]])",
        "    结束 事件",
        "结束 类",
    ], PKG)
    open_project_and_run("P2Verify")
    time.sleep(3.0)
    vd.markd("building_log")
    line = wait_probe("build_done", 300, "build_done")
    vd.markd("build_done_log")
    if line and "ok=1" in line:
        # System install confirmation on the virtual display.
        for _ in range(30):
            root = vd.ui_dump()
            pos = (vd.find_text(root, "安装") or vd.find_text(root, "继续安装")
                   or vd.find_text(root, "Install"))
            print("install prompt pos", pos, flush=True)
            if pos:
                vd.markd("install_prompt")
                vd.tap(pos[0], pos[1], 1.0)
                break
            if "install_success" in probe_log():
                break
            time.sleep(2.0)
        wait_probe("install_success", 120, "install_success")
        time.sleep(2.5)
        vd.markd("launched_toast")
        print("built pkg path:", vd.adb_shell(f"pm path {PKG}"))
        print("built apk ls:", vd.adb_shell(
            "ls -la /sdcard/AsterIDE/projects/P2Verify/build/"))
    else:
        print("BUILD FAILED, skipping install", flush=True)

    # Broken-source round: diagnostics must surface in the log sheet.
    make_project("P2VerifyBad", [
        "类 启动窗口 : 窗口",
        "    事件 启动窗口:创建完毕(",
        "        弹出提示([[你好，结绳！]])",
        "    结束 事件",
        "结束 类",
    ], "com.inanib.p2verifybad")
    open_project_and_run("P2VerifyBad")
    line = wait_probe("build_done", 300, "bad_build_done")
    time.sleep(1.0)
    vd.markd("bad_log")
    print("bad build line:", line, flush=True)

    # Cleanup: self-created projects + built app only.
    vd.adb_shell("rm -rf /sdcard/AsterIDE/projects/P2Verify "
                 "/sdcard/AsterIDE/projects/P2VerifyBad")
    vd.adb_shell(f"pm uninstall {PKG}")
    print("cleanup done", flush=True)


vd.SCENARIOS["p2build"] = scenario_p2build
vd.FRAME_MARKS["p2build"] = [
    "home_P2Verify", "editor_P2Verify", "building_log", "build_done_log",
    "install_prompt", "launched_toast", "bad_log",
]

if __name__ == "__main__":
    sys.argv = [sys.argv[0], "p2build"]
    vd.main()
