#!/usr/bin/env python3
# Structured build/log output + 5-item batch acceptance (2026-12-20).
# Virtual display only; self-created LogErr1220/WebRet1220 cleaned.
import importlib.util
import os
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
spec = importlib.util.spec_from_file_location(
    "vd_batch1220", os.path.join(HERE, "vd-batch1220.py"))
b = importlib.util.module_from_spec(spec)
spec.loader.exec_module(b)
vd = b.vd
p2 = b.p2
ITEMS = {}

def item(n, ok, evidence=""):
    ITEMS[n] = bool(ok)
    print(f"ITEM {n} {'PASS' if ok else 'FAIL'} {evidence}", flush=True)

def sh(cmd):
    return vd.adb_shell(cmd)

ERR_ENTRY = [
    "类 启动窗口 : 窗口",
    "    事件 启动窗口:创建完毕()",
    "        弹出提示([[你好]])",
    "        变量 计数 : 整数 = 1 +",
    "    结束 事件",
    "结束 类",
]
# error call is line 4 (1-based)

def build_error_project():
    p2.make_project("LogErr1220", ERR_ENTRY, "com.inanib.logerr1220")
    pool = b.open_project("LogErr1220")
    sh("logcat -G 16M"); sh("logcat -c")
    b.tap_text("运行配置", pool, 1.8, exact=False, fallback=(140, 25))
    pool = b.dump_valid("run_config")
    row = b.pos("调试打包运行", pool, exact=True, ymin=400)
    if row:
        vd.tap(row[0], row[1], 1.0)
    else:
        b.tap_text("调试打包运行", pool, 1.0, exact=True,
                   fallback=(205, 650))
    built = b.wait_build(300)
    time.sleep(1.5)
    pool = b.dump_valid("build_panel")
    texts = [t for t, _, _ in pool]
    print("build texts", texts[:40], flush=True)
    b.snap("log_build_light")
    summary = [t for t in texts if "构建失败" in t]
    loc = [t for t in texts if "初始代码.t" in t]
    item("build_summary_error_count",
         bool(summary) and any("错误" in t for t in summary),
         str(summary[:3]))
    item("build_error_location_link", bool(loc), str(loc[:3]))
    item("build_summary_filter",
         any("日志过滤：全部" in t for t in texts) and
         any("日志过滤：仅错误" in t for t in texts),
         str([t for t in texts if "日志过滤" in t]))
    return pool, loc

def click_location(pool):
    # tap the location-bearing row (link span inside the row text)
    cand = None
    for t, bb, _ in pool:
        if "构建汇总" in t and bb[1] > 500:
            cand = (t, bb)
            break
    print("loc candidate", cand, flush=True)
    if not cand:
        item("click_jump_editor", False, "no location row")
        return
    bb = cand[1]
    for frac, dy in ((0.5, 0), (0.2, 0), (0.5, -18), (0.5, 18),
                     (0.2, -18), (0.8, 0)):
        x = bb[0] + (bb[2] - bb[0]) * frac
        y = (bb[1] + bb[3]) / 2 + dy
        print("summary tap", x, y, flush=True)
        vd.tap(x, y, 1.6)
        log = b.probe_log()
        if "log_link_jump" in log:
            pool2 = b.dump_valid("after_jump")
            texts = [t for t, _, _ in pool2]
            line_ok = "line=4" in log
            item("click_jump_editor", line_ok,
                 [ln for ln in log.splitlines()
                  if "log_link_jump" in ln][-1:] + [str(texts[:12])])
            b.snap("log_after_jump")
            return
        print("probe diag", [ln for ln in log.splitlines()
              if "diag file" in ln or "summary" in ln][-4:],
              flush=True)
    item("click_jump_editor", False,
         "log_link_jump not in probe log: " + b.probe_log()[-400:])

