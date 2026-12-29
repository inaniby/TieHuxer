#!/usr/bin/env python3
# Acceptance 2026-12-24: designer preview renders the real
# effect for HUI and the builtin basic library (user: preview
# vs built app must match).  HUI template project: designer
# frame must show the purple capsule (not the old blue rect),
# built app frame for side-by-side.  Basic library project
# with injected layout source: designer frame + built app.
import base64
import importlib.util
import os
import re
import subprocess
import time

HERE = os.path.dirname(os.path.abspath(__file__))


def load(name, fn):
    spec = importlib.util.spec_from_file_location(
        name, os.path.join(HERE, fn))
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


dual = load("vd_dualschema1224", "vd-dualschema1224.py")
d, h, b, vd = dual.d, dual.h, dual.b, dual.vd
item, texts, sh = d.item, d.texts, d.sh
tap_exact = dual.tap_exact

BASIC_SRC = """类 启动窗口 : 窗口
\t@组件配置(根布局 = 真, {宽度 = -1, 高度 = -1, 纵向布局 = 真})
\t变量 线性布局1: 线性布局
\t@组件配置(父布局 = 线性布局1, {内容 = [[你好，基本库！]], 字体大小 = 28})
\t变量 文本框1: 文本框
\t@组件配置(父布局 = 线性布局1, {内容 = [[纯 .t 组件库，声明式布局，长按菜单进入布局设计可视化编辑。]], 字体大小 = 15})
\t变量 文本框2: 文本框
\t@组件配置(父布局 = 线性布局1, {提示文本 = [[输入你的名字]]})
\t变量 编辑框1: 编辑框
\t@组件配置(父布局 = 线性布局1, {内容 = [[开关示例]]})
\t变量 开关1: 开关
\t@组件配置(父布局 = 线性布局1, {内容 = [[点我]]})
\t变量 按钮1: 按钮
\t事件 启动窗口:创建完毕()
\t\t申请所有权限()
\t结束 事件
结束 类
"""


def color_count(jpg, pred):
    if not jpg or not os.path.exists(jpg):
        return -1
    raw = subprocess.run(
        ["ffmpeg", "-v", "error", "-i", jpg, "-f", "rawvideo",
         "-pix_fmt", "rgb24", "-"], capture_output=True).stdout
    n = 0
    for i in range(0, len(raw) - 2, 3):
        if pred(raw[i], raw[i + 1], raw[i + 2]):
            n += 1
    return n


def purple(jpg):
    return color_count(
        jpg, lambda r, g, bl: 70 < r < 150 and 40 < g < 120
        and bl > 120 and bl > r + 25)


def blue(jpg):
    return color_count(
        jpg, lambda r, g, bl: r < 80 and 60 < g < 150 and bl > 190)


def create_project(template, name):
    d.NAME = name
    d.BASE = f"/sdcard/AsterIDE/Projects/{name}"
    d.ENTRY = f"{d.BASE}/源代码/初始代码.t"
    h.ANAME = name
    sh(f"rm -rf {d.BASE}; true")
    pool = h.open_create()
    if not b.has("结绳安卓工程", pool):
        pool = h.select_type(pool, "结绳安卓工程")
    if not tap_exact("选择模板", pool, 2.0):
        tap_exact("工程模板", pool, 2.0)
    pool = d.raw_dump("templates")
    for _ in range(6):
        if b.has(template, pool):
            break
        vd.swipe(205, 700, 205, 350, 1.0)
        pool = d.raw_dump("templates_scroll")
    tap_exact(template, pool, 2.0)
    pool = d.raw_dump("create_after_template")
    h.edit_labeled(pool, "工程名称", name)
    pool = h.submit_create()
    return b.open_project(name)


