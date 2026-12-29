#!/usr/bin/env python3
# Pinch zoom verify: two scrcpy pointer ids spread apart over the
# panel terminal; probe terminal_pinch/terminal_font + status sp.
import importlib.util, os, struct, sys, time
HERE = os.path.dirname(os.path.abspath(__file__))
spec = importlib.util.spec_from_file_location("vd_terminal", os.path.join(HERE, "vd-terminal.py"))
# vd-terminal registers scenario on import via vd-runconfig chain
tm = importlib.util.module_from_spec(spec); spec.loader.exec_module(tm)
vd, rc, p2 = tm.vd, tm.rc, tm.p2
check, has = rc.check, rc.has

def touch_id(action, pid, x_dp, y_dp):
    x, y = int(x_dp * vd.SCALE), int(y_dp * vd.SCALE)
    msg = struct.pack(">BBQIIHHHII", 2, action, pid, x, y, vd.W, vd.H,
                      0xFFFF if action != 1 else 0, 0, 0)
    vd.control.sendall(msg)

def pinch(cx, cy, r0, r1):
    # Android MotionEvent actions: DOWN=0 UP=1 MOVE=2
    # POINTER_DOWN=5 POINTER_UP=6. Second finger MUST be
    # POINTER_DOWN: a second DOWN starts a new gesture and the
    # app never sees two pointers (pinch probe never fired).
    touch_id(0, 1, cx - r0, cy); time.sleep(0.15)
    touch_id(5, 2, cx + r0, cy); time.sleep(0.15)
    for i in range(1, 11):
        r = r0 + (r1 - r0) * i / 10
        touch_id(2, 1, cx - r, cy); touch_id(2, 2, cx + r, cy)
        time.sleep(0.05)
    touch_id(6, 1, cx - r1, cy); time.sleep(0.1)
    touch_id(1, 2, cx + r1, cy); time.sleep(1.0)

def scenario():
    vd.adb_shell("logcat -c")
    rc.make("PinchLinux", "tieapp_linux", "tiecode.linux", [
        "类 启动类", "    方法 启动方法()",
        "        控制台.输出([[你好，结绳！]])",
        "    结束 方法", "结束 类"])
    try:
        vd.launch("com.inanib.aster"); time.sleep(4.0)
        for _ in range(20):
            pool = rc.dump_retry("home", 2)
            if has("PinchLinux", pool): break
            time.sleep(1.0)
        vd.tap_text("PinchLinux", 2.0)
        rc.dump_retry("editor")
        vd.tap_text("运行", 1.5, fallback=(253, 25))
        check("run_new_session", p2.wait_probe("terminal_command_new_session runelf", 120), p2.probe_log()[-400:])
        time.sleep(3.0)
        # NOTE: BACK closes the bottom panel (logsheet=0, probe
        # 2026-12-19) -- pinch then lands on the editor. No BACK.
        pool = rc.dump_retry("term_panel")
        texts = [t for t, _ in pool]
        print("panel texts", texts[-15:], flush=True)
        # Pinch at the Terminal node's bounds center: with the IME up
        # the panel shifts, a fixed y lands on the keyboard instead.
        import re
        cx, cy = 205, 700
        for t, b in pool:
            if t.startswith("会话") or "sp" in t or t == "终端":
                print("bounds", t, b, flush=True)
            if t.startswith("会话") and b:
                m = re.match(r"\[(\d+),(\d+)\]\[(\d+),(\d+)\]", b)
                if m:
                    x1, y1, x2, y2 = map(int, m.groups())
                    cx = 205
                    cy = y2 / vd.SCALE + 70  # below tab row, in grid
        print("pinch center", cx, cy, flush=True)
        pinch(cx, cy, 30, 90)   # spread x3 -> font up (clamp 32)
        pool = rc.dump_retry("after_pinch_out")
        texts = [t for t, _ in pool]
        print("after pinch out", texts[-15:], flush=True)
        log = p2.probe_log()
        check("pinch_start_probe", "terminal_pinch start" in log, log[-600:])
        check("pinch_font_probe", "terminal_font size=" in log, log[-600:])
        vd.mark("after_pinch_out")
        pinch(cx, cy, 90, 30)   # close -> font down
        pool = rc.dump_retry("after_pinch_in")
        print("after pinch in", [t for t, _ in pool][-15:], flush=True)
        vd.mark("after_pinch_in")
    finally:
        vd.adb_shell("rm -rf /sdcard/AsterIDE/projects/PinchLinux")
        vd.adb_shell("rm -f /sdcard/ui-vd.xml")
    print("RESULTS", p2.RESULTS, flush=True)

vd.SCENARIOS["pinch"] = scenario
vd.FRAME_MARKS["pinch"] = ["after_pinch_out", "after_pinch_in"]
if __name__ == "__main__":
    sys.argv = [sys.argv[0], "pinch"]
    vd.sh("adb", "push", os.path.expanduser("~/phone-verify-inbox/scrcpy-server.jar"),
          "/data/local/tmp/scrcpy-server.jar")
    vd.main()
