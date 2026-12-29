#!/usr/bin/env python3
# Batch2 targeted re-verdict: dots menu/terminal (tap by desc),
# donate toast, immersive pixels via screencap debug, dark toggle
# by pixel mean. Self-created Batch2Fix removed afterwards.
import importlib.util
import os
import struct
import subprocess
import time

HERE = os.path.dirname(os.path.abspath(__file__))


def load(name, fname):
    spec = importlib.util.spec_from_file_location(
        name, os.path.join(HERE, fname))
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


b1 = load("vd_batch1", "vd-batch1.py")
p2, vd = b1.p2, b1.vd
check, has, dump = p2.check, p2.has, b1.dump
NAME = "Batch2Fix"


def capture(label):
    vd.adb_shell("rm -f /sdcard/vd-frame*.png")
    vd.adb_shell("screencap -a -p /sdcard/vd-frame.png")
    listing = vd.adb_shell("ls -l /sdcard/vd-frame*.png 2>/dev/null")
    print("SCREENCAP", label, listing.replace("\n", " | "), flush=True)
    for remote in listing.split():
        if not remote.endswith(".png"):
            continue
        local = os.path.join(vd.OUT, os.path.basename(remote))
        vd.sh("adb", "pull", remote, local)
        try:
            with open(local, "rb") as f:
                head = f.read(24)
            w = struct.unpack(">I", head[16:20])[0]
            h = struct.unpack(">I", head[20:24])[0]
        except Exception as exc:
            print("capture head fail", remote, exc, flush=True)
            continue
        print("CAPTURE_SIZE", remote, w, h, flush=True)
        if w == vd.W:
            raw = subprocess.run(
                ["ffmpeg", "-v", "error", "-i", local, "-vf",
                 "format=rgb24", "-f", "rawvideo", "-"],
                capture_output=True).stdout
            return raw, w
    return None, 0


def immersive(label):
    vd.mark(label)
    time.sleep(0.6)
    raw, w = capture(label)
    if raw is None:
        check(f"immersive_{label}", False, "no virtual frame")
        return None
    status = b1.band_mean(raw, w, 3, 18)
    topbar = b1.band_mean(raw, w, 32, 44)
    body = b1.band_mean(raw, w, 200, 700)
    print(f"IMMERSIVE {label} status={status} topbar={topbar} "
          f"body={body}", flush=True)
    check(f"immersive_{label}_status", abs(status - topbar) <= 8,
          f"status={status} topbar={topbar}")
    return body


def scenario():
    p2.make_project(NAME, b1.ENTRY, "com.inanib.batch2fix")
    toggled = False
    try:
        b1.goto_home()
        body0 = immersive("home_initial")
        dark0 = body0 is not None and body0 < 80
        print("initial_dark_by_pixels", dark0, body0, flush=True)
        vd.tap_text(NAME, 2.5, fallback=(104, 156))
        pool = dump("editor")
        check("editor_open", has("初始代码.t", pool), "")
        immersive("editor_light" if not dark0 else "editor_dark")
        # Dots menu by content-desc text.
        vd.tap_text("更多", 1.8, fallback=(390, 68))
        pool = dump("dots_menu")
        check("dots_menu", has("项目操作", pool) and has("小工具", pool),
              str([t for t, _ in pool][:25]))
        if has("项目操作", pool):
            vd.tap_text("项目操作", 1.6)
            pool = dump("dots_project_ops")
            check("dots_project_submenu",
                  has("备份项目", pool) and has("分享源码", pool)
                  and has("打开工程", pool),
                  str([t for t, _ in pool][:25]))
            vd.tap_text("项目操作", 1.2)
            vd.tap_text("小工具", 1.6)
            pool = dump("dots_tools")
            check("dots_tools_submenu",
                  has("颜色选择", pool) and has("路径选择", pool),
                  str([t for t, _ in pool][:25]))
            vd.tap(60, 450, 1.0)
            vd.tap_text("更多", 1.8, fallback=(390, 68))
        vd.tap_text("终端", 2.5)
        pool = dump("terminal")
        check("terminal_open", has("终端", pool),
              str([t for t, _ in pool][:25]))
        vd.mark("terminal")
        p2.key(4)
        time.sleep(1.0)
        # Donate wording: capture toast dumps repeatedly.
        b1.goto_home()
        vd.tap(28, 866, 1.8)
        pool = dump("center_menu")
        check("center_menu_items", has("捐赠通道", pool), "")
        vd.tap_text("捐赠通道", 0.4)
        seen = []
        for _ in range(6):
            pool = dump("donate_toast")
            seen += [t for t, _ in pool]
            if any("捐赠" in t and t != "捐赠通道" for t in seen):
                break
            time.sleep(0.4)
        check("donate_wording",
              any("捐赠需登录" in t or "登录" in t and "捐赠" in t
                  for t in seen),
              str(sorted(set(seen))[:30]))
        # Dark toggle by switch tap, verify by pixels, restore.
        b1.goto_home()
        vd.tap(173, 866, 1.6)
        pool = dump("settings")
        b = p2.bounds_of("夜间模式", pool)
        y = (b[1] + b[3]) / 2 if b else 255
        vd.tap(375, y, 1.8)
        toggled = True
        b1.goto_home()
        body1 = immersive("home_toggled")
        check("dark_toggle_pixels",
              body1 is not None and body0 is not None
              and abs(body1 - body0) > 60,
              f"before={body0} after={body1}")
        vd.tap(173, 866, 1.6)
        pool = dump("settings_restore")
        b = p2.bounds_of("夜间模式", pool)
        y = (b[1] + b[3]) / 2 if b else 255
        vd.tap(375, y, 1.8)
        toggled = False
        b1.goto_home()
        body2 = immersive("home_restored")
        check("theme_restored",
              body2 is not None and body0 is not None
              and abs(body2 - body0) <= 25,
              f"before={body0} restored={body2}")
    finally:
        if toggled:
            try:
                b1.goto_home()
                vd.tap(173, 866, 1.6)
                pool = dump("settings_emergency")
                b = p2.bounds_of("夜间模式", pool)
                y = (b[1] + b[3]) / 2 if b else 255
                vd.tap(375, y, 1.5)
            except Exception as exc:
                print("emergency theme restore failed", exc, flush=True)
        vd.adb_shell(f"rm -rf /sdcard/AsterIDE/projects/{NAME}")
        vd.adb_shell("am force-stop com.inanib.aster")
    print("RESULTS", p2.RESULTS, flush=True)


vd.SCENARIOS["batch2fix"] = scenario
vd.FRAME_MARKS["batch2fix"] = ["home_initial", "editor_light",
                               "editor_dark", "terminal",
                               "home_toggled", "home_restored"]
if __name__ == "__main__":
    import sys
    sys.argv = [sys.argv[0], "batch2fix"]
    vd.sh("adb", "push", os.path.expanduser(
        "~/phone-verify-inbox/scrcpy-server.jar"),
        "/data/local/tmp/scrcpy-server.jar")
    vd.main()
