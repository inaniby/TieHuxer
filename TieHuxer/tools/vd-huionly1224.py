#!/usr/bin/env python3
# HUI segment only rerun (fix round): reference/materialize/--hui.
import importlib.util
import os
import time

HERE = os.path.dirname(os.path.abspath(__file__))
spec = importlib.util.spec_from_file_location(
    "vd_newpkg1224", os.path.join(HERE, "vd-newpkg1224.py"))
m = importlib.util.module_from_spec(spec)
spec.loader.exec_module(m)
d, b, vd = m.d, m.b, m.vd


def scenario():
    b.try_screencap()
    if not b._screencap_ok:
        b.start_feeder()
        time.sleep(2.0)
    m.sh("am force-stop com.inanib.aster")
    b.launch_home()
    m.hui_segment()
    failed = [k for k, v in d.ITEMS.items() if not v]
    print(f"HUIONLY1224_DONE items={len(d.ITEMS)} failed={failed}",
          flush=True)
    return 1 if failed else 0


if __name__ == "__main__":
    import sys
    vd.SCENARIOS["huionly1224"] = scenario
    vd.FRAME_MARKS["huionly1224"] = []
    sys.argv = [sys.argv[0], "huionly1224"]
    vd.sh("adb", "push", os.path.expanduser(
        "~/phone-verify-inbox/scrcpy-server.jar"),
        "/data/local/tmp/scrcpy-server.jar")
    vd.main()
