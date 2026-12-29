#!/usr/bin/env python3
# Acceptance 2026-12-24: PluginKit migration phase 2 (12 items,
# item 11 buildTask has no package in bundle = uncovered).
# Virtual display only; judge lock held by caller. Stages:
#   a: item1 launch+migration probe, item2 import C, item3 enable
#      + greeting change + hello toast
#   b: item4 menu family, item5 completion, item6 toolchain
#   c: item7 import/enable T + menus, item8 crash isolation
#   d: item12 build cancel, item9 noribbon overlay migration
#   e: item10 disable/uninstall retain+delete/reimport, cleanup
# Bundle dir on phone: ~/phone-verify-inbox/pk2judge/...
# Self-created PK2Judge / PK2Toolchain projects only.
import importlib.util
import os
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))


def load(name, fn):
    spec = importlib.util.spec_from_file_location(
        name, os.path.join(HERE, fn))
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


tree = load("vd_tree1221", "vd-tree1221.py")
b = tree.b
vd = b.vd
p2 = b.p2

NAME = "PK2Judge"
BASE = f"/sdcard/AsterIDE/Projects/{NAME}"
BASE_L = f"/sdcard/AsterIDE/projects/{NAME}"
TC = "PK2Toolchain"
BUNDLE = os.path.expanduser(
    "~/phone-verify-inbox/pk2judge/pluginkit2-bundle-20261224")
ITEMS = {}
STAGE = sys.argv[1] if len(sys.argv) > 1 else "a"


def item(n, ok, ev=""):
    ITEMS[n] = bool(ok)
    print(f"ITEM {n} {'PASS' if ok else 'FAIL'} {str(ev)[:400]}",
          flush=True)


def sh(cmd):
    return vd.adb_shell(cmd)


def texts(pool):
    return [t for t, _, _ in pool]


def probe_lines(needle):
    return [ln for ln in b.probe_log().splitlines() if needle in ln]


def wait_probe(needle, before_count, tries=18):
    for _ in range(tries):
        lines = probe_lines(needle)
        if len(lines) > before_count:
            return lines
        time.sleep(1.0)
    print("wait_probe timeout", needle, probe_lines(needle)[-3:],
          flush=True)
    return probe_lines(needle)


def scroll_find(label, exact=False, swipes=10, up=False):
    pool = b.dump_valid("find_" + label)
    for _ in range(swipes):
        if b.pos(label, pool, exact=exact):
            return pool
        if up:
            vd.swipe(205, 300, 205, 700, 0.9)
        else:
            vd.swipe(205, 700, 205, 300, 1.1)
        pool = b.dump_valid("find_scroll_" + label)
    return pool


def poll(label, needle, tries=12):
    pool = []
    for _ in range(tries):
        pool = b.dump_valid(label)
        if b.has(needle, pool):
            return pool
        time.sleep(1.0)
    return pool


def go_home():
    sh(f"am start -W --display {vd.display_id} "
       "-n com.inanib.aster/.MainActivity")
    time.sleep(2.5)
    for _ in range(6):
        pool = b.dump_valid("go_home", 3)
        if b.has("搜索", pool) and b.pos("功能", pool, exact=True, ymin=820):
            return pool
        p = b.pos("返回", pool, exact=True)
        if p and p[1] < 60:
            vd.tap(p[0], p[1], 1.4)
        else:
            b.key(4, 1.0)
    return b.launch_home()


def nav(label):
    pool = go_home()
    p = b.pos(label, pool, exact=True, ymin=820)
    print("nav", label, p, flush=True)
    if p:
        vd.tap(p[0], p[1], 1.8)
    return b.dump_valid("page_" + label)


def open_proj(name):
    pool = go_home()
    for _ in range(6):
        if b.has(name, pool):
            break
        vd.swipe(205, 700, 205, 300, 1.0)
        pool = b.dump_valid("home_scroll")
    b.tap_text(name, pool, 2.6, exact=False)
    return b.dump_valid("editor")


