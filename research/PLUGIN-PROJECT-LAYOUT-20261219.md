# 插件工程架构对齐 + 改名（2026-12-19 12:10/12:13 用户定）

用户截图：插件工程源码在根目录 `main.t`，要求「源码也放到源代码目录，
跟 Linux、安卓、网页工程一样的架构」；补：工程类型名称改「结绳插件工程」。

## 改动

- 新建插件工程与其它类型同骨架：`源代码/main.t` + `绳包/`（打开时物化
  `绳包/插件SDK`）+ 根 `META-INF/program.json`（`main: "源代码/main.t"`）
  + README + `.gitignore`（忽略 `/绳包/插件SDK`）。
  `TemplateEntryFile(tieapp_plugin)="源代码/main.t"`，编辑器打开即入口。
- 工程类型显示名 `插件工程` → `结绳插件工程`（identifier `tiehuxer.plugin`
  不变，旧工程 meta/运行配置不受影响；内置管理器描述同步）。
- 打包：树原样入 `.rmx`（排除 build/.git/绳包/project.meta 不变），
  产物含 `源代码/main.t`，清单 main 指向它，InspectPackage 校验通过。
- 调试运行/热重载：入口按清单 main 读 `源代码/main.t` 同步到内部
  `plugins/dev/<id>/main.t`（沙箱 dev 槽路径不变），保存源代码/main.t
  后触发即热重载。
- 旧工程迁移 `MigratePluginProjectLayout`：打开工程与打包前自动执行——
  根 `main.t` 移到 `源代码/main.t`、清单 main 文本改写（保留作者格式）、
  状态/构建日志提示；已迁移为 no-op；根与源代码各一份时具名拒绝不覆盖；
  无清单/清单不合法时 no-op，由打包具名报错。通用第三方插件包根目录
  `main.t` 形态仍合法（只迁插件工程）。
- SDK 模板 `plugin-sdk/template/` 同步：`源代码/main.t` + 清单 main；
  PUBLIC-API / plugin_sdk_content / plugin-sdk README 同步。
- 判定脚本 `tools/vd-pluginproj.py` 同步：类型名「结绳插件工程」、
  创建后断言源代码/main.t 在、根无 main.t、清单 main 正确。

## 验证

- 主机 648 checks 0 failures（199+265+44+31+80+29；新增迁移 5 项：
  旧布局打包迁移、产物路径、双份拒绝、no-op、清单 main 断言）。
  改名后 plugin tests 265 复跑 0 failures。
- 双包 v1+v2+v3 全签（apksigner --min-sdk-version 18 三项 true）：
  - debug `TieHuxer-debug-b0376807.apk` 25,107,106 B
    sha256 e3e39c3981616ee1810dcc613c7ffd34e78e3db83e16320adf5e80dc872ea07b
  - 无缎带 `TieHuxer-noribbon-11934e07.apk` 23,018,146 B
    sha256 04df4aa5d69351ac330333777b7dede44b5b7171df96e21aafee144dd93fcfe3
  - 构建须 BUILD_DIR=build-android-sl2 / build-android-sl2-noribbon
    （默认 build-android 缓存仍指旧 SweetLine 克隆，provider 2.0 头找不到）
    + REUSE_PAYLOAD=1。
- 真机判定未跑：debug 包上传时服务重启、结果未知，按规矩未擅自重试。
  判定工具包 `dist/vd-pp2-tools.tgz` 已备
  （sha256 df589f349dbef7fed4c15abbd76234cdaa6288dfe274a4e6a93e0beff7215971）。
  待用户批准重新上传后：装 debug-b0376807 虚拟屏跑 vd-pluginproj
  （结绳插件工程类型/创建架构/调试运行/菜单/热重载），另建议把手机上
  现有旧插件工程打开一次验迁移（根 main.t → 源代码/main.t）。
