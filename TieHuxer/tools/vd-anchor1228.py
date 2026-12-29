#!/usr/bin/env python3
"""Component-plugin device judge (2026-12-27), written fresh.

Runs on the phone under Termux python3. Drives TieHuxer on a
virtual display through adb (127.0.0.1:5555): uiautomator dumps
for semantics, `input -d` for taps, screencap for pixel checks.
Each subcommand is one judge step; the host driver sequences
them inside the device-judge lock and records PASS/FAIL.
"""
import json
import os
import re
import struct
import subprocess
import sys
import time
import xml.etree.ElementTree as ET
import zlib

STATE = os.path.expanduser("~/anchor1228-state.json")
BUNDLE = os.path.expanduser("~/anchor1228")
PKG = "com.inanib.aster"
W, H = 1080, 2400


def sh(*args, timeout=60):
    r = subprocess.run(args, capture_output=True, text=True,
                       timeout=timeout)
    return r.returncode, (r.stdout or "") + (r.stderr or "")


def adb(*args, timeout=60):
    return sh("adb", "-s", "127.0.0.1:5555", *args, timeout=timeout)


def ash(cmd, timeout=60):
    return adb("shell", cmd, timeout=timeout)


def load_state():
    try:
        with open(STATE) as f:
            return json.load(f)
    except Exception:
        return {}


def save_state(st):
    with open(STATE, "w") as f:
        json.dump(st, f)


def display_id():
    return load_state().get("display")


# ---------- CSC semantic bridge ----------
BRIDGE = "/storage/emulated/0/AsterIDE/.csc-bridge"
_seq = [0]

def csc(cmd, args=None, timeout=20):
    _seq[0] += 1
    rid = f"anchor1228-{os.getpid()}-{_seq[0]}"
    os.makedirs(BRIDGE, exist_ok=True)
    req = os.path.join(BRIDGE, f"req-{rid}.json")
    resp = os.path.join(BRIDGE, f"resp-{rid}.json")
    with open(req + ".tmp", "w") as f:
        json.dump({"id": rid, "cmd": cmd, "args": args or {}}, f)
    os.rename(req + ".tmp", req)
    end = time.time() + timeout
    while time.time() < end:
        if os.path.exists(resp):
            try:
                with open(resp) as f:
                    data = json.load(f)
                os.remove(resp)
                return data
            except Exception:
                time.sleep(0.1)
        time.sleep(0.1)
    return {"ok": False, "error": {"code": "timeout", "message": cmd}}

def dump():
    data = csc("screen.snapshot")
    if not data.get("ok"):
        print("SNAPSHOT_FAIL", data.get("error"))
        return []
    nodes = []
    counts = {}
    for n in data["result"]["nodes"]:
        label = n.get("label", "")
        idx = counts.get(label, 0)
        counts[label] = idx + 1
        b = n.get("bounds", [0, 0, 0, 0])
        nodes.append({
            "text": label, "desc": label, "label": label,
            "value": n.get("value", ""), "placeholder": n.get("placeholder", ""),
            "role": n.get("role", ""), "actions": n.get("actions", []),
            "offscreen": n.get("offscreen", False),
            "enabled": n.get("enabled", True),
            "identifier": n.get("identifier", ""),
            "bounds": tuple(b), "cx": b[0] + b[2] / 2, "cy": b[1] + b[3] / 2,
            "class": n.get("role", ""), "_idx": idx,
        })
    return nodes

def labels(nodes):
    return [n["label"] for n in nodes if n["label"]]

def find(nodes, text, exact=False):
    return [n for n in nodes if n["label"] and
            ((n["label"] == text) if exact else (text in n["label"]))]

def tap_xy(x, y):
    did = display_id()
    ash(f"input -d {did} tap {int(x)} {int(y)}")
    time.sleep(0.8)

