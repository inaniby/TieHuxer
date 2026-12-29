#!/usr/bin/env python3
# Original Tiecode (com.tiecode.develop) page-by-page evidence capture on a
# scrcpy virtual display (1080x2400/420), run inside Termux. Read-only:
# no editing, no creating projects, no toggling settings. Each page gets a
# video mark + uiautomator dump (real texts/bounds). Frames are extracted
# to ~/vd-original/frames/*.jpg, dumps to ~/vd-original/dumps/*.xml.
# Main display is not used for the app under test.
import glob, json, os, re, socket, struct, subprocess, sys, threading, time
import xml.etree.ElementTree as ET

W, H, DPI = 1080, 2400, 420
SCALE = DPI / 160.0
HOME = os.path.expanduser("~")
OUT = os.path.join(HOME, "vd-original")
os.makedirs(os.path.join(OUT, "frames"), exist_ok=True)
os.makedirs(os.path.join(OUT, "dumps"), exist_ok=True)
packets, marks = [], {}
t0 = time.time()
stop_rec = threading.Event()
control = None
display_id = None
PKG = "com.tiecode.develop"

def sh(*args, **kw):
    return subprocess.run(args, capture_output=True, text=True, **kw)

def adb_shell(cmd):
    return sh("adb", "shell", cmd).stdout.strip()

def recvn(sock, n):
    d = b""
    while len(d) < n:
        x = sock.recv(n - len(d))
        if not x:
            break
        d += x
    return d

def record_thread(sock):
    recvn(sock, 1); recvn(sock, 64); recvn(sock, 4)
    while not stop_rec.is_set():
        hdr = recvn(sock, 12)
        if len(hdr) < 12:
            break
        if hdr[0] & 0x80:
            continue
        pts, size = struct.unpack(">QI", hdr)
        payload = recvn(sock, size)
        if len(payload) < size:
            break
        packets.append((time.time() - t0, pts, payload))

def touch(action, x_dp, y_dp):
    x, y = int(x_dp * SCALE), int(y_dp * SCALE)
    msg = struct.pack(">BBQIIHHHII", 2, action, 0, x, y, W, H,
                      0xFFFF if action != 1 else 0, 0, 0)
    control.sendall(msg)

def tap(x_dp, y_dp, wait=1.2):
    touch(0, x_dp, y_dp); time.sleep(0.08); touch(1, x_dp, y_dp)
    time.sleep(wait)

def long_press(x_dp, y_dp, wait=1.2):
    touch(0, x_dp, y_dp); time.sleep(0.9); touch(1, x_dp, y_dp)
    time.sleep(wait)

def swipe(x1, y1, x2, y2, wait=1.0):
    touch(0, x1, y1)
    for i in range(1, 11):
        touch(2, x1 + (x2 - x1) * i / 10, y1 + (y2 - y1) * i / 10)
        time.sleep(0.03)
    touch(1, x2, y2)
    time.sleep(wait)

def key(code, wait=1.0):
    adb_shell(f"input -d {display_id} keyevent {code}")
    time.sleep(wait)

def mark(name):
    marks[name] = time.time() - t0
    print("MARK", name, round(marks[name], 2), flush=True)

def ui_dump(name=None):
    # uiautomator --display occasionally returns the MAIN display tree;
    # validate root bounds == virtual display size, retry, never keep
    # a main-display dump.
    dst = os.path.join(OUT, "dumps", (name or "tmp") + ".xml")
    for attempt in range(2):
        adb_shell(f"uiautomator dump --display {display_id} /sdcard/ui-vd.xml")
        sh("adb", "pull", "/sdcard/ui-vd.xml", dst)
        try:
            root = ET.parse(dst).getroot()
        except Exception as e:
            print("ui_dump parse fail", name, e, flush=True)
            root = None
        if root is not None:
            ok = False
            for n in root.iter("node"):
                if n.get("bounds") == f"[0,0][{W},{H}]":
                    ok = True; break
            if ok:
                return root
            print("ui_dump wrong display, retry", name, attempt, flush=True)
        time.sleep(0.7)
    if os.path.exists(dst):
        os.remove(dst)
    return None

def vd_top_pkg():
    out = adb_shell("dumpsys activity activities")
    m = re.search(rf"Display #{display_id}.*?topResumedActivity=ActivityRecord\{{[^ ]+ u0 ([^/ ]+)",
                  out, re.S)
    return m.group(1) if m else None

