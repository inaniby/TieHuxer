# 编辑器/高亮性能源码审计（2026-12-24，只读）

对照：Lib-CodeEditor 本地尖 `ae0e3b4` 的 `examples/preview`（app.cpp 1604 行、sweetline_provider.cpp 732 行）与 TieHuxer 接法（app.cpp 编辑器段、editor/sweetline_provider.cpp 790 行、completion_provider.cpp 313 行）。未改代码、未占真机锁。

## 结论先行

examples 看过且 Tie 的 provider 就是从它改的（文件头自述），但改的时候把上游最关键的性能骨架换掉了：上游是零拷贝快照 + 全程 worker + 分析内分阶段发布；Tie 是全文拷贝建档 + 小文件 UI 线程同步分析 + 全部族算完才分阶段交付。性能差主因在接法不在库。

## 逐项差异

| 面 | examples 上游 | TieHuxer 现状 | 代价 |
|---|---|---|---|
| 文档接入 | `SnapshotLineSource` 直背 CodeEditor O(1) COW `DocumentSnapshot`，按行/切片读，零拷贝 | `sl::Document(document_key, context.document.GetText())` 全文拷贝建档（provider:276）；大文件窗口化才 GetRangeText 切片 | 每次重建 O(文件) 拷贝+建行表；切标签/指纹变必付 |
| 线程 | 恒 `worker_.Run`，UI 线程零分析 | ≤2000 行且 ≤512KB 走 inline fast path 在 UI 线程同步 Analyze（provider 末段） | 绝大多数日常文件打字/滚动帧内做高亮，直接掉帧；当初为首帧有色引入 |
| 发布 | 分析内分阶段 Accept：stage1 视口语法+缩进（APPROXIMATE、budget 6000）先出，再富装饰、EXACT 精修 | `Analyze()` 全族算完返回一个 result，再 DeliverStages 切三批 | 首批延迟=全族总耗时，分阶段只剩应用顺序、没有提前量 |
| 预算/取消 | 每查询 Budget+cancelled 原子+stop_callback，滚动可打断 | 仅 bracket budget 20000，其余 analyzeRange/indent/fold 无预算，stop 只在入口查 | 快速滚动时旧请求算到底，mutex 串行堵新请求 |
| 缓冲复用 | highlight/indent/fold/bracket 四个 result buf 成员复用 | 每请求新建 vector/map 全族结果，token 三遍扫描（syntax/highlight/诊断各扫一遍 slice，TokenLiteral 每 token 从行首重算 UTF-16→byte） | 帧内分配+重复扫描，中文行尤甚 |
| Provider 实例 | 按 sample.id 缓存 provider（provider_cache map），切回不重建引擎/分析器 | 全局单 provider 单 analyzer 单 mutex，document_key 恒 "main.t"，靠指纹判文档切换 | 切标签必重建档；多文档请求互相串行；语法恒 tiecode（java/cpp 只作嵌入导入） |
| 折叠 | 全文 fold 缓存、25k 行上限、增量失效 | 每请求 folds 缺失时 analyzeIndentGuides 全窗口/全文重算 ReplaceAll | 大文件滚动反复付全量 |
| 补全 | demo provider 轻量 | 每请求 DecodeUtf8 整行、文档变更 GetText 全文 FNV 哈希、绳包目录 recursive_directory_iterator 扫描（2 秒节流）、索引重建 | 打字补全路径含全文拷贝+哈希+文件系统扫描 |
| 宿主重组 | options 按 sample 构造、provider 缓存 | 每 bump 重建 EditorOptions+Theme+字体、SetDocument/SetRegistry/SetProjectPath 每渲染调用；app.cpp 12,050 行单体 bump 全屏重组 | 编辑器外壳重组与编辑帧竞争；language_configuration 已修指针稳定是先例，其余未修 |
| 主题/字体 | EditorTheme::Dark/Light 预置、MapleMono 资源字体一次加载 | TieEditorTheme 每渲染构造、ConsolasFamily 每渲染取 | 小额但每帧 |

## 热点排序（证据强度）

1. UI 线程同步分析（≤2000 行）——打字卡顿第一嫌疑，代码实证。
2. 全文 GetText 拷贝建档+单 provider 切标签重建——开文件/切标签卡顿。
3. 全族算完才发布+无预算取消+mutex 串行——滚动高亮跟不上、旧帧堵新帧。
4. token 三遍扫描+TokenLiteral O(列) 重算+每请求全族分配——中文长行放大。
5. 补全全文哈希+目录扫描——输入时周期性顿挫。
6. 宿主全屏 bump 重组+options/theme 每渲染重建——外壳帧成本。

## 优化分期（插件迁移完成后）

- P0 骨架对齐上游：SnapshotLineSource 零拷贝接入、恒 worker、分析内三阶段发布、Budget+取消、result buf 复用、单遍 token 扫描带行游标。预期打字/滚动/切标签三项同时改善，风险中（provider 重写大半，保留窗口化大文件策略与嵌入语法）。
- P1 实例与缓存：provider 按文档/语言缓存（上限淘汰）、fold 缓存增量失效、补全改增量哈希/索引与目录监听替代扫描。
- P2 宿主重组收敛：options/theme/font 稳定化（同 language_configuration 先例）、编辑器子树隔离 bump、SetDocument 等只在变化时调用。
- 每期带帧时证据：同文件同操作录屏帧时曲线+首帧有色时间，对照上游 preview 同文件表现，不靠主机绿灯。

## 未核实

未跑真机帧时、未 profile；热点排序为源码证据推断，P0 开工前先录基线（打字/滚动/切标签三场景帧时）再动手。