def tap_node(n):
    if n.get("offscreen") and "showOnScreen" in n["actions"]:
        csc("screen.action", {"label": n["label"], "index": n["_idx"],
                              "action": "showOnScreen"})
        time.sleep(0.8)
        fresh = [m for m in dump() if m["label"] == n["label"]]
        if fresh:
            n = fresh[min(n["_idx"], len(fresh) - 1)]
    if "activate" in n["actions"]:
        data = csc("screen.action", {"label": n["label"],
                                     "index": n["_idx"],
                                     "action": "activate"})
        print("ACTIVATE", n["label"], data.get("ok"),
              "" if data.get("ok") else data.get("error"))
        time.sleep(0.8)
        return bool(data.get("ok"))
    # fallback: physical tap at dp bounds scaled by density 420/160
    scale = 420 / 160
    tap_xy(n["cx"] * scale, n["cy"] * scale)
    return True

def swipe_up():
    time.sleep(0.3)

def swipe_down():
    time.sleep(0.3)

def scroll_top():
    pass

def wait_text(text, timeout=30, exact=False):
    end = time.time() + timeout
    while time.time() < end:
        nodes = dump()
        hits = find(nodes, text, exact)
        if hits:
            act = [h for h in hits if "activate" in h["actions"]]
            return (act[0] if act else hits[0]), nodes
        time.sleep(1.0)
    return None, dump()

def scroll_find(text, swipes=8, exact=False):
    # Semantic frame includes offscreen nodes; one snapshot is
    # enough, retry briefly for async composition.
    for _ in range(6):
        nodes = dump()
        hits = find(nodes, text, exact)
        if hits:
            act = [h for h in hits if "activate" in h["actions"]]
            return (act[0] if act else hits[0]), nodes
        time.sleep(1.0)
    return None, dump()

def tap_text(text, timeout=30, exact=False, scroll=False):
    if scroll:
        node, nodes = scroll_find(text, exact=exact)
    else:
        node, nodes = wait_text(text, timeout, exact)
    if node is None:
        print(f"NOT_FOUND {text!r} labels={labels(nodes)[:80]}")
        return False
    return tap_node(node)

def key(code):
    did = display_id()
    ash(f"input -d {did} keyevent {code}")
    time.sleep(0.8)

def type_text(s):
    did = display_id()
    ash(f"input -d {did} text {s}")
    time.sleep(0.8)

def set_field(node, value):
    if not node["identifier"] and not node["label"]:
        scale = 420 / 160
        tap_xy(node["cx"] * scale, node["cy"] * scale)
        time.sleep(1)
        did = display_id()
        ash(f"input -d {did} keycombination 113 29")
        time.sleep(0.5)
        type_text(value)
        print("SETTEXT_PHYSICAL", repr(value))
        return True
    sel = {"identifier": node["identifier"]} if node["identifier"] \
        else {"label": node["label"], "index": node["_idx"]}
    sel.update({"action": "setText", "value": value})
    data = csc("screen.action", sel)
    print("SETTEXT", node["label"], repr(value), data.get("ok"),
          "" if data.get("ok") else data.get("error"))
    time.sleep(0.8)
    return bool(data.get("ok"))

def screenshot(name):
    path = f"/sdcard/{name}.png"
    vd_cmd("shot " + path)
    time.sleep(1.5)
    return path

def amber_count(path):
    """Count pixels near #F9A825 in a PNG (stdlib decoder)."""
    rc, out = sh("cat", path) if False else (0, "")
    with open(path.replace("/sdcard/", "/storage/emulated/0/"), "rb") as f:
        data = f.read()
    pos = 8
    idat = b""
    width = height = bitdepth = colortype = None
    while pos < len(data):
        ln = struct.unpack(">I", data[pos:pos + 4])[0]
        typ = data[pos + 4:pos + 8]
        chunk = data[pos + 8:pos + 8 + ln]
        if typ == b"IHDR":
            width, height, bitdepth, colortype = struct.unpack(
                ">IIBB", chunk[:10])
        elif typ == b"IDAT":
            idat += chunk
        pos += 12 + ln
    raw = zlib.decompress(idat)
    ch = {0: 1, 2: 3, 3: 1, 4: 2, 6: 4}[colortype]
    stride = width * ch
    prev = bytearray(stride)
    count = 0
    p = 0
    for _y in range(height):
        filt = raw[p]
        p += 1
        line = bytearray(raw[p:p + stride])
        p += stride
        if filt == 1:
            for i in range(ch, stride):
                line[i] = (line[i] + line[i - ch]) & 0xFF
        elif filt == 2:
            for i in range(stride):
                line[i] = (line[i] + prev[i]) & 0xFF
        elif filt == 3:
            for i in range(stride):
                left = line[i - ch] if i >= ch else 0
                line[i] = (line[i] + ((left + prev[i]) >> 1)) & 0xFF
        elif filt == 4:
            for i in range(stride):
                a = line[i - ch] if i >= ch else 0
                b = prev[i]
                c = prev[i - ch] if i >= ch else 0
                pp = a + b - c
                pa, pb, pc = abs(pp - a), abs(pp - b), abs(pp - c)
                pr = a if (pa <= pb and pa <= pc) else (b if pb <= pc else c)
                line[i] = (line[i] + pr) & 0xFF
        prev = line
        for i in range(0, stride, ch):
            r, g, b = line[i], line[i + 1], line[i + 2]
            if abs(r - 249) < 28 and abs(g - 168) < 34 and abs(b - 37) < 40:
                count += 1
    return count


