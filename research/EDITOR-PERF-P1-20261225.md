# 编辑器/高亮 P1：rich 解耦（2026-12-25，主机轮）

承 P0 真机判定：切标签变好、滚动持平、打字变差（janky 24→52，
1439 行样本），探针 `rich_avg_us=271432`。根因：rich 与 stage1
同在 WorkerSequence 串行 + 同一把 mutex；每 settled 修订全文档
bracket guides + folds 重算（SweetLine Budget 只限 frontier
advance，O(N) 扫描本身无界），打字时 stage1 排在 rich 后面。

## 实施

### rich 解耦/合并（src/editor/sweetline_provider.cpp）
- stage1 发布后立即返回；rich+exact 收敛改投递合并槽，
  100ms 去抖、600ms 最大延迟，专用线程执行（receiver 按
  providers.h 可跨 ProvideDecorations 保留，过期 Accept 下游丢弃）。
- 新请求覆盖 pending 槽（coalesce），序号过期在每族前检查并
  中止；打字连发只付 stage1，rich 只在停顿后跑最新一份。
- exact 收敛 chunk 预算 15ms×16 → 6ms×8，chunk 间查过期。
- 探针扩：rich_runs/rich_skipped/bracket_avg/fold_avg/adorn_avg，
  rich_avg 改按实际执行次数（P0 按全部请求稀释）。

### rich 增量
- 结构中性编辑（单行纯插入、无括号/换行/作用域关键字、非
  列 0 缩进）保留全文档 folds/bracket-guides 缓存，rainbow
  只查扩展视口（上游形态）；结构编辑才全文档重算。
- token adornments 行文本懒取：仅含 word/comment/string/url
  token 的行才拷贝行文本。

### provider 按文档缓存（审计 P1）
- DocState LRU-4：编辑期按 document_generation，切回标签按
  fingerprint（内容未变）复用 analyzer+缓冲+folds/guides；
  stale-session 防串保留。引擎/语法共享不重编译。

### 补全增量（src/editor/completion_provider.cpp）
- 删每请求全文 GetText+FNV：指纹门（字节长+行数+采样行+
  光标行）未变不拷贝；提取结果未变不重建索引（方法体内
  打字不再每键拷全部绳包候选进新索引）。
- 绳包两级 stamp：廉价 stat stamp（2s 节流）未变返缓存，
  变化或 60s 兜底才 recursive 深扫。
- 权衡：同字节长且只改未采样非光标行的编辑漏检到下一次
  长度/行数/采样/光标行变化；绳包深层外部改动最迟 60s 感知
  （编辑器内绳包只读，启停/物化写 registry ≤2s 感知）。
  CompletionContext/Document 无 revision 可用（已查 API）。

## 判定（待用户确认 SSH 包锁）
- 脚本 tools/vd-editorp1.py（同 P0 三场景）：先旧包
  debug-80d8a698 后新包对照打字/滚动/切标签 gfxinfo +
  editor_perf（rich_runs/skipped 与分族均值）。
- 主机数字不冒充真机帧时；打字是否回落以真机为准。

## 主机证据（2026-12-25）
- run-tests 全套 exit 0（syntax 32、designer 133、designer ui 190、
  git 222、csc 83、native 78、plugin_kit_bridge 75、
  plugin_kit_legacy 103、drawn 57 等 0 failures）。
- 双包：debug-c9d929e2 33,652,835 B SHA256 87a1047a…29af7；
  noribbon-f1b3caa7 30,253,083 B SHA256 a1132393…327f；
  签名 v2/v3 true、v1 minSdk26 不产；载荷 aster=f1a6e52 不变。
- 打包偏差：完整 build-apk 卡 hpk host tool（VM 缺 llvm-18
  clang-c，同 P0）；两 TU 手动编译+link.txt relink（其余对象
  沿 P0）+换 so 重签，导出 2041 守卫内。完整构建未跑通如实登记。
