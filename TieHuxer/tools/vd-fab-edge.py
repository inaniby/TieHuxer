#!/usr/bin/env python3
# Dark FAB disc edge fringe probe: scan ring 1-8px outside the red
# disc at every 5 degrees. Pink/gray fringe = G well above the dark
# surface (17) just outside the disc (AA against a light layer /
# shadow halo), which the cradle-band metric in vd-fab5 excluded.
import importlib.util, math, os, subprocess, sys, time
HERE = os.path.dirname(os.path.abspath(__file__))
for cand in (os.path.join(HERE, "vd-verify.py"),
             os.path.expanduser("~/phone-verify-inbox/vd-tools/vd-verify.py")):
    if os.path.exists(cand):
        spec = importlib.util.spec_from_file_location("vd_verify", cand)
        break
vd = importlib.util.module_from_spec(spec)
spec.loader.exec_module(vd)
W, H, S = 1080, 2400, vd.SCALE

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

def scenario():
    vd.launch("com.inanib.aster"); time.sleep(3.6)
    lum = home_lum("probe0")
    print("THEME initial_home_lum", lum, flush=True)
    orig_dark = lum is not None and lum < 80
    if not orig_dark:
        toggle_theme()
        print("THEME to_dark_lum", home_lum("probe1"), flush=True)
    vd.mark("dark_home"); time.sleep(0.6)
    if not orig_dark:
        toggle_theme()
        print("THEME restored_lum", home_lum("probe2"), flush=True)

def analyze():
    png = os.path.join(vd.OUT, "dark_home.png")
    if "dark_home" not in vd.marks or not vd.extract_frame("dark_home", png):
        print("PIX dark_home NO_FRAME"); return
    raw = subprocess.run(["ffmpeg", "-v", "error", "-i", png, "-vf",
        "format=rgb24", "-f", "rawvideo", "-"], capture_output=True).stdout
    def px(x, y):
        i = (int(y) * W + int(x)) * 3
        return tuple(raw[i:i + 3])
    pts = [(x, y) for y in range(2050, H) for x in range(750, W)
           if px(x, y)[0] > 180 and px(x, y)[1] < 80]
    xs = [p[0] for p in pts]; ys = [p[1] for p in pts]
    cx = (min(xs) + max(xs)) / 2; cy = (min(ys) + max(ys)) / 2
    r = (max(xs) - min(xs)) / 2
    print("PIX disc bbox x %d-%d y %d-%d center %.1f,%.1f r %.1fpx (%.1fdp)"
          % (min(xs), max(xs), min(ys), max(ys), cx, cy, r, r / S))
    for dr in (1, 2, 3, 4, 6, 8):
        ring = []
        for deg in range(0, 360, 5):
            a = math.radians(deg)
            ring.append(px(cx + (r + dr) * math.cos(a),
                           cy + (r + dr) * math.sin(a)))
        gs = sorted(p[1] for p in ring)
        lums = sorted(sum(p) / 3 for p in ring)
        pink = sum(1 for p in ring if p[1] > 25)
        print("PIX ring dr=%dpx G p50 %d p95 %d max %d pink(G>25) %d/72 "
              "lum p95 %.1f max %.1f"
              % (dr, gs[len(gs)//2], gs[int(len(gs)*.95)], gs[-1], pink,
                 lums[int(len(lums)*.95)], lums[-1]))
    for deg in range(0, 360, 30):
        a = math.radians(deg)
        vals = [px(cx + (r + dr) * math.cos(a), cy + (r + dr) * math.sin(a))
                for dr in (-3, 0, 1, 2, 3, 5, 8)]
        print("PIX angle", deg, vals)
    jpg = os.path.join(vd.OUT, "dark_home_crop.jpg")
    vd.sh("ffmpeg", "-v", "error", "-y", "-i", png, "-vf",
          "crop=360:360:720:2020,scale=360:-1", "-q:v", "5", jpg)

vd.SCENARIOS["fabedge"] = scenario
vd.FRAME_MARKS["fabedge"] = []
if __name__ == "__main__":
    sys.argv = [sys.argv[0], "fabedge"]
    vd.sh("adb", "push", os.path.expanduser(
        "~/phone-verify-inbox/scrcpy-server.jar"),
        "/data/local/tmp/scrcpy-server.jar")
    vd.main()
    analyze()
    vd.sh("adb", "shell", "rm -f /data/local/tmp/scrcpy-server.jar")
