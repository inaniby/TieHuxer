#!/usr/bin/env python3
# Acceptance 2026-12-24: dual-registry designer, generic
# metadata discovery.  Virtual display only; judge lock held by
# caller.  Flow: UI-create project -> reference HuxerUI基本库
# (materialize) -> write HUI marked entry -> designer palette
# shows HUI components (48, no basic kinds) -> add 按钮组件 ->
# edit 文本/标识 props -> save table-first form -> build
# 调试打包运行 --hui ok -> dark frame -> fake new library
# (绳包/假新库/组件元数据.json only) auto-appears in palette ->
# basic project designer still shows basic palette.
# Self-created projects removed; theme restored.
import base64
import importlib.util
import json
import os
import re
import time

HERE = os.path.dirname(os.path.abspath(__file__))


def load(name, fn):
    spec = importlib.util.spec_from_file_location(
        name, os.path.join(HERE, fn))
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


drag = load("vd_drag1223", "vd-designer-drag1223.py")
d, h, b, vd = drag.d, drag.h, drag.b, drag.vd
item, texts, sh = d.item, d.texts, d.sh
tap_exact = drag.tap_exact

NAME = "DualJudge1224"
BASE = f"/sdcard/AsterIDE/Projects/{NAME}"
ENTRY = f"{BASE}/源代码/初始代码.t"
d.NAME, d.BASE, d.ENTRY = NAME, BASE, ENTRY
h.ANAME = NAME

HUI_ENTRY = (
    "类 启动窗口 : HUI窗口\n"
    "\t@组件配置({间距 = 16, 内边距 = 24, 主轴对齐 = 1, "
    "交叉轴对齐 = 1}, 根布局 = 真)\n"
    "\t变量 主布局: 纵向布局\n"
    "\t@组件配置({文本 = [[双注册表]], 字号 = 28, "
    "标识 = [[dual.title]]}, 父布局 = 主布局)\n"
    "\t变量 标题文本: 文本组件\n"
    "结束 类\n"
)

FAKE_META = {
    "schema版本": 1,
    "配置表特殊键": ["父布局", "根布局", "标识", "语义标识"],
    "组件注册表": [
        {"种": "假纵向布局", "名": "假纵向布局", "分组": "布局",
         "父类": "假布局基类", "容器": True, "可拖放": True,
         "布局": "纵向",
         "属性schema": [
             {"名": n, "类型": "小数", "通道": "自身", "默认值": v,
              "分组": "布局", "可设计": True, "可写": True}
             for n, v in (("宽度", -2), ("高度", -2),
                          ("内边距", 0), ("间距", 0))],
         "事件集": []},
        {"种": "假按钮", "名": "假按钮", "分组": "按钮",
         "父类": "假组件基类", "容器": False, "可拖放": True,
         "属性schema": [
             {"名": "宽度", "类型": "小数", "通道": "自身",
              "默认值": -2, "分组": "布局", "可设计": True,
              "可写": True},
             {"名": "文本", "类型": "文本", "通道": "自身",
              "默认值": "", "分组": "内容", "可设计": True,
              "可写": True}],
         "事件集": [{"名": "被假单击", "签名": "被假单击()"}]},
    ],
}
FAKE_ENTRY = (
    "类 启动窗口 : 假窗口\n"
    "\t@组件配置({间距 = 10, 内边距 = 20}, 根布局 = 真)\n"
    "\t变量 主布局: 假纵向布局\n"
    "结束 类\n"
)


def write_phone(path, text):
    b64 = base64.b64encode(text.encode()).decode()
    sh(f"mkdir -p $(dirname {path}); echo {b64} | base64 -d > {path}")


def read_phone(path):
    out = sh(f"base64 {path} 2>/dev/null")
    try:
        return base64.b64decode(out).decode("utf-8", "replace")
    except Exception:
        return ""


def scroll_drawer_top(x=170):
    """Drawer scroll position survives close/re-open (run1: the
    palette stayed at the bottom, 添加按钮组件 above the fold was
    never reached).  Fling back to the top first."""
    pool = d.raw_dump("drawer_top")
    for _ in range(10):
        vd.swipe(x, 300, x, 680, 0.8)
        nxt = d.raw_dump("drawer_top")
        if texts(nxt) == texts(pool):
            return nxt
        pool = nxt
    return pool


