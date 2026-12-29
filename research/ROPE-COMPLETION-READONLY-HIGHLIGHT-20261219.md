# SDK 绳包瘦身 + 绳包补全关联 + 绳包只读 + 高亮示例对齐（2026-12-19）

用户三条：①绳包要做提示补全关联（示例代码也会被引用），参考
安卓/网页/Linux 绳包，文档和示例发官网不进绳包；②绳包不允许
修改，改了也只能在当前项目环境，分享他人导入找不到符号——
绳包只读（编辑器禁改/构建用官方副本校验），所有工程同规则；
③高亮渲染还有问题，看看示例代码怎么处理。

## 实施

- **SDK 绳包瘦身**：`绳包/插件SDK/` 只剩 `lib.json` +
  `源代码/宿主接口.t`；`plugin_sdk_content.h` 删文档/示例/README
  内嵌内容；`EnsurePluginSdkLib` 每轮清旧 `文档/示例/README.md`，
  接口源码与内嵌官方副本逐字节比对，被改/加私货整目录重写恢复。
- **补全关联**：此前补全只有静态词表，绳包符号根本没进数据源。
  `core/completion` 新增 `ExtractTieSymbols`（类/方法/事件/属性/
  变量/常量，跳 `@code..@end` 与注释，detail 带绳包名）+
  `ProjectTieLibCompletions`（已启用绳包 `源代码/**/*.t`，停用/
  示例目录不引用，去重上限 4000）；provider 按工程路径懒扫描
  缓存（libs.txt+源树 stamp，2 秒节流），合并在静态/插件表之后，
  单次返回绳包项 ≤200。四种工程同一规则。
- **绳包只读**：`IsTieLibPath`（工程 `绳包/` 树）；编辑器
  `read_only` + 打开提示「绳包只读，不能修改」；`SaveTab` 拒写；
  `ProjectStore` 新建/重命名/删除绳包内拒绝（取消引用走管理绳包）。
  构建校验：基本库工程副本与载荷官方树比对，不一致改用载荷并
  日志警告；第三方绳包与全局库 `libs/<name>` 副本比对，不一致
  替换官方源码、工程副本新增文件丢弃，无官方副本日志明说未校验；
  插件打包走 `EnsurePluginSdkLib` 校验恢复。打开工程后台校验
  基本库（恢复才刷新树，编辑器仍秒开）。
- **高亮示例对齐**：对照 Lib-CodeEditor preview 示例 provider 与
  SweetLine 2.0 文档（LineSource+Analyzer 核心层 / DocumentAnalyzer
  门面层）。我们此前 hack：分析扩展区/全文件 + `ReplaceAll`
  发布——按 CE 契约 ReplaceAll 是整文档替换该族，只带窗口 spans
  等于每轮滚动/编辑请求把窗口外颜色清掉。改回示例形态：分析
  requested（visible+overscan）范围，syntax/overlay/highlight/
  inlay/diagnostic/link 用 `ReplaceRange` 且只发非空行，guides/
  folds 保持 ReplaceAll（示例同），三段投递（syntax+guides →
  folds → 重装饰）。首帧小 visible 靠宿主 400/1500ms kick 重请求。
  LineSource 去窗口化仍是第二步，未做。

## 验证

- 主机 656 checks 0 failures（core 204 + plugin 265 + script 44 +
  terminal 31 + tie_lib 83 + build_log 29）。
- 双包（高亮对齐前）：debug-41bd0d1d / noribbon-c949d1ca；
  高亮对齐后需重打再真机像素判定（逐行饱和、滚动/编辑/重开）。

## 高亮回归修复（debug-7e1c6657 全无色）

根因不在 ReplaceRange 本身：三段投递把 syntax/indent/folds
move 进 stage1/2 后，moved-from 的 DecorationUpdate 保留
ReplaceRange/ReplaceAll mode 且 values 为空；第三段 Accept
把空替换再应用一遍，擦掉前两段（CE Accumulate 对空
Merge 才 no-op，空 ReplaceRange 清 visible、空 ReplaceAll
清全族）。637c40fd 单段/ReplaceAll 全行有色，示例对齐
引入三段后回归。修：move 后把 result 中已投递族 mode
重置 Merge。滚动/编辑走 ReplaceRange 只换 visible，
窗口外保留；首帧小 visible 靠 400/1500ms kick 重请求。
