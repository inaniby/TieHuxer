#!/usr/bin/env python3
# Acceptance 2026-12-21: plugin execution closure trio (SDK v3)
# + web preview pixels. Virtual display only; self-created
# PlugExec1221 / PlugTpl1221 / WebPlug1221 + example.my-plugin
# installed via the .rmx file-association path, all removed at
# end; user project 我的应用 untouched; theme restored.
# Bundle must carry example.plugexec1221.rmx next to this script
# (id variant of examples/plugins/example.my-plugin, see below).
import importlib.util
import os
import re
import sys
import time
import xml.etree.ElementTree as ET

HERE = os.path.dirname(os.path.abspath(__file__))
spec = importlib.util.spec_from_file_location(
    "vd_tree1221", os.path.join(HERE, "vd-tree1221.py"))
tree = importlib.util.module_from_spec(spec)
spec.loader.exec_module(tree)
b = tree.b
vd = b.vd
p2 = b.p2

NAME = "PlugExec1221"
BASE = f"/sdcard/AsterIDE/Projects/{NAME}"
TPL = "PlugTpl1221"
TPL_BASE = f"/sdcard/AsterIDE/Projects/{TPL}"
WEB = "WebPlug1221"
WEB_BASE = f"/sdcard/AsterIDE/Projects/{WEB}"
PLUGIN_ID = "example.plugexec1221"  # test variant id: shipped example.my-plugin collides with a pre-existing user plugin (我的插件 sdk2) on device; variant differs only in id + the two action-id strings in main.t
PLUGIN_NAME = "我的插件（执行闭环示例）"
RMX_PHONE = "/sdcard/Download/example.plugexec1221.rmx"
ITEMS = {}


def item(n, ok, ev=""):
    ITEMS[n] = bool(ok)
    print(f"ITEM {n} {'PASS' if ok else 'FAIL'} {ev}", flush=True)


def sh(cmd):
    return vd.adb_shell(cmd)


def texts(pool):
    return [t for t, _, _ in pool]


def probe_has(needle):
    return needle in b.probe_log()


def poll_dump(label, needle, tries=6, wait=0.9):
    """raw_dump until needle appears (menu/popup render lag made
    first-frame dumps miss items that later frames showed,
    2026-12-21 file-tree menu). Returns the best pool seen."""
    pool = []
    for attempt in range(tries):
        pool = raw_dump(f"{label}_{attempt}")
        if b.has(needle, pool):
            return pool
        time.sleep(wait)
    return pool


def raw_dump(label, tries=4):
    """dump_valid without the nav-bar tap (that tap can dismiss
    the completion popup / editor menu overlay)."""
    for attempt in range(tries):
        vd.adb_shell(
            f"uiautomator dump --display {vd.display_id} "
            "/sdcard/ui-vd.xml")
        try:
            root = ET.parse("/sdcard/ui-vd.xml").getroot()
        except Exception as e:
            print("raw_dump parse fail", label, e, flush=True)
            time.sleep(0.6)
            continue
        nodes = list(root.iter("node"))
        root_b = b._bounds(nodes[0].get("bounds")) if nodes else None
        if root_b and (root_b[2] > vd.W or root_b[3] > vd.H):
            print(f"raw_dump {label} main-display discarded "
                  f"root={root_b}", flush=True)
            time.sleep(0.6)
            continue
        pool = []
        for node in nodes:
            t = node.get("text") or node.get("content-desc") or ""
            bb = b._bounds(node.get("bounds"))
            if t and bb:
                pool.append((t, tuple(v / vd.SCALE for v in bb),
                             node.get("package") or ""))
        print(f"UI {label} root={root_b} "
              f"{[(t, tuple(round(v) for v in bb)) for t, bb, _ in pool][:45]}",
              flush=True)
        return pool
    print("UI", label, "EMPTY", flush=True)
    return []


def scroll_find(label, exact=True, swipes=6):
    pool = b.dump_valid("find_" + label)
    for _ in range(swipes):
        if b.pos(label, pool, exact=exact):
            return pool
        vd.swipe(205, 700, 205, 300, 1.1)
        pool = b.dump_valid("find_scroll_" + label)
    return pool


