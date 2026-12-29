#!/usr/bin/env python3
# P5 native-plugin device probe (P5-N3 debug hook), bridge
# driven, virtual display only, judge lock held by caller.
# Installs P5_APK when set, places plugin.so/worker under
# /sdcard/AsterIDE/.csc-bridge/p5probe/, calls native.probe:
# exec candidates (nativeLibraryDir/private/sdcard), dlopen
# candidates (sdcard path/private path/private fd/sdcard fd),
# cold-spawn latency x5, worker RSS, crash isolation+respawn.
# Probe verdicts are the step ok/detail lines; items below only
# gate the hard questions (exec native lib, some dlopen route,
# crash isolation). Cleanup: p5probe dir + req/resp removed.
import importlib.util
import json
import os
import shutil
import statistics
import subprocess
import time

HERE = os.path.dirname(os.path.abspath(__file__))
spec = importlib.util.spec_from_file_location(
    "vd_designer1221", os.path.join(HERE, "vd-designer1221.py"))
d = importlib.util.module_from_spec(spec)
spec.loader.exec_module(d)
b = d.b
vd = b.vd

BRIDGE = "/sdcard/AsterIDE/.csc-bridge"
PROBE_DIR = BRIDGE + "/p5probe"
ITEMS = {}
_seq = [0]


def item(n, ok, ev=""):
    ITEMS[n] = bool(ok)
    print(f"ITEM {n} {'PASS' if ok else 'FAIL'} {ev}", flush=True)


def sh(cmd):
    return vd.adb_shell(cmd)


def bridge(cmd, args=None, timeout=30.0):
    _seq[0] += 1
    rid = f"p5-{_seq[0]}"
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


def scenario():
    main_before = sh("dumpsys activity activities | "
                     "grep topResumedActivity")
    print("main_before", main_before, flush=True)
    try:
        apk = os.environ.get("P5_APK", "")
        if apk:
            out = subprocess.run(
                ["adb", "install", "-r", apk],
                capture_output=True, text=True, timeout=300)
            print("install", out.returncode,
                  (out.stdout + out.stderr)[-300:], flush=True)
            item("install", out.returncode == 0
                 and "Success" in out.stdout, apk)
        os.makedirs(PROBE_DIR, exist_ok=True)
        shutil.copyfile(os.path.join(HERE, "plugin-arm64.so"),
                        os.path.join(PROBE_DIR, "plugin.so"))
        shutil.copyfile(os.path.join(HERE, "worker-arm64"),
                        os.path.join(PROBE_DIR, "worker"))
        os.chmod(os.path.join(PROBE_DIR, "worker"), 0o755)
        print("probe files", os.listdir(PROBE_DIR), flush=True)
        b.launch_home(force=True)
        time.sleep(1.0)
        ping = bridge("bridge.ping", timeout=10)
        item("bridge_ping", ping.get("ok"), str(ping)[:200])
        resp = bridge("native.probe", timeout=60)
        print("native.probe resp", json.dumps(resp)[:4000],
              flush=True)
        result = resp.get("result") or {}
        steps = {s.get("name"): s
                 for s in result.get("steps", [])}
        for name, step in steps.items():
            print("STEP", name, step.get("ok"),
                  step.get("ms"), step.get("detail"), flush=True)
        item("exec_native_lib",
             bool(steps.get("exec_native_lib", {}).get("ok")),
             str(steps.get("exec_native_lib", {}).get("detail")))
        dlopen_ok = [n for n in steps
                     if n.startswith("dlopen_")
                     and steps[n].get("ok")]
        item("dlopen_some_route", bool(dlopen_ok),
             "ok routes=" + ",".join(dlopen_ok))
        item("crash_isolation",
             bool(steps.get("crash_isolation", {}).get("ok")),
             str(steps.get("crash_isolation", {}).get("detail")))
        item("respawn_after_crash",
             bool(steps.get("respawn_after_crash", {}).get("ok")),
             str(steps.get("respawn_after_crash", {}).get("detail")))
        spawns = [x for x in result.get("spawnMs", result.get("coldSpawnMs", []))
                  if isinstance(x, (int, float)) and x >= 0]
        item("cold_spawn_measured", len(spawns) == 5,
             f"samples={spawns} median="
             f"{statistics.median(spawns) if spawns else -1:.2f}ms")
        alive = bridge("bridge.ping", timeout=10)
        item("host_alive_after", alive.get("ok"),
             str(alive)[:160])
    finally:
        shutil.rmtree(PROBE_DIR, ignore_errors=True)
        sh(f"rm -f {BRIDGE}/req-p5-*.json {BRIDGE}/resp-p5-*.json "
           "/sdcard/ui-vd.xml; true")
        print("main_after", sh("dumpsys activity activities | "
                               "grep topResumedActivity"),
              flush=True)
    print("ITEMS_SUMMARY", ITEMS, flush=True)
    failed = [k for k, v in ITEMS.items() if not v]
    print("P5_NATIVE_DONE failed=", failed, flush=True)


vd.SCENARIOS["p5native1222"] = scenario
vd.FRAME_MARKS["p5native1222"] = []
if __name__ == "__main__":
    import sys
    if len(sys.argv) < 2:
        sys.argv = [sys.argv[0], "p5native1222"]
    vd.sh("adb", "push", os.path.expanduser(
        "~/phone-verify-inbox/scrcpy-server.jar"),
        "/data/local/tmp/scrcpy-server.jar")
    vd.main()
    failed = [k for k, v in ITEMS.items() if not v]
    raise SystemExit(1 if failed else 0)
