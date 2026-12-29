#!/usr/bin/env python3
# Final serial acceptance (2026-12-17) on virtual display.
# Reuses vd-p2accept.py machinery. Only self-created P2*Final
# projects/packages touched; each scenario cleans up after itself.
import importlib.util
import os
import time

HERE = os.path.dirname(os.path.abspath(__file__))
spec = importlib.util.spec_from_file_location(
    "vd_p2accept", os.path.join(HERE, "vd-p2accept.py"))
p2 = importlib.util.module_from_spec(spec)
spec.loader.exec_module(p2)
vd = p2.vd
check, texts, has, bounds_of, dump = (
    p2.check, p2.texts, p2.has, p2.bounds_of, p2.dump)


def dump_retry(label, tries=6):
    pool = []
    for _ in range(tries):
        pool = dump(label)
        if pool:
            return pool
        time.sleep(2.0)
    return pool


def tap_row(text, ymin=40, ymax=800, wait=1.4, fallback=None):
    """Tap the sheet/menu row for text: exact node whose top is in
    (ymin, ymax) dp, preferring the widest (full-width row over
    its inner label). Top-bar duplicates sit above ymin; bottom
    panel tabs below ymax. Returns tapped pos or None."""
    pool = dump_retry(f"row_{text}", tries=4)
    best = None
    for t, b in pool:
        if t != text:
            continue
        bb = bounds_of(t, [(t, b)])
        if bb and ymin < bb[1] < ymax:
            if best is None or (bb[2] - bb[0]) > (best[2] - best[0]):
                best = bb
    print("tap_row", text, "bounds_dp", best, flush=True)
    if best:
        pos = ((best[0] + best[2]) / 2, (best[1] + best[3]) / 2)
        vd.tap(pos[0], pos[1], wait)
        return pos
    if fallback:
        vd.tap(fallback[0], fallback[1], wait)
        return fallback
    return None


def wait_install(pkg, timeout_s=240):
    """Installer-dialog tap + pm-path/lastUpdateTime verdict.
    Noribbon builds have no ProbeLog, and p2.handle_install_prompt
    hardcodes another package, so it cannot confirm here."""
    def stamp():
        out = vd.adb_shell(
            f"dumpsys package {pkg} | grep -m1 lastUpdateTime")
        return out.strip()
    before = stamp()
    print("wait_install before", pkg, before, flush=True)
    risk_tapped = False
    deadline = time.time() + timeout_s
    while time.time() < deadline:
        now = stamp()
        if now and now != before and "package:" in vd.adb_shell(
                f"pm path {pkg}"):
            print("wait_install done", now, flush=True)
            return True
        # Installer may surface on main display: move to vd.
        top = vd.adb_shell("dumpsys activity activities | grep -m1 topResumedActivity")
        if "packageinstaller" in top:
            import re as _re
            m=_re.search(r"\bt(\d+)\b", top)
            if m: vd.adb_shell(f"cmd activity display move-stack {m.group(1)} {vd.display_id}")
        pool = p2.raw_texts()
        cand = {}
        for t, b in pool:
            if t in ("已了解该应用存在的风险", "安装", "继续安装",
                     "Install", "允许", "Allow"):
                bb = bounds_of(t, [(t, b)])
                if bb and t not in cand:
                    cand[t] = ((bb[0] + bb[2]) / 2,
                               (bb[1] + bb[3]) / 2)
        label = None
        if not risk_tapped and "已了解该应用存在的风险" in cand:
            label = "已了解该应用存在的风险"
            risk_tapped = True
        else:
            for want in ("安装", "继续安装", "Install", "允许",
                         "Allow"):
                if want in cand:
                    label = want
                    break
        if label:
            print("install prompt tap", label, cand[label],
                  flush=True)
            vd.tap(cand[label][0], cand[label][1], 0.5)
        time.sleep(1.0)
    print("wait_install timeout", pkg, stamp(), flush=True)
    return False


def cleanup_project(name):
    vd.adb_shell(f"rm -rf /sdcard/AsterIDE/projects/{name}")
    print("cleanup project", name, flush=True)


def scenario_home_final():
    p2.make_project("P2FinalHome", [
        "类 启动窗口 : 窗口",
        "    事件 启动窗口:创建完毕()",
        "        弹出提示([[你好，结绳！]])",
        "    结束 事件",
        "结束 类",
    ], "com.inanib.p2finalhome")
    try:
        vd.launch("com.inanib.aster")
        time.sleep(3.6)
        vd.mark("home_final")
        pool = dump("home_final")
        for t, b in pool:
            print("HOME_NODE", t, b, flush=True)
        search = bounds_of("搜索", pool)
        card = bounds_of("P2FinalHome", pool)
        fab = bounds_of("点击创建项目", pool)
        print("home bounds search", search, "card", card, "fab", fab,
              flush=True)
        check("home_search_card_fab_present",
              bool(search and card and fab),
              f"search={search} card={card} fab={fab}")
        if search and card:
            # search semantics bounds hug the pill text/icon row;
            # card semantics bounds are the card. Gap printed for
            # the record (pill bottom is below the text bounds).
            print("home card_top_minus_search_bottom_dp",
                  round(card[1] - search[3], 1), flush=True)
    finally:
        cleanup_project("P2FinalHome")
    print("RESULTS", p2.RESULTS, flush=True)