def dots_item(label):
    for attempt in range(3):
        vd.tap(388, 25, 1.6)
        pool = poll("dots", label, tries=4)
        if b.has(label, pool):
            # menu may need scroll for lower plugin items
            for _ in range(4):
                p = b.pos(label, pool, exact=True)
                if p and p[1] < 860:
                    vd.tap(p[0], p[1], 2.2)
                    return True
                vd.swipe(300, 700, 300, 350, 0.9)
                pool = b.dump_valid("dots_scroll")
            p = b.pos(label, pool, exact=True)
            if p:
                vd.tap(p[0], p[1], 2.2)
                return True
        print("dots miss", label, texts(pool)[:25], flush=True)
        vd.tap(120, 500, 0.9)
    return False


def menu_call(label, tag):
    before = len(probe_lines("native_plugin invoke"))
    tapped = dots_item(label)
    lines = wait_probe("native_plugin invoke", before)
    ok = tapped and len(lines) > before and "ok=1" in lines[-1]
    item(tag, ok, lines[-2:])
    return ok


def import_rmx(rmx, name, tag, services):
    local = os.path.join(BUNDLE, rmx)
    phone = f"/sdcard/Download/{rmx}"
    vd.sh("adb", "push", local, phone)
    out = sh("am start -W --display " + str(vd.display_id) +
             " -a android.intent.action.VIEW"
             f" -d file://{phone} -t application/octet-stream"
             " -n com.inanib.aster/.MainActivity")
    print("view intent", out[-200:], flush=True)
    time.sleep(3.0)
    pool = b.dump_valid(tag + "_approve")
    joined = " ".join(texts(pool))
    # approve card may be below fold; scroll collect
    seen = list(texts(pool))
    for _ in range(6):
        if "批准并安装" in seen:
            break
        vd.swipe(205, 700, 205, 300, 1.0)
        pool = b.dump_valid(tag + "_approve_scroll")
        seen += texts(pool)
    joined = " ".join(seen)
    svc_ok = all(s in joined for s in services)
    item(tag + "_approve_card",
         "批准安装插件？" in joined and name in joined
         and "共享同一进程" in joined and "一包崩溃" in joined
         and svc_ok,
         f"svc_ok={svc_ok} seen={seen[:35]}")
    pool = scroll_find("批准并安装", exact=True, up=False)
    if not b.pos("批准并安装", pool, exact=True):
        pool = scroll_find("批准并安装", exact=True, up=True)
    b.tap_text("批准并安装", pool, 3.5, exact=True)
    pool = poll(tag + "_installed_msg", "已转换进 PluginKit")
    joined = " ".join(texts(pool))
    prog = sh(f"ls /sdcard/AsterIDE/Programs/"
              f"{'example.native-hello' if tag=='c' else 'example.t-native-hello'}/ 2>&1")
    item(tag + "_installed_converted",
         "未启用，原生档已转换进 PluginKit" in joined
         or "program.json" in prog,
         f"msg={joined[:200]} prog={prog[:200]}")
    return pool


def enable_plugin(name, tag):
    pool = nav("插件")
    pool = scroll_find(name + "启用", exact=True)
    p = b.pos(name + "启用", pool, exact=True)
    print("enable switch", name, p, flush=True)
    if p:
        vd.tap(p[0], p[1], 3.0)
    pool = poll(tag + "_enabled_msg", "已启用（原生档 PluginKit worker 执行）")
    joined = " ".join(texts(pool))
    pool2 = scroll_find(name + "禁用", exact=True)
    item(tag + "_enabled",
         "已启用（原生档 PluginKit worker 执行）" in joined
         or b.pos(name + "禁用", pool2, exact=True) is not None,
         joined[:250])


def make_judge_project():
    sh(f"rm -rf {BASE} {BASE_L}; true")
    p2.make_project(NAME, ["类 启动窗口 : 窗口",
                           "    事件 启动窗口:创建完毕()",
                           "        弹出提示([[PK2]])",
                           "    结束 事件", "结束 类"],
                    "com.inanib.pk2judge")
    sh("printf '%s' '{\"name\":\"PK2Judge\","
       "\"typeId\":\"cn.tiecode.android\","
       "\"app_name\":\"PK2Judge\","
       "\"app_pkg\":\"com.inanib.pk2judge\"}' > "
       f"{BASE}/project.json")
    print("judge project ls", sh(f"ls {BASE} {BASE}/源代码"), flush=True)


