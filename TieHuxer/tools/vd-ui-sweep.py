#!/usr/bin/env python3
# Full-UI regression sweep (2026-12-18): every page/dialog/menu on the
# virtual display, frame + uiautomator bounds per mark. Prefix via
# SWEEP_PREFIX env (before/after). Only self-created UISweepA project
# is touched; cleaned up at the end. Main display untouched.
import importlib.util
import os
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
spec = importlib.util.spec_from_file_location(
    "vd_verify", os.path.join(HERE, "vd-verify.py"))
vd = importlib.util.module_from_spec(spec)
spec.loader.exec_module(vd)

PREFIX = os.environ.get("SWEEP_PREFIX", "sweep")
MARKS = []


def markd(name):
    full = f"{PREFIX}_{name}"
    MARKS.append(full)
    vd.mark(full)
    vd.dump_texts(full)


def back(wait=1.2):
    vd.adb_shell(f"input -d {vd.display_id} keyevent 4")
    time.sleep(wait)


def tap_label(text, wait=1.4, fallback=None):
    return vd.tap_text(text, wait, fallback=fallback)


def make_project():
    base = "/sdcard/AsterIDE/projects/UISweepA"
    vd.adb_shell(f"rm -rf {base}")
    vd.adb_shell(f"mkdir -p {base}/源代码 {base}/绳包")
    vd.adb_shell(
        f"printf 'name=UISweepA\\ntemplate=tieapp_new_default\\n"
        f"app_name=UISweepA\\npackage_name=uisweep.a\\n' > {base}/project.meta")
    vd.adb_shell(
        f"printf '类 启动窗口 : 窗口\\n    事件 启动窗口:创建完毕()\\n"
        f"        弹出提示([[你好，结绳！]])\\n    结束 事件\\n结束 类\\n' "
        f"> {base}/源代码/初始代码.t")
    vd.adb_shell(
        f"printf '类 第二页\\n    方法 测试()\\n    结束 方法\\n结束 类\\n' "
        f"> {base}/源代码/第二页.t")


