#!/usr/bin/env python3
# Virtual-display verification client: scrcpy server (new_display) +
# python video/control sockets, run inside Termux. Records h264
# packets, injects touches, extracts frames at marks, prints JSON +
# base64 JPEGs for selected marks. Main display is not used for the
# app under test.
import base64, json, os, re, socket, struct, subprocess, sys, threading, time
import xml.etree.ElementTree as ET

W, H, DPI = 1080, 2400, 420
SCALE = DPI / 160.0
HOME = os.path.expanduser("~")
OUT = os.path.join(HOME, "vd-verify")
os.makedirs(OUT, exist_ok=True)
packets = []  # (t_offset, flags, payload)
marks = {}
t0 = time.time()
stop_rec = threading.Event()
control = None
display_id = None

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
    recvn(sock, 1)          # dummy byte
    recvn(sock, 64)         # device name
    recvn(sock, 4)          # codec id
    while not stop_rec.is_set():
        hdr = recvn(sock, 12)
        if len(hdr) < 12:
            break
        if hdr[0] & 0x80:   # session packet: width/height, no payload
            continue
        pts, size = struct.unpack(">QI", hdr)
        payload = recvn(sock, size)
        if len(payload) < size:
            break
        packets.append((time.time() - t0, pts, payload))

def touch(action, x_dp, y_dp):
    # scrcpy control message type 2 (inject touch), 32 bytes total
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

def mark(name):
    marks[name] = time.time() - t0
    print("MARK", name, round(marks[name], 2), flush=True)

def ui_dump():
    for _ in range(3):
        adb_shell(f"uiautomator dump --display {display_id} /sdcard/ui-vd.xml")
        sh("adb", "pull", "/sdcard/ui-vd.xml", os.path.join(OUT, "ui.xml"))
        try:
            root = ET.parse(os.path.join(OUT, "ui.xml")).getroot()
        except Exception as e:
            print("ui_dump fail", e)
            return None
        # uiautomator intermittently returns the main-display tree;
        # main and virtual displays share 1080x2400 here, so require
        # our package (or the original's) in the tree.
        pkgs = {node.get("package") for node in root.iter("node")}
        if pkgs & {"com.inanib.aster", "com.tiecode.develop"}:
            return root
        print("ui_dump wrong display, retry", flush=True)
        time.sleep(0.5)
    return None

def find_text(root, text):
    if root is None:
        return None
    for node in root.iter("node"):
        if node.get("text") == text or node.get("content-desc") == text:
            m = re.match(r"\[(\d+),(\d+)\]\[(\d+),(\d+)\]", node.get("bounds", ""))
            if m:
                x1, y1, x2, y2 = map(int, m.groups())
                return ((x1 + x2) / 2 / SCALE, (y1 + y2) / 2 / SCALE)
    return None

def tap_text(text, wait=1.2, fallback=None):
    pos = find_text(ui_dump(), text) or fallback
    print("tap_text", text, pos, flush=True)
    if pos:
        tap(pos[0], pos[1], wait)
    return pos

def launch(pkg):
    adb_shell(f"am force-stop {pkg}")
    out = adb_shell(f"am start -W --display {display_id} -n {pkg}/.MainActivity")
    print("launch", pkg, out.splitlines()[-3:] if out else out)

def extract_frame(mark_name, out_png):
    mt = marks[mark_name]
    # last keyframe (flag bit62) at or before mark; config packets bit63
    start = None
    config = None
    for i, (t, pts, payload) in enumerate(packets):
        if pts >> 63:
            config = payload
        if t <= mt and (pts >> 62) & 1 and not (pts >> 63):
            start = i
    if start is None:
        print("no keyframe for", mark_name)
        return False
    h264 = os.path.join(OUT, mark_name + ".h264")
    with open(h264, "wb") as f:
        if config:
            f.write(config)
        for t, pts, payload in packets[start:]:
            if t > mt + 0.05:
                break
            if not (pts >> 63):
                f.write(payload)
    frames = os.path.join(OUT, mark_name + "-%03d.png")
    sh("ffmpeg", "-v", "error", "-y", "-i", h264, frames)
    import glob
    pngs = sorted(glob.glob(os.path.join(OUT, mark_name + "-*.png")))
    if not pngs:
        print("no frames decoded", mark_name)
        return False
    os.replace(pngs[-1], out_png)
    for p in pngs[:-1]:
        os.remove(p)
    return True

