#!/usr/bin/env python3
# Log-per-project verdict (user 2026-12-19): two self-created Android
# projects LogProjA/LogProjB, each debug-builds + installs + launches
# with a distinct 调试输出 marker; markers must land in distinct
# app-<id>.log files (shared /sdcard/AsterIDE/logs or private
# debug-log) without mixing, and the 日志页 must show only the
# current project's marker after switching. Reuses vd-final.py
# (tap_row/wait_install) + vd-p2accept/vd-verify machinery.
# Only LogProjA/LogProjB + com.inanib.logproja/b touched; cleaned up.
import importlib.util
import os
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
spec = importlib.util.spec_from_file_location(
    "vd_final", os.path.join(HERE, "vd-final.py"))
fin = importlib.util.module_from_spec(spec)
spec.loader.exec_module(fin)
vd, p2 = fin.vd, fin.p2
check, has, bounds_of, dump = p2.check, p2.has, p2.bounds_of, p2.dump
dump_retry, tap_row, wait_install = (
    fin.dump_retry, fin.tap_row, fin.wait_install)

PROJECTS = [
    ("LogProjA", "com.inanib.logproja", "LOGMARK_A_1219"),
    ("LogProjB", "com.inanib.logprojb", "LOGMARK_B_1219"),
]
SHARED = "/sdcard/AsterIDE/logs"


def fnv_id(path):
    h = 14695981039346656037
    for c in path.rstrip("/").encode():
        h = ((h ^ c) * 1099511628211) & 0xFFFFFFFFFFFFFFFF
    return "p%016x" % h


def candidate_ids(name):
    return [fnv_id(f"/sdcard/AsterIDE/projects/{name}"),
            fnv_id(f"/storage/emulated/0/AsterIDE/projects/{name}")]


def shared_ls():
    return vd.adb_shell(f"ls -la {SHARED}/ 2>/dev/null")


def marker_files(marker):
    """Shared-dir files containing marker (names only)."""
    out = vd.adb_shell(
        f"grep -l {marker} {SHARED}/*.log 2>/dev/null")
    return [os.path.basename(x) for x in out.splitlines() if x.strip()]


def private_ls():
    return vd.adb_shell(
        "run-as com.inanib.aster ls -la files/debug-log/ 2>/dev/null")


def private_marker_files(marker):
    out = vd.adb_shell(
        f"run-as com.inanib.aster grep -l {marker} "
        "files/debug-log/*.log 2>/dev/null")
    return [os.path.basename(x) for x in out.splitlines() if x.strip()]


def wait_marker(marker, seconds, tap_allow):
    deadline = time.time() + seconds
    while time.time() < deadline:
        if marker_files(marker) or private_marker_files(marker):
            return True
        if tap_allow:
            pool = p2.raw_texts()
            for label in ("仅在使用该应用时允许", "始终允许",
                          "允许", "Allow"):
                b = bounds_of(label, pool)
                if b:
                    print("permission tap", label, b, flush=True)
                    vd.tap((b[0] + b[2]) / 2, (b[1] + b[3]) / 2, 0.3)
                    break
        time.sleep(2.0)
    return bool(marker_files(marker) or private_marker_files(marker))


