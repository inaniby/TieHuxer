# TieHuxer 原生插件 SDK（SDK v7 作者面；v8 执行骨干见 pluginkit/）

> SDK v8 起原生档执行骨干换 Lib-PluginKit：新 C++ 插件看
> `pluginkit/README.md`（PluginKit `.rmx`/typed 契约/cpp_abi）；本文的
> C ABI 与 .t 原版形态作者面不变，旧包宿主自动桥转换。

本文是旧原生 `.rmx` 的作者面（SDK v7）：一个 arm64 `.so` +
声明清单，契约是纯 C ABI，不绑 C++ STL、不绑 HuxerUI SDK，
插件可用 C 或 C++ 写（自带静态 STL），出口只有两个必填
C 符号（+ 一个可选 set-host）。**也可以用 .t 写（零 C 概念，
见下「.t 写法」）**：编译器把契约模板合成同样的 C ABI 出口。
执行骨干已迁 Lib-PluginKit（SDK v8）：这类 `.rmx` 安装时
宿主自动桥转换（桥 `plugin.so` + 旧库改名 `legacy.so` +
业务声明进 `resources/tiehuxer.json`），在 PluginKit worker
执行——4 个 Service 槽位、多包共享进程，一包崩溃连带同槽
包报 `WorkerExited`（下次调用重拉），不再是一插件一进程。
**新 C++ 插件不要再按本文的旧形态打包**（后缀同为
`.rmx`，靠内容区分），对 `pluginkit/` SDK v8 构建
PluginKit `.rmx`（根 `bundle.json` + `targets/`，typed
契约优先、`cpp_abi` 兼容门，见 `pluginkit/README.md`；
旧 `.hpk` 同内容改名 `.rmx` 即可、仍兼容导入）；本文
形态（`META-INF/program.json`）只作存量兼容；.t 原生工程
在宿主内打包已直出 PluginKit 原生形态 `.rmx`（见下「.t
写法」），桌面手工 zip 旧形态仍可导入桥转换。

## 信任边界（先读）

worker 与宿主同 UID、同 SELinux 域，可读写宿主可达的全部文件
并可联网。**这是故障隔离，不是安全沙箱**；批准卡明示完全
信任与共享槽连带。需要沙箱隔离请用脚本档（`.t` 子集字节码，
`.rmx` 形态不变）。

## 契约

见 `tiehuxer_native.h`（随 SDK 发布，唯一契约头）：

- `tiehuxer_native_query_v1()` 回报 `abi_version=1` 与插件 id，
  须与清单 `id` 一致，否则拒绝加载。
- `tiehuxer_native_call_v1(op, params_json, out, out_cap)`：
  阶段 1 宿主 op 为 `menu_action`，params 含
  `qualified_id/class_name/project_type/file_extension/`
  `selected_text/target_rel_path/target_kind/settings{}`（设置
  为生效快照）；返回 0 且 out 写 JSON 对象，
  `{"message":"..."}` 显示为动作通知；非 0 时 out 写错误文案。
- 限额：params ≤128 KiB、结果 ≤220 KiB、wire ≤8 MiB、默认
  deadline 5 s。崩溃连带同槽包报 `WorkerExited`，宿主具名
  报告、下次调用重拉；超时按 deadline 具名失败。
- 阶段 3 补全源：清单 `project.language.engine` 声明
  `dynamic:true` + capabilities 含 `completion`，编辑器补全时
  宿主以 op `completion` 调用（params 前缀/文件/行列/settings，
  deadline 300ms，超时/故障静默弃权同脚本档）；回调内
  `complete.context` 读实时查询（仅补全回调，菜单/工具链调用
  具名拒绝）；返回 `{"items":[{label,detail?,insert_text?,
  kind?}]}` 与内置/静态合并排序去重。
- 阶段 3 工具链：清单 `project.toolchain` 声明 `tool:"<id>"`
  （原生档专属，id 小写 ASCII 非 aster）；运行配置/工程类型
  声明 `toolchain:"<id>"` 时宿主分发到该插件 op
  `toolchain_build`（params 工程/目标/动作/output_dir/
  sources/settings，deadline 10 分钟），不回退 aster；
  diagnostics/progress 回调流式进构建页，返回
  `{"ok":bool,"output_path"?,"artifact_path"?,
  "runnable_path"?,"diagnostics":[...],"log":[...]}`（路径
  工程相对，宿主校验后才安装/预览/终端执行）。
