#!/usr/bin/env python3
# P4-G2 Git remote acceptance, CSC-bridge driven (identifier
# activate + field focus/input), virtual display, judge lock
# held by caller.  file:// bare remote via Termux git; clone/
# fetch/push(rejected+FF)/pull FF; HTTPS token save/clear via
# SecureStorage None tier (dummy token never in probe log);
# HTTPS push honest failure.  Self-created projects/remote
# removed; user projects untouched; theme restored.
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
NAME = "GitG2Judge"
BASE = f"/sdcard/AsterIDE/Projects/{NAME}"
CLONE = "/sdcard/AsterIDE/Projects/GitG2Remote"
BARE = "/sdcard/AsterIDE/GitG2Remote.git"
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
          (out.stdout + out.stderr)[-160:], flush=True)
    return out.stdout


def bridge(cmd, args=None, timeout=8.0):
    _seq[0] += 1
    rid = f"g2-{_seq[0]}"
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


def act(identifier, wait=1.6):
    resp = bridge("screen.action",
                  {"identifier": identifier, "action": "activate"})
    print("act", identifier, resp.get("ok"),
          (resp.get("error") or {}).get("code"), flush=True)
    time.sleep(wait)
    return resp.get("ok")


def snap_ids():
    resp = bridge("screen.snapshot")
    nodes = (resp.get("result") or {}).get("nodes", [])
    return {n.get("identifier"): n for n in nodes
            if n.get("identifier")}, nodes


def set_field(identifier, value):
    for attempt in range(3):
        # Text fields advertise setText/focus, not activate
        # (run1: activate -> action_unavailable, typing lost).
        resp = bridge("screen.action",
                      {"identifier": identifier,
                       "action": "setText", "value": value})
        print("setText", identifier, resp.get("ok"),
              (resp.get("error") or {}).get("code"), flush=True)
        time.sleep(0.9)
        ids, _ = snap_ids()
        node = ids.get(identifier) or {}
        if value in str(node.get("value") or ""):
            print("field", identifier, "value=",
                  repr(node.get("value"))[:80], flush=True)
            return True
        bridge("screen.action",
               {"identifier": identifier, "action": "focus"})
        time.sleep(0.6)
        sh(f"input -d {vd.display_id} keycombination 113 29")
        time.sleep(0.4)
        # adb input text cannot carry some chars; values here are
        # URL/ASCII only, escape % and spaces via %s form.
        esc = value.replace("%", "%%").replace(" ", "%s")
        sh(f"input -d {vd.display_id} text '{esc}'")
        time.sleep(0.9)
        ids, _ = snap_ids()
        node = ids.get(identifier) or {}
        print("field", identifier, "value=",
              repr(node.get("value"))[:80], flush=True)
        if value in str(node.get("value") or ""):
            return True
    return False


