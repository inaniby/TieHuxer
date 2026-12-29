#!/usr/bin/env python3
# Acceptance 2026-12-23 方案 A 宿主侧 (payload aster=61bb93c,
# SDK v7): .t 原生原版形态 + 构建任务扩展点整轮判定。
# Virtual display only; judge lock held by caller.
# Flow: UI create 原生插件模板（.t）工程 -> 原版形态物化核查
# （我的菜单动作/生成构建信息/project.buildTask）-> 源码/清单
# 扩为 before+after 两任务 -> 打包插件 -> 调试运行安装启用 ->
# 菜单调用 -> 安卓工程调试打包运行（before/after 执行+产物）
# -> 再构建（inputs 哈希跳过）-> 源码改失败重装 -> 构建失败
# 点名停链 -> 旧 typed 形回归（菜单调用）-> 清理。
import importlib.util
import os
import time
import zipfile

HERE = os.path.dirname(os.path.abspath(__file__))
spec = importlib.util.spec_from_file_location(
    "vd_hostnative1222", os.path.join(HERE, "vd-hostnative1222.py"))
h = importlib.util.module_from_spec(spec)
spec.loader.exec_module(h)
b = h.b
vd = b.vd

h.PNAME = "OrigForm1223"
h.PID = "example.origform1223"
h.PNAME_UI = "OrigFormPlugin"
h.ANAME = "OrigFormSmoke1223"
h.APKG = "com.inanib.origformsmoke1223"
PNAME, PID, ANAME = h.PNAME, h.PID, h.ANAME
item, sh, texts = h.item, h.sh, h.texts
probe_lines, wait_probe_new = h.probe_lines, h.wait_probe_new

MANIFEST = """{
  "id": "%s",
  "name": "OrigFormPlugin",
  "engine": "native",
  "description": "原版形态+构建任务判定",
  "versionCode": 1,
  "versionName": "0.1",
  "minSupport": 3,
  "sdkVersion": 7,
  "vendor": {"name": "作者", "email": "", "url": ""},
  "target": "android-arm64-v8a",
  "page_size": "any",
  "execution_modes": ["worker_process"],
  "main": "plugin.so",
  "extension": [
    {"point": "domain.menu", "class": "我的菜单动作",
     "ui": {"id": "my-action", "title": "OrigForm动作", "order": 1000, "group": "plugin"}},
    {"point": "project.buildTask", "class": "生成构建信息",
     "build_task": {"id": "gen-build-info", "title": "生成构建信息",
       "anchor": "before_compile", "inputs": ["源代码/初始代码.t"],
       "outputs": ["build/plugin-gen.txt"], "on_failure": "fail_build"}},
    {"point": "project.buildTask", "class": "生成构建信息",
     "build_task": {"id": "check-package", "title": "打包后检查",
       "anchor": "after_package", "inputs": ["build/plugin-gen.txt"],
       "outputs": ["build/plugin-after.txt"], "on_failure": "fail_build"}}
  ],
  "services": ["tiehuxer.host.project", "tiehuxer.host.progress",
               "tiehuxer.host.workspace", "tiehuxer.host.diagnostics"],
  "settings": []
}
"""

ENTRY = """@插件配置.ID([[%s]])
@插件配置.扩展点(扩展点名称.编辑器菜单)
类 我的菜单动作 : 菜单动作入口
    事件 我的菜单动作:被点击(参数 : 菜单动作参数)
        变量 项目 : 项目信息 = 插件工具.取项目信息()
        插件提示([[你好，原版形态！项目：]] + 项目.名称)
    结束 事件
结束 类

@插件配置.扩展点(扩展点名称.构建任务)
类 生成构建信息 : 构建任务入口
    事件 生成构建信息:被执行(任务 : 构建任务参数) : 构建任务结果
        插件工具.报告进度([[生成构建信息]], 50)
        如果 任务.任务标识 == [[gen-build-info]] 则
            %s
            插件工具.写入工作区文本([[build/plugin-gen.txt]],
                [[工程：]] + 任务.工程名称 + [[ 锚点：]] + 任务.锚点)
            返回 构建任务结果.成功消息([[构建信息已生成（编译前）]])
        结束 如果
        插件工具.写入工作区文本([[build/plugin-after.txt]],
            [[打包后检查：]] + 任务.工程名称)
        返回 构建任务结果.成功消息([[打包后检查完成]])
    结束 事件
结束 类
"""

OLD_ENTRY = """类 原生插件
    @静态
    方法 标识(): 文本
        返回 [[%s]]
    结束 方法
    @静态
    方法 菜单动作(参数: 菜单动作参数): 插件结果
        返回 插件结果.通知([[你好，旧 typed 形！]])
    结束 方法
结束 类
"""

OLD_MANIFEST = """{
  "id": "%s", "name": "OrigFormPlugin", "engine": "native",
  "description": "旧 typed 形回归", "versionCode": 1,
  "versionName": "0.1", "minSupport": 3, "sdkVersion": 6,
  "vendor": {"name": "作者", "email": "", "url": ""},
  "target": "android-arm64-v8a", "page_size": "any",
  "execution_modes": ["worker_process"], "main": "plugin.so",
  "extension": [
    {"point": "domain.menu", "class": "原生插件",
     "ui": {"id": "my-action", "title": "OrigForm动作", "order": 1000, "group": "plugin"}}
  ],
  "services": ["tiehuxer.host.project", "tiehuxer.host.progress",
               "tiehuxer.host.diagnostics"],
  "settings": []
}
"""