- 阶段 2 host-service：可选导出
  `tiehuxer_native_set_host_v1(host)`，调用期间
  `host->call(op, params_json, out, cap)` 回调宿主。七词表 op
  与清单 `services` 对应（diagnostics/progress/workspace/
  complete/editor/designer/project，op 全表见契约头注释），
  逐次按批准授予子集校验、未授予具名拒绝（授权只防误用，
  原生代码可绕过）。effects 宿主落笔：replace_selection
  文档版本校验、request_delete 宿主确认、write_text 安全路径
  原子写；结果 `{"effects":[...]}` 同纪律（≤16 条）。

## 清单

`.rmx`（`minSupport: 3`）内 `META-INF/program.json`：
`engine:"native"`、`target:"android-arm64-v8a"`（一包一 ABI）、
`page_size:"any"`、`execution_modes:["worker_process"]`、
`main:"plugin.so"`，扩展点/UI 条目/services/settings 与脚本档
同形（见 `research/PUBLIC-API.md`）。安装时宿主自动桥转换
进 PluginKit 包管理（批准与授权继承、不重批；已装旧插件
宿主升级后启动批量重转换），作者不用改清单、不用重打包。

## 构建示例

```sh
NDK=$HOME/workspace/toolchains/android-sdk/ndk/29.0.14206865
$NDK/toolchains/llvm/prebuilt/linux-x86_64/bin/aarch64-linux-android26-clang \
  -O2 -shared -fPIC -o example.native-hello/plugin.so \
  example.native-hello/plugin.c
(cd example.native-hello && zip -r ../example.native-hello.rmx \
  META-INF/program.json plugin.so)
```

`example.native-hello/` 是验收物：语言引擎动态补全
（原生动态补全/原生静态符号）、工具链工程类型
（example.native-hello.type + 原生工具链构建配置产出
build/toolchain-native-hello/native-hello-output.txt）、
「原生设计器快照」菜单项回调 designer.snapshot；编辑器三点菜单
「你好原生…」读 greeting 设置返回问候语；「原生崩溃隔离
测试」故意 abort 验证宿主存活；「原生 host 服务演示」
回调 project.info/progress/diagnostics 并经 workspace
write/read effects 写读 `native-hello.txt`；「原生替换选中
文本」result effect 替换；「原生请求删除演示文件」走宿主
确认删除。清单申请七个 services，批准时可取消勾选验证
未授予具名拒绝。插件页导入 `.rmx` → 批准
（完全信任+共享槽文案）→ 宿主自动桥转换 → 启用 → 编辑器
菜单执行。宿主内不提供 C 原生构建（无 NDK 载荷），桌面
构建后导入；此 `.rmx` 构建命令只作存量/验收复现，新 C++
插件走 `pluginkit/README.md` 的 PluginKit `.rmx` 流程；.t 原生可在
宿主内用插件工程构建（见下）。

## .t 写法（原版形态，零 C 零 JSON，SDK v7）

入口类自命名 + 继承声明基类（一扩展点一类，可多类多文件，
任一子集），宿主回调是事件，宿主能力走全局 `插件提示()` 与
`插件工具.*`；`@插件配置.*` 注解只作校验、清单为准（扩展点
注解须与继承基类一致，`ID` 须与清单 `id` 一致）：

```t
@插件配置.ID([[example.my-plugin]])
@插件配置.扩展点(扩展点名称.编辑器菜单)
类 我的菜单动作 : 菜单动作入口
    事件 我的菜单动作:被点击(参数 : 菜单动作参数)
        变量 项目 : 项目信息 = 插件工具.取项目信息()
        插件提示([[你好，]] + 项目.名称)
    结束 事件
结束 类

@插件配置.扩展点(扩展点名称.构建任务)
类 生成版本号 : 构建任务入口
    事件 生成版本号:被执行(任务 : 构建任务参数) : 构建任务结果
        插件工具.报告进度([[生成版本号]], 50)
        返回 构建任务结果.成功()
    结束 事件
结束 类
```

四扩展点（清单点名 / 基类 / 事件）：

| 清单点 | 基类 | 事件 | 结果形态 |
|---|---|---|---|
| `domain.menu` | `菜单动作入口` | `被点击(参数: 菜单动作参数)` | 无返回值，`插件提示`/写/删/替换收 effects 宿主落笔 |
| `project.language.engine` | `补全入口` | `补全事件(参数: 补全参数, 结果: 补全结果)` | 结果对象参数 `添加候选…` |
| `project.toolchain` | `工具链入口` | `构建事件(参数: 工具链参数, 结果: 工具链结果)` | 结果对象参数，置 `是否成功/消息` |
| `project.buildTask` | `构建任务入口` | `被执行(任务: 构建任务参数): 构建任务结果` | 返回 `成功()/成功消息(消息)/失败(消息)` |

