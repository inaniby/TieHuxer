#!/usr/bin/env python3
# Build-error display (2026-12-20 user video): relative path,
# source excerpt + ^ caret, jump landing column. Same error shape
# as the user's: line 12 ends with a stray +, compiler reports
# 13:4 （结束 类）. Virtual display only; self-created
# ErrExcerpt1220 removed at end, theme restored.
import importlib.util, os, sys, time
HERE = os.path.dirname(os.path.abspath(__file__))
spec = importlib.util.spec_from_file_location(
    "vd_batch1220", os.path.join(HERE, "vd-batch1220.py"))
b = importlib.util.module_from_spec(spec); spec.loader.exec_module(b)
p2 = b.p2
vd = b.vd
ITEMS = {}
def item(n, ok, ev=""):
    ITEMS[n] = bool(ok); print(f"ITEM {n} {'PASS' if ok else 'FAIL'} {ev}", flush=True)
def sh(c): return vd.adb_shell(c)

ENTRY = [
    "@全局主题([[Blue]])",
    "类 启动窗口 : 窗口",
    "    事件 启动窗口:创建完毕()",
    "        申请所有权限()",
    "        弹出提示([[你好，结绳！]])",
    "    结束 事件",
    "",
    "    @主题配置.主题类型(主题类型.MD亮主题_暗色标题栏)",
    "    @主题配置.主题色([[#2196f3]])",
    "    @主题配置.强调色([[#2196f3]])",
    "    @主题配置.按钮背景色([[#2196f3]])",
    "    变量 蓝色主题 : 主题资源 = [[Blue]] +",
    "结束 类",
]

def sweep(tag):
    sh("logcat -c")
    b.open_project("ErrExcerpt1220")
    # Previous sweep's jump leaves the selection toolbar up; it
    # blocks the run-config tap (dark sweep 2026-12-20).
    pool = b.dump_valid("dismiss_selection", 3)
    if any(t == "选择文字" for t, _, _ in pool):
        b.tap_text("退出选择", pool, 1.2, exact=True,
                   fallback=(28, 27))
        pool = b.dump_valid("after_dismiss", 3)
        if any(t == "选择文字" for t, _, _ in pool):
            b.key(4, 1.0)
    b.tap_text("运行配置", None, 1.8, exact=False, fallback=(140, 25))
    pool = b.dump_valid("run_config")
    row = b.pos("调试打包运行", pool, exact=True, ymin=400)
    if row: vd.tap(row[0], row[1], 1.0)
    else: b.tap_text("调试打包运行", pool, 1.0, exact=True, fallback=(205, 650))
    b.wait_build(300); time.sleep(1.5)
    pool = b.dump_valid("build_panel")
    texts = [t for t, _, _ in pool]
    print(tag, "panel texts", texts[-30:], flush=True)
    item(f"{tag}_relative_path",
         any("源代码/初始代码.t:13:4" in t for t in texts) and
         not any("/sdcard/AsterIDE" in t for t in texts),
         str([t for t in texts if "初始代码" in t]))
    item(f"{tag}_excerpt",
         any("13 | 结束 类" in t for t in texts),
         str([t for t in texts if "摘录" in t or "13 |" in t]))
    item(f"{tag}_caret",
         any(t == "错误位置标记" for t in texts), "")
    b.snap(f"err_{tag}_build")
    # Click the relative-path link -> editor landing probe.
    sh("logcat -c")
    err = [(t, bb) for t, bb, _ in pool
           if t.startswith("源代码/") and "初始代码.t:13:4" in t]
    print(tag, "err link bounds", err, flush=True)
    if err:
        bb = err[0][1]
        vd.tap(bb[0] + 60, (bb[1] + bb[3]) / 2, 2.0)
    pool = b.dump_valid("after_jump")
    probe = sh("logcat -d -s TieHuxerProbe:I | grep -E "
               "'log_link_jump|log_link_land' | tail -3")
    item(f"{tag}_jump_landing",
         "log_link_land line=13 col=4 utf16=3" in probe, probe)
    b.snap(f"err_{tag}_jump")

def main():
    apk = os.environ["ERR_APK"]
    sh("appops set com.inanib.aster REQUEST_INSTALL_PACKAGES allow")
    print("main_before", sh("dumpsys activity activities | grep -m1 topResumedActivity"), flush=True)
    b.try_screencap()
    if not b._screencap_ok:
        b.start_feeder(); time.sleep(2.0)
    try:
        vd.sh("adb", "push", apk, "/data/local/tmp/err1220.apk")
        out = sh("pm install -r /data/local/tmp/err1220.apk")
        item("install", "Success" in out, out)
        p2.make_project("ErrExcerpt1220", ENTRY, "com.inanib.errexcerpt1220")
        b.launch_home(); pool = b.bottom_nav("设置")
        init = [t for t, _, _ in pool if t in
                ("默认暗色主题", "默认亮色主题", "跟随系统")]
        print("initial theme", init, flush=True)
        b.set_theme("默认亮色主题"); sweep("light")
        b.set_theme("默认暗色主题"); sweep("dark")
        restore = {"默认亮色主题": "默认亮色主题",
                   "默认暗色主题": "默认暗色主题",
                   "跟随系统": "跟随系统（自有）"}.get(
                       init[0] if init else "", "默认亮色主题")
        b.set_theme(restore)
    finally:
        b._feeder["stop"] = True
        sh("rm -rf /sdcard/AsterIDE/Projects/ErrExcerpt1220 "
           "/sdcard/AsterIDE/projects/ErrExcerpt1220 /sdcard/ui-vd.xml")
        print("main_after", sh("dumpsys activity activities | grep -m1 topResumedActivity"), flush=True)
        print("SUMMARY", ITEMS, flush=True)

vd.SCENARIOS["err1220"] = main
vd.FRAME_MARKS["err1220"] = []
if __name__ == "__main__":
    os.environ["ERR_APK"] = sys.argv[2]
    sys.argv = [sys.argv[0], sys.argv[1]]
    vd.sh("adb", "push", os.path.expanduser("~/phone-verify-inbox/scrcpy-server.jar"),
          "/data/local/tmp/scrcpy-server.jar")
    vd.main()
    failed = [n for n, ok in ITEMS.items() if not ok]
    print("ERR1220_DONE failed=", failed, flush=True)
    sys.exit(1 if failed else 0)
