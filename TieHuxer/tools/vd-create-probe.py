#!/usr/bin/env python3
# Create-page content-render probe: bounds dump + pixel evidence
# (red-button pixels, non-background pixels in form area).
import importlib.util, os, sys, time
HERE = os.path.dirname(os.path.abspath(__file__))
spec = importlib.util.spec_from_file_location(
    "vd_verify", os.path.join(HERE, "vd-verify.py"))
vd = importlib.util.module_from_spec(spec)
spec.loader.exec_module(vd)

def stats(name):
    png = os.path.join(vd.OUT, name + ".png")
    if not vd.extract_frame(name, png):
        print("STATS", name, "no frame"); return
    import subprocess
    raw = subprocess.run(["ffmpeg","-v","error","-i",png,"-vf",
        "format=rgb24","-f","rawvideo","-"],capture_output=True).stdout
    W,H = 1080,2400
    red=0; form_nonbg={}
    # background sample at form corner (30,600)
    def px(x,y):
        i=(y*W+x)*3; return raw[i],raw[i+1],raw[i+2]
    bg = px(30,600)
    for y in range(0,H,2):
        for x in range(0,W,2):
            r,g,b = px(x,y)
            if r>200 and g<80 and b<80: red+=1
    for label,(y0,y1) in {"type_row":(380,510),"fields":(510,1400),
                          "button":(1400,1550)}.items():
        n=0
        for y in range(y0,y1,2):
            for x in range(0,W,2):
                r,g,b = px(x,y)
                if abs(r-bg[0])+abs(g-bg[1])+abs(b-bg[2])>60: n+=1
        form_nonbg[label]=n
    print("STATS",name,"bg",bg,"red_px_sampled",red,"nonbg",form_nonbg,
          flush=True)
    jpg=os.path.join(vd.OUT,name+".jpg")
    vd.sh("ffmpeg","-v","error","-y","-i",png,"-vf","scale=270:-1",
          "-q:v","6",jpg)
    print("JPG",jpg,os.path.getsize(jpg),flush=True)

def scenario():
    vd.sh("adb","push",os.path.expanduser(
        "~/phone-verify-inbox/scrcpy-server.jar"),
        "/data/local/tmp/scrcpy-server.jar")
    vd.launch("com.inanib.aster")
    time.sleep(3.6)
    vd.mark("cp_home"); vd.dump_texts("cp_home")
    vd.tap(351,838,1.4); vd.mark("cp_sheet"); vd.dump_texts("cp_sheet")
    vd.tap_text("创建工程",1.8,fallback=(205,664))
    vd.mark("cp_create"); vd.dump_texts("cp_create")
    time.sleep(1.0); vd.mark("cp_create2")
    stats("cp_create"); stats("cp_create2")
    # does the type row respond (content present but unpainted)?
    vd.tap_text("工程类型",1.4,fallback=(250,169))
    vd.mark("cp_type"); vd.dump_texts("cp_type"); stats("cp_type")
    vd.tap(380,600,1.0)
    vd.tap(30,22,1.2)

vd.SCENARIOS["createprobe"]=scenario
vd.FRAME_MARKS["createprobe"]=[]
if __name__=="__main__":
    sys.argv=[sys.argv[0],"createprobe"]
    # jar must exist before main() starts server: push first here is
    # too late, so scenario pushes and main is monkeypatched below.
    vd.sh("adb","push",os.path.expanduser(
        "~/phone-verify-inbox/scrcpy-server.jar"),
        "/data/local/tmp/scrcpy-server.jar")
    vd.main()
