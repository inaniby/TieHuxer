#!/usr/bin/env python3
# Acceptance 2026-12-27: script subset array/closure (residual
# plan item 4). Judge host = TieHuxer-scriptv1-debug-9e47c117.apk
# installed by the phone-side driver under the device judge lock
# (ledger record-install inside the lock, main-screen package
# restored + recorded afterwards). Virtual display only.
# Legs: import+enable example.array-closure, menu action twice
# (hits TODO/FIXME, global history 累计运行 1 -> 2), dev-mode hot
# reload with a changed word list (old closure/global history
# must not survive: 未发现标记词 + 累计运行 resets to 1, then 2),
# dev-mode off back to installed source (hits again, reset),
# array out-of-bounds named fault (index / 数组下标越界).
# Cleanup: uninstall both judge plugins, delete judge project
# and dev slot, restore dev-mode baseline + theme, baseline
# plugin enabled set verified. Helper paradigm follows
# vd-slotcrash1226.py; vd-tree1221.py chain must sit next to
# this script.
import importlib.util
import json
import os
import re
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))


def load_tree():
    for cand in (HERE, os.environ.get("VD_TOOLS", ""),
                 os.path.expanduser("~/vd-verify/tools")):
        path = os.path.join(cand, "vd-tree1221.py") if cand else ""
        if path and os.path.isfile(path):
            spec = importlib.util.spec_from_file_location(
                "vd_tree1221", path)
            mod = importlib.util.module_from_spec(spec)
            spec.loader.exec_module(mod)
            return mod
    raise SystemExit("SCRIPT1227_NO_VD_TOOLS: vd-tree1221.py "
                     "not found next to this script")


tree = load_tree()
b = tree.b
vd = b.vd
_orig_dump_valid = b.dump_valid
b.dump_valid = lambda label, tries=3: _orig_dump_valid(label, 3)

PROJ = "/sdcard/AsterIDE/Projects"
IMPORT_DIR = "/sdcard/AsterIDE/import"
PROJECT = "Script1227"
EX_ID = "example.array-closure"
EX_NAME = "数组闭包（示例插件）"
EX_TITLE = "数组闭包示例…"
OOB_ID = "example.array-oob"
OOB_NAME = "数组越界（判定插件）"
OOB_TITLE = "数组越界示例…"
DEV_MODE_FILE = "/sdcard/AsterIDE/plugins/dev-mode"
DEV_DIR = f"/sdcard/AsterIDE/plugins/dev/{EX_ID}"


def bundle_dir():
    cands = [os.environ.get("SCRIPT1227_BUNDLE", ""),
             os.path.join(HERE, "..", "script1227-bundle"),
             os.path.join(HERE, "script1227-bundle"),
             os.path.expanduser("~/script1227-bundle")]
    for cand in cands:
        if cand and os.path.isfile(
                os.path.join(cand, "array-closure.rmx")):
            return os.path.abspath(cand)
    return os.path.abspath(cands[1])


BUNDLE = bundle_dir()
ITEMS = {}


def item(n, ok, ev=""):
    ITEMS[n] = bool(ok)
    print(f"ITEM {n} {'PASS' if ok else 'FAIL'} {str(ev)[:500]}",
          flush=True)


class JudgeAbort(Exception):
    pass


def sh(cmd):
    return vd.adb_shell(cmd)


def probe_log():
    out = vd.sh("adb", "logcat", "-d", "TieHuxerProbe:I",
                "*:S").stdout or ""
    if "script_plugin" not in out:
        # Filtered dump can return only logcat headers (or the
        # lines rotated out); fall back to the -s form.
        out += b.probe_log() or ""
    return out


_bridge_seq = [0]


