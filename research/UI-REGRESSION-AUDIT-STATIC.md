# TieHuxer UI 崩坏同族风险静态审计

只读审计，未改代码、未上真机。范围：`TieHuxer/src/` 全量 `.cpp`（app.cpp 4978 行 + plugin_page / tie_lib_page / build_log_page / terminal/terminal_page；core、editor 子目录无 Grow/Spacer）。行号为审计时现状。

## 0. 结论先行

- 全 src 共 **77 处 `Grow()` + 39 处 `Spacer()`**（另 2 处在头文件注释），**67 处 `CrossAxisAlignment::Stretch`**。
- 与截图同族的高危模式只有一种形态：**`Grow()` 写在单子包装 `Row{ X.With(Grow(), …) }` 的内层，而包装本身是纵向 `Column` 的子项**——本意横向填宽，疑似透过透明包装被纵向父容器当主轴 Grow 消费，于是纵向膨胀。共 **7 处确定形态 + 4 处条件形态**（§2），其中 3 处是共享组件（PrimaryButton、BottomSheet 取消钮、CreateSheet 取消钮），一处修复覆盖全部调用点。
- 其余绝大多数是直接子、方向正确（§4 清单逐行可核）；`Spacer()` 无一处方向错误，风险只在与泄漏 Grow 抢同一 bounded 高度时被放大。
- `CrossAlign(Stretch)` 67 处中 64 处挂在 `Column` 上（横向拉满，正确），仅 3 处挂 `Row`（纵向拉伸），其中只有 PrimaryButton 外层 Row 那处是误用兼放大器（§5）。
- `Frame` 与 `Grow` 同挂共 11 处，全部是 `Frame{.height}` + 本意横向 Grow；正交方向本无冲突，危险只来自泄漏后 Frame 的 height 只是 preferred、父约束优先（§6）。

## 1. 机制说明（假设，未证实）

SDK 头文件口径（`~/workspace/toolchains/huxerui/include/huxerui/modifier.h` Grow 注释、skill references/layout-and-ui.md）：

- `Grow` 是父子布局元数据：子项分得父容器主轴剩余空间；父主轴无界时无效。
- 文档称 Grow 挂在「direct logical children」上、transparent composition 保留它。
- `Frame` 的 width/height 是 preferred，父约束优先；`CrossAlign(Stretch)` 拉满交叉轴（Column 上是宽，Row 上是高）。
- `Spacer()` 默认 `Grow(1)`。

未证实点：头文件没有明文说单子 `Row{}`/`Column{}` 会被展平、内层 Grow 上浮到祖父容器。本审计的 (b) 分类是按任务给的疑似根因 + 截图症状做的模式匹配：崩坏的两处（选择方式取消区、创建页表单）恰好都是单子包装形态，而全工程大量多子 Row 内的 Grow（设置行、搜索行等）未见同类报告，与「单子包装才上浮」一致、与「所有后代 Grow 都上浮」矛盾。此前 UI-060 同症状（取消区巨大灰块）曾以「卡片 Column 改 Stretch」宣称修好（app.cpp:1274-1276 注释、UI-ALIGN-AUDIT.md UI-060），现在复发，说明要么当时没修到根（取消钮内层 Grow 一直都在）、要么 SDK 0.8.0 换装后透明展平语义变了。无论哪种，去掉单子包装内 Grow 的修法都不依赖机制成立。

判别探针（修复轮做，本轮未做）：最小复现三变体同屏对照——① `Column{ Row{Text.With(Grow())} }`（单子）② `Column{ Row{Text.With(Grow()), Text} }`（多子）③ `Column{ Row{Text}.With(Grow()) }`（Grow 在包装上）。①崩②③不崩即坐实单子展平；②也崩则机制更宽，§3 的 (c) 项全部升级。

## 2. (b) 高危：单子包装内 Grow、包装落在异向父容器

预期症状通式：该行在纵向父容器里分得一份剩余高度而膨胀（有 Background 的变成大色块；无背景的把同级挤压/顶走）；父容器里若还有 `Spacer()` 或别的 Grow，按因子分剩余高度，膨胀比例随同级数量变化，所以不同弹窗崩的程度不同。