def make_project():
    p2.make_project(NAME, [
        "类 启动窗口 : 窗口",
        "    事件 启动窗口:创建完毕()",
        "        变量 目标文本 : 文本型 = [[PlugWord]]",
        "        弹出提示([[PlugExec]])",
        "    结束 事件",
        "结束 类",
    ], "com.inanib.plugexec1221")
    sh("printf '%s' '{\"name\":\"PlugExec1221\",\"typeId\":"
       "\"cn.tiecode.android\",\"app_name\":\"PlugExec1221\","
       "\"app_pkg\":\"com.inanib.plugexec1221\"}' > "
       f"{BASE}/project.json")
    sh(f"printf '类 DelMe\\n结束 类\\n' > {BASE}/源代码/DelMe.t")


def install_plugin():
    local = os.path.join(HERE, "example.plugexec1221.rmx")
    print("rmx local", local, os.path.exists(local),
          os.path.getsize(local) if os.path.exists(local) else -1,
          flush=True)
    vd.sh("adb", "push", local, RMX_PHONE)
    print("rmx phone", sh(f"ls -la {RMX_PHONE}"), flush=True)
    out = sh("am start -W --display " + str(vd.display_id) +
             " -a android.intent.action.VIEW"
             f" -d file://{RMX_PHONE}"
             " -t application/octet-stream"
             " -n com.inanib.aster/.MainActivity")
    print("view intent", out, flush=True)
    time.sleep(3.0)
    pool = b.dump_valid("plugin_approve")
    b.snap("plugexec_approve_light")
    item("plugin_approve_card",
         b.has("批准安装插件？", pool) and b.has(PLUGIN_NAME, pool),
         texts(pool)[:25])
    pool = scroll_find("批准并安装")
    b.tap_text("批准并安装", pool, 2.5, exact=True)
    pool = b.dump_valid("plugin_installed")
    print("installed texts", texts(pool)[:30], flush=True)
    prog = sh(f"ls /sdcard/AsterIDE/Programs/{PLUGIN_ID}/ "
              f"/sdcard/AsterIDE/Programs/{PLUGIN_ID}/package/"
              "resources/templates/empty/ 2>&1")
    print("programs ls", prog, flush=True)
    item("plugin_installed",
         "program.json" in prog and "README.md" in prog,
         prog.replace("\n", " | ")[:300])
    # Enable switch: semantics "<name>启用" while off.
    pool = scroll_find(PLUGIN_NAME + "启用")
    p = b.pos(PLUGIN_NAME + "启用", pool, exact=True)
    print("enable switch", p, flush=True)
    if p:
        vd.tap(p[0], p[1], 2.0)
    pool = b.dump_valid("plugin_enabled")
    print("enabled texts", texts(pool)[:30], flush=True)
    # Registry refresh happens on render after the stamp change.
    for _ in range(6):
        if probe_has("dynamic_completion registered id=" + PLUGIN_ID):
            break
        b.launch_home()
        pool = b.bottom_nav("插件")
        time.sleep(1.0)
    item("plugin_enabled_dynamic_registered",
         probe_has("dynamic_completion registered id=" + PLUGIN_ID)
         and probe_has("static_completion registered id=" + PLUGIN_ID),
         [l for l in b.probe_log().splitlines()
          if "completion registered" in l
          or "plugin_registries" in l][-4:])


