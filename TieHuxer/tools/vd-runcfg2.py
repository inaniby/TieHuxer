#!/usr/bin/env python3
# Isolated rerun: web/android run-config sheets. Short names +
# force-stop before open (vd-runconfig navigation flaws).
import importlib.util
import os
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
spec = importlib.util.spec_from_file_location(
    "vd_runconfig", os.path.join(HERE, "vd-runconfig.py"))
rc = importlib.util.module_from_spec(spec)
spec.loader.exec_module(rc)
vd, p2 = rc.vd, rc.p2
check, has = rc.check, rc.has


def open_fresh(name, label):
    vd.adb_shell("am force-stop com.inanib.aster")
    time.sleep(1.0)
    return rc.open_sheet(name, label)


def scenario():
    vd.adb_shell("logcat -c")
    rc.make("RCW", "tieapp_web", "tiecode.web", [
        "类 启动页 : 网页", "",
        '    @布局配置([[根布局=真,布局方向="横向"]])',
        "    变量 弹性布局1 : 弹性布局",
        '    @布局配置([[父布局=弹性布局1,内容="测试"]])',
        "    变量 按钮1 : 按钮",
        '    @布局配置([[父布局=弹性布局1,内容="测试2"]])',
        "    变量 按钮2 : 按钮", "",
        "    事件 启动页:创建完毕()", "", "    结束 事件", "",
        "结束 类"])
    rc.make("RCA", "tieapp_old_default", "tiecode.android", [
        "类 启动窗口 : 窗口", "    事件 启动窗口:创建完毕()",
        "        弹出提示([[你好，结绳！]])",
        "    结束 事件", "结束 类"])
    try:
        pool = open_fresh("RCW", "web2")
        rc.check_sheet("web2", pool, rc.WEB)
        vd.tap(205, 700, 1.5)  # sheet row; tap_text hits top-bar title
        deadline = time.time() + 90
        pool, html = [], ""
        while time.time() < deadline:
            html = vd.adb_shell(
                "ls /sdcard/AsterIDE/projects/RCW/build/index.html 2>&1")
            pool = rc.dump_retry("web2_preview", 2)
            if "No such" not in html and has("测试", pool):
                break
            time.sleep(3.0)
        texts = [t for t, _ in pool]
        check("web2_preview",
              "测试" in texts and "测试2" in texts
              and not any("启动页" in t for t in texts),
              str(texts[:20]) + " html=" + html)
        check("web2_index_html", "No such" not in html, html)

        pool = open_fresh("RCA", "android2")
        rc.check_sheet("android2", pool, rc.ANDROID)
        vd.tap_text("取消", 1.2, fallback=(205, 830))
        pool = rc.dump_retry("android2_editor")
        check("android2_title",
              has("调试打包运行", pool) or has("正式打包运行", pool),
              str([t for t, _ in pool][:15]))
    finally:
        for name in ("RCW", "RCA"):
            vd.adb_shell(f"rm -rf /sdcard/AsterIDE/projects/{name}")
        vd.adb_shell("rm -f /sdcard/ui-vd.xml")
    print("RESULTS", p2.RESULTS, flush=True)


vd.SCENARIOS["runcfg2"] = scenario
vd.FRAME_MARKS["runcfg2"] = []
if __name__ == "__main__":
    sys.argv = [sys.argv[0], "runcfg2"]
    vd.sh("adb", "push", os.path.expanduser(
        "~/phone-verify-inbox/scrcpy-server.jar"),
        "/data/local/tmp/scrcpy-server.jar")
    vd.main()