| # | 位置 | 所在页面/弹窗 | 形态与预期症状 | 修复建议 |
|---|---|---|---|---|
| B1 | app.cpp:895 `PrimaryButton` 内层 Row `Grow()+Frame{.height}`，外层单子 Row:894 + `CrossAlign(Stretch)`:902 | 全部 6 个调用点（见下） | 按钮纵向膨胀成大色块，或挤压同卡内容；外层 Row 的 Stretch 再把内层 painted Row 纵向拉满，放大 | 改 `Column{ Row{Text}.With(Frame{.height}, Cross/Main Center, Background, CornerRadius) }.With(CrossAlign(Stretch))`：宽靠 Column 交叉轴拉满，去 Grow；调用方 Padding 仍挂外层未涂色 Column，margin 语义不变。外层 Row 的 Stretch 一并消失 |
| B2 | app.cpp:1258 `BottomSheetOverlay` 取消钮，同 B1 形态（外层 Row:1256 带侧 Padding） | 所有 `with_cancel=true` 的底部表（§7 表） | 取消灰区占大半屏（截图同款）；与卡内 PrimaryButton 并存时两处泄漏 Grow 平分剩余高度，按钮+取消一起膨胀 | 同 B1：`Column{内层 Row}.With(Padding 侧边, CrossAlign(Stretch))`，去 Grow |
| B3 | app.cpp:1498 `CreateSheetOverlay` 自备取消钮，同形态 | FAB「选择方式」表（with_cancel=false，靠这颗） | 截图原发处：取消区灰底占大半屏，上方三行被顶/压缩 | 同 B2 |
| B4 | app.cpp:3192 创建页 `Row{ PrimaryButton(…).With(Grow()) }`，Row 带 `Frame{.height=72.2}`+Padding，落在 form Column 内 | 创建工程页 | 双重泄漏：3192 的 Grow + PrimaryButton 内部 B1，与 form 的 `Spacer()`:3198、form 自身 Grow:3200 抢 bounded 高度，字段区被挤没、只剩 Stack 上独立定位的粉立方体图标卡（截图同款） | 删外层 Row 包装与 3192 Grow，PrimaryButton（修后 B1 形态）直接进 form Column，Padding/Frame 高度改挂按钮外层 Column；form 尾 `Spacer()` 保留与否见 C2 |
| B5 | app.cpp:2327 主页标题 `Row{ Text("项目").With(Grow()) }`，Row `Frame{.height=56}`，落在 body Column | 主页 | 标题行纵向膨胀，与下方 ScrollView 的 Grow:2437 分高，搜索栏/卡片被下压或列表变矮；无背景不易一眼看出 | 去 Text 的 Grow（标题左排不需要填宽）；或 Row 改 `Column{Text}.With(CrossAlign(Stretch))` 保留 Frame 高 |
| B6 | app.cpp:4135 标签长按菜单 item `Row{ Text(label).With(Grow()) }`，Row `Frame{.height=42}`，落在菜单 Column（宽 112） | 编辑器标签长按菜单（关闭当前/其他/所有） | 每项各分一份高，菜单卡被撑高、三项间距拉大，可能顶出锚点区 | 去 Grow；菜单 Column 已 Stretch，Row 宽自动满，Text 左排 + Padding 即可 |
| B7 | app.cpp:4620 文件树长按菜单 item，同 B6 形态（菜单宽 128） | 编辑器抽屉文件树长按菜单（新建/重命名/删除等 4-7 项） | 同 B6，项数越多每项分高越明显 | 同 B6 |
| B8 | plugin_page.cpp:431 导入候选行 `Row{ Column{…}.With(Grow()) }`，落在 Card Column（Stretch） | 插件页导入卡 | 模式同族；但卡在 ScrollView 纵向无界内容里，Grow 无界无效，大概率当前不崩；卡若被放进 bounded 容器即膨胀 | 去 Row 包装，Column 直接进 Card（Stretch 给宽），Padding/Background/CornerRadius 移到 Column |
| B9 | tie_lib_page.cpp:209 安装候选行，同 B8 | 绳包页安装卡 | 同 B8 | 同 B8 |
| B10 | tie_lib_page.cpp:307 已安装绳包 head `Column{…}.With(Grow())` 在 head Row 内；有引用开关时 Row 两子（安全），**无引用时 Row 单子** | 绳包页已安装卡（未开工程/无引用时） | 条件触发：无开关时 Grow 上浮到 Card Column，head 行纵向膨胀；同样受 ScrollView 无界保护，当前多半不显 | Grow 只在追加开关时加（两变体），或 head 改 `Row{Column, Spacer(), 开关?}` 用 Spacer 顶开关、Column 去 Grow |
| B11 | terminal/terminal_page.cpp:430 状态行 `Text(status).With(Grow())` 在 status Row 内；exited 时 Row 两子（安全），**未退出时单子**，Row `Frame{.height=28}` 落在终端根 Column | 终端全页 + 日志面板终端页签 | 条件触发且父容器 bounded：状态栏纵向膨胀，挤压终端 body 的 Grow:333，终端区变矮 | Text 去 Grow，改 `Row{Text, Spacer(), 重新启动?}`：Spacer 是 Row 直接子（多子），方向正确 |