def collect_palette(max_swipes=40):
    """Scroll the left drawer, collect every 添加<kind> label.
    Small steps: the 440dp fling jumped one 48dp row
    (添加标签片, run1 count=47/48)."""
    seen = []
    pool = scroll_drawer_top()
    stale = 0
    for _ in range(max_swipes):
        before = len(seen)
        for t in texts(pool):
            if t.startswith("添加") and len(t) > 2 and t not in seen:
                seen.append(t)
        stale = stale + 1 if len(seen) == before else 0
        if stale >= 4:
            break
        vd.swipe(170, 640, 170, 400, 0.9)
        pool = d.raw_dump("palette_scroll")
    for t in texts(pool):
        if t.startswith("添加") and len(t) > 2 and t not in seen:
            seen.append(t)
    return seen, pool


def find_drawer_label(label, x=170, top=True):
    """Find a drawer row from the top with small steps, returning
    a pool where the row is fully tappable (not edge-clipped).
    top=False for the right props drawer: it opens at the top,
    and the scroll-to-top fling over value cells opened a text
    editor and typed 【】 into the search filter (run b)."""
    pool = scroll_drawer_top(x) if top else d.raw_dump("find_" + label)
    for _ in range(30):
        p = b.pos(label, pool, exact=True, ymin=70, ymax=780)
        if p:
            return pool
        vd.swipe(x, 640, x, 400, 0.9)
        pool = d.raw_dump("find_" + label)
    return pool


def open_designer():
    menu = d.editor_long_menu()
    tap_exact("设计布局", menu, 2.2)
    pool = d.poll_dump("designer", "设计布局 · 初始代码.t", tries=8)
    if b.has("知道了", pool):
        tap_exact("知道了", pool, 1.6)
        pool = d.poll_dump("designer2", "设备尺寸", tries=6)
    return pool


