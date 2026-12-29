#!/usr/bin/env python3
# P4-G3 Git advanced acceptance, CSC-bridge driven (identifier
# activate + setText), virtual display, judge lock held by
# caller.  Local repo only: hunk staging, blame, stash
# save/pop, merge conflict -> resolve ours -> continue,
# clean rebase, merge conflict -> abort (two-step confirm).
# Self-created project removed; user projects untouched;
# theme restored.  Verdicts prefer git_* probes + on-disk
# .git/file state over dump text alone.
import importlib.util
import json
import os
import subprocess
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

BRIDGE = "/sdcard/AsterIDE/.csc-bridge"
NAME = "GitG3Judge"
BASE = f"/sdcard/AsterIDE/Projects/{NAME}"
G3 = f"{BASE}/g3.txt"
ITEMS = {}
_seq = [0]


def item(n, ok, ev=""):
    ITEMS[n] = bool(ok)
    print(f"ITEM {n} {'PASS' if ok else 'FAIL'} {ev}", flush=True)


def sh(cmd):
    return vd.adb_shell(cmd)


def termux(cmd):
    out = subprocess.run(["bash", "-c", cmd], capture_output=True,
                         text=True)
    print("termux:", cmd[:70], out.returncode,
          (out.stdout + out.stderr)[-200:], flush=True)
    return out.stdout


def bridge(cmd, args=None, timeout=8.0):
    _seq[0] += 1
    rid = f"g3-{_seq[0]}"
    req = {"id": rid, "cmd": cmd, "args": args or {}}
    os.makedirs(BRIDGE, exist_ok=True)
    tmp = os.path.join(BRIDGE, f"req-{rid}.json.tmp")
    dst = os.path.join(BRIDGE, f"req-{rid}.json")
    resp_path = os.path.join(BRIDGE, f"resp-{rid}.json")
    with open(tmp, "w", encoding="utf-8") as fh:
        json.dump(req, fh, ensure_ascii=False)
    os.rename(tmp, dst)
    deadline = time.time() + timeout
    while time.time() < deadline:
        if os.path.exists(resp_path):
            try:
                with open(resp_path, encoding="utf-8") as fh:
                    resp = json.load(fh)
            except (OSError, ValueError):
                time.sleep(0.02)
                continue
            os.remove(resp_path)
            return resp
        time.sleep(0.01)
    return {"ok": False, "error": {"code": "timeout"}}


def act(identifier, wait=1.8):
    # Off-fold rows (branch switch, merge/rebase targets) are
    # absent from the semantic frame until scrolled into view.
    # b-round lesson: ESC + mid-screen swipe lost the Git page
    # entirely (ids collapsed to bottom nav, cascade FAILs), so
    # never ESC here; swipe inside the right drawer (x=320),
    # up for below-fold rows then down for scrolled-out tabs,
    # and if the page is gone reopen Git and retry.
    for attempt in range(9):
        resp = bridge("screen.action",
                      {"identifier": identifier,
                       "action": "activate"})
        code = (resp.get("error") or {}).get("code")
        print("act", identifier, resp.get("ok"), code,
              flush=True)
        if resp.get("ok"):
            time.sleep(wait)
            return True
        if code != "node_not_found" or attempt == 8:
            break
        ids, _ = snap_ids()
        if not any(i.startswith("csc-git-") for i in ids):
            print("act page lost, reopen git", identifier,
                  sorted(ids), flush=True)
            open_git()
            continue
        if attempt in (0, 1, 4, 5):
            vd.swipe(320, 650, 320, 330, 1.1)
        else:
            vd.swipe(320, 330, 320, 650, 1.1)
    ids, _ = snap_ids()
    print("act give up", identifier, "ids=", sorted(ids),
          flush=True)
    time.sleep(wait)
    return False


def snap_ids():
    resp = bridge("screen.snapshot")
    nodes = (resp.get("result") or {}).get("nodes", [])
    return {n.get("identifier"): n for n in nodes
            if n.get("identifier")}, nodes


def set_field(identifier, value):
    for attempt in range(3):
        resp = bridge("screen.action",
                      {"identifier": identifier,
                       "action": "setText", "value": value})
        print("setText", identifier, resp.get("ok"),
              (resp.get("error") or {}).get("code"), flush=True)
        time.sleep(0.9)
        ids, _ = snap_ids()
        node = ids.get(identifier) or {}
        if value in str(node.get("value") or ""):
            return True
        bridge("screen.action",
               {"identifier": identifier, "action": "focus"})
        time.sleep(0.6)
        sh(f"input -d {vd.display_id} keycombination 113 29")
        time.sleep(0.4)
        esc = value.replace("%", "%%").replace(" ", "%s")
        sh(f"input -d {vd.display_id} text '{esc}'")
        time.sleep(0.9)
        ids, _ = snap_ids()
        node = ids.get(identifier) or {}
        if value in str(node.get("value") or ""):
            return True
    return False


def probe_lines(needle):
    return {ln for ln in b.probe_log().splitlines()
            if needle in ln}