def panel_tab(label):
    pool = b.dump_valid("panel_tabs")
    p = b.pos(label, pool, exact=True, ymin=500)
    print("panel_tab", label, p, flush=True)
    if p:
        vd.tap(p[0], p[1], 1.6)
    return b.dump_valid("panel_" + label)

def open_panel_from_editor():
    # dots menu -> 面板 (fused build/log/terminal entry)
    pool = b.dump_valid("editor_dots_pre")
    p = b.pos("⋮", pool, exact=True) or b.pos("更多", pool)
    if p:
        vd.tap(p[0], p[1], 1.4)
    else:
        vd.tap(388, 25, 1.4)
    pool = b.dump_valid("dots_menu")
    print("dots", [t for t, _, _ in pool][:25], flush=True)
    b.tap_text("面板", pool, 1.6, exact=False)
    return b.dump_valid("panel_open")

def plugin_location_click():
    # SDK v2 example: hello-menu reports a located diagnostic;
    # trigger via editor dots menu, then click plugin-tab summary.
    pool = b.open_project("LogErr1220")
    b.tap_text("更多", pool, 1.4, exact=True)
    pool = b.dump_valid("dots_plugin")
    texts = [t for t, _, _ in pool]
    print("dots plugin", texts, flush=True)
    if b.tap_text("小工具", pool, 1.6, exact=False):
        pool = b.dump_valid("dots_tools")
        texts = [t for t, _, _ in pool]
        print("dots tools", texts, flush=True)
    tapped = False
    for label in ("你好菜单", "你好"):
        if b.tap_text(label, pool, 1.8, exact=False):
            tapped = True
            break
    if not tapped:
        item("plugin_location_click", False,
             "hello menu entry not in dots: " + str(texts[:20]))
        return
    time.sleep(1.5)
    open_panel_from_editor()
    pool = panel_tab("插件")
    b.snap("log_plugin_tab")
    texts = [t for t, _, _ in pool]
    print("plugin tab", texts[:25], flush=True)
    cand = None
    for t, bb, _ in pool:
        if "构建汇总" in t and bb[1] > 500:
            cand = bb
            break
    if not cand:
        item("plugin_location_click", False,
             "no summary in plugin tab: " + str(texts[:15]))
        return
    vd.tap((cand[0] + cand[2]) / 2, (cand[1] + cand[3]) / 2, 1.8)
    log = b.probe_log()
    item("plugin_location_click",
         "log_link_jump" in log and "line=1" in log,
         [ln for ln in log.splitlines()
          if "log_link" in ln or "summary" in ln][-3:])


def terminal_and_log_tabs():
    open_panel_from_editor()
    pool = panel_tab("终端")
    texts = [t for t, _, _ in pool]
    b.snap("log_terminal")
    status = [bb for t, bb, _ in pool if t == "终端状态"]
    item("terminal_status_keybar",
         bool(status) and status[0][3] - status[0][1] <= 14 and
         any("会话1" in t for t in texts),
         f"status_bounds={status} texts={texts[-15:]}")
    pool = panel_tab("日志")
    b.snap("log_runtime")
    texts = [t for t, _, _ in pool]
    item("runtime_log_tab", len(texts) > 2, str(texts[:15]))
    pool = panel_tab("构建")
    b.snap("log_build_dark_or_light")
    return pool

