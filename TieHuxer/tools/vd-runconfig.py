#!/usr/bin/env python3
# Run-config pluginization verify (2026-12-19): each project type
# shows only its manager-declared configs (android 4 / linux 2 /
# web 1), top-bar title follows the type, Linux 调试构建运行 builds
# then executes in the terminal page, web 调试运行 builds then
# previews. Own RunCfg* projects only; cleaned up. Virtual display.
import importlib.util
import os
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
spec = importlib.util.spec_from_file_location(
    "vd_p2accept", os.path.join(HERE, "vd-p2accept.py"))
p2 = importlib.util.module_from_spec(spec)
spec.loader.exec_module(p2)
vd = p2.vd
check, has, dump = p2.check, p2.has, p2.dump

ANDROID = ["调试打包运行", "正式打包运行", "更新到设计器", "还原异常信息"]
LINUX = ["调试构建运行", "构建二进制文件"]
WEB = ["调试运行"]
ALL = ANDROID + LINUX + WEB


def dump_retry(label, tries=8):
    pool = []
    for _ in range(tries):
        pool = dump(label)
        if pool:
            return pool
        time.sleep(1.0)
    return pool


def make(name, template, ptype, entry):
    p2.make_project(name, entry, "com.example.runcfg", template)
    vd.adb_shell(
        f"printf 'project_type={ptype}\\n' >> "
        f"/sdcard/AsterIDE/projects/{name}/project.meta")


def open_sheet(name, label):
    pool = p2.open_editor(name)
    texts = [t for t, _ in pool]
    print(label, "editor texts", texts[:20], flush=True)
    vd.tap_text("运行配置", 1.8, fallback=(180, 25))
    return dump_retry(label + "_sheet")


def check_sheet(label, pool, expected):
    texts = [t.replace("✓ ", "") for t, _ in pool]
    present = [t for t in ALL if t in texts]
    check(label + "_sheet_exact", present == expected,
          f"present={present} expected={expected}")
    check(label + "_current_marked",
          any(t.startswith("✓ ") for t, _ in pool),
          str([t for t, _ in pool if "✓" in t]))


def scenario():
    vd.adb_shell("logcat -c")
    make("RunCfgLinux", "tieapp_linux", "tiecode.linux", [
        "类 启动类", "    方法 启动方法()",
        "        控制台.输出([[你好，结绳！]])",
        "    结束 方法", "结束 类"])
    make("RunCfgWeb", "tieapp_web", "tiecode.web", [
        "类 启动页 : 网页", "",
        '    @布局配置([[根布局=真,布局方向="横向"]])',
        "    变量 弹性布局1 : 弹性布局",
        '    @布局配置([[父布局=弹性布局1,内容="测试"]])',
        "    变量 按钮1 : 按钮", "",
        "    事件 启动页:创建完毕()", "", "    结束 事件", "",
        "结束 类"])
    make("RunCfgAndroid", "tieapp_old_default", "tiecode.android", [
        "类 启动窗口 : 窗口", "    事件 启动窗口:创建完毕()",
        "        弹出提示([[你好，结绳！]])",
        "    结束 事件", "结束 类"])
    try:
        # Linux: sheet = 2, title default 调试构建运行, run executes
        # in terminal page.
        pool = open_sheet("RunCfgLinux", "linux")
        check_sheet("linux", pool, LINUX)
        vd.tap_text("取消", 1.2, fallback=(205, 830))
        pool = dump_retry("linux_editor2")
        check("linux_title", has("调试构建运行", pool),
              str([t for t, _ in pool][:15]))
        vd.tap_text("运行", 1.5, fallback=(253, 25))
        ok = p2.wait_probe("run_config terminal_exec", 120)
        check("linux_terminal_exec_probe", ok,
              p2.probe_log()[-800:])
        time.sleep(3.0)
        pool = dump_retry("linux_terminal")
        vd.mark("linux_terminal")
        check("linux_terminal_page",
              has("终端", pool) or "terminal_command" in p2.probe_log(),
              str([t for t, _ in pool][:20]))
        p2.key(4)  # back to editor
        time.sleep(1.0)
        p2.key(4)  # back home
        time.sleep(1.0)

        # Web: sheet = 1, run previews.
        pool = open_sheet("RunCfgWeb", "web")
        check_sheet("web", pool, WEB)
        vd.tap_text("调试运行", 1.5, fallback=(205, 700))
        deadline = time.time() + 120
        pool = []
        while time.time() < deadline:
            pool = dump_retry("web_preview", 2)
            if has("测试", pool):
                break
            time.sleep(3.0)
        check("web_preview", has("测试", pool),
              str([t for t, _ in pool][:20]) + p2.probe_log()[-400:])
        p2.key(4)
        time.sleep(1.0)
        p2.key(4)
        time.sleep(1.0)

        # Android: sheet = 4 (no linux/web leak), title android.
        pool = open_sheet("RunCfgAndroid", "android")
        check_sheet("android", pool, ANDROID)
        vd.tap_text("取消", 1.2, fallback=(205, 830))
        pool = dump_retry("android_editor2")
        check("android_title",
              has("调试打包运行", pool) or has("正式打包运行", pool),
              str([t for t, _ in pool][:15]))
    finally:
        for name in ("RunCfgLinux", "RunCfgWeb", "RunCfgAndroid"):
            vd.adb_shell(f"rm -rf /sdcard/AsterIDE/projects/{name}")
        vd.adb_shell("rm -f /sdcard/ui-vd.xml")
    print("RESULTS", p2.RESULTS, flush=True)


vd.SCENARIOS["runconfig"] = scenario
vd.FRAME_MARKS["runconfig"] = []
if __name__ == "__main__":
    sys.argv = [sys.argv[0], "runconfig"]
    vd.sh("adb", "push", os.path.expanduser(
        "~/phone-verify-inbox/scrcpy-server.jar"),
        "/data/local/tmp/scrcpy-server.jar")
    vd.main()
