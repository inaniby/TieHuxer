# 统一插件包后缀与 .t 直打原生包（2026-12-25）

用户 2026-12-24 定「等全部迁移完成后，再统一由 .t 进行设计
开发」，PluginKit 四期迁移完成后于 2026-12-25 批准实施。

## 口径

- 后缀统一 `.rmx`，按内容识别，后缀不决定形态：
  - 根 `bundle.json` + `targets/<target>/` = PluginKit 原生包
    （旧 `.hpk` 同内容，改名 `.rmx` 即可，`.hpk` 仍兼容导入）；
  - `META-INF/program.json` = 结绳清单包（脚本档进沙箱；
    旧原生 sdkVersion≤7 安装时桥转换，存量不重打包）；
  - 根 `plugin.json` = PluginKit 目录包；
  - 两形态并存 = 形态冲突具名拒绝；都不认 = 具名拒绝
    （「改后缀不能转换形态」）。
- `.t` 原生工程打包直出 PluginKit bundle 形态 `.rmx`：
  桥 `plugin.so` + 入口 `resources/legacy.so` + 声明
  `resources/tiehuxer.json`（kind `tiehuxer-declaration`，
  无旧包来源记录）+ 资源索引，包成 `bundle.json` +
  `targets/android-arm64-v8a/`；盖宿主桥与 cpp_abi（与新
  C++ 包同口径，包与宿主构建身份绑定）。不再产旧原生包、
  安装不走桥转换、不建注册表条目。调试运行经 PluginKit
  直装启用（授权 = 清单 services），无热重载不变。
- 清单 sdkVersion 升 8 作新一代标记（旧原生 ≤7 桥转换
  判定不变）；打包旧工程自动升级记录并提示，既有口径。
- 新 C++ 包产出命名改 `.rmx`（variants 脚本、SDK 文档）；
  判定脚本同步。

## 实施面

- 核心：`core/plugin_package_kind` 内容识别（只列条目不解包）；
  `PrepareDirectNativePackage` 与旧转换共用组装、生成门与
  声明 kind 分开；`BuildKitBundleEntries` 按 Lib-PluginKit
  ReadPackage digest 口径（plugin.json/plugin.so/resources/**
  的 path\0hex 记录）生成 bundle.json。
- 路由：插件页导入卡、系统选择器、中心菜单、应用内文件
  浏览器、`.rmx`/`.hpk` 文件关联全部走 `RoutePluginImport`
  内容识别；旧 import 目录候选兼容。
- 打包：原生工程（.t 构建或预编 plugin.so）直打包，缺桥/
  cpp_abi 具名失败不回退旧形态；脚本工程形态不变。

## 主机证据

- run-tests 全套 exit 0：15 套 2,107 checks 0 failures
  （plugin 410 含内容识别四形、直打包 bundle/声明/缺桥具名
  失败、dev 直装无注册表条目）。
- 双包全量重编（新 build 目录，REUSE_PAYLOAD 复用载荷
  aster=dddf945；HPK_HOST_TOOL 指既有 hpk、HPK_LLVM_ROOT
  指 NDK llvm）：见判定束记录。

## 真机判定（待用户确认 SSH 包锁）

- `tools/vd-unifiedrmx.py`：typed `.rmx` 导入批准安装启用
  调用、形态冲突具名拒绝。
- `tools/vd-hostnative1222.py`：.t 原生工程打包直出 bundle
  `.rmx`、调试运行直装、菜单调用。
- 旧原生 `.rmx` 桥转换回归：`tools/vd-pluginkit3.py` stage d。
