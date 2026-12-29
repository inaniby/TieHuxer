# HuxerUI 问题清单（TieHuxer）

只记确认是框架问题或能力缺口的；我们用法问题不记（先查 skill/头文件）。

## 能力缺口（非 bug，待作者确认路线）

1. ~~无代码编辑器组件~~ 已解决（2026-12-16）：官方 Lib-CodeEditor
   （org.huxerui.lib.codeeditor）已接入，SweetLine 高亮。遗留登记：
   Lib-CodeEditor README 组件许可 pending，发布前向作者确认；
   SweetLine 上游缺 .tly 语法规则。
2. **Canvas 无描边圆 API**：PaintContext 有 DrawCircle（填充）与
   DrawArc（描边），无 StrokeCircle；图标描边圆用 DrawArc 0..2π 代替。
   体验建议，非阻塞。

## 已确认框架 bug

（P0 暂无。CircuitIDE 清单见 ~/workspace/circuit-sim-ide/HUXERUI-ISSUES.md，
其中 Chip 动作语义、Text::Format 裸 {}、Grow/CrossAlign 三条教训本工程
已规避。）

## P1 记录（2026-12-17）
- 用法坑（非框架 bug）：对空 `View{}` 调 `.With(Frame/Background/...)`
  真机报 "Cannot modify an empty HuxerUI view" 并整页 composition 失败；
  占位/指示条改用空 `Row{}` 承载 modifier 后消失。建议框架在编译期或
  文档中提示。
- Lib-Lottie/Lib-Icons 0.7.1+arm64 探针均过（Icons +37KB、Lottie/ThorVG
  +530KB stripped .so）；ThorVG 须预置 FETCHCONTENT_SOURCE_DIR_LOTTIE_TVG
  才能离线配置，已固定到 ~/workspace/toolchains/thorvg-src。

- 用法坑（非框架 bug，2026-12-17 真机）：编辑器页插入查找条等
  同级视图会使 Lib-CodeEditor 重挂载，同一 controller 二次 attach
  报 "A CodeEditor controller can only be attached once" 并整页
  composition 失败（红屏）。给 CodeEditor 与其容器加稳定 Key 后
  消失。建议 Lib-CodeEditor 文档注明 remount 语义，或框架对
  attach-once 组件在重挂载时给出更可定位的诊断。
- Lib-Lottie 图片层：内嵌图片资产（data URI）的 image layer 被
  静默忽略（真机黑帧，无 Failed 事件）；README 已声明不支持
  外置图片，但内嵌图片同样不渲染且无诊断，建议 Loaded 元数据
  或 Failed 事件提示被忽略的图层类型。

## 界面校准轮记录（2026-12-17）
- 用法坑（非框架 bug）：`Frame` 与 `Padding` 测量叠加（content-box 式），
  给卡片设 Frame 宽 + 水平 Padding 时实际占宽 = Frame+Padding，
  主页 2 列网格因此每行只排一卡。建议文档注明或提供 border-box 选项。
- 用法坑：无约束 Column 内 `Spacer()` 子项抢占全部剩余高度，
  中央菜单捐赠卡被撑满大半屏；固定 Frame 高度解决。
- Lib-CodeEditor：ContextMenuItem.icon 只接受 PNG/JPEG ImageAsset，
  SVG 图标无法直用；本轮改走 LongPressed 事件自绘浮动菜单 +
  空 provider 抑制库内菜单。建议 icon 支持 ImageResource。
- Lib-CodeEditor：选区手柄形态不可定制（只有 cursor_color 同时管
  光标与手柄），原版绿色水滴手柄只能近似（手柄变绿、光标也变绿）。
- Lib-CodeEditor：无格式化/跳转行 API，编辑菜单「对齐代码/跳转」
  只能明示未接入。
- Lib-CodeEditor 高亮首帧不渲染（用户 2026-12-17 报，框架侧）：
  进编辑器无语法高亮，点按编辑器后才出现。定位：装饰请求在
  Frame() 中派发且要求 visible_line_range 非空；首次 attach 时
  该范围为空，Frame 的 wake 计算在 pending 且范围为空时返回
  infinity，不再调度帧，pending 请求停滞到下一次交互失效。
  PrepareGeometry 设置 viewport 后置 decorations_pending_=true
  但不 Invalidate。建议：wake 计算把「pending 且范围为空」也
  算 needs_frame，或 PrepareGeometry 后 Invalidate。宿主侧已加
  workaround：进编辑器/切标签 400ms 后 RequestDecorationRefresh。
  2026-12-19 续：宿主 kick 提前到 60/400/1500ms 三段 + 语法预热
  + 小文档内联分析，首帧无色由 ~200ms 压到打开即有色（虚拟屏
  判定）；框架侧 wake 修复仍建议做。
