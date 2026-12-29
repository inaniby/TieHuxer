#!/usr/bin/env python3
# Acceptance (prepared 2026-12-22, NOT run by the P0 implementer):
# TieHuxer 编译式控屏 P0 semantic/state bridge on /sdcard.
# Virtual display only; theme restored via rollback (fallback:
# set_theme); bridge req/resp files cleaned; user projects
# untouched. Same judging set double-run: new bridge path vs old
# uiautomator dump path (identifier/placeholder visibility,
# toast capture), counted separately. Covers: bridge.ping,
# screen.snapshot identifiers, screen.action bottom-nav,
# state.read settings/app/project, propose->commit theme flip
# ->rollback逐项一致, toast event increment, 20x ping/snapshot
# latency median/p95.
#
# 真机判定互斥锁 (user-adopted 2026-12-22): a full judging round
# (install/launch/injection/old-vs-new double-run, i.e. running
# this script) MUST hold the device judge lock for the whole
# round, serialized against other lines:
#   ~/workspace/proactivity/device-judge-lock-20261222/device-judge-lock.py \
#     run --owner CSC-P0 --purpose "语义桥双跑对照" \
#     --class judge -- <判定命令>
# Read-only semantic reads (bridge.ping / screen.snapshot /
# state.read) need no lock and may run in parallel;
# screen.action / state.commit / state.rollback mutate state
# and belong inside the locked judging round. See
# tools/vd-csc1222.md.
import importlib.util
import json
import os
import statistics
import time

HERE = os.path.dirname(os.path.abspath(__file__))
spec = importlib.util.spec_from_file_location(
    "vd_designer1221", os.path.join(HERE, "vd-designer1221.py"))
d = importlib.util.module_from_spec(spec)
spec.loader.exec_module(d)
b = d.b
vd = b.vd

BRIDGE = "/sdcard/AsterIDE/.csc-bridge"
ITEMS = {}
OLD_ITEMS = {}
_seq = [0]


def item(n, ok, ev=""):
    ITEMS[n] = bool(ok)
    print(f"ITEM {n} {'PASS' if ok else 'FAIL'} {ev}", flush=True)


def old_item(n, ok, ev=""):
    OLD_ITEMS[n] = bool(ok)
    print(f"OLD_ITEM {n} {'PASS' if ok else 'FAIL'} {ev}",
          flush=True)


def sh(cmd):
    return vd.adb_shell(cmd)


def bridge(cmd, args=None, timeout=6.0):
    """One file-channel round trip; returns (resp, wall_ms).
    Request written tmp+rename so the bridge never reads a
    partial file; response deleted after read."""
    _seq[0] += 1
    rid = f"csc1222-{_seq[0]}"
    req = {"id": rid, "cmd": cmd, "args": args or {}}
    tmp = os.path.join(BRIDGE, f"req-{rid}.json.tmp")
    dst = os.path.join(BRIDGE, f"req-{rid}.json")
    resp_path = os.path.join(BRIDGE, f"resp-{rid}.json")
    os.makedirs(BRIDGE, exist_ok=True)
    started = time.time()
    with open(tmp, "w", encoding="utf-8") as fh:
        json.dump(req, fh, ensure_ascii=False)
    os.rename(tmp, dst)
    deadline = started + timeout
    while time.time() < deadline:
        if os.path.exists(resp_path):
            try:
                with open(resp_path, encoding="utf-8") as fh:
                    resp = json.load(fh)
            except (OSError, ValueError):
                time.sleep(0.02)  # rename is atomic; be lenient
                continue
            os.remove(resp_path)
            return resp, (time.time() - started) * 1000.0
        time.sleep(0.01)
    return {"ok": False,
            "error": {"code": "timeout",
                      "message": f"no resp for {cmd} in {timeout}s"}}, \
        (time.time() - started) * 1000.0


def result(resp):
    return resp.get("result") or {}


def nodes_by_id(snap):
    return {n.get("identifier"): n
            for n in result(snap).get("nodes", [])
            if n.get("identifier")}