PrimaryButton 全部调用点（B1 一修全覆盖）：app.cpp:1550 删除确认、1605 重命名确定、2120 使用须知「开始探索」（其父 Column 本身 Grow:2149，与上半 Column Grow:2118 平分屏高，泄漏时按钮在下半区膨胀、勾选行被挤）、3165 创建页「创建」（即 B4）、4722 新建文件/文件夹、4763 未保存修改「保存并关闭」。

## 3. (c) 存疑：机制更宽时才崩，或冗余嵌套

| # | 位置 | 说明 | 建议 |
|---|---|---|---|
| C1 | app.cpp:3124 工程类型 spinner Row `Grow()+Frame{.height=48}`（父 Row 两子：标签+spinner）、3140 工程模板行 `Grow()+Frame{.height=40}`（父 Row 两子：模板+选择钮）、3665 编辑器顶栏运行配置 Row `Grow()+Frame{.height=49.9}`（父 Row 多子）、3713 标签标题 Row `Grow()`（父 Row 两子）、3901/3940 查找/替换 TextField `Grow()+Frame{.height=36}`、2557/2567 文档页前进/后退 `Grow()+Frame{.height=40}`、4203 日志面板页签 `Grow()+Frame{.height=49.9}` | Grow 都是父 Row 的直接子、本意横向填宽，单子展平假设下安全；但都在 bounded 纵向祖先内（form Column、编辑器 children Column、日志面板 Frame 高），若展平不止单子层，这批是下一波。3124/3140 在创建页 form 内，与 B4 同页，form 消失时无法静态区分谁的贡献大 | 不必先改；修复轮探针（§1）判别后决定。防御性上限可加 `Frame{.height=H, .max_height=H}` 把纵向膨胀封顶，不影响横向 Grow——3124/3140 建议顺手加 |
| C2 | 创建页 Grow 链：form `Grow()`:3200（父 Column{25 间隔, form}，纵向本意）→ 该 Column `Grow()`:3211（父是 Stack，无主轴）→ Stack `Grow()`:3224（父外层 Column，纵向本意）；form 内另有 `Spacer()`:3198 | 同一份高度三处 Grow 声明 + Spacer，3211 在 Stack 里要么无效要么上浮与 3224 重复计数；B4 修掉后这条链仍是 form 高度分配的不确定源 | 只留一处：删 3211（Stack 已 Align Stretch），3200 与 3224 留一删一并实测；3198 Spacer 在 form 已 Grow bounded 时是「按钮下方留白」的本意，保留但确认与按钮行不再抢高 |
| C3 | app.cpp:3857 CodeEditor `Grow()`（父 body_layers Stack）、4436 DrawerLayout `Grow()`（父 layers Stack） | Stack 无主轴，Grow 疑似无效或上浮；两处都另有 Align Stretch 兜底尺寸，当前不靠 Grow | 删 Grow 只留 Align Stretch，消除上浮不确定性；4391 编辑器 body Stack 的 Grow 在 children Column 内是直接子、纵向本意，保留 |
| C4 | app.cpp:2118/2149 使用须知上下两 Column 各 `Grow()` 平分屏高，上半内含双 `Spacer()`:2108/2116 居中内容 | 方向正确，但等分是写死的：矮屏/大字体时下半（按钮+两勾选行）可能被压；B1 泄漏时下半内再分高 | B1 修后复测矮屏；必要时下半改内容高、上半独 Grow |
| C5 | app.cpp:4292 插件页签占位 Text `Grow()+Padding` 在日志面板 Column 内 | 纵向填高本意，文本框膨胀无背景，视觉无害 | 可留；或改 Spacer 占位语义更清 |
| C6 | app.cpp:1415 中央菜单导入卡 Stack `Grow()` 在 Row{120 宽卡, 导入卡} 内，Row `CrossAlign(Stretch)`:1419 | 横向 Grow + 纵向 Stretch 等高，本意正确；高度靠兄弟卡 Frame 125 定义，兄弟改动时导入卡可能塌 | 可留；给导入卡补 `Frame{.height=125}` 与兄弟对齐更稳 |
| C7 | app.cpp:1872 补全项 Column `Grow()` 在 Row{图标, Column} 内，Row `Frame{.height=62}` | 直接子横向正确；补全弹窗宽度由 Lib-CodeEditor 给，静态不可见 | 可留，真机补全弹窗目视一次即可 |

