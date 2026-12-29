# SweetLine 2.0.0 升级评估（主机文本评估，2026-12-18）

## 结论先行

**建议升级，但分两步、单独分支、网页轮收尾后再上真机；不要直接替换。**
2.0.0 是引擎重写级大版本（API 全面破坏性变更），架构正对我们记录的两个
SweetLine 大文件问题（视口跳滚 O(视口末行)+全行跨度缓存、patch 到 EOF
重建行度量）。CMake 接入面不变，破坏面集中在
`TieHuxer/src/editor/sweetline_provider.cpp`（548 行）一处。
横滑回跳是 Lib-CodeEditor 侧 bug，SweetLine 升级**不修**，宿主 50ms
workaround 必须保留。

**未完成项（安全检查拦截）**：新版克隆触发执行风险检查，按规则在用户
明确批准前不能编译/运行新版代码、不能在克隆内跑 git。因此本报告的
兼容判定是**头文件/CMake/语法 JSON 文本比对**，主机编译探针与 100 万行
计时对照**尚未实测**，计划见 §6，需用户批准后执行。下文所有性能数字
均为上游自述（Apple Silicon、cpp.json），非本机、非 tiecode 实测。

## 1. 版本与来源

- 现行：SweetLine 1.3.2，本地克隆 `~/workspace/projects/SweetLine`
  HEAD `d4b0d08`（tag 1.3.2）；TieHuxer CMake 以
  `TIEHUXER_SWEETLINE_DIR` 指向该克隆，FetchContent 本地 SOURCE_DIR，
  链接 `SweetLine::sweetline_static`，选项
  TESTS/SHARED/JNI/WASM/APPLE_FRAMEWORK 全 OFF、STATIC ON。
- 新版：tag `2.0.0` = `0d0868064a4571406db9f5d4fd640dd27ce61b6b`
  （与 release 页 Notes 的 Commit 一致），已克隆到新目录
  `research/sweetline-2.0.0-eval/SweetLine-2.0.0/`（detached HEAD，
  depth 1），上游旧克隆工作树未动。
- Release 说明只有打包信息（native SDK zip、各平台预编译、SHA256SUMS），
  **无 changelog**；变更内容只能从 README_zh / docs/zh / 头文件读。
  我们走源码 FetchContent，不用预编译包，release 资产与我们无关。

## 2. 2.0.0 改了什么（据 README_zh、docs/zh/engine_comparison.md、头文件）

- 词法：多级调度——O(1) KeywordTable、预确定化 ASCII TokenDfa、
  `delimited` 原生扫描器（字符串/注释）、首字节分发、Oniguruma 回退；
  PDA 状态栈（push/pop/onLineEndPop，64 层）；`keywords`/`delimited`
  声明式原语进语法 JSON。
- 增量：只缓存行尾状态 **4 字节/行**（ChunkedStateTable，2048 行分块
  懒分配），token 按视口生成、不再缓存全部行跨度；`Budget`
  （行数/字节/微秒/原子取消）+ `HighlightMode::APPROXIMATE`
  （默认回看 64 行近似出帧）→ EXACT 前沿推进；编辑尾部收敛复用。
- 结构：Dyck Monoid B-Tree，O(log N) 任意距离括号匹配、视口彩虹
  括号与缩进引导线，独立于高亮推进（advanceStructure）。
- 文档：内置 `Document` 改 1024 行分块、O(1) 局部 patch、保留
  LF/CRLF/CR；新增零拷贝 `LineSource` 接口对接宿主 PieceTree/Rope。
- 列坐标：每次查询可选 `ColumnUnit`（UTF8_BYTES / UTF8_CODEPOINTS /
  UTF16_CODE_UNITS）；输出扁平 12 字节 `Token{start,length,style_id}`，
  可复用 `HighlightResult` 缓冲。
- 安全护栏：`AnalyzerConfig::max_line_bytes` 默认 16384（超长行截断
  高亮）、`regex_retry_limit` 默认 100000。
- src/ 结构重排：旧 bracket_pair/foundation/indent_guide 消失，
  新增 analyzer/chunked_state/document/dyck_tree/engine/lazy_dfa。
  确认是重写，不是增量修补。