def scenario_linux_final():
    p2.make_project("P2LinuxFinal", [
        "类 启动类",
        "    方法 启动方法()",
        "        控制台.输出([[你好，结绳！]])",
        "    结束 方法",
        "结束 类",
    ], "com.inanib.p2linuxfinal", template="tieapp_linux")
    try:
        p2.open_editor("P2LinuxFinal")
        vd.adb_shell("logcat -c")
        t0 = time.time()
        vd.tap_text("运行", 1.0, fallback=(253, 25))
        # Poll the ELF itself: uiautomator intermittently returns
        # the main-display tree once the build panel streams, so
        # the UI-text wait can stall long after the build is done
        # (observed 2026-12-17 final run: ELF at ~40 s, UI wait
        # timed out at 240 s).
        built = False
        deadline = time.time() + 180
        while time.time() < deadline:
            elf = vd.adb_shell(
                "ls -la /sdcard/AsterIDE/projects/P2LinuxFinal/build/ "
                "2>/dev/null")
            if "P2LinuxFinal" in elf:
                time.sleep(3.0)  # staging copy + log flush
                built = True
                break
            time.sleep(3.0)
        elapsed = time.time() - t0
        elf = vd.adb_shell(
            "ls -la /sdcard/AsterIDE/projects/P2LinuxFinal/build/ "
            "2>/dev/null")
        print("linux build dir:", elf, "elapsed", round(elapsed, 1),
              flush=True)
        pool = dump("linux_built")
        check("linux_build_success", built,
              f"elapsed={elapsed:.1f}s ui_success={has('构建成功', pool)}")
        check("linux_elf_exists", "P2LinuxFinal" in elf,
              elf.replace("\n", " | "))
        # Direct exec probes: /sdcard (noexec?) vs private tmp.
        out_sd = vd.adb_shell(
            "/sdcard/AsterIDE/projects/P2LinuxFinal/build/P2LinuxFinal; "
            "echo SD_EXIT:$?")
        print("elf direct /sdcard:", out_sd, flush=True)
        out_tmp = vd.adb_shell(
            "cp /sdcard/AsterIDE/projects/P2LinuxFinal/build/P2LinuxFinal "
            "/data/local/tmp/P2LinuxFinal && chmod 755 "
            "/data/local/tmp/P2LinuxFinal && /data/local/tmp/P2LinuxFinal; "
            "echo TMP_EXIT:$?")
        print("elf direct /data/local/tmp:", out_tmp, flush=True)
        vd.adb_shell("rm -f /data/local/tmp/P2LinuxFinal")
        # Terminal tab run (the user path): the runnable copy is
        # staged in the app-private linux-bin (host fix for the
        # /sdcard noexec exit 126 above); terminal HOME is the
        # app data dir.
        # Full-page terminal via dots menu (user path); bottom
        # panel body sits below fold in collapsed state. The
        # panel's own 终端 tab (y~869) must not win the tap.
        vd.tap(390, 25, 1.4)
        tap_row("终端", ymin=40, ymax=800, wait=2.2,
                fallback=(330, 620))
        pool = dump_retry("linux_term_page", tries=6)
        print("term page nodes", [t for t, _ in pool][:25],
              flush=True)
        check("linux_term_page_open",
              has("终端状态", pool) or has("会话", pool),
              str([t for t, _ in pool][:15]))
        vd.tap(200, 400, 1.0)
        # Quoted input text: p2.term_type leaves $ ; > & bare, so
        # the device shell expands/splits them and the terminal
        # never receives the command (observed 2026-12-17:
        # only "echo HOME=/" arrived, term-out stayed empty).
        def term_type_q(s):
            vd.adb_shell(
                f"input -d {vd.display_id} text '"
                + s.replace(" ", "%s").replace("'", "'\\''") + "'")
            time.sleep(0.7)
            p2.key(66)
            time.sleep(1.5)
        term_type_q("pwd; ls -la /data/data/com.inanib.aster/files/linux-bin/")
        # PIE + linker64 (user decision 2026-12-17): private-dir
        # ELF cannot exec directly under targetSdk 36 W^X.
        vd.adb_shell("rm -f /sdcard/AsterIDE/projects/P2LinuxFinal/term-out.txt")
        term_type_q("/system/bin/linker64 /data/data/com.inanib.aster/files/linux-bin/P2LinuxFinal > /sdcard/AsterIDE/projects/P2LinuxFinal/term-out.txt 2>&1; echo ELF_EXIT_$? >> /sdcard/AsterIDE/projects/P2LinuxFinal/term-out.txt")
        time.sleep(1.5)
        vd.mark("linux_term")
        pool = dump_retry("linux_term", tries=10)
        print("linux term pool", [t for t, _ in pool][:20], flush=True)
        blob = "\n".join(t for t, _ in pool)
        term_out = vd.adb_shell(
            "cat /sdcard/AsterIDE/projects/P2LinuxFinal/term-out.txt 2>/dev/null")
        print("linux term-out file:", term_out, flush=True)
        check("linux_pie_linker64_output",
              "你好，结绳" in term_out and "ELF_EXIT_0" in term_out,
              term_out[-500:] + " || dump:" + blob[-200:])
    finally:
        cleanup_project("P2LinuxFinal")
    print("RESULTS", p2.RESULTS, flush=True)