def wait_probe(needle, tries=10):
    for _ in range(tries):
        if d.probe_has(needle):
            return True
        time.sleep(1.0)
    return False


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
        sh(f"rm -rf {BARE} {CLONE}")
        termux("rm -rf ~/g2seed; "
               "git config --global --add safe.directory '*' ; "
               f"git init --bare -b master {BARE} && "
               "git clone -q " + BARE + " ~/g2seed && "
               "cd ~/g2seed && git config user.name Seed && "
               "git config user.email seed@example.test && "
               "printf 'seed-v1\\n' > seed.txt && git add . && "
               "git commit -qm 'seed v1' && "
               "git push -q origin master && git rev-parse HEAD")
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
        ids, _ = snap_ids()
        item("entry_identifiers",
             all(i in ids for i in
                 ("csc-git-init-row", "csc-git-remote-row",
                  "csc-git-remote-branches-row", "csc-git-push",
                  "csc-git-pull")),
             sorted(ids))
        act("csc-git-init-row", 2.4)
        item("init", wait_probe("git_init ok")
             and "HEAD" in sh(f"ls {BASE}/.git"))
        act("csc-git-identity-row", 1.4)
        set_field("csc-git-identity-name", "GitJudge")
        set_field("csc-git-identity-email", "judge@example.test")
        act("csc-git-identity-save", 2.2)
        item("identity",
             wait_probe("git_identity ok=1")
             and "GitJudge" in sh(f"cat {BASE}/.git/config"))
        act("csc-git-stage-all", 2.2)
        set_field("csc-git-commit-message", "GitG2 initial")
        act("csc-git-commit", 2.6)
        item("commit", wait_probe("git_commit ok"))
        # remote file:// + fetch
        act("csc-git-remote-row", 1.4)
        set_field("csc-git-remote-url", f"file://{BARE}")
        act("csc-git-remote-save", 2.2)
        item("remote_save",
             wait_probe("git_remote ok=1")
             and BARE in sh(f"cat {BASE}/.git/config"))
        act("csc-git-remote-branches-row", 1.4)
        act("csc-git-fetch", 3.0)
        item("fetch", wait_probe("git_fetch ok=1")
             and os.path.exists(
                 f"{BASE}/.git/refs/remotes/origin/master"))
        # push unrelated: honest failure, bare unchanged
        bare_before = sh(f"cat {BARE}/refs/heads/master").strip()
        act("csc-git-push", 3.0)
        item("push_rejected_honest",
             wait_probe("git_push ok=0")
             and sh(f"cat {BARE}/refs/heads/master").strip()
             == bare_before)
        # clone
        set_field("csc-git-clone-url", f"file://{BARE}")
        act("csc-git-clone", 3.4)
        clone_ok = wait_probe("git_clone ok=1", tries=20)
        print("clone probe lines:",
              [ln[-120:] for ln in b.probe_log().splitlines()
               if "git_" in ln][-8:], flush=True)
        _, nodes = snap_ids()
        print("clone snapshot labels:",
              [n.get("label") for n in nodes
               if n.get("label") and
               any(k in n["label"] for k in
                   ("克隆", "失败", "目录", "已存在", "Git提示"))],
              flush=True)
        item("clone", clone_ok
             and "seed-v1" in sh(f"cat {CLONE}/seed.txt"))
        # token vault + https push honest failure
        set_field("csc-git-remote-url",
                  "https://github.com/judge/private.git")
        act("csc-git-remote-save", 2.2)
        set_field("csc-git-token-username", "judge")
        set_field("csc-git-token", "dummy-judge-token-1222")
        act("csc-git-token-save", 2.6)
        item("token_save",
             wait_probe("git_token saved=1")
             and "dummy-judge-token-1222" not in b.probe_log())
        # Count-based check is fragile: the probe window rolls
        # and the first git_push line falls out (run c x2).
        # Wait for a NEW git_push ok=0 line instead; network
        # failure may also take well over 6s.
        push_before = {ln for ln in b.probe_log().splitlines()
                       if "git_push ok=0" in ln}
        act("csc-git-push", 6.0)
        https_ok = False
        for _ in range(90):
            now = {ln for ln in b.probe_log().splitlines()
                   if "git_push ok=0" in ln}
            if now - push_before:
                https_ok = True
                break
            time.sleep(1.0)
        _, nodes = snap_ids()
        print("https push labels:",
              [n.get("label") for n in nodes
               if n.get("label") and "Git提示" in n["label"]],
              flush=True)
        item("https_push_honest_fail", https_ok)
        act("csc-git-token-clear", 2.6)
        item("token_clear", wait_probe("git_token cleared=1"))
        # pull FF + push FF in clone
        termux("cd ~/g2seed && printf 'seed-v2\\n' > seed.txt && "
               "git commit -qam 'seed v2' && "
               "git push -q origin master")
        sh("printf '%s' '{\"name\":\"GitG2Remote\",\"typeId\":"
           "\"cn.tiecode.android\",\"app_name\":\"GitG2Remote\","
           "\"app_pkg\":\"com.inanib.gitg2remote\"}' > "
           f"{CLONE}/project.json")
        pool = open_git("GitG2Remote")
        act("csc-git-pull", 3.4)
        item("pull_ff", wait_probe("git_pull ok=1")
             and "seed-v2" in sh(f"cat {CLONE}/seed.txt"))
        act("csc-git-identity-row", 1.4)
        set_field("csc-git-identity-name", "GitJudge")
        set_field("csc-git-identity-email", "judge@example.test")
        act("csc-git-identity-save", 2.2)
        sh(f"printf 'seed-v3\\n' > {CLONE}/seed.txt")
        act("csc-git-stage-all", 2.2)
        set_field("csc-git-commit-message", "seed v3")
        act("csc-git-commit", 2.6)
        act("csc-git-push", 3.4)
        bare_head = sh(f"cat {BARE}/refs/heads/master").strip()
        local_head = sh(
            f"cat {CLONE}/.git/refs/heads/master").strip()
        item("push_ff",
             wait_probe("git_push ok=1")
             and bare_head == local_head and len(bare_head) == 40,
             f"bare={bare_head} local={local_head}")
        b.snap("git_g2_bridge_light")
    finally:
        try:
            label = {"跟随系统": "跟随系统（自有）",
                     None: "默认亮色主题"}.get(orig_theme, orig_theme)
            b.set_theme(label)
        except Exception as e:
            print("theme restore fail", e, flush=True)
        b._feeder["stop"] = True
        sh(f"rm -rf {BASE} {CLONE} {BARE} /sdcard/ui-vd.xml "
           "/sdcard/b1220-cap.png; true")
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


vd.SCENARIOS["git_g2_bridge"] = scenario
vd.FRAME_MARKS["git_g2_bridge"] = []
if __name__ == "__main__":
    import sys
    if len(sys.argv) < 2:
        sys.argv = [sys.argv[0], "git_g2_bridge"]
    vd.sh("adb", "push", os.path.expanduser(
        "~/phone-verify-inbox/scrcpy-server.jar"),
        "/data/local/tmp/scrcpy-server.jar")
    vd.main()
