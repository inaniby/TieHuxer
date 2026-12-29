#!/usr/bin/env python3
# Toast capture re-verify (old vs new probe, same build). Mirrors
# capture_toast/frame_rescan/scenario_p2toast2 in vd-p2accept.py;
# kept as a standalone runner so it can be dropped next to the
# on-device vd-verify.py/vd-p2accept.py without replacing them.
# Only self-created P2Verify project/package touched; cleaned up.
import importlib.util
import os
import re
import threading
import time
import xml.etree.ElementTree as ET

HERE = os.path.dirname(os.path.abspath(__file__))
spec = importlib.util.spec_from_file_location(
    "vd_p2accept", os.path.join(HERE, "vd-p2accept.py"))
acc = importlib.util.module_from_spec(spec)
spec.loader.exec_module(acc)
vd = acc.vd
check = acc.check
bounds_of = acc.bounds_of


def raw_texts():
    vd.adb_shell(
        f"uiautomator dump --display {vd.display_id} /sdcard/ui-vd.xml")
    try:
        root = ET.parse("/sdcard/ui-vd.xml").getroot()
    except Exception as e:
        print("raw dump parse fail", e, flush=True)
        return []
    out = []
    for node in root.iter("node"):
        t = node.get("text") or node.get("content-desc")
        if t:
            out.append((t, node.get("bounds")))
    # uiautomator intermittently returns the main-display tree
    # (observed 2026-12-17 relaunch phase); its bounds exceed the
    # 1080x2400 vd. Discard it instead of polling the wrong screen.
    for _t, b in out:
        m = re.match(r"\[(\d+),(\d+)\]\[(\d+),(\d+)\]", b or "")
        if m and (int(m.group(3)) > vd.W or int(m.group(4)) > vd.H):
            print("raw dump wrong display, discarded", flush=True)
            return []
    return out


TOAST_CROP = "420:240:330:1980"


def capture_toast(prefix, seconds=8.0, tap_allow=True):
    marks = []
    stop = threading.Event()

    def marker():
        i = 0
        while not stop.is_set():
            name = f"{prefix}_{i}"
            vd.mark(name)
            marks.append(name)
            i += 1
            stop.wait(0.4)

    th = threading.Thread(target=marker, daemon=True)
    th.start()
    seen = []
    found = False
    t_start = time.time()
    while time.time() - t_start < seconds:
        ensure_installer_on_vd()
        pool = raw_texts()
        seen += [t for t, _ in pool]
        if any(t.strip() == "你好，结绳！" for t, _ in pool):
            found = True
            print(f"toast text seen in {prefix} at "
                  f"+{time.time() - t_start:.2f}s", flush=True)
        if tap_allow:
            for label in ("仅在使用该应用时允许", "始终允许",
                          "允许", "Allow"):
                b = bounds_of(label, pool)
                if b:
                    print("permission tap", label, flush=True)
                    vd.tap((b[0] + b[2]) / 2, (b[1] + b[3]) / 2, 0.2)
                    break
        time.sleep(0.2)
    stop.set()
    th.join()
    time.sleep(2.5)
    vd.mark(prefix + "_base")
    marks.append(prefix + "_base")
    print(f"capture {prefix}: found_text={found} polls_seen="
          f"{sorted(set(seen))[:25]}", flush=True)
    return found, seen, marks


def frame_rescan(marks, skip=0):
    base_png = os.path.join(vd.OUT, marks[-1] + ".png")
    if not vd.extract_frame(marks[-1], base_png):
        print("frame_rescan: no baseline frame", flush=True)
        return False, None, None, None
    base = vd.pixel_stats(base_png, TOAST_CROP)
    base_mean = sum(base) / 3 if base else None
    best, best_mean, best_diff = None, None, None
    # Stride 2 (0.8 s): extract_frame re-decodes from the last
    # keyframe each time (~6 s/frame on device); a 2 s Toast is
    # still sampled at least twice.
    # Cap at 24 marks (9.6 s): dump polls can overshoot the
    # capture window and stamp far more marks than needed.
    for name in marks[skip:24:2]:
        png = os.path.join(vd.OUT, name + ".png")
        if not vd.extract_frame(name, png):
            continue
        stats = vd.pixel_stats(png, TOAST_CROP)
        if not stats:
            continue
        mean = sum(stats) / 3
        diff = vd.frame_diff(png, base_png, TOAST_CROP)
        print(f"frame {name} crop_mean={mean:.1f} "
              f"base={base_mean:.1f} crop_diff={diff}", flush=True)
        if best_mean is None or mean < best_mean:
            best, best_mean = name, mean
        if diff is not None and (best_diff is None
                                 or diff > best_diff):
            best_diff = diff
    # Measured on NX789J vd (2026-12-17): Toast pill drops the
    # crop mean 236.7 -> 220.4 (drop 16.3, sustained ~2.8 s);
    # static frames are identical (diff 0). Thresholds sit well
    # between: drop > 8 or mean-abs diff > 5.
    hit = (best_mean is not None and base_mean is not None
           and (best_mean < base_mean - 8
                or (best_diff is not None and best_diff > 5)))
    print(f"frame_rescan hit={hit} best={best} "
          f"best_mean={best_mean} base_mean={base_mean} "
          f"best_diff={best_diff}", flush=True)
    if best:
        import base64
        jpg = os.path.join(vd.OUT, best + ".jpg")
        vd.sh("ffmpeg", "-v", "error", "-y", "-i",
              os.path.join(vd.OUT, best + ".png"),
              "-vf", "scale=270:-1", "-q:v", "6", jpg)
        if os.path.exists(jpg):
            print("FRAME", best, "size", os.path.getsize(jpg),
                  flush=True)
            print("B64", best,
                  base64.b64encode(open(jpg, "rb").read()).decode(),
                  flush=True)
    return hit, best, best_mean, base_mean


