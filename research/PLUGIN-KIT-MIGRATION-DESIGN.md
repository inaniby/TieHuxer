# Lib-PluginKit 迁移设计稿

- 日期：2026-12-21。用户定：TieHuxer 插件架构要用 HuxerUI 生态 Lib-PluginKit。
- 状态：只读核实+设计，未动工程代码/手机；三项复判并行中。决策清单 §7 待拍板，拍板后分期实施。
- 材料：本地克隆 `~/workspace/projects/Lib-PluginKit`（尖 `996cf5e`，2026-12-14，v0.1.0，MIT，工作区干净）；`research/PLUGIN-CUSTOMIZATION-AUDIT-20261221.md`（33 面审计，注：执行闭环三件套落地前版本）；`research/PUBLIC-API.md`（SDK v3）；`research/LIB-MAPPING.md` §5；TieHuxer 源码 `src/core/plugin_*`、`src/plugin_page.cpp`、`tools/build-apk.sh`。
- 证据口径：PluginKit 以 README+公开头文件为准，`docs/design.md` 超前内容单独标注（§1.6），不作现状依赖。

## 0. 结论先行

1. **PluginKit 是真实现，但它解决的是「原生代码插件的加载/隔离/生命周期」，不是「声明式扩展面」**。它没有菜单/页面/工程类型/补全声明机制，manifest 只有 `extensions[{point, metadata}]`+`settings[]`；扩展点语义、UI 渲染、注册表全归宿主定义。TieHuxer 现架构的声明层（15 扩展点、UI 条目、when 过滤、注册表排序冲突排除）PluginKit 一项都不提供，换掉它等于把已闭环的面全部重写成 C++ 契约，且插件开发从「手机上写 .t」变成「桌面 CMake+C++20+NDK」。
2. **推荐形态：PluginKit 作三档治理的原生档骨干，声明层与脚本档保留**。现架构本就预留原生档（`native` 清单校验有、worker 未做、THP-P3 五项探针前提）；PluginKit 正好补这一档：包管理/审批绑定/worker 进程池/契约绑定/host services 授权/settings schema/升级卸载全部现成，不用自研 worker。声明层继续作所有档的共同数据面（菜单/工程类型/补全先声明、宿主渲染），原生插件经契约回调执行；脚本档继续服务手机端 .t 插件开发与内置管理器。
3. **两个非技术硬约束先于一切**：① PluginKit 非 iOS 硬依赖 Lib-Archive，而 TieHuxer CMake 已明文拒绝链接（无 LICENSE，自研 ZIP 导入器替代）——引入即推翻该决定，须向作者确认许可或 fork 改依赖（决策 PK-1）。② 原生插件同 UID 全权限，信任模型与脚本沙箱完全不同档，只能定位「可信原生档」，安装 UX 必须与脚本档分开呈现（决策 PK-3）。
4. **集成代价集中四处**：全局 STL 切 `c++_shared`（现 `c++_static`，configure 期硬检查）；`libhpk_runtime.so` WHOLE_ARCHIVE 全量保留 SDK 的体积（主导项，须探针定界，粗估 APK +0.7~2.5 MB / +3%~10%）；ABI 脆弱性（SDK/NDK/配置任一变化已装原生插件全量失效重编，无兼容层）；插件安装目录必须进 app 私有存储（现 Programs 在 /sdcard，双位置并存须设计）。
5. **.rmx 与 PluginKit 包无一层对齐**（包/清单/代码/加载/扩展点/签名全不同），不存在自动迁移；旧插件按新契约重写。现 .rmx minSupport 3 体系若保留脚本档则继续有效，原生档新包走 `.hpk`。

## 1. Lib-PluginKit 核实（本地 996cf5e）

### 1.1 版本/许可/依赖

- v0.1.0，ABI 与 worker 协议 v1，manifest/bundle schema v1。README 示例钉的提交 `717625d` 不是当前尖，接入钉尖或更新的已验证提交。
- MIT。依赖：Lib-Archive（钉 `f4ad585`，可 `HPK_ARCHIVE_SOURCE_DIR` 换本地；本地克隆在 `badfa77` 与钉版不一致）、nlohmann_json 3.12（FetchContent+SHA 校验）、HuxerUI SDK（桌面 shared、Android/iOS static）、OpenSSL（Linux）、LLVM ≥18（仅 `hpk gen/abi`，仓库带 prebuilt hpk 指纹匹配自动用）、Lib-RemoteRender（仅契约返回 View 时）。CMake ≥3.24、C++20。

### 1.2 API 面

