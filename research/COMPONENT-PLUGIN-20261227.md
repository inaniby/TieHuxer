# 组件档插件 + 统一注册表（残差计划第 5 项，2026-12-27）

主机收口，真机判定待另行报批。改动未提交未推送。

## 审计现状（开工时）

- 设计器注册表已有两源：内置基本库（注册表 id 空，schema 扫描生成）与启用绳包
  `组件元数据.json` 通用发现（注册表 id = 绳包名，宿主零库名硬编码，HUI 与
  drawn 导出绳包同此来源，drawn 的 `绘制预览` 场景即实际效果预览）。
  元数据模式（工程引用了元数据绳包）面板只出该库组件、基本库种名防混加拒绝；
  种名冲突整库具名拒绝加载。
- 插件侧 `designer.component` 声明早已能解析（name/title/category/icon/
  properties/events，属性默认值过设置校验器），但无人消费：组件档能力声明
  `execution_available=false`「THP-P2 未接入」，设计器面板不见插件组件。
  这正是残差计划指出的双注册表交叉：插件声明与绳包元数据是两条没接上的路。

## 统一口径（定版）

1. **一个注册表，三个来源**：内置基本库、绳包 `组件元数据.json`（drawn 元数据
   作其中一个来源，不另设表）、组件档插件 `designer.component` 声明
   （注册表 id `plugin:<plugin_id>`）。宿主零库名/插件名硬编码。
2. **种名一个全局命名空间**。加载顺序绳包优先于插件。绳包冲突维持既有口径
   整库具名拒绝；插件组件与基本库/绳包/其他插件/插件内同名时只排除该组件
   并具名点名（设计器消息 + 探针日志 `designer_component_conflict`），
   第三方插件不能让设计器打不开。跨插件同名在注册表构建期先具名排除后到者。
3. **插件组件是叠加源，不是 UI 库模式**：基本库工程与元数据（HUI/drawn）
   工程里都进面板，按 category 并入同名分组；不切换 metadata_mode、
   不切换声明写回形态（插件种名恒基本库 marker-first 形，元数据种名
   table-first 形，按种名来源逐个判定）；基本库种名在元数据工程仍防混加。
4. **预览渲染实际效果同声明面**：插件 `preview{shape,corner,primary,
   on_primary,text}` 对应绳包 `预览形态`/`预览令牌`；shape 词表
   文本/按钮/输入/开关/复选/导航/卡片/列表/评分（评分新增，画布按
   `星数`/`最大星数` 属性画星），缺省按 category 推导，通用形态只是兜底。
5. **启停即进出**：每次打开设计器先清全部插件源、只装启用插件声明，
   停用/卸载下次打开即消失（与绳包启停同节奏；已打开的设计器不热刷新）。
6. **声明式，无代码执行**：插件贡献设计器面（面板/属性/事件/预览声明），
   不跑沙箱渲染函数、不自绘 View。运行时类由工程提供（手写同名类或绳包
   提供，属性/事件与声明一致），无同名类构建时编译器具名报未知类。

## 实现

- `designer` 核心：`ComponentSourceDecl` 中立声明 +
  `LoadPluginComponents(plugin_id, decls, conflicts)` /
  `ClearPluginComponentSources()` / `IsPluginKind`，与绳包元数据同落
  `MetaLibs` 注册表；`Document` 新增 plugin_registries 叠加集、
  `Palette()` 统一面板（库组件 + 插件组件、分类首现序合并）、
  `KindGateError` 统一 AddNode/粘贴门控、EmitNode 按种名来源定形态、
  EmitVerified 重解析带插件集。
- 清单：`DesignerComponentDecl` 扩 container/draggable/layout、
  preview 形态/圆角/令牌、属性 group 与 number 类型、事件
  `{name,params,return}`（裸字符串旧形兼容）；shape/layout/令牌色/
  layout 须 container 全部具名校验；`designer.component` 无
  `component` 对象具名拒绝；ToJson/契约指纹往返保真。
- 注册表：`BuildDesignerComponentRegistry`（启用才进表、跨插件同名
  具名排除），宿主 `RefreshPluginRegistries` 同步刷新、冲突探针点名；
  打开设计器时宿主把声明转中立形态传入（唯一同时看见插件类型与
  设计器类型的地方），冲突进设计器消息与探针。
