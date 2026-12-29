#!/usr/bin/env python3
# Acceptance 2026-12-22 (payload aster=96e470a): host-internal .t
# native plugin full chain + android-window template build smoke.
# Virtual display only; judge lock held by caller.
# Flow: UI create 结绳插件工程 -> try select 原生插件模板（.t）
# (item create_native_template_ui; if the create form has no
# template selector the item FAILs as product evidence and the
# project is converted on disk to the exact native-template
# materialization so the payload chain still gets judged) ->
# run-config 打包插件 (plugin_pack) -> .rmx contains plugin.so
# with 3 contract dynsym names -> run-config 调试运行
# (plugin_dev install+enable) -> editor dots menu 我的动作…
# probe native_plugin invoke ok=1 + toast -> UI create android
# project （空工程模板/安卓窗口） -> 调试打包运行 -> APK artifact.
# Self-created projects/plugin/smoke pkg removed at end.
import importlib.util
import os
import time
import zipfile

HERE = os.path.dirname(os.path.abspath(__file__))
spec = importlib.util.spec_from_file_location(
    "vd_tree1221", os.path.join(HERE, "vd-tree1221.py"))
tree = importlib.util.module_from_spec(spec)
spec.loader.exec_module(tree)
b = tree.b
vd = b.vd
p2 = b.p2

ITEMS = {}
PNAME = "TNativeHost1222"
PID = "example.tnativehost1222"
PNAME_UI = "TNativeHostPlugin"
ANAME = "TNativeSmoke1222"
APKG = "com.inanib.tnativesmoke1222"
SYMBOLS = [b"tiehuxer_native_query_v1", b"tiehuxer_native_call_v1",
           b"tiehuxer_native_set_host_v1"]


def item(n, ok, ev=""):
    ITEMS[n] = bool(ok)
    print(f"ITEM {n} {'PASS' if ok else 'FAIL'} {ev}", flush=True)


def sh(cmd):
    return vd.adb_shell(cmd)


def texts(pool):
    return [t for t, _, _ in pool]


def probe_lines(needle):
    return [ln for ln in b.probe_log().splitlines() if needle in ln]


def wait_probe_new(needle, before_count, timeout=240):
    deadline = time.time() + timeout
    while time.time() < deadline:
        lines = probe_lines(needle)
        if len(lines) > before_count:
            print("PROBE_NEW", lines[-1][-300:], flush=True)
            return lines[-1]
        time.sleep(2.0)
    print("PROBE_TIMEOUT", needle, probe_lines("plugin_project")[-3:],
          flush=True)
    return None


def tap_exact(label, pool, wait=1.8):
    p = b.pos(label, pool, exact=True)
    print("tap_exact", label, p, flush=True)
    if p:
        vd.tap(p[0], p[1], wait)
        return True
    return False


def edit_field(pool, old, new, occurrence=0):
    """Tap field showing `old`, select-all, type `new`; verify."""
    cands = [(bb) for t, bb, _ in pool if t == old]
    cands.sort(key=lambda bb: bb[1])
    print("edit_field", old, "->", new, "cands", cands, flush=True)
    if len(cands) <= occurrence:
        return False
    bb = cands[occurrence]
    vd.tap((bb[0] + bb[2]) / 2, (bb[1] + bb[3]) / 2, 1.2)
    sh(f"input -d {vd.display_id} keycombination 113 29")
    time.sleep(0.5)
    sh(f"input -d {vd.display_id} text {new}")
    time.sleep(0.8)
    pool2 = b.dump_valid("field_edited", 3)
    ok = b.has(new, pool2)
    print("edit_field verify", new, ok, texts(pool2)[:25], flush=True)
    # BACK exits the create form (b-round cascade); tap the form
    # title to drop focus/keyboard instead.
    vd.tap(205, 22, 0.8)
    return ok


