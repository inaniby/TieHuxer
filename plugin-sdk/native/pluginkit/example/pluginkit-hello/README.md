# pluginkit-hello（SDK v8 typed 示例）

新 C++ 原生插件最小示例：声明 typed 菜单动作点
`tiehuxer.menu-action.typed`，实现
`TypedMenuAction::Run(MenuActionRequest)` 返回类型化
`MenuActionResult`（message 带 action 标识与 pid，effects
由宿主落笔）。宿主同族优先 typed 工厂、回退桥工厂；旧
C ABI/.t 原生 `.rmx` 走桥转换，不用按本例重写。脚本档
不进 PluginKit。包后缀已统一 `.rmx`、按内容识别：本例
产物是 PluginKit `.rmx`（根 `bundle.json` + `targets/`），
脚本/旧原生 `.rmx` 认 `META-INF/program.json`；旧 `.hpk`
同内容改名 `.rmx` 即可、仍兼容导入。

构建与打包：对 SDK v8 发布包构建（`TIEHUXER_SDK` 指
发布目录、`HUXERUI_HOME` 指 HuxerUI SDK、NDK r29、
`ANDROID_STL=c++_shared`、Release 与 SDK 身份一致），
`hpk_add_plugin` 自动盖章 `cpp_abi`，目录包再用
`hpk bundle` 打 `.rmx`。完整步骤见 SDK 根
`../../README.md`「桌面从零构建 .rmx（PluginKit 原生包）」，
清单字段见 `../../PACKAGING.md`。

装入：`.rmx` 放 `/sdcard/AsterIDE/import/`，插件页候选
点导入 → 批准（完全信任 + 共享槽：4 个 worker 槽位
多包共享进程，一包崩溃连带同槽包报 `WorkerExited`）
→ 启用 → 插件页「测试调用」验证。`cpp_abi` 与宿主不
逐字相同会在 inspect 具名拒绝，报错并列两串身份，按
提示用同版 SDK v8 重编（debug 身份只装 debug 宿主，
对外只认 release/noribbon 身份）；文件选择器直选
`.rmx` 按内容识别，旧 `.hpk` 仍兼容导入。本例无业务
声明文件，以 PluginKit 目录行呈现（启停/测试调用/卸载）；
带 `resources/tiehuxer.json` 声明的新包菜单/工程类型/设置按声明渲染，申请的宿主
服务在批准卡逐项勾选（见 PACKAGING.md 业务声明节）。

**与宿主仓示例已同步**：本目录是发布脚本组装 tarball
的来源，`hello.cpp`、`plugin.json.in`、`CMakeLists.txt`
与宿主仓 `TieHuxer/examples/pluginkit-hello/` 同为 typed
形且内容一致；改一处时须同步另一处。