公开头三入口：`pluginkit.h`（宿主）、`pluginkit/plugin.h`（插件）、`pluginkit/contract.h`（共享契约）。

- 宿主 `PluginManager`（一 profile 一 manager、应用线程）：`RegisterExtensionPoint`、`ProvideService<T>`、`SetPackageVerifier`；`InspectPackage`（不运行代码）、`ListPlugins/ListExtensions`（不激活）；`InstallPackage/UpgradePackage/UninstallPackage(Keep/Delete 数据)/ApplyPendingChanges`；`SetEnabled` 持久化；激活惰性，`CreateExtension(s)` 返回 move-only `ExtensionHandle<T>`，首次托管调用才激活；两种模式调用形态一致 `handle->Method()`；`GetSettings/SetSettingsAsync`（全量 override、原子、乐观并发 revision）；`SubscribeEvents`、`Diagnostics`、`Shutdown`。
- 契约：宿主 SDK 头写 C++ 纯虚接口标 `HPK_REMOTE`，`hpk gen`（libclang）生成 `.bindings.h/.host.h/.contract.json`；契约 ID 默认 `cpp.`+限定名 SHA-256，可 `HPK_REMOTE_CONTRACT("id", 2)` 显式；指纹含签名/参数名序/wire 表示，两端不一致 `ContractMismatch`。仅 in-process 接口可不标、手工 `Contract<T>::Info`、可用原生签名。
- Host services：同样 `HPK_REMOTE` 接口，宿主 `ProvideService` 注册唯一实现，安装/升级审批时按契约 ID 授权（上限 64、去重、须已注册），插件托管调用内 `GetService<T>()`，逐次校验 invocation 与授权。回调参数（`shared_ptr<HPK_REMOTE 接口>`）与流（同步 Input/OutputStream、异步 Async 流）齐；worker wire 为 CBOR，普通请求/回复上限 8 MiB、流分块 1 MiB，同包托管调用串行化，默认截止 5 秒（含排队启动）。
- hpk 工具子命令只有四个：`gen/abi/pack/bundle`。CMake：`hpk_add_sdk`（发布插件 SDK）、`hpk_use_worker/hpk_use_runtime`、`hpk_add_plugin`。

### 1.3 插件包格式

- 目录包：`plugin.json`+`plugin.so`（Android/Linux）+可选 `resources/`，一包一 ABI。plugin.json 字段：`schema_version/id/version/target/execution_modes/cpp_abi/extensions[{point,metadata?}]/settings[]?`。**没有依赖、权限/能力、菜单/页面声明字段**；`metadata` 是宿主自解释 JSON（如按后缀选工厂）。工厂 ≤256。
- `.hpk` bundle：ZIP+根 `bundle.json`（targets 映射 target→目录包 digest，载荷 `targets/<target>/`），安装只抽当前 ABI。限额索引 ≤64 KiB、归档 ≤8 GiB/10 万条目、选中输出 ≤1 GiB。
- plugin.so：C++20，导出 `pluginkit_query_v1`（`HPK_EXPORT_PLUGIN(OnActivate, OnDeactivate, BindExtension...)`）。`cpp_abi` 标识=SDK 构建身份（Android 为 `android-<runtime archive digest 前24>-<NDK版本>-<ABI>-<config>`），in-process 与 Android 两模式都校验——同 SDK/同 ABI/同配置是硬约束。包 digest=全部文件排序逐文件 SHA-256 汇总。

### 1.4 加载/隔离/权限/签名

- In-process：宿主进程 dlopen，共享宿主 Runtime，库映射到进程退出不卸载（禁用/卸载只退役 generation，升级须重启宿主），故障即宿主故障。
- Worker（Android）：4 个私有 Service 槽位进程池（`:hpk_worker_0..3`），最少负载分配、激活期固定，多包可共享进程（独立 PluginContext/资源/设置/授权/数据目录），业务走每包独立 socket+CBOR，Binder 只做 bootstrap（传 socket/module fd/view fd）。进程崩溃/协议失败/无响应终止该进程全部包、报 `WorkerExited`、宿主存活；不自动重启，下次新句柄调用才起新激活。
- **隔离边界：只有故障隔离，面向可信插件**。worker 以应用自身权限运行，同 UID、同 SELinux 域，无文件/网络限制，不是安全沙箱（README 开篇明示）。host services 授权是 API 层约束，原生代码可绕过。
- 授权粒度：包×host service 契约 ID，安装/升级审批时宿主给全清单并与 digest/执行模式一并持久化；**manifest 不声明所需服务**，宿主须自行知晓。流/回调授权只在该次调用或 view 挂载期间有效。
- 签名：**无内置实现**，只有宿主回调钩子 `SetPackageVerifier`（检查/安装/升级时后台线程调用，审批绑精确快照 digest，bundle 另绑整 ZIP SHA-256）。签名格式/策略全归宿主。