def build_run(name, pkg, marker):
    vd.adb_shell(f"pm uninstall {pkg} >/dev/null 2>&1; true")
    p2.make_project(name, [
        "类 启动窗口 : 窗口",
        "    事件 启动窗口:创建完毕()",
        f"        调试操作.调试输出([[{marker}]])",
        "        弹出提示([[你好，结绳！]])",
        "    结束 事件",
        "结束 类",
    ], pkg)
    p2.open_editor(name)
    pool = dump_retry(f"editor_{name}")
    check(f"{name}_editor_open", has("初始代码.t", pool),
          str([t for t, _ in pool][:15]))
    vd.adb_shell("logcat -c")
    vd.tap_text("运行配置", 1.8, fallback=(140, 25))
    pool = dump_retry(f"runcfg_{name}")
    print(name, "runcfg nodes", [t for t, _ in pool][:25], flush=True)
    t0 = time.time()
    tap_row("调试打包运行", ymin=400, ymax=900, wait=1.0,
            fallback=(205, 700))
    built = False
    deadline = time.time() + 240
    while time.time() < deadline:
        ls = vd.adb_shell(
            f"ls -la /sdcard/AsterIDE/projects/{name}/build/ 2>/dev/null")
        if ".apk" in ls:
            built = True
            print(name, "apk ls:", ls, flush=True)
            break
        time.sleep(3.0)
    print(name, "built", built, "elapsed",
          round(time.time() - t0, 1), flush=True)
    ok_install = wait_install(pkg, 240) if built else False
    print(name, "install ok", ok_install, "elapsed",
          round(time.time() - t0, 1), flush=True)
    check(f"{name}_build_install",
          ok_install and "package:" in vd.adb_shell(f"pm path {pkg}"))
    if not ok_install:
        return False
    # Explicit launch on vd (install auto-launch may land elsewhere);
    # real path first: tap permission allow if it appears on vd.
    out = vd.adb_shell(
        f"am start -W --display {vd.display_id} "
        f"-n {pkg}/.TieDirectActivity")
    print(name, "launch", out, flush=True)
    time.sleep(3.0)
    print(name, "pid", vd.adb_shell(f"pidof {pkg}"), flush=True)
    got = wait_marker(marker, 45, tap_allow=True)
    print(name, "marker real-path", got, flush=True)
    if not got:
        for perm in (
                "android.permission.ACCESS_FINE_LOCATION",
                "android.permission.ACCESS_COARSE_LOCATION",
                "android.permission.READ_EXTERNAL_STORAGE",
                "android.permission.WRITE_EXTERNAL_STORAGE"):
            vd.adb_shell(f"pm grant {pkg} {perm}")
        vd.adb_shell(f"am force-stop {pkg}")
        vd.adb_shell("logcat -c")
        out = vd.adb_shell(
            f"am start -W --display {vd.display_id} "
            f"-n {pkg}/.TieDirectActivity")
        print(name, "relaunch pregranted", out, flush=True)
        time.sleep(3.0)
        got = wait_marker(marker, 60, tap_allow=False)
        print(name, "marker pregranted", got, flush=True)
    lc = vd.adb_shell(
        f"logcat -d | grep -E 'TieApp|{marker}|debug_log|"
        "TieHuxerProbe' | tail -30")
    print(name, "logcat:\n", lc[-3000:], flush=True)
    check(f"{name}_marker_persisted", got,
          f"shared={marker_files(marker)} "
          f"private={private_marker_files(marker)}")
    return got


def open_log_page(name):
    vd.launch("com.inanib.aster")
    time.sleep(4.0)
    pool = dump_retry(f"home_{name}")
    for _ in range(6):
        if has(name, pool):
            break
        vd.swipe(205, 750, 205, 350, 1.2)
        pool = dump_retry(f"home_{name}_scroll", tries=3)
    vd.tap_text(name, 2.2, fallback=(104, 156))
    pool = dump_retry(f"editor2_{name}")
    print(name, "editor2 nodes", [t for t, _ in pool][:15], flush=True)
    vd.tap(390, 25, 1.4)
    vd.tap_text("日志", 1.8, fallback=(330, 161))
    vd.tap_text("日志页签", 1.8, fallback=(205, 890))
    time.sleep(1.0)
    vd.mark(f"logpage_{name}")
    pool = dump_retry(f"logpage_{name}")
    blob = "\n".join(t for t, _ in pool)
    print(name, "logpage nodes",
          [t[:160] for t, _ in pool][:25], flush=True)
    return blob


