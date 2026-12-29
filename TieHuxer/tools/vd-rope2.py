#!/usr/bin/env python3
# Rope completion/readonly/SDK-slim + highlight acceptance
# (2026-12-19). Run in Termux AFTER APK installed. Self-created
# Rope2Plugin project only; removed in finally. Virtual display.
import importlib.util, os, sys, time
HERE = os.path.dirname(os.path.abspath(__file__))
def load(name, fn):
    spec = importlib.util.spec_from_file_location(name, os.path.join(HERE, fn))
    m = importlib.util.module_from_spec(spec); spec.loader.exec_module(m)
    return m
sl2 = load("vd_sl2", "vd-sl2.py")
p2, vd = sl2.p2, sl2.vd
check, has, dump = p2.check, p2.has, p2.dump
BASE = "/sdcard/AsterIDE/projects/Rope2Plugin"

def stage():
    vd.adb_shell(f"rm -rf {BASE}")
    vd.adb_shell(f"mkdir -p {BASE}/META-INF {BASE}/源代码 "
                 f"{BASE}/绳包/插件SDK/文档 {BASE}/绳包/插件SDK/示例")
    vd.adb_shell(
        f"printf 'name=Rope2Plugin\\ntemplate=tieapp_plugin\\n"
        f"project_type=tiehuxer.plugin\\nplugin_id=example.rope2\\n"
        f"plugin_name=Rope2插件\\nauthor=作者\\nsdk_version=1\\n' "
        f"> {BASE}/project.meta")
    vd.adb_shell(
        f"printf '诊\\n类 Rope2插件\\n    方法 菜单动作()\\n"
        f"        诊断.上报信息([[你好]])\\n    结束 方法\\n结束 类\\n' "
        f"> {BASE}/源代码/main.t")
    vd.adb_shell(
        "printf '{\\\"id\\\":\\\"example.rope2\\\",\\\"name\\\":\\\"Rope2插件\\\","
        "\\\"engine\\\":\\\"script\\\",\\\"versionCode\\\":1,"
        "\\\"versionName\\\":\\\"0.1\\\",\\\"minSupport\\\":3,"
        "\\\"sdkVersion\\\":1,\\\"main\\\":\\\"源代码/main.t\\\","
        "\\\"extension\\\":[{\\\"point\\\":\\\"domain.menu\\\","
        "\\\"class\\\":\\\"Rope2插件\\\",\\\"ui\\\":{\\\"id\\\":\\\"a\\\","
        "\\\"title\\\":\\\"动作…\\\"}}],\\\"services\\\":"
        "[\\\"tiehuxer.host.diagnostics\\\"],\\\"settings\\\":[]}' "
        f"> {BASE}/META-INF/program.json")
    # Stale pre-slim junk: must be cleaned on open.
    vd.adb_shell(f"echo old > {BASE}/绳包/插件SDK/文档/公开接口.md")
    vd.adb_shell(f"echo old > {BASE}/绳包/插件SDK/示例/main.t")
    vd.adb_shell(f"echo old > {BASE}/绳包/插件SDK/README.md")

