# Lib-PluginKit 重新迁移设计（v2）

- 日期：2026-12-24。用户定：重新迁移，用 Lib-PluginKit。此前不接入的理由有误并已纠正：宿主 API 是 C++（`PluginManager` 等类），`extern "C"` 只是插件边界 ABI 细节；菜单/页面等是业务扩展点，本就该宿主自定义，不算框架缺口。
- 取代：`PLUGIN-KIT-MIGRATION-DESIGN.md`（2026-12-21）。彼时原生档未做；现 P5 自研原生档已真机收口（worker/契约/类型化 API/方案 A/构建任务，SDK v7），本稿是对照现状的替换迁移，不是绿地接入。
- 材料（本地实证）：`~/workspace/projects/Lib-PluginKit` 尖 `996cf5e`（v0.1.0、MIT、工作区干净）；公开头 `pluginkit.h`（890 行）/`pluginkit/contract.h`（208）/`pluginkit/plugin.h`（369）；示例 preview 宿主 + csv_import/photo_filters 插件；TieHuxer `src/core/plugin_*`（约 1.1 万行）、`src/native_worker/worker.c`、`plugin-sdk/native/`、手动管线 `tools/build-apk.sh`。
- 状态（2026-12-25 更新）：一期管线骨干、二期桥与旧包转换、三期类型化契约+SDK v8 均已真机收口；四期收尾进行中（文档与示例已同步现状，见 `research/PUBLIC-API.md` §7.1 与 `plugin-sdk/native/pluginkit/`）。新 `.hpk` 业务声明快照缓存未接线；包后缀统一与 .t 直打原生包待迁移全部完成后再统一，未提前。本文 §5/§7 为设计时记录，现状以 PUBLIC-API §7.1 为准。

## 0. 结论先行

1. **换骨干，不换业务面**。PluginKit 接管原生档的包管理、worker 进程、契约绑定、设置存储、已装目录；菜单/页面/工程类型/补全/构建任务等业务扩展点保留宿主声明（`META-INF/program.json`，新包同形改名 `tiehuxer.json` 随包），宿主渲染与注册表不动。脚本档沙箱、组件档、内置结绳中文系列管理器不进 PluginKit（PluginKit 插件只能桌面 C++ 构建，替代不了手机端 .t 插件与内置声明渲染）。
2. **旧原生插件靠桥兼容，不重写**。sdkVersion≤7 的原生 .rmx（含 .t 编译插件，导出 `tiehuxer_native_*_v1`）安装时转换：宿主合成 `plugin.json`、入口换随 APK 发布的桥 `plugin.so`、旧 `plugin.so` 改名 `legacy.so`，桥在 worker 内从 `PluginContext::BundleDirectory()` dlopen 它并转发 op/params/host_call。作者面（方案 A 原版形态、类型化 API、构建任务）零变化。新 C++ 插件直接对 PluginKit SDK 构建，导出 `pluginkit_query_v1`，不走桥。
3. **四项硬成本先认**：① 全局 STL 切 `c++_shared`（现 `c++_static`，`build-apk.sh:35`），全部 Lib 随工具链重编，APK 新增 `libc++_shared.so`+`libhpk_runtime.so`+`libhpk_android.so`；② `cpp_abi` runtime identity 绑 SDK 档哈希+NDK+ABI+debug/release，任一变化已装原生插件集体失效（桥插件由宿主随包重发可自动修复，第三方 C++ 插件须重编）；③ 依赖 Lib-Archive（本地 `badfa77`，PluginKit 钉 `f4ad585`，**仍无 LICENSE 文件**，现 CMake 明文拒绝链接——引入须作者确认许可或等上游补 LICENSE，这是当前唯一外部阻塞）；④ nlohmann_json 3.12 本地未预置，离线管线须预置 tarball 并核 SHA（`42f6e95c…`）。另 prebuilt `hpk` 本机跑不起来（缺 `libgtk-4.so.1`），契约生成须源码构建 hpk（需 libclang，本地无 `clang-c/Index.h`）或补 gtk 依赖——阶段 1 前置探针关闭。
4. **隔离语义变化明示**：自研 worker 是一插件一进程、崩溃只死自己；PluginKit 是 4 个 Service 槽位、多包可共享进程，一包崩溃连带同槽全部包报 `WorkerExited`。批准卡文案须更新；工具链/构建任务类重活插件是否独占槽位由宿主调度策略决定（PluginKit 按最少负载分配，宿主无直接控制，登记为已知差异）。