def bridge_notification(timeout=1.5):
    """Read app.notification via the debug semantic bridge
    (state.read app). The toast Text carries no semantics
    label, so uiautomator dumps never contain its text
    (v10 f2); the bridge state is the durable read path."""
    bridge_dir = "/sdcard/AsterIDE/.csc-bridge"
    _bridge_seq[0] += 1
    rid = f"script1227-{_bridge_seq[0]}"
    req = {"id": rid, "cmd": "state.read",
           "args": {"domain": "app"}}
    tmp = os.path.join(bridge_dir, f"req-{rid}.json.tmp")
    dst = os.path.join(bridge_dir, f"req-{rid}.json")
    resp_path = os.path.join(bridge_dir, f"resp-{rid}.json")
    try:
        os.makedirs(bridge_dir, exist_ok=True)
        with open(tmp, "w", encoding="utf-8") as fh:
            json.dump(req, fh, ensure_ascii=False)
        os.rename(tmp, dst)
    except OSError:
        return ""
    deadline = time.time() + timeout
    while time.time() < deadline:
        if os.path.exists(resp_path):
            try:
                with open(resp_path, encoding="utf-8") as fh:
                    resp = json.load(fh)
            except (OSError, ValueError):
                time.sleep(0.02)
                continue
            try:
                os.remove(resp_path)
            except OSError:
                pass
            values = (resp.get("result") or {}).get(
                "values", {})
            return values.get("notification", "") or ""
        time.sleep(0.01)
    return ""


def texts(pool):
    return [t for t, _, _ in pool]


def joined(pool):
    return " ".join(texts(pool))


def scroll_find(label, exact=False, swipes=5, up=False):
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


def scroll_top():
    for _ in range(3):
        vd.swipe(205, 300, 205, 700, 0.8)


def poll(label, needle, tries=12):
    pool = []
    for _ in range(tries):
        pool = b.dump_valid(label)
        if needle in joined(pool):
            return pool
        time.sleep(1.0)
    return pool


def go_home():
    sh(f"am start -W --display {vd.display_id} "
       "-n com.inanib.aster/.MainActivity")
    time.sleep(2.5)
    for _ in range(6):
        pool = b.dump_valid("go_home", 3)
        if b.has("搜索", pool) and b.pos("功能", pool, exact=True,
                                         ymin=820):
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


def sweep_plugin_page(tag):
    nav("插件")
    scroll_top()
    seen, stale = [], 0
    for _ in range(16):
        pool = b.dump_valid(tag)
        new = [t for t in texts(pool) if t not in seen]
        seen += new
        stale = stale + 1 if not new else 0
        if stale >= 2:
            break
        vd.swipe(205, 700, 205, 300, 1.0)
    return seen


def plugin_states(seen):
    present, enabled = set(), set()
    for t in seen:
        for suffix in ("启用", "禁用"):
            if t.endswith(suffix) and len(t) > len(suffix):
                present.add(t[:-len(suffix)])
                if suffix == "禁用":
                    enabled.add(t[:-len(suffix)])
        m = re.match(r"^([a-z][a-z0-9_.-]*\.[a-z0-9_.-]+) · ", t)
        if m:
            present.add(m.group(1))
    return present, enabled


def import_rmx(fname, plugin_name, tag):
    """Push fname to import dir, tap candidate, return approval
    pool. Retries the whole round when the card never appears."""
    local = os.path.join(BUNDLE, fname)
    if not os.path.isfile(local):
        item(tag + "_bundle_present", False, local)
        return []
    sh(f"mkdir -p {IMPORT_DIR}")
    sh(f"rm -f {IMPORT_DIR}/*.rmx; true")
    vd.sh("adb", "push", local, f"{IMPORT_DIR}/{fname}")
    pool = []
    for round_ in range(3):
        cand = None
        for attempt in range(3):
            nav("插件")
            pool = scroll_find("导入插件", exact=True)
            b.tap_text("导入插件", pool, 2.5, exact=True)
            pool = b.dump_valid(tag + "_card")
            if b.pos("刷新", pool, exact=True):
                b.tap_text("刷新", pool, 2.0, exact=True)
            for _ in range(3):
                vd.swipe(205, 300, 205, 700, 0.8)
            pool = scroll_find(fname, swipes=6)
            cand = b.pos("导入 " + fname, pool, exact=True) \
                or b.pos(fname, pool)
            print("candidate", fname, "round", round_,
                  "attempt", attempt, cand, flush=True)
            if cand:
                break
        if not cand:
            continue
        vd.tap(cand[0], cand[1], 2.5)
        for i in range(12):
            if i >= 3:
                vd.swipe(205, 700, 205, 300, 0.8)
            pool = b.dump_valid(tag + "_inspect")
            j = joined(pool)
            if "批准安装插件" in j and plugin_name in j:
                return pool
            time.sleep(1.0)
        print("approval missing, retry round", fname, round_,
              flush=True)
    item(tag + "_candidate", False, texts(pool)[:30])
    return pool


