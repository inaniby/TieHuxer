#!/usr/bin/env python3
# Dark-mode per-page pixel sweep, segmented (SEG=A|B|C env) so each
# virtual-display session stays short: a long session with the
# device dozing yields black frames and wrong-display ui dumps
# (observed 2026-12-18). Coordinate navigation; ui_dump only in
# segment C (tree rows). Pixel evidence per page: mean luminance,
# non-bg %, bright-text %, red count, plus region uniformity under
# overlays (Stack upper layer without Background painting opaque
# over the lower layer was the create-page bug,
# research/UI-CREATE-PAINT-FIX.md). Segment A makes the self-created
# project and switches to dark if needed; segment C restores light
# (the pre-sweep state) and cleans up. Main display untouched.
import importlib.util, os, subprocess, sys, time
HERE = os.path.dirname(os.path.abspath(__file__))
spec = importlib.util.spec_from_file_location(
    "vd_verify", os.path.join(HERE, "vd-verify.py"))
vd = importlib.util.module_from_spec(spec)
spec.loader.exec_module(vd)
W, H = 1080, 2400
SCALE = vd.SCALE
PROJ = "DarkProbeB"
SEG = os.environ.get("SEG", "A")

REGIONS = {
    "dark_sheet": ("above_sheet", 0, 120, 411, 540),
    "dark_center_menu": ("backdrop_top", 0, 60, 411, 320),
    "dark_type_dropdown": ("form_left", 0, 260, 100, 700),
    "dark_project_menu": ("home_far", 0, 500, 411, 760),
    "dark_drawer": ("scrim_right", 356, 100, 411, 800),
    "dark_tree_menu": ("editor_left", 0, 200, 120, 700),
    "dark_newfile_dialog": ("above_dialog", 0, 120, 411, 500),
    "dark_edit_menu": ("editor_left", 0, 200, 200, 700),
    "dark_dots_menu": ("editor_left", 0, 200, 200, 700),
    "dark_runconfig": ("above_sheet", 0, 120, 411, 500),
}

def raw_of(png):
    return subprocess.run(["ffmpeg", "-v", "error", "-i", png, "-vf",
        "format=rgb24", "-f", "rawvideo", "-"],
        capture_output=True).stdout

def stats(name):
    png = os.path.join(vd.OUT, name + ".png")
    if not vd.extract_frame(name, png):
        print("PIX", name, "NO_FRAME", flush=True)
        return None
    raw = raw_of(png)
    def px(x, y):
        i = (y * W + x) * 3
        return raw[i], raw[i + 1], raw[i + 2]
    bg = px(5, 1200)
    red = nonbg = bright = total = 0
    lum_sum = 0
    for y in range(0, H, 3):
        for x in range(0, W, 3):
            r, g, b = px(x, y)
            total += 1
            lum = (r + g + b) / 3
            lum_sum += lum
            if r > 200 and g < 80 and b < 80:
                red += 1
            if lum > 180:
                bright += 1
            if abs(r - bg[0]) + abs(g - bg[1]) + abs(b - bg[2]) > 60:
                nonbg += 1
    out = ("PIX %s bg %s mean_lum %.1f nonbg_pct %.2f bright_pct %.2f "
           "red %d" % (name, bg, lum_sum / total, 100 * nonbg / total,
                       100 * bright / total, red))
    if name in REGIONS:
        label, x1, y1, x2, y2 = REGIONS[name]
        vals = []
        for y in range(int(y1 * SCALE), int(y2 * SCALE), 4):
            for x in range(int(x1 * SCALE), int(x2 * SCALE), 4):
                r, g, b = px(x, y)
                vals.append((r + g + b) / 3)
        mean = sum(vals) / len(vals)
        var = sum((v - mean) ** 2 for v in vals) / len(vals)
        out += " region_%s mean %.1f std %.1f" % (label, mean, var ** 0.5)
    print(out, flush=True)
    jpg = os.path.join(vd.OUT, name + ".jpg")
    vd.sh("ffmpeg", "-v", "error", "-y", "-i", png, "-vf",
          "scale=270:-1", "-q:v", "6", jpg)
    return lum_sum / total

def markd(name):
    vd.mark(name)
    return stats(name)

def back(w=1.2):
    vd.adb_shell(f"input -d {vd.display_id} keyevent 4")
    time.sleep(w)

def long_press2(x, y, hold=1.4, wait=1.4):
    vd.touch(0, x, y)
    time.sleep(hold)
    vd.touch(1, x, y)
    time.sleep(wait)

def home_lum(tag):
    vd.mark(tag)
    png = os.path.join(vd.OUT, tag + ".png")
    if not vd.extract_frame(tag, png):
        return None
    raw = raw_of(png)
    vals = [raw[i] for i in range(0, len(raw) - 2, 27)]
    return sum(vals) / len(vals)

def toggle_theme():
    vd.tap(173, 866, 1.6)   # 设置
    vd.tap(360, 238, 1.6)   # 夜间模式 switch pill
    vd.tap(30, 22, 1.4)     # back home

