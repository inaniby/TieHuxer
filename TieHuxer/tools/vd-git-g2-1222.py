#!/usr/bin/env python3
# 真机判定互斥锁 (user 2026-12-22): 整轮判定包锁运行
# device-judge-lock.py run --owner TieHuxer --class judge -- <cmd>.
# P4-G2 Git remote acceptance: file:// bare remote created with
# Termux git on /sdcard; clone/fetch/push(rejected+ok)/pull FF;
# HTTPS token save/clear via SecureStorage None tier (dummy
# token, must never appear in probe log) + HTTPS push failure
# honesty.  Virtual display only; self-created projects/remote
# removed at end; user projects untouched; theme restored.
import base64
import importlib.util
import os
import time

HERE = os.path.dirname(os.path.abspath(__file__))
spec = importlib.util.spec_from_file_location(
    "vd_git1221", os.path.join(HERE, "vd-git1221.py"))
g = importlib.util.module_from_spec(spec)
spec.loader.exec_module(g)
d = g.d
b = d.b
vd = b.vd
p2 = b.p2

NAME = "GitG2Judge"
BASE = f"/sdcard/AsterIDE/Projects/{NAME}"
CLONE = "/sdcard/AsterIDE/Projects/GitG2Remote"
BARE = "/sdcard/AsterIDE/GitG2Remote.git"
ITEMS = {}


def item(n, ok, ev=""):
    ITEMS[n] = bool(ok)
    print(f"ITEM {n} {'PASS' if ok else 'FAIL'} {ev}", flush=True)


def sh(cmd):
    return vd.adb_shell(cmd)


def termux(cmd):
    # The judge script itself runs in Termux, which has git;
    # adb shell (sh) does not.  Bare-remote setup/advance must
    # run here, not through sh().
    import subprocess
    out = subprocess.run(["bash", "-c", cmd], capture_output=True,
                         text=True)
    print("termux:", cmd[:80], out.returncode,
          (out.stdout + out.stderr)[-200:], flush=True)
    return out.stdout


def texts(pool):
    return d.texts(pool)


def open_git(name=NAME):
    g.NAME = name
    pool = b.open_project(name)
    for _ in range(3):
        vd.tap(388, 25, 1.6)
        pool = d.poll_dump("dots_menu", "Git", tries=4)
        if b.has("Git", pool):
            break
        vd.tap(200, 500, 0.9)
        pool = b.open_project(name)
    d.tap_label("Git", pool, 2.2)
    return d.poll_dump("git_page", "初始化", tries=8)


def scroll_top(pool):
    for _ in range(5):
        if b.has("初始化", pool):
            break
        vd.swipe(200, 260, 200, 700, 1.0)
        pool = d.raw_dump("scroll_top")
    return pool


def ensure_git(name=NAME):
    pool = d.raw_dump("ensure_git")
    if b.has("右侧工具页", pool) and b.has("初始化", pool):
        return pool
    return open_git(name)


def collapse_remote(pool):
    # Expanded 远程 section pushes 远程分支/cards below the fold
    # (run3 fetch/push taps landed nowhere).  Collapse it first.
    pool = scroll_top(pool)
    if b.has("远程仓库（origin）", pool):
        d.tap_label("远程仓库地址", pool, 1.6)
        pool = d.raw_dump("remote_collapsed")
    return pool


