# 运行配置插件化（2026-12-19）

用户四截图指出：运行配置由插件提供、不用硬编码；Linux/网页误显安卓配置。

## 根因
- `BuiltinRunConfigs()` 四项安卓配置未声明 `project_types`，查询时对所有类型可见；
- 配置表查询写死 `QueryRunConfigs(..., "tiecode.android")`；
- 当前配置全局一份持久化，顶栏标题跨类型串显；
- Linux 构建完成只在构建页打印终端命令，未直接执行。

## 改动
- `RunConfigDecl` 新增 `action` 声明（build_install/build_terminal/build_preview/build_only/designer/custom），清单解析校验+序列化+指纹；旧清单无 action 按 kind 推导。
- 内置中文系列项目管理器按类型声明：安卓 调试打包运行/正式打包运行（build_install）+更新到设计器+还原异常信息；Linux 调试构建运行（build_terminal）+构建二进制文件（build_only）；网页 调试运行（build_preview）。每项 `project_types` 作用域到本类型。
- 宿主零硬编码配置表：按当前工程类型查注册表渲染表/标题/当前标记；当前配置按类型分别持久化（旧单值文件迁移到 tiecode.android）；点选即执行、运行钮执行当前配置，宿主只按 `decl.action` 分发。
- Linux `build_terminal`：构建完成排队终端命令并打开终端页直接执行（`terminal::QueueTerminalCommand`，无会话时新会话打开后执行）；`build_only` 只产出。网页 `build_preview` 构建后预览（既有 LoadHtml 路径改按 action 触发）。
- 面板/三点菜单查询上下文的 project_type 同步改当前类型（原写死安卓）。
- PUBLIC-API §3.2 同步：字段/action 枚举/按类型持久化/内置三类型声明表。

## 验证
- 主机 519 checks 0 failures（core 182 + plugin 211 + terminal 28 + tie_lib 69 + build_log 29）；plugin 新增三类型表精确集合、action 枚举负例、未知类型空表。
- 双包 v1+v2+v3 全签：debug-17053982（24,808,098 B，sha256 877ace2f…）、noribbon-f286cc01（22,788,770 B，sha256 d4e086ee…），载荷复用已发货 staged（REUSE_PAYLOAD 守卫过）。
- 真机三类型判定脚本 `TieHuxer/tools/vd-runconfig.py` 已备（Linux 表/标题/终端执行、网页表/预览、安卓表/标题，自建 RunCfg* 工程清理）；gadget 离线（last_seen 2026-12-18 21:54 CST）未跑，恢复后装 debug 包一键补跑。