上游自述性能（Release -O3，Apple Silicon，cpp.json，
tests/large_file_perf_test.cpp 的 perf_report 口径）：100 万行
（28.93 MB）零拷贝打开 0.361 ms、首屏 50 行 0.130 ms、跳文件末尾
APPROXIMATE 0.088 ms、全量精确状态扫描 92.156 ms（10.85 M 行/s）、
第 10 行单字符 applyEdit 0.004 ms、Dyck 全量构建 84.294 ms。
**tiecode.json 规则形态（大量中文标识符正则+前后顾）与 cpp.json 不同，
这些数字不能平移，只能作量级参考。**

## 3. 兼容判定

### 3.1 CMake / 构建接入：文本层面不变

- 选项名全同（SWEETLINE_BUILD_TESTS/SHARED/STATIC/ANDROID_JNI/
  WASM_EMBIND/APPLE_FRAMEWORK），C++17 不变，
  `SweetLine::sweetline_static` alias 仍在
  （cmake/SweetLineTargets.cmake），oniguruma 仍走 3dparty 预编译。
- 即 TieHuxer CMakeLists 只需改 `TIEHUXER_SWEETLINE_DIR` 指向与注释
  版本号。**未实测**：Android arm64 交叉编译、静态库合并、.so 体积
  变化都要探针编译后才知道（§6）。

### 3.2 C++ API：全面破坏，provider 必须改写

现行 provider 用到的旧 API 在 2.0.0 全部消失或改名：

| 旧（1.3.2） | 新（2.0.0） |
|---|---|
| `#include <sweetline/highlight.h>` | `<sweetline/sweetline.h>`（highlight.h/foundation.h 已删；新增 analyzer/document/engine/types/syntax.h） |
| `HighlightEngine` + `registerStyleName(k,id)` | `Engine` + `registerStyle(k,id)` |
| `compileSyntaxFromJson(json)` | `compileJson(json)`，返回 `SharedPtr<const Syntax>`，失败**抛 `SyntaxCompileError`**（provider 现无 try/catch，必须加，否则语法错误变崩溃） |
| `engine->removeDocument(key)` / `loadDocument(doc)` | 无注册表；`createDocumentAnalyzer(doc)`（按 `document->uri()` 路由，key 现为 `"main.t"` 可路由）或更稳的 `createDocumentAnalyzerByName("tiecode", doc)`；返回 `UniquePtr<DocumentAnalyzer>`（旧为 SharedPtr） |
| `Document::getLineCount()/getLine(i).text` | `lineCount()` / `lineText(i)`（string_view） |
| `analyzeLineRange(range)` → `SharedPtr<DocumentHighlightSlice>`，`lines[].spans[]` 为 `TokenSpan{range,style_id}` | `analyzeRange(range, unit, mode)` → 值语义 `HighlightResult`，`tokensOfLine(i)` 为扁平 `Token{start,length,style_id:uint16}` |
| `analyzeIncrementalInLineRange(range,text,visible)` | `patchAndAnalyzeRange(range,text,visible,unit)` |
| `analyzeIndentGuidesInLineRange(range)` → SharedPtr | `analyzeIndentGuides(range)` → 值语义 `IndentGuideResult`（guide_lines 字段基本同名，新增 branches/continues_*） |
| `analyzeBracketPairsInLineRange(range)` → `BracketPairResult/LineBracketPairs` | `analyzeBracketPairs(range,unit)` → `BracketResult/LineBrackets`，`BracketToken{range,partner_range,depth,kind,state}`（旧 match_state 改名 state，枚举值同义） |

改写量估计：provider 548 行中约一半是映射逻辑（样式注册、span→
Decoration、TODO/颜色/URL token 扫描、窗口化），映射骨架可留，
SweetLine 调用与 token 遍历全换。注意三处语义坑：

1. **列单位**：Lib-CodeEditor 列坐标是 UTF-16 code unit。旧 SweetLine
   列是字符（codepoint）口径，BMP 中文与 UTF-16 恰好一致、emoji
   不一致——现行代码实际靠 BMP 等价在跑。新 API 必须显式传
   `ColumnUnit::UTF16_CODE_UNITS` 给 analyzeRange /
   patchAndAnalyzeRange / analyzeBracketPairs（patch 的输入 range
   也是 CE 的 UTF-16 列），否则 emoji 后全部错位。连带
   `TokenLiteral` 现按字节下标切 `line.text`，改 UTF-16 后须按
   UTF-16 列走 UTF-8 换算字节偏移（或单独用 UTF8_BYTES 再查一遍，
   不推荐）。
