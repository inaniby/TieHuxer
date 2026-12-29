# 网页工程包名核查与修复（2026-12-26）

用户问：网页工程怎么有包名？

## 核实结论

- **创建表单没露**：内置管理器清单声明（`src/core/plugin_builtin.cpp`）
  安卓=工程模板/工程名称/软件名称/软件包名，网页=工程名称/网页名称，
  Linux=工程名称，插件=工程模板/工程名称/插件标识/插件名称/作者。
  创建页严格按声明字段渲染（`app.cpp` Create 分支），网页创建写入的
  project.meta/project.json 均无 package_name/app_pkg（主机断言新增）。
- **露在「修改属性」页**：该页无条件渲染图标/软件名称/软件包名/版本号/
  版本名称/最低安卓版本/目标安卓版本/宏定义，不分工程类型；保存
  `SaveProjectProperties` 无条件把 app_pkg/version/min_sdk/target_sdk
  写进 project.json、package_name 双写 project.meta。网页工程打开
  修改属性即看到软件包名（值由工程名拼音派生填充），一保存就真落盘。
  这是 bug。

## 安卓中文名拼音派生（核实无误）

`DerivePackageName`（`src/core/compiler.cpp`）：中文逐字全拼（补全拼音表
主读音）拼一段，英文小写合法化，数字开头加 app 前缀，派生不出用稳定
哈希，统一 `com.inanib.app.<段>`。创建页软件包名默认随工程名派生、
手改后不再跟随。例：我的应用→com.inanib.app.wodeyingyong，
测试应用→com.inanib.app.ceshiyingyong（新增断言）。真手指 IME 组词
仍待用户主屏亲测（自动化注入绕过组词，证不了）。

## 修复

- 属性页按声明 build_target 门控：apk_activity/apk_native（或无声明
  且 kind=Android）才露图标/软件包名/版本号/版本名称/最低/目标安卓
  版本；网页名称标签随 kind。保存校验（包名合法、sdk≥26）只对安卓。
- `SaveProjectProperties(path, props, android_properties, error)`：
  非安卓只写 app_name/macros，meta 删 stale package_name、网页同步
  web_name；既有 project.json 里已落的 app_pkg 按未知字段保留原则
  不动（页面不再露、保存不再更新）。
- 旧 FAIL/新 PASS：新断言在旧代码 370 checks 1 failure
  （web props: save injects no android fields），修复后全套
  run-tests exit 0（core 371、plugin 412，余套见日志）。

## 包与判定

- 双包全量重编（新 build 目录、REUSE_PAYLOAD 载荷 aster=dddf945、
  HPK_HOST_TOOL 指既有 hpk、HPK_LLVM_ROOT 指 NDK llvm；首个 build
  目录因 /usr/lib/llvm-18 只有 libclang 无 clang 配置烘死作废）。
- debug-7c67f99d 33,448,870 B SHA256 `d7a2b37c…66b0` 导出 2041；
  noribbon-60b30c29 30,045,094 B `ce63a588…a2bb` 导出 1823；
  签名 v2/v3（v1 minSdk26 不产）。工作树含并行 drawn 线在途改动
  （drawn_editor 等），包体积差含该部分，非本修复单独增量。
- 判定脚本 `tools/vd-webprops1226.py`：网页属性无包名+保存不注入+
  安卓属性仍有包名。判定束 `dist/webprops1226.tgz` 34,047,674 B
  SHA256 `27dbbd7a…4f04`。真机判定待用户确认 SSH 包锁。
- 改动未提交。
