#!/usr/bin/env python3
# Focused dark-mode create-page pixel probe with navigation dumps.
import importlib.util, os, subprocess, sys, time
HERE = os.path.dirname(os.path.abspath(__file__))
spec = importlib.util.spec_from_file_location(
    "vd_verify", os.path.join(HERE, "vd-verify.py"))
vd = importlib.util.module_from_spec(spec)
spec.loader.exec_module(vd)
W,H = 1080,2400

def stats(name):
    png=os.path.join(vd.OUT,name+".png")
    if not vd.extract_frame(name,png):
        print("PIX",name,"NO_FRAME",flush=True); return
    raw=subprocess.run(["ffmpeg","-v","error","-i",png,"-vf",
        "format=rgb24","-f","rawvideo","-"],capture_output=True).stdout
    def px(x,y):
        i=(y*W+x)*3; return raw[i],raw[i+1],raw[i+2]
    bg=px(30,600); red=nonbg=0
    for y in range(380,1600,2):
        for x in range(0,W,2):
            r,g,b=px(x,y)
            if r>200 and g<80 and b<80: red+=1
            if abs(r-bg[0])+abs(g-bg[1])+abs(b-bg[2])>60: nonbg+=1
    print("PIX",name,"form_bg",bg,"form_nonbg",nonbg,"red",red,flush=True)
    jpg=os.path.join(vd.OUT,name+".jpg")
    vd.sh("ffmpeg","-v","error","-y","-i",png,"-vf","scale=270:-1",
          "-q:v","6",jpg)
    print("JPG",jpg,os.path.getsize(jpg),flush=True)

def set_theme(label):
    # Theme entry is the 夜间模式 switch (软件主题 sheet has no
    # entry, UI-034); toggle it, caller verifies by frame bg.
    vd.tap_text("设置",1.6,fallback=(173,866)); vd.dump_texts("settings")
    vd.tap(360,238,1.6)  # switch pill, label tap does not toggle
    vd.tap(30,22,1.4); vd.dump_texts("home_after")

def scenario():
    vd.launch("com.inanib.aster"); time.sleep(3.6)
    vd.dump_texts("home")
    set_theme("默认暗色主题")
    vd.tap(351,838,1.4); vd.dump_texts("sheet")
    vd.tap_text("创建工程",1.8,fallback=(205,664))
    vd.mark("dark_create"); vd.dump_texts("dark_create")
    stats("dark_create")
    vd.tap(30,22,1.4)
    set_theme("默认亮色主题")
    vd.tap(351,838,1.4)
    vd.tap_text("创建工程",1.8,fallback=(205,664))
    vd.mark("light_create"); stats("light_create")
    vd.tap(30,22,1.2)
    vd.adb_shell("rm -rf /sdcard/AsterIDE/projects/DLProbeA")
    print("cleanup done",flush=True)

vd.SCENARIOS["darkcreate"]=scenario
vd.FRAME_MARKS["darkcreate"]=[]
if __name__=="__main__":
    sys.argv=[sys.argv[0],"darkcreate"]
    vd.sh("adb","push",os.path.expanduser(
        "~/phone-verify-inbox/scrcpy-server.jar"),
        "/data/local/tmp/scrcpy-server.jar")
    vd.main()
