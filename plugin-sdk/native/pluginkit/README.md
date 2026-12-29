# TieHuxer 原生插件 SDK v8（PluginKit 档）

SDK v8 起，原生档执行骨干换成 Lib-PluginKit：新 C++ 插件对
本 SDK 构建，导出 `pluginkit_query_v1`，打成 `.rmx` bundle
（根 `bundle.json` + `targets/`）装入宿主，在 worker
进程执行。旧原生包（sdkVersion ≤ 7 的
`.rmx`，C ABI 或 .t 原版形态）**不用重写、不用重打包**：
宿主安装时自动转换（桥 `plugin.so` + `legacy.so`），作者面
不变，见 `../README.md`（v7 文档仍有效）。脚本档、组件档、
内置管理器不进 PluginKit。包后缀已统一为 `.rmx`、按内容
识别：根 `bundle.json` + `targets/` 是 PluginKit 原生包，
`META-INF/program.json` 是脚本/旧原生包（脚本与旧原生
形态不变）；旧 `.hpk` 与新包同内容、改名 `.rmx` 即可，
`.hpk` 仍兼容导入，新分发一律用 `.rmx`。.t 直打
PluginKit 原生包仍待做。

本目录是发布源；可分发 SDK 由宿主构建后运行
`TieHuxer/tools/publish-pluginkit-sdk.sh` 组装（契约头/
bindings/host 头/CMake 入口/cpp_abi 身份/本文档/示例 →
目录 + tarball + sha256 清单）。作者拿到的是组装产物，
不需要 TieHuxer 源码树。

## 信任与隔离（先读）

worker 与宿主同 UID、同 SELinux 域，可读写宿主可达的全部
文件并可联网。**这是故障隔离，不是安全沙箱**；批准卡明示
完全信任。需要沙箱隔离请用脚本档（`.t` 子集字节码）。

与 v7 自研 worker 的差异：PluginKit 是 4 个 Service 槽位，
**多包可共享同一 worker 进程**，一包崩溃连带同槽全部包
报 `WorkerExited`（下次调用可重新拉起）。不要假设独占进程，
不要在进程全局状态里放跨插件秘密。

## cpp_abi 身份（v8 最重要的兼容门）

每个 PluginKit `.rmx` 的 `plugin.json` 带 `cpp_abi` 字符串，绑
HuxerUI SDK 档哈希 + NDK 版本 + ABI + debug/release +
STL。宿主只接受与自身**逐字相同**的 `cpp_abi`；不符时
inspect 阶段具名拒绝，报错同时给出包的与宿主的两串身份
和处置办法。推论：

- 对外只认 **release（noribbon）身份**的 SDK 发布包；
  debug 身份的包只能装进 debug 宿主，正式分发不要用。
- 宿主升级若换了 SDK 档/NDK，第三方 C++ 插件须用新 SDK
  重编重发；旧 `.rmx` 桥插件由宿主随包重发桥自动修复，
  不受影响。
- 不要手改 `plugin.json` 里的 `cpp_abi` 冒充兼容：
  `hpk_add_plugin` 从 SDK 的 `cpp-abi.txt` 自动盖章，
  改字符串只会让加载期绑定校验失败。

## 契约面

契约头 `tiehuxer_contract.h`（随 SDK 发布，唯一契约源；
`tiehuxer_contract.bindings.h` 为插件侧生成绑定，
`tiehuxer_contract.host.h` 为宿主侧，作者一般只 include
bindings）。四族扩展点与七个 host service：

| 扩展点 | 契约类 | 业务面 |
|---|---|---|
| `tiehuxer.menu-action` | `MenuAction` | 菜单/面板/主页 custom 动作 |
| `tiehuxer.language` | `Language` | 补全/诊断 |
| `tiehuxer.toolchain` | `Toolchain` | 工具链整构建 |
| `tiehuxer.build-task` | `BuildTask` | 构建任务图任务 |
| `tiehuxer.menu-action.typed` | `TypedMenuAction::Run(MenuActionRequest)` | 同上，类型化 |
| `tiehuxer.language.typed` | `TypedLanguage::Complete/Diagnose` | 同上，类型化 |
| `tiehuxer.toolchain.typed` | `TypedToolchain::Build(ToolchainRequest)` | 同上，类型化 |
| `tiehuxer.build-task.typed` | `TypedBuildTask::Run(BuildTaskRequest)` | 同上，类型化 |

新 C++ 插件优先声明 `.typed` 点（具名方法 + 类型化
request/result 记录，字段与桥 params/result 一一对应）；
宿主同族优先 typed 工厂、无 typed 时回退桥工厂。桥点
保留给旧包转换与 .t 插件，新包不要只声明桥点充数。

| host service 契约 ID | op 词表 |
|---|---|
| `tiehuxer.host.diagnostics` | `diagnostics.report/.notify` |
| `tiehuxer.host.progress` | `progress.report` |
| `tiehuxer.host.workspace` | `workspace.read_text/.write_text/.request_delete/.target` |
| `tiehuxer.host.complete` | `complete.context`（仅补全回调） |
| `tiehuxer.host.editor` | `editor.selected_text/.document_text/.replace_selection` |
| `tiehuxer.host.designer` | `designer.snapshot` |
| `tiehuxer.host.project` | `project.info/.settings` |