## 1. PluginKit 现状核实（本地 996cf5e）

- 宿主 C++ API：`PluginManager(profile, RuntimeDesc::Android(), TaskScope)`；`RegisterExtensionPoint<T>`、`ProvideService<T>`、`SetPackageVerifier`；`InspectPackage/ListPlugins/ListExtensions`（不激活）；`InstallPackage/UpgradePackage/UninstallPackage(Keep/Delete)/ApplyPendingChanges`；`SetEnabled` 持久化；`CreateExtension(s)` 惰性激活返回 move-only `ExtensionHandle<T>`；`GetSettings/SetSettingsAsync`（revision 乐观并发）；`SubscribeEvents/Diagnostics/Shutdown`。全部 Task 异步形态，回调在宿主 TaskScope。
- 契约：`class HPK_REMOTE X` 纯虚接口，`hpk gen`（libclang）生成 bindings/host 头；`HPK_REMOTE_CONTRACT("id", ver)` 显式 ID；指纹含签名，两端不一致 `ContractMismatch`。Host services 同形，安装审批按契约 ID 授权（≤64），`GetService<T>()` 逐次校验。Wire CBOR，请求/回复 ≤8 MiB，流分块 1 MiB，同包调用串行，默认截止 5 秒（含排队启动）——工具链 10 分钟、构建任务长耗时须显式传 timeout，补全 300ms 冷启动大概率超时弃权（与现沙箱同策略）。
- 包：目录包 `plugin.json+plugin.so+resources/` 或 `.hpk` ZIP bundle（按内容识别，后缀任意）；`plugin.json` 字段 `schema_version/id/version/target/execution_modes/cpp_abi/extensions[{point,metadata}]/settings[]`；settings 四型 boolean/integer/string/enum 与现 SettingDecl 同构。无依赖/权限/业务声明字段，`metadata` 宿主自解释——业务声明正是放这里或随包 `tiehuxer.json`。
- Android：`hpk_use_worker(app)` 建 `libhpk_runtime.so`（WHOLE_ARCHIVE 吞 SDK 静态档，官方 0.8.0 档 26 MB 含调试信息，strip 后体积须探针定界）并重定向参与 target 的 HuxerUI 链接；Java 侧 `PluginKit.initializeProcess` 在 `attachBaseContext` 先行，worker 进程跳过宿主库；manifest 4 条私有 Service（`:hpk_worker_0..3`，exported=false）。现 `MainApplication` 有 HUXERUI_WATCH 分支，迁移时 watch 须连 runtime+STL 一起暂存或在 PluginKit 构建下禁用（二选一，推荐禁用登记，watch 非用户面）。
- 信任：worker 同 UID 全权限，故障隔离非沙箱，README 明示；签名无内置实现，只有 `SetPackageVerifier` 钩子（审批绑 digest+bundle SHA）。现批准模型（绑字节+档位+授权、升级重批）直接挂钩子。
- 示例实证：preview 宿主 `RegisterExtensionPoint(Importers/Exporters)` + `CreateExtension` 调用链完整；csv_import `plugin.json.in` 含 settings 本地化标题、metadata 按后缀选工厂。无独立 tests/，靠示例端到端脚本；`docs/design.md` 的仓库/依赖/PluginCenter 等仍是未实现项，不作依赖。

## 2. 现自研系统对照（替换面）