def edit_labeled(pool, label, new):
    """Tap the field under `label`, select-all, type `new`."""
    labs = [bb for tx, bb, _ in pool if tx == label]
    print("edit_labeled", label, "->", new, labs, flush=True)
    if not labs:
        return False
    bb = labs[0]
    vd.tap(205, bb[3] + 20, 1.2)
    sh(f"input -d {vd.display_id} keycombination 113 29")
    time.sleep(0.5)
    sh(f"input -d {vd.display_id} text {new}")
    time.sleep(0.8)
    pool2 = b.dump_valid("field_edited", 3)
    ok = b.has(new, pool2)
    print("edit_labeled verify", new, ok, texts(pool2)[:25], flush=True)
    vd.tap(205, 22, 0.8)
    return ok


def open_create():
    pool = b.launch_home()
    vd.tap(351, 838, 1.6)  # FAB
    pool = b.dump_valid("create_sheet")
    if not tap_exact("创建工程", pool, 2.0):
        vd.tap(205, 664, 2.0)
    return b.dump_valid("create_form")


def select_type(pool, type_name):
    # Tap current type value center (spinner row), then target row.
    for attempt in range(3):
        if b.has(type_name, pool) and b.has("工程名称", pool) and \
                not b.has("结绳安卓工程", pool):
            return pool
        cur = None
        for t, bb, _ in pool:
            if t.startswith("结绳") and t.endswith("工程"):
                cur = bb
                break
        print("type current bounds", cur, texts(pool)[:25], flush=True)
        if cur:
            vd.tap((cur[0] + cur[2]) / 2, (cur[1] + cur[3]) / 2, 1.6)
        else:
            vd.tap(280, 169, 1.6)
        pool = b.dump_valid("type_list")
        print("type list", texts(pool)[:30], flush=True)
        if tap_exact(type_name, pool, 2.0):
            pool = b.dump_valid("create_form_typed")
            print("typed form", texts(pool)[:30], flush=True)
            if b.has(type_name, pool):
                return pool
    return pool


def submit_create():
    for attempt in range(4):
        pool = b.dump_valid("create_submit")
        p = b.pos("创建", pool, exact=True, ymin=300)
        print("submit 创建 pos", p, texts(pool)[-15:], flush=True)
        if p:
            vd.tap(p[0], p[1], 3.0)
            return b.dump_valid("after_create")
        vd.swipe(205, 800, 205, 500, 1.0)
    return b.dump_valid("after_create_miss")


def run_config(label, probe_needle, timeout=300):
    """Editor -> 运行配置 sheet -> tap row (executes immediately)."""
    before = len(probe_lines(probe_needle)) if probe_needle else 0
    pool = b.dump_valid("editor_for_run")
    for attempt in range(4):
        if not b.has("运行配置", pool):
            pool = b.open_project(PNAME if label in
                                  ("打包插件", "调试运行") else ANAME)
        b.tap_text("运行配置", pool, 1.8, exact=False,
                   fallback=(140, 25))
        pool = b.dump_valid("run_sheet")
        print("run sheet", label, texts(pool)[:30], flush=True)
        p = b.pos(label, pool, exact=True, ymin=300)
        if p:
            vd.tap(p[0], p[1], 1.0)
            break
        b.key(4, 0.8)
        pool = b.dump_valid("editor_retry")
    if probe_needle:
        return wait_probe_new(probe_needle, before, timeout)
    return ""


NATIVE_MANIFEST = """{
  "id": "%s",
  "name": "%s",
  "engine": "native",
  "description": ".t 原生插件：编辑器菜单动作（零 C 契约模板）",
  "versionCode": 1,
  "versionName": "0.1",
  "minSupport": 3,
  "sdkVersion": 6,
  "vendor": {"name": "作者", "email": "", "url": ""},
  "target": "android-arm64-v8a",
  "page_size": "any",
  "execution_modes": ["worker_process"],
  "main": "plugin.so",
  "extension": [
    {
      "point": "domain.menu",
      "class": "原生插件",
      "ui": {"id": "my-action", "title": "我的动作…", "order": 1000, "group": "plugin"}
    }
  ],
  "services": ["tiehuxer.host.project", "tiehuxer.host.progress", "tiehuxer.host.diagnostics"],
  "settings": []
}
"""