def approve_install(tag):
    pool = scroll_find("批准并安装", exact=True)
    if not b.pos("批准并安装", pool, exact=True):
        pool = scroll_find("批准并安装", exact=True, up=True)
    b.tap_text("批准并安装", pool, 3.5, exact=True)
    return poll(tag + "_done", "已安装", tries=8)


def set_enabled_by_name(name, enabled, tag):
    nav("插件")
    scroll_top()
    label = name + ("启用" if enabled else "禁用")
    want = name + ("禁用" if enabled else "启用")
    pool = scroll_find(label, exact=True)
    p = b.pos(label, pool, exact=True)
    print("switch", label, p, flush=True)
    if not p:
        # Already in the wanted state (e.g. auto-enabled).
        scroll_top()
        pool = scroll_find(want, exact=True)
        return b.pos(want, pool, exact=True) is not None
    vd.tap(p[0], p[1], 2.5)
    # Card may sit above the post-tap scroll position; restart
    # from the top before searching for the flipped label.
    scroll_top()
    pool = scroll_find(want, exact=True, swipes=6)
    return b.pos(want, pool, exact=True) is not None


def uninstall_by_name(name, tag):
    nav("插件")
    scroll_top()
    target = None
    for _ in range(14):
        pool = b.dump_valid(tag + "_find")
        name_p = b.pos(name, pool, exact=True)
        if name_p:
            cands = [((bb[0] + bb[2]) / 2, (bb[1] + bb[3]) / 2)
                     for t, bb, _ in pool if t == "卸载"
                     and name_p[1] < (bb[1] + bb[3]) / 2
                     < name_p[1] + 340]
            if cands:
                target = cands[0]
                break
        vd.swipe(205, 700, 205, 300, 1.1)
    print("uninstall target", name, target, flush=True)
    if not target:
        item(tag, False, "no 卸载 button in card")
        return False
    vd.tap(target[0], target[1], 2.0)
    pool = scroll_find("卸载并删数据", exact=True, swipes=4)
    if b.pos("卸载并删数据", pool, exact=True):
        b.tap_text("卸载并删数据", pool, 3.0, exact=True)
    scroll_top()
    pool = poll(tag + "_msg", "已卸载", tries=12)
    seen = sweep_plugin_page(tag + "_sweep")
    present, _ = plugin_states(seen)
    ok = name not in present
    item(tag, ok, f"present_has={name in present} "
                  + joined(pool)[:160])
    return ok


def menu_action(title, tag, expect_needles, toast_first=False):
    """Open judge project, dots menu, tap plugin title, poll
    notification for any expected needle. Returns (seen, hit)."""
    sh(f"rm -f {PROJ}/{PROJECT}/script1227-result.txt; true")
    pool = b.open_project(PROJECT)
    print(tag, "editor", texts(pool)[:15], flush=True)
    seen = []
    for attempt in range(3):
        p = b.pos("更多", pool, exact=True)
        if p:
            vd.tap(p[0], p[1], 2.0)
        else:
            vd.tap(390, 25, 2.0)
        pool = b.dump_valid(tag + "_dots")
        pool = scroll_find(title, exact=True, swipes=6)
        p = b.pos(title, pool, exact=True)
        print(tag, "menu item", title, attempt, p,
              texts(pool)[:25], flush=True)
        if p:
            px = int(p[0] * vd.SCALE)
            py = int(p[1] * vd.SCALE)
            print(tag, "adb tap", px, py, "display",
                  vd.display_id, flush=True)
            if toast_first:
                # Fresh probe window: earlier script_plugin
                # lines may rotate out before f3 reads them
                # (v10 f3 empty). c/d evidence already taken.
                sh("logcat -c; true")
            sh(f"input -d {vd.display_id} tap {px} {py}")
            time.sleep(0.3)
            break
        b.key(4, 1.0)
        pool = b.dump_valid(tag + "_editor_retry")
    # Toast auto-dismisses after 2.5s: dump fast (single try)
    # and also watch the durable probe log for the invoke line.
    for _ in range(24):
        # toast_first: the fault toast lives 2.5s, so dump
        # before the (durable) result file; the oob marker in
        # the result file must not short-circuit the toast hunt
        # (v9 f2 FAIL was exactly that judge bug).
        order = ("bridge", "dump", "result") if toast_first \
            else ("result", "dump")
        for step in order:
            if step == "bridge":
                notif = bridge_notification()
                if notif:
                    seen.append("BRIDGE_NOTIFICATION " + notif)
                    for needle in expect_needles:
                        if needle in notif:
                            return " ".join(seen), needle
            elif step == "result":
                result = sh(f"cat {PROJ}/{PROJECT}/"
                            "script1227-result.txt 2>/dev/null")
                if result:
                    seen.append("RESULT_FILE " + result)
                    for needle in expect_needles:
                        if needle in result:
                            return " ".join(seen), needle
            else:
                pool = _orig_dump_valid(tag + "_after", 1)
                j = joined(pool)
                seen.append(j)
                for needle in expect_needles:
                    if needle in j:
                        return " ".join(seen), needle
        time.sleep(0.25)
    print(tag, "probe_tail",
          probe_log().splitlines()[-6:], flush=True)
    return " ".join(seen), None


