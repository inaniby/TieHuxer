#!/usr/bin/env python3
# Acceptance 2026-12-25: editor/highlight P2 (stage1 cancel-before-lock,
# whole-document bracket/fold on second analyzer off the stage1
# mutex, host theme/registry stabilization).
# Same script runs against old (P1fix debug-0c82ffa9) and new P2 packages;
# TAG env labels the run.  Scenarios: open big file (first frame
# colored), typing bursts, scroll flings, tab switches; frame
# stats via dumpsys gfxinfo reset/read per scenario, editor_perf
# probe lines from logcat.  Virtual display only; judge lock held
# by caller; self-created EdPerf1225 project removed at end.
import importlib.util
import os
import re
import subprocess
import time

HERE = os.path.dirname(os.path.abspath(__file__))


def load(name, fn):
    spec = importlib.util.spec_from_file_location(
        name, os.path.join(HERE, fn))
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


dual = load("vd_dualschema1224", "vd-dualschema1224.py")
d, h, b, vd = dual.d, dual.h, dual.b, dual.vd
item, texts, sh = d.item, d.texts, d.sh

TAG = os.environ.get("EDPERF_TAG", "new")
NAME = "EdPerf1225"
BASE = f"/sdcard/AsterIDE/Projects/{NAME}"
d.NAME, d.BASE = NAME, BASE
d.ENTRY = f"{BASE}/源代码/初始代码.t"
h.ANAME = NAME


def sample(marker, n_methods=110):
    lines = [f"// {marker} 编辑器性能样本",
             "类 启动窗口 : 窗口",
             "\t事件 启动窗口:创建完毕()",
             "\t\t变量 计数: 整数 = 0",
             "\t\t如果 计数 > 0 则",
             "\t\t\t弹出提示([[你好，结绳！]])",
             "\t\t结束 如果",
             "\t结束 事件"]
    for i in range(n_methods):
        lines += [
            f"\t方法 计算{i}(甲: 整数, 乙: 整数): 整数",
            f"\t\t变量 结果{i}: 整数 = 甲 * {i + 2} + 乙",
            f"\t\t变量 名称{i}: 文本 = [[样本字符串{i}]]",
            "\t\t循环 (变量 序: 整数 = 0; 序 < 10; 序++)",
            f"\t\t\t结果{i} = 结果{i} + 序 * (甲 + 乙)",
            "\t\t结束 循环",
            f"\t\t如果 结果{i} > 100 则",
            f"\t\t\t调试输出(名称{i} + [[完成]])",
            "\t\t否则",
            f"\t\t\t调试输出([[未完成]])",
            "\t\t结束 如果",
            f"\t\t返回 结果{i}",
            "\t结束 方法",
        ]
    lines.append("结束 类")
    return "\n".join(lines) + "\n"


def write_via_push(path, text):
    local = os.path.expanduser("~/edperf-tmp.t")
    with open(local, "w", encoding="utf-8") as f:
        f.write(text)
    sh(f"mkdir -p {os.path.dirname(path)}")
    vd.sh("adb", "push", local, path)


def gfx_reset():
    sh("dumpsys gfxinfo com.inanib.aster reset >/dev/null 2>&1; true")


def gfx_read(label):
    out = sh("dumpsys gfxinfo com.inanib.aster 2>/dev/null")
    def grab(pat):
        m = re.search(pat, out)
        return m.group(1) if m else "?"
    stats = {
        "frames": grab(r"Total frames rendered:\s*(\d+)"),
        "janky": grab(r"Janky frames:\s*(\d+)"),
        "p50": grab(r"50th percentile:\s*(\d+)ms"),
        "p90": grab(r"90th percentile:\s*(\d+)ms"),
        "p95": grab(r"95th percentile:\s*(\d+)ms"),
        "p99": grab(r"99th percentile:\s*(\d+)ms"),
    }
    print(f"GFX {TAG} {label} {stats}", flush=True)
    return stats


def colored_pixels(jpg):
    if not jpg or not os.path.exists(jpg):
        return -1
    raw = subprocess.run(
        ["ffmpeg", "-v", "error", "-i", jpg, "-vf",
         "crop=540:900:0:150,format=rgb24", "-f", "rawvideo", "-"],
        capture_output=True).stdout
    n = 0
    for i in range(0, len(raw) - 2, 3):
        r, g, bl = raw[i], raw[i + 1], raw[i + 2]
        if max(r, g, bl) - min(r, g, bl) > 60:
            n += 1
    return n