NATIVE_ENTRY = """类 原生插件
    @静态
    方法 标识(): 文本
        返回 [[%s]]
    结束 方法

    @静态
    方法 菜单动作(参数: 菜单动作参数): 插件结果
        变量 项目 : 项目信息 = 原生宿主.项目信息()
        原生宿主.报告进度([[工作中]], 50)
        返回 插件结果.通知([[你好，.t 原生插件！项目：]] + 项目.名称)
    结束 方法
结束 类
"""


def convert_to_native_template(base):
    """Exact native-template materialization (project_store.cpp
    PluginManifestJson native + NativePluginEntrySource), used
    only when the create UI cannot select the template."""
    manifest = NATIVE_MANIFEST % (PID, PNAME_UI)
    entry = NATIVE_ENTRY % PID
    for path, body in ((f"{base}/META-INF/program.json", manifest),
                       (f"{base}/源代码/初始代码.t", entry)):
        sh(f"cat > {path} <<'EOF_TNH'\n{body}EOF_TNH")
    meta = sh(f"cat {base}/project.meta")
    print("meta before convert", meta.replace("\n", " | "), flush=True)
    sh(f"sed -i 's/^template=.*/template=tieapp_plugin_native/' "
       f"{base}/project.meta")
    print("manifest now", sh(f"cat {base}/META-INF/program.json")[:400],
          flush=True)


SNAME = "TScriptHost1222"


def card_bounds(pool, name):
    """Template card entry: same text as the title row but tall
    (~300dp card vs ~17dp title)."""
    for t, bb, _ in pool:
        if t == name and bb[3] - bb[1] > 200:
            return bb
    return None


def open_template_list(pool, tag):
    """Tap 选择 until the template page (group headers / cards)
    is actually showing; a single tap can land during the type
    switch animation and only focus the row (e-round cascade)."""
    for attempt in range(4):
        if card_bounds(pool, "脚本插件模板") or \
                card_bounds(pool, "原生插件模板（.t）") or \
                card_bounds(pool, "空工程模板"):
            return pool
        if not tap_exact("选择", pool, 2.0):
            vd.tap(360, 248, 2.0)
        pool = b.dump_valid(tag)
        print("template list attempt", attempt, texts(pool)[:20],
              flush=True)
    return pool


def tap_card(pool, name):
    bb = card_bounds(pool, name)
    print("tap_card", name, bb, flush=True)
    if not bb:
        return tap_exact(name, pool, 2.0)
    vd.tap((bb[0] + bb[2]) / 2, (bb[1] + bb[3]) / 2, 2.0)
    return True


def template_grid_check(pool, label):
    """2026-12-23 user screenshot: category cards were single-column
    with a giant icon. Cards must be half-grid width (~202dp on
    the 411dp reference, never full width), with a frame snap as
    pixel evidence per theme. Card bounds, not title text width
    (e-round judge flaw: title 96dp measured instead of card)."""
    widths = {}
    for name in ("脚本插件模板", "原生插件模板（.t）"):
        bb = card_bounds(pool, name)
        if bb:
            widths[name] = round(bb[2] - bb[0], 1)
    frame = b.snap(f"template_grid_{label}")
    ok = len(widths) == 2 and all(150 < w < 260 for w in widths.values())
    item(f"template_grid_{label}", ok and frame is not None,
         f"card_widths={widths} frame={frame}")
    return ok


def script_chain():
    base = f"/sdcard/AsterIDE/Projects/{SNAME}"
    sh(f"rm -rf {base}; true")
    pool = open_create()
    pool = select_type(pool, "结绳插件工程")
    pool = open_template_list(pool, "script_template_list")
    print("script templates", texts(pool)[:30], flush=True)
    grouped = b.has("脚本插件", pool) and b.has("原生插件", pool)
    template_grid_check(pool, "light")
    selected = tap_card(pool, "脚本插件模板")
    # f-round: one dump_valid can return [] when every attempt
    # discards a main-display tree; retry, and re-tap the card if
    # the template page is still showing.
    pool = []
    for attempt in range(5):
        pool = b.dump_valid("script_form")
        if b.has("工程名称", pool):
            break
        if card_bounds(pool, "脚本插件模板"):
            selected = tap_card(pool, "脚本插件模板") or selected
        time.sleep(1.0)
    item("create_script_template_ui", grouped and selected and
         b.has("脚本插件模板", pool) and b.has("工程名称", pool),
         f"grouped={grouped} form={texts(pool)[:20]}")
    edit_labeled(pool, "工程名称", SNAME)
    pool = submit_create()
    files = sh(f"ls {base} {base}/源代码 {base}/META-INF 2>&1")
    manifest = sh(f"cat {base}/META-INF/program.json 2>&1")
    meta = sh(f"cat {base}/project.meta 2>&1")
    print("script files", files.replace("\n", " | "), flush=True)
    print("script manifest", manifest[:400], flush=True)
    item("create_script_plugin_project",
         "program.json" in files and "tieapp_plugin" in meta and
         '"engine": "native"' not in manifest,
         f"meta={meta.replace(chr(10),' | ')[:200]}")
    sh(f"rm -rf {base}; true")
    b.launch_home()


