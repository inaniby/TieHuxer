# 插件开发 SDK（TieHuxer，SDK v8）

脚本档插件用结绳语法 `.t` 子集写，宿主编译成沙箱字节码热
重载，包形态仍是 `.rmx`、不变、不进 PluginKit；原生档骨干
已迁 Lib-PluginKit（原生 SDK v8）：新 C++ 插件对
`native/pluginkit/` 发布包构建 `.rmx`（PluginKit 原生包，
内容为根 `bundle.json` + `targets/`），旧 C ABI/.t 原生
`.rmx`（SDK v7 作者面，内容为 `META-INF/program.json`，
见 `native/README.md`）宿主安装时自动桥转换、不用重写
不用重打包。原生档批准即完全信任，4 槽共享 worker
进程、一包崩溃连带同槽包。包后缀已统一为 `.rmx`、按
内容识别：根 `bundle.json` + `targets/` 是 PluginKit
原生包，`META-INF/program.json` 是脚本/旧原生包；旧
`.hpk` 与新包同内容、改名 `.rmx` 即可，`.hpk` 仍兼容
导入。.t 原生工程打包直出 PluginKit 原生形态 `.rmx`（宿主内打包盖宿主桥与 cpp_abi），不再产旧形态等桥转换；作者面不变。

- `SCRIPT-SUBSET.md` —— 子集语法、沙箱几何、宿主调用白名单
- `宿主接口.t` —— .t 接口声明库（宿主调用声明形态）
- `template/` —— 插件模板工程（新建即能写）
- `tools/pack-plugin.py` —— 打包工具（清单自检 + .rmx + 摘要）
- `native/` —— 原生档契约头 + 示例插件（C ABI v1，SDK v7；
  `原生接口.t` 为 .t 原生补全声明：四入口基类/扩展点名称/
  插件工具/插件提示/构建任务参数结果）
- `native/pluginkit/` —— SDK v8 PluginKit 发布源（README/
  PACKAGING/示例；可分发 tarball 由
  `../TieHuxer/tools/publish-pluginkit-sdk.sh` 组装）
- 公开接口全表：`../research/PUBLIC-API.md`
- 示例：`../TieHuxer/examples/plugins/hello-menu`（菜单动作）、
  `../TieHuxer/examples/plugins/todo-lint`（lint）、
  `../TieHuxer/examples/plugins/example.my-plugin`（SDK v3 执行
  闭环四项：长按菜单/文件树菜单/模板拷贝/动态补全）

## 插件工程类型（宿主内开发，推荐）

宿主「新建工程」有**插件工程**类型（内置管理器声明
`tiehuxer.plugin`）：填工程名称/插件标识/插件名称/作者即生成
与安卓/Linux/网页同架构的插件工程（`源代码/初始代码.t` + `绳包/` +
根 `META-INF/program.json` + README），编辑器直接打开 `源代码/初始代码.t`。运行配置两项：

- **调试运行**（`plugin_dev`）：打包 → 批准（清单 services）→
  安装启用 → 同步入口到 `plugins/dev/<id>/main.t` 并开启开发
  模式，改 `源代码/初始代码.t` 保存后热重载。
- **打包插件**（`plugin_pack`）：产出 `build/<插件标识>.rmx`
  （排除 `build/`、`.git/`、`绳包/`、`project.meta`），可分发、
  可在插件页导入批准安装。

本目录 `template/` 与宿主内插件模板同形，可作离线参照。

工程内 `绳包/插件SDK/` 只含 `lib.json` + `源代码/宿主接口.t` +
`源代码/原生接口.t`
（接口声明进补全关联，与安卓/网页/Linux 基本库绳包同形）；
本文档与示例后续发官网，不进绳包。绳包只读：编辑器禁改，
构建/打开时与内嵌官方副本校验恢复。

## SDK 随宿主迭代

SDK（模板 + `宿主接口.t` + 清单 schema）跟宿主一起迭代，版本
记在清单可选字段 `sdkVersion`（宿主常量 `kPluginSdkVersion`，
当前 7：v2 结构化日志事件，v3 执行闭环，v4 原生档执行层，
v5 host-service 七词表，v6 原生补全/工具链，v7 .t 原版形态
+ 构建任务扩展点；原生 SDK v8 是 PluginKit 发布包版本、
与 `sdkVersion` 不同计数，`kPluginSdkVersion` 未随之升 8，
新 PluginKit `.rmx` 不写 `sdkVersion`、认 `cpp_abi`）：新建插件工程写入宿主当前版；旧工程打包时宿主自动把
`sdkVersion` 升级写入当前版并在构建日志提示；记录版本高于宿主
的工程打包具名拒绝（先更新宿主）。兼容门仍是 `minSupport=3`，
`sdkVersion` 是出处记录：无此字段的旧包照常安装。
