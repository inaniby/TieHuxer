#!/usr/bin/env python3
# Context completion acceptance (2026-12-19): member-dot popup must
# show only the receiver type's SDK members, not locals/keywords.
# Run in Termux AFTER APK installed. Self-created CtxPlugin only.
import importlib.util, os, time
HERE = os.path.dirname(os.path.abspath(__file__))
def load(name, fn):
    spec = importlib.util.spec_from_file_location(name, os.path.join(HERE, fn))
    m = importlib.util.module_from_spec(spec); spec.loader.exec_module(m)
    return m
sl2 = load("vd_sl2", "vd-sl2.py")
p2, vd = sl2.p2, sl2.vd
check, has, dump = p2.check, p2.has, p2.dump
BASE = "/sdcard/AsterIDE/projects/CtxPlugin"

def invoke_completion():
    pool = dump("ctx_symbol_bar")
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
    return dump("ctx_completion")

def scenario():
    vd.adb_shell(f"rm -rf {BASE}")
    vd.adb_shell(f"mkdir -p {BASE}/META-INF {BASE}/源代码")
    vd.adb_shell(
        f"printf 'name=CtxPlugin\\ntemplate=tieapp_plugin\\n"
        f"project_type=tiehuxer.plugin\\nplugin_id=example.ctx\\n"
        f"plugin_name=Ctx插件\\nauthor=作者\\nsdk_version=1\\n' "
        f"> {BASE}/project.meta")
    vd.adb_shell(
        f"printf '诊断\\n类 Ctx插件\\n"
        f"    方法 菜单动作(次数 : 整数型)\\n"
        f"        变量 临时值 : 整数型 = 次数\\n"
        f"    结束 方法\\n结束 类\\n' "
        f"> {BASE}/源代码/初始代码.t")
    vd.adb_shell(
        "printf '{\\\"id\\\":\\\"example.ctx\\\",\\\"name\\\":\\\"Ctx插件\\\","
        "\\\"engine\\\":\\\"script\\\",\\\"versionCode\\\":1,"
        "\\\"versionName\\\":\\\"0.1\\\",\\\"minSupport\\\":3,"
        "\\\"sdkVersion\\\":1,\\\"main\\\":\\\"源代码/初始代码.t\\\","
        "\\\"extension\\\":[{\\\"point\\\":\\\"domain.menu\\\","
        "\\\"class\\\":\\\"Ctx插件\\\",\\\"ui\\\":{\\\"id\\\":\\\"a\\\","
        "\\\"title\\\":\\\"动作…\\\"}}],\\\"services\\\":"
        "[\\\"tiehuxer.host.diagnostics\\\"],\\\"settings\\\":[]}' "
        f"> {BASE}/META-INF/program.json")
    try:
        p2.open_editor("CtxPlugin")
        time.sleep(2.0)
        pool = dump("ctx_editor")
        check("editor_open", has("初始代码.t", pool),
              str([t for t, _ in pool][:20]))
        # Caret to end of the 诊断. line (line 4) by keyboard:
        # focus editor, MOVE_HOME, down x3, MOVE_END.
        vd.tap(70, 98, 1.2)  # first line: 诊断
        p2.key(123)  # MOVE_END
        # Type '.' from the symbol bar: trigger-character path.
        pos = vd.find_text(vd.ui_dump(), ".")
        print("dot button pos", pos, flush=True)
        if pos:
            vd.tap(pos[0], pos[1], 2.5)
        pool = dump("ctx_completion")
        texts0 = [t.strip() for t, _ in pool]
        print("dot-trigger texts:", texts0[:40], flush=True)
        if not any("上报" in t for t in texts0):
            pool = invoke_completion()
        texts = [t.strip() for t, _ in pool]
        print("member completion texts:", texts[:40], flush=True)
        check("member_sdk_only",
              any("上报" in t for t in texts)
              and "临时值" not in texts
              and "菜单动作" not in texts
              and "关键字" not in " ".join(texts),
              str(texts[:40]))
        vd.mark("ctx_member_completion")
    finally:
        vd.adb_shell(f"rm -rf {BASE} /sdcard/ui-vd.xml")
        print("cleanup CtxPlugin", flush=True)
    print("RESULTS", p2.RESULTS, flush=True)

vd.SCENARIOS["ctxcompletion"] = scenario
vd.FRAME_MARKS["ctxcompletion"] = ["ctx_member_completion"]
if __name__ == "__main__":
    import sys
    sys.argv = [sys.argv[0], "ctxcompletion"]
    vd.sh("adb", "push", os.path.expanduser(
        "~/phone-verify-inbox/scrcpy-server.jar"),
        "/data/local/tmp/scrcpy-server.jar")
    vd.main()
    failed = [n for n, ok in p2.RESULTS if not ok]
    print("CTX_RESULTS", p2.RESULTS, flush=True)
    sys.exit(1 if failed else 0)