def stage_a():
    # item1: fresh launch, legacy_migration probe
    sh("am force-stop com.inanib.aster")
    time.sleep(1.0)
    sh("logcat -c")
    pool = b.launch_home()
    lines = []
    for _ in range(15):
        lines = probe_lines("legacy_migration")
        if lines:
            break
        time.sleep(1.0)
    item("1_launch_migration_probe",
         bool(lines) and "旧原生插件迁移：" in lines[-1]
         and b.has("搜索", pool),
         lines[-2:])
    # theme record + light for readability
    pool = nav("设置")
    orig = [t for t in texts(pool) if t in
            ("默认暗色主题", "默认亮色主题", "跟随系统")]
    print("ORIG_THEME", orig, flush=True)
    with open(os.path.expanduser("~/vd-verify/pk2-orig-theme.txt"),
              "w") as f:
        f.write(orig[0] if orig else "")
    b.set_theme("默认亮色主题")
    make_judge_project()
    # item2
    import_rmx("example.native-hello.rmx", "你好原生（示例插件）", "c",
               ["诊断上报", "进度", "工作区文件", "补全查询",
                "编辑器", "设计器", "项目元数据"])
    # single card: kit section must not duplicate converted pkg
    pool = nav("插件")
    seen = []
    for _ in range(8):
        seen += texts(b.dump_valid("cards"))
        vd.swipe(205, 700, 205, 300, 1.0)
    kit_dup = any(t.startswith("example.native-hello ·")
                  for t in seen)
    item("2_single_card_no_kit_dup", not kit_dup,
         [t for t in seen if "native-hello" in t][:10])
    # item3 enable
    enable_plugin("你好原生（示例插件）", "c")
    # greeting change: string setting UI is display-only
    # (plugin_page.cpp SettingsRows); edit registry override the
    # way SetSetting persists it, then re-enable cycle.
    reg = sh("ls -l /sdcard/AsterIDE/plugins/registry.json; "
             "grep -o 'greeting[^,}]*' "
             "/sdcard/AsterIDE/plugins/registry.json | head")
    print("registry greeting before", reg, flush=True)
    out = sh("python3 - <<'PY'\n"
             "import json\n"
             "p='/sdcard/AsterIDE/plugins/registry.json'\n"
             "d=json.load(open(p))\n"
             "print(type(d), list(d)[:5] if isinstance(d,dict) else len(d))\n"
             "print(json.dumps(d,ensure_ascii=False)[:1500])\n"
             "PY")
    print("registry shape", out, flush=True)
    pool = open_proj(NAME)
    item("3_editor_open", b.has("初始代码.t", pool), texts(pool)[:12])
    menu_call("你好原生…", "3_hello_default")
    toasts = [ln for ln in probe_lines("csc_bridge toast")]
    item("3_hello_toast", any("你好，原生插件" in ln for ln in toasts),
         toasts[-3:])


def stage_a1():
    pool = nav("插件")
    seen = []
    for _ in range(8):
        seen += texts(b.dump_valid("cards"))
        vd.swipe(205, 700, 205, 300, 1.0)
    kit_dup = any(t.startswith("example.native-hello ·") for t in seen)
    item("2_single_card_no_kit_dup", not kit_dup,
         [t for t in seen if "native-hello" in t or "暂无 PluginKit" in t][:10])
    enable_plugin("你好原生（示例插件）", "c")
    reg = sh("ls -l /sdcard/AsterIDE/plugins/registry.json; "
             "grep -o 'greeting[^,}]*' /sdcard/AsterIDE/plugins/registry.json | head")
    print("registry greeting before", reg, flush=True)
    out = sh("python3 -c \"import json; d=json.load(open('/sdcard/AsterIDE/plugins/registry.json')); print(type(d)); print(json.dumps(d,ensure_ascii=False)[:2000])\"")
    print("registry shape", out, flush=True)
    pool = open_proj(NAME)
    item("3_editor_open", b.has("初始代码.t", pool), texts(pool)[:12])
    menu_call("你好原生…", "3_hello_default")
    toasts = probe_lines("csc_bridge toast")
    item("3_hello_toast", any("你好，原生插件" in ln for ln in toasts), toasts[-3:])