- Lib-CodeEditor：DecorationContext 的 document_generation/
  text_revision 是会话内计数，新会话从头开始；provider 若跨
  会话存活（宿主 Model 持有），两计数相等不能证明同一文档，
  会把上一文件的 span 画到新文件（2026-12-19 用户视频：第二
  个工程只有前几行有色）。建议：generation 改进程级单调计数，
  或文档快照提供稳定 identity。宿主侧已加文档指纹校验兜底。
- Lib-CodeEditor 横向滚动松手弹回 0（用户 2026-12-17 真机视频，
  库 fa275be）：长行横向拖到行尾、停住松手，scroll_x 一帧内
  瞬跳回 0（视频抽帧：两次拖动均达 584px 偏移、静止保持
  0.25–0.3s 后单帧归零，无 fling 速度）。根因链（库侧）：
  1. 松手后 viewport 运动结束置 decorations_pending
     （src/codeeditor/codeeditor.cpp:1140-1141），settled 装饰
     批次里 SyntaxHighlight 以 ReplaceRange 写回可见行，
     setBatchLineSpans 对每行 invalidateLine；最长行被失效时
     只置 m_max_width_dirty_（src/core/layout.cpp:1254-1262）。
  2. 同批次 FoldRegion（provider 仅 settled 时发 fold_regions）
     走 setFoldRegions -> syncFoldState
     （src/core/editor_core.cpp:1948-1958、3714-3718）：
     syncFoldHiddenRanges 清空布局缓存
     （src/core/layout.cpp:1326-1329），紧接着
     normalizeScrollState -> clampScroll -> getScrollBounds ->
     getMaxLineWidth（layout.cpp:1170-1208），dirty 时
     recomputeMaxWidthFromCache_ 只扫布局缓存
     （layout.cpp:232-244）——缓存刚被清空，重算得
     m_max_line_width_=0，max_scroll_x=0，scroll_x 被 clamp
     到 0。下一帧 relayout 才把最长行宽度测回来，但偏移已丢。
  同族问题：invalidateAllLines/resetMeasurer 直接把
  m_max_line_width_ 清零（layout.cpp:1268-1275、1216-1223），
  随后立即 normalizeScrollState 的 setter（setViewport 宽度
  变化 editor_core.cpp:139-156、setWrapMode:231-238、
  onFontMetricsChanged:159-228、clearInlayHints:2008-2014、
  clearLinks:1862 起等）都会在 relayout 前把 scroll_x clamp
  到 0 或次宽行界；fling 中途 syntax 批次失效最长行后，
  下一 fling tick 的 normalize 同样会把 max 缩到缓存里次宽行。
  建议库侧修法：max-line-width 失效时不要把缓存当权威——
  dirty/清零后 clamp 前先重测最长行（或保留旧 max 作下界
  直到 relayout 观测到新值），invalidateAllLines 不清零
  max、只置 dirty 且 recompute 时至少重测 m_max_width_line_。
  宿主 workaround（已落 app.cpp，库修后可删）：①
  language_configuration 改稳定句柄——库按指针比较
  （codeeditor.cpp:577），宿主原先每帧新建导致每次重组都
  SetLanguage -> RequestDecorations，放大触发面；②
  ScrollChanged 守卫：单事件 >80 单位跳变且落点为 0 判定为
  clamp 弹回，50ms 后（relayout 完成）SetScroll 恢复，
  有新滚动事件即放弃，probe 日志 hscroll_snap/hscroll_restore。

## 大文件打开（2026-12-17，100 万行 31,777,792 B .t）

真机（Debug 包）：tap 文件行 180.32 s 未打开超时，原生堆 284 MB、
PSS 355 MB。主机同规格文件逐段计时（x86-64 -O2，Lib-CodeEditor
fa275be core + SweetLine 静态库直编探针）分清用法/库侧：

宿主用法问题（已修，非框架 bug）：OpenFile 在 UI 线程 ReadFile
全文（~0.45 s）+ `ce::Document(content)` 左值拷贝建索引
（~0.73 s）；decoration provider 非增量分支 `GetText()` 全文拷贝
喂 `sl::Document` 全文切行（~0.75 s、RSS +101 MB）；settled 时
`analyzeIndentGuidesInLineRange({0,total})` 全量扫折叠（~0.89 s）。
修法：≥1 MiB 走 `Document::FromFile`（mmap）+ 保存改临时文件
rename（防截断活映射 SIGBUS）；>20000 行或 >2 MiB 的文档装饰只
分析视口周围 1024 行窗口（`src/core/large_file.h` 策略 +
sweetline_provider 窗口化），增量编辑在窗口坐标内 patch。

库侧问题（证据为上述主机探针，-O2；真机 Debug 只会更慢）：