def wait_new_probe(needle, before, tries=15):
    for _ in range(tries):
        if probe_lines(needle) - before:
            return True
        time.sleep(1.0)
    print("wait_new_probe timeout", needle,
          [ln[-110:] for ln in b.probe_log().splitlines()
           if "git_" in ln][-8:], flush=True)
    return False


def read_g3():
    with open(G3, encoding="utf-8") as fh:
        return fh.read()


def write_g3(text):
    with open(G3, "w", encoding="utf-8") as fh:
        fh.write(text)


def edit_line(index, value):
    lines = read_g3().splitlines()
    lines[index] = value
    write_g3("\n".join(lines) + "\n")


def open_git(name=NAME):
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


def ui_commit(message):
    act("csc-git-tab-changes", 1.2)
    act("csc-git-refresh", 1.8)
    before = probe_lines("git_commit ok")
    act("csc-git-stage-all", 2.0)
    set_field("csc-git-commit-message", message)
    act("csc-git-commit", 2.6)
    return wait_new_probe("git_commit ok", before)


def switch_branch(name):
    act("csc-git-tab-branches", 1.2)
    before = probe_lines(f"git_switch refs/heads/{name} ok=1")
    act(f"csc-git-switch-refs/heads/{name}", 2.2)
    return wait_new_probe(f"git_switch refs/heads/{name} ok=1", before)


