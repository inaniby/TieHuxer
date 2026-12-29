#!/usr/bin/env python3
# 日志等级 + terminal divider/6sp + toast + version card (2026-12-20).
import importlib.util, os, sys, time
HERE = os.path.dirname(os.path.abspath(__file__))
spec = importlib.util.spec_from_file_location("vd_batch1220", os.path.join(HERE, "vd-batch1220.py"))
b = importlib.util.module_from_spec(spec); spec.loader.exec_module(b)
vd, p2 = b.vd, b.p2
ITEMS = {}
def item(n, ok, ev=""):
    ITEMS[n] = bool(ok); print(f"ITEM {n} {'PASS' if ok else 'FAIL'} {ev}", flush=True)
def sh(c): return vd.adb_shell(c)
ERR = ["类 启动窗口 : 窗口", "    事件 启动窗口:创建完毕()",
       "        变量 计数 : 整数 = 1 +", "    结束 事件", "结束 类"]

def build_panel():
    b.open_project("LogLevel1220")
    b.tap_text("运行配置", None, 1.8, exact=False, fallback=(140, 25))
    pool = b.dump_valid("run_config")
    row = b.pos("调试打包运行", pool, exact=True, ymin=400)
    if row: vd.tap(row[0], row[1], 1.0)
    else: b.tap_text("调试打包运行", pool, 1.0, exact=True, fallback=(205, 650))
    b.wait_build(300); time.sleep(1.5)
    return b.dump_valid("build_panel")

def sweep(tag):
    pool = build_panel()
    texts = [t for t, _, _ in pool]
    item(f"{tag}_log_level_entry", "日志等级" in texts, str(texts[:25]))
    item(f"{tag}_no_chips", not any("日志过滤" in t for t in texts), "")
    item(f"{tag}_summary", any("构建失败" in t and "错误" in t for t in texts), "")
    b.snap(f"loglevel_build_{tag}")
    # toast via 复制全部
    b.tap_text("复制全部构建日志", pool, 1.2, exact=True)
    pool = b.dump_valid("toast")
    toast = [(t, bb) for t, bb, _ in pool if "已复制日志" in t]
    item(f"{tag}_toast_text", bool(toast), str(toast[:2]))
    b.snap(f"loglevel_toast_{tag}")
    b.tap_text("关闭", pool, 0.8, exact=True)
    # level sheet
    pool = b.dump_valid("panel2")
    b.tap_text("日志等级", pool, 1.4, exact=True)
    pool = b.dump_valid("level_sheet")
    texts = [t for t, _, _ in pool]
    opts = [t for t in texts if "及以上" in t or t == "全部"]
    item(f"{tag}_sheet_options", len(opts) >= 4 and "取消" in texts, str(opts))
    item(f"{tag}_sheet_current_info",
         any("Info 及以上（当前）" in t for t in texts), str(opts))
    b.snap(f"loglevel_sheet_{tag}")
    b.tap_text("日志等级：Error 及以上", pool, 1.4, exact=True)
    pool = b.dump_valid("error_only")
    texts = [t for t, _, _ in pool]
    item(f"{tag}_error_only",
         any("error" in t for t in texts) and
         not any("开始构建" in t for t in texts) and
         any("构建失败" in t and "错误" in t for t in texts),
         str(texts[:25]))
    b.snap(f"loglevel_error_{tag}")
    # restore Info
    b.tap_text("日志等级", pool, 1.4, exact=True)
    pool = b.dump_valid("level_sheet2")
    texts = [t for t, _, _ in pool]
    item(f"{tag}_sheet_current_error",
         any("Error 及以上（当前）" in t for t in texts), str(texts[:20]))
    b.tap_text("日志等级：Info 及以上", pool, 1.4, exact=True)
    # terminal tab
    pool = b.dump_valid("panel3")
    b.tap_text("终端", pool, 1.8, exact=True)
    pool = b.dump_valid("terminal")
    status = [(t, bb) for t, bb, _ in pool if t == "终端状态"]
    h = (status[0][1][3] - status[0][1][1]) if status else -1
    item(f"{tag}_terminal_status", bool(status), f"h_dp={h:.1f}")
    b.snap(f"loglevel_terminal_{tag}")
    # settings version card
    b.launch_home()
    pool = b.bottom_nav("设置")
    texts = [t for t, _, _ in pool]
    item(f"{tag}_version_card",
         "当前版本" in texts and "0.1.0" in texts, str(texts[:15]))
    b.snap(f"loglevel_settings_{tag}")

def main():
    apk = os.environ["LOG_APK"]
    sh("appops set com.inanib.aster REQUEST_INSTALL_PACKAGES allow")
    print("main_before", sh("dumpsys activity activities | grep -m1 topResumedActivity"), flush=True)
    b.try_screencap()
    if not b._screencap_ok:
        b.start_feeder(); time.sleep(2.0)
    try:
        out = sh(f"pm install -r {apk}")
        item("install", "Success" in out, out)
        p2.make_project("LogLevel1220", ERR, "com.inanib.loglevel1220")
        # initial theme label
        b.launch_home(); pool = b.bottom_nav("设置")
        init = [t for t, _, _ in pool if t in
                ("默认暗色主题", "默认亮色主题", "跟随系统")]
        print("initial theme", init, flush=True)
        b.set_theme("默认亮色主题"); sweep("light")
        b.set_theme("默认暗色主题"); sweep("dark")
        restore = {"默认亮色主题": "默认亮色主题",
                   "默认暗色主题": "默认暗色主题",
                   "跟随系统": "跟随系统（自有）"}.get(init[0] if init else "", "默认暗色主题")
        b.set_theme(restore)
    finally:
        b._feeder["stop"] = True
        sh("rm -rf /sdcard/AsterIDE/projects/LogLevel1220 /sdcard/ui-vd.xml")
        print("main_after", sh("dumpsys activity activities | grep -m1 topResumedActivity"), flush=True)
        print("SUMMARY", ITEMS, flush=True)

vd.SCENARIOS["loglevel1220"] = main
vd.FRAME_MARKS["loglevel1220"] = []
if __name__ == "__main__":
    os.environ["LOG_APK"] = sys.argv[2]
    sys.argv = [sys.argv[0], sys.argv[1]]
    vd.sh("adb", "push", os.path.expanduser("~/phone-verify-inbox/scrcpy-server.jar"),
          "/data/local/tmp/scrcpy-server.jar")
    vd.main()
    failed = [n for n, ok in ITEMS.items() if not ok]
    print("LOGLEVEL1220_DONE failed=", failed, flush=True)
    sys.exit(1 if failed else 0)