# ---------- steps ----------

def vd_cmd(cmd):
    import socket
    with socket.create_connection(("127.0.0.1", 18927), timeout=10) as sk:
        sk.sendall((cmd + "\n").encode())
        time.sleep(0.3)

def step_init():
    ash("cp /sdcard/anchor1228-vd.jar /data/local/tmp/anchor1228-vd.jar")
    ash("rm -f /data/local/tmp/anchor1228-vd.log")
    ash("nohup sh -c 'CLASSPATH=/data/local/tmp/anchor1228-vd.jar "
        "app_process / VdDaemon > /data/local/tmp/anchor1228-vd.log "
        "2>&1' >/dev/null 2>&1 &")
    did = None
    for _ in range(30):
        time.sleep(1)
        rc, out = ash("cat /data/local/tmp/anchor1228-vd.log")
        m = re.search(r"DISPLAY_ID=(\d+)", out)
        if m and "LISTENING" in out:
            did = int(m.group(1))
            break
    if did is None:
        rc, out = ash("cat /data/local/tmp/anchor1228-vd.log")
        print("FAIL no virtual display", out[:2000])
        return 1
    save_state({"display": did})
    print("DISPLAY_ID", did)
    vd_cmd(f"launch {PKG}/.MainActivity")
    time.sleep(4)
    rc, out = ash("cat /data/local/tmp/anchor1228-vd.log")
    print("VD_LOG_TAIL", out.strip()[-500:])
    node, nodes = wait_text("项目", 40)
    print("HOME", bool(node), labels(nodes)[:40])
    return 0 if node else 1


def step_labels():
    nodes = dump()
    for n in nodes:
        t = n["desc"] or n["text"] or n["identifier"]
        if t or "setText" in n["actions"]:
            print(t, n["bounds"], n["role"], n["actions"], repr(n["value"]), "off" if n["offscreen"] else "")
    return 0


def step_tap(text, scroll=False):
    return 0 if tap_text(text, scroll=scroll) else 1


def step_import(rmx, display_name):
    src = os.path.join(BUNDLE, "plugins", rmx)
    rc, out = sh("cp", src, "/storage/emulated/0/AsterIDE/import/" + rmx)
    print("COPY", rc, out[:200])
    if not tap_text("插件", exact=True):
        return 1
    time.sleep(1.5)
    if not tap_text("导入插件", scroll=True):
        return 1
    if not tap_text("导入 " + rmx, scroll=True):
        return 1
    if not tap_text("批准并安装", timeout=20):
        print("NO_APPROVE_CARD")
        return 1
    time.sleep(2)
    node, nodes = wait_text(display_name, 30)
    print("INSTALLED_CARD", bool(node))
    if not node:
        return 1
    # enable switch label: <DisplayName>启用
    en = find(nodes, "启用")
    en = [n for n in en if n["desc"].endswith("启用")]
    if en:
        tap_node(en[0])
        time.sleep(2)
    node, nodes = wait_text("已启用", 20)
    print("ENABLED", bool(node), labels(nodes)[:40])
    return 0 if node else 1