- SweetLine `analyzeLineRange` 跳滚代价 O(视口末行)：语法状态
  从第 0 行（或上次有效行）逐行传播并缓存全部行跨度
  （highlight.cpp ensureAnalyzedThrough）。冷跳到第 500000 行
  分析 90 行视口实测 10.1 s、RSS +400 MB。建议：提供带初始
  状态/状态检查点的区间分析入口，或状态缓存只保留检查点而非
  全部行跨度。宿主窗口化已绕开（窗口内传播 ≤1024 行）。
- SweetLine `Document::patch` 每次编辑从编辑行到 EOF 重建行
  度量（foundation.cpp rebuildLineMetricsFrom）：100 万行文档
  首行插 1 字符的增量分析实测 ~0.20 s/键。建议：行起始索引
  改增量维护（Fenwick/分块），patch 只更新受影响行。
- Lib-CodeEditor `Document::FromFile` 仍同步全量扫描建行索引
  （piece_tree makePiece：SWAR 扫行界 + 非 ASCII 再一遍
  utf16Length），32 MB 主机 ~0.36 s（热缓存 0.12 s），且只能
  在调用线程做；无异步打开/懒索引 API，UI 线程打开大文件必
  卡这一段。建议：FromFile 提供异步变体或分块懒建索引。
  另：FromFile 文档头文件未提示「保存时不可原地截断同一
  文件（活 mmap SIGBUS）」，建议文档注明须 rename 替换。
- Lib-CodeEditor `Document(std::string)` 左值传入会再拷贝一
  遍（CoreDocument const& 路径）；宿主已改 move，属用法问题，
  仅记录。

## Stack 覆盖层 Column 无 Background 时不透明盖住下层（2026-12-18）

创建工程页：Stack 下层是表单 Column，上层是图标 Column
（CrossAlign Center / MainAlign Start，无 Background）。真机
（官方 SDK 0.8.0）表单 bounds/semantics 全部正确，但绘制全空：
只有图标卡与表单底色，深浅两档一样。给上层 Column 加
`Background{Color::Transparent()}` 后恢复绘制。二分证据
（research/UI-CREATE-PAINT-FIX.md）：去掉图标层恢复；去掉表单
圆角/尾 Spacer 不恢复；只加透明背景恢复。疑似容器默认背景取
主题 surface 且在 Stack 全尺寸层上不透明绘制。期望：无
Background 的容器不绘制背景（透明），或文档明确 Stack 层默认
不透明并给出透明写法。

## Grow() 透过单子包装被异轴父容器消费（2026-12-18，待作者确认语义）

形态：纵向 `Column{ Row{ X.With(Grow()) } }`，本意是 X 在 Row 内
横向填宽。真机（官方 SDK 0.8.0，NX789J）实际：Grow 透过单子
Row 包装被外层纵向 Column 当主轴 Grow 消费，X 纵向膨胀——
选择方式底部表取消钮灰区占大半屏、创建工程表单被挤没，用户
真机截图发现。静态审计全工程扫出 7 处确定 + 4 处条件同族
（research/UI-REGRESSION-AUDIT-STATIC.md B1–B11），此前 UI-060
改 Stretch 时漏了取消钮内层 Grow，故复发。修复（宿主侧）：
全部去内层 Grow，改 `Column{内层 Row}.With(CrossAlign(Stretch))`
靠交叉轴拉满，一处覆盖 7 个底部表 + 6 个主按钮调用点；修复后
虚拟屏 30 页 + 11 页补测 bounds 对回原版（取消钮高 49.9dp，
原版 50dp），记录 research/UI-REGRESSION-FIX-20261218.md。

请作者确认：Grow 是否设计为透过透明单子包装向上传播？若是，
期望文档明说传播规则（尤其包装与父容器主轴不同时）；若否，
这是 bug。无论哪种，建议 debug 构建对「Grow 实际被异轴祖先
消费」打一条警告——这类误用 bounds 全对、只有像素/截图能
发现，我们已因此复发一次。

## Android 多点触控塌成单指针（2026-12-19 实证）
SDK 0.8.0 真机：双指捏合时 PointerIntercept 只收到 pointer_id=0 的 Down→Cancel→Down→Move 序列，第二指不以新 id 到达；TransformGesture Started/Changed 零触发（scrcpy 双 pointer 注入 + 用户实机捏合均复现）。宿主 workaround：MainActivity.dispatchTouchEvent 截 2-pointer MotionEvent 算 scale 经 JNI 直达终端模型，单指透传。请作者确认 Android 平台层是否只转发第一指针。

## DrawerLayout modal 抽屉盖住外层 Stack 层（2026-12-21 实证）