def dev_mode_on():
    return sh(f"cat {DEV_MODE_FILE} 2>/dev/null").strip() == "1"


def set_dev_mode(want_on, tag):
    """Toggle 插件开发模式 on the settings page (项目管理器
    group, declared by the builtin manager)."""
    if dev_mode_on() == want_on:
        return True
    for attempt in range(3):
        pool = nav("设置")
        # dev_mode lives in the builtin manager's settings
        # subpage (项目管理器 group row), not on the top page.
        p = b.pos("结绳中文系列项目管理器", pool, exact=True,
                  ymin=600)
        print(tag, "manager row", attempt, p, flush=True)
        if p:
            vd.tap(p[0], p[1], 2.0)
        pool = scroll_find("插件开发模式", exact=True, swipes=8)
        p = b.pos("插件开发模式", pool, exact=True)
        print(tag, "dev switch row", attempt, p, flush=True)
        if not p:
            continue
        # Switch sits right of the title on the same row.
        vd.tap(370, p[1], 2.5)
        if dev_mode_on() == want_on:
            return True
        # Row tap itself may be the toggle target.
        pool = scroll_find("插件开发模式", exact=True, swipes=4)
        p = b.pos("插件开发模式", pool, exact=True)
        if p:
            vd.tap(p[0], p[1], 2.5)
        if dev_mode_on() == want_on:
            return True
    return dev_mode_on() == want_on


def seed_project():
    base = f"{PROJ}/{PROJECT}"
    sh(f"rm -rf {base} /sdcard/AsterIDE/projects/{PROJECT}; true")
    sh(f"mkdir -p {base}/源代码 {base}/绳包")
    sh(f"printf 'name={PROJECT}\\ntemplate=tieapp_new_default\\n"
       f"project_type=tiecode.android\\napp_name={PROJECT}\\n"
       f"package_name=script1227.judge\\n' > {base}/project.meta")
    sh(f"printf '// TODO judge\\n// FIXME judge\\n"
       f"类 启动窗口 : 窗口\\n    事件 启动窗口:创建完毕()\\n"
       f"        弹出提示([[脚本判定]])\\n    结束 事件\\n结束 类\\n' "
       f"> {base}/源代码/初始代码.t")