def ensure_installer_on_vd():
    """System installer sometimes surfaces on the main display
    despite the host's launchDisplayId (observed 2026-12-18,
    fe4f4d5 payload round: prompt floated over Aura, probe could
    not read build completion). Move its task stack onto the
    virtual display instead of tapping on the main screen."""
    top = vd.adb_shell(
        "dumpsys activity activities | grep -m1 topResumedActivity")
    if "packageinstaller" not in top and "p2verify" not in top:
        return False
    dump_act = vd.adb_shell("dumpsys activity activities")
    task_id = None
    for line in dump_act.splitlines():
        if "packageinstaller" in line or "p2verify" in line:
            m = re.search(r"#(\d+)", line) or re.search(
                r"\bt(\d+)\b", line)
            if m:
                task_id = m.group(1)
                break
    print("installer on main, top:", top.strip(),
          "task:", task_id, flush=True)
    if task_id:
        out = vd.adb_shell(
            f"cmd activity display move-stack {task_id} "
            f"{vd.display_id}")
        print("move-stack:", out.strip(), flush=True)
        time.sleep(1.0)
        return True
    return False


def wait_build_fast(timeout_s=240):
    """Noribbon builds compile ProbeLog out and the installer
    prompt may cover the log panel, so UI text alone misses
    build completion. Ground truth: built APK in build dir."""
    deadline = time.time() + timeout_s
    last_size = -1
    while time.time() < deadline:
        ensure_installer_on_vd()
        pool = raw_texts()
        blob = "\n".join(t for t, _ in pool)
        if "构建失败" in blob:
            print("build failed in UI", flush=True)
            return False
        if "构建成功" in blob or "已了解该应用存在的风险" in blob:
            print("build done via UI", flush=True)
            return True
        ls = vd.adb_shell(
            "stat -c %s /sdcard/AsterIDE/projects/P2Verify/build/"
            "P2Verify.apk 2>/dev/null")
        try:
            size = int(ls.strip())
        except ValueError:
            size = -1
        if size > 0 and size == last_size:
            print("build done via apk size", size, flush=True)
            return True
        last_size = size
        time.sleep(2.0)
    print("BUILD_WAIT_TIMEOUT", flush=True)
    return False


def handle_install_fast(timeout_s=600):
    deadline = time.time() + timeout_s
    risk_tapped = False
    while time.time() < deadline:
        log = acc.probe_log()
        if "install_success" in log:
            return True
        if risk_tapped and "package:" in vd.adb_shell(
                "pm path com.inanib.p2verify"):
            print("install confirmed via pm path", flush=True)
            return True
        if "install_failed" in log:
            print("install failed in probe", flush=True)
            return False
        ensure_installer_on_vd()
        pool = raw_texts()
        cand = {}
        for t, b in pool:
            if t in ("已了解该应用存在的风险", "安装", "继续安装",
                     "Install", "允许", "Allow",
                     "仅在使用该应用时允许", "始终允许"):
                bb = bounds_of(t, [(t, b)])
                if bb and t not in cand:
                    cand[t] = ((bb[0] + bb[2]) / 2,
                               (bb[1] + bb[3]) / 2)
        print("install dump texts", [t for t, _ in pool][:25],
              flush=True)
        label = None
        if not risk_tapped and "已了解该应用存在的风险" in cand:
            label = "已了解该应用存在的风险"
            risk_tapped = True
        else:
            for want in ("安装", "继续安装", "Install", "允许",
                         "Allow", "仅在使用该应用时允许", "始终允许"):
                if want in cand:
                    label = want
                    break
        if label:
            print("install/permission prompt tap", label,
                  cand[label], flush=True)
            vd.mark("install_prompt")
            vd.tap(cand[label][0], cand[label][1], 0.3)
        time.sleep(0.5)
    return "install_success" in acc.probe_log()


