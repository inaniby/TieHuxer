# 插件工程类型实施记录（2026-12-19）

用户定：新建工程加插件工程类型开发插件，插件跟着 SDK 迭代。

## 落地形态

- 内置「结绳中文系列项目管理器」清单加第四个 `project.manager`
  「插件项目管理器」：`identifier=tiehuxer.plugin`、`name=插件工程`、
  `category=library`、`build_target=plugin_rmx`、`toolchain=aster`、
  模板 `tieapp_plugin`（插件模板），`create_fields` =
  project_name（我的插件）/ plugin_id（example.my-plugin）/
  plugin_name（我的插件）/ author（作者），`run_configs` =
  plugin-debug 调试运行（action=plugin_dev）+ plugin-pack 打包插件
  （action=plugin_pack），均 build_target=plugin_rmx。
- 清单校验放行：`IsKnownBuildTarget` 加 `plugin_rmx`，run action
  加 `plugin_dev`/`plugin_pack`，两处错误文案同步列全词表。
  `plugin_rmx` 不是 aster `CompileTarget`（`ParseBuildTarget`
  不认），app 分发在构建分发前拦截，永不喂编译器；打开插件工程
  不加载内置基本库（build_target 非 apk_*/linux_elf/webpage）。
- 清单可选 `sdkVersion`（parse/ToJson/契约指纹），宿主常量
  `kPluginSdkVersion=1`（plugin_manifest.h）。SDK 随宿主迭代：
  新工程写入当前版；旧工程（缺字段=0 或低于当前）打包时文本级
  升级写入清单 + `project.meta` 的 `sdk_version` 并在构建日志
  提示（保留清单格式，不做 ToJson 压平重写）；高于宿主具名拒绝
  （先更新宿主）；`sdkVersion=0`/负数清单校验拒绝。兼容门仍是
  minSupport=3，无 sdkVersion 的旧包照常安装。
- 创建模板 `tieapp_plugin`（ProjectStore::CreateProjectDeclared
  特判）：工程根=包根，生成 `META-INF/program.json`（fields 生成
  id/name/vendor，engine script，minSupport 3，sdkVersion 当前，
  extension domain.menu 示例 ui my-action，services
  diagnostics）+ `main.t`（类名=plugin_name 与清单一致，菜单动作
  `诊断.上报信息([[你好，插件！]])`）+ README（SDK 迭代说明）；
  不建 源代码/绳包；`TemplateEntryFile(tieapp_plugin)=main.t`，
  编辑器打开即 main.t（页签名为 main.t）；project.meta 记
  fields + `sdk_version`；plugin_id 创建时校验（小写 ASCII 点分），
  坏 id 具名拒绝不建工程。
- core 新增 `plugin_project.h/.cpp`：
  - `PackPluginProject`：解析清单 → 内置 id 拒绝 → sdkVersion
    升级/拒绝 → 收集工程文件（排除顶层 build/.git/绳包 与
    project.meta，不下降排除子树，符号链接拒绝）→
    WriteZipArchive 写 `build/<id>.rmx` → 产物经
    PluginManager::InspectPackage 复检（失败删产物），返回
    路径+payload digest+文件表+notes。
  - `InstallPluginProjectDev`：打包 → Inspect → Approve（清单
    services 全授予）→ Install → SetEnabled(true) → 入口源码
    同步 `plugins/dev/<id>/main.t` + 写 `plugins/dev-mode=1`
    热重载；内置 id 拒绝（打包层已拒）。
  - CMakeLists 显式源列表加 plugin_project.cpp；
    tools/run-tests.sh plugin tests 链接 plugin_project.cpp +
    project_store.cpp。
- app.cpp `run_compile` 分发 plugin_pack/plugin_dev：保存全部
  标签、构建日志页（tiehuxer.builtin/build）输出 notes/产物/
  摘要、成功/失败通知、ProbeLog
  `plugin_project pack|dev ok= id= rmx= sdk_from= sdk_to=
  upgraded=`，dev 已安装后 RefreshPluginRegistries。
- plugin-sdk 同步：template 清单加 `sdkVersion: 1`；SDK README
  加「插件工程类型」+「SDK 随宿主迭代」两节；template README
  补宿主内开发与 sdkVersion 规则；research/PUBLIC-API.md 补
  四类型、sdkVersion 字段、plugin_rmx、plugin_dev/plugin_pack、
  状态矩阵新行。

## 改动文件

- TieHuxer/src/core/plugin_builtin.cpp（第四类型声明+入口类）
- TieHuxer/src/core/plugin_manifest.h / .cpp（kPluginSdkVersion、
  sdkVersion parse/serialize/指纹、plugin_rmx、plugin_dev/pack）
- TieHuxer/src/core/project_store.h / .cpp（tieapp_plugin 模板）
- TieHuxer/src/core/plugin_project.h / .cpp（新增）
- TieHuxer/src/app.cpp（run_compile 分发、入口页签名）
- TieHuxer/CMakeLists.txt、TieHuxer/tools/run-tests.sh
- TieHuxer/tests/plugin_tests.cpp（计数更新+新测试块）
- plugin-sdk/template/META-INF/program.json、plugin-sdk/README.md、
  plugin-sdk/template/README.md
- research/PUBLIC-API.md、本文件

## 验证（主机）

`tools/run-tests.sh` 全过，624 checks 0 failures：
core 191 / plugin 260 / plugin_script 44 / terminal_pty 31 /
tie_lib 69 / build_log 29。

plugin tests 新增覆盖：内置四类型声明（字段/默认值/模板/
build_target）、plugin 运行配置表（plugin_dev/plugin_pack）、
sdkVersion parse/serialize/指纹/0 拒绝、创建插件工程文件与
meta、坏 plugin_id 拒绝、打包 .rmx 排除项 + InspectPackage
摘要一致、dev 安装启用+services 授予+dev 文件同步+dev-mode+
菜单注册、旧 sdkVersion（缺字段）打包升级写入+提示、高于宿主
拒绝、内置 id 打包/dev 双拒绝。既有计数同步：内置类型 3→4、
内置运行配置 7→9。

## 双包（只构建不装机）

`REUSE_PAYLOAD=1 tools/build-apk.sh`（debug）+
`NO_RIBBON=1 REUSE_PAYLOAD=1`（无缎带），v1+v2+v3 全签
（apksigner verify 过），md5 后缀命名：

- TieHuxer-debug-8898f357.apk：24,935,074 B
  sha256 45965a278261713bab07e22cedf9c710c48c4756bf6f267707d69d056794890d
  md5 8898f35730c5c4191232d86046383c8f
- TieHuxer-noribbon-e44f77a2.apk：22,899,362 B
  sha256 d660fb9febbaf2934f8be394363b1e3c27b3447213caace3e3f67ead7ba810d7
  md5 e44f77a2c4ced40298297a3a25dc5bcd

载荷复用已发货 staged payload（未重编 aster 载荷）。

## 未验项

- 真机未验（按任务只构建不装机，父级另跑）：新建插件工程表单
  四字段渲染/默认值、创建后编辑器打开 main.t、调试运行安装
  启用后编辑器三点菜单出现「我的动作…」且触发通知、改 main.t
  保存热重载、打包插件产物落 build/、构建日志/通知文案、
  ProbeLog plugin_project 行。
- 插件名称含空格等非法类名字符时创建不拦截（类名=plugin_name
  直写），打包清单校验能过但沙箱编译会报——创建表单未加类名
  合法性校验，登记待定。