def plugin_chain():
    base = f"/sdcard/AsterIDE/Projects/{PNAME}"
    pool = open_create()
    pool = select_type(pool, "结绳插件工程")
    print("plugin form", texts(pool)[:30], flush=True)
    # Template selection attempt.
    has_selector = b.has("工程模板", pool) or b.has("选择", pool)
    template_selected = False
    if has_selector:
        pool = open_template_list(pool, "template_list")
        print("templates", texts(pool)[:30], flush=True)
        template_selected = tap_card(pool, "原生插件模板（.t）")
        if not template_selected:
            tap_exact("返回", pool, 1.6)
        pool = b.dump_valid("create_form_after_template")
    item("create_native_template_ui", template_selected,
         f"has_selector={has_selector} form={texts(pool)[:25]}")
    # Form field state persists across creates (script chain ran
    # first), so edit by label position, not by current value.
    ok_name = edit_labeled(pool, "工程名称", PNAME)
    pool = b.dump_valid("form_name")
    ok_id = edit_labeled(pool, "插件标识", PID)
    pool = b.dump_valid("form_id")
    ok_pname = edit_labeled(pool, "插件名称", PNAME_UI)
    print("field edits", ok_name, ok_id, ok_pname, flush=True)
    pool = submit_create()
    print("after create", texts(pool)[:25], flush=True)
    files = sh(f"ls {base} {base}/源代码 {base}/META-INF 2>&1")
    manifest = sh(f"cat {base}/META-INF/program.json 2>&1")
    meta = sh(f"cat {base}/project.meta 2>&1")
    print("project files", files.replace("\n", " | "), flush=True)
    print("manifest", manifest[:500], flush=True)
    print("meta", meta.replace("\n", " | "), flush=True)
    created = "program.json" in files and PID in manifest
    item("create_plugin_project", created,
         f"files={files.replace(chr(10),' | ')[:250]}")
    if not created:
        return
    entry_src = sh(f"cat {base}/源代码/初始代码.t 2>&1")
    native_materialized = ('"engine": "native"' in manifest
                           and "tieapp_plugin_native" in meta
                           and "菜单动作" in entry_src
                           and "menu_action" not in entry_src)
    item("native_template_materialized", native_materialized,
         f"meta={meta.replace(chr(10),' | ')[:200]}")
    if not native_materialized:
        convert_to_native_template(base)
        manifest = sh(f"cat {base}/META-INF/program.json")
        print("converted manifest native=",
              '"engine": "native"' in manifest, flush=True)
        # Reopen so editor/registries see converted project.
        sh("am force-stop com.inanib.aster")
        time.sleep(1.0)
        pool = b.open_project(PNAME)
        print("reopened editor", texts(pool)[:20], flush=True)
    # Unique menu title: the user's own installed native plugin
    # also contributes 我的动作… (e-round invoke hit theirs).
    sh(f"sed -i 's/我的动作…/TNativeHost动作/' "
       f"{base}/META-INF/program.json")
    # plugin_pack
    line = run_config("打包插件", "plugin_project pack", 300)
    rmx = (f"{base}/build/outputs/generateTiePlugins/undefined/"
           f"{PNAME}.rmx")
    ls = sh(f"ls -la {base}/build/outputs/generateTiePlugins/"
            f"undefined/ 2>&1")
    print("rmx ls", ls, flush=True)
    item("plugin_pack_ok", bool(line) and "ok=1" in line
         and ".rmx" in ls, f"probe={line} ls={ls[:250]}")
    # .rmx contents + dynsym contract symbols
    names, syms, so_size = [], [], 0
    try:
        z = zipfile.ZipFile(rmx)
        names = z.namelist()
        entry = ("targets/android-arm64-v8a/resources/legacy.so")
        if entry in names:
            data = z.read(entry)
            so_size = len(data)
            syms = [s.decode() for s in SYMBOLS if s in data]
    except Exception as e:
        print("rmx read fail", e, flush=True)
    item("rmx_direct_bundle",
         "bundle.json" in names and entry in names and so_size > 0
         and "META-INF/program.json" not in names,
         f"names={names} so_size={so_size}")
    item("plugin_so_contract_symbols", len(syms) == 3, f"syms={syms}")
    # plugin_dev install+enable
    pool = b.open_project(PNAME)
    line = run_config("调试运行", "plugin_project dev", 300)
    # Direct native dev install is async PluginKit; wait its probe.
    direct = ""
    for _ in range(60):
        lines = probe_lines("plugin_project dev direct")
        if lines:
            direct = lines[-1]
            break
        time.sleep(1.0)
    prog = sh(f"ls /sdcard/AsterIDE/Programs/{PID}/ 2>&1")
    print("programs ls", prog, flush=True)
    item("plugin_dev_direct_install",
         bool(line) and "ok=1" in line and "ok=1" in direct
         and PID in direct,
         f"probe={line} direct={direct} prog={prog[:200]}")
    # Editor dots menu invoke
    pool = b.open_project(PNAME)
    before = len(probe_lines("native_plugin invoke"))
    tapped = False
    for attempt in range(4):
        vd.tap(388, 25, 1.6)
        pool = b.dump_valid("dots_menu")
        print("dots menu", texts(pool)[:30], flush=True)
        if b.has("TNativeHost动作", pool):
            tapped = tap_exact("TNativeHost动作", pool, 2.2)
            break
        vd.tap(200, 500, 0.9)
    line = wait_probe_new("native_plugin invoke", before, 60)
    toasts = [ln for ln in probe_lines("csc_bridge toast")]
    item("menu_invoke_ok", tapped and bool(line) and "ok=1" in line
         and PID in line, f"probe={line}")
    item("menu_invoke_toast",
         any("你好，.t 原生插件" in ln for ln in toasts),
         f"toasts={toasts[-3:]}")