def scenario_p2toast2():
    print("install op before:", vd.adb_shell(
        "appops get com.inanib.aster REQUEST_INSTALL_PACKAGES"))
    vd.adb_shell(
        "appops set com.inanib.aster REQUEST_INSTALL_PACKAGES allow")
    vd.adb_shell("pm uninstall com.inanib.p2verify >/dev/null 2>&1; true")
    # Clear any stale installer task on the main display so the
    # confirmation activity is created fresh with the host's
    # launchDisplayId instead of reusing the main-screen task.
    vd.adb_shell("am force-stop com.android.packageinstaller")
    acc.make_project("P2Verify", [
        "类 启动窗口 : 窗口",
        "    事件 启动窗口:创建完毕()",
        "        申请所有权限()",
        "        弹出提示([[你好，结绳！]])",
        "    结束 事件",
        "结束 类",
    ], "com.inanib.p2verify")
    try:
        acc.open_editor("P2Verify")
        vd.adb_shell("logcat -c")
        vd.tap_text("运行配置", 1.8, fallback=(140, 25))
        row = None
        for t, b in acc.texts():
            if t == "正式打包运行":
                bb = bounds_of(t, [(t, b)])
                if bb and bb[1] > 400:
                    row = bb
        print("formal row bounds", row, flush=True)
        if row:
            vd.tap((row[0] + row[2]) / 2, (row[1] + row[3]) / 2, 1.0)
        else:
            vd.tap_text("正式打包运行", 1.0, fallback=(205, 700))
        built = wait_build_fast(240)
        print("formal built", built, flush=True)
        ok_install = handle_install_fast(600) if built else False
        found, seen, tmarks = capture_toast("tinst", 8.0)
        print("built pkg path:",
              vd.adb_shell("pm path com.inanib.p2verify"))
        print("build dir:", vd.adb_shell(
            "ls -la /sdcard/AsterIDE/projects/P2Verify/build/"))
        check("formal_build_install", ok_install
              and "package:" in vd.adb_shell(
                  "pm path com.inanib.p2verify"))
        frame_hit, best, best_mean, base_mean = frame_rescan(tmarks)
        check("toast_install_flow", found or frame_hit,
              f"text={found} frame_hit={frame_hit} best={best} "
              f"best_mean={best_mean} base_mean={base_mean}")
        print("probe tail:", acc.probe_log()[-1500:], flush=True)
        print("perm state:", vd.adb_shell(
            "dumpsys package com.inanib.p2verify | "
            "grep -E 'permission|granted' | head -20"), flush=True)
        for perm in ("android.permission.ACCESS_FINE_LOCATION",
                     "android.permission.ACCESS_COARSE_LOCATION",
                     "android.permission.READ_EXTERNAL_STORAGE",
                     "android.permission.WRITE_EXTERNAL_STORAGE"):
            vd.adb_shell(f"pm grant com.inanib.p2verify {perm}")
        vd.adb_shell("am force-stop com.inanib.p2verify")
        time.sleep(1.0)
        print("pid after force-stop:",
              vd.adb_shell("pidof com.inanib.p2verify"), flush=True)
        out = vd.adb_shell(
            f"am start -W --display {vd.display_id} "
            "-n com.inanib.p2verify/.TieDirectActivity")
        print("old-probe launch", out, flush=True)
        time.sleep(9.5)
        pool = raw_texts()
        vd.mark("told_base")
        old_found = any(t.strip() == "你好，结绳！" for t, _ in pool)
        check("toast_old_probe_miss", not old_found,
              f"old single dump at +9.5s found={old_found} "
              f"texts={[t for t, _ in pool][:15]}")
        vd.adb_shell("am force-stop com.inanib.p2verify")
        time.sleep(1.0)
        print("pid after force-stop:",
              vd.adb_shell("pidof com.inanib.p2verify"), flush=True)
        vd.adb_shell("logcat -c")
        result = {}

        def _cap():
            result["r"] = capture_toast("trelaunch", 8.0)

        cap = threading.Thread(target=_cap)
        cap.start()
        time.sleep(0.5)
        out = vd.adb_shell(
            f"am start -W --display {vd.display_id} "
            "-n com.inanib.p2verify/.TieDirectActivity")
        print("new-probe launch", out, flush=True)
        cap.join()
        found2, seen2, tmarks2 = result["r"]
        frame_hit2, best2, best_mean2, base_mean2 = \
            frame_rescan(tmarks2, skip=3)
        check("toast_relaunch_new_probe", found2 or frame_hit2,
              f"text={found2} frame_hit={frame_hit2} best={best2} "
              f"best_mean={best_mean2} base_mean={base_mean2}")
        for line in vd.sh("adb", "logcat", "-d").stdout.splitlines():
            if "p2verify" in line and ("Toast" in line
                                       or "toast" in line):
                print("LOGCAT", line.strip()[:200], flush=True)
    finally:
        vd.adb_shell("am force-stop com.inanib.p2verify")
        vd.adb_shell("pm uninstall com.inanib.p2verify "
                     ">/dev/null 2>&1; true")
        vd.adb_shell("rm -rf /sdcard/AsterIDE/projects/P2Verify")
        print("cleanup done: p2verify uninstalled, project removed",
              flush=True)
    print("RESULTS", acc.RESULTS, flush=True)


vd.SCENARIOS["p2toast2"] = scenario_p2toast2
vd.FRAME_MARKS["p2toast2"] = ["tinst_base", "trelaunch_base"]

if __name__ == "__main__":
    vd.main()
