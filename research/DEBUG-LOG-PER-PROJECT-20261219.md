# 日志按项目过滤（2026-12-19）

用户定：日志信息按当前项目获取，不是全部显示。

实施：
- 项目标识 `DebugLogProjectId`（core/debug_log）：`p`+16 hex，FNV-1a-64 over 规范化项目路径；构建时嵌入产物 provider，每条广播（日志/崩溃/重发）带 `project` extra。
- 接收器 DebugLogReceiver：校验 id 格式后写 `app-<id>.log`、验 `token-<id>.txt`（共享+私有双读，legacy token.txt 兜底）；无/非法 id 走旧 `app.log`。崩溃去重文件同样按项目。
- token 改按项目落盘：构建项目 B 不再轮换掉项目 A 运行中应用的 token。
- 日志页只读当前项目 `app-<id>.log`（共享+私有合并），切项目即重读该项目文件；插件诊断（m.app_log）不再混入日志页（仍在插件页签）；清除只删当前项目日志文件。

验证：主机 672 checks 0 failures（core 212，新增项目 id 稳定/互异/路径安全、注入带 project、非法 id 拒绝、按项目 token 文件）。双包 v1+v2+v3 全签：debug-355280f9（25,131,682 B，sha256 37fd2be5…）、noribbon-a1b4acea（23,046,818 B，sha256 6051cbe0…）。真机两项目不串判定见下（补记）。