def scenario_sweep():
    make_project()
    vd.launch("com.inanib.aster")
    time.sleep(3.6)
    markd("home")
    # FAB 选择方式 sheet -> 创建工程 -> 类型下拉 -> 模板 -> 回主页
    vd.tap(351, 838, 1.4); markd("fab_sheet")
    tap_label("创建工程", 1.6, fallback=(205, 664)); markd("create")
    tap_label("工程类型", 1.4, fallback=(250, 169)); markd("type_dropdown")
    vd.tap(380, 600, 1.0)  # 点外关闭下拉
    tap_label("选择模板", 1.6, fallback=(360, 250)); markd("templates")
    back(1.2); markd("create_back")
    vd.tap(30, 22, 1.4); markd("home2")  # ‹项目
    # 中央菜单 / 搜索
    vd.tap(28, 866, 1.6); markd("center_menu")
    vd.tap(25, 886, 1.2)
    vd.tap(205, 81, 1.4); markd("search")
    vd.tap(30, 22, 1.2)
    # 项目长按菜单 -> 重命名弹窗 -> 删除确认
    pos = vd.find_text(vd.ui_dump(), "UISweepA") or (104, 156)
    vd.long_press(pos[0], pos[1], 1.4); markd("longpress")
    tap_label("重命名", 1.4); markd("rename_sheet")
    tap_label("取消", 1.2, fallback=(205, 860))
    pos = vd.find_text(vd.ui_dump(), "UISweepA") or (104, 156)
    vd.long_press(pos[0], pos[1], 1.4)
    tap_label("删除", 1.4); markd("delete_confirm")
    tap_label("取消", 1.2, fallback=(205, 860))
    # 设置 + 主题/分列底部表 + 子页
    vd.tap(173, 866, 1.6); markd("settings")
    tap_label("软件主题", 1.4); markd("theme_sheet")
    tap_label("取消", 1.2, fallback=(205, 860))
    tap_label("项目展示分列数", 1.4); markd("columns_sheet")
    tap_label("取消", 1.2, fallback=(205, 860))
    tap_label("编辑器", 1.6, fallback=(205, 430)); markd("editor_settings")
    vd.tap(30, 22, 1.2)
    tap_label("软件相关", 1.6, fallback=(205, 490)); markd("about_settings")
    vd.tap(30, 22, 1.2)
    vd.tap(30, 22, 1.4); markd("home3")
    # 文档 / 插件 / 登录
    vd.tap(76, 866, 1.6); markd("docs")
    vd.tap(30, 22, 1.2)
    vd.tap(125, 866, 1.6); markd("plugins")
    vd.tap(30, 22, 1.2)
    vd.tap(222, 866, 1.6); markd("login")
    vd.tap(30, 22, 1.4)
    # 编辑器: 抽屉 / 文件树长按 / 新建文件弹窗 / 编辑菜单 / 三点 / 运行配置 / 日志面板
    pos = vd.find_text(vd.ui_dump(), "UISweepA") or (104, 156)
    vd.tap(pos[0], pos[1], 2.0); markd("editor")
    vd.tap(21, 25, 1.6); markd("drawer")
    pos = vd.find_text(vd.ui_dump(), "第二页.t")
    if pos:
        vd.long_press(pos[0], pos[1], 1.4)
    markd("tree_menu")
    tap_label("新建文件", 1.4); markd("new_file_sheet")
    tap_label("取消", 1.2, fallback=(205, 860))
    vd.tap(390, 450, 1.2)  # 关抽屉
    vd.tap(344, 25, 1.4); markd("edit_menu")
    vd.tap(390, 450, 1.0)
    vd.tap(390, 25, 1.4); markd("dots_menu")
    vd.tap(390, 450, 1.0)
    tap_label("调试打包运行", 1.4, fallback=(205, 25)); markd("run_config")
    tap_label("取消", 1.2, fallback=(205, 860))
    vd.tap(390, 25, 1.4)
    tap_label("日志", 1.6, fallback=(300, 380)); markd("log_sheet")
    back(1.2); markd("after_back")
    vd.adb_shell("rm -rf /sdcard/AsterIDE/projects/UISweepA")
    print("cleanup done", flush=True)
    extract_all()


def extract_all():
    # Own extraction: 270-wide jpgs + one labelled montage, no B64
    # flood. Frames land in ~/vd-verify/<prefix>_<name>.jpg.
    import subprocess
    time.sleep(1.0)
    jpgs = []
    for name in MARKS:
        png = os.path.join(vd.OUT, name + ".png")
        if vd.extract_frame(name, png):
            jpg = os.path.join(vd.OUT, name + ".jpg")
            vd.sh("ffmpeg", "-v", "error", "-y", "-i", png, "-vf",
                  "scale=270:-1", "-q:v", "6", jpg)
            jpgs.append(jpg)
            print("FRAME", name, os.path.getsize(jpg),
                  vd.pixel_stats(png), flush=True)
    if jpgs:
        # Montage in reading order, 6 per row, via ffmpeg tile.
        inputs = []
        for jpg in jpgs:
            inputs += ["-i", jpg]
        n = len(jpgs)
        cols = 6
        rows = (n + cols - 1) // cols
        filt = "".join(f"[{i}:v]scale=180:400[v{i}];" for i in range(n))
        filt += "".join(f"[v{i}]" for i in range(n))
        filt += f"xstack=inputs={n}:grid={cols}x{rows}"
        out = os.path.join(vd.OUT, f"{PREFIX}_montage.jpg")
        r = subprocess.run(["ffmpeg", "-v", "error", "-y"] + inputs +
                           ["-filter_complex", filt, "-q:v", "7", out],
                           capture_output=True, text=True)
        print("MONTAGE", out, os.path.getsize(out) if os.path.exists(out)
              else r.stderr[-300:], flush=True)


vd.SCENARIOS["sweep"] = scenario_sweep
vd.FRAME_MARKS["sweep"] = []

if __name__ == "__main__":
    sys.argv = [sys.argv[0], "sweep"]
    vd.main()
