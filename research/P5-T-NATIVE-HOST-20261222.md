# P5 .t 原生插件宿主侧接线（2026-12-22）

宿主线实施完成：插件工程新增 .t 原生形态、SDK .t 示例、主机
checks、双包重建、真机判定脚本备好（未运行，等父任务包锁）。
载荷编译器 28d0c73 不动（REUSE_PAYLOAD 复用已暂存载荷）；
编译器线接口按约定接线，载荷尚不支持新 flags 时构建
fail-closed 具名失败，不假成功、不回退 C。

## 现有形态实证（改前盘点）

- 插件工程类型 `tiehuxer.plugin`（结绳插件工程）由内置管理器
  声明（plugin_builtin.cpp）：模板 `tieapp_plugin`、创建字段
  project_name/plugin_id/plugin_name/author、运行配置
  调试运行（plugin_dev）/打包插件（plugin_pack）、
  build_target=plugin_rmx。模板选择 UI 按声明通用渲染。
- 物化在 project_store.cpp（源代码/初始代码.t + META-INF/
  program.json + README + project.meta），打包/调试安装在
  plugin_project.cpp（PackPluginProject 收集工程树排除
  build/.git/.cache/绳包/project.meta/project.json →
  generateTiePlugins/undefined/<工程名>.rmx + 旧位置副本 →
  InspectPackage 校验；InstallPluginProjectDev 批准清单
  services→安装→启用→同步 dev main.t 热重载）。
- 原生档清单校验（plugin_manifest.cpp）：engine=native 须
  target=android-arm64-v8a、page_size 4k/16k/any、main 默认
  plugin.so；扩展点 (point,class) 须唯一。安装/启用/worker
  执行链与 C 示例（plugin-sdk/native/example.native-hello）
  已通，PUBLIC-API §7 原生档章节在案。
- 载荷 aster 在 nativeLibraryDir/libaster.so，基本库解包在
  <data>/compiler/stdlib-t-linux（Linux 基本库十文件）；
  ensurePayload 缓存命中快速返回。

## 改动清单

宿主核心：

- `TieHuxer/src/core/plugin_builtin.cpp`：插件工程类型模板
  新增 `tieapp_plugin_native`（原生插件模板（.t））。
- `TieHuxer/src/core/project_store.cpp`：原生模板物化——
  清单 engine:"native"、main:"plugin.so"、
  target/page_size/execution_modes、services
  project/progress/diagnostics、扩展 class=原生插件；
  入口为契约模板示例（类 原生插件、标识/调用、
  原生宿主.调用 project.info+progress、@导出 兜底注释）；
  原生 README。TemplateEntryFile/ProjectTypeForTemplate/
  CreateProject 认新模板 id。
