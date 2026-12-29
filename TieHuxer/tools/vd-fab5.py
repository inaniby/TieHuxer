#!/usr/bin/env python3
# Five-item pixel re-verify 2026-12-18 (noribbon-3ccc7204):
# sheet centering, FAB/wave dark white edge, center-menu red icons +
# light card contrast, topbar left spacing, gear ring see-through.
# Light + dark, restores original theme. Main display untouched.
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
dumps = {}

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
    vd.mark(f"{mode}_home"); time.sleep(0.5)
    vd.tap(351, 838, 1.5)                      # FAB -> 选择方式
    vd.mark(f"{mode}_sheet"); time.sleep(0.5)
    root = vd.ui_dump()
    for t in ("创建工程", "打开文件夹", "克隆Git项目", "取消"):
        dumps[(mode, t)] = vd.find_text(root, t)
    back(1.2)
    vd.tap(28, 866, 1.6)                       # 功能 -> 中央菜单
    vd.mark(f"{mode}_center"); time.sleep(0.5)
    vd.tap(25, 886, 1.2)                       # compass close
    vd.tap(173, 866, 1.6)                      # 设置 (topbar)
    vd.mark(f"{mode}_settings"); time.sleep(0.5)
    vd.tap(30, 22, 1.4)

def scenario():
    vd.launch("com.inanib.aster"); time.sleep(3.6)
    lum = home_lum("probe0")
    print("THEME initial_home_lum", lum, flush=True)
    orig_dark = lum is not None and lum < 80
    if orig_dark:
        toggle_theme()
        print("THEME to_light_lum", home_lum("probe1"), flush=True)
    run_mode("light")
    toggle_theme()
    print("THEME to_dark_lum", home_lum("probe2"), flush=True)
    run_mode("dark")
    if not orig_dark:
        toggle_theme()
        print("THEME restored_lum", home_lum("probe3"), flush=True)
    print("DUMPS", dumps, flush=True)

def raw_of(png):
    return subprocess.run(["ffmpeg", "-v", "error", "-i", png, "-vf",
        "format=rgb24", "-f", "rawvideo", "-"], capture_output=True).stdout

def analyze():
    for mode in ("light", "dark"):
        for page in ("home", "sheet", "center", "settings"):
            name = f"{mode}_{page}"
            png = os.path.join(vd.OUT, name + ".png")
            if name not in vd.marks or not vd.extract_frame(name, png):
                print("PIX", name, "NO_FRAME"); continue
            raw = raw_of(png)
            def px(xdp, ydp):
                x, y = int(xdp * S), int(ydp * S)
                i = (y * W + x) * 3
                return tuple(raw[i:i + 3])
            def region(x1, y1, x2, y2):
                out = []
                for y in range(int(y1 * S), int(y2 * S), 2):
                    for x in range(int(x1 * S), int(x2 * S), 2):
                        i = (y * W + x) * 3
                        out.append(tuple(raw[i:i + 3]))
                return out
            if page == "sheet":
                for t in ("创建工程", "打开文件夹", "克隆Git项目"):
                    print("PIX", name, t, "center_dp", dumps.get((mode, t)))
            if page == "home":
                # wave/FAB edge: notch band, exclude red FAB disc
                band = [p for p in region(285, 795, 411, 885)
                        if not (p[0] > 120 and p[1] < 90)]
                lums = sorted(sum(p) / 3 for p in band)
                print("PIX", name, "wave_band lum p50 %.1f p95 %.1f p99 %.1f max %.1f"
                      % (lums[len(lums)//2], lums[int(len(lums)*.95)],
                         lums[int(len(lums)*.99)], lums[-1]))
                gear = region(158, 851, 188, 881)
                red = sum(1 for p in gear if p[0] > 180 and p[1] < 80)
                print("PIX", name, "gear center", px(173, 866),
                      "ring_inner", px(173, 859), "red_px", red)
            if page == "center":
                icons = region(150, 420, 260, 580) + region(60, 600, 170, 730) \
                    + region(150, 720, 260, 830)
                red = sum(1 for p in icons if p[0] > 180 and p[1] < 80)
                card = px(80, 500); backdrop = px(205, 200)
                print("PIX", name, "icon_red_px", red, "card", card,
                      "backdrop", backdrop,
                      "lum_diff %.1f" % abs(sum(card)/3 - sum(backdrop)/3))
            if page == "settings":
                # leftmost ink column in topbar band y 8..42dp
                ink = None
                for x in range(0, int(120 * S)):
                    col = [px(x / S, y) for y in range(10, 42, 2)]
                    hit = (any(sum(p)/3 < 120 for p in col) if mode == "light"
                           else any(sum(p)/3 > 140 for p in col))
                    if hit:
                        ink = x / S; break
                print("PIX", name, "topbar_left_ink_dp", ink)
            jpg = os.path.join(vd.OUT, name + ".jpg")
            vd.sh("ffmpeg", "-v", "error", "-y", "-i", png, "-vf",
                  "scale=270:-1", "-q:v", "6", jpg)

vd.SCENARIOS["fab5"] = scenario
vd.FRAME_MARKS["fab5"] = []
if __name__ == "__main__":
    sys.argv = [sys.argv[0], "fab5"]
    vd.sh("adb", "push", os.path.expanduser(
        "~/phone-verify-inbox/scrcpy-server.jar"),
        "/data/local/tmp/scrcpy-server.jar")
    vd.main()
    analyze()