def uninstall_plugin():
    # Target THIS plugin's card: the page lists every installed
    # plugin with its own 卸载 button, and the first one on screen
    # is not necessarily ours (user plugin example.my-plugin sorts
    # before example.plugexec1221). Tapping the first 卸载 either
    # uninstalled the wrong plugin or, when the confirm row was
    # below the fold, nothing at all -- the 2026-12-21 residue.
    programs_before = sh("ls /sdcard/AsterIDE/Programs 2>&1")
    print("programs before uninstall", programs_before, flush=True)
    pool = b.bottom_nav("插件")
    target = None
    for swipe in range(8):
        # Exact card title only: exact=False matched the install
        # banner "已安装 <name>（未启用）" at the page top, whose
        # +280dp window never reaches the card's 卸载 button
        # (2026-12-21 residue round 2).
        name_p = b.pos(PLUGIN_NAME, pool, exact=True)
        if name_p:
            # 卸载 button inside the same card: below the title,
            # within one card height.
            cands = [(bb, (bb[0] + bb[2]) / 2, (bb[1] + bb[3]) / 2)
                     for t, bb, _ in pool if t == "卸载"
                     and name_p[1] < (bb[1] + bb[3]) / 2 < name_p[1] + 280]
            print("uninstall card", name_p, "cands", cands, flush=True)
            if cands:
                target = (cands[0][1], cands[0][2])
                break
        vd.swipe(205, 700, 205, 300, 1.1)
        pool = b.dump_valid("uninstall_find")
    print("uninstall target", target, texts(pool)[:20], flush=True)
    if not target:
        item("plugin_uninstalled", False,
             f"no 卸载 button in {PLUGIN_NAME} card")
        return
    vd.tap(target[0], target[1], 1.8)
    # Confirm row renders inside the card; poll + scroll it into
    # view instead of one dump + blind tap.
    pool = []
    confirm = None
    for swipe in range(6):
        pool = poll_dump("uninstall_confirm", "卸载并删数据", tries=3)
        confirm = b.pos("卸载并删数据", pool, exact=True)
        if confirm and confirm[1] < 840:
            break
        vd.swipe(205, 700, 205, 420, 1.0)
    print("uninstall confirm", confirm, texts(pool)[:25], flush=True)
    if not confirm:
        item("plugin_uninstalled", False, "no 卸载并删数据 confirm row")
        return
    vd.tap(confirm[0], confirm[1], 2.5)
    gone = ""
    for _ in range(10):
        gone = sh(f"ls /sdcard/AsterIDE/Programs/{PLUGIN_ID} 2>&1")
        if "No such" in gone or "不存在" in gone:
            break
        time.sleep(1.0)
    data_gone = sh(f"ls /sdcard/AsterIDE/plugins/data/{PLUGIN_ID} 2>&1")
    programs_after = sh("ls /sdcard/AsterIDE/Programs 2>&1")
    print("programs after uninstall", programs_after,
          "data", data_gone, flush=True)
    others_kept = all(
        name in programs_after
        for name in programs_before.split()
        if name != PLUGIN_ID)
    item("plugin_uninstalled",
         ("No such" in gone or "不存在" in gone)
         and ("No such" in data_gone or "不存在" in data_gone)
         and others_kept,
         f"gone={gone.strip()} data={data_gone.strip()} "
         f"others_kept={others_kept} after={programs_after.split()}")


def double_tap(x, y):
    for _ in range(2):
        vd.touch(0, x, y)
        time.sleep(0.07)
        vd.touch(1, x, y)
        time.sleep(0.13)
    time.sleep(1.2)


def latest_press_word():
    words = re.findall(r"editor_press_select word=(\S+)",
                       b.probe_log())
    return words[-1] if words else ""


def editor_menu():
    pool = b.open_project(NAME)
    item("editor_open", b.has("初始代码.t", pool), texts(pool)[:10])
    b.snap("plugexec_editor_light")
    # Probe grid 2026-12-21: y=128 selects PlugWord (line 2),
    # y=116..122 创建完毕, y=140 PlugExec. Blind y guesses landed
    # the effect on the wrong word twice; verify the selected
    # word from the probe log before tapping the plugin item.
    strategies = []
    menu_pool = []
    for y in (128, 125, 131, 122, 134, 119):
        vd.long_press(230, y, 1.6)
        menu_pool = poll_dump("editor_menu", "选中加引号（插件）",
                              tries=4)
        word = latest_press_word()
        print("menu try", y, "word", word,
              texts(menu_pool)[:20], flush=True)
        if b.has("选中加引号（插件）", menu_pool) and \
                word == "PlugWord":
            strategies.append(f"long_press@{y}")
            break
        # Close with the scrim tap only: ESC after it backs out
        # to home (probe run 2026-12-21).
        vd.tap(390, 620, 0.9)
        pool = raw_dump("editor_after_close")
        if not b.has("初始代码.t", pool):
            pool = b.open_project(NAME)
    item("editor_menu_plugin_item", bool(strategies),
         f"strategy={strategies} texts={texts(menu_pool)[:20]}")
    builtin = [t for t in ("转到定义", "查找符号", "代码重构",
                           "查找引用", "重命名", "代码生成")
               if b.has(t, menu_pool)]
    item("editor_menu_builtin_no_regress", len(builtin) >= 4,
         f"builtin={builtin}")
    b.snap("plugexec_editor_menu_light")
    if not strategies:
        item("editor_menu_effect_replace", False, "no plugin item")
        return
    b.tap_text("选中加引号（插件）", menu_pool, 2.0, exact=True)
    pool = raw_dump("after_quote")
    print("after quote", texts(pool)[:20], flush=True)
    b.snap("plugexec_after_quote")
    # Save: Ctrl+S, fallback dots -> 保存.
    sh(f"input -d {vd.display_id} keycombination 113 47")
    time.sleep(1.2)
    content = sh(f"cat {BASE}/源代码/初始代码.t")
    print("entry after quote:\n", content, flush=True)
    if "「" not in content:
        vd.tap(388, 25, 1.6)
        pool = b.dump_valid("dots_save")
        b.tap_text("保存", pool, 1.8, exact=True)
        content = sh(f"cat {BASE}/源代码/初始代码.t")
        print("entry after dots save:\n", content, flush=True)
    item("editor_menu_effect_replace",
         "「PlugWord」" in content
         and probe_has("editor_context_menu id=" + PLUGIN_ID +
                       "/quote-selection")
         and probe_has("script_plugin invoke id=" + PLUGIN_ID)
         and probe_has("editor_replace_effect ok=1 id=" + PLUGIN_ID +
                       "/quote-selection"),
         content.replace("\n", " | ")[:300])


