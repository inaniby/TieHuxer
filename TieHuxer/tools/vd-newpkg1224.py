#!/usr/bin/env python3
# Acceptance 2026-12-24: new double packages debug-e62df43c /
# noribbon-78d4e0a6 (payload aster=4204c31, HUI merged).
# Segment 1: full designer drag round (vd-designer-drag1223,
# incl. built components visible + title_not_occluding + dark).
# Segment 2: HUI rope reference via editor dots -> 管理绳包 ->
# HuxerUI基本库 引用到当前工程, materialized copy on disk,
# then 调试打包运行 build with --hui log line.  Virtual display
# only; judge lock held by caller; self-created projects removed.
import importlib.util
import os
import re
import time

HERE = os.path.dirname(os.path.abspath(__file__))


def load(name, fn):
    spec = importlib.util.spec_from_file_location(
        name, os.path.join(HERE, fn))
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


drag = load("vd_drag1223", "vd-designer-drag1223.py")
d, h, b, vd = drag.d, drag.h, drag.b, drag.vd
item, texts, sh = d.item, d.texts, d.sh

HNAME = "HuiJudge1224"
HBASE = f"/sdcard/AsterIDE/Projects/{HNAME}"


def tap_exact(label, pool, wait=1.8):
    p = b.pos(label, pool, exact=True)
    print("tap", label, p, flush=True)
    if p:
        vd.tap(p[0], p[1], wait)
    return p