## 4. (a) 直接子且方向正确（逐行清单，勿动）

Grow（横向，父 Row 多子或 Grow 在包装本身）：app.cpp:833 BackBar 标题、999 文件树名、1415 中央菜单导入卡（见 C6）、1872 补全列（C7）、2278 欢迎页提示 Row、2383 主页卡左列、2454 搜索框 TextField、2485/2519 搜索结果列、2557/2567 文档页双钮（C1）、2641/2663 设置 arrow/switch 列、2705 设置头卡列、2938 主题色行名、3052 创建流标题、3124/3140（C1）、3245 工程类型下拉名、3665/3713（C1）、3901/3940（C1）、4053 编辑器长按菜单名、4203 日志页签（C1）、4217 日志标题、4367 通知文本、4459 编辑/更多菜单名；plugin_page.cpp:143 设置行列、211 已安装卡标题、244 版本行、360 授权行列、530 内置卡标题、557 版本行；tie_lib_page.cpp:280 基本库卡列、307（有开关时，见 B10）、464 绳包列表标题；build_log_page.cpp:118 摘要；terminal_page.cpp:264 会话标签 ScrollView、430（exited 时，见 B11）。

Grow（纵向，父 Column 直接子）：app.cpp:2118/2149 使用须知两半（C4）、2437 主页卡 ScrollView、2537 搜索 ScrollView、2550 文档页空白列、2768/2847/2870/2951 设置族 ScrollView、3200/3224 创建页（C2）、3344 模板 ScrollView、4287 日志面板终端、4292 插件占位（C5）、4324 日志 ScrollView、4341 构建日志面板、4391 编辑器 body Stack、4411 抽屉文件树 ScrollView；plugin_page.cpp:571 页 ScrollView；tie_lib_page.cpp:516 页 ScrollView；build_log_page.cpp:152 日志 ScrollView；terminal_page.cpp:290/298/304 空/失败/启动中 body 列、333 终端本体。

Spacer（39 处全方向正确）：横向在 Row 内——app.cpp:926/930 开关、1432 捐赠卡、3122 工程类型 spinner（顶 ▼ 到右）、3633 选择栏、3660/3664 运行配置区、3709/3712 标签标题、4366 通知行、4586 编辑/更多菜单行；plugin_page.cpp:81/85 开关；tie_lib_page.cpp:56/60 开关。纵向在 Column 内（父链 bounded：Stack Align Stretch / Frame 高 / Grow 列）——app.cpp:1205/1225 底栏、1273 底部表（与 B2/B3 抢高是受害方）、1378 中央菜单、1431 捐赠卡（Stack Frame 80 内）、1519 状态 Toast、2064 启动页、2108/2116 使用须知上半、2206/2221/2225 欢迎页、2421 空项目 Stack 300、2964 底栏层、3198 创建 form（C2）、3286 工程类型下拉、3971 查找条浮层、4013 符号栏浮层、4103 长按菜单、4169 标签菜单、4344 日志面板、4364 通知、4596 编辑/更多菜单、4698 文件树菜单。无 Spacer 落在 ScrollView/Flow 无界主轴内。

## 5. CrossAlign(Stretch) 专项

67 处：64 处挂 Column（子项横向拉满，正确且多为必需，如底部表卡 1278、form 3200、field 3095、菜单卡 4097/4163/4589/4692、设置组 2681、插件/绳包 Card plugin_page:117 / tie_lib_page:107、ScrollView 内容列 2536/2767/2846/2869/2950、plugin_page:570、tie_lib_page:515）。注意 Column Stretch 只给宽、不给高，救不了 B 类纵向膨胀——UI-060 当时改 Stretch 修的是输入框窄居中，取消钮 Grow 没动。

挂 Row 的 3 处（子项纵向拉伸）：
- app.cpp:902 PrimaryButton 外层 Row：误用。作者本意应是按钮横向填宽，但 Row 的 Stretch 拉的是内层钮的高；B1 修法（Column Stretch）后此行消失。
- app.cpp:1419 中央菜单卡行：等高本意，正确（C6）。
- app.cpp:2398 主页项目卡 Row（Frame 高 100.2）：左右列等高本意，正确。

附带（非 Stretch、低危）：`CrossAlign/MainAlign` 挂在叶子 Text 上对自身对齐无效（那是容器对子项的指令，文本框内对齐要用 Text::Align 或父容器对齐），如 app.cpp:2272/2286 欢迎页跳过/开始、2677 设置组标题、2761 设置 ICP 行、3091 创建页 field 标签、3946/3956 查找条替换/全部、3993/4006 符号栏钮、4222 日志取消构建、terminal key_button。现靠父 Row 的 CrossAlign(Center) 兜住视觉，属冗余声明，清理时可顺手删，不必单独一轮。