def file_tree_delete():
    pool = b.open_project(NAME)
    pool = tree.open_drawer()
    item("drawer_delme_row", b.has("DelMe.t", pool), texts(pool)[:20])
    for attempt in range(2):
        # Menu render lag: poll dumps, and re-long-press when the
        # builtin menu showed without the plugin row (first-frame
        # dump missed it on 2026-12-21; later frames had it).
        menu = []
        for press_try in range(3):
            press = tree.long_press_text(pool, "DelMe.t")
            menu = poll_dump("tree_menu", "删除此文件（插件）", tries=5)
            print("tree menu", press_try, texts(menu)[:20], flush=True)
            if b.has("删除此文件（插件）", menu):
                break
            # Close via scrim tap inside the drawer (x<347);
            # x=390 hits the backdrop, closes the drawer and
            # leaves the editor selection bar covering the
            # file-tree button (2026-12-21 second attempt).
            vd.tap(300, 700, 0.9)
            pool = raw_dump("drawer_retry")
            if not b.has("DelMe.t", pool):
                if b.has("退出选择", pool):
                    b.tap_text("退出选择", pool, 1.2, exact=True)
                    pool = raw_dump("drawer_retry_nosel")
                if not b.has("初始代码.t", pool):
                    pool = b.open_project(NAME)
                pool = tree.open_drawer()
        if attempt == 0:
            item("tree_menu_plugin_item",
                 b.has("删除此文件（插件）", menu),
                 texts(menu)[:20])
            builtin = [t for t in ("打开文件", "重命名", "删除文件")
                       if b.has(t, menu)]
            item("tree_menu_builtin_no_regress", len(builtin) >= 2,
                 f"builtin={builtin}")
            b.snap("plugexec_tree_menu_light")
        if not b.has("删除此文件（插件）", menu):
            item("tree_delete_confirm_gate", False, "no plugin item")
            return
        b.tap_text("删除此文件（插件）", menu, 2.0, exact=True)
        pool = poll_dump("delete_confirm", "确定删除", tries=6)
        print("confirm texts", texts(pool)[-15:], flush=True)
        if attempt == 0:
            item("tree_delete_confirm_shown",
                 any("确定删除" in t for t in texts(pool)),
                 texts(pool)[-12:])
            b.snap("plugexec_delete_confirm_light")
            b.tap_text("取消", pool, 1.8, exact=True,
                       fallback=(205, 859))
            ls = sh(f"ls {BASE}/源代码")
            item("tree_delete_cancel_keeps_file", "DelMe.t" in ls,
                 f"ls={ls}")
            pool = b.dump_valid("drawer_after_cancel")
            if not b.has("DelMe.t", pool):
                pool = tree.open_drawer()
        else:
            b.tap_text("删除", pool, 2.0, exact=True,
                       fallback=(205, 799))
            ls = sh(f"ls {BASE}/源代码")
            item("tree_delete_effect_lands",
                 "DelMe.t" not in ls
                 and probe_has("plugin_delete_effect queued=1")
                 and probe_has("file_tree_menu id=" + PLUGIN_ID +
                               "/delete-target"),
                 f"ls={ls}")


def completion_pool(label):
    """Poll dumps for the completion popup; scroll the popup once
    when the dynamic row shows but the static row is below the
    visible rows (label-sorted window buried it, 2026-12-21)."""
    # Order is builtin -> plugin static -> plugin dynamic, and the
    # window shows ~4 rows: on device 示例静态符号 was the last
    # visible row with 示例动态补全 just below the fold. Poll for
    # the static row, then scroll the popup to reveal dynamic.
    # (Waiting for dynamic first timed out and the symbol-bar
    # fallback swipe dismissed the popup, 2026-12-21.)
    pool = poll_dump(label, "示例静态符号", tries=5)
    print(label, "texts", texts(pool)[:40], flush=True)
    for _ in range(3):
        if b.has("示例动态补全", pool):
            break
        anchor = (b.pos("示例静态符号", pool, exact=True)
                  or b.pos("示例动态补全", pool, exact=True))
        if not anchor:
            break
        vd.swipe(anchor[0], anchor[1], anchor[0], anchor[1] - 70, 0.8)
        pool = poll_dump(label + "_scrolled", "示例动态补全",
                         tries=4)
        print(label, "scrolled texts", texts(pool)[:40], flush=True)
    return pool