### 1.5 UI 扩展点/生命周期/热重载

- UI：扩展接口同步方法可返回 `huxerui::View`（须链 Lib-RemoteRender；in-process 继承宿主主题，worker 走 RemoteRender 连接继承 worker 主题、须有界区域）。**manifest 无菜单/命令/页面声明**：插件贡献 UI 只有①宿主预定义扩展点、插件声明实现、宿主决定挂哪；②settings schema 宿主渲染表单（boolean/integer/string/enum 四型，标题可资源引用本地化，数组序=展示序，改设置下次激活生效）。
- 生命周期：运行态 Inactive/Activating/Active/Stopping/Faulted，事件含目录变更/激活/停止原因/失败阶段 10 种，`Diagnostics()` 给当前态+最近失败。激活时校验工厂表后调 `OnActivate(context)` 一次，退役先销毁实例再 `OnDeactivate`。
- 热重载：无原地 API；等效路径禁用→启用（新 generation）或 `UpgradePackage`。Worker 升级会话内完成（排空旧包、数据副本上探针校验、原子提交、邻居包可保留）；in-process 升级返回 `RestartRequired` 暂存、重启后 `ApplyPendingChanges` 再验应用。升级须同 ID/不同 version/同执行模式，设置按 key+类型+约束兼容保留，数据迁移插件 `OnActivate` 自理且须可重入。

### 1.6 design.md 超前清单（勿当现状）

依赖声明与解析、能力/权限声明与沙箱策略、仓库发现与远程源/更新元数据、内置发布者签名与 `hpk verify`、`hpk check/new/index/test/doctor`、`PluginManagerOptions`/`PlanChangesAsync`、PluginCenter UI 与菜单/命令挂载点、worker 自动重启——均未实现。测试覆盖：无独立 tests/，靠示例端到端脚本（桌面 verify.py 约 1450 行、Android verify_android.py 覆盖填满 4 槽/共享故障恢复/取消/禁用/设置本地化/双模式大流/升级回滚/卸载/profile 重开），CI 只有 prebuilt-hpk 构建。示例：preview 宿主（Photo Studio+CSV）、csv_import 插件（导入导出/进度回调/host service/本地化设置/流/故障注入包）、photo_filters（View 面板）。

## 2. 现 TieHuxer 插件架构（源码为准）

三档治理、目前只有脚本档真执行：脚本档（.t 子集→字节码沙箱，已实现）/组件档（`designer.component` 声明+校验，渲染未做）/原生档（`native` 清单校验有，worker 未做）。不变式：清单数据声明、宿主渲染、清单是唯一入口、批准绑字节+档位+授权、失败局部化点名报。注：33 面审计是执行闭环三件套落地前版本，其中模板拷贝/长按菜单/文件树菜单/动态补全已闭环、host_call 已 27 个，以源码与 PUBLIC-API（SDK v3）为准。