def stage_a2():
    # greeting override applied externally between a and a2;
    # disable+enable to activate, then hello must carry new text.
    pool = nav("插件")
    pool = scroll_find("你好原生（示例插件）禁用", exact=True)
    p = b.pos("你好原生（示例插件）禁用", pool, exact=True)
    if p:
        vd.tap(p[0], p[1], 2.5)
    enable_plugin("你好原生（示例插件）", "c_re")
    pool = open_proj(NAME)
    menu_call("你好原生…", "3_hello_new_greeting")
    toasts = probe_lines("csc_bridge toast")
    item("3_new_greeting_toast",
         any("PK2问候语" in ln for ln in toasts), toasts[-3:])


def stage_b():
    pool = open_proj(NAME)
    # item4 host demo (seven-service callbacks)
    before = len(probe_lines("native_host_call ok=1"))
    menu_call("原生 host 服务演示", "4_host_menu")
    time.sleep(1.5)
    ops = probe_lines("native_host_call ok=1")[before:]
    item("4_host_ops",
         any("op=project.info" in ln for ln in ops)
         and any("op=progress.report" in ln for ln in ops)
         and any("op=workspace.write_text" in ln for ln in ops)
         and any("op=workspace.read_text" in ln for ln in ops)
         and any("op=diagnostics.report" in ln for ln in ops),
         ops[-8:])
    item("4_host_file",
         "hello from native" in sh(f"cat {BASE}/native-hello.txt 2>&1"),
         sh(f"ls -l {BASE}/native-hello.txt 2>&1"))
    # replace selection: select all in editor first
    vd.tap(120, 140, 1.2)
    b.key(29, 0.5)  # A with ctrl? fallback long-press below
    # long press word then 全选 if menu appears
    vd.long_press(120, 140, 1.6)
    pool = b.dump_valid("sel_menu")
    print("sel menu", texts(pool)[:25], flush=True)
    if b.has("全选", pool):
        b.tap_text("全选", pool, 1.2, exact=True)
    menu_call("原生替换选中文本", "4_replace_menu")
    time.sleep(1.0)
    pool = b.dump_valid("after_replace")
    item("4_replace_landed", b.has("原生插件替换", pool),
         texts(pool)[:25])
    # save so file check works if needed
    b.key(4, 0.8)
    # delete demo: cancel first, then confirm
    pool = open_proj(NAME)
    menu_call("原生请求删除演示文件", "4_delete_menu1")
    pool = poll("delete_confirm", "删除", tries=8)
    print("delete confirm pool", texts(pool)[:30], flush=True)
    item("4_delete_confirm_shown",
         b.has("native-hello.txt", pool)
         and (b.has("取消", pool) or b.has("确定", pool)
              or b.has("删除", pool)),
         texts(pool)[:25])
    if b.pos("取消", pool, exact=True):
        b.tap_text("取消", pool, 1.5, exact=True)
    item("4_delete_cancel_keeps",
         "hello from native" in sh(f"cat {BASE}/native-hello.txt 2>&1"),
         "")
    menu_call("原生请求删除演示文件", "4_delete_menu2")
    pool = poll("delete_confirm2", "native-hello.txt", tries=8)
    print("delete confirm2 pool", texts(pool)[:30], flush=True)
    tapped = False
    for label in ("确定删除", "删除", "确定"):
        p = b.pos(label, pool, exact=True)
        if p and p[1] > 100:
            vd.tap(p[0], p[1], 2.0)
            tapped = True
            break
    item("4_delete_confirm_deletes",
         tapped and "No such" in sh(f"ls {BASE}/native-hello.txt 2>&1"),
         sh(f"ls {BASE} 2>&1"))
    # designer snapshot
    menu_call("原生设计器快照", "4_designer_menu")
    toasts = probe_lines("csc_bridge toast")
    item("4_designer_toast",
         any("设计器快照" in ln for ln in toasts), toasts[-3:])