def step_create(name, template):
    if not tap_text("项目", exact=True):
        # may already be home; back out
        key(4)
    time.sleep(1)
    if not tap_text("点击创建项目", timeout=20):
        if not tap_text("创建工程", timeout=10):
            return 1
    node, nodes = wait_text("选择方式", 10)
    if node:
        tap_text("创建工程", exact=True)
        time.sleep(2)
    node, nodes = wait_text("工程名称", 20)
    print("CREATE_PAGE", bool(node), labels(nodes)[:60])
    if template:
        if tap_text("选择模板", timeout=10):
            if not tap_text(template, scroll=True):
                return 1
            time.sleep(1.5)
    # name field: EditText nodes; pick first empty-ish
    nodes = dump()
    fields = [n for n in nodes if "setText" in n["actions"]]
    print("FIELDS", [(f["label"], f["value"], f["placeholder"], f["bounds"]) for f in fields])
    if not fields:
        return 1
    if not set_field(fields[0], name):
        return 1
    time.sleep(1)
    if not tap_text("创建", exact=True, scroll=True):
        return 1
    time.sleep(3)
    node, nodes = wait_text("运行配置", 40)
    print("EDITOR", bool(node), labels(nodes)[:40])
    return 0 if node else 1


def step_open_project(name):
    if not tap_text("项目", exact=True):
        key(4)
        time.sleep(1)
    scroll_top()
    if not tap_text(name, scroll=True):
        return 1
    time.sleep(3)
    node, nodes = wait_text("运行配置", 40)
    print("EDITOR", bool(node), labels(nodes)[:40])
    return 0 if node else 1


def step_open_designer():
    if not tap_text("运行配置", exact=True):
        return 1
    time.sleep(1.5)
    if not tap_text("更新到设计器", scroll=True):
        return 1
    time.sleep(3)
    node, nodes = wait_text("设计布局", 40)
    print("DESIGNER", bool(node), labels(nodes)[:50])
    return 0 if node else 1


def step_palette(kind):
    if not tap_text("编辑", exact=True):
        return 1
    time.sleep(1.5)
    scroll_top()
    node, nodes = scroll_find("添加" + kind, swipes=12)
    print("PALETTE", kind, bool(node))
    if node:
        screenshot("anchor1228-palette")
    return 0 if node else 1


def step_palette_absent(kind):
    if not tap_text("编辑", exact=True):
        return 1
    time.sleep(1.5)
    scroll_top()
    node, nodes = scroll_find("添加" + kind, swipes=12)
    print("PALETTE_ABSENT", kind, node is None)
    return 0 if node is None else 1


def step_add(kind):
    node, nodes = scroll_find("添加" + kind, swipes=12)
    if not node:
        print("ADD_NOT_FOUND", kind)
        return 1
    tap_node(node)
    time.sleep(2)
    nodes = dump()
    print("ADDED_LABELS", labels(nodes)[:50])
    # close edit drawer if still open
    close = find(nodes, "关闭编辑抽屉", exact=True)
    if close:
        tap_node(close[0])
        time.sleep(1)
    path = screenshot("anchor1228-added")
    print("AMBER_ADDED", amber_count(path))
    return 0


def step_set_star(value):
    if not tap_text("属性", exact=True):
        return 1
    time.sleep(1.5)
    scroll_top()
    node, nodes = scroll_find("星数", swipes=10, exact=True)
    if not node:
        # property row desc may be display name with suffix
        node, nodes = scroll_find("星数", swipes=4)
    if not node:
        print("PROP_NOT_FOUND", labels(dump())[:60])
        return 1
    tap_node(node)
    time.sleep(1.5)
    nodes = dump()
    fields = [n for n in nodes if "setText" in n["actions"]]
    print("EDIT_FIELDS", [(f["label"], f["value"], f["bounds"]) for f in fields],
          labels(nodes)[:40])
    if not fields:
        return 1
    if not set_field(fields[-1], str(value)):
        return 1
    time.sleep(1)
    if not tap_text("确定", exact=True):
        return 1
    time.sleep(1.5)
    nodes = dump()
    close = find(nodes, "关闭属性抽屉", exact=True)
    if close:
        tap_node(close[0])
        time.sleep(1)
    path = screenshot("anchor1228-star")
    print("AMBER_STAR", amber_count(path))
    return 0