def rope_and_plugin_pages():
    pool = b.bottom_nav("插件")
    texts = [t for t, _, _ in pool]
    b.snap("log_plugin_page")
    print("plugin texts", texts[:30], flush=True)
    item("plugin_page_buttons",
         any("卸载" in t or "停用" in t or "结绳中文" in t
             for t in texts), str(texts[:20]))
    # rope page via editor dots 管理绳包 if reachable, else settings?
    pool = b.open_project("LogErr1220")
    vd.tap(388, 25, 1.4)
    pool = b.dump_valid("dots_rope")
    print("dots_rope", [t for t, _, _ in pool][:25], flush=True)
    if b.tap_text("管理绳包", pool, 1.8, exact=False):
        pool = b.dump_valid("rope_page")
        texts = [t for t, _, _ in pool]
        b.snap("log_rope_page")
        print("rope texts", texts[:30], flush=True)
        item("rope_count_wording",
             any("内置" in t and "已安装" in t for t in texts) and
             not any("当前没有安装任何绳包" in t for t in texts),
             str([t for t in texts if "绳包列表" in t][:3]))
        btn = {}
        for t, bb, _ in pool:
            if t.strip() in ("制作绳包", "安装绳包"):
                btn[t.strip()] = max(btn.get(t.strip(), 0),
                                     bb[3] - bb[1])
        item("rope_buttons_full",
             len(btn) == 2 and all(h >= 34 for h in btn.values()),
             str(btn))
        b.key(4, 1.2)
    else:
        item("rope_count_wording", False, "管理绳包 entry not found")
        item("rope_buttons_full", False, "rope page not reached")

def picker_filters():
    pool = b.launch_home(force=True)
    b.tap_text("功能", pool, 1.6, exact=True, ymin=820)
    pool = b.dump_valid("center_menu")
    print("center", [t for t, _, _ in pool][:25], flush=True)
    card = b.pos("安装插件", pool, exact=True)
    print("install card", card, flush=True)
    opened = bool(card)
    if card:
        bb = card[2]
        for fx, fy in ((0.5, 0.5), (0.5, 0.25), (0.5, 0.8)):
            vd.tap(bb[0] + (bb[2] - bb[0]) * fx,
                   bb[1] + (bb[3] - bb[1]) * fy, 1.8)
            if "plugin_picker" in b.probe_log():
                break
            pool = b.dump_valid("center_retry", 2)
            if not any(t == "安装插件" for t, _, _ in pool):
                break
    if opened:
        pool = []
        for _ in range(6):
            time.sleep(1.0)
            pool = b.dump_valid("plugin_picker", 2)
            if any("documentsui" in p for _, _, p in pool):
                break
        texts = [t for t, _, _ in pool]
        pkgs = sorted({pkg for _, _, pkg in pool})
        b.snap("log_plugin_picker")
        print("picker", pkgs, texts[:20], flush=True)
        print("picker main_top", sh(
            "dumpsys activity activities | "
            "grep -E 'topResumedActivity'"), flush=True)
        print("picker probe", b.probe_log()[-600:], flush=True)
        item("plugin_picker_rmx_filter",
             any("documentsui" in p for p in pkgs) or
             any(w in " ".join(texts) for w in
                 ("最近", "下载", "内部存储", "打开")),
             f"pkgs={pkgs} texts={texts[:10]}")
        b.key(4, 1.2)
    else:
        item("plugin_picker_rmx_filter", False,
             "install entry not found on plugin page")

def web_preview_return():
    p2.make_project("WebRet1220",
                    ["类 启动页 : 网页",
                     "    事件 启动页:创建完毕()",
                     "    结束 事件",
                     "结束 类"],
                    "com.inanib.webret1220", template="tieapp_web")
    sh("printf 'project_type=tiecode.web\\nweb_name=WebRet1220\\n' "
       ">> /sdcard/AsterIDE/projects/WebRet1220/project.meta")
    pool = b.open_project("WebRet1220")
    time.sleep(3.0)
    pool = b.dump_valid("web_editor")
    b.tap_text("运行", pool, 1.5, exact=True, fallback=(253, 25))
    deadline = time.time() + 120
    pool = []
    while time.time() < deadline:
        pool = b.dump_valid("web_preview", 2)
        texts = [t for t, _, _ in pool]
        if any("浏览器" in t for t in texts):
            break
        time.sleep(3.0)
    texts = [t for t, _, _ in pool]
    b.snap("log_web_preview")
    print("web preview", texts[:25], flush=True)
    item("web_preview_back_label",
         any(t == "编辑器" for t in texts) and
         any("浏览器" in t for t in texts), str(texts[:15]))
    if b.tap_text("返回", pool, 1.8, exact=True):
        pool = b.dump_valid("web_after_back")
        texts = [t for t, _, _ in pool]
        b.snap("log_web_after_back")
        item("web_preview_return_editor",
             any("初始代码.t" in t for t in texts) and
             not any(t.strip() == "搜索" for t in texts),
             str(texts[:20]))
    else:
        item("web_preview_return_editor", False, "no back label")

