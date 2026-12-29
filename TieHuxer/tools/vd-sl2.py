#!/usr/bin/env python3
# SweetLine 2.0 + highlight-completeness acceptance on virtual
# display (2026-12-19). Run inside Termux AFTER the APK under test
# is installed -- never installs. Only self-created SL2Verify /
# SL2Big projects touched; removed in finally. Main display unused.
#
# Per-line pixel judgement (user video: only first lines coloured):
# text rows are found by dark-pixel row projection in the editor
# crop, each row band's saturated-pixel count must clear a floor
# for every keyword line -- not a whole-crop saturation total.
import importlib.util
import os
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
spec = importlib.util.spec_from_file_location(
    "vd_p2accept", os.path.join(HERE, "vd-p2accept.py"))
p2 = importlib.util.module_from_spec(spec)
spec.loader.exec_module(p2)
vd = p2.vd
check, has, dump = p2.check, p2.has, p2.dump

# Web-template entry (the video file) + emoji/long-text/TODO lines.
ENTRY = [
    "类 启动页 : 网页",
    "",
    "    @布局配置([[根布局=真,布局方向=\"横向\"]])",
    "    变量 弹性布局1 : 弹性布局",
    "    @布局配置([[父布局=弹性布局1,内容=\"测试\"]])",
    "    变量 按钮1 : 按钮",
    "    @布局配置([[父布局=弹性布局1,内容=\"测试2\"]])",
    "    变量 按钮2 : 按钮",
    "    变量 表情 : 文本型 = \"你好😀世界\" // TODO 表情",
    "    事件 启动页:创建完毕()",
    "        弹出提示([[你好，结绳！这是一条比较长的长文本]])",
    "    结束 事件",
    "结束 类",
] + [f"变量 滚动{i} : 整数型 = {i}" for i in range(40)]
# 0-based lines that must carry colour (blank lines excluded).
COLOURED = [0, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12]


def frame_png(mark_name):
    time.sleep(0.8)
    png = os.path.join(vd.OUT, mark_name + ".png")
    return png if vd.extract_frame(mark_name, png) else None


def line_saturation(png):
    """[(y0,y1,saturated)] per text row in the editor crop."""
    # Crop below top bar+tabs, right of the gutter.
    crop = "920:1500:160:300"
    raw = subprocess.run(
        ["ffmpeg", "-v", "error", "-i", png, "-vf",
         f"crop={crop},format=rgb24", "-f", "rawvideo", "-"],
        capture_output=True).stdout
    w, h = 920, 1500
    if len(raw) < w * h * 3:
        return []
    rows = []
    for y in range(h):
        dark = sat = 0
        base = y * w * 3
        for x in range(0, w, 2):
            i = base + x * 3
            r, g, b = raw[i], raw[i + 1], raw[i + 2]
            if r < 110 and g < 110 and b < 110:
                dark += 1
            if max(r, g, b) - min(r, g, b) > 60:
                sat += 1
        rows.append((dark, sat))
    bands = []
    y = 0
    while y < h:
        if rows[y][0] + rows[y][1] > 3:
            y0 = y
            sat = 0
            while y < h and (rows[y][0] + rows[y][1] > 0 or y - y0 < 8):
                sat += rows[y][1]
                y += 1
                if y < h and rows[y][0] + rows[y][1] == 0 and \
                        y + 6 < h and all(
                            rows[y + k][0] + rows[y + k][1] == 0
                            for k in range(6)):
                    break
            bands.append((y0 + 300, y + 300, sat))
        else:
            y += 1
    # Drop the symbol-bar / panel rows far below the code block:
    # keep bands until the first gap > 140px after band 0.
    out = []
    for band in bands:
        if out and band[0] - out[-1][1] > 140:
            break
        out.append(band)
    return out