def nodes(root):
    out = []
    if root is None:
        return out
    for n in root.iter("node"):
        m = re.match(r"\[(\d+),(\d+)\]\[(\d+),(\d+)\]", n.get("bounds", ""))
        if not m:
            continue
        x1, y1, x2, y2 = [v / SCALE for v in map(int, m.groups())]
        out.append(dict(text=n.get("text", ""), desc=n.get("content-desc", ""),
                        cls=n.get("class", "").split(".")[-1],
                        rid=n.get("resource-id", "").split("/")[-1],
                        click=n.get("clickable") == "true",
                        long=n.get("long-clickable") == "true",
                        sel=n.get("selected") == "true",
                        b=[round(v, 1) for v in (x1, y1, x2, y2)],
                        c=[round((x1 + x2) / 2, 1), round((y1 + y2) / 2, 1)]))
    return out

last_pkg = [None]
def snap(name, wait_before=0.0):
    if wait_before:
        time.sleep(wait_before)
    mark(name)
    root = ui_dump(name)
    ns = nodes(root)
    last_pkg[0] = None
    if root is not None:
        for n in root.iter("node"):
            if n.get("package"):
                last_pkg[0] = n.get("package"); break
    texts = [(n["text"] or n["desc"], n["b"]) for n in ns if n["text"] or n["desc"]]
    print("SNAP", name, "pkg", last_pkg[0], "nodes", len(ns),
          "texts", json.dumps(texts[:60], ensure_ascii=False), flush=True)
    return ns

def in_app():
    return (last_pkg[0] or vd_top_pkg()) == PKG

def ensure_home(tag):
    """If we fell out of the original app, relaunch it (never tap other apps).
    Unknown dump pkg -> ask ActivityManager for the virtual display top."""
    pkg = last_pkg[0] or vd_top_pkg()
    if pkg == PKG:
        return None
    print("GUARD relaunch, pkg was", pkg, tag, flush=True)
    comp = adb_shell("cmd package resolve-activity --brief -c "
                     "android.intent.category.LAUNCHER " + PKG + " | tail -1")
    adb_shell(f"am start --display {display_id} -n {comp}")
    time.sleep(4.5)
    return snap("home_relaunch_" + tag)

def find(ns, *subs, exact=False):
    for n in ns:
        t = n["text"] or n["desc"]
        if exact and t in subs:
            return n
        if not exact and t and any(s in t for s in subs):
            return n
    return None

def tap_node(n, wait=1.4, label=""):
    if not n:
        print("tap_node MISS", label, flush=True)
        return False
    print("tap", label, n["text"] or n["desc"], n["c"], n["b"], flush=True)
    tap(n["c"][0], n["c"][1], wait)
    return True

def extract_frame(name):
    mt = marks[name]
    start, config = None, None
    for i, (t, pts, payload) in enumerate(packets):
        if pts >> 63:
            config = payload
        if t <= mt and (pts >> 62) & 1 and not (pts >> 63):
            start = i
    if start is None:
        print("no keyframe", name); return
    h264 = os.path.join(OUT, name + ".h264")
    with open(h264, "wb") as f:
        if config:
            f.write(config)
        for t, pts, payload in packets[start:]:
            if t > mt + 0.05:
                break
            if not (pts >> 63):
                f.write(payload)
    sh("ffmpeg", "-v", "error", "-y", "-i", h264,
       os.path.join(OUT, name + "-%03d.png"))
    pngs = sorted(glob.glob(os.path.join(OUT, name + "-*.png")))
    if not pngs:
        print("no frames", name); return
    jpg = os.path.join(OUT, "frames", name + ".jpg")
    sh("ffmpeg", "-v", "error", "-y", "-i", pngs[-1], "-vf",
       "scale=360:-1", "-q:v", "6", jpg)
    for p in pngs:
        os.remove(p)
    os.remove(h264)
    print("FRAME", name, os.path.getsize(jpg), flush=True)