- 一点一类、多菜单项/多构建任务在事件内按 `参数.动作标识` /
  `任务.任务标识` 分发（清单同 point+class 可重复声明不同
  `ui.id`/`build_task.id`）。入口实例每次调用新建，字段不跨
  调用保留。`插件入口/项目组件` 生命周期未接原生执行层，写了
  具名报错。
- `插件工具` 15 方法：`取项目信息/取项目设置/报告进度/通知/
  上报诊断/上报位置诊断/读取工作区文本/写入工作区文本/
  请求删除工作区文件/取工作区目标/取选中文本/取文档文本/
  替换选中文本/取补全上下文/取设计器快照`（+`抛出异常`），
  逐次按批准授予子集校验、未授予具名拒绝。菜单事件内写/删/
  替换收 effects（删除宿主确认、替换版本校验纪律不变），
  事件外即时执行。
- 构建任务清单声明（宿主不执行代码即可排任务图）：
  `{"point":"project.buildTask","class":"生成版本号","build_task":
  {"id":"gen-version","title":"生成版本号","anchor":"before_compile",
  "depends_on":[],"inputs":["源代码/初始代码.t"],
  "outputs":["build/version.txt"],"on_failure":"fail_build"}}`。
  `anchor` 只有两个真实边界 `before_compile`（aster 调用前）/
  `after_package`（产物生成后、安装前）；`depends_on` 为任务
  id 或 `<插件id>/<任务id>`，只定序同锚点，成环/未知/跨锚点
  具名拒绝；`inputs` 宿主哈希决定跳过（日志
  `任务: 工程 ==> 名称(跳过)`），写文件限声明 `outputs`
  越界具名拒绝；`on_failure` 为 `fail_build`（默认，失败点名
  停链）/`warn_only`；须申请并获批 workspace+progress。
  任务图：准备工程 → 前置任务（depends_on 串行）→ 编译打包
  （aster 一次调用）→ 后置任务 → 安装/预览/终端执行；每任务
  日志 `任务: 工程 ==> 名称（耗时 ms）`，取消构建中断当前任务调用。`构建任务参数` 字段：`任务标识/类名/标题/
  锚点/工程名称/工程类型/工程路径/包名/配置标识/配置标题/
  是否正式版/输入列表+输入数量/输出列表+输出数量/设置`。
- 兼容：旧 typed 固定类形（`类 原生插件` + `@静态 菜单动作/
  补全/工具链构建` 返回结果对象 + `原生宿主` 具名方法）与旧
  字符串形（`调用(操作, 参数): 文本` + `原生宿主.调用`）保留
  兼容、照常安装运行；新工程用原版形态。类型化形态同样可用
  `插件工具/插件提示`。
- 构建：宿主内新建「结绳插件工程 → 原生插件模板（.t）」
  （模板即原版形态菜单+构建任务示例），运行配置「调试运行/
  打包插件」调载荷 aster `build-t --so --soname plugin.so
  --native-plugin <id> --rope <基本库目录> 源代码/*.t -o
  plugin.so` 后直打包 PluginKit bundle 形态 `.rmx`
  （`bundle.json` + `targets/android-arm64-v8a/`，桥
  `plugin.so` + 入口 `resources/legacy.so` + 声明
  `resources/tiehuxer.json`，盖宿主 cpp_abi；源码不进包，
  清单 sdkVersion 升 8）；调试运行经 PluginKit 直装启用、
  无热重载，不再产旧形态、不走安装时桥转换。桌面构建见
  `build-t-native-hello.sh`（`$ASTER` 指 aster 二进制）。
- **信任边界与 C 档相同**：worker 同 UID 完全信任、4 槽共享
  进程崩溃连带，故障隔离不是安全沙箱。产物是统一 `.rmx`
  的 PluginKit 原生形态（按内容识别 `bundle.json`）；存量
  旧形态 `.rmx`（`META-INF/program.json`，sdkVersion≤7）
  仍自动桥转换。
- 示例 `example.t-native-hello/`：菜单问候/host 回调/崩溃隔离
  + 补全 + before/after 两构建任务；清单申请 project/
  progress/workspace/diagnostics/complete 五个 services。
