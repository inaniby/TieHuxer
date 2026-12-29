#!/usr/bin/env python3
# Immersive edge-to-edge audit: per page, sample top/bottom system-bar
# bands (row mean luminance profile) in dark + light. A non-immersive
# page shows a strip whose color mismatches the page background.
import importlib.util, os, subprocess, sys, time
HERE = os.path.dirname(os.path.abspath(__file__))
for cand in (os.path.join(HERE, "vd-verify.py"),
             os.path.expanduser("~/phone-verify-inbox/vd-tools/vd-verify.py")):
    if os.path.exists(cand):
        spec = importlib.util.spec_from_file_location("vd_verify", cand)
        break
vd = importlib.util.module_from_spec(spec)
spec.loader.exec_module(vd)
W, H, S = 1080, 2400, vd.SCALE
PAGES = []

def markd(name):
    vd.mark(name); PAGES.append(name); time.sleep(0.5)

def back(w=1.2):
    vd.adb_shell(f"input -d {vd.display_id} keyevent 4"); time.sleep(w)

def home_lum(tag):
    vd.mark(tag); time.sleep(0.4)
    png = os.path.join(vd.OUT, tag + ".png")
    if not vd.extract_frame(tag, png):
        return None
    raw = subprocess.run(["ffmpeg", "-v", "error", "-i", png, "-vf",
        "format=gray", "-f", "rawvideo", "-"], capture_output=True).stdout
    vals = raw[::27]
    return sum(vals) / len(vals) if vals else None

def toggle_theme():
    vd.tap(173, 866, 1.6); vd.tap(360, 238, 1.6); vd.tap(30, 22, 1.4)

def run_mode(mode):
    markd(f"{mode}_home")
    vd.tap(351, 838, 1.4); markd(f"{mode}_sheet")
    vd.tap(205, 664, 1.8); markd(f"{mode}_create")
    vd.tap(360, 250, 1.6); markd(f"{mode}_templates")
    vd.tap(30, 22, 1.2); vd.tap(30, 22, 1.4)
    vd.tap(28, 866, 1.6); markd(f"{mode}_center")
    vd.tap(25, 886, 1.2)
    vd.tap(173, 866, 1.6); markd(f"{mode}_settings")
    vd.tap(30, 22, 1.4)
    vd.tap(76, 866, 1.6); markd(f"{mode}_docs")
    vd.tap(30, 22, 1.2)
    vd.tap(125, 866, 1.6); markd(f"{mode}_plugins")
    vd.tap(30, 22, 1.4)
    pos = vd.find_text(vd.ui_dump(), "我的应用2") or (300, 170)
    vd.tap(pos[0], pos[1], 2.4); markd(f"{mode}_editor")
    vd.tap(21, 25, 1.6); markd(f"{mode}_drawer")
    back(1.2); back(1.4)

def scenario():
    vd.launch("com.inanib.aster"); time.sleep(3.6)
    lum = home_lum("probe0")
    print("THEME initial_home_lum", lum, flush=True)
    orig_dark = lum is not None and lum < 80
    if not orig_dark:
        toggle_theme(); print("THEME to_dark", home_lum("probe1"), flush=True)
    run_mode("dark")
    toggle_theme(); print("THEME to_light", home_lum("probe2"), flush=True)
    run_mode("light")
    if orig_dark:
        toggle_theme(); print("THEME restored_dark", home_lum("probe3"), flush=True)

def analyze():
    for name in PAGES:
        png = os.path.join(vd.OUT, name + ".png")
        if name not in vd.marks or not vd.extract_frame(name, png):
            print("PIX", name, "NO_FRAME"); continue
        raw = subprocess.run(["ffmpeg", "-v", "error", "-i", png, "-vf",
            "format=rgb24", "-f", "rawvideo", "-"], capture_output=True).stdout
        def px(x, y):
            i = (int(y) * W + int(x)) * 3
            return tuple(raw[i:i + 3])
        def row_lum(ydp):
            y = int(ydp * S)
            vals = [sum(px(x, y)) / 3 for x in range(0, W, 6)]
            vals.sort()
            return vals[len(vals) // 2]
        top = [round(row_lum(y)) for y in (1, 4, 8, 12, 16, 20, 24, 28, 34, 44)]
        bot = [round(row_lum(914 - y)) for y in (1, 4, 8, 12, 16, 20, 24, 28, 34, 44)]
        print("PIX", name, "top_lum", top, "bot_lum", bot,
              "bg_sample", px(20 * S, 100 * S))

vd.SCENARIOS["immersive"] = scenario
vd.FRAME_MARKS["immersive"] = []
if __name__ == "__main__":
    sys.argv = [sys.argv[0], "immersive"]
    vd.sh("adb", "push", os.path.expanduser(
        "~/phone-verify-inbox/scrcpy-server.jar"),
        "/data/local/tmp/scrcpy-server.jar")
    vd.main()
    analyze()
    vd.sh("adb", "shell", "rm -f /data/local/tmp/scrcpy-server.jar")