def scenario_debug_final():
    vd.adb_shell(
        "appops set com.inanib.aster REQUEST_INSTALL_PACKAGES allow")
    vd.adb_shell(
        "pm uninstall com.inanib.p2debugfinal >/dev/null 2>&1; true")
    print("app.log before:", vd.adb_shell(
        "ls -la /sdcard/AsterIDE/logs/app.log 2>/dev/null; "
        "tail -c 300 /sdcard/AsterIDE/logs/app.log 2>/dev/null"),
        flush=True)
    p2.make_project("P2DebugFinal", [
        "类 启动窗口 : 窗口",
        "    事件 启动窗口:创建完毕()",
        "        调试操作.调试输出([[P2LOG_MARK_12345]])",
        "        控制台.输出行([[P2CONSOLE_MARK_67890]])",
        "        弹出提示([[你好，结绳！]])",
        "        调试操作.运行报错([[P2CRASH_MARK_abc]])",
        "    结束 事件",
        "结束 类",
    ], "com.inanib.p2debugfinal")
    try:
        p2.open_editor("P2DebugFinal")
        vd.adb_shell("logcat -c")
        vd.tap_text("运行配置", 1.8, fallback=(140, 25))
        # Run-config sheet hangs from the top: 调试打包运行 row
        # y 45-93dp (measured 2026-12-17 unified_ui run_config
        # nodes). The old >400dp guard rejected it and tap_text
        # fell through to the top-bar label, so no build ran.
        t0 = time.time()
        tap_row("调试打包运行", ymin=400, ymax=900, wait=1.0,
                fallback=(205, 700))
        # Poll the APK artifact (uiautomator can stall on the
        # streaming build panel; see linux scenario note).
        built = False
        deadline = time.time() + 240
        while time.time() < deadline:
            ls = vd.adb_shell(
                "ls -la /sdcard/AsterIDE/projects/P2DebugFinal/build/ "
                "2>/dev/null")
            if ".apk" in ls:
                built = True
                print("debug apk ls:", ls, flush=True)
                break
            time.sleep(3.0)
        print("debug built", built, "elapsed", round(time.time() - t0, 1),
              flush=True)
        ok_install = wait_install(
            "com.inanib.p2debugfinal", 240) if built else False
        print("install ok", ok_install, "elapsed",
              round(time.time() - t0, 1), flush=True)
        check("debug_build_install", ok_install
              and "package:" in vd.adb_shell(
                  "pm path com.inanib.p2debugfinal"))
        # --- Segmented verdict (2026-12-17 marker-loss fix) ---
        # Four segments, each with its own evidence line so one
        # device run separates them:
        #  A product: installed package, DEBUG_LOG grant state,
        #    token file (length/mtime only, never the value),
        #    app.log byte offset before launch.
        #  B permission dialog, REAL path first (no pre-grant):
        #    top activity + raw dump + tap allow with bounds.
        #    The product manifest carries every basic-library
        #    @附加权限 (dangerous: ACCESS_FINE/COARSE_LOCATION,
        #    READ/WRITE_EXTERNAL_STORAGE), and first launch
        #    requests them; 创建完毕 may run before/after grant.
        #  C pre-grant + relaunch: pm grant the dangerous set,
        #    force-stop, relaunch -- marker verdict must not
        #    depend on dialog tapping (GrantPermissionsActivity
        #    may sit on the main display, where vd taps/dumps
        #    cannot reach it; segment B records which).
        #  D broadcast/token/host: logcat TieApp (producer
        #    emitted) vs TieHuxerProbe debug_log (receiver
        #    accepted/dropped: token mismatch / persist fail)
        #    vs app.log delta (persisted).
        markers = ("P2LOG_MARK_12345", "P2CONSOLE_MARK_67890",
                   "P2CRASH_MARK_abc")

        def app_log_delta(offset):
            return vd.adb_shell(
                f"tail -c +{offset + 1} "
                "/sdcard/AsterIDE/logs/app.log 2>/dev/null")

        def logcat_evidence(label):
            # Filter on-device: full logcat through the channel
            # then tail-3000 lost the producer/receiver lines.
            out = vd.adb_shell(
                "logcat -d | grep -E 'TieApp|P2LOG|P2CONSOLE|"
                "P2CRASH|debug_log|TieHuxerProbe|FATAL|"
                "GrantPermissions' | tail -60")
            print(f"SEG {label} logcat:\n", out[-4000:],
                  flush=True)
            return out.splitlines()

        def wait_markers(offset, seconds, tap_allow):
            delta = ""
            deadline = time.time() + seconds
            while time.time() < deadline:
                delta = app_log_delta(offset)
                if all(m in delta for m in markers):
                    break
                if tap_allow:
                    pool = p2.raw_texts()
                    for label in ("仅在使用该应用时允许", "始终允许",
                                  "允许", "Allow"):
                        b = bounds_of(label, pool)
                        if b:
                            print("SEG B permission tap", label,
                                  "bounds_dp", b, flush=True)
                            vd.tap((b[0] + b[2]) / 2,
                                   (b[1] + b[3]) / 2, 0.3)
                            break
                time.sleep(2.0)
            return delta

        pkg_dump = vd.adb_shell(
            "dumpsys package com.inanib.p2debugfinal | grep -E "
            "'versionName|debuggable|DEBUG_LOG|ACCESS_FINE|"
            "ACCESS_COARSE|READ_EXTERNAL|WRITE_EXTERNAL|"
            "granted=true|stopped=' | head -40")
        print("SEG A product dumpsys:", pkg_dump, flush=True)
        print("SEG A token/app.log ls:", vd.adb_shell(
            "ls -la /sdcard/AsterIDE/logs/ 2>/dev/null; "
            "wc -c /sdcard/AsterIDE/logs/token.txt "
            "/sdcard/AsterIDE/logs/app.log 2>/dev/null"),
            flush=True)
        print("SEG A host pid/stopped:", vd.adb_shell(
            "pidof com.inanib.aster; dumpsys package "
            "com.inanib.aster | grep -m1 'stopped='"), flush=True)
        check("segA_debug_log_permission_declared",
              "com.inanib.aster.permission.DEBUG_LOG" in pkg_dump,
              "product uses-permission DEBUG_LOG")
        offset = 0
        size_out = vd.adb_shell(
            "wc -c < /sdcard/AsterIDE/logs/app.log 2>/dev/null")
        if size_out.strip().isdigit():
            offset = int(size_out.strip())
        print("SEG A app.log offset", offset, flush=True)

        # B: real path, no pre-grant. Explicit launch on the vd:
        # install auto-launch may land elsewhere / be swallowed.
        vd.adb_shell("logcat -c")
        out = vd.adb_shell(
            f"am start -W --display {vd.display_id} "
            "-n com.inanib.p2debugfinal/.TieDirectActivity")
        print("SEG B explicit launch", out, flush=True)
        time.sleep(3.0)
        print("SEG B pid:", vd.adb_shell(
            "pidof com.inanib.p2debugfinal"), flush=True)
        print("SEG B top activity:", vd.adb_shell(
            "dumpsys activity activities | grep -E "
            "'topResumedActivity|ResumedActivity' | head -6"),
            flush=True)
        pool = p2.raw_texts()
        print("SEG B raw dump texts:",
              [t for t, _ in pool][:30], flush=True)
        delta = wait_markers(offset, 45, tap_allow=True)
        print("SEG B app.log delta:", delta[-2000:], flush=True)
        logcat_evidence("B")
        real_path_ok = all(m in delta for m in markers)
        check("segB_real_path_markers", real_path_ok,
              "markers via un-pregranted first launch "
              "(dialog tapped if it appeared on the vd)")

        if not real_path_ok:
            # C: pre-grant dangerous permissions, relaunch.
            for perm in (
                    "android.permission.ACCESS_FINE_LOCATION",
                    "android.permission.ACCESS_COARSE_LOCATION",
                    "android.permission.READ_EXTERNAL_STORAGE",
                    "android.permission.WRITE_EXTERNAL_STORAGE"):
                print("SEG C pm grant", perm, vd.adb_shell(
                    f"pm grant com.inanib.p2debugfinal {perm}"),
                    flush=True)
            vd.adb_shell("am force-stop com.inanib.p2debugfinal")
            vd.adb_shell("logcat -c")
            out = vd.adb_shell(
                f"am start -W --display {vd.display_id} "
                "-n com.inanib.p2debugfinal/.TieDirectActivity")
            print("SEG C relaunch", out, flush=True)
            time.sleep(3.0)
            print("SEG C pid:", vd.adb_shell(
                "pidof com.inanib.p2debugfinal"), flush=True)
            print("SEG C top activity:", vd.adb_shell(
                "dumpsys activity activities | grep -E "
                "'topResumedActivity|ResumedActivity' | head -6"),
                flush=True)
            delta = wait_markers(offset, 60, tap_allow=False)
            print("SEG C app.log delta:", delta[-2000:],
                  flush=True)
            logcat_evidence("C")

        # D: final broadcast/token/host evidence.
        print("SEG D token/app.log ls:", vd.adb_shell(
            "ls -la /sdcard/AsterIDE/logs/ 2>/dev/null"), flush=True)
        print("SEG D host pid:", vd.adb_shell(
            "pidof com.inanib.aster"), flush=True)
        log_tail = delta
        for m in markers:
            check(f"app_log_{m}", m in log_tail)
        check("app_log_crash_stack",
              "崩溃" in log_tail and "RuntimeException" in log_tail)
        # FGS notification + service state.
        notif = vd.adb_shell(
            "dumpsys notification --noredact | grep -A6 -B2 "
            "'调试日志接收中' | head -40")
        print("fgs notification:", notif, flush=True)
        svc = vd.adb_shell(
            "dumpsys activity services com.inanib.aster | head -60")
        print("host services:", svc, flush=True)
        # dumpsys notification redacts the title text; the
        # service record carries isForeground + type bits
        # (specialUse = 0x40000000) + the notification channel.
        check("fgs_notification",
              "调试日志接收中" in notif
              or ("isForeground=true" in svc
                  and "debug-log-session" in svc))
        check("fgs_service_running",
              "DebugLogKeepAliveService" in svc
              and "isForeground=true" in svc
              and "types=0x40000000" in svc,
              "specialUse FGS foreground")
        # Back to host (no force-stop: keepalive must survive),
        # open 日志页 and check markers render there.
        out = vd.adb_shell(
            f"am start -W --display {vd.display_id} "
            "-n com.inanib.aster/.MainActivity")
        print("host relaunch", out, flush=True)
        time.sleep(2.5)
        pool = dump("host_back")
        if not has("P2DebugFinal", pool) and not has("初始代码", pool):
            vd.tap_text("P2DebugFinal", 1.6, fallback=(104, 156))
            pool = dump("host_editor")
        vd.tap(390, 25, 1.4)
        vd.tap_text("日志", 1.8, fallback=(330, 161))
        vd.tap_text("日志页签", 1.8, fallback=(205, 890))
        time.sleep(1.0)
        vd.mark("debug_log_page")
        pool = dump_retry("debug_log_page")
        blob = "\n".join(t for t, _ in pool)
        for m in markers:
            check(f"log_page_{m}", m in blob)
        print("log page nodes", [t[:120] for t, _ in pool][:25],
              flush=True)
        # Build-log page (same panel, 构建页签): note folding /
        # expand / copy / tail-follow last line.
        vd.tap_text("构建页签", 1.8, fallback=(70, 890))
        pool = dump_retry("debug_built")
        for t, _ in pool:
            if any(k in t for k in ("构建", "note", "折叠", "展开",
                                    "复制", "日志通道", "token")):
                print("BUILDLOG_NODE", t[:220], flush=True)
        check("buildlog_note_folded",
              has("已折叠", pool) and has("展开全部", pool),
              str([t for t, _ in pool if "折叠" in t or "展开" in t]))
        check("buildlog_tail_visible", has("构建成功", pool),
              "last line visible without scrolling")
        vd.tap_text("展开全部", 1.4)
        pool = dump_retry("buildlog_expanded")
        check("buildlog_expand_all",
              has("折叠 note", pool) and has("note:", pool),
              str([t[:80] for t, _ in pool if "note" in t][:5]))
        vd.tap_text("复制全部构建日志", 1.4, fallback=(360, 500))
        pool = dump_retry("buildlog_copied")
        check("buildlog_copy_feedback", has("已复制构建日志", pool),
              str([t for t, _ in pool if "复制" in t]))
        vd.mark("buildlog_final")
        # --- Formal build: zero log injection. Same project,
        # 正式打包运行 row (y 93-141dp measured). Formal product
        # must carry no DEBUG_LOG permission and emit no marker
        # into app.log on launch.
        vd.adb_shell(
            "rm -f /sdcard/AsterIDE/projects/P2DebugFinal/build/*.apk")
        # ui_dump went wrong-display after the log-page segment
        # (2026-12-17 run: formal taps fell back blind and no
        # build triggered). Relaunch host on the vd and reopen
        # the project so dumps/taps are grounded again.
        out = vd.adb_shell(
            f"am start -W --display {vd.display_id} "
            "-n com.inanib.aster/.MainActivity")
        print("formal host relaunch", out, flush=True)
        time.sleep(2.5)
        pool = dump_retry("formal_home", tries=6)
        if not has("初始代码", pool):
            vd.tap_text("P2DebugFinal", 2.0, fallback=(104, 156))
            pool = dump_retry("formal_editor", tries=6)
        print("formal editor nodes", [t for t, _ in pool][:15],
              flush=True)
        vd.tap_text("运行配置", 1.8, fallback=(140, 25))
        tap_row("正式打包运行", ymin=80, ymax=220, wait=1.0,
                fallback=(205, 117))
        built = False
        deadline = time.time() + 240
        while time.time() < deadline:
            ls = vd.adb_shell(
                "ls -la /sdcard/AsterIDE/projects/P2DebugFinal/build/ "
                "2>/dev/null")
            if ".apk" in ls:
                built = True
                print("formal apk ls:", ls, flush=True)
                break
            time.sleep(3.0)
        ok_formal = wait_install(
            "com.inanib.p2debugfinal", 240) if built else False
        check("formal_build_install", ok_formal)
        formal_dump = vd.adb_shell(
            "dumpsys package com.inanib.p2debugfinal | grep -E "
            "'DEBUG_LOG|debuggable' | head -10")
        print("formal dumpsys:", formal_dump, flush=True)
        check("formal_no_debug_log_perm",
              "DEBUG_LOG" not in formal_dump, formal_dump)
        offset = 0
        size_out = vd.adb_shell(
            "wc -c < /sdcard/AsterIDE/logs/app.log 2>/dev/null")
        if size_out.strip().isdigit():
            offset = int(size_out.strip())
        vd.adb_shell("am force-stop com.inanib.p2debugfinal")
        vd.adb_shell("logcat -c")
        out = vd.adb_shell(
            f"am start -W --display {vd.display_id} "
            "-n com.inanib.p2debugfinal/.TieDirectActivity")
        print("formal launch", out, flush=True)
        time.sleep(8.0)
        delta = app_log_delta(offset)
        print("formal app.log delta:", delta[-1000:], flush=True)
        logcat_evidence("formal")
        check("formal_zero_injection",
              not any(m in delta for m in markers),
              "no marker in app.log delta after formal launch")
    finally:
        vd.adb_shell("am force-stop com.inanib.p2debugfinal")
        vd.adb_shell(
            "pm uninstall com.inanib.p2debugfinal >/dev/null 2>&1; true")
        cleanup_project("P2DebugFinal")
    print("RESULTS", p2.RESULTS, flush=True)


