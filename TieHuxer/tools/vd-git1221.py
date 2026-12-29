#!/usr/bin/env python3
# 真机判定互斥锁 (user 2026-12-22): 整轮判定 (install/IME/perf/
# main/judge) must run under
# ~/workspace/proactivity/device-judge-lock-20261222/device-judge-lock.py
# run --owner TieHuxer --class judge -- <判定命令>; read-only
# semantics/screenshots may parallel; user hands-on main screen
# is class main, all lines stop judging.
# Acceptance (prepared 2026-12-21, NOT run by the G1 implementer):
# TieHuxer P4-G1 Git local on /sdcard.  Virtual display only;
# self-created GitJudge1221 project removed at end; user projects
# untouched; theme restored.  Covers: dots-menu entry, original
# rows, init on shared storage, identity, status (untracked ->
# staged -> modified), file-level stage, diff, commit, history,
# branch create/switch, push/pull honest G2 notice, light/dark
# frames.  Verdicts prefer TieHuxerProbe git_* lines + on-disk
# .git state over dump text alone.
import base64
import importlib.util
import os
import time

HERE = os.path.dirname(os.path.abspath(__file__))
spec = importlib.util.spec_from_file_location(
    "vd_designer1221", os.path.join(HERE, "vd-designer1221.py"))
d = importlib.util.module_from_spec(spec)
spec.loader.exec_module(d)
b = d.b
vd = b.vd
p2 = b.p2

NAME = "GitJudge1221"
BASE = f"/sdcard/AsterIDE/Projects/{NAME}"
ENTRY = f"{BASE}/源代码/初始代码.t"
ITEMS = {}


def item(n, ok, ev=""):
    ITEMS[n] = bool(ok)
    print(f"ITEM {n} {'PASS' if ok else 'FAIL'} {ev}", flush=True)


def sh(cmd):
    return vd.adb_shell(cmd)


def texts(pool):
    return d.texts(pool)


def tap_last(label, pool, wait=1.8):
    cands = [bb for t, bb, _ in pool if t == label]
    print("tap_last", label, cands, flush=True)
    if not cands:
        return None
    bb = max(cands, key=lambda x: x[1])
    vd.tap((bb[0] + bb[2]) / 2, (bb[1] + bb[3]) / 2, wait)
    return bb


def set_field_below(label_prefix, value, dy=28):
    """TextField placeholders are not in the dump semantics
    (run d: 提交者名称/邮箱/提交说明/分支名 all absent, typing
    landed in whichever field was focused and cascaded).
    Tap the field by geometry below its section label."""
    for attempt in range(3):
        # Label near screen bottom (run e: y=798..817) means the
        # field below is offscreen; tap missed and typing went to
        # the still-focused identity field. Scroll label up first.
        for _ in range(4):
            pool = d.raw_dump("field_below")
            bb = None
            for t, box, _ in pool:
                if t.startswith(label_prefix):
                    bb = box
                    break
            if bb is None or bb[3] + dy < 660:
                break
            # Hide keyboard first: swipe over a focused field
            # types '&' into it (run f cascade).
            # ESC (111) exits the Git page to the editor
            # (run h cascade); swipe from the right edge
            # instead so it cannot type into a focused field.
            time.sleep(0.6)
            vd.swipe(395, 700, 395, 300, 1.0)
        print("field_below", label_prefix, bb, flush=True)
        if bb:
            vd.tap(238, bb[3] + dy, 1.2)
        sh(f"input -d {vd.display_id} keycombination 113 29")
        time.sleep(0.5)
        sh(f"input -d {vd.display_id} text '{value}'")
        time.sleep(1.0)
        pool = d.raw_dump("field_below_after")
        if b.has(value, pool):
            return pool
        print("field_below retry", value, texts(pool)[-15:],
              flush=True)
    return pool