def stage_b2():
    # item5 completion: type yu in .t file, trigger completion twice
    pool = open_proj(NAME)
    vd.tap(120, 200, 1.2)
    b.key(123, 0.5)  # MOVE_END
    sh(f"input -d {vd.display_id} text yu")
    time.sleep(1.5)
    results = []
    for attempt in (1, 2):
        before = len(probe_lines("native_completion"))
        # symbol bar 补全 button: swipe bar left to reveal
        pool = b.dump_valid("comp_bar")
        p = b.pos("补全", pool, exact=True)
        tries = 0
        while not p and tries < 8:
            vd.swipe(320, 875, 140, 875, 0.8)
            pool = b.dump_valid("comp_bar_swipe")
            p = b.pos("补全", pool, exact=True)
            tries += 1
        print("completion btn", attempt, p, flush=True)
        if p:
            vd.tap(p[0], p[1], 2.5)
        pool = poll("completion_popup", "原生动态补全", tries=6)
        print("popup texts", texts(pool)[-30:], flush=True)
        for _ in range(10):
            if b.has("原生动态补全", pool):
                break
            vd.swipe(200, 285, 200, 175, 0.8)
            pool = b.dump_valid("completion_scroll")
            print("popup scroll texts", texts(pool)[-20:], flush=True)
        hit = b.has("原生动态补全", pool)
        lines = probe_lines("native_completion")[before:]
        results.append((hit, lines[-2:]))
        print(f"completion attempt{attempt} hit={hit} probe={lines}",
              flush=True)
        b.key(4, 0.8)  # close popup
        time.sleep(0.8)
    item("5_completion_dynamic",
         results[1][0] or results[0][0],
         f"cold={results[0]} hot={results[1]}")
    # undo typed yu: backspace x2
    b.key(67, 0.4)
    b.key(67, 0.4)


def stage_b3():
    # item6 toolchain project via crafted typeId + run config
    sh(f"rm -rf /sdcard/AsterIDE/Projects/{TC} "
       f"/sdcard/AsterIDE/projects/{TC}; true")
    p2.make_project(TC, ["类 启动类", "结束 类"], "com.inanib.pk2tc")
    sh("printf '%s' '{\"name\":\"PK2Toolchain\","
       "\"typeId\":\"example.native-hello.type\","
       "\"app_name\":\"PK2Toolchain\","
       "\"app_pkg\":\"com.inanib.pk2tc\"}' > "
       f"/sdcard/AsterIDE/Projects/{TC}/project.json")
    sh(f"printf 'project_type=example.native-hello.type\\n' >> "
       f"/sdcard/AsterIDE/projects/{TC}/project.meta")
    pool = open_proj(TC)
    print("tc editor", texts(pool)[:20], flush=True)
    # run config sheet
    p = b.pos("运行配置", pool) or (180, 25)
    vd.tap(p[0], p[1], 1.8)
    pool = poll("tc_sheet", "原生工具链构建", tries=8)
    item("6_runconfig_listed", b.has("原生工具链构建", pool),
         texts(pool)[:25])
    before = len(probe_lines("toolchain_build"))
    if b.has("原生工具链构建", pool):
        b.tap_text("原生工具链构建", pool, 3.0, exact=True)
    pool = b.dump_valid("tc_selected")
    print("tc_selected", texts(pool)[:25], flush=True)
    p = b.pos("运行", pool, exact=True)
    if p:
        vd.tap(p[0], p[1], 3.0)
    lines = wait_probe("toolchain_build done", 0, tries=20)
    out = sh(f"cat /sdcard/AsterIDE/Projects/{TC}/build/"
             "toolchain-native-hello/native-hello-output.txt 2>&1")
    pool = b.dump_valid("tc_after")
    item("6_toolchain_build",
         any("toolchain_build done" in ln and "ok=1" in ln
             for ln in lines)
         and "built by native-hello" in out,
         f"probe={lines[-3:]} out={out[:120]} ui={texts(pool)[:20]}")


