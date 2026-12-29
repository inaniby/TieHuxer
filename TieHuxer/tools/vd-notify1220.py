#!/usr/bin/env python3
import importlib.util, os, time, sys
spec = importlib.util.spec_from_file_location(
    "batch", os.path.expanduser("~/vd-verify/vd-batch1220.py"))
B = importlib.util.module_from_spec(spec)
sys.modules["batch"] = B
spec.loader.exec_module(B)

def main():
    vd = B.vd
    B.create_projects()
    B.launch_home(force=True)
    pool = B.open_project("MDBatch1220")
    print("editor", B.has_text(pool, "初始代码.t"), flush=True)
    # open panel first
    vd.tap(390, 25, 1.0)
    pool = B.dump_valid("dots")
    print("tap panel", B.tap_text(pool, "面板"), flush=True)
    time.sleep(1.2)
    pool = B.dump_valid("panel")
    print("panel tabs", [t for t, b in pool if "页签" in t], flush=True)
    B.snap("notify_panel_open")
    # save via dots menu, snap fast
    vd.tap(390, 25, 1.0)
    pool = B.dump_valid("dots2")
    print("tap save", B.tap_text(pool, "保存"), flush=True)
    for i in range(8):
        time.sleep(0.35)
        B.snap(f"notify_save_{i}")
        pool = B.dump_valid(f"notify{i}")
        hits = [(t, b) for t, b in pool
                if any(k in t for k in ("保存成功", "已保存", "保存完成"))]
        print("NOTIFY_HITS", i, hits, flush=True)
        if hits:
            break
    print("NOTIFY_DONE", flush=True)

if __name__ == "__main__":
    try:
        main()
    finally:
        try:
            B.cleanup()
        except Exception as e:
            print("cleanup error", e, flush=True)