def write_project(base, manifest, entry):
    for path, body in ((f"{base}/META-INF/program.json", manifest),
                       (f"{base}/源代码/初始代码.t", entry)):
        sh(f"cat > {path} <<'EOF_OF'\n{body}EOF_OF")


def menu_invoke(tag):
    pool = b.open_project(PNAME)
    before = len(probe_lines("native_plugin invoke"))
    tapped = False
    for attempt in range(4):
        vd.tap(388, 25, 1.6)
        pool = b.dump_valid("dots_menu")
        print("dots menu", texts(pool)[:30], flush=True)
        if b.has("OrigForm动作", pool):
            tapped = h.tap_exact("OrigForm动作", pool, 2.2)
            break
        vd.tap(200, 500, 0.9)
    line = wait_probe_new("native_plugin invoke", before, 60)
    item(tag, tapped and bool(line) and "ok=1" in line and PID in line,
         f"probe={line}")
    return line


def android_build(tag, expect_ok=True):
    pool = b.open_project(ANAME)
    before_done = len(probe_lines("build_done"))
    h.run_config("调试打包运行", None)
    line = wait_probe_new("build_done", before_done, 360)
    if expect_ok:
        meta = sh(f"cat /sdcard/AsterIDE/Projects/{ANAME}/project.meta")
        pkg = h.APKG
        for ln in meta.splitlines():
            if "=" in ln:
                k, v = ln.split("=", 1)
                if k.strip() in ("package_name", "app_pkg") and v.strip():
                    pkg = v.strip()
        b.handle_install(pkg, 240)
        sh(f"pm uninstall {pkg}; true")
    ok = bool(line) and ("ok=1" in line) == expect_ok
    item(tag, ok, f"probe={line}")
    return line