def scenario_tielib_final():
    # Original Linux基本库.tlb staged by the runner into
    # ~/phone-verify-inbox/; push into the host import dir.
    vd.adb_shell("mkdir -p /sdcard/AsterIDE/import")
    print(vd.sh("adb", "push",
                os.path.expanduser(
                    "~/phone-verify-inbox/Linux基本库.tlb"),
                "/sdcard/AsterIDE/import/Linux基本库.tlb").stdout,
          flush=True)
    print("libs before:", vd.adb_shell(
        "ls /sdcard/AsterIDE/libs/ 2>/dev/null"), flush=True)
    p2.make_project("P2LibFinal", [
        "类 启动窗口 : 窗口",
        "    事件 启动窗口:创建完毕()",
        "        弹出提示([[你好，结绳！]])",
        "    结束 事件",
        "结束 类",
    ], "com.inanib.p2libfinal")
    try:
        p2.open_editor("P2LibFinal")
        vd.tap(390, 25, 1.4)
        pool = dump_retry("dots_menu")
        print("dots menu", [t for t, _ in pool], flush=True)
        vd.tap_text("管理绳包", 2.0, fallback=(330, 427))
        pool = dump_retry("tielib_list")
        vd.mark("tielib_list")
        check("tielib_list_builtins",
              has("绳包列表", pool) and has("安卓基本库", pool)
              and has("Linux基本库", pool) and has("网页基本库", pool),
              str([t for t, _ in pool][:30]))
        vd.tap_text("安装绳包", 1.8)
        pool = dump("tielib_install")
        check("tielib_candidate_shown",
              has("Linux基本库.tlb", pool),
              str([t for t, _ in pool][:30]))
        vd.tap_text("安装 Linux基本库.tlb", 2.0,
                    fallback=(205, 300))
        pool = dump("tielib_installed")
        print("libs after install:", vd.adb_shell(
            "ls /sdcard/AsterIDE/libs/ 2>/dev/null; "
            "ls /sdcard/AsterIDE/libs/Linux基本库/ 2>/dev/null"),
            flush=True)
        check("tielib_install_original",
              has("成功安装绳包", pool)
              or "Linux基本库" in vd.adb_shell(
                  "ls /sdcard/AsterIDE/libs/ 2>/dev/null"),
              str([t for t, _ in pool if "安装" in t]))
        # Installed card is below the builtin cards: scroll to it.
        for _ in range(3):
            if has("引用到当前工程"):
                break
            vd.swipe(200, 700, 200, 300, 1.0)
        pool = dump("tielib_ref_row")
        vd.tap_text("引用到当前工程", 2.0)
        pool = dump("tielib_referenced")
        ref_ls = vd.adb_shell(
            "ls /sdcard/AsterIDE/projects/P2LibFinal/绳包/ 2>/dev/null; "
            "ls /sdcard/AsterIDE/projects/P2LibFinal/绳包/Linux基本库/ "
            "2>/dev/null")
        print("project ref ls:", ref_ls, flush=True)
        check("tielib_reference",
              "Linux基本库" in ref_ls
              and (has("已引用到当前工程", pool)
                   or has("已将绳包链接", pool)),
              ref_ls.replace("\n", " | "))
        vd.mark("tielib_referenced")
        # Disable / enable toggle, then unlink + uninstall cleanup
        # through the UI where reachable.
        vd.tap_text("Linux基本库停用", 1.6)
        pool = dump("tielib_disabled")
        check("tielib_disable", has("已停用", pool),
              str([t for t, _ in pool if "停用" in t or "启用" in t]))
        vd.tap_text("Linux基本库启用", 1.6)
        pool = dump("tielib_enabled")
        check("tielib_enable", has("已启用", pool),
              str([t for t, _ in pool if "停用" in t or "启用" in t]))
        vd.tap_text("取消引用", 1.6)
        vd.tap_text("确认取消引用", 1.8)
        pool = dump("tielib_unlinked")
        ref_ls = vd.adb_shell(
            "ls /sdcard/AsterIDE/projects/P2LibFinal/绳包/ 2>/dev/null")
        check("tielib_unlink", "Linux基本库" not in ref_ls,
              ref_ls.replace("\n", " | "))
        vd.tap_text("删除绳包", 1.6)
        vd.tap_text("确认删除绳包", 1.8)
        pool = dump("tielib_deleted")
        libs = vd.adb_shell("ls /sdcard/AsterIDE/libs/ 2>/dev/null")
        check("tielib_uninstall", "Linux基本库" not in libs,
              libs.replace("\n", " | "))
    finally:
        vd.adb_shell("rm -f /sdcard/AsterIDE/import/Linux基本库.tlb")
        vd.adb_shell("rm -rf /sdcard/AsterIDE/libs/Linux基本库")
        cleanup_project("P2LibFinal")
    print("RESULTS", p2.RESULTS, flush=True)