形态：`Stack{DrawerLayout{...}, menu_layer}`，抽屉打开时在文件树行
长按弹菜单（menu_layer 为抽屉外兄弟层）。真机（官方 SDK 0.8.0）：
长按 Started 触发、状态已置，但菜单不可见、不可点、语义 dump 中
完全缺席（坐标点插件行无反应，探针 vd-plugprobe2-1221）；菜单卡
全部落在抽屉面板（347.4 宽）覆盖区内。疑 DrawerLayout modal 面板
以 overlay 形式绘制在兄弟层之上，与 Stack 顺序无关。宿主 workaround：
菜单移进抽屉内容 Stack（与新建/重命名弹窗移入内容栈同族）。请作者
确认 modal 抽屉与兄弟层的绘制/命中/语义顺序语义，期望文档明说
「抽屉打开期间的外层浮层须放进抽屉内容或内容栈」，或让 Stack
顺序决定层级。

## Lib-PluginKit 迁移集成问题（2026-12-24~25 实证）

体积与延迟全账见 research/PLUGIN-KIT-PHASE4-METRICS-20261225.md
（迁移净增 debug +3,457,336 B / noribbon +3,240,248 B，约 +11%）。
以下只记确认属框架/集成层的；自家 bug（垫片 ExtractEntries
子树语义初版漏实现——上游头文件明文规定目录递归包含后代，
已修带测试；导入卡 show_import）不记。

- **Lib-Archive 无 LICENSE**：本地仓无 LICENSE 文件，README 只列
  第三方（zlib/zstd）许可。Lib-PluginKit 本身 MIT 却依赖
  Lib-Archive，下游要么等作者确认许可、要么自写垫片绕开——
  TieHuxer 已自写 ZIP-only 垫片（tools/pluginkit-archive-shim，
  经 HPK_ARCHIVE_SOURCE_DIR 接入，主机 61/61 checks），只覆盖
  PluginKit 用到的 ArchiveReader 面。请作者给 Lib-Archive 补
  LICENSE（或确认可按 MIT 使用），补上后我们删垫片改链官方库。
- **hpk_use_worker 集成丢宿主 version script，宿主符号全导出**：
  迁移前宿主链接带 SDK 的 HuxerUIAndroid.exports（只导出
  Java_*/JNI_On*），libtiehuxer.so 导出符号 67 个；接入
  PluginKit 后 build 目录 link.txt 中 version script 消失，
  导出符号涨到 11,067 个（noribbon，含 huxerui/std/tiehuxer/
  sweetline/nlohmann 全部内部符号），.dynstr 7,482 → 1,091,575 B
  （debug 4,584,996 B），.plt/.got.plt/.rela.plt 同步膨胀，
  宿主原始量 +992,784 B（noribbon）。插件 .so 只链接
  libhpk_runtime + libc++_shared、不链接宿主库，全导出对插件
  无用，纯增安装体积、符号 interposition 面与逆向面。疑
  hpk_use_worker 重定向 HuxerUI 链接时覆盖了 SDK 的链接选项。
  期望：PluginKit 集成保留宿主原有 version script，或文档明说
  宿主须自加。宿主侧自加可绕开，但根因在集成层。
- **libhpk_runtime 体积与配置无关**：WHOLE_ARCHIVE 吞 SDK 静态档，
  原始量 7,868,632 B（noribbon）/ 7,909,448 B（debug），
  .text 两配置只差 2,408 B，Release 不缩小；压缩量 +2.75 MB
  是迁移净增主项（占 noribbon 净增 85%）。worker 进程需要整套
  无窗口 Runtime 可以理解，但宿主进程也 NEEDED 它。请作者确认：
  runtime 能否拆宿主侧（PluginManager 等）与 worker 侧两档，
  或 WHOLE_ARCHIVE 改 gc-sections 让未用面裁掉。
- **cpp_abi 绑 debug/release 是长期税**（设计确认类）：cpp_abi
  绑 SDK 档哈希+NDK+ABI+debug/release+STL，须与宿主逐字相同。
  同一 .hpk 不能同时装 debug 与 noribbon 宿主；对外 SDK 只能
  从 release 宿主发布（我们 publish 脚本已拒绝 debug 身份）；
  宿主换 SDK/NDK 后第三方 C++ 插件全部须重编（旧 .rmx 靠宿主
  自动重转换兜底，新 .hpk 无兜底）。请作者确认 debug/release
  是否真有 ABI 不兼容（STL 同为 c++_shared 时），若兼容期望
  cpp_abi 去掉配置维度，至少允许 release 包进 debug 宿主调试。
- **共享槽连带无控制面**（设计确认类）：4 个 worker Service
  槽位、多包共享进程，一包崩溃连带同槽包报 WorkerExited
  （下次调用重拉），批准卡已明示。但宿主/用户无单包独占槽、
  槽位分配或隔离等级的选择面；补全这类高频小插件与工具链
  重活插件同槽时连带面不可控。期望：可选独占槽或按扩展点
  分槽的配置面，或文档明说槽位分配策略。注：同槽连带本工程
  三期判定未真构造，只登记语义面、不称已实测连带范围。