| 现状 | PluginKit 对应 | 处置 |
|---|---|---|
| `plugin_native.cpp` worker 池（一插件一 PIE 进程、socketpair JSON 帧 8 MiB、4 封顶、空闲 120s 回收、崩溃具名重拉） | 4 槽 Service 进程池 + socket CBOR + Binder bootstrap + fd 加载 | **删自研**，`worker.c` 与 `libtiehuxer_worker.so` 退役 |
| 私有副本落位（digest 校验、0444、dlopen 私有路径） | profile 私有目录 + verified fd `android_dlopen_ext` | **删自研**，profile 进 app 私有存储 |
| C ABI 契约 `tiehuxer_native.h`（query/call/set_host，JSON op 分发） | HPK_REMOTE 类型化契约 + 桥转发旧 op | 新插件类型化；旧插件桥兼容（§3） |
| 包管理（inspect/批准/安装/升级/卸载/启停、registry.json、Programs/ 落盘） | Install/Upgrade/Uninstall/SetEnabled + digest 审批绑定 | 原生档换 PluginKit；脚本/组件/内置留 Programs，插件页合并两目录 |
| 设置（schema+overrides+revision，现表单渲染） | settings schema + Get/SetSettings revision | 存储换 PluginKit，表单渲染复用，revision int64→字符串适配 |
| host services 七词表逐次授权校验 | ProvideService ×7 契约，InstallOptions.services 授权 | 契约 ID 沿用 `tiehuxer.host.*`，批准子集 1:1 映射 |
| 业务声明（16 扩展点、UI 条目、when、注册表排序冲突、工程类型/模板/运行配置/补全合并/构建任务图） | 无对应（metadata 宿主自解释） | **保留宿主**，映射层见 §3 |
| 脚本沙箱（.t 子集字节码、27 host_call、影子热重载） | 无对应 | **保留**，不进 PluginKit |
| 内置管理器（真插件包、禁卸载、删文件恢复） | 无内置概念 | **保留**脚本档形态 |

## 3. 映射设计（已落主机层）

`src/core/plugin_kit_bridge.{h,cpp}` 纯映射，不含 PluginKit 头，主机可测：

- **扩展点映射**：16 业务点逐一登记。可执行四族——`tiehuxer.menu-action`（domain.menu/domain.menu.editor.code/project.event.fileUi/domain.panel/domain.home 的 custom 动作）、`tiehuxer.language`（project.language.engine 补全/诊断）、`tiehuxer.toolchain`（project.toolchain）、`tiehuxer.build-task`（project.buildTask）；其余为声明型（application 由 OnActivate 覆盖，project.manager/language/component、creationOption、openWithEditor、settingsBuilder、designer.component 宿主渲染不注册工厂）。`plugin.json extensions[].metadata` 带 `business_point/class/tool/build_task_id`，宿主按 metadata 分派回业务语义。
- **契约形态分两步**：一期桥契约（每族一个 `Call(op, paramsJson) -> resultJson` + host service 同形），旧 .t/C 插件 op 语义原样穿过，effects 仍宿主落笔（replace 版本校验、delete 宿主确认、write 安全路径）；二期新 C++ 插件开放类型化契约（菜单动作/补全/工具链/构建任务具名方法），桥契约只留 .t 与旧包内部。作者面不倒退成字符串协议：.t 作者看到的仍是方案 A 类型化形态，JSON 只在桥内部。
- **设置转换**：SettingDecl→plugin.json settings 1:1，enum 默认值不在选项、integer 默认值越界具名拒绝（旧包 FAIL/新包 PASS 回归在主机测试）。
- **授权映射**：`granted_services`→`InstallOptions.services` 同 ID 直通，未知服务具名拒绝不静默丢。
- **声明快照**：PluginKit 不暴露已装包路径，宿主在 inspect 时经 verifier 的私有副本目录读 `tiehuxer.json`，声明快照按 plugin_id+digest 存宿主目录缓存；digest 不符即失效重检。PluginKit 是包/启停/设置真相源，声明缓存只是渲染数据源。
- **旧包转换**：inspect 先分档——脚本/组件走现路径；原生 .rmx（sdk≤7）解包→合成 plugin.json（本映射层）→桥 plugin.so + legacy.so + tiehuxer.json 组目录包→`InspectPackage`→批准卡绑转换后 digest（verifier 校验 tiehuxer.json 内记录的原包 digest）→Install。已装旧原生插件首次启动批量转换迁移，失败具名保留旧注册表可回滚，不静默丢。

## 4. 兼容口径

- 脚本/组件/内置插件：零变化，继续 Programs/ + registry.json。
- 旧原生 .rmx（C 与 .t，sdk≤7）：桥转换后运行，菜单/补全/工具链/构建任务/host services/设置全保留；批准与授权继承原 registry 记录，不要求用户重批（转换 digest 由宿主生成，verifier 绑原 digest）。
- 新原生包：`.hpk` 或目录包，`plugin.json+plugin.so+tiehuxer.json`；inspect 按内容分流（PluginKit bundle 本就按内容识别），现自有 .hpk 后缀冲突随之消解。
- 原版结绳 .rmx（DEX，minSupport 1/2）：状态不变，具名拒绝。
- SDK 版本：原生 SDK 升 v8（PluginKit 契约头+bindings+runtime+示例），脚本 SDK 绳包不动；`cpp_abi` 身份不符给具名可懂报错并提示重编/等宿主桥更新。

