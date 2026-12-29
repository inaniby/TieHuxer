#!/usr/bin/env python3
# Title-row alignment (构建/日志 vs 日志等级) + Linux ten-file
# payload 92f5a1d (2026-12-20).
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
ERR = ["类 启动窗口 : 窗口", "    事件 启动窗口:创建完毕()",
       "        变量 计数 : 整数 = 1 +", "    结束 事件", "结束 类"]
LINUX_FILES = ("控制台.t", "文件操作.t", "时间操作.t", "工具类.t",
               "基本类型.t", "数据结构.t", "多线程.t", "系统操作.t",
               "网络操作.t", "动态库.t")

def centre(bb): return (bb[1] + bb[3]) / 2.0

def measure(tag, pool, title):
    # Panel title: exact text, left side, above bottom tabs.
    titles = [(t, bb) for t, bb, _ in pool
              if t == title and bb[0] < 80 and bb[1] < 800]
    levels = [(t, bb) for t, bb, _ in pool if t == "日志等级"]
    ok = bool(titles and levels)
    diff = abs(centre(titles[0][1]) - centre(levels[0][1])) if ok else -1
    item(f"{tag}_title_align", ok and diff <= 3.0,
         f"title={titles[:1]} level={levels[:1]} centre_diff_dp={diff:.1f}")
    b.snap(f"title_{tag}")

def sweep(tag):
    sh("logcat -c")
    b.open_project("Title1220")
    b.tap_text("运行配置", None, 1.8, exact=False, fallback=(140, 25))
    pool = b.dump_valid("run_config")
    row = b.pos("调试打包运行", pool, exact=True, ymin=400)
    if row: vd.tap(row[0], row[1], 1.0)
    else: b.tap_text("调试打包运行", pool, 1.0, exact=True, fallback=(205, 650))
    b.wait_build(300); time.sleep(1.5)
    pool = b.dump_valid("build_panel")
    measure(f"{tag}_build", pool, "构建")
    texts = [t for t, _, _ in pool]
    item(f"{tag}_json_error_location",
         any("aster: error:" in t and "初始代码.t:" in t
             for t in texts), str(texts[-25:]))
    # Click the located error line -> editor landing probe.
    sh("logcat -c")
    err = [(t, bb) for t, bb, _ in pool
           if t.startswith("/sdcard/") and "初始代码.t:" in t]
    if err:
        bb = err[0][1]
        vd.tap(bb[0] + 80, bb[3] - 8, 1.8)
    print(tag, "err link bounds", err, flush=True)
    pool = b.dump_valid("after_jump")
    probe = sh("logcat -d -s TieHuxerProbe:I | grep log_link_jump | tail -2")
    if "log_link_jump" not in probe:
        # Fallback: summary-row click jumps to first located error.
        summ = [(t, bb) for t, bb, _ in pool if "构建汇总" in t]
        print(tag, "summary fallback", summ, flush=True)
        if summ:
            bb = summ[0][1]
            vd.tap(bb[0] + 60, (bb[1] + bb[3]) / 2, 1.8)
            pool = b.dump_valid("after_summary_jump")
            probe = sh("logcat -d -s TieHuxerProbe:I | grep -E "
                       "'log_link_jump|log_summary' | tail -3")
    item(f"{tag}_error_click_jump", "log_link_jump" in probe, probe)
    b.snap(f"title_{tag}_jump")
    # Reopen panel for the log-tab measure.
    for _try in range(3):
        pool = b.dump_valid("panel_again")
        if any(t == "日志等级" for t, _, _ in pool):
            break
        b.tap_text("更多", pool, 1.2, exact=True)
        pool = b.dump_valid("dots")
        b.tap_text("面板", pool, 1.5, exact=False)
    b.tap_text("日志", pool, 1.5, exact=True)
    pool = b.dump_valid("log_panel")
    measure(f"{tag}_log", pool, "日志")
    # Plugin tab title row if present (no 日志等级 there by design).
    texts = [t for t, _, _ in pool]
    print(f"{tag} panel texts", texts[:25], flush=True)
    b.snap(f"title_{tag}_panel")