def scenario():
    b.try_screencap()
    if not b._screencap_ok:
        b.start_feeder()
        time.sleep(2.0)
    main_before = sh("dumpsys activity activities | "
                     "grep topResumedActivity")
    orig_theme_mode = None
    snapshot_id = None
    try:
        b.launch_home()
        time.sleep(1.0)

        # ---- ping ----
        resp, wall = bridge("bridge.ping")
        item("ping", resp.get("ok")
             and result(resp).get("version") == 1
             and result(resp).get("windowCaptured"),
             f"resp={resp} wall_ms={wall:.1f}")

        # ---- snapshot: identifiers + placeholder field ----
        resp, wall = bridge("screen.snapshot")
        by_id = nodes_by_id(resp)
        nav_ids = ["csc-nav-features", "csc-nav-docs",
                   "csc-nav-plugins", "csc-nav-settings",
                   "csc-nav-login"]
        item("snapshot_nav_identifiers",
             resp.get("ok")
             and all(i in by_id for i in nav_ids),
             f"revision={result(resp).get('revision')} "
             f"nodes={len(result(resp).get('nodes', []))} "
             f"ids={sorted(by_id)} wall_ms={wall:.1f}")
        all_nodes = result(resp).get("nodes", [])
        item("snapshot_node_fields",
             bool(all_nodes) and all(
                 "placeholder" in n and "identifier" in n
                 and "bounds" in n and "actions" in n
                 for n in all_nodes),
             f"sample={all_nodes[1] if len(all_nodes) > 1 else None}")

        # ---- old dump path, same set (double-run对照) ----
        pool = d.raw_dump("csc_old_home")
        pool_texts = d.texts(pool)
        old_item("old_dump_no_identifier",
                 not any("csc-nav" in t for t in pool_texts),
                 f"pool={pool_texts[:20]}")
        # Home search placeholder text is not a dump node either
        # (placeholder cascade, vd-git1221); new path carries the
        # placeholder field on every node (checked above).
        old_item("old_dump_no_placeholder",
                 "输入命令、工程等名称进行搜索" not in pool_texts,
                 f"pool={pool_texts[:20]}")

        # ---- screen.action: bottom nav to Settings ----
        resp, _ = bridge("screen.action",
                         {"identifier": "csc-nav-settings",
                          "action": "activate"})
        time.sleep(1.2)
        app_resp, _ = bridge("state.read", {"domain": "app"})
        item("action_nav_settings",
             resp.get("ok")
             and result(app_resp).get("values", {}).get("page")
             == "Settings",
             f"action={resp} app={result(app_resp)}")
        resp, _ = bridge("screen.snapshot")
        by_id = nodes_by_id(resp)
        item("snapshot_settings_theme_id",
             "csc-settings-theme" in by_id
             and "csc-settings-theme-switch" in by_id,
             f"ids={sorted(by_id)}")

        # ---- state.read domains ----
        settings_resp, _ = bridge("state.read",
                                  {"domain": "settings"})
        settings = result(settings_resp)
        values = settings.get("values", {})
        orig_theme_mode = values.get("theme_mode")
        item("state_read_settings",
             settings_resp.get("ok")
             and set(values) == {
                 "theme_mode", "show_line_numbers", "symbol_bar",
                 "editor_font_size", "terminal_font_size",
                 "editor_line_spacing", "project_columns",
                 "build_log_level"},
             f"settings={settings}")
        project_resp, _ = bridge("state.read",
                                 {"domain": "project"})
        item("state_read_project",
             project_resp.get("ok")
             and "name" in result(project_resp).get("values", {}),
             f"project={result(project_resp)}")

        # ---- propose -> commit theme flip -> rollback ----
        target = 1 if orig_theme_mode == 2 else 2
        prop_resp, _ = bridge("state.propose", {
            "domain": "settings",
            "baseVersion": settings.get("version"),
            "changes": [{"field": "theme_mode",
                         "from": orig_theme_mode, "to": target}]})
        prop = result(prop_resp)
        item("propose_theme",
             prop_resp.get("ok")
             and prop.get("reversible") is True
             and prop.get("confirmLevel") == "program"
             and prop.get("diff", [{}])[0].get("to") == target,
             f"propose={prop_resp}")
        # from-mismatch rejection carries current values
        bad_resp, _ = bridge("state.propose", {
            "domain": "settings",
            "baseVersion": settings.get("version"),
            "changes": [{"field": "theme_mode",
                         "from": 99, "to": target}]})
        item("propose_from_mismatch_rejected",
             not bad_resp.get("ok")
             and bad_resp.get("error", {}).get("code")
             == "from_mismatch"
             and result(bad_resp).get("currentValues", {})
             .get("theme_mode") == orig_theme_mode,
             f"bad={bad_resp}")

        commit_resp, _ = bridge(
            "state.commit", {"proposalId": prop.get("proposalId")})
        snapshot_id = result(commit_resp).get("snapshotId")
        time.sleep(1.2)
        after_resp, _ = bridge("state.read",
                               {"domain": "settings"})
        after_values = result(after_resp).get("values", {})
        app_resp, _ = bridge("state.read", {"domain": "app"})
        item("commit_theme",
             commit_resp.get("ok") and snapshot_id
             and after_values.get("theme_mode") == target
             and result(app_resp).get("values", {}).get("dark")
             == (target == 2),
             f"commit={commit_resp} after={after_values} "
             f"app={result(app_resp)}")

        rollback_resp, _ = bridge(
            "state.rollback", {"snapshotId": snapshot_id})
        time.sleep(1.2)
        restored_resp, _ = bridge("state.read",
                                  {"domain": "settings"})
        restored = result(restored_resp).get("values", {})
        item("rollback_restores逐项一致",
             rollback_resp.get("ok") and restored == values,
             f"rollback={rollback_resp} restored={restored} "
             f"orig={values}")
        if rollback_resp.get("ok"):
            snapshot_id = None  # restored; nothing to clean

        # ---- toast event increment ----
        # Drain any pending events, then trigger a toast via the
        # centre menu 捐赠 entry (status toast, no page change).
        bridge("screen.snapshot")
        bridge("screen.action",
               {"identifier": "csc-nav-settings",
                "action": "activate"})  # no-op if already there
        b.launch_home()
        time.sleep(1.0)
        bridge("screen.snapshot")  # drain
        bridge("screen.action",
               {"identifier": "csc-nav-features",
                "action": "activate"})
        time.sleep(1.2)
        snap_resp, _ = bridge("screen.snapshot")
        donate = [n for n in result(snap_resp).get("nodes", [])
                  if "捐赠" in (n.get("label") or "")]
        toast_ok = False
        toast_ev = f"donate_nodes={donate}"
        if donate:
            # Label matches the actionable row and its inner text
            # node; index 0 is the actionable row (frame order).
            act_resp, _ = bridge(
                "screen.action",
                {"label": donate[0]["label"], "index": 0,
                 "action": "activate"})
            toast_ev += f" action={act_resp}"
            # Toast lives ~2.5s; the event queue must retain it
            # even if this snapshot lands after it clears.
            time.sleep(3.0)
            snap_resp, _ = bridge("screen.snapshot")
            events = result(snap_resp).get("events", [])
            toast_ok = any(
                e.get("kind") == "toast"
                and "捐赠" in e.get("text", "") for e in events)
            toast_ev += f" events={events}"
        item("toast_event", toast_ok, toast_ev)
        old_pool = d.raw_dump("csc_old_toast_after")
        old_item("old_dump_toast_missed_after_clear",
                 not any("捐赠需登录" in t
                         for t in d.texts(old_pool)),
                 f"pool={d.texts(old_pool)[:20]}")

        # ---- latency distribution: 20 ping + 20 snapshot ----
        ping_ms, snap_ms = [], []
        for i in range(20):
            resp, wall = bridge("bridge.ping")
            print(f"latency ping {i} wall_ms={wall:.1f} "
                  f"resp={resp}", flush=True)
            if resp.get("ok"):
                ping_ms.append(wall)
        for i in range(20):
            resp, wall = bridge("screen.snapshot")
            print(f"latency snapshot {i} wall_ms={wall:.1f} "
                  f"ok={resp.get('ok')} id={resp.get('id')}",
                  flush=True)
            if resp.get("ok"):
                snap_ms.append(wall)

        def stats(samples):
            if not samples:
                return "no samples"
            ordered = sorted(samples)
            p95 = ordered[min(len(ordered) - 1,
                              int(len(ordered) * 0.95))]
            return (f"n={len(samples)} "
                    f"median={statistics.median(samples):.1f}ms "
                    f"p95={p95:.1f}ms max={max(samples):.1f}ms")

        item("latency_ping_snapshot",
             len(ping_ms) == 20 and len(snap_ms) == 20,
             f"ping {stats(ping_ms)}; snapshot {stats(snap_ms)}")
        print("csc_bridge probe lines:",
              [ln for ln in b.probe_log().splitlines()
               if "csc_bridge req" in ln][-5:], flush=True)
    finally:
        try:
            if snapshot_id:
                bridge("state.rollback",
                       {"snapshotId": snapshot_id})
                time.sleep(1.0)
            if orig_theme_mode is not None:
                cur, _ = bridge("state.read",
                                {"domain": "settings"})
                if result(cur).get("values", {}).get(
                        "theme_mode") != orig_theme_mode:
                    label = {0: "跟随系统（自有）",
                             1: "默认亮色主题",
                             2: "默认暗色主题"}[orig_theme_mode]
                    b.set_theme(label)
        except Exception as e:
            print("theme restore fail", e, flush=True)
        b._feeder["stop"] = True
        sh(f"rm -f {BRIDGE}/req-*.json {BRIDGE}/resp-*.json "
           "/sdcard/ui-vd.xml; true")
        print("main_before", main_before, flush=True)
        print("main_after", sh("dumpsys activity activities | "
                               "grep topResumedActivity"),
              flush=True)
    print("ITEMS_SUMMARY new_bridge", ITEMS, flush=True)
    print("ITEMS_SUMMARY old_dump", OLD_ITEMS, flush=True)
    failed = [k for k, v in ITEMS.items() if not v]
    print("CSC1222_DONE failed=", failed,
          "old_path_expected_misses=",
          [k for k, v in OLD_ITEMS.items() if v], flush=True)


vd.SCENARIOS["csc1222"] = scenario
vd.FRAME_MARKS["csc1222"] = []
if __name__ == "__main__":
    import sys
    if len(sys.argv) < 2:
        sys.argv = [sys.argv[0], "csc1222"]
    vd.sh("adb", "push", os.path.expanduser(
        "~/phone-verify-inbox/scrcpy-server.jar"),
        "/data/local/tmp/scrcpy-server.jar")
    vd.main()