- **包与落盘**：含 `META-INF/program.json` 的目录或 `.rmx/.zip/.hpk` bundle（注意：现 .hpk 只是自有 bundle 后缀，与 PluginKit .hpk 格式不同，迁移时后缀冲突须处理）；上限文件 ≤512、总 ≤64MiB、单文件 ≤32MiB、清单 ≤256KiB；payload 摘要+契约指纹 inspect/install/activate 三处验。minSupport 必须恰为 3，1/2 具名拒绝提示按新体系重写。落盘 `Programs/<id>/`（program.json 真相源+`<名称>.rmx` 本体保留+`package/` 快照）、`plugins/registry.json`（批准状态）、`plugins/data/<id>/`（卸载默认保留）、`plugins/builtin/`、`plugins/dev/` 热重载槽；旧布局拷贝迁移保留回滚。存储根 `/sdcard/AsterIDE`。
- **脚本沙箱**：8 字节定长指令、代码 32KiB/数据 32KiB、每回调 500k 步、深度 64、默认 deadline 5s（动态补全 300ms/50k 步），独立字节码校验器不共用编译器表；子集 v0 无继承/数组/闭包/JNI；影子热重载（新源码编译成功才原子切换，开发模式保存即热交换，沙箱不放宽）。27 个 host_call 白名单唯一出口（诊断/结构化事件、设置、编辑器快照与替换、项目、工作区读写与请求删除 effect、文件树上下文、补全候选），按 7 个服务词表门控；缺列目录/剪贴板/弹窗表单，网络与 shell 不可申请。
- **声明面**：15 扩展点（沿用原版点名 12+新增 domain.panel/domain.home/designer.component），通用 UI 条目 `ui{id,title,icon?,order,group?,content?,when{project_types,file_extensions,requires_selection,target}}`，注册表排序/when 过滤/冲突具名排除/禁用整表退出。已闭环：工程类型/创建字段/模板 files 拷贝（占位替换/穿越拒绝/失败回滚）/运行配置（点选即执行、custom 进沙箱）/三点+长按+文件树菜单（effects 版本校验、删除宿主确认）/设置 schema/静态+动态补全/结构化日志上报。部分：底部页签 list 形态、主页入口 open_page、打开方式/新建选项分发、主动 lint、设计器组件渲染、application 钩子/插件间开放点、工具链执行（非 aster 具名拒绝，待原生档）。
- **内置管理器**：结绳中文系列四类型是真插件包（内嵌清单+main.t，同解析器同注册表同接口），随 APK 内置、插件页不提供卸载项+core 具名拒绝双防线、文件被删逐字恢复、恒启用。剩余差距：构建执行仍宿主直调 aster 载荷、绳包页未插件化、内置 UI 条目与 cn-manager 清单两处来源。
- **SDK v3**：兼容门是 minSupport=3，sdkVersion 记录出处、旧包照常、新建写当前版、打包自动升级、高于宿主拒绝。绳包 `插件SDK/` 只接口声明源码（只读+官方副本校验恢复），插件工程全流程（新建/调试热重载/打包 .rmx 复检）在宿主内完成。陈旧物两处：`plugin-sdk/template` sdkVersion 仍 1、旧示例包与 examples 新包不是同一物，迁移时顺手清。
- **治理**：批准卡绑摘要+档位+授权、服务可逐项关、批准后默认未启用；升级全量重新批准不自动继承新服务；卸载先删 Programs 整树验证消失、失败留 registry 可重试、数据默认保留可选删。插件测试两套（plugin_tests 2125 行+plugin_script_tests 363 行，静态 CHECK 275+46 处），示例插件三套（hello-menu/todo-lint/example.my-plugin SDK v3 四项演示）。

## 3. 逐项映射

### 3.1 可直接换 PluginKit（原生档骨干，现为自研预留/未做）

| 现状 | PluginKit 对应 | 说明 |
|---|---|---|
| 原生档 worker（未做，THP-P3 探针前提） | 4 槽 Service 进程池+socket CBOR+Binder bootstrap+fd 加载 | 最大收益：进程池/故障隔离/取消/升级排空全现成，自研 worker 取消 |
| 原生包安装/升级/卸载/启停（清单校验有、执行未做） | Install/Upgrade/Uninstall/SetEnabled+digest 审批绑定 | 与现批准模型同构（绑字节+模式+授权） |
| 原生档 host services 授权（设计值） | ProvideService+按契约 ID 授权+invocation 校验 | 服务词表映射为契约，见 §3.2 |
| 原生档 settings（现 schema 与 PluginKit 四型同构） | settings schema+revision 乐观并发 | 字段几乎一一对应（title_zh/title→字面或资源引用） |
| 原生插件数据目录/卸载保留删除 | profile 数据目录+PluginDataPolicy | 语义一致 |
| 工具链/语言引擎重活执行（现具名拒绝） | worker 契约调用+流+回调 | 审计 #8/#33 的唯一路，PluginKit 落地后可开 |
| 插件自绘页/复杂表单（现无，审计 #1） | View 返回契约+Lib-RemoteRender | 组件档之外的原生自绘路，须另引 RemoteRender |

### 3.2 需适配层（两边都有、模型不同）