def linux_ten():
    entry = ["类 启动类", "    方法 启动方法()",
             "        控制台.输出([[你好，结绳！]])",
             "    结束 方法", "结束 类"]
    p2.make_project("LinuxTen1220", entry, "", template="tieapp_linux")
    b.launch_home(force=True)
    pool = b.open_project("LinuxTen1220")
    time.sleep(5.0)
    tree = sh("ls /sdcard/AsterIDE/projects/LinuxTen1220"
              "/绳包/Linux基本库/源代码/ 2>/dev/null")
    print("linux lib tree", tree, flush=True)
    item("linux_ten_files", all(f in tree for f in LINUX_FILES), tree)
    pool = b.dump_valid("linux_editor", 3)
    b.tap_text("运行", pool, 1.5, exact=True, fallback=(253, 25))
    out = []
    deadline = time.time() + 120
    while time.time() < deadline:
        pool = b.dump_valid("linux_run", 2)
        out = [t for t, _, _ in pool]
        if any("你好，结绳" in t and "控制台" not in t for t in out):
            break
        time.sleep(3.0)
    b.snap("title_linux_run")
    item("linux_build_run",
         any("你好，结绳" in t and "控制台" not in t for t in out),
         str(out[:15]))

def main():
    apk = os.environ["TITLE_APK"]
    sh("appops set com.inanib.aster REQUEST_INSTALL_PACKAGES allow")
    print("main_before", sh("dumpsys activity activities | grep -m1 topResumedActivity"), flush=True)
    b.try_screencap()
    if not b._screencap_ok:
        b.start_feeder(); time.sleep(2.0)
    try:
        vd.sh("adb", "push", apk, "/data/local/tmp/title1220.apk")
        out = sh("pm install -r /data/local/tmp/title1220.apk")
        item("install", "Success" in out, out)
        ver = sh("cat /sdcard/AsterIDE/compiler/VERSION 2>/dev/null; "
                 "ls /data/data/com.inanib.aster/files/compiler/VERSION 2>/dev/null")
        print("payload version probe", ver, flush=True)
        p2.make_project("Title1220", ERR, "com.inanib.title1220")
        b.launch_home(); pool = b.bottom_nav("设置")
        init = [t for t, _, _ in pool if t in
                ("默认暗色主题", "默认亮色主题", "跟随系统")]
        print("initial theme", init, flush=True)
        b.set_theme("默认亮色主题"); sweep("light")
        linux_ten()
        b.set_theme("默认暗色主题"); sweep("dark")
        restore = {"默认亮色主题": "默认亮色主题",
                   "默认暗色主题": "默认暗色主题",
                   "跟随系统": "跟随系统（自有）"}.get(
                       init[0] if init else "", "默认暗色主题")
        b.set_theme(restore)
    finally:
        b._feeder["stop"] = True
        sh("rm -rf /sdcard/AsterIDE/projects/Title1220 "
           "/sdcard/AsterIDE/projects/LinuxTen1220 /sdcard/ui-vd.xml")
        print("main_after", sh("dumpsys activity activities | grep -m1 topResumedActivity"), flush=True)
        print("SUMMARY", ITEMS, flush=True)

vd.SCENARIOS["title1220"] = main
vd.FRAME_MARKS["title1220"] = []
if __name__ == "__main__":
    os.environ["TITLE_APK"] = sys.argv[2]
    sys.argv = [sys.argv[0], sys.argv[1]]
    vd.sh("adb", "push", os.path.expanduser("~/phone-verify-inbox/scrcpy-server.jar"),
          "/data/local/tmp/scrcpy-server.jar")
    vd.main()
    failed = [n for n, ok in ITEMS.items() if not ok]
    print("TITLE1220_DONE failed=", failed, flush=True)
    sys.exit(1 if failed else 0)