def make_project():
    base = f"/sdcard/AsterIDE/projects/{PROJ}"
    vd.adb_shell(f"rm -rf {base}")
    vd.adb_shell(f"mkdir -p {base}/源代码 {base}/绳包")
    vd.adb_shell(f"printf 'name={PROJ}\\ntemplate=tieapp_new_default\\n"
                 f"app_name={PROJ}\\npackage_name=darkprobe.b\\n' "
                 f"> {base}/project.meta")
    vd.adb_shell(f"printf '类 启动窗口 : 窗口\\n    事件 启动窗口:创建完毕()\\n"
                 f"        弹出提示([[你好，结绳！]])\\n    结束 事件\\n结束 类\\n' "
                 f"> {base}/源代码/初始代码.t")

def seg_a():
    make_project()
    vd.launch("com.inanib.aster")
    time.sleep(3.6)
    lum = home_lum("probe_a")
    print("THEME segA_home_lum", lum, flush=True)
    if lum is not None and lum >= 80:
        toggle_theme()
        print("THEME segA_after_toggle_lum", home_lum("probe_a2"),
              flush=True)
    markd("dark_home")
    vd.tap(351, 838, 1.4)          # FAB
    markd("dark_sheet")
    vd.tap(205, 664, 1.8)          # 创建工程
    markd("dark_create")
    vd.tap(250, 169, 1.4)          # 工程类型 spinner
    markd("dark_type_dropdown")
    vd.tap(380, 600, 1.0)          # close dropdown
    vd.tap(360, 250, 1.6)          # 选择模板 button
    markd("dark_templates")
    vd.tap(30, 22, 1.2)
    vd.tap(30, 22, 1.2)

def seg_b():
    vd.launch("com.inanib.aster")
    time.sleep(3.6)
    print("THEME segB_home_lum", home_lum("probe_b"), flush=True)
    vd.tap(28, 866, 1.6)           # 功能 center menu
    markd("dark_center_menu")
    vd.tap(25, 886, 1.2)           # compass close
    vd.tap(173, 866, 1.6)          # 设置
    markd("dark_settings")
    vd.tap(30, 22, 1.4)
    vd.tap(76, 866, 1.6)           # 文档
    markd("dark_docs")
    vd.tap(30, 22, 1.2)
    vd.tap(125, 866, 1.6)          # 插件
    markd("dark_plugins")
    vd.tap(30, 22, 1.2)
    pos = vd.find_text(vd.ui_dump(), PROJ) or (104, 170)
    print("project_card_pos", pos, flush=True)
    long_press2(pos[0], pos[1])
    markd("dark_project_menu")
    vd.tap(390, 120, 1.0)

def seg_c():
    vd.launch("com.inanib.aster")
    time.sleep(3.6)
    print("THEME segC_home_lum", home_lum("probe_c"), flush=True)
    pos = vd.find_text(vd.ui_dump(), PROJ) or (104, 170)
    print("project_card_pos", pos, flush=True)
    vd.tap(pos[0], pos[1], 2.4)
    markd("dark_editor")
    vd.tap(21, 25, 1.6)            # hamburger drawer
    markd("dark_drawer")
    opened = False
    for label in ("源代码", PROJ, "初始代码.t"):
        tpos = vd.find_text(vd.ui_dump(), label)
        print("tree_row", label, tpos, flush=True)
        if not tpos:
            continue
        for x in (300, 200, tpos[0]):
            long_press2(x, tpos[1])
            root = vd.ui_dump()
            if vd.find_text(root, "新建文件") or \
                    vd.find_text(root, "打开文件"):
                print("tree_menu_open via", label, "x", x, flush=True)
                opened = True
                break
            print("tree_menu_miss via", label, "x", x, flush=True)
        if opened:
            break
    if opened:
        markd("dark_tree_menu")
        if vd.find_text(vd.ui_dump(), "新建文件"):
            vd.tap_text("新建文件", 1.6)
            markd("dark_newfile_dialog")
            vd.tap_text("取消", 1.2, fallback=(205, 850))
        else:
            vd.tap(390, 450, 1.0)
    else:
        print("TREE_MENU_UNJUDGED long-press never opened", flush=True)
    if vd.find_text(vd.ui_dump(), "结构"):
        vd.tap(390, 450, 1.2)      # close drawer via scrim
    markd("dark_editor2")
    vd.tap(348, 25, 1.4)           # 编辑 pencil menu
    markd("dark_edit_menu")
    vd.tap(100, 450, 1.0)
    vd.tap(390, 25, 1.4)           # 更多 dots menu
    markd("dark_dots_menu")
    vd.tap(100, 450, 1.0)
    vd.tap(180, 25, 1.4)           # 运行配置 sheet
    markd("dark_runconfig")
    vd.tap_text("取消", 1.2, fallback=(205, 850))
    back(1.4)
    # restore light (pre-sweep state) and clean up
    lum = home_lum("probe_c2")
    print("THEME segC_final_home_lum", lum, flush=True)
    if lum is not None and lum < 80:
        toggle_theme()
        print("THEME restored_home_lum", home_lum("probe_c3"),
              flush=True)
    vd.adb_shell(f"rm -rf /sdcard/AsterIDE/projects/{PROJ}")
    print("cleanup done", flush=True)

vd.SCENARIOS["darksweep"] = {"A": seg_a, "B": seg_b, "C": seg_c}[SEG]
vd.FRAME_MARKS["darksweep"] = []
if __name__ == "__main__":
    sys.argv = [sys.argv[0], "darksweep"]
    vd.sh("adb", "push", os.path.expanduser(
        "~/phone-verify-inbox/scrcpy-server.jar"),
        "/data/local/tmp/scrcpy-server.jar")
    vd.main()