def create_switch(name):
    act("csc-git-tab-branches", 1.2)
    set_field("csc-git-branch-name", name)
    before = probe_lines(f"git_branch_create_switch {name} ok=1")
    act("csc-git-branch-create-switch", 2.4)
    return wait_new_probe(
        f"git_branch_create_switch {name} ok=1", before)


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
                        "com.inanib.gitg3judge")
        sh("printf '%s' '{\"name\":\"GitG3Judge\",\"typeId\":"
           "\"cn.tiecode.android\",\"app_name\":\"GitG3Judge\","
           "\"app_pkg\":\"com.inanib.gitg3judge\"}' > "
           f"{BASE}/project.json")
        write_g3("".join(f"line-{i:02d}\n" for i in range(1, 21)))
        b.launch_home()
        pool = b.bottom_nav("设置")
        for t, _, _ in pool:
            if t in ("默认暗色主题", "默认亮色主题", "跟随系统"):
                orig_theme = t
        b.set_theme("默认亮色主题")
        sh("logcat -c")
        pool = open_git()
        ids, _ = snap_ids()
        # Pre-init the page renders only the header rows; the
        # section tabs + refresh appear once is_repo (git_page
        # rows gate), so check those after init instead.
        entry_pre = all(i in ids for i in
                        ("csc-git-init-row",
                         "csc-git-identity-row"))
        before = probe_lines("git_init ok")
        act("csc-git-init-row", 2.4)
        item("init", wait_new_probe("git_init ok", before)
             and "HEAD" in sh(f"ls {BASE}/.git"))
        ids, _ = snap_ids()
        item("entry_identifiers",
             entry_pre and all(
                 i in ids for i in
                 ("csc-git-tab-advanced", "csc-git-refresh")),
             sorted(ids))
        head_ref = sh(f"cat {BASE}/.git/HEAD").strip()
        master = head_ref.rsplit("/", 1)[-1] or "master"
        print("default branch", master, flush=True)
        act("csc-git-identity-row", 1.4)
        set_field("csc-git-identity-name", "GitJudge")
        set_field("csc-git-identity-email", "judge@example.test")
        before = probe_lines("git_identity ok=1")
        act("csc-git-identity-save", 2.2)
        item("identity",
             wait_new_probe("git_identity ok=1", before))
        item("base_commit", ui_commit("g3 base"))

        # ---- hunk staging: two far-apart edits, stage one ----
        edit_line(0, "hunk-top")
        edit_line(19, "hunk-bottom")
        act("csc-git-refresh", 1.8)
        act("csc-git-file-worktree:g3.txt", 2.2)
        ids, _ = snap_ids()
        hunk_ids = sorted(i for i in ids
                          if i.startswith("csc-git-hunk-stage-"))
        print("hunk ids", hunk_ids, flush=True)
        before = probe_lines("git_hunk stage g3.txt ok=1")
        if hunk_ids:
            act(hunk_ids[0], 2.4)
        staged_diff = termux(
            f"git -C {BASE} diff --cached -- g3.txt")
        worktree_diff = termux(f"git -C {BASE} diff -- g3.txt")
        item("hunk_stage",
             wait_new_probe("git_hunk stage g3.txt ok=1", before)
             and "hunk-top" in staged_diff
             and "hunk-bottom" not in staged_diff
             and "hunk-bottom" in worktree_diff,
             f"staged_has_top={'hunk-top' in staged_diff} "
             f"wt_has_bottom={'hunk-bottom' in worktree_diff}")
        item("hunk_commit", ui_commit("g3 hunks"))

        # ---- blame ----
        act("csc-git-tab-advanced", 1.4)
        set_field("csc-git-blame-path", "g3.txt")
        before = probe_lines("git_blame g3.txt hunks=")
        act("csc-git-blame", 2.4)
        _, nodes = snap_ids()
        labels = [n.get("label") or "" for n in nodes]
        item("blame",
             wait_new_probe("git_blame g3.txt hunks=", before)
             and any("第 1" in x and "GitJudge" in x
                     for x in labels),
             [x for x in labels if "第" in x][:4])

        # ---- stash save / pop ----
        edit_line(1, "stash-line")
        act("csc-git-refresh", 1.8)
        set_field("csc-git-stash-message", "g3 stash")
        before = probe_lines("git_stash_save ok=1")
        act("csc-git-stash-save", 2.6)
        item("stash_save",
             wait_new_probe("git_stash_save ok=1", before)
             and "stash-line" not in read_g3()
             and "g3 stash" in termux(f"git -C {BASE} stash list"))
        before = probe_lines("git_stash_pop ok=1")
        act("csc-git-stash-pop-0", 2.6)
        item("stash_pop",
             wait_new_probe("git_stash_pop ok=1", before)
             and "stash-line" in read_g3()
             and termux(f"git -C {BASE} stash list").strip() == "")
        item("stash_commit", ui_commit("g3 stash pop"))

        # ---- merge conflict -> resolve ours -> continue ----
        create_switch("feature")
        edit_line(0, "feature-top")
        ui_commit("feature change")
        switch_branch(master)
        edit_line(0, "master-top")
        ui_commit("master change")
        act("csc-git-tab-advanced", 1.4)
        before = probe_lines("git_merge ok=0 conflict=1")
        act("csc-git-merge-refs/heads/feature", 2.8)
        _, nodes = snap_ids()
        labels = [n.get("label") or "" for n in nodes]
        item("merge_conflict",
             wait_new_probe("git_merge ok=0 conflict=1", before)
             and any("冲突" in x for x in labels)
             and os.path.exists(f"{BASE}/.git/MERGE_HEAD"),
             [x for x in labels if "冲突" in x][:4])
        before = probe_lines("git_resolve g3.txt ok=1")
        act("csc-git-resolve-ours-0", 2.4)
        item("resolve_ours",
             wait_new_probe("git_resolve g3.txt ok=1", before)
             and "master-top" in read_g3())
        before = probe_lines("git_continue ok=1")
        act("csc-git-op-continue", 2.8)
        parents = termux(
            f"git -C {BASE} rev-list --parents -n 1 HEAD").split()
        item("merge_continue",
             wait_new_probe("git_continue ok=1", before)
             and len(parents) == 3
             and not os.path.exists(f"{BASE}/.git/MERGE_HEAD"),
             f"parents={len(parents)}")

        # ---- clean rebase ----
        create_switch("topic")
        edit_line(9, "topic-line")
        ui_commit("topic change")
        switch_branch(master)
        edit_line(3, "master-line4")
        ui_commit("master line4")
        switch_branch("topic")
        act("csc-git-tab-advanced", 1.4)
        before = probe_lines("git_rebase ok=1")
        act(f"csc-git-rebase-refs/heads/{master}", 2.8)
        log = termux(f"git -C {BASE} log --oneline -4")
        item("rebase",
             wait_new_probe("git_rebase ok=1", before)
             and "topic-line" in read_g3()
             and "master-line4" in read_g3()
             and "topic change" in log
             and "master line4" in log,
             log.replace("\n", " | "))

        # ---- merge conflict -> abort (two-step) ----
        switch_branch(master)
        create_switch("clash")
        edit_line(0, "clash-top")
        ui_commit("clash change")
        switch_branch(master)
        edit_line(0, "master-top2")
        ui_commit("master change2")
        act("csc-git-tab-advanced", 1.4)
        before = probe_lines("git_merge ok=0 conflict=1")
        act("csc-git-merge-refs/heads/clash", 2.8)
        conflicted = wait_new_probe(
            "git_merge ok=0 conflict=1", before)
        act("csc-git-op-abort", 1.6)   # first tap: confirm arm
        before = probe_lines("git_abort ok=1")
        act("csc-git-op-abort", 2.8)   # second tap: execute
        item("abort_conflict",
             conflicted
             and wait_new_probe("git_abort ok=1", before)
             and "master-top2" in read_g3()
             and "clash-top" not in read_g3()
             and not os.path.exists(f"{BASE}/.git/MERGE_HEAD"))
        b.snap("git_g3_bridge_light")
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
    print("GIT_G3_DONE failed=", failed, flush=True)


vd.SCENARIOS["git_g3_bridge"] = scenario
vd.FRAME_MARKS["git_g3_bridge"] = []
if __name__ == "__main__":
    import sys
    if len(sys.argv) < 2:
        sys.argv = [sys.argv[0], "git_g3_bridge"]
    vd.sh("adb", "push", os.path.expanduser(
        "~/phone-verify-inbox/scrcpy-server.jar"),
        "/data/local/tmp/scrcpy-server.jar")
    vd.main()