def save_entry(label):
    sh(f"input -d {vd.display_id} keycombination 113 47")
    time.sleep(1.0)
    content = sh(f"cat {BASE}/源代码/初始代码.t")
    if label not in content:
        vd.tap(388, 25, 1.6)
        pool = b.dump_valid("dots_save_completion")
        b.tap_text("保存", pool, 1.8, exact=True)
        content = sh(f"cat {BASE}/源代码/初始代码.t")
    print("entry after", label, content, flush=True)
    return content


def type_on_fresh_line(text):
    """Refocus the editor, go to document end, type on a fresh
    line, and verify the text is visible in the editor dump.
    Retries with a tap into the document body when focus was
    lost (save/dots-menu path)."""
    for attempt in range(3):
        if attempt:
            vd.tap(150, 300, 1.0)
        b.key(123, 0.5)  # MOVE_END
        b.key(66, 0.8)   # ENTER
        p2.type_text(text)
        time.sleep(1.2)
        pool = raw_dump(f"typed_{text}_{attempt}")
        landed = any(text in t for t in texts(pool))
        print("typed", text, attempt, "landed", landed, flush=True)
        if landed:
            return pool
    return pool


def completion():
    pool = b.open_project(NAME)
    # Caret to a fresh line at document end.
    vd.tap(150, 190, 1.0)
    b.key(123, 0.5)  # MOVE_END
    b.key(66, 0.8)   # ENTER
    p2.type_text("shili")
    time.sleep(1.5)
    pool = completion_pool("completion_shili")
    if not b.has("示例动态补全", pool) and not b.has("示例静态符号", pool):
        # Invoke via symbol-bar 补全 button (swipe bar left).
        for _ in range(10):
            p = b.pos("补全", pool, exact=True, ymin=760)
            print("completion btn", p, flush=True)
            if p and p[0] < 340:
                vd.tap(p[0], p[1], 2.0)
                break
            vd.swipe(300, 877, 180, 877, 0.8)
            pool = raw_dump("completion_bar")
        pool = completion_pool("completion_invoked")
    b.snap("plugexec_completion_light")
    item("dynamic_completion_candidate",
         b.has("示例动态补全", pool)
         and probe_has("dynamic_completion invoke id=" + PLUGIN_ID),
         texts(pool)[:30])
    item("static_completion_candidate",
         b.has("示例静态符号", pool)
         and probe_has("static_completion registered id=" + PLUGIN_ID),
         texts(pool)[:30])
    # Static candidate must be insertable, not only visible.
    # Scrolling to reveal dynamic may have pushed static out of
    # the window; scroll back before tapping it. Candidate
    # presence items above already recorded both.
    if not b.has("示例静态符号", pool) and b.has("示例动态补全", pool):
        dyn = b.pos("示例动态补全", pool, exact=True)
        if dyn:
            vd.swipe(dyn[0], dyn[1] - 70, dyn[0], dyn[1], 0.8)
            pool = poll_dump("completion_static_back", "示例静态符号",
                             tries=4)
    if b.has("示例静态符号", pool):
        b.tap_text("示例静态符号", pool, 1.8, exact=True)
        content = save_entry("示例静态符号")
        item("static_completion_insert",
             "示例静态符号" in content,
             content.replace(chr(10), " | ")[-200:])
    else:
        item("static_completion_insert", False, "no static candidate")
    # Dynamic candidate on a fresh line. Static insert + save
    # can drop editor focus, so refocus and verify the typed
    # text landed before judging the candidate (2026-12-21:
    # second shili never reached the document).
    pool = type_on_fresh_line("shili")
    pool = completion_pool("completion_shili2")
    if b.has("示例动态补全", pool):
        b.tap_text("示例动态补全", pool, 1.8, exact=True)
        content = save_entry("示例动态补全")
        item("dynamic_completion_insert",
             "示例动态补全" in content,
             content.replace(chr(10), " | ")[-200:])
    else:
        item("dynamic_completion_insert", False, "no candidate")
    # Builtin completion regression: pinyin prefix for 变量.
    # Require an exact candidate row 变量 (the detail 变量声明
    # is not exposed in popup semantics, 2026-12-21 frame) plus
    # the typed prefix in the document; substring 变量 alone
    # also matches document text (weak evidence).
    type_on_fresh_line("bianliang")
    pool = poll_dump("completion_builtin", "变量", tries=6)
    print("builtin completion texts", texts(pool)[:40], flush=True)
    item("builtin_completion_no_regress",
         b.pos("变量", pool, exact=True) is not None
         and any("bianliang" in t for t in texts(pool)),
         texts(pool)[:30])
    b.key(111, 0.5)