def scenario():
    comp = adb_shell("cmd package resolve-activity --brief -c android.intent.category.LAUNCHER "
                     + PKG + " | tail -1")
    print("component", comp, flush=True)
    adb_shell(f"am force-stop {PKG}")
    time.sleep(0.5)
    t_launch = time.time()
    print(adb_shell(f"am start --display {display_id} -n {comp}"), flush=True)
    for i, dt in enumerate([0.35, 0.75, 1.2, 1.8, 2.6, 3.6]):
        while time.time() - t_launch < dt:
            time.sleep(0.02)
        mark(f"splash_{i}_{dt}s")
    time.sleep(2.0)
    home = snap("home")
    print("HOME_TOP_ALL", json.dumps([n for n in home if n["b"][3] < 110],
                                      ensure_ascii=False), flush=True)
    print("HOME_CARDS", json.dumps([n for n in home if n["click"] and 100 < n["b"][1] < 400],
                                    ensure_ascii=False), flush=True)
    # bottom bar candidates
    bottom = [n for n in home if n["click"] and n["b"][1] > 780 and n["b"][3] - n["b"][1] > 20]
    print("BOTTOM", json.dumps(bottom, ensure_ascii=False), flush=True)
    top = [n for n in home if n["b"][3] < 120 and (n["click"] or n["text"] or n["desc"])]
    print("TOP", json.dumps(top, ensure_ascii=False), flush=True)

    # --- FAB menu (try coordinates until dump changes) ---
    home_texts = {n["text"] or n["desc"] for n in home}
    fab_ns = None
    for (fx, fy) in [(367, 856), (367, 870), (350, 856), (380, 845), (367, 830)]:
        tap(fx, fy, 1.6)
        ns = snap(f"fab_try_{fx}_{fy}")
        new = {n["text"] or n["desc"] for n in ns} - home_texts
        print("fab try", fx, fy, "new texts", new, flush=True)
        if new - {"", }:
            fab_ns = ns
            marks["fab_menu"] = marks[f"fab_try_{fx}_{fy}"]
            break
    if fab_ns is None:
        print("FAB menu NOT opened", flush=True)
        fab_ns = home
    # create project page from menu if present
    create_n = find(fab_ns, "新建项目", "创建工程", "新建工程", "创建项目")
    if create_n:
        tap_node(create_n, 2.0, "create entry")
        create_ns = snap("create_project")
        tpl = find(create_ns, "选择", exact=True) or find(create_ns, "空工程模板")
        if tpl:
            tap_node(tpl, 2.2, "template select")
            tpl_ns = snap("templates")
            cards = [n for n in tpl_ns if n["click"] and n["b"][1] > 40
                     and n["b"][3] - n["b"][1] > 80]
            print("TPL cards", json.dumps(cards[:8], ensure_ascii=False), flush=True)
            # selecting a card returns to create page; tap the already-
            # selected 空工程模板 card so the form is unchanged
            t = find(tpl_ns, "空工程模板", exact=True)
            card = None
            if t:
                cont = [n for n in cards if n["b"][0] <= t["c"][0] <= n["b"][2]
                        and n["b"][1] <= t["c"][1] <= n["b"][3] + 320]
                card = cont[0] if cont else None
            if card and in_app():
                tap(card["c"][0], card["b"][1] + 60, 1.6)
                snap("templates_selected")
            elif find(tpl_ns, "选择模板", exact=True):
                key(4, 1.4)
                snap("create_back")
        # now on create page (or home): back once only if create visible
        ns = snap("before_create_exit")
        if find(ns, "创建工程", exact=True) and find(ns, "工程名称"):
            key(4, 1.6)
            snap("home_after_create")
        ensure_home("after_create")
    else:
        print("no create entry in FAB menu; dismiss", flush=True)
        key(4, 1.2)
        snap("home_after_fab")

    # --- bottom destinations ---
    ensure_home("before_dests")
    home = snap("home2")
    bottom = [n for n in home if n["click"] and n["b"][1] > 780
              and n["b"][3] - n["b"][1] > 20 and "创建" not in (n["desc"] or "")]
    # dedupe by center x (parent/child overlaps): keep smallest area per 30dp bucket
    bottom.sort(key=lambda n: n["c"][0])
    dedup = []
    for n in bottom:
        if dedup and abs(n["c"][0] - dedup[-1]["c"][0]) < 30:
            if (n["b"][2]-n["b"][0])*(n["b"][3]-n["b"][1]) < \
               (dedup[-1]["b"][2]-dedup[-1]["b"][0])*(dedup[-1]["b"][3]-dedup[-1]["b"][1]):
                dedup[-1] = n
        else:
            dedup.append(n)
    print("DESTS", json.dumps(dedup, ensure_ascii=False), flush=True)
    for i, d in enumerate(dedup):
        if not in_app():
            ensure_home(f"dest{i}")
            break
        label = (d["text"] or d["desc"] or f"dest{i}").strip() or f"dest{i}"
        tap(d["c"][0], d["c"][1], 2.2)
        ns = snap(f"dest_{i}_{label}")
        if not in_app():
            ensure_home(f"dest{i}_out")
            break
        if label == "功能" and find(ns, "官方网站"):
            # 功能 opens the central card menu, not a page
            marks["center_menu"] = marks[f"dest_{i}_{label}"]
            print("CENTER MENU nodes", json.dumps(ns, ensure_ascii=False), flush=True)
            tap(200, 180, 1.4)  # tap outside to close
            snap("center_menu_closed")
            continue
        if label not in ("功能", "设置"):
            swipe(200, 650, 200, 300, 1.2)
            snap(f"dest_{i}_{label}_scrolled")
            swipe(200, 300, 200, 650, 1.0)
        if find(ns, "编辑器主题") or find(ns, "当前版本"):
            swipe(200, 700, 200, 250, 1.2)
            ns2 = snap("settings_scrolled")
            swipe(200, 700, 200, 250, 1.2)
            snap("settings_scrolled2")
            swipe(200, 300, 200, 750, 1.0)
            swipe(200, 300, 200, 750, 1.0)
            ns = snap("settings_top_again")
            et = find(ns, "编辑器主题")
            if et:
                tap_node(et, 2.0, "editor theme")
                snap("editor_theme")
                swipe(200, 700, 200, 250, 1.2)
                snap("editor_theme_scrolled")
                key(4, 1.4)
                snap("settings_after_theme")
    # back to project list: 功能 opens a menu, so try back first
    if in_app():
        key(4, 1.6)
    home = snap("home3")
    if not find(home, "项目", exact=True) and dedup and in_app():
        tap(dedup[0]["c"][0], dedup[0]["c"][1], 1.6)
        ns = snap("home3_menu")
        if find(ns, "官方网站"):
            tap(200, 180, 1.4)
        home = snap("home3b")
    ensure_home("home3")

    # --- long-press project card ---
    ensure_home("before_longpress")
    home = snap("home_longpress_src")
    cards = [n for n in home if n["click"] and 110 < n["b"][1] < 400
             and n["b"][3] - n["b"][1] > 60 and n["b"][2] - n["b"][0] > 100]
    print("CARDS", json.dumps(cards[:6], ensure_ascii=False), flush=True)
    if cards:
        c = cards[0]
        long_press(c["c"][0], c["c"][1], 1.8)
        snap("project_longpress")
        if in_app():
            key(4, 1.2)
            snap("home_after_longpress")
        ensure_home("after_longpress")

    # --- open existing project into editor (view only) ---
    home = snap("home4")
    pref = None
    for name in ("我的应用", "结绳安卓工程示例", "单文件工程"):
        t = find(home, name, exact=True)
        if t:
            # clickable card containing the name center
            cont = [n for n in home if n["click"]
                    and n["b"][0] <= t["c"][0] <= n["b"][2]
                    and n["b"][1] <= t["c"][1] <= n["b"][3]
                    and n["b"][3] - n["b"][1] > 50]
            pref = min(cont, key=lambda n: (n["b"][2]-n["b"][0])*(n["b"][3]-n["b"][1])) if cont else t
            break
    if pref is None:
        clicks = [n for n in home if n["click"] and 120 < n["b"][1] < 700
                  and n["b"][3] - n["b"][1] > 60]
        pref = clicks[0] if clicks else None
    print("open project node", pref, flush=True)
    if pref and in_app():
        tap_node(pref, 5.0, "open project")
        ed = snap("editor")
        print("EDITOR top", json.dumps([n for n in ed if n["b"][3] < 160],
                                        ensure_ascii=False), flush=True)
        print("EDITOR all", json.dumps(ed, ensure_ascii=False)[:6000], flush=True)
        # left drawer via top-left icon
        tap(21, 40, 1.8)
        dr = snap("drawer_left")
        # open a .t file from tree if visible
        f = None
        for n in dr:
            if (n["text"] or "").endswith(".t"):
                f = n; break
        if f:
            tap_node(f, 2.5, "tree file")
            snap("editor_file")
        else:
            # close drawer by tapping right side
            tap(390, 450, 1.2)
            snap("editor_after_drawer")
        # tap editor area -> keyboard + symbol bar (no typing)
        tap(200, 300, 1.8)
        snap("editor_keyboard")
        key(4, 1.2)  # hide keyboard (or back)
        ns = snap("editor_after_kb_back")
        # top-right dots menu (+ find entry inside if present)
        dots = [n for n in ns if n["click"] and n["b"][1] < 90 and n["c"][0] > 340]
        print("EDITOR dots cand", json.dumps(dots, ensure_ascii=False), flush=True)
        if dots:
            tap_node(dots[-1], 1.6, "editor dots")
            dm = snap("editor_dots_menu")
            fn = find(dm, "查找", "搜索", "替换")
            if fn:
                tap_node(fn, 1.8, "find entry")
                snap("editor_find")
                key(4, 1.2)
                snap("editor_after_find")
            elif in_app():
                key(4, 1.2)
        # right drawer via edge swipe
        swipe(408, 450, 240, 450, 1.6)
        snap("drawer_right")
        swipe(240, 450, 408, 450, 1.2)
        # left drawer again for width (full-height check)
        tap(21, 40, 1.8)
        snap("drawer_left2")
        tap(390, 450, 1.2)
        # back to home; handle possible save dialog without saving
        key(4, 1.8)
        ns = snap("after_editor_back")
        dlg = find(ns, "不保存", "放弃", "取消")
        if dlg and find(ns, "保存"):
            tap_node(find(ns, "不保存") or find(ns, "取消"), 1.6, "discard dialog")
            snap("home_after_editor")
    else:
        print("no project card found", flush=True)

    # --- search page ---
    ensure_home("before_search")
    home = snap("home5")
    s = find(home, "搜索", exact=True)
    if s and in_app():
        tap_node(s, 2.2, "search bar")
        snap("search_page")
        if in_app():
            key(4, 1.4)
            ns = snap("after_search_back")
            if find(ns, "项目", exact=True) is None and in_app():
                key(4, 1.2)
                snap("after_search_back2")
        ensure_home("after_search")
    # --- top topic/hot icons ---
    home = snap("home6")
    icons = [n for n in home if n["b"][3] < 65 and n["c"][0] > 290
             and n["b"][2] - n["b"][0] < 70]
    print("TOP icons", json.dumps(icons, ensure_ascii=False), flush=True)
    for i, ic in enumerate(icons[:2]):
        if not in_app():
            break
        tap(ic["c"][0], ic["c"][1], 2.8)
        snap(f"top_icon_{i}")
        if in_app():
            key(4, 1.6)
            snap(f"home_after_top_{i}")
        ensure_home(f"after_top_{i}")