2. **analyzeRange 默认 EXACT**：冷跳远端视口仍会把精确前沿从 0
   推进到视口末行——只是每行只存 4 字节状态、不缓存 token，
   代价从旧版 10.1 s/+400 MB（50 万行，HUXERUI-ISSUES 实测）
   降到状态扫描量级。要首帧即出须显式 `HighlightMode::APPROXIMATE`
   （回看 64 行，多行字符串/注释内可能近似错，settled 后 EXACT
   修正），或走核心 `Analyzer::queryHighlight` + Budget 分片推进。
3. **max_line_bytes 默认 16384**：超长行 16 KB 后无高亮（旧版无此
   截断）。CE fa275be 支持多 MB 单行编辑；是否接受截断换防卡顿，
   或设 `AnalyzerConfig::max_line_bytes=0` 保持旧行为，须显式决定，
   不能默认吞下。

### 3.3 syntaxes/tiecode.json：建议随引擎一起换新版

- 宿主现行副本 `TieHuxer/resources/raw/syntaxes/tiecode.json`
  与旧克隆 syntaxes/tiecode.json 逐字节相同（16723 B，md5
  50c60752…）。
- 2.0.0 的 tiecode.json 已改写：字符串/长文本/注释改 `delimited`
  原语（longString/doubleString/singleString/blockComment/
  lineComment，带 innerState urlOnly/stringInner），删
  longString/stringContent/lineCommentContent/longComment 等状态，
  其余 states/fragments 规则基本保留；样式名集合不变
  （keyword/class/method/property/variable/string/number/comment/
  punctuation/annotation/builtin/url），provider 的样式注册表不用改。
  新旧均无 scopeRules/bracketRules——缩进/折叠/括号仍走引擎
  fallback，这点升级不改变。
- 旧 JSON 用到的构造（pattern/styles/subStates/state/onLineEndState/
  include/includes/importSyntax+#ifdef）在新文档中仍受支持，
  **推测**旧 JSON 能被新引擎编译，但未经实测；且旧 longString 靠
  `${any}` 单字符状态逐字推进，在新引擎上大概率是性能与语义的
  双重劣化。结论：**引擎与 tiecode.json 成对升级**，升级后做
  高亮快照差分（模板 .t + 基本库样本，旧引擎+旧 JSON vs
  新引擎+新 JSON 逐 token 对照），差异逐项判定是修正还是回归。
- `importSyntax: java/cpp` + `#ifdef ANDROID/WINDOWS`：provider
  从未 defineMacro，新旧一致地不激活，@code 内嵌高亮维持现状。

### 3.4 与 CodeEditor fa275be / SDK 0.8.0 的关系

SweetLine 与 HuxerUI SDK 无直接耦合，唯一接触面是 provider 实现的
`DecorationProvider` 接口（不变）。SDK 0.8.0 不构成升级障碍；
风险全在 provider 改写与新引擎行为差异。

## 4. 大文件判定

正对 HUXERUI-ISSUES.md 记录的两个 SweetLine 库侧问题：

1. `analyzeLineRange` 跳滚 O(视口末行)+缓存全部行跨度
   （冷跳 50 万行 10.1 s、RSS +400 MB）→ 4 字节/行状态 +
   APPROXIMATE/Budget，架构上消除。
2. `Document::patch` 每键到 EOF 重建行度量（100 万行首行插
   1 字符 ~0.20 s/键）→ 分块 Document O(1) 局部 patch +
   尾部收敛，架构上消除。

但**只换引擎、provider 不改策略，收益打折**，宿主侧瓶颈仍在：

- 窗口化 Rebuild 仍 `context.document.GetText()` 全文拷贝再切片
  （100 万行 ~32 MB 拷贝/次重建）；
- settled 折叠仍 `analyzeIndentGuides({0, window_lines})` 全窗口扫；
  若去掉窗口直接全文档查，guide 输出本身 O(N)；