桥四族与七服务的方法形态是 `Call(op, params_json) ->
result_json`（op/params 语义与 v7 原生档相同，见
`../tiehuxer_native.h` 注释与 `research/PUBLIC-API.md`
§7/§7.1）；typed 四族是具名方法 + 记录类型，settings
以 `SettingEntry` 列表传入（恰一 optional 有值），
effects 以 `Effect` 列表返回。effects 仍由宿主落笔
（replace 版本校验、delete 宿主确认、write 安全路径）。
host service 逐次按批准授予子集校验，未授予具名拒绝；
调用只能发生在宿主发起的族调用期间，须回带宿主注入的
调用令牌（桥 params 的 `_tiehuxer_call_id` 字段 / typed
request 的 `call_id` 字段，原样放进 host service 的
params 对象），缺失/过期具名拒绝。限额：请求/回复 ≤ 8 MiB（PluginKit
wire），params ≤ 128 KiB，默认 deadline 5 s，补全
300 ms 超时弃权，工具链 10 分钟。

声明型业务面（工程类型/模板/运行配置/UI 条目/设置表单）
仍由宿主声明渲染：`plugin.json` 的
`extensions[].metadata` 带 `business_point/class/tool/
build_task_id`，宿主按 metadata 分派回业务语义；完整
业务声明随包放 `resources/tiehuxer.json`（形态见
`PACKAGING.md`，声明快照接线状态以 PUBLIC-API §7.1
为准，不要假设未接的声明已生效）。

## 桌面从零构建 .rmx（PluginKit 原生包）

前置：CMake ≥ 3.24、Android NDK（版本须与 SDK 发布说明
一致，当前 r29 / `29.0.14206865`）、HuxerUI SDK
（`HUXERUI_HOME` 指向其目录）、本 SDK 发布目录
（`TIEHUXER_SDK`）、Lib-PluginKit 的 `hpk` 工具
（`hpk bundle` 打包用；prebuilt 在 Lib-PluginKit
`prebuilt/hpk/<桌面平台>/hpk`，Linux 版需 GTK 4 等桌面
运行库，缺失时从源码构建）。

```sh
# 1. 解开 SDK 发布包，记下目录
tar xzf tiehuxer-pluginkit-sdk-v8.tar.gz
export TIEHUXER_SDK=$PWD/tiehuxer-pluginkit-sdk-v8
export HUXERUI_HOME=/path/to/huxerui-sdk
NDK=$HOME/workspace/toolchains/android-sdk/ndk/29.0.14206865

# 2. 以示例为模板建工程（或直接编示例验证工具链；发布包内
#    示例为 typed 形 TypedMenuAction::Run 最小例，与宿主仓
#    TieHuxer/examples/pluginkit-hello 代码/清单已同步，
#    新插件按上文优先 typed 点）
cp -r "$TIEHUXER_SDK/example/pluginkit-hello" my-plugin
cd my-plugin   # 改 hello.cpp、plugin.json.in 的 id/version/extensions

# 3. 配置 + 构建（Release 必须与 SDK 身份一致，Debug 会被
#    hpk_add_plugin 具名拒绝或装不进正式宿主）
cmake -S . -B build-android \
  -DCMAKE_TOOLCHAIN_FILE="$NDK/build/cmake/android.toolchain.cmake" \
  -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-26 \
  -DANDROID_STL=c++_shared \
  -DHUXERUI_HOME="$HUXERUI_HOME" -DTIEHUXER_SDK="$TIEHUXER_SDK" \
  -DCMAKE_BUILD_TYPE=Release
cmake --build build-android -j4
# 产物目录包：build-android/packages/<target>/Release/
#   plugin.json（cpp_abi 已盖章）+ plugin.so (+ resources/)

# 4. 打成 .rmx bundle（ZIP + bundle.json 索引，不要手工 zip
#    目录包冒充 bundle，宿主按 bundle 格式校验摘要）
hpk bundle build-android/packages/pluginkit-hello/Release \
  --output pluginkit-hello.rmx
```

装入宿主：把 `.rmx` 放到宿主导入目录
（`/sdcard/AsterIDE/import/`），插件页候选列表点
「导入 <文件名>」→ 批准卡（完全信任 + 共享槽语义）→
批准并安装 → 启用。文件选择器直选 `.rmx` 按内容识别
（PluginKit 包与脚本/旧原生包同后缀）；旧 `.hpk` 仍
兼容导入。cpp_abi 不符会在点导入时直接具名报错，
不会走到批准卡。

## runtime 说明

插件包**不带** runtime：`libhpk_runtime.so`、
`libhpk_android.so`、`libc++_shared.so` 由宿主 APK
随包发布，worker 进程加载。插件 `plugin.so` 链接
`c++_shared`（`ANDROID_STL=c++_shared`），不要静态链
STL、不要把 `libc++_shared.so` 打进 `.rmx`。SDK 发布包
`runtime/arm64-v8a/libhpk_runtime.so`（strip 后）只供
链接期 imported library 引用，与 `cpp_abi` 身份绑定，
不要拿它替换宿主 APK 内的 runtime。

## 版本与兼容小结

- SDK v8 = PluginKit 契约头 + bindings + 示例 + 打包说明；
  脚本 SDK 绳包不动，`kPluginSdkVersion` 仍为 7、与 v8
  不同计数，语义见 PUBLIC-API §1。
- sdkVersion ≤ 7 原生 `.rmx`（`META-INF/program.json`）：
  桥转换，零作者动作。
- 新 PluginKit `.rmx`：认 `cpp_abi`，宿主大版本升级
  可能要求重编。
- 升级/卸载：同 id 新版走重新批准；卸载默认保留数据，
  删数据须用户显式选择（插件页卸载现为保留数据）。