def main():
    global control, display_id, t0
    sh("adb", "push", os.path.join(HOME, "phone-verify-inbox/scrcpy-server.jar"),
       "/data/local/tmp/scrcpy-server.jar")
    sh("adb", "forward", "tcp:27183", "localabstract:scrcpy_12345678")
    log = open(os.path.join(OUT, "server.log"), "w")
    server = subprocess.Popen(
        ["adb", "shell",
         "CLASSPATH=/data/local/tmp/scrcpy-server.jar app_process / "
         "com.genymobile.scrcpy.Server 5.1 log_level=info scid=12345678 "
         "tunnel_forward=true audio=false control=true cleanup=false "
         f"new_display={W}x{H}/{DPI} video_codec=h264 max_fps=30"],
        stdout=log, stderr=subprocess.STDOUT)
    time.sleep(3)
    video = None
    for _ in range(40):
        try:
            video = socket.create_connection(("127.0.0.1", 27183), timeout=5)
            break
        except OSError:
            time.sleep(0.5)
    control = socket.create_connection(("127.0.0.1", 27183), timeout=5)
    t0 = time.time()
    threading.Thread(target=record_thread, args=(video,), daemon=True).start()
    for _ in range(40):
        time.sleep(0.5)
        m = re.search(r"New display: .*\(id=(\d+)\)",
                      open(os.path.join(OUT, "server.log")).read())
        if m:
            display_id = m.group(1); break
    print("display_id", display_id, flush=True)
    print("main_before", adb_shell(
        "dumpsys activity activities | grep -m1 topResumedActivity"), flush=True)
    print("night", adb_shell("cmd uimode night"), flush=True)
    try:
        if len(sys.argv) > 1 and sys.argv[1] == "round2":
            scenario_round2()
        elif len(sys.argv) > 1 and sys.argv[1] == "round4":
            scenario_round4()
        elif len(sys.argv) > 1 and sys.argv[1] == "round3":
            scenario_round3()
        else:
            scenario()
    except Exception:
        import traceback; traceback.print_exc()
    finally:
        time.sleep(0.6)
        stop_rec.set()
        adb_shell(f"am force-stop {PKG}")
        try:
            control.close(); video.close()
        except Exception:
            pass
        time.sleep(1)
        server.kill()
        sh("adb", "forward", "--remove", "tcp:27183")
        adb_shell("rm -f /data/local/tmp/scrcpy-server.jar /sdcard/ui-vd.xml")
    print("main_after", adb_shell(
        "dumpsys activity activities | grep -m1 topResumedActivity"), flush=True)
    print("night_after", adb_shell("cmd uimode night"), flush=True)
    print("packets", len(packets), "marks",
          {k: round(v, 2) for k, v in marks.items()}, flush=True)
    for name in list(marks):
        extract_frame(name)
    print("DONE", flush=True)