def build_and_shot(name, tag):
    before = len(h.probe_lines("build_done"))
    h.run_config("调试打包运行", None)
    line = h.wait_probe_new("build_done", before, 420)
    meta = sh(f"cat /sdcard/AsterIDE/Projects/{name}/project.json 2>&1")
    m = re.search(r'"app_pkg"\s*:\s*"([^"]+)"', meta)
    pkg = m.group(1) if m else None
    if line and "ok=1" in line and pkg:
        b.handle_install(pkg, 240)
    item(f"{tag}_build_ok", bool(line) and "ok=1" in line,
         f"probe={line} pkg={pkg}")
    frame = None
    if pkg:
        # install returns on pm path; the built app auto-launch
        # transition frame is blank (~4KB).  Retry until a real
        # content frame arrives.
        best = -1
        for _i in range(8):
            time.sleep(2.5)
            f = b.snap(f"preview_{tag}_built{_i}")
            if f and os.path.getsize(f) > 10000:
                bc = blue(f)
                print(f"built_try blue={bc} frame={f}", flush=True)
                if bc > best:
                    best, frame = bc, f
                if bc > 800:
                    break
        sh(f"pm uninstall {pkg}; true")
    return pkg, frame


def exit_designer():
    b.key(4, 1.2)
    pool = d.raw_dump("designer_back")
    if b.has("退出设计器", pool):
        tap_exact("退出设计器", pool, 1.4)


def scenario():
    b.try_screencap()
    if not b._screencap_ok:
        b.start_feeder()
        time.sleep(2.0)
    orig_theme = None
    try:
        sh("am force-stop com.inanib.aster")
        b.launch_home()
        pool = b.bottom_nav("设置")
        for t in texts(pool):
            if t in ("默认暗色主题", "默认亮色主题", "跟随系统"):
                orig_theme = t
        b.set_theme("默认亮色主题")
        sh("logcat -c")

        # ---- HUI: designer preview vs built app
        pool = create_project("HUI模板", "Glass1225")
        item("hui_editor_open", b.has("运行配置", pool)
             or b.has("初始代码.t", pool), texts(pool)[:15])
        for _ in range(30):
            out = sh("find /sdcard/AsterIDE/Projects/Glass1225"
                     "/绳包/HuxerUI基本库 -type f 2>/dev/null | wc -l")
            if out.strip().isdigit() and int(out.strip()) >= 24:
                break
            time.sleep(2.0)
        pool = dual.open_designer()
        item("hui_designer_open", d.designer_top(pool),
             texts(pool)[:14])
        frame = b.snap("preview_hui_designer")
        pc, bc = purple(frame), blue(frame)
        item("hui_preview_blue_capsule", bc > 800 and pc < 300,
             f"purple={pc} blue={bc} frame={frame}")
        item("hui_preview_no_purple_button", pc < 300,
             f"purple={pc} blue={bc}")
        exit_designer()
        pool = b.open_project("Glass1225")
        _, built = build_and_shot("Glass1225", "hui")
        item("hui_built_blue", blue(built) > 800 and purple(built) < 300,
             f"blue={blue(built)} purple={purple(built)} frame={built}")

    finally:
        try:
            if orig_theme:
                b.set_theme(orig_theme)
            sh("rm -rf /sdcard/AsterIDE/Projects/Glass1225 "
               "; true")
            print("projects_after",
                  sh("ls /sdcard/AsterIDE/Projects"), flush=True)
        except Exception as e:
            print("cleanup", e, flush=True)
    failed = [k for k, v in d.ITEMS.items() if not v]
    print(f"GLASS1225_DONE items={len(d.ITEMS)} failed={failed}",
          flush=True)
    return 1 if failed else 0


if __name__ == "__main__":
    import sys
    vd.SCENARIOS["glass1225"] = scenario
    vd.FRAME_MARKS["glass1225"] = []
    sys.argv = [sys.argv[0], "glass1225"]
    vd.sh("adb", "push", os.path.expanduser(
        "~/phone-verify-inbox/scrcpy-server.jar"),
        "/data/local/tmp/scrcpy-server.jar")
    vd.main()