- **声明层↔契约层**：现 15 扩展点+UI 条目+when 是数据声明；PluginKit 只有 point 名+metadata。适配：原生插件包内同时带声明清单（扩展现有 program.json 形态或 plugin.json metadata 承载声明），宿主注册表照旧渲染菜单/工程类型/补全，点击后经 PluginKit 契约调插件执行，effects 仍宿主落笔。声明字段进现契约指纹，PluginKit 指纹管接口签名，两层各验。
- **服务词表↔host service 契约**：7 个 `tiehuxer.host.*` 服务定义为 HPK_REMOTE 接口（diagnostics/editor/workspace/complete/project/designer/progress），批准卡授权子集映射为 InstallOptions.services；但 manifest 不声明所需服务，须从声明清单的 services[] 读出再授予——适配层负责。注意原生代码可绕过授权，授权只作 UX 与误用防护。
- **包格式**：原生档新包用 PluginKit 目录包/.hpk，声明清单作为包内附加文件（如 `tiehuxer.json`）随 digest 一并绑定；现自有 .hpk 后缀与 PluginKit .hpk 冲突，现 bundle 后缀改名或按内容识别分流（PluginKit 本就按内容识别 bundle，宿主 inspect 先分档）。
- **落盘位置**：PluginKit profile 必须 app 私有内部存储（fd dlopen+只读要求，/sdcard 不可行）；现 Programs 在 /sdcard/AsterIDE。适配：脚本/组件档留 Programs，原生档 profile 进私有目录，插件页统一列表合并两处；或全量迁私有（动存储结构承诺，决策 PK-4）。
- **批准/治理 UX**：现批准卡（服务逐项关、默认未启用、升级重批）保留，底层换 PluginManager 调用；原生档批准卡须明示全权限信任（与脚本档文案分开）。
- **设置渲染**：现表单渲染器可复用，数据源换 GetSettings 快照；revision 语义两边一致（已保存未生效）。
- **补全/菜单高频面**：原生档冷首呼百毫秒量级（拉进程+dlopen+activate，未测），补全 300ms deadline 冷 worker 大概率超时。适配：菜单可见性走声明缓存零 IPC；动态补全原生源超时弃权+静态兜底（与现沙箱同策略），或预热保活付常驻内存。设计约束：原生档定位重活，高频面优先声明/沙箱。

### 3.3 PluginKit 没有、须保留自研

- 声明式扩展面全套：工程类型/创建字段/模板拷贝/运行配置/三菜单/文件树/页签/主页入口/打开方式/新建选项/静态补全合并/结构化日志事件——PluginKit 无对应，保留现注册表与渲染。
- 脚本档全套：.t 子集沙箱、27 host_call、影子热重载、手机端插件工程全流程、SDK 绳包。PluginKit 插件只能桌面 C++ 构建，替代不了。
- 内置结绳中文系列管理器：继续脚本档真插件包形态（同接口、禁卸载、删文件恢复）；PluginKit 无内置插件概念，硬迁等于把四类型声明改写成 C++ 且失去声明渲染，零收益。
- 插件页 UI、批准卡、设置表单渲染、诊断/日志事件模型：PluginKit 无 PluginCenter（planned），全保留。
- 签名/验签策略：只有钩子，策略自研（现 digest 批准模型可直接挂钩子）。
- 依赖解析、插件间开放点、仓库/市场：两边都没有，维持登记。

### 3.4 .rmx 兼容与旧插件迁移

- 原版结绳 .rmx（DEX）：与 PluginKit 无一层对齐，本就不兼容（minSupport 1/2 具名拒绝），状态不变。
- 现 minSupport 3 脚本插件：保留脚本档则零迁移、继续安装运行；示例三套与用户已装插件不受影响。
- 若决策全量切 PluginKit（不推荐，见 §6 备选）：脚本插件全部失效，插件开发离开手机，内置管理器重写，声明面重写为契约——等于推翻 P3 以来全部插件投入，换来的只是少维护沙箱。沙箱维护成本低（几何固定、测试齐），不值。
- 原生档新插件：桌面 SDK 发布（hpk_add_sdk 产物+libhpk_runtime.so 副本+契约头），作者 CMake 构建 .hpk；宿主内不提供原生插件构建（载荷无 NDK）。

## 4. 体积/性能/安全影响

### 4.1 集成约束（手动管线）