## 5. 分期实施

每期：主机 checks 不回归+新增、双包（debug/noribbon）md5 后缀全签、包锁真机判定（虚拟屏、临时 adbd tcp 5555 完后恢复 -1、清理恢复主题）、偏差登记。真机判定须用户逐次确认解包装机。

- **阶段 0 探针（前置，不动产品）**：① Lib-Archive LICENSE 作者确认；② nlohmann_json tarball 预置核 SHA、Lib-Archive 本地版与钉版差异核对；③ hpk 生成器路线（补 libgtk-4 跑 prebuilt / 源码构建需 libclang，二选一实证）；④ WHOLE_ARCHIVE 链接官方 SDK 静态档量 strip 体积、查 libc++ 符号重复；⑤ 最小宿主真机验 worker 槽位拉起、fd dlopen、冷首呼延迟、worker 内存。任一红灯回本稿重议。
- **阶段 1 管线与骨干**：STL 切 c++_shared+清 build 目录全量重编回归；离线依赖预置；`huxerui_use_library(PluginKit)`+`hpk_use_worker`；Java bootstrap+manifest 4 Service；3 个 .so staging；PluginManager 延后构造（不进冷启路径）；原生档 inspect/批准/安装/启停/卸载接插件页（信任文案更新共享槽语义）；profile 私有目录。验收：自写最小契约示例插件安装/启用/调用/禁用/卸载真机通，脚本档与内置零回归。
- **阶段 2 桥与业务面**：桥 plugin.so（dlopen legacy.so、op/host_call 转发、effects 回传）；旧包转换与已装迁移；四族契约接菜单/补全/工具链/构建任务现分发；七 host service 契约接现 handler；设置接现表单。验收：example.native-hello 与 example.t-native-hello 旧包不重打包直接安装运行、菜单动作+设置+补全+工具链+构建任务真机通，删除 effect 走宿主确认；删 `plugin_native.cpp/worker.c` 自研执行层（映射与解析保留）。
- **阶段 3 类型化契约与 SDK v8**：四族类型化接口+hpk gen 产物入库；原生 SDK 发布（契约头/bindings/runtime/示例/打包说明）；桌面按文档从零构建 .hpk 装入真机通；PUBLIC-API 增原生档章。验收含 cpp_abi 不符具名报错、升级/卸载保留删除数据、共享槽崩溃连带语义实测登记。
- **阶段 4 收尾**：旧 registry 原生条目清理、文档与示例更新、体积/冷启/补全冷热延迟实测登记、HUXERUI-ISSUES 增 PluginKit 集成问题（如有）。

## 6. 风险登记

- Lib-Archive 无 LICENSE 是外部阻塞，确认前阶段 1 不开工（阶段 0 其余探针可先行）。
- 体积主导项 libhpk_runtime WHOLE_ARCHIVE 未实测，估算不作承诺；阶段 0 定界后报数。
- cpp_abi 脆弱性是长期税：SDK/NDK 钉死、升级绑大版本+插件重编窗口、对外只认 noribbon/release identity（debug 包原生插件具名提示）。
- 补全冷 worker 300ms 超时弃权+静态兜底；菜单可见性走声明缓存零 IPC。
- 共享槽横向风险（同进程包可读彼此内存）批准卡明示。
- in-process 模式不对第三方开放（沿 THP-6），原生档默认 worker。

## 7. 已落与未落（如实）

- 已落：本设计稿；主机映射层 `plugin_kit_bridge.{h,cpp}` + `tests/plugin_kit_bridge_tests.cpp`（57 checks，含 16 点全映射、声明型无工厂、设置/授权具名拒绝、脚本档拒绝、旧包分类），已接 `tools/run-tests.sh` 与 CMake 显式源列表。
- 未落：PluginKit CMake 链接、STL 切换、Java/manifest、桥 plugin.so、旧包转换、插件页合并目录、真机判定。主机绿灯不冒充迁移完成；下一步阶段 0 探针，其中 Lib-Archive LICENSE 须作者确认。