def launch_orig(wait=5.0):
    comp = adb_shell("cmd package resolve-activity --brief -c "
                     "android.intent.category.LAUNCHER " + PKG + " | tail -1")
    adb_shell(f"am force-stop {PKG}")
    time.sleep(0.5)
    print(adb_shell(f"am start --display {display_id} -n {comp}"), flush=True)
    time.sleep(wait)

def scenario_round2():
    launch_orig()
    snap("home_r2")
    tap(28, 866, 2.0); ns = snap("center_menu")
    print("CENTER all", json.dumps(ns, ensure_ascii=False), flush=True)
    tap(200, 180, 1.4); snap("center_menu_closed")
    tap(76, 866, 2.4); snap("dest_doc")
    swipe(200, 650, 200, 300, 1.2); snap("dest_doc_scroll")
    swipe(200, 300, 200, 650, 1.0)
    tap(125, 866, 2.4); snap("dest_plugin")
    swipe(200, 650, 200, 300, 1.2); snap("dest_plugin_scroll")
    swipe(200, 300, 200, 650, 1.0)
    tap(173, 866, 2.4); snap("settings")
    swipe(200, 700, 200, 250, 1.2); snap("settings_scroll1")
    swipe(200, 700, 200, 250, 1.2); snap("settings_scroll2")
    swipe(200, 250, 200, 700, 1.0); swipe(200, 250, 200, 700, 1.0)
    snap("settings_top2")
    tap(226, 866, 2.4); snap("dest_login")
    swipe(200, 650, 200, 300, 1.2); snap("dest_login_scroll")
    swipe(200, 300, 200, 650, 1.0)
    # return to project list
    tap(28, 866, 1.6); ns = snap("after_login_func")
    if find(ns, "官方网站"):
        tap(200, 180, 1.4); ns = snap("home_r2b")
    if not find(ns, "项目", exact=True):
        launch_orig(); snap("home_r2c")
    long_press(100, 175, 1.8); snap("project_longpress")
    if in_app():
        key(4, 1.4); snap("home_after_longpress")
    ensure_home("r2_editor")
    tap(100, 175, 6.0); ed = snap("editor_r2")
    print("EDITOR_R2 top", json.dumps([n for n in ed if n["b"][3] < 160],
                                       ensure_ascii=False), flush=True)
    tap(21, 25, 1.8); dr = snap("drawer_left_r2")
    print("DRAWER all", json.dumps(dr, ensure_ascii=False)[:7000], flush=True)
    tap(395, 450, 1.4); snap("editor_r2b")
    tap(390, 25, 1.8); snap("editor_dots_r2")
    if in_app():
        key(4, 1.4); snap("editor_after_dots")
    swipe(408, 450, 240, 450, 1.6); snap("drawer_right_r2")
    swipe(240, 450, 408, 450, 1.2); snap("editor_r2c")
    if in_app():
        key(4, 1.8); snap("home_r2_final")
    ensure_home("r2_final")