- **STL 全局切换**：现 `build-apk.sh` 为 `c++_static`，PluginKit Android 硬要求 `c++_shared`（两处 FATAL_ERROR），理由是宿主/worker/插件共享同一 libc++ 实例。切换后 CodeEditor/Lottie/Terminal/WebView/SweetLine 全部随工具链重编，APK 新增 `libc++_shared.so`；libaster 载荷独立进程不受影响。切 STL 须清全部 build 目录（现 configure 只在无 cache 时跑，旧 cache 会静默沿用）。
- **static SDK 重定向**：Android SDK 只有静态档（本地 0.8.0 自建档 282 MB 含调试信息）。PluginKit 新建 `libhpk_runtime.so` 以 WHOLE_ARCHIVE 吞整个 SDK 静态档+`-z global` 统一 RTTI，并 deferred 字符串替换全工程 target 的 HuxerUI 链接为 hpk_runtime——SDK 从「GC 后内嵌 libtiehuxer.so」变「独立 .so 全量保留」，目的是独立构建插件能用宿主没引用的 SDK 函数。未验风险：自建档以何种 STL 构建、档内是否内嵌 libc++ 对象，与 c++_shared 混链可能符号重复/身份分裂；四 Lib 链接形态若含 generator expression 字符串替换可能失效。均为探针项（§6 阶段 0）。
- **Java/manifest 小**：2 个 Java 文件 277 行、无 androidx（LIB-MAPPING 担心的 androidx jar 对 PluginKit 不成立）；manifest 手工合并 4 条 Service（exported=false、独立进程，照抄库 manifest，有 ClipboardProvider 先例）；`MainApplication.attachBaseContext` 先 `PluginKit.initializeProcess`、worker 进程跳过宿主库加载——与现有 HUXERUI_WATCH 分支冲突（watch 从 filesDir load 暂存 app.so，PluginKit 形态须连 runtime/STL 一起暂存或禁用 watch，决策 PK-6）。
- **离线依赖是主要管线工作**：现 CMake `FETCHCONTENT_FULLY_DISCONNECTED ON`；PluginKit configure 要 nlohmann_json tarball、Lib-Archive（钉版与本地克隆不一致）、Lib-Archive 再拉 libarchive/zlib/zstd（默认全开）。按 ThorVG/libvterm 先例逐个预置 `FETCHCONTENT_SOURCE_DIR_*` 核 SHA。`hpk_add_sdk` 发布 SDK 要宿主工具 hpk（prebuilt 指纹须匹配，否则源码构建需 libclang）；一期只做宿主集成可关 generator 推迟。

### 4.2 体积（估算，无实测）

基线 noribbon 24,383,473 B，libtiehuxer.so 未压缩 10.9 MB（deflate 后 4.5 MB，比约 0.41）。PluginKit Android 本体 7 个 .cpp 共 4,248 行+头内联+bridge 165 行，Java 277 行 dex 增量可忽略。nlohmann_json 与 Lib-Archive 现均不在包内（后者明文拒绝）。

| 分项 | raw 估算 | 依据 |
|---|---|---|
| libc++_shared（strip 后）− 静态侧移除 | 净 +0.5~1.0 MB | sysroot 原件 9.3 MB 未 strip，strip 后典型 1.1~1.6 MB（未实测本 NDK） |
| PluginKit 本体+nlohmann 实例化+bridge | +0.4~1.0 MB | 4.4k 行+nlohmann 三处实例化 |
| Lib-Archive 默认形态 | +0.8~2.0 MB | libarchive+zstd+zlib 全开；ZIP-only 配置约 +0.3~0.7 MB（bundle 只需 ZIP 未验、偏离上游默认） |
| libhpk_runtime WHOLE_ARCHIVE 差 | 0~+数 MB，主导项 | 现 SDK 占比未知，全量保留带上未引用子系统 |

合计 raw +1.7~4 MB（不含 WHOLE_ARCHIVE 差）至 +6 MB 以上，APK deflate 后约 +0.7~2.5 MB（+3%~10%），安装后解压按 raw 增。定界探针：单独 WHOLE_ARCHIVE 链接 SDK 静态档成 .so、strip 量体积，一次构建收窄主导项，集成决策前先做。

### 4.3 性能

- 进程池按需启动非常驻；但菜单/补全提供方若长期持句柄，worker（含整套无窗口 Runtime）长期驻留至多 4 个，每 worker 数十 MB PSS 量级（未测）。宿主被杀 worker 靠 Binder death 自杀不留孤儿。
- IPC 小载荷往返亚毫秒~数毫秒（未真机测）；风险在冷首呼（bindService→attach→initialize→dlopen→activate，百毫秒量级）与同包串行排队（长调用堵补全/菜单，取消 5 秒预算超限杀进程连带同槽包）。对策见 §3.2 高频面约束。
- 宿主冷启：attach 先 load 两个新 .so 再宿主库，宿主库新增 NEEDED；净增文件数与 `-z global` 符号解析面，估算毫秒~十毫秒级（未测），无插件也照付。PluginManager 构造与 ApplyPendingChanges 可延后到插件页/首次需要，不进启动路径。

### 4.4 安全