def linux_seven_files():
    p2.make_project("LinuxSeven1220",
                    ["类 启动类",
                     "    方法 启动方法()",
                     "        控制台.输出([[你好，结绳！]])",
                     "    结束 方法",
                     "结束 类"],
                    "com.inanib.linuxseven1220",
                    template="tieapp_linux")
    sh("printf 'project_type=tiecode.linux\\n' "
       ">> /sdcard/AsterIDE/projects/LinuxSeven1220/project.meta")
    pool = b.open_project("LinuxSeven1220")
    time.sleep(4.0)
    tree = sh("ls /sdcard/AsterIDE/projects/LinuxSeven1220/"
              "绳包/Linux基本库/源代码/")
    print("linux lib tree", tree, flush=True)
    seven = ["控制台.t", "文件操作.t", "时间操作.t", "工具类.t",
             "基本类型.t", "数据结构.t", "多线程.t"]
    item("linux_lib_seven_files",
         all(f in tree for f in seven), tree.replace("\n", " "))
    pool = b.dump_valid("linux_editor")
    b.tap_text("运行", pool, 1.5, exact=True, fallback=(253, 25))
    deadline = time.time() + 180
    ok = False
    while time.time() < deadline:
        pool = b.dump_valid("linux_build", 2)
        texts = [t for t, _, _ in pool]
        if any("构建成功" in t or "你好，结绳" in t
               for t in texts):
            ok = True
            break
        if any("构建失败" in t for t in texts):
            break
        time.sleep(3.0)
    b.snap("log_linux_build")
    item("linux_build_run", ok,
         str([t for t, _, _ in pool][:20]))


def main():
    apk = os.environ["LOG_APK"]
    sh("appops set com.inanib.aster REQUEST_INSTALL_PACKAGES allow")
    main_before = sh("dumpsys activity activities | "
                     "grep -m1 topResumedActivity")
    print("main_before", main_before, flush=True)
    b.try_screencap()
    if not b._screencap_ok:
        b.start_feeder()
        time.sleep(2.0)
    try:
        out = sh(f"pm install -r {apk}")
        print("pm install:", out, flush=True)
        item("install", "Success" in out, out)
        pool, loc = build_error_project()
        click_location(pool)
        plugin_location_click()
        terminal_and_log_tabs()
        rope_and_plugin_pages()
        picker_filters()
        web_preview_return()
        linux_seven_files()
    finally:
        b._feeder["stop"] = True
        sh("rm -rf /sdcard/AsterIDE/projects/LogErr1220 "
           "/sdcard/AsterIDE/projects/WebRet1220 "
           "/sdcard/AsterIDE/projects/LinuxSeven1220 "
           "/sdcard/ui-vd.xml")
        print("main_after", sh("dumpsys activity activities | "
                               "grep -m1 topResumedActivity"),
              flush=True)
        print("SUMMARY", ITEMS, flush=True)

vd.SCENARIOS["log1220"] = main
vd.FRAME_MARKS["log1220"] = []
if __name__ == "__main__":
    os.environ["LOG_APK"] = sys.argv[2]
    sys.argv = [sys.argv[0], sys.argv[1]]
    vd.sh("adb", "push", os.path.expanduser(
        "~/phone-verify-inbox/scrcpy-server.jar"),
        "/data/local/tmp/scrcpy-server.jar")
    vd.main()
    failed = [n for n, ok in ITEMS.items() if not ok]
    print("LOG1220_DONE failed=", failed, flush=True)
    sys.exit(1 if failed else 0)
