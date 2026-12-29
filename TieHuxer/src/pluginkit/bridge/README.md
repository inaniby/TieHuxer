# 旧原生插件桥 plugin.so（PluginKit 迁移二期）

设计：`research/PLUGIN-KIT-MIGRATION-DESIGN-20261224.md` §3/§5 阶段 2。
本目录是桥插件源码与构建；契约只有一份
`../sdk/tiehuxer_contract.h`（四族 + 七 host service `Host*`，
二期集成统一，旧 `tiehuxer_host_contract.h` 已删）。
三期类型化契约（`Typed*`，`tiehuxer.<family>.typed` 点）不进桥：
旧代码只说 op/JSON 形，转换包恒声明四桥点（声明数须等于工厂数）；
宿主 `CallFamily` 优先类型化工厂、无则回退桥形，转换包不受影响。

## 形态

- 包后缀已统一 `.rmx`、按内容识别：根 `bundle.json` +
  `targets/` 是 PluginKit 原生包，`META-INF/program.json`
  是脚本/旧原生包；旧 `.hpk` 与 PluginKit 包同内容、改名
  `.rmx` 即可，`.hpk` 仍兼容导入，新产出一律 `.rmx`。
- 桥随 APK 发布：`tools/build-apk.sh` 用宿主构建发布的 SDK
  （`$BUILD/sdk`，同 Debug/Release 配置，`cpp_abi` 身份一致）构建本目录，
  把打包出的 `plugin.so` staging 为
  `lib/arm64-v8a/libtiehuxer_pluginkit_bridge.so`。
- 旧原生包（sdkVersion≤7 的 `.rmx`，以
  `META-INF/program.json` 识别，C 与 .t 编译插件，导出
  `tiehuxer_native_*_v1`）安装转换时组目录包：
  `plugin.json`（映射层合成）+ `plugin.so`（桥，拷自
  nativeLibraryDir 的 `libtiehuxer_pluginkit_bridge.so`）+
  `resources/legacy.so`（原 `plugin.so` 改名）+
  `resources/tiehuxer.json`（业务声明）+ 最小资源索引
  `resources/huxerui/resources.bin`（hrc 生成、字节内嵌宿主）+
  原包其余文件 `resources/legacy-files/<原路径>`。PluginKit
  目录包只携带 `plugin.json + plugin.so + resources/**`，根目录
  其他条目安装时静默丢弃（2026-12-24 二期真机判定实证），
  故 legacy 入口与 provenance 必须在 `resources/` 下。
  转换/迁移在宿主侧（`core/plugin_kit_legacy` +
  `pluginkit_host::MigrateInstalledLegacy` / 插件页安装）。
- 桥在 worker 内 `OnActivate` 时从 `PluginContext::BundleDirectory()`
  加载 `resources/legacy.so`：Android 上用
  `android_dlopen_ext` + `ANDROID_DLEXT_USE_LIBRARY_FD`（包目录在
  app 私有数据区，路径 dlopen 被 W^X/SELinux 拒；与 Lib-PluginKit
  加载 `plugin.so` 本身同法），路径手工拼接（`File::Child` 只收
  单名，带斜杠抛错），校验
  `tiehuxer_native_query_v1` 的 abi=1 与 id 等于清单 id，失败具名抛
  `InvalidPackage`；可选 `tiehuxer_native_set_host_v1` 收到桥的
  host 表。`legacy.so` 不 dlclose（旧 worker 也不卸载，旧代码可能
  留线程/状态），随 worker 进程存亡。
- 桥导出四族工厂（menu-action/language/toolchain/build-task）；
  转换包的 `plugin.json` 恒声明四族（Lib-PluginKit 校验声明数
  与模块工厂数相等，子集声明真机激活失败，2026-12-24 实证），
  legacy 类逐条记在各族 `metadata.classes[]`。

## 调用转发

- 四族 `Call(op, params_json)` 转发旧 C ABI：op 是旧 op 名
  （`menu_action`/`completion`/`toolchain_build`/`build_task`），
  result JSON（含 `effects[]`，宿主落笔、桥不解释）逐字节透传。
  params 先剥宿主注入的 per-call 令牌 `_tiehuxer_call_id`
  （`call_token.h`，主机测试覆盖），旧代码看到的与旧 worker
  协议一致。旧上限保留：params ≤128 KiB（超限
  `PayloadTooLarge`），result 缓冲 220 KiB。
- 旧调用在专用线程阻塞执行；同一包四族调用串行（异步互斥，
  对应旧一插件一 worker 单线程）。旧 rc≠0 转 `PluginFailed`，
  消息为旧 out 文本，与旧 worker 报错一致。
- 截止时间由宿主调用侧传（补全 300ms、工具链 10min 等旧口径）；
  取消/超时时桥让卡在 host_call 的旧线程收到取消错误并在退出时
  释放串行锁，worker 本身的去留由 PluginKit 决定。

## host_call → 七服务（宿主侧约定）

旧 `host_call(op, params)` 在桥内按 op 路由到
`tiehuxer.host.*` 服务契约的 `Call(op, params_json)`（op 表与
`core/plugin_native_contract.cpp` 的 `NativeHostServiceOps`
一致，14 op）；host_call params 注入同一 per-call 令牌
（旧代码自带同名字段先剥，防伪造其他调用上下文），宿主
据令牌路由到本次调用的 handler，无令牌具名拒绝。
未知 op 桥内具名拒绝。服务拒绝（抛 `pluginkit::Error`）转旧
host_call 错误文本，插件调用继续，与旧语义一致。

宿主侧（`pluginkit_host.cpp` 已接线）：

1. `PluginManager` 构造后对七个服务各
   `ProvideService<tiehuxer::contract::HostX>(impl)`；impl 校验
   op 属本服务（防已授予服务越界调其他服务 op）、剥令牌路由到
   本次调用的 `NativeHostCallHandler`（effects 确认、write 安全
   路径、complete.context 仅补全调用内有效等旧规则不变），
   拒绝抛带可读消息的 `pluginkit::Error`。
2. 安装时 `InstallOptions.services` 传批准的 `granted_services`
   原样（`InstallInspected(granted)`，映射层
   `MapGrantedServicesToKit` 未知服务具名拒绝）；PluginKit
   逐次校验授予。
3. SDK 由宿主构建 `hpk_add_sdk(HEADERS src/pluginkit/sdk)`
   发布 `tiehuxer_contract` bindings/host 头。

## 主机验证

```sh
cmake -S src/pluginkit/bridge -B /tmp/bridge-build \
  -DCMAKE_TOOLCHAIN_FILE=$NDK/build/cmake/android.toolchain.cmake \
  -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-26 \
  -DANDROID_STL=c++_shared -DHUXERUI_HOME=$HUXERUI_HOME \
  -DTIEHUXER_SDK=$HOST_BUILD/sdk -DCMAKE_BUILD_TYPE=Debug
cmake --build /tmp/bridge-build
# 产物 /tmp/bridge-build/packages/tiehuxer-pluginkit-bridge/Debug/plugin.so
# 导出 pluginkit_query_v1，NEEDED libhpk_runtime/libc++_shared。
```

真机判定（旧包不重打包安装运行）属阶段 2 验收，不在本子任务内。