def android_smoke():
    base = f"/sdcard/AsterIDE/Projects/{ANAME}"
    pool = open_create()
    pool = select_type(pool, "结绳安卓工程")
    print("android form", texts(pool)[:30], flush=True)
    # Default template 空工程模板 (安卓窗口）; select explicitly if
    # the selector is present.
    if b.has("选择", pool):
        pool = open_template_list(pool, "android_templates")
        print("android templates", texts(pool)[:30], flush=True)
        if card_bounds(pool, "空工程模板"):
            tap_card(pool, "空工程模板")
        elif b.has("工程名称", pool):
            pass  # list never opened; default template stands
        else:
            tap_exact("返回", pool, 1.6)
        pool = b.dump_valid("android_form2")
    ok_name = edit_field(pool, "我的应用", ANAME, 0)
    pool = b.dump_valid("aform_name")
    # app_name follows or still 我的应用； package derived.
    if b.has("我的应用", pool):
        edit_field(pool, "我的应用", ANAME, 0)
        pool = b.dump_valid("aform_app")
    print("android form filled", texts(pool)[:30], flush=True)
    pool = submit_create()
    print("android after create", texts(pool)[:25], flush=True)
    files = sh(f"ls {base} {base}/源代码 2>&1")
    meta = sh(f"cat {base}/project.meta 2>&1")
    print("android files", files.replace("\n", " | "), flush=True)
    print("android meta", meta.replace("\n", " | "), flush=True)
    created = "初始代码.t" in files
    item("create_android_project", created,
         f"meta={meta.replace(chr(10),' | ')[:250]}")
    if not created:
        return
    # Derive actual package from meta for install handling.
    pkg = APKG
    for ln in meta.splitlines():
        if "=" in ln:
            k, v = ln.split("=", 1)
            if k.strip() in ("package_name", "app_pkg") and v.strip():
                pkg = v.strip()
    print("smoke pkg", pkg, flush=True)
    sh("logcat -c")
    run_config("调试打包运行", None)
    built = b.wait_build(300)
    installed = b.handle_install(pkg, 240) if built else False
    apk_ls = sh(f"ls -la {base}/build/outputs/generateApk/debug/ 2>&1")
    print("apk ls", apk_ls, flush=True)
    # APK artifact on disk is the build evidence; the install
    # dialog (foreign pool) can outlast wait_build's window.
    item("android_template_build_apk",
         ".apk" in apk_ls,
         f"built={built} installed={installed} ls={apk_ls[:300]}")
    sh(f"pm uninstall {pkg}; true")