- Lib-CodeEditor `Document::FromFile` 同步全量建行索引
  （32 MB 主机 ~0.36 s）与 CE 布局/渲染不在 SweetLine 范围。

因此分两步：

- **第一步（低风险）**：provider 改写到 DocumentAnalyzer 门面，
  保留现有窗口化策略与 large_file.h 阈值、保留横滑 workaround；
  显式 UTF16、决定 max_line_bytes、加 SyntaxCompileError 捕获；
  换新 tiecode.json。收益：窗口内 patch/分析更快、内存更低，
  行为面最小。
- **第二步（吃满收益）**：provider 改走核心 `Analyzer` +
  `LineSource` 包装 CE `DocumentSnapshot`（GetLineText 逐行
  scratch 拷贝，无全文拷贝；快照随编辑更换、applyEdit 通知），
  视口 APPROXIMATE 首帧 + Budget 后台推进 EXACT，去掉窗口化；
  折叠策略需重新设计（只发视口附近 fold 或增量维护，不能再
  settled 全量扫）。这步动装饰管线语义，单独一轮、单独真机验。

## 5. 横滑回跳判定

**不修。** 根因在 Lib-CodeEditor fa275be（settled 装饰批次
ReplaceRange 失效最长行 + FoldRegion ReplaceAll 清布局缓存 →
max 行宽从空缓存重算为 0 → scroll_x clamp 到 0），SweetLine
不参与布局与滚动，2.0.0 也不含 CE 代码。provider 升级后
settled 批次形态不变（syntax ReplaceRange + fold ReplaceAll），
触发链原样保留；批次变快只改变时序、不改变结果。
`app.cpp` 的 ScrollChanged 守卫（>80 跳变落 0 → 50ms 后
SetScroll 恢复）**必须保留**，HUXERUI-ISSUES 该条不销账。
（旁注：provider 若改为 fold 未变化时不发 fold_regions，可少一个
触发条件，但 syntax 失效最长行后 max 仍会缩到次宽行、部分 clamp，
不是修复，不建议混进本轮。）

## 6. 待批准的主机探针计划（安全检查拦截项）

用户批准编译/运行新版克隆代码后，按序执行：

1. 主机最小探针：新引擎 + 新 tiecode.json 编译/高亮冒烟；
   旧 tiecode.json 在新引擎上能否 compileJson（验证 §3.3 推测）；
   样式名全集核对。
2. 高亮差分：旧引擎+旧 JSON vs 新引擎+新 JSON，样本为结绳模板
   .t 与安卓基本库若干 .t，逐行 token（start/length/style）
   对照，差异清单逐项判定。
3. 100 万行计时对照（同规格文件、x86-64 -O2，与 HUXERUI-ISSUES
   旧探针同口径）：冷跳 50 万行视口（EXACT 与 APPROXIMATE 各一）、
   首行插 1 字符增量、settled 折叠扫描、RSS；旧版数字已有
   （10.1 s/+400 MB、0.20 s/键），新版同探针复测。
4. TieHuxer 主机/Android 交叉编译：provider 改写后指向新克隆
   构建，记录 .so 体积变化与 checks 结果；不装真机。

## 7. 真机判定计划（网页轮收尾后）

1. 双包（debug/无缎带，文件名带 md5）虚拟屏：模板工程打开、
   高亮首帧、编辑增量高亮、彩虹括号/缩进线/折叠箭头与旧包
   同屏对照；含 emoji 与 [[长文本]]、块注释的样本行查列对齐。
2. 大文件：100 万行 .t 打开计时、跳文件尾、首行打字延迟、
   内存；与旧包同文件对照。
3. 横滑：长行拖到行尾松手，确认 workaround 仍生效
   （hscroll_snap/hscroll_restore 探针日志），预期行为与现行一致
   ——此项是防回归，不是验修复。
4. 超长单行（>16 KB）：按 §3.2 决定验证截断或全高亮行为。

## 8. 建议

升级，顺序：批准探针（§6）→ 第一步 provider 改写+新 JSON
（保留窗口与 workaround）→ 主机差分/计时 → 真机（§7）→
第二步 LineSource 去窗口另开一轮。不要在网页轮未收尾时并入，
不要指望它修横滑，不要用上游 cpp.json 数字代替 tiecode 实测。