def scenario_round3():
    launch_orig()
    snap("home_r3")
    # plugin dest
    tap(125, 866, 2.6); snap("dest_plugin_r3")
    swipe(200, 650, 200, 300, 1.2); snap("dest_plugin_r3_scroll")
    if in_app():
        key(4, 1.6); snap("home_after_plugin")
    ensure_home("r3_settings")
    # settings dest + editor theme subpage
    tap(173, 866, 2.6); ns = snap("settings_r3")
    for i in range(3):
        et = find(ns, "编辑器主题")
        if et:
            break
        swipe(200, 700, 200, 300, 1.2)
        ns = snap(f"settings_r3_scroll{i}")
    et = find(ns, "编辑器主题")
    if et:
        tap_node(et, 2.4, "editor theme row")
        snap("editor_theme_r3")
        swipe(200, 700, 200, 300, 1.2); snap("editor_theme_r3_scroll")
        swipe(200, 700, 200, 300, 1.2); snap("editor_theme_r3_scroll2")
        if in_app():
            key(4, 1.6); snap("settings_after_theme_r3")
    # scroll settings to bottom for ICP
    for i in range(3):
        swipe(200, 700, 200, 250, 1.0)
    snap("settings_bottom_r3")
    if in_app():
        key(4, 1.6); snap("home_after_settings")
    ensure_home("r3_login")
    # login dest
    tap(226, 866, 2.6); snap("dest_login_r3")
    swipe(200, 650, 200, 300, 1.2); snap("dest_login_r3_scroll")
    if in_app():
        key(4, 1.6); snap("home_after_login")
    ensure_home("r3_editor")
    # editor: open first project, drawer/dots/keyboard/selection
    tap(100, 175, 6.0); snap("editor_r3")
    tap(21, 25, 1.8); snap("drawer_tap_r3")
    swipe(3, 450, 220, 450, 1.6); snap("drawer_swipe_r3")
    tap(395, 450, 1.4); snap("editor_r3b")
    tap(390, 25, 1.8); dm = snap("editor_dots_r3")
    fn = find(dm, "查找", "搜索")
    if fn:
        tap_node(fn, 1.8, "find entry")
        snap("editor_find_r3")
        if in_app():
            key(4, 1.4); snap("editor_after_find_r3")
    elif in_app():
        key(4, 1.4); snap("editor_after_dots_r3")
    swipe(408, 450, 240, 450, 1.6); snap("drawer_right_r3")
    swipe(240, 450, 408, 450, 1.2)
    tap(200, 300, 1.8); snap("editor_keyboard_r3")
    if in_app():
        key(4, 1.4); snap("editor_after_kb_r3")
    long_press(160, 220, 1.8); snap("editor_selection_r3")
    if in_app():
        key(4, 1.4); snap("editor_after_sel_r3")
    if in_app():
        key(4, 1.8); ns = snap("home_r3_final")
        dlg = find(ns, "不保存", "放弃")
        if dlg:
            tap_node(dlg, 1.6, "discard")
            snap("home_r3_final2")
    ensure_home("r3_final")