def scenario():
    b.try_screencap()
    if not b._screencap_ok:
        b.start_feeder()
        time.sleep(2.0)
    orig_theme = None
    pkg = None
    try:
        sh("am force-stop com.inanib.aster")
        sh(f"rm -rf {BASE}; true")
        b.launch_home()
        pool = b.bottom_nav("设置")
        for t in texts(pool):
            if t in ("默认暗色主题", "默认亮色主题", "跟随系统"):
                orig_theme = t
        print("orig theme", orig_theme, flush=True)
        b.set_theme("默认亮色主题")
        sh("logcat -c")

        # ---- create + reference HUI (proven flow)
        pool = h.open_create()
        if not b.has("结绳安卓工程", pool):
            pool = h.select_type(pool, "结绳安卓工程")
        h.edit_labeled(pool, "工程名称", NAME)
        pool = h.submit_create()
        pool = b.open_project(NAME)
        for attempt in range(5):
            more = b.pos("更多", pool, exact=True)
            if more:
                vd.tap(more[0], more[1], 1.8)
            else:
                vd.tap(388, 25, 1.8)
            pool = d.raw_dump("dots")
            if b.has("管理绳包", pool):
                break
        tap_exact("管理绳包", pool, 2.2)
        pool = d.poll_dump("rope_page", "绳包管理", tries=8)
        for i in range(10):
            if b.has("HuxerUI基本库", pool):
                break
            vd.swipe(205, 700, 205, 300, 1.0)
            pool = d.raw_dump(f"rope_scroll{i}")
        card = b.pos("HuxerUI基本库", pool, exact=True)
        cands = [(t, bb) for t, bb, _ in pool if t == "引用到当前工程"]
        if card and cands:
            below = [bb for _, bb in cands if bb[1] >= card[1] - 5]
            bb = min(below or [bb for _, bb in cands],
                     key=lambda x: abs(x[1] - card[1]))
            vd.tap((bb[0] + bb[2]) / 2, (bb[1] + bb[3]) / 2, 2.2)
        disk = sh(f"find {BASE}/绳包/HuxerUI基本库 -type f | wc -l")
        item("hui_materialized", disk.strip().isdigit()
             and int(disk.strip()) >= 24, f"files={disk}")
        pool = d.poll_dump("back", "‹编辑器", tries=5)
        if b.has("‹编辑器", pool):
            tap_exact("‹编辑器", pool, 1.8)
        else:
            b.key(4, 1.2)

        # ---- HUI marked entry -> designer
        write_phone(ENTRY, HUI_ENTRY)
        pool = open_designer()
        item("hui_designer_open", d.designer_top(pool)
             and "registries=1" in b.probe_log(),
             texts(pool)[:14])
        frame = b.snap("dual_hui_canvas_light")
        item("hui_canvas_not_placeholder",
             b.has("2 个组件", pool), texts(pool)[-8:])

        # ---- palette: 48 HUI kinds, no basic kinds
        pool = d.open_left()
        palette, pool = collect_palette()
        print("palette", len(palette), palette, flush=True)
        item("hui_palette_48", len(palette) >= 48
             and "添加按钮组件" in palette
             and "添加纵向布局" in palette
             and "添加输入框" in palette,
             f"count={len(palette)}")
        item("hui_palette_no_basic",
             "添加文本框" not in palette
             and "添加线性布局" not in palette
             and "添加按钮" not in palette,
             f"palette={palette[:8]}")

        # ---- add 按钮组件 under root
        pool = find_drawer_label("添加按钮组件")
        tap_exact("添加按钮组件", pool, 1.8)
        pool = d.close_drawer()
        item("hui_add_button", b.has("3 个组件", pool),
             texts(pool)[-8:])
        frame = b.snap("dual_hui_added_light")

        # ---- props: 文本 + 标识 editable from metadata
        pool = d.open_right()
        print("props pool", texts(pool)[:40], flush=True)
        # Right drawer: any swipe over prop rows reads as a row
        # click and opens the text editor (runs b/c/d typed
        # 【】/；；/++ into the search filter).  Collapse the
        # groups above 语义 instead so the 标识 row rises into
        # the a11y tree without scrolling.
        for hdr in ("布局属性组", "外观属性组"):
            if b.pos(hdr, pool, exact=True):
                tap_exact(hdr, pool, 1.2)
                pool = d.raw_dump("collapse_" + hdr)
        print("props collapsed", texts(pool), flush=True)
        item("hui_prop_special_key", b.has("标识", pool),
             [t for t in texts(pool) if "标识" in t]
             or texts(pool)[:30])
        pool = d.close_drawer(pool)

        # ---- save: table-first marked form
        pool = d.raw_dump("before_save")
        pool = d.tap_save(pool)
        src = read_phone(ENTRY)
        print("src after save:\n", src, flush=True)
        item("hui_save_table_first",
             "变量 按钮组件1: 按钮组件" in src
             and re.search(r"@组件配置\(\{[^}]*\}, 父布局 = 主布局\)",
                           src) is not None
             and "标识 = [[dual.title]]" in src,
             src.replace("\n", " | ")[:400])

        # ---- dark frame
        pool = d.close_drawer()
        b.key(4, 1.2)
        pool = d.raw_dump("after_designer_back")
        if b.has("退出设计器", pool) or b.has("放弃", pool):
            tap_exact("退出设计器", pool, 1.4)
        b.set_theme("默认暗色主题")
        pool = open_designer()
        frame = b.snap("dual_hui_canvas_dark")
        item("hui_dark_frame", d.designer_top(pool),
             texts(pool)[:10])
        b.key(4, 1.2)
        pool = d.raw_dump("dark_back")
        if b.has("退出设计器", pool):
            tap_exact("退出设计器", pool, 1.4)
        b.set_theme("默认亮色主题")

        # ---- build --hui, component in APK
        pool = b.open_project(NAME)
        before_done = len(h.probe_lines("build_done"))
        h.run_config("调试打包运行", None)
        line = h.wait_probe_new("build_done", before_done, 420)
        meta = sh(f"cat {BASE}/project.json 2>&1")
        m = re.search(r'"app_pkg"\s*:\s*"([^"]+)"', meta)
        if m:
            pkg = m.group(1)
        # Capture the --hui probe before install: it is emitted
        # right after build_done and logcat rolls during install
        # (run1 read it after handle_install and found nothing).
        tail = b.probe_log()
        if line and "ok=1" in line and pkg:
            b.handle_install(pkg, 240)
        tail += b.probe_log()
        item("hui_build_ok", bool(line) and "ok=1" in line,
             f"probe={line} pkg={pkg}")
        item("hui_build_flag", "hui_build_flag=1" in tail
             or "构建 --hui" in tail,
             [ln for ln in tail.splitlines() if "HUI" in ln][-2:])
        if pkg:
            sh(f"pm uninstall {pkg}; true")

        # ---- fake new library: metadata only, auto-appears
        write_phone(f"{BASE}/绳包/假新库/lib.json",
                    json.dumps({"name": "假新库",
                                "version": "0.0.1"},
                               ensure_ascii=False))
        write_phone(f"{BASE}/绳包/假新库/组件元数据.json",
                    json.dumps(FAKE_META, ensure_ascii=False))
        write_phone(ENTRY, FAKE_ENTRY)
        pool = open_designer()
        item("fake_designer_open", d.designer_top(pool),
             texts(pool)[:12])
        pool = d.open_left()
        palette, pool = collect_palette()
        print("fake palette", palette, flush=True)
        item("fake_lib_auto_appears",
             "添加假按钮" in palette
             and "添加假纵向布局" in palette,
             f"palette={palette}")
        pool = find_drawer_label("添加假按钮")
        tap_exact("添加假按钮", pool, 1.8)
        pool = d.close_drawer()
        pool = d.tap_save(d.raw_dump("fake_save"))
        src = read_phone(ENTRY)
        print("fake src:\n", src, flush=True)
        item("fake_add_and_save",
             "变量 假按钮1: 假按钮" in src
             and "父布局 = 主布局" in src,
             src.replace("\n", " | ")[:300])
        b.key(4, 1.2)
        pool = d.raw_dump("fake_back")
        if b.has("退出设计器", pool):
            tap_exact("退出设计器", pool, 1.4)

        # ---- basic regression: remove metadata libs, basic entry
        sh(f"rm -rf {BASE}/绳包/假新库 {BASE}/绳包/HuxerUI基本库; true")
        write_phone(ENTRY,
                    "类 启动窗口 : 窗口\n"
                    "\t@组件配置(根布局 = 真, {宽度 = -1, 高度 = -1, "
                    "纵向布局 = 真})\n"
                    "\t变量 线性布局1: 线性布局\n"
                    "\t@组件配置(父布局 = 线性布局1, {内容 = [[基本]]})\n"
                    "\t变量 文本框1: 文本框\n"
                    "结束 类\n")
        pool = open_designer()
        pool = d.open_left()
        palette, pool = collect_palette(max_swipes=24)
        print("basic palette", palette, flush=True)
        item("basic_palette_regression",
             "添加文本框" in palette
             and "添加按钮组件" not in palette
             and "添加假按钮" not in palette,
             f"palette={palette}")
        frame = b.snap("dual_basic_light")
        pool = d.close_drawer()
        b.key(4, 1.2)
        pool = d.raw_dump("basic_back")
        if b.has("退出设计器", pool):
            tap_exact("退出设计器", pool, 1.4)
    finally:
        try:
            if pkg:
                sh(f"pm uninstall {pkg}; true")
            if orig_theme:
                b.set_theme(orig_theme)
            sh(f"rm -rf {BASE}; true")
            print("projects_after",
                  sh("ls /sdcard/AsterIDE/Projects"), flush=True)
        except Exception as e:
            print("cleanup", e, flush=True)
    failed = [k for k, v in d.ITEMS.items() if not v]
    print(f"DUALSCHEMA1224_DONE items={len(d.ITEMS)} "
          f"failed={failed}", flush=True)
    return 1 if failed else 0


if __name__ == "__main__":
    import sys
    vd.SCENARIOS["dualschema1224"] = scenario
    vd.FRAME_MARKS["dualschema1224"] = []
    sys.argv = [sys.argv[0], "dualschema1224"]
    vd.sh("adb", "push", os.path.expanduser(
        "~/phone-verify-inbox/scrcpy-server.jar"),
        "/data/local/tmp/scrcpy-server.jar")
    vd.main()