- `TieHuxer/src/core/plugin_project.{h,cpp}`：
  - `NativePluginBuildConfig{aster_exe, rope_dir, runner}`
    （runner 为测试缝，缺省 fork/exec 捕获输出）；
    `NativePluginBuildArgv` 纯组装：
    `aster build-t --so --soname plugin.so --native-plugin
    <id> --rope <基本库目录> <源代码/*.t...> -o <staging>/plugin.so`；
    `NativePluginBuildError` 纯包装：aster 拒绝新 flags
    （unknown option/--native-plugin/--soname/--rope/不支持）
    →「载荷编译器不支持 .t 原生插件（build-t --so
    --native-plugin），等编译器合流同步载荷后重试；不回退 C
    构建」+输出尾；其余→「.t 原生插件构建失败（aster
    退出码 N）」+输出尾。
  - Pack：engine=native 且有源代码/*.t → 调载荷 aster 构建
    plugin.so（staging 在 build/native-plugin/），.rmx 只进
    清单+plugin.so（+README 等非源码文件），源码与旧根
    plugin.so 不进包；无 aster/无基本库目录/构建失败均具名
    失败、无 .rmx 产出。无 .t 源码但有预编 plugin.so →
    原样打包（桌面 C 构建 drop-in，既有链不变）；两者皆无
    →具名失败。
  - Dev：原生工程打包→批准→安装→启用同链，无热重载
    （notes 明示，dev_source_path 为空）。
  - 旧布局迁移守卫：MigratePluginProjectLayout 只处理
    script 档，绝不把原生清单 main=plugin.so 改写成
    源代码/初始代码.t（改前会误改，已修带 checks）。
- `TieHuxer/src/app.cpp`：plugin_pack/plugin_dev 先窥清单，
  engine=native 时 ensurePayload + 传
  aster=nativeLibraryDir/libaster.so、
  rope=<data>/compiler/stdlib-t-linux；脚本打包不付解包
  代价。构建日志/通知区分原生无热重载。

SDK：

- `plugin-sdk/native/example.t-native-hello/`：
  `源代码/初始代码.t`（菜单问候 message + host 回调
  project.info/progress.report/diagnostics.report + 崩溃
  隔离项 `@外部函数([[abort]], [[libc.so]])` 诚实触发，
  示例里唯一碰 C 边界处）、`META-INF/program.json`
  （id=example.t-native-hello、engine native、菜单
  hello/host/crash 三项 order 920-922、services
  project/progress/diagnostics；三扩展 class 互异满足
  (point,class) 唯一校验）。
- `plugin-sdk/native/build-t-native-hello.sh`：`$ASTER`
  指分支 aster 二进制（父任务后补路径），`$ASTER_ROPE`
  缺省指 TieHuxer 暂存 Linux 基本库；产
  example.t-native-hello.rmx（清单+plugin.so）。主机自测：
  无 $ASTER/不存在→具名失败 exit 1；假 aster 拒绝
  --native-plugin→具名失败 exit 1；假 aster 成功→.rmx
  产出且只含两文件（假产物已清理，未留假 .rmx）。
- `plugin-sdk/native/README.md` 新增「.t 写法」章节
  （零 C 契约模板、@导出 兜底、宿主内构建、与 C 档同
  信任边界）；`research/PUBLIC-API.md` §7 同步 .t 原生
  形态。SDK 版本不 bump（仍 v6）：同一原生档契约 v1，
  只是 authoring 形态，无新清单/宿主表面。

判定脚本（备好未运行）：

- `TieHuxer/tools/vd-t-native-p5-1222.py`：虚拟屏、包锁由
  调用方持有、自建工程 TNativeP5Judge 与两插件终局清理、
  主屏 topResumedActivity 前后对照。每插件：.rmx VIEW
  意图→批准卡信任文案（完全信任/不是安全沙箱）→安装→
  启用→编辑器菜单问候（probe native_plugin invoke ok=1 +
  toast 文案）→（.t）host 回调（native_host_call
  project.info/progress.report/diagnostics.report ok=1 +
  toast）→崩溃隔离（invoke ok=0、宿主存活、具名文案）→
  问候重拉→禁用（worker stopped + 菜单项消失）→卸载
  （Programs + 私有副本消失）。先 .t 示例、后旧 C 示例
  不回归。py_compile 过；probe 文案格式已对 app.cpp
  实证（native_plugin invoke id=… ok=…、
  native_host_call ok=1 op=… id=…）。
- bundle 打包说明：编译器分支 aster 就绪后先
  `ASTER=<分支aster> sh plugin-sdk/native/build-t-native-hello.sh`
  产 example.t-native-hello.rmx，再把
  vd-t-native-p5-1222.py、vd-tree1221.py、vd-batch1220.py
  （及其链）、example.t-native-hello.rmx、
  plugin-sdk/native/example.native-hello.rmx 放同一目录
  打 tgz；手机侧判定前装本轮双包 debug 版（ProbeLog 在
  debug 包）。

## 主机 checks

`tools/run-tests.sh` 全套 exit 0，**1,567 checks / 0
failures**（基线 1,549，新增 18）：core 350、plugin 348
（+18：模板声明、原生物化清单/入口/README/meta、迁移
守卫、argv 组装、错误包装两形、无 aster 具名失败、假
runner 打包产物/调用参数/Inspect、旧载荷拒绝包装、dev
安装无热重载、预编 drop-in、SDK 示例清单/源码/构建脚本、
C 示例不回归）、script 45、terminal 31、tie_lib 96、
build_log 98、designer 109、designer_ui 74、git 222、
syntax 24、csc 83、native 87。

## 双包（载荷不动，REUSE_PAYLOAD=1）

- debug：`dist/TieHuxer-debug-ff3fef64.apk`
  30,392,824 B，SHA256
  54128fea0df5b38e24322c56dc0177823e0771182a4655577024f53682c7ddc8
- noribbon：`dist/TieHuxer-noribbon-5687b6f5.apk`
  26,935,800 B，SHA256
  2844f0bd32bb157d9945c1813859431e6b72db293a9f88eb5264f16f8eaf9333
- noribbon 桥字符串零注入：libtiehuxer.so 内 csc_bridge
  debug 8 处 / noribbon 0 处（ProbeLog 字符串 noribbon
  亦 0；native_plugin invoke 字面量两包各 1 处为既有
  ProbeLog 空转保留，非桥注入）。

## 未做 / 偏差

- 真机判定未运行（按任务由父任务包锁统一跑）；.t 示例
  .rmx 未产出（等分支 aster 路径，脚本已按 $ASTER 约定
  写好并主机自测到具名失败/假成功两路）。
- 宿主内 .t 原生构建在载荷合流前必然具名失败（28d0c73
  不认新 flags）——这是设计内的 fail-closed，不是假成功；
  合流同步载荷后自动接通，无需再改宿主。
- 示例崩溃项依赖 `@外部函数([[abort]], [[libc.so]])` 在
  --native-plugin 档可用；若编译器线该档拒绝 @外部函数，
  须删 crash 菜单项并在 README 明示崩溃隔离由 C 示例
  覆盖（判定脚本 t_crash_* 两项随之删）。
- 编辑器补全/诊断未给 原生插件/原生宿主 声明（插件工程
  build_target=plugin_rmx 不加载基本库，SDK 绳包只有脚本
  接口声明）；契约符号补全待编译器/宿主后续，作者照模板
  写不受影响。
- 原生打包 .rmx 含 README.md 等非源码工程文件（与脚本
  打包同纪律），源码目录不进包。
- 基线 1,549 为父任务给定数；本轮全套实测 1,567，
  差值与新增 18 checks 对齐。