def scenario_round4():
    launch_orig()
    snap("home_r4")
    tap(28, 866, 4.5); ns = snap("center_menu_settled")
    print("CENTER settled", json.dumps(ns, ensure_ascii=False), flush=True)
    tap(200, 150, 1.6); snap("home_r4b")
    long_press(100, 175, 2.2); snap("longpress_r4")
    if in_app():
        key(4, 1.6); snap("home_r4c")
    ensure_home("r4_login")
    tap(226, 866, 4.5); snap("login_r4")
    if in_app():
        key(4, 1.8); snap("home_r4d")
    ensure_home("r4_settings")
    tap(173, 866, 2.6); snap("settings_r4")
    tap(200, 430, 2.6); snap("editor_settings_r4")
    swipe(200, 700, 200, 300, 1.4); snap("editor_settings_r4_scroll")
    if in_app():
        key(4, 1.8); snap("settings_r4b")
    tap(200, 490, 2.6); snap("about_r4")
    if in_app():
        key(4, 1.8); snap("settings_r4c")
    if in_app():
        key(4, 1.8); snap("home_r4e")
    ensure_home("r4_editor")
    tap(100, 175, 6.5); snap("editor_r4")
    tap(21, 25, 2.2); dr = snap("drawer_r4")
    print("DRAWER r4", json.dumps(dr, ensure_ascii=False)[:8000], flush=True)
    tap(395, 450, 1.6); snap("editor_r4b")
    tap(390, 25, 2.2); snap("dots_r4")
    if in_app():
        key(4, 1.6); snap("editor_r4c")
    swipe(408, 450, 240, 450, 2.0); snap("drawer_right_r4")
    swipe(240, 450, 408, 450, 1.4)
    if in_app():
        key(4, 2.0); snap("home_r4_final")
    ensure_home("r4_final")

if __name__ == "__main__":
    main()