def scenario_sl2():
    p2.make_project("SL2Verify", ENTRY, "com.inanib.sl2verify",
                    template="tieapp_web")
    try:
        pool = p2.open_editor("SL2Verify")
        check("editor_open", has("初始代码.t", pool),
              str([t for t, _ in pool][:20]))
        time.sleep(6.0)  # highlight kicks at 400ms + 1500ms
        vd.mark("sl2_open")
        png = frame_png("sl2_open")
        bands = line_saturation(png) if png else []
        print("line bands", bands, flush=True)
        # Every visible text band must carry colour, including the
        # deepest visible line (the video bug coloured only the
        # first ~4). Lines below the fold produce no band.
        detail = [f"band{i}:y{b[0]}sat={b[2]}"
                  for i, b in enumerate(bands)]
        ok = len(bands) >= 10 and all(b[2] >= 15 for b in bands)
        check("highlight_every_line", ok, " ".join(detail))

        # Scroll: fling up then back; colour must survive.
        vd.swipe(200, 600, 200, 250, 1.5)
        vd.mark("sl2_scroll")
        png = frame_png("sl2_scroll")
        bands = line_saturation(png) if png else []
        print("scroll bands", bands, flush=True)
        check("highlight_after_scroll",
              len(bands) >= 5 and
              sum(1 for b in bands[:12] if b[2] >= 15) >= 5,
              str([b[2] for b in bands[:12]]))
        vd.swipe(200, 250, 200, 700, 1.5)
        time.sleep(1.0)

        # Edit increment: tap into the code, type ASCII, colour
        # must survive the incremental patch path.
        vd.tap(200, 200, 1.0)
        p2.type_text("abc")
        time.sleep(1.5)
        vd.mark("sl2_edit")
        png = frame_png("sl2_edit")
        bands = line_saturation(png) if png else []
        print("edit bands", bands, flush=True)
        check("highlight_after_edit",
              len(bands) >= 8 and
              sum(1 for b in bands[:12] if b[2] >= 15) >= 8,
              str([b[2] for b in bands[:12]]))
        for _ in range(3):
            p2.key(67)  # DEL

        # Completion smoke: type a dot after an identifier-ish
        # word; a popup or at least no crash + editor alive.
        p2.type_text("x.")
        time.sleep(1.5)
        pool = dump("sl2_completion")
        check("completion_no_crash_editor_alive",
              has("初始代码.t", pool),
              str([t for t, _ in pool][:25]))
        p2.key(111)  # ESC
        for _ in range(2):
            p2.key(67)
    finally:
        vd.adb_shell("rm -rf /sdcard/AsterIDE/projects/SL2Verify")
        print("cleanup SL2Verify", flush=True)


def scenario_sl2big():
    p2.make_project("SL2Big", ENTRY, "com.inanib.sl2big")
    local = os.path.join(vd.OUT, "sl2-big.t")
    try:
        with open(local, "w", encoding="utf-8") as f:
            for i in range(1, 200001):
                f.write(f"变量 v{i}:整数型={i}\n")
        out = vd.sh("adb", "push", local,
                    "/sdcard/AsterIDE/projects/SL2Big/源代码/大文件.t")
        check("big_staged", out.returncode == 0, str(out.returncode))
        pool = p2.open_editor("SL2Big")
        vd.tap_text("文件树", 1.6, fallback=(21, 25))
        pool = dump("sl2_big_drawer")
        b = p2.bounds_of("大文件.t", pool)
        if not b:
            check("big_open", False, str([t for t, _ in pool][:30]))
            return
        t0 = time.time()
        vd.tap((b[0] + b[2]) / 2, (b[1] + b[3]) / 2, 0.1)
        opened = None
        while time.time() - t0 < 60:
            pool = dump("sl2_big_active")
            if has("大文件.t", pool) and not has("源代码", pool):
                opened = time.time() - t0
                break
            time.sleep(0.3)
        check("big_open", opened is not None, f"s={opened}")
        time.sleep(2.0)
        vd.mark("sl2_big_head")
        png = frame_png("sl2_big_head")
        bands = line_saturation(png) if png else []
        print("big head bands", bands[:6], flush=True)
        check("big_head_highlighted",
              len(bands) >= 5 and bands[0][2] >= 15,
              str([b[2] for b in bands[:6]]))
        # Jump to tail: repeated fast flings down, then colour
        # must appear at the tail (APPROXIMATE first frame).
        for _ in range(12):
            vd.swipe(200, 700, 200, 150, 0.25)
        time.sleep(2.5)
        vd.mark("sl2_big_tail")
        png = frame_png("sl2_big_tail")
        bands = line_saturation(png) if png else []
        print("big tail bands", bands[:8], flush=True)
        check("big_tail_highlighted",
              len(bands) >= 5 and
              sum(1 for b in bands[:8] if b[2] >= 15) >= 4,
              str([b[2] for b in bands[:8]]))
    finally:
        vd.adb_shell("rm -rf /sdcard/AsterIDE/projects/SL2Big")
        print("cleanup SL2Big", flush=True)