- 能力声明：组件档 `execution_available=true`（声明面可用，无代码执行）。
- 示例插件 `examples/plugins/star-rating/`（星级评分，评分形态 +
  主色令牌 + 4 属性 + 星数改变事件），README 明示运行时类边界。
- 文档：`research/PUBLIC-API.md` §6.5 重写为统一口径、总览表与状态表同步。

## 数字

- 全量 `run-tests.sh` exit 0，15 套合计 **2,743 checks 0 failures**
  （插件 426、设计器 174；本项新增插件侧 9 项、设计器侧 17 项）。
- 双包（复用已暂存载荷）：debug 34,476,059 B，SHA256 `d675fc00…d7067`，
  `TieHuxer-comp1227-debug-ae5021ca.apk`；noribbon 30,978,075 B，
  SHA256 `a1925d17…2b92c`，`TieHuxer-comp1227-noribbon-1eea07ce.apk`。
  签名 v2/v3 true、v1 false（minSdk 26 不产 v1，既有口径）。
  双包内 `libtiehuxer.so` 已核含新文案与冲突探针串。共享工作树：
  双包同时含并行 drawn 线同期改动（designer_page 工具条等），
  真机判定前须与该线确认基线包。

## 边界登记

- 运行时类不随插件分发：插件只贡献设计器面；工程无同名类时构建具名失败。
  插件带绳包/类源码分发是另一件事，未做。
- 沙箱渲染函数（原设计 ViewSpec 纯函数）未接：预览走声明形态/令牌，
  与绳包元数据同口径；复杂自绘组件应走 drawn 导出绳包（场景预览）。
- 已打开的设计器不随插件启停热刷新，下次打开生效。
- 插件容器组件的布局测量走 layout 声明模式（纵向/横向/堆叠/滚动/
  流式/分栏），与元数据容器同路；未声明 layout 的容器按堆叠。

## 建议真机判定面

导入启用示例插件 → 基本库工程设计器「选择」分类见星级评分、拖放、
改星数预览星形随变、属性/事件面板齐、保存写回 marker-first 形；
HUI 工程设计器同样可见可加；停用后重开设计器消失；再装一个与绳包/
基本库同名的冲突插件，具名排除且设计器照常打开；卸载清理恢复基线。

## 真机判定收口（2026-12-27 晚）

判定包 `TieHuxer-comp1227-debug-ae5021ca.apk`（SHA256 `d675fc00…d7067`），
判定束 `dist/comp1227.tgz`（SHA256 `8362f2d3…7200`）文件存储中转、手机侧
下载核 SHA 解包；SSH 包锁排队（drawn C4、SCC 后拿到），台账三方一致
（`88214fe9…225`）后装机登记，判后恢复 C4 主屏包登记，adbd 恢复 -1，
主屏未抢（判定全程虚拟屏，终态用户 Discord）。驱动与脚本从零新写：
`tools/vd-comp1227.py`（CSC 语义桥 snapshot/action + 像素计数）+
`tools/comp1227-vd/VdDaemon.java`（shell app_process 建虚拟屏/拉起/截图）。

判定面全 PASS：

- 导入启用星级评分示例插件（批准卡、已启用、扩展点「设计器组件」）。
- 基本库工程设计器「选择」分类见星级评分（分类计数 6→7），添加根布局
  后添加星级评分，预览琥珀像素 1601（默认 3 星）；改星数 3→5 后
  1950，预览随变；保存写回 marker-first
  `@组件配置(父布局 = 线性布局1, {星数 = 5})`。
- HUI 工程（HuxerUI基本库元数据模式，面板为 HUI 分类）同样见星级评分、
  可添加（琥珀 1620）、保存写回。
- 停用后重开基本库设计器：面板无星级评分、「选择」计数回 6。
- 同名冲突插件（按钮+插件独有件）导入启用后开设计器：照常打开，
  设计器消息与探针具名
  `designer_component_conflict 插件「example.comp-clash」组件「按钮」与基本库同名组件冲突，未进设计器`，
  插件独有件进面板，只排除冲突组件。
- 清理：两判定插件卸载并删数据、判定工程 CompBasic1227/CompHui1227
  删除、Projects 只剩用户/他线项目、启用集回基线。

日志 `dist/comp1227-judge.log`，星数预览截图 `dist/comp1227-star.png`。
改动未提交未推送。
