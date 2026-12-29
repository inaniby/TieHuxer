# 方案 A 宿主侧 + 构建任务扩展点实施报告（2026-12-23）

## 合并与载荷

- 编译器 `t-native-typed-api-20261223@61bb93c` 快进合本地 main
  （预检：main=115a3cc、领先 1、落后 0，ff）；真机首轮打包实证
  原版形态 + Linux 绳包触发 bool->bool sema 拒绝（上轮载荷
  aster=7a1a363 即绳包修复尖），遂同合已提交的
  `t-native-rope-fix-20261223@7a1a363`（干净合并），本地 main
  尖 **`c59ecc6`**，领先 origin 5、**未推送**。worktree 未提交
  `sema.h` 未动（其内容已由 7a1a363 提交形态进 main）。
- 载荷同步：`aster=c59ecc6+libaster=1e2548baabe15b3e+
  tlb=df7c08c80bcf32fb`，绳包全文件 stdlib-t 79 /
  stdlib-t-linux 10 / stdlib-t-webpage 3。

## 宿主清单（SDK v7）

四扩展点 point 名 / 入口类声明：菜单 `domain.menu`（类
`我的菜单动作 : 菜单动作入口`）、补全
`project.language.engine`（`补全入口`）、工具链
`project.toolchain`（`工具链入口`）、构建任务
**`project.buildTask`**（新点，原生档专属，`构建任务入口`）。
一点一类多项同 class 以 `ui.id`/`build_task.id` 区分（事件内
按动作/任务标识分发）。

构建任务清单字段 `build_task{id,title,anchor
(before_compile|after_package),depends_on,inputs,outputs,
on_failure(fail_build|warn_only)}`，校验：id 小写 ASCII 插件内
唯一、anchor/on_failure 枚举、depends_on 形态（裸 id 同插件 /
`<插件id>/<任务id>`）、inputs/outputs 路径安全（outputs 不得
写 project.meta/project.json/.git/绳包）、须申请
workspace+progress；声明进契约指纹与 ToJson 往返。图计划纯核
`core/plugin_build_task.*`：depends_on 拓扑（声明序稳定）、
成环具名（环路径）、未知/跨锚点依赖具名拒绝、未获批
workspace+progress 具名拒绝、写守卫限声明 outputs（越界写
拒绝，host_call 与 effects 同守卫）。

## 构建任务图

准备工程（保存）→ before_compile 插件任务（depends_on 串行）
→ 编译打包（aster 一次调用）→ after_package 插件任务 →
安装/预览/终端执行。原版同形日志 `任务: 工程 ==> 名称
（耗时 ms）`、inputs 哈希跳过带 `(跳过)`（状态
`build/.tiehuxer-build-tasks.json`，成功才记录，outputs 缺失
不跳）、失败点名停链（warn_only 除外）、取消构建 interrupt
当前任务 worker（Stop + 取消标志）。op=`build_task`，参数与
编译器定型对齐（task_id/class_name/title/anchor/config_id/
config_title/release/project{name,type,path,package_name}/
inputs[]/outputs[]/settings），结果同工具链形解析。

## 模板 / SDK 示例 / 文档

- 模板 `tieapp_plugin_native` 重写原版形态：`我的菜单动作 :
  菜单动作入口` 被点击事件 + `生成构建信息 : 构建任务入口`
  被执行事件（before_compile 示例），清单 domain.menu +
  project.buildTask 两声明，services 含 workspace+progress。
- SDK 示例 `example.t-native-hello` 重写：菜单三项同类分发 +
  `我的补全 : 补全入口` + before/after 两构建任务同类分发 +
  崩溃隔离，sdkVersion 7；主机 aster 编译实证 dynsym 契约三
  符号。
- 补全声明 `原生接口.t`（含嵌入副本同步）：四基类 +
  `扩展点名称` + `插件工具`（15 方法）+ `插件提示` 全局 +
  `构建任务参数/构建任务结果`；旧 typed/字符串形声明保留。
- `plugin-sdk/README.md`、`plugin-sdk/native/README.md`、
  `research/PUBLIC-API.md`（§3.4 构建任务、§7 原版形态+兼容
  说明、SDK v7）同步。

## 主机 checks

`tools/run-tests.sh` 全套 exit 0：core 350 + plugin 362
（含新增构建任务图 15 项）+ script 45 + terminal 31 +
tie_lib 97 + build_log 98 + designer 109 + designer_ui 74 +
git 222 + syntax 24 + csc 83 + native 87 = **1,582 checks，
0 failures**。

## 双包

- debug `TieHuxer-debug-f25045fa.apk` 30,507,512 B sha256
  `20bdc121af3dbdfaf0bf8d588421855cfaa3644b1d445acf2ceba6ac3311e968`
- noribbon `TieHuxer-noribbon-7b049624.apk` 27,062,776 B
  sha256 `4c0fb2829dce1147c31ae28d6dd950d43bc095db1d0f6c3699877cf86c41f520`
  （零注入核查：libtiehuxer.so strings TieHuxerProbe=0、
  csc_bridge=0）
- 首版双包（载荷 61bb93c）debug-14bdf0c2/noribbon-76a6271c
  已被 c59ecc6 版取代，勿用。

## 真机判定（包锁 judge，虚拟屏，主屏未抢）

debug-f25045fa 装机，脚本 `tools/vd-original-form1223.py`，
bundle `dist/vd-bundles/bundle-originalform1223.tgz` sha256
`e11a23f8af6689cb3190e10485554cb42cbe1fff1718fbbcfc773f9afcb717eb`。

| 项 | 结果 |
|---|---|
| create_native_template_ui | PASS |
| original_form_materialized（清单/源码原版形态、sdk_version=7） | PASS |
| plugin_pack_ok（.rmx 含 plugin.so、契约三符号） | PASS |
| plugin_dev_install_enable | PASS |
| menu_invoke_original_form + toast「你好，原版形态」 | PASS |
| create_android_project | PASS |
| build_tasks_before_after | 产物实证 PASS（plugin-gen.txt 含锚点 before_compile、plugin-after.txt 打包后检查、状态文件双任务哈希已记）；判定项因 logcat 探针行在安装弹窗长等中轮转丢失记 FAIL，非产品失败 |
| android_apk_artifact | PASS |
| second_build_ok | PASS（build_done ok=1） |
| build_tasks_skip | mtime 实证 PASS（两 outputs 停在首构建 10:02、第二构建 10:08 未重写）；判定项同探针丢失记 FAIL |
| failure_plugin_reinstall | PASS |
| failure_build_stops（build_done ok=0） | PASS |
| failure_named_stop_chain（build_task done ok=0 + 停链） | PASS |
| old_typed_reinstall + menu_invoke_old_typed + toast | PASS |

判定脚本已改两项为产物/mtime 证据（bundle
`bundle-originalform1223b.tgz` sha256
`50718e06a5342db9bfc951ccae862104c6a1390a35f89723e6749c26c4a7491e`，
路径 `TieHuxer/dist/vd-bundles/`），但其 fetch 触发执行风险
检查，按任务约定停下报需确认项，未解包未复跑整轮。
清理：判定工程/插件已删（Projects 只剩用户原有三项）、
adbd tcp 恢复 -1、判定锁释放（free）。