def tap_card(label, pool, name=NAME):
    pool = collapse_remote(ensure_git(name))
    pool = d.scroll_find(label, x=200, swipes=6)
    d.tap_label(label, pool, 3.0)
    return d.raw_dump("card_tapped")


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
        # Bare remote + seed commit via Termux git.
        sh(f"rm -rf {BARE} /data/data/com.termux/files/home/g2seed "
           f"{CLONE}")
        termux(
            "git config --global --add safe.directory '*' ; "
            f"git init --bare -b master {BARE} && "
            "git clone -q " + BARE + " ~/g2seed && "
            "cd ~/g2seed && git config user.name Seed && "
            "git config user.email seed@example.test && "
            "printf 'seed-v1\\n' > seed.txt && git add . && "
            "git commit -qm 'seed v1' && git push -q origin master "
            "&& git rev-parse HEAD")
        p2.make_project(NAME, ["类 启动窗口 : 窗口", "结束 类"],
                        "com.inanib.gitg2judge")
        sh("printf '%s' '{\"name\":\"GitG2Judge\",\"typeId\":"
           "\"cn.tiecode.android\",\"app_name\":\"GitG2Judge\","
           "\"app_pkg\":\"com.inanib.gitg2judge\"}' > "
           f"{BASE}/project.json")
        b.launch_home()
        pool = b.bottom_nav("设置")
        for t, _, _ in pool:
            if t in ("默认暗色主题", "默认亮色主题", "跟随系统"):
                orig_theme = t
        b.set_theme("默认亮色主题")
        sh("logcat -c")

        pool = open_git()
        item("entry_rows",
             all(b.has(x, pool) for x in
                 ("初始化", "远程仓库地址", "远程分支", "推送", "拉取"))
             and not b.has("推送将在远程阶段开放", pool),
             texts(pool)[:30])

        # init + identity + initial commit
        for _ in range(4):
            d.tap_label("初始化", pool, 2.4)
            pool = d.poll_dump("git_init", "已初始化", tries=8)
            if b.has("已初始化", pool):
                break
            pool = d.raw_dump("git_init_retry")
        item("init", b.has("已初始化", pool), texts(pool)[:20])
        for _ in range(3):
            pool = scroll_top(d.raw_dump("identity_open"))
            if not b.has("提交者信息", pool):
                d.tap_label("Git账号信息", pool, 1.8)
                pool = d.poll_dump("identity", "提交者信息", tries=5)
            g.set_field_below("提交者信息", "GitJudge", dy=28)
            g.set_field_below("提交者信息", "judge@example.test",
                              dy=76)
            pool = d.scroll_find("保存账号信息", x=200, swipes=4)
            d.tap_label("保存账号信息", pool, 2.2)
            if "GitJudge" in sh(f"cat {BASE}/.git/config"):
                break
        item("identity", "GitJudge" in sh(f"cat {BASE}/.git/config"))
        pool = d.scroll_find("全部暂存", x=200, swipes=8)
        d.tap_label("全部暂存", pool, 2.4)
        pool = d.scroll_find("提交已暂存变更", x=200, swipes=6,
                             exact=False)
        for _ in range(5):
            g.set_field_below("提交已暂存变更", "GitG2 initial")
            pool = d.raw_dump("commit_find")
            for _s in range(20):
                if b.pos("提交", pool):
                    break
                vd.swipe(200, 520, 200, 180, 1.0)
                pool = d.raw_dump("commit_find_scroll")
            if g.tap_last("提交", pool, 2.6) is None:
                sh(f"input -d {vd.display_id} keyevent 4")
                time.sleep(1.2)
                pool = d.raw_dump("commit_back")
                if not b.has("右侧工具页", pool):
                    pool = open_git()
                pool = d.scroll_find("提交", x=200, swipes=10)
                if g.tap_last("提交", pool, 2.6) is None:
                    continue
            pool = d.poll_dump("committed", "已提交", tries=4)
            if b.has("已提交", pool):
                break
        item("commit", b.has("已提交", pool), texts(pool)[:20])

        # ---- remote address (file:// bare) ----
        pool = scroll_top(d.raw_dump("remote_open"))
        d.tap_label("远程仓库地址", pool, 1.8)
        pool = d.poll_dump("remote", "保存远程地址", tries=5)
        g.set_field_below("远程仓库（origin）",
                          f"file://{BARE}", dy=28)
        pool = d.scroll_find("保存远程地址", x=200, swipes=4)
        d.tap_label("保存远程地址", pool, 2.4)
        pool = d.poll_dump("remote_saved", "远程地址已保存", tries=5)
        item("remote_save",
             d.probe_has("git_remote ok=1")
             and BARE in sh(f"cat {BASE}/.git/config"),
             texts(pool)[:20])

        # ---- fetch ----
        for _ in range(3):
            pool = collapse_remote(ensure_git())
            pool = d.scroll_find("远程分支", x=200, swipes=6)
            if not b.has("右侧工具页", pool):
                continue
            d.tap_label("远程分支", pool, 1.8)
            pool = d.poll_dump("remote_branches", "获取远程更新",
                               tries=5)
            if b.has("获取远程更新", pool):
                break
        d.tap_label("获取远程更新", pool, 3.0)
        pool = d.poll_dump("fetched", "已获取远程更新", tries=8)
        item("fetch",
             d.probe_has("git_fetch ok=1")
             and b.has("origin/master", pool),
             texts(pool)[:30])

        # ---- push unrelated history: honest rejection ----
        pool = tap_card("推送", pool)
        pool = d.poll_dump("push_rejected", "拒绝", tries=8)
        item("push_rejected_honest",
             d.probe_has("git_push ok=0")
             and (b.has("推送被远程拒绝", pool)
                  or b.has("拒绝", pool)),
             texts(pool)[:30])

        # ---- clone file:// into Projects/GitG2Remote ----
        pool = scroll_top(ensure_git())
        if not b.has("克隆远程仓库到工程目录", pool):
            d.tap_label("远程仓库地址", pool, 1.8)
            pool = d.poll_dump("remote2", "克隆远程仓库到工程目录",
                               tries=5)
        pool = d.scroll_find("克隆远程仓库到工程目录", x=200,
                             swipes=6, exact=False)
        g.set_field_below("克隆远程仓库到工程目录",
                          f"file://{BARE}", dy=28)
        pool = d.raw_dump("clone_btn")
        for _ in range(20):
            if b.pos("克隆", pool):
                break
            vd.swipe(200, 520, 200, 180, 0.8)
            pool = d.raw_dump("clone_btn_scroll")
        d.tap_label("克隆", pool, 3.0)
        pool = d.poll_dump("cloned", "已克隆到", tries=8)
        item("clone",
             d.probe_has("git_clone ok=1")
             and "seed-v1" in sh(f"cat {CLONE}/seed.txt"),
             texts(pool)[:20])

        # ---- token vault (dummy token, never in probe log) ----
        pool = scroll_top(ensure_git())
        if not b.has("保存令牌", pool):
            d.tap_label("远程仓库地址", pool, 1.8)
            pool = d.poll_dump("remote3", "保存令牌", tries=5)
        g.set_field_below("远程仓库（origin）",
                          "https://github.com/judge/private.git",
                          dy=28)
        pool = d.scroll_find("保存远程地址", x=200, swipes=4)
        d.tap_label("保存远程地址", pool, 2.4)
        pool = d.scroll_find("访问令牌", x=200, swipes=6,
                             exact=False)
        # username field is above the token field; both below the
        # 访问令牌 status line (dy 28 / 76 like identity).
        g.set_field_below("访问令牌", "judge", dy=28)
        g.set_field_below("访问令牌", "dummy-judge-token-1222",
                          dy=76)
        pool = d.scroll_find("保存令牌", x=200, swipes=6)
        d.tap_label("保存令牌", pool, 2.6)
        pool = d.poll_dump("token_saved", "令牌已保存", tries=6)
        item("token_save",
             d.probe_has("git_token saved=1")
             and "dummy-judge-token-1222" not in b.probe_log()
             and not b.has("dummy-judge-token-1222", pool),
             texts(pool)[:30])

        # ---- HTTPS push with dummy token: honest failure ----
        pool = tap_card("推送", pool)
        time.sleep(6.0)
        pool = d.raw_dump("https_push")
        item("https_push_honest_fail",
             d.probe_has("git_push ok=0")
             and not b.has("已推送", pool),
             texts(pool)[:30])

        # ---- clear token ----
        pool = scroll_top(ensure_git())
        if not b.has("清除令牌", pool):
            d.tap_label("远程仓库地址", pool, 1.8)
            pool = d.poll_dump("remote4", "清除令牌", tries=5)
        pool = d.scroll_find("清除令牌", x=200, swipes=6)
        d.tap_label("清除令牌", pool, 2.6)
        pool = d.poll_dump("token_cleared", "令牌已清除", tries=6)
        item("token_clear", d.probe_has("git_token cleared=1"),
             texts(pool)[:20])

        # ---- pull FF + push FF in the cloned project ----
        termux("cd ~/g2seed && printf 'seed-v2\\n' > seed.txt && "
               "git commit -qam 'seed v2' && "
               "git push -q origin master")
        sh("printf '%s' '{\"name\":\"GitG2Remote\",\"typeId\":"
           "\"cn.tiecode.android\",\"app_name\":\"GitG2Remote\","
           "\"app_pkg\":\"com.inanib.gitg2remote\"}' > "
           f"{CLONE}/project.json")
        pool = open_git("GitG2Remote")
        pool = tap_card("拉取", pool, "GitG2Remote")
        pool = d.poll_dump("pulled", "已拉取", tries=8)
        item("pull_ff",
             d.probe_has("git_pull ok=1")
             and "seed-v2" in sh(f"cat {CLONE}/seed.txt"),
             texts(pool)[:30])
        # identity + local commit + push
        pool = scroll_top(d.raw_dump("clone_identity"))
        if not b.has("提交者信息", pool):
            d.tap_label("Git账号信息", pool, 1.8)
            pool = d.poll_dump("identity2", "提交者信息", tries=5)
        g.set_field_below("提交者信息", "GitJudge", dy=28)
        g.set_field_below("提交者信息", "judge@example.test", dy=76)
        pool = d.scroll_find("保存账号信息", x=200, swipes=4)
        d.tap_label("保存账号信息", pool, 2.2)
        sh(f"printf 'seed-v3\\n' > {CLONE}/seed.txt")
        pool = d.scroll_find("全部暂存", x=200, swipes=8)
        d.tap_label("全部暂存", pool, 2.4)
        pool = d.scroll_find("提交已暂存变更", x=200, swipes=6,
                             exact=False)
        for _ in range(5):
            g.set_field_below("提交已暂存变更", "seed v3")
            pool = d.raw_dump("commit3_find")
            for _s in range(20):
                if b.pos("提交", pool):
                    break
                vd.swipe(200, 520, 200, 180, 1.0)
                pool = d.raw_dump("commit3_scroll")
            if g.tap_last("提交", pool, 2.6) is None:
                sh(f"input -d {vd.display_id} keyevent 4")
                time.sleep(1.2)
                pool = d.raw_dump("commit3_back")
                if not b.has("右侧工具页", pool):
                    pool = open_git("GitG2Remote")
                pool = d.scroll_find("提交", x=200, swipes=10)
                if g.tap_last("提交", pool, 2.6) is None:
                    continue
            pool = d.poll_dump("committed3", "已提交", tries=4)
            if b.has("已提交", pool):
                break
        pool = tap_card("推送", pool)
        pool = d.poll_dump("pushed", "已推送", tries=8)
        bare_head = sh(f"cat {BARE}/refs/heads/master").strip()
        local_head = sh(f"cat {CLONE}/.git/refs/heads/master") \
            .strip()
        item("push_ff",
             d.probe_has("git_push ok=1")
             and bare_head == local_head and len(bare_head) == 40,
             f"bare={bare_head} local={local_head} "
             f"{texts(pool)[:20]}")
        b.snap("git_g2_light")
    finally:
        try:
            label = {"跟随系统": "跟随系统（自有）",
                     None: "默认亮色主题"}.get(orig_theme, orig_theme)
            b.set_theme(label)
        except Exception as e:
            print("theme restore fail", e, flush=True)
        b._feeder["stop"] = True
        sh(f"rm -rf {BASE} {CLONE} {BARE} "
           "/sdcard/ui-vd.xml /sdcard/b1220-cap.png; true")
        termux("rm -rf ~/g2seed")
        print("cleaned; projects:",
              sh("ls /sdcard/AsterIDE/Projects"), flush=True)
        print("main_before", main_before, flush=True)
        print("main_after", sh("dumpsys activity activities | "
                               "grep topResumedActivity"),
              flush=True)
    print("ITEMS_SUMMARY", ITEMS, flush=True)
    failed = [k for k, v in ITEMS.items() if not v]
    print("GIT_G2_DONE failed=", failed, flush=True)


vd.SCENARIOS["git_g2"] = scenario
vd.FRAME_MARKS["git_g2"] = []
if __name__ == "__main__":
    import sys
    if len(sys.argv) < 2:
        sys.argv = [sys.argv[0], "git_g2"]
    vd.sh("adb", "push", os.path.expanduser(
        "~/phone-verify-inbox/scrcpy-server.jar"),
        "/data/local/tmp/scrcpy-server.jar")
    vd.main()