def stage_c():
    import_rmx("example.t-native-hello.rmx", "你好 .t 原生（示例插件）",
               "t", ["项目元数据", "进度", "诊断上报"])
    enable_plugin("你好 .t 原生（示例插件）", "t")
    pool = open_proj(NAME)
    menu_call("你好 .t 原生…", "7_t_hello")
    before = len(probe_lines("native_host_call ok=1"))
    menu_call(".t 原生 host 服务演示", "7_t_host")
    time.sleep(1.2)
    ops = probe_lines("native_host_call ok=1")[before:]
    item("7_t_host_ops",
         any("op=project.info" in ln for ln in ops)
         and any("op=progress.report" in ln for ln in ops)
         and any("op=diagnostics.report" in ln for ln in ops),
         ops[-6:])
    # item8 crash C plugin, host alive, respawn; note T collateral
    before = len(probe_lines("native_plugin invoke"))
    tapped = dots_item("原生崩溃隔离测试")
    lines = wait_probe("native_plugin invoke", before)
    pool = b.dump_valid("after_crash")
    item("8_crash_isolation",
         tapped and len(lines) > before and "ok=0" in lines[-1]
         and b.has("初始代码.t", pool),
         f"{lines[-2:]} ui={texts(pool)[:12]}")
    toasts = probe_lines("csc_bridge toast")
    item("8_crash_named_error",
         any("WorkerExited" in ln or "进程已退出" in ln
             or "崩溃" in ln for ln in toasts + lines),
         (toasts[-3:] + lines[-1:]))
    # collateral: T menu right after crash
    menu_call("你好 .t 原生…", "8_t_after_crash")
    menu_call("你好原生…", "8_c_respawn")


def stage_d():
    # item12 build cancel on PK2Judge (android build)
    pool = open_proj(NAME)
    before = len(probe_lines("build_cancelled"))
    p = b.pos("运行", pool, exact=True) or (253, 25)
    vd.tap(p[0], p[1], 0.3)
    pool = poll("build_page", "取消构建", tries=10)
    print("build page", texts(pool)[:30], flush=True)
    item("12_cancel_button_shown", b.has("取消构建", pool),
         texts(pool)[:25])
    if b.has("取消构建", pool):
        b.tap_text("取消构建", pool, 2.5, exact=True)
    lines = wait_probe("build_cancelled", before, tries=15)
    pool = b.dump_valid("after_cancel")
    toasts = probe_lines("csc_bridge toast")
    item("12_build_cancelled",
         len(lines) > before
         and not b.has("取消构建", pool),
         f"probe={lines[-2:]} toast={toasts[-2:]} ui={texts(pool)[:20]}")
    # item9 noribbon overlay
    apk = os.path.expanduser(
        "~/phone-verify-inbox/pk2judge/"
        "TieHuxer-pluginkit2-noribbon-aba510f9.apk")
    out = vd.sh("adb", "install", "-r", apk)
    print("noribbon install", out.stdout, out.stderr, flush=True)
    item("9_noribbon_installed", "Success" in out.stdout, out.stdout)
    sh("logcat -c")
    pool = b.launch_home()
    lines = []
    for _ in range(20):
        lines = probe_lines("legacy_migration")
        if lines:
            break
        time.sleep(1.0)
    item("9_migration_reconvert",
         bool(lines) and ("转换 2" in lines[-1]
                          or "转换 1" in lines[-1]
                          or "转换 3" in lines[-1]),
         lines[-2:])
    pool = nav("插件")
    seen = []
    for _ in range(8):
        seen += texts(b.dump_valid("cards9"))
        vd.swipe(205, 700, 205, 300, 1.0)
    item("9_plugins_still_enabled",
         any("你好原生（示例插件）禁用" in t for t in seen)
         and any("你好 .t 原生（示例插件）禁用" in t for t in seen),
         [t for t in seen if "禁用" in t][:10])
    pool = open_proj(NAME)
    menu_call("你好原生…", "9_c_menu_after_migration")
    menu_call("你好 .t 原生…", "9_t_menu_after_migration")


def uninstall_plugin(name, delete_data, tag):
    pool = nav("插件")
    target = None
    for _ in range(10):
        pool = b.dump_valid("uninst_find")
        name_p = b.pos(name, pool, exact=True)
        if name_p:
            cands = [((bb[0] + bb[2]) / 2, (bb[1] + bb[3]) / 2)
                     for t, bb, _ in pool if t == "卸载"
                     and name_p[1] < (bb[1] + bb[3]) / 2
                     < name_p[1] + 340]
            print("uninstall card", name, name_p, cands, flush=True)
            if cands:
                target = cands[0]
                break
        vd.swipe(205, 700, 205, 300, 1.1)
    if not target:
        item(tag, False, "no 卸载 button")
        return False
    vd.tap(target[0], target[1], 1.8)
    label = "卸载并删数据" if delete_data else "卸载保留数据"
    pool = scroll_find(label, exact=True, swipes=4)
    b.tap_text(label, pool, 3.0, exact=True)
    pool = poll(tag + "_msg", "已卸载", tries=8)
    item(tag, b.has("已卸载", pool), texts(pool)[:20])
    return True