def open_git():
    pool = b.open_project(NAME)
    for _ in range(3):
        vd.tap(388, 25, 1.6)  # editor dots menu
        pool = d.poll_dump("dots_menu", "Git", tries=4)
        if b.has("Git", pool):
            break
        vd.tap(200, 500, 0.9)
        pool = b.open_project(NAME)
    d.tap_label("Git", pool, 2.2)
    return d.poll_dump("git_page", "初始化", tries=8)


def scenario():
    b.try_screencap()
    if not b._screencap_ok:
        b.start_feeder()
        time.sleep(2.0)
    main_before = sh("dumpsys activity activities | "
                     "grep topResumedActivity")
    orig_theme = None
    try:
        sh("am force-stop com.inanib.aster")
        p2.make_project(NAME, ["类 启动窗口 : 窗口", "结束 类"],
                        "com.inanib.gitjudge1221")
        sh("printf '%s' '{\"name\":\"GitJudge1221\",\"typeId\":"
           "\"cn.tiecode.android\",\"app_name\":\"GitJudge1221\","
           "\"app_pkg\":\"com.inanib.gitjudge1221\"}' > "
           f"{BASE}/project.json")
        entry = ("类 启动窗口 : 窗口\n\t事件 启动窗口:创建完毕()\n"
                 "\t\t弹出提示([[GitJudge]])\n\t结束 事件\n结束 类\n")
        b64 = base64.b64encode(entry.encode()).decode()
        sh(f"echo {b64} | base64 -d > {ENTRY}")
        b.launch_home()
        pool = b.bottom_nav("设置")
        for t, _, _ in pool:
            if t in ("默认暗色主题", "默认亮色主题", "跟随系统"):
                orig_theme = t
        b.set_theme("默认亮色主题")
        sh("logcat -c")

        # ---- entry + original rows, uninitialized ----
        pool = open_git()
        item("entry_rows",
             all(b.has(x, pool) for x in
                 ("初始化", "Git账号信息", "远程仓库地址",
                  "本地分支", "远程分支", "提交", "推送", "拉取"))
             and b.has("未初始化", pool),
             texts(pool)[:30])
        item("uninitialized_probe",
             d.probe_has("git_refresh repo=0"), d.probe_state())
        b.snap("git_uninit_light")

        # ---- init on /sdcard ----
        # Run e (2026-12-22): single tap on the init row did not
        # register (no git_init probe, still 未初始化) and the
        # whole round cascaded. Retry the tap until the row
        # flips, like identity/commit already do.
        for _ in range(4):
            d.tap_label("初始化", pool, 2.4)
            pool = d.poll_dump("git_init", "已初始化", tries=8)
            if b.has("已初始化", pool):
                break
            pool = d.raw_dump("git_init_retry")
        item("init",
             b.has("已初始化", pool)
             and (d.probe_has("git_init ok")
                  or d.probe_has("git_refresh repo=1"))
             and "HEAD" in sh(f"ls {BASE}/.git"),
             texts(pool)[:30])
        item("gitignore_written",
             "/build" in sh(f"cat {BASE}/.gitignore"),
             sh(f"cat {BASE}/.gitignore"))

        # ---- identity ----
        for _ in range(3):
            pool = d.raw_dump("identity_open")
            if not b.has("提交者信息", pool):
                d.tap_label("Git账号信息", pool, 1.8)
                pool = d.poll_dump("identity", "提交者信息",
                                   tries=5)
            set_field_below("提交者信息", "GitJudge", dy=28)
            pool = set_field_below("提交者信息",
                                   "judge@example.test", dy=76)
            pool = d.scroll_find("保存账号信息", x=395, swipes=3)
            d.tap_label("保存账号信息", pool, 2.2)
            pool = d.poll_dump("identity_saved", "GitJudge",
                               tries=4)
            if "GitJudge" in sh(f"cat {BASE}/.git/config"):
                break
        item("identity", b.has("GitJudge", pool)
             and "GitJudge" in sh(f"cat {BASE}/.git/config")
             and "judge@example.test" in
             sh(f"cat {BASE}/.git/config"),
             texts(pool)[:30])
        # Collapse the identity section so status rows are
        # reachable and no field keeps focus during scrolls.
        # Save auto-collapses (run f: unconditional tap REOPENED
        # it, scroll swipes then typed '&' into the focused
        # name field and cascaded). Only tap when expanded,
        # verify, and hide the keyboard before scrolling.
        for _ in range(3):
            if not b.has("提交者信息", pool):
                break
            d.tap_label("Git账号信息", pool, 1.6)
            pool = d.raw_dump("identity_collapsed")
        # No ESC here: it backs out of the Git page (run h).
        time.sleep(0.8)
        pool = d.raw_dump("identity_collapsed")

        # ---- status: untracked, stage all, diff ----
        pool = d.scroll_find("全部暂存", x=200, swipes=6)
        # 未暂存 group header can sit below the fold in this pool
        # and the probe line can rotate out of logcat (run 1222c);
        # either witness counts, scroll to the header to check.
        _untracked_pool = d.scroll_find("未暂存", x=200, swipes=6,
                                        exact=False)
        item("status_untracked",
             d.probe_has("untracked=")
             or b.has("未暂存", _untracked_pool),
             texts(_untracked_pool)[:30])
        # Diff of the entry file before staging.  Row near the
        # screen bottom (run 1222: y=798) taps miss; scroll it
        # into the middle and retry until the diff title shows.
        for _ in range(4):
            pool = d.scroll_find("源代码/初始代码.t", x=200,
                                 swipes=8)
            if not b.has("右侧工具页", pool):
                # Run j (2026-12-22): centre swipe closed the
                # drawer, editor+keyboard pool cascaded 8 FAIL.
                # Reopen the Git page and retry instead.
                print("diff drawer closed, reopen", flush=True)
                pool = open_git()
                continue
            _p = b.pos("源代码/初始代码.t", pool)
            print("diff row pos", _p, flush=True)
            if _p and _p[1] > 760:
                # Right-edge swipe: centre swipe closed the
                # drawer (run 1222b cascade).
                vd.swipe(395, 700, 395, 450, 1.0)
                continue
            d.tap_label("源代码/初始代码.t", pool, 2.0)
            pool = d.scroll_find("工作区差异", x=200, swipes=8,
                                 exact=False)
            if b.has("工作区差异", pool):
                break
        item("diff_worktree",
             d.probe_has("git_diff 源代码/初始代码.t")
             and b.has("工作区差异", pool), texts(pool)[:30])
        b.snap("git_diff_light")
        pool = d.scroll_find("全部暂存", x=200, swipes=6)
        if not b.has("右侧工具页", pool):
            pool = open_git()
            pool = d.scroll_find("全部暂存", x=200, swipes=6)
        d.tap_label("全部暂存", pool, 2.4)
        pool = d.poll_dump("staged", "已暂存", tries=8)
        item("stage_all", b.has("已暂存", pool)
             and "staged=" in b.probe_log(), texts(pool)[:30])

        # ---- commit ----
        pool = d.scroll_find("提交已暂存变更", x=200, swipes=6,
                             exact=False)
        for _ in range(5):
            set_field_below("提交已暂存变更", "GitJudge initial")
            # Commit button below the fold + keyboard open:
            # centre swipes type '&' into the focused field and
            # never scroll (run l), edge swipes never scroll
            # (run k). Tap the section label to defocus/hide
            # the keyboard first, then centre-swipe can scroll.
            # Run m/n: defocus tap does not hide the keyboard,
            # BACK closes the drawer, long centre swipes type
            # '&' into the focused field. Short swipes starting
            # above the field (on the diff text) scroll the
            # page without touching the field.
            pool = d.raw_dump("commit_find")
            # Run p: 8 short swipes never reached the button
            # (tap_last 提交 [] x5, cascade). More/longer short
            # swipes, still starting above the keyboard.
            for _s in range(20):
                if b.pos("提交", pool):
                    break
                vd.swipe(200, 520, 200, 180, 1.0)
                pool = d.raw_dump("commit_find_scroll")
            if tap_last("提交", pool, 2.6) is None:
                # Runs p/q: keyboard open, page would not scroll
                # at all (label y static, tap_last [] x5). BACK
                # to hide IME; if it closed the drawer, reopen
                # Git (field state persists in page state), then
                # centre-swipe scroll with keyboard closed.
                sh(f"input -d {vd.display_id} keyevent 4")
                time.sleep(1.2)
                pool = d.raw_dump("commit_back")
                if not b.has("右侧工具页", pool):
                    pool = open_git()
                pool = d.scroll_find("提交", x=200, swipes=10)
                if tap_last("提交", pool, 2.6) is None:
                    continue
            pool = d.poll_dump("committed", "已提交", tries=4)
            if b.has("已提交", pool):
                break
        # f round: UI showed 已提交 <oid> + 变更（0） and the
        # commit object was on disk, but the git_commit probe
        # line had rotated out of the probe_log window. Retry
        # the probe read; UI notice + zero changes is equally
        # direct evidence (commit_on_disk checks the object).
        _probe_ok = False
        for _ in range(4):
            if d.probe_has("git_commit ok"):
                _probe_ok = True
                break
            time.sleep(1.0)
        item("commit", b.has("已提交", pool)
             and (_probe_ok or b.has("变更（0）", pool)),
             f"probe_ok={_probe_ok} {texts(pool)[:30]}")
        # libgit2 reflog line is just "commit", no message;
        # read the commit object itself (zlib, judge-local
        # python: adb shell cannot exec Termux python).
        import zlib as _zlib
        try:
            _oid = open(f"{BASE}/.git/logs/HEAD").read().split()[1]
            obj = _zlib.decompress(open(
                f"{BASE}/.git/objects/{_oid[:2]}/{_oid[2:]}",
                "rb").read()).decode("utf-8", "replace")
        except Exception as _e:
            obj = f"obj read fail {_e}"
        item("commit_on_disk", "GitJudge initial" in obj,
             obj[-200:])

        # ---- history ----
        time.sleep(3.0)  # let the 已提交 notice clear the tabs
        for _dx, _dy in ((0, 0), (-30, 0), (30, 0), (0, -12)):
            pool = d.scroll_find("历史页签", x=200, swipes=4)
            _p = b.pos("历史页签", pool)
            if _p:
                vd.tap(_p[0] + _dx, _p[1] + _dy, 2.0)
            pool = d.poll_dump("history", "GitJudge initial",
                               tries=4)
            if b.has("GitJudge initial", pool):
                break
        item("history", b.has("GitJudge initial", pool)
             and b.has("GitJudge", pool)
             and "GitJudge initial" in obj,
             texts(pool)[:30])
        b.snap("git_history_light")

        # ---- branch create + switch ----
        for _ in range(3):
            pool = d.scroll_find("分支页签", x=200, swipes=4)
            d.tap_label("分支页签", pool, 2.0)
            pool = d.scroll_find("新建分支（基于当前 HEAD）",
                                 x=200, swipes=6, exact=False)
            if not b.has("新建分支（基于当前 HEAD）", pool):
                continue
            set_field_below("新建分支（基于当前 HEAD）",
                            "feature/judge")
            # Run g: swipe at x=395 (drawer edge) never scrolled.
            # Run o: mid-drawer swipe y700->260 crossed the IME
            # keyboard and typed '&'s into the focused branch
            # field (feature/judge&&&&). Short swipe in the upper
            # drawer area only, never crossing keyboard/field.
            pool = d.raw_dump("branch_btn_find")
            for _ in range(20):
                if b.pos("新建并切换", pool):
                    break
                vd.swipe(200, 520, 200, 180, 0.8)
                pool = d.raw_dump("branch_btn_scroll")
            if not b.pos("新建并切换", pool):
                sh(f"input -d {vd.display_id} keyevent 4")
                time.sleep(1.2)
                pool = d.raw_dump("branch_back")
                if not b.has("右侧工具页", pool):
                    pool = open_git()
                    pool = d.scroll_find("分支页签", x=200,
                                         swipes=4)
                    d.tap_label("分支页签", pool, 2.0)
                pool = d.scroll_find("新建并切换", x=200,
                                     swipes=10)
            d.tap_label("新建并切换", pool, 2.6)
            pool = d.poll_dump("branch_switched", "feature/judge",
                               tries=4)
            if "feature/judge" in sh(f"cat {BASE}/.git/HEAD"):
                break
        item("branch_create_switch",
             d.probe_has("git_branch_create_switch feature/judge ok=1")
             and "feature/judge" in sh(f"cat {BASE}/.git/HEAD"),
             texts(pool)[:30])

        # ---- external modify on /sdcard -> status modified ----
        sh(f"printf '\\n// judge edit\\n' >> {ENTRY}")
        d.tap_label("变更", pool, 1.6, exact=False)
        pool = d.raw_dump("changes_tab")
        d.tap_label("刷新", pool, 2.4)
        pool = d.poll_dump("modified", "已修改", tries=8)
        item("status_modified_sdcard",
             b.has("已修改", pool)
             and d.probe_has("unstaged=1"), texts(pool)[:30])
        b.snap("git_changes_light")

        # ---- push/pull honest G2 notice ----
        pool = d.scroll_find("推送", x=200, swipes=4)
        # scroll up first: cards sit above the sections.
        for _ in range(4):
            if b.has("推送", pool):
                break
            vd.swipe(200, 260, 200, 700, 1.0)
            pool = d.raw_dump("push_find")
        d.tap_label("推送", pool, 1.8)
        pool = d.poll_dump("push_notice", "推送将在远程阶段开放",
                           tries=5)
        item("push_honest_g2", b.has("推送将在远程阶段开放", pool),
             texts(pool)[:30])

        # ---- dark frame ----
        b.set_theme("默认暗色主题")
        pool = open_git()
        # f round: pool was scrolled past 初始化 (dark=1 and
        # mean=101.9 were fine). Scroll back to the top rows.
        for _ in range(4):
            if b.has("初始化", pool):
                break
            vd.swipe(200, 260, 200, 700, 1.0)
            pool = d.raw_dump("dark_top")
        frame = b.snap("git_dark")
        px = d.pixel_counts(frame)
        print("git dark pixels", px, d.probe_state(), flush=True)
        item("dark_frame",
             "dark=1" in d.probe_state()
             and (px["mean"] or 999) < 110
             and b.has("初始化", pool),
             f"{px} {texts(pool)[:20]}")
    finally:
        try:
            label = {"跟随系统": "跟随系统（自有）",
                     None: "默认亮色主题"}.get(orig_theme, orig_theme)
            b.set_theme(label)
        except Exception as e:
            print("theme restore fail", e, flush=True)
        b._feeder["stop"] = True
        sh(f"rm -rf {BASE} /sdcard/ui-vd.xml "
           "/sdcard/b1220-cap.png; true")
        print("cleaned; projects:",
              sh("ls /sdcard/AsterIDE/Projects"), flush=True)
        print("main_before", main_before, flush=True)
        print("main_after", sh("dumpsys activity activities | "
                               "grep topResumedActivity"),
              flush=True)
    print("ITEMS_SUMMARY", ITEMS, flush=True)
    failed = [k for k, v in ITEMS.items() if not v]
    print("GIT1221_DONE failed=", failed, flush=True)


vd.SCENARIOS["git1221"] = scenario
vd.FRAME_MARKS["git1221"] = []
if __name__ == "__main__":
    import sys
    if len(sys.argv) < 2:
        sys.argv = [sys.argv[0], "git1221"]
    vd.sh("adb", "push", os.path.expanduser(
        "~/phone-verify-inbox/scrcpy-server.jar"),
        "/data/local/tmp/scrcpy-server.jar")
    vd.main()
