#!/usr/bin/env python3
import importlib.util,os,re,sys,time
HERE=os.path.dirname(os.path.abspath(__file__))
spec=importlib.util.spec_from_file_location("vd_batch1219",os.path.join(HERE,"vd-batch1219.py"))
b=importlib.util.module_from_spec(spec); spec.loader.exec_module(b)
vd,p2,rc=b.vd,b.p2,b.rc; check,has=b.check,b.has
def scenario():
 rc.make("Batch1219Linux","tieapp_linux","tiecode.linux",["类 启动类","    方法 启动方法()","        控制台.输出([[你好，结绳！]])","    结束 方法","结束 类"])
 try:
  vd.launch("com.inanib.aster"); time.sleep(4)
  pool=rc.dump_retry("home")
  b.tapn("功能",pool,1.8); pool=rc.dump_retry("central"); vd.mark("central")
  check("central_install_plugin",has("安装插件",pool),str([t for t,_ in pool][:40]))
  b.tapn("安装插件",pool,2)
  pool=[]
  for _ in range(15):
   pool=rc.dump_retry("picker",2)
   if has("安装插件",pool) and not has("运行配置",pool): break
   time.sleep(1)
  vd.mark("picker")
  check("install_picker",has("安装插件",pool) and len(pool)>3,str([t for t,_ in pool][:40]))
  p2.key(4); time.sleep(1)
  pool=rc.dump_retry("home2")
  if not has("功能",pool): vd.launch("com.inanib.aster"); time.sleep(4); pool=rc.dump_retry("home3")
  b.tapn("插件",pool,1.8); pool=rc.dump_retry("plugins"); vd.mark("plugins")
  check("plugin_disable_uninstall",has("卸载",pool) and any("禁用" in t for t,_ in pool),str([t for t,_ in pool][:30]))
  check("plugins_no_devmode",not has("插件开发模式",pool),"")
  p2.key(4); time.sleep(1); pool=rc.dump_retry("home4")
  if not has("设置",pool): vd.launch("com.inanib.aster"); time.sleep(4); pool=rc.dump_retry("home5")
  b.tapn("设置",pool,1.8); pool=rc.dump_retry("settings")
  for i in range(4):
   if has("中文系列项目管理器",pool): break
   vd.swipe(205,750,205,350,1.2); pool=rc.dump_retry(f"settings{i}")
  vd.mark("settings")
  check("settings_plugin_group",has("项目管理器",pool) and has("中文系列项目管理器",pool),str([t for t,_ in pool][:40]))
  if has("中文系列项目管理器",pool):
   b.tapn("中文系列项目管理器",pool,1.8,exact=False)
   pool=[]
   for _ in range(15):
    pool=rc.dump_retry("psettings",2)
    if has("插件开发模式",pool): break
    time.sleep(1)
   vd.mark("psettings")
   check("settings_dev_mode",has("插件开发模式",pool),str([t for t,_ in pool][:30]))
  # open plugin project -> migration to 初始代码.t
  vd.launch("com.inanib.aster"); time.sleep(4); pool=rc.dump_retry("home6")
  b.tapn("我的插件",pool,2.5,exact=False); pool=rc.dump_retry("plugin_editor"); vd.mark("plugin_editor")
  files=vd.adb_shell("ls /sdcard/AsterIDE/projects/我的插件/源代码; cat /sdcard/AsterIDE/projects/我的插件/META-INF/program.json")
  check("plugin_initial_code","初始代码.t" in files,files[:300])
  check("plugin_editor_initial",has("初始代码.t",pool),str([t for t,_ in pool][:15]))
  # linux terminal + new session + 10sp frame
  vd.launch("com.inanib.aster"); time.sleep(4); pool=rc.dump_retry("home7")
  b.tapn("Batch1219Linux",pool,2.5,exact=False); pool=rc.dump_retry("editor")
  vd.tap_text("运行",1.5,fallback=(253,25)); time.sleep(8)
  pool=rc.dump_retry("term"); vd.mark("term")
  texts=[t for t,_ in pool]; print("term texts",texts,flush=True)
  before=[t for t in texts if t.startswith("会话")]
  p=b.pos("新建终端",pool,False); print("newterm pos",p,flush=True)
  if p: vd.tap(p[0],p[1],2)
  pool=rc.dump_retry("term2"); vd.mark("term2")
  after=[t for t,_ in pool if t.startswith("会话")]
  check("plus_new_session",len(after)>len(before),f"{before}->{after}")
  check("terminal_panel_tabs",has("终端",pool) and has("构建",pool),"")
 finally:
  vd.adb_shell("rm -rf /sdcard/AsterIDE/projects/Batch1219Linux /sdcard/ui-vd.xml")
 print("RESULTS",p2.RESULTS,flush=True)
vd.SCENARIOS["batch1219b"]=scenario
vd.FRAME_MARKS["batch1219b"]=["central","picker","plugins","settings","psettings","plugin_editor","term","term2"]
if __name__=="__main__":
 sys.argv=[sys.argv[0],"batch1219b"]
 vd.sh("adb","push",os.path.expanduser("~/phone-verify-inbox/scrcpy-server.jar"),"/data/local/tmp/scrcpy-server.jar")
 vd.main()