def scenario():
    print("bundle", BUNDLE, flush=True)
    print("main_before", sh("dumpsys activity activities | "
                            "grep -m1 topResumedActivity"),
          flush=True)
    baseline_present, baseline_enabled = set(), set()
    orig_theme = ""
    dev_baseline = None
    installed_names = []
    try:
        seed_project()
        sh("am force-stop com.inanib.aster")
        time.sleep(1.0)
        sh("logcat -c")
        pool = b.launch_home()
        item("a0_launch", b.has("搜索", pool), texts(pool)[:15])
        pool = nav("设置")
        orig = [t for t in texts(pool) if t in
                ("默认暗色主题", "默认亮色主题", "跟随系统")]
        orig_theme = orig[0] if orig else ""
        b.set_theme("默认亮色主题")
        dev_baseline = dev_mode_on()
        print("dev_mode_baseline", dev_baseline, flush=True)
        if dev_baseline:
            ok = set_dev_mode(False, "a0_dev_off")
            item("a0_dev_mode_off_for_baseline", ok,
                 "baseline was on; turned off for installed leg")
        seen = sweep_plugin_page("baseline_sweep")
        baseline_present, baseline_enabled = plugin_states(seen)
        print("BASELINE present=", sorted(baseline_present),
              "enabled=", sorted(baseline_enabled), flush=True)
        item("a0_baseline_recorded", True,
             f"present={sorted(baseline_present)} "
             f"enabled={sorted(baseline_enabled)}")
        for name in (EX_NAME, OOB_NAME):
            if name in baseline_present:
                uninstall_by_name(name, "a0_preclean")

        # (b) example plugin: import, approve, enable.
        pool = import_rmx("array-closure.rmx", EX_NAME, "b1")
        item("b1_approval_card",
             "批准安装插件" in joined(pool)
             and EX_NAME in joined(pool), joined(pool)[:300])
        approve_install("b1")
        installed_names.append(EX_NAME)
        enabled = set_enabled_by_name(EX_NAME, True, "b1_enable")
        item("b1_installed_enabled", enabled, EX_NAME)
        if not enabled:
            raise JudgeAbort("example not installed/enabled")

        # (c0) control: builtin 保存 menu tap must toast 已保存
        # and log dots_menu; separates tap/toast capture failure
        # from script dispatch failure.
        seen, hit = menu_action(
            "面板", "c0", ["拖动日志面板", "构建页签",
                            "日志页签", "终端页签"])
        item("c0_control_panel_opens", hit is not None,
             seen[-300:])
        b.key(4, 1.0)

        # (c) menu action twice: hits + global history grows.
        seen, hit = menu_action(
            EX_TITLE, "c1",
            ["命中 2 类标记词，首个=TODO，累计运行=1"])
        item("c1_menu_run1", hit is not None, seen[-400:])
        # Snapshot probe now: logcat rotation can drop the c1
        # invoke line before c3 reads it (v11 c3 FAIL, only
        # the c2 line survived). Accumulate unique lines.
        probe_lines = set(probe_log().splitlines())
        seen, hit = menu_action(
            EX_TITLE, "c2",
            ["命中 2 类标记词，首个=TODO，累计运行=2"])
        item("c2_menu_run2_history_grows", hit is not None,
             seen[-400:])
        probe_lines.update(probe_log().splitlines())
        probe = "\n".join(sorted(probe_lines))
        item("c3_probe_invoke_ok",
             probe.count(f"script_plugin invoke id={EX_ID}") >= 2
             and "ok=1" in probe,
             [ln for ln in probe.splitlines()
              if "script_plugin" in ln][-4:])

        # (d) dev-mode hot reload: changed word list, old
        # closure/global history must not survive.
        sh(f"mkdir -p {DEV_DIR}")
        vd.sh("adb", "push",
              os.path.join(BUNDLE, "dev-main.t"),
              f"{DEV_DIR}/main.t")
        ok = set_dev_mode(True, "d1_dev_on")
        item("d1_dev_mode_on", ok, f"file={dev_mode_on()}")
        if not ok:
            raise JudgeAbort("dev mode not turned on")
        seen, hit = menu_action(
            EX_TITLE, "d2",
            ["未发现标记词，累计运行=1"])
        item("d2_hot_reload_new_source_no_residual",
             hit is not None, seen[-400:])
        seen, hit = menu_action(
            EX_TITLE, "d3",
            ["未发现标记词，累计运行=2"])
        item("d3_hot_reload_history_grows", hit is not None,
             seen[-400:])
        probe = probe_log()
        item("d4_probe_dev_loaded",
             f"script_plugin loaded id={EX_ID} dev=1" in probe,
             [ln for ln in probe.splitlines()
              if "script_plugin loaded" in ln][-4:])

        # (e) dev-mode off: back to installed source, reset.
        ok = set_dev_mode(False, "e1_dev_off")
        item("e1_dev_mode_off", ok, f"file={dev_mode_on()}")
        seen, hit = menu_action(
            EX_TITLE, "e2",
            ["命中 2 类标记词，首个=TODO，累计运行=1"])
        item("e2_back_to_installed_source", hit is not None,
             seen[-400:])

        # (f) out-of-bounds named fault.
        pool = import_rmx("array-oob.rmx", OOB_NAME, "f1")
        item("f1_oob_approval_card",
             "批准安装插件" in joined(pool)
             and OOB_NAME in joined(pool), joined(pool)[:300])
        approve_install("f1")
        installed_names.append(OOB_NAME)
        enabled = set_enabled_by_name(OOB_NAME, True, "f1_enable")
        item("f1_oob_installed_enabled", enabled, OOB_NAME)
        if not enabled:
            raise JudgeAbort("oob plugin not installed/enabled")
        seen, hit = menu_action(
            OOB_TITLE, "f2",
            ["插件运行故障（index）数组下标越界：5（长度 2）"],
            toast_first=True)
        item("f2_oob_invoke_reached",
             "oob-before" in seen or hit is not None
             or "oob-before" in sh(
                 f"cat {PROJ}/{PROJECT}/"
                 "script1227-result.txt 2>/dev/null"),
             seen[-300:])
        item("f2_oob_named_fault",
             hit is not None and "oob-before" not in hit,
             seen[-500:])
        probe = ""
        for _ in range(10):
            probe = probe_log()
            if "fault=index" in probe:
                break
            time.sleep(2.0)
        item("f3_probe_fault_index",
             f"script_plugin invoke id={OOB_ID}" in probe
             and "fault=index" in probe,
             [ln for ln in probe.splitlines()
              if "script_plugin invoke" in ln][-4:])
    except JudgeAbort as exc:
        print("JUDGE_ABORT", exc, flush=True)
    finally:
        cleanup_ok = True
        for name in list(installed_names):
            if not uninstall_by_name(
                    name, "h1_uninstall_" + name[:4]):
                cleanup_ok = False
        item("h1_cleanup_uninstalled", cleanup_ok,
             f"installed={installed_names}")
        if dev_baseline is not None and \
                dev_mode_on() != dev_baseline:
            ok = set_dev_mode(dev_baseline, "h2_dev_restore")
            if not ok:
                # File-level restore as last resort, named.
                if dev_baseline:
                    sh(f"mkdir -p /sdcard/AsterIDE/plugins; "
                       f"printf '1\\n' > {DEV_MODE_FILE}")
                else:
                    sh(f"rm -f {DEV_MODE_FILE}; true")
                print("dev_mode restored by file fallback",
                      flush=True)
        item("h2_dev_mode_baseline_restored",
             dev_baseline is None
             or dev_mode_on() == dev_baseline,
             f"baseline={dev_baseline} now={dev_mode_on()}")
        sh(f"rm -rf {PROJ}/{PROJECT} "
           f"/sdcard/AsterIDE/projects/{PROJECT} {DEV_DIR} "
           f"{IMPORT_DIR}/array-closure.rmx "
           f"{IMPORT_DIR}/array-oob.rmx /sdcard/ui-vd.xml; true")
        item("h3_judge_project_deleted",
             not sh(f"ls {PROJ}/{PROJECT} 2>/dev/null"), PROJECT)
        seen = sweep_plugin_page("final_sweep")
        present, enabled = plugin_states(seen)
        judge_left = [n for n in (EX_NAME, OOB_NAME)
                      if n in present]
        baseline_kept = baseline_enabled <= enabled | \
            {EX_NAME, OOB_NAME}
        item("h4_baseline_restored",
             not judge_left and baseline_kept,
             f"judge_left={judge_left} "
             f"enabled_now={sorted(enabled)} "
             f"baseline_enabled={sorted(baseline_enabled)}")
        if orig_theme:
            b.set_theme(orig_theme)
        print("projects_after", sh(f"ls {PROJ}"), flush=True)
        print("main_after", sh("dumpsys activity activities | "
                               "grep -m1 topResumedActivity"),
              flush=True)
    failed = [k for k, v in ITEMS.items() if not v]
    print(f"SCRIPT1227_DONE items={len(ITEMS)} "
          f"failed={failed}", flush=True)


vd.SCENARIOS["script1227"] = scenario
vd.FRAME_MARKS["script1227"] = []
if __name__ == "__main__":
    sys.argv = [sys.argv[0], "script1227"]
    vd.sh("adb", "push", os.path.expanduser(
        "~/phone-verify-inbox/scrcpy-server.jar"),
        "/data/local/tmp/scrcpy-server.jar")
    vd.main()