def step_save_back():
    tap_text("保存", exact=True, timeout=10)
    time.sleep(2)
    key(4)
    time.sleep(2)
    nodes = dump()
    print("AFTER_BACK", labels(nodes)[:50])
    # dirty prompt variants
    for t in ("保存并退出", "保存", "确定"):
        hits = find(nodes, t, exact=True)
        if hits and find(nodes, "设计布局"):
            tap_node(hits[0])
            time.sleep(2)
            break
    node, nodes = wait_text("运行配置", 30)
    print("BACK_EDITOR", bool(node))
    return 0 if node else 1


def step_disable(display_name):
    if not tap_text("插件", exact=True):
        # from editor: back to home first
        key(4)
        time.sleep(1.5)
        if not tap_text("插件", exact=True):
            return 1
    time.sleep(1.5)
    scroll_top()
    node, nodes = scroll_find("禁用", swipes=10)
    cands = [n for n in find(nodes, "禁用") if n["desc"].endswith("禁用")]
    print("DISABLE_CANDS", [c["desc"] for c in cands])
    target = None
    for c in cands:
        if display_name in c["desc"]:
            target = c
    if target is None and cands:
        target = cands[0]
    if target is None:
        return 1
    tap_node(target)
    time.sleep(2)
    node, nodes = wait_text("已禁用", 20)
    print("DISABLED", bool(node))
    return 0 if node else 1


def step_uninstall(display_name):
    if not tap_text("插件", exact=True):
        key(4)
        time.sleep(1.5)
        tap_text("插件", exact=True)
    time.sleep(1.5)
    scroll_top()
    node, nodes = scroll_find(display_name, swipes=10)
    if not node:
        print("UNINSTALL_CARD_NOT_FOUND", display_name)
        return 1
    # nearest 卸载 below the card title
    for attempt in range(6):
        nodes = dump()
        cards = find(nodes, display_name)
        btns = [n for n in find(nodes, "卸载", exact=True)]
        if cards and btns:
            below = [b for b in btns if b["cy"] > cards[0]["cy"]]
            if below:
                tap_node(min(below, key=lambda b: b["cy"]))
                break
        swipe_up()
    else:
        return 1
    time.sleep(1.5)
    if not tap_text("卸载并删数据", exact=True):
        return 1
    time.sleep(2)
    nodes = dump()
    gone = not find(nodes, display_name)
    print("UNINSTALLED", display_name, gone)
    return 0 if gone else 1


def step_probe_conflict():
    rc, out = ash("logcat -d -s TieHuxerProbe:I *:S", timeout=60)
    hits = [ln for ln in out.splitlines()
            if "designer_component_conflict" in ln]
    for h in hits[-10:]:
        print("CONFLICT_LOG", h.strip()[:300])
    return 0 if hits else 1


def step_clear_logcat():
    ash("logcat -c")
    return 0


def step_amber(name):
    path = screenshot(name)
    print("AMBER", name, amber_count(path))
    return 0


def step_main_check():
    rc, out = ash("dumpsys activity activities | grep -E "
                  "'topResumedActivity|ResumedActivity' | head -5")
    print("MAIN_ACT", out.strip()[:500])
    return 0


# ---------- anchor1228 steps ----------
import glob as _glob
import zipfile as _zip

PROJ_ROOT = "/storage/emulated/0/AsterIDE/Projects"

def proj_dir(name):
    return os.path.join(PROJ_ROOT, name)

def step_run_config(title):
    if not tap_text("运行配置", exact=True):
        return 1
    time.sleep(1.5)
    nodes = dump()
    print("RUN_CONFIGS", labels(nodes)[:40])
    if not tap_text(title, scroll=True):
        return 1
    time.sleep(2)
    print("RUN_STARTED", title, labels(dump())[:40])
    return 0

def step_wait_label(text, timeout=180):
    node, nodes = wait_text(text, int(timeout))
    print("WAIT_LABEL", text, bool(node), labels(nodes)[:40])
    return 0 if node else 1

def step_check_file(path, needle=""):
    try:
        with open(path, encoding="utf-8", errors="replace") as f:
            content = f.read()
    except Exception as e:
        print("CHECK_FILE_MISSING", path, e)
        return 1
    print("CHECK_FILE", path, repr(content[:300]))
    return 0 if needle in content else 1