def scenario():
    b.try_screencap()
    if not b._screencap_ok:
        b.start_feeder()
        time.sleep(2.0)
    main_before = sh("dumpsys activity activities | "
                     "grep topResumedActivity")
    print("main_before", main_before, flush=True)
    print("projects_before", sh("ls /sdcard/AsterIDE/Projects"),
          flush=True)
    orig_theme = None
    try:
        sh("am force-stop com.inanib.aster")
        sh(f"rm -rf /sdcard/AsterIDE/Projects/{PNAME} "
           f"/sdcard/AsterIDE/Projects/{SNAME} "
           f"/sdcard/AsterIDE/Projects/{ANAME} "
           f"/sdcard/AsterIDE/Programs/{PID}; true")
        b.launch_home()
        pool = b.bottom_nav("设置")
        for t, _, _ in pool:
            if t in ("默认暗色主题", "默认亮色主题", "跟随系统"):
                orig_theme = t
        b.set_theme("默认亮色主题")
        sh("logcat -c")
        script_chain()
        plugin_chain()
        android_smoke()
        # Dark-theme template grid pixel check (same page).
        b.set_theme("默认暗色主题")
        pool = open_create()
        pool = select_type(pool, "结绳插件工程")
        pool = open_template_list(pool, "template_list_dark")
        print("dark templates", texts(pool)[:30], flush=True)
        template_grid_check(pool, "dark")
        b.launch_home()
    finally:
        try:
            label = {"跟随系统": "跟随系统（自有）",
                     None: "默认亮色主题"}.get(orig_theme, orig_theme)
            b.set_theme(label)
        except Exception as e:
            print("theme restore fail", e, flush=True)
        b._feeder["stop"] = True
        # Uninstall plugin via Programs removal + private copy;
        # UI uninstall is covered by vd-t-native-p5 script.
        sh(f"rm -rf /sdcard/AsterIDE/Projects/{PNAME} "
           f"/sdcard/AsterIDE/Projects/{SNAME} "
           f"/sdcard/AsterIDE/Projects/{ANAME} "
           f"/sdcard/AsterIDE/Programs/{PID} /sdcard/ui-vd.xml; true")
        sh(f"su -c 'rm -rf /data/data/com.inanib.aster/files/"
           f"native-plugins/{PID}' ; true")
        print("projects_after", sh("ls /sdcard/AsterIDE/Projects"),
              flush=True)
        print("programs_after", sh("ls /sdcard/AsterIDE/Programs"),
              flush=True)
        print("main_after", sh("dumpsys activity activities | "
                               "grep topResumedActivity"), flush=True)
    print("ITEMS_SUMMARY", ITEMS, flush=True)
    failed = [k for k, v in ITEMS.items() if not v]
    print("HOSTNATIVE1222_DONE failed=", failed, flush=True)


vd.SCENARIOS["hostnative1222"] = scenario
vd.FRAME_MARKS["hostnative1222"] = []
if __name__ == "__main__":
    import sys
    if len(sys.argv) < 2:
        sys.argv = [sys.argv[0], "hostnative1222"]
    vd.sh("adb", "push", os.path.expanduser(
        "~/phone-verify-inbox/scrcpy-server.jar"),
        "/data/local/tmp/scrcpy-server.jar")
    vd.main()