def scenario_sl2sdk():
    base = "/sdcard/AsterIDE/projects/SL2Plugin"
    vd.adb_shell(f"rm -rf {base}")
    vd.adb_shell(f"mkdir -p {base}/META-INF")
    vd.adb_shell(
        f"printf 'name=SL2Plugin\\ntemplate=tieapp_plugin\\n"
        f"project_type=tiehuxer.plugin\\nplugin_id=example.sl2\\n"
        f"plugin_name=SL2插件\\nauthor=作者\\nsdk_version=1\\n' "
        f"> {base}/project.meta")
    vd.adb_shell(
        f"printf '类 SL2插件\\n    方法 菜单动作()\\n"
        f"        诊断.上报信息([[你好]])\\n    结束 方法\\n结束 类\\n' "
        f"> {base}/main.t")
    vd.adb_shell(
        "printf '{\\\"id\\\":\\\"example.sl2\\\",\\\"name\\\":\\\"SL2插件\\\","
        "\\\"engine\\\":\\\"script\\\",\\\"versionCode\\\":1,"
        "\\\"versionName\\\":\\\"0.1\\\",\\\"minSupport\\\":3,"
        "\\\"sdkVersion\\\":1,\\\"main\\\":\\\"main.t\\\","
        "\\\"extension\\\":[{\\\"point\\\":\\\"domain.menu\\\","
        "\\\"class\\\":\\\"SL2插件\\\",\\\"ui\\\":{\\\"id\\\":\\\"a\\\","
        "\\\"title\\\":\\\"动作…\\\"}}],\\\"services\\\":"
        "[\\\"tiehuxer.host.diagnostics\\\"],\\\"settings\\\":[]}' "
        f"> {base}/META-INF/program.json")
    try:
        pool = p2.open_editor("SL2Plugin")
        check("plugin_editor_open", has("main.t", pool),
              str([t for t, _ in pool][:20]))
        time.sleep(1.5)
        ls = vd.adb_shell(f"ls {base}/绳包/插件SDK/ {base}/绳包/插件SDK/源代码/ "
                          f"{base}/绳包/插件SDK/文档/ {base}/绳包/插件SDK/示例/")
        print("sdk ls:", ls, flush=True)
        check("plugin_sdk_lib_on_disk",
              "lib.json" in ls and "宿主接口.t" in ls and
              "公开接口.md" in ls and "main.t" in ls, ls[:300])
        libs = vd.adb_shell(f"cat {base}/.tiecode/libs.txt")
        check("plugin_sdk_registered", "插件SDK" in libs, libs)
        probe = p2.probe_log()
        check("plugin_sdk_probe", "plugin_sdk_lib ok=1" in probe, "")
        vd.tap_text("文件树", 1.6, fallback=(21, 25))
        pool = dump("sl2_sdk_drawer")
        check("plugin_sdk_in_tree", has("插件SDK", pool),
              str([t for t, _ in pool][:40]))
        vd.mark("sl2_sdk")
        frame_png("sl2_sdk")
    finally:
        vd.adb_shell(f"rm -rf {base}")
        print("cleanup SL2Plugin", flush=True)

if __name__ == "__main__":
    vd.SCENARIOS["sl2"] = scenario_sl2
    vd.SCENARIOS["sl2big"] = scenario_sl2big
    vd.SCENARIOS["sl2sdk"] = scenario_sl2sdk
    vd.main()
    failed = [n for n, ok in p2.RESULTS if not ok]
    print("SL2_RESULTS", p2.RESULTS, flush=True)
    sys.exit(1 if failed else 0)