def scenario():
    vd.adb_shell(
        "appops set com.inanib.aster REQUEST_INSTALL_PACKAGES allow")
    print("main_before_inner", vd.adb_shell(
        "dumpsys activity activities | grep -m1 topResumedActivity"),
        flush=True)
    print("shared logs before:\n", shared_ls(), flush=True)
    print("private logs before:\n", private_ls(), flush=True)
    for name, pkg, marker in PROJECTS:
        print(name, "candidate ids", candidate_ids(name), flush=True)
    try:
        for name, pkg, marker in PROJECTS:
            build_run(name, pkg, marker)
        # --- 1) distinct files, no mixing ---
        print("shared logs after:\n", shared_ls(), flush=True)
        print("private logs after:\n", private_ls(), flush=True)
        files = {}
        for name, pkg, marker in PROJECTS:
            s, p = marker_files(marker), private_marker_files(marker)
            files[name] = set(s) | set(p)
            print(name, marker, "shared", s, "private", p, flush=True)
            for f in sorted(files[name]):
                print(name, "grep", f, vd.adb_shell(
                    f"grep -h {marker} {SHARED}/{f} 2>/dev/null | head -3"),
                    flush=True)
        a_files, b_files = files["LogProjA"], files["LogProjB"]
        check("markers_distinct_app_id_files",
              bool(a_files) and bool(b_files)
              and a_files.isdisjoint(b_files)
              and all(f.startswith("app-p") and f.endswith(".log")
                      for f in a_files | b_files),
              f"A={sorted(a_files)} B={sorted(b_files)}")
        legacy = vd.adb_shell(
            f"grep -c 'LOGMARK_[AB]_1219' {SHARED}/app.log 2>/dev/null")
        print("legacy app.log marker count", legacy, flush=True)
        check("markers_not_in_legacy_app_log",
              legacy.strip() in ("0", ""), legacy)
        # token files per project (names only, never values)
        toks = vd.adb_shell(f"ls {SHARED}/token-*.txt 2>/dev/null")
        print("shared token files", toks, flush=True)
        # --- 2) log page per project ---
        blob_a = open_log_page("LogProjA")
        check("logpage_A_only_A",
              "LOGMARK_A_1219" in blob_a
              and "LOGMARK_B_1219" not in blob_a,
              blob_a[-600:])
        blob_b = open_log_page("LogProjB")
        check("logpage_B_only_B",
              "LOGMARK_B_1219" in blob_b
              and "LOGMARK_A_1219" not in blob_b,
              blob_b[-600:])
    finally:
        # --- 3) cleanup self-created only ---
        for name, pkg, marker in PROJECTS:
            vd.adb_shell(f"am force-stop {pkg}")
            vd.adb_shell(f"pm uninstall {pkg} >/dev/null 2>&1; true")
            vd.adb_shell(f"rm -rf /sdcard/AsterIDE/projects/{name}")
            for pid in candidate_ids(name):
                vd.adb_shell(
                    f"rm -f {SHARED}/app-{pid}.log "
                    f"{SHARED}/token-{pid}.txt")
                vd.adb_shell(
                    "run-as com.inanib.aster rm -f "
                    f"files/debug-log/app-{pid}.log "
                    f"files/debug-log/token-{pid}.txt 2>/dev/null; true")
        vd.adb_shell("rm -f /sdcard/ui-vd.xml")
        print("cleanup projects ls:", vd.adb_shell(
            "ls /sdcard/AsterIDE/projects/"), flush=True)
        print("cleanup shared logs:\n", shared_ls(), flush=True)
        print("cleanup pkgs:", vd.adb_shell(
            "pm path com.inanib.logproja; pm path com.inanib.logprojb; "
            "echo done"), flush=True)
    print("RESULTS", p2.RESULTS, flush=True)


vd.SCENARIOS["logfilter1219"] = scenario
vd.FRAME_MARKS["logfilter1219"] = ["logpage_LogProjA", "logpage_LogProjB"]

if __name__ == "__main__":
    sys.argv = [sys.argv[0], "logfilter1219"]
    vd.sh("adb", "push",
          os.path.expanduser("~/phone-verify-inbox/scrcpy-server.jar"),
          "/data/local/tmp/scrcpy-server.jar")
    vd.main()