def stage_e():
    # item10 disable C -> menu gone
    pool = nav("插件")
    pool = scroll_find("你好原生（示例插件）禁用", exact=True)
    p = b.pos("你好原生（示例插件）禁用", pool, exact=True)
    if p:
        vd.tap(p[0], p[1], 2.5)
    pool = open_proj(NAME)
    vd.tap(388, 25, 1.6)
    pool = poll("dots_disabled", "保存", tries=5)
    seen = list(texts(pool))
    for _ in range(4):
        vd.swipe(300, 700, 300, 350, 0.9)
        seen += texts(b.dump_valid("dots_disabled_scroll"))
    item("10_disabled_menu_gone", "你好原生…" not in seen,
         [t for t in seen if "原生" in t][:10])
    vd.tap(120, 500, 0.9)
    # uninstall retain, reimport, uninstall delete (C)
    uninstall_plugin("你好原生（示例插件）", False,
                     "10_uninstall_retain")
    prog = sh("ls /sdcard/AsterIDE/Programs/example.native-hello "
              "2>&1; ls /sdcard/AsterIDE/plugins/packages/ 2>&1")
    print("after retain uninstall", prog, flush=True)
    import_rmx("example.native-hello.rmx", "你好原生（示例插件）",
               "c2", ["诊断上报"])
    uninstall_plugin("你好原生（示例插件）", True,
                     "10_uninstall_delete")
    uninstall_plugin("你好 .t 原生（示例插件）", True,
                     "10_uninstall_t_delete")
    prog = sh("ls /sdcard/AsterIDE/Programs/ 2>&1; echo ---; "
              "ls /sdcard/AsterIDE/plugins/packages/ 2>&1; echo ---; "
              "grep -o 'example\\.[a-z-]*hello' "
              "/sdcard/AsterIDE/plugins/registry.json 2>&1 | sort -u")
    print("final programs/registry", prog, flush=True)
    item("10_no_residue",
         "example.native-hello" not in prog
         and "example.t-native-hello" not in prog, prog[:300])
    # cleanup projects + theme restore
    sh(f"rm -rf {BASE} {BASE_L} /sdcard/AsterIDE/Projects/{TC} "
       f"/sdcard/AsterIDE/projects/{TC} "
       "/sdcard/Download/example.native-hello.rmx "
       "/sdcard/Download/example.t-native-hello.rmx "
       "/sdcard/ui-vd.xml; true")
    orig = ""
    try:
        orig = open(os.path.expanduser(
            "~/vd-verify/pk2-orig-theme.txt")).read().strip()
    except Exception:
        pass
    if orig:
        b.set_theme(orig)
    print("projects_after", sh("ls /sdcard/AsterIDE/Projects"),
          flush=True)
    print("main_after", sh("dumpsys activity activities | "
                           "grep -m1 topResumedActivity"),
          flush=True)


STAGES = {"a": stage_a, "a1": stage_a1, "a2": stage_a2, "b": stage_b,
          "b2": stage_b2, "b3": stage_b3, "c": stage_c,
          "d": stage_d, "e": stage_e}


def scenario():
    print("main_before", sh("dumpsys activity activities | "
                            "grep -m1 topResumedActivity"),
          flush=True)
    STAGES[STAGE]()
    failed = [k for k, v in ITEMS.items() if not v]
    print(f"PK2_STAGE_{STAGE}_DONE items={len(ITEMS)} "
          f"failed={failed}", flush=True)


vd.SCENARIOS["pk2"] = scenario
vd.FRAME_MARKS["pk2"] = []
if __name__ == "__main__":
    sys.argv = [sys.argv[0], "pk2"]
    vd.sh("adb", "push", os.path.expanduser(
        "~/phone-verify-inbox/scrcpy-server.jar"),
        "/data/local/tmp/scrcpy-server.jar")
    vd.main()
