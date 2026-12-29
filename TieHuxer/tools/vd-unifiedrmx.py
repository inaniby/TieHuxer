#!/usr/bin/env python3
# Acceptance 2026-12-25: unified .rmx suffix, content recognition.
# Virtual display only; judge lock held by caller, who installs
# the judged debug APK first. Bundle ($UNIFIED_BUNDLE): typed
# pluginkit-hello.rmx (PluginKit bundle form, built against the
# judged host SDK), ambiguous.rmx (bundle.json +
# META-INF/program.json), example.native-hello.rmx (legacy).
# Legs: typed .rmx import/approve/install/enable/call; ambiguous
# refused by name; legacy .rmx bridge regression is stage d of
# vd-pluginkit3 (run separately), .t direct pack/dev/menu is
# vd-hostnative1222 (run separately).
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


pk3 = load("vd_pluginkit3", "vd-pluginkit3.py")
b = pk3.b
vd = pk3.vd
pk3.BUNDLE = os.environ.get("UNIFIED_BUNDLE", pk3.BUNDLE)


def scenario():
    print("main_before", pk3.sh(
        "dumpsys activity activities | grep -m1 topResumedActivity"),
        flush=True)
    pk3.sh("am force-stop com.inanib.aster")
    time.sleep(1.0)
    pool = b.launch_home()
    pk3.item("u0_launch", b.has("搜索", pool), pk3.texts(pool)[:15])
    pool = pk3.nav("设置")
    orig = [t for t in pk3.texts(pool) if t in
            ("默认暗色主题", "默认亮色主题", "跟随系统")]
    if orig:
        with open(os.path.expanduser("~/vd-verify/unified-orig-theme.txt"),
                  "w") as f:
            f.write(orig[0])
    b.set_theme("默认亮色主题")
    present, _ = pk3.kit_card_present(pk3.HELLO_ID)
    if present:
        pk3.uninstall_kit(pk3.HELLO_ID, True, "u0_preclean")

    # Typed PluginKit bundle under unified .rmx: content routes
    # to the kit approval flow, not the Tie-manifest flow.
    pool = pk3.import_hpk("pluginkit-hello.rmx", "u1")
    j = pk3.joined(pool)
    pk3.item("u1_typed_rmx_approval",
             "批准安装 PluginKit 插件？" in j and pk3.HELLO_ID in j,
             j[:300])
    pk3.approve_install("u1")
    present, _ = pk3.kit_card_present(pk3.HELLO_ID, "0.1.0")
    pk3.item("u1_installed", present, "")
    ok, _ = pk3.set_enabled(pk3.HELLO_ID, True, "u1_enable")
    pk3.item("u1_enabled", ok, "")
    j, marker, pid = pk3.test_call(pk3.HELLO_ID, "u1_call")
    pk3.item("u1_typed_call_pong",
             "pong" in j and marker == "pk3-0.1.0" and pid,
             f"marker={marker} pid={pid} {j[:250]}")
    pk3.uninstall_kit(pk3.HELLO_ID, True, "u1_uninstall")
    pk3.sh(f"rm -f {pk3.IMPORT_DIR}/pluginkit-hello.rmx; true")

    # Ambiguous form: both bundle.json and program.json refused.
    pool = pk3.import_hpk("ambiguous.rmx", "u2")
    j = pk3.joined(pool)
    for _ in range(6):
        if "形态冲突" in j:
            break
        time.sleep(1.0)
        pool = b.dump_valid("u2_refusal")
        j = pk3.joined(pool)
    # The refusal toast can expire during import_hpk's inspect
    # wait; what was seen there is the evidence (2026-12-25).
    seen = " ".join(pk3.LAST_INSPECT_SEEN)
    pk3.item("u2_ambiguous_refused",
             ("形态冲突" in j or "形态冲突" in seen)
             and "批准安装 PluginKit" not in seen,
             (j if "形态冲突" in j else seen)[:300])
    pk3.sh(f"rm -f {pk3.IMPORT_DIR}/ambiguous.rmx; true")

    orig = ""
    try:
        orig = open(os.path.expanduser(
            "~/vd-verify/unified-orig-theme.txt")).read().strip()
    except Exception:
        pass
    if orig:
        b.set_theme(orig)
    print("projects_after", pk3.sh("ls /sdcard/AsterIDE/Projects"),
          flush=True)
    print("main_after", pk3.sh(
        "dumpsys activity activities | grep -m1 topResumedActivity"),
        flush=True)
    failed = [k for k, v in pk3.ITEMS.items() if not v]
    print(f"UNIFIEDRMX_DONE items={len(pk3.ITEMS)} failed={failed}",
          flush=True)


vd.SCENARIOS["unifiedrmx"] = scenario
vd.FRAME_MARKS["unifiedrmx"] = []
if __name__ == "__main__":
    sys.argv = [sys.argv[0], "unifiedrmx"]
    vd.sh("adb", "push", os.path.expanduser(
        "~/phone-verify-inbox/scrcpy-server.jar"),
        "/data/local/tmp/scrcpy-server.jar")
    vd.main()