- 信任降级是根本变化：原生插件同 UID、同 SELinux 域，可读写宿主私有目录、任意 syscall/JNI、联网；TieHuxer 持 MANAGE_EXTERNAL_STORAGE，插件因此能读写整个 /sdcard/AsterIDE 及授权范围共享存储。host services 授权可绕过，digest 批准+verifier 钩子是安装时信任决策。对照脚本档：27 host_call 唯一出口、步数/内存/deadline 上限、effects 宿主落笔（删除确认、编辑版本校验），碰不到文件系统与网络本体。原生档补上与原版 .rmx DEX 全权限等价的一档（原生代码甚至更强），安装 UX 必须明示「完全信任」并与脚本档分开。
- 共享槽横向风险：多包共享 worker 进程时任一包可读同进程其他包内存/数据，一包崩溃连带同槽全部。隔离粒度是槽（4）非包；一包一槽则插件 >4 排队或共享，产品决策（PK-5）。
- dlopen/W^X：PluginKit 用 verified fd+`android_dlopen_ext(USE_LIBRARY_FD)` 加载，避开路径命名空间与 TOCTOU，设计对路；但 fd 加载仍要把 app_data_file 映射可执行，targetSdk 36/SELinux 是否放行本地无真机证据（上游 verify_android.py 在某设备跑过，targetSdk/设备未知，不能替代本机判定）。集成约束：profile 必须私有内部存储、安装文件置只读。in-process 模式崩溃即宿主崩、升级须重启，只适合内置可信（本设计原生档默认 worker，in-process 不对第三方开放，沿现 THP-6）。

### 4.5 ABI 脆弱性

runtime identity=SDK 静态档哈希前 24+NDK 版本+ABI+debug/release，任一不等硬拒绝、无兼容 shim、单 runtime 不支持新旧并存过渡。后果：HuxerUI SDK 任何更新（哪怕同版本重编哈希变）、NDK 升级、构建参数变化，已装原生插件集体失效，作者须用新发布 SDK 重编重发；debug/noribbon 双包插件互不兼容，分发双份；第三方无法自建等价 SDK（identity 绑 TieHuxer 这份档），每次发版承担 SDK 发布与生态通知成本；开发需桌面 CMake+C++20+NDK+hpk，与手机 .t 插件用户群错位。对照 .rmx 稳定 Java API 与脚本档 sdkVersion/minSupport 协商，PluginKit 兼容窗口最窄。缓解只有纪律：长期钉死 SDK/NDK、SDK 升级绑大版本事件、identity 不符给具名可懂报错、内置随宿主同编。做不到「升宿主不断插件」——这是用 PluginKit 的长期税，拍板时须认。

## 5. 目标形态（推荐）

```
声明层（保留自研）          执行层
15 扩展点/UI 条目/when  ─┬─ 脚本档：.t 沙箱（保留）        ← 手机端插件、内置管理器
注册表/排序/冲突/渲染    ├─ 组件档：ViewSpec（P4，未做）   ← 设计器组件
批准卡/插件页/设置表单   └─ 原生档：Lib-PluginKit（新）    ← 工具链/语言引擎/自绘页/重活
                              worker 进程池+契约+host services
```

- 原生插件包=PluginKit 目录包/.hpk（plugin.json+plugin.so+resources）+包内声明清单（扩展点/UI 条目/services 申请，宿主自解释，随 digest 绑定）。inspect 先分档：minSupport 3 清单→脚本/组件档现路径；PluginKit 包→原生档新路径。
- 契约面一期只开重活：工具链执行、语言引擎（补全/诊断原生源）、菜单/运行配置 custom 动作、View 面板（若引 RemoteRender）。高频可见性与静态数据走声明。
- host services 契约由 7 服务词表派生，批准卡授权映射；effects 落笔纪律不变（删除确认、编辑版本校验由宿主执行，原生插件返回 effect 描述而非直改——虽可绕过，官方契约如此，示例与文档立规矩）。
- 内置管理器、脚本示例、SDK v3 绳包全部不动；原生 SDK 另行发布（契约头+bindings+libhpk_runtime.so+示例+打包工具说明），与脚本 SDK 并列，版本策略见 PK-7。

## 6. 分期迁移计划