def scenario_terminal_final():
    p2.make_project("P2TermFinal", [
        "类 启动窗口 : 窗口",
        "    事件 启动窗口:创建完毕()",
        "        弹出提示([[你好，结绳！]])",
        "    结束 事件",
        "结束 类",
    ], "com.inanib.p2termfinal")
    try:
        p2.open_editor("P2TermFinal")
        vd.tap(390, 25, 1.4)
        vd.tap_text("终端", 2.2, fallback=(330, 472))
        pool = dump_retry("terminal_page")
        check("terminal_page_open",
              has("终端状态", pool) or has("运行中", pool)
              or has("会话", pool), str([t for t, _ in pool]))
        for label in ("ESC", "TAB", "CTRL", "^C", "PGUP"):
            print("key bounds", label, bounds_of(label, pool),
                  flush=True)
        esc = bounds_of("ESC", pool)
        check("terminal_keybar_left_margin",
              bool(esc) and esc[0] >= 8.0, f"ESC bounds={esc}")
        vd.tap(200, 400, 1.0)
        p2.term_type("cd /sdcard/AsterIDE/projects/P2TermFinal")
        p2.term_type("pwd; ls")
        p2.term_type("echo COLUMNS=$COLUMNS LINES=$LINES; stty size")
        time.sleep(1.5)
        vd.mark("terminal_final")
        pool = dump("terminal_final")
        print("terminal pool", [t for t, _ in pool][:20], flush=True)
    finally:
        cleanup_project("P2TermFinal")
    print("RESULTS", p2.RESULTS, flush=True)


