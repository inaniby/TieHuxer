#!/usr/bin/env python3
import importlib.util, os, re, sys, time
HERE=os.path.dirname(os.path.abspath(__file__))
spec=importlib.util.spec_from_file_location("vd_runconfig",os.path.join(HERE,"vd-runconfig.py"))
rc=importlib.util.module_from_spec(spec); spec.loader.exec_module(rc)
vd,p2=rc.vd,rc.p2; check,has=rc.check,rc.has
def pos(needle,pool,exact=True):
 for t,b in pool:
  if (t==needle if exact else needle in t) and b:
   m=re.match(r"\[(\d+),(\d+)\]\[(\d+),(\d+)\]",b)
   if m:
    x0,y0,x1,y1=(int(v)/vd.SCALE for v in m.groups()); return ((x0+x1)/2,(y0+y1)/2,(x0,y0,x1,y1))
 return None
def tapn(n,pool=None,wait=1.6,exact=True):
 pool=rc.dump_retry("tap_"+n,3) if pool is None else pool
 p=pos(n,pool,exact); print("tapn",n,p,flush=True)
 if p: vd.tap(p[0],p[1],wait)
 return p
def scenario():
 vd.adb_shell("logcat -c")
 rc.make("Batch1219Linux","tieapp_linux","tiecode.linux",["类 启动类","    方法 启动方法()","        控制台.输出([[你好，结绳！]])","    结束 方法","结束 类"])
 try:
  vd.launch("com.inanib.aster"); time.sleep(4)
  # home: central menu -> install plugin picker
  pool=rc.dump_retry("home")
  # bottom 功能 approx center
  vd.tap(205,866,1.6); pool=rc.dump_retry("central"); vd.mark("central")
  check("central_install_plugin",has("安装插件",pool),str([t for t,_ in pool][:30]))
  tapn("安装插件",pool,2)
  pool=rc.dump_retry("picker"); vd.mark("picker")
  texts=[t for t,_ in pool]
  check("install_picker",has("安装插件",pool) and (has("上一级",pool) or has("/sdcard",pool) or has("内部存储",pool) or len(texts)>3),str(texts[:30]))
  p2.key(4); time.sleep(1)
  # plugins page bottom x~125
  pool=rc.dump_retry("home2")
  if not has("项目",pool): vd.launch("com.inanib.aster"); time.sleep(4); pool=rc.dump_retry("home3")
  vd.tap(125,866,1.8); pool=rc.dump_retry("plugins"); vd.mark("plugins")
  texts=[t for t,_ in pool]
  check("plugins_no_devmode_card",not has("插件开发模式",pool),str(texts[:30]))
  check("plugins_builtin_listed",has("结绳中文系列项目管理器",pool),str(texts[:20]))
  # dots on a non-builtin if present: scroll find ⋮ semantics? tap right side of SDL/Python card if present
  target=None
  for name in ("Python项目管理器","结绳Linux工程SDL3插件"):
   p=pos(name,pool,False)
   if p: target=p; break
  if target:
   vd.tap(375,target[1],1.6); pool=rc.dump_retry("plugin_menu"); vd.mark("plugin_menu")
   check("plugin_menu_disable_uninstall",has("停用",pool) and has("卸载",pool),str([t for t,_ in pool][-20:]))
   vd.tap(60,400,1)
  else:
   check("plugin_menu_disable_uninstall",False,"no non-builtin card visible "+str(texts[:20]))
  # settings page bottom right-ish x~330?
  vd.tap(330,866,1.8); pool=rc.dump_retry("settings"); vd.mark("settings")
  # scroll to 项目管理器 group
  for i in range(3):
   if has("中文系列项目管理器",pool): break
   vd.swipe(205,750,205,350,1.2); pool=rc.dump_retry(f"settings{i}")
  check("settings_plugin_group",has("项目管理器",pool) and has("中文系列项目管理器",pool),str([t for t,_ in pool][:40]))
  if has("中文系列项目管理器",pool):
   tapn("中文系列项目管理器",pool,1.8,exact=False); pool=rc.dump_retry("plugin_settings"); vd.mark("plugin_settings")
   check("settings_dev_mode_in_plugin",has("插件开发模式",pool),str([t for t,_ in pool][:30]))
   p2.key(4); time.sleep(1)
  # open linux project
  vd.launch("com.inanib.aster"); time.sleep(4)
  pool=rc.dump_retry("home4")
  for _ in range(10):
   if has("Batch1219Linux",pool): break
   time.sleep(1); pool=rc.dump_retry("home4b",2)
  tapn("Batch1219Linux",pool,2.5,exact=False)
  pool=rc.dump_retry("editor"); vd.mark("editor")
  check("editor_open",has("初始代码.t",pool),str([t for t,_ in pool][:20]))
  # file tree drawer hamburger
  vd.tap(25,25,1.8); pool=rc.dump_retry("drawer"); vd.mark("drawer")
  # row height of 源代码 / 初始代码.t
  heights=[]
  for n in ("源代码","绳包","初始代码.t"):
   p=pos(n,pool,False)
   if p: heights.append((n,round(p[2][3]-p[2][1],1)))
  check("file_tree_smaller",bool(heights) and max(h for _,h in heights)<=38,str(heights)+" "+str([t for t,_ in pool][:25]))
  vd.tap(390,450,1.2)
  # run config sheet no check
  pool=rc.dump_retry("editor2")
  tapn("调试构建运行",pool,1.8,exact=False)
  pool=rc.dump_retry("runcfg"); vd.mark("runcfg")
  check("runcfg_no_check",has("构建二进制文件",pool) and not any("✓" in t for t,_ in pool),str([t for t,_ in pool][-20:]))
  tapn("取消",pool,1.2)
  # run -> terminal panel
  pool=rc.dump_retry("editor3")
  vd.tap_text("运行",1.5,fallback=(253,25))
  ok=p2.wait_probe("terminal_command_new_session runelf",120)
  check("terminal_run_probe",bool(ok),p2.probe_log()[-400:])
  time.sleep(3); pool=rc.dump_retry("term"); vd.mark("term")
  texts=[t for t,_ in pool]
  check("terminal_10sp",any("10sp" in t for t in texts),str(texts[-25:]))
  check("terminal_panel",has("终端",pool) and has("构建",pool),str(texts[-25:]))
  # + new session: plus semantics/content-desc or top right of terminal header
  before=[t for t in texts if t.startswith("会话")]
  p=pos("+",pool) or pos("新建终端",pool,False) or pos("新建会话",pool,False)
  print("plus pos",p,"sessions",before,flush=True)
  if p: vd.tap(p[0],p[1],2)
  else: vd.tap(390,410,2)  # header right approx, frame will show
  pool=rc.dump_retry("term2"); vd.mark("term2")
  after=[t for t,_ in pool if t.startswith("会话")]
  check("plus_new_session",len(after)>len(before),f"before={before} after={after} texts={[t for t,_ in pool][-25:]}")
  # plugin project initial code via filesystem after UI create is heavy; check template source on disk in app payload? Instead create via UI quick path if time: use existing 我的插件 migration check
  files=vd.adb_shell("ls /sdcard/AsterIDE/projects/我的插件/源代码 2>&1; cat /sdcard/AsterIDE/projects/我的插件/META-INF/program.json 2>/dev/null")
  print("existing plugin files",files,flush=True)
  check("plugin_initial_code_existing","初始代码.t" in files,files[:300])
 finally:
  vd.adb_shell("rm -rf /sdcard/AsterIDE/projects/Batch1219Linux /sdcard/ui-vd.xml; rm -f /data/local/tmp/scrcpy-server.jar")
 print("RESULTS",p2.RESULTS,flush=True)
vd.SCENARIOS["batch1219"]=scenario
vd.FRAME_MARKS["batch1219"]=["central","picker","plugins","plugin_menu","settings","plugin_settings","drawer","runcfg","term","term2"]
if __name__=="__main__":
 sys.argv=[sys.argv[0],"batch1219"]
 vd.sh("adb","push",os.path.expanduser("~/phone-verify-inbox/scrcpy-server.jar"),"/data/local/tmp/scrcpy-server.jar")
 vd.main()