- **阶段 0 探针（决策前置，不动产品）**：① WHOLE_ARCHIVE 链接自建 SDK 静态档量体积+查 libc++ 符号重复/未决+四 Lib 链接重定向是否干净；② 最小宿主真机验 worker 槽位拉起、fd dlopen 私有目录 plugin.so（targetSdk 36）、冷首呼延迟、worker 内存；③ Lib-Archive 许可确认结果。任一探针红灯回决策清单重议（尤其 ① 体积上沿与 ② dlopen）。
- **阶段 1 管线与骨干**：STL 切 c++_shared+清 build 目录全量重编回归（checks+双包+真机冒烟，深浅帧）；离线依赖预置；Java 2 文件+manifest 4 Service+MainApplication 改造（watch 去留按 PK-6）；3 个 .so staging；PluginManager 延后构造；原生档 inspect/批准/安装/启停/卸载接插件页（信任文案分开）；profile 私有目录。验收：示例原生插件（自写最小契约）安装/启用/调用/禁用/卸载真机通，脚本档与内置管理器零回归。
- **阶段 2 契约面**：声明清单格式定版（原生包内）、注册表合并原生声明、菜单/custom 动作契约+effects 落笔、host services 七契约、settings 接现表单。验收：原生示例插件贡献菜单项+设置+工程类型（声明）真机通，删除 effect 走宿主确认。
- **阶段 3 重活面**：工具链契约（非 aster toolchain 从具名拒绝变可执行）、语言引擎原生补全/诊断源（超时弃权策略）、View 面板（RemoteRender 按 PK-8）。验收：示例工具链插件构建一个工程、原生补全源冷/热延迟实测登记。
- **阶段 4 SDK 发布**：hpk_add_sdk 产物打包、示例工程、文档（PUBLIC-API 增原生档章）、identity 不符具名报错、SDK/NDK 钉死与升级窗口规矩成文。验收：桌面按文档从零构建示例 .hpk 装入真机通。
- 每阶段：主机 checks 不回归+新增、双包 md5 后缀全签、虚拟屏真机判定、偏差登记。P4 设计器/Git 与本迁移的排期关系按 PK-9。

备选（不推荐）：全量切 PluginKit、废脚本档与声明层。代价见 §3.4；唯一收益少维护沙箱与声明层，但插件开发离开手机、内置管理器重写、已闭环面全丢。若用户本意是此备选，须明示后另出计划。

## 7. 决策清单（待拍板）

- **PK-1 Lib-Archive 许可**：向作者确认可用 / fork PluginKit 换自研 ZIP 解包（偏离上游、长期维护 fork）/ 等上游换依赖。推荐先确认，确认不了再 fork 且只改 bundle 解包一处。现 CMake 明文拒绝链接的决定引入即推翻，须明示。
- **PK-2 定位**：PluginKit 作原生档骨干+声明层脚本档保留（推荐）/ 全量替换。见 §0/§5/§6 备选。
- **PK-3 信任 UX**：原生档批准卡明示完全信任、与脚本档分开呈现，in-process 不对第三方开放（推荐沿 THP-6）/ 其他。
- **PK-4 落盘**：原生 profile 私有目录+脚本留 Programs 双位置统一列表（推荐）/ 全量迁私有（动 /sdcard/AsterIDE 结构承诺与用户可见性）。
- **PK-5 槽位隔离**：共享槽（PluginKit 默认，>4 包可跑、横向风险明示）/ 一包一槽（>4 排队拒绝）。推荐一期共享+批准卡明示，工具链类重活插件建议独占由宿主调度。
- **PK-6 watch 模式**：PluginKit 构建下禁用 HUXERUI_WATCH / 暂存连 runtime+STL 一起。推荐先禁用登记，watch 非用户面。
- **PK-7 SDK 版本策略**：钉死 HuxerUI SDK+NDK 版本、升级绑大版本+插件重编窗口（推荐）/ 跟随上游勤升（生态反复断）。含 debug/noribbon 双档插件分发口径（对外只认 noribbon/release identity，debug 包装原生插件给具名提示）。
- **PK-8 RemoteRender**：一期引（原生自绘页/面板）/ 二期再说（先重活契约）。推荐二期，一期把骨干与声明合并做实；审计 #1 自绘页需求若急则提前。
- **PK-9 排期**：阶段 0 探针立即（不碰产品代码）/ 排 P4 设计器+Git 之后 / 并行。探针结果决定体积与 dlopen 两项硬风险，推荐探针先行、实施排三项复判收口后。
- **PK-10 .hpk 后缀冲突**：现自有 bundle 后缀改名 / inspect 按内容分流保留双义。推荐按内容分流+新包统一 PluginKit .hpk，现脚本 bundle 仍 .rmx 为主、.hpk 旧包靠内容识别兼容。

## 8. 未验项登记

WHOLE_ARCHIVE 体积实测、自建 SDK 档 STL 构成、fd dlopen 在 NX789J/targetSdk 36、冷首呼与 worker 内存、Lib-Archive ZIP-only 配置可行性、prebuilt hpk 指纹与本地尖匹配、四 Lib 链接重定向干净度、watch 模式实际使用情况。全部在阶段 0/1 以探针或判定关闭，不凭估算实施。