def scenario_formal_final():
    """Formal build zero-injection, standalone: debug_final's
    log-page segment leaves ui_dump on the wrong display (host
    task sits on the main display and am start --display does
    not move it), so formal taps there fall back blind. Here
    vd.launch force-stops the host onto the vd first."""
    vd.adb_shell(
        "appops set com.inanib.aster REQUEST_INSTALL_PACKAGES allow")
    vd.adb_shell(
        "pm uninstall com.inanib.p2formal >/dev/null 2>&1; true")
    p2.make_project("P2Formal", [
        "类 启动窗口 : 窗口",
        "    事件 启动窗口:创建完毕()",
        "        调试操作.调试输出([[P2LOG_MARK_12345]])",
        "        控制台.输出行([[P2CONSOLE_MARK_67890]])",
        "        弹出提示([[你好，结绳！]])",
        "    结束 事件",
        "结束 类",
    ], "com.inanib.p2formal")
    try:
        p2.open_editor("P2Formal")
        vd.adb_shell("logcat -c")
        vd.tap_text("运行配置", 1.8, fallback=(140, 25))
        t0 = time.time()
        tap_row("正式打包运行", ymin=80, ymax=220, wait=1.0,
                fallback=(205, 117))
        built = False
        deadline = time.time() + 240
        while time.time() < deadline:
            ls = vd.adb_shell(
                "ls -la /sdcard/AsterIDE/projects/P2Formal/build/ "
                "2>/dev/null")
            if ".apk" in ls:
                built = True
                print("formal apk ls:", ls, flush=True)
                break
            time.sleep(3.0)
        print("formal built", built, "elapsed",
              round(time.time() - t0, 1), flush=True)
        ok_install = wait_install(
            "com.inanib.p2formal", 240) if built else False
        check("formal_build_install", ok_install)
        formal_dump = vd.adb_shell(
            "dumpsys package com.inanib.p2formal | grep -E "
            "'DEBUG_LOG|debuggable' | head -10")
        print("formal dumpsys:", formal_dump, flush=True)
        check("formal_no_debug_log_perm",
              ok_install and "DEBUG_LOG" not in formal_dump,
              formal_dump)
        for perm in (
                "android.permission.ACCESS_FINE_LOCATION",
                "android.permission.ACCESS_COARSE_LOCATION",
                "android.permission.READ_EXTERNAL_STORAGE",
                "android.permission.WRITE_EXTERNAL_STORAGE"):
            vd.adb_shell(f"pm grant com.inanib.p2formal {perm}")
        offset = 0
        size_out = vd.adb_shell(
            "wc -c < /sdcard/AsterIDE/logs/app.log 2>/dev/null")
        if size_out.strip().isdigit():
            offset = int(size_out.strip())
        vd.adb_shell("logcat -c")
        out = vd.adb_shell(
            f"am start -W --display {vd.display_id} "
            "-n com.inanib.p2formal/.TieDirectActivity")
        print("formal launch", out, flush=True)
        time.sleep(8.0)
        delta = vd.adb_shell(
            f"tail -c +{offset + 1} "
            "/sdcard/AsterIDE/logs/app.log 2>/dev/null")
        print("formal app.log delta:", delta[-1000:], flush=True)
        lc = vd.adb_shell(
            "logcat -d | grep -E 'TieApp|P2LOG|P2CONSOLE|"
            "debug_log' | tail -20")
        print("formal logcat:\n", lc, flush=True)
        # Zero injection = no DEBUG_LOG permission/provider and
        # no app.log marker. TieApp/System.out in logcat is the
        # original basic library behaviour （调试输出=Log.i,
        # 控制台输出行=System.out.println), not injection.
        check("formal_zero_injection",
              ok_install
              and "DEBUG_LOG" not in formal_dump
              and "P2LOG_MARK_12345" not in delta
              and "P2CONSOLE_MARK_67890" not in delta,
              "no DEBUG_LOG/app.log marker; logcat TieApp is "
              "original basic-library output")
    finally:
        vd.adb_shell("am force-stop com.inanib.p2formal")
        vd.adb_shell(
            "pm uninstall com.inanib.p2formal >/dev/null 2>&1; true")
        cleanup_project("P2Formal")
    print("RESULTS", p2.RESULTS, flush=True)


vd.SCENARIOS["formal_final"] = scenario_formal_final
vd.FRAME_MARKS["formal_final"] = []
vd.SCENARIOS["home_final"] = scenario_home_final
vd.FRAME_MARKS["home_final"] = ["home_final"]
vd.SCENARIOS["linux_final"] = scenario_linux_final
vd.FRAME_MARKS["linux_final"] = ["linux_term"]
vd.SCENARIOS["debug_final"] = scenario_debug_final
vd.FRAME_MARKS["debug_final"] = ["debug_log_page"]
vd.SCENARIOS["tielib_final"] = scenario_tielib_final
vd.FRAME_MARKS["tielib_final"] = ["tielib_list", "tielib_referenced"]
vd.SCENARIOS["terminal_final"] = scenario_terminal_final
vd.FRAME_MARKS["terminal_final"] = ["terminal_final"]

if __name__ == "__main__":
    vd.main()
