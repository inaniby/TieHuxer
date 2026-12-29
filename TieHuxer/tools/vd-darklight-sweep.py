#!/usr/bin/env python3
# Dark+light pixel sweep: every page/dialog, frame pixel evidence
# (non-background ratio + red pixels), not just bounds. Theme is
# switched through the app's own 软件主题 sheet each pass and
# restored to light at the end. Self-created project only.
import importlib.util, os, subprocess, sys, time
HERE = os.path.dirname(os.path.abspath(__file__))
spec = importlib.util.spec_from_file_location(
    "vd_verify", os.path.join(HERE, "vd-verify.py"))
vd = importlib.util.module_from_spec(spec)
spec.loader.exec_module(vd)
W, H = 1080, 2400

def stats(name):
    png = os.path.join(vd.OUT, name + ".png")
    if not vd.extract_frame(name, png):
        print("PIX", name, "NO_FRAME", flush=True); return
    raw = subprocess.run(["ffmpeg","-v","error","-i",png,"-vf",
        "format=rgb24","-f","rawvideo","-"],capture_output=True).stdout
    def px(x,y):
        i=(y*W+x)*3; return raw[i],raw[i+1],raw[i+2]
    bg = px(5,1200)
    red=nonbg=total=0
    for y in range(0,H,3):
        for x in range(0,W,3):
            r,g,b = px(x,y); total+=1
            if r>200 and g<80 and b<80: red+=1
            if abs(r-bg[0])+abs(g-bg[1])+abs(b-bg[2])>60: nonbg+=1
    print("PIX",name,"bg",bg,"nonbg_pct",round(100*nonbg/total,2),
          "red",red,flush=True)
    jpg=os.path.join(vd.OUT,name+".jpg")
    vd.sh("ffmpeg","-v","error","-y","-i",png,"-vf","scale=270:-1",
          "-q:v","6",jpg)

def markd(name):
    vd.mark(name); stats(name)

def back(w=1.2):
    vd.adb_shell(f"input -d {vd.display_id} keyevent 4"); time.sleep(w)

def set_theme(dark):
    # 夜间模式 switch toggles; caller must ensure current state.
    vd.tap(173,866,1.6)              # 设置
    vd.tap_text("夜间模式",1.6,fallback=(360,205))
    vd.tap(30,22,1.4)                # back home

def make_project():
    base="/sdcard/AsterIDE/projects/DLProbeA"
    vd.adb_shell(f"rm -rf {base}")
    vd.adb_shell(f"mkdir -p {base}/源代码 {base}/绳包")
    vd.adb_shell(f"printf 'name=DLProbeA\\ntemplate=tieapp_new_default\\n"
                 f"app_name=DLProbeA\\npackage_name=dlprobe.a\\n' "
                 f"> {base}/project.meta")
    vd.adb_shell(f"printf '类 启动窗口 : 窗口\\n    事件 启动窗口:创建完毕()\\n"
                 f"        弹出提示([[你好，结绳！]])\\n    结束 事件\\n结束 类\\n' "
                 f"> {base}/源代码/初始代码.t")

def one_pass(tag):
    markd(tag+"_home")
    vd.tap(351,838,1.4); markd(tag+"_sheet")
    vd.tap_text("创建工程",1.8,fallback=(205,664)); markd(tag+"_create")
    vd.tap_text("工程类型",1.4,fallback=(250,169))
    # spinner is right part of the row
    vd.tap(250,169,1.4); markd(tag+"_type_dropdown")
    vd.tap(380,600,1.0)
    vd.tap_text("选择模板",1.6,fallback=(360,250)); markd(tag+"_templates")
    back(1.2); vd.tap(30,22,1.4)
    vd.tap(28,866,1.6); markd(tag+"_center_menu")
    vd.tap(25,886,1.2)
    vd.tap(173,866,1.6); markd(tag+"_settings")
    vd.tap(30,22,1.4)
    vd.tap(76,866,1.6); markd(tag+"_docs"); vd.tap(30,22,1.2)
    vd.tap(125,866,1.6); markd(tag+"_plugins"); vd.tap(30,22,1.2)
    pos=vd.find_text(vd.ui_dump(),"DLProbeA") or (104,156)
    vd.tap(pos[0],pos[1],2.2); markd(tag+"_editor")
    vd.tap(21,25,1.6); markd(tag+"_drawer")
    vd.tap(390,450,1.2)
    vd.tap(390,25,1.4); markd(tag+"_dots_menu")
    vd.tap(390,450,1.0)
    back(1.4)

def scenario():
    make_project()
    vd.launch("com.inanib.aster"); time.sleep(3.6)
    set_theme(False); one_pass("light")
    set_theme(True); one_pass("dark")
    set_theme(False)
    vd.adb_shell("rm -rf /sdcard/AsterIDE/projects/DLProbeA")
    print("cleanup done",flush=True)

vd.SCENARIOS["darklight"]=scenario
vd.FRAME_MARKS["darklight"]=[]
if __name__=="__main__":
    sys.argv=[sys.argv[0],"darklight"]
    vd.sh("adb","push",os.path.expanduser(
        "~/phone-verify-inbox/scrcpy-server.jar"),
        "/data/local/tmp/scrcpy-server.jar")
    vd.main()