def set_field(pool, old_value, new_value):
    cands = sorted((bb for t, bb, _ in pool if t == old_value),
                   key=lambda bb: bb[1])
    print("field", old_value, cands, flush=True)
    if not cands:
        return False
    bb = cands[0]
    vd.tap((bb[0] + bb[2]) / 2, (bb[1] + bb[3]) / 2, 1.2)
    b.key(123, 0.5)  # MOVE_END
    for _ in range(12):
        b.key(67, 0.12)  # DEL
    p2.type_text(new_value)
    time.sleep(0.8)
    return True


def template_create():
    sh(f"rm -rf {TPL_BASE}")
    pool = None
    for attempt in range(3):
        b.launch_home()
        vd.tap(351, 838, 1.5)
        pool = b.dump_valid("tpl_sheet")
        b.tap_text("创建工程", pool, 1.8, exact=False,
                   fallback=(205, 664))
        pool = b.dump_valid("tpl_create")
        if b.has("工程名称", pool) or b.has("工程类型", pool):
            break
    vd.tap(250, 169, 1.6)  # 工程类型 value area
    pool = b.dump_valid("tpl_types")
    print("types", texts(pool)[:25], flush=True)
    if not b.has("示例工程", pool):
        vd.swipe(205, 600, 205, 300, 1.1)
        pool = b.dump_valid("tpl_types_scroll")
        print("types scrolled", texts(pool)[:25], flush=True)
    item("template_type_listed", b.has("示例工程", pool),
         texts(pool)[:25])
    b.tap_text("示例工程", pool, 1.8, exact=False)
    pool = b.dump_valid("tpl_form")
    print("tpl form", texts(pool)[:25], flush=True)
    b.snap("plugexec_template_form_light")
    item("template_form_fields",
         b.has("示例空工程", pool) and b.has("工程名称", pool)
         and b.has("软件名称", pool),
         texts(pool)[:25])
    set_field(pool, "我的示例工程", TPL)
    pool = b.dump_valid("tpl_named")
    set_field(pool, "我的应用", "PlugApp1221")
    pool = b.dump_valid("tpl_named2")
    print("tpl named", texts(pool)[:25], flush=True)
    b.tap_text("创建", pool, 2.5, exact=True, fallback=(205, 720))
    time.sleep(2.0)
    ls = sh(f"find {TPL_BASE} -maxdepth 3 -type f 2>/dev/null")
    readme = sh(f"cat {TPL_BASE}/README.md 2>/dev/null")
    entry = sh(f"cat {TPL_BASE}/源代码/初始代码.t 2>/dev/null")
    print("tpl ls", ls, "\nreadme\n", readme, "\nentry\n", entry,
          flush=True)
    item("template_files_copied",
         "README.md" in ls and "初始代码.t" in ls
         and probe_has("template_copy ok files=2"),
         ls.replace("\n", " | ")[:300])
    item("template_placeholders_substituted",
         "PlugApp1221" in readme and TPL in readme
         and "PlugApp1221" in entry
         and "{{app_name}}" not in readme + entry
         and "{{project_name}}" not in readme + entry,
         (readme + " || " + entry).replace("\n", " | ")[:400])
    pool = b.dump_valid("tpl_editor")
    b.snap("plugexec_template_editor_light")
    print("tpl editor", texts(pool)[:15], flush=True)


