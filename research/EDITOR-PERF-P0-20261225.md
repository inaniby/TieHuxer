# 编辑器/高亮 P0 骨架对齐（2026-12-25，主机轮）

按 `research/EDITOR-PERF-AUDIT-20261224.md` P0：零拷贝 snapshot + 恒 worker +
分阶段发布 + 预算取消 + 缓冲复用。真机判定待用户确认（SSH 包锁排队），
帧时前后对照以真机 `editor_perf` 探针 + 判定脚本三场景为准，本文主机
数字不冒充真机帧时。

## 基线（改前录）

主机 microbench（同语法 tiecode.json+java/cpp、同一样本、O2、N=30 中位，
60 行视口；旧=Document 全文拷贝+DocumentAnalyzer 全族，新=LineSource+
Analyzer query 分阶段）：

| 场景 | 旧 2101 行 | 新 2101 行 | 旧 21001 行 | 新 21001 行 |
|---|---|---|---|---|
| 重建+首帧 | 4734µs | 5267µs* | 10198µs | 5005µs |
| settled 请求 | 3185µs | stage1 5314µs | 10195µs | stage1 4545µs |
| 编辑 | 2778µs | 2315µs | 3046µs | 2729µs |

\* 新重建含 bench 自备行存储拷贝，真机 snapshot O(1) 无此项；2101 行
stage1 不比旧全族快——语法本身重（60 行中文长行），P0 的收益不在
单次分析绝对耗时，而在：①分析恒在 worker，打字/滚动帧内零分析
（旧 ≤2000 行 UI 线程同步，2101 行样本旧 settled 3.2ms 主机 O2，
真机 Debug -O0 放大数倍直接吃帧）；②stage1 先发布，rich 家族
（bracket 全文/fold/词高亮）不再堵首帧；③预算+取消，快速滚动旧
请求可打断不堵新请求；④切标签/重开无全文拷贝建档（21001 行
重建 10.2→5.0ms，文件越大差越大）；⑤缓冲复用+单遍 token 扫描。
真机帧时基线未录（判定轮同脚本先装旧包 debug-69a39cec 录三场景，
再装新包对照；或以 editor_perf 探针 stage1/rich 均值对照）。

## 实施（src/editor/sweetline_provider.cpp 重写）

- `SnapshotLineSource` 背 CodeEditor COW `DocumentSnapshot`，核心
  `sl::Analyzer`（`createAnalyzer(syntax, source)`）；删 owned
  `sl::Document`/`DocumentAnalyzer`、窗口化 Rebuild、GetText 全文拷贝。
- 恒 worker：删 ≤2000 行/512KB inline fast path（Emscripten 无
  pthread 仍内联）。
- 分阶段发布：stage1 扩展范围（visible+overscan）APPROXIMATE
  queryHighlight（budget 6000µs）+queryIndentGuides（4000µs）先
  Accept；stage2 settled rich（rainbow/bracket guides/folds/词
  高亮/TODO/色块/链接）；stage3 advanceHighlight 分块（15000µs×16）
  精确收敛后 EXACT refine。旧 DeliverStages 全族算完切三批已删。
- 每查询 Budget + `cancelled` 原子 + stop_callback；applyEdits
  local budget {32 行, 2000µs}。
- highlight/indent/fold/bracket 四 result buf 成员复用；token
   adornments 单遍 + Utf16LineCursor 单调游标（旧三遍扫描+
  TokenLiteral 每 token 行首重算已删）。
- 保留：嵌入 @code java/cpp 语法、指纹 stale-session 防串、
  bracket guides（≤20000 行全文 query 按 revision 缓存，>20000
  视口范围、guides 止于范围边，同旧窗口化口径）、folds（≤25000
  全文缓存，>25000 本地范围）、max_line_bytes=16384、tab_size=4。
- 探针：`editor_perf requests/stage1_avg_us/stage1_max_us/
  rich_avg_us/lines` 每 50 请求 stderr 一行，供真机对照。

## 偏差/未做

- P1（provider 按文档缓存、补全增量哈希/目录扫描）、P2（宿主
  options/theme 稳定化、全屏 bump 收敛）未做，按审计分期。
- stage1 APPROXIMATE 首帧多行构造可能短暂不精确，stage3 收敛
  refine；冷跳大文件同上游口径。
- 真机帧时（打字/滚动/切标签）未判，待确认装机包锁判定。