def scenario():
    orig_theme = None
    b.try_screencap()
    b.start_feeder()
    try:
        sh(f"rm -rf {BASE}; true")
        write_via_push(f"{BASE}/源代码/初始代码.t",
                       sample("EDPERF_MAIN"))
        write_via_push(f"{BASE}/源代码/第二文件.t",
                       sample("EDPERF_SECOND"))
        sh(f"printf '%s' '{{\"name\":\"{NAME}\","
           f"\"typeId\":\"cn.tiecode.android\","
           f"\"app_name\":\"{NAME}\","
           f"\"app_pkg\":\"com.inanib.edperf1225\"}}' "
           f"> {BASE}/project.json")
        lines = sh(f"wc -l < {BASE}/源代码/初始代码.t")
        print("sample lines", lines, flush=True)

        t0 = time.time()
        pool = b.open_project(NAME)
        open_wall = time.time() - t0
        item(f"{TAG}_editor_open", b.has("初始代码.t", pool),
             f"wall={open_wall:.1f}s texts={texts(pool)[:8]}")
        time.sleep(2.0)
        frame = b.snap(f"edperf_{TAG}_first")
        col = colored_pixels(frame)
        item(f"{TAG}_first_frame_colored", col > 800,
             f"colored={col} frame={frame}")

        # Typing: tap into code, burst input text.
        vd.tap(200, 320, 1.2)
        gfx_reset()
        t0 = time.time()
        for i in range(24):
            sh(f"input -d {vd.display_id} text abcdef{i%10}")
            time.sleep(0.12)
        time.sleep(1.5)
        typing = gfx_read("typing")
        item(f"{TAG}_typing_frames",
             typing["frames"] not in ("?", "0"),
             f"wall={time.time()-t0:.1f}s {typing}")
        b.snap(f"edperf_{TAG}_typing")

        # Scroll: repeated flings through the big file.
        gfx_reset()
        t0 = time.time()
        for i in range(14):
            vd.swipe(210, 760, 210, 240, 0.55)
        time.sleep(1.2)
        scroll = gfx_read("scroll")
        item(f"{TAG}_scroll_frames",
             scroll["frames"] not in ("?", "0"),
             f"wall={time.time()-t0:.1f}s {scroll}")
        frame = b.snap(f"edperf_{TAG}_scrolled")
        col = colored_pixels(frame)
        item(f"{TAG}_scrolled_colored", col > 800,
             f"colored={col}")

        # Open second file via drawer, then tab-switch x6.
        vd.tap(21, 25, 1.6)
        pool = d.raw_dump("drawer")
        p = b.pos("第二文件.t", pool, exact=True)
        print("second file pos", p, flush=True)
        if p:
            vd.tap(p[0], p[1], 2.2)
        pool = d.raw_dump("second_open")
        item(f"{TAG}_second_tab_open",
             b.has("第二文件.t", pool), texts(pool)[:10])
        gfx_reset()
        t0 = time.time()
        switches = 0
        for i in range(6):
            label = "初始代码.t" if i % 2 == 0 else "第二文件.t"
            pool = d.raw_dump(f"tab_{i}")
            cands = [(t, bb) for t, bb, _ in pool
                     if t == label and bb[1] < 140]
            print("tab cands", label, cands, flush=True)
            if cands:
                bb = cands[0][1]
                vd.tap((bb[0] + bb[2]) / 2, (bb[1] + bb[3]) / 2,
                       1.4)
                switches += 1
        time.sleep(1.2)
        tab = gfx_read("tabswitch")
        item(f"{TAG}_tabswitch_frames", switches >= 4,
             f"switches={switches} wall={time.time()-t0:.1f}s {tab}")
        frame = b.snap(f"edperf_{TAG}_tab")
        col = colored_pixels(frame)
        item(f"{TAG}_tab_colored_bracket_fold", col > 800,
             f"colored={col} frame={frame}")

        log = vd.sh("adb", "logcat", "-d").stdout
        perf = [ln for ln in log.splitlines()
                if "editor_perf" in ln]
        print(f"EDITOR_PERF {TAG} lines={len(perf)}", flush=True)
        for ln in perf[-5:]:
            print("EDITOR_PERF", ln.strip()[-200:], flush=True)
        if TAG == "new":
            item("new_editor_perf_probe", len(perf) > 0,
                 f"lines={len(perf)}")
    finally:
        try:
            sh(f"rm -rf {BASE}; true")
            print("projects_after",
                  sh("ls /sdcard/AsterIDE/Projects"), flush=True)
        except Exception as e:
            print("cleanup", e, flush=True)
    failed = [k for k, v in d.ITEMS.items() if not v]
    print(f"EDITORP1_{TAG}_DONE items={len(d.ITEMS)} "
          f"failed={failed}", flush=True)
    return 1 if failed else 0


if __name__ == "__main__":
    import sys
    vd.SCENARIOS["editorp1"] = scenario
    vd.FRAME_MARKS["editorp1"] = []
    sys.argv = [sys.argv[0], "editorp1"]
    vd.sh("adb", "push", os.path.expanduser(
        "~/phone-verify-inbox/scrcpy-server.jar"),
        "/data/local/tmp/scrcpy-server.jar")
    vd.main()