def web_preview():
    sh(f"rm -rf {WEB_BASE}")
    pool = None
    for attempt in range(3):
        b.launch_home()
        vd.tap(351, 838, 1.5)
        pool = b.dump_valid("web_sheet")
        b.tap_text("创建工程", pool, 1.8, exact=False,
                   fallback=(205, 664))
        pool = b.dump_valid("web_create")
        if b.has("工程名称", pool):
            break
    vd.tap(250, 169, 1.6)
    pool = b.dump_valid("web_types")
    print("web types", texts(pool)[:20], flush=True)
    b.tap_text("结绳网页工程", pool, 1.8, exact=False)
    pool = b.dump_valid("web_form")
    set_field(pool, "我的网页", WEB)
    pool = b.dump_valid("web_named")
    b.tap_text("创建", pool, 2.5, exact=True, fallback=(205, 720))
    time.sleep(2.0)
    ls = sh(f"ls {WEB_BASE} 2>/dev/null")
    item("web_ui_create", "project.json" in ls or "源代码" in ls, ls)
    tree_ls = ""
    deadline = time.time() + 90
    while time.time() < deadline:
        tree_ls = sh(f"ls {WEB_BASE}/绳包/网页基本库/ 2>/dev/null")
        if "lib.json" in tree_ls:
            break
        time.sleep(3)
    item("web_rope_materialized", "lib.json" in tree_ls, tree_ls)
    pool = b.dump_valid("web_editor")
    sh("logcat -c")
    vd.tap(252, 25, 1.5)  # 运行
    html = ""
    deadline = time.time() + 120
    while time.time() < deadline:
        html = sh(f"ls {WEB_BASE}/build/ 2>/dev/null")
        if "index.html" in html:
            break
        time.sleep(3)
    item("web_index_built", "index.html" in html, html)
    index_html = sh(f"cat {WEB_BASE}/build/index.html 2>/dev/null")
    item("web_index_buttons",
         "测试" in index_html and "测试2" in index_html,
         f"index.html bytes~{len(index_html)} "
         f"has_test={'测试' in index_html}")
    # Preview verdict (2026-12-21 fix): the template buttons are
    # NOT blue (default button style), so blue-pixel counting
    # proved nothing, and the final dump came back empty while
    # mid-run frames showed 测试/测试2 in place. Poll dump+frame
    # pairs and keep the BEST evidence across all of them:
    # browser chrome + WebView dump texts （测试/测试2) + frame
    # analysis relative to the frame's own background (non-bg
    # pixels, dark text pixels, wide horizontal button bands).
    # Light theme was set at scenario start; frames are light.
    best = {"nonbg": 0, "dark": 0, "bands": 0, "max_run": 0}
    chrome = False
    seen_texts = set()
    pool = []
    for wait_s in (3, 4, 5, 6, 8, 10):
        time.sleep(wait_s)
        pool = raw_dump("web_preview")
        if b.has("浏览器", pool) and b.has("前进", pool):
            chrome = True
        seen_texts.update(texts(pool))
        print("preview chrome", chrome, texts(pool)[:20],
              flush=True)
        frame = b.snap(f"plugexec_web_preview_{wait_s}")
        counts = pixel_counts(frame)
        print("preview pixels", wait_s, counts, flush=True)
        for k in best:
            best[k] = max(best[k], counts.get(k, 0))
        if (chrome and "测试" in seen_texts
                and "测试2" in seen_texts
                and best["nonbg"] > 800 and best["dark"] > 50):
            break
    item("web_preview_chrome", chrome, sorted(seen_texts)[:20])
    # Outline-style buttons give no filled band; pixel evidence is
    # non-bg + dark text pixels in the content crop, button
    # identity from the WebView dump texts.
    item("web_preview_pixels",
         chrome and best["nonbg"] > 800 and best["dark"] > 50
         and "测试" in seen_texts and "测试2" in seen_texts,
         f"best={best} seen={sorted(seen_texts)[:15]}")