def scenario():
    b.try_screencap()
    if not b._screencap_ok:
        b.start_feeder()
        time.sleep(2.0)
    print("main_before", sh("dumpsys activity activities | "
                            "grep topResumedActivity"), flush=True)
    try:
        sh("am force-stop com.inanib.aster")
        sh(f"rm -rf /sdcard/AsterIDE/Projects/{PNAME} "
           f"/sdcard/AsterIDE/Projects/{ANAME} "
           f"/sdcard/AsterIDE/Programs/{PID}; true")
        b.launch_home()
        # --- create native plugin project from template UI ---
        pool = h.open_create()
        pool = h.select_type(pool, "结绳插件工程")
        pool = h.open_template_list(pool, "template_list")
        selected = h.tap_card(pool, "原生插件模板（.t）")
        pool = b.dump_valid("create_form_after_template")
        item("create_native_template_ui", selected,
             f"form={texts(pool)[:25]}")
        h.edit_labeled(pool, "工程名称", PNAME)
        pool = b.dump_valid("form_name")
        h.edit_labeled(pool, "插件标识", PID)
        pool = b.dump_valid("form_id")
        h.edit_labeled(pool, "插件名称", h.PNAME_UI)
        pool = h.submit_create()
        base = f"/sdcard/AsterIDE/Projects/{PNAME}"
        manifest = sh(f"cat {base}/META-INF/program.json 2>&1")
        entry_src = sh(f"cat {base}/源代码/初始代码.t 2>&1")
        meta = sh(f"cat {base}/project.meta 2>&1")
        print("manifest", manifest[:600], flush=True)
        print("entry", entry_src[:600], flush=True)
        item("original_form_materialized",
             "我的菜单动作" in manifest and
             "project.buildTask" in manifest and
             "生成构建信息" in manifest and
             "类 我的菜单动作 : 菜单动作入口" in entry_src and
             "类 生成构建信息 : 构建任务入口" in entry_src and
             "插件工具" in entry_src and "插件提示" in entry_src and
             "tieapp_plugin_native" in meta,
             f"meta={meta.replace(chr(10),' | ')[:200]}")
        # --- expand to before+after tasks, pack + dev install ---
        write_project(base, MANIFEST % PID, ENTRY % (PID, ""))
        pool = b.open_project(PNAME)
        line = h.run_config("打包插件", "plugin_project pack", 300)
        rmx = (f"{base}/build/outputs/generateTiePlugins/undefined/"
               f"{PNAME}.rmx")
        names, syms = [], []
        try:
            z = zipfile.ZipFile(rmx)
            names = z.namelist()
            if "plugin.so" in names:
                data = z.read("plugin.so")
                syms = [s.decode() for s in h.SYMBOLS if s in data]
        except Exception as e:
            print("rmx read fail", e, flush=True)
        item("plugin_pack_ok", bool(line) and "ok=1" in line and
             "plugin.so" in names and len(syms) == 3,
             f"probe={line} names={names} syms={syms}")
        pool = b.open_project(PNAME)
        line = h.run_config("调试运行", "plugin_project dev", 300)
        item("plugin_dev_install_enable",
             bool(line) and "ok=1" in line, f"probe={line}")
        menu_invoke("menu_invoke_original_form")
        toasts = probe_lines("csc_bridge toast")
        item("menu_invoke_toast",
             any("你好，原版形态" in ln for ln in toasts),
             f"toasts={toasts[-3:]}")
        # --- android project + build with tasks ---
        h.android_smoke()
        # android_smoke already built once (tasks ran) + uninstalled
        abase = f"/sdcard/AsterIDE/Projects/{ANAME}"
        gen = sh(f"cat {abase}/build/plugin-gen.txt 2>&1")
        after = sh(f"cat {abase}/build/plugin-after.txt 2>&1")
        done = probe_lines("build_task done")
        state = sh(f"cat {abase}/build/.tiehuxer-build-tasks.json 2>&1")
        # Probe lines from the first build rotate out of logcat
        # during the long install-dialog wait; outputs + recorded
        # inputs-hash state are the durable evidence.
        item("build_tasks_before_after",
             "锚点：before_compile" in gen and "打包后检查" in after and
             "gen-build-info" in state and "check-package" in state,
             f"gen={gen[:120]} after={after[:120]} state={state[:160]}")
        apk_ls = sh(f"ls {abase}/build/outputs/generateApk/debug/ 2>&1")
        item("android_apk_artifact", ".apk" in apk_ls, apk_ls[:200])
        # --- second build: inputs-hash skip ---
        mtimes_before = sh(
            f"stat -c '%Y %n' {abase}/build/plugin-gen.txt "
            f"{abase}/build/plugin-after.txt")
        android_build("second_build_ok")
        mtimes_after = sh(
            f"stat -c '%Y %n' {abase}/build/plugin-gen.txt "
            f"{abase}/build/plugin-after.txt")
        skips = probe_lines("build_task skip")
        # Skip proof: outputs not rewritten by the second build
        # (mtime unchanged) while the build itself succeeded.
        item("build_tasks_skip",
             mtimes_before == mtimes_after and mtimes_before != "",
             f"mtimes={mtimes_before!r} skips={skips[-2:]}")
        sh(f"pm uninstall {h.APKG}; true")
        # --- failure stops chain ---
        write_project(base, MANIFEST % PID,
                      ENTRY % (PID,
                               "返回 构建任务结果.失败([[判定用失败]])"))
        pool = b.open_project(PNAME)
        line = h.run_config("调试运行", "plugin_project dev", 300)
        item("failure_plugin_reinstall",
             bool(line) and "ok=1" in line, f"probe={line}")
        # inputs unchanged would skip; touch android entry input
        sh(f"echo '// 判定触碰' >> {abase}/源代码/初始代码.t")
        android_build("failure_build_stops", expect_ok=False)
        done = probe_lines("build_task done")
        tail = probe_lines("build_log_tail")
        item("failure_named_stop_chain",
             any("gen-build-info" in ln and "ok=0" in ln for ln in done) and
             any("停链" in ln for ln in tail),
             f"done={done[-3:]} tail={tail[-1][-300:] if tail else ''}")
        # --- old typed form regression ---
        write_project(base, OLD_MANIFEST % PID, OLD_ENTRY % PID)
        pool = b.open_project(PNAME)
        line = h.run_config("调试运行", "plugin_project dev", 300)
        item("old_typed_reinstall",
             bool(line) and "ok=1" in line, f"probe={line}")
        menu_invoke("menu_invoke_old_typed")
        toasts = probe_lines("csc_bridge toast")
        item("old_typed_toast",
             any("旧 typed 形" in ln for ln in toasts),
             f"toasts={toasts[-3:]}")
    finally:
        b._feeder["stop"] = True
        sh(f"rm -rf /sdcard/AsterIDE/Projects/{PNAME} "
           f"/sdcard/AsterIDE/Projects/{ANAME} "
           f"/sdcard/AsterIDE/Programs/{PID} /sdcard/ui-vd.xml; true")
        sh(f"su -c 'rm -rf /data/data/com.inanib.aster/files/"
           f"native-plugins/{PID}' ; true")
        sh(f"pm uninstall {h.APKG}; true")
        print("projects_after", sh("ls /sdcard/AsterIDE/Projects"),
              flush=True)
        print("main_after", sh("dumpsys activity activities | "
                               "grep topResumedActivity"), flush=True)
    print("ITEMS_SUMMARY", h.ITEMS, flush=True)
    failed = [k for k, v in h.ITEMS.items() if not v]
    print("ORIGINALFORM1223_DONE failed=", failed, flush=True)


vd.SCENARIOS["originalform1223"] = scenario
vd.FRAME_MARKS["originalform1223"] = []
if __name__ == "__main__":
    import sys
    if len(sys.argv) < 2:
        sys.argv = [sys.argv[0], "originalform1223"]
    vd.sh("adb", "push", os.path.expanduser(
        "~/phone-verify-inbox/scrcpy-server.jar"),
        "/data/local/tmp/scrcpy-server.jar")
    vd.main()