def hui_segment():
    d.NAME = HNAME
    d.BASE = HBASE
    d.ENTRY = f"{HBASE}/源代码/初始代码.t"
    h.ANAME = HNAME
    pkg = None
    try:
        sh(f"rm -rf {HBASE}; true")
        pool = h.open_create()
        if not b.has("结绳安卓工程", pool):
            pool = h.select_type(pool, "结绳安卓工程")
        h.edit_labeled(pool, "工程名称", HNAME)
        pool = h.submit_create()
        print("hui after create", texts(pool)[:16], flush=True)
        item("hui_project_created",
             "类 启动窗口" in d.read_entry().decode("utf-8", "replace"),
             texts(pool)[:10])
        # Not referenced by default.
        before = sh(f"ls {HBASE}/绳包/ 2>/dev/null")
        item("hui_not_default", "HuxerUI基本库" not in before,
             f"绳包={before!r}")
        # Editor dots -> 管理绳包.
        pool = b.open_project(HNAME)
        for attempt in range(5):
            more = b.pos("更多", pool, exact=True)
            if more:
                vd.tap(more[0], more[1], 1.8)
            else:
                vd.tap(388, 25, 1.8)
            pool = d.raw_dump("hui_dots")
            if b.has("管理绳包", pool):
                break
            print("hui dots retry", attempt, texts(pool)[:8],
                  flush=True)
        print("hui dots", texts(pool)[:25], flush=True)
        tap_exact("管理绳包", pool, 2.2)
        pool = d.poll_dump("hui_rope_page", "绳包管理", tries=8)
        item("hui_rope_page_open", b.has("绳包管理", pool),
             texts(pool)[:14])
        # Scroll until HuxerUI基本库 card visible.
        for i in range(10):
            if b.has("HuxerUI基本库", pool):
                break
            vd.swipe(205, 700, 205, 300, 1.0)
            pool = d.raw_dump(f"hui_rope_scroll{i}")
        print("hui card pool", texts(pool)[:30], flush=True)
        item("hui_card_visible", b.has("HuxerUI基本库", pool),
             texts(pool)[:20])
        # Tap the 引用到当前工程 button nearest below the card.
        card = b.pos("HuxerUI基本库", pool, exact=True)
        cands = [(t, bb) for t, bb, _ in pool
                 if t == "引用到当前工程"]
        print("hui ref cands", cands, "card", card, flush=True)
        tapped = False
        if card and cands:
            below = [bb for _, bb in cands if bb[1] >= card[1] - 5]
            bb = min(below or [bb for _, bb in cands],
                     key=lambda x: abs(x[1] - card[1]))
            vd.tap((bb[0] + bb[2]) / 2, (bb[1] + bb[3]) / 2, 2.2)
            tapped = True
        pool = d.raw_dump("hui_after_ref")
        print("hui after ref", texts(pool)[:25], flush=True)
        disk = sh(f"find {HBASE}/绳包/HuxerUI基本库 -type f | wc -l; "
                  f"ls {HBASE}/绳包/HuxerUI基本库/")
        print("hui disk", disk, flush=True)
        count = 0
        m = re.search(r"^\s*(\d+)", disk)
        if m:
            count = int(m.group(1))
        item("hui_materialized",
             tapped and count >= 24 and "lib.json" in disk
             and "绳包.json" in disk and "源代码" in disk,
             f"files={count} disk={disk[:200]!r}")
        # Back to editor, build 调试打包运行 (must pass --hui).
        pool = d.poll_dump("hui_back", "‹编辑器", tries=5)
        if b.has("‹编辑器", pool):
            tap_exact("‹编辑器", pool, 1.8)
        else:
            b.key(4, 1.2)
        pool = b.open_project(HNAME)
        for _ in range(3):
            if b.has("运行配置", pool):
                break
            if b.has("退出选择", pool):
                tap_exact("退出选择", pool, 1.2)
            else:
                b.key(4, 0.8)
            pool = d.raw_dump("hui_editor")
        before_done = len(h.probe_lines("build_done"))
        h.run_config("调试打包运行", None)
        line = h.wait_probe_new("build_done", before_done, 420)
        # Capture probe log NOW: handle_install floods logcat and
        # rotates TieHuxerProbe lines out (huifix1224 FAIL).
        tail = b.probe_log()
        meta = sh(f"cat {HBASE}/project.json 2>&1")
        m = re.search(r'"app_pkg"\s*:\s*"([^"]+)"', meta)
        if m:
            pkg = m.group(1)
        if line and "ok=1" in line and pkg:
            b.handle_install(pkg, 240)
        print("hui build line", line, "pkg", pkg, flush=True)
        print("hui tail hui lines",
              [ln for ln in tail.splitlines() if "HUI" in ln
               or "HuxerUI" in ln or "hui_" in ln][-4:], flush=True)
        apk_ls = sh(f"ls {HBASE}/build/outputs/generateApk/debug/ "
                    "2>&1")
        item("hui_build_ok",
             bool(line) and "ok=1" in line and ".apk" in apk_ls,
             f"probe={line} ls={apk_ls[:160]}")
        item("hui_build_hui_flag",
             "hui_build_flag=1" in tail
             or "HuxerUI基本库已引用，构建 --hui" in tail,
             [ln for ln in tail.splitlines()
              if "HuxerUI" in ln][-2:])
        if pkg:
            sh(f"pm uninstall {pkg}; true")
    finally:
        try:
            if pkg:
                sh(f"pm uninstall {pkg}; true")
            sh(f"rm -rf {HBASE}; true")
            print("projects_after_hui",
                  sh("ls /sdcard/AsterIDE/Projects"), flush=True)
        except Exception as e:
            print("hui cleanup", e, flush=True)


def scenario():
    drag.scenario()
    hui_segment()
    failed = [k for k, v in d.ITEMS.items() if not v]
    print(f"NEWPKG1224_DONE items={len(d.ITEMS)} failed={failed}",
          flush=True)
    return 1 if failed else 0


if __name__ == "__main__":
    import sys
    vd.SCENARIOS["newpkg1224"] = scenario
    vd.FRAME_MARKS["newpkg1224"] = []
    sys.argv = [sys.argv[0], "newpkg1224"]
    vd.sh("adb", "push", os.path.expanduser(
        "~/phone-verify-inbox/scrcpy-server.jar"),
        "/data/local/tmp/scrcpy-server.jar")
    vd.main()