def step_check_apk_asset(proj, asset, needle=""):
    apks = sorted(_glob.glob(os.path.join(proj_dir(proj),
        "build/outputs/generateApk/**/*.apk"), recursive=True),
        key=os.path.getmtime)
    print("APKS", apks)
    if not apks:
        return 1
    apk = apks[-1]
    with _zip.ZipFile(apk) as z:
        names = z.namelist()
        print("APK_ASSETS", [n for n in names if n.startswith("assets/")])
        if asset not in names:
            return 1
        content = z.read(asset).decode("utf-8", "replace")
    print("APK_ASSET_CONTENT", repr(content[:300]))
    return 0 if needle in content else 1

def step_apk_mtime(proj):
    apks = sorted(_glob.glob(os.path.join(proj_dir(proj),
        "build/outputs/generateApk/**/*.apk"), recursive=True),
        key=os.path.getmtime)
    for a in apks:
        print("APK", a, int(os.path.getmtime(a)), os.path.getsize(a))
    return 0

def step_swap_plugin(proj, src):
    # copy bundle plugin project files over a created plugin project
    import shutil
    base = os.path.join(BUNDLE, "plugins-src", src)
    dst = proj_dir(proj)
    for rel in ("META-INF/program.json", "源代码/初始代码.t"):
        target = os.path.join(dst, rel)
        os.makedirs(os.path.dirname(target), exist_ok=True)
        shutil.copy(os.path.join(base, rel), target)
        print("SWAPPED", rel)
    return 0

def step_set_field_label(label, value):
    nodes = dump()
    fields = [n for n in nodes if "setText" in n["actions"]]
    print("FIELDS", [(f["label"], f["value"], f["placeholder"]) for f in fields],
          labels(nodes)[:40])
    target = None
    for f in fields:
        if label in (f["label"] or "") or label in (f["placeholder"] or ""):
            target = f
    if target is None and fields:
        target = fields[-1]
    if target is None:
        return 1
    return 0 if set_field(target, value) else 1

def step_ls(path):
    rc, out = sh("ls", "-la", path)
    print(out[:3000])
    return rc


def main():
    if len(sys.argv) < 2:
        print(__doc__)
        return 2
    cmd = sys.argv[1]
    args = sys.argv[2:]
    fn = {
        "init": lambda: step_init(),
        "labels": lambda: step_labels(),
        "tap": lambda: step_tap(args[0], len(args) > 1),
        "import": lambda: step_import(args[0], args[1]),
        "create": lambda: step_create(args[0], args[1] if len(args) > 1 else ""),
        "open-project": lambda: step_open_project(args[0]),
        "open-designer": lambda: step_open_designer(),
        "palette": lambda: step_palette(args[0]),
        "palette-absent": lambda: step_palette_absent(args[0]),
        "add": lambda: step_add(args[0]),
        "set-star": lambda: step_set_star(args[0]),
        "save-back": lambda: step_save_back(),
        "disable": lambda: step_disable(args[0]),
        "uninstall": lambda: step_uninstall(args[0]),
        "probe-conflict": lambda: step_probe_conflict(),
        "clear-logcat": lambda: step_clear_logcat(),
        "amber": lambda: step_amber(args[0]),
        "main-check": lambda: step_main_check(),
        "back": lambda: (key(4), 0)[1],
        "run-config": lambda: step_run_config(args[0]),
        "wait-label": lambda: step_wait_label(args[0], args[1] if len(args) > 1 else 180),
        "check-file": lambda: step_check_file(args[0], args[1] if len(args) > 1 else ""),
        "check-apk-asset": lambda: step_check_apk_asset(args[0], args[1], args[2] if len(args) > 2 else ""),
        "apk-mtime": lambda: step_apk_mtime(args[0]),
        "swap-plugin": lambda: step_swap_plugin(args[0], args[1]),
        "set-field": lambda: step_set_field_label(args[0], args[1]),
        "ls": lambda: step_ls(args[0]),
    }.get(cmd)
    if fn is None:
        print("unknown", cmd)
        return 2
    return fn()


if __name__ == "__main__":
    sys.exit(main())