def scenario():
    stage()
    try:
        pool = p2.open_editor("Rope2Plugin")
        check("editor_open", has("main.t", pool),
              str([t for t, _ in pool][:20]))
        time.sleep(2.0)
        ls = vd.adb_shell(f"find {BASE}/绳包/插件SDK -type f | sort")
        print("sdk files:", ls, flush=True)
        check("sdk_slim",
              "lib.json" in ls and "宿主接口.t" in ls
              and "文档" not in ls and "示例" not in ls
              and "README" not in ls, ls[:300])
        libs = vd.adb_shell(f"cat {BASE}/.tiecode/libs.txt")
        check("sdk_registered", "插件SDK" in libs, libs)

        # Completion: caret after the staged 诊 prefix on line 1
        # (adb cannot type Chinese), invoke via symbol-bar 补全.
        vd.tap(70, 115, 1.2)
        p2.key(123)  # MOVE_END of line 1
        pool = dump("rope2_symbol_bar")
        b = p2.bounds_of("→", pool)
        sy = (b[1] + b[3]) / 2 if b else 875
        pos = None
        for _ in range(10):
            vd.swipe(300, sy, 180, sy, 0.8)
            pos = vd.find_text(vd.ui_dump(), "补全")
            print("completion button pos", pos, flush=True)
            if pos and pos[0] < 340:
                break
        if pos:
            vd.tap(pos[0], pos[1], 2.5)
        pool = dump("rope2_completion")
        texts = [t for t, _ in pool]
        print("completion texts:", texts[:40], flush=True)
        rope_labels = [t for t in texts if t.strip() in
            ("诊断", "上报信息", "宿主", "工作区", "取选中文本", "通知")
            or "插件SDK" in t]
        check("completion_rope_symbols", len(rope_labels) >= 1,
              str(texts[:40]))
        vd.mark("rope2_completion")

        # Readonly: open SDK interface via drawer.
        before = vd.adb_shell(
            f"md5sum {BASE}/绳包/插件SDK/源代码/宿主接口.t")
        p2.key(111)  # ESC completion/keyboard
        vd.tap_text("文件树", 1.6, fallback=(21, 25))
        # Drawer opens with 绳包/插件SDK already expanded; only
        # expand the SDK 源代码 (last occurrence) if needed.
        for _ in range(4):
            pool = dump("rope2_drawer")
            if has("宿主接口.t", pool):
                b = p2.bounds_of("宿主接口.t", pool)
                vd.tap((b[0] + b[2]) / 2, (b[1] + b[3]) / 2, 1.6)
                break
            occ = [(t, bb) for t, bb in pool if t == "源代码"]
            print("drawer 源代码 occurrences", occ, flush=True)
            if len(occ) >= 2:
                import re as _re
                m = _re.match(r"\[(\d+),(\d+)\]\[(\d+),(\d+)\]",
                              occ[-1][1] or "")
                if m:
                    x0, y0, x1, y1 = (int(v) / vd.SCALE
                                      for v in m.groups())
                    vd.tap((x0 + x1) / 2, (y0 + y1) / 2, 1.4)
                    continue
            vd.tap_text("绳包", 1.4)
        time.sleep(1.5)
        pool = dump("rope2_readonly")
        texts = [t for t, _ in pool]
        print("readonly texts:", texts[:30], flush=True)
        check("readonly_opened", has("宿主接口.t", pool), str(texts[:25]))
        probe = p2.probe_log()
        check("readonly_hint",
              any("只读" in t for t in texts)
              or "open_file_readonly" in probe,
              str(texts[:25]))
        vd.tap(200, 300, 1.0)
        p2.type_text("abcXYZ")
        time.sleep(1.0)
        # Save attempt via Ctrl+S
        vd.adb_shell(f"input -d {vd.display_id} keycombination 113 47")
        time.sleep(1.5)
        after = vd.adb_shell(
            f"md5sum {BASE}/绳包/插件SDK/源代码/宿主接口.t")
        check("readonly_file_unchanged",
              before.split()[0] == after.split()[0] if before and after else False,
              f"{before} -> {after}")
        vd.mark("rope2_readonly")
    finally:
        vd.adb_shell(f"rm -rf {BASE} /sdcard/ui-vd.xml")
        print("cleanup Rope2Plugin", flush=True)
    # Highlight per-line pixels on fresh web project (sl2 scenario).
    sl2.scenario_sl2()
    print("RESULTS", p2.RESULTS, flush=True)

vd.SCENARIOS["rope2"] = scenario
vd.FRAME_MARKS["rope2"] = ["rope2_completion", "rope2_readonly",
                           "sl2_open", "sl2_scroll", "sl2_edit"]
if __name__ == "__main__":
    sys.argv = [sys.argv[0], "rope2"]
    vd.sh("adb", "push", os.path.expanduser(
        "~/phone-verify-inbox/scrcpy-server.jar"),
        "/data/local/tmp/scrcpy-server.jar")
    vd.main()
    failed = [n for n, ok in p2.RESULTS if not ok]
    print("ROPE2_RESULTS", p2.RESULTS, flush=True)
    sys.exit(1 if failed else 0)