def pixel_counts(frame):
    """Background-relative content analysis of the preview frame.

    No colour assumptions: the background is the frame content
    region's modal colour; content = pixels far from it. Button
    bands = row runs (>=8 consecutive rows) whose non-bg span is
    wide (>=80px), i.e. a filled rectangle, not text strokes.
    Frame is 540x1200; content below back bar, above bottom
    前进/后退 buttons."""
    counts = {"nonbg": 0, "dark": 0, "bands": 0, "max_run": 0}
    if not frame or not os.path.exists(frame):
        return counts
    import subprocess
    from collections import Counter
    # Buttons render right below the ~45dp title bar; in the
    # 540x1200 frame that is y~60-100. The old crop from y=100
    # excluded them entirely (all-zero counts, 2026-12-21).
    width, height = 540, 1040
    raw = subprocess.run(
        ["ffmpeg", "-v", "error", "-i", frame, "-vf",
         f"crop={width}:{height}:0:60,format=rgb24",
         "-f", "rawvideo", "-"],
        capture_output=True).stdout
    if len(raw) < width * height * 3:
        return counts
    # Modal colour (quantised to 16-step buckets).
    buckets = Counter()
    for i in range(0, len(raw) - 2, 3 * 7):
        buckets[(raw[i] >> 4, raw[i + 1] >> 4, raw[i + 2] >> 4)] += 1
    bg = tuple(v * 16 + 8 for v in buckets.most_common(1)[0][0])
    counts["bg"] = bg
    band_rows = 0
    for y in range(height):
        row_nonbg = 0
        run = 0
        max_run = 0
        base = y * width * 3
        for x in range(width):
            i = base + x * 3
            r, g, bl = raw[i], raw[i + 1], raw[i + 2]
            if (abs(r - bg[0]) + abs(g - bg[1])
                    + abs(bl - bg[2])) > 60:
                counts["nonbg"] += 1
                row_nonbg += 1
                run += 1
                max_run = max(max_run, run)
            else:
                run = 0
            if r < 110 and g < 110 and bl < 110:
                counts["dark"] += 1
        counts["max_run"] = max(counts["max_run"], max_run)
        if max_run >= 80 and row_nonbg >= 80:
            band_rows += 1
        else:
            if band_rows >= 8:
                counts["bands"] += 1
            band_rows = 0
    if band_rows >= 8:
        counts["bands"] += 1
    return counts


def scenario(mode="full"):
    b.try_screencap()
    if not b._screencap_ok:
        b.start_feeder()
        time.sleep(2.0)
    main_before = sh("dumpsys activity activities | "
                     "grep topResumedActivity")
    orig_theme = None
    try:
        # Projects before first launch (home list scans at start).
        sh("am force-stop com.inanib.aster")
        sh(f"rm -rf {TPL_BASE} {WEB_BASE}")
        make_project()
        b.launch_home()
        pool = b.bottom_nav("设置")
        for t, _, _ in pool:
            if t in ("默认暗色主题", "默认亮色主题", "跟随系统"):
                orig_theme = t
        print("orig theme", orig_theme, flush=True)
        b.set_theme("默认亮色主题")
        if mode != "webonly":
            install_plugin()
            editor_menu()
            file_tree_delete()
            completion()
            template_create()
            uninstall_plugin()
        if mode != "trioonly":
            web_preview()
        # Dark frame: editor of the self-created project.
        b.set_theme("默认暗色主题")
        pool = b.open_project(NAME)
        b.snap("plugexec_editor_dark")
        item("dark_frame", b.has("初始代码.t", pool), texts(pool)[:10])
    finally:
        try:
            label = {"跟随系统": "跟随系统（自有）",
                     None: "默认亮色主题"}.get(orig_theme, orig_theme)
            b.set_theme(label)
        except Exception as e:
            print("theme restore fail", e, flush=True)
        b._feeder["stop"] = True
        # Plugin cleanup if uninstall item did not land: UI first
        # was already tried; report leftover instead of hand-
        # editing the registry.
        left = sh(f"ls /sdcard/AsterIDE/Programs/{PLUGIN_ID} 2>&1")
        print("plugin leftover check", left, flush=True)
        sh(f"rm -rf {BASE} {TPL_BASE} {WEB_BASE} {RMX_PHONE} "
           "/sdcard/ui-vd.xml /sdcard/b1220-cap.png; true")
        print("cleaned; projects:",
              sh("ls /sdcard/AsterIDE/Projects"), flush=True)
        print("main_before", main_before, flush=True)
        print("main_after", sh("dumpsys activity activities | "
                               "grep topResumedActivity"),
              flush=True)
    print("ITEMS_SUMMARY", ITEMS, flush=True)
    failed = [k for k, v in ITEMS.items() if not v]
    print("PLUGEXEC1221_DONE failed=", failed, flush=True)


vd.SCENARIOS["plugexec1221"] = lambda: scenario("full")
vd.SCENARIOS["plugexec1221trio"] = lambda: scenario("trioonly")
vd.SCENARIOS["plugexec1221web"] = lambda: scenario("webonly")
for _n in ("plugexec1221", "plugexec1221trio", "plugexec1221web"):
    vd.FRAME_MARKS[_n] = []
if __name__ == "__main__":
    if len(sys.argv) < 2:
        sys.argv = [sys.argv[0], "plugexec1221"]
    vd.sh("adb", "push", os.path.expanduser(
        "~/phone-verify-inbox/scrcpy-server.jar"),
        "/data/local/tmp/scrcpy-server.jar")
    vd.main()
