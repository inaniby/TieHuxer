# 编辑器/高亮 P3：切标签变差与 bracket 整文档扫描（2026-12-25，主机轮）

承 P2 真机配对判定：打字 janky 118→58、p90 36→21ms（锁解耦
生效），滚动变好；切标签 janky 34→50、p90 27→32ms 变差；
bracket_query_avg 约 301ms、whole_runs=17（1439 行样本）。

## 根因（源码实证）

1. **切标签击败 P1 指纹缓存**：`SelectDoc` 按指纹选中既有
   DocState，但新 `document_generation` 使 `same_doc=false`，
   `AnalyzeAndPublish` 于是重置 folds/bracket_guides 并新建
   analyzer；rich 随即整文档重算 bracket+fold。每次切标签都付
   整文档扫描 + 整表发布，P1「指纹复用」实际只复用了空壳。
2. **整文档 bracket guides 是 Tie 自加**：上游 Lib-CodeEditor
   examples 的 provider 只发视口 rainbow，不发 bracket guides。
   Tie 的 `queryBracketPairs(0, total_lines)` 主扫描循环
   （dyck_tree.cpp queryBracketPairs）逐行 readLine 拷贝 +
   scanLineBrackets，不查 budget/cancel，1439 行实测均值
   301ms（debug）；建出的整表 guides 又被渲染器每帧全表遍历
   （render_composer.cpp getBracketGuides 循环）。

## 实施（src/editor/sweetline_provider.cpp）

- **切标签保留**：rich settled 成功后记录扩展指纹（FNV-1a，
  行数+字节数+64 行等距切片，rich 线程锁外计算）。新一代
  generation、text_changes 为空、采样指纹与扩展指纹都相等
  时判定为未改动文档返回：保留 analyzer、folds、
  whole-analyzer 状态，只收养 generation/revision，
  `perf_tab_preserved` 计数。结构编辑清扩展指纹；中性编辑后
  未等 rich settled 就切走则保留不命中、退回旧路径（正确性
  不依赖保留命中）。
- **guides 视口化**：删除整文档 bracket 查询与 guides 缓存。
  一次 expanded-range `queryBracketPairs`（6ms budget +
  rich_cancel）同时喂 rainbow 与 guides；
  `BuildBracketGuides` 增加 close token 贡献（partner 为
  父开括号），视口上方开、视口内关的 guide 不丢。guide
  完整包住视口且视口内无 token 时，由 stage1 indent guide
  在同列覆盖。整文档剩余工作只有 folds（上游形态），且被
  切标签保留覆盖。
- 探针新增 `tab_preserved`、`guides_avg`；
  `bracket_whole_runs` 保留字段恒 0，判定脚本兼容。
  判定脚本 tools/vd-editorp3.py 探针整行输出（P2 截末 200
  字符丢了 stage1_wait/work 拆分）。
- syntax 检查更新：queryBracketPairs budget 计数 2→1，新增
  无整文档 bracket 查询、扩展指纹保留两断言（34 checks）。

## 主机证据（2026-12-25）

- run-tests 全套 exit 0，15 套合计 2,097 checks 0 failures
  （core 365/plugin 400/designer 133/designer ui 190/git 222/
  syntax 34/csc 83/native 78/bridge 75/legacy 103/drawn 134 等）。
- 双包全量重编（新 build 目录 build-android-editorp3 /
  -noribbon，完整 build-apk.sh，REUSE_PAYLOAD=1 复用载荷
  aster=dddf945；禁止手动 relink——P1 崩溃教训）。VM 丢
  llvm-18 且 apt 锁被他线占用：HPK_HOST_TOOL 指既有 hpk
  二进制、HPK_LLVM_ROOT 指 NDK llvm（clang 21 + libclang +
  resource headers）完成全量构建，如实登记。
- debug-f60c4475 33,354,662 B SHA256 408e9467…a3b0d，导出
  2041；noribbon-946000f9 29,946,790 B SHA256 8ec91b10…9f19，
  导出 1823。签名 v2/v3 true、v1 minSdk26 不产，包内
  VERSION aster=dddf945 已核。
- 判定束 dist/editorp3-bundle.tgz 67,177,455 B SHA256
  a3594977…c466（old=P2 debug-5cbbf4b3、new=P3
  debug-f60c4475、vd-editorp3.py、SHA256SUMS）。

## 判定（待用户确认 SSH 包锁）

同 P2 三场景配对：旧 P2 先录、再新包。预期看切标签 janky/
p90 是否翻正、tab_preserved>0、bracket_whole_runs=0、
bracket_query_avg 从 301ms 塌到视口量级、打字不回归、
括号/折叠帧有色。主机数字不冒充真机帧时。
