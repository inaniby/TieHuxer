#!/usr/bin/env python3
# Web project has no package name (user 2026-12-26): 修改属性 on a
# web project shows 网页名称/宏定义 only (no 软件包名/图标/版本/
# 安卓版本), saving injects no app_pkg/package_name/min_sdk;
# an android project still shows 软件包名 (regression).
import base64, importlib.util, os, sys, time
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

WEB = "WebProps1226"
WEB_BASE = f"/sdcard/AsterIDE/Projects/{WEB}"
AND = "AndProps1226"
AND_BASE = f"/sdcard/AsterIDE/Projects/{AND}"
WEB_ENTRY = (
    "类 启动页 : 网页\n\n"
    "    @布局配置([[根布局=真,布局方向=\"横向\"]])\n"
    "    变量 弹性布局1 : 弹性布局\n"
    "    @布局配置([[父布局=弹性布局1,内容=\"测试\"]])\n"
    "    变量 按钮1 : 按钮\n\n"
    "    事件 启动页:创建完毕()\n\n"
    "    结束 事件\n\n"
    "结束 类\n")
AND_ENTRY = [
    "类 启动窗口 : 窗口",
    "    事件 启动窗口:创建完毕()",
    "        弹出提示([[你好]])",
    "    结束 事件",
    "结束 类",
]

def write_remote(path, text):
    b64 = base64.b64encode(text.encode()).decode()
    sh(f"mkdir -p {os.path.dirname(path)}")
    sh(f"echo {b64} | base64 -d > {path}")

def seed_web():
    sh(f"rm -rf {WEB_BASE}")
    write_remote(f"{WEB_BASE}/project.meta",
                 f"name={WEB}\ntemplate=tieapp_web\n"
                 "project_type=tiecode.web\n"
                 f"web_name={WEB}\n")
    write_remote(f"{WEB_BASE}/project.json",
                 "{\"kind\":0,\"name\":\"" + WEB + "\","
                 "\"typeId\":\"cn.tiecode.html\","
                 "\"type\":\"结绳网页工程\","
                 "\"app_name\":\"" + WEB + "\"}\n")
    write_remote(f"{WEB_BASE}/源代码/初始代码.t", WEB_ENTRY)
    sh(f"mkdir -p {WEB_BASE}/绳包")

def open_props(name):
    b.open_project(name)
    pool = b.dump_valid("props_dismiss", 6)
    if any(t in ("回复", "选择文字") for t, _, _ in pool):
        vd.tap(200, 400, 1.0)
        b.key(4, 1.0)
    pool = []
    for _ in range(3):
        vd.tap(388, 25, 1.6)
        pool = b.dump_valid("dots", 12)
        if b.has("项目操作", pool):
            b.tap_text("项目操作", pool, 1.6, exact=True)
            pool = b.dump_valid("submenu", 12)
            if b.has("修改属性", pool):
                break
        b.key(4, 1.0)
    b.tap_text("修改属性", pool, 1.8, exact=True)
    return b.dump_valid("props")

def scenario():
    main_before = sh("dumpsys activity activities | "
                     "grep topResumedActivity")
    try:
        sh("am force-stop com.inanib.aster")
        seed_web()
        pool = open_props(WEB)
        texts = [t for t, _, _ in pool]
        print("web props texts", texts, flush=True)
        item("web_props_no_package",
             "网页名称" in texts and "宏定义" in texts and
             "保存" in texts and
             not any(x in texts for x in
                     ("软件包名", "图标", "版本号", "版本名称",
                      "最低安卓版本", "目标安卓版本")),
             str(texts))
        b.snap("webprops_web")
        save = b.pos("保存", pool, exact=True, ymin=200)
        if save: vd.tap(save[0], save[1], 2.0)
        else: b.tap_text("保存", pool, 2.0, exact=True)
        time.sleep(1.0)
        pj = sh(f"cat {WEB_BASE}/project.json")
        meta = sh(f"cat {WEB_BASE}/project.meta")
        print("web project.json", pj, flush=True)
        print("web project.meta", meta, flush=True)
        item("web_props_save_no_app_pkg",
             "app_pkg" not in pj and "min_sdk" not in pj and
             "target_sdk" not in pj and "package_name" not in meta,
             pj.replace("\n", " ") + " | " + meta.replace("\n", " "))
        # Android regression: package field still there.
        p2.make_project(AND, AND_ENTRY, "com.inanib.andprops1226")
        pool = open_props(AND)
        texts = [t for t, _, _ in pool]
        print("android props texts", texts, flush=True)
        item("android_props_has_package",
             all(x in texts for x in
                 ("图标", "软件名称", "软件包名", "版本号",
                  "最低安卓版本", "目标安卓版本", "宏定义", "保存")),
             str(texts))
        b.snap("webprops_android")
        b.key(4, 1.0)
    finally:
        sh(f"rm -rf {WEB_BASE} {AND_BASE} /sdcard/ui-vd.xml; true")
        print("cleaned; projects:",
              sh("ls /sdcard/AsterIDE/Projects"), flush=True)
        print("main_before", main_before, flush=True)
        print("main_after", sh("dumpsys activity activities | "
                               "grep topResumedActivity"), flush=True)
    print("ITEMS_SUMMARY", ITEMS, flush=True)
    failed = [k for k, v in ITEMS.items() if not v]
    print("WEBPROPS1226_DONE failed=", failed, flush=True)

vd.SCENARIOS["webprops1226"] = scenario
vd.FRAME_MARKS["webprops1226"] = []
if __name__ == "__main__":
    sys.argv = [sys.argv[0], "webprops1226"]
    vd.sh("adb", "push", os.path.expanduser(
        "~/phone-verify-inbox/scrcpy-server.jar"),
        "/data/local/tmp/scrcpy-server.jar")
    vd.main()
