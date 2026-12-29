# 编辑器/高亮 P2：stage1 等锁与 bracket 整文档扫描（2026-12-25，主机轮）

承 P1 真机配对判定：rich 323→123ms 解耦达成，但打字帧时配对
持平略差（janky 145→157），stage1_avg 20→59ms、max 1.04s，
bracket 族 96ms 占 rich 大头。P2 查这两项 + 审计 P2 宿主重组。

## 根因（源码实证）

1. **stage1 计时含等锁，且等锁是真的**：`AnalyzeAndPublish`
   的 t0 在 `lock_guard(mutex)` 之前；rich 线程整 job 持同一把
   mutex。P1 把 rich 挪到专用线程只解耦了 worker 序列，没解耦
   锁——stage1 仍排在 rich 后面。更糟：序号 bump 在锁内，
   rich 的 stale 检查根本看不见等待中的 stage1，取消信号
   （本地 atomic）也只在 rich 自己轮询时才置位。
2. **bracket 整文档扫描不查预算**：SweetLine
   `DyckStructureTree::queryBracketPairs` 主扫描循环
   （dyck_tree.cpp:1486 起）无 budget/cancel 检查，只有开头的
   `advance()` 尊重预算。1439 行整文档查询 = 逐行 readLine
   拷贝 + scanLineBrackets，20ms 预算形同虚设，实测 96ms。
   结构编辑（打括号/换行）使 guides 缓存失效后，每次 settled
   都付整文档扫描，且全程持 stage1 的锁。
3. 指南构建在同一计时内：std::map<pair> 键 + 每 distinct
   开括号行 GetLineText 全行拷贝数缩进。
4. 宿主：TieEditorTheme 每渲染重建（预置主题 + 12 次
   DefineTextStyle + override 解析）；SetRegistry 每渲染推送。
   库侧 SyncOptions 按值比较、相等不重 ApplyTheme，所以宿主
   项省的是构造/推送，不是 ApplyTheme，不夸大。

## 实施

### provider（src/editor/sweetline_provider.cpp）
- stage1 请求在拿锁前 bump 序号并置 `rich_cancel`；rich 全部
  预算（exact/refresh/视口 bracket/fold）直接 poll 该标志，
  打字到达时 rich 在预算轮询粒度内中止，不再等族结束。
- 整文档 bracket 指南/fold 重算移到 rich 线程自有第二
  analyzer+source，**不持 stage1 mutex** 执行；完成後短锁
  发布缓存（revision 仍当前才发布，scroll-only stage1 不丢
  成果），过期则丢弃 Accept。视口族（rainbow/adorn/exact）
  仍在锁内、预算受控。
- 指南构建改 unordered_map + 缩进只读 256 列切片。
- 探针拆分：stage1_wait_avg/max、stage1_work_avg、
  bracket_query_avg、bracket_build_avg、bracket_whole_runs
  （旧字段保留，判定脚本兼容）。

### 宿主（src/app.cpp，审计 P2）
- EditorTheme 按 (dark, editor_colors) 缓存在 Model，变化才
  重建；SetRegistry 只在快照指针变化时推送（tracker 持有
  shared_ptr 防地址复用误判）；ConsolasFamily 缓存命中不再
  每调用构造 Monospace 回退。
- SetProjectPath/SetDocument 核实已有内部守卫，未改；残差：
  SetProjectPath 按值传 string 每渲染一次路径拷贝。

## 判定（待用户确认 SSH 包锁）
- 脚本 tools/vd-editorp2.py（同 P1 三场景）：旧 P1fix
  debug-0c82ffa9 先录打字帧时，再新包配对对照 +
  editor_perf 新拆分字段。预期看 stage1_wait 是否塌陷、
  bracket_query 是否仍 ~96ms 但不再堵 stage1、打字 janky
  配对差值。主机数字不冒充真机帧时。

## 主机证据（2026-12-25）
- run-tests 全套 exit 0，15 套合计 2,095 checks 0 failures
  （core 365/plugin 400/designer 133/designer ui 190/git 222/
  syntax 32/csc 83/native 78/bridge 75/legacy 103/drawn 134 等）。
- 双包全量重编（新 build 目录 build-android-editorp2 /
  -noribbon，完整 build-apk.sh，REUSE_PAYLOAD=1 复用已暂存
  载荷 aster=dddf945；禁止手动 relink 两 TU——P1 崩溃教训）：
  debug-5cbbf4b3 33,354,662 B SHA256 51d4d02c…dc0c，导出
  2041；noribbon-a919f908 29,950,886 B SHA256 9d069f18…8879，
  导出 1823。签名 v2/v3 true、v1 minSdk26 不产。
- 判定束 dist/editorp2-bundle.tgz（old=P1fix 0c82ffa9、
  new=P2 debug-5cbbf4b3、vd-editorp2.py）SHA256 7c69e1c4…b036。
- 改动未提交：src/editor/sweetline_provider.cpp、src/app.cpp、
  tools/vd-editorp2.py、本报告。