## 6. Frame 与 Grow 同挂专项

同节点 `Grow()+Frame{.height}` 共 11 处：app.cpp:895（B1）、1258（B2）、1498（B3）、2557/2567、3124、3140、3665、3901、3940、4203（后 8 处见 C1）。无一处 `Frame{.width}+Grow` 同挂。结论：Frame 高 + 横向 Grow 本是正交组合、不冲突；冲突只在 Grow 被纵向消费时发生——Frame height 是 preferred 不是上限，父 Column 分高时直接被覆盖，所以「明明写了 height=50 还占半屏」与此一致。防御写法：保留 Grow 的行给 Frame 补 `.max_height` 等于 height 封顶；B 类则靠去 Grow 根治，不靠 max_height 遮。

包装层 Frame 高 + 内层 Grow 的同类：2327（Frame 56）、4135/4620（Frame 42）、3192 外层 Row Frame 72.2——Frame 在包装上同样只是 preferred，挡不住内层 Grow 上浮分高。

## 7. 底部弹窗族全调用点

`BottomSheetOverlay`（app.cpp:1237）定义内含 B2 取消钮（with_cancel 时）+ Spacer:1273 + 卡 Column Stretch:1278。SheetRow:1290 / SheetRowLeft:1303 只有 Frame 高、无 Grow，安全。

| 调用点 | 弹窗 | with_cancel | 卡内 Grow 风险 |
|---|---|---|---|
| app.cpp:1509 CreateSheetOverlay | 选择方式 | false（自备 B3） | B3 本身 |
| app.cpp:1583 ConfirmSheet | 确定删除？ | true | PrimaryButton 删除:1550（B1）+ B2 双泄漏 |
| app.cpp:1645 ConfirmSheet | 重命名/重命名工程 | true | 输入 Column Stretch:1604 安全；PrimaryButton 确定:1605（B1）+ B2 |
| app.cpp:3009 | 软件主题 / 项目展示分列数 | true | SheetRow 安全；只有 B2 |
| app.cpp:4747 | 新建文件/文件夹 | true | 输入 Column Stretch:4720 安全；PrimaryButton 创建:4722（B1）+ B2 |
| app.cpp:4783 | 未保存修改 | true | PrimaryButton 保存并关闭:4763（B1）+ SheetRow 放弃修改安全 + B2 |
| app.cpp:4836 | 运行配置 | true | 行内 Frame 48 安全；只有 B2 |

即：**每一个底部表都至少带一处 B 类**，带主按钮的带两处。修 B1+B2+B3 三个共享形态，整族清零，不需要逐弹窗改。

其它浮层：中央菜单（1378/1415/1431/1432 全 (a)，C6）、项目长按菜单（无 Grow/Spacer，Column Frame 140 Stretch，安全）、状态 Toast（Spacer:1519 安全）、工程类型下拉（3245/3286 安全）、编辑器长按菜单（4053/4103 安全）、标签菜单（B6）、编辑/更多菜单（4459/4586/4596 安全）、文件树菜单（B7）、查找条（3901/3940/3971，C1）、符号栏（4013 安全）、日志面板（4203/4217/4287/4324/4341/4344 安全，C1）、通知（4364/4366/4367 安全）、抽屉（4411 安全，999 文件树名安全）。

## 8. 修复优先级（建议顺序，非本轮执行）

1. B1 PrimaryButton 改 Column Stretch 形态（一处覆盖 6 调用点，含使用须知与创建页）。
2. B2/B3 取消钮同形态改（覆盖全部 7 个底部表）。
3. B4 创建页删 Row 包装 + 3192 Grow；顺带 C2 Grow 链去重、3124/3140 加 max_height 封顶。
4. B5/B6/B7 去 Text Grow（一行一处）。
5. B11 终端状态行改 Spacer；B10 绳包 head 条件 Grow；B8/B9 候选行去 Row 包装（ScrollView 保护下可稍后，但形态清零防搬家踩雷）。
6. C3 删 Stack 内冗余 Grow；§1 三变体探针与修复同轮上真机，判别 C1 是否升级。

验收建议：选择方式表、删除确认（双泄漏最重）、创建页、使用须知、标签/文件树菜单、终端未退出状态栏，六处截图对照；其余底部表抽查主题/运行配置（单泄漏）一处。