def pixel_stats(png, crop=None):
    vf = "format=rgb24"
    if crop:
        vf = f"crop={crop},format=rgb24"
    raw = subprocess.run(["ffmpeg", "-v", "error", "-i", png, "-vf", vf,
                          "-f", "rawvideo", "-"], capture_output=True).stdout
    if len(raw) < 3:
        return None
    n = len(raw) // 3
    return [round(sum(raw[i::3][:n]) / n, 1) for i in range(3)]

def frame_diff(png_a, png_b, crop=None):
    def raw(png):
        vf = "format=gray"
        if crop:
            vf = f"crop={crop},format=gray"
        return subprocess.run(["ffmpeg", "-v", "error", "-i", png, "-vf", vf,
                               "-f", "rawvideo", "-"], capture_output=True).stdout
    a, b = raw(png_a), raw(png_b)
    n = min(len(a), len(b))
    if n == 0:
        return None
    return round(sum(abs(a[i] - b[i]) for i in range(0, n, 7)) / (n // 7), 2)

def main():
    global control, display_id, t0
    scenario = sys.argv[1]
    sh("adb", "forward", "tcp:27183", "localabstract:scrcpy_12345678")
    log = open(os.path.join(OUT, "server.log"), "w")
    server = subprocess.Popen(
        ["adb", "shell",
         "CLASSPATH=/data/local/tmp/scrcpy-server.jar app_process / "
         "com.genymobile.scrcpy.Server 5.1 log_level=info scid=12345678 "
         "tunnel_forward=true audio=false control=true cleanup=false "
         f"new_display={W}x{H}/{DPI} video_codec=h264 max_fps=30"],
        stdout=log, stderr=subprocess.STDOUT)
    time.sleep(3)  # server must be listening before adb forward connects
    video = None
    for _ in range(40):
        try:
            video = socket.create_connection(("127.0.0.1", 27183), timeout=5)
            break
        except OSError:
            time.sleep(0.5)
    control = socket.create_connection(("127.0.0.1", 27183), timeout=5)
    # The 5 s connect timeout must not stay on the video socket:
    # scrcpy sends nothing on a static screen, so recv() timed out
    # during long build/capture waits, record_thread died, and
    # every later frame extraction silently reused the last frame
    # (observed 2026-12-17 Toast re-verify: relaunch frames all
    # identical to baseline).
    video.settimeout(None)
    control.settimeout(None)
    t0 = time.time()
    rec = threading.Thread(target=record_thread, args=(video,), daemon=True)
    rec.start()
    for _ in range(40):
        time.sleep(0.5)
        txt = open(os.path.join(OUT, "server.log")).read()
        m = re.search(r"New display: .*\(id=(\d+)\)", txt)
        if m:
            display_id = m.group(1)
            break
    print("display_id", display_id)
    print("server_log:", open(os.path.join(OUT, "server.log")).read()[-500:])
    if not display_id:
        out = adb_shell("dumpsys display | grep -iE 'scrcpy|virtual' | head -5")
        print("dumpsys virtual:", out)
    print("main_before", adb_shell(
        "dumpsys activity activities | grep -m1 topResumedActivity"))
    adb_shell("logcat -c")
    try:
        SCENARIOS[scenario]()
    except Exception as e:
        import traceback; traceback.print_exc()
    finally:
        time.sleep(0.6)
        stop_rec.set()
        for pkg in ("com.inanib.aster", "com.tiecode.develop"):
            adb_shell(f"am force-stop {pkg}")
        try:
            control.close(); video.close()
        except Exception:
            pass
        time.sleep(1)
        server.kill()
        sh("adb", "forward", "--remove", "tcp:27183")
        adb_shell("rm -f /data/local/tmp/scrcpy-server.jar")
    print("main_after", adb_shell(
        "dumpsys activity activities | grep -m1 topResumedActivity"))
    print("probe_log:")
    print(sh("adb", "logcat", "-d", "-s", "TieHuxerProbe").stdout)
    print("packets", len(packets), "marks", {k: round(v, 2) for k, v in marks.items()})
    for name in FRAME_MARKS.get(scenario, []):
        if name not in marks:
            continue
        png = os.path.join(OUT, name + ".png")
        if extract_frame(name, png):
            jpg = os.path.join(OUT, name + ".jpg")
            sh("ffmpeg", "-v", "error", "-y", "-i", png, "-vf",
               "scale=270:-1", "-q:v", "6", jpg)
            print("FRAME", name, "mean_rgb", pixel_stats(png),
                  "size", os.path.getsize(jpg))
            print("B64", name, base64.b64encode(open(jpg, "rb").read()).decode())
    for a, b, crop in DIFFS.get(scenario, []):
        for nm in (a, b):
            if nm in marks and not os.path.exists(os.path.join(OUT, nm + ".png")):
                extract_frame(nm, os.path.join(OUT, nm + ".png"))
        pa, pb = os.path.join(OUT, a + ".png"), os.path.join(OUT, b + ".png")
        if os.path.exists(pa) and os.path.exists(pb):
            print("DIFF", a, b, frame_diff(pa, pb, crop))

def scenario_welcome():
    launch("com.inanib.aster")
    time.sleep(0.7); mark("splash")
    time.sleep(2.0); mark("home")
    tap(310, 885, 1.5); mark("settings")
    swipe(200, 700, 200, 300, 1.0)
    tap_text("查看", 1.5, fallback=(350, 700))
    time.sleep(0.8); mark("welcome1")
    tap_text("下一页", 1.6, fallback=(350, 885))
    mark("welcome2a"); time.sleep(0.7); mark("welcome2b")
    tap_text("下一页", 1.6, fallback=(350, 885)); mark("welcome3")
    tap_text("下一页", 1.6, fallback=(350, 885)); mark("welcome4")
    tap_text("下一页", 1.6, fallback=(350, 885))
    mark("welcome5a"); time.sleep(0.7); mark("welcome5b")
    tap_text("开始", 1.8, fallback=(350, 885)); mark("home2")
    tap(206, 856, 1.5); mark("centermenu")  # FAB center
    tap(206, 800, 0.5)

SCENARIOS = {"welcome": scenario_welcome}
FRAME_MARKS = {"welcome": ["splash", "home", "welcome2b", "welcome5b"]}
DIFFS = {"welcome": [("welcome2a", "welcome2b", "1080:900:0:300"),
                     ("welcome5a", "welcome5b", "1080:900:0:300")]}


def dump_texts(label):
    root = ui_dump()
    texts = []
    if root is not None:
        for node in root.iter("node"):
            t = node.get("text") or node.get("content-desc")
            if t:
                texts.append((t, node.get("bounds")))
    print("UI", label, texts[:40], flush=True)

def scenario_welcome_fast():
    launch("com.inanib.aster")
    time.sleep(2.6)
    tap(310, 885, 1.2)
    swipe(200, 700, 200, 300, 0.8)
    tap_text("查看", 1.2, fallback=(355, 738))
    for i in range(1, 6):
        time.sleep(0.9); mark(f"w{i}a")
        time.sleep(0.7); mark(f"w{i}b")
        tap(350, 885, 1.0)
    mark("after_welcome")
    tap(206, 856, 1.2); mark("centermenu")

def make_test_projects():
    adb_shell("rm -rf /sdcard/AsterIDE/projects/P1VerifyA /sdcard/AsterIDE/projects/P1VerifyB /sdcard/AsterIDE/projects/P1VerifyBR /sdcard/AsterIDE/export/P1VerifyBR.zip")
    for name in ("P1VerifyA", "P1VerifyB"):
        adb_shell(f"mkdir -p /sdcard/AsterIDE/projects/{name}/源代码")
        adb_shell(f"printf 'name={name}\\ntemplate=tieapp_new_default\\n' > /sdcard/AsterIDE/projects/{name}/project.meta")
        adb_shell(f"printf '类 启动窗口: 窗口\\n    事件 启动窗口:创建完毕()\\n        弹出提示([[你好]])\\n    结束 事件\\n结束 类\\n' > /sdcard/AsterIDE/projects/{name}/源代码/初始代码.t")
        adb_shell(f"printf '类 第二页\\n    方法 测试()\\n    结束 方法\\n结束 类\\n' > /sdcard/AsterIDE/projects/{name}/源代码/第二页.t")
    print("test projects created")

def scenario_editor():
    make_test_projects()
    launch("com.inanib.aster")
    time.sleep(2.6); mark("home")
    tap(150, 150, 1.6)
    mark("editor")
    tap_text("文件树", 1.2, fallback=(21, 25)); mark("drawer")
    tap_text("第二页.t", 1.4, fallback=(150, 171)); mark("tab2")
    tap(220, 260, 1.0)
    adb_shell(f"input -d {display_id} text XYZ")
    time.sleep(1.0); mark("dirty2")
    tap_text("初始代码.t", 1.2, fallback=(70, 70)); mark("tab1")
    tap_text("第二页.t", 1.2, fallback=(200, 70)); mark("back2")
    adb_shell(f"input -d {display_id} keyevent 111")  # ESC hide keyboard
    time.sleep(0.6)
    tap_text("查找", 1.2, fallback=(256, 25)); mark("findbar")
    tap_text("文件树", 1.2, fallback=(21, 25))
    pos = find_text(ui_dump(), "第二页.t")
    print("tree row pos", pos)
    if pos:
        long_press(pos[0], pos[1], 1.2)
    mark("treemenu")
    tap_text("删除", 1.2); mark("delete_confirm")
    tap_text("取消", 1.0)
    tap_text("返回主页", 1.4, fallback=(380, 25)); mark("home2")
    long_press(150, 260, 1.2)
    mark("projectmenu")
    tap_text("重命名", 1.2); mark("rename_sheet")
    adb_shell(f"input -d {display_id} text R")
    time.sleep(0.8)
    tap_text("确定", 1.4); mark("renamed")
    print("projects after rename:", adb_shell("ls /sdcard/AsterIDE/projects"))
    long_press(150, 260, 1.2)
    tap_text("导出 zip", 1.4); mark("exported")
    print("export ls:", adb_shell("ls -la /sdcard/AsterIDE/export/"))
    long_press(150, 260, 1.2)
    tap_text("删除", 1.2); mark("project_delete_confirm")
    tap_text("删除", 1.4); mark("project_deleted")
    print("projects after delete:", adb_shell("ls /sdcard/AsterIDE/projects"))
    adb_shell("rm -rf /sdcard/AsterIDE/projects/P1VerifyA /sdcard/AsterIDE/export/P1VerifyBR.zip")
    print("cleanup done")

def scenario_dark_create():
    launch("com.inanib.aster")
    time.sleep(2.6)
    tap(206, 856, 1.2)
    tap_text("新建项目", 1.4); mark("create")
    tap_text("安卓应用（新版）", 1.4); mark("templates")
    tap_text("返回", 1.2, fallback=(35, 22))
    tap_text("返回", 1.2, fallback=(35, 22)); mark("home")
    tap(310, 885, 1.4); mark("settings_light")
    tap_text("深色", 1.4); mark("settings_dark")
    tap_text("编辑器主题", 1.4); mark("editor_theme_dark")
    tap_text("返回", 1.2, fallback=(35, 22))
    tap_text("跟随", 1.2)
    print("night before:", adb_shell("cmd uimode night"))
    adb_shell("cmd uimode night yes")
    time.sleep(1.6); mark("settings_follow_night")
    adb_shell("cmd uimode night no")
    time.sleep(1.2); mark("settings_follow_day")
    print("night after:", adb_shell("cmd uimode night"))

def scenario_original():
    adb_shell(f"am force-stop com.tiecode.develop")
    # launch on virtual display via resolved launcher component
    comp = adb_shell("cmd package resolve-activity --brief -c android.intent.category.LAUNCHER com.tiecode.develop | tail -1")
    print("original component", comp)
    adb_shell("am force-stop com.tiecode.develop")
    print(adb_shell(f"am start -W --display {display_id} -n {comp}"))
    time.sleep(4); mark("orig_home")
    print("orig home mark")
    tap(370, 870, 1.8); mark("orig_center")
    print("orig center mark")
    adb_shell(f"input -d {display_id} keyevent 4")
    time.sleep(1.2)
    tap(195, 885, 2.0); mark("orig_settings")
    print("orig settings mark")

SCENARIOS.update({"welcome_fast": scenario_welcome_fast,
                  "editor": scenario_editor,
                  "dark_create": scenario_dark_create,
                  "original": scenario_original})
FRAME_MARKS.update({
    "welcome_fast": ["w1b", "w2b", "w3b", "centermenu"],
    "editor": ["editor", "drawer", "back2", "findbar"],
    "dark_create": ["create", "templates", "settings_dark", "editor_theme_dark"],
    "original": ["orig_home", "orig_center", "orig_settings"]})
DIFFS.update({
    "welcome_fast": [("w1a", "w1b", "1080:900:0:300"),
                     ("w3a", "w3b", "1080:900:0:300"),
                     ("w4a", "w4b", "1080:900:0:300"),
                     ("w5a", "w5b", "1080:900:0:300")]})


def scenario_project_menu():
    make_test_projects()
    launch("com.inanib.aster")
    time.sleep(2.6); mark("home")
    long_press(150, 260, 1.4); mark("projectmenu")
    tap_text("重命名", 1.4); mark("rename_sheet")
    adb_shell(f"input -d {display_id} text R")
    time.sleep(0.8)
    tap_text("确定", 1.6); mark("renamed")
    print("projects after rename:", adb_shell("ls /sdcard/AsterIDE/projects"))
    long_press(150, 260, 1.4)
    tap_text("导出 zip", 1.6); mark("exported")
    print("export ls:", adb_shell("ls -la /sdcard/AsterIDE/export/"))
    long_press(150, 260, 1.4)
    tap_text("删除", 1.4); mark("delete_confirm")
    tap_text("删除", 1.6); mark("deleted")
    print("projects after delete:", adb_shell("ls /sdcard/AsterIDE/projects"))
    adb_shell("rm -rf /sdcard/AsterIDE/projects/P1VerifyA /sdcard/AsterIDE/projects/P1VerifyB /sdcard/AsterIDE/export/P1VerifyBR.zip")
    print("cleanup done")

def scenario_tree_menu():
    make_test_projects()
    launch("com.inanib.aster")
    time.sleep(2.6)
    tap(150, 150, 1.6); mark("editor")
    tap(21, 25, 1.2); mark("drawer")
    pos = find_text(ui_dump(), "第二页.t")
    print("row pos", pos)
    if pos:
        long_press(150, pos[1], 1.4)
    mark("treemenu")
    tap_text("新建文件", 1.4); mark("create_row")
    tap_text("取消", 1.0)
    pos = find_text(ui_dump(), "第二页.t")
    if pos:
        long_press(150, pos[1], 1.4)
    tap_text("删除", 1.4); mark("delete_confirm")
    tap_text("取消", 1.2); mark("cancelled")
    adb_shell("rm -rf /sdcard/AsterIDE/projects/P1VerifyA /sdcard/AsterIDE/projects/P1VerifyB")
    print("cleanup done")

SCENARIOS.update({"project_menu": scenario_project_menu,
                  "tree_menu": scenario_tree_menu})
FRAME_MARKS.update({
    "project_menu": ["projectmenu", "rename_sheet", "exported", "delete_confirm"],
    "tree_menu": ["drawer", "treemenu", "create_row", "delete_confirm"]})


def scenario_delete_tree():
    make_test_projects()
    adb_shell("rm -f /sdcard/AsterIDE/export/P1VerifyB.zip")
    launch("com.inanib.aster")
    time.sleep(2.6)
    # Project delete with confirmation (self-built P1VerifyB only).
    long_press(150, 260, 1.4); mark("projectmenu")
    tap(200, 708, 1.4); mark("project_delete_confirm")
    tap(357, 758, 1.6); mark("project_deleted")
    print("projects after delete:", adb_shell("ls /sdcard/AsterIDE/projects"))
    # Tree entry menu + create row + delete confirm cancel.
    tap(150, 150, 1.6); mark("editor")
    tap(21, 25, 1.2); mark("drawer")
    long_press(150, 226, 1.4); mark("treemenu")
    tap(150, 160, 1.4); mark("create_row")
    tap(300, 330, 1.0)  # cancel area estimate; refined by frame
    long_press(150, 226, 1.4)
    tap(150, 292, 1.4); mark("tree_delete_confirm")
    tap(271, 758, 1.2); mark("tree_cancelled")
    print("files after cancel:", adb_shell("ls /sdcard/AsterIDE/projects/P1VerifyA/源代码"))
    adb_shell("rm -rf /sdcard/AsterIDE/projects/P1VerifyA /sdcard/AsterIDE/projects/P1VerifyB")
    print("cleanup done")

SCENARIOS.update({"delete_tree": scenario_delete_tree})
FRAME_MARKS.update({"delete_tree": ["project_delete_confirm", "treemenu", "create_row", "tree_delete_confirm"]})


def scenario_delete2():
    make_test_projects()
    adb_shell("rm -f /sdcard/AsterIDE/export/P1VerifyB.zip")
    launch("com.inanib.aster")
    time.sleep(2.6)
    long_press(150, 260, 1.6); mark("projectmenu")
    tap_text("删除", 1.6); mark("project_delete_confirm")
    tap_text("删除", 1.8); mark("project_deleted")
    print("projects after delete:", adb_shell("ls /sdcard/AsterIDE/projects"))
    tap(150, 150, 1.8); mark("editor")
    tap_text("文件树", 1.6, fallback=(21, 25)); mark("drawer")
    pos = find_text(ui_dump(), "第二页.t")
    print("row pos", pos)
    if pos:
        long_press(150, pos[1], 1.6)
    mark("treemenu")
    tap_text("删除", 1.6); mark("tree_delete_confirm")
    tap_text("取消", 1.4); mark("tree_cancelled")
    print("files after cancel:", adb_shell("ls /sdcard/AsterIDE/projects/P1VerifyA/源代码"))
    adb_shell("rm -rf /sdcard/AsterIDE/projects/P1VerifyA /sdcard/AsterIDE/projects/P1VerifyB /sdcard/AsterIDE/export/P1VerifyB.zip")
    print("cleanup done")

SCENARIOS.update({"delete2": scenario_delete2})
FRAME_MARKS.update({"delete2": ["projectmenu", "project_delete_confirm", "treemenu", "tree_delete_confirm"]})


def scenario_final_home():
    make_test_projects()
    launch("com.inanib.aster")
    time.sleep(2.6); mark("home_grid")
    tap(367, 856, 1.4); mark("centermenu")
    tap(367, 856, 1.0)
    tap(204, 885, 1.6); mark("settings")
    tap_text("跟随", 1.2)
    adb_shell("cmd uimode night yes")
    time.sleep(1.8); mark("follow_night")
    adb_shell("cmd uimode night no")
    time.sleep(1.4); mark("follow_day")
    print("night restored:", adb_shell("cmd uimode night"))
    adb_shell("rm -rf /sdcard/AsterIDE/projects/P1VerifyA /sdcard/AsterIDE/projects/P1VerifyB")
    print("cleanup done")

SCENARIOS.update({"final_home": scenario_final_home})
FRAME_MARKS.update({"final_home": ["home_grid", "centermenu", "follow_night", "follow_day"]})


def markd(name):
    mark(name); dump_texts(name)

def scenario_p1diff():
    # P1 对比轮逐页对照（无缎带包）：主页/FAB选择方式/中央菜单/搜索/
    # 长按菜单/新建/模板/设置/编辑器子页/文档/插件/编辑器/抽屉/菜单/查找。
    # 只动自建测试项目 P1VerifyA/B，结束清理。
    make_test_projects()
    launch("com.inanib.aster")
    time.sleep(1.0); markd("splash")
    time.sleep(2.6); markd("notice")
    # first-run 使用须知: check both boxes, 开始探索, welcome pages
    tap(36, 533, 0.6); tap(36, 569, 0.6); tap(205, 471, 1.6)
    markd("welcome")
    for _ in range(4):
        tap(205, 400, 1.0)
    tap(350, 885, 1.8); markd("home")
    tap(351, 838, 1.4); markd("fab_sheet")          # FAB 选择方式
    tap_text("取消", 1.2, fallback=(205, 860))
    tap(28, 866, 1.6); markd("center_menu")          # 功能键中央菜单
    tap(25, 886, 1.2)                               # 指南针关闭
    tap(205, 81, 1.4); markd("search")               # 搜索页
    tap(30, 22, 1.2)                                # ‹项目
    long_press(104, 156, 1.4); markd("longpress")    # 项目长按菜单
    tap(380, 500, 1.0)                              # 点外关闭
    tap(351, 838, 1.2)
    tap_text("创建工程", 1.6, fallback=(205, 664)); markd("create")
    tap_text("选择模板", 1.6, fallback=(360, 250)); markd("templates")
    tap_text("MD主题模板", 1.4, fallback=(300, 200)); markd("create_md")
    tap(30, 22, 1.2)                                # ‹项目回主页
    tap(173, 866, 1.6); markd("settings")            # 设置目的地
    tap_text("编辑器", 1.6, fallback=(205, 430)); markd("editor_settings")
    tap(30, 22, 1.2)                                # ‹设置
    tap_text("软件相关", 1.6, fallback=(205, 490)); markd("about_settings")
    tap(30, 22, 1.2)
    tap(30, 22, 1.2)                                # ‹项目回主页
    tap(76, 866, 1.6); markd("docs")                 # 文档=浏览器形态
    tap(30, 22, 1.2)
    tap(125, 866, 1.6); markd("plugins")             # 插件列表
    tap(30, 22, 1.2)
    tap(104, 156, 2.0); markd("editor")              # 打开测试项目
    tap(21, 25, 1.6); markd("drawer")                # 汉堡抽屉
    tap(390, 450, 1.2)                              # 关抽屉
    tap(344, 25, 1.4); markd("edit_menu")            # 编辑菜单
    tap(390, 450, 1.0)
    tap(390, 25, 1.4); markd("dots_menu")            # 三点菜单
    tap_text("日志", 1.4, fallback=(300, 380)); markd("log_sheet")
    adb_shell("input keyevent 4")                   # 系统返回键
    time.sleep(1.2); markd("after_back")
    adb_shell("rm -rf /sdcard/AsterIDE/projects/P1VerifyA /sdcard/AsterIDE/projects/P1VerifyB")
    print("cleanup done")

SCENARIOS.update({"p1diff": scenario_p1diff})
FRAME_MARKS.update({"p1diff": ["splash", "notice", "welcome", "home", "fab_sheet", "center_menu",
    "search", "longpress", "create", "templates", "create_md", "settings",
    "editor_settings", "about_settings", "docs", "plugins", "editor",
    "drawer", "edit_menu", "dots_menu", "log_sheet", "after_back"]})


def scenario_p1editor():
    make_test_projects()
    launch("com.inanib.aster")
    time.sleep(3.6); markd("home2")
    tap(104, 156, 2.0); markd("editor2")
    tap(21, 25, 1.6); markd("drawer2")
    tap(390, 450, 1.2)
    tap(390, 25, 1.4); markd("dots2")
    tap_text("日志", 1.4, fallback=(300, 380)); markd("log2")
    adb_shell("input keyevent 4")
    time.sleep(1.2); markd("back2")
    adb_shell("input keyevent 4")
    time.sleep(1.2); markd("backhome")
    adb_shell("rm -rf /sdcard/AsterIDE/projects/P1VerifyA /sdcard/AsterIDE/projects/P1VerifyB")
    print("cleanup done")

SCENARIOS.update({"p1editor": scenario_p1editor})
FRAME_MARKS.update({"p1editor": ["home2","editor2","drawer2","dots2","log2","back2","backhome"]})


def scenario_p1drawer():
    make_test_projects()
    launch("com.inanib.aster")
    time.sleep(3.6)
    tap(104, 156, 2.0); markd("ed")
    tap(21, 25, 2.0); markd("dr_tap")
    swipe(2, 450, 300, 450, 1.6); markd("dr_swipe")
    adb_shell("rm -rf /sdcard/AsterIDE/projects/P1VerifyA /sdcard/AsterIDE/projects/P1VerifyB")
    print("cleanup done")

SCENARIOS.update({"p1drawer": scenario_p1drawer})
FRAME_MARKS.update({"p1drawer": ["ed","dr_tap","dr_swipe"]})

def scenario_homefix():
    # 主页视觉修正对照：只截主页（浅色），自建测试项目凑网格，结束清理。
    make_test_projects()
    launch("com.inanib.aster")
    time.sleep(3.6); markd("homefix")
    time.sleep(1.0); markd("homefix2")
    adb_shell("rm -rf /sdcard/AsterIDE/projects/P1VerifyA /sdcard/AsterIDE/projects/P1VerifyB")
    print("cleanup done")

SCENARIOS.update({"homefix": scenario_homefix})
FRAME_MARKS.update({"homefix": ["homefix", "homefix2"]})

if __name__ == "__main__":
    main()
